#include "AppCore.h"
#include "modules/local_files/LocalFilesBackend.h"
#include "util/AtomicFile.h"
#include "util/PlaybackOptions.h"
#include "util/PositionHistory.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtTest>

#ifdef Q_OS_UNIX
#include <csignal>
#include <sys/resource.h>
#endif

// A file as it is on the disk now.
static QByteArray fileContents(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

class StorageSearchTest : public QObject {
    Q_OBJECT
private slots:
    // The folder Local Files opens while its setting names none: Movies in
    // OSDOS_MEDIA_DIR (the image's card partition, where the Arcade's Games
    // folder is too), made as it is opened; without it, Movies in the data
    // folder's media.
    void defaultFolderIsMovies() {
        QTemporaryDir tmp;
        const QString media = tmp.path() + "/card";
        QVERIFY(QDir().mkpath(media + "/Games/Arcade"));
        qputenv("OSDOS_MEDIA_DIR", media.toUtf8());
        {
            LocalFilesBackend backend(tmp.path(), tmp.path(), nullptr);
            QCOMPARE(backend.mediaRoot(), media + "/Movies");
            QVERIFY(QFileInfo(media + "/Movies").isDir());
        }
        qunsetenv("OSDOS_MEDIA_DIR");
        LocalFilesBackend backend(tmp.path(), tmp.path(), nullptr);
        QCOMPARE(backend.mediaRoot(), tmp.path() + "/media/Movies");
        // A folder chosen in Settings, then the setting reset: Movies again.
        backend.setMediaRoot(media);
        QCOMPARE(backend.mediaRoot(), media);
        backend.setMediaRoot(QString());
        QCOMPARE(backend.mediaRoot(), tmp.path() + "/media/Movies");
    }

    void asyncFolderEntriesMatchAndRefresh() {
        QTemporaryDir tmp;
        const QString media = tmp.path() + "/media";
        QVERIFY(QDir().mkpath(media + "/lost+found"));
        QVERIFY(QDir().mkpath(media + "/Folder"));
        QVERIFY(writeFileAtomically(media + "/Film.mp4", "film"));
        QVERIFY(writeFileAtomically(media + "/ignored.txt", "ignored"));
        LocalFilesBackend backend(tmp.path(), tmp.path(), nullptr);
        backend.setMediaRoot(media);
        QSignalSpy ready(&backend, &LocalFilesBackend::entriesReady);
        QVERIFY(!backend.requestEntries(media).isValid());
        QTRY_COMPARE(ready.count(), 1);
        QCOMPARE(backend.requestEntries(media), backend.entries(media));
        QVERIFY(writeFileAtomically(media + "/Another.mp4", "film"));
        backend.clearDirectoryCache();
        QVERIFY(!backend.requestEntries(media).isValid());
        QTRY_COMPARE(ready.count(), 2);
        QCOMPARE(backend.requestEntries(media), backend.entries(media));
    }

#ifdef Q_OS_LINUX
    // The drives plugged in, from a stand-in for the mount table: listed
    // above the media folder, and told of as they come and go. One that holds
    // the media folder is never listed, whatever mounts it, but its coming
    // and going is told all the same, the folder read afresh; so is that of
    // one mounted in the media folder. Another media folder chosen is no
    // drive that came or went.
    void drivesComeAndGo() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString table = tmp.path() + "/mountinfo";
        const QString drive = tmp.path() + "/disk", media = drive + "/Films";
        // Written over rather than replaced, as it is watched.
        const auto mount = [&table](const QStringList &points) {
            QByteArray text = "22 1 0:21 / /proc rw - proc proc rw\n"
                              "25 1 179:2 / / rw - ext4 /dev/mmcblk0p2 rw\n";
            for (const QString &point : points)
                text += "36 25 8:1 / " + point.toUtf8() + " ro shared:1 - exfat /dev/sda1 ro\n";
            QFile file(table);
            return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(text) == text.size();
        };
        QVERIFY(mount({}));
        qputenv("OSDOS_MOUNTINFO", table.toUtf8());
        const auto away = qScopeGuard([] { qunsetenv("OSDOS_MOUNTINFO"); });
        LocalFilesBackend backend(tmp.path(), tmp.path(), nullptr);
        backend.setMediaRoot(media);
        QSignalSpy changed(&backend, &LocalFilesBackend::drivesChanged);
        QSignalSpy ready(&backend, &LocalFilesBackend::entriesReady);
        const auto names = [&backend, &media] {
            QStringList out;
            for (const QVariant &entry : backend.requestEntries(media).toList())
                if (const QString name = entry.toMap().value("name").toString();
                    name.startsWith("USB: ") || name.endsWith(".mp4"))
                    out << name;
            return out;
        };
        const auto told = [&changed] { return changed.last().at(0).toStringList(); };

        // Not in yet: nothing there, and that is what is kept.
        QVERIFY(!backend.requestEntries(media).isValid());
        QTRY_COMPARE(ready.count(), 1);
        QCOMPARE(names(), QStringList());
        QVERIFY(writeFileAtomically(media + "/Film.mp4", "film"));
        QCOMPARE(names(), QStringList());
        QVERIFY(mount({ drive }));
        QTRY_COMPARE(changed.count(), 1);
        QCOMPARE(told(), QStringList());
        QVERIFY(!backend.requestEntries(media).isValid());
        QTRY_COMPARE(ready.count(), 2);
        QCOMPARE(names(), QStringList({ "Film.mp4" }));

        // Another beside it, under its label.
        QVERIFY(mount({ drive, "/media/usb/KINGSTON\\0402" }));
        QTRY_COMPARE(changed.count(), 2);
        QCOMPARE(told(), QStringList());
        backend.requestEntries(media);
        QTRY_COMPARE(ready.count(), 3);
        QCOMPARE(names(), QStringList({ "USB: KINGSTON 2", "Film.mp4" }));

        // One in the media folder, then both out: what was held is read
        // again as the folder's own drive goes.
        QVERIFY(mount({ drive, "/media/usb/KINGSTON\\0402", media + "/More" }));
        QTRY_COMPARE(changed.count(), 3);
        QVERIFY(mount({ drive, media + "/More" }));
        QTRY_COMPARE(changed.count(), 4);
        QCOMPARE(told(), QStringList({ "/media/usb/KINGSTON 2" }));
        QVERIFY(QFile::remove(media + "/Film.mp4"));
        QVERIFY(mount({}));
        QTRY_COMPARE(changed.count(), 5);
        QCOMPARE(told(), QStringList({ drive, media + "/More" }));
        backend.requestEntries(media);
        QTRY_COMPARE(ready.count(), 4);
        QCOMPARE(names(), QStringList());

        QVERIFY(mount({ drive }));
        QTRY_COMPARE(changed.count(), 6);
        backend.setMediaRoot(tmp.path() + "/elsewhere");
        backend.setMediaRoot(media);
        QTest::qWait(400);
        QCOMPARE(changed.count(), 6);
    }
#endif

    void first200SortedMatches() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString media = tmp.path() + "/media";
        QVERIFY(QDir().mkpath(media));
        for (int i = 399; i >= 0; --i) {
            QFile file(media + QString("/Movie%1.mp4").arg(i, 4, 10, QLatin1Char('0')));
            QVERIFY(file.open(QIODevice::WriteOnly));
        }
        LocalFilesBackend backend(tmp.path(), tmp.path(), nullptr);
        backend.setMediaRoot(media);
        QSignalSpy ready(&backend, &LocalFilesBackend::searchReady);
        QVERIFY(!backend.search("search/movie", "MOVIE").isValid());
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 10000);
        const auto results = backend.search("search/movie", "MOVIE").toList();
        QCOMPARE(results.size(), 200);
        for (int i = 0; i < results.size(); ++i)
            QCOMPARE(results[i].toMap().value("name").toString(),
                     QString("Movie%1.mp4").arg(i, 4, 10, QLatin1Char('0')));
    }

    // A drive's recycle bin, lost+found and the like are hidden from the
    // browser; a search must not list what is in them either.
    void searchSkipsSystemFolders() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString media = tmp.path() + "/media";
        QVERIFY(QDir().mkpath(media + "/$RECYCLE.BIN/S-1-5-21/Holiday 2019"));
        QVERIFY(QDir().mkpath(media + "/lost+found"));
        QVERIFY(QDir().mkpath(media + "/Films"));
        QVERIFY(writeFileAtomically(media + "/$RECYCLE.BIN/S-1-5-21/Holiday 2019/Clip.mp4", "film"));
        QVERIFY(writeFileAtomically(media + "/lost+found/Clip.mp4", "film"));
        QVERIFY(writeFileAtomically(media + "/Films/Clip.mp4", "film"));
        LocalFilesBackend backend(tmp.path(), tmp.path(), nullptr);
        backend.setMediaRoot(media);
        QSignalSpy ready(&backend, &LocalFilesBackend::searchReady);
        QVERIFY(!backend.search("search/clip", "clip").isValid());
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 10000);
        const QVariantList results = backend.search("search/clip", "clip").toList();
        QCOMPARE(results.size(), 1);
        QCOMPARE(results.first().toMap().value("path").toString(), media + "/Films/Clip.mp4");
        QVERIFY(!backend.search("search/holiday", "holiday").isValid());
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 2, 10000);
        QVERIFY(backend.search("search/holiday", "holiday").toList().isEmpty());
    }

    // A playlist in a folder of its own name (X.m3u/X.m3u, the folder the
    // tree opens as the playlist) is found once.
    void playlistFolderFoundOnce() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString media = tmp.path() + "/media";
        QVERIFY(QDir().mkpath(media + "/Series.m3u"));
        QVERIFY(writeFileAtomically(media + "/Series.m3u/Series.m3u", "part1.mp4\n"));
        LocalFilesBackend backend(tmp.path(), tmp.path(), nullptr);
        backend.setMediaRoot(media);
        QSignalSpy ready(&backend, &LocalFilesBackend::searchReady);
        QVERIFY(!backend.search("search/series", "series").isValid());
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 10000);
        const QVariantList results = backend.search("search/series", "series").toList();
        QCOMPARE(results.size(), 1);
        QCOMPARE(results.first().toMap().value("path").toString(), media + "/Series.m3u/Series.m3u");
        QCOMPARE(results.first().toMap().value("isFolder").toBool(), false);
    }

    void supersededSearchDoesNotPublish() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString media = tmp.path() + "/media";
        QVERIFY(QDir().mkpath(media));
        QFile file(media + "/Newest.mp4");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        LocalFilesBackend backend(tmp.path(), tmp.path(), nullptr);
        backend.setMediaRoot(media);
        QSignalSpy ready(&backend, &LocalFilesBackend::searchReady);
        backend.search("search/old", "old");
        backend.search("search/new", "newest");
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 10000);
        QCOMPARE(ready.first().first().toString(), QString("search/new"));
        QCOMPARE(backend.search("search/new", "newest").toList().size(), 1);
        QThreadPool::globalInstance()->waitForDone();
        QCoreApplication::processEvents();
        QCOMPARE(ready.count(), 1);
    }

    void destructionDuringSearch() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        {
            LocalFilesBackend backend(tmp.path(), tmp.path(), nullptr);
            backend.search("search/test", "test");
        }
        QThreadPool::globalInstance()->waitForDone();
        QCoreApplication::processEvents();
    }

    void settingsAndHistorySurviveReload() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        {
            AppCore core(tmp.path(), tmp.path());
            core.save_setting("", "color_scheme", "Video 2");
            LocalFilesBackend backend(tmp.path(), tmp.path(), &core);
            backend.savePosition("film.mp4", 12345, -1);
            backend.savePosition("other.mp4", 67890, 2);
            backend.clearPosition("other.mp4");
        }
        AppCore restored(tmp.path(), tmp.path());
        QCOMPARE(restored.get_setting("", "color_scheme").toString(), QString("Video 2"));
        LocalFilesBackend backend(tmp.path(), tmp.path(), &restored);
        QCOMPARE(backend.getSavedPosition("film.mp4").value("pos").toInt(), 12345);
        QVERIFY(backend.getSavedPosition("other.mp4").isEmpty());
        // Saved as a number alone, as Local Files once saved them: its pos.
        QVERIFY(writeFileAtomically(tmp.path() + "/local_files_history.json", R"({"old.mp4": 4321})"));
        QCOMPARE(backend.getSavedPosition("old.mp4"), QVariantMap({ { "pos", 4321 }, { "plPos", -1 } }));

        // A thousand kept, the most recently played: one more puts out the
        // one played longest ago.
        QJsonObject full;
        for (int i = 0; i < 1000; ++i)
            full.insert(QString("film%1.mp4").arg(i), QJsonObject{ { "pos", 1000 }, { "plPos", -1 }, { "lastPlayed", i + 1 } });
        QVERIFY(writeFileAtomically(tmp.path() + "/local_files_history.json", QJsonDocument(full).toJson()));
        backend.savePosition("new.mp4", 5000, -1);
        QCOMPARE(backend.getSavedPosition("new.mp4").value("pos").toInt(), 5000);
        QVERIFY(backend.getSavedPosition("film0.mp4").isEmpty());
        QCOMPARE(backend.getSavedPosition("film1.mp4").value("pos").toInt(), 1000);
    }

    // The resume points' file (util/PositionHistory.h): an entry saved in
    // place of the one before, with when it was played, one cleared, all of
    // them cleared with the file; and with a limit, the entries played
    // longest ago going first once a save goes over it (one saved before
    // there was a time first), never the one just saved.
    void positionHistoryKeepsTheMostRecent() {
        QTemporaryDir tmp;
        const QString path = tmp.path() + "/history.json";
        PositionHistory unlimited(path);
        for (int i = 0; i < 5; ++i)
            unlimited.save(QString::number(i), { { "pos", i } });
        const qint64 before = QDateTime::currentMSecsSinceEpoch();
        unlimited.save("1", { { "pos", 10 } });
        QCOMPARE(unlimited.entries().size(), 5);
        QCOMPARE(unlimited.entry("1").toMap().value("pos").toInt(), 10);
        QVERIFY(unlimited.entry("1").toMap().value("lastPlayed").toLongLong() >= before);
        unlimited.clear("1");
        QVERIFY(!unlimited.entry("1").isValid());
        QCOMPARE(unlimited.entries().size(), 4);
        unlimited.clearAll();
        QVERIFY(!QFile::exists(path));
        QVERIFY(unlimited.entries().isEmpty());

        // Two played long ago, one before there was a time, and three more.
        QVERIFY(writeFileAtomically(path, R"({"old": {"pos": 1}, "a": {"pos": 2, "lastPlayed": 300},)"
                                          R"( "b": {"pos": 3, "lastPlayed": 200}})"));
        PositionHistory limited(path, 3);
        limited.save("c", { { "pos", 4 } });
        QCOMPARE(limited.entries().keys(), QStringList({ "a", "b", "c" }));
        limited.save("d", { { "pos", 5 } });
        QCOMPARE(limited.entries().keys(), QStringList({ "a", "c", "d" }));
        limited.save("a", { { "pos", 6 } });
        QCOMPARE(limited.entries().keys(), QStringList({ "a", "c", "d" }));
        limited.save("e", { { "pos", 7 } });
        QCOMPARE(limited.entries().keys().size(), 3);
        QVERIFY(limited.entries().contains("e"));
    }

    // The playback settings' choices Local Files and the NFC Reader share
    // (util/PlaybackOptions.h): Subtitle Language is Any, then each name of
    // the one list once, from Local Files' folder; none without the list.
    void subtitleLanguagesFromOneList() {
        QTemporaryDir app;
        QCOMPARE(playbackoptions::subtitleLanguages(app.path()), QVariantList());
        QVERIFY(QDir().mkpath(app.path() + "/modules/local_files"));
        QVERIFY(writeFileAtomically(app.path() + "/modules/local_files/iso639-1.json",
                                    R"([{"id":"en","label":"English"},{"id":"fr","label":"French"},)"
                                    R"({"id":"xx","label":""},{"id":"eng","label":"English"}])"));
        const QVariantList expected{ QVariantMap{ { "id", "-" }, { "label", "Any" } },
                                     QVariantMap{ { "id", "en" }, { "label", "English" } },
                                     QVariantMap{ { "id", "fr" }, { "label", "French" } } };
        QCOMPARE(playbackoptions::subtitleLanguages(app.path()), expected);
        LocalFilesBackend backend(app.path(), app.path(), nullptr);
        QSignalSpy options(&backend, &LocalFilesBackend::dynamicOptionsReady);
        backend.get_subtitle_languages();
        QCOMPARE(options.size(), 1);
        QCOMPARE(options.first().at(0).toString(), QString("sub_lang"));
        QCOMPARE(options.first().at(1).toList(), expected);
    }

    // Shuffle Playback and Auto Show Subtitles as Local Files' player plays
    // them: a choice as it is saved, the old On/Off form (true or false) as
    // the choice it is now, and nothing, or a value that is no choice, as
    // the first, which Settings shows.
    void playbackChoices() {
        QTemporaryDir tmp;
        LocalFilesBackend backend(tmp.path(), tmp.path(), nullptr);
        for (const char *choice : { "ask", "yes", "no" })
            QCOMPARE(backend.shufflePlaybackChoice(QString(choice)), QString(choice));
        QCOMPARE(backend.shufflePlaybackChoice(true), QStringLiteral("yes"));
        QCOMPARE(backend.shufflePlaybackChoice(false), QStringLiteral("no"));
        QCOMPARE(backend.shufflePlaybackChoice(QVariant()), QStringLiteral("ask"));
        QCOMPARE(backend.shufflePlaybackChoice(QStringLiteral("sometimes")), QStringLiteral("ask"));
        for (const char *choice : { "forced", "on", "off" })
            QCOMPARE(backend.autoSubtitlesChoice(QString(choice)), QString(choice));
        QCOMPARE(backend.autoSubtitlesChoice(true), QStringLiteral("on"));
        QCOMPARE(backend.autoSubtitlesChoice(false), QStringLiteral("forced"));
        QCOMPARE(backend.autoSubtitlesChoice(QString()), QStringLiteral("forced"));
    }

    // A toggle's setting as every reader of one reads it (setting_on()): true
    // or false as saved, an older config's "ON" or "OFF" in any case as on
    // and off, and the fallback for nothing saved or anything else.
    void toggleSettings() {
        QTemporaryDir tmp;
        AppCore core(tmp.path(), tmp.path());
        const QVariantList saved{ true, false, QStringLiteral("ON"), QStringLiteral("OFF"), QStringLiteral("on"),
                                  QStringLiteral("Off"), QString(), QStringLiteral("sometimes") };
        const QList<int> asSaved{ 1, 0, 1, 0, 1, 0, -1, -1 };  // -1: the fallback
        for (int i = 0; i < saved.size(); ++i) {
            QVERIFY(core.save_setting("m", QStringLiteral("t%1").arg(i), saved[i]));
            for (bool fallback : { false, true })
                QCOMPARE(core.setting_on("m", QStringLiteral("t%1").arg(i), fallback),
                         asSaved[i] < 0 ? fallback : asSaved[i] == 1);
        }
        QCOMPARE(core.setting_on("m", "never_saved", true), true);
        QCOMPARE(core.setting_on("m", "never_saved", false), false);
        QCOMPARE(core.setting_on("", "t0", false), false);
    }

    // config.json edited by hand and left unreadable (a stray comma) is not
    // written over: a save would put the defaults in place of every setting
    // in it. The lists the same way. An empty file is as none.
    void unreadableConfigIsNotWrittenOver() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString config = tmp.path() + "/config.json";
        const QByteArray broken = "{\"app\": {\"color_scheme\": \"Video 2\",}}";
        QVERIFY(writeFileAtomically(config, broken));
        AppCore core(tmp.path(), tmp.path());
        QSignalSpy app(&core, &AppCore::appSettingChanged);
        QVERIFY(!core.save_setting("", "color_scheme", "Video 3"));
        QCOMPARE(app.count(), 0);
        QFile left(config);
        QVERIFY(left.open(QIODevice::ReadOnly));
        QCOMPARE(left.readAll(), broken);
        QVERIFY(writeFileAtomically(config, "{\"app\": {\"color_scheme\": \"Video 2\"}}"));
        QVERIFY(core.save_setting("", "color_scheme", "Video 3"));
        QCOMPARE(core.get_setting("", "color_scheme").toString(), QString("Video 3"));

        const QString lists = tmp.path() + "/lists.json";
        const QByteArray brokenLists = "{\"com.osdos.local_files\": {\"favorites\": [}";
        QVERIFY(writeFileAtomically(lists, brokenLists));
        core.add_to_list("com.osdos.local_files", "favorites", {{"path", "/a.mp4"}});
        QFile leftLists(lists);
        QVERIFY(leftLists.open(QIODevice::ReadOnly));
        QCOMPARE(leftLists.readAll(), brokenLists);
        QVERIFY(writeFileAtomically(lists, ""));
        core.add_to_list("com.osdos.local_files", "favorites", {{"path", "/a.mp4"}});
        QVERIFY(core.list_contains("com.osdos.local_files", "favorites", "/a.mp4"));
    }

    // Several settings saved at once: one write, each told, a dotted key
    // as save_setting takes it, nothing told where the file can't be read.
    void severalSettingsInOneWrite() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        AppCore core(tmp.path(), tmp.path());
        const QString config = tmp.path() + "/config.json";
        QSignalSpy app(&core, &AppCore::appSettingChanged);
        QSignalSpy module(&core, &AppCore::moduleSettingChanged);

        QVERIFY(core.save_settings("", {{"skin", "Deck"}, {"menu_music", "Off"}}));
        QCOMPARE(app.count(), 2);
        QCOMPARE(core.get_setting("", "skin").toString(), QString("Deck"));
        QCOMPARE(core.get_setting("", "menu_music").toString(), QString("Off"));
        // What was written is what a fresh read finds.
        AppCore again(tmp.path(), tmp.path());
        QCOMPARE(again.get_setting("", "skin").toString(), QString("Deck"));

        QVERIFY(core.save_settings("com.osdos.plex", {{"libraries.movies", true}, {"quality", "Original"}}));
        QCOMPARE(module.count(), 2);
        QCOMPARE(core.get_setting("com.osdos.plex", "libraries.movies").toBool(), true);
        QCOMPARE(core.get_setting("com.osdos.plex", "quality").toString(), QString("Original"));
        QCOMPARE(core.get_setting("", "skin").toString(), QString("Deck"));

        // None to save: said done, nothing written or told.
        const QDateTime before = QFileInfo(config).lastModified();
        QTest::qWait(20);
        app.clear();
        QVERIFY(core.save_settings("", {}));
        QCOMPARE(QFileInfo(config).lastModified(), before);
        QCOMPARE(app.count(), 0);

        // A file that can't be read is not written over, and nothing is told.
        QVERIFY(writeFileAtomically(config, "{\"app\": {"));
        QVERIFY(!core.save_settings("", {{"skin", "Other"}, {"menu_music", "On"}}));
        QCOMPARE(app.count(), 0);
    }

    // The lists as last read, for as long as the file is as it was then:
    // one written by another hand is read anew, one deleted is empty, and
    // several entries added at once are the same list as one at a time, in
    // one write.
    void listsAreReadOnceAndAddedTogether() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        AppCore core(tmp.path(), tmp.path());
        const QString lists = tmp.path() + "/lists.json";
        const QString id = "com.osdos.arcade";

        core.add_to_list(id, "favorites", {{"path", "game:a"}, {"name", "A"}});
        QCOMPARE(core.get_list(id, "favorites").size(), 1);
        QVERIFY(core.list_contains(id, "favorites", "game:a"));

        // Written by another hand (a restore, an edit): read anew.
        QTest::qWait(20);
        QVERIFY(writeFileAtomically(lists, "{\"com.osdos.arcade\": {\"favorites\": "
                                           "[{\"path\": \"game:x\"}, {\"path\": \"game:y\"}]}}"));
        QCOMPARE(core.get_list(id, "favorites").size(), 2);
        QVERIFY(core.list_contains(id, "favorites", "game:y"));
        QVERIFY(!core.list_contains(id, "favorites", "game:a"));

        // Gone: empty, and a new one starts from nothing.
        QVERIFY(QFile::remove(lists));
        QVERIFY(core.get_list(id, "favorites").isEmpty());
        QVERIFY(!core.list_contains(id, "favorites", "game:x"));

        // Several at once: each put first in turn, one already there moved
        // to the front, no more than the limit kept, an entry without a path
        // passed over.
        core.add_to_list(id, "favorites", {{"path", "game:b"}});
        core.add_all_to_list(id, "favorites",
                             QVariantList{ QVariantMap{{"path", "game:c"}}, QVariantMap{{"name", "no path"}},
                                           QVariantMap{{"path", "game:b"}}, QVariantMap{{"path", "game:d"}} }, 3);
        QStringList paths;
        for (const QVariant &entry : core.get_list(id, "favorites"))
            paths << entry.toMap().value("path").toString();
        QCOMPARE(paths, QStringList({ "game:d", "game:b", "game:c" }));
        // The same as one at a time.
        AppCore other(tmp.path() + "/other", tmp.path() + "/other");
        QVERIFY(QDir().mkpath(tmp.path() + "/other"));
        other.add_to_list(id, "favorites", {{"path", "game:b"}}, 3);
        for (const char *path : { "game:c", "game:b", "game:d" })
            other.add_to_list(id, "favorites", {{"path", path}}, 3);
        QStringList one;
        for (const QVariant &entry : other.get_list(id, "favorites"))
            one << entry.toMap().value("path").toString();
        QCOMPARE(paths, one);

        // Nothing to add: the file isn't written.
        const QDateTime before = QFileInfo(lists).lastModified();
        QTest::qWait(20);
        core.add_all_to_list(id, "favorites", QVariantList{ QVariantMap{{"name", "no path"}} });
        core.add_all_to_list(id, "favorites", {});
        QCOMPARE(QFileInfo(lists).lastModified(), before);
    }

    void failedReplacementPreservesExistingFiles() {
#ifndef Q_OS_UNIX
        QSKIP("Requires Unix directory permissions");
#else
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        AppCore core(tmp.path(), tmp.path());
        LocalFilesBackend backend(tmp.path(), tmp.path(), &core);
        core.save_setting("", "color_scheme", "Video 2");
        backend.savePosition("film.mp4", 12345, -1);
        const auto originalPermissions = QFileInfo(tmp.path()).permissions();
        QVERIFY(QFile::setPermissions(tmp.path(), QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        // QSaveFile must not fall back to truncating the existing, writable file.
        QFile probe(tmp.path() + "/probe");
        if (probe.open(QIODevice::WriteOnly)) {
            probe.close();
            QFile::setPermissions(tmp.path(), originalPermissions);
            QSKIP("Current user can bypass directory permissions");
        }
        core.save_setting("", "color_scheme", "Video 3");
        backend.savePosition("film.mp4", 54321, -1);
        const bool restored = QFile::setPermissions(tmp.path(), originalPermissions);
        QVERIFY(restored);
        QCOMPARE(core.get_setting("", "color_scheme").toString(), QString("Video 2"));
        QCOMPARE(backend.getSavedPosition("film.mp4").value("pos").toInt(), 12345);
#endif
    }

    // A setting config.json couldn't take (a full card) is neither reported
    // saved nor signalled: the backends keep what get_setting() still says.
    // (A file size limit, which holds for root too.)
    void unsavedSettingIsNotSignalled() {
#ifndef Q_OS_UNIX
        QSKIP("Requires a Unix file size limit");
#else
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        AppCore core(tmp.path(), tmp.path());
        QSignalSpy app(&core, &AppCore::appSettingChanged);
        QSignalSpy module(&core, &AppCore::moduleSettingChanged);
        QVERIFY(core.save_setting("", "color_scheme", "Video 2"));
        QVERIFY(core.save_setting("com.osdos.arcade", "video", "BGFX"));
        QCOMPARE(app.size(), 1);
        QCOMPARE(module.size(), 1);
        std::signal(SIGXFSZ, SIG_IGN);
        rlimit limit{};
        QCOMPARE(getrlimit(RLIMIT_FSIZE, &limit), 0);
        const rlimit full{ 1, limit.rlim_max };
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &full), 0);
        const bool appSaved = core.save_setting("", "color_scheme", "Video 3");
        const bool moduleSaved = core.save_setting("com.osdos.arcade", "video", "Software");
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &limit), 0);
        QVERIFY(!appSaved);
        QVERIFY(!moduleSaved);
        QCOMPARE(app.size(), 1);
        QCOMPARE(module.size(), 1);
        QCOMPARE(core.get_setting("", "color_scheme").toString(), QString("Video 2"));
        QCOMPARE(core.get_setting("com.osdos.arcade", "video").toString(), QString("BGFX"));
