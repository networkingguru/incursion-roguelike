/* CREATURE.CPP -- See the Incursion LICENSE file for copyright information.

     General repository for member functions of the Creature class,
   including functions which govern stati (which were initially
   exclusive to Creatures, then extended to apply to all Things),
   fields and so forth.

     Creature::Creature(rID mID, int8 Type)
     void Creature::SetImage()
     void Creature::IdentifyMon()
     void Creature::IdentifyTemp(rID tID)
     void Creature::MakeNoise(int16 radius)
     void Creature::Multiply(int16 val, bool split, bool msg)
     void Creature::DoAttrDeath()
     bool Creature::isFlanking(Creature *c)
     int16 Creature::GetAgeCatagory()
     EvReturn Creature::Event(EventIndo &e)
     void Creature::ExtendedAction()
     void Creature::HaltAction(bool force_halt)
     void Player::RunDir(Dir d)
     bool Player::RunTo(int16 tx, int16 ty, bool *declined)
     void Creature::DoTurn()
     EvReturn Character::Event(EventInfo &e)
     bool Creature::isBoosted(int8 at)
     bool Creature::isDrained(int8 at)
     void Creature::GainInherentBonus(int16 at, int16 mag, bool msg)
     int16 Creature::HungerState()
     int16 Creature::ChallengeRating()
     bool Creature::LoseFatigue(int16 amt,bool avoid)
     int16 Creature::onPlane()
     bool Creature::isFlying()
     bool Creature::isInvisTo()
     bool Creature::isRealTo()
     uint8 Creature::Encumbrance()
     int32 Creature::MaxPress()
     EvReturn Creature::Talk(EventInfo &e)
     rID Creature::Race_mID()
     void Creature::AddTemplate(rID tID)
     TAttack* Creature::__GetNAttk(int8 v)
     TAttack* Creature::__GetNAttk2(int8 v)
     TAttack* Creature::GetAttk(int8 typ)
     bool Creature::HasMFlag(uint8 fl)
     bool Creature::HasFeat(int16 n)
     bool Creature::HasAbility(int16 n)
     int16 Creature::AbilityLevel(int16 n)
      
*/


#include "Incursion.h"
#include "HideCheck.h"

/* Reproduction probe for bead inc-akac: does Feed upon Pain run a tally
   across hits and stack by level? Set INCURSION_PAIN_PROBE=1 and every landed
   strike writes one line to logs/pain.log naming the actor, its ability level,
   the damage, the tally before and after and the hit points actually healed.
   Off and free otherwise. tools/check_feed_upon_pain.sh reads it. */
static void PainProbeNote(Creature *actor, int dmg, int level,
    int tallyBefore, int tallyAfter, int healed)
{
    static int on = -1;
    static FILE *f = NULL;
    char path[1024];

    if (on == -1)
        on = getenv("INCURSION_PAIN_PROBE") ? 1 : 0;
    if (!on || !actor)
        return;
    if (!f) {
        snprintf(path, sizeof(path), "%slogs/pain.log",
            (const char*)T1->IncursionDirectory);
        f = fopen(path, "a");
        if (!f)
            return;
    }
    fprintf(f, "turn %u: feed actor=<%s> level=%d dmg=%d tally_before=%d "
        "tally_after=%d healed=%d\n", (unsigned)theGame->Turn,
        (const char*)actor->Name(0), level, dmg, tallyBefore, tallyAfter,
        healed);
    fflush(f);
}

Creature::Creature(rID _mID, int16 _Type):
    Thing(0,_Type)
{
  tmID = mID = _mID;
  ASSERT(TMON(mID));
  Flags = F_SOLID;

  ts.tCount = 0; 

  if (HasMFlag(M_ALL_FEMALE))
    StateFlags |= MS_FEMALE;
  else if (random(100) > 49)
    if (!(HasMFlag(M_NEUTER) || HasMFlag(M_ALL_MALE)))
      StateFlags |= MS_FEMALE;
  cFP = Attr[A_FAT] = 0;
  ManaPulse = 0;
  QuietTurns = 0;
  Facing = CENTER; /* inc-0hdyu */
  LightAverseWasBright = false;
  /* inc-30ps: no in-class initialiser gives TouchDef (field 286) a value,
     so a creature loaded from a save written before that field existed
     would otherwise hold whatever the allocator left until its first real
     CalcValues(). Zero here matches Attr[]'s own zero start above. */
  TouchDef = 0;
}

/* inc-0hdyu: Facing is the 8-way direction nearest the true bearing (ConeFacing,
   src/Light.cpp), so the target lies inside the cone the facing lights. */
void Creature::FaceSquare(int16 tx, int16 ty)
  {
    Dir d = ConeFacing(tx - x, ty - y);
    if (d != CENTER) Facing = d;
  }

void Creature::FaceThing(Thing *t)
  {
    if (t && t->m == m) FaceSquare(t->GetX(), t->GetY());
  }
                                    
void Creature::SetImage()         
  {
    int16 i;
    Player *pl = m ? oPlayer(m->pl[0]) : theGame->GetPlayer(0);
    Glyph oImg = Image;
    int16 oFlags = (int16)Flags;
    Image = TMON(mID)->Image;

    if (isPlayer() && !HasStati(POLYMORPH))
      Image = GLYPH_PLAYER | (Image & GLYPH_COLOUR_MASK);

    if (HasStati(DISGUISED))
      Image = TMON(((Monster*)GetStatiObj(DISGUISED))->mID)->Image;
    
    Flags &= ~F_INVIS;

    if (!(StateFlags & MS_KNOWN)) {
      TAttack *ta = TMON(mID)->GetAttk(A_SEEM);
      if (ta) 
        Image = TMON(ta->u.xID)->Image;
      }

    StatiIterNature(this,TEMPLATE)
        if (S->Mag) {
          TTemplate *tt = TTEM(S->eID);
          if (tt->NewImage & GLYPH_ID_MASK)
            Image = (Image & GLYPH_ATTR_MASK) | (tt->NewImage & GLYPH_ID_MASK);
          if (tt->NewImage & GLYPH_ATTR_MASK)
            Image = (Image & GLYPH_ID_MASK) | (tt->NewImage & GLYPH_ATTR_MASK);
          }
    StatiIterEnd(this)



    if (isPlayer())
      if (thisp->Opt(OPT_PLAYER_COL) != 16)
        Image = (Image & (GLYPH_BACK_MASK | GLYPH_ID_MASK)) | GLYPH_FORE(thisp->Opt(OPT_PLAYER_COL));

    if (pl && pl->Opt(OPT_HIGH_FRIEND) && pl != this) 
      if (!isHostileTo(pl))
        Image |= (ts.getLeader() == pl) ?  GLYPH_BACK(SKYBLUE) : GLYPH_BACK(CYAN);
      
      
    if (HasStati(INVIS)) {
      /* This would obviously need to be rewritten for multiplayer */
      if (pl == this)
        Image = (Image & (GLYPH_BACK_MASK | GLYPH_ID_MASK)) | GLYPH_FORE(BLUE);
      else {
        Flags |= F_INVIS;
        if (pl && pl->Opt(OPT_HIGH_INVIS))
          if (!(Image & GLYPH_BACK_MASK))
            Image |= GLYPH_BACK(BLUE);
        }
      }
    
    if (HasStati(HIDING)) {
      if (pl == this)
		  Image = (Image & (GLYPH_FORE_MASK | GLYPH_ID_MASK)) | GLYPH_BACK(BLUE);
      else {
        Flags |= F_INVIS;
        if (pl && pl->Opt(OPT_HIGH_HIDE))
          if (!(Image & GLYPH_BACK_MASK))
			  Image |= GLYPH_BACK(BLUE);
        }
      }
    if (pl && pl->Opt(OPT_HIGH_SLEEP) && pl != this) {
      if (HasStati(SLEEPING) || HasStati(PARALYSIS,PARA_HELD))
		  if (!(Image & GLYPH_BACK_MASK))
			Image |= GLYPH_BACK(GREEN);
    }

    if (pl && pl->Opt(OPT_HIGH_MALADY) && pl != this)
      if (!(Image & GLYPH_BACK_MASK)) {
        bool stuck = false;
        bool prone = false; 
        int badStati[] = { BLIND, STUNNED, CONFUSED, PARALYSIS,
          STUCK, PRONE, NAUSEA, BLEEDING, CHOKING, STONING, 0 } ;
        for (i=0;badStati[i];i++) {
          if (HasStati(badStati[i])) {
            stuck |= (badStati[i] == STUCK);
            prone |= (badStati[i] == PRONE);
			Image |= GLYPH_BACK(BROWN);
          }
        } 
        if (stuck && prone)
			Image = (Image & (GLYPH_FORE_MASK | GLYPH_ID_MASK)) | GLYPH_BACK(YELLOW);
      }

    if (pl && (onPlane() != pl->onPlane())) {
      if ((!isMType(MA_VORTEX) && !isMType(MA_SPIRIT) &&
          !isMType(MA_WRAITH)) || pl->onPlane() != PHASE_MATERIAL)
        switch (onPlane())
          {
            case PHASE_ETHEREAL:
				Image = (Image & (GLYPH_BACK_MASK | GLYPH_ID_MASK)) + GLYPH_FORE(BROWN);
            break;
            case PHASE_ASTRAL:
				Image = (Image & (GLYPH_BACK_MASK | GLYPH_ID_MASK)) + GLYPH_FORE(AZURE);
            break;
            case PHASE_NEGATIVE:
				Image = (Image & (GLYPH_BACK_MASK | GLYPH_ID_MASK)) + GLYPH_FORE(BLUE);
            break;
            case PHASE_MATERIAL:
				Image = (Image & (GLYPH_BACK_MASK | GLYPH_ID_MASK)) + GLYPH_FORE(WHITE);
            break;
            case PHASE_SHADOW:
				Image = (Image & (GLYPH_BACK_MASK | GLYPH_ID_MASK)) + GLYPH_FORE(SHADOW);
            break;
          }
      if (pl->Opt(OPT_HIGH_INVIS) && onPlane() == PHASE_ETHEREAL)
		  if (!(Image & GLYPH_BACK_MASK))
			Image |= GLYPH_BACK(BLUE);
      }


    #if 0
    /* Handled in Map::Update() */
    if (GLYPH_FORE_VALUE(Image) == GLYPH_BACK_VALUE(Image)) {
      if (Image & GLYPH_BACK_MASK)
		  Image &= (GLYPH_BACK_MASK | GLYPH_ID_MASK);
      else
        Image |= GLYPH_FORE(BRIGHT_MASK);
      }
    #endif

    
    if (theGame->InPlay() && x > -1)
      if (Image != oImg || oFlags != Flags)
        m->Update(x,y);
    
  }

void Map::ResetImages()
  {
    Thing *t; int16 i;
    MapIterate(this,t,i)
      if (t->isCreature()) {
        t->SetImage();
        if (T1->getMap() == this &&
            T1->GetMode() == MO_PLAY)
          Update(t->x, t->y);
        }
  }

void Creature::IdentifyMon()
  {
    int16 i; String oldname;
    if (m) {
      for (i=0;i!=MAX_PLAYERS && m->pl[i];i++)
        if (oPlayer(m->pl[i])->XPerceives(this))
          goto IsSeen;
      return;
      }
    IsSeen:

    if (!(StateFlags & MS_KNOWN)) {
//IsUnknown:
      oldname = Name(0);
      StateFlags |= MS_KNOWN;
      SetImage();
      if (stricmp(oldname,Name(0)) != 0)
        IDPrint(NULL, "That <str> must be an <Obj>!",
                 (const char*)oldname, this);
      }
  }
  
Item* Creature::ConsumeRope(uint32 feet) {
    Item *it;
    int16 c;
    bool found; 

    found = false;
    c = 0;
    ASSERT(feet % 5 == 0);

    for (it=FirstInv();it;it=NextInv())
        if (TITEM(it->iID)->HasFlag(IT_ROPE)) {
            found = true;
            if (it->Quantity*5 >= feet) {
                Candidates[c++] = it->myHandle;
                if (isPlayer())
                    thisp->MyTerm->LOption(it->Name(NA_LONG|NA_MECH),it->myHandle);
            }
        }

    if (c == 0) {
        IPrint(found ? "You don't have enough contiguous rope." :
            "You don't have any rope.");
        return NULL;
    }
    if (c == 1) {
        if (isPlayer())
            thisp->MyTerm->LOptionClear();
        it = oItem(Candidates[0]);
        goto FoundRope;
    }
    if (isPlayer()) { 
        hObj hRope;
        hRope = thisp->MyTerm->LMenu(MENU_ESC|MENU_BORDER, "Choose a Rope:");
        if (hRope == -1)
            return NULL;
        it = oItem(hRope);
    } else
        it = oItem(Candidates[random(c)]);

FoundRope:
    if (it->Quantity*5 > feet) {
        Item *it2;
        it2 = it->TakeOne();
        it2->SetQuantity(feet/5);
        it->SetQuantity(it->GetQuantity() + 1 - (feet/5));
        it = it2;
    }

    it->Remove(false);
    return it;
}
    

void Creature::IdentifyTemp(rID tID) {
    StatiIterNature(this,TEMPLATE)
      if (S->eID == tID)
        if (S->Mag == 0) {
          if (!m || isDead()) {
            S->Mag = 1;
            SetImage();
          } else {
            for(int16 j=0;j!=MAX_PLAYERS;j++)
              if (Player *p = oPlayer(m->pl[j]))
                if (p != this)
                  if (p->XPerceives(this)) {
                    S->Mag = 1;
                    SetImage();
                    IDPrint(NULL, "This must be an <Obj>!",this);
                    }
          }
        } 
    StatiIterEnd(this)
}

void Map::MakeNoiseXY(int16 x, int16 y, int16 radius)
{
  Creature *cr;
  if (radius <= 0) return; 
  if (FieldAt(x,y,FI_SILENCE)) return; 
  for (int dx = -radius; dx <= radius; dx++) 
    for (int dy = -radius; dy <= radius; dy++) {
      int xx = x + dx;
      int yy = y + dy; 
      if (!InBounds(xx,yy) || dist(x,y,xx,yy) > radius ||
          FieldAt(x,y,FI_SILENCE))
        continue; 
      
      /* Nested FCreatureAt loop issue -- fix later */
      for (cr=FCreatureAt(xx,yy);cr;cr=NULL /* NCreatureAt(xx,yy) */) {
        /* Should this be more than just SLEEP_NATURAL? A Sleep
           spell should be disrupted by noise, perhaps? */
        cr->Awaken(SLEEP_NATURAL);
        /* inc-u3dp phase 4: a heard noise distracts every creature in range
           except the noise maker itself (the creature on the noise's own
           square). No roll is made here -- this is not a hide/spot check. */
        if (cr->x != x || cr->y != y)
          HideSetKey(cr, HK_DISTRACT, NULL, 1);
        /* Reveal location to monsters */
        if (!cr->HasStati(ASLEEP))
          cr->ts.HearNoise(cr,(uint8)x,(uint8)y);
      }
    }
  }
    
void Creature::MakeNoise(int16 radius)
  {
    Creature *c;
    if (Flags & F_DELETE)
      return;
    c = (Creature *)GetStatiObj(MOUNT);
    if (!c) c = this; 
    if (!c || !c->m || c->x == -1)
      return;
    if (c->inField(FI_SILENCE)) 
      return;
    Reveal(true);
    if (HasStati(INVIS) || HasStati(INVIS_TO))
      RippleCheck(radius);
    /* upstream: base-code defect, the fix is ours. inc-upw.37, tier Observed,
       SENT 2026-08-20 as rmtew#40 comment 5358799776. It is upstream's because it
       is plain C++ control flow: the guard eleven lines above runs BEFORE the
       call that invalidates it, and Reveal() can delete this creature. Nothing
       depends on platform, compiler or type width, so it misbehaves on Win32
       with the original typedefs exactly as it does here. The codebase argues
       against itself -- src/Status.cpp:629 guards the identical hazard four
       lines after a RippleCheck, and spells it the same way:
       'if (m && x != -1) m->VUpdate(x,y);'.

       HOW Reveal DELETES US. Reveal removes the HIDING stati; removing it runs
       StatiOff -> CalcValues, which recomputes our size; if the size now has a
       face radius (SZ_HUGE and above, src/Tables.cpp:24) CalcValues calls
       PlaceNear to re-seat us on the larger footprint; and PlaceNear deletes
       any non-player thing it cannot seat (src/Display.cpp:513). Thing::Remove
       then sets m = NULL and x = y = -1 (src/Display.cpp:2020). The object is
       queued on theGame->DestroyQueue rather than freed, so what follows is a
       null dereference and not a use-after-free.

       Tier Observed: seed 3390 under tools/keys/dive.keys on a build carrying
       -DINCURSION_OOB_PWFIX_WIDEN exits 139 without this guard, faulting at
       KERN_INVALID_ADDRESS 0x10 in Map::At(this=0x0, x=-1, y=-1), and exits 0
       with it. A hardware watchpoint on this creature's m caught the write of
       null and named every frame; the trace, the size change (SZ_LARGE ->
       SZ_HUGE) and the three-build comparison are in
       docs/evidence/inc-upw.37/.

       Three further callers of Reveal() have the same hole and are fixed
       alongside this one: src/Fight.cpp (A_ROAR) and src/Move.cpp
       (TerrainEffects' fall path). inc-upw.37. NOT SENT upstream. */
    if (!c->m || c->x == -1)
      return;
    c->m->MakeNoiseXY(c->x,c->y,radius);
  }

void Creature::RippleCheck(int16 range)
  {
    int16 cx, cy; Creature *cr;
    if (HasStati(INVIS) || (onPlane() == PHASE_ETHEREAL))
      for (cx=x-range;cx!=(x+1+range);cx++)
        for (cy=y-range;cy!=(y+1+range);cy++)
          if (m && m->InBounds(cx,cy))
            for(cr=m->FCreatureAt(cx,cy);cr;
                cr=m->NCreatureAt(cx,cy))
              if (cr->ChallengeRating() >= 5 && cr != this &&
                    m->LineOfSight(cr->x,cr->y,x,y,cr))
                {
                  if (cr->HasStati(SEEN_RIPPLE,-1,this))
                    continue;
                  if (cr->HasStati(TRIED,SK_SPOT,this))
                    continue;
                  if (!HasStati(INVIS))
                    if (cr->onPlane() == PHASE_ETHEREAL)
                      continue;
                  if (cr->SkillCheck(SK_SPOT,20,true)) {
                    IPrint("The <Obj> spots your ripple!", cr);
                    cr->IPrint("You spot the shimmering outline of an invisible creature!");
                    cr->GainTempStati(SEEN_RIPPLE,this,-2,SS_MISC);
                    }
                  else
                    cr->GainTempStati(TRIED,this,-2,SS_MISC,SK_SPOT);
                }
    StatiIterNature(this,INVIS_TO)
      for (cx=x-range;cx!=(x+1+range);cx++)
        for (cy=y-range;cy!=(y+1+range);cy++)
          if (m && m->InBounds(cx,cy))
            for(cr=m->FCreatureAt(cx,cy);cr;
                cr=m->NCreatureAt(cx,cy))
              if (cr->ChallengeRating() >= 6 && cr != this &&
                    cr->isMType(S->Val) &&
                    m->LineOfSight(cr->x,cr->y,x,y,cr))
                {
                  if (cr->HasStati(SEEN_RIPPLE,-1,this))
                    continue;
                  if (cr->HasStati(TRIED,SK_SPOT,this))
                    continue;
                  if (cr->SkillCheck(SK_SPOT,20,true)) {
                    IPrint("The <Obj> spots your ripple!", cr);
                    cr->IPrint("You spot the shimmering outline of an invisible creature!");
                    cr->GainTempStati(SEEN_RIPPLE,this,-2,SS_MISC);
                    }
                  else
                    cr->GainTempStati(TRIED,this,-2,SS_MISC,SK_SPOT);
                }
    StatiIterEnd(this)
  }
    

