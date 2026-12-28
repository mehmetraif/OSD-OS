#!/usr/bin/env bash
# The PC image's kernels, shim and GRUB put on the EFI system partition as apt
# updates them (os/pc/files/esp-update), on a stand-in partition laid out as
# mkosi lays it out, with a stand-in /boot, /usr/lib/modules and Debian's
# signed shim and GRUB. The image as built left as it is; Debian's first
# kernel the default and the image's own the fallback, with the image's
# command line exactly; an initrd made again copied; a second kernel in place
# of the image's; versions in version order; the newest removed and the one
# before it back; the image's kernel gone once its modules are; a copy that
# fails leaving GRUB's configuration as it was; the entries kept for BIOS's GRUB
# too; a partition not mounted; shim,
# GRUB and MokManager updated, GRUB first; and the hooks the image installs.
#   pc_esp_update_test.sh <os/pc>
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

ESP="$T/esp"
BOOT="$T/boot"
MODULES="$T/modules"
SHIM="$T/shim"
GRUB="$T/grub"
CFG="$ESP/grub/grub.cfg"
sed -e "s#^ESP=/boot/efi\$#ESP=$ESP#" \
    -e "s#^BOOT=/boot\$#BOOT=$BOOT#" \
    -e "s#^MODULES=/usr/lib/modules\$#MODULES=$MODULES#" \
    -e "s#^SHIM=/usr/lib/shim\$#SHIM=$SHIM#" \
    -e "s#^GRUB=/usr/lib/grub\$#GRUB=$GRUB#" \
    "$PC/files/esp-update" > "$T/esp-update"
chmod +x "$T/esp-update"
check "its paths are the image's (/boot/efi, /boot, /usr/lib/modules, Debian's shim and GRUB)" 5 \
    "$(grep -c "^[A-Z_]*=$T/" "$T/esp-update")"

# The image's kernel, and the command line it was built with.
IMG=6.12.122+deb13-amd64
CMDLINE="root=PARTUUID=07562eeb-d39a-4ef5-b03b-183460ec2c6c rw quiet loglevel=3 logo.nologo vt.global_cursor_default=0 consoleblank=0 console=tty3 usbhid.jspoll=1 console=ttyS0,115200"
# The partition as the image has it (mkosi, then mkosi.finalize), and the
# system with no kernel in /boot (the image's /boot is the partitions'
# mount points alone).
image() {
    rm -rf "$ESP" "$BOOT" "$MODULES"
    mkdir -p "$ESP/EFI/BOOT" "$ESP/EFI/debian" "$ESP/grub/fonts" "$ESP/osdos-pc/$IMG" "$BOOT" \
        "$MODULES/$IMG/kernel"
    echo shim-1 > "$ESP/EFI/BOOT/BOOTX64.EFI"
    echo grub-1 > "$ESP/EFI/BOOT/grubx64.efi"
    echo mm-1 > "$ESP/EFI/BOOT/mmx64.efi"
    echo "configfile /grub/grub.cfg" > "$ESP/EFI/debian/grub.cfg"
    echo font > "$ESP/grub/fonts/unicode.pf2"
    cat > "$CFG" << EOF
set timeout=0
if [ "\${grub_platform}" == "efi" ]; then
menuentry "osdos-pc-$IMG" {
    linux /osdos-pc/$IMG/vmlinuz $CMDLINE
    initrd /osdos-pc/microcode.initrd /osdos-pc/initrd /osdos-pc/$IMG/kernel-modules.initrd
}
fi
EOF
    echo "image kernel" > "$ESP/osdos-pc/$IMG/vmlinuz"
    echo "image microcode" > "$ESP/osdos-pc/microcode.initrd"
    echo "image initrd" > "$ESP/osdos-pc/initrd"
    echo "image modules" > "$ESP/osdos-pc/$IMG/kernel-modules.initrd"
    rm -rf "$T/esp-as-built"
    cp -a "$ESP" "$T/esp-as-built"
}
# A kernel Debian installed, with the initrd initramfs-tools made for it.
debian() {  # version
    echo "kernel $1" > "$BOOT/vmlinuz-$1"
    echo "initrd $1" > "$BOOT/initrd.img-$1"
    mkdir -p "$MODULES/$1/kernel"
}
removed() {  # version
    rm -rf "$BOOT/vmlinuz-$1" "$BOOT/initrd.img-$1" "$MODULES/$1"
}
kernels() { "$T/esp-update" kernels 2> "$T/err"; echo $?; }
# GRUB's entries in order, each its name, kernel and initrds.
menu() {
    awk '$1 == "menuentry" { gsub(/"/, "", $2); name = $2 }
         $1 == "linux"     { linux = $2 }
         $1 == "initrd"    { $1 = ""; initrd = substr($0, 2) }
         $1 == "}"         { print name " " linux " " initrd }' "$CFG" | paste -sd'|'
}
# The command lines the entries boot with, each once.
cmdlines() {
    awk '$1 == "linux" { $1 = ""; $2 = ""; print substr($0, 3) }' "$CFG" | sort -u | paste -sd'|'
}
files() { (cd "$ESP/osdos-pc" && find . -type f | sed 's#^\./##' | LC_ALL=C sort | paste -sd' '); }
same() { cmp -s "$1" "$2" && echo same || echo different; }
leftovers() { find "$ESP" -name '*.new' | wc -l; }

