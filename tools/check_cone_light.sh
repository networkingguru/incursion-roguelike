#!/bin/bash
# gate: live
# inc-0hdyu: does a bullseye lantern light exactly the 45-degree cone about its carrier's facing, out to its range, with walls
# stopping it, in its own color, and does the cone turn on a move AND on an attack? Reads the CONE_LIGHT lines of
# src/ConeLightProbe.cpp (INCURSION_CONE_LIGHT_PROBE): a dark room with two wall segments, the player stripped of other light and
# weapons, a bullseye lantern in the light slot. Step A: one step northeast (facing northeast). Step B: an unarmed blow at a hobgoblin
# to the west (facing west). Step C: a thrown dagger at a hobgoblin 5 east and 3 south, a bearing 31 degrees off the east axis
# (facing southeast, the nearest 8-way direction). Step D: Magic Missile cast through Creature::Cast at a hobgoblin 2 west and 4 north (facing northwest). After each step the probe logs the lantern source's footprint and the engine's own
# line-of-light flag per cell (src/Light.cpp LightSourceReport). tools/cone_light_check.py computes cone, range and wall shadow itself.
# RED: change 8536 to 7000 in ConeHolds (the cone widens: lit cells outside 22.5 degrees); or remove the Facing update in
# Creature::Strike and RAttack (step B and C keep the step A facing), or in Creature::Cast (step D keeps step C's).
# fact: character -- fixture xsummon-priest-seed5-opt0822; the probe takes the character's light and weapons off and wields the lantern itself, so no race or class trait is read
# fact: settings -- options-2026-08-22.dat, named in INCURSION_OPTIONS
# fact: terrain, walls and darkness -- the probe writes the room and both wall segments itself and clears legacy Lit/Bright/Dark
# fact: every other light -- the probe removes the player's light, weapon and ready-hand items, deletes every other creature, and zeroes infravision and shadow range
# fact: the lantern -- Item::Create of "bullseye lantern", wielded through EV_WIELD; its Light Range is read from lib/landed-inc-0hdyu.irh and compared with the source's logged base
# fact: the lantern's color -- the LK_LANTERN row of KindTable, read from src/Light.cpp by the reader
# fact: the player's start square -- the probe places the player at (20,17) and logs it as START; step A must be one step northeast of it
# fact: the step A move -- ThrowDir(EV_MOVE, NORTHEAST) in a room with no creature and no obstacle; no roll decides it
# fact: the victims -- hobgoblins the probe places at fixed offsets (one west and adjacent, one at +5,+3) with 500 hit points; no roll decides where they stand
# fact: the attack rolls -- LOFSetForcedRoll(20) in the probe: the punch and the throw hit; the facing does not read the hit
# fact: the spell's mana and book -- the probe sets OPT_INF_MANA and makes Magic Missile inherent (SP_KNOWN|SP_INHERENT), so no mana or book stops the cast; the facing is set before the spell failure roll, which the probe does not read
# fact: monster actions -- the probe calls the events itself and passes no turn, so no monster acts between the steps
# fact: flicker -- footprint membership reads no noise; LightRebuild builds it before any LightTick
# Exit 0 PASS, 1 FAIL, 2 INCONCLUSIVE. `tools/check_cone_light.sh --selftest` proves the reader's assertions bite, needs no build.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

if [ "${1:-}" = "--selftest" ]; then
    exec python3 -I tools/cone_light_check.py --selftest
fi

KEYS=tools/keys/effect-light.keys
OPTIONS=tools/fixtures/options-2026-08-22.dat
LOAD=xsummon-priest-seed5-opt0822

[ -x ./incursion-headless ] || { echo "INCONCLUSIVE: ./incursion-headless is missing. Run: BACKEND=posix ./build_macos.sh"; exit 2; }

RUN_DIR="$ROOT/logs/runs/$(date +%Y%m%d-%H%M%S)-$$-cone-light"
INCURSION_CONE_LIGHT_PROBE=1 INCURSION_RUN_DIR="$RUN_DIR" \
    INCURSION_OPTIONS="$OPTIONS" INCURSION_LOAD="$LOAD" \
    tools/headless.sh "$KEYS" 1 > "$RUN_DIR.out" 2>&1
log="$RUN_DIR/logs/errors.log"
[ -f "$log" ] || { echo "INCONCLUSIVE: no errors.log in $RUN_DIR"; exit 2; }
python3 -I tools/cone_light_check.py "$log" "$ROOT"
status=$?
[ "$status" -eq 0 ] || echo "log: $log"
exit $status
