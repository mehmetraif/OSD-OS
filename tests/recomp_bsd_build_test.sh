#!/bin/bash
# scripts/build-recomp-bsd.sh, the BSD packages' build of the recomp engines'
# game programs with no game code, on a stand-in of a project's source (two
# games, the files whose licences the script gathers) with stand-ins for
# git, curl, CMake and strip: Neogecomp's in full, then what Spelunkomp's
# (no video recording and no soundtrack of a CD, so no FAAC, libchdr, libogg
# and libvorbis; the version its patch says its releases go by online) and
# SF3comp's (its kit in cps3recomp/, a folder per game, no folder of
# translations to give, no words in its programs, its launcher's parts
# downloaded once) do otherwise. The list of
# engines it builds. The download: the tag fetched and refused when its commit isn't
# engines.env's, FAAC's archive from the address the source's CMakeLists.txt
# names and held to its SHA-256, libarchive's from the address
# recomp-common/archive.cmake names (an xz archive, kept as a gzip'd one
# too), libchdr's, libogg's and libvorbis's from port/libchdr.cmake's and
# port/vorbis.cmake's and stb's from recomp-common/own_pictures.cmake's first,
# each named after the engine, one already there kept.
# The build: a patch of the test's own beside the script put in first, the
# games configured together with an empty folder of translations and the
# libraries' unpacked sources, built, stripped and started, the licences
# and SOURCE.txt, the archives and work folders removed; CMake finding
# translated code, a program without the words the build with no translated
# code gives it, a patch that does not apply and archives not downloaded
# refused; and the usage for no engine and one it doesn't build. For Linux
# arm64 (RECOMP_FOR=linux-arm64): the engines whose release has no archive
# for it, SDL's release archive downloaded too, no patch, a static SDL built
# first and each game linked to it and to the compiler's libraries
# statically, SDL's licence and SOURCE.txt.
#
#   recomp_bsd_build_test.sh <path to build-recomp-bsd.sh>
set -euo pipefail

