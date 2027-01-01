#pragma once
#include "../../util/BackgroundWork.h"
#include "../../util/PartialDownload.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFutureWatcher>
#include <QList>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QtConcurrentRun>
#include <algorithm>
#include <functional>
#include <memory>

// What the Arcade module's requests share: the lobby's, catver.ini's,
// RetroAchievements', ArcadeDB's and the installers' downloads.
namespace arcadehttp {

// Marks a reply given up on for its size (limitReply()).
constexpr const char *kTooBig = "osdosTooBig";

// A request as the module makes them: no redirect to a less safe scheme, the
// app named, and given up on once nothing has come for timeoutMs.
inline QNetworkRequest requestFor(const QUrl &url, int timeoutMs) {
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("OSD-OS/%1").arg(QCoreApplication::applicationVersion()));
    request.setTransferTimeout(timeoutMs);
    return request;
}

// A reply far bigger than what was asked for isn't it, and isn't read whole:
// given up on once its size says so (its header, or as much as has come), and
// marked so (kTooBig).
inline void limitReply(QNetworkReply *reply, qint64 limit) {
    const auto tooBig = [reply, limit](qint64 size) {
        if (reply->isRunning() && size > limit) {
            reply->setProperty(kTooBig, true);
            reply->abort();
        }
    };
    QObject::connect(reply, &QNetworkReply::metaDataChanged, reply, [reply, tooBig] {
        tooBig(reply->header(QNetworkRequest::ContentLengthHeader).toLongLong());
    });
    QObject::connect(reply, &QNetworkReply::downloadProgress, reply, [tooBig](qint64 received, qint64 total) {
        tooBig(std::max(received, total));
    });
}

// A finished reply given up on, or with more than limit to read, which a
// fast answer reaches before its progress says so.
inline bool tooBig(QNetworkReply *reply, qint64 limit) {
    return reply->property(kTooBig).toBool() || reply->bytesAvailable() > limit;
}

// A server's answer that there were too many requests (HTTP 429), or that
// it is busy (503): nothing more is asked of it for a while.
inline bool asksForAPause(int status) {
    return status == 429 || status == 503;
}

// How long such an answer says to wait (Retry-After, in seconds, an hour at
// most), else fallbackSeconds.
inline int pauseAsked(QNetworkReply *reply, int fallbackSeconds) {
    bool ok = false;
    const int seconds = reply->rawHeader("Retry-After").trimmed().toInt(&ok);
    return ok && seconds > 0 ? std::min(seconds, 3600) : fallbackSeconds;
}

