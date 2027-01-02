#!/usr/bin/env python3
"""The image's security updates (os/stage-osdos/02-system: security-updates),
with stand-ins for apt-get and dpkg that keep a made-up system of packages in
a file, and made-up /proc, cgroup and dpkg folders: what is taken from which
archive and what is left, one package at a time with those it needs; that
nothing begins while a game, a film, a browser or anything else of the app's
runs, and the menus' music is none of them; that a stop finishes the package
under way and begins no other; the once a day; a run a power cut left. Then
the unit, its timer and the stage that puts them in the image, and the
lists of archives made from Raspberry Pi OS's and the PC image's own.

    security_updates_test.py <os>
"""
import importlib.machinery
import importlib.util
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import types
import unittest

OS = os.path.abspath(sys.argv.pop(1)) if len(sys.argv) > 1 else ""
STAGE = os.path.join(OS, "stage-osdos", "02-system")
PROGRAM = os.path.join(STAGE, "files", "security-updates")

# The stand-in for apt-get and dpkg: SYSTEM is a JSON file with the installed
# packages' versions ("installed"), each archive's newer ones ("security",
# "raspberrypi"), what each is updated with ("with"), and what fails ("fail");
# each call's arguments go to SYSTEM.calls.
STAND_IN = r'''#!/usr/bin/env python3
import json, os, re, sys, time
path = os.environ["SYSTEM"]
args = sys.argv[1:]
name = os.path.basename(sys.argv[0])
with open(path + ".calls", "a") as f:
    f.write(" ".join([name] + args) + "\n")
with open(path) as f:
    system = json.load(f)
if name == "dpkg":
    if args == ["--print-architecture"]:
        print("arm64")
    elif args[-2:] == ["--configure", "-a"]:
        if system.get("broken"):
            print("dpkg: error processing package", system["broken"])
            sys.exit(1)
    sys.exit(0)
options = {}
rest = []
while args:
    arg = args.pop(0)
    if arg == "-o":
        key, _, value = args.pop(0).partition("=")
        options[key] = value
    else:
        rest.append(arg)
archive = os.path.basename(options["Dir::Etc::SourceList"]).partition(".")[0]
# The system's own lists and downloads are never touched.
for key in ("Dir::State::Lists", "Dir::Cache::Archives", "Dir::Cache::pkgcache", "Dir::Cache::srcpkgcache"):
    if f"/{archive}/" not in options.get(key, "") or not options[key].startswith(os.environ["STATE"]):
        sys.exit(f"E: {key} is {options.get(key)}")
if options.get("Dir::Etc::SourceParts") != "-":
    sys.exit("E: the system's own archives are read too")
newer = system.get(archive, {})
installed = system["installed"]
words = [a for a in rest if not a.startswith("-")]
if any(word in system.get("fail", []) for word in words):
    print("Reading package lists...")
    print("E: Failed to fetch it  Connection reset by peer")
    sys.exit(100)
if words[0] in ("update", "clean"):
    sys.exit(0)
if words[0] == "upgrade":
    chosen = [p for p in sorted(newer) if p in installed and p not in system.get("held", [])]
else:
    chosen = []
    for p in words[1:]:
        for q in [p] + system.get("with", {}).get(p, []):
            if q not in chosen and q in newer and q not in system.get("held", []):
                chosen.append(q)
print("Reading package lists...\nThe following packages will be upgraded:\n  " + " ".join(chosen))
if "-s" in rest:
    for p in chosen:
        now = f"[{installed[p]}] " if p in installed else ""
        print(f"Inst {p} {now}({newer[p]} Debian-Security:13/stable-security [arm64])")
    for p in system.get("removes", {}).get(words[-1], []):
        print(f"Remv {p} [{installed[p]}]")
    sys.exit(0)
if "--download-only" in rest:
    time.sleep(system.get("download", 0))
    sys.exit(0)
time.sleep(system.get("install", 0))
with open(path) as f:
    system = json.load(f)
for p in chosen:
    system["installed"][p] = newer[p]
with open(path + ".new", "w") as f:
    json.dump(system, f)
os.rename(path + ".new", path)
'''

GREETER = ["/usr/local/bin/osdos"]