/* upstream: base-code defect, the fix is ours. It is upstream's because the
   recursion below is pure C++ event-dispatch logic with nothing platform-
   specific about it -- it would run away identically on Win32 with the
   original typedefs. Tier: Traced -- read directly, PLUS an instrumented
   probe build that logged every Creature::Multiply entry, every child
   created and its stamped GENERATION, and every Magic::Blast entry's
   EActor/EVictim, across tools/headless.sh tools/keys/dive.keys 3104.
   Tracked as inc-upw.5. Not sent.

   THE ORIGINAL HYPOTHESIS, AND WHY IT WAS WRONG. The bead's notes proposed
   that GENERATION being stamped on the child AFTER PlaceAt (not before) let
   the recursion bypass the "GetStatiMag(GENERATION) > 1" cap below, because
   the still-unstamped child would read as generation 0. That fix is applied
   below (the GainPermStati call now runs before PlaceAt) and it IS a real
   correctness improvement -- but the probe proved it is not what causes
   seed 3104's Fatal. Every "enter Multiply" line in the probe log named the
   SAME object, the ORIGINAL parent creature (always generation 0), never
   any of the children. The children are created but their own Multiply is
   never entered.

   THE ACTUAL MECHANISM. Creature::FieldOn's FI_MODIFIER case
   (src/Status.cpp) builds the re-thrown EV_EFFECT with
   e2.EActor = oCreature(e.EField->Creator) -- the field's original creator,
   i.e. the parent -- while e2.EVictim = this, the creature actually standing
   in the field (each new child, in turn). Magic::Blast receives that EVictim
   correctly (the probe confirmed EVictim cycles through each child), but the
   monster script that reacts to the resulting EV_DAMAGE (e.g. brown mold,
   lib/program.i around line 45324) calls EActor->Multiply(...), not
   EVictim->Multiply(...). EActor is always the field's creator, so it is
   always the same parent, forever generation 0, and the cap below can never
   apply to it -- each new child placed in the parent's own field re-triggers
   the PARENT's Multiply, unbounded, regardless of any per-child generation
   bookkeeping. That script call is deliberate for the mold's "attacks cause
   IT to multiply" flavour and is out of scope here -- rewriting monster
   script triggers is a much larger change than this task covers.

   THE FIX. A reentrancy guard on Multiply itself: refuse to breed while
   already nested inside another Multiply call past a small, generous depth.
   This is the second option the bead's own description named as valid --
   "Multiply must not recurse within one event chain" -- and it stops the
   defect at its actual site regardless of which object the runaway chain
   keeps landing on. */
static int16 MultiplyNesting = 0;
struct MultiplyNestGuard {
  MultiplyNestGuard()  { MultiplyNesting++; }
  ~MultiplyNestGuard() { MultiplyNesting--; }
};

/* The copy Multiply is placing right now, or NULL. Thing::PlaceNear reads it
   for the INCURSION_MULTIPLY_NOROOM fault-injection switch; see the comment at
   that read in src/Display.cpp. Serves inc-dpni. */
Thing *MultiplyPlacingCopy = NULL;

void Creature::Multiply(int16 val, bool split, bool msg)
  {
    int16 c;
    Monster *mn;
    MultiplyNestGuard nestGuard;
    // A blast that lands a child in the field its own parent created can
    // re-trigger the parent's Multiply before this call returns (see the
    // comment above). Legitimate play never nests this call more than one
    // or two deep; four is a generous ceiling that stops runaway recursion
    // tens of events short of the 128-frame event stack (EVENT_STACK_SIZE,
    // inc/Defines.h:80), instead of Fatal("Event Stack Overflow!") ending
    // the session.
    if (MultiplyNesting > 4)
      return;
    if (!m)
      return;
    if (HasStati(POLYMORPH))
      return;
    if (HasStati(NEGATED))
      return;
    /* HACKFIX */
    if (HasStati(SUMMONED))
      return;
    // ww: these things tend to dominate the world otherwise ...
    if (GetStatiMag(GENERATION) > 1)
      return;
    for (c=0;c!=val;c++)
      {
        if (m->BreedCount >= 50) // ww: this is much more reasonable!
          return;
        // BreedCountMax of 10 plus Generation Max of 2 still means
        // that we (gen 0) can have 10 kids, each of which (gen 1) have 10
        // kids, each of which have ~10 sterile kids (gen 2). 
        // ~50 blue jellies from one starting blue jelly is really good
        // enough!
        m->BreedCount++;

        mn = new Monster(tmID);
        
        if (!mn)
          return;
      
        Creature * leader = ts.getLeader(); 
        if (leader) {
          Target * t = ts.GetTarget(leader); 
          ASSERT(t); 
          mn->ts.addCreatureTarget(leader,t->type);
        } else {
          mn->ts.addCreatureTarget(this,TargetMaster);
        } 
        mn->PartyID = PartyID;
        mn->mMana = mMana;
        mn->uMana = mMana - ((mMana - uMana) / 2);

        TMON(mID)->GrantGear(mn,mID,true);
        StatiIterNature(this,TEMPLATE)
            mn->AddTemplate(S->eID);
            RES(S->eID)->GrantGear(mn,S->eID,true);
        StatiIterEnd(this)

        // Secondary correctness fix, part of the same upstream mark above
        // this function (inc-upw.5). GENERATION is now stamped on the
        // child BEFORE PlaceAt/PlaceNear rather than after, so that if a
        // reentrant Multiply call ever does land on this child (the nesting
        // guard above is the fix that actually stops seed 3104; this is
        // belt-and-suspenders for the child's own future generation cap)
        // it sees the real value instead of an unstamped "generation 0".
        mn->GainPermStati(GENERATION,NULL,SS_MISC,0,GetStatiMag(GENERATION)+val);
        /* ww: PlaceNear doesn't "initialize" things the same way that
         * PlaceAt() does, which was causing that Weirdness in Remove() */
        /* ww: ok, The Weirdness is back! */
        MultiplyPlacingCopy = mn;
        mn->PlaceAt(m,x,y);
        /* upstream: base-code defect, the fix is ours. A copy PlaceAt could not
           place has already been deleted by PlaceNear's "no good place" path
           (m == NULL, x == y == -1, F_DELETE). Setting m again and re-placing
           it deletes it a second time with x == -1, which trips InBounds() in
           Map::At, and then initialises and heals a deleted copy. This is
           upstream's -- it is plain ww control flow, with no platform, compiler
           or typedef dependence, so Win32 misbehaves identically. Tier Observed;
           tools/check_multiply_noroom.sh. Tracked inc-dpni. Not sent. */
        if (!mn->m || mn->isDead()) {
            MultiplyPlacingCopy = NULL;
            if (!(mn->Flags & F_DELETE))
                mn->Remove(true);
            break;
        }
        mn->m = m; // ww: important!
        mn->PlaceNear(x,y);
        MultiplyPlacingCopy = NULL;
        // ww: we had forgotten this important call ...
        mn->Initialize(true);

        mn->mHP = max(1,mHP / (split ? 2 : 1));
        mn->cHP = max(1,mHP / (split ? 2 : 1));        
      }
    if (!msg)
      ;
    else if (split)
      IDPrint("You split!", "The <Obj> splits!",this);
    else
      IDPrint("You multiply!", "The <Obj> multiplies!",this);
                 
  }

void Creature::DoAttrDeath()
  {
    int16 i;
    const char* CauseOfDeath[] =
      { "withering", "numbing", "unhealth",
        "brain damage", "catatonia", "ego annihilation",
        "the Hand of Fate" };
    for(i=0;i!=7;i++)
      if (AttrDeath & XBIT(i))
        {
          ThrowDmg(EV_DEATH,AD_DAST+i,0,CauseOfDeath[i],this,this);
          return;
        }
  }

bool Creature::isFlanking(Creature *c)
  {
    /* In the OGL system, it's technically possible to flank a
       creature with a ranged weapon. This is just a horrible,
       ugly complication that we're going to leave out for now.
       Canonically, it's only possible to flank if you have an
       ally directly opposite the target; each of the orcs shown
       here are flanking the PC:
            ########
            #......#
            #..o@o.#
            #......#
            ########
       I think it's desirable to allow flanking by just being on
       the opposite side, so that the orcs would get flanking in
       the configuration below. Presently, this is how it works.
       (IOW, a creature can flank for an ally if it is beside the 
       ally's melee target, but not beside the ally.) This partly 
       compensates for the lack of ranged flanking in Incursion.
            ########
            #....o.#
            #..o@..#
            #....o.#
            ########   
       Another possibility is flanking with reach weapons. I'm not
       touching that one for now, though it's certainly possible
       to add in the future. 
       
         Finally, we only check for hostility here, not for being
       an ally -- in other words, in a room with three creatures
       all trying to kill each other in melee, flanking can happen.
       This benefits the player in general, rogue players in par-
       ticular, and rogues with Rings of Conflict most of all. I
       don't see large problems with this at present.*/
       
    Creature *ally; 
    int16 i, fx, fy;

    /* Characters with Uncanny Dodge at 4 or higher (Barbarians at
       level 5+, Rogues at 6+) cannot be flanked by anyone that
       does not have Uncanny Dodge at four or more ranks higher
       than their own score. */
       
    if (m != c->m)
      return false;
    if (x == -1 || c->x == -1)
      return false;
       
    if (c->AbilityLevel(CA_UNCANNY_DODGE) >= 4)
      if (AbilityLevel(CA_UNCANNY_DODGE) < c->AbilityLevel(CA_UNCANNY_DODGE)+4)
        return false;

    for(i=0;i!=8;i++)
      {
        fx = c->x + DirX[i];
        fy = c->y + DirY[i];

        if (MYABS(fx-x) <= 1 && MYABS(fy-y) <= 1)
          continue;

        
        for(ally=m->FCreatureAt(fx,fy);ally;ally=m->NCreatureAt(fx,fy))
          if (ally->isHostileTo(c))
            return true;
      }
    return false;
  }

int16 Creature::GetAgeCatagory()
  {
    StatiIterNature(this,TEMPLATE)
        if (TTEM(S->eID)->TType == TM_AGECAT)
          StatiIterBreakout(this,return 
            TTEM(S->eID)->Power.Adjust(0))
    StatiIterEnd(this)

    if (isMType(MA_DRAGON)) {
      AddTemplate(FIND("young adult"));
      return 5;
      //Error("Dragon (hObj %d) without age category template!",myHandle);
      }
    return 0;
  }

EvReturn Creature::Event(EventInfo &e) {
    EvReturn res;

    if (e.EVictim == this) {
        e.Event = EVICTIM(e.Event);
        res = TMON(mID)->Event(e,mID);
        if (res == DONE || res == ERROR || res == ABORT)
            return res;
        if (res == NOMSG)
            e.Terse = true;
        StatiIterNature(this,TEMPLATE) {
            res = TTEM(S->eID)->Event(e,S->eID);
            if (res == DONE || res == ERROR || res == ABORT)
                StatiIterBreakout(this,return res)
            if (res == NOMSG)
                e.Terse = true;
        }
        StatiIterEnd(this)
        e.Event -= EVICTIM(0);
    }

    if (e.EActor == this) {
        res = TMON(mID)->Event(e,mID);
        if (res == DONE || res == ERROR || res == ABORT)
            return res;
        if (res == NOMSG)
            e.Terse = true;
        StatiIterNature(this,TEMPLATE) {
            res = TTEM(S->eID)->Event(e,S->eID);
            if (res == DONE || res == ERROR || res == ABORT)
                StatiIterBreakout(this,return res)
            if (res == NOMSG)
                e.Terse = true;
        }
        StatiIterEnd(this)
    }

    switch(e.Event) {
    case PRE(EV_TALK):
        if (e.EActor == this)
            return PreTalk(e);      
        return NOTHING;
    case EV_TALK:
        if (e.EActor == this && e.EParam)
            return ReThrow((int16)e.EParam,e);
        return NOTHING;
    case EV_BARTER:
        if (e.EActor == this)
            return Barter(e);
        return NOTHING;
    case EV_COW:
        if (e.EActor == this)
            return Cow(e);
        return NOTHING;
    case EV_DISMISS:
        if (e.EActor == this)
            return Dismiss(e);
        return NOTHING;
    case EV_DISTRACT:
        if (e.EActor == this)
            return Distract(e);
        return NOTHING;
    case EV_ENLIST:
        if (e.EActor == this)
            return Enlist(e);
        return NOTHING;
    case EV_FAST_TALK:
        if (e.EActor == this)
            return FastTalk(e);
        return NOTHING;
    case EV_GREET:
        if (e.EActor == this)
            return Greet(e);
        return NOTHING;
    case EV_ORDER:
        if (e.EActor == this)
            return Order(e);
        return NOTHING;
    case EV_QUELL:
        if (e.EActor == this)
            return Quell(e);
        return NOTHING;
    case EV_REQUEST:
        if (e.EActor == this)
            return Request(e);
        return NOTHING;
    case EV_SURRENDER:
        if (e.EActor == this)
            return Surrender(e);
        return NOTHING;
    case EV_TAUNT:
        if (e.EActor == this)
            return Taunt(e);
        return NOTHING;      
    case EV_TERMS:
        if (e.EActor == this)
            return OfferTerms(e);
        return NOTHING;    
    case EV_CAST:
        if (e.EActor==this) {
            if (ConcentrationBlocks("cast"))
                return ABORT;
            return Cast(e);
        }
        else
            return NOTHING;
    case EV_INVOKE:
        if (e.EActor==this) {
            if (ConcentrationBlocks("invoke"))
                return ABORT;
            return Invoke(e);
        }
        else
            return NOTHING;
    case EV_DISGUISE:
        if (e.EActor==this)
            return DonDisguise(e);
        else
            return NOTHING;
    case EV_RESEARCH:
        if (e.EActor==this)
            return Research(e);
        else
            return NOTHING;
    case EV_MOVE:
    case EV_PUSH:
    case EV_JUMP:
        EVerify(T_CREATURE,0,0,0)
        if(e.EActor==this)
            return Walk(e);
        else
            return NOTHING;
    case EV_TURNING:
        EVerify(T_CREATURE,0,0,0)
        if(e.EActor==this)
            return Turn(e);
        else
            return NOTHING;
    case EV_PICKUP:
        EVerify(T_CREATURE, 0,T_ITEM,0)
        if(e.EActor==this)
            return PickUp(e);
        break;
    case EV_DROP:
        EVerify(T_CREATURE, 0,T_ITEM,0)
        if(e.EActor==this)
            return Drop(e);
        break;
    case PRE(EV_EFFECT):
        /* Chromatic Orb kludge */
        e.EMagic = TEFF(e.eID)->Vals(0);
        return NOTHING;
    case EV_EFFECT:
        return MagicEvent(e);
    case EV_NATTACK:
        //EVerify(T_CREATURE, T_CREATURE, 0, 0);
        if(e.EActor==this) {
            if (ConcentrationBlocks("attack"))
                return ABORT;
            return NAttack(e);
        }
        break;
    case EV_WATTACK:
        //EVerify(T_CREATURE, T_CREATURE, 0, 0);
        if(e.EActor==this) {
            if (ConcentrationBlocks("attack"))
                return ABORT;
            return WAttack(e);
        }
        break;
    case EV_RATTACK:
        //EVerify(T_CREATURE, 0, T_ITEM, T_ITEM);
        if(e.EActor==this) {
            if (ConcentrationBlocks("attack"))
                return ABORT;
            return RAttack(e);
        }
        break;
    case EV_LOADXBOW:
        //EVerify(T_CREATURE,0,T_ITEM,0);
        if (e.EActor == this)
            return LoadCrossbow(e);
        break;
    case EV_SATTACK:
        //EVerify(T_CREATURE, 0, T_ITEM, T_ITEM);
        if(e.EActor==this) {
            if (ConcentrationBlocks("attack"))
                return ABORT;
            return SAttack(e);
        }
        break;
    case EV_OATTACK:
        EVerify(T_CREATURE, T_CREATURE, 0, 0);
        if(e.EActor==this) {
            if (ConcentrationBlocks("attack"))
                return ABORT;
            return OAttack(e);
        }
        break;
    case PRE(EV_STRIKE):
        EVerify(T_CREATURE, 0, 0, 0);
        if(e.EActor==this && (!e.ETarget || e.ETarget->isCreature()))
            return PreStrike(e);
        break;
    case EV_STRIKE:
        EVerify(T_CREATURE, 0, 0, 0);
        if(e.EActor==this)
            return Strike(e);
        break;
    case POST(EV_STRIKE):
        /* Monsters with M_SKIRMISH will run away after landing a single
        successful blow, then return after a short period. This should
        really be somewhere in the monster AI, but it's just so simple
        to put it here... */
        if (e.EActor != this)
            break;

        if (e.isHit && e.aDmg)
            if (e.EActor->isMonster() && e.EActor->HasMFlag(M_SKIRMISH) && (e.EActor->cHP < e.EActor->mHP))
                if (!HasStati(AFRAID) && !random(2))
                    e.EActor->GainTempStati(AFRAID,NULL,10+random(10),SS_MONI,FEAR_SKIRMISH);

        /* ww: add xDmg to this calc so that Sneak Attack damage counts
        * -- certainly in character for priests of pain! */
        /* upstream: the tally must run across hits and carry its remainder,
           and the ability level must multiply each hit's damage, so N HP are
           healed per 10. The old single-strike test needed >10 per blow and
           dropped the remainder, ignoring the level -- pure integer logic with
           no typedef or platform dependence, so Win32 with the original
           typedefs and compiler misbehaves identically. Traced before the fix,
           Observed after (tools/check_feed_upon_pain.sh). inc-akac, not sent. */
        if (HasAbility(CA_FEED_UPON_PAIN) && e.isHit && (e.aDmg + e.xDmg) > 0) {
            const int16 lvl = AbilityLevel(CA_FEED_UPON_PAIN);
            const int dmg = e.aDmg + e.xDmg;
            Status *ts = GetStati(PAIN_TALLY);
            int tally = ts ? ts->Mag : 0;
            const int before = tally;
            tally += dmg * lvl;
            const int heal = tally / 10;
            tally %= 10;
            if (ts)
                ts->Mag = (int16)tally;
            else
                GainPermStati(PAIN_TALLY,NULL,SS_MISC,0,(int16)tally);
            const int ohp = cHP;
            if (heal > 0 && cHP < mHP + Attr[A_THP])
                cHP = min(mHP + Attr[A_THP], cHP + heal);
            PainProbeNote(this, dmg, lvl, before, tally, cHP - ohp);
        }

        break;
    case EV_HIT:
        //EVerify(T_CREATURE, T_CREATURE, 0, 0);
        if(e.EActor==this)
            return Hit(e);
        break;
    case EV_MISS:
        EVerify(T_CREATURE, T_CREATURE, 0, 0);
        if(e.EActor==this)
            return Miss(e);
        break;
    case EV_DAMAGE:
        if (e.EVictim == this) {
            EVerify(0, T_CREATURE, 0, 0);
            return Damage(e);
        }
        break;
    case EV_PDAMAGE:
        if (e.EVictim == this) {
            EVerify(0, T_CREATURE, 0, 0);
            return PDamage(e);
        }
        break;
    case POST(EV_DAMAGE):
        if (isPlayer() && theGame->InPlay())
            thisp->ShowStats();
        /* inc-59lq phase A2 Part 2: damage taken forces a Concentration check.
           Hooking POST(EV_DAMAGE) rolls once per wound even for a converted
           damage type, whose inner EV_DAMAGE runs this step and whose outer
           event then skips it (inc-e5ke). */
        if (e.EVictim == this)
            ConcentrationDamageCheck(e.aDmg);
        if (e.DType == AD_SLEE)
            break; 
        // fall through
    case POST(EV_PUSH):
        if (e.EVictim == this)
            if (!(Flags & F_DELETE))
                Awaken();
        return NOTHING;
    case EV_DEATH:
        EVerify(0, T_CREATURE, 0, 0);
        if (e.EVictim == this)
            return Death(e);
        break;
    case EV_ATTACKMSG:
        EVerify(T_CREATURE, 0, 0, 0);
        if(e.EActor==this)
            return AttackMsg(e);
        break;
    case EV_WIELD:
        return Wield(e);
    case EV_REMOVE:
        return TakeOff(e);
    case EV_SHIFT:
        if (ResistLevel(AD_POLY) == -1) {
            IPrint("You find you cannot change form!");
            return ABORT;
        }
        SetSilence();
        RemoveStati(POLYMORPH);
        UnsetSilence();
        if (e.eID == tmID) {
            StateFlags |= MS_KNOWN;
            IDPrint(NULL,"The <Obj1> changes back into <his:Obj1> natural form.",this);
        } else
            IDPrint(NULL,"The <Obj> changes into a <Res>.",this,e.eID);
        Shapeshift(e.eID,true,NULL);
        GainPermStati(POLYMORPH,NULL,SS_MISC,1,0,e.eID);
        return DONE;
    case EV_HIDE:
        return Hide(e);
    case EV_SEARCH:
        return Search(e);
    case EV_DIG:
        return Dig(e);
    case EV_PICK_POCKET:
        EVerify(T_CREATURE,0,0,0);
        if (e.EActor == this)
            return PickPocket(e);
        break;
    case EV_ASCEND:
        EVerify(T_CREATURE,0,0,0);
        if (e.EActor == this)
            return Ascend(e);
        break;
    case EV_DESCEND:
        EVerify(T_CREATURE,0,0,0);
        if (e.EActor == this)
            return Descend(e);
        break;
    case EV_MOUNT:
        if (e.EActor == this)
            return Mount(e);
        break;
    case EV_DISMOUNT:
        if (e.EActor == this)
            return Dismount(e);
        break;
    case EV_TURN:
        DoTurn();
        return DONE;
    case EV_MAGIC_HIT:
        if(e.EActor==this)
            return MagicHit(e);
        break;
    case EV_MAGIC_STRIKE:
        if(e.EActor==this) 
            return MagicStrike(e);                                       
        break;
    case EV_PHASE:
        if (e.EActor==this)
            return Phase(e);
        break;
    case EV_BREAK:
        if (e.EActor == this) {  
            if (e.EItem)
                e.ETarget = e.EItem;
            if (!e.EVictim)
            { IPrint("Break what?");
            return ABORT; }
            if (e.EVictim->isCreature())
            { IPrint("Use the normal attack interface for that.");
            return ABORT; }
            if (e.EActor->AttackMode() == S_MELEE ||
                e.EActor->AttackMode() == S_DUAL)
                Throw(EV_WATTACK,e.EActor,e.ETarget);
            else
                ThrowVal(EV_SATTACK,A_KICK,e.EActor,e.ETarget);              
            return DONE;
        }
        break;
    }
    if (e.isVerb && (e.EActor == this))
        return HandleVerb(e);
    return NOTHING;
}

