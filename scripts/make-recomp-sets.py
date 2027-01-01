#!/usr/bin/env python3
"""The Arcade module's list of the sets a recomp engine plays (its project's
"sets" in modules/arcade/recomp-projects.json: CPS-2 Recomp's
modules/arcade/recomp-sets.json, SF3comp's sf3comp-sets.json, Spelunkomp's
spelunkomp-sets.json, TAD reComp's tadrecomp-sets.json), made here from the
project's games/<id>/game.cfg at the release OSD/OS downloads
(scripts/engines.env's <its prefix>_VERSION: CPS2RECOMP_VERSION,
SF3COMP_VERSION, SPELUNKOMP_VERSION, TADRECOMP_VERSION).

CPS-2 Recomp (github.com/tmcleroy/cps2recomp, GPL-3.0-only) is a program per
game, each translated from one exact ROM set: game.cfg names that set
(rom_set), its parent (rom_parent, whose archive the program looks for
beside it), the other regions' sets that also play (other_set: each one's
program files, its key and, where they aren't the set's, its graphics, as
Final Fight's Japanese set has since 2.3.0), the set's
files with their CRC-32 (program, graphics, sound_program, samples and, on
a CPS-2 board, key), the players, the game's buttons, its display features
(display) and its board (board: a CPS-1 says so, a CPS-2 says nothing).
This keeps, for each game, what the Arcade module needs to tell which of
the games folder's sets the engine plays (ArcadeBackend, recomp::Catalog)
and to check a set's files against what its program reads
(recomp::checkSet()): those facts, and nothing of the games' code.

Left out: a game that reads two sets together (extra_set: vsav_definitive,
which needs vsavj and vsav2 at once), which a set of the folder alone
can't start. A set two games claim fails the run.

The same author's other projects of the toolkit name their sets' files in
game.cfg in their own boards' terms, read here as the same lists:

- SF3comp (github.com/tmcleroy/sf3comp: Capcom's CPS-3), its board's
  cartridge ROM (bios) and six SIMMs' chips (simm1 to simm6): the program
  the cartridge's ROM and SIMMs 1 and 2, the graphics SIMMs 3 to 6. The
  keys are worked out from the program, so there is no key file. The
  other games' sets sfiii3 shows stages of (stage_*) are left out: it
  starts without them.
- Spelunkomp (github.com/tmcleroy/spelunkomp: Cave's games on the CV1000,
  on Cave's 68000 board and on IGS's PGM, and those of Toaplan's second
  board, Psikyo's 68EC020 and SH-2 boards, Taito's F2, Seta's 68000 boards
  and SSV, Seibu's V30 boards and SPI, Kaneko's Super Nova and Face's
  LINDA), its files as "name:crc" or "name:crc@offset": a CV1000's program, NAND flash (nand) and sound ROMs; a 68000 board's
  (hardware = cave68k) program halves, second program, sprites and tile
  layers, Z80 program and samples; a PGM's (hardware = pgm) program, ARM
  program, factory RAM (nvram), tiles, sprites and samples; a Toaplan 2's
  (hardware = toaplan2) program, its video chips' tiles and text layer
  (tiles, tiles2, text), Z80 program and samples; a Psikyo SH's (hardware
  = psikyosh) program and data ROM, tiles and samples; a Psikyo 68EC020
  board's (hardware = psikyo) program halves, Z80 program, sprites, tiles
  and the sprites' table, and its samples (sound, sound_b); a Taito F2's
  (hardware = taitof2) program halves, Z80 program, tiles, sprites and
  samples; a Seta 68000 board's (hardware = seta) program halves, sprites,
  tiles (tiles, tiles_low) and samples; a Seta SSV's (hardware = ssv)
  programs, the ST010's program and data (data), sprites and samples; a
  LINDA's (hardware = linda) program halves, Z80 program, both layers'
  tiles (layer1, layer2), sprites and samples; a Seibu V30 board's (hardware =
  seibuv30, Raiden's; seibucop, Raiden II's) programs, text layer (chars),
  tiles and sprites, Z80 program and samples; a Seibu SPI's (hardware =
  seibuspi) program, text layer (chars, and those its region's set has of
  its own, chars_region), tiles and sprites, samples and the sound flash as
  the board comes (flash); a Super Nova's (hardware = skns) BIOS,
  the parent set's, program, sprites, both layers' tiles and samples. A
  68000 board's
  EEPROM file (eeprom) is left out: without it the game writes its own. A
  Toaplan 2's or a Psikyo SH's is the program's where game.cfg names it:
  the game reads the settings and scores the set has in it, and doesn't
  start without them. A screen turned on its side says so (rotate).

- Neogecomp (github.com/tmcleroy/neogecomp: SNK's Neo Geo MVS, hardware =
  neogeo) names in game.cfg only a few of a set's files: the rest are in
  the release's dat/neogecomp.dat (a Logiqx DAT made from game.cfg and its
  cartridges' table), read here from the dat folder beside the games
  folder. Each file goes in a list by its kind: the 68000's program (p, sp,
  ep) and a protection chip's (neo-sma), the sprites and the fix layer's
  tiles (c, s), the Z80's program (m), the samples (v). A game that lays its
  files out itself (rom_layout: 1.2.0's samsh5pf, svcplus) names each one's
  kind there, whatever the file is called. The neogeo BIOS
  set, every game's parent, gives the files the programs need of it: the
  MVS BIOS (sp-s2.sp1), the board's fix tiles and sound program
  (sfix.sfix, sm1.sm1) and the sprites' zoom table (000-lo.lo); the home
  console's BIOS files it reads if they are there are left out. A hack or
  translation in a set of its own names the game it is made of before the
  BIOS set (rom_parent = kof94 neogeo), and both are kept; a file of its
  own that has the original's CRC-32 (its patcher kept it) is kept with the
  SHA-1 game.cfg gives it. A game that plays another game's set with patch
  files beside it (patch_set) is left out.

TAD reComp (github.com/mehmetraif/TAD-Corporation-Games-reComp: TAD
Corporation's boards, Blood Bros., Cabal, Toki and Exzisus, each its
hardware) names them as CPS-2 Recomp does, with no key, and each game.cfg
gives its screen's height and frame rate (screen_height, refresh) besides
its width: its boards' pictures differ, so they are taken from there.

    python3 -I scripts/make-recomp-sets.py <checkout>/games 2.1.0

(Neogecomp's: with <checkout>/dat beside <checkout>/games.)

It needs Python 3 alone and writes the file in place (or to the path given
third). .github/workflows/engines.yml runs it at each release it raises a
project's version to, on a checkout of that release's tag.
"""
import json
import os
import re
import sys
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.normpath(os.path.join(HERE, "..", "modules", "arcade", "recomp-sets.json"))
# Each board's picture and frame as the programs run them, the board's own:
# CPS-1 and CPS-2 alike (cps2recomp's machine/machine.h: 8 MHz / 512 / 262,
# on video/video.h's 384 x 224); the CPS-3 (sf3comp's
# cps3recomp/machine/machine.h: 42.954545 MHz / 6 / 455 / 264, on
# runtime/system.h's 384 x 224); the CV1000 (spelunkomp's port/hw_cv1000.h:
# a frame of 16,661,563 ns, on machine/blitter.h's 320 x 240); Cave's 68000
# board (machine/cave68k.h: 17,408,000 ns, on machine/cave_video.h's
# 320 x 240, or the game's screen_width); the PGM (machine/pgm.h:
# 16,896,000 ns, on machine/igs023.h's 448 x 224); Toaplan's second board
# (machine/toaplan2.h: 16,832,000 ns, on machine/gp9001.h's 320 x 240);
# Psikyo's SH-2 board (machine/psikyosh.h: the SH-2's clock / 60, on its
# 320 x 224) and 68EC020 boards (machine/psikyo.h: 16,688,154 ns, on its
# 320 x 224); Taito's F2 (machine/taitof2.h: 16,651,127 ns, on its
# 320 x 224); Seta's 68000 boards (machine/seta.h: 17,408,000 ns, on its
# 384 x 240, or the game's screen_height); Face's LINDA (machine/linda.h:
# 16,666,667 ns, on its 320 x 224); Seta's SSV (port/hw_ssv.h: 16,614,924 ns, on machine/ssv.h's
# 352 x 240, or the game's screen_width); Seibu's V30 boards (Raiden's,
# machine/seibuv30.h: 16,768,000 ns, on its 256 x 224; Raiden II's,
# machine/seibucop.h: 18,022,125 ns, on its 320 x 240); Seibu's SPI (port/hw_seibuspi.h:
# 18,522,000 ns, on machine/seibuspi.h's 320 x 240); Kaneko's Super Nova
# (port/hw_skns.h: 16,779,340 ns, on machine/skns.h's 320 x 240); the Neo
# Geo (neogecomp's machine/neogeo.h: 16,896,000 ns, on machine/neo_video.h's
# 320 x 224). TAD reComp's boards: none here, each game.cfg's own.
SCREENS = {
    "cps1": (384, 224, round(8000000.0 / 512 / 262, 6)),
    "cps2": (384, 224, round(8000000.0 / 512 / 262, 6)),
    "cps3": (384, 224, round(42954545.0 / 6 / 455 / 264, 6)),
    "cv1000": (320, 240, round(1e9 / 16661563, 6)),
    "cave68k": (320, 240, round(1e9 / 17408000, 6)),
    "pgm": (448, 224, round(1e9 / 16896000, 6)),
    "toaplan2": (320, 240, round(1e9 / 16832000, 6)),
    "psikyosh": (320, 224, 60.0),
    "psikyo": (320, 224, round(1e9 / 16688154, 6)),
    "taitof2": (320, 224, round(1e9 / 16651127, 6)),
    "seta": (384, 240, round(1e9 / 17408000, 6)),
    "linda": (320, 224, round(1e9 / 16666667, 6)),
    "ssv": (352, 240, round(1e9 / 16614924, 6)),
    "seibuv30": (256, 224, round(1e9 / 16768000, 6)),
    "seibucop": (320, 240, round(1e9 / 18022125, 6)),
    "seibuspi": (320, 240, round(1e9 / 18522000, 6)),
    "skns": (320, 240, round(1e9 / 16779340, 6)),
    "neogeo": (320, 224, round(1e9 / 16896000, 6)),
}
# Spelunkomp's boards its game.cfg names (hardware); the CV1000 it doesn't.
SPELUNKOMP_BOARDS = ("cave68k", "pgm", "toaplan2", "psikyosh", "psikyo", "taitof2", "seta", "linda", "ssv",
                     "seibuv30", "seibucop", "seibuspi", "skns")
