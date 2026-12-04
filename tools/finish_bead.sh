#!/bin/bash
# Land a finished bead on master and destroy its scaffolding.
#
#   tools/finish_bead.sh inc-abcd       gate, merge, delete branch, drop worktree
#   tools/finish_bead.sh inc-abcd --no-gate
#   tools/finish_bead.sh --selftest
#
# A bead whose whole diff is *.md gets the cheap gate; see STEP 4. So does a
# bead whose exact files passed the full gate in the last 24 hours.
#
# A landing takes a per-base-branch lock, so two landings onto the SAME base
# branch wait in line while landings onto different bases (master vs the epic
# branch INCURSION_BASE_BRANCH names) never block each other. The poll interval
# is INCURSION_FINISH_LOCK_POLL seconds (default 5). inc-1npn.
#
# LANDINGS BATCH (inc-knbz5). The checks that need no place in line (STEP 1 to 4c)
# run first, beside other landings. A bead that passes takes a ticket; the head
# waiter leads a batch of every ticketed bead, gates it once on the base's batch
# tree (a persistent worktree beside the bead worktrees) and moves the base to the batch tip. A red batch lands each bead alone, in ticket order.
# INCURSION_FINISH_BATCH=0 runs the one-bead-at-a-time path instead.
#
# WHY IT IS ONE SCRIPT AND NOT A CHECKLIST. tools/worktree.sh isolates a bead so
# two sessions cannot tread on each other. Isolation alone was NOT acceptable to
# Brian on 2026-09-11: "I end up with 50 branches and can't remember what goes
# where and shit I fixed ends up never getting into the fucking code." He is
# describing b855fe2, a gate fix that sat on somebody's review branch on
# 2026-09-04 while master went without it.
#
# So a branch is scaffolding with a fixed lifetime. It is created when the bead
# is started and destroyed when the work lands, and the destruction is not a
# step anybody has to remember -- it is the same command as the landing. You
# cannot accumulate fifty of something that is deleted on completion.
#
# IT DOES NOT COMMIT FOR YOU, and that is deliberate. The commit gate is where
# the user's approval and the review statement live, and where an unfit bead is
# refused. This script starts from work that is ALREADY committed on the branch
# and only lands it, so nothing here can route around that gate.
#
# ALL OF IT OR NONE OF IT. A conflict or a red gate stops the run and leaves the
# branch and the worktree exactly as they were. The half-landed state this
# guards against -- branch merged, worktree deleted, work not actually on master
# -- is the state nobody notices until a release ships without the fix.
#
# WHY IT MERGES IN A TEMPORARY WORKTREE. master is usually not checked out
# anywhere, and when it is, it is in the shared checkout where another session
# may have a dirty tree. Merging in scratch space touches neither.
#
# WHY --no-ff. Brian chose merge-on-completion over review-before-merge on
# 2026-09-11, on the grounds that nothing merges until he says commit, so he is
# the review. A --no-ff merge keeps each bead one identifiable, revertible unit
# in the log rather than a scatter of commits that have to be picked apart
# later.
#
# Ends: 0 landed, 1 refused or stopped, 2 the run could not be attempted.
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SCRIPT="$ROOT/tools/finish_bead.sh"

WORKTREE_PREFIX="Incursion-"

# The branch the bead lands on. Resolved once the bead id is known (see below):
# INCURSION_BASE_BRANCH when set (the end-to-end self-test drives it, so the merge
# and the two deletions run against a scratch branch, not master); else the base
# tools/worktree.sh recorded in branch.<bead>.incursionBase; else master.
BASE_BRANCH="master"

# The gate that must be green before anything reaches master. Overridable so a
# caller can substitute a cheaper check knowingly; the default is the one
# CLAUDE.md names as this project's answer to hosted CI.
GATE_CMD="${INCURSION_FINISH_GATE:-tools/nightly_verify.sh --landing}"
GATE_OVERRIDDEN=0
[ -n "${INCURSION_FINISH_GATE:-}" ] && GATE_OVERRIDDEN=1

die()    { echo "$1" >&2; exit 1; }
cannot() { echo "INCONCLUSIVE: $1" >&2; exit 2; }

# Append one load-guard bypass row to the same log load_guard.sh writes.
# INCURSION_LOAD_GUARD_LOG overrides the default <shared checkout>/logs/
# load-guard.log. A failure to write MUST NOT change the exit status. inc-p8bw.
load_guard_log_path() {
    if [ -n "${INCURSION_LOAD_GUARD_LOG:-}" ]; then
        printf '%s\n' "$INCURSION_LOAD_GUARD_LOG"
        return 0
    fi
    local common
    common="$(git rev-parse --git-common-dir 2>/dev/null)"
    if [ -n "$common" ]; then
        printf '%s\n' "$(cd "$(dirname "$common")" 2>/dev/null && pwd)/logs/load-guard.log"
        return 0
    fi
    printf '%s\n' "$ROOT/logs/load-guard.log"
}

load_guard_log_bypass() { # <row> -> 0 wrote, 1 could not. Never exits.
    local row="$1" path
    path="$(load_guard_log_path)" || return 1
    mkdir -p "$(dirname "$path")" 2>/dev/null || return 1
    printf '%s\n' "$row" >> "$path" 2>/dev/null || return 1
    return 0
}

# ROOT is where this script's own file lives -- possibly the very worktree
# STEP 6 below destroys. SHARED is the repository, resolved from git rather
# than from $0, so it still names something real after that worktree is gone.
# git lists the main worktree first, so this is the shared checkout no matter
# which worktree the script runs from. inc-5b76.
SHARED="$(git -C "$ROOT" worktree list --porcelain \
    | sed -n '1s/^worktree //p')"
[ -n "$SHARED" ] || cannot "could not resolve the shared checkout from $ROOT"

WORKTREE_PARENT="$(dirname "$SHARED")"

# inc-1boo: the id accepts any number of dotted numeric sub-ids.
is_bead_id() {
    printf '%s' "$1" | grep -Eq '^inc-[a-z0-9]+(\.[0-9]+)*$'
}

# Where a scratch checkout of master can live without colliding with anything.
scratch_dir() {
    printf '%s/.finish-bead-%s' "${TMPDIR:-/tmp}" "$$"
}

# The three checks above never reach STEP 5, so the dirty-check on the shared
# checkout's master worktree needs its own throwaway repo: a real merge, a
# real "master already checked out elsewhere" worktree, and a copy of THIS
# script (so its ROOT/SHARED resolve inside the throwaway repo, not the real
# one). Prints "<tmp> <script-copy> <master-checkout> <fake-bd-dir>" on success.
# The fake bd (inc-v4xe) answers `show <id> --json` from $tmp/beads/<id>.json.
# inc-ut6bb: STEP 2b refuses a bead with no criteria, so the bead carries one
# criterion and an evidence commit. Argument "bare" builds it with neither.
selftest_merge_repo() {
    local tmp bead="inc-slftst" mode="${1:-}"

    tmp="$(mktemp -d "${TMPDIR:-/tmp}/finish-bead-selftest.XXXXXX")" || return 1
    mkdir -p "$tmp/work/Incursion/tools" "$tmp/work/Incursion/src" || return 1

    git -C "$tmp/work/Incursion" init -q -b trunk || return 1
    git -C "$tmp/work/Incursion" config user.email test@example.invalid || return 1
    git -C "$tmp/work/Incursion" config user.name "finish_bead selftest" || return 1
    git -C "$tmp/work/Incursion" config merge.landed.driver true || return 1
    git -C "$tmp/work/Incursion" config merge.landed-ledger.driver true || return 1
    echo base >"$tmp/work/Incursion/base.txt" || return 1
    # DOCS.md exists on master from the start and the bead branch below never
    # touches it, so the inc-oe6h cases can dirty it at the master checkout
    # and expect it to be let through. src/Foo.cpp is the rename-source case's
    # code file. inc-oe6h.
    echo "base docs" >"$tmp/work/Incursion/DOCS.md" || return 1
    echo "int Foo() { return 1; }" >"$tmp/work/Incursion/src/Foo.cpp" || return 1
    git -C "$tmp/work/Incursion" add base.txt DOCS.md src/Foo.cpp || return 1
    git -C "$tmp/work/Incursion" commit -q -m initial || return 1
    git -C "$tmp/work/Incursion" branch master trunk || return 1

    git -C "$tmp/work/Incursion" worktree add -q -b "$bead" \
        "$tmp/work/Incursion-$bead" master || return 1
    echo bead >"$tmp/work/Incursion-$bead/bead-work.txt" || return 1
    git -C "$tmp/work/Incursion-$bead" add bead-work.txt || return 1
    git -C "$tmp/work/Incursion-$bead" commit -q -m "bead work" || return 1
    if [ "$mode" != bare ]; then
        git -C "$tmp/work/Incursion-$bead" commit -q --allow-empty \
            -m "evidence ($bead)" -m "AC1: observed the scratch bead work" || return 1
    fi

    git -C "$tmp/work/Incursion" worktree add -q \
        "$tmp/work/master-checkout" master || return 1

    cp "$SCRIPT" "$tmp/work/Incursion/tools/finish_bead.sh" || return 1
    cp "$ROOT/tools/docs_only_change.sh" \
        "$tmp/work/Incursion/tools/docs_only_change.sh" || return 1

    cp "$ROOT/tools/check_bead_evidence.py" \
        "$tmp/work/Incursion/tools/check_bead_evidence.py" || return 1
    # inc-bs4q: the real guard runs in the scratch repo too.
    cp "$ROOT/tools/load_guard.sh" \
        "$tmp/work/Incursion/tools/load_guard.sh" || return 1
    mkdir -p "$tmp/bin" "$tmp/beads" || return 1
    cat >"$tmp/bin/bd" <<FAKE || return 1
#!/bin/sh
[ "\$1" = show ] && [ "\$3" = --json ] && [ -f "$tmp/beads/\$2.json" ] && exec cat "$tmp/beads/\$2.json"
echo "unknown bead" >&2
exit 1
FAKE
    chmod +x "$tmp/bin/bd" || return 1
    if [ "$mode" = bare ]; then
        printf '[{"id":"%s","status":"open","description":"","notes":""}]\n' "$bead" \
            >"$tmp/beads/$bead.json" || return 1
    else
        printf '[{"id":"%s","status":"open","description":"## Acceptance Criteria\\n- the scratch bead lands\\n","notes":""}]\n' "$bead" \
            >"$tmp/beads/$bead.json" || return 1
    fi

    printf '%s %s %s %s\n' "$tmp" "$tmp/work/Incursion/tools/finish_bead.sh" \
        "$tmp/work/master-checkout" "$tmp/bin"
}

# Give the throwaway repo's bead two acceptance criteria (inc-v4xe).
selftest_two_ac() {
    printf '[{"id":"inc-slftst","status":"open","description":"## Acceptance Criteria\\n- alpha works\\n- beta works\\n","notes":""}]\n' \
        >"$1/beads/inc-slftst.json"
}

