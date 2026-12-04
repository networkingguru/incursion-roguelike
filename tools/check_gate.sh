#!/bin/bash
# gate: cheap
# Prove that the regression gate bites.
#
# The gate itself is checked against the real game by reintroducing a known
# defect, which costs a rebuild and two soaks. This checks the other half --
# that the comparison reaches the right verdict -- against made-up logs, in
# about a second. Both are needed: a comparison that always says PASS would
# survive the real test only until the day something actually breaks.
#
# Usage: tools/check_gate.sh   (exits 0 on pass, 1 on fail)
#
# fact: turns played per session -- control: the "turn N" stamp in the header of
#   a hand-built screen dump (make_soak writes first and last dump, so the
#   figure is SOAK_TURNS exactly, never a played game)
# fact: deaths per run -- control: hand-built death.log / last-screen fixtures
# fact: which sessions played -- control: the hand-built exits file
# fact: which settings file a baseline set uses -- control: the committed
#   landing and soak settings files, read through their checksums
# fact: which landing baselines exist -- control: hand-built gate directories
#   under the check's own temp directory, passed by GATE_COMPARE_*_DIR
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
. "$ROOT/tools/gate_lib.sh"

FAILED=0
fail() { echo "FAIL: $1"; FAILED=1; }

W="$(mktemp -d "${TMPDIR:-/tmp}/incursion-gatecheck.XXXXXX")"
trap 'rm -rf "$W"' EXIT

SESSIONS=40

# Build a soak directory out of nothing. Arguments after the first two are
# "<seed>:<message>" pairs, one error line each.
make_soak() { # <dir> <how many sessions ended in NO GAMEPLAY> [seed:message ...]
    local dir="$1" void="$2" pair seed msg i
    shift 2
    mkdir -p "$dir"
    : > "$dir/exits"
    for i in $(seq 1 "$SESSIONS"); do
        if [ "$i" -le "$void" ]; then echo "$i 5" >> "$dir/exits"
        else
            echo "$i 0" >> "$dir/exits"
            # inc-ep8fv: first and last dump carry the game's turn stamp.
            if [ "${SOAK_TURNS:-500}" != "none" ]; then
                mkdir -p "$dir/seed-$i/logs/screens"
                echo "=== screen 0001 arrival  key 1  mode 2  turn 198000 ===" \
                    > "$dir/seed-$i/logs/screens/0001-arrival.txt"
                echo "=== screen 0002 final  key 9  mode 2  turn $((198000 + ${SOAK_TURNS:-500})) ===" \
                    > "$dir/seed-$i/logs/screens/0002-final.txt"
            fi
        fi
    done
    for pair in "$@"; do
        seed="${pair%%:*}"
        msg="${pair#*:}"
        mkdir -p "$dir/seed-$seed/logs"
        echo "2026-08-15 12:00:00  $msg" >> "$dir/seed-$seed/logs/errors.log"
    done
}

# inc-loa.3: give a session either shape of the death-prompt bug, the same way
# make_soak's errors.log lines stand in for a real run.
make_confirmed_death() { # <dir> <seed>
    mkdir -p "$1/seed-$2/logs"
    echo "=== character died 2026-08-16 00:00:00  turn 1  depth 1  xp 0 ===" \
        > "$1/seed-$2/logs/death.log"
}
make_stuck_death() { # <dir> <seed>
    mkdir -p "$1/seed-$2/logs/screens"
    printf '=== screen 0009 final  key 9  mode 2  turn 198500 ===\nYou die... Die? [yn]\n' \
        > "$1/seed-$2/logs/screens/0009-final.txt"
}

# inc-loa.5: same idea, for the threat-disengage prompt. f7ff2d7 (2026-08-28)
# gave ChoicePrompt arrow+ENTER navigation, so this prompt can now be
# answered ('a'/'f'/'d') or can lead into the combat manual via '?' -- this
# fixture models the frozen (never-answered) shape only.
make_threat_frozen() { # <dir> <seed>
    mkdir -p "$1/seed-$2/logs/screens"
    printf '=== screen 0009 final  key 9  mode 2  turn 198500 ===\nYou are in a threatened area. Abort, Flee or Disengage? [afd?]\n' \
        > "$1/seed-$2/logs/screens/0009-final.txt"
}

