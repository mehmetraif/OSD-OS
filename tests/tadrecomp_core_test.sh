#!/bin/bash
# scripts/build-tadrecomp.sh with stand-ins for curl, uname, tar, cmake,
# ninja, strip and, on Windows, cygpath: the download's address; the archive
# unpacked without its top folder (with tar -s on OpenBSD), the core alone
# configured and built with -ffp-contract=off in CFLAGS and CXXFLAGS and the
# commit in the project's version, copied and stripped as each system names
# and strips it, the licence copied as a text, and the archive, the source
# and the build removed; a core without that version, and a source whose
# CMakeLists.txt names no version, refused; and the usage.
#
#   tadrecomp_core_test.sh <path to build-tadrecomp.sh>
set -euo pipefail

source_dir=$(cd "$(dirname "$1")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
real_tar=$(command -v tar)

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

# The script beside its engines.env.
mkdir -p "$work/scripts" "$work/bin" "$work/windows-bin"
cp "$source_dir/build-tadrecomp.sh" "$source_dir/engines.env" "$work/scripts/"
script="$work/scripts/build-tadrecomp.sh"
. "$work/scripts/engines.env"
short=${TADRECOMP_COMMIT:0:7}

# Stand-ins that say how they were called (in $CALLS): curl; tar, which
# takes OpenBSD's -s as a strip of the top folder; ninja, there to be found;
# strip; and cmake, which names the environment and the file it is to
# include after project() as it configures, and as it builds, leaves a core
# of $CORE_TEXT, named with $CORE_EXT, where a build leaves it. MSYS2's
# cygpath names a path as C:/msys64 would have it.
printf '#!/bin/sh\necho "curl $*"\n' > "$work/bin/curl"
cat > "$work/bin/tar" << 'EOF'
#!/bin/sh
echo "tar $*" >> "$CALLS"
if [ "$5" = -s ]; then
    exec "$REAL_TAR" -xzf "$2" -C "$4" --strip-components 1
fi
exec "$REAL_TAR" "$@"
EOF
printf '#!/bin/sh\nexit 0\n' > "$work/bin/ninja"
# shellcheck disable=SC2016  # the stand-in's own $* and $CALLS
printf '#!/bin/sh\necho "strip $*" >> "$CALLS"\n' > "$work/bin/strip"
cat > "$work/bin/cmake" << 'EOF'
#!/bin/sh
echo "cmake $*" >> "$CALLS"
case "$1" in
    --build)
        printf '%s' "$CORE_TEXT" > "$2/tadrecomp_libretro.$CORE_EXT" ;;
    -S)
        echo "CFLAGS=${CFLAGS-unset} CXXFLAGS=${CXXFLAGS-unset} MACOSX_DEPLOYMENT_TARGET=${MACOSX_DEPLOYMENT_TARGET-unset}" >> "$CALLS"
        for arg; do
            case "$arg" in
                -DCMAKE_PROJECT_TADreComp_INCLUDE=*)
                    file=${arg#*=}
                    cat "${file#C:/msys64}" >> "$CALLS" ;;
            esac
        done ;;
esac
EOF
# shellcheck disable=SC2016  # the stand-in's own $2
printf '#!/bin/sh\necho "C:/msys64$2"\n' > "$work/windows-bin/cygpath"
chmod +x "$work/bin/"* "$work/windows-bin/cygpath"

mkdir -p "$work/run"
check "download" \
    "curl -fsSL --retry 3 -o tadrecomp-src.tar.gz https://github.com/mehmetraif/TAD-Corporation-Games-reComp/archive/${TADRECOMP_COMMIT}.tar.gz" \
    "$(cd "$work/run" && PATH="$work/bin:$PATH" bash "$script" download)"

# An archive as GitHub makes one: everything under one top folder. Its
# LICENSE is executable, as the repository's is.
archive() {  # the archive's file, the project() line of its CMakeLists.txt
    local top=TAD-Corporation-Games-reComp-$TADRECOMP_COMMIT
    rm -rf "$work/archive"
    mkdir -p "$work/archive/$top/src/libretro"
    printf 'cmake_minimum_required(VERSION 3.20)\n%s\n' "$2" > "$work/archive/$top/CMakeLists.txt"
    echo "GNU GENERAL PUBLIC LICENSE Version 3" > "$work/archive/$top/LICENSE"
    chmod 755 "$work/archive/$top/LICENSE"
    echo "source" > "$work/archive/$top/src/libretro/libretro_core.cpp"
    "$real_tar" -czf "$1" -C "$work/archive" "$top"
}
archive "$work/tadrecomp-src.tar.gz" "project(TADreComp VERSION 0.1.0 LANGUAGES C CXX)"

# The build as it goes on a system: its status, then each call, with the
# run's folder as RUN and the number of jobs as N.
built() {  # system, the core's extension, what the core holds, a folder for PATH
    local run=$work/run-$1 status=0
    rm -rf "$run"
    mkdir -p "$run"
    cp "$work/tadrecomp-src.tar.gz" "$run/"
    printf '#!/bin/sh\necho %s\n' "$1" > "$work/bin/uname"
    chmod +x "$work/bin/uname"
    (cd "$run" && env -u CFLAGS -u CXXFLAGS -u MACOSX_DEPLOYMENT_TARGET CALLS="$run/calls" REAL_TAR="$real_tar" \
        CORE_EXT="$2" CORE_TEXT="$3" PATH="${4:+$4:}$work/bin:$PATH" \
        bash "$script" build out out/licence/license.txt > "$run/log" 2>&1) || status=$?
    echo "status $status"
    sed -e "s|$run|RUN|g" -e 's/--parallel [0-9][0-9]*/--parallel N/' "$run/calls"
}
configure="-DCMAKE_BUILD_TYPE=Release -DTADRECOMP_FRONTEND=OFF -DTADRECOMP_EDITOR=OFF -DTADRECOMP_TESTS=OFF -DTADRECOMP_LIBRETRO=ON -DTADRECOMP_RECOMP_DIR="
# shellcheck disable=SC2016  # CMake's own ${PROJECT_VERSION}
include='set(PROJECT_VERSION "${PROJECT_VERSION} ('"$short"')")'
version="0.1.0 ($short) in the core"

check "Linux: the core alone, without fused multiply-adds, the commit in its version" \
    "status 0
tar -xzf tadrecomp-src.tar.gz -C tadrecomp-src --strip-components 1
cmake -S tadrecomp-src -B tadrecomp-build -G Ninja $configure -DCMAKE_PROJECT_TADreComp_INCLUDE=RUN/tadrecomp-build/osdos-version.cmake
CFLAGS=-ffp-contract=off CXXFLAGS=-ffp-contract=off MACOSX_DEPLOYMENT_TARGET=unset
$include
cmake --build tadrecomp-build --target tadrecomp_libretro --parallel N
strip out/tadrecomp_libretro.so" \
    "$(built Linux so "$version")"
run=$work/run-Linux
check "Linux: the core and the licence, and nothing else left" \
    "calls
log
out/licence/license.txt
out/tadrecomp_libretro.so" \
    "$(cd "$run" && find . -type f | sed 's|^\./||' | LC_ALL=C sort)"
check "the core as the build left it" "$version" "$(cat "$run/out/tadrecomp_libretro.so")"
check "the licence, a text (mode 644)" "GNU GENERAL PUBLIC LICENSE Version 3 1" \
    "$(cat "$run/out/licence/license.txt") $(find "$run/out/licence/license.txt" -perm 644 | wc -l | tr -d ' ')"
check "Linux: it says what it built" "TAD reComp 0.1.0 ($short): tadrecomp_libretro.so, 0 KB" "$(tail -n 1 "$run/log")"

check "macOS: a dylib for macOS 11, its global symbols kept" \
    "status 0
tar -xzf tadrecomp-src.tar.gz -C tadrecomp-src --strip-components 1
cmake -S tadrecomp-src -B tadrecomp-build -G Ninja $configure -DCMAKE_PROJECT_TADreComp_INCLUDE=RUN/tadrecomp-build/osdos-version.cmake
CFLAGS=-ffp-contract=off CXXFLAGS=-ffp-contract=off MACOSX_DEPLOYMENT_TARGET=11.0
$include
cmake --build tadrecomp-build --target tadrecomp_libretro --parallel N
strip -x out/tadrecomp_libretro.dylib" \
    "$(built Darwin dylib "$version")"

check "Windows: a DLL, the file to include named as MSYS2's CMake reads it" \
    "status 0
tar -xzf tadrecomp-src.tar.gz -C tadrecomp-src --strip-components 1
cmake -S tadrecomp-src -B tadrecomp-build -G Ninja $configure -DCMAKE_PROJECT_TADreComp_INCLUDE=C:/msys64RUN/tadrecomp-build/osdos-version.cmake
CFLAGS=-ffp-contract=off CXXFLAGS=-ffp-contract=off MACOSX_DEPLOYMENT_TARGET=unset
$include
cmake --build tadrecomp-build --target tadrecomp_libretro --parallel N
strip out/tadrecomp_libretro.dll" \
    "$(built MINGW64_NT-10.0-26100 dll "$version" "$work/windows-bin")"

check "FreeBSD: as on Linux" \
    "status 0
tar -xzf tadrecomp-src.tar.gz -C tadrecomp-src --strip-components 1
cmake -S tadrecomp-src -B tadrecomp-build -G Ninja $configure -DCMAKE_PROJECT_TADreComp_INCLUDE=RUN/tadrecomp-build/osdos-version.cmake
CFLAGS=-ffp-contract=off CXXFLAGS=-ffp-contract=off MACOSX_DEPLOYMENT_TARGET=unset
$include
cmake --build tadrecomp-build --target tadrecomp_libretro --parallel N
strip out/tadrecomp_libretro.so" \
    "$(built FreeBSD so "$version")"

check "OpenBSD: the top folder taken off by tar -s" \
    "status 0
tar -xzf tadrecomp-src.tar.gz -C tadrecomp-src -s |^[^/]*/||
cmake -S tadrecomp-src -B tadrecomp-build -G Ninja $configure -DCMAKE_PROJECT_TADreComp_INCLUDE=RUN/tadrecomp-build/osdos-version.cmake
CFLAGS=-ffp-contract=off CXXFLAGS=-ffp-contract=off MACOSX_DEPLOYMENT_TARGET=unset
$include
cmake --build tadrecomp-build --target tadrecomp_libretro --parallel N
strip out/tadrecomp_libretro.so" \
    "$(built OpenBSD so "$version")"

# What the caller already put in CFLAGS and CXXFLAGS is kept, the flag after it.
check "a caller's CFLAGS and CXXFLAGS kept" \
    "CFLAGS=-DEXTRA -ffp-contract=off CXXFLAGS=-O1 -ffp-contract=off MACOSX_DEPLOYMENT_TARGET=unset" \
    "$(run=$work/run-flags
       rm -rf "$run"; mkdir -p "$run"; cp "$work/tadrecomp-src.tar.gz" "$run/"
       printf '#!/bin/sh\necho Linux\n' > "$work/bin/uname"
       (cd "$run" && env -u MACOSX_DEPLOYMENT_TARGET CFLAGS=-DEXTRA CXXFLAGS=-O1 CALLS="$run/calls" REAL_TAR="$real_tar" \
           CORE_EXT=so CORE_TEXT="$version" PATH="$work/bin:$PATH" \
           bash "$script" build out out/license.txt > /dev/null 2>&1)
       sed -n 3p "$run/calls")"

