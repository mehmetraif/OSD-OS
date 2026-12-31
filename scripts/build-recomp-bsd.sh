#!/usr/bin/env bash
# A recomp engine's game programs for OSD/OS's FreeBSD and OpenBSD packages,
# built from the project's source at the tag and commit scripts/engines.env
# names (<PINS>_VERSION, <PINS>_COMMIT), for the projects of the same author
# and kit whose releases are for Linux, Windows and macOS alone: Neogecomp,
# Spelunkomp and SF3comp (github.com/tmcleroy/<id>, GPL-3.0). CPS-2 Recomp's
# have a script of their own (scripts/build-cps2recomp.sh), whose source
# builds them another way. A release's programs hold each game's code
# translated to C++, which OSD/OS may never build or ship. The project's
# source has a build with no game code instead, the one its own CI makes
# (NO_GAME_CODE=1 in its tools/release/lib.sh): each game's program runs the
# player's ROM set on the project's interpreters and holds nothing of any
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
# folder, once its commit is the one engines.env names, and the archives
# every game's program compiles in, from the addresses and held to the
# SHA-256 the source pins: libarchive's (its .rar readers,
# recomp-common/archive.cmake) into <id>-libarchive.tar.xz, kept as
# <id>-libarchive.tar.gz too (OpenBSD's tar reads no xz); for an engine that
# records video, FAAC's (the recording's sound, the source's CMakeLists.txt)
# into <id>-faac.tar.gz; for one that makes a soundtrack of the player's
# own CD, those that read the disc and write the music (libchdr's,
# port/libchdr.cmake, and libogg's and libvorbis's, port/vorbis.cmake); and
# for one that shows the player's own pictures and draws the text over the
# game in letters of its own, stb's (recomp-common/own_pictures.cmake), each
# into <id>-<library>.tar.gz. Once here, not once a game as each game's
# configure would, which GitHub refuses after a few dozen (403).
# build unpacks them and removes the archives, applies scripts/<id>-bsd.patch
# (with patch --fuzz=0, a dry run first: the build stops if it does not
# apply), and builds each game's program with the system's compiler, CMake,
# Ninja, zlib and SDL 3 (the system's package; CMAKE_PREFIX_PATH where it is
# elsewhere), and Python 3 for SF3comp, whose build writes each game's
# settings with it. Where the project's releases go by another version online
# than the tag's, the patch gives it on VERSION's second line, and the
# programs go by it too. Neogecomp's and Spelunkomp's games are built in one
# folder, as their releases are (GAMES), what they share compiled once;
# SF3comp's each in a folder of its own, ccache sharing what they compile
# alike. The source must hold no translated code (no work folder), and CMake must say it found none; a program must carry the words
# the build with no translated code gives it, where the engine has them.
# Each is stripped, and is started with no display as upstream's CI starts
# it (--list-features). The two are apart because a BSD's virtual machine
# builds from the archives its host downloaded, as CPS-2 Recomp's programs
# are. SF3comp's configure, which sets up its launcher too, downloads the
# launcher's Dear ImGui and Inter itself, at the addresses and SHA-256 its
# source pins: the first game's does, the others' take them from its build,
# and nothing of them is in the programs.
#
# The licences' folder gets the project's licence (LICENSE.txt, GPL-3.0), its
# THIRD_PARTY_NOTICES.md, the licences of the code built in from others
# (licenses/: libarchive's BSD-2-Clause, and where they are built in, FAAC's
# LGPL-2.1, libchdr's, libogg's and libvorbis's BSD-3-Clause, stb's MIT, the
# sound decoders' and video encoders' statements, Neogecomp's tables of the
# sets' files' MIT, and the SIL Open Font License of the fonts whose letters
# the programs draw), OSD/OS's patch, and SOURCE.txt, which names the source:
# the tag, the commit and the patch.
#
# With RECOMP_FOR=linux-arm64, for both steps, it builds the programs of an
# engine whose releases have no Linux arm64 archive (SF3comp's) for OSD/OS's
# Linux arm64 package, the one the Raspberry Pi installs, as its project's
# own CI builds them there (tools/release/linux.sh with NO_GAME_CODE=1): the
# source as the tag has it, no patch, and SDL 3 linked in. download also
# fetches SDL's release archive of the version engines.env names for the
# recomp engines' games (RECOMP_SDL_VERSION, held to RECOMP_SDL_SHA256) into
# <id>-sdl.tar.gz; build makes a static SDL 3 of it, with the features its
# configure finds, links each program to it and to the compiler's C++ and
# support libraries statically, as a release's programs are linked, and adds
# SDL's licence (licenses/SDL3.txt). With SDL's dynamic API in them, the
# programs take OSD/OS's own SDL 3 on a console as a release's do
# (src/util/RecompSdl.h).
set -euo pipefail

