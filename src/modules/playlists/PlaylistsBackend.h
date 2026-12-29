#pragma once
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QVariant>

class AppCore;
class AsyncDirectoryCache;
class LocalFilesBackend;
class MediaServer;
class QProcess;
class QTimer;
class ServerDownload;
class YouTubeBackend;

// The Playlists module: lists of videos from other modules, played as one, in
// order or shuffled.
//
// A playlist is ONLINE or OFFLINE. An online one plays each video from where
// it lives: a file from Local Files, a YouTube video through yt-dlp, a
// Jellyfin or Emby item streamed from its server. An offline one plays only
// what is on the device: Local Files' files as they are, and a copy of every
// other video, downloaded once into the download folder (download_folder,
// else Local Files' folder's "Playlists") and shared by every offline
// playlist it is in, so a video is never fetched twice. Only sources that can
// download go on an offline list, and only sources mpv plays go on any (not
// Netflix or Prime Video). The servers are MediaServers (Jellyfin, Emby):
// the module never minds which it has.
//
// Kept in <data>/playlists.json:
//   { "playlists": [ { id, name, kind: "online"|"offline", order: "inorder"|
//                      "shuffle", items: [ { id, module, key, title, source } ],
//                      resume: { itemId, positionMs } } ],
//     "downloads": { key: { path, state: "done"|"failed", reason, folder,
//                           lasting, needs } } }
// lasting (true) is a failure no later try would mend, and needs the bytes a
// download there was no room for takes: both only on a failed one.
// An item's key names the video whatever list it is on: "local:<path>",
// "youtube:<videoId>", "jellyfin:<itemId>", "emby:<itemId>".
class PlaylistsBackend : public QObject {
    Q_OBJECT
public:
    PlaylistsBackend(const QString &dataRoot, AppCore *appCore, LocalFilesBackend *localFiles,
                     YouTubeBackend *youtube, const QHash<QString, MediaServer *> &servers,
                     QObject *parent = nullptr);
    ~PlaylistsBackend() override;

    // [{ id, name, kind, order, count, ready }]: ready is how many of an
    // offline list's videos are on the device.
    Q_INVOKABLE QVariantList playlists() const;
    // { id, name, kind, order, items: [{ id, module, key, title, source,
    // state, percent, reason }] }, state being "ready", "queued",
    // "downloading", "failed" or "missing" (a file gone, a server signed out
    // of); key names the download (downloadProgress). Whether a file is there
    // is as it was last looked at, and there where it never was: asking has
    // it looked at off the app's thread, and playlistsChanged comes where
    // that found otherwise.
    Q_INVOKABLE QVariantMap playlist(const QString &id) const;
    Q_INVOKABLE QString createPlaylist(const QString &name, const QString &kind);
    Q_INVOKABLE void renamePlaylist(const QString &id, const QString &name);
    Q_INVOKABLE void deletePlaylist(const QString &id);
    Q_INVOKABLE void setOrder(const QString &id, const QString &order);

    // Whether a module's videos can go on a list.
    Q_INVOKABLE bool supports(const QString &moduleId) const;
    // Puts an entry as its module has it (a tree's entry, a server's item) on
    // a list: { ok, reason ("unsupported", "duplicate", "unknown"), title,
    // downloading (whether it is now to be downloaded) }.
    Q_INVOKABLE QVariantMap addEntry(const QString &playlistId, const QString &moduleId,
                                     const QVariantMap &entry);
    Q_INVOKABLE void removeItem(const QString &playlistId, const QString &itemId);
    Q_INVOKABLE void moveItem(const QString &playlistId, const QString &itemId, int delta);
    // Tries a list's failed downloads again.
    Q_INVOKABLE void retryDownloads(const QString &playlistId);

    // Writes what plays into an m3u, in the order it plays (shuffled, for a
    // list that is, fromItemId first), and says how: { file, count, youtube
    // (whether yt-dlp is needed), images (whether a still image is on it),
    // startIndex (fromItemId's place, -1 for none), resumeIndex and resumeMs
    // (where a list in order stopped, -1 / 0 for none or when played from
    // fromItemId) }. What can't play (a file gone, a server signed out of, a
    // download not done) is left out. { error } when the m3u couldn't be
    // written (a full card): nothing is played. Nor with no file, where none
    // of the list can play, or not fromItemId: nothing is written then, and
    // the last m3u stays for a session that may be playing it.
    Q_INVOKABLE QVariantMap prepare(const QString &playlistId, const QString &fromItemId = QString());
    // Where a list stopped: a place in the m3u of the last prepare().
    Q_INVOKABLE void savePosition(const QString &playlistId, int index, int positionMs);
    Q_INVOKABLE void clearPosition(const QString &playlistId);
    // How far into its video the list stopped (0 for none).
    Q_INVOKABLE int savedPositionMs(const QString &playlistId) const;

