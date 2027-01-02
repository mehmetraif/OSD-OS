#!/bin/bash -e

# The app's service, its exit-to-terminal shell, its stop helper, Display
# Output's next-start socket, Settings → Network → Wi-Fi's country socket, System
# Information's device name socket, Settings → System's time zone and keyboard
# socket and the polkit rule that lets the app's
# user use NetworkManager (all but the service taken from scripts/install.sh
# by os/build.sh), the network's settings for games and streams, the filter
# that lets only the home network connect, osdos.local by IPv4, OSD/OS
# Setup's file applied at start, and the boot order:
# the units below hold back until the app is on screen, then start one after
# another.

ETC="${ROOTFS_DIR}/etc"
LIB="${ROOTFS_DIR}/usr/lib/osdos"

install -m 644 files/osdos.service "${ETC}/systemd/system/osdos.service"
# Debian's Qt QML modules are in the machine's own folder: aarch64-linux-gnu
# on a Pi, x86_64-linux-gnu on a PC. Asked of the image, whatever the host.
MACHINE=$(on_chroot <<< 'uname -m')
sed -i -e "s/@FIRST_USER_NAME@/${FIRST_USER_NAME}/" -e "s/@MACHINE@/${MACHINE}/" \
	"${ETC}/systemd/system/osdos.service"
install -m 644 files/osdos-terminal.service "${ETC}/systemd/system/"
install -m 644 files/osdos-cloud-init-once.service "${ETC}/systemd/system/"
install -m 755 files/osdos-stop "${ROOTFS_DIR}/usr/local/bin/osdos-stop"
for socket in files/osdos-*.socket; do
	unit=$(basename "${socket}" .socket)
	install -m 644 "${socket}" "files/${unit}@.service" "${ETC}/systemd/system/"
	sed -i "s/@OSDOS_GROUP@/${FIRST_USER_NAME}/" "${ETC}/systemd/system/${unit}.socket"
done
install -D -m 644 files/50-osdos-networkmanager.rules "${ETC}/polkit-1/rules.d/50-osdos-networkmanager.rules"
sed -i "s/@OSDOS_USER@/${FIRST_USER_NAME}/" "${ETC}/polkit-1/rules.d/50-osdos-networkmanager.rules"
# Wi-Fi without power saving: the Pi's Wi-Fi sleeps between packets unless
# told not to, and the lag of waking it is a stutter in a LAN game and a
# buffer run dry in a stream. A box on the mains has nothing to save.
install -D -m 644 files/osdos-wifi-powersave.conf "${ETC}/NetworkManager/conf.d/osdos-wifi-powersave.conf"
install -m 644 files/99-osdos-tty.rules "${ETC}/udev/rules.d/"
install -D -m 644 files/osdos-logind.conf "${ETC}/systemd/logind.conf.d/osdos.conf"
install -d "${LIB}"
install -m 755 files/wait-for-app files/wait-for-display "${LIB}/"
# A network game's packets ahead of the rest on Wi-Fi: marked CS4, which
# Wi-Fi sends from its video queue (the file says why; nftables reads it).
install -m 644 files/osdos-netplay-priority.nft "${LIB}/netplay-priority.nft"
install -m 644 files/osdos-netplay-priority.service "${ETC}/systemd/system/"
# Only the network it is connected to may connect to it (firewall-networks
# tells the rules which): what comes in from any other address is dropped, on
# IPv4 and IPv6, from before the network comes up (the file says what is let in
# and why; Settings → System → Firewall turns it off and on).
install -m 644 files/osdos-firewall.nft "${LIB}/firewall.nft"
install -m 755 files/osdos-firewall-networks "${LIB}/firewall-networks"
install -m 644 files/osdos-firewall.service files/osdos-firewall-networks.service "${ETC}/systemd/system/"
# Security updates for the image's packages, put in while the device is idle
# (the file says which, and what is left for the next image;
# 01-run-chroot.sh writes where from).
install -m 755 files/security-updates "${LIB}/security-updates"
install -m 644 files/osdos-security-updates.service files/osdos-security-updates.timer "${ETC}/systemd/system/"
sed -i "s/@FIRST_USER_NAME@/${FIRST_USER_NAME}/g" "${ETC}/systemd/system/osdos-security-updates.service"
# osdos.local by IPv4 alone: avahi neither publishes the Pi's IPv6 addresses
# nor answers over IPv6, so that the name never leads a computer to the global
# IPv6 address, which the filter above refuses. And without wide-area DNS-SD
# (service discovery asked of unicast DNS servers), which nothing here uses
# and which has open flaws in avahi 0.8. Raspberry Pi OS's own file, three of
# its lines changed; a build whose file lacks any of them stops here.
AVAHI="${ETC}/avahi/avahi-daemon.conf"
sed -i -E -e 's/^#?[[:space:]]*use-ipv6=.*/use-ipv6=no/' \
	-e 's/^#?[[:space:]]*publish-aaaa-on-ipv4=.*/publish-aaaa-on-ipv4=no/' \
	-e 's/^#?[[:space:]]*enable-wide-area=.*/enable-wide-area=no/' "${AVAHI}"