# ── The image as built ────────────────────────────────────────────────────────
image
# The image's own kernel package's vmlinuz, had it been left in /boot: no
# initrd of Debian's beside it, so mkosi's are what it boots with.
echo "kernel $IMG" > "$BOOT/vmlinuz-$IMG"
check "as built: it succeeds" 0 "$(kernels)"
check "as built: GRUB's configuration as mkosi wrote it" same "$(same "$T/esp-as-built/grub/grub.cfg" "$CFG")"
check "as built: the partition as it was" "" "$(diff -r "$T/esp-as-built" "$ESP")"
check "as built: says nothing" "" "$(cat "$T/err")"

# ── Debian's first kernel ─────────────────────────────────────────────────────
D1=6.12.140+deb13-amd64
debian "$D1"
check "first kernel: it succeeds" 0 "$(kernels)"
cat > "$T/expected.cfg" << EOF
set timeout=0
set fallback=1
if [ "\${grub_platform}" == "efi" ]; then
menuentry "osdos-pc-$D1" {
    linux /osdos-pc/$D1/vmlinuz $CMDLINE
    initrd /osdos-pc/$D1/initrd.img
}
menuentry "osdos-pc-$IMG" {
    linux /osdos-pc/$IMG/vmlinuz $CMDLINE
    initrd /osdos-pc/microcode.initrd /osdos-pc/initrd /osdos-pc/$IMG/kernel-modules.initrd
}
fi
EOF
check "first kernel: GRUB boots it, else the image's own, with the image's command line" "" \
    "$(diff "$T/expected.cfg" "$CFG")"
check "first kernel: its kernel and initrd copied" "same same" \
    "$(same "$BOOT/vmlinuz-$D1" "$ESP/osdos-pc/$D1/vmlinuz") $(same "$BOOT/initrd.img-$D1" "$ESP/osdos-pc/$D1/initrd.img")"
check "first kernel: the image's kept" \
    "$IMG/kernel-modules.initrd $IMG/vmlinuz $D1/initrd.img $D1/vmlinuz initrd microcode.initrd" "$(files)"
check "first kernel: shim, GRUB and GRUB's first configuration untouched" "" \
    "$(diff -r "$T/esp-as-built/EFI" "$ESP/EFI")"
check "first kernel: nothing left half-written" 0 "$(leftovers)"
cp "$CFG" "$T/before.cfg"
check "run again: it succeeds" 0 "$(kernels)"
check "run again: GRUB's configuration as it was" same "$(same "$T/before.cfg" "$CFG")"

# ── Where BIOS's GRUB reads it too (x86_64) ───────────────────────────────────
cp -a "$ESP" "$T/esp-kept"
for cfg in "$CFG" "$T/before.cfg"; do
    sed -i 's/^if .*/if [ "${grub_platform}" == "efi" -o "${grub_platform}" == "pc" ]; then/' "$cfg"
done
echo "# to write it anew" >> "$CFG"
check "for BIOS too: it succeeds" 0 "$(kernels)"
check "for BIOS too: the entries stay for both" same "$(same "$T/before.cfg" "$CFG")"
rm -rf "$ESP"
mv "$T/esp-kept" "$ESP"
cp "$CFG" "$T/before.cfg"

