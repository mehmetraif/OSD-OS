#!/bin/bash
# scripts/build-recomp-bsd.sh, the BSD packages' build of the recomp engines'
# game programs with no game code (Neogecomp's), on a stand-in of the
# project's source (two games, the files whose licences the script gathers)
# with stand-ins for git, curl, CMake and strip. The list of engines it
# builds. The download: the tag fetched and refused when its commit isn't
# engines.env's, FAAC's archive from the address the source's CMakeLists.txt
# names and held to its SHA-256, and libarchive's from the address
# recomp-common/archive.cmake names (an xz archive, kept as a gzip'd one
# too), each named after the engine, one already there kept. The build: a
# patch of the test's own beside the script put in first, each game
# configured with an empty folder of translations and FAAC's and
# libarchive's unpacked source, built, stripped and started, the licences
# and SOURCE.txt, the archives and work folders removed; CMake finding
# translated code, a program without the words the build with no translated
# code gives it, a patch that does not apply and archives not downloaded
# refused; and the usage for no engine and one it doesn't build.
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
cat > "$work/scripts/neogecomp-bsd.patch" << 'EOF'
The test's patch: a header before the hunks, as OSD/OS's has.

--- a/features
+++ b/features
@@ -1,3 +1,3 @@
 debug_menu
-free_play unpatched
+free_play patched
 widescreen
EOF

check "the engines it builds" "neogecomp" "$(bash "$script" list)"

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

# Neogecomp's source as the tag has it, for what the script reads: two
# games, its version, the files whose licences it gathers (the encoders'
# statements after their header's first three lines, the decoders' from
# their licence's first line, the sets' tables' licence), FAAC's address and
# SHA-256 in CMakeLists.txt among other lines, and libarchive's in
# recomp-common/archive.cmake. What the stand-in CMake builds from it:
# `features`, which the test's patch changes, and `kind`, the words in the
# program.
standin_source() {
    local s=$1
    mkdir -p "$s/games/aaa" "$s/games/bbb" "$s/third_party/neogeo-launcher" "$s/recomp-common"
    echo "rom_set = aaa" > "$s/games/aaa/game.cfg"
    echo "rom_set = bbb" > "$s/games/bbb/game.cfg"
    echo "$NEOGECOMP_VERSION" > "$s/VERSION"
    echo "GNU GENERAL PUBLIC LICENSE Version 3" > "$s/LICENSE"
    echo "# Third-party notices" > "$s/THIRD_PARTY_NOTICES.md"
    echo "MIT License" > "$s/third_party/neogeo-launcher/LICENSE"
    for f in minih264e minimp4; do
        printf '#ifndef X\n#define X\n/*\n    %s statement\n*/\ncode\n' "$f" > "$s/third_party/$f.h"
    done
    printf 'code\nALTERNATIVE A - MIT License\nstb text\n' > "$s/third_party/stb_vorbis.c"
    for f in dr_flac dr_mp3 dr_wav; do
        printf 'code\nALTERNATIVE 1 - Public Domain\n%s text\n' "$f" > "$s/third_party/$f.h"
    done
    printf 'find_package(ZLIB REQUIRED)\nFetchContent_Declare(faac\n    URL %s\n    URL_HASH SHA256=%s\n    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)\nFetchContent_MakeAvailable(faac)\n' \
        "$faac_url" "$faac_sum" > "$s/CMakeLists.txt"
    printf 'if(RECOMP_ARCHIVE_RAR)\n    FetchContent_Declare(libarchive\n        URL %s\n        URL_HASH SHA256=%s\n        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)\nendif()\n' \
        "$libarchive_url" "$libarchive_sum" > "$s/recomp-common/archive.cmake"
    printf 'debug_menu\nfree_play unpatched\nwidescreen\n' > "$s/features"
    echo "interpreted build: no translated code" > "$s/kind"
    echo "interpreted build: no translated code in" > "$s/configure"
}
standin_source "$work/source"

