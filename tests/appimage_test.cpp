// The AppImage, mounted at a new path each run (util/AppImage.h): a file in
// the mount named the same from one run to the next, what earlier runs left
// in the cache folders removed once, and fontconfig's cache of the app's
// fonts kept per run (util/FontconfigOverride).
#include "util/AppImage.h"
#include "util/FontconfigOverride.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QHash>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <utility>

class AppImageTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    QString m_image;   // the AppImage's own file

    // Each variable as the test found it, put back after each test.
    QHash<QByteArray, QByteArray> m_saved;
    QSet<QByteArray> m_unset;

    void setEnv(const char *name, const QString &value) {
        if (!m_saved.contains(name) && !m_unset.contains(name)) {
            if (qEnvironmentVariableIsSet(name))
                m_saved.insert(name, qgetenv(name));
            else
                m_unset.insert(name);
        }
        if (value.isNull())
            qunsetenv(name);
        else
            qputenv(name, value.toUtf8());
    }

    // Started from the image, mounted at `mount`.
    void runFrom(const QString &mount) {
        setEnv("APPIMAGE", m_image);
        setEnv("APPDIR", mount);
    }

    static bool write(const QString &path, const QByteArray &bytes) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    }

    // A fontconfig cache as fontconfig writes one: a header, then the
    // folder it is of, ended by a nul.
    static QByteArray fontconfigCache(const QByteArray &folder) {
        return QByteArray(131, '\x04') + folder + QByteArray(1, '\0') + QByteArray(2000, '\x01');
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        m_image = m_dir.filePath(QStringLiteral("Applications/OSD-OS-linux-x86_64.AppImage"));
        QVERIFY(write(m_image, QByteArray(4096, 'A')));
    }

    void cleanup() {
        for (auto it = m_saved.cbegin(); it != m_saved.cend(); ++it)
            qputenv(it.key().constData(), it.value());
        for (const QByteArray &name : std::as_const(m_unset))
            qunsetenv(name.constData());
        m_saved.clear();
        m_unset.clear();
    }

    // A file in the mount by its place in the image and the image's own file,
    // the same at another mount; a file outside it, and any file outside an
    // AppImage, as it is.
    void aFileInTheMountIsNamedTheSameEachRun() {
        setEnv("APPIMAGE", QString());
        setEnv("APPDIR", QString());
        QVERIFY(!appimage::running());
        QCOMPARE(appimage::mountPoint(), QString());
        QCOMPARE(appimage::stablePath(QStringLiteral("/tmp/.mount_OSD-OSa1b2c3/usr/bin/mpv")),
                 QStringLiteral("/tmp/.mount_OSD-OSa1b2c3/usr/bin/mpv"));

        runFrom(QStringLiteral("/tmp/.mount_OSD-OSa1b2c3/"));
        QVERIFY(appimage::running());
        QCOMPARE(appimage::mountPoint(), QStringLiteral("/tmp/.mount_OSD-OSa1b2c3"));
        QVERIFY(appimage::holds(QStringLiteral("/tmp/.mount_OSD-OSa1b2c3/usr/bin/mpv")));
        QVERIFY(!appimage::holds(QStringLiteral("/tmp/.mount_OSD-OSa1b2c3-other/usr/bin/mpv")));
        QVERIFY(!appimage::holds(QStringLiteral("usr/bin/mpv")));
        QCOMPARE(appimage::inside(QStringLiteral("/tmp/.mount_OSD-OSa1b2c3")), QStringLiteral(""));
        QVERIFY(!appimage::inside(QStringLiteral("/tmp/.mount_OSD-OSa1b2c3")).isNull());
        QVERIFY(appimage::inside(QStringLiteral("/usr/bin/mpv")).isNull());

        const QFileInfo image(m_image);
        const QString expected = image.absoluteFilePath() + QStringLiteral("@4096:")
                                 + QString::number(image.lastModified().toMSecsSinceEpoch())
                                 + QStringLiteral("/usr/lib/osdos/fbneo_libretro.so");
        const QString first = appimage::stablePath(QStringLiteral("/tmp/.mount_OSD-OSa1b2c3/usr/lib/osdos/fbneo_libretro.so"));
        QCOMPARE(first, expected);
        runFrom(QStringLiteral("/tmp/.mount_OSD-OSz9y8x7"));
        QCOMPARE(appimage::stablePath(QStringLiteral("/tmp/.mount_OSD-OSz9y8x7/usr/lib/osdos/fbneo_libretro.so")), first);
        QCOMPARE(appimage::stablePath(QStringLiteral("/usr/games/mame")), QStringLiteral("/usr/games/mame"));

        // By the name its links lead to as well (the path /proc/self/exe gives).
        const QString mount = m_dir.filePath(QStringLiteral("mount"));
        QVERIFY(QDir().mkpath(mount + QStringLiteral("/usr/bin")));
        const QString link = m_dir.filePath(QStringLiteral("mount-link"));
        QVERIFY(QFile::link(mount, link));
        QVERIFY(write(mount + QStringLiteral("/usr/bin/mpv"), "mpv"));
        runFrom(link);
        QCOMPARE(appimage::inside(mount + QStringLiteral("/usr/bin/mpv")), QStringLiteral("/usr/bin/mpv"));

        // An update replaces the image: its files are other files.
        QVERIFY(write(m_image, QByteArray(8192, 'B')));
        runFrom(QStringLiteral("/tmp/.mount_OSD-OSz9y8x7"));
        QVERIFY(appimage::stablePath(QStringLiteral("/tmp/.mount_OSD-OSz9y8x7/usr/lib/osdos/fbneo_libretro.so")) != first);
    }

    // The QML cache goes whole; of fontconfig's caches, those of the app's
    // fonts in a mount alone.
    void whatEarlierRunsLeftIsRemoved() {
        const QString root = m_dir.filePath(QStringLiteral("sweep"));
        const QString qml = root + QStringLiteral("/OSD-OS/qmlcache");
        QVERIFY(write(qml + QStringLiteral("/0a1b2c.qmlc"), "qmlc"));
        QVERIFY(write(qml + QStringLiteral("/3d4e5f.qmlc"), "qmlc"));
        QVERIFY(write(qml + QStringLiteral("/3d4e5f.jsc"), "jsc"));
        const QString fc = root + QStringLiteral("/fontconfig");
        QVERIFY(write(fc + QStringLiteral("/aa-le64.cache-9"),
                      fontconfigCache("/tmp/.mount_OSD-OSa1b2c3/usr/share/osdos/assets/fonts")));
        QVERIFY(write(fc + QStringLiteral("/bb-le64.cache-9"),
                      fontconfigCache("/run/user/1000/.mount_OSD-OS q.1/usr/share/osdos/assets/fonts")));
        QVERIFY(write(fc + QStringLiteral("/cc-le64.cache-9"), fontconfigCache("/usr/share/fonts/truetype/dejavu")));
        QVERIFY(write(fc + QStringLiteral("/dd-le64.cache-9"),
                      fontconfigCache("/tmp/.mount_OSD-OSa1b2c3/usr/share/osdos/assets/fonts-other")));
        QVERIFY(write(fc + QStringLiteral("/ee-le64.cache-9"), fontconfigCache("/opt/osdos/usr/share/osdos/assets/fonts")));
        QVERIFY(write(fc + QStringLiteral("/CACHEDIR.TAG"), "Signature: 8a477f597d28d172789f06886806bc55\n"));

        QCOMPARE(appimage::sweepOldCaches(qml, fc), 5);
        QVERIFY(!QFileInfo::exists(qml));
        QCOMPARE(QDir(fc).entryList(QDir::Files, QDir::Name),
                 QStringList({ QStringLiteral("CACHEDIR.TAG"), QStringLiteral("cc-le64.cache-9"),
                               QStringLiteral("dd-le64.cache-9"), QStringLiteral("ee-le64.cache-9") }));
        // Nothing there: nothing to do.
        QCOMPARE(appimage::sweepOldCaches(qml, root + QStringLiteral("/none")), 0);
    }

    // In the user's own folders, once: what comes after is left.
    void theSweepIsDoneOnce() {
        const QString cache = m_dir.filePath(QStringLiteral("xdg-cache"));
        setEnv("XDG_CACHE_HOME", cache);
        const QString appCache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        QVERIFY(appCache.startsWith(cache + QLatin1Char('/')));
        QVERIFY(write(appCache + QStringLiteral("/qmlcache/0a1b2c.qmlc"), "qmlc"));
        QVERIFY(write(cache + QStringLiteral("/fontconfig/aa-le64.cache-9"),
                      fontconfigCache("/tmp/.mount_OSD-OSa1b2c3/usr/share/osdos/assets/fonts")));
        appimage::sweepOldCachesOnce();
        QVERIFY(!QFileInfo::exists(appCache + QStringLiteral("/qmlcache")));
        QVERIFY(!QFileInfo::exists(cache + QStringLiteral("/fontconfig/aa-le64.cache-9")));
        QVERIFY(QFileInfo::exists(appCache + QStringLiteral("/appimage-caches-swept")));

        QVERIFY(write(appCache + QStringLiteral("/qmlcache/0a1b2c.qmlc"), "qmlc"));
        appimage::sweepOldCachesOnce();
        QVERIFY(QFileInfo::exists(appCache + QStringLiteral("/qmlcache/0a1b2c.qmlc")));
    }

    // The app's fonts in the mount: fontconfig's cache of them in a folder
    // of the run's own, named first, emptied as the run first writes the
    // file; fonts anywhere else, none named. Where fontconfig is installed,
    // its cache of them is there and in none of the user's cache folders.
    void theFontsCacheIsKeptPerRun() {
#if defined(Q_OS_UNIX) && !defined(Q_OS_DARWIN)
        const QString run = m_dir.filePath(QStringLiteral("run"));
        QVERIFY(QDir().mkpath(run));
        QVERIFY(QFile::setPermissions(run, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        setEnv("XDG_RUNTIME_DIR", run);
        const QString cache = m_dir.filePath(QStringLiteral("fc-xdg-cache"));
        setEnv("XDG_CACHE_HOME", cache);

        const QString plain = fcoverride::write(QStringLiteral("/usr/share/osdos/assets/fonts"));
        QCOMPARE(plain, run + QStringLiteral("/osdos-fonts.conf"));
        QFile file(plain);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("<cachedir>"));
        file.close();

        const QString mount = m_dir.filePath(QStringLiteral(".mount_OSD-OSa1b2c3"));
        const QString fonts = mount + QStringLiteral("/usr/share/osdos/assets/fonts");
        QVERIFY(QDir().mkpath(fonts));
        QVERIFY(QFile::copy(QStringLiteral(OSDOS_SOURCE_DIR "/assets/fonts/VCR_OSD_MONO_1.001.ttf"),
                            fonts + QStringLiteral("/VCR_OSD_MONO_1.001.ttf")));
        runFrom(mount);
        const QString perRun = run + QStringLiteral("/osdos-fontconfig");
        QVERIFY(write(perRun + QStringLiteral("/left-from-before-le64.cache-9"), "old"));
        const QString conf = fcoverride::write(fonts);
        QCOMPARE(conf, plain);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray text = file.readAll();
        file.close();
        const QByteArray cachedir = "<cachedir>" + perRun.toUtf8() + "</cachedir>";
        QVERIFY2(text.contains(cachedir), text.constData());
        QVERIFY(text.indexOf(cachedir) < text.indexOf("<dir>"));
        QVERIFY(text.indexOf(cachedir) < text.indexOf("<include"));
        QVERIFY(QFileInfo(perRun).isDir());
        QVERIFY(!QFileInfo::exists(perRun + QStringLiteral("/left-from-before-le64.cache-9")));
        // Written again in the same run: what is there stays.
        QVERIFY(write(perRun + QStringLiteral("/this-run-le64.cache-9"), "now"));
        QCOMPARE(fcoverride::write(fonts), plain);
        QVERIFY(QFileInfo::exists(perRun + QStringLiteral("/this-run-le64.cache-9")));
        QFile::remove(perRun + QStringLiteral("/this-run-le64.cache-9"));

        const QString fcList = QStandardPaths::findExecutable(QStringLiteral("fc-list"));
        if (fcList.isEmpty())
            QSKIP("fontconfig's fc-list isn't installed");
        QProcess list;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("FONTCONFIG_FILE"), conf);
        list.setProcessEnvironment(env);
        list.start(fcList, { QStringLiteral(":"), QStringLiteral("family") });
        QVERIFY(list.waitForFinished(60000));
        QVERIFY(list.readAllStandardOutput().contains("VCR OSD Mono"));
        bool kept = false;
        for (const QString &name : QDir(perRun).entryList({ QStringLiteral("*.cache-*") }, QDir::Files)) {
            QFile one(perRun + QLatin1Char('/') + name);
            kept = kept || (one.open(QIODevice::ReadOnly) && one.read(4096).contains(fonts.toUtf8()));
        }
        QVERIFY(kept);
        QDirIterator elsewhere(cache, QDir::Files, QDirIterator::Subdirectories);
        while (elsewhere.hasNext()) {
            QFile one(elsewhere.next());
            QVERIFY2(!(one.open(QIODevice::ReadOnly) && one.read(4096).contains(fonts.toUtf8())),
                     qPrintable(one.fileName()));
        }
#else
        QSKIP("fontconfig is Linux's and the BSDs'");
#endif
    }
};

QTEST_GUILESS_MAIN(AppImageTest)
#include "appimage_test.moc"