# TAD reComp's boards, by its game.cfg's hardware.
TAD_BOARDS = ("bloodbro", "cabal", "exzisus", "toki")
# The project whose games each board's are: the name the list's about gives.
PROJECTS = {"cps1": "CPS-2 Recomp", "cps2": "CPS-2 Recomp", "cps3": "SF3comp", "cv1000": "Spelunkomp"}
PROJECTS.update({board: "Spelunkomp" for board in SPELUNKOMP_BOARDS})
PROJECTS["neogeo"] = "Neogecomp"
PROJECTS.update({board: "TAD reComp Programs" for board in TAD_BOARDS})
# A Neo Geo set's files by kind, as MAME names them (their extensions, or
# a homebrew's letter and number before .bin: dig-p1.bin): the 68000's program (p, sp, ep) and a protection chip's (neo-sma), the
# sprites and the fix layer (c, s), the Z80's program (m), the samples (v).
NEOGEO_KINDS = ((re.compile(r"(\.(s?p|ep)[0-9]+|-p[0-9]+\.bin|neo-sma)$"), "program"),
                (re.compile(r"(\.[cs][0-9]+|-[cs][0-9]+\.bin)$"), "graphics"),
                (re.compile(r"(\.m[0-9]+|-m[0-9]+\.bin)$"), "sound_program"),
                (re.compile(r"(\.v[0-9]+|-v[0-9]+\.bin)$"), "samples"))
