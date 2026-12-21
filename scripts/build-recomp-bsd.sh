#!/usr/bin/env bash
# A recomp engine's game programs for OSD/OS's FreeBSD and OpenBSD packages,
# built from the project's source at the tag and commit scripts/engines.env
# names (<PINS>_VERSION, <PINS>_COMMIT), for the projects of the same author
# and kit whose releases are for Linux, Windows and macOS alone: Neogecomp
# (github.com/tmcleroy/neogecomp, GPL-3.0). CPS-2 Recomp's have a script of
# their own (scripts/build-cps2recomp.sh), whose source builds them another
# way. A release's programs hold each game's code translated to C++, which
# OSD/OS may never build or ship. The project's source has a build with no
# game code instead, the one its own CI makes (NO_GAME_CODE=1 in its
# tools/release/lib.sh): each game's program runs the player's ROM set on
# the project's interpreters, says so as it starts, and holds nothing of any
# game. That is the build made here, one program per game, without the
# launcher (OSD/OS starts each game's program itself) and without
# librashader (Rust) or the shader presets: a shader chosen in the program's
# menu leaves the picture as it is, and the program says so in its log.
#
#   scripts/build-recomp-bsd.sh list
#   scripts/build-recomp-bsd.sh <id> download
#   scripts/build-recomp-bsd.sh <id> build <folder for the programs> <folder for the licences>
#
# list says the ids of the engines it builds, a line each, which the
# workflows build a job each for and scripts/bsd-ci.sh puts in the package.
# download fetches the tag with git into <id>-src.tar.gz in the current
# folder, once its commit is the one engines.env names, and the two
# archives every game's program compiles in, from the addresses and held to
# the SHA-256 the source pins: FAAC's (its video recording's sound, the
# source's CMakeLists.txt) into <id>-faac.tar.gz, and libarchive's (its .rar
# readers, recomp-common/archive.cmake) into <id>-libarchive.tar.xz, kept as
# <id>-libarchive.tar.gz too (OpenBSD's tar reads no xz). Once here, not
# once a game as each game's configure would, which GitHub refuses after a
# few dozen (403). build unpacks them and removes the archives, applies
# scripts/<id>-bsd.patch (with patch --fuzz=0, a dry run first: the build
# stops if it does not apply), and builds each game's program with the
# system's compiler, CMake, Ninja, zlib and SDL 3 (the system's package;
# CMAKE_PREFIX_PATH where it is elsewhere). Each program must carry the words
# the build with no translated code gives it, is stripped, and is started
# with no display as upstream's CI starts it (--list-features). The two are
# apart because a BSD's virtual machine builds from the archives its host
# downloaded, as CPS-2 Recomp's programs are.
#
# The licences' folder gets the project's licence (LICENSE.txt, GPL-3.0), its
# THIRD_PARTY_NOTICES.md, the licences of the code built in from others
# (licenses/: FAAC's LGPL-2.1, libarchive's BSD-2-Clause, the sound
# decoders' and video encoders' statements, Neogecomp's tables of the sets'
# files' MIT), OSD/OS's patch, and SOURCE.txt, which names the source: the
# tag, the commit and the patch.
set -euo pipefail

usage="usage: build-recomp-bsd.sh list | <id> download | <id> build <folder for the programs> <folder for the licences>"
here=$(cd "$(dirname "$0")" && pwd)
engines="neogecomp"

if [ "${1:-}" = list ]; then
    printf '%s\n' $engines
    exit 0
fi

id=${1:-}
# Each engine: its name, its prefix in engines.env and the words its program
# carries when it is built with no translated code (port/build_note.h), which
# its configure says too, after the game's id.
case "$id" in
    neogecomp)
        name=Neogecomp
        pins=NEOGECOMP
        no_code="interpreted build: no translated code" ;;
    *)
        echo "$usage" >&2
        echo "build-recomp-bsd.sh builds $engines" >&2
        exit 2 ;;
esac
# shellcheck source-path=SCRIPTDIR source=engines.env
. "$here/engines.env"
version_var=${pins}_VERSION
commit_var=${pins}_COMMIT
version=${!version_var:?engines.env pins no $version_var}
commit=${!commit_var:?engines.env pins no $commit_var}
repo=https://github.com/tmcleroy/$id
source_archive="$id-src.tar.gz"
faac_archive="$id-faac.tar.gz"
libarchive_xz="$id-libarchive.tar.xz"
libarchive_archive="$id-libarchive.tar.gz"
patch_file=$here/$id-bsd.patch