#endif
    }

    // A change to a list lists.json couldn't take (a full card), or one there
    // but unreadable, is reported not saved, as a setting is, and the list
    // stays as the file has it.
    void unsavedListIsReported() {
#ifndef Q_OS_UNIX
        QSKIP("Requires a Unix file size limit");
#else
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        AppCore core(tmp.path(), tmp.path());
        const QString id = "com.osdos.local_files";
        QVERIFY(core.add_to_list(id, "favorites", {{"path", "/a.mp4"}}));
        QVERIFY(core.remove_from_list(id, "recent", "/none.mp4"));
        // Nothing to add: nothing to save, so nothing failed.
        QVERIFY(core.add_all_to_list(id, "favorites", {}));

        std::signal(SIGXFSZ, SIG_IGN);
        rlimit limit{};
        QCOMPARE(getrlimit(RLIMIT_FSIZE, &limit), 0);
        const rlimit full{ 1, limit.rlim_max };
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &full), 0);
        const bool added = core.add_to_list(id, "favorites", {{"path", "/b.mp4"}});
        const bool addedAll = core.add_all_to_list(id, "favorites", QVariantList{ QVariantMap{{"path", "/c.mp4"}} });
        const bool removed = core.remove_from_list(id, "favorites", "/a.mp4");
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &limit), 0);
        QVERIFY(!added);
        QVERIFY(!addedAll);
        QVERIFY(!removed);
        QVERIFY(core.list_contains(id, "favorites", "/a.mp4"));
        QVERIFY(!core.list_contains(id, "favorites", "/b.mp4"));
        QVERIFY(!core.list_contains(id, "favorites", "/c.mp4"));

        // There but unreadable: not written over, and said so.
        QVERIFY(writeFileAtomically(tmp.path() + "/lists.json", "{\"com.osdos.local_files\": {"));
        QVERIFY(!core.add_to_list(id, "favorites", {{"path", "/b.mp4"}}));
        QVERIFY(!core.remove_from_list(id, "favorites", "/a.mp4"));