selftest() {
    local out status

    # inc-bs4q: pin every load_guard.sh input to calm, whatever the caller
    # exported, and keep its log out of the shared checkout.
    unset INCURSION_LOAD_GUARD_OFF
    export INCURSION_LOAD_GUARD_FAKE_LOAD=0 INCURSION_LOAD_GUARD_FAKE_NCPU=10 \
        INCURSION_LOAD_GUARD_FAKE_PRESSURE=0 \
        INCURSION_LOAD_GUARD_LOG=/dev/null

    out="$("$SCRIPT" 2>&1)"; status=$?
    [ "$status" -eq 1 ] || { echo "SELFTEST FAIL: no argument returned $status, expected 1"; return 1; }

    out="$("$SCRIPT" not-a-bead-id 2>&1)"; status=$?
    [ "$status" -eq 1 ] || { echo "SELFTEST FAIL: malformed id returned $status, expected 1"; return 1; }
    case "$out" in *"is not a bead id"*) ;; *) echo "SELFTEST FAIL: malformed id said: $out"; return 1;; esac

    # inc-1boo: is_bead_id accepts any number of dotted numeric suffixes, and
    # still refuses malformed ids. Called directly so nothing is landed.
    local id
    for id in inc-tek.8.3 inc-a.1.2.3; do
        is_bead_id "$id" || { echo "SELFTEST FAIL: '$id' was not a bead id"; return 1; }
    done
    for id in inc-tek. inc-tek..3 inc-tek.8.a INC-tek; do
        is_bead_id "$id" && { echo "SELFTEST FAIL: '$id' was accepted as a bead id"; return 1; }
    done

    out="$("$SCRIPT" inc-zzzzzz 2>&1)"; status=$?
    [ "$status" -eq 1 ] || { echo "SELFTEST FAIL: unknown branch returned $status, expected 1"; return 1; }
    case "$out" in *"no branch"*) ;; *) echo "SELFTEST FAIL: unknown branch said: $out"; return 1;; esac

    # STEP 5's dirty check on the shared checkout's master worktree, all three
    # verdicts. Each case gets its own throwaway repo, since a landing that
    # succeeds destroys the bead branch and worktree it used.
    local tmp copy masterco bindir line

    line="$(selftest_merge_repo)" || { echo "SELFTEST FAIL: could not build the merge-dirty repo (untracked case)"; return 1; }
    read -r tmp copy masterco bindir <<<"$line"
    echo stray >"$masterco/unrelated-untracked.txt"
    out="$(PATH="$bindir:$PATH" INCURSION_FINISH_GATE=true "$copy" inc-slftst 2>&1)"; status=$?
    rm -rf "$tmp"
    [ "$status" -eq 0 ] || { echo "SELFTEST FAIL: an untracked file in master's worktree refused the merge: $out"; return 1; }
    case "$out" in *"Landed."*) ;; *) echo "SELFTEST FAIL: untracked-file case did not land: $out"; return 1;; esac

    # base.txt is deliberately non-.md, so this still exercises the (a) refusal
    # from inc-oe6h's split: a dirty tracked path that is not documentation
    # refuses exactly as before, whether or not the bead touches it.
    line="$(selftest_merge_repo)" || { echo "SELFTEST FAIL: could not build the merge-dirty repo (tracked case)"; return 1; }
    read -r tmp copy masterco bindir <<<"$line"
    echo changed >"$masterco/base.txt"
    out="$(PATH="$bindir:$PATH" INCURSION_FINISH_GATE=true "$copy" inc-slftst 2>&1)"; status=$?
    rm -rf "$tmp"
    [ "$status" -eq 1 ] || { echo "SELFTEST FAIL: a modified TRACKED file in master's worktree did not refuse, status $status: $out"; return 1; }
    case "$out" in *"REFUSED"*"is checked out at"*"uncommitted"*"tracked"*) ;; *) echo "SELFTEST FAIL: tracked-file case said: $out"; return 1;; esac

    line="$(selftest_merge_repo)" || { echo "SELFTEST FAIL: could not build the merge-dirty repo (collision case)"; return 1; }
    read -r tmp copy masterco bindir <<<"$line"
    echo collide >"$masterco/bead-work.txt"
    out="$(PATH="$bindir:$PATH" INCURSION_FINISH_GATE=true "$copy" inc-slftst 2>&1)"; status=$?
    rm -rf "$tmp"
    [ "$status" -eq 1 ] || { echo "SELFTEST FAIL: an untracked file colliding with the merge did not stop the run, status $status: $out"; return 1; }
    case "$out" in *"does not merge cleanly"*) ;; *) echo "SELFTEST FAIL: collision case said: $out"; return 1;; esac

    # inc-oe6h Case 1: an uncommitted edit to a tracked .md path the bead does
    # NOT touch is allowed through -- it must land, and the edit must still be
    # there afterwards, uncommitted and byte-identical.
    line="$(selftest_merge_repo)" || { echo "SELFTEST FAIL: could not build the merge-dirty repo (doc-allowed case)"; return 1; }
    read -r tmp copy masterco bindir <<<"$line"
    echo "local docs edit" >>"$masterco/DOCS.md"
    want_sum="$(shasum -a 256 "$masterco/DOCS.md" | awk '{print $1}')"
    out="$(PATH="$bindir:$PATH" INCURSION_FINISH_GATE=true "$copy" inc-slftst 2>&1)"; status=$?
    if [ "$status" -ne 0 ]; then
        echo "SELFTEST FAIL: an uncommitted .md edit the bead does not touch refused the merge, status $status: $out"
        rm -rf "$tmp"; return 1
    fi
    case "$out" in *"Landed."*) ;; *) echo "SELFTEST FAIL: doc-allowed case did not land: $out"; rm -rf "$tmp"; return 1;; esac
    got_sum="$(shasum -a 256 "$masterco/DOCS.md" | awk '{print $1}')"
    [ "$got_sum" = "$want_sum" ] || { echo "SELFTEST FAIL: doc-allowed case changed DOCS.md's content"; rm -rf "$tmp"; return 1; }
    got_dirty="$(git -C "$masterco" status --porcelain --untracked-files=no -- DOCS.md)"
    [ -n "$got_dirty" ] || { echo "SELFTEST FAIL: doc-allowed case left DOCS.md committed instead of uncommitted"; rm -rf "$tmp"; return 1; }
    rm -rf "$tmp"

    # inc-oe6h Case 3: an uncommitted edit to a tracked .md path the bead ALSO
    # touches is refused BEFORE the merge, names the path, and leaves master
    # exactly where it was.
    line="$(selftest_merge_repo)" || { echo "SELFTEST FAIL: could not build the merge-dirty repo (doc-conflict case)"; return 1; }
    read -r tmp copy masterco bindir <<<"$line"
    bead_wt="$tmp/work/Incursion-inc-slftst"
    echo "bead also edits docs" >>"$bead_wt/DOCS.md"
    git -C "$bead_wt" commit -q -am "bead touches DOCS.md" \
        || { echo "SELFTEST FAIL: could not extend the bead branch (doc-conflict case)"; rm -rf "$tmp"; return 1; }
    echo "local docs edit" >>"$masterco/DOCS.md"
    before_head="$(git -C "$masterco" rev-parse HEAD)"
    out="$(PATH="$bindir:$PATH" INCURSION_FINISH_GATE=true "$copy" inc-slftst 2>&1)"; status=$?
    after_head="$(git -C "$masterco" rev-parse HEAD)"
    rm -rf "$tmp"
    [ "$status" -eq 1 ] || { echo "SELFTEST FAIL: an uncommitted .md edit the bead ALSO touches did not refuse, status $status: $out"; return 1; }
    case "$out" in *"REFUSED"*"DOCS.md"*) ;; *) echo "SELFTEST FAIL: doc-conflict case said: $out"; return 1;; esac
    [ "$before_head" = "$after_head" ] || { echo "SELFTEST FAIL: doc-conflict case moved master despite refusing"; return 1; }

    # inc-oe6h Case 4: a STAGED rename that turns a non-doc path into a
    # doc-looking one (git mv src/Foo.cpp notes.md) must still refuse with
    # the ORIGINAL message. Only checking the new name would let a code
    # file's removal ride through as "a doc edit".
    line="$(selftest_merge_repo)" || { echo "SELFTEST FAIL: could not build the merge-dirty repo (rename case)"; return 1; }
    read -r tmp copy masterco bindir <<<"$line"
    git -C "$masterco" mv src/Foo.cpp notes.md \
        || { echo "SELFTEST FAIL: could not stage the rename (rename case)"; rm -rf "$tmp"; return 1; }
    before_head="$(git -C "$masterco" rev-parse HEAD)"
    out="$(PATH="$bindir:$PATH" INCURSION_FINISH_GATE=true "$copy" inc-slftst 2>&1)"; status=$?
    after_head="$(git -C "$masterco" rev-parse HEAD)"
    rm -rf "$tmp"
    [ "$status" -eq 1 ] || { echo "SELFTEST FAIL: a rename hiding a non-.md ORIG_PATH did not refuse, status $status: $out"; return 1; }
    case "$out" in *"REFUSED"*"uncommitted tracked changes"*"Foo.cpp"*) ;; *) echo "SELFTEST FAIL: rename case said: $out"; return 1;; esac
    [ "$before_head" = "$after_head" ] || { echo "SELFTEST FAIL: rename case moved master despite refusing"; return 1; }

    # inc-v4xe STEP 2b: a bead with two criteria needs AC1 and AC2 lines.
    line="$(selftest_merge_repo bare)" || { echo "SELFTEST FAIL: could not build the repo (ac-missing case)"; return 1; }
    read -r tmp copy masterco bindir <<<"$line"
    selftest_two_ac "$tmp"
    before_head="$(git -C "$masterco" rev-parse HEAD)"
    out="$(PATH="$bindir:$PATH" INCURSION_FINISH_GATE=true "$copy" inc-slftst 2>&1)"; status=$?
    after_head="$(git -C "$masterco" rev-parse HEAD)"
    rm -rf "$tmp"
    [ "$status" -eq 1 ] || { echo "SELFTEST FAIL: missing AC lines did not refuse, status $status: $out"; return 1; }
    case "$out" in *AC1*AC2*) ;; *) echo "SELFTEST FAIL: ac-missing case said: $out"; return 1;; esac
    [ "$before_head" = "$after_head" ] || { echo "SELFTEST FAIL: ac-missing case moved master despite refusing"; return 1; }

    line="$(selftest_merge_repo)" || { echo "SELFTEST FAIL: could not build the repo (ac-present case)"; return 1; }
    read -r tmp copy masterco bindir <<<"$line"
    selftest_two_ac "$tmp"
    git -C "$tmp/work/Incursion-inc-slftst" commit -q --allow-empty \
        -m "evidence (inc-slftst)" -m "AC1: observed alpha in a seeded run" -m "AC2: observed beta in a seeded run" \
        || { echo "SELFTEST FAIL: could not extend the bead branch (ac-present case)"; rm -rf "$tmp"; return 1; }
    out="$(PATH="$bindir:$PATH" INCURSION_FINISH_GATE=true "$copy" inc-slftst 2>&1)"; status=$?
    rm -rf "$tmp"
    [ "$status" -eq 0 ] || { echo "SELFTEST FAIL: AC lines present did not land, status $status: $out"; return 1; }
    case "$out" in *"Landed."*) ;; *) echo "SELFTEST FAIL: ac-present case did not land: $out"; return 1;; esac

    # inc-b7itc: with INCURSION_BASE_BRANCH unset, the recorded incursionBase is
    # the landing base. The bead branch is recorded against epicx, so it must land
    # on epicx and leave master where it was.
    line="$(selftest_merge_repo)" || { echo "SELFTEST FAIL: could not build the repo (recorded-base case)"; return 1; }
    read -r tmp copy masterco bindir <<<"$line"
    git -C "$tmp/work/Incursion" branch epicx master || { rm -rf "$tmp"; return 1; }
    git -C "$tmp/work/Incursion" config branch.inc-slftst.incursionBase epicx || { rm -rf "$tmp"; return 1; }
    before_head="$(git -C "$tmp/work/Incursion" rev-parse master)"
    out="$(env -u INCURSION_BASE_BRANCH PATH="$bindir:$PATH" INCURSION_FINISH_GATE=true "$copy" inc-slftst 2>&1)"; status=$?
    after_head="$(git -C "$tmp/work/Incursion" rev-parse master)"
    rm -rf "$tmp"
    [ "$status" -eq 0 ] || { echo "SELFTEST FAIL: recorded-base case did not land, status $status: $out"; return 1; }
    case "$out" in *"is on epicx at"*) ;; *) echo "SELFTEST FAIL: recorded-base case did not land on epicx: $out"; return 1;; esac
    [ "$before_head" = "$after_head" ] || { echo "SELFTEST FAIL: recorded-base case moved master"; return 1; }

    # inc-ut6bb: a bead with no criteria is refused at STEP 2b, and master stays put.
    line="$(selftest_merge_repo bare)" || { echo "SELFTEST FAIL: could not build the repo (no-criteria case)"; return 1; }
    read -r tmp copy masterco bindir <<<"$line"
    before_head="$(git -C "$masterco" rev-parse HEAD)"
    out="$(PATH="$bindir:$PATH" INCURSION_FINISH_GATE=true "$copy" inc-slftst 2>&1)"; status=$?
    after_head="$(git -C "$masterco" rev-parse HEAD)"
    rm -rf "$tmp"
    [ "$status" -eq 1 ] || { echo "SELFTEST FAIL: a bead with no criteria did not refuse, status $status: $out"; return 1; }
    case "$out" in *"has no acceptance criteria"*) ;; *) echo "SELFTEST FAIL: no-criteria case said: $out"; return 1;; esac
    [ "$before_head" = "$after_head" ] || { echo "SELFTEST FAIL: no-criteria case moved master despite refusing"; return 1; }

    line="$(selftest_merge_repo)" || { echo "SELFTEST FAIL: could not build the repo (bd-fails case)"; return 1; }
    read -r tmp copy masterco bindir <<<"$line"
    rm -f "$tmp/beads/inc-slftst.json"
    before_head="$(git -C "$masterco" rev-parse HEAD)"
    out="$(PATH="$bindir:$PATH" INCURSION_FINISH_GATE=true "$copy" inc-slftst 2>&1)"; status=$?
    after_head="$(git -C "$masterco" rev-parse HEAD)"
    rm -rf "$tmp"
    [ "$status" -eq 2 ] || { echo "SELFTEST FAIL: a failing bd did not give exit 2, status $status: $out"; return 1; }
    [ "$before_head" = "$after_head" ] || { echo "SELFTEST FAIL: bd-fails case moved master"; return 1; }

    # inc-bs4q: the guard pinned to overload refuses with the overload message.
    line="$(selftest_merge_repo)" || { echo "SELFTEST FAIL: could not build the repo (overload case)"; return 1; }
    read -r tmp copy masterco bindir <<<"$line"
    before_head="$(git -C "$masterco" rev-parse HEAD)"
    out="$(PATH="$bindir:$PATH" INCURSION_FINISH_GATE=true INCURSION_LOAD_GUARD_FAKE_PRESSURE=3 "$copy" inc-slftst 2>&1)"; status=$?
    after_head="$(git -C "$masterco" rev-parse HEAD)"
    rm -rf "$tmp"
    [ "$status" -eq 2 ] || { echo "SELFTEST FAIL: overload did not give exit 2, status $status: $out"; return 1; }
    case "$out" in *"machine is under memory pressure"*) ;; *) echo "SELFTEST FAIL: overload case said: $out"; return 1;; esac
    [ "$before_head" = "$after_head" ] || { echo "SELFTEST FAIL: overload case moved master"; return 1; }

    # inc-bs4q: a missing guard is "could not run", never "overloaded".
    line="$(selftest_merge_repo)" || { echo "SELFTEST FAIL: could not build the repo (guard-missing case)"; return 1; }
    read -r tmp copy masterco bindir <<<"$line"
    rm -f "$tmp/work/Incursion/tools/load_guard.sh"
    before_head="$(git -C "$masterco" rev-parse HEAD)"
    out="$(PATH="$bindir:$PATH" INCURSION_FINISH_GATE=true "$copy" inc-slftst 2>&1)"; status=$?
    after_head="$(git -C "$masterco" rev-parse HEAD)"
    rm -rf "$tmp"
    [ "$status" -eq 2 ] || { echo "SELFTEST FAIL: a missing guard did not give exit 2, status $status: $out"; return 1; }
    case "$out" in *"load guard could not run"*"exit 127"*) ;; *) echo "SELFTEST FAIL: guard-missing case said: $out"; return 1;; esac
    case "$out" in *"memory pressure"*) echo "SELFTEST FAIL: guard-missing case called it overload: $out"; return 1;; esac
    [ "$before_head" = "$after_head" ] || { echo "SELFTEST FAIL: guard-missing case moved master"; return 1; }

    echo "SELFTEST PASS"
    return 0
}

