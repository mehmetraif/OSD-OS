#include "AppCore.h"
#include "modules/playlists/MediaServer.h"
#include "modules/playlists/PlaylistsBackend.h"
#include "modules/playlists/ServerDownload.h"
#include "modules/youtube/YouTubeBackend.h"
#include "util/AtomicFile.h"
#include "util/RowList.h"
#include "util/YtDlpError.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStorageInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include <csignal>
#include <sys/resource.h>

// A playlist's m3u (PlaylistsBackend::prepare): owner-only, written whole,
// the one before removed once it is; one that can't be written (a full card)
// says so, plays nothing, and leaves the one before. And an offline list's
// downloads: only while the module is on, what a server's download cut
// short by the power going left in its folder cleared as they start, one
// that failed for the network tried again once a while has passed, one there
// is no room for waiting until there is, and one that can never come (a
// private video) left alone. And a playlists.json that can't be read, kept
// aside.

// A media server signed in to, whose downloads are asked of url.
class StandInServer : public MediaServer {
public:
    QUrl url;
    bool signedIn() const override { return true; }
    QNetworkRequest downloadRequest(const QString &itemId) const override {
        QUrl item = url;
        item.setPath(QStringLiteral("/Items/") + itemId + QStringLiteral("/Download"));
        return QNetworkRequest(item);
    }
    QString streamUrl(const QString &) const override { return {}; }
    // Its folders: no answer while down.
    bool down = false;
    QVariantList items{ QVariantMap{ { "itemId", "7" }, { "title", "Films" }, { "isFolder", true } } };
    int browsed = 0;
    void browse(const QString &, QObject *context, std::function<void(bool, const QVariantList &)> done) override {
        ++browsed;
        QTimer::singleShot(0, context, [ok = !down, items = items, done] { done(ok, ok ? items : QVariantList()); });
    }
};

class PlaylistsTest : public QObject {
    Q_OBJECT