# The kinds of rom_layout's regions, a game's own layout of its files
# ("p:0:273-p1.bin:e3d18d3a c:0:273-c1d.bin:ec9fda8d", or with ":from:length"
# for a part of one; runtime/romset.cpp): the 68000's program, the sprites,
# the YM2610's two kinds of samples.
NEOGEO_REGIONS = {"p": "program", "c": "graphics", "a": "samples", "b": "samples"}
# What Neogecomp's programs read of the neogeo BIOS set (runtime/romset.cpp):
# the MVS BIOS, the board's fix tiles, the sprites' zoom table and the
# board's sound program. The home console's BIOS (neo-epo.bin, neo-po.bin)
# it takes only if it is there.
NEOGEO_BIOS = (("sp-s2.sp1", "program"), ("sfix.sfix", "graphics"), ("000-lo.lo", "graphics"),
               ("sm1.sm1", "sound_program"))
CRC = re.compile(r"^[0-9a-fA-F]{1,8}$")
# A file game.cfg gives with its SHA-1 too (patched_sums()): "name:crc/sha1".
PATCHED = re.compile(r"(?:^|[=:])([^=:]+):([0-9a-fA-F]{8})/([0-9a-fA-F]{40})(?=:|$)")
# The DATs read, by games folder (read_dat()).
DATS = {}
SET = re.compile(r"^[a-z0-9_]+$")
# The buttons of a game whose game.cfg names none, where they aren't a
# fighter's six, which the Arcade module takes a list naming none for (its
# Auto row's layout, ArcadeBackend::startRecomp()): Super Puzzle Fighter II
# Turbo's two, as MAME's spf2t has them.
BUTTONS_LEFT_OUT = {"puzzle_fighter": ["Turn left", "Turn right"]}


