#!/bin/bash
# gate: live
# inc-3hklb Phase A: fire against a creature's exposed items and against items on the floor.
#   Melee fire and a flaming arrow damage no item. Area fire (a Fireball) that
#   the victim fails to save against damages every exposed item (pack, armor,
#   weapon, belt scroll) by the damage the creature took minus the item's own
#   fire hardness, and never an item inside a surviving pack. A save that
#   succeeds damages none. A scroll on the floor inside the ball burns; one
#   outside does not. An owner's fire resistance is counted once (the
#   EF_PROTECTS_ITEMS grant is not subtracted a second time), and an immune
#   creature's items take nothing. A pack the fire destroys spills its scroll
#   to the floor.
#   Phase B: a contact aura (the azer's, struck by the player) burns the striking weapon
#   and nothing else the striker carries, and nothing when the striker is unarmed. An
#   arrow that hits a fire-aura monster is damaged, and the shooter takes nothing. A
#   fire proximity aura (a mote of fire) burns every exposed item of each creature
#   beside it each turn, and the floor items in the 8 squares around it exactly once
#   per turn however many creatures stand beside it, not a floor item 2 squares away.
#   A fire bolt, a fire beam and a fire breath burn a floor scroll on their path and
#   not one off it; a cold bolt and a cold breath burn no glass potion on their path or off it.
#   Phase C: a creature that crosses brimstone burns only its boots; one that crosses magma
#   or a curtain of flame burns every exposed item (pack, armor, weapon, belt, boots), each by
#   the damage the creature took less the item's hardness. A scroll lying on brimstone, magma
#   or a curtain of flame (laid before the wall appears) loses hit points on every turn until it
#   is destroyed; a scroll on plain floor beside them is untouched. A fire aura monster killed
#   by a melee blow burns the killer's weapon and nothing else the killer carries.
# Exit 0 pass, 1 a point fails, 2 could not measure.
#
# fact: character -- fixture orc-mage-seed4-gate (INCURSION_LOAD, a .char file); the probe strips and redresses every slot
# fact: settings -- tools/fixtures/options-2026-08-22.dat (INCURSION_OPTIONS)
# fact: terrain, lighting and every creature near the ball -- the probe clears the map, writes a floor block and places the kobold and the azer
# fact: the victim's saving throw -- LOFSetForcedSaveThrowRoll in the probe (the code behind INCURSION_FORCE_SAVE_ROLL): 1 always fails, 20 always succeeds
# fact: the attack roll of the fire slam and of the arrow -- LOFSetForcedRoll(20) in the probe (the code behind INCURSION_LOF_FORCE_ROLL)
# fact: the damage the fire deals -- read from the run (hit points lost by the player); the check compares item loss to that number and never to a dice value
# fact: the damage can empty no item or kill the victim -- the probe asks for a 10000-point temporary hit-point pool (the game caps it at 16; the player has 31 hit points plus that 16-point pool, 47 in all) and sets the caster level (8d6 at most 48 against armor of 56 points; the resist cases force 40); the check exits 2 when the player took no damage
# fact: the resist cases' damage dice -- SetForceDamageRoll(5) in the probe (the code behind INCURSION_FORCE_DAMAGE_ROLL, now also read by spell damage) shows every die at 5, so the level-8 Fireball does 40 (the player has 47 hit points in all) and is never fully absorbed (absorb limit 10 + 2*armor rating)
# fact: the items worn -- the probe creates them (medium backpack, leather armour, quarterstaff, scroll stack) and logs each one's fire hardness and hit points
# fact: resistance sources -- the probe grants a RESIST status with the elemental resistance effect id (flagged EF_PROTECTS_ITEMS) and one with no effect id (innate kind), and logs GearResistLevel
# fact: floor scrolls -- the probe places one at (+1,+1) and one at (+4,0) of a radius-2 ball
# fact: the aura's damage roll -- the probe sets the azer's contact aura and the mote's proximity aura to 1d1+11 (a die of one side), so every roll is 12
# fact: the striker's blow and the shooter's arrow -- the probe sends a real EV_STRIKE with vHit 100, and LOFSetForcedRoll(20) forces the blow and the arrow to hit
# fact: the lane for bolts, beams and breath -- the probe clears nothing but places the caster, a kobold target 4 squares away on the line, a scroll (fire) or a glass potion (cold: a scroll takes no cold damage) on the line and one off it (2 squares; 7 for the cold wolf's breath, which may spread as a cone)
# fact: the effect lands on the target -- hit=1 is read from the target kobold losing hit points; the check exits 2 when it did not
# fact: floor armour for the once-per-turn test -- the probe places leather armour (56 hit points) beside the mote with a second creature also beside it
# fact: the terrain's fire roll -- the dice are the terrain's own and are not forced; the probe repeats a crossing (up to 40 fresh dresses) until the creature's damage exceeds every tracked hardness, and the check grades each item against the damage the creature took in that run, never a dice value; it exits 2 when no try got over the hardness
# fact: the curtain of flame -- a real Wall of Fire cast by the kobold at caster level 4 (SetLevel), aimed east from (10,24); the probe finds the curtain squares by scanning the arena and exits 2 when none appear
# fact: items lying on fire -- the probe lays the scroll on the fire square (before the curtain appears for the curtain case) and one on plain floor at (36,27), then calls Map::UpdateTerra (the once-a-turn tick) up to 400 times; the check needs only that the scroll loses hit points each call and is gone before 400
# fact: the dying aura monster -- the probe gives the azer 1 hit point and the player's blow is a forced hit: vHit 100 and LOFSetForcedRoll(20) around the EV_STRIKE (a natural 1 always misses, whatever vHit is; inc-6hy34); the check exits 2 when the azer did not die
# fact: no random roll decides a verdict -- every comparison is damage taken against loss suffered in one run
#
# Usage: tools/check_fire_items.sh [--run-dir DIR]
set -uo pipefail
cd "$(dirname "$0")/.."
[ -x ./incursion-headless ] || { echo "INCONCLUSIVE: build with BACKEND=posix ./build_macos.sh"; exit 2; }
mkdir -p logs/runs
run=$(mktemp -d "$PWD/logs/runs/fire-items.XXXXXX")
echo "Specimens: $run"
export INCURSION_OPTIONS=tools/fixtures/options-2026-08-22.dat
export INCURSION_LOAD=orc-mage-seed4-gate
export INCURSION_RUN_DIR="$run"
export INCURSION_FIRE_ITEMS_PROBE=1
if ! tools/headless.sh tools/keys/fire-items.keys 1 >"$run/harness.txt" 2>&1; then
    cat "$run/harness.txt"
    echo 'INCONCLUSIVE: harness could not measure'
    exit 2
