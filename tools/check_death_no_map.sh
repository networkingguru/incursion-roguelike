#!/bin/bash
# gate: live
# inc-jy2wg: a monster that dies before it is placed on a map (m == NULL) must
# not crash Creature::Death (it read m->Depth). INCURSION_UNPLACED_DEATH_PROBE
# kills the first unplaced monster that wields something, during a level build.
# fact: the character -- the rolled one; the death path does not read it
# Second property (root): an unplaced monster that wields an opposed weapon during play is not
# drained and does not die. INCURSION_UNPLACED_DEATH_PROBE=drain makes the first unplaced
# wielder good, its item unholy, forces play mode, and logs "drain=<n> died=<0|1>". Pass needs drain=0 died=0.
# fact: which monster wields while unplaced -- the probe kills the first one; the check exits 2 if none did (logs/unplaced-death.log)
# fact: nothing else crashes the dive -- wizard Cheat Death on (tools/keys/dive.keys)
# fact: the settings -- INCURSION_OPTIONS=tools/fixtures/options-2026-08-22.dat
# fact: the seed -- not read; any seed that reaches an unplaced wield passes, none gives exit 2
# Usage: tools/check_death_no_map.sh   (0 pass, 1 crash or drained, 2 probe never fired)
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
[ -x ./incursion-headless ] || { echo "INCONCLUSIVE: build first: BACKEND=posix ./build_macos.sh"; exit 2; }
RUN="$ROOT/logs/runs/$(date +%Y%m%d-%H%M%S)-$$-death-no-map"
mkdir -p "$RUN"
INCURSION_UNPLACED_DEATH_PROBE=1 INCURSION_RUN_DIR="$RUN" \
    INCURSION_OPTIONS=tools/fixtures/options-2026-08-22.dat \
    tools/headless.sh tools/keys/dive.keys 1 > "$RUN/harness.out" 2>&1
rc=$?
if [ ! -s "$RUN/logs/unplaced-death.log" ]; then
    echo "INCONCLUSIVE: no unplaced monster wielded; harness exit $rc. Run dir: $RUN"
    exit 2
fi
if [ "$rc" -ge 128 ]; then
    echo "FAIL: the session died on signal $((rc-128)) after an unplaced monster died. Run dir: $RUN"
    exit 1
fi
echo "backstop ok: an unplaced monster died and the session exited $rc. Run dir: $RUN"

RUN2="$ROOT/logs/runs/$(date +%Y%m%d-%H%M%S)-$$-unplaced-drain"
mkdir -p "$RUN2"
INCURSION_UNPLACED_DEATH_PROBE=drain INCURSION_RUN_DIR="$RUN2" \
    INCURSION_OPTIONS=tools/fixtures/options-2026-08-22.dat \
    tools/headless.sh tools/keys/dive.keys 1 > "$RUN2/harness.out" 2>&1
L2="$RUN2/logs/unplaced-death.log"
if ! grep -q '^drain probe armed' "$L2" 2>/dev/null; then
    echo "INCONCLUSIVE: no unplaced monster wielded in the drain run. Run dir: $RUN2"
    exit 2
fi
if ! grep -q '^drain=0 died=0$' "$L2"; then
    echo "FAIL: an unplaced monster was drained or died ($(grep '^drain=' "$L2" | head -1)). Run dir: $RUN2"
    exit 1
fi
echo "PASS: an unplaced monster that wielded an opposed weapon kept drain 0 and lived. Run dir: $RUN2"
