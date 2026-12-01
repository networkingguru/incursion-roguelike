#!/bin/bash
# Regression check for inc-dydlv: with OPT_NATURAL_SPEED on, the natural speed
# is a BASE added in the BONUS_NATURAL slot of A_SPD_BRAWL, so Lightning Fists
# (a multiplier bonus) and Flurry of Blows apply on top of it. Before the fix
# the base was a floor, max(floor, total), and at level 1 the feat changed
# nothing.
#
# The check loads two level 1 human monks that differ only in one feat
# (Alertness against Lightning Fists), Dex 16, and reads Brawl Speed off the
# character sheet (src/Sheet.cpp builds that row from KAttr[A_SPD_BRAWL]).
# Expected: 175% without the feat, 200% with it (base 15 units + 3 x 115%).
#
# fact: character -- fixtures human-monk-lightning-fists-seed1 and human-monk-lightning-fists-feat-seed1
# fact: OPT_NATURAL_SPEED on -- fixtures name tools/fixtures/options-2026-08-22-natspeed.dat (byte 121 = 1), asserted here
# fact: no seed-decided value is read -- the sheet row is derived from the fixture's Dex, class and feat only
# gate: live
#
# Usage: tools/check_lightning_fists_speed.sh    (exits 0 on pass, 1 on fail)
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

KEYS=tools/keys/lightning-fists-sheet.keys
OPT_BYTE=121          # OPT_NATURAL_SPEED, see inc/Defines.h
WANT_WITHOUT=175      # NATURAL_SPD_FLOOR 15 -> 100 + 15*5
WANT_WITH=200         # 15 units x 115% (+3 feat) = 20 units, 100 + 20*5

[ -x ./incursion-headless ] || {
    echo "FAIL: ./incursion-headless not built. Run: BACKEND=posix ./build_macos.sh"
    exit 1
}
# OPT_NATURAL_SPEED is a character-generation option, so the save carries it;
# the fixtures' `options:` line names the file that turns it on.
OPTIONS=tools/fixtures/options-2026-08-22-natspeed.dat
[ -f "$OPTIONS" ] || { echo "FAIL: no $OPTIONS"; exit 1; }
[ "$(python3 -c "import sys;print(open(sys.argv[1],'rb').read()[$OPT_BYTE])" "$OPTIONS")" = 1 ] || {
    echo "FAIL: byte $OPT_BYTE of $OPTIONS is not 1"; exit 1; }

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

brawl_speed() {
    local fixture="$1" out run sheet
    out="$(INCURSION_OPTIONS="$OPTIONS" INCURSION_LOAD="$fixture" \
           INCURSION_RUN_DIR="$TMP/run-$fixture" \
           tools/headless.sh "$KEYS" 1 2>&1)"
    run="$TMP/run-$fixture"
    if grep -q "NO GAMEPLAY" <<<"$out"; then
        echo "ERR: the run for $fixture never entered a map" >&2
        return 1
    fi
    sheet="$run/logs/screens/0001-sheet.txt"
    if [ ! -f "$sheet" ]; then
        echo "ERR: no character sheet dump at $sheet" >&2
        return 1
    fi
    awk '/^ Brawl /{f=1} f && /Speed/{print; exit}' "$sheet" \
        | grep -o '[0-9][0-9]*%' | head -1 | tr -d '%'
}

got_without="$(brawl_speed human-monk-lightning-fists-seed1)" || exit 1
got_with="$(brawl_speed human-monk-lightning-fists-feat-seed1)" || exit 1

echo "brawl speed, without Lightning Fists: ${got_without:-<none>}%"
echo "brawl speed, with Lightning Fists:    ${got_with:-<none>}%"

fail=0
[ "${got_without:-}" = "$WANT_WITHOUT" ] || { echo "FAIL: without the feat, brawl speed should be ${WANT_WITHOUT}%"; fail=1; }
[ "${got_with:-}" = "$WANT_WITH" ] || { echo "FAIL: with the feat, brawl speed should be ${WANT_WITH}%"; fail=1; }
if [ -n "${got_without:-}" ] && [ -n "${got_with:-}" ] && [ "$got_with" -le "$got_without" ]; then
    echo "FAIL: Lightning Fists did not raise brawl speed"
    fail=1
fi
[ "$fail" -eq 0 ] && echo "PASS: Lightning Fists raises brawl speed from ${got_without}% to ${got_with}%."
exit "$fail"
