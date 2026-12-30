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

With --install, the stick is then started once more in a PC with an empty NVMe
disk, and OSD/OS put on it as Settings → System → Install to Disk does: its
request sent to osdos-disk.socket by the app's user, from a unit handed to the
image's systemd through the virtual PC's firmware (a systemd credential, so
that the image is the one people get). The PC then starts from that disk alone,
the stick out, and the disk is read: laid out as the stick, its GRUB and fstab
naming its own partitions, its machine's id its own, no SSH host key from the
stick or the image.

With --nvidia (Secure Boot on), NVIDIA's driver is approved as Settings →
System → NVIDIA Driver does, though the virtual PC has no such card: the
kernel refuses the driver at first; the approval is asked for through
osdos-gpu.socket, MokManager's screen gone through with its password, and the
kernel then takes the driver, which finds no card. The same restart is that
of a CRT's picture asked for as Settings → Screen → Display Output does, through
osdos-display.socket: the virtual display takes none but its own, and the PC
comes up on that.

With --bios (x86_64), the stick, and the disk it was installed to, are then
started once more in a PC that has BIOS and no UEFI, as an old PC or a virtual
machine's default is: through GRUB in the first sectors, to the app.

The ISO (os/pc/iso.sh) in the image's place is started from a stick by UEFI, as
--secure-boot says, to the app; then, with --install, in a PC with 2 GB of
memory and an empty disk, from its disc drive, by BIOS on x86_64 as in a virtual
machine left as it comes. There OSD/OS is put on the disk as above, and the PC
started from it twice: with the disc still in and first, whose GRUB starts the
disk's system, and with the disc out.