void Creature::ExtendedAction() {
    EvReturn r; String why;
    Creature *c; int16 i, d; uint16 xy;  
    Status *s = GetStati(ACTING);

    if (isPlayer())
        if (thisp->MyTerm->CheckEscape()) {
            HaltAction("pressed escape",false);
            if (!HasStati(ACTING))
                return;
        }

    MapIterate(m,c,i) {
        if (dist(c->x,c->y,x,y) <= 18) {
            if (c->isCreature() && c != this) 
                if (m->At(c->x,c->y).Visibility & VI_DEFINED)
                    if (Perceives(c) & (PER_VISUAL|PER_INFRA|PER_BLIND|PER_TREMOR) && c->m->LineOfFire(x,y,c->x,c->y,this)) {
                        if (c->isHostileTo(this) && !c->HasStati(ASLEEP) && c->Attr[A_MOV] > 0) {
                            why = Format("hostile %s",(const char*)c->Name(0));
                            HaltAction(why,true);
                            return;
                        } else if (this->isHostileTo(c) && !c->HasStati(ASLEEP)) {
                            why = Format("hostile to %s",(const char*)c->Name(0));
                            HaltAction(why,true);
                            return;
                        } 
                    }
            if (c->isType(T_PORTAL) && s->Val == EV_MOVE)
                if (Perceives(c))
                    if (isPlayer() && thisp->Opt(OPT_STOP_STAIRS)) {
                        HaltAction("stairs",true);
                        return;
                    }
        }
    }

    if (HungerState() <= STARVING)
        if (s->Val != EV_EAT) {
            HaltAction("starving",true);
            return;
        }

    if (s->Duration) {
        Timeout += 10;
        return;
    }

    if (s->Val == EV_REST) {
        int badStati[] = {
            CONFUSED,
            STUNNED,
            AFRAID,
            HALLU,
            EXPOSED,
            BLIND,
            NAUSEA,
            0
        };

        StatiIter(this)
            if (S->Duration > 0 && S->Duration < 1000) {
                for (int j=0;badStati[j];j++)
                    if (S->Nature == badStati[j]) {
                        Timeout += 10; 
                        StatiIterBreakout(this,return)
                    }
                    if ((S->Nature == POLYMORPH && S->h != myHandle) || (S->Nature != WEP_SKILL && S->eID && !TEFF(S->eID)->HasFlag(EF_NOTBAD))) {
                        Timeout += 10; 
                        StatiIterBreakout(this,return)
                    }
            } 
        StatiIterEnd(this)

        if (!(uMana*2 >= nhMana())) { 
            HaltAction("too little mana to rest", true); 
            return; 
        }
        if (uMana == 0) { 
            HaltAction("mana fully recovered", true); 
            return; 
        } 
        Timeout += 10;
        return;
    }

    /* Running into Corners and Intersections */
    if (s->Val == EV_MOVE && s->Mag < 50) {
        if (isPlayer())
            thisp->AutoPickupFloor();

        if (isPlayer() && thisp->Opt(OPT_STOP_PHASE)) {
            if (m->SolidAt(x,y) != m->SolidAt(x+DirX[s->Mag],y+DirY[s->Mag])) {
                bool incor = onPlane() != PHASE_MATERIAL;
                bool meld = HasAbility(CA_EARTHMELD);
                if (m->RunOver((uint8)x,(uint8)y,false,this,DF_ALL_SAFE,incor,meld) &&
                    m->RunOver((uint8)(x+DirX[s->Mag]),(uint8)(y+DirY[s->Mag]),false,this,DF_ALL_SAFE,incor,meld)) { 
                        HaltAction("phase boundary", true);
                        return;
                }
            }
        }

        if (!m->RunOver(x + DirX[s->Mag], y + DirY[s->Mag], false, this, DF_ALL_SAFE, false, false)) {
            if (isPlayer() && !thisp->Opt(OPT_STOP_CORNER)) {
                int16 diag_count, straight_count;
                d = -1; diag_count = straight_count = 0;
                for(i=0;i!=8;i++) 
                    if (i != OppositeDir(s->Mag))
                        if (m->RunOver(x+DirX[i],y+DirY[i], false, this, DF_ALL_SAFE, false, false)) {
                            /* If diagonal movement is possible (i.e.,
                            we ran up against the wall of an open
                            space like a room), stop running. */
                            if (i >= 4)
                                diag_count++;
                            else { 
                                straight_count++;
                                d = i;
                            }

                        }
                if (d == -1 && !diag_count) {
                    /* Dead End; stop running */
                    HaltAction("dead end", true);
                    return;
                } else if (diag_count > 1 || d == -1) {
                    HaltAction("direction needed", true);
                    return;
                } else if (straight_count > 1) {
                    HaltAction("fork in the tunnel", true);
                    return;
                }
                s->Mag = d;
            }
        } else if (isPlayer() && thisp->Opt(OPT_STOP_INTER) && TREG(m->RegionAt(x,y))->HasFlag(RF_CORRIDOR)) {
            d = 0;
            for (i=0;i!=4;i++)
                if (i != s->Mag && i != OppositeDir(s->Mag)) {
                    if (!m->SolidAt(x+DirX[i],y+DirY[i]))
                        d = 1;
                    if (m->FDoorAt(x+DirX[i],y+DirY[i]))
                        if (!(m->FDoorAt(x+DirX[i],y+DirY[i])->DoorFlags & DF_SECRET))
                            d = 1;
                }
            if (d) {
                /* Intersection; stop running */
                HaltAction("intersection", true);
                return;
            }
        }
        if (isPlayer() && thisp->Opt(OPT_STOP_REGION))
            if (m->RegionAt(x,y) != m->RegionAt(x+DirX[s->Mag],y+DirY[s->Mag])) {
                /* At Region Boundary; stop running */
                HaltAction("region boundary", true);
                return;
            }
    } else if (s->Val == EV_ZAP) {
        // ww: wand-identify items
        Item * wand = NULL, *target = NULL;
        Item * th;
        rID ident = FIND("identify;wand"); // HACK
        for (th = FirstInv();th && !wand;th = NextInv()) 
            if (th->eID == ident && th->isKnown(KN_MAGIC) && th->Type == T_WAND)
                wand = th;
        if (!wand) {
            HaltAction("no Wands of Identify", true);
            return;
        } 
        for (th = FirstInv();th && !target;th = NextInv()) 
            if (ThrowEff(EV_RATETARG,ident,th,th,th,th) != ABORT)
                target = th;
        if (!target) {
            HaltAction("nothing left to identify", true);
            return;
        }
        r = ThrowEff(EV_ZAP, ident, this, target, wand); 
        if (r == ABORT)
            HaltAction("failed to zap wand", true);
        return; 
    } else if (s->Val == EV_CAST) {
        // ww: 
        // ww: cast all "detect" spells
        if (!isPlayer()) {
            HaltAction("only players can use this feature", true);
            return;
        } 
        if (cMana() > nhMana()/2) { 
            // look for detect spells
            for(i=0;i!=theGame->LastSpell();i++)
                if (SpellRating(theGame->SpellID(i),0,true) != -1) {
                    rID eID = theGame->SpellID(i); 
                    TEffect * te = TEFF(eID); 
                    EffectValues * ef = te->Vals(0); 
                    if (ef && (te->ManaCost < cMana()) && 
                        ((ef->eval == EA_INFLICT && ef->xval == DETECTING &&
                        !HasStati(DETECTING,ef->yval)) ||
                        (te->Purpose & EP_BUFF && 
                        (te->HasFlag(EF_DLONG) || te->HasFlag(EF_DXLONG) ||
                        te->HasFlag(EF_DHOUR) || te->HasFlag(EF_D10MIN) ||
                        te->HasFlag(EF_PERSISTANT)) &&
                        !HasEffStati(-1,eID) &&
                        te->PEvent(EV_ISTARGET,this,eID) == SHOULD_CAST_IT))
                        ) 
                    {
                        // we have a winner!
                        EventInfo e; 
                        EvReturn r; 
                        e.Clear();
                        e.EActor = this;
                        e.eID = eID; 
                        ASSERT(cMana() >= te->ManaCost); 
                        if (thisp->Spells[i] & SP_INNATE) 
                            r =ReThrow(EV_INVOKE,e);
                        else 
                            r = ReThrow(EV_CAST,e);
                        if (r == ABORT) {
                            HaltAction(Format("unable to cast %s",NAME(eID)),false);
                        } 
                        return; 
                    } 
                } 
            HaltAction("no more detection or buffing spells", true); 
            return; 
        } else { 
            // wait for more mana
            Timeout += 10;
            return; 
        } 
    } 

    if (s->Val == EV_MACRO) {
        r = ThrowEff(EV_MACRO,s->eID,this);
        if (r == ABORT)
            RemoveStati(ACTING);
        if (T1->GetMode() == MO_INV)
            ChooseAction();
        return;
    }

    if (s->Val == EV_SATTACK) {
        r = TryToDestroyThing(oThing(s->h));
        // ThrowVal(s->Val,A_KICK,this,oThing(s->h));
    } else if (s->Val == EV_OPEN || s->Val == EV_PICKLOCK) {
        /* inc-h22n: a repeated lock-pick. The object is p[2] (EItem), which is
           where Door::Event and Item::Event's EV_PICKLOCK case expect it; do not
           fall through to the ThrowDir below, which reads s->Mag as a
           direction. */
        r = Throw(s->Val, this, NULL, oThing(s->h));
    } else if (s->h && oThing(s->h)->isCreature()) 
        r = Throw(s->Val,this,oCreature(s->h));
    else {
        if (s->Val == EV_MOVE && s->Mag >= 50) {
            xy = m->PathPoint(s->Mag-50);
            if (!xy)
            { RemoveStati(ACTING); return; }
            i = DirTo(xy%256,xy/256);
            { extern void RunToProbe(const char *, ...);
              RunToProbe("step from=%d,%d to=%d,%d\n", (int)x, (int)y, xy%256, xy/256); }
            r = ThrowDir(s->Val,(Dir)i,this,NULL,oThing(s->h));
            { extern void RunToProbe(const char *, ...);
              RunToProbe("step now=%d,%d r=%d hp=%d acting=%d\n", (int)x, (int)y, (int)r, (int)cHP, (int)HasStati(ACTING)); }
            s->Mag++;
        } else if (s->Mag || s->Val == EV_MOVE)
            r = ThrowDir(s->Val,s->Mag,this,NULL,oThing(s->h));
        else
            r = Throw(s->Val,this,NULL,oThing(s->h));
    }
    if (r == ABORT)
        RemoveStati(ACTING);
}

const char* Creature::ActingVerb()
  {
    static String s;
    if (GetStatiEID(ACTING))
      s = NAME(GetStatiEID(ACTING)); 
    else
      s = Lookup(ActionVerbs,GetStatiVal(ACTING));   
    return s;
  }

void Creature::HaltAction(const char *why, bool force_halt) {
    ASSERT(HasStati(ACTING));
    if (!force_halt) {
      if (!yn(XPrint("Do you want to stop <Str> (<Str>)?",
               (const char*)ActingVerb(),why),true))
        return;
      }
    IPrint("You stop <Str> (<Str>).",(const char*)ActingVerb(),
        why);
               
    RemoveStati(ACTING);
    if (isPlayer())
      thisp->MyTerm->LOptionClear();
  }

void Player::RunDir(Dir d)
  {
    if (d == CENTER)
      return;
    if (ThrowDir(EV_MOVE,d,this) == ABORT)
      return;
    GainPermStati(ACTING,NULL,SS_MISC,EV_MOVE,d,0);
  }


bool Player::RunTo(int16 tx, int16 ty, bool *declined)
  {
    if (HasStati(ACTING))
      return false;
    extern void RunToProbe(const char *, ...);
    RunToProbe("runto from=%d,%d to=%d,%d\n", (int)x, (int)y, (int)tx, (int)ty);
    if (m->ShortestPath((uint8)x,(uint8)y,(uint8)tx,(uint8)ty,this,DF_ALL_SAFE))
      {
        RunToProbe("runto accepted\n");
        GainPermStati(ACTING,NULL,SS_MISC,EV_MOVE,50,0);
        Timeout++;
        return true;
      }
    if (m->ShortestPath((uint8)x,(uint8)y,(uint8)tx,(uint8)ty,this,DF_IGNORE_TRAPS) ||
        m->ShortestPath((uint8)x,(uint8)y,(uint8)tx,(uint8)ty,this,DF_IGNORE_TRAPS|DF_IGNORE_TERRAIN))
      {
        /* upstream: base-code defect. Observed. inc-vmpk. Not sent.
             With no safe route, RunTo fell back to a route over found traps
           or dangerous terrain and started it unasked. The player now chooses. */
        if (!yn("No safe path found: look for dangerous paths?", false))
          {
            RunToProbe("runto declined\n");
            if (declined)
              *declined = true;
            return false;
          }
        RunToProbe("runto accepted\n");
        GainPermStati(ACTING,NULL,SS_MISC,EV_MOVE,50,0);
        Timeout++;
        return true;
      }
    RunToProbe("runto refused\n");
    return false;
  }

/* Notes of Poison and Disease:
     Poison and disease each have iterative effects over time in Incursion,
   rather than just the normal "one minute later" check. Essentially, a
   poison or disease is an effect, like a spell, that repeats every N turns
   if a fortitude save is failed. The Effect has the same values as a normal
   effect, with the following exceptions:
   * aval -- either AR_POISON or AR_DISEASE. Yes, poison/disease is technically
     a type of area effect; practically, we can use this field for the indicator
     because no sensible poison or disease will ever affect an area.
   * cval -- the iteration period of the poison or disease -- every [cval] turns,
     a new saving throw must be made to avoid further damage from the poison.
   * sval -- all poisons and diseases require a Fortitude save, so instead of
     storing the save *type*, this field stores the save DC.
   * lval -- the number of successful saving throws that must be made for the
     poison or disease to pass safely through the victim's system. Particulairly
     lethal poisons require this number of *consecutive* successful saving throws,
     as indicated by the EF_LETHAL flag.
   
     The POISONED and DISEASED statuses each have the effect's eID in their eID
   field. Val holds the number of turns since the last saving throw, while
   Mag holds the number of successful [consecutive] saving throws to date.
*/