source_dir=$(cd "$(dirname "$1")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

failures=0
check() {
    local name=$1 expected=$2 actual=$3
    if [ "$expected" == "$actual" ]; then
        echo "PASS: $name"
    else
        echo "FAIL: $name"
        diff <(printf '%s\n' "$expected") <(printf '%s\n' "$actual") || true
        failures=$((failures + 1))
    fi
}

# The script beside its engines.env and a patch of the test's own.
mkdir -p "$work/scripts" "$work/bin" "$work/run"
cp "$source_dir/build-recomp-bsd.sh" "$source_dir/engines.env" "$work/scripts/"
script="$work/scripts/build-recomp-bsd.sh"
# shellcheck source-path=SCRIPTDIR source=../scripts/engines.env
. "$work/scripts/engines.env"
cat > "$work/scripts/test-bsd.patch" << 'EOF'
The test's patch: a header before the hunks, as OSD/OS's has.

--- a/features
+++ b/features
@@ -1,3 +1,3 @@
 debug_menu
-free_play unpatched
+free_play patched
 widescreen
EOF
for engine in neogecomp spelunkomp sf3comp; do
    cp "$work/scripts/test-bsd.patch" "$work/scripts/$engine-bsd.patch"
done
# Spelunkomp's gives the version its releases go by online too.
printf -- '--- a/VERSION\n+++ b/VERSION\n@@ -1 +1,2 @@\n %s\n+0.0.9-beta.1\n' "$SPELUNKOMP_VERSION" \
    >> "$work/scripts/spelunkomp-bsd.patch"

check "the engines it builds" "neogecomp
spelunkomp
sf3comp" "$(bash "$script" list)"

# FAAC's archive as GitHub serves a tag's: one folder, its COPYING in it.
mkdir -p "$work/faac/faac-faac-2.2"
echo "GNU LESSER GENERAL PUBLIC LICENSE Version 2.1" > "$work/faac/faac-faac-2.2/COPYING"
tar -czf "$work/faac.tar.gz" -C "$work/faac" faac-faac-2.2
faac_sum=$(sha256sum "$work/faac.tar.gz" | cut -d' ' -f1)
faac_url=https://github.com/knik0/faac/archive/refs/tags/faac-2.2.tar.gz
# libarchive's release archive: an xz one, one folder, its COPYING in it.
mkdir -p "$work/libarchive/libarchive-3.8.9"
echo "The libarchive distribution as a whole is Copyright by Tim Kientzle" > "$work/libarchive/libarchive-3.8.9/COPYING"
tar -cJf "$work/libarchive.tar.xz" -C "$work/libarchive" libarchive-3.8.9
libarchive_sum=$(sha256sum "$work/libarchive.tar.xz" | cut -d' ' -f1)
libarchive_url=https://github.com/libarchive/libarchive/releases/download/v3.8.9/libarchive-3.8.9.tar.xz
# libchdr's, libogg's, libvorbis's and stb's: one folder each, its licence
# in it.
library() {
    mkdir -p "$work/$1/$2"
    echo "$1's ${4:-BSD} licence" > "$work/$1/$2/$3"
    tar -czf "$work/$1.tar.gz" -C "$work/$1" "$2"
    sha256sum "$work/$1.tar.gz" | cut -d' ' -f1
}
libchdr_sum=$(library libchdr libchdr-47d7941 LICENSE.txt)
libchdr_url=https://github.com/rtissera/libchdr/archive/47d7941.tar.gz
libogg_sum=$(library libogg libogg-1.3.5 COPYING)
libogg_url=https://github.com/xiph/ogg/releases/download/v1.3.5/libogg-1.3.5.tar.gz
libvorbis_sum=$(library libvorbis libvorbis-1.3.7 COPYING)
libvorbis_url=https://github.com/xiph/vorbis/releases/download/v1.3.7/libvorbis-1.3.7.tar.gz
stb_sum=$(library stb stb-2186693 LICENSE MIT)
stb_url=https://github.com/nothings/stb/archive/2186693.tar.gz

# Neogecomp's source as the tag has it, for what the script reads: two
# games, its version, the files whose licences it gathers (the encoders'
# statements after their header's first three lines, the decoders' from
# their licence's first line, the sets' tables' licence), FAAC's address and
# SHA-256 in CMakeLists.txt among other lines, libarchive's in
# recomp-common/archive.cmake, libchdr's, libogg's and libvorbis's in port/,
# stb's in recomp-common/own_pictures.cmake with a second address after the
# first, and the licences of the fonts its letters are from. What the
# stand-in CMake builds from it:
# `features`, which the test's patch changes, `kind`, the words in the
# program, and `configure`, what its configure says, GAME for the game's id.
# standin_source <folder> [<engine>]: Spelunkomp's has no FAAC, no encoders,
# no decoders and no port/, and a font's licence in third_party/; SF3comp's
# has its kit in cps3recomp/, other words, no stb, and `launcher-parts`, what
# its configure downloads for the launcher; both have the licence of the font
# their in-game menu's Korean letters are from.
standin_source() {
    local s=$1 engine=${2:-neogecomp} kit=
    [ "$engine" != sf3comp ] || kit=cps3recomp/
    mkdir -p "$s/games/aaa" "$s/games/bbb" "$s/${kit}third_party" "$s/${kit}recomp-common"
    echo "rom_set = aaa" > "$s/games/aaa/game.cfg"
    echo "rom_set = bbb" > "$s/games/bbb/game.cfg"
    case "$engine" in
        neogecomp) echo "$NEOGECOMP_VERSION" ;;
        spelunkomp) echo "$SPELUNKOMP_VERSION" ;;
        sf3comp) echo "$SF3COMP_VERSION" ;;
    esac > "$s/VERSION"
    echo "GNU GENERAL PUBLIC LICENSE Version 3" > "$s/LICENSE"
    echo "# Third-party notices" > "$s/THIRD_PARTY_NOTICES.md"
    if [ "$engine" = neogecomp ]; then
        mkdir -p "$s/third_party/neogeo-launcher"
        echo "MIT License" > "$s/third_party/neogeo-launcher/LICENSE"
        mkdir -p "$s/port"
        printf '    FetchContent_Declare(libchdr\n        URL %s\n        URL_HASH SHA256=%s\n        EXCLUDE_FROM_ALL)\n' \
            "$libchdr_url" "$libchdr_sum" > "$s/port/libchdr.cmake"
        printf 'FetchContent_Declare(libogg\n    URL %s\n    URL_HASH SHA256=%s\n    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)\nFetchContent_Declare(libvorbis\n    URL %s\n    URL_HASH SHA256=%s\n    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)\n' \
            "$libogg_url" "$libogg_sum" "$libvorbis_url" "$libvorbis_sum" > "$s/port/vorbis.cmake"
        for font in Inter Jersey10; do
            echo "SIL OPEN FONT LICENSE Version 1.1" > "$s/recomp-common/$font-OFL.txt"
        done
    fi
    if [ "$engine" != sf3comp ]; then
        printf 'FetchContent_Declare(stb\n    URL %s\n        https://codeload.github.com/nothings/stb/tar.gz/2186693\n    URL_HASH SHA256=%s\n    DOWNLOAD_EXTRACT_TIMESTAMP ON)\n' \
            "$stb_url" "$stb_sum" > "$s/recomp-common/own_pictures.cmake"
    fi
    if [ "$engine" = spelunkomp ]; then
        echo "SIL OPEN FONT LICENSE Version 1.1" > "$s/third_party/Anybody-OFL.txt"
    fi
    echo "SIL OPEN FONT LICENSE Version 1.1" > "$s/${kit}recomp-common/Galmuri-OFL.txt"
    echo 'find_package(ZLIB REQUIRED)' > "$s/CMakeLists.txt"
    if [ "$engine" != spelunkomp ]; then
        for f in minih264e minimp4; do
            printf '#ifndef X\n#define X\n/*\n    %s statement\n*/\ncode\n' "$f" > "$s/${kit}third_party/$f.h"
        done
        printf 'code\nALTERNATIVE A - MIT License\nstb text\n' > "$s/${kit}third_party/stb_vorbis.c"
        for f in dr_flac dr_mp3 dr_wav; do
            printf 'code\nALTERNATIVE 1 - Public Domain\n%s text\n' "$f" > "$s/${kit}third_party/$f.h"
        done
        printf 'FetchContent_Declare(faac\n    URL %s\n    URL_HASH SHA256=%s\n    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)\nFetchContent_MakeAvailable(faac)\n' \
            "$faac_url" "$faac_sum" >> "$s/CMakeLists.txt"
    fi
    printf 'if(RECOMP_ARCHIVE_RAR)\n    FetchContent_Declare(libarchive\n        URL %s\n        URL_HASH SHA256=%s\n        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)\nendif()\n' \
        "$libarchive_url" "$libarchive_sum" > "$s/${kit}recomp-common/archive.cmake"
    printf 'debug_menu\nfree_play unpatched\nwidescreen\n' > "$s/features"
    if [ "$engine" = sf3comp ]; then
        echo "no words" > "$s/kind"
        echo "sf3comp: GAME: no translated code of its own (interpreter, or registered code)" > "$s/configure"
        echo "imgui inter" > "$s/launcher-parts"
    else
        echo "interpreted build: no translated code" > "$s/kind"
        echo "GAME: interpreted build: no translated code in" > "$s/configure"
    fi
}
standin_source "$work/source"