fi
python3 -I - "$run" <<'PY'
import pathlib, re, sys
logs = list(pathlib.Path(sys.argv[1]).rglob('errors.log'))
if len(logs) != 1:
    print('INCONCLUSIVE: missing or ambiguous errors.log'); sys.exit(2)
text = logs[0].read_text(errors='replace')
if 'FIRE_ITEMS INCONCLUSIVE' in text or 'FIRE_ITEMS done' not in text:
    for l in text.splitlines():
        if 'FIRE_ITEMS' in l: print(l.split('  ', 1)[-1])
    print('INCONCLUSIVE: probe could not measure or did not finish'); sys.exit(2)

cases = {}
for m in re.finditer(r'FIRE_ITEMS case=(\w+) dmg=(-?\d+)([^\n]*)', text):
    name, dmg, rest = m[1], int(m[2]), m[3]
    items = {}
    for t in re.finditer(r'(\w+):(-?\d+):(-?\d+):(-?\d+):(\d)', rest):
        items[t[1]] = dict(hard=int(t[2]), t0=int(t[3]), t1=int(t[4]), gone=t[5] == '1')
    kv = dict(re.findall(r'(\w+)=(-?\d+)', rest))
    cases[name] = (dmg, items, {k: int(v) for k, v in kv.items()})

bad, unk = [], []
def need(ok, msg):
    if not ok: bad.append(msg)
def cannot(msg): unk.append(msg)
def hurt(i): return i['gone'] or i['t1'] < i['t0']
def loss(i): return i['t0'] if i['gone'] else i['t0'] - i['t1']
def case(n):
    if n not in cases:
        cannot('missing case ' + n); return None
    return cases[n]

# oracle: a direct 12-point hit is seen on each tracked exposed item
c = case('control_direct')
if c:
    for t in ('pack', 'armor', 'weapon', 'belt'):
        need(hurt(c[1][t]), 'oracle blind: a direct 12-point fire hit did not hurt %s' % t)
    need(not hurt(c[1]['inpack']), 'oracle: the direct hit reached the scroll inside the pack')

# melee and ranged: the fire landed, no item is hurt
for n, proof in (('melee_slam', lambda d, k: d > 0), ('melee_flaming_sword', lambda d, k: k.get('fire') == 1),
                 ('ranged_flaming_arrow', lambda d, k: k.get('hit') == 1)):
    c = case(n)
    if not c: continue
    d, items, kv = c
    if not proof(d, kv): cannot('%s: the fire never landed (dmg=%d %r)' % (n, d, kv)); continue
    for t, i in items.items():
        need(not hurt(i), '%s: damaged %s (hard %d, %d -> %s)' % (n, t, i['hard'], i['t0'], 'gone' if i['gone'] else i['t1']))

