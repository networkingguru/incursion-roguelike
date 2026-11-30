/* inc-khgjs: opt-in probe for a victimless EV_PUSH sent to a STUCK creature
   (INCURSION_STUCK_PUSH_PROBE). Caller: Game::Play (src/Main.cpp). Reader:
   tools/check_stuck_push.sh. Creature::BullRush sends its follow-up push with
   no victim; Creature::Walk's STUCK block once dereferenced it. The probe
   sticks the player and sends that same event. It logs where the player stood
   before and after and the push result; the reader holds the expectation. */
#include "Incursion.h"

/* inc-khgjs: off unless INCURSION_STUCK_PUSH_PROBE is set. */
void StuckPushProbe(Player *p) {
    if (!getenv("INCURSION_STUCK_PUSH_PROBE")) return;
    if (!p || !p->m) { Error("STUCK_PUSH INCONCLUSIVE no player or map"); return; }
    const bool playing = theGame->PlayMode;
    theGame->PlayMode = true;
    p->GainPermStati(STUCK, NULL, SS_MISC, STUCK_WEB, 20);
    if (!p->HasStati(STUCK)) {
        Error("STUCK_PUSH INCONCLUSIVE player not stuck");
        theGame->PlayMode = playing;
        return;
    }
    const int x0 = p->x, y0 = p->y;
    const int hp0 = (int)p->cHP;
    Error("STUCK_PUSH begin x=%d y=%d", x0, y0);
    /* The event BullRush sends: actor is the pushed creature, no victim. */
    const int r = (int)ThrowXY(EV_PUSH, x0 + 1, y0, p);
    Error("STUCK_PUSH result=%d moved=%d dmg=%d stuck=%d", r,
        (p->x != x0 || p->y != y0) ? 1 : 0, hp0 - (int)p->cHP,
        p->HasStati(STUCK) ? 1 : 0);
    Error("STUCK_PUSH done");
    theGame->PlayMode = playing;
}
