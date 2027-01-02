cmake_minimum_required(VERSION 3.21)
project(osdos VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# Release unless another build type is asked for: a plain `cmake -B build`
# (CLAUDE.md's, BUILDING.md's on a Mac) made an unoptimised build, which
# played the menus' effects slower and logged every qDebug line.
# -DCMAKE_BUILD_TYPE=Debug still gives a debug build.
get_property(OSDOS_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT OSDOS_MULTI_CONFIG AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type (Release unless set)" FORCE)
endif()

# Release version string. CI passes the git tag (-DAPP_VERSION=vX.Y.Z); local
# builds report "dev", which disables the in-app self-update download path.
set(APP_VERSION "dev" CACHE STRING "Release version (CI passes the git tag)")
# The same as macOS writes it in the bundle's Info.plist, three numbers: 0.0.43
# for v0.0.43 (and its -rc builds), 0.0.0 for a build that isn't a release.
if(APP_VERSION MATCHES "^v?([0-9]+\\.[0-9]+\\.[0-9]+)")
    set(APP_BUNDLE_VERSION "${CMAKE_MATCH_1}")
else()
    set(APP_BUNDLE_VERSION "0.0.0")
endif()

# The build, for Settings → System → About: the commit the tree was configured from and
# the day. CI configures each build afresh; a local build keeps its configure's
# commit until the next one. A tree without git (a source archive) has the
# day alone.
execute_process(COMMAND git -C "${CMAKE_SOURCE_DIR}" rev-parse --short=7 HEAD
    OUTPUT_VARIABLE APP_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE APP_COMMIT_RESULT ERROR_QUIET)
string(TIMESTAMP APP_BUILD_DATE "%Y-%m-%d" UTC)
if(APP_COMMIT_RESULT EQUAL 0 AND NOT APP_COMMIT STREQUAL "")
    set(APP_BUILD "${APP_COMMIT} ${APP_BUILD_DATE}")
else()
    set(APP_BUILD "${APP_BUILD_DATE}")
endif()

include(GNUInstallDirs)

# The systems the app builds on: Linux (the Pi's, and any desktop), macOS,
# Windows (x64, MSVC), and the BSDs (FreeBSD, OpenBSD), which take a
# desktop's paths. What only one of them has is chosen by these, not by "not
# the other".
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(OSDOS_LINUX ON)
else()
    set(OSDOS_LINUX OFF)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Concurrent Gui Quick Qml Network Svg)
find_package(OpenSSL REQUIRED)
find_package(SDL2 CONFIG REQUIRED) # gamepad input (InputManager)

# libdrm is used on Linux/RPi to save and restore the KMS CRTC state
# around mpv playback so Qt EGLFS can resume cleanly after mpv exits.
if(OSDOS_LINUX)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(Libdrm REQUIRED libdrm)
endif()

# PC/SC for the NFC reader module. Optional: the module's other driver talks to
# a PN532 over USB serial through plain termios, so readers still work without
# it — which is what makes the NFC module usable on immutable distros where
# pcscd cannot be installed. macOS ships PCSC.framework with the OS; Linux needs
# libpcsclite-dev, the BSDs the pcsc-lite package. Not on Windows yet (its
# winscard differs in its types), where the module says it is not there.
if(APPLE)
    find_library(PCSC_LIBRARIES PCSC)
    if(PCSC_LIBRARIES)
        set(PCSC_FOUND TRUE)
    endif()
elseif(UNIX)
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
        pkg_check_modules(PCSC IMPORTED_TARGET libpcsclite)
    endif()
endif()
if(NOT PCSC_FOUND)
    message(STATUS "PC/SC not found — NFC reader module will build with PN532 USB serial support only")
endif()

if(APPLE)
    enable_language(OBJCXX)
endif()

add_executable(osdos
    src/main.cpp
    src/util/LegacyNames.cpp
    src/util/Board.cpp
    src/AppCore.cpp
    src/util/LogSaver.cpp
    src/util/RowList.cpp
    src/util/Looks.cpp
    src/modules/local_files/LocalFilesBackend.cpp
    src/modules/local_files/RemovableDrives.cpp
    src/modules/plex/PlexBackend.cpp
    src/util/EmbyApiBackend.cpp
    src/modules/jellyfin/JellyfinBackend.cpp
    src/modules/emby/EmbyBackend.cpp
    src/modules/ambient_mode/AmbientModeBackend.cpp
    src/modules/youtube/YouTubeBackend.cpp
    src/modules/playlists/PlaylistsBackend.cpp
    src/modules/playlists/ServerDownload.cpp
    src/modules/nfc_reader/NfcReaderBackend.cpp
    src/modules/nfc_reader/PcscDriver.cpp
    src/modules/nfc_reader/Pn532SerialDriver.cpp
    src/modules/nfc_reader/SerialPort.cpp
    src/modules/weather/WeatherBackend.cpp
    src/modules/scripts/ScriptsBackend.cpp
    src/modules/scripts/ScriptLauncher.cpp
    src/modules/arcade/ArcadeBackend.cpp
    src/modules/arcade/ArcadePictures.cpp
    src/modules/arcade/LanFiles.cpp
    src/modules/arcade/LanRooms.cpp
    src/modules/arcade/Mame.cpp
    src/modules/arcade/OwnMode.cpp
    src/modules/arcade/Libretro.cpp
    src/modules/arcade/FbneoInstaller.cpp
    src/modules/arcade/GameSystem.cpp
    src/modules/arcade/PadHold.cpp
    src/modules/arcade/ProgramInstaller.cpp
    src/modules/arcade/Recomp.cpp
    src/modules/arcade/RecompNet.cpp
    src/modules/arcade/RetroAchievements.cpp
    src/modules/arcade/RetroAchievementsAccount.cpp
    src/modules/arcade/ArcadeDb.cpp
    src/modules/arcade/RomCheck.cpp
    src/modules/highscores/HighScoresBackend.cpp
    src/modules/highscores/ScoreTable.cpp
    src/modules/web_player/WebPlayerBackend.cpp
    src/modules/web_player/CageKeys.cpp
    src/modules/web_player/WidevineCdm.cpp
    src/modules/web_player/TmdbCatalog.cpp
    src/player/MpvController.cpp
    src/player/EmbeddedMpv.cpp
    src/player/VideoSurface.cpp
    src/player/VhsNoise.cpp
    src/fx/ArtPixelItem.cpp
    src/fx/SelectorFx.cpp
    src/util/YtDlpLocator.cpp
    src/util/MpvLocator.cpp
    src/util/SevenZip.cpp
    src/util/TarGz.cpp
    src/util/GzFile.cpp
    src/util/ZipFiles.cpp
    src/util/ExecPath.cpp
    src/util/DisplayHandoff.cpp
    src/util/OsdIconProvider.cpp
    src/util/OsdSkinProvider.cpp
    src/util/FontconfigOverride.cpp
    src/util/Diagnostics.cpp
    src/util/LogFile.cpp
    src/util/TermSignals.cpp
    src/util/SetupFile.cpp
    src/util/SetupExport.cpp
    src/util/SetupExporter.cpp
    src/input/InputManager.cpp
    src/input/ControllerProfile.cpp
    src/input/IdleTracker.cpp
    src/input/JammaPins.cpp
    src/update/UpdateManager.cpp
    src/update/QmlWarmUp.cpp
    src/boot/BootProgress.cpp
    src/display/DisplayOutput.cpp
    src/audio/AudioOutput.cpp
    src/audio/MenuMusic.cpp
    src/audio/BackgroundMpv.cpp
    src/bluetooth/BluetoothManager.cpp
    src/wifi/WifiManager.cpp
    src/system/SystemInfo.cpp
    src/system/SystemSettings.cpp
    src/system/DiskInstall.cpp
    src/system/NvidiaDriver.cpp
    src/util/RootRequest.cpp
    src/util/RecompSdl.cpp
    src/modetest/ModeLine.cpp
    src/modetest/GameMode.cpp
    $<$<BOOL:${APPLE}>:src/util/MacosUtils.mm>
)

target_compile_definitions(osdos PRIVATE APP_VERSION="${APP_VERSION}" APP_BUILD="${APP_BUILD}")
# No qDebug() lines in an optimised build (Release, and RelWithDebInfo with
# its debug symbols), to spare the Pi's CPU and card the noise.
target_compile_definitions(osdos PRIVATE $<$<CONFIG:Release,RelWithDebInfo>:QT_NO_DEBUG_OUTPUT>)
# The engines' versions every machine plays with (scripts/engines.env).
include(cmake/engines.cmake)
osdos_engine_definitions(osdos)

# MSVC: the standard's C++ (Qt 6 asks for both flags), sources in UTF-8, and
# windows.h without its min/max macros and the rarely needed parts. SDL's header
# renames main() to SDL_main on Windows, for its own SDL2main library to call
# from a WinMain of its own; the app keeps its main (SDL_MAIN_HANDLED) and
# tells SDL so before SDL_Init (InputManager).
if(MSVC)
    target_compile_options(osdos PRIVATE /permissive- /Zc:__cplusplus /utf-8)
    target_compile_definitions(osdos PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS SDL_MAIN_HANDLED)
endif()

# Windows: a windowed program (the GUI subsystem), which no console opens
# with. Qt's entry point gives it the WinMain that calls main(); what it logs
# goes to osdos.log in the data folder, and to the console it was started
# from, if any (util/LogFile). Programs it starts (MAME, yt-dlp) open no
# console of their own either: Qt starts them without one when the app has
# none.
if(WIN32)
    set_target_properties(osdos PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

# Windows: osdos.exe's icon, packaging/windows/osdos.ico, as its IDI_ICON1
# resource. Explorer shows it, and Qt gives it to the app's windows (title
# bar, taskbar): it takes the executable's IDI_ICON1 for them. The resource
# script names the icon by its full path, for the resource compiler to find
# it from the build folder, and is compiled again when the icon changes.
if(WIN32)
    set(OSDOS_ICON "${CMAKE_SOURCE_DIR}/packaging/windows/osdos.ico")
    file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/osdos.rc"
        CONTENT "IDI_ICON1 ICON \"@OSDOS_ICON@\"\n" @ONLY)
    target_sources(osdos PRIVATE "${CMAKE_BINARY_DIR}/osdos.rc")
    set_source_files_properties("${CMAKE_BINARY_DIR}/osdos.rc" PROPERTIES OBJECT_DEPENDS "${OSDOS_ICON}")
endif()

# The app's own functions in its dynamic symbol table (-rdynamic), so that
# a crash or a stall report's backtrace names them (util/Diagnostics).
if(UNIX AND NOT APPLE)
    set_target_properties(osdos PROPERTIES ENABLE_EXPORTS ON)
endif()

target_link_libraries(osdos PRIVATE
    Qt6::Core
    Qt6::Concurrent
    Qt6::Gui
    Qt6::Quick
    Qt6::Qml
    Qt6::Network
    Qt6::Svg
    OpenSSL::Crypto
    SDL2::SDL2
    $<$<BOOL:${OSDOS_LINUX}>:${Libdrm_LIBRARIES}>
)

if(APPLE)
    target_link_libraries(osdos PRIVATE "-framework AppKit")
endif()

# Windows: the IP Helper API, whose tables of TCP connections a LAN game's
# host reads its joiners' connections from (LanRooms, GetExtendedTcpTable).
if(WIN32)
    target_link_libraries(osdos PRIVATE iphlpapi)
endif()

if(PCSC_FOUND)
    target_compile_definitions(osdos PRIVATE OSDOS_NFC_PCSC_AVAILABLE=1)
    if(APPLE)
        target_link_libraries(osdos PRIVATE ${PCSC_LIBRARIES})
    else()
        target_link_libraries(osdos PRIVATE PkgConfig::PCSC)
    endif()
endif()

if(OSDOS_LINUX)
    target_include_directories(osdos PRIVATE ${Libdrm_INCLUDE_DIRS})
endif()

# libmpv's headers, for Transparent Background: video played inside the app's
# own window (src/player/EmbeddedMpv). Optional, and only the headers: libmpv
# itself is opened at run time, so the app still runs where it isn't installed
# (libmpv-dev on Debian / Raspberry Pi OS; Homebrew's mpv on macOS).
if(NOT PKG_CONFIG_FOUND)
    find_package(PkgConfig QUIET)
endif()
if(PKG_CONFIG_FOUND)
    pkg_check_modules(MPV QUIET mpv)
endif()
if(MPV_FOUND)
    target_compile_definitions(osdos PRIVATE OSDOS_EMBEDDED_MPV=1)
    # client.h and render.h need nothing of the dependencies pkg-config lists.
    target_include_directories(osdos PRIVATE ${MPV_INCLUDEDIR})
else()
    message(STATUS "libmpv headers not found — Transparent Background will be unavailable")
endif()

# Qt Shader Tools compiles the menus' effects (shaders/: the screen and text
# effects, the backgrounds, the ripple between windows) into the binary, for
# every graphics API Qt draws with: OpenGL (ES on the Pi), Metal, Direct3D.
# Optional: without it the app builds and runs, those effects left out
# (qt6-shadertools-dev on Debian / Raspberry Pi OS; Qt Shader Tools in Qt's
# installer). The selector's effects and the cube need none of it.
find_package(Qt6 QUIET COMPONENTS ShaderTools)
if(Qt6ShaderTools_FOUND)
    qt_add_shaders(osdos "osdos_shaders"
        PREFIX "/"
        FILES
            shaders/effects.frag
            shaders/bg-matrix.frag
            shaders/bg-fire.frag
            shaders/bg-stars.frag
            shaders/bg-snow.frag
            shaders/bg-flag.frag
            shaders/bg-plasma.frag
            shaders/bg-road.frag
            shaders/bg-honeycomb.frag
            shaders/bg-phosphor.frag
            shaders/bg-cubes.frag
            shaders/bg-stardust.frag
            shaders/bg-aurora.frag
            shaders/bg-clouds.frag
            shaders/bg-cloud-flight.frag
            shaders/bg-cloud-tower.frag
            shaders/bg-sea.frag
            shaders/bg-data-city.frag
            shaders/demo-bars.frag
            shaders/demo-logo.frag
            shaders/demo-solids.frag
            shaders/ripple.frag
            shaders/flames.frag
            shaders/glitch.frag
            shaders/wave.frag
            shaders/drop.frag)
else()
    message(STATUS "Qt Shader Tools not found — the shader effects will be unavailable")
endif()

# BlueZ and NetworkManager over D-Bus for Settings → Network → Bluetooth and Wi-Fi
# (src/bluetooth, src/wifi). Linux only: a Mac, a PC or a BSD pairs devices and
# joins networks in its own settings. Without Qt D-Bus the rows are left out.
# Asked inside the Linux test: where Qt Gui is built with D-Bus (the BSDs'
# packages too), finding Gui above has already found Qt D-Bus.
if(OSDOS_LINUX)
    find_package(Qt6 QUIET COMPONENTS DBus)
    if(Qt6DBus_FOUND)
        target_sources(osdos PRIVATE src/bluetooth/BluetoothAgent.cpp)
        target_compile_definitions(osdos PRIVATE OSDOS_BLUETOOTH=1 OSDOS_WIFI=1)
        target_link_libraries(osdos PRIVATE Qt6::DBus)
    else()
        message(STATUS "Qt D-Bus not found — Settings → Network → Bluetooth and Wi-Fi will be unavailable")
    endif()
endif()

# openhi2txt, for the High Scores module's tables (src/modules/highscores): it
# reads MAME's high score files through hi2txt's game definitions, a zip it
# opens with minizip. Optional: without minizip the module is there but says
# its tables were left out. The Arcade module unpacks the FinalBurn Neo core it
# downloads with minizip too (OSDOS_MINIZIP), and the recomp engines' releases, a
# zip for Windows and macOS (src/util/ZipFiles) and a .tar.gz for Linux, which
# zlib, minizip's own, inflates (src/util/TarGz).
include(cmake/openhi2txt.cmake)
if(OPENHI2TXT_FOUND)
    target_compile_definitions(osdos PRIVATE OSDOS_HIGH_SCORES=1 OSDOS_MINIZIP=1)
    target_include_directories(osdos PRIVATE ${MINIZIP_INCLUDE_DIR})
    target_link_libraries(osdos PRIVATE openhi2txt::openhi2txt ${MINIZIP_LIBRARY} ZLIB::ZLIB)
else()
    message(STATUS "minizip not found — High Scores will show no tables")
endif()

# The LZMA SDK's 7z decoder (thirdparty/lzma), built in: the Arcade module
# unpacks the RetroArch for Windows it downloads with it (src/util/SevenZip).
include(cmake/lzma.cmake)
target_link_libraries(osdos PRIVATE osdos_lzma)

# Project Nayuki's QR Code generator (thirdparty/qrcodegen), built in: Settings
# → System → Export to OSD/OS Setup draws its codes with it
# (src/util/SetupExport). The page's own rows (site/setup/schema-extra.json)
# go in with it, for the export to keep to the settings the page's form has.
include(cmake/qrcodegen.cmake)
target_link_libraries(osdos PRIVATE osdos_qrcodegen)
qt_add_resources(osdos "setup_schema" PREFIX "/setup" BASE "site/setup" FILES "site/setup/schema-extra.json")
# The display presets' names, codes and boards (src/display/DisplayOutput),
# as the image's setup helper and the website read them too.
qt_add_resources(osdos "display_presets" PREFIX "/display" BASE "os/stage-osdos/03-boot/files"
                 FILES "os/stage-osdos/03-boot/files/display-presets.json")

target_include_directories(osdos PRIVATE
    src
)

# osdos-jamma: a Raspberry Pi to JAMMA board's controls (two MCP23017s on I2C)
# as two gamepads, through uinput (src/jamma). Linux only, and no Qt: the OS
# image runs it as a service of its own, from the app's folder.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(osdos-jamma src/jamma/main.cpp src/jamma/JammaPanel.cpp)
    set_target_properties(osdos-jamma PROPERTIES AUTOMOC OFF)
endif()

# osdos-modetest: shows video modes made for single games on a Pi's DPI output
# (a JAMMA or SCART RGB board), one after another, and puts back the mode it
# found (src/modetest; docs/TODO-display-modes.md says what for). Linux only,
# and no Qt: libdrm alone. Run by hand, from a terminal with the app stopped.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(osdos-modetest src/modetest/main.cpp src/modetest/ModeLine.cpp src/modetest/GameMode.cpp)
    set_target_properties(osdos-modetest PROPERTIES AUTOMOC OFF)
    target_include_directories(osdos-modetest PRIVATE ${Libdrm_INCLUDE_DIRS})
    target_link_libraries(osdos-modetest PRIVATE ${Libdrm_LIBRARIES})
endif()

# osdos_signin_libretro: a libretro core that plays nothing, for RetroArch to
# sign in to RetroAchievements with as the account is typed in
# (libretro::SignIn), beside the app, which finds it there. Where the app
# plays in the system's RetroArch, Linux and the BSDs: elsewhere the sign-in
# waits for the next game, as before.
if(CMAKE_SYSTEM_NAME MATCHES "^(Linux|FreeBSD|OpenBSD)$")
    enable_language(C)
    add_library(osdos_signin_libretro MODULE src/modules/arcade/signin/osdos_signin_libretro.c)
    set_target_properties(osdos_signin_libretro PROPERTIES
        PREFIX ""
        C_VISIBILITY_PRESET hidden
        AUTOMOC OFF
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()

# osdos_keepmode: preloaded into an emulator started on a game's own video
# mode (Settings → Arcade → Emulator Video → Game's Own Mode), it shows the
# emulator each connector as listing the one mode its CRTC is on, so that it
# keeps the mode OSD/OS set (src/modetest/KeepMode.c says what SDL2 and
# RetroArch do otherwise). Beside the app, which finds it there, and
# osdos-modetest, which preloads it into its --run's command. Linux only, as
# the hand-off of the screen is, and no Qt.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    enable_language(C)
    add_library(osdos_keepmode MODULE src/modetest/KeepMode.c)
    set_target_properties(osdos_keepmode PROPERTIES
        PREFIX ""
        C_VISIBILITY_PRESET hidden
        AUTOMOC OFF
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    target_include_directories(osdos_keepmode PRIVATE ${Libdrm_INCLUDE_DIRS})
    target_link_libraries(osdos_keepmode PRIVATE ${CMAKE_DL_LIBS})
endif()

# ── macOS bundle metadata ──────────────────────────────────────────────────────
set_target_properties(osdos PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_BUNDLE_NAME "OSD-OS"
    MACOSX_BUNDLE_BUNDLE_VERSION "${APP_BUNDLE_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${APP_BUNDLE_VERSION}"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.osdos.app"
    MACOSX_BUNDLE_ICON_FILE "packaging/macos/osd-os"
    INSTALL_RPATH_USE_LINK_PATH TRUE
)

# ── Dev bundle symlink (macOS only, non-CI) ───────────────────────────────────
# Makes double-clicking build/osdos.app work during development by symlinking
# Contents/Resources → repo root so resolveAppRoot() finds the QML files.
# Skipped in CI (ENV{CI} is set by GitHub Actions) because cmake --install
# populates Resources with real files — a symlink in the build tree would be
# packaged into the DMG pointing to a CI path that doesn't exist on end-user Macs.
if(APPLE AND NOT DEFINED ENV{CI})
    add_custom_command(TARGET osdos POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E remove -f
            "$<TARGET_BUNDLE_CONTENT_DIR:osdos>/Resources"
        COMMAND ${CMAKE_COMMAND} -E create_symlink
            "${CMAKE_SOURCE_DIR}"
            "$<TARGET_BUNDLE_CONTENT_DIR:osdos>/Resources"
        COMMENT "Symlinking repo root as bundle Resources (dev build)"
    )
endif()

# ── Install rules ──────────────────────────────────────────────────────────────
if(APPLE)
    install(TARGETS osdos BUNDLE DESTINATION . COMPONENT Runtime)

    # Use a hardcoded relative path — $<TARGET_BUNDLE_CONTENT_DIR> resolves to
    # the build tree, not the install prefix, inside install() rules.
    # LICENSE goes with every copy, as the GPL asks; Settings → System → About shows it.
    install(FILES "${CMAKE_SOURCE_DIR}/Main.qml" "${CMAKE_SOURCE_DIR}/LICENSE"
        DESTINATION "osdos.app/Contents/Resources"
        COMPONENT Runtime)

    install(DIRECTORY
        "${CMAKE_SOURCE_DIR}/views"
        "${CMAKE_SOURCE_DIR}/modules"
        "${CMAKE_SOURCE_DIR}/assets"
        DESTINATION "osdos.app/Contents/Resources"
        COMPONENT Runtime)
    # Of scripts/, what the app runs: mpv's Lua scripts, and the web player's
    # browser launcher and on-screen keyboard; not the build and release
    # tooling beside them.
    install(DIRECTORY "${CMAKE_SOURCE_DIR}/scripts"
        DESTINATION "osdos.app/Contents/Resources"
        COMPONENT Runtime
        FILES_MATCHING PATTERN "*.lua" PATTERN "web-player.sh" PATTERN "web-keyboard.js" PATTERN "web-title.js" PATTERN "web-leave.js")

    # Icon lives under packaging/macos (not assets/) so it ships alongside the
    # other macOS packaging inputs; installed at the same relative path so it
    # keeps matching MACOSX_BUNDLE_ICON_FILE above.
    install(DIRECTORY
        "${CMAKE_SOURCE_DIR}/packaging/macos"
        DESTINATION "osdos.app/Contents/Resources/packaging"
        COMPONENT Runtime)

    # macdeployqt is NOT run here — it requires Qt frameworks to be present and
    # is environment-specific. Run it manually in CI after cmake --install.
else()
    # Where the app and its files go. On Windows one folder, osdos/, with
    # osdos.exe and the app's own files together, as a Windows program is
    # unpacked and run (windows.yml puts Qt and the libraries beside them):
    # the app takes the folder with Main.qml beside its binary as its
    # APP_ROOT (resolveAppRoot()). Elsewhere the FHS layout, bin/ and
    # share/osdos/, which it finds from bin/.
    if(WIN32)
        set(OSDOS_INSTALL_BINDIR "osdos")
        set(OSDOS_INSTALL_DATADIR "osdos")
    else()
        set(OSDOS_INSTALL_BINDIR "${CMAKE_INSTALL_BINDIR}")
        set(OSDOS_INSTALL_DATADIR "${CMAKE_INSTALL_DATADIR}/osdos")
    endif()

    install(TARGETS osdos
        RUNTIME DESTINATION "${OSDOS_INSTALL_BINDIR}"
        COMPONENT Runtime)
    if(TARGET osdos-jamma)
        install(TARGETS osdos-jamma
            RUNTIME DESTINATION "${OSDOS_INSTALL_BINDIR}"
            COMPONENT Runtime)
    endif()
    if(TARGET osdos-modetest)
        install(TARGETS osdos-modetest
            RUNTIME DESTINATION "${OSDOS_INSTALL_BINDIR}"
            COMPONENT Runtime)
    endif()
    if(TARGET osdos_signin_libretro)
        install(TARGETS osdos_signin_libretro
            LIBRARY DESTINATION "${OSDOS_INSTALL_BINDIR}"
            COMPONENT Runtime)
    endif()
    if(TARGET osdos_keepmode)
        install(TARGETS osdos_keepmode
            LIBRARY DESTINATION "${OSDOS_INSTALL_BINDIR}"
            COMPONENT Runtime)
    endif()

    # LICENSE goes with every copy, as the GPL asks; Settings → System → About shows it.
    install(FILES "${CMAKE_SOURCE_DIR}/Main.qml" "${CMAKE_SOURCE_DIR}/LICENSE"
        DESTINATION "${OSDOS_INSTALL_DATADIR}"
        COMPONENT Runtime)

    install(DIRECTORY
        "${CMAKE_SOURCE_DIR}/views"
        "${CMAKE_SOURCE_DIR}/modules"
        "${CMAKE_SOURCE_DIR}/assets"
        DESTINATION "${OSDOS_INSTALL_DATADIR}"
        COMPONENT Runtime)
    # Of scripts/, what the app runs: mpv's Lua scripts, the web player's
    # browser launcher and on-screen keyboard and, on the OSD/OS image, the
    # logs' copy to the card (Quit → Save Logs); not the build and release
    # tooling beside them.
    install(DIRECTORY "${CMAKE_SOURCE_DIR}/scripts"
        DESTINATION "${OSDOS_INSTALL_DATADIR}"
        COMPONENT Runtime
        FILES_MATCHING PATTERN "*.lua" PATTERN "web-player.sh" PATTERN "web-keyboard.js" PATTERN "web-title.js" PATTERN "web-leave.js" PATTERN "save-logs.sh")
    # The OSD/OS image's network settings for games and streams and its
    # inbound filter, which scripts/install.sh takes from this tarball
    # (checked against GitHub's digest) to set up Raspberry Pi OS as the
    # image has them, and its display presets, which it adds to a card that
    # has Display Output's. The app reads none of them.
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        file(GLOB OSDOS_DISPLAY_PRESETS CONFIGURE_DEPENDS
            "${CMAKE_SOURCE_DIR}/os/stage-osdos/03-boot/files/osdos-display-*.txt"
            "${CMAKE_SOURCE_DIR}/os/stage-osdos/03-boot/files/display-presets.json")
        install(FILES
            "${CMAKE_SOURCE_DIR}/os/stage-osdos/02-system/files/osdos-wifi-powersave.conf"
            "${CMAKE_SOURCE_DIR}/os/stage-osdos/02-system/files/osdos-netplay-priority.nft"
            "${CMAKE_SOURCE_DIR}/os/stage-osdos/02-system/files/osdos-netplay-priority.service"
            "${CMAKE_SOURCE_DIR}/os/stage-osdos/02-system/files/osdos-firewall.nft"
            "${CMAKE_SOURCE_DIR}/os/stage-osdos/02-system/files/osdos-firewall.service"
            "${CMAKE_SOURCE_DIR}/os/stage-osdos/02-system/files/osdos-firewall-networks"
            "${CMAKE_SOURCE_DIR}/os/stage-osdos/02-system/files/osdos-firewall-networks.service"
            "${CMAKE_SOURCE_DIR}/os/stage-osdos/06-youtube/files/osdos-yt-dlp.asc"
            ${OSDOS_DISPLAY_PRESETS}
            DESTINATION "${OSDOS_INSTALL_DATADIR}/system"
            COMPONENT Runtime)
    endif()
endif()
