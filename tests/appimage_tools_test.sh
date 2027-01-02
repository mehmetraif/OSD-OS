#!/usr/bin/env bash
# The tools the AppImage is made with (scripts/build-appimage.sh): each a
# release by its version and SHA-256, never a "continuous" build, whose file
# changes under its name. fetch_tool, taken from the script, on files of the
# test's own (file:// addresses, no network): the right file is taken and can
# be run, another one is refused and not left behind, one cached by an earlier
# build is checked and replaced when it is another version's, one on PATH is
# used as it is.
#   appimage_tools_test.sh <build-appimage.sh>
set -u

SCRIPT="$1"
fails=0
fail() { echo "FAIL: $1"; fails=$((fails + 1)); }
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

# Every tool by a version: no address of a build that changes, and each
# version and SHA-256 there and of its form.
grep -v '^[[:space:]]*#' "$SCRIPT" | grep -q continuous && fail "the script still fetches a continuous build"
for tool in LD LDQT AT RUNTIME; do
    version=$(sed -n "s/^${tool}_VERSION=//p" "$SCRIPT")
    sum=$(sed -n "s/^${tool}_SHA256=//p" "$SCRIPT")
    [ -n "$version" ] || fail "${tool} has no version"
    printf '%s\n' "$sum" | grep -qxE '[0-9a-f]{64}' || fail "${tool}'s SHA-256 is '$sum'"
    grep -q "fetch_tool .*\"\$${tool}_SHA256\"" "$SCRIPT" || fail "${tool} is fetched without its SHA-256"
    grep -q "/releases/download/\$${tool}_VERSION/" "$SCRIPT" || fail "${tool} isn't fetched by its version"
done
[ "$(grep -c 'releases/download/' "$SCRIPT")" = 4 ] || fail "the script downloads something else too"
# appimagetool fetches a runtime itself, unchecked, unless it is given one.
grep -q '"$APPIMAGETOOL" --runtime-file "$RUNTIME"' "$SCRIPT" || fail "appimagetool isn't given the runtime"

log() { echo "$*" >&2; }
eval "$(sed -n '/^# TOOLS_BEGIN/,/^# TOOLS_END/p' "$SCRIPT")"
type fetch_tool > /dev/null 2>&1 || { echo "FAIL: no fetch_tool in $SCRIPT"; exit 1; }
TOOLS_DIR="$WORK/tools"
sum() { sha256sum < "$1" | cut -d' ' -f1; }

printf '#!/bin/sh\necho good\n' > "$WORK/good"
printf '#!/bin/sh\necho bad\n' > "$WORK/bad"
good=$(sum "$WORK/good")

out=$(fetch_tool osdos-test-tool "$good" "file://$WORK/good" 2> /dev/null) || fail "the right file was refused"
[ "$out" = "$TOOLS_DIR/osdos-test-tool" ] || fail "its path is '$out'"
[ "$("$out")" = good ] || fail "the tool doesn't run"
# Cached: no download (its address is gone).
out=$(fetch_tool osdos-test-tool "$good" "file://$WORK/gone" 2> "$WORK/log") || fail "the cached file was fetched again: $(cat "$WORK/log")"
# A cached one of another version, or changed since.
cp "$WORK/bad" "$TOOLS_DIR/osdos-test-tool"
out=$(fetch_tool osdos-test-tool "$good" "file://$WORK/good" 2> /dev/null) || fail "a cached file of another version wasn't replaced"
[ "$("$out")" = good ] || fail "a cached file of another version was used"
# Another file at the address: refused, nothing of it left to be run, now or
# by the next build, and the script's set -e ends the build there.
rm -f "$TOOLS_DIR/osdos-test-tool"
if out=$(fetch_tool osdos-test-tool "$good" "file://$WORK/bad" 2> "$WORK/log"); then
    fail "another file was taken: $out"
fi
grep -q "$(sum "$WORK/bad")" "$WORK/log" || fail "no word of the SHA-256 it has: $(cat "$WORK/log")"
[ -z "$(ls -A "$TOOLS_DIR")" ] || fail "the refused file was left: $(ls -A "$TOOLS_DIR")"
if bash -c "set -euo pipefail; log() { :; }; TOOLS_DIR='$TOOLS_DIR'
        $(sed -n '/^# TOOLS_BEGIN/,/^# TOOLS_END/p' "$SCRIPT")
        T=\"\$(fetch_tool osdos-test-tool $good file://$WORK/bad)\"; echo \"went on with \$T\"" > "$WORK/log" 2>&1; then
    fail "the build goes on past a refused tool: $(cat "$WORK/log")"
fi
# One the machine has already.
mkdir -p "$WORK/path"
cp "$WORK/good" "$WORK/path/osdos-test-tool"
chmod +x "$WORK/path/osdos-test-tool"
out=$(PATH="$WORK/path:$PATH" fetch_tool osdos-test-tool "$good" "file://$WORK/gone" 2> /dev/null)
[ "$out" = "$WORK/path/osdos-test-tool" ] || fail "the one on PATH wasn't used: '$out'"

if [ "$fails" -ne 0 ]; then
    echo "$fails failed"
    exit 1
fi
echo "all passed"
