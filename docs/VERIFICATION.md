# Verification

This project uses local, deterministic verification instead of hosted CI. This
page states the rule, names the tools that carry it out, and says what the method
cannot prove. The short public form is in `README.md` under "For developers".

## The rule

Every change that alters behaviour follows five steps, in this order.

1. **Add or update one check.** It defends the new behaviour and nothing else.
   Put it in `tools/` as `check_<subject>.sh`, and give it a header that says
   which defect it defends.
2. **Prove it goes red.** Mutate the fix, or the check's own oracle, rebuild, and
   watch the check fail. A check that has never failed has never been tested.
   Record what you mutated and what the failing run printed.
3. **Rebuild every target the change reaches.** `./build_macos.sh` and
   `BACKEND=posix ./build_macos.sh` are separate `main()`s. A change can break
   one while the other compiles.
4. **Run the check and the gate.** `tools/finish_bead.sh` runs the landing
   gate, `tools/nightly_verify.sh --landing`; `--compare` runs the full set.
5. **Record it.** The commands, the mutation and the result go in the commit body
   or in the bead the commit names.

Step 2 is the step that gets skipped, and it is the step that matters. Steps 1,
3, 4 and 5 prove that a check passes. Only step 2 proves the check is measuring
anything.

## A check must not depend on the seed

A seed MUST NOT be able to make a check fail. Appending one resource to
`lib/*.irh` moves the random stream, so every pinned seed then plays a different
game. A check that reads anything the seed decides breaks on that landing, even
when no behavior changed. On 2026-10-22 four landings broke 15 checks this way,
and none of them was a regression. A different seed is not the fix, because the
next append moves the stream again. The fix is to make the check fix every fact
it reads.

Design the check before you write it. List every fact the check reads: the
character, the world, each roll the scenario turns on, and any text it matches.
Name the control that fixes each fact. Put the list in the check's header, one
line per fact, under the line that names the defect:

    # fact: character -- fixture orc-barbarian-seed1-opt0822
    # fact: rust monster beside player -- wizard Monster Summoning
    # fact: monster's Reflex save fails -- INCURSION_FORCE_SAVE_ROLL=1

A fact with no control in the catalog below is a hole. Close the hole first:
file the missing hook, or choose a different scenario. Do not write the check
around the hole. A check that reads a fact its header does not list depends on
the seed. `tools/check_fact_lines.py` refuses a commit, on any branch, that adds
or changes a `tools/check_*` file whose fact lines break this rule.

**The controls catalog.** Use these to fix a fact. A row marked *none* is a
known hole.

