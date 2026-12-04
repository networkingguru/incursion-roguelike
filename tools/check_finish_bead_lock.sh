#!/bin/bash
# gate: cheap
# gate-serial: races wall-clock landing-lock deadlines (sleep 2/3 s windows); CPU load could flip them
#
# Does the per-base-branch landing lock in tools/finish_bead.sh actually
# serialise two landings, clear a stale lock, spare a different base branch,
# and release on a signal? inc-1npn.
#
#   tools/check_finish_bead_lock.sh      (0 pass, 1 fail, 2 could not measure)
#
# A gate nobody has watched bite is a gate trusted on its comments. The lock's
# whole value is the case a human cannot stage by hand: two landings reaching
# the SAME base branch at once, each about to merge into a base the other is
# still changing. So this builds a throwaway repo -- nothing outside its own
# mktemp dir is touched, no real bead, no real branch -- and drives the copied
# script through five cases: serialisation, stale clear, per-branch isolation,
# interrupt release, and a live holder that has not written `started` yet.
# Cases 7-9 (inc-7sx7t) check the first-come, first-served queue: landings that
# start waiting in the order A, B, C take the lock in that order; a kill -9 of
# the head waiter, or of the holder, does not stall or reorder those behind it.
# Case 3 also plants a ticket on a different base to show the queue is per base.
# Cases 10-12 (inc-7sx7t) check the hung-landing guard (tools/slow_check_watch.py
# --hung-landing, started by acquire_lock): a landing that runs past 2x a faked
# predicted time writes exactly one ALERT with a sample and still finishes with
# its own exit code; one within 2x, or with no predicted time, writes nothing.
# Cases 7-12 run side by side, each in its own scratch repo, to keep the wall time.
# Cases 7-9 run the one-bead-at-a-time path (INCURSION_FINISH_BATCH=0): the queue
# and lock code they measure is the same code the batch path and its fallback use.
# Cases 13-18 (inc-knbz5) check the batched landing, with a stand-in for
# tools/nightly_verify.sh that logs every call (where it ran, which beads were in the
# tree, whether it reused a pass record):
#   13  three beads queued behind a planted lock land after ONE batch gate.
#   14  one bead's batch gate reuses the pass record its own gate left.
#   15  a red batch lands each bead alone in ticket order; only the bad bead stops.
#   16  a bead that conflicts with an earlier batch bead drops out; the rest land.
#   17  a bead that fails its own gate before the queue never takes a ticket.
#   18  a leader killed mid-gate strands nobody: the next head leads a new batch.
#   19  the batch tree is a persistent Incursion-batch-<base> worktree; a second batch
#       reuses it and finds no pass record an earlier batch left.
#
#   tools/check_finish_bead_lock.sh --prove-red   (0 when all four mutations go red)
#
# --prove-red runs four mutations. (1) The head test takes the HIGHEST live ticket,
# not the lowest, on the copied script: cases 7-9 must fail. (2) SLOW_WATCH_MUTATE=
# invert-threshold breaks the 2x comparison: case 10 must fail. (3) Batching is
# switched off in the copied script: cases 13 and 14 must fail. (4) The batch tree
# is put outside every Incursion folder: case 19 must fail.
#
# fact: landing order -- each landing's gate appends its bead to a file, and a landing waits on a ticket held by its predecessor (wait_ticket), not on a sleep
# fact: when a landing holds its place -- wait_ticket polls for its ticket file with a deadline
# fact: when a landing prints its queue position -- wait_line polls the landing's output file with a deadline, not an immediate grep
# fact: the holder is released -- the check creates a go file; INCURSION_FINISH_GATE waits on it with a 60 s cap
# fact: poll interval -- INCURSION_FINISH_LOCK_POLL=0.3
# fact: machine load -- INCURSION_LOAD_GUARD_OFF=1, and gate: cheap, gate-serial
# fact: the gate's predicted time (cases 10-12) -- INCURSION_LANDING_PREDICTED_S, a test-only fake: 1 s, 4 s, unset; the real gate status file is never read (scratch logs/gate-status is empty)
# fact: how long a guarded landing runs (cases 10-12) -- INCURSION_FINISH_GATE is a fixed sleep (5 s, 1 s, 2 s) against a 2 s, 8 s, none limit
# fact: the load named in the alert -- INCURSION_LOAD_GUARD_FAKE_LOAD=7.25
# fact: the alert file and sample directory -- INCURSION_FAST_ALERT_FILE in the case's own mktemp dir
# fact: the sample's content -- only that it exists and is not empty, never matched
# fact: the real bead database and repository -- a scratch repo and a fake bd under mktemp (build_repo)
# fact: which beads share a batch (cases 13-18) -- the check plants a live lock, starts each landing only after the previous one holds its ticket (wait_ticket), then removes the lock
# fact: what the gate sees (cases 13-18) -- a fake tools/nightly_verify.sh committed in the scratch repo; it logs where it ran and which bead files the tree holds
# fact: a red batch (case 15) -- two beads add pair-a.txt and pair-b.txt, which the fake gate calls red only together; neither is red alone
# fact: a conflicting bead (case 16) -- two beads add shared.txt with different content
# fact: a bead red before the queue (case 17) -- the bead adds RED.txt, which the fake gate calls red
# fact: where the batch gate runs (case 19) -- the fake gate appends its working directory to $FAKE_GATE_LOG.env; the scratch repo fixes the parent folder and the base (master)
# fact: a pass record left by an earlier batch (case 19) -- the check plants STALE in the batch tree's logs/nightly-verify-base.txt before the second landing
# fact: where a leader dies (case 18) -- the fake gate waits on a hold file inside the batch gate; the check kills the leader there
#
# It is `gate: cheap` so the gate runs it automatically, which means it MUST
# finish fast and MUST NOT hang. INCURSION_FINISH_GATE below substitutes a
# sleep or `true` for the real gate, INCURSION_FINISH_LOCK_POLL=0.3 keeps the
# wait loop snappy, and every wait has a deadline; a bug that would hang the
# gate fails the case instead.
set -uo pipefail

# A scratch repository answers to nothing the person running this has configured.
unset INCURSION_FINISH_GATE INCURSION_BASE_BRANCH INCURSION_FINISH_LOCK_POLL \
      NIGHTLY_VERIFY_STATE NIGHTLY_CHECK_DIR NIGHTLY_BASE_REF \
      INCURSION_LANDING_PREDICTED_S INCURSION_FAST_ALERT_FILE SLOW_WATCH_MUTATE \
      INCURSION_GATE_STATUS_DIR INCURSION_CHECK_TIMING_LOG INCURSION_FINISH_BATCH \
      FAKE_GATE_LOG FAKE_GATE_HOLD FAKE_GATE_ON

# A fixture landing tests the lock and merge, not machine load (inc-rwha).
export INCURSION_LOAD_GUARD_OFF=1

PROVE_RED=0
MUTATE=0
case "${1:-}" in
    --prove-red) PROVE_RED=1; MUTATE=1 ;;
    "") ;;
    *) echo "usage: $0 [--prove-red]" >&2; exit 2 ;;
esac

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SCRIPT="$ROOT/tools/finish_bead.sh"
DOCS_ONLY="$ROOT/tools/docs_only_change.sh"

FAIL=0
ok()  { echo "PASS: $1"; }
bad() { echo "FAIL: $1"; FAIL=1; }

TMP=""
CHILD_PIDS=()
cleanup() {
    local p
    for p in "${CHILD_PIDS[@]:-}"; do
        [ -n "$p" ] && kill "$p" 2>/dev/null
    done
    [ -n "$TMP" ] && rm -rf "$TMP"
}
trap cleanup EXIT

# A stand-in for tools/nightly_verify.sh (inc-knbz5). One log line per call:
# `full|reuse bead|batch <bead files in the tree>`. A green run leaves a pass record
# (its tree); a --landing --reuse-pass run that finds its own tree in the record logs
# `reuse` and does nothing, as the real gate does. RED.txt, or pair-a.txt together with
# pair-b.txt, makes a full run red. A batch-tree full run waits while $FAKE_GATE_HOLD exists.
write_fake_gate() { # write_fake_gate <path>
    cat >"$1" <<'FAKEGATE' || return 1
#!/bin/bash
tree="$(git rev-parse 'HEAD^{tree}')"
case "$(basename "$PWD")" in Incursion-batch-*|.finish-bead-batch-*) where=batch ;; *) where=bead ;; esac
if [ "$where" = batch ]; then
    printf 'cwd %s\nbase %s\n' "$PWD" "$(cat logs/nightly-verify-base.txt 2>/dev/null || echo none)" >>"$FAKE_GATE_LOG.env"
fi
files="$(ls | grep '^inc-.*\.txt$' | tr '\n' ' ' | sed 's/ $//')"
if [ "$*" = "--landing --reuse-pass" ] && [ "$(cat logs/nightly-verify-pass.txt 2>/dev/null)" = "$tree" ]; then
    echo "reuse $where $files" >>"$FAKE_GATE_LOG"
    exit 0
fi
echo "full $where $files" >>"$FAKE_GATE_LOG"
if [ "$where" = batch ] && [ -n "${FAKE_GATE_HOLD:-}" ]; then
    i=0
    while [ -e "$FAKE_GATE_HOLD" ] && [ "$i" -lt 300 ]; do sleep 0.2; i=$((i + 1)); done
