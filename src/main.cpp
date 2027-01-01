#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QQmlContext>
#include <QUrl>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QCursor>
#include <QDebug>
#include <QPointer>
#include <QWindow>
#include <QQuickWindow>
#include <QScreen>
#include <QThreadPool>
#include <QTimer>
#include <locale.h>
#include <cstdio>
#include <cstring>

#include "AppCore.h"
#include "modules/local_files/LocalFilesBackend.h"
#include "modules/plex/PlexBackend.h"
#include "modules/jellyfin/JellyfinBackend.h"
#include "modules/emby/EmbyBackend.h"
#include "modules/ambient_mode/AmbientModeBackend.h"
#include "modules/nfc_reader/NfcReaderBackend.h"
#include "modules/youtube/YouTubeBackend.h"
#include "modules/weather/WeatherBackend.h"
#include "modules/scripts/ScriptsBackend.h"
#include "modules/web_player/WebPlayerBackend.h"
#include "modules/arcade/ArcadeBackend.h"
#include "modules/arcade/Libretro.h"
#include "modules/highscores/HighScoresBackend.h"
#include "modules/playlists/PlaylistsBackend.h"
#include "player/MpvController.h"
#include "player/VideoSurface.h"
#include "player/VhsNoise.h"
#include "fx/SelectorFx.h"
#include "input/InputManager.h"
#include "input/IdleTracker.h"
#include "update/QmlWarmUp.h"
#include "update/UpdateManager.h"
#include "boot/BootProgress.h"
#include "display/DisplayOutput.h"
#include "audio/AudioOutput.h"
#include "audio/MenuMusic.h"
#include "bluetooth/BluetoothManager.h"
#include "wifi/WifiManager.h"
#include "system/SystemInfo.h"
#include "system/DiskInstall.h"
#include "system/NvidiaDriver.h"
#include "system/SystemSettings.h"
#include "util/AppImage.h"
#include "util/ExecPath.h"
#include "util/DisplayHandoff.h"
#include "util/OsdIconProvider.h"
#include "util/OsdSkinProvider.h"
#include "util/LegacyNames.h"
#include "util/Diagnostics.h"
#include "util/ExitCodes.h"
#include "util/LogFile.h"
#include "util/TermSignals.h"
#include "util/SetupFile.h"
#include "util/SetupExporter.h"
#ifdef Q_OS_MAC
#include "util/MacosUtils.h"
#endif

// Empty when APP_ROOT names a folder that isn't there: every path under it
// would then be wrong, and main() says so rather than going on.
static QString resolveAppRoot() {
    QString envRoot = qEnvironmentVariable("APP_ROOT");
    if (!envRoot.isEmpty())
        return QDir(envRoot).canonicalPath();

    QString appDir = QCoreApplication::applicationDirPath();

    if (QCoreApplication::applicationFilePath().contains(".app/Contents/MacOS/"))
        return QDir(appDir + "/../Resources").canonicalPath();

    // The app's own files beside the binary: the Windows build's one folder,
    // osdos\, with osdos.exe, Main.qml, views\, modules\ and the rest in it,
    // which goes anywhere whole.
    if (QFileInfo::exists(appDir + "/Main.qml"))
        return QDir(appDir).canonicalPath();

    // The FHS layout: bin/ and share/osdos/ (/opt/osdos on a Pi).
    QDir fhsData(appDir + "/../share/osdos");
    if (fhsData.exists())
        return fhsData.canonicalPath();

    // A build tree in the repository (build/osdos).
    return QDir(appDir + "/..").canonicalPath();
}

