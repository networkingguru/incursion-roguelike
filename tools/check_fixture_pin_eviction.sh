#!/usr/bin/env bash
# gate: live
#
# Does a fixture entry that a registered pin record names survive the keep-3 eviction?
#
# WHAT IS BEING PROVED. Bead inc-17a7w. After every build, tools/fixture_cache.sh
# keeps the 3 newest keys of a fixture name and deletes the rest (A13). It must not
# delete an entry named by a pin record: a file in $STATE_DIR/fixture-pins.d/ or
# $INCURSION_FIXTURE_PIN. In a scratch cache: 1 real entry (key K) plus 4 planted
# older entries; the oldest, P, is named by a registered record. After K is removed
# and rebuilt (which runs the eviction): P's entry exists, exactly 3 unpinned entries
# stay, the other oldest unpinned plant is gone, and a lookup under
# INCURSION_FIXTURE_PIN serves P's .sav.
#
# RED MUTATION (proved by hand when the check was written): remove the registry read
# from the eviction loop of tools/fixture_cache.sh; P's entry is deleted and this fails.
#
# fact: the character -- tools/fixtures/chars/orc-barbarian-seed1-opt0822.char, committed; built from the file alone
# fact: the random stream -- the seed: line of that .char feeds the one real build; build_fixture.sh removes every other INCURSION_* variable; no assertion reads a drawn value, only which cache directories exist
# fact: the options -- the options: line of the .char names tools/fixtures/options-2026-08-22.dat, committed; no assertion reads an option
# fact: the cache, the registry and the locks -- scratch directories made by this script (INCURSION_FIXTURE_CACHE); the worktree's real cache is never read or written, and INCURSION_FIXTURE_PIN is unset except for the last lookup, where it names the scratch record
# fact: the binary -- INCURSION_BIN or ./incursion-headless; only its hash enters the key K, and no assertion reads K's value
# fact: the planted keys and the clock -- fixed 64-hex strings and touch -t dates in 2001; the real entry is newer by construction
#
# Usage: INCURSION_BIN=./incursion-headless tools/check_fixture_pin_eviction.sh
# Exit: 0 pass; 1 fail; 2 could not run.
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT" || exit 2
BIN="${INCURSION_BIN:-./incursion-headless}"
[ -x "$BIN" ] || { echo "INCONCLUSIVE: $BIN is not built"; exit 2; }
export INCURSION_BIN="$BIN"
unset INCURSION_FIXTURE_PIN INCURSION_FIXTURE_CACHE

NAME=orc-barbarian-seed1-opt0822
[ -f "tools/fixtures/chars/$NAME.char" ] || { echo "INCONCLUSIVE: $NAME.char is missing"; exit 2; }

mkdir -p "$ROOT/logs" || exit 2
W="$(mktemp -d "$ROOT/logs/fixture-pin-evict.XXXXXX")" || exit 2
trap 'rm -rf "$W"' EXIT
export INCURSION_FIXTURE_CACHE="$W/cache"
C="$W/cache"

SAV="$(tools/fixture_cache.sh "$NAME" 2> "$W/err")" || { echo "INCONCLUSIVE: the first build failed: $(tail -1 "$W/err")"; exit 2; }
K="$(basename "$(dirname "$SAV")")"

# The planted keys, oldest first: P is the pinned one.
P=1111111111111111111111111111111111111111111111111111111111111111
F2=2222222222222222222222222222222222222222222222222222222222222222
F3=3333333333333333333333333333333333333333333333333333333333333333
F4=4444444444444444444444444444444444444444444444444444444444444444
stamp=200101010000
for k in $P $F2 $F3 $F4; do
    mkdir -p "$C/$k" || exit 2
    cp "$C/$K/$NAME.sav" "$C/$k/$NAME.sav" && cp "$C/$K/$NAME.sheet.txt" "$C/$k/$NAME.sheet.txt" || exit 2
    touch -t "$stamp" "$C/$k/$NAME.sav" "$C/$k/$NAME.sheet.txt"
    stamp=$((stamp + 100))
done
mkdir -p "$W/fixture-pins.d" || exit 2
printf '%s\t%s\n' "$NAME" "$P" > "$W/fixture-pins.d/test"

rm -rf "${C:?}/$K"
tools/fixture_cache.sh "$NAME" > "$W/out2" 2> "$W/err2" || { echo "INCONCLUSIVE: the second build failed: $(tail -1 "$W/err2")"; exit 2; }

fail=0
ok()  { echo "ok   $1"; }
bad() { echo "FAIL $1"; fail=1; }

[ -f "$C/$P/$NAME.sav" ] && ok "the pinned entry survived the eviction" || bad "the pinned entry was evicted"
n=0
for d in "$C"/*/; do
    k="$(basename "$d")"
    [ "$k" = "$P" ] && continue
    [ -f "$d$NAME.sav" ] && n=$((n + 1))
done
[ "$n" -eq 3 ] && ok "exactly 3 unpinned entries stay" || bad "$n unpinned entries stay (want 3)"
[ ! -e "$C/$F2/$NAME.sav" ] && ok "the oldest unpinned plant is gone" || bad "the oldest unpinned plant stays"
[ -f "$C/$F4/$NAME.sav" ] && [ -f "$C/$F3/$NAME.sav" ] && ok "the newer plants stay" || bad "a newer plant was evicted"

got="$(INCURSION_FIXTURE_PIN="$W/fixture-pins.d/test" tools/fixture_cache.sh "$NAME" 2> /dev/null)"
[ "$got" = "$C/$P/$NAME.sav" ] && ok "a lookup under the pin serves the pinned .sav" || bad "the pinned lookup printed '$got'"

[ "$fail" -eq 0 ] && echo "PASS" || echo "FAILED"
exit "$fail"
