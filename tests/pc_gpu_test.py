#!/usr/bin/env python3
"""The driver of a PC's NVIDIA card (os/pc/files/gpu), on a system of its own
under a folder (its --root), with stand-ins for modprobe, mokutil, openssl and
the kernel's sign-file first on PATH.

  - which driver a PC gets: none loaded and Mesa alone without an NVIDIA card,
    nouveau for a laptop's second one, NVIDIA's where the screen is on one,
    and nouveau where that is off, not approved for Secure Boot, not built for
    the kernel or refuses the card;
  - the way back: a start on which the app never drew has the next one use
    nouveau, until NVIDIA's is turned on again;
  - the approval: a key of the system's own, made once and readable by root
    alone, the modules signed with it once however often it is asked, the PC
    asked to take it with the password that is answered.

    pc_gpu_test.py <os/pc>
"""
import contextlib
import importlib.machinery
import importlib.util
import io
import json
import lzma
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

PC = os.path.abspath(sys.argv.pop(1))
KERNEL = os.uname().release
MAGIC = b"~Module signature appended~\n"

# modprobe: nvidia-drm loads onto a card where "takes" is there.
MODPROBE = r'''
if sys.argv[1:] == ["nvidia-drm"]:
    if not os.path.exists(T + "/takes"):
        print("modprobe: ERROR: could not insert 'nvidia_current': No such device", file=sys.stderr)
        sys.exit(1)
    card = R + "/sys/class/drm/card1/device"
    os.makedirs(card)
    os.makedirs(R + "/sys/bus/pci/drivers/nvidia", exist_ok=True)
    os.symlink(R + "/sys/bus/pci/drivers/nvidia", card + "/driver")
'''
MOKUTIL = r'''
if sys.argv[1] == "--test-key":
    known = os.path.exists(T + "/enrolled")
    print(sys.argv[2] + (" is already enrolled" if known else " is not enrolled"))
    sys.exit(1 if known else 0)
open(T + "/import", "w").write(sys.stdin.read())
sys.exit(1 if os.path.exists(T + "/refuses") else 0)
'''
OPENSSL = r'''
args = sys.argv[1:]
for name, what in (("-keyout", "key"), ("-out", "cert")):
    with open(args[args.index(name) + 1], "wb") as f:
        f.write(what.encode())
        # The id of a key for modules alone, in DER, where it was asked for.
        if what == "cert" and "1.3.6.1.4.1.2312.16.1.2" in args[args.index("-addext") + 1].split(","):
            f.write(bytes.fromhex("060a2b060104019208100102"))
'''
SIGN_FILE = r'''
import struct
import subprocess
assert open(sys.argv[2]).read() == "key"
assert open(sys.argv[3], "rb").read() == b"cert" + bytes.fromhex("060a2b060104019208100102")
with open(sys.argv[4], "ab") as f:
    f.write(b"SIG" + bytes(8) + struct.pack(">I", 3) + b"~Module signature appended~\n")
'''


