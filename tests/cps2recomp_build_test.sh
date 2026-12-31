#!/bin/bash
# scripts/build-cps2recomp.sh, the BSD packages' build of CPS-2 Recomp's game
# programs with no game code, on a stand-in of CPS-2 Recomp's source (two
# games, the files whose licences the script gathers) with stand-ins for
# git, curl, CMake and strip. The download: the tag fetched and refused when
# its commit isn't engines.env's, and FAAC's, libarchive's (an xz archive,
# kept as a gzip'd one too) and stb's archives from the addresses the
# source's CMake names, held to their SHA-256, one already there kept. The
# build: a patch of the test's own beside the script put in first, the games
# configured together with no translated code and with the libraries' unpacked
# source, built, stripped and started, the licences and SOURCE.txt, the
# archives and work folders removed; CMake finding translated code, a program
# without the words the build with no translated code gives it, programs that
# do not start (all of them named) and a patch that does not apply refused;
# and the usage without arguments.
#
#   cps2recomp_build_test.sh <path to build-cps2recomp.sh>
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
cp "$source_dir/build-cps2recomp.sh" "$source_dir/engines.env" "$work/scripts/"
script="$work/scripts/build-cps2recomp.sh"
# shellcheck source-path=SCRIPTDIR source=../scripts/engines.env
. "$work/scripts/engines.env"
cat > "$work/scripts/cps2recomp-bsd.patch" << 'EOF'
The test's patch: a header before the hunks, as OSD/OS's has.

--- a/features
+++ b/features
@@ -1,3 +1,3 @@
 debug_menu
-free_play unpatched
+free_play patched
 widescreen
EOF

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
# stb's, a commit's archive, its LICENSE in it.
mkdir -p "$work/stb/stb-2186693"
echo "This software is available under 2 licenses -- choose whichever you prefer." > "$work/stb/stb-2186693/LICENSE"
tar -czf "$work/stb.tar.gz" -C "$work/stb" stb-2186693
stb_sum=$(sha256sum "$work/stb.tar.gz" | cut -d' ' -f1)
stb_url=https://github.com/nothings/stb/archive/2186693.tar.gz

# CPS-2 Recomp's source as the tag has it, for what the script reads: two
# games, its version, the files whose licences it gathers (the encoders'
# statements after their header's first three lines, the decoders' from
# their licence's first line, the fonts'), FAAC's address and SHA-256 in
# CMakeLists.txt, libarchive's and stb's (its second address a mirror's) in
# recomp-common, and a tools/gamecfg.py that writes a game's header. What the
# stand-in CMake builds from it: `features`, which the test's patch changes,
# but for a game with `features` of its own, and `kind`, the words in the
# program.
standin_source() {
    local s=$1
    mkdir -p "$s/games/aaa" "$s/games/bbb" "$s/tools" "$s/third_party" "$s/recomp-common" "$s/port"
    echo "id = aaa" > "$s/games/aaa/game.cfg"
    echo "id = bbb" > "$s/games/bbb/game.cfg"
    echo "$CPS2RECOMP_VERSION" > "$s/VERSION"
    echo "GNU GENERAL PUBLIC LICENSE Version 3" > "$s/LICENSE"
    echo "# Third-party notices" > "$s/THIRD_PARTY_NOTICES.md"
    for f in minih264e minimp4; do
        printf '#ifndef X\n#define X\n/*\n    %s statement\n*/\ncode\n' "$f" > "$s/third_party/$f.h"
    done
    printf 'code\nALTERNATIVE A - MIT License\nstb text\n' > "$s/third_party/stb_vorbis.c"
    for f in dr_flac dr_mp3 dr_wav; do
        printf 'code\nALTERNATIVE 1 - Public Domain\n%s text\n' "$f" > "$s/third_party/$f.h"
    done
    cat > "$s/tools/gamecfg.py" << 'EOF'
import sys
assert sys.argv[1] == "--header"
with open(sys.argv[2], "w") as header:
    header.write('#define GAME_ID "%s"\n' % sys.argv[3])
EOF
    printf 'FetchContent_Declare(faac\n    URL %s\n    URL_HASH SHA256=%s\n    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)\n' \
        "$faac_url" "$faac_sum" > "$s/CMakeLists.txt"
    printf 'if(RECOMP_ARCHIVE_RAR)\n    FetchContent_Declare(libarchive\n        URL %s\n        URL_HASH SHA256=%s\n        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)\nendif()\n' \
        "$libarchive_url" "$libarchive_sum" > "$s/recomp-common/archive.cmake"
    printf 'FetchContent_Declare(stb\n    URL %s\n        https://codeload.github.com/nothings/stb/tar.gz/2186693\n    URL_HASH SHA256=%s\n    DOWNLOAD_EXTRACT_TIMESTAMP ON)\n' \
        "$stb_url" "$stb_sum" > "$s/recomp-common/own_pictures.cmake"
    echo "Galmuri's SIL Open Font License" > "$s/recomp-common/Galmuri-OFL.txt"
    echo "Inter's SIL Open Font License" > "$s/port/Inter-OFL.txt"
    printf 'debug_menu\nfree_play unpatched\nwidescreen\n' > "$s/features"
    echo "cps2recomp: built with no translated code" > "$s/kind"
    echo "no translated code yet (interpreter only)" > "$s/configure"
}
standin_source "$work/source"

