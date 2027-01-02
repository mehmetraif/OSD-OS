#include "LanFiles.h"
#include "Http.h"
#include "Libretro.h"
#include "RecompNet.h"
#include "../../util/DurableFile.h"
#include "../../util/SevenZip.h"
#include "../../util/ZipFiles.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QPointer>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QtConcurrentRun>
#include <algorithm>
#include <utility>

namespace lanfiles {

namespace {
const QLatin1String kGamePath("/osdos/1/game");
const QLatin1String kFilePath("/osdos/1/file/");
// A game's archive unpacked: more than any's, and a 7z's block as much as is
// decoded in memory here.
constexpr qint64 kMostUnpacked = qint64(8) * 1024 * 1024 * 1024;
constexpr qint64 kMostBlock = qint64(512) * 1024 * 1024;

QUrl urlOf(const QString &address, quint16 port, const QString &path) {
    QUrl url;
    url.setScheme(QStringLiteral("http"));
    url.setHost(address);
    url.setPort(port);
    url.setPath(path);
    return url;
}
} // namespace

qint64 bytesOf(const QList<File> &files) {
    qint64 bytes = 0;
    for (const File &file : files)
        bytes += file.size;
    return bytes;
}

bool isArchiveName(const QString &name) {
    static const QRegularExpression archive(QStringLiteral("^[A-Za-z0-9_][A-Za-z0-9_.-]{0,95}\\.(zip|7z)$"));
    return archive.match(name).hasMatch() && !name.contains(QLatin1String(".."));
}

QString setOf(const QString &name) {
    return QFileInfo(name).completeBaseName().toLower();
}

File fileAt(const QString &path, const QString &name) {
    const QFileInfo info(path);
    return { name, info.isFile() ? info.size() : 0, path };
}

QByteArray describe(const Game &game) {
    QJsonArray files;
    for (const File &file : game.files)
        files.append(QJsonObject{ { QStringLiteral("name"), file.name }, { QStringLiteral("size"), file.size } });
    return QJsonDocument(QJsonObject{ { QStringLiteral("osdos"), 1 },
                                      { QStringLiteral("set"), game.set },
                                      { QStringLiteral("title"), game.title },
                                      { QStringLiteral("files"), files } })
        .toJson(QJsonDocument::Compact);
}

std::optional<Game> read(const QByteArray &data) {
    if (data.size() > kMostSaid)
        return std::nullopt;
    const QJsonObject json = QJsonDocument::fromJson(data).object();
    Game game;
    game.set = json.value(QLatin1String("set")).toString();
    game.title = recompnet::printable(json.value(QLatin1String("title")).toString(), 96);
    const QJsonArray files = json.value(QLatin1String("files")).toArray();
    if (json.value(QLatin1String("osdos")).toInt() != 1 || files.isEmpty() || files.size() > kMostFiles)
        return std::nullopt;
    QSet<QString> names;
    for (const QJsonValue &value : files) {
        const QJsonObject said = value.toObject();
        const File file{ said.value(QLatin1String("name")).toString(), said.value(QLatin1String("size")).toInteger(), {} };
        if (!isArchiveName(file.name) || file.size <= 0 || file.size > kMostFileBytes || names.contains(setOf(file.name)))
            return std::nullopt;
        names.insert(setOf(file.name));
        game.files << file;
    }
    // The set is its first file's.
    return game.set == setOf(game.files.constFirst().name) ? std::optional(game) : std::nullopt;
}

QString wrongIn(const QString &path, const Roms &roms) {
    const auto other = [&roms](const QString &name, quint32 crc) {
        const auto known = roms.constFind(name.toLower());
        if (known == roms.constEnd() || known->contains(crc))
            return false;
        // One of the set's other ROMs under that name: another list's names.
        return std::none_of(roms.cbegin(), roms.cend(), [crc](const QSet<quint32> &crcs) { return crcs.contains(crc); });
    };
    const auto said = [](const QString &name) {
        return QStringLiteral("its %1 isn't the game's").arg(recompnet::printable(name, 48));
    };
    // The start says which it is, whatever its name does.
    QFile file(path);
    const QByteArray start = file.open(QIODevice::ReadOnly) ? file.read(4) : QByteArray();
    file.close();
    QString error;
    if (start == QByteArray("7z\xBC\xAF", 4)) {
        for (const sevenzip::Entry &entry : sevenzip::entries(path, &error)) {
            if (entry.hasCrc && other(entry.name, entry.crc))
                return said(entry.name);
        }
        return error.isEmpty() ? sevenzip::check(path, kMostUnpacked, kMostBlock) : error;
    }
#ifdef OSDOS_MINIZIP
    for (const zipfiles::Entry &entry : zipfiles::entries(path, &error)) {
        if (other(entry.name, entry.crc))
            return said(entry.name);
    }
    return error.isEmpty() ? zipfiles::check(path, kMostUnpacked) : error;
#else
    // Nothing here to read a zip with: its engine reads it.
    return QString();
#endif
}

QUrl gameUrl(const QString &address, quint16 port) {
    return urlOf(address, port, kGamePath);
}

QUrl fileUrl(const QString &address, quint16 port, const QString &name) {
    return urlOf(address, port, kFilePath + name);
}

} // namespace lanfiles

