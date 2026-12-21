#!/usr/bin/env python3
"""The OSD/OS PC image (os/pc) started in a virtual PC, as from a USB stick.

QEMU with UEFI (OVMF), Secure Boot on with Microsoft's keys enrolled, as a PC
comes, or off; the image on a USB stick bigger than the image itself. Before
it starts, the stick's bootfs (FAT, of Windows' basic data type, labelled
bootfs, where Windows and macOS show it) is given an OSD/OS Setup file, as a
computer would copy it there. The test waits for the app's first frame on the
screen, keeps a screenshot of what it shows (640x480, the virtual screen's own
mode), shuts the PC down as its power button would, and then reads the stick:
on the first boot the system's partition grew to OSDOS_ROOT_SIZE (16 GiB) and
the rest became the film partition, exFAT, labelled OSD-OS, after the ESP and
bootfs, which stay as they were; the setup file was taken off bootfs and
applied, and its log left there.

The first frame is a screen mostly not black: the firmware's logo and the
kernel's quiet boot leave it black but for a corner, while the app's boot
screen fills it with its background.

  pc_image_boot_test.py <image.img[.xz]> <out dir> [--secure-boot on|off]
                        [--root-gib 16] [--timeout 900] [--settle 45]

Needs qemu-system-x86_64, OVMF (Ubuntu's and Debian's paths), xz, sfdisk,
blkid and mtools. Uses KVM when /dev/kvm can be opened, else QEMU's own
emulation, which is many times slower.
"""

import argparse
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import time
import zlib

OVMF = {
    "on": ("/usr/share/OVMF/OVMF_CODE_4M.secboot.fd", "/usr/share/OVMF/OVMF_VARS_4M.ms.fd"),
    "off": ("/usr/share/OVMF/OVMF_CODE_4M.fd", "/usr/share/OVMF/OVMF_VARS_4M.fd"),
}
STICK_GIB = 32
ESP_TYPE = "C12A7328-F81F-11D2-BA4B-00A0C93EC93B"
# Microsoft basic data: bootfs and the film partition.
BASIC_DATA_TYPE = "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7"
ROOT_TYPE = "4F68BCE3-E8CD-4DB1-96E7-FBCAF984B709"  # x86-64's
# OSD/OS Setup's file, as the page makes one: settings the PC sets without
# raspi-config, each said in the log it leaves on bootfs.
SETUP = {"osdos_setup": 1, "device": {"name": "osdos-pc-test"},
         "system": {"timezone": "Europe/Istanbul", "keyboard": "tr"}}
SETUP_LOGGED = ("Device name: osdos-pc-test", "Time zone: Europe/Istanbul", "Keyboard: tr")


class Qmp:
    """QEMU's machine protocol, enough to take a screenshot and press power."""

    def __init__(self, path, timeout):
        deadline = time.monotonic() + timeout
        while True:
            try:
                self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                self.sock.connect(path)
                break
            except OSError:
                self.sock.close()
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.2)
        self.file = self.sock.makefile("rw")
        self.read()  # the greeting
        self.command("qmp_capabilities")

    def read(self):
        while True:
            line = self.file.readline()
            if not line:
                raise ConnectionError("QEMU closed its machine protocol")
            message = json.loads(line)
            if "event" not in message:
                return message

    def command(self, name, **arguments):
        self.file.write(json.dumps({"execute": name, "arguments": arguments}) + "\n")
        self.file.flush()
        answer = self.read()
        if "error" in answer:
            raise RuntimeError(f"{name}: {answer['error']}")
        return answer.get("return")


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    # P6\n<width> <height>\n<max>\n<pixels>, whitespace anywhere between.
    fields, pos = [], 0
    while len(fields) < 4:
        while data[pos:pos + 1].isspace():
            pos += 1
        start = pos
        while not data[pos:pos + 1].isspace():
            pos += 1
        fields.append(data[start:pos])
    if fields[0] != b"P6":
        raise ValueError(f"{path}: not a binary PPM")
    width, height = int(fields[1]), int(fields[2])
    return width, height, data[pos + 1:pos + 1 + width * height * 3]


def lit_share(pixels):
    """The share of pixels that aren't black, sampling every 7th."""
    step = 3 * 7
    total = lit = 0
    for i in range(0, len(pixels) - 2, step):
        total += 1
        if pixels[i] + pixels[i + 1] + pixels[i + 2] > 48:
            lit += 1
    return lit / max(total, 1)


def write_png(path, width, height, pixels):
    rows = b"".join(b"\x00" + pixels[y * width * 3:(y + 1) * width * 3] for y in range(height))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(rows, 9)))
        f.write(chunk(b"IEND", b""))


def partitions(disk):
    """The stick's partitions as sfdisk has them, and its sector size."""
    table = json.loads(subprocess.run(["sfdisk", "-J", disk], capture_output=True, text=True,
                                      check=True).stdout)["partitiontable"]
    return table["partitions"], table.get("sectorsize", 512)