# area fire, save failed
c = case('area_fail')
if c:
    d, items, _ = c
    if d <= 0: cannot('area_fail: the player took no damage')
    else:
        for t in ('pack', 'armor', 'weapon', 'belt'):
            i = items[t]; e = d - i['hard']
            if e <= 0: cannot('area_fail: %s expects no loss (dmg %d, hard %d)' % (t, d, i['hard'])); continue
            if i['gone']: need(e >= i['t0'], 'area_fail: %s gone though dmg-hard %d < hp %d' % (t, e, i['t0']))
            else: need(loss(i) == e, 'area_fail: %s lost %d, want dmg %d - hard %d = %d' % (t, loss(i), d, i['hard'], e))
        need(not items['pack']['gone'], 'area_fail: the pack burned up; the scroll inside proves nothing') if items['pack']['gone'] else None
        need(not hurt(items['inpack']), 'area_fail: the scroll inside the surviving pack was damaged')
# area fire, save made
c = case('area_save')
if c:
    d, items, _ = c
    if d <= 0: cannot('area_save: the player took no damage')
    else:
        for t, i in items.items(): need(not hurt(i), 'area_save: %s damaged after a successful save' % t)
# floor
c = case('floor')
if c:
    d, items, _ = c
    need(hurt(items['floor_in']), 'floor: the scroll inside the ball was not damaged')
    need(not hurt(items['floor_out']), 'floor: the scroll outside the ball was damaged')
# resistance
for n in ('resist_none', 'resist_flagged', 'resist_innate', 'resist_both'):
    c = case(n)
    if not c: continue
    d, items, kv = c
    if d <= 0: cannot('%s: the player took no damage' % n); continue
    b = items['armor']
    need(not b['gone'] and loss(b) == d - b['hard'], '%s: armor lost %d, want dmg %d - hard %d = %d (gear %d)' % (n, loss(b), d, b['hard'], d - b['hard'], kv.get('gear', 0)))
    if n in ('resist_flagged', 'resist_both'): need(kv.get('gear', 0) > 0, '%s: the flagged grant gave no GearResistLevel (oracle blind)' % n)
    if n in ('resist_none', 'resist_innate'): need(kv.get('gear', 0) == 0, '%s: GearResistLevel is %d, want 0' % (n, kv.get('gear', 0)))
c = case('resist_immune')
if c:
    d, items, _ = c
    need(d == 0, 'resist_immune: the immune player took %d' % d)
    for t, i in items.items(): need(not hurt(i), 'resist_immune: %s damaged' % t)
# which: the weapon-only and boots-only forms
for n, only in (('which_weapon', 'weapon'), ('which_boots', 'boots')):
    c = case(n)
    if not c: continue
    for t, i in c[1].items():
        need(hurt(i) == (t == only), '%s: %s %s' % (n, t, 'damaged' if hurt(i) else 'untouched'))
# spill
c = case('spill')
if c:
    d, items, kv = c
    need(items['pack']['gone'], 'spill: the pack with one hit point did not burn up')
    need(kv.get('scroll_on_floor') == 1, 'spill: the pack scroll is not on the floor (exists %s)' % kv.get('scroll_exists'))

# Phase B: contact aura
c = case('aura_contact')
if c:
    d, items, _ = c
    i = items['weapon']; e = d - i['hard']
    if d <= 0: cannot('aura_contact: the player took no aura damage')
    elif e <= 0: cannot('aura_contact: weapon expects no loss (dmg %d, hard %d)' % (d, i['hard']))
    else:
        need(loss(i) == e if not i['gone'] else e >= i['t0'], 'aura_contact: weapon lost %d, want dmg %d - hard %d = %d' % (loss(i), d, i['hard'], e))
        for t in ('pack', 'armor', 'belt', 'inpack'):
            need(not hurt(items[t]), 'aura_contact: %s burned by the aura; only the striking weapon may burn' % t)
c = case('aura_unarmed')
if c:
    d, items, _ = c
    if d <= 0: cannot('aura_unarmed: the player took no aura damage')
    else:
        for t in ('pack', 'armor', 'belt', 'inpack'):
            need(not hurt(items[t]), 'aura_unarmed: %s burned though the striker was unarmed' % t)
# Phase B: a missile that hits a fire-aura monster
c = case('arrow_aura')
if c:
    d, items, kv = c
    if kv.get('hit') != 1: cannot('arrow_aura: the arrow never hit the azer')
    else:
        need(hurt(items['arrow']), 'arrow_aura: the arrow that hit a fire-aura monster is unhurt')
        need(d == 0, 'arrow_aura: the shooter took %d aura damage from 4 squares away' % d)
        for t in ('pack', 'armor', 'weapon', 'belt', 'inpack'):
            need(not hurt(items[t]), 'arrow_aura: shooter\'s %s burned' % t)