// ---------------------------------------------------------------------------
// The host's side.

namespace {

// How much of a file is read and handed to the system at a time, and how
// much waits there: enough for a cable, little to hold up the game's own
// traffic with.
constexpr qint64 kPiece = 128 * 1024;
constexpr qint64 kWaiting = 256 * 1024;
constexpr qsizetype kMostRequest = 8 * 1024;

// One connection: its request read, answered once, and closed.
class Client : public QObject {
public:
    Client(QTcpSocket *socket, std::shared_ptr<const lanfiles::Game> game, QObject *parent)
        : QObject(parent), m_socket(socket), m_game(std::move(game)), m_idle(new QTimer(this)) {
        socket->setParent(this);
        socket->setReadBufferSize(kMostRequest);
        m_idle->setSingleShot(true);
        m_idle->setInterval(LanFileServer::kIdleMs);
        connect(m_idle, &QTimer::timeout, this, [this] {
            m_socket->abort();
            // One gone before it was ever read says nothing of it.
            deleteLater();
        });
        connect(socket, &QTcpSocket::readyRead, this, &Client::readRequest);
        connect(socket, &QTcpSocket::bytesWritten, this, &Client::sendMore);
        connect(socket, &QTcpSocket::disconnected, this, &QObject::deleteLater);
        m_idle->start();
        readRequest();
    }

private:
    static QByteArray header(const QList<QByteArray> &lines, const QByteArray &name) {
        for (const QByteArray &line : lines) {
            const qsizetype colon = line.indexOf(':');
            if (colon > 0 && line.left(colon).trimmed().toLower() == name)
                return line.mid(colon + 1).trimmed();
        }
        return {};
    }

    void readRequest() {
        if (m_answered) {
            m_socket->readAll();
            return;
        }
        m_request += m_socket->readAll();
        const qsizetype end = m_request.indexOf("\r\n\r\n");
        if (end < 0 && m_request.size() < kMostRequest)
            return;
        m_answered = true;
        if (end < 0) {
            refuse("431 Request Header Fields Too Large");
            return;
        }
        QList<QByteArray> lines = m_request.left(end).split('\n');
        const QList<QByteArray> request = lines.takeFirst().trimmed().split(' ');
        if (request.size() != 3 || request.at(0) != "GET" || !request.at(2).startsWith("HTTP/1.")) {
            refuse("405 Method Not Allowed");
            return;
        }
        const QString path = QUrl::fromPercentEncoding(request.at(1));
        if (path == lanfiles::gameUrl({}, 0).path()) {
            const QByteArray body = lanfiles::describe(*m_game);
            answer("200 OK", "Content-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n");
            m_socket->write(body);
            m_socket->disconnectFromHost();
            return;
        }
        // One of the game's files, by its name in the list: a path of any
        // other kind is none of them.
        const auto file = std::find_if(m_game->files.cbegin(), m_game->files.cend(), [&path](const lanfiles::File &f) {
            return path == lanfiles::fileUrl({}, 0, f.name).path();
        });
        if (file == m_game->files.cend()) {
            refuse("404 Not Found");
            return;
        }
        m_file.setFileName(file->path);
        // Changed since the game began: no longer what was said of it.
        if (!m_file.open(QIODevice::ReadOnly) || m_file.size() != file->size) {
            refuse("410 Gone");
            return;
        }
        sendFile(*file, header(lines, "range"), header(lines, "if-range"));
    }