sha256_of() {
    if command -v sha256sum > /dev/null; then
        sha256sum "$1" | cut -d' ' -f1
    elif command -v sha256 > /dev/null; then
        sha256 -q "$1"
    else
        shasum -a 256 "$1" | cut -d' ' -f1
    fi
}

# The archive a CMake file downloads with FetchContent_Declare(<name> ...),
# and its SHA-256, on a line each.
fetched() {
    sed -n "/FetchContent_Declare($2\$/,/)/{
        s/^ *URL \(https:[^ ]*\)\$/\1/p
        s/^ *URL_HASH SHA256=\([0-9a-f]*\)\$/\1/p
    }" "$1"
}

# An archive downloaded to $1 from the address and SHA-256 on the two lines
# of $2, the name of what it is $3 and its address's pattern $4; one already
# there with that SHA-256 is kept.
fetch() {
    local file=$1 pinned=$2 what=$3 pattern=$4 url sum
    url=$(sed -n 1p <<< "$pinned")
    sum=$(sed -n 2p <<< "$pinned")
    # shellcheck disable=SC2254 # (the pattern is one)
    case "$url" in
        $pattern) ;;
        *) echo "the source's archive for $what is not $what's: $url" >&2; exit 1 ;;
    esac
    [ "$(wc -l <<< "$pinned")" -eq 2 ] && [ "${#sum}" -eq 64 ] ||
        { echo "the source names no one archive and SHA-256 for $what" >&2; exit 1; }
    if [ ! -f "$file" ] || [ "$(sha256_of "$file")" != "$sum" ]; then
        curl -fsSL --retry 3 -o "$file" "$url"
    fi
    if [ "$(sha256_of "$file")" != "$sum" ]; then
        echo "$url is not the archive the source pins (SHA-256 $sum)" >&2
        rm -f "$file"
        exit 1
    fi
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