| Fact | Control |
|---|---|
| Character: race, class, stats, kit, name | Load a fixture: `INCURSION_LOAD=<name>`, where `tools/fixtures/chars/<name>.char` holds every choice that made the character (54 exist). `tools/fixture_cache.sh` builds the `.sav` into `logs/fixture-cache/` and `tools/headless.sh` copies it into the run. A state reached after creation belongs to the check: it includes a `tools/keys/setup-<name>.keys` script. `tools/fixtures/README.md` says how to add a fixture or a decision. No wizard command sets stats. |
| Attribute scores, when the check MUST generate the character in the run (a fixture cannot go red on a chargen-time mutation) | Point Buy: on the attribute screen press `p` ("Abort to Point Buy", src/Create.cpp:2316) and buy fixed scores. Every attribute starts at 8 with 75 points under the frozen options (`options-2026-08-22.dat`); in the keys, RIGHT raises the highlighted score by one, DOWN moves to the next of STR DEX CON INT WIS CHA LUC, ENTER leaves the screen after every point is spent, and `y` answers "Are these your final stats?". The race then adds its modifier to the score shown. Example: tools/keys/necro-undead-pool-necro.keys. |
| A non-proficient armor in a starting kit | `INCURSION_KIT_GRANT=<item name>` (`src/Create.cpp`). Character creation adds that item to the starting kit as a perk item, before the kit is arranged. An unknown name logs an Error and adds nothing. Used by tools/check_kit_arrangement.sh. |
| A monster's position and actions during a scene | `INCURSION_RESCAN_HOLD` (inc-pd5xn): monsters stay put and act not, while perception and rescan still run. |
| A monster where you need it | Wizard menu, "Monster Summoning". Clear the level first with "Genocide Everything". |
| Summoned monster's gear | `INCURSION_SUMMON_NO_GEAR=1` (`src/Debug.cpp`). A monster made by the wizard "Monster Summoning" gets no starting Gear (no weapon, armor or items), so its blows do not vary with random enchantment. Other monster creation is untouched. Used by tools/check_feed_upon_pain.sh. |
| An item | Wizard menu, "Item Acquisition". |
| Fire damage to the worn armour | Wizard menu, "Burn Worn Armour" (`src/Debug.cpp`). A fixed 10 points of fire, sent with no actor and no random number, so the item's hardness and a quality's immunity count. Used by tools/check_quality_self_immune.sh. |
| Terrain | Wizard menu, "Change terrain type"; or a probe that builds the map (`INCURSION_RUNTO_STAGE`; mode `R`: a sealed, lit, cleared corridor of chosen length at a fixed origin, with one sealed pocket, inc-pd5xn). |
| Depth | Wizard menu, "Ascend / Descend Depth". |
| A known spell | Wizard menu, "Learn Any Spell". |
| Character level | Wizard menu, "Wizard Mode Switches", "Free Advancement" set to YES; then G on the character sheet gains one level. It passes no turns. The level-up menus (feat, attribute, spells) are fixed by the fixture; the hit point roll is not, so do not assert on hit points. |
| A god's favor | Wizard menu, "Set Favour" (`src/Debug.cpp`), then the god's name and the number. Only on the pantheon epic `inc-pu6v` until it lands. Crossing several favor ranks at once opens one message box per rank; close them with `@while "#------" SPACE`. |
| A lit square | A scratch-module driver calls `m->NewField(FI_LIGHT,x,y,1,...)` on the square (the call Call Light makes). It passes no turns, and the square reads brightness 255. |
| Attack roll (d20) | `INCURSION_LOF_FORCE_ROLL` (`src/Fight.cpp`). It applies to every attacker. |
| Saving throw (d20) | `INCURSION_FORCE_SAVE_ROLL`, 1 to 20. It applies to every creature. |
| Skill check (d20) | `INCURSION_RUNTO_SKILL_ROLL`, 1 to 20. It also sets the Animal Empathy pacify roll. |
| Move Silently vs Listen contest (victim hears an attacker) | `INCURSION_SNEAK_FORCE_LISTEN=heard` or `unheard` (`src/Fight.cpp`, `PreStrike`). It applies to every attack that reaches the contest; unset, the dice decide. |
| Damage roll | `INCURSION_FORCE_DAMAGE_ROLL=<n>`. Each damage die at `Creature::Hit`, and in the A_DEQU retaliation (acid blob and kin damaging the striker or the struck item), shows `min(n, sides)`; 1 = minimum, 99 = maximum. Does not cover sneak-attack dice, weapon-quality extra dice such as flaming 1d6, area attacks or spells. |
| Monster hit points | The "Monsters Maximum Hit Points" option (`OPT_MON_MAX_HP`, `src/Values.cpp:2392`) set to any value but NO. It is a character-generation option, so a loaded game takes it from its save, not from the options file: set it in the options file that the fixture's `.char` names on its `options:` line. |
| An item an item generator returns (`Item::GenItem`: gifts, monster gear, floor loot) | `INCURSION_GENITEM_FORCE="name[:plus];name[:plus]"` (`src/Encounter.cpp`). Each GenItem call returns the next entry; with the list used up, generation is unchanged. A probe re-arms it with `GenItemForceArm("...")` and counts uses with `GenItemForceConsumed()` (`inc/Item.h`). Used by tools/check_weapon_types.sh. |
| Percent-chance roll | *none* |
| Rest encounter roll and the monsters a rest adds (`Map::DaysPassed`) | Wizard menu, "Wizard Mode Switches", "Always Rest Safely" set to YES. Rest becomes safe and instant: no encounter roll, no time passes, no new monsters. It also lifts the Goblin Caves depth-1 low-level rest refusal (`lib/dungeon.irh`). Used by tools/check_inherent_lucubration.sh. |
| Spell success roll (the player's percentile spell failure) | Wizard menu, "Wizard Mode Switches", "Ignore Spell Failure" set to YES (`src/Magic.cpp`). Used by tools/check_inherent_lucubration.sh. |
| Door lock roll (Door::Door, both the closed and the secret lock roll) | `INCURSION_DOOR_LOCK_ROLL=<0..99>` (`src/Feature.cpp`). A door locks when the value is below its depth's lock chance. Used by tools/check_door_lock_rate.sh. |
| Lost-sight search roll (Monster::ChooseAction, one turn in three) | `INCURSION_LOSTSIGHT_SEARCH_ROLL=<0..2>` (`src/Monster.cpp`). The value replaces `random(3)`; 0 makes a monster that lost sight of its target search. Unset or any other value leaves the roll unchanged. Used by tools/check_hide_search.sh. |
| Monster hit points, one RouteProbe staged pursuer | RouteProbe door staging sets `cHP=mHP=10000` and replenishes `cHP` at each overview sample; keeps incidental combat from ending the routing observation. |
| Monster AI choice | *none* |
| Monster AI choice, one staged pursuer | `INCURSION_FORCE_PURSUE=1` (`src/Monster.cpp`): only the RouteProbe staged monster reads its enemy target (or companion leader) and spends its turn in `Movement()`, retaining normal routing and door handling. Unset leaves normal AI unchanged. |
| A save for one creature only | *none* |
| Text the seed decides | Do not assert on it. Read the name from the run, or fix its source with a fixture. |

Some checks test the random output itself, such as level generation or encounter
building. They cannot fix the world, because the world is what they test. Such a
check asserts an invariant: a property that MUST hold on every seed. "No
exact-monster encounter places a monster from a deeper level" is one example.
When the seed does not exercise the path under test, the check exits 2 (could
not measure). It MUST NOT pass, and it MUST NOT fail. A crash reproduction pinned
to one seed is allowed only for a time. Its header names the seed and the bead.
Once the cause is known, rewrite it to set up the cause directly.

Prove it with `tools/seed_sweep.sh tools/check_<subject>.sh`. The tool runs the
check on its own seed, then on five other seeds. It reports one of three results:

- **0, seed-independent.** The check passed on every seed.
- **1, seed-dependent.** On at least one other seed the check failed, or it could
  not set up its scenario. Either way the seed changed the result, so the header
  missed a fact.
- **2, no answer.** The check failed on its own seed, so there is nothing to
  compare against.

The tool forces every session onto one seed, so a check that compares two
sessions on different seeds compares nothing. Such a check is sweepable only when
it passes its own `INCURSION_SEED_OVERRIDE` to the second-seed run and unsets
`INCURSION_SEED_LOG` for that run. `tools/check_headless.sh` does this.

## The tools

`tools/headless.sh` plays one key script with no display and no keyboard, inside
its own directory under `logs/runs/`, with its own `save/` and `logs/` and with
`mod/` and `lib/` symlinked in. Everything that plays the game calls it. Never
run the binary directly: a bare run reads and can write the owner's real `save/`.

`INCURSION_SEED` pins the run, so two runs of one seed play the same game. Every
measurement in this project rests on that.

`tools/headless.sh` also writes `logs/messages.log` in the run directory: every
message the game adds to the message window, in order, one per line as the game
turn, a TAB and the text, whether or not a `-- more --` prompt cleared it or it
scrolled off before a screen dump. A new check reads message text from that file
and not from a screen dump. Existing checks are not migrated.
`tools/check_message_log.sh` proves the file.

`tools/soak.sh` runs many seeds and groups the complaints by message rather than
by session.

The gate is three files. `tools/gate_lib.sh` reduces a finished soak directory to
a few numbers. `tools/gate_record.sh` writes those numbers to a committed
`tools/gates/<script>.baseline`. `tools/gate_compare.sh` re-runs the recorded
seeds and fails on a message the baseline never saw — but only when it appears in
several sessions at once, because the engine is not fully deterministic and a
gate that cries wolf gets switched off. `tools/check_gate.sh` proves the gate
still bites, by feeding it made-up logs.

The gate measures error volume and message-set membership. Screen dumps and
crashing-seed identity were both tried and both failed: screens diverge from the
first changed decision onward, so a gate built on them goes red on every correct
fix.

`tools/nightly_verify.sh` is the wrapper. `--record` freezes what already fails.
`--compare` re-measures and reports what this work broke. `--landing` is the
short gate a landing runs (see "A landing runs a short gate" below). It exits 0
for safe to merge, 1 for broke something or failed to build, 2 for could not
measure.

`tools/README.md` §7 groups every check into five tiers, by whether it needs a
clean clone, a compiler, a POSIX build, a built artefact or a recorded baseline.
It also names the two checks you must not run casually:
`tools/check_abs_path.sh`, which moves the live `Options.Dat` aside and runs the
real game from the repo root; and `tools/gate_record.sh`, which overwrites a
committed baseline.

## Rules the harness enforces on itself

**No gameplay is not a pass.** A run that never entered a map exits `NO GAMEPLAY`
rather than passing. That rule exists because a measurement once passed on two
runs that both did nothing.

**A ratchet, not a clean sweep.** `nightly_verify.sh` compares against a base
recorded before the work started. A check that already failed is not this
change's fault. A check that passed before and fails after stops the merge. The
builds are exempt from the ratchet: a tree that does not compile is never safe.
In the full set, `tools/check_linux_build.sh` runs with those builds for the same reason; a
machine with no Docker skips it rather than failing on it. `tools/check_layout_sweep.sh` runs
there too: it builds the `DIVERGE_PROBE` binary and asks whether the tree still
plays the same game when its objects move, and a machine without lldb skips it.
`tools/gate_compare.sh` runs there as well, for about a minute: it is the canary
the checks are not, because it names no rule and instead reports a new complaint
appearing in several of its 40 sessions at once, fewer sessions reaching a map,
or more deaths and freezes than the baseline. The landing gate plays only 10
sessions per depth, against its own baselines in `tools/gates/landing/`, and a
missing landing baseline fails the landing; the full gate keeps the 40.

**Fast work first, and several checks at once (inc-yg8e).** The gate runs in this
order: the cheap tier, several checks at a time; the serial cheap checks, one at
a time; the two macOS builds; the Linux build, the layout sweep and the soak in
the background while the live tier runs several checks at a time; then the serial
live checks, one at a time, with nothing else running. A cheap-tier failure stops
the gate before any build, and a failed build stops it before the live tier.
`INCURSION_GATE_JOBS` sets how many checks run at once (default: the core count
minus 2); `INCURSION_GATE_JOBS=1` runs them one at a time. A check that writes a
shared file or races a wall-clock deadline declares `# gate-serial: <why>` near
its top, and `tools/check_gate_parallel_safe.sh` fails a check that rebuilds or
writes the shared module without that line. Measured on 2026-09-30 on a 10-core
Mac, master's 133 gate checks: a full run took 560 s with the default and 693 s
with `INCURSION_GATE_JOBS=1`, with the same verdicts. Before this change the
checks alone summed to 570 s on master, after about 5 minutes of builds and big
steps, and the epic branch's 204 checks took about 33 minutes end to end.

**A landing runs a short gate; the nightly runs the rest (inc-t3iu).** A
landing runs the cheap tier, both macOS builds, the soak, the `smoke` checks
and only those `live` checks whose file the bead adds or changes. The Linux
cross-build, the layout sweep and every other `live` check run nightly, and
`tools/nightly_bisect.sh` names the landing that broke a check that passed the
night before (`tools/README.md` §7, "Where each check runs"). The accepted
cost: a defect only the nightly set catches can sit on master until that night.
Measured on 2026-10-06 on a 10-core Mac: the full gate took 926 s (load average
107); the landing gate took 222 s (load average about 7), of which the cheap
tier took 92 s. Before this work the cheap tier alone took 244 s, because two
serial checks, `check_watchdog.sh` (80 s) and `check_opencode_ds.sh` (64 s),
were marked cheap; both are now `live`. The gate's "should cost seconds" note
judges a serial cheap check by its wall-clock time (over 30 s) and a parallel
one by its CPU time (over 45 s, `NIGHTLY_CHEAP_CPU_LIMIT`), because 50 checks
sharing the machine inflate every wall-clock. The CPU limit is higher because a
check that starts child processes uses more CPU than wall-clock time:
`check_format_strings.sh`, `check_ledger_rows.sh --selftest` and
`check_probe_hooks.sh` each take 18 to 20 s alone and 32 to 33 s of CPU.

**A pass is remembered for the files it measured.** Each `--compare` or
`--landing` that passes leaves `nightly-verify-pass.txt` beside the recorded
base, marked `mode full` or `mode landing`. `tools/finish_bead.sh` runs
`--landing --reuse-pass`, which re-runs only the cheap tier when a `landing`
record matches the files on disk, the recorded base and the toolchain, and is
under 24 hours old. A `full` record is not reused by a landing, nor the
reverse. Anything else runs the landing gate. The cheap tier
always runs again, because some of its checks read commit messages, HEAD and the
branches, and no hash of the files covers those. `tools/check_pass_record.sh`
proves the rules against a scratch repository (inc-689z).

**Three exit codes, not two.** A check exits 0 for pass, 2 for could not
measure, and anything else for fail. The gate keeps 2 apart from failure in both
directions: a check that could not be measured before the run does NOT forgive a
failure after it, and a check that could be measured before and cannot now stops
the merge just as a failure would. Collapsing the two was a real defect, found
on 2026-09-11 and proved with `tools/nightly_verify.sh --selftest`.

**The gate has no list of checks in it.** Each check declares its own tier near
the top of its own file -- `# gate: cheap` for deterministic and build-free,
`# gate: smoke` for one that plays the game briefly and runs on every landing,
`# gate: live` for one that plays the game, `# gate: none <why not>` for
everything else -- and `nightly_verify.sh` reads those markers. A list nobody is
obliged to update stops being true: on 2026-09-11 the hand-written list ran 18 of
226 checks, and five absentees met its own rule and cost one second together.
`tools/check_gate_membership.sh` fails a new check that declares nothing.

**Checks prove themselves on demand.** `--selftest` exists on
`check_upstream_marks.sh`, `check_api_arity.py`, `check_headless.sh`,
`check_citations.sh`, `check_escape_sweep.sh`, `check_lz_uncompress.sh`,
`check_layout_sweep.sh`, `check_gate_membership.sh`, `nightly_verify.sh` and
`flickerscan_selftest.py`. Run it when you change the checker. A check that has
quietly stopped checking anything looks exactly like a check that passes.

## Numbers and names that two branches can both take

Two branches can each take the same next number, and git merges both with no
conflict. On 2026-11-05 master and the epic `inc-pu6v` both took Character save
tags 449-451, and 17 of 88 fixtures then failed to load (bead inc-cjos0). The
inventory of every such shared space is `docs/SHARED-SPACES.md`, and
`tools/check_space_mutations.sh` plants one duplicate in each space and requires
its detector to refuse it. The two main protections:

- **A name, not a number.** A saved field (`docs/SAVE-SCHEMA-SPEC.md`, "Field
  names and class layout"), a script variable (loaded by owner and name), and a
  save migration (applied by name) carry a name in the file. Two branches choose
  two names, so nothing collides.
- **A value frozen on master.** A `#define` family or an enum whose value a
  save, `Options.Dat` or another file stores carries a mark,
  `// family: <name> stored <ordinal|bits|enum> <u8|i8|u16|i16|u32|i32>`, or
  `// family: <name> internal` when no file stores it.
  `tools/check_stored_values.py` (cheap tier) refuses a master value that
  changed or vanished, a branch value that a master or retired value
  (`tools/retired_values.txt`) already holds, and a value wider than its
  storage. Off master, `tools/move_branch_values.py` moves the branch's own
  colliding value to a free one; `tools/finish_bead.sh` runs it on a landing
  into the epic, and the master-into-epic merge bead runs it after the merge.
  Nobody edits a stored number by hand.

A new shared space MUST get one of these two protections in the commit that
creates it. A new `#define` family or enum with no `// family:` class fails
`tools/check_define_dups.py`; a new field call that passes a number fails to
compile. Any other new space (a new kind of file, a new numbered list a save
holds) MUST be added to the inventory, to a check and to a row of
`tools/check_space_mutations.sh` in that commit. A space that no check can read
MAY take the third protection the inventory describes: the line that takes the
number or name carries its owner bead id, so two branches conflict as text.
`tools/check_number_values.sh` proves the direction backward: every field in
every committed fixture and in fresh saves from its key scripts loads in this
build.

## Which random stream a new draw belongs in

**A draw that only reaches the screen MUST use `cosmetic_random()`. Everything
else uses `random()`.**

Gameplay draws all come off one shared Mersenne Twister, and the simulation
reads it in a fixed order, so the *number* of draws a session takes is part of
what a seed means. A draw made for presentation therefore moves every later
gameplay roll even though it decides nothing.

That is measured, not feared. `Character::GodMessage` drew `random(4)` once per
CHARACTER of its message text to shade a god's voice, so rewording a line of
flavour text moved the stream, and two games on the same seed stopped being the
same game. It broke a seeded check and blocked commits until `04ffaa9` removed
the draw.

- **Cosmetic** — a colour, a shade, a glyph, a choice between wordings. Anything
  the player sees and cannot act on. Use `cosmetic_random()` (`inc/Inline.h`).
- **Gameplay** — damage, saving throws, placement, generation, item rolls, AI
  decisions. Use `random()`.
- **When in doubt it is gameplay.** A wrong answer in that direction costs a
  wasted draw. The other direction silently changes what every seed means.

`tools/check_rng_split.sh` is the standing proof that the cosmetic stream is
really separate: it burns draws off it and requires a seeded session to be
byte-identical, then burns one off the gameplay stream and requires it to
differ, so it cannot pass by being blind.

Six older colour draws in `src/Magic.cpp` and `src/MakeLev.cpp` still use
`random()`. They are left alone deliberately: none varies with content, so none
can repeat the defect above, and converting them was measured to take
`check_wand_acid_type.sh` from PASS to FAIL. New code does not follow them.

## What this cannot prove

Git records results, not process. The tree at a commit shows that a check exists.
It cannot show which commands ran, whether the check was mutated, or whether the
gate was run. That is why step 5 exists: the commit body is the only record of
the process, and it is a claim by the author, not a machine's attestation.

A reader who does not trust the claim can re-run it. The seeds are pinned, the
options are pinned, the key scripts are committed, and the checks are in the
tree. That is the substitute this project offers for a green badge.

The method also does not cover what no check defends. `tools/README.md` §9 lists
the known gaps in the directory.
