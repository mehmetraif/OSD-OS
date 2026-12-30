#!/usr/bin/env bash
# ──────────────────────────────────────────────────────────────────────────────
# Builds the OSD/OS images for PCs: Debian 13 (trixie) on a disk image for a
# USB stick, made with mkosi, plus the stage in os/stage-osdos, as os/build.sh
# makes the Raspberry Pi's; and the same system on an ISO (iso.sh), for a
# virtual machine or a disc. See os/README.md.
#
# Usage:
#   [FIRST_USER_PASS=...] os/pc/build.sh path/to/OSD-OS-<version>-linux-x86_64.tar.gz
#
# The tarball is the release workflow's. Needs mkosi (25 or later) and what it
# runs (systemd-repart, apt with Debian's archive keyring, mtools, dosfstools,
# e2fsprogs, cpio, zstd), sfdisk and xz, for the ISO squashfs-tools and
# xorriso, and for x86_64 GRUB's tools and modules for BIOS (grub-common,
# grub-pc-bin); as root, or with sudo where unprivileged user namespaces are
# off. The images land in $WORK/deploy as OSD-OS-<version>-pc-x86_64.img.xz
# and OSD-OS-<version>-pc-x86_64.iso.
#
# Settings (environment), as os/build.sh's where they share a name:
#   FIRST_USER_PASS   password of the user the app runs as; without one the
#                     account is locked
#   FIRST_USER_NAME   default "osdos"; the user the app runs as
#   ENABLE_SSH        0 (default) or 1
#   PUBKEY_ONLY_SSH   1: SSH takes keys alone, even with a password
#   OSDOS_STREAMING   1 (default) or 0: Chromium and cage for the Netflix and
#                     Prime Video modules and YouTube's sign-in
#   OSDOS_YOUTUBE     1 (default) or 0: yt-dlp and Deno
#   OSDOS_ARCADE      1 (default) or 0: MAME and RetroArch
#   OSDOS_ROOT_SIZE   GiB the system keeps of the disk, 16 by default; the rest
#                     becomes the exFAT film partition on the first boot. 0: no
#                     film partition, the system takes the whole disk
#   OSDOS_PC_CMDLINE  more for the kernel's command line (console=ttyS0 for a
#                     test in a virtual machine)
#   OSDOS_PC_COMPRESS 1 (default) or 0: the image as it is, .img, not .img.xz
#   OSDOS_PC_ISO      1 (default) or 0: the ISO too
#   WORK              scratch directory (default os/pc/work)
# ──────────────────────────────────────────────────────────────────────────────
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)

TARBALL=${1:-${OSDOS_TARBALL:-}}
if [ -z "${TARBALL}" ] || [ ! -f "${TARBALL}" ]; then
    echo "usage: [FIRST_USER_PASS=...] $0 <OSD-OS-<version>-linux-(x86_64|arm64).tar.gz>" >&2
    exit 2
fi
TARBALL=$(realpath "${TARBALL}")

# The tarball's architecture is the image's: OSD-OS-<version>-linux-<arch>.tar.gz.
NAME=$(basename "${TARBALL}" .tar.gz)
case "${NAME}" in
    OSD-OS-*-linux-x86_64) ARCH=x86_64 MKOSI_ARCH=x86-64 ;;
    OSD-OS-*-linux-arm64) ARCH=arm64 MKOSI_ARCH=arm64 ;;
    *)
        echo "error: ${NAME}.tar.gz isn't an app's tarball (OSD-OS-<version>-linux-x86_64.tar.gz or -linux-arm64.tar.gz)" >&2
        exit 2
        ;;
