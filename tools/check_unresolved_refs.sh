#!/bin/bash
# gate: live
# Does a module build report any unresolved reference that is not on the allow-list?
#
# WHAT HAPPENS. The module compiler prints "Warning -- Unresolved References:"
# and a comma-separated name list (src/RComp.cpp) when lib/*.irh names a
# monster, spell or domain the module never defines. The build still exits 0, so
# a dangling "$"dryad"" in a region's encounter list sat unnoticed (inc-wjvwc).
# This check recompiles the module with the tree's ./incursion-headless and
# fails on every name not in tools/unresolved_refs.allow.
#
# It also FAILS when the compile did not run (no binary, compile error, no
# "Parsed [main.irc]" line, module file not refreshed) and when an allow-list
# name is no longer reported, so the list cannot go stale.
#
# fact: the compiler's warning text -- the tree's own lib/ and src/RComp.cpp; no seed, no session
# fact: the compile ran -- the private module (mktemp dir below) must appear and the "Parsed [main.irc]" line must appear
# fact: the tree's module -- never written; the compile writes a private mod/ under mktemp
# fact: settings -- none read; the compiler reads no options file
#
# Usage: tools/check_unresolved_refs.sh
# Exit:  0 pass, 1 fail, 2 could not measure (no binary).
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
BIN="$ROOT/incursion-headless"
ALLOW="$ROOT/tools/unresolved_refs.allow"
mkdir -p logs
LOG="$ROOT/logs/unresolved-refs.log"

[ -x "$BIN" ] || { echo "COULD NOT MEASURE: no $BIN. Run: BACKEND=posix ./build_macos.sh"; exit 2; }
[ -f "$ALLOW" ] || { echo "FAIL: missing $ALLOW"; exit 1; }

# The compiler writes mod/Incursion.Mod and lib/program.i under INCURSIONPATH.
# Give it a private copy of lib/ and an empty mod/, so it never writes the
# tree's files while the soak of a landing gate loads them (inc-btk1t).
PRIV="$(mktemp -d "$ROOT/logs/unresolved-refs.XXXXXX")" || { echo "COULD NOT MEASURE: no temp dir"; exit 2; }
trap 'rm -rf "$PRIV"' EXIT
mkdir "$PRIV/mod" "$PRIV/logs" "$PRIV/save"
ln -s "$ROOT/inc" "$PRIV/inc"
cp -R "$ROOT/lib" "$PRIV/lib"
rm -f "$PRIV/lib/program.i"
MOD="$PRIV/mod/Incursion.Mod"
if ! INCURSIONPATH="$PRIV/" "$BIN" -compile main.irc > "$LOG" 2>&1; then
    echo "FAIL: the module compile exited non-zero. See $LOG"; tail -5 "$LOG"; exit 1
fi
if [ ! -s "$MOD" ] || ! grep -q 'Parsed \[main.irc\]' "$LOG"; then
    echo "FAIL: the compile left no proof it ran (no private module or no Parsed line). See $LOG"
    exit 1
fi

# Reported names: the line after the warning, split on commas.
reported="$(awk '/^Warning -- Unresolved References:/{getline; print; exit}' "$LOG" \
    | tr ',' '\n' | sed 's/^[[:space:]]*//; s/[[:space:]]*$//' | sed '/^$/d')"
allowed="$(sed 's/#.*//' "$ALLOW" | sed 's/^[[:space:]]*//' | grep -v '^$' \
    | awk '{ i=index($0,"  "); print (i? substr($0,1,i-1) : $0) }')"

fail=0
while IFS= read -r n; do
    [ -z "$n" ] && continue
    if ! grep -qixF -- "$n" <<< "$allowed"; then
        echo "FAIL: unresolved reference not on the allow-list: $n"; fail=1
    fi
done <<< "$reported"
while IFS= read -r a; do
    [ -z "$a" ] && continue
    if ! grep -qixF -- "$a" <<< "$reported"; then
        echo "FAIL: allow-list name no longer reported (delete its line): $a"; fail=1
    fi
done <<< "$allowed"

[ "$fail" = 0 ] && echo "PASS: every unresolved reference is on tools/unresolved_refs.allow"
exit "$fail"
