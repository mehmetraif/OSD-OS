#include "AppCore.h"
#include "modules/web_player/TmdbCatalog.h"
#include "modules/web_player/WebPlayerBackend.h"
#include "modules/youtube/YouTubeBackend.h"
#include "util/YtDlpLocator.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>

// The subscriptions' feeds against a stand-in for YouTube's: asked for four
// at a time however many channels there are, the next as each lands, the
// channel opened ahead of those still waiting and answered as its own feed
// lands, and every channel's videos in the feed once all have been read.
// The channels and playlists typed in Settings, beside the files'.
class YouTubeTest : public QObject {
    Q_OBJECT

    // What failed in a source cache, longer ago than a failure is let be for
    // before it is asked for again (kRetryAfterMs).
    static void failedLongAgo(YouTubeBackend::SourceCache &cache) {
        const qint64 then = QDateTime::currentMSecsSinceEpoch() - 60000;
        cache.failedMs = 0;
        for (YouTubeBackend::Source &source : cache.sources)
            source.failedMs = source.failedMs > 0 ? then : 0;
    }

private slots:
    // Netflix's and Prime Video's Catalog Region where none was chosen: the
    // time zone's country when it is one of those offered, else the USA;
    // offered by name, each saved as its code, the one to start from marked.
    void catalogRegionFromTheTimeZone() {
        QCOMPARE(WebPlayerBackend::defaultRegion(QStringLiteral("Europe/Istanbul")), QStringLiteral("TR"));
        QCOMPARE(WebPlayerBackend::defaultRegion(QStringLiteral("Europe/London")), QStringLiteral("GB"));
        QCOMPARE(WebPlayerBackend::defaultRegion(QStringLiteral("America/Toronto")), QStringLiteral("CA"));
        QCOMPARE(WebPlayerBackend::defaultRegion(QStringLiteral("Asia/Tokyo")), QStringLiteral("US"));
        QCOMPARE(WebPlayerBackend::defaultRegion(QStringLiteral("UTC")), QStringLiteral("US"));

        QTemporaryDir root;
        QVERIFY(QDir().mkpath(root.path() + QStringLiteral("/etc")));
        QFile zone(root.path() + QStringLiteral("/etc/timezone"));
        QVERIFY(zone.open(QIODevice::WriteOnly));
        zone.write("Europe/Berlin\n");
        zone.close();
        qputenv("OSDOS_SYSTEM_ROOT", root.path().toUtf8());
        QTemporaryDir data;
        WebPlayerBackend::Service service{};
        service.id = QStringLiteral("netflix");
        WebPlayerBackend netflix(service, data.path(), data.path(), nullptr, nullptr);
        QSignalSpy options(&netflix, &WebPlayerBackend::dynamicOptionsReady);
        netflix.get_regions();
        qunsetenv("OSDOS_SYSTEM_ROOT");
        QCOMPARE(options.count(), 1);
        QCOMPARE(options.first().at(0).toString(), QStringLiteral("region"));
        QStringList ids, labels, marked;
        for (const QVariant &v : options.first().at(1).toList()) {
            const QVariantMap choice = v.toMap();
            ids << choice.value("id").toString();
            labels << choice.value("label").toString();
            if (choice.value("default").toBool())
                marked << choice.value("id").toString();
        }
        QCOMPARE(ids, QStringList({ "AU", "CA", "FR", "DE", "IT", "NL", "ES", "TR", "GB", "US" }));
        QCOMPARE(labels.at(8), QStringLiteral("UK"));
        QCOMPARE(marked, QStringList{ QStringLiteral("DE") });
    }

    // Subtitles' choices in every module's order, With Auto named for what it
    // adds; and the subtitles yt-dlp is asked for: those in Subtitle
    // Language, or with Any (unset, as an install starts) whatever the
    // video has, its automatic captions only in its own language.
    void subtitlesAndAnyLanguage() {
        QTemporaryDir data;
        YouTubeBackend youtube(data.path(), data.path(), nullptr, nullptr);
        QSignalSpy options(&youtube, &YouTubeBackend::dynamicOptionsReady);
        youtube.get_subtitle_options();
        youtube.get_subtitle_languages();
        QCOMPARE(options.count(), 2);
        QStringList labels, ids;
        for (const QVariant &v : options.at(0).at(1).toList()) {
            labels << v.toMap().value("label").toString();
            ids << v.toMap().value("id").toString();
        }
        QCOMPARE(labels, QStringList({ "Off", "On", "On+Auto Captions" }));
        QCOMPARE(ids, QStringList({ "Off", "On", "With Auto" }));
        const QVariantMap any = options.at(1).at(1).toList().first().toMap();
        QCOMPARE(any.value("id").toString(), QStringLiteral("-"));
        QCOMPARE(any.value("label").toString(), QStringLiteral("Any"));
        QCOMPARE(youtube.playbackSettings().value("subtitleLanguage").toString(), QStringLiteral("-"));

        const auto raw = [&youtube](const QString &subtitles, const QString &language) {
            const QStringList args = youtube.playbackArgs({ { "subtitles", subtitles }, { "subtitleLanguage", language } });
            for (const QString &arg : args) {
                if (arg.startsWith(QLatin1String("--ytdl-raw-options=")))
                    return arg.mid(19);
            }
            return QString();
        };
        QCOMPARE(raw("Off", "-"), QString());
        QCOMPARE(raw("On", "fr"), QStringLiteral("write-subs=,sub-langs=fr.*"));
        QCOMPARE(raw("With Auto", "fr"), QStringLiteral("write-subs=,sub-langs=fr.*,write-auto-subs="));
        QCOMPARE(raw("On", "-"), QStringLiteral("write-subs=,sub-langs=all,-live_chat"));
        QCOMPARE(raw("On", ""), QStringLiteral("write-subs=,sub-langs=all,-live_chat"));
        QCOMPARE(raw("With Auto", "-"), QStringLiteral("write-subs=,sub-langs=.*-orig,write-auto-subs="));
        QCOMPARE(raw("On", "pt-BR"), QStringLiteral("write-subs=,sub-langs=pt-br.*"));
        // A setting that isn't a language's code begins no option of yt-dlp's.
        for (const char *bad : { "fr,exec=touch /tmp/x", "fr,", "%3%a,b", "fr\nexec=x", "../fr", "f" })
            QCOMPARE(raw("On", QString::fromLatin1(bad)), QStringLiteral("write-subs=,sub-langs=all,-live_chat"));
    }

    // SIGN IN's state: signed in while SIGN IN's browser keeps its profile,
    // signed out once Sign Out has moved it aside, which says so, and the
    // profile, and one left aside before, then removed. The profile is the
    // data folder's youtube/browser, but on OpenBSD in the home folder's
    // .config/chromium, where its Chromium can open it: a home folder of the
    // test's own here.
    void signedInWhileTheProfileIsKept() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QByteArray home = qgetenv("HOME");
        const auto restore = qScopeGuard([home] { home.isNull() ? qunsetenv("HOME") : qputenv("HOME", home); });
        qputenv("HOME", data.path().toLocal8Bit());
        YouTubeBackend youtube(data.path(), data.path(), nullptr, nullptr);
        const QString profile = qobject_cast<WebPlayerBackend *>(youtube.browser())->browserProfile();
#ifdef Q_OS_OPENBSD
        QCOMPARE(profile, data.path() + QStringLiteral("/.config/chromium/osdos-youtube"));
#else
        QCOMPARE(profile, data.path() + QStringLiteral("/youtube/browser"));
#endif
        QSignalSpy changed(&youtube, &YouTubeBackend::authStateChanged);
        QCOMPARE(youtube.get_auth_state(), QStringLiteral("none"));
        QVERIFY(QDir().mkpath(profile + QStringLiteral("/Default")));
        QVERIFY(QDir().mkpath(profile + QStringLiteral(".removed-1/Default")));
        QCOMPARE(youtube.get_auth_state(), QStringLiteral("authed"));
        youtube.signOut();
        QCOMPARE(youtube.get_auth_state(), QStringLiteral("none"));
        QCOMPARE(changed.count(), 1);
        QTRY_COMPARE(QFileInfo(profile).dir().entryList(QDir::Dirs | QDir::NoDotAndDotDot), QStringList());
        QCOMPARE(changed.count(), 1);
    }

    // The browser the web players open in (WebPlayerBackend::browserProgram(),
    // as web-player.sh looks for one): a command on the PATH, the BSDs'
    // `chrome` last among them, then Flathub's Google Chrome, which has
    // Widevine, then its Chromium (SteamOS's, from Discover), each the user's
    // installation before the system's. With none, nothing opens. YouTube's
    // sign-in is read where the profile is here, which web-player.sh gives a
    // Flatpak's sandbox at that same path.
    void browserFromThePathThenFlathub() {
#ifndef Q_OS_LINUX
        QSKIP("Flatpak is Linux's");
#else
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString bin = root.path() + QStringLiteral("/bin");
        const QString user = root.path() + QStringLiteral("/user");
        const QString system = root.path() + QStringLiteral("/system");
        const auto program = [](const QString &path, bool executable = true) {
            QFile file(path);
            if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !file.open(QIODevice::WriteOnly)
                || file.write("#!/bin/sh\nexit 0\n") <= 0)
                return false;
            file.close();
            return file.setPermissions(executable ? QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                                                  : QFile::ReadOwner | QFile::WriteOwner);
        };
        const QByteArray path = qgetenv("PATH");
        const QByteArray userDir = qgetenv("FLATPAK_USER_DIR");
        const QByteArray systemDir = qgetenv("FLATPAK_SYSTEM_DIR");
        const auto restore = qScopeGuard([path, userDir, systemDir] {
            qputenv("PATH", path);
            userDir.isNull() ? qunsetenv("FLATPAK_USER_DIR") : qputenv("FLATPAK_USER_DIR", userDir);
            systemDir.isNull() ? qunsetenv("FLATPAK_SYSTEM_DIR") : qputenv("FLATPAK_SYSTEM_DIR", systemDir);
        });
        qputenv("PATH", bin.toLocal8Bit());
        qputenv("FLATPAK_USER_DIR", user.toLocal8Bit());
        qputenv("FLATPAK_SYSTEM_DIR", system.toLocal8Bit());

        // None: nothing is started, and the module says why.
        QCOMPARE(WebPlayerBackend::browserProgram(), QString());
        QVERIFY(program(root.path() + QStringLiteral("/app/scripts/web-player.sh")));
        WebPlayerBackend::Service service{};
        service.id = QStringLiteral("netflix");
        service.homeUrl = QStringLiteral("https://www.netflix.com/browse");
        WebPlayerBackend netflix(service, root.path() + QStringLiteral("/app"), root.path() + QStringLiteral("/data"),
                                 nullptr, nullptr);
        QVERIFY(!netflix.launch());
        QCOMPARE(netflix.lastError(), QStringLiteral("Chromium is not installed"));
        QVERIFY(!netflix.running());

        // A file that isn't a program is no launcher.
        const QString systemChromium = system + QStringLiteral("/exports/bin/org.chromium.Chromium");
        QVERIFY(program(systemChromium, false));
        QCOMPARE(WebPlayerBackend::browserProgram(), QString());
        // Flathub's Chromium, the system's installation's; the user's before it.
        QVERIFY(program(systemChromium));
        QCOMPARE(WebPlayerBackend::browserProgram(), systemChromium);
        const QString userChromium = user + QStringLiteral("/exports/bin/org.chromium.Chromium");
        QVERIFY(program(userChromium));
        QCOMPARE(WebPlayerBackend::browserProgram(), userChromium);
        // Google Chrome before Chromium, whichever installation it is in.
        const QString systemChrome = system + QStringLiteral("/exports/bin/com.google.Chrome");
        QVERIFY(program(systemChrome));
        QCOMPARE(WebPlayerBackend::browserProgram(), systemChrome);
        // A command on the PATH before any of Flathub's: the BSDs' chrome,
        // google-chrome before it, and chromium before that.
        QVERIFY(program(bin + QStringLiteral("/chrome")));
        QCOMPARE(WebPlayerBackend::browserProgram(), bin + QStringLiteral("/chrome"));
        QVERIFY(program(bin + QStringLiteral("/google-chrome")));
        QCOMPARE(WebPlayerBackend::browserProgram(), bin + QStringLiteral("/google-chrome"));
        QVERIFY(program(bin + QStringLiteral("/chromium")));
        QCOMPARE(WebPlayerBackend::browserProgram(), bin + QStringLiteral("/chromium"));

        // YouTube's sign-in, read from the profile where it is on this
        // computer, with Chromium's fixed key (--password-store=basic).
        const QString data = root.path() + QStringLiteral("/data");
        YouTubeBackend youtube(data, data, nullptr, nullptr);
        QVERIFY(!youtube.downloadArgs(true).contains(QStringLiteral("--cookies-from-browser")));
        QVERIFY(program(data + QStringLiteral("/youtube/browser/Default/Network/Cookies"), false));
        QCOMPARE(youtube.downloadArgs(true).mid(0, 2),
                 QStringList({ QStringLiteral("--cookies-from-browser"),
                               QStringLiteral("chromium+basictext:") + data + QStringLiteral("/youtube/browser") }));