if [ "${1:-}" = "--selftest" ]; then
    selftest
    exit $?
fi

# Process machinery runs from the shared checkout (inc-x604). Each worktree
# carries the tools/ it was made with, so a landing started from an old one would
# skip the load guard and STEP 2b. A copy that is not the shared checkout's hands
# the run over before it does any work, before the lock. INCURSION_FINISH_HANDED_OVER
# stops a loop. --selftest returned above: it must test the copy under edit.
ROOT_PHYS="$(cd "$ROOT" && pwd -P)"
SHARED_PHYS="$(cd "$SHARED" 2>/dev/null && pwd -P)"
if [ "$ROOT_PHYS" != "$SHARED_PHYS" ] && [ -z "${INCURSION_FINISH_HANDED_OVER:-}" ]; then
    [ -x "$SHARED/tools/finish_bead.sh" ] \
        || cannot "$SHARED/tools/finish_bead.sh is missing or not executable; cannot hand the landing over"
    echo "=== finish_bead: handing over to $SHARED/tools/finish_bead.sh (this copy is $ROOT) ==="
    INCURSION_FINISH_HANDED_OVER=1 exec "$SHARED/tools/finish_bead.sh" "$@"
fi

BEAD="${1:-}"
RUN_GATE=1
[ "${2:-}" = "--no-gate" ] && RUN_GATE=0

[ -n "$BEAD" ] || die "usage: tools/finish_bead.sh <bead-id> [--no-gate]
Land a finished bead on its base branch and delete its branch and worktree."

is_bead_id "$BEAD" || die "REFUSED: '$BEAD' is not a bead id."

# inc-b7itc: same config key tools/check_landed_files.py and tools/merge_landed.py read.
if [ -n "${INCURSION_BASE_BRANCH:-}" ]; then
    BASE_BRANCH="$INCURSION_BASE_BRANCH"
else
    RECORDED_BASE="$(git -C "$SHARED" config --get "branch.$BEAD.incursionBase" 2>/dev/null)"
    [ -z "$RECORDED_BASE" ] || BASE_BRANCH="$RECORDED_BASE"
fi


# A landing holds a lock for its base branch, so two landings onto the SAME base
# branch serialise -- each merges into a base the other is no longer changing --
# while landings onto DIFFERENT bases (master vs an epic branch) never block each
# other. A directory is the lock (mkdir is atomic; macOS has no flock). The
# holder is dead when its pid is gone, or reused, or it died between mkdir and
# write and left the dir older than 60 s. inc-1npn.
# Waiters queue first-come, first-served per base: a waiter takes a numbered
# ticket dir in $LOCK_KEY.queue, and only the lowest live ticket may try the
# lock. A landing already waiting under the pre-inc-7sx7t code holds no ticket
# and may still grab a free lock, once, until it has finished. inc-7sx7t.
LOCK_KEY="$(printf '%s' "$BASE_BRANCH" | tr '/' '_')"
[ -d "$SHARED/.git" ] || cannot "$SHARED/.git is not a directory; cannot place the landing lock under it"
LOCK_PARENT="$SHARED/.git/finish-bead-locks"
LOCK_DIR="$LOCK_PARENT/$LOCK_KEY.lock"
QUEUE_DIR="$LOCK_PARENT/$LOCK_KEY.queue"
TICKET=""
LOCK_HELD=0
LOCK_SIG=""


# inc-knbz5: LANDINGS BATCH. Every step that needs no place in the queue (STEP 1
# to 4c) runs first, beside other landings, with no lock. A bead that passes
# takes a ticket. When the lock frees, the head waiter takes it and leads a
# batch: every bead holding a live ticket then, in ticket order. The leader
# merges the batch into the base's batch tree, runs the landing gate ONCE on it, and
# moves the base to the batch tip. Each bead's own process sees its bead on the
# base and runs STEP 6 and 7 itself. A red batch falls back to today's path:
# each bead, in ticket order, takes the lock in turn, merges the base as it then
# stands, runs the gate alone, and lands or stops alone. A bead whose merge
# conflicts in the batch is dropped from it and stops as STEP 3 stops.
# A bead's ticket dir holds the leader's word on it in `result`:
# `landed <sha> <leader>`, `dropped <why>`, or `fallback`. A leader killed
# mid-batch writes nothing more: the next head clears the stale lock and leads
# a new batch. INCURSION_FINISH_BATCH=0 runs today's path alone: the gate under
# the lock, one bead at a time (the queue checks in tools/check_finish_bead_lock.sh
# drive it).
BATCHING="${INCURSION_FINISH_BATCH:-1}"
WORKTREE="$WORKTREE_PARENT/$WORKTREE_PREFIX$BEAD"
GATE_PHASE=solo     # prequeue | batch | solo: what the gate under way is for
SCRATCH=""
BATCH_TREE=""
MERGED=""
ROLE=""
WAITED=0
SAID=""

# Hung-landing guard (inc-7sx7t): a sidecar that alerts once, in this bead's
# worktree, when the landing runs 2x past the gate's predicted time. It never
# signals or waits on the landing and exits when this process is gone.
WATCH_PID=""
start_hung_watch() {
    python3 "$ROOT/tools/slow_check_watch.py" --hung-landing "$BEAD" "$BASE_BRANCH" "$$" \
        "$SHARED" "$WORKTREE_PARENT/$WORKTREE_PREFIX$BEAD" </dev/null >/dev/null 2>&1 &
    WATCH_PID=$!
}

stop_hung_watch() {
    [ -n "$WATCH_PID" ] && kill "$WATCH_PID" 2>/dev/null
    WATCH_PID=""
}

drop_lock() { # give the lock back before this landing ends
    stop_hung_watch
    [ "$LOCK_HELD" -eq 1 ] || return 0
    [ "$(cat "$LOCK_DIR/pid" 2>/dev/null)" = "$$" ] && rm -rf "$LOCK_DIR"
    LOCK_HELD=0
    return 0
}

drop_ticket() {
    [ -n "$TICKET" ] && rm -rf "$QUEUE_DIR/$TICKET"
    TICKET=""
    return 0
}

# The batch tree is persistent (inc-knbz5): it keeps its build objects for the next
# batch, and the next batch resets it. Nothing here removes it.
remove_batch_tree() {
    BATCH_TREE=""
    return 0
}

