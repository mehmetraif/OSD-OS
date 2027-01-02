#include "ServerDownload.h"

#include "../../util/AtomicFile.h"
#include "../../util/DurableFile.h"
#include "../../util/ServerLog.h"
#include "../../util/SslErrors.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSet>
#include <QStorageInfo>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <atomic>
#include <filesystem>
#include <memory>

namespace {

// How far past the size the server announced (Content-Length) a download may
// run before it is stopped: a server's answer is that size, and one that
// sends more (framing it otherwise, by chunks) would fill the card.
constexpr qint64 kSizeMargin = qint64(1) << 20;
// The free space a download leaves on its folder's volume at the least: the
// card holds the system and the app's own data too. Checked as it starts,
// against what is still to come where the server says, and again every
// kFreeSpaceCheckBytes written.
constexpr qint64 kDefaultFreeSpaceFloor = qint64(200) << 20;
constexpr qint64 kFreeSpaceCheckBytes = qint64(16) << 20;
// How much is written between two notes of how far it got, each once the
// card has it: what a power cut costs a download at the most.
constexpr qint64 kKeepBytes = qint64(64) << 20;
std::atomic<qint64> g_freeSpaceFloor{ kDefaultFreeSpaceFloor };

// What the server's reply says the file is: from its Content-Disposition
// name, else its type. A video's or a recording's extension and no other,
// whatever the server calls it: never one the system would run.
QString extensionOf(QNetworkReply *reply) {
    static const QSet<QString> kMedia = {
        QStringLiteral("3gp"),  QStringLiteral("aac"),  QStringLiteral("ac3"),  QStringLiteral("aiff"),
        QStringLiteral("asf"),  QStringLiteral("avi"),  QStringLiteral("divx"), QStringLiteral("dts"),
        QStringLiteral("dvr"),  QStringLiteral("flac"), QStringLiteral("flv"),  QStringLiteral("iso"),
        QStringLiteral("img"),  QStringLiteral("m2ts"), QStringLiteral("m2v"),  QStringLiteral("m4a"),
        QStringLiteral("m4b"),  QStringLiteral("m4v"),  QStringLiteral("mka"),  QStringLiteral("mkv"),
        QStringLiteral("mov"),  QStringLiteral("mp3"),  QStringLiteral("mp4"),  QStringLiteral("mpeg"),
        QStringLiteral("mpg"),  QStringLiteral("mts"),  QStringLiteral("mxf"),  QStringLiteral("nut"),
        QStringLiteral("ogg"),  QStringLiteral("ogm"),  QStringLiteral("ogv"),  QStringLiteral("opus"),
        QStringLiteral("rm"),   QStringLiteral("rmvb"), QStringLiteral("ts"),
        QStringLiteral("vob"),  QStringLiteral("wav"),  QStringLiteral("webm"), QStringLiteral("wma"),
        QStringLiteral("wmv"),  QStringLiteral("wtv"),
    };
    static const QRegularExpression kName(
        QStringLiteral("filename\\*?=(?:UTF-8'')?\"?([^\";]+)\"?"), QRegularExpression::CaseInsensitiveOption);
    const QString disposition = QString::fromUtf8(reply->rawHeader("Content-Disposition"));
    const QRegularExpressionMatch m = kName.match(disposition);
    if (m.hasMatch()) {
        const QString suffix = QFileInfo(QUrl::fromPercentEncoding(m.captured(1).toUtf8())).suffix().toLower();
        if (kMedia.contains(suffix))
            return suffix;
    }
    const QString type = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
    if (type.contains(QLatin1String("mp4"))) return QStringLiteral("mp4");
    if (type.contains(QLatin1String("webm"))) return QStringLiteral("webm");
    if (type.contains(QLatin1String("quicktime"))) return QStringLiteral("mov");
    if (type.contains(QLatin1String("msvideo"))) return QStringLiteral("avi");
    return QStringLiteral("mkv");
}

// The part files being written, by their film's name without its extension: a
// download given up may still be on its way to a slow card, or to its thread's
// end, as the next of the same film starts, which waits for it (run()).
QMutex g_partsMutex;
QSet<QString> g_parts;

// The transfer, living on the download's thread. What comes is written to
// <base>.part, which takes the film's name once it is whole. A download cut
// short leaves it for the next one to carry on from, with a note beside it
// (<base>.part.json): the file's size and extension, what the server names
// this copy of it by (its ETag, its Last-Modified) and how much of the part
// file is on the card for certain, all that is trusted of it: after a power
// cut a file may be as long as what was written to it and not hold it.
class Worker : public QObject {
    Q_OBJECT
public:
    Worker(const QNetworkRequest &request, const QString &base)
        : m_request(request), m_base(base) {}
    ~Worker() override {
        const QMutexLocker locked(&g_partsMutex);
        if (m_claimed)
            g_parts.remove(m_base);
    }

public slots:
    void run() {
        if (m_completed)
            return;
        {
            const QMutexLocker locked(&g_partsMutex);
            m_claimed = !g_parts.contains(m_base);
            if (m_claimed)
                g_parts.insert(m_base);
        }
        if (!m_claimed) {
            QTimer::singleShot(100, this, &Worker::run);
            return;
        }
        m_nam = new QNetworkAccessManager(this);
        m_offset = readNote();
        // Whole already, cut short before it took its name.
        if (m_offset > 0 && m_offset == m_size) {
            m_completed = true;
            const bool ok = openPart() && commit();
            if (!ok)
                dropPart();
            emit done(ok, ok ? m_finalPath : QString(), m_writeError, false, m_needs);
            return;
        }
        ask();
    }