#endif
    }

    // A setting changed in steps (a slider's, save_setting_soon()): each step
    // is told and is get_setting()'s at once, an app's and a module's, while
    // config.json stays as it was; once the steps rest it is written, with
    // the last value of each, and told no more.
    void steppedSettingIsWrittenOnceTheStepsRest() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.path() + "/config.json";
        AppCore core(tmp.path(), tmp.path());
        QVERIFY(core.save_setting("", "menu_music_volume", 60));
        QVERIFY(core.save_setting("com.osdos.arcade", "info_background", 100));
        const QByteArray before = fileContents(path);
        QVERIFY(!before.isEmpty());
        QSignalSpy app(&core, &AppCore::appSettingChanged);
        QSignalSpy module(&core, &AppCore::moduleSettingChanged);

        for (int volume = 50; volume >= 0; volume -= 10) {
            QVERIFY(core.save_setting_soon("", "menu_music_volume", volume));
            QCOMPARE(app.last().at(0).toString(), QString("menu_music_volume"));
            QCOMPARE(app.last().at(1).toString(), QString::number(volume));
            QCOMPARE(core.get_setting("", "menu_music_volume").toInt(), volume);
            QCOMPARE(fileContents(path), before);
        }
        QVERIFY(core.save_setting_soon("com.osdos.arcade", "info_background", 40));
        QCOMPARE(app.size(), 6);
        QCOMPARE(module.size(), 1);
        QCOMPARE(module.last().at(2).toInt(), 40);
        QCOMPARE(core.get_settings().toMap().value("app").toMap().value("menu_music_volume").toInt(), 0);
        QCOMPARE(core.get_setting("com.osdos.arcade", "info_background").toInt(), 40);
        QCOMPARE(fileContents(path), before);

        // At rest: on the card, as another reader of the file finds it.
        QTRY_VERIFY_WITH_TIMEOUT(fileContents(path) != before, 10 * AppCore::kSettleMs);
        AppCore reader(tmp.path(), tmp.path());
        QCOMPARE(reader.get_setting("", "menu_music_volume").toInt(), 0);
        QCOMPARE(reader.get_setting("com.osdos.arcade", "info_background").toInt(), 40);
        QCOMPARE(core.get_setting("", "menu_music_volume").toInt(), 0);
        // Written the once, and nothing told for it.
        const QByteArray written = fileContents(path);
        const QDateTime at = QFileInfo(path).lastModified();
        QTest::qWait(2 * AppCore::kSettleMs);
        QCOMPARE(fileContents(path), written);
        QCOMPARE(QFileInfo(path).lastModified(), at);
        QCOMPARE(app.size(), 6);
        QCOMPARE(module.size(), 1);
    }

    // What is held back is written without waiting: as a page is left
    // (flush_settings()), with the next setting saved at once, and as the
    // AppCore goes, though the step was a moment before.
    void heldSettingIsWrittenWhenAskedAndAtTheEnd() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.path() + "/config.json";
        const auto stored = [&tmp](const QString &moduleId, const QString &key) {
            AppCore reader(tmp.path(), tmp.path());
            return reader.get_setting(moduleId, key);
        };
        {
            AppCore core(tmp.path(), tmp.path());
            QVERIFY(core.flush_settings());   // nothing held: nothing to do
            QVERIFY(!QFile::exists(path));
            QVERIFY(core.save_setting_soon("", "transparent_background", 30));
            QVERIFY(!QFile::exists(path));
            QVERIFY(core.flush_settings());
            QCOMPARE(stored("", "transparent_background").toInt(), 30);

            QVERIFY(core.save_setting_soon("", "transparent_background", 40));
            QCOMPARE(stored("", "transparent_background").toInt(), 30);
            QVERIFY(core.save_setting("", "hint_bar", "Off"));
            QCOMPARE(stored("", "transparent_background").toInt(), 40);
            QCOMPARE(stored("", "hint_bar").toString(), QString("Off"));
            // Written with it: not again a moment later.
            const QDateTime at = QFileInfo(path).lastModified();
            QTest::qWait(2 * AppCore::kSettleMs);
            QCOMPARE(QFileInfo(path).lastModified(), at);

            // Another hand writes the file while a step is held (a backend
            // saving its token): both are in it once the step is written.
            QVERIFY(core.save_setting_soon("", "transparent_background", 50));
            {
                AppCore other(tmp.path(), tmp.path());
                QVERIFY(other.save_setting("com.osdos.plex", "token", "abc"));
            }
            QCOMPARE(core.get_setting("com.osdos.plex", "token").toString(), QString("abc"));
            QCOMPARE(core.get_setting("", "transparent_background").toInt(), 50);
            QVERIFY(core.flush_settings());
            QCOMPARE(stored("com.osdos.plex", "token").toString(), QString("abc"));
            QCOMPARE(stored("", "transparent_background").toInt(), 50);

            QVERIFY(core.save_setting_soon("", "transparent_background", 60));
            QCOMPARE(stored("", "transparent_background").toInt(), 50);
        }
        // The AppCore gone with a step held.
        QCOMPARE(stored("", "transparent_background").toInt(), 60);
    }

    // Every way the app stops (Quit, Restart, Shut Down, Exit to Terminal,
    // an update's restart, a stop signal: each QCoreApplication::exit())
    // writes what is held as its event loop ends, before main() returns and
    // the launcher, the update's helper or the reboot read anything: a
    // list's ◄ ► step (Settings' Menu Music) a moment before is on the card.
    void heldSettingIsWrittenAsTheAppStops() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        AppCore core(tmp.path(), tmp.path());
        QVERIFY(core.save_setting_soon("", "menu_music", "File"));
        QVERIFY(core.save_setting_soon("com.osdos.local_files", "auto_subtitles", "on"));
        QVERIFY(!QFile::exists(tmp.path() + "/config.json"));
        QTimer::singleShot(0, qApp, [] { QCoreApplication::exit(3); });
        QCOMPARE(QCoreApplication::exec(), 3);
        // As the next process reads it, the AppCore still there.
        AppCore next(tmp.path(), tmp.path());
        QCOMPARE(next.get_setting("", "menu_music").toString(), QString("File"));
        QCOMPARE(next.get_setting("com.osdos.local_files", "auto_subtitles").toString(), QString("on"));
    }

    // Steps a full card can't take (a file size limit, which holds for root
    // too): told as they are made, and once the write fails the settings
    // are as config.json has them again, each told so with its saved value,
    // and the pages told to show their rows as saved (settingsNotSaved).
    void steppedSettingACardCantTake() {
#ifndef Q_OS_UNIX
        QSKIP("Requires a Unix file size limit");
#else
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.path() + "/config.json";
        AppCore core(tmp.path(), tmp.path());
        QVERIFY(core.save_setting("", "menu_music_volume", 60));
        QVERIFY(core.save_setting("com.osdos.arcade", "info_background", 100));
        const QByteArray before = fileContents(path);
        QSignalSpy app(&core, &AppCore::appSettingChanged);
        QSignalSpy module(&core, &AppCore::moduleSettingChanged);
        QSignalSpy unsaved(&core, &AppCore::settingsNotSaved);
        QVERIFY(core.save_setting_soon("", "menu_music_volume", 50));
        QVERIFY(core.save_setting_soon("", "menu_music_volume", 40));
        QVERIFY(core.save_setting_soon("com.osdos.arcade", "info_background", 90));
        QCOMPARE(core.get_setting("", "menu_music_volume").toInt(), 40);

        std::signal(SIGXFSZ, SIG_IGN);
        rlimit limit{};
        QCOMPARE(getrlimit(RLIMIT_FSIZE, &limit), 0);
        const rlimit full{ 1, limit.rlim_max };
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &full), 0);
        const bool written = core.flush_settings();
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &limit), 0);
        QVERIFY(!written);
        QCOMPARE(fileContents(path), before);
        QCOMPARE(unsaved.size(), 1);
        QCOMPARE(core.get_setting("", "menu_music_volume").toInt(), 60);
        QCOMPARE(core.get_setting("com.osdos.arcade", "info_background").toInt(), 100);
        QCOMPARE(app.size(), 3);
        QCOMPARE(app.last().at(1).toString(), QString("60"));
        QCOMPARE(module.size(), 2);
        QCOMPARE(module.last().at(2).toInt(), 100);
        // Nothing is held any more: nothing written later, or as it goes.
        QVERIFY(core.flush_settings());
        QCOMPARE(fileContents(path), before);