fi
[ -e RED.txt ] && exit 1
[ -e pair-a.txt ] && [ -e pair-b.txt ] && exit 1
mkdir -p logs && printf '%s' "$tree" >logs/nightly-verify-pass.txt
exit 0
FAKEGATE
    chmod +x "$1"
}

# The scratch repo. Modeled on selftest_merge_repo in finish_bead.sh: the main
# worktree is the shared checkout (so SHARED resolves inside the scratch repo,
# not the real one), master is checked out at master-checkout so the merge lands
# there, and each bead gets its own worktree with one commit adding a file.
build_repo() { # build_repo <bead>... ; prints the scratch root
    local tmp bead
    tmp="$(mktemp -d "${TMPDIR:-/tmp}/finish-bead-lock-check.XXXXXX")" || return 1
    mkdir -p "$tmp/work/Incursion/tools" "$tmp/work/Incursion/src" || return 1

    git -C "$tmp/work/Incursion" init -q -b trunk || return 1
    git -C "$tmp/work/Incursion" config user.email test@example.invalid || return 1
    git -C "$tmp/work/Incursion" config user.name "finish_bead lock check" || return 1
    git -C "$tmp/work/Incursion" config merge.landed.driver true || return 1
    git -C "$tmp/work/Incursion" config merge.landed-ledger.driver true || return 1
    echo base >"$tmp/work/Incursion/base.txt" || return 1
    echo "base docs" >"$tmp/work/Incursion/DOCS.md" || return 1
    git -C "$tmp/work/Incursion" add base.txt DOCS.md || return 1
    git -C "$tmp/work/Incursion" commit -q -m initial || return 1
    git -C "$tmp/work/Incursion" branch master trunk || return 1

    cp "$SCRIPT" "$tmp/work/Incursion/tools/finish_bead.sh" || return 1
    cp "$DOCS_ONLY" "$tmp/work/Incursion/tools/docs_only_change.sh" || return 1
    if [ "$MUTATE" -eq 1 ]; then
        # The head test takes the highest live ticket. The copy MUST change.
        sed -i '' 's/sort # queue-order/sort -r # queue-order/' \
            "$tmp/work/Incursion/tools/finish_bead.sh" || return 1
        cmp -s "$SCRIPT" "$tmp/work/Incursion/tools/finish_bead.sh" && return 1
    elif [ "$MUTATE" -eq 3 ]; then
        # The batch tree is back outside every Incursion folder (it was in TMPDIR).
        sed -i '' 's|^    BATCH_TREE="$WORKTREE_PARENT/${WORKTREE_PREFIX}batch-${BASE_BRANCH//\\//-}"$|    BATCH_TREE="$WORKTREE_PARENT/.finish-bead-batch-$$"|' \
            "$tmp/work/Incursion/tools/finish_bead.sh" || return 1
        cmp -s "$SCRIPT" "$tmp/work/Incursion/tools/finish_bead.sh" && return 1
    elif [ "$MUTATE" -eq 2 ]; then
        # Batching is off: every bead lands alone, the gate under the lock.
        sed -i '' 's/^BATCHING="${INCURSION_FINISH_BATCH:-1}"$/BATCHING=0/' \
            "$tmp/work/Incursion/tools/finish_bead.sh" || return 1
        cmp -s "$SCRIPT" "$tmp/work/Incursion/tools/finish_bead.sh" && return 1
    fi
    # STEP 2b runs check_bead_evidence.py, which runs bd show. The fake bd
    # gives every bead one acceptance criterion and never reaches the real
    # bead database (inc-v4xe). Each bead branch carries the AC1 evidence
    # commit its criterion needs; with none, the landing refuses (inc-ut6bb).
    cp "$ROOT/tools/slow_check_watch.py" \
        "$tmp/work/Incursion/tools/slow_check_watch.py" || return 1
    cp "$ROOT/tools/check_bead_evidence.py" \
        "$tmp/work/Incursion/tools/check_bead_evidence.py" || return 1
    mkdir -p "$tmp/bin" || return 1
    cat >"$tmp/bin/bd" <<'FAKE' || return 1
#!/bin/sh
if [ "$1" = show ] && [ "$3" = --json ]; then
    printf '[{"id":"%s","status":"open","description":"## Acceptance Criteria\\n- the scratch bead lands\\n","notes":""}]\n' "$2"
    exit 0
fi
echo "unknown bead" >&2
exit 1
FAKE
    chmod +x "$tmp/bin/bd" || return 1

    if [ "${FAKE_GATE_ON:-0}" -eq 1 ]; then
        # The default gate is tools/nightly_verify.sh, run in a worktree or on the
        # batch tree, so a stand-in must be in the tree master holds.
        write_fake_gate "$tmp/work/Incursion/tools/nightly_verify.sh" || return 1
        printf 'logs/\n' >>"$tmp/work/Incursion/.git/info/exclude" || return 1
        git -C "$tmp/work/Incursion" add -f tools/nightly_verify.sh || return 1
        git -C "$tmp/work/Incursion" commit -q -m "fake gate" || return 1
        git -C "$tmp/work/Incursion" branch -f master trunk || return 1
    fi

    for bead in "$@"; do
        git -C "$tmp/work/Incursion" worktree add -q -b "$bead" \
            "$tmp/work/Incursion-$bead" master || return 1
        echo "$bead" >"$tmp/work/Incursion-$bead/$bead.txt" || return 1
        git -C "$tmp/work/Incursion-$bead" add "$bead.txt" || return 1
        git -C "$tmp/work/Incursion-$bead" commit -q -m "$bead work" || return 1
        git -C "$tmp/work/Incursion-$bead" commit -q --allow-empty \
            -m "evidence ($bead)" -m "AC1: observed the scratch bead work" || return 1
    done

    git -C "$tmp/work/Incursion" worktree add -q \
        "$tmp/work/master-checkout" master || return 1

    printf '%s\n' "$tmp"
}

# wait_for_lock <lockdir> <seconds>; 0 when it appears, 1 on timeout.
wait_for_lock() {
    local lock="$1" deadline=$(( $(date +%s) + $2 ))
    while [ "$(date +%s)" -lt "$deadline" ]; do
        [ -d "$lock" ] && return 0
        sleep 0.2
    done
    return 1
}

# wait_pid <pid> <seconds>; 0 when it exits (WAIT_RC holds its status), 1 on
# timeout. The landing destroys its own branch on success, so callers must ask
# about a commit SHA captured before the run, never the branch name.
WAIT_RC=0
wait_pid() {
    local pid="$1" deadline=$(( $(date +%s) + $2 ))
    while [ "$(date +%s)" -lt "$deadline" ]; do
        if ! kill -0 "$pid" 2>/dev/null; then
            wait "$pid"; WAIT_RC=$?
            return 0
        fi
        # A killed pid can linger as a zombie until waited on; kill -0 still
        # succeeds. `kill -0` plus a wait is the portable-enough pair here.
        sleep 0.2
    done
    return 1
}

# Is commit <sha> an ancestor of master in the scratch repo at $1?
is_ancestor() { # is_ancestor <repo> <sha>
    git -C "$1/work/Incursion" merge-base --is-ancestor "$2" master
}

bead_sha() { # bead_sha <repo> <bead>
    git -C "$1/work/Incursion" rev-parse "$2"
}

# ---------------------------------------------------------------------------
# Case 1: serialisation. Two landings onto master; the second must wait for the
# first, not race it.
# ---------------------------------------------------------------------------
case_serialisation() {
    local tmp outa outb pida pidb sha_a sha_b lock
    tmp="$(build_repo inc-lcka inc-lckb)" || { bad "case 1: could not build the repo"; return 2; }
    lock="$tmp/work/Incursion/.git/finish-bead-locks/master.lock"
    local copy="$tmp/work/Incursion/tools/finish_bead.sh"
    sha_a="$(bead_sha "$tmp" inc-lcka)" || { bad "case 1: no inc-lcka commit"; rm -rf "$tmp"; return 2; }
    sha_b="$(bead_sha "$tmp" inc-lckb)" || { bad "case 1: no inc-lckb commit"; rm -rf "$tmp"; return 2; }

    # inc-knbz5: a landing now runs its pre-queue steps (about two seconds) before it
    # reaches the queue, and a named gate runs under the lock, so the holder's gate is
    # longer and the waiting line is awaited, not read at an instant.
    PATH="$tmp/bin:$PATH" INCURSION_FINISH_GATE="sleep 7" INCURSION_FINISH_LOCK_POLL=0.3 \
        "$copy" inc-lcka >"$tmp/a.out" 2>&1 &
    pida=$!
    CHILD_PIDS+=("$pida")

    if ! wait_for_lock "$lock" 10; then
        bad "case 1: inc-lcka never took the lock (could not measure)"; rm -rf "$tmp"; return 2
    fi

    PATH="$tmp/bin:$PATH" INCURSION_FINISH_GATE="true" INCURSION_FINISH_LOCK_POLL=0.3 \
        "$copy" inc-lckb >"$tmp/b.out" 2>&1 &
    pidb=$!
    CHILD_PIDS+=("$pidb")

    sleep 1
    if is_ancestor "$tmp" "$sha_b"; then
        bad "case 1: inc-lckb was already merged while inc-lcka held the lock"
    else
        ok "case 1: inc-lckb had not merged 1 s in"
    fi
    if wait_line "$tmp/b.out" "inc-lcka is landing on master" 15; then
        ok "case 1: inc-lckb printed the waiting line naming inc-lcka"
    else
        bad "case 1: inc-lckb never named inc-lcka as the holder"
    fi

    if ! wait_pid "$pida" 30; then bad "case 1: inc-lcka did not finish"
    else [ "$WAIT_RC" -eq 0 ] || bad "case 1: inc-lcka exited $WAIT_RC, wanted 0"; fi
    if ! wait_pid "$pidb" 30; then bad "case 1: inc-lckb did not finish"
    else [ "$WAIT_RC" -eq 0 ] || bad "case 1: inc-lckb exited $WAIT_RC, wanted 0"; fi
    is_ancestor "$tmp" "$sha_a" && ok "case 1: inc-lcka is an ancestor of master" \
        || bad "case 1: inc-lcka is not an ancestor of master"
    is_ancestor "$tmp" "$sha_b" && ok "case 1: inc-lckb is an ancestor of master" \
        || bad "case 1: inc-lckb is not an ancestor of master"
    [ -d "$lock" ] && bad "case 1: the lock dir survived both landings" \
        || ok "case 1: the lock dir is gone"

    outa="$(cat "$tmp/a.out")"; outb="$(cat "$tmp/b.out")"
    # Kept for debugging a failure only if one of the above already failed.
    if [ "$FAIL" -ne 0 ]; then
        echo "---- inc-lcka output ----"; echo "$outa"
        echo "---- inc-lckb output ----"; echo "$outb"
    fi
    rm -rf "$tmp"
    return 0
}

