#include "modules/web_player/WidevineCdm.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

// Widevine's download for Netflix and Prime Video (WidevineCdm), against a
// stand-in for Google's server and a component of the test's own: unpacked
// once for every profile and named in each as Chromium's own updates name it,
// nothing kept of one that isn't the one published, and given up on.
class WidevineTest : public QObject {
    Q_OBJECT
    QTcpServer m_server;
    QByteArray m_body;
    int        m_status = 200;
    int        m_asked = 0;
    // Answers with half of what it has, and no more.
    bool       m_stalls = false;

    static quint32 crc32(const QByteArray &data) {
        quint32 crc = 0xffffffffu;
        for (const char byte : data) {
            crc ^= quint8(byte);
            for (int bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320u : 0);
        }
        return ~crc;
    }
    // A Chrome component (CRX3): its header, then a zip of files, each stored.
    static QByteArray component(const QList<std::pair<QByteArray, QByteArray>> &files) {
        const auto u16 = [](quint16 v) { v = qToLittleEndian(v); return QByteArray(reinterpret_cast<char *>(&v), 2); };
        const auto u32 = [](quint32 v) { v = qToLittleEndian(v); return QByteArray(reinterpret_cast<char *>(&v), 4); };
        QByteArray zip, table;
        for (const auto &[name, data] : files) {
            const QByteArray fields = u16(20) + u16(0) + u16(0) + u32(0) + u32(crc32(data)) + u32(quint32(data.size()))
                                      + u32(quint32(data.size())) + u16(quint16(name.size())) + u16(0);
            table += "PK\x01\x02" + u16(20) + fields + u16(0) + u16(0) + u16(0) + u32(0) + u32(quint32(zip.size())) + name;
            zip += "PK\x03\x04" + fields + name + data;
        }
        zip += QByteArray("PK\x05\x06") + u32(0) + u16(quint16(files.size())) + u16(quint16(files.size()))
               + u32(quint32(table.size())) + u32(quint32(zip.size() + 0)) + u16(0);
        // The end record after the table.
        const qsizetype end = zip.size() - 22;
        zip.insert(end, table);
        return "Cr24" + u32(3) + u32(8) + QByteArray(8, 'h') + zip;
    }
    static QByteArray widevine() {
        return component({ { "manifest.json", R"({"version": "1.2.3"})" },
                           { "_platform_specific/linux_x64/libwidevinecdm.so", QByteArray(100000, 'w') } });
    }
    WidevineCdm::Source source() const {
        return { QStringLiteral("1.2.3"), { address(QStringLiteral("/widevine.crx3")) },
                 QCryptographicHash::hash(m_body, QCryptographicHash::Sha512).toHex() };
    }
    QUrl address(const QString &path) const {
        return QUrl(QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort()) + path);
    }
    static QString hinted(const QString &profile) {
        QFile hint(profile + QStringLiteral("/WidevineCdm/latest-component-updated-widevine-cdm"));
        return hint.open(QIODevice::ReadOnly)
                   ? QJsonDocument::fromJson(hint.readAll()).object().value(QStringLiteral("Path")).toString()
                   : QString();
    }
    static QStringList left(const QTemporaryDir &data) {
        return QDir(data.filePath(QStringLiteral("widevine"))).entryList(QDir::AllEntries | QDir::NoDotAndDotDot);
    }

