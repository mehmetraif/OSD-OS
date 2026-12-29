#!/bin/bash
# scripts/bsd-package.sh's OpenBSD package, with stand-ins for uname, ldd,
# pkg_info and pkg_create: the recomp engines' programs in one zstd archive
# and not among its files, the packages it depends on, and the lines pkg_add
# and pkg_delete run, run here as they do: every program where it was, and
# gone again.
#
#   bsd_package_test.sh <path to bsd-package.sh>
set -euo pipefail

script=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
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

mkdir -p "$work/bin" "$work/out"
stand_in() { printf '#!/bin/bash\n%s\n' "$2" > "$work/bin/$1"; chmod +x "$work/bin/$1"; }
stand_in uname 'if [ "${1-}" = -m ]; then echo amd64; else echo OpenBSD; fi'
stand_in ldd 'echo "        0 0 rlib 0 1 0 /usr/local/lib/libQt6Core.so.4.0"'
stand_in pkg_info 'case $1 in
    -qE) echo "/usr/local/lib/libQt6Core.so.4.0: qt6-qtbase-6.9.1" ;;
    -qP) echo "some/path" ;;
    -q) printf "%s\n" bash-5.2 curl-8.1 mpv-0.40 qt6-qtsvg-6.9.1 zstd-1.5.7 ;;
esac'
# What it was given, and the files its list names, as the package has them.
stand_in pkg_create 'while [ $# -gt 1 ]; do
    case $1 in
        -f) list=$2; shift ;;
        -B) base=$2; shift ;;
        -P) echo "$2" >> "$OUT/depends"; shift ;;
        -A | -p | -D | -d) shift ;;
    esac
    shift
done
cp "$list" "$OUT/list"
mkdir -p "$OUT/installed/usr/local"
grep -v "^@" "$list" | while read -r file; do
    if [ "${file%/}" != "$file" ]; then
        mkdir -p "$OUT/installed/usr/local/$file"
    else
        mkdir -p "$OUT/installed/usr/local/$(dirname "$file")"
        cp -p "$base/usr/local/$file" "$OUT/installed/usr/local/$file"
    fi
done
echo package > "$1"'
stand_in chown 'echo "chown $*" >> "$OUT/chown"'

stage() {
    rm -rf "$work/stage" "$work/out"
    mkdir -p "$work/stage/usr/local/bin" "$work/stage/usr/local/lib/osdos" \
        "$work/stage/usr/local/share/osdos/assets" "$work/out"
    echo app > "$work/stage/usr/local/bin/osdos"
    chmod +x "$work/stage/usr/local/bin/osdos"
    echo core > "$work/stage/usr/local/lib/osdos/fbneo_libretro.so"
    echo icon > "$work/stage/usr/local/share/osdos/assets/icon.svg"
}
make_package() {
    OUT=$work/out PATH=$work/bin:$PATH bash "$script" "$work/stage" v1.2.3 "$work/out" > /dev/null
}
# The list's lines of a kind run as pkg_add and pkg_delete run them.
run_lines() {
    grep "^@$1 " "$work/out/list" | cut -d ' ' -f 2- | sed "s|%D|$work/out/installed/usr/local|g" |
        while read -r line; do OUT=$work/out PATH=$work/bin:$PATH sh -c "$line"; done
}
listing() { (cd "$1/usr/local" && find . -type f ! -name recomp.tar.zst -exec ls -l {} + | awk '{ print $1, $5, $NF }' | LC_ALL=C sort -k 3); }

stage
for id in cps2recomp neogecomp; do
    mkdir -p "$work/stage/usr/local/lib/osdos/$id"
    for game in one two; do
        head -c 300000 /dev/zero | tr '\0' "${id:0:1}" > "$work/stage/usr/local/lib/osdos/$id/$game"
        echo "$game" >> "$work/stage/usr/local/lib/osdos/$id/$game"
        chmod 755 "$work/stage/usr/local/lib/osdos/$id/$game"
    done
done
staged=$(listing "$work/stage")
make_package
check "the package is named by its version" "OSD-OS-1.2.3-openbsd-amd64.tgz" "$(cd "$work/out" && ls OSD-OS-*)"
check "the programs' folders and the archive are its files, not the programs" \
"bin/osdos
lib/osdos/
lib/osdos/cps2recomp/
lib/osdos/fbneo_libretro.so
lib/osdos/neogecomp/
lib/osdos/recomp.tar.zst
share/osdos/
share/osdos/assets/
share/osdos/assets/icon.svg" "$(grep -v '^@' "$work/out/list")"
check "the packages it depends on" \
"some/path:curl-*:curl-8.1
some/path:mpv-*:mpv-0.40
some/path:qt6-qtbase-*:qt6-qtbase-6.9.1
some/path:qt6-qtsvg-*:qt6-qtsvg-6.9.1
some/path:zstd-*:zstd-1.5.7" "$(cat "$work/out/depends")"
check "the stage is left as it was" "" "$(find "$work/stage" -name recomp.tar.zst)"
run_lines exec
check "every program is where it was once installed" "$staged" "$(listing "$work/out/installed")"
check "the programs are root's" \
"chown -R root:bin $work/out/installed/usr/local/lib/osdos/cps2recomp
chown -R root:bin $work/out/installed/usr/local/lib/osdos/neogecomp" "$(cat "$work/out/chown")"
check "the programs are taken away before the files" "2" "$(sed '/^@unexec/!q' "$work/out/list" | grep -c '^@unexec')"
run_lines unexec
check "no program is left, the folders are pkg_delete's" \
"./cps2recomp
./neogecomp" "$(cd "$work/out/installed/usr/local/lib/osdos" && find . -mindepth 1 -path '*recomp*' ! -name '*.zst' -o -mindepth 1 -path '*neogecomp*' | LC_ALL=C sort)"

# A package without the engines: no archive, nothing to run, no zstd.
stage
make_package
check "without the engines, nothing is run" "" "$(grep '^@' "$work/out/list" || true)"
check "without the engines, no archive" "" "$(grep recomp "$work/out/list" || true)"
check "without the engines, neither curl nor zstd" "" "$(grep -E 'curl|zstd' "$work/out/depends" || true)"

if [ "$failures" -gt 0 ]; then echo "$failures check(s) failed"; exit 1; fi
echo "every check passed"