class GpuTest(unittest.TestCase):
    def setUp(self):
        self.t = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.t)
        self.root = self.t + "/root"
        os.makedirs(self.t + "/bin")
        self.modules = f"{self.root}/lib/modules/{KERNEL}"
        os.makedirs(self.modules + "/build/scripts")
        for file, body in {"bin/modprobe": MODPROBE, "bin/mokutil": MOKUTIL, "bin/openssl": OPENSSL,
                           f"root/lib/modules/{KERNEL}/build/scripts/sign-file": SIGN_FILE}.items():
            with open(f"{self.t}/{file}", "w") as f:
                f.write(f"#!{sys.executable} -I\nimport os, sys\nT = {self.t!r}\nR = {self.root!r}\n"
                        "open(T + '/asked', 'a').write(' '.join([os.path.basename(sys.argv[0])] + sys.argv[1:])"
                        " + '\\n')\n" + body)
            os.chmod(f"{self.t}/{file}", 0o755)
        saved = dict(os.environ)
        self.addCleanup(lambda: (os.environ.clear(), os.environ.update(saved)))
        os.environ["PATH"] = f"{self.t}/bin:{os.environ['PATH']}"
        # The driver's modules as the image has them, packed and unsigned.
        os.makedirs(self.modules + "/updates/dkms")
        for name in ("nvidia-current", "nvidia-current-drm"):
            with open(f"{self.modules}/updates/dkms/{name}.ko.xz", "wb") as f:
                f.write(lzma.compress(name.encode()))
        self.secure_boot(False)

    def write(self, name, content):
        os.makedirs(os.path.dirname(self.root + name), exist_ok=True)
        with open(self.root + name, "wb") as f:
            f.write(content)

    def secure_boot(self, on):
        self.write("/sys/firmware/efi/efivars/SecureBoot-8be4df61-93ca-11d2-aa0d-00e098032b8c",
                   bytes([6, 0, 0, 0, int(on)]))

    def card(self, slot, vendor, device, screen, kind="0x030000"):
        for name, value in (("vendor", vendor), ("device", device), ("class", kind), ("boot_vga", str(int(screen)))):
            self.write(f"/sys/bus/pci/devices/0000:{slot}.0/{name}", value.encode() + b"\n")

    def touch(self, name):
        open(f"{self.t}/{name}", "w").close()

    def call(self, what, line="", files=()):
        loader = importlib.machinery.SourceFileLoader("gpu", PC + "/files/gpu")
        tool = importlib.util.module_from_spec(importlib.util.spec_from_loader("gpu", loader))
        loader.exec_module(tool)
        argv, stdin = sys.argv, sys.stdin
        sys.argv, sys.stdin = ["gpu", "--root", self.root, what, *files], io.StringIO(line)
        out = io.StringIO()
        try:
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(tool.main(), 0)
        finally:
            sys.argv, sys.stdin = argv, stdin
        return out.getvalue()

    def boot(self):
        """A start: nothing in /run, no driver on a card, what it came to."""
        shutil.rmtree(self.root + "/run", ignore_errors=True)
        shutil.rmtree(self.root + "/sys/class/drm", ignore_errors=True)
        with contextlib.suppress(FileNotFoundError):
            os.unlink(self.t + "/asked")
        self.call("boot")
        with open(self.root + "/run/osdos-gpu/env") as f:
            self.env = dict(line.rstrip("\n").split("=", 1) for line in f)
        with open(self.root + "/run/osdos-gpu/status") as f:
            status = json.load(f)
        self.assertEqual("nvidia" in self.env["__EGL_VENDOR_LIBRARY_FILENAMES"], status["driver"] == "nvidia")
        return status["driver"], status["state"]

    def drawn(self):
        self.write("/run/osdos/ready", b"")
        self.call("ready")

    def asked(self, start):
        try:
            with open(self.t + "/asked") as f:
                return [line.rstrip("\n") for line in f if line.startswith(start)]
        except FileNotFoundError:
            return []

    def test_no_nvidia_card(self):
        self.card("00:02", "0x8086", "0x46a6", True)
        # Its sound, and NVIDIA's network card, are no display.
        self.card("01:00", "0x10de", "0x1234", False, "0x020000")
        self.assertEqual(self.boot(), ("", ""))
        self.assertEqual(self.asked("modprobe"), [])
        self.assertIn("50_mesa.json", self.env["__EGL_VENDOR_LIBRARY_FILENAMES"])

    def test_second_card(self):
        self.card("00:02", "0x8086", "0x46a6", True)
        self.card("01:00", "0x10de", "0x2504", False)
        self.assertEqual(self.boot(), ("", ""))
        self.assertEqual(self.asked("modprobe"), ["modprobe nouveau"])

    def test_nvidia(self):
        self.touch("takes")
        self.card("00:02", "0x8086", "0x46a6", False)
        self.card("01:00", "0x10de", "0x2504", True)
        screen = "/sys/bus/platform/drivers/simple-framebuffer/"
        self.write(screen + "simple-framebuffer.0", b"")
        for start in range(2):
            self.assertEqual(self.boot(), ("nvidia", "nvidia"), start)
            self.drawn()
        self.assertEqual(self.asked("modprobe"), ["modprobe nvidia-drm"])
        self.assertEqual(self.env["GBM_BACKEND"], "nvidia-drm")
        with open(self.root + screen + "unbind") as f:
            self.assertEqual(f.read(), "simple-framebuffer.0")

    def test_card_it_doesnt_take(self):
        self.card("01:00", "0x10de", "0x0a65", True)
        for start in range(2):
            self.assertEqual(self.boot(), ("nouveau", "unsupported"), start)
        self.assertEqual(self.asked("modprobe")[-1], "modprobe nouveau")

    def test_not_built_for_the_kernel(self):
        self.touch("takes")
        self.card("01:00", "0x10de", "0x2504", True)
        shutil.rmtree(self.modules + "/updates")
        self.assertEqual(self.boot(), ("nouveau", "unsupported"))
        self.assertEqual(self.asked("modprobe"), ["modprobe nouveau"])

    def test_never_drew(self):
        self.touch("takes")
        self.card("01:00", "0x10de", "0x2504", True)
        self.assertEqual(self.boot(), ("nvidia", "nvidia"))
        # Asked before the app has drawn: nothing learnt yet.
        self.call("ready")
        for start in range(2):
            self.assertEqual(self.boot(), ("nouveau", "failed"), start)
            self.drawn()
        self.assertEqual(self.call("request", "on\n"), "ok\n")
        self.assertEqual(self.boot(), ("nvidia", "nvidia"))

    def test_off_and_on(self):
        self.touch("takes")
        self.card("01:00", "0x10de", "0x2504", True)
        self.assertEqual(self.boot(), ("nvidia", "nvidia"))
        self.drawn()
        self.assertEqual(self.call("request", "off\n"), "ok\n")
        self.assertEqual(self.boot(), ("nouveau", "off"))
        self.assertEqual(self.asked("modprobe"), ["modprobe nouveau"])
        self.assertEqual(self.call("request", "on\n"), "ok\n")
        self.assertEqual(self.boot(), ("nvidia", "nvidia"))

    def test_nothing_else(self):
        for line in ("", "\n", "approve now\n", "load nvidia\n"):
            self.assertEqual(self.call("request", line), "nothing this does\n")
        self.assertFalse(os.path.exists(self.root + "/var/lib/osdos/nvidia.json"))

    def test_approval(self):
        self.touch("takes")
        self.secure_boot(True)
        self.card("01:00", "0x10de", "0x2504", True)
        self.assertEqual(self.boot(), ("nouveau", "approval"))
        self.assertEqual(self.asked("modprobe"), ["modprobe nouveau"])
        # Asked twice (the blue screen left alone): one key, one signature, a
        # password each.
        for _ in range(2):
            answer = self.call("request", "approve\n")
            self.assertRegex(answer, r"^ok \d{8}\n$")
            with open(self.t + "/import") as f:
                self.assertEqual(f.read(), 2 * answer[3:])
        self.assertEqual(len(self.asked("openssl")), 1)
        self.assertEqual(os.stat(self.root + "/var/lib/dkms/mok.key").st_mode & 0o777, 0o600)
        for name in ("nvidia-current", "nvidia-current-drm"):
            with lzma.open(f"{self.modules}/updates/dkms/{name}.ko.xz") as f:
                self.assertEqual(f.read(), name.encode() + b"SIG" + bytes(8) + struct.pack(">I", 3) + MAGIC)
        self.assertEqual(sorted(os.listdir(self.modules + "/updates/dkms")),
                         ["nvidia-current-drm.ko.xz", "nvidia-current.ko.xz"])
        self.assertEqual(self.boot(), ("nouveau", "approval"))
        self.touch("enrolled")
        self.assertEqual(self.boot(), ("nvidia", "nvidia"))

    def test_key_for_modules_alone(self):
        """A key that could sign a boot loader too (DKMS's own) isn't the one
        the PC is asked to trust."""
        os.makedirs(self.root + "/var/lib/dkms")
        for name in ("key", "pub"):
            with open(self.root + "/var/lib/dkms/mok." + name, "w") as f:
                f.write("DKMS's")
        self.assertRegex(self.call("request", "approve\n"), r"^ok \d{8}\n$")
        self.assertEqual(len(self.asked("openssl")), 1)
        self.assertEqual(self.call("request", "approve\n")[:3], "ok ")
        self.assertEqual(len(self.asked("openssl")), 1)
        # Its key gone (OSD/OS moved to the disk): another.
        os.unlink(self.root + "/var/lib/dkms/mok.key")
        self.assertEqual(self.call("request", "approve\n")[:3], "ok ")
        self.assertEqual(len(self.asked("openssl")), 2)

    @unittest.skipUnless(shutil.which("openssl"), "no openssl")
    def test_certificate(self):
        """What the real openssl makes of it, which the helper looks for."""
        os.unlink(self.t + "/bin/openssl")
        tool = f"{self.modules}/build/scripts/sign-file"
        with open(tool) as f:
            signs = "".join(line for line in f if not line.startswith("assert"))
        with open(tool, "w") as f:
            f.write(signs)
        self.assertEqual(self.call("request", "approve\n")[:3], "ok ")
        cert = self.root + "/var/lib/dkms/mok.pub"
        said = subprocess.run(["openssl", "x509", "-inform", "DER", "-in", cert, "-noout", "-ext", "extendedKeyUsage"],
                              capture_output=True, text=True, check=True).stdout
        self.assertIn("Code Signing, 1.3.6.1.4.1.2312.16.1.2", said)
        with open(cert, "rb") as f:
            first = f.read()
        self.assertEqual(self.call("request", "approve\n")[:3], "ok ")
        with open(cert, "rb") as f:
            self.assertEqual(f.read(), first)

    def test_approval_refused(self):
        self.touch("refuses")
        self.assertEqual(self.call("request", "approve\n"), "The PC didn't take the key\n")

    def test_unsign(self):
        file = f"{self.modules}/updates/dkms/nvidia-current.ko.xz"
        self.call("request", "approve\n")
        self.call("unsign", files=[file])
        with lzma.open(file) as f:
            self.assertEqual(f.read(), b"nvidia-current")


if __name__ == "__main__":
    unittest.main()