private slots:
    void initTestCase() {
#ifndef OSDOS_MINIZIP
        QSKIP("built without minizip");
#endif
        QVERIFY(m_server.listen(QHostAddress::LocalHost));
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *socket = m_server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                if (!socket->peek(8192).contains("\r\n\r\n"))
                    return;
                const QByteArray path = socket->readAll().split(' ').value(1);
                ++m_asked;
                // An address without the file, and one a network answers
                // with a page of its own.
                const QByteArray body = path == "/page" ? QByteArray("<html>Sign in</html>") : m_body;
                socket->write("HTTP/1.1 " + QByteArray::number(path == "/none" ? 404 : m_status) + " X\r\nContent-Length: "
                              + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n"
                              + (m_stalls ? body.left(body.size() / 2) : body));
                if (!m_stalls)
                    socket->disconnectFromHost();
            });
        });
    }
    void init() {
        m_body = widevine();
        m_status = 200;
        m_asked = 0;
        m_stalls = false;
    }

    // Downloaded once, for both services' profiles.
    void downloadedOnce() {
        QTemporaryDir data;
        WidevineCdm cdm(data.path(), source());
        for (const QString &service : { QStringLiteral("netflix"), QStringLiteral("prime_video") }) {
            const QString profile = data.filePath(service + QStringLiteral("/browser"));
            QVERIFY(!WidevineCdm::isIn(profile));
            QSignalSpy finished(&cdm, &WidevineCdm::finished);
            cdm.install(profile);
            QVERIFY(cdm.running());
            QVERIFY(finished.isEmpty());
            QTRY_COMPARE(finished.count(), 1);
            QCOMPARE(finished.first().first().toString(), QString());
            QVERIFY(!cdm.running());
            QVERIFY(WidevineCdm::isIn(profile));
            QCOMPARE(hinted(profile), data.filePath(QStringLiteral("widevine/1.2.3")));
        }
        QCOMPARE(m_asked, 1);
        QCOMPARE(left(data), QStringList{ QStringLiteral("1.2.3") });
        QCOMPARE(QFileInfo(data.filePath(QStringLiteral("widevine/1.2.3/_platform_specific/linux_x64/libwidevinecdm.so"))).size(),
                 100000);
        // Taken away: the profile's word for it isn't enough.
        QVERIFY(QDir(data.filePath(QStringLiteral("widevine"))).removeRecursively());
        QVERIFY(!WidevineCdm::isIn(data.filePath(QStringLiteral("netflix/browser"))));
    }

    // A newer version than the one a profile has: put in its place as its
    // service opens, the older one gone once no service names it. One that
    // can't be had leaves the older one to play with, and isn't asked for
    // again this run; one Chromium has fetched itself, newer, is left alone.
    void newerOneReplacesIt() {
        QTemporaryDir data;
        const QString netflix = data.filePath(QStringLiteral("netflix/browser"));
        const QString prime = data.filePath(QStringLiteral("prime_video/browser"));
        const auto install = [](WidevineCdm &cdm, const QString &profile) {
            QSignalSpy finished(&cdm, &WidevineCdm::finished);
            cdm.install(profile);
            return finished.wait(5000) ? finished.first().first().toString() : QStringLiteral("not finished");
        };
        {
            WidevineCdm cdm(data.path(), source());
            QCOMPARE(install(cdm, netflix), QString());
            QCOMPARE(install(cdm, prime), QString());
            QVERIFY(cdm.isCurrentIn(netflix) && cdm.isCurrentIn(prime));
        }
        WidevineCdm::Source newer = source();
        newer.version = QStringLiteral("1.10.0");
        {
            WidevineCdm cdm(data.path(), newer);
            QVERIFY(WidevineCdm::isIn(netflix) && !cdm.isCurrentIn(netflix));
            m_status = 503;
            QCOMPARE(install(cdm, netflix), QString());
            QCOMPARE(hinted(netflix), data.filePath(QStringLiteral("widevine/1.2.3")));
            QVERIFY(cdm.isCurrentIn(netflix));
            QCOMPARE(left(data), QStringList{ QStringLiteral("1.2.3") });
        }
        m_status = 200;
        WidevineCdm cdm(data.path(), newer);
        QVERIFY(!cdm.isCurrentIn(netflix));
        QCOMPARE(install(cdm, netflix), QString());
        QCOMPARE(hinted(netflix), data.filePath(QStringLiteral("widevine/1.10.0")));
        QVERIFY(cdm.isCurrentIn(netflix) && !cdm.isCurrentIn(prime));
        QCOMPARE(left(data), QStringList({ QStringLiteral("1.10.0"), QStringLiteral("1.2.3") }));
        const int asked = m_asked;
        QCOMPARE(install(cdm, prime), QString());
        QCOMPARE(m_asked, asked);
        QCOMPARE(left(data), QStringList{ QStringLiteral("1.10.0") });
        // Chromium's own, in the profile.
        const QString own = netflix + QStringLiteral("/WidevineCdm/2.0.0");
        QVERIFY(QDir().rename(data.filePath(QStringLiteral("widevine/1.10.0")), own));
        QFile hint(netflix + QStringLiteral("/WidevineCdm/latest-component-updated-widevine-cdm"));
        QVERIFY(hint.open(QIODevice::WriteOnly | QIODevice::Truncate));
        hint.write(QJsonDocument(QJsonObject{ { QStringLiteral("Path"), own } }).toJson());
        hint.close();
        QVERIFY(cdm.isCurrentIn(netflix) && !cdm.isCurrentIn(prime));
    }

    void refused_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<int>("status");
        QTest::addColumn<bool>("asPublished");
        QTest::addColumn<QString>("why");
        QTest::newRow("another file") << component({ { "manifest.json", "{}" } }) << 200 << false
                                      << QStringLiteral("The download isn't the one Google published");
        QTest::newRow("no library") << component({ { "manifest.json", "{}" } }) << 200 << true
                                    << QStringLiteral("The download has no Widevine in it");
        QTest::newRow("gone") << QByteArray("no") << 404 << true << QStringLiteral("127.0.0.1 answered 404");
    }
    void refused() {
        QFETCH(QByteArray, body);
        QFETCH(int, status);
        QFETCH(bool, asPublished);
        QFETCH(QString, why);
        WidevineCdm::Source from = source();
        m_body = body;
        m_status = status;
        if (asPublished)
            from = source();
        QTemporaryDir data;
        WidevineCdm cdm(data.path(), from);
        QSignalSpy finished(&cdm, &WidevineCdm::finished);
        cdm.install(data.filePath(QStringLiteral("browser")));
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(finished.first().first().toString(), why);
        QVERIFY(!WidevineCdm::isIn(data.filePath(QStringLiteral("browser"))));
        QCOMPARE(left(data), QStringList());
        // And asked again, taken.
        m_body = widevine();
        m_status = 200;
        WidevineCdm again(data.path(), source());
        QSignalSpy done(&again, &WidevineCdm::finished);
        again.install(data.filePath(QStringLiteral("browser")));
        QTRY_COMPARE(done.count(), 1);
        QVERIFY(WidevineCdm::isIn(data.filePath(QStringLiteral("browser"))));
    }

    // The second address where the first hasn't the file, or has another in
    // its place; with neither, why the first hadn't it.
    void secondAddress() {
        WidevineCdm::Source from = source();
        const QUrl whole = from.urls.first();
        const auto install = [&from](const QList<QUrl> &urls, QString *why) {
            from.urls = urls;
            QTemporaryDir data;
            WidevineCdm cdm(data.path(), from);
            QSignalSpy finished(&cdm, &WidevineCdm::finished);
            cdm.install(data.filePath(QStringLiteral("browser")));
            *why = finished.wait(5000) ? finished.first().first().toString() : QStringLiteral("not finished");
            return WidevineCdm::isIn(data.filePath(QStringLiteral("browser")))
                   && left(data) == QStringList{ QStringLiteral("1.2.3") };
        };
        QString why;
        for (const char *first : { "/none", "/page" }) {
            m_asked = 0;
            QVERIFY2(install({ address(QLatin1String(first)), whole }, &why), qPrintable(why));
            QCOMPARE(why, QString());
            QCOMPARE(m_asked, 2);
        }
        QVERIFY(!install({ address(QStringLiteral("/none")), address(QStringLiteral("/page")) }, &why));
        QCOMPARE(why, QStringLiteral("127.0.0.1 answered 404"));
    }

    void givenUpOn() {
        QTemporaryDir data;
        WidevineCdm cdm(data.path(), source());
        QSignalSpy finished(&cdm, &WidevineCdm::finished);
        const QString profile = data.filePath(QStringLiteral("browser"));
        m_stalls = true;
        cdm.install(profile);
        QTRY_VERIFY(QFileInfo(data.filePath(QStringLiteral("widevine/1.2.3.part"))).size() > 0);
        cdm.cancel();
        QVERIFY(!cdm.running());
        QCOMPARE(left(data), QStringList());
        m_stalls = false;
        cdm.install(profile);
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(finished.first().first().toString(), QString());
        QVERIFY(WidevineCdm::isIn(profile));
    }

    // Google Chrome has its own, and Flathub's and snaps see no folder of ours.
    void whoseBrowser() {
        for (const char *browser : { "/usr/bin/google-chrome-stable", "/usr/bin/chrome", "/snap/bin/chromium",
                                     "/var/lib/flatpak/exports/bin/org.chromium.Chromium", "" })
            QVERIFY2(!WidevineCdm::wantedBy(QLatin1String(browser)), browser);
        const bool beside = QFileInfo::exists(QStringLiteral("/usr/lib/chromium/WidevineCdm"))
                            || QFileInfo::exists(QStringLiteral("/usr/lib/chromium-browser/WidevineCdm"))
                            || QFileInfo::exists(QStringLiteral("/opt/WidevineCdm"));
        QCOMPARE(WidevineCdm::wantedBy(QStringLiteral("/usr/bin/chromium")),
                 QSysInfo::currentCpuArchitecture() == QLatin1String("x86_64") && !beside);
        // What it downloads, as Google serves it: over HTTPS, checked.
        const WidevineCdm::Source google = WidevineCdm::source();
        QCOMPARE(google.urls.size(), 2);
        for (const QUrl &url : google.urls) {
            QCOMPARE(url.scheme(), QStringLiteral("https"));
            QVERIFY(url.host() == QLatin1String("www.google.com") || url.host() == QLatin1String("edgedl.me.gvt1.com"));
            QVERIFY(url.path().contains(google.version));
        }
        QCOMPARE(google.sha512.size(), 128);
    }
};

QTEST_GUILESS_MAIN(WidevineTest)
#include "widevine_test.moc"