    Q_INVOKABLE QString downloadFolder() const;

    // A server's folders for the module's own tree (ADD VIDEOS), as the
    // server lists them for this user (MediaServer::browse): parentId "" for
    // the libraries, "resume" and "nextup" for what is being watched. The
    // tree's entries, { name, path (under, then the item's id), isFolder }
    // and of a video its module and the backend's item (kind: "video",
    // module, entry), in a RowList, as a library can hold thousands; or
    // undefined while they are on their way (when preview, only those already
    // here: no request), then serverListingReady. forgetListings() has them
    // all asked for again.
    Q_INVOKABLE QVariant serverListing(const QString &moduleId, const QString &parentId, const QString &under,
                                       bool preview = false);
    // Whether the server gave no answer to the last request for a folder,
    // which is listed empty until it is asked for again.
    Q_INVOKABLE bool serverListingFailed(const QString &moduleId, const QString &parentId) const;
    Q_INVOKABLE void forgetListings();

    // Held while a game plays: no download runs beside it (setHeld()).
    void setHeld(bool held);

signals:
    void playlistsChanged();
    void serverListingReady(const QString &moduleId, const QString &parentId);
    // A download under way: its percent.
    void downloadProgress(const QString &key, int percent);

public slots:
    void onSettingChanged(const QString &moduleId, const QString &key, const QVariant &value);

private:
    friend class PlaylistsTest;
    quint64 m_flushGeneration = 0;
    // The download under way: yt-dlp's process, or a server's file on its
    // own thread.
    struct Active {
        QString key;
        QPointer<QProcess> process;
        QPointer<ServerDownload> download;
        QString finalPath;
        QString reason;
        // The download folder it was started in: what it leaves is there,
        // whatever Download Folder says by the time it ends.
        QString folder;
        int percent = 0;
        // The finished file is on its way to the card (finish()).
        bool flushing = false;
        // Its failure may pass by itself (the network's, as the download
        // says: ServerDownload's mayPass, or yt-dlp's own): tried again
        // after a while (retryFailed()).
        bool mayPass = false;
        // It fails so whatever is tried (ytdlp::lasting()): asked for again
        // only by Retry Downloads.
        bool lasting = false;
        // The folder's volume had no room for it: it waits for some, and
        // needs this many bytes in all, as far as is known.
        bool noRoom = false;
        qint64 needs = 0;
        // yt-dlp's: whether ffmpeg puts its picture and sound together into
        // a file of their size, and the size of the one it is fetching and
        // of those it has.
        bool merges = false;
        qint64 stream = 0;
        qint64 streamsDone = 0;
    };

    void load();
    void save() const;
    int indexOf(const QString &id) const;
    QJsonObject itemByKey(const QString &key) const;
    QJsonObject itemFor(const QString &moduleId, const QVariantMap &entry) const;
    QString itemState(const QJsonObject &item, const QString &kind, int *percent,
                      QString *reason) const;
    QString playableUrl(const QJsonObject &item, const QString &kind) const;

    // A file on the disk: there, gone from its folder, or away with its
    // folder (the drive it is on taken out).
    enum class Presence { There, Gone, Away };
    static Presence presenceOf(const QString &path);
    // As last looked at, for the pages: a disk that sleeps, or a share that
    // doesn't answer, never holds the app up. Has it looked at again
    // (lookAtFiles()).
    Presence fileSeen(const QString &path) const;
    // As it is, which may wait for the disk: for what is about to play, or to
    // be fetched.
    Presence fileNow(const QString &path) const;
    void lookAtFiles();
    void filesLookedAt(const QString &folder);

    // A finished download's file, there or not; "" for one that isn't done.
    QString finishedPath(const QString &key) const;
    // A download's file, once it is done and the file is there; "" otherwise.
    QString downloadedPath(const QString &key) const;
    // A finished download whose folder isn't there: the drive it is on away.
    bool    downloadAway(const QString &key) const;
    // Every item of every offline list, in the lists' order.
    QList<QJsonObject> offlineItems() const;
    bool referencedOffline(const QString &key) const;
    // Downloads no offline list wants any more: stopped, their files deleted.
    void dropUnreferenced();

