#!/usr/bin/env bash
# gate: cheap
#
# Does build_macos.sh refuse to build in the bare epic worktree, and only there?
#
# WHAT IS BEING PROVED (bead inc-i7fmc). The directory Incursion-inc-pu6v feeds
# Brian's play builds. build_macos.sh run from a directory whose physical name
# is exactly that, with INCURSION_PLAY_BUILD unset, MUST print the guard message
# and exit 4. Any other name (a suffixed bead worktree, another name) and the
# INCURSION_PLAY_BUILD=1 override MUST get past the guard. A symlink to the epic
# directory MUST still be refused (the guard reads pwd -P).
# Only build_macos.sh is copied into a temp dir, so a run past the guard stops at
# its first python3 check ("BUILD STOPPED", exit 1) before it writes anything.
# No compile, no game run.
#
# fact: the script under test -- the build_macos.sh beside this check, copied into a mktemp -d directory; no real worktree is read or built in
# fact: the directory names -- created by this check inside its own mktemp -d directory
# fact: the environment -- INCURSION_PLAY_BUILD and INCURSION_FAST_PROBE are unset in each case unless the case sets one
#
# Usage: tools/check_play_build_guard.sh [--selftest]
#   --selftest  strips the guard from the copy, runs case (a), and requires RED.
# Exit: 0 pass; 1 fail; 2 could not run.
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/build_macos.sh"
[ -f "$SRC" ] || { echo "INCONCLUSIVE: $SRC missing"; exit 2; }
W="$(mktemp -d "${TMPDIR:-/tmp}/play-guard.XXXXXX")" || exit 2
W="$(cd "$W" && pwd -P)"
trap 'rm -rf "$W"' EXIT

mkdir -p "$W/Incursion-inc-pu6v" "$W/Incursion-inc-pu6v.5" "$W/Incursion-other" || exit 2
ln -s "$W/Incursion-inc-pu6v" "$W/link-elsewhere" || exit 2

# run <script-source> <dir> [KEY=VAL]: copy the script into dir, run it, set
# RC and LOG. Runs from the physical dir through the given path.
run() {
    local src="$1" dir="$2"; shift 2
    cp -f "$src" "$dir/build_macos.sh" || exit 2
    LOG="$(cd "$dir" && env -u INCURSION_PLAY_BUILD -u INCURSION_FAST_PROBE "$@" BACKEND=posix OUT="$W/private-out" EXTRA_CXXFLAGS=-DPLAY_BUILD_GUARD_CHECK \
        bash ./build_macos.sh 2>&1 < /dev/null)"
    RC=$?
}
refused() { [ "$RC" = 4 ] && grep -q 'build: REFUSED' <<< "$LOG"; }

if [ "${1:-}" = "--selftest" ]; then
    CP="$W/stripped.sh"
    grep -q '^# >>> play-build guard' "$SRC" && grep -q '^# <<< play-build guard' "$SRC" \
        || { echo "INCONCLUSIVE: guard markers missing in build_macos.sh"; exit 2; }
    sed '/^# >>> play-build guard/,/^# <<< play-build guard/d' "$SRC" > "$CP" || exit 2
    run "$CP" "$W/Incursion-inc-pu6v" FOO=1
    if refused; then echo "SELFTEST FAIL: guard stripped, case (a) still refused"; exit 1; fi
    echo "SELFTEST ok: with the guard removed, case (a) is RED (exit $RC, no guard message)"
    exit 0
fi

fail=0
expect() { # expect <label> <refused|past>
    if [ "$2" = refused ]; then
        if refused; then echo "ok   $1: refused"; else echo "FAIL $1: expected refusal, got exit $RC"; fail=1; fi
    else
        if refused || [ "$RC" = 4 ]; then echo "FAIL $1: expected to get past the guard, got exit $RC"; fail=1
        else echo "ok   $1: got past the guard (exit $RC)"; fi
    fi
}
run "$SRC" "$W/Incursion-inc-pu6v" FOO=1;                    expect "(a) Incursion-inc-pu6v, no flag" refused
run "$SRC" "$W/Incursion-inc-pu6v" INCURSION_PLAY_BUILD=1;   expect "(b) Incursion-inc-pu6v, INCURSION_PLAY_BUILD=1" past
run "$SRC" "$W/Incursion-inc-pu6v.5" FOO=1;                  expect "(c) Incursion-inc-pu6v.5" past
run "$SRC" "$W/Incursion-other" FOO=1;                       expect "(d) Incursion-other" past
# (e) the script is copied into the target through the symlink and run from it.
cp -f "$SRC" "$W/link-elsewhere/build_macos.sh" || exit 2
LOG="$(cd "$W/link-elsewhere" && env -u INCURSION_PLAY_BUILD -u INCURSION_FAST_PROBE BACKEND=posix OUT="$W/private-out" EXTRA_CXXFLAGS=-DPLAY_BUILD_GUARD_CHECK bash ./build_macos.sh 2>&1 < /dev/null)"; RC=$?
expect "(e) symlink to Incursion-inc-pu6v" refused
[ "$fail" = 0 ] && { echo "PASS"; exit 0; }
exit 1
