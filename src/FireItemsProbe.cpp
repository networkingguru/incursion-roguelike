/* inc-3hklb: opt-in probe for fire against a creature's exposed items and
   against items on the floor (INCURSION_FIRE_ITEMS_PROBE). Caller: Game::Play
   (src/Main.cpp). Reader: tools/check_fire_items.sh.
   It builds its own map, dresses the player in a pack, armor, a weapon and a
   belt scroll, and sends real fire through the real paths: a Fireball cast
   from a kobold at the player (Magic::Blast), a fire slam, a flaming sword
   and a flaming arrow. Each case ends in one FIRE_ITEMS line holding, per
   tracked item: tag:hardness:hit points before:hit points after:gone. The
   reader holds the expectations; nothing here grades. */
#define protected public
#include "Incursion.h"
#undef protected

extern void LOFSetForcedSaveThrowRoll(int8 r);
extern void LOFClearForcedSaveThrowRoll();
extern void LOFSetForcedRoll(int8 r);

namespace {

// no-family
const int CX = 26, CY = 17;     /* the player, and the center of every ball */
// end no-family

struct Track { char tag[24]; hObj h; int hard; int thp; };
Track gT[10];
int gN;
rID gEff;    /* a scroll with no effect is deleted when it is placed on the floor */
int gHP0;   /* hit points when the case began */

/* Total hit points of a stack: the survivors at full health plus the front one. */
int TotalHP(Item *it) {
    return (int)(it->GetQuantity() - 1) * it->MaxHP() + it->GetHP();
}

Item *Note(const char *tag, Item *it) {
    Track &t = gT[gN++];
    snprintf(t.tag, sizeof t.tag, "%s", tag);
    t.h = it->myHandle;
    t.hard = it->Hardness(AD_FIRE);
    t.thp = TotalHP(it);
    return it;
}

void Report(const char *name, int dmg, const char *extra) {
    char buf[700];
    buf[0] = 0;
    for (int i = 0; i < gN; ++i) {
        Item *it = isValidHandle(gT[i].h) ? oItem(gT[i].h) : NULL;
        const bool gone = !it || (it->Flags & F_DELETE);
        snprintf(buf + strlen(buf), sizeof buf - strlen(buf), " %s:%d:%d:%d:%d",
            gT[i].tag, gT[i].hard, gT[i].thp, gone ? -1 : TotalHP(it), gone ? 1 : 0);
    }
    Error("FIRE_ITEMS case=%s dmg=%d%s%s", name, dmg, extra, buf);
}

/* Empty the arena of everything but the player and the two attackers. */
void Clear(Map *mp, Player *pl, Creature *keep1, Creature *keep2) {
    for (;;) {
        Thing *rm = NULL, *o; int idx;
        MapIterate(mp, o, idx)
            if (o != pl && o != keep1 && o != keep2) { rm = o; break; }
        if (!rm) break;
        rm->Remove(true);
    }
}

Item *MakeScroll(rID scroll) {
    Item *it = Item::Create(scroll);
    it->MakeMagical(gEff);
    it->MakeKnown(0xFF);
    return it;
}

Item *Wear(Player *p, rID base, int slot) {
    Item *it = Item::Create(base);
    it->MakeKnown(0xFF);
    /* Straight into the slot, as src/ZenDefenseProbe.cpp does: no wield prompt, no time. */
    p->Inv[slot] = it->myHandle;
    it->SetOwner(p->myHandle);
    return p->InSlot(slot) == it ? it : NULL;
}

/* Strip the player and dress the case. Returns false when a piece would not wear.
   'stack' is the size of the belt scroll stack. */
bool Dress(Player *p, rID pack, rID armor, rID weapon, rID scroll, int stack,
           bool full, Item **inPack) {
    gN = 0;
    for (int s = 1; s < SL_LAST; ++s)
        if (Item *i = p->InSlot(s)) i->Remove(true);
    p->cHP = p->mHP + p->GetAttr(A_THP);
    gHP0 = (int)p->cHP;
    Item *pk = Wear(p, pack, SL_PACK);
    if (!pk) { Error("FIRE_ITEMS dress: pack will not wear"); return false; }
    Note("pack", pk);
    if (full) {
        Item *a = Wear(p, armor, SL_ARMOUR), *w = Wear(p, weapon, SL_WEAPON);
        if (!a || !w) { Error("FIRE_ITEMS dress: armor=%d weapon=%d", a?1:0, w?1:0); return false; }
        Note("armor", a);
        Note("weapon", w);
    }
    Item *sc = MakeScroll(scroll);
    sc->Quantity = stack;
    p->Inv[SL_BELT1] = sc->myHandle;
    sc->SetOwner(p->myHandle);
    if (p->InSlot(SL_BELT1) != sc) { Error("FIRE_ITEMS dress: belt scroll will not wear"); return false; }
    Note("belt", sc);
    if (full) {
        Item *in = MakeScroll(scroll);
        if (!((Container *)pk)->XInsert(in)) { Error("FIRE_ITEMS dress: pack refuses scroll"); return false; }
        Note("inpack", in);
        *inPack = in;
    }
    return true;
}

void Cast(Map *mp, Creature *who, rID fire, int forcedSave) {
    LOFSetForcedSaveThrowRoll((int8)forcedSave);
    EventInfo xe; xe.Clear();
    xe.EActor = who; xe.EMap = mp; xe.eID = fire; xe.isSpell = true;
    xe.isLoc = true; xe.EXVal = CX; xe.EYVal = CY;
    SetSilence();
    ReThrow(EV_EFFECT, xe);
    UnsetSilence();
    LOFClearForcedSaveThrowRoll();
}

/* A cast aimed at a square, with the attack roll forced to a hit for the bolts. */
void CastAt(Map *mp, Creature *who, rID eff, int forcedSave, int tx, int ty) {
    LOFSetForcedSaveThrowRoll((int8)forcedSave);
    LOFSetForcedRoll(20);
    EventInfo xe; xe.Clear();
    xe.EActor = who; xe.EMap = mp; xe.eID = eff; xe.isSpell = true;
    xe.isLoc = true; xe.EXVal = tx; xe.EYVal = ty;
    SetSilence();
    ReThrow(EV_EFFECT, xe);
    UnsetSilence();
    LOFSetForcedRoll(0);
    LOFClearForcedSaveThrowRoll();
}

/* A scroll lying on the map, tracked under 'tag'. */
Item *Floor(Map *mp, const char *tag, rID scroll, rID armor, int x, int y, bool isArmor) {
    Item *it = isArmor ? Item::Create(armor) : MakeScroll(scroll);
    if (isArmor) it->MakeKnown(0xFF);
    it->PlaceAt(mp, x, y);
    return Note(tag, it);
}

/* Remove every tracked item still lying on the map, so the next case starts clean. */
void SweepFloor() {
    for (int i = 0; i < gN; ++i) {
        if (!isValidHandle(gT[i].h)) continue;
        Item *it = oItem(gT[i].h);
        if (!(it->Flags & F_DELETE) && it->m && !it->Owner()) it->Remove(true);
    }
}

int Lost(Player *p) { return gHP0 - (int)p->cHP; }

/* The caster's level, set to 'want' by a school bonus the Fireball's dice read. */
void SetLevel(Creature *k, int want) {
    k->RemoveStati(BONUS_SCHOOL_CASTING_LEVEL);
    const int add = want - (int)k->CasterLev();
    if (add != 0)
        k->GainPermStati(BONUS_SCHOOL_CASTING_LEVEL, NULL, SS_MISC, SC_FIRE, add);
}

/* A directional cast (the Wall of Fire), the caster aiming east. */
void CastDir(Map *mp, Creature *who, rID eff, int tx, int ty) {
    EventInfo xe; xe.Clear();
    xe.EActor = who; xe.EMap = mp; xe.eID = eff; xe.isSpell = true;
    xe.isLoc = true; xe.EXVal = tx; xe.EYVal = ty; xe.EDir = EAST;
    SetSilence();
    ReThrow(EV_EFFECT, xe);
    UnsetSilence();
}

/* Every arena square holding 'ter', up to 'max'. */
int FindTerrain(Map *mp, rID ter, int *xs, int *ys, int max) {
    int n = 0;
    for (int y = 5; y <= 29; ++y)
        for (int x = 4; x <= 38; ++x)
            if (n < max && mp->TerrainAt(x, y) == ter) { xs[n] = x; ys[n] = y; ++n; }
    return n;
}

/* Take the curtain of flame off the map. */
void ClearTerrain(Map *mp, rID ter, rID floor) {
    int xs[64], ys[64];
    const int n = FindTerrain(mp, ter, xs, ys, 64);
    for (int i = 0; i < n; ++i) {
        mp->RemoveTerraXY(xs[i], ys[i]);
        if (mp->TerrainAt(xs[i], ys[i]) == ter) mp->WriteTerra(xs[i], ys[i], floor);
    }
}

/* Run Map::UpdateTerra, the once-a-turn tick, 'cap' times. Tracked item 'idx' is the one on the fire: report the
   call on which it was gone (0 = never) and whether every call that left it lowered its hit points. */
void BurnSeries(Map *mp, int idx, int cap, int *goneAt, int *mono) {
    *goneAt = 0; *mono = 1;
    int prev = gT[idx].thp;
    for (int t = 1; t <= cap; ++t) {
        SetSilence();
        mp->UpdateTerra();   /* the once-a-turn tick that calls Map::BurnFloorItems */
        UnsetSilence();
        Item *it = isValidHandle(gT[idx].h) ? oItem(gT[idx].h) : NULL;
        if (!it || (it->Flags & F_DELETE)) { *goneAt = t; return; }
        const int cur = TotalHP(it);
        if (cur >= prev) *mono = 0;
        prev = cur;
    }
}

/* A creature takes the fire of terrain 'ter' through the terrain's own handler. */
void CrossTerrain(Map *mp, Player *p, rID ter, bool curtain, int x, int y) {
    SetSilence();
    if (curtain) {
        EventInfo e; e.Clear();
        e.Event = EV_SPECIAL; e.isLoc = true; e.EXVal = x; e.EYVal = y;
        e.EMap = mp; e.EActor = e.EVictim = p;
        TTER(ter)->Event(e, ter);
    } else
        TTER(ter)->PEvent(EV_MOVE, p, ter);
    UnsetSilence();
}

} /* namespace */