def probe(disk, part, sector):
    """What blkid finds in a partition: TYPE, LABEL and the rest."""
    out = subprocess.run(["blkid", "-p", "-o", "export", "--offset", str(part["start"] * sector),
                          "--size", str(part["size"] * sector), disk], capture_output=True, text=True).stdout
    return dict(line.split("=", 1) for line in out.splitlines() if "=" in line)


def mtools(command, disk, part, sector, *args):
    """An mtools command on a FAT partition of the stick ("::" its root)."""
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1")
    return subprocess.run([command, "-i", f"{disk}@@{part['start'] * sector}", *args],
                          capture_output=True, text=True, env=env)


def bootfs_of(parts):
    return next((p for p in parts if p["type"].upper() == BASIC_DATA_TYPE and p.get("name") == "bootfs"), None)


def kvm():
    try:
        fd = os.open("/dev/kvm", os.O_RDWR)
        os.close(fd)
        return True
    except OSError:
        return False


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("image")
    parser.add_argument("out")
    parser.add_argument("--secure-boot", choices=("on", "off"), default="on")
    parser.add_argument("--root-gib", type=int, default=16)
    parser.add_argument("--timeout", type=int, default=900, help="seconds to the first frame")
    parser.add_argument("--settle", type=int, default=45, help="seconds from the first frame to the screenshot")
    args = parser.parse_args()

    failures = []

    def check(what, ok, detail=""):
        print(("PASS" if ok else "FAIL") + f": {what}" + (f" ({detail})" if detail else ""), flush=True)
        if not ok:
            failures.append(what)

    out = os.path.abspath(args.out)
    os.makedirs(out, exist_ok=True)
    disk = os.path.join(out, "stick.img")
    if args.image.endswith(".xz"):
        with open(disk, "wb") as f:
            subprocess.run(["xz", "-dc", args.image], stdout=f, check=True)
    else:
        shutil.copyfile(args.image, disk)
    image_bytes = os.path.getsize(disk)

    # The stick as written: the ESP, bootfs and the system, in that order.
    parts, sector = partitions(disk)
    types = [p["type"].upper() for p in parts]
    check("as written: the ESP, bootfs and the system", types == [ESP_TYPE, BASIC_DATA_TYPE, ROOT_TYPE],
          " ".join(p.get("name", "?") for p in parts))
    written = {p["type"].upper() + p.get("name", ""): (p["start"], p["size"]) for p in parts}
    esp = next((p for p in parts if p["type"].upper() == ESP_TYPE), None)
    if esp:
        # FAT's names are matched without case, as the firmware and shim do.
        listing = mtools("mdir", disk, esp, sector, "-/", "-b", "::").stdout.lower().split()
        loaders = ["::/efi/boot/bootx64.efi", "::/efi/boot/grubx64.efi", "::/efi/boot/mmx64.efi"]
        check("the ESP has shim, GRUB and MokManager by the names shim looks for",
              all(name in listing for name in loaders) and "::/efi/boot/mmx64.efi.signed" not in listing,
              " ".join(name for name in listing if name.startswith("::/efi/boot/")))
        top = sorted(name for name in listing if name.count("/") == 1 or (name.count("/") == 2 and name.endswith("/")))
        check("the ESP holds GRUB's loaders, its configuration and the kernels alone",
              top == ["::/efi/", "::/grub/", "::/osdos-pc/"] and "::/grub/grub.cfg" in listing, " ".join(top))
    bootfs = bootfs_of(parts)
    if bootfs:
        fields = probe(disk, bootfs, sector)
        check("bootfs is FAT, labelled bootfs", fields.get("TYPE") == "vfat" and fields.get("LABEL") == "bootfs",
              f"{fields.get('TYPE')} {fields.get('LABEL')}")
        listing = mtools("mdir", disk, bootfs, sector, "-b", "::").stdout.split()
        check("bootfs has its README", "::/README.txt" in listing, " ".join(listing))
        # OSD/OS Setup's file, copied there as a computer would.
        setup = os.path.join(out, "osdos-setup.json")
        with open(setup, "w") as f:
            json.dump(SETUP, f)
        copied = mtools("mcopy", disk, bootfs, sector, setup, "::osdos-setup.json")
        check("OSD/OS Setup's file copied to bootfs", copied.returncode == 0, copied.stderr.strip())
    os.truncate(disk, STICK_GIB * 1024 ** 3)

    code, vars_template = OVMF[args.secure_boot]
    vars_file = os.path.join(out, "vars.fd")
    shutil.copyfile(vars_template, vars_file)
    qmp_path = os.path.join(out, "qmp.sock")
    if os.path.exists(qmp_path):
        os.unlink(qmp_path)

    accel = ["-accel", "kvm", "-cpu", "host"] if kvm() else ["-accel", "tcg", "-cpu", "max"]
    qemu = [
        "qemu-system-x86_64", "-machine", "q35,smm=on", *accel,
        "-m", "4096", "-smp", "4",
        "-global", f"driver=cfi.pflash01,property=secure,value={args.secure_boot}",
        "-drive", f"if=pflash,format=raw,unit=0,file={code},readonly=on",
        "-drive", f"if=pflash,format=raw,unit=1,file={vars_file}",
        # The image on a USB stick, as people start it.
        "-device", "qemu-xhci,id=xhci",
        "-drive", f"if=none,id=stick,format=raw,file={disk}",
        "-device", "usb-storage,bus=xhci.0,drive=stick,removable=on,bootindex=0",
        # A screen whose own mode is 640x480, the app's screenshots' size.
        "-vga", "none", "-device", "bochs-display,xres=640,yres=480",
        "-audiodev", "none,id=sound", "-device", "intel-hda", "-device", "hda-duplex,audiodev=sound",
        # A network card, with nothing beyond the host: the test asks nothing
        # of the internet, and the guest never reaches it.
        "-nic", "user,model=virtio-net-pci,restrict=on",
        "-display", "none", "-serial", f"file:{os.path.join(out, 'serial.log')}",
        "-qmp", f"unix:{qmp_path},server=on,wait=off",
    ]
    print(" ".join(qemu), flush=True)
    vm = subprocess.Popen(qemu)
    started = time.monotonic()
    shot = os.path.join(out, "screen.ppm")
    try:
        qmp = Qmp(qmp_path, 30)
        first = None
        share = 0.0
        while time.monotonic() - started < args.timeout:
            if vm.poll() is not None:
                break
            time.sleep(3)
            try:
                qmp.command("screendump", filename=shot)
                _, _, pixels = read_ppm(shot)
            except (RuntimeError, ValueError, OSError):
                continue
            share = lit_share(pixels)
            if share > 0.3:
                first = time.monotonic() - started
                break
        check(f"the app's first frame, Secure Boot {args.secure_boot}", first is not None,
              f"after {first:.0f} s" if first is not None else f"screen {share:.0%} lit at {args.timeout} s")
        if first is not None:
            time.sleep(args.settle)
            qmp.command("screendump", filename=shot)
        width, height, pixels = read_ppm(shot)
        write_png(os.path.join(out, f"screen-secure-boot-{args.secure_boot}.png"), width, height, pixels)
        check("the screen is 640x480", (width, height) == (640, 480), f"{width}x{height}")

        # The power button: systemd shuts the system down.
        qmp.command("system_powerdown")
        try:
            vm.wait(180)
            check("it shuts down from its power button", True)
        except subprocess.TimeoutExpired:
            check("it shuts down from its power button", False, "still running after 180 s")
    finally:
        if vm.poll() is None:
            vm.kill()
            vm.wait()

    # The disk as the first boot left it.
    parts, sector = partitions(disk)
    print(json.dumps(parts, indent=1))
    check("four partitions: the ESP, bootfs, the system and the films", len(parts) == 4, f"{len(parts)}")
    kept = all(written.get(p["type"].upper() + p.get("name", "")) == (p["start"], p["size"])
               for p in parts if p["type"].upper() != ROOT_TYPE and p.get("name") != "OSD-OS")
    check("the ESP and bootfs as they were written", kept)
    root = next((p for p in parts if p["type"].upper() == ROOT_TYPE), None)
    if root:
        root_gib = root["size"] * sector / 1024 ** 3
        check(f"the system's partition grew to {args.root_gib} GiB",
              abs(root_gib - args.root_gib) < 0.01 and root["size"] * sector > image_bytes,
              f"{root_gib:.2f} GiB")
    media = next((p for p in parts if p.get("name") == "OSD-OS"), None)
    check("a film partition, labelled OSD-OS, last", media is not None and parts[-1] is media)
    if media:
        check("the film partition's type is Windows' basic data", media["type"].upper() == BASIC_DATA_TYPE,
              media["type"])
        end_gib = (media["start"] + media["size"]) * sector / 1024 ** 3
        check("the film partition reaches the end of the stick", STICK_GIB - end_gib < 0.01,
              f"ends at {end_gib:.2f} of {STICK_GIB} GiB")
        fields = probe(disk, media, sector)
        check("the film partition is exFAT, labelled OSD-OS",
              fields.get("TYPE") == "exfat" and fields.get("LABEL") == "OSD-OS",
              f"{fields.get('TYPE')} {fields.get('LABEL')}")

    # OSD/OS Setup's file taken off bootfs and applied, its log left there.
    bootfs = bootfs_of(parts)
    if bootfs:
        listing = mtools("mdir", disk, bootfs, sector, "-b", "::").stdout.split()
        check("OSD/OS Setup's file taken off bootfs", "::/osdos-setup.json" not in listing, " ".join(listing))
        log = mtools("mtype", disk, bootfs, sector, "::osdos-setup.log").stdout
        print(log)
        check("its log on bootfs, each setting set",
              all(line in log.splitlines() for line in SETUP_LOGGED) and "not set" not in log,
              log.strip().replace("\n", " | ") or "no log")

    print(f"Totals: {len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