# git clones the stand-in, says the commit STANDIN_COMMIT and archives the
# clone as git archive does, under the prefix; curl copies STANDIN_FAAC, or
# STANDIN_LIBARCHIVE for libarchive's address.
# Both, CMake's configure and strip write what they were given to $CALLS,
# the run's folder written "." and ccache's launcher left out. CMake's
# configure says what the source's `configure` says after the game's id,
# once the folder of translations is there and empty and FAAC's and
# libarchive's unpacked source are there; its build of the target game
# writes the game's program, named by its id, which has the source's `kind`
# in it and lists its `features`, and then, as the real programs' lists run
# to tens of kilobytes, more than a pipe holds: a check that stops reading
# at the feature it looks for fails it.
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
    case "$1" in */libarchive/*) from=$STANDIN_LIBARCHIVE ;; esac
    shift
done
cp "$from" "$out"
EOF
cat > "$work/bin/cmake" << 'EOF'
#!/bin/bash
set -euo pipefail
if [ "$1" = --build ]; then
    . "$2/standin"
    [ "$3 $4" = "--target game" ]
    {
        echo '#!/bin/sh'
        echo "# $(cat "$src/kind")"
        echo "[ \"\$1\" = --list-features ] || exit 1"
        sed "s/^/echo $game /" "$src/features"
        echo "yes 'a feature' | head -n 20000"
    } > "$2/$game"
    chmod +x "$2/$game"
    exit 0
fi
echo "cmake $*" |
    sed -e "s| -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache||" -e "s|$PWD/|./|g" >> "$CALLS"
for arg in "$@"; do
    case "$arg" in
        -DGAME=*) game=${arg#-DGAME=} ;;
        -DWORK_DIR=*) translations=${arg#-DWORK_DIR=} ;;
        -DFETCHCONTENT_SOURCE_DIR_FAAC=*) faac=${arg#-DFETCHCONTENT_SOURCE_DIR_FAAC=} ;;
        -DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE=*) libarchive=${arg#-DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE=} ;;
    esac
done
src=$2 dir=$4
[ -d "$translations" ] && [ -z "$(ls -A "$translations")" ]
[ -f "$faac/COPYING" ]
[ -f "$libarchive/COPYING" ]
mkdir -p "$dir"
printf 'src=%s\ngame=%s\n' "$src" "$game" > "$dir/standin"
echo "-- $game: $(cat "$src/configure") $translations/$game/gen"
EOF
cat > "$work/bin/strip" << 'EOF'
#!/bin/sh
echo "strip $*" | sed "s|$PWD/|./|g" >> "$CALLS"
EOF
chmod +x "$work/bin/git" "$work/bin/curl" "$work/bin/cmake" "$work/bin/strip"
export PATH="$work/bin:$PATH" CALLS="$work/run/calls" STANDIN_SOURCE="$work/source" STANDIN_FAAC="$work/faac.tar.gz" \
    STANDIN_LIBARCHIVE="$work/libarchive.tar.xz"
cd "$work/run"
download() {
    : > "$CALLS"
    STANDIN_COMMIT=$1 bash "$script" neogecomp download > /dev/null 2> "$work/run/err"
}
build() {
    : > "$CALLS"
    rm -rf out
    bash "$script" neogecomp build out/lib/osdos/neogecomp out/share/osdos/neogecomp > "$work/run/build.log" 2>&1
}

# The download.
if download 0123456789abcdef0123456789abcdef01234567; then status=0; else status=$?; fi
check "a tag that isn't engines.env's commit refused" "1 no archive" \
    "$status $([ -e neogecomp-src.tar.gz ] && echo archive || echo no archive)"
grep -q "is commit 0123456789abcdef0123456789abcdef01234567, not $NEOGECOMP_COMMIT" "$work/run/err" ||
    { echo "FAIL: the refusal names both commits"; cat "$work/run/err"; failures=$((failures + 1)); }

download "$NEOGECOMP_COMMIT"
check "the tag fetched, FAAC from the address CMakeLists.txt names and libarchive from archive.cmake's" \
    "git clone -q --depth 1 --branch v$NEOGECOMP_VERSION https://github.com/tmcleroy/neogecomp.git
curl -fsSL --retry 3 -o neogecomp-faac.tar.gz $faac_url
curl -fsSL --retry 3 -o neogecomp-libarchive.tar.xz $libarchive_url" "$(sed 's| /[^ ]*$||' "$CALLS")"
check "the source archived under one folder" "neogecomp/VERSION" \
    "$(tar -tzf neogecomp-src.tar.gz | grep VERSION)"
check "libarchive's archive kept as a gzip'd one too" "libarchive-3.8.9/COPYING" \
    "$(tar -tzf neogecomp-libarchive.tar.gz | grep COPYING)"
download "$NEOGECOMP_COMMIT"
check "FAAC's and libarchive's archives already there with their SHA-256 kept" "git clone" "$(cut -d' ' -f1,2 "$CALLS")"

echo "not FAAC" > "$work/other.tar.gz"
rm neogecomp-faac.tar.gz
if STANDIN_FAAC="$work/other.tar.gz" download "$NEOGECOMP_COMMIT"; then status=0; else status=$?; fi
check "an archive that isn't the one CMakeLists.txt pins refused and removed" "1 no archive" \
    "$status $([ -e neogecomp-faac.tar.gz ] && echo archive || echo no archive)"
rm neogecomp-libarchive.tar.xz
if STANDIN_LIBARCHIVE="$work/other.tar.gz" download "$NEOGECOMP_COMMIT"; then status=0; else status=$?; fi
check "a libarchive archive that isn't the one archive.cmake pins refused and removed" "1 no archive" \
    "$status $([ -e neogecomp-libarchive.tar.xz ] && echo archive || echo no archive)"
rm -f neogecomp-src.tar.gz neogecomp-faac.tar.gz neogecomp-libarchive.tar.gz

# The build, without the archives first.
if build; then status=0; else status=$?; fi
check "the build refused before the download" "1 neogecomp-src.tar.gz is not here" \
    "$status $(grep -o 'neogecomp-src.tar.gz is not here' "$work/run/build.log")"
download "$NEOGECOMP_COMMIT"
build || { echo "FAIL: the build"; cat "$work/run/build.log"; exit 1; }
src=./neogecomp-src/neogecomp build_dir=./neogecomp-build faac=./neogecomp-faac/faac-faac-2.2
libarchive=./neogecomp-libarchive/libarchive-3.8.9
check "each game configured with no translated code and FAAC's and libarchive's source, then stripped" \
    "cmake -S $src -B $build_dir/game-aaa -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAME=aaa -DWORK_DIR=$build_dir/no-game-code -DFETCHCONTENT_SOURCE_DIR_FAAC=$faac -DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE=$libarchive
strip ./out/lib/osdos/neogecomp/aaa
cmake -S $src -B $build_dir/game-bbb -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAME=bbb -DWORK_DIR=$build_dir/no-game-code -DFETCHCONTENT_SOURCE_DIR_FAAC=$faac -DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE=$libarchive
strip ./out/lib/osdos/neogecomp/bbb" "$(cat "$CALLS")"
check "every game's program, from the patched source" "aaa free_play patched
bbb free_play patched" "$(out/lib/osdos/neogecomp/aaa --list-features | grep free_play
    out/lib/osdos/neogecomp/bbb --list-features | grep free_play)"
check "the licences, the patch and SOURCE.txt beside them" "LICENSE.txt
SOURCE.txt
THIRD_PARTY_NOTICES.md
licenses/FAAC-LGPL-2.1.txt
licenses/libarchive-BSD-2-Clause.txt
licenses/neogeo-launcher-MIT.txt
licenses/sound-decoders.txt
licenses/video-encoders.txt
neogecomp-bsd.patch" "$(cd out/share/osdos/neogecomp && find . -type f | sed 's|^\./||' | LC_ALL=C sort)"
check "Neogecomp's licence, FAAC's, libarchive's and the sets' tables' from their archives" "GNU GENERAL PUBLIC LICENSE Version 3
GNU LESSER GENERAL PUBLIC LICENSE Version 2.1
The libarchive distribution as a whole is Copyright by Tim Kientzle
MIT License" \
    "$(cd out/share/osdos/neogecomp && cat LICENSE.txt licenses/FAAC-LGPL-2.1.txt \
        licenses/libarchive-BSD-2-Clause.txt licenses/neogeo-launcher-MIT.txt)"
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
    grep -qx "unchanged from $faac_url," out/share/osdos/neogecomp/SOURCE.txt &&
    grep -qx "$libarchive_url." out/share/osdos/neogecomp/SOURCE.txt; then
    echo "PASS: SOURCE.txt names the tag, the commit, the patch and FAAC's and libarchive's archives"
else
    echo "FAIL: SOURCE.txt"
    cat out/share/osdos/neogecomp/SOURCE.txt
    failures=$((failures + 1))
fi
check "the archives and the work folders removed" "" \
    "$(ls -d neogecomp-src.tar.gz neogecomp-faac.tar.gz neogecomp-libarchive.tar.gz neogecomp-libarchive.tar.xz \
        neogecomp-src neogecomp-faac neogecomp-libarchive neogecomp-build 2> /dev/null || true)"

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
    rm -rf neogecomp-src neogecomp-faac neogecomp-libarchive neogecomp-build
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

if bash "$script" > /dev/null 2>&1; then status=0; else status=$?; fi
check "the usage without an engine" "2" "$status"
if bash "$script" sf2comp download > /dev/null 2>&1; then status=0; else status=$?; fi
check "the usage for an engine it doesn't build" "2" "$status"
if bash "$script" neogecomp > /dev/null 2>&1; then status=0; else status=$?; fi
check "the usage without what to do" "2" "$status"

[ "$failures" -eq 0 ]