#endif
    }

    // A config.json that is there but can't be read is not written over by a
    // step either: refused, nothing told, nothing held.
    void steppedSettingWithAnUnreadableConfig() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.path() + "/config.json";
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray broken = "{ \"app\": { \"color_scheme\": \"Video 2\", } }";
        QCOMPARE(file.write(broken), broken.size());
        file.close();
        AppCore core(tmp.path(), tmp.path());
        QSignalSpy app(&core, &AppCore::appSettingChanged);
        QVERIFY(!core.save_setting_soon("", "menu_music_volume", 50));
        QCOMPARE(app.size(), 0);
        QVERIFY(core.flush_settings());
        QCOMPARE(fileContents(path), broken);
    }

    // The app quitting with a step held (QCoreApplication::aboutToQuit):
    // written before the event loop is left, well before the steps would
    // have rested.
    void heldSettingIsWrittenAsTheAppQuits() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        AppCore core(tmp.path(), tmp.path());
        QVERIFY(core.save_setting_soon("", "menu_music_volume", 20));
        QVERIFY(!QFile::exists(tmp.path() + "/config.json"));
        QElapsedTimer quitting;
        quitting.start();
        QTimer::singleShot(0, QCoreApplication::instance(), &QCoreApplication::quit);
        QCoreApplication::exec();
        QVERIFY(quitting.elapsed() < AppCore::kSettleMs);
        AppCore reader(tmp.path(), tmp.path());
        QCOMPARE(reader.get_setting("", "menu_music_volume").toInt(), 20);
    }

    // A token or a key is owner-only from its first write on; any other file
    // written again keeps the permissions it had.
    void atomicWritesKeepPermissions() {
#ifndef Q_OS_UNIX
        QSKIP("Requires Unix file permissions");
#else
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto groupOrOther = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup
                                  | QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;
        const QString token = tmp.path() + "/token.json";
        QVERIFY(writeFileAtomically(token, "{\"t\":1}", QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        QCOMPARE(QFileInfo(token).permissions() & groupOrOther, QFileDevice::Permissions());
        QVERIFY(writeFileAtomically(token, "{\"t\":2}"));
        QCOMPARE(QFileInfo(token).permissions() & groupOrOther, QFileDevice::Permissions());
        QFile written(token);
        QVERIFY(written.open(QIODevice::ReadOnly));
        QCOMPARE(written.readAll(), QByteArray("{\"t\":2}"));

        const QString shared = tmp.path() + "/shared.json";
        QVERIFY(writeFileAtomically(shared, "[]"));
        QVERIFY(QFile::setPermissions(shared, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                              | QFileDevice::ReadGroup | QFileDevice::ReadOther));
        QVERIFY(writeFileAtomically(shared, "[1]"));
        QVERIFY(QFileInfo(shared).permissions() & QFileDevice::ReadOther);
        // Nothing left beside them.
        QCOMPARE(QDir(tmp.path()).entryList(QDir::Files | QDir::Hidden).size(), 2);
#endif
    }
};

QTEST_GUILESS_MAIN(StorageSearchTest)
#include "storage_search_test.moc"