# Phase B: proximity aura
c = case('prox_adjacent')
if c:
    d, items, kv = c
    if d <= 0: cannot('prox_adjacent: the player took no proximity damage')
    elif kv.get('kobold_hurt') != 1: cannot('prox_adjacent: the second creature beside the mote took no damage')
    else:
        for t in ('pack', 'armor', 'weapon', 'belt'):
            i = items[t]; e = d - i['hard']
            if e <= 0: cannot('prox_adjacent: %s expects no loss (dmg %d, hard %d)' % (t, d, i['hard'])); continue
            need(loss(i) == e if not i['gone'] else e >= i['t0'], 'prox_adjacent: %s lost %d, want dmg %d - hard %d = %d' % (t, loss(i), d, i['hard'], e))
        need(not hurt(items['inpack']), 'prox_adjacent: the scroll inside the pack burned')
        fa = items['floor_armor_in']; e = d - fa['hard']
        if e <= 0: cannot('prox_adjacent: floor armor expects no loss (dmg %d, hard %d)' % (d, fa['hard']))
        else:
            need(not fa['gone'] and loss(fa) == e, 'prox_adjacent: floor armor lost %d, want ONE roll, %d - %d = %d (two creatures stand beside the mote)' % (loss(fa), d, fa['hard'], e))
        need(hurt(items['floor_scroll_in']), 'prox_adjacent: the floor scroll beside the mote did not burn')
        need(not hurt(items['floor_scroll_out']), 'prox_adjacent: the floor scroll 2 squares from the mote burned')
# Phase B: fire and cold that travel
for n, fire in (('beam_fire', True), ('bolt_fire', True), ('breath_fire', True), ('bolt_cold', False), ('breath_cold', False)):
    c = case(n)
    if not c: continue
    d, items, kv = c
    if kv.get('hit') != 1: cannot('%s: the effect never reached the target kobold' % n); continue
    need(hurt(items['floor_on']) == fire, '%s: the floor item on the path is %s' % (n, 'unhurt' if fire else 'burned'))
    need(not hurt(items['floor_off']), '%s: the floor item off the path burned' % n)

# Phase C: a creature that crosses fire terrain
def terrain_case(n, which):
    c = case(n)
    if not c: return
    d, items, kv = c
    maxhard = max(i['hard'] for i in items.values())
    if d <= maxhard: cannot('%s: no try got the damage (%d) over the hardness (%d), tries %s' % (n, d, maxhard, kv.get('tries'))); return
    for t in ('pack', 'armor', 'weapon', 'belt', 'boots'):
        i = items[t]
        if which == 'boots' and t != 'boots':
            need(not hurt(i), '%s: brimstone burned %s; only the boots may burn' % (n, t)); continue
        e = d - i['hard']
        if e <= 0: cannot('%s: %s expects no loss (dmg %d, hard %d)' % (n, t, d, i['hard'])); continue
        need(i['gone'] and e >= i['t0'] or (not i['gone'] and loss(i) == e), '%s: %s lost %d, want dmg %d - hard %d = %d' % (n, t, loss(i), d, i['hard'], e))
    if not items['pack']['gone']:
        need(not hurt(items['inpack']), '%s: the scroll inside the surviving pack burned' % n)
terrain_case('terrain_brimstone', 'boots')
terrain_case('terrain_magma', 'all')
terrain_case('terrain_curtain', 'all')
# Phase C: an item lying on fire burns every turn until it is gone
for n in ('floor_brimstone', 'floor_magma', 'floor_curtain'):
    c = case(n)
    if not c: continue
    d, items, kv = c
    if kv.get('on_floor') != 1: cannot('%s: the scroll did not stay on the fire square' % n); continue
    need(kv.get('gone_at', 0) > 0, '%s: the scroll was not destroyed in 400 turns' % n)
    need(kv.get('mono') == 1, '%s: a turn passed with the scroll on the fire and its hit points did not fall' % n)
    need(not hurt(items['scroll_off']), '%s: the scroll on plain floor burned' % n)
# Phase C: the contact aura's death trigger
c = case('aura_death')
if c:
    d, items, kv = c
    if kv.get('dead') != 1: cannot('aura_death: the azer did not die')
    elif d <= 0: cannot('aura_death: the killer took no aura damage')
    else:
        need(hurt(items['weapon']), 'aura_death: the killer\'s weapon is unhurt')
        for t in ('pack', 'armor', 'belt', 'inpack'):
            need(not hurt(items[t]), 'aura_death: %s burned; only the killer\'s weapon may burn' % t)

for m in unk: print('INCONCLUSIVE: ' + m)
for m in bad: print('FAIL: ' + m)
if bad: sys.exit(1)
if unk: sys.exit(2)
print('PASS: fire items, Phase A, B and C points hold')
PY
