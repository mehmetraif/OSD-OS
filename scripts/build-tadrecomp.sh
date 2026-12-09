#!/usr/bin/env bash
# TAD reComp's libretro core, built from the commit scripts/engines.env names
# (TADRECOMP_COMMIT), for every package of OSD/OS, as FinalBurn Neo's cores
# are (.github/actions/tadrecomp-core, and scripts/bsd-ci.sh for FreeBSD's
# and OpenBSD's):
#
#   scripts/build-tadrecomp.sh download
#   scripts/build-tadrecomp.sh build <folder for the core> <file for the licence>
#
# TAD reComp (github.com/mehmetraif/TAD-Corporation-Games-reComp,
# GPL-3.0-or-later) plays TAD Corporation's arcade boards (Blood Bros.,
# Cabal, Toki and Exzisus) in native C++ from the user's own dumps: its
# source holds no game's code, ROM data or graphics. Its libretro core is
# what RetroArch plays them with, on one machine and over the network.
#
# download fetches the commit's source (GitHub's archive of it) into
# tadrecomp-src.tar.gz in the current folder. build unpacks it into
# tadrecomp-src, without its top folder, removes the archive, and builds the
# core alone in tadrecomp-build with CMake (Ninja where there is one) and the
# system's C and C++ compilers: the target tadrecomp_libretro, without the
# SDL 3 frontend, the editor or the tests, so the build downloads nothing,
# and without code generated from anyone's dumps (TADRECOMP_RECOMP_DIR
# empty). It then copies the core, stripped, and the licence where it is
# told, and removes both folders. The two are apart because a BSD's virtual
# machine builds the core from the archive its host downloaded, and Windows
# builds it in MSYS2's shell.
#
# Nothing of TAD reComp's source is changed. The core names itself
# TAD reComp, and its version is the project's with the commit after it
# ("0.1.0 (500de21)"), set from outside the source: CMake includes a file of
# the build's own right after the project's project() call
# (CMAKE_PROJECT_TADreComp_INCLUDE), which adds the commit to
# PROJECT_VERSION. RetroArch's netplay matches machines by their core's name
# and version, so builds of two commits must not pass for one another, which
# is why FinalBurn Neo's version carries its commit too. The build checks
# that the core carries that version. As FinalBurn Neo's cores are, it is
# compiled with -ffp-contract=off from the environment (CFLAGS, CXXFLAGS), so
# that no compiler fuses a multiplication and an addition into one
# instruction (GCC does by default on aarch64, not on x86-64), and with no CPU
# flags: a game computes the same on a Raspberry Pi as on a PC, and a network
# game between them stays in step.
#
# The core is tadrecomp_libretro.so (.dylib on a Mac, for macOS 11 and
# later; .dll on Windows, built in MSYS2's UCRT64 environment, MinGW-w64 on
# Windows' Universal C Runtime, which every Windows 10 and later has, and
# linked statically by the project's own CMake, so that it needs no DLL of
# MinGW's beside it). The licence is the repository's LICENSE, the GNU GPL
# version 3, which goes with every copy.
set -euo pipefail

usage="usage: build-tadrecomp.sh download | build <folder for the core> <file for the licence>"
here=$(cd "$(dirname "$0")" && pwd)
archive=tadrecomp-src.tar.gz

# The archive unpacked into the folder $1 without its own top folder.
# OpenBSD's tar has no --strip-components, but rewrites each name (-s).
unpack() {
    mkdir -p "$1"
    if [ "$(uname -s)" = OpenBSD ]; then
        tar -xzf "$archive" -C "$1" -s '|^[^/]*/||'
    else
        tar -xzf "$archive" -C "$1" --strip-components 1
    fi
}

# A path as the compilers take it: MSYS2's CMake is a Windows program, which
# reads /d/a/... as no path at all.
native() {
    if command -v cygpath > /dev/null; then
        cygpath -m "$1"
    else
        printf '%s\n' "$1"
    fi
}

