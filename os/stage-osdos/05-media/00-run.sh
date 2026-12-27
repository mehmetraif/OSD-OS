#!/bin/bash -e

# The film partition: on the first boot the root partition grows to
# OSDOS_ROOT_SIZE GiB (16 unless set: the app, the Arcade's engines, which are
# some gigabytes themselves, and room to update; 8 on a card smaller than
# 32 GB) instead of to the end of the card, and the rest of the
# card becomes a partition of its own in exFAT, labelled OSD-OS (see
# files/resize_early). Windows and macOS open it too, so films copied into its
# Movies folder from a computer show up in Local Files, which opens that folder
# by default. os/build.sh skips this sub-stage with OSDOS_ROOT_SIZE=0.

ROOT_MIB=$(( ${OSDOS_ROOT_SIZE:-16} * 1024 ))
SMALL_ROOT_MIB=$(( ${OSDOS_ROOT_SIZE:-8} * 1024 ))
ETC="${ROOTFS_DIR}/etc"

# In place of raspberrypi-sys-mods' own resize_early: a script of the same name
# in /etc/initramfs-tools/scripts overrides the one in /usr/share. The
# initramfs is built at the end, by pi-gen's export-image stage. The PC image
# makes the partition its own way, once its system is up (os/pc).
if [ "${OSDOS_TARGET:-pi}" = "pi" ]; then
	install -d "${ETC}/initramfs-tools/scripts/local-premount" "${ETC}/initramfs-tools/hooks"
	sed -e "s/@ROOT_MIB@/${ROOT_MIB}/" -e "s/@SMALL_ROOT_MIB@/${SMALL_ROOT_MIB}/" files/resize_early \
		> "${ETC}/initramfs-tools/scripts/local-premount/resize_early"
	chmod 755 "${ETC}/initramfs-tools/scripts/local-premount/resize_early"
	install -m 755 files/osdos-media "${ETC}/initramfs-tools/hooks/osdos-media"
fi

install -d "${ROOTFS_DIR}/media/OSD-OS"

install -d "${ETC}/systemd/system/osdos.service.d"
cat > "${ETC}/systemd/system/osdos.service.d/osdos-media.conf" << 'CONF'
# OSD/OS image: Local Files opens Movies on the film partition by default.
# The app starts once the partition's mount has been tried: started before,
# it found an empty Movies under the mount point, kept that for Local Files,
# and made its own folders (Playlists' downloads) on the root partition.
# Wanted, not required: a card whose partition is missing or won't mount
# still starts the app, on the root partition's empty folder.
[Unit]
Wants=media-OSD\x2dOS.mount
After=media-OSD\x2dOS.mount
[Service]
Environment=OSDOS_MEDIA_DIR=/media/OSD-OS
CONF

# Movies made on the partition each time it is mounted, wanted by its mount
# unit, which systemd-fstab-generator makes from the fstab line.
UNITS="${ETC}/systemd/system"
install -m 644 files/osdos-media-folders.service "${UNITS}/"
sed -i "s/@FIRST_USER_NAME@/${FIRST_USER_NAME}/g" "${UNITS}/osdos-media-folders.service"
install -d "${UNITS}/media-OSD\\x2dOS.mount.wants"
ln -sf /etc/systemd/system/osdos-media-folders.service "${UNITS}/media-OSD\\x2dOS.mount.wants/"

# The partition checked before it is mounted only when it needs it: its
# VolumeDirty flag set, or no exFAT boot sector (media-check, run by
# osdos-media-check.service, also wanted by its mount and ordered before it).
# Its fstab line has no pass (01-run-chroot.sh), so no full fsck at every boot.
install -D -m 755 files/media-check "${ROOTFS_DIR}/usr/lib/osdos/media-check"
install -m 644 files/osdos-media-check.service "${UNITS}/"
ln -sf /etc/systemd/system/osdos-media-check.service "${UNITS}/media-OSD\\x2dOS.mount.wants/"