// A file downloaded as the installers download theirs, written into path as
// it comes, off the GUI thread and no faster than the disk takes it (the
// server held back meanwhile, in place of gigabytes in the system's memory
// that everything else would wait for: util/BackgroundWork.h), and given up
// on once nothing has come for timeoutMs (a Wi-Fi that dropped: TCP alone
// takes a quarter of an hour to say so) or once it is bigger than maxBytes
// (what it can be, for the message: "FinalBurn Neo's files"). onProgress as
// it comes, then onDone("") once it is whole on the
// disk, else onDone(why not), the server's answer first (Qt takes a 404 for
// an error too), then the file's (a disk full). What came of one the network
// cut short stays in path, with a note of what it is of, and the next
// download of the same file goes on from there (util/PartialDownload.h); of
// one that failed otherwise nothing stays. onAnswer, where there is one, is
// told the whole file's size (0: not said, or an answer without it) and how
// much of it is there before any more is written, and says why it is not to
// go on, "" when it is. context: the caller, which the download goes with.
// The reply, nullptr when path couldn't be written (onDone has been called);
// one that asked for the rest of a file may be followed by another that asks
// for all of it.
inline QNetworkReply *downloadToFile(QNetworkAccessManager *nam, const QUrl &url, const QString &path, int timeoutMs,
                                     qint64 maxBytes, const QString &what, QObject *context,
                                     const std::function<void(qint64 received, qint64 total)> &onProgress,
                                     const std::function<void(const QString &error)> &onDone,
                                     const std::function<QString(qint64 size, qint64 here)> &onAnswer = {}) {
    struct State {
        std::shared_ptr<QFile> file;
        std::unique_ptr<background::SteadyWrites> steady;
        bool writing = false;   // a piece of it
        bool over = false;      // the reply is, and what is left is dealt with
        qint64 here = 0;    // of the file, before what this request brings
        qint64 size = 0;
        bool asked = false;
        partial::Answer answer = partial::Answer::Other;
        bool writeFailed = false;
        QString stopped;    // onAnswer's reason
        bool writes() const { return answer == partial::Answer::Whole || answer == partial::Answer::Rest; }
    };
    auto state = std::make_shared<State>();
    QNetworkRequest request = requestFor(url, timeoutMs);
    // HTTP/1.1, where a reply no one reads holds its server back: Qt's HTTP/2
    // keeps all of it in memory.
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    state->here = partial::ask(&request, path);
    QNetworkReply *reply = nam->get(request);
    constexpr qint64 kAhead = 4 * 1024 * 1024;
    reply->setReadBufferSize(kAhead);
    // A piece on its way to the disk outlives the reply (the app closing).
    state->file = std::make_shared<QFile>(path);
    QFile *file = state->file.get();
    if (!file->open(state->here > 0 ? QIODevice::OpenMode(QIODevice::ReadWrite) : QIODevice::WriteOnly | QIODevice::Truncate)) {
        const QString error = QStringLiteral("%1 could not be written: %2").arg(file->fileName(), file->errorString());
        // Nothing listens to it yet: it goes here.
        reply->abort();
        reply->deleteLater();
        onDone(error);
        return nullptr;
    }
    // Before limitReply()'s, which may end it.
    QObject::connect(reply, &QNetworkReply::metaDataChanged, reply, [reply, file, url, state, onAnswer] {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (state->asked || (status >= 300 && status < 400))
            return;
        state->asked = true;
        state->answer = partial::answered(reply, file, url, state->here, &state->size);
        if (state->answer == partial::Answer::StartOver) {
            if (status == 206)
                reply->abort();
            return;
        }
        if (state->answer != partial::Answer::Rest)
            state->here = 0;
        if (onAnswer)
            state->stopped = onAnswer(state->size, state->here);
        if (!state->stopped.isEmpty())
            reply->abort();
    });
    limitReply(reply, maxBytes);
    // What came is written a piece after another, each once the one before is
    // on the disk. A write that fails (the disk full) stops the download, and
    // is why it failed: what was written last is checked too, as what came
    // before.
    auto *writer = new QFutureWatcher<bool>(reply);
    const auto writeOn = [reply, writer, state] {
        if (state->writing || state->over)
            return;
        const QByteArray data = reply->read(background::SteadyWrites::kPiece);
        if (data.isEmpty() || !state->writes())
            return;
        if (!state->steady)
            state->steady = std::make_unique<background::SteadyWrites>(*state->file);
        state->writing = true;
        writer->setFuture(QtConcurrent::run(background::pool(), [state, data] {
            background::quiet();
            return state->file->write(data) == data.size() && state->file->flush() && state->steady->wrote();
        }));
    };
    QObject::connect(writer, &QFutureWatcherBase::finished, reply, [reply, writer, state, writeOn] {
        if (state->over)
            return;
        state->writing = false;
        state->writeFailed = !writer->result();
        if (state->writeFailed)
            reply->abort();
        else
            writeOn();
    });
    QObject::connect(reply, &QNetworkReply::readyRead, reply, writeOn);
    QObject::connect(reply, &QNetworkReply::downloadProgress, context, [state, onProgress](qint64 received, qint64 total) {
        if (state->writes())
            onProgress(state->here + received, total > 0 ? state->here + total : total);
    });
    QObject::connect(reply, &QNetworkReply::finished, context, [=] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // The piece on its way, a moment's: nothing touches the file after.
        state->over = true;
        if (state->writing && !writer->result())
            state->writeFailed = true;
        // What is left of it, some megabytes at most. (Closed once it has
        // been given up on.)
        const QByteArray rest = reply->isOpen() ? reply->readAll() : QByteArray();
        const bool written = !state->writeFailed
                             && (!state->writes() || (file->write(rest) == rest.size() && file->flush()));
        // Before close(), which forgets it.
        const QString fileError = written ? QString() : file->errorString();
        const qint64 size = file->size();
        file->close();
        if (state->answer == partial::Answer::StartOver) {
            partial::remove(path);
            downloadToFile(nam, url, path, timeoutMs, maxBytes, what, context, onProgress, onDone, onAnswer);
            return;
        }
        const bool big = tooBig(reply, maxBytes);
        const bool notIt = state->answer == partial::Answer::Rest && reply->error() == QNetworkReply::NoError
                           && size != state->size;
        if (reply->error() == QNetworkReply::NoError && state->writes() && written && !notIt && state->stopped.isEmpty()) {
            partial::forget(path);
            onDone(QString());
            return;
        }
        if (big || !written || notIt || !state->stopped.isEmpty())
            partial::remove(path);
        else
            partial::settle(path, status);
        const QString host = reply->url().host();
        onDone(!state->stopped.isEmpty()          ? state->stopped
               : big                              ? QStringLiteral("%1 sent more than %2 can be").arg(host, what)
               : status != 0 && !state->writes()  ? QStringLiteral("%1 answered %2").arg(host).arg(status)
               : !written                         ? fileError
               : notIt                            ? QStringLiteral("%1 sent another file's rest").arg(host)
               : reply->error() == QNetworkReply::OperationCanceledError ? QStringLiteral("%1 stopped answering").arg(host)
                                                  : reply->errorString());
    });
    return reply;
}