An image for arm64 (its name's, or --arch arm64) is started the same way in
QEMU's arm64 virtual board, whose firmware is UEFI too.

The first frame is a screen mostly not black: the firmware's logo and the
kernel's quiet boot leave it black but for a corner, while the app's boot
screen fills it with its background.

  pc_image_boot_test.py <image.img[.xz]|.iso> <out dir> [--secure-boot on|off]
                        [--root-gib 16] [--timeout 900] [--settle 45]
                        [--nvidia] [--install] [--bios] [--user osdos]
                        [--arch x86_64|arm64]

Needs qemu-system-x86_64 and OVMF, or qemu-system-aarch64 and AAVMF (Ubuntu's
and Debian's paths), xz, sfdisk, blkid, debugfs and mtools. Uses KVM when
/dev/kvm can be opened, else QEMU's own emulation, which is many times slower.
"""

import argparse
import base64
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import time
import zlib

# What an architecture's PC is made of: UEFI's firmware and its variables, with
# Secure Boot on (Microsoft's keys enrolled) and off; the type of its system
# partition; its loaders, by the names the firmware and shim look for; its
# serial port; and its own machine and screen for QEMU.
ARCHES = {
    "x86_64": {
        "firmware": {
            "on": ("/usr/share/OVMF/OVMF_CODE_4M.secboot.fd", "/usr/share/OVMF/OVMF_VARS_4M.ms.fd"),
            "off": ("/usr/share/OVMF/OVMF_CODE_4M.fd", "/usr/share/OVMF/OVMF_VARS_4M.fd"),
        },
        "root": "4F68BCE3-E8CD-4DB1-96E7-FBCAF984B709",
        "loaders": ("bootx64.efi", "grubx64.efi", "mmx64.efi"),
        "serial": "ttyS0",
        "machine": lambda secure_boot: ["qemu-system-x86_64", "-machine", "q35,smm=on",
                                        "-global", f"driver=cfi.pflash01,property=secure,value={secure_boot}"],
        # No AVX2: QEMU 8.2's gathers read from wrong addresses now and then,
        # which ends the app, whose software-drawn picture Mesa makes with them
        # where the CPU has them.
        "emulated": "Nehalem",
        "devices": ["-vga", "none", "-device", "bochs-display,xres=640,yres=480"],
    },
    "arm64": {
        "firmware": {
            "on": ("/usr/share/AAVMF/AAVMF_CODE.secboot.fd", "/usr/share/AAVMF/AAVMF_VARS.ms.fd"),
            "off": ("/usr/share/AAVMF/AAVMF_CODE.no-secboot.fd", "/usr/share/AAVMF/AAVMF_VARS.fd"),
        },
        "root": "B921B045-1DF0-41C3-AF44-4C6F280D3FAE",
        "loaders": ("bootaa64.efi", "grubaa64.efi", "mmaa64.efi"),
        "serial": "ttyAMA0",
        "machine": lambda secure_boot: ["qemu-system-aarch64", "-machine", "virt"],
        "emulated": "max,pauth-impdef=on",
        "devices": ["-device", "virtio-gpu-pci,xres=640,yres=480", "-device", "usb-kbd,bus=xhci.0"],
    },
}
STICK_GIB = 32
# The PC's own disk (--install): the system's share and a few GiB for films.
DISK_GIB = 24
ESP_TYPE = "C12A7328-F81F-11D2-BA4B-00A0C93EC93B"
# Microsoft basic data: bootfs and the film partition.
BASIC_DATA_TYPE = "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7"
# Where GRUB for BIOS is, on x86_64.
BIOS_BOOT_TYPE = "21686148-6449-6E6F-744E-656564454649"
# OSD/OS Setup's file, as the page makes one: settings the PC sets without
# raspi-config, each said in the log it leaves on bootfs.
SETUP = {"osdos_setup": 1, "device": {"name": "osdos-pc-test"},
         "system": {"timezone": "Europe/Istanbul", "keyboard": "tr"}}
SETUP_LOGGED = ("Device name: osdos-pc-test", "Time zone: Europe/Istanbul", "Keyboard: tr")

# What the app does (--install), said on the serial port line by line: the
# disks listed, the NVMe one chosen, and its status until it has ended.
INSTALL = r'''
import json, socket, time
def say(*words):
    # Opened for each line: the login prompt starting on the port hangs up
    # whatever has it open.
    with open("/dev/@SERIAL@", "w") as port:
        print("\nOSDOS-TEST", *words, file=port)
def ask(line):
    s = socket.socket(socket.AF_UNIX)
    s.connect("/run/osdos-disk.sock")
    s.sendall(line.encode() + b"\n")
    answer = s.makefile().readline().strip()
    say("answer", answer)
    return answer
try:
    disks = json.loads(ask("list").partition(" ")[2])["disks"]
    disk = next(d for d in disks if d["bus"] == "NVMe")
    ask("install " + disk["name"] + " " + disk["id"])
    was = None
    while True:
        status = json.load(open("/run/osdos-disk/status"))
        if status != was:
            say("status", json.dumps(status))
        was = status
        if status["state"] != "running":
            break
        time.sleep(1)
    say("end", status["state"])
except Exception as error:
    say("end", repr(error))
'''


# What the system's files are on: "ext4" of a disk, "overlay" in memory over the
# ISO's.
ROOT = r'''
import subprocess
def say(*words):
    with open("/dev/@SERIAL@", "w") as port:
        print("\nOSDOS-TEST", *words, file=port)
say("root", subprocess.run(["findmnt", "-no", "FSTYPE", "/"], capture_output=True, text=True).stdout.strip())
'''

# A CRT's picture asked for of Settings' Display Output (--nvidia, before its
# restart): what the PC is offered, and after the restart what became of it.
# QEMU's display has an EDID of its own and takes no other, as a graphics card
# might refuse the picture: the PC is to come up on its display all the same.
DISPLAY = r'''
import json, os, socket, subprocess
def display():
    status = json.load(open("/run/osdos-display/status"))
    if os.path.exists("/var/lib/osdos/display.json"):
        log = subprocess.run(["journalctl", "-b", "-u", "osdos.service", "-o", "cat", "--grep", "osdos display"],
                             capture_output=True, text=True).stdout
        say("display after", json.dumps([status["now"], json.load(open("/var/lib/osdos/display.json")),
                                         open("/run/osdos-display/env").read(), log]))
        return
    wanted = next((o["id"] for o in status["options"] if o["id"].endswith(" 240p")), "none")
    s = socket.socket(socket.AF_UNIX)
    s.connect("/run/osdos-display.sock")
    s.sendall(wanted.encode() + b"\n")
    say("display asked", json.dumps([status["now"], wanted, s.makefile().readline().strip()]))
'''

# The approval of NVIDIA's driver (--nvidia), in a PC without a card of its:
# what the kernel says to the driver, before the system's key is approved and
# after, and in between the approval asked for as the app does.
NVIDIA = r'''
import json, os, socket, subprocess, time
def say(*words):
    # Opened for each line: the login prompt starting on the port hangs up
    # whatever has it open.
    with open("/dev/@SERIAL@", "w") as port:
        print("\nOSDOS-TEST", *words, file=port)
try:
    say("env", " ".join(open("/run/osdos-gpu/env").read().split()))
    # Its process is systemd's own for a moment, before it becomes the app and
    # has the app's environment.
    given = []
    for _ in range(60):
        app = subprocess.run(["systemctl", "show", "-P", "MainPID", "osdos.service"], capture_output=True, text=True).stdout
        try:
            env = open("/proc/" + app.strip() + "/environ").read().split("\0")
        except OSError:
            env = []
        given = [e for e in env if e.startswith("__EGL_VENDOR") or e.startswith("VK_LOADER")]
        if given:
            break
        time.sleep(1)
    say("app", " ".join(given))
    say("status", open("/run/osdos-gpu/status").read())
    say("modules", " ".join(line.split()[0] for line in open("/proc/modules") if "nvidia" in line or "nouveau" in line))
    tried = subprocess.run(["modprobe", "nvidia-drm"], capture_output=True, text=True)
    known = "already enrolled" in subprocess.run(["mokutil", "--test-key", "/var/lib/dkms/mok.pub"],
                                                 capture_output=True, text=True).stdout
    display()
    say("known" if known else "unknown", "modprobe", tried.returncode, " ".join(tried.stderr.split()))
    if not known:
        s = socket.socket(socket.AF_UNIX)
        s.connect("/run/osdos-gpu.sock")
        s.sendall(b"approve\n")
        say("approve", s.makefile().readline().strip())
        os.sync()
        subprocess.run(["systemctl", "reboot"])
except Exception as error:
    say("end", repr(error))
'''


def credentials(arch, user, script):
    """A script as a unit of the guest's systemd, started once the app is, given
    in the firmware's tables (systemd.system-credentials(7))."""
    script = base64.b64encode(script.replace("@SERIAL@", ARCHES[arch]["serial"]).encode()).decode()
    unit = ("[Unit]\nDescription=OSD/OS test\nAfter=osdos.service osdos-disk.socket osdos-gpu.socket\n"
            f"[Service]\nUser={user}\nSupplementaryGroups=dialout\n"
            f"ExecStart=/usr/bin/python3 -I -c \"import base64;exec(base64.b64decode('{script}'))\"\n")
    given = {"systemd.extra-unit.osdos-image-test.service": unit,
             "systemd.unit-dropin.osdos.service": "[Unit]\nWants=osdos-image-test.service\n"}
    options = []
    for name, text in given.items():
        encoded = base64.b64encode(text.encode()).decode()
        options += ["-smbios", f"type=11,value=io.systemd.credential.binary:{name}={encoded}"]
    return options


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


def in_system(disk, part, sector, command):
    """What debugfs says to a command on a disk's ext4 system partition."""
    return subprocess.run(["debugfs", "-R", command, f"{disk}?offset={part['start'] * sector}"],
                          capture_output=True, text=True).stdout


def ssh_host_keys(disk, part, sector):
    return re.findall(r"ssh_host_\w+", in_system(disk, part, sector, "ls -p /etc/ssh"))


def no_crash(check, where, disk, root_type, user):
    """The app never crashed: systemd starts it again, so the screen alone
    doesn't tell, but it leaves a report in its data folder."""
    parts, sector = partitions(disk)
    root = next(p for p in parts if p["type"].upper() == root_type)
    report = in_system(disk, root, sector, f"cat /home/{user}/.local/share/OSD-OS/crash-report.txt").strip()
    check(f"no crash of the app {where}", not report, report.replace("\n", " | "))


def layout(arch):
    """An image's partitions as it is written, by name and type."""
    bios = [("bios", BIOS_BOOT_TYPE)] if arch == "x86_64" else []
    return [("esp", ESP_TYPE), ("bootfs", BASIC_DATA_TYPE), *bios, ("root", ARCHES[arch]["root"])]


def laid_out(parts):
    return [(p.get("name"), p["type"].upper()) for p in parts]


def bootfs_of(parts):
    return next((p for p in parts if p["type"].upper() == BASIC_DATA_TYPE and p.get("name") == "bootfs"), None)


def kvm(arch=None):
    """Whether KVM can run the architecture's PC (this one's own, if none is said)."""
    if arch and {"aarch64": "arm64"}.get(os.uname().machine, os.uname().machine) != arch:
        return False
    try:
        fd = os.open("/dev/kvm", os.O_RDWR)
        os.close(fd)
        return True
    except OSError:
        return False


class Pc:
    """The virtual PC, on while the `with` lasts: with UEFI, Secure Boot on or
    off, or with BIOS ("bios", x86_64 alone)."""

    def __init__(self, arch, out, firmware, serial, options, memory=4096):
        pc = ARCHES[arch]
        self.out = out
        self.serial = os.path.join(out, serial)
        self.qmp_path = os.path.join(out, "qmp.sock")
        self.shot = os.path.join(out, "screen.ppm")
        accel = ["-accel", "kvm", "-cpu", "host"] if kvm(arch) else ["-accel", "tcg", "-cpu", pc["emulated"]]
        self.qemu = [
            *(["qemu-system-x86_64", "-machine", "q35"] if firmware == "bios" else [
                *pc["machine"](firmware),
                "-drive", f"if=pflash,format=raw,unit=0,file={pc['firmware'][firmware][0]},readonly=on",
                "-drive", f"if=pflash,format=raw,unit=1,file={os.path.join(out, 'vars.fd')}"]),
            *accel, "-m", str(memory), "-smp", "4",
            "-device", "qemu-xhci,id=xhci",
            # A screen whose own mode is 640x480, the app's screenshots' size.
            *pc["devices"],
            "-audiodev", "none,id=sound", "-device", "intel-hda", "-device", "hda-duplex,audiodev=sound",
            # A network card, with nothing beyond the host: the test asks nothing
            # of the internet, and the guest never reaches it.
            "-nic", "user,model=virtio-net-pci,restrict=on",
            "-display", "none", "-serial", f"file:{self.serial}",
            "-qmp", f"unix:{self.qmp_path},server=on,wait=off", *options,
        ]

    def __enter__(self):
        if os.path.exists(self.qmp_path):
            os.unlink(self.qmp_path)
        print(" ".join(o if len(o) < 200 else o[:200] + "..." for o in self.qemu), flush=True)
        self.vm = subprocess.Popen(self.qemu)
        self.started = time.monotonic()
        try:
            self.qmp = Qmp(self.qmp_path, 30)
        except BaseException:
            self.__exit__()
            raise
        return self

    def __exit__(self, *_):
        if self.vm.poll() is None:
            self.vm.kill()
            self.vm.wait()

    def said(self):
        """What the test's own unit has said on the serial port."""
        with open(self.serial, errors="replace") as f:
            return [line.partition("OSDOS-TEST ")[2].strip() for line in f if "OSDOS-TEST " in line]

    def screen(self, picture=None):
        self.qmp.command("screendump", filename=self.shot)
        width, height, pixels = read_ppm(self.shot)
        if picture:
            write_png(os.path.join(self.out, picture), width, height, pixels)
        return pixels

    def keys(self, *names):
        """Keys pressed one after another, slowly enough for the firmware."""
        for name in names:
            self.qmp.command("send-key", keys=[{"type": "qcode", "data": name}])
            time.sleep(1.5)

    def first_frame(self, check, what, timeout, settle, picture):
        """Waits for the app's first frame, then keeps a screenshot."""
        first = None
        share = 0.0
        while time.monotonic() - self.started < timeout and self.vm.poll() is None:
            time.sleep(3)
            try:
                self.qmp.command("screendump", filename=self.shot)
                _, _, pixels = read_ppm(self.shot)
            except (RuntimeError, ValueError, OSError):
                continue
            share = lit_share(pixels)
            if share > 0.3:
                first = time.monotonic() - self.started
                break
        check(what, first is not None,
              f"after {first:.0f} s" if first is not None else f"screen {share:.0%} lit at {timeout} s")
        if first is not None:
            time.sleep(settle)
            self.qmp.command("screendump", filename=self.shot)
        width, height, pixels = read_ppm(self.shot)
        write_png(os.path.join(self.out, picture), width, height, pixels)
        check("the screen is 640x480", (width, height) == (640, 480), f"{width}x{height}")

    def power_button(self, check):
        """systemd shuts the system down."""
        self.qmp.command("system_powerdown")
        try:
            self.vm.wait(180)
            check("it shuts down from its power button", True)
        except subprocess.TimeoutExpired:
            check("it shuts down from its power button", False, "still running after 180 s")


def blue_share(pixels):
    """The share of pixels in MokManager's blue, sampling every 7th."""
    seen = [pixels[i:i + 3] for i in range(0, len(pixels) - 2, 21)]
    return sum(p[2] > 96 and p[0] < 48 and p[1] < 48 for p in seen) / max(len(seen), 1)


def approve_nvidia(check, args, out, stick):
    """This system's key for NVIDIA's driver made, approved on MokManager's
    screen as its owner would, and the driver taken by the kernel after."""
    def waited(pc, done):
        while time.monotonic() - pc.started < args.timeout * 2 and pc.vm.poll() is None:
            time.sleep(1)
            if done():
                return True
        return False

    def line(pc, start):
        return next((said[len(start):].strip() for said in pc.said() if said.startswith(start)), "")

    with Pc(args.arch, out, "on", "serial-nvidia.log",
            [*stick, *credentials(args.arch, "root", DISPLAY + NVIDIA)]) as pc:
        waited(pc, lambda: line(pc, "approve") or line(pc, "end"))
        print("\n".join(pc.said()), flush=True)
        check("without an NVIDIA card, Mesa alone and no driver of its loaded",
              # systemd hands them on in no order of the file's.
              "50_mesa.json" in line(pc, "env") and sorted(line(pc, "app").split()) == sorted(line(pc, "env").split())
              and '"driver": ""' in line(pc, "status") and "modules" in pc.said())
        check("the kernel refuses NVIDIA's driver unsigned", "Key was rejected" in line(pc, "unknown"),
              line(pc, "unknown"))
        asked = json.loads(line(pc, "display asked") or "[]")
        check("a CRT's picture asked for on the PC's display",
              len(asked) == 3 and asked[0] == "auto" and asked[1].startswith("Virtual-1@") and asked[2] == "ok",
              str(asked))
        password = line(pc, "approve ok")
        check("the approval is asked for", bool(re.fullmatch(r"\d{8}", password)), line(pc, "approve"))
        if not password:
            return
        # The app's own background is blue too: MokManager is what comes after
        # the restart, which leaves the screen black.
        dark = waited(pc, lambda: lit_share(pc.screen()) < 0.1)
        asked = dark and waited(pc, lambda: blue_share(pc.screen()) > 0.5)
        check("MokManager asks as the PC starts", asked)
        if not asked:
            return
        pc.screen("screen-mok-start.png")
        # Any key; Enroll MOK; Continue; Yes; the password.
        pc.keys("ret", "down", "ret", "down", "ret", "down", "ret")
        pc.screen("screen-mok-password.png")
        pc.keys(*password, "ret")
        pc.screen("screen-mok-reboot.png")
        # Reboot.
        pc.keys("ret")
        waited(pc, lambda: line(pc, "known") or line(pc, "end"))
        print("\n".join(pc.said()), flush=True)
        check("the kernel takes the driver once its key is approved: it finds no card",
              "No such device" in line(pc, "known"), line(pc, "known"))
        after = json.loads(line(pc, "display after") or "[]")
        check("the display takes no such picture: OSD/OS on its own",
              len(after) == 4 and after[0] == after[1]["now"] == "auto" and not after[1]["trying"]
              and after[2] == "" and "has no 1920x240" in after[3], str(after))
        pc.power_button(check)


def disk_in_pc(disk, device="nvme"):
    """The PC's own disk, as QEMU has it: an NVMe one unless said otherwise."""
    return ["-drive", f"if=none,id=disk,format=raw,file={disk}", "-device", f"{device},drive=disk,serial=OSDOSTEST"]


def empty_disk(out):
    """The PC's own disk, with nothing on it: its file, and it in the PC."""
    disk = os.path.join(out, "disk.img")
    with open(disk, "wb") as f:
        os.truncate(f.fileno(), DISK_GIB * 1024 ** 3)
    return disk, disk_in_pc(disk)


def install(check, args, pc):
    """OSD/OS put on the PC's disk by what the PC started from."""
    said = []
    while time.monotonic() - pc.started < args.timeout * 2 and pc.vm.poll() is None:
        time.sleep(3)
        said = pc.said()
        if any(line.startswith("end ") for line in said):
            break
    print("\n".join(said), flush=True)
    check("OSD/OS installed to the PC's disk", "end done" in said, said[-1] if said else "nothing said")
    return "end done" in said


def install_to_disk(check, args, out, stick, stick_ids):
    """OSD/OS put on the PC's disk from the stick, and started from it."""
    root_type = ARCHES[args.arch]["root"]
    disk, nvme = empty_disk(out)
    with Pc(args.arch, out, args.secure_boot, "serial-install.log",
            [*stick, *nvme, *credentials(args.arch, args.user, INSTALL)]) as pc:
        installed = install(check, args, pc)
        pc.power_button(check)
    if not installed:
        return
    with Pc(args.arch, out, args.secure_boot, "serial-disk.log", nvme) as pc:
        pc.first_frame(check, "the app's first frame from the disk, the stick out", args.timeout, args.settle,
                       "screen-installed.png")
        pc.power_button(check)
    if args.bios:
        # On SATA, as in the PCs that have BIOS alone. QEMU's BIOS doesn't see an
        # NVMe disk in a PC with memory above 4 GiB whose processor says how
        # wide its addresses are, as KVM's does: it puts the disk's registers
        # up there, where it can't reach them itself.
        sata = disk_in_pc(disk, "ide-hd,bus=ide.0")
        with Pc(args.arch, out, "bios", "serial-disk-bios.log", sata) as pc:
            pc.first_frame(check, "the app's first frame from the disk, by BIOS", args.timeout, args.settle,
                           "screen-installed-bios.png")
            pc.power_button(check)

    machine = installed_disk(check, args, disk, stick_ids)
    stick_disk = os.path.join(out, "stick.img")
    no_crash(check, "from the stick, while it is installed", stick_disk, root_type, args.user)
    stick_parts, stick_sector = partitions(stick_disk)
    stick_root = next(p for p in stick_parts if p["type"].upper() == root_type)
    stick_machine = in_system(stick_disk, stick_root, stick_sector, "cat /etc/machine-id").strip()
    check("the machine's id its own", all(re.fullmatch(r"[0-9a-f]{32}", m) for m in (stick_machine, machine))
          and stick_machine != machine)


def installed_disk(check, args, disk, others_ids):
    """The disk OSD/OS was put on, read: its machine's id."""
    parts, sector = partitions(disk)
    print(json.dumps(parts, indent=1))
    wanted = [*layout(args.arch), ("OSD-OS", BASIC_DATA_TYPE)]
    check(f"the disk's partitions: {', '.join(name for name, _ in wanted)}", laid_out(parts) == wanted,
          str(laid_out(parts)))
    if laid_out(parts) != wanted:
        return ""
    by_name = {p["name"]: p for p in parts}
    ids = {name: p["uuid"].lower() for name, p in by_name.items()}
    check("none of the image's partitions' ids", not set(ids.values()) & others_ids)
    found = {name: probe(disk, p, sector) for name, p in by_name.items() if name != "bios"}
    check("their file systems", {name: f.get("TYPE") for name, f in found.items()}
          == {"esp": "vfat", "bootfs": "vfat", "root": "ext4", "OSD-OS": "exfat"}
          and (found["bootfs"].get("LABEL"), found["OSD-OS"].get("LABEL")) == ("bootfs", "OSD-OS"), str(found))
    grub = mtools("mtype", disk, by_name["esp"], sector, "::grub/grub.cfg").stdout.lower()
    check("GRUB starts the disk's own system",
          set(re.findall(r"root=partuuid=(\S+)", grub)) == {ids["root"]})
    fstab = in_system(disk, by_name["root"], sector, "cat /etc/fstab")
    named = {line.split()[1]: line.split()[0] for line in fstab.splitlines() if line[:1] not in ("", "#")}
    check("fstab mounts the disk's own partitions",
          named == {"/boot/efi": f"PARTUUID={ids['esp']}", "/boot/firmware": f"PARTUUID={ids['bootfs']}",
                    "/media/OSD-OS": f"PARTUUID={ids['OSD-OS']}"}, str(named))
    check("SSH, which is off, has no host key", not ssh_host_keys(disk, by_name["root"], sector))
    no_crash(check, "from the disk", disk, ARCHES[args.arch]["root"], args.user)
    return in_system(disk, by_name["root"], sector, "cat /etc/machine-id").strip()


def iso_test(check, args, out):
    """The ISO: started from a stick, then from a disc in an empty PC, put on
    its disk and started from there."""
    iso = os.path.abspath(args.image)
    label = subprocess.run(["blkid", "-p", "-s", "LABEL", "-o", "value", iso], capture_output=True, text=True).stdout
    check("the ISO's label, by which it finds itself", label.strip() == "OSDOS_ISO", label.strip())

    stick = ["-drive", f"if=none,id=stick,format=raw,readonly=on,file={iso}",
             "-device", "usb-storage,bus=xhci.0,drive=stick,removable=on,bootindex=0"]
    with Pc(args.arch, out, args.secure_boot, "serial.log", [*stick, *credentials(args.arch, args.user, ROOT)]) as pc:
        pc.first_frame(check, f"the app's first frame from a stick, Secure Boot {args.secure_boot}", args.timeout,
                       args.settle, f"screen-secure-boot-{args.secure_boot}.png")
        check("the system in memory over the ISO's", "root overlay" in pc.said(), " | ".join(pc.said()))
        pc.power_button(check)
    if not args.install:
        return

    firmware = "bios" if args.arch == "x86_64" else args.secure_boot
    drive = "ide-cd,bus=ide.0" if args.arch == "x86_64" else "usb-storage,bus=xhci.0"
    disc = ["-drive", f"if=none,id=disc,media=cdrom,format=raw,readonly=on,file={iso}",
            "-device", f"{drive},drive=disc,bootindex=0"]
    disk, nvme = empty_disk(out)
    with Pc(args.arch, out, firmware, "serial-install.log",
            [*disc, *nvme, *credentials(args.arch, args.user, INSTALL)], memory=2048) as pc:
        pc.first_frame(check, "the app's first frame from the disc, with 2 GB of memory", args.timeout, 0,
                       "screen-disc.png")
        installed = install(check, args, pc)
        pc.power_button(check)
    if not installed:
        return
    for what, options, tag in (("the disc still in", disc, "disc-in"), ("the disc out", [], "installed")):
        with Pc(args.arch, out, firmware, f"serial-{tag}.log",
                [*options, *nvme, *credentials(args.arch, args.user, ROOT)], memory=2048) as pc:
            pc.first_frame(check, f"the app's first frame from the disk, {what}", args.timeout, args.settle,
                           f"screen-{tag}.png")
            check(f"the disk's own system, {what}", "root ext4" in pc.said(), " | ".join(pc.said()))
            pc.power_button(check)
    machine = installed_disk(check, args, disk, set())
    check("the machine has an id", bool(re.fullmatch(r"[0-9a-f]{32}", machine)), machine)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("image")
    parser.add_argument("out")
    parser.add_argument("--secure-boot", choices=("on", "off"), default="on")
    parser.add_argument("--root-gib", type=int, default=16)
    parser.add_argument("--timeout", type=int, default=900, help="seconds to the first frame")
    parser.add_argument("--settle", type=int, default=45, help="seconds from the first frame to the screenshot")
    parser.add_argument("--install", action="store_true", help="then install it to a disk, and start that")
    parser.add_argument("--nvidia", action="store_true",
                        help="then approve NVIDIA's driver's key (Secure Boot on)")
    parser.add_argument("--bios", action="store_true", help="then start it by BIOS too (x86_64)")
    parser.add_argument("--user", default="osdos", help="the user the app runs as")
    parser.add_argument("--arch", choices=ARCHES, help="the image's architecture; else as its name says")
    args = parser.parse_args()
    if not args.arch:
        args.arch = "arm64" if "-arm64." in os.path.basename(args.image) else "x86_64"
    if args.nvidia and args.arch != "x86_64":
        parser.error("NVIDIA's driver is in the x86_64 image alone")
    if args.bios and args.arch != "x86_64":
        parser.error("BIOS is x86_64's alone")
    root_type = ARCHES[args.arch]["root"]

    failures = []

    def check(what, ok, detail=""):
        print(("PASS" if ok else "FAIL") + f": {what}" + (f" ({detail})" if detail else ""), flush=True)
        if not ok:
            failures.append(what)

    out = os.path.abspath(args.out)
    os.makedirs(out, exist_ok=True)
    vars_file = os.path.join(out, "vars.fd")
    shutil.copyfile(ARCHES[args.arch]["firmware"][args.secure_boot][1], vars_file)
    if args.image.endswith(".iso"):
        iso_test(check, args, out)
        print(f"Totals: {len(failures)} failed")
        return 1 if failures else 0

    disk = os.path.join(out, "stick.img")
    if args.image.endswith(".xz"):
        with open(disk, "wb") as f:
            subprocess.run(["xz", "-dc", args.image], stdout=f, check=True)
    else:
        shutil.copyfile(args.image, disk)
    image_bytes = os.path.getsize(disk)

    # The stick as written: the ESP, bootfs, GRUB for BIOS and the system, in
    # that order.
    parts, sector = partitions(disk)
    wanted = layout(args.arch)
    check(f"as written: {', '.join(name for name, _ in wanted)}",
          [kind for _, kind in laid_out(parts)] == [kind for _, kind in wanted],
          " ".join(p.get("name", "?") for p in parts))
    written = {p["type"].upper() + p.get("name", ""): (p["start"], p["size"]) for p in parts}
    esp = next((p for p in parts if p["type"].upper() == ESP_TYPE), None)
    if esp:
        # FAT's names are matched without case, as the firmware and shim do.
        listing = mtools("mdir", disk, esp, sector, "-/", "-b", "::").stdout.lower().split()
        loaders = [f"::/efi/boot/{name}" for name in ARCHES[args.arch]["loaders"]]
        check("the ESP has shim, GRUB and MokManager by the names shim looks for",
              all(name in listing for name in loaders) and loaders[2] + ".signed" not in listing,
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
    written_root = next((p for p in parts if p["type"].upper() == root_type), None)
    if written_root:
        keys = ssh_host_keys(disk, written_root, sector)
        check("no SSH host key in the image", not keys, " ".join(keys))
    os.truncate(disk, STICK_GIB * 1024 ** 3)

    stick = ["-drive", f"if=none,id=stick,format=raw,file={disk}",
             "-device", "usb-storage,bus=xhci.0,drive=stick,removable=on,bootindex=0"]
    with Pc(args.arch, out, args.secure_boot, "serial.log", stick) as pc:
        pc.first_frame(check, f"the app's first frame, Secure Boot {args.secure_boot}", args.timeout, args.settle,
                       f"screen-secure-boot-{args.secure_boot}.png")
        pc.power_button(check)

    # The disk as the first boot left it.
    parts, sector = partitions(disk)
    print(json.dumps(parts, indent=1))
    check("the film partition added to them, and no other", len(parts) == len(wanted) + 1, f"{len(parts)}")
    kept = all(written.get(p["type"].upper() + p.get("name", "")) == (p["start"], p["size"])
               for p in parts if p["type"].upper() != root_type and p.get("name") != "OSD-OS")
    check("the partitions before the system's as they were written", kept)
    root = next((p for p in parts if p["type"].upper() == root_type), None)
    if root:
        root_gib = root["size"] * sector / 1024 ** 3
        check(f"the system's partition grew to {args.root_gib} GiB",
              abs(root_gib - args.root_gib) < 0.01 and root["size"] * sector > image_bytes,
              f"{root_gib:.2f} GiB")
        no_crash(check, "from the stick", disk, root_type, args.user)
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
        # By its own id, not its label, which a disk's OSD/OS has too; and
        # mounted once it was made, at that start: the Movies folder is on it.
        if root:
            fstab = in_system(disk, root, sector, "cat /etc/fstab")
            check("fstab mounts the stick's own film partition",
                  f"PARTUUID={media['uuid'].lower()}  /media/OSD-OS" in fstab, fstab)
        with open(disk, "rb") as f:
            f.seek(media["start"] * sector)
            check("the film partition was mounted, with its Movies folder",
                  "Movies".encode("utf-16-le") in f.read(64 * 1024 * 1024))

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

    if args.nvidia:
        approve_nvidia(check, args, out, stick)
        no_crash(check, "with NVIDIA's driver there", disk, root_type, args.user)
    if args.bios:
        with Pc(args.arch, out, "bios", "serial-bios.log", stick) as pc:
            pc.first_frame(check, "the app's first frame, by BIOS", args.timeout, args.settle, "screen-bios.png")
            pc.power_button(check)
        no_crash(check, "from the stick, by BIOS", disk, root_type, args.user)
    if args.install:
        install_to_disk(check, args, out, stick, {p["uuid"].lower() for p in parts})

    print(f"Totals: {len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
