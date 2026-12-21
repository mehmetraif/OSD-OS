// What a CPS-2 Recomp game is started with to draw through OSD/OS's own SDL 3
// on a console (util/RecompSdl.h), against library folders made here: on a
// console with the library, SDL3_DYNAMIC_API by its canonical path and
// SDL_VIDEO_DRIVER=kmsdrm; nothing on a desktop (Wayland or X11), without the
// library, with a folder in its place or a comma in its path; a user's own
// variable left out; the app's own environment by default. Off Linux, nothing.
// And on a Pi, Vulkan's loader limited to the board's own driver. On every
// system, SDL 3's HIDAPI drivers that SDL 2 lacks turned off.
#include "util/RecompSdl.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

using Entries = QList<QPair<QString, QString>>;

class RecompSdlTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    // A library folder with a libSDL3.so.0 in it (a stand-in: never loaded).
    QString folderWithLibrary(const QString &name) {
        const QString folder = m_dir.filePath(name);
        if (!QDir().mkpath(folder))
            return QString();
        QFile library(folder + QStringLiteral("/libSDL3.so.0"));
        if (!library.open(QIODevice::WriteOnly) || library.write("\x7f" "ELF") != 4)
            return QString();
        return folder;
    }

    static QProcessEnvironment console() {
        QProcessEnvironment environment;
        environment.insert(QStringLiteral("HOME"), QStringLiteral("/home/pi"));
        environment.insert(QStringLiteral("XDG_RUNTIME_DIR"), QStringLiteral("/run/user/1000"));
        return environment;
    }

private slots:
    void initTestCase() { QVERIFY(m_dir.isValid()); }

    // On every system: SDL 3's HIDAPI drivers that OSD/OS's SDL 2 lacks or
    // keeps off, turned off for the game's SDL, so that it finds a pad by
    // the GUID OSD/OS writes for its player; a user's own hint left out.
    void padDrivers_off() {
        const Entries entries = recompsdl::padDriverEnvironment(console());
        QCOMPARE(entries.size(), recompsdl::padDriverHints().size());
        for (const auto &entry : entries) {
            QVERIFY2(entry.first.startsWith(QLatin1String("SDL_JOYSTICK_HIDAPI_")), qPrintable(entry.first));
            QCOMPARE(entry.second, QStringLiteral("0"));
        }
        const QStringList hints = recompsdl::padDriverHints();
        for (const char *hint : { "SDL_JOYSTICK_HIDAPI_8BITDO", "SDL_JOYSTICK_HIDAPI_FLYDIGI", "SDL_JOYSTICK_HIDAPI_GIP",
                                  "SDL_JOYSTICK_HIDAPI_SINPUT", "SDL_JOYSTICK_HIDAPI_ZUIKI", "SDL_JOYSTICK_HIDAPI_STEAM",
                                  "SDL_JOYSTICK_HIDAPI_SWITCH2" })
            QVERIFY2(hints.contains(QLatin1String(hint)), hint);
        // Drivers SDL 2 has on by default stay as they are.
        QVERIFY(!hints.contains(QStringLiteral("SDL_JOYSTICK_HIDAPI_PS5")));
        QVERIFY(!hints.contains(QStringLiteral("SDL_JOYSTICK_HIDAPI_SWITCH")));
        QVERIFY(!hints.contains(QStringLiteral("SDL_JOYSTICK_HIDAPI_PS4")));
        // The user's own, either way.
        QProcessEnvironment own = console();
        own.insert(QStringLiteral("SDL_JOYSTICK_HIDAPI_8BITDO"), QStringLiteral("1"));
        const Entries left = recompsdl::padDriverEnvironment(own);
        QCOMPARE(left.size(), entries.size() - 1);
        for (const auto &entry : left)
            QVERIFY(entry.first != QLatin1String("SDL_JOYSTICK_HIDAPI_8BITDO"));
    }

