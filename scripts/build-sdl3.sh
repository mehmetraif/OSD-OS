#!/usr/bin/env bash
# SDL 3 for the recomp engines' games in OSD/OS's Linux arm64 package (the OSD/OS
# image, and a Raspberry Pi OS it is installed on): libSDL3.so.0, built from
# SDL's own release of the version scripts/engines.env names
# (RECOMP_SDL_VERSION), with KMS/DRM. Nothing of the games is built here or
# shipped: the Arcade downloads their programs from their own release.
#
#   scripts/build-sdl3.sh <work folder> <folder for the library> <file for the licences>
#
# Each game's program has SDL linked into it, built without KMS/DRM, so on a
# console without a desktop it finds no screen to draw on. Its SDL has SDL's
# dynamic API in it, though: started with SDL3_DYNAMIC_API naming another
# SDL 3 library, it makes every SDL call through that library instead of its
# own (src/util/RecompSdl.h says when OSD/OS starts a game so). SDL takes a
# library of its own version or a newer one, and refuses an older one with a
# message, then plays on its own SDL: so this is the version the games'
# release is built with, or a newer one, never an older one.
#
# The work folder gets SDL's source archive, downloaded from SDL's release on
# GitHub unless it is there already, checked against RECOMP_SDL_SHA256 before
# anything of it is unpacked; then the source, the build and an install
# staged there, each made afresh. The library is that version, unchanged, with:
# - KMS/DRM (libdrm, GBM and EGL), OpenGL ES, and Vulkan, whose surface on a
#   console is VK_KHR_display's; SDL_GPU over Vulkan, which the games draw
#   with, and SDL's renderer over OpenGL ES, which they fall back to;
# - input from evdev, found through udev, so that pads, keyboards and a
#   remote's keys reach the game without a display server;
# - ALSA and PipeWire for the sound (PulseAudio too where its headers are);
# - X11 and Wayland as SDL builds them by default, where their development
#   packages are present.
# CMake is asked for each by name, and the build stops after it when one is
# missing (SDL itself would build without it). SDL loads each of those
# libraries when it first needs it, but for KMS/DRM's: libdrm and GBM are
# linked in, so that the library reaches them through the dynamic linker,
# where osdos_keepmode.so (src/modetest/KeepMode.c), preloaded into a game
# OSD/OS has set its own mode for, comes between and shows SDL that mode as
# the connector's only one (the game's own SDL opens this library with
# dlopen(), RTLD_LOCAL, through its dynamic API: the preload then finds
# libdrm as the one already loaded). Opened by SDL itself, libdrm would
# answer SDL directly, with the connector's own list, and SDL would set the
# preferred mode of it at the game's first frame. So the library needs the C
# library's, libdrm's and GBM's at start, and the build is held to that list.
#
# The licences file is SDL's (the zlib License), then those of the code built
# into it from its source under licences of their own.
set -euo pipefail

usage="usage: build-sdl3.sh <work folder> <folder for the library> <file for the licences>"
work=${1:?$usage}
out=${2:?$usage}
licenses=${3:?$usage}
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source-path=SCRIPTDIR source=engines.env
. "$here/engines.env"
version=${RECOMP_SDL_VERSION:?scripts/engines.env names no RECOMP_SDL_VERSION}
sha256=${RECOMP_SDL_SHA256:?scripts/engines.env names no RECOMP_SDL_SHA256}
case "$sha256" in
    *[!0-9a-f]*) echo "RECOMP_SDL_SHA256 is not a SHA-256 in lower-case hexadecimal" >&2; exit 1 ;;
esac
[ "${#sha256}" -eq 64 ] || { echo "RECOMP_SDL_SHA256 is not a SHA-256 in lower-case hexadecimal" >&2; exit 1; }

jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)
generator=()
if command -v ninja > /dev/null; then
    generator=(-G Ninja)
fi

mkdir -p "$work" "$out" "$(dirname "$licenses")"
work=$(cd "$work" && pwd)
out=$(cd "$out" && pwd)
licenses=$(cd "$(dirname "$licenses")" && pwd)/$(basename "$licenses")

# SDL's own archive of the release, as SDL publishes it (the one the games'
# release builds from), checked before it is unpacked; a download that isn't
# it is not kept.
archive=$work/SDL3-$version.tar.gz
named() {  # file
    if ! echo "$sha256  $1" | sha256sum -c --status -; then
        echo "SDL3-$version.tar.gz is not the archive scripts/engines.env names (RECOMP_SDL_SHA256): $(sha256sum "$1" | cut -d' ' -f1)" >&2
        return 1
    fi
}
if [ ! -s "$archive" ]; then
    curl -fsSL --retry 3 -o "$archive.part" \
        "https://github.com/libsdl-org/SDL/releases/download/release-$version/SDL3-$version.tar.gz"
    named "$archive.part" || { rm -f "$archive.part"; exit 1; }
    mv "$archive.part" "$archive"
fi
named "$archive" || exit 1
src=$work/SDL3-$version
build=$work/build
stage=$work/stage
rm -rf "$src" "$build" "$stage"
tar -xzf "$archive" -C "$work"
[ -f "$src/CMakeLists.txt" ] || { echo "SDL3-$version.tar.gz has no SDL3-$version/CMakeLists.txt" >&2; exit 1; }

