#!/bin/bash
# gate: live
# Does a Ranger hold and re-pick spells as DIVINE, not bardic? (bd inc-i2b3n)
#
# THE RULING. Bardic spells are permanent once learned. The owner ruled that a Ranger MUST use the divine type, like
# the Paladin: the spell shows as a divine row in Learn Spells, can be unmarked, and drops at the next full rest; a new
# pick waits for the rest. lib/classes.irh gave the Ranger Stati[SPELL_ACCESS,SP_BARDIC,+1]; it now gives SP_DIVINE.
#
# THE CASES (the oracle is INCURSION_SPELLFLAG_PROBE, one line per held spell at load and after each rest, plus the
# Learn Spells screen dumps and, for B, a -dump of the save written after the load):
#   A. AC1+AC2, in play. A new Human Ranger 4 (tools/fixtures/chars/human-ranger-divine-seed1.char) marks Alarm in
#      Learn Spells (row source reads Divine), rests: Alarm divine=1 bardic=0. Then unmarks Alarm and marks Arrow Mind:
#      the screen reads "Forget at rest" and "Learn at rest" (the swap waits), and after the next rest Alarm is gone
#      and Arrow Mind divine=1 bardic=0.
#   B. AC3. tools/fixtures/specimens/human-ranger-bardic-seed1.sav was written by the build BEFORE inc-i2b3n
#      (tools/keys/ranger-bardic-save.keys): Alarm held bardic, Ranger stati bardic. The fixed build loads it with
#      Alarm divine=1 bardic=0 pend_div=1 (the first rest changes nothing), and the re-saved file holds the same
#      SpellLevel[0] learned count as the specimen.
#   C. AC4. A Bard (orc-bard-reapply-seed1, Bard 6) keeps every bardic spell bardic, at load and after a rest. A
#      Bard/Ranger multiclass is not run: no fixture holds one; the load rule moves a spell only when NO bard row grants it
#      (Player::ReconcileBardicToDivine), so a spell the Bard list grants stays bardic. That is Reasoned, not Observed.
#
# fact: character, case A -- fixture human-ranger-divine-seed1 (built from its .char, served by tools/fixture_cache.sh) (INCURSION_LOAD)
# fact: the ranger's wizard mode, level 4 and a free depth-2 level -- tools/keys/setup-human-ranger-divine-seed1.keys
# fact: character and held spell, case B -- tools/fixtures/specimens/human-ranger-bardic-seed1.sav, the frozen old-build save (a save-format check: it keeps its .sav; made by tools/keys/ranger-bardic-save.keys on the tree before inc-i2b3n)
# fact: character, case C -- fixture orc-bard-reapply-seed1 (built from its .char) (INCURSION_LOAD), state from tools/keys/setup-orc-bard-reapply-seed1.keys
# fact: settings -- tools/fixtures/options-2026-08-22.dat
# fact: no hostile in view for a rest -- wizard Genocide Everything in the key scripts, run again before the second rest
# fact: arrival square may be a chasm ("You fall..." waits for ENTER) -- key scripts answer it with @while "You fall" ENTER
# fact: a disguised monster's reveal puts -- more -- in the rest message -- key scripts @while "-- more --" SPACE
# fact: Learn Spells row order (Alarm first, Arrow Mind second) -- LearnSpell sorts rows by name; the list is lib/classes.irh's Ranger list
# fact: spell source bits at load and after rest -- INCURSION_SPELLFLAG_PROBE=1
#
# PROVED RED with --prove-red: the mutation gives the Ranger the bardic grant again, so case A finds Alarm bardic=1.
# Case B was proved red by hand: with the load rule removed from src/Registry.cpp, Alarm stays bardic=1.
#
# Usage: tools/check_ranger_divine.sh [--prove-red]  (0 pass, 1 fail, 2 could not measure)
. "$(dirname "$0")/check_lib.sh"

CHECK_OPTIONS=tools/fixtures/options-2026-08-22.dat

check_mutation lib/classes.irh \
'      Stati[SPELL_ACCESS,SP_DIVINE,+1]  at every level starting at 3rd;' \
'      Stati[SPELL_ACCESS,SP_BARDIC,+1]  at every level starting at 3rd;'

RANGER=human-ranger-divine-seed1
BARD=orc-bard-reapply-seed1
SPECIMEN=tools/fixtures/specimens/human-ranger-bardic-seed1.sav
for f in tools/fixtures/chars/$RANGER.char tools/fixtures/chars/$BARD.char "$SPECIMEN"; do
    [ -f "$f" ] || _check_die 2 "no $f."
done
check_build posix

export INCURSION_SPELLFLAG_PROBE=1
FAIL=0

