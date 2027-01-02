#!/usr/bin/env bash
# The installer's choice of the user OSD/OS runs as (scripts/install.sh, its
# "Choose install owner" block), run with the script's own shell options
# against a stand-in service file and image marker, its questions answered on
# standard input: no service yet (run as the user, or under sudo), one
# installed before (its user offered, and kept when it isn't installed again),
# and the OSD/OS image's own, which asks nothing. Then the helpers it writes
# around the service: the request sockets for the service user's group; a
# 240-MP install replaced, without the Pi switched off by its service's stop
# and with the console's login back; and the image's network settings, from the image's own files in the release's
# tarball.
#   installer_test.sh <scripts/install.sh>
set -u

INSTALL_SH="$1"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT

{
    echo 'set -euo pipefail'
    echo "SYSTEMD_SERVICE=\"$T/osdos.service\""
    awk '/^# ── Choose install owner/ { on = 1 }
         on                          { print }
         on && /^OWNER_USER=/        { exit }' "$INSTALL_SH" | sed "s#/etc/osdos/boot-units#$T/boot-units#g"
    echo 'echo "${AUTOSTART_REPLY}|${SERVICE_USER}|${OWNER_USER}|${IMAGE_SERVICE}"'
} > "$T/owner.sh"
grep -q "$T/boot-units" "$T/owner.sh" && grep -q '^OWNER_USER=' "$T/owner.sh" \
    || { echo "FAIL: the owner's block not found in $INSTALL_SH"; exit 1; }

failures=0
check() {  # what, expected, actual
    if [ "$2" != "$3" ]; then
        echo "FAIL: $1: expected '$2', got '$3'"
        failures=$((failures + 1))
    else
        echo "PASS: $1"
    fi
}

# The block with these answers, run by the user "me", or by "me" under sudo
# (root, SUDO_USER=me): its last line (answer|service user|owner|image), or
# how it exited.
choose() {  # answers, as printf's %b takes them
    local out
    out=$(printf '%b' "$1" | env -u SUDO_USER USER=me bash "$T/owner.sh" 2>&1) || { echo "exited $?"; return; }
    echo "${out##*$'\n'}"
}
choose_under_sudo() {  # answers
    local out
    out=$(printf '%b' "$1" | env USER=root SUDO_USER=me bash "$T/owner.sh" 2>&1) || { echo "exited $?"; return; }
    echo "${out##*$'\n'}"
}

check "no service yet, autostart declined: the files go to the user installing" "n||me|" "$(choose 'n\n')"
check "...under sudo, to the user who ran it, not root" "n||me|" "$(choose_under_sudo 'n\n')"
check "no service yet, autostart chosen: the user installing offered" "y|me|me|" "$(choose 'y\n\n')"
check "...under sudo, the user who ran it" "y|me|me|" "$(choose_under_sudo 'y\n\n')"
# Run as root itself: the first account made at install (UID 1000), else pi.
mkdir -p "$T/getent-bin"
as_root() {  # getent's line for UID 1000, answers
    printf '#!/bin/sh\n[ "$2" = 1000 ] && [ -n "%s" ] && echo "%s"\nexit 0\n' "$1" "$1" > "$T/getent-bin/getent"
    chmod +x "$T/getent-bin/getent"
    local out
    out=$(printf '%b' "$2" | env -u SUDO_USER USER=root PATH="$T/getent-bin:$PATH" bash "$T/owner.sh" 2>&1) \
        || { echo "exited $?"; return; }
    echo "${out##*$'\n'}"
}
check "...as root, the first account offered" "y|first|first|" "$(as_root 'first:x:1000:1000::/home/first:/bin/bash' 'y\n\n')"
check "...as root on a system with none, pi offered" "y|pi|pi|" "$(as_root '' 'y\n\n')"
check "no service yet, autostart chosen with a user" "y|kiosk|kiosk|" "$(choose 'y\nkiosk\n')"

printf '[Service]\nType=simple\nUser=arcade\n' > "$T/osdos.service"
check "a service installed before, chosen again: its user offered" "y|arcade|arcade|" "$(choose 'y\n\n')"
check "a service installed before, declined: its user kept" "n|arcade|arcade|" "$(choose 'n\n')"

touch "$T/boot-units"
check "the image's own service: nothing asked, its user kept" "y|arcade|arcade|1" "$(choose '')"
rm -f "$T/osdos.service"
check "the image's marker without its service: asked" "n||me|" "$(choose 'n\n')"

