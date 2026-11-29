#!/bin/bash
# gate: live
# inc-8vrs8: examining (x) an item with a BLACK glyph must show its full title
# and Desc. Item::DescribeWithTitle formatted the glyph colour as -(char)BLACK,
# a NUL, which ended the string after "('" and dropped the whole description.
# Exit 0: the black item's popup holds the full title and the Desc.
# Exit 1: the title is cut or the Desc is missing (the bug).
# Exit 2: the scenario could not be established (never a pass).
#
# fact: character -- fixture kobold-rogue-seed1 (INCURSION_LOAD)
# fact: settings -- tools/fixtures/options-2026-08-22.dat
# fact: a black-glyph item -- spellbook [Shadowcraft], static `Image: black GLYPH_BOOK` (lib/sp_books.irh), made by wizard "Item Acquisition" in tools/keys/black-glyph-examine.keys; no flavor roll
# fact: the control potion -- wizard "Item Acquisition" Potion of Light; its colour is a flavor roll, but only the glyph character '!' is read
# fact: the matched text -- "Spellbook [Shadowcraft]" name and "('" + book glyph, from lib/sp_books.irh and GLYPH_BOOK
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
[ -x ./incursion-headless ] || { echo "FAIL: build first: BACKEND=posix ./build_macos.sh"; exit 2; }
mkdir -p logs/runs
RD="$ROOT/logs/runs/$(date +%Y%m%d-%H%M%S)-$$-black_glyph"
# </dev/null: with an inherited stdin the pty setup fails ("tcgetattr/ioctl").
INCURSION_RUN_DIR="$RD" INCURSION_OPTIONS=tools/fixtures/options-2026-08-22.dat \
  INCURSION_LOAD=kobold-rogue-seed1 tools/headless.sh --tty tools/keys/black-glyph-examine.keys 1 \
  > "$RD.out" 2>&1 < /dev/null
rc=$?; S="$RD/logs/screens"
echo "run: $RD (exit $rc)"
[ "$rc" -eq 0 ] && [ -d "$S" ] || { echo "UNESTABLISHED: run did not finish; see $RD.out"; exit 2; }
dump() { grep -m1 -- "-$1.txt" <<< "$(ls "$S")"; }
bm=$(dump black-manager); be=$(dump black-examine); pe=$(dump potion-examine)
[ -n "$bm" ] && grep -q "Shadowcraft" "$S/$bm" || { echo "UNESTABLISHED: no black book acquired"; exit 2; }
[ -n "$be" ] && grep -q "Spellbook \[Shadowcraft\]" "$S/$be" || { echo "UNESTABLISHED: no black-book popup"; exit 2; }
[ -n "$pe" ] && grep -q "Potion Of Light" "$S/$pe" || { echo "UNESTABLISHED: no control potion popup"; exit 2; }
grep -q "('!')" "$S/$pe" || { echo "FAIL control potion title lost its \"('!')\" ($pe)"; exit 1; }
echo "ok   control potion title ends ('!')"
grep -n "Shadowcraft" "$S/$be" | head -2
# A cut title ends at "('"; a whole one closes with "')". The Desc lists the book's spells.
if grep -q "('.')" "$S/$be" && grep -q -i "shadow monsters" "$S/$be"; then
  echo "ok   black book popup shows full title and Desc ($be)"; exit 0
fi
echo "FAIL black book popup is cut: no full title or no Desc ($be)"; exit 1