def read_cfg(path):
    """game.cfg's keys: a value each, those given again (other_set) a list."""
    keys = {}
    with open(path, encoding="utf-8") as f:
        for number, line in enumerate(f, 1):
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            if "=" not in line:
                raise SystemExit("%s:%d: no '=' in %r" % (path, number, line))
            key, value = line.split("=", 1)
            keys.setdefault(key.strip(), []).append(value.strip())
    return keys


def one(keys, key, default=""):
    values = keys.get(key)
    return values[-1] if values else default


def files(text, where):
    """A list of the set's files, "name:crc name:crc ...", as [name, crc]
    pairs: a graphics list's base ("@800000") left out, files joined with
    '+' (a word of several) each by itself, a word's "/be" and a file's
    offset ("name:crc@400000", Spelunkomp's) left out."""
    out = []
    for word in text.split():
        if word.startswith("@"):
            continue
        for part in word.split("+"):
            name, _, crc = part.partition(":")
            crc = re.split(r"[/@]", crc, maxsplit=1)[0]
            if not name or not CRC.match(crc):
                raise SystemExit("%s: %r is not a file and its CRC-32" % (where, part))
            out.append([name, crc.lower().zfill(8)])
    return out


def board_of(keys, path):
    """The game's board, by what its game.cfg names: Spelunkomp's or TAD
    reComp's hardware (a Super Nova's names its BIOS too), a CPS-3's
    cartridge ROM (bios) or a CV1000's NAND flash, else a CPS-1 or a CPS-2
    as CPS-2 Recomp's board key says."""
    hardware = one(keys, "hardware")
    if hardware:
        if hardware not in SPELUNKOMP_BOARDS + TAD_BOARDS + ("neogeo",):
            raise SystemExit("%s: hardware %r is not a board this script knows" % (path, hardware))
        return hardware
    if one(keys, "bios"):
        return "cps3"
    if one(keys, "nand"):
        return "cv1000"
    board = one(keys, "board").split()
    return "cps1" if board and board[0] in ("cps1", "cps1-classic") else "cps2"


def read_dat(folder):
    """The sets of the DAT files in the dat folder beside the games folder
    (Neogecomp's dat/neogecomp.dat): each set's files as [name, crc] pairs,
    None where there is no such folder. Read once a games folder, and only
    for a Neo Geo game."""
    if folder in DATS:
        return DATS[folder]
    where = os.path.join(os.path.dirname(os.path.abspath(folder)), "dat")
    if not os.path.isdir(where):
        DATS[folder] = None
        return None
    sets = {}
    for name in sorted(os.listdir(where)):
        if not name.endswith(".dat"):
            continue
        path = os.path.join(where, name)
        try:
            root = ET.parse(path).getroot()
        except ET.ParseError as e:
            raise SystemExit("%s: not a DAT file (%s)" % (path, e))
        for entry in root.iter("game"):
            files = []
            for rom in entry.iter("rom"):
                crc = rom.get("crc", "")
                if not rom.get("name") or not CRC.match(crc):
                    raise SystemExit("%s: %s's %r is not a file and its CRC-32" % (path, entry.get("name"), rom.get("name")))
                files.append([rom.get("name"), crc.lower().zfill(8)])
            sets[entry.get("name")] = files
    DATS[folder] = sets
    return sets