# ---------------------------------------------------------------------------
# Case 2: a stale lock -- holder pid gone -- must be cleared, and the landing
# must go through.
# ---------------------------------------------------------------------------
case_stale() {
    local tmp lock sha status deadpid
    tmp="$(build_repo inc-lckc)" || { bad "case 2: could not build the repo"; return 2; }
    lock="$tmp/work/Incursion/.git/finish-bead-locks/master.lock"
    local copy="$tmp/work/Incursion/tools/finish_bead.sh"
    sha="$(bead_sha "$tmp" inc-lckc)" || { bad "case 2: no inc-lckc commit"; rm -rf "$tmp"; return 2; }

    sh -c 'sleep 0' &
    deadpid=$!
    wait "$deadpid"
    if kill -0 "$deadpid" 2>/dev/null; then
        bad "case 2: could not produce a dead pid (could not measure)"
        rm -rf "$tmp"; return 2
    fi

    mkdir -p "$lock"
    printf '%s\n' "$deadpid" >"$lock/pid"
    printf '%s\n' "inc-dead" >"$lock/bead"
    printf '%s\n' "stale" >"$lock/started"

    PATH="$tmp/bin:$PATH" INCURSION_FINISH_GATE="true" INCURSION_FINISH_LOCK_POLL=0.3 \
        "$copy" inc-lckc >"$tmp/c.out" 2>&1 &
    local pid=$!
    CHILD_PIDS+=("$pid")
    if wait_pid "$pid" 10; then
        status=$WAIT_RC
    else
        kill "$pid" 2>/dev/null
        bad "case 2: inc-lckc did not finish within 10 s"
        rm -rf "$tmp"; return 1
    fi
    [ "$status" -eq 0 ] || bad "case 2: inc-lckc exited $status, wanted 0"
    if grep -q "clearing a stale landing lock on master left by inc-dead" "$tmp/c.out"; then
        ok "case 2: named the stale holder inc-dead"
    else
        bad "case 2: did not print the stale-clearing line naming inc-dead"
    fi
    is_ancestor "$tmp" "$sha" && ok "case 2: inc-lckc is an ancestor of master" \
        || bad "case 2: inc-lckc is not an ancestor of master"
    [ -d "$lock" ] && bad "case 2: the stale lock dir survived" \
        || ok "case 2: the lock dir is gone"
    rm -rf "$tmp"
    return 0
}

# ---------------------------------------------------------------------------
# Case 3: a lock on a DIFFERENT base branch must not block a master landing,
# and must not even draw a waiting line.
# ---------------------------------------------------------------------------
case_per_branch() {
    local tmp other sha status
    tmp="$(build_repo inc-lckd)" || { bad "case 3: could not build the repo"; return 2; }
    other="$tmp/work/Incursion/.git/finish-bead-locks/other-branch.lock"
    local other_q="$tmp/work/Incursion/.git/finish-bead-locks/other-branch.queue"
    local copy="$tmp/work/Incursion/tools/finish_bead.sh"
    sha="$(bead_sha "$tmp" inc-lckd)" || { bad "case 3: no inc-lckd commit"; rm -rf "$tmp"; return 2; }

    mkdir -p "$other"
    printf '%s\n' "$$" >"$other/pid"
    printf '%s\n' "check_finish_bead_lock" >"$other/bead"
    ps -o lstart= -p "$$" >"$other/started" 2>/dev/null || printf 'live\n' >"$other/started"

    # A live waiter's ticket on the other base must not delay a master landing.
    mkdir -p "$other_q/0000000001"
    printf '%s\n' "$$" >"$other_q/0000000001/pid"
    printf '%s\n' "check_finish_bead_lock" >"$other_q/0000000001/bead"
    ps -o lstart= -p "$$" >"$other_q/0000000001/started" 2>/dev/null || printf 'live\n' >"$other_q/0000000001/started"

    PATH="$tmp/bin:$PATH" INCURSION_FINISH_GATE="true" INCURSION_FINISH_LOCK_POLL=0.3 \
        "$copy" inc-lckd >"$tmp/d.out" 2>&1 &
    local pid=$!
    CHILD_PIDS+=("$pid")
    if wait_pid "$pid" 10; then
        status=$WAIT_RC
    else
        kill "$pid" 2>/dev/null
        bad "case 3: inc-lckd did not finish within 10 s"
        rm -rf "$tmp"; return 1
    fi
    [ "$status" -eq 0 ] || bad "case 3: inc-lckd exited $status, wanted 0"
    if grep -q "is landing on master" "$tmp/d.out"; then
        bad "case 3: inc-lckd waited on the other-branch lock"
    else
        ok "case 3: no waiting line on a different base branch"
    fi
    is_ancestor "$tmp" "$sha" && ok "case 3: inc-lckd is an ancestor of master" \
        || bad "case 3: inc-lckd is not an ancestor of master"
    [ -d "$other" ] && ok "case 3: the other-branch lock is still there" \
        || bad "case 3: the other-branch lock was removed"
    if grep -q "waiting on master" "$tmp/d.out"; then
        bad "case 3: inc-lckd queued behind a ticket on the other base"
    else
        ok "case 3: no queue wait behind a ticket on a different base"
    fi
    [ -d "$other_q/0000000001" ] && ok "case 3: the other-branch ticket is still there" \
        || bad "case 3: the other-branch ticket was removed"
    rm -rf "$tmp"
    return 0
}

# ---------------------------------------------------------------------------
# Case 4: a landing killed mid-gate must release its lock, and leave master
# untouched.
# ---------------------------------------------------------------------------
case_interrupt() {
    local tmp lock sha pid status
    tmp="$(build_repo inc-lcke)" || { bad "case 4: could not build the repo"; return 2; }
    lock="$tmp/work/Incursion/.git/finish-bead-locks/master.lock"
    local copy="$tmp/work/Incursion/tools/finish_bead.sh"
    sha="$(bead_sha "$tmp" inc-lcke)" || { bad "case 4: no inc-lcke commit"; rm -rf "$tmp"; return 2; }

    PATH="$tmp/bin:$PATH" INCURSION_FINISH_GATE="sleep 2" INCURSION_FINISH_LOCK_POLL=0.3 \
        "$copy" inc-lcke >"$tmp/e.out" 2>&1 &
    pid=$!
    CHILD_PIDS+=("$pid")

    if ! wait_for_lock "$lock" 10; then
        kill "$pid" 2>/dev/null
        bad "case 4: inc-lcke never took the lock (could not measure)"
        rm -rf "$tmp"; return 2
    fi
    kill -TERM "$pid" 2>/dev/null
    if ! wait_pid "$pid" 15; then
        kill -KILL "$pid" 2>/dev/null
        bad "case 4: inc-lcke survived SIGTERM"
        rm -rf "$tmp"; return 1
    fi
    status=$WAIT_RC
    [ "$status" -ne 0 ] && ok "case 4: inc-lcke exited non-zero ($status) on SIGTERM" \
        || bad "case 4: inc-lcke exited 0 despite SIGTERM"
    [ -d "$lock" ] && bad "case 4: the lock dir survived the interrupt" \
        || ok "case 4: the lock dir is gone after SIGTERM"
    is_ancestor "$tmp" "$sha" && bad "case 4: inc-lcke reached master despite SIGTERM" \
        || ok "case 4: inc-lcke did not reach master"
    rm -rf "$tmp"
    return 0
}

