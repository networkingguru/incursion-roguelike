# Pantheon dossier sessions

## pantheon-dossier-start-from-the-brief
A session that designs or continues a pantheon (inc-pu6v) god dossier MUST read `~/Scripts/Incursion-inc-pu6v/dossier-brief/README.md` first and load only the files it names. It MUST NOT run `bd show inc-pu6v`, or `bd show` on a designed god's bead, to orient (100–540 KB each). It MUST NOT read `src/` or `lib/` in the shared checkout, because master holds the old religion engine. Open a bead note or a `docs/GOD-CONTRACT.md` row only for a fact the brief lacks. When a god has a ruling ledger at `~/Scripts/Incursion-inc-pu6v/dossier-brief/ledgers/<bead>.md` (built by `tools/fidelity/`, see its README), read that ledger BEFORE the god's summary brief `gods/<bead>.md`; where they disagree, the ledger wins, and a ruling's Status and Fidelity lines say whether it is in force and whether Brian approved it. The brief is git-ignored and dies with the epic worktree. When inc-pu6v lands, delete this entry and run `bd forget pantheon-dossier-session-start`.
Why: the raw beads cost about 530 KB and carry superseded claims that contradict the branch code.
History: new rule, no prior narrative to archive. Beads inc-d6z3, inc-h5d5 (ledger first: Maeve's summary brief dropped R108/R109).

## god-questions-mean-the-epic
Any question from Brian about a god (favor, sacrifices, anger, gifts, aid, crowning, any religion mechanic) asks about the inc-pu6v epic version of the game, unless he names another branch. Answer it from the epic worktree `~/Scripts/Incursion-inc-pu6v` (its `lib/` and `src/`, and the dossier brief per `pantheon-dossier-start-from-the-brief`). MUST NOT answer a god question from `lib/` or `src/` in the shared checkout `~/Scripts/Incursion`, oracle sessions included. When inc-pu6v lands, delete this entry with the rest of this file.
Why: master holds the old religion engine, so a master answer is wrong for the build Brian plays.
History: new rule, no prior narrative to archive. Bead inc-ba5ya.

## landed-gods-list
These gods have landed on `inc-pu6v` (built): Xel (inc-pu6v.1), Asherath (inc-pu6v.2), Semirath (inc-pu6v.3), Essiah (inc-pu6v.4), Kysul (inc-pu6v.5), Khasrach (inc-pu6v.7), Xavias (inc-pu6v.8), Maeve (inc-pu6v.9), Aiswin (inc-pu6v.13), Ekliazeh (inc-pu6v.15). Every other god is unbuilt: its data is a placeholder. A report, table, measurement or question to Brian MUST name only landed gods, and MUST NOT quote any number or finding for an unbuilt god. A brief MUST tell an implementer or probe to report landed gods only. The session that lands a god into `inc-pu6v` MUST add the god to this list in the same session, through a bead on master (`tools/worktree.sh <id> master`), because every session loads its rules from master.
Why: an unbuilt god's numbers mean nothing, and quoting them costs Brian a correction.
History: new rule, no prior narrative to archive. Bead inc-wdtz9.