release_lock() {
    [ -n "$WATCH_PID" ] && kill "$WATCH_PID" 2>/dev/null
    # This process's own ticket never outlives it (kill -9 aside: the dead-ticket
    # rule in acquire_lock removes that one).
    [ -n "$TICKET" ] && rm -rf "$QUEUE_DIR/$TICKET"
    # The batch tree stays (inc-knbz5); a tree left mid-merge by a signal is reset by the next batch.
    BATCH_TREE=""
    [ -n "$SCRATCH" ] && git -C "$SHARED" worktree remove --force "$SCRATCH" >/dev/null 2>&1
    # Only the process that still owns the lock may remove it: a waiter that
    # judged this lock stale and recreated it must not have it deleted here.
    [ "$LOCK_HELD" -eq 1 ] || return 0
    [ "$(cat "$LOCK_DIR/pid" 2>/dev/null)" = "$$" ] || return 0
    rm -rf "$LOCK_DIR"
}

lock_holder_dead() { # lock_holder_dead <pid> <started> [dir] -> 0 dead, 1 alive
    # dir is the lock or ticket dir whose mtime the age rule reads.
    local pid="$1" started="$2" dir="${3:-$LOCK_DIR}" now
    if [ -n "$pid" ]; then
        # A pid that no longer exists is gone at once, started or not.
        kill -0 "$pid" 2>/dev/null || return 0
        # A live pid with an EMPTY started means acquire_lock is still writing
        # the lock (pid is written first, started last), so lstart must NOT be
        # compared -- "" never equals a real lstart, which would judge a live
        # holder dead and let two landings run at once. Fall through to the age
        # rule instead. inc-1npn.
        if [ -n "$started" ]; then
            [ "$(ps -o lstart= -p "$pid" 2>/dev/null)" = "$started" ] || return 0
            return 1
        fi
    fi
    # No pid file, or a pid with no recorded start yet: the holder died (or is
    # still mid-write) ONLY once the dir is old enough that no live holder
    # could still be writing. A younger one is treated as alive, so a waiter
    # never steals a fresh lock.
    now="$(date +%s)"
    if [ $((now - $(stat -f %m "$dir" 2>/dev/null || echo "$now"))) -gt 60 ]; then
        return 0
    fi
    return 1
}

queue_list() { # ticket names, lowest first
    ls "$QUEUE_DIR" 2>/dev/null | sort # queue-order
}

# take_ticket: mkdir is atomic, so no two waiters share a number and no counter
# lock is needed. INT/TERM are deferred across the claim, as for the lock. inc-7sx7t.
take_ticket() {
    local last n t
    mkdir -p "$QUEUE_DIR" || cannot "could not create $QUEUE_DIR"
    trap 'LOCK_SIG=130' INT
    trap 'LOCK_SIG=143' TERM
    last="$(ls "$QUEUE_DIR" 2>/dev/null | sort | tail -n 1)"
    n=$((10#${last:-0}))
    while true; do
        n=$((n + 1))
        t="$(printf '%010d' "$n")"
        if mkdir "$QUEUE_DIR/$t" 2>/dev/null; then
            TICKET="$t"
            break
        fi
    done
    printf '%s\n' "$$" > "$QUEUE_DIR/$TICKET/pid"
    [ "$RUN_GATE" -eq 1 ] || : > "$QUEUE_DIR/$TICKET/nogate"
    printf '%s\n' "$BEAD" > "$QUEUE_DIR/$TICKET/bead"
    ps -o lstart= -p "$$" > "$QUEUE_DIR/$TICKET/started"
    : > "$QUEUE_DIR/$TICKET/ready"   # last: a leader reads only a ticket that has it
    trap 'exit 130' INT
    trap 'exit 143' TERM
    [ -n "$LOCK_SIG" ] && exit "$LOCK_SIG"
    return 0
}

# queue_scan: remove every dead ticket (any waiter may), then set QPOS to the
# number of live tickets ahead of this one and QBEHIND to the bead just ahead.
queue_scan() {
    local t tp tb ts
    QPOS=0
    QBEHIND=""
    for t in $(queue_list); do
        tp="$(cat "$QUEUE_DIR/$t/pid" 2>/dev/null)"
        tb="$(cat "$QUEUE_DIR/$t/bead" 2>/dev/null)"
        ts="$(cat "$QUEUE_DIR/$t/started" 2>/dev/null)"
        if [ "$t" != "$TICKET" ] && lock_holder_dead "$tp" "$ts" "$QUEUE_DIR/$t"; then
            rm -rf "$QUEUE_DIR/$t"
            continue
        fi
        [ "$t" = "$TICKET" ] && return 0
        QPOS=$((QPOS + 1))
        QBEHIND="${tb:-?} (pid ${tp:-?})"
    done
    # Own ticket not found: a waiter's stale rm -rf raced a recreated number and
    # deleted it. Take a new ticket and rescan, else later arrivals count as ahead.
    if [ -n "$TICKET" ]; then
        take_ticket
        queue_scan
    fi
    return 0
}

# claim_lock <drop-ticket|keep-ticket> -> 0 the lock is ours, 1 it is not.
# Defer INT/TERM across the critical section: a signal landing between mkdir
# taking the dir and LOCK_HELD=1 used to exit with the dir left behind, since
# release_lock only removes a dir it knows it owns. Record the signal instead,
# finish claiming the lock, then act on it. inc-fdkz.
claim_lock() {
    trap 'LOCK_SIG=130' INT
    trap 'LOCK_SIG=143' TERM
    if mkdir "$LOCK_DIR" 2>/dev/null; then
        LOCK_HELD=1
        printf '%s\n' "$$" > "$LOCK_DIR/pid"
        printf '%s\n' "$BEAD" > "$LOCK_DIR/bead"
        ps -o lstart= -p "$$" > "$LOCK_DIR/started"
        if [ "${1:-}" = drop-ticket ] && [ -n "$TICKET" ]; then
            rm -rf "$QUEUE_DIR/$TICKET"
            TICKET=""
        fi
        start_hung_watch
        trap 'exit 130' INT
        trap 'exit 143' TERM
        [ -n "$LOCK_SIG" ] && exit "$LOCK_SIG"
        return 0
    fi
    trap 'exit 130' INT
    trap 'exit 143' TERM
    [ -n "$LOCK_SIG" ] && exit "$LOCK_SIG"
    return 1
}

# wait_turn <drop-ticket|keep-ticket> -> 0 the lock was claimed, 1 not yet
# (slept, or cleared a stale lock and wants another turn at once).
wait_turn() {
    local holder_pid holder_bead holder_started
    queue_scan
    holder_pid="$(cat "$LOCK_DIR/pid" 2>/dev/null)"
    holder_bead="$(cat "$LOCK_DIR/bead" 2>/dev/null)"
    holder_started="$(cat "$LOCK_DIR/started" 2>/dev/null)"
    if [ "$QPOS" -eq 0 ]; then
        if claim_lock "$1"; then
            return 0
        fi
        if lock_holder_dead "$holder_pid" "$holder_started"; then
            # Only the head ticket clears a stale lock, and one head exists at
            # a time, so two waiters cannot clear the same lock. inc-7sx7t.
            echo "finish_bead: clearing a stale landing lock on $BASE_BRANCH left by ${holder_bead:-?} (pid ${holder_pid:-?})"
            rm -rf "$LOCK_DIR"
            return 1
        fi
        QBEHIND="${holder_bead:-?} (pid ${holder_pid:-?})"
        if [ "$WAITED" -eq 0 ]; then
            echo "finish_bead: ${holder_bead:-?} is landing on $BASE_BRANCH (pid ${holder_pid:-?}); waiting for it to finish."
        fi
    fi
    if [ "$SAID" != "$QPOS $QBEHIND" ]; then
        echo "finish_bead: waiting on $BASE_BRANCH: position $((QPOS + 1)), behind ${QBEHIND}."
        SAID="$QPOS $QBEHIND"
    fi
    WAITED=1
    sleep "${INCURSION_FINISH_LOCK_POLL:-5}"
    return 1
}

acquire_lock() { # today's path: one bead, the whole landing under the lock
    mkdir -p "$LOCK_PARENT" || cannot "could not create $LOCK_PARENT"
    take_ticket
    WAITED=0
    SAID=""
    until wait_turn drop-ticket; do :; done
    [ "$WAITED" -eq 0 ] || echo "finish_bead: lock on $BASE_BRANCH acquired."
    return 0
}

ticket_result_set() { # ticket_result_set <ticket dir> <text>; a gone ticket is no error
    [ -d "$1" ] || return 0
    printf '%s\n' "$2" > "$1/result.tmp.$$" 2>/dev/null && mv -f "$1/result.tmp.$$" "$1/result" 2>/dev/null
    rm -f "$1/result.tmp.$$"
    return 0
}

# batch_peek: 0 when $BEAD is on the base (LANDED_SHA, LANDED_BY set), 1 when it
# is not yet. A bead the leader dropped stops here, as STEP 3 stops on a conflict.
LANDED_SHA=""
LANDED_BY=""
batch_peek() {
    local line kind a b c
    line="$(cat "$QUEUE_DIR/$TICKET/result" 2>/dev/null)"
    if git -C "$SHARED" merge-base --is-ancestor "$BEAD" "$BASE_BRANCH" 2>/dev/null; then
        read -r a b c <<<"$line"
        LANDED_SHA=""; LANDED_BY=""
        if [ "$a" = landed ]; then LANDED_SHA="$b"; LANDED_BY="$c"; fi
        return 0
    fi
    read -r kind _ <<<"$line"
    if [ "$kind" = dropped ]; then
        drop_ticket
        die "STOPPED: $BASE_BRANCH does not merge cleanly with $BEAD: it conflicts with a bead that
landed in front of it. Nothing has reached $BASE_BRANCH for $BEAD, and its branch and
worktree are intact. Bring $BASE_BRANCH in and resolve it in $WORKTREE, then run this again:
  git -C \"$WORKTREE\" merge $BASE_BRANCH"
    fi
    return 1
}

enter_queue() {
    echo "finish_bead: $BEAD passed its checks; taking a place in the landing queue on $BASE_BRANCH."
    mkdir -p "$LOCK_PARENT" || cannot "could not create $LOCK_PARENT"
    take_ticket
}

# batch_wait: wait in the queue. Sets ROLE: landed (a leader put $BEAD on the base),
# lead (the lock is ours with a batch to lead), or fallback (a red batch sent
# $BEAD to land alone, and the lock is ours).
batch_wait() {
    local line kind
    WAITED=0
    SAID=""
    ROLE=""
    while true; do
        if batch_peek; then
            drop_ticket
            ROLE=landed
            return 0
        fi
        if wait_turn keep-ticket; then
            # The lock is ours now, so no leader is still writing to this ticket.
            if batch_peek; then
                drop_lock
                drop_ticket
                ROLE=landed
                return 0
            fi
            line="$(cat "$QUEUE_DIR/$TICKET/result" 2>/dev/null)"
            read -r kind _ <<<"$line"
            if [ "$kind" = fallback ]; then
                drop_ticket
                ROLE=fallback
            else
                ROLE=lead
            fi
            return 0
        fi
    done
}

trap release_lock EXIT
trap 'exit 130' INT
trap 'exit 143' TERM


# One check, before any work: a machine under memory pressure makes a correct gate
# look red (inc-g9wz, inc-xn7g, inc-fdkz). Refuse rather than wait; the EXIT
# trap above releases the lock. inc-rwha.
step_guard() {
if [ "${INCURSION_LOAD_GUARD_OFF:-}" = "1" ]; then
    echo "finish_bead: load guard bypassed by INCURSION_LOAD_GUARD_OFF=1"
    _row="$(date -u +%Y-%m-%dT%H:%M:%SZ) bypass INCURSION_LOAD_GUARD_OFF=1 caller=finish_bead.sh cwd=$(pwd)"
    load_guard_log_bypass "$_row" \
        || echo "finish_bead: WARNING: could not append to $(load_guard_log_path)" >&2
else
    # inc-bs4q: only load_guard.sh exit 2 (memory pressure) means overload. Any other non-zero
    # exit (127 for a missing file) means the guard could not run.
    "$ROOT/tools/load_guard.sh"; _guard=$?
    if [ "$_guard" -eq 2 ]; then
        cannot "the machine is under memory pressure, so the gate would measure memory, not the bead.
Nothing reached $BASE_BRANCH. Retry when memory pressure drops."
    elif [ "$_guard" -ne 0 ]; then
        cannot "the load guard could not run (tools/load_guard.sh exit $_guard).
Nothing reached $BASE_BRANCH."
    fi
fi
}

step_branch_checks() {

git -C "$SHARED" show-ref --verify --quiet "refs/heads/$BEAD" \
    || die "REFUSED: there is no branch $BEAD.
Nothing to land. tools/worktree.sh $BEAD starts one."

WORKTREE="$WORKTREE_PARENT/$WORKTREE_PREFIX$BEAD"
[ -d "$WORKTREE" ] || die "REFUSED: branch $BEAD has no worktree at $WORKTREE.
Restore it before landing, so the gate runs against the tree the work was done in:
  git worktree add \"$WORKTREE\" $BEAD"
}

step_1_2_2b() {
# STEP 1. The branch must carry every intended change. A file left uncommitted
# in the worktree is destroyed with the worktree, so this refuses rather than
# silently discarding somebody's afternoon.
DIRTY="$(git -C "$WORKTREE" status --porcelain)"
[ -z "$DIRTY" ] || die "REFUSED: $WORKTREE is not clean:

$DIRTY

Commit what belongs to $BEAD, or remove what does not. Removing the worktree
would destroy anything left here, so this stops instead.

A reproduction -- the key script, the seed, the options file, the command --
belongs in tools/, committed with the bead. A specimen -- a screen dump, a log,
a save, a crash report -- belongs in docs/evidence/$BEAD/ in the shared checkout
at $SHARED, untracked and never inside a worktree."

# STEP 2. There must be something to land.
AHEAD="$(git -C "$SHARED" rev-list --count "$BASE_BRANCH..$BEAD" 2>/dev/null)"
[ -n "$AHEAD" ] || cannot "could not count commits between $BASE_BRANCH and $BEAD"
[ "$AHEAD" -gt 0 ] || die "REFUSED: $BEAD has no commits that $BASE_BRANCH lacks.
Either the work is not committed, or it already landed. Nothing to do."

# STEP 2b (inc-v4xe). Every acceptance criterion needs an AC<n>: line. Runs
# with or without --no-gate; there is no bypass.
"$ROOT/tools/check_bead_evidence.py" "$BEAD" "$BASE_BRANCH" --repo "$SHARED"
_inc_evidence=$?
if [ "$_inc_evidence" -eq 1 ]; then
    die "REFUSED: $BEAD lacks evidence for its acceptance criteria (see above).
Nothing reached $BASE_BRANCH. Put each 'AC<n>: <evidence>' line in the message
of a commit on the branch whose subject names $BEAD (git commit --amend, or a
new commit), then run this again."
elif [ "$_inc_evidence" -ne 0 ]; then
    cannot "tools/check_bead_evidence.py could not measure $BEAD (exit $_inc_evidence)"
fi
}

# inc-mhn1w: the ledger and landed-file merge drivers are repository config,
# not tracked. tools/worktree.sh sets them. Without them a ledger conflict stops
# the landing in a way the driver would have settled.
_inc_driver_missing() {
    local k
    for k in merge.landed.driver merge.landed-ledger.driver; do
        [ -n "$(git -C "$1" config --get "$k" 2>/dev/null)" ] || { echo "$k"; return 0; }
    done
    return 1
}

# inc-mhn1w: make the worktree ledger record the module. One sequence, used
# after the gate: plain check green -> demand it records the module -> else
# record. A break (plain check red) leaves the ledger untouched.
_inc_record_worktree_ledger() {
    local bin="$WORKTREE/incursion-headless" chk="$WORKTREE/tools/resource_order_check.py"
    INCURSION_ORDER_BIN="$bin" python3 "$chk" || return 0
    INCURSION_ORDER_BIN="$bin" python3 "$chk" --require-recorded && return 0
    INCURSION_ORDER_BIN="$bin" python3 "$chk" --record
}

choose_gate() { # choose_gate <base-ref> <head-ref>: sets CHOSEN_GATE, prints the verdict
    CHOSEN_GATE="$GATE_CMD"
    [ "$GATE_OVERRIDDEN" -eq 0 ] || return 0
    DOCS_VERDICT="$("$ROOT/tools/docs_only_change.sh" "$1" "$2" 2>&1)"
    case $? in
        0) echo "=== $DOCS_VERDICT ==="
           echo "=== gate scaled down: builds and the live tier cannot be reached by *.md ==="
           CHOSEN_GATE="tools/nightly_verify.sh --docs-only" ;;
        1) CHOSEN_GATE="tools/nightly_verify.sh --landing --reuse-pass" ;;
        *) echo "=== docs-only classifier could not measure; running the landing gate ==="
           echo "$DOCS_VERDICT" ;;
    esac
}

