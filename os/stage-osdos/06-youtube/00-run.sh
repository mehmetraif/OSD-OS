#!/bin/bash -e

# YouTube: yt-dlp, which the module searches YouTube with and mpv finds a
# video's streams with, and Deno, the JavaScript runtime yt-dlp needs to answer
# YouTube's challenges (https://github.com/yt-dlp/yt-dlp/wiki/EJS); without one
# a video plays in few formats or none. os/build.sh skips this sub-stage with
# OSDOS_YOUTUBE=0.

# yt-dlp from its nightly builds, the channel its README recommends for regular
# use: the monthly stable release is often already broken by a change on
# YouTube's side. Not pinned, since a pinned one would soon stop working; it
# updates itself (osdos-yt-dlp-update.timer), so it goes where the app looks
# first (src/util/YtDlpLocator.h), the data directory of the user the app runs
# as, where that user can replace it.
YTDLP_URL=https://github.com/yt-dlp/yt-dlp-nightly-builds/releases/latest/download
# Deno, pinned like pi-gen: bump deliberately, with files/deno-LICENSE.md from
# the same tag and both builds' SHA-256: the Pi's (aarch64) and the PC's
# (x86_64), picked by the image's own machine.
DENO_VERSION=v2.9.9
DENO_MACHINE=$(on_chroot <<< 'uname -m')
case "${DENO_MACHINE}" in
	aarch64) DENO_SHA256=038787cef2029b4c8260abfea17bbfd7b7af2d62e023d4d629d0006848c36df1 ;;
	x86_64) DENO_SHA256=96d071a7efe3104f3aab665ea4cfd7be8268a9b0e1ecdb4648b0108da91dd909 ;;
	*) echo "No Deno pinned for ${DENO_MACHINE}" >&2; exit 1 ;;
esac

DOWNLOADS=$(mktemp -d)
trap 'rm -rf "${DOWNLOADS}"' EXIT

# A download tried again on any failure, a connection reset among them (curl's
# --retry alone tries again after a timeout or a 5xx), and named when it fails
# for good.
fetch() {
	curl -fsSL --retry 5 --retry-all-errors --retry-delay 3 -o "$1" "$2" \
		|| { echo "Could not download $2" >&2; exit 1; }
}

fetch "${DOWNLOADS}/yt-dlp" "${YTDLP_URL}/yt-dlp"
fetch "${DOWNLOADS}/SHA2-256SUMS" "${YTDLP_URL}/SHA2-256SUMS"
fetch "${DOWNLOADS}/SHA2-256SUMS.sig" "${YTDLP_URL}/SHA2-256SUMS.sig"
# Signed with yt-dlp's own key (files/osdos-yt-dlp.asc, its repository's
# public.key: AC0C BBE6 848D 6A87 3464 AF4E 57CF 6593 3B5A 7581), as each update
# on the device must be (yt-dlp-compile): checked by the image's sqv, which its
# apt has for its own downloads. In /usr/local/src for the reason Deno is, below.
install -D -m 644 files/osdos-yt-dlp.asc "${ROOTFS_DIR}/usr/lib/osdos/yt-dlp.asc"
SIGNED=/usr/local/src/osdos-yt-dlp
rm -rf "${ROOTFS_DIR}${SIGNED}"
install -D -m 644 -t "${ROOTFS_DIR}${SIGNED}" "${DOWNLOADS}/SHA2-256SUMS" "${DOWNLOADS}/SHA2-256SUMS.sig"
on_chroot << CHROOT || { rm -rf "${ROOTFS_DIR}${SIGNED}"; echo "yt-dlp isn't signed with its key" >&2; exit 1; }
sqv --keyring /usr/lib/osdos/yt-dlp.asc "${SIGNED}/SHA2-256SUMS.sig" "${SIGNED}/SHA2-256SUMS"
CHROOT
rm -rf "${ROOTFS_DIR}${SIGNED}"
( cd "${DOWNLOADS}" && grep ' yt-dlp$' SHA2-256SUMS | sha256sum -c - )