class Base(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)
        self.system = self.path("system.json")
        self.state = self.path("state")
        for name in ("lib", "bin", "proc/asound", "info", "cgroup"):
            os.makedirs(self.path(name))
        for name in ("apt-get", "dpkg"):
            with open(self.path("bin", name), "w") as f:
                f.write(STAND_IN)
            os.chmod(self.path("bin", name), 0o755)
        for name in ("security.sources", "raspberrypi.sources"):
            open(self.path("lib", name), "w").close()
        for key, value in {"SYSTEM": self.system, "STATE": self.state,
                           "PATH": self.path("bin") + os.pathsep + os.environ["PATH"]}.items():
            old = os.environ.get(key)
            os.environ[key] = value
            self.addCleanup(lambda k=key, o=old: os.environ.pop(k) if o is None else os.environ.__setitem__(k, o))
        loader = importlib.machinery.SourceFileLoader("security_updates", PROGRAM)
        spec = importlib.util.spec_from_loader("security_updates", loader)
        self.m = importlib.util.module_from_spec(spec)
        loader.exec_module(self.m)
        self.m.LIB, self.m.STATE = self.path("lib"), self.state
        self.m.PROC, self.m.PACKAGES = self.path("proc"), self.path("info")
        self.m.GAME, self.m.APP = self.path("playing"), self.path("cgroup")
        self.m.LOOK_EVERY = 0.05
        # A test's own thread takes no signals; start() has the real ones.
        self.m.signal = types.SimpleNamespace(SIGTERM=0, SIGINT=0, signal=lambda *_: None)
        self.m.ROOM = 0
        self.said = []
        self.m.log = self.said.append
        self.chromium = False
        self.m.chromium_used = lambda user: self.chromium
        self.runs({10: GREETER})

    def path(self, *parts):
        return os.path.join(self.dir, *parts)

    def have(self, **system):
        with open(self.system, "w") as f:
            json.dump(system, f)

    def installed(self):
        with open(self.system) as f:
            return json.load(f)["installed"]

    def calls(self, word=""):
        try:
            with open(self.system + ".calls") as f:
                return [line for line in f.read().splitlines() if word in line]
        except FileNotFoundError:
            return []

    def installs(self):
        """The packages of each installation, in order."""
        return [line.partition(" install ")[2].split() for line in self.calls(" install ")
                if " -s " not in line and "--download-only" not in line]

    def runs(self, processes, sounds=None):
        """The app's processes, {pid: command}, and what each sound card's
        output is doing, {card: (state, thread that opened it, its process)}."""
        shutil.rmtree(self.path("proc"))
        os.makedirs(self.path("proc/asound"))
        for pid, command in processes.items():
            os.makedirs(self.path("proc", str(pid)))
            with open(self.path("proc", str(pid), "cmdline"), "w") as f:
                f.write("\0".join(command) + "\0")
        for card, (state, thread, process) in (sounds or {}).items():
            os.makedirs(self.path("proc/asound", f"card{card}", "pcm0p", "sub0"))
            with open(self.path("proc/asound", f"card{card}", "pcm0p", "sub0", "status"), "w") as f:
                f.write("closed\n" if state is None else
                        f"state: {state}\nowner_pid   : {thread}\ntrigger_time: 1.0\n")
            if state is not None:
                os.makedirs(self.path("proc", str(thread)), exist_ok=True)
                with open(self.path("proc", str(thread), "status"), "w") as f:
                    f.write(f"Name:\tao\nTgid:\t{process}\nPid:\t{thread}\n")
        # Half of them in a group of their own, as systemd may have it.
        os.makedirs(self.path("cgroup", "game"), exist_ok=True)
        pids = list(processes)
        for folder, some in (("", pids[::2]), ("game", pids[1::2])):
            with open(self.path("cgroup", folder, "cgroup.procs"), "w") as f:
                f.write("".join(f"{pid}\n" for pid in some))

    def main(self, *args):
        old = sys.argv
        sys.argv = ["security-updates", "--user", "pi", *args]
        try:
            return self.m.main()
        finally:
            sys.argv = old


