/* inc-procw: opt-in oracle, enabled by INCURSION_MONSTER_DISARM_PROBE=1 and
   graded by tools/check_monster_disarm.sh. Called once, before the first key,
   from src/Main.cpp. For each monster it places the monster beside the player,
   runs the real Monster::ChooseAction 40 times, and counts the turns on which
   the planner offered ACT_DISARM (the candidate list the turn built). It then
   throws the A_DISA maneuver at the player 30 times. Logs, per case:
     MONSTER_DISARM_PROBE case=<name> force=<0|1> turns=<n> melee=<n> offered=<n> PASS|FAIL|INCONCLUSIVE
     MONSTER_DISARM_PROBE case=<name>_maneuver calls=<n> aborts=<n> weapon_kept=<0|1> PASS|FAIL|INCONCLUSIVE
   Setup that fails logs INCONCLUSIVE, never PASS. No rule lives here. */
#define protected public
#include "Incursion.h"
#undef protected

// no-family
static const int TURNS = 40, CALLS = 30;
// end no-family

static void MDWield(Creature *c, const char *base)
{
    Item *it = Item::Create(FIND(base));
    if (!it) return;
    c->GainItem(it, false);
    EventInfo w; w.Clear();
    w.EActor = c; w.EItem = it; w.EParam = SL_WEAPON;
    c->Wield(w);
}

static void MDCase(Player *p, const char *cs, const char *name, bool wantDisarm)
{
    Map *m = p->m;
    for (Thing *t = m->FirstThing(); t; ) {
        Thing *next = m->NextThing();
        if (t != p) t->Remove(true);
        t = next;
    }
    int cx = m->SizeX() / 2, cy = m->SizeY() / 2;
    rID floor_ = FIND("Floor");
    for (int x = cx - 6; x <= cx + 6; ++x)
        for (int y = cy - 5; y <= cy + 5; ++y)
            m->WriteTerra(x, y, floor_);
    p->PlaceAt(m, cx, cy);
    p->mHP = p->cHP = 30000;
    if (!p->InSlot(SL_WEAPON)) MDWield(p, "long sword");
    Item *pw = p->InSlot(SL_WEAPON);

    const bool wasPlay = theGame->PlayMode;
    theGame->PlayMode = true;
    Monster *mn = new Monster(FIND(name));
    mn->CalcValues();
    TMON(mn->tmID)->GrantGear(mn, mn->tmID, true);
    TMON(mn->tmID)->PEvent(EV_BIRTH, mn, mn->tmID);
    mn->PlaceAt(m, cx + 1, cy, true);
    mn->Initialize(false);
    mn->RemoveStati(ASLEEP);
    if (!mn->InSlot(SL_WEAPON)) MDWield(mn, "long sword");
    mn->mHP = mn->cHP = 30000;
    const int force = getenv("INCURSION_DISARM_FORCE") ? 1 : 0;

    int turns = 0, melee = 0, offered = 0;
    for (int i = 0; i < TURNS && !mn->isDead() && !p->isDead(); ++i) {
        mn->Timeout = 0;
        p->mHP = p->cHP = 30000;   /* a golem's slam must not end the run */
        mn->ChooseAction();
        ++turns;
        if (mn->OfferedSpecial(ACT_WATTACK, 0) || mn->OfferedSpecial(ACT_NATTACK, 0)) ++melee;
        if (mn->OfferedSpecial(ACT_DISARM, 0)) ++offered;
    }
    const bool armed = mn->InSlot(SL_WEAPON) != NULL;
    bool inconclusive = !pw || !force || mn->isDead() || p->isDead();
    bool pass;
    if (wantDisarm) { pass = offered >= 1; }
    else {
        pass = offered == 0;
        if (melee < TURNS / 2) inconclusive = true;   /* never reached the melee branch */
    }
    Error("MONSTER_DISARM_PROBE case=%s force=%d turns=%d melee=%d offered=%d armed=%d %s",
          cs, force, turns, melee, offered, (int)armed,
          inconclusive ? "INCONCLUSIVE" : pass ? "PASS" : "FAIL");

    if (!wantDisarm) {
        /* The maneuver itself: every call must abort, and the weapon must stay. */
        Item *w0 = p->InSlot(SL_WEAPON);
        int aborts = 0;
        for (int i = 0; i < CALLS; ++i) {
            mn->Timeout = 0;
            p->mHP = p->cHP = 30000;
            if (ThrowVal(EV_SATTACK, A_DISA, mn, (Thing *)p) == ABORT) ++aborts;
        }
        const int kept = (w0 && p->InSlot(SL_WEAPON) == w0) ? 1 : 0;
        Error("MONSTER_DISARM_PROBE case=%s_maneuver calls=%d aborts=%d weapon_kept=%d %s",
              cs, CALLS, aborts, kept,
              (!w0 || mn->isDead() || p->isDead()) ? "INCONCLUSIVE"
              : (aborts == CALLS && kept) ? "PASS" : "FAIL");
    }
    theGame->PlayMode = wasPlay;
}

/* inc-procw: entry point; see tools/check_monster_disarm.sh. */
void MonsterDisarmProbe(Player *pl)
{
    if (!getenv("INCURSION_MONSTER_DISARM_PROBE")) return;
    static bool ran = false;
    if (ran) return;
    ran = true;
    if (!pl || !pl->m) {
        Error("MONSTER_DISARM_PROBE setup INCONCLUSIVE missing player or map");
        return;
    }
    pl->Options[OPT_AUTOMORE] = 1;
    MDCase(pl, "handless", "giant dragonfly", false);
    MDCase(pl, "mindless", "flesh golem", false);
    MDCase(pl, "control", "kobold", true);
    Error("MONSTER_DISARM_PROBE done");
}