void Creature::DoTurn() {
    int16 i,j;
    bool isEngulfed = HasStati(ENGULFED);
    Item *it;
    if (!m || x == -1)
        return;

    /* Light aversion follows BrightAt's cutoff and reports only dim-to-bright edges. inc-jcg4 */
    if (HasMFlag(M_LIGHT_AVERSE)) {
        bool bright = m->BrightAt(x,y);
        if (bright && !LightAverseWasBright) {
            EventInfo e;
            e.Clear();
            e.EActor = this;
            e.EMap = m;
            DPrint(e,"You squint and stagger in the bright light.",
                "The <EActor> squints and staggers in the bright light.");
        }
        LightAverseWasBright = bright;
    }

    /* This should really be the saving throw DC of the effect,
    but that's a lot of extra work, so for now... */
    if (HasStati(PARALYSIS) && max(SkillLevel(SK_CONCENT),SkillLevel(SK_ESCAPE_ART)) >= 15)
        if (SavingThrow(FORT,18,SA_MAGIC|SA_PARA)) {
            IPrint("You break the paralysis with Concentration!");
            RemoveStati(PARALYSIS);
        }

    if (m->SolidAt(x,y) && onPlane() == PHASE_MATERIAL)
        if (!HasAbility(CA_EARTHMELD) && (!isPlayer() || !thisp->Opt(OPT_GHOSTWALK))) {
            IPrint("You are being crushed alive!");
            ThrowDmg(EV_DAMAGE,AD_NORM,random(20)+1,"being crushed alive",this,this);
            if (isDead())
                return;
        }

    if (isMType(MA_AQUATIC) && !HasMFlag(M_AMPHIB))
        if (!TTER(m->TerrainAt(x,y))->HasFlag(TF_WATER)) {
            IDPrint("You are suffocating!",
                "The <Obj> suffocates!", this);
            ThrowDmg(EV_DAMAGE,AD_NORM,random(6)+1,"being a fish out of water",this,this);
            if (isDead())
                return;
        }

    if ((theGame->GetTurn() / 60) % 3 == 1)
        if (HasFeat(FT_RESILIENT))
            if (cHP < (mHP + GetAttr(A_THP)))
                if (cHP >= ((mHP + GetAttr(A_THP)) * (100 - (Mod(A_CON)+3)*5)) / 100) {
                    cHP++;
                    if (cHP == (mHP + GetAttr(A_THP)))
                        IPrint("You shrug off the effects of sundry scrapes and bruises.");
                }

    if (HasStati(INVIS) || HasStati(INVIS_TO) || onPlane() == PHASE_ETHEREAL)
        RippleCheck(3);

    if (isEngulfed) {
        Creature *cr = (Creature*) GetStatiObj(ENGULFED);
        ASSERT (cr && cr->isCreature())

        if (onPlane() != cr->onPlane()) {
            IPrint("You pass through the <Obj>'s <Str>!", cr, GetStatiVal(ENGULFED) == EG_ENGULF ? "mass" : "belly");
            cr->IPrint("The <Obj> passes through your <Str>!", this, GetStatiVal(ENGULFED) == EG_ENGULF ? "mass" : "belly");
            cr->DropEngulfed(this);
            goto DoneEngulf;
        }

        if (HasSkill(SK_ESCAPE_ART))
            if (!(HasStati(PARALYSIS) || HasStati(AFRAID) || HasStati(STUNNED) || HasStati(ASLEEP)))
                if (SkillCheck(SK_ESCAPE_ART, max(10 + cr->ChallengeRating()*2, 10 + cr->GetAttr(A_STR) ),true,false)) {
                    // better messages later
                    IPrint("You escape the <Obj>!",cr);
                    cr->DropEngulfed(this);
                    goto DoneEngulf;
                }

        /* Logically, this should be in the ENGULFER's DoTurn,
        but that would require a second HasStati call for
        EVERY monster EVERY turn, and also not guarantee the 
        player an Escape Artist check BEFORE suffering the
        potentially very bad A_DGST attack. Let's avoid the
        timing quirk there. */
        if (cr->HasAttk(A_DGST))
            ThrowVal(EV_SATTACK,A_DGST,cr,this);
        if (cr->HasAttk(A_CRUS))
            ThrowVal(EV_SATTACK,A_CRUS,cr,this);
    }
DoneEngulf:

    if (HasStati(GRAPPLING)) {
        EventInfo xe;
        if (HasFeat(FT_CHOKE_HOLD)) {
            StatiIterNature(this,GRAPPLING)            
                Creature *cr;
                cr = oCreature(S->h);
                if (cr->isDead() || cr->HasStati(SLEEPING))
                    continue;
                if (!cr->HasMFlag(M_HUMANOID))
                    continue;
                if (!cr->isMType(MA_LIVING))
                    continue;
                if (cr->cHP*2 <= cr->mHP + cr->GetAttr(A_THP)) {
                    if (!cr->SavingThrow(FORT,StunAttackDC(),SA_PARA|SA_GRAB))
                    { IPrint("You fail to render the <Obj> unconscious.", cr);
                    continue; }
                    IPrint("You knock out the <Obj> with a sleeper hold.", cr);
                    cr->IPrint("The world goes dark...");
                    cr->GainTempStati(SLEEPING,NULL,-1,SS_ATTK,SLEEP_DEEP);
                    RemoveStati(GRAPPLING,-1,-1,-1,cr);
                    cr->RemoveStati(GRAPPLED,-1,-1,-1,this);
                    KillXP(cr,100);
                }
            StatiIterEnd(this)
        }

        if (HasFeat(FT_EARTHS_EMBRACE)) {
            StatiIterNature(this,GRAPPLING)
                xe.Clear();
                xe.Dmg = DmgVal(S_BRAWL,oCreature(S->h)->GetAttr(A_SIZ) >= SZ_LARGE);
                xe.vDmg = xe.Dmg.Roll();
                xe.AType = A_CRUS;
                xe.DType = AD_BLUNT;
                xe.isHit = true;
                xe.EActor = this;
                xe.EVictim = oCreature(S->h);
                if (xe.EVictim->isDead() || xe.EVictim->HasStati(SLEEPING))
                    continue;
                ReThrow(EV_DAMAGE,xe);
                ReThrow(EV_ATTACKMSG,xe);
            StatiIterEnd(this)
        }

    }

    if (!random(30) && isCharacter()) {
        static uint32 oldXP = 0;
        switch (HungerState()) {
        case SATIATED:
            if (random(10))
                break;
        case BLOATED:
            Abuse(A_CON,1);
            break;
        case HUNGRY:
            if (random(5))
                break;
            if (HasAbility(CA_FASTING)) {
                if (oldXP < GetXP())
                    Exercise(A_CON,random(3)+1,ECON_HUNGER,45);
                break;
            }

        case WEAK:
        case FAINTING:
            Abuse(A_CON,random(2)+1);
        case STARVING:
            Abuse(A_CON, 1);
            break;
        default:
            if (oldXP != GetXP() && !random(10))
                Exercise(A_CON,1,ECON_HUNGER,15);
            break;
        }

        switch (Encumbrance()) {
        case EN_EXTREME:
            if (oldXP < GetXP())
                Exercise(A_STR,random(3)+1,ESTR_BURDEN,50);
            break;
        case EN_HEAVY:
            if (oldXP < GetXP())
                Exercise(A_STR,1,ESTR_BURDEN,30);
            break;            
        }
        if (InSlot(SL_ARMOUR) && InSlot(SL_ARMOUR)->isGroup(WG_HARMOUR))
            if (oldXP < GetXP()) {
                Exercise(A_STR,random(2)+1,ESTR_ARMOUR,50);
                Exercise(A_CON,1,ECON_ARMOUR,35);
                Abuse(A_DEX,1);
            }
        if (m && m->Depth > ChallengeRating())
            if (oldXP < GetXP())
                Exercise(A_LUC,random((m->Depth-ChallengeRating())*5)+1,ELUC_RISK,100);
        oldXP = GetXP();
    }

    if (isCharacter() && !random(10)) {
        rID gID;
        bool isAnger;
        int16 i, gNum, interval;

        /* Hung Intervention? */
        if (HasStati(HUNG_PULSE) && isThreatened()) {
            gNum = GetStatiVal(HUNG_PULSE);
            gID = theGame->GodID(gNum);
            isAnger = (thisp->Anger[gNum] != 0);
            goto DoIntervention;
        }

        /* 75% chance of our patron god, otherwise any god you have prayed to at any point in the game. */
        i = 0;
        if (random(4) && thisp->GodID)
            gID = thisp->GodID;
        else
            do { 
                gID = GodIDList[random(nGods)];
                if (thisp->getGodFlags(gID) & GS_INVOLVED)
                    break;
                gID = 0;
            } while (i++ != 30);

        if (!gID)
            goto NoIntervention;

        gNum = theGame->GodNum(gID);
        isAnger = (thisp->Anger[gNum] > (int16)TGOD(gID)->GetConst(TOLERANCE_VAL));
        interval = (int16)TGOD(gID)->GetConst(isAnger ? GODANGER_INTERVAL : GODPULSE_INTERVAL);

        if (thisp->xpTicks - thisp->lastPulse[gNum] < interval * ((gID == thisp->GodID) ? 1 : 5))
            goto NoIntervention;

        if (thisp->Anger[gNum] && !isAnger)
            goto NoIntervention;

        /* HACKFIX */
        if (TGOD(gID)->HasFlag(isAnger ? GF_COMBAT_ANGER : GF_COMBAT_PULSE))
            if (!isThreatened()) {
                if (GetStati(HUNG_PULSE, gNum) == NULL)
                    GainPermStati(HUNG_PULSE,NULL,SS_MISC,gNum);
                goto NoIntervention;
            }

DoIntervention:
            if (!thisp->Anger[gNum])
                if (thisp->getGodFlags(gID) & (GS_ANATHEMA|GS_FORSAKEN))
                    goto NoIntervention;

            if (ThrowEff(isAnger ? EV_ANGER_PULSE : EV_GODPULSE,gID,this) != NOTHING) {
                thisp->lastPulse[gNum] = thisp->xpTicks;
                if (isAnger)
                    thisp->setGodFlags(gID,GS_KNOWN_ANGER);
                else
                    thisp->resetGodFlags(gID,GS_KNOWN_ANGER);
                RemoveStati(HUNG_PULSE,-1,gNum);
                /* If a god /other than/ your patron is giving anger pulses,
                the anger /must/ reduce over time, otherwise, frex, a 
                character who forsook Xel and turned Good is trapped
                between sacrificing sapients for penance and being drained
                by an increasingly angry Xel until she dies. */ 
                if (isAnger && (gID != thisp->GodID)) {
                    thisp->Anger[gNum] = max(0, thisp->Anger[gNum] - 2);
                    if (!thisp->Anger[gNum])
                        thisp->GodMessage(gID,MSG_EXPENDED);
                }
            }

NoIntervention:;
    }

    bool wasFF = isFlatFooted();
    FFCount++;
    if (isFlatFooted()) {
        if (isPlayer() && !wasFF)
            thisp->statiChanged = true;
        if (HasStati(RAGING)) {
            IPrint("Free of foes, your rage winds down.");
            RemoveStati(RAGING);
        }
        if (HasStati(FLAWLESS_DODGE,1)) {
            IPrint("Free of foes, you cease your flawless dodge.");
            /* Don't kill the whole Stati; it has the number of dodges
            stored in the Mag field. Instead, just set the flag to
            zero to indicate inactive. */
            SetStatiVal(FLAWLESS_DODGE,NULL,0);
        }
    }

    /* inc-jahch: waiting restores fatigue only up to a ceiling of
       (50 + 5 * Fatigue Regeneration rank)% of the maximum, never below 1,
       rank 10 reaching full. FFCount is int8 and resets to 30 once past 50, so QuietTurns counts
       the quiet turns: -20 while FFCount <= 30 (a fight), so it is 1 on the
       first quiet turn (FFCount 51) and 250 on the 250th. Without the ability, 1 point per 250 quiet turns. */
    int fatRegen = AbilityLevel(CA_FATIGUE_REGEN);
    int fatCeil = max(1, min((int)Attr[A_FAT], (Attr[A_FAT] * (50 + 5 * fatRegen)) / 100));
    if (FFCount <= 30)
        QuietTurns = -20;
    else if (cFP >= fatCeil)
        QuietTurns = min((int)QuietTurns, 0);
    else if (QuietTurns < 250)
        QuietTurns++;
    if (!fatRegen && QuietTurns >= 250) {
        cFP++;
        QuietTurns = 0;
    }

    if (FFCount > 50) {
        if (fatRegen) {
            if (FFCount > 50 + (50 / fatRegen)) {
                if (cFP < fatCeil)
                    cFP++;
                FFCount = 50; 
            } 
        } else  FFCount = 30;
    } 

    AoO = HasFeat(FT_COMBAT_REFLEXES) ? max(1,1 + Mod2(A_DEX)) : 1;
    if (HasFeat(FT_MOBILITY))
        AoO++; 
    if (HasAttk(A_GAZE))
        DoGazeAttack();
    if (HasAttk(A_PROX) || HasAttk(A_CPRX))
        DoProxAttack();

    if (uMana > 0) {
        // ww: currently the monster AI is not smart enough to conserve mana,
        // so monster mages almost always run out of it fighting each other
        // before you arrive ...
        // upstream: the regen floor must START high (80%) and FALL with
        // Concentration (down to 35%), not start low and rise -- the
        // identical line stands at hex/master:src/Creature.cpp:1534, plain
        // integer arithmetic with no platform typedef, so a Win32 0.6.9
        // build behaves the same. Tier: Observed, via
        // tools/check_mana_regen_floor.sh (forced state) and
        // tools/check_mana_regen_cast.sh (real play). Tracked as inc-41kg.
        // Not sent.
        if (!isPlayer() || cMana() >= ((nhMana()*ManaRegenFloor())/100)) {
            /* 
            * Before it took about 60 turns to get 1 point back if you were
            * down one, and 60X turns if you were down X points. 
            * 
            * It now takes X turns to regenerate 1% of your mana if you are at
            * 99%. It takes 2X to regenerate 1% if you are at 98%, etc.
            * The old system dramatically favoured low-mana mages. This new one
            * hurts them. To equalize, we "shift" the curve to the right by
            * padding current and total mana by a constant displacement. (See
            * examples below). 
            *
            * Thus the total time is quadratic: if you're down 5% it takes 25
            * times as long as being down 1% to recover fully. 
            *
            * ManaPulse stores the number of turns until we get a point 
            * (not a percentage point) back. 
            */
            if (ManaPulse > 0) {
                ManaPulse--;
                // IPrint(Format("ManaPulse -- %d, %d.",ManaPulse,theGame->Turn));
            } else {
                uMana--; 
                ReleasedManaRegenerated();
                // if you are down 5*N%, it takes you N turns to get back 1%
                int N = (tMana() - (cMana() + hMana)) * 20 / max(1,tMana());
                ManaPulse = N * 100 / max(1,tMana()); 
            } 
        } 
    }

    UpdateStati();

    if (x == -1 || !m)
        return;

    if (!isEngulfed)
        TerrainEffects();

    if (HasStati(ANIMAL_COMPANION) && isMonster())
        ((Monster *)this)->ts.Retarget(this); 

    for (it = FirstInv();it;it = NextInv()) {
        it->UpdateStati();
        if (it == InSlot(SL_LIGHT)) {
            if (it->Age <= 1) {
                IDPrint("Your <Obj2> burns out!",
                    "The <Obj1>'s <Obj2> burns out!",this,it);
                it->Remove(true);
                if (isPlayer())
                    thisp->UpdateMap = true;
            } else
                it->Age--;
        }
    }

    if (isPlayer() && HasStati(ACTING)) { 
        thisp->MyTerm->ShowTraits();
        thisp->MyTerm->Update();
    }

    if (HasStati(MOUNTED)) {
        Creature *cr = (Creature*)GetStatiObj(MOUNTED);
        if (cr && cr->HasStati(AFRAID)) {
            if (SkillCheck(SK_RIDE,15 + cr->ChallengeRating())) {
                IPrint("You calm your frightened mount.");
                cr->RemoveStati(AFRAID);
            } else {
                IPrint("You are thrown from your panicked <Obj>!",cr);
                ThrowVal(EV_DISMOUNT,DSM_THROWN,this,cr);
            }
        }
        Throw(EV_TURN,cr);
    }

    // ww: if a monster is generated over a chasm in a sleep encounter, 
    // we can get here with x=y=-1
    if (x == -1 || !m)
        return;

    if (m->FieldAt(x,y,FI_CONTINUAL) && !isEngulfed) {
        TEffect *te; EventInfo e;
        for(i=0;x != -1 && m && m->Fields[i];i++)
            if (m->Fields[i]->FType & FI_CONTINUAL)
                if (dist(x,y,m->Fields[i]->cx,m->Fields[i]->cy) <= m->Fields[i]->rad) {
                    te = TEFF(m->Fields[i]->eID);
                    j = 0;
                    while (te->Vals((int8)j)->aval != AR_FIELD && te->Vals((int8)j)->aval != AR_MFIELD) {
                        j++;
                        ASSERT(te->Vals((int8)j));
                    }
                    e.Clear();
                    e.EActor = oCreature(m->Fields[i]->Creator);
                    e.EVictim = this;
                    e.eID = m->Fields[i]->eID;
                    e.efNum = (int8)j;
                    e.saveDC = (int8)m->Fields[i]->FieldDC();
                    ReThrow(EV_MAGIC_STRIKE,e);
                }
    }

    if (x == -1 || !m)
        return;

    PoisonPulse(false, false);

    DiseasePulse(false, false);

    if (ResistLevel(AD_FEAR) == -1)
        RemoveStati(AFRAID);
    if (isMType(MA_HAS_BLOOD)) {
        StatiIterNature(this,BLEEDING)
            IPrint("Your wounds bleed.");
            ThrowDmg(EV_DAMAGE,AD_NORM,S->Mag,"bleeding",this,this);
        StatiIterEnd(this)
    }

    StatiIterNature(this,REGEN)
        if (cHP < mHP+Attr[A_THP])
            if (S->Mag > random(100))
                cHP = min(mHP+Attr[A_THP],cHP + max(1,GetStati(REGEN)->Mag/100));
    StatiIterEnd(this)

    StatiIterNature(this,PERIODIC)
        ASSERT(S->Val);
        if (!(++S->Mag % S->Val)) {
            /* upstream: base-code defect, the fix is ours. It is upstream's
               because the identical loop stands at hex/master
               src/Creature.cpp:1682-1685; it is plain integer arithmetic on
               two stati fields, with no typedef, pointer or platform
               dependence, so it misbehaves the same way on Win32 with the
               original typedefs. The line below read S->Mag = 1, which made
               every firing after the first land one round early: a Val N
               timer fired every N-1 rounds instead of every N. Tier
               Observed. inc-7mri. Not sent. */
            S->Mag = 0;
            EventInfo e;
            e.Clear();
            if (oThing(S->h) && oThing(S->h)->isItem()) {
                SetEvent(e,EV_EFFECT,this,NULL,oItem(S->h));
                e.isItem = true;
            }
            else
                SetEvent(e,EV_EFFECT,this,oThing(S->h));

            e.isPeriodic = true;
            e.eID = S->eID;
            ReThrow(EV_EFFECT,e);
        }
    StatiIterEnd(this)

    bool hungerHealed = false;

    if (HasAbility(CA_REGEN)) {
        // ww: constant regeneration makes you hungry!
        int old_cHP = cHP;
        if (AbilityLevel(CA_REGEN) > 0) { 
            cHP = min(mHP+Attr[A_THP],cHP+AbilityLevel(CA_REGEN));

            if (old_cHP < cHP) {
                int curHunger = GetStatiDur(HUNGER);
                if (GetStatiObj(REGEN) && GetStatiObj(REGEN)->isItem())
                    IdentByTrial((Item*)GetStatiObj(REGEN));
                IDPrint("You regenerate<Str2>.",
                    "The <Obj> regenerates<Str2>.",
                    this, cHP == (mHP + Attr[A_THP]) ?
                    " fully" : "");
                hungerHealed = true;
            }
        }
    }

    /* rules: waking natural healing, 1/16 of the full-rest amount per game
       hour, no message, not during a rest (Rest jumps Turn without DoTurn).
       The hour's total is exact: floor(X*(k+1)/D)-floor(X*k/D) over the 300
       EV_TURN steps k of an hour, k read from the clock, so no saved state.
       A Character trains CON per HP healed. bd inc-wrfz, ruling inc-g69h
       row 2. Tier Observed (tools/check_natural_healing.sh), not upstream. */
    if (!isMType(MA_UNDEAD) && !isMType(MA_CONSTRUCT) && !isDead() &&
            cHP < mHP + Attr[A_THP]) {
        bool one_body = (HasFeat(FT_ONE_BODY_ONE_SOUL) || Attr[A_CON] == 0);
        int16 a_hp = (one_body && Mod(A_WIS) > Mod(A_CON)) ? A_WIS : A_CON;
        int32 X = (ChallengeRating() + 3) * Attr[a_hp] * 5;
        if (HasSkill(SK_HEAL, true)) {
            Creature *healer = MostSkilledAlly(SK_HEAL);
            if (healer)
                X += healer->SkillLevel(SK_HEAL) * Attr[a_hp] * 8;
        }
        if (X > 0) {
            const int32 steps = HOUR_TURNS / 60;
            const int32 D = 640 * steps;
            int32 k = (int32)((theGame->Turn % HOUR_TURNS) / 60);
            int32 heal = (int32)(((long long)X * (k + 1)) / D - ((long long)X * k) / D);
            heal = min(heal, (int32)(mHP + Attr[A_THP] - cHP));
            if (heal > 0) {
                cHP += heal;
                if (isCharacter())
                    for (int32 n = 0; n < heal; n++)
                        Exercise(A_CON, 1, ECON_HEAL, 100);
            }
        }
    }

    /* inc-i9q.2: one drain per update, after the CA_REGEN block so the heal
       above is known. Burning Hunger is a factor inside HungerDrainPercent. */
    if (isCreature() && HasStati(HUNGER) && GetStatiDur(HUNGER) > 0)
        GetHungrier(hungerHealed);
}

/* DoTurn's own POISONED block, moved out so Rest can drive it too (bd
   inc-gmrj). force matches DiseasePulse's shape, unused so far; rest ORs
   SA_REST into the save, as DiseasePulse does. */
void Creature::PoisonPulse(bool force, bool rest) {
    StatiIterNature(this,POISONED)
        if (HasStati(SLOW_POISON))
            continue;
        if (ResistLevel(AD_TOXI) == -1 || ResistLevel(AD_POIS) == -1) {
            RemoveStati(POISONED);
            continue;
        }
        if (S->Val >= TEFF(S->eID)->ef.cval || force) {
            S->Val = 0;
            if (SavingThrow(FORT,TEFF(S->eID)->ef.sval,SA_POISON | (rest ? SA_REST : 0))) {
                S->Mag++;
                if (S->Mag >= TEFF(S->eID)->ef.lval - HasFeat(FT_HARDINESS)*2) {
                    IPrint("You have overcome the <Res>.",S->eID);
                    Exercise(A_CON,random(12)+1,ECON_OVERCOME,50);
                    RemoveEffStati(S->eID);
                    break;
                }
                IPrint("You bear up under the poison.");
            } else {
                if (TEFF(S->eID)->HasFlag(EF_LETHAL))
                    S->Mag = 0;
                IPrint("The <Res> courses through your veins...",S->eID);
                ThrowEff(EV_EFFECT,S->eID,this,this);
                if (HasStati(ACTING)) HaltAction("poison",false);
            }
        } else
            S->Val++;
    StatiIterEnd(this)
}

void Creature::DiseasePulse(bool force, bool rest) {
    if (ResistLevel(AD_DISE) == -1) {
      RemoveStati(DISEASED);
      return;
      } 
      
  
    StatiIterNature(this,DISEASED)
        
      /* HACKFIX */
      if (S->Val >= (TEFF(S->eID)->ef.cval*100) || force)
        {
          S->Val = 0;
          // ww: just in case you somehow have +2 resistance to
          // disease, it should help you here ...
          int16 DC = TEFF(S->eID)->ef.sval -
                                  ResistLevel(AD_DISE);
          if (DC < 0 || SavingThrow(FORT,DC,SA_DISEASE | (rest ? SA_REST : 0)))
            {
              S->Mag++;
              if (S->Mag >= TEFF(S->eID)->ef.lval - HasFeat(FT_HARDINESS)*3)
                {
                  IPrint("You have overcome the <Res>.",S->eID);
                  Exercise(A_CON,random(12)+1,ECON_OVERCOME,50);
                  RemoveEffStati(S->eID);
                  break;
                }
              IPrint("You bear up under your <Res>.",S->eID);
            }
          else {
            if (TEFF(S->eID)->HasFlag(EF_LETHAL))
              S->Mag = 0;
            IPrint("Your <Res> progresses...",S->eID);
            ThrowEff(EV_EFFECT,S->eID,this,this);
            if (HasStati(ACTING)) HaltAction("disease",false); 
            }
        }
      else
        S->Val++;
    StatiIterEnd(this)  
  }

/* inc-i9q.2: the per-update hunger multiplier in percent (100 = normal),
   the product of Burning Hunger, speed, an actual CA_REGEN heal this update,
   and Fasting. Phase 2 reuses it for rest, so it must not roll dice. */