# The helpers around the service (its "Optional: systemd autostart" block
# past the service itself), with a stand-in sudo that runs nothing and says
# what it was asked: the five sockets the app asks root through made for the
# service's user's group, and restarted, since one already listening keeps
# the group it was made with (an install before, for another user) until it
# is restarted.
{
    echo 'set -euo pipefail'
    printf 'SERVICE_USER=%q AUTOSTART_REPLY=n IMAGE_SERVICE= APP_WAS_RUNNING=1\n' "$(id -un)"
    printf 'sudo() { echo "$*" >> %q; cat > /dev/null; }\n' "$T/sudo"
    awk '/^# ── Optional: systemd autostart/ { on = 1 }
         on && /^if \[ -n "\$\{SERVICE_USER\}" \]; then$/ { body = 1 }
         body                                             { print }
         body && /^fi$/                                   { exit }' "$INSTALL_SH"
} > "$T/helpers.sh"
grep -q 'osdos-system.socket' "$T/helpers.sh" \
    || { echo "FAIL: the service's helpers not found in $INSTALL_SH"; exit 1; }
: > "$T/sudo"
bash "$T/helpers.sh" < /dev/null > /dev/null 2>&1
sockets="osdos-display.socket osdos-wifi.socket osdos-name.socket osdos-system.socket osdos-game.socket"
check "the request sockets are made for the service user's group" "5" \
      "$(grep -c "^sed -i s/@OSDOS_GROUP@/$(id -gn)/ /etc/systemd/system/osdos-.*\.socket$" "$T/sudo")"
check "...and restarted after they are enabled, to take it" "enable $sockets|restart $sockets" \
      "$(grep -E "^systemctl (enable|restart) .*socket" "$T/sudo" | sed 's/^systemctl //' | paste -sd'|')"

# An install from 240-MP's days, replaced: what its service ran as it stopped,
# which switched the Pi off, gone before the service is stopped, and the login
# on the console, which it had masked, back; left to OSD/OS's own service
# where there is one. Without such an install, nothing touched.
{
    echo 'set -euo pipefail'
    printf 'SYSTEMD_SERVICE=%q\n' "$T/etc/systemd/system/osdos.service"
    printf 'sudo() { echo "$*" >> %q; }\n' "$T/sudo"
    awk '/^# LEGACY_BEGIN$/ { on = 1; next }
         /^# LEGACY_END$/   { exit }
         on                 { print }' "$INSTALL_SH" | sed "s# /\(etc\|usr\|opt\)/# $T/\1/#g"
} > "$T/legacy.sh"
grep -q 'disable --now 240mp.service' "$T/legacy.sh" \
    || { echo "FAIL: the 240-MP install's removal not found in $INSTALL_SH"; exit 1; }
replaced() {  # what sudo was asked, a line each, without the paths' $T
    : > "$T/sudo"
    bash "$T/legacy.sh" > /dev/null 2>&1 || echo failed
    sed "s#$T##g" "$T/sudo"
}
mkdir -p "$T/etc/systemd/system" "$T/usr/local/bin" "$T/opt"
check "no 240-MP install: nothing removed" "" "$(replaced)"
touch "$T/etc/systemd/system/240mp.service"
check "a 240-MP install: its stop helper first, then the service, and the console's login back" \
      "rm -f /usr/local/bin/240mp-stop
systemctl disable --now 240mp.service
rm -f /etc/systemd/system/240mp.service /etc/systemd/system/240mp-terminal.service
systemctl daemon-reload
systemctl unmask getty@tty1.service autovt@.service
rm -f /usr/local/bin/240mp /etc/udev/rules.d/99-240mp-tty.rules
rm -rf /opt/240mp" "$(replaced)"
touch "$T/etc/systemd/system/osdos.service"
check "...the console left to OSD/OS's service where there is one" 0 "$(replaced | grep -c unmask)"
rm -rf "$T/etc" "$T/usr" "$T/opt"

