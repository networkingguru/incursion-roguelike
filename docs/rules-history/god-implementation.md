# God implementation — rules history

## god-blockers-versus-landing-requirements

(Named a-god-functionality-defect-is-a-blocker until 2026-10-07.)

2026-09-28. Asked for the blockers to Kysul's implementation (inc-pu6v.5), Claude listed only engine beads that Kysul's dossier named as blockers. It described inc-pu6v.97 (class categories) and inc-pu6v.99 (per-god expulsion, return and jealousy settings) as parts of the design with nothing to connect to, not as blockers. Brian replied:

"Then lket's do t6hiiose. NEW RULE: If it impacts fucntionality of the god, ITS A BLOCKER. I don't want half-implemented junk, I want to be able to playtest"

Bead inc-4ykf.

2026-10-07. Asked whether The Multitude (inc-pu6v.17) was ready to implement, Claude reported engine gaps, unruled tuning numbers and a divisor table to be measured as reasons the build could not start, and filed beads for them. None of them prevented starting. Brian replied:

"OK then you need to fucking update whatev er bullshit you use to define 'ready'. When I fuckign ask if a dosier is ready to start, or if there are blockers, I want to fucking know what things PREVENT us from building the god that we CANNOT or SHOULD NOT build while building the god. A BLOCKER is somethgin that BLOCKS starting the implementation, not asomethign that blocks the thing landing."

The rule was renamed and split into BLOCKER (start) and LANDING REQUIREMENT (land). The 2026-09-28 land-whole requirement is unchanged in substance. Bead inc-k3pe.

2026-10-13. The 2026-10-07 text said an engine bead that can be built alongside the god is a landing requirement, never a blocker. Engine code lives on master or the epic, so building it during a god's implementation forced trips out of the god's branch and extra merges back down. Brian wrote:

"SOmethign is fucked with the whole definition of blocker again, so let's sort it. When starting an implmementaion, I do NOT WANT: To stop to merge fuckign trees, to step out to master and make changes that then hacve to be pergedd to epoc and then have to also be merged to the god branch. I ALSO don't want to solve every single little fucking thing first. Perfect scenario: Anythign needed on master is built first, so master can be merged into epic ONCE PER FUCKING GOD. Then anything needed on epic is built so epic can marge to God branch ONE FUCKIN G time. Then I start god imp and it runs straight through wwith the only other merge happening when it is fuckign doen"

Asked whether engine code used by only one god could live on that god's branch, Brian wrote:

"If it is engine code, by. definition it is outside the god's branch. We do NOT make bespoke shit, we make reusable shit"

The rule now classifies by branch: work outside the god's branch (all engine code) and unsettled core design questions are blockers; work on the god's branch (data, scripts, text) is a landing requirement. Each god gets one master-to-epic merge, one epic-to-god merge and one landing merge. Bead inc-6j7w.

2026-11-16. During Ekliazeh (inc-pu6v.15) phase 9, Claude found that divine insight identifies only the first item type in a god's aid table (inc-6mtib). Because master's own gods (Erich, Sabine) also list several Identify rows, Claude read "engine code that the base game needs without the pantheon lives on master" as sending the fix to master, recommended it, and built it there. The epic had already rewritten that insight loop, so the master fix would have conflicted at the next master-to-epic merge and helped no build Brian plays. Brian wrote:

"God damnit this is for an epic god. FFS. Why would you put a change for an epic god on master. WE DO NOT FIX MASTER GODS. THEY ARE GETTING REPLACED. Whrite this shit down"

The rule now states that every engine change a pantheon god needs is built on the epic, never on master, and that master's gods are not fixed. Bead inc-9tsa9.

2026-11-30. The master group of blockers was removed. Under `epic-is-the-trunk` every engine change a god needs, base-game code included, is built on the epic, so a god's order no longer starts with master blockers and a master-into-epic merge. Bead inc-b7itc.

## god-feat-grants-repay-a-held-feat

2026-12-02. New rule. A Khasrach build sheet showed that her rung feats (Cleave, War Cry, Swarm Tactics, Great Cleave, Diehard) are granted only when the follower lacks them, and a follower who bought one gets nothing back. The owner ruled that every god must follow one paradigm and repay such a feat. The engine work is bead inc-pu6v.584; this rule is bead inc-wjubv.
