#!/usr/bin/env bash
# ──────────────────────────────────────────────────────────────────────────────
# The OSD/OS ISO for PCs, made of the disk image os/pc/build.sh has just built:
# the same system, started from a disc, a USB stick or, mostly, a virtual
# machine's ISO file, with nothing of it written anywhere but in memory, for
# Settings → System → Install to Disk to put on a disk (files/disk-install).
#
#   iso.sh <image.img> <system.squashfs> <bytes it takes on a disk> <out.iso>
#
# On the ISO, whose label is OSDOS_ISO:
#
#   EFI/, osdos-pc/        what the image's EFI system partition has: shim, GRUB
#                          and MokManager; the kernel and its initrds
#   grub/grub.cfg          GRUB's configuration here: it starts the ISO's
#                          system, or offers the one installed on a disk first
#   osdos/system.squashfs  the system (mkosi.finalize)
#   osdos/system.size      the bytes it takes on a disk
#   osdos/grub/            GRUB's configuration for a disk, whose system
#                          partition's id disk-install writes in, and its font
#   osdos/bootfs/          what the image's bootfs has
#   boot/                  GRUB for BIOS as a CD drive starts it (x86_64)
#
# How it starts. UEFI finds a small FAT image with shim and GRUB, as the
# second El Torito entry of a disc and as an EFI system partition of a stick;
# BIOS finds GRUB, as the first entry of a disc and in the first sector of a
# stick (x86_64 alone). Either GRUB looks for the ISO's own files and reads
# grub/grub.cfg from there. The initrd mounts the ISO at /run/osdos-iso, then
# the system from it with a layer in memory over it for what is written
# (systemd.volatile=overlay). The fstab in it is the disk image's, whose
# partitions aren't there (fstab=no).
#
# Needs xorriso, squashfs-tools, mtools, dosfstools and, for x86_64, GRUB's
# grub-mkimage; its modules are the system's own.
# ──────────────────────────────────────────────────────────────────────────────
set -euo pipefail