    // Given up: what came is kept for the next download of it, or not.
    void abort(bool keep) {
        if (m_completed) return;
        m_completed = true;
        if (m_reply) {
            m_reply->disconnect(this);
            m_reply->abort();
        }
        if (m_claimed && keep)
            keepPart();
        else if (m_claimed)
            dropPart();
        emit done(false, QString(), QStringLiteral("cancelled"), false, 0);
    }

signals:
    void progress(int percent);
    void done(bool ok, const QString &finalPath, const QString &reason, bool mayPass, qint64 needs);

private:
    QString partPath() const { return m_base + QStringLiteral(".part"); }
    QString notePath() const { return m_base + QStringLiteral(".part.json"); }

    // How much of the part file can be carried on from, its note read into
    // what the server's answer is held against; 0 to start over.
    qint64 readNote() {
        QFile file(notePath());
        if (!file.open(QIODevice::ReadOnly))
            return 0;
        const QJsonObject note = QJsonDocument::fromJson(file.readAll()).object();
        const qint64 size = qint64(note.value(QStringLiteral("size")).toDouble());
        const qint64 synced = qint64(note.value(QStringLiteral("synced")).toDouble());
        const QByteArray etag = note.value(QStringLiteral("etag")).toString().toLatin1();
        const QByteArray modified = note.value(QStringLiteral("modified")).toString().toLatin1();
        const QString extension = note.value(QStringLiteral("extension")).toString();
        if (synced <= 0 || synced > size || extension.isEmpty() || (etag.isEmpty() && modified.isEmpty())
            || QFileInfo(partPath()).size() < synced)
            return 0;
        m_size = size;
        m_etag = etag;
        m_modified = modified;
        m_finalPath = m_base + QLatin1Char('.') + extension;
        return synced;
    }

