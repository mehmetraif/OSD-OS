#pragma once
#include <QList>
#include <QPair>
#include <QProcessEnvironment>
#include <QString>

// OSD/OS's own SDL 3 for the recomp engines' games (CPS-2 Recomp's and
// Spelunkomp's, which have Linux arm64 releases): libSDL3.so.0 in the app's
// library folder (<prefix>/lib/osdos, /opt/osdos/lib/osdos on the image),
// built by scripts/build-sdl3.sh with KMS/DRM from the SDL release
// scripts/engines.env names (RECOMP_SDL_VERSION), in the Linux arm64 package.
//
// Each game's program has SDL linked into it, built without KMS/DRM, which
// finds no screen on a console without a desktop. Its SDL has SDL's dynamic
// API: started with SDL3_DYNAMIC_API naming another SDL 3 library, it makes
// every call through that library, if it is of its own version or newer (an
// older one it refuses, saying "Couldn't override SDL library", and plays on
// its own). With OSD/OS's, the game draws on the console's KMS/DRM, as MAME
// does, and reads the pads and keys from evdev.
namespace recompsdl {

// The library's file in the app's library folder.
inline constexpr char kLibraryFile[] = "libSDL3.so.0";

// The variables a recomp engine's game's program is started with, over the rest
// of its environment, on a console without a display server: SDL3_DYNAMIC_API
// naming libraryFolder's libSDL3.so.0 by its canonical path, and
// SDL_VIDEO_DRIVER=kmsdrm, when the file is there and neither WAYLAND_DISPLAY
// nor DISPLAY is set in `environment` (the app's own unless given; empty is
// not set). A variable `environment` sets already (a user's own SDL or
// driver) is left out, as the game has it from there. Nothing at all on a
// desktop, where the game's own SDL draws in its window; nothing without the
// file, or with a comma in its path (SDL reads SDL3_DYNAMIC_API as a list of
// libraries, by commas); nothing on a system other than Linux.
QList<QPair<QString, QString>> consoleEnvironment(
    const QString &libraryFolder,
    const QProcessEnvironment &environment = QProcessEnvironment::systemEnvironment());

// Where the Vulkan loader finds its drivers' manifests on Linux, the first
// before the rest.
QStringList vulkanDriverFolders();

// The Vulkan loader limited to one driver (a Pi's, Mesa's v3dv: "broadcom"):
// VK_DRIVER_FILES, and VK_ICD_FILENAMES, its name before the loader's
// 1.3.207, naming each <stem>_icd*.json in `folders` by its path, joined by
// ':' (a name found in an earlier folder only from there). Otherwise the
// loader opens every driver it has a manifest of as a game's Vulkan starts,
// each with the libraries it needs (lavapipe's and others' LLVM, a hundred
// megabytes read from the card at a first game), while the screen is black.
// Nothing where no manifest of the driver is there, or where `environment`
// names the drivers already (a user's own VK_DRIVER_FILES or
// VK_ICD_FILENAMES, which the game has from there).
QList<QPair<QString, QString>> vulkanDriverEnvironment(
    const QString &stem, const QStringList &folders = vulkanDriverFolders(),
    const QProcessEnvironment &environment = QProcessEnvironment::systemEnvironment());

// SDL 3's hints that turn off the HIDAPI drivers it has and SDL 2 (2.26 to
// 2.32, OSD/OS's own) lacks or keeps off: 8BitDo's, Flydigi's, GIP's (wired
// pads that speak that protocol, more kinds of them than SDL 2's own driver
// for such pads takes), Logitech's wheels',
// SInput's, ZUIKI's, HORI's Steam pad's and the Switch 2's, and the Steam
// Controller's, which SDL 2 leaves off by default where SDL 3 has it on.
// A pad that one of them drives has another SDL GUID in SDL 3 (driver byte
// 'h', and a checksum of its maker's and its product's names) than the one
// OSD/OS's SDL 2 gives it through the system's driver, so the GUID OSD/OS
// writes for its player in a recomp engine's settings ([controllers])
// wouldn't match it, and the program would seat it as a pad not listed.
// Turned off, SDL 3 reads such a pad through the system's driver as SDL 2
// does, by the same GUID.
QStringList padDriverHints();

// The variables a recomp engine's game's program is started with, over the
// rest of its environment, so that its SDL 3 finds the pads as OSD/OS does:
// each of padDriverHints() = 0, on every system, but one `environment` sets
// already (a user's own, which the game has from there). SDL 3 reads a hint
// from the environment over what the program itself sets.
QList<QPair<QString, QString>> padDriverEnvironment(
    const QProcessEnvironment &environment = QProcessEnvironment::systemEnvironment());

} // namespace recompsdl