# The firewall's question: asked but on the image and where it is on already,
# yes unless said otherwise, with the ports the owner's own programs answer at
# found (what the firewall lets in, DHCP's client, this machine's own alone and
# a port a program asks from left out); no the answer offered to someone here
# over SSH from another network, and the answer of a script with nobody to ask.
{
    echo 'set -euo pipefail'
    printf 'ss() { cat %q; }\n' "$T/listening"
    printf 'systemctl() { [ -n "${FIREWALL_ON:-}" ]; }\n'
    printf 'ip() { case "$3" in 10.*) echo "$3 dev eth0 src 10.0.0.2" ;; *) echo "$3 via 10.0.0.1 dev eth0" ;; esac; }\n'
    awk '/^# FIREWALL_QUESTION_BEGIN$/ { on = 1; next }
         /^# FIREWALL_QUESTION_END$/   { exit }
         on                            { print }' "$INSTALL_SH"
    echo 'echo "${FIREWALL_REPLY}|$(paste -sd, <<< "${OWN_PORTS}")"'
} > "$T/firewall.sh"
grep -q 'Turn it on' "$T/firewall.sh" || { echo "FAIL: the firewall's question not found in $INSTALL_SH"; exit 1; }
cat > "$T/listening" << 'EOF'
udp UNCONN 0 0 0.0.0.0:5353 0.0.0.0:*
udp UNCONN 0 0 0.0.0.0:41234 0.0.0.0:*
udp UNCONN 0 0 192.168.1.20%wlan0:68 0.0.0.0:*
udp UNCONN 0 0 0.0.0.0:137 0.0.0.0:*
udp UNCONN 0 0 [fe80::1]%eth0:546 [::]:*
tcp LISTEN 0 128 0.0.0.0:22 0.0.0.0:*
tcp LISTEN 0 128 [::]:22 [::]:*
tcp LISTEN 0 50 0.0.0.0:445 0.0.0.0:*
tcp LISTEN 0 50 [::]:445 [::]:*
tcp LISTEN 0 50 *:139 *:*
tcp LISTEN 0 50 127.0.0.1:631 0.0.0.0:*
tcp LISTEN 0 50 [::1]:631 [::]:*
tcp LISTEN 0 50 127.0.0.53%lo:53 0.0.0.0:*
EOF
firewall_asked() {  # answers, then VAR=value ...
    local answers="$1"
    shift
    printf '%b' "$answers" | env -u SSH_CONNECTION IMAGE_SERVICE= "$@" bash "$T/firewall.sh" 2> /dev/null | tail -n 1
}
check "the firewall: yes unless said otherwise, the owner's own programs found" "y|tcp 139,tcp 445,udp 137" "$(firewall_asked '\n')"
check "...no" "n|tcp 139,tcp 445,udp 137" "$(firewall_asked 'n\n')"
check "...nobody to ask: no" "n|tcp 139,tcp 445,udp 137" "$(firewall_asked '')"
check "...over SSH from this network: yes" "y" "$(firewall_asked '\n' SSH_CONNECTION='10.0.0.9 5 10.0.0.2 22' | cut -d'|' -f1)"
check "...over SSH from another: no" "n" "$(firewall_asked '\n' SSH_CONNECTION='192.0.2.9 5 10.0.0.2 22' | cut -d'|' -f1)"
check "...on already, not asked" "n|" "$(firewall_asked 'y\n' FIREWALL_ON=1)"
check "...on the image, not asked" "n|" "$(firewall_asked 'y\n' IMAGE_SERVICE=1)"

# The image's network settings (its "network settings for games and streams"
# block): the image's own files taken from the release's tarball, a stand-in
# made of this repository's files as CMakeLists.txt installs them
# (./usr/local/share/osdos/system), never from the network, and put where the
# image has them, the marking's unit enabled and the firewall's installed, on
# or off as answered; and a tarball from a release
# before them leaves the system as it is.
IMAGE_FILES_DIR="$(cd "$(dirname "$INSTALL_SH")/../os/stage-osdos/02-system/files" && pwd)"
NETWORK_FILES="osdos-wifi-powersave.conf osdos-netplay-priority.nft osdos-netplay-priority.service osdos-firewall.nft osdos-firewall.service osdos-firewall-networks osdos-firewall-networks.service"
{
    echo 'set -euo pipefail'
    printf 'REPO=owner/repo VERSION=v9.9.9 TARBALL=OSD-OS-v9.9.9-linux-arm64.tar.gz TMP_DIR=%q\n' "$T/tmp"
    # In the folder of its own the script writes as root, as the download's is.
    printf 'sudo() { case "$1" in mkdir|tar|tee) "$@"; return ;; esac; echo "$*" >> %q; [[ ! "$2 ${3:-}" =~ ^(${REFUSED:-none})$ ]]; }\n' "$T/sudo"
    # Nothing is downloaded: a curl or a wget asked for is a failure.
    printf 'curl() { echo "curl $*" >> %q; return 22; }\n' "$T/sudo"
    printf 'wget() { echo "wget $*" >> %q; return 1; }\n' "$T/sudo"
    awk '/# NETWORK_FILES_BEGIN$/ { on = 1; next }
         /# NETWORK_FILES_END$/   { exit }
         on                       { print }' "$INSTALL_SH" | sed "s#/etc/osdos-firewall-networks#$T/firewall-networks#g"
} > "$T/network.sh"
grep -q 'osdos-netplay-priority.nft' "$T/network.sh" \
    || { echo "FAIL: the network settings' block not found in $INSTALL_SH"; exit 1; }