# ── Its initrd made again ─────────────────────────────────────────────────────
echo "initrd $D1, again" > "$BOOT/initrd.img-$D1"
check "initrd made again: it succeeds" 0 "$(kernels)"
check "initrd made again: copied" same "$(same "$BOOT/initrd.img-$D1" "$ESP/osdos-pc/$D1/initrd.img")"
check "initrd made again: GRUB's configuration as it was" same "$(same "$T/before.cfg" "$CFG")"

# ── A second kernel ───────────────────────────────────────────────────────────
D2=6.12.200+deb13-amd64
debian "$D2"
check "second kernel: it succeeds" 0 "$(kernels)"
check "second kernel: GRUB boots it, else the first" \
    "osdos-pc-$D2 /osdos-pc/$D2/vmlinuz /osdos-pc/$D2/initrd.img|osdos-pc-$D1 /osdos-pc/$D1/vmlinuz /osdos-pc/$D1/initrd.img" \
    "$(menu)"
check "second kernel: the image's command line" "$CMDLINE" "$(cmdlines)"
check "second kernel: the image's own kernel and initrds taken off" \
    "$D1/initrd.img $D1/vmlinuz $D2/initrd.img $D2/vmlinuz" "$(files)"
check "second kernel: still the fallback" 1 "$(grep -c '^set fallback=1$' "$CFG")"

# Version order: 6.12.99 is older than 6.12.140, after it as text.
D0=6.12.99+deb13-amd64
debian "$D0"
check "an older kernel installed: it succeeds" 0 "$(kernels)"
check "an older kernel installed: GRUB's entries as they were" \
    "osdos-pc-$D2 /osdos-pc/$D2/vmlinuz /osdos-pc/$D2/initrd.img|osdos-pc-$D1 /osdos-pc/$D1/vmlinuz /osdos-pc/$D1/initrd.img" \
    "$(menu)"
check "an older kernel installed: not copied" \
    "$D1/initrd.img $D1/vmlinuz $D2/initrd.img $D2/vmlinuz" "$(files)"

# ── The newest removed ────────────────────────────────────────────────────────
removed "$D2"
check "newest removed: it succeeds" 0 "$(kernels)"
check "newest removed: GRUB boots the one before it, else the one before that" \
    "osdos-pc-$D1 /osdos-pc/$D1/vmlinuz /osdos-pc/$D1/initrd.img|osdos-pc-$D0 /osdos-pc/$D0/vmlinuz /osdos-pc/$D0/initrd.img" \
    "$(menu)"
check "newest removed: its files taken off, the older one's copied" \
    "$D1/initrd.img $D1/vmlinuz $D0/initrd.img $D0/vmlinuz" "$(files)"
check "newest removed: the image's command line" "$CMDLINE" "$(cmdlines)"
removed "$D0"
check "one kernel left: it succeeds" 0 "$(kernels)"
check "one kernel left: GRUB boots it, with no fallback" \
    "osdos-pc-$D1 /osdos-pc/$D1/vmlinuz /osdos-pc/$D1/initrd.img 0" "$(menu) $(grep -c fallback "$CFG")"
check "one kernel left: the others' files taken off" "$D1/initrd.img $D1/vmlinuz" "$(files)"
removed "$D1"
cp "$CFG" "$T/before.cfg"
check "no kernel left: it succeeds" 0 "$(kernels)"
check "no kernel left: GRUB's configuration as it was" same "$(same "$T/before.cfg" "$CFG")"
check "no kernel left: the last one's files kept" "$D1/initrd.img $D1/vmlinuz" "$(files)"

# ── The image's own kernel removed ────────────────────────────────────────────
image
debian "$D1"
rm -rf "$MODULES/$IMG"
check "image's modules removed: it succeeds" 0 "$(kernels)"
check "image's modules removed: GRUB boots Debian's alone" \
    "osdos-pc-$D1 /osdos-pc/$D1/vmlinuz /osdos-pc/$D1/initrd.img" "$(menu)"
check "image's modules removed: its kernel and initrds taken off" "$D1/initrd.img $D1/vmlinuz" "$(files)"
image
rm -rf "$MODULES/$IMG"
check "image's modules removed, no other kernel: it succeeds" 0 "$(kernels)"
check "image's modules removed, no other kernel: the partition as it was" "" \
    "$(diff -r "$T/esp-as-built" "$ESP")"