fetch "${DOWNLOADS}/deno.zip" \
	"https://github.com/denoland/deno/releases/download/${DENO_VERSION}/deno-${DENO_MACHINE}-unknown-linux-gnu.zip"
echo "${DENO_SHA256}  ${DOWNLOADS}/deno.zip" | sha256sum -c -
# Unpacked by the image's own unzip (00-packages-nr), as pi-gen's build host
# has no zip reader: its depends and Dockerfile list zip, not unzip or bsdtar.
# In /usr/local/src, which the chroot sees as the image has it: pi-gen's
# on_chroot mounts a tmpfs over /tmp, and mkosi's (the PC image's) over
# /var/tmp too.
UNPACK=/usr/local/src/osdos-deno
rm -rf "${ROOTFS_DIR}${UNPACK}"
install -d "${ROOTFS_DIR}${UNPACK}"
install -m 644 "${DOWNLOADS}/deno.zip" "${ROOTFS_DIR}${UNPACK}/deno.zip"
on_chroot << CHROOT || { rm -rf "${ROOTFS_DIR}${UNPACK}"; echo "Could not unpack Deno" >&2; exit 1; }
unzip -q -o "${UNPACK}/deno.zip" deno -d "${UNPACK}"
CHROOT
mv "${ROOTFS_DIR}${UNPACK}/deno" "${DOWNLOADS}/deno"
rm -rf "${ROOTFS_DIR}${UNPACK}"

DATA_BIN="/home/${FIRST_USER_NAME}/.local/share/OSD-OS/bin"
install -d "${ROOTFS_DIR}${DATA_BIN}"
install -m 755 "${DOWNLOADS}/yt-dlp" "${ROOTFS_DIR}${DATA_BIN}/yt-dlp"
# On the PATH of the app's service, where yt-dlp looks for it, with its
# licence (MIT, which asks for it to go with every copy): Deno's LICENSE.md at
# the pinned version, kept in files/.
install -m 755 "${DOWNLOADS}/deno" "${ROOTFS_DIR}/usr/local/bin/deno"
install -D -m 644 files/deno-LICENSE.md "${ROOTFS_DIR}/usr/local/share/doc/deno/LICENSE.md"

# The update, with the check that something uses yt-dlp (yt-dlp-wanted), and
# the polkit rule that lets the app start it as the YouTube module opens.
UNITS="${ROOTFS_DIR}/etc/systemd/system"
install -m 644 files/osdos-yt-dlp-update.service files/osdos-yt-dlp-update.timer "${UNITS}/"
sed -i "s/@FIRST_USER_NAME@/${FIRST_USER_NAME}/g" "${UNITS}/osdos-yt-dlp-update.service"
install -D -m 755 files/yt-dlp-wanted "${ROOTFS_DIR}/usr/lib/osdos/yt-dlp-wanted"
# The bytecode put into yt-dlp's zip (yt-dlp-compile), here and after each
# update: Python compiles nothing it imports from a zip once and for all, so a
# zip of sources is compiled again at every run. Compiled by the image's own
# Python, the one that runs it. Root's, outside the folders the app's user
# can write, like yt-dlp-wanted.
install -D -m 755 files/yt-dlp-compile "${ROOTFS_DIR}/usr/lib/osdos/yt-dlp-compile"
RULE="${ROOTFS_DIR}/etc/polkit-1/rules.d/50-osdos-yt-dlp-update.rules"
install -D -m 644 files/50-osdos-yt-dlp-update.rules "${RULE}"
sed -i "s/@OSDOS_USER@/${FIRST_USER_NAME}/" "${RULE}"

on_chroot << CHROOT
/usr/lib/osdos/yt-dlp-compile "${DATA_BIN}/yt-dlp"
chown -R "${FIRST_USER_NAME}:" "/home/${FIRST_USER_NAME}/.local"
systemctl enable osdos-yt-dlp-update.timer
CHROOT
