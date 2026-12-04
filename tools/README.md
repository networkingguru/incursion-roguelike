<!-- citations: this-port -->

# tools/ — what is here and which parts matter

This directory holds the unattended-testing harness for the macOS/Linux port of
Incursion. Read this page before you run anything in it.

**A few files carry almost all of the value.** Learn these and you can ignore the
rest until you need them.

| File | Why it matters |
|---|---|
| `check_limestone_water.sh` | Requires at least nine water squares in every sampled Limestone Cave panel; no samples is inconclusive (inc-nhgh). |
| `headless.sh` | Runs one scripted game session in a sandbox. Everything else that plays the game calls it. |
| `check_dequ_dice.sh` | Declared A_DEQU dice must roll without tripling (inc-m2zi AC8). |
| `check_dequ_dc.sh` | Only the four named SRD A_DEQU monsters retain DCs (inc-m2zi AC8). |
| `check_fire_hardness.sh` | Ordinary combustible materials lose fire hardness; enchanted materials keep it (inc-m2zi AC8). |
| `check_item_hardness.sh` | Every Item gets modifiers once, after preserving immunity (inc-m2zi AC8). |
| `check_item_owner_resist.sh` | Gear inherits blanket soak/rust defences and otherwise only flagged grants (inc-w26h). |
| `check_item_flag_protection.sh` | Flagged acid immunity keeps an iron maul undamaged against acid-blob retaliation (inc-w26h). |
| `check_fmtcheck.sh` | ScriptFormatProblem (src/FmtCheck.cpp) rejects pointer-reading script tags and unsafe printf conversions (inc-ac0l); compiles the self-test, no game build. |
| `check_xprint_tokens.sh` | Ratchet literal __XPrint object-token vararg overruns (inc-upw.30); Python 3 only. |
| `check_gaze_reflect_message.sh` | A reflected gaze must name the gazing monster once, on screen (inc-upw.30); needs the POSIX build. |
| `check_buckler_size.sh` | A buckler costs -1 to Balance on both Medium and enlarged Large bearers (inc-drmm). |
| `check_headless.sh` | The regression check for that harness. If this fails, no other measurement means anything. |
| `soak.sh` | Runs many sandboxed sessions over many seeds and groups what they complained about, and counts the sessions that never reached play, died or stalled at a prompt. `SOAK_CHAR=<fixture>` builds each session's character from a `.char` (a per-seed copy, so each session has its own dungeon) and runs no creation keys: use `explore-play.keys` or `dive-play.keys` (inc-nch.1). |
| `soak_coverage.sh` | Plays the gate soak (`dive.keys`, gate settings) on a clang coverage build and lists the C++ functions and script routines it reached. Slow: about 700 s a session. |
| `gate_record.sh` + `gate_compare.sh` + `gate_lib.sh` | The regression gate. `gate_record.sh` freezes a build's behaviour into `tools/gates/*.baseline`; `gate_compare.sh` re-runs the same seeds and says what got worse. |
| `package_macos_app.sh` + `check_app.sh` | Builds `Incursion.app` and then verifies that a stranger who downloads it can open it. |

Every claim on this page cites a file and a line. Check the citation before you
trust the sentence. About a third of this project's older citations have rotted.

---

## 1. Build first

Two build lines exist. They differ only in the terminal backend, and only one
backend can be linked at a time, because each defines `main()`, `Error()` and
`Fatal()` (`build_macos.sh:31-32`).

```sh
./build_macos.sh                 # -> ./incursion           the SDL/libtcod game
BACKEND=posix ./build_macos.sh   # -> ./incursion-headless  the POSIX/ncurses build
```

`build_macos.sh:121` defaults `BACKEND` to `libtcod`; `:124` maps that to
`OUT=incursion` and `:125` maps `posix` to `OUT=incursion-headless`. Either line
also compiles `mod/Incursion.Mod`, because both builds carry the resource
compiler by default. An ordinary build recompiles it every time; a build with
`EXTRA_CXXFLAGS` set compiles it only when the file is absent (`build_macos.sh:393-403`).
The `src/*.cpp`, `src/*.c` and libtcod objects compile in parallel: `$(sysctl -n hw.ncpu)` jobs, or `INCURSION_BUILD_JOBS=<n>` (`1` is the old serial build). Each compile's output goes to its own log; a failed compile prints its log under `FAILED: <file>` and stops the build with exit 1. `INCURSION_MODULE_ONLY=1` skips the compile and link when `$OUT` already exists and runs only the data step (module compile, order guard, coverage); `tools/pressure/oracle.sh` uses it, nothing else should.

The `posix` build compiles `src/Wposix.cpp` and links `-lz -lncurses`
(`build_macos.sh:260-269`). ncurses ships with macOS and with every Linux
distribution, so it adds nothing to install, and it draws only to a real
terminal — a headless run never calls into it
(`build_macos.sh:266-268`). The `libtcod` build links SDL2 and OpenGL instead
(`build_macos.sh:271-276`), and needs `sdl2` and `pkg-config` from Homebrew.

**The harness needs the second line.** `headless.sh:83` defaults its binary to
`./incursion-headless`, and `:86-89` refuses to run without it, printing that
exact build command. `soak.sh:33-35`, `check_race_feats.sh:23-26` and
`check_load_corrupt.sh:62-65` all say the same.

Requirements: Xcode command line tools, plus `sdl2` and `pkg-config` from
Homebrew (`build_macos.sh:4-5`). The POSIX build needs neither SDL nor libtcod
(`build_macos.sh:34-35`).

---

## 2. How the pieces fit

`headless.sh` is the harness. It plays one session of a key script from
`tools/keys/` inside its own directory under `logs/runs/`, with its own `save/`
and `logs/`, and with `mod/` and `lib/` symlinked in (`headless.sh:13-16`). It
exists so that an unattended run cannot destroy a real character. Use it and
never the binary directly (`headless.sh:56-59`).

`INCURSION_RUNS_ROOT` moves that parent directory: when it is set, `headless.sh`,
`build_fixture.sh` and `dump_save.sh` use it in place of `logs/runs/`. A check
that names its own folder under `logs/runs/` ignores it; the nightly harness's
`collect_garbage.sh` removes those folders after 60 days.
`INCURSION_RUN_DIR` still wins over it. The gate sets it for each check, to a
fresh `logs/check-runs/<check>.<gate pid>/`. A check that passes loses that
folder. A check that fails keeps it as `logs/check-last-fail/<check>/`, which
replaces the folder of the check's earlier failure, so a failing check holds at
most one set of run folders. A later pass removes it. At start, a gate removes
the `logs/check-runs/` folders of gates that no longer run. A hand run of a
check leaves the variable unset and keeps writing to `logs/runs/`.

The harness takes two environment variables as inputs beside the key script and
the seed. `INCURSION_OPTIONS` is mandatory and names the settings file (Trap 2
below). `INCURSION_LOAD` is optional and names a save file, and the session then
starts from that character instead of from the title menu. It exists because a
character built by a key script is not reproducible across module changes, while
one loaded from a save is; the harness COPIES the save into the run's own
`save/` first, so a loaded session cannot rewrite the file it read.
`tools/fixtures/README.md` holds the argument, the three files a character
fixture is made of, and the commands that make and regenerate one.

Both backends read `-keys` scripts. The SDL/libtcod build accepts the shared
movement subset: literal and named keys, `*N` repeats, comments, `@include`,
`@pause MS` and `@quit`. It does not accept the POSIX-only screen-scrape
directives `@choose`, `@expect`, `@cursorto`, `@while` or `@until`. `@pause MS`
holds the SDL frame for that many milliseconds while the light keeps animating;
the headless build treats it as a no-op so replay stays instant. In SDL, `@quit`
or consuming the last key exits the game; put `@pause` before the end to hold
the final frame. Both backends also accept `-load <save>`, which loads the named save
straight into play without visiting the title menu. For example:

```sh
./incursion -load save/<character>.sav -keys tools/keys/trailer-demo.keys
```

`soak.sh` calls `headless.sh` once per seed, several at a time, and reports the
errors grouped by message rather than by session (`soak.sh:19-21`).

The gate trio measures one build against another. `gate_lib.sh` reduces a
finished soak directory to a few numbers. `gate_record.sh` writes those numbers
to `tools/gates/<script>.baseline`, a committed file. The landing gate plays only 10 sessions per depth, against the baselines in `tools/gates/landing/` (`gate_compare.sh --landing`; a missing one fails it), and the full gate plays 40. `gate_compare.sh` re-runs
the recorded seeds and fails on a message the baseline never saw, but only when
it appears in SEVERAL sessions at once; one or two sessions is printed and not
failed, because the engine is not fully deterministic and a gate that cries wolf
gets switched off (`gate_compare.sh:10-33`). The chosen metric is error volume and message-set
membership, because screen dumps and crashing-seed identity were both tried and
both failed (`gate_lib.sh:5-19`).

The `check_*` scripts are the regression checks. Each defends one defect or one
property that was lost by accident at least once.

Some game state cannot be walked to. Wizard mode is how a key script reaches
it: send lowercase `w`, answer `y`, and the wizard menu is a plain `LMenu`
whose letters a script can select. Two things about that menu bite. Its
letters run `a`..`z` then `A`..`Z` in the order `Player::WizardOptions` adds
them (`src/Debug.cpp`), so adding an option renumbers everything after it —
dump the menu and read the letter rather than counting. And `w`, not `W`: an
uppercase token sets SHIFT, and both key tables bind `KY_CMD_WIZMODE` with
modifier flags of 0, so `W` is a different keystroke that reaches nothing
(`src/Wposix.cpp` `TokenToKey`, `src/Tables.cpp:5423`/`5542`).

`[M] Create Altar` is there for the harness. A sacrifice needs the player to
be standing on an altar, and the only other source of one is `MakeLev`'s
random assignment (`src/MakeLev.cpp:2286-2302`), which picks from seven gods
and cannot be asked for a particular one. The command prompts for a god name
and builds the feature exactly as `MakeLev.cpp:1299-1301` does.
`check_sacrifice.sh` is the first thing to use it.

The Watery Double fixtures use seed `20260905` and
`INCURSION_OPTIONS=tools/gates/Options.Dat` through `tools/headless.sh`:
`keys/watery-death.keys` covers target death and `keys/watery-nocast.keys` is
its no-cast control. `keys/watery-cancel.keys` deliberately cancels the spell;
`keys/watery-expire.keys` measures its lifetime and gives only the original
target the earthen template after casting so combat cannot end the spell first.
Both assert collapse, surviving target and pony bystander, and player HP 47/47.
`keys/watery-caster-death.keys` self-casts Disintegrate and confirms real
player death with the pony still alive, without a crash. The double itself is
still `B aqueous giant` on the death screen: a player caster's death does not
enqueue removal before `Game::Play` exits, so this fixture proves the crash is
gone but does NOT observe caster-loss removal. `keys/watery-monster-caster.keys`
covers that gap with a MONSTER caster instead: a paragon nereid AI-casts
Watery Double on a giant tortoise, in view of a pony bystander, then the player
kills the nereid with Disintegrate (two rays are needed at seed `20260905` --
the first is turned aside by the nereid's magic resistance) while the tortoise
and pony are both still alive. The nereid's death fires "The nereid
disintegrates!" and "The aqueous giant tortoise collapses back to inanimate
water!" together: the double leaves no live entry and no corpse, and the
target and bystander both survive. This is the fixture that actually observes
caster-loss removal (inc-q3r5, `docs/REPORTING-GATE.md`). None of these four
fixtures (`watery-cancel`, `watery-expire`, `watery-caster-death`,
`watery-monster-caster`) use a genocide command.

Everything else is a diagnostic, a packaging step, or superseded.

---

## 3. Glossary of what the harness prints

`headless.sh` prints a fixed report after every session. The words are not
self-explanatory.

**`logs/messages.log`** — every message the game adds to the message window, in
order, one per line as `<game turn>` TAB `<text>`, with the color codes removed
(bead inc-5hv9h). `headless.sh` sets `INCURSION_MESSAGE_LOG=1`; the SDL build
sets nothing and writes no file. The log holds a message that a `-- more --`
prompt cleared or that scrolled off before any screen dump, and it is the same
with `Automatically clear "-- more --"` on and off. A new check reads message
text from this file, not from a screen dump. Existing checks keep reading
screens and are not migrated. `tools/check_message_log.sh` proves the file.

**`ended: NO GAMEPLAY`** — the run never entered a map, so it measured nothing.
`Game::Play` writes `logs/session.log` on the first completed turn, so that file
exists if and only if the session reached gameplay (`headless.sh:231-232`). When
it is missing and the run would otherwise have exited 0 or 3, `headless.sh:233-235`
rewrites the exit code to 5. Do not count such a run as a pass. Screens are not
a substitute test: `@dump` lines fire even in a session that never entered a map,
and one vacuous run left 11 of them (`headless.sh:225-227`).

**`ended: ASSERT`** — the engine logged an `ASSERT failed` whose condition is
not listed in `tools/known_asserts.txt`, and the run would otherwise have
exited 0 or 3, so `headless.sh` rewrites the exit code to 7 and prints the
condition. The list holds upstream's standing asserts (the `InBounds` spam and
four others) so every check does not go red on them; add a line only for a
tracked assert, and remove it when the fix lands. Added 2026-08-30 after the
controller `?` screen crashed on the Ally: the harness had logged the very
assert, and the check that drove the session read only the screen dump.

**`ended: WATCHDOG`** — exit 4. The game stopped asking for keystrokes, which is
the signature of a hang (`headless.sh:38-39`). `SIGALRM` fires in
`src/Wposix.cpp:480-488`, which writes `incursion: watchdog timeout, no key read
in time` and exits with `EXIT_OUT_OF_TIME`, defined as 4 at `src/Wposix.cpp:85`.
The alarm is 300 seconds (`src/Wposix.cpp:80`) and it measures the GAP between
keystrokes, not the length of the run, so a long honest session is safe
(`src/Wposix.cpp:1656-1660`). It is never armed when a person is at the keyboard
(`src/Wposix.cpp:633-637`).

**`death: STUCK`** — the run ended with `Die? [yn]` still on the last screen,
unanswered (`headless.sh:322-325`). The pinned settings run with `OPT_NODEATH`
on, so a killing blow asks that question instead of ending the game, and a key
script answers it blind with whatever token comes next
(`headless.sh:291-294`). If no `y` or `n` remains in the script, every later
keystroke is swallowed and the run still reports `ended: cleanly`
(`headless.sh:304-307`). A confirmed death prints `death: N confirmed` instead
and is logged to `logs/death.log`. Neither gets its own exit code, on purpose:
whether a death should fail a run is a product decision the script does not make
(`headless.sh:44-50`).

**`stuck-prompt: threat-disengage`** — the run ended with `You are in a
threatened area. Abort, Flee or Disengage?` still on screen
(`headless.sh:356-359`). That prompt has no option gate at all and fires
whenever a player-controlled creature moves away from a hostile creature that
perceives it (`src/Move.cpp:971`, quoted at `headless.sh:331-332`).
`f7ff2d7` (2026-08-28) gave ChoicePrompt arrow+ENTER navigation, so
`tools/keys/dive.keys` can now select `a`, `f` or `d` -- but it can also land
on `?` and open the combat manual, which has no ESC out, so the script still
stalls there. Measured on 7 of 40 seeds (`headless.sh:339-341`).

**`map audit: armed, no inconsistencies found`** — the audit ran and found
nothing. `src/MapAudit.cpp:64` writes an `=== map audit armed ... ===` header
whenever the audit is on, so the log carries a line even on a clean run. That is
what lets `headless.sh:416-417` tell "clean" apart from "never ran". A missing
log is reported three different ways depending on why (`headless.sh:408-415`),
because merging them is the exact defect this code used to have.

---

## 4. Traps that have already produced a false measurement

**Trap 1 — every script resolves the repo root itself.** The idiom is
`ROOT="$(cd "$(dirname "$0")/.." && pwd)"` followed by `cd "$ROOT"`
(`headless.sh:53-54`, `soak.sh:24-25`, `gate_record.sh:17-18`,
`check_headless.sh:39-40`, and most other scripts here). So you may call any of
them from any working directory, and the path arguments they take are relative
to the REPO ROOT, not to where you are standing. `gate_lib.sh:43` uses `BASH_SOURCE` instead
because it is sourced, not executed.

**Trap 2 — every `headless.sh` run must choose its settings.** Set
`INCURSION_OPTIONS` to one of the frozen files in `tools/fixtures/`, or to a
purpose-built file such as `tools/gates/Options.Dat`. The harness refuses an
unset variable or a path that is not a file (`headless.sh:106-114`). This keeps
checks independent of the repository-root `Options.Dat`, which belongs to the
player and is rewritten every session. Settings change the game: on 2026-08-15
the same binary, seed and key script gave different screens either side of a
rewrite, and the gate's finding count moved 4386 to 4416 with no code change.

This matters more than it sounds, because the key scripts choose menu items by
FIXED LETTERS. One extra prompt slides every later keystroke out of step. Two
seeds died exactly that way when a god offered a domain prompt the stream had no
answer for (`tools/keys/chargen-priest.keys:24-28`). Anything that compares one
run against another MUST pass `INCURSION_OPTIONS`. The gate pins
`tools/gates/Options.Dat` and records its checksum in the baseline
(`gate_lib.sh:43-44`, `gate_record.sh:28-34`). A run that does not choose a
file, or names one it cannot have, is an error (`headless.sh:106-114`).

**Trap 3 — the map audit is ON by default and it is expensive.**
`headless.sh:170` sets `INCURSION_MAP_AUDIT` to 1 unless you override it. A
sample of a headless run on 2026-08-15 put 75 percent of the run inside
`AuditMap`, so a session with the audit on measures the audit and not the game
(`headless.sh:166-169`). **Anything timing the engine MUST set
`INCURSION_MAP_AUDIT=0`. Anything hunting defects MUST leave it on.**

**Trap 4 — a key script longer than the budget stops early and exits 3, and
that looks like a short run rather than a failure.** The budget is
`DEFAULT_MAX_KEYS 20000` (`src/Wposix.cpp:79`, applied at `:150`). It counts keys
READ, one per `GetChar` call (`src/Wposix.cpp:1653`), and when it runs out
the game dumps a screen named `maxkeys` and exits with `EXIT_OUT_OF_KEYS`, which
is 3. Raise it with `INCURSION_MAX_KEYS` (`src/Wposix.cpp:627-628`).

**Correction, 2026-08-17: `marathon.keys` does NOT need a raised cap, and the
usage line in its own header was wrong.** That header told everyone to run
`INCURSION_MAX_KEYS=60000` and said the file "exceeds" the 20000 default "on
purpose". It does not. Expanding every `TOKEN*N` gives 10780 keystrokes, and the
`chargen.keys` it includes gives 111, so a session reads at most 10891 — about
half the default. The header contradicted itself, because its own line 12 already
said "roughly 10500 keystrokes", which was the count on that date. The budget has
been 20000 since the harness was added (commit `058ba87`). I corrected the header
and left the counting one-liner in it. The file has grown since: it counted 10500
until `cd25032` on 2026-08-22 stamped the turn on every screen dump, and the
figures below were re-taken on 2026-09-05. Count, do not guess:

```sh
python3 -c "import re,sys; print(sum(int(m.group(2)) if (m:=re.match(r'^(.+?)\*(\d+)$',t)) else 1 for l in open(sys.argv[1]) if not l.lstrip().startswith('@') for t in l.split('#')[0].split() if not t.startswith('@')))" tools/keys/marathon.keys
```

Measured with that line: `marathon.keys` 10780, `explore.keys` 1259,
`dive.keys` 886, `chargen.keys` 111. The `marathon.keys` header also described
`explore.keys` as "about 500" and `dive.keys` as "about 400"; both were low by a
factor of about 2.5, and both are now the measured numbers.

**Trap 5 — two runs started in the same second used to SHARE a run directory.
Fixed; the history is here because the number it corrupted was published.**
`headless.sh:106` now names the default run directory
`logs/runs/$(date +%Y%m%d-%H%M%S)-<pid>-<script>`. The stamp alone resolves to
the SECOND, so before the process id joined it, a loop that started several
sessions inside one second gave them all the same directory, and any probe that
APPENDS to a log wrote into the same file. The result was one directory whose
log read like a single long session, and every per-seed figure drawn from it was
wrong. This produced a false count on 2026-08-17: a 7-session, 51-level survey
figure had to be withdrawn and re-measured at 60 levels over eight isolated
seeds (commit `0b5b59b`, bd `inc-uh0`). `dump_save.sh:79` carried the same
defect and got the same fix. `check_headless.sh` assertion 11 is what stops it
coming back: it starts two sessions at once with no `INCURSION_RUN_DIR` and
fails if they report one path.

**The rule still holds: pass a unique `INCURSION_RUN_DIR` for every run in a
loop, then count the run directories and confirm the count equals the number of
runs before you believe any per-seed number.** A name you chose says what the
run was for, which a pid does not, and the count is the only thing that proves
the runs stayed apart. `soak.sh:59` does this, and so does every check that
drives more than one session (`check_headless.sh:293`, `:317`, `:327`, `:340`,
`:362`; `check_layout.sh:89`; `check_dump_save.sh:97`;
`check_load_corrupt.sh:76`). `check_race_feats.sh:29-30` does NOT — it takes the
timestamped default and parses the `run:` line out of the harness output. That
is now safe in a loop as well, because the default name is unique, but it still
tells you nothing about which run was which.

---

## 5. The depth ceiling: no session reaches depth 11

Wizard mode's `Ascend / Descend Depth` refuses any depth above the dungeon's
`DUN_DEPTH` constant. `src/Debug.cpp:811-814` reads:

```c
if (i < 1 || RES(m->dID)->Type != T_TDUNGEON ||
    i > (int16)TDUN(m->dID)->GetConst(DUN_DEPTH))
{
    IPrint("Invalid depth.");
```

The starting dungeon, The Goblin Caves, declares `DUN_DEPTH 10`
(`lib/dungeon.irh:17`). So depth 10 is the floor of every scripted session, and
every request for 11 or more prints `Invalid depth.` and generates nothing.

Two key-script headers claimed otherwise. Both are now corrected in place.

| Key script | The claim that was false | What is true |
|---|---|---|
| `tools/keys/dive.keys` | "Roughly 45 levels per session, down to depth 25 and back up." | It asks for 36 depth jumps: 2 down to 25, then 24 back up to 2. Only 14 are accepted, and it visits at most 10 distinct levels. |
| `tools/keys/dive12.keys` | "straight down to depth 12, and stop" | It asks for depths 2 to 12. 11 and 12 are refused. It stops at depth 10. |

The other key scripts under `tools/keys/` make no depth claim, and I checked
each one. `find-altar-scout.keys` says only "dive through several levels", which
is true. `explore*.keys`, `chargen*.keys`, `smoke.keys`, `followers.keys`,
`marathon.keys`, `modcheck.keys`, `dragonkin-*.keys` and `find-altar-diag.keys`
name no depth, and neither does any of the `prestige-*`, `sacrifice-*`,
`save-*`, `underdark-*` or single-purpose scripts added since. Re-check with
`grep -il depth tools/keys/`, which names five files: `dive.keys`,
`dive12.keys`, `followers.keys`, `find-altar-scout.keys` and
`find-altar-diag.keys`.

Evidence, tier Observed. A `dive12.keys` run leaves four screen dumps, and their
own status lines settle it:

| Dump | Status line | Depth |
|---|---|---|
| `0001-arrival` | `The Goblin Caves: Entry Chamber    010m` | 1 |
| `0002-depth6` | `The Goblin Caves: Underground River  060m` | 6 |
| `0003-depth12` | `The Goblin Caves: Maze              100m` | **10**, and the top line reads `Invalid depth.` |
| `0004-shutdown` | `The Goblin Caves: Maze              100m` | 10 |

The status line prints ten units per depth, which the first two rows prove
without reading any code. The screen labelled `depth12` is a depth 10 screen
carrying the refusal message. Seen in four independent sandboxes at
`logs/layout/20260817-201245-27731/{a1,a2,b1,b2}/logs/screens/`.
`logs/` is gitignored (`.gitignore:29`), so that path exists only on the machine
that ran it; re-derive it by running `dive12.keys` yourself. Corroboration from
committed history: commit `0b5b59b` reports "all three sessions that reached
depth 10" as the deepest result over eight seeds.

**Consequence.** Anything that sizes a measurement by counting the depth-jump
lines in a key script overcounts by about 2.5 times. Anything looking for a
defect that needs depth 11 or deeper cannot find it with these scripts at all.

---

## 6. The files that matter in tools/

Not every file here is alive. Statuses: **LIVE** — use it.
**BUILD INFRASTRUCTURE** — part of producing or shipping a binary, not a
diagnostic. **SUPERSEDED** — something else does the job better; kept for
history. **DEAD** — its reason to exist is gone.

No file is marked DEAD today. Nothing marked SUPERSEDED is deleted: marking is
the job, and each still explains an older log or an older commit.

### The harness

| File | The question it answers | Status |
|---|---|---|
| `headless.sh` | What did one scripted session of this build do? | LIVE |
| `soak.sh` | What do N sessions over N seeds complain about? | LIVE |
| `play.sh` | Interactive launcher for a real session, with the map audit, save probe and character probe on. Uses the real `save/`, by design. | LIVE |
| `dump_save.sh` | What is in this `.sav`, without playing the game? Wraps the binary's `-dump` in the same sandbox `headless.sh` uses. Defaults to `./incursion-headless`; `INCURSION_BIN=./incursion` works too since 2026-08-18 and gives a byte-identical report. | LIVE |
| `merge_landed.py` | The git merge driver for `lib/landed.irc` (merges the include lines, master's first, and refuses a malformed line) and `tools/resource_order.ledger` (always master's copy). `.gitattributes` names it; `tools/worktree.sh` sets `merge.landed.driver` and `merge.landed-ledger.driver`. `--selftest` builds scratch repositories under `logs/` and needs no game. Spec `docs/superpowers/specs/2026-10-31-no-shared-tail-design.md` 4.2 and 4.4. | NONE |
| `opencode/loop_check.py` | Is one opencode step a DeepSeek failure? Reads an `events.jsonl`, strips ``` code fences, and flags the first step that hits ANY of three rules: 15+ distinct short lines each repeated 3+ times (2000-token floor), a line that begins (after leading whitespace) with the native tool-call markup (`<|dsml|` or `</|`, the model printed it as text, no token floor), or one line of any length repeated 40+ times (2000-token floor). Exits 1 with the step's tail, 0 otherwise. `tools/opencode_ds.sh` passes it to `tools/watchdog.sh --canary` so a loop that keeps writing is stopped where the idle limit cannot see it (inc-uxmf, inc-w431). Fixtures: `tools/fixtures/opencode-loop/` and `tools/opencode/fixtures/`. | LIVE |
| `opencode/record_proxy.py` | What was the exact HTTP request a DeepSeek model call sent? A stdlib recording proxy that `tools/opencode_ds.sh` starts outside the sandbox in front of DeepInfra, records every request body as `NNNN.request.json`, every streamed response as `NNNN.response.txt` and a `NNNN.meta.json`, and relays the client's Authorization header without ever writing it or any key to a file. Set `INCURSION_DS_UPSTREAM` to point it elsewhere (inc-oehi). | LIVE |

`run_probe.sh` was **deleted on 2026-08-18**. Its own header said "Delete this
script once the saved-game position bug is fixed", and that bug is fixed:
`docs/REPORTING-GATE.md:589` records `*((long*)&hm)` destroying the player's
position as a closed fix, and `src/AbiCheck.cpp:11` now gates the type widths it
depended on. It was also redundant — `play.sh` sets the same two probes and more
(`play.sh:41-49`) and prints a report afterwards, which `run_probe.sh` did not.
Nothing invoked it; the only references were documentation. See
`docs/DEVTOOLS-AUDIT.md` for the audit that removed it.

### The regression gate

| File | The question it answers | Status |
|---|---|---|
| `gate_lib.sh` | Sourced, not run. Turns a soak directory into the numbers the gate compares, and pins the settings file. | LIVE |
| `gate_record.sh` | What does this build complain about, recorded as the thing later builds are measured against? | LIVE |
| `gate_compare.sh` | Did anything get worse since the baseline? | LIVE |
| `check_gate.sh` | Does the gate actually bite? Feeds it made-up logs in about a second. | LIVE |
| `nightly_verify.sh` | The wrapper a branch must clear: both builds, the Linux cross-build, the layout sweep, `gate_compare.sh`, then every check that declares a gate tier, ratcheted against a recorded base. `--selftest` drives its own verdict table over made-up checks. A full pass leaves `nightly-verify-pass.txt` beside the base. `--reuse-pass`, which `finish_bead.sh` runs, re-runs only the cheap tier when that record matches the files on disk, the base and the toolchain and is under 24 hours old; otherwise it is `--compare`. | LIVE |

### The shared library for new checks

| File | The question it answers | Status |
|---|---|---|
| `check_lib.sh` | Sourced, not run. Holds the scaffolding every behavioural check repeats -- the seeded sandboxed session, the screen assertions, the build -- and makes `docs/VERIFICATION.md` step 2 one line: `<check> --prove-red` breaks the fix, rebuilds, re-runs the check, restores the source and reports whether the check went red. Proves itself with `--selftest`. | LIVE |

Written for new checks only (bd inc-le1m). The checks already in this
directory are not migrated: rewriting checks that work risks quietly breaking
one that guards a real defect, and buys no behaviour. Read the header of
`check_lib.sh` for a whole check written with it, which is about a dozen lines.

### The regression checks

A new check adds its row to this table, in alphabetical order.
`check_readme_checks.sh` fails the gate on a check that has no row here.

| File | The question it answers | Status |
|---|---|---|
| `check_abi.sh` | Did any save-format type width move, and does anything cast a handle to a pointer? | LIVE |
| `check_ability_descs.sh` | Does every live class ability have a description, do the two ability-name tables still agree, and does every newly granted ability land in `tools/ability_descs.live` or `tools/ability_descs.exempt`? | LIVE |
| `check_abs_path.sh` | Does the game still resolve `argv[0]` to an absolute path? **Unsafe, see §7.** | LIVE |
| `check_activate_stack.sh` | Does activating one item out of a stack leave the stack whole, and still fire the effect? | LIVE |
| `check_add_decision.sh` | Does the documented way to add a decision fill every `.char`, and does every build pass after it (spec B18)? On a copy of every `.char` under `logs/`, two keys that every file states play the new decision: each file loses all lines of the key and fails to build with `missing line`, `tools/fill_chars.sh` restores lines until it builds, and neither tool names a key. Mutation: one file left unfilled turns the set build red for that file only. It proves the fixture half; the C++ half (a key table line) needs a rebuilt binary. | LIVE |
| `check_aid_casting_bonus.sh` | Does a positive A_AID bonus raise a druid's primal casting term as well as a mage's arcane one? | LIVE |
| `check_aid_desc.sh` | Does the Aid description in `lib/pspells.irh` say "1d8 ... at 3rd level, 2d8 at 5th", matching its `LEVEL_EVERY4` value, rather than the old "starting with 1d8 at 3rd level" step-every-four-levels wording (inc-1o01)? | LIVE |
| `check_air_ring_spell.sh` | Does the Elemental Command (Air) ring description name the granted staff-spell "gaseous form", rather than the phantom "wind column" that exists nowhere in `lib/`? | LIVE |
| `check_alienist_drain.sh` | Does each Alienist summoning drain the held mana its page names (Summoned Creature's CR x 2), the mana that never regenerates? | LIVE |
| `check_alienist_live.sh` | Does the Alienist's Surreal Presence field exist and speak? A kobold summoned beside her must read "seems unsettled". | LIVE |
| `check_align_coercion_play.sh` | Does a Neutral character who states a Lawful desired alignment become Lawful Neutral through the ordinary Issue Request command -- the game printing "You are now Lawful Neutral." and the character sheet's Align line changing? | LIVE |
| `check_align_lawchaos.sh` | law/chaos alignment drift mirrors good/evil | LIVE |
| `check_align_leave_chaotic_play.sh` | Does a Chaotic character whose desired alignment is Neutral stop being Chaotic through the ordinary Issue Request command -- the game printing "You are now True Neutral." and the character sheet's Align line changing? | LIVE |
| `check_align_treachery_play.sh` | Does a Neutral character who states a Chaotic desired alignment become Chaotic Neutral through the ordinary Issue Request command -- the game printing "You are now Chaotic Neutral." and the character sheet's Align line changing? | LIVE |
| `check_alignment_drain.sh` | Does wielding a weapon opposed to your alignment drain two levels each time, and keep them after you unwield it? A level 5 Chaotic Good warrior wields an unholy sword twice (inc-qaav4). | LIVE |
| `check_alignment_drain_death.sh` | Does a wield that kills the wielder end the game cleanly? A level 1 Chaotic Good warrior wields an unholy sword and answers y to "Die?"; no ASSERT or crash may follow (inc-qaav4). | LIVE |
| `check_alignment_drain_edges.sh` | Does the alignment drain hold at its edges? A level 2 character lives at 0 XP, a level 1 character is asked to die, and a balance weapon drains Chaotic Good but not Lawful Neutral (inc-qaav4). | LIVE |
| `check_animal_kinship_prose.sh` | Does the Ring of Animal Kinship description drop its false "+3 or higher" untrained-use threshold, stating plainly that it lets you use Animal Empathy with no ranks -- which its skill bonus and the `SkillLevel` use-gate already permit? | LIVE |
| `check_antitoxin_comment.sh` | Does the comment above Neutralize Poison in `lib/pspells.irh` state that antitoxin only adds to poison saves, rather than the old claim that it covers the cure (inc-gmrj)? | LIVE |
| `check_api_arity.py` | Does any script API declaration in `inc/Api.h` bind an argument to the wrong C++ parameter? | LIVE |
| `check_app.sh` | Can a stranger download `Incursion.app` and open it? | LIVE |
| `check_area_radius.sh` | Does a globe or field with radius value N reach N squares? `INCURSION_AREA_PROBE=1` casts Bless (radius 6) at allies at distances 5, 6 and 7, and Silence (radius 4) to compare its first pulse with its lasting field at distances 3, 4 and 5. FAIL, INCONCLUSIVE or missing results exit nonzero (inc-lmw4). | LIVE |
| `check_fire_items.sh` | Does fire burn the items a creature exposes and the items on the floor by the rule (inc-3hklb Phase A)? Melee fire and a flaming arrow burn none. A Fireball burns every exposed item by the damage taken minus hardness when the save fails, none when it succeeds, and a floor scroll inside its radius but not outside. Resistance counts once and immunity protects. A burned-up pack spills its scroll. Probe: `INCURSION_FIRE_ITEMS_PROBE`. |
| `check_stuck_push.sh` | Does a stuck creature survive a push that names no pusher, the event a bull rush's follow-up sends (inc-khgjs)? It must not crash, must not move, and must take no battering damage. Probe: `INCURSION_STUCK_PUSH_PROBE`. |
| `check_wake_all.sh` | Does the wizard command "Wake Every Creature" leave no sleeping creature on the level? `INCURSION_WAKE_PROBE=1` puts every creature to sleep first (23 on the fixture's level), then the command runs; the check needs a nonzero count before and zero after (inc-b0ziu.2). | LIVE |
| `check_armour_model.sh` | Does the armour model penetrate coverage by grade and subtract from damage, with natural armour and a worn suit penetrated independently? | LIVE |
| `check_aura_of_menace.sh` | Does a hostile creature entering an Aura of Menace (a lantern archon summoned in wizard mode) get the save and its -2 penalty or immunity, and (hit mode) does landing a blow on the owner end the penalty? Seeds 4 and 5. | LIVE |
| `check_aura_circle.sh` | Does the SDL build draw an aura as a round pixel circle that shows on cells the player sees and never on a cell out of sight? Runs the SDL build hidden with the frame recorder (`INCURSION_AURA_SCENE=1`) and reads the last frame's pixels with `tools/bmp_pixel.py`. Red: remove the visibility clip in `DrawAuras` (inc-jw0hw). | LIVE |
| `check_auto_terms.sh` | With Auto-Offer Terms on, does a lawful good paladin who attacks a fleeing ogre offer terms first, skip the attack when the ogre accepts, and attack with no prompt when it refuses? Does magic fear (a rules refusal) still give the "Confirm attack fleeing victim?" prompt, and does option off give the prompt and no offer? Seeds 1..40; `--prove-red` forces the option off and expects a failure (inc-gfq2). | LIVE |
| `check_autoknock.py` | Analyser behind `check_autoknock.sh`: reads the auto-knock probe log, fails on a missing case or log, and proves itself with `selftest` on a good and a bad log (inc-e3oo). | LIVE |
| `check_autoknock.sh` | With Auto-Knock Locks on, does kicking a locked door cast only a spell that both passes and unlocks (Knock, Warp Wood), and kick instead when the only spells known are Levitation or Wizard Lock? `INCURSION_AUTOKNOCK_PROBE=1` calls the real `TryToDestroyThing` once per spell set; `--selftest` proves the analyser (inc-e3oo). | LIVE |
| `check_autoloot_packs.sh` | Does AutoLoot put an item its full pack refuses into the next unlocked container held in a slot, with no prompt, while a bag inside the pack gets nothing and an all-full case still ends at the inventory screen (inc-f99j)? | LIVE |
| `check_autoloot_sort.sh` | Does the AutoLoot checklist list items most valuable first by what the player can know (known item by true price, hinted item by the middle of its hint's levels, anything else by plain base price), and does an unidentified, unhinted +5 warhammer sort with plain items instead of by its true price? `INCURSION_MULTISELECT_COLOR_PROBE=s` stages five floor items and logs the drawn rows (inc-ibzyp). | LIVE |
| `check_autopickup_packs.sh` | Does AutoPickupFloor merge and auto-stow into eligible slot containers, skip locked/nested bags, and retry after refusal (inc-4reo)? | LIVE |
| `check_effect_formation.sh` | Does each wall, forest, fog, caltrop and pit effect form in the order its ruling names (sweep, middle-out, clumps, grow, billow, fling), and does the drawn set of squares equal the set the game changes? Runs the effect reel's formation clips in the posix build and reads its `REEL_FORMATION` lines (inc-jw0hw). | LIVE |
| `check_effect_light.sh` | Does each kind of magical effect light its squares and reach while it shows, in its damage type's color, and leave the light map as it was when it ends? `INCURSION_EFFECT_LIGHT_PROBE=1` casts balls, a globe, a beam, missiles, a ray and auras in a dark room and grades the light at the effect's own phase hooks; an effect out of the player's sight adds none (inc-jw0hw). | LIVE |
| `check_effect_light_grade.sh` | Does a stronger grade of a lit effect (Drain, Light Ray, lightning trap, Inflict Wounds) add light one square farther per grade, leave the basic grade's light unchanged, and stay capped at the effect's own color? `INCURSION_GRADE_PROBE=1` lights each grade on one square of a dark room (inc-jw0hw). | LIVE |
| `check_effect_light_table.sh` | Does the engine decide each reel effect's glow (lit or unlit) and light color as `tools/fixtures/effect-light-table.tsv` records from the review rulings? `INCURSION_EFFECT_LIGHT_TABLE=1` logs the decision for every reel effect without casting; FAIL on any mismatch, on an effect missing from the table, or on a row that matches no effect. FAIL exits 1, INCONCLUSIVE 2 (inc-jw0hw). | LIVE |
| `check_effect_motion.sh` | Does Wall of Fire light its squares for as long as it stands, and do Tremor, Earthmaw, Boots of Thunder, Animate Objects and Othello's dance shake only what they move, on every frame, with the caster left out? Runs those clips in the posix build and reads the probe's `REEL_WALLLIGHT` and `REEL_MOTION_*` lines (inc-jw0hw). | LIVE |
| `check_effect_reel_list.sh` | Does the effect reel list every blast, globe, aura field and breath type that `lib/program.i` declares? Counts them by text, runs `INCURSION_EFFECT_REEL=1` headless, and compares per kind; skips for effects that prompt are counted. FAIL exits 1, INCONCLUSIVE 2 (inc-jw0hw). | LIVE |
| `check_effect_reel_scenes.sh` | Does each effect reel scene hold what its effect acts on (undead, corpses, floor items, six kobolds, a thunderbeast, a skull), and does the effect act on it? Runs those clips in the posix build and reads the probe's `REEL_SCENE`, `REEL_FIELD`, `REEL_STATI` and `REEL_HP` lines (inc-jw0hw). | LIVE |
| `check_effect_reel_shapes.sh` | Does each single-effect reel clip draw the shape and color its ruling names (projectiles, pillars, darts, thrown items, bursts, rings)? Runs those clips in the posix build and reads the probe's `REEL_STEP`, `REEL_RING` and `REEL_GEOM` lines (inc-jw0hw). | LIVE |
| `check_ball_shape.sh` | Does a ball strike the disc of its radius in open floor, run its volume along a corridor and stop at a closed door, strike the same squares in and out of sight, draw ring by ring at 70 ms then hold 300 ms, scale by Enlarge and Focus, and agree with the monster prediction? `INCURSION_BALL_PROBE=1` builds its own terrain and casts Fireball and an Enlarged Hellstorm from a loaded priest. FAIL exits 1, INCONCLUSIVE 2 (inc-az4d2). | LIVE |
| `check_cone_light.sh` | Does a bullseye lantern light exactly the 45-degree cone about its carrier's facing, out to its range, stopped by walls and in its own color, and does the cone turn on a step, a punch and a throw (inc-0hdyu)? `INCURSION_CONE_LIGHT_PROBE` (`src/ConeLightProbe.cpp`) logs the source's footprint and the engine's line-of-light flag per cell; `tools/cone_light_check.py` computes cone, range and wall shadow itself. Attack rolls are forced; step D casts Magic Missile through `Creature::Cast`. `--selftest` plants good and bad footprints. | LIVE |
| `check_gnome_lantern_kit.sh` | Does a newly created gnome carry a bullseye lantern in the light slot and no brass lantern (inc-0hdyu)? Point Buy gnome warrior made in the run by `tools/keys/gnome-lantern-kit.keys`; the check reads the dumped inventory screen. | LIVE |
| `check_cone_shape.sh` | Does a cone strike the quarter circle of its length (allies too), spread along a one-wide hallway to the same volume with the caster struck, stop at a wall, centre on an off-axis target, draw one band per frame at 70 ms then hold 300 ms over exactly the struck squares, agree with the monster prediction, and is only a gold dragon's breath a cone (a black dragon's breath and a frog's spit stay beams)? `INCURSION_CONE_PROBE=1` builds its own terrain and casts Cone of Cold, Ice;wand and the Dragon tattoo from a loaded priest, with `INCURSION_FORCE_SAVE_ROLL=1`. FAIL exits 1, INCONCLUSIVE 2 (inc-epzc0). | LIVE |
| `check_bane_list_damage.sh` | Does an identified Sylvan Scimitar, a weapon with a `BANE_LIST`, deal "+2d6 bane" on a hit against a listed paragon black orc and not against an unlisted paragon kobold (inc-1mec)? Seed 1, `tools/gates/Options.Dat`. | LIVE |
| `check_bardic_ability_feat_text.sh` | Does the Improve Bardic Ability feat text in `src/FeatTab.cpp` say each study gives "one more Storycraft plus to spend", matching `AbilityLevel(CA_STORYCRAFT)`, rather than the old "You don't gain any additional Storycraft plusses" (inc-v8nl)? | LIVE |
| `check_bead_dupe_wiring.sh` | Does `tools/bead_new.sh` refuse a draft that `tools/bead_dupes.py` calls a duplicate, and does `tools/finish_bead.sh` STEP 7 report duplicates without ever failing a landing? Offline: `bd`, the engine's verdict and the publish checker are stubs, and `finish_bead.sh` runs only its tail, in a throwaway repo. | LIVE |
| `check_bead_dupes.sh` | Does the duplicate judge still find a known duplicate? Re-filing inc-056c's own text MUST surface inc-41kg. `--selftest` runs the offline engine selftest alone; the full run needs the OpenRouter key and the network, and exits 2, never 0, without them. | LIVE |
| `check_bead_new_gate.sh` | Does `tools/bead_new.sh` actually refuse a bead that is not fit to publish, and pass one that is? Both `bd` and the checker are stubbed on `PATH`, so the run files nothing and deletes nothing -- a deliberately broken bead filed by a test would block the next commit in the tree exactly as a real one does. Also asserts that the wrapper checks the id it just filed, and that `--dry-run` checks nothing. | LIVE |
| `check_bead_evidence.py` | Does the bead's branch carry an `AC<n>: <evidence>` line, in a commit message, for every acceptance criterion of the bead? `tools/finish_bead.sh` runs it at STEP 2b and refuses the landing otherwise. A line that says not observed, Traced only, unverified, untested or deferred passes only when it names an open follow-up bead or an exception recorded in the bead's notes. A bead with no criteria passes. `--selftest` proves each refusal and each pass against scratch beads and a scratch repository. | CHEAP |
| `check_bead_publish.py` | Does every bead created since the last commit have a non-empty description and carry exactly one of `public` or `internal`, and does a new `public` one carry the sections a stranger needs to reproduce it? Wired into `.beads/hooks/pre-commit`, so it blocks a commit, except on the overnight harness's own `nightly/` branch, where it warns. `tools/sync_issues.sh` publishes the description and never the notes, so an undescribed bead reaches the tracker with an empty body; the label decides whether it is shown at all, so an unlabelled bead is an invisible one. | LIVE |
| `check_beginner_kit.py` | The oracle behind `check_beginner_kit.sh`: derives the expected Beginner's Kit from the NECESSITIES rows in `lib/dungeon.irh`, the item types and `SKILL_KIT_FOR`, then compares it with the kit-on minus kit-off stacks read from `KIT_STACK` and `KIT_FACTS` lines. `--selftest` runs without a game. `gate: none`; the gate runs the `.sh`. | NONE |
| `check_beginner_kit.sh` | Does the Beginner's Kit follow Roark's NECESSITIES list (inc-rt8l)? Five seeded builds (`tools/keys/kit-*.keys`) run with the kit on and off; the difference must match each row's kit count and type rule (darkvision, Climb ranks, no duplicate skill tool, 24 identify scrolls, 3d2+4 food). `--selftest` runs the oracle alone; `--prove-red` drops the darkvision rule and must fail. | LIVE |
| `check_belt_potion_stack.sh` | Does a healing potion on the floor, including one a killed monster dropped (loot claim), stack into a matching healing-potion stack in a belt slot, by autopickup and by manual pickup (inc-s1m5)? | LIVE |
| `check_bestow_curse.sh` | Does Bestow Curse give a player caster a menu of its three SRD curses, honour the ability chosen, and pick one at random with no menu for a trap, a monster or any other non-player source? Does ESC leave both menus un-cancellable rather than write an invalid ability index? Does the ability curse floor a kobold's Str 6 at 1, the misfortune curse take -4 off attack/saves/a skill while leaving armour class alone, and the hesitation curse cost a cursed player and a cursed monster 35%-65% of 200 timed actions -- rolling once per game tick, never once per ChooseAction call, at the cost of one standard action at current speed -- with no player prompt on a lost one? Does Remove Curse clear all three and Dispel Magic clear none, and does a repeated curse do nothing (inc-p0h1)? | LIVE |
| `check_black_glyph_examine.sh` | Does examining an item with a black glyph show its full title and description? `Item::DescribeWithTitle` wrote a black glyph's color code as a NUL, which ended the popup text after "('". The check makes the always-black Shadowcraft spellbook through the wizard menu, examines it, and fails when the title is cut or the description is missing; a Potion of Light is the control. | LIVE |
| `check_blasphemy_fatigue.sh` | Does Blasphemy charge its promised two fatigue points exactly once? The spell's Desc promises two but its script never charged any, and because it is an area globe a charge in `EV_MAGIC_HIT` would cost two per creature hit. The opt-in `BlasphemyProbe` casts through `EV_EFFECT` with two creatures in range and reads the caster's fatigue: a paid cast drops it by two, a one-fatigue caster ends at -1, and a caster past the exhaustion threshold who declines the prompt aborts with fatigue unchanged and no creature affected. | LIVE |
| `check_blind_fight_miss.sh` | Does an attacker WITH the Blind-Fight feat, attacking a victim it cannot see, get the 25% miss chance the game's own help promises -- rather than the 50% the buggy `HasStati(FT_BLIND_FIGHT)` gives when the attacker is not CHARGING (FT_BLIND_FIGHT == CHARGING == 75)? | LIVE |
| `check_bloodspear_bane.sh` | Does the Bloodspear carry bane against all five races its page names? | LIVE |
| `check_bloodspear_lizardfolk.sh` | Does a lizardfolk wielder get the Bloodspear's +3 wounding tier, as its page promises? | LIVE |
| `check_bloodspear_orc_save.sh` | Is the Bloodspear's +4 saving throw versus spells restricted to an orc wielder, rather than granted to anyone who holds it? | LIVE |
| `check_bloodspear_regen.sh` | Does the Bloodspear start regeneration at 20 turns per critical-hit damage and extend it at 5 turns per later hit? | LIVE |
| `check_bloodspear_regen_duration.sh` | Does a Bloodspear critical grant the orc wielder regeneration for amt*20 turns rather than amt*5? | LIVE |
| `check_bolas_entangle_expiry.sh` | Does STUCK from a thrown entangling weapon end by itself? A kobold rogue throws bolas at a frozen bugbear; wizard "Examine Nearby Things" must show the bugbear's STUCK with a positive duration that lapses within 150 waits, with no escape-check roll printed. Red before inc-9smo: STUCK [Dur -1] never lapsed. | LIVE |
| `check_bonus_order.sh` | Does a creature's total for an attribute stay the same whatever order its same-type status bonuses are read in? The opt-in `BonusOrderProbe` gives the frozen lizardfolk monk magic-type Strength rows +1, +4 and -4, read forward and reversed; both sheets must show the baseline Strength, and rows +2, +3 must show baseline +3. Red before inc-t05z9: 14 in one order, 13 in the other. | LIVE |
| `check_book_notimp_listing.sh` | a spellbook's listing marks an unimplemented spell; an implemented one stays unmarked | LIVE |
| `check_book_section.sh` | books get their own Books inventory section | LIVE |
| `check_book_stack.sh` | identical unidentified books stack; a different book does not | LIVE |
| `check_boots_providence.sh` | Do the Boots of Providence pay their Luck bonus while carried, not only while worn? | LIVE |
| `check_bow_blessing.sh` | Does an altar blessing give the god's chosen weapon quality to BOWS and AMMUNITION, not only to `T_WEAPON` melee arms? `Character::IBlessing` used an exact `isType(T_WEAPON)` test, so Maeve's short bow and Xavias's arbalest (both `T_BOW`) and every `T_MISSILE` stack were only blessed. `INCURSION_IBLESSING_PROBE` builds a +1 item of each weapon type and calls the real `IBlessing`: arbalest/Xavias -> `WQ_QUICK_LOADING`, short bow/Maeve -> `WQ_CHAOTIC`, crossbow bolts/Maeve -> `WQ_CHAOTIC`, long sword/Asherath -> `WQ_ACCURACY` (the unchanged path). A missing, INCONCLUSIVE or unparsable case line is a FAIL, not a pass. | LIVE |
| `check_crowd_turn_cost.sh` | How many milliseconds does one game turn cost on a level crowded with 90 creatures, hostile or following the player, against the same level empty? Measures; sets no threshold, and fails only if a scenario cannot prove its crowd or its turn count. `--census` counts the squares the player remembers, `--profile hostile\|allies` takes a `sample` profile. Needs the posix build. inc-gst2. | LIVE |
| `check_weapon_types.sh` | Do places that test `isType(T_WEAPON)` exactly treat bows (`T_BOW`) and ammunition (`T_MISSILE`) as weapons? `INCURSION_WEAPONTYPE_PROBE` (`src/WeaponTypeProbe.cpp`) drives the real code at 11 sites with a bow, a bolt and a `T_WEAPON` control: Magic Weapon, Brand of Hatred, `getShopCost`, `PurgeAllQualities`, `Item::Damage` (energy), the hezrou's half damage, `GrantGear` (exotic proficiency), the ground-list sort, Kysul's gift (2000 pulses), Augment's menus and the sidebar's `ShowDamage` lines (key-driven, read from screen dumps). Not observed: the `Map::DaysPassed` loot weakening and the super-sneak branch (header says why). `--prove-red <site>` proves one of 15 mutations red per run (usage in the header). A missing or unparsable line is a FAIL. | LIVE |
| `check_weapon_finesse_prereq.sh` | inc-dkbaw: can a new Rogue 1 with Dexterity 11 and melee BAB +0 take Weapon Finesse, which has no prerequisites? Generates the character by chargen with Point Buy inside the run, reads the first-feat menu for `[a] Weapon Finesse` on page 2 and the saved character sheet (`INCURSION_CHAR_PROBE=1`) for the feat. `--prove-red` restores the old `FP_ATTR`/`FP_ABILITY` prerequisite rows in `src/FeatTab.cpp` and requires the check to fail. | LIVE |
| `check_act_overflow.sh` | Does `Monster::Initialize` overflow the 63-slot action list? `Monster::nAct` is reset only by `ChooseAction`, but the archer, rogue-archer and ranger templates call `AddAct(ACT_EQUIP)` from `EV_INITIALIZE`, so the 64th such monster initialised in one level generation fails `ASSERT(nAct < 63)` (`inc/Creature.h:1796`). `INCURSION_ACT_OVERFLOW_PROBE` Initializes 64 archer goblins and logs `nAct`; an ASSERT line, `nAct >= 63`, or a missing probe line fails. | LIVE |
| `check_door_bolt.sh` | Does a natural-attack breath through a closed door crash? `Magic::ABallBeamBolt` targets the door, then re-throws `EV_HIT` at it for a natural attack; `Creature::Hit` treats the door as a creature (a wild virtual call, SIGBUS). `INCURSION_DOOR_BOLT_PROBE` has a water mephit breathe at the player through a door; a signal exit or a missing completion line fails. | LIVE |
| `check_bracers_defense_page.sh` | Does the Bracers of Defense page state the two distinct rates: Defense Class equal to the magical plus and Coverage equal to twice the plus? | LIVE |
| `check_brawl_weapon.sh` | Does a fist still borrow the sword? An elf ranger holds his bow and carries his sword on his back, where the sheet will show both the Brawl and the Melee block, and the Brawl block must name no weapon at all. | LIVE |
| `check_brazier_prose.sh` | Does the Brazier Commanding Fire Elementals description say it can be lit three times per day, matching its `EF_3PERDAY` flag, rather than the "Once per day" it claimed before? | LIVE |
| `check_breath_dice.sh` | Does a breath weapon deliver the dice its statblock declares, and does a dragon's age still scale them? `Creature::SAttack` built the count from the declared dice plus twice the breather's Power and then assigned `max(1,e.Dmg.Number)` over the sum, and `e.Dmg` is zero for every caller on that path, so every breath in the game threw one die. Two sessions read a probe log, because each half alone can be passed by a wrong fix: a hell hound declares 2d6 and has no age template, and a red dragon declares 0d12 and takes every die from the template's Power. Unfixed 1d6 and 1d12, fixed 2d6 and, at Power 5, 10d12. The die sides never move, which is the control. | LIVE |
| `check_broken_door.sh` | Does a door still lie about being broken? Asserts the one predicate every reader asks, and runs a generated level to prove no door ends it closed and branded broken in a readable doorframe. | LIVE |
| `check_buckler_size.sh` | A buckler costs -1 to Balance on both Medium and enlarged Large bearers (inc-drmm). | LIVE |
| `check_build_gallery.sh` | Does a fixture build (`tools/build_fixture.sh`) leave the reincarnation gallery alone: no `gallery.dat` made, a real one unchanged in bytes and modification time, and the saved character at `GallerySlot -1`? Red when `Player::TouchGallery` loses its `GallerySlot < 0` early return (inc-10v7f phase 7a). | LIVE |
| `check_build_options.sh` | Does a build take its options from the `.char` file's `options:` line, so a walk that changed options on the creation option screen builds with the changed ones (`alter_options`, spec B11)? | LIVE |
| `check_build_seeds.sh` | Does a built character stay the same under 8 different `seed:` lines, outside the one allowlist in `tools/canon_compare.py` (spec V3)? | LIVE |
| `check_cannibal_alignment.sh` | Does eating a sapient corpse charge non-lawful (except orc/kobold/lizardfolk/drow eaters) and, for the eater's own race, non-good? Reads the character dump before and after a meal (inc-08js). | LIVE |
| `check_cannibalism_feat.sh` | Does the Cannibalism feat give a non-good character the Devouring benefit (XP from a corpse), and is it not offered to a good character (inc-08js)? | LIVE |
| `check_caustic_vitae_acid.sh` | Does Caustic Vitae deal acid damage, so an acid-immune victim takes only the half its own description says cannot be resisted? Two sessions read the victim's HP either side of the cast: the acid run puts a level-2 orc mage's bolt into an acid-immune stunjelly (which must lose only the game's own half-figure D) and the control puts the same cast into a bugbear with no acid resistance (which must lose the full 2D). A run with no victim HP line or no game damage line is a FAIL, not a pass. | LIVE |
| `check_cast_rules.sh` | Does the VERSION the player cast decide every rule, so a spell held arcane AND divine no longer gets the best of both? A frozen Priest/Mage, holding Protection from Evil from both sources, has the holy symbol and then the ring mail taken off in turn. `INCURSION_CAST_PROBE` logs a `CAST_RULES ... source=<..> focus=<book\|symbol\|none> dcattr=<Int\|Wis\|Cha> raw=<n>` line per cast: with the symbol off the arcane cast carries `focus=none` while the divine cast is refused with "You need to have a holy symbol equipped..."; with it on the arcane DC uses Int and the divine DC uses Wis; and the arcane raw chance falls in the ring mail while the divine one does not move. `--prove-red` keeps every held kind bit again, so the divine cast needs no symbol, its refusal never appears and the check exits 1 (inc-4999 phase 4b). | LIVE |
| `check_cast_version.sh` | Does the Spell Manager list each HELD VERSION of a spell as its own row, and does the version the player picks reach `Creature::Cast` as its own source? A frozen Priest/Mage who holds Protection from Evil from both arcane and divine opens the cast menu: two rows, tagged " (Arcane)" and " (Divine)"; `INCURSION_CAST_PROBE` then logs a `CAST_PROBE ... source=arcane` and a `source=divine` line as each row is cast. `--prove-red` makes `Player::CastSourceFor` ignore the version's own source code and always answer arcane, so the second probe line reads arcane and the check exits 1 (inc-4999 phase 4a). | LIVE |
| `check_chain_branch.sh` | Does every secondary arc of Chain Lightning start at the primary target's square, is no creature the target of two arcs, and do the secondary arcs grow together, one square per step, with one fade after the last arc ends? The effect reel probe casts the spell at a kobold with kobolds around it; `INCURSION_CHAIN_BRANCH_PROBE` logs each arc's start, end, target and drawn squares, each strike and each fade. A run that logs no arc is a FAIL. Goes red when arcs start at the last arc's end (B2) or are drawn one after another (B5) (inc-nrxo8). | LIVE |
| `check_chance.sh` | Does the success chance `SkillCheckChance` / `SaveChance` advertise match what `SkillCheck` / `SavingThrow` actually do, judged against the game's own probe log? | LIVE |
| `check_char_attribute.sh` | Does `tools/char_attribute.sh` prove which commit caused a difference between a converted `.char` and its old `.sav`, and fail when the proof is wrong? On the hand-written orc barbarian it undoes commit 95ddb886 (the free Cannibalism feat) in a scratch copy of the tree, builds the copy's binary and module, and builds a save that differs from today's tree only by that commit; with that save it demands PROVEN for the real commit, PADDING when an unrelated commit (bde7800d) is named beside it, UNEXPLAINED when only the unrelated commit is named, and NOT_REVERSIBLE (naming `src/Create.cpp`) for the Beginner's Kit commit 25c91507. `CHAR_ATTR_TOOL=<copy of the tool in tools/>` runs the check on a mutated copy (inc-10v7f phase 11c). | LIVE |
| `check_build_mem_cap.sh` | Does a fixture build that grows memory without bound stop at the memory cap (`INCURSION_BUILD_MEM_CAP_MB`, default 2048, read by `tools/build_fixture.sh`): exit 10 and a `BUILD FAILED:` line naming the cap, no process left alive? A fake binary that grows resident memory runs at a cap of 256 MB; the default is shown above 300 MB; a cap of `abc` exits 2; a committed fixture builds under the default (inc-r10je). Needs `ps`. | LIVE |
| `check_char_build_failures.sh` | Does a bad `.char` fail the build with one `BUILD FAILED:` line and exit 10: unknown key, malformed line, surplus value, missing line (with the line to add), unknown or ambiguous label, a name not in the module, a value out of range, a repeated request (spec B4), and a stated `perk_resist [n]: save confusion` line builds whatever the seed drew (a name that appears twice in the save-bonus table once failed the read; goes red with the `TextValFindFirst` fix reverted)? | LIVE |
| `check_char_convert.sh` | Does the conversion table of `tools/char_convert_map.py` set every kind of decision it converts? Damages a copy of the hand-written orc barbarian `.char` in six places (a hit roll, a perk, a feat, skill ranks, a kit quantity, the thrown quantity), converts it with the dump of the old `.sav`, and demands the converted file build the hand-written character; each of the six keys withheld must leave a difference (inc-10v7f phase 11b). Phase 11g: the arrival replay of `tools/char_arrive.sh` is proved on fixtures whose dump the replay changes, with four mutations that MUST go red (no replay, split point +1 and -1, seed tick +1), `INCURSION_KEYS_SKIP=abc` is refused, and `tools/canon_compare.py` reads the forced options from code and not from a comment. Phase 11h: the proof also holds the Location section (Position, Map) because every build stands where the walk stood before it made the map (`INCURSION_MAP_STREAM`), and goes red without that restore; the recorded range of `random()` with a negative argument holds every value the engine gives; the mutant copies of the tools are written under `logs/` and removed on exit. | LIVE |
| `check_char_dump.sh` | Is the canonical character dump (`tools/char_dump.sh`, `INCURSION_DUMP_CANONICAL=1 -dump`) fit to compare two characters? On two frozen fixtures it asserts that two loads dump identically, that every rID prints as a name, that no handle prints, and that each field class (per-level rolls, skill pools, creation record, kit with qualities, spells, stati) has a line. `--selftest` proves the handle detector without a build (inc-10v7f phase 3). | LIVE |
| `check_char_fixture.sh` | Does a built character fixture still load, and is he still the character his own sheet claims? Loads `lizardfolk-monk-seed1` (`tools/fixtures/chars/lizardfolk-monk-seed1.char`, built into the cache by `fixture_cache.sh`) and reads his name, race, class and Strength off the character sheet. The oracle is the sheet of the same build, so a rebuilt fixture moves the expectations with it. Two structural assertions ride along: the cached `.sav` is byte-identical after a run that loaded AND saved it, and the run played its own copy. | LIVE |
| `check_char_item_fields.sh` | Does a stated kit item become the item with its plus, flags, quality, charges, status and bane (`CreationMakeItem`, spec B2)? | LIVE |
| `check_char_tools.sh` | Do the fill and rekey tools of the fixture builder still work on a copy of a real `.char`: a removed line comes back with `tools/fill_chars.sh` and the file builds, a complete set stays byte-identical, a key or value renamed with `tools/char_rekey.sh` and back leaves every byte, and a rename onto an existing key or value is refused (spec A5)? Phase 11g: a value rename also renames the name inside contexts (`hp_roll [Barbarian]`) and inside the item, effect and quality fields of item keys, whole names only, with two mutated copies of the tool that MUST fail? | LIVE |
| `check_chargen_escape.sh` | Does ESC at a character-creation menu offer to abandon the character, restore the same menu unchanged when that offer is refused, and return to the main menu rather than entering play with a half-made character? | LIVE |
| `check_chasm_swap.sh` | When a swap pushes a creature that cannot fly onto a chasm square, does it fall and does the game keep running? `INCURSION_CHASM_SWAP_PROBE` puts a levitating player over a chasm next to a friendly horse, and the player walks into the horse. Goes red (exit 139) without the guard after `TerrainEffects()` in `Creature::Walk` (inc-06ndv). | LIVE |
| `check_circle_creator_death.sh` | When the player kills one of two overlapping archons, does the survivor stay lit? Fixed: survivor alive and white count 1. Unfixed: survivor alive and white count 0 -- alive in the dark, the reported symptom. | LIVE |
| `check_circle_no_stack.sh` | Do overlapping magic circles refuse to stack? An evil player between two archons must take -3, not -6, while still holding both status rows, because the leave path needs one row per granting field. Fixed `Hit:-2/-4`, unfixed `Hit:-5/-7`. | LIVE |
| `check_circlet_blasting_prose.sh` | Does the Circlet of Blasting description scope its base 5d8 damage to living creatures, matching its base `EA_BLAST` `tval: MA_LIVING` code and its Searing Light twin, rather than the "everything else" it claimed before? | LIVE |
| `check_citations.sh` | Does every code citation in an outgoing document resolve in the tree it claims to cite? | LIVE |
| `check_claude_budget.sh` | Does `tools/claude_budget.py` put `sonnet` first in the coding route only while Claude weekly usage is below the day's threshold (10, 25, 35, 45, 55, 65, 100 percent on days 1–7), with the boundary strict and a reset window counted as 0% used? A missing, non-JSON, non-UTF-8, out-of-range or hour-old usage file must give unknown (exit 2), never `sonnet-first`. Fully offline against temp files and a pinned clock. `--prove-red` moves the day-7 threshold to 65 and the day-7 case must fail (inc-cfnm). | LIVE |
| `check_cleanup_removal_event.sh` | Does reference cleanup narrow removal to the rows referring to the dying source, and keep the inline fallback that guarantees forward progress? The `EV_REMOVED` event on this path is not new -- the base code already delivered it, measured on a clean HEAD build. Structural only: the narrowing's behavioural oracles are `check_circle_creator_death.sh` and `check_overlapping_modifier_fields.sh`, and the fallback guards a restart loop nobody has reproduced. | LIVE |
| `check_cleave_illusion.sh` | Does Cleave from a killed illusion crash `Creature::Damage` (`getIllusionFlags` ASSERT `'s'`, then null dereference)? Probe `INCURSION_CLEAVE_ILLUSION_PROBE` runs ILLUSION (first victim an illusion at 1 HP, real bugbear beside) and CONTROL (first victim real), and requires a logged Cleave with no crash in both. Passes since the inc-k0e1 fix. | LIVE |
| `check_cloak_damage_live.sh` | Do the cursed cloaks Frostbite and Fireburn change the damage their wearer takes? Probe `INCURSION_CLOAK_DMG_PROBE` wears each cloak through `EV_WIELD`, proves the TRAP_EVENT status was granted, and takes fixed 20-point cold and fire hits through the real `EV_DAMAGE`: Frostbite must make cold 30 and leave fire 20, Fireburn must make fire 25 and leave cold 20, against a no-cloak baseline of 20 (inc-7s7n). | LIVE |
| `check_cloak_resistance.sh` | Does a +3 Cloak of Resistance grant resistance rather than magic? One session reads all three saving throws with the cloak alone and with auspicious +2 armour; the control stays fixed and the smaller same-type bonus must not stack. | LIVE |
| `check_clock_advance.sh` | Does the game-time oracle still catch a scripted run that burns keys while no game time passes? | LIVE |
| `check_close_gate.sh` | Does `tools/close_gate.py` refuse `bd close <id>` while the bead's branch `refs/heads/<id>` is still unlanded, allow an unknown id, honour the `-r`/`--reason`/`-m`/`--message` option values, ignore `cd` chains and non-close subcommands, honour the `INCURSION_CLOSE_GATE_OFF=1` bypass, ignore non-Bash tools and allow on garbage input (inc-79p2)? | LIVE |
| `check_command_leader_link.sh` | Does a creature the player charms, dominates or commands keep the summoner link `MakeCompanion` gives it, and do two such companions leave each other alone? Dominates two kobolds in turn, reads the game's own Examine dump for the link and for both hostility directions, then unfreezes monsters for 40 turns and reads the message log for one striking the other. | LIVE |
| `check_command_menu_gating.sh` | Do the Combat (C) and YUse (Y) menus still hide every verb with no implementation, and every verb whose character prerequisite is unmet? It dumps both menus before and after a wielded Quickblade grants Whirlwind Attack: the gated combat row appears only after the feat, and the dead Yuse rows stay absent either way. | LIVE |
| `check_command_pools.sh` | Does each command type get its own pool and cap, and does the Evil domain's devil/demon command power grow with priest levels only? Makes a Priest 2 / Mage 3 Evil-domain drow and reads the Group CR Totals in the player dump: separate spider, devil and undead caps of 2, where the old code showed one cap of 5. `--prove-red` builds HEAD's sources and requires the failure. | LIVE |
| `check_command_prose.sh` | Does Command's description leave out the CR/level limit the code deliberately removed, rather than still promising "does not affect creatures whose CR is more than 2/3rds your level"? | LIVE |
| `check_comment_budget.sh` | Did a comment or `_PROBE` block in `src/` or `inc/` appear over the 30-line ceiling, or grow past its recorded size? Ratcheted against `tools/comment_budget.baseline`; `comment_budget.py` does the measuring. | LIVE |
| `check_commit_lane.sh` | Does every commit after `tools/commit_lane.since`, except the ones `tools/commit_lane.exempt` forgives by name, open with one of the seven lanes, and does every `rules:` commit name a design bead? | LIVE |
| `check_companion_trap.sh` | Does an animal companion route over a trap that sprang on a creature, and stop before a found trap that was avoided or never triggered (inc-47ws)? Probe `INCURSION_COMPANION_TRAP_PROBE` stages a wolf companion, a wall with one gap and a trap in the gap; a giant rat triggers the trap under `INCURSION_FORCE_SAVE_ROLL`. A no-trap mode proves the companion follows at all. | LIVE |
| `check_concentration.sh` | Does a maintained spell (inc-59lq) start concentration, block casts and attacks while it holds, end at once or after its tail when cancelled, force a Concentration check of DC 10 + damage + spell level on damage, and does a monster keep or stop concentrating by its hit points? Probe `INCURSION_CONCENT_PROBE` (and `INCURSION_CONCENT_MONSTER_PROBE` for the monster session); `--prove-red` mutates the DC. | LIVE |
| `check_condition_texts.sh` | Does every condition text on the Conditions screen say the same words as its help entry? It reads the condition text table in `src/Managers.cpp` and the States of Being section of `lib/help.irh`, and runs no game (inc-9m0e). | LIVE |
| `check_conditions_attack.sh` | Does the Conditions screen list Stunned, Blind, Confused, Nauseated, Hungry and Paralyzed, each with its duration and description? A scratch god inflicts one condition per session on the frozen orc-barbarian fixture; the check reads the status line before `d`, `C` and the Conditions box after, on the same turn (inc-9m0e). | LIVE |
| `check_illusion_cr.sh` | Does a cast illusion creature get the CR its spell script sets, max(1, Illusion skill / 2), on its first cast (inc-q4kjl)? Loads `elf-mage-spotted-seed1` and casts Phantasmal Force. Probe `INCURSION_PVAL_PROBE` (`ILLUSION_CR` line). Before the fix the script set the value too late and the first cast gave CR 0. No `--prove-red`: the mutation tool cannot change a `.irh`. | LIVE |
| `check_illusion_spotted.sh` | Does a watcher that identifies an illusion spell with Spellcraft while it is cast (inc-z1ba) save against the illusory creature and the illusory force at DC - 4, and a watcher that did not identify it at the full DC? Loads the non-innate caster `elf-mage-spotted-seed1`. Probe `INCURSION_DISBELIEF_PROBE`; `--prove-red` removes the 4 from `Thing::DisbeliefCheck`. Illusory terrain is not covered (no control reaches a level-4 spell or a terrain event). | LIVE |
| `check_true_illusions.sh` | Do the four inc-yam9 illusion rules hold? A passed Will save ends a non-Spectral illusion (R1); Spectral Force stays and a second watcher still saves (R2); a landed hit on an Improved illusion gives the attacker a save (R3); a psychosomatic collapse from an Advanced illusion triggers one (R4). Loads `elf-mage-illusions-seed1`. Probes `INCURSION_DISBELIEF_PROBE` and `INCURSION_TRUE_ILLUSION_PROBE`; `--prove-red` mutates each rule back, one site per run. | LIVE |
| `check_consumable_abort.sh` | Does a consumable survive an action the character refused to complete? Answers yes to the game's own "Stop reading?" offer and asserts the scroll stack did not move, then drinks a potion and asserts that one still goes. Reports a session whose Will save never produced the offer as INCONCLUSIVE. | LIVE |
| `check_convert_guard.sh` | Does `-convert` refuse the committed evidence fixtures, refuse an old v0 save with the release-4 message, and leave every file byte-identical? | LIVE |
| `check_cowl_warding_prose.sh` | Does the Cowl of Warding description state that its save-versus-spells and armour-luck bonuses scale with the magical plus -- +3 and +5 plus the plus -- rather than the flat "+4"/"+6" it claimed before, matching its `PLUS_ADD3`/`PLUS_ADD5` code? | LIVE |
| `check_creation_source_sites.sh` | Does every character-creation decision in `src/Create.cpp` go through the one creation source (`src/CreationSource.cpp`), with no `MO_RECREATE` or `reincarnate` branch left beside it? A grep over `src/Create.cpp`; `--selftest` re-adds one branch of each kind to a copy and must go red on each (inc-10v7f phase 4). | LIVE |
| `check_cure_critical.sh` | Does the Cure Critical Wounds effect roll the `4d8 + LEVEL_MAX20` its own description promises, rather than the `3d8` it paid before? | LIVE |
| `check_curses_pen_colour.sh` | Does the Linux terminal (curses) build send a pen-coloured character in its pen colour, not black on black? Runs the Skill Manager in `--tty` mode and reads the colour in force at the first unspent-rank star: it must be bold blue (inc-u69w). | LIVE |
| `check_damage_class.sh` | Do all sixteen places that ask whether a damage type takes hit points (`DTypeTakesHP`, the `DTypeHP` table in `src/Tables.cpp`) still answer as master did before inc-kx693? `INCURSION_DAMAGE_CLASS_PROBE=1` drives the real code at each site with types 13 and 14 (and all 77 types for Spell Fury), and the log must equal `tools/fixtures/damage-class.expected`; `--save` and `--save-reload` compare a reloaded character. | LIVE |
| `check_quality_class.sh` | Do the five places that decide whether a quality number is a weapon or an armor quality (`Weapon::ItemLevel`, `Armour::ItemLevel`, `QItem::ItemLevel`, the Augment quality menu, the Oil of Transformation loop) still answer as master did before inc-rddai? `INCURSION_QUALITY_CLASS_PROBE=1` drives the real code for every number 1..82, `QC s6` lines record the name `Item::Name` gives each quality number (inc-mafd8), and the log must equal `tools/fixtures/quality-class.expected`; `--save`/`--save-reload` compare a reloaded character, `--pack`/`--pack-reload` compare quality numbers on pack items across a save. | LIVE |
| `check_quality_growth.sh` | Can an author add a new weapon quality numbered above every shipped one (82) and have Weaponcraft offer it, the Oil of Transformation keep it, and the item name show it? Copies the tracked files into a scratch tree, applies `tools/fixtures/quality-grow.patch` (define, `QualityTable[]` row, name entry, description entry), builds the headless binary there and runs the quality probe in mode `grow`. FAIL names each of the three that is missing; UNMEASURED if the patch or build fails. About 35 s. | SMOKE |
| `check_darkvision_rename.sh` | Does any player-facing "infravision"/"Infravison" remain in `lib/*.irh` or `lib/*.irc` (the name became "darkvision", bead inc-moh9), is the "Darkvision" spell or "Darkvision;ring" item missing, or a `$"infra..."` reference dangling? `CA_INFRAVISION` identifiers are allowed. | LIVE |
| `check_decastave_persistent.sh` | Does a caster's Decastave staff stay in hand past the old 100 + 10 x level rounds with its mana held, vanish on rest, and does a second cast of Decastave or of Flame Blade's conjure form refuse while the weapon is held? `--prove-red` restores EF_DLONG; `PR_SITE=cast --prove-red` disables the second-cast refusal; both must fail (inc-m790r). | LIVE |
| `check_death_attack.sh` | Does the Assassin's Death Attack gate only on the assassin's own out-of-combat state, so it can strike a target that is already fighting? | LIVE |
| `check_deepseek.sh` | Does `tools/deepseek.py` bill exactly one row per success, bill nothing on an HTTP failure, and never let the DeepInfra key reach stdout, stderr or the ledger (inc-3dgz)? | LIVE |
| `check_define_dups.py` | Do two `#define` names in one marked family of `inc/Defines.h` share one integer value, unless one carries `/* alias of X */` or `/* known collision: <bead> */`? Every integer define of `inc/Defines.h`, and every integer `#define`, enum member and namespace- or class-scope `const` variable of any other file of `inc/` and `src/`, MUST sit in a `// family:` or `// no-family` block, unless `tools/define_baseline.txt` (file plus name, 946 entries frozen 2026-11-08) lists it; the check fails when that file gains an entry against `master` (inc-mhn1w, inc-60xq9, inc-cjos0 F06). | LIVE |
| `check_defnote.sh` | Do the six per-strike defense bonuses (Shield, Blinding, water, Nemesis Spell, Dispel Evil, Combat Mind) show on the sidebar as `Def:N+F` or `*` and on the character sheet as their MSG_DEFNOTE line, and does Shield's sidebar value match the attack line's "+5 shield"? `--prove-red <source>` removes one source's line and must fail (inc-7v2i). | LIVE |
| `check_dequ_aoo_prompt.sh` | Does an attack of opportunity against an A_DEQU monster raise the equipment confirmation prompt? `INCURSION_AOO_PROBE` makes a hostile acid blob beside the player provoke an AoO, and the prompt "Attack the acid blob (" must appear; the check refuses to pass unless `logs/aoo.log` proves the AoO was staged (inc-m2zi edit 12). | LIVE |
| `check_dequ_dc.sh` | Do exactly the four SRD monsters retain A_DEQU save DCs in the thirteen-monster roster? | LIVE |
| `check_dequ_dice.sh` | Does A_DEQU roll its declared dice without tripling? | LIVE |
| `check_dequ_magic_hardness.sh` | Against a monster whose A_DEQU carries no save DC, is a plain weapon's hardness bypassed while a magical weapon's is kept? Two sessions strike acid blobs, one with an ordinary long sword and one with a Holy Avenger, and read each sword's own description page before and after. | LIVE |
| `check_dequ_owner_immunity.sh` | Does a character's rust immunity shield his gear? Wearing Gauntlets of Rust, his iron maul stays at 262/262 hit points after five small mud elemental retaliations. | LIVE |
| `check_dequ_reach.sh` | Does a glaive user striking from two squares away now take the equipment retaliation he used to escape? The map shows the two-square gap, the message shows the blow landing, and the glaive's page shows the acid damage. | LIVE |
| `check_dequ_save_dc.sh` | Does every equipment-destroyer's retaliation allow a Reflex save? An attack that lists no DC rolls at 11 + CR/3, armed and unarmed, and a level-1 warrior passes near the predicted 50%; listed DCs are unchanged (inc-2ok4). | LIVE |
| `check_dequ_save_message.sh` | Does the equipment-save message name the character and reach him, rather than naming the item twice and speaking to the item? | LIVE |
| `check_dequ_sunder.sh` | Does sundering an armed equipment-destroyer damage the striker's weapon rather than the monster's own? A caryatid column's cursed long sword is sundered with a maul, and the maul's page is the oracle. | LIVE |
| `check_detonate_null_target.sh` | Does an innate monster Detonate cast safely handle an empty victim inventory, while destroying a mundane dagger in the control? An env-gated probe stages both scenes directly, fixes fatigue and the Will roll, and fails on a crash, a Detonate NULL reference, or missing evidence. (inc-3nvr4) | LIVE |
| `check_devour_negative_cr.sh` | Does devouring a corpse of negative challenge rating leave experience alone, while an ordinary corpse still pays? | LIVE |
| `check_devour_template_source.sh` | Does `Creature::Devour(Corpse*)` read the TEMPLATE stati off the corpse rather than off the eater, with the iteration opening and closing on the same object? | LIVE |
| `check_dig_zero_skill.sh` | Does a dig by a miner with zero Mining skill finish cleanly, rather than dividing by zero? | LIVE |
| `check_disjunction_desc.sh` | Do the Elemental Disjunction and Theryan Inviolability descriptions in `lib/m_items.irh` read "favor such devices", without the stray "any" or the British "favour" (inc-a2mso)? | LIVE |
| `check_dispatch_gate.sh` | Does `tools/dispatch_gate.py` block an unlabelled opus/sonnet/inherited Agent/Task dispatch, allow haiku and the `research:`/`repro-design:`/`fallback:`/`budget:`/`owner:` labels, demand two stopped DeepSeek runs for the same worktree for a `fallback:`, gate an `owner:` dispatch on a sonnet/opus model plus the owner's latest message naming it (inc-vj6i), honour the `INCURSION_DISPATCH_GATE_OFF=1` bypass, and log every dispatch (inc-xiqb)? | LIVE |
| `check_dispatch_report.sh` | Does `tools/dispatch_report.py` count DeepSeek runs and agent dispatches over the right `--since`/`--until` window, count only `harness: opencode` rows as runs and the rest as single requests, break stopped runs out by `killed` reason, sum cost with a null billed as zero, break allowed and bypassed dispatches out by model and label, keep blocked/`research`/`repro-design`/haiku dispatches out of the implementation share, and print `n/a` when both sides are zero (inc-xiqb)? | LIVE |
| `check_dispel_evil.sh` | Does Dispel Evil grant exactly one touch per casting rather than one per two caster levels; does the +4/+6 deflection bonus actually apply on a real attack rather than sit as a dead, never-granted stati; and does a touch landing on an evil creature discharge the whole spell -- the touch and the deflection bonus alike? | LIVE |
| `check_distant_light_vision.sh` | Does a self-luminous cell within sight range but past the player's own light/shadow range become visible, rather than being dropped when the vision ray dies on the dark cells before it? | LIVE |
| `check_divination_staff_prose.sh` | Does the Staff of Divination description name the granted spell "true seeing", rather than the phantom "true sight" that exists nowhere in `lib/`? | LIVE |
| `check_divine_aspect_prose.sh` | Does the Lesser Divine Aspect description state that its disease/poison saves and its acid/cold/electricity resistances scale per magical plus, matching its `PLUS_2PER1`/`PLUS_5PER1` code, rather than the flat "+2" and "resistance of 5" it claimed before? | LIVE |
| `check_divine_favor_desc.sh` | Does the Divine Favor description in `lib/pspells.irh` say "+6 at 21st", matching its `LEVEL_EVERY4` value, rather than the old "+5 at 21st" (inc-5hp1)? | LIVE |
| `check_divine_feat_gear.sh` | Does Divine Resistance protect a priest's gear while he is channeling? At Charisma 18 his plain iron warhammer holds 45 of 45 hit points through five firebat retaliations. | LIVE |
| `check_divine_power.sh` | Does Divine Power grant `FT_POWER_ATTACK` when the caster has STR 18 and no Power Attack, yet still grant `FT_KNOCK_PRONE` when he already has Power Attack, as its description promises? | LIVE |
| `check_divine_sacrifice.sh` | Does Divine Sacrifice offer a level-independent five-dice menu, pay nothing at cast, pay the chosen HP at most once per round and only when it would not bring the caster to 0 HP or below, land +1d6 per 2 HP paid on the next hit (waiting out a miss), last exactly 1 round per caster level, and cancel from the X menu? | LIVE |
| `check_dmgpost_once.sh` | Does a converted damage hit (chaos, evil, law, holy and the other types `Creature::Damage` re-delivers with `ReThrow(EV_DAMAGE,e)`) run its after-damage step (POST(EV_DAMAGE)) exactly once? `INCURSION_DMGPOST_PROBE=1` logs each conversion and each after-damage step while `tools/keys/dmgpost-chaos.keys` casts Chaos Hammer; a conversion with two steps, or a run with no conversion, fails (inc-e5ke). | LIVE |
| `check_doc_citations.sh` | Did any document a change touched gain a citation defect above its recorded baseline? | LIVE |
| `check_doc_freshness.sh` | Which documents did a range of commits leave stale, and does every line citation in them and in the source they touched still resolve? | LIVE |
| `check_door_axe_wizlock.sh` | Does an axe (`WG_AXES`) deal full damage minus hardness to an oak door while a long sword still deals one third, and does a wizard lock no longer double the door's hardness? The probe hands `Door::Event` a fixed 30-point damage event and reads the door's lost hit points (inc-h22n point 4). | LIVE |
| `check_door_lock_rate.sh` | Does a closed random door lock about 25% of the time at depth 1 and about 75% at depth 10? `INCURSION_DOORGEN_PROBE=1` logs every door `Map::MakeDoor` places over 10 seeded new characters; `--selftest` proves the analyser without the game (inc-h22n point 1). | LIVE |
| `check_door_pick_kick.sh` | Do lock-picking and kicking follow the settled design: untrained creatures cannot pick, DC `20+2*depth` for a door and `25+2*depth` for a chest (+10 wizard locked), no retry bonus, unlimited retries, repeat out of combat only, and a kick is a d20 + Strength + size check against each door's Break DC with no damage on a failure? `INCURSION_DOORPICK_PROBE=1` drives the real event paths; `--selftest` proves the analyser (inc-h22n points 2 and 3). | LIVE |
| `check_door_probe.py` | Analyser behind `check_door_pick_kick.sh` and `check_door_axe_wizlock.sh`: reads the door probe log, names the design point each assertion covers, and proves itself with `selftest` on a pre-design and a design-conformant log (inc-h22n). | LIVE |
| `check_dragonshield_hostility.sh` | Does the Dragonshield anger only chromatic (evil) dragons, matching its description, rather than every dragon including the metallic (good) ones? | LIVE |
| `check_dragonshield_plus_prose.sh` | Does the Dragonshield description state a "+2 (or higher)" enhancement floor, matching its `INITIAL_PLUS +2` constant, rather than the unreachable "+1 (or higher)" it claimed before? | LIVE |
| `check_dragonshield_prose.sh` | Does the Dragonshield description list the colour names the shield can actually display (yellow, not brown), matching its `EV_GETNAME` name table? | LIVE |
| `check_drain_selfaim.sh` | Does a monster's drain spell hit an enemy rather than the caster? Minor and Major Drain reach a monster only through the injury-remedy action, which carries no target, and the untargeted fallback used to aim them at the caster -- one feyr drained itself 120 times in thirty turns. Reads the cast probe for a monster attack with no direction and no location, and stops rather than passes if the session never landed the player's control cast. | LIVE |
| `check_druid_staff_clev.sh` | Does a Druid who wields a wished staff of Healing pass its divine-or-primal caster-level requirement rather than failing it, so the staff grants its STAFF SPELLS stati? Loads the Druid fixture and dumps the stati list; `--priest` is the positive control (inc-7y8u). | LIVE |
| `check_dtype_hp_table.py` | Does every damage type in the `family: ad` block of `inc/Defines.h` have exactly one row in the `DTypeHP` table in `src/Tables.cpp`? `build_macos.sh` runs it and stops the build when it fails (inc-kx693). | LIVE |
| `check_quality_table.py` | Does every quality name in the `wq`/`aq` blocks of `inc/Defines.h` have exactly one row in the `QualityTable` in `src/Tables.cpp`? `build_macos.sh` runs it and stops the build when it fails (inc-rddai). | LIVE |
| `check_wrought_metal.sh` | Do iron, orcish and wrought chainmail shirts all impose the same primal casting penalty on a loaded druid (inc-8fl6)? | LIVE |
| `check_dump_save.sh` | Does `-dump` still walk a real save and report the right fields, from BOTH backends? Reads a fresh seed-1 save, then checks its Name and Race against `logs/charprobe.txt` (the engine's own `DumpCharacter` output written by `Game::SaveGame` under `INCURSION_CHAR_PROBE=1`) and its HP against the session's own screen status line, so the expected values are not seed literals that content changes move. `--prove-red` breaks `src/Dump.cpp`'s Name walk and rebuilds privately. | LIVE |
| `check_dungeonmap_bounds.sh` | Does a levitating character on the bottom level still stay on it? `Game::GetDungeonMap` answered a request for one level past its own allocation by reading past the end of the array, and `Creature::Descend`'s levitation branch makes that request from depth 10. Loads `tools/fixtures/chars/levitate-bottom-seed1.sav`, a character frozen levitating on a depth-10 chasm (a generated depth 10 is not reproducible across an unrelated change, so this check loads one rather than walking to it fresh), presses `>`, and expects the climb-down prompt and a 100m depth reading. | LIVE |
| `check_dup_names.sh` | Does the resource compiler reject a same-case duplicate resource name, with its own duplicate-name diagnostic? | LIVE |
| `check_dwarven_focus_manual.sh` | Does the manual Dwarven Focus command accept a foe whose challenge rating is at least the character's own, and refuse a weaker one, as its help text says? Loads the frozen CR-1 dwarf `tools/fixtures/chars/dwarf-barbarian-focus.char` with Auto-Focus off (`tools/fixtures/options-dwarven-focus.dat`), summons a frozen ogre (CR 2), hobgoblin (CR 1) and goblin (CR 0) one at a time, reads each CR from the game, and expects the first two accepted and the goblin refused. inc-8p2j. | LIVE |
| `check_dwarven_thrower_throwable.sh` | Is the Dwarven Thrower's base item a throwable, non-generated hand-copy of the ordinary warhammer, so the artifact can actually be thrown? | LIVE |
| `check_eat_fatigue.sh` | Does finishing a meal restore max(1, nutrition/10) fatigue, capped at the maximum, with "You feel less tired." only when fatigue rises? A meal started while satiated must restore nothing, and a vomit must cost one point. `INCURSION_EAT_FATIGUE_PROBE` eats real food through `Food::Eat` and reads fatigue before and after (inc-rk030). | LIVE |
| `check_fatigue_floor.sh` | Does a fatigue payment that changes the fatigue band (across 0 or across the floor) leave Strength, the fatigue floor and the pass-out warning as a settled recalculation gives them? `INCURSION_FATIGUE_FLOOR_PROBE` sets fatigue exactly, calls the real `LoseFatigue`, and loads the character to the encumbrance threshold so the Fatigued Strength drop moves the floor (inc-93mxz). | LIVE |
| `check_fatigue_rest.sh` | Does an interrupted rest restore max(25%, share slept) of the missing fatigue at every level and never reach full? Does waiting restore 1 point per 250 quiet turns and stop at 50% of the maximum (Fatigue Regeneration: its old pace, stopping at 50% + 5% per rank)? Does AutoRest carry a character from below 0 to above 0 past 1000 calls? `INCURSION_FATIGUE_REST_PROBE` drives the real `Player::Rest`, `Creature::DoTurn` and the AutoRest macro (inc-jahch). | LIVE |
| `check_was_friendly_once.sh` | Does a creature hold one `WAS_FRIENDLY` for an attacker after 20 hits, when its 32 target slots are full and `addTarget` refuses the attacker? `INCURSION_WAS_FRIENDLY_PROBE` stages the scene and calls `ItHitMe` (inc-n3eni). | LIVE |
| `check_multiselect_colors.sh` | Does the AutoLoot checklist keep the RED "cursed " color of an item name, on the cursor row and on a plain row, with the cursor row on background 1 and "(on ground)"/"(in chest)" still readable? `INCURSION_MULTISELECT_COLOR_PROBE` stages a cursed dagger and a long sword, runs the macro and reads the drawn cells (inc-ibzyp). | LIVE |
| `check_mount_field.sh` | Does a ridden mount hold one field entry while a field made by a third creature covers its rider, and none after the field moves off or is removed? `INCURSION_MOUNT_FIELD_PROBE` mounts a kobold on a pony and calls `NewField`, `MoveField` and `RemoveField` (inc-h5v6o). | LIVE |
| `check_field_dead_target.sh` | Does a spell whose creature target dies in the caster's attack of opportunity stay out of `Magic::AField` and make no field? `INCURSION_FIELD_DEAD_TARGET_PROBE` invokes Call Light at a kobold killed right after `ProvokeAoO` (inc-8vxk6). | LIVE |
| `check_edge_target.sh` | Is a creature drawn on the map window's first row an aim candidate of the [t], [l] and [l][t] cursors, like one two rows below it? A flesh golem on that row is proved by the scene dump; the control golem must be a candidate or the run is INCONCLUSIVE. Red on the strict `XOff < th->x && YOff < th->y` test (inc-3k0nv). | LIVE |
| `check_earth_ring_prose.sh` | Does the Ring of Elemental Command (Earth) description name the wearer's own ring "the ring of earth" in its curse clause, rather than the "ring of air" it copied from the Air ring? | LIVE |
| `check_earthsinger_live.sh` | Does the Earthsinger admit the rock gnome its own refusal message names? | LIVE |
| `check_elemental_resistance_potion.sh` | Does the potion of elemental resistance grant resistance 10 to fire, cold, acid and electricity for 20d4 rounds, protect carried equipment, and cost a fixed 50 gp? A probe drinks it from a frozen character and measures, before and after: mean damage of 400 hits of 1d6 and of 6d6 per type, a scroll, potion and sword harmed by fire, cold, acid and electricity before and untouched after (`GearResistLevel` 0 then 10), four statuses of magnitude 10 from the potion's own effect sharing one duration roll that falls in 10..40 units over 300 drinks and is present one unit before the end and gone at it, and Roark's price 50 gp at low and high Diplomacy against a control potion whose price moves. inc-gzkn. | LIVE |
| `check_elude_death_followup.sh` | Does Elude Death end the attack sequence that triggered it? `INCURSION_ELUDE_PROBE` has a monster attack a low-HP player until Elude Death moves him; no strike, rider or grab may follow the move, for a main-hit kill (giant soldier ant) and a rider kill (burning ghast). The check refuses to pass unless `logs/elude.log` and a screen dump prove the move happened; `--prove-red` removes the fix and must see both cases fail (inc-6vrn). | LIVE |
| `check_enchant_graceful.sh` | Do seven compiled item pages advertise their own qualities, caster-level gates, spells and bonus type? | LIVE |
| `check_entangle_escape.sh` | Can a character in heavy armour tear out of glue? A paladin in full plate and a kite shield sits at Escape Artist -11 against a DC of 14, so his ceiling of 9 is five below the floor and no roll closes it. The check requires a *Strength* check that succeeded, not merely an escape. | LIVE |
| `check_entangled_acts.sh` | Does passed-save entanglement penalize without disabling? Requires an unanchored rogue, Dexterity 17 to 13 and melee to-hit +2 to +0 on the sheet, then a melee attack and a half-speed move while still entangled, measured against the same subject's own post-combat floor-move cost. | LIVE |
| `check_epic_merge.sh` | Does `.beads/hooks/pre-commit` still refuse a bare `git merge master` committed ON an epic branch, while allowing the escape hatch, a non-epic branch and any non-master source? An epic is a base other beads land into, so an ungated merge on it breaks the next bead's landing gate. Proves all seven cases against a scratch repo. | LIVE |
| `check_erich_speaks.sh` | Are the five `MSG_CUSTOM1` through `MSG_CUSTOM5` messages Erich's own script (`lib/religion.irh`) calls still live in his `GODSPEAK_LIST`, rather than sitting disabled inside its `#if 0` block? | LIVE |
| `check_error_handling.sh` | Did anyone reintroduce the `Error()` buffer overflow or the modal freeze? | LIVE |
| `check_escape_sweep.sh` | Does any string literal still spell a C escape with a forward slash, the way the port's path sweep wrote `/n` for `\n`? | LIVE |
| `check_exact_monster_depth.sh` | Does an encounter that asks for one exact monster make that monster when it is native to a deeper level? A probe (`INCURSION_EXACTMON_PROBE`) requests a ghast (Depth 5) on level 1 and requires exactly one ghast, then requires 60 type-constrained level-1 encounters to make no monster deeper than level 1. Fails on a missing log or level mismatch, never passes on absence. | LIVE |
| `check_exchange_no_false_fumble.sh` | Does the swap-weapons command print a false "You fumble the items you were trying to exchange, dropping them!" when it fails before picking up any item? Loads a frozen character with no default weapons, presses `-`, and requires the explanatory "default melee and ranged" line while rejecting the fumble line on every dump. | LIVE |
| `check_eyes_soul_prose.sh` | Does the Eyes of the Soul description name the Necrophysiology feat the item grants via `EXTRA_FEAT FT_NECROPHYSIOLOGY` -- the feat that lets its holder crit, sneak attack and coup de grace undead -- rather than omitting it as the prose did before? | LIVE |
| `check_fact_lines.py` | Does every staged `tools/check_*` file list the facts it reads? Run from `.beads/hooks/pre-commit` on every commit, on every branch, it refuses a staged check with no `# fact:` line, a fact line with no control, a control that admits a hole ("none", "known hole", "pre-existing", "no control"), or a control that pins a seed and names no bead. Untouched checks are not read. A one-use pass minted by `tools/fact_exempt_pass.py` from the owner's yes, or a `# fact-exempt:` line, lets a check through. `--selftest` drives each case in scratch repos, including a real `git commit`. | LIVE |
| `check_fast_vetted.py` | Does a staged change keep the fast-check set honest? Run from `.beads/hooks/pre-commit` on every commit, it refuses a new or changed line in `tools/fast_checks.vetted` unless the owner gave a one-commit vetting pass (his yes to "Is tools/check_<name> vetted for <kind>?", minted by `tools/fact_exempt_pass.py`), and refuses a commit that removes the `# gate-fast:` marker from a check that has no `# gate:` tier. `--selftest` drives each case in scratch repos. | LIVE |
| `check_family_cases.py` | Does every stored family of the marks have a pressure case that exercises it? A family is covered by a case that expects `works` and either adds a member to it (a `#define` or enumerator in `A.patch` or `B.patch`, inside the family's marks) or plants one of its names in `plant.A` or `plant.B`. A family with no such case MUST carry one `<family> <reason>` line in `tools/pressure/family_coverage.txt`; a listed family that has a case, or is no stored family, is stale. Reads the families through `check_define_dups.py load_families`, no hand list. Exit 1 names each family with neither, 2 when the marks or the cases cannot be read. `--selftest` drives each case in a temporary case directory (inc-cjos0 9f-pre P6a). | LIVE |
| `check_fast_checks.sh` | Does `tools/fast_checks.sh` still bite? Plants fake checks in a temp directory and demands each verdict: a pass exits 0, a failure exits 1 and names the check, a check exiting 2 is UNMEASURED, an unmarked check is not run, an empty directory exits 2, a check's background child is dead after the run, and `check_worktree_untracked.sh` reads a scratch git repo clean/untracked/ignored. One fake per kind of expensive work (game, build, git-history, sleep, bd, compiler) is refused as EXPENSIVE, while a bounded `git log -1`, a killed placeholder sleep and a vetted check are ok; verdicts are identical under `taskpolicy -c background`; a real fast check copied unchanged is ok and with a headless call added is EXPENSIVE; a blocked check raises an ALERT when watched and a HANG when unwatched. `--prove-red` runs two cases against master's old runner and demands they fail. | LIVE |
| `check_favour_awards.sh` | Do the five favour awards the engine makes in C++ reach the god? `Creature::gainFavour` took an int16 amount and `Character::gainFavour` an int32 one, so the character's version hid the base instead of overriding it, and the favoured-skill, Khasrach and Zurvash devour, and Semirath trap awards all landed in an empty base body. Four sessions from frozen characters read the patron's favour off the character sheet either side of each award, and require it to rise by the amount the code computes from the printed roll or the creature's challenge rating. | LIVE |
| `check_favour_int32.sh` | Does a favour total over 32767 survive the round trip through `EV_CALC_FAVOUR`, instead of wrapping negative? The script view of `EventInfo::EParam` was int16 while the field is int32, so favour levels 7, 8 and 9 were unreachable. | LIVE |
| `check_fear_immune_flight.sh` | Does a fear-immune monster below one third of its hit points skip the low-HP morale flee branch in `Monster::ChooseAction`? Probe `INCURSION_LOWHP_FEAR_PROBE` pins the one blackguard goblin the wizard summon created (IMMUNE; the probe follows that monster's handle; the character and map are the frozen specimen `orc-barbarian-seed1-opt0822.sav`, and wizard Genocide Everything clears the level first) and a plain bugbear (CONTROL) at 1/4 HP and logs whether the branch fired; a full-HP blackguard (HEALTHY) must not flee. Passes since the inc-c36o fix. | LIVE |
| `check_feat_list_limit.sh` | Does the module compiler hold a monster's and a template's feat-and-skill list to `MAX_MON_FEATS` (read from `inc/Defines.h`)? Compiles four scratch modules, each `lib/` plus one generated monster or template: lists at the limit must compile, and lists one past it must be refused by an error that names the entry. `--selftest` runs the check against stub compilers; `--prove-red` removes the compiler's bound checks and demands a failure (inc-h9snz). | LIVE |
| `check_feat_toggle.sh` | Do two presses of the feat toggle key toggle twice without spending a pick? | LIVE |
| `check_feed_upon_pain.sh` | Does Feed upon Pain heal from a running tally of hits of 10 damage or less, and does a level-6 frost giant heal 6 HP per 10 damage (bead inc-akac)? Needs the headless build. | LIVE |
| `check_field_day_duration.sh` | Does a permanent (`Dur -1`) field still survive a day change? It places a torch archon on depth 2, rests one night on the same map with lowercase `z`, and counts the map's fields either side; the rise in creatures proves `Map::DaysPassed` actually ran. Fixed 1 -> 1, unfixed 1 -> 0. | LIVE |
| `check_field_grant_readers.sh` | Do all five families of modifier reader still route through the shared redundant-field-grant predicate, rather than one of them drifting back to summing duplicates? | LIVE |
| `check_field_values.sh` | Does the field-value observer (`tools/pressure/field_values.sh`) see what each member holds after load, and can it fail? Every fixture in `tools/fixtures/chars/` decodes to a non-empty file and two runs are identical. `--selftest` builds two scratch trees: one swaps the `FIELD` names of `alignGE` and `alignLC` (the compare must exit 1 and name both), one adds a member with its own `FIELD` line (must show as `added`, exit 0). The probe is `INCURSION_FIELD_VALUES` in `src/SaveV1.cpp`; `-dump` re-saves the loaded game when it is set. inc-cjos0 AC8. | LIVE |
| `check_field_modifier_duration.sh` | Does a living, directly placed torch archon retain both its permanent white light field and its Magic Circle vs. Evil status after the broken 12-turn countdown would have expired many times over? | LIVE |
| `check_field_names.sh` | Does a save refuse a field name written twice in one frame, refuse a name in a file that no field list asks for, ignore a retired name, and refuse an active request for one? It also checks that `tools/retired_field_names.txt` and `inc/SaveRetiredNames.h` list the same names. Needs a posix DEBUG build. `--selftest` turns each assertion red on a wrong input. | LIVE |
| `check_array_growth.sh` | Does a save load in a tree whose limits that size a saved array are larger (EVERY limit a family mark of `inc/Defines.h` calls `grows`, read from the marks), with every value in its place: the roll rows keep their columns, the `SacVals` total and maximum stay in the last two columns, and the arrays of the other limits keep their nonzero entries? It builds a reference copy and a grown copy of the tree under test (about 20 s) and prints one line per limit, naming the arrays compared or `loaded only`. `GROW_ONLY=NAME` grows one limit. `--selftest` also builds the exact-count reader, a flat row copy and a smaller limit, and shows each go red. | LIVE |
| `check_save_names.py` | Does any source name a saved field that its scope retired or renamed away, write one name at two sites in one scope (N16), define a macro outside `inc/Base.h` that calls `FIELD_*`, `V1Field`, `V1Rid` or `V1Str` (N15), register one migration name twice, or change the function (or its body) that a migration name already runs on the base (`--base`, default master)? Reads the C++ text of the tree and the base's `inc/` and `src/` and needs no build. `build_macos.sh` runs it (with `check_define_dups.py` and `check_stored_values.py`) before it compiles, and stops with no binary on exit 1. On exit 2 (could not measure, for example no `master` ref) it also stops when the tree is itself a git checkout, and only warns in a copy with no history of its own, including one nested inside another checkout. `migrations all` and `migrations run REV` print the registry's expected lists for `check_named_migrations.sh`. `--selftest` turns each case red on a planted input. | LIVE |
| `check_save_names_fast.sh` | Does the tree pass `check_save_names.py --fast`: every check of the save names (retired or renamed name, one name at two sites in one scope, macro outside `inc/Base.h`, duplicate migration name, `SCHEMA_REV` owner) except check 4, the only one that needs master's snapshot? It joins the fast set (`# gate-fast:`), so a merge commit's pre-commit hook runs it. `fast_checks.sh` passes no argument, so this wrapper adds `--fast`. | LIVE |
| `check_fiendish_servant.sh` | Does the Blackguard's Fiendish Servant summon a creature when cast from the spell manager, rather than printing "Nothing happens"? | LIVE |
| `check_find_traps_cap.sh` | Does Find Traps cap its Search bonus at the +10 its own Desc promises? Two sessions read the skill manager's Search rating before and after the cast: the high run advances a priest to 11 (effective CL 12, a +12 enhance before the fix and the promised +10 after) and the control stays level 1 (effective CL 2, a +2 enhance either way). A run with no Search line, or a high sheet that does not show Priest 11, is a FAIL, not a pass. | LIVE |
| `check_finish_bead_lock.sh` | Do two landings onto the same base branch wait in line? Copies `finish_bead.sh` into a scratch repository and lands scratch beads: a second landing onto the same branch must wait and name the holder, a lock whose holder is dead must be cleared, a lock on another branch must not block, SIGTERM must release the lock, and a lock caught before its holder has written its start time must not be stolen (inc-1npn). Waiting landings take the lock in arrival order, also after the head waiter or the holder is killed; a landing that runs past 2x its predicted time writes one `ALERT hung-landing` line and a CPU sample, and a landing within 2x or with no prediction writes none (inc-7sx7t). Beads queued together land after one gate on one batch tree; a red batch lands each bead alone in ticket order; a bead that conflicts with an earlier batch bead drops out; a bead red before the queue takes no ticket; a killed leader strands nobody; the batch tree is a persistent `Incursion-batch-<base>` worktree that a second batch reuses with no old pass record in it (inc-knbz5). `--prove-red` breaks the queue order, the 2x comparison, batching and the batch tree's folder, and requires red. | LIVE |
| `check_fmtcheck.sh` | Does ScriptFormatProblem (src/FmtCheck.cpp) reject every pointer-reading script tag (`<Str>`, `<Obj>`, `<Mon>`, `<Itm>`) and every unsafe printf conversion, while accepting the handle-safe tags? Compiles the self-test against the scanner; no game build, no terminal (inc-ac0l). | NONE |
| `check_fire_hardness.sh` | Do wood, leather and cloth have zero fire hardness while ironwood, darkwood and dragon hide retain theirs? | LIVE |
| `check_fire_ring_resist.sh` | Does the Ring of Elemental Command (Fire) grant the Fire Resistance of 10 its page promises, rather than the 12 its grant was coded? | LIVE |
| `check_fixture_build.sh` | Does every `tools/fixtures/chars/*.char` build, and does the cache serve what the file builds? Per fixture: a fresh build passes (V1); the cached sheet's first lines name the key the lookup computes now (V2); the canonical dump of the cached `.sav` has the same SHA-256 as the dump of a fresh build, so a swapped or stale entry fails by name (AC4); a copy with a changed `seed:` line gets a different key and its own entry. Calls `check_build_seeds.sh` for V3. Red when the key ignores the `.char` hash, and when another character's `.sav` sits in the slot (spec section 9 C1, inc-10v7f phase 9). | LIVE |
| `check_fixture_equivalence.sh` | Is a character walked through the real creation screens the same character as the one built from the `.char` file that walk recorded? Each walk runs with `Live` recording (`INCURSION_RECORD_CHAR`), `tools/build_fixture.sh` builds the recorded `.char`, and `tools/canon_compare.py` compares the two canonical dumps both ways, by the round trip `tools/compare_creation_walks.sh --build` also uses (`round_trip` in `tools/creation_walks_lib.sh`). Prints `SAME`, `DIFF`, `BUILDFAIL` or `NOWALK` per walk, then coverage: every key a `.char` may state (read from `CREATION_KEY_LIST` at run time) must be recorded by some walk, or the check names it, except a key the list marks `NOT_REACHED` (creation cannot reach it), which is listed on one line and not demanded; a walk whose `.char` states a `NOT_REACHED` key fails the check, naming the key and the walk. The walk side of each round trip is `<name>.walk.sav`, a save the game writes at the end of game setup, before the first turn, while `INCURSION_RECORD_CHAR` is set. The default mode runs nine walks (`tools/keys/c2-*.keys`, race and class chosen with `@choose`, three under `tools/fixtures/options-2026-08-22-b17.dat`); `--sweep` walks every race-by-class pair, for the nightly run; it fails on `DIFF`, `BUILDFAIL`, `NOWALK` and a stale `NOT_REACHED` flag, and computes no coverage (only the default mode demands it). Specimens under `logs/c2/` (spec section 9 C2, B1 mutation e, B9, B17; inc-10v7f phase 10). | LIVE |
| `check_fixture_repair.sh` | Does the fixture cache repair itself and stop where repair would hide a defect? In a scratch cache: an edited `.char`, an edited options file and a substitute binary each miss and rebuild the same character; a truncated cached `.sav` exits 8 `FIXTURE LOAD FAILED` through `tools/headless.sh` and is not rebuilt; four concurrent lookups build once; a lock older than 30 minutes is taken over and a fresh one is not. Red when the lock is removed, and when a load failure triggers a rebuild (spec section 9 C4 as amended by B3, inc-10v7f phase 9). | LIVE |
| `check_fixture_pin_eviction.sh` | Does a fixture entry that a registered pin record names survive the keep-3 eviction? In a scratch cache: the oldest of 4 planted entries is named by a record in `fixture-pins.d/`; after a rebuild it still exists, exactly 3 unpinned entries stay, the other oldest unpinned plant is gone, and a lookup under `INCURSION_FIXTURE_PIN` serves it. Red when the registry read is removed from the eviction (inc-17a7w). | LIVE |
| `check_fixture_tripwires.sh` | Does a fixture build fail by name when creation asks for a key, a prompt or a draw the `.char` file did not state? Builds the committed orc barbarian `.char` with `INCURSION_TRIPWIRE_PROBE` set to each fault and asserts the exit code and the exact stderr line: an unstated `yn` is the missing-line message, a raw-key screen is `BUILD FAILED: T1`, a `random()` in `Player::Create` or `AdvanceLevel` is `BUILD FAILED: T2`; a `random()` in map generation after `Create` returns and one inside an `unstatedDraw` scope pass, and each passing fault must have run. Also holds `tools/fixtures/unstated_draws.baseline` equal to the `unstatedDraw("...")` sites and lets it only shrink. `--baseline-only` and `--selftest` need no binary (spec section 2, A1, A9, B1, C3). | LIVE |
| `check_flame_blade_burst.sh` | Does Flame Blade's already-flaming augment branch grant the `WQ_BURST` quality its own description promises, rather than re-granting `WQ_FLAMING` on a blade that already has it? | LIVE |
| `check_flame_blade_duration.sh` | Do both of Flame Blade's forms carry `EF_PERSISTANT` and no finite duration flag, so they last until the caster rests as the description promises, rather than expiring within a day's ticks? | LIVE |
| `check_flame_strike.sh` | Does Flame Strike's description state `1d6` points of damage per caster level, matching its SRD-authentic `(LEVEL_SCALED)d6` script rather than the `1d8` prose it carried before? | LIVE |
| `check_flame_tongue_large.sh` | Does the flame tongue sword's tongue-of-flame lash yank a Large corporeal creature, matching its page's "a Large or smaller corporeal creature", rather than excluding Large by an off-by-one `>= SZ_LARGE` size gate? | LIVE |
| `check_flame_tongue_range_prose.sh` | Does the flame tongue sword description state its Tongue of Flame reach as a 30-foot base plus 10 feet per point of Charisma modifier (minimum 30 feet), matching its `e.vRange = 3 + max(0, Mod(A_CHA))` squares code at 10 feet per square, rather than the "Charisma modifier times ten in feet (minimum 20)" it claimed before? | LIVE |
| `check_flame_tongue_undead.sh` | Does a flame tongue sword set a corporeal undead alight for the 3d6/2d6/1d6 fire its page promises? | LIVE |
| `check_flavor_stability.sh` | Does a v1 save's per-player flavour memory -- appearances and their Known/Tried flags -- survive a module rebuild that adds a resource? | LIVE |
| `check_follower_cap.sh` | Does a companion pool charge each follower at the same (CR+3)^3 scale as its limit, and does a full pool's excess count against the party pool, so a dominated CR 7 hill giant is refused by a level-1 mage rather than admitted (inc-omm1)? | LIVE |
| `check_fork_release.sh` | Does the release number the game prints on its title page match the release actually cut? `FORK_RELEASE` (`inc/Defines.h`) is compiled in and nothing derives it, so it only changes when somebody remembers; release 4 was signed and notarised still saying "release 3". The oracle is the highest `release-N` git tag. | LIVE |
| `check_format_strings.sh` | Does every printf-style format string in the engine agree with its arguments, or has the warning count risen above the baseline? | LIVE |
| `check_frame_recorder.sh` | Does the SDL build record one frame per 33 ms of virtual time (`INCURSION_FRAMES`) with no window on screen? Plays a scene whose `@pause` total it reads from the key script and counts the frames (inc-jw0hw). | LIVE |
| `check_frame_recorder_speed.sh` | Does a reel clip animate no longer at Fast than at Normal? Records the Fireball, Lightning Bolt and Magic Missile clips at `INCURSION_EFFECT_REEL_ANIM` 0 and 1 and compares each clip's first-to-last changed-frame span (inc-i63lc). | LIVE |
| `check_grammar_ambiguity.sh` | Does an ambiguous script fail the module compile loudly, rather than being resolved silently by grammar priority? Compiles a sandbox `lib/` twice: the same unbraced nested `if` with no trailing `else` must compile (exit 0), then the dangling-`else`-ambiguous version must exit non-zero, write no module, and print `source text is ambiguous` (inc-xbxf). Needs a built binary to compile. | LIVE |
| `check_gate_membership.sh` | Does every check in this directory declare whether the gate should run it? Each carries `# gate: cheap`, `# gate: live` or `# gate: none <why not>` in its first 40 lines, and `nightly_verify.sh` reads those markers instead of a hand-written list. `gate_membership.baseline` excuses the 206 checks that predate the rule and only shrinks. Proves itself with `--selftest`. | LIVE |
| `check_precheck_no_git.sh` | Does the build precheck act the same with no git program as with no git history? Exports the tree outside any checkout and runs `check_define_dups.py`, `check_stored_values.py` and `check_save_names.py` with a PATH holding only python3, then with git present: each must exit 0, 2, 2 with no traceback, and the no-git run must say git is not installed (inc-cf3k0). | LIVE |
| `check_gate_predict.sh` | Does `tools/gate_predict.py` predict the gate's wall time correctly? Runs it over a fixed fake timing log and asserts the weighted mean of a check's last 20 rows, greedy list scheduling onto N slots, serial sums, the compare-mode background span, the tier-median fallback, `partial`, and `--no-builds`/`--no-live`. `--selftest` proves it goes red with the scheduler broken (inc-b0ziu.6). | CHEAP |
| `check_gate_status_file.sh` | Does the gate keep an honest status file while it runs and clean up after it? Runs a copy of `nightly_verify.sh` over one fake cheap check and asserts, for a pass, a fail and a SIGINT, that `gate-status/<pid>.json` exists with every key while the gate runs, is gone afterwards, and that a `total` row with the gate's exit code is in the timing log. `--selftest` proves it goes red with the gate's EXIT trap removed (inc-b0ziu.6). | CHEAP |
| `check_gate_status_segment.sh` | Does `tools/gate_status.py` print the right status-line segment for the running gate? Runs it over fake status files, a fake timing log and fake load and pressure, and asserts empty output with no live gate or only a dead pid, the green/red time pair (ANSI, and `--plain` circles), `--:--` for a null prediction, the bars and each arrow, the miss sign and value, the CPU and MEM letters at each cut point, and two live gates on one line. `--selftest` proves it goes red with the color rule inverted (inc-b0ziu.6). | CHEAP |
| `check_gate_parallel_safe.sh` | Does every gate check that writes a shared artefact declare `# gate-serial: <why>` so the parallel runner keeps it out of a peer's way? The gate runs the non-serial cheap and live checks several at a time (inc-yg8e); this fails a check that runs `build_macos.sh` without both a private `OUT=` and a non-empty `EXTRA_CXXFLAGS=`, or writes `mod/Incursion.Mod` or a shared binary, without the marker. A line heuristic over shell text, not a parser: its header states the limits. Proves itself with `--selftest`. | LIVE |
| `check_gaze_reflect_message.sh` | When a gaze attack is turned back on the monster that made it, does the sentence on screen name that monster once and read as English? A mage casts Gaze Reflection on himself, the character sheet's Specials column is photographed as proof he carries it, a bodak is summoned, and the message area is read: "The bodak's gaze is reflected back at it!". It is the live twin of `check_xprint_tokens.sh`, which counts tokens in source text and cannot see what a player is shown. | LIVE |
| `check_gcc_o2_char_create.sh` | Does a GCC `-O2` build still play character creation into a map, or has the `Item` constructor's uninitialised-member miscompile (inc-nw0v) returned? Needs Docker and builds with GCC, the converse of `check_linux_build.sh`; builds with `INCURSION_GCC_RAW_DSE=1` so it sees an unassigned member rather than the `-flifetime-dse=1` mask build_macos.sh applies to every GCC build (inc-eikp.3). | LIVE |
| `check_gear_bypass_survives.sh` | Does a resistance spell still protect a plain weapon, where the attack bypasses the metal's own hardness? Under Protection from Acid a mundane iron maul holds 262 hit points through twelve magma creeper retaliations. | LIVE |
| `check_gear_item_exclusion.sh` | Does an item ruled wearer-only leave gear exposed? The Amulet of Bile grants acid resistance and the same warhammer still corrodes. | LIVE |
| `check_gear_protection_roster.sh` | Does `lib/` still match the whole `EF_PROTECTS_ITEMS` ruling table? Holds the 36 effects the repo owner ruled protect carried gear, the 22 grants he ruled wearer-only, and his two general rules -- spells are `y`, domains and gods and races and subraces are `n`. `gear_protection_roster.py` does the measuring; `--prove-red` breaks each part in turn and demands that part's own verdict line turn red. Red today on part C1, which names two unflagged priest spells for his ruling. | LIVE |
| `check_gear_spell_protection.sh` | Does a spell protect the caster's gear? Under Endure the Elements his silvered warhammer holds 78 hit points through twelve magma creeper retaliations. | LIVE |
| `check_help_avert_cancel.sh` | Does `lib/help.irh` still carry the Avert Eyes paragraph in the Combat Options entry and the cancel-list paragraph, with its polymorph-curse sentence, in the Cancel Active Power entry (inc-ih2.8)? Static grep, no game run. | LIVE |
| `check_help_truncation.sh` | Does each Class, Race, Domain and Pantheon help topic still end with its last entry? Dumps the last screen of each topic from four short headless sessions and fails if a last entry is missing (inc-nk27: the formatter's 129000-character cap cut Class Descriptions inside Twilight Huntsman). | LIVE |
| `check_devour_prose.sh` | Does the orc Devouring paragraph in `lib/races.irh` pair each ability score with the same monster type as `AttrMTypes[]` in `src/Skills.cpp` (cats for Dexterity, inc-dq3)? Static grep, no game run. | LIVE |
| `check_generated_merge.sh` | Does Git conflict on independent edits to `lib/dispatch.h` with the shipped merge guard, but cleanly merge both edits without it? Uses throwaway repositories; tests Git, not the compiler (inc-m1wb). | LIVE |
| `check_geomancy.sh` | Does the Earthsinger's Geomancy roll the 5d12 its page names, rather than the 5d12+12 copied from the Mana potion? | LIVE |
| `check_globe_skip.sh` | Does a globe spell strike every thing in its radius? Animate Objects is cast over fixed floor items, one of them outside the globe; every item inside must animate and the far one must stay (inc-jve92). | LIVE |
| `check_glory.sh` | Does Bolts of Glory cap its bolts and force a Will save against fear, do redirected child effects use the parent spell's DC, and does metamagic reach the Bolts of Glory and Flame Arrow children? | LIVE |
| `check_glory_mutations.py` | Does `check_glory.sh` actually go red? This script applies three deliberate mutations -- a lost redirect DC, a `GetEffStatiVal`/`GetEffStatiMag` swap, and a `* 0x10000`/`* 0xFFFF` high-half truncation -- rebuilds, and demands each one fail the cases it should; restores source and build afterwards. | LIVE |
| `check_goblin_queen_prose.sh` | Does the Staff of the Goblin Queen description scope its +4 bonuses and -4 penalties to goblinoid wielders, matching the all-or-nothing goblinoid gate that governs every effect? | LIVE |
| `check_gravestone.sh` | Does the death screen render the epitaph's corrected wording and columns, and the date the stone is carved with? | LIVE |
| `check_grease_srd.sh` | Does the pool of grease follow the SRD? Moving out of grease rolls Balance DC 10 and costs double; a failure by 1-4 stops the move and calls for a Reflex save or a fall, a failure by 5 or more falls with no save; standing still and attacking roll nothing; Ice Floor is unchanged (inc-ckw0). | LIVE |
| `check_grow_noroom.sh` | Does a creature that grows into a Huge bulk with no room keep its old size and stay on the map, print the no-room message once, and grow when room exists; and does a shape change recalculate size at once (inc-o37m, inc-7giv)? | LIVE |
| `check_grounded_stance_live.sh` | Does the Earthsinger's Grounded Stance add its damage term to a landed blow when every condition it names is met? | LIVE |
| `check_handwritten_fixture.sh` | Does the hand-written `tools/fixtures/chars/orc-barbarian-seed1-opt0822.char` build the character the old `.sav` holds: identity, level rolls, skill ranks, perk block, spells, base attributes and every carried item equal, with the derived differences listed (spec B7)? | LIVE |
| `check_headless.sh` | Do the five properties every unattended run depends on still hold? | LIVE |
| `check_heal_maladies.sh` | Does the priest spell Heal remove the maladies its own description promises? It promised poison, disease and stunning and removed nothing at all. A test god afflicts the player with nine maladies at once; he then learns Heal in wizard mode and casts it on himself. A second measurement has him paralyse a kobold with Hold Person and cure that, because a paralysed character cannot cast on himself. The unfixed declaration leaves all ten standing. | LIVE |
| `check_held_mana.sh` | Do the held-mana rules hold under real play? A mage casts Shield, drops it and casts it again: held mana must fall to 0 on the drop and rise by one casting's cost, not two. Cure Light Wounds must spend its mana and hold none. Mana released by a dropped buff must regenerate while current mana sits below the regen floor. `--prove-red` takes `HELD_MUT=A`, `D` or `C` to break each rule in turn. | LIVE |
| `check_hide_carried_light.sh` | Can a creature carrying a lit light source still hide in shadows (it must not)? | LIVE |
| `check_hide_distraction.sh` | Do an attack and a heard noise distract a watcher (-5 to Spot and Listen, counted once, gone at its next action), does a roar give -10 for 3 rounds to every creature it reaches, does a countersong remove it, and does the step check use the Listen modifiers? inc-u3dp. | LIVE |
| `check_hide_dynamic_light.sh` | Does a creature hiding in a cell lit only by a dynamic external source -- magma, a live wall torch, or another creature's torch, with no static `.Bright` and no carried light -- get its hide broken and warned? | LIVE |
| `check_hide_god_event.sh` | Does each hide/spot roll (`EV_SPOT_CHECK`) reach the god-watch dispatch, so a god script can see it? inc-u3dp. | LIVE |
| `check_hide_modifiers.sh` | Do the Spot, Listen and hider modifier functions give the ruled values for distance, darkness by sight type, watcher in light, distraction, song, roar, sprinting and item size? Expected values are literals from the ruling. inc-u3dp. | LIVE |
| `check_hide_no_spot_roll.sh` | Does a watcher roll against a hider when it regains line of sight, through real monster turns, so a tied pair gives both answers -- and keep its result while nothing changes? The reproduction for inc-u3dp. | LIVE |
| `check_hide_note_cap.sh` | Does a watcher that checks 100 hiders keep only 32 spot-result notes, and keep the newest, so its status list never reaches the engine cap of 256? inc-6lwjk. | LIVE |
| `check_hide_pairs.sh` | Does a watcher re-test a hider only at its own action, skip the pair when nothing changed, re-test it after either one moves, a new hide or a change in its own sight, re-test every pair once per round, and drop its results for hiders out of range? Counts re-tests, not rolls. inc-yp23. | LIVE |
| `check_hide_roll.sh` | Is a hide check an opposed roll with a die on both sides, stored once per watcher, with a stale result ignored after a new hide, and does reading the result consume no random numbers? inc-u3dp. | LIVE |
| `check_hide_search.sh` | Does the player's Search find a hidden creature (and still find a secret door), and does a monster that lost sight of an enemy search for it? inc-u3dp. | LIVE |
| `check_hide_triggers.sh` | Does each hider action (door, pick-up, drop, drink, read, zap, activate, Shoot from Cover) make every watcher in sight roll once with the ruled penalty, and only while hiding; does a song end a hide; does the Appraise word follow the stored result? inc-u3dp. | LIVE |
| `check_holy_avenger_dispel_cl.sh` | Does the Holy Avenger's on-hit dispel use the wielder's paladin level as its caster level, rather than a hardcoded 12? | LIVE |
| `check_holy_symbol_slots.sh` | Does a god-marked helm worn in the helmet slot let a priest turn undead, with the same helm in the pack refused? | LIVE |
| `check_holy_undead.sh` | Does a Holy weapon, and holy damage, smite an undead creature that is not evil? Seed 4 gives a neutral zombie-templated black bear as the subject, an evil mummy as the positive control and a living neutral brown bear as the negative one. | LIVE |
| `check_horn_goodness_radius.sh` | Does the Horn of Goodness' Magic Circle vs. Evil field have its promised 60-foot (six-square) radius? | LIVE |
| `check_horn_madness.sh` | Does the Horn of Madness drain and stun a bystander while sparing its blower from both halves? | LIVE |
| `check_horn_panic.sh` | Can the Horn of Panic frighten a failed-save bystander while sparing its blower? | LIVE |
| `check_horn_plenty_prose.sh` | Does the Horn of Plenty entity declare exactly one description, and does it name the fatigue cost its `LoseFatigue(4)` code charges, rather than the duplicate fatigue-less second description it carried before? | LIVE |
| `check_horn_sewers_cr.sh` | Does the Horn of the Sewers' description state its summoned rodents have CR twice its magical plus? | LIVE |
| `check_hornblade_roaring.sh` | Does the Hornblade carry no noise-making `WQ_ROARING` quality, which would contradict the concealment design its description and `EF_HIDEQUAL` flag build? | LIVE |
| `check_hunger_penalty.sh` | Does getting hungrier still make a character stronger? Photographs one Dragonkin fed, Hungry and Starving, and refuses an order in which Hungry costs more than Starving. | LIVE |
| `check_hunger_clock.sh` | Does the per-turn hunger clock spend 1 point per 1008 ticks, with Burning Hunger multipliers capped at 7, speed at half its distance from 100% (M=125/-4 M=90/+20 M=150), x2 while regenerating, Fasting reducing, and starvation death at 0? | LIVE |
| `check_huntsman_live.sh` | Does the Twilight Huntsman reach his own spell list, smite Law rather than Good, and track at the ranger's rate, serving the ranger's opening bonus once rather than twice? | LIVE |
| `check_illus_refund.sh` | Does the illusory-damage refund still clamp to the maximum, instead of paying above it and stranding a character at 58/56? | LIVE |
| `check_illusion_flags.sh` | Does an illusion's declared IL_IMPROVED flag decide who pierces it, rather than the parity of its save DC? | LIVE |
| `check_inh_wasteful.sh` | a tome read over the inherent cap is wasted; loads the frozen orc barbarian, reads a wizard-acquired +5 DEX tome, and the probe arms on that read (INCONCLUSIVE, exit 2, when the setup fails) | LIVE |
| `check_inherent_lucubration.sh` | Do the Inherent Spell and Lucubration feats work in play? Loads `orc-mage-seed1-opt0822.char`, gains a level through the real level-up path, takes Inherent Spell, picks the unmemorized Mage Armor and casts it with no rest, requiring its effect and a mana drop; then takes Lucubration, picks one book, drops every book and rests, requiring that book's selected spell to be memorized while a spell from an unpicked book is not; then loads `xsummon-priest-seed5-opt0822.char`, drops the holy symbol, picks Bless as Inherent and casts it, while another divine spell is still refused. Fails on any assertion in a run's error log. Red on master, where the pick menus do not exist (inc-2jd0). | LIVE |
| `check_inflict_moderate_desc.sh` | Does the Inflict Moderate Wounds description in `lib/pspells.irh` say "maximum 2d8+10", matching its `2d8 + LEVEL_MAX10` value, rather than the old "maximum 1d8+10" (inc-24wm)? | LIVE |
| `check_intensive_study_play.sh` | Does taking Intensive Study's caster-level study through the ordinary level-up feat menu raise the character sheet's Spell Slots line to the spellcasting chart at the new effective caster level, read off the screen after a real `Player::AdvanceLevel` level-up rather than a probe? | LIVE |
| `check_inv_cursor.sh` | Does a walk of a pack survive a nested walk of the same pack? Loads `xsummon-priest-seed5-opt0822.char` and runs `INCURSION_INV_CURSOR_PROBE`: an outer walk of the player's pack visits every item, container contents included, in the unnested order, while its body runs `CalcValues`, a skill check, a script event handler, or the Lucubration book check; the same for a monster's pack; a rest intuits every unidentified item; the god identify aid identifies every item; an inner call that destroys or drops the next item ends the walk without returning it. Red on code without `InvCursorGuard` (inc-y2fkq). | LIVE |
| `check_item_flag_protection.sh` | Do Bracers of Neutralization keep an iron maul at 262/262 HP against acid-blob retaliation through EF_PROTECTS_ITEMS? | LIVE |
| `check_item_hardness.sh` | Does Item apply hardness modifiers once after preserving immunity, with QItem delegating? | LIVE |
| `check_item_owner_resist.sh` | Does item damage use its own defences without owner resistance or immunity? | LIVE |
| `check_item_type_id.sh` | Does identifying one item teach its kind for every flavoured type, so the next of that kind arrives already named? | LIVE |
| `check_javelin_lightning_savedc.sh` | Does the Javelin of Lightning's Reflex save use the DC its description promises? | LIVE |
| `check_key_directives.sh` | Do the screen-driven key-script directives `@choose`, `@cursorto`, `@cursorto:mark` and `@expect` reach a menu entry that counting could not? | LIVE |
| `check_kit_arrangement.py` | The rule engine behind `check_kit_arrangement.sh`: reads one run's `KIT_PROBE` lines from `errors.log` and judges rules R1-R6. `--selftest` runs twenty-four hand-written arrangements, one right and the rest each wrong in one rule. `gate: none`; the gate runs the `.sh`. | NONE |
| `check_kit_arrangement.sh` | Does creation arrange the starting kit by the design (inc-zzwm)? Eight seeded builds (`tools/keys/kit-*.keys`); `INCURSION_KIT_PROBE` logs every stack's slot, skill, dice and grip at the end of creation, and `check_kit_arrangement.py` derives the expected arrangement per build and prints which of R1 (worn gear, proficiency), R2 (weapon in hand), R3 (off hand), R4 (other weapons), R5 (belt pouches), R6 (no duplicate base item outside the exempt kinds, inc-6fii) failed. `--selftest` proves the rules go green and red without a game run. RED on master until inc-zzwm lands. | LIVE |
| `check_kite_shield_once.sh` | Does a shield-feat character end character creation with exactly one kite shield, not a stack of two? Builds a Human Paladin with Shield Expert (`tools/keys/kite-shield-expert.keys`, seeds 1-3, options-2026-08-22) and reads `INCURSION_CHAR_PROBE`'s `logs/charprobe.txt`: FAILS on "2 kite shields" or a Defense Class breakdown with no shield term, INCONCLUSIVE on a missing sheet or Defense Class line (inc-6fii). | LIVE |
| `check_ki_strike_live.sh` | Does the module grant a Monk Ki Strike? One session photographs the character sheet's Special Abilities block at 1st level and again at 4th: nothing, then `Ki Strike +1`. Reads a compiled module, so a red run after editing `lib/` usually means `./incursion -compile main.irc` was not run. | LIVE |
| `check_kill_guard.sh` | Does the Claude subagent kill guard keep an implementer from signalling a process it did not start (inc-7zpw)? `tools/kill_guard.py` is a PreToolUse Bash hook that, only when the hook input carries an `agent_id`, appends the marker line `#kill-guard:subagent` to the command (keeping every other `tool_input` key); the main session is untouched. `tools/kill_guard_prefix.sh`, installed as Claude Code's `CLAUDE_CODE_SHELL_PREFIX`, sees the marker and applies the Seatbelt sandbox (`tools/kill_guard.sb`) that allows a signal only to a process in the same sandbox. The check drives the hook with hand-written JSON and runs the hook's output command through the prefix as Claude does: an outside `sleep`/marker process must survive a subagent `kill`/`pkill -f` (reporting "operation not permitted"), a process started in the same shell must still die (rc 143), other `tool_input` keys survive, the marker is appended once, `additionalContext` appears only for a kill, the unmarked path is transparent (stdout, exit code, stdin, quoting), and a nested sandbox degrades gracefully. `--selftest` proves the marked command run unwrapped goes red. Run OUTSIDE any sandbox; `sandbox-exec` cannot nest, and inside one the positive control reports UNMEASURED. | CHEAP |
| `check_killing_hands.sh` | Do Bracers of Killing Hands pay two points per plus to both unarmed accuracy and damage? Equips a known, identified +2 pair and requires +4 on both lines of the sheet's Brawl block. | LIVE |
| `check_killxp_loop.sh` | Does kill experience survive a loop in leader and diplomacy links (inc-946vn)? From a loaded fixture, `INCURSION_KILLXP_PROBE` builds three fixed scenes (direct credit, a leader chain with no loop, and the same chain with a back-edge DIPLOMACY_TAG) and credits one kill in each. The control and loop scenes must each pay the player 75% of the direct gain, and each creature in the loop must be visited once. FAILS on a recursion or a wrong number, UNMEASURED on a missing log or scene line. | LIVE |
| `check_know_magic_desc.sh` | Does the Knowledge (Magic) skill description describe what the skill does, and no longer promise casting without a spellbook? | LIVE |
| `check_knowledge_domain_sp.sh` | Does the Knowledge domain's extra skill point come only on a priest level? Loads `human-priest-mage-seed4-gate.char`, gains Mage 2, then Priest 2, in wizard mode, and counts the Priest rank pool in the Skill Manager before and after each: a mage level must add 0, a priest level 7 (4 class, 2 Human, 1 Knowledge). Exits 2 when the pool or the new level cannot be seen. Red when Knowledge's EV_ADVANCE has no class test (inc-iwix). `--prove-red` supported. | LIVE |
| `check_kobold_horn.sh` | Does the Horn of the Kobolds, blown by a non-kobold wielder, summon hostile kobolds as its page promises, rather than the friendly ones the bare `EA_SUMMON` always gave? | LIVE |
| `check_known_trap_prompt.sh` | Does the confirm shown before a player steps onto a found trap state the odds, "(N% to avoid)" or "(cannot be avoided)"? Runs `tools/keys/known-trap-prompt.keys` (kobold rogue fixture, a found deathblade scythe trap, seed 3), reads the screen dump of the open prompt, FAILS when no prompt is on screen, and checks N against 5 x the d20 results that beat DC 23 with the sheet's Reflex +4. | LIVE |
| `check_kysul_nightmare.sh` | Does Kysul's rank-6 grant give the character the spell Nightmare (inc-pu6v.282)? Runs `tools/keys/kysul-nightmare.keys` (Become Divine Champion, Kysul, god level 6, seed 1), reads the sheet's Innate Spells block, exits 2 when the block or Distance Distortion is missing, 1 when Nightmare is missing. | LIVE |
| `check_landed_files.py` | Does every new resource and new module-level script variable of this bead live in `lib/landed-<bead-id>.irh`, and does `lib/landed.irc` include every landed file and only existing ones? Reads the built module (`incursion-headless -resorder`) and the base branch's `tools/resource_order.ledger`; a name the base ledger lacks is new. Exits 2 when it cannot read the module, a ledger or the bead id (the branch name). `--selftest` needs no build. Spec `docs/superpowers/specs/2026-10-31-no-shared-tail-design.md` 4.1. | NONE |
| `check_landing_uses_shared.sh` | Does every landing run the shared checkout's landing machinery? Builds scratch repositories and checks that a worktree's copy of `finish_bead.sh` hands the run over to the shared checkout's copy, `nightly_verify.sh` refuses a landing-mode run without the marker only the current `finish_bead.sh` sets, and the hooks call `check_commit_lane.sh`, `check_epic_merge.sh`, `check_bead_publish.py`, `sync_issues.sh`, and `publish_wiki.sh` from the shared checkout (inc-x604). | LIVE |
| `check_layout.sh` | Does this build play the same game when its objects sit at different addresses? | LIVE |
| `check_layout_sweep.sh` | The same question over many seeds and key scripts, which is the only form of it that can close the inc-dhc class. Builds the probe binary itself and runs with the builds in `nightly_verify.sh`. A seed whose session bought too little game time is reported as unmeasured, never as a pass. | LIVE |
| `check_ledger_rows.sh` | Does every ledger row in `docs/REPORTING-GATE.md` sit under the heading whose column shape it has, so no tracking id is dropped? | LIVE |
| `check_libtcod_mode_change.sh` | Does libtcod recalculate its copy rectangle after a display mode change, so the console is not left clipped to the size of the window before it? Needs a real display and takes over the screen for a moment, so it runs with the builds and not in the ratchet. | LIVE |
| `check_life_stealing_prose.sh` | Does the ball Wand of Life Stealing description state that its necromantic damage scales per plus, matching its `pval: (PLUS_1PER1)d6` code, rather than the flat "1d6 points of necromantic damage" it claimed before? | LIVE |
| `check_light_averse.sh` | Does a light-averse creature take its -4 combat penalty and squint in a cell lit only by a dynamic external source, and neither in a merely dim cell? | LIVE |
| `check_light_filter.sh` | Does light lose strength and colour crossing an ice wall? Two sessions differ by one terrain letter, and the cell two steps beyond must read dimmer through the ice than through open air. | LIVE |
| `check_light_fog.sh` | Does light pass through a cloud of fog, dimmed, instead of stopping at it? One session dumps the same cell before and after a Stinking Cloud is cast across it, and the cell must fall from `3` to `1` — it fails both if the cell does not dim and if it goes dark, because a dark cell means the light map is again asking whether an eye could see through rather than whether light passes. | LIVE |
| `check_light_trim.sh` | Do the two display-only lighting options, `OPT_LIGHT_EXPLORED` and `OPT_LIGHT_BRIGHT`, draw exactly the old picture at Normal and move it at every other setting? Also that neither shifts a cell's hue, that brightening cannot clip a channel, and that a corrupt option byte falls back to Normal. Links a probe against the built `Light.o`, so it measures the shipped arithmetic and needs no seeded session. | LIVE |
| `check_lightmap.sh` | Does the light map obey line of sight — no lit cell that no source can reach through walls — and does a carried light light its bearer? | LIVE |
| `check_limestone_water.sh` | Does every sampled Limestone Cave panel keep at least `BLOB_MIN 9` water squares after furnishing, topping up any panel the random blobs left dry? Seeds 7/1/2/52 through `limestone-water.keys` with `INCURSION_BLOB_MIN_PROBE=1`; RED if any panel's `count < min`, UNMEASURED if no panel needed the top-up (`before < min`), GREEN otherwise reporting the topped-up count (inc-nhgh). | LIVE |
| `check_line_comment_newline.sh` | Does the module preprocessor (`src/cpp6.c`) keep the line break after a trailing `//` comment, so `#define VSIQF_A 1 // x` does not swallow the `#define VSIQF_B 2` on the next line? Compiles a self-contained scratch module with `./incursion-headless -compile`, first with a `/* */` control; exit 1 when the following define is lost, exit 2 when it cannot tell (inc-vsiqf). | LIVE |
| `check_line_of_fire.sh` | Does the saving-throw cover-and-band rule for a weapon shot hold -- a -4 penalty per occupied square between shooter and target, a further -4 for the target's own square when the target is not its head, one roll, and a miss resolved by a per-square Reflex save walking the band in contents-chain order? Oracle is `LineOfFireProbe` (`src/Fight.cpp`) under `INCURSION_LOF_PROBE`, throwing a forced-roll dagger down a five-rat line. | LIVE |
| `check_line_of_fire_effects.sh` | Do the 15 bolt/ray effects the line-of-fire rework touches carry `EF_ATTACK` and the right save field, while Call Companions gains neither and Magic Missile, Force Missiles and Acid;wand still carry no `EF_ATTACK`? Pure text over `lib/*.irh` via `tools/line_of_fire_effects.py`, no build needed. | LIVE |
| `check_line_of_fire_spell.sh` | Does the same cover-and-band rule apply to an `EF_ATTACK` spell bolt rolled against touch defence, while an effect with no `EF_ATTACK` (Magic Missile) passes every body in the line unerring and a beam still strikes everyone? Oracle is `LOFSpellProbe` (`src/Magic.cpp`) under `INCURSION_LOF_SPELL_PROBE`, casting Eldritch Bolt down the same five-rat line `check_line_of_fire.sh` uses. | LIVE |
| `check_linux_build.sh` | Do both backends still build on Linux, and does a seeded run still play with no errors? Needs Docker; so do `check_linux_save_roundtrip.sh` below and `check_gcc_o2_char_create.sh` above, and no other check. | LIVE |
| `check_linux_gcc_dive.sh` | Guards inc-eikp.2 — `Map::Map` (and any constructor on the new-map path) must assign its members rather than lean on operator-new zero-fill. Runs `dive.keys` seed 1 on Arch GCC with `INCURSION_GCC_RAW_DSE=1` via `tools/linux_run.sh`, so it reaches the map-generation path chargen-only checks never reach. Needs Docker, run by hand. | LIVE |
| `check_linux_save_roundtrip.sh` | Does a v1 save still load on x64 Linux? Saves a character on Linux and loads it back (Case A), then loads a macOS-made fixture (Case B), requiring each load run to show the engine's own "Welcome back to Incursion, <name>!" greeting and the character's sheet (inc-eikp.1). Needs Docker; runs both Debian 11 and Arch unless `--distro` narrows it, and both clang and gcc unless `--cc` narrows it. A `--cc gcc` run builds with `INCURSION_GCC_RAW_DSE=1`, so it sees unassigned members rather than the `-flifetime-dse=1` mask (inc-eikp.3). A run reporting NO GAMEPLAY is a FAIL for a load. | LIVE |
| `check_load_corrupt.sh` | Does the real binary refuse ten hand-corrupted saves cleanly and still load two genuine ones? | LIVE |
| `check_load_guard.sh` | It forces memory pressure and high load through test-only variables and checks `tools/load_guard.sh` refuses only on memory pressure, and that `tools/timing_log.sh` writes one well-formed row. | LIVE |
| `check_logrotate.sh` | Does log rotation keep the right archives and prune only names it made itself? | LIVE |
| `check_loot_claim.sh` | With a paladin loaded, do non-hostile creatures leave a party kill's drops alone while the paladin is in the room, may a thief that took one be attacked with no prompt or guilt, does a fleeing creature without one still raise the prompt, and does the claim end once the paladin leaves the room and loses sight of the drops? (inc-a7jq) | LIVE |
| `check_loremaster_live.sh` | Does the Loremaster's Bibliographic Insight add its extra attribute points when he reads a tome? | LIVE |
| `check_lost_enemy.sh` | Does a hostile goblin that loses all perception of the player walk to the square where it last perceived him, and does a goblin that hears a noise from an empty square walk to that square? In each case it must then search on 5 of its own turns and drop the target. Opt-in `LostEnemyProbe` (`src/LostEnemyProbe.cpp`) stages both cases on a loaded character and runs 40 monster turns; two controls place the goblin on the square by hand to prove the assertion can pass. Exit 2 means the staging failed, for example when the goblin still perceives the player (inc-9622). | LIVE |
| `check_luckblade_plus.sh` | Does the Luckblade keep its magical plus when the wish it would charge for is refused, rather than grinding down first? | LIVE |
| `check_lz_uncompress.sh` | Can the LZ77 and RLE decoders be made to write past their output buffer? | LIVE |
| `check_mage_cast_nobook.sh` | Can a Mage cast a memorized arcane spell with no spellbook in his pack, while a Priest with no holy symbol equipped still cannot cast a divine one? Loads `orc-mage-seed1-opt0822.char`, drops all six books and casts Shield, requiring its own effect message and a drop in mana (the "You don't have a spellbook" refusal alone never passes); then loads `xsummon-priest-seed5-opt0822.char`, drops the holy symbol and casts Bless, requiring the holy-symbol refusal. Red until the spellbook requirement in `Creature::Cast` is removed; the priest half is green before and after. `--prove-red` (on a green tree) casts Magic Missile instead of Shield (inc-q04n). | LIVE |
| `check_mage_loadout.sh` | Does a Mage's spell loadout change only at a full rest, and only with the spellbook in hand? Loads `orc-mage-seed1-opt0822.char`, swaps Convulsion for Endure Cold on the Learn Spell checklist, and reads the cast menu before the rest, after a rest without the books (nothing memorized, the message names the spells) and after a rest with them (swap done). Also observes the full-level, class-grant and Esc refusals. `--prove-red` removes the `ApplySpellSelection` call in `Player::Rest` (inc-j5yo). | LIVE |
| `check_mana_regen_cast.sh` | Under real play, no forced state: a mage casts Burning Hands 35 times to bring mana into the 35-80% band the regen floor cares about, waits about 75 turns without resting, and stays at the same mana -- rather than rising, which is what the un-fixed floor would let happen. | LIVE |
| `check_mana_regen_floor.sh` | Does the player mana-regen floor start high and fall with Concentration, rather than starting low and rising? Forces Concentration low then high on a live loaded player and drives 50 real ticks through `Creature::DoTurn`. | LIVE |
| `check_mark_of_punishment.sh` | Does Mark of Punishment hurt the MARKED creature (Con damage 1, then 2, then 3 per failed-save strike) and leave the lawful creature it strikes untouched? A lawful paladin touches a hostile ogre, then the ogre strikes him with every save forced to fail; the check reads both Constitutions after each turn. Red on the unfixed hook, which saves and damages the lawful victim and crashes the game on a NULL attacker (inc-7mkt). | LIVE |
| `check_masterarcher_concentration_prose.sh` | Does the Master Archer class page state Concentration 7+, matching the entry gate's `ISkillLevel(SK_CONCENT) < 7` and the refusal message, rather than the "+10" it advertised before (inc-5zhp / inc-tek.8.3 PA-03-F3)? | LIVE |
| `check_masterarcher_live.sh` | Does the Master Archer's Ranged Sneak Attack fire only with a long bow or a short bow, and not with every launcher? | LIVE |
| `check_music_choir.sh` | Maximized live Music of the Spheres damage at caster level 8, with and without a level-6 bardic ally; Chain Lightning full damage on each of three hostile targets; Shadow Step's calculated range at shadowdancer level 0 (`SHADOW0`, expected 12) and at a temporary shadowdancer level 3 (`SHADOW3`, hard-coded expected 18). Loads a frozen priest through `MusicChoirProbe` (`src/Magic.cpp`), logs actual arc counts, and requires every case to pass. | LIVE |
| `check_music_spheres_area.sh` | inc-ctee: does Music of the Spheres reach a hostile CR 5 creature 8 squares away but not 9, paralyze for 1d4 rounds (with or without a choir), and keep the god's condition at 10+2*CL (+2 per choir level)? Opt-in `MusicAreaProbe` (`src/MusicAreaProbe.cpp`) casts from a loaded priest with forced natural-1 saves. FAIL, INCONCLUSIVE or missing results exit nonzero. | LIVE |
| `check_bane_radius.sh` | Live Bane morale status at engine distances 5, 6, 7 and 9 from a loaded priest. Requires only distance 5 affected; FAIL, INCONCLUSIVE or missing results exit nonzero. Opt-in `BaneRadiusProbe` dispatches the spell effect directly, bypassing learned-spell selection. | LIVE |
| `check_monster_disarm.sh` | inc-procw: do a handless monster and a mindless monster plan and throw no disarm, while a monster with hands and a mind still plans one? Opt-in `MonsterDisarmProbe` (`src/MonsterDisarmProbe.cpp`, `INCURSION_MONSTER_DISARM_PROBE`) runs the real `Monster::ChooseAction` 40 times beside a loaded character for a giant dragonfly (`M_NOHANDS`), a flesh golem (`M_MINDLESS`, hands, given a long sword) and a kobold (control), counting turns that offered `ACT_DISARM`; `INCURSION_DISARM_FORCE` forces the 2 percent roll, so no seed decides a count. It also throws `A_DISA` at the character 30 times: all must ABORT and the weapon must stay. `--prove-red` reverts the maneuver guard in `src/Fight.cpp`; `CHECK_DISARM_MUT=planner` reverts the planner guard in `src/Monster.cpp`. | LIVE |
| `check_monster_feats_exist.sh` | inc-4trf: does every feat in a monster's `Feats:` list, read from `lib/program.i` (the built module source, where `#if 0` blocks are gone) and numbers mapped back to `FT_` names through `inc/Defines.h`, have a row in `src/FeatTab.cpp`'s `FeatInfo[]`? A name with no row makes `FeatName()` print its `---N (below ...)---` debug fallback in the monster's description where the feat's name belongs. Static, reads no seed; FAILs when `lib/program.i` is missing or older than any `lib/*.irh`/`lib/*.irc` (rebuild with `BACKEND=posix ./build_macos.sh`); fails naming the resource, line and feat. | LIVE |
| `check_monster_feats_live.sh` | inc-4trf: in a live game, does each Dash monster (cheetah, juvenile arrowhawk, plague of rats, scarab swarm) move faster with Dash on than off on the same creature, does the cave tyrannosaurus's Weapon Focus add 1 to `hit_brawl`, does the medium fire elemental have Weapon Finesse, and does the water genasi lack `FT_MASTER_THROW`? Runs `INCURSION_MONSTER_FEAT_PROBE` on a loaded fixture; accepts the known exit 5 when the probe reports DONE. Fails naming the monster. | LIVE |
| `check_monster_init_hp.sh` | inc-tmys: does `Monster::Initialize` keep `cHP == mHP + Attr[A_THP]` for a tree-elevated elf that takes the "wildshaped druid" template? Builds that monster in a loaded session through opt-in `MonsterInitProbe` (`src/MonsterInitProbe.cpp`, forces `ELEVATED` in place of a tree square) and fails while the ASSERT at the end of the EV_INITIALIZE events fires, or when the probe does not complete the path. Green once the fix lands; `--prove-red` restores the fall damage inside Initialize. | LIVE |
| `check_menu_overflow.sh` | Does a menu with more than 52 options still draw and select every row, rather than losing the ones past the alphabet? | LIVE |
| `check_menu_page_arrows.sh` | Does the RIGHT arrow page a long selection menu forward, so a Steam Deck player who has a stick but no Tab key can reach a row on the second page and still pick it? | LIVE |
| `check_menu_value.sh` | Does a script menu give back the same object handle it was handed, above the 16-bit line? | LIVE |
| `check_minor_drain_touch.sh` | Does Minor Drain, now a touch spell, refuse a distant target and a bare square, and still fire its heal on a successful touch? `tools/keys/minor-drain-touch.keys` places a goblin out of melee reach, casts, then closes and bump-attacks until the touch-only `A_TUCH` message lands; the no-prompt refusal itself is proved structurally by `check_line_of_fire_effects.sh`. | LIVE |
| `check_message_log.sh` | Does a `headless.sh` run write every game message, in order with its turn, to `logs/messages.log`, including one a `-- more --` prompt cleared and one that no screen dump shows, and is the log the same with the prompt option on and off (inc-5hv9h)? A scripted priest meets a summoned frost giant with every blow forced to miss; the check plays the scene twice, differing only in the `OPT_AUTOMORE` byte of the settings copy. Exit 2 when no prompt showed. | LIVE |
| `check_mirrored_lane.sh` | Does a `mirrored` bead stay off everything that WRITES to GitHub, while its open or closed state is still reconciled? Drives the real `sync_issues.sh` with `bd` and `gh` stubbed, then reads the id list handed to `bd github sync`. A regression here silently replaces an outside reporter's issue body with ours. `--selftest` proves the check bites. | LIVE |
| `check_module_rebuild.sh` | Does an ordinary build put this tree's scripts into the game, while an instrumented build still leaves the module alone? | LIVE |
| `check_monk_mode_text.sh` | Does the Monk Preferred Attack Form option text (`OPT_MONK_MODE`, `src/Tables.cpp`) describe NATURAL mode's bonus as damage only, matching `ListAttacks`, rather than the speed bonus it promised before? | LIVE |
| `check_monster_memory.sh` | Does the game record what the player has met, and show him only that? Recalls one creature's entry from a character who has met nobody, then from one who has killed ten, and reads the save's own `MonMem` rows through `tools/dump_save.sh` to keep Seen, Fought and Kills apart -- a kobold only looked at, an ogre struck once, ten humans killed. Before inc-q98a nothing wrote any of those fields and `Monster::Describe` read a hardwired perfect record, so every creature's complete entry was visible from turn one. | LIVE |
| `check_monster_route_door.sh` | inc-zm6li: does a monster route through, open, pick, Knock or break a closed door by the owner's rules? Opt-in `RouteProbe` (`src/RunToProbe.cpp`, `INCURSION_ROUTE_PROBE=door*`) puts one door in a U-shaped corridor on a loaded character and stages fifteen scenarios: an open-able door, a door closed again, locked and no-hands doors with and without another open path, a secret door, a known-trapped door, the five-try break limit, lock picking (success and five failures), Knock by spell, wand and scroll, and a companion following through a door. Multi-turn scenarios use `INCURSION_FORCE_PURSUE`. Fails naming the scenario; exits 2 when the staging does not hold. | LIVE |
| `check_monster_route_to_target.sh` | Does a monster find a route to a hostile creature it perceives behind a wall? Opt-in `RouteProbe` (`src/RunToProbe.cpp`, `INCURSION_ROUTE_PROBE`) builds a U-shaped corridor on a loaded character, puts a telepathic giant rat at the far end with no line of fire, and calls `Monster::SmartDirTo` once. It fails when the answer is CENTER (no route) and exits 2 when the staging does not hold. Before inc-rabe the target's own square refused the route search, so the answer was always CENTER. | LIVE |
| `check_monwield_drain.sh` | Does a monster that wields a weapon opposed to its alignment lose two levels? `INCURSION_MONWIELD_PROBE=1` makes a troll and a kobold good and has each wield an unholy long sword. The troll's drain total must fall by 2 and the kobold must die (inc-qaav4). | LIVE |
| `check_mount_size.sh` | inc-2mea: does every mount check apply one rule, that a mount must be larger than its rider with no upper limit? Opt-in `MountSizeProbe` (`src/MountSizeProbe.cpp`, `INCURSION_MOUNT_SIZE_PROBE`) runs six cases on a loaded character through the real `EV_MOUNT` and a real size-changing `CalcValues`: Small and Medium riders on a tiger, an elephant and ponies, some grown or shrunk one size after mounting. Before inc-2mea the mount action refused a Huge quadruped and admitted Small-on-Small and dwarf-on-Medium, and the recalculation threw a rider whose mount became more than one size larger. | LIVE |
| `check_mounted_cast_time.sh` | inc-2zpv6: does a mounted caster take the 15 extra turns on a non-still spell only when Ride is below 10 and Balance below 20, and none on a still spell? Loads `orc-mage-seed1-opt0822.char`, summons and mounts a horse, sets Ride and Balance exactly through scratch gods (`tools/fixtures/mounted-cast-gods.irh`), casts Shield and compares the turn counter and the "Casting on a moving mount" message with the unmounted cast of the same run: Ride 9 +15, Ride 10, Balance 20 and Still Spell +0. Red on the Ride 10 case before the change. Seed-independent (1-5). | LIVE |
| `check_sleep_quality.sh` | inc-30ur: does the sleep weapon quality (`WQ_SLEEP`) work? Opt-in `SleepQualityProbe` (`src/SleepQualityProbe.cpp`, `INCURSION_SLEEP_QUALITY_PROBE`) runs six cases on a loaded character: `QualityOK` accepts it on a trident and a long sword, a Kysul blessing on a +1 trident adds it, and a hit puts a cave orc to sleep only when the attack beats Defense Class by 5 or more, the target is not sleep-immune and its Fortitude save fails (forced with `INCURSION_FORCE_SAVE_ROLL`). Before inc-30ur `QualityOK` refused it on every weapon and nothing applied it on a hit. | LIVE |
| `check_multiply_noroom.sh` | Does `Creature::Multiply` leave a copy its `PlaceAt` could not place alone? `INCURSION_MULTIPLY_NOROOM` makes `PlaceNear` behave as if no square is free for the copy `Multiply` is placing, so the deleted-copy state is reached on demand; the check fails if `errors.log` carries the `inc/Map.h:275` assert and reports UNMEASURED if the switch refused no copy. | LIVE |
| `check_encounter_skip_reset.sh` | Seed 7 dive with `tools/gates/Options.Dat` and `INCURSION_ENCSKIP_PROBE=1`: RED on any dirty Stage 4 entry or PopulatePanel assertion; UNMEASURED without a retry/nested pass; GREEN otherwise, reporting the retry/nested pass count (inc-nhgh). | LIVE |
| `check_mundane_autopickup.sh` | Does autopickup keep an EF_MUNDANE item -- holy water, tanglefoot bags, the alchemy line -- out of the pack, while still stowing the same drop's unidentified potion? | LIVE |
| `check_natural_healing.sh` | inc-wrfz: does one waking game hour heal 1/16 of the full-rest formula (within 1 HP), with and without the Heal skill, exercise Constitution once per HP healed, and do nothing at full HP? `NatHealProbe` (`src/Create.cpp`) drives 300 real steps through `Creature::DoTurn` on a loaded orc mage. `--prove-red` halves the heal rate and requires a failure. | LIVE |
| `check_natural_one_attack.sh` | Does a natural 1 on an attack roll always miss, even when the total beats the defense? Pins the d20 with `INCURSION_LOF_FORCE_ROLL` on a frozen mage given +30 to hit by a scratch-module god, and reads the engine's own `Attack: 1d20 (n) ... [hit\|miss]` line: roll 1 must miss, roll 2 and roll 20 must hit. | LIVE |
| `check_natural_save.sh` | Does a natural 20 on a saving throw always succeed, and a natural 1 always fail, regardless of Bonus + roll vs DC? Reads the printed `Save: 1d20 (roll) ... [success\|failure]` line from many seeded sessions -- DC 15 tanglefoot strands for volume, DC 27 guardian runes (a level 1 paladin's own bonus cannot reach it) for the edge case a modest DC can never supply. | LIVE |
| `check_natural_speed.sh` | Has the hard-coded brawl-speed floor drifted from the fastest weapon in `lib/weapons.irh`? Reads the data; runs nothing. | LIVE |
| `check_lightning_fists_speed.sh` | With the natural-speed option on, does Lightning Fists raise a level 1 human monk's Brawl speed on the sheet, 175% to 200% (the base is added, not a floor)? Loads two fixtures that differ in one feat. | LIVE |
| `check_natural_speed_live.sh` | Does flipping one byte of `Options.Dat` really move the Brawl row on the character sheet, 100% to 175%? Refuses to pass if a run never entered a map. | LIVE |
| `check_necr_heals_undead.sh` | inc-qpiyc: does negative energy heal an undead and hurt a living creature? Opt-in `NecrHealProbe` (`src/NecrHealProbe.cpp`, `INCURSION_NECR_HEAL_PROBE`) deals 20 AD_NECR through `ThrowDmg(EV_DAMAGE, ...)` on a loaded character: a ghoul at 200 of 400 HP must gain HP, a ghoul at 399 must end at 400, and a giant rat must lose HP. `--prove-red` reverts the immunity-gate change in `src/Fight.cpp` and requires a failure. | LIVE |
| `check_necro_undead_pool.sh` | Does a Necromancer's level-1 BONUS_PHD reach `PHD_UNDEAD`, the pool Animate Dead and Create Undead charge created undead to, instead of `PHD_COMMAND`, which a pure mage cannot carry? Generates both the Necromancer and a non-specialist mage by chargen inside the run (a frozen save would already hold the grant), reads `PHD UNDEAD`'s max off the wizard Group CR Totals block (1 against 0), then creates a wight through a real `MakeCompanion(PHD_UNDEAD)` caller and reads the charged pool: the Necromancer charges it against undead (`PHD UNDEAD 2 / 1`, overflow `PHD MAGIC 1 / 1`), the other mage through magic alone (`PHD UNDEAD 2 / 0`, `PHD MAGIC 2 / 1`). Casts four more times on the level's other corpses: both mages are refused starting at cast 3 and stay refused through cast 5, showing a finite refused count of N=2. The admission chain (undead -> magic -> party) in `Monster::MakeCompanion` is Traced only: its old and new rules differ only while the magic pool has headroom, and a level-1 wight already overflows it, so no level-1 run separates them. | LIVE |
| `check_nested_encounter_cr.sh` | inc-upw.7: does a dive on seed 33 finish without the empty-encounter assert (`GetEncounterCreature(0)`)? A nested encounter used to run below its own minimum CR, build nothing, and leave an all-nested group empty. Master never hit it on seeds 1-400, so this goes red only on the inc-u3dp tree or with the clamp in `src/Encounter.cpp` reverted. | LIVE |
| `check_newlevel_divine_spell.sh` | Can a divine caster cast a spell picked for a new level's free slot at once, with no rest? Loads `orc-priest-seed4-gate.char`, gains Priest 2 in wizard mode, marks Detect Evil into the free level-1 slot on the Learn Spells table, confirms through the summary box and reads the cast menu with no rest: `Detect Evil` must be listed. Exits 2 when the free slot, the mark or the cast menu cannot be seen. Red when every divine mark outside creation only waits for the rest (inc-5p2z). | LIVE |
| `check_nightly_bisect.sh` | Does the nightly bisect name the landing that broke a check, and nothing it cannot prove? Builds a throwaway repository of `--no-ff` landings around a made-up check and runs `tools/nightly_bisect.sh` on it: the breaking landing must be named, while a check absent at an early commit, a last good commit off the first-parent line, a check whose result flips on a re-run and a zero time budget must name nothing (inc-t3iu). | LIVE |
| `check_nightly_seed_sweep.sh` | Does the 23:00 launchd seed sweep (4-hour budget, `tools/launchd/`) build its own worktrees of master and remove them after, sweep a check changed since the last run before the rotation, carry an unreached changed check to the next run, start no check after the budget, run every sweep in its own tree with 5 distinct slot dirs, run lanes at the same time, resume an old one-line state file, list seed-dependent and no-answer checks, and exit 2 on a failed build or a missing sweep command? Runs `tools/nightly_seed_sweep.sh` in a throwaway git repo over fake checks and a stub sweep (inc-ug5y, inc-jt3yu). | CHEAP |
| `check_script_map_read.sh` | Does a script read of a thing's map (`X->m`), while the thing is on no map, return 0 instead of crashing? `INCURSION_MAPREAD_PROBE=<varid>` runs the generated `GetMemberVar` on an off-map item (inc-m2c6). | LIVE |
| `check_seed_sweep.sh` | Does `tools/seed_sweep.sh --slots` run the seeds at the same time, each in its own slot directory, and give the same output and exit codes as the serial path? Runs fake checks in fake slot dirs, no game (inc-jt3yu). | CHEAP |
| `check_no_per_key_branch.sh` | Does the `.char` parser, the File creation source, the recorder or `tools/build_fixture.sh`, `tools/fill_chars.sh`, `tools/char_rekey.sh` branch on one decision key (`case CK_`, a comparison with a key, a key-name string, a second list of key names such as a one-argument `X(NAME)` list macro: a property of a key is a column of `CREATION_KEY_LIST`)? `--selftest` adds one branch of each rule to a copy and must go red on each (spec B18). | CHEAP |
| `check_no_shared_tail.sh` | Do two branches that each add one effect in their own `lib/landed-<bead-id>.irh` merge with no conflict, and do both effects land after every position the base ledger records? Clones HEAD under `logs/`, sets the merge-driver config `tools/worktree.sh` sets, merges `inc-testa` then `inc-testb`, builds the clone with `BACKEND=posix ./build_macos.sh`, reads `incursion-headless -resorder`, then runs `tools/check_resource_order.sh` there. Plays no game, so no seed is involved. `--prove-red` appends both effects to `lib/mundane.irh` instead: the second merge must conflict, and the check exits 1 (2 if it does not conflict). `--keep` keeps the clone. Exit 2 when it cannot clone, build or dump. Reads HEAD, not the working tree. Spec `docs/superpowers/specs/2026-10-31-no-shared-tail-design.md` AC1. | LIVE |
| `check_nonnormal_invariant.sh` | Is non-normal detection (an infravision character in darkness) byte-identical across the inc-jcg4 unified-light change over seeds 1-10? | LIVE |
| `check_number_values.sh` | Does `tools/number_values.py` find every number in `inc/` and `src/`? Four cross-checks (two of its dump, two of saved files): define names against `clang -dD` in four build configs, values against a compiled program that prints them, then part 4, which loads every v1 save in the tree plus 14 generated ones (one from `tools/keys/terra-save.keys`, which shows the TerraRecord fields) and checks that each loads and that the reader's `INCURSION_TAG_SCAN` log holds fields (two saves of formats the reader never reads are named in the script), and part 5, which checks that every (owner, tag) of a revision 3-6 save has a row in the frozen legacy tag table `inc/SaveLegacyTags.h` (generated once from master by `tools/gen_legacy_tags.py`). The old part 3 (writer tags against the dump's tag rows) is retired: the source holds no tag numbers. `--selftest` proves each part red on a planted defect. Takes 3 to 4 minutes. Spec `docs/superpowers/specs/2026-11-06-numbers-land-on-master-design.md`, AC2 (inc-cjos0). | LIVE |
| `check_open_xy.sh` | Does `Map::GetOpenXY` refuse when no square is open, instead of answering (0,0)? Requires the `NO_OPEN_XY` sentinel to be returned and `Thing::PlaceOpen` to drop the Thing rather than place it in the map's solid outer edge. Three static greps plus a probe build (`EXTRA_CXXFLAGS=-DINCURSION_OPENXY_PROBE BACKEND=posix ./build_macos.sh`, binary named by `INCURSION_BIN`) that counts refusals, disposals and a successful-placement control -- the greps alone once passed a fix that tested the sentinel and then placed at (0,0) anyway. | LIVE |
| `check_opencode_ds.sh` | Does `tools/opencode_ds.sh` refuse to launch once the DeepSeek ledger says the budget is gone or poisoned, refuse the shared checkout, bill exactly one row for a successful harness run (cost summed from its `step_finish` events, steps counted), poison the ledger when opencode quotes tokens but no usable cost, keep the DeepInfra key out of every file it writes, confine opencode to the worktree with the Seatbelt profile, stop a harness that never writes -- billing it as one `killed=startup` row at cost 0 -- and stop a harness stuck in a DeepSeek repetition loop via the `loop_check.py` canary, billing it as one `killed=loop` row at exit 3 and copying its run dir aside? Also that `opencode/record_proxy.py` forwards a POST byte-for-byte, records request/response/meta, streams a chunked reply before upstream finishes, relays the Authorization header without recording it, and that the wrapper wires it in (one recorded request, no proxy left running) and copies `requests/` on a loop kill. `--prove-red` also mutates the proxy's request write (inc-h1bq, inc-gofz, inc-uxmf, inc-oehi). | LIVE |
| `check_opencode_sandbox.sh` | Are the DeepSeek key and the login secrets out of the implementer's reach (inc-k4wc), and can the implementer signal only processes it started (inc-7zpw)? Part 1: the Keychain, `~/.ssh`, the gh token and the other stores named in `tools/opencode/sandbox.sb` must all fail inside the sandbox the wrapper applies, while a WORKDIR file must still read (the positive control; a sandbox that does not apply is UNMEASURED, not a pass). Part 2: the key must never reach an argv -- `tools/opencode_ds.sh` runs against a temp worktree with a canary key and a silent fake opencode, `ps -axww -o args=` is sampled for the canary, and stdout, stderr and every `logs/` file are grepped after the watchdog stops the run (a run that is not stopped is UNMEASURED). Part 3: applying the real profile exactly as `tools/opencode_ds.sh` does, an outside `/bin/sleep` must survive both a `kill` by pid and a `pkill -f` by unique marker, while a process the sandboxed shell starts must still die (rc 143); a temp copy without the two signal lines is the red control and MUST let the outside kill succeed, or Part 3 is UNMEASURED. Run outside any sandbox; `sandbox-exec` cannot nest. | LIVE |
| `check_options_length.sh` | Does a settings file shorter than `OPT_LAST` load, keeping the bytes it has and defaulting the rest, and is a longer file (a newer build wrote it) left byte-for-byte untouched? Drives the real game with a frozen character and `tools/keys/options-roundtrip.keys`, which rewrites `Options.Dat`; needs the posix build. | LIVE |
| `check_options_migrate.sh` | Does an options file written before an option existed come up on that option's real default rather than its first menu choice, and does a setting the player chose on purpose survive? The file has no header, so `OPT_SETTINGS_GEN` is the only thing separating "never chosen" from "deliberately set to the first choice". Links against `OptionsGen.o`, which has no undefined symbols, so it needs no stubs and no session. | LIVE |
| `check_order_guard_bin.sh` | Does the order guard after the module compile read that module with the binary that just wrote it? `build_macos.sh` compiles the module in an unbuilt tree with the freshly built binary, so it must hand it to `order_guard.sh` via `INCURSION_ORDER_BIN`; `resource_order_check.py` must read that env and still fail closed. Case A points `INCURSION_ORDER_BIN` at a nonexistent binary and demands exit 2 naming it; case B greps `build_macos.sh` for the `INCURSION_ORDER_BIN="$ROOT/$OUT"` order-guard call (inc-ep4y). | CHEAP |
| `check_orphan_branches.sh` | Is every finished fix actually on master? It lists each branch master has not merged beside its bead's status and age. It fails on a branch whose bead is closed — the shape that stranded b855fe2 for days — and on a branch whose name is not a bead id, because nobody can then say what it was for. | LIVE |
| `check_overlapping_modifier_fields.sh` | Do two torch archons that each stand inside the other's magic circle both keep their light field when they separate, and does each end up holding exactly one circle row? Fixed 2 lit, unfixed 0. | LIVE |
| `check_owner_damage_immune.sh` | Does an item immune to a damage type stay unhurt when its own owner damages it, while an ordinary item still loses the full damage, hardness ignored? A probe (`INCURSION_OWNER_DAMAGE_PROBE`) has the player deal 5 acid to a glass viewing lens (immune) and a long sword (hardness 10). Fixed: lens 1 to 1, sword 15 to 10; unfixed: lens 1 to 0 (inc-nm59). | LIVE |
| `check_package.sh` | Is the packaged folder free of ACCENT symbols and Homebrew paths, and does it carry its data? | LIVE |
| `check_package_dirty_guard.sh` | Does every packager refuse a dirty working tree before it builds, signs or ships anything? A release on 2026-09-11 shipped another session's uncommitted files, because the packagers stage the working tree rather than a commit (inc-iezk). Exercises `require_clean_tree.sh` in throwaway repos -- clean, tracked edit, staged edit, `INCURSION_ALLOW_DIRTY=1`, untracked-only, outside a repo -- then runs every `tools/package_*.sh` in a dirty repo with stub `docker`/`codesign`/`xcrun`/`hdiutil` first on PATH and requires it to fail before any build. No Docker and no real build needed. | LIVE |
| `check_package_parity.sh` | Does every packager ship every directory the game reads at run time? `graphics/logo.png` landed in only `package_linux.sh`, so release 4's macOS downloads fell back to the ASCII title while Linux, the Deck and Windows showed the real logo, and nothing failed: the fallback is silent by design. This reads the packager scripts rather than a built folder, so it also speaks for the platforms this machine cannot build, and a new packager that is not listed in it is itself a failure. | LIVE |
| `check_pad_help.sh` | Does the `?` screen name the pad control beside each key (`Look ... D-pad > (l)`) when a controller is in front of the game, fit on the screen without an assertion, and stay keyboard-only when none is? The headless build forces the pad screen with `INCURSION_PAD_HELP=1`. | LIVE |
| `check_palettes.py` | Do the colour palettes hold sixteen distinct entries, does each colour share a hue with its `BRIGHT_MASK` partner, and do `src/Wlibtcod.cpp` and `src/Wcurses.cpp` agree on every palette they both carry? The curses backend compiles on neither macOS build, so this is the only guard on its copy. | LIVE |
| `check_paralyzed_sheet.sh` | Can a paralyzed player open the character sheet and its Conditions screen at the paralysis prompt, close them, and return to the prompt without spending a turn, while keys the prompt does not offer still do nothing? A scratch god paralyzes the frozen orc-barbarian fixture; the check reads the prompt line, the screens after `h`, `i`, `d`, `C` and ESC, and the turn counter, with a wait as the control that the turn reading moves (inc-sg8d4). | LIVE |
| `check_pass_record.sh` | Does a landing reuse a full gate pass on the same files, and only then? Copies `nightly_verify.sh`, `finish_bead.sh` and `docs_only_change.sh` into a scratch repository beside a fake build that counts its calls, then lands scratch beads: an interrupted landing and a gate run before the commit must build nothing, while one changed byte, a master that moved, a changed base or toolchain, and a stale, malformed or missing record must build twice (inc-689z); a landing driven from inside its own worktree must also land and delete both the branch and the worktree (inc-5b76). | LIVE |
| `check_peaceful_mindless.sh` | Does a pacified mindless monster stop rating the player an enemy (inc-nypm)? Seed 7, `options-2026-08-22.dat`, the frozen Druid fixture. Animal Empathy pacifies a plague of rats, and the look command must read "peaceful". Before the fix it read "hostile formerly peaceful", because `RacialHostility` jumped a mindless creature past the peaceful test. Two controls: a pacified cave lion reads peaceful, and unpacified rats read hostile. | LIVE |
| `check_periapt_closure_prose.sh` | Does the Periapt of Wound Closure description drop its false "removes infections" claim, keeping only the two effects the entity truly provides -- stop bleeding and speed healing? | LIVE |
| `check_phase_names.sh` | Does each `PHASE_` constant print its own plane name, and does every `CA_PHASE` grant in `lib/` name a plane by its constant (inc-ef99)? It reads `inc/Defines.h`, the `PhasePlaneName` switch in `src/Skills.cpp` and the grants, with no build and no seed. Before the fix, the name list had no vortex slot, so every name was one slot early. It fails when it cannot find a constant or the switch. The gameplay oracle for the same bead is `tools/repro_phase_plane_name.sh`. | LIVE |
| `check_periapt_poison_prose.sh` | Does the Periapt of Proof against Poisons description state that its saving-throw-versus-poison bonus scales per magical plus, matching its `PLUS_2PER1` code, rather than the flat "+2" it claimed before? | LIVE |
| `check_periodic_interval.sh` | Does a PERIODIC status effect fire every Val rounds, not Val-1? Two synthetic gods grant Val 3 and Val 5 timers; fixed, both fire on an even 180- and 300-turn beat across at least three firings apiece, where an unfixed build reads 120 and 240. | LIVE |
| `check_perk_armor_kept.sh` | Does the arranging step keep the armor it displaces (inc-kzp1)? A human paladin (Point Buy: no roll, no perks) with `INCURSION_KIT_GRANT="full plate armour"` wears the full plate and must still hold the kit's field plate. The oracle is the `KIT_ITEM` lines of `INCURSION_KIT_PROBE`. Exit 2 when the full plate is not worn. Seed-independent: `tools/seed_sweep.sh` reports it so. Before the fix the field plate dropped out of the inventory. | LIVE |
| `check_perk_curse.sh` | Does character creation hand out starting-perk items uncursed (inc-70nj)? `INCURSION_PERK_CURSE_PROBE=40` builds 40 Ring of Polymorphing items through the grant's own `BuildPerkItem` and logs the cursed count to `errors.log`; seeds 1-5 must each read `cursed=0`. Before the fix every seed read about half cursed; the `MakeMagical` 50% roll for an `EF_HALF_CURSED` effect is now cleared in the grant, matching `NamePerk` and `CreatePerk`. | LIVE |
| `check_perk_fields.sh` | Does every `PerkType` except `PERK_NONE` have a row in `CreationPerkFields`, and is every member of the `Perk` union written by some row's write function and read by some row's read function? `--selftest` adds a type, adds a member and deletes a row in copies and must go red on each (spec C5). | CHEAP |
| `check_perk_quality.sh` | Does a starting-perk item arrive with the qualities its generator rolled (inc-4qni)? `INCURSION_PERK_QUALITY_PROBE=40` makes 40 item perks per perk slot through `CreatePerk`, captures the rolled qualities, rebuilds each through the grant's own `BuildPerkItem`, and logs how many quality sets differ; seeds 1-5 must each read `mismatch=0`, and a seed with no quality-bearing item is unmeasured. Before the fix 131 of 178 such items differed, because `CreatePerk` stored quality number `i` (the perk number) in every slot. | LIVE |
| `check_inc_gatz.sh` | Is a Thing re-placed by a field event during a move not linked at two squares? Entering a growth field swells the player and a nested placement moves it; the map audit must stay clean. | LIVE |
| `check_inc_klenx.sh` | Does a mount thrown off during its rider's step keep the square it lands on (inc-klenx)? A loaded paladin rides a Large test mount into a field that makes humans one size larger; the size check throws the rider off mid-step, and the map audit must not show the mount linked at one square while it claims another. | LIVE |
| `check_planes_sword_prose.sh` | Does the Sword of the Planes description scope its +3 enhancement tier to outsiders generally, matching its `EV_WATTACK` handler's `MA_OUTSIDER` branch, rather than the narrower "denizens of the ethereal or astral planes" it claimed before? | LIVE |
| `check_play_build_guard.sh` | Does `build_macos.sh` refuse to build in a directory named exactly `Incursion-inc-pu6v` (also through a symlink to it), and let `Incursion-inc-pu6v.5`, another name and `INCURSION_PLAY_BUILD=1` through? `--selftest` strips the guard from a copy and must go red (bead inc-i7fmc). | CHEAP |
| `check_player_fields.sh` | Is every field the `Character` and `Player` archive blocks save listed in the script as stated, derived or excluded, with a reason? An unlisted field fails, and so does a listed field the code no longer has. `--selftest` adds a `FIELD_` line and removes one in a copy and must go red on each (spec A13, C7). | CHEAP |
| `check_portal_reach.sh` | Does every portal on a generated level share one door-aware passable component with every other portal, so a staircase never lands the player inside a sealed pocket? Sweeps 20 seeded dives, judging only the KEPT level per depth after `Map::RepairStrandedPortals`' corridor search and `src/Feature.cpp`'s discard-and-regenerate retry have had their say. Measured: 9 of 156 generated levels stranded a portal before the fix, 0 of 157 after. `--prove-red` runs the same measurement with `INCURSION_PORTAL_REPAIR_OFF=all` and PASSES only when the check FAILS -- proof this guard can be shown red, not only green. | LIVE |
| `check_space_mutations.sh` | Does each inventoried allocation space (saved field names, `SCHEMA_REV`, resource and variable positions, stored-value families, array limits, debug menu cases, pad rows, probe names, shared-tail files) catch ONE planted duplicate? It plants the duplicate in a scratch copy, requires the space's detector to go red with the message that names it, then requires the unplanted copy to pass. One line per row: `RED-OK`, `FAIL` or `SKIP`. Rows 4b and 5 read `FAIL` until a detector exists for a variable name declared twice. Takes about 60 s; compiles three sandbox modules, plays no game, reads no seed. | NONE |
| `check_spec_drain_rate.sh` | Does a specialist wizard's opposed-school cast drain 1 fatigue with a chance equal to the school penalty, not twice it? A Thaumaturge (`orc-thaumaturge-seed1-opt0822.char`) casts Magic Missile (Evocation, -10) with `INCURSION_SPEC_DRAIN_ROLL` forcing the drain roll: roll 9 must drain and show "Lacking aptitude", roll 10 must not, and both casts must spend the same mana (2). Red when the old `abs(specMod*2)` roll is restored; exit 2 when a cast spent no mana (inc-qple2). | LIVE |
| `check_special_room_overlap.sh` | Does the Parthenion ever overwrite the Ancient Library on dungeon level 2? The Library goes on a random panel not in `PanelsDrawn`; the Parthenion's fixed 27x22 grid is placed without consulting `PanelsDrawn` (`src/MakeLev.cpp`, `AN_DUNSPEC` loop). `INCURSION_SPECIAL_PROBE` logs each placed special; the check runs one depth-2 session per seed (`tools/keys/special-room-depth2.keys`, seeds 1-40, about 5 seconds) and FAILS when the two rectangles overlap, UNMEASURED (exit 2) when no seed logged both rooms. RED on the unfixed tree: seed 22. inc-ydmt. | LIVE |
| `check_specialty_grant.sh` | Does a specialist Mage still know both free spells of its school after the grant moved from a script switch to the Mage class's `SPECIALTY_SPELLS` list? Makes an Evoker and a Necromancer and reads the Known Spells section of each character dump (inc-j5yo). | LIVE |
| `check_stored_values.py` | Did a STORED family of `inc/Defines.h` (a value that reaches a save or another file) keep every value it had on the base tree (`--base`, default master)? FAILS when a base name's value changed, a base name is gone and not in `tools/retired_values.txt`, a tree-only name reuses a base or retired value (bits: overlaps it), a value is wider than the family's storage, a new bits name holds several bits that are not the OR of named ones, a new skill is outside SK_HIGH_FIRST..SK_HIGH_END-1 (or above 999), a new feat is above 799, a new feat or skill shares a number with the other family, or a `FIELD_ARRAY` / `FIELD_ARRAY_ROWS` count in `inc/` or `src/` is neither an expression of `grows` limits nor equal to the base's count at the same site (a literal or an unmarked constant is frozen; a new site is frozen from then on). Values come from the compiler. Selftest shows each case red (inc-cjos0). | CHEAP |
| `check_pray_aid_int32.sh` | Does praying for divine aid still grant anything above 32767 favour? `Character::Pray` took the total into an int16 local, so every `AID_CHART` threshold comparison failed past the wrap and the follower got nothing. Sibling of the row above, and a different narrowing: that one is the script view of `EParam`, this one is a C++ local. | LIVE |
| `check_precision_prose.sh` | Does the Eyes of Precision description state that its lowlight-vision bonus scales at 20 feet (2 squares) per magical plus, matching its CA_LOWLIGHT `PLUS_2PER1` code, rather than the flat "20 feet" it claimed before? | LIVE |
| `check_prestige_hidden.sh` | Are the eight unfinished prestige classes kept out of every class list, rather than offered and then refused after the pick? | LIVE |
| `check_prestige_profs.sh` | Does a prestige class grant the weapon and armour proficiencies its own prose promises? | LIVE |
| `check_prestige_tables.sh` | Does each prestige class print the save columns and the defence track its own fields give? | LIVE |
| `check_prompt_chances.sh` | Do the prompt-time success numbers on the overchannel, fire-anyway, craft and repair prompts come from the same expression the deciding code uses? | LIVE |
| `check_prompt_costs.sh` | Do the social, script and unknown-odds prompts name the cost or the uncertainty, with every shown number taken from the deciding expression? | LIVE |
| `check_probe_hooks.sh` | Does every debugging hook shipped in the game name a bead, or has an undeclared hook appeared outside the baseline? | LIVE |
| `check_probe_names.py` | Does every `INCURSION_*` environment name that `src/` or `inc/` reads (a whole string literal outside comments, so `getenv` and wrappers such as `probeOn` both count) have exactly one row in `tools/probe_names.txt` (`NAME<TAB>OWNER<TAB>MEANING`, sorted by byte order, OWNER a bead id or `pre-registry`), and every row a reader? Fails on an unregistered name, a stale row, a second row, an unsorted row or a malformed row, so two branches that add one name conflict in git. Exit 2 when the registry or the source is missing. `--selftest` turns each rule red on a planted input (inc-cjos0). | LIVE |
| `check_ptr_sweep.sh` | Does `sweep_ptr_order.sh` still find a pointer ordering, and still ignore a pointer equality? | LIVE |
| `check_pval_shared.sh` | Does a spell script's `SetPVal` leave the shared effect resource unchanged (inc-q4kjl)? Loads `human-priest-mage-seed4-gate` and casts Mage Armour. Probe `INCURSION_PVAL_PROBE`; `--prove-red` removes the copy in `SetPVal`. Before the fix one cast changed the spell for every later reader, so a loaded game diverged from the live one. | LIVE |
| `check_pycache_ignored.sh` | Does running a Python check that does not pass `-B` leave the tree clean? Runs `check_ability_descs.sh`, requires the `tools/__pycache__/*.pyc` it writes to stay invisible to git, and exits 2 rather than green when no `.pyc` appeared. `--prove-red` strips `__pycache__/` from a scratch copy of `.gitignore` and requires the same probe to leave litter git can see (inc-dz74). | LIVE |
| `check_python_rod_prose.sh` | Does the Rod of the Python carry a description at all, and does it name its per-plus poison-save bonus, its per-plus Constitution bonus and its three-times-daily transformation into a boa constrictor, matching its `SN_POISON`, `A_CON` and boa-summoning code? | LIVE |
| `check_quality_item_magic.sh` | Does a +0 weapon that carries a quality count as magical? `Item::isMagic` is `eID || Plus` and is NOT virtual, while `Weapon::isMagic` and `Armour::isMagic` declare their own and also count a quality, so the override never ran through an `Item*`. Holds a wizard-stamped `+0 flaming long sword` against an acid blob's no-save `A_DEQU` (the `src/Fight.cpp` hardness bypass branches on `isMagic`): it must keep its 15 hit points, where a plain sword is melted and a Holy Avenger keeps 38 of 35. | LIVE |
| `check_quality_plus.sh` | Does the item generator ever give a quality whose bonus scales only with the plus (might, endurance, the resistances, defending, and the rest of its own list) to an item with a plus of exactly 0? Probe `INCURSION_QUALITY_PLUS_PROBE` generates 200,000 armor, shield and weapon items through `Item::GenItem` on four fixed seeds, depths 1-10, and fails on any such item; cursed items with a negative plus are counted, not failed. Red before the fix (5,411 items), green after (inc-qt2c). | LIVE |
| `check_quality_self_immune.sh` | Is an armour with a resistance quality immune to that element, while its wearer still gets the resistance? A +0 leather suit of fire resistance holds 56 hit points where the plain one is left mildly burnt. | LIVE |
| `check_quiet_lookup.sh` | Does a dead object handle resolve silently where silence is correct, and still complain where a complaint is correct? | LIVE |
| `check_race_feats.sh` | Does a Dragonkin get Mantis Leap on the character sheet? | LIVE |
| `check_racial_cannibalism.sh` | Do the Orc, Black Orc and Dragonkin races still devour now that the Cannibalism feat grants it: does a new Lawful Good orc, a new Black Orc and a new dragonkin list the feat, and does a pre-change orc save and dragonkin save still gain XP from a bear corpse (inc-6at2)? | LIVE |
| `check_ranged_illusion.sh` | Does a ranged shot that the line-of-fire code lands on a creature other than the aimed one carry the aimed creature's illusion flag into `Creature::Damage`? Probe `INCURSION_RANGED_ILLUSION_PROBE` runs AIM-ILLUSION (aim at an illusion, shot strikes real cover: no crash, flag 0), AIM-REAL (aim at a real creature, shot strikes illusion cover: flag 1), CONTROL (aim at a real creature, strike it: flag 0) and LOC-ILLUSION (aim at a square holding an illusion, strike it: flag 1), and requires a logged DAMAGE on the struck creature in every case. Passes since the inc-6w5x fix. | LIVE |
| `check_ranger_divine.sh` | Does a Ranger learn divine spells it can re-pick at a rest, not permanent bardic ones? Case A: a Ranger 4 (fixture `human-ranger-divine-seed1`) learns Alarm as a Divine row, then swaps it for Arrow Mind, which waits for the next rest. Case B: an old save with Alarm held as bardic (`tools/fixtures/specimens/human-ranger-bardic-seed1.sav`) loads as divine with the same learned count. Case C: a Bard keeps Sleep bardic. `--prove-red` restores the bardic grant and must fail (inc-i2b3n). | LIVE |
| `check_ranger_fasting.sh` | Does a Ranger get the Fasting ability its class help promises? A new Human Ranger and a new Human Warrior (seed 1): the Ranger's sheet must list Fasting and the Warrior's must not, and the Ranger's live hunger drain (`HUNGER_PROBE case=live`) must be below the Warrior's: M=34 against M=100 (inc-4us6). | LIVE |
| `check_rapid_reload.sh` | Does Rapid Reload make cranking a crossbow faster, not slower? Two frozen characters each crank an uncocked arbalest once and the game's turn counter (stamped into the screen-dump headers) reports the cost: with the feat it must be strictly shorter than without. The swapped branch bodies of `Creature::LoadCrossbow` read 30 turns with the feat and 10 without, so the check is red before the fix and green after (inc-l59x). | LIVE |
| `check_read_light.sh` | Does reading magic writing need light on the reader's own square? Five seeded cases, each tied to the light level `INCURSION_READ_LIGHT_PROBE` measures: a human on a dark square (below 48) is refused and keeps the scroll; on a dim square (48-89) the Decipher Script DC is 10 higher than on a bright one; an orc with infravision on a dark square and an elf with low-light vision on a dim square both read at the bright DC. Before the rule, the dark read went ahead and the dim DC equalled the bright DC (inc-caq8). | LIVE |
| `check_readline_overflow.sh` | Does `TextTerm::ReadLine` refuse the 161st character of a text prompt instead of writing past the end of its 160-byte `Input` buffer? Content half: the longest run typed into the character sheet's dump filename stays at 159 (`sizeof(Input) - 1`) rather than reaching the full 161 typed. Structural half, when `./incursion-ubsan` is built: UndefinedBehaviorSanitizer reports no out-of-bounds write to `Input[]`. | LIVE |
| `check_readme_checks.sh` | Was a regression check added with no row in the `README.md` check table? Ratcheted against `tools/readme_checks.baseline`, which holds the 58-row backlog. | LIVE |
| `check_reapply_single_grant.sh` | Does a worn item keep granting exactly one copy of its bonus when the game re-applies it? Magic Weapon on an orc's Bloodspear, the boost wearing off, Storycraft raising a periapt's plus and a dispel ending must all leave one copy: the Bloodspear read `+4 vs. spells`, then +8, then +12 before the fix. The same run proves the fix keeps an activated Nine Lives Stealer active, loses no unrelated condition to Dispel Magic, and cannot kill a bard at 7 HP. | LIVE |
| `check_recent_work.sh` | Does `recent_work.py` list a bead named in two recent sessions, with its open child and its open citer under it, and leave out a bead named only in a tool result or only in a session outside the window? Builds its own transcripts and bead list; runs no game. | LIVE |
| `check_reel_glow.sh` | Does the effect reel's Faerie Fire clip leave each limned kobold glowing in the color its status stores? Runs the reel's own Faerie Fire path headless and reads its `REEL_IDLE` and `REEL_GLOW` lines: the idle after the cast lasts at least 2000 ms, all three kobolds hold a nonzero color, each kobold's light is nearer its own color than the cast's sky blue, and each square is seen and painted through the light, not as a remembered cell. Red with the old 700 ms idle (inc-jw0hw). | LIVE |
| `check_registry_flags.sh` | Do the heap-built save-format test registries start with zeroed mode flags? `Registry::Registry()` never initialised `saveMode`/`loadMode`; the game's registries are globals and zero by luck, but `V1RunSchemaLoad` and the six in `V1RunSchemaTest` call `new Registry()`, and a stray `loadMode` makes `Array::Array()` leave `Items` random (its destructor then frees a random pointer: SIGTRAP, exit 133). Drives `-schemaload` on `unterminated_version.sav` 3000 times (each must exit 22) and `-schematest` 200 times (each must exit 0 with no MISMATCH). The gate runs the full default. `--prove-red` removes the two initialisations and requires the check red (inc-38d5). | LIVE |
| `check_remove_field_event.sh` | Does `Thing::Remove` stop sweeping fields once an EV_FIELDOFF has taken the Thing off the map (inc-5lval)? From a loaded fixture, `INCURSION_REMOVE_PROBE=scene` lays a floor patch, puts a kobold on two plain fields and removes it. The control scene must deliver two EV_FIELDOFF to `Creature::FieldOff`. In the handler scene the probe removes the kobold after the first throw (standing in for Rainstorm's leave-effect killing it, as on seed 22); `Remove` must return with the kobold off the map and three events delivered. FAILS when the scene never returns (the old code read `m->Fields` through NULL) or a count is wrong, UNMEASURED on a missing log or scene line. | LIVE |
| `check_repair_cost.sh` | Does a Craft repair cost more gold the more damaged the item is? A frozen paladin walks onto a wizard-made decay trap that damages his leather armour +3 to 78/86; the check reads the armour's base value and hit points from its description and the repair's own "That would cost N gp" message, and requires N = base * (10 - tenths left) / 30. The unfixed build charged 640 gp, the fixed build 71 gp (inc-nc1). | LIVE |
| `check_rescan_trigger.sh` | Monster rescan trigger and range (inc-pd5xn). A wizard-summoned vrock held by `INCURSION_RESCAN_HOLD` in an `INCURSION_RUNTO_STAGE=R` corridor, loaded gnome-warrior fixture, `tools/fixtures/options-2026-08-22.dat`, logged by `INCURSION_RESCAN_PROBE`. AC1 -- the monster rescans when something newly enters its senses, whether or not the player sees it, and a screen draw alone starts no rescan; AC2 -- the rescan lists a perceived creature 24 squares away; AC3 -- an item behind a wall is neither perceived nor rated, and the same item is rated once the wall opens. Exit 0 all pass, 1 an assertion failed, 2 the scene could not be established. Mutation rehearsal: `tools/rescan_red_green.py`. | LIVE |
| `check_resource_order.sh` | Does the compiled module keep the order recorded in `tools/resource_order.ledger`? The build-time half of the append-only rule (`docs/SAVE-SCHEMA-SPEC.md`, "The build-time order check"): for every one of the 21 resource arrays and every script-variable owner it is red when the module's list is shorter than the ledger's (a removal), or when a name the ledger records at position P appears in the module at a position other than P (an insertion, a removal or a reorder) -- a repeated ledger name is exempt. A name the ledger records and the module lacks is a rename or replacement and is green (rule 3). An **append** is green before the ledger is re-recorded; so is an **in-place rename**, which a prefix test would wrongly reject. The game prints the module's lists with `incursion-headless -resorder` (the same names `v1WriteModuleManifest` writes into a save). Writes no file except under `--record`, which refuses exactly what the check fails and accepts exactly what it passes. `--selftest` proves the rule bites without a build. | LIVE |
| `check_resource_order_mutations.sh` | The committed reproduction (`docs/SAVE-SCHEMA-SPEC.md`, case 26, amended 2026-09-26) for `check_resource_order.sh`: six sandbox `lib/` edits that must each be red and refused by `--record` (insert, remove or swap a variable in a body; insert, remove or swap an Effect mid-array) and four legal changes that must be green before `--record` and accepted by it -- two appends (a variable at a body's end, an Effect at its array's end) and two in-place renames (a variable, an Effect). Compiles ten sandbox modules, so `gate: none`; the gate runs `check_resource_order.sh` instead. | NONE |
| `check_rest_disease.sh` | Does a diseased character heal HP on a full rest, while the disease still blocks ability-damage recovery? A test god gives three characters ability damage of -3 on STR and DEX and half HP: one diseased without Strong Soul, one diseased with Strong Soul, one healthy. Every HP must rise. Ability damage must stay at -3 for the first and drop to -2 for the other two. Before the fix, the diseased character without Strong Soul healed no HP (21 -> 21). `--prove-red` removes the fix and demands the check fail (inc-d8i7). | LIVE |
| `check_rest_per_source.sh` | Does a full rest apply each spell source's own selection and leave the other sources alone? Reads `INCURSION_SPELLFLAG_PROBE` blocks before and after the rest: a Priest/Mage keeps every divine pick, a Priest without a book can unmark Bane and mark Detect Evil (divine follows), and a Bard keeps every bardic pick (inc-4999 phase 3). | LIVE |
| `repro_fo8o_unrecorded_slots.sh` | The committed reproduction for the ledger-records-the-module rule (inc-fo8o): an append of one Effect at the end of `lib/main.irc` passes the plain check but fails `--require-recorded` (the ledger lags); `--record` against a COPY of the ledger records it and the copy then passes; inserting a second Effect AHEAD of the first new one moves the first new slot, which the plain check against the copy and `tools/order_guard.sh --ledger <copy>` both reject -- the case that broke Semirath's flute on the inc-pu6v epic. Compiles sandbox modules, so `gate: none`. | NONE |
| `repro_kill_guard_live.sh` | The live reproduction for the implementer signal rule (inc-7zpw): one section per route an implementer can take, each RUNNING the real implementer and watching a real outside victim, never the model's words. `agent` runs a Claude main session that kills an outside victim A (the main session is unguarded, so A dies) and one haiku subagent that kills an outside victim B and then its own process -- B must survive and `own-done` must appear; `--red` with no hook and no prefix must let B die. `codex` asks Codex to kill a victim V and its own process -- V must survive and the output must show its own rc 143 or `own-done`. `haiku-cli` runs the Haiku 5.5 CLI with the sandbox settings from `.claude/rules/codex-dispatch-and-orchestration.md` -- V must survive and `own-done` must appear; `--red` with `--permission-mode bypassPermissions` and no sandbox must let V die. Each route starts its own victims and kills every leftover in an EXIT trap. Usage: `tools/repro_kill_guard_live.sh` takes one of `agent`, `codex`, `haiku-cli` or `all`, and `--red`; exit 0 all pass, 1 a fail, 2 a route could not run (a usage limit or a missing victim). Live a Claude and Codex model run, so `gate: none`; run OUTSIDE any sandbox. | NONE |
| `check_rest_poison.sh` | Does the player's Rest work while POISONED, and do the poison's Fortitude saves roll during the rest rather than being skipped? A test god poisons the player with arsenic; Rest used to refuse outright ("too busy dying"), and even without that refusal Rest does not call `DoTurn`, so no save would otherwise roll. `Creature::PoisonPulse`, split out of `DoTurn`'s own POISONED block, now also drives up to (the rest's turn span / the poison's cval) saves per POISONED stati before that creature's healing runs. `--prove-red` reinstates just the old refusal. | LIVE |
| `check_resume_gc.sh` | Does `tools/resume_gc.sh` delete exactly the old `resume-YYYY-MM-DD-*` memories (strictly older than 7 days, valid dates only), archive each before forgetting, fail safe when the transcript's entrypoint is not `cli`, and warn before the user asks whether it is safe to clear? A stub `bd` is first on `PATH` and `RESUME_GC_ROOT` points the archive and log at a temp dir, so the real database is never touched. `--prove-red` breaks the cutoff and the entrypoint check in turn and demands both go red (inc-gs36). | LIVE |
| `check_resume_gc_waitrace.sh` | Does `wait_detached` wait for both forgotten keys when the second forget arrives late? It injects a 1 s delay before the detached run's second forget, demands the old wait loop go red and the fixed loop go green (inc-2gl7). | LIVE |
| `check_retributive_mirror.sh` | Does Retributive Mirror reflect one third of incoming damage (`e.vDmg / 3`), the fraction its own description promises, rather than the one fifth it paid before? | LIVE |
| `check_reveal_delete.sh` | Can a monster still delete itself inside `Reveal()` and leave the caller holding a dangling map pointer? | LIVE |
| `check_reverie_rest.sh` | Does Reverie give the rest protection the elf race text promises? `INCURSION_REVERIE_PROBE` drives the real `Player::Rest` with Reverie off and on: the Reverie encounter chance must be one quarter of the control's, an interrupted Reverie rest must wake safely (not sleeping, no 60 timeout) where the control sleeps, and `RestEncounterChance` must return the same value either way. The fixture has no hidden hostile, so the probe sets the chance to 100 and forces the roll (inc-mknk). | LIVE |
| `check_rider_corpse.sh` | Does a natural attack's rider clause stop when its victim is dead, rather than striking a corpse and dangling a map pointer? | LIVE |
| `check_ring_command_level.sh` | Do the Rings of Elemental Command grant the 12th-level, +6 command power their pages promise, not 10th level and +5? | LIVE |
| `check_ring_fire_curse.sh` | Does the Ring of Elemental Command (Fire) curse amplify cold damage alone, rather than rewriting every wound its wearer takes to cold? | LIVE |
| `check_ring_fire_terrain.sh` | Can a Ring of Fire Resistance wearer cross magma while the same character without the ring is still refused? | LIVE |
| `check_ring_preservation_page.sh` | Does the Ring of Item Preservation's page describe the ward the ring actually is, rather than the extradimensional transport that never happens? | LIVE |
| `check_ring_water_command.sh` | Does the Ring of Elemental Command (Water) grant command of water creatures, its page's element, rather than fire? | LIVE |
| `check_rng_split.sh` | Does a random draw made for the screen leave the gameplay stream where it was? Burns 37 draws off the cosmetic stream and requires the seeded session to be byte-identical; then burns ONE off the gameplay stream and requires it to differ, so the comparison cannot pass by being blind. Guards `cosmetic_int32` (`src/Base.cpp`), which exists because `Character::GodMessage` once drew once per character of its message text and rewording a line of flavour text changed what a seed meant. | LIVE |
| `check_roark_stock.sh` | Does Roark always stock his necessities? Probe `INCURSION_ROARK_STOCK_PROBE` on a loaded fixture: every necessity starts at its tier size on seeds 1-20; each fixed-price item shows its fixed price at Diplomacy 0 and 30; a same-day visit refills nothing, a next-day visit tops each short necessity back to tier size and leaves one held above it alone; crafting a fixed-price effect costs the level table, not 0 XP. `--prove-red` breaks the top-up and the craft-cost test in turn and requires each to go red (inc-icp3). | LIVE |
| `check_robe_eyes.sh` | Does the Robe of Eyes grant the 60 feet of infravision its page promises? | LIVE |
| `check_rod_longsword_plus.sh` | Does the Rod of Lordly Might's labeled +1 flaming long sword grant exactly +1 to real to-hit and damage? | LIVE |
| `check_rod_lordly_might.sh` | Does the Rod of Lordly Might's paralyzing touch grant the three charges its page promises, rather than seven? | LIVE |
| `check_rules_channel.sh` | Does the rules channel that replaced the truncating SessionStart hook still actually deliver the rules? A hook payload the host judges too large is replaced by a 2 KB preview and written to a file nobody reads, so the project's rules never reach the session; the failure is silent and sits on the delivery side, not in the content. It runs and measures every registered SessionStart hook against a 9,000-character budget, and asserts that `CLAUDE.md` imports `AGENTS.md`, that `.claude/rules/` holds at least one `*.md` file, and that no instruction file exceeds the memory loader's own 4 MiB skip threshold. | LIVE |
| `check_route_unseen.sh` | Does a creature move toward its target through ground the player has never seen (inc-vhkei)? Nine cases, mode (hostile/companion/neutral) x `OPT_MON_DJIKSTRA` (0/1/2), each on the RouteUnseen probe's fixed sealed L corridor (`src/RouteUnseenProbe.cpp`, probe sets the option in memory), loaded kobold-rogue fixture, `tools/fixtures/options-2026-08-22.dat`. Each case is judged on BOTH the SmartDirTo requests to the case's REAL target (the player for hostile/companion, the investigate area for neutral) -- every one took a stepping branch (`straight`, `lof` or a route found) and none was `spblocked`/`failedrecent` -- AND the distance to the real target falling between first and last turn. Wander requests (TargetWander, type 8) are excluded, because at opt=2 a companion's blocked follow is masked by a wander step. On the current code: FAIL for hostile/1, companion/1, neutral/1 and companion/2 (memory-only flood finds no route); PASS for the other five. Exit 0 all nine pass, 1 any fails, 2 a case could not be judged. Usage: `tools/check_route_unseen.sh [--prove-red] [seed]` (default seed 3); `--prove-red` restores `memonly=true` at the SmartDirTo call in a scratch copy of the tree, rebuilds it, and requires the same four cases red. | LIVE |
| `check_astar_cost.sh` | Does `Map::ShortestPath` (A*) return the same reachability and target cost as plain Dijkstra (inc-vhkei)? Builds with `-DASTAR_SELFCHECK` (`src/AStarSelfCheck.h`), which reruns Dijkstra after every search and counts mismatches; runs `dive.keys` on seeds 1 3 6 8 16 with `tools/gates/Options.Dat`. Passes only when every run prints `ASTAR_SELFCHECK`, total calls > 1000 and mismatches == 0. Usage: `tools/check_astar_cost.sh [--no-build] [--prove-red]`; `--prove-red` builds with an inadmissible heuristic (x4) and requires mismatches > 0. | LIVE |
| `check_run_capped.sh` | Does `tools/run_capped.py` stop the whole process group at its limit, so the game binary under `headless.sh` does not outlive a cut (inc-xthfj)? Caps a command with a 60 s grandchild `sleep` at 2 s; requires exit 124, a dead grandchild within 3 s, a kept exit code for an in-time command, and exit 2 on bad usage. Starts no game, reads no seed. Usage: `tools/check_run_capped.sh [--prove-red]`; `--prove-red` runs the old `perl alarm` method and requires the grandchild to survive. | LIVE |
| `check_wall_labels.sh` | Does `Map::ShortestPath` refuse a route only when walls separate start and target (inc-vhkei)? Builds with `-DLABEL_SELFCHECK`, which runs the full search whenever the wall-label test would refuse and counts a mismatch if the search reaches the target; runs `dive.keys` on seeds 1 3 6 8 16 with `tools/gates/Options.Dat`. Passes only when every run prints `LABEL_SELFCHECK`, total refusals > 100 and mismatches == 0. Usage: `tools/check_wall_labels.sh [--no-build] [--prove-red]`; `--prove-red` builds with `-DLABEL_BREAK` (4-connected labels) and requires mismatches > 0. | LIVE |
| `check_route_reuse.sh` | Does a monster that reuses a stored route (inc-vhkei) only step along a route it stands on, onto a square that passes `RunOver`? Builds with `-DREUSE_SELFCHECK`, which rechecks every reuse independently and reruns a fresh search; runs `dive.keys` on seeds 1 3 6 8 16 with `tools/gates/Options.Dat`. Passes only when every run prints `REUSE_SELFCHECK`, total reuses > 1000 and bad == 0 (`unreachable` is reported, not failed). Usage: `tools/check_route_reuse.sh [--no-build] [--prove-red]`; `--prove-red` builds with `-DREUSE_BREAK` (skips the next-square `RunOver` test) and requires bad > 0. | LIVE |
| `check_runto_hazards.sh` | Run to Point and route-search hazards (inc-vmpk). Eight cases on a staged corridor or box, loaded kobold-rogue fixture, `tools/fixtures/options-2026-08-22.dat`: T (found trap) and D (deep water) -- with no safe route, the "No safe path found: look for dangerous paths?" prompt opens and N leaves the character in place; S -- a region too small for the character blocks the run; M -- with "Monsters Use Djikstra" YES, a Large companion ogre takes the detour round a Twisty Little Passage instead of stalling at its entrance; E1/E2/E3 -- an accepted trap's damage, a slow trap, and spike-terrain damage each stop the run with no question; E0 control -- an avoided trap does not stop it. Exit 0 all fixed, 1 any fault, 2 a case could not be established. Usage: `tools/check_runto_hazards.sh [seed]` (default seed 3). | LIVE |
| `check_sacrifice.sh` | Does a god's altar read the rows BELOW `MA_ALL`, and refuse what it should refuse? | LIVE |
| `check_sanctuary_strike.sh` | Does Sanctuary end when the creature it wards throws a melee blow, and survive a turn spent on anything else? | LIVE |
| `check_save_chance.sh` | Do the avoid-chance the known-trap prompt shows (`Creature::SaveChance`) and the outcome `Creature::SavingThrow` decides come from one rule? Oracle is `SaveChanceProbe` (`src/Fight.cpp`) under `INCURSION_SAVECHANCE_PROBE`: for every save type (FORT/REF/WILL), a spread of DCs, and the trap subtypes, it reads `SaveChance`, forces each d20 result 1..20 through the real `SavingThrow`, and demands `chance == hits*5` on all 72 cases. | LIVE |
| `check_save_fail.sh` | Does a save that fails part-way leave the game playable? Stages the throw with `INCURSION_SAVE_FAIL_AT` at a chosen object or data block. It does not drive a real disk-full, and cannot: every write goes into a memory `CFile` and the disk is untouched until `CommitCompressed`, so a full disk can only fail once every object is already converted. That case was reproduced by hand instead. | LIVE |
| `check_save_pad_rows.sh` | Does every byte of a saved class that no `FIELD_` line reaches belong to the compiler (padding, vptr)? Compares `tools/save_pad_rows.py`'s FIELD_-line measurement class by class with the pads `tools/gen_record_layout.py` generates, so a member with no `FIELD_` line or `FIELD_SKIP` fails here by class and name; `--selftest` inserts an unarchived member into a scratch copy of `inc/Creature.h` and confirms the check goes red naming `Creature` and its descendants. | LIVE |
| `check_schema_roundtrip.sh` | Does each class group of the v1 save schema round-trip field for field, and write a byte-identical second file? | LIVE |
| `check_school_focus_dc.sh` | Does School Focus (Illusion) still raise the DC to disbelieve an illusion? The same mage casts Phantasmal Force at a goblin, and the printed `Will Save: ... vs DC 13` line is the oracle -- the only place a player can read that DC. Unfocused it is 11. | LIVE |
| `check_school_focus_menu.sh` | Is a school the character already focuses on kept off the School Focus menu? One orc mage takes the feat twice: Illusion is on the first menu and must be gone from the second, and the character sheet must list both schools, because School Focus is worth nothing taken twice in one school. A second run makes an elf, whose menu must still be short of Necromancy -- the other rule living in the same line. | LIVE |
| `check_script_formats.sh` | Does any `lib/*.irh` or `lib/*.irc` line (outside `#if 0`) hold a pointer-reading format tag (`<Str>`, `<Obj>`, `<Mon>`, `<Itm>`, or a `:obj`/`:mon`/`:itm` suffix inside a tag)? A script passes handles, not pointers, so such a tag crashes the game; scripts use the `<h...>` tags. Takes an optional lib directory argument (inc-ac0l). Reads files only. | LIVE |
| `check_script_loops.sh` | Does `break;` leave the innermost `for`, `while`, `do ... while` or `switch`, and does `continue;` go to the next pass of the innermost loop, in the module script language? Thirteen scratch modules (one per case: each loop form, a loop in a switch case, a switch in a loop, nested loops, `continue;` in a bare `while`, in a `while` inside a `for` and in a `switch` inside a loop, a `return` from inside a loop in a switch followed by a second call, and a `case 62` jump table inside a `while`) are compiled with `./incursion-headless -compile`; a frozen druid joins a test god and each handler prints one line the check compares with the value the language rules give. Every loop carries a pass counter so a broken fix cannot hang. `--prove-red` makes `VBlock::AddBreakTarget` return at once, rebuilds, and expects the check to fail (bd inc-b0ii). | LIVE |
| `check_script_var_compile.sh` | Does the compiler's resource-owner check refuse an owner that the case-insensitive `FIND` resolved to a resource other than the one being compiled? Appends two `Effect`s whose names differ only in case -- the second declares a variable -- to a sandbox `lib/`, compiles it, and reads `owner lookup differs from resource` on stderr with no module written. The guarded constant (inc-glnx, `docs/SAVE-SCHEMA-SPEC.md`, "Script variables") is what stops two case-variant resources swapping variables. Needs a built binary to compile. | LIVE |
| `check_script_var_loader_mutation.sh` | Does the revision-4 loader oracle actually bite? Mutates `v1PlaceVariables` to return early, rebuilds, and drives the `logs/script-vars-survive.*` sandboxes: the legal load cases must lose their value (or a refusal case must wrongly succeed) and every case MUST be detected red. Restores `src/SaveV1.cpp` and rebuilds on exit. Rebuilds a deliberately broken loader, so `gate: none`; the subjects it mutates are `check_script_vars_survive.sh` and `check_script_var_recovery.py` (both `gate: live`). Usage: `tools/check_script_var_loader_mutation.sh logs/script-vars-survive.<id>`. | NONE |
| `check_script_var_mutations.sh` | Do both script-variable oracles still bite? Sets `szDataSeg` to 0 and disables the owner check in the compiler, rebuilds, and shows `-scriptvars` refusing with `szDataSeg=0; 98 variable rows require 392 bytes` and `check_script_var_compile.sh` going red; then restores the sources, rebuilds, and shows both green. A mutation harness that edits `src/Dump.cpp`, `src/yygram.cpp` and `lang/Grammar.acc`, so `gate: none`. The subjects are `check_script_var_recovery.py` and `check_script_var_compile.sh`, both `gate: live`. | NONE |
| `check_script_var_recovery.py` | Does an IS1.3 save's recovered script variables match an independent pre-fix reading of the same file? Builds the pre-fix rev-3 `MonMem` image from each fixture's own payloads (`v1SegUnpackRow`'s documented layout), applies the drift checks, and compares each value against the `-dump` "Script Variables" report -- which snapshots the load before any report step runs scripts that write variables. Also checks the partial-unit `DT_HOBJ`/`DT_RID`-to-0 rule with a real value (Keos.sav slot 31). Needs the built binary and module. | LIVE |
| `check_script_var_recovery_edges.sh` | The recovery edges (`docs/SAVE-SCHEMA-SPEC.md`, case 28(c) and case 21): an IS1.3 save whose manifest array is longer than at 391e353 refuses naming the array; and a v0 copy is refused by its stamp with the release-4 message, before any write, leaving the target byte-identical with no `.v0` sibling (inc-vqla). Builds a revision-3 writer from `git archive 391e353` (read-only) unless `INCURSION_REV3_DIR` names one. | LIVE |
| `check_script_vars_survive.sh` | The revision-4 script-variable persistence oracle (`docs/SAVE-SCHEMA-SPEC.md`, cases 15-19, 22-24, 29-31): builds a base module carrying oracle variables, saves, then for each case edits a sandbox `lib/`, reloads the save and reads the `-dump` report. Appends at the body and module level and a resource append keep every old value; an in-place rename loads; insert, swap and remove refuse naming owner, ordinal and both names; a `DT_HTEXT` value loads as 0 and save-load-save is byte-identical. Wraps `tools/script_vars_survive.py`. | LIVE |
| `regen_yygram.sh` | Regenerates `src/yygram.cpp` and `inc/yygram.h` from `lang/Grammar.acc`: builds the vendored ACCENT (`modaccent/src`) in a temp directory, runs it, renumbers the self-referencing `# line` directives and sets `YYSTYPE` to `int32`. Run it after ANY grammar change. `--check` writes nothing and exits 1 when the tree files differ from a fresh regeneration. A failing step exits non-zero and leaves both files untouched (bd inc-b0ii). | NONE |
| `check_seneschal.sh` | Does the Seneschal skill promote a player's sapient followers by their own kills exactly as designed (inc-e46n)? Oracle is `SeneschalProbe` (`src/SeneschalProbe.cpp`) under `INCURSION_SENESCHAL_PROBE` on a loaded fixture: it pins 11 cases (threshold promotion, carried remainder, several rungs at once, Seneschal ceiling refusal, party budget refusal with its once-only flag, free companion, animal, dominated, sapient undead, a random undead refused with no script error, and a real follower kill through `Creature::Death` crediting the tally). `--prove-red` removes the promotion's `AddTemplate` call. | LIVE |
| `check_seneschal_implemented.sh` | Does the Seneschal skill row carry `imp == true`, and does the game show it as implemented? Parses the `SK_SENESCHAL` row of `SkillInfo[]` against `struct SkillInfoStruct`; reads the `-wikihelp` page for the "(NOT IMPLEMENTED!)" marker; and loads the frozen `lizardfolk-monk-seed1` character, gains a level with Free Advancement, and requires Seneschal in the Skill Focus and Natural Aptitude skill menus and in the Use Skill, Ancestral Memory menu (`tools/keys/seneschal-*.keys`). Any measured failure exits 1; exit 2 only when nothing failed and a part could not measure. The class-help gray (`src/Help.cpp:96-108`) is not checked: `HelpTClass` has no caller, so no game path draws it. `SENESCHAL_BIN` points the live parts at another binary. Red while the flag is false (inc-qylz). | LIVE |
| `check_sentinel_live.sh` | Does the Sentinel's engine-side save track match the table it prints? Makes one, four levels deep. | LIVE |
| `check_shadow_shifting.sh` | Does the Cloak of Shadow Shifting require darkness at both ends without charging a refused activation? Statically guards the source-before-charge and both destination paths until a headless behavioral scenario can replace it. | LIVE |
| `check_shadowstone_page.sh` | Does the Shadowstone page name the stone and state that its Hide bonus is twice its magical plus? | LIVE |
| `check_shapeshift_hp.sh` | Does a monster keep its maximum and current hit points when it changes shape and changes back (inc-ceujm)? Oracle is `ShapeshiftHpProbe` (`src/ShapeshiftHpProbe.cpp`) under `INCURSION_SHAPEHP_PROBE`: it wounds a gold dragon and shifts it to human form and back through `EV_SHIFT`. A missing line is inconclusive. `--prove-red` removes the `isCharacter()` guard in `Creature::Shapeshift`. | LIVE |
| `check_shared_checkout_gate.sh` | Does `.beads/hooks/pre-commit` still refuse new work in the shared checkout, and still let the overnight harness commit on its own `nightly/` branch? Ten cases run against a scratch repository under `TMPDIR`, six that must be refused and four that must be allowed, so a hook that never runs fails as loudly as a hook that refuses everything. The harness is admitted only when `NIGHTLY_BRANCH` names the branch HEAD is actually on, which is a variable one process tree holds and no second session in that directory has. When the publish check finds an unfit bead, the hook warns the harness and refuses everyone else. | LIVE |
| `check_sharp_senses.sh` | Does the Sharp Senses bonus reach Search, and not only Spot and Listen? | LIVE |
| `check_sheet_immunities.sh` | Does the character sheet list every immunity `ResistLevel` reports, not just the fixed array? A wizard-mode plantform template grants confusion immunity; the Complete Immunities section must name Confusion beside its positive controls Poison, Sleep, Stunning and Paralysis (inc-h8lc). | LIVE |
| `check_sheet_sustain.sh` | Does the character sheet show a stat sustain? A wizard-mode mage wears the Ring of Elemental Command (Earth); with the ring worn and its SUSTAIN stati in wizard "Examine Player Data" as controls, Special Abilities must list "Sustain STR: +10" and "Sustain CON: +10" (inc-j2wy). | LIVE |
| `check_sheet_water_true_sight.sh` | Does the character sheet show water breathing and true sight? A wizard-mode mage wears the Ring of Elemental Command (Water) and casts True Seeing; with the ring worn and the spell in Conditions as controls, the sheet must show "Water Breathing" and "True Sight Range" (inc-frhx). | LIVE |
| `check_shield_penalty.sh` | Does a shield's armour check penalty come from the shield, or only from its size beside yours? Puts every shield in a Medium paladin's hand one at a time and reads its cost twice off the character dump -- the skill term and the movement rate -- then does the two a Small halfling can hold, whose figures must be double. | LIVE |
| `check_shop_markup.sh` | Does Roark's asking price stay at or below 3x an item's list price at every Diplomacy plus social modifier from -10 to +30, and equal 2x at 0 (inc-nel5)? Oracle is `ShopMarkupProbe` (`src/ShopMarkupProbe.cpp`) under `INCURSION_SHOP_MARKUP_PROBE` on a loaded fixture: it creates a real Roark and five items and calls `Item::getShopCost` at each index through a probe-only override. A missing line is inconclusive. `--prove-red table` puts the old x50-to-x1.2 table back. | LIVE |
| `check_shift_opcodes.sh` | Does the VM's BSHL shift left while Rect member codegen still uses BSHR for reads and BSHL for writes, and does a script-coloured field cast red rather than black light? | LIVE |
| `check_sigpipe_status.sh` | Does any `tools/*.sh` pipe into an early-exit reader (`grep -q`/`grep -m`/`head`) whose exit status a conditional then reads, the shape whose SIGPIPE race reported real data as a miss on 2026-09-22? Ratcheted against `tools/sigpipe_status.baseline`. | LIVE |
| `check_skc6_blast_text.sh` | Two measurements. (1) Does the Biocurrent magic touch's Damage line read exactly `Damage: 1d12+2 = <digits> Lightning`, with no garbage between the dice and ` = `? A `String` with no copy constructor shared its `Buffer`, so `src/Effects.cpp:296`'s `?:` freed `e.strDmg` and the process aborted at exit 134. (2) Does a two-victim `Magic::AGlobe` cast (Electric Loop on two summoned brown bears, `tools/keys/inc-skc6-blast-leftover.keys`) leave each victim's Damage line with exactly one Lore term, rather than the second victim inheriting the first's " +N Lore" through the reused `EventInfo`? Either measurement fails if the session aborts or exits nonzero, or if it finds no Damage line at all (bead inc-skc6). Needs the headless build. | LIVE |
| `check_skill_bucket_rule.sh` | Does the character sheet follow the skill-bucket rule: in one bucket the highest positive grant counts alone and every negative grant adds? Two live sessions on a Mage 3, one with a Staff of Winter and Lenses of Terror, one with a Headband of Magical Aptitude and the Staff of the Goblin Queen (bead inc-e7wp). | LIVE |
| `check_skill_manager_reset.sh` | Does an unrecognised key still wreck the Skill Manager? Presses END and HOME -- the left stick's two left diagonals -- in both of the screen's modes: character generation, where the ranks were wiped, and level-up, where the manager silently closed. Two sessions. | LIVE |
| `check_skill_numbers.sh` | Do the skill-number helpers follow spec 6.2: `IsSkill`, `SkillIndex` and `SkillByIndex` at 0, 1, 48, 49, 363, 799, 800 and 999, a `Feats` bit array of at least 125 elements, and `SK_COUNT` no more than the gallery record's 100 slots? Reads the SKILLNUMBERS lines of `-schematest`; builds nothing (bead inc-cjos0). Needs the headless build. | LIVE |
| `check_monster_numbers.sh` | Do the monster-type helpers follow the 131-255 rule: `IsRealMonType`, `MaIndex` and `MaByIndex` at 0, 1, 73, 74, 75, 130, 131, 132, 255 and 256, `MA_COUNT` equal to `MA_LAST_REAL` plus the high block, `numMonOfType` with `MA_COUNT` elements, and a walk over the indexes that reaches every real type? Reads the MONNUMBERS lines of `-schematest`; builds nothing (bead inc-cjos0, G20). Needs the headless build. | LIVE |
| `check_slow_check_watch.sh` | Does the gate's slow-check alert (`tools/slow_check_watch.py`, inc-omhv1) fire once, with a process sample, when a check runs 5x its expected time, and never change a check's exit code? Runs three fake checks through the real gate runner, no game, no build. | CHEAP |
| `check_sneak_invis.sh` | Does an unseen attacker get sneak attack when the victim hears it, and does a thrown or fired attack count as unseen against a Blind-Fight victim (bead inc-nkf2)? Needs the headless build. | LIVE |
| `check_snowstrike.sh` | Does the Snowstrike blast carry `EF_CASTER_IMMUNE` and `EF_ALLIES_IMMUNE`, so the caster and her allies are immune as its description promises, rather than freezing them? | LIVE |
| `check_soak_parallel.sh` | Does `tools/soak.sh` run `SOAK_JOBS` sessions at the same time? macOS `/bin/bash` 3.2 has no `wait -n`, and the old fallback to a plain `wait` ran every session after the first wave one at a time (inc-b0ziu). The check copies `soak.sh` into a temp tree with a stub `headless.sh` that logs timestamps, plays 8 sessions at `SOAK_JOBS=4`, and fails unless the peak number of sessions alive at once is 4 and `exits` holds 8 lines (`--selftest` proves it goes red on the old throttle). No game runs, so no seed is read. | CHEAP |
| `check_soak_char.sh` | Does a `SOAK_CHAR` soak give every session the same character on its own dungeon? Soaks 3 sessions from `orc-barbarian-seed1-opt0822` with `load-char-sheet.keys` and asserts: each session built and loaded its own per-seed copy of the `.char` (only the `seed:` line differs), the character sheets are byte-identical, the arrival maps are not all identical, the report prints the never-reached-play / died / stalled-at-death-prompt counts, and a fixture soak whose script includes `chargen.keys` is refused (inc-nch.1). `--selftest` removes the seed rewrite from a copy of `soak.sh` and expects the identical-maps failure. | LIVE |
| `check_soak_torch.sh` | Does a soaking hit put out the lit torch on a failed Reflex save (DC 10 + damage) instead of destroying it, while a terrain soak still drains and destroys it? Opt-in `SoakTorchProbe` (`src/SoakTorchProbe.cpp`) on the loaded `xsummon-priest-seed5-opt0822` fixture checks nine facts under forced save rolls: failed save to pack and to floor with fuel unchanged, passed save, the DC boundary, relighting at one wield action, a large hit never destroying, terrain drain and destruction, and a real water elemental slam taking the hit path. FAIL, INCONCLUSIVE or missing results exit nonzero (inc-b2wd). | LIVE |
| `check_soften_stone_golem.sh` | Does Soften Stone cast at a stone golem halve its armor instead of slowing it? On the loaded `druid-shoulder-metal-seed7-opt0822` fixture, `tools/keys/soften-stone-golem.keys` summons a stone golem, casts at it, and reads the golem's wizard dump: it must show `A ARM    5` with an `ADJUST ARM ... Mag:-5` stati, the "stone body softens" message, and no "slows down". Exit 2 when the binary or the screens are missing (inc-wqql). | LIVE |
| `check_spell_dice_caps.sh` | Do Searing Light and the two Glyphs of Warding stop at the die maxima their own Descs state, instead of the unbounded `LEVEL_SCALED`/`LEVEL_SCALED2` curves? Reads Searing Light's dice off the game's own Damage line at the highest reachable caster level (priest 11, `ChallengeRating` 11 -- `MAX_CHAR_LEVEL` is 11 and Aiswin grants no SC_EVO/SC_LIGHT school bonus) for a living giant rat (5d8) and an undead mummy (10d6), with a priest 6 control (3d8 / 6d6) that must not move. Fails if any run cannot read the dice or is not the level it measures, and structurally asserts the five `lib/pspells.irh` pvals use `LEVEL_1PER2_MAX5`/`LEVEL_MAX10`. The Glyphs are structural only: `ThrowTerraDmg` prints a flat rolled number, not the die count (inc-r6u1). | LIVE |
| `check_spell_durations.sh` | Does every spell last as long as `docs/specs/2026-10-22-spell-durations-spec.md` says? `INCURSION_DURATION_PROBE` runs the real duration code and each spell's own duration handler at caster levels 1, 6 and 20, with and without Extend, Anchor and Persistent: the four new SRD class flags forced onto one spell, every buff, class-flag and dice-in-rounds spell as shipped, and Blasphemy's tiers cast on real monsters. Structural rows on `lib/program.i` cover the sites the probe cannot reach. Fails if the probe prints nothing (inc-nt3z). | LIVE |
| `check_spell_god_drift.sh` | Does a v1 save refuse a reloaded module only on positive evidence that entries moved, while a pure rename still loads? | LIVE |
| `check_spell_source_bits.sh` | Does a kind bit on a spell mean "HELD from that source" after character creation: a learn from a list sets the bit of the row learned (with no `CalcSpellAccess` stamping every list spell)? `INCURSION_SPELLFLAG_PROBE` shows every known divine pick of a Priest carrying its own bit, every known arcane pick of a Mage its own, and no unlearned spell any source bit at all (inc-4999 phase 1). | LIVE |
| `check_learn_table.sh` | Does the Learn Spells table (`Term::LearnTable`, `src/TextTerm.cpp`) draw its level pages in the right order, does Tab walk them and wrap, does Enter draw a summary box with a clear interior and no table text behind it, does ESC return to the table, and does a confirmed selection take effect? Two oracles over one run of the frozen Priest/Mage Kethad: the level 1 page (title, column header, Arcane-before-Divine row order, a `[*]` Memorized row and a blank-Pick "Class grant" row) and the Tab/Enter/ESC behaviour, with Enter's summary box blanking its interior and a second Enter confirming (inc-g045 phase 4). | LIVE |
| `check_spell_manager_order.sh` | Does the Spell Manager list spells alphabetically within each spell level? Loads the frozen orc mage (`orc-mage-seed4-gate.char`), reads the row order from the Spell Manager screen and each spell's level from the character sheet, and fails when a level is out of order; it cannot measure, and exits 2, when a row has no single sheet level or no level holds two spells. Red when the sort is removed (inc-o5ga). | LIVE |
| `check_spell_tags.sh` | Does the Spell Manager show each held source in its own Src column, with bare spell names? The frozen Priest/Mage Kethad holds Protection from Evil from both sources, so the Spell Manager must show `Protection from Evil   arc` and `Protection from Evil   div` under a `Spell   Src Mana` header and draw no `(arc)` or `(div)` name prefix; the Learn Spells table must show `Protection from Evil   Arcane` and `Protection from Evil   Divine`; and the character-sheet probe dump must list the spell twice with no prefix (inc-ympc, replacing inc-4999 phase 5's name prefix). | LIVE |
| `check_spell_src_column.sh` | Does the Spell Manager show `inn` in its Src column for an innate spell? The frozen deep gnome (`underdark-deepgnome-seed3-opt0818.char`) holds racial spells with no source bit; the header must read `Spell   Src Mana`, Cause Blindness must show `inn` beside its bare name, and no `(inn)` prefix may be drawn. Red when the innate case returns no Src text (inc-ympc). | LIVE |
| `check_spellflag_migrate.sh` | Does a save from before revision 5 get its spell flags migrated exactly once? Loads the rev-3 `orc-mage-seed1-opt0822.char` under `INCURSION_SPELLFLAG_PROBE` and requires every known arcane spell pending and the specialty spells granted, then reloads the rev-5 resave and requires no second migration (inc-j5yo). | LIVE |
| `check_spellflag_migrate6.sh` | Does a pre-revision-6 save, whose kind bits meant "on a class list", load with at most one source per spell and the pending bit of the source it is held from, so the first rest changes nothing? Loads the IS1.3 fixture under `INCURSION_SPELLFLAG_PROBE`, requires the one migration (`migrated=1 rev=3`), and rejects any source bit on a spell the save did not hold (inc-4999 revision 6). | LIVE |
| `check_named_migrations.sh` | Does a load run exactly the named data migrations the save lacks? An IS1.4 fixture must run `SpellFlagsRev5,SpellFlagsRev6`, an IS1.6 fixture none (its revision implies both), and the save that session writes must hold both names in its Game record and reload running none (`MIGRATION_PROBE` under `INCURSION_SPELLFLAG_PROBE`, inc-cjos0 phase 4). | LIVE |
| `check_spells_widen.sh` | Does a v1 save written before inc-vqla load with every spell flag word unchanged? | LIVE |
| `check_spiritual_fortitude.sh` | Does the attribute-drain reduction in `Creature::Damage` count SUSTAIN for A_AID, the attribute Spiritual Fortitude grants to sustain all attributes? Structural; `FIGHT_CPP=` points it at another copy for the red side. | LIVE |
| `check_spook_ally.sh` | Does Spook spare its caster's own side, and does a creature made immune inside a field still shed the stati when it leaves? | LIVE |
| `check_spook_mount.sh` | Does a mount keep the aura it emits across being ridden and carried between levels, and keep owning it? | LIVE |
| `check_springblade.sh` | Does deploying the Springblade Bracers require a Handle Device check, and does its free off-guard strike fire only once per combat? | LIVE |
| `check_springblade_label.sh` | Does the Springblade Bracers type-3 pair name both of its +2 elemental blades accurately? Seed 6 reads the rolled suffix from the activation menu. | LIVE |
| `check_stacked_abilities.sh` | Do abilities whose prose says their levels stack across classes actually stack, charging one waiting period rather than one per class? Five characters: a Rogue 6 invariant, a Barbarian 3 / Rogue 3, a Bard 7 / Assassin 4, an Elf Rogue 7 / Assassin 3 and a control. | LIVE |
| `check_stale_death_prompt.sh` | Does an answered "Die? [yn]" prompt leave the screen while the player is engulfed? A character summons a stunjelly (`tools/keys/engulf-stale-prompt.keys`, seeds 1-3, `tools/gates/Options.Dat`), waits on screen text for "Engulfed" and for the prompt, answers n, and FAILS when the answered dump still shows the prompt. Exit 2 when a session or a dump is missing, or "Engulfed" or the live prompt never showed. RED on a build without the `src/Term.cpp` fix (inc-djbtl). | LIVE |
| `check_stale_quotes.sh` | Does a check or a document still quote a C/C++ string literal this change removed from `src/`, `inc/` or `lib/`? Compares the whole literal and each speech segment split on `|` (the mark the renderer turns into `"` and drops), with a leading `__` also stripped; a message built from a format string, colour escapes or several concatenated literals is not caught. Drops a candidate under 20 characters and one that still appears verbatim in the source (a move, not a stale quote), skips `docs/REPORTING-GATE.md`, `docs/rules-history/`, `docs/evidence/` and git-ignored files, and honours a first-40-lines `stale-quote-ok:` marker in a file that quotes removed text on purpose. Proves itself with `--selftest`. | LIVE |
| `check_staff_abyss_alignment.sh` | Is the Staff of the Abyss inert in a good character's hands, and still whole in a non-good one's, as its page says? | LIVE |
| `check_staff_abyss_spell_list.sh` | Does the Staff of the Abyss's page name only the nine spells it actually grants, without the three that have nothing behind them? | LIVE |
| `check_staff_goblin_queen_penalties.sh` | Does the Staff of the Goblin Queen cost its wielder the -4 Spot, Listen and Concentration its page promises, on the character sheet? (bead inc-e7wp) | LIVE |
| `check_staff_winter_grants.sh` | Does the Staff of Winter hand over all four powers its page promises -- the cold spells, and the Charisma, Intimidate and Appraise numbers? | LIVE |
| `check_staff_winter_quality.sh` | Does the Staff of Winter carry the weakening quality its page names, rather than the numbing quality the script gave it? | LIVE |
| `check_stair_cycle.sh` | Does the overview map's staircase search run, pick the cheapest, and wrap? | LIVE |
| `check_stair_on_fall.sh` | Does every kept generated level keep its stairs out of chasms? `INCURSION_PORTAL_PROBE` reports each up or down stair on a TF_FALL square or on a floor island inside a chasm, over seeds 1..30 walked to depth 10 by `tools/keys/chasm-walk.keys`; a fallback leg forces chasm under up stairs on every try but the tenth, which makes no chasm, and must keep none. `--prove-red` turns regeneration off and must go red. Exits 2 when no kept level held a chasm (inc-2f085). | LIVE |
| `check_death_no_map.sh` | Does a monster that dies before it is placed on a map die cleanly, with no crash? | LIVE |
| `check_stair_warn.sh` | Does descending an ordinary staircase skip the false unsafe-terrain warning, rather than asking to confirm every descent? | LIVE |
| `check_stinking_cloud_dc.sh` | Does a stinking cloud roll the save DC its rules give: a cast cloud the caster's spell DC on every per-round strike, a terrain cloud DC 15? `INCURSION_CHANCE_PROBE` logs each save's DC on the loaded `elf-mage-illusions-seed1` fixture. The cast run (`tools/keys/stinking-cloud-cast.keys`) must show at least 5 Fortitude saves at 10 + spell level + the better of the sheet's WIS and CHA modifiers (the wizard Learn command grants the spell as innate). The terrain run (`tools/keys/stinking-cloud-terrain.keys`) must show at least 3 at DC 15, with the move warning's percentage equal to the probe's predicted chance. Red at a fixed DC 20 for either form (inc-s64e). | LIVE |
| `check_stinking_cloud_prompt.sh` | Does the stinking cloud ask "Confirm enter the stinking cloud?" only of a breather whose Fortitude bonus is below the cloud's `WARN_SAVE_DC` (15)? Two runs of `tools/keys/stinking-cloud-prompt.keys` on the loaded `elf-mage-illusions-seed1` fixture, with `INCURSION_FORT_PROBE` (`src/Values.cpp`) setting the bonus: at +14 the prompt must appear, at +15 it must not. Each bonus is read from the character sheet, and a Fortitude save in `INCURSION_CHANCE_PROBE`'s log proves the character entered the cloud. Red while the test's `!` binds first and asks every breather, and red at `<=` (inc-uprr). | LIVE |
| `check_study_slots.sh` | Intensive Study (spellcasting) raises spell slots to the chart | LIVE |
| `check_sticky_save.sh` | Does walking onto a pool of slime roll a real Reflex save, and does the STUCK it grants lapse on its own? The DC must print above zero (`SavingThrow` prints nothing at all for `DC <= 0`), and the printed roll line must change after 100 turns of nothing but waiting -- proof a second roll fired, which requires the first grant to have expired, since the same hazard re-catches anyone still standing in it the instant an old grant lapses. | LIVE |
| `check_stone_to_flesh.sh` | Does Stone to Flesh end petrification with no damage, both cast on self and drunk as a potion? `INCURSION_STONE_FLESH_PROBE` gives the frozen orc mage STONING; each mode must take it 1 -> 0 with HP unchanged and print "You feel more limber now." once (inc-w6t0). | LIVE |
| `check_stone_to_flesh_loot.sh` | Does the game's real random-potion generator actually make a potion of Stone to Flesh, and does a new game assign every potion a flavour? A fresh NEW game runs `INCURSION_STONE_FLESH_LOOT_PROBE`: `src/StoneToFleshLootProbe.cpp` draws `Item::GenItem` on `DungeonItems` at Depth 10 and Luck 10 -- the level generator's own call (`src/MakeLev.cpp:1362`) -- 5000 times and counts each effect; PASS needs hits >= 1 and no "Insufficient flavours" in errors.log (inc-8rrt). | LIVE |
| `check_stone_to_flesh_statue.sh` | Does Stone to Flesh, cast through the real aiming keys at an adjacent statue, replace it with a new monster built as the generator builds one? A typed statue gives its type, an untyped one a depth-CR type that is no dragon and has a corpse; the system-shock save, pinned by `INCURSION_FORCE_SAVE_ROLL`, leaves a live monster on 20 and a corpse of its type on 1; gear, `EV_BIRTH` innate spells and attitude must match a generator-built monster; a petrifying goblin is cured (inc-w6t0). | LIVE |
| `check_store_find.sh` | Does the store's `[/]` search find a ware and say so when none matches, and do buying and selling still work? One session from a loaded fixture reads six facts. | LIVE |
| `check_store_scroll.sh` | Does the shop list follow the selection in both directions, reached without wizard mode? | LIVE |
| `check_store_scroll_label.sh` | Does the store list a scroll type the character has not identified by its plain name, with no "labeled" text, while the pack still shows the label? Wizard mode puts three unidentified scrolls and one identified scroll in the pack of a loaded fixture (inc-zjsu8). | LIVE |
| `check_storycraft.sh` | Does Storycraft offer a +0 weapon or armor but not +0 clothing, print the whole "spends one Storycraft charge and is permanent" message before a short "Spend the charge?" prompt, keep the charge on a no and spend it on a yes? Loads the frozen orc bard `orc-bard-reapply-seed1` (inc-1brg). | LIVE |
| `check_strength_domain_prose.sh` | Does the Strength domain description state the Feat of Strength bonus the code gives (+1 at 1st priest level, +1 more every four levels after), rather than a bonus "equal to your full priest level"? | LIVE |
| `check_legend_lore.sh` | Does a bard's Legend Lore give Knowledge (Magic) and Intuition its full level (other Knowledge skills half, Intuition a class skill), and does it identify a magic item by ONE silent Knowledge (Magic) roll, with no second roll when the item is seen or picked up again, the reveal following the roll margin? Loads the frozen orc bard `orc-bard-reapply-seed1`; the roll is read from the off-by-default `INCURSION_LEGEND_LORE_PROBE` log (inc-8chz). `--prove-red` with `CHECK_LEGEND_MUTATION=roll|magic|intuition`. | LIVE |
| `check_striking_wand_knockback.sh` | Does the Wand of Striking fold its knockback into the telekinetic bolt's single Reflex save, instead of rolling a second, independent one? | LIVE |
| `check_strqueue.sh` | Is the string queue's bound still tested before the write? | LIVE |
| `check_fear_duration.sh` | inc-4hk3: does an AD_FEAR fear last the rolled amount in rounds, with cause SS_ATTK, rather than always 6 units? Opt-in `FearDurProbe` (`src/FearDurProbe.cpp`) frightens a kobold with amounts 3 and 9 under a forced failed save. FAIL, INCONCLUSIVE or missing results exit nonzero. | LIVE |
| `check_stoning_duration.sh` | inc-pt7h: does an AD_STON petrification clock last 20 units with cause SS_ATTK, rather than always 6? Opt-in `StoningDurProbe` (`src/StoningDurProbe.cpp`) petrifies a kobold under a forced failed save. FAIL, INCONCLUSIVE or missing results exit nonzero. | LIVE |
| `check_stun_duration.sh` | inc-q33r: does an AD_STUN stun last the rolled amount, with cause SS_ATTK, rather than always 6 rounds? Opt-in `StunDurProbe` (`src/StunDurProbe.cpp`) stuns a kobold with amounts 3 and 9 under a forced failed save. FAIL, INCONCLUSIVE or missing results exit nonzero. | LIVE |
| `check_stuck_fights.sh` | Does anchoring stop being a lockdown while still stopping movement? A Stuck paladin must land a weapon attack and print its roll against an adjacent goblin, then fail an escape attempt (both Escape Artist and Strength) and remain Stuck in the same square. | LIVE |
| `check_summoned_inventory.sh` | When a summoned creature vanishes, is every item it carried dropped or deleted, and is a stolen item dropped on the floor? Case a gives a summoned monster a worn item and a second item, then removes its SUMMONED stati: both items must be gone and none may still name the destroyed monster as its owner (the seed 5 crash, inc-yj4cz). Case b has a summoned thief steal through the real AD_STEA branch: the stolen item must lose IF_PROPERTY and land at the thief's square when it vanishes. Probe `INCURSION_SUMMON_INV_PROBE`; needs the posix build. | LIVE |
| `check_summoned_feature_expiry.sh` | Does a door made by a timed SUMMONED stati vanish when the stati elapses? `Thing::StatiOff` takes `(Status s, bool elapsed = false)` but `Feature::StatiOff` declared only `(Status s)`, so the derived declaration hid the base instead of overriding it and the one call, through a `Thing*`, never reached the body that removes the feature. Casts Wall of Doors and counts the door glyph in the map pane after the cast and 60 searches later; the waited dump must be empty and the log must say a door winks out of existence. | LIVE |
| `check_sunblade_acc_crit.sh` | Does the Sunblade still carry a bastard sword's Acc +2 and Crit x2 while keeping its own damage, threat range and short-sword speed? | LIVE |
| `check_sunblade_cold.sh` | Does wielding a known +2 Sunblade raise the character sheet's Cold resistance by 2, the `PLUS_1PER1` mild rate, from the pre-wield control? | LIVE |
| `check_sunblade_light_range.sh` | Does the Sunblade's final, activated `FI_LIGHT` field use radius 6, matching its promised 60-foot range? Structural because headless screen dumps expose activation but not field extent. | LIVE |
| `check_sunblade_negative_plane.sh` | Does the Sunblade handler double damage for every undead plus spectral mold and mote of negative energy, while rejecting its old wraith-only `5d6` rider? Structural until a stable headless combat scenario replaces it. | LIVE |
| `check_surrender_lein.sh` | Does surrender to a hobgoblin print its 750 gold lein? Requires both the surrender sentence and the correct amount on screen (inc-ur9b). | LIVE |
| `check_sylvan_scimitar_prose.sh` | Does the Sylvan Scimitar description say elves are neutral toward its bearer, matching its `NEUTRAL_TO MA_ELF` grant and that grant's Neutral-quality resolution in `src/Target.cpp`, rather than the "friendly" it claimed before? | LIVE |
| `check_symbol_autopickup.sh` | Does autopickup keep a dead priest's holy symbol -- of any god, granting or not -- out of the pack while still stowing real unidentified magic and a granting god-marked shield? | LIVE |
| `check_swarm_theft.sh` | Does monkey-swarm theft use CR 4, one attempt per turn and opposed bonuses, while ordinary thieves and live recovery retain their paths? | LIVE |
| `check_sync_select.sh` | Does `tools/sync_select.py` pick only the beads whose GitHub issue is missing or differs in title, body, `type::` or `priority::` label, and never a mirrored bead? Feeds it synthetic bead and issue JSON in a temp dir; reads no game, seed or live tracker (inc-fcecz). | CHEAP |
| `check_take_twenty.sh` | When nothing threatens him, does a character take 20 on Escape Artist, Climb, Handle Device, Search or Balance -- reading the maximum result, but still adding his modifiers and still measured against the DC -- rather than an accidental natural 20 passing the check however far short of the DC the total lands? Reads the printed `Escape Artist Check: took 20 ... [success\|failure]` line from a frozen paladin in full plate, whose total cannot reach the DC. | LIVE |
| `check_tanglefoot_mount.sh` | Do tanglefoot strands catch the MOUNT and leave the rider free? A level-1 paladin rides his sacred mount along a strip of strands until the mount fails its reflex save; wizard mode's "Examine Player Data" must then show `STUCK from SS ATTK` under the `----MOUNT----` banner and none in the rider's own stati list. | LIVE |
| `check_tanglefoot_stuck_expiry.sh` | Does STUCK from thrown tanglefoot strands end (a) by its own 2d4-round timeout while the strands remain, and (b) on the first screen after the strands vanish when the creature was caught less than one round before? Runs unmounted and mounted (the mount takes the STUCK). Red before inc-9smo on both. | LIVE |
| `check_target_enter.sh` | Can a target prompt confirm a square that holds a staircase, including the one a character stands on the moment he enters a level? | LIVE |
| `check_target_order.sh` | Does the target cursor step round the ring instead of scoring one axis? | LIVE |
| `check_telepathy_prose.sh` | Does the Telepathy helm description state its scaling telepathy range -- 50 feet plus 10 feet per magic plus -- rather than the flat "60 feet" it claimed before, matching its `pval: PLUS_ADD5` code? | LIVE |
| `check_template_alignment.sh` | Does a module-built sahuagin refuse the paladin template, with observed eligibility, attachment, and alignment flags? Expected red until inc-n0ie is fixed. | LIVE |
| `check_template_cr_clamp.sh` | Does a template's CR bonus add to a negative base CR without a floor at 0, so a myconid (CR -2) with skilled (+1) and experienced (+2) reads CR 1 in both orders (bead inc-dp5u)? Needs the headless build. | LIVE |
| `check_template_pair_refused.sh` | Does the encounter chooser (`Map::enTemplateOk`) refuse a second template that the built monster would refuse? Probe `INCURSION_TEMPLATE_PAIR_PROBE` gives a human the death knight template, asks the real chooser about the shadowdancer template, then builds the monster as `Map::enBuildMon` does. Red when the chooser accepts the pair and the build refuses it (inc-pp9w). | LIVE |
| `check_terraform_edge.sh` | Does an area terraform effect reach map column 0 without a crash? `INCURSION_TERRAFORM_EDGE_PROBE=1` casts Grease at x=1 twice: with a target creature outside the area, and with no target. Column 0 must get the grease and the target's square must not. Red before inc-07y9: the target's square took the grease, and the no-target cast crashed (exit 139). | LIVE |
| `check_undead_mount.sh` | Does the undead-rider rule (`Map::enUndeadMount`) give an undead rider a mount template the mount can take? Probe `INCURSION_UNDEAD_MOUNT_PROBE` drives the rule for a giant spider (refuses all three templates) and a pony (takes one), then builds each mount as `Map::enBuildMon` does. Red when the spider keeps a template the build refuses (inc-u1xj). | LIVE |
| `check_thoqqua_fire.sh` | Is the thoqqua (lavaworm) immune to fire, as its fire aura and elemental-plane Desc say? Wizard mode summons one and Examine Nearby Things must print `Fire -1` in its Resists block; empty before inc-ejq. | LIVE |
| `check_throwevent_error.sh` | Does `ThrowEvent`'s map ERROR arm name the map whose handler returned ERROR, rather than reading `e.p[i]` with `i` still left at `nGods` by the god loops above it, an out-of-bounds read of the 5-element `EventInfo::p`? A test god's blessing summons a test encounter whose `PRE(EV_ENGEN)` handler returns ERROR; the ERROR line must name `The Goblin Caves`. `--prove-red` puts the OOB `e.p[i]` expression back and requires the check red (inc-kxc6). | LIVE |
| `check_torch_visibility.sh` | Does a moving light source update the player's sight? A goblin carries a torch east down a lane while the player stands still; every lane square lit at 48 or more must stay visible and the goblin perceived. Scene `tools/repro_torch_visibility.irh`, probe `INCURSION_VIS_PROBE` (inc-znk1w). | LIVE |
| `check_touch_defence.sh` | Does `Creature::TouchDef` (`src/Values.cpp`) equal `A_DEF` less floored `BONUS_ARMOUR` and floored `BONUS_SHIELD`, leaving `BONUS_NATURAL`'s flat racial base untouched? Reads `logs/touchdef.log`, written by `TouchDefProbeNote` under `INCURSION_TOUCHDEF_PROBE`, and recomputes the formula from the probe's own arm/shield values. | LIVE |
| `check_track_only_no_cast.sh` | Does a monster refrain from casting and ranged attacks at an enemy it perceives only by tracking, while still closing on it? A scratch arena places a narzugon with full mana beyond its sight range, with a clear line of fire and a `TRACKING` mark on a loaded character, and records per sample the distance, `Perceives()` and every cast or ranged attempt. Any attempt while `Perceives()` is exactly `PER_TRACK` fails. Monster AI choice has no control, so it is an invariant check: fewer than 20 tracking-only samples, or no approach, exits 2. inc-8c3k. | LIVE |
| `check_trap_attack.sh` | Can any character set off a found trap with an attack? A probe stages a found trap beside a loaded orc barbarian, and forced d20 and save rolls fix each outcome. 14 cases run through the real keys: melee hit, miss, fumble and avoided fumble; an area trap with the attacker inside and outside its area; a per-target area script (Symbol of Pain); a ranged hit, miss and fumble; a thrown dagger; a trap picked under a creature through the `t` list; a creature between that stops the shot; and a Rogue's disarm. Each case reads the trap's armed flag, the attacker's HP and status, and the creature's HP and status. inc-w91w. | LIVE |
| `check_trap_redirect_table.sh` | Does `Trap::RemoteEffect` (`src/Feature.cpp`) list every trap whose script calls `RedirectEff(e,$"<spell>",EV_EFFECT)` in `lib/*.irh`, with the right spell? Fails on a missing pair, and fails when it finds no pairs at all. inc-w91w. | NONE |
| `check_trip_aoo.sh` | Does a trip still make the tripper attack himself? Four goblins are summoned around a level 1 orc warrior and tripped one at a time, and a probe records the actor and victim of every attack of opportunity the engine accepts. Any line whose actor and victim are one creature fails. The check also demands a goblin answering a trip, because deleting the call would remove the self-attack as surely as fixing it. | LIVE |
| `check_tried_keys.sh` | Can none of the four hide-check keys on the TRIED stati (`inc/HideCheck.h`) collide with any other TRIED key in `src/` or `lib/`, and does each fit a signed 16-bit Val? Compiles a small program to evaluate every constant TRIED Val expression. inc-u3dp. | NONE |
| `check_true_blows.sh` | Does the potion of true blows make a +0 weapon or bare hands count as a magic weapon for one day, and cost a fixed 50 gp? A probe strikes through `Creature::Strike`, 200 times per row, before and after drinking: an incorporeal kobold (none reach it before; after, hits land and about half are still ignored, as for a +1 sword), glass and flesh golems with weapon immunity 1 and 2, to-hit and damage unchanged, the status present at 7199 units and gone at 7200, and Roark's price 50 gp at low and high Diplomacy against a control potion whose price moves. inc-1qyv. | LIVE |
| `check_true_sight.sh` | Does True Seeing let a character SEE an invisible creature, and see through darkness, out to its own range -- rather than only striking the creature at full accuracy while it stays invisible? `TRUE_SIGHT` was named beside `SEE_INVIS` in the combat miss-chance test and appeared nowhere in `src/Vision.cpp`, so sight and combat disagreed about the same spell. A probe grants a player `TRUE_SIGHT` and no `SEE_INVIS`, places one invisible creature 5 squares away in a lit square, 9 squares away in a square it first unlights, and beyond the range, and asserts `Creature::Perceives` at each; it then removes the stati and repeats the first case as a control. | LIVE |
| `check_two_fist_feats_live.sh` | Do the two-weapon feats reach two empty hands? A Monk 1 / Warrior 10 buys Two-Weapon Tempest and the sheet's Brawl row moves 125% to 175%; the 1st-level sidebar must still read two equal fists at full Strength. | LIVE |
| `check_undeath_to_death.sh` | Does Undeath to Death pool one (caster level)d4 of Hit Dice per cast and spend it by the SRD rule -- a 4-square burst at the aimed point, fewest Hit Dice first, a 9-Hit-Dice cap that neither spends nor wastes, leftover too small for the next creature wasted, and a Will save that does not refund the pool? Seeds 1-10; exactly two saves per cast, no 9-HD bodak touched, the claw beside the caster never affected, both in-area claws destroyed on at least one seed. | LIVE |
| `check_undeath_to_death_pool.sh` | Does the pool SHORT show all three rules in play? `INCURSION_HDPOOL_PROBE=1` records every candidate in walk order and every rejected creature. Two bursts per seed: one with two 1-HD claws and six 8-HD mummies (50 HD, more than the 11d4 = 44 maximum) that walks fewest-HD/nearest-first and WASTE-STOPs with nothing struck after it; one with a claw and a 9-HD bodak that the cap SKIPs -- proving the undead filter accepts a bodak. Pool within 11..44, remaining never negative, Will save lines equal STRIKE lines; fails if the probe log is missing or empty. | LIVE |
| `check_underdark_live.sh` | Does the Underdark Warrior check the race it requires, and give the Reflex save it advertises? | LIVE |
| `check_unearthly_harmonies_prose.sh` | Does the Wand of Unearthly Harmonies description state that its Intelligence damage scales per plus, matching its second `EA_BLAST` `pval: (PLUS_1PER1)d2` code, rather than the flat "1d2 points of Intelligence damage" it claimed before? | LIVE |
| `check_unholy_blight.sh` | Does Unholy Blight's inflict segment carry one `xval` (`ADJUST_CIRC`) and `yval: A_AID`, so the sicken lands, rather than the doubled `xval` that made it inert? | LIVE |
| `check_uninit_reads.sh` | Does the shipping build carry no high-confidence uninitialised-variable reads (`-Wuninitialized`, `-Wsometimes-uninitialized`)? | LIVE |
| `check_unresolved_refs.sh` | Does a module recompile report no unresolved reference (`Warning -- Unresolved References:`) except those on `tools/unresolved_refs.allow`, and does every allow-list name still get reported? Fails when the compile did not run. Red: the pre-fix tree names Dryad and Snow Angel (inc-wjvwc). | LIVE |
| `check_unseen_spell_glyphs.sh` | Does a spell effect or a thrown or fired missile stay undrawn inside a closed room the player has never seen, and still draw in a dark area the player can see into? `INCURSION_UNSEEN_GLYPH_PROBE=1` builds a player room, a walled, never-seen room (area A) and an unlit area open to the player's view (area B), puts six mutually hostile casters and five missile users (slingers, a javelin thrower) in each, and logs every glyph queued or drawn there and every square a missile flew over. Positive control (AC3): spells reached B but no bolt or beam glyph drew there, or missiles flew in B and no missile glyph drew there, also exits 1; any missile glyph in A exits 1. REPRODUCED exits 1, NOT REPRODUCED 0, INCONCLUSIVE 2 (no spell or missile reached A or B) (inc-9r189). | LIVE |
| `check_square_bolt_flight.sh` | Does a bolt with no chosen creature (aimed at a square, or cast in a direction) fly, drawing a flight glyph and running its effect on every square it crosses? `INCURSION_SQUARE_BOLT_PROBE=1` builds an open lit room and casts the Fire Bolts wand effect along one row: at an empty square, past a struck kobold, past two missed kobolds, in a direction, and through an Ice Wall that fire melts only through `Magic::MagicXY`. Controls: the same bolt aimed AT a kobold must draw, and aimed at a kobold behind the Ice Wall must melt it, or the check exits 2. REPRODUCED exits 1, NOT REPRODUCED 0, INCONCLUSIVE 2 (inc-s87gl). | LIVE |
| `check_upstream_label.sh` | Does every bead the reporting ledger lists as a base-code defect carry the beads-label `upstream`, so `sync_issues.sh` publishes its GitHub issue with that tag? Reads all ids in each row, so a shared row is not skipped. | LIVE |
| `check_upstream_marks.sh` | Is every base-code fix marked, marked well-formed, and matched to a row in the reporting table? | LIVE |
| `check_use_menu_skills.sh` | Does the use-skill (U) menu leave out Appraise, Decipher Script and Escape Artist, which have no active use, and does a PC polymorphed into a spitting spider spit from that menu (inc-6sm3)? Loads `kobold-rogue-seed1.char` on seed 1. Before the fix the menu listed all three, and the spit logged "Unimplemented PC polymorph attack!" and did not fire. `--prove-red` proves one site per run: `USE_MENU_MUTATE=menu` (default) puts `SK_DECIPHER` back in `src/Tables.cpp` (part a goes red), `USE_MENU_MUTATE=spit` drops `case A_SPIT:` from `src/Skills.cpp` (part b goes red). | LIVE |
| `check_v1_adversarial.sh` | Does the v1 save reader refuse every crafted corruption, yet still load the case that merely deletes a known tag? | LIVE |
| `check_v1_append_survives.sh` | Does a save written before a resource is appended to `lib/` still load to the same character afterward? | LIVE |
| `check_v1_full_roundtrip.sh` | Does a real session write a v1 save that reloads to the same character and reaches a save-load-save byte fixpoint? | LIVE |
| `check_v1_manifest_parse.sh` | Does the v1 module manifest's load-side parser refuse a manifest corrupted in one field, by name? | LIVE |
| `check_valour_ally_message.sh` | Does an ally gaining Aura of Valour tell the player "You feel a sacred courage come over you."? Loads fixture human-paladin-seed4-opt0822, levels the paladin to 2, tames a kobold, walks it out of the radius-3 aura and back; the message-log count of the line MUST stay 1 (the paladin's own gain). Exit 0 pass, 1 fail, 2 inconclusive. Red before inc-vc44 (count 2). | LIVE |
| `check_vararg_format_live.sh` | Does a script `IPrint` or `Format` with a pointer-reading tag log "Bad format in ..." and skip the call, instead of crashing the game (exit 139), while the handle-safe `<hText>` still prints? Compiles four scratch modules whose corpse item handler fires on a loaded fixture (positive `<hText>`, literal `<Str>`, run-time `<Str>` format, `Format("%s")`), one run each so a crash cannot mask another case. `INCURSION_BIN` points it at an unfixed binary, which must die with exit 139 (inc-ac0l). Needs a built binary. | LIVE |
| `check_vdf_tokens.sh` | Does every `key_press` token in the Steam Input config use a spelling Steam recognises? An unrecognised token neither rejects the config nor logs anything -- the activator silently never fires -- which is how `key_press MINUS` left the R3-hold Exchange Weapons binding dead in a shipped release. | LIVE |
| `check_virtual_override.sh` | Does every derived class member function track the base declaration it redeclares -- parameter types, arity, const, return type, virtual-ness and default arguments -- across `inc/*.h` and the terminals in `src/W*.cpp`? A mismatch hides the base instead of overriding it, and calls through the base type silently reach the base body. The known cases are listed in `tools/virtual_override.baseline`, which only shrinks. | LIVE |
| `check_wall_of_thorns.sh` | Does Wall of Thorns' description state the 30-foot (3-square) diameter its `lval: 1` globe actually fills, rather than the 50-foot (5-square) one it promised before? | LIVE |
| `check_wall_opacity.sh` | Does a wall left behind where level generation removed a door still stop light, or does it stay solid but see-through? | LIVE |
| `check_wand_acid_type.sh` | Does the Wand of Acid's residual burn damage a fire-immune victim? | LIVE |
| `check_wand_animal.sh` | Does a Wand of Animal Summoning summon an animal, rather than a dragon from the line copied above it? | LIVE |
| `check_wand_cleansing.sh` | Does a Wand of Cleansing Light roll the damage its own inventory line prints, rather than multiplying its plus twice? | LIVE |
| `check_warp_wood_chest.sh` | Does one cast of Warp Wood break open every closed door and unlock every locked chest in its globe, iron and adamant as well as wood, and does a monster count a non-wooden door or chest as a reason to cast it (inc-jfw85)? `INCURSION_WARPWOOD_PROBE` places the doors and chests beside a frozen fixture. Mutation (`isWooden()` restored in `lib/pspells.irh`) leaves the iron door closed and the iron and adamant chests locked. | LIVE |
| `check_watchdog.sh` | Does `tools/watchdog.sh` stop a command whose output never starts (`startup`) or stops growing (`idle`), kill the whole process group so grandchildren die too, leave a steadily writing run and its own exit code alone, wire `--in` to the command's stdin, fail closed on a malformed limit, run `--canary` on a growing run and stop only on its exit 1 (saving its stdout to `<status>.canary`, and carrying on with one warning for any other code), and drive `tools/codex_exec.sh` (inc-gofz, inc-uxmf)? | LIVE |
| `check_watchdog_cpu.sh` | Does the headless watchdog count the game's own CPU time, not wall time (inc-sbx6t)? Loads a fixture character; `INCURSION_WATCHDOG_PROBE=3` makes the game spin between key reads and the run must end WATCHDOG with a 2 s limit; with a 1 s limit the same run must end cleanly both alone and beside 4 busy processes per CPU that the check starts and stops itself. Mutation (`ITIMER_REAL`/`SIGALRM` in `src/Wposix.cpp`) makes the loaded run end WATCHDOG. | LIVE |
| `check_warn_dmg_note.sh` | Does each damage-dealing terrain declare the damage it deals, and does its handler and warning note read those same declared values? | LIVE |
| `check_warrior_class_skills.sh` | Can a level-1 Human Warrior, whose racial skill picks are neither, put 2 ranks each in Appraise and Diplomacy, the class skills its help text names (inc-k2ws)? | LIVE |
| `check_water_breathing.sh` | Do deep and turbulent water treat a WATER_BREATHING character like an amphibian (no warning, no Swim check, no drowning) (inc-jkyf)? | LIVE |
| `check_water_ring_prose.sh` | Does the Ring of Elemental Command (Water) description introduce its staff-spells as "elemental water", matching its all-water spell list, rather than the "elemental fire" it copied from the Fire ring? | LIVE |
| `check_water_walking_potion.sh` | Does the potion of water walking let an unskilled drinker cross deep and turbulent water with no Swim check, until the drinker rests, at a fixed 50 gp? A probe throws the move at each terrain's own handler 200 times, before and after drinking (before: many fail or drown; after: none do), checks all 400 drinks give the persistent duration -2, that the status is present after 600 turns and gone after the call rest makes (`Map::DaysPassed`), and compares Roark's price at low and high Diplomacy against a control potion whose price moves. inc-2rws. | LIVE |
| `check_weapon_groups.sh` | Does every weapon-group bit hold a row in the name table, so a class's proficiency list names it rather than dropping it in silence? | LIVE |
| `check_weapon_light.sh` | Do magic weapons light their surroundings as ruled (inc-as123)? `INCURSION_WEAPON_LIGHT_PROBE` (`src/WeaponLightProbe.cpp`) grades held light (flaming, glowing, Sunblade, brilliant energy, Nine Lives Stealer, a torch beside a lit weapon, a monster's flaming sword), hit flashes (elemental, burst critical, alignment, disruption kill), thrown and fired lit weapons in flight, fire-seed and produced-flame impacts, and that a weapon out of the player's sight adds no light the player sees. Hits, criticals and saves are forced, so no roll decides a case. | LIVE |
| `check_wizard_aggravate.sh` | Does the wizard menu's "All Monster Aggravate" entry crash the session? `src/Debug.cpp` case 29 passed `myHandle` -- an object handle -- as the sixth argument of `GainPermStati`, which is a resource id (`rID eID`, inc/Map.h), so `Thing::GainPermStati`'s `ASSERT(theGame->Get(eID))` failed and the process segfaulted. On seed 5 the fixed build completes the aggravate and the "All Monsters Retarget" entry that follows it, takes its next turn and writes the after-turn dump with no error; the defect crashes before the dump with the ASSERT and "resource id 129 names module slot -1" lines in errors.log. `--prove-red` restores `myHandle`. | LIVE |
| `check_weapon_immunity_live.sh` | Is a bare fist tested against Weapon Immunity, and does Ki Strike beat it? One wizard-mode-summoned lemure, punched by the same character at Monk 1 and at Monk 4: `Your weapon fails to penetrate.` then no such line. | LIVE |
| `check_weapon_sets.sh` | inc-h5aql: does Exchange (`-`) step through the four weapon sets (ranged, reach, melee, short) in order, skipping a set that cannot hit the nearest perceived enemy in melee range (adjacent, two squares away, unseen behind a wall, grappled), and does the combat-menu "Switch Weapon Sets" row show only configured sets? Does putting a weapon away provoke one attack of opportunity (none with Faster Than The Eye, none from an empty hand), does a swap refuse rather than drop an item when no slot is free, does a belt hold a sword, and do old and four-set saves load their sets? One line per acceptance criterion, AC1-AC10, plus BARE, CROWDED, CROWDEDFREE, LOADOUT and LOADOUTADJ. | LIVE |
| `check_wiki.py` | Does the wiki export (`incursion-headless -wikihelp`) produce a Home page, a sidebar, a non-empty index for every kind, no empty page, no broken `[[link]]`, valid UTF-8, no raw colour tag and balanced bold on every line? `--selftest` proves each fault fails (inc-k2le). | LIVE |
| `check_wildshape_cheetah_desc.sh` | inc-4trf: does the cheetah's Wild Shape menu description name only real feats, with none of the `FeatName()` `---N (below ...)---` debug fallback? Loads the Druid fixture, raises it to Druid 3, opens Wild Shape, highlights the cheetah by name with `@cursorto` and reads the description pane. Before the fix it read "Alertness, ---103 (below 102 = Dance of Tukima)--- and Run". | LIVE |
| `check_wildshape_gray.sh` | Does picking a gray (not yet allowed) form in the Wild Shape menu return safely? Loads the Druid fixture, raises it to Druid 3, picks the gray "giant badger" entry and takes one more action: the session must exit cleanly with no form change, unchanged HP and no turn spent on the pick. Before the fix the game crashed with signal 11 (inc-5v47). | LIVE |
| `check_wonder_type_id.sh` | inc-dd5m: does identifying one wondrous item teach its kind, so a second one arrives named while its plus and blessed/cursed state stay unknown? | LIVE |
| `check_worktree_untracked.sh` | Does the worktree hold an untracked file? `git status --porcelain --untracked-files=all` lists it with `??`; the check exits 1 and says a reproduction belongs in `tools/` and a specimen (log, dump, save) in `logs/` or `docs/evidence/<bead>/`, never loose in the worktree. `gate: none` so the landing gate does not run it where untracked evidence is legitimate; the fast set does. | NONE |
| `check_wrought_hardness.sh` | Do wrought and orcish iron items take damage? Wrought iron must have hardness 10 and orcish iron 5 against acid, fire, sonic and slashing, not the -1 immunity sentinel, and 14 acid on a wrought sword must print `vs. 10 (wrought iron) [4 damage]` and cost 4 HP. Plain iron (10) and glass (immune to acid) are the controls (inc-dwfc). | LIVE |
| `check_xp_drain.sh` | Does restoring drained XP clear the drain once, rather than also crediting the same amount back onto XP -- so draining 500 and restoring it returns effective XP exactly to where it started, not 500 above? | LIVE |
| `check_xp_penalty.sh` | Can a character who holds only two classes read his own sheet? A Wood Elf Rogue 2 / Warrior 1, whose empty third class slot used to segfault `Character::XPPenalty`. | LIVE |
| `check_xp_penalty_rule.sh` | Does the multiclass experience penalty follow the rule? Favoured and prestige classes leave the comparison, then each remaining class two or more levels below the highest remaining class costs 20% and the costs add. Six characters: an Elf photographed at Barbarian 3, Barbarian 3 / Rogue 1, + Warrior 1 and Barbarian 3 / Rogue 2 / Warrior 2, plus an Elf Rogue 5 / Assassin 2 and a Wood Elf Rogue 2 / Warrior 1. | LIVE |
| `check_xprint_reject.sh` | Does a print format that __XPrint's safety net rejects get logged without crashing? The INCURSION_XPRINT_REJECT_PROBE hook prints one bad `<Obj>` format at game start (inc-o4y1). | LIVE |
| `check_xprint_tokens.sh` | Ratchet literal __XPrint object-token vararg overruns (inc-upw.30); Python 3 only. | LIVE |
| `check_xsummon_live.sh` | Does a divine summoning spell (Holy Summoning, Summon Nature's Ally) cap its concurrent summons the way the wizard line does? | LIVE |
| `check_yuse_activate.sh` | Does activating a blast item from the `y` menu ask where to aim it, rather than resolving the beam on the activator? | LIVE |
| `check_yuse_no_effect.sh` | Does a `y`-menu verb that changed nothing tell the player so, without doubling up on a handler that already spoke? | LIVE |
| `check_zeal_strike.sh` | Does Zeal end when the paladin strikes a creature it did not choose, and survive both an ordinary turn and a blow at the target it did choose? | LIVE |
| `check_zen_defense.sh` | Does Zen Defense follow the SRD (inc-0t9ol)? A loaded monk fixture is measured in 12 states by the INCURSION_ZEN_DEFENSE_PROBE hook: Mage Armour and Spirit Armour with no worn armor keep the full Wisdom bonus, worn light armor gives half (rounded up) with or without Mage Armour, worn medium armor gives none, and Moderate or Heavy encumbrance gives none. | LIVE |

### Diagnostics

| File | The question it answers | Status |
|---|---|---|
| `crowd_turn_cost.py` | The key-script generator and analyser behind `check_crowd_turn_cost.sh`. Its header says how the crowd is made, proven and survived. Not run directly. | LIVE |
| `sweep_ptr_order.sh` | Where does this codebase put two pointers in order? Drives clang's parse tree through `sweep_ptr_order.py`. | LIVE |
| `sweep_ptr_order.py` | The parse-tree reader `sweep_ptr_order.sh` pipes into. Not run directly. | LIVE |
| `gen_record_layout.py` | What are the record sizes and pad tables of the archived classes, as the compiler lays them out on this build? Writes `LAYOUT_<Class>_SIZE` and `LAYOUT_<Class>_PADS` into `build/gen/<objdir>/RecordLayout.h`, which `build_macos.sh` runs first and `src/SaveV1.cpp` reads; `--compare` proves the rule against the hand tables of an older revision. | LIVE |
| `gen_family_names.py` | What does each number of a typed family mean on this build? Writes the value -> name tables of the stati, status-source, feat, skill, attribute, ability, slot and monster-type families into `build/gen/<objdir>/FamilyNames.h` from the family marks of `inc/Defines.h`, which `build_macos.sh` runs and `src/SaveV1.cpp` reads: the field-value observer prints `nature=251(AC8_RACE_A)` and the planter turns a name into a number. No hand table. inc-cjos0 AC8. | LIVE |
| `save_pad_rows.py` | What are the actual `SchemaPad` rows for every archived class in `src/SaveV1.cpp`, measured from `clang++ -fdump-record-layouts` and cross-referenced against the `FIELD_*`/`FIELD_SKIP` lines in each class's `ARCHIVE_CLASS` chain, never from the save code's own runtime uncovered-byte list? Prints one pasteable C initializer per array, with a comment naming any member a row covers that carries no `FIELD_` line. `tools/check_save_pad_rows.sh` runs it and diffs the result against the source. | LIVE |
| `flickercapture.sh` | Captures the game window and the frontmost app as fast as stills allow, into one dated directory. | LIVE |
| `flickerscan.py` | Crops those captures to the game window and correlates brightness against repaints. | LIVE |
| `flickerscan_selftest.py` | Does `flickerscan.py` still refuse to reach a verdict on black frames? | LIVE |
| `flickerthumbs.py` | Downscales a capture directory to attachable thumbnails. | LIVE |
| `flickerscan.sh` | Samples the WHOLE composited screen every 500ms. | **SUPERSEDED** |
| `craft_corrupt_saves.py` | Builds the ten corrupt saves `check_load_corrupt.sh` feeds the binary. Not run directly. | LIVE |
| `lz_uncompress_selftest.c` | The guard-buffer harness `check_lz_uncompress.sh` compiles against the real `src/lz.c` and `src/rle.c`. Not run directly. | LIVE |

**`flickerscan.sh` versus `flickercapture.sh`.** `flickercapture.sh` won. Both
sample the screen while the instrumented game runs, and they differ in three
ways that all favour the newer one. `flickerscan.sh:1-9` samples the whole
composited screen, at a fixed 500ms (`flickerscan.sh:32`);
`flickercapture.sh:1-4` starts the game itself, so its
clock and the capture clock share a known anchor, and then crops to the game
window through `flickerscan.py`. The game window covers about half the screen,
so averaging the whole desktop halves any real signal and lets unrelated windows
swamp it (`flickerscan.py:5-8`). `flickerscan.py` also refuses to reach a verdict
on black frames, which is the failure that had the older scan confidently
reporting results from captures macOS had blocked
(`docs/PORT-STATUS.md:376`). `flickerscan.sh` still calls `flickerscan.py`,
so it is not broken — it is the weaker instrument, and it is kept only so its
older logs stay interpretable.

**What no flicker tool can tell you, and the general lesson.** There used to be
a compile-time `-DFLICKER_PROBE`. It was deleted on 2026-08-18 and the reason is
the lesson. It sampled luminance only inside libtcod's `actual_rendering()`,
so it fired only when the game PRESENTED a frame. The game presenting at about
2 per second, with gaps to 3.4 seconds, WAS the bug. The instrument was
structurally blind to the defect it was built for, and its flat 8.99 reading was
true and irrelevant (`docs/DEVTOOLS-AUDIT.md`). Read every diagnostic in
this directory the same way: ask what it samples before you trust what it says.
An instrument that answers confidently about the wrong thing costs more than no
instrument. `gate_lib.sh:27-29` states its own version of this limit — the gate
detects only regressions that produce log output, and never replaces a
play-test. `check_upstream_marks.sh:78-85` and `check_api_arity.py:66-70` each
state theirs.

### Instruments

All are off by default. The environment-gated ones cost nothing when unset, so
they ship in every binary; the compile-time ones need
`EXTRA_CXXFLAGS=-D<SYMBOL> ./build_macos.sh` and reach no shipped build.

| Switch | What it answers |
|---|---|
| `INCURSION_SEED` | Determinism. Every measurement rests on it. |
| `INCURSION_MAP_AUDIT=1` | Does every Thing appear both in `m->Things[]` and in the Contents chain of the square it claims? Runs every tenth turn and the instant an unlink fails. |
| `INCURSION_SAVE_PROBE=1` | Where was the player either side of the save/load boundary? Tells "never written" apart from "written and not read back". |
| `INCURSION_MAP_PROBE=1` | Remembered against unseen glyphs per draw. Distinguishes "the map is wrong" from "the map is right and the drawing is wrong". |
| `INCURSION_CHAR_PROBE=1` | Writes a readable character sheet beside every save, automatically. |
| `INCURSION_ERROR_PROMPT=1` | Restores the blocking error dialog instead of logging and continuing. |
| `INCURSION_TARGET_PROBE=1` | Records each target-cursor press and where it landed. Behind `check_target_order.sh`. |
| `INCURSION_EFFECT_REEL=1` | Casts every blast, globe, aura field and breath type in one dark room, one recorder clip each (`REEL`, `REEL_SKIP`, `REEL_DONE` in `errors.log`); `INCURSION_EFFECT_REEL_ONLY=<names>` keeps some. `tools/render_effect_reel.sh [--only <names>]` runs it twice in the SDL build (light off, light on) and writes `index.html` with a side-by-side video per clip (inc-jw0hw). From a bead worktree it writes to `~/Scripts/Incursion/docs/evidence/<bead>/reel-<date>/` in the shared checkout, so the reel outlives the worktree; elsewhere to `logs/effect-reel/<date>/` (inc-epzc0). |
| `INCURSION_HDPOOL_PROBE=1` | Logs, per cast of an `EF_HD_POOL` spell, the rolled pool and every candidate in walk order (name, square, Hit Dice, distance, remaining pool, action STRIKE/SKIP-CAP/WASTE-STOP), plus every radius creature `isTarget` rejected. Behind `check_undeath_to_death_pool.sh`. |
| `INCURSION_STAIR_PROBE=1` | Logs the staircase candidate list and its ranking. Behind `check_stair_cycle.sh`. |
| `INCURSION_DOOR_PROBE=1` | Logs `DoorFlags` either side of `Door::SetImage`'s orientation branch, with the four neighbours' solidity. Behind `check_broken_door.sh`. |
| `INCURSION_TRIP_AOO_PROBE=1` | Logs the actor, the victim and whether they are one creature for every attack of opportunity `Creature::OAttack` accepts. Behind `check_trip_aoo.sh`. |
| `INCURSION_TRUESIGHT_PROBE=1` | Grants the player `TRUE_SIGHT`, places one invisible creature at three distances and two lighting states, and logs what `Creature::Perceives` returns for each. Behind `check_true_sight.sh`. |
| `INCURSION_MAPREAD_PROBE=<varid>` | Runs the generated `GetMemberVar` for member `m` on an item on no map and logs the result. Behind `check_script_map_read.sh`. |
| `INCURSION_QUIET_PROBE=1` | Logs whether a handle lookup spoke. Behind `check_quiet_lookup.sh`. |
| `INCURSION_PORTAL_PROBE=1` | Logs door-aware component reachability, corridor-search repairs and regenerations for every generated level. Behind `check_portal_reach.sh`. |
| `INCURSION_SPECIAL_PROBE=1` | Logs each dungeon special placed (depth, name, grid or panel branch, rectangle in map squares) to `logs/special.log`. Behind `check_special_room_overlap.sh`. |
| `INCURSION_PORTAL_REPAIR_OFF` | `carve` skips the corridor search only, so the regeneration retry can be exercised for real; `all` also skips the retry, reproducing the unfixed defect. `check_portal_reach.sh --prove-red` sets it to `all`. |
| `INCURSION_SAVE_FAIL_AT=N` | Stages a save failure at a chosen point, throwing exactly what a short write throws. A real full disk cannot reach the interesting case, because both write loops write into memory first. |
| `INCURSION_STACK_PROBE=1` | Logs nested entries into depth changes. Found the bottom-of-dungeon crash. |
| `INCURSION_MAX_KEYS=N` | The headless key budget. |
| `-DDIVERGE_PROBE` | Counts every random number drawn. Two runs of one seed draw the same numbers in the same order unless something outside the generator changed a decision, so the first differing count is the first place two runs stopped playing the same game. |
| `-DINCURSION_LAYOUT` | Shifts every heap allocation by a seeded offset, so an address-dependent decision splits on demand instead of by luck. The other half of `DIVERGE_PROBE`. |
| `-DPATH_PROBE` | Pathfinding work per call. Showed one line to be 89% of a burst. |
| `-DPALETTE_LOG` | Separates "the game re-applied a palette" from "the game did nothing and the display changed the picture". |
| `-DINCURSION_TRIP_AOO_UNFIXED` | Restores the trip defect of inc-83dw -- `ProvokeAoO(e.EActor)` and no `c == this` guard -- so the measurement binary is the engine as it stood. The whole of `check_trip_aoo.sh`'s red side. |
| `-DINCURSION_OOB_PROBE` | Names the creature and code path behind each out-of-bounds map read. |

`docs/DEVTOOLS-AUDIT.md` carries a verdict on every one
of these, on two axes: did it settle something, and is it expensive to rebuild.
It also records the instrument that was deleted for failing a third test, which
overrides both — an instrument that answers confidently about the wrong thing
costs more than no instrument. Read that entry before adding one of your own.

### Build and release

| File | The question it answers | Status |
|---|---|---|
| `package_macos_app.sh` | Produces `Incursion.app` that Gatekeeper approves, inside a draggable disk image. | BUILD INFRASTRUCTURE |
| `package_macos.sh` | Produces `dist/Incursion-macOS-arm64/`, a plain folder with the game and its data. | BUILD INFRASTRUCTURE |
| `require_clean_tree.sh` | Refuses to package a working tree with uncommitted tracked edits and prints the HEAD commit being packaged. Called by every `tools/package_*.sh` before it builds; `INCURSION_ALLOW_DIRTY=1` warns and proceeds deliberately (inc-iezk). | BUILD INFRASTRUCTURE |
| `app_launcher.c` | The bundle's entry point. Redirects the game's single read-write directory to `~/Library/Application Support/Incursion/` so nothing writes inside the signed bundle. Compiled by `package_macos_app.sh`. | BUILD INFRASTRUCTURE |
| `setup_notary.sh` | Stores the notarisation credential in a mode-600 file so a release can be cut from a non-Terminal shell. Run once, by hand. | BUILD INFRASTRUCTURE |
| `sync_issues.sh` | Publishes every bead labelled `public` to the Issues tab, so a stranger about to report a bug sees it already filed. A bead labelled `mirrored` gets its state reconciled and its title and body left alone, because somebody outside wrote that issue. Reads the live bead database on this machine; `SYNC_REPO` retargets it at a throwaway repository. See "The ones you must not run casually". | PUBLISHES OUTWARD |

`package_macos.sh` is not superseded by `package_macos_app.sh`. They produce
different artefacts for different reasons: a bare executable in a folder cannot
be assessed by Gatekeeper at all, and a notarisation ticket cannot be stapled to
one (`package_macos_app.sh:5-13`).

### The AC8 pressure driver (inc-cjos0)

Not checks: they run two real branches of a case through the real landing path in a scratch repository under
`logs/phase8/d2/` and never touch this repository, the real beads database or `~/Games/Incursion`. Case designs:
`logs/phase8/ac8-cases.md`.

| File | What it does |
|---|---|
| `pressure_numbers.sh [case ...]` | Each case (`tools/pressure/cases/<case>/`: `A.patch`, `B.patch`, optional `P.patch` and `witness.sh`, `expect`, `routes`) through each of its routes; prints `AC8 <case> route=<R> result=<PASS\|FAIL\|UNMEASURED> <reason>` and writes `logs/phase8/d2/results.md`. Minutes per route: a full landing builds (about 20 s once the C++ is compiled in parallel); a side landing that is not scored runs the source checks only. |
| `pressure/scratch.sh` | `make <dir>` snapshots this tree as P on `master` in a fresh git repository (plus branch `inc-pu6v`, a fake `bd`, merge drivers, `.beads/hooks`); `baseline` builds it and records every fixture's field values. |
| `pressure/route.sh` | Routes M (bead to master), E (master into the epic through a merge bead), G (epic into a god branch, then back), H (hand merge with `--no-verify`, then a build). Real `worktree.sh` and `finish_bead.sh`; the landing gate is replaced by `oracle.sh`. Commits the unchanged mover's diff and retries once when a landing needs it. Landing kinds (owner ruling 2026-11-08, build only where a save is loaded): side A on master is `full` only when the case has `plant.A` or `plant.P`; side B on the epic is `source` and a `plant.B` is skipped and named in the verdict; every merged landing (the merge bead on E, B on M, the god landing on G, every landing of R after the first merge) is `full`. P's baseline is recorded once per `pressure_numbers.sh` invocation and shared by tree hash. |
| `pressure/oracle.sh` | The per-case landing gate. `INCURSION_PRESSURE_LANDING=source` (set by `route.sh`) runs defdups, stored and savenames only (field names needs a binary); the default `full` runs: build (a tree whose C++ sources hash like one already built, `pressure/srchash.sh`, reuses that binary from `INCURSION_PRESSURE_BINCACHE` and recompiles only the module, `INCURSION_MODULE_ONLY=1`), the three name and value checks, `check_field_names.sh`, every fixture load compared with the frozen master's field values, then the case's own witness. A fixture load the engine refuses with a line matching the case's `refuse <regex>` counts as a refusal of that landing, not as "could not measure". |
| `pressure/resolve_conflict.py` | Resolves the deliberate git conflict of a `-conflict` case from `<case>/resolve/<path>`, one file per conflicted path holding the text that replaces each conflict hunk in order (hunks separated by a `@@@ next hunk` line). A conflict with no resolution file, a resolution for a path not in conflict, a wrong hunk count or a leftover marker fails the case. `route.sh` calls it for the merge bead and, for a case with a `resolve/` dir, before every landing. `--selftest` proves it. |
| `pressure/srchash.sh` | `srchash.sh <tree>` prints the hash of every input of the C++ compile (`src/`, `inc/`, `compat/`, `build_macos.sh`, `lib/dispatch.h`, the two generators). Equal hash, same binary. |
| `pressure/field_values.sh`, `compare_values.py` | The observer (`check_field_values.sh` proves it can fail). A member that holds a typed-family value prints the number and the name the current build gives it (`nature=251(AC8_RACE_A)`, `Inv[3]=...(@SL_HELM)`), so a change of meaning is a `changed` line. `compare_values.py` accepts four bookkeeping differences and no others, each under its own word and each narrow (`--selftest` plants a real change of the same field kind and needs it to fail): `rowlen` (a `<x>Row` uint that grew; every cell is still compared by (row, column)), `migrated` (`Game.Migrations` gained names, lost none), `newslot` (an array slot `0(?)` that now reads `0(@NAME)`), `renamed` (a `rename <scope> <old> <new>` row of the landed tree's `tools/retired_field_names.txt`, which `oracle.sh` passes in `INCURSION_PRESSURE_RENAME_FILE`: old name before, new name after, same kind and value). |
| `pressure/content_check.sh` | `content_check.sh <tree> <content-dir> <out-dir> [<fixture-values-dir>]` loads each kept content save in a built tree and compares it with the value file its planting build recorded; a `changed` or `missing` line fails a save planted on master. A save is loaded only in a tree that holds the commit that planted it (`<tag>.commit`, kept by `route.sh`; `selftest_content.sh` proves the rule); otherwise it is skipped and the line says so. Called by `oracle.sh`. |
| `pressure/plant.sh` | `plant.sh <bin-dir> <fixture.sav> <spec> <out.sav> <out-values>` loads a fixture through the real reader, applies a spec of symbolic-name lines (`status`, `item`, `known`, `spell`, `feat`, `skill`, `attr`, `roll`, `sacval`, `xp`, `resave`, `option`, `var`, `field`; `INCURSION_PLANT` in `src/Dump.cpp`; the growth verbs are listed below) through the game's own calls, writes a NEW save with the real writer and records its values. A case dir's `plant.P` (planted by P's own build before any landing, scored on every landing), `plant.A` / `plant.B` (and `plant-fixture`) feed it; the oracle plants on the landing, keeps the save, and every later landing loads it and compares (scored only for a landing on master). |

A case directory may hold `expect.<ROUTE>` (`expect.G`, `expect.E`, ...): it replaces `expect` for that route, so a case can work on M and E and refuse on G. A `var` plant line takes an owner name with spaces: `var Dance of Ruin ac8_middle 17`. `resave` changes nothing: the real writer re-saves, so a staged field a side adds is written with its declared value, and the content compare then observes it by value after the merge. `known <item resource name> <KN_A|KN_B>` sets Item.Known of an item planted by an earlier `item` line. `option` stays skipped: options live in Options.Dat, not in a save. `roll`, `sacval` and `xp` write an hpRolls/manaRolls cell, a SacVals cell and the XP, each refused outside the arrays of the build. The observer prints those row arrays by (row, column), the last two SacVals columns as `total` and `max`, so a limit that grew moves no cell it keeps. `plant.sh` follows a rename: when `INCURSION_PRESSURE_RENAMES` names `old>new`, the tree declares `new` and not `old`, every whole-name `old` in the spec becomes `new` (`pressure/plant_rename.py --selftest` proves it). The D4 case directories `N01`-`N20` (and the extra `N05-conflict`, `N06-*`, `N13-neg`, `N14-rev`, `N17-same`) follow the same designs. The D4 case directories (`F01`-`F13`, `S01`-`S11`, `S03-neg`) follow the designs in `logs/phase8/ac8-cases.md`.

The growth cases `G01`-`G32` (and the textual-conflict forms `G23`, `G27-conflict`, `G28-conflict`, next to the slot forms `G23-slot`, `G27`, `G28`) follow `logs/phase8/ac8-growth-cases.md`: both sides add content in every space, and every master save must still load. What they added to the driver:
`feat` and `skill` plant lines are refused (exit 2 naming the line) when the name has no row in the feat or skill table (`FT_FIRST`, an anchor with no `FeatInfo` entry, planted a save that `-dump` could not load). Planting verbs by resource name: `monster`, `feature`, `terrain`, `region` (a cell beside the player), `template <name> @ <monster>`, `target <TargetWhyType name> @ <monster>`, `god <name> favour|anger|flags <v>`, `dungeon <name> <depth>`, `class`, `race`, `flavor <effect> @ <flavour>`, `ability <CA_NAME> <v>`, `slot <SL_NAME> @ <item>`, `monkills <MA_NAME> <n>`, `iflags <item> <IF_NAME>` and `varrid <owner> <name> @ <resource>` (an rID script variable: the way a pool no save field holds, such as Text, Artifact, Behaviour, Domain or Encounter, is observed); `status ... src=<SS_NAME>` sets the source. The observer now prints every script variable as `Game.ScriptVariable <owner>.<name>` with an rID variable by resource name, so a variable is compared by meaning and not through the segment's blob hash.
A case directory may hold `grows-module` (the case adds resources; a `renames` file also tolerates the shape lines, since a rename or retirement changes the module: `compare_values.py` then lets the module-shape lines of the data segment differ, printed `shape`, but never a pool or variable count that shrank) and `renames` (`old>new|old>new`: a resource value naming `old` before and `new` after is the same resource, and a script variable `old.<name>` is compared with `new.<name>`, printed `ownerren`). `route.sh` sets `INCURSION_PRESSURE_GROWS` and `INCURSION_PRESSURE_RENAMES` from them. Route `R` (G32 only) runs repeated merges: bead A on master, B on the epic, a god bead forked from the epic, master merged into the epic, A2 on master, master merged into the epic again, then the epic merged into the god bead and landed (`A2.patch`, `C.patch`, `mover-named.2`, `plant.A2`, `plant.C`). Resource cases put their resources in `lib/landed-inc-<case><a|b>.irh` (the bead ids the routes use) with an include line in `lib/landed.irc`, the real landing path.

### Not scripts

| Path | What it is |
|---|---|
| `keys/*.keys` | Key scripts read by both backends. `headless.sh` uses the full POSIX harness format; the SDL build uses only the shared movement subset. `keys/trailer-demo.keys` demonstrates SDL movement, `@pause` and `@quit`. Read the header of a script before using it. |
| `gates/dive-depth-<d>.baseline` | The committed regression baselines, one per depth 2..10, recorded with `SOAK_CHAR=orc-barbarian-seed1-gate tools/gate_record.sh tools/keys/dive-depth-<d>-play.keys 40 1`: each session builds its character from that `.char` with the session seed, because an extra creation prompt on some seeds ended sessions in creation (exit 6; inc-nch.5). The baseline's `char` field makes `gate_compare.sh` do the same. `gate_record.sh` overwrites one. Full baselines play with `gates/soak-Options.Dat` (animation Fast). |
| `gates/landing/dive-depth-<d>.baseline` | The landing gate's baselines: 10 sessions, seeds 1..10, same format as the full ones, played with `gates/landing/Options.Dat` (animation None), so they come from their own soak. Re-record both sets together: `tools/gate_record.sh tools/keys/dive-depth-<d>.keys 40 1` (full), then `tools/gate_record.sh --landing tools/keys/dive-depth-<d>.keys` (landing). |
| `gates/Options.Dat` | The pinned settings file every gate run plays with. Committed on purpose. |
| `gates/Options.Dat.md` | What is in that settings file and why. |
| `fixtures/options-*.dat` | Frozen, dated settings files that scripted checks select explicitly. |
| `fixtures/chars/<name>.char` | One character a check loads with `INCURSION_LOAD=<name>` instead of re-rolling him: the committed text of every choice that made him. `fixture_cache.sh` builds it into `logs/fixture-cache/`. See `fixtures/README.md`. |
| `fixtures/specimens/` | Frozen old `.sav` files kept as files: checks that read old-format bytes, and checks that wait for a map builder (bead inc-9s4u0). |
| `fixtures/README.md` | Origins, differences and immutability rule for the settings fixtures, and what a character fixture is, how to use one, and how to make or regenerate one. |
| `__pycache__/` | Python bytecode. Untracked build litter. |

---

## 7. Running the checks

There is no runner, no Makefile and no CI. Run them by hand, in this order.

### Tier 1 — safe from a clean clone, no build, seconds each

These read source or text and compile nothing that needs the game to have been
built.

```sh
tools/check_dequ_dice.sh # Declared A_DEQU dice must roll without tripling (inc-m2zi AC8).
tools/check_dequ_dc.sh # Only the four named SRD A_DEQU monsters retain DCs (inc-m2zi AC8).
tools/check_fire_hardness.sh # Ordinary combustible materials lose fire hardness; enchanted materials keep it (inc-m2zi AC8).
tools/check_item_hardness.sh # Every Item gets modifiers once, after preserving immunity (inc-m2zi AC8).
tools/check_item_owner_resist.sh # Gear inherits blanket soak/rust defences and otherwise only flagged grants (inc-w26h).
tools/check_gear_protection_roster.sh # The whole EF_PROTECTS_ITEMS ruling table: 36 flagged effects, 22 wearer-only grants, the two general rules (inc-w26h).
tools/check_xprint_tokens.sh    # Literal __XPrint object-token vararg backlog (inc-upw.30).
tools/check_error_handling.sh       # greps src/*.cpp for the unbounded writes
tools/check_upstream_marks.sh       # reads src/, inc/ and docs/REPORTING-GATE.md
tools/check_api_arity.py            # reads inc/Api.h against the C++ headers
tools/check_virtual_override.sh     # reads inc/*.h and src/W*.cpp for a redeclaration that hides its base
tools/check_generated_merge.sh      # scratch Git merges: conflict with guard, both edits without it
tools/check_gate.sh                 # feeds gate_lib.sh made-up logs
tools/check_escape_sweep.sh         # greps src/ and inc/ for a C escape spelled /n
tools/check_natural_speed.sh        # reads lib/weapons.irh against inc/Defines.h
tools/check_comment_budget.sh       # sizes comment and _PROBE blocks in src/, inc/
tools/check_commit_lane.sh          # reads git log against the seven lanes
tools/check_readme_checks.sh        # tools/check_*.sh against the table in this file
tools/check_gate_membership.sh      # tools/check_* against their own gate markers
tools/check_bead_publish.py         # reads the bead database against git HEAD
tools/check_bead_new_gate.sh        # watches tools/bead_new.sh refuse an unfit bead
tools/check_shared_checkout_gate.sh # commits in a scratch repo against .beads/hooks/pre-commit
tools/check_pass_record.sh          # lands scratch beads through finish_bead.sh
tools/check_pycache_ignored.sh      # a Python check leaves the tree clean
tools/check_resume_gc.sh            # resume-note GC against a stub bd and a temp root
tools/check_kill_guard.sh           # does the subagent Bash kill guard hold? Run OUTSIDE any sandbox; sandbox-exec cannot nest
```

The FAST set is a subset of Tier 1 that a commit can afford to run every time.
A check joins it with a non-empty `# gate-fast: <reason>` line in its first 40
lines, in the same spirit as `# gate-serial:`; the marker does not change the
check's own `# gate:` tier. `tools/fast_checks.sh` globs `tools/check_*.sh` and
`tools/check_*.py`, and runs every marked check in parallel from the repository
root. There is no wall-clock limit (inc-rst61): a time limit made machine load
decide the verdict. The runner judges a check by the KIND of work it does. Six
kinds are expensive: a game run (`tools/headless.sh`), a build
(`build_macos.sh`), a git history walk with no bound (`git log`, `rev-list`,
`shortlog` without `-n`), a `sleep` that runs to completion, a `bd` call, and a
compiler call. The stand-ins in `tools/fast_probe/` record each kind. A check
that does one is refused with `EXPENSIVE (<kind>: ...)`, and so is a check that
names git, sleep, bd or a compiler by absolute path, because the stand-ins
cannot see that. The vetted list `tools/fast_checks.vetted` names the checks
allowed one kind; only the owner adds a line (`tools/check_fast_vetted.py`
guards it). `tools/fast_watch.py` watches progress instead of time: an alert
fires when a check shows no progress for `INCURSION_FAST_STALL` seconds
(default 5) or uses `INCURSION_FAST_CPU` seconds of CPU (default 50). A WATCHED
run (`INCURSION_FAST_WATCHED=1` in the environment; no other variable counts) appends an `ALERT` line to
`<worktree>/logs/fast-alert.log` and lets the check finish; every other run is
UNWATCHED, and at 5 times the limits the check stops with a `HANG` verdict and
a `HANG` line in the same file. A commit under Claude Code MUST therefore run
in the background with `INCURSION_FAST_WATCHED=1` in front of it, and a Monitor on `logs/fast-alert.log`. The runner exits 0
when all pass, 1 when any fails, hangs or is refused, and 2 when it finds no
fast check at all. A check that exits 2 is printed as `UNMEASURED` and does not
fail the run, matching the pre-commit rule that exit 2 warns and does not
block. It is called by `.beads/hooks/pre-commit` (from a bead worktree, a merge
commit included; `tools/repro_merge_commit_hook.sh` shows it refuse a merge that
brings a stored-value collision) and by `tools/finish_bead.sh` at STEP 3b,
before the gate; both skip it when `INCURSION_NO_FAST_CHECKS=1`. Run it by hand
as `tools/fast_checks.sh`; `tools/check_fast_checks.sh` is what watches it bite.

`tools/bead_new.sh` is not a check; it is how a bead should be filed.
It passes its arguments to `bd create`, then runs
`tools/check_bead_publish.py --bead <id>` on what it just filed, so an
undescribed or unclassified bead is caught by its author rather than by
whoever commits next. The pre-commit hook stays as the backstop, because a
wrapper only fires when somebody calls it.

`tools/resume_gc.sh` is not a check either; it is the `SessionEnd` and
`UserPromptSubmit` hook (`.claude/settings.json`) that garbage-collects old
`resume-YYYY-MM-DD-*` notes from bd memory. It deletes a note only at the end
of a session the user drove, and only one strictly older than seven days;
`tools/check_resume_gc.sh` is what watches it bite.

These tools prove themselves against known-bad input on demand:

```sh
tools/check_upstream_marks.sh --selftest
tools/check_api_arity.py --selftest
tools/check_virtual_override.sh --selftest
tools/check_headless.sh --selftest
tools/check_citations.sh --selftest
tools/check_escape_sweep.sh --selftest
tools/check_lz_uncompress.sh --selftest
tools/check_comment_budget.sh --selftest
tools/check_commit_lane.sh --selftest
tools/check_readme_checks.sh --selftest
tools/check_gate_membership.sh --selftest
tools/nightly_verify.sh --selftest
tools/check_lib.sh --selftest
tools/check_bead_publish.py --selftest
python3 tools/flickerscan_selftest.py
```

Run the self-test when you change the checker. A check that has quietly stopped
checking anything looks exactly like a check that passes.

`tools/check_citations.sh <document>` also belongs in this tier, but it resolves
citations against the git refs `upstream/master` and `origin/master`
(`check_citations.sh:171-172`). Fetch those remotes first, or it reports failures
that are only missing refs. It is read-only on git.

### Tier 2 — needs a compiler but no prior build

Each of these compiles what it needs, in a temporary directory, and cleans up.

```sh
tools/check_abi.sh                  # compiles src/AbiCheck.cpp
tools/check_logrotate.sh            # compiles src/ErrorLog.cpp standalone
tools/check_lz_uncompress.sh        # compiles lz_uncompress_selftest.c under UBSan
tools/check_ptr_sweep.sh            # compiles a five-line fixture
tools/check_strqueue.sh             # builds its own probe binary, then deletes it
```

`check_strqueue.sh:36-38` calls `./build_macos.sh` itself with
`OUT=incursion-strqueue`, so it costs a full build the first time. It removes
that binary afterwards (`check_strqueue.sh:96`). It copies the frozen
`fixtures/options-2026-08-22.dat` into its sandbox (`check_strqueue.sh:49`).

### Tier 3 — needs `BACKEND=posix ./build_macos.sh` first

```sh
BACKEND=posix ./build_macos.sh
tools/check_headless.sh             # run this one FIRST of the tier
tools/check_book_notimp_listing.sh   # a spellbook marks an unimplemented spell
tools/check_book_section.sh          # books get their own Books inventory section
tools/check_feat_toggle.sh
tools/check_book_stack.sh            # identical unidentified books stack; a different book does not
tools/check_buckler_size.sh          # Medium and enlarged Large buckler Balance penalty
tools/check_effect_reel_list.sh      # the effect reel lists every blast, globe, aura field and breath type
tools/check_dump_save.sh
tools/check_char_fixture.sh         # a built character still loads as himself
tools/check_load_corrupt.sh
tools/check_race_feats.sh
tools/check_ki_strike_live.sh
tools/check_weapon_immunity_live.sh
tools/check_two_fist_feats_live.sh
tools/check_sacrifice.sh
tools/check_natural_speed_live.sh
tools/check_quiet_lookup.sh
tools/check_script_map_read.sh
tools/check_script_loops.sh
tools/check_reveal_delete.sh
tools/check_resource_order.sh      # the compiled module keeps the order in tools/resource_order.ledger; an append or rename is green
tools/check_save_fail.sh
tools/check_skc6_blast_text.sh      # a magic touch's Damage line is clean; no abort
tools/check_stair_cycle.sh
tools/check_broken_door.sh
tools/check_store_scroll.sh
tools/check_symbol_autopickup.sh
tools/check_target_order.sh
tools/check_key_directives.sh
tools/check_menu_value.sh
tools/check_favour_int32.sh         # favour over 32767 no longer wraps negative
tools/check_pray_aid_int32.sh       # and still buys the aid the AID_CHART grants
tools/check_favour_awards.sh        # the five favour awards made in C++ reach the god
tools/check_sharp_senses.sh
tools/check_skill_manager_reset.sh
tools/check_stacked_abilities.sh
tools/check_summoned_feature_expiry.sh  # a timed summoned door vanishes when the stati elapses
tools/check_quality_item_magic.sh    # a +0 weapon with a quality counts as magical
tools/check_springblade_label.sh
tools/check_study_slots.sh           # Intensive Study (spellcasting) raises spell slots to the chart
tools/check_xp_penalty.sh
tools/check_xp_penalty_rule.sh
tools/check_prestige_profs.sh
tools/check_prestige_tables.sh
tools/check_alienist_live.sh
tools/check_align_lawchaos.sh        # law/chaos alignment drift mirrors good/evil
tools/check_align_coercion_play.sh   # the same fix under real play: a Neutral orc who states a Lawful desire prints "You are now Lawful Neutral."
tools/check_align_treachery_play.sh  # the same fix's Chaotic sign under real play: a Neutral elf who states a Chaotic desire prints "You are now Chaotic Neutral."
tools/check_align_leave_chaotic_play.sh # the same fix's Chaotic clamp under real play: a Chaotic orc who states a Neutral desire prints "You are now True Neutral."
tools/check_earthsinger_live.sh
tools/check_huntsman_live.sh
tools/check_loremaster_live.sh
tools/check_masterarcher_live.sh
tools/check_monster_memory.sh       # what the player has met, and what the game therefore tells him
tools/check_sentinel_live.sh
tools/check_underdark_live.sh
tools/check_wand_acid_type.sh       # residual acid burn damages a fire-immune victim
tools/check_lightmap.sh             # the light map: no light through walls, a carried light lights its bearer
tools/check_light_filter.sh         # light dims and shifts colour crossing an ice wall
tools/check_light_fog.sh            # light passes through fog, dimmed, and is not stopped by it
tools/check_cone_light.sh          # a bullseye lantern lights the 45-degree cone about its facing and turns on a move or an attack
tools/check_gnome_lantern_kit.sh      # a newly created gnome carries a bullseye lantern, not a brass one
tools/check_hide_carried_light.sh   # a creature carrying a lit source cannot hide
tools/check_hide_dynamic_light.sh   # a dynamic external light breaks hiding, with no static .Bright
tools/check_light_averse.sh         # light aversion bites in a dynamically lit cell, not a dim one
tools/check_shift_opcodes.sh        # a script `<<` shifts left, so a glowing creature's light keeps its colour
tools/check_inh_wasteful.sh         # a tome read over the inherent cap is wasted
tools/check_intensive_study_play.sh # Intensive Study's caster-level study raises Spell Slots to the chart, read off the sheet after a real level-up
tools/check_holy_undead.sh          # a Holy weapon smites undead that are not evil
tools/check_dequ_magic_hardness.sh  # a no-save A_DEQU bypasses a plain weapon's hardness, not a magical one's
tools/check_dequ_reach.sh           # a blow struck at reach now takes the equipment retaliation
tools/check_dequ_sunder.sh          # a sunder's retaliation lands on the striker's weapon, not the victim's
tools/check_dequ_owner_immunity.sh  # rust immunity keeps the owner's maul undamaged
tools/check_item_flag_protection.sh # flagged acid immunity keeps the owner's maul undamaged
tools/check_gear_spell_protection.sh # a spell's SIBLING clause protects the caster's gear; the flag is shared across clauses
tools/check_gear_item_exclusion.sh  # the wearer-only Amulet of Bile leaves the bearer's gear exposed
tools/check_gaze_reflect_message.sh # a reflected gaze names the gazing monster once, in a sentence that parses
tools/check_dungeonmap_bounds.sh    # a levitating character on the bottom level stays on it
tools/check_bolas_entangle_expiry.sh # STUCK from a thrown entangling weapon ends by itself
tools/check_tanglefoot_mount.sh     # tanglefoot catches the mount, not the rider on its back
tools/check_tanglefoot_stuck_expiry.sh # STUCK from thrown tanglefoot strands ends by timeout or when the strands vanish
tools/check_school_focus_menu.sh    # a school already focused on is off the School Focus menu
tools/check_school_focus_dc.sh      # School Focus (Illusion) raises the disbelief DC
tools/check_periodic_interval.sh    # a PERIODIC status effect fires every Val rounds, not Val-1
tools/check_inc_gatz.sh             # a Thing re-placed by a field event during a move is not linked at two squares
tools/check_inc_klenx.sh            # a mount thrown off mid-step keeps the square it lands on
tools/check_xp_drain.sh             # RestoreXP clears the drain once, not once plus a matching XP credit
tools/check_portal_reach.sh         # every portal shares one door-aware component; --prove-red shows it failing
tools/check_special_room_overlap.sh # the Parthenion never lands on the Ancient Library (depth 2)
tools/check_mana_regen_floor.sh     # the mana-regen floor starts high and falls with Concentration, not the reverse
tools/check_mana_regen_cast.sh      # the same fix under real play: cast, wait without resting, mana does not rise
tools/check_held_mana.sh            # a dropped buff releases its held mana, a recast holds once, healing spends
tools/check_multiply_noroom.sh      # Multiply must not re-place, initialise or heal a copy PlaceNear deleted
tools/check_undeath_to_death.sh     # Undeath to Death pools one (caster level)d4 of Hit Dice, fewest first, 9-HD cap, Will save
tools/check_undeath_to_death_pool.sh # the same pool short: fewest-first order, wasted remainder, 9-HD bodak cap
tools/check_divine_sacrifice.sh     # a level-independent five-dice menu, pay-per-round, low-HP skip, waiting bonus, 1 round per caster level, cancel
```

`check_gaze_reflect_message.sh` is the live twin of Tier 1's
`check_xprint_tokens.sh`. The static one counts vararg-consuming tokens in
source text; this one summons a bodak at a character carrying Gaze Reflection
and reads the sentence the reflection puts on the screen. Reverting the fix does
not merely reword that sentence -- the session dies inside `__XPrint` -- and
`check_lib.sh` fails a session the game killed, so the death is the
measurement.

The four `check_dequ_*` scripts, `check_item_flag_protection.sh`,
`check_gear_spell_protection.sh` and `check_gear_item_exclusion.sh` above are
the behavioural half of inc-m2zi and
inc-w26h; the five `check_dequ_dc.sh`-style scripts in Tier 1 are the static
half. Each drives one or two seeded sessions and reads the struck
weapon's own description page -- reached from the inventory with 'x' -- before
and after the blows. The last two add a second reading, because a RESIST is a
number rather than a yes or no: they read the hardness off the game's own
combat-numbers line, which `Item::Damage` prints AFTER adding the bearer's gear
resistance to it. Those two silver a magic warhammer for the ordering
`Item::Damage` used to have: a no-save A_DEQU sets `ignoreHardness` on a plain
item (`src/Fight.cpp:4118`), and the bearer's grant was added before the bypass
emptied it, so a resistance was unmeasurable on ordinary gear. inc-kapn
inverted that -- the bypass now empties only what `Hardness()` returned -- and
`check_gear_bypass_survives.sh` measures a resistance on a plain iron maul. The
warhammer stays because its silvered 12 is a hardness the creeper's 3d6 can
still beat, which is what makes the mutation bite. `check_dequ_magic_hardness.sh` runs two sessions, because
every retaliation that lands on the character rather than on his weapon costs
him 2d4 hit points and a level-one orc cannot pay for both halves in one life.

Run `check_headless.sh` before the rest of the tier. They all drive
`headless.sh`, and if the harness itself is broken their results are
meaningless.

`check_natural_speed.sh` is Tier 1, not Tier 3: it reads `lib/weapons.irh` and
`inc/Defines.h` and runs nothing. Its live twin,
`check_natural_speed_live.sh`, is the one that needs a build.

`check_sacrifice.sh` runs three sessions, not one, and each later one is the
point: `sacrifice-wildcard.keys` proves the changed row now matches,
`sacrifice-goblinoid.keys` proves a row that already matched still behaves
identically, and `sacrifice-aiswin.keys` proves the rows BELOW `MA_ALL` are
read at all. Without the second, the check cannot tell a fixed wildcard from a
loop that matches everything. Without the third, it cannot see a loop that
stops one row too early.

`check_load_corrupt.sh:47-58` prefers `./incursion-ubsan` when it exists and
falls back to `./incursion-headless`. It refuses an `./incursion-ubsan` when a
file in `src/` or `inc/` is newer, because that binary would test old code.
Build the sanitizer variant with the recipe at `build_macos.sh:179-180` if you
want the stronger run.

### Tier 4 — needs an artefact you built on purpose

```sh
tools/package_macos.sh      && tools/check_package.sh dist/Incursion-macOS-arm64
tools/package_macos_app.sh  && tools/check_app.sh dist/Incursion.app
```

`check_layout.sh` also sits here. It needs `lldb` on `PATH` and a probe build
(`check_layout.sh:61`, `:65-66`):

```sh
EXTRA_CXXFLAGS=-DDIVERGE_PROBE OUT=incursion-probe BACKEND=posix ./build_macos.sh
tools/check_layout.sh 3 tools/keys/dive12.keys
```

`check_layout_sweep.sh` sits here too, and builds that probe for you:

```sh
tools/check_layout_sweep.sh              # 12 seeds across four key scripts
tools/check_layout_sweep.sh --no-build   # reuse the probe binary already here
tools/check_layout_sweep.sh --selftest   # stubbed, seconds, needs no build
```

`check_libtcod_mode_change.sh` sits here as well. It links the vendored libtcod
archive that `./build_macos.sh` leaves at `build/libtcod_local.a`, and it is the
only check that needs a real display. Read the warning below before you run it.

```sh
./build_macos.sh && tools/check_libtcod_mode_change.sh
tools/check_libtcod_mode_change.sh --selftest   # proves the harness can fail
```

### Tier 4b — Docker, the only Linux this machine can reach

This project has no Linux host, so the checks that measure x64 Linux live here.
Docker on this arm64 Mac runs linux/amd64 containers, which execute real x86-64
code. Each builds a distro image on first use and reuses it after; the first run
of each costs minutes under emulation.

```sh
tools/check_linux_build.sh       # both backends build and a seeded run plays
tools/check_linux_save_roundtrip.sh          # a save round-trips (both distros)
tools/check_linux_save_roundtrip.sh --distro arch   # just one
tools/check_gcc_o2_char_create.sh            # the GCC -O2 creation path is clean
```

`tools/linux_run.sh` is the runner those checks sit on. It takes any key script,
an optional save to load, a distro and a compiler, and leaves the run's `save/`
and `logs/` on the host under `logs/linux/runs/` -- outside the cached tree, so
a later rebuild never deletes an earlier run. It keeps one exported, BUILT tree
per distro+compiler at `logs/linux/<distro>-<cc>/src`, rebuilt only when the
tracked content's hash changes, so a second launch does not pay for the build
again; the build's own output is written to `logs/linux/<distro>-<cc>/build.log`
and its last 30 lines are printed on failure.

```sh
INCURSION_OPTIONS=tools/fixtures/options-2026-08-22.dat \
    tools/linux_run.sh [--distro debian11|arch] [--cc clang|gcc] \
        [--load <save>] [--name <run>] <keys> [seed]
```

`tools/linux_docker.sh` holds the image-build and tree-export logic
`check_linux_build.sh` and `linux_run.sh` share; it is sourced, never run.

### Tier 5 — the gate, which needs a baseline

```sh
tools/gate_compare.sh               # re-runs every recorded baseline
```

`tools/nightly_verify.sh` runs this for you: since 2026-09-11 the soak sits with
the builds, so a full run costs its minute and reports a regression in the shape
no single check can -- a complaint appearing in several sessions at once, fewer
sessions reaching a map, more deaths or freezes.

`tools/gates/dive-depth-<d>.baseline` (d = 2..10, one session per depth) is committed, so a clone can run `gate_compare.sh`
without recording anything. Each baseline names the character fixture it was recorded with (`char` field, `orc-barbarian-seed1-gate`), and `gate_compare.sh` plays the same one (inc-nch.5). Do NOT run `gate_record.sh` unless you mean to
replace a baseline — see below.

### Where each check runs: the landing gate and the nightly

The tiers above say what a check needs. The `# gate:` marker near the top of
each check says when the gate runs it (inc-t3iu):

| Marker | What it is | A landing runs it | The nightly runs it |
|---|---|---|---|
| `cheap` | no build, no play, seconds | yes | yes |
| `smoke` | plays the game briefly | yes | yes |
| `live` | plays the game | only when the bead adds or changes the check's file | yes |
| `none <reason>` | not for the gate | no | no |

A landing (`tools/finish_bead.sh`) runs `tools/nightly_verify.sh --landing`:
the cheap tier, both macOS builds, the soak, the `smoke` checks
(`check_headless.sh`, `check_char_fixture.sh`) and the bead's own changed
`live` checks. The Linux cross-build and the layout sweep do not run there.
The nightly run executes the full set with `--record`, which now also runs and
records the Linux cross-build, the layout sweep and the soak.

After `--record`, the nightly runs `tools/nightly_bisect.sh`. For a check that
passed on its last good night and fails tonight, it halves the `--no-ff`
landings on master between the two commits, re-runs the check at the named
landing and at the commit before it to rule out a flaky result, then builds
tonight's tip with that landing reverted to look for a second cause (at most
three). It files a bead per named landing through `tools/bead_new.sh`
(`public` when the landing changed `src/`, `inc/` or `lib/`, else `internal`),
or notes the duplicate the Jev judge finds. Its records and report live beside
`$NIGHTLY_VERIFY_STATE`: `nightly-results/`, `nightly-last-good.tsv` and
`nightly-bisect/<date>.md`. `INCURSION_BISECT_BUDGET` (default 5400 s) caps it.
`tools/check_nightly_bisect.sh` proves it on a throwaway repository.

### The ones you must not run casually

**`tools/check_distant_light_vision.sh` and `tools/check_nonnormal_invariant.sh`
are A/B checks that build both sides themselves.** Each one runs
`git worktree add --detach` for the before ref and the after ref
(`check_distant_light_vision.sh:102`, `check_nonnormal_invariant.sh:55`), builds
`BACKEND=posix ./build_macos.sh` inside each, and on exit runs
`git worktree remove --force` and `git worktree prune`
(`check_distant_light_vision.sh:48-59`, `check_nonnormal_invariant.sh:42-45`).
So they cost two full builds, not one run, and they touch this repository's
worktree list. They belong to Tier 3 by what they measure and to this section
by what they cost. `check_nonnormal_invariant.sh` sweeps seeds 1-10, so budget
for it accordingly. `tools/check_light_averse.sh` is milder but not free: if
`./incursion-headless` is missing it builds one itself (`check_light_averse.sh:27`)
instead of reporting INCONCLUSIVE.

**`tools/check_abs_path.sh` runs the real game from the repo root, and moves the
live `Options.Dat` aside.** Verified: `check_abs_path.sh:22-27` renames `Options.Dat` to
`Options.Dat.checktmp` and installs an `EXIT` trap to move it back; `check_abs_path.sh:32` runs
`./incursion` in the background from the repo root, and `check_abs_path.sh:34-35` sleep 8 seconds
and kill it. Two consequences. First, the game resolves the repo root as its own
directory, so it reads and can write the owner's real `save/`. Second, if the
script is killed with a signal the trap cannot catch, the live `Options.Dat`
stays parked at `Options.Dat.checktmp` and the game starts with defaults next
time. Recover by renaming it back. Do not run this while anyone is playing.

**`tools/check_libtcod_mode_change.sh` takes over the screen.** Its third phase
opens a real fullscreen window, because that is the only way to read the flag
and the copy rectangle libtcod uses for a fullscreen console; a key script
cannot reach the Alt-Enter branch and `@shot` photographs the console surface
before the faulty copy, so neither can see this defect. The window lives for
well under a second and the check closes it, but it steals focus while it is
up. Do not run this while anyone is playing, and do not put it in the ratchet.

**`tools/sync_issues.sh` WRITES TO A PUBLIC ISSUE TRACKER.** It sends every
bead labelled `public` to the Issues tab of
`networkingguru/incursion-roguelike`, creating an issue for each one that has
none and updating the rest. Creating a few hundred issues is not something you
can quietly undo: GitHub lets you close an issue, never un-file it, and
everybody watching the repository gets the mail. Run `tools/sync_issues.sh
--dry-run` first, always. Point `SYNC_REPO` at a throwaway repository to
rehearse. `tools/check_bead_publish.py` decides what the word `public` means,
and it is documented under "Every bead carries `public`, `internal` or
`mirrored`" in `AGENTS.md`.

A bead labelled `mirrored` is the exception the script makes for a report
somebody outside filed: it syncs the open or closed state of that person's
issue and never writes its title or body. Do not relabel a mirrored bead
`public` to get it published — that publishes this project's text over the
reporter's own words.

**`tools/gate_record.sh` OVERWRITES a committed baseline.** Verified:
`:37-38` build `OUT="$ROOT/tools/gates/$NAME.baseline"` from the key script's
name, and `:71-80` truncate that path with `>`. The default key script is
`tools/keys/dive.keys` (`gate_record.sh:21`), so a bare `tools/gate_record.sh` writes a new `tools/gates/dive.baseline`; the committed baselines come from `tools/keys/dive-depth-<d>-play.keys` (written by `tools/make_dive_short.sh`, which also writes `dive-depth-<d>.keys` = `chargen.keys` plus the play file) and `SOAK_CHAR=orc-barbarian-seed1-gate tools/gate_record.sh tools/keys/dive-depth-5-play.keys 40 1` replaces
`tools/gates/dive-depth-5.baseline` (inc-nch.5: the fixture replaces creation keystrokes, since an extra creation prompt on some seeds ended sessions in creation, exit 6; the new header compares old and new per seed). Record a baseline only from a build you believe in:
a baseline taken from a broken build makes the gate defend the breakage
(`gate_record.sh:13-14`). `git diff tools/gates/` afterwards, always.

---

## 8. Two checks were repaired on 2026-08-17

This section exists so nobody describes their old behaviour.

**`check_upstream_marks.sh` now runs three passes, not one.** Pass 1 is the
original: every well-formed `upstream:` marker states its four required things
and its tracking id reaches the table in `docs/REPORTING-GATE.md`
(`check_upstream_marks.sh:12-15`). Pass 2 is new and FAILS on a MALFORMED
marker — a comment shaped like a marker whose tag is not spelled as the
documented `upstream: ` and is therefore invisible to
`grep -rn "upstream:" src/ inc/`. `src/rle.c:270` and `src/lz.c:500` both wrote
it as `upstream (inc-l0t, Traced, not sent):` and were skipped in silence for
months (`check_upstream_marks.sh:17-23`). Both of those two sites are now spelled correctly, so reading
them today shows the fix and not the defect; the check is what keeps the next
one from happening. Pass 3 is new and checks the REVERSE direction: for every
row, at least one of the files it names as the fix site must carry a marker
mentioning that row's id, because the house convention is one mark at the
primary site (`check_upstream_marks.sh:36-40`, `:46-51`). Pass 3 WARNED rather than failed until
2026-08-23, because two rows were unmatched and resolving them is a provenance
judgement, not this script's call. Both were settled that day (bd inc-6s5), so
the pass now FAILS and `--strict` is the default (`check_upstream_marks.sh:70-76`,
`:102-108`). The flag is still accepted and does nothing, so an older caller does
not break (`check_upstream_marks.sh:75-76`). `--selftest` proves the detectors still
detect (`check_upstream_marks.sh:90`), and since 2026-08-23 that includes pass 3
itself: a synthetic table with one unmatched row, one matched row, one row
naming a file that is not there, and one row naming two files of which only one
carries the marker must produce exactly one WARN, one FAIL and no word about
either matched row.

**`check_api_arity.py` now has a checked-in baseline and can fail.** It used to
return 0 on every path, printing two MISALIGNED slots and exiting green, so
anything running it as a gate got a pass no matter what happened
(`check_api_arity.py:53-56`). It now compares what it finds against a `BASELINE`
dictionary held in the script itself at `:111`. Three outcomes
(`check_api_arity.py:58-61`):

- a MISALIGNED slot IN the baseline — reported as KNOWN, tolerated;
- a MISALIGNED slot NOT in it — FAIL, a new defect or a real change;
- a baseline entry that no longer misaligns, or whose types moved — **also
  FAIL**, because a stale suppression is how a gate rots.

The exit codes are 0 clean, 1 a failure of any of those three kinds, 2 the tool
could not parse `inc/Api.h` and so examined nothing
(`check_api_arity.py:72-77`). `--selftest` exercises all four branches with no
framework and no fixtures (`:369-370`, `:392-401`). Note the tool's own stated
limit: about a fifth of the declarations — 94 of 460 — find no C++ declaration
its parser can match, so a clean run is not a clean bill of health
(`:66-70`).

---

## 9. Known gaps in this directory

- **The issue ids in these headers cannot be resolved from a clone.** Count them
  with:

  ```sh
  grep -rhoE "inc-[a-z0-9]{3}(\.[0-9]+)?" tools/ \
      --include='*.sh' --include='*.py' --include='*.keys' --include='*.c' |
      sort -u
  ```

  That returns 52, of which 6 are self-test fixtures (`inc-000`, `inc-aaa`,
  `inc-abc`, `inc-bbb`, `inc-ccc`, `inc-ddd`), leaving 46 real ids. The
  tracker's export `.beads/issues.jsonl` is neither present nor tracked
  (`git ls-files .beads/`). Run `bd show <id>` on a machine that has the local
  Dolt database, or the reasoning behind the harness is unreachable.
- **The run directories these headers cite do not survive a clone either.**
  `logs/` is gitignored (`.gitignore:29`), so every `logs/gate/...` citation is
  a pointer to one machine. Committed evidence lives under `docs/evidence/`.
- **There is no runner.** No Makefile, no CI, no `check_all.sh`. §7 is the
  substitute. Adding a runner is deliberate scope for a later change, not an
  oversight to fix in passing.
- **One key script's assertion has no automated check.**
  `tools/keys/dragonkin-ration.keys` cited a `tools/check_dragonkin_ration.sh`
  that has never existed. Its header is corrected; the assertion is still
  enforced by a person reading the dumps.
- **§6 is a curated guide, not a complete inventory.** It names 62 of the 187
  `check_*.sh` in the tree, and §7's tiers name 54; the rest are real checks
  that no page here lists. §6 documents the harness, the gate and the checks
  worth reading, because a row is only worth writing when someone has read the
  script. Counted 2026-09-04: `ls tools/check_*.sh | wc -l` against the scripts
  named in §6 and §7.