# ---------------------------------------------------------------------------
# Case 5: a lock whose holder is LIVE but has not yet written `started` -- the
# window between acquire_lock's pid write and its started write -- must NOT be
# judged dead. A waiter used to compare lstart against "" (unequal for any live
# pid), clear a fresh lock, and let two landings run at once. inc-1npn.
#
# The planted lock holds the check's OWN pid, so kill -0 says it is alive;
# `started` is absent, so only the age rule can save it. The dir is fresh, so
# the live holder must be honoured: the landing waits. Removing the dir then
# lets the landing finish.
# ---------------------------------------------------------------------------
case_live_no_started() {
    local tmp lock sha pid status
    tmp="$(build_repo inc-lckf)" || { bad "case 5: could not build the repo"; return 2; }
    lock="$tmp/work/Incursion/.git/finish-bead-locks/master.lock"
    local copy="$tmp/work/Incursion/tools/finish_bead.sh"
    sha="$(bead_sha "$tmp" inc-lckf)" || { bad "case 5: no inc-lckf commit"; rm -rf "$tmp"; return 2; }

    # A fresh lock held by a live pid, mid-write: pid and bead present, started
    # absent. $$ is this check's pid and is certainly alive.
    mkdir -p "$lock"
    printf '%s\n' "$$" >"$lock/pid"
    printf '%s\n' "inc-midwrite" >"$lock/bead"

    PATH="$tmp/bin:$PATH" INCURSION_FINISH_GATE="true" INCURSION_FINISH_LOCK_POLL=0.3 \
        "$copy" inc-lckf >"$tmp/f.out" 2>&1 &
    pid=$!
    CHILD_PIDS+=("$pid")

    sleep 1.5
    if is_ancestor "$tmp" "$sha"; then
        bad "case 5: inc-lckf merged while a live holder had not written started"
    else
        ok "case 5: inc-lckf had not merged 1.5 s in"
    fi
    if grep -q "inc-midwrite is landing on master" "$tmp/f.out"; then
        ok "case 5: inc-lckf printed the waiting line naming inc-midwrite"
    else
        bad "case 5: inc-lckf never named inc-midwrite as the holder"
    fi

    # The live holder is gone now; the landing must proceed.
    rm -rf "$lock"
    if wait_pid "$pid" 10; then
        status=$WAIT_RC
        [ "$status" -eq 0 ] || bad "case 5: inc-lckf exited $status, wanted 0"
    else
        kill "$pid" 2>/dev/null
        bad "case 5: inc-lckf did not finish within 10 s of the lock being removed"
        rm -rf "$tmp"; return 1
    fi
    is_ancestor "$tmp" "$sha" && ok "case 5: inc-lckf is an ancestor of master" \
        || bad "case 5: inc-lckf is not an ancestor of master"

    if [ "$FAIL" -ne 0 ]; then
        echo "---- inc-lckf output ----"; cat "$tmp/f.out"
    fi
    rm -rf "$tmp"
    return 0
}

# ---------------------------------------------------------------------------
# Case 6: a landing killed INSIDE acquire_lock's critical section -- between
# mkdir taking the lock dir and LOCK_HELD=1 -- must still release the lock and
# leave master untouched. A SIGTERM landing in that window used to exit with the
# lock dir left behind, so the next landing waited on a corpse. `ps` is stubbed
# to sleep, stretching the window wide enough to hit reliably. inc-fdkz.
# ---------------------------------------------------------------------------
case_interrupt_in_window() {
    local tmp lock sha pid status
    tmp="$(build_repo inc-lckw)" || { bad "case 6: could not build the repo"; return 2; }
    lock="$tmp/work/Incursion/.git/finish-bead-locks/master.lock"
    local copy="$tmp/work/Incursion/tools/finish_bead.sh"
    sha="$(bead_sha "$tmp" inc-lckw)" || { bad "case 6: no inc-lckw commit"; rm -rf "$tmp"; return 2; }

    mkdir -p "$tmp/bin" || { bad "case 6: could not make the stub bin"; rm -rf "$tmp"; return 2; }
    printf '#!/bin/sh\nsleep 1.5\nexec /bin/ps "$@"\n' >"$tmp/bin/ps" || {
        bad "case 6: could not write the ps stub"; rm -rf "$tmp"; return 2; }
    chmod +x "$tmp/bin/ps" || { bad "case 6: could not chmod the ps stub"; rm -rf "$tmp"; return 2; }

    PATH="$tmp/bin:$PATH" INCURSION_FINISH_GATE="sleep 3" INCURSION_FINISH_LOCK_POLL=0.3 \
        "$copy" inc-lckw >"$tmp/w.out" 2>&1 &
    pid=$!
    CHILD_PIDS+=("$pid")

    if ! wait_for_lock "$lock" 10; then
        kill "$pid" 2>/dev/null
        bad "case 6: inc-lckw never took the lock (could not measure)"
        rm -rf "$tmp"; return 2
    fi
    # The child is inside its slow `ps`, i.e. inside the window.
    kill -TERM "$pid" 2>/dev/null
    if ! wait_pid "$pid" 15; then
        kill -KILL "$pid" 2>/dev/null
        bad "case 6: inc-lckw survived SIGTERM"
        rm -rf "$tmp"; return 1
    fi
    status=$WAIT_RC
    [ "$status" -ne 0 ] && ok "case 6: inc-lckw exited non-zero ($status) on SIGTERM" \
        || bad "case 6: inc-lckw exited 0 despite SIGTERM"
    [ -d "$lock" ] && bad "case 6: the lock dir survived the interrupt" \
        || ok "case 6: the lock dir is gone after SIGTERM"
    is_ancestor "$tmp" "$sha" && bad "case 6: inc-lckw reached master despite SIGTERM" \
        || ok "case 6: inc-lckw did not reach master"
    if [ "$FAIL" -ne 0 ]; then
        echo "---- inc-lckw output ----"; cat "$tmp/w.out"
    fi
    rm -rf "$tmp"
    return 0
}

