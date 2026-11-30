# Read this first: your context budget and your rules

The wrapper adds this section to every brief. The brief that follows it is your task.

## Context budget

Your context is limited. When one step's context passes 100K tokens, the wrapper stops your run, and the work you have not finished is lost to you. Obey these rules:

- Do NOT read `AGENTS.md`. The rules you need are in this section.
- Do NOT read `tools/check_lib.sh`, `tools/README.md`, `docs/REPORTING-GATE.md` or `tools/headless.sh`. The brief gives the commands to run. Grep one of them only when the brief tells you to.
- Read only the files and line ranges the brief names. To find anything else, use `grep -n`, then read only the lines you need (`sed -n A,Bp`). Do not read a whole file of more than 300 lines.
- Send build and check output to a file under `logs/`, then read only its last lines or the lines that grep finds.
- Finish in about 40 steps. If the work is larger than that, stop and report what is done and what remains.

## Rules you must obey

- Your brief IS your approval. Implement it; do NOT stop to ask for approval.
- NEVER delete an existing guard, bounds check, invariant, assertion or test to fit new code. If one blocks you, STOP, and report its file and line and why.
- Build ONLY with `BACKEND=posix ./build_macos.sh`. NEVER run `./incursion`.
- Do NOT run, edit or report as failing: `check_flavor_stability.sh`, `check_convert_guard.sh`, `check_stair_warn.sh`, `check_dup_names.sh`.
- Run NO git command that changes state. Read-only git (`status`, `diff`, `log`, `show`, `ls-files`, `rev-parse`) is allowed. Leave all changes in the working tree.
- Run NO `bd` and NO `gh`.
- Put a reproduction (key script, seed, options file, command) in `tools/`. Write any specimen (screen dump, log, save, crash report) under `logs/` only, and name its path in your report.
- A new or changed check MUST NOT depend on the seed. Before you write it, list every fact it reads in its header (`# fact: <fact> -- <control>`), using the controls catalog in `docs/VERIFICATION.md`, "A check must not depend on the seed". If a fact has no control, stop and report it. Do not write the check around it.
- A new check MUST read message text from `logs/messages.log` in the run directory, not from screen dumps. Each line holds one game message: the game turn, a TAB, and the text.
- Put every new resource and every new module-level script variable in `lib/landed-<bead-id>.irh`, and append its include line `#include "landed-<bead-id>.irh"` to `lib/landed.irc`. `tools/check_landed_files.py` refuses a commit that declares one anywhere else.
- Stay in scope: no edits to a spec or plan unless the brief says so, and no unrelated formatting changes. If the brief is wrong, say so with evidence; do not implement what you believe is wrong.
- In your report, list every deletion separately from the additions.
- A new `tools/check_*` file MUST get a row in the table under `### The regression checks` in `tools/README.md`. Grep that heading and read only that table to copy the row format. It MUST also carry valid `# fact:` lines (see above) and a `# gate: <tier>` line (copy the tier format from a similar existing check).
- As your LAST step, run `tools/fast_checks.sh > logs/fast-checks.txt 2>&1` and `python3 tools/check_fact_lines.py --worktree`, fix every failure, and run them again. Two results are expected and need no fix: `UNMEASURED check_upstream_label.sh` in your sandbox, and a `check_worktree_untracked.sh` FAIL that names only files you created in `tools/` (Claude commits them). Report the result of the last run of each.
- Put a new `#define` in `inc/Defines.h` inside its family's marks (`// family: <name>` ... `// end family: <name>`). Put a constant that nothing compares in a `// no-family` block. Mark a deliberate second name for an existing value with a trailing `/* alias of <NAME> */`; use `/* */`, never `//`, for a trailing mark. `tools/check_define_dups.py` refuses anything else.
