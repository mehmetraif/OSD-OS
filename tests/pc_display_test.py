#!/usr/bin/env python3
"""A PC's display outputs for a 15 kHz arcade monitor or a CRT TV
(os/pc/files/display), on a system of its own under a folder (its --root),
with a stand-in for the graphics driver: it reads the EDID it is given as the
kernel does, and gives the output that picture's mode.

  - the EDID of each picture: whole, one monitor's with one picture and no
    other, its line rate and refresh rate those of the monitor it is for, its
    pixel clock one every driver takes;
  - what a PC is offered: its analogue outputs always, its digital ones with
    something on them, a laptop's panel and the firmware's own screen never,
    named so that two of a kind are told apart;
  - an output from the start after it is asked for, the launcher told of it;
    the output before it back where the app never drew on it, where the
    driver doesn't take it, and when asked for; a display plugged in where the
    monitor was;
  - the units the image installs.

    pc_display_test.py <os/pc>
"""
import contextlib
import importlib.machinery
import importlib.util
import io
import json
import os
import re
import shutil
import sys
import tempfile
import unittest

PC = os.path.abspath(sys.argv.pop(1))
VGA, CARD2 = "VGA-1@0000:01:00.0", "VGA-1@0000:02:00.0"
# The sizes the kernel takes an interlaced timing's lines for a field's at
# (drm_edid.c, drm_mode_do_interlace_quirk()): the picture has twice them.
FIELDS = {(1920, 1080), (720, 480), (1440, 480), (2880, 480), (720, 576), (1440, 576), (2880, 576)}


def load():
    loader = importlib.machinery.SourceFileLoader("pc_display", PC + "/files/display")
    module = importlib.util.module_from_spec(importlib.util.spec_from_loader("pc_display", loader))
    loader.exec_module(module)
    return module


def timing(edid):
    """The first detailed timing, as the kernel reads one."""
    t = edid[54:72]
    width, blank = t[2] | (t[4] >> 4) << 8, t[3] | (t[4] & 15) << 8
    lines, v_blank = t[5] | (t[7] >> 4) << 8, t[6] | (t[7] & 15) << 8
    front, sync = t[8] | (t[11] >> 6) << 8, t[9] | (t[11] >> 4 & 3) << 8
    v_front, v_sync = t[10] >> 4 | (t[11] >> 2 & 3) << 4, t[10] & 15 | (t[11] & 3) << 4
    interlaced = bool(t[17] & 0x80)
    clock = (t[0] | t[1] << 8) * 10000
    rate = clock / (width + blank)
    return {"clock": clock, "width": width, "lines": lines, "interlaced": interlaced, "line_rate": rate,
            "refresh": rate / (lines + v_blank + (0.5 if interlaced else 0)),
            "inside": front + sync <= blank and v_front + v_sync <= v_blank and sync > 0 and v_sync > 0,
            "sync_us": sync / clock * 1e6}


def mode_name(edid):
    t = timing(edid)
    lines = t["lines"]
    if t["interlaced"] and (t["width"], lines * 2) in FIELDS:
        lines *= 2
    return f"{t['width']}x{lines}" + ("i" if t["interlaced"] else "")


