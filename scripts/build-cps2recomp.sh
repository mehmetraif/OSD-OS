#!/usr/bin/env bash
# CPS-2 Recomp's game programs for OSD/OS's FreeBSD and OpenBSD packages, built
# from its source (github.com/tmcleroy/cps2recomp, GPL-3.0) at the tag and
# commit scripts/engines.env names. CPS-2 Recomp publishes no build for either
# system, and its release programs hold each game's code translated to C++,
# which OSD/OS may never build or ship. Its source has a build with no game
# code instead, the one its own CI makes (NO_GAME_CODE=1 in its
# tools/release/lib.sh): each game's program runs the player's ROM set in the
# port's interpreters, and holds nothing of
# any game. That is the build made here, one program per game, without the
# launcher (OSD/OS starts each game's program itself) and without librashader
# (Rust) or the shader presets: a shader chosen on the program's Display page
# leaves the picture as it is, and the program says so in its log.
#
#   scripts/build-cps2recomp.sh download
#   scripts/build-cps2recomp.sh build <folder for the programs> <folder for the licences>
#
# download fetches the tag with git into cps2recomp-src.tar.gz in the current
# folder, once its commit is the one engines.env names (CPS2RECOMP_COMMIT), and
# FAAC's release archive, which every game's program compiles in for its
# video recording's sound, into faac-src.tar.gz, checked against the SHA-256
# the source's CMakeLists.txt pins (an archive already there with that SHA-256
# is kept), and, where recomp-common/archive.cmake downloads it (2.6.0 on),
# libarchive's, whose .rar readers every program compiles in, into
# libarchive-src.tar.xz, checked the same way against the SHA-256 it pins and
# kept as libarchive-src.tar.gz too (OpenBSD's tar reads no xz). Once here,
# not once a game as each game's configure would, which GitHub refuses after
# a few dozen (403). build unpacks them and removes the archives, applies
# scripts/cps2recomp-bsd.patch (with patch --fuzz=0, a dry run first: the
# build stops if it does not apply), and builds each game's program with the
# system's compiler, CMake, Ninja, Python 3, zlib and SDL 3 (the system's
# package; CMAKE_PREFIX_PATH where it is elsewhere). Each program must carry
# the words the build with no translated code gives it, is stripped, and is
# started with no display as upstream's CI starts it (--list-features). The
# two are apart because a BSD's virtual machine builds from the archives its
# host downloaded, as FinalBurn Neo's cores are (scripts/build-fbneo-cores.sh).
#
# The licences' folder gets CPS-2 Recomp's licence (LICENSE.txt, GPL-3.0),
# its THIRD_PARTY_NOTICES.md, the licences of the code built in from others
# (licenses/: FAAC's LGPL-2.1, libarchive's BSD-2-Clause, the sound
# decoders' and video encoders' statements, as its release archives carry
# them), OSD/OS's patch, and
# SOURCE.txt, which names the source: the tag, the commit and the patch.
set -euo pipefail

usage="usage: build-cps2recomp.sh download | build <folder for the programs> <folder for the licences>"
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source-path=SCRIPTDIR source=engines.env
. "$here/engines.env"
version=$CPS2RECOMP_VERSION
commit=$CPS2RECOMP_COMMIT
source_archive="cps2recomp-src.tar.gz"
faac_archive="faac-src.tar.gz"
libarchive_xz="libarchive-src.tar.xz"
libarchive_archive="libarchive-src.tar.gz"
patch_file=$here/cps2recomp-bsd.patch

sha256_of() {
    if command -v sha256sum > /dev/null; then
        sha256sum "$1" | cut -d' ' -f1
    elif command -v sha256 > /dev/null; then
        sha256 -q "$1"
    else
        shasum -a 256 "$1" | cut -d' ' -f1
    fi
}

