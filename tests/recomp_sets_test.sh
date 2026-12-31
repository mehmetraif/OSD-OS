#!/bin/bash
# scripts/make-recomp-sets.py on made-up games (tests/data/recomp/games):
# each game's set, parent and other regions' sets with their files' CRC-32,
# its board, players, buttons and display; a game that reads two sets
# together left out; and a set two games claim, a CRC that isn't one and a
# version that isn't one refused. The same on SF3comp's, Spelunkomp's and
# TAD reComp's layouts of game.cfg (tests/data/recomp/cps3, cave and tad: the
# CPS-3, the CV1000, Cave's 68000 board, the PGM, TAD Corporation's boards),
# games of two projects in one folder refused; and each list the app ships of
# the release engines.env pins.
#
#   recomp_sets_test.sh <path to make-recomp-sets.py> <tests/data/recomp>
set -euo pipefail

script=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
data=$(cd "$2" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

failures=0
check() {
    local name=$1 expected=$2 actual=$3
    if [ "$expected" == "$actual" ]; then
        echo "PASS: $name"
    else
        echo "FAIL: $name"
        diff <(printf '%s\n' "$expected") <(printf '%s\n' "$actual") || true
        failures=$((failures + 1))
    fi
}
# What the file says, by a Python expression of it (d).
say() {
    python3 -I -c 'import json, sys; d = json.load(open(sys.argv[1])); print(eval(sys.argv[2]))' "$work/out.json" "$1"
}

said=$(python3 -I "$script" "$data/games" 2.1.0 "$work/out.json")
check "the run says what it made" "$work/out.json: 2 games, 1 left out (pair)" "$said"
check "the version" "2.1.0" "$(say 'd["version"]')"
check "the games, by id" "['brawler', 'fighter']" "$(say '[g["id"] for g in d["games"]]')"
check "pair left out, and why" "it reads tfightu and tpair2 together, which one set of the folder can't start" \
      "$(say 'd["leftOut"]["pair"]')"
fighter='[g for g in d["games"] if g["id"] == "fighter"][0]'
brawler='[g for g in d["games"] if g["id"] == "brawler"][0]'
check "its set, parent and name" "tfightu tfight Test Fighter (USA 990101) Test Fighter" \
      "$(say "' '.join([$fighter[k] for k in ('set', 'parent', 'setName', 'name')])")"
check "a CPS-2 board" "cps2" "$(say "$fighter['board']")"
check "two players by default, its buttons and display" "2 ['Punch', 'Kick'] ['widescreen']" \
      "$(say "' '.join(str($fighter[k]) for k in ('players', 'buttons', 'display'))")"
check "the board's picture and rate" "{'width': 384, 'height': 224, 'refresh': 59.637405}" "$(say "$fighter['screen']")"
check "its program's files, the CRCs in eight digits" \
      "[['tfu.03', '0000abcd'], ['tfu.04', '12345678'], ['tf.05', '9abcdef0']]" \
      "$(say "$fighter['files']['program']")"
check "graphics: the base left out, joined files each by itself" \
      "[['tf.13m', '11111111'], ['tf.15m', '22222222'], ['tf.17m', '33333333'], ['tf.19m', '44444444']]" \
      "$(say "$fighter['files']['graphics']")"
check "its key" "[['tfightu.key', '88888888']]" "$(say "$fighter['files']['key']")"
check "the other regions' sets" "['tfight', 'tfightj']" "$(say "[o['set'] for o in $fighter['others']]")"
check "an other set's program, a word's /be left out, and its key" \
      "[['tfj.03', 'bbbb0001'], ['tfj.04', 'bbbb0002'], ['tf.05', '9abcdef0']] [['tfightj.key', 'bbbb0003']]" \
      "$(say "str($fighter['others'][1]['program']) + ' ' + str($fighter['others'][1]['key'])")"
check "a CPS-1 board, no key, its players" "cps1 [] 3" \
      "$(say "' '.join(str(x) for x in ($brawler['board'], $brawler['files']['key'], $brawler['players']))")"
check "an other set with graphics of its own, its joined files each by itself, no key" \
      "tbrawlj [['tbj_36.10f', 'd0d0d001'], ['tbj_42.10h', 'd0d0d002']] [] [['tbj_01.4a', 'd0d0d003'], ['tbj_02.5a', 'd0d0d004'], ['tbj_03.6a', 'd0d0d005']]" \
      "$(say "' '.join(str($brawler['others'][0][k]) for k in ('set', 'program', 'key', 'graphics'))")"
check "an other set without graphics of its own says none" "False" \
      "$(say "'graphics' in $fighter['others'][1]")"

# Refused: a set two games claim, a CRC that isn't one, no version; a
# pre-release's version taken.
mkdir -p "$work/twice"
cp -r "$data/games/fighter" "$work/twice/"
mkdir -p "$work/twice/again"
sed -e 's/^id = fighter/id = again/' "$data/games/fighter/game.cfg" > "$work/twice/again/game.cfg"
if out=$(python3 -I "$script" "$work/twice" 2.1.0 "$work/twice.json" 2>&1); then
    check "a set two games claim" "refused" "made"
else
    check "a set two games claim" "the set tfightu is both again's and fighter's" "$out"
fi
mkdir -p "$work/badcrc/bad"
sed -e 's/tfu.03:0000abcd/tfu.03:zz/' "$data/games/fighter/game.cfg" | sed -e 's/^id = fighter/id = bad/' \
    > "$work/badcrc/bad/game.cfg"
if python3 -I "$script" "$work/badcrc" 2.1.0 "$work/bad.json" > /dev/null 2>&1; then
    check "a CRC that isn't one" "refused" "made"
else
    check "a CRC that isn't one" "refused" "refused"
fi
if python3 -I "$script" "$data/games" latest "$work/v.json" > /dev/null 2>&1; then
    check "a version that isn't one" "refused" "made"
else
    check "a version that isn't one" "refused" "refused"
fi
if python3 -I "$script" "$data/games" 0.2.0-beta.2 "$work/beta.json" > /dev/null 2>&1; then
    check "a pre-release's version" "0.2.0-beta.2" \
          "$(python3 -I -c 'import json, sys; print(json.load(open(sys.argv[1]))["version"])' "$work/beta.json")"
else
    check "a pre-release's version" "made" "refused"
fi
check "nothing written for a run refused" "no" "$([ -e "$work/twice.json" ] || [ -e "$work/bad.json" ] && echo yes || echo no)"
check "CPS-2 Recomp's list says so" "The sets CPS-2 Recomp 2.1.0 plays" \
      "$(python3 -I "$script" "$data/games" 2.1.0 "$work/out.json" > /dev/null && say 'd["about"].split(",")[0]')"

# SF3comp's games (tests/data/recomp/cps3): a CPS-3's cartridge ROM and
# SIMMs, the program SIMMs 1 and 2 and the graphics 3 to 6, no key, the
# stages' other sets left out; the CPS-3's frame.
said=$(python3 -I "$script" "$data/cps3" 0.2.0-beta.2 "$work/out.json")
check "SF3comp: the run says what it made" "$work/out.json: 1 games, 0 left out (none)" "$said"
check "SF3comp: its list says so" "The sets SF3comp 0.2.0-beta.2 plays" "$(say 'd["about"].split(",")[0]')"
street='d["games"][0]'
check "SF3comp: its set, parent and board" "street tstreet3 tstreet cps3" \
      "$(say "' '.join($street[k] for k in ('id', 'set', 'parent', 'board'))")"
check "SF3comp: the program, the cartridge's ROM and SIMMs 1 and 2" \
      "[['tstreet3_nocd.29f400.u2', 'a0000001'], ['ts3-simm1.0', 'a0000011'], ['ts3-simm1.1', 'a0000012']]" \
      "$(say "$street['files']['program']")"
check "SF3comp: the graphics, SIMMs 3 to 6, the stages' sets left out" \
      "[['ts3-simm3.0', 'a0000031'], ['ts3-simm3.1', 'a0000032'], ['ts3-simm4.0', 'a0000041']]" \
      "$(say "$street['files']['graphics']")"
check "SF3comp: no key, sound or samples of their own" "[] [] [] []" \
      "$(say "' '.join(str(x) for x in ($street['files']['key'], $street['files']['sound_program'], $street['files']['samples'], $street['others']))")"
check "SF3comp: the CPS-3's picture and rate, its display" \
      "{'width': 384, 'height': 224, 'refresh': 59.599491} ['widescreen'] 2" \
      "$(say "' '.join(str($street[k]) for k in ('screen', 'display', 'players'))")"

# Spelunkomp's games (tests/data/recomp/cave): the CV1000, Cave's 68000
# board, the PGM, Toaplan's second board, Psikyo's SH-2 and 68EC020 boards,
# Taito's F2, Seta's 68000 boards and SSV, Seibu's V30 boards and SPI,
# Kaneko's Super Nova and Face's LINDA, files at offsets, turned screens, the
# 68000 board's EEPROM left out and the others' kept.
said=$(python3 -I "$script" "$data/cave" 0.7.0-beta.1 "$work/out.json")
check "Spelunkomp: the run says what it made" "$work/out.json: 15 games, 0 left out (none)" "$said"
check "Spelunkomp: its list says so" "The sets Spelunkomp 0.7.0-beta.1 plays" "$(say 'd["about"].split(",")[0]')"
check "Spelunkomp: each game's board" "ace psikyo, bee cave68k, cop seibucop, face linda, front taitof2, nova skns, pgmgame pgm, raider toaplan2, region seibuspi, shark seta, shooter cv1000, spi seibuspi, strato ssv, vthirty seibuv30, wing psikyosh" \
      "$(say "', '.join(g['id'] + ' ' + g['board'] for g in d['games'])")"
shooter='[g for g in d["games"] if g["id"] == "shooter"][0]'
bee='[g for g in d["games"] if g["id"] == "bee"][0]'
pgm='[g for g in d["games"] if g["id"] == "pgmgame"][0]'
check "Spelunkomp: a CV1000's program, its NAND flash, its sound ROMs" \
      "[['tshoot_u4', 'b0000001']] [['tshoot_u2', 'b0000002']] [['u23', 'b0000003'], ['u24', 'b0000004']]" \
      "$(say "' '.join(str($shooter['files'][k]) for k in ('program', 'graphics', 'samples'))")"
check "Spelunkomp: a CV1000's frame, turned, its set its own parent" \
      "{'width': 320, 'height': 240, 'refresh': 60.018379, 'rotate': 270} tshoot tshoot" \
      "$(say "' '.join(str($shooter[k]) for k in ('screen', 'set', 'parent'))")"
check "Spelunkomp: its buttons" "['Shot', 'Bomb', 'Full auto']" "$(say "$shooter['buttons']")"
check "Spelunkomp: a 68000 board's programs, its layers' files, its Z80's and samples" \
      "[['tb.u27', 'c0000001'], ['tb.u26', 'c0000002'], ['tb2.u1', 'c0000003']] [['tb.u50', 'c0000010'], ['tb.u51', 'c0000011'], ['tb.u60', 'c0000020'], ['tb.u62', 'c0000021'], ['tb.u65', 'c0000022']] [['tb.u9', 'c0000030']] [['tb.u48', 'c0000040'], ['tb.u47', 'c0000041']]" \
      "$(say "' '.join(str($bee['files'][k]) for k in ('program', 'graphics', 'sound_program', 'samples'))")"
check "Spelunkomp: no EEPROM file looked for" "no" \
      "$(say "'yes' if any(f[0] == 'tbee_world.nv' for l in $bee['files'].values() for f in l) else 'no'")"
check "Spelunkomp: a 68000 board's frame on its wider screen, its parent" \
      "{'width': 384, 'height': 240, 'refresh': 57.444853, 'rotate': 90} tbeep" \
      "$(say "str($bee['screen']) + ' ' + $bee['parent']")"
check "Spelunkomp: a PGM's files, their offsets left out" \
      "[['tpgm_bios.u37', 'd0000001'], ['tpgm.u45', 'd0000002'], ['tpgm_arm.bin', 'd0000003'], ['tpgm_defaults.nv', 'd0000004']] [['pgm_t01s.rom', 'd0000010'], ['tpgm.u19', 'd0000011'], ['tpgm.u7', 'd0000012'], ['tpgm.u1', 'd0000013']] [['pgm_m01s.rom', 'd0000020'], ['tpgm.u17', 'd0000021']]" \
      "$(say "' '.join(str($pgm['files'][k]) for k in ('program', 'graphics', 'samples'))")"
check "Spelunkomp: a PGM's frame, turned, the BIOS set its parent" \
      "{'width': 448, 'height': 224, 'refresh': 59.185606, 'rotate': 270} pgm" \
      "$(say "str($pgm['screen']) + ' ' + $pgm['parent']")"
raider='[g for g in d["games"] if g["id"] == "raider"][0]'
wing='[g for g in d["games"] if g["id"] == "wing"][0]'
check "Spelunkomp: a Toaplan 2's program and EEPROM, both chips' tiles and its text, its Z80's and samples" \
      "[['tr0.u22', 'f0000001'], ['tr1.u23', 'f0000002'], ['eeprom-traider.bin', 'f0000030']] [['tr-1.bin', 'f0000010'], ['tr-2.bin', 'f0000011'], ['tr-5.bin', 'f0000012'], ['tr.u81', 'f0000013']] [['tr.u77', 'f0000003']] [['tr-6.bin', 'f0000020']]" \
      "$(say "' '.join(str($raider['files'][k]) for k in ('program', 'graphics', 'sound_program', 'samples'))")"
check "Spelunkomp: a Toaplan 2's frame, turned, its parent" \
      "{'width': 320, 'height': 240, 'refresh': 59.410646, 'rotate': 270} traiderj traider" \
      "$(say "' '.join(str($raider[k]) for k in ('screen', 'set', 'parent'))")"
check "Spelunkomp: a Psikyo SH's program, data and EEPROM, its tiles and samples, no Z80" \
      "[['1_prog_h.u17', 'a1000001'], ['2_prog_l.u16', 'a1000002'], ['3_data.u1', 'a1000003'], ['eeprom-twing.bin', 'a1000030']] [['0l.u3', 'a1000010'], ['0h.u10', 'a1000011']] [] [['sound.u9', 'a1000020']]" \
      "$(say "' '.join(str($wing['files'][k]) for k in ('program', 'graphics', 'sound_program', 'samples'))")"
check "Spelunkomp: a Psikyo SH's frame, turned, its set its own parent" \
      "{'width': 320, 'height': 224, 'refresh': 60.0, 'rotate': 270} twing" \
      "$(say "str($wing['screen']) + ' ' + $wing['parent']")"
ace='[g for g in d["games"] if g["id"] == "ace"][0]'
front='[g for g in d["games"] if g["id"] == "front"][0]'
nova='[g for g in d["games"] if g["id"] == "nova"][0]'
spi='[g for g in d["games"] if g["id"] == "spi"][0]'
strato='[g for g in d["games"] if g["id"] == "strato"][0]'
check "Spelunkomp: a Psikyo's program, sprites, tiles and sprites' table, its Z80's and both kinds of samples" \
      "[['1-u40.bin', 'a2000001'], ['2-u41.bin', 'a2000002']] [['u20.bin', 'a2000010'], ['u22.bin', 'a2000011'], ['u34.bin', 'a2000012'], ['u1.bin', 'a2000013']] [['3-u63.bin', 'a2000003']] [['u61.bin', 'a2000020'], ['u62.bin', 'a2000021']]" \
      "$(say "' '.join(str($ace['files'][k]) for k in ('program', 'graphics', 'sound_program', 'samples'))")"
check "Spelunkomp: a Psikyo's frame, not turned" \
      "{'width': 320, 'height': 224, 'refresh': 59.922745} tace" \
      "$(say "str($ace['screen']) + ' ' + $ace['parent']")"
check "Spelunkomp: a Taito F2's program, tiles and sprites, its Z80's and samples" \
      "[['f2-09.ic42', 'a3000001'], ['f2-08.ic41', 'a3000002']] [['f2-02.ic59', 'a3000010'], ['f2-03.ic19', 'a3000011']] [['f2-12.ic49', 'a3000003']] [['f2-01.ic29', 'a3000020']]" \
      "$(say "' '.join(str($front['files'][k]) for k in ('program', 'graphics', 'sound_program', 'samples'))")"
check "Spelunkomp: a Taito F2's frame, turned" \
      "{'width': 320, 'height': 224, 'refresh': 60.055995, 'rotate': 270} tfront" \
      "$(say "str($front['screen']) + ' ' + $front['parent']")"
check "Spelunkomp: a Super Nova's BIOS with its program, its sprites and both layers' tiles, its samples" \
      "[['tsknsa1.u10', 'a4000001'], ['tn01.u6', 'a4000002'], ['tn01.u4', 'a4000003']] [['tn100.u21', 'a4000010'], ['tn200.u17', 'a4000011'], ['tn210.u3', 'a4000012']] [] [['tn300.u1', 'a4000020']]" \
      "$(say "' '.join(str($nova['files'][k]) for k in ('program', 'graphics', 'sound_program', 'samples'))")"
check "Spelunkomp: a Super Nova's frame, turned, the BIOS set its parent" \
      "{'width': 320, 'height': 240, 'refresh': 59.5971, 'rotate': 90} skns" \
      "$(say "str($nova['screen']) + ' ' + $nova['parent']")"
check "Spelunkomp: a Seibu SPI's program, its text, tiles and sprites, its samples and flash" \
      "[['tr_prg0.u0211', 'a5000001'], ['tr_prg1.u0212', 'a5000002']] [['tr_5.u0423', 'a5000010'], ['tr_bg1-d.u0415', 'a5000011'], ['tr_obj-1.u0322', 'a5000012']] [] [['tr_pcm.u0217', 'a5000020'], ['tr_8.u0216', 'a5000021'], ['flash0_blank.u1053', 'a5000022']]" \
      "$(say "' '.join(str($spi['files'][k]) for k in ('program', 'graphics', 'sound_program', 'samples'))")"
check "Spelunkomp: a Seibu SPI's frame, turned" \
      "{'width': 320, 'height': 240, 'refresh': 53.98985, 'rotate': 270} traid" \
      "$(say "str($spi['screen']) + ' ' + $spi['parent']")"
region='[g for g in d["games"] if g["id"] == "region"][0]'
check "Spelunkomp: a Seibu SPI's text of its region's own with its parent's" \
      "[['r_5.413', 'aa000010'], ['r_5r.u0413', 'aa000011'], ['r_bg-11.415', 'aa000012'], ['r_obj-1.322', 'aa000013']] tregiono tregion" \
      "$(say "' '.join(str(v) for v in ($region['files']['graphics'], $region['set'], $region['parent']))")"
shark='[g for g in d["games"] if g["id"] == "shark"][0]'
face='[g for g in d["games"] if g["id"] == "face"][0]'
check "Spelunkomp: a Seta 68000 board's program, its sprites and both kinds of tiles, its samples, no Z80" \
      "[['fq1.201', 'a8000001'], ['fq2.200', 'a8000002']] [['fq4.202', 'a8000010'], ['fq6.152', 'a8000011'], ['fq5.205', 'a8000012']] [] [['fq7.26', 'a8000020']]" \
      "$(say "' '.join(str($shark['files'][k]) for k in ('program', 'graphics', 'sound_program', 'samples'))")"
check "Spelunkomp: a Seta 68000 board's frame, as tall as its game's picture, turned" \
      "{'width': 384, 'height': 224, 'refresh': 57.444853, 'rotate': 270} tshark" \
      "$(say "str($shark['screen']) + ' ' + $shark['parent']")"
check "Spelunkomp: a LINDA's program, both layers' tiles and its sprites, its Z80's and samples" \
      "[['tf-pe-u.bin', 'a9000001'], ['tf-po-u.bin', 'a9000002']] [['tf-b0-0.u58', 'a9000010'], ['tf-b1-0.u60', 'a9000011'], ['tf-se-0.u82', 'a9000012'], ['tf-so-0.u83', 'a9000013']] [['tf-ps.u9', 'a9000003']] [['tfsn-00.u53', 'a9000020']]" \
      "$(say "' '.join(str($face['files'][k]) for k in ('program', 'graphics', 'sound_program', 'samples'))")"
check "Spelunkomp: a LINDA's frame, turned" \
      "{'width': 320, 'height': 224, 'refresh': 59.999999, 'rotate': 270} tface" \
      "$(say "str($face['screen']) + ' ' + $face['parent']")"
vthirty='[g for g in d["games"] if g["id"] == "vthirty"][0]'
cop='[g for g in d["games"] if g["id"] == "cop"][0]'
check "Spelunkomp: a Seibu V30 board's two programs, its text, tiles and sprites, its Z80's and samples" \
      "[['1.u0253', 'a7000001'], ['2.u0252', 'a7000002'], ['5.u042', 'a7000003']] [['9', 'a7000010'], ['tv420', 'a7000011'], ['tv440', 'a7000012']] [['8.u212', 'a7000020']] [['7.u203', 'a7000021']] []" \
      "$(say "' '.join(str($vthirty['files'][k]) for k in ('program', 'graphics', 'sound_program', 'samples', 'key'))")"
check "Spelunkomp: a Seibu V30 board's frame, turned" \
      "{'width': 256, 'height': 224, 'refresh': 59.637405, 'rotate': 270} tvthirty" \
      "$(say "str($vthirty['screen']) + ' ' + $vthirty['parent']")"
check "Spelunkomp: a Seibu COP board's files" \
      "[['tc1.u0211', 'a7100001']] [['tc7.u0724', 'a7100010'], ['tcbg1.u075', 'a7100011'], ['tcobj1.u0811', 'a7100012']] [['tc5.u1110', 'a7100020']] [['tc6.u1017', 'a7100021']]" \
      "$(say "' '.join(str($cop['files'][k]) for k in ('program', 'graphics', 'sound_program', 'samples'))")"
check "Spelunkomp: a Seibu COP board's frame, turned" \
      "{'width': 320, 'height': 240, 'refresh': 55.487352, 'rotate': 270} tcop" \
      "$(say "str($cop['screen']) + ' ' + $cop['parent']")"
check "Spelunkomp: an SSV's programs and ST010, its sprites and both banks of samples" \
      "[['ts-pd0.u26', 'a6000001'], ['ts.u37', 'a6000002'], ['st010.bin', 'a6000003']] [['ts-a0.u41', 'a6000010'], ['ts-b0.u25', 'a6000011']] [] [['ts-s0.u22', 'a6000020'], ['ts-s1.u7', 'a6000021']]" \
      "$(say "' '.join(str($strato['files'][k]) for k in ('program', 'graphics', 'sound_program', 'samples'))")"
check "Spelunkomp: an SSV's frame, as wide as its game's picture" \
      "{'width': 336, 'height': 240, 'refresh': 60.186854, 'rotate': 270} tstrato" \
      "$(say "str($strato['screen']) + ' ' + $strato['parent']")"

# TAD reComp's games (tests/data/recomp/tad): TAD Corporation's boards, each
# game's screen as its game.cfg gives it, no key, other sets with their own
# graphics or not, a clone of its own with its parent.
said=$(python3 -I "$script" "$data/tad" 0.0.1 "$work/out.json")
check "TAD reComp: the run says what it made" "$work/out.json: 2 games, 0 left out (none)" "$said"
check "TAD reComp: its list says so" "The sets TAD reComp Programs 0.0.1 plays" "$(say 'd["about"].split(",")[0]')"
brawl='[g for g in d["games"] if g["id"] == "brawl"][0]'
brawlk='[g for g in d["games"] if g["id"] == "brawlk"][0]'
check "TAD reComp: each game's set, parent and board" "brawl tbrawl tbrawl cabal, brawlk tbrawlk tbrawl toki" \
      "$(say "', '.join(' '.join(g[k] for k in ('id', 'set', 'parent', 'board')) for g in d['games'])")"
check "TAD reComp: a game's files, no key" \
      "[['tb.7h', 'e0000001'], ['tb.6h', 'e0000002']] [['tb.6s', 'e0000020'], ['tb_bg1.bin', 'e0000021']] [['tb.3n', 'e0000010']] [['tb.1s', 'e0000030']] []" \
      "$(say "' '.join(str($brawl['files'][k]) for k in ('program', 'graphics', 'sound_program', 'samples', 'key'))")"
check "TAD reComp: each game's screen its game.cfg's" \
      "{'width': 256, 'height': 224, 'refresh': 59.6} {'width': 256, 'height': 224, 'refresh': 59.630292}" \
      "$(say "str($brawl['screen']) + ' ' + str($brawlk['screen'])")"
check "TAD reComp: the other sets, one with graphics of its own" \
      "tbrawlj [['tbj.7h', 'e0000101'], ['tb.6h', 'e0000002']] [] none; tbrawlu [['tbu.7h', 'e0000201'], ['tbu.6h', 'e0000202']] [] [['tbu.6s', 'e0000220'], ['tb_bg1.bin', 'e0000021']]" \
      "$(say "'; '.join(o['set'] + ' ' + str(o['program']) + ' ' + str(o['key']) + ' ' + str(o.get('graphics', 'none')) for o in $brawl['others'])")"
check "TAD reComp: its buttons" "['Fire', 'Grenade'] ['Fire', 'Jump']" "$(say "str($brawl['buttons']) + ' ' + str($brawlk['buttons'])")"
mkdir -p "$work/tadscreen/brawl"
grep -v '^screen_height' "$data/tad/brawl/game.cfg" > "$work/tadscreen/brawl/game.cfg"
if out=$(python3 -I "$script" "$work/tadscreen" 0.0.1 "$work/tadscreen.json" 2>&1); then
    check "TAD reComp: a game.cfg without its screen's height" "refused" "made"
else
    check "TAD reComp: a game.cfg without its screen's height" \
          "$work/tadscreen/brawl/game.cfg: no screen_width, screen_height or refresh" "$out"
fi

# Neogecomp's games (tests/data/recomp/neogeo): game.cfg beside a DAT in the
# dat folder next to the games folder, each set's files by their kind, what
# the programs read of the neogeo BIOS set (not the home console's BIOS), the
# Neo Geo's frame; a hack played from another game's set with its patch files
# left out.
said=$(python3 -I "$script" "$data/neogeo/games" 0.4.0-beta.1 "$work/out.json")
check "Neogecomp: the run says what it made" "$work/out.json: 1 games, 1 left out (fighterte)" "$said"
check "Neogecomp: its list says so" "The sets Neogecomp 0.4.0-beta.1 plays" "$(say 'd["about"].split(",")[0]')"
fighter='d["games"][0]'
check "Neogecomp: its set, the BIOS set its parent, its board" "fighter tfight neogeo neogeo" \
      "$(say "' '.join($fighter[k] for k in ('id', 'set', 'parent', 'board'))")"
check "Neogecomp: the 68000's program and the protection chip's, the MVS BIOS" \
      "[['999-p1.p1', 'a2000001'], ['999-p2.sp2', 'a2000002'], ['tf.neo-sma', 'a2000008'], ['sp-s2.sp1', 'a2000201']]" \
      "$(say "$fighter['files']['program']")"
check "Neogecomp: the sprites and fix tiles, the board's fix tiles and zoom table" \
      "[['999-c1.c1', 'a2000004'], ['999-c2.c2', 'a2000007'], ['999-s1.s1', 'a2000005'], ['sfix.sfix', 'a2000203'], ['000-lo.lo', 'a2000205']]" \
      "$(say "$fighter['files']['graphics']")"
check "Neogecomp: the Z80's programs, the samples, no key" \
      "[['999-m1.m1', 'a2000006'], ['sm1.sm1', 'a2000204']] [['999-v1.v1', 'a2000003']] []" \
      "$(say "' '.join(str($fighter['files'][k]) for k in ('sound_program', 'samples', 'key'))")"
check "Neogecomp: the Neo Geo's picture and rate, its buttons" \
      "{'width': 320, 'height': 224, 'refresh': 59.185606} ['A', 'B', 'C', 'D']" \
      "$(say "str($fighter['screen']) + ' ' + str($fighter['buttons'])")"
check "Neogecomp: the hack left out with why" \
      "it plays tfight with tfightte's patch files beside it, and the set is another game's" \
      "$(say 'd["leftOut"]["fighterte"]')"
mkdir -p "$work/homebrew/games" "$work/homebrew/dat"
cp -r "$data/neogeo/games/fighter" "$work/homebrew/games/"
sed -e 's/999-p1\.p1/tf-p1.bin/; s/999-c1\.c1/tf-c1.bin/; s/999-s1\.s1/tf-s1.bin/; s/999-m1\.m1/tf-m1.bin/; s/999-v1\.v1/tf-v1.bin/' \
    "$data/neogeo/dat/test.dat" > "$work/homebrew/dat/test.dat"
python3 -I "$script" "$work/homebrew/games" 1.0.0 "$work/out.json" > /dev/null
check "Neogecomp: a homebrew's files, named by a letter and number before .bin" \
      "['tf-p1.bin', '999-p2.sp2', 'tf.neo-sma', 'sp-s2.sp1'] ['tf-c1.bin', '999-c2.c2', 'tf-s1.bin', 'sfix.sfix', '000-lo.lo'] ['tf-m1.bin', 'sm1.sm1'] ['tf-v1.bin']" \
      "$(say "' '.join(str([f[0] for f in $fighter['files'][k]]) for k in ('program', 'graphics', 'sound_program', 'samples'))")"
# A game that lays its files out itself (rom_layout, one of them a part of
# its file): each file's kind from there and from fix and sound_program,
# whatever its name; a layout of another form refused.
mkdir -p "$work/layout/games" "$work/layout/dat"
cp -r "$data/neogeo/games/fighter" "$work/layout/games/"
sed -e 's/999-p1\.p1/tf-p1sp.bin/; s/999-c1\.c1/tf-c1d.bin/; s/999-s1\.s1/tf-s1p.bin/; s/999-v1\.v1/tf-v1d.bin/' \
    -e '/tf\.neo-sma/d' "$data/neogeo/dat/test.dat" > "$work/layout/dat/test.dat"
layout="p:0:tf-p1sp.bin:a2000001 p:100000:999-p2.sp2:a2000002:0:100000 c:0:tf-c1d.bin:a2000004 c:1:999-c2.c2:a2000007 a:0:tf-v1d.bin:a2000003"
sed -i -e 's/^fix = .*/fix = tf-s1p.bin:a2000005/' -e "/^rom_parent/a rom_layout = $layout" "$work/layout/games/fighter/game.cfg"
python3 -I "$script" "$work/layout/games" 1.2.0 "$work/out.json" > /dev/null
check "Neogecomp: a game's own layout says its files' kinds, whatever their names" \
      "['tf-p1sp.bin', '999-p2.sp2', 'sp-s2.sp1'] ['tf-c1d.bin', '999-c2.c2', 'tf-s1p.bin', 'sfix.sfix', '000-lo.lo'] ['999-m1.m1', 'sm1.sm1'] ['tf-v1d.bin']" \
      "$(say "' '.join(str([f[0] for f in $fighter['files'][k]]) for k in ('program', 'graphics', 'sound_program', 'samples'))")"
sed -i 's/ a:0:tf-v1d/ x:0:tf-v1d/' "$work/layout/games/fighter/game.cfg"
if out=$(python3 -I "$script" "$work/layout/games" 1.2.0 "$work/layout.json" 2>&1); then
    check "Neogecomp: a layout with a region it doesn't know" "refused" "made"
else
    check "Neogecomp: a layout with a region it doesn't know" \
          "$work/layout/games/fighter/game.cfg: rom_layout's 'x:0:tf-v1d.bin:a2000003' is not 'region:place:file:crc[:from:length]'" "$out"
fi
mkdir -p "$work/nodat/games"
cp -r "$data/neogeo/games/fighter" "$work/nodat/games/"
if out=$(python3 -I "$script" "$work/nodat/games" 0.4.0-beta.1 "$work/nodat.json" 2>&1); then
    check "Neogecomp: no DAT beside the games" "refused" "made"
else
    check "Neogecomp: no DAT beside the games" \
          "$work/nodat/games/fighter/game.cfg: a Neo Geo game, and no dat folder beside the games folder names its set's files" "$out"
fi
mkdir -p "$work/oddfile/games" "$work/oddfile/dat"
cp -r "$data/neogeo/games/fighter" "$work/oddfile/games/"
sed 's/tf\.neo-sma/tf.bin/' "$data/neogeo/dat/test.dat" > "$work/oddfile/dat/test.dat"
if out=$(python3 -I "$script" "$work/oddfile/games" 0.4.0-beta.1 "$work/oddfile.json" 2>&1); then
    check "Neogecomp: a file of a kind it doesn't know" "refused" "made"
else
    check "Neogecomp: a file of a kind it doesn't know" \
          "$work/oddfile/games/fighter/game.cfg: the tfight set's tf.bin is not a kind of file this script knows" "$out"
fi

# Refused: games of two projects in one folder, and a board it doesn't know.
mkdir -p "$work/mixed"
cp -r "$data/games/fighter" "$data/cps3/street" "$work/mixed/"
if out=$(python3 -I "$script" "$work/mixed" 2.1.0 "$work/mixed.json" 2>&1); then
    check "games of two projects together" "refused" "made"
else
    check "games of two projects together" "$work/mixed has games of CPS-2 Recomp and SF3comp together, not one project's" "$out"
fi
mkdir -p "$work/board/odd"
sed -e 's/^hardware = pgm/hardware = st0016/' -e 's/^id = pgmgame/id = odd/' "$data/cave/pgmgame/game.cfg" \
    > "$work/board/odd/game.cfg"
if out=$(python3 -I "$script" "$work/board" 0.7.0-beta.1 "$work/board.json" 2>&1); then
    check "a board it doesn't know" "refused" "made"
else
    check "a board it doesn't know" "$work/board/odd/game.cfg: hardware 'st0016' is not a board this script knows" "$out"
fi
# A hack in a set of its own (Neogecomp's): the game it is made of and the
# BIOS set both its parents, in that order, the board's files the BIOS set's;
# a file of its own with the original's CRC-32, which game.cfg gives a SHA-1,
# kept with it, the others without; a parent that is no set's name refused.
sum1=0123456789abcdef0123456789abcdef01234567
sum2=89abcdef0123456789abcdef0123456789abcdef
mkdir -p "$work/hack/games/fightermm" "$work/hack/dat"
awk '/<game name="tfight"/ { own = 1 }
     own { set = set $0 "\n" }
     { print }
     own && /<\/game>/ { sub(/name="tfight" romof="neogeo"/, "name=\"tfightmm\" romof=\"tfight\"", set); printf "%s", set; own = 0 }' \
    "$data/neogeo/dat/test.dat" > "$work/hack/dat/test.dat"
sed -e 's/^id = .*/id = fightermm/' -e 's/^rom_set = .*/rom_set = tfightmm/' \
    -e "s/^rom_parent = .*/rom_parent = tfight  neogeo\nrom_changed = 999-p1.p1:a2000001=999-p1.p1:a2000001\/$sum1 999-c1.c1:a20000ff=999-c1.c1:a2000004/" \
    -e "s/^fix = .*/fix = 999-s1.s1:a2000005\/$sum2/" "$data/neogeo/games/fighter/game.cfg" > "$work/hack/games/fightermm/game.cfg"
check "Neogecomp: a hack in a set of its own is listed" "$work/out.json: 1 games, 0 left out (none)" \
      "$(python3 -I "$script" "$work/hack/games" 1.2.0 "$work/out.json" 2>&1)"
check "Neogecomp: the hack's set, its game's and the BIOS set its parents" "tfightmm | tfight neogeo" \
      "$(say 'd["games"][0]["set"] + " | " + d["games"][0]["parent"]')"
check "Neogecomp: a file with the original's CRC-32 has its SHA-1, no other" \
      "[['999-p1.p1', 'a2000001', '$sum1'], ['999-s1.s1', 'a2000005', '$sum2']] 12" \
      "$(say 'str([f for k in d["games"][0]["files"].values() for f in k if len(f) != 2]) + " " + str(sum(len(k) for k in d["games"][0]["files"].values()))')"
mkdir -p "$work/parents/bee"
sed -e 's/^rom_parent = .*/rom_parent = tbeep ca\/ve/' "$data/cave/bee/game.cfg" > "$work/parents/bee/game.cfg"
if out=$(python3 -I "$script" "$work/parents" 0.7.0-beta.1 "$work/parents.json" 2>&1); then
    check "a parent that is no set's name" "refused" "made"
else
    check "a parent that is no set's name" "$work/parents/bee/game.cfg: rom_parent 'tbeep ca/ve' is not sets' names" "$out"
fi
check "nothing written for those refused" "no" \
      "$([ -e "$work/mixed.json" ] || [ -e "$work/board.json" ] || [ -e "$work/parents.json" ] || [ -e "$work/tadscreen.json" ] ||
          [ -e "$work/nodat.json" ] || [ -e "$work/oddfile.json" ] && echo yes || echo no)"