// A badge's name as RetroAchievements gives it, and as it goes in a path.
inline bool isBadgeName(const QString &name) {
    static const QRegularExpression valid(QRegularExpression::anchoredPattern(QStringLiteral("[0-9A-Za-z]{1,32}")));
    return valid.match(name).hasMatch();
}

// A picture: a PNG or a JPEG, as its first bytes say.
inline bool isPicture(const QByteArray &data) {
    return data.startsWith("\x89PNG\r\n\x1a\n") || data.startsWith("\xff\xd8\xff");
}

// A server's pictures downloaded one at a time, in the order they were
// asked for (RetroAchievements' media server, ArcadeDB's): each one's done
// with what it holds, a picture (isPicture()) of limit at most, or nothing
// (empty) when it couldn't be had. Nothing is asked while the server's pause
// lasts (pausedUntil, its owner's); an answer asking for one
// (asksForAPause()) goes to onPause, which sets the pause and says whether
// the file is asked for again after it (tried: how many times it was before
// for that reason), else it is had as nothing. context: the server's
// object, which the queue is a member of and its downloads go with.
class MediaQueue {
public:
    using Done = std::function<void(const QByteArray &data)>;
    using OnPause = std::function<bool(QNetworkReply *reply, int status, const QString &name, int tried)>;

    // server: whose files they are, as the log says it ("ArcadeDB's").
    MediaQueue(QObject *context, QNetworkAccessManager *nam, int timeoutMs, const char *server,
               const QDateTime *pausedUntil, OnPause onPause)
        : m_context(context), m_nam(nam), m_timeoutMs(timeoutMs), m_server(server), m_pausedUntil(pausedUntil),
          m_onPause(std::move(onPause)) {}
    MediaQueue(const MediaQueue &) = delete;
    MediaQueue &operator=(const MediaQueue &) = delete;

    // url downloaded after those asked for before it; name: what the log
    // calls it.
    void add(const QUrl &url, qint64 limit, const QString &name, const Done &done) {
        m_queue.append({ url, limit, name, done, 0 });
        next();
    }

private:
    struct Item {
        QUrl url;
        qint64 limit = 0;
        QString name;
        Done done;
        int tried = 0;
    };

    void next() {
        if (m_reply || m_queue.isEmpty())
            return;
        const QDateTime now = QDateTime::currentDateTimeUtc();
        if (m_pausedUntil->isValid() && *m_pausedUntil > now) {
            // The next file once the pause is over.
            QTimer::singleShot(static_cast<int>(std::max<qint64>(1, now.msecsTo(*m_pausedUntil))), m_context,
                               [this] { next(); });
            return;
        }
        const Item item = m_queue.takeFirst();
        m_reply = m_nam->get(requestFor(item.url, m_timeoutMs));
        QNetworkReply *reply = m_reply;
        limitReply(reply, item.limit);
        QObject::connect(reply, &QNetworkReply::finished, m_context, [this, reply, item] {
            reply->deleteLater();
            m_reply = nullptr;
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (asksForAPause(status) && m_onPause(reply, status, item.name, item.tried)) {
                Item again = item;
                ++again.tried;
                m_queue.prepend(again);
                next();
                return;
            }
            QByteArray data;
            if (reply->error() == QNetworkReply::NoError)
                data = reply->readAll();
            if (data.size() > item.limit || !isPicture(data)) {
                qWarning("[Arcade] %s %s could not be downloaded (HTTP %d, error %d)", m_server, qPrintable(item.name),
                         status, int(reply->error()));
                data.clear();
            }
            item.done(data);
            next();
        });
    }

    QObject *m_context;
    QNetworkAccessManager *m_nam;
    int m_timeoutMs;
    const char *m_server;
    const QDateTime *m_pausedUntil;
    OnPause m_onPause;
    QList<Item> m_queue;
    QNetworkReply *m_reply = nullptr;   // the download under way
};

} // namespace arcadehttp