# run_gate <dir> <phase> <beads>: run $CHOSEN_GATE in <dir>. A gate the caller
# named (INCURSION_FINISH_GATE) also sees which phase and beads it serves; the
# default gate does not, because its pass record keys on the INCURSION_ variables.
run_gate() {
    echo "=== gate: $CHOSEN_GATE ==="
    # INCURSION_LANDING_VIA_SHARED is the marker nightly_verify.sh demands next to
    # a diff ref: a copy that predates the hand-over cannot set it. inc-x604.
    ( cd "$1" && export INCURSION_LANDING_DIFF_REF="$BASE_BRANCH" \
            INCURSION_LANDING_VIA_SHARED=1 INCURSION_RECORD_LEDGER=1 \
        && { [ "$GATE_OVERRIDDEN" -eq 0 ] || export INCURSION_FINISH_PHASE="$2" INCURSION_FINISH_BEADS="$3"; } \
        && eval "$CHOSEN_GATE" )
}

step_3_to_4c() {
# STEP 3. Bring master in FIRST, so the gate measures what master will actually
# have. A conflict stops here, with the branch and the worktree untouched apart
# from the merge git leaves in progress, which the message explains how to undo.
_inc_missing="$(_inc_driver_missing "$SHARED")" \
    && die "STOPPED: $SHARED has no git config $_inc_missing, so a ledger or landed-file
conflict would not merge by its driver. Run tools/worktree.sh $BEAD once to set the
merge drivers, then run this again. Nothing has reached $BASE_BRANCH."
BEHIND="$(git -C "$SHARED" rev-list --count "$BEAD..$BASE_BRANCH" 2>/dev/null)"
if [ "${BEHIND:-0}" -gt 0 ]; then
    echo "=== bringing $BASE_BRANCH ($BEHIND commit(s)) into $BEAD ==="
    if ! git -C "$WORKTREE" merge --no-edit "$BASE_BRANCH"; then
        die "STOPPED: $BASE_BRANCH does not merge cleanly into $BEAD.
Resolve it in $WORKTREE and run this again, or abandon the attempt with:
  git -C \"$WORKTREE\" merge --abort
Nothing has reached $BASE_BRANCH."
    fi
fi

# STEP 3a (inc-cjos0). Landing on anything but master (an epic): a stored value
# this branch added may now collide with a master value that STEP 3 just brought
# in. tools/move_branch_values.py moves the branch's own value to a free one. If
# it moved anything the working tree changed after the commit, so the landing
# stops and the change is committed on the bead branch first. Nobody edits the
# number by hand. On master the tool is not run. Exit 2 (could not measure)
# warns; STEP 3b's check_stored_values then judges.
if [ "$BASE_BRANCH" != "master" ] && [ -f "$WORKTREE/tools/move_branch_values.py" ]; then
    echo "=== moving colliding stored values (base $BASE_BRANCH) ==="
    _inc_mv_out="$( cd "$WORKTREE" && python3 tools/move_branch_values.py 2>&1 )"
    _inc_mv=$?
    printf '%s\n' "$_inc_mv_out"
    if [ "$_inc_mv" -eq 1 ]; then
        die "STOPPED: tools/move_branch_values.py refused on $BEAD (see above).
Nothing has reached $BASE_BRANCH. Fix it in $WORKTREE and run this again."
    elif [ "$_inc_mv" -ne 0 ]; then
        echo "=== stored-value move could not measure (exit $_inc_mv); continuing ==="
    else
        _inc_moved="$(printf '%s\n' "$_inc_mv_out" \
            | sed -n 's/^move_branch_values: moved \([0-9][0-9]*\) value.*/\1/p' | tail -1)"
        if [ "${_inc_moved:-0}" -gt 0 ]; then
            die "STOPPED: tools/move_branch_values.py moved $_inc_moved value(s) in $WORKTREE.
Commit the change on the $BEAD branch and run tools/finish_bead.sh $BEAD again.
Nothing has reached $BASE_BRANCH."
        fi
    fi
fi

# STEP 3b. The fast set, run in the worktree, for seconds of feedback before
# the gate. Exit 1 means a fast check failed, so the landing stops before the
# gate, matching STEP 4's refusal. Exit 2 (could not measure) warns and goes on.
if [ "${INCURSION_NO_FAST_CHECKS:-}" = "1" ]; then
    echo "=== fast checks SKIPPED (INCURSION_NO_FAST_CHECKS=1) ==="
else
    echo "=== fast checks ==="
    ( cd "$WORKTREE" && tools/fast_checks.sh )
    _inc_fast=$?
    if [ "$_inc_fast" -eq 1 ]; then
        die "STOPPED: a fast check failed in STEP 3b on $BEAD.
Nothing has reached $BASE_BRANCH. Fix it in $WORKTREE and run this again."
    elif [ "$_inc_fast" -ne 0 ]; then
        echo "=== fast checks could not measure (exit $_inc_fast); continuing to the gate ==="
    fi
fi

# STEP 4. The gate, run in the worktree, against the merged result.
#
# THE CARVE-OUT. A bead that changes nothing but markdown used to pay for both
# builds, the Linux cross-build, the layout sweep, the soak and every live
# check. On 2026-09-12 a two-file documentation edit did exactly that, and
# Brian's instruction was "needs to be a carve out for changes that literally
# cannot affect behavior". tools/docs_only_change.sh is the only thing that
# decides a bead qualifies, and it is an allowlist, so anything it has not been
# taught about gets the whole gate.
#
# IT DROPS THE BUILDS AND THE LIVE TIER, AND NOTHING ELSE. The entire cheap
# tier still runs, because six checks in it parse markdown and a documentation
# change is perfectly capable of breaking one. A carve-out that skipped those
# would be the hole this comment exists to deny.
#
# IT FAILS CLOSED, THREE WAYS. An explicit INCURSION_FINISH_GATE is honoured
# untouched, a verdict of 1 runs the landing gate, and a verdict of 2 -- the
# classifier could not measure -- runs the landing gate too. The only path to
# the cheap gate is a classifier that ran and said yes.
#
# THE SECOND CARVE-OUT asks a different question: have these exact files
# already passed the landing gate? A landing interrupted after a green gate, or
# a gate run before the commit, used to pay for the whole gate again (inc-689z).
# So a verdict of 1 runs --landing --reuse-pass. It looks for the record that a
# landing pass leaves, re-runs the cheap tier when one matches, and runs the
# landing gate when none does. It does not widen the docs-only allowlist, and a
# verdict of 2 does not reach it.
#
# inc-knbz5: the gate runs here, before the queue, for the default gate; the
# batch gate then reuses this pass when the batch is this bead alone. A gate the
# caller named runs once, on the batch tree, so it is not paid for twice.
if [ "$RUN_GATE" -eq 1 ] && [ "$GATE_PHASE" = prequeue ] && [ "$GATE_OVERRIDDEN" -eq 1 ]; then
    echo "=== gate: $GATE_CMD runs once, on the batch tree in the queue ==="
elif [ "$RUN_GATE" -eq 1 ]; then
    choose_gate "$BASE_BRANCH" "$BEAD"
    [ "$GATE_PHASE" = prequeue ] && start_hung_watch
    if ! run_gate "$WORKTREE" "$GATE_PHASE" "$BEAD"; then
        die "STOPPED: the gate is red on $BEAD after merging $BASE_BRANCH.
Nothing has reached $BASE_BRANCH. Fix it in $WORKTREE and run this again.
If the gate cannot measure here rather than failing, re-run with --no-gate and
say so in your report."
    fi
    [ "$GATE_PHASE" = prequeue ] && stop_hung_watch
else
    echo "=== gate SKIPPED (--no-gate) ==="
fi

# STEP 4-fixtures (inc-10v7f, spec B8). Report each fixture whose built
# character changed against the base pin record. It reports and NEVER blocks the
# landing: a character change is often the point of the bead, and the gate has
# already judged the checks. Its failure to run is a line, not a stop.
if [ -x "$WORKTREE/tools/fixture_changes_report.sh" ]; then
    echo "=== fixtures: characters changed since the recorded base ==="
    ( cd "$WORKTREE" && tools/fixture_changes_report.sh ) ||
        echo "finish_bead: the fixture report exited $?; continuing."
fi

# STEP 4a (inc-mhn1w). Only this script writes tools/resource_order.ledger. The
# gate's build recorded it when the gate built; --no-gate, --docs-only and
# --reuse-pass may not have. Make sure the worktree ledger records the module,
# then commit it on the bead branch when it changed. Nothing has reached
# $BASE_BRANCH yet, so a failure here costs nothing.
if [ -x "$WORKTREE/incursion-headless" ] && [ -f "$WORKTREE/mod/Incursion.Mod" ] \
   && [ -z "$(find "$WORKTREE/lib" -type f -newer "$WORKTREE/mod/Incursion.Mod" 2>/dev/null | head -1)" ]; then
    _inc_module_fresh=1
else
    _inc_module_fresh=0
fi
if [ "$_inc_module_fresh" -eq 0 ] \
   && ! git -C "$WORKTREE" diff --quiet "$BASE_BRANCH" HEAD -- lib 2>/dev/null; then
    echo "=== module stale or unbuilt and $BEAD changed lib/: building to record the ledger ==="
    ( cd "$WORKTREE" && INCURSION_RECORD_LEDGER=1 BACKEND=posix ./build_macos.sh >/dev/null ) \
        || die "STOPPED: the build in $WORKTREE failed, so the ledger is not recorded.
Nothing has reached $BASE_BRANCH. Fix it and run this again."
    _inc_module_fresh=1
fi
if [ "$_inc_module_fresh" -eq 1 ]; then
    _inc_record_worktree_ledger \
        || die "STOPPED: could not record tools/resource_order.ledger in $WORKTREE.
Nothing has reached $BASE_BRANCH."
fi
if [ -n "$(git -C "$WORKTREE" status --porcelain tools/resource_order.ledger)" ]; then
    git -C "$WORKTREE" add tools/resource_order.ledger \
        || die "STOPPED: could not stage tools/resource_order.ledger in $WORKTREE. Nothing has reached $BASE_BRANCH."
    git -C "$WORKTREE" commit -q -m "tools: $BEAD records its resource ledger at landing

Recorded by tools/finish_bead.sh." \
        || die "STOPPED: could not commit tools/resource_order.ledger in $WORKTREE.
Nothing has reached $BASE_BRANCH. Fix the commit failure and run this again."
    echo "=== committed the recorded ledger on $BEAD ==="
fi

step_4b "$WORKTREE" "$BEAD"
step_4c "$WORKTREE" "$BEAD"
}