    static bool exists(const QString &path) { return QFileInfo::exists(path); }
    static QByteArray contents(const QString &path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
    // A stand-in for yt-dlp in the data folder's bin: each start counted in
    // its `starts` file, the folder it is to write in as $dir, then body.
    static bool standInYtDlp(const QString &data, const QByteArray &body) {
        const QString ytdlp = data + QStringLiteral("/bin/yt-dlp");
        return QDir().mkpath(data + QStringLiteral("/bin"))
            && writeFileAtomically(ytdlp, "#!/bin/sh\n"
                                          "bin=\"$(dirname \"$0\")\"\n"
                                          "echo start >> \"$bin/starts\"\n"
                                          "while [ $# -gt 0 ]; do [ \"$1\" = -o ] && dir=\"$(dirname \"$2\")\"\n"
                                          "[ \"$1\" = --windows-filenames ] && windows=1; shift; done\n"
                                          // As yt-dlp's sanitize_path() has the folders' names then.
                                          "[ -n \"$windows\" ] && dir=\"$(printf %s \"$dir\" | tr '<>:\"|\\\\?*' '########')\"\n"
                                              + body)
            && QFile::setPermissions(ytdlp, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }
    static qsizetype ytDlpStarts(const QString &data) {
        return contents(data + QStringLiteral("/bin/starts")).count('\n');
    }
    static QVariantMap firstItem(const PlaylistsBackend &playlists, const QString &list) {
        return playlists.playlist(list).value(QStringLiteral("items")).toList().value(0).toMap();
    }
    static QString clipOn(PlaylistsBackend &playlists) {
        const QString id = playlists.createPlaylist(QStringLiteral("Away"), QStringLiteral("offline"));
        return playlists.addEntry(id, QStringLiteral("com.osdos.youtube"),
                                  { { QStringLiteral("videoId"), QStringLiteral("aqz-KE-bpKQ") },
                                    { QStringLiteral("title"), QStringLiteral("Clip") } })
                       .value(QStringLiteral("ok")).toBool() ? id : QString();
    }

private slots:
    void m3u() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QString film = data.path() + QStringLiteral("/film.mkv");
        QVERIFY(writeFileAtomically(film, "film"));
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr, {});
        const QString id = playlists.createPlaylist(QStringLiteral("Films"), QStringLiteral("online"));
        QVERIFY(playlists.addEntry(id, QStringLiteral("com.osdos.local_files"),
                                   { { QStringLiteral("path"), film }, { QStringLiteral("name"), QStringLiteral("Film") } })
                    .value(QStringLiteral("ok")).toBool());
        const QDir folder(data.path() + QStringLiteral("/playlists"));

        const QVariantMap first = playlists.prepare(id);
        QCOMPARE(first.value(QStringLiteral("count")).toInt(), 1);
        const QString path = first.value(QStringLiteral("file")).toString();
        QFile written(path);
        QVERIFY(written.open(QIODevice::ReadOnly));
        QCOMPARE(written.readAll(), QByteArray("#EXTM3U\n#EXTINF:-1,Film\n") + film.toUtf8() + '\n');
        QCOMPARE(QFileInfo(path).permissions() & ~(QFileDevice::ReadUser | QFileDevice::WriteUser),
                 QFileDevice::ReadOwner | QFileDevice::WriteOwner);

        // Played again: a new one, the one before gone.
        const QString second = playlists.prepare(id).value(QStringLiteral("file")).toString();
        QVERIFY(second != path);
        QCOMPARE(folder.entryList({ QStringLiteral("*.m3u") }, QDir::Files),
                 QStringList({ QFileInfo(second).fileName() }));

        // A full card: nothing can be written, so nothing is played, and the
        // one before stays. (A file size limit, which holds for root too.)
        std::signal(SIGXFSZ, SIG_IGN);
        rlimit limit{};
        QCOMPARE(getrlimit(RLIMIT_FSIZE, &limit), 0);
        const rlimit full{ 1, limit.rlim_max };
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &full), 0);
        const QVariantMap failed = playlists.prepare(id);
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &limit), 0);
        QVERIFY(!failed.contains(QStringLiteral("file")));
        QVERIFY(failed.value(QStringLiteral("error")).toString().startsWith(QStringLiteral("The list could not be written")));
        QCOMPARE(folder.entryList({ QStringLiteral("*.m3u") }, QDir::Files),
                 QStringList({ QFileInfo(second).fileName() }));

        // A playlist of Local Files' own isn't put on one: mpv would play it
        // as the videos in it, and the places after it would be off.
        for (const QString &name : { QStringLiteral("mix.m3u"), QStringLiteral("Mix.M3U8") }) {
            const QString list = data.path() + QLatin1Char('/') + name;
            QVERIFY(writeFileAtomically(list, "#EXTM3U\n" + film.toUtf8() + "\n" + film.toUtf8() + "\n"));
            QCOMPARE(playlists.addEntry(id, QStringLiteral("com.osdos.local_files"),
                                        { { QStringLiteral("path"), list }, { QStringLiteral("name"), name } })
                         .value(QStringLiteral("reason")).toString(),
                     QStringLiteral("unsupported"));
        }
        QCOMPARE(playlists.prepare(id).value(QStringLiteral("count")).toInt(), 1);
    }

    // PLAY FROM HERE on a video that can't play yet, and a list with nothing
    // that can: no m3u is written, and the one before stays, as the list may
    // be playing from it behind the menus, its places still those of the
    // videos on it though another has come on the device since.
    void nothingToPlayLeavesTheLastM3u() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr, {});
        const QString id = playlists.createPlaylist(QStringLiteral("Films"), QStringLiteral("online"));
        QStringList films, ids;
        for (const char *name : { "a", "b", "c" }) {
            films << data.path() + QLatin1Char('/') + QLatin1String(name) + QStringLiteral(".mkv");
            QVERIFY(writeFileAtomically(films.last(), "film"));
            QVERIFY(playlists.addEntry(id, QStringLiteral("com.osdos.local_files"),
                                       { { "path", films.last() }, { "name", QLatin1String(name) } })
                        .value(QStringLiteral("ok")).toBool());
        }
        const QVariantList items = playlists.playlist(id).value(QStringLiteral("items")).toList();
        for (const QVariant &item : items)
            ids << item.toMap().value(QStringLiteral("id")).toString();
        // The second not there: the list plays the first and the third.
        QVERIFY(QFile::remove(films.at(1)));
        const QString playing = playlists.prepare(id).value(QStringLiteral("file")).toString();
        const QByteArray list = contents(playing);
        QVERIFY(list.contains(films.at(2).toUtf8()) && !list.contains(films.at(1).toUtf8()));

        const QVariantMap refused = playlists.prepare(id, ids.at(1));
        QVERIFY(!refused.contains(QStringLiteral("file")));
        QVERIFY(!refused.contains(QStringLiteral("error")));
        QCOMPARE(refused.value(QStringLiteral("startIndex")).toInt(), -1);
        QCOMPARE(contents(playing), list);
        QVERIFY(QFile::remove(films.at(0)));
        QVERIFY(QFile::remove(films.at(2)));
        const QVariantMap empty = playlists.prepare(id);
        QVERIFY(!empty.contains(QStringLiteral("file")));
        QCOMPARE(empty.value(QStringLiteral("count")).toInt(), 0);
        QCOMPARE(contents(playing), list);
        for (const QString &film : std::as_const(films))
            QVERIFY(writeFileAtomically(film, "film"));
        // The third, its place in what plays the second.
        playlists.savePosition(id, 1, 60000);
        const QVariantMap again = playlists.prepare(id);
        QCOMPARE(again.value(QStringLiteral("resumeIndex")).toInt(), 2);
        QCOMPARE(again.value(QStringLiteral("resumeMs")).toInt(), 60000);
        QVERIFY(!exists(playing));
        QCOMPARE(playlists.prepare(id, ids.at(1)).value(QStringLiteral("startIndex")).toInt(), 1);
    }

    // A server's folder that doesn't come is listed empty and said to have
    // failed, and is asked for again a while later; one that came isn't.
    void serverFolderThatDidNotCome() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QString jellyfin = QStringLiteral("com.osdos.jellyfin");
        const QString under = QStringLiteral("jf");
        StandInServer server;
        server.down = true;
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr, { { jellyfin, &server } });
        QSignalSpy ready(&playlists, &PlaylistsBackend::serverListingReady);
        QVERIFY(!playlists.serverListing(jellyfin, QString(), under).isValid());
        QVERIFY(!playlists.serverListingFailed(jellyfin, QString()));
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 5000);
        QVERIFY(playlists.serverListing(jellyfin, QString(), under).toList().isEmpty());
        QVERIFY(playlists.serverListingFailed(jellyfin, QString()));
        QVERIFY(!playlists.serverListingFailed(jellyfin, QStringLiteral("resume")));
        QCOMPARE(server.browsed, 1);

        server.down = false;
        for (qint64 &failed : playlists.m_listingsFailedAt)
            failed -= 60000;
        QVERIFY(!playlists.serverListing(jellyfin, QString(), under).isValid());
        QVERIFY(!playlists.serverListingFailed(jellyfin, QString()));
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 2, 5000);
        QCOMPARE(playlists.serverListing(jellyfin, QString(), under).toList().size(), 1);
        QVERIFY(!playlists.serverListingFailed(jellyfin, QString()));
        QCOMPARE(server.browsed, 2);
    }

    // A server's folder as the tree has it: each entry's path under the
    // server's own, a video with its module and the item as the server's
    // backend gives it, an episode with its number in its season and with its
    // show out of it.
    void serverFolderInTheTree() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QString jellyfin = QStringLiteral("com.osdos.jellyfin");
        const QVariantMap episode{ { "itemId", "9" }, { "title", "Pilot" }, { "type", "episode" }, { "index", 1 },
                                   { "grandparentTitle", "Show" } };
        StandInServer server;
        server.items = { QVariantMap{ { "itemId", "7" }, { "title", "Season 2" }, { "isFolder", true } }, episode };
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr, { { jellyfin, &server } });
        QSignalSpy ready(&playlists, &PlaylistsBackend::serverListingReady);
        const auto listed = [&](const QString &folder) {
            playlists.serverListing(jellyfin, folder, QStringLiteral("jf"));
            const bool came = ready.wait(5000);
            const RowList rows = playlists.serverListing(jellyfin, folder, QStringLiteral("jf")).value<RowList>();
            return came ? rows : RowList();
        };
        const RowList season = listed(QStringLiteral("5"));
        QCOMPARE(season.length(), 2);
        QCOMPARE(season.at(0).toMap(), (QVariantMap{ { "name", "Season 2" }, { "path", "jf:7" }, { "isFolder", true } }));
        QCOMPARE(season.at(1).toMap(), (QVariantMap{ { "name", "1. Pilot" }, { "path", "jf:item:9" },
                                                     { "isFolder", false }, { "kind", "video" }, { "module", jellyfin },
                                                     { "entry", episode } }));
        QCOMPARE(season.first(QStringLiteral("isFolder")), 0);
        QCOMPARE(season.indexOf(QStringLiteral("path"), QStringLiteral("jf:item:9")), 1);
        QCOMPARE(season.longest(QStringLiteral("name"), 5).size(), 2);
        QCOMPARE(listed(QStringLiteral("nextup")).at(1).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Show - Pilot"));
    }

    // An offline list's downloads only while the module is on: off, a video
    // put on one waits in the queue; turned on, the queue goes on. (No
    // yt-dlp to run here, so the download it starts fails at once, saying so.)
    void downloadsOnlyWhileOn() {
        QTemporaryDir app;
        QTemporaryDir data;
        QVERIFY(app.isValid() && data.isValid());
        QVERIFY(QDir().mkpath(app.path() + QStringLiteral("/modules/playlists")));
        QVERIFY(writeFileAtomically(app.path() + QStringLiteral("/modules/playlists/manifest.json"),
                                    R"({"id": "com.osdos.playlists", "entry_point_qml": "views/Root.qml",
                                        "settings": [{"key": "enabled", "type": "toggle", "default": "ON"}]})"));
        QVERIFY(writeFileAtomically(data.path() + QStringLiteral("/config.json"),
                                    R"({"modules": {"com.osdos.playlists": {"enabled": false}}})"));
        const QByteArray path = qgetenv("PATH");
        const auto restore = qScopeGuard([&path] { qputenv("PATH", path); });
        qputenv("PATH", data.path().toUtf8());   // no yt-dlp

        AppCore core(app.path(), data.path());
        QVERIFY(!core.is_module_enabled(QStringLiteral("com.osdos.playlists")));
        PlaylistsBackend playlists(data.path(), &core, nullptr, nullptr, {});
        connect(&core, &AppCore::moduleSettingChanged, &playlists, &PlaylistsBackend::onSettingChanged);
        const QString id = playlists.createPlaylist(QStringLiteral("Away"), QStringLiteral("offline"));
        QVERIFY(playlists.addEntry(id, QStringLiteral("com.osdos.youtube"),
                                   { { QStringLiteral("videoId"), QStringLiteral("aqz-KE-bpKQ") },
                                     { QStringLiteral("title"), QStringLiteral("Film") } })
                    .value(QStringLiteral("ok")).toBool());
        const auto state = [&]() {
            return playlists.playlist(id).value(QStringLiteral("items")).toList().value(0).toMap();
        };
        QTest::qWait(200);
        QCOMPARE(state().value(QStringLiteral("state")).toString(), QStringLiteral("queued"));

        QVERIFY(core.save_setting(QStringLiteral("com.osdos.playlists"), QStringLiteral("enabled"), true));
        QTRY_COMPARE(state().value(QStringLiteral("state")).toString(), QStringLiteral("failed"));
        QCOMPARE(state().value(QStringLiteral("reason")).toString(), QStringLiteral("no yt-dlp"));
    }

    // No download beside a game: while one plays (setHeld(), which main.cpp
    // sets from the Arcade module's running) a video put on an offline list
    // waits in the queue, and the queue goes on once the game has ended.
    void downloadsWaitForAGame() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QByteArray path = qgetenv("PATH");
        const auto restore = qScopeGuard([&path] { qputenv("PATH", path); });
        qputenv("PATH", data.path().toUtf8());   // no yt-dlp: a download that starts fails at once

        PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr, {});
        playlists.setHeld(true);
        const QString id = playlists.createPlaylist(QStringLiteral("Away"), QStringLiteral("offline"));
        QVERIFY(playlists.addEntry(id, QStringLiteral("com.osdos.youtube"),
                                   { { QStringLiteral("videoId"), QStringLiteral("aqz-KE-bpKQ") },
                                     { QStringLiteral("title"), QStringLiteral("Film") } })
                    .value(QStringLiteral("ok")).toBool());
        const auto state = [&]() {
            return playlists.playlist(id).value(QStringLiteral("items")).toList().value(0).toMap();
        };
        QTest::qWait(200);
        QCOMPARE(state().value(QStringLiteral("state")).toString(), QStringLiteral("queued"));
        playlists.setHeld(false);
        QTRY_COMPARE(state().value(QStringLiteral("state")).toString(), QStringLiteral("failed"));
    }

    // What a server's download cut short by the power going left in its
    // folder, the temporary file it was writing (the film's name with six
    // letters after it, where the filesystem has no unnamed files: exFAT),
    // is deleted as the downloads start, and so is the part file of a film no
    // offline list has any more. The films themselves, a file of the user's
    // own, the part file of a film that is still to come and yt-dlp's, which
    // they carry on from, stay.
    void leftoversOfADownloadCutShortAreCleared() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QString folder = data.path() + QStringLiteral("/media/Playlists");
        QVERIFY(QDir().mkpath(folder + QStringLiteral("/Jellyfin")));
        QVERIFY(QDir().mkpath(folder + QStringLiteral("/YouTube")));
        const QString film = folder + QStringLiteral("/Jellyfin/Film [abc123].mkv");
        const QStringList left{ film + QStringLiteral(".RkYmKP"),
                                folder + QStringLiteral("/Jellyfin/Another Film [def456].mp4.MZbRcq"),
                                folder + QStringLiteral("/Jellyfin/Film [abc123].part.json.QwErTy"),
                                folder + QStringLiteral("/Jellyfin/Another Film [def456].part"),
                                folder + QStringLiteral("/Jellyfin/Another Film [def456].part.json") };
        const QStringList kept{ film,
                                folder + QStringLiteral("/Jellyfin/Film [abc123].part"),
                                folder + QStringLiteral("/Jellyfin/Film [abc123].part.json"),
                                folder + QStringLiteral("/Jellyfin/Holiday.mkv.backup"),
                                folder + QStringLiteral("/Jellyfin/Notes [mine].txt"),
                                folder + QStringLiteral("/YouTube/Clip [aqz-KE-bpKQ].mp4.part") };
        for (const QString &path : left + kept)
            QVERIFY(writeFileAtomically(path, "film"));

        StandInServer server;
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr,
                                   { { QStringLiteral("com.osdos.jellyfin"), &server } });
        QCOMPARE(playlists.downloadFolder(), folder);
        playlists.setHeld(true);    // nothing of it is asked for here
        const QString id = playlists.createPlaylist(QStringLiteral("Away"), QStringLiteral("offline"));
        QVERIFY(playlists.addEntry(id, QStringLiteral("com.osdos.jellyfin"),
                                   { { QStringLiteral("itemId"), QStringLiteral("abc123") },
                                     { QStringLiteral("title"), QStringLiteral("Film") } })
                    .value(QStringLiteral("ok")).toBool());
        // As 15 s after the start, or as the module is turned on.
        playlists.queueOfflineItems();
        for (const QString &path : left)
            QVERIFY2(!exists(path), qPrintable(path));
        for (const QString &path : kept)
            QVERIFY2(exists(path), qPrintable(path));
    }

    // A YouTube download's part files are cleared where it ran, though the
    // Download Folder has been changed since: as a download that failed is
    // taken off its lists, and as one is started again in the new folder,
    // which it can't carry on from the old one in. A file of the user's own
    // there stays. (No yt-dlp to run here, so each download fails at once.)
    void leftoversInAnEarlierDownloadFolderAreCleared() {
        QTemporaryDir app;
        QTemporaryDir data;
        QVERIFY(app.isValid() && data.isValid());
        QVERIFY(QDir().mkpath(app.path() + QStringLiteral("/modules/playlists")));
        QVERIFY(writeFileAtomically(app.path() + QStringLiteral("/modules/playlists/manifest.json"),
                                    R"({"id": "com.osdos.playlists", "entry_point_qml": "views/Root.qml",
                                        "settings": [{"key": "enabled", "type": "toggle", "default": "ON"},
                                                     {"key": "download_folder", "type": "directory_browser", "default": ""}]})"));
        const QString before = data.path() + QStringLiteral("/before");
        const QString after = data.path() + QStringLiteral("/after");
        QVERIFY(writeFileAtomically(data.path() + QStringLiteral("/config.json"),
                                    QStringLiteral(R"({"modules": {"com.osdos.playlists": {"download_folder": "%1"}}})")
                                        .arg(before).toUtf8()));
        const QByteArray path = qgetenv("PATH");
        const auto restore = qScopeGuard([&path] { qputenv("PATH", path); });
        qputenv("PATH", data.path().toUtf8());   // no yt-dlp

        AppCore core(app.path(), data.path());
        PlaylistsBackend playlists(data.path(), &core, nullptr, nullptr, {});
        QCOMPARE(playlists.downloadFolder(), before);
        const auto add = [&](const QString &list, const QString &videoId) {
            return playlists.addEntry(list, QStringLiteral("com.osdos.youtube"),
                                      { { QStringLiteral("videoId"), videoId },
                                        { QStringLiteral("title"), videoId } })
                .value(QStringLiteral("ok")).toBool();
        };
        const auto state = [&](const QString &list) {
            return playlists.playlist(list).value(QStringLiteral("items")).toList().value(0)
                .toMap().value(QStringLiteral("state")).toString();
        };
        const QString gone = playlists.createPlaylist(QStringLiteral("Gone"), QStringLiteral("offline"));
        const QString again = playlists.createPlaylist(QStringLiteral("Again"), QStringLiteral("offline"));
        QVERIFY(add(gone, QStringLiteral("aqz-KE-bpKQ")));
        QVERIFY(add(again, QStringLiteral("dQw4w9WgXcQ")));
        QTRY_COMPARE(state(gone), QStringLiteral("failed"));
        QTRY_COMPARE(state(again), QStringLiteral("failed"));
        // What yt-dlp got through, as it would have left it.
        const QStringList left{ before + QStringLiteral("/YouTube/aqz-KE-bpKQ [aqz-KE-bpKQ].mp4.part"),
                                before + QStringLiteral("/YouTube/dQw4w9WgXcQ [dQw4w9WgXcQ].f137.mp4") };
        const QString mine = before + QStringLiteral("/YouTube/Notes [mine].txt");
        QVERIFY(QDir().mkpath(before + QStringLiteral("/YouTube")));
        for (const QString &file : left + QStringList{ mine })
            QVERIFY(writeFileAtomically(file, "film"));

        QVERIFY(core.save_setting(QStringLiteral("com.osdos.playlists"), QStringLiteral("download_folder"), after));
        QCOMPARE(playlists.downloadFolder(), after);
        playlists.deletePlaylist(gone);
        QVERIFY2(!exists(left.at(0)), qPrintable(left.at(0)));
        QVERIFY(exists(left.at(1)));
        playlists.queueOfflineItems();
        QTRY_VERIFY2(!exists(left.at(1)), qPrintable(left.at(1)));
        QTRY_COMPARE(state(again), QStringLiteral("failed"));
        QVERIFY(exists(mine));
    }

    // A YouTube download cancelled (its video taken off the last list that
    // had it) leaves nothing behind: what yt-dlp got through is removed once
    // yt-dlp has ended, not while it may still write. The stand-in for
    // yt-dlp writes its part file again as it is interrupted, as a
    // download's last data reaches the file on its way out; removed at once,
    // the file was back a moment later.
    void cancelledDownloadLeavesNothing() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QVERIFY(QDir().mkpath(data.path() + QStringLiteral("/bin")));
        const QString ytdlp = data.path() + QStringLiteral("/bin/yt-dlp");
        QVERIFY(writeFileAtomically(ytdlp,
                                    "#!/bin/sh\n"
                                    "# The folder is -o's; a part file there, written again as it is interrupted.\n"
                                    "while [ $# -gt 0 ]; do [ \"$1\" = -o ] && out=\"$2\"; shift; done\n"
                                    "part=\"$(dirname \"$out\")/Clip [aqz-KE-bpKQ].mp4.part\"\n"
                                    "trap 'echo more >> \"$part\"; exit 1' INT TERM\n"
                                    "echo start > \"$part\"\n"
                                    "echo '[download]   1.0% of 10.00MiB'\n"
                                    "while :; do sleep 0.1; done\n"));
        QVERIFY(QFile::setPermissions(ytdlp, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));

        YouTubeBackend youtube(data.path(), data.path(), nullptr, nullptr);
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, &youtube, {});
        const QString id = playlists.createPlaylist(QStringLiteral("Away"), QStringLiteral("offline"));
        QVERIFY(playlists.addEntry(id, QStringLiteral("com.osdos.youtube"),
                                   { { QStringLiteral("videoId"), QStringLiteral("aqz-KE-bpKQ") },
                                     { QStringLiteral("title"), QStringLiteral("Clip") } })
                    .value(QStringLiteral("ok")).toBool());
        const QString part = playlists.downloadFolder() + QStringLiteral("/YouTube/Clip [aqz-KE-bpKQ].mp4.part");
        QTRY_VERIFY2(exists(part), qPrintable(part));

        playlists.deletePlaylist(id);
        QTRY_VERIFY2(!exists(part), qPrintable(part));
        // Not made again by what ended last.
        QTest::qWait(500);
        QVERIFY2(!exists(part), qPrintable(part));
    }

    // A download that fails for the network (nothing answers: the router not
    // back yet after a power cut) is tried again after a while, a longer
    // while each time, and is on the device once the network is back, with
    // no start of the app in between. One the server refuses is not tried
    // again by itself.
    void downloadThatFailedForTheNetworkIsTriedAgain() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        // The network: down at first (whoever connects is dropped), then the
        // server, which refuses one of its items.
        QTcpServer network;
        QVERIFY(network.listen(QHostAddress::LocalHost));
        bool up = false;
        int dropped = 0;
        QStringList answered;
        connect(&network, &QTcpServer::newConnection, &network, [&]() {
            while (QTcpSocket *socket = network.nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                if (!up) {
                    ++dropped;
                    socket->abort();
                    continue;
                }
                connect(socket, &QTcpSocket::readyRead, socket, [socket, &answered]() {
                    if (socket->property("answered").toBool())
                        return;
                    socket->setProperty("answered", true);
                    const QString path = QString::fromLatin1(socket->readAll().split(' ').value(1));
                    answered << path;
                    socket->write(path.contains(QLatin1String("/refused/"))
                                      ? QByteArray("HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
                                  : path.contains(QLatin1String("/missing/"))
                                      ? QByteArray("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
                                      : QByteArray("HTTP/1.1 200 OK\r\nContent-Type: video/mp4\r\nContent-Length: 4\r\n"
                                                   "Connection: close\r\n\r\nfilm"));
                    socket->disconnectFromHost();
                });
            }
        });
        StandInServer server;
        server.url = QUrl(QStringLiteral("http://127.0.0.1:%1").arg(network.serverPort()));
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr,
                                   { { QStringLiteral("com.osdos.jellyfin"), &server } });
        // A tenth of a second in place of the minute.
        playlists.m_retryMs = 100;
        const QString id = playlists.createPlaylist(QStringLiteral("Away"), QStringLiteral("offline"));
        const auto add = [&](const char *itemId, const char *title) {
            return playlists.addEntry(id, QStringLiteral("com.osdos.jellyfin"),
                                      { { QStringLiteral("itemId"), QString::fromLatin1(itemId) },
                                        { QStringLiteral("title"), QString::fromLatin1(title) } })
                .value(QStringLiteral("ok")).toBool();
        };
        const auto item = [&](int at, const char *field) {
            return playlists.playlist(id).value(QStringLiteral("items")).toList().value(at).toMap()
                .value(QString::fromLatin1(field)).toString();
        };
        QVERIFY(add("abc123", "Film"));
        QVERIFY(add("refused", "Refused"));
        QVERIFY(add("missing", "Missing"));

        // Nothing answers: both fail, saying what the network did.
        QTRY_COMPARE_WITH_TIMEOUT(item(0, "state"), QStringLiteral("failed"), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(item(1, "state"), QStringLiteral("failed"), 10000);
        QVERIFY(item(0, "reason") != QLatin1String("not allowed"));
        // In a few words, never the address asked: shown, saved and logged.
        QVERIFY2(!item(0, "reason").isEmpty() && !item(0, "reason").contains(QLatin1String("127.0.0.1"))
                     && !item(0, "reason").contains(QLatin1String("abc123")),
                 qPrintable(item(0, "reason")));
        QVERIFY(answered.isEmpty());
        // Tried again a while later, the network still down: failed again,
        // and the next wait is a longer one.
        const int before = dropped;
        QTRY_VERIFY_WITH_TIMEOUT(dropped > before, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(playlists.m_retryMs > 100, 10000);
        QVERIFY(answered.isEmpty());

        // The network back: the film is on the device at the next try.
        up = true;
        QTRY_COMPARE_WITH_TIMEOUT(item(0, "state"), QStringLiteral("ready"), 30000);
        QFile film(data.path() + QStringLiteral("/media/Playlists/Jellyfin/Film [abc123].mp4"));
        QVERIFY(film.open(QIODevice::ReadOnly));
        QCOMPARE(film.readAll(), QByteArray("film"));
        // What the server refuses is asked for once, says so, and is left
        // for Retry Downloads: nothing waits to be tried again.
        QTRY_COMPARE_WITH_TIMEOUT(item(1, "reason"), QStringLiteral("not allowed"), 10000);
        QCOMPARE(answered.count(QStringLiteral("/Items/refused/Download")), 1);
        // What the server hasn't: its status, not Qt's text with the address.
        QTRY_COMPARE_WITH_TIMEOUT(item(2, "reason"), QStringLiteral("HTTP 404 Not Found"), 10000);
        QCOMPARE(answered.count(QStringLiteral("/Items/missing/Download")), 1);
        QVERIFY(playlists.m_retryKeys.isEmpty());
        QVERIFY(!playlists.m_retryTimer->isActive());
        // A download made: the next failure waits the first while again.
        QCOMPARE(playlists.m_retryMs, 60 * 1000);
        QCOMPARE(playlists.m_downloads.value(QStringLiteral("jellyfin:abc123")).keys(),
                 QStringList({ QStringLiteral("path"), QStringLiteral("state") }));
    }

    // What the server calls an item and its file leads nowhere but the
    // module's own folder, and makes nothing a system would run of it.
    void aServersNamesStayInTheFolder() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QTcpServer network;
        QVERIFY(network.listen(QHostAddress::LocalHost));
        QByteArrayList names{ "a.exe", "film.MKV", "film.desktop", "no-extension", "%2e%2e%5cx.lnk" };
        connect(&network, &QTcpServer::newConnection, &network, [&]() {
            while (QTcpSocket *socket = network.nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, socket, [socket, &names]() {
                    if (!socket->readAll().startsWith("GET ") || names.isEmpty())
                        return;
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: video/mp4\r\nContent-Disposition: attachment; filename=\""
                                  + names.takeFirst() + "\"\r\nContent-Length: 4\r\nConnection: close\r\n\r\nfilm");
                    socket->disconnectFromHost();
                });
            }
        });
        StandInServer server;
        server.url = QUrl(QStringLiteral("http://127.0.0.1:%1").arg(network.serverPort()));
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr,
                                   { { QStringLiteral("com.osdos.jellyfin"), &server } });
        const QString id = playlists.createPlaylist(QStringLiteral("Away"), QStringLiteral("offline"));
        const QStringList ids{ QStringLiteral("x/../../../../evil"), QStringLiteral("x\\..\\..\\evil"),
                               QStringLiteral("C:evil"), QStringLiteral("abc123"), QStringLiteral("..") };
        for (const QString &item : ids)
            QVERIFY(playlists.addEntry(id, QStringLiteral("com.osdos.jellyfin"),
                                       { { QStringLiteral("itemId"), item }, { QStringLiteral("title"), QStringLiteral("Film") } })
                        .value(QStringLiteral("ok")).toBool());
        QTRY_VERIFY_WITH_TIMEOUT(names.isEmpty(), 20000);
        for (int i = 0; i < ids.size(); ++i)
            QTRY_COMPARE_WITH_TIMEOUT(playlists.playlist(id).value(QStringLiteral("items")).toList().value(i).toMap()
                                          .value(QStringLiteral("state")).toString(),
                                      QStringLiteral("ready"), 10000);
        QStringList files;
        QDirIterator it(data.path(), QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (it.hasNext())
            files << QDir(data.path()).relativeFilePath(it.next());
        files = files.filter(QRegularExpression(QStringLiteral("evil|Film|lnk|exe|desktop")));
        QCOMPARE(files.size(), ids.size());
        for (const QString &file : std::as_const(files)) {
            QVERIFY2(file.startsWith(QLatin1String("media/Playlists/Jellyfin/Film [")) && file.count(QLatin1Char('/')) == 3
                         && !file.contains(QLatin1Char('\\')) && !file.contains(QLatin1Char(':')),
                     qPrintable(file));
            QVERIFY2(file.endsWith(QLatin1String("].mp4")) || file.endsWith(QLatin1String("].mkv")), qPrintable(file));
        }
        QVERIFY(files.contains(QStringLiteral("media/Playlists/Jellyfin/Film [abc123].mp4")));
    }

    // A playlists.json that isn't JSON (a comma lost as it was edited by
    // hand) is kept as playlists.json.damaged, in place of one kept before:
    // the next save writes a file of its own, not over it. One that can be
    // read, and an empty one, which has nothing to keep, are left as they are.
    void damagedFileIsKept() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QString file = data.path() + QStringLiteral("/playlists.json");
        const QString aside = file + QStringLiteral(".damaged");
        const auto contents = [](const QString &path) {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        const QByteArray damaged = R"({ "playlists": [ { "id": "list" "name": "Films", "kind": "online" } ] })";
        QVERIFY(writeFileAtomically(aside, "an older one"));
        QVERIFY(writeFileAtomically(file, damaged));
        {
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral(
                "^\\[Playlists\\] playlists\\.json can't be read \\(.+\\): kept as playlists\\.json\\.damaged$")));
            PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr, {});
            QVERIFY(playlists.playlists().isEmpty());
            QVERIFY(!exists(file));
            QCOMPARE(contents(aside), damaged);
            QVERIFY(!playlists.createPlaylist(QStringLiteral("New"), QStringLiteral("online")).isEmpty());
            QVERIFY(exists(file));
            QCOMPARE(contents(aside), damaged);
        }
        {
            PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr, {});
            QCOMPARE(playlists.playlists().size(), 1);
            QCOMPARE(contents(aside), damaged);
        }
        QVERIFY(writeFileAtomically(file, ""));
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr, {});
        QVERIFY(playlists.playlists().isEmpty());
        QCOMPARE(contents(aside), damaged);
    }

    // A YouTube download the card has no room for: yt-dlp is stopped as it
    // says the size, twice of which is needed (ffmpeg makes the file beside
    // the picture and the sound), what it wrote given back, and not started
    // again while there is no room, however often it is looked at. Once
    // there is, it comes by itself.
    void youtubeDownloadWaitsForRoom() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QString bin = data.path() + QStringLiteral("/bin");
        QVERIFY(standInYtDlp(data.path(),
                             "part=\"$dir/Clip [aqz-KE-bpKQ].f137.mp4.part\"\n"
                             "echo part > \"$part\"\n"
                             "trap 'echo \"ERROR: Interrupted by user\"; exit 1' INT TERM\n"
                             "echo '[download]   0.0% of  400.00MiB at  1.00MiB/s ETA 06:40'\n"
                             "while [ ! -e \"$bin/go\" ]; do sleep 0.05; done\n"
                             "rm \"$part\"; echo film > \"$dir/Clip [aqz-KE-bpKQ].mp4\"\n"
                             "echo \"$dir/Clip [aqz-KE-bpKQ].mp4\"\n"));
        // ffmpeg is there to put picture and sound together; never run here.
        QVERIFY(writeFileAtomically(bin + QStringLiteral("/ffmpeg"), "#!/bin/sh\n"));
        QVERIFY(QFile::setPermissions(bin + QStringLiteral("/ffmpeg"), QFile::ReadOwner | QFile::ExeOwner));
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", bin.toUtf8() + ':' + path);
        const auto restore = qScopeGuard([&path] {
            qputenv("PATH", path);
            ServerDownload::setFreeSpaceFloor(-1);
        });
        constexpr qint64 kMiB = qint64(1) << 20;
        // Room for the picture and the sound, not for the file made of them.
        const qint64 available = QStorageInfo(data.path()).bytesAvailable();
        if (available < 1024 * kMiB)
            QSKIP("less than 1 GB free to try it in");
        ServerDownload::setFreeSpaceFloor(available - 600 * kMiB);

        YouTubeBackend youtube(data.path(), data.path(), nullptr, nullptr);
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, &youtube, {});
        playlists.m_retryMs = 50;
        const QString id = clipOn(playlists);
        QVERIFY(!id.isEmpty());
        const QString folder = playlists.downloadFolder() + QStringLiteral("/YouTube");
        const auto state = [&] { return firstItem(playlists, id).value(QStringLiteral("state")).toString(); };
        const auto reason = [&] { return firstItem(playlists, id).value(QStringLiteral("reason")).toString(); };
        QTRY_COMPARE_WITH_TIMEOUT(state(), QStringLiteral("failed"), 5000);
        QVERIFY2(reason().startsWith(QLatin1String("not enough free space: less than ")), qPrintable(reason()));
        QVERIFY(QDir(folder).entryList(QDir::Files).isEmpty());
        QCOMPARE(playlists.m_downloads.value(QStringLiteral("youtube:aqz-KE-bpKQ")).value(QStringLiteral("needs")).toDouble(),
                 double(800 * kMiB));
        // Looked at again a few times by now, and yt-dlp not started.
        QTRY_VERIFY_WITH_TIMEOUT(playlists.m_retryMs >= 400, 5000);
        QCOMPARE(ytDlpStarts(data.path()), 1);

        QVERIFY(writeFileAtomically(bin + QStringLiteral("/go"), ""));
        ServerDownload::setFreeSpaceFloor(0);
        QTRY_COMPARE_WITH_TIMEOUT(state(), QStringLiteral("ready"), 10000);
        QCOMPARE(ytDlpStarts(data.path()), 2);
        QCOMPARE(playlists.m_downloads.value(QStringLiteral("youtube:aqz-KE-bpKQ")).keys(),
                 QStringList({ QStringLiteral("path"), QStringLiteral("state") }));
    }

    // The card filling up with nothing said of the size (or by something
    // else): seen within a couple of seconds, and yt-dlp stopped. And a full
    // disk that yt-dlp met itself is said the same way.
    void youtubeDownloadStopsAsTheCardFills() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QVERIFY(standInYtDlp(data.path(),
                             "if [ -e \"$bin/full\" ]; then\n"
                             "echo 'ERROR: unable to write data: [Errno 28] No space left on device'; exit 1; fi\n"
                             "echo part > \"$dir/Clip [aqz-KE-bpKQ].mp4.part\"\n"
                             "echo '[download]    1.50MiB at  1.00MiB/s (00:00:01)'\n"
                             "while :; do sleep 0.05; done\n"));
        const auto restore = qScopeGuard([] { ServerDownload::setFreeSpaceFloor(-1); });
        ServerDownload::setFreeSpaceFloor(0);
        YouTubeBackend youtube(data.path(), data.path(), nullptr, nullptr);
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, &youtube, {});
        const QString id = clipOn(playlists);
        QVERIFY(!id.isEmpty());
        const QString part = playlists.downloadFolder() + QStringLiteral("/YouTube/Clip [aqz-KE-bpKQ].mp4.part");
        const auto state = [&] { return firstItem(playlists, id).value(QStringLiteral("state")).toString(); };
        const auto reason = [&] { return firstItem(playlists, id).value(QStringLiteral("reason")).toString(); };
        QTRY_VERIFY(exists(part));
        QCOMPARE(state(), QStringLiteral("downloading"));
        ServerDownload::setFreeSpaceFloor(QStorageInfo(data.path()).bytesTotal() * 2);
        QTRY_COMPARE_WITH_TIMEOUT(state(), QStringLiteral("failed"), 8000);
        QVERIFY(reason().startsWith(QLatin1String("not enough free space: less than ")));
        QVERIFY(!exists(part));
        QVERIFY(playlists.m_retryKeys.contains(QStringLiteral("youtube:aqz-KE-bpKQ")));
        // What it had got ("part" and a newline) is the least it needs.
        QCOMPARE(playlists.m_downloads.value(QStringLiteral("youtube:aqz-KE-bpKQ")).value(QStringLiteral("needs")).toInt(), 5);

        ServerDownload::setFreeSpaceFloor(0);
        QVERIFY(writeFileAtomically(data.path() + QStringLiteral("/bin/full"), ""));
        playlists.retryDownloads(id);
        QTRY_COMPARE(ytDlpStarts(data.path()), 2);
        QTRY_COMPARE(state(), QStringLiteral("failed"));
        QCOMPARE(reason(), QStringLiteral("not enough free space"));
        QVERIFY(playlists.m_retryKeys.contains(QStringLiteral("youtube:aqz-KE-bpKQ")));
    }

    // A video that can never come (private, gone, too large for the
    // filesystem) says so in yt-dlp's words, without what it adds for a
    // terminal, and is asked for again only by Retry Downloads: not a while
    // after, nor as the app starts. What may pass is tried again, and keeps
    // what came of it.
    void videoThatNeverComesIsLeftAlone() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QVERIFY(standInYtDlp(data.path(),
                             "echo part > \"$dir/Clip [aqz-KE-bpKQ].mp4.part\"\n"
                             "cat \"$bin/says\"; exit 1\n"));
        const QString says = data.path() + QStringLiteral("/bin/says");
        QVERIFY(writeFileAtomically(says,
                                    "ERROR: [youtube] aqz-KE-bpKQ: Private video. Sign in if you've been granted access to "
                                    "this video. Use --cookies-from-browser or --cookies for the authentication.\n"));
        const auto restore = qScopeGuard([] { ServerDownload::setFreeSpaceFloor(-1); });
        ServerDownload::setFreeSpaceFloor(0);
        YouTubeBackend youtube(data.path(), data.path(), nullptr, nullptr);
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, &youtube, {});
        playlists.m_retryMs = 50;
        const QString id = clipOn(playlists);
        QVERIFY(!id.isEmpty());
        const QString part = playlists.downloadFolder() + QStringLiteral("/YouTube/Clip [aqz-KE-bpKQ].mp4.part");
        const auto state = [&] { return firstItem(playlists, id).value(QStringLiteral("state")).toString(); };
        const auto reason = [&] { return firstItem(playlists, id).value(QStringLiteral("reason")).toString(); };
        QTRY_COMPARE(state(), QStringLiteral("failed"));
        QCOMPARE(reason(), QStringLiteral("Private video. Sign in if you've been granted access to this video."));
        QVERIFY(!exists(part));
        QVERIFY(playlists.m_retryKeys.isEmpty() && !playlists.m_retryTimer->isActive());
        // As the app starts again.
        playlists.queueOfflineItems();
        QTest::qWait(200);
        QCOMPARE(ytDlpStarts(data.path()), 1);
        QCOMPARE(state(), QStringLiteral("failed"));

        // Asked for again, and YouTube asks for less: tried by itself after
        // a while, its part file kept to carry on from.
        QVERIFY(writeFileAtomically(says, "ERROR: [youtube] aqz-KE-bpKQ: Video unavailable. This content isn't available, "
                                          "try again later.\n"));
        playlists.retryDownloads(id);
        QTRY_VERIFY_WITH_TIMEOUT(ytDlpStarts(data.path()) >= 3, 5000);
        QTRY_COMPARE(state(), QStringLiteral("failed"));
        QCOMPARE(reason(), QStringLiteral("Video unavailable. This content isn't available, try again later."));
        QVERIFY(exists(part));

        // Larger than the filesystem takes: no other try would do better.
        QVERIFY(writeFileAtomically(says, "ERROR: unable to write data: [Errno 27] File too large\n"));
        QTRY_COMPARE_WITH_TIMEOUT(reason(), QStringLiteral("unable to write data: [Errno 27] File too large"), 10000);
        QTRY_VERIFY(playlists.m_retryKeys.isEmpty() && !playlists.m_retryTimer->isActive());
        QVERIFY(!exists(part));
        QVERIFY(playlists.m_downloads.value(QStringLiteral("youtube:aqz-KE-bpKQ")).value(QStringLiteral("lasting")).toBool());
    }

    // What yt-dlp's error lines say on the TV, and which of them no later
    // try would mend.
    void ytDlpErrors_data() {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("said");
        QTest::addColumn<bool>("lasting");
        const auto row = [](const char *tag, const char *line, const char *said, bool lasting) {
            QTest::newRow(tag) << QString::fromUtf8(line) << QString::fromUtf8(said) << lasting;
        };
        row("progress", "[download]  10.0% of 5.00MiB", "", false);
        row("removed", "ERROR: [youtube] aqz-KE-bpKQ: Video unavailable. This video has been removed by the uploader",
            "Video unavailable. This video has been removed by the uploader", true);
        row("closed account", "ERROR: [youtube] aqz-KE-bpKQ: This video is no longer available because the YouTube account "
            "associated with this video has been terminated.", "This video is no longer available because the YouTube account "
            "associated with this video has been terminated.", true);
        row("asked too often", "ERROR: [youtube] aqz-KE-bpKQ: Video unavailable. This content isn't available, try again later. "
            "The current session has been rate-limited by YouTube for up to an hour.",
            "Video unavailable. This content isn't available, try again later. "
            "The current session has been rate-limited by YouTube for up to an hour.", false);
        row("a robot", "ERROR: [youtube] aqz-KE-bpKQ: Sign in to confirm you’re not a bot. Use --cookies-from-browser or "
            "--cookies for the authentication. See  https://github.com/yt-dlp/yt-dlp/wiki/FAQ  for how to manually pass cookies.",
            "Sign in to confirm you’re not a bot.", false);
        row("no network", "ERROR: [youtube:tab] PLx: Unable to download API page: <urlopen error [Errno -3] Temporary failure in "
            "name resolution> (caused by URLError(gaierror(-3, 'Temporary failure in name resolution')))",
            "Unable to download API page: <urlopen error [Errno -3] Temporary failure in name resolution>", false);
        row("outdated", "ERROR: [youtube] aqz-KE-bpKQ: nsig extraction failed: Some formats may be missing; please report this "
            "issue on  https://github.com/yt-dlp/yt-dlp/issues?q= , filling out the appropriate issue template.",
            "nsig extraction failed: Some formats may be missing", false);
        row("ffmpeg", "ERROR: Postprocessing: Conversion failed!", "Postprocessing: Conversion failed!", false);
        row("too large", "ERROR: unable to write data: [Errno 27] File too large",
            "unable to write data: [Errno 27] File too large", true);
    }
    void ytDlpErrors() {
        QFETCH(QString, line);
        QFETCH(QString, said);
        QFETCH(bool, lasting);
        QCOMPARE(ytdlp::errorIn(line), said);
        QCOMPARE(ytdlp::lasting(said), lasting);
    }

    // A server's film cut short by the app's end is carried on with after
    // the next start, from its part file, the server asked for the rest; one
    // taken off its last list on the way leaves nothing.
    void serverDownloadCarriesOnAfterTheAppEnds() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QByteArray film = QByteArray(300000, 'a') + QByteArray(300000, 'b');
        QStringList ranges;
        bool holds = true;    // half of it, and no more
        QTcpServer network;
        QVERIFY(network.listen(QHostAddress::LocalHost));
        connect(&network, &QTcpServer::newConnection, &network, [&]() {
            while (QTcpSocket *socket = network.nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, socket, [&, socket]() {
                    static const QRegularExpression kRange(QStringLiteral("\r\nRange: bytes=(\\d+)-\r\n"),
                                                           QRegularExpression::CaseInsensitiveOption);
                    const QString from = kRange.match(QString::fromLatin1(socket->readAll())).captured(1);
                    ranges << from;
                    const qsizetype at = from.toLongLong();
                    const QByteArray size = QByteArray::number(film.size());
                    socket->write((at ? "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes " + QByteArray::number(at) + '-'
                                            + QByteArray::number(film.size() - 1) + '/' + size + "\r\n"
                                      : QByteArray("HTTP/1.1 200 OK\r\n"))
                                  + "Content-Type: video/mp4\r\nLast-Modified: Wed, 21 Oct 2026 07:28:00 GMT\r\n"
                                    "Content-Length: " + QByteArray::number(film.size() - at) + "\r\n\r\n"
                                  + (holds ? film.left(300000) : film.mid(at)));
                });
            }
        });
        StandInServer server;
        server.url = QUrl(QStringLiteral("http://127.0.0.1:%1").arg(network.serverPort()));
        const QHash<QString, MediaServer *> servers{ { QStringLiteral("com.osdos.jellyfin"), &server } };
        const QString folder = data.path() + QStringLiteral("/media/Playlists/Jellyfin");
        const QString part = folder + QStringLiteral("/Film [abc123].part");
        QString id;
        {
            PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr, servers);
            id = playlists.createPlaylist(QStringLiteral("Away"), QStringLiteral("offline"));
            QVERIFY(playlists.addEntry(id, QStringLiteral("com.osdos.jellyfin"),
                                       { { QStringLiteral("itemId"), QStringLiteral("abc123") },
                                         { QStringLiteral("title"), QStringLiteral("Film") } })
                        .value(QStringLiteral("ok")).toBool());
            QTRY_COMPARE(QFileInfo(part).size(), 300000);
        }
        QTRY_VERIFY(exists(part + QStringLiteral(".json")));
        QCOMPARE(contents(part), film.left(300000));
        // The note names the copy, and nothing of whose it is or where.
        QVERIFY(!contents(part + QStringLiteral(".json")).contains("127.0.0.1"));

        holds = false;
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr, servers);
        playlists.queueOfflineItems();
        QTRY_COMPARE_WITH_TIMEOUT(firstItem(playlists, id).value(QStringLiteral("state")).toString(),
                                  QStringLiteral("ready"), 10000);
        QCOMPARE(ranges, QStringList({ QString(), QStringLiteral("300000") }));
        QVERIFY(contents(folder + QStringLiteral("/Film [abc123].mp4")) == film);
        QCOMPARE(QDir(folder).entryList(QDir::Files), QStringList{ QStringLiteral("Film [abc123].mp4") });

        holds = true;
        const QString other = playlists.createPlaylist(QStringLiteral("Gone"), QStringLiteral("offline"));
        QVERIFY(playlists.addEntry(other, QStringLiteral("com.osdos.jellyfin"),
                                   { { QStringLiteral("itemId"), QStringLiteral("def456") },
                                     { QStringLiteral("title"), QStringLiteral("Gone") } })
                    .value(QStringLiteral("ok")).toBool());
        QTRY_VERIFY(exists(folder + QStringLiteral("/Gone [def456].part")));
        playlists.deletePlaylist(other);
        QTRY_COMPARE(QDir(folder).entryList(QDir::Files), QStringList{ QStringLiteral("Film [abc123].mp4") });
        QTest::qWait(300);
        QCOMPARE(QDir(folder).entryList(QDir::Files), QStringList{ QStringLiteral("Film [abc123].mp4") });
    }

    // A server's film there is no room for waits the same way: its size once
    // known, the server isn't asked again until there is room, and then the
    // film comes by itself.
    void serverDownloadWaitsForRoom() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QTcpServer network;
        QVERIFY(network.listen(QHostAddress::LocalHost));
        int asked = 0;
        connect(&network, &QTcpServer::newConnection, &network, [&]() {
            while (QTcpSocket *socket = network.nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, socket, [socket, &asked]() {
                    socket->readAll();
                    ++asked;
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: video/mp4\r\nContent-Length: 4\r\n"
                                  "Connection: close\r\n\r\nfilm");
                    socket->disconnectFromHost();
                });
            }
        });
        StandInServer server;
        server.url = QUrl(QStringLiteral("http://127.0.0.1:%1").arg(network.serverPort()));
        const auto restore = qScopeGuard([] { ServerDownload::setFreeSpaceFloor(-1); });
        ServerDownload::setFreeSpaceFloor(QStorageInfo(data.path()).bytesTotal() * 2);
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr,
                                   { { QStringLiteral("com.osdos.jellyfin"), &server } });
        playlists.m_retryMs = 50;
        const QString id = playlists.createPlaylist(QStringLiteral("Away"), QStringLiteral("offline"));
        QVERIFY(playlists.addEntry(id, QStringLiteral("com.osdos.jellyfin"),
                                   { { QStringLiteral("itemId"), QStringLiteral("abc123") },
                                     { QStringLiteral("title"), QStringLiteral("Film") } })
                    .value(QStringLiteral("ok")).toBool());
        const auto state = [&] { return firstItem(playlists, id).value(QStringLiteral("state")).toString(); };
        QTRY_COMPARE(state(), QStringLiteral("failed"));
        QVERIFY(firstItem(playlists, id).value(QStringLiteral("reason")).toString()
                    .startsWith(QLatin1String("not enough free space: less than ")));
        QTRY_VERIFY_WITH_TIMEOUT(playlists.m_retryMs >= 400, 5000);
        QCOMPARE(asked, 1);
        ServerDownload::setFreeSpaceFloor(0);
        QTRY_COMPARE_WITH_TIMEOUT(state(), QStringLiteral("ready"), 10000);
        QCOMPARE(asked, 2);
    }

    // A playlists.json an older version wrote, a finished download's size
    // beside its path: the video is on the device and plays from its file,
    // never fetched again; one whose file has gone is queued again.
    void downloadsOfAnOlderFile() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QString film = data.path() + QStringLiteral("/Film [abc123].mp4");
        QVERIFY(writeFileAtomically(film, "film"));
        const QByteArray file = QStringLiteral(R"({
            "downloads": {
                "jellyfin:abc123": { "bytes": 4, "path": "%1", "state": "done" },
                "jellyfin:gone": { "bytes": 4, "path": "%2", "state": "done" }
            },
            "playlists": [ { "id": "list", "name": "Away", "kind": "offline", "order": "inorder", "items": [
                { "id": "one", "key": "jellyfin:abc123", "module": "com.osdos.jellyfin",
                  "source": { "itemId": "abc123" }, "title": "Film" },
                { "id": "two", "key": "jellyfin:gone", "module": "com.osdos.jellyfin",
                  "source": { "itemId": "gone" }, "title": "Gone" } ] } ]
        })").arg(film, data.path() + QStringLiteral("/Gone [gone].mp4")).toUtf8();
        QVERIFY(writeFileAtomically(data.path() + QStringLiteral("/playlists.json"), file));
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr, {});
        const auto states = [&playlists] {
            QStringList out;
            for (const QVariant &item : playlists.playlist(QStringLiteral("list")).value(QStringLiteral("items")).toList())
                out << item.toMap().value(QStringLiteral("state")).toString();
            return out;
        };
        QTRY_COMPARE(states(), QStringList({ QStringLiteral("ready"), QStringLiteral("queued") }));
        QCOMPARE(playlists.prepare(QStringLiteral("list")).value(QStringLiteral("count")).toInt(), 1);
        QVERIFY(!playlists.enqueue(QStringLiteral("jellyfin:abc123")));
        QVERIFY(playlists.enqueue(QStringLiteral("jellyfin:gone")));
        QCOMPARE(playlists.m_queue, QStringList({ QStringLiteral("jellyfin:gone") }));
    }

    // A download folder with characters in its name that Windows doesn't take
    // (a Linux disk's) is where the video goes, by that name.
    void aDownloadFolderKeepsItsName() {
        QTemporaryDir data(QDir::tempPath() + QStringLiteral("/Films: 80s? XXXXXX"));
        QVERIFY(data.isValid());
        QVERIFY(standInYtDlp(data.path(),
                             "mkdir -p \"$dir\" && echo film > \"$dir/Clip [aqz-KE-bpKQ].mp4\"\n"
                             "echo \"$dir/Clip [aqz-KE-bpKQ].mp4\"\n"));
        YouTubeBackend youtube(data.path(), data.path(), nullptr, nullptr);
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, &youtube, {});
        const QString id = clipOn(playlists);
        QVERIFY(!id.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(firstItem(playlists, id).value(QStringLiteral("state")).toString(),
                                  QStringLiteral("ready"), 10000);
        QCOMPARE(playlists.m_downloads.value(QStringLiteral("youtube:aqz-KE-bpKQ")).value(QStringLiteral("path")).toString(),
                 playlists.downloadFolder() + QStringLiteral("/YouTube/Clip [aqz-KE-bpKQ].mp4"));
    }

    // The pages' states of files are looked at off the app's thread: a page
    // is answered at once, with what was last found (there, where nothing was
    // looked at yet), and told once, where that has changed. What is to play
    // is looked at as it is asked for, and the pages have that too.
    void aPageIsAnsweredBeforeItsFilesAreLookedAt() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QString film = data.path() + QStringLiteral("/Film.mkv"),
                      copy = data.path() + QStringLiteral("/drive/Copy [abc123].mp4");
        QVERIFY(writeFileAtomically(data.path() + QStringLiteral("/playlists.json"), QStringLiteral(R"({
            "downloads": { "jellyfin:abc123": { "path": "%2", "state": "done" } },
            "playlists": [ { "id": "list", "name": "Away", "kind": "offline", "order": "inorder", "items": [
                { "id": "one", "key": "local:%1", "module": "com.osdos.local_files",
                  "source": { "path": "%1" }, "title": "Film" },
                { "id": "two", "key": "jellyfin:abc123", "module": "com.osdos.jellyfin",
                  "source": { "itemId": "abc123" }, "title": "Copy" } ] } ]
        })").arg(film, copy).toUtf8()));
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr, {});
        const QString id = QStringLiteral("list");
        QSignalSpy changed(&playlists, &PlaylistsBackend::playlistsChanged);
        // The states, and how many the list of lists says are on the device.
        const auto states = [&] {
            QStringList out;
            for (const QVariant &item : playlists.playlist(id).value(QStringLiteral("items")).toList())
                out << item.toMap().value(QStringLiteral("state")).toString();
            return out << QString::number(playlists.playlists().value(0).toMap().value(QStringLiteral("ready")).toInt());
        };
        const QStringList there{ QStringLiteral("ready"), QStringLiteral("ready"), QStringLiteral("2") },
                          away{ QStringLiteral("missing"), QStringLiteral("missing"), QStringLiteral("0") };
        QCOMPARE(states(), there);
        QCOMPARE(changed.count(), 0);
        // In two folders, so told twice at most.
        QTRY_VERIFY(changed.count() >= 1 && playlists.m_lookingIn.isEmpty() && playlists.m_toLookAt.isEmpty());
        QVERIFY(changed.count() <= 2);
        QCOMPARE(states(), away);

        // Asked again they are looked at again, and nothing is told while
        // nothing changes.
        QTRY_VERIFY(playlists.m_lookingIn.isEmpty() && playlists.m_toLookAt.isEmpty());
        changed.clear();
        QCOMPARE(states(), away);
        QTRY_VERIFY(playlists.m_lookingIn.isEmpty() && playlists.m_toLookAt.isEmpty());
        QCOMPARE(changed.count(), 0);

        QVERIFY(writeFileAtomically(film, "film"));
        QCOMPARE(playlists.prepare(id).value(QStringLiteral("count")).toInt(), 1);
        QCOMPARE(states(), QStringList({ QStringLiteral("ready"), QStringLiteral("missing"), QStringLiteral("1") }));
        QTRY_VERIFY(playlists.m_lookingIn.isEmpty() && playlists.m_toLookAt.isEmpty());
        QCOMPARE(changed.count(), 0);
    }

    // A finished download whose folder is away (its drive not mounted yet,
    // or taken out): not fetched again, which failed for the folder and
    // forgot the file, but missing, saying why; back with its drive, it
    // plays.
    void downloadOnADriveAwayIsKept() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QString drive = data.path() + QStringLiteral("/drive/Playlists/Jellyfin");
        const QString film = drive + QStringLiteral("/Film [abc123].mp4");
        const QByteArray file = QStringLiteral(R"({
            "downloads": { "jellyfin:abc123": { "path": "%1", "state": "done" } },
            "playlists": [ { "id": "list", "name": "Away", "kind": "offline", "order": "inorder", "items": [
                { "id": "one", "key": "jellyfin:abc123", "module": "com.osdos.jellyfin",
                  "source": { "itemId": "abc123" }, "title": "Film" } ] } ]
        })").arg(film).toUtf8();
        QVERIFY(writeFileAtomically(data.path() + QStringLiteral("/playlists.json"), file));
        PlaylistsBackend playlists(data.path(), nullptr, nullptr, nullptr, {});
        QVERIFY(!playlists.enqueue(QStringLiteral("jellyfin:abc123")));
        QVERIFY(playlists.m_queue.isEmpty());
        QVariantMap item = playlists.playlist(QStringLiteral("list")).value(QStringLiteral("items")).toList().value(0).toMap();
        QCOMPARE(item.value(QStringLiteral("state")).toString(), QStringLiteral("missing"));
        QVERIFY(item.value(QStringLiteral("reason")).toString().contains(drive));

        QVERIFY(QDir().mkpath(drive));
        QVERIFY(writeFileAtomically(film, "film"));
        QTRY_COMPARE(firstItem(playlists, QStringLiteral("list")).value(QStringLiteral("state")).toString(),
                     QStringLiteral("ready"));
        QCOMPARE(playlists.m_downloads.value(QStringLiteral("jellyfin:abc123")).value(QStringLiteral("state")).toString(),
                 QStringLiteral("done"));
    }
};

QTEST_GUILESS_MAIN(PlaylistsTest)
#include "playlists_test.moc"