# git clones the stand-in, says the commit STANDIN_COMMIT and archives the
# clone as git archive does, under the prefix; curl copies STANDIN_FAAC, or
# STANDIN_LIBARCHIVE and STANDIN_STB for their addresses. Both, CMake's
# configure and strip write what they were given to $CALLS, the run's folder
# written "." and ccache's launcher left out. CMake's configure says of each
# game what the source's `configure` says, once the game's header and the
# libraries' unpacked source are there; its build writes for each target a
# program that has the source's `kind` in it and lists its `features`, and
# then, as the real programs' lists run to tens of kilobytes, more than a
# pipe holds: a check that stops reading part of the way fails it.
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
        */stb/*) from=$STANDIN_STB ;;
    esac
    shift
done
cp "$from" "$out"
EOF
cat > "$work/bin/cmake" << 'EOF'
#!/bin/bash
set -euo pipefail
if [ "$1" = --build ]; then
    src=$(cat "$2/standin")
    for game in "${@:4}"; do
        features=$src/games/$game/features
        [ -f "$features" ] || features=$src/features
        {
            echo '#!/bin/sh'
            echo "# $(cat "$src/kind")"
            echo "[ \"\$1\" = --list-features ] || exit 1"
            sed "s/^/echo $game /" "$features"
            [ ! -s "$features" ] || echo "yes 'a feature' | head -n 20000"
        } > "$2/$game"
        chmod +x "$2/$game"
    done
    exit 0
fi
echo "RECOMP_COMMIT=$RECOMP_COMMIT cmake $*" |
    sed -e "s| -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache||" -e "s|$PWD/|./|g" >> "$CALLS"
for arg in "$@"; do
    case "$arg" in
        -DGAMES=*) games=${arg#-DGAMES=} ;;
        -DGAMES_ROOT=*) games_root=${arg#-DGAMES_ROOT=} ;;
        -DWORK_ROOT=*) generated=${arg#-DWORK_ROOT=} ;;
        -DFETCHCONTENT_SOURCE_DIR_FAAC=*) faac=${arg#-DFETCHCONTENT_SOURCE_DIR_FAAC=} ;;
        -DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE=*) libarchive=${arg#-DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE=} ;;
        -DFETCHCONTENT_SOURCE_DIR_STB=*) stb=${arg#-DFETCHCONTENT_SOURCE_DIR_STB=} ;;
    esac
done
[ -f "$faac/COPYING" ]
[ -f "$libarchive/COPYING" ]
[ -f "$stb/LICENSE" ]
mkdir -p "$4"
echo "$2" > "$4/standin"
for game in ${games//;/ }; do
    [ -f "$games_root/$game/game.cfg" ]
    grep -q "^#define GAME_ID \"$game\"$" "$generated/$game/gen/game_info.h"
    echo "-- cps2recomp: $game: $(cat "$2/configure")"
done
EOF
cat > "$work/bin/strip" << 'EOF'
#!/bin/sh
echo "strip $*" | sed "s|$PWD/|./|g" >> "$CALLS"
EOF
chmod +x "$work/bin/git" "$work/bin/curl" "$work/bin/cmake" "$work/bin/strip"
export PATH="$work/bin:$PATH" CALLS="$work/run/calls" STANDIN_SOURCE="$work/source" STANDIN_FAAC="$work/faac.tar.gz" \
    STANDIN_LIBARCHIVE="$work/libarchive.tar.xz" STANDIN_STB="$work/stb.tar.gz"
cd "$work/run"
download() {
    : > "$CALLS"
    STANDIN_COMMIT=$1 bash "$script" download > /dev/null 2> "$work/run/err"
}
build() {
    : > "$CALLS"
    rm -rf out
    bash "$script" build out/lib/osdos/cps2recomp out/share/osdos/cps2recomp > "$work/run/build.log" 2>&1
}

# The download.
if download 0123456789abcdef0123456789abcdef01234567; then status=0; else status=$?; fi
check "a tag that isn't engines.env's commit refused" "1 no archive" \
    "$status $([ -e cps2recomp-src.tar.gz ] && echo archive || echo no archive)"
grep -q "is commit 0123456789abcdef0123456789abcdef01234567, not $CPS2RECOMP_COMMIT" "$work/run/err" ||
    { echo "FAIL: the refusal names both commits"; cat "$work/run/err"; failures=$((failures + 1)); }

download "$CPS2RECOMP_COMMIT"
check "the tag fetched, and FAAC, libarchive and stb from the addresses the source's CMake names" \
    "git clone -q --depth 1 --branch v$CPS2RECOMP_VERSION https://github.com/tmcleroy/cps2recomp.git
curl -fsSL --retry 3 -o faac-src.tar.gz $faac_url
curl -fsSL --retry 3 -o libarchive-src.tar.xz $libarchive_url
curl -fsSL --retry 3 -o stb-src.tar.gz $stb_url" "$(sed 's| /[^ ]*$||' "$CALLS")"
check "the source archived under one folder" "cps2recomp/VERSION" \
    "$(tar -tzf cps2recomp-src.tar.gz | grep VERSION)"
check "libarchive's archive kept as a gzip'd one too" "libarchive-3.8.9/COPYING" \
    "$(tar -tzf libarchive-src.tar.gz | grep COPYING)"
download "$CPS2RECOMP_COMMIT"
check "the libraries' archives already there with their SHA-256 kept" "git clone" "$(cut -d' ' -f1,2 "$CALLS")"

echo "not FAAC" > "$work/other.tar.gz"
rm faac-src.tar.gz
if STANDIN_FAAC="$work/other.tar.gz" download "$CPS2RECOMP_COMMIT"; then status=0; else status=$?; fi
check "an archive that isn't the one CMakeLists.txt pins refused and removed" "1 no archive" \
    "$status $([ -e faac-src.tar.gz ] && echo archive || echo no archive)"
rm libarchive-src.tar.xz
if STANDIN_LIBARCHIVE="$work/other.tar.gz" download "$CPS2RECOMP_COMMIT"; then status=0; else status=$?; fi
check "a libarchive archive that isn't the one archive.cmake pins refused and removed" "1 no archive" \
    "$status $([ -e libarchive-src.tar.xz ] || [ -e libarchive-src.tar.gz ] && echo archive || echo no archive)"

# The build.
download "$CPS2RECOMP_COMMIT"
build || { echo "FAIL: the build"; cat "$work/run/build.log"; exit 1; }
src=./cps2recomp-src/cps2recomp build_dir=./cps2recomp-build faac=./cps2recomp-faac/faac-faac-2.2
libarchive=./cps2recomp-libarchive/libarchive-3.8.9 stb=./cps2recomp-stb/stb-2186693
check "the games configured together with no translated code and the libraries' source, then stripped" \
    "RECOMP_COMMIT=${CPS2RECOMP_COMMIT:0:8}-osdos cmake -S $src -B $build_dir/games -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAMES=aaa;bbb -DGAMES_ROOT=$src/games -DWORK_ROOT=$build_dir/no-game-code -DFETCHCONTENT_SOURCE_DIR_FAAC=$faac -DFETCHCONTENT_SOURCE_DIR_LIBARCHIVE=$libarchive -DFETCHCONTENT_SOURCE_DIR_STB=$stb
strip ./out/lib/osdos/cps2recomp/aaa
strip ./out/lib/osdos/cps2recomp/bbb" "$(cat "$CALLS")"
check "every game's program, from the patched source" "aaa free_play patched
bbb free_play patched" "$(out/lib/osdos/cps2recomp/aaa --list-features | grep free_play
    out/lib/osdos/cps2recomp/bbb --list-features | grep free_play)"
check "the licences, the patch and SOURCE.txt beside them" "LICENSE.txt
SOURCE.txt
THIRD_PARTY_NOTICES.md
cps2recomp-bsd.patch
licenses/FAAC-LGPL-2.1.txt
licenses/Galmuri-OFL.txt
licenses/Inter-OFL.txt
licenses/libarchive-BSD-2-Clause.txt
licenses/sound-decoders.txt
licenses/stb-MIT.txt
licenses/video-encoders.txt" "$(cd out/share/osdos/cps2recomp && find . -type f | sed 's|^\./||' | LC_ALL=C sort)"
check "CPS-2 Recomp's licence, FAAC's, libarchive's and stb's from their archives" "GNU GENERAL PUBLIC LICENSE Version 3
GNU LESSER GENERAL PUBLIC LICENSE Version 2.1
The libarchive distribution as a whole is Copyright by Tim Kientzle
This software is available under 2 licenses -- choose whichever you prefer." \
    "$(cat out/share/osdos/cps2recomp/LICENSE.txt out/share/osdos/cps2recomp/licenses/FAAC-LGPL-2.1.txt \
        out/share/osdos/cps2recomp/licenses/libarchive-BSD-2-Clause.txt out/share/osdos/cps2recomp/licenses/stb-MIT.txt)"
check "the encoders' and decoders' statements" "minih264e (third_party/minih264e.h):
    minih264e statement

minimp4 (third_party/minimp4.h):
    minimp4 statement

stb_vorbis (third_party/stb_vorbis.c):
ALTERNATIVE A - MIT License
stb text

dr_flac (third_party/dr_flac.h):
ALTERNATIVE 1 - Public Domain
dr_flac text" "$(cat out/share/osdos/cps2recomp/licenses/video-encoders.txt
    sed -n '1,7p' out/share/osdos/cps2recomp/licenses/sound-decoders.txt)"
if grep -q "at tag v$CPS2RECOMP_VERSION, commit $CPS2RECOMP_COMMIT," out/share/osdos/cps2recomp/SOURCE.txt &&
    grep -q "^Modified by OSD/OS: cps2recomp-bsd.patch" out/share/osdos/cps2recomp/SOURCE.txt &&
    grep -qx "$faac_url." out/share/osdos/cps2recomp/SOURCE.txt &&
    grep -qx "$libarchive_url." out/share/osdos/cps2recomp/SOURCE.txt &&
    grep -qx "$stb_url." out/share/osdos/cps2recomp/SOURCE.txt; then
    echo "PASS: SOURCE.txt names the tag, the commit, the patch and the libraries' archives"
else
    echo "FAIL: SOURCE.txt"
    cat out/share/osdos/cps2recomp/SOURCE.txt
    failures=$((failures + 1))
fi
check "the archives and the work folders removed" "" \
    "$(ls -d ./*-src.tar.* cps2recomp-* 2> /dev/null || true)"

# CMake finding translated code, and a program without the words: refused,
# the game's program not kept.
refused() {
    local name=$1 file=$2 words=$3 message=$4
    rm -rf "$work/changed"
    standin_source "$work/changed"
    echo "$words" > "$work/changed/$file"
    STANDIN_SOURCE="$work/changed" download "$CPS2RECOMP_COMMIT"
    if build; then status=0; else status=$?; fi
    check "$name" "1 $message " "$status $(grep -o "$message" "$work/run/build.log") $(ls out/lib/osdos/cps2recomp)"
    rm -rf cps2recomp-src cps2recomp-faac cps2recomp-libarchive cps2recomp-stb cps2recomp-build
}
refused "CMake finding translated code refused" configure "1514 blocks translated" "aaa: CMake found translated code"
refused "a program with translated code refused" kind "translated" "aaa's program holds translated code: refused"

# A program that lists no free play starts all the same (a home cartridge's
# game has no coins); one that lists nothing, and one that fails, do not,
# and are named together.
changed() {
    rm -rf "$work/changed"
    standin_source "$work/changed"
    mkdir -p "$work/changed/games/ccc"
    echo "id = ccc" > "$work/changed/games/ccc/game.cfg"
}
changed
echo "rewind" > "$work/changed/games/bbb/features"
STANDIN_SOURCE="$work/changed" download "$CPS2RECOMP_COMMIT"
if build; then status=0; else status=$?; fi
check "a game without free play built as the others" "0 aaa bbb ccc" "$status $(ls out/lib/osdos/cps2recomp | paste -sd' ')"
changed
: > "$work/changed/games/aaa/features"
echo "rewind; exit 1" > "$work/changed/games/ccc/features"
STANDIN_SOURCE="$work/changed" download "$CPS2RECOMP_COMMIT"
if build; then status=0; else status=$?; fi
check "programs that do not start refused, each named" "1 programs that do not start: aaa ccc" \
    "$status $(tail -n 1 "$work/run/build.log")"
rm -rf cps2recomp-src cps2recomp-faac cps2recomp-libarchive cps2recomp-stb cps2recomp-build

# A patch that does not apply: nothing built.
sed -i 's/unpatched/as it was/' "$work/source/features"
download "$CPS2RECOMP_COMMIT"
if build; then status=0; else status=$?; fi
check "a patch that does not apply refused, nothing built" "1 " "$status $(cat "$CALLS")"
grep -q "scripts/cps2recomp-bsd.patch does not apply to CPS-2 Recomp v$CPS2RECOMP_VERSION" "$work/run/build.log" ||
    { echo "FAIL: the refusal says which patch"; cat "$work/run/build.log"; failures=$((failures + 1)); }

if bash "$script" > /dev/null 2>&1; then status=0; else status=$?; fi
check "the usage without arguments" "2" "$status"

[ "$failures" -eq 0 ]
