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
# the archives of what every game's program compiles in from others, each from
# the address and held to the SHA-256 the source's CMake pins (one already
# there with that SHA-256 is kept): FAAC's, for its video recording's sound,
# into faac-src.tar.gz; libarchive's, for its .rar readers, into
# libarchive-src.tar.xz, kept as libarchive-src.tar.gz too (OpenBSD's tar
# reads no xz); and stb's, for its readers of the player's own pictures, into
# stb-src.tar.gz. build unpacks them and removes the archives, applies
# scripts/cps2recomp-bsd.patch (with patch --fuzz=0, a dry run first: the
# build stops if it does not apply), and builds the games' programs in one
# folder, as CPS-2 Recomp's own releases are (GAMES), so that what they share
# is compiled once, with the system's compiler, CMake, Ninja, Python 3, zlib
# and SDL 3 (the system's package; CMAKE_PREFIX_PATH where it is elsewhere).
# Each program must carry the words the build with no translated code gives
# it, is stripped, and is started with no display as upstream's CI starts it
# (--list-features). The two are apart because a BSD's virtual machine builds
# from the archives its host downloaded, as FinalBurn Neo's cores are
# (scripts/build-fbneo-cores.sh).
#
# The licences' folder gets CPS-2 Recomp's licence (LICENSE.txt, GPL-3.0),
# its THIRD_PARTY_NOTICES.md, the licences of the code built in from others
# (licenses/: FAAC's LGPL-2.1, libarchive's BSD-2-Clause, stb's MIT, the
# sound decoders' and video encoders' statements, and the SIL Open Font
# License of the fonts whose letters the programs draw), OSD/OS's patch, and
# SOURCE.txt, which names the source: the tag, the commit and the patch.
set -euo pipefail

usage="usage: build-cps2recomp.sh download | build <folder for the programs> <folder for the licences>"
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source-path=SCRIPTDIR source=engines.env
. "$here/engines.env"
version=$CPS2RECOMP_VERSION
commit=$CPS2RECOMP_COMMIT
source_archive="cps2recomp-src.tar.gz"
patch_file=$here/cps2recomp-bsd.patch

