#!/bin/bash
# gate: live
# inc-khgjs: a STUCK creature that gets an EV_PUSH with no pusher (the follow-up push
#   Creature::BullRush sends) must not crash the game, must not move, must take no
#   battering damage, and must stay stuck.
# Exit 0 pass, 1 a point fails, 2 could not measure.
#
# fact: character -- fixture orc-mage-seed4-gate (INCURSION_LOAD, a .char file); the probe only reads its position
# fact: settings -- tools/fixtures/options-2026-08-22.dat (INCURSION_OPTIONS)
# fact: the stuck state -- the probe grants STUCK (STUCK_WEB) to the player itself; nothing is rolled
# fact: the push -- the probe sends EV_PUSH with the player as actor and no victim, the same event BullRush sends; no attack roll or save is involved
# fact: terrain and neighbors -- the probe reads the player's own square and sends the push one square east; the check reads only whether the player moved, never the map
#
# Usage: tools/check_stuck_push.sh
set -uo pipefail
cd "$(dirname "$0")/.."
[ -x ./incursion-headless ] || { echo "INCONCLUSIVE: build with BACKEND=posix ./build_macos.sh"; exit 2; }
mkdir -p logs/runs
run=$(mktemp -d "$PWD/logs/runs/stuck-push.XXXXXX")
echo "Specimens: $run"
export INCURSION_OPTIONS=tools/fixtures/options-2026-08-22.dat
export INCURSION_LOAD=orc-mage-seed4-gate
export INCURSION_RUN_DIR="$run"
export INCURSION_STUCK_PUSH_PROBE=1
tools/headless.sh tools/keys/fire-items.keys 1 >"$run/harness.txt" 2>&1
rc=$?
python3 -I - "$run" "$rc" <<'PY'
import pathlib, re, sys
logs = list(pathlib.Path(sys.argv[1]).rglob('errors.log'))
rc = int(sys.argv[2])
text = logs[0].read_text(errors='replace') if len(logs) == 1 else ''
if 'STUCK_PUSH INCONCLUSIVE' in text or 'STUCK_PUSH begin' not in text:
    print('INCONCLUSIVE: probe could not set up'); sys.exit(2)
m = re.search(r'STUCK_PUSH result=(-?\d+) moved=(\d) dmg=(-?\d+) stuck=(\d)', text)
if not m or 'STUCK_PUSH done' not in text:
    print('FAIL: the game did not survive the push (harness exit %d)' % rc); sys.exit(1)
res, moved, dmg, stuck = map(int, m.groups())
bad = []
if moved: bad.append('the stuck creature moved')
if dmg != 0: bad.append('battering damage %d with no pusher' % dmg)
if not stuck: bad.append('the creature lost STUCK')
if bad:
    print('FAIL: ' + '; '.join(bad)); sys.exit(1)
print('PASS: stuck creature survived a victimless push (result=%d)' % res)
PY
