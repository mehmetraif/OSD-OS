#!/usr/bin/env python3
"""The PC image put on one of the PC's disks (os/pc/files/disk-install), on a
system of its own under a folder (its --root) with stand-ins for the commands
that touch disks first on PATH: lsblk says what a file says, sfdisk writes the
new partitions into it, mount links a folder in for a file system, and rsync
copies files. Nothing here touches a real disk.

  - what it lists: the PC's disks without the one it runs from, what is on
    each, and why one can't be used;
  - what it refuses: a disk that isn't the one listed by that id any more, one
    in use, the system's own, a line of anything else;
  - the question at the PC before a disk with anything on it is erased, with
    pipes for the keyboards and a pseudo-terminal for the console: the app
    stopped and nothing of its user's left, the input devices root's alone
    meanwhile, a button held for yes, and every other way for no; the app
    started again whichever it was;
  - an installation: how the disk is laid out, whatever was mounted from it
    let go of first, the system copied, and what tells it from the stick's:
    fstab and GRUB's configuration by the new partitions' ids, no machine id
    and no SSH host keys, the stick's own files as they were;
  - GRUB for BIOS put on the disk where the system has it, and its failing
    fatal only on a PC that BIOS started;
  - from the ISO, which the system runs from in memory: the disc or the stick it
    is on left alone, and what starts the disk taken from the ISO's folders;
  - the films copied where they fit and left on the stick where they don't;
  - a copy that fails or is cut short said to have, with nothing left mounted.

    pc_disk_install_test.py <os/pc>
"""
import contextlib
import fcntl
import glob
import importlib.machinery
import importlib.util
import io
import json
import os
import pwd
import re
import select
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import termios
import time
import unittest

PC = os.path.abspath(sys.argv.pop(1))
GIB = 1024 ** 3
MIB = 1024 ** 2
ESP = "11111111-1111-4111-8111-111111111111"
BOOTFS = "22222222-2222-4222-8222-222222222222"
BIOS_BOOT = "21686148-6449-6e6f-744e-656564454649"
ROOT_PART = "33333333-3333-4333-8333-333333333333"
FILMS = "44444444-4444-4444-8444-444444444444"
# osdos-media-check.service, by the film partition's id.
CHECK = ("[Unit]\nBindsTo=dev-disk-by\\x2dpartuuid-{device}.device\nAfter=dev-disk-by\\x2dpartuuid-{device}.device "
         "local-fs-pre.target\n[Service]\nExecStart=-/usr/lib/osdos/media-check /dev/disk/by-partuuid/{id}\n")

LSBLK = r'''
import json, os, sys
disks = json.load(open(os.environ["T"] + "/disks.json"))
asked = [a[5:] for a in sys.argv[1:] if a.startswith("/dev/")]
print(json.dumps({"blockdevices": [d for d in disks if not asked or d["name"] in asked]}))
'''
SFDISK = r'''
import json, os, re, sys
T = os.environ["T"]
name = sys.argv[-1][5:]
script = sys.stdin.read()
open(T + "/sfdisk", "w").write(script)
disks = json.load(open(T + "/disks.json"))
disk = next(d for d in disks if d["name"] == name)
disk["children"] = []
for number, line in enumerate(script.splitlines()[1:], 1):
    fields = dict(re.findall(r"(\w+)=([^,\s]+)", line))
    part = f"{name}p{number}" if name[-1].isdigit() else f"{name}{number}"
    disk["children"].append({"name": part, "kname": part, "type": "part", "partuuid": fields["uuid"],
                             "parttype": fields["type"], "partlabel": fields["name"], "mountpoints": [None]})
json.dump(disks, open(T + "/disks.json", "w"))
'''
MOUNT = r'''
import os, sys
T = os.environ["T"]
args = sys.argv[1:]
if "remount,bind,ro" in args:
    sys.exit(0)
what, where = args[-2:]
if what.startswith("/dev/"):
    what = T + "/fs/" + what[5:]
    os.makedirs(what, exist_ok=True)
os.rmdir(where)
os.symlink(what, where)
'''
UMOUNT = r'''
import json, os, sys
T = os.environ["T"]
where = sys.argv[-1]
if os.path.islink(where):
    os.unlink(where)
    os.mkdir(where)
else:
    disks = json.load(open(T + "/disks.json"))
    for disk in disks:
        for part in disk.get("children", []):
            part["mountpoints"] = [m for m in part["mountpoints"] if m != where]
    json.dump(disks, open(T + "/disks.json", "w"))
'''
RSYNC = r'''
import os, re, shutil, sys
T = os.environ["T"]
if os.path.exists(T + "/rsync-fails"):
    print("rsync: write failed: No space left on device (28)", file=sys.stderr)
    sys.exit(11)
args = sys.argv[1:]
skip = [re.compile("^" + re.escape(a[10:]).replace(r"\*", "[^/]+") + "$") for a in args if a.startswith("--exclude=")]
source, target = [a for a in args if not a.startswith("-")]
# Without a slash at its end, the folder itself and not what is in it.
if not source.endswith("/"):
    target = target.rstrip("/") + "/" + os.path.basename(source)
for folder, folders, files in os.walk(source):
    inside = "/" + os.path.relpath(folder, source) if folder.rstrip("/") != source.rstrip("/") else ""
    folders[:] = [f for f in folders if not any(s.match(f"{inside}/{f}") for s in skip)]
    os.makedirs(target + inside, exist_ok=True)
    for f in files:
        if not any(s.match(f"{inside}/{f}") for s in skip):
            shutil.copy2(f"{folder}/{f}", f"{target}{inside}/{f}", follow_symlinks=False)
print("\r     32,768  50%    1.00MB/s    0:00:01\r     65,536 100%    1.00MB/s    0:00:00 (xfr#2)")
'''
# Notes that it was asked, and nothing else.
QUIET = ""
EFIBOOTMGR = r'''
import sys
if len(sys.argv) == 1:
    print("BootCurrent: 0001\nTimeout: 0 seconds\nBootOrder: 0001,0004\n"
          "Boot0001* UEFI: Example Stick\tPciRoot(0x0)\nBoot0004* OSD/OS\tHD(1,GPT)")
'''