cmake -S "$src" -B "$build" "${generator[@]}" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR=lib \
    -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
    -DSDL_DEPS_SHARED=ON -DSDL_RPATH=OFF \
    -DSDL_KMSDRM=ON -DSDL_KMSDRM_SHARED=OFF -DSDL_OPENGLES=ON -DSDL_VULKAN=ON -DSDL_GPU=ON \
    -DSDL_RENDER_VULKAN=ON -DSDL_RENDER_GPU=ON \
    -DSDL_LIBUDEV=ON -DSDL_HIDAPI=ON \
    -DSDL_ALSA=ON -DSDL_PIPEWIRE=ON

# What was asked for by name, as CMake found it: each must be in SDL's
# configuration, or the library would come without it.
config=$(find "$build" -path '*build_config/SDL_build_config.h' -print -quit)
[ -n "$config" ] || { echo "SDL's configuration (SDL_build_config.h) is not in $build" >&2; exit 1; }
missing=""
for feature in SDL_VIDEO_DRIVER_KMSDRM SDL_VIDEO_OPENGL_EGL SDL_VIDEO_OPENGL_ES2 SDL_VIDEO_VULKAN \
    SDL_GPU_VULKAN SDL_VIDEO_RENDER_OGL_ES2 SDL_VIDEO_RENDER_VULKAN SDL_VIDEO_RENDER_GPU \
    SDL_INPUT_LINUXEV SDL_JOYSTICK_LINUX SDL_JOYSTICK_HIDAPI HAVE_LIBUDEV_H \
    SDL_AUDIO_DRIVER_ALSA SDL_AUDIO_DRIVER_PIPEWIRE SDL_LOADSO_DLOPEN; do
    grep -q "^#define $feature " "$config" || missing="$missing $feature"
done
if [ -n "$missing" ]; then
    echo "SDL was configured without:$missing (their development packages: libdrm-dev libgbm-dev libegl-dev libgles-dev libudev-dev libasound2-dev libpipewire-0.3-dev)" >&2
    exit 1
fi
# Each library SDL opens by itself is named by its SONAME, as the system it
# runs on has it (not a static archive, which a development package without
# its shared library leaves CMake to find).
unloadable=$(sed -n 's/^#define \(SDL_[A-Z0-9_]*_DYNAMIC[A-Z0-9_]*\) "\(.*\)"$/\1 \2/p' "$config" | grep -v ' lib[^ /]*\.so\.[0-9][0-9.]*$' || true)
if [ -n "$unloadable" ]; then
    echo "SDL would open libraries by names that are not a shared library's: ${unloadable//$'\n'/, }" >&2
    exit 1
fi

cmake --build "$build" --parallel "$jobs"
DESTDIR="$stage" cmake --install "$build" > /dev/null

# The library by its SONAME, the file the games' SDL opens (the link's target,
# not the link).
built=$stage/usr/lib/libSDL3.so.0
[ -f "$built" ] || { echo "the install has no lib/libSDL3.so.0" >&2; exit 1; }
cp -L "$built" "$out/libSDL3.so.0.part"
strip --strip-unneeded "$out/libSDL3.so.0.part"
mv "$out/libSDL3.so.0.part" "$out/libSDL3.so.0"
library=$out/libSDL3.so.0

# It is SDL 3's library, under its SONAME, and the games' SDL can take it:
# the dynamic API's entry, which SDL looks the library up by, is exported.
soname=$(readelf -d "$library" | sed -n 's/.*(SONAME).*\[\(.*\)\]/\1/p')
[ "$soname" = libSDL3.so.0 ] || { echo "the library built is $soname, not libSDL3.so.0" >&2; exit 1; }
if ! readelf -W --dyn-syms "$library" | awk '$4 == "FUNC" && $7 != "UND" && $8 ~ /^SDL_DYNAPI_entry(@|$)/ { found = 1 } END { exit !found }'; then
    echo "the library built does not export SDL_DYNAPI_entry: the games' SDL can't take it" >&2
    exit 1
fi
if ! grep -a -q -F "VK_KHR_display" "$library"; then
    echo "the library built has no VK_KHR_display: no Vulkan surface on a console" >&2
    exit 1
fi

# Opened as the games' SDL opens it (dlopen by its path, then its dynamic
# API's entry), it says its version and the drivers it has: KMS/DRM among the
# video drivers, Vulkan among SDL_GPU's, OpenGL ES and Vulkan among the
# renderer's, ALSA and PipeWire among the sound's.
check=$work/check
mkdir -p "$check"
cat > "$check/drivers.c" << 'EOF'
#include <dlfcn.h>
#include <stdio.h>

typedef int (*count_fn)(void);
typedef const char *(*name_fn)(int);

static void *need(void *library, const char *name) {
    void *symbol = dlsym(library, name);
    if (!symbol) {
        fprintf(stderr, "the library has no %s\n", name);
    }
    return symbol;
}