    // Asks the server for the file, or for the rest of it from m_offset on.
    void ask() {
        QNetworkRequest request = m_request;
        if (m_offset > 0) {
            request.setRawHeader("Range", "bytes=" + QByteArray::number(m_offset) + '-');
            // The rest only of the same copy, else the whole of the one
            // there is now. A weak ETag can't ask for that (RFC 9110,
            // 13.1.5): the answer's is looked at instead (sameCopy()).
            if (!m_etag.isEmpty() && !m_etag.startsWith("W/"))
                request.setRawHeader("If-Range", m_etag);
            else if (!m_modified.isEmpty())
                request.setRawHeader("If-Range", m_modified);
            // The bytes of the file, not of a compressed copy of it.
            request.setRawHeader("Accept-Encoding", "identity");
        }
        m_reply = m_nam->get(request);
        // Lets the socket hold the server back while the card catches up.
        m_reply->setReadBufferSize(4 * 1024 * 1024);
        connect(m_reply, &QNetworkReply::sslErrors, m_reply, [this](const QList<QSslError> &errors) {
            // The server's own certificate: self-signed on a LAN, as the
            // backends allow for it.
            if (m_reply->url().host() != m_request.url().host())
                return;
            const QList<QSslError> allowed = expectedLanSslErrors(errors);
            if (!allowed.isEmpty())
                m_reply->ignoreSslErrors(allowed);
        });
        connect(m_reply, &QNetworkReply::readyRead, this, [this]() {
            if (status() < 300)
                if (!writePending()) m_reply->abort();
        });
        connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
            if (total > 0)
                emit progress(int((m_offset + received) * 100 / (m_offset + total)));
        });
        connect(m_reply, &QNetworkReply::finished, this, &Worker::onFinished);
    }

    int status() const { return m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(); }

    // Whether the reply compresses what it sends: its size isn't the file's.
    bool compressed() const {
        const QByteArray encoding = m_reply->rawHeader("Content-Encoding").trimmed().toLower();
        return !encoding.isEmpty() && encoding != "identity";
    }

    // Whether a 206 is the rest of the copy the part file is of: from where
    // that ends, of the same size, and named the same where it is named.
    bool sameCopy() const {
        static const QRegularExpression kRange(QStringLiteral("^bytes (\\d+)-\\d+/(\\d+)$"));
        const QRegularExpressionMatch range =
            kRange.match(QString::fromLatin1(m_reply->rawHeader("Content-Range").trimmed()));
        const QByteArray etag = m_reply->rawHeader("ETag").trimmed();
        const QByteArray modified = m_reply->rawHeader("Last-Modified").trimmed();
        if (!range.hasMatch() || range.captured(1).toLongLong() != m_offset
            || range.captured(2).toLongLong() != m_size || compressed()
            || (!etag.isEmpty() && !m_etag.isEmpty() && etag != m_etag)
            || (!modified.isEmpty() && !m_modified.isEmpty() && modified != m_modified))
            return false;
        // A weak ETag alone was not asked by: it has to be there.
        return !m_modified.isEmpty() || !m_etag.startsWith("W/") || !etag.isEmpty();
    }

    // Whether writing still more (of what the server says is to come)
    // leaves the folder's volume its floor of free space; else why not, in
    // m_writeError.
    bool leavesFloor(qint64 more) {
        m_writeError = ServerDownload::noRoom(QFileInfo(m_finalPath).absolutePath(), more);
        if (m_writeError.isEmpty())
            return true;
        m_needs = std::max<qint64>(1, m_written + more);
        return false;
    }

    // The part file, open to write on from m_offset.
    bool openPart() {
        m_part = std::make_unique<QFile>(partPath());
        const bool open = m_offset > 0
            ? m_part->open(QIODevice::ReadWrite) && m_part->resize(m_offset) && m_part->seek(m_offset)
            : m_part->open(QIODevice::WriteOnly | QIODevice::Truncate);
        if (!open)
            m_writeError = m_part->errorString();
        m_written = m_checkedAt = m_keptAt = m_kept = m_offset;
        return open;
    }

    // The reply's first bytes: the rest of the part file's copy, written on
    // to it, or a file whole, from its start.
    bool begin() {
        if (m_offset > 0 && status() == 206) {
            if (!sameCopy()) {
                m_startOver = true;
                return false;
            }
            m_written = m_offset;
            qInfo("[Playlists] carrying on from %lld MB: %s", static_cast<long long>(m_offset >> 20),
                  qPrintable(QFileInfo(m_base).fileName()));
        } else {
            // Compressed though asked not to be: Qt unpacks only what it
            // asked for itself.
            if (m_offset > 0 && compressed()) {
                m_startOver = true;
                return false;
            }
            // The server doesn't send a file in parts, or has another copy:
            // the room the part file took is this one's.
            dropPart();
            m_offset = 0;
            m_finalPath = m_base + QLatin1Char('.') + extensionOf(m_reply);
            // The size the server says, where it says it of the bytes that
            // come: a reply it compresses is larger once unpacked than it
            // says.
            const QVariant length = m_reply->header(QNetworkRequest::ContentLengthHeader);
            m_size = length.isValid() && !compressed() ? std::max<qint64>(0, length.toLongLong()) : -1;
            m_etag = m_reply->rawHeader("ETag").trimmed();
            m_modified = m_reply->rawHeader("Last-Modified").trimmed();
        }
        return leavesFloor(std::max<qint64>(0, m_size - m_written)) && openPart();
    }

    bool writePending() {
        if (!m_writeError.isEmpty() || m_startOver) return false;
        if (!m_part && !begin()) return false;
        const QByteArray bytes = m_reply->readAll();
        if (m_size >= 0 && m_written + bytes.size() > m_size + kSizeMargin) {
            m_writeError = QStringLiteral("larger than the server said it was");
            return false;
        }
        if (m_written + bytes.size() - m_checkedAt >= kFreeSpaceCheckBytes) {
            m_checkedAt = m_written + bytes.size();
            if (!leavesFloor(bytes.size() + std::max<qint64>(0, m_size - m_checkedAt)))
                return false;
        }
        if (m_part->write(bytes) != bytes.size()) {
            m_writeError = m_part->errorString();
            return false;
        }
        m_written += bytes.size();
        if (m_written - m_keptAt >= kKeepBytes) {
            m_keptAt = m_written;
            if (keepNote())
                m_kept = m_written;
        }
        return true;
    }

    // Whether the next download can tell that it goes on with this copy.
    bool canCarryOn() const { return m_size > 0 && !(m_etag.isEmpty() && m_modified.isEmpty()); }

    // What came so far, to the card, and then its note: never a note of more
    // than the card has.
    bool keepNote() {
        if (!canCarryOn() || m_written <= 0 || m_written > m_size || !m_part->flush()
            || !syncPath(partPath()).isEmpty())
            return false;
        return writeFileAtomically(notePath(), QJsonDocument(QJsonObject{
            { QStringLiteral("size"), double(m_size) },
            { QStringLiteral("synced"), double(m_written) },
            { QStringLiteral("extension"), QFileInfo(m_finalPath).suffix() },
            { QStringLiteral("etag"), QString::fromLatin1(m_etag) },
            { QStringLiteral("modified"), QString::fromLatin1(m_modified) } }).toJson(QJsonDocument::Compact));
    }

    // The end of a download that may be carried on with. One that never got
    // to the part file leaves it as it was.
    void keepPart() {
        if (!m_part)
            return;
        if (!(m_written > m_kept && keepNote()) && m_kept == 0)
            dropPart();
        m_part.reset();
    }

    void dropPart() {
        m_part.reset();
        QFile::remove(notePath());
        QFile::remove(partPath());
    }

    // The part file, whole, to the card, and then in the film's place. The
    // file that was there stays until then.
    bool commit() {
        if (!m_part->flush()) {
            m_writeError = m_part->errorString();
            return false;
        }
        m_part.reset();
        m_writeError = syncPath(partPath());
        if (!m_writeError.isEmpty())
            return false;
        std::error_code error;
        std::filesystem::rename(QFileInfo(partPath()).filesystemFilePath(),
                                QFileInfo(m_finalPath).filesystemFilePath(), error);
        if (error) {
            m_writeError = QString::fromLocal8Bit(error.message().c_str());
            return false;
        }
        QFile::remove(notePath());
        return true;
    }

    void onFinished() {
        if (m_completed) return;
        const int code = status();
        bool ok = m_writeError.isEmpty() && !m_startOver && m_reply->error() == QNetworkReply::NoError
                  && code >= 200 && code < 300 && writePending();
        // The part file is of no use to this server (416: it has no such
        // rest): the whole file, once, in its place.
        if (m_offset > 0 && (m_startOver || code == 416)) {
            dropPart();
            m_startOver = false;
            m_offset = 0;
            m_size = -1;
            m_reply->disconnect(this);
            m_reply->deleteLater();
            ask();
            return;
        }
        m_completed = true;
        QString reason;
        // The network's failure, or the server's own trouble (no answer, a
        // transfer cut, a 5xx as it starts): may pass by itself. Not what
        // the server refuses or hasn't (a 4xx), nor a file that couldn't be
        // written.
        bool mayPass = false;
        if (ok && m_offset > 0 && m_written < m_size) {
            // Less than the rest it was asked for.
            ok = false;
            mayPass = true;
            reason = QStringLiteral("the transfer was cut short");
        } else if (ok) {
            ok = commit();
        } else {
            // The status, or the network's own word: never Qt's errorString(),
            // which names the whole address, the server and the item's id in
            // it, and the reason is shown, saved and logged.
            reason = (code == 401 || code == 403) ? QStringLiteral("not allowed") : serverlog::why(m_reply);
            mayPass = code < 400 || code >= 500;
        }
        if (!m_writeError.isEmpty()) {
            reason = m_writeError;
            mayPass = false;
            dropPart();
        } else if (!ok) {
            keepPart();
        }
        m_reply->deleteLater();
        m_reply = nullptr;
        emit done(ok, ok ? m_finalPath : QString(), reason, mayPass, m_needs);
    }

    QNetworkRequest m_request;
    QString m_base;
    bool m_claimed = false;    // the part file is this download's (g_parts)
    std::unique_ptr<QFile> m_part;
    QString m_finalPath;
    QString m_writeError;
    qint64 m_size = -1;        // the whole file's, as the server says it; -1 where it says none
    QByteArray m_etag;         // what the server names this copy of it by
    QByteArray m_modified;
    qint64 m_offset = 0;       // how much of it an earlier download left
    qint64 m_written = 0;      // how much the part file has, that included
    qint64 m_checkedAt = 0;    // m_written as the free space was last looked at
    qint64 m_keptAt = 0;       // m_written as the part file was last to be noted
    qint64 m_kept = 0;         // how much of the part file its note says there is
    qint64 m_needs = 0;        // ServerDownload::needs()
    QNetworkAccessManager *m_nam = nullptr;
    QNetworkReply *m_reply = nullptr;
    bool m_startOver = false;  // the reply doesn't go on with the part file
    bool m_completed = false;
};

} // namespace