# STEP 4b (inc-fo8o). The gate builds the merged result and, on a green plain
# check, records any legal append into the worktree's ledger -- so the module
# has been built by the time we get here. The order guard in the worktree only
# compares the module with THAT ledger, which the bead may have just moved. Load
# MASTER's ledger (inc-mhn1w: ledger merges always take master's copy, and an
# epic base's ledger is not the authority) and run the same guard against it:
# a slot master recorded and this bead moved is a save-format break the
# bead's own ledger cannot show. Absent on the base branch is not an error --
# most branches predate the ledger -- so warn and go on.
#
# The guard and the checker come from THIS (shared) checkout, never from the
# worktree. A bead whose branch predates a tool change -- inc-pu6v.293's old
# order_guard.sh had no --ledger and no --bead -- would otherwise fail on its
# own out-of-date copy and read as "moved a slot". --module-root points the
# shared checker at the worktree's built module; --bead names the approval to
# look for, since the shared checkout is on $BASE_BRANCH, not the bead.
# inc-knbz5: <dir> is the bead's worktree, or the batch tree.
step_4b() { # step_4b <dir> <bead>
    local dir="$1" bead="$2"

BASE_LEDGER_TMP="$(mktemp "${TMPDIR:-/tmp}/finish-bead-order-ledger.XXXXXX")" \
    || cannot "could not create a scratch file for master's ledger"
if ! git -C "$SHARED" cat-file -e "master:tools/resource_order.ledger" 2>/dev/null; then
    echo "=== master has no tools/resource_order.ledger; skipping the order guard against it ==="
elif [ ! -x "$dir/incursion-headless" ] || [ ! -f "$dir/mod/Incursion.Mod" ]; then
    # --no-gate (or a gate that reused a pass) can leave the tree unbuilt.
    echo "=== $dir has no built module; skipping the order guard against master's ledger ==="
else
    git -C "$SHARED" show "master:tools/resource_order.ledger" > "$BASE_LEDGER_TMP" \
        || { rm -f "$BASE_LEDGER_TMP"; cannot "could not read master's tools/resource_order.ledger"; }
    INCURSION_ORDER_BIN="$dir/incursion-headless" \
        "$SHARED/tools/order_guard.sh" --module-root "$dir" \
        --ledger "$BASE_LEDGER_TMP" --bead "$bead"
    guard_rc=$?
    case "$guard_rc" in
        0)
            ;;
        1)
            rm -f "$BASE_LEDGER_TMP"
            die "STOPPED: this bead moved a slot that master had recorded in
tools/resource_order.ledger. A save written before the move will not load on
master. The gate ran against the bead's own ledger, which hides the move.
Nothing has reached $BASE_BRANCH. Fix the order in $dir (an append at the
END only) and run this again."
            ;;
        *)
            rm -f "$BASE_LEDGER_TMP"
            cannot "the base-ledger order check could not measure (guard exit $guard_rc).
The guard and checker run from $SHARED against the module in $dir; the
output above says which step could not run (an unbuilt binary, a bad module root,
or a bad bead id). This is not a slot move. Re-run once the cause is fixed."
            ;;
    esac
fi
rm -f "$BASE_LEDGER_TMP"
}


# STEP 4c (inc-mhn1w, no-shared-tail 4.2). A new resource or module-level
# variable must sit in lib/landed-<bead>.irh. Measure the <dir>'s module,
# lib/ and branch, with the shared copy of the tool when it exists.
step_4c() { # step_4c <dir> <bead>
    local dir="$1" bead="$2"

# STEP 4c (inc-mhn1w, no-shared-tail 4.2). A new resource or module-level
# variable must sit in lib/landed-<bead>.irh. Measure the WORKTREE's module,
# lib/ and branch, with the shared copy of the tool when it exists.
if [ ! -x "$dir/incursion-headless" ] || [ ! -f "$dir/mod/Incursion.Mod" ]; then
    echo "=== $dir has no built module; skipping the landed-file check ==="
else
    _inc_clf="$SHARED/tools/check_landed_files.py"
    [ -f "$_inc_clf" ] || _inc_clf="$dir/tools/check_landed_files.py"
    if [ ! -f "$_inc_clf" ]; then
        echo "=== no check_landed_files.py anywhere; skipping the landed-file check ==="
    else
        INCURSION_ORDER_BIN="$dir/incursion-headless" \
            python3 "$_inc_clf" --root "$dir" --bead "$bead"
        _inc_clf_rc=$?
        if [ "$_inc_clf_rc" -eq 1 ]; then
            die "STOPPED: $bead adds a resource or module-level variable outside
lib/landed-$bead.irh. Nothing has reached $BASE_BRANCH. Move it there in $dir and run this again."
        elif [ "$_inc_clf_rc" -ne 0 ]; then
            cannot "tools/check_landed_files.py could not measure $bead (exit $_inc_clf_rc)"
        fi
    fi
fi
}


# STEP 5. Merge to the base. In scratch space unless the base is already checked
# out somewhere, in which case git would refuse a second checkout of it anyway.
#
# A dirty tracked path at the shared master checkout is now allowed through
# ONLY when BOTH hold: it is a *.md path (tools/docs_only_change.sh's own
# is_doc_path, reused via --is-doc, so the rule lives in one place), and the
# bead does not also change that path. Anything else refuses as before. A *.md
# path the bead ALSO changes refuses before the merge is attempted. Fails
# closed: if a bead's changed-path list cannot be computed, the whole dirty tree
# refuses. inc-oe6h.

path_in_list() { # path_in_list <needle> <haystack...>
    local needle="$1"; shift; local x
    for x in "$@"; do [ "$x" = "$needle" ] && return 0; done
    return 1
}

ALLOWED_DOC_PATHS=()
ALLOWED_DOC_SUMS=()
MERGE_IN=""

pm_fail()   { printf '%s\n' "$1" >&2; return 1; }
pm_cannot() { printf 'INCONCLUSIVE: %s\n' "$1" >&2; return 2; }

