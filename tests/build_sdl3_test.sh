#!/usr/bin/env bash
# scripts/build-sdl3.sh up to its build, with a stand-in for curl and archives
# made here (no network, no SDL): the download's address and file; an archive
# that isn't the one scripts/engines.env names (RECOMP_SDL_SHA256) refused
# before anything of it is unpacked, downloaded (and then not kept) or there
# already (and then not downloaded again); a SHA-256
# that isn't one, or none, refused before anything is downloaded; and the
# usage without arguments. The build itself is the SDL workflow's
# (.github/workflows/sdl3.yml).
#
#   build_sdl3_test.sh <path to build-sdl3.sh>
set -uo pipefail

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

# The script beside its engines.env, and a curl that says how it was called
# and writes what it is given to write (CURL_BODY) where -o says.
mkdir -p "$work/scripts" "$work/bin"
cp "$source_dir/build-sdl3.sh" "$source_dir/engines.env" "$work/scripts/"
cat > "$work/bin/curl" << 'EOF'
#!/bin/sh
echo "curl $*" >> "$CURL_CALLS"
while [ $# -gt 0 ]; do
    if [ "$1" = "-o" ]; then printf '%s' "$CURL_BODY" > "$2"; fi
    shift
done
EOF
chmod +x "$work/bin/curl"
script="$work/scripts/build-sdl3.sh"
# shellcheck source=/dev/null
. "$work/scripts/engines.env"
export CURL_CALLS="$work/calls"

# An archive laid out as SDL's, which is not SDL's.
mkdir -p "$work/archive/SDL3-$RECOMP_SDL_VERSION"
echo 'project(SDL3)' > "$work/archive/SDL3-$RECOMP_SDL_VERSION/CMakeLists.txt"
tar -czf "$work/not-sdl.tar.gz" -C "$work/archive" "SDL3-$RECOMP_SDL_VERSION"

# Downloaded: SDL's release archive of the version named, refused.
build=$work/build1
out=$(CURL_BODY="not SDL" PATH="$work/bin:$PATH" bash "$script" "$build" "$build/lib" "$build/licenses.txt" 2>&1)
check "the download refused" "1" "$?"
check "the download's address" \
    "curl -fsSL --retry 3 -o $build/SDL3-$RECOMP_SDL_VERSION.tar.gz.part https://github.com/libsdl-org/SDL/releases/download/release-$RECOMP_SDL_VERSION/SDL3-$RECOMP_SDL_VERSION.tar.gz" \
    "$(cat "$work/calls")"
check "it says why" "yes" "$(grep -q "is not the archive scripts/engines.env names (RECOMP_SDL_SHA256)" <<< "$out" && echo yes || echo no)"
check "the download not kept, nothing unpacked, built or written" "" \
    "$(cd "$build" && find . -mindepth 1 ! -name lib | sort)"
check "no library" "" "$(ls -A "$build/lib")"

# One there already, which isn't SDL's, laid out as SDL's: not downloaded
# again, and not unpacked.
build=$work/build2
mkdir -p "$build"
cp "$work/not-sdl.tar.gz" "$build/SDL3-$RECOMP_SDL_VERSION.tar.gz"
rm -f "$work/calls"
CURL_BODY="" PATH="$work/bin:$PATH" bash "$script" "$build" "$build/lib" "$build/licenses.txt" > /dev/null 2>&1
check "an archive there already refused" "1" "$?"
check "and nothing downloaded" "no" "$([ -e "$work/calls" ] && echo yes || echo no)"
check "and not unpacked" "no" "$([ -e "$build/SDL3-$RECOMP_SDL_VERSION" ] && echo yes || echo no)"

# A SHA-256 that isn't one, or none at all: refused before any download.
for case in "short:RECOMP_SDL_SHA256=7322236c" "upper:RECOMP_SDL_SHA256=$(tr 'a-f' 'A-F' <<< "$RECOMP_SDL_SHA256")" \
    "empty:RECOMP_SDL_SHA256=" "no version:RECOMP_SDL_VERSION="; do
    name=${case%%:*}
    line=${case#*:}
    sed "s/^${line%%=*}=.*/$line/" "$source_dir/engines.env" > "$work/scripts/engines.env"
    rm -f "$work/calls"
    build=$work/build-$name
    CURL_BODY="" PATH="$work/bin:$PATH" bash "$script" "$build" "$build/lib" "$build/licenses.txt" > /dev/null 2>&1
    check "engines.env with $name refused" "1" "$?"
    check "engines.env with $name: nothing downloaded" "no" "$([ -e "$work/calls" ] && echo yes || echo no)"
done
cp "$source_dir/engines.env" "$work/scripts/engines.env"

# The usage.
usage=$(bash "$script" 2>&1)
check "the usage without arguments" "1" "$?"
check "the usage says it" "yes" "$(grep -q '^.*usage: build-sdl3.sh <work folder> <folder for the library> <file for the licences>' <<< "$usage" && echo yes || echo no)"

[ "$failures" -eq 0 ] || { echo "$failures check(s) failed"; exit 1; }
echo "All checks passed"