class UpdateTest(Base):
    def test_what_is_taken_and_what_is_left(self):
        for name, part in (("udev", "triggers"), ("kmod:arm64", "postinst")):
            with open(self.path("info", f"{name}.{part}"), "w") as f:
                f.write("activate-noawait update-initramfs\n")
        with open(self.path("info", "openssl.postinst"), "w") as f:
            f.write("#!/bin/sh\n")
        old = {name: "1.0-1" for name in (
            "openssl", "libssl3t64", "network-manager", "udev", "libudev1", "kmod", "linux-image-amd64",
            "grub-common", "shim-signed", "firmware-realtek", "intel-microcode", "nvidia-driver", "chromium",
            "bash", "tzdata")}
        old["ffmpeg"] = "8:7.1.1-1+b1+rpt1"
        old["libcamera0"] = "0.5.0+rpi20250811-1"
        newer = {name: "1.0-1+deb13u1" for name in old if name not in ("bash", "tzdata")}
        newer["dropped-in"] = "2"
        self.have(installed=old, security=newer, held=["tzdata"],
                  **{"with": {"openssl": ["libssl3t64"], "libssl3t64": ["openssl"], "libudev1": ["udev"]}})
        self.assertEqual(self.main(), 0, self.said)
        taken = {name for name, version in self.installed().items() if version.endswith("deb13u1")}
        self.assertEqual(taken, {"openssl", "libssl3t64", "network-manager"}, self.said)
        # One at a time, with its own; each downloaded first.
        self.assertEqual(self.installs(), [["libssl3t64", "openssl"], ["network-manager"]])
        order = [("download" if "--download-only" in line else "install") for line in self.calls(" install ")
                 if " -s " not in line]
        self.assertEqual(order, ["download", "install"] * 2)
        for line in self.calls(" install "):
            self.assertIn("--only-upgrade", line)
            self.assertIn("--no-remove", line)
            self.assertIn("--force-confold", line)
        said = "\n".join(self.said)
        self.assertRegex(said, r"Updated openssl: 1\.0-1 to 1\.0-1\+deb13u1")
        self.assertRegex(said, r"the next image's\): .*grub-common.*kmod.*linux-image-amd64.*udev")
        self.assertRegex(said, r"needs another: .*\): libudev1")
        self.assertRegex(said, r"Raspberry Pi's own build\): ffmpeg libcamera0")
        self.assertRegex(said, r"no module uses it\): chromium")
        self.assertIn("3 packages updated", said)

    def test_nothing_goes_and_nothing_is_new(self):
        self.have(installed={"a": "1", "b": "1", "c": "1"}, security={"a": "2", "b": "2", "c": "2", "fresh": "1"},
                  removes={"a": ["c"]}, **{"with": {"b": ["fresh"]}})
        self.assertEqual(self.main(), 0, self.said)
        self.assertEqual(self.installed(), {"a": "1", "b": "1", "c": "2"})
        said = "\n".join(self.said)
        self.assertIn("c would go", said)
        self.assertIn("fresh would be new", said)

    def test_one_that_cant_be_holds_up_none_of_the_rest(self):
        # As apt answers for one that needs what isn't there, or a removal.
        self.have(installed={"a": "1", "b": "1"}, security={"a": "2", "b": "2"}, fail=["a"])
        self.assertEqual(self.main(), 0, self.said)
        self.assertEqual(self.installed(), {"a": "1", "b": "2"})
        self.assertRegex("\n".join(self.said), r"Left as they are \(apt-get a failed .*\): a")

    def test_raspberry_pis_own_builds(self):
        ours = ("openssl", "libssl3t64", "openssl-provider-legacy", "libc6", "libc-bin", "libc-l10n", "locales",
                "ffmpeg", "libavcodec61", "libavdevice61", "libavfilter10", "libavformat61", "libavutil59",
                "libpostproc58", "libswresample5", "libswscale8", "network-manager", "libnm0", "wpasupplicant",
                "bluez", "libbluetooth3")
        others = ("libcamera0.7", "mesa-va-drivers", "pipewire", "rpi-eeprom", "raspi-firmware", "libcurl4t64",
                  "bluez-firmware", "libssl-dev", "chromium", "rpi-chromium-mods", "libwidevinecdm0")
        self.have(installed={name: "1+rpt1" for name in ours + others},
                  security={"openssl": "3+deb13u1", "libcurl4t64": "3+deb13u1"},
                  raspberrypi={name: "2+rpt1" for name in ours + others})
        self.assertEqual(self.main(), 0, self.said)
        self.assertEqual({name for name, version in self.installed().items() if version == "2+rpt1"}, set(ours))
        self.assertFalse([v for v in self.installed().values() if "deb13" in v])
        # What that archive isn't asked for isn't spoken of.
        self.assertNotIn("libcamera", "\n".join(self.said))

    def test_chromium_from_raspberry_pis_archive(self):
        self.chromium = True
        self.have(installed={"chromium": "140.0~rpt1", "chromium-common": "140.0~rpt1", "mesa-va": "7.1+rpt1",
                             "raspberrypi-sys-mods": "1", "libwidevinecdm0": "4.10+1"},
                  security={"chromium": "141.0-1~deb13u1"},
                  raspberrypi={"chromium": "142.0~rpt1", "chromium-common": "142.0~rpt1", "mesa-va": "7.2+rpt1",
                            "raspberrypi-sys-mods": "2", "libwidevinecdm0": "4.11+1"},
                  **{"with": {"chromium": ["chromium-common"], "chromium-common": ["chromium"]}})
        self.assertEqual(self.main(), 0, self.said)
        # Raspberry Pi's own Chromium stays Raspberry Pi's; the rest of its
        # archive is left alone.
        self.assertEqual(self.installed(), {"chromium": "142.0~rpt1", "chromium-common": "142.0~rpt1",
                                            "mesa-va": "7.1+rpt1", "raspberrypi-sys-mods": "1",
                                            "libwidevinecdm0": "4.11+1"})

    def test_chromium_that_needs_more_is_left(self):
        self.chromium = True
        self.have(installed={"chromium": "140.0~rpt1", "libgbm1": "26+rpt1"}, security={},
                  raspberrypi={"chromium": "142.0~rpt1", "libgbm1": "27+rpt1"}, **{"with": {"chromium": ["libgbm1"]}})
        self.assertEqual(self.main(), 0, self.said)
        self.assertEqual(self.installs(), [])

    def test_a_pc_has_no_raspberry_pi_archive(self):
        os.remove(self.path("lib", "raspberrypi.sources"))
        self.chromium = True
        self.have(installed={"chromium": "140.0-1"}, security={"chromium": "142.0-1~deb13u1"})
        self.assertEqual(self.main(), 0, self.said)
        self.assertEqual(self.installed(), {"chromium": "142.0-1~deb13u1"})

    def test_kept_back_by_apt(self):
        self.have(installed={"a": "1"}, security={"a": "2"})
        # Listed by the upgrade, and nothing when asked for by itself.
        real = self.m.planned
        self.m.planned = lambda out: {} if len(self.calls(" -s ")) == 2 else real(out)
        self.assertEqual(self.main(), 0, self.said)
        self.assertIn("apt keeps it back", "\n".join(self.said))
        self.assertEqual(self.installs(), [])

    def test_a_failure_says_why_and_is_tried_at_the_next_run(self):
        self.have(installed={"a": "1"}, security={"a": "2"}, fail=["update"])
        self.assertEqual(self.main(), 1)
        self.assertRegex("\n".join(self.said), r"Not finished: .*Connection reset by peer")
        self.have(installed={"a": "1"}, security={"a": "2"})
        self.assertEqual(self.main(), 0, self.said)
        self.assertEqual(self.installed(), {"a": "2"})

    def test_no_room(self):
        self.m.ROOM = 1 << 60
        self.have(installed={"a": "1"}, security={"a": "2"})
        self.assertEqual(self.main(), 1)
        self.assertIn("MB free on the system's partition", "\n".join(self.said))
        self.assertEqual(self.installs(), [])

    def test_left_half_way_by_a_power_cut(self):
        self.have(installed={"a": "1"}, security={})
        self.assertEqual(self.main(), 0, self.said)
        first = self.calls()[0]
        self.assertTrue(first.startswith("dpkg ") and first.endswith("--configure -a"), first)

    def test_once_a_day(self):
        self.have(installed={"a": "1"}, security={})
        self.assertEqual(self.main(), 0)
        self.have(installed={"a": "1"}, security={"a": "2"})
        self.assertEqual(self.main(), 0)
        self.assertEqual(self.installed(), {"a": "1"})
        self.assertIn("less than 20 hours ago", self.said[-1])
        self.assertEqual(self.main("--now"), 0)
        self.assertEqual(self.installed(), {"a": "2"})
        for ago in (21 * 3600, -3600):   # a day old; written by a clock that was ahead
            stamp = os.path.join(self.state, "finished")
            os.utime(stamp, (time.time() - ago,) * 2)
            self.have(installed={"a": "1"}, security={"a": "2"})
            self.assertEqual(self.main(), 0)
            self.assertEqual(self.installed(), {"a": "2"}, ago)