# git clones the stand-in, says the commit STANDIN_COMMIT and archives the
# clone as git archive does, under the prefix; curl copies STANDIN_FAAC, or
# STANDIN_LIBARCHIVE for libarchive's address and the test's own archive for
# SDL's, libchdr's, libogg's, libvorbis's and stb's.
# Both, CMake's configure and strip write what they were given to $CALLS,
# the run's folder written "." and ccache's launcher left out. CMake's
# configure says what the source's `configure` says, for each game of GAMES
# or for GAME, once the folder of
# translations, where it is given one, is there and empty and the unpacked
# sources it is given are there; the launcher's parts it is not given it
# downloads into the build's _deps, which it writes to $CALLS. Its build of
# targets, the games' ids, writes each game's program, named by its id, in
# GAMES_OUT's folder of the game where that is given, which has the source's
# `kind` in it and lists its `features`, and then, as the real programs' lists run to tens
# of kilobytes, more than a pipe holds: a check that stops reading at the
# feature it looks for fails it.
cat > "$work/bin/git" << 'EOF'
#!/bin/bash
set -euo pipefail
args=("$@")
dir=
if [ "${args[0]}" = -c ]; then args=("${args[@]:2}"); fi
if [ "${args[0]}" = -C ]; then dir=${args[1]}; args=("${args[@]:2}"); fi
case "${args[0]}" in
    clone)
        echo "git ${args[*]}" >> "$CALLS"
        cp -R "$STANDIN_SOURCE" "${args[$((${#args[@]} - 1))]}" ;;
    rev-parse) echo "$STANDIN_COMMIT" ;;
    archive)
        prefix=$(printf '%s\n' "${args[@]}" | sed -n 's|^--prefix=\(.*\)/$|\1|p')
        tmp=$(mktemp -d)
        cp -R "$dir" "$tmp/$prefix"
        tar -cf - -C "$tmp" "$prefix"
        rm -rf "$tmp" ;;
