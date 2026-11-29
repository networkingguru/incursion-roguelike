/* inc-0hdyu: opt-in probe for the bullseye lantern's cone of light. Off unless INCURSION_CONE_LIGHT_PROBE is set.
   Called from Game::Play (src/Main.cpp); graded by tools/check_cone_light.sh. It builds a dark room with two wall
   segments, strips the player's light and weapons, puts a bullseye lantern in the light slot, then: step A moves the
   player one square northeast; step B punches a hobgoblin placed to the west; step C throws a dagger at a hobgoblin
   placed off every 8-way axis; step D casts a spell at a creature northwest-ish. After each step it logs the lantern source's footprint (Light.cpp LightSourceReport)
   and the room, as CONE_LIGHT lines. The attack rolls are forced, so no roll decides a step. */
#include <stdarg.h>
#define protected public   /* Character::Spells, as WeaponLightProbe does for Item::Plus */
#include "Incursion.h"
#undef protected
#include "Light.h"

extern void LOFSetForcedRoll(int8 r);

namespace {

// no-family
const int PX = 20, PY = 17;   /* the player's start square */
const int WALL_NE_X = 27, WALL_NE_Y0 = 9, WALL_NE_Y1 = 13;    /* a wall segment in the northeast cone of step A */
const int WALL_W_X = 13, WALL_W_Y0 = 14, WALL_W_Y1 = 18;      /* a wall segment in the west cone of step B */
// end no-family

bool InBlock(int x, int y) { return x >= 4 && x <= 38 && y >= 5 && y <= 29; }

void Refresh(Player *pl) {
    pl->CalcValues();
    pl->InfraRange = pl->ShadowRange = 0;   /* infravision and shadow sight light nothing here */
    pl->MyTerm->AdjustMap(pl->x, pl->y, true);
    pl->UpdateMap = 1;
    pl->MyTerm->ShowMap();
}

void Strip(Creature *c, int slot) {
    Item *it = c->InSlot(slot);
    if (!it) return;
    EventInfo t; t.Clear(); t.EActor = c; t.EItem = it; t.EParam = slot;
    SetSilence();
    c->TakeOff(t);
    UnsetSilence();
    it->Remove(true);
}

void Build(Map *mp, Player *pl, rID floor, rID wall) {
    Thing *obj; int index;
    for (;;) {
        Thing *remove = NULL;
        MapIterate(mp, obj, index)
            if (obj != pl) { remove = obj; break; }
        if (!remove) break;
        remove->Remove(true);
    }
    pl->PlaceAt(mp, PX, PY);
    const rID region = mp->RegionAt(pl->x, pl->y);
    Rect rect(0, 0, mp->SizeX() - 1, mp->SizeY() - 1);
    for (int y = 0; y < mp->SizeY(); ++y)
        for (int x = 0; x < mp->SizeX(); ++x) {
            bool w = !InBlock(x, y) ||
                (x == WALL_NE_X && y >= WALL_NE_Y0 && y <= WALL_NE_Y1) ||
                (x == WALL_W_X && y >= WALL_W_Y0 && y <= WALL_W_Y1);
            mp->WriteAt(rect, x, y, w ? wall : floor, region, PRIO_MAX, true);
            mp->At(x, y).Lit = false;
            mp->At(x, y).Bright = false;
            mp->At(x, y).Dark = false;
        }
    pl->CalcVision();
}

Monster *Place(Map *mp, rID kind, int x, int y) {
    Monster *k = new Monster(kind);
    k->mHP = k->cHP = 500;
    k->CalcValues();
    k->PlaceAt(mp, x, y, true);
    return k;
}

/* One step's lines: the header, the footprint rows, the terrain rows. tx,ty: the attack target, or -1. */
void Report(Map *mp, Player *pl, const char *tag, int tx, int ty) {
    char grid[32 * 32];
    uint8 bright[32 * 32];
    int n = 0, fdx = 0, fdy = 0;
    int16 r = 0;
    LightRGB c = { 0, 0, 0 };
    Item *li = pl->InSlot(SL_LIGHT);
    const bool ok = LightSourceReport(mp, pl->x, pl->y, &n, &r, &c, &fdx, &fdy, grid, (int)sizeof grid, bright);
    const int f = (int)pl->Facing;
    Error("CONE_LIGHT: STEP %s player=%d,%d facing=%d facingvec=%d,%d target=%d,%d found=%d sources=%d r=%d base=%d color=%d,%d,%d srcvec=%d,%d",
          tag, (int)pl->x, (int)pl->y, f, f >= 0 && f <= LAST_DIR ? (int)DirX[f] : 0, f >= 0 && f <= LAST_DIR ? (int)DirY[f] : 0,
          tx, ty, ok ? 1 : 0, n, (int)r, li ? (int)li->GetLightRange() : -1, c.r, c.g, c.b, fdx, fdy);
    if (!ok) return;
    const int w = 2 * r + 1;
    for (int row = 0; row < w; ++row) {
        char line[40], ter[40];
        for (int col = 0; col < w; ++col) {
            line[col] = grid[row * w + col];
            const int x = pl->x - r + col, y = pl->y - r + row;
            ter[col] = !mp->InBounds(x, y) || mp->OpaqueAt(x, y) ? '#' : '.';
        }
        line[w] = ter[w] = 0;
        char hex[80];   /* BRT: two hex digits per cell, the footprint weight the engine adds, 00 outside it */
        for (int col = 0; col < w; ++col) snprintf(hex + 2 * col, 3, "%02x", (unsigned)bright[row * w + col]);
        Error("CONE_LIGHT: BRT %s %d %s", tag, row - r, hex);
        Error("CONE_LIGHT: ROW %s %d %s", tag, row - r, line);
        Error("CONE_LIGHT: TER %s %d %s", tag, row - r, ter);
    }
}

}  // namespace