# ---------------------------------------------------------------------------
# Cases 7-9: the landing queue. inc-7sx7t. Holder H holds the lock until the
# check creates a go file; A, B, C then start waiting in that order, each holding
# its ticket before the next starts. Every gate appends its bead to an order file.
#   order:      A, B, C take the lock in order A, B, C.
#   killhead:   kill -9 on A while it waits; B then C follow.
#   killholder: kill -9 on H; A takes the lock by stale recovery, then B, C.
# ---------------------------------------------------------------------------
wait_ticket() { # wait_ticket <queuedir> <bead> <seconds>
    local deadline=$(( $(date +%s) + $3 ))
    while [ "$(date +%s)" -lt "$deadline" ]; do
        grep -lx "$2" "$1"/*/bead >/dev/null 2>&1 && return 0
        sleep 0.2
    done
    return 1
}

wait_line() { # wait_line <file> <fixed-string> <seconds>
    local deadline=$(( $(date +%s) + $3 ))
    while [ "$(date +%s)" -lt "$deadline" ]; do
        grep -qF -- "$2" "$1" 2>/dev/null && return 0
        sleep 0.2
    done
    return 1
}

LPID=0
start_landing() { # start_landing <tmp> <bead> <gate>; sets LPID
    # inc-knbz5: cases 7-9 measure the queue and lock code on the one-bead-at-a-time path.
    # The batch path takes and keeps the same tickets and lock, but a leader runs one
    # gate for the whole batch, so a gate that logs "its bead" cannot count the order.
    PATH="$1/bin:$PATH" INCURSION_FINISH_GATE="$3" INCURSION_FINISH_LOCK_POLL=0.3 \
        INCURSION_FINISH_BATCH=0 \
        "$1/work/Incursion/tools/finish_bead.sh" "$2" >"$1/$2.out" 2>&1 &
    LPID=$!
    CHILD_PIDS+=("$LPID")
}

run_queue_case() { # run_queue_case <n> <order|killhead|killholder>
    local n="$1" mode="$2" tmp q lock order go want got p
    local pids=() holdpid apid
    tmp="$(build_repo inc-qlh inc-qla inc-qlb inc-qlc)" || { bad "case $n: could not build the repo"; return 2; }
    q="$tmp/work/Incursion/.git/finish-bead-locks/master.queue"
    lock="$tmp/work/Incursion/.git/finish-bead-locks/master.lock"
    order="$tmp/order"; go="$tmp/go"
    : >"$order"

    start_landing "$tmp" inc-qlh "echo inc-qlh >>$order; i=0; while [ ! -f $go ] && [ \$i -lt 300 ]; do sleep 0.2; i=\$((i+1)); done"
    holdpid=$LPID
    if ! wait_for_lock "$lock" 15; then
        bad "case $n: inc-qlh never took the lock (could not measure)"
        touch "$go"; rm -rf "$tmp"; return 2
    fi
    local dl=$(( $(date +%s) + 30 ))
    while [ ! -s "$order" ] && [ "$(date +%s)" -lt "$dl" ]; do sleep 0.2; done
    if [ ! -s "$order" ]; then
        bad "case $n: inc-qlh never reached its gate (could not measure)"
        touch "$go"; rm -rf "$tmp"; return 2
    fi

    start_landing "$tmp" inc-qla "echo inc-qla >>$order"; apid=$LPID; pids+=("$apid")
    wait_ticket "$q" inc-qla 15 || { bad "case $n: inc-qla took no ticket"; touch "$go"; rm -rf "$tmp"; return 2; }
    start_landing "$tmp" inc-qlb "echo inc-qlb >>$order"; pids+=("$LPID")
    wait_ticket "$q" inc-qlb 15 || { bad "case $n: inc-qlb took no ticket"; touch "$go"; rm -rf "$tmp"; return 2; }
    start_landing "$tmp" inc-qlc "echo inc-qlc >>$order"; pids+=("$LPID")
    wait_ticket "$q" inc-qlc 15 || { bad "case $n: inc-qlc took no ticket"; touch "$go"; rm -rf "$tmp"; return 2; }

    case "$mode" in
        order)
            want="inc-qlh inc-qla inc-qlb inc-qlc"
            wait_line "$tmp/inc-qla.out" "position 1, behind inc-qlh" 15 \
                && ok "case $n: inc-qla is position 1 behind inc-qlh" \
                || bad "case $n: inc-qla did not report position 1 behind inc-qlh"
            wait_line "$tmp/inc-qlb.out" "position 2, behind inc-qla" 15 \
                && ok "case $n: inc-qlb is position 2 behind inc-qla" \
                || bad "case $n: inc-qlb did not report position 2 behind inc-qla"
            wait_line "$tmp/inc-qlc.out" "position 3, behind inc-qlb" 15 \
                && ok "case $n: inc-qlc is position 3 behind inc-qlb" \
                || bad "case $n: inc-qlc did not report position 3 behind inc-qlb"
            touch "$go" ;;
        killhead)
            want="inc-qlh inc-qlb inc-qlc"
            kill -KILL "$apid" 2>/dev/null; wait "$apid" 2>/dev/null
            pids=("${pids[@]:1}")
            touch "$go" ;;
        killholder)
            want="inc-qlh inc-qla inc-qlb inc-qlc"
            kill -KILL "$holdpid" 2>/dev/null; wait "$holdpid" 2>/dev/null
            holdpid=0
            touch "$go" ;;
    esac

    for p in "${pids[@]}"; do
        if wait_pid "$p" 60; then
            [ "$WAIT_RC" -eq 0 ] || bad "case $n: a landing exited $WAIT_RC, wanted 0"
        else
            kill "$p" 2>/dev/null
            bad "case $n: a landing did not finish within 60 s"
        fi
    done
    [ "$holdpid" -ne 0 ] && { wait_pid "$holdpid" 30 || bad "case $n: inc-qlh did not finish"; }

    got="$(tr '\n' ' ' <"$order" | sed 's/ $//')"
    [ "$got" = "$want" ] && ok "case $n ($mode): landings took the lock in order: $got" \
        || bad "case $n ($mode): lock order was '$got', wanted '$want'"
    [ -z "$(ls "$q" 2>/dev/null)" ] && ok "case $n ($mode): no ticket is left" \
        || bad "case $n ($mode): tickets left in the queue: $(ls "$q" | tr '\n' ' ')"
    [ -d "$lock" ] && bad "case $n ($mode): the lock dir survived" \
        || ok "case $n ($mode): the lock dir is gone"
    if [ "$FAIL" -ne 0 ]; then
        for p in inc-qlh inc-qla inc-qlb inc-qlc; do
            echo "---- $p output ----"; cat "$tmp/$p.out"
        done
    fi
    rm -rf "$tmp"
    return 0
}

case_queue_order()      { run_queue_case 7 order; }
case_queue_killhead()   { run_queue_case 8 killhead; }
case_queue_killholder() { run_queue_case 9 killholder; }

# ---------------------------------------------------------------------------
# Cases 10-12: the hung-landing guard. inc-7sx7t. Three landings run side by
# side, each with its own scratch repo and alert file:
#   10: gate sleeps 5 s, predicted 1 s -> one ALERT after 2 s, with a sample.
#   11: gate sleeps 1 s, predicted 4 s -> within 2x: no ALERT, no sample.
#   12: gate sleeps 2 s, no predicted time -> no ALERT, no sample.
# The landing's exit code and merge must not change in any of them.
# ---------------------------------------------------------------------------
start_guarded() { # start_guarded <tmp> <bead> <gate> <predicted|-> ; sets LPID
    local pred=()
    [ "$4" != "-" ] && pred=(INCURSION_LANDING_PREDICTED_S="$4")
    env PATH="$1/bin:$PATH" INCURSION_FINISH_GATE="$3" INCURSION_FINISH_LOCK_POLL=0.3 \
        INCURSION_FAST_ALERT_FILE="$1/alert/fast-alert.log" INCURSION_LOAD_GUARD_FAKE_LOAD=7.25 \
        ${pred[@]+"${pred[@]}"} \
        "$1/work/Incursion/tools/finish_bead.sh" "$2" >"$1/$2.out" 2>&1 &
    LPID=$!
    CHILD_PIDS+=("$LPID")
}

case_hung_guard() {
    local ta tb tc pa pb pc sha_a sha_b sha_c alert line n el pr sample dl
    ta="$(build_repo inc-hga)" || { bad "case 10: could not build the repo"; return 2; }
    tb="$(build_repo inc-hgb)" || { bad "case 11: could not build the repo"; return 2; }
    tc="$(build_repo inc-hgc)" || { bad "case 12: could not build the repo"; return 2; }
    sha_a="$(bead_sha "$ta" inc-hga)"; sha_b="$(bead_sha "$tb" inc-hgb)"; sha_c="$(bead_sha "$tc" inc-hgc)"
    start_guarded "$ta" inc-hga "sleep 5" 1; pa=$LPID
    start_guarded "$tb" inc-hgb "sleep 1" 4; pb=$LPID
    start_guarded "$tc" inc-hgc "sleep 2" -; pc=$LPID

    wait_pid "$pa" 60 && { [ "$WAIT_RC" -eq 0 ] && ok "case 10: the over-long landing still exited 0" \
        || bad "case 10: the over-long landing exited $WAIT_RC, wanted 0"; } || { kill "$pa" 2>/dev/null; bad "case 10: landing did not finish"; }
    wait_pid "$pb" 60 && { [ "$WAIT_RC" -eq 0 ] && ok "case 11: the landing within 2x exited 0" \
        || bad "case 11: the landing within 2x exited $WAIT_RC, wanted 0"; } || { kill "$pb" 2>/dev/null; bad "case 11: landing did not finish"; }
    wait_pid "$pc" 60 && { [ "$WAIT_RC" -eq 0 ] && ok "case 12: the landing with no prediction exited 0" \
        || bad "case 12: the landing with no prediction exited $WAIT_RC, wanted 0"; } || { kill "$pc" 2>/dev/null; bad "case 12: landing did not finish"; }
    is_ancestor "$ta" "$sha_a" && ok "case 10: the landing reached master" || bad "case 10: the landing did not reach master"
    is_ancestor "$tb" "$sha_b" && ok "case 11: the landing reached master" || bad "case 11: the landing did not reach master"
    is_ancestor "$tc" "$sha_c" && ok "case 12: the landing reached master" || bad "case 12: the landing did not reach master"

    # The sample may still be running when the landing is gone; wait for the line.
    alert="$ta/alert/fast-alert.log"
    dl=$(( $(date +%s) + 15 ))
    while ! grep -q '^ALERT hung-landing' "$alert" 2>/dev/null && [ "$(date +%s)" -lt "$dl" ]; do sleep 0.3; done
    sleep 1
    n="$(grep -c '^ALERT hung-landing' "$alert" 2>/dev/null)"
    [ "${n:-0}" = 1 ] && ok "case 10: exactly one ALERT hung-landing" || bad "case 10: want one ALERT, found ${n:-0}"
    line="$(grep '^ALERT hung-landing' "$alert" 2>/dev/null | head -1)"
    for pat in 'inc-hga on master:' 'predicted 1s' 'load 7.25' 'sample /'; do
        grep -q -- "$pat" <<<"$line" && ok "case 10: the alert names: $pat" || bad "case 10: the alert lacks: $pat"
    done
    el="$(sed -n 's/.* elapsed \([0-9]*\)s .*/\1/p' <<<"$line")"; pr="$(sed -n 's/.* predicted \([0-9]*\)s .*/\1/p' <<<"$line")"
    [ -n "$el" ] && [ -n "$pr" ] && [ "$el" -ge $((2 * pr)) ] && ok "case 10: the alert came at or after 2x predicted (${el}s >= 2 x ${pr}s)" \
        || bad "case 10: the alert came before 2x predicted (elapsed '${el}', predicted '${pr}')"
    sample="$(sed -n 's/.* sample //p' <<<"$line")"
    [ -n "$sample" ] && [ -s "$sample" ] && ok "case 10: the sample file exists and is not empty" \
        || bad "case 10: the sample file is missing or empty: '$sample'"
    [ "$(ls "$ta"/alert/hung-sample-* 2>/dev/null | wc -l | tr -d ' ')" = 1 ] && ok "case 10: exactly one sample file" \
        || bad "case 10: want exactly one sample file"

    [ ! -s "$tb/alert/fast-alert.log" ] && [ -z "$(ls "$tb/alert" 2>/dev/null | grep -v '^fast-alert.log$')" ] \
        && ok "case 11: no ALERT and no sample within 2x" || bad "case 11: an alert or sample appeared within 2x"
    [ ! -s "$tc/alert/fast-alert.log" ] && [ -z "$(ls "$tc/alert" 2>/dev/null | grep -v '^fast-alert.log$')" ] \
        && ok "case 12: no ALERT and no sample without a predicted time" || bad "case 12: an alert or sample appeared with no prediction"
    if [ "$FAIL" -ne 0 ]; then
        echo "---- case 10 alert ----"; cat "$alert" 2>/dev/null; echo "---- inc-hga output ----"; cat "$ta/inc-hga.out"
    fi
    rm -rf "$ta" "$tb" "$tc"
    return 0
}