def patched_sums(keys):
    """The SHA-1 of each file a Neo Geo game's own game.cfg gives one of
    ("name:crc/sha1", in rom_changed after the file it stands for, or in fix,
    sound_program or rom_layout): a hack's whose patcher kept the original's
    CRC-32, which its CRC-32 alone wouldn't tell from the original's."""
    sums = {}
    for key in ("rom_changed", "rom_layout", "fix", "sound_program"):
        for word in one(keys, key).split():
            m = PATCHED.search(word)
            if m:
                sums[m.group(1), m.group(2).lower()] = m.group(3).lower()
    return sums


def neogeo_files(keys, folder, path):
    """A Neo Geo game's files in the list's lists: its set's by kind, as the
    DAT names them, and what the programs read of its parent, the BIOS set."""
    dat = read_dat(folder)
    if dat is None:
        raise SystemExit("%s: a Neo Geo game, and no dat folder beside the games folder names its set's files" % path)
    # (the BIOS set last, where a hack names the game it is made of first)
    main, parent = one(keys, "rom_set"), one(keys, "rom_parent", "neogeo").split()[-1]
    if main not in dat or parent not in dat:
        raise SystemExit("%s: the DAT has no %s set" % (path, main if main not in dat else parent))
    out = {"program": [], "graphics": [], "sound_program": [], "samples": [], "key": []}
    # The kinds the game names itself, where it lays its files out.
    said = {}
    for word in one(keys, "rom_layout").split():
        parts = word.split(":")
        if len(parts) not in (4, 6) or parts[0] not in NEOGEO_REGIONS:
            raise SystemExit("%s: rom_layout's %r is not 'region:place:file:crc[:from:length]'" % (path, word))
        said[parts[2]] = NEOGEO_REGIONS[parts[0]]
    if said:
        said[one(keys, "fix").partition(":")[0]] = "graphics"
        said[one(keys, "sound_program").partition(":")[0]] = "sound_program"
    sums = patched_sums(keys)
    for name, crc in dat[main]:
        kind = said.get(name) or next((k for pattern, k in NEOGEO_KINDS if pattern.search(name)), None)
        if kind is None:
            raise SystemExit("%s: the %s set's %s is not a kind of file this script knows" % (path, main, name))
        out[kind].append([name, crc] + ([sums[name, crc]] if (name, crc) in sums else []))
    bios = dict((name, crc) for name, crc in dat[parent])
    for name, kind in NEOGEO_BIOS:
        if name not in bios:
            raise SystemExit("%s: the DAT's %s set has no %s" % (path, parent, name))
        out[kind].append([name, bios[name]])
    return out