# prepare_merge_in <bead>...: choose where the merge lands (MERGE_IN, and
# SCRATCH when the base is checked out nowhere) and refuse a tree the merge must
# not touch. Returns 0, 1 (refused, message printed) or 2 (could not measure).
# More than one bead: the batch's changed paths are the union.
prepare_merge_in() {
    local b p i rec xy orig
    ALLOWED_DOC_PATHS=()
    ALLOWED_DOC_SUMS=()
    SCRATCH=""
    MASTER_WT="$(git -C "$SHARED" worktree list --porcelain \
        | awk '/^worktree /{p=$2} /^branch refs\/heads\/'"$BASE_BRANCH"'$/{print p}')"
    if [ -n "$MASTER_WT" ]; then
        MERGE_IN="$MASTER_WT"
        # Narrowed 2026-09-19 (inc-wkyf) to ignore untracked files: they cannot
        # leak into a build the way an uncommitted TRACKED edit can (the
        # package_linux.sh hazard in the header above). A path git itself needs
        # to write is still refused -- by git's own merge collision guard, not
        # by this check.
        #
        # -z: NUL-separated porcelain, so a renamed or space-containing path
        # parses correctly. A rename/copy entry (XY holds R or C) carries a
        # second NUL-terminated ORIG_PATH field right after PATH. BOTH go into
        # DIRTY_PATHS: `git mv src/Foo.cpp notes.md` is a doc-looking PATH hiding
        # a non-doc ORIG_PATH's removal, so the old name must pass the *.md test
        # too, or the whole rename is refused like any other non-doc change. inc-oe6h.
        DIRTY_FILE="$(mktemp "${TMPDIR:-/tmp}/finish-bead-dirty.XXXXXX")" \
            || { pm_cannot "could not create a scratch file for $MERGE_IN's status"; return 2; }
        git -C "$MERGE_IN" status --porcelain -z --untracked-files=no \
            > "$DIRTY_FILE" 2>/dev/null \
            || { rm -f "$DIRTY_FILE"; pm_cannot "could not read git status at $MERGE_IN"; return 2; }
        DIRTY_PATHS=()
        while IFS= read -r -d '' rec; do
            xy="${rec:0:2}"
            DIRTY_PATHS+=("${rec:3}")
            case "$xy" in
                *R*|*C*) read -r -d '' orig || true; DIRTY_PATHS+=("$orig") ;;
            esac
        done < "$DIRTY_FILE"
        rm -f "$DIRTY_FILE"

        if [ "${#DIRTY_PATHS[@]}" -gt 0 ]; then
            MERGE_DIRTY="$(git -C "$MERGE_IN" status --porcelain --untracked-files=no)"

            BEAD_PATHS=()
            for b in "$@"; do
                MERGE_BASE="$(git -C "$SHARED" merge-base "$BASE_BRANCH" "$b" 2>/dev/null)"
                [ -n "$MERGE_BASE" ] \
                    || { pm_cannot "could not compute the merge-base of $BASE_BRANCH and $b"; return 2; }
                BEAD_FILE="$(mktemp "${TMPDIR:-/tmp}/finish-bead-paths.XXXXXX")" \
                    || { pm_cannot "could not create a scratch file for $b's changed paths"; return 2; }
                git -C "$SHARED" diff --name-only -z "$MERGE_BASE" "$b" \
                    > "$BEAD_FILE" 2>/dev/null \
                    || { rm -f "$BEAD_FILE"; pm_cannot "could not compute $b's changed paths from $MERGE_BASE"; return 2; }
                while IFS= read -r -d '' p; do BEAD_PATHS+=("$p"); done < "$BEAD_FILE"
                rm -f "$BEAD_FILE"
            done

            BAD_PATHS=()
            CONFLICT_DOC_PATHS=()
            for p in "${DIRTY_PATHS[@]}"; do
                if "$ROOT/tools/docs_only_change.sh" --is-doc "$p"; then
                    # bash 3.2 (macOS's /bin/bash) errors under set -u expanding an
                    # EMPTY array with "${arr[@]}"; only expand once known non-empty.
                    if [ "${#BEAD_PATHS[@]}" -gt 0 ] && path_in_list "$p" "${BEAD_PATHS[@]}"; then
                        CONFLICT_DOC_PATHS+=("$p")
                    else
                        ALLOWED_DOC_PATHS+=("$p")
                    fi
                else
                    BAD_PATHS+=("$p")
                fi
            done

            if [ "${#BAD_PATHS[@]}" -ne 0 ]; then
                pm_fail "REFUSED: $BASE_BRANCH is checked out at $MERGE_IN and that tree has
uncommitted tracked changes:

$MERGE_DIRTY

Merging there would build on somebody else's uncommitted work. Nothing has
reached $BASE_BRANCH."
                return 1
            fi

            if [ "${#CONFLICT_DOC_PATHS[@]}" -ne 0 ]; then
                pm_fail "REFUSED: $BASE_BRANCH is checked out at $MERGE_IN with uncommitted
edits to *.md path(s) that $* ALSO changes:

$(printf '  %s\n' "${CONFLICT_DOC_PATHS[@]}")
Merging would overwrite or conflict with those edits. Commit or discard them
in $MERGE_IN before landing. Nothing has reached $BASE_BRANCH."
                return 1
            fi

            if [ "${#ALLOWED_DOC_PATHS[@]}" -gt 0 ]; then
                echo "=== leaving uncommitted docs in place at $MERGE_IN, untouched by $*: ${ALLOWED_DOC_PATHS[*]} ==="
                for i in "${!ALLOWED_DOC_PATHS[@]}"; do
                    ALLOWED_DOC_SUMS[$i]="$(shasum -a 256 "$MERGE_IN/${ALLOWED_DOC_PATHS[$i]}" 2>/dev/null | awk '{print $1}')"
                done
            fi
        fi
    else
        SCRATCH="$(scratch_dir)"
        git -C "$SHARED" worktree add "$SCRATCH" "$BASE_BRANCH" >/dev/null 2>&1 \
            || { SCRATCH=""; pm_cannot "could not create a scratch worktree for $BASE_BRANCH at $(scratch_dir)"; return 2; }
        MERGE_IN="$SCRATCH"
    fi
    return 0
}

cleanup_scratch() {
    [ -n "$SCRATCH" ] && git -C "$SHARED" worktree remove --force "$SCRATCH" >/dev/null 2>&1
    SCRATCH=""
    return 0
}

# Prove the uncommitted docs edits let through above are still exactly as they
# were: same bytes, still uncommitted. The beads never touched these paths, so
# the merge should not have been able to touch them either; this is the check
# that says so rather than assuming it. inc-oe6h. <what> names what merged.
verify_docs_untouched() {
    local what="$1" i p newsum STILL_DIRTY
    for i in "${!ALLOWED_DOC_PATHS[@]}"; do
        p="${ALLOWED_DOC_PATHS[$i]}"
        newsum="$(shasum -a 256 "$MERGE_IN/$p" 2>/dev/null | awk '{print $1}')"
        [ "$newsum" = "${ALLOWED_DOC_SUMS[$i]}" ] || die "STOPPED: $what merged into $BASE_BRANCH at $MERGED, but the uncommitted
edit at $MERGE_IN/$p no longer matches what it was before the merge. This
should not be possible; look at $MERGE_IN/$p by hand before trusting anything
downstream of this run."
    done
    if [ "${#ALLOWED_DOC_PATHS[@]}" -gt 0 ]; then
        STILL_DIRTY="$(git -C "$MERGE_IN" status --porcelain --untracked-files=no -- "${ALLOWED_DOC_PATHS[@]}")"
        [ -n "$STILL_DIRTY" ] || die "STOPPED: $what merged into $BASE_BRANCH at $MERGED, but the uncommitted docs
left in place at $MERGE_IN no longer show as uncommitted. This should not be
possible; look at $MERGE_IN by hand before trusting anything downstream."
    fi
    return 0
}

step_5_merge() { # today's merge of one bead, alone, under the lock
    prepare_merge_in "$BEAD" || exit $?

    echo "=== merging $BEAD into $BASE_BRANCH (--no-ff) ==="
    if ! git -C "$MERGE_IN" merge --no-ff --no-edit \
            -m "Merge $BEAD: $(git -C "$SHARED" log -1 --format=%s "$BEAD")" "$BEAD"; then
        git -C "$MERGE_IN" merge --abort >/dev/null 2>&1
        cleanup_scratch
        die "STOPPED: $BEAD does not merge cleanly into $BASE_BRANCH.
Nothing has reached $BASE_BRANCH and the branch and worktree are intact."
    fi

    MERGED="$(git -C "$SHARED" rev-parse --short "$BASE_BRANCH")"
    verify_docs_untouched "$BEAD"
    cleanup_scratch
}


# seed_batch_logs <bead>: give the batch tree the pass record that <bead>'s own
# gate left in its worktree, so a batch of that bead alone hits --reuse-pass. The
# record keys on the files, the base and the toolchain, so a batch that differs
# from those files misses it and runs the full gate.
seed_batch_logs() {
    local f src="$WORKTREE_PARENT/$WORKTREE_PREFIX$1/logs"
    # A pass record an earlier batch left in the persistent tree is never reused.
    for f in nightly-verify-base.txt nightly-verify-pass.txt nightly-verify-fixture-pins.txt; do
        rm -f "$BATCH_TREE/logs/$f" 2>/dev/null
    done
    [ "$GATE_OVERRIDDEN" -eq 0 ] || return 0
    [ -z "${NIGHTLY_VERIFY_STATE:-}" ] || return 0
    mkdir -p "$BATCH_TREE/logs" 2>/dev/null || return 0
    for f in nightly-verify-base.txt nightly-verify-pass.txt nightly-verify-fixture-pins.txt; do
        if [ -f "$src/$f" ]; then cp -f "$src/$f" "$BATCH_TREE/logs/$f" 2>/dev/null; fi
    done
    return 0
}