esac
VERSION=${NAME#OSD-OS-}
VERSION=${VERSION%-linux-*}

export FIRST_USER_NAME=${FIRST_USER_NAME:-osdos}
export ENABLE_SSH=${ENABLE_SSH:-0}
export PUBKEY_ONLY_SSH=${PUBKEY_ONLY_SSH:-0}
export OSDOS_ROOT_SIZE=${OSDOS_ROOT_SIZE:-16}
OSDOS_PC_ISO=${OSDOS_PC_ISO:-1}
OSDOS_LOCK_FIRST_USER=0
if [ -z "${FIRST_USER_PASS:-}" ]; then
    OSDOS_LOCK_FIRST_USER=1
    echo "note: no FIRST_USER_PASS; the first user's password will be locked." >&2
fi

WORK=${WORK:-${HERE}/work}
TREE="${WORK}/mkosi"
DEPLOY="${WORK}/deploy"
rm -rf "${TREE}"
mkdir -p "${TREE}" "${DEPLOY}"

# ── mkosi's configuration, with the pieces made for this build ────────────────
cp -a "${HERE}/mkosi.conf" "${HERE}/mkosi.conf.d" "${HERE}/mkosi.sandbox" \
    "${HERE}/mkosi.repart" "${HERE}/mkosi.postinst" "${HERE}/mkosi.finalize" "${HERE}/files" "${TREE}/"
chmod +x "${TREE}/mkosi.postinst" "${TREE}/mkosi.finalize"
# What an architecture has besides: where its packages are taken from (arm64:
# Debian's backports), and its partitions (x86_64: GRUB's for BIOS).
for more in sandbox repart; do
    if [ -d "${HERE}/mkosi.${more}-${ARCH}" ]; then
        cp -a "${HERE}/mkosi.${more}-${ARCH}/." "${TREE}/mkosi.${more}/"
    fi
done

# The ESP's and bootfs's partition UUIDs, and the one the film partition gets
# on the first boot (files/disk-layout), new for each build, which the image's
# fstab mounts them by (mkosi.postinst).
ESP_UUID=$(cat /proc/sys/kernel/random/uuid)
BOOTFS_UUID=$(cat /proc/sys/kernel/random/uuid)
FILMS_UUID=$(cat /proc/sys/kernel/random/uuid)
sed -i "s/@ESP_UUID@/${ESP_UUID}/" "${TREE}/mkosi.repart/00-esp.conf"
sed -i "s/@BOOTFS_UUID@/${BOOTFS_UUID}/" "${TREE}/mkosi.repart/05-bootfs.conf"

# The stage, as os/build.sh hands it to pi-gen.
# shellcheck source=os/stage.sh
. "${HERE}/../stage.sh"
osdos_prepare_stage "${TREE}/stage-osdos" "${TARBALL}"

# The stage's packages, from its sub-stages' lists as pi-gen would install
# them, less the Pi's own: its boot partition's (03-boot), its build of
# Chromium's tweaks and Widevine (04-streaming). A sub-stage left out (SKIP)
# brings none.
PI_ONLY="rpi-chromium-mods libwidevinecdm0"
{
    echo "# The OSD/OS stage's packages (os/pc/build.sh)."
    echo "[Content]"
    echo "Packages="
    for list in "${TREE}"/stage-osdos/[0-9][0-9]-*/[0-9][0-9]-packages-nr; do
        dir=${list%/*}
        [ "${dir##*/}" != 03-boot ] && [ ! -e "${dir}/SKIP" ] || continue
        sed 's/#.*//' "${list}" | tr -s ' \t' '\n\n' | sed '/^$/d'
    done | sort -u | grep -vxF -f <(tr ' ' '\n' <<< "${PI_ONLY}") | sed 's/^/        /'
} > "${TREE}/mkosi.conf.d/50-stage.conf"

if [ "${OSDOS_LOCK_FIRST_USER}" = "0" ]; then
    trap 'rm -f "${TREE}/first-user-pass"' EXIT
    (umask 077 && printf '%s' "${FIRST_USER_PASS}" > "${TREE}/first-user-pass")
fi

# ── Build ─────────────────────────────────────────────────────────────────────
cmdline=()
if [ -n "${OSDOS_PC_CMDLINE:-}" ]; then
    cmdline=(--kernel-command-line="${OSDOS_PC_CMDLINE}")
fi
mkosi -C "${TREE}" --force \
    --architecture="${MKOSI_ARCH}" \
    --output-directory="${WORK}/out" \
    "${cmdline[@]}" \
    --environment=FIRST_USER_NAME="${FIRST_USER_NAME}" \
    --environment=ENABLE_SSH="${ENABLE_SSH}" \
    --environment=PUBKEY_ONLY_SSH="${PUBKEY_ONLY_SSH}" \
    --environment=OSDOS_LOCK_FIRST_USER="${OSDOS_LOCK_FIRST_USER}" \
    --environment=OSDOS_ROOT_SIZE="${OSDOS_ROOT_SIZE}" \
    --environment=OSDOS_ESP_UUID="${ESP_UUID}" \
    --environment=OSDOS_BOOTFS_UUID="${BOOTFS_UUID}" \
    --environment=OSDOS_FILMS_UUID="${FILMS_UUID}" \
    --environment=OSDOS_PC_ISO="${OSDOS_PC_ISO}" \
    build

IMAGE="${DEPLOY}/OSD-OS-${VERSION}-pc-${ARCH}.img"
rm -f "${IMAGE}" "${IMAGE}.xz"
mv "${WORK}/out/osdos-pc.raw" "${IMAGE}"

# bootfs's FAT label in lower case, as Raspberry Pi OS's is: systemd-repart
# writes FAT labels in upper case. The partition is taken out, labelled with
# dosfstools' fatlabel and put back.
SECTOR=$(sfdisk -d "${IMAGE}" | sed -n 's/^sector-size: *//p')
read -r START SECTORS < <(sfdisk -d "${IMAGE}" \
    | sed -n "s/.*start= *\([0-9]*\), size= *\([0-9]*\),.*uuid=${BOOTFS_UUID^^}.*/\1 \2/p") || true
if [ -z "${START:-}" ] || [ -z "${SECTOR}" ]; then
    echo "error: bootfs (${BOOTFS_UUID}) isn't in ${IMAGE}" >&2
    exit 1
fi
BOOTFS="${WORK}/bootfs.img"
dd if="${IMAGE}" of="${BOOTFS}" bs=1M iflag=skip_bytes,count_bytes \
    skip=$((START * SECTOR)) count=$((SECTORS * SECTOR)) status=none
# It warns that some systems may not take a lower-case label; Windows and
# macOS take Raspberry Pi OS's.
fatlabel "${BOOTFS}" bootfs 2> /dev/null || { echo "error: bootfs couldn't be labelled" >&2; exit 1; }
dd if="${BOOTFS}" of="${IMAGE}" bs=1M oflag=seek_bytes seek=$((START * SECTOR)) conv=notrunc status=none
rm -f "${BOOTFS}"
if [ "${OSDOS_PC_ISO}" = "1" ]; then
    "${HERE}/iso.sh" "${IMAGE}" "${WORK}/out/osdos-pc.squashfs" "$(cat "${WORK}/out/osdos-pc.size")" "${IMAGE%.img}.iso"
    rm -f "${WORK}/out/osdos-pc.squashfs" "${WORK}/out/osdos-pc.size"
fi
if [ "${OSDOS_PC_COMPRESS:-1}" = "1" ]; then
    xz -T0 -6 "${IMAGE}"
    IMAGE="${IMAGE}.xz"
fi
echo "Image: ${IMAGE}"