# Each list the app ships is the one the script makes of its own project's
# release: the version engines.env pins for it (each project of
# modules/arcade/recomp-projects.json, by its "pins" prefix and "sets").
here=$(dirname "$script")/..
rows=$(python3 -I -c 'import json, sys
for p in json.load(open(sys.argv[1]))["projects"]:
    print(p["name"].replace(" ", "_"), p["pins"], p["sets"])' "$here/modules/arcade/recomp-projects.json")
check "the projects with a list each" "CPS-2_Recomp CPS2RECOMP recomp-sets.json
SF3comp SF3COMP sf3comp-sets.json
Spelunkomp SPELUNKOMP spelunkomp-sets.json
Neogecomp NEOGECOMP neogecomp-sets.json
TAD_reComp_Programs TADRECOMP tadrecomp-sets.json" "$rows"
while read -r name pins sets; do
    pinned=$(sed -n "s/^${pins}_VERSION=//p" "$here/scripts/engines.env")
    check "${name//_/ }: the shipped list is of the pinned release" "$pinned" \
          "$(python3 -I -c 'import json, sys; print(json.load(open(sys.argv[1]))["version"])' "$here/modules/arcade/$sets")"
    check "${name//_/ }: the shipped list says it is its" "The sets ${name//_/ } $pinned plays" \
          "$(python3 -I -c 'import json, sys; print(json.load(open(sys.argv[1]))["about"].split(",")[0])' "$here/modules/arcade/$sets")"
done <<< "$rows"

if [ "$failures" -gt 0 ]; then
    echo "$failures failed"
    exit 1
fi
echo "every check passed"