    void sendFile(const lanfiles::File &file, const QByteArray &range, const QByteArray &ifRange) {
        const QByteArray tag = '"' + QByteArray::number(file.size, 16) + '-'
                               + QByteArray::number(QFileInfo(m_file).lastModified().toMSecsSinceEpoch(), 16) + '"';
        // The rest of it, for a download cut short that is of this file.
        qint64 from = 0;
        if (range.startsWith("bytes=") && range.endsWith('-') && ifRange == tag) {
            bool ok = false;
            const qint64 asked = range.mid(6, range.size() - 7).toLongLong(&ok);
            if (ok && asked > 0 && asked < file.size && m_file.seek(asked))
                from = asked;
        }
        m_left = file.size - from;
        QByteArray headers = "Content-Type: application/octet-stream\r\nAccept-Ranges: bytes\r\nETag: " + tag
                             + "\r\nContent-Length: " + QByteArray::number(m_left) + "\r\n";
        if (from > 0)
            headers += "Content-Range: bytes " + QByteArray::number(from) + '-' + QByteArray::number(file.size - 1) + '/'
                       + QByteArray::number(file.size) + "\r\n";
        else
            qInfo("[Arcade] %s sent to %s", qPrintable(file.name),
                  qPrintable(QHostAddress(m_socket->peerAddress().toIPv4Address()).toString()));
        answer(from > 0 ? "206 Partial Content" : "200 OK", headers);
        sendMore();
    }

    void sendMore() {
        m_idle->start();
        while (m_left > 0 && m_socket->bytesToWrite() < kWaiting) {
            const QByteArray piece = m_file.read(std::min(kPiece, m_left));
            // The disk gone, or the file cut short: as much as was sent isn't
            // the file, and the other side sees it end before its size.
            if (piece.isEmpty() || m_socket->write(piece) != piece.size()) {
                m_left = 0;
                m_socket->abort();
                return;
            }
            m_left -= piece.size();
            if (m_left == 0) {
                m_file.close();
                m_socket->disconnectFromHost();
            }
        }
    }

    void answer(const QByteArray &status, const QByteArray &headers) {
        m_socket->write("HTTP/1.1 " + status + "\r\nConnection: close\r\nCache-Control: no-store\r\n" + headers + "\r\n");
    }
    void refuse(const QByteArray &status) {
        answer(status, "Content-Length: 0\r\n");
        m_socket->disconnectFromHost();
    }

    QTcpSocket *m_socket;
    std::shared_ptr<const lanfiles::Game> m_game;
    QTimer *m_idle;
    QByteArray m_request;
    bool m_answered = false;
    QFile m_file;
    qint64 m_left = 0;
};

} // namespace

LanFileServer::LanFileServer(QObject *parent) : QObject(parent) {}

bool LanFileServer::start(const lanfiles::Game &game, quint16 port) {
    stop();
    m_game = std::make_shared<const lanfiles::Game>(game);
    m_server = new QTcpServer(this);
    m_server->setProxy(QNetworkProxy::NoProxy);
    if (!m_server->listen(QHostAddress(QHostAddress::AnyIPv4), port)) {
        qWarning("[Arcade] The game hosted can't be sent to those who haven't got it: %s",
                 qPrintable(m_server->errorString()));
        stop();
        return false;
    }
    connect(m_server, &QTcpServer::newConnection, this, [this] {
        while (m_server && m_server->hasPendingConnections())
            take(m_server->nextPendingConnection());
    });
    qInfo("[Arcade] %s can be had on the local network from TCP %u: %lld file(s), %lld bytes", qPrintable(game.set),
          unsigned(m_server->serverPort()), static_cast<long long>(game.files.size()),
          static_cast<long long>(lanfiles::bytesOf(game.files)));
    return true;
}