# A core that doesn't carry the commit in its version is refused, and
# nothing is copied.
check "a core without the commit in its version: refused, nothing copied" \
    "status 1
no out" \
    "$(built Linux so "0.1.0 in the core" | sed -n 1p
       [ -e "$work/run-Linux/out" ] && echo "out" || echo "no out")"
check "it says why" "yes" \
    "$(grep -qF "tadrecomp_libretro.so does not carry the version 0.1.0 ($short)" "$work/run-Linux/log" && echo yes || echo no)"

# A source whose CMakeLists.txt names no version of the project's is
# refused before anything is configured.
archive "$work/tadrecomp-src.tar.gz" "project(TADreComp LANGUAGES C CXX)"
check "a source without a version: refused, nothing configured" \
    "status 1
tar -xzf tadrecomp-src.tar.gz -C tadrecomp-src --strip-components 1" \
    "$(built Linux so "$version")"

status=0
(cd "$work/run" && bash "$script" > /dev/null 2> usage) || status=$?
check "usage without arguments" "2 1" "$status $(grep -c '^usage: build-tadrecomp.sh' "$work/run/usage")"
status=0
(cd "$work/run" && bash "$script" build out > /dev/null 2> usage) || status=$?
check "build without the licence's file: refused with the usage" "1 1" \
    "$status $(grep -c 'usage: build-tadrecomp.sh' "$work/run/usage")"
# No CPU flags: every machine of a release plays the same core.
check "no CPU flags" "" "$(grep -nE -- '-m(cpu|arch|tune)=' "$source_dir/build-tadrecomp.sh")"

if [ "$failures" -gt 0 ]; then
    echo "$failures failed"
    exit 1
fi
echo "all passed"