static int list(void *library, const char *what, const char *count, const char *name) {
    count_fn n = (count_fn)need(library, count);
    name_fn get = (name_fn)need(library, name);
    if (!n || !get) {
        return 1;
    }
    printf("%s:", what);
    for (int i = 0; i < n(); i++) {
        printf(" %s", get(i));
    }
    printf("\n");
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: drivers <libSDL3.so.0>\n");
        return 2;
    }
    void *library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        fprintf(stderr, "%s\n", dlerror());
        return 1;
    }
    if (!need(library, "SDL_DYNAPI_entry")) {
        return 1;
    }
    int (*version)(void) = (int (*)(void))need(library, "SDL_GetVersion");
    const char *(*revision)(void) = (const char *(*)(void))need(library, "SDL_GetRevision");
    if (!version || !revision) {
        return 1;
    }
    const int v = version();
    printf("version: %d.%d.%d\n", v / 1000000, v / 1000 % 1000, v % 1000);
    printf("revision: %s\n", revision());
    return list(library, "video", "SDL_GetNumVideoDrivers", "SDL_GetVideoDriver") |
           list(library, "render", "SDL_GetNumRenderDrivers", "SDL_GetRenderDriver") |
           list(library, "gpu", "SDL_GetNumGPUDrivers", "SDL_GetGPUDriver") |
           list(library, "audio", "SDL_GetNumAudioDrivers", "SDL_GetAudioDriver");
}
EOF
"${CC:-cc}" -O1 -o "$check/drivers" "$check/drivers.c" -ldl
said=$(env -u SDL3_DYNAMIC_API "$check/drivers" "$library")
echo "$said"
has() {  # what, driver
    grep "^$1:" <<< "$said" | tr ' ' '\n' | grep -qx "$2"
}
grep -qx "version: $version" <<< "$said" || { echo "the library built does not say it is SDL $version" >&2; exit 1; }
grep -q "^revision: SDL-release-$version-" <<< "$said" || { echo "the library built is not SDL's release-$version" >&2; exit 1; }
for wanted in video:kmsdrm video:offscreen gpu:vulkan render:opengles2 render:vulkan render:gpu \
    audio:alsa audio:pipewire; do
    has "${wanted%%:*}" "${wanted#*:}" || { echo "the library built has no ${wanted#*:} among its ${wanted%%:*} drivers" >&2; exit 1; }
done

# The libraries it needs at start: the C library's, libdrm's and GBM's (for
# the keep-mode library, above), whose names are the same on the runner
# (Ubuntu) and the image (Debian), which has both with Mesa. The rest SDL
# opens itself when a driver needs it (libEGL, libvulkan, libudev,
# libasound, PipeWire's, X11's, Wayland's...).
allowed=" ld-linux-aarch64.so.1 ld-linux-x86-64.so.2 ld-linux-armhf.so.3 libc.so.6 libm.so.6
 libdl.so.2 libpthread.so.0 librt.so.1 libdrm.so.2 libgbm.so.1 "
other=""
for needed in $(readelf -d "$library" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'); do
    case "$allowed" in
        *" $needed "* | *" $needed"$'\n'*) ;;
        *) other="$other $needed" ;;
    esac
done
if [ -n "$other" ]; then
    echo "the library built needs libraries at start that a system without them couldn't load it on:$other" >&2
    exit 1
fi
glibc=$(objdump -T "$library" | grep -o 'GLIBC_[0-9.]*' | sort -t. -k1,1 -k2,2n -k3,3n -u | tail -n1)

# SDL's licence, then those of the code built in from its source with a
# licence of its own: HIDAPI (under the BSD-style licence, of the three it
# offers) and yuv2rgb.
{
    echo "SDL $version (Simple DirectMedia Layer), https://libsdl.org, built by OSD/OS"
    echo "(scripts/build-sdl3.sh) unchanged from SDL's release archive"
    echo "https://github.com/libsdl-org/SDL/releases/download/release-$version/SDL3-$version.tar.gz"
    echo "(SHA-256 $sha256), with KMS/DRM, for the recomp engines' games."
    echo
    echo "SDL is under the zlib License, which follows. Code built into it from its"
    echo "source under licences of its own comes after it."
    echo
    echo "================================================================================"
    echo "SDL"
    echo "================================================================================"
    echo
    cat "$src/LICENSE.txt"
    echo
    echo "================================================================================"
    echo "HIDAPI (src/hidapi in SDL's source), under its BSD-style licence"
    echo "================================================================================"
    echo
    cat "$src/src/hidapi/LICENSE-bsd.txt"
    echo
    echo "================================================================================"
    echo "yuv2rgb (src/video/yuv2rgb in SDL's source)"
    echo "================================================================================"
    echo
    cat "$src/src/video/yuv2rgb/LICENSE"
    echo
    echo "================================================================================"
    echo "Built in too, with their notices in their own files in SDL's source: the"
    echo "Khronos headers (src/video/khronos) and the Wayland protocols"
    echo "(wayland-protocols)."
    echo "================================================================================"
} > "$licenses"

echo "SDL $version with KMS/DRM: $(( $(wc -c < "$library") / 1024 )) KB, ${glibc:-no glibc symbol} at most"