if ! grep -qx 'use-ipv6=no' "${AVAHI}" || ! grep -qx 'publish-aaaa-on-ipv4=no' "${AVAHI}"; then
	echo "${AVAHI}: use-ipv6 or publish-aaaa-on-ipv4 not found: osdos.local would lead to IPv6" >&2
	exit 1
fi
if ! grep -qx 'enable-wide-area=no' "${AVAHI}"; then
	echo "${AVAHI}: enable-wide-area not found: wide-area DNS-SD would stay on" >&2
	exit 1
fi
# With a cable and Wi-Fi both up, each interface answers only for its own
# address, so that a game meant for the cable never comes over Wi-Fi
# (osdos-arp.conf says why).
install -D -m 644 files/osdos-arp.conf "${ETC}/sysctl.d/90-osdos-arp.conf"
# The app can't trace the shell its user logs in to (the file says why).
install -D -m 644 files/osdos-ptrace.conf "${ETC}/sysctl.d/90-osdos-ptrace.conf"

# OSD/OS Setup: the settings made on its page, from osdos-setup.json on the
# boot partition, applied once as the card starts: OSD/OS's own before the
# app (osdos-setup-app.service), the rest once it is on screen
# (osdos-setup.service, SETTINGS on the boot screen below).
install -m 755 files/osdos-setup "${ROOTFS_DIR}/usr/local/sbin/osdos-setup"
for unit in osdos-setup-app.service osdos-setup.service; do
	install -m 644 "files/${unit}" "${ETC}/systemd/system/"
	sed -i "s/@FIRST_USER_NAME@/${FIRST_USER_NAME}/" "${ETC}/systemd/system/${unit}"
done

# sshd's rules for when SSH is on (files/osdos-sshd.conf says why), after
# OSD/OS Setup's drop-in and cloud-init's, which win over it. No password logs
# in unless a card or Raspberry Pi Imager says so; or unless the image is
# built for it, with SSH on, a password of its own (FIRST_USER_PASS) and
# PUBKEY_ONLY_SSH not 1, which would otherwise leave such an image without a
# way in.
password_authentication=no
if [ "${ENABLE_SSH:-0}" = "1" ] && [ "${OSDOS_LOCK_FIRST_USER:-0}" != "1" ] && [ "${PUBKEY_ONLY_SSH:-0}" != "1" ]; then
	password_authentication=yes
fi
install -D -m 644 files/osdos-sshd.conf "${ETC}/ssh/sshd_config.d/90-osdos.conf"
sed -i "s/@PASSWORD_AUTHENTICATION@/${password_authentication}/" "${ETC}/ssh/sshd_config.d/90-osdos.conf"

# A Raspberry Pi to JAMMA board's controls (osdos-jamma, in the app's folder):
# its service, which does nothing without the JAMMA display preset, the kernel
# modules it reads and plays through, and /dev/uinput for the input group, as
# it doesn't run as root.
install -m 644 files/osdos-jamma.service "${ETC}/systemd/system/"
install -D -m 644 files/osdos-jamma-modules.conf "${ETC}/modules-load.d/osdos-jamma.conf"
install -m 644 files/99-osdos-uinput.rules "${ETC}/udev/rules.d/"

# unit|LABEL, in start order. The boot screen lists them in this order too;
# one marked |optional only once it starts: OSD/OS Setup's, which runs only
# when the card has a file of it.
UNITS=(
	"osdos-setup.service|SETTINGS|optional"
	"NetworkManager.service|WI-FI"
	"bluetooth.service|BLUETOOTH"
	"avahi-daemon.service|LOCAL NETWORK"
)
if [ "${ENABLE_SSH}" = "1" ]; then
	UNITS+=("ssh.service|SSH")
