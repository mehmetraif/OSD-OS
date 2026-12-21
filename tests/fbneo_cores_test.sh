#!/bin/bash
# scripts/build-fbneo-cores.sh with stand-ins for curl and for the two
# scripts that build the cores: the download's address, the archive unpacked
# twice without its top folder or its project files and then removed, the
# LAN core built before the whole core, and the usage without arguments.
# Then each system's settings both scripts build with (scripts/fbneo-make.sh),
# with stand-ins for uname and make: what make is given, and what it finds in
# its environment, -ffp-contract=off on every system among it.
#
#   fbneo_cores_test.sh <path to build-fbneo-cores.sh>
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

# The script beside its engines.env, with build scripts that say how they
# were called.
mkdir -p "$work/scripts" "$work/bin" "$work/run"
cp "$source_dir/build-fbneo-cores.sh" "$source_dir/engines.env" "$work/scripts/"
for name in build-fbneo build-fbneo-lan; do
    printf 'echo "%s $*" >> calls\n' "$name" > "$work/scripts/$name.sh"
done
printf '#!/bin/sh\necho "curl $*"\n' > "$work/bin/curl"
chmod +x "$work/bin/curl"
script="$work/scripts/build-fbneo-cores.sh"
. "$work/scripts/engines.env"
cd "$work/run"

check "download" \
    "curl -fsSL --retry 3 -o fbneo-src.tar.gz https://github.com/libretro/FBNeo/archive/${FBNEO_COMMIT}.tar.gz" \
    "$(PATH="$work/bin:$PATH" bash "$script" download)"

# An archive as GitHub makes one: everything under one top folder.
mkdir -p "$work/archive/FBNeo-$FBNEO_COMMIT/src/burner" "$work/archive/FBNeo-$FBNEO_COMMIT/projectfiles/xcode"
echo source > "$work/archive/FBNeo-$FBNEO_COMMIT/src/burner/burn.cpp"
echo project > "$work/archive/FBNeo-$FBNEO_COMMIT/projectfiles/xcode/project"
tar -czf fbneo-src.tar.gz -C "$work/archive" "FBNeo-$FBNEO_COMMIT"

bash "$script" build cores cores/fbneo-arcade.dat cores/license.txt
check "both cores built, the LAN core first" \
    "build-fbneo-lan fbneo-lan-src cores cores/license.txt
build-fbneo fbneo-src cores cores/fbneo-arcade.dat cores/license.txt" \
    "$(cat calls)"
check "each copy unpacked without its top folder or project files" \
    "fbneo-lan-src/src/burner/burn.cpp
fbneo-src/src/burner/burn.cpp" \
    "$(find fbneo-src fbneo-lan-src -type f | sort)"
check "the archive removed" "no" "$([ -e fbneo-src.tar.gz ] && echo yes || echo no)"

status=0
bash "$script" > /dev/null 2> usage || status=$?
check "usage without arguments" "2 1" "$status $(grep -c '^usage: build-fbneo-cores.sh' usage)"

# fbneo_make on each system it serves: a stand-in make that says what it
# was given, with FBNEO_DEFINES and LDFLAGS from its environment, and a
# stand-in uname naming the system.
mkdir -p "$work/make-bin"
cat > "$work/make-bin/make" << 'EOF'
#!/bin/sh
echo "args: $*"
echo "FBNEO_DEFINES=${FBNEO_DEFINES-unset} LDFLAGS=${LDFLAGS-unset}"
EOF
cp "$work/make-bin/make" "$work/make-bin/gmake"
chmod +x "$work/make-bin/make" "$work/make-bin/gmake"
made() {  # system
    printf '#!/bin/sh\necho %s\n' "$1" > "$work/make-bin/uname"
    chmod +x "$work/make-bin/uname"
    env -u FBNEO_DEFINES -u LDFLAGS PATH="$work/make-bin:$PATH" bash -c \
        '. "$1"; fbneo_make src GIT_VERSION=abc1234 GIT_DATE=2026-01-01 > "$2"; sed "s/-j[0-9]*/-jN/" "$2"; echo "ext=$ext"' \
        made "$source_dir/fbneo-make.sh" "$work/made"
}
check "Linux: the makefile's own build, without fused multiply-adds" \
    "args: -C src/src/burner/libretro -jN GIT_VERSION=abc1234 GIT_DATE=2026-01-01
FBNEO_DEFINES=-ffp-contract=off LDFLAGS=unset
ext=so" "$(made Linux)"
check "macOS: the same" \
    "args: -C src/src/burner/libretro -jN GIT_VERSION=abc1234 GIT_DATE=2026-01-01
FBNEO_DEFINES=-ffp-contract=off LDFLAGS=unset
ext=dylib" "$(made Darwin)"
check "Windows: MinGW's compilers, linked statically, the same flag" \
    "args: -C src/src/burner/libretro -jN GIT_VERSION=abc1234 GIT_DATE=2026-01-01 CC=gcc CXX=g++