# ---------------------------------------------------------------------------
# Cases 13-18: the batched landing. inc-knbz5. Every landing runs the default gate,
# which in the scratch repo is write_fake_gate's tools/nightly_verify.sh; its log
# (gate.log) is the oracle. A planted live lock keeps every landing waiting in the
# queue until the check removes it, so the batch holds exactly the beads whose
# tickets the check saw (wait_ticket) before it let the lock go.
# ---------------------------------------------------------------------------
start_fake_landing() { # start_fake_landing <tmp> <bead>; sets LPID
    env PATH="$1/bin:$PATH" INCURSION_FINISH_LOCK_POLL=0.3 FAKE_GATE_LOG="$1/gate.log" \
        FAKE_GATE_HOLD="${FAKE_GATE_HOLD:-}" \
        "$1/work/Incursion/tools/finish_bead.sh" "$2" >"$1/$2.out" 2>&1 &
    LPID=$!
    CHILD_PIDS+=("$LPID")
}

plant_lock() { # plant_lock <tmp>: a live holder, so a landing that starts now queues behind it
    local lock="$1/work/Incursion/.git/finish-bead-locks/master.lock" st
    mkdir -p "$lock" || return 1
    printf '%s\n' "$$" >"$lock/pid"
    printf '%s\n' "inc-planted" >"$lock/bead"
    st="$(ps -o lstart= -p "$$" 2>/dev/null)"
    [ -z "$st" ] || printf '%s\n' "$st" >"$lock/started"
}

bead_add() { # bead_add <tmp> <bead> <file> <text>: one more commit on the bead's branch
    printf '%s\n' "$4" >"$1/work/Incursion-$2/$3" || return 1
    git -C "$1/work/Incursion-$2" add "$3" || return 1
    git -C "$1/work/Incursion-$2" commit -q -m "$2 adds $3" || return 1
}

expect_exit() { # expect_exit <case> <bead> <pid> <want>
    if wait_pid "$3" 90; then
        [ "$WAIT_RC" -eq "$4" ] && ok "$1: $2 exited $4" || bad "$1: $2 exited $WAIT_RC, wanted $4"
    else
        kill "$3" 2>/dev/null
        bad "$1: $2 did not finish within 90 s"
    fi
}

count_log() { grep -c -- "$2" "$1/gate.log" 2>/dev/null || true; }

queue_left() { ls "$1/work/Incursion/.git/finish-bead-locks/master.queue" 2>/dev/null | tr '\n' ' '; }

case_batch_one_gate() {
    local tmp lock q pa pb pc sa sb sc n
    tmp="$(FAKE_GATE_ON=1 build_repo inc-bxa inc-bxb inc-bxc)" || { bad "case 13: could not build the repo"; return 2; }
    lock="$tmp/work/Incursion/.git/finish-bead-locks/master.lock"
    q="$tmp/work/Incursion/.git/finish-bead-locks/master.queue"
    sa="$(bead_sha "$tmp" inc-bxa)"; sb="$(bead_sha "$tmp" inc-bxb)"; sc="$(bead_sha "$tmp" inc-bxc)"
    : >"$tmp/gate.log"
    plant_lock "$tmp" || { bad "case 13: could not plant the lock"; return 2; }
    start_fake_landing "$tmp" inc-bxa; pa=$LPID
    wait_ticket "$q" inc-bxa 30 || { bad "case 13: inc-bxa took no ticket"; rm -rf "$lock"; return 2; }
    start_fake_landing "$tmp" inc-bxb; pb=$LPID
    wait_ticket "$q" inc-bxb 30 || { bad "case 13: inc-bxb took no ticket"; rm -rf "$lock"; return 2; }
    start_fake_landing "$tmp" inc-bxc; pc=$LPID
    wait_ticket "$q" inc-bxc 30 || { bad "case 13: inc-bxc took no ticket"; rm -rf "$lock"; return 2; }
    rm -rf "$lock"
    expect_exit "case 13" inc-bxa "$pa" 0
    expect_exit "case 13" inc-bxb "$pb" 0
    expect_exit "case 13" inc-bxc "$pc" 0
    is_ancestor "$tmp" "$sa" && is_ancestor "$tmp" "$sb" && is_ancestor "$tmp" "$sc" \
        && ok "case 13: all three beads are on master" || bad "case 13: a bead is not on master"
    n="$(count_log "$tmp" ' batch ')"
    [ "$n" = 1 ] && ok "case 13: one gate ran on the batch tree" || bad "case 13: $n gates ran on a batch tree, wanted 1"
    grep -q '^full batch inc-bxa.txt inc-bxb.txt inc-bxc.txt$' "$tmp/gate.log" \
        && ok "case 13: that gate saw all three beads, in ticket order" || bad "case 13: the batch gate did not see all three beads"
    n="$(count_log "$tmp" '^full bead ')"
    [ "$n" = 3 ] && ok "case 13: each bead's own gate ran once, before the queue" || bad "case 13: $n bead gates ran, wanted 3"
    n="$(git -C "$tmp/work/Incursion" log master --merges --format=%s | grep -c '^Merge inc-bx')"
    [ "$n" = 3 ] && ok "case 13: master holds one merge commit per bead" || bad "case 13: master holds $n bead merge commits, wanted 3"
    grep -q "landed in a batch" "$tmp/inc-bxb.out" && ok "case 13: a follower reports it landed in a batch" \
        || bad "case 13: inc-bxb never said it landed in a batch"
    [ -z "$(queue_left "$tmp")" ] && [ ! -d "$lock" ] && ok "case 13: no ticket and no lock left" \
        || bad "case 13: left behind: tickets '$(queue_left "$tmp")'"
    [ -d "$tmp/work/Incursion-batch-master" ] && ok "case 13: the batch tree stays for the next batch" || bad "case 13: the batch tree is gone"
    if [ "$FAIL" -ne 0 ]; then
        echo "---- gate.log ----"; cat "$tmp/gate.log"
        for p in inc-bxa inc-bxb inc-bxc; do echo "---- $p output ----"; cat "$tmp/$p.out"; done
    fi
    rm -rf "$tmp"
    return 0
}

case_batch_of_one_reuses() {
    local tmp pa sa
    tmp="$(FAKE_GATE_ON=1 build_repo inc-bra)" || { bad "case 14: could not build the repo"; return 2; }
    sa="$(bead_sha "$tmp" inc-bra)"
    : >"$tmp/gate.log"
    start_fake_landing "$tmp" inc-bra; pa=$LPID
    expect_exit "case 14" inc-bra "$pa" 0
    is_ancestor "$tmp" "$sa" && ok "case 14: the bead is on master" || bad "case 14: the bead is not on master"
    grep -q '^full bead inc-bra.txt$' "$tmp/gate.log" && ok "case 14: its own gate ran once, in its worktree" \
        || bad "case 14: its own gate did not run in its worktree"
    grep -q '^reuse batch inc-bra.txt$' "$tmp/gate.log" && ok "case 14: the batch gate reused that pass" \
        || bad "case 14: the batch gate did not reuse the bead's pass record"
    [ "$(count_log "$tmp" '^full batch')" = 0 ] && ok "case 14: no full gate ran on the batch tree" \
        || bad "case 14: a full gate ran on the batch tree"
    if [ "$FAIL" -ne 0 ]; then echo "---- gate.log ----"; cat "$tmp/gate.log"; echo "---- output ----"; cat "$tmp/inc-bra.out"; fi
    rm -rf "$tmp"
    return 0
}

case_batch_red_fallback() {
    local tmp lock q pa pb pc sa sb sc tail3
    tmp="$(FAKE_GATE_ON=1 build_repo inc-bya inc-byb inc-byc)" || { bad "case 15: could not build the repo"; return 2; }
    lock="$tmp/work/Incursion/.git/finish-bead-locks/master.lock"
    q="$tmp/work/Incursion/.git/finish-bead-locks/master.queue"
    bead_add "$tmp" inc-bya pair-a.txt a && bead_add "$tmp" inc-byb pair-b.txt b || { bad "case 15: could not extend the beads"; return 2; }
    sa="$(bead_sha "$tmp" inc-bya)"; sb="$(bead_sha "$tmp" inc-byb)"; sc="$(bead_sha "$tmp" inc-byc)"
    : >"$tmp/gate.log"
    plant_lock "$tmp" || { bad "case 15: could not plant the lock"; return 2; }
    start_fake_landing "$tmp" inc-bya; pa=$LPID
    wait_ticket "$q" inc-bya 30 || { bad "case 15: inc-bya took no ticket"; rm -rf "$lock"; return 2; }
    start_fake_landing "$tmp" inc-byb; pb=$LPID
    wait_ticket "$q" inc-byb 30 || { bad "case 15: inc-byb took no ticket"; rm -rf "$lock"; return 2; }
    start_fake_landing "$tmp" inc-byc; pc=$LPID
    wait_ticket "$q" inc-byc 30 || { bad "case 15: inc-byc took no ticket"; rm -rf "$lock"; return 2; }
    rm -rf "$lock"
    expect_exit "case 15" inc-bya "$pa" 0
    expect_exit "case 15" inc-byb "$pb" 1
    expect_exit "case 15" inc-byc "$pc" 0
    is_ancestor "$tmp" "$sa" && ok "case 15: the good bead inc-bya is on master" || bad "case 15: inc-bya is not on master"
    is_ancestor "$tmp" "$sc" && ok "case 15: the good bead inc-byc is on master" || bad "case 15: inc-byc is not on master"
    is_ancestor "$tmp" "$sb" && bad "case 15: the bad bead inc-byb reached master" || ok "case 15: the bad bead inc-byb did not reach master"
    grep -q "the gate is red on inc-byb" "$tmp/inc-byb.out" && ok "case 15: inc-byb stopped on its own red gate" \
        || bad "case 15: inc-byb did not report its own red gate"
    [ "$(count_log "$tmp" '^full batch')" = 1 ] && ok "case 15: one gate ran on the batch tree, and it was red" \
        || bad "case 15: want one batch gate, found $(count_log "$tmp" '^full batch')"
    # After the red batch gate: one gate per bead, alone, in ticket order.
    tail3="$(grep -A3 '^full batch' "$tmp/gate.log" | tail -3 | sed 's/^[a-z]* //' | tr '\n' '|')"
    [ "$tail3" = "bead inc-bya.txt|bead inc-bya.txt inc-byb.txt|bead inc-bya.txt inc-byc.txt|" ] \
        && ok "case 15: each bead then ran its own gate in ticket order, on the base as it then stood" \
        || bad "case 15: the gates after the red batch were: $tail3"
    [ -z "$(queue_left "$tmp")" ] && [ ! -d "$lock" ] && ok "case 15: no ticket and no lock left" \
        || bad "case 15: left behind: tickets '$(queue_left "$tmp")'"
    if [ "$FAIL" -ne 0 ]; then
        echo "---- gate.log ----"; cat "$tmp/gate.log"
        for p in inc-bya inc-byb inc-byc; do echo "---- $p output ----"; cat "$tmp/$p.out"; done
    fi
    rm -rf "$tmp"
    return 0
}