# Debian's initrd for the image's own kernel (its package installed again):
# Debian's, in place of mkosi's.
image
debian "$IMG"
check "image's kernel with Debian's initrd: it succeeds" 0 "$(kernels)"
check "image's kernel with Debian's initrd: GRUB boots it with that" \
    "osdos-pc-$IMG /osdos-pc/$IMG/vmlinuz /osdos-pc/$IMG/initrd.img" "$(menu)"
check "image's kernel with Debian's initrd: mkosi's initrds taken off" "$IMG/initrd.img $IMG/vmlinuz" "$(files)"
check "image's kernel with Debian's initrd: the kernel Debian's" same \
    "$(same "$BOOT/vmlinuz-$IMG" "$ESP/osdos-pc/$IMG/vmlinuz")"
check "image's kernel with Debian's initrd: the image's command line" "$CMDLINE" "$(cmdlines)"

# A kernel without its initrd (initramfs-tools hasn't made it yet), or an
# initrd without its kernel: neither booted.
image
echo "kernel $D1" > "$BOOT/vmlinuz-$D1"
echo "initrd $D2" > "$BOOT/initrd.img-$D2"
check "a kernel without its initrd: it succeeds" 0 "$(kernels)"
check "a kernel without its initrd: the partition as it was" "" "$(diff -r "$T/esp-as-built" "$ESP")"

# ── A copy that fails (the partition full) ────────────────────────────────────
image
debian "$D1"
mkdir -p "$T/failing"
printf '#!/bin/sh\necho "cp: error writing: No space left on device" >&2\nexit 1\n' > "$T/failing/cp"
chmod +x "$T/failing/cp"
status=$(PATH="$T/failing:$PATH" "$T/esp-update" kernels 2> "$T/err"; echo $?)
check "copy fails: it fails" 1 "$status"
check "copy fails: says so" 1 "$(grep -c "couldn't be copied" "$T/err")"
check "copy fails: the partition as it was" "" "$(diff -r "$T/esp-as-built" "$ESP")"

# ── The partition not mounted ─────────────────────────────────────────────────
rm -rf "$ESP"
mkdir -p "$ESP"
debian "$D2"
status=$("$T/esp-update" kernels 2> "$T/err"; echo $?)
check "not mounted: kernels fails" 1 "$status"
check "not mounted: says so" 1 "$(grep -c "isn't at $ESP" "$T/err")"
status=$("$T/esp-update" loaders 2> "$T/err"; echo $?)
check "not mounted: loaders goes on" 0 "$status"
check "not mounted: nothing written" "" "$(find "$ESP" -mindepth 1)"
status=$("$T/esp-update" 2> /dev/null; echo $?)
check "neither part asked for: usage" 2 "$status"