case "${1:-}" in
    download)
        # shellcheck source-path=SCRIPTDIR source=engines.env
        . "$here/engines.env"
        curl -fsSL --retry 3 -o "$archive" \
            "https://github.com/mehmetraif/TAD-Corporation-Games-reComp/archive/${TADRECOMP_COMMIT}.tar.gz" ;;
    build)
        out=${2:?$usage}
        license=${3:?$usage}
        # shellcheck source-path=SCRIPTDIR source=engines.env
        . "$here/engines.env"
        short=${TADRECOMP_COMMIT:0:7}
        src=tadrecomp-src
        build=tadrecomp-build
        rm -rf "$src" "$build"
        unpack "$src"
        rm "$archive"
        version=$(sed -n 's/^project(TADreComp VERSION \([0-9][0-9.]*\).*$/\1/p' "$src/CMakeLists.txt")
        [ -n "$version" ] || { echo "$src/CMakeLists.txt names no version of TADreComp's" >&2; exit 1; }

        mkdir -p "$build"
        # shellcheck disable=SC2016  # CMake's own ${PROJECT_VERSION}
        printf 'set(PROJECT_VERSION "${PROJECT_VERSION} (%s)")\n' "$short" > "$build/osdos-version.cmake"
        generator=()
        if command -v ninja > /dev/null; then
            generator=(-G Ninja)
        fi
        # glibc's getconf knows the name with its underscore alone, the BSDs'
        # without it.
        jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || getconf NPROCESSORS_ONLN 2>/dev/null \
               || sysctl -n hw.ncpu 2>/dev/null || echo 2)
        export CFLAGS="${CFLAGS:+$CFLAGS }-ffp-contract=off"
        export CXXFLAGS="${CXXFLAGS:+$CXXFLAGS }-ffp-contract=off"
        strip=(strip)
        case "$(uname -s)" in
            Darwin)
                ext=dylib
                # The oldest macOS the app runs on, not the one it is built on.
                export MACOSX_DEPLOYMENT_TARGET=${MACOSX_DEPLOYMENT_TARGET:-11.0}
                # A library's own symbols are what RetroArch loads it by.
                strip=(strip -x) ;;
            MINGW* | MSYS* | UCRT64* | CLANG64*)
                ext=dll ;;
            *)
                ext=so ;;
        esac
        cmake -S "$src" -B "$build" ${generator[@]+"${generator[@]}"} -DCMAKE_BUILD_TYPE=Release \
            -DTADRECOMP_FRONTEND=OFF -DTADRECOMP_EDITOR=OFF -DTADRECOMP_TESTS=OFF -DTADRECOMP_LIBRETRO=ON \
            -DTADRECOMP_RECOMP_DIR= \
            -DCMAKE_PROJECT_TADreComp_INCLUDE="$(native "$PWD/$build/osdos-version.cmake")"
        cmake --build "$build" --target tadrecomp_libretro --parallel "$jobs"

        core=tadrecomp_libretro.$ext
        [ -f "$build/$core" ] || { echo "the build made no $core" >&2; exit 1; }
        # The version RetroArch matches the machines' cores by: the project's,
        # with the commit.
        if ! LC_ALL=C grep -qaF "$version ($short)" "$build/$core"; then
            echo "$core does not carry the version $version ($short)" >&2
            exit 1
        fi
        mkdir -p "$out" "$(dirname "$license")"
        cp "$build/$core" "$out/$core"
        "${strip[@]}" "$out/$core"
        # A text, whatever mode the repository gives it.
        cp "$src/LICENSE" "$license"
        chmod 644 "$license"
        rm -rf "$src" "$build"
        # The file's own size: du counts the disk blocks written so far, which
        # ZFS (FreeBSD's) reports late for a file just made.
        echo "TAD reComp $version ($short): $core, $(( $(wc -c < "$out/$core") / 1024 )) KB" ;;
    *)
        echo "$usage" >&2
        exit 2 ;;
esac