usage="usage: build-recomp-bsd.sh list | <id> download | <id> build <folder for the programs> <folder for the licences>"
here=$(cd "$(dirname "$0")" && pwd)
engines="neogecomp spelunkomp sf3comp"
case "${RECOMP_FOR:-}" in
    "" | linux-arm64) ;;
    *) echo "RECOMP_FOR is linux-arm64 or not set, not $RECOMP_FOR" >&2; exit 2 ;;
esac

if [ "${1:-}" = list ]; then
    if [ -n "${RECOMP_FOR:-}" ]; then
        # Those whose release has no archive for it: no SHA-256 pinned.
        # shellcheck source-path=SCRIPTDIR source=engines.env
        . "$here/engines.env"
        for id in $engines; do
            sum=$(tr '[:lower:]-' '[:upper:]_' <<< "${id}_$RECOMP_FOR")_SHA256
            [ -n "${!sum:-}" ] || echo "$id"
        done
    else
        printf '%s\n' $engines
    fi
    exit 0
fi

id=${1:-}
# Each engine: its name; its prefix in engines.env; the folder of its kit,
# where recomp-common and third_party are; whether it records video (FAAC,
# minih264 and minimp4 built in, and the sound decoders); whether it makes a
# soundtrack of a CD, and whether it shows the player's own pictures
# (libraries, below); what its configure says after
# the game's id when it finds no translated code; the words its program
# carries then (port/build_note.h), where it has them; whether its CMake
# builds every game together (GAMES) and takes the folder of translations
# (WORK_DIR), given an empty one; and what its configure downloads for the
# launcher, which the programs leave out. A game's target is its id.
case "$id" in
    neogecomp)
        name=Neogecomp pins=NEOGECOMP kit= records=yes discs=yes pictures=yes
        configure_says="interpreted build: no translated code"
        program_says="interpreted build: no translated code"
        together=yes launcher_parts= ;;
    spelunkomp)
        name=Spelunkomp pins=SPELUNKOMP kit= records=no discs=no pictures=yes
        configure_says="interpreted build: no translated code"
        program_says="interpreted build: no translated code"
        together=yes launcher_parts= ;;
    sf3comp)
        name=SF3comp pins=SF3COMP kit=cps3recomp/ records=yes discs=no pictures=no
        configure_says="no translated code of its own"
        program_says=
        together=no launcher_parts="imgui inter" ;;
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
sdl_archive="$id-sdl.tar.gz"
patch_file=$here/$id-bsd.patch

# What an engine builds in for a soundtrack made of the player's own CD, and
# for the player's own pictures and the letters over the game, a line each:
# the library, the file that names its archive, its licence's name, that
# licence's file in it, and the address the archive's has to look like.
libraries() {
    if [ "$discs" = yes ]; then
        printf '%s\n' "libchdr port/libchdr.cmake BSD-3-Clause LICENSE.txt https://*/libchdr/*.tar.gz" \
            "libogg port/vorbis.cmake BSD-3-Clause COPYING https://*/ogg/*.tar.gz" \
            "libvorbis port/vorbis.cmake BSD-3-Clause COPYING https://*/vorbis/*.tar.gz"
    fi
    if [ "$pictures" = yes ]; then
        echo "stb ${kit}recomp-common/own_pictures.cmake MIT LICENSE https://*/stb/*.tar.gz"
    fi
}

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
        fetch "$libarchive_xz" "$(fetched "$work/src/${kit}recomp-common/archive.cmake" libarchive)" libarchive \
            'https://*/libarchive/*.tar.xz'
        xz -dc "$libarchive_xz" | gzip -n > "$libarchive_archive"
        archives="$source_archive, $libarchive_archive"
        if [ "$records" = yes ]; then
            fetch "$faac_archive" "$(fetched "$work/src/CMakeLists.txt" faac)" FAAC 'https://*/faac/*.tar.gz'
            archives+=", $faac_archive"
        fi
        while read -r library file _ _ pattern; do
            fetch "$id-$library.tar.gz" "$(fetched "$work/src/$file" "$library")" "$library" "$pattern"
            archives+=", $id-$library.tar.gz"
        done < <(libraries)
        if [ -n "${RECOMP_FOR:-}" ]; then
            fetch "$sdl_archive" "https://github.com/libsdl-org/SDL/releases/download/release-$RECOMP_SDL_VERSION/SDL3-$RECOMP_SDL_VERSION.tar.gz