# inc-ep8fv: a session @maponly stopped at a prompt that is not the death prompt.
make_prompt_stop() { # <dir> <seed>
    mkdir -p "$1/seed-$2/logs"
    echo "depth=5 prompt=Do you want to stop searching (entangling)? [yn]" \
        > "$1/seed-$2/logs/prompt-stop.log"
}

# The baseline is written by the real collector, so this checks the format the
# gate actually reads rather than one invented here.
make_baseline() { # <file> <soakdir> [settings-checksum]
    {
        echo "# made by tools/check_gate.sh"
        printf 'keys\ttools/keys/dive.keys\n'
        printf 'first\t1\n'
        [ -n "${3:-}" ] && printf 'options\t%s\n' "$3"
        gate_collect "$2"
    } > "$1"
}

QUIET="the world is as expected"
NOISE="something that has never been seen before"

make_soak "$W/base" 0 "1:$QUIET" "2:$QUIET" "3:$QUIET"
make_baseline "$W/base.baseline" "$W/base"

# 1. The same run, compared with itself, must pass and must say nothing changed.
if ! ./tools/gate_compare.sh --from "$W/base" "$W/base.baseline" > "$W/out1" 2>&1; then
    tail -20 "$W/out1"
    fail "a run compared against its own baseline did not pass"
elif ! grep -q "no change" "$W/out1"; then
    fail "a run compared against its own baseline did not report 'no change'"
fi

# 2. A message the baseline never saw, in enough sessions to be real, must
#    fail. This is the whole purpose of the gate: it is the shape the Target
#    zero-init defect had, 89,545 assertions across almost every session.
make_soak "$W/bad" 0 "1:$QUIET" "2:$QUIET" "3:$QUIET" \
    "4:$NOISE" "5:$NOISE" "6:$NOISE" "7:$NOISE" "8:$NOISE"
if ./tools/gate_compare.sh --from "$W/bad" "$W/base.baseline" > "$W/out2" 2>&1; then
    tail -20 "$W/out2"
    fail "an unseen message in 5 of 40 sessions was reported as a pass"
fi

# 3. The same message in one session must NOT fail. The engine produces these
#    on its own: seed 3 logged an assertion in 2 runs out of 11 with no change
#    to the code at all. Failing on that would make the gate cry wolf.
make_soak "$W/flake" 0 "1:$QUIET" "2:$QUIET" "3:$QUIET" "4:$NOISE"
if ! ./tools/gate_compare.sh --from "$W/flake" "$W/base.baseline" > "$W/out3" 2>&1; then
    tail -20 "$W/out3"
    fail "an unseen message in 1 of 40 sessions was reported as a regression"
elif ! grep -q "fewer than" "$W/out3"; then
    fail "an unseen message in 1 session passed silently; it must still be printed"
fi

# 4. A build that stops reaching the map must fail, even though it logs less.
#    Every number in this report goes down when the run breaks, and without
#    this rule that reads as an improvement -- which is exactly how 250
#    sessions that played nothing became the evidence for a fix on 2026-08-14.
make_soak "$W/void" 9 "1:$QUIET"
if ./tools/gate_compare.sh --from "$W/void" "$W/base.baseline" > "$W/out4" 2>&1; then
    tail -20 "$W/out4"
    fail "a run where 9 of 40 sessions never reached a map was reported as a pass"
fi

# 5. A message that stops firing is a fix, not a failure.
make_soak "$W/fixed" 0 "1:$QUIET"
if ! ./tools/gate_compare.sh --from "$W/fixed" "$W/base.baseline" > "$W/out5" 2>&1; then
    tail -20 "$W/out5"
    fail "a run with fewer messages than the baseline was reported as a regression"