#endif
    }

    void channelsFourAtOnce() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QStringList ids;
        for (int i = 0; i < 10; ++i)
            ids << QStringLiteral("UCchannel%1").arg(i);
        QFile subscriptions(data.path() + QStringLiteral("/youtube_subscriptions.txt"));
        QVERIFY(subscriptions.open(QIODevice::WriteOnly));
        subscriptions.write(ids.join(QLatin1Char('\n')).toUtf8() + '\n');
        subscriptions.close();

        // The stand-in: each request held until answered, the channel it asks
        // for noted, and the most held at once.
        struct Held {
            QPointer<QTcpSocket> socket;
            QString channel;
        };
        QList<Held> held;
        QStringList asked;
        qsizetype most = 0;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                QByteArray request = socket->property("request").toByteArray() + socket->readAll();
                socket->setProperty("request", request);
                if (!request.contains("\r\n\r\n"))
                    return;
                static const QRegularExpression channel(QStringLiteral("channel_id=([A-Za-z0-9_-]+)"));
                const QString id = channel.match(QString::fromLatin1(request)).captured(1);
                asked << id;
                held << Held{ socket, id };
                most = std::max(most, held.size());
            });
        });
        const auto answer = [&held](const QString &id) {
            const auto it = std::find_if(held.begin(), held.end(), [&id](const Held &h) { return h.channel == id; });
            if (it == held.end())
                return false;
            const QByteArray feed = QStringLiteral(
                "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                "<feed xmlns:yt=\"http://www.youtube.com/xml/schemas/2015\" xmlns=\"http://www.w3.org/2005/Atom\">\n"
                " <title>Channel %1</title>\n"
                " <entry>\n"
                "  <yt:videoId>v-%1</yt:videoId>\n"
                "  <title>Video of %1</title>\n"
                "  <link rel=\"alternate\" href=\"https://www.youtube.com/watch?v=v-%1\"/>\n"
                "  <published>2026-10-01T10:00:00+00:00</published>\n"
                " </entry>\n"
                "</feed>\n").arg(id).toUtf8();
            if (QTcpSocket *socket = it->socket) {
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/atom+xml\r\nContent-Length: "
                              + QByteArray::number(feed.size()) + "\r\nConnection: close\r\n\r\n" + feed);
                socket->disconnectFromHost();
            }
            held.erase(it);
            return true;
        };

        YouTubeBackend youtube(data.path(), data.path(), nullptr, nullptr);
        youtube.setFeedUrl(QUrl(QStringLiteral("http://127.0.0.1:%1/feeds/videos.xml").arg(server.serverPort())));
        QSignalSpy ready(&youtube, &YouTubeBackend::listingReady);
        QVERIFY(!youtube.listing(QStringLiteral("subscriptions")).isValid());

        // Four asked for, no more while none has landed.
        QTRY_COMPARE_WITH_TIMEOUT(held.size(), 4, 5000);
        QTest::qWait(300);
        QCOMPARE(held.size(), 4);
        QCOMPARE(asked, ids.mid(0, 4));

        // The last channel opened meanwhile: asked for as soon as a feed
        // lands, and answered as its own does, before the others have.
        QVERIFY(!youtube.listing(QStringLiteral("channel/UCchannel9")).isValid());
        QVERIFY(answer(ids.at(0)));
        QTRY_COMPARE_WITH_TIMEOUT(asked.size(), 5, 5000);
        QCOMPARE(asked.last(), QStringLiteral("UCchannel9"));
        QVERIFY(answer(QStringLiteral("UCchannel9")));
        QTRY_VERIFY_WITH_TIMEOUT(ready.contains(QVariantList{ QStringLiteral("channel/UCchannel9") }), 5000);
        QVERIFY(!ready.contains(QVariantList{ QStringLiteral("subscriptions") }));
        QCOMPARE(youtube.listing(QStringLiteral("channel/UCchannel9")).toList().value(0).toMap()
                     .value(QStringLiteral("videoId")).toString(),
                 QStringLiteral("v-UCchannel9"));

        // The rest, each answered as it is asked for: never more than four.
        while (asked.size() < ids.size() || !held.isEmpty()) {
            QTRY_VERIFY_WITH_TIMEOUT(!held.isEmpty(), 5000);
            QVERIFY(answer(held.first().channel));
            QTest::qWait(20);
        }
        QCOMPARE(most, 4);
        QCOMPARE(asked.size(), ids.size());
        QStringList sorted = asked;
        sorted.sort();
        QStringList all = ids;
        all.sort();
        QCOMPARE(sorted, all);
        QTRY_VERIFY_WITH_TIMEOUT(ready.contains(QVariantList{ QStringLiteral("subscriptions") }), 5000);
        QCOMPARE(youtube.listing(QStringLiteral("subscriptions")).toList().size(), ids.size());
        QVERIFY(youtube.problem().isEmpty());
    }

    // A channel whose feed doesn't come says why, by its name or ID and for
    // the one it is: opened, as soon as its own feed has failed, not once the
    // slowest of the others has landed, and no branch's preview does. Opened
    // again a while later it alone is asked for again, though the others came
    // and the feed is fresh; a preview asks for nothing. The feed is no
    // fresher for it.
    void aChannelThatFailsSaysSo() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QFile subscriptions(data.path() + QStringLiteral("/youtube_subscriptions.txt"));
        QVERIFY(subscriptions.open(QIODevice::WriteOnly));
        subscriptions.write("UCgood\nUCgone\nUCbusy\nUCslow\n");
        subscriptions.close();
        // The stand-in: UCgone isn't there, UCbusy's answer is an error,
        // UCslow's waits until it is let go, and the rest have their feeds.
        QStringList asked;
        QStringList gone{ QStringLiteral("UCgone") };
        QPointer<QTcpSocket> slow;
        const auto answer = [](QTcpSocket *socket, const QByteArray &status, const QByteArray &body) {
            socket->write("HTTP/1.1 " + status + "\r\nContent-Type: application/atom+xml\r\nContent-Length: "
                          + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
            socket->disconnectFromHost();
        };
        const auto feed = [](const QString &id) {
            return QStringLiteral("<feed xmlns:yt=\"http://www.youtube.com/xml/schemas/2015\""
                                  " xmlns=\"http://www.w3.org/2005/Atom\"><title>Channel %1</title>"
                                  "<entry><yt:videoId>v-%1</yt:videoId><title>Video of %1</title></entry></feed>")
                .arg(id).toUtf8();
        };
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                static const QRegularExpression channel(QStringLiteral("channel_id=([A-Za-z0-9_-]+)"));
                const QString id = channel.match(QString::fromLatin1(socket->readAll())).captured(1);
                if (id.isEmpty())
                    return;
                asked << id;
                if (gone.contains(id))
                    answer(socket, "404 Not Found", "");
                else if (id == QLatin1String("UCbusy"))
                    answer(socket, "500 Internal Server Error", "");
                else if (id == QLatin1String("UCslow"))
                    slow = socket;
                else
                    answer(socket, "200 OK", feed(id));
            });
        });
        YouTubeBackend youtube(data.path(), data.path(), nullptr, nullptr);
        youtube.setFeedUrl(QUrl(QStringLiteral("http://127.0.0.1:%1/feeds/videos.xml").arg(server.serverPort())));
        QSignalSpy ready(&youtube, &YouTubeBackend::listingReady);
        const QString goneChannel = QStringLiteral("channel/UCgone");
        const QString notFound = QStringLiteral("YouTube found no channel UCgone: check its ID in the subscriptions");

        // The refresh's failures in one line of the log.
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("2 of 4 channels could not be loaded, the first: ")));
        QVERIFY(!youtube.listing(goneChannel).isValid());
        QTRY_VERIFY_WITH_TIMEOUT(ready.contains(QVariantList{ goneChannel }), 5000);
        QCOMPARE(youtube.problem(), QString());
        QVERIFY(youtube.listing(goneChannel, true).isValid());
        QCOMPARE(youtube.problem(), QString());
        QVERIFY(youtube.listing(goneChannel).toList().isEmpty());
        QCOMPARE(youtube.problem(), notFound);
        QTRY_VERIFY_WITH_TIMEOUT(slow && youtube.m_channels.pending == 1, 5000);
        QVERIFY(!youtube.listing(QStringLiteral("subscriptions")).isValid());
        answer(slow, "200 OK", feed(QStringLiteral("UCslow")));
        QTRY_VERIFY_WITH_TIMEOUT(ready.contains(QVariantList{ QStringLiteral("subscriptions") }), 5000);
        QCOMPARE(youtube.listing(QStringLiteral("subscriptions")).toList().size(), 2);
        QCOMPARE(youtube.listing(QStringLiteral("channel/UCgood")).toList().size(), 1);
        QCOMPARE(youtube.problem(), QString());
        QVERIFY(youtube.listing(QStringLiteral("channel/UCbusy")).toList().isEmpty());
        QCOMPARE(youtube.problem(),
                 QStringLiteral("Could not load the channel UCbusy: YouTube answered with an error (500)"));
        QCOMPARE(asked.size(), 4);

        failedLongAgo(youtube.m_channels);
        const qint64 filled = youtube.m_channels.loadedMs;
        gone.clear();
        QVERIFY(youtube.listing(goneChannel, true).isValid());
        QTest::qWait(100);
        QCOMPARE(asked.size(), 4);
        ready.clear();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("1 of 4 channels could not be loaded, the first: ")));
        QVERIFY(!youtube.listing(goneChannel).isValid());
        QCOMPARE(youtube.problem(), QString());
        QTRY_VERIFY_WITH_TIMEOUT(ready.contains(QVariantList{ goneChannel }), 5000);
        QCOMPARE(youtube.listing(goneChannel).toList().size(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(youtube.m_channels.pending, 0, 5000);
        asked.sort();
        QCOMPARE(asked, QStringList({ QStringLiteral("UCbusy"), QStringLiteral("UCbusy"), QStringLiteral("UCgone"),
                                      QStringLiteral("UCgone"), QStringLiteral("UCgood"), QStringLiteral("UCslow") }));
        QCOMPARE(youtube.m_channels.loadedMs, filled);

        // Its videos too old and the network gone: they stay, and it says why
        // no newer ones came, by its name.
        server.close();
        // One already open would still be answered.
        youtube.m_nam.clearConnectionCache();
        youtube.m_channels.sources[QStringLiteral("UCgood")].fetchedMs -= 60 * 60 * 1000;
        youtube.m_channels.loadedMs -= 60 * 60 * 1000;
        failedLongAgo(youtube.m_channels);
        ready.clear();
        const QString good = QStringLiteral("channel/UCgood");
        QVERIFY(!youtube.listing(good).isValid());
        QTRY_VERIFY_WITH_TIMEOUT(ready.contains(QVariantList{ good }), 5000);
        QCOMPARE(youtube.listing(good).toList().size(), 1);
        QCOMPARE(youtube.problem(), QStringLiteral("Could not load the channel Channel UCgood: check the network"));
    }

    // A playlist yt-dlp couldn't list says why as soon as its own fetch ends,
    // the others perhaps still on their way, and opened again a while later
    // it is asked for again, the others having come or not; a preview isn't.
    // Without yt-dlp it says so once, and nothing asks round and round.
    void aPlaylistThatFailsIsAskedForAgain() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QVERIFY(QDir(data.path()).mkpath(QStringLiteral("bin")));
        const auto write = [&data](const QString &name, const QByteArray &text) {
            QFile file(data.path() + QLatin1Char('/') + name);
            return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(text) == text.size();
        };
        const auto asked = [&data]() {
            QFile file(data.path() + QStringLiteral("/bin/asked"));
            return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
        };
        QVERIFY(write(QStringLiteral("youtube_playlists.txt"), "PLslow\nPLbroken\n"));
        QVERIFY(write(QStringLiteral("bin/yt-dlp"),
                      "#!/bin/sh\n"
                      "here=$(dirname \"$0\")\n"
                      "for last; do :; done\n"
                      "echo \"$last\" >> \"$here/asked\"\n"
                      "case \"$last\" in\n"
                      "  *PLslow) sleep 3 ;;\n"
                      "  *) [ -e \"$here/good\" ] || { echo 'ERROR: [youtube:tab] PLbroken: The playlist does not exist.' >&2; exit 1; } ;;\n"
                      "esac\n"
                      "echo '{\"id\":\"a\",\"title\":\"A\"}'\n"));
        const QString program = data.path() + QStringLiteral("/bin/yt-dlp");
        QVERIFY(QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        YouTubeBackend youtube(data.path(), data.path(), nullptr, nullptr);
        QSignalSpy ready(&youtube, &YouTubeBackend::listingReady);
        const QString broken = QStringLiteral("playlist/PLbroken");
        QVERIFY(!youtube.listing(broken).isValid());
        QTRY_VERIFY_WITH_TIMEOUT(ready.contains(QVariantList{ broken }), 5000);
        QCOMPARE(youtube.m_playlists.pending, 1);
        QVERIFY(youtube.listing(broken).toList().isEmpty());
        QCOMPARE(youtube.problem(), QStringLiteral("Could not load the playlists: The playlist does not exist."));
        QTRY_COMPARE_WITH_TIMEOUT(youtube.m_playlists.pending, 0, 10000);
        QCOMPARE(asked(), 2);

        failedLongAgo(youtube.m_playlists);
        QVERIFY(write(QStringLiteral("bin/good"), "\n"));
        QVERIFY(youtube.listing(broken, true).isValid());
        QTest::qWait(100);
        QCOMPARE(asked(), 2);
        ready.clear();
        QVERIFY(!youtube.listing(broken).isValid());
        QCOMPARE(youtube.problem(), QString());
        QTRY_VERIFY_WITH_TIMEOUT(ready.contains(QVariantList{ broken }), 5000);
        QCOMPARE(youtube.listing(broken).toList().size(), 1);
        QCOMPARE(youtube.problem(), QString());
        QCOMPARE(asked(), 3);

        const QByteArray path = qgetenv("PATH");
        const auto back = qScopeGuard([&path] { qputenv("PATH", path); });
        qputenv("PATH", data.path().toUtf8());
        QVERIFY(QFile::remove(program));
        YouTubeBackend without(data.path(), data.path(), nullptr, nullptr);
        if (!ytdlp::locate(data.path()).isEmpty())
            QSKIP("yt-dlp is installed here where every PATH finds it");
        QSignalSpy answered(&without, &YouTubeBackend::listingReady);
        connect(&without, &YouTubeBackend::listingReady, this, [&without](const QString &folder) {
            without.listing(folder);
        });
        QVERIFY(!without.listing(broken).isValid());
        QTRY_VERIFY_WITH_TIMEOUT(answered.contains(QVariantList{ broken }), 5000);
        QTest::qWait(200);
        QCOMPARE(answered.count(QVariantList{ broken }), 1);
        QVERIFY(without.listing(broken).toList().isEmpty());
        QVERIFY(without.problem().startsWith(QStringLiteral("Could not load the playlists")));
    }

    // The two lists typed in Settings (modules.<id>.subscriptions and
    // playlists, lists of lines): Home has their folders with no file there,
    // and the channels are Settings' first, then the file's, each once, a
    // link's channel taken from it.
    void listsFromSettings() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const auto write = [&data](const QString &name, const QByteArray &text) {
            QFile file(data.path() + QLatin1Char('/') + name);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            file.write(text);
        };
        const auto names = [](const QVariant &listing) {
            QStringList out;
            for (const QVariant &entry : listing.toList())
                out << entry.toMap().value(QStringLiteral("name")).toString();
            return out;
        };
        write(QStringLiteral("config.json"), "{}");
        AppCore core(data.path(), data.path());
        YouTubeBackend youtube(data.path(), data.path(), &core, nullptr);
        QCOMPARE(names(youtube.listing(QStringLiteral("home"))), QStringList({ QStringLiteral("Search") }));

        // (Built, not written out as a raw string: moc reads a link's two
        // slashes in one as a comment's, and finds no class in the file.)
        const QJsonObject module{
            { QStringLiteral("subscriptions"),
              QJsonArray{ QStringLiteral("UCtyped"), QStringLiteral(" "),
                          QStringLiteral("https://www.youtube.com/channel/UClinked/videos") } },
            { QStringLiteral("playlists"),
              QJsonArray{ QStringLiteral("Mixes | https://www.youtube.com/playlist?list=PLexample123") } } };
        write(QStringLiteral("config.json"),
              QJsonDocument(QJsonObject{ { QStringLiteral("modules"),
                                           QJsonObject{ { QStringLiteral("com.osdos.youtube"), module } } } }).toJson());
        QCOMPARE(names(youtube.listing(QStringLiteral("home"))),
                 QStringList({ QStringLiteral("Search"), QStringLiteral("Subscriptions"), QStringLiteral("Channels"),
                               QStringLiteral("Playlists") }));

        write(QStringLiteral("youtube_subscriptions.txt"), "# mine\nUCfile\nUCtyped\n");
        QStringList asked;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&asked, socket] {
                const QByteArray request = socket->property("request").toByteArray() + socket->readAll();
                socket->setProperty("request", request);
                if (!request.contains("\r\n\r\n"))
                    return;
                static const QRegularExpression channel(QStringLiteral("channel_id=([A-Za-z0-9_-]+)"));
                asked << channel.match(QString::fromLatin1(request)).captured(1);
                socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                socket->disconnectFromHost();
            });
        });
        youtube.setFeedUrl(QUrl(QStringLiteral("http://127.0.0.1:%1/feeds/videos.xml").arg(server.serverPort())));
        youtube.listing(QStringLiteral("subscriptions"));
        QTRY_COMPARE_WITH_TIMEOUT(asked.size(), 3, 5000);
        QCOMPARE(asked, QStringList({ QStringLiteral("UCtyped"), QStringLiteral("UClinked"), QStringLiteral("UCfile") }));
    }

    // Shorts are left out with DISPLAY SHORTS off, in either form it is
    // saved in (false, or an older config's "OFF"); unset, or on, they stay.
    void shortsWithDisplayShortsOff() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        AppCore core(data.path(), data.path());
        YouTubeBackend youtube(data.path(), data.path(), &core, nullptr);
        QVERIFY(core.add_to_list(QStringLiteral("com.osdos.youtube"), QStringLiteral("favorites"),
                                 QVariantMap{ { "name", "A Talk" }, { "path", "video/a" } }, 100));
        QVERIFY(core.add_to_list(QStringLiteral("com.osdos.youtube"), QStringLiteral("favorites"),
                                 QVariantMap{ { "name", "A Short" }, { "path", "video/s" }, { "isShort", true } }, 100));
        const auto count = [&youtube] { return youtube.entries(QStringLiteral("favorites")).toList().size(); };
        QCOMPARE(count(), 2);
        for (const QVariant &off : { QVariant(false), QVariant(QStringLiteral("OFF")) }) {
            QVERIFY(core.save_setting(QStringLiteral("com.osdos.youtube"), QStringLiteral("display_shorts"), off));
            QCOMPARE(count(), 1);
        }
        for (const QVariant &on : { QVariant(true), QVariant(QStringLiteral("ON")) }) {
            QVERIFY(core.save_setting(QStringLiteral("com.osdos.youtube"), QStringLiteral("display_shorts"), on));
            QCOMPARE(count(), 2);
        }
    }

    // A search's matches, against a stand-in yt-dlp that answers each run
    // with another video: kept while the folder is browsed (and MORE loads
    // onto them), and asked for afresh once forgetSearches() has let them go,
    // as it does before a search typed in is opened. A search on its way
    // isn't dropped, and lands where it was asked for.
    void searchesAskedAfresh() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QVERIFY(QDir(data.path()).mkpath(QStringLiteral("bin")));
        const QString bin = data.path() + QStringLiteral("/bin/yt-dlp");
        QFile script(bin);
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/bin/sh\n"
                     "here=$(dirname \"$0\")\n"
                     "n=$(cat \"$here/runs\" 2>/dev/null || echo 0)\n"
                     "n=$((n + 1))\n"
                     "echo $n > \"$here/runs\"\n"
                     "[ -f \"$here/slow\" ] && sleep 1\n"
                     "printf '{\"id\":\"run%s\",\"title\":\"Run %s\"}\\n' $n $n\n");
        script.close();
        QVERIFY(script.setPermissions(script.permissions() | QFileDevice::ExeOwner));

        const auto ids = [](const QVariant &listing) {
            QStringList out;
            for (const QVariant &entry : listing.toList())
                out << entry.toMap().value(QStringLiteral("videoId")).toString();
            return out;
        };
        const QString cats = QStringLiteral("search/cats");
        YouTubeBackend youtube(data.path(), data.path(), nullptr, nullptr);
        QSignalSpy ready(&youtube, &YouTubeBackend::listingReady);
        QVERIFY(!youtube.listing(cats).isValid());
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 5000);
        QCOMPARE(ids(youtube.listing(cats)), QStringList({ QStringLiteral("run1") }));
        QCOMPARE(ids(youtube.listing(cats)), QStringList({ QStringLiteral("run1") }));

        // The same words typed in again: YouTube asked once more.
        youtube.forgetSearches();
        QVERIFY(!youtube.listing(cats).isValid());
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 2, 5000);
        QCOMPARE(ids(youtube.listing(cats)), QStringList({ QStringLiteral("run2") }));

        // Let go while on its way: it lands all the same, and only once.
        QFile slow(data.path() + QStringLiteral("/bin/slow"));
        QVERIFY(slow.open(QIODevice::WriteOnly));
        slow.close();
        const QString dogs = QStringLiteral("search/dogs");
        QVERIFY(!youtube.listing(dogs).isValid());
        youtube.forgetSearches();
        QVERIFY(!youtube.listing(dogs).isValid());
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 3, 5000);
        QCOMPARE(ids(youtube.listing(dogs)), QStringList({ QStringLiteral("run3") }));
        QTest::qWait(1500);
        QCOMPARE(ready.size(), 3);
    }

    // MORE on a search, against a stand-in yt-dlp whose matches move down
    // one place after the first page, as YouTube's order does between two
    // searches: the video the page before ended on, given again, is listed
    // once, and the page counts whole for whether there are more. A page
    // short of a whole one is the last: no MORE after it.
    void searchMoreListsEachVideoOnce() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QVERIFY(QDir(data.path()).mkpath(QStringLiteral("bin")));
        QFile script(data.path() + QStringLiteral("/bin/yt-dlp"));
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/bin/sh\n"
                     "echo \"$@\" > \"$(dirname \"$0\")/args\"\n"
                     "while [ $# -gt 0 ]; do [ \"$1\" = -I ] && range=$2; shift; done\n"
                     "first=${range%%:*}; last=${range##*:}\n"
                     "i=$first; end=$last\n"
                     "if [ $first -gt 1 ]; then i=$((first - 1)); end=$((last - 1)); fi\n"
                     "if [ $first -gt 40 ]; then end=$((first + 3)); fi\n"
                     "while [ $i -le $end ]; do printf '{\"id\":\"v%s\",\"title\":\"V %s\"}\\n' $i $i; i=$((i + 1)); done\n");
        script.close();
        QVERIFY(script.setPermissions(script.permissions() | QFileDevice::ExeOwner));

        const auto ids = [](const QVariant &listing) {
            QStringList out;
            for (const QVariant &entry : listing.toList()) {
                const QString id = entry.toMap().value(QStringLiteral("videoId")).toString();
                out << (id.isEmpty() ? entry.toMap().value(QStringLiteral("name")).toString() : id);
            }
            return out;
        };
        const auto videos = [](int from, int to) {
            QStringList out;
            for (int i = from; i <= to; ++i)
                out << QStringLiteral("v%1").arg(i);
            return out;
        };
        const QString cats = QStringLiteral("search/cats");
        YouTubeBackend youtube(data.path(), data.path(), nullptr, nullptr);
        QSignalSpy ready(&youtube, &YouTubeBackend::listingReady);
        QVERIFY(!youtube.listing(cats).isValid());
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 5000);
        QCOMPARE(ids(youtube.listing(cats)), videos(1, 20) << QStringLiteral("More…"));
        // Its output asked for in UTF-8, as it is read (Windows' pipes are
        // in the system's code page otherwise).
        QFile args(data.path() + QStringLiteral("/bin/args"));
        QVERIFY(args.open(QIODevice::ReadOnly));
        QVERIFY(args.readAll().startsWith("--encoding utf-8 "));
        // While the page is on its way, the line says so, and the folder is
        // told at once to show it.
        youtube.loadMore(cats);
        QCOMPARE(ids(youtube.listing(cats)), videos(1, 20) << QStringLiteral("Loading…"));
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 2, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(ids(youtube.listing(cats)), videos(1, 39) << QStringLiteral("More…"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 3, 5000);
        youtube.loadMore(cats);
        QTRY_COMPARE_WITH_TIMEOUT(ids(youtube.listing(cats)), videos(1, 44), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 5, 5000);
    }

    // Where a web player's title opens, against a stand-in for TMDB and
    // Wikidata: the service's page for the id Wikidata gives, but its
    // search for the title's name when that id isn't of the plain form a
    // service's id takes (anyone can edit Wikidata, and the address goes to
    // the browser).
    void webTitleIdsOfPlainFormOnly() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QFile key(data.path() + QStringLiteral("/tmdb_api_key.txt"));
        QVERIFY(key.open(QIODevice::WriteOnly));
        key.write("fake-key\n");
        key.close();

        QString wikidataId;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&wikidataId, socket] {
                const QByteArray request = socket->property("request").toByteArray() + socket->readAll();
                socket->setProperty("request", request);
                if (!request.contains("\r\n\r\n"))
                    return;
                const QByteArray body = request.startsWith("GET /sparql")
                    ? QJsonDocument(QJsonObject{ { QStringLiteral("results"), QJsonObject{
                          { QStringLiteral("bindings"), QJsonArray{ QJsonObject{
                              { QStringLiteral("id"), QJsonObject{ { QStringLiteral("value"), wikidataId } } } } } } } } })
                          .toJson(QJsonDocument::Compact)
                    : QByteArray(R"({"imdb_id":"tt0000001"})");
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                              + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        });
        const QByteArray base = QByteArrayLiteral("http://127.0.0.1:") + QByteArray::number(server.serverPort());
        qputenv("OSDOS_TMDB_URL", base + "/3");
        qputenv("OSDOS_WIKIDATA_URL", base + "/sparql");
        TmdbCatalog::Service service;
        service.providerName       = QStringLiteral("Stand-in");
        service.fallbackProviderId = 1;
        service.homeLabel          = QStringLiteral("Home");
        service.titleUrl           = QStringLiteral("https://service.invalid/title/%1");
        service.searchUrl          = QStringLiteral("https://service.invalid/search?q=%1");
        service.wikidataProperty   = QStringLiteral("P1874");
        TmdbCatalog catalog(data.path(), nullptr, service);
        qunsetenv("OSDOS_TMDB_URL");
        qunsetenv("OSDOS_WIKIDATA_URL");
        QSignalSpy ready(&catalog, &TmdbCatalog::titleUrlReady);
        const QVariantMap title{ { QStringLiteral("path"), QStringLiteral("title/movie/7") },
                                 { QStringLiteral("title"), QStringLiteral("Dune") },
                                 { QStringLiteral("mediaType"), QStringLiteral("movie") },
                                 { QStringLiteral("tmdbId"), 7 } };
        const auto opened = [&](const QString &id) {
            wikidataId = id;
            ready.clear();
            catalog.resolveTitleUrl(title);
            if (!ready.wait(5000))
                return QString();
            return ready.first().at(1).toString();
        };
        QCOMPARE(opened(QStringLiteral("80100172")), QStringLiteral("https://service.invalid/title/80100172"));
        QCOMPARE(opened(QStringLiteral("amzn1.dv-gti_x~y")), QStringLiteral("https://service.invalid/title/amzn1.dv-gti_x~y"));
        const QString search = QStringLiteral("https://service.invalid/search?q=Dune");
        QCOMPARE(opened(QStringLiteral("1\" \"--kiosk-printing")), search);
        QCOMPARE(opened(QStringLiteral("1/../../elsewhere")), search);
        QCOMPARE(opened(QStringLiteral("1?next=evil")), search);
        QCOMPARE(opened(QString()), search);
    }

    // Where the service's search opens the title itself (Prime Video), the
    // search's address carries it for the browser: its names in every
    // language TMDB knows one in, what it is and its year, or its name alone
    // where TMDB doesn't answer. Wikidata's id still comes before the search.
    void webTitleCarriedByTheSearch() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QFile key(data.path() + QStringLiteral("/tmdb_api_key.txt"));
        QVERIFY(key.open(QIODevice::WriteOnly));
        key.write("fake-key\n");
        key.close();

        QByteArray asked, query, wikidataId;
        bool answers = true;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                const QByteArray request = socket->property("request").toByteArray() + socket->readAll();
                socket->setProperty("request", request);
                if (!request.contains("\r\n\r\n"))
                    return;
                const bool wikidata = request.startsWith("GET /sparql");
                (wikidata ? query : asked) = request.left(request.indexOf("\r\n"));
                QByteArray body = "{}";
                if (wikidata && !wikidataId.isEmpty())
                    body = "{\"results\":{\"bindings\":[{\"id\":{\"value\":\"" + wikidataId + "\"}}]}}";
                else if (!wikidata && request.contains("/movie/7"))
                    body = QStringLiteral("{\"title\":\"Dune\",\"original_title\":\"Dune\",\"release_date\":\"2021-09-15\","
                                          "\"external_ids\":{\"imdb_id\":\"tt0000007\"},\"translations\":{\"translations\":["
                                          "{\"data\":{\"title\":\"\"}},{\"data\":{\"title\":\"\u00c7\u00f6l & \\\"Gezegeni\\\"\"}},"
                                          "{\"data\":{\"title\":\"Dune\"}}]}}").toUtf8();
                else if (!wikidata)
                    body = "{\"name\":\"Reacher\",\"original_name\":\"Reacher\",\"first_air_date\":\"2022-02-03\"}";
                socket->write((answers || wikidata ? QByteArray("HTTP/1.1 200 OK") : QByteArray("HTTP/1.1 500 No"))
                              + "\r\nContent-Type: application/json\r\nContent-Length: "
                              + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        });
        const QByteArray base = QByteArrayLiteral("http://127.0.0.1:") + QByteArray::number(server.serverPort());
        qputenv("OSDOS_TMDB_URL", base + "/3");
        qputenv("OSDOS_WIKIDATA_URL", base + "/sparql");
        TmdbCatalog::Service service;
        service.providerName       = QStringLiteral("Stand-in");
        service.fallbackProviderId = 1;
        service.homeLabel          = QStringLiteral("Home");
        service.titleUrl           = QStringLiteral("https://service.invalid/title/%1?autoplay=1");
        service.searchUrl          = QStringLiteral("https://service.invalid/search?q=%1");
        service.wikidataProperty   = QStringLiteral("P14440");
        service.searchOpensTitle   = true;
        TmdbCatalog catalog(data.path(), nullptr, service);
        qunsetenv("OSDOS_TMDB_URL");
        qunsetenv("OSDOS_WIKIDATA_URL");
        QSignalSpy ready(&catalog, &TmdbCatalog::titleUrlReady);
        const auto opened = [&](const QString &name, const QString &type, int id) {
            ready.clear();
            catalog.resolveTitleUrl({ { QStringLiteral("path"), QStringLiteral("title/x") },
                                      { QStringLiteral("title"), name },
                                      { QStringLiteral("mediaType"), type },
                                      { QStringLiteral("tmdbId"), id } });
            if (ready.isEmpty() && !ready.wait(5000))
                return QString();
            return ready.first().at(1).toString();
        };
        // What scripts/web-title.js reads of it.
        const auto carried = [](const QString &url) {
            const QString mark = QStringLiteral("#osdos-title=");
            const qsizetype at = url.indexOf(mark);
            return at < 0 ? QJsonObject()
                          : QJsonDocument::fromJson(QByteArray::fromPercentEncoding(
                                url.mid(at + mark.size()).toLatin1())).object();
        };

        QString url = opened(QStringLiteral("Dune (2021)"), QStringLiteral("movie"), 7);
        QVERIFY2(url.startsWith(QStringLiteral("https://service.invalid/search?q=Dune%20%282021%29#osdos-title=%7B")),
                 qPrintable(url));
        // Nothing in it that would end a word or the address.
        QVERIFY2(!url.contains(QRegularExpression(QStringLiteral("[\"' <>\\\\]|#.*[#&]"))), qPrintable(url));
        QCOMPARE(carried(url),
                 (QJsonObject{ { QStringLiteral("names"), QJsonArray{ QStringLiteral("Dune (2021)"), QStringLiteral("Dune"),
                                                                     QStringLiteral("\u00c7\u00f6l & \"Gezegeni\"") } },
                               { QStringLiteral("type"), QStringLiteral("movie") },
                               { QStringLiteral("year"), 2021 } }));
        // One request to TMDB for it all, and Wikidata asked by IMDb's id.
        QVERIFY2(asked.contains("/3/movie/7?append_to_response=external_ids%2Ctranslations&"), asked.constData());
        QVERIFY2(query.contains("tt0000007"), query.constData());

        QCOMPARE(carried(opened(QStringLiteral("Reacher"), QStringLiteral("tv"), 8)),
                 (QJsonObject{ { QStringLiteral("names"), QJsonArray{ QStringLiteral("Reacher") } },
                               { QStringLiteral("type"), QStringLiteral("tv") },
                               { QStringLiteral("year"), 2022 } }));

        const QJsonObject nameAlone{ { QStringLiteral("names"), QJsonArray{ QStringLiteral("Dune") } },
                                     { QStringLiteral("type"), QStringLiteral("movie") } };
        // No TMDB id, or no answer.
        QCOMPARE(carried(opened(QStringLiteral("Dune"), QStringLiteral("movie"), 0)), nameAlone);
        answers = false;
        QCOMPARE(carried(opened(QStringLiteral("Dune"), QStringLiteral("movie"), 7)), nameAlone);
        answers = true;

        wikidataId = "0ABC";
        QCOMPARE(opened(QStringLiteral("Dune"), QStringLiteral("movie"), 7),
                 QStringLiteral("https://service.invalid/title/0ABC?autoplay=1"));
    }

    // A title's details in a language TMDB has no story in, against a
    // stand-in for TMDB: the story asked for in English. That request
    // failing, the details are told without it and not kept, so the next
    // look asks again and is told the English story, which is kept.
    void webDetailsWithoutTheEnglishStoryAreNotKept() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QFile key(data.path() + QStringLiteral("/tmdb_api_key.txt"));
        QVERIFY(key.open(QIODevice::WriteOnly));
        key.write("fake-key\n");
        key.close();

        int translated = 0, english = 0;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&translated, &english, socket] {
                const QByteArray request = socket->property("request").toByteArray() + socket->readAll();
                socket->setProperty("request", request);
                if (!request.contains("\r\n\r\n"))
                    return;
                QByteArray status = "200 OK", body;
                if (!request.contains("language=en-US")) {
                    ++translated;
                    body = R"({"title":"Dune","overview":""})";
                } else if (++english == 1) {
                    status = "500 Internal Server Error";
                } else {
                    body = R"({"title":"Dune","overview":"A story."})";
                }
                socket->write("HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\nContent-Length: "
                              + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        });
        qputenv("OSDOS_TMDB_URL", QByteArrayLiteral("http://127.0.0.1:") + QByteArray::number(server.serverPort()) + "/3");
        TmdbCatalog::Service service;
        service.providerName = QStringLiteral("Stand-in");
        service.homeLabel    = QStringLiteral("Home");
        TmdbCatalog catalog(data.path(), nullptr, service);
        qunsetenv("OSDOS_TMDB_URL");
        catalog.setLanguage(QStringLiteral("de-DE"));
        QSignalSpy ready(&catalog, &TmdbCatalog::detailsReady);
        const QVariantMap title{ { QStringLiteral("path"), QStringLiteral("title/movie/7") },
                                 { QStringLiteral("mediaType"), QStringLiteral("movie") },
                                 { QStringLiteral("tmdbId"), 7 } };
        const auto summary = [&ready](int at) {
            return ready.at(at).at(1).toMap().value(QStringLiteral("summary")).toString();
        };
        catalog.loadDetails(title);
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 5000);
        QCOMPARE(english, 1);
        QCOMPARE(summary(0), QString());
        catalog.loadDetails(title);
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 2, 5000);
        QCOMPARE(translated, 2);
        QCOMPARE(english, 2);
        QCOMPARE(summary(1), QStringLiteral("A story."));
        catalog.loadDetails(title);
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 3, 5000);
        QCOMPARE(translated, 2);
        QCOMPARE(summary(2), QStringLiteral("A story."));
    }

    // A web player's catalogue against a stand-in for TMDB whose first
    // look for the service's provider fails: what waited goes on with the
    // service's usual id, and the next list asks again and is given the
    // region's own. MORE on a list reads Loading… while its page is on
    // its way, the folder told at once.
    void webProviderLookupAskedAgainAfterAFailure() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QFile key(data.path() + QStringLiteral("/tmdb_api_key.txt"));
        QVERIFY(key.open(QIODevice::WriteOnly));
        key.write("fake-key\n");
        key.close();

        int lookups = 0;
        QStringList providers;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&lookups, &providers, socket] {
                const QByteArray request = socket->property("request").toByteArray() + socket->readAll();
                socket->setProperty("request", request);
                if (!request.contains("\r\n\r\n"))
                    return;
                QByteArray status = "200 OK", body;
                if (request.startsWith("GET /3/watch/providers")) {
                    if (++lookups == 1)
                        status = "500 Internal Server Error";
                    else
                        body = R"({"results":[{"provider_name":"Stand-in","provider_id":42}]})";
                } else {
                    const QByteArray line = request.left(request.indexOf("\r\n"));
                    const QRegularExpression with(QStringLiteral("with_watch_providers=(\\d+)"));
                    providers << with.match(QString::fromLatin1(line)).captured(1);
                    body = R"({"page":1,"total_pages":3,"results":[{"id":7,"title":"Dune","name":"Dune"}]})";
                }
                socket->write("HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\nContent-Length: "
                              + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        });
        qputenv("OSDOS_TMDB_URL", QByteArrayLiteral("http://127.0.0.1:") + QByteArray::number(server.serverPort()) + "/3");
        TmdbCatalog::Service service;
        service.providerName       = QStringLiteral("Stand-in");
        service.fallbackProviderId = 1;
        service.homeLabel          = QStringLiteral("Home");
        TmdbCatalog catalog(data.path(), nullptr, service);
        qunsetenv("OSDOS_TMDB_URL");
        QSignalSpy ready(&catalog, &TmdbCatalog::listingReady);
        const auto names = [](const QVariant &listing) {
            QStringList out;
            for (const QVariant &entry : listing.toList())
                out << entry.toMap().value(QStringLiteral("name")).toString();
            return out;
        };

        const QString movies = QStringLiteral("movie/popular"), shows = QStringLiteral("tv/popular");
        QVERIFY(!catalog.listing(movies).isValid());
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 5000);
        QCOMPARE(lookups, 1);
        QCOMPARE(providers, QStringList{ QStringLiteral("1") });
        QVERIFY(!catalog.listing(shows).isValid());
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 2, 5000);
        QCOMPARE(lookups, 2);
        QCOMPARE(providers.last(), QStringLiteral("42"));

        QCOMPARE(names(catalog.listing(shows)), (QStringList{ QStringLiteral("Dune"), QStringLiteral("More…") }));
        catalog.loadMore(shows);
        QCOMPARE(names(catalog.listing(shows)), (QStringList{ QStringLiteral("Dune"), QStringLiteral("Loading…") }));
        // The folder told of Loading…, and then of its page: on a busy
        // machine the two come as one.
        QTRY_VERIFY_WITH_TIMEOUT(ready.size() >= 3, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(names(catalog.listing(shows)),
                                  (QStringList{ QStringLiteral("Dune"), QStringLiteral("Dune"), QStringLiteral("More…") }), 5000);
        QCOMPARE(lookups, 2);
    }

    // A search TMDB turns away for asking too much (429): waited out as long
    // as its answer says and asked again, and said meanwhile as what it is,
    // not as a network that is down. A pause longer than anyone waits is said
    // at once, with the titles that were answered for, and nothing more is
    // asked while it lasts. A title answered for in one search isn't asked
    // about in the next.
    void webSearchKeepsWhatWasAnswered() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QFile key(data.path() + QStringLiteral("/tmdb_api_key.txt"));
        QVERIFY(key.open(QIODevice::WriteOnly));
        key.write("fake-key\n");
        key.close();

        // What the titles' requests are answered with, in the order they
        // come, "" once these are through: "200 OK".
        QByteArrayList answers;
        QByteArray lookup;
        int asked = 0;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                const QByteArray request = socket->property("request").toByteArray() + socket->readAll();
                socket->setProperty("request", request);
                if (!request.contains("\r\n\r\n"))
                    return;
                const QByteArray path = request.split(' ').value(1).split('?').value(0);
                QByteArray status = "200 OK", body;
                if (path == "/3/watch/providers/movie") {
                    status = lookup;
                    body = R"({"results":[{"provider_name":"Stand-in","provider_id":42}]})";
                } else if (path == "/3/search/multi") {
                    body = R"({"results":[{"id":1,"media_type":"movie","title":"One"},{"id":2,"media_type":"tv","name":"Two"},)"
                           R"({"id":3,"media_type":"movie","title":"Three"}]})";
                } else {
                    ++asked;
                    if (!answers.isEmpty())
                        status = answers.takeFirst();
                    // The third isn't on the service.
                    body = "{\"id\":1,\"results\":{\"US\":{\"flatrate\":[{\"provider_id\":"
                           + QByteArray(path == "/3/movie/3/watch/providers" ? "7" : "42") + "}]}}}";
                }
                socket->write("HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\nContent-Length: "
                              + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        });
        qputenv("OSDOS_TMDB_URL", QByteArrayLiteral("http://127.0.0.1:") + QByteArray::number(server.serverPort()) + "/3");
        TmdbCatalog::Service service;
        service.providerName       = QStringLiteral("Stand-in");
        service.fallbackProviderId = 42;
        service.homeLabel          = QStringLiteral("Home");
        TmdbCatalog waited(data.path(), nullptr, service), turnedAway(data.path(), nullptr, service),
            cutShort(data.path(), nullptr, service);
        qunsetenv("OSDOS_TMDB_URL");
        const auto names = [](const QVariant &listing) {
            QStringList out;
            for (const QVariant &entry : listing.toList())
                out << entry.toMap().value(QStringLiteral("name")).toString();
            return out;
        };
        const QStringList both{ QStringLiteral("One"), QStringLiteral("Two") };
        const QString words = QStringLiteral("search/o"), other = QStringLiteral("search/t");

        lookup = "200 OK";
        answers = { "200 OK", "429 Too Many Requests\r\nRetry-After: 1", "429 Too Many Requests\r\nRetry-After: 1" };
        {
            QSignalSpy ready(&waited, &TmdbCatalog::listingReady);
            QStringList said;
            connect(&waited, &TmdbCatalog::problemChanged, &waited, [&] { said << waited.problem(); });
            QVERIFY(!waited.listing(words).isValid());
            QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 8000);
            QCOMPARE(names(waited.listing(words)), both);
            QCOMPARE(said, (QStringList{ QStringLiteral("TMDB is busy: waiting a few seconds"), QString() }));
            QCOMPARE(asked, 5);
        }

        asked = 0;
        answers = { "200 OK", "429 Too Many Requests\r\nRetry-After: 900", "429 Too Many Requests\r\nRetry-After: 900" };
        {
            QSignalSpy ready(&turnedAway, &TmdbCatalog::listingReady);
            QVERIFY(!turnedAway.listing(words).isValid());
            QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 3000);
            QVERIFY(names(turnedAway.listing(words)).size() <= 1);
            QCOMPARE(turnedAway.problem(), QStringLiteral("TMDB is busy: try again in a minute"));
            QCOMPARE(asked, 3);
            QVERIFY(!turnedAway.listing(other).isValid());
            QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 2, 3000);
            QCOMPARE(turnedAway.listing(other).toList().size(), 0);
            QCOMPARE(asked, 3);
        }

        // One title's request fails, and so does the look for the service's
        // id: the search goes by its usual one, and is complete with one
        // request more.
        asked = 0;
        lookup = "500 Internal Server Error";
        answers = { "200 OK", "200 OK", "500 Internal Server Error" };
        QSignalSpy ready(&cutShort, &TmdbCatalog::listingReady);
        QVERIFY(!cutShort.listing(words).isValid());
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 3000);
        QVERIFY(!names(cutShort.listing(words)).isEmpty());
        QCOMPARE(cutShort.problem(), QStringLiteral("Could not reach TMDB: check the network"));
        QCOMPARE(asked, 3);
        QVERIFY(!cutShort.listing(other).isValid());
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 2, 3000);
        QCOMPARE(names(cutShort.listing(other)), both);
        QCOMPARE(asked, 4);
    }

    // A web player's catalogue with no TMDB key says so, and says that it
    // is the key (keyMissing), for the browser to offer the module's
    // settings; a visit starting again clears both.
    void webCatalogSaysTheKeyIsMissing() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        TmdbCatalog::Service service;
        service.providerName = QStringLiteral("Stand-in");
        service.homeLabel    = QStringLiteral("Home");
        TmdbCatalog catalog(data.path(), nullptr, service);
        QVERIFY(!catalog.keyMissing());
        QCOMPARE(catalog.listing(QStringLiteral("movie")).toList().size(), 0);
        QVERIFY(catalog.keyMissing());
        QVERIFY(catalog.problem().startsWith(QStringLiteral("No TMDB API key")));
        QCOMPARE(catalog.property("keyMissing").toBool(), true);
        catalog.listing(QStringLiteral("home"));
        QVERIFY(!catalog.keyMissing());
        QVERIFY(catalog.problem().isEmpty());
    }

    // The playlists' videos from a stand-in yt-dlp (the data folder's
    // bin/yt-dlp, which writes down the playlists it is asked for): fetched
    // as one is opened, every listed playlist at once, the one opened
    // answered as its own videos land (not once a slow one's have), a
    // removed video's tombstone left out, the name yt-dlp reports given to
    // the folder the file doesn't name, and kept: opened again, nothing is
    // asked for again.
    void playlistsFromYtDlp() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const auto write = [&data](const QString &name, const QByteArray &text) {
            QFile file(data.path() + QLatin1Char('/') + name);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            file.write(text);
        };
        const auto names = [](const QVariant &listing) {
            QStringList out;
            for (const QVariant &entry : listing.toList())
                out << entry.toMap().value(QStringLiteral("name")).toString();
            return out;
        };
        QVERIFY(QDir().mkpath(data.path() + QStringLiteral("/bin")));
        write(QStringLiteral("bin/yt-dlp"),
              "#!/bin/sh\n"
              "for last; do :; done\n"
              "echo \"$last\" >> \"$(dirname \"$0\")/asked\"\n"
              "case \"$last\" in *PLbroken) exit 1 ;; *PLfirst) sleep 3 ;; esac\n"
              "id=${last##*=}\n"
              "printf '{\"id\":\"one-%s\",\"title\":\"First of %s\",\"channel\":\"Chan\",\"playlist_title\":\"Title %s\"}\\n' \"$id\" \"$id\" \"$id\"\n"
              "printf '{\"id\":\"gone\",\"title\":\"[Deleted video]\"}\\n'\n"
              "printf '{\"id\":\"two-%s\",\"title\":\"Second of %s\",\"uploader\":\"Up\"}\\n' \"$id\" \"$id\"\n");
        QVERIFY(QFile::setPermissions(data.path() + QStringLiteral("/bin/yt-dlp"),
                                      QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        write(QStringLiteral("config.json"), "{}");
        write(QStringLiteral("youtube_playlists.txt"), "PLfirst\nMine | PLsecond\nPLbroken\n");
        const auto asked = [&data]() {
            QFile file(data.path() + QStringLiteral("/bin/asked"));
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts)
                                                  : QStringList();
        };
        AppCore core(data.path(), data.path());
        YouTubeBackend youtube(data.path(), data.path(), &core, nullptr);
        QSignalSpy ready(&youtube, &YouTubeBackend::listingReady);
        QCOMPARE(names(youtube.listing(QStringLiteral("playlists"))),
                 QStringList({ QStringLiteral("PLfirst"), QStringLiteral("Mine"), QStringLiteral("PLbroken") }));
        // Only a branch's preview: not fetched.
        QVERIFY(!youtube.listing(QStringLiteral("playlist/PLfirst"), true).isValid());
        QTest::qWait(200);
        QVERIFY(asked().isEmpty());

        QVERIFY(!youtube.listing(QStringLiteral("playlist/PLsecond")).isValid());
        QElapsedTimer opened;
        opened.start();
        QTRY_VERIFY_WITH_TIMEOUT(ready.count() >= 1, 10000);
        QVERIFY2(opened.elapsed() < 2500, qPrintable(QString::number(opened.elapsed())));
        QCOMPARE(ready.count(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(ready.count() >= 2, 10000);
        QStringList answered;
        for (const QList<QVariant> &signal : ready)
            answered << signal.value(0).toString();
        QCOMPARE(answered, QStringList({ QStringLiteral("playlist/PLsecond"), QStringLiteral("playlists") }));
        QStringList all = asked();
        all.sort();
        QCOMPARE(all, QStringList({ QStringLiteral("https://www.youtube.com/playlist?list=PLbroken"),
                                    QStringLiteral("https://www.youtube.com/playlist?list=PLfirst"),
                                    QStringLiteral("https://www.youtube.com/playlist?list=PLsecond") }));
        QCOMPARE(names(youtube.listing(QStringLiteral("playlist/PLsecond"))),
                 QStringList({ QStringLiteral("First of PLsecond"), QStringLiteral("Second of PLsecond") }));
        QCOMPARE(names(youtube.listing(QStringLiteral("playlist/PLfirst"))),
                 QStringList({ QStringLiteral("First of PLfirst"), QStringLiteral("Second of PLfirst") }));
        QCOMPARE(names(youtube.listing(QStringLiteral("playlist/PLbroken"))), QStringList());
        QCOMPARE(names(youtube.listing(QStringLiteral("playlists"))),
                 QStringList({ QStringLiteral("Title PLfirst"), QStringLiteral("Mine"), QStringLiteral("PLbroken") }));
        // The broken one, alone in failing, said so as it was opened.
        QVERIFY(youtube.problem().startsWith(QStringLiteral("Could not load the playlists")));
        youtube.listing(QStringLiteral("playlist/PLfirst"));
        QCOMPARE(youtube.problem(), QString());
        QTest::qWait(200);
        QCOMPARE(asked().size(), 3);
    }

    // The image's yt-dlp weeks old as YouTube opens (turned on long after the
    // card was written): its update is waited for, the help line saying so,
    // and a search and a playlist asked for meanwhile run with what it brought.
    // Failed, or taking too long, they go on with the old one. Without a
    // network there is nothing to wait for, nor with one updated lately: the
    // update is only started. Against a stand-in for systemctl.
    void outdatedYtDlpIsUpdatedFirst_data() {
        QTest::addColumn<int>("days");
        QTest::addColumn<bool>("network");
        QTest::addColumn<QByteArray>("update");
        QTest::addColumn<int>("waitMs");
        QTest::addColumn<bool>("waits");
        QTest::addColumn<QString>("found");
        const QByteArray replaced = "mv \"$here/new\" \"$here/yt-dlp\"\n";
        QTest::newRow("updated") << 60 << true << replaced << 60000 << true << QStringLiteral("new");
        QTest::newRow("the update fails") << 60 << true << QByteArray("echo 'Job failed.' >&2; exit 1\n") << 60000
                                          << true << QStringLiteral("old");
        QTest::newRow("the update takes too long") << 60 << true << QByteArray("exec sleep 30\n") << 3000 << true
                                                   << QStringLiteral("old");
        QTest::newRow("no network") << 60 << false << QByteArray("exit 0\n") << 60000 << false << QStringLiteral("old");
        QTest::newRow("updated lately") << 5 << true << QByteArray("exit 0\n") << 60000 << false << QStringLiteral("old");
    }
    void outdatedYtDlpIsUpdatedFirst() {
        QFETCH(int, days);
        QFETCH(bool, network);
        QFETCH(QByteArray, update);
        QFETCH(int, waitMs);
        QFETCH(bool, waits);
        QFETCH(QString, found);
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QString bin = data.path() + QStringLiteral("/bin");
        QVERIFY(QDir().mkpath(bin));
        const auto script = [&bin](const QString &name, const QByteArray &text) {
            QFile file(bin + QLatin1Char('/') + name);
            return file.open(QIODevice::WriteOnly | QIODevice::Truncate)
                   && file.write("#!/bin/sh\nhere=$(dirname \"$0\")\n" + text) > 0
                   && file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        };
        for (const char *which : { "old", "new" })
            QVERIFY(script(which == QLatin1String("old") ? QStringLiteral("yt-dlp") : QStringLiteral("new"),
                           QByteArray("echo run >> \"$here/runs\"\nprintf '{\"id\":\"") + which
                               + "\",\"title\":\"A Talk\"}\\n'\n"));
        // The stand-in for systemctl: held until the test lets it go, or
        // ends, its folder removed (one only started isn't the test's child).
        QVERIFY(script(QStringLiteral("systemctl"),
                       "echo \"$*\" > \"$here/asked.tmp\" && mv \"$here/asked.tmp\" \"$here/asked\"\n"
                       "while [ -d \"$here\" ] && [ ! -e \"$here/go\" ]; do sleep 0.05; done\n" + update));
        QFile old(bin + QStringLiteral("/yt-dlp"));
        QVERIFY(old.open(QIODevice::ReadWrite));
        QVERIFY(old.setFileTime(QDateTime::currentDateTime().addDays(-days), QFileDevice::FileModificationTime));
        old.close();
        QFile unit(data.path() + QStringLiteral("/osdos-yt-dlp-update.service"));
        QVERIFY(unit.open(QIODevice::WriteOnly));
        unit.close();
        QFile lists(data.path() + QStringLiteral("/youtube_playlists.txt"));
        QVERIFY(lists.open(QIODevice::WriteOnly));
        lists.write("PLone\n");
        lists.close();
        const auto let = [&bin]() {
            QFile go(bin + QStringLiteral("/go"));
            return go.open(QIODevice::WriteOnly);
        };
        const auto idOf = [](const QVariant &listing) {
            return listing.toList().value(0).toMap().value(QStringLiteral("videoId")).toString();
        };

        YouTubeBackend youtube(data.path(), data.path(), nullptr, nullptr);
        youtube.m_systemctl  = bin + QStringLiteral("/systemctl");
        youtube.m_updateUnit = unit.fileName();
        youtube.m_updateWaitMs = waitMs;
        youtube.m_onNetwork = [network]() { return network; };
        QSignalSpy ready(&youtube, &YouTubeBackend::listingReady);
        QSignalSpy said(&youtube, &YouTubeBackend::problemChanged);
        youtube.opened();
        QCOMPARE(youtube.updating(), waits);
        QCOMPARE(!youtube.problem().isEmpty(), waits);
        if (waits)
            QVERIFY(youtube.problem().startsWith(QStringLiteral("Updating yt-dlp")));
        // The home folder, whose visit clears a problem, doesn't clear that.
        youtube.listing(QStringLiteral("home"));
        QCOMPARE(!youtube.problem().isEmpty(), waits);
        QCOMPARE(said.isEmpty(), !waits);
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(bin + QStringLiteral("/asked")), 5000);
        QFile asked(bin + QStringLiteral("/asked"));
        QVERIFY(asked.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(asked.readAll()).trimmed(),
                 (waits ? QString() : QStringLiteral("--no-block "))
                     + QStringLiteral("--no-ask-password start osdos-yt-dlp-update.service"));

        const QString cats = QStringLiteral("search/cats");
        const QString list = QStringLiteral("playlist/PLone");
        QVERIFY(!youtube.listing(cats).isValid());
        QVERIFY(!youtube.listing(list).isValid());
        if (waits) {
            QTest::qWait(300);
            QVERIFY(!QFile::exists(bin + QStringLiteral("/runs")));
            QCOMPARE(ready.size(), 0);
            QVERIFY(let());
        }
        QTRY_VERIFY_WITH_TIMEOUT(youtube.m_searches.value(cats).requested > 0
                                     && youtube.m_playlists.loadedMs > 0, 10000);
        QVERIFY(!youtube.updating());
        QCOMPARE(youtube.problem(), QString());
        QCOMPARE(idOf(youtube.listing(cats)), found);
        QCOMPARE(idOf(youtube.listing(list)), found);

        // Once an app run.
        youtube.opened();
        QVERIFY(!youtube.updating());
        QVERIFY(let());
    }

    // What yt-dlp said as a search or a list failed, on the help line: its
    // last ERROR line's reason, cut at a word when it is long; the app's own
    // line where yt-dlp says nothing. The same again while the failure is
    // held (the folder asked for within seconds), and gone once one works.
    void failuresSayWhatYtDlpSaid_data() {
        QTest::addColumn<QByteArray>("errors");
        QTest::addColumn<QString>("said");
        QTest::newRow("a bot check")
            << QByteArray("ERROR: [youtube:search] query \"two cats\" page 1: Sign in to confirm you\xE2\x80\x99re not a"
                          " bot. Use --cookies-from-browser or --cookies for the authentication. See  https://github.com"
                          "/yt-dlp/yt-dlp/wiki/FAQ for how to manually pass cookies.\n")
            << QStringLiteral("Sign in to confirm you\u2019re not a bot.");
        QTest::newRow("the last of two")
            << QByteArray("WARNING: [youtube] first\nERROR: [youtube] aBcD3fGh1jK: Video unavailable\n"
                          "ERROR: [youtube:tab] PLx: Unable to download API page: HTTP Error 429: Too Many Requests"
                          " (caused by <HTTPError 429: Too Many Requests>)\n")
            << QStringLiteral("Unable to download API page: HTTP Error 429: Too Many Requests");
        QTest::newRow("a long one")
            << QByteArray("ERROR: " + QByteArray("word ").repeated(60) + "\n")
            << QString(QStringLiteral("word ").repeated(24).trimmed() + QStringLiteral("…"));
        QTest::newRow("nothing said") << QByteArray("Traceback\n") << QString();
    }
    void failuresSayWhatYtDlpSaid() {
        QFETCH(QByteArray, errors);
        QFETCH(QString, said);
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QVERIFY(QDir(data.path()).mkpath(QStringLiteral("bin")));
        const auto write = [&data](const QString &name, const QByteArray &text) {
            QFile file(data.path() + QLatin1Char('/') + name);
            return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(text) == text.size();
        };
        QVERIFY(write(QStringLiteral("bin/errors"), errors));
        QVERIFY(write(QStringLiteral("youtube_playlists.txt"), "PLone\nPLgood\n"));
        QVERIFY(write(QStringLiteral("bin/yt-dlp"),
                      "#!/bin/sh\n"
                      "here=$(dirname \"$0\")\n"
                      "for last; do :; done\n"
                      "case \"$last\" in *PLgood) [ -e \"$here/good\" ] && echo '{\"id\":\"a\",\"title\":\"A\"}' && exit 0 ;; esac\n"
                      "cat \"$here/errors\" >&2\n"
                      "exit 1\n"));
        QVERIFY(QFile::setPermissions(data.path() + QStringLiteral("/bin/yt-dlp"),
                                      QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        const auto line = [&said](const char *what, const char *otherwise) {
            return QLatin1String(what) + (said.isEmpty() ? QString::fromLatin1(otherwise) : said);
        };
        const QString search = line("Could not search YouTube: ",
                                    "check the network, and that yt-dlp is up to date");
        const QString lists = line("Could not load the playlists: ",
                                   "check the network, and that yt-dlp is installed");

        YouTubeBackend youtube(data.path(), data.path(), nullptr, nullptr);
        QSignalSpy ready(&youtube, &YouTubeBackend::listingReady);
        const QString cats = QStringLiteral("search/two cats");
        QVERIFY(!youtube.listing(cats).isValid());
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 5000);
        QCOMPARE(youtube.problem(), search);
        youtube.listing(QStringLiteral("home"));
        QCOMPARE(youtube.problem(), QString());
        QVERIFY(youtube.listing(cats).toList().isEmpty());
        QCOMPARE(youtube.problem(), search);

        // Every playlist failed, then one alone.
        youtube.listing(QStringLiteral("home"));
        QVERIFY(!youtube.listing(QStringLiteral("playlist/PLone")).isValid());
        QTRY_VERIFY_WITH_TIMEOUT(youtube.m_playlists.failedMs > 0, 5000);
        QCOMPARE(youtube.problem(), lists);
        youtube.listing(QStringLiteral("home"));
        QVERIFY(youtube.listing(QStringLiteral("playlist/PLone")).toList().isEmpty());
        QCOMPARE(youtube.problem(), lists);
        QVERIFY(write(QStringLiteral("bin/good"), QByteArray("\n")));
        failedLongAgo(youtube.m_playlists);
        QVERIFY(!youtube.listing(QStringLiteral("playlist/PLgood")).isValid());
        QTRY_VERIFY_WITH_TIMEOUT(youtube.m_playlists.loadedMs > 0, 5000);
        QCOMPARE(youtube.problem(), QString());
        QCOMPARE(youtube.listing(QStringLiteral("playlist/PLgood")).toList().size(), 1);
        QCOMPARE(youtube.problem(), QString());
        QVERIFY(youtube.listing(QStringLiteral("playlist/PLone")).toList().isEmpty());
        QCOMPARE(youtube.problem(), lists);
        QCOMPARE(youtube.listing(QStringLiteral("playlist/PLgood")).toList().size(), 1);
        QCOMPARE(youtube.problem(), QString());
    }

    // A list or a search that comes slowly is read to its end, however long
    // that takes in all, as long as videos keep coming; one that stops coming
    // (the line gone, yt-dlp waiting on it) is given up after the silence, and
    // what came is listed: a playlist says that it is only the first of them
    // and why, a search's MORE goes on from the last match that came. A
    // refresh cut short doesn't take the place of a longer list.
    void listingsGivenUpOnSilenceOnly() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QVERIFY(QDir(data.path()).mkpath(QStringLiteral("bin")));
        const auto write = [&data](const QString &name, const QByteArray &text) {
            QFile file(data.path() + QLatin1Char('/') + name);
            return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(text) == text.size();
        };
        QVERIFY(write(QStringLiteral("youtube_playlists.txt"), "PLslow\nPLcut\nPLfails\n"));
        QVERIFY(write(QStringLiteral("bin/stops"), "3\n"));
        // Prints a video every 0.3 s, of those the -I asks for: the slow list
        // its nine; the others as many as "stops" says, then falls silent, or
        // fails (PLfails).
        QVERIFY(write(QStringLiteral("bin/yt-dlp"),
                      "#!/bin/sh\n"
                      "here=$(dirname \"$0\")\n"
                      "echo \"$*\" >> \"$here/asked\"\n"
                      "while [ \"$1\" != -I ]; do shift; done\n"
                      "first=${2%%:*}\n"
                      "for last; do :; done\n"
                      "stops=9\n"
                      "case \"$last\" in *PLslow) ;; *) stops=$(cat \"$here/stops\") ;; esac\n"
                      "i=0\n"
                      "while [ $i -lt $stops ]; do\n"
                      "  printf '{\"id\":\"v%s\",\"title\":\"V%s\"}\\n' $((first + i)) $((first + i))\n"
                      "  i=$((i + 1))\n"
                      "  sleep 0.3\n"
                      "done\n"
                      "case \"$last\" in\n"
                      "  *PLslow) exit 0 ;;\n"
                      "  *PLfails) echo 'ERROR: [youtube:tab] PLfails: Unable to download API page: timed out' >&2; exit 1 ;;\n"
                      "esac\n"
                      "printf '{\"id\":\"half'\n"
                      "exec sleep 60\n"));
        QVERIFY(QFile::setPermissions(data.path() + QStringLiteral("/bin/yt-dlp"),
                                      QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        const auto ids = [](const QVariant &listing) {
            QStringList out;
            for (const QVariant &entry : listing.toList())
                out << entry.toMap().value(QStringLiteral("videoId")).toString();
            return out.join(QLatin1Char(' '));
        };
        YouTubeBackend youtube(data.path(), data.path(), nullptr, nullptr);
        youtube.m_ytDlpSilenceMs = 2000;
        const QString slow  = QStringLiteral("playlist/PLslow");
        const QString cut   = QStringLiteral("playlist/PLcut");
        const QString fails = QStringLiteral("playlist/PLfails");
        QVERIFY(!youtube.listing(slow).isValid());
        QTRY_VERIFY_WITH_TIMEOUT(youtube.m_playlists.loadedMs > 0, 20000);
        QCOMPARE(ids(youtube.listing(slow)), QStringLiteral("v1 v2 v3 v4 v5 v6 v7 v8 v9"));
        QCOMPARE(youtube.problem(), QString());
        QCOMPARE(ids(youtube.listing(cut)), QStringLiteral("v1 v2 v3"));
        QCOMPARE(youtube.problem(), QStringLiteral("Only the first videos of the playlist came: check the network"));
        QCOMPARE(ids(youtube.listing(fails)), QStringLiteral("v1 v2 v3"));
        QCOMPARE(youtube.problem(),
                 QStringLiteral("Only the first videos of the playlist came: Unable to download API page: timed out"));

        // Fetched again and cut short sooner: the longer list stays.
        QVERIFY(write(QStringLiteral("bin/stops"), "1\n"));
        youtube.ensurePlaylistsFresh(true);
        QTRY_VERIFY_WITH_TIMEOUT(youtube.m_playlists.pending == 0, 20000);
        QCOMPARE(ids(youtube.listing(cut)), QStringLiteral("v1 v2 v3"));

        // A search cut short after three of twenty, and MORE.
        QVERIFY(write(QStringLiteral("bin/stops"), "3\n"));
        const QString cats = QStringLiteral("search/cats");
        QVERIFY(!youtube.listing(cats).isValid());
        QTRY_VERIFY_WITH_TIMEOUT(youtube.m_searches.value(cats).requested > 0, 20000);
        QCOMPARE(ids(youtube.listing(cats)).trimmed(), QStringLiteral("v1 v2 v3"));
        QCOMPARE(youtube.listing(cats).toList().last().toMap().value(QStringLiteral("kind")).toString(),
                 QStringLiteral("more"));
        QCOMPARE(youtube.problem(), QString());
        youtube.loadMore(cats);
        QTRY_VERIFY_WITH_TIMEOUT(!youtube.m_searches.value(cats).loading, 20000);
        QCOMPARE(ids(youtube.listing(cats)).trimmed(), QStringLiteral("v1 v2 v3 v4 v5 v6"));
        QFile asked(data.path() + QStringLiteral("/bin/asked"));
        QVERIFY(asked.open(QIODevice::ReadOnly));
        const QStringList runs = QString::fromUtf8(asked.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &run : runs)
            QVERIFY2(run.contains(QStringLiteral("--lazy-playlist")), qPrintable(run));
        QVERIFY2(runs.last().contains(QStringLiteral("-I 4:23 ")), qPrintable(runs.last()));
    }

    // The format each ADVANCED choice hands yt-dlp, character for character:
    // H.264 ahead of any codec, a dub's language ahead of the codec, and the
    // original track and plain best last.
    void formats() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        QFile config(data.path() + QStringLiteral("/config.json"));
        QVERIFY(config.open(QIODevice::WriteOnly));
        config.write("{}");
        config.close();
        AppCore core(data.path(), data.path());
        YouTubeBackend youtube(data.path(), data.path(), &core, nullptr);
        const QString plain480 = QStringLiteral(
            "bestvideo[height<=?480][vcodec^=avc1]+bestaudio/bestvideo[height<=?480]+bestaudio/"
            "best[height<=?480]/best");
        QCOMPARE(youtube.ytdlFormat(QStringLiteral("480p"), QStringLiteral("H.264"), QStringLiteral("Any"),
                                    QStringLiteral("original")), plain480);
        // A resolution it doesn't know is 480p; "Original" in any case is no language.
        QCOMPARE(youtube.ytdlFormat(QStringLiteral("576i"), QStringLiteral("H.264"), QStringLiteral("Any"),
                                    QStringLiteral("ORIGINAL")), plain480);
        QCOMPARE(youtube.ytdlFormat(QStringLiteral("1080p"), QStringLiteral("Any"), QStringLiteral("30"),
                                    QStringLiteral("pt-BR")),
                 QStringLiteral("bestvideo[height<=?1080][fps<=?30]+bestaudio[language^=pt-br]/"
                                "bestvideo[height<=?1080][fps<=?30]+bestaudio/"
                                "best[height<=?1080][fps<=?30]/best"));
        QCOMPARE(youtube.ytdlFormat(QStringLiteral("2160p"), QStringLiteral("H.264"), QStringLiteral("60"),
                                    QStringLiteral(" ES ")),
                 QStringLiteral("bestvideo[height<=?2160][vcodec^=avc1]+bestaudio[language^=es]/"
                                "bestvideo[height<=?2160]+bestaudio[language^=es]/"
                                "bestvideo[height<=?2160][vcodec^=avc1]+bestaudio/"
                                "bestvideo[height<=?2160]+bestaudio/best[height<=?2160]/best"));
        QCOMPARE(youtube.ytdlFormat(QStringLiteral("240p"), QStringLiteral("H.264"), QStringLiteral("Any"), QString()),
                 QStringLiteral("bestvideo[height<=?240][vcodec^=avc1]+bestaudio/bestvideo[height<=?240]+bestaudio/"
                                "best[height<=?240]/best"));
        // What mpv and a download are given, from the settings' defaults.
        QCOMPARE(youtube.playbackArgs(youtube.playbackSettings()),
                 QStringList({ QStringLiteral("--ytdl=yes"), QStringLiteral("--ytdl-format=") + plain480 }));
        QCOMPARE(youtube.downloadArgs(true),
                 QStringList({ QStringLiteral("-f"), plain480, QStringLiteral("--merge-output-format"),
                               QStringLiteral("mp4") }));
        QCOMPARE(youtube.downloadArgs(false),
                 QStringList({ QStringLiteral("-f"),
                               QStringLiteral("best[height<=?480][vcodec^=avc1]/best[height<=?480]/best") }));
    }
};

QTEST_GUILESS_MAIN(YouTubeTest)
#include "youtube_test.moc"
