#!/usr/bin/env bash
# OSD/OS as a package of the BSD it is built on: a FreeBSD package (.pkg,
# pkg-create(8)) or an OpenBSD one (.tgz, pkg_create(1)), made from an
# install staged as it lies under /usr/local (DESTDIR=<root> cmake --install
# build, with FinalBurn Neo's core beside it, scripts/build-fbneo.sh, and
# OSD/OS's own for CV1000 games on the local network,
# scripts/build-fbneo-lan.sh, TAD reComp's core, scripts/build-tadrecomp.sh,
# and the recomp engines' game programs, with no game code, a folder each in
# lib/osdos/: CPS-2 Recomp's, scripts/build-cps2recomp.sh, and Neogecomp's,
# Spelunkomp's and SF3comp's, scripts/build-recomp-bsd.sh).
#
#   scripts/bsd-package.sh <root> <version> <folder>
#
# <version> is the release's tag (v0.0.24, v0.0.24-rc1) or anything else for
# a build that isn't one (0.0.0). The package goes in <folder>, named as the
# release names it, and the last line says which: on FreeBSD
# OSD-OS-<tag>-freebsd-amd64.pkg, as the release's other files are named; on
# OpenBSD OSD-OS-<version>-openbsd-amd64.tgz (OSD-OS-0.0.24-openbsd-amd64.tgz),
# the package's own name, since pkg_add takes a package's name from its
# file's and refuses one whose name inside differs, and an OpenBSD package's
# version is the part of its name that starts with a digit. The packages it
# depends on are the ones the program's own libraries come from, and the
# recomp engines' programs' where the package brings them (SDL 3 among them),
# at the versions the system has where it is built (Qt keeps a program built
# with one version working with the ones after), and those it uses without
# linking them: mpv, which plays every video and whose libmpv Transparent
# Background opens, Qt's SVG module, whose plugin draws the icons, and, with
# the recomp engines' programs, curl, which they ask their online services
# with. RetroArch
# and MAME stay optional, as on every system: the app says how to install them
# where they're needed.
#
# OpenBSD's packages are packed with gzip, which finds only what repeats
# within 32 KB, and the recomp engines' programs are hundreds alike of some
# 6 MB each: FreeBSD's zstd packs them to under a tenth, gzip to two fifths.
# So OpenBSD's package carries them in one zstd archive, which pkg_add
# unpacks where they lie as it installs the package (zstd's own package is one
# Qt needs), and pkg_delete takes away again.
set -euo pipefail

usage="usage: bsd-package.sh <root> <version> <folder>"
root=$(cd "${1:?$usage}" && pwd)
tag=${2:?$usage}
folder=$(cd "${3:?$usage}" && pwd)
prefix=/usr/local
program=$root$prefix/bin/osdos
[ -x "$program" ] || { echo "no program at $program" >&2; exit 1; }
machine=$(uname -m)
# The licences built into what the package brings besides the GPL v3 of all
# of it, each named once.
extra_licenses=""
license() {
    local name
    for name in "$@"; do
        case $extra_licenses in
            *\"$name\"*) ;;
            *) extra_licenses+=", \"$name\"" ;;
        esac
    done
}
# The recomp engines' game programs the package brings, a folder each in
# lib/osdos (scripts/build-cps2recomp.sh, scripts/build-recomp-bsd.sh): their
# sentence in the description, and the licences built into them besides
# their own GPL v3. CPS-2 Recomp's: FAAC's LGPL 2.1 and the BSD licence of
# MAME's cipher and of ymfm. Neogecomp's: FAAC's, libarchive's BSD licence,
# MAME's and ymfm's, and the MIT licence of its tables of the sets' files.
# Spelunkomp's: libarchive's, MAME's and ymfm's, and HyperSquid3's BSD
# licence. SF3comp's: FAAC's, libarchive's and MAME's.
recomps=()
names=()
for dir in "$root$prefix"/lib/osdos/*/; do
    [ -d "$dir" ] || continue
    dir=${dir%/}
    case ${dir##*/} in
        cps2recomp) names+=("CPS-2 Recomp's"); license LGPL21 BSD3CLAUSE ;;
        neogecomp) names+=("Neogecomp's"); license LGPL21 BSD2CLAUSE BSD3CLAUSE MIT ;;
        spelunkomp) names+=("Spelunkomp's"); license BSD2CLAUSE BSD3CLAUSE ;;
        sf3comp) names+=("SF3comp's"); license LGPL21 BSD2CLAUSE BSD3CLAUSE ;;
        *) echo "lib/osdos/${dir##*/}: no recomp engine bsd-package.sh knows" >&2; exit 1 ;;
    esac
    recomps+=("$dir")