void LanFileServer::take(QTcpSocket *socket) {
    if (m_clients >= kMostClients || !libretro::isLanSender(socket->peerAddress())) {
        socket->abort();
        socket->deleteLater();
        return;
    }
    // Behind the game's own traffic, where the network tells them apart.
    socket->setSocketOption(QAbstractSocket::TypeOfServiceOption, 0x20);
    ++m_clients;
    // They go with the server.
    auto *client = new Client(socket, m_game, m_server);
    connect(client, &QObject::destroyed, this, [this] { --m_clients; });
}

void LanFileServer::stop() {
    if (m_server)
        m_server->close();
    delete std::exchange(m_server, nullptr);
    m_game.reset();
}

quint16 LanFileServer::port() const {
    return m_server ? m_server->serverPort() : 0;
}

// ---------------------------------------------------------------------------
// The joining side.

namespace {

constexpr int kAskMs = 4000;
constexpr int kStalledMs = 20000;
// Left free on the disk beside the files.
constexpr qint64 kSpare = qint64(64) * 1024 * 1024;

// A file downloaded whole put in its place, once it is found to be its set's:
// "" once it is, else why not. Off the app's thread: reading it through and
// flushing it to a card take a while.
QString putInPlace(const QString &part, const QString &path, qint64 size, const LanFetch::RomsOf &romsOf) {
    const QString name = QFileInfo(path).fileName();
    QFile file(part);
    if (!file.open(QIODevice::ReadOnly))
        return QStringLiteral("%1 could not be read: %2").arg(name, file.errorString());
    const QByteArray start = file.read(4);
    const bool archive = name.endsWith(QLatin1String(".7z")) ? start == QByteArray("7z\xBC\xAF", 4)
                                                             : start == QByteArray("PK\x03\x04", 4);
    const bool whole = archive && file.size() == size;
    file.close();
    if (!whole) {
        QFile::remove(part);
        return QStringLiteral("%1 isn't the archive it should be").arg(name);
    }
    if (const QString why = lanfiles::wrongIn(part, romsOf ? romsOf(lanfiles::setOf(name)) : lanfiles::Roms());
        !why.isEmpty()) {
        QFile::remove(part);
        return QStringLiteral("Its host's %1 can't be used: %2").arg(name, why);
    }
    if (const QString why = syncPath(part); !why.isEmpty())
        return QStringLiteral("%1 could not be written: %2").arg(name, why);
    // Never over a file there: one that came meanwhile stays.
    if (QFileInfo::exists(path)) {
        QFile::remove(part);
        return QString();
    }
    if (!QFile::rename(part, path))
        return QStringLiteral("%1 could not be written").arg(name);
    if (const QString why = syncPath(QFileInfo(path).absolutePath(), true); !why.isEmpty())
        qWarning("[Arcade] %s: the folder could not be flushed: %s", qPrintable(name), qPrintable(why));
    return QString();
}

} // namespace

struct LanFetch::Run {
    QString address;
    quint16 port = 0;
    QList<lanfiles::File> files;
    QString folder;
    LanFetch::RomsOf romsOf;
    qsizetype at = 0;         // the file under way
    qint64 before = 0;        // of the files before it
    qint64 here = 0;          // of it
};

LanFetch::LanFetch(QObject *parent)
    : QObject(parent), m_asks(new QNetworkAccessManager(this)), m_downloads(new QNetworkAccessManager(this)) {
    // The local network's machines, never through a proxy.
    m_asks->setProxy(QNetworkProxy::NoProxy);
    m_downloads->setProxy(QNetworkProxy::NoProxy);
}

LanFetch::~LanFetch() {
    stop();
}

