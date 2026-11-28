/* inc-qpiyc: opt-in oracle, enabled by INCURSION_NECR_HEAL_PROBE=1 and graded
   by tools/check_necr_heals_undead.sh. Called once, before the first key, from
   src/Main.cpp. Throws AD_NECR damage at a placed monster and logs one line:
     NECR_HEAL_PROBE case=<name> before=<n> after=<n> cap=<n> PASS|FAIL|INCONCLUSIVE
   Setup that fails logs INCONCLUSIVE, never PASS. No rule lives here. */
#define protected public
#include "Incursion.h"
#undef protected

static void NHLog(const char *cs, int before, int after, int cap, bool inconclusive, bool pass)
{
    Error("NECR_HEAL_PROBE case=%s before=%d after=%d cap=%d %s", cs, before, after, cap,
          inconclusive ? "INCONCLUSIVE" : pass ? "PASS" : "FAIL");
}

static void NHCase(Player *p, const char *cs, const char *name, int hp, bool wantUndead)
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
    p->PlaceAt(m, cx - 4, cy);
    Monster *v = new Monster(FIND(name));
    v->PlaceAt(m, cx, cy, true);
    v->CalcValues();
    Monster *r = new Monster(FIND("giant rat"));
    r->PlaceAt(m, cx + 1, cy, true);
    r->CalcValues();
    r->mHP = r->cHP = 1000;
    v->mHP = 400;
    v->cHP = hp;
    const int cap = v->mHP + v->Attr[A_THP];
    const int before = v->cHP;
    const bool wasPlay = theGame->PlayMode;
    theGame->PlayMode = true;
    ThrowDmg(EV_DAMAGE, AD_NECR, 20, "necr heal probe", r, v);
    theGame->PlayMode = wasPlay;
    const int after = v->cHP;
    if (v->isMType(MA_UNDEAD) != wantUndead) {
        NHLog(cs, before, after, cap, true, false);
        return;
    }
    bool pass;
    if (!wantUndead)
        pass = after < before;
    else if (before + 20 > cap)   /* the gap is smaller than the damage: capped */
        pass = after == cap;
    else
        pass = after == before + 20;
    NHLog(cs, before, after, cap, false, pass);
}

/* inc-qpiyc: entry point; see tools/check_necr_heals_undead.sh. */
void NecrHealProbe(Player *pl)
{
    if (!getenv("INCURSION_NECR_HEAL_PROBE")) return;
    static bool ran = false;
    if (ran) return;
    ran = true;
    if (!pl || !pl->m) {
        Error("NECR_HEAL_PROBE setup INCONCLUSIVE missing player or map");
        return;
    }
    pl->Options[OPT_AUTOMORE] = 1;
    NHCase(pl, "undead_heals", "ghoul", 200, true);
    NHCase(pl, "undead_capped", "ghoul", 399, true);
    NHCase(pl, "living_loses", "giant rat", 200, false);
    Error("NECR_HEAL_PROBE done");
}