# lead_batch: the lock is ours and this bead's ticket is kept. Reads the queue,
# merges every ready bead into the base's batch tree, gates it once, moves the base.
# Sets LEAD_OUTCOME: landed ($BEAD is on the base; the lock is given back),
# fallback ($BEAD must land alone, still holding the lock) or dropped ($BEAD
# conflicted; the lock is given back).
LEAD_OUTCOME=""
lead_batch() {
    local t tdir tb ts tr i b subj mout tip n any_gate ok own_merged registered prepared
    local beads=() tdirs=() gates=() mbeads=() mtdirs=()
    LEAD_OUTCOME=fallback

    # Who is in this batch: every bead holding a live ticket now, in ticket order.
    # A ticket not yet fully written ends the list, so no later ticket jumps it.
    # A bead a leader already settled stays out; a bead sent to land alone ends it.
    for t in $(queue_list); do
        tdir="$QUEUE_DIR/$t"
        tb="$(cat "$tdir/bead" 2>/dev/null)"
        ts="$(cat "$tdir/started" 2>/dev/null)"
        [ -n "$tb" ] && [ -e "$tdir/ready" ] || break
        if [ "$t" != "$TICKET" ] && lock_holder_dead "$(cat "$tdir/pid" 2>/dev/null)" "$ts" "$tdir"; then
            rm -rf "$tdir"
            continue
        fi
        tr="$(cat "$tdir/result" 2>/dev/null)"
        case "${tr%% *}" in
            fallback) break ;;
            landed|dropped) continue ;;
        esac
        beads+=("$tb")
        tdirs+=("$tdir")
        if [ "$t" = "$TICKET" ]; then gates+=("$RUN_GATE")
        elif [ -e "$tdir/nogate" ]; then gates+=(0)
        else gates+=(1); fi
    done
    if [ "${#beads[@]}" -eq 0 ]; then
        beads=("$BEAD"); tdirs=("$QUEUE_DIR/none"); gates=("$RUN_GATE")
    fi
    drop_ticket
    echo "=== batch on $BASE_BRANCH, in ticket order: ${beads[*]} ==="

    # The batch tree is a persistent worktree beside the bead worktrees, one per base
    # (the per-base lock allows one batch at a time). It must sit in an Incursion
    # folder, because tools/dispatch_gate.py scopes its work by the folder name.
    BATCH_TREE="$WORKTREE_PARENT/${WORKTREE_PREFIX}batch-${BASE_BRANCH//\//-}"
    git -C "$SHARED" worktree prune >/dev/null 2>&1
    registered="$(git -C "$SHARED" worktree list --porcelain 2>/dev/null)"
    if [ -e "$BATCH_TREE" ] && ! grep -qxF "worktree $BATCH_TREE" <<<"$registered"; then
        echo "=== $BATCH_TREE exists and is not a worktree of $SHARED; not touching it ==="
        BATCH_TREE=""
    elif [ -e "$BATCH_TREE" ]; then
        git -C "$BATCH_TREE" merge --abort >/dev/null 2>&1
        git -C "$BATCH_TREE" checkout -q --detach --force "$BASE_BRANCH" >/dev/null 2>&1 \
            && git -C "$BATCH_TREE" reset -q --hard "$BASE_BRANCH" >/dev/null 2>&1 \
            && git -C "$BATCH_TREE" clean -fdq >/dev/null 2>&1 || BATCH_TREE=""
    else
        git -C "$SHARED" worktree add --detach "$BATCH_TREE" "$BASE_BRANCH" >/dev/null 2>&1 || BATCH_TREE=""
    fi
    if [ -z "$BATCH_TREE" ]; then
        echo "=== could not create the batch tree; each bead lands alone ==="
        for i in "${!beads[@]}"; do
            [ "${beads[$i]}" = "$BEAD" ] || ticket_result_set "${tdirs[$i]}" fallback
        done
        return 0
    fi

    # Merge each bead in ticket order, the same --no-ff merges one-at-a-time
    # landings make. A conflict drops that bead alone.
    own_merged=0
    for i in "${!beads[@]}"; do
        b="${beads[$i]}"
        subj="$(git -C "$SHARED" log -1 --format=%s "$b")"
        if mout="$(git -C "$BATCH_TREE" merge --no-ff --no-edit -m "Merge $b: $subj" "$b" 2>&1)"; then
            mbeads+=("$b"); mtdirs+=("${tdirs[$i]}")
            [ "$b" = "$BEAD" ] && own_merged=1
            echo "=== batch: merged $b ==="
        else
            git -C "$BATCH_TREE" merge --abort >/dev/null 2>&1 || git -C "$BATCH_TREE" reset -q --hard HEAD >/dev/null 2>&1
            echo "=== batch: $b does not merge cleanly; dropped from the batch ==="
            printf '%s\n' "$mout" | tail -5
            [ "$b" = "$BEAD" ] || ticket_result_set "${tdirs[$i]}" "dropped conflict"
        fi
    done

    if [ "${#mbeads[@]}" -eq 0 ]; then
        remove_batch_tree
        drop_lock
        LEAD_OUTCOME=dropped
        return 0
    fi

    tip="$(git -C "$BATCH_TREE" rev-parse HEAD)"
    ok=1
    any_gate=0
    for i in "${!beads[@]}"; do
        for b in "${mbeads[@]}"; do
            [ "$b" = "${beads[$i]}" ] && [ "${gates[$i]}" -eq 1 ] && any_gate=1
        done
    done
    if [ "$any_gate" -eq 1 ]; then
        GATE_PHASE=batch
        choose_gate "$BASE_BRANCH" "$tip"
        seed_batch_logs "${mbeads[0]}"
        if ! run_gate "$BATCH_TREE" batch "${mbeads[*]}"; then
            echo "=== the batch gate is red ==="
            ok=0
        fi
    else
        echo "=== gate SKIPPED (--no-gate on every bead in the batch) ==="
    fi

    if [ "$ok" -eq 1 ]; then
        for b in "${mbeads[@]}"; do
            if ! ( step_4b "$BATCH_TREE" "$b" && step_4c "$BATCH_TREE" "$b" ); then
                echo "=== a check on the batch tree stopped $b ==="
                ok=0
                break
            fi
        done
    fi

    # A bead whose process is gone cannot clean up after itself: land it alone
    # later, not inside this batch.
    if [ "$ok" -eq 1 ]; then
        for i in "${!mbeads[@]}"; do
            [ "${mbeads[$i]}" = "$BEAD" ] && continue
            tdir="${mtdirs[$i]}"
            if [ ! -d "$tdir" ] || lock_holder_dead "$(cat "$tdir/pid" 2>/dev/null)" "$(cat "$tdir/started" 2>/dev/null)" "$tdir"; then
                echo "=== ${mbeads[$i]} left the queue during the gate; the batch is not landed ==="
                ok=0
                break
            fi
        done
    fi

    if [ "$ok" -eq 1 ]; then
        prepared=0
        if prepare_merge_in "${mbeads[@]}"; then
            prepared=1
            # Results go first so a follower that sees its bead on the base always
            # finds its result (inc-knbz5). The move is fast-forward only, so $tip is
            # what the base becomes; a failed move turns each result into fallback below.
            MERGED="$(git -C "$SHARED" rev-parse --short "$tip")"
            for i in "${!mbeads[@]}"; do
                [ "${mbeads[$i]}" = "$BEAD" ] || ticket_result_set "${mtdirs[$i]}" "landed $MERGED $BEAD"
            done
        fi
        if [ "$prepared" -eq 1 ] && git -C "$MERGE_IN" merge --ff-only "$tip" >/dev/null 2>&1; then
            MERGED="$(git -C "$SHARED" rev-parse --short "$BASE_BRANCH")"
            verify_docs_untouched "the batch (${mbeads[*]})"
            cleanup_scratch
            remove_batch_tree
            drop_lock
            echo "=== landed ${#mbeads[@]} bead(s) after one gate: ${mbeads[*]} ==="
            if [ "$own_merged" -eq 1 ]; then LEAD_OUTCOME=landed; else LEAD_OUTCOME=dropped; fi
            return 0
        fi
        echo "=== could not move $BASE_BRANCH to the batch tip ==="
        cleanup_scratch
        ok=0
    fi

    # Red: every bead that was in the batch lands alone, in ticket order.
    echo "=== the batch is not landed; each bead lands alone, in ticket order ==="
    for i in "${!mbeads[@]}"; do
        [ "${mbeads[$i]}" = "$BEAD" ] || ticket_result_set "${mtdirs[$i]}" fallback
    done
    remove_batch_tree
    if [ "$own_merged" -eq 1 ]; then
        LEAD_OUTCOME=fallback
    else
        drop_lock
        LEAD_OUTCOME=dropped
    fi
    return 0
}

legacy_fallback() { # this bead lands alone, under the lock
    GATE_PHASE=solo
    echo "=== landing $BEAD alone ==="
    step_guard
    step_3_to_4c
    step_5_merge
    finish_landed
}

finish_landed() {
# STEP 6. Prove the work is really on the base branch before destroying anything.
#
# `git branch -d` is NOT that proof, and an end-to-end run on 2026-09-11 showed
# why: -d asks whether the branch is merged into the CURRENT HEAD of whatever
# worktree the command runs in, which here is some other bead's branch. It
# refused a branch that had just merged cleanly, and the script went on to claim
# the branch was gone when it was not. Ask the question that is actually being
# asked -- is the branch an ancestor of the base branch -- and only then delete.
if ! git -C "$SHARED" merge-base --is-ancestor "$BEAD" "$BASE_BRANCH"; then
    die "STOPPED: the merge reported success but $BEAD is still not an ancestor of
$BASE_BRANCH. Nothing has been deleted. Look at this by hand before trusting it:
  git -C \"$SHARED\" log --oneline $BASE_BRANCH..$BEAD"
fi

git -C "$SHARED" worktree remove --force "$WORKTREE" >/dev/null 2>&1 || {
    echo "STOPPED: $BEAD is merged into $BASE_BRANCH at $MERGED, but its worktree at" >&2
    echo "$WORKTREE could not be removed. The branch is NOT deleted either, so the" >&2
    echo "two stay consistent. Remove the worktree by hand and run this again." >&2
    exit 1
}

# inc-4320. The bead is landed, so its one-bead approval is spent: delete the
# file order_guard.sh reads, resolved from the password database (never $HOME).
# Absence is not an error -- most beads never needed an approval.
_inc_approval="$("$SHARED/tools/order_approval_path.sh" "$BEAD" 2>/dev/null || true)"
if [ -n "$_inc_approval" ] && [ -f "$_inc_approval" ]; then
    rm -f "$_inc_approval"
    echo "Removed $BEAD's order approval at $_inc_approval."
fi

# -D, not -d: the ancestry test above is the real check, and -d asks a different
# question that answers wrongly here.
git -C "$SHARED" branch -D "$BEAD" >/dev/null 2>&1 || {
    echo "WARNING: the worktree is gone but branch $BEAD could not be deleted." >&2
    echo "Delete it by hand:  git -C \"$SHARED\" branch -D $BEAD" >&2
    exit 1
}

# STEP 7. Report (never block) on open beads that may duplicate the one just
# landed. inc-zu0r. This runs AFTER the landing is proven -- STEP 6's ancestry
# test, and the branch and worktree deletions -- and MUST NOT change this
# script's exit status. The check is advisory: the bead is already on master,
# and a bool it cannot prove is not a reason to tell the caller the landing
# failed. $ROOT may already be a destroyed worktree, so the engine is run from
# the shared checkout's own copy, and its absence on the base branch is just
# another failure that prints a line.
CLOSE_CHECK_RC=0
if [ -f "$SHARED/tools/bead_dupes.py" ]; then
    python3 "$SHARED/tools/bead_dupes.py" check-bead "$BEAD" --against open
    CLOSE_CHECK_RC=$?
else
    echo "finish_bead: no $SHARED/tools/bead_dupes.py on $BASE_BRANCH; skipping the duplicate check."
fi

case $CLOSE_CHECK_RC in
    0)
        : ;;
    1)
        echo ""
        echo "Open beads that may duplicate $BEAD — mark each confirmed one:"
        echo "  bd duplicate <id> --of $BEAD"
        ;;
    2|3)
        echo ""
        echo "DIRECTIVE TO THE CLOSING AGENT: the duplicate check on $BEAD could not run"
        echo "(Jev unavailable or bad input). Spawn a subagent with model haiku. Give it"
        echo "bead $BEAD and the output of \`bd list --all --json\`, and have it name any"
        echo "bead that describes the same defect or work. Mark each one you confirm with"
        echo "\`bd duplicate <id> --of $BEAD\`."
        ;;
    *)
        echo "finish_bead: the duplicate check exited $CLOSE_CHECK_RC; continuing anyway."
        ;;
esac

echo
echo "Landed. $BEAD is on $BASE_BRANCH at $MERGED, and its branch and worktree are gone."
echo "Close the bead when you are satisfied:  bd close $BEAD"
exit 0
}


# inc-knbz5 main. --selftest returned above.
if [ "$BATCHING" -eq 0 ]; then
    # Today's path: the whole landing under the lock, one bead at a time.
    acquire_lock
    GATE_PHASE=solo
    step_guard
    step_branch_checks
    step_1_2_2b
    step_3_to_4c
    step_5_merge
    finish_landed
fi

GATE_PHASE=prequeue
step_guard
step_branch_checks
step_1_2_2b
step_3_to_4c
enter_queue
batch_wait
case "$ROLE" in
    landed)
        if [ -n "$LANDED_SHA" ]; then
            MERGED="$LANDED_SHA"
            echo "=== $BEAD landed in a batch on $BASE_BRANCH, led by ${LANDED_BY:-another landing} ==="
        else
            MERGED="$(git -C "$SHARED" rev-parse --short "$BASE_BRANCH")"
        fi
        finish_landed ;;
    fallback)
        legacy_fallback ;;
    lead)
        lead_batch
        case "$LEAD_OUTCOME" in
            landed)   finish_landed ;;
            fallback) legacy_fallback ;;
            *)        die "STOPPED: $BASE_BRANCH does not merge cleanly with $BEAD: it conflicts with a bead that
landed in front of it. Nothing has reached $BASE_BRANCH for $BEAD, and its branch and
worktree are intact. Bring $BASE_BRANCH in and resolve it in $WORKTREE, then run this again:
  git -C \"$WORKTREE\" merge $BASE_BRANCH" ;;
        esac ;;
esac
exit 0