elif ! grep -q "quieter than the baseline" "$W/out5"; then
    fail "a run with fewer messages did not report the improvement"
fi

# 6. inc-loa.3: more sessions dying or getting stuck at the OPT_NODEATH
#    prompt than the baseline must fail, even though it can log LESS -- a
#    dead session generates no more real gameplay, so its errors and audit
#    findings undercount exactly like a genuinely quieter build would. This is
#    the same disease as the void check above (4), one prompt over: a build
#    that kills characters earlier must not read as a fix.
make_soak "$W/died" 0 "1:$QUIET" "2:$QUIET" "3:$QUIET"
make_confirmed_death "$W/died" 10
make_stuck_death "$W/died" 11
make_baseline "$W/died.baseline" "$W/died"
if ! grep -q '^died	2$' "$W/died.baseline"; then
    fail "gate_collect did not count one confirmed and one stuck death as 2"
fi

# inc-ep8fv (b): deaths at least double the baseline's AND at least 10 more
# (2 -> 14) must fail.
make_soak "$W/died-more" 0 "1:$QUIET" "2:$QUIET" "3:$QUIET"
make_confirmed_death "$W/died-more" 10
for i in $(seq 11 23); do make_stuck_death "$W/died-more" "$i"; done
if ./tools/gate_compare.sh --from "$W/died-more" "$W/died.baseline" > "$W/out6a" 2>&1; then
    tail -20 "$W/out6a"
    fail "a run with deaths 2 -> 14 against its baseline was reported as a pass"
elif ! grep -q "at least double and at least 10 more" "$W/out6a"; then
    fail "the doubled deaths were not named as the reason for the fail"
fi

# inc-ep8fv (c): a rise of 50% (6 -> 9) with nothing else changed must PASS and
# print a NOTE.
make_soak "$W/died6" 0 "1:$QUIET" "2:$QUIET" "3:$QUIET"
for i in $(seq 10 15); do make_stuck_death "$W/died6" "$i"; done
make_baseline "$W/died6.baseline" "$W/died6"
make_soak "$W/died9" 0 "1:$QUIET" "2:$QUIET" "3:$QUIET"
for i in $(seq 10 18); do make_stuck_death "$W/died9" "$i"; done
if ! ./tools/gate_compare.sh --from "$W/died9" "$W/died6.baseline" > "$W/out6k" 2>&1; then
    tail -20 "$W/out6k"
    fail "deaths 6 -> 9 with nothing else changed failed the gate"
elif ! grep -q "NOTE: 9 sessions died" "$W/out6k"; then
    fail "deaths 6 -> 9 passed without a NOTE"
fi

# inc-ep8fv (a): every session that played died. Even against a baseline that
# also had every session die, so it is the rule that fires, not the increase.
make_soak "$W/alldead" 0 "1:$QUIET"
for i in $(seq 1 "$SESSIONS"); do make_stuck_death "$W/alldead" "$i"; done
make_baseline "$W/alldead.baseline" "$W/alldead"
if ./tools/gate_compare.sh --from "$W/alldead" "$W/alldead.baseline" > "$W/out6l" 2>&1; then
    tail -20 "$W/out6l"
    fail "a run where every session died was reported as a pass"
elif ! grep -q "every one of the 40 sessions" "$W/out6l"; then
    fail "the all-dead run was not named as the reason for the fail"
fi

# inc-ep8fv: prompt-stop-other is an indicator. 2 -> 3 must PASS with a NOTE;
# 2 -> 14 (double and +10) must FAIL.
make_soak "$W/ps2" 0 "1:$QUIET"
for i in 10 11; do make_prompt_stop "$W/ps2" "$i"; done
make_baseline "$W/ps2.baseline" "$W/ps2"
make_soak "$W/ps3" 0 "1:$QUIET"
for i in 10 11 12; do make_prompt_stop "$W/ps3" "$i"; done
if ! ./tools/gate_compare.sh --from "$W/ps3" "$W/ps2.baseline" > "$W/out6q" 2>&1; then
    tail -20 "$W/out6q"
    fail "prompt-stop-other 2 -> 3 failed the gate"
