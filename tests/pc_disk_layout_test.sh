#!/usr/bin/env bash
# The PC image's first start sharing the disk between the system and the films
# (os/pc/files/disk-layout), with a stand-in /sys and stand-ins for
# systemd-repart, sfdisk and the rest. udev is slow in all of it: lsblk doesn't
# know the new partition's name yet, and udevadm settle gives up. Each partition
# asked for as it is, the system's grown and the films' made and formatted, and
# bootfs, which has the same type, left alone; NVMe's names; a disk too small
# for films; a disk systemd-repart refuses; and a film partition that can't be
# formatted. The start goes on in all of them, and it isn't tried again.
#   pc_disk_layout_test.sh <os/pc>
set -u

PC="$1"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT

failures=0
check() {  # what, expected, actual
    if [ "$2" != "$3" ]; then
        echo "FAIL: $1: expected '$2', got '$3'"
        failures=$((failures + 1))
    else
        echo "PASS: $1"
    fi
}

sed -e "s#/sys/block/#$T/sys/block/#g" \
    -e "s#^DONE=/var/lib/#DONE=$T/var/lib/#" \
    -e "s#^DEFS=/run/#DEFS=$T/run/#" "$PC/files/disk-layout" > "$T/disk-layout"
check "its paths are the image's (/var/lib, /run)" 2 "$(grep -c "^[A-Z]*=$T/" "$T/disk-layout")"
DONE="$T/var/lib/osdos/disk-layout"

BASIC=ebd0a0a2-b9e5-4433-87c0-68b6b72699c7
mkdir -p "$T/bin"
stand_in() {  # name; its script on stdin
    { echo '#!/usr/bin/env bash'; cat; } > "$T/bin/$1"
    chmod +x "$T/bin/$1"
}
stand_in findmnt <<'IN'
echo "/dev/${P}4"
IN
stand_in lsblk <<'IN'
name="${*: -1}"; name="${name#/dev/}"
case "$*" in
    *PKNAME*) echo "$HAS" ;;
    *KNAME*) echo "$name" ;;
    *PARTTYPE*) cat "$T/type-${name#"$P"}" ;;
    # What udev has come to: the partitions there were.
    *PARTLABEL*) printf '/dev/%s1 esp\n/dev/%s2 bootfs\n/dev/%s3 bios\n/dev/%s4 root-x86-64\n/dev/%s5\n' "$P" "$P" "$P" "$P" "$P" ;;
esac
IN
stand_in udevadm <<'IN'
exit 1
IN
stand_in systemd-repart <<'IN'
[ ! -e "$T/repart-refuses" ] || exit 1
for arg; do case "$arg" in --definitions=*) cp -r "${arg#*=}" "$T/asked" ;; esac; done
echo "repart ${*: -1}" >> "$T/log"
if [ -e "$T/asked/99-media.conf" ]; then
    mkdir "$T/sys/block/$HAS/${P}5"
    echo 5 > "$T/sys/block/$HAS/${P}5/partition"
fi
IN
stand_in sfdisk <<'IN'
[ "$1 $2" = "--part-label /dev/$HAS" ] || exit 1
case "$3" in 1) echo esp ;; 2) echo bootfs ;; 3) echo bios ;; 4) echo root-x86-64 ;; 5) echo OSD-OS ;; esac
IN
stand_in resize2fs <<'IN'
echo "resize2fs $*" >> "$T/log"
IN
stand_in mkfs.exfat <<'IN'
echo "mkfs.exfat $*" >> "$T/log"
[ ! -e "$T/mkfs-fails" ]
IN
stand_in systemctl <<'IN'
echo "systemctl $*" >> "$T/log"
IN

# A disk as the image leaves it: its name, its partitions' names without their
# number, and its size in GiB. The stand-ins have the names from HAS and P.
disk() {
    export T HAS="$1" P="$2"
    rm -rf "${T:?}"/{sys,run,var,asked,log,repart-refuses,mkfs-fails}
    mkdir -p "$T/sys/block/$HAS"
    : > "$T/log"
    echo $(($3 * 2097152)) > "$T/sys/block/$HAS/size"
    local n
    for n in "1 2048 c12a7328-f81f-11d2-ba4b-00a0c93ec93b" "2 1050624 $BASIC" \
             "3 1181696 21686148-6449-6e6f-744e-656564454649" "4 1183744 4f68bce3-e8cd-4db1-96e7-fbcaf984b709"; do
        # shellcheck disable=SC2086
        set -- $n
        mkdir "$T/sys/block/$HAS/$P$1"
        echo "$1" > "$T/sys/block/$HAS/$P$1/partition"
        echo "$2" > "$T/sys/block/$HAS/$P$1/start"
        echo "$3" > "$T/type-$1"
    done
}
lay_out() {
    PATH="$T/bin:$PATH" bash "$T/disk-layout" 16 > "$T/out" 2>&1
    check "$1: the start goes on, and it isn't tried again" "0 yes" "$? $([ -e "$DONE" ] && echo yes)"
}
did() { grep "^$1" "$T/log" | tr '\n' ';'; }

disk sda sda 32
lay_out "a 32 GiB stick"
check "each partition asked for, and the films'" "01-sda1.conf 02-sda2.conf 03-sda3.conf 04-sda4.conf 99-media.conf" \
    "$(cd "$T/asked" && echo *)"
check "GRUB's for BIOS kept, of 1 MiB" "[Partition] Type=21686148-6449-6e6f-744e-656564454649 SizeMinBytes=4096" \
    "$(tr '\n' ' ' < "$T/asked/03-sda3.conf" | sed 's/ $//')"
check "the system's up to 16 GiB" "SizeMaxBytes=17179869184" "$(grep SizeMax "$T/asked/04-sda4.conf")"
check "the system's file system grown" "resize2fs /dev/sda4;" "$(did resize2fs)"
check "the film partition formatted, udev not having come to it, and bootfs not" \
    "mkfs.exfat -L OSD-OS /dev/sda5;" "$(did mkfs)"
check "then mounted" 'systemctl start --no-block media-OSD\x2dOS.mount;' "$(did systemctl)"

disk nvme0n1 nvme0n1p 64
lay_out "an NVMe disk"
check "its film partition formatted" "mkfs.exfat -L OSD-OS /dev/nvme0n1p5;" "$(did mkfs)"

disk sda sda 17
lay_out "a disk too small for films"
check "the system asked for with all of it" "repart /dev/sda;0" "$(did repart)$(grep -c SizeMax "$T/asked/04-sda4.conf")"
check "nothing formatted there" "" "$(did mkfs)"

disk sda sda 32
touch "$T/repart-refuses"
lay_out "a disk systemd-repart refuses"
check "nothing grown or formatted there" "" "$(cat "$T/log")"

disk sda sda 32
touch "$T/mkfs-fails"
lay_out "a film partition that can't be formatted"
check "said in the log, and not mounted" "The film partition /dev/sda5 couldn't be formatted;" \
    "$(grep "couldn't" "$T/out" | tr '\n' ';')$(did systemctl)"

[ "$failures" = 0 ] && echo "all passed"
exit $((failures > 0))