esac
EOF
cat > "$work/bin/curl" << 'EOF'
#!/bin/bash
echo "curl $*" >> "$CALLS"
out= from=$STANDIN_FAAC
while [ $# -gt 0 ]; do
    if [ "$1" = -o ]; then out=$2; shift; fi
    case "$1" in
        */libarchive/*) from=$STANDIN_LIBARCHIVE ;;
        */libsdl-org/*) from=$STANDIN_SDL ;;
        */libchdr/*) from=$STANDIN_DISC/libchdr.tar.gz ;;
        */ogg/*) from=$STANDIN_DISC/libogg.tar.gz ;;
        */vorbis/*) from=$STANDIN_DISC/libvorbis.tar.gz ;;
        */stb/*) from=$STANDIN_DISC/stb.tar.gz ;;
    esac
    shift
done
cp "$from" "$out"
EOF
cat > "$work/bin/cmake" << 'EOF'
#!/bin/bash
set -euo pipefail
if [ "$1" = --build ]; then
    . "$2/standin"
    if [ -n "${sdl_prefix:-}" ]; then
        # SDL's: installed, its CMake package where the games' configure
        # looks for it.
        [ "$3 $4" = "--target install" ]
        mkdir -p "$sdl_prefix/lib/cmake/SDL3"
        echo "SDL3 config" > "$sdl_prefix/lib/cmake/SDL3/SDL3Config.cmake"
        echo "cmake $*" | sed "s|$PWD/|./|g" >> "$CALLS"
        exit 0
    fi
    [ "$3 ${*:4}" = "--target $games" ]
    for game in $games; do
        program=$2/$game
        if [ -n "$games_out" ]; then
            mkdir -p "$games_out/$game"
            program=$games_out/$game/$game
        fi
        {
            echo '#!/bin/sh'
            echo "# $(cat "$src/kind")"
            echo "[ \"\$1\" = --list-features ] || exit 1"
            sed "s/^/echo $game /" "$src/features"
            echo "yes 'a feature' | head -n 20000"
        } > "$program"
        chmod +x "$program"
    done
    exit 0
fi
echo "cmake $*" |
    sed -e "s| -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache||" -e "s|$PWD/|./|g" >> "$CALLS"
if grep -q "SDL 3's stand-in" "$2/CMakeLists.txt"; then
    mkdir -p "$4"
    for arg in "$@"; do
        case "$arg" in -DCMAKE_INSTALL_PREFIX=*) echo "sdl_prefix=${arg#-DCMAKE_INSTALL_PREFIX=}" > "$4/standin" ;; esac
    done
    exit 0
fi
translations= games_out= given=()
for arg in "$@"; do
    case "$arg" in
        -DGAME=*) games=${arg#-DGAME=} ;;
        -DGAMES=*) games=${arg#-DGAMES=} ;;
        -DGAMES_OUT=*) games_out=${arg#-DGAMES_OUT=} ;;
        -DWORK_DIR=*) translations=${arg#-DWORK_DIR=} ;;
        -DFETCHCONTENT_SOURCE_DIR_*=*) given+=("${arg#-DFETCHCONTENT_SOURCE_DIR_}") ;;
    esac
done
src=$2 dir=$4
[ -z "$translations" ] || { [ -d "$translations" ] && [ -z "$(ls -A "$translations")" ]; }
for part in "${given[@]}"; do
    [ -f "${part#*=}/COPYING" ] || [ -f "${part#*=}/LICENSE.txt" ] || [ -f "${part#*=}/LICENSE" ]
done
mkdir -p "$dir"
for part in $(cat "$src/launcher-parts" 2> /dev/null); do
    if ! printf '%s\n' "${given[@]}" | grep -qi "^$part="; then
        mkdir -p "$dir/_deps/$part-src"
        echo "$part's licence" > "$dir/_deps/$part-src/LICENSE.txt"
        echo "download $part" >> "$CALLS"
    fi
done
printf 'src=%s\ngames="%s"\ngames_out=%s\n' "$src" "$games" "$games_out" > "$dir/standin"
for game in $games; do
    echo "-- $(sed "s/GAME/$game/" "$src/configure") $translations/$game/gen"
done
EOF
cat > "$work/bin/strip" << 'EOF'
#!/bin/sh
echo "strip $*" | sed "s|$PWD/|./|g" >> "$CALLS"
EOF
chmod +x "$work/bin/git" "$work/bin/curl" "$work/bin/cmake" "$work/bin/strip"
export PATH="$work/bin:$PATH" CALLS="$work/run/calls" STANDIN_SOURCE="$work/source" STANDIN_FAAC="$work/faac.tar.gz" \
    STANDIN_LIBARCHIVE="$work/libarchive.tar.xz" STANDIN_DISC="$work"
cd "$work/run"
engine=neogecomp
download() {
    : > "$CALLS"
    STANDIN_COMMIT=$1 bash "$script" "$engine" download > /dev/null 2> "$work/run/err"
}
build() {
    : > "$CALLS"
    rm -rf out
    bash "$script" "$engine" build "out/lib/osdos/$engine" "out/share/osdos/$engine" > "$work/run/build.log" 2>&1
}

# The download.
if download 0123456789abcdef0123456789abcdef01234567; then status=0; else status=$?; fi
check "a tag that isn't engines.env's commit refused" "1 no archive" \
    "$status $([ -e neogecomp-src.tar.gz ] && echo archive || echo no archive)"
grep -q "is commit 0123456789abcdef0123456789abcdef01234567, not $NEOGECOMP_COMMIT" "$work/run/err" ||
    { echo "FAIL: the refusal names both commits"; cat "$work/run/err"; failures=$((failures + 1)); }

download "$NEOGECOMP_COMMIT"
check "the tag fetched, and each library from the address its file in the source names" \
    "git clone -q --depth 1 --branch v$NEOGECOMP_VERSION https://github.com/tmcleroy/neogecomp.git
curl -fsSL --retry 3 -o neogecomp-libarchive.tar.xz $libarchive_url
curl -fsSL --retry 3 -o neogecomp-faac.tar.gz $faac_url
curl -fsSL --retry 3 -o neogecomp-libchdr.tar.gz $libchdr_url
curl -fsSL --retry 3 -o neogecomp-libogg.tar.gz $libogg_url
curl -fsSL --retry 3 -o neogecomp-libvorbis.tar.gz $libvorbis_url
curl -fsSL --retry 3 -o neogecomp-stb.tar.gz $stb_url" "$(sed 's| /[^ ]*$||' "$CALLS")"
check "the source archived under one folder" "neogecomp/VERSION" \
    "$(tar -tzf neogecomp-src.tar.gz | grep VERSION)"
check "libarchive's archive kept as a gzip'd one too" "libarchive-3.8.9/COPYING" \
    "$(tar -tzf neogecomp-libarchive.tar.gz | grep COPYING)"
download "$NEOGECOMP_COMMIT"
check "the libraries' archives already there with their SHA-256 kept" "git clone" "$(cut -d' ' -f1,2 "$CALLS")"

echo "not FAAC" > "$work/other.tar.gz"
rm neogecomp-faac.tar.gz
if STANDIN_FAAC="$work/other.tar.gz" download "$NEOGECOMP_COMMIT"; then status=0; else status=$?; fi
check "an archive that isn't the one CMakeLists.txt pins refused and removed" "1 no archive" \
    "$status $([ -e neogecomp-faac.tar.gz ] && echo archive || echo no archive)"
rm neogecomp-libarchive.tar.xz
if STANDIN_LIBARCHIVE="$work/other.tar.gz" download "$NEOGECOMP_COMMIT"; then status=0; else status=$?; fi
check "a libarchive archive that isn't the one archive.cmake pins refused and removed" "1 no archive" \
    "$status $([ -e neogecomp-libarchive.tar.xz ] && echo archive || echo no archive)"
sed "s/$libogg_sum/$libchdr_sum/" "$work/source/port/vorbis.cmake" > "$work/vorbis.cmake"
mkdir "$work/ogg"
cp -R "$work/source/." "$work/ogg"
cp "$work/vorbis.cmake" "$work/ogg/port/"
if STANDIN_SOURCE="$work/ogg" download "$NEOGECOMP_COMMIT"; then status=0; else status=$?; fi
check "a libogg archive that isn't the one vorbis.cmake pins refused and removed" "1 no archive" \
    "$status $([ -e neogecomp-libogg.tar.gz ] && echo archive || echo no archive)"
rm -rf neogecomp-*.tar.gz neogecomp-*.tar.xz "$work/ogg"

# The build, without the archives first.
if build; then status=0; else status=$?; fi
check "the build refused before the download" "1 neogecomp-src.tar.gz is not here" \
    "$status $(grep -o 'neogecomp-src.tar.gz is not here' "$work/run/build.log")"
download "$NEOGECOMP_COMMIT"
build || { echo "FAIL: the build"; cat "$work/run/build.log"; exit 1; }
src=./neogecomp-src/neogecomp build_dir=./neogecomp-build faac=./neogecomp-faac/faac-faac-2.2
libarchive=./neogecomp-libarchive/libarchive-3.8.9
discs="-DFETCHCONTENT_SOURCE_DIR_LIBCHDR=./neogecomp-libchdr/libchdr-47d7941 -DFETCHCONTENT_SOURCE_DIR_LIBOGG=./neogecomp-libogg/libogg-1.3.5 -DFETCHCONTENT_SOURCE_DIR_LIBVORBIS=./neogecomp-libvorbis/libvorbis-1.3.7 -DFETCHCONTENT_SOURCE_DIR_STB=./neogecomp-stb/stb-2186693"
check "the games configured together with no translated code and the libraries' sources, then stripped" \
    "cmake -S $src -B $build_dir/games -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAMES=aaa bbb -DGAMES_OUT=$build_dir/programs -DWORK_DIR=$build_dir/no-game-code -DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE=$libarchive -DFETCHCONTENT_SOURCE_DIR_FAAC=$faac $discs
strip ./out/lib/osdos/neogecomp/aaa
strip ./out/lib/osdos/neogecomp/bbb" "$(cat "$CALLS")"
check "every game's program, from the patched source" "aaa free_play patched
bbb free_play patched" "$(out/lib/osdos/neogecomp/aaa --list-features | grep free_play
    out/lib/osdos/neogecomp/bbb --list-features | grep free_play)"
check "the licences, the patch and SOURCE.txt beside them" "LICENSE.txt
SOURCE.txt
THIRD_PARTY_NOTICES.md
licenses/FAAC-LGPL-2.1.txt
licenses/Galmuri-OFL.txt
licenses/Inter-OFL.txt
licenses/Jersey10-OFL.txt
licenses/libarchive-BSD-2-Clause.txt
licenses/libchdr-BSD-3-Clause.txt
licenses/libogg-BSD-3-Clause.txt
licenses/libvorbis-BSD-3-Clause.txt
licenses/neogeo-launcher-MIT.txt
licenses/sound-decoders.txt
licenses/stb-MIT.txt
licenses/video-encoders.txt
neogecomp-bsd.patch" "$(cd out/share/osdos/neogecomp && find . -type f | sed 's|^\./||' | LC_ALL=C sort)"
check "Neogecomp's licence, the libraries' and the sets' tables' from their archives" "GNU GENERAL PUBLIC LICENSE Version 3
GNU LESSER GENERAL PUBLIC LICENSE Version 2.1
The libarchive distribution as a whole is Copyright by Tim Kientzle
libchdr's BSD licence
libogg's BSD licence
libvorbis's BSD licence
MIT License
stb's MIT licence" \
    "$(cd out/share/osdos/neogecomp && cat LICENSE.txt licenses/FAAC-LGPL-2.1.txt \
        licenses/libarchive-BSD-2-Clause.txt licenses/lib{chdr,ogg,vorbis}-BSD-3-Clause.txt licenses/neogeo-launcher-MIT.txt licenses/stb-MIT.txt)"
check "the encoders' and decoders' statements" "minih264e (third_party/minih264e.h):
    minih264e statement

minimp4 (third_party/minimp4.h):
    minimp4 statement

stb_vorbis (third_party/stb_vorbis.c):
ALTERNATIVE A - MIT License
stb text

dr_flac (third_party/dr_flac.h):
ALTERNATIVE 1 - Public Domain
dr_flac text" "$(cat out/share/osdos/neogecomp/licenses/video-encoders.txt
    sed -n '1,7p' out/share/osdos/neogecomp/licenses/sound-decoders.txt)"
if grep -q "at tag v$NEOGECOMP_VERSION, commit $NEOGECOMP_COMMIT," out/share/osdos/neogecomp/SOURCE.txt &&
    grep -q "^Modified by OSD/OS: neogecomp-bsd.patch" out/share/osdos/neogecomp/SOURCE.txt &&
    grep -qx "$libarchive_url," out/share/osdos/neogecomp/SOURCE.txt &&
    grep -qx "$faac_url." out/share/osdos/neogecomp/SOURCE.txt &&
    grep -qx "$libchdr_url." out/share/osdos/neogecomp/SOURCE.txt &&
    grep -qx "$libogg_url." out/share/osdos/neogecomp/SOURCE.txt &&
    grep -qx "$libvorbis_url." out/share/osdos/neogecomp/SOURCE.txt &&
    grep -qx "stb (MIT) is built in unchanged from" out/share/osdos/neogecomp/SOURCE.txt &&
    grep -qx "$stb_url." out/share/osdos/neogecomp/SOURCE.txt; then
    echo "PASS: SOURCE.txt names the tag, the commit, the patch and the libraries' archives"
else
    echo "FAIL: SOURCE.txt"
    cat out/share/osdos/neogecomp/SOURCE.txt
    failures=$((failures + 1))
fi
check "the archives and the work folders removed" "" \
    "$(ls -d neogecomp-* 2> /dev/null || true)"
cp out/share/osdos/neogecomp/SOURCE.txt "$work/neogecomp-source.txt"

# CMake finding translated code, and a program without the words: refused,
# the game's program not kept.
refused() {
    local name=$1 file=$2 words=$3 message=$4
    rm -rf "$work/changed"
    standin_source "$work/changed"
    echo "$words" > "$work/changed/$file"
    STANDIN_SOURCE="$work/changed" download "$NEOGECOMP_COMMIT"
    if build; then status=0; else status=$?; fi
    check "$name" "1 $message " "$status $(grep -o "$message" "$work/run/build.log") $(ls out/lib/osdos/neogecomp)"
    rm -rf neogecomp-*
}
refused "CMake finding translated code refused" configure "translated build: 2048 blocks" "aaa: CMake found translated code"
refused "a program with translated code refused" kind "translated" "aaa's program holds translated code: refused"

# A patch that does not apply: nothing built.
sed -i 's/unpatched/as it was/' "$work/source/features"
download "$NEOGECOMP_COMMIT"
if build; then status=0; else status=$?; fi
check "a patch that does not apply refused, nothing built" "1 " "$status $(cat "$CALLS")"
grep -q "scripts/neogecomp-bsd.patch does not apply to Neogecomp v$NEOGECOMP_VERSION" "$work/run/build.log" ||
    { echo "FAIL: the refusal says which patch"; cat "$work/run/build.log"; failures=$((failures + 1)); }

# Spelunkomp's: neither FAAC nor a CD's libraries downloaded or given, the
# licences without theirs, the encoders' and the decoders'.
engine=spelunkomp
standin_source "$work/spelunkomp" spelunkomp
STANDIN_SOURCE="$work/spelunkomp" download "$SPELUNKOMP_COMMIT"
check "Spelunkomp's tag fetched, libarchive and stb, nothing else" \
    "git clone -q --depth 1 --branch v$SPELUNKOMP_VERSION https://github.com/tmcleroy/spelunkomp.git
curl -fsSL --retry 3 -o spelunkomp-libarchive.tar.xz $libarchive_url
curl -fsSL --retry 3 -o spelunkomp-stb.tar.gz $stb_url" "$(sed 's| /[^ ]*$||' "$CALLS")"
build || { echo "FAIL: Spelunkomp's build"; cat "$work/run/build.log"; exit 1; }
src=./spelunkomp-src/spelunkomp build_dir=./spelunkomp-build libarchive=./spelunkomp-libarchive/libarchive-3.8.9
check "Spelunkomp's games configured with both, as the version its patch gives" \
    "cmake -S $src -B $build_dir/games -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAMES=aaa bbb -DGAMES_OUT=$build_dir/programs -DWORK_DIR=$build_dir/no-game-code -DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE=$libarchive -DFETCHCONTENT_SOURCE_DIR_STB=./spelunkomp-stb/stb-2186693 -DONLINE_VERSION=0.0.9-beta.1
strip ./out/lib/osdos/spelunkomp/aaa
strip ./out/lib/osdos/spelunkomp/bbb" "$(cat "$CALLS")"
check "Spelunkomp's licences: its own, its fonts', libarchive's, stb's, the patch and SOURCE.txt" "LICENSE.txt
SOURCE.txt
THIRD_PARTY_NOTICES.md
licenses/Anybody-OFL.txt
licenses/Galmuri-OFL.txt
licenses/libarchive-BSD-2-Clause.txt
licenses/stb-MIT.txt
spelunkomp-bsd.patch" "$(cd out/share/osdos/spelunkomp && find . -type f | sed 's|^\./||' | LC_ALL=C sort)"
check "Spelunkomp's SOURCE.txt ends with libarchive's and stb's archives" "with the licences its release carries in licenses/. libarchive's .rar readers
(BSD-2-Clause) are built in unchanged from
$libarchive_url.
stb (MIT) is built in unchanged from
$stb_url." "$(tail -n 5 out/share/osdos/spelunkomp/SOURCE.txt)"
check "Spelunkomp's SOURCE.txt says the version they go by online, Neogecomp's none" \
    "known online as 0.0.9-beta.1: https://github.com/tmcleroy/spelunkomp/tree/v0.0.9-beta.1 none" \
    "$(grep '^known online as' out/share/osdos/spelunkomp/SOURCE.txt) $(grep '^known online as' "$work/neogecomp-source.txt" || echo none)"
rm -rf "$work/spelunkomp"

# SF3comp's: its kit's archive.cmake and third_party, each game in a folder
# of its own, no folder of translations given, no words looked for in the
# programs, and its launcher's parts downloaded by the first game's
# configure alone, which the second's takes from it.
engine=sf3comp
standin_source "$work/sf3comp" sf3comp
STANDIN_SOURCE="$work/sf3comp" download "$SF3COMP_COMMIT"
check "SF3comp's tag fetched, libarchive from its kit's archive.cmake and FAAC" \
    "git clone -q --depth 1 --branch v$SF3COMP_VERSION https://github.com/tmcleroy/sf3comp.git
curl -fsSL --retry 3 -o sf3comp-libarchive.tar.xz $libarchive_url
curl -fsSL --retry 3 -o sf3comp-faac.tar.gz $faac_url" "$(sed 's| /[^ ]*$||' "$CALLS")"
build || { echo "FAIL: SF3comp's build"; cat "$work/run/build.log"; exit 1; }
src=./sf3comp-src/sf3comp build_dir=./sf3comp-build libarchive=./sf3comp-libarchive/libarchive-3.8.9
faac=./sf3comp-faac/faac-faac-2.2
check "SF3comp's games configured without a folder of translations, the launcher's parts downloaded once" \
    "cmake -S $src -B $build_dir/game-aaa -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAME=aaa -DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE=$libarchive -DFETCHCONTENT_SOURCE_DIR_FAAC=$faac
download imgui
download inter
strip ./out/lib/osdos/sf3comp/aaa
cmake -S $src -B $build_dir/game-bbb -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAME=bbb -DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE=$libarchive -DFETCHCONTENT_SOURCE_DIR_FAAC=$faac -DFETCHCONTENT_SOURCE_DIR_IMGUI=$build_dir/game-aaa/_deps/imgui-src -DFETCHCONTENT_SOURCE_DIR_INTER=$build_dir/game-aaa/_deps/inter-src
strip ./out/lib/osdos/sf3comp/bbb" "$(cat "$CALLS")"
check "SF3comp's programs, from the patched source" "aaa free_play patched
bbb free_play patched" "$(out/lib/osdos/sf3comp/aaa --list-features | grep free_play
    out/lib/osdos/sf3comp/bbb --list-features | grep free_play)"
check "SF3comp's encoders' statements from its kit's third_party" "minih264e (cps3recomp/third_party/minih264e.h):
    minih264e statement" "$(sed -n '1,2p' out/share/osdos/sf3comp/licenses/video-encoders.txt)"
check "SF3comp's licences" "LICENSE.txt
SOURCE.txt
THIRD_PARTY_NOTICES.md
licenses/FAAC-LGPL-2.1.txt
licenses/Galmuri-OFL.txt
licenses/libarchive-BSD-2-Clause.txt
licenses/sound-decoders.txt
licenses/video-encoders.txt
sf3comp-bsd.patch" "$(cd out/share/osdos/sf3comp && find . -type f | sed 's|^\./||' | LC_ALL=C sort)"
check "SF3comp's work folders removed" "" "$(ls -d sf3comp-* 2> /dev/null || true)"
mkdir -p "$work/sf3comp/work/aaa/gen"
STANDIN_SOURCE="$work/sf3comp" download "$SF3COMP_COMMIT"
if build; then status=0; else status=$?; fi
check "a source with a work folder refused, nothing built" "1 the source has a work folder " \
    "$status $(grep -o 'the source has a work folder' "$work/run/build.log") $(cat "$CALLS")"
rm -rf "$work/sf3comp" sf3comp-*

# For Linux arm64 (RECOMP_FOR=linux-arm64): the engines whose release has no
# archive for it listed (SF3comp's); SDL's release archive of the version
# engines.env names downloaded too and held to its SHA-256; no patch
# applied; a static SDL built and installed first, each game configured with
# it and linked to the compiler's libraries statically; SDL's licence in
# place of the patch, and SOURCE.txt saying so.
check "the engines with no Linux arm64 archive" "sf3comp" "$(RECOMP_FOR=linux-arm64 bash "$script" list)"
if RECOMP_FOR=linux-x86 bash "$script" list > /dev/null 2>&1; then status=0; else status=$?; fi
check "a system it doesn't build for refused" "2" "$status"
mkdir -p "$work/sdl/SDL3-$RECOMP_SDL_VERSION"
echo "SDL 3's stand-in" > "$work/sdl/SDL3-$RECOMP_SDL_VERSION/CMakeLists.txt"
echo "zlib License" > "$work/sdl/SDL3-$RECOMP_SDL_VERSION/LICENSE.txt"
tar -czf "$work/sdl.tar.gz" -C "$work/sdl" "SDL3-$RECOMP_SDL_VERSION"
sdl_sum=$(sha256sum "$work/sdl.tar.gz" | cut -d' ' -f1)
sed -i "s/^RECOMP_SDL_SHA256=.*/RECOMP_SDL_SHA256=$sdl_sum/" "$work/scripts/engines.env"
sdl_url=https://github.com/libsdl-org/SDL/releases/download/release-$RECOMP_SDL_VERSION/SDL3-$RECOMP_SDL_VERSION.tar.gz
export STANDIN_SDL="$work/sdl.tar.gz"
engine=sf3comp
standin_source "$work/sf3comp" sf3comp
: > "$CALLS"
STANDIN_COMMIT=$SF3COMP_COMMIT STANDIN_SOURCE="$work/sf3comp" RECOMP_FOR=linux-arm64 bash "$script" sf3comp download > /dev/null 2> "$work/run/err" ||
    { echo "FAIL: SF3comp's download for Linux arm64"; cat "$work/run/err"; exit 1; }
check "SF3comp's tag, libarchive, FAAC and SDL's release archive fetched for Linux arm64" \
    "git clone -q --depth 1 --branch v$SF3COMP_VERSION https://github.com/tmcleroy/sf3comp.git
curl -fsSL --retry 3 -o sf3comp-libarchive.tar.xz $libarchive_url
curl -fsSL --retry 3 -o sf3comp-faac.tar.gz $faac_url
curl -fsSL --retry 3 -o sf3comp-sdl.tar.gz $sdl_url" "$(sed 's| /[^ ]*$||' "$CALLS")"
: > "$CALLS"
rm -rf out
RECOMP_FOR=linux-arm64 bash "$script" sf3comp build out/lib/osdos/sf3comp out/share/osdos/sf3comp \
    > "$work/run/build.log" 2>&1 || { echo "FAIL: SF3comp's build for Linux arm64"; cat "$work/run/build.log"; exit 1; }
src=./sf3comp-src/sf3comp build_dir=./sf3comp-build libarchive=./sf3comp-libarchive/libarchive-3.8.9
faac=./sf3comp-faac/faac-faac-2.2 sdl=./sf3comp-sdl/SDL3-$RECOMP_SDL_VERSION
linked="-DCMAKE_PREFIX_PATH=$build_dir/sdl-prefix -DCMAKE_EXE_LINKER_FLAGS=-static-libstdc++ -static-libgcc"
check "a static SDL built first, each game configured with it and linked statically" \
    "cmake -S $sdl -B $build_dir/sdl -G Ninja -DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DCMAKE_INSTALL_PREFIX=$build_dir/sdl-prefix -DCMAKE_INSTALL_LIBDIR=lib
cmake --build $build_dir/sdl --target install
cmake -S $src -B $build_dir/game-aaa -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAME=aaa -DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE=$libarchive -DFETCHCONTENT_SOURCE_DIR_FAAC=$faac $linked
download imgui
download inter
strip ./out/lib/osdos/sf3comp/aaa
cmake -S $src -B $build_dir/game-bbb -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAME=bbb -DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE=$libarchive -DFETCHCONTENT_SOURCE_DIR_FAAC=$faac -DFETCHCONTENT_SOURCE_DIR_IMGUI=$build_dir/game-aaa/_deps/imgui-src -DFETCHCONTENT_SOURCE_DIR_INTER=$build_dir/game-aaa/_deps/inter-src $linked
strip ./out/lib/osdos/sf3comp/bbb" "$(cat "$CALLS")"
check "SF3comp's programs for Linux arm64 from the source as it is" "aaa free_play unpatched
bbb free_play unpatched" "$(out/lib/osdos/sf3comp/aaa --list-features | grep free_play
    out/lib/osdos/sf3comp/bbb --list-features | grep free_play)"
check "SF3comp's licences for Linux arm64: SDL's, no patch" "LICENSE.txt
SOURCE.txt
THIRD_PARTY_NOTICES.md
licenses/FAAC-LGPL-2.1.txt
licenses/Galmuri-OFL.txt
licenses/SDL3.txt
licenses/libarchive-BSD-2-Clause.txt
licenses/sound-decoders.txt
licenses/video-encoders.txt" "$(cd out/share/osdos/sf3comp && find . -type f | sed 's|^\./||' | LC_ALL=C sort)"
check "SDL's licence from its archive" "zlib License" "$(cat out/share/osdos/sf3comp/licenses/SDL3.txt)"
if grep -q "at tag v$SF3COMP_VERSION, commit $SF3COMP_COMMIT," out/share/osdos/sf3comp/SOURCE.txt &&
    grep -q "^Built for OSD/OS's Linux arm64 package" out/share/osdos/sf3comp/SOURCE.txt &&
    grep -qx "$sdl_url." out/share/osdos/sf3comp/SOURCE.txt && ! grep -q "Modified by OSD/OS" out/share/osdos/sf3comp/SOURCE.txt; then
    echo "PASS: SOURCE.txt names the tag, the commit, the package and SDL's archive, and no patch"
else
    echo "FAIL: SOURCE.txt for Linux arm64"
    cat out/share/osdos/sf3comp/SOURCE.txt
    failures=$((failures + 1))
fi
check "SF3comp's work folders and SDL's removed" "" "$(ls -d sf3comp-* 2> /dev/null || true)"
rm -rf "$work/sf3comp"
engine=neogecomp

if bash "$script" > /dev/null 2>&1; then status=0; else status=$?; fi
check "the usage without an engine" "2" "$status"
if bash "$script" sf2comp download > /dev/null 2>&1; then status=0; else status=$?; fi
check "the usage for an engine it doesn't build" "2" "$status"
if bash "$script" neogecomp > /dev/null 2>&1; then status=0; else status=$?; fi
check "the usage without what to do" "2" "$status"

[ "$failures" -eq 0 ]