done
recomp_desc=""
if [ ${#recomps[@]} -gt 0 ]; then
    # "A's", "A's and B's", "A's, B's and C's".
    listed=${names[0]}
    for ((i = 1; i < ${#names[@]}; i++)); do
        if [ "$i" -eq $((${#names[@]} - 1)) ]; then listed+=" and ${names[i]}"; else listed+=", ${names[i]}"; fi
    done
    recomp_desc="
$(echo "It also brings $listed game programs, built from their source with no game's code in them: they play a player's own sets in their interpreters." |
        fold -s -w 72 | sed 's/ *$//')"
fi
# TAD reComp's libretro core, where the package brings it: its sentence in
# the description, and the licence of ymfm, which is built into it besides
# its own GPL v3.
tadrecomp=$root$prefix/lib/osdos/tadrecomp_libretro.so
tadrecomp_desc=""
if [ -f "$tadrecomp" ]; then
    tadrecomp_desc="
It also brings TAD reComp's libretro core, built from its source, which plays
TAD Corporation's boards from a player's own dumps."
    license BSD3CLAUSE
fi

# 0.0.24 for v0.0.24, 0.0.24rc1 for v0.0.24-rc1 (both systems read the rc as
# coming before the release), 0.0.0 for a build that isn't a release.
case $tag in
    v[0-9]*) version=${tag#v}; version=${version//-/} ;;
    *) version=0.0.0 ;;
esac

# One line, 60 characters at most: pkg_create refuses a longer COMMENT.
comment="VCR-style front end for films, streams and arcade games"
desc="OSD/OS turns a computer into a VCR-style smart TV for CRT and flat
screens: films from local files and Plex, Jellyfin or Emby servers, YouTube,
and arcade games through MAME or FinalBurn Neo with high scores,
RetroAchievements and online play. This package brings FinalBurn Neo's
libretro core, built from its source, and OSD/OS's own build of it for
CV1000 games on the local network; RetroArch and MAME are the system's own
packages.$tadrecomp_desc$recomp_desc
https://osdos.tv"

# The libraries the program and the recomp engines' programs link, by their
# files (ldd's lines differ between the two systems: the path is the field
# that is one).
linked_libraries() {
    local dir file
    {
        ldd "$program"
        for dir in ${recomps[@]+"${recomps[@]}"}; do
            for file in "$dir"/*; do
                if [ -f "$file" ]; then ldd "$file"; fi
            done
        done
    } | awk '{ for (i = 1; i <= NF; i++) if ($i ~ /^\/.*\.so/) print $i }' | sort -u
}

# A JSON string's contents: backslashes and quotes escaped, lines joined
# with \n.
json() {
    printf '%s' "$1" | awk 'BEGIN { ORS = "" } { gsub(/\\/, "\\\\"); gsub(/"/, "\\\""); print (NR > 1 ? "\\n" : "") $0 }'
}

case $(uname -s) in
FreeBSD)
    # Each package as "name origin version", for the manifest.
    packages=$(
        for library in $(linked_libraries); do
            pkg which -q "$library" 2>/dev/null || true
        done | sort -u | while read -r name; do
            [ -n "$name" ] && pkg query '%n %o %v' "$name"
        done
        pkg query '%n %o %v' mpv qt6-svg
        if [ ${#recomps[@]} -gt 0 ]; then pkg query '%n %o %v' curl; fi
    )
    work=$(mktemp -d)
    trap 'rm -rf "$work"' EXIT
    {
        printf '{\n'
        printf '  "name": "osdos",\n  "version": "%s",\n  "origin": "multimedia/osdos",\n' "$version"
        printf '  "comment": "%s",\n' "$(json "$comment")"
        printf '  "maintainer": "https://github.com/mehmetraif/OSD-OS",\n  "www": "https://osdos.tv",\n'
        printf '  "prefix": "%s",\n  "categories": ["multimedia", "games"],\n' "$prefix"
        printf '  "licenselogic": "and",\n  "licenses": ["GPLv3", "FBNEO"%s],\n' "$extra_licenses"
        printf '  "desc": "%s",\n' "$(json "$desc")"
        printf '  "deps": {\n'
        sort -u <<< "$packages" | awk 'NF == 3 { printf "%s    \"%s\": { \"origin\": \"%s\", \"version\": \"%s\" }", (n++ ? ",\n" : ""), $1, $2, $3 } END { printf "\n" }'
        printf '  }\n}\n'
    } > "$work/manifest"
    # Every file, and the folders that are the package's own (@dir), which
    # pkg delete removes with them.
    (cd "$root$prefix" && {
        find . \( -type f -o -type l \) | sed 's|^\./||'
        find share/osdos lib/osdos -type d | sed 's|^|@dir |'
    } | LC_ALL=C sort) > "$work/plist"
    pkg create -M "$work/manifest" -p "$work/plist" -r "$root" -o "$work"
    out=$folder/OSD-OS-$tag-freebsd-$machine.pkg
    mv "$work"/osdos-*.pkg "$out"
    ;;
OpenBSD)
    # Each package as -P pkgpath:stem-*:name, the stem any version of it
    # meets, the name the one fetched when it is missing.
    # pkg_info -E names the package a file is in ("file: package", or the
    # package alone); a file of the base system is in none.
    packages=$(
        for library in $(linked_libraries); do
            pkg_info -qE "$library" 2>/dev/null | head -n 1 | sed -e 's/^.*: //' -e 's/ .*//' || true
        done
        pkg_info -q | grep -E '^(mpv|qt6-qtsvg)-[0-9]'
        if [ ${#recomps[@]} -gt 0 ]; then pkg_info -q | grep -E '^(curl|zstd)-[0-9]'; fi
    )
    depends=()
    while read -r name; do
        [ -n "$name" ] || continue
        depends+=(-P "$(pkg_info -qP "$name" | tail -n 1):${name%%-[0-9]*}-*:$name")
    done < <(sort -u <<< "$packages")
    # The recomp engines' programs in one archive, which looks 128 MB back,
    # twenty programs, and is unpacked with as much memory.
    engines=()
    for dir in ${recomps[@]+"${recomps[@]}"}; do engines+=("${dir##*/}"); done
    archive=lib/osdos/recomp.tar.zst
    work=$(mktemp -d)
    trap 'rm -rf "$work" "$root$prefix/$archive"' EXIT
    if [ ${#engines[@]} -gt 0 ]; then
        tar -C "$root$prefix/lib/osdos" -cf - "${engines[@]}" |
            zstd -q -f -15 --long=27 -o "$root$prefix/$archive"
    fi
    # The description in a file: pkg_create takes it from the argument
    # itself (-d -text) only when it is one line.
    printf '%s\n' "$desc" > "$work/desc"
    # The folders that are the package's own, then every file, each folder
    # before what is in it; the recomp engines' folders without the programs,
    # which the archive brings as the package is installed, root's as the
    # package's other files are, and which are taken away before the folders.
    packed=$(IFS='|'; echo "${engines[*]-}")
    {
        for id in ${engines[@]+"${engines[@]}"}; do echo "@unexec rm -f %D/lib/osdos/$id/*"; done
        (cd "$root$prefix" && {
            find share/osdos lib/osdos -type d | sed 's|$|/|'
            find . \( -type f -o -type l \) | sed 's|^\./||'
        } | grep -vE "^lib/osdos/(${packed:-/})/." | LC_ALL=C sort)
        if [ ${#engines[@]} -gt 0 ]; then
            echo "@exec zstd -dcq --long=27 %D/$archive | tar -xf - -C %D/lib/osdos"
            for id in "${engines[@]}"; do echo "@exec chown -R root:bin %D/lib/osdos/$id"; done
        fi
    } > "$work/plist"
    # The name: stem OSD-OS, the version, and the system and machine as its
    # flavours, which is the file's name too. pkg_create writes the file its
    # argument names, the package's name that without .tgz.
    name=OSD-OS-$version-openbsd-$machine
    (cd "$work" && pkg_create -A "$machine" -B "$root" -p "$prefix" -f "$work/plist" \
        -D COMMENT="$comment" -D FULLPKGPATH=multimedia/osdos -D HOMEPAGE=https://osdos.tv \
        -D MAINTAINER=https://github.com/mehmetraif/OSD-OS -d "$work/desc" "${depends[@]}" "$name.tgz")
    out=$folder/$name.tgz
    mv "$work/$name.tgz" "$out"
    ;;
*)
    echo "not a BSD: $(uname -s)" >&2
    exit 1
    ;;
esac
# The file's own size: du counts the disk blocks written so far, which ZFS
# (FreeBSD's) reports late for a file just made.
echo "$out: osdos $version, $(( $(wc -c < "$out") / 1024 )) KB"