fi

install -d "${ETC}/osdos"
{
	echo "# Services OSD/OS's boot screen follows, as unit|LABEL, in start order;"
	echo "# unit|LABEL|optional for one it lists only once it starts. All but the"
	echo "# last hold back until the app is on screen (see their osdos-defer.conf"
	echo "# drop-ins); the last is the network-online check."
	printf '%s\n' "${UNITS[@]}"
	echo "NetworkManager-wait-online.service|ONLINE"
} > "${ETC}/osdos/boot-units"

PREVIOUS=""
for entry in "${UNITS[@]}"; do
	unit="${entry%%|*}"
	install -d "${ETC}/systemd/system/${unit}.d"
	{
		echo "# OSD/OS image: start once the app is on screen, after the service before it."
		if [ -n "${PREVIOUS}" ]; then
			echo "[Unit]"
			echo "After=${PREVIOUS}"
			echo
		fi
		echo "[Service]"
		echo "ExecStartPre=+-/usr/lib/osdos/wait-for-app"
	} > "${ETC}/systemd/system/${unit}.d/osdos-defer.conf"
	PREVIOUS="${unit}"
done

# The connection check gives up after 20 s instead of a minute: with no network
# configured it would otherwise hold the boot screen (and network-online.target)
# that long.
install -d "${ETC}/systemd/system/NetworkManager-wait-online.service.d"
cat > "${ETC}/systemd/system/NetworkManager-wait-online.service.d/osdos.conf" << 'EOF'
# OSD/OS image: don't hold the boot for a minute when there is no network.
[Service]
Environment=NM_ONLINE_TIMEOUT=20
EOF

# Swap in memory only: rpi-swap (pi-gen's stage2) makes compressed swap in
# RAM, zram, and by default a swap file on the card beside it that idle pages
# are written back to on a timer: writes to the card at random times, which
# the image keeps away elsewhere (the timers 01-run-chroot.sh disables). zram
# alone needs no file, and rpi-swap deletes one left there (swap.conf(5)).
# The PC image has no rpi-swap: systemd's zram generator does it there
# (os/pc).
if [ "${OSDOS_TARGET:-pi}" = "pi" ]; then
	install -d "${ETC}/rpi/swap.conf.d"
	cat > "${ETC}/rpi/swap.conf.d/osdos.conf" << 'EOF'
# OSD/OS image: swap in compressed RAM only, never on the card (swap.conf(5)).
[Main]
Mechanism=zram
EOF
fi

# Bluetooth is switched on and off in Settings → Network → Bluetooth, through BlueZ, and
# rfkill has no business keeping it off. Raspberry Pi OS starts every radio
# blocked (raspberrypi-sys-mods sets rfkill.default_state=0, so Wi-Fi stays off
# until its country is set), then unblocks Bluetooth only on the adapters
# pi-gen lists by device path (stage2/02-net-tweaks). The Pi 4 this was found
# on wasn't one of them: its adapter stayed blocked, and BlueZ couldn't turn
# it on ("Failed to set mode: Failed (0x03)"). Unblock it as bluetoothd
# starts; systemd-rfkill then keeps it so from one boot to the next.
install -d "${ETC}/systemd/system/bluetooth.service.d"
cat > "${ETC}/systemd/system/bluetooth.service.d/osdos-unblock.conf" << 'EOF'
# OSD/OS image: Bluetooth is switched in the app, through BlueZ; rfkill never blocks it.
[Service]
ExecStartPre=+-/usr/sbin/rfkill unblock bluetooth
EOF

# Built without a password (os/build.sh), the first user can't log in, and Exit
# to Terminal would end at a login nobody can pass: it logs that user in by
# itself instead. Whoever is at the keyboard could take the card out anyway.
if [ "${OSDOS_LOCK_FIRST_USER:-0}" = "1" ]; then
	install -d "${ETC}/systemd/system/osdos-terminal.service.d"
	cat > "${ETC}/systemd/system/osdos-terminal.service.d/osdos-autologin.conf" << EOF
# An OSD/OS image built without a password: the terminal logs ${FIRST_USER_NAME} in by itself.
[Service]
ExecStart=
ExecStart=-/sbin/agetty --autologin ${FIRST_USER_NAME} --noclear tty1 linux
EOF
fi