// The data folder: DATA_ROOT, else the platform's for OSD-OS. Before anything
// reads it, what an install from 240-MP's days left is brought over: its data
// folder, moved here, and the module ids in it (util/LegacyNames).
static QString resolveDataRoot() {
    QString envRoot = qEnvironmentVariable("DATA_ROOT");
    if (!envRoot.isEmpty()) {
        // Made, as the default folder is: without it the canonical path would
        // be empty, and every file of the app's would be looked for in /.
        QDir().mkpath(envRoot);
        const QString root = QDir(envRoot).canonicalPath();
        if (root.isEmpty())
            return root;
        legacy::migrateModuleIds(root);
        return root;
    }

    QString path = legacy::migrateDataFolder(
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    QDir().mkpath(path);
    legacy::migrateModuleIds(path);
    return path;
}

// The app's own QML types, under OSDOS.Video: the picture of a video played
// inside this window (Transparent Background), a tape's noise, for the screen
// a video loads behind (LoadingScreen), and Settings → Look → Effects →
// Selector Effect's sparks round the selected line.
static void registerQmlTypes() {
    qmlRegisterType<VideoSurface>("OSDOS.Video", 1, 0, "VideoSurface");
    qmlRegisterType<VhsNoise>("OSDOS.Video", 1, 0, "VhsNoise");
    qmlRegisterType<SelectorFx>("OSDOS.Video", 1, 0, "SelectorFx");
}

// osdos --compile-qml: every QML file of the app's compiled into Qt's QML
// cache (in the cache folder, OSD-OS/qmlcache), as a start compiles each as
// it first loads it, and nothing started. A start compiles what the cache
// hasn't, and the image's first start did it all: 12.9 s before the menus'
// first frame on a Pi 4, where a start with the cache takes 2. The image
// runs this as it is built (os/stage-osdos/01-app), as the user the app runs
// as, so that the first start finds it all there: the cache is the user's,
// kept by each file's path and time, which a file changed (an update) makes
// it compile again. With no screen (main() gives it no platform plugin).
// What can't be compiled is named, and counts for nothing else.
static int compileQml(const QString &appRoot) {
    QQmlEngine engine;
    engine.addImportPath(appRoot + "/views");
    registerQmlTypes();
    QElapsedTimer clock;
    clock.start();
    int compiled = 0, failed = 0;
    QDirIterator files(appRoot, { QStringLiteral("*.qml") }, QDir::Files, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const QString file = files.next();
        QQmlComponent component(&engine);
        component.loadUrl(QUrl::fromLocalFile(file), QQmlComponent::PreferSynchronous);
        while (component.isLoading())
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
        if (component.isReady()) {
            ++compiled;
        } else {
            ++failed;
            std::fprintf(stderr, "osdos: %s not compiled: %s\n", qPrintable(file),
                         qPrintable(component.errorString().trimmed()));
        }
    }
    std::printf("osdos: %d QML file(s) compiled into %s in %lld ms, %d not\n", compiled,
                qPrintable(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/qmlcache")),
                static_cast<long long>(clock.elapsed()), failed);
    // This build's QML compiled: its first run has none to compile ahead
    // (QmlWarmUp).
    QmlWarmUp::markBuilt(QmlWarmUp::markerPath(), QmlWarmUp::stamp(QCoreApplication::applicationFilePath(), appRoot));
    return 0;
}

int main(int argc, char *argv[]) {
#if defined(Q_OS_WIN) || defined(Q_OS_LINUX)
    // What it logs goes to osdos.log in the data folder as well, the run
    // before's kept as osdos-previous.log (util/LogFile). On Windows, a
    // windowed program which no console opens with, it is the log, and goes
    // to the console it was started from too, if any. On the OSD/OS image,
    // whose journal lives in memory, it is what is left of a run after the
    // Pi is switched off and on, a frozen one too: Quit → Save Logs copies
    // it to the card.
    logfile::begin();
#endif
    // A libretro core's name and version, which the Arcade module asks of a
    // copy of the app (ArcadeBackend::readOwnVersions()), so that a core that
    // can't be loaded takes nothing else down with it.
    if (argc == 3 && std::strcmp(argv[1], "--core-info") == 0) {
#ifdef Q_OS_WIN
        // The core's path whole: Windows gives main() the command line in its
        // ANSI code page, which a user folder's name (the data folder's in
        // AppData) need not fit, and Qt reads the arguments from the Unicode
        // command line instead.
        QCoreApplication app(argc, argv);
        const QString corePath = QCoreApplication::arguments().value(2);
#else
        const QString corePath = QString::fromLocal8Bit(argv[2]);
#endif
        QString error;
        const libretro::CoreInfo info = libretro::loadCoreInfo(corePath, &error);
        if (info.name.isEmpty() && info.version.isEmpty()) {
            std::fprintf(stderr, "%s\n", qPrintable(error));
            return 1;
        }
        std::printf("name=%s\nversion=%s\n", info.name.toUtf8().constData(), info.version.toUtf8().constData());
        // Out before the core's own teardown as the copy exits, should that fail.
        std::fflush(stdout);
        return 0;
    }
    // Before any thread exists, Qt's or a libmpv core's: fewer malloc arenas
    // (util/Diagnostics), or every film played inside the window leaves tens
    // of MB behind.
    diagnostics::limitMallocArenas();
    diagnostics::raiseFileLimit();
    // On a headless screen (EGLFS) Qt draws the mouse pointer itself, as a
    // hardware cursor, and the BlankCursor below doesn't always keep it hidden:
    // it came back over the menus after a web player session. The app has no
    // use for one.
    if (qEnvironmentVariableIsEmpty("QT_QPA_EGLFS_HIDECURSOR"))
        qputenv("QT_QPA_EGLFS_HIDECURSOR", "1");
    // OpenGL contexts share their objects, the scene graph's among them, so a
    // video played inside the window is drawn on the GPU into textures it
    // shows as they are (EmbeddedMpv). Before the application exists.
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    // The QML compiled into the cache and no more (compileQml()), with no
    // screen at all: a plain QCoreApplication loads no platform plugin. The
    // image's build has no screen, and the Windows and macOS packages carry
    // their own platform's plugin alone: the offscreen one this asked for
    // before wasn't there, and Qt stopped the copy a new build starts
    // (QmlWarmUp) with a message box, after every start on Windows.
    if (argc == 2 && std::strcmp(argv[1], "--compile-qml") == 0) {
        QCoreApplication app(argc, argv);
        app.setApplicationName("OSD-OS");
        app.setApplicationVersion(QStringLiteral(APP_VERSION));
        const QString appRoot = resolveAppRoot();
        if (appRoot.isEmpty()) {
            qCritical("[main] APP_ROOT names a folder that doesn't exist: %s",
                      qPrintable(qEnvironmentVariable("APP_ROOT")));
            return 1;
        }
        return compileQml(appRoot);
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName("OSD-OS");
    app.setApplicationVersion(QStringLiteral(APP_VERSION));
    // An AppImage is mounted at a new path each run, and Qt's QML cache and
    // fontconfig's are kept by path: AppRun now turns the QML cache off, and
    // fontconfig keeps the app's fonts' cache per run (fcoverride::write()).
    // What earlier versions left in the user's cache folders, never read
    // again, is removed once (util/AppImage.h), off the app's thread.
    if (appimage::running())
        QThreadPool::globalInstance()->start([] { appimage::sweepOldCachesOnce(); });

    // Hide cursor — OSD/OS is keyboard/gamepad-only so the cursor serves no
    // purpose. Hidden everywhere: headless EGLFS and desktop compositors
    // (Steam Deck / RPi desktop / macOS) alike, since the app runs fullscreen
    // kiosk-style.
    QGuiApplication::setOverrideCursor(Qt::BlankCursor);
    // EGLFS with no screen (the output not registered yet, or gone): Qt would
    // abort making the window ("no screens available"), leaving a crash
    // report. A plain exit instead, the service starting the app again.
    if (DisplayHandoff::isHeadless() && QGuiApplication::screens().isEmpty()) {
        qCritical("[main] No screen to draw on yet: OSD/OS ends, for the service to start it again");
        return 1;
    }
#ifdef Q_OS_MAC
    hideMacOSMenuBar();
#endif

    setlocale(LC_NUMERIC, "C");

    // Terminating signals unwind from the event loop (util/TermSignals), so
    // that destructors run: mpv and the display put back as they should be.
    termsignals::install(&app, [&app](int sig) {
        qInfo("[main] Termination signal received — shutting down cleanly");
        // Ended by a signal, not by Quit: what osdos-stop and the service
        // make of that is util/ExitCodes.h's.
        app.exit(exitcode::bySignal(sig));
    });

    // Once, before anything looks for or spawns mpv / yt-dlp: the locators are
    // pure queries and deliberately do not touch the environment themselves.
    execpath::primeSystemPath();

    const QString appRoot  = resolveAppRoot();
    const QString dataRoot = resolveDataRoot();
    if (appRoot.isEmpty() || dataRoot.isEmpty()) {
        qCritical("[main] %s names a folder that doesn't exist: %s",
                  appRoot.isEmpty() ? "APP_ROOT" : "DATA_ROOT",
                  qPrintable(qEnvironmentVariable(appRoot.isEmpty() ? "APP_ROOT" : "DATA_ROOT")));
        return 1;
    }
#if defined(Q_OS_WIN) || defined(Q_OS_LINUX)
    logfile::open(dataRoot);
#endif
    // A fresh start of the run before, in the same process (diagnostics::
    // startAgain()): why, at the top of this run's log.
    const QString startedAgain = diagnostics::startedAgainReason();
    if (!startedAgain.isEmpty())
        qWarning("[main] OSD/OS started again in place: %s", qPrintable(startedAgain));
    qDebug("[main] appRoot  = %s", qPrintable(appRoot));
    qDebug("[main] dataRoot = %s", qPrintable(dataRoot));

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    // OSD/OS's icon on its window, where the desktop shows one (title bar,
    // taskbar, window switcher): each of its sizes, the small ones drawn
    // pixel by pixel. Windows takes osdos.exe's own (CMakeLists.txt), the
    // Mac's Dock the bundle's, and the image's screen shows no window.
    QIcon windowIcon;
    for (int size : {16, 20, 24, 32, 40, 48, 64, 128, 256})
        windowIcon.addFile(appRoot + QStringLiteral("/assets/images/app-icon/%1.png").arg(size), QSize(size, size));
    app.setWindowIcon(windowIcon);
#endif
    // A crash writes where it was to the journal and to crash-report.txt in
    // the data folder, which outlives a reboot where the Pi's journal doesn't.
    diagnostics::installCrashHandlers(dataRoot);

    // OSD/OS Setup's file, put in the data folder or beside the app (a card's
    // is applied before the app starts, by the image's osdos-setup): taken
    // now, before anything reads config.json, and what became of it said
    // once the app is up (views/SetupNotice.qml).
    const setupfile::Result setup = setupfile::applyAtStart(dataRoot);

    // Log every attached display so a user can discover which index is their
    // target (e.g. a CRT) and set the app-level "display_index" in config.json
    // accordingly. Name is the localized display name on macOS, the RandR
    // output name on X11, the wl_output name on Wayland, and the single DRM
    // output on EGLFS.
    const QList<QScreen *> screens = QGuiApplication::screens();
    for (int i = 0; i < screens.size(); ++i) {
        const QRect g = screens.at(i)->geometry();
        qInfo("[main] display index %d: \"%s\" %dx%d at (%d,%d)",
              i, qPrintable(screens.at(i)->name()),
              g.width(), g.height(), g.x(), g.y());
    }

    AppCore             appCore(appRoot, dataRoot);
    appCore.setSetupNotice(setupfile::noticeTitle(setup, setupfile::Taken::AtStart), setup.lines.join(QLatin1Char('\n')));
    appCore.sayConfigBroken();

    // Which physical display the UI launches on. App-level "display_index"
    // (0 = primary screen). Lets the UI open on a secondary display without
    // making it the OS primary. Applied on
    // macOS and desktop Linux (xcb/wayland); on single-display platforms
    // (Pi EGLFS, Steam Deck gaming mode under gamescope) the clamp below
    // resolves to 0 and everything stays a no-op.
    // On macOS, Qt's screen list and AppKit's NSScreen.screens share ordering,
    // so this index is valid for both the QML geometry below and the native
    // forceWindowFullScreenOnScreen() call after load.
    int displayIndex = appCore.get_setting(QString(), "display_index").toInt();
    if (displayIndex < 0 || displayIndex >= screens.size()) {
        if (displayIndex != 0)
            qWarning("[main] display_index %d is out of range (%lld displays attached) — falling back to display 0",
                     displayIndex, (long long)screens.size());
        displayIndex = 0;
    }
    QScreen *targetScreen = screens.value(displayIndex, QGuiApplication::primaryScreen());
    const QRect screenGeo = targetScreen ? targetScreen->geometry() : QRect(0, 0, 1920, 1080);
    qInfo("[main] UI target display index %d -> %dx%d at (%d,%d)",
          displayIndex, screenGeo.width(), screenGeo.height(), screenGeo.x(), screenGeo.y());

    LocalFilesBackend   localFiles(appRoot, dataRoot, &appCore);
    PlexBackend         plexBackend(appRoot, dataRoot, &appCore);
    JellyfinBackend     jellyfinBackend(dataRoot, &appCore);
    EmbyBackend         embyBackend(dataRoot, &appCore);
    AmbientModeBackend  ambientMode(dataRoot, &appCore);
    NfcReaderBackend    nfcReader(appRoot, dataRoot, &appCore);
    // Ahead of everything that takes the screen through it, so that all of
    // them are destroyed before it is.
    DisplayHandoff      displayHandoff;
    YouTubeBackend      youtubeBackend(appRoot, dataRoot, &appCore, &displayHandoff);
    WeatherBackend      weatherBackend(appRoot, dataRoot, &appCore);
    ScriptsBackend      scriptsBackend(appRoot, dataRoot, &appCore, &displayHandoff);
    // The games in MAME, which takes the screen as a script does.
    ArcadeBackend       arcadeBackend(appRoot, dataRoot, &appCore, &displayHandoff);
    // Over the network, only the games whose states RetroArch has the memory for.
    arcadeBackend.setMemory(SystemInfo::memoryTotal());
    // A RetroAchievements account pasted from OSD/OS Setup, taken at once.
    QObject::connect(&appCore, &AppCore::setupAccountWritten, &arcadeBackend, &ArcadeBackend::takeSetupAccount);
    QObject::connect(&appCore, &AppCore::setupFavoritesWritten, &arcadeBackend,
                     [&arcadeBackend] { arcadeBackend.afterReadTakeSetupFavorites(); });
    // Its Recently Played is the Arcade module's.
    HighScoresBackend   highScoresBackend(appRoot, dataRoot, [&arcadeBackend] { return arcadeBackend.recentSets(); });
    // The streaming services opened as their own web players. TMDB's
    // provider ids are fallbacks for when its name lookup misses; the
    // Wikidata properties hold each service's id for a title. It knows few
    // of Prime Video's, so there the search opens the title. Both start
    // playing on their own: from where it was left, a series its next
    // episode.
    WebPlayerBackend    netflixBackend({
        QStringLiteral("netflix"), QStringLiteral("https://www.netflix.com/browse"),
        QStringLiteral("https://www.netflix.com/login"),
        { QStringLiteral("Netflix"), 8, QStringLiteral("Netflix Home"),
          QStringLiteral("https://www.netflix.com/watch/%1"),
          QStringLiteral("https://www.netflix.com/search?q=%1"), QStringLiteral("P1874") },
        false, true },
        appRoot, dataRoot, &appCore, &displayHandoff);
    WebPlayerBackend    primeVideoBackend({
        QStringLiteral("prime_video"), QStringLiteral("https://www.primevideo.com"),
        QStringLiteral("https://www.primevideo.com/auth-redirect?signin=1&returnUrl=%2F"),
        { QStringLiteral("Amazon Prime Video"), 119, QStringLiteral("Prime Video Home"),
          QStringLiteral("https://www.primevideo.com/detail/%1?autoplay=1"),
          QStringLiteral("https://www.primevideo.com/search/ref=atv_nb_sr?phrase=%1"),
          QStringLiteral("P14440"), true },
        false, true },
        appRoot, dataRoot, &appCore, &displayHandoff);
    // Lists of videos from the modules above, downloaded through them for
    // the offline ones.
    PlaylistsBackend    playlistsBackend(dataRoot, &appCore, &localFiles, &youtubeBackend,
                                         {{QStringLiteral("com.osdos.jellyfin"), &jellyfinBackend},
                                          {QStringLiteral("com.osdos.emby"), &embyBackend}});
    // No download beside a game: it has the processor and the card to itself.
    QObject::connect(&arcadeBackend, &ArcadeBackend::runningChanged, &playlistsBackend,
                     [&arcadeBackend, &playlistsBackend] { playlistsBackend.setHeld(arcadeBackend.running()); });
    MpvController       mpvController(appRoot, dataRoot, &appCore, &displayHandoff);
    // Nor the engines an update raises beside anything that has the screen: a
    // film is read from the same card on a Raspberry Pi.
    const auto screenTaken = [&arcadeBackend, &displayHandoff, &mpvController] {
        arcadeBackend.setScreenTaken(displayHandoff.held() || mpvController.videoActive());
    };
    QObject::connect(&displayHandoff, &DisplayHandoff::heldChanged, &arcadeBackend, screenTaken);
    QObject::connect(&mpvController, &MpvController::videoActiveChanged, &arcadeBackend, screenTaken);
    InputManager        inputManager(dataRoot, &appCore);
    IdleTracker         idleTracker(60);   // disabled until Main.qml applies the saved setting
    UpdateManager       updateManager(appRoot, dataRoot);
    BootProgress        bootProgress;      // inert outside the OSD/OS image (os/)
    DisplayOutput       displayOutput(dataRoot); // Settings → Screen → Display Output, on the image
    AudioOutput         audioOutput(&appCore);   // Settings → Sound → Audio Output (ALSA)
    MenuMusic           menuMusic(dataRoot);     // Settings → Sound → Menu Music, or a theme's
    BluetoothManager    bluetoothManager;  // Settings → Network → Bluetooth (BlueZ on Linux)
    WifiManager         wifiManager;       // Settings → Network → Wi-Fi (NetworkManager on Linux)
    // The Arcade's LAN games warn of 2.4 GHz Wi-Fi beside Bluetooth pads.
    arcadeBackend.setLinkSources(&wifiManager, &bluetoothManager);
    // Settings → System → System Information, the films' drive Local Files'
    // folder's.
    SystemInfo          systemInfo(dataRoot, [&localFiles] { return localFiles.mediaRoot(); });
    systemInfo.setBrowser(&WebPlayerBackend::browserProgram);
    SystemSettings      systemSettings;
    DiskInstall         diskInstall;       // Settings → System → Install to Disk (the PC image, from its stick)
    NvidiaDriver        nvidiaDriver;      // Settings → System → NVIDIA Driver (the PC image, on an NVIDIA card)

    // Playback follows the UI's display: mpv gets a --fs-screen* arg derived
    // from this on macOS / desktop Linux (no-op at index 0 and on headless).
    mpvController.setTargetDisplay(displayIndex, targetScreen ? targetScreen->name() : QString());
    // A TV's tube shows the picture 4:3 whatever its mode's pixels: the
    // menus (Main.qml's stage), the videos and the games keep their shapes.
    const QSize screenPixels = targetScreen
        ? targetScreen->geometry().size() * targetScreen->devicePixelRatio() : QSize();
    const bool tube = DisplayOutput::isTube(displayOutput.current(), screenPixels);
    qInfo("[main] display %dx%d, preset %s: %s", screenPixels.width(), screenPixels.height(),
          displayOutput.current().isEmpty() ? "none" : qPrintable(displayOutput.current()),
          tube ? "a TV's tube, drawn 4:3" : "square pixels");
    mpvController.setScreen(tube, screenPixels);
    arcadeBackend.setScreen(tube, screenPixels, targetScreen ? targetScreen->refreshRate() : 0);
    // Emulator Video → Game's Own Mode makes each game's video mode within
    // the ranges of the monitor the display output in force is for (the
    // JAMMA presets and a PC's 15 kHz outputs name an arcade monitor's). Only
    // while the screen is that output's tube: a Pi 5 that found the preset's
    // output missing and took the first display connected is on no monitor of
    // the preset's.
    arcadeBackend.setMonitor(tube ? displayOutput.monitor() : QString());

    // When the Qt window is inactive (fullscreen mpv has OS focus on macOS),
    // gamepad actions bypass QML and drive mpv directly over IPC; the media
    // keys always do. A key held is held down in mpv, and let go with it.
    QObject::connect(&inputManager, &InputManager::mpvKeyRequested,
                     &mpvController, &MpvController::sendKey);
    QObject::connect(&inputManager, &InputManager::mpvKeysReleased,
                     &mpvController, &MpvController::releaseKeys);
    // RetroArch and MAME open pads with their own SDL: close ours while an
    // arcade game holds the screen, and open them again when the display
    // comes back. Every other hand-off keeps them: mpv, so gamepads still
    // drive it over IPC during playback, and Netflix's and Prime Video's
    // browser, which a pad's held BACK closes from the menu behind it
    // (WebPlayerLaunch.qml).
    QObject::connect(&displayHandoff, &DisplayHandoff::heldChanged,
                     &inputManager, [&inputManager, &displayHandoff] {
                         if (displayHandoff.held()) {
                             if (displayHandoff.currentOwner() == QLatin1String(ArcadeBackend::kHandoffOwner))
                                 inputManager.releaseJoysticksForHandoff();
                         } else {
                             inputManager.reclaimJoysticksAfterHandoff();
                         }
                     });
    QObject::connect(&audioOutput, &AudioOutput::cardChanged,
                     &mpvController, &MpvController::followAudioOutput);
    QObject::connect(&audioOutput, &AudioOutput::cardChanged, &menuMusic, &MenuMusic::restart);
    // A video over, the menu music may play again: MpvController holds it off
    // as one starts.
    QObject::connect(&mpvController, &MpvController::playbackEnded, &menuMusic,
                     []() { MenuMusic::release(QStringLiteral("video")); });
    // Ambient Mode's companion audio plays beside its clips, which may go on
    // behind the menus (Transparent Background) after their view has gone:
    // it stops with the last clip.
    QObject::connect(&mpvController, &MpvController::videoActiveChanged, &ambientMode,
                     [&mpvController, &ambientMode] {
                         if (!mpvController.videoActive())
                             ambientMode.stopAudio();
                     });

    // Settings → System → Export to OSD/OS Setup: the settings as QR codes
    // (image://qr/), which open OSD/OS Setup's page with them.
    SetupExporter setupExport(dataRoot, &appCore, &displayOutput, &wifiManager);

    // The engine after everything QML is given, so that it goes first as the
    // app ends, its windows and their bindings with it. Made before them, it
    // outlived them: each context property turned null under a binding that
    // read it ("TypeError: Cannot call method 'get_settings' of null" at
    // every quit, restart and update), and the scene graph drew its last
    // frames from backends that were gone.
    QQmlApplicationEngine engine;

    // Each module backend is wired in one call: stored for action routing, exposed to QML
    // under its context-property name, and its optional signals/slots connected by
    // introspection. The module ID lives in exactly one place per module.
    QQmlContext *ctx = engine.rootContext();
    appCore.registerModule("com.osdos.local_files",  "localFilesBackend",  &localFiles,  ctx);
    appCore.registerModule("com.osdos.plex",         "plexBackend",        &plexBackend, ctx);
    appCore.registerModule("com.osdos.jellyfin",     "jellyfinBackend",    &jellyfinBackend, ctx);
    appCore.registerModule("com.osdos.emby",         "embyBackend",        &embyBackend, ctx);
    appCore.registerModule("com.osdos.ambient_mode", "ambientModeBackend", &ambientMode, ctx);
    appCore.registerModule("com.osdos.nfc_reader",   "nfcReaderBackend",   &nfcReader,   ctx);
    appCore.registerModule("com.osdos.youtube",      "youtubeBackend",     &youtubeBackend, ctx);
    appCore.registerModule("com.osdos.weather",      "weatherBackend",     &weatherBackend, ctx);
    appCore.registerModule("com.osdos.scripts",      "scriptsBackend",     &scriptsBackend, ctx);
    appCore.registerModule("com.osdos.netflix",      "netflixBackend",     &netflixBackend, ctx);
    appCore.registerModule("com.osdos.prime_video",  "primeVideoBackend",  &primeVideoBackend, ctx);
    appCore.registerModule("com.osdos.playlists",    "playlistsBackend",   &playlistsBackend, ctx);
    appCore.registerModule("com.osdos.arcade",       "arcadeBackend",      &arcadeBackend, ctx);
    appCore.registerModule("com.osdos.highscores",   "highScoresBackend",  &highScoresBackend, ctx);

    ctx->setContextProperty("idleTracker",   &idleTracker);
    ctx->setContextProperty("appCore",       &appCore);
    ctx->setContextProperty("mpvController", &mpvController);
    ctx->setContextProperty("inputManager",  &inputManager);
    ctx->setContextProperty("updateManager", &updateManager);
    ctx->setContextProperty("bootProgress",  &bootProgress);
    ctx->setContextProperty("displayOutput", &displayOutput);
    ctx->setContextProperty("audioOutput",   &audioOutput);
    ctx->setContextProperty("menuMusic",     &menuMusic);
    ctx->setContextProperty("bluetoothManager", &bluetoothManager);
    ctx->setContextProperty("wifiManager", &wifiManager);
    ctx->setContextProperty("systemInfo", &systemInfo);
    ctx->setContextProperty("systemSettings", &systemSettings);
    ctx->setContextProperty("diskInstall", &diskInstall);
    ctx->setContextProperty("nvidiaDriver", &nvidiaDriver);
    ctx->setContextProperty("setupExport", &setupExport);
    // Whether a child has the screen (Main.qml: root.screenHandedOff).
    ctx->setContextProperty("displayHandoff", &displayHandoff);
    ctx->setContextProperty("screenIsTube", tube);
#ifdef Q_OS_MAC
    // Target display geometry in Qt coordinates (top-left origin), so the QML
    // Window bindings position onto the chosen screen. The native fullscreen
    // call after load then nails the exact frame in AppKit coordinates.
    // QVariant(...) not a literal — a bare 0 is a null pointer constant and
    // resolves to the QObject* overload, handing QML null instead of an int.
    engine.rootContext()->setContextProperty("macScreenX",      QVariant(screenGeo.x()));
    engine.rootContext()->setContextProperty("macScreenY",      QVariant(screenGeo.y()));
    engine.rootContext()->setContextProperty("macScreenWidth",  QVariant(screenGeo.width()));
    engine.rootContext()->setContextProperty("macScreenHeight", QVariant(screenGeo.height()));
#endif

    engine.addImportPath(appRoot + "/views");
    // The title bar's logos, in the theme's colour on the art-pixel grid
    // (image://osdicon/…). The engine owns it.
    engine.addImageProvider(QStringLiteral("osdicon"), new OsdIconProvider);
    // It keeps what each icon's file gave. Settings' Theme or Skin changed,
    // the icons are another folder's, or the same one's as they are now:
    // forgotten here, before Main.qml (loaded below, so told after) asks for
    // them again.
    QObject::connect(&appCore, &AppCore::appSettingChanged, &appCore,
                     [](const QString &key) { OsdIconProvider::lookChanged(key); });
    // The deck's pixel symbols (PixelIcon): a picture each, shared.
    engine.addImageProvider(QStringLiteral("osdpixel"), new OsdPixelProvider);
    engine.addImageProvider(QStringLiteral("osdskin"), new OsdSkinProvider);
    engine.addImageProvider(QStringLiteral("qr"), new QrImageProvider);
    registerQmlTypes();

    engine.load(QUrl::fromLocalFile(appRoot + "/Main.qml"));
    if (engine.rootObjects().isEmpty()) {
        qCritical("[main] QML engine failed to load Main.qml");
        return 1;
    }

    // Gamepad key events are posted straight to the root window so they reach
    // the QML focus item even when another window (mpv) holds OS focus.
    QQuickWindow *rootWindow = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    inputManager.setTargetWindow(rootWindow);
    // Back while a video has the screen is the player's at once, whichever
    // view has the keys (MpvController::takesBack()).
    inputManager.setBackTaker([&mpvController] { return mpvController.takesBack(); });

    // A child given the screen on a headless Pi (a game, a video, a web
    // player) puts back, as it ends, what it found there: with
    // OSDOS_HANDOFF_COVER=1 the app's frame is painted onto the hand-off's
    // own cover for it to find, and the cover is blacked out once the
    // child's picture is up (DisplayHandoff), so that coming back shows
    // black and then the menus rather than the loading screen the child
    // started behind. Off unless asked for: on a Pi 4 a hand-off with it
    // froze the menus, and one came back on a black screen that stayed.
    if (rootWindow && DisplayHandoff::isHeadless() && legacy::env("HANDOFF_COVER") == QLatin1String("1")) {
        displayHandoff.setCoverPainter([rootWindow](int width, int height, unsigned char *pixels, int pitch) {
            QImage frame = rootWindow->grabWindow();
            if (frame.isNull())
                return false;
            if (frame.size() != QSize(width, height))
                frame = frame.scaled(width, height, Qt::IgnoreAspectRatio, Qt::FastTransformation);
            frame = frame.convertToFormat(QImage::Format_RGB32);    // XRGB8888, as the cover is
            const qsizetype line = qsizetype(width) * 4;
            for (int y = 0; y < height; ++y)
                std::memcpy(pixels + qsizetype(y) * pitch, frame.constScanLine(y), size_t(line));
            return true;
        });
    }
    // The screen back from a child: a frame drawn at once, whether or not
    // anything changed meanwhile (the hand-back restores a black cover).
    if (rootWindow)
        QObject::connect(&displayHandoff, &DisplayHandoff::heldChanged, rootWindow, [rootWindow, &displayHandoff] {
            if (!displayHandoff.held())
                rootWindow->update();
        });
    // Each frame handed to the screen, counted on the render thread: after a
    // hand-back, what the kernel's refusals of Qt's flips are counted
    // against. Every one refused, or the screen held by something else for
    // seconds after it was asked back, the screen is lost to this run, and only a
    // fresh start sets its mode again: the app starts again in place
    // (DisplayHandoff::screenLost), the log saying so on both sides.
    if (rootWindow && DisplayHandoff::isHeadless()) {
        QObject::connect(rootWindow, &QQuickWindow::frameSwapped, rootWindow,
                         [&displayHandoff] { displayHandoff.noteFrame(); }, Qt::DirectConnection);
        // While a child has the screen the app draws nothing: the window is
        // hidden, which takes it off the render thread (its scene and its
        // graphics kept, so the same frame buffers come back), and shown
        // again once the screen is back. Drawing on, every frame was a flip
        // refused, and Qt's atomic KMS path piled them up into the commit
        // after the hand-back until the kernel refused it and every one
        // after (DisplayHandoff::acquire()).
        displayHandoff.setDrawingSwitch([window = QPointer<QQuickWindow>(rootWindow)](bool draw) {
            if (!window)
                return;
            window->setVisible(draw);
            if (draw)
                window->requestActivate();
        });
        QObject::connect(&displayHandoff, &DisplayHandoff::screenLost, &app, [] {
            qWarning("[main] The screen is lost to this run after the hand-back: OSD/OS starts again in place");
            diagnostics::startAgain("the screen was lost to the run before after a hand-back");
        }, Qt::QueuedConnection);
    }

    // The memory as the menus first come up (how long they took is
    // BootProgress's line), and how long they took to come back after a game
    // or a video that had the screen (from the child's end to the menus'
    // first frame), with the memory then: lines Quit → Save Logs carries,
    // numbers measured on the device itself.
    if (rootWindow) {
        QObject::connect(rootWindow, &QQuickWindow::frameSwapped, rootWindow, [] {
            if (const QString memory = diagnostics::memoryLine(); !memory.isEmpty())
                qInfo("[main] Memory as the menus came up: %s", qPrintable(memory));
        }, Qt::SingleShotConnection);
        QObject::connect(&displayHandoff, &DisplayHandoff::heldChanged, rootWindow, [rootWindow, &displayHandoff] {
            if (displayHandoff.held())
                return;
            QObject::connect(rootWindow, &QQuickWindow::frameSwapped, rootWindow, [&displayHandoff] {
                const QString memory = diagnostics::memoryLine();
                qInfo("[main] The menus are back on the screen %lld ms after %s ended%s%s",
                      static_cast<long long>(displayHandoff.sinceReleaseAsked()),
                      qPrintable(displayHandoff.lastOwner()), memory.isEmpty() ? "" : ": ", qPrintable(memory));
            }, Qt::SingleShotConnection);
        });
    }

    // What the first video needs, made ready off the app's thread a moment
    // after the menus are up: mpv's list of options, asked once for each mpv
    // binary and kept in the data folder, and where videos play inside the
    // window (Transparent Background) libmpv, whose libraries, FFmpeg's
    // among them, take a second and more to load from a card. The first
    // video's start held the menus still for each.
    QTimer::singleShot(3000, &mpvController, &MpvController::warmUp);

    // On the OS image the services held back for the app start once its first
    // frame is on screen. The timer is a backstop for a platform whose window
    // never reports a swap; markReady() only acts once.
    if (rootWindow)
        QObject::connect(rootWindow, &QQuickWindow::frameSwapped, &bootProgress,
                         &BootProgress::markReady, Qt::SingleShotConnection);
    QTimer::singleShot(5000, &bootProgress, &BootProgress::markReady);

    // A new build (an update, a new install): every QML file compiled into
    // the cache once the menus are up and idle, by a copy of the app
    // (--compile-qml) at the lowest priority, so that the pages opened from
    // here on and every start after this one find them compiled rather than
    // compile each as it opens (QmlWarmUp.h says why not before this start).
    // Stopped while a video or a game has the screen. Not in an AppImage,
    // whose files are at another path each run: the cache never finds them.
    QmlWarmUp qmlWarmUp(QCoreApplication::applicationFilePath(), { QStringLiteral("--compile-qml") },
                        QmlWarmUp::markerPath(), QmlWarmUp::stamp(QCoreApplication::applicationFilePath(), appRoot));
    qmlWarmUp.setBusy([&displayHandoff, &mpvController] {
        return displayHandoff.held() || mpvController.videoActive();
    });
    if (!qEnvironmentVariableIsSet("APPIMAGE")) {
        constexpr int kSettleMs = 20000;
        if (rootWindow)
            QObject::connect(rootWindow, &QQuickWindow::frameSwapped, &qmlWarmUp,
                             [&qmlWarmUp] { qmlWarmUp.start(kSettleMs); }, Qt::SingleShotConnection);
        else
            qmlWarmUp.start(kSettleMs);
    }

    // The main thread watched once the event loop runs (util/Diagnostics):
    // stuck 5 s, where it is goes to the journal and stall-report.txt. Under
    // the autostart service, still stuck at 20 s, the app exits and the
    // service starts it again, so a frozen menu comes back by itself.
    // OSDOS_WATCHDOG=0 leaves it off.
    if (legacy::env("WATCHDOG") != QLatin1String("0")) {
        const int restartMs = legacy::envIsSet("AUTOSTART") ? 20000 : 0;
        QTimer::singleShot(0, &app, [dataRoot, restartMs]() {
            diagnostics::startStallWatchdog(dataRoot, 5000, restartMs);
        });
        // Its shutdown may take a while (an mpv to see off): not a freeze.
        QObject::connect(&app, &QCoreApplication::aboutToQuit, []() { diagnostics::stopStallWatchdog(); });
    }

#ifdef Q_OS_MAC
    if (QWindow *win = qobject_cast<QWindow *>(engine.rootObjects().first())) {
        // Move the window onto the target screen before forcing fullscreen, so
        // both Qt's and AppKit's notion of the window's screen agree.
        if (targetScreen)
            win->setScreen(targetScreen);
        win->setGeometry(screenGeo);
        win->winId(); // ensure native NSWindow is created
        forceWindowFullScreenOnScreen(reinterpret_cast<void *>(win->winId()), displayIndex);
    }
#elif defined(Q_OS_UNIX) || defined(Q_OS_WIN)
    // Desktop Linux (Steam Deck desktop mode, generic x86_64) and the BSDs'
    // desktops only: EGLFS has a single screen so displayIndex is already
    // clamped to 0 there, but gate on the platform name anyway so this can
    // never disturb the Pi path. And Windows, where the menus stayed on the
    // main display while mpv and the Arcade took the one chosen.
    // Wayland ignores setGeometry (clients can't self-position); re-issuing
    // FullScreen after setScreen makes QtWayland send
    // xdg_toplevel.set_fullscreen(output) for the target.  On xcb the geometry
    // move plus the fullscreen re-request lands it the same way.
    // Under Settings → Screen → Window Mode (Main.qml's windowed, set as the
    // window was made) the window only goes onto the display, in the middle
    // of its free area, as Main.qml places it the first time: made full
    // screen, F11 would keep the display's size as the window's.
#ifdef Q_OS_WIN
    const bool movable = true;
#else
    const bool movable = QGuiApplication::platformName() == QLatin1String("xcb")
                         || QGuiApplication::platformName() == QLatin1String("wayland");
#endif
    if (displayIndex > 0 && targetScreen && movable) {
        if (QWindow *win = qobject_cast<QWindow *>(engine.rootObjects().first())) {
            win->setScreen(targetScreen);
            if (win->property("windowed").toBool()) {
                const QRect free = targetScreen->availableGeometry();
                win->setPosition(free.x() + (free.width() - win->width()) / 2,
                                 free.y() + (free.height() - win->height()) / 2);
                win->setProperty("windowX", win->x());
                win->setProperty("windowY", win->y());
            } else {
#ifdef Q_OS_WIN
                // Full screen already (Main.qml's showWindow()), it keeps
                // its place whatever its geometry: a plain window moves, and
                // full screen again takes the display it is then on.
                win->setVisibility(QWindow::Windowed);
#endif
                win->setGeometry(screenGeo);
                win->setVisibility(QWindow::FullScreen);
            }
        }
    }
#endif

    return app.exec();
}