int32 Creature::HungerDrainPercent(bool healing)
  {
    int32 M = 100;
    int16 s, bh;

    if (HasAbility(CA_BURNING_HUNGER)) {
      bh = AbilityLevel(CA_BURNING_HUNGER);
      if (bh > 7) bh = 7;
      M *= bh;
    }

    s = 100 + 5 * Attr[A_SPD];
    if (s < 0) s = 0;
    M = M * (100 + (s - 100) / 2) / 100;

    if (healing)
      M *= 2;

    if (HasAbility(CA_FASTING)) {
      /* upstream: base-code defect, the fix is ours. It is upstream's
         because the identical comparison stood at hex/master
         src/Creature.cpp (~1992) and it is plain integer arithmetic on two
         stati fields, with no typedef, pointer or platform dependence, so it
         misbehaves the same way on Win32 with the original typedefs. The old
         code read `Dice::Roll(1,100) > fast_percent`, which with the normal
         fast_percent of 100 was never true, so the per-turn drain was dead
         for everyone and Fasting only made it worse; the corrected shape
         multiplies the drain by fast_percent, so Fasting REDUCES it. Tier
         Observed (raw hunger 2490 unchanged over a 4000-step walk,
         2026-09-24). inc-i9q.2. Not sent. */
      M = M * (100 - (66 * AbilityLevel(CA_FASTING)) / ChallengeRating()) / 100;
    }

    return M;
  }

/* inc-i9q.2: the hunger points `ticks` ticks cost at the plain waking rate
   (1 point per 1008 ticks, times HungerDrainPercent(false)/100), scaled for a
   special metabolism: a factor of 15/35 for CA_SLOW_METABOLISM, awake or
   resting, or 25/35 for CA_REVERIE when resting and Slow Metabolism is absent.
   Everything is computed in one long long expression with a single final
   division, so 144000 ticks with Slow Metabolism give 61, not the 60 a
   two-step 142*15/35 would produce. */
int32 Creature::HungerForTicks(int32 ticks, bool resting)
  {
    long long M = HungerDrainPercent(false);

    if (HasAbility(CA_SLOW_METABOLISM))
      return (int32)((long long)ticks * M * 15 / (1008LL * 100 * 35));
    else if (resting && HasAbility(CA_REVERIE))
      return (int32)((long long)ticks * M * 25 / (1008LL * 100 * 35));

    return (int32)((long long)ticks * M / (1008LL * 100));
  }

/* inc-i9q.2: one hunger drain per status update. M is the multiplier in
   percent; x = 600*M/100 is ten-thousandths of a point (base 6 hundredths per
   update, one point per 1008 ticks), and with Slow Metabolism x is scaled by
   15/35. Drain x/10000 whole points plus one more when random(10000) < x%10000;
   exactly one random call per update. Hunger is floored at 0; a status drained
   to exactly 0 ends in Thing::UpdateStati, which fires the starvation death. */
/* inc-i9q.2 phase 4: counts GetHungrier calls that got past the early
   returns, so HungerProbe can prove the per-turn drain ran once per DoTurn.
   Not compiled out; it is one increment. */
static int hungerProbeCalls = 0;

void HungerProbeResetCalls() { hungerProbeCalls = 0; }
int  HungerProbeGetCalls()   { return hungerProbeCalls; }

void Creature::GetHungrier(bool healing)
  {
    long long x;
    int32 M;
    int16 hunger_val;

    if (!HasStati(HUNGER))
      return;
    hunger_val = GetStatiDur(HUNGER);
    if (hunger_val <= 0)
      return;

    hungerProbeCalls++;

    M = HungerDrainPercent(healing);
    if (HasAbility(CA_SLOW_METABOLISM))
      x = (long long)600 * M * 15 / (100 * 35);
    else
      x = 600 * M / 100;

    hunger_val -= (int16)(x / 10000);
    if (random(10000) < x % 10000)
      hunger_val--;
    if (hunger_val < 0)
      hunger_val = 0;

    SetStatiDur(HUNGER,-1,NULL,hunger_val);
  }

EvReturn Character::Event(EventInfo &e)
	{
	  if (e.EActor != this)
	    return NOTHING;
	    
	  switch (e.Event)
	    {
	      case PRE(EV_PRAY):
	        return PrePray(e);
	      case EV_PRAY:
	        return Pray(e);
	      case EV_SACRIFICE:
	        return Sacrifice(e);
	      case EV_IBLESSING:
	        return IBlessing(e);
	      case EV_CONVERT:
	        return Convert(e);
	      case EV_INSIGHT:
	        return Insight(e);
	      case EV_CONVERT_ALTAR:
	        return ConvertAltar(e);
	      case EV_RETRIBUTION:
	        return Retribution(e);
	      case EV_JEALOUSY:
	        return Jealousy(e);
	      case EV_GIVE_AID:
	        return GiveAid(e);
	      case EV_ALIGNED:
	        return AlignedAct(e);
	      case EV_CHANGE_ALIGN:
	        return ChangeAlign(e);
	    }
    return NOTHING;
	}




bool Creature::isBoosted(int8 at)
  {
    StatiIterAdjust(this)
        if (S->Nature != ADJUST_INH)
          if (S->Mag > 0)
            if (S->Val == at)
              StatiIterBreakout(this,return true)
    StatiIterEnd(this)
    return false;
  }

bool Creature::isDrained(int8 at)
  {
    StatiIterAdjust(this)
        if (S->Nature != ADJUST_INH)
          if (S->Mag < 0)
            if (S->Val == at)
              StatiIterBreakout(this,return true)
    StatiIterEnd(this)
    return false;
  }

/* inc-bsqm: reproduction probe. GainInherentBonus below only prints its
   "wastefulness" line when CurrBonus is EXACTLY MaxBonus, so a character
   already ABOVE the cap reads a tome and instead reads a false gain. The
   over-cap state is reachable in play: a polymorphed shambling mound's
   electricity handler (lib/mon3.irh:2102) grants an uncapped +1d4
   ADJUST_INH A_CON on top of a cap already filled by tomes. With
   INCURSION_INH_PROBE=1 the player's first GainInherentBonus call is
   preceded by that same uncapped grant, and logs/inh.log records the cap,
   the total before and after, and whether the wasteful line printed.
   Off and free otherwise. */
static int InhProbeWasteful = 0;
static int InhProbeWatching = 0;
static int InhProbeRan = 0;

static void InhProbeArm(Creature *c, int16 at)
  {
    if (InhProbeRan) return;
    if (!getenv("INCURSION_INH_PROBE")) return;
    if (!c->isPlayer()) return;
    InhProbeRan = 1;
    int16 base = 5 + c->AbilityLevel(CA_INHERANT_POTENTIAL);
    const char *off = getenv("INCURSION_INH_PROBE_OFFSET");
    if (off) {
      base += atoi(off);
      if (!c->HasStati(ADJUST_INH,at))
        c->GainPermStati(ADJUST_INH,NULL,SS_MISC,at,base,0);
    } else {
      if (!c->HasStati(ADJUST_INH,at))
        c->GainPermStati(ADJUST_INH,NULL,SS_MISC,at,
          5 + c->AbilityLevel(CA_INHERANT_POTENTIAL),0);
      c->GainTempStati(ADJUST_INH,c,300,SS_MISC,at,1);
    }
    InhProbeWasteful = 0;
    InhProbeWatching = 1;
  }

static void InhProbeNote(Creature *c, int16 at, int16 max, int16 curr)
  {
    static FILE *f = NULL;
    char path[1024];
    if (!InhProbeWatching) return;
    InhProbeWatching = 0;
    if (!f) {
      snprintf(path,sizeof(path),"%slogs/inh.log",
        (const char*)T1->IncursionDirectory);
      f = fopen(path,"a");
      if (!f) return;
    }
    fprintf(f,"inh: at=%d max=%d curr=%d message=%s after=%d\n",
      at,max,curr,InhProbeWasteful?"wasteful":"gain",
      c->SumStatiMag(ADJUST_INH,at));
    fflush(f);
  }

void Creature::GainInherentBonus(int16 at, int16 mag, bool msg)
  {
    int16 MaxBonus, CurrBonus;

    InhProbeArm(this,at);

    MaxBonus = 5 + AbilityLevel(CA_INHERANT_POTENTIAL);

    CurrBonus = SumStatiMag(ADJUST_INH,at);

    /* upstream: a tome read at or above the inherent cap is wasted, but the
       base code tested only equality, so an ABOVE-cap total fell through and
       printed a false gain (inc-bsqm; Observed in play,
       commit a05fefd1: polymorphed into a shambling mound, a grid bug's
       electric bite pushes CON's inherent bonus above the cap, and a second
       tome prints "You feel a profound sense of wastefulness." fixed, "You feel
       hardier." before. Probe evidence: tools/check_inh_wasteful.sh). Live route: the
       shambling mound's electricity handler grants an uncapped ADJUST_INH
       A_CON +1d4 (lib/mon3.irh:2102) on top of a tome-filled cap. Pure
       control flow, no typedef/compiler dependence, so Win32 with the
       original typedefs misbehaves identically. Not sent. */
    if (CurrBonus >= MaxBonus) {
      if (msg)
        IPrint("You feel a profound sense of wastefulness.");
      InhProbeWasteful = 1;
      InhProbeNote(this,at,MaxBonus,CurrBonus);
      return;
      }

    if (HasStati(ADJUST_INH,at))
      SetStatiMag(ADJUST_INH,at,NULL,min(MaxBonus,CurrBonus+mag));
    else
      GainPermStati(ADJUST_INH,NULL,SS_MISC,at,min(MaxBonus,mag),0);

    if (msg) switch (at) {
      case A_STR: IPrint("You feel stronger."); break;
      case A_DEX: IPrint("You feel more agile."); break;
      case A_CON: IPrint("You feel hardier."); break;
      case A_INT: IPrint("You feel smarter."); break;
      case A_WIS: IPrint("You feel sharper."); break;
      case A_CHA: IPrint("You feel more charismatic."); break;
      case A_LUC: IPrint("You feel luckier."); break;
      }

   if (isPlayer())
     thisp->statiChanged = true;

    InhProbeNote(this,at,MaxBonus,CurrBonus);
  }
  
bool Creature::hasAccessToSpell(rID spID)
  {
    rID spList[128]; int16 i, lv, ns, c;
    Annotation *a;
       
    if (HasEffStati(INNATE_SPELL,spID))
      return true;
       
    StatiIterNature(this,TEMPLATE)
      lv = 1;
      if (TTEM(S->eID)->GetList(SPELL_LIST,spList,127))
        for (i=0;spList[i] || spList[i+1] || spList[i+2];i++)
          {
            if (spList[i] == spID)
              if (SAL(lv) <= CasterLev())
                StatiIterBreakout(this,return true);
            if (spList[i] >= 1 && spList[i] <= 9)
              lv = (int16)spList[i];
            if (spList[i] >= 1000 && spList[i] <= 2000)
              if (TEFF(spID)->HasSource((int8)spList[i]-1000))
                if (CasterLev() >= SAL(TEFF(spID)->Level))
                  StatiIterBreakout(this,return true);
            if (spList[i] == 100) {
              if (TEFF(spID)->HasSource((int8)spList[i+1]))
                if (TEFF(spID)->Schools & spList[i+2])
                  StatiIterBreakout(this,return true);
              i += 2;
              }
          }
      TTemplate *tt = TTEM(S->eID);
      a = tt->Annot(tt->AnHead);
      while(a) {
        if (a->AnType == AN_INNATE)
          for(i=0;i!=8 && a->u.sp[i].sID;i++)
            if (a->u.sp[i].sID == spID)
              StatiIterBreakout(this,return true);
        a = tt->Annot(a->Next);
        }
    StatiIterEnd(this)
    
    lv = 1;
    if (TMON(tmID)->GetList(SPELL_LIST,spList,127))
      for (i=0;spList[i] || spList[i+1] || spList[i+2];i++)
        {
          if (spList[i] == spID)
            if (SAL(lv) <= CasterLev())
              return true;
          if (spList[i] >= 1 && spList[i] <= 9)
            lv = (int16)spList[i];
          if (spList[i] >= 1000 && spList[i] <= 2000)
            if (TEFF(spID)->HasSource((int8)spList[i]-1000))
              if (CasterLev() >= SAL(TEFF(spID)->Level))
                return true;
          if (spList[i] == 100) {
            if (TEFF(spID)->HasSource((int8)spList[i+1]))
              if (TEFF(spID)->Schools & spList[i+2])
                return true;
            i += 2;
            }
        }

    TMonster *tm = TMON(tmID);
    a = tm->Annot(tm->AnHead);
    /* Dragons each have a list of 12 spell-like abilities, but can only
    use the first N, where N is a number from 1 to 12 based on their
    age category. All other creatures can use their full allotment of
    spell-like abilities. */
    if (isMType(MA_DRAGON))
      ns = GetAgeCatagory();
    else
      ns = 1000;
    c = 0;
    while(a) {
      if (a->AnType == AN_INNATE)
        for(i=0;i!=8 && a->u.sp[i].sID;i++) {
          if (a->u.sp[i].sID == spID)
            return true;
          c++;
          if (c >= ns)
            break;
          }
      a = tm->Annot(a->Next);
      }
        
    return false;
  }          
  


int16 Creature::HungerState()
  {
    int16 i;
    if (Type != T_PLAYER || isMType(MA_UNDEAD) || isMType(MA_CONSTRUCT) ||
        isMType(MA_PLANT))
      return CONTENT;
    if (!GetStati(HUNGER))
      return isPlayer() ? STARVED : CONTENT;
    i = GetStati(HUNGER)->Duration;
    if (i > SATIATED)
      return BLOATED;
    if (i > CONTENT)
      return SATIATED;
    if (i > PECKISH)
      return CONTENT;
    if (i > HUNGRY)
      return PECKISH;
    if (i > STARVING)
      return HUNGRY;
    if (i > WEAK)
      return STARVING;
    if (i > FAINTING)
      return WEAK;
    if (i > STARVED)
      return FAINTING;
    return STARVED;
  }

int16 Creature::ChallengeRating(bool allow_neg)
  {
    int16 CR = TMON(mID)->CR;
    StatiIterNature(this,TEMPLATE)
      CR = TTEM(S->eID)->CR.AdjustCR(CR);
    StatiIterEnd(this)
    
    if (allow_neg)
      return CR;
    return max(0,CR);
  }

/* inc-e46n: ChallengeRating as if template stati dropT were absent and
   template addT present; the Seneschal ladder needs this to price a
   follower's current template against a candidate one. Same floor rule. */
int16 Creature::ChallengeRatingSwapped(rID dropT, rID addT, bool allow_neg)
  {
    int16 CR = TMON(mID)->CR;
    StatiIterNature(this,TEMPLATE)
      if (S->eID != dropT)
        CR = TTEM(S->eID)->CR.AdjustCR(CR);
    StatiIterEnd(this)
    if (addT)
      CR = TTEM(addT)->CR.AdjustCR(CR);

    if (allow_neg)
      return CR;
    return max(0,CR);
  }



/*
uint16 Creature::SightRange()
  {
    uint16 sr;

    sr = max(3,4 + Mod(A_WIS));
    if (HasAbility(CA_SHARP_SENSES))
      sr += AbilityLevel(CA_SHARP_SENSES);

    return sr;
  }

uint16 Creature::LightRange()
  {
    int16 lr;
    return 4;
  }

uint16 Creature::ShadowRange()
  { 
    return SightRange()*2; 
  }

*/

bool Creature::LoseFatigue(int16 amt, bool avoid) {
    int16 oFP = cFP;
    bool stat_change = false;

    if ((isPlayer() && thisp->Opt(OPT_NO_FATIGUE)) || isMType(MA_UNDEAD) || isMType(MA_CONSTRUCT))
        return true;

    if (avoid && cFP < -Attr[A_FAT])
        if (!yn(Format("You are in danger of passing out! (Fortitude %d~) Proceed?",
            SaveChance(FORT, 10 - (cFP / 2))), true))
            return false;

    if (avoid)
        Exercise(A_CON, random(amt) + 1, ECON_FATIGUE, 35);

    if (cFP < -Attr[A_FAT])
        if (!SavingThrow(FORT, 10 - (cFP / 2))) {
            IDPrint("You pass out... ", "The <Obj> keels over unconscious.", this);
            GainTempStati(ASLEEP, NULL, Dice::Roll(2, 10), SS_ENCH, SLEEP_FATIGUE);
            return false;
        }

    cFP -= amt;

    /* Hardcoded Essiah Fatigue Clause */
    if (avoid && cFP < 0 && isCharacter() && isThreatened() && isMType(MA_GOOD))
        thisc->gainFavour(FIND("Essiah"), 25 * abs(cFP - min(0, oFP)));

    /* upstream: recalculate on every fatigue band change (fine, Fatigued,
       exhausted), so the pass-out warning reads a current floor. The old test
       missed a payment from exactly 0 to below 0 and on any platform left
       Strength, encumbrance and Attr[A_FAT] stale. Observed. inc-93mxz. Not sent. */
    if ((oFP >= 0) != (cFP >= 0))
        stat_change = true;
    if ((oFP >= -Attr[A_FAT]) != (cFP >= -Attr[A_FAT]))
        stat_change = true;
    if (stat_change)
        CalcValues();
    if (isPlayer())
        thisp->MyTerm->ShowStatus();
    return true;
}

int16 Creature::onPlane() {
    if (HasStati(PHASED))
        return GetStatiVal(PHASED);
    if (HasMFlag(M_INCOR)) {
        if (isMType(MA_SPIRIT))
            return PHASE_ETHEREAL;
        if (isMType(MA_UNDEAD))
            return PHASE_NEGATIVE;
        if (HasMFlag(M_ASTRAL))
            return PHASE_ASTRAL;
        if (isMType(MA_VORTEX))
            return PHASE_VORTEX;
        return PHASE_ETHEREAL;
    }
    return PHASE_MATERIAL;
}
  
int16 Thing::onPlane() {
    if (HasStati(PHASED))
        return GetStatiVal(PHASED);
    if (isType(T_ITEM))
        if (thisi->Owner())
            return thisi->Owner()->onPlane();
    return PHASE_MATERIAL;
}

bool Creature::isAerial() {
    if (HasMFlag(M_FLYER) || HasMFlag(M_MFLYER) || HasAbility(CA_FLIGHT) ||
        HasStati(LEVITATION) || HasMFlag(M_INCOR) || HasStati(ELEVATED) ||
        HasStati(PHASED))
        return true;
    Creature * mount = (Creature *)GetStatiObj(MOUNTED);
    if (mount && mount->isAerial())
        return true;
    return false;
}
  
bool Creature::isSpecialistIn(uint32 School) {
    int16 i;
    for (i = 0; i != 16; i++)
        if (XBIT(i) & School)
            if (HasStati(SPECIALTY_SCHOOL, i))
                return true;
    return false;
}

bool Creature::isInvisTo(Creature *watcher) {
    if (HasStati(INVIS) || onPlane() != PHASE_MATERIAL)
        return true;
    if (HasStati(INVIS_TO))
        StatiIter(this)
        if (watcher->isMType(S->Mag))
            StatiIterBreakout(this, return true)
        StatiIterEnd(this)
    return false;
}
  
bool Thing::isRealTo(Creature *watcher) {
    Status *s = GetStati(ILLUSION);
    if (!s)
        return true;

    /* If you disbelieve the illusionary kobold, you
       disbelieve his illusionary sword, too. */
    if (s->h && oThing(s->h)->isIllusion())
        return oThing(s->h)->isRealTo(watcher);

    if (watcher->HasStati(TRUE_SIGHT))
        return false;
    if (watcher->HasMFlag(M_MINDLESS))
        return false;

    /* upstream: base-code defect, the fix is ours. This read used s->Val,
       which is the illusion's SAVE DC -- every grant site fills it from
       e.saveDC (src/Encounter.cpp:2549, src/Effects.cpp:1971) and
       DisbeliefCheck spends it as a DC (src/Creature.cpp:2341). The declared
       flags live on the effect resource's yval, which is what
       getIllusionFlags returns. IL_IMPROVED is 2, so the old line tested bit 1
       of the DC and called half of all illusions improved by arithmetic.
       Upstream's because it is plain integer arithmetic on two Status fields:
       no typedef, pointer or platform dependence, so Win32 with the original
       compiler misbehaves identically. hex/master:src/Creature.cpp:2157
       carries the same line. Tier: Observed -- tools/check_illusion_flags.sh
       casts four declared illusions from a frozen elf and reads the two
       Creature::PickUp messages back; before this fix Phantasmal Force (yval
       0, DC 15) resisted a Sharp Senses elf and Improved Phantasmal Force
       (IL_IMPROVED, DC 16) did not, both inverted. Tracked as inc-pu6v.43.
       Not sent. */
    if (!(getIllusionFlags() & IL_IMPROVED)) {
        int32 P;
        P = watcher->Perceives(this);

        if (P & (PER_SCENT | PER_BLIND | PER_TREMOR))
            return false;
        if (watcher->HasAbility(CA_SHARP_SENSES))
            return false;
    }
    if (watcher->HasStati(DISBELIEVED, -1, this))
        return false;
    return true;
}
 
uint16 Thing::getIllusionFlags() {
    Status *s = GetStati(ILLUSION);
    ASSERT(s);
    TEffect *te = TEFF(s->eID);
    return te->ef.yval;
}
  