case_batch_conflict_drops() {
    local tmp lock q pa pb pc sa sb sc dirty
    tmp="$(FAKE_GATE_ON=1 build_repo inc-bza inc-bzb inc-bzc)" || { bad "case 16: could not build the repo"; return 2; }
    lock="$tmp/work/Incursion/.git/finish-bead-locks/master.lock"
    q="$tmp/work/Incursion/.git/finish-bead-locks/master.queue"
    bead_add "$tmp" inc-bza shared.txt "from a" && bead_add "$tmp" inc-bzb shared.txt "from b" || { bad "case 16: could not extend the beads"; return 2; }
    sa="$(bead_sha "$tmp" inc-bza)"; sb="$(bead_sha "$tmp" inc-bzb)"; sc="$(bead_sha "$tmp" inc-bzc)"
    : >"$tmp/gate.log"
    plant_lock "$tmp" || { bad "case 16: could not plant the lock"; return 2; }
    start_fake_landing "$tmp" inc-bza; pa=$LPID
    wait_ticket "$q" inc-bza 30 || { bad "case 16: inc-bza took no ticket"; rm -rf "$lock"; return 2; }
    start_fake_landing "$tmp" inc-bzb; pb=$LPID
    wait_ticket "$q" inc-bzb 30 || { bad "case 16: inc-bzb took no ticket"; rm -rf "$lock"; return 2; }
    start_fake_landing "$tmp" inc-bzc; pc=$LPID
    wait_ticket "$q" inc-bzc 30 || { bad "case 16: inc-bzc took no ticket"; rm -rf "$lock"; return 2; }
    rm -rf "$lock"
    expect_exit "case 16" inc-bza "$pa" 0
    expect_exit "case 16" inc-bzb "$pb" 1
    expect_exit "case 16" inc-bzc "$pc" 0
    is_ancestor "$tmp" "$sa" && is_ancestor "$tmp" "$sc" && ok "case 16: the beads that did not conflict are on master" \
        || bad "case 16: inc-bza or inc-bzc is not on master"
    is_ancestor "$tmp" "$sb" && bad "case 16: the conflicting bead reached master" || ok "case 16: the conflicting bead did not reach master"
    grep -q "does not merge cleanly" "$tmp/inc-bzb.out" && ok "case 16: the dropped bead stopped with the merge message" \
        || bad "case 16: inc-bzb did not say it does not merge cleanly"
    [ "$(count_log "$tmp" '^full batch')" = 1 ] && grep -q '^full batch inc-bza.txt inc-bzc.txt$' "$tmp/gate.log" \
        && ok "case 16: one batch gate ran, on the two beads that merged" \
        || bad "case 16: the batch gate was not one run on inc-bza and inc-bzc"
    dirty="$(git -C "$tmp/work/Incursion-inc-bzb" status --porcelain)"
    [ -z "$dirty" ] && git -C "$tmp/work/Incursion" show-ref --verify --quiet refs/heads/inc-bzb \
        && ok "case 16: the dropped bead's branch and worktree are intact and clean" \
        || bad "case 16: the dropped bead's branch or worktree changed: '$dirty'"
    [ -z "$(queue_left "$tmp")" ] && [ ! -d "$lock" ] && ok "case 16: no ticket and no lock left" \
        || bad "case 16: left behind: tickets '$(queue_left "$tmp")'"
    if [ "$FAIL" -ne 0 ]; then
        echo "---- gate.log ----"; cat "$tmp/gate.log"
        for p in inc-bza inc-bzb inc-bzc; do echo "---- $p output ----"; cat "$tmp/$p.out"; done
    fi
    rm -rf "$tmp"
    return 0
}

case_prequeue_red_no_ticket() {
    local tmp lock q pa pb sa sb
    tmp="$(FAKE_GATE_ON=1 build_repo inc-bwa inc-bwb)" || { bad "case 17: could not build the repo"; return 2; }
    lock="$tmp/work/Incursion/.git/finish-bead-locks/master.lock"
    q="$tmp/work/Incursion/.git/finish-bead-locks/master.queue"
    bead_add "$tmp" inc-bwb RED.txt red || { bad "case 17: could not extend the bead"; return 2; }
    sa="$(bead_sha "$tmp" inc-bwa)"; sb="$(bead_sha "$tmp" inc-bwb)"
    : >"$tmp/gate.log"
    plant_lock "$tmp" || { bad "case 17: could not plant the lock"; return 2; }
    start_fake_landing "$tmp" inc-bwa; pa=$LPID
    wait_ticket "$q" inc-bwa 30 || { bad "case 17: inc-bwa took no ticket"; rm -rf "$lock"; return 2; }
    start_fake_landing "$tmp" inc-bwb; pb=$LPID
    expect_exit "case 17" inc-bwb "$pb" 1
    grep -q "the gate is red on inc-bwb" "$tmp/inc-bwb.out" && ok "case 17: inc-bwb stopped on its own gate" \
        || bad "case 17: inc-bwb did not report a red gate"
    grep -q "landing queue" "$tmp/inc-bwb.out" && bad "case 17: inc-bwb took a place in the queue" \
        || ok "case 17: inc-bwb never took a place in the queue"
    [ "$(cat "$q"/*/bead 2>/dev/null | tr '\n' ' ')" = "inc-bwa " ] && ok "case 17: only inc-bwa holds a ticket" \
        || bad "case 17: tickets held: '$(cat "$q"/*/bead 2>/dev/null | tr '\n' ' ')'"
    rm -rf "$lock"
    expect_exit "case 17" inc-bwa "$pa" 0
    is_ancestor "$tmp" "$sa" && ok "case 17: the good bead is on master" || bad "case 17: inc-bwa is not on master"
    is_ancestor "$tmp" "$sb" && bad "case 17: the red bead reached master" || ok "case 17: the red bead did not reach master"
    if [ "$FAIL" -ne 0 ]; then
        echo "---- gate.log ----"; cat "$tmp/gate.log"
        for p in inc-bwa inc-bwb; do echo "---- $p output ----"; cat "$tmp/$p.out"; done
    fi
    rm -rf "$tmp"
    return 0
}

case_leader_killed() {
    local tmp lock q pa pb sa sb hold dl
    tmp="$(FAKE_GATE_ON=1 build_repo inc-bka inc-bkb)" || { bad "case 18: could not build the repo"; return 2; }
    lock="$tmp/work/Incursion/.git/finish-bead-locks/master.lock"
    q="$tmp/work/Incursion/.git/finish-bead-locks/master.queue"
    sa="$(bead_sha "$tmp" inc-bka)"; sb="$(bead_sha "$tmp" inc-bkb)"
    hold="$tmp/hold"; : >"$hold"
    : >"$tmp/gate.log"
    plant_lock "$tmp" || { bad "case 18: could not plant the lock"; return 2; }
    FAKE_GATE_HOLD="$hold" start_fake_landing "$tmp" inc-bka; pa=$LPID
    wait_ticket "$q" inc-bka 30 || { bad "case 18: inc-bka took no ticket"; rm -rf "$lock"; return 2; }
    FAKE_GATE_HOLD="$hold" start_fake_landing "$tmp" inc-bkb; pb=$LPID
    wait_ticket "$q" inc-bkb 30 || { bad "case 18: inc-bkb took no ticket"; rm -rf "$lock"; return 2; }
    rm -rf "$lock"
    # The leader is inside its batch gate when the line below appears.
    dl=$(( $(date +%s) + 30 ))
    while ! grep -q '^full batch inc-bka.txt inc-bkb.txt$' "$tmp/gate.log" && [ "$(date +%s)" -lt "$dl" ]; do sleep 0.2; done
    if ! grep -q '^full batch inc-bka.txt inc-bkb.txt$' "$tmp/gate.log"; then
        bad "case 18: the leader never reached its batch gate (could not measure)"
        rm -f "$hold"; return 2
    fi
    kill -KILL "$pa" 2>/dev/null; wait "$pa" 2>/dev/null
    rm -f "$hold"
    expect_exit "case 18" inc-bkb "$pb" 0
    is_ancestor "$tmp" "$sb" && ok "case 18: the follower landed after its leader was killed" \
        || bad "case 18: inc-bkb did not land after the leader was killed"
    is_ancestor "$tmp" "$sa" && bad "case 18: the killed leader's bead reached master" \
        || ok "case 18: the killed leader's bead did not reach master"
    git -C "$tmp/work/Incursion" show-ref --verify --quiet refs/heads/inc-bka \
        && ok "case 18: the killed leader's branch is intact" || bad "case 18: the killed leader's branch is gone"
    grep -q "clearing a stale landing lock on master left by inc-bka" "$tmp/inc-bkb.out" \
        && ok "case 18: the follower cleared the dead leader's lock" || bad "case 18: the follower did not clear the stale lock"
    grep -q '^[a-z]* batch inc-bkb.txt$' "$tmp/gate.log" && ok "case 18: a new batch ran on the follower alone" \
        || bad "case 18: no second batch ran on inc-bkb alone"
    [ -z "$(queue_left "$tmp")" ] && [ ! -d "$lock" ] && ok "case 18: no ticket and no lock left" \
        || bad "case 18: left behind: tickets '$(queue_left "$tmp")'"
    # The killed leader left its batch tree mid-gate; the follower's batch reset it and ran there.
    if [ "$FAIL" -ne 0 ]; then
        echo "---- gate.log ----"; cat "$tmp/gate.log"
        for p in inc-bka inc-bkb; do echo "---- $p output ----"; cat "$tmp/$p.out"; done
    fi
    rm -rf "$tmp"
    return 0
}

