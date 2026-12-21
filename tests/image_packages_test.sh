#!/usr/bin/env bash
# The OSD/OS image installs what scripts/install.sh installs on Raspberry Pi
# OS Lite (os/stage-osdos/00-packages/00-packages-nr), so a card made from the
# image and an installed system run with the same packages: every package the
# installer's apt-get installs is in the image's list, less qt6-wayland
# (desktop sessions only) and what Raspberry Pi OS Lite already has and the
# installer adds for a minimal Debian (alsa-utils aside, which the image
# names too: network-manager, bluez, iw, rfkill). A package
# added to one list and not the other fails here. And the Arcade's own part
# of the image (os/stage-osdos/08-arcade/00-packages-nr), which the installer
# leaves to the system: MAME, its data and RetroArch, and the Vulkan driver
# CPS-2 Recomp's games draw with (mesa-vulkan-drivers: v3dv on a Pi 4 and 5),
# each there.
#   image_packages_test.sh <scripts/install.sh> <os/stage-osdos/00-packages/00-packages-nr> \
#     <os/stage-osdos/08-arcade/00-packages-nr>
set -u

INSTALL_SH="$1"
IMAGE_LIST="$2"
ARCADE_LIST="$3"

# The packages of every `sudo apt-get install -y` in the installer, its lines
# joined where they end in a backslash, up to a `||` or the command's end.
installer_packages() {
    awk '
        { line = line $0 }
        /\\$/ { sub(/\\$/, " ", line); next }
        { if (line ~ /^[[:space:]]*sudo apt-get install /) print line; line = "" }
    ' "$INSTALL_SH" | while read -r -a words; do
        for word in "${words[@]:3}"; do
            case $word in
                '||') break ;;
                -*) ;;
                *) echo "$word" ;;
            esac
        done
    done | sort -u
}

list_packages() {  # a stage's list
    sed 's/#.*//' "$1" | tr -s ' \t' '\n\n' | sed '/^$/d' | sort -u
}

installer=$(installer_packages)
image=$(list_packages "$IMAGE_LIST")
arcade=$(list_packages "$ARCADE_LIST")

failures=0
check() {  # what, expected, actual
    if [ "$2" != "$3" ]; then
        echo "FAIL: $1: expected '$2', got '$3'"
        failures=$((failures + 1))
    else
        echo "PASS: $1"
    fi
}

check "the installer's packages were found" "yes" "$(echo "$installer" | grep -qx mpv && echo yes || echo no)"
check "the image's packages were found" "yes" "$(echo "$image" | grep -qx mpv && echo yes || echo no)"
check "the installer's packages missing from the image" "" \
      "$(comm -23 <(echo "$installer" | grep -vxE 'qt6-wayland|network-manager|bluez|iw|rfkill') <(echo "$image") \
         | tr '\n' ' ' | sed 's/ $//')"
check "the image's packages the installer doesn't install" "" \
      "$(comm -13 <(echo "$installer") <(echo "$image") | tr '\n' ' ' | sed 's/ $//')"
for package in alsa-utils network-manager bluez iw rfkill; do
    check "the installer installs $package for a minimal Debian" "yes" \
          "$(echo "$installer" | grep -qx -- "$package" && echo yes || echo no)"
done
for package in mame mame-data retroarch mesa-vulkan-drivers; do
    check "the Arcade's part names $package" "yes" "$(echo "$arcade" | grep -qx -- "$package" && echo yes || echo no)"
done

[ "$failures" -eq 0 ] || { echo "$failures check(s) failed"; exit 1; }
echo "All checks passed"