int16 Thing::getIllusioncraft() {
    Thing *t = GetStatiObj(ILLUSION);
    if (t->isIllusion())
        return t->getIllusioncraft();
    else
        return ((Creature*)t)->SkillLevel(SK_ILLUSION);
}
  
void Thing::DisbeliefCheck(Creature *watcher) {
    int16 i; uint32 saveFlags;
    uint16 fl = getIllusionFlags();
    Status *s = GetStati(ILLUSION);
    ASSERT(s);
    
    if (!watcher) {
        MapIterate(m,watcher,i)
          if (watcher->isCreature())
            if (watcher != this)
              if (watcher->DistFrom(this) <= 10)
                if (watcher->Perceives(this)) {
                  DisbeliefCheck(watcher);
                  if (!HasStati(ILLUSION))
                    break;
                }
        return;
    }
    
    saveFlags = SA_ILLUS | SA_MAGIC;
    if (s->eID) {
      if (TEFF(s->eID)->HasSource(AI_WIZARDRY) ||
          TEFF(s->eID)->HasSource(AI_SORCERY) ||
          TEFF(s->eID)->HasSource(AI_THEURGY) ||
          TEFF(s->eID)->HasSource(AI_BARDIC) ||
          TEFF(s->eID)->HasSource(AI_WITCHCRAFT) )
        saveFlags |= SA_SPELLS;
      if (TEFF(s->eID)->HasFlag(EF_EVIL))
        saveFlags |= SA_EVIL;
      if (TEFF(s->eID)->Schools & SC_NEC)
        saveFlags |= SA_NECRO;
    }
    if (watcher->HasStati(DISBELIEVED,-1,this))
      return;  
    /* inc-z1ba: identifying this cast with Spellcraft gives +4 on its save. */
    int16 baseDC = s->Val;
    bool spotted = watcher->HasStati(ILLUS_SPOTTED,-1,this);
    int16 usedDC = spotted ? baseDC - 4 : baseDC;
    bool passed = watcher->SavingThrow(WILL,usedDC,SA_ILLUS);
    if (passed) {
        watcher->IPrint("You realize that the <Obj> is an illusion.", this);
        if (s->h && oThing(s->h)->isCreature())
          if (oCreature(s->h)->Perceives(watcher))
            oCreature(s->h)->IPrint("The <Obj> disbelieves your <Obj>.", watcher, this);
        watcher->GainTempStati(DISBELIEVED, this, -2, SS_MISC);
        
        /* Later, add here "Hey everyone, the <Obj> is an illusion!"
           and have all the watcher's party members make a disbelief
           check as well. */
           
        SetStatiMag(ILLUSION,-1,NULL, GetStatiMag(ILLUSION)+1);
        
        /* inc-yam9: one disbelieving viewer (other than the caster) ends a
           low-tier illusion; one with IL_SPECTRAL only immunizes that viewer. */
        if (!(fl & IL_SPECTRAL))
          RemoveStati(ILLUSION);
      }
    /* inc-bvom: the probe line follows the removal and records its outcome. */
    DisbeliefProbeThing(watcher, this, baseDC, spotted, usedDC, passed,
        !m || !HasStati(ILLUSION));
    
 }
 
void Map::TerrainDisbelief(int16 x, int16 y, Creature * watcher) {
    int16 i; Status *s; uint32 saveFlags;
     
    if (!watcher) {
        MapIterate(this,watcher,i)
          if (watcher->isCreature())
            if (LineOfSight(watcher->x,watcher->y,x,y,watcher))
              TerrainDisbelief(x,y,watcher);
        return;
      }
    
    for (i=0;Fields[i];i++)
      if (Fields[i]->FType & FI_ITERRAIN) {
          s = oCreature(Fields[i]->Creator)->GetEffStati(EFF_FLAG1, Fields[i]->eID);

          saveFlags = SA_ILLUS | SA_MAGIC;
          if (s->eID) {
            if (TEFF(s->eID)->HasSource(AI_WIZARDRY) ||
                TEFF(s->eID)->HasSource(AI_SORCERY) ||
                TEFF(s->eID)->HasSource(AI_THEURGY) ||
                TEFF(s->eID)->HasSource(AI_BARDIC) ||
                TEFF(s->eID)->HasSource(AI_WITCHCRAFT) )
              saveFlags |= SA_SPELLS;
            if (TEFF(s->eID)->HasFlag(EF_EVIL))
              saveFlags |= SA_EVIL;
            if (TEFF(s->eID)->Schools & SC_NEC)
              saveFlags |= SA_NECRO;
          }
          if (watcher->HasStati(DISB_TERRAIN,-1,oCreature(Fields[i]->Creator)))
            return;  
          /* inc-z1ba: identifying this cast gives +4 on the terrain's save. */
          int16 tBaseDC = s->Mag;
          bool tSpotted = watcher->GetEffStati(ILLUS_SPOTTED, Fields[i]->eID, -1,
              oCreature(Fields[i]->Creator)) != NULL;
          int16 tUsedDC = tSpotted ? tBaseDC - 4 : tBaseDC;
          if (watcher->SavingThrow(WILL,tUsedDC,SA_ILLUS)) {
              DisbeliefProbeTerrain(watcher, tBaseDC, tSpotted, tUsedDC, true);
              watcher->IPrint("You realize that the <Res> is an illusion.", PTerrainAt(x,y,NULL));
              if (s->h && oThing(s->h)->isCreature())
                if (oCreature(s->h)->Perceives(watcher))
                  oCreature(s->h)->IPrint("The <Obj> disbelieves your <Res>.", watcher, PTerrainAt(x,y,NULL));
              watcher->GainTempStati(DISB_TERRAIN, oCreature(Fields[i]->Creator), -2, SS_MISC);
            
              /* Later, add here "Hey everyone, the <Obj> is an illusion!"
                 and have all the watcher's party members make a disbelief
                 check as well. */
            }  
          else
              DisbeliefProbeTerrain(watcher, tBaseDC, tSpotted, tUsedDC, false);
        }  
}

bool Thing::IllusionLOSCheck(bool test, int16 ix, int16 iy, int16 cx, int16 cy) {
    Creature *cr;
    if (!isIllusion())
      return false;
    if (getIllusionFlags() & IL_SPECTRAL)
      return false;
    if (ix == -1 || cx == -1)
      return false;
    cr = (Creature*) GetStatiObj(ILLUSION);
    ASSERT(cr->isCreature());
    if (ix == -1)
      { ix = x; iy = y; }
    if (cx == -1)
      { cx = cr->x; cy = cr->y; }
      
    if (!m->LineOfSight(cx,cy,ix,iy,cr))
      {
        if (!test)
          {
            cr->IPrint("You lose LOS with the <Obj>.",this);
            IDPrint(NULL,"The <Obj> winks out of existence.",this);
            Remove(true);
          }
        return true;
      }
    return false;
  }

int32 EncumValues[4];

uint8 Creature::Encumbrance()
  {
    uint16 Burden;
    int16 i, EStr;
    bool psych_might = HasAbility(CA_PSYCH_MIGHT);
    EStr = Attr[A_STR]; 
    double Mult = 1.0; 
    if (EStr == 0) EStr = 27; 

    /* ww: Wed Jan 28 21:26:36 PST 2004
     * I realize that this table is literally what the SRD says, but I
     * think that it's a bit low. Harper's Index 2003 gives the "pounds of
     * gear carried by a US special operations soldier in Iraq" as 135, 
     * which is presumably right on the border between a medium and a heavy
     * load in the d20 system (since the soldiers are still apparently able
     * to accomplish dex-based tasks like firing missile weapons). To make
     * that work here, every such soldier needs at least STR 15, which is a
     * little unreasonable for humans (do we really have that many people
     * with STR 15?). Let's assume that the weakest soldier has STR 12. 
     */
    EStr += 3; 

    while(EStr > 29)
      { EStr -= 10; Mult *= 4.0; }

    switch(Attr[A_SIZ])
      {
        case SZ_MINISCULE: Mult /= 8.00; break;
        case SZ_TINY:      Mult /= 4.00; break;
        case SZ_SMALL:     Mult *= 0.75; break;
        case SZ_MEDIUM:             break;
        case SZ_LARGE:     Mult *= 2.00; break;
        case SZ_HUGE:      Mult *= 4.00; break;
        case SZ_GARGANTUAN:Mult *= 8.00; break;
        case SZ_COLLOSAL:  Mult *= 16.00; break;
      }
    Burden=0;
    for(i=0;i!=SL_LAST;i++)
      // ww: support for floating disk
      if (InSlot((int8)i) && !HasStati(IGNORE_SLOT_WEIGHT,i,NULL))
        Burden += (uint16)(InSlot((int8)i)->Weight(psych_might));

        // don't count it twice just because we're using two hands ...
    if (InSlot(SL_WEAPON) && InSlot(SL_WEAPON) == InSlot(SL_READY))
        Burden -= (uint16)InSlot(SL_WEAPON)->Weight(psych_might); 

    if (HasMFlag(M_NO_CARRY_LOADS)) {
      Burden *= 4; 
    } 

    EncumValues[3] = (int32) (EncumbranceTable[EStr*3 + 2] * Mult);
    EncumValues[2] = (int32) (EncumbranceTable[EStr*3 + 1] * Mult);
    EncumValues[1] = (int32) (EncumbranceTable[EStr*3] * Mult);
    EncumValues[0] = (int32) ((EncumbranceTable[EStr*3]/3)* Mult);
    
    if (Burden > (EncumbranceTable[EStr*3 + 2] * Mult))
      return EN_EXTREME;
    if (Burden > (EncumbranceTable[EStr*3 + 1] * Mult))
      return EN_HEAVY;
    if (Burden > (EncumbranceTable[EStr*3] * Mult))
      return EN_MODERATE;
    if (Burden > ((EncumbranceTable[EStr*3]/3)* Mult))
      return EN_LIGHT;

    return EN_NONE;
  }

int32 Creature::MaxPress()
  {
    int16 Mult, Div, EStr;
    EStr = Attr[A_STR]; 
    Mult = 2;

    if (EStr == 0) EStr = 30; 

    while(EStr > 29)
      { EStr -= 10; Mult *= 4; }
    Div = 1;
    switch(Attr[A_SIZ])
      {
        case SZ_MINISCULE: Div = 8; break;
        case SZ_TINY:      Div = 4; break;
        case SZ_SMALL:     Div = 2; break;
        case SZ_MEDIUM:             break;
        case SZ_LARGE:     Mult *= 2; break;
        case SZ_HUGE:      Mult *= 4; break;
        case SZ_GARGANTUAN:Mult *= 8; break;
        case SZ_COLLOSAL:  Mult *= 16; break;
      }

    return (EncumbranceTable[EStr*3 + 2] * Mult) / Div;
  }

rID Creature::Race_mID()
  {
    /* Generic race monster -- casting 'animate dead' on a
       kobold skirmisher should give you a kobold zombie, 
       not a kobold skirmisher zombie, and so forth. */
    if (isMType(MA_HUMAN))
      return FIND("human;temp");
    if (isMType(MA_ELF))
      return FIND("elf;temp");
    if (isMType(MA_DWARF))
      return FIND("dwarf;temp");
    if (isMType(MA_GNOME))
      return FIND("gnome;temp");
    if (isMType(MA_DROW))
      return FIND("drow;temp");
    if (isMType(MA_ORC))
      return FIND("orc;temp");
    if (isMType(MA_DROW))
      return FIND("drow;temp");
    if (isMType(MA_HALFLING))
      return FIND("halfling;temp");
    return mID;
  }

bool Creature::CanAddTemplate(rID tID)
{
    TTemplate *tt = TTEM(tID); 

    if (HasEffStati(TEMPLATE,tID))
      return false;

    if (tt->ForMType && !isMType(tt->ForMType))  
      return false; 

    /* HACKFIX */
    if (tt->TType & TM_CLASS)
      if (!(HasMFlag(M_HUMANOID) &&
            TMON(tmID)->Attr[A_INT] >= 7))
        return false;

    if (tt->PEvent(EV_ISTARGET,this,tID) == -1)
      return false;

    /* upstream: a template that adds an alignment flag could attach to a
       creature already carrying the opposite flag without clearing it, so a
       sahuagin (Evil) took paladin;template (Good) and ended Evil and Good at
       once. Plain flag arithmetic, no platform dependence, so Win32
       misbehaves the same way. Evidence: Observed
       (tools/check_template_alignment.sh). Tracking: inc-n0ie. Not sent. */
    if (tt->AddsFlag(M_GOOD) && HasMFlag(M_EVIL) && !tt->SubsFlag(M_EVIL))
      return false;
    if (tt->AddsFlag(M_EVIL) && HasMFlag(M_GOOD) && !tt->SubsFlag(M_GOOD))
      return false;
    if (tt->AddsFlag(M_LAWFUL) && HasMFlag(M_CHAOTIC) && !tt->SubsFlag(M_CHAOTIC))
      return false;
    if (tt->AddsFlag(M_CHAOTIC) && HasMFlag(M_LAWFUL) && !tt->SubsFlag(M_LAWFUL))
      return false;

    return true; 
} 

void Creature::AddTemplate(rID tID)
  {
    TTemplate *tt; int16 i;
    TMonster *tm; 
    TAttack *at, *at2;
    ASSERT(tID);
    tt = TTEM(tID);
    ASSERT(tt->Type == T_TTEMPLATE);

    if (!isPlayer() && !CanAddTemplate(tID)) {
      CanAddTemplate(tID);
      return;
      }

    if (tt->HasFlag(TMF_OBVIOUS))
      GainPermStati(TEMPLATE,NULL,SS_MISC,0,1,tID);
    else
      GainPermStati(TEMPLATE,NULL,SS_MISC,0,0,tID);
   
    /* Resolve conflicting attacks between template and base
       monster. */ 
    tm = TMON(tmID);
    for (i=0;i!=12;i++)
      if (tm->Attk[i].AType && tt->HasAttk(tm->Attk[i].AType))
        {
          at = &tm->Attk[i];
          at2 = tt->GetNewAttk(at->AType);
          /* If the template claws for 1d8 and the base monster
             claws for 2d6, use the 2d6 claws instead of the 1d8. */
          if (is_standard_attk(at2->AType) || is_postgrab_attk(at2->AType))  
            if (is_wepdmg(at2->DType))
              if ( (at->u.a.Dmg.Number*at->u.a.Dmg.Sides+at->u.a.Dmg.Bonus) >
                   (at2->u.a.Dmg.Number*at2->u.a.Dmg.Sides+at2->u.a.Dmg.Bonus) )
                { /* Suspend the template's attack */
                  GainPermStati(SUSPEND_ATTK,NULL,SS_MISC,-at->AType,0,tID);
                  continue; }
          /* In all other cases, suspend the base monster's attack */
          GainPermStati(SUSPEND_ATTK,NULL,SS_MISC,at->AType,0,tID);
        }
    
    // ww: previously templates could not actually grant Feats
    for (i=0;i<MAX_MON_FEATS && tt->NewFeats[i];i++) {
      if (tt->NewFeats[i] && tt->NewFeats[i] >= FT_FIRST && 
                             tt->NewFeats[i] <= FT_LAST)
        GainPermStati(EXTRA_FEAT,NULL,SS_MISC,tt->NewFeats[i],1,tID);
      if (tt->NewFeats[i] && IsSkill(tt->NewFeats[i]))
        GainPermStati(EXTRA_SKILL,NULL,SS_MISC,tt->NewFeats[i],1,tID);
      }
      
    SetImage();
    CalcValues();

    if (isMonster()) {
      if (HasMFlag(M_MAGE))
        if (InSlot(SL_ARMOUR))
          InSlot(SL_ARMOUR)->IFlags &= ~IF_WORN;     
      thism->Inventory();
      Timeout = 0; 
    } 
    if (theGame->InPlay() && m && x != -1)
      m->Update(x,y);
  }

/* upstream: base-code defect, fix is ours. Tier Observed -- same seed on two
   builds differing in nothing but this: the sidebar reads Hit:2 / -3 with one
   Punch before and Hit:2 / 2 with two Punches after. See the row for inc-dzz in
   docs/REPORTING-GATE.md. Tracking inc-dzz. Not sent to rmtew.

   Fighting with two empty hands produced ONE strike per swing, forever, while
   fighting with two weapons produced two (src/Fight.cpp:443-458). No feat could
   close that: AttackMode() returns S_BRAWL the instant the weapon slot is empty
   (src/Fight.cpp:7700), before the S_DUAL test at :7706 is ever evaluated, so
   Two-Weapon Fighting and Ambidexterity did nothing at all bare-handed. The 3.5
   SRD says the opposite -- "an unarmed strike is always considered a light
   weapon" -- so two fists qualify for two-weapon fighting exactly as two daggers
   do, and a monk was left strictly worse off punching than holding nunchaku.

   Nothing platform, compiler or width dependent is involved, so this misbehaves
   identically on Win32 with the original typedefs. */
bool Creature::TwoFistFighting()
{
    /* The same three conditions the martial-arts branch of ListAttacks already
       requires: you need the training, and you need hands to use it with. */
    if (!HasAbility(CA_UNARMED_STRIKE))
        return false;
    if (HasMFlag(M_NOHANDS) || !HasMFlag(M_HUMANOID))
        return false;
    /* And both hands actually free. A shield or a torch in the off hand is not
       a fist, and SL_READY holds either. */
    if (EInSlot(SL_WEAPON) || EInSlot(SL_READY))
        return false;
    return true;
}

/* Is this creature fighting the way a monk's training covers -- two empty fists,
   or a martial-arts weapon in each hand? WG_MARTIAL is not D&D's "martial
   weapon" proficiency category; inc/Defines.h:2087 defines it as "Martial Arts
   weapons", and the items carrying it are the monk's kit: nunchaku, siangham,
   shuriken, chakram, fighting stick, tiger claws, quarterstaff. Flurry of Blows
   already keys off the same flag (src/Values.cpp:1137).

   A monk fighting this way counts as having Two-Weapon Style and Ambidexterity.
   A monk holding two greatswords does NOT, which is the whole reason this asks
   about the weapon group rather than just about the class. */
bool Creature::MartialTwoWeapon()
{
    if (!HasAbility(CA_UNARMED_STRIKE))
        return false;
    if (TwoFistFighting())
        return true;
    Item *mainWep = EInSlot(SL_WEAPON), *offWep = EInSlot(SL_READY);
    if (!mainWep || !offWep)
        return false;
    return mainWep->isGroup(WG_MARTIAL) && offWep->isGroup(WG_MARTIAL);
}

int Creature::ListAttacks(TAttack * buf, int max)
{
  int i = 0, out = 0, db = 0;
  TMonster * tm;

  tm = TMON(mID);  // mID = polymorphed monster type

  bool hasSuspend = HasStati(SUSPEND_ATTK); 

  /* Base requirement -- you need hands and a humanoid form
     to do martial arts. A lizardman or kobold can benefit 
     from monk training; a wolf or beholder can't. Maybe a 
     feat to overcome this for monk/druids? Hmmm...*/
  if (HasAbility(CA_UNARMED_STRIKE) && !HasMFlag(M_NOHANDS)
                                    && HasMFlag(M_HUMANOID))
    {
      if (isPlayer() && ( thisp->Opt(OPT_MONK_MODE) == 0 ) )
        for (i=0; i<NUM_TMON_ATTK && tm->Attk[i].AType; i++) 
          {
            if (hasSuspend && HasStati(SUSPEND_ATTK,tm->Attk[i].AType))
              continue; 
            if (tm->Attk[i].AType == A_PUNC)
              continue;
            if (is_standard_attk(tm->Attk[i].AType))
              if (tm->Attk[i].DType == AD_SLASH ||
                  tm->Attk[i].DType == AD_PIERCE ||
                  tm->Attk[i].DType == AD_BLUNT)     
                {
                  db = ( AbilityLevel(CA_UNARMED_STRIKE) + 1 ) / 2;
                  goto UseNaturalAttacks;
                }
          }
      
      buf[0].AType = A_PUNC;
      buf[0].DType = AD_BLUNT;
      buf[0].u.a.Dmg = MonkDamage[ AbilityLevel(CA_UNARMED_STRIKE) ];
      buf[0].u.a.DC = 0;
      /* Two free hands are two weapons. See TwoFistFighting() above for why this
         was impossible before. buf[1] is the OFF hand, and src/Fight.cpp's brawl
         loop treats it as one: it reads the off-hand attributes, which
         Creature::CalcValues fills from the brawl track and then adjusts by
         whichever two-weapon feats the creature actually holds. The second fist
         also costs extra time, which is what keeps it from overshooting. */
      if (max >= 2 && TwoFistFighting())
        {
          buf[1] = buf[0];
          return 2;
        }
      return 1;
    }

  UseNaturalAttacks:
  for (i=0; i<NUM_TMON_ATTK && tm->Attk[i].AType; i++) {
    if (hasSuspend && HasStati(SUSPEND_ATTK,tm->Attk[i].AType))
      continue; 
    buf[out] = tm->Attk[i];
    if (is_standard_attk(buf[out].AType))
      if (buf[out].DType == AD_SLASH ||
          buf[out].DType == AD_PIERCE ||
          buf[out].DType == AD_BLUNT)
        buf[out].u.a.Dmg.Bonus += db;   
    out++;
    if (out == max) return out; 
  } 
  if (!HasStati(POLYMORPH))
    {
      StatiIterNature(this,TEMPLATE)
        TTemplate * tt = TTEM(S->eID); 
        for (i=0;i<16 && tt->NewAttk[i].AType;i++) {
          if (hasSuspend && HasStati(SUSPEND_ATTK,tt->NewAttk[i].AType))
            continue; 
          buf[out++] = tt->NewAttk[i];
          if (out == max) StatiIterBreakout(this,return out) 
        }
      StatiIterEnd(this)
    }
  return out; 
} 

  
TAttack* Creature::GetAttk(int8 typ)
  {
    int16 j;
    if (!HasStati(POLYMORPH))
      {
        StatiIterNature(this,TEMPLATE)
              TTemplate *tt = TTEM(S->eID);
              for(j=0;j!=16;j++)
                if (tt->NewAttk[j].AType == typ)
                  StatiIterBreakout(this,return &(tt->NewAttk[j]))
        StatiIterEnd(this)
      }

    if (HasAbility(CA_SACRED_AURA) && typ == A_AURA) {
      static TAttack SacredAura;
      SacredAura.AType = A_AURA;
      SacredAura.DType = AD_HOLY;
      SacredAura.u.a.DC = 0;
      SacredAura.u.a.Dmg.Set(
        (int8)AbilityLevel(CA_SACRED_AURA),4,(int8)max(0,Mod(A_CHA)));
      //Fatal("ww: returning the address of a local stack variable");
      return &SacredAura;
      }
    

    /*
    if (is_ability_attk(typ))
      return TMON(tmID)->GetAttk(typ);
    else
    */
      return TMON(mID)->GetAttk(typ);
  }