elif ! grep -q "NOTE: 3 sessions ended at a prompt" "$W/out6q"; then
    fail "prompt-stop-other 2 -> 3 passed without a NOTE"
fi
make_soak "$W/ps14" 0 "1:$QUIET"
for i in $(seq 10 23); do make_prompt_stop "$W/ps14" "$i"; done
if ./tools/gate_compare.sh --from "$W/ps14" "$W/ps2.baseline" > "$W/out6r" 2>&1; then
    tail -20 "$W/out6r"
    fail "prompt-stop-other 2 -> 14 was reported as a pass"
elif ! grep -q "ended at a prompt (not the death prompt),$" "$W/out6r" || ! grep -q "at least double and at least 10 more" "$W/out6r"; then
    fail "prompt-stop-other 2 -> 14 was not named as the reason for the fail"
fi
make_soak "$W/psall" 0 "1:$QUIET"
for i in $(seq 1 "$SESSIONS"); do make_prompt_stop "$W/psall" "$i"; done
if ./tools/gate_compare.sh --from "$W/psall" "$W/ps2.baseline" > "$W/out6s" 2>&1; then
    fail "every session ending at a non-death prompt was reported as a pass"
fi

# The same run against itself must still pass -- this rule fires on a large
# RISE, not on the mere presence of a death.
if ! ./tools/gate_compare.sh --from "$W/died" "$W/died.baseline" > "$W/out6b" 2>&1; then
    tail -20 "$W/out6b"
    fail "a run with the same dead/stuck count as its own baseline did not pass"
fi

# inc-ep8fv (d): median turns under half the baseline's must fail; at half or
# above must pass.
SOAK_TURNS=500 make_soak "$W/turns-base" 0 "1:$QUIET"
make_baseline "$W/turns.baseline" "$W/turns-base"
if ! grep -q '^turns_median	500$' "$W/turns.baseline"; then
    fail "gate_collect did not record turns_median 500"
fi
SOAK_TURNS=249 make_soak "$W/turns-low" 0 "1:$QUIET"
if ./tools/gate_compare.sh --from "$W/turns-low" "$W/turns.baseline" > "$W/out6m" 2>&1; then
    tail -20 "$W/out6m"
    fail "a median of 249 turns against a baseline of 500 was reported as a pass"
elif ! grep -q "median turns played per session fell to 249 from 500" "$W/out6m"; then
    fail "the low turn count was not named as the reason for the fail"
fi
SOAK_TURNS=250 make_soak "$W/turns-ok" 0 "1:$QUIET"
if ! ./tools/gate_compare.sh --from "$W/turns-ok" "$W/turns.baseline" > "$W/out6n" 2>&1; then
    tail -20 "$W/out6n"
    fail "a median of exactly half the baseline's turns failed the gate"
fi

# inc-ep8fv (e): a run with no turn stamps cannot be measured: exit 2, not 0.
SOAK_TURNS=none make_soak "$W/turns-none" 0 "1:$QUIET"
./tools/gate_compare.sh --from "$W/turns-none" "$W/turns.baseline" > "$W/out6o" 2>&1
RC=$?
if [ "$RC" -ne 2 ] || ! grep -q "CANNOT MEASURE" "$W/out6o"; then
    tail -20 "$W/out6o"
    fail "a run with no turn stamps ended $RC, not exit 2 CANNOT MEASURE"
fi
# ...and a baseline with no turns_median likewise.
grep -v '^turns_' "$W/turns.baseline" > "$W/turns-old.baseline"
./tools/gate_compare.sh --from "$W/turns-ok" "$W/turns-old.baseline" > "$W/out6p" 2>&1
RC=$?
if [ "$RC" -ne 2 ] || ! grep -q "CANNOT MEASURE" "$W/out6p"; then
    tail -20 "$W/out6p"
    fail "a baseline with no turns_median ended $RC, not exit 2 CANNOT MEASURE"