# The archive recomp-common/archive.cmake in the source folder $1 downloads
# libarchive from, and its SHA-256, on a line each; nothing where it
# downloads none (before 2.6.0).
libarchive_of() {
    local cmake=$1/recomp-common/archive.cmake
    [ -f "$cmake" ] || return 0
    sed -n '/FetchContent_Declare(libarchive/,/)/{
        s/^ *URL \(https:[^ ]*\)$/\1/p
        s/^ *URL_HASH SHA256=\([0-9a-f]*\)$/\1/p
    }' "$cmake"
}

# The one folder an archive holds, unpacked into the empty folder $2.
unpack() {
    rm -rf "$2"
    mkdir -p "$2"
    tar -xzf "$1" -C "$2"
    set -- "$2"/*
    if [ $# -ne 1 ] || [ ! -d "$1" ]; then
        echo "$1: the archive holds more than one folder" >&2
        exit 1
    fi
    echo "$1"
}

case "${1:-}" in
    download)
        work=$(mktemp -d)
        trap 'rm -rf "$work"' EXIT
        git -c advice.detachedHead=false clone -q --depth 1 --branch "v$version" https://github.com/tmcleroy/cps2recomp.git "$work/src"
        got=$(git -C "$work/src" rev-parse HEAD)
        if [ "$got" != "$commit" ]; then
            echo "CPS-2 Recomp's tag v$version is commit $got, not $commit (scripts/engines.env): refused" >&2
            exit 1
        fi
        git -C "$work/src" archive --format=tar --prefix=cps2recomp/ HEAD | gzip -n > "$source_archive"
        # FAAC as the source's CMake downloads it (FetchContent), from the
        # same address and held to the same SHA-256.
        url=$(sed -n 's/^ *URL \(https:[^ ]*\)$/\1/p' "$work/src/CMakeLists.txt")
        sum=$(sed -n 's/^ *URL_HASH SHA256=\([0-9a-f]*\)$/\1/p' "$work/src/CMakeLists.txt")
        case "$url" in
            *$'\n'* | "") echo "CMakeLists.txt names no one archive to download: $url" >&2; exit 1 ;;
            https://*/faac/*) ;;
            *) echo "CMakeLists.txt's archive is not FAAC's: $url" >&2; exit 1 ;;
        esac
        [ "${#sum}" -eq 64 ] || { echo "CMakeLists.txt names no one SHA-256 for FAAC" >&2; exit 1; }
        if [ ! -f "$faac_archive" ] || [ "$(sha256_of "$faac_archive")" != "$sum" ]; then
            curl -fsSL --retry 3 -o "$faac_archive" "$url"
        fi
        if [ "$(sha256_of "$faac_archive")" != "$sum" ]; then
            echo "$url is not the archive CMakeLists.txt pins (SHA-256 $sum)" >&2
            rm -f "$faac_archive"
            exit 1
        fi
        # libarchive as recomp-common/archive.cmake downloads it, the same
        # way, where it does.
        rm -f "$libarchive_archive"
        pinned=$(libarchive_of "$work/src")
        if [ -n "$pinned" ]; then
            url=$(sed -n 1p <<< "$pinned")
            sum=$(sed -n 2p <<< "$pinned")
            case "$url" in
                https://*/libarchive/*.tar.xz) ;;
                *) echo "archive.cmake's archive is not libarchive's: $url" >&2; exit 1 ;;
            esac
            [ "$(wc -l <<< "$pinned")" -eq 2 ] && [ "${#sum}" -eq 64 ] ||
                { echo "archive.cmake names no one archive and SHA-256 for libarchive" >&2; exit 1; }
            if [ ! -f "$libarchive_xz" ] || [ "$(sha256_of "$libarchive_xz")" != "$sum" ]; then
                curl -fsSL --retry 3 -o "$libarchive_xz" "$url"
            fi
            if [ "$(sha256_of "$libarchive_xz")" != "$sum" ]; then
                echo "$url is not the archive archive.cmake pins (SHA-256 $sum)" >&2
                rm -f "$libarchive_xz"
                exit 1
            fi
            xz -dc "$libarchive_xz" | gzip -n > "$libarchive_archive"
        fi
        echo "CPS-2 Recomp v$version (${commit:0:8}), FAAC and libarchive: $source_archive, $faac_archive" \
             "${pinned:+$libarchive_archive}" ;;
    build)
        out=${2:?$usage}
        licenses=${3:?$usage}
        mkdir -p "$out" "$licenses/licenses"
        out=$(cd "$out" && pwd)
        licenses=$(cd "$licenses" && pwd)
        build=$PWD/cps2recomp-build
        rm -rf "$build"
        mkdir -p "$build"
        src=$(unpack "$source_archive" cps2recomp-src)
        faac=$(unpack "$faac_archive" cps2recomp-faac)
        src=$(cd "$src" && pwd)
        faac=$(cd "$faac" && pwd)
        # libarchive's source for every game's configure, where the source
        # downloads it (FETCHCONTENT_SOURCE_DIR_LIBARCHIVE).
        libarchive=
        libarchive_url=$(libarchive_of "$src" | sed -n 1p)
        if [ -n "$libarchive_url" ]; then
            [ -f "$libarchive_archive" ] ||
                { echo "CPS-2 Recomp v$version builds libarchive in, and $libarchive_archive is not here: download first" >&2; exit 1; }
            libarchive=$(unpack "$libarchive_archive" cps2recomp-libarchive)
            libarchive=$(cd "$libarchive" && pwd)
        fi
        rm -f "$source_archive" "$faac_archive" "$libarchive_archive" "$libarchive_xz"
        [ "$(cat "$src/VERSION")" = "$version" ] || { echo "the source is not CPS-2 Recomp $version" >&2; exit 1; }

        # OSD/OS's changes, made against this tag: all of them or none.
        if ! (cd "$src" && patch -p1 --batch --forward --fuzz=0 --dry-run -i "$patch_file" > /dev/null); then
            echo "scripts/cps2recomp-bsd.patch does not apply to CPS-2 Recomp v$version: it is made against its own tag and must be made again for this one" >&2
            exit 1
        fi
        (cd "$src" && patch -p1 --batch --forward --fuzz=0 -i "$patch_file")

        # What the programs are built with: ccache, where there is one, shares
        # what every game's program compiles alike between them.
        launcher=()
        if command -v ccache > /dev/null; then
            export CCACHE_DIR=$build/ccache
            launcher=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
        fi
        python=${PYTHON:-python3}
        games=()
        for cfg in "$src"/games/*/game.cfg; do
            cfg=${cfg%/game.cfg}
            games+=("${cfg##*/}")
        done
        start=$(date +%s)
        for game in "${games[@]}"; do
            # The build with no translated code: the game's header alone, as
            # tools/release/lib.sh writes it with NO_GAME_CODE=1.
            generated=$build/no-game-code-$game
            mkdir -p "$generated/gen"
            (cd "$src" && "$python" tools/gamecfg.py --header "$generated/gen/game_info.h" "$game")
            # (the commit for the program's log, marked as OSD/OS's build)
            RECOMP_COMMIT="${commit:0:8}-osdos" cmake -S "$src" -B "$build/game-$game" -G Ninja \
                -DCMAKE_BUILD_TYPE=Release -DGAME="$game" -DGAME_DIR="$src/games/$game" -DWORK_DIR="$generated" \
                -DFETCHCONTENT_SOURCE_DIR_FAAC="$faac" ${libarchive:+"-DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE=$libarchive"} \
                ${launcher[@]+"${launcher[@]}"} > "$build/$game-configure.log" ||
                { cat "$build/$game-configure.log" >&2; exit 1; }
            grep -q "cps2recomp: $game: no translated code yet (interpreter only)" "$build/$game-configure.log" ||
                { echo "$game: CMake found translated code" >&2; exit 1; }
            cmake --build "$build/game-$game" --target "$game"
            if ! LC_ALL=C grep -qa "cps2recomp: built with no translated code" "$build/game-$game/$game"; then
                echo "$game's program holds translated code: refused" >&2
                exit 1
            fi
            cp "$build/game-$game/$game" "$out/$game"
            strip "$out/$game"
            rm -rf "$build/game-$game"
        done
        count=${#games[@]}
        echo "built $count programs in $(( $(date +%s) - start )) s"

        # Each starts with no display and lists its features, as upstream's CI
        # starts the programs it builds. The list is read to the end: it runs
        # to tens of kilobytes, and grep -q would stop reading at the line it
        # looks for, the program's next write then failing the pipe.
        for game in "${games[@]}"; do
            if ! "$out/$game" --list-features | grep free_play > /dev/null; then
                echo "$game's program does not start" >&2
                exit 1
            fi
        done

        # The licences, as CPS-2 Recomp's release archives carry them
        # (tools/release/lib.sh's add_notices), but for the launcher's and
        # SDL's, neither of which is here (the system's SDL 3 is used).
        cp "$src/LICENSE" "$licenses/LICENSE.txt"
        cp "$src/THIRD_PARTY_NOTICES.md" "$licenses/"
        cp "$faac/COPYING" "$licenses/licenses/FAAC-LGPL-2.1.txt"
        if [ -n "$libarchive" ]; then
            cp "$libarchive/COPYING" "$licenses/licenses/libarchive-BSD-2-Clause.txt"
        fi
        {
            for f in minih264e minimp4; do
                echo "$f (third_party/$f.h):"
                awk 'NR > 3 && /^\*\//{exit} NR > 3' "$src/third_party/$f.h" | tr -d '\r'
                echo
            done
        } > "$licenses/licenses/video-encoders.txt"
        {
            echo "stb_vorbis (third_party/stb_vorbis.c):"
            sed -n '/^ALTERNATIVE A - MIT License/,$p' "$src/third_party/stb_vorbis.c"
            for f in dr_flac dr_mp3 dr_wav; do
                echo
                echo "$f (third_party/$f.h):"
                sed -n '/^ALTERNATIVE 1 - Public Domain/,$p' "$src/third_party/$f.h"
            done
        } > "$licenses/licenses/sound-decoders.txt"
        cp "$patch_file" "$licenses/"
        faac_url=$(sed -n 's/^ *URL \(https:[^ ]*\)$/\1/p' "$src/CMakeLists.txt")
        {
            echo "CPS-2 Recomp $version's game programs, built by OSD/OS (scripts/build-cps2recomp.sh)"
            echo "from https://github.com/tmcleroy/cps2recomp at tag v$version, commit $commit,"
            echo "with no translated game code (NO_GAME_CODE=1: each program runs the player's"
            echo "ROM set in the port's interpreters) and without the launcher."
            echo
            echo "Modified by OSD/OS: cps2recomp-bsd.patch, beside this file and in OSD/OS's"
            echo "source (scripts/cps2recomp-bsd.patch, https://github.com/mehmetraif/OSD-OS),"
            echo "changes the source before the build so that it builds and runs on FreeBSD"
            echo "and OpenBSD. Its header lists each change. The source of these programs is"
            echo "that tag with that patch applied."
            echo
            echo "CPS-2 Recomp is under the GNU General Public License, version 3 (LICENSE.txt)."
            echo "The code built into it from other projects is listed in THIRD_PARTY_NOTICES.md,"
            echo "with the licences its release carries in licenses/. FAAC 2.2 (LGPL-2.1) is built"
            echo "in unchanged from $faac_url."
            if [ -n "$libarchive" ]; then
                echo "libarchive's .rar readers (BSD-2-Clause) are built in unchanged from"
                echo "$libarchive_url."
            fi
        } > "$licenses/SOURCE.txt"
        rm -rf "$build" cps2recomp-src cps2recomp-faac cps2recomp-libarchive
        echo "CPS-2 Recomp v$version (${commit:0:8}), no game code: $count programs in $out," \
             "$(( $(du -sk "$out" | cut -f1) / 1024 )) MB" ;;
    *)
        echo "$usage" >&2
        exit 2 ;;
esac