FBNEO_DEFINES=-ffp-contract=off LDFLAGS=-static
ext=dll" "$(made MINGW64_NT-10.0-26100)"
mkdir -p src
for bsd in FreeBSD OpenBSD; do
    # OpenBSD's: its swap macros undefined by a header in the source.
    extra=""
    [ "$bsd" = OpenBSD ] && extra=" -include $PWD/src/osdos-openbsd.h"
    # shellcheck disable=SC2016  # the makefile's own $(VERSION_SCRIPT)
    check "$bsd: the system's compilers, the flag and the GBA define" \
        'args: -C src/src/burner/libretro -jN GIT_VERSION=abc1234 GIT_DATE=2026-01-01 CC=cc CXX=c++ SHARED=-shared -Wl,--version-script=$(VERSION_SCRIPT)
FBNEO_DEFINES=-ffp-contract=off -DGBAPPU_WORKER_DISABLE'"$extra"' LDFLAGS=unset
ext=so' "$(made "$bsd")"
done
check "OpenBSD: the header undefines its swap macros after <sys/types.h>" \
    "#include <sys/types.h>
#undef swap16
#undef swap32
#undef swap64" "$(cat src/osdos-openbsd.h)"
# What the caller already put in FBNEO_DEFINES is kept, the flag after it.
check "a caller's FBNEO_DEFINES kept" "FBNEO_DEFINES=-DEXTRA -ffp-contract=off LDFLAGS=unset" \
    "$(printf '#!/bin/sh\necho Linux\n' > "$work/make-bin/uname"
       env -u LDFLAGS FBNEO_DEFINES=-DEXTRA PATH="$work/make-bin:$PATH" bash -c \
           '. "$1"; fbneo_make src | sed -n 2p' made "$source_dir/fbneo-make.sh")"
# No CPU flags: every machine of a release plays the same cores.
check "no CPU flags" "" "$(grep -nE -- '-m(cpu|arch|tune)=' "$source_dir/fbneo-make.sh")"

# The LAN core's patch goes in with no fuzz: scripts/build-fbneo-lan.sh
# beside a small patch of its own, with stand-ins for make (which leaves a
# core where the makefile does) and strip, against three sources: as the
# patch was made, the same a few lines further down (an offset, taken), and
# one whose context differs at a hunk's edge, which patch's default fuzz
# would take and the script must refuse before anything is built.
lan=$work/lan
mkdir -p "$lan/scripts" "$lan/bin"
cp "$source_dir/build-fbneo-lan.sh" "$source_dir/fbneo-make.sh" "$source_dir/engines.env" "$lan/scripts/"
cat > "$lan/scripts/fbneo-lan.patch" << 'EOF'
--- a/src/burn/drv.cpp
+++ b/src/burn/drv.cpp
@@ -2,7 +2,7 @@
 two
 three
 four
-five
+FIVE
 six
 seven
 eight
EOF
printf '#!/bin/sh\necho Linux\n' > "$lan/bin/uname"
cat > "$lan/bin/make" << 'EOF'
#!/bin/sh
echo made >> "$LAN_CALLS"
touch "$2/fbneo_libretro.so"
EOF
cp "$lan/bin/make" "$lan/bin/gmake"
printf '#!/bin/sh\n:\n' > "$lan/bin/strip"
chmod +x "$lan/bin/uname" "$lan/bin/make" "$lan/bin/gmake" "$lan/bin/strip"
lan_source() {  # folder, lines before the hunk's, its first context line
    mkdir -p "$1/src/burn" "$1/src/burner/libretro"
    echo "the licence" > "$1/src/license.txt"
    local before
    read -ra before <<< "$2"
    printf '%s\n' "${before[@]}" one "$3" three four five six seven eight nine | sed '/^$/d' > "$1/src/burn/drv.cpp"
}
lan_build() {  # folder: the script's status and what was made
    local status=0
    : > "$lan/calls"
    LAN_CALLS=$lan/calls PATH="$lan/bin:$PATH" bash "$lan/scripts/build-fbneo-lan.sh" \
        "$1" "$1-out" "$1-out/license.txt" > /dev/null 2>&1 || status=$?
    echo "$status $(wc -l < "$lan/calls") $(grep -c '^FIVE$' "$1/src/burn/drv.cpp")"
}
lan_source "$lan/exact" "" two
check "the LAN patch as it was made: in, and the core built" "0 1 1" "$(lan_build "$lan/exact")"
lan_source "$lan/offset" "zero-a zero-b" two
check "the LAN patch a few lines down: in, and the core built" "0 1 1" "$(lan_build "$lan/offset")"
lan_source "$lan/fuzzy" "" "two, changed"
check "a source the patch needs fuzz for: one patch's default takes" "0" \
    "$(cp -r "$lan/fuzzy" "$lan/fuzzy-default"
       patch -s -d "$lan/fuzzy-default" -p1 -i "$lan/scripts/fbneo-lan.patch" > /dev/null 2>&1; echo $?)"
check "the LAN patch that needs fuzz: refused, nothing built" "1 0 0" "$(lan_build "$lan/fuzzy" | sed 's/^[1-9][0-9]* /1 /')"

if [ "$failures" -gt 0 ]; then
    echo "$failures failed"
    exit 1
fi
echo "all passed"
