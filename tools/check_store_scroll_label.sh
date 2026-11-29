#!/bin/bash
# gate: live
# Regression check for inc-zjsu8: Roark Ironbeard's store lists a scroll of a
# type the character has not identified as "Scrolls of Knock labeled Tuliv
# Jessek". The store names each ware by its identified name (NA_IDENT,
# src/Managers.cpp), but the scroll's naming script (lib/mundane.irh, Item
# "scroll", EV_GETNAME) adds " labeled <flavor>" whenever the item is not known
# and never reads NA_IDENT, so the label leaks into the store list. A player
# who sees the store's list sees a name the store itself must know.
#
# One session (tools/keys/store-scroll-label.keys) reads three facts:
#
#   AC1  Every scroll row in Roark's store list, whole: none may say "labeled".
#        Wizard "Acquire Unknown Item" puts one scroll each of Identify, Knock
#        and Dispel Magic into the pack, unidentified: three types the store
#        also stocks. The pack must show all three as "? scroll labeled ...",
#        which proves, from the run itself, that those types are unidentified
#        for this character while the store lists them.
#   AC2a Outside the store, each of those unidentified scrolls in the pack
#        still reads "labeled <flavor>".
#   AC2b A scroll the character has identified (wizard Item Acquisition: a
#        Scroll of Wizard Sight) reads by its plain name, with no "labeled".
#
# fact: character, gold, inventory -- INCURSION_LOAD=orc-barbarian-seed1-opt0818-store, built from its
#   .char and served by tools/fixture_cache.sh
# fact: Roark's scroll stock (types, counts, order) -- the necessities list of lib/dungeon.irh stocks Identify,
#   Dispel Magic, Transmute Rock to Mud and Knock every day; the check reads which rows exist and needs the
#   Dispel Magic, Identify and Knock rows, else INCONCLUSIVE; it never reads a count or a price
# fact: scroll flavors (the "labeled X" words) -- never asserted; only the word "labeled" is read
# fact: unidentified scroll in the pack -- wizard "Acquire Unknown Item" (src/Debug.cpp, case 5) with the
#   list position stopped by @expect "Scroll of <name>" in the keys, so a drifted position gives INCONCLUSIVE
# fact: identified scroll in the pack -- wizard "Item Acquisition" (case 4) of the Scroll of Wizard Sight,
#   position stopped by @expect
# fact: settings -- INCURSION_OPTIONS=tools/fixtures/options-2026-08-18.dat
# fact: no roll -- acquiring, naming and listing draw no random number the check reads
#
# A run that never reached the store, or whose keys never reached the pack, says
# nothing and is reported INCONCLUSIVE, never PASS.
#
# Usage: tools/check_store_scroll_label.sh    (0 pass, 1 fail, 2 inconclusive)
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

SEED=1
FIXTURE=orc-barbarian-seed1-opt0818-store   # the bare name: built from tools/fixtures/chars/$FIXTURE.char

[ -x ./incursion-headless ] || {
    echo "INCONCLUSIVE: ./incursion-headless not built. Run: BACKEND=posix ./build_macos.sh"
    exit 2
}

out="$(INCURSION_LOAD="$FIXTURE" INCURSION_OPTIONS=tools/fixtures/options-2026-08-18.dat \
    tools/headless.sh tools/keys/store-scroll-label.keys "$SEED" 2>&1)"
run="$(echo "$out" | awk '/^run:/ {print $2}')"
S="$run/logs/screens"

for f in pack store-open store-scrolls-a store-scrolls-b store-scrolls-c; do
    [ -f "$S"/*-"$f".txt ] || {
        echo "INCONCLUSIVE: the session produced no $f screen. Run dir: $run"
        exit 2
    }
done
scr() { cat "$S"/*-"$1".txt; }

grep -q "Roark Ironbeard, Proprietor" <<< "$(scr store-open)" || {
    echo "INCONCLUSIVE: the store never opened. Run dir: $run"
    exit 2
}
if ! grep -q "ended: *cleanly" <<<"$out"; then
    echo "INCONCLUSIVE: the session did not end cleanly. Run dir: $run"
    exit 2
fi

# The pack: three unidentified scrolls and the identified Wizard Sight.
pack_scrolls="$(scr pack | grep -E '^ *[0-9]+\) .*[Ss]croll' | sed 's/ *[0-9.]*s *$//')"
n_unknown="$(grep -c '^ *[0-9]*) ? scroll' <<< "$pack_scrolls")"
n_known="$(grep -c 'Scroll of Wizard Sight' <<< "$pack_scrolls")"
if [ "$n_unknown" -ne 3 ] || [ "$n_known" -ne 1 ]; then
    echo "INCONCLUSIVE: the pack should hold 3 unidentified scrolls and 1 Scroll of Wizard Sight, found $n_unknown and $n_known. Run dir: $run"
    exit 2
fi

# The store: every scroll row, from the three pages of the session.
rows="$(for p in store-scrolls-a store-scrolls-b store-scrolls-c; do scr "$p"; done \
    | cut -c1-63 | grep -E '^ *[0-9]+\) .*Scrolls? of ' | sed 's/ *[0-9]* gp *[v^]* *$//' | sort -u)"
for t in "Dispel Magic" "Identify" "Knock"; do
    grep -q "Scrolls of $t" <<< "$rows" || {
        echo "INCONCLUSIVE: no store row for Scrolls of $t, so the store scroll list was not read. Run dir: $run"
        exit 2
    }
done

fail=0

# AC1. No store scroll row may carry a label.
while IFS= read -r row; do
    [ -n "$row" ] || continue
    if grep -q "labeled" <<< "$row"; then
        echo "FAIL AC1: the store lists a scroll with its flavor label: \"$(echo "$row" | sed 's/^ *//')\"."
        fail=1
    fi
done <<< "$rows"

# AC2a. Each unidentified scroll in the pack keeps its label.
while IFS= read -r row; do
    grep -q '^ *[0-9]*) ? scroll' <<< "$row" || continue
    if ! grep -qE '\? scroll labeled [A-Za-z]' <<< "$row"; then
        echo "FAIL AC2a: an unidentified scroll in the pack lost its label: \"$(echo "$row" | sed 's/^ *//')\"."
        fail=1
    fi
done <<< "$pack_scrolls"

# AC2b. The identified scroll reads by its plain name.
known_row="$(grep 'Scroll of Wizard Sight' <<< "$pack_scrolls")"
if grep -q "labeled" <<< "$known_row"; then
    echo "FAIL AC2b: an identified scroll shows a label: \"$(echo "$known_row" | sed 's/^ *//')\"."
    fail=1
fi

if [ "$fail" = 1 ]; then
    echo "Run dir: $run"
    exit 1
fi

n_rows="$(grep -c . <<< "$rows")"
echo "PASS: $n_rows store scroll rows carry no label (3 of their types are unidentified in the pack); pack scrolls keep their label, the identified one reads plain."
echo "Run dir: $run"
exit 0