case "${2:-}" in
    download)
        work=$(mktemp -d)
        trap 'rm -rf "$work"' EXIT
        git -c advice.detachedHead=false clone -q --depth 1 --branch "v$version" "$repo.git" "$work/src"
        got=$(git -C "$work/src" rev-parse HEAD)
        if [ "$got" != "$commit" ]; then
            echo "$name's tag v$version is commit $got, not $commit (scripts/engines.env): refused" >&2
            exit 1
        fi
        git -C "$work/src" archive --format=tar --prefix="$id/" HEAD | gzip -n > "$source_archive"
        fetch "$faac_archive" "$(fetched "$work/src/CMakeLists.txt" faac)" FAAC 'https://*/faac/*.tar.gz'
        fetch "$libarchive_xz" "$(fetched "$work/src/recomp-common/archive.cmake" libarchive)" libarchive \
            'https://*/libarchive/*.tar.xz'
        xz -dc "$libarchive_xz" | gzip -n > "$libarchive_archive"
        echo "$name v$version (${commit:0:8}), FAAC and libarchive: $source_archive, $faac_archive, $libarchive_archive" ;;
    build)
        out=${3:?$usage}
        licenses=${4:?$usage}
        for f in "$source_archive" "$faac_archive" "$libarchive_archive"; do
            [ -f "$f" ] || { echo "$f is not here: build-recomp-bsd.sh $id download first" >&2; exit 1; }
        done
        mkdir -p "$out" "$licenses/licenses"
        out=$(cd "$out" && pwd)
        licenses=$(cd "$licenses" && pwd)
        build=$PWD/$id-build
        rm -rf "$build"
        mkdir -p "$build/no-game-code"
        src=$(unpack "$source_archive" "$id-src")
        faac=$(unpack "$faac_archive" "$id-faac")
        libarchive=$(unpack "$libarchive_archive" "$id-libarchive")
        src=$(cd "$src" && pwd)
        faac=$(cd "$faac" && pwd)
        libarchive=$(cd "$libarchive" && pwd)
        rm -f "$source_archive" "$faac_archive" "$libarchive_archive" "$libarchive_xz"
        [ "$(cat "$src/VERSION")" = "$version" ] || { echo "the source is not $name $version" >&2; exit 1; }

        # OSD/OS's changes, made against this tag: all of them or none.
        if ! (cd "$src" && patch -p1 --batch --forward --fuzz=0 --dry-run -i "$patch_file" > /dev/null); then
            echo "scripts/$id-bsd.patch does not apply to $name v$version: it is made against its own tag and must be made again for this one" >&2
            exit 1
        fi
        (cd "$src" && patch -p1 --batch --forward --fuzz=0 -i "$patch_file")

        if [ "$(uname -s)" = OpenBSD ]; then
            # Its larger files take more memory to compile than a process may
            # have by default.
            ulimit -d unlimited 2> /dev/null || true
        fi
        # What the programs are built with: ccache, where there is one, shares
        # what every game's program compiles alike between them.
        launcher=()
        if command -v ccache > /dev/null; then
            export CCACHE_DIR=$build/ccache
            launcher=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
        fi
        games=()
        for cfg in "$src"/games/*/game.cfg; do
            cfg=${cfg%/game.cfg}
            games+=("${cfg##*/}")
        done
        start=$(date +%s)
        for game in "${games[@]}"; do
            # The build with no translated code: an empty folder of
            # translations, as tools/release/lib.sh gives it with
            # NO_GAME_CODE=1.
            cmake -S "$src" -B "$build/game-$game" -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAME="$game" \
                -DWORK_DIR="$build/no-game-code" -DFETCHCONTENT_SOURCE_DIR_FAAC="$faac" \
                -DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE="$libarchive" ${launcher[@]+"${launcher[@]}"} \
                > "$build/$game-configure.log" || { cat "$build/$game-configure.log" >&2; exit 1; }
            grep -q "$game: $no_code" "$build/$game-configure.log" ||
                { echo "$game: CMake found translated code" >&2; exit 1; }
            cmake --build "$build/game-$game" --target game
            if ! LC_ALL=C grep -qa "$no_code" "$build/game-$game/$game"; then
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
        # starts the programs it builds. The list is read to the end: grep -q
        # would stop reading at the line it looks for, the program's next
        # write then failing the pipe.
        for game in "${games[@]}"; do
            if ! "$out/$game" --list-features | grep free_play > /dev/null; then
                echo "$game's program does not start" >&2
                exit 1
            fi
        done

        # The licences, as the project's release archives carry them
        # (tools/release/lib.sh's add_notices), but for the launcher's and
        # SDL's, neither of which is here (the system's SDL 3 is used), and
        # with libarchive's and the sound decoders', which are built in.
        cp "$src/LICENSE" "$licenses/LICENSE.txt"
        cp "$src/THIRD_PARTY_NOTICES.md" "$licenses/"
        cp "$faac/COPYING" "$licenses/licenses/FAAC-LGPL-2.1.txt"
        cp "$libarchive/COPYING" "$licenses/licenses/libarchive-BSD-2-Clause.txt"
        if [ -f "$src/third_party/neogeo-launcher/LICENSE" ]; then
            cp "$src/third_party/neogeo-launcher/LICENSE" "$licenses/licenses/neogeo-launcher-MIT.txt"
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
        faac_url=$(fetched "$src/CMakeLists.txt" faac | sed -n 1p)
        libarchive_url=$(fetched "$src/recomp-common/archive.cmake" libarchive | sed -n 1p)
        {
            echo "$name $version's game programs, built by OSD/OS (scripts/build-recomp-bsd.sh)"
            echo "from $repo at tag v$version, commit $commit,"
            echo "with no translated game code (NO_GAME_CODE=1: each program runs the player's"
            echo "ROM set on the project's interpreters) and without the launcher."
            echo
            echo "Modified by OSD/OS: $id-bsd.patch, beside this file and in OSD/OS's"
            echo "source (scripts/$id-bsd.patch, https://github.com/mehmetraif/OSD-OS),"
            echo "changes the source before the build so that it builds and runs on FreeBSD"
            echo "and OpenBSD. Its header lists each change. The source of these programs is"
            echo "that tag with that patch applied."
            echo
            echo "$name is under the GNU General Public License, version 3 (LICENSE.txt)."
            echo "The code built into it from other projects is listed in THIRD_PARTY_NOTICES.md,"
            echo "with the licences its release carries in licenses/. FAAC (LGPL-2.1) is built in"
            echo "unchanged from $faac_url,"
            echo "and libarchive's .rar readers (BSD-2-Clause) from"
            echo "$libarchive_url."
        } > "$licenses/SOURCE.txt"
        rm -rf "$build" "$id-src" "$id-faac" "$id-libarchive"
        echo "$name v$version (${commit:0:8}), no game code: $count programs in $out," \
             "$(( $(du -sk "$out" | cut -f1) / 1024 )) MB" ;;
    *)
        echo "$usage" >&2
        exit 2 ;;
esac
