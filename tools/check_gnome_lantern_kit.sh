#!/bin/bash
# gate: live
# inc-0hdyu: does a newly created gnome carry a bullseye lantern in the light slot and no brass lantern? Creates a gnome warrior in the
# run (tools/keys/gnome-lantern-kit.keys, Point Buy), dumps the inventory screen, and reads that screen. The kit comes from the gnome
# race's "1d1 $"bullseye lantern"" row (lib/races.irh).
# RED: put `$"brass lantern"` back in that row of lib/races.irh; the light slot then holds a brass lantern and the check FAILs.
# fact: character -- generated in the run by tools/keys/gnome-lantern-kit.keys: a Point Buy gnome warrior (fixed scores); a fixture cannot go red on a chargen-time mutation (docs/VERIFICATION.md, controls catalog)
# fact: settings -- options-2026-08-22.dat, named in INCURSION_OPTIONS
# fact: the lantern -- the race row is "1d1", a certain grant with no roll; no other kit list grants a brass lantern (lib/dungeon.irh gives it kit count 0)
# fact: the other gear -- random gear (gold, wands, armor) is never read; the check matches only the Light Source row and the words "brass lantern"
# fact: what the screen shows -- the inventory screen the key script dumps, read before any turn passes; no monster or roll changes it
# Exit 0 PASS, 1 FAIL, 2 INCONCLUSIVE.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

[ -x ./incursion-headless ] || { echo "INCONCLUSIVE: ./incursion-headless is missing. Run: BACKEND=posix ./build_macos.sh"; exit 2; }

RUN_DIR="$ROOT/logs/runs/$(date +%Y%m%d-%H%M%S)-$$-gnome-lantern-kit"
INCURSION_RUN_DIR="$RUN_DIR" INCURSION_OPTIONS=tools/fixtures/options-2026-08-22.dat \
    tools/headless.sh tools/keys/gnome-lantern-kit.keys 1 > "$RUN_DIR.out" 2>&1
scr="$RUN_DIR/logs/screens/0001-inv.txt"
[ -f "$scr" ] || { echo "INCONCLUSIVE: no inventory screen $scr"; exit 2; }
grep -aq "Male Gnome\|Female Gnome" "$scr" || { echo "INCONCLUSIVE: the screen is not a gnome's: $scr"; exit 2; }
fail=0
grep -aq "Light Source :bullseye lantern" "$scr" || { echo "FAIL: the Light Source slot does not hold a bullseye lantern"; fail=1; }
if grep -aiq "brass lantern" "$scr"; then echo "FAIL: the gnome carries a brass lantern"; fail=1; fi
[ "$fail" -eq 0 ] && { echo "PASS: a new gnome carries a bullseye lantern in the light slot and no brass lantern"; exit 0; }
echo "screen: $scr"
exit 1