def board_files(keys, board, path, folder):
    """The game's files in the list's five lists, as its board's keys name
    them (a Neo Geo game's, as the DAT beside its games folder names them)."""
    if board == "neogeo":
        return neogeo_files(keys, folder, path)

    def of(*names):
        return [f for name in names for f in files(one(keys, name), path)]
    if board == "cps3":
        return {"program": of("bios", "simm1", "simm2"), "graphics": of("simm3", "simm4", "simm5", "simm6"),
                "sound_program": [], "samples": [], "key": []}
    if board == "cv1000":
        return {"program": of("program"), "graphics": of("nand"), "sound_program": [], "samples": of("sound"),
                "key": []}
    if board == "cave68k":
        return {"program": of("program", "program2"),
                "graphics": of("sprites", "layer0", "layer1", "layer2", "layer0_high", "layer1_high", "layer2_high"),
                "sound_program": of("z80"), "samples": of("sound", "sound2"), "key": []}
    if board == "pgm":
        return {"program": of("program", "arm_internal", "arm_external", "nvram"),
                "graphics": of("tiles", "sprite_pixels", "sprite_masks"), "sound_program": [],
                "samples": of("samples"), "key": []}
    if board == "toaplan2":
        return {"program": of("program", "eeprom"), "graphics": of("tiles", "tiles2", "text"),
                "sound_program": of("z80"), "samples": of("sound"), "key": []}
    if board == "psikyosh":
        return {"program": of("program", "data", "eeprom"), "graphics": of("tiles"), "sound_program": [],
                "samples": of("sound"), "key": []}
    if board == "psikyo":
        return {"program": of("program"), "graphics": of("sprites", "tiles", "sprite_table"),
                "sound_program": of("z80"), "samples": of("sound", "sound_b"), "key": []}
    if board == "taitof2":
        return {"program": of("program"), "graphics": of("tiles", "sprites"), "sound_program": of("z80"),
                "samples": of("sound"), "key": []}
    if board == "seta":
        return {"program": of("program"), "graphics": of("sprites", "tiles", "tiles_low"), "sound_program": [],
                "samples": of("sound"), "key": []}
    if board == "linda":
        return {"program": of("program"), "graphics": of("layer1", "layer2", "sprites"),
                "sound_program": of("z80"), "samples": of("sound"), "key": []}
    if board == "ssv":
        return {"program": of("program", "program2", "data"), "graphics": of("sprites"), "sound_program": [],
                "samples": of("sound", "sound2"), "key": []}
    if board in ("seibuv30", "seibucop"):
        return {"program": of("program", "program2"), "graphics": of("chars", "tiles", "sprites"),
                "sound_program": of("z80"), "samples": of("sound"), "key": []}
    if board == "seibuspi":
        return {"program": of("program"), "graphics": of("chars", "chars_region", "tiles", "sprites"),
                "sound_program": [], "samples": of("sound", "sound2", "flash"), "key": []}
    if board == "skns":
        return {"program": of("bios", "program"), "graphics": of("sprites", "tiles0", "tiles1"), "sound_program": [],
                "samples": of("sound"), "key": []}
    return {"program": of("program"), "graphics": of("graphics"), "sound_program": of("sound_program"),
            "samples": of("samples"), "key": [] if board == "cps1" else of("key")}


def game(folder, game_id):
    path = os.path.join(folder, game_id, "game.cfg")
    keys = read_cfg(path)
    gid = one(keys, "id", game_id)
    if gid != game_id:
        raise SystemExit("%s: id %s is not its folder's name" % (path, gid))
    if one(keys, "extra_set"):
        return None, "it reads %s and %s together, which one set of the folder can't start" % (
            one(keys, "rom_set"), one(keys, "extra_set"))
    if one(keys, "patch_set"):
        return None, "it plays %s with %s's patch files beside it, and the set is another game's" % (
            one(keys, "rom_set"), one(keys, "patch_set"))
    main = one(keys, "rom_set")
    if not SET.match(main):
        raise SystemExit("%s: rom_set %r is not a set's name" % (path, main))
    board = board_of(keys, path)
    if board in TAD_BOARDS:
        try:
            screen = {"width": int(one(keys, "screen_width")), "height": int(one(keys, "screen_height")),
                      "refresh": round(float(one(keys, "refresh")), 6)}
        except ValueError:
            raise SystemExit("%s: no screen_width, screen_height or refresh" % path)
    else:
        width, height, refresh = SCREENS[board]
        screen = {"width": int(one(keys, "screen_width", str(width))),
                  "height": int(one(keys, "screen_height", str(height))), "refresh": refresh}
    # A screen turned on its side (Spelunkomp's games), said only where it is.
    rotate = int(one(keys, "rotate", "0"))
    if rotate not in (0, 90, 180, 270):
        raise SystemExit("%s: rotate %d is not a turn of the screen" % (path, rotate))
    if rotate:
        screen["rotate"] = rotate
    # Its parent, or the parent and its BIOS set (a hack's: Neogecomp's
    # kof94te reads kof94 and neogeo), or none ("rom_parent =" empty).
    parent = " ".join(one(keys, "rom_parent", main).split())
    if not all(SET.match(name) for name in parent.split()):
        raise SystemExit("%s: rom_parent %r is not sets' names" % (path, parent))
    entry = {
        "id": gid,
        "name": one(keys, "name"),
        "set": main,
        "parent": parent,
        "setName": one(keys, "rom_name"),
        "board": board,
        "players": int(one(keys, "players", "2")),
        "buttons": [b.strip() for b in one(keys, "buttons").split("|") if b.strip()] or BUTTONS_LEFT_OUT.get(gid, []),
        "display": [d.split("|", 1)[0].strip() for d in keys.get("display", []) if d.strip()],
        "screen": screen,
        "files": board_files(keys, board, path, folder),
        "others": [],
    }
    if not entry["files"]["program"] or not entry["files"]["graphics"]:
        raise SystemExit("%s: no program or no graphics" % path)
    if board == "cps2" and not entry["files"]["key"]:
        raise SystemExit("%s: a CPS-2 game without its key" % path)
    for line in keys.get("other_set", []):
        # set | name | program | key, and its own graphics where it has them
        parts = [p.strip() for p in line.split("|")]
        if len(parts) not in (4, 5) or not SET.match(parts[0]):
            raise SystemExit("%s: other_set %r is not 'set | name | program | key [| graphics]'" % (path, line))
        other = {"set": parts[0], "name": parts[1], "program": files(parts[2], path),
                 "key": [] if board == "cps1" else files(parts[3], path)}
        # Said only where they aren't the set's: the list of a game without
        # any is as it was.
        graphics = files(parts[4], path) if len(parts) == 5 else []
        if graphics:
            other["graphics"] = graphics
        entry["others"].append(other)
    return entry, None


