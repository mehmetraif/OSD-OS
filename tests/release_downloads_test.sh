#!/bin/bash
# The Downloads tables the release workflow writes at the end of a release's
# notes (.github/workflows/release.yml), the images that are a machine's
# operating system in one and the app's files in the other: a row per file
# the release publishes, each table's in the order its page lists them under
# Assets. GitHub lists a release's files by name, case-blind, whatever order
# they were uploaded in, so the rows go in that order and read like the
# Assets list.
#
#   release_downloads_test.sh <path to release.yml>
set -euo pipefail

workflow=$1
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

failures=0
check() {
    local name=$1
    shift
    if "$@"; then
        echo "PASS: $name"
    else
        echo "FAIL: $name"
        failures=$((failures + 1))
    fi
}

# Each row's file, for a made-up tag: the File cell of every row the step
# echoes, which must name one file and nothing else. OpenBSD's package is the
# name its build hands on, the tag's version without the v
# (scripts/bsd-package.sh).
row_files() {
    local cell
    # shellcheck disable=SC2016  # the workflow's own ${TAG} and ${OPENBSD_PACKAGE}, as written
    grep -E '^ +echo "\| \*\*' "$1" | awk -F' [|] ' '{ print $2 }' |
        sed -e 's/\\`/`/g' -e 's/\${TAG}/v1.2.3/g' -e 's/\${OPENBSD_PACKAGE}/OSD-OS-1.2.3-openbsd-amd64.tgz/g' |
        while IFS= read -r cell; do
            [[ $cell =~ ^\`([^\`]+)\`$ ]] || { echo "not one file: $cell" >&2; return 1; }
            echo "${BASH_REMATCH[1]}"
        done
}

count() { printf '%s\n' "$1" | grep -c . || true; }

# The files in the order the release page lists them.
in_assets_order() { [ "$1" == "$(printf '%s\n' "$1" | LC_ALL=C sort -f)" ]; }
out_of_assets_order() { ! in_assets_order "$1"; }

files=$(row_files "$workflow") || files=
rows=$(count "$files")
check "a file per row" test "$rows" -gt 0
check "each file in one row" test "$(count "$(printf '%s\n' "$files" | sort -u)")" -eq "$rows"

# The rows of the table under a heading, alone.
table() { awk -v heading="echo \"### $1\"" 'index($0, "echo \"### ") { on = index($0, heading) } on' "$workflow"; }
table "OSD/OS as the operating system" > "$work/images.yml"
table "OSD/OS as an app on your system" > "$work/apps.yml"
images=$(row_files "$work/images.yml") || images=
apps=$(row_files "$work/apps.yml") || apps=
check "every row under one of the two headings" test "$(($(count "$images") + $(count "$apps")))" -eq "$rows"
check "the images, and they alone, under the operating system" \
    test "$images" == "$(printf '%s\n' "$files" | grep -E '\.(img\.xz|iso)$')"
check "the images' rows in the order of the release's Assets" in_assets_order "$images"
check "the app's rows in the order of the release's Assets" in_assets_order "$apps"

# A row for every file the Publish step uploads, and none for anything else:
# each entry under its files names exactly one of the rows' files.
published=$(awk '/^ +files: \|/ { on = 1; next } on && /^ +[a-z_]+:/ { on = 0 } on && NF { print $1 }' "$workflow")
matched=0
while IFS= read -r glob; do
    hits=0
    while IFS= read -r file; do
        # shellcheck disable=SC2053  # the entry's name is a glob
        [[ $file == ${glob##*/} ]] && hits=$((hits + 1))
    done <<< "$files"
    if [ "$hits" -eq 1 ]; then
        matched=$((matched + 1))
    else
        echo "$glob is in $hits rows" >&2
    fi
done <<< "$published"
check "a row for each file published" test "$matched" -eq "$(count "$published")"
check "no row for a file not published" test "$rows" -eq "$(count "$published")"

# The order check holds a table out of order to account: the first two rows
# swapped are caught.
awk '/^ +echo "\| \*\*/ && ++n <= 2 { held[n] = $0; if (n == 2) { print held[2]; print held[1] }; next } { print }' \
    "$work/apps.yml" > "$work/swapped.yml"
swapped=$(row_files "$work/swapped.yml") || swapped=
check "two rows swapped are out of order" out_of_assets_order "$swapped"

[ "$failures" -eq 0 ]