# A release's tarball, as os-image.yml makes it (tar -czf ... . in the
# install prefix's parent): the app and the image's files beside it.
tarball() {  # with the image's files or not (yes|no)
    rm -rf "$T/tmp" "$T/prefix"; mkdir -p "$T/tmp" "$T/prefix/usr/local/bin" "$T/prefix/usr/local/share/osdos"
    echo app > "$T/prefix/usr/local/bin/osdos"
    if [ "$1" = yes ]; then
        mkdir -p "$T/prefix/usr/local/share/osdos/system"
        for f in $NETWORK_FILES; do cp "$IMAGE_FILES_DIR/$f" "$T/prefix/usr/local/share/osdos/system/"; done
    fi
    (cd "$T/prefix" && tar -czf "$T/tmp/OSD-OS-v9.9.9-linux-arm64.tar.gz" .)
}
tarball yes
: > "$T/sudo"
export FIREWALL_REPLY=n OWN_PORTS=""
bash "$T/network.sh" > /dev/null 2>&1
for f in $NETWORK_FILES; do
    check "network: $f is the image's own, from the tarball" same \
          "$(cmp -s "$T/tmp/image-files/$f" "$IMAGE_FILES_DIR/$f" && echo same || echo different)"
done
check "network: only those files taken out of the tarball" "$(printf '%s\n' $NETWORK_FILES | sort)" \
      "$(ls "$T/tmp/image-files")"
check "network: put where the image has them, the unit enabled and started, nothing downloaded" \
      "install -D -m 644 $T/tmp/image-files/osdos-wifi-powersave.conf /etc/NetworkManager/conf.d/osdos-wifi-powersave.conf
apt-get install -y nftables
install -D -m 644 $T/tmp/image-files/osdos-netplay-priority.nft /usr/lib/osdos/netplay-priority.nft
install -m 644 $T/tmp/image-files/osdos-netplay-priority.service /etc/systemd/system/osdos-netplay-priority.service
systemctl daemon-reload
systemctl enable osdos-netplay-priority.service
systemctl restart osdos-netplay-priority.service
install -D -m 755 $T/tmp/image-files/osdos-firewall-networks /usr/lib/osdos/firewall-networks
install -D -m 644 $T/tmp/image-files/osdos-firewall.nft /usr/lib/osdos/firewall.nft
install -m 644 $T/tmp/image-files/osdos-firewall-networks.service /etc/systemd/system/osdos-firewall-networks.service
install -m 644 $T/tmp/image-files/osdos-firewall.service /etc/systemd/system/osdos-firewall.service
systemctl daemon-reload
systemctl try-reload-or-restart osdos-firewall.service
systemctl is-enabled --quiet osdos-firewall.service
systemctl start osdos-firewall-networks.service" "$(cat "$T/sudo")"
# The firewall installed and, one on already, as it was. (What tells it the
# network is started only where the firewall is on, as here.) One that is off is
# turned on only when its owner said so, the ports of the owner's own programs
# named first, each once; and not left on where its rules can't be loaded.
check "network: a firewall on already isn't turned on again" "" \
      "$(grep -e '^systemctl enable osdos-firewall' -e '^systemctl start osdos-firewall\.service' "$T/sudo")"
turned_on() { grep -E '^systemctl (enable|start|disable) osdos-firewall' "$T/sudo" | sed 's/^systemctl //; s/ osdos-firewall.service//' | paste -sd' '; }
printf 'home\ntcp 445\n' > "$T/firewall-networks"
: > "$T/sudo"
REFUSED="is-enabled .*" bash "$T/network.sh" > /dev/null 2>&1
check "network: the firewall left off where its owner said no" "|home,tcp 445" "$(turned_on)|$(paste -sd, "$T/firewall-networks")"
: > "$T/sudo"
REFUSED="is-enabled .*" FIREWALL_REPLY=y OWN_PORTS=$'tcp 139\ntcp 445' bash "$T/network.sh" > /dev/null 2>&1
check "network: ...turned on where yes, the owner's own programs' ports named" "enable start|home,tcp 445,tcp 139" \
      "$(turned_on)|$(paste -sd, "$T/firewall-networks")"
rm "$T/firewall-networks"
: > "$T/sudo"
REFUSED="is-enabled .*|start osdos-firewall.service" FIREWALL_REPLY=y bash "$T/network.sh" > /dev/null 2>&1
check "network: ...and off again where its rules can't be loaded" "enable start disable" "$(turned_on)"
check "network: ...no port named where there is none" no "$([ -e "$T/firewall-networks" ] && echo yes || echo no)"
check "network: the firewall's unit reads the rules where they are put" \
      "ExecStart=/usr/sbin/nft -f /usr/lib/osdos/firewall.nft" \
      "$(grep '^ExecStart=' "$IMAGE_FILES_DIR/osdos-firewall.service")"