fi

# A baseline recorded before this fix existed has no 'died' field at all.
# That must not silently read as 0 -- a fresh run's real death count would
# then look like a regression every time, on baselines that said nothing
# false, they just never asked. It must warn and still pass.
grep -v '^died	' "$W/died.baseline" > "$W/died-old.baseline"
if ! ./tools/gate_compare.sh --from "$W/died" "$W/died-old.baseline" > "$W/out6c" 2>&1; then
    tail -20 "$W/out6c"
    fail "a baseline with no 'died' field failed the comparison instead of warning"
elif ! grep -q "predates death-counting" "$W/out6c"; then
    fail "a baseline with no 'died' field gave no warning about the missing count"
fi

# 6b. inc-loa.5: the same rule again, for the unguarded threat-disengage
#    prompt. A frozen session generates no more real gameplay either, so it
#    must not be allowed to read as a quieter, healthier build.
make_soak "$W/threat" 0 "1:$QUIET" "2:$QUIET" "3:$QUIET"
make_threat_frozen "$W/threat" 20
make_baseline "$W/threat.baseline" "$W/threat"
if ! grep -q '^threat_frozen	1$' "$W/threat.baseline"; then
    fail "gate_collect did not count one threat-disengage freeze"
fi

make_soak "$W/threat-more" 0 "1:$QUIET" "2:$QUIET" "3:$QUIET"
make_threat_frozen "$W/threat-more" 20
make_threat_frozen "$W/threat-more" 21
if ./tools/gate_compare.sh --from "$W/threat-more" "$W/threat.baseline" > "$W/out6d" 2>&1; then
    tail -20 "$W/out6d"
    fail "a run with more threat-frozen sessions than the baseline was reported as a pass"
elif ! grep -q "threat-disengage prompt" "$W/out6d"; then
    fail "the extra threat-frozen sessions were not named as the reason for the fail"
fi

if ! ./tools/gate_compare.sh --from "$W/threat" "$W/threat.baseline" > "$W/out6e" 2>&1; then
    tail -20 "$W/out6e"
    fail "a run with the same threat-frozen count as its own baseline did not pass"
fi

grep -v '^threat_frozen	' "$W/threat.baseline" > "$W/threat-old.baseline"
if ! ./tools/gate_compare.sh --from "$W/threat" "$W/threat-old.baseline" > "$W/out6f" 2>&1; then
    tail -20 "$W/out6f"
    fail "a baseline with no 'threat_frozen' field failed the comparison instead of warning"
elif ! grep -q "predates that count" "$W/out6f"; then
    fail "a baseline with no 'threat_frozen' field gave no warning about the missing count"
fi

# 6c. inc-b0ziu.3: a session killed by a signal exits 128+N. gate_collect
#    counts it as played, so only an exits comparison can see it.
cp -R "$W/base" "$W/sig"
sed -i.bak 's/^5 0$/5 139/' "$W/sig/exits"
rm -f "$W/sig/exits.bak"
if ./tools/gate_compare.sh --from "$W/sig" "$W/base.baseline" > "$W/out6g" 2>&1; then
    tail -20 "$W/out6g"
    fail "a run with one session exiting 139 against a baseline with none passed"
elif ! grep -q "REGRESSION: 1 sessions crashed on a signal (exit >= 128), baseline had 0" "$W/out6g"; then
    fail "the signal crash was not named as the reason for the fail"
fi
make_baseline "$W/sig.baseline" "$W/sig"
if ! ./tools/gate_compare.sh --from "$W/sig" "$W/sig.baseline" > "$W/out6h" 2>&1; then
    tail -20 "$W/out6h"
    fail "a run with the same signal count as its own baseline did not pass"
fi