class IdleTest(Base):
    def test_what_is_idle(self):
        music = ["/usr/bin/mpv", "--no-config", "--no-video", "--", "/x/a film.mp3"]
        self.assertIsNone(self.m.busy())
        self.runs({10: GREETER, 11: music, 12: ["/opt/osdos/bin/osdos-jamma", "--pins"], 13: [""]},
                  {0: ("RUNNING", 111, 11), 1: (None, 0, 0)})
        self.assertIsNone(self.m.busy())
        # A film inside the app that is paused or over: its sound has stopped.
        self.runs({10: GREETER}, {0: ("PAUSED", 105, 10)})
        self.assertIsNone(self.m.busy())
        # Another program's sound, no process of the app's.
        self.runs({10: GREETER}, {0: ("RUNNING", 900, 900)})
        self.assertIsNone(self.m.busy())

    def test_what_is_busy(self):
        self.runs({10: GREETER, 11: ["/usr/bin/mpv", "--fullscreen", "--", "/x/film.mkv"]})
        self.assertEqual(self.m.busy(), "mpv runs")
        self.runs({10: GREETER, 11: ["/bin/sh", "/opt/osdos/share/osdos/scripts/web-player.sh", "netflix"]})
        self.assertEqual(self.m.busy(), "sh runs")
        # A film in the app's own window: no process, and the sound a thread's
        # of the app.
        self.runs({10: GREETER}, {0: (None, 0, 0), 1: ("RUNNING", 105, 10)})
        self.assertEqual(self.m.busy(), "the app plays a film")
        self.runs({10: GREETER})
        open(self.m.GAME, "w").close()
        self.assertEqual(self.m.busy(), "a game plays")

    def until(self, what):
        for _ in range(400):
            if what():
                return
            time.sleep(0.02)
        self.fail(f"it didn't come to it: {self.said}")

    def test_waits_for_the_film_to_end(self):
        self.have(installed={"a": "1"}, security={"a": "2"})
        self.runs({10: GREETER, 11: ["/usr/bin/mpv", "film"]})
        thread = threading.Thread(target=self.main)
        thread.start()
        self.until(lambda: self.said)
        self.assertIn("mpv runs", self.said[0])
        time.sleep(0.3)
        self.assertEqual(self.calls(), [])
        self.runs({10: GREETER})
        thread.join(20)
        self.assertEqual(self.installed(), {"a": "2"}, self.said)

    def test_a_film_started_meanwhile_waits_for_one_package_at_most(self):
        self.have(installed={"a": "1", "b": "1"}, security={"a": "2", "b": "2"}, install=0.3)
        thread = threading.Thread(target=self.main)
        thread.start()
        self.until(lambda: len(self.installs()) == 1)
        self.runs({10: GREETER, 11: ["/usr/bin/mpv", "film"]})
        self.until(lambda: any("mpv runs" in line for line in self.said))
        time.sleep(0.3)
        self.assertEqual(self.installed(), {"a": "2", "b": "1"})
        self.runs({10: GREETER})
        thread.join(20)
        self.assertEqual(self.installed(), {"a": "2", "b": "2"}, self.said)

    def start(self):
        """The program itself, in a process to be stopped."""
        code = (
            "import importlib.machinery, importlib.util, sys\n"
            f"loader = importlib.machinery.SourceFileLoader('m', {PROGRAM!r})\n"
            "m = importlib.util.module_from_spec(importlib.util.spec_from_loader('m', loader))\n"
            "loader.exec_module(m)\n"
            + "".join(f"m.{name} = {getattr(self.m, name)!r}\n"
                      for name in ("LIB", "STATE", "PROC", "PACKAGES", "GAME", "APP", "LOOK_EVERY", "ROOM"))
            + "m.chromium_used = lambda user: False\n"
            "sys.argv = ['security-updates', '--user', 'pi']\n"
            "sys.exit(m.main())\n")
        return subprocess.Popen([sys.executable, "-B", "-c", code], stdout=subprocess.PIPE, text=True)

    def test_a_stop_finishes_the_package_under_way(self):
        self.have(installed={"a": "1", "b": "1"}, security={"a": "2", "b": "2"}, install=1)
        process = self.start()
        self.until(lambda: len(self.installs()) == 1)
        process.terminate()
        out = process.communicate(timeout=20)[0]
        self.assertEqual(process.returncode, 0, out)
        self.assertIn("Stopped", out)
        self.assertEqual(self.installed(), {"a": "2", "b": "1"})
        self.assertFalse(os.path.exists(os.path.join(self.state, "finished")))

    def test_a_stop_while_it_downloads_or_waits_is_at_once(self):
        self.have(installed={"a": "1"}, security={"a": "2"}, download=30)
        process = self.start()
        self.until(lambda: self.calls("--download-only"))
        began = time.monotonic()
        process.terminate()
        self.assertIn("Stopped", process.communicate(timeout=20)[0])
        self.assertLess(time.monotonic() - began, 8)
        self.assertEqual(self.installed(), {"a": "1"})
        open(self.m.GAME, "w").close()
        process = self.start()
        time.sleep(0.5)
        process.terminate()
        self.assertIn("Stopped", process.communicate(timeout=20)[0])