# The unit reads the rules where they are put.
check "network: the unit reads the rules where they are put" \
      "ExecStart=/usr/sbin/nft -f /usr/lib/osdos/netplay-priority.nft" \
      "$(grep '^ExecStart=' "$IMAGE_FILES_DIR/osdos-netplay-priority.service")"
# The tarball has them where the block looks: CMakeLists.txt installs each
# into the data folder's system/, on Linux.
CMAKELISTS="$(dirname "$INSTALL_SH")/../CMakeLists.txt"
for f in $NETWORK_FILES; do
    check "network: CMakeLists.txt puts $f in the tarball" 1 \
          "$(grep -c "\"\${CMAKE_SOURCE_DIR}/os/stage-osdos/02-system/files/$f\"" "$CMAKELISTS")"
done
check "network: ...into share/osdos/system" 1 \
      "$(grep -c 'DESTINATION "${OSDOS_INSTALL_DATADIR}/system"' "$CMAKELISTS")"
# A release from before them: its tarball has none, nothing changes, it is
# said, and the install goes on.
tarball no
: > "$T/sudo"
out=$(bash "$T/network.sh" 2>&1) || out="exited $?"
check "network: an older release's tarball: nothing changed" "" "$(cat "$T/sudo")"
check "network: ...and said, the install going on" 3 "$(grep -c '^Warning: ' <<< "$out")"

# The display presets of this release a card doesn't have yet (its "display
# presets" block): added to a card with Display Output's, those it has and
# the output in force left as they are, the JAMMA board's only where its are;
# a card without them gets none.
PRESETS_DIR="$(cd "$IMAGE_FILES_DIR/../../03-boot/files" && pwd)"
mkdir -p "$T/tmp/image-files" "$T/osdos-lib"
cp "$PRESETS_DIR"/osdos-display-*.txt "$PRESETS_DIR/display-presets.json" "$T/tmp/image-files/"
{
    echo 'set -euo pipefail'
    printf 'NETWORK_DIR=%q\n' "$T/tmp/image-files"
    echo 'sudo() { "$@"; }'
    sed -n '/^network_file() {/,/^}/p' "$INSTALL_SH"
    awk '/# DISPLAY_FILES_BEGIN$/ { on = 1; next }
         /# DISPLAY_FILES_END$/   { exit }
         on                       { print }' "$INSTALL_SH" \
        | sed "s|^BOOT_DIR=.*|BOOT_DIR=$T/bootfs|; s|/usr/lib/osdos/|$T/osdos-lib/|g"
} > "$T/presets.sh"
grep -q 'osdos-display-hdmi.txt' "$T/presets.sh" \
    || { echo "FAIL: the display presets' block not found in $INSTALL_SH"; exit 1; }