if [ $# -ne 4 ] || [ ! -f "$1" ] || [ ! -f "$2" ]; then
    echo "usage: $0 <image.img> <system.squashfs> <bytes it takes on a disk> <out.iso>" >&2
    exit 2
fi
IMAGE=$1 SYSTEM=$2 SIZE=$3 ISO=$4
LABEL=OSDOS_ISO

WORK=$(mktemp -d "${ISO}.XXXXXX")
trap 'rm -rf "${WORK}"' EXIT
TREE="${WORK}/tree"
mkdir -p "${TREE}/osdos/bootfs" "${TREE}/boot"

# The image's EFI system partition and bootfs, its first two.
export MTOOLS_SKIP_CHECK=1
SECTOR=$(sfdisk -d "${IMAGE}" | sed -n 's/^sector-size: *//p')
partition() {
    sfdisk -d "${IMAGE}" | sed -n "s/.*start= *\([0-9]*\),.*name=\"$1\".*/\1/p" | head -n1
}
mcopy -s -n -Q -i "${IMAGE}@@$(($(partition esp) * SECTOR))" '::/*' "${TREE}/"
mcopy -s -n -Q -i "${IMAGE}@@$(($(partition bootfs) * SECTOR))" '::/*' "${TREE}/osdos/bootfs/"
mv "${TREE}/grub" "${TREE}/osdos/grub"
mkdir "${TREE}/grub"
ln "${SYSTEM}" "${TREE}/osdos/system.squashfs" 2> /dev/null || cp "${SYSTEM}" "${TREE}/osdos/system.squashfs"
echo "${SIZE}" > "${TREE}/osdos/system.size"

# ── GRUB's configuration ──────────────────────────────────────────────────────
# The disk image's kernel, initrds and command line, with the ISO's system in
# place of the system partition.
DISK_CFG="${TREE}/osdos/grub/grub.cfg"
KERNEL=$(sed -n 's/^[[:space:]]*linux \([^ ]*\) .*/\1/p' "${DISK_CFG}" | head -n1)
OPTIONS=$(sed -n 's/^[[:space:]]*linux [^ ]* root=PARTUUID=[^ ]* rw \(.*\)/\1/p' "${DISK_CFG}" | head -n1)
INITRDS=$(sed -n 's/^[[:space:]]*initrd \(.*\)/\1/p' "${DISK_CFG}" | head -n1)
if [ -z "${KERNEL}" ] || [ -z "${OPTIONS}" ] || [ -z "${INITRDS}" ]; then
    echo "error: ${IMAGE}'s grub.cfg isn't as expected" >&2
    exit 1
fi
cat > "${TREE}/grub/grub.cfg" << EOF2
# The OSD/OS ISO (os/pc/iso.sh).
set timeout=0
if [ "\${grub_platform}" = "pc" ]; then
    insmod cpuid
    if cpuid -l; then
        true
    else
        echo "OSD/OS needs a 64-bit processor, and this PC says it has none."
        echo "In a virtual machine, set its system to a 64-bit one (Debian 64-bit)."
        sleep 3600
    fi
fi
# Installed to a disk, with the disc still in as the PC starts again: the
# system on the disk, unless the ISO's is chosen.
if search --no-floppy --set=installed --file /grub/osdos-installed; then
    set timeout=5
    menuentry "Start OSD/OS from the disk it is installed on" {
        set root=\${installed}
        configfile /grub/grub.cfg
    }
else
    # That none was found is no error to show.
    clear
fi
menuentry "Start OSD/OS from this disc" {
    linux ${KERNEL} root=fstab ro rd.systemd.mount-extra=LABEL=${LABEL}:/run/osdos-iso:auto:ro rd.systemd.mount-extra=/run/osdos-iso/osdos/system.squashfs:/sysroot:squashfs:ro,loop systemd.volatile=overlay fstab=no ${OPTIONS}
    if initrd ${INITRDS}; then
        true
    else
        echo "OSD/OS needs 2 GB of memory or more: give the virtual machine that much."
        sleep 3600
    fi
}
EOF2

# What GRUB starts with: the ISO by a file of its own, wherever it is.
FIND="search --no-floppy --set=root --file /osdos/system.squashfs"

# ── UEFI ──────────────────────────────────────────────────────────────────────
# shim, GRUB and MokManager alone; Debian's signed GRUB reads
# EFI/debian/grub.cfg of where it was started from.
EFI="${WORK}/efi.img"
truncate -s 8M "${EFI}"
mkfs.vfat -n ESP "${EFI}" > /dev/null
printf '%s\nconfigfile /grub/grub.cfg\n' "${FIND}" > "${WORK}/efi.cfg"
mmd -i "${EFI}" ::/EFI ::/EFI/BOOT ::/EFI/debian
mcopy -i "${EFI}" "${TREE}"/EFI/BOOT/* ::/EFI/BOOT/
mcopy -i "${EFI}" "${WORK}/efi.cfg" ::/EFI/debian/grub.cfg

# ── BIOS ──────────────────────────────────────────────────────────────────────
bios=()
if unsquashfs -q -n -d "${WORK}/system" "${SYSTEM}" usr/lib/grub/i386-pc > /dev/null \
    && [ -f "${WORK}/system/usr/lib/grub/i386-pc/cdboot.img" ]; then
    MODULES="${WORK}/system/usr/lib/grub/i386-pc"
    # shellcheck disable=SC2016  # GRUB's variable
    printf '%s\nset prefix=($root)/grub\n' "${FIND}" > "${WORK}/bios.cfg"
    grub-mkimage --directory="${MODULES}" --format=i386-pc-eltorito --prefix=/grub --config="${WORK}/bios.cfg" \
        --output="${TREE}/boot/bios.img" \
        biosdisk iso9660 part_gpt part_msdos fat linux normal configfile search search_fs_file \
        cpuid echo sleep test true
    bios=(--grub2-mbr "${MODULES}/boot_hybrid.img" --mbr-force-bootable
        -b /boot/bios.img -no-emul-boot -boot-load-size 4 -boot-info-table --grub2-boot-info
        -eltorito-alt-boot)
else
    rmdir "${TREE}/boot"
fi

# ── The ISO ───────────────────────────────────────────────────────────────────
# The FAT image is appended once, as a partition, which the disc's El Torito
# entry points at too. Files may be over 4 GiB (level 3), and Windows reads
# their names (Joliet).
rm -f "${ISO}"
xorriso -as mkisofs -quiet -iso-level 3 -r -J -joliet-long -V "${LABEL}" \
    --protective-msdos-label -partition_offset 16 \
    -append_partition 2 C12A7328-F81F-11D2-BA4B-00A0C93EC93B "${EFI}" -appended_part_as_gpt \
    "${bios[@]}" \
    -e '--interval:appended_partition_2:all::' -no-emul-boot \
    -o "${ISO}" "${TREE}"
echo "ISO: ${ISO}"
