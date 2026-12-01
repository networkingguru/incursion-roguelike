# Epic branches

## merge-master-into-an-epic-through-a-bead
NEVER commit `git merge master` directly on an epic branch (a bead of type `epic`, such as `inc-pu6v`). Other beads branch from an epic and land into it, so an ungated merge breaks every later landing. Use the gated path:
1. File a bead under the epic: `tools/bead_new.sh "<title>" ... --parent <epic>`.
2. `tools/worktree.sh <bead> <epic>`, then `git merge master` in that worktree. Then run `python3 tools/move_branch_values.py` there; if it moves a value, commit the move on the bead's branch. NEVER edit a stored number by hand to clear a collision. An epic field call that still passes a number fails to compile: give it a name (`tools/convert_tags_to_names.py`).
3. Run the gate there. If `tools/gate_compare.sh` fails ONLY on a changed death count, compare per-seed died/survived status against the epic's pre-merge commit. If the change goes both ways and no session shows an engine error, re-record with `tools/gate_record.sh tools/keys/dive.keys 40 1` IN THE SAME BEAD. Put the per-seed evidence in the baseline header and in the commit body. Any other gate failure gets fixed in that bead.
4. Land it with `INCURSION_BASE_BRANCH=<epic> tools/finish_bead.sh <bead>`.
`tools/check_epic_merge.sh` (called by `.beads/hooks/pre-commit`) refuses the direct merge. `INCURSION_EPIC_SYNC_OK=1` bypasses it, for an emergency only.
Why: a merge commit runs no gate, so its breakage surfaces at the next bead's landing gate, a full gate run later (`tools/finish_bead.sh` prints the expected time), on someone else's work.
History: docs/rules-history/epic-branches.md#merge-master-into-an-epic-through-a-bead.

## epic-is-the-trunk
While `inc-pu6v` is open, it is the trunk. Every bead branches from `inc-pu6v` and lands into it: tool fixes, check fixes, base-game fixes and god work alike. `tools/trunk_branch` names the trunk; `tools/worktree.sh <id>` with no base argument branches from it, and `tools/finish_bead.sh` lands a bead on the base `tools/worktree.sh` recorded for it (`git config branch.<bead>.incursionBase`). A bead lands on master ONLY when Brian says players on master need that fix before the epic lands: start it with `tools/worktree.sh <id> master`. Such a master fix MUST NOT be merged into the epic unless Brian asks for it. MUST NOT start a master-into-epic merge bead except the one final merge before the epic lands. A fix to a hook registered in `~/.claude/settings.json` (such as `tools/dispatch_gate.py`) still lands on master, because the hook runs master's copy by absolute path. A bead claimed on master before this rule lands on master as recorded. Once `inc-pu6v` is merged into master, `tools/worktree.sh` ignores `tools/trunk_branch` and branches from master by itself; the session that lands the epic deletes this entry.
Why: each master-into-epic merge took 4 to 22 hours, and the master-first route made one necessary for every fix the epic needed.
History: docs/rules-history/epic-branches.md#epic-is-the-trunk. Beads inc-b7itc, inc-vchm5.