def part(name, **fields):
    return dict({"name": name, "kname": name, "type": "part", "mountpoints": [None]}, **fields)


def pc():
    """A PC started from the stick, sdb, with Windows on its NVMe disk, a
    small stick in, an empty disk and a member of a RAID."""
    return [
        {"name": "sdb", "kname": "sdb", "type": "disk", "size": 32 * GIB, "ro": False, "tran": "usb",
         "model": "Example Stick", "serial": "STICK1", "ptuuid": "aaaa", "mountpoints": [None], "children": [
             part("sdb1", fstype="vfat", label="ESP", partuuid=ESP, mountpoints=["/boot/efi"]),
             part("sdb2", fstype="vfat", label="bootfs", partuuid=BOOTFS, mountpoints=["/boot/firmware"]),
             part("sdb3", fstype="ext4", partuuid=ROOT_PART, mountpoints=["/"]),
             part("sdb4", fstype="exfat", label="OSD-OS", partuuid=FILMS, mountpoints=["/media/OSD-OS"])]},
        {"name": "nvme0n1", "kname": "nvme0n1", "type": "disk", "size": 512 * GIB, "ro": False, "tran": "nvme",
         "model": "Example  NVMe ", "serial": "NVME1", "ptuuid": "bbbb", "mountpoints": [None], "children": [
             part("nvme0n1p1", fstype="vfat"),
             part("nvme0n1p2", parttype="e3c9e316-0b5c-4db8-817d-f92df00215ae"),
             part("nvme0n1p3", fstype="ntfs", label="Films", mountpoints=["/media/usb/Films"])]},
        {"name": "sda", "kname": "sda", "type": "disk", "size": 64 * GIB, "ro": False, "tran": "sata",
         "model": None, "serial": "SATA1", "ptuuid": None, "mountpoints": [None]},
        {"name": "sdc", "kname": "sdc", "type": "disk", "size": 4 * GIB, "ro": False, "tran": "usb",
         "model": "Small", "serial": "SMALL1", "ptuuid": "cccc", "mountpoints": [None],
         "children": [part("sdc1", fstype="vfat", label="PHOTOS")]},
        {"name": "sdd", "kname": "sdd", "type": "disk", "size": 128 * GIB, "ro": False, "tran": "sata",
         "model": "Array", "serial": "RAID1", "ptuuid": "dddd", "mountpoints": [None], "children": [
             part("sdd1", fstype="linux_raid_member", children=[
                 {"name": "md0", "kname": "md0", "type": "raid1", "mountpoints": [None]}])]},
        {"name": "sde", "kname": "sde", "type": "disk", "size": 0, "ro": False, "tran": "usb", "model": "Reader",
         "mountpoints": [None]},
        {"name": "sr0", "kname": "sr0", "type": "rom", "size": GIB, "ro": False, "mountpoints": [None]},
        {"name": "zram0", "kname": "zram0", "type": "disk", "size": 4 * GIB, "ro": False, "mountpoints": ["[SWAP]"]},
    ]