# Case 19 (inc-knbz5): the batch tree is a persistent worktree named for the base, inside
# an Incursion folder (tools/dispatch_gate.py scopes by that name), and a second batch
# reuses it with every pass record an earlier batch left in it removed.
case_batch_tree_persists() {
    local tmp pa pb tree first second n wt
    tmp="$(FAKE_GATE_ON=1 build_repo inc-bpa inc-bpb)" || { bad "case 19: could not build the repo"; return 2; }
    tree="$tmp/work/Incursion-batch-master"
    : >"$tmp/gate.log"
    start_fake_landing "$tmp" inc-bpa; pa=$LPID
    expect_exit "case 19" inc-bpa "$pa" 0
    first="$(grep '^cwd ' "$tmp/gate.log.env" 2>/dev/null | head -1)"
    [ "$(basename "${first#cwd }")" = "Incursion-batch-master" ] \
        && ok "case 19: the batch gate ran in an Incursion-batch-<base> folder" \
        || bad "case 19: the batch gate ran in '${first#cwd }'"
    wt="$(git -C "$tmp/work/Incursion" worktree list --porcelain)"
    [ -d "$tree" ] && grep -q 'Incursion-batch-master$' <<<"$wt" \
        && ok "case 19: after a green batch the tree stays, a registered worktree" \
        || bad "case 19: the batch tree is gone or not registered after a batch"
    mkdir -p "$tree/logs" && printf 'STALE\n' >"$tree/logs/nightly-verify-base.txt" \
        && printf 'STALE\n' >"$tree/logs/nightly-verify-fixture-pins.txt" \
        || { bad "case 19: could not plant the stale record"; return 2; }
    start_fake_landing "$tmp" inc-bpb; pb=$LPID
    expect_exit "case 19" inc-bpb "$pb" 0
    second="$(grep '^cwd ' "$tmp/gate.log.env" 2>/dev/null | tail -1)"
    n="$(grep -c '^cwd ' "$tmp/gate.log.env" 2>/dev/null)"
    [ "$n" = 2 ] && [ "$first" = "$second" ] && ok "case 19: the second batch ran in the same tree" \
        || bad "case 19: $n batch gates, first '$first', second '$second'"
    [ "$(grep '^base ' "$tmp/gate.log.env" | tail -1)" = "base none" ] \
        && ok "case 19: the stale pass record was gone when the second batch gate started" \
        || bad "case 19: the second batch gate saw '$(grep '^base ' "$tmp/gate.log.env" | tail -1)'"
    wt="$(git -C "$tmp/work/Incursion" worktree list --porcelain)"
    [ "$(grep -c 'Incursion-batch-' <<<"$wt")" = 1 ] \
        && ok "case 19: one batch tree for the base, not one per batch" || bad "case 19: more than one batch tree"
    if [ "$FAIL" -ne 0 ]; then echo "---- gate.log.env ----"; cat "$tmp/gate.log.env"; echo "---- output ----"; cat "$tmp/inc-bpb.out"; fi
    rm -rf "$tmp"
    return 0
}

# run_parallel <case>...: run each case in a subshell side by side, then print
# their output in order. A case reports through FAIL:/PASS: lines and rc 2 (could
# not measure); the subshell's own FAIL variable is lost, so read it from the text.
PAR_OUT=""
run_parallel() {
    local c i=0 pids=() outs=() rc
    PAR_OUT="$(mktemp -d "${TMPDIR:-/tmp}/finish-bead-par.XXXXXX")" || { bad "could not make the output dir"; return 2; }
    for c in "$@"; do
        ( CHILD_PIDS=(); trap cleanup EXIT; "$c"; echo $? >"$PAR_OUT/$i.rc" ) >"$PAR_OUT/$i.out" 2>&1 &
        pids+=($!); outs+=("$PAR_OUT/$i.out"); i=$((i + 1))
    done
    for i in "${!pids[@]}"; do wait "${pids[$i]}"; done
    PAR_RC=0
    for i in "${!outs[@]}"; do
        cat "${outs[$i]}"
        rc="$(cat "$PAR_OUT/$i.rc" 2>/dev/null || echo 2)"
        [ "$rc" -eq 2 ] && PAR_RC=2
    done
    grep -q '^FAIL' "$PAR_OUT"/*.out 2>/dev/null && FAIL=1
    rm -rf "$PAR_OUT"
    return "$PAR_RC"
}

PAR_RC=0
if [ "$PROVE_RED" -eq 1 ]; then
    RED=0
    out="$(run_parallel case_queue_order case_queue_killhead case_queue_killholder 2>&1)"
    for n in 7 8 9; do
        if grep -q "^FAIL: case $n (" <<<"$out"; then
            echo "RED (wanted): case $n failed under the broken queue order"
        else
            echo "NOT RED: case $n passed or could not run under the broken queue order"
            printf '%s\n' "$out" | grep -E "^(PASS|FAIL): case $n" | head -8
            RED=1
        fi
    done
    MUTATE=0
    SLOW_WATCH_MUTATE=invert-threshold
    export SLOW_WATCH_MUTATE
    out="$(run_parallel case_hung_guard 2>&1)"
    if grep -q '^FAIL: case 10:' <<<"$out"; then
        echo "RED (wanted): case 10 failed under the broken 2x comparison"
    else
        echo "NOT RED: case 10 passed or could not run under the broken 2x comparison"
        printf '%s\n' "$out" | grep -E '^(PASS|FAIL): case 1[0-2]' | head -8
        RED=1
    fi
    unset SLOW_WATCH_MUTATE
    # inc-knbz5: batching off in the copied script. Cases 13 and 14 count the gates
    # the batch tree runs, so each must fail when no batch tree exists.
    MUTATE=2
    out="$(run_parallel case_batch_one_gate case_batch_of_one_reuses 2>&1)"
    for n in 13 14; do
        if grep -q "^FAIL: case $n:" <<<"$out"; then
            echo "RED (wanted): case $n failed with batching off"
        else
            echo "NOT RED: case $n passed or could not run with batching off"
            printf '%s\n' "$out" | grep -E "^(PASS|FAIL): case $n" | head -8
            RED=1
        fi
    done
    # inc-knbz5: the batch tree back outside an Incursion folder. Case 19 must fail.
    MUTATE=3
    out="$(run_parallel case_batch_tree_persists 2>&1)"
    if grep -q '^FAIL: case 19:' <<<"$out"; then
        echo "RED (wanted): case 19 failed with the batch tree outside an Incursion folder"
    else
        echo "NOT RED: case 19 passed or could not run with the batch tree outside an Incursion folder"
        printf '%s\n' "$out" | grep -E '^(PASS|FAIL): case 19' | head -8
        RED=1
    fi
    # Restored: the same cases must be green again without the mutations.
    MUTATE=0
    out="$(run_parallel case_queue_order case_hung_guard case_batch_one_gate case_batch_of_one_reuses case_batch_tree_persists 2>&1)"
    if grep -q '^FAIL' <<<"$out"; then
        echo "NOT GREEN: cases 7, 10-12, 13, 14 and 19 failed with the mutations removed"
        printf '%s\n' "$out" | grep '^FAIL' | head -8
        RED=1
    else
        echo "GREEN (wanted): cases 7, 10-12, 13, 14 and 19 pass with the mutations removed"
    fi
    exit "$RED"
fi

MEASURED=0
for c in case_serialisation case_stale case_per_branch case_interrupt case_live_no_started case_interrupt_in_window; do
    "$c"; rc=$?
    [ "$rc" -eq 2 ] && MEASURED=1
done
run_parallel case_queue_order case_queue_killhead case_queue_killholder case_hung_guard \
    case_batch_one_gate case_batch_of_one_reuses case_batch_red_fallback \
    case_batch_conflict_drops case_prequeue_red_no_ticket case_leader_killed \
    case_batch_tree_persists
[ "$PAR_RC" -eq 2 ] && MEASURED=1

if [ "$FAIL" -ne 0 ]; then
    exit 1
fi
if [ "$MEASURED" -ne 0 ]; then
    exit 2
fi
echo "PASS"
exit 0