/* inc-3hklb: off unless INCURSION_FIRE_ITEMS_PROBE is set; run by tools/check_fire_items.sh. */
void FireItemsProbe(Player *p) {
    if (!getenv("INCURSION_FIRE_ITEMS_PROBE")) return;
    Error("FIRE_ITEMS setup begin");
    rID pack = FIND("medium backpack"), armor = FIND("leather armour"),
        weapon = FIND("quarterstaff"), scroll = FIND("scroll"),
        fire = FIND("Fireball"), kob = FIND("kobold"), azer = FIND("azer"),
        floor = FIND("floor"), wall = FIND("dungeon wall"),
        sword = FIND("long sword"), bow = FIND("short bow"),
        arrow = FIND("sheaf arrow"), eres = FIND("elemental resistance");
    gEff = FIND("Resist Water");
    if (!p || !p->m || !pack || !armor || !weapon || !scroll || !fire || !kob ||
        !gEff || !azer || !floor || !wall || !sword || !bow || !arrow || !eres) {
        Error("FIRE_ITEMS INCONCLUSIVE missing scene/resource"); return;
    }
    Map *mp = p->m;
    if (mp->SizeX() < 44 || mp->SizeY() < 34) {
        Error("FIRE_ITEMS INCONCLUSIVE map too small"); return;
    }
    const bool playing = theGame->PlayMode;
    theGame->PlayMode = true;
    const int8 more = p->Options[OPT_AUTOMORE];
    p->Options[OPT_AUTOMORE] = 1;

    /* The arena: floor block x 4..38, y 5..29, walls beyond, everything lit. */
    {
        Thing *o; int idx;
        for (;;) {
            Thing *rm = NULL;
            MapIterate(mp, o, idx)
                if (o != p) { rm = o; break; }
            if (!rm) break;
            rm->Remove(true);
        }
        p->PlaceAt(mp, CX, CY);
        const rID region = mp->RegionAt(p->x, p->y);
        Rect rect(0, 0, mp->SizeX() - 1, mp->SizeY() - 1);
        for (int y = 0; y < mp->SizeY(); ++y)
            for (int x = 0; x < mp->SizeX(); ++x) {
                const bool open = x >= 4 && x <= 38 && y >= 5 && y <= 29;
                mp->WriteAt(rect, x, y, open ? floor : wall, region, PRIO_MAX, true);
                mp->At(x, y).Lit = open;
                mp->At(x, y).Dark = false;
            }
        p->CalcVision();
    }
    p->GainPermStati(ADJUST, NULL, SS_ENCH, A_THP, 10000);   /* a hit-point pool no case can empty */
    Monster *k = new Monster(kob);
    k->PlaceAt(mp, CX - 5, CY, true);
    k->Initialize(true);
    Monster *az = new Monster(azer);
    az->PlaceAt(mp, CX - 1, CY, true);
    az->Initialize(true);
    k->mHP = k->cHP = az->mHP = az->cHP = 10000;
    const int klev = (int)k->CasterLev();
    Error("FIRE_ITEMS caster_level_base=%d fireball_lval=%d", klev, (int)TEFF(fire)->ef.lval);

    Item *inPack = NULL;
    char xb[120];

    /* control: a direct 12-point fire hit on each tracked item is seen by the oracle. */
    if (!Dress(p, pack, armor, weapon, scroll, 1, true, &inPack)) {
        Error("FIRE_ITEMS INCONCLUSIVE dress control"); goto Done;
    }
    {
        Item *items[4] = { p->InSlot(SL_PACK), p->InSlot(SL_ARMOUR), p->InSlot(SL_WEAPON), p->InSlot(SL_BELT1) };
        for (int i = 0; i < 4; ++i)
            ThrowDmg(EV_DAMAGE, AD_FIRE, 12, "probe", k, items[i]);
        Report("control_direct", 0, "");
    }

    /* melee: a fire slam from the azer, forced to land. */
    if (!Dress(p, pack, armor, weapon, scroll, 1, true, &inPack)) {
        Error("FIRE_ITEMS INCONCLUSIVE dress melee"); goto Done;
    }
    LOFSetForcedRoll(20);
    SetSilence();
    Throw(EV_NATTACK, az, p);
    UnsetSilence();
    LOFSetForcedRoll(0);
    Report("melee_slam", Lost(p), "");

    /* melee: a flaming sword, struck through the real EV_STRIKE. */
    if (!Dress(p, pack, armor, weapon, scroll, 1, true, &inPack)) {
        Error("FIRE_ITEMS INCONCLUSIVE dress sword"); goto Done;
    }
    {
        Item *w = Item::Create(sword);
        w->GainPermStati(EXTRA_QUALITY, k, SS_MISC, WQ_FLAMING, 0, 0);
        EventInfo e; e.Clear();
        e.EActor = k; e.EVictim = p; e.ETarget = p; e.EMap = mp;
        e.EItem = w; e.AType = A_SWNG;
        e.Dmg = k->DmgVal(S_MELEE, false);
        e.vHit = 100; e.vDef = 0;
        e.DType = (int8)w->DamageType(p);
        e.vThreat = (int8)w->Threat(k); e.vCrit = (int8)w->CritMult(k);
        e.Terse = true;
        SetSilence();
        ReThrow(EV_STRIKE, e);
        UnsetSilence();
        snprintf(xb, sizeof xb, " xdmg=%d fire=%d", (int)e.xDmg,
            strstr((const char *)e.strXDmg, "fire") ? 1 : 0);
        w->Remove(true);
        Report("melee_flaming_sword", Lost(p), xb);
    }

    /* ranged: a flaming arrow from a short bow, through the real EV_RATTACK. */
    if (!Dress(p, pack, armor, weapon, scroll, 1, true, &inPack)) {
        Error("FIRE_ITEMS INCONCLUSIVE dress arrow"); goto Done;
    }
    {
        Item *b = Item::Create(bow), *a = Item::Create(arrow);
        a->GainPermStati(EXTRA_QUALITY, k, SS_MISC, WQ_FLAMING, 0, 0);
        a->Quantity = 5;
        k->GainItem(b, true);
        k->GainItem(a, true);
        const int hp0 = (int)p->cHP;
        LOFSetForcedRoll(20);
        SetSilence();
        Throw(EV_RATTACK, k, p, b, a);
        UnsetSilence();
        LOFSetForcedRoll(0);
        snprintf(xb, sizeof xb, " hit=%d", (int)p->cHP < hp0 ? 1 : 0);
        Report("ranged_flaming_arrow", Lost(p), xb);
    }

    /* area: a Fireball at level 4 with the save forced to fail, then to succeed. */
    SetLevel(k, 4);
    for (int pass = 0; pass < 2; ++pass) {
        if (!Dress(p, pack, armor, weapon, scroll, 1, true, &inPack)) {
            Error("FIRE_ITEMS INCONCLUSIVE dress area"); goto Done;
        }
        Cast(mp, k, fire, pass == 0 ? 1 : 20);
        Report(pass == 0 ? "area_fail" : "area_save", Lost(p), "");
    }

    /* floor: one scroll inside the ball's radius, one outside, no save. */
    if (!Dress(p, pack, armor, weapon, scroll, 1, false, &inPack)) {
        Error("FIRE_ITEMS INCONCLUSIVE dress floor"); goto Done;
    }
    {
        Item *in = MakeScroll(scroll), *out = MakeScroll(scroll);
        in->PlaceAt(mp, CX + 1, CY + 1);
        out->PlaceAt(mp, CX + 4, CY);
        Note("floor_in", in);
        Note("floor_out", out);
        Cast(mp, k, fire, 20);
        Report("floor", Lost(p), "");
    }

    /* resistance: the leather armour takes (damage - hardness) once. Level 8
       rolls 8d6, at most 48, and the armour holds 56 points. */
    SetLevel(k, 8);
    {
        const char *name[5] = { "resist_none", "resist_flagged", "resist_innate", "resist_both", "resist_immune" };
        for (int c = 0; c < 5; ++c) {
            /* A resisted hit of 20 or less can be absorbed whole by the engine's
               AbsorbTable roll, so the player takes nothing. Each case but the immune
               one redresses and recasts until the player takes damage (up to 40 tries). */
            const int maxTries = c == 4 ? 1 : 40;
            int tries = 0;
            for (; tries < maxTries; ++tries) {
                if (!Dress(p, pack, armor, weapon, scroll, 1, true, &inPack)) {
                    Error("FIRE_ITEMS INCONCLUSIVE dress resist"); goto Done;
                }
                p->RemoveStati(RESIST);
                p->RemoveStati(IMMUNITY);
                if (c == 1 || c == 3) p->GainPermStati(RESIST, NULL, SS_MISC, AD_FIRE, 5, eres);
                if (c == 2 || c == 3) p->GainPermStati(RESIST, NULL, SS_MISC, AD_FIRE, 5, 0);
                if (c == 4) p->GainPermStati(IMMUNITY, NULL, SS_MISC, AD_FIRE, 0, 0);
                p->cHP = p->mHP + p->GetAttr(A_THP);
                gHP0 = (int)p->cHP;
                snprintf(xb, sizeof xb, " gear=%d tries=%d", (int)p->GearResistLevel(AD_FIRE), tries + 1);
                Cast(mp, k, fire, 1);
                if (Lost(p) > 0) break;
            }
            Report(name[c], Lost(p), xb);
        }
        p->RemoveStati(RESIST);
        p->RemoveStati(IMMUNITY);
    }

    /* spill: a pack with one hit point left burns up and drops its scroll. */
    SetLevel(k, 4);
    if (!Dress(p, pack, armor, weapon, scroll, 1, true, &inPack)) {
        Error("FIRE_ITEMS INCONCLUSIVE dress spill"); goto Done;
    }
    {
        Item *pk = p->InSlot(SL_PACK);
        pk->LoseHP(pk->GetHP() - 1);
        gT[0].thp = TotalHP(pk);
        const hObj sh = inPack->myHandle;
        Cast(mp, k, fire, 1);
        /* Where the pack's scroll lies now: on the player's square, or still held. */
        Item *s = isValidHandle(sh) ? oItem(sh) : NULL;
        snprintf(xb, sizeof xb, " scroll_exists=%d scroll_on_floor=%d", s ? 1 : 0,
            (s && !(s->Flags & F_DELETE) && s->m == mp && !s->Owner()) ? 1 : 0);
        Report("spill", Lost(p), xb);
    }

    /* which: BurnExposed's weapon-only and boots-only forms (for the contact aura and brimstone). */
    for (int w = 0; w < 2; ++w) {
        if (!Dress(p, pack, armor, weapon, scroll, 1, true, &inPack)) {
            Error("FIRE_ITEMS INCONCLUSIVE dress which"); goto Done;
        }
        Item *bt = Wear(p, FIND("boots"), SL_BOOTS);
        if (!bt) { Error("FIRE_ITEMS INCONCLUSIVE boots"); goto Done; }
        Note("boots", bt);
        EventInfo src; src.Clear();
        src.EActor = k; src.EMap = mp;
        SetSilence();
        p->BurnExposed(src, 12, w == 0 ? Creature::BURN_WEAPON : Creature::BURN_BOOTS);
        UnsetSilence();
        Report(w == 0 ? "which_weapon" : "which_boots", 0, "");
    }

    /* contact aura: the player strikes the azer, whose fire aura answers. The aura is
       set to 1d1+11 so it rolls 12 every time; the reader compares losses to the
       damage the player took, never to that number. */
    {
        TAttack *aura = TMON(azer)->GetAttk(A_AURA);
        if (!aura || aura->DType != AD_FIRE) {
            Error("FIRE_ITEMS INCONCLUSIVE azer has no fire aura"); goto Done;
        }
        aura->u.a.Dmg.Set(1, 1, 11);
        for (int c = 0; c < 2; ++c) {
            if (!Dress(p, pack, armor, weapon, scroll, 1, true, &inPack)) {
                Error("FIRE_ITEMS INCONCLUSIVE dress aura"); goto Done;
            }
            Item *w = p->InSlot(SL_WEAPON);
            if (c == 1) w->Remove(true);      /* unarmed: the staff is gone, 'weapon' reports gone */
            EventInfo e; e.Clear();
            e.EActor = p; e.EVictim = az; e.ETarget = az; e.EMap = mp;
            e.vHit = 100; e.vDef = 0; e.Terse = true;
            if (c == 0) {
                e.EItem = w; e.AType = A_SWNG;
                e.Dmg = p->DmgVal(S_MELEE, false);
                e.DType = (int8)w->DamageType(az);
                e.vThreat = (int8)w->Threat(p); e.vCrit = (int8)w->CritMult(p);
            } else {
                e.AType = A_PUNC;
                e.Dmg.Set(1, 2, 0);
                e.DType = AD_BLUNT;
                e.vThreat = 20; e.vCrit = 2;
            }
            SetSilence();
            ReThrow(EV_STRIKE, e);
            UnsetSilence();
            Report(c == 0 ? "aura_contact" : "aura_unarmed", Lost(p), "");
        }
    }

    /* a missile that hits a fire-aura monster: the shooter stands 4 squares away. */
    {
        if (!Dress(p, pack, armor, weapon, scroll, 1, true, &inPack)) {
            Error("FIRE_ITEMS INCONCLUSIVE dress arrow aura"); goto Done;
        }
        Monster *az2 = new Monster(azer);
        az2->PlaceAt(mp, CX + 4, CY, true);
        az2->Initialize(true);
        az2->mHP = az2->cHP = 10000;
        Item *b = Item::Create(bow), *a = Item::Create(arrow);
        a->Quantity = 1;
        Note("arrow", a);
        const int hp0 = (int)az2->cHP;
        LOFSetForcedRoll(20);
        SetSilence();
        Throw(EV_RATTACK, p, az2, b, a);
        UnsetSilence();
        LOFSetForcedRoll(0);
        snprintf(xb, sizeof xb, " hit=%d", (int)az2->cHP < hp0 ? 1 : 0);
        Report("arrow_aura", Lost(p), xb);
        SweepFloor();
        b->Remove(true);
        az2->Remove(true);
    }

    /* proximity aura: a mote of fire (1d1+11 every turn) beside the player and a kobold,
       with floor items around it. DoProxAttack is the monster's own per-turn call. */
    {
        const rID mote = FIND("mote of fire");
        TAttack *pa = mote ? TMON(mote)->GetAttk(A_PROX) : NULL;
        if (!pa || pa->DType != AD_FIRE) {
            Error("FIRE_ITEMS INCONCLUSIVE no mote of fire with a fire A_PROX"); goto Done;
        }
        pa->u.a.Dmg.Set(1, 1, 11);
        if (!Dress(p, pack, armor, weapon, scroll, 1, true, &inPack)) {
            Error("FIRE_ITEMS INCONCLUSIVE dress prox"); goto Done;
        }
        Monster *mo = new Monster(mote);
        mo->PlaceAt(mp, CX + 1, CY, true);
        mo->Initialize(true);
        mo->mHP = mo->cHP = 10000;
        Monster *k2 = new Monster(kob);
        k2->PlaceAt(mp, CX + 2, CY - 1, true);
        k2->Initialize(true);
        k2->mHP = k2->cHP = 10000;
        Floor(mp, "floor_scroll_in", scroll, armor, CX + 1, CY + 1, false);
        Floor(mp, "floor_armor_in", scroll, armor, CX + 2, CY + 1, true);
        Floor(mp, "floor_scroll_out", scroll, armor, CX + 3, CY + 1, false);
        SetSilence();
        mo->DoProxAttack();
        UnsetSilence();
        snprintf(xb, sizeof xb, " kobold_hurt=%d", (int)k2->cHP < 10000 ? 1 : 0);
        Report("prox_adjacent", Lost(p), xb);
        SweepFloor();
        mo->Remove(true);
        k2->Remove(true);
    }


    /* fire terrain: brimstone burns only the boots of a creature that crosses it; magma and a
       curtain of flame burn every exposed item. The roll can fall at or under an item's fire
       hardness, which burns nothing; the case tries again (up to 40 times, each from a fresh
       dress) until the creature's damage is over every tracked hardness. */
    {
        const rID brim = FIND("brimstone"), mag = FIND("magma"), curt = FIND("curtain of flame"),
                  wof = FIND("Wall of Fire"), boot = FIND("boots");
        if (!brim || !mag || !curt || !wof || !boot) {
            Error("FIRE_ITEMS INCONCLUSIVE missing terrain resource"); goto Done;
        }
        SetLevel(k, 4);
        int cxs[64], cys[64], cn = 0;
        k->PlaceAt(mp, 10, 24, true);
        CastDir(mp, k, wof, 14, 24);
        cn = FindTerrain(mp, curt, cxs, cys, 64);
        ClearTerrain(mp, curt, floor);
        k->PlaceAt(mp, CX - 5, CY, true);
        if (cn < 1) { Error("FIRE_ITEMS INCONCLUSIVE the Wall of Fire made no curtain"); goto Done; }
        const int sx = cxs[0], sy = cys[0];
        Error("FIRE_ITEMS curtain_squares=%d first=%d,%d", cn, sx, sy);

        const char *cname[3] = { "terrain_brimstone", "terrain_magma", "terrain_curtain" };
        for (int c = 0; c < 3; ++c) {
            const rID ter = c == 0 ? brim : c == 1 ? mag : curt;
            int tx = CX, ty = CY, tries = 0;
            if (c == 2) {
                k->PlaceAt(mp, 10, 24, true);
                CastDir(mp, k, wof, 14, 24);
                k->PlaceAt(mp, CX - 5, CY, true);
                tx = sx; ty = sy;
                p->PlaceAt(mp, tx, ty);
            } else
                mp->WriteTerra(CX, CY, ter);
            for (; tries < 40; ++tries) {
                if (!Dress(p, pack, armor, weapon, scroll, 1, true, &inPack)) {
                    Error("FIRE_ITEMS INCONCLUSIVE dress terrain"); goto Done;
                }
                Item *bt = Wear(p, boot, SL_BOOTS);
                if (!bt) { Error("FIRE_ITEMS INCONCLUSIVE terrain boots"); goto Done; }
                Note("boots", bt);
                CrossTerrain(mp, p, ter, c == 2, tx, ty);
                int maxhard = 0;
                for (int i = 0; i < gN; ++i)
                    if (gT[i].hard > maxhard) maxhard = gT[i].hard;
                if (Lost(p) > maxhard) break;
            }
            snprintf(xb, sizeof xb, " tries=%d", tries + 1);
            Report(cname[c], Lost(p), xb);
            if (c == 2) { ClearTerrain(mp, curt, floor); p->PlaceAt(mp, CX, CY); }
            else mp->WriteTerra(CX, CY, floor);
        }
        p->cHP = p->mHP + p->GetAttr(A_THP);

        /* an item lying on the fire burns every turn until it is gone; one on plain floor does not.
           The curtain case lays its scroll on the square BEFORE the wall appears. */
        const char *fname[3] = { "floor_brimstone", "floor_magma", "floor_curtain" };
        for (int c = 0; c < 3; ++c) {
            const rID ter = c == 0 ? brim : c == 1 ? mag : curt;
            const int fx = c == 2 ? sx : CX + 8, fy = c == 2 ? sy : CY + 8;
            gN = 0;
            if (c < 2) mp->WriteTerra(fx, fy, ter);
            Item *on = Floor(mp, "scroll_on", scroll, armor, fx, fy, false);
            Item *off = Floor(mp, "scroll_off", scroll, armor, 36, 27, false);
            (void)off;
            if (c == 2) {
                k->PlaceAt(mp, 10, 24, true);
                CastDir(mp, k, wof, 14, 24);
                k->PlaceAt(mp, CX - 5, CY, true);
            }
            const int onThere = (on && on->m == mp && !on->Owner()) ? 1 : 0;
            int goneAt, mono;
            BurnSeries(mp, 0, 400, &goneAt, &mono);
            snprintf(xb, sizeof xb, " on_floor=%d gone_at=%d mono=%d", onThere, goneAt, mono);
            Report(fname[c], 0, xb);
            SweepFloor();
            if (c == 2) ClearTerrain(mp, curt, floor); else mp->WriteTerra(fx, fy, floor);
        }
    }

    /* the contact aura's death trigger: the azer dies to the player's blow and its aura answers
       the killer; only the wielded weapon burns. */
    {
        if (!Dress(p, pack, armor, weapon, scroll, 1, true, &inPack)) {
            Error("FIRE_ITEMS INCONCLUSIVE dress aura death"); goto Done;
        }
        Monster *az3 = new Monster(azer);
        az3->PlaceAt(mp, CX + 1, CY, true);
        az3->Initialize(true);
        az3->mHP = az3->cHP = 1;
        Item *w = p->InSlot(SL_WEAPON);
        EventInfo e; e.Clear();
        e.EActor = p; e.EVictim = az3; e.ETarget = az3; e.EMap = mp;
        e.vHit = 100; e.vDef = 0; e.Terse = true;
        e.EItem = w; e.AType = A_SWNG;
        e.Dmg = p->DmgVal(S_MELEE, false);
        e.DType = (int8)w->DamageType(az3);
        e.vThreat = (int8)w->Threat(p); e.vCrit = (int8)w->CritMult(p);
        LOFSetForcedRoll(20);   /* inc-6hy34: a natural 1 always misses, so force the d20 */
        SetSilence();
        ReThrow(EV_STRIKE, e);
        UnsetSilence();
        LOFSetForcedRoll(0);
        snprintf(xb, sizeof xb, " dead=%d", (az3->isDead() || (az3->Flags & F_DELETE)) ? 1 : 0);
        Report("aura_death", Lost(p), xb);
        if (!(az3->Flags & F_DELETE)) az3->Remove(true);
    }

    /* fire and cold that travel: an item on the path and one off it (a scroll for fire, a glass potion for cold, because a scroll takes no cold damage at all; 2 squares off, 7 for the cold wolf whose breath may spread as a cone),
       and a kobold at the end of the path whose hurt shows the effect landed. */
    {
        const rID scorch = FIND("Scorcher"), farrow = FIND("Flame Arrow;blast"),
                  ice = FIND("Icelance"), drake = FIND("giant blue beetle"), potion = FIND("potion"),
                  wolf = FIND("winter wolf");
        if (!scorch || !farrow || !ice || !drake || !wolf || !potion) {
            Error("FIRE_ITEMS INCONCLUSIVE missing lane resource"); goto Done;
        }
        SetLevel(k, 4);
        struct Lane { const char *name; int x; rID eff; Creature *src; int off; bool cold; };
        Monster *dk = new Monster(drake), *wf = new Monster(wolf);
        dk->PlaceAt(mp, 15, CY, true); dk->Initialize(true); dk->mHP = dk->cHP = 10000;
        wf->PlaceAt(mp, 9, CY, true);  wf->Initialize(true); wf->mHP = wf->cHP = 10000;
        const Lane lanes[5] = {
            { "beam_fire",     CX - 5, scorch, k, 2, false },
            { "bolt_fire",     CX - 5, farrow, k, 2, false },
            { "breath_fire",   15,     0,      dk, 2, false },
            { "bolt_cold",     CX - 5, ice,    k, 2, true },
            { "breath_cold",   9,      0,      wf, 7, true },
        };
        for (int l = 0; l < 5; ++l) {
            const Lane &ln = lanes[l];
            gN = 0;
            Monster *kt = new Monster(kob);
            kt->PlaceAt(mp, ln.x, CY - 4, true);
            kt->Initialize(true);
            kt->mHP = kt->cHP = 10000;
            Floor(mp, "floor_on", ln.cold ? potion : scroll, armor, ln.x, CY - 2, false);
            Floor(mp, "floor_off", ln.cold ? potion : scroll, armor, ln.x + ln.off, CY - 2, false);
            if (ln.eff)
                CastAt(mp, ln.src, ln.eff, 1, ln.x, CY - 4);
            else {
                LOFSetForcedSaveThrowRoll(1);
                SetSilence();
                ThrowVal(EV_SATTACK, A_BREA, ln.src, kt);
                UnsetSilence();
                LOFClearForcedSaveThrowRoll();
            }
            snprintf(xb, sizeof xb, " hit=%d", (int)kt->cHP < 10000 ? 1 : 0);
            Report(ln.name, 0, xb);
            SweepFloor();
            kt->Remove(true);
        }
        dk->Remove(true);
        wf->Remove(true);
    }

Done:
    Error("FIRE_ITEMS done");
    p->Options[OPT_AUTOMORE] = more;
    theGame->PlayMode = playing;
}
