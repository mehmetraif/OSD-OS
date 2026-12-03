#!/usr/bin/env bash
# OSD/OS's own SDL 3 (scripts/build-sdl3.sh) taken through SDL's dynamic API
# by a program with SDL linked into it, as each of CPS-2 Recomp's games has
# (tests/recomp_sdl_override.c, built here against a static SDL 3 of the
# games' version made without KMS/DRM, as theirs is; no game of theirs is
# used):
#
# - on its own SDL, the program has no kmsdrm among its video drivers and
#   opens no SDL library;
# - with SDL3_DYNAMIC_API naming OSD/OS's library, the calls go to that
#   library, which is in its memory: kmsdrm is among the drivers, the version
#   is the library's (the program's own or newer), SDL starts and makes a
#   window, and SDL says nothing of the override;
# - with an older SDL 3 library, SDL refuses it ("Couldn't override SDL
#   library") and the program plays on its own SDL, which still starts;
# - with a file that isn't there, SDL says it couldn't load one, and goes on
#   on its own.
#
# SDL starts on its offscreen driver: a runner has no screen.
#
#   recomp_sdl_override_test.sh <OSD/OS's libSDL3.so.0> <a static SDL 3's prefix> [<an older libSDL3.so.0>]
#
# Without the first two it is skipped (77): the SDL workflow
# (.github/workflows/sdl3.yml) builds all three and runs it after the build.
# The regression tests' CMake runs it where they are given
# (-DOSDOS_TEST_RECOMP_SDL=, -DOSDOS_TEST_SDL3_STATIC=, -DOSDOS_TEST_SDL3_OLDER=).
set -uo pipefail

library=${1:-}
static=${2:-}
older=${3:-}
here=$(cd "$(dirname "$0")" && pwd)
if [ -z "$library" ] || [ -z "$static" ]; then
    echo "SKIP: no SDL 3 to try: give OSD/OS's libSDL3.so.0 (scripts/build-sdl3.sh) and a static SDL 3's prefix (the SDL workflow builds both)"
    exit 77
fi
for file in "$library" "$static/lib/libSDL3.a" "$static/lib/pkgconfig/sdl3.pc" ${older:+"$older"}; do
    [ -f "$file" ] || { echo "FAIL: $file is not there"; exit 1; }
done
library=$(cd "$(dirname "$library")" && pwd)/$(basename "$library")
[ -z "$older" ] || older=$(cd "$(dirname "$older")" && pwd)/$(basename "$older")

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

failures=0
check() {  # name, expected, actual
    if [ "$2" == "$3" ]; then
        echo "PASS: $1"
    else
        echo "FAIL: $1"
        diff <(printf '%s\n' "$2") <(printf '%s\n' "$3") || true
        failures=$((failures + 1))
    fi
}
# A line of the program's output: what follows "<name>: ".
said() {  # output, name
    sed -n "s/^$2: //p" <<< "$1" | head -n1
}
has() {  # list, word
    tr ' ' '\n' <<< "$1" | grep -qx "$2" && echo yes || echo no
}

# The program, linked with the static SDL alone, as the games are.
read -r -a flags <<< "$(PKG_CONFIG_PATH="$static/lib/pkgconfig" pkg-config --static --cflags --libs sdl3)"
if ! "${CC:-cc}" -O1 -o "$work/program" "$here/recomp_sdl_override.c" "${flags[@]}" 2> "$work/cc.txt"; then
    cat "$work/cc.txt"
    echo "FAIL: the program doesn't build against $static"
    exit 1
fi
check "the program has no SDL library to open at start" "" \
    "$(readelf -d "$work/program" | sed -n 's/.*(NEEDED).*\[\(libSDL3[^]]*\)\].*/\1/p')"

run() {  # SDL3_DYNAMIC_API's value ("" for none); output in $work/out, $work/err
    env -u DISPLAY -u WAYLAND_DISPLAY -u SDL3_DYNAMIC_API SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy \
        ${1:+SDL3_DYNAMIC_API="$1"} "$work/program" > "$work/out" 2> "$work/err"
    echo "exit: $?" >> "$work/out"
}

# On its own SDL.
run ""
own=$(cat "$work/out")
sed 's/^/  /' "$work/out"
built=$(said "$own" "built with")
check "its own SDL: the version it was built with" "$built" "$(said "$own" version)"
check "its own SDL has no KMS/DRM, as the games' doesn't" "no" "$(has "$(said "$own" video)" kmsdrm)"
check "its own SDL starts" "offscreen" "$(said "$own" started)"
check "no SDL library opened" "" "$(said "$own" loaded)"
check "it ends" "0" "$(said "$own" exit)"

# On OSD/OS's.
run "$library"
over=$(cat "$work/out")
sed 's/^/  /' "$work/out"
check "OSD/OS's SDL answers: kmsdrm among the video drivers" "yes" "$(has "$(said "$over" video)" kmsdrm)"
check "OSD/OS's SDL is in its memory" "$library" "$(said "$over" loaded)"
version=$(said "$over" version)
check "OSD/OS's SDL is the program's version or newer" "$built" \
    "$(printf '%s\n%s\n' "$built" "$version" | sort -t. -k1,1n -k2,2n -k3,3n | head -n1)"
check "SDL starts through it" "offscreen" "$(said "$over" started)"
check "a window made through it" "made" "$(said "$over" window)"
check "SDL says nothing of the override" "" "$(cat "$work/err")"
check "it ends" "0" "$(said "$over" exit)"

# On an older SDL 3: refused, the program's own SDL.
if [ -n "$older" ]; then
    run "$older"
    refused=$(cat "$work/out")
    sed 's/^/  /' "$work/err" "$work/out"
    check "an older SDL refused, as SDL says" "yes" \
        "$(grep -q -F "Couldn't override SDL library. Using a newer SDL build might help." "$work/err" && echo yes || echo no)"
    check "the program on its own SDL: no kmsdrm" "no" "$(has "$(said "$refused" video)" kmsdrm)"
    check "the program on its own SDL: its version" "$built" "$(said "$refused" version)"
    check "its own SDL starts" "offscreen" "$(said "$refused" started)"
    check "it ends" "0" "$(said "$refused" exit)"
else
    echo "(no older SDL 3 given: its refusal is not tried)"
fi

# A library that isn't there.
run "$work/none/libSDL3.so.0"
check "a file that isn't there: SDL says so" "yes" \
    "$(grep -q -F "Couldn't load an overriding SDL library." "$work/err" && echo yes || echo no)"
check "and the program goes on on its own SDL" "offscreen" "$(said "$(cat "$work/out")" started)"

[ "$failures" -eq 0 ] || { echo "$failures check(s) failed"; exit 1; }
echo "All checks passed"
