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

} // namespace recompsdl