card() {  # a card with these presets, on the first
    rm -rf "$T/bootfs"; mkdir -p "$T/bootfs"
    local id
    for id in "$@"; do echo "an older $id" > "$T/bootfs/osdos-display-$id.txt"; done
    [ $# -eq 0 ] || cp "$T/bootfs/osdos-display-$1.txt" "$T/bootfs/osdos-display.txt"
}
card hdmi crt-ntsc jamma-240p
echo old > "$T/osdos-lib/display-presets.json"
out=$(bash "$T/presets.sh" 2>&1) || out="exited $?"
check "presets: every one of this release is on the card" \
      "$(cd "$PRESETS_DIR" && ls osdos-display-*.txt)" "$(cd "$T/bootfs" && ls osdos-display-*.txt)"
check "presets: ...the new ones as they are" same \
      "$(cmp -s "$T/bootfs/osdos-display-hdmi-1024x768.txt" "$PRESETS_DIR/osdos-display-hdmi-1024x768.txt" && echo same)"
check "presets: ...those it had, and the output in force, left alone" "an older hdmi|an older crt-ntsc|an older hdmi" \
      "$(cat "$T/bootfs/osdos-display-hdmi.txt" "$T/bootfs/osdos-display-crt-ntsc.txt" "$T/bootfs/osdos-display.txt" | paste -sd'|')"
check "presets: ...their list with them" same \
      "$(cmp -s "$T/osdos-lib/display-presets.json" "$PRESETS_DIR/display-presets.json" && echo same)"
check "presets: ...and said" 1 "$(grep -c 'new display outputs added' <<< "$out")"
out=$(bash "$T/presets.sh" 2>&1) || out="exited $?"
check "presets: run again, nothing to add or say" "" "$out"
rm "$T/osdos-lib/display-presets.json"
card hdmi
bash "$T/presets.sh" > /dev/null 2>&1
check "presets: the JAMMA board's not where it has none" "" "$(find "$T/bootfs" -name '*jamma*')"
check "presets: ...the others added" yes "$([ -f "$T/bootfs/osdos-display-scart-rgb-240p-320.txt" ] && echo yes)"
check "presets: no list where the image's helper isn't" no "$([ -e "$T/osdos-lib/display-presets.json" ] && echo yes || echo no)"
card
out=$(bash "$T/presets.sh" 2>&1) || out="exited $?"
check "presets: a card without Display Output's gets none" "" "$out$(ls "$T/bootfs")"
check "presets: CMakeLists.txt puts them in the tarball, with their list" 2 \
      "$(grep -c '/os/stage-osdos/03-boot/files/\(osdos-display-\*\.txt\|display-presets\.json\)"' "$CMAKELISTS")"

# The tarball for the machine's arch (its "Verify architecture" and "Verify
# release" blocks), with a stand-in uname, dpkg and os-release: arm64's on a
# Pi or an arm64 PC, x86_64's on a PC, none on another arch, on a 32-bit
# userland under a 64-bit kernel, or on a release before trixie.
awk '/^# ── Verify architecture/ { on = 1 }
     /^# ── Resolve version/     { exit }
     on                          { print }' "$INSTALL_SH" \
    | sed "s#/etc/os-release#$T/os-release#g" > "$T/arch.sh"
grep -q 'ARCH=x86_64' "$T/arch.sh" || { echo "FAIL: the architecture's block not found in $INSTALL_SH"; exit 1; }
grep -q "$T/os-release" "$T/arch.sh" || { echo "FAIL: the release's block not found in $INSTALL_SH"; exit 1; }
mkdir -p "$T/uname-bin"
# arch_of <uname -m> [dpkg's arch] [codename]
arch_of() {
    local deb="${2:-}" codename="${3:-trixie}"
    if [ -z "$deb" ]; then
        case "$1" in aarch64) deb=arm64 ;; x86_64) deb=amd64 ;; *) deb=armhf ;; esac
    fi
    printf '#!/bin/sh\necho %s\n' "$1" > "$T/uname-bin/uname"
    printf '#!/bin/sh\necho %s\n' "$deb" > "$T/uname-bin/dpkg"
    chmod +x "$T/uname-bin/uname" "$T/uname-bin/dpkg"
    printf 'ID=debian\nVERSION_CODENAME=%s\n' "$codename" > "$T/os-release"
    PATH="$T/uname-bin:$PATH" bash -c 'set -euo pipefail; . "$1"; echo "$ARCH"' _ "$T/arch.sh" 2> /dev/null || echo refused
}
check "arm64's tarball on aarch64" "arm64" "$(arch_of aarch64)"
check "x86_64's tarball on x86_64" "x86_64" "$(arch_of x86_64)"
check "none on another arch" "refused" "$(arch_of armv7l | tail -n1)"
check "none on a 32-bit userland under a 64-bit kernel" "refused" "$(arch_of aarch64 armhf | tail -n1)"
check "none on an i386 userland under x86_64" "refused" "$(arch_of x86_64 i386 | tail -n1)"
check "none on Bookworm" "refused" "$(arch_of aarch64 arm64 bookworm | tail -n1)"
check "none on Bullseye" "refused" "$(arch_of x86_64 amd64 bullseye | tail -n1)"
check "a newer release goes on" "arm64" "$(arch_of aarch64 arm64 forky | tail -n1)"
check "...with a warning" 1 "$(PATH="$T/uname-bin:$PATH" bash -c 'set -euo pipefail; . "$1"' _ "$T/arch.sh" 2>&1 > /dev/null | grep -c '^Warning: ')"

# The latest release, its tag and its tarball's digest and size read from GitHub's API,
# and from the website's copy of the record when that refuses (its hourly
# limit); a release named is the API's alone.
{
    echo 'REPO=mehmetraif/OSD-OS ARCH=arm64'
    awk '/^# ── Resolve version/              { on = 1 }
         /^# ── Install runtime dependencies/ { exit }
         on' "$INSTALL_SH"
    echo 'echo "$VERSION|$DIGEST|$TARBALL_MB|$DOWNLOAD_URL"'
} > "$T/release.sh"
mkdir -p "$T/curl-bin"
cat > "$T/curl-bin/curl" << 'EOF'
#!/bin/sh
for url; do :; done
echo "$url" >> "$ASKED"
case " $ANSWERS " in
    *" $url "*) echo '{"tag_name": "v1.2.3", "assets": [{"name": "install.sh", "digest": "sha256:no"}, {"name": "OSD-OS-v1.2.3-linux-arm64.tar.gz", "size": 81943475, "digest": "'"$DIGEST_SAID"'"}]}' ;;
    *) exit 22 ;;
