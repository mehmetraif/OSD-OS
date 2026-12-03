#!/bin/bash
# scripts/make-recomp-sets.py on made-up games (tests/data/recomp/games):
# each game's set, parent and other regions' sets with their files' CRC-32,
# its board, players, buttons and display; a game that reads two sets
# together left out; and a set two games claim, a CRC that isn't one and a
# version that isn't one refused.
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
check "a CPS-1 board, no key, its players" "cps1 [] 3 []" \
      "$(say "' '.join(str(x) for x in ($brawler['board'], $brawler['files']['key'], $brawler['players'], $brawler['others']))")"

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

# The file the app ships is the one the script makes of its own release's
# games: the version engines.env pins for CPS-2 Recomp.
here=$(dirname "$script")/..
pinned=$(sed -n 's/^CPS2RECOMP_VERSION=//p' "$here/scripts/engines.env")
check "the shipped list is of the pinned release" "$pinned" \
      "$(python3 -I -c 'import json, sys; print(json.load(open(sys.argv[1]))["version"])' "$here/modules/arcade/recomp-sets.json")"

if [ "$failures" -gt 0 ]; then
    echo "$failures failed"
    exit 1
fi
echo "every check passed"