$RECOMP_SDL_SHA256" "SDL 3" 'https://github.com/libsdl-org/SDL/releases/download/*'
            archives+=", $sdl_archive"
        fi
        echo "$name v$version (${commit:0:8}): $archives" ;;
    build)
        out=${3:?$usage}
        licenses=${4:?$usage}
        archives=("$source_archive" "$libarchive_archive")
        [ "$records" = no ] || archives+=("$faac_archive")
        while read -r library _; do
            archives+=("$id-$library.tar.gz")
        done < <(libraries)
        [ -z "${RECOMP_FOR:-}" ] || archives+=("$sdl_archive")
        for f in "${archives[@]}"; do
            [ -f "$f" ] || { echo "$f is not here: build-recomp-bsd.sh $id download first" >&2; exit 1; }
        done
        mkdir -p "$out" "$licenses/licenses"
        out=$(cd "$out" && pwd)
        licenses=$(cd "$licenses" && pwd)
        build=$PWD/$id-build
        rm -rf "$build"
        mkdir -p "$build/no-game-code"
        src=$(unpack "$source_archive" "$id-src")
        libarchive=$(unpack "$libarchive_archive" "$id-libarchive")
        src=$(cd "$src" && pwd)
        libarchive=$(cd "$libarchive" && pwd)
        fetched_parts=(-DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE="$libarchive")
        if [ "$records" = yes ]; then
            faac=$(unpack "$faac_archive" "$id-faac")
            faac=$(cd "$faac" && pwd)
            fetched_parts+=(-DFETCHCONTENT_SOURCE_DIR_FAAC="$faac")
        fi
        while read -r library _; do
            folder=$(unpack "$id-$library.tar.gz" "$id-$library")
            fetched_parts+=(-DFETCHCONTENT_SOURCE_DIR_"$(tr '[:lower:]' '[:upper:]' <<< "$library")"="$(cd "$folder" && pwd)")
        done < <(libraries)
        if [ -n "${RECOMP_FOR:-}" ]; then
            sdl=$(unpack "$sdl_archive" "$id-sdl")
            sdl=$(cd "$sdl" && pwd)
        fi
        rm -f "${archives[@]}" "$libarchive_xz"
        [ "$(cat "$src/VERSION")" = "$version" ] || { echo "the source is not $name $version" >&2; exit 1; }
        # (translated code is kept in work/, which the tag has none of)
        [ ! -e "$src/work" ] || { echo "the source has a work folder, translated code: refused" >&2; exit 1; }

        # OSD/OS's changes, made against this tag: all of them or none. Not
        # for Linux, which the source builds and runs on as it is.
        if [ -z "${RECOMP_FOR:-}" ]; then
            if ! (cd "$src" && patch -p1 --batch --forward --fuzz=0 --dry-run -i "$patch_file" > /dev/null); then
                echo "scripts/$id-bsd.patch does not apply to $name v$version: it is made against its own tag and must be made again for this one" >&2
                exit 1
            fi
            (cd "$src" && patch -p1 --batch --forward --fuzz=0 -i "$patch_file")
        fi

        # The version its programs say to the lobby, where OSD/OS's patch gives
        # one on VERSION's second line: a tag whose releases built only some
        # of the games says the version before's, whose programs the others'
        # are, as the project's tools/release/lib.sh has it.
        online=$(sed -n 2p "$src/VERSION")
        online_parts=()
        [ -z "$online" ] || online_parts=(-DONLINE_VERSION="$online")

        # For Linux, SDL 3 as a static library the programs link in, and the
        # compiler's C++ and support libraries linked in too, as the
        # project's tools/release/linux.sh builds its programs.
        system_parts=()
        if [ -n "${RECOMP_FOR:-}" ]; then
            cmake -S "$sdl" -B "$build/sdl" -G Ninja -DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=OFF -DSDL_STATIC=ON \
                -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
                -DCMAKE_INSTALL_PREFIX="$build/sdl-prefix" -DCMAKE_INSTALL_LIBDIR=lib \
                > "$build/sdl-configure.log" || { cat "$build/sdl-configure.log" >&2; exit 1; }
            cmake --build "$build/sdl" --target install > "$build/sdl-build.log" ||
                { tail -n 50 "$build/sdl-build.log" >&2; exit 1; }
            [ -f "$build/sdl-prefix/lib/cmake/SDL3/SDL3Config.cmake" ] ||
                { echo "SDL 3's build installed no lib/cmake/SDL3/SDL3Config.cmake" >&2; exit 1; }
            system_parts=(-DCMAKE_PREFIX_PATH="$build/sdl-prefix" "-DCMAKE_EXE_LINKER_FLAGS=-static-libstdc++ -static-libgcc")
        fi

        if [ "$(uname -s)" = OpenBSD ]; then
            # Its larger files take more memory to compile than a process may
            # have by default.
            ulimit -d unlimited 2> /dev/null || true
        fi
        games=()
        for cfg in "$src"/games/*/game.cfg; do
            cfg=${cfg%/game.cfg}
            games+=("${cfg##*/}")
        done
        # configured <the configure's log> <game>: CMake says it found no
        # translated code for the game.
        configured() {
            if ! grep -q " $2: $configure_says" "$1" || grep -q "translated code found\|translated code too" "$1"; then
                echo "$2: CMake found translated code" >&2
                exit 1
            fi
        }
        # keep <the built program> <game>: the program, once it carries the
        # words of the build with no translated code, stripped.
        keep() {
            if [ -n "$program_says" ] && ! LC_ALL=C grep -qa "$program_says" "$1"; then
                echo "$2's program holds translated code: refused" >&2
                exit 1
            fi
            cp "$1" "$out/$2"
            strip "$out/$2"
        }
        start=$(date +%s)
        if [ "$together" = yes ]; then
            # Every game in one folder, as the project's releases are built
            # (tools/release/lib.sh), with an empty folder of translations,
            # as it gives with NO_GAME_CODE=1.
            cmake -S "$src" -B "$build/games" -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAMES="${games[*]}" \
                -DGAMES_OUT="$build/programs" -DWORK_DIR="$build/no-game-code" \
                "${fetched_parts[@]}" ${system_parts[@]+"${system_parts[@]}"} ${online_parts[@]+"${online_parts[@]}"} \
                > "$build/configure.log" || { cat "$build/configure.log" >&2; exit 1; }
            for game in "${games[@]}"; do
                configured "$build/configure.log" "$game"
            done
            cmake --build "$build/games" --target "${games[@]}"
            for game in "${games[@]}"; do
                keep "$build/programs/$game/$game" "$game"
            done
        else
            # ccache, where there is one, shares what every game's program
            # compiles alike between them.
            launcher=()
            if command -v ccache > /dev/null; then
                export CCACHE_DIR=$build/ccache
                launcher=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
            fi
            first=
            for game in "${games[@]}"; do
                cmake -S "$src" -B "$build/game-$game" -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAME="$game" \
                    "${fetched_parts[@]}" ${system_parts[@]+"${system_parts[@]}"} ${launcher[@]+"${launcher[@]}"} \
                    > "$build/$game-configure.log" || { cat "$build/$game-configure.log" >&2; exit 1; }
                configured "$build/$game-configure.log" "$game"
                cmake --build "$build/game-$game" --target "$game"
                keep "$build/game-$game/$game" "$game"
                if [ -z "$first" ]; then
                    # (the launcher's parts the first game's configure downloaded,
                    # which the others' take from it: its folder is kept)
                    first=$game
                    for part in $launcher_parts; do
                        fetched_parts+=(-DFETCHCONTENT_SOURCE_DIR_"$(tr '[:lower:]' '[:upper:]' <<< "$part")"="$build/game-$game/_deps/$part-src")
                    done
                else
                    rm -rf "$build/game-$game"
                fi
            done
        fi
        count=${#games[@]}
        echo "built $count programs in $(( $(date +%s) - start )) s, in $(( $(du -sk "$build" | cut -f1) / 1024 )) MB"

        # Each starts with no display and lists its features, as upstream's CI
        # starts the programs it builds: a list, which every game has.
        for game in "${games[@]}"; do
            if ! "$out/$game" --list-features > "$build/features" || [ ! -s "$build/features" ]; then
                echo "$game's program does not start" >&2
                exit 1
            fi
        done

        # The licences, as the project's release archives carry them
        # (tools/release/lib.sh's add_notices), but for the launcher's, which
        # is not here, and SDL's but for Linux (the BSDs' programs use the
        # system's SDL 3), and with libarchive's and the sound decoders',
        # which are built in.
        cp "$src/LICENSE" "$licenses/LICENSE.txt"
        cp "$src/THIRD_PARTY_NOTICES.md" "$licenses/"
        cp "$libarchive/COPYING" "$licenses/licenses/libarchive-BSD-2-Clause.txt"
        if [ -f "$src/third_party/neogeo-launcher/LICENSE" ]; then
            cp "$src/third_party/neogeo-launcher/LICENSE" "$licenses/licenses/neogeo-launcher-MIT.txt"
        fi
        # (the fonts the programs have letters of: the in-game menu's Korean
        # ones, Galmuri's, those of Neogecomp's and Spelunkomp's text over the
        # game, Inter's and Jersey 10's, and those of Spelunkomp's touch
        # controls, Anybody's)
        third_party=${kit}third_party
        for font in "$src/${kit}recomp-common"/*-OFL.txt "$src/$third_party"/*-OFL.txt; do
            [ ! -f "$font" ] || cp "$font" "$licenses/licenses/"
        done
        if [ "$records" = yes ]; then
            cp "$faac/COPYING" "$licenses/licenses/FAAC-LGPL-2.1.txt"
            {
                for f in minih264e minimp4; do
                    echo "$f ($third_party/$f.h):"
                    awk 'NR > 3 && /^\*\//{exit} NR > 3' "$src/$third_party/$f.h" | tr -d '\r'
                    echo
                done
            } > "$licenses/licenses/video-encoders.txt"
            {
                echo "stb_vorbis ($third_party/stb_vorbis.c):"
                sed -n '/^ALTERNATIVE A - MIT License/,$p' "$src/$third_party/stb_vorbis.c"
                for f in dr_flac dr_mp3 dr_wav; do
                    echo
                    echo "$f ($third_party/$f.h):"
                    sed -n '/^ALTERNATIVE 1 - Public Domain/,$p' "$src/$third_party/$f.h"
                done
            } > "$licenses/licenses/sound-decoders.txt"
        fi
        while read -r library _ licence file _; do
            cp "$id-$library"/*/"$file" "$licenses/licenses/$library-$licence.txt"
        done < <(libraries)
        if [ -n "${RECOMP_FOR:-}" ]; then
            cp "$sdl/LICENSE.txt" "$licenses/licenses/SDL3.txt"
        else
            cp "$patch_file" "$licenses/"
        fi
        libarchive_url=$(fetched "$src/${kit}recomp-common/archive.cmake" libarchive | sed -n 1p)
        {
            echo "$name $version's game programs, built by OSD/OS (scripts/build-recomp-bsd.sh)"
            echo "from $repo at tag v$version, commit $commit,"
            echo "with no translated game code (NO_GAME_CODE=1: each program runs the player's"
            echo "ROM set on the project's interpreters) and without the launcher."
            echo
            if [ -n "${RECOMP_FOR:-}" ]; then
                echo "Built for OSD/OS's Linux arm64 package, which $name's releases have no"
                echo "archive for. The source of these programs is that tag, unchanged. SDL $RECOMP_SDL_VERSION"
                echo "(the zlib License, licenses/SDL3.txt) is built in unchanged from"
                echo "https://github.com/libsdl-org/SDL/releases/download/release-$RECOMP_SDL_VERSION/SDL3-$RECOMP_SDL_VERSION.tar.gz."
            else
                echo "Modified by OSD/OS: $id-bsd.patch, beside this file and in OSD/OS's"
                echo "source (scripts/$id-bsd.patch, https://github.com/mehmetraif/OSD-OS),"
                echo "changes the source before the build so that it builds and runs on FreeBSD"
                echo "and OpenBSD. Its header lists each change. The source of these programs is"
                echo "that tag with that patch applied."
            fi
            if [ -n "$online" ]; then
                echo
                echo "The project's releases of this version keep the version before's programs of"
                echo "some games, and all of them go by that version online. So do these programs,"
                echo "known online as $online: $repo/tree/v$online"
            fi
            echo
            echo "$name is under the GNU General Public License, version 3 (LICENSE.txt)."
            echo "The code built into it from other projects is listed in THIRD_PARTY_NOTICES.md,"
            echo "with the licences its release carries in licenses/. libarchive's .rar readers"
            echo "(BSD-2-Clause) are built in unchanged from"
            if [ "$records" = yes ]; then
                echo "$libarchive_url,"
                echo "and FAAC (LGPL-2.1) from"
                echo "$(fetched "$src/CMakeLists.txt" faac | sed -n 1p)."
            else
                echo "$libarchive_url."
            fi
            while read -r library file licence _; do
                echo "$library ($licence) is built in unchanged from"
                echo "$(fetched "$src/$file" "$library" | sed -n 1p)."
            done < <(libraries)
        } > "$licenses/SOURCE.txt"
        rm -rf "$build" "$id-src" "$id-faac" "$id-libarchive" "$id-sdl"
        while read -r library _; do
            rm -rf "${id:?}-$library"
        done < <(libraries)
        echo "$name v$version (${commit:0:8}), no game code: $count programs in $out," \
             "$(( $(du -sk "$out" | cut -f1) / 1024 )) MB" ;;
    *)
        echo "$usage" >&2
        exit 2 ;;
esac