esac
EOF
chmod +x "$T/curl-bin/curl"
release_of() {  # the addresses that answer, the installer's arguments
    local answers="$1" out
    shift
    : > "$T/asked"
    out=$(ANSWERS="$answers" DIGEST_SAID="${DIGEST_SAID-$SHA}" ASKED="$T/asked" PATH="$T/curl-bin:$PATH" \
          bash -c 'set -euo pipefail; script="$1"; shift; . "$script"' _ "$T/release.sh" "$@" 2> /dev/null) || { echo refused; return; }
    echo "${out##*$'\n'}"
}
API=https://api.github.com/repos/mehmetraif/OSD-OS/releases
COPY=https://osdos.tv/release.json
SHA="sha256:$(printf 'release' | sha256sum | cut -d' ' -f1)"
FOUND="v1.2.3|$SHA|82|https://github.com/mehmetraif/OSD-OS/releases/download/v1.2.3/OSD-OS-v1.2.3-linux-arm64.tar.gz"
check "the latest release, from GitHub's API" "$FOUND" "$(release_of "$API/latest $COPY")"
check "...which alone is asked" "$API/latest" "$(paste -sd' ' "$T/asked")"
check "the website's record when the API refuses" "$FOUND" "$(release_of "$COPY")"
check "...after the API" "$API/latest $COPY" "$(paste -sd' ' "$T/asked")"
check "neither answering ends it" refused "$(release_of "")"
check "a release named, from the API" "$FOUND" "$(release_of "$API/tags/v1.2.3" v1.2.3)"
check "...never the latest in its place" refused "$(release_of "$COPY" v1.2.3)"
check "...the website not asked" "$API/tags/v1.2.3" "$(paste -sd' ' "$T/asked")"
for said in "" sha256: sha256:abc "sha1:${SHA#sha256:}" "${SHA} "; do
    check "a tarball without its SHA-256 (\"$said\") ends it" refused "$(DIGEST_SAID="$said" release_of "$API/latest")"
done

# The tarball's download (its "Download tarball" block), with stand-ins for df
# (the MB free on each disk), stat (which of them is in memory) and curl (which
# breaks off as often as it is told): the room asked for before anything
# downloads, a disk taken rather than memory where it has room, and a download
# cut short gone on with. The test's own folder stands for /var/tmp.
{
    echo 'set -euo pipefail'
    echo 'sleep() { :; }'
    # Root's work is the test's own user's here, each command of it noted.
    echo 'sudo() { echo "$*" >> "$T/sudo"; "$@"; }'
    awk '/^(fetch|as_owner)\(\) \{/ { on = 1 } on { print } on && /^}/ { on = 0 }' "$INSTALL_SH"
    awk '/^# ── Download tarball/        { on = 1; next }
         /^# ── Put the release in place/ { exit }
         on' "$INSTALL_SH" | sed "s#/var/tmp#$T/disk#g"
    echo 'cp "$TMP_DIR/$TARBALL" "$INSTALL_DIR.got"; echo "$TMP_DIR"'
} > "$T/download.sh"
grep -q '^fetch() {' "$T/download.sh" && grep -q 'sha256sum -c' "$T/download.sh" \
    || { echo "FAIL: the download's block not found in $INSTALL_SH"; exit 1; }
mkdir -p "$T/download-bin" "$T/ram" "$T/disk" "$T/opt"
printf 'a release, some of it here and the rest after' > "$T/release.tar.gz"
cat > "$T/download-bin/df" << 'EOF'
#!/bin/sh
# df -Pk <folder>
case "$2" in
    "$T"/ram*) free=$RAM_MB mount=/tmp ;;
    "$T"/disk*) free=$DISK_MB mount=/ ;;
    *) free=$OPT_MB mount=${OPT_ON:-/} ;;
esac
[ "$free" = - ] && exit 1
echo "Filesystem 1024-blocks Used Available Capacity Mounted on"
echo "/dev/x 99999999 1 $((free * 1000000 / 1024 + 1)) 1% $mount"
EOF
cat > "$T/download-bin/stat" << 'EOF'
#!/bin/sh
# The file system a folder is on; whose it is ($OWNER_UID, root's unless
# said); and a file's size, as it is.
case "$1 $2" in
    "-f -c") case "$4" in "$T"/ram*) echo tmpfs ;; *) echo ext2/ext3 ;; esac ;;
    "-c %u") echo "${OWNER_UID:-0}" ;;
    *) [ -e "$3" ] && wc -c < "$3" ;;
