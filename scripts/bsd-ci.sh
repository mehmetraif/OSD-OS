#!/usr/bin/env bash
# What the FreeBSD and OpenBSD build workflows (.github/workflows/freebsd.yml,
# openbsd.yml) run in their virtual machine, once the system's packages are
# installed: the app built and installed into stage/, the regression tests
# built and run, FinalBurn Neo's two cores built into fbneo/ from
# fbneo-src.tar.gz (scripts/build-fbneo-cores.sh, unless a run before kept
# them there), TAD reComp's core built into tadrecomp/ from
# tadrecomp-src.tar.gz (scripts/build-tadrecomp.sh, unless a run before kept
# it there), CPS-2 Recomp's game programs, with no game code, built into
# cps2recomp/ from cps2recomp-src.tar.gz, faac-src.tar.gz and
# libarchive-src.tar.gz (scripts/build-cps2recomp.sh, unless a run before
# kept them there), the other recomp engines' programs put in from
# recomp-<id>.tar.gz (scripts/build-recomp-bsd.sh, built by the workflow's
# job for each), the system's package made (scripts/bsd-package.sh), then
# installed as a user installs it, the cores loaded, every recomp engine's
# programs and the app started from it, and removed again.
#
#   scripts/bsd-ci.sh <version>
#
# The version is the release's tag, or dev (a package of version 0.0.0). It
# runs in the repository's root, where the workflow downloads FinalBurn
# Neo's and TAD reComp's source and leaves the package.
set -euo pipefail

usage="usage: bsd-ci.sh <version>"
version=${1:?$usage}
cd "$(dirname "$0")/.."

system=$(uname -s)
case "$system" in
    FreeBSD | OpenBSD) ;;
    *) echo "bsd-ci.sh: for FreeBSD or OpenBSD, not $system" >&2; exit 1 ;;
esac

if [ "$system" = OpenBSD ]; then
    # FinalBurn Neo's larger files take more memory to compile than
    # a process may have by default.
    ulimit -d unlimited 2> /dev/null || true
fi
uname -a
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/usr/local \
  -DCMAKE_INSTALL_PREFIX=/usr/local -DAPP_VERSION="$version"
cmake --build build --parallel
DESTDIR="$PWD/stage" cmake --install build
cmake -S tests -B build-tests -G Ninja -DCMAKE_PREFIX_PATH=/usr/local
cmake --build build-tests --parallel
status=0
QT_QPA_PLATFORM=offscreen ctest --test-dir build-tests --output-on-failure --timeout 300 || status=$?
# A handler or a deferred call that ran on a view its Loader had
# let go: a warning on Linux, a crash on OpenBSD, so any is listed.
grep -n "invalid context\|delayed function evaluation" build-tests/Testing/Temporary/LastTest.log || true
[ "$status" -eq 0 ]

# The list of games is written once both cores are built.
if [ ! -f fbneo/share/osdos/fbneo/fbneo-arcade.dat ]; then
    bash scripts/build-fbneo-cores.sh build fbneo/lib/osdos fbneo/share/osdos/fbneo/fbneo-arcade.dat \
      fbneo/share/osdos/fbneo/license.txt
fi
tar -C fbneo -cf - . | tar -C stage/usr/local -xf -
# TAD reComp's core: its licence is written once the core is built and
# carries its version.
if [ ! -f tadrecomp/share/osdos/tadrecomp/license.txt ]; then
    bash scripts/build-tadrecomp.sh build tadrecomp/lib/osdos tadrecomp/share/osdos/tadrecomp/license.txt
fi
tar -C tadrecomp -cf - . | tar -C stage/usr/local -xf -
# CPS-2 Recomp's programs: their notes are written once every program is
# built and has started.
if [ ! -f cps2recomp/share/osdos/cps2recomp/SOURCE.txt ]; then
    bash scripts/build-cps2recomp.sh build cps2recomp/lib/osdos/cps2recomp cps2recomp/share/osdos/cps2recomp
fi
tar -C cps2recomp -cf - . | tar -C stage/usr/local -xf -
# The other recomp engines' programs, built by the workflow's job for each
# (scripts/build-recomp-bsd.sh) and handed over as recomp-<id>.tar.gz.
for id in $(bash scripts/build-recomp-bsd.sh list); do
    if [ ! -f "recomp-$id.tar.gz" ]; then
        echo "recomp-$id.tar.gz is not here: the workflow's recomp job for $id brings it" >&2
        exit 1
    fi
    tar -C stage/usr/local -xzf "recomp-$id.tar.gz"
done
bash scripts/bsd-package.sh stage "$version" .

case "$system" in
    FreeBSD)
        package=$(ls OSD-OS-*-freebsd-amd64.pkg)
        # Installed as a user installs it, with mpv, which none of the
        # program's libraries brings, taken away first.
        pkg delete -y mpv
        if pkg install -y "./$package"; then
            echo "pkg install brought the package and what it needs"
        else
            echo "pkg install can't take the file: its packages first, then pkg add"
            pkg install -y mpv
            pkg add "./$package"
        fi
        pkg info osdos ;;
    OpenBSD)
        package=$(ls OSD-OS-*-openbsd-amd64.tgz)
        # Installed as a user installs it, with mpv, which none of the
        # program's libraries brings, taken away first: pkg_add fetches
        # what the package needs from the mirror. The package isn't
        # signed with OpenBSD's key (-D unsigned). Its stem is OSD-OS.
        pkg_delete mpv
        pkg_add -I -D unsigned "./$package"
        pkg_info OSD-OS ;;
esac
/usr/local/bin/osdos --core-info /usr/local/lib/osdos/fbneo_libretro.so
lan=$(/usr/local/bin/osdos --core-info /usr/local/lib/osdos/osdos_lan_libretro.so)
echo "$lan"
grep -qx 'name=OSD-OS LAN Core' <<< "$lan"
# TAD reComp's, named as RetroArch matches it: its version the project's
# with the commit scripts/engines.env names.
tad=$(/usr/local/bin/osdos --core-info /usr/local/lib/osdos/tadrecomp_libretro.so)
echo "$tad"
tad_commit=$(sed -n 's/^TADRECOMP_COMMIT=//p' scripts/engines.env)
grep -qx 'name=TAD reComp' <<< "$tad"
grep -qx "version=[0-9.]* (${tad_commit:0:7})" <<< "$tad"
# Every recomp engine's programs from the package, with the libraries its
# dependencies brought: each started with no display, as upstream's CI starts
# them, listing its features (read to the end: grep -q would stop reading at
# the line it looks for, and the program's next write fail with pipefail).
for id in cps2recomp $(bash scripts/build-recomp-bsd.sh list); do
    programs=(/usr/local/lib/osdos/"$id"/*)
    if [ ! -f "${programs[0]}" ]; then
        echo "the package brings no $id programs" >&2
        exit 1
    fi
    ldd "${programs[0]}"
    count=0
    for program in "${programs[@]}"; do
        if ! "$program" --list-features | grep free_play > /dev/null; then
            echo "$program does not start from the package" >&2
            exit 1
        fi
        count=$((count + 1))
    done
    echo "$id: $count programs start from the package"
done
bash tests/app_smoke_test.sh /usr/local/bin/osdos /usr/local/share/osdos /usr/local/lib/qt6/qml

case "$system" in
    FreeBSD) pkg delete -y osdos ;;
    OpenBSD) pkg_delete OSD-OS ;;
esac
# Removed whole.
for path in /usr/local/bin/osdos /usr/local/lib/osdos /usr/local/share/osdos; do
    if [ -e "$path" ]; then
        echo "$path is left after the package is removed" >&2
        exit 1
    fi
done