def make(folder, version):
    ids = sorted(d for d in os.listdir(folder) if os.path.isfile(os.path.join(folder, d, "game.cfg")))
    if not ids:
        raise SystemExit("%s has no <id>/game.cfg" % folder)
    games, left_out, claimed, projects = [], {}, {}, set()
    for game_id in ids:
        entry, why = game(folder, game_id)
        if entry is None:
            left_out[game_id] = why
            continue
        projects.add(PROJECTS[entry["board"]])
        for s in [entry["set"]] + [o["set"] for o in entry["others"]]:
            if claimed.get(s, game_id) != game_id:
                raise SystemExit("the set %s is both %s's and %s's" % (s, claimed[s], game_id))
            claimed[s] = game_id
        games.append(entry)
    if len(projects) > 1:
        raise SystemExit("%s has games of %s together, not one project's" % (folder, " and ".join(sorted(projects))))
    project = projects.pop() if projects else "CPS-2 Recomp"
    return {
        "about": "The sets " + project + " " + version + " plays, made by scripts/make-recomp-sets.py from "
                 "its games/<id>/game.cfg" + (" and dat/*.dat" if DATS.get(folder) else "") + ": "
                 "each game's program, its set, parent and other regions' sets, "
                 "their files' CRC-32, players, buttons and display. Not to be edited by hand.",
        "version": version,
        "games": games,
        "leftOut": left_out,
    }


def write(data, out):
    # A game a line or so: each game's lists kept on one line, the file
    # small enough to read in a diff of a raise.
    lines = ["{"]
    lines.append('  "about": %s,' % json.dumps(data["about"], ensure_ascii=False))
    lines.append('  "version": %s,' % json.dumps(data["version"]))
    lines.append('  "games": [')
    for n, g in enumerate(data["games"]):
        lines.append("    " + json.dumps(g, ensure_ascii=False, separators=(", ", ": "))
                     + ("," if n + 1 < len(data["games"]) else ""))
    lines.append("  ],")
    lines.append('  "leftOut": %s' % json.dumps(data["leftOut"], ensure_ascii=False, sort_keys=True))
    lines.append("}")
    tmp = out + ".part"
    with open(tmp, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    os.replace(tmp, out)


def main(argv):
    if len(argv) not in (3, 4):
        raise SystemExit("usage: make-recomp-sets.py <games folder> <version> [out]")
    folder, version = argv[1], argv[2]
    # A release's version, a pre-release's too ("0.2.0-beta.2").
    if not re.match(r"^[0-9]+(\.[0-9]+)+(-[0-9A-Za-z.]+)?$", version):
        raise SystemExit("%r is not a version" % version)
    out = argv[3] if len(argv) == 4 else OUT
    data = make(folder, version)
    write(data, out)
    print("%s: %d games, %d left out (%s)" % (out, len(data["games"]), len(data["leftOut"]),
                                               ", ".join(sorted(data["leftOut"])) or "none"))


if __name__ == "__main__":
    main(sys.argv)
