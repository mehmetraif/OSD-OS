#!/usr/bin/env python3
"""The Arcade module's list of the sets a recomp engine plays (CPS-2
Recomp's: modules/arcade/recomp-sets.json, its project's "sets" in
modules/arcade/recomp-projects.json), made here from the project's
games/<id>/game.cfg at the release OSD/OS downloads (scripts/engines.env's
<its prefix>_VERSION: CPS2RECOMP_VERSION).

CPS-2 Recomp (github.com/tmcleroy/cps2recomp, GPL-3.0-only) is a program per
game, each translated from one exact ROM set: game.cfg names that set
(rom_set), its parent (rom_parent, whose archive the program looks for
beside it), the other regions' sets that also play (other_set), the set's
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

    python3 -I scripts/make-recomp-sets.py <checkout>/games 2.1.0

It needs Python 3 alone and writes the file in place (or to the path given
third). .github/workflows/engines.yml runs it at each release it raises a
project's version to, on a checkout of that release's tag.
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.normpath(os.path.join(HERE, "..", "modules", "arcade", "recomp-sets.json"))
# Both boards' frames as the programs run them, the board's own
# (cps2recomp's machine/machine.h: 8 MHz / 512 / 262, for CPS-1 and CPS-2
# alike), on the board's 384 x 224 picture (video/video.h).
WIDTH, HEIGHT = 384, 224
REFRESH = round(8000000.0 / 512 / 262, 6)
CRC = re.compile(r"^[0-9a-fA-F]{1,8}$")
SET = re.compile(r"^[a-z0-9_]+$")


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
    '+' (a word of several) each by itself, a word's "/be" left out."""
    out = []
    for word in text.split():
        if word.startswith("@"):
            continue
        for part in word.split("+"):
            name, _, crc = part.partition(":")
            crc = crc.split("/", 1)[0]
            if not name or not CRC.match(crc):
                raise SystemExit("%s: %r is not a file and its CRC-32" % (where, part))
            out.append([name, crc.lower().zfill(8)])
    return out


def game(folder, game_id):
    path = os.path.join(folder, game_id, "game.cfg")
    keys = read_cfg(path)
    gid = one(keys, "id", game_id)
    if gid != game_id:
        raise SystemExit("%s: id %s is not its folder's name" % (path, gid))
    if one(keys, "extra_set"):
        return None, "it reads %s and %s together, which one set of the folder can't start" % (
            one(keys, "rom_set"), one(keys, "extra_set"))
    main = one(keys, "rom_set")
    if not SET.match(main):
        raise SystemExit("%s: rom_set %r is not a set's name" % (path, main))
    board = one(keys, "board").split()
    cps1 = bool(board) and board[0] in ("cps1", "cps1-classic")
    entry = {
        "id": gid,
        "name": one(keys, "name"),
        "set": main,
        "parent": one(keys, "rom_parent", main),
        "setName": one(keys, "rom_name"),
        "board": "cps1" if cps1 else "cps2",
        "players": int(one(keys, "players", "2")),
        "buttons": [b.strip() for b in one(keys, "buttons").split("|") if b.strip()],
        "display": [d.split("|", 1)[0].strip() for d in keys.get("display", []) if d.strip()],
        "screen": {"width": WIDTH, "height": HEIGHT, "refresh": REFRESH},
        "files": {
            "program": files(one(keys, "program"), path),
            "graphics": files(one(keys, "graphics"), path),
            "sound_program": files(one(keys, "sound_program"), path),
            "samples": files(one(keys, "samples"), path),
            "key": [] if cps1 else files(one(keys, "key"), path),
        },
        "others": [],
    }
    if not entry["files"]["program"] or not entry["files"]["graphics"]:
        raise SystemExit("%s: no program or no graphics" % path)
    if not cps1 and not entry["files"]["key"]:
        raise SystemExit("%s: a CPS-2 game without its key" % path)
    for line in keys.get("other_set", []):
        # set | name | program | key
        parts = [p.strip() for p in line.split("|")]
        if len(parts) != 4 or not SET.match(parts[0]):
            raise SystemExit("%s: other_set %r is not 'set | name | program | key'" % (path, line))
        entry["others"].append({"set": parts[0], "name": parts[1], "program": files(parts[2], path),
                                "key": [] if cps1 else files(parts[3], path)})
    return entry, None


def make(folder, version):
    ids = sorted(d for d in os.listdir(folder) if os.path.isfile(os.path.join(folder, d, "game.cfg")))
    if not ids:
        raise SystemExit("%s has no <id>/game.cfg" % folder)
    games, left_out, claimed = [], {}, {}
    for game_id in ids:
        entry, why = game(folder, game_id)
        if entry is None:
            left_out[game_id] = why
            continue
        for s in [entry["set"]] + [o["set"] for o in entry["others"]]:
            if claimed.get(s, game_id) != game_id:
                raise SystemExit("the set %s is both %s's and %s's" % (s, claimed[s], game_id))
            claimed[s] = game_id
        games.append(entry)
    return {
        "about": "The sets CPS-2 Recomp " + version + " plays, made by scripts/make-recomp-sets.py from "
                 "its games/<id>/game.cfg: each game's program, its set, parent and other regions' sets, "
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