# 6d. inc-b0ziu.7: exit 6 means the key script lost sync, so the session
#    stopped playing. It must not read as a quieter run.
cp -R "$W/base" "$W/desync"
sed -i.bak 's/^5 0$/5 6/' "$W/desync/exits"
rm -f "$W/desync/exits.bak"
if ./tools/gate_compare.sh --from "$W/desync" "$W/base.baseline" > "$W/out6i" 2>&1; then
    tail -20 "$W/out6i"
    fail "a run with one session exiting 6 against a baseline with none passed"
elif ! grep -q "REGRESSION: 1 sessions lost script sync (exit 6), baseline had 0" "$W/out6i"; then
    fail "the lost script sync was not named as the reason for the fail"
elif ! grep -q "seed 5 exit 6" "$W/out6i"; then
    fail "the desynced seed was not named"
fi
make_baseline "$W/desync.baseline" "$W/desync"
if ! ./tools/gate_compare.sh --from "$W/desync" "$W/desync.baseline" > "$W/out6j" 2>&1; then
    tail -20 "$W/out6j"
    fail "a run with the same exit-6 count as its own baseline did not pass"
fi

# 7. The settings the run plays with are an input to the result, so a baseline
#    recorded with different ones cannot be compared against. See inc-w43: the
#    finding count moved 4386 -> 4416 because Brian played mid-session and the
#    game rewrote Options.Dat. These check the rule that stops that, without
#    running the game.
echo "settings for the check" > "$W/opts"
SUM="$(gate_options_sum "$W/opts")"

make_baseline "$W/pinned.baseline" "$W/base" "$SUM"
if ! gate_options_check "$W/pinned.baseline" "$W/opts" > "$W/out6" 2>&1; then
    cat "$W/out6"
    fail "a baseline recorded with the very settings in use was refused"
fi

echo "somebody changed a setting" > "$W/opts2"
if gate_options_check "$W/pinned.baseline" "$W/opts2" > "$W/out7" 2>&1; then
    fail "a baseline recorded with DIFFERENT settings was accepted"
elif ! grep -q "not comparable" "$W/out7"; then
    fail "the settings mismatch was refused without saying why"
fi

if gate_options_check "$W/base.baseline" "$W/opts" > "$W/out8" 2>&1; then
    fail "a baseline with no settings checksum was accepted; every baseline"
    fail "recorded before the settings were pinned is that shape"
fi

if gate_options_check "$W/pinned.baseline" "$W/gone" > "$W/out9" 2>&1; then
    fail "a missing settings file was accepted"
fi

# 8. inc-upus4: the landing baseline and the full baseline each record, and are
#    compared with, their own settings file. The two files differ, so a
#    baseline carries the checksum of the file its set uses and no other.
LSUM="$(gate_options_sum "$GATE_OPTIONS_LANDING")"
SSUM="$(gate_options_sum "$GATE_OPTIONS_SOAK")"
[ "$LSUM" != "$SSUM" ] || fail "the landing and soak settings files are identical"
make_soak "$W/rec-soak" 0 "5:$QUIET"
mkdir -p "$W/rec/landing"
GATE_RECORD_FROM="$W/rec-soak" GATE_RECORD_GATES_DIR="$W/rec" \
    GATE_RECORD_LANDING_DIR="$W/rec/landing" \
    ./tools/gate_record.sh tools/keys/dive.keys 40 1 > "$W/out8a" 2>&1 ||
    fail "gate_record refused a clean 40-session soak"
GATE_RECORD_FROM="$W/rec-soak" GATE_RECORD_GATES_DIR="$W/rec" \
    GATE_RECORD_LANDING_DIR="$W/rec/landing" \
    ./tools/gate_record.sh --landing tools/keys/dive.keys 40 1 > "$W/out8b" 2>&1 ||
    fail "gate_record --landing refused a clean soak"
[ "$(gate_field "$W/rec/dive.baseline" options)" = "$SSUM" ] ||
    fail "the full baseline does not carry the soak settings checksum"
