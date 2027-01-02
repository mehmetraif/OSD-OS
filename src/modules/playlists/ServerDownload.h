#pragma once

#include <QNetworkRequest>
#include <QObject>
#include <QPointer>
#include <QString>

class QThread;

// One download from a media server (MediaServer::downloadRequest), on a
// thread of its own: the reply is read and the file written there, so a
// server faster than the card never holds the app's thread (the kernel
// pauses whoever writes while the card catches up, and that is minutes for a
// film). The bytes go to <base>.part, synced to the card and renamed to
// <base>.<extension> only when complete. An existing good file survives
// failure. The extension is what the server's reply says the file is (its
// Content-Disposition name, else its type).
//
// One cut short (the network gone, the app ended) keeps its part file, with a
// note of what it is of beside it (<base>.part.json), and the next one of the
// same base carries on from there: the server is asked for the rest, of that
// same copy (Range and If-Range), and its answer is held against the note. A
// server that sends the whole file, has another copy by now or names its
// copies by nothing has it all sent again.
//
// A transfer that stops moving for half a minute fails, and
// so does one that runs more than a megabyte past the size the server
// announced, or that would leave less than 200 MB free on the folder's volume
// (checked as it starts and every 16 MB written): those two keep nothing. The
// server's own TLS allowances apply (ServerTrust.h). Reports on the app's
// thread; deletes itself once it has.
//
//     auto *download = ServerDownload::start(server->downloadRequest(id), base, this);
//     connect(download, &ServerDownload::progress, …);
//     connect(download, &ServerDownload::finished, …);
class ServerDownload : public QObject {
    Q_OBJECT
public:
    static ServerDownload *start(const QNetworkRequest &request, const QString &base, QObject *parent);

    // Ends it, keeping its part file to carry on from; finished() doesn't
    // follow.
    void cancel();
    // Ends it for good: its part file goes too.
    void discard();

    // Whether writing still more leaves the folder's volume the 200 MB a
    // download must leave (yt-dlp's too, PlaylistsBackend); "" where it does,
    // or where its free space can't be read, else why not. Any thread's.
    static QString noRoom(const QString &folder, qint64 more);
    // For tests: that free space (a negative value brings the 200 MB back).
    static void setFreeSpaceFloor(qint64 bytes);

    // Once finished() says there was no room for it: the size of the whole
    // file, as far as it is known. 0 for any other end.
    qint64 needs() const { return m_needs; }

signals:
    void progress(int percent);
    // reason is "not allowed" for a 401 or 403, else the network's error, or
    // why the file couldn't be written ("larger than the server said it
    // was", "not enough free space: less than 200 MB would be left"). mayPass says a failure may pass by
    // itself, so that trying again later is worth it: the network's, or the
    // server's own trouble (a 5xx), not what the server refuses or hasn't (a
    // 4xx), nor a file that couldn't be written.
    void finished(bool ok, const QString &finalPath, const QString &reason, bool mayPass);

private:
    explicit ServerDownload(QObject *parent);
    ~ServerDownload() override;
    void giveUp(bool keep);

    QPointer<QObject> m_worker;
    bool m_cancelled = false;
    qint64 m_needs = 0;
};