class SettingsTest(Base):
    def test_whether_chromium_is_used(self):
        loader = importlib.machinery.SourceFileLoader("fresh", PROGRAM)
        fresh = importlib.util.module_from_spec(importlib.util.spec_from_loader("fresh", loader))
        loader.exec_module(fresh)
        import pwd
        user = pwd.getpwuid(os.getuid())
        real = pwd.getpwnam
        pwd.getpwnam = lambda name: type(user)((*user[:5], self.dir, user[6]))
        self.addCleanup(setattr, pwd, "getpwnam", real)
        self.assertFalse(fresh.chromium_used("pi"))   # no settings yet: each is off
        os.makedirs(self.path(".local/share/OSD-OS"))
        for text, used in (("{}", False), ('{"modules": {"com.osdos.youtube": {"enabled": true}}}', True),
                           ('{"modules": {"com.osdos.netflix": {"enabled": false}, "com.osdos.plex": {"enabled": true}}}', False),
                           ('{"modules": {"com.osdos.prime_video": {"enabled": true}}}', True),
                           ("not json", True), ("[]", True)):
            with open(self.path(".local/share/OSD-OS/config.json"), "w") as f:
                f.write(text)
            self.assertEqual(fresh.chromium_used("pi"), used, text)
        # The modules it asks about are the ones that open Chromium, each off
        # by default.
        modules = os.path.join(OS, "..", "modules")
        for folder in ("netflix", "prime_video", "youtube"):
            with open(os.path.join(modules, folder, "manifest.json"), encoding="utf-8") as f:
                manifest = json.load(f)
            self.assertIn(manifest["id"], fresh.CHROMIUM_MODULES)
            enabled = [s for s in manifest["settings"] if s.get("key") == "enabled"]
            self.assertEqual(enabled[0]["default"], "OFF")