run_case() { # <label> <load> <keys> <seed> -- sets LOG to the run's errors.log
    export INCURSION_LOAD="$2"
    check_run "$3" "$4"
    LOG="$CHECK_RUN/logs/errors.log"
    [ -f "$LOG" ] || _check_die 2 "case $1: the run logged nothing."
}
block() { # <n> -- the probe lines of the n-th probe block (1 load, 2 after rest 1, 3 after rest 2)
    grep -E '^[0-9].*SPELLFLAG_PROBE' "$LOG" | sed 's/^.*SPELLFLAG_PROBE //' |
        awk -v n="$1" 'BEGIN{b=1} b==n{print} /^migrated=/{b++}'
}
need_block() { # <label> <n>
    block "$2" | grep -q '^migrated=' || _check_die 2 "case $1: no probe block $2, so the rest or load" \
        "it follows did not happen. See $CHECK_RUN."
}
bit() { # <block n> <spell> <field> -- 0, 1, or "none" when the spell has no line
    local line
    line="$(block "$1" | grep -E "^$2 known=" | head -1)"
    [ -n "$line" ] || { echo none; return; }
    printf '%s\n' "$line" | grep -oE " $3=[01]" | sed "s/ $3=//"
}
want() { # <label> <block> <spell> <field> <value>
    local got
    got="$(bit "$2" "$3" "$4")"
    if [ "$got" != "$5" ]; then
        echo "FAIL $1: block $2, $3 $4=$got (want $5)."
        FAIL=1
    else
        echo "  $1: block $2, $3 $4=$got"
    fi
}

# A. a Ranger learns, rests, swaps, rests
run_case A "$RANGER" tools/keys/ranger-divine-learn.keys 1
need_block A 2; need_block A 3
grep -qF '[ ]  Alarm                  Divine' "$CHECK_RUN"/logs/screens/*learn-open.txt \
    || { echo "FAIL A: the Learn Spells row for Alarm does not read Divine."; FAIL=1; }
grep -qF 'Forget at rest' "$CHECK_RUN"/logs/screens/*learn-swapped.txt \
    && grep -qF 'Learn at rest' "$CHECK_RUN"/logs/screens/*learn-swapped.txt \
    || { echo "FAIL A: the swap did not read Forget at rest / Learn at rest."; FAIL=1; }
want A 2 Alarm divine 1
want A 2 Alarm bardic 0
if [ "$(bit 3 Alarm divine)" = "1" ]; then
    echo "FAIL A: block 3, Alarm was unmarked but is still divine=1 after the rest."
    FAIL=1
else
    echo "  A: block 3, Alarm dropped (divine=$(bit 3 Alarm divine))"
fi
want A 3 Arrow_Mind divine 1
want A 3 Arrow_Mind bardic 0

# B. the old-build save loads as divine, with the same learned count
before="$(INCURSION_DUMP_CANONICAL=1 ./incursion-headless -dump "$SPECIMEN" 2>&1 | grep -E '^SpellLevel\[0\]: learned=' | head -1 | sed 's/ slots.*//')"
[ -n "$before" ] || _check_die 2 "case B: the specimen dump shows no SpellLevel[0] line."
run_case B "$SPECIMEN" tools/keys/ranger-bardic-load.keys 1
need_block B 1
want B 1 Alarm divine 1
want B 1 Alarm bardic 0
want B 1 Alarm pend_div 1
SAVED="$(ls "$CHECK_RUN"/save/*.sav 2>/dev/null | head -1)"
[ -n "$SAVED" ] || _check_die 2 "case B: the run wrote no save."
after="$(INCURSION_DUMP_CANONICAL=1 ./incursion-headless -dump "$SAVED" 2>&1 | grep -E '^SpellLevel\[0\]: learned=' | head -1 | sed 's/ slots.*//')"
if [ "$before" != "$after" ] || [ -z "$after" ]; then
    echo "FAIL B: learned count before load '$before', after '$after'."
    FAIL=1
else
    echo "  B: $before before the load, $after after it"
fi

# C. a Bard keeps its bardic spells
run_case C "$BARD" tools/keys/rest-per-source-restonly-bard.keys 1
need_block C 1; need_block C 2
nb=0
while read -r name; do
    [ -n "$name" ] || continue
    nb=$((nb + 1))
    for b in 1 2; do
        want C "$b" "$name" bardic 1
        want C "$b" "$name" divine 0
    done
done < <(block 1 | grep -E ' bardic=1' | awk '{print $1}')
[ "$nb" -gt 0 ] || _check_die 2 "case C: the bard holds no bardic spell at load."

CHECK_EXPECTS=$((CHECK_EXPECTS + 1))
[ "$FAIL" -eq 0 ] || CHECK_FAIL=1
check_done "a Ranger holds and re-picks divine spells, an old bardic ranger save loads divine, and a Bard stays bardic"
