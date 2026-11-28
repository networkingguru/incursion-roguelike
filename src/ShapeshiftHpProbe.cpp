/* inc-ceujm: opt-in probe for a monster's hit points across a shape change.
   Off unless INCURSION_SHAPEHP_PROBE is set. Called from Game::Play
   (src/Main.cpp); read by tools/check_shapeshift_hp.sh. One SHAPEHP_PROBE
   line per fact, written to errors.log through Error(). */
#include "Incursion.h"

static void ShapeHpLine(const char *what, Monster *mn) {
    Error("SHAPEHP_PROBE: %s mID=%d mHP=%d cHP=%d THP=%d", what, (int)mn->mID,
        (int)mn->mHP, (int)mn->cHP, (int)mn->Attr[A_THP]);
}

void ShapeshiftHpProbe(Player *pl) {
    if (!getenv("INCURSION_SHAPEHP_PROBE"))
        return;
    if (!pl || !pl->m) {
        Error("SHAPEHP_PROBE: INCONCLUSIVE -- no live player and map");
        return;
    }
    const rID dragonID = FIND("gold dragon"), humanID = FIND("human");
    if (!dragonID || !humanID ||
        RES(dragonID)->Type != T_TMONSTER || RES(humanID)->Type != T_TMONSTER) {
        Error("SHAPEHP_PROBE: INCONCLUSIVE -- missing gold dragon or human");
        return;
    }
    Map *mp = pl->m;
    int16 tx = -1, ty = -1;
    for (int d = 2; d <= 6 && tx < 0; ++d)
        for (int dx = -d; dx <= d && tx < 0; ++dx)
            for (int dy = -d; dy <= d && tx < 0; ++dy) {
                const int16 nx = pl->x + dx, ny = pl->y + dy;
                if (!mp->InBounds(nx, ny) || mp->SolidAt(nx, ny)) continue;
                if (mp->FCreatureAt(nx, ny)) continue;
                tx = nx; ty = ny;
            }
    if (tx < 0) {
        Error("SHAPEHP_PROBE: INCONCLUSIVE -- no open floor");
        return;
    }
    Monster *mn = new Monster(dragonID);
    mn->CalcValues();
    mn->PlaceAt(mp, tx, ty, true);
    const bool wasInPlay = theGame->PlayMode;
    theGame->PlayMode = true;
    mn->Initialize(false);
    mn->cHP = mn->mHP - 10; /* wounded, so a percent rescale shows */
    ShapeHpLine("TRUE", mn);
    /* The call the monster AI makes for ACT_SHIFT (src/Monster.cpp). */
    ThrowEff(EV_SHIFT, humanID, mn);
    ShapeHpLine("HUMAN", mn);
    ThrowEff(EV_SHIFT, dragonID, mn);
    ShapeHpLine("BACK", mn);
    theGame->PlayMode = wasInPlay;
    Error("SHAPEHP_PROBE: DONE");
}