class DiskInstallTest(unittest.TestCase):
    def setUp(self):
        self.t = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.t)
        self.root = self.t + "/root"
        tools = {"lsblk": LSBLK, "sfdisk": SFDISK, "mount": MOUNT, "umount": UMOUNT, "rsync": RSYNC,
                 "efibootmgr": EFIBOOTMGR}
        for name in ("wipefs", "udevadm", "mkfs.ext4", "mkfs.vfat", "fatlabel", "mkfs.exfat", "sync", "systemctl"):
            tools[name] = QUIET
        os.makedirs(self.t + "/bin")
        for name, body in tools.items():
            with open(f"{self.t}/bin/{name}", "w") as f:
                f.write(f"#!{sys.executable} -I\nimport os, sys\n"
                        "open(os.environ['T'] + '/asked', 'a').write(' '.join([os.path.basename(sys.argv[0])]"
                        " + sys.argv[1:]) + '\\n')\n" + body)
            os.chmod(f"{self.t}/bin/{name}", 0o755)
        saved = dict(os.environ)
        self.addCleanup(lambda: (os.environ.clear(), os.environ.update(saved)))
        os.environ.update(T=self.t, PATH=f"{self.t}/bin:{os.environ['PATH']}")

        for name, text in {
            "/etc/fstab": "# the image's\n"
                          f"PARTUUID={FILMS}  /media/OSD-OS  exfat  rw,nofail  0  0\n"
                          f"PARTUUID={BOOTFS}  /boot/firmware  vfat  rw,nofail  0  2\n"
                          f"PARTUUID={ESP}  /boot/efi  vfat  rw,nofail  0  2\n",
            "/etc/machine-id": "0123456789abcdef0123456789abcdef\n",
            "/etc/ssh/ssh_host_ed25519_key": "the stick's\n",
            "/etc/ssh/sshd_config": "UsePAM yes\n",
            "/etc/systemd/system/osdos-disk-layout.service":
                f"[Service]\nExecStart=/usr/lib/osdos/disk-layout 16 {FILMS}\n",
            "/etc/systemd/system/osdos-media-check.service": CHECK.format(device=FILMS.replace("-", "\\x2d"), id=FILMS),
            "/home/pi/.local/share/OSD-OS/config.json": '{"app": {}}\n',
            "/var/log/journal/0123/system.journal": "the stick's\n",
            "/var/lib/dkms/mok.key": "what signs the driver",
            "/var/lib/dkms/mok.pub": "its certificate",
            "/tmp/left": "x",
            "/media/OSD-OS/Films/A Film.mkv": "film",
            "/boot/firmware/README.txt": "bootfs\n",
            "/boot/firmware/osdos-setup.json": "{}",
            "/boot/efi/EFI/BOOT/BOOTX64.EFI": "shim",
            "/boot/efi/grub/grub.cfg": f"linux /osdos-pc/a/vmlinuz root=PARTUUID={ROOT_PART} rw quiet\n"
                                       f"linux /osdos-pc/b/vmlinuz root=PARTUUID={ROOT_PART.upper()} rw quiet\n",
        }.items():
            os.makedirs(os.path.dirname(self.root + name), exist_ok=True)
            with open(self.root + name, "w") as f:
                f.write(text)
        os.makedirs(self.root + "/sys/firmware/efi/efivars")
        # As on x86_64.
        os.makedirs(self.root + "/usr/lib/osdos/bios")
        for name in ("boot.img", "core.img"):
            with open(f"{self.root}/usr/lib/osdos/bios/{name}", "w") as f:
                f.write(name)
        os.makedirs(self.root + "/usr/lib/grub/i386-pc")
        shutil.copy2(self.t + "/bin/sync", self.root + "/usr/lib/grub/i386-pc/grub-bios-setup")
        os.makedirs(self.root + "/dev")
        for name in ("nvme0n1", "sda"):
            with open(f"{self.root}/dev/{name}", "wb") as f:
                f.write(b"\xee" * 512)
        self.disks(pc())

        loader = importlib.machinery.SourceFileLoader("disk_install", PC + "/files/disk-install")
        self.tool = importlib.util.module_from_spec(importlib.util.spec_from_loader("disk_install", loader))
        loader.exec_module(self.tool)
        # What the stand-in file systems hold, whatever the test's own does.
        self.used = {"/": 6 * GIB, "/media/OSD-OS": 10 * GIB}
        self.free = 100 * GIB
        self.tool.used_bytes = lambda where: self.used[where]
        self.tool.free_bytes = lambda where: self.free
        # The question at the PC, answered with yes; its own tests ask it.
        self.ask_here = self.tool.asked_here
        self.asked_about = []
        self.tool.asked_here = lambda disk: self.asked_about.append((disk["name"], disk["holds"])) or True

    def disks(self, disks):
        with open(self.t + "/disks.json", "w") as f:
            json.dump(disks, f)

    def call(self, what, line=""):
        argv, stdin, sys.argv, sys.stdin = sys.argv, sys.stdin, ["disk-install", what, "--root", self.root], \
            io.StringIO(line)
        out = io.StringIO()
        try:
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
                self.code = self.tool.main()
        finally:
            sys.argv, sys.stdin = argv, stdin
        return out.getvalue()

    def listed(self):
        answer = self.call("request", "list\n")
        self.assertTrue(answer.startswith("ok "), answer)
        self.assertEqual(answer.count("\n"), 1)
        return {d["name"]: d for d in json.loads(answer[3:])["disks"]}

    def install(self, name):
        self.assertEqual(self.call("request", f"install {name} {self.listed()[name]['id']}\n"), "ok\n")
        self.call("run")
        return self.status()

    def status(self):
        return json.loads(self.read("/run/osdos-disk/status"))

    def read(self, name, where=None):
        with open((where or self.root) + name) as f:
            return f.read()

    def asked(self, start=""):
        try:
            with open(self.t + "/asked") as f:
                return [line for line in f.read().splitlines() if line.startswith(start)]
        except FileNotFoundError:
            return []

    def test_list(self):
        disks = self.listed()
        self.assertEqual(sorted(disks), ["nvme0n1", "sda", "sdc", "sdd"])
        self.assertEqual({n: d["why"] for n, d in disks.items()},
                         {"nvme0n1": "", "sda": "", "sdc": "Too small: OSD/OS needs 10 GB", "sdd": "In use"})
        self.assertEqual({n: d["holds"] for n, d in disks.items()},
                         {"nvme0n1": "Windows", "sda": "Empty", "sdc": "PHOTOS", "sdd": "Files"})
        self.assertEqual([disks["nvme0n1"][k] for k in ("model", "bus", "size")], ["Example NVMe", "NVMe", 512 * GIB])
        self.assertEqual(disks["sda"]["model"], "Disk")
        self.assertEqual(len({d["id"] for d in disks.values()}), 4)

    def test_holds(self):
        disks = pc()
        disks[2]["children"] = [part("sda1", fstype="vfat", label="bootfs"), part("sda2", fstype="ext4"),
                                part("sda3", fstype="exfat", label="OSD-OS")]
        disks[3]["children"] = [part("sdc1", fstype="apfs")]
        disks[4]["children"] = [part("sdd1", fstype="crypto_LUKS")]
        self.disks(disks)
        listed = self.listed()
        self.assertEqual([listed[n]["holds"] for n in ("sda", "sdc", "sdd")], ["OSD/OS", "macOS", "Linux"])

    def test_own_disk_unknown(self):
        disks = pc()
        disks[0]["children"][2]["mountpoints"] = [None]
        self.disks(disks)
        self.assertEqual(self.call("request", "list\n"), "The system's own disk wasn't found\n")

    def test_refuses(self):
        listed = self.listed()
        stick = self.tool.disk_id(pc()[0])
        for line, answer in {
            f"install sdb {stick}": "The disk has changed since: choose it again",
            f"install sda {listed['nvme0n1']['id']}": "The disk has changed since: choose it again",
            f"install sdc {listed['sdc']['id']}": "Too small: OSD/OS needs 10 GB",
            f"install sdd {listed['sdd']['id']}": "In use",
            f"install ../sda {listed['sda']['id']}": "No such disk",
            "install sda": "nothing this does",
            "erase sda": "nothing this does",
            "": "nothing this does",
        }.items():
            self.assertEqual(self.call("request", line + "\n"), answer + "\n", line)
        # Another disk in its place since it was listed.
        disks = pc()
        disks[2]["serial"] = "SATA2"
        self.disks(disks)
        self.assertEqual(self.call("request", f"install sda {listed['sda']['id']}\n"),
                         "The disk has changed since: choose it again\n")
        self.assertEqual(self.asked("systemctl start"), [])
        self.assertEqual(self.asked("wipefs") + self.asked("sfdisk") + self.asked("mkfs"), [])

    def test_one_at_a_time(self):
        with open(self.t + "/bin/systemctl", "a") as f:
            f.write("print('activating' if 'show' in sys.argv else '')\n")
        self.assertEqual(self.call("request", f"install sda {self.listed()['sda']['id']}\n"),
                         "OSD/OS is being installed already\n")
        self.assertEqual(self.asked("systemctl start"), [])

    def test_changed_before_it_starts(self):
        listed = self.listed()
        self.call("request", f"install sda {listed['sda']['id']}\n")
        self.assertEqual(self.asked("systemctl start"), ["systemctl start --no-block osdos-disk-install.service"])
        disks = pc()
        disks[2]["serial"] = "SATA2"
        self.disks(disks)
        self.call("run")
        self.assertEqual((self.status()["state"], self.status()["why"]),
                         ("failed", "The disk has changed since: choose it again"))
        self.assertEqual(self.asked("wipefs") + self.asked("sfdisk") + self.asked("mkfs"), [])

    def test_installs(self):
        fstab, grub = self.read("/etc/fstab"), self.read("/boot/efi/grub/grub.cfg")
        done = self.install("nvme0n1")
        self.assertEqual((done["state"], done["percent"], done["films"], done["why"]), ("done", 100, "copied", ""))
        self.assertEqual(self.code, 0)

        # A drive of the disk's let go of, then the disk laid out, the system's
        # share doubled on one this large.
        asked = self.asked()
        self.assertLess(asked.index("umount /media/usb/Films"), next(i for i, a in enumerate(asked)
                                                                     if a.startswith("wipefs")))
        self.assertTrue(all("nvme0n1" in a for a in self.asked("wipefs") + self.asked("sfdisk") + self.asked("mkfs")))
        lines = self.read("/sfdisk", self.t).splitlines()
        self.assertEqual(lines[0], "label: gpt")
        self.assertEqual([re.search(r"size=(\d+)MiB|$", line).group(1) for line in lines[1:]],
                         ["1024", "64", "1", "32768", None])
        self.assertIn("type=" + BIOS_BOOT, lines[3])
        ids = [re.search(r"uuid=([^,]+)", line).group(1) for line in lines[1:]]
        self.assertEqual(len(set(ids) | {ESP, BOOTFS, ROOT_PART, FILMS}), 9)
        del ids[2]

        esp, bootfs, system, films = (f"{self.t}/fs/nvme0n1p{n}" for n in (1, 2, 4, 5))
        self.assertEqual(self.read("/etc/fstab", system),
                         "# the image's\n"
                         f"PARTUUID={ids[3]}  /media/OSD-OS  exfat  rw,nofail  0  0\n"
                         f"PARTUUID={ids[1]}  /boot/firmware  vfat  rw,nofail  0  2\n"
                         f"PARTUUID={ids[0]}  /boot/efi  vfat  rw,nofail  0  2\n")
        # Checked before it is mounted by the same id, the stick's left alone.
        self.assertEqual(self.read("/etc/systemd/system/osdos-media-check.service", system),
                         CHECK.format(device=ids[3].replace("-", "\\x2d"), id=ids[3]))
        self.assertEqual(self.read("/grub/grub.cfg", esp),
                         f"linux /osdos-pc/a/vmlinuz root=PARTUUID={ids[2]} rw quiet\n"
                         f"linux /osdos-pc/b/vmlinuz root=PARTUUID={ids[2]} rw quiet\n")
        self.assertEqual(self.read("/EFI/BOOT/BOOTX64.EFI", esp), "shim")
        self.assertEqual(self.read("/etc/machine-id", system), "")
        self.assertEqual(os.listdir(system + "/etc/ssh"), ["sshd_config"])
        self.assertEqual(self.read("/home/pi/.local/share/OSD-OS/config.json", system), '{"app": {}}\n')
        for name in ("/var/log/journal/0123", "/tmp/left"):
            self.assertFalse(os.path.exists(system + name), name)
        for name in ("installed-to-disk", "disk-layout"):
            self.assertTrue(os.path.exists(f"{system}/var/lib/osdos/{name}"), name)
        self.assertEqual(self.read("/README.txt", bootfs), "bootfs\n")
        self.assertFalse(os.path.exists(bootfs + "/osdos-setup.json"))
        self.assertEqual(self.read("/Films/A Film.mkv", films), "film")

        # GRUB for BIOS beside UEFI's, which started this PC.
        self.assertEqual(sorted(os.listdir(esp + "/grub")), ["grub.cfg", "i386-pc", "osdos-installed"])
        self.assertEqual(sorted(os.listdir(esp + "/grub/i386-pc")), ["boot.img", "core.img"])
        self.assertEqual(self.asked("grub-bios-setup"),
                         [f"grub-bios-setup --directory {self.root}/run/osdos-disk/esp/grub/i386-pc /dev/nvme0n1"])
        self.assertEqual(self.first_sector("nvme0n1"), b"\xee" * 512)

        # The entry from before gone, the new one made.
        self.assertIn("efibootmgr --quiet --delete-bootnum --bootnum 0004", self.asked())
        create = self.asked("efibootmgr --quiet --create")
        self.assertEqual(len(create), 1)
        self.assertIn("--disk /dev/nvme0n1 --part 1 --label OSD/OS --loader \\EFI\\BOOT\\BOOT", create[0])

        # What signs NVIDIA's driver is the disk's now, and the stick's no more.
        self.assertEqual(self.read("/var/lib/dkms/mok.key", system), "what signs the driver")
        self.assertEqual(os.listdir(self.root + "/var/lib/dkms"), ["mok.pub"])

        # The stick as it was, and nothing left mounted.
        self.assertEqual((self.read("/etc/fstab"), self.read("/boot/efi/grub/grub.cfg")), (fstab, grub))
        self.assertTrue(self.read("/etc/ssh/ssh_host_ed25519_key"))
        self.assertFalse(os.path.exists(self.root + "/var/lib/osdos/installed-to-disk"))
        self.nothing_mounted()

    # ── The question at the PC, before a disk with anything on it is erased ──
    def test_asks_first(self):
        """Not for a disk that is blank; for any other, and again whether it is
        still the same disk afterwards."""
        self.assertEqual(self.install("nvme0n1")["state"], "done")
        self.assertEqual(self.asked_about, [("nvme0n1", "Windows")])
        # No partition, yet something: in its first sectors, or its last.
        for start in (0, 20 * MIB - 512):
            self.asked_about = []
            self.disks(pc())
            with open(self.root + "/dev/sda", "wb") as f:
                f.truncate(20 * MIB)
                f.seek(start)
                f.write(b"\x01")
            self.assertEqual(self.install("sda")["state"], "done")
            self.assertEqual(self.asked_about, [("sda", "no partitions, but it isn't blank")])
        self.asked_about = []
        self.disks(pc())
        with open(self.root + "/dev/sda", "wb") as f:
            f.truncate(20 * MIB)
        self.assertEqual(self.install("sda")["state"], "done")
        self.assertEqual(self.asked_about, [])

    def test_another_disk_while_asked(self):
        def answer(disk):
            disks = pc()
            disks[1]["serial"] = "ANOTHER"
            self.disks(disks)
            return True
        self.tool.asked_here = answer
        self.assertEqual(self.install("nvme0n1")["why"], "The disk has changed since: choose it again")
        self.nothing_erased()

    def nothing_erased(self):
        self.assertEqual(self.asked("wipefs") + self.asked("sfdisk") + self.asked("mkfs"), [])
        self.assertEqual(self.first_sector("nvme0n1"), b"\xee" * 512)

    def input_device(self, number, where="pci0000:00", keys="10000 0 0 0"):
        """A keyboard's node, a pipe here, and what /sys says of it."""
        node = f"{self.root}/dev/input/event{number}"
        device = f"{self.root}/sys/devices/{where}/input/input{number}/event{number}"
        os.makedirs(os.path.dirname(node), exist_ok=True)
        os.makedirs(device + "/device/capabilities")
        with open(device + "/device/capabilities/key", "w") as f:
            f.write(keys + "\n")
        os.makedirs(self.root + "/sys/class/input", exist_ok=True)
        os.symlink(device, f"{self.root}/sys/class/input/event{number}")
        os.mkfifo(node)
        os.chmod(node, 0o660)
        end = os.open(node, os.O_RDWR | os.O_NONBLOCK)
        self.addCleanup(os.close, end)
        return end

    def ask(self, *presses):
        """The question with a button pressed: (after seconds, device, code,
        value), and what the console showed."""
        self.tool.asked_here = self.ask_here
        self.tool.HOLD_SECONDS, self.tool.WAIT_SECONDS, self.tool.SETTLE_SECONDS = 0.5, 2, 0.3
        user = pwd.getpwuid(os.getuid()).pw_name
        with open(self.t + "/bin/systemctl", "a") as f:
            f.write(f"print({user!r} if '--property=User' in sys.argv else '')\n")
        screen, tty = os.openpty()
        fcntl.ioctl(screen, termios.TIOCSWINSZ, struct.pack("HHHH", 30, 80, 0, 0))
        os.symlink(os.ttyname(tty), self.root + "/dev/tty1")
        # A program of the app's user's that outlived the app.
        other = subprocess.Popen(["sleep", "60"])
        self.addCleanup(other.kill)
        os.makedirs(self.root + "/proc")
        os.symlink(f"/proc/{other.pid}", f"{self.root}/proc/{other.pid}")
        shown = []
        nodes = sorted(glob.glob(self.root + "/dev/input/event*"))
        held = self.tool.held

        def press(inputs, draw):
            # Nobody else's to write to, nobody else's left.
            self.assertEqual([os.stat(n).st_mode & 0o777 for n in nodes], [0o600] * len(nodes))
            self.assertEqual(other.wait(5), -signal.SIGKILL)
            began = time.monotonic()
            left = list(presses)

            def step(*state):
                while left and time.monotonic() - began >= left[0][0]:
                    _, device, code, value = left.pop(0)
                    os.write(device, struct.pack("llHHi", 0, 0, 1, code, value) + bytes(24))
                draw(*state)
                shown.append(os.read(screen, 65536).decode() if select.select([screen], [], [], 0)[0] else "")
            return held(inputs, step)
        self.tool.held = press
        start_app, modes = self.tool.start_app, []

        def over():
            modes.extend(os.stat(n).st_mode & 0o777 for n in nodes)
            start_app()
            # What the stand-in for rsync would take for the system's files.
            for name in ("/dev/input", "/proc", "/sys/class", "/sys/devices"):
                shutil.rmtree(self.root + name)
            os.unlink(self.root + "/dev/tty1")
        self.tool.start_app = over
        try:
            self.install("nvme0n1")
        finally:
            os.close(screen)
            os.close(tty)
        self.assertEqual(modes, [0o660] * len(nodes))
        # The app stopped for it and started again, once.
        calls = [a for a in self.asked("systemctl") if "osdos.service" in a and "show" not in a]
        self.assertEqual(calls, ["systemctl stop osdos.service osdos-terminal.service",
                                 "systemctl reset-failed osdos.service", "systemctl start --no-block osdos.service"])
        self.assertFalse(os.path.exists(self.root + "/run/osdos-disk/app-stopped"))
        self.screen = "".join(shown)
        return self.status()

    def not_erased(self, *presses):
        done = self.ask(*presses)
        self.assertEqual((done["state"], done["why"]), ("failed", "Nothing was erased: no button was held for it"))
        self.nothing_erased()

    def test_held(self):
        self.input_device(1)
        pad = self.input_device(2)
        done = self.ask((0.5, pad, 0x130, 1))
        self.assertEqual((done["state"], done["why"]), ("done", ""))
        for words in ("Erase this disk?", "Example NVMe, 550 GB (NVMe)", "On it now: Windows",
                      "Hold any button for 0.5 seconds", "Keep holding..."):
            self.assertIn(words, self.screen)

    def test_let_go(self):
        keyboard = self.input_device(1)
        self.not_erased((0.5, keyboard, 28, 1), (0.7, keyboard, 28, 0))

    def test_no_answer(self):
        self.input_device(1)
        self.not_erased()

    def test_held_since_before(self):
        """The select that led here, still down, and its repeats; and the
        power button."""
        keyboard, power = self.input_device(1), self.input_device(2)
        self.not_erased((0, keyboard, 28, 1), (0.5, keyboard, 28, 2), (0.9, keyboard, 28, 2), (0.9, power, 116, 1))

    def test_a_programs_keyboard(self):
        """One a program made, and a device without a button, aren't read."""
        made = self.input_device(1, where="virtual")
        self.input_device(2, keys="0")
        self.not_erased((0.5, made, 28, 1))

    def test_cut_short_while_asked(self):
        os.makedirs(self.root + "/run/osdos-disk")
        self.call("ended")
        self.assertEqual(self.asked("systemctl start"), [])
        with open(self.root + "/run/osdos-disk/app-stopped", "w"):
            pass
        for _ in range(2):
            self.call("ended")
        self.assertEqual(self.asked("systemctl start"), ["systemctl start --no-block osdos.service"])

    def test_console(self):
        """What a drive is called can't draw on the console."""
        disks = pc()
        disks[1]["model"] = "NVMe \x1b[2Jé" + "x" * 200
        self.disks(disks)
        self.input_device(1)
        self.not_erased()
        line = re.search(r"\x1b\[\d+;9H(NVMe [^\x1b]*)", self.screen).group(1)
        self.assertEqual(line, "NVMe ?[2J?" + "x" * 54)

    def first_sector(self, name):
        with open(f"{self.root}/dev/{name}", "rb") as f:
            return f.read()

    def test_no_bios(self):
        """arm64, which has no BIOS and no GRUB for one."""
        shutil.rmtree(self.root + "/usr/lib/osdos/bios")
        shutil.rmtree(self.root + "/usr/lib/grub")
        self.assertEqual(self.install("nvme0n1")["state"], "done")
        lines = self.read("/sfdisk", self.t).splitlines()
        self.assertEqual([re.search(r"name=(.*)", line).group(1) for line in lines[1:]],
                         ["esp", "bootfs", "root", "OSD-OS"])
        self.assertEqual(sorted(os.listdir(self.t + "/fs/nvme0n1p1/grub")), ["grub.cfg", "osdos-installed"])

    def test_started_by_bios(self):
        os.rmdir(self.root + "/sys/firmware/efi/efivars")
        self.assertEqual(self.install("sda")["state"], "done")
        self.assertEqual(self.asked("efibootmgr"), [])
        self.assertEqual(len(self.asked("grub-bios-setup")), 1)
        # Its first partition entry marked as the one to start, for BIOSes
        # that ask for one.
        self.assertEqual(self.first_sector("sda"), b"\xee" * 446 + b"\x80" + b"\xee" * 65)
        self.nothing_mounted()

    def test_bios_loader_fails(self):
        with open(self.root + "/usr/lib/grub/i386-pc/grub-bios-setup", "a") as f:
            f.write("sys.exit(1)\n")
        # By UEFI the disk starts all the same.
        self.assertEqual(self.install("sda")["state"], "done")
        os.rmdir(self.root + "/sys/firmware/efi/efivars")
        done = self.install("sda")
        self.assertEqual((done["state"], done["why"]), ("failed", "grub-bios-setup failed"))
        self.nothing_mounted()

    def iso(self, kind):
        """The PC started from the ISO, in a disc drive or written to a stick."""
        disks = pc()
        if kind == "rom":
            del disks[0]
            next(d for d in disks if d["type"] == "rom")["mountpoints"] = ["/run/osdos-iso"]
        else:
            disks[0]["children"] = [part("sdb1", fstype="iso9660", label="OSDOS_ISO", mountpoints=["/run/osdos-iso"]),
                                    part("sdb2", fstype="vfat", label="ESP")]
        self.disks(disks)
        shutil.rmtree(self.root + "/boot")
        shutil.rmtree(self.root + "/media")
        for name, text in {
            "/EFI/BOOT/BOOTX64.EFI": "shim",
            "/osdos-pc/a/vmlinuz": "kernel",
            "/grub/grub.cfg": "linux /osdos-pc/a/vmlinuz root=fstab ro quiet\n",
            "/osdos/system.squashfs": "the system",
            "/osdos/system.size": f"{4 * GIB}\n",
            "/osdos/grub/grub.cfg": f"linux /osdos-pc/a/vmlinuz root=PARTUUID={ROOT_PART} rw quiet\n",
            "/osdos/bootfs/README.txt": "bootfs\n",
        }.items():
            os.makedirs(os.path.dirname(f"{self.root}/run/osdos-iso{name}"), exist_ok=True)
            with open(f"{self.root}/run/osdos-iso{name}", "w") as f:
                f.write(text)
        # What was written since it started, in memory.
        self.used = {"/": GIB}

    def test_from_the_iso(self):
        self.iso("rom")
        self.assertEqual(sorted(self.listed()), ["nvme0n1", "sda", "sdc", "sdd"])
        # 4 GB on the ISO and 1 GB since.
        self.assertEqual(self.listed()["sdc"]["why"], "Too small: OSD/OS needs 9 GB")
        done = self.install("sda")
        self.assertEqual((done["state"], done["films"], done["why"]), ("done", "none", ""))
        lines = self.read("/sfdisk", self.t).splitlines()
        ids = [re.search(r"uuid=([^,]+)", line).group(1) for line in lines[1:]]
        esp, bootfs, system = (f"{self.t}/fs/sda{n}" for n in (1, 2, 4))
        self.assertEqual(self.read("/grub/grub.cfg", esp), f"linux /osdos-pc/a/vmlinuz root=PARTUUID={ids[3]} rw quiet\n")
        self.assertEqual(sorted(os.listdir(esp)), ["EFI", "grub", "osdos-pc"])
        self.assertEqual(self.read("/osdos-pc/a/vmlinuz", esp), "kernel")
        self.assertEqual(self.read("/README.txt", bootfs), "bootfs\n")
        self.assertIn(f"PARTUUID={ids[0]}  /boot/efi", self.read("/etc/fstab", system))
        self.assertIn(f"PARTUUID={ids[4]}  /media/OSD-OS", self.read("/etc/fstab", system))
        self.nothing_mounted()

    def test_from_the_iso_on_a_stick(self):
        self.iso("stick")
        self.assertEqual(sorted(self.listed()), ["nvme0n1", "sda", "sdc", "sdd"])
        self.assertEqual(self.install("nvme0n1")["state"], "done")

    def nothing_mounted(self):
        work = self.root + "/run/osdos-disk"
        self.assertEqual([n for n in os.listdir(work) if os.path.islink(f"{work}/{n}")], [])

    def test_films_that_dont_fit(self):
        self.free = 5 * GIB
        self.assertEqual(self.install("sda")["films"], "left")
        self.assertEqual(os.listdir(self.t + "/fs/sda5"), [])
        # A disk of this size keeps the stick's share for the system.
        self.assertIn("size=16384MiB", self.read("/sfdisk", self.t))

    def test_no_room_for_films(self):
        disks = pc()
        disks[2]["size"] = 18 * GIB
        self.disks(disks)
        done = self.install("sda")
        self.assertEqual((done["state"], done["films"]), ("done", "left"))
        lines = self.read("/sfdisk", self.t).splitlines()
        self.assertEqual(len(lines), 5)
        self.assertNotIn("size=", lines[4])
        self.assertNotIn("OSD-OS", self.read("/etc/fstab", self.t + "/fs/sda4"))

    def test_copy_fails(self):
        open(self.t + "/rsync-fails", "w").close()
        done = self.install("sda")
        self.assertEqual((done["state"], done["why"], self.code), ("failed", "The disk is full", 1))
        self.assertEqual(self.asked("efibootmgr"), [])
        self.nothing_mounted()

    def test_cut_short(self):
        self.call("request", f"install sda {self.listed()['sda']['id']}\n")
        self.assertEqual(self.status()["state"], "running")
        self.call("ended")
        self.assertEqual((self.status()["state"], self.status()["why"]),
                         ("failed", "The installation was cut short"))
        # One that has ended keeps its word.
        self.install("sda")
        self.call("ended")
        self.assertEqual(self.status()["state"], "done")


if __name__ == "__main__":
    unittest.main()