esac
EOF
cat > "$T/download-bin/curl" << 'EOF'
#!/bin/sh
# The release from where -C says, on standard output.
echo "$*" >> "$ASKED"
while [ $# -gt 1 ]; do
    [ "$1" = -C ] && here="$2"
    shift
done
cuts=$(cat "$T/cuts")
if [ "$cuts" = refused ] && [ "$here" -gt 0 ]; then
    echo 0 > "$T/cuts"
    exit 33
fi
if [ "$cuts" != 0 ]; then
    [ "$cuts" = refused ] || echo $((cuts - 1)) > "$T/cuts"
    tail -c +$((here + 1)) "$T/release.tar.gz" | head -c 9
    exit 28
fi
tail -c +$((here + 1)) "$T/release.tar.gz"
EOF
chmod +x "$T/download-bin/df" "$T/download-bin/stat" "$T/download-bin/curl"
# download_with <times cut short> [VAR=value ...]: where it went, or why not.
download_with() {
    echo "$1" > "$T/cuts"
    shift
    : > "$T/asked"
    : > "$T/sudo"
    rm -f "$T/opt/osdos.got"
    env T="$T" ASKED="$T/asked" TMPDIR="$T/ram" RAM_MB=900 DISK_MB=5000 OPT_MB=5000 \
        PATH="$T/download-bin:$PATH" INSTALL_DIR="$T/opt/osdos" TARBALL=release.tar.gz TARBALL_MB=82 \
        DOWNLOAD_URL=https://example.invalid/release.tar.gz \
        DIGEST="sha256:$(sha256sum "$T/release.tar.gz" | cut -d' ' -f1)" "$@" \
        bash "$T/download.sh" 2>&1 | tail -n1 | sed "s#$T##g; s#/tmp\.[A-Za-z0-9]*\$##"
}
got() { if cmp -s "$T/release.tar.gz" "$T/opt/osdos.got"; then echo whole; else echo not; fi; }
check "the tarball goes to a disk, not to memory" "/disk" "$(download_with 0)"
check "...whole" whole "$(got)"
# What root installs is read from that folder later: root's, which the user
# installing, who may be the one the app runs as, can't write.
check "...into a folder made, written and removed by root" "mktemp -d -p|tee -a|rm -rf" \
      "$(grep -v '^chmod ' "$T/sudo" | sed "s# $T/.*##" | paste -sd'|')"
check "...curl itself not run as root" "" "$(grep curl "$T/sudo")"
check "...never in a temporary folder of the user's own" "/tmp" "$(download_with 0 OWNER_UID=1000)"
check "...into memory where only that has room" "/ram" "$(download_with 0 DISK_MB=50)"
check "...and to the disk where df can't say" "/disk" "$(download_with 0 DISK_MB=- OPT_MB=- RAM_MB=-)"
check "with room in neither, it says so" \
      "Error: there isn't enough room to download OSD/OS: it needs 82 MB free in /tmp or /disk. Make room, then run this again." \
      "$(download_with 0 DISK_MB=81 RAM_MB=81)"
check "...having downloaded nothing" "" "$(cat "$T/asked")"
check "the room for the release beside its tarball" \
      "Error: there isn't enough room for OSD/OS: /opt/osdos needs 410 MB free, and 409 MB are. Make room, then run this again." \
      "$(download_with 0 OPT_MB=409)"
check "...having downloaded nothing" "" "$(cat "$T/asked")"
check "...enough" "/disk" "$(download_with 0 OPT_MB=410)"
check "...and with the tarball on another disk" "/disk" "$(download_with 0 OPT_MB=328 OPT_ON=/opt)"
check "a download cut short three times goes on" "/disk" "$(download_with 3)"
check "...whole" whole "$(got)"
check "...asked four times, each giving up on a line that stalls" 4 \
      "$(grep -c -- '--connect-timeout 30 --speed-limit 1000 --speed-time 60 -C [0-9]* https' "$T/asked")"
check "...each from where the one before was" "0|9|18|27" "$(sed 's/.* -C \([0-9]*\) .*/\1/' "$T/asked" | paste -sd'|')"
check "one from a server that can't go on starts again" "/disk" "$(download_with refused)"
check "...whole" whole "$(got)"
check "one that never ends is said" \
      "Error: release.tar.gz couldn't be downloaded; nothing was installed. Check the network, then run this again." \
      "$(download_with 9)"
check "one that isn't the release is not installed" \
      "Error: release.tar.gz doesn't match the SHA-256 GitHub keeps for it; nothing was installed." \
      "$(download_with 0 DIGEST=sha256:0000000000000000000000000000000000000000000000000000000000000000)"

if [ "$failures" -gt 0 ]; then
    echo "$failures check(s) failed"
    exit 1
fi