class StageTest(unittest.TestCase):
    def read(self, *parts):
        with open(os.path.join(OS, *parts), encoding="utf-8") as f:
            return f.read()

    def test_the_units(self):
        unit = self.read("stage-osdos", "02-system", "files", "osdos-security-updates.service")
        for line in ("Type=exec", "KillMode=mixed", "CPUSchedulingPolicy=idle", "IOSchedulingClass=idle",
                     "ConditionPathExists=!/run/osdos-iso", "ExecCondition=/usr/bin/nm-online -q -t 300",
                     "ExecStart=/usr/lib/osdos/security-updates --user @FIRST_USER_NAME@"):
            self.assertIn(line, unit.splitlines())
        # The wait for a connection fits in the time the start is given.
        self.assertIn("TimeoutStartSec=6min", unit.splitlines())
        self.assertRegex(unit, r"(?m)^TimeoutStopSec=\d+min$")
        timer = self.read("stage-osdos", "02-system", "files", "osdos-security-updates.timer")
        self.assertIn("WantedBy=timers.target", timer)

    def test_the_stage(self):
        run = self.read("stage-osdos", "02-system", "00-run.sh")
        self.assertIn('install -m 755 files/security-updates "${LIB}/security-updates"', run)
        self.assertIn("files/osdos-security-updates.service files/osdos-security-updates.timer", run)
        self.assertRegex(run, r'sed -i "s/@FIRST_USER_NAME@/\$\{FIRST_USER_NAME\}/g" "\$\{ETC\}/systemd/system/osdos-security-updates.service"')
        chroot = self.read("stage-osdos", "02-system", "01-run-chroot.sh")
        self.assertRegex(chroot, r"(?m)^systemctl enable (?:.*\\\n)*.*\bosdos-security-updates\.timer")
        # Debian's own timers stay off: they would update mid-film.
        self.assertRegex(chroot, r"for unit in apt-daily\.timer apt-daily-upgrade\.timer")
        # The PC image has its own list of archives in place before the stage.
        postinst = self.read("pc", "mkosi.postinst")
        self.assertLess(postinst.index("sources.list.d/debian.sources"), postinst.index('for dir in "${STAGE}"/'))

    def archives(self, files, target):
        """What the stage makes of an image's lists: {name: text}, and its
        exit."""
        chroot = self.read("stage-osdos", "02-system", "01-run-chroot.sh")
        part = chroot[chroot.index("archive_of() {"):chroot.index("# Periodic jobs that wake the CPU")]
        with tempfile.TemporaryDirectory() as root:
            os.makedirs(os.path.join(root, "sources.list.d"))
            os.makedirs(os.path.join(root, "lib"))
            for name, text in files.items():
                with open(os.path.join(root, "sources.list.d", name), "w") as f:
                    f.write(text)
            part = part.replace("/etc/apt/sources.list.d", root + "/sources.list.d")
            part = part.replace("/usr/lib/osdos", root + "/lib")
            done = subprocess.run(["bash", "-e"], input=part, text=True, capture_output=True,
                                  env=dict(os.environ, OSDOS_TARGET=target))
            made = {}
            for name in os.listdir(os.path.join(root, "lib")):
                with open(os.path.join(root, "lib", name)) as f:
                    made[name] = f.read()
            return made, done

    DEBIAN = """Types: deb
URIs: http://deb.debian.org/debian/
Suites: trixie trixie-updates
Components: main contrib non-free non-free-firmware
Signed-By: /usr/share/keyrings/debian-archive-keyring.pgp

"""
    SECURITY = """Types: deb
URIs: http://deb.debian.org/debian-security/
Suites: trixie-security
Components: main contrib non-free non-free-firmware
Signed-By: /usr/share/keyrings/debian-archive-keyring.pgp
"""
    RASPI = """Types: deb
URIs: http://archive.raspberrypi.com/debian/
Suites: trixie
Components: main
Signed-By: /usr/share/keyrings/raspberrypi-archive-keyring.pgp
"""

    def test_the_lists_of_archives(self):
        made, done = self.archives({"debian.sources": self.DEBIAN + self.SECURITY, "raspi.sources": self.RASPI}, "pi")
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(made, {"security.sources": self.SECURITY, "raspberrypi.sources": self.RASPI})
        # The PC image's: the security archive alone, without the comments.
        made, done = self.archives({"debian.sources": self.read(
            "pc", "mkosi.sandbox", "etc", "apt", "sources.list.d", "mkosi.sources")}, "pc")
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(list(made), ["security.sources"])
        self.assertEqual([line for line in made["security.sources"].splitlines()][:3],
                         ["Types: deb", "URIs: https://security.debian.org/debian-security", "Suites: trixie-security"])
        self.assertRegex(made["security.sources"], r"(?m)^Signed-By: /usr/share/keyrings/")
        # One with no security archive, or a Pi's without Raspberry Pi's,
        # stops the build.
        _, done = self.archives({"debian.sources": self.DEBIAN}, "pc")
        self.assertNotEqual(done.returncode, 0)
        self.assertIn("nowhere to update it from", done.stderr)
        _, done = self.archives({"debian.sources": self.DEBIAN + self.SECURITY}, "pi")
        self.assertNotEqual(done.returncode, 0)


if __name__ == "__main__":
    if not OS:
        sys.exit("usage: security_updates_test.py <os>")
    unittest.main()