# What the source downloads and builds into every game's program, a line
# each: the library, the file of the source that names its archive, its
# licence's name, that licence's file in the archive, and the address the
# archive's has to look like. Kept as <library>-src.tar.gz.
libraries() {
    printf '%s\n' "faac CMakeLists.txt LGPL-2.1 COPYING https://*/faac/*.tar.gz" \
        "libarchive recomp-common/archive.cmake BSD-2-Clause COPYING https://*/libarchive/*.tar.xz" \
        "stb recomp-common/own_pictures.cmake MIT LICENSE https://*/stb/*.tar.gz"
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
        # Each library as the source's CMake downloads it, from the same
        # address and held to the same SHA-256.
        archives=$source_archive
        while read -r library file _ _ pattern; do
            pinned=$(fetched "$work/src/$file" "$library")
            url=$(sed -n 1p <<< "$pinned")
            sum=$(sed -n 2p <<< "$pinned")
            # shellcheck disable=SC2254 # (the pattern is one)
            case "$url" in
                $pattern) ;;
                *) echo "$file's archive for $library is not $library's: $url" >&2; exit 1 ;;
            esac
            [ "$(wc -l <<< "$pinned")" -eq 2 ] && [ "${#sum}" -eq 64 ] ||
                { echo "$file names no one archive and SHA-256 for $library" >&2; exit 1; }
            archive=$library-src.tar.${pattern##*.}
            # (the gzip'd one is made again from the .xz below)
            [ "${archive##*.}" = gz ] || rm -f "$library-src.tar.gz"
            if [ ! -f "$archive" ] || [ "$(sha256_of "$archive")" != "$sum" ]; then
                curl -fsSL --retry 3 -o "$archive" "$url"
            fi
            if [ "$(sha256_of "$archive")" != "$sum" ]; then
                echo "$url is not the archive $file pins (SHA-256 $sum)" >&2
                rm -f "$archive"
                exit 1
            fi
            if [ "${archive##*.}" = xz ]; then
                xz -dc "$archive" | gzip -n > "$library-src.tar.gz"
            fi
            archives+=", $library-src.tar.gz"
        done < <(libraries)
        echo "CPS-2 Recomp v$version (${commit:0:8}): $archives" ;;
    build)
        out=${2:?$usage}
        licenses=${3:?$usage}
        mkdir -p "$out" "$licenses/licenses"
        out=$(cd "$out" && pwd)
        licenses=$(cd "$licenses" && pwd)
        build=$PWD/cps2recomp-build
        rm -rf "$build"
        mkdir -p "$build"
        while read -r library _; do
            [ -f "$library-src.tar.gz" ] ||
                { echo "$library-src.tar.gz is not here: build-cps2recomp.sh download first" >&2; exit 1; }
        done < <(libraries)
        src=$(unpack "$source_archive" cps2recomp-src)
        src=$(cd "$src" && pwd)
        # The libraries' source, given to CMake so that it downloads none.
        fetched_parts=()
        while read -r library _; do
            folder=$(unpack "$library-src.tar.gz" "cps2recomp-$library")
            fetched_parts+=("-DFETCHCONTENT_SOURCE_DIR_$(tr '[:lower:]' '[:upper:]' <<< "$library")=$(cd "$folder" && pwd)")
            rm -f "$library-src.tar.gz" "$library-src.tar.xz"
        done < <(libraries)
        rm -f "$source_archive"
        [ "$(cat "$src/VERSION")" = "$version" ] || { echo "the source is not CPS-2 Recomp $version" >&2; exit 1; }

        # OSD/OS's changes, made against this tag: all of them or none.
        if ! (cd "$src" && patch -p1 --batch --forward --fuzz=0 --dry-run -i "$patch_file" > /dev/null); then
            echo "scripts/cps2recomp-bsd.patch does not apply to CPS-2 Recomp v$version: it is made against its own tag and must be made again for this one" >&2
            exit 1
        fi
        (cd "$src" && patch -p1 --batch --forward --fuzz=0 -i "$patch_file")

        # ccache, where there is one, shares what is compiled alike for the
        # games made from one game's sources.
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
        count=${#games[@]}
        start=$(date +%s)
        # The build with no translated code: each game's header alone, as
        # tools/release/lib.sh writes it with NO_GAME_CODE=1.
        for game in "${games[@]}"; do
            mkdir -p "$build/no-game-code/$game/gen"
            (cd "$src" && "$python" tools/gamecfg.py --header "$build/no-game-code/$game/gen/game_info.h" "$game")
        done
        # (the commit for the programs' log, marked as OSD/OS's build)
        RECOMP_COMMIT="${commit:0:8}-osdos" cmake -S "$src" -B "$build/games" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release -DGAMES="$(IFS=';'; echo "${games[*]}")" -DGAMES_ROOT="$src/games" \
            -DWORK_ROOT="$build/no-game-code" "${fetched_parts[@]}" \
            ${launcher[@]+"${launcher[@]}"} > "$build/configure.log" ||
            { cat "$build/configure.log" >&2; exit 1; }
        for game in "${games[@]}"; do
            if ! grep -q "cps2recomp: $game: no translated code yet (interpreter only)" "$build/configure.log" ||
                grep -q "cps2recomp: $game: translated code found" "$build/configure.log"; then
                echo "$game: CMake found translated code" >&2
                exit 1
            fi
        done
        cmake --build "$build/games" --target "${games[@]}"
        for game in "${games[@]}"; do
            if ! LC_ALL=C grep -qa "cps2recomp: built with no translated code" "$build/games/$game"; then
                echo "$game's program holds translated code: refused" >&2
                exit 1
            fi
            cp "$build/games/$game" "$out/$game"
            strip "$out/$game"
        done
        echo "built $count programs in $(( $(date +%s) - start )) s, in $(( $(du -sk "$build" | cut -f1) / 1024 )) MB"

        # Each starts with no display and lists its features, as upstream's CI
        # starts the programs it builds: a list, whatever is on it, as no one
        # feature is every game's (a home cartridge's has no free play). All
        # of them, so that the log names every one that does not start.
        failed=()
        for game in "${games[@]}"; do
            if ! "$out/$game" --list-features > "$build/features" || [ ! -s "$build/features" ]; then
                failed+=("$game")
            fi
        done
        if [ ${#failed[@]} -gt 0 ]; then
            echo "programs that do not start: ${failed[*]}" >&2
            exit 1
        fi

        # The licences, as CPS-2 Recomp's release archives carry them
        # (tools/release/lib.sh's add_notices), but for the launcher's and
        # SDL's, neither of which is here (the system's SDL 3 is used).
        cp "$src/LICENSE" "$licenses/LICENSE.txt"
        cp "$src/THIRD_PARTY_NOTICES.md" "$licenses/"
        while read -r library _ licence file _; do
            case "$library" in faac) name=FAAC ;; *) name=$library ;; esac
            cp "cps2recomp-$library"/*/"$file" "$licenses/licenses/$name-$licence.txt"
        done < <(libraries)
        # (the fonts the programs have letters of: the in-game menu's Korean
        # ones, Galmuri's, and those of the text over the game, Inter's and
        # Jersey 10's)
        find "$src/recomp-common" "$src/port" -maxdepth 1 -name '*-OFL.txt' -exec cp {} "$licenses/licenses/" \;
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
            echo "with the licences its release carries in licenses/."
            while read -r library file licence _; do
                echo "$library ($licence) is built in unchanged from"
                echo "$(fetched "$src/$file" "$library" | sed -n 1p)."
            done < <(libraries)
        } > "$licenses/SOURCE.txt"
        rm -rf "$build" cps2recomp-src
        while read -r library _; do
            rm -rf "cps2recomp-$library"
        done < <(libraries)
        echo "CPS-2 Recomp v$version (${commit:0:8}), no game code: $count programs in $out," \
             "$(( $(du -sk "$out" | cut -f1) / 1024 )) MB" ;;
    *)
        echo "$usage" >&2
        exit 2 ;;
esac