[ "$(gate_field "$W/rec/landing/dive.baseline" options)" = "$LSUM" ] ||
    fail "the landing baseline does not carry the landing settings checksum"
[ "$(gate_options_for "$W/rec/landing/dive.baseline")" = "$GATE_OPTIONS_LANDING" ] ||
    fail "gate_compare would play a landing baseline with the wrong settings file"
[ "$(gate_options_for "$W/rec/dive.baseline")" = "$GATE_OPTIONS_SOAK" ] ||
    fail "gate_compare would play a full baseline with the wrong settings file"
# A landing baseline holding the soak checksum is refused before any session plays.
mkdir -p "$W/wrong/landing"
sed "s/^options	.*/options	$SSUM/" "$W/rec/landing/dive.baseline" > "$W/wrong/landing/dive.baseline"
if ./tools/gate_compare.sh "$W/wrong/landing/dive.baseline" > "$W/out8c" 2>&1 ||
        ! grep -q "REFUSED" "$W/out8c"; then
    fail "a landing baseline recorded with the soak settings was not refused"
fi

# 9. inc-upus4: the landing fails CLOSED. gate_compare exit 2 reads as green in
#    the landing gate, so a missing landing baseline must exit 1.
mkdir -p "$W/g9/landing" "$W/g9/ok/landing"
cp "$W/base.baseline" "$W/g9/dive-depth-2.baseline"
cp "$W/base.baseline" "$W/g9/dive-depth-3.baseline"
cp "$W/base.baseline" "$W/g9/ok/dive-depth-2.baseline"
cp "$W/base.baseline" "$W/g9/ok/dive-depth-3.baseline"
cp "$W/base.baseline" "$W/g9/ok/landing/dive-depth-2.baseline"
cp "$W/base.baseline" "$W/g9/ok/landing/dive-depth-3.baseline"
GATE_COMPARE_GATES_DIR="$W/g9" GATE_COMPARE_LANDING_DIR="$W/g9/landing" \
    ./tools/gate_compare.sh --landing --from "$W/base" > "$W/out9a" 2>&1
RC9=$?
if [ "$RC9" -ne 1 ] || ! grep -q "LANDING BASELINE MISSING" "$W/out9a"; then
    fail "a landing run with no landing baseline did not fail (rc $RC9)"
fi
cp "$W/base.baseline" "$W/g9/landing/dive-depth-2.baseline"
GATE_COMPARE_GATES_DIR="$W/g9" GATE_COMPARE_LANDING_DIR="$W/g9/landing" \
    ./tools/gate_compare.sh --landing --from "$W/base" > "$W/out9b" 2>&1
RC9=$?
if [ "$RC9" -ne 1 ] || ! grep -q "dive-depth-3.baseline" "$W/out9b"; then
    fail "a landing baseline missing for one depth did not fail (rc $RC9)"
fi
if ! GATE_COMPARE_GATES_DIR="$W/g9/ok" GATE_COMPARE_LANDING_DIR="$W/g9/ok/landing" \
        ./tools/gate_compare.sh --landing --from "$W/base" > "$W/out9c" 2>&1; then
    tail -10 "$W/out9c"
    fail "a complete landing baseline set did not pass against its own run"
fi

if [ "$FAILED" -eq 0 ]; then
    echo "PASS: the gate fails on an unseen message in many sessions, tolerates"
    echo "      one in a single session, fails when sessions stop reaching the"
    echo "      map, reports a message that has gone as an improvement, fails"
    echo "      when every session dies, deaths double and rise by 10, or median"
    echo "      turns halve, passes a small death rise with a NOTE, exits 2 when"
    echo "      turns are missing, fails on more threat-disengage freezes than"
    echo "      the baseline while warning rather"
    echo "      than guessing when a baseline never counted one at all, and"
    echo "      refuses to compare across two different sets of settings,"
    echo "      records and compares each baseline set with its own settings file,"
    echo "      and fails the landing when a landing baseline is missing"
    exit 0
fi
exit 1