    void queueOfflineItems();
    // Queues again the downloads that failed in a way that may pass (no
    // network yet after a power cut, a server still starting), a while after
    // they did, or there was no room for (tried once there is). Not those
    // that fail whatever the network does (refused, signed out, no yt-dlp, a
    // video that is gone, a folder or a card that can't be written).
    void retryFailed();
    // Whether it is to be downloaded (not when on the device already).
    bool enqueue(const QString &key);
    void startNext();
    void startYouTube(const QString &key, const QJsonObject &item);
    void startServer(const QString &key, const QJsonObject &item);
    // yt-dlp's progress on the file it is fetching, against the room left:
    // the rest of it, and the file ffmpeg makes of picture and sound.
    void watchRoom(const QString &folder, double percent, qint64 size);
    // No room for the yt-dlp under way: ended, and why kept for finish().
    void stopForRoom(const QString &why);
    // What the failure of the yt-dlp under way means for a later try.
    void judgeFailure(const QString &folder);
    // The download under way is over: its file flushed to the card, then
    // recorded (record), or its failure recorded at once.
    void finish(bool ok);
    void record(bool ok);
    // Fails the download under way, on the next tick: finish() ends it, so
    // not from inside whatever started it.
    void failLater(const QString &reason);
    void cancel(const QString &key);
    // Ends the download under way; for good, a server's leaves nothing
    // (yt-dlp's files are cancel()'s to remove, once it has ended).
    void stopActive(bool forGood = false);
    void pauseDownloads();
    bool m_held = false;     // a game is playing: no download starts (setHeld())
    bool moduleEnabled() const;
    QString sourceFolder(const QString &name) const;
    // Whether a download can go in the folder; if not, it fails, saying so.
    bool writable(const QString &folder);
    // What a download cut short left in the download folder it ran in
    // (Active's folder, a failed one's record's); how many bytes it was.
    qint64 removePartials(const QString &key, const QString &folder) const;
    // The download folder a failed download ran in, as its record has it;
    // the one now chosen for a record from before it was kept.
    QString failedFolder(const QString &key) const;
    // What servers' downloads cut short left in their folders for no one to
    // carry on from: the part file of a film no offline list has any more,
    // and temporary files the power going left. Deleted as the lists are
    // queued (15 s after the start, the module turned on, Retry Downloads),
    // unless a server's download is under way.
    void removeStaleTemporaries() const;
    // A list's m3us, all but the one named keep.
    void removeM3us(const QString &playlistId, const QString &keep = QString()) const;

    QString m_dataRoot;
    AppCore *m_appCore = nullptr;
    LocalFilesBackend *m_localFiles = nullptr;
    YouTubeBackend *m_youtube = nullptr;
    // By module id.
    QHash<QString, MediaServer *> m_servers;

    QList<QJsonObject> m_playlists;
    QHash<QString, QJsonObject> m_downloads;
    // The files the pages asked about: what was last found of each, those to
    // look at again, by their folder, and the folders being looked in.
    mutable QHash<QString, Presence> m_files;
    mutable QHash<QString, QSet<QString>> m_toLookAt;
    QSet<QString> m_lookingIn;
    QTimer *m_lookTimer = nullptr;
    AsyncDirectoryCache *m_looks = nullptr;
    // What the last prepare() put in each list's m3u, by item id.
    QHash<QString, QStringList> m_prepared;
    // Numbers each prepare()'s m3u.
    int m_serial = 0;

    // serverListing()'s, by "<moduleId>|<parentId>", as the servers' backends
    // give them, those on their way, and when those that failed did.
    static QVariant serverRows(const QVariantList &items, const QString &moduleId, const QString &parentId,
                               const QString &under);
    QHash<QString, QVariantList> m_listings;
    QSet<QString> m_listingsPending;
    QHash<QString, qint64> m_listingsFailedAt;
    int m_listingsEpoch = 0;

    QStringList m_queue;
    Active m_active;
    // The failed downloads retryFailed() tries again, the timer that has it
    // do so, and how long it waits (longer each time they fail again).
    QSet<QString> m_retryKeys;
    QTimer *m_retryTimer = nullptr;
    int m_retryMs = 0;
};