ServerDownload::ServerDownload(QObject *parent) : QObject(parent) {}

ServerDownload::~ServerDownload() {
    // A blocked disk write cannot be interrupted by quit(). The independent
    // thread owns its remaining lifetime and cleans up after cancellation.
    giveUp(true);
}

ServerDownload *ServerDownload::start(const QNetworkRequest &request, const QString &base, QObject *parent) {
    auto *download = new ServerDownload(parent);
    QNetworkRequest timed = request;
    // No bytes for this long and the transfer is given up: a server that
    // went to sleep would otherwise hold the download slot for good.
    timed.setTransferTimeout(30000);
    auto *worker = new Worker(timed, base);
    download->m_worker = worker;
    auto *thread = new QThread;
    worker->moveToThread(thread);
    connect(thread, &QThread::started, worker, &Worker::run);
    connect(thread, &QThread::finished, worker, &QObject::deleteLater);
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    connect(worker, &Worker::progress, download, &ServerDownload::progress);
    connect(worker, &Worker::done, download,
            [download](bool ok, const QString &finalPath, const QString &reason, bool mayPass, qint64 needs) {
        download->m_needs = needs;
        if (!download->m_cancelled)
            emit download->finished(ok, finalPath, reason, mayPass);
        // Nothing left to abort: the thread is quit (below) only once this
        // has run, so a cancel() can never reach a worker being freed.
        download->m_worker = nullptr;
        download->deleteLater();
    });
    // Queued, to the app's thread (the QThread object's), and after the
    // handler above: the worker is freed as its thread ends, and until then
    // cancel() may still post to it.
    connect(worker, &Worker::done, thread, &QThread::quit, Qt::QueuedConnection);
    thread->start();
    return download;
}

QString ServerDownload::noRoom(const QString &folder, qint64 more) {
    const qint64 floor = g_freeSpaceFloor.load();
    QStorageInfo volume(folder);
    volume.refresh();
    if (!volume.isValid() || volume.bytesAvailable() < 0 || volume.bytesAvailable() - more >= floor)
        return {};
    return QStringLiteral("not enough free space: less than %1 MB would be left").arg(floor >> 20);
}

void ServerDownload::setFreeSpaceFloor(qint64 bytes) {
    g_freeSpaceFloor.store(bytes < 0 ? kDefaultFreeSpaceFloor : bytes);
}

void ServerDownload::cancel() { giveUp(true); }
void ServerDownload::discard() { giveUp(false); }

void ServerDownload::giveUp(bool keep) {
    if (m_cancelled)
        return;
    m_cancelled = true;
    if (m_worker) QMetaObject::invokeMethod(m_worker, "abort", Qt::QueuedConnection, Q_ARG(bool, keep));
}

#include "ServerDownload.moc"