bool Creature::HasMFlag(int16 fl)
  {
    static int16 i; 
    static TTemplate *tt;
    bool anyTemplates = false; 

    i = 0;
     
    if (fl == M_NEUTER)
      if (!isMType(MA_SAPIENT))
        return true;
    
    if (fl < 0)
      {
        StatiIterNature(this,TEMPLATE)
            tt = TTEM(S->eID);
            if (tt->HasFlag(fl))
              StatiIterBreakout(this,return true) 
        StatiIterEnd(this)
        return false; 
      } 

  StatiIterNature(this,TEMPLATE)
      tt = TTEM(S->eID);
      // first, do any templates remove it? 
      if (tt->SubsFlag(fl))
        StatiIterBreakout(this,return false)
  StatiIterEnd(this)

  StatiIterNature(this,TEMPLATE)
      tt = TTEM(S->eID);
      // do any templates add it? 
      if (tt->AddsFlag(fl))
        StatiIterBreakout(this,return true)
  StatiIterEnd(this)

  if (HasStati(POLYMORPH)) {
    /* WTF?
    if (fl == M_NOHANDS && AbilityLevel(CA_WILD_SHAPE))
      return false; 
    */
    return TMON(mID)->HasFlag(fl); 
  } else return TMON(tmID)->HasFlag(fl);
  }

bool Creature::HasFeat(int16 n, bool inh, bool list)
  {
    bool b = false;
    bool hasPoly = false; 

    if (inh)
      return TMON(tmID)->HasFeat(n);

    if (HasStati(EXTRA_FEAT,n)) 
      return true; 

    StatiIterNature(this,TEMPLATE)
          TTemplate *tt = TTEM(S->eID);
          b |= tt->HasFeat(n);
    StatiIterEnd(this)

    if (HasStati(POLYMORPH))
        b |= TMON(mID)->HasFeat(n);
    else
        b |= TMON(tmID)->HasFeat(n);
    return b;
  }

    

bool Creature::HasAbility(int16 n, bool inh) {
    if (n == CA_SPELLCASTING)
      return AbilityLevel(n) > 0;

    if (n == CA_SPECIES_AFFINITY)
      if (HasStati(SPECIES_AFFINITY))
        return true;

    StatiIterNature(this,EXTRA_ABILITY)
        if (inh && (S->Source != SS_RACE && S->Source != SS_CLAS &&
                    S->Source != SS_PERM && S->Source != SS_BLES &&
                    S->Source != SS_DOMA))
          continue;
        if (S->Val == n) {
          if (S->h)
            if (theRegistry->Exists(S->h) && oThing(S->h)->isItem())
              if (!oItem(S->h)->isKnown(KN_MAGIC))
                continue;
          StatiIterBreakout(this,return true)
        }
    StatiIterEnd(this)

    Status *s;
    if (n == CA_TURNING)
      if (s = GetStati(TURN_ABILITY))
        if ((!inh) || s->Source == SS_RACE || s->Source == SS_CLAS ||
                    s->Source == SS_PERM || s->Source == SS_BLES ||
                    s->Source == SS_DOMA)
          return true;
    if (n == CA_COMMAND)
      if (s = GetStati(COMMAND_ABILITY))
        if ((!inh) || s->Source == SS_RACE || s->Source == SS_CLAS ||
                    s->Source == SS_PERM || s->Source == SS_BLES ||
                    s->Source == SS_DOMA)
          return true;
    if (n == CA_GREATER_TURNING)
      if (s = GetStati(GTURN_ABILITY))
        if ((!inh) || s->Source == SS_RACE || s->Source == SS_CLAS ||
                    s->Source == SS_PERM || s->Source == SS_BLES ||
                    s->Source == SS_DOMA)
          return true;
    if (n == CA_SMITE)
      if (s = GetStati(SMITE_ABILITY))
        if ((!inh) || s->Source == SS_RACE || s->Source == SS_CLAS ||
                    s->Source == SS_PERM || s->Source == SS_BLES ||
                    s->Source == SS_DOMA)
          return true;
    if (n == CA_FAV_ENEMY)
      if (s = GetStati(FAV_ENEMY))
        if ((!inh) || s->Source == SS_RACE || s->Source == SS_CLAS ||
                    s->Source == SS_PERM || s->Source == SS_BLES ||
                    s->Source == SS_DOMA)
          return true;
    if (n == CA_SPECIES_AFFINITY)
      if (s = GetStati(SPECIES_AFFINITY))
        if ((!inh) || s->Source == SS_RACE || s->Source == SS_CLAS ||
                    s->Source == SS_PERM || s->Source == SS_BLES ||
                    s->Source == SS_DOMA)
          return true;

    /* inc-08js: the Cannibalism feat grants the Devouring ability.
       HasFeat is virtual on Creature and safe for a plain Monster. */
    if (n == CA_DEVOURING && HasFeat(FT_CANNIBALISM))
      return true;

    if (isCharacter())
      if (thisp->Abilities[n])
        return true;
    return false;
  }

/* Skills are stored in the same array as feats, and the number
   index for the first feat is one higher than for the last skill.
   This simplifies things immensely, and lets monsters be either
   feat-heavy or skill-heavy without needing to allocate seperate
   space for each. */

int16 Creature::AbilityLevel(int16 n) 
  {
    int16 lv = 0;

    if (isCharacter()) {
      if (n == CA_TURNING)
        if (HasStati(TURN_ABILITY))
          lv += HighStatiMag(TURN_ABILITY);
      if (n == CA_COMMAND)
        if (HasStati(COMMAND_ABILITY))
          lv += HighStatiMag(COMMAND_ABILITY);
      if (n == CA_GREATER_TURNING)
        if (HasStati(GTURN_ABILITY))
          lv += HighStatiMag(GTURN_ABILITY);
      if (n == CA_SMITE)
        if (HasStati(SMITE_ABILITY))
          lv += HighStatiMag(SMITE_ABILITY);
      if (n == CA_FAV_ENEMY)
        if (HasStati(FAV_ENEMY))
          lv += HighStatiMag(FAV_ENEMY);
      if (n == CA_SPECIES_AFFINITY)
        if (HasStati(SPECIES_AFFINITY))
          lv += HighStatiMag(SPECIES_AFFINITY);

      lv += thisp->Abilities[n];
      
      
      /* If you want to tweak the numbers for Intensive
         study, make sure they match both here and in
         Character::getEligableStudies()! */
      if (n == CA_SPELLCASTING)
        lv += thisp->IntStudy[STUDY_CASTING];
      if (n == CA_SNEAK_ATTACK)
        lv = max(lv,min(lv + thisp->IntStudy[STUDY_SNEAK],
              min(lv*2,((thisp->TotalLevel()*4+4)/10))));
      if (n == CA_TURNING || n == CA_COMMAND)
        lv = max(lv,min(lv + thisp->IntStudy[STUDY_TURNING]*2,
              min(lv*2,((thisp->TotalLevel()*4+4)/5))));
      if (n == CA_WILD_SHAPE)
        lv = max(lv,min(lv + thisp->IntStudy[STUDY_SHAPES]*2,
              min(lv*2,((thisp->TotalLevel()*4+4)/5))));
      if (n == CA_SACRED_MOUNT)
        lv = max(lv,min(lv + thisp->IntStudy[STUDY_MOUNT]*3,
              min(lv*2,((thisp->TotalLevel()*4+4)/5))));
      if (n == CA_SMITE)
        lv = max(lv,min(lv + thisp->IntStudy[STUDY_SMITE]*4,
              min(lv*2,((thisp->TotalLevel()*4+4)/5))));
      if (n == CA_UNARMED_STRIKE || n == CA_STUN_ATTACK)
        lv = max(lv,min(lv + thisp->IntStudy[STUDY_UNARMED]*2,
              min(lv*2,((thisp->TotalLevel()*4+4)/5))));
      if (n == CA_LEGEND_LORE || n == CA_BARDIC_MUSIC || n == CA_STORYCRAFT)
        lv = max(lv,min(lv + thisp->IntStudy[STUDY_BARDIC]*2,
              min(lv*2,((thisp->TotalLevel()*4+4)/5))));
      
        if (HasStati(POLYMORPH))
          if (n == CA_SPELLCASTING ||
              n == CA_PSIONICS)
            return lv;
      }


    StatiIterNature(this,EXTRA_ABILITY)
        if (S->Val == n) {
          if (S->h)
            if (theRegistry->Exists(S->h) && 
                oThing(S->h)->isItem())
              if (!oItem(S->h)->isKnown(KN_MAGIC))
                continue; 
          lv += S->Mag; 
          }
    StatiIterEnd(this)
    
    if (n == CA_SPELLCASTING) {
      StatiIterNature(this,TEMPLATE)
        lv = TTEM(S->eID)->CasterLev.Adjust(lv);
      StatiIterEnd(this)
      }

    return max(0,lv);
  }

/* upstream: base-code defect, the fix is ours. The invariant is that the phase
   plane comes from ONE grant, never a sum: AbilityLevel adds the class
   Abilities[] value and every EXTRA_ABILITY stati, so a nightmare (astral 2 +
   ethereal 3, lib/mon4.irh:3590-3591) sums to 5, negative energy. Upstream's,
   because both the value and the summing are the original game's and misbehave
   on any platform. Tier Traced. inc-ef99; not sent. */
int16 Creature::PhasePlane()
  {
    if (isCharacter() && thisp->Abilities[CA_PHASE])
      return thisp->Abilities[CA_PHASE];

    StatiIterNature(this,EXTRA_ABILITY)
        if (S->Val == CA_PHASE) {
          if (S->h)
            if (theRegistry->Exists(S->h) &&
                oThing(S->h)->isItem())
              if (!oItem(S->h)->isKnown(KN_MAGIC))
                continue;
          StatiIterBreakout(this,return S->Mag)
          }
    StatiIterEnd(this)

    return 0;
  }


int16 Creature::Mod(int8 a)  { 
  int res = Attr[a] ? (Attr[a]-10)/2 : 0; 
  if (a == A_DEX && InSlot(SL_ARMOUR) && InSlot(SL_ARMOUR)->Type == T_ARMOUR) 
    res = min(res, ((Armour *)InSlot(SL_ARMOUR))->MaxDexBonus(this));
  return res;
} 
int16 Creature::Mod2(int8 a) { 
  int res = Attr[a] ? (Attr[a]-11)/2 : 0; 
  if (a == A_DEX && InSlot(SL_ARMOUR) && InSlot(SL_ARMOUR)->Type == T_ARMOUR) 
    res = min(res, ((Armour *)InSlot(SL_ARMOUR))->MaxDexBonus(this));
  return res;
}

int16 Creature::KMod(int8 a)  { return Mod(a); } 
int16 Creature::KMod2(int8 a)  { return Mod2(a); } 

int16 Character::KMod(int8 a)  { 
  int res = Attr[a] ? (KAttr[a]-10)/2 : 0; 
  if (a == A_DEX && InSlot(SL_ARMOUR)) 
    res = min(res, ((Armour *)InSlot(SL_ARMOUR))->MaxDexBonus(this));
  return res;
} 
int16 Character::KMod2(int8 a) { 
  int res = Attr[a] ? (KAttr[a]-11)/2 : 0; 
  if (a == A_DEX && InSlot(SL_ARMOUR)) 
    res = min(res, ((Armour *)InSlot(SL_ARMOUR))->MaxDexBonus(this));
  return res;
}

// ww: if I'm playing a summoner druid, I want to see Fluffy's rolls too
// ... helps me know if it's time to pull her out of combat, lets me see
// Magic Fang in action, whatever. 
Term * Creature::ShowCombatNumbers() {
  if (isPlayer()) 
    return thisp->MyTerm;
  Creature * druid = (Creature *)GetStatiObj(ANIMAL_COMPANION,TA_LEADER);
  if (druid && druid->isPlayer())
    return ((Player *)druid)->MyTerm;
  if (theGame->GetPlayer(0)->Opt(OPT_ALL_ROLLS))
    return theGame->GetPlayer(0)->MyTerm; 
  return NULL; 
} 

int32 Creature::Weight(bool includeEquipment)
  {
    int32 w = 1500, Burden = 0;
    switch (Attr[A_SIZ]) {
      case SZ_MINISCULE: w = 5; break;
      case SZ_TINY:      w = 50; break;
      case SZ_SMALL:     w = 500; break;
      case SZ_MEDIUM:    w = 1500; break;
      case SZ_LARGE:     w = 4000; break;
      case SZ_HUGE:      w = 10000; break;
      case SZ_GARGANTUAN:w = 250000; break;
      case SZ_COLLOSAL:  w = 1000000; break;
      }
    if (includeEquipment) {
      for(int i=0;i!=SL_LAST;i++)
        if (InSlot(i) && !HasStati(IGNORE_SLOT_WEIGHT,i,NULL))
          Burden += InSlot(i)->Weight();
    } 
    return (w + Burden);
  }

      /* ww: in the SRD, Charging gives a flat +2 to hit and lances deal
       * double damage in a charge.
       *
       * In "old incursion", the charge bonus to hit and damage is
       * determined by the number of squares you have already been running.
       * The maximum base charge bonus is 8, the best you get in common
       * play is about 6. Lances double the charge bonus. 
       *
       * In "real life", I'm not sure about the hit bonus, but the
       * additional damage from a charge is related to the additional
       * momentum (or kinetic energy, but let's use momentum) of the
       * attacker. Momentum = Mass * Velocity. A man charging you with
       * a spear at 10 mph is less fatal than a man charging you with
       * a spear at 20 mph. Presumably this is what Old Incursion's 
       * "build up the charge bonus over time" theory is trying to
       * simulate, but since your A_MOV is never consulted or modified,
       * it gets very weird around the edges: an extremely encumbered
       * halfling lumbering toward you for 10 rounds gets a bigger bonus
       * than someone on a warhorse who has been charging for two. 
       *
       * In Incursion, riding a massive dragon with a lance should do more
       * damage than riding a warpony and a great maul. The effects of a
       * fast, massive mount and the primacy of mounted weapons (no one
       * attacks from horseback with a dagger ...) are understated. 
       * Thus, new experimental charging code. 
       */
int32 Creature::ChargeBonus()
{
      int32 weight = Weight(true); /* Small: 500, Med: 1500, Large: 4000 */
      Creature * mount = (Creature *)GetStatiObj(MOUNTED);
      if (mount) {
        weight += mount->Weight(true);
      } 
      int32 bonus = (weight * (Attr[A_MOV]*5+100)) / 150000;

      // Finally, your lance itself can only transfer so much of this
      // energy before it snaps! 
      int32 wep_hardness = 
        InSlot(SL_WEAPON) ? InSlot(SL_WEAPON)->Hardness(AD_BLUNT) + 5 : bonus;

      /* From the SRD, we assume that a Medium Creature running at 200%
       * normal speed gets a +2 bonus. So the formula is:
       *
       *   Weight * (A_MOV*5 + 100) = Bonus * 150,000
       *
       * Or:
       *
       *   Bonus = Weight * (A_MOV*5 + 100) / 150,000
       */
      /* Examples:
       *   Charging Man:                                                +2
       *   Charging Hafling on Warpony: (500+1500)*(300)/150,000 =      +4
       *   Charging Goblin on Warg:     (500+1500)*(300)/150,000 =      +4
       *   Charging Ogre:                     4000*(240)/150,000 =      +6
       *   Charging Man on Warhorse:   (1500+4000)*(350)/150,000 =     +12
       *   Good Man Rider, Armour, Warhorse:   6500*(375)/150,000 =     +16
       *   Charging Man on Huge Dragon:(1500+10000)*(400)/150000 =     +30
       *
       * To me, this seems more realistic: it should be very difficult to
       * survive having a spear pushed by a quickly flying dragon go
       * through you. Now, if we were being ultra realistic, charing
       * weapons would break all the time -- medieval jousts broke lances
       * all the time (that was how you scored points, in fact, but they
       * were also using specifically-weakened weapons). Let's have the 
       * weapon take damage equal to the charge bonus. Then a mundane heavy
       * lance (hardness 10, 15 hp) will break after 8 warhorse charges. 
       * Get a magical lance if you want it (but not the thing it is
       * hitting) to survive massive impacts. 
       *
       * To keep a bit of the flavour of the old "ramp up the bonus"
       * method, we'll say that you get 1/2 of the bonus if you
       * just started charging. 
       */
      
      bonus = min(bonus,wep_hardness); 
      
      bonus = max(0,min(10, bonus / 2)-1);
      
      return ChargeBonusTable[bonus][min(29,GetStatiMag(CHARGING))];
}

bool Creature::canMoveThrough(EventInfo *e, int16 tx, int16 ty, 
    Thing * &blocked_by)
{
  bool Incor = false,
       Huge  = false;

  blocked_by = NULL; 

  if (Type == T_PLAYER && thisp->Opt(OPT_GHOSTWALK))
    goto SkipSolidityTest;

  if (onPlane() > PHASE_VORTEX)
    Incor = true;
  if (GetAttr(A_SIZ) > SZ_LARGE)
    Huge = true;

  if (m->SolidAt(tx,ty) && !Incor) {
    if (HasAbility(CA_EARTHMELD)) {
      int8 mat = TTER(m->TerrainAt(tx,ty))->Material;
      if (mat == MAT_GRANITE || 
          mat == MAT_GEMSTONE || 
          mat == MAT_MINERAL ||
          mat == MAT_MAGMA ||
          mat == MAT_QUARTZ)
        ; // good, you can move through it 
      else return false; 
    } else {
      blocked_by = m->FDoorAt(tx,ty);
      if (blocked_by && ((Door*)blocked_by)->DoorFlags & DF_SECRET)
        blocked_by = NULL;
      return false; 
    }
  }

  Thing * t; 

  for(t=oThing(m->At(tx,ty).Contents);t;t=oThing(t->Next))
    if (!t->isCreature()) {
      if (e && e->Event == EV_PUSH && t == e->EVictim)
        continue;
      if ( ((t->Flags & F_SOLID) && !Incor) || 
            (t->Flags & F_XSOLID) ) {
        blocked_by = t; return false;
      } 
    }

  for(t=m->FFeatureAt(tx,ty);t;t=m->NFeatureAt(tx,ty)) 
    if (Throw(EV_WALKON,this,t,t)==ABORT) {
      blocked_by = t; 
      return false;
    }

SkipSolidityTest:

  Creature * cr; 

  for (cr=m->FCreatureAt(tx,ty);cr;cr=m->NCreatureAt(tx,ty)) {
    if (cr->isIllusion() && !cr->isRealTo(this))
      ;
    else if (cr->HasStati(HIDING) && !Perceives(cr) && 
               cr->GetAttr(A_SIZ) < SZ_LARGE && GetAttr(A_SIZ) < SZ_LARGE)
      ;
    else if (HasStati(HIDING) && !cr->Perceives(this)  && 
               cr->GetAttr(A_SIZ) < SZ_LARGE && GetAttr(A_SIZ) < SZ_LARGE)
      ;
    else if (HasStati(ELEVATED) != cr->HasStati(ELEVATED)  && 
               cr->GetAttr(A_SIZ) < SZ_LARGE && GetAttr(A_SIZ) < SZ_LARGE)
      ;
    else if (!cr->isHostileTo(this)  && 
               cr->GetAttr(A_SIZ) < SZ_LARGE && GetAttr(A_SIZ) < SZ_LARGE)
      ;
    else if ( (e && e->isLoc && cr == e->ETarget) ||
         (cr == this) || /* Our Size Field */
         HasMFlag(M_SWARM) || cr->HasMFlag(M_SWARM) || 
         (cr->onPlane() != onPlane()) )
      ;
    else {
      blocked_by = cr;
      return false;
    } 
  }

  return true; 
}