#ifdef Q_OS_LINUX
    // On a console with the library: both, the library by its canonical
    // path, whichever way the folder is named: as the app's bin/../lib/osdos,
    // through a link, or relative to the working folder.
    void console_withLibrary() {
        const QString folder = folderWithLibrary(QStringLiteral("lib/osdos"));
        QVERIFY(!folder.isEmpty());
        const QString path = QFileInfo(folder + QStringLiteral("/libSDL3.so.0")).canonicalFilePath();
        QVERIFY(path.startsWith(QLatin1Char('/')));
        const Entries expected { { QStringLiteral("SDL3_DYNAMIC_API"), path },
                                 { QStringLiteral("SDL_VIDEO_DRIVER"), QStringLiteral("kmsdrm") } };
        QCOMPARE(recompsdl::consoleEnvironment(folder, console()), expected);
        QCOMPARE(recompsdl::consoleEnvironment(folder + QStringLiteral("/"), console()), expected);
        QVERIFY(QDir().mkpath(m_dir.filePath(QStringLiteral("bin"))));
        QCOMPARE(recompsdl::consoleEnvironment(m_dir.filePath(QStringLiteral("bin/../lib/osdos")), console()), expected);
        QVERIFY(QFile::link(folder, m_dir.filePath(QStringLiteral("linked"))));
        QCOMPARE(recompsdl::consoleEnvironment(m_dir.filePath(QStringLiteral("linked")), console()), expected);
        // An empty display variable is none (as ArcadeBackend::onConsole() reads it).
        QProcessEnvironment empty = console();
        empty.insert(QStringLiteral("WAYLAND_DISPLAY"), QString());
        empty.insert(QStringLiteral("DISPLAY"), QString());
        QCOMPARE(recompsdl::consoleEnvironment(folder, empty), expected);
        // A folder named relative to the working folder: absolute all the same.
        const QString before = QDir::currentPath();
        QVERIFY(QDir::setCurrent(m_dir.path()));
        const Entries relative = recompsdl::consoleEnvironment(QStringLiteral("lib/osdos"), console());
        QVERIFY(QDir::setCurrent(before));
        QCOMPARE(relative, expected);
    }

    // On a desktop the game's own SDL draws in its window: nothing.
    void desktop_nothing() {
        const QString folder = folderWithLibrary(QStringLiteral("desktop"));
        QVERIFY(!folder.isEmpty());
        QProcessEnvironment wayland = console();
        wayland.insert(QStringLiteral("WAYLAND_DISPLAY"), QStringLiteral("wayland-0"));
        QCOMPARE(recompsdl::consoleEnvironment(folder, wayland), Entries());
        QProcessEnvironment x11 = console();
        x11.insert(QStringLiteral("DISPLAY"), QStringLiteral(":0"));
        QCOMPARE(recompsdl::consoleEnvironment(folder, x11), Entries());
    }

    // Without the library, the game's own SDL is all there is: nothing, not
    // even the driver, which its SDL doesn't have.
    void noLibrary_nothing() {
        const QString empty = m_dir.filePath(QStringLiteral("empty"));
        QVERIFY(QDir().mkpath(empty));
        QCOMPARE(recompsdl::consoleEnvironment(empty, console()), Entries());
        QCOMPARE(recompsdl::consoleEnvironment(m_dir.filePath(QStringLiteral("none")), console()), Entries());
        QCOMPARE(recompsdl::consoleEnvironment(QString(), console()), Entries());
        // A folder by the library's name is not the library.
        const QString folder = m_dir.filePath(QStringLiteral("folder"));
        QVERIFY(QDir().mkpath(folder + QStringLiteral("/libSDL3.so.0")));
        QCOMPARE(recompsdl::consoleEnvironment(folder, console()), Entries());
    }

    // SDL reads SDL3_DYNAMIC_API as a list by commas: a path with one in it
    // can't be named there.
    void commaInPath_nothing() {
        const QString folder = folderWithLibrary(QStringLiteral("a,b"));
        QVERIFY(!folder.isEmpty());
        QCOMPARE(recompsdl::consoleEnvironment(folder, console()), Entries());
    }

    // A user's own SDL or driver in the app's environment, which the game
    // has from there: that one left out.
    void usersOwn_leftOut() {
        const QString folder = folderWithLibrary(QStringLiteral("own"));
        QVERIFY(!folder.isEmpty());
        QProcessEnvironment ownSdl = console();
        ownSdl.insert(QStringLiteral("SDL3_DYNAMIC_API"), QStringLiteral("/home/pi/libSDL3.so.0"));
        QCOMPARE(recompsdl::consoleEnvironment(folder, ownSdl),
                 Entries({ { QStringLiteral("SDL_VIDEO_DRIVER"), QStringLiteral("kmsdrm") } }));
        QProcessEnvironment ownDriver = console();
        ownDriver.insert(QStringLiteral("SDL_VIDEO_DRIVER"), QStringLiteral("offscreen"));
        QCOMPARE(recompsdl::consoleEnvironment(folder, ownDriver),
                 Entries({ { QStringLiteral("SDL3_DYNAMIC_API"),
                             QFileInfo(folder + QStringLiteral("/libSDL3.so.0")).canonicalFilePath() } }));
    }

    // Without an environment given, the app's own.
    void appsOwnEnvironment() {
        const QString folder = folderWithLibrary(QStringLiteral("app"));
        QVERIFY(!folder.isEmpty());
        qunsetenv("SDL3_DYNAMIC_API");
        qunsetenv("SDL_VIDEO_DRIVER");
        qunsetenv("DISPLAY");
        qputenv("WAYLAND_DISPLAY", "wayland-1");
        QCOMPARE(recompsdl::consoleEnvironment(folder), Entries());
        qunsetenv("WAYLAND_DISPLAY");
        QCOMPARE(recompsdl::consoleEnvironment(folder).size(), 2);
    }

    // A Pi's Vulkan loader limited to its own driver: every manifest of it
    // by its path, a name an earlier folder has only from there, joined by
    // ':' under both of the loader's names; other drivers' left out.
    // Nothing without one, or with a user's own list of drivers.
    void vulkanDriver_only() {
        const QString first = m_dir.filePath(QStringLiteral("etc/vulkan/icd.d"));
        const QString second = m_dir.filePath(QStringLiteral("share/vulkan/icd.d"));
        QVERIFY(QDir().mkpath(first) && QDir().mkpath(second));
        const auto manifest = [](const QString &path) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write("{}") == 2;
        };
        QVERIFY(manifest(second + QStringLiteral("/broadcom_icd.aarch64.json")));
        QVERIFY(manifest(second + QStringLiteral("/broadcom_icd.armv7l.json")));
        QVERIFY(manifest(second + QStringLiteral("/lvp_icd.aarch64.json")));
        QVERIFY(manifest(second + QStringLiteral("/radeon_icd.aarch64.json")));
        QVERIFY(manifest(first + QStringLiteral("/broadcom_icd.aarch64.json")));
        const QString list = first + QStringLiteral("/broadcom_icd.aarch64.json:")
                             + second + QStringLiteral("/broadcom_icd.armv7l.json");
        const Entries expected { { QStringLiteral("VK_DRIVER_FILES"), list },
                                 { QStringLiteral("VK_ICD_FILENAMES"), list } };
        const QStringList folders { first, m_dir.filePath(QStringLiteral("none")), second };
        QCOMPARE(recompsdl::vulkanDriverEnvironment(QStringLiteral("broadcom"), folders, console()), expected);
        // None of it there, or none asked for: nothing.
        QCOMPARE(recompsdl::vulkanDriverEnvironment(QStringLiteral("panfrost"), folders, console()), Entries());
        QCOMPARE(recompsdl::vulkanDriverEnvironment(QString(), folders, console()), Entries());
        QCOMPARE(recompsdl::vulkanDriverEnvironment(QStringLiteral("broadcom"), {}, console()), Entries());
        // The user's own drivers, under either name.
        QProcessEnvironment own = console();
        own.insert(QStringLiteral("VK_DRIVER_FILES"), QStringLiteral("/home/pi/my_icd.json"));
        QCOMPARE(recompsdl::vulkanDriverEnvironment(QStringLiteral("broadcom"), folders, own), Entries());
        QProcessEnvironment older = console();
        older.insert(QStringLiteral("VK_ICD_FILENAMES"), QStringLiteral("/home/pi/my_icd.json"));
        QCOMPARE(recompsdl::vulkanDriverEnvironment(QStringLiteral("broadcom"), folders, older), Entries());
        // The loader's own folders, /etc's first.
        QCOMPARE(recompsdl::vulkanDriverFolders().value(0), QStringLiteral("/etc/vulkan/icd.d"));
        QVERIFY(recompsdl::vulkanDriverFolders().contains(QStringLiteral("/usr/share/vulkan/icd.d")));
    }
#else
    // Off Linux: nothing, whatever there is.
    void otherSystems_nothing() {
        const QString folder = folderWithLibrary(QStringLiteral("lib/osdos"));
        QVERIFY(!folder.isEmpty());
        QCOMPARE(recompsdl::consoleEnvironment(folder, console()), Entries());
        QCOMPARE(recompsdl::consoleEnvironment(folder), Entries());
    }
#endif
};

QTEST_GUILESS_MAIN(RecompSdlTest)
#include "recomp_sdl_test.moc"