/* inc-0hdyu: the cone-light probe, run by tools/check_cone_light.sh. */
void ConeLightProbe(Player *pl) {
    if (!getenv("INCURSION_CONE_LIGHT_PROBE"))
        return;
    if (!pl || !pl->m) {
        Error("CONE_LIGHT: INCONCLUSIVE -- no live player and map");
        return;
    }
    Map *mp = pl->m;
    const rID floor = FIND("floor"), wall = FIND("dungeon wall"), hob = FIND("hobgoblin"),
              lantern = FIND("bullseye lantern"), dagger = FIND("dagger");
    if (!floor || !wall || !hob || !lantern || !dagger || mp->SizeX() < 44 || mp->SizeY() < 34) {
        Error("CONE_LIGHT: INCONCLUSIVE -- missing floor, dungeon wall, hobgoblin, bullseye lantern or dagger, or the map is under 44x34");
        return;
    }
    const bool wasPlay = theGame->PlayMode;
    theGame->PlayMode = true;
    pl->Options[OPT_ANIMATION] = 0;
    Build(mp, pl, floor, wall);
    LightFlashClearAll();
    Strip(pl, SL_LIGHT); Strip(pl, SL_WEAPON); Strip(pl, SL_READY);
    Item *it = Item::Create(lantern);
    if (!it) { Error("CONE_LIGHT: INCONCLUSIVE -- no lantern"); theGame->PlayMode = wasPlay; return; }
    SetSilence();
    ThrowVal(EV_WIELD, SL_LIGHT, pl, NULL, it);
    UnsetSilence();
    pl->CalcValues();
    if (pl->InSlot(SL_LIGHT) != it) { Error("CONE_LIGHT: INCONCLUSIVE -- the lantern did not go into the light slot"); theGame->PlayMode = wasPlay; return; }
    Refresh(pl);
    Error("CONE_LIGHT: START %d,%d", (int)pl->x, (int)pl->y);

    /* Step A: one step northeast. */
    SetSilence();
    ThrowDir(EV_MOVE, NORTHEAST, pl);
    UnsetSilence();
    Refresh(pl);
    Report(mp, pl, "A", -1, -1);

    /* Step B: a punch at the hobgoblin west of the player. */
    Monster *w = Place(mp, hob, pl->x - 1, pl->y);
    LOFSetForcedRoll(20);
    SetSilence();
    ThrowVal(EV_NATTACK, 0, pl, w);   /* the unarmed blow a step into the monster makes */
    UnsetSilence();
    LOFSetForcedRoll(0);
    Refresh(pl);
    Report(mp, pl, "B", w->x, w->y);

    /* Step C: a thrown dagger at a hobgoblin 5 east and 3 south, a bearing 31 degrees below east. */
    Monster *s = Place(mp, hob, pl->x + 5, pl->y + 3);
    Item *dg = Item::Create(dagger);
    LOFSetForcedRoll(20);
    SetSilence();
    Throw(EV_RATTACK, pl, s, NULL, dg);
    UnsetSilence();
    LOFSetForcedRoll(0);
    Refresh(pl);
    Report(mp, pl, "C", s->x, s->y);

    /* Step D: Magic Missile cast through the normal path (Creature::Cast) at a hobgoblin 2 west and 4 north, a bearing 18 degrees off
       northwest. The spell is made inherent so it needs no book, and the mana option is on, so neither stops the cast. */
    const rID missile = FIND("Magic Missile");
    Monster *n = Place(mp, hob, pl->x - 2, pl->y - 4);
    if (!missile || !pl->isCharacter()) { Error("CONE_LIGHT: INCONCLUSIVE -- no Magic Missile or no character"); theGame->PlayMode = wasPlay; return; }
    const int sp = theGame->SpellNum(missile);
    pl->Spells[sp] |= SP_KNOWN | SP_INHERENT;
    pl->Options[OPT_INF_MANA] = 1;
    EventInfo ce; ce.Clear();
    ce.EActor = pl; ce.EMap = mp; ce.eID = missile; ce.isSpell = true; ce.ETarget = n; ce.EVictim = n;
    SetSilence();
    ReThrow(EV_CAST, ce);
    UnsetSilence();
    Refresh(pl);
    Report(mp, pl, "D", n->x, n->y);

    theGame->PlayMode = wasPlay;
    Error("CONE_LIGHT: DONE");
}