# ── shim, GRUB and MokManager ─────────────────────────────────────────────────
# loaders <x64|aa64>: an x86_64 PC, whose names those are, or an arm64 one.
loaders() {
local efi=$1 loader=BOOTX64.EFI GRUB_EFI="$GRUB/x86_64-efi-signed" name status
[ "$efi" = x64 ] || { loader=BOOTAA64.EFI; GRUB_EFI="$GRUB/arm64-efi-signed"; }
image
[ "$efi" = x64 ] || for name in BOOTX64.EFI grubx64.efi mmx64.efi; do
    mv "$ESP/EFI/BOOT/$name" "$ESP/EFI/BOOT/$(sed -e 's/X64/AA64/' -e 's/x64/aa64/' <<< "$name")"
done
rm -rf "$T/esp-as-built" "$SHIM" "$GRUB"
cp -a "$ESP" "$T/esp-as-built"
mkdir -p "$SHIM" "$GRUB_EFI"
echo shim-1 > "$SHIM/shim$efi.efi.signed"
echo grub-1 > "$GRUB_EFI/grub$efi.efi.signed"
echo mm-1 > "$SHIM/mm$efi.efi.signed"
echo fallback > "$SHIM/fb$efi.efi.signed"
check "$efi: loaders as built: it succeeds" 0 "$("$T/esp-update" loaders 2> /dev/null; echo $?)"
check "$efi: loaders as built: the partition as it was" "" "$(diff -r "$T/esp-as-built" "$ESP")"
echo shim-2 > "$SHIM/shim$efi.efi.signed"
echo grub-2 > "$GRUB_EFI/grub$efi.efi.signed"
echo mm-2 > "$SHIM/mm$efi.efi.signed"
# As mkosi copies it, before mkosi.finalize.
mv "$ESP/EFI/BOOT/mm$efi.efi" "$ESP/EFI/BOOT/mm$efi.efi.signed"
# GRUB's copy fails: shim stays as it was, as a newer shim may refuse an
# older GRUB.
printf '#!/bin/sh\ncase "$1" in *grub%s*) exit 1 ;; esac\nexec %s "$@"\n' "$efi" "$(command -v cp)" > "$T/failing/cp"
status=$(PATH="$T/failing:$PATH" "$T/esp-update" loaders 2> /dev/null; echo $?)
check "$efi: GRUB's copy fails: it fails" 1 "$status"
check "$efi: GRUB's copy fails: GRUB and shim as they were" "grub-1 shim-1" \
    "$(cat "$ESP/EFI/BOOT/grub$efi.efi") $(cat "$ESP/EFI/BOOT/$loader")"
check "$efi: GRUB's copy fails: nothing left half-written" 0 "$(leftovers)"
check "$efi: loaders: it succeeds" 0 "$("$T/esp-update" loaders 2> /dev/null; echo $?)"
check "$efi: loaders: GRUB, MokManager and shim updated" "grub-2 mm-2 shim-2" \
    "$(cat "$ESP/EFI/BOOT/grub$efi.efi") $(cat "$ESP/EFI/BOOT/mm$efi.efi") $(cat "$ESP/EFI/BOOT/$loader")"
check "$efi: loaders: EFI/BOOT holds what shim looks for, and no fallback" "$loader grub$efi.efi mm$efi.efi" \
    "$(ls "$ESP/EFI/BOOT" | LC_ALL=C sort | paste -sd' ')"
check "$efi: loaders: the kernels and GRUB's configuration untouched" "" \
    "$(diff -r "$T/esp-as-built/osdos-pc" "$ESP/osdos-pc"; diff -r "$T/esp-as-built/grub" "$ESP/grub")"
}
loaders x64
loaders aa64

# ── What the image installs ───────────────────────────────────────────────────
mkdir -p "$T/root/efi/EFI/BOOT"
echo mm > "$T/root/efi/EFI/BOOT/mmx64.efi.signed"
BUILDROOT="$T/root" bash "$PC/mkosi.finalize"
check "mkosi.finalize: MokManager named as shim looks for it" "mmx64.efi" "$(ls "$T/root/efi/EFI/BOOT")"
rm "$T/root/efi/EFI/BOOT/mmx64.efi"
echo mm > "$T/root/efi/EFI/BOOT/mmaa64.efi.signed"
BUILDROOT="$T/root" bash "$PC/mkosi.finalize"
check "mkosi.finalize: and on arm64" "mmaa64.efi" "$(ls "$T/root/efi/EFI/BOOT")"
check "the hook runs the kernels part" 1 \
    "$(grep -cx 'exec /usr/lib/osdos/esp-update kernels' "$PC/files/zz-osdos-esp")"
check "mkosi.postinst installs the hook in Debian's kernel and initramfs hook folders" "1 1" \
    "$(grep -c '^for hooks in kernel/postinst.d kernel/postrm.d initramfs/post-update.d; do$' "$PC/mkosi.postinst") $(grep -c '"${PC}/zz-osdos-esp" "${ETC}/${hooks}/zz-osdos-esp"$' "$PC/mkosi.postinst")"
check "mkosi.postinst installs apt's hook" 1 \
    "$(grep -c '"${PC}/90osdos-esp-update" "${ETC}/apt/apt.conf.d/90osdos-esp-update"' "$PC/mkosi.postinst")"
check "apt runs the loaders part after dpkg, never failing" 1 \
    "$(grep -c '^DPkg::Post-Invoke { ".*/usr/lib/osdos/esp-update loaders || true; fi"; };$' "$PC/files/90osdos-esp-update")"
check "mkosi.postinst installs esp-update" 1 \
    "$(grep -c '"${PC}/esp-update" "${BUILDROOT}/usr/lib/osdos/esp-update"' "$PC/mkosi.postinst")"
check "build.sh hands mkosi.finalize to mkosi" 2 "$(grep -c 'mkosi.finalize' "$PC/build.sh")"

if [ "$failures" -gt 0 ]; then
    echo "$failures check(s) failed"
    exit 1
fi
echo "all passed"