EvReturn Creature::TryToDestroyThing(Thing *f)
  {
    if (isPlayer() && thisp->Opt(OPT_AUTOKNOCK)) {
      // do we know a 'knock' spell?
      for(int i=0;i!=theGame->LastSpell();i++)
        if (thisp->SpellRating(theGame->SpellID(i),0,true) != -1) {
          TEffect *te = TEFF(theGame->SpellID(i));
          /* upstream: the opener must pick a spell that both passes AND
           * unlocks; upstream's test took any EP_PASSAGE spell, so a Drow
           * cast Levitation at a door every turn until out of mana. This is
           * base code, independent of platform or typedefs. Tier Observed
           * (play, 2026-09-19); reproduced by tools/check_autoknock.sh;
           * inc-e3oo (networkingguru/incursion-roguelike#558); not sent. */
          if ((te->Purpose & (EP_PASSAGE|EP_UNLOCK)) == (EP_PASSAGE|EP_UNLOCK)) {
            EventInfo e; 
            e.Clear();
            e.EActor = this;
            e.eID = theGame->SpellID(i);
            // The spell defines what kinds of targets it affects. */
            if (te->PEvent(EV_ISTARGET,this,e.eID) == SHOULD_CAST_IT) {
              extern bool AutoKnockProbeNote(Creature *, Thing *, rID);
              if (AutoKnockProbeNote(this, f, e.eID)) return DONE;
              IPrint("You attempt to cast <Res>.",e.eID);
              if (thisp->Spells[i] & SP_INNATE) 
                return ReThrow(EV_INVOKE,e); 
              else 
                return ReThrow(EV_CAST,e); 
            }
          }
        } 
    } 
    /* Bodychecking is the classical way to break a barrier open, so a
       weapon attack on a door defaults to a kick (design point 3 replaces the
       kick's damage roll with an SRD Strength check). Other features still
       take weapon attacks: Feature::Event gives a non-blunt swing one third
       damage, except an axe, which deals full damage to a door (inc-h22n
       point 4). A wizard lock no longer doubles the door's hardness. */
    if (f->isType(T_DOOR)) {
      extern bool AutoKnockProbeNote(Creature *, Thing *, rID);
      AutoKnockProbeNote(this, f, 0);
      return ThrowVal(EV_SATTACK,A_KICK,this,f);
    }
    
    if ((AttackMode() == S_MELEE || AttackMode() == S_DUAL) && isBeside(f))
      return ThrowVal(EV_WATTACK,A_SWNG,this,f);
        
    /*else if (AttackMode() == S_ARCHERY) {
      if (isCharacter()) {
        EventInfo e;
        e.Clear();
        e.isDir = true;
        e.EActor = this;
        e.ETarget = f; 
        e.EItem = InSlot(SL_WEAPON);
        for(int n=0;n!=SL_LAST;n++)
          if (InSlot(n) && InSlot(n)->isType(T_MISSILE))
            if (TITEM(InSlot(SL_WEAPON)->iID)->HasRes(InSlot(n)->iID,AN_FIRES))
              e.EItem2 = InSlot(n); 
        if (e.EItem2) {
          e.EDir = DirTo(f);
          return ReThrow(EV_RATTACK,e); 
        }
      }
    }*/ 
    else if (isBeside(f)) // brawl
      return ThrowVal(EV_NATTACK,0,this,f);
    return ABORT;
  } 

/* upstream: STUCK used to add a flat -7 to Reflex saves elsewhere in this
   file, stacked on top of whatever Dexterity penalty applied -- doubling
   the SRD's entangled penalty for a creature that was also anchored,
   since STUCK always implies ENTANGLED (R6, inc-18q6). That flat penalty
   is gone; R2's -4 Dexterity (src/Values.cpp), which this function's own
   ENTANGLED halving below sits beside, supplies the Reflex penalty once,
   through Dexterity, the way the SRD's Dexterity-derived Reflex save
   already would. Plain event-flow logic, not a port artefact. Traced.
   inc-18q6. Not sent. */
/* yields a number like 130% or 90% */
int32 Creature::MoveAttr(int from_x, int from_y)
{
  int32 Mov = Attr[A_MOV];
  int i = TTER(m->TerrainAt(from_x,from_y))->MoveMod;
  i = (i*5)+100;
  hObj from_c = m->At(from_x,from_y).Contents;
  if (from_c) { 
    Thing *t = oThing(from_c); 
    while (t) {
      if (t->isFeature()) {
        int this_i = (((Feature *)t)->MoveMod * 5) + 100;
        i = i * this_i / 100; 
      } 
      t = oThing(t->Next);
    }
  }
  
  if (TTER(m->TerrainAt(from_x,from_y))->HasFlag(TF_WATER) && !isAerial()) {
    int16 water_mod;
    water_mod = isMType(MA_AQUATIC) ? 100 : 70;
    if (HasSkill(SK_SWIM) && SkillLevel(SK_SWIM) > 10)
      water_mod += (SkillLevel(SK_SWIM)-10)*10;
    i = (i * water_mod) / 100;
    }
  
  if (TREG(m->RegionAt(from_x,from_y))->Size <= GetAttr(A_SIZ))
    i /= 2;
  
  if (i < 100)
    if (HasAbility(CA_WOODLAND_STRIDE) || onPlane() != PHASE_MATERIAL ||
        isAerial())
      i = 100;
  int32 bad_blind = 1 + ((isBlind() || m->At(x,y).Dark) && 
      !HasFeat(FT_BLIND_FIGHT) && !HasMFlag(M_BLIND));
  int32 result = ((((Mov*5)+100) * i) / 100);
  return HasStati(ENTANGLED) ? result / 2 : result;
} 

/* The single success expression shared by SavingThrow and SaveChance, so the
   chance shown to the player comes from the same rule that decides the roll. */
static bool SaveRollSucceeds(int16 roll, int16 Bonus, int16 DC)
  {
    return (roll == 20) ? true
         : (roll == 1)  ? false
         : (Bonus + roll >= DC);
  }

int16 Creature::SaveBonus(int16 type, uint32 Subtype, int16 cmod,
                          String *desc)
  {
  int16 Bonus = Attr[A_SAV_FORT + type];

  if (desc) {
    if (Bonus)
      *desc += Format(" %+d base",Bonus);
  }

  StatiIterNature(this,SAVE_BONUS)
      if (RedundantFieldGrant(S))
        continue;
      if (BIT(S->Val) & Subtype) {
        Bonus += S->Mag;        
        if (desc) *desc += Format(" %+d (%s)",S->Mag,
            Lookup(SaveBonusNames, S->Val));
      }
  StatiIterEnd(this)
  
  if (Subtype & SA_REST)
    {
      Bonus += 4;
      if (desc) *desc += " +4 rest";
    }
  
  if (Subtype & SA_KNOCKDOWN)
    if (HasSkill(SK_BALANCE))
      {
        int16 b;
        b = SkillLevel(SK_BALANCE) / 2;
        if (b > 0) {
          Bonus += b;        
          if (desc) *desc += Format(" %+d Balance",b);
          }            
      }
  if (Subtype & SA_POISON)
    if (HasSkill(SK_POISON_USE))
      {
        int16 b;
        b = SkillLevel(SK_POISON_USE) / 4;
        if (b > 0) {
          Bonus += b;        
          if (desc) *desc += Format(" %+d Poison Use",b);
          }            
      }  
  if (Subtype & SA_THEFT)
    if (HasSkill(SK_PICK_POCKET))
      {
        int16 b;
        b = SkillLevel(SK_PICK_POCKET) / 3;
        if (b > 0) {
          Bonus += b;        
          if (desc) *desc += Format(" %+d Pick Pockets",b);
          }            
      }  
  if (Subtype & (SA_POISON|SA_DISEASE))
    if (HasFeat(FT_HARDINESS))
      {
        Bonus += 2;
        if (desc)
          *desc += " +2 Hardiness";
      }
      
  if (cmod) {
    Bonus += cmod;
    if (desc) *desc += Format(" %+d", cmod);
    }
      
  return Bonus;
  }

int16 Creature::SaveChance(int16 type, int16 DC, uint32 Subtype, int16 cmod)
  {
    if (DC <= 0)
      return 0;
    int16 Bonus = SaveBonus(type, Subtype, cmod, NULL);
    int16 succ = 0;
    for (int16 r = 1; r <= 20; r++)
      if (SaveRollSucceeds(r, Bonus, DC))
        succ++;
    return succ * 5;
  }

/* inc-1xr3: build the parenthesised risk note a terrain-warning prompt shows,
   from the WARN_* constants the terrain itself declares in its script. The
   terrain's own outcome handler reads those same constants (via GetConst on
   the terrain under the actor), so the number shown and the number rolled
   cannot drift apart. An undeclared constant reads 0 (Resource::GetConst's
   default), which is the signal that this terrain wants no note. */
String Creature::TerrainRiskNote(rID terrain, Map *map, int16 x, int16 y)
{
  Resource *res;
  int16 sk, dc, sv, svdc, margin, dnum, dsides, dbonus, dtyp;
  int16 dcFromMap, svdcFromMap, dmgFromMap;
  int16 mapDC = 15;
  Dice mapDice; mapDice.Set(0, 0, 0);
  bool haveMap = (map && map->InBounds(x, y));
  static const char *saveNames[3] = { "Fortitude", "Reflex", "Will" };

  if (!terrain || !RES(terrain))
    return "";
  res = RES(terrain);
  sk     = (int16)res->GetConst(WARN_SKILL);
  dc     = (int16)res->GetConst(WARN_DC);
  sv     = (int16)res->GetConst(WARN_SAVE); /* save type + 1; 0 = none */
  svdc   = (int16)res->GetConst(WARN_SAVE_DC);
  margin = (int16)res->GetConst(WARN_MARGIN);
  dnum   = (int16)res->GetConst(WARN_DMG_NUM);
  dsides = (int16)res->GetConst(WARN_DMG_SIDES);
  dbonus = (int16)res->GetConst(WARN_DMG_BONUS);
  dtyp   = (int16)res->GetConst(WARN_DMG_TYPE);
  dcFromMap   = (int16)res->GetConst(WARN_DC_FROM_MAP);
  svdcFromMap = (int16)res->GetConst(WARN_SAVE_DC_FROM_MAP);
  dmgFromMap  = (int16)res->GetConst(WARN_DMG_FROM_MAP);

  /* inc-1xr3 phase 2j: some terrains take their DC or damage from the map
     square at run time (grease, strange rune, the curtains). Query the same
     Map functions the terrain's own handler does, so the note reports the
     square's real value. The map lookup is skipped when the actor is off the
     map during teardown; the constant fallbacks then stand. */
  if (haveMap && (dcFromMap || svdcFromMap))
    mapDC = map->GetTerraDC(x, y);
  if (haveMap && dmgFromMap)
    mapDice = map->GetTerraDice(x, y);

  if (!sk && !sv && dnum <= 0 && dbonus <= 0 && !dmgFromMap)
    return "";
  if (sv)
    sv--; /* WARN_SAVE holds type + 1, so FORT (0) can be declared. */
  else
    sv = -1;

  if (dcFromMap)
    dc = max(dc, mapDC);
  if (svdcFromMap)
    svdc = max(svdc, mapDC);

  /* inc-1xr3 phase 2i: the per-step damage some warning terrains deal. The
     terrain declares the same ndm+b the handler passes to ThrowTerraDmg, so
     the note and the roll cannot drift. DTypeNames is the engine's own
     damage-type name table; lowercased so it reads inside the sentence. */
  String dmg = "";
  if (dnum > 0 || dbonus > 0 || dmgFromMap)
    {
      char typ[32]; int i;
      const char *tn = (dtyp > 0) ? Lookup(DTypeNames, dtyp) : "";
      for (i = 0; i < 31 && tn[i]; i++)
        typ[i] = (tn[i] >= 'A' && tn[i] <= 'Z') ? tn[i] + 32 : tn[i];
      typ[i] = 0;
      if (dmgFromMap)
        /* The handler rolls GetTerraDice(x,y) through ThrowTerraDmg, so the
           note shows the same dice, not one random sample of the roll. */
        dmg = Format("%s", (const char*)mapDice.Str());
      else if (dnum > 0)
        {
          dmg = Format("%dd%d", dnum, dsides);
          if (dbonus)
            dmg += Format("%+d", dbonus);
        }
      else
        dmg = Format("%d", dbonus);
      if (i)
        dmg += Format(" %s", typ);
      dmg += " per step";
    }

  if (sk)
    {
      String note = Format(" (%s %d~", SkillInfo[SkillIndex(sk)].name,
        SkillCheckChance(sk, dc));
      if (margin > 0)
        /* The handler drowns/tangles when the check total falls short by
           more than margin, i.e. when the total is below dc - margin. */
        note += Format("; fail by %d+ %d~", margin + 1,
          100 - SkillCheckChance(sk, dc - margin));
      if (sv >= 0)
        note += Format("; else %s %d~", saveNames[sv], SaveChance(sv, svdc));
      if (dnum > 0 || dbonus > 0 || dmgFromMap)
        note += Format("; %s", (const char*)dmg);
      note += ")";
      return note;
    }

  if (sv >= 0)
    {
      String note = Format(" (%s %d~", saveNames[sv], SaveChance(sv, svdc));
      if (dnum > 0 || dbonus > 0 || dmgFromMap)
        note += Format("; %s", (const char*)dmg);
      note += ")";
      return note;
    }

  return Format(" (%s)", (const char*)dmg);
}

inline bool Creature::SavingThrow(int16 type, int16 DC, uint32 Subtype,
                                    int16 cmod, const char *cmod_desc)
{ 
  if (isPlayer() && getenv("INCURSION_LIGHT_TRAP_PROBE"))
    fprintf(stderr, "LIGHT_TRAP save type=%s dc=%d rolls_die=%d clock=%ld\n",
        type == FORT ? "FORT" : type == REF ? "REF" : "WILL", (int)DC,
        DC > 0, (long)theGame->Turn);
  /* inc-b4l3g.11: test-only DC override; unset leaves DC alone. */
  extern int16 LOFGetForcedSaveDC();
  { int16 fdc = LOFGetForcedSaveDC();
    if (fdc) DC = fdc; }
  int16 Bonus, i;
  static const char *save_name[3] = { "Fortitude", "Reflex", "Will" };
  /* inc-1xr3: predicted chance with the same arguments, before any die. */
  extern void ChanceProbeNote(const char *, int16, int16, int16, int);
  int16 chance = SaveChance(type, DC, Subtype, cmod);
  if (DC <= 0) {
    ChanceProbeNote("save", type, DC, chance, 0);
    return false;
  }
  bool show = false; 

  if ((isPlayer() || theGame->GetPlayer(0)->XPerceives(this)))
    show = true; 

  int16 roll = Dice::Roll(1,20);
  /* inc-55jl item 5 follow-up: a probe-only override, mirroring
     Creature::Strike's own LOFForcedRoll (src/Fight.cpp). 0 (the default)
     leaves the real roll alone. */
  extern int8 LOFGetForcedSaveThrowRoll();
  { int8 fsr = LOFGetForcedSaveThrowRoll();
    if (fsr) roll = fsr; }

  String bStr ; 
  if (show) { 
    bStr = Format("%c%s Save:%c 1d20 (%d)",
        -AZURE,save_name[type],-GREY,roll);
  }

  Bonus = SaveBonus(type, Subtype, cmod, show ? &bStr : NULL);
  /* inc-67gh: record the real theft save die; checks never assert its value. */
  if (getenv("INCURSION_SWARM_THEFT_PROBE") && (Subtype & SA_THEFT))
    fprintf(stderr, "SWARM_THEFT save turn=%lu victim=%u roll=%d bonus=%d total=%d\n",
        (unsigned long)theGame->Turn, (unsigned)myHandle, roll, Bonus, roll + Bonus);

  if (cmod)
    bStr += Format(" %s", cmod_desc);

  for (i=ADJUST;i!=ADJUST_LAST+1;i++)
    {
      RemoveOnceStati(i,A_SAV);
      if (type == FORT)
        RemoveOnceStati(i,A_SAV_FORT);
      if (type == REF)
        RemoveOnceStati(i,A_SAV_REF);
      if (type == WILL)
        RemoveOnceStati(i,A_SAV_WILL);
    }

  /* upstream: SRD 3.5 rules a natural 20 on a saving throw always succeeds
     and a natural 1 always fails, regardless of the total. This function
     compared only Bonus + roll against DC, missing both rules. It is
     upstream's: a plain integer comparison on a die roll, with no typedef,
     pointer or platform dependence, so Win32 with the original typedefs
     and compiler has the identical defect. Computed once here so every
     site below -- the message colour, the message word, the Exercise
     gate and the return -- agrees; a fix that only patched the return
     would print "[failure]" for a roll the engine had just treated as a
     success. Evidence: Observed -- a seeded session (bd inc-e68f) prints
     "Will Save: 1d20 (20) +3 base = 23 vs DC 27 [failure]." against
     guardian runes, a natural 20 the SRD says must succeed. Tracking:
     bd inc-e68f. Not sent. */
  bool succ = SaveRollSucceeds(roll, Bonus, DC);

  if (show) {
    bStr += Format(" = %d vs DC %d %c[%s]%c.",
        Bonus + roll, DC,
        succ ? -EMERALD: -PINK,
        succ ? "success" : "failure",
        -GREY);
    Term * term;
    if (isPlayer()) 
      term = thisp->MyTerm;
    else {
      term = theGame->GetPlayer(0)->MyTerm;
      bStr = this->Name(NA_CAPS|NA_POSS) + SC(" ") + bStr;
    }
      term->SetWin(WIN_NUMBERS);
      term->Clear();
      term->Write(0,0,bStr);
      if (theGame->Opt(OPT_STORE_ROLLS))
        term->AddMessage(bStr);
      /* why is this here?  
        term->Message(bStr);
      */
  }

  if (isCharacter() && succ && DC >= 11)
    {
      int16 die, col, cap;
      col = EXXX_SAVE;
      die = (DC-10)*2;
      cap = 60;
      // things the player can scum
      if (Subtype & (SA_POISON|SA_DISEASE|SA_TRAPS|SA_CLOSE|SA_GRAB))
        cap = 30;
      // risk of instant death
      if (Subtype & (SA_DISINT|SA_DEATH))
        die *= 3;
      // made 3-4 times a relevant combat
      if (Subtype & SA_CLOSE)
        die /= 3;
      switch (type) {
        case FORT:
          Exercise(A_CON,Dice::Roll(1,(int8)die),col,cap);
         break;
        case REF:
          Exercise(A_DEX,Dice::Roll(1,(int8)die),col,cap);
         break;
        case WILL:
          Exercise(A_WIS,Dice::Roll(1,(int8)die),col,cap);
         break;
        }
    }
      

  ChanceProbeNote("save", type, DC, chance, succ ? 1 : 0);
  return succ;
}

bool Creature::HasInnateSpell(rID spID)
  {
    rID xID; TMonster *tm; int16 i, lim; TTemplate *tt;
    if (HasEffStati(INNATE_SPELL,spID))
      return true;
    lim = isMType(MA_DRAGON) ? GetAgeCatagory() : 100;
    tm = TMON(tmID);
    for(xID = tm->FirstRes(AN_INNATE),i=0;xID;xID = tm->NextRes(AN_INNATE))
      {
        if (xID == spID)
          return true;
        i++;
        if (i > lim)
          break;
      }
    StatiIterNature(this,TEMPLATE)
      tt = TTEM(S->eID);
      for(xID = tt->FirstRes(AN_INNATE),i=0;xID;xID = tt->NextRes(AN_INNATE))
        if (xID == spID)
          return true;
    StatiIterEnd(this)
    return false;
  }            
      