void LanFetch::ask(const QString &address, quint16 port) {
    if (m_asking.contains(address))
        return;
    m_asking.insert(address);
    QNetworkRequest request = arcadehttp::requestFor(lanfiles::gameUrl(address, port), kAskMs);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    QNetworkReply *reply = m_asks->get(request);
    arcadehttp::limitReply(reply, lanfiles::kMostSaid);
    connect(reply, &QNetworkReply::finished, this, [this, reply, address] {
        reply->deleteLater();
        m_asking.remove(address);
        const bool ok = reply->error() == QNetworkReply::NoError && !arcadehttp::tooBig(reply, lanfiles::kMostSaid);
        emit answered(address, ok ? lanfiles::read(reply->readAll()) : std::nullopt);
    });
}

void LanFetch::start(const QString &address, quint16 port, const QList<lanfiles::File> &files, const QString &folder,
                     const RomsOf &romsOf) {
    stop();
    m_run = std::make_shared<Run>();
    m_run->address = address;
    m_run->port = port;
    m_run->files = files;
    m_run->folder = folder;
    m_run->romsOf = romsOf;
    // Once this call is done with: what came of it is never said before it
    // returns.
    QTimer::singleShot(0, this, [this, run = std::weak_ptr<Run>(m_run)] {
        if (!run.expired() && run.lock() == m_run)
            next();
    });
}

void LanFetch::stop() {
    if (!std::exchange(m_run, nullptr))
        return;
    // Its file let go of as it is given up on, what came of it kept.
    const QList<QNetworkReply *> replies = m_downloads->findChildren<QNetworkReply *>();
    for (QNetworkReply *reply : replies)
        reply->abort();
}

qint64 LanFetch::received() const {
    return m_run ? m_run->before + m_run->here : 0;
}

qint64 LanFetch::total() const {
    return m_run ? lanfiles::bytesOf(m_run->files) : 0;
}

void LanFetch::end(const QString &error) {
    m_run.reset();
    emit finished(error);
}

void LanFetch::next() {
    const std::shared_ptr<Run> run = m_run;
    if (run->at == run->files.size()) {
        end(QString());
        return;
    }
    const lanfiles::File file = run->files.at(run->at);
    const QString path = run->folder + QLatin1Char('/') + file.name;
    const QString part = path + QStringLiteral(".part");
    const auto done = [this, run, file] {
        run->before += file.size;
        run->here = 0;
        ++run->at;
        emit progressChanged();
        if (run == m_run)
            next();
    };
    if (QFileInfo::exists(path)) {
        done();
        return;
    }
    // Room for it, less what is there of it.
    const QStorageInfo disk(run->folder);
    const qint64 needed = file.size - (partial::kept(part) ? QFileInfo(part).size() : 0);
    if (disk.isValid() && disk.bytesAvailable() < needed + kSpare) {
        end(QStringLiteral("There is no room for %1 in the games folder: it needs %2 MB")
                .arg(file.name).arg((needed + kSpare) / (1024 * 1024) + 1));
        return;
    }
    QNetworkReply *reply = arcadehttp::downloadToFile(
        m_downloads, lanfiles::fileUrl(run->address, run->port, file.name), part, kStalledMs, file.size, file.name, this,
        [this, run](qint64 received, qint64) {
            if (run != m_run)
                return;
            run->here = received;
            emit progressChanged();
        },
        [this, run, file, path, part, done](const QString &error) {
            if (run != m_run)
                return;
            if (!error.isEmpty()) {
                end(error);
                return;
            }
            auto *watcher = new QFutureWatcher<QString>(this);
            connect(watcher, &QFutureWatcher<QString>::finished, this, [this, run, watcher, done] {
                watcher->deleteLater();
                if (run != m_run)
                    return;
                if (const QString why = watcher->result(); !why.isEmpty())
                    end(why);
                else
                    done();
            });
            watcher->setFuture(QtConcurrent::run(putInPlace, part, path, file.size, run->romsOf));
        },
        [file](qint64 size, qint64) {
            return size == file.size ? QString() : QStringLiteral("Its host's %1 has changed").arg(file.name);
        });
    // A host of the local network sends its files itself, or none.
    if (reply)
        connect(reply, &QNetworkReply::redirected, reply, &QNetworkReply::abort);
}