class Edid(unittest.TestCase):
    def setUp(self):
        self.display = load()

    def test_each_picture(self):
        # Line rate in kHz and refresh rate in Hz, and the kernel's mode.
        wanted = {"240p": (15.66, 60.0, "1920x240"), "288p": (15.65, 50.0, "1920x288"),
                  "480i": (15.73, 59.94, "1440x480i"), "576i": (15.63, 50.0, "1440x576i"),
                  "25 kHz": (24.96, 60.0, "1984x384"), "31 kHz": (31.48, 59.95, "640x480")}
        self.assertEqual(set(self.display.PICTURES), set(wanted))
        for picture, (line_rate, refresh, mode) in wanted.items():
            for analogue in (True, False):
                with self.subTest(picture=picture, analogue=analogue):
                    edid = self.display.edid(picture, analogue)
                    self.assertEqual(len(edid), 128)
                    self.assertEqual(sum(edid) % 256, 0)
                    self.assertEqual(edid[:8], b"\x00\xff\xff\xff\xff\xff\xff\x00")
                    self.assertEqual(edid[126], 0)                      # no more blocks
                    self.assertEqual(bool(edid[20] & 0x80), not analogue)
                    # No other mode: none of the established or standard
                    # timings, and none from a formula.
                    self.assertEqual(edid[35:38], b"\0\0\0")
                    self.assertEqual(edid[38:54], b"\x01\x01" * 8)
                    self.assertFalse(edid[24] & 0x01)
                    t = timing(edid)
                    self.assertTrue(t["inside"])
                    self.assertAlmostEqual(t["line_rate"] / 1000, line_rate, delta=0.01)
                    self.assertAlmostEqual(t["refresh"], refresh, delta=0.05)
                    # Intel's and NVIDIA's drivers take none under 25 MHz.
                    self.assertGreaterEqual(t["clock"], 25_000_000)
                    self.assertEqual(mode_name(edid), mode)
                    self.assertEqual(self.display.mode_of(picture), (mode.rstrip("i"), mode))
                    # Within the rates it says it takes.
                    limits = edid[72:90]
                    self.assertEqual(limits[:5], b"\0\0\0\xfd\0")
                    self.assertTrue(limits[5] <= t["refresh"] <= limits[6])
                    self.assertTrue(limits[7] <= t["line_rate"] / 1000 <= limits[8])
                    self.assertLessEqual(t["clock"], limits[9] * 10_000_000)

    def test_within_the_monitors_ranges(self):
        # Switchres's line, as the Pi's presets have it, and those pictures'
        # rates inside it: no 15 kHz monitor is sent another.
        with open(os.path.join(PC, "../stage-osdos/03-boot/files/display-presets.json")) as f:
            self.assertIn(self.display.ARCADE_15, f.read())
        lines, refresh = ([float(x) for x in part.split("-")] for part in self.display.ARCADE_15.split(",")[:2])
        for picture, about in self.display.PICTURES.items():
            t = timing(self.display.edid(picture, True))
            slow = t["line_rate"] < 17000
            self.assertEqual(about["monitor"], self.display.ARCADE_15 if slow else "")
            self.assertTrue(about["warning"])
            if slow:
                self.assertTrue(lines[0] - 1 <= t["line_rate"] <= lines[1], picture)
                self.assertTrue(refresh[0] <= t["refresh"] <= refresh[1], picture)
                self.assertTrue(4 <= t["sync_us"] <= 5.5, (picture, t["sync_us"]))


class Start(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.root)
        self.display = load()
        self.display.ROOT = self.root
        self.display.tell = self.driver
        self.refuses = set()        # the connectors whose driver takes no EDID
        self.told = []
        self.edids = {}             # connector: the monitor's own modes
        os.makedirs(self.root + "/run/osdos-display")
        self.put("/sys/module/drm/parameters/edid_firmware", "")

    def put(self, name, text):
        os.makedirs(os.path.dirname(self.root + name), exist_ok=True)
        with open(self.root + name, "w") as f:
            f.write(text)

    def get(self, name):
        with open(self.root + name) as f:
            return f.read()

    def card(self, card, device, driver, **connectors):
        folder = f"{self.root}/sys/class/drm/{card}"
        os.makedirs(folder)
        os.makedirs(f"{self.root}/sys/devices/{device}")
        os.makedirs(f"{self.root}/sys/bus/{driver}", exist_ok=True)
        os.symlink(f"{self.root}/sys/devices/{device}", folder + "/device")
        os.symlink(f"{self.root}/sys/bus/{driver}", f"{self.root}/sys/devices/{device}/driver")
        for name, modes in connectors.items():
            self.connector(f"{card}-{name.replace('_', '-')}", modes)

    def connector(self, name, modes):
        """One with a display of these modes on it, or None."""
        self.edids[name] = modes
        self.put(f"/sys/class/drm/{name}/status", "disconnected" if modes is None else "connected")
        self.put(f"/sys/class/drm/{name}/modes", modes or "")

    def driver(self, name, text):
        """The kernel's side of what the helper writes to sysfs."""
        self.told.append((name, text))
        self.put(name, text)
        named = re.fullmatch(r"/sys/class/drm/((card\d+)-(.+))/status", name)
        if named:
            whole, _, connector = named.groups()
            given, _, file = self.get("/sys/module/drm/parameters/edid_firmware").partition(":")
            modes = self.edids[whole]
            if given == connector and connector not in self.refuses:
                with open(f"{self.root}/usr/lib/firmware/{file}", "rb") as f:
                    modes = mode_name(f.read()) + "\n"
            forced = text != "detect"
            self.put(name, "connected" if forced or self.edids[whole] else "disconnected")
            self.put(f"/sys/class/drm/{whole}/modes", (modes or "") if forced or self.edids[whole] else "")
        return True

    def boot(self, drew=True):
        """The PC started: /run empty, the driver's outputs as they are."""
        shutil.rmtree(self.root + "/run")
        os.makedirs(self.root + "/run/osdos-display")
        self.put("/sys/module/drm/parameters/edid_firmware", "")
        for name, modes in self.edids.items():
            self.connector(name, modes)
        self.told = []
        self.run_("start")
        self.said = self.err.getvalue()
        if drew:
            self.run_("ready")
        return json.loads(self.get("/run/osdos-display/status"))

    def run_(self, what):
        self.err = io.StringIO()
        with contextlib.redirect_stderr(self.err):
            self.assertEqual(getattr(self.display, what)(), 0)

    def ask(self, line):
        stdin, sys.stdin = sys.stdin, io.StringIO(line + "\n")
        out = io.StringIO()
        try:
            with contextlib.redirect_stdout(out):
                self.run_("request")
        finally:
            sys.stdin = stdin
        return out.getvalue().strip()

    def status(self):
        return json.loads(self.get("/run/osdos-display/status"))

    def kept(self):
        return json.loads(self.get("/var/lib/osdos/display.json"))

    def env(self):
        return self.get("/run/osdos-display/env")

    def one_vga(self):
        self.card("card1", "0000:01:00.0", "radeon", VGA_1=None, DVI_I_1=None, HDMI_A_1="1920x1080\n")

    def test_what_is_offered(self):
        self.card("card0", "simple-framebuffer.0", "simple-framebuffer", Unknown_1="1024x768\n")
        self.card("card1", "0000:01:00.0", "i915", eDP_1="1366x768\n", VGA_1=None, HDMI_A_1=None, HDMI_A_2="1920x1080\n",
                  DP_1=None, Writeback_1=None)
        status = self.boot()
        ids = [o["id"] for o in status["options"]]
        self.assertEqual(ids[0], "auto")
        pictures = ["240p", "288p", "480i", "576i", "25 kHz", "31 kHz"]
        self.assertEqual(ids[1:], [f"HDMI-A-2@0000:01:00.0 {p}" for p in pictures] + [f"{VGA} {p}" for p in pictures])
        labels = {o["id"]: o["label"] for o in status["options"]}
        self.assertEqual(labels["auto"], "Automatic")
        self.assertEqual(labels[VGA + " 25 kHz"], "VGA 25 kHz")
        self.assertEqual(labels["HDMI-A-2@0000:01:00.0 240p"], "HDMI-2 240p")
        self.assertEqual((status["now"], status["next"], status["monitor"]), ("auto", "", ""))
        # Nothing is touched for a display that asks for its own picture.
        self.assertEqual(self.told, [])
        self.assertEqual(self.env(), "")

    def test_two_cards(self):
        # The kernel numbers the second card's outputs on: told by their
        # places, whichever driver came first.
        self.card("card0", "0000:02:00.0", "radeon", VGA_2=None)
        self.card("card1", "0000:01:00.0", "nouveau", VGA_1=None)
        labels = {o["id"]: o["label"] for o in self.boot()["options"]}
        self.assertEqual((labels[VGA + " 240p"], labels[CARD2 + " 240p"]), ("VGA-1 240p", "VGA-2 240p"))
        self.assertEqual(self.ask(CARD2 + " 240p"), "ok")
        self.boot()
        self.assertIn("OSDOS_KMS_CARD=card0\nOSDOS_KMS_OUTPUT=VGA-2\n", self.env())

    def test_put_on_at_the_next_start(self):
        self.one_vga()
        self.boot()
        self.assertEqual(self.ask(VGA + " 240p"), "ok")
        self.assertEqual((self.status()["now"], self.status()["next"]), ("auto", VGA + " 240p"))
        self.assertEqual(self.told, [])                         # nothing yet
        status = self.boot(drew=False)
        self.assertEqual((status["now"], status["next"], status["previous"]), (VGA + " 240p", "", "auto"))
        self.assertEqual(status["monitor"], self.display.ARCADE_15)
        self.assertEqual(self.env(), "OSDOS_KMS_CARD=card1\nOSDOS_KMS_OUTPUT=VGA-1\nOSDOS_KMS_MODE=1920x240\n")
        status_file = "/sys/class/drm/card1-VGA-1/status"
        self.assertEqual(self.told, [("/sys/module/drm/parameters/edid_firmware", "VGA-1:edid/osdos-display.bin"),
                                     (status_file, "detect"), (status_file, "on")])
        # The app started again before it drew: as it was put, not again.
        self.told = []
        self.run_("start")
        self.assertEqual(self.told, [])
        self.assertTrue(self.kept()["trying"])
        # Drawn on: it stays.
        self.run_("ready")
        self.assertFalse(self.kept()["trying"])
        self.assertEqual(self.boot()["now"], VGA + " 240p")
        # Another on the same output, then back to it by "previous".
        self.assertEqual(self.ask(VGA + " 480i"), "ok")
        self.assertEqual(self.boot()["now"], VGA + " 480i")
        self.assertIn("OSDOS_KMS_MODE=1440x480\n", self.env())
        self.assertEqual(self.ask("previous"), "ok")
        self.assertEqual(self.boot()["now"], VGA + " 240p")
        self.assertEqual(self.ask("auto"), "ok")
        status = self.boot()
        self.assertEqual((status["now"], status["monitor"], self.env(), self.told), ("auto", "", "", []))

    def test_a_digital_output(self):
        self.one_vga()
        self.boot()
        self.assertEqual(self.ask("HDMI-A-1@0000:01:00.0 240p"), "ok")
        self.boot()
        self.assertEqual(self.told[-1], ("/sys/class/drm/card1-HDMI-A-1/status", "on-digital"))
        with open(self.root + "/usr/lib/firmware/edid/osdos-display.bin", "rb") as f:
            self.assertTrue(f.read()[20] & 0x80)
        # Its adapter unplugged: another display where the picture goes, and
        # the output still offered.
        self.edids["card1-HDMI-A-1"] = None
        self.edids["card1-DVI-I-1"] = "1280x1024\n"
        status = self.boot()
        self.assertEqual((status["now"], self.env(), self.told), ("auto", "", []))
        self.assertEqual(self.kept()["now"], "HDMI-A-1@0000:01:00.0 240p")
        # Nothing else connected: it stays there, for a monitor whose adapter
        # comes up late.
        self.edids["card1-DVI-I-1"] = None
        self.assertEqual(self.boot()["now"], "HDMI-A-1@0000:01:00.0 240p")

    def test_an_arcade_monitor_beside_a_display(self):
        # Never seen by the driver, as it has no EDID: a TV on HDMI doesn't
        # take its picture.
        self.one_vga()
        self.boot()
        self.ask(VGA + " 240p")
        self.boot()
        self.assertEqual(self.boot()["now"], VGA + " 240p")

    def test_never_drawn_on(self):
        self.one_vga()
        self.boot()
        self.ask(VGA + " 240p")
        self.assertEqual(self.boot(drew=False)["now"], VGA + " 240p")
        status = self.boot()
        self.assertEqual((status["now"], status["next"], self.env()), ("auto", "", ""))
        self.assertIn("never drew on it, back to auto", self.said)
        self.assertEqual(self.boot()["now"], "auto")

    def test_not_taken_by_the_driver(self):
        self.one_vga()
        self.boot()
        self.ask(VGA + " 240p")
        self.boot()
        self.refuses.add("DVI-I-1")
        self.ask("DVI-I-1@0000:01:00.0 240p")
        # Back to the one before, in the same start, and no EDID left on it.
        status = self.boot()
        self.assertEqual(status["now"], VGA + " 240p")
        self.assertIn(("/sys/module/drm/parameters/edid_firmware", "none:none"), self.told)
        self.assertEqual(self.told[-1], ("/sys/class/drm/card1-VGA-1/status", "on"))
        self.assertIn("OSDOS_KMS_OUTPUT=VGA-1\n", self.env())
        self.assertEqual(self.boot()["now"], VGA + " 240p")

    def test_its_card_gone(self):
        self.one_vga()
        self.boot()
        self.ask(VGA + " 240p")
        self.boot()
        shutil.rmtree(self.root + "/sys/class/drm")
        self.edids = {}
        self.card("card1", "0000:05:00.0", "amdgpu", HDMI_A_1="1920x1080\n")
        self.assertEqual(self.boot()["now"], "auto")
        self.assertEqual(self.env(), "")

    def test_refuses_what_it_did_not_offer(self):
        self.one_vga()
        self.boot()
        for line in ("", "VGA-7@0000:01:00.0 240p", VGA + " 1080p", "../../etc", VGA):
            self.assertEqual(self.ask(line), "no such output", line)
        self.assertEqual(self.status()["next"], "")
        self.assertFalse(os.path.exists(self.root + "/var/lib/osdos/display.json"))

    def test_taken_back(self):
        self.one_vga()
        self.boot()
        self.ask(VGA + " 240p")
        self.assertEqual(self.ask("auto"), "ok")
        self.assertEqual(self.status()["next"], "")
        self.assertEqual(self.boot()["now"], "auto")

    def test_what_it_keeps_damaged(self):
        self.one_vga()
        for damaged in ("", "{", "[]", '{"now": 5, "next": null, "trying": "yes"}'):
            self.put("/var/lib/osdos/display.json", damaged)
            self.assertEqual(self.boot()["now"], "auto", damaged)


class Units(unittest.TestCase):
    def test_the_image_has_them(self):
        with open(PC + "/mkosi.postinst") as f:
            postinst = f.read()
        self.assertTrue(os.access(PC + "/files/display", os.X_OK))
        for file in ("display", "osdos-display.conf", "osdos-display-request.conf", "osdos-display-ready.path",
                     "osdos-display-ready.service"):
            self.assertIn("${PC}/" + file, postinst)
            self.assertTrue(os.path.exists(f"{PC}/files/{file}"), file)
        self.assertRegex(postinst, r"systemctl enable [^\n]*(\\\\\n[^\n]*)?osdos-display-ready\.path")
        # The request's unit is install.sh's, its command the PC's.
        with open(os.path.join(PC, "../../scripts/install.sh")) as f:
            self.assertIn('"display|next-start|', f.read())
        self.assertIn("osdos-display@.service.d", postinst)
        with open(PC + "/files/osdos-display-request.conf") as f:
            self.assertIn("\nExecStart=\nExecStart=/usr/lib/osdos/display request\n", f.read())


if __name__ == "__main__":
    unittest.main(verbosity=2)
