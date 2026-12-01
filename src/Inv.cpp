/* INV.CPP -- See the Incursion LICENSE file for copyright information.

     This file contains all of the routines for manipulating
   both Character inventory (using slots) and Monster inventory
   (uasing a linked list), along with routines for handling
   containers.

     Item* Monster::InSlot(int8 slot)
     EvReturn Monster::Wield(EventInfo &e)
     EvReturn Monster::TakeOff(EventInfo &e)
     EvReturn Monster::PickUp(EventInfo &e)
     EvReturn Monster::Drop(EventInfo &e)
     void Monster::DropAll()
     Item* Monster::GetInv(bool first)

     Item* Character::InSlot(int8 sl)
     EvReturn Character::Wield(EventInfo &e)
     EvReturn Character::TakeOff(EventInfo &e)
     EvReturn Character::PickUp(EventInfo &e)
     EvReturn Character::Drop(EventInfo &e)
     void Character::DropAll()
     bool Character::Swap(int8 s)
     Item* Character::GetInv(bool first)
     void Character::Exchange()

     EvReturn Container::Event(EventInfo &e)
     Item* Container::operator[](int16 i)
     void Container::Unlist(Item *it)
     EvReturn Container::Insert(EventInfo &e)
     bool Container::XInsert(Item *it)
     EvReturn Container::TakeOut(EventInfo &e)
     int32 Container::Weight()
     Item* Creature::RandInv()

*/

#include <vector>
#include "Incursion.h"
#include "HideCheck.h"

bool isExchange = false;

/*****************************************************************************\
*                             MONSTER INVENTORY                               *
\*****************************************************************************/

#define QD(time) (time / (e.EActor->HasFeat(FT_QUICK_DRAW) ? 4 : 1))
#define FE(time) (time / (e.EActor->HasFeat(FT_FASTER_THAN_THE_EYE) ? 4 : 1))


Item* Monster::InSlot(int8 slot, bool eff)
{
  /* Later, tweak this for left and right rings, etc. */
  Item *it = oItem(Inv);
  if (eff && HasStati(ALT_ITEM,slot)) {
    ASSERT (GetStatiObj(ALT_ITEM,slot)->isItem());
    return (Item*) (GetStatiObj(ALT_ITEM,slot));
    }
  if (!TMON(mID)->HasSlot(slot))
    return NULL;
  while(it) {
    if (it->IFlags & IF_WORN) {
      switch (slot) {
        case SL_WEAPON: if (it->isType(T_WEAPON)) return it; break; 
        case SL_READY: if (it->isType(T_SHIELD)) return it; break;
        case SL_ARCHERY: if (it->isType(T_BOW)) return it; break;
        default: if (it->activeSlot(slot)) return it; break; 
      }
    }
    it = oItem(it->Next);
  }
  return NULL;
}

EvReturn Monster::Wield(EventInfo &e) {
    Item *it;
    int8 paramslot = (int8)e.EParam;
    if (!TMON(mID)->HasSlot(paramslot))
        return ABORT;
    if (paramslot == SL_WEAPON || paramslot == SL_ARCHERY)
        if (e.EItem->Size(this) > e.EActor->GetAttr(A_SIZ)+1)
            return ABORT;

    if (e.EItem->GetQuantity() > 1 && e.EItem->activeSlot(paramslot) && !e.EItem->isGroup(WG_THROWN)) {
        it = e.EItem->TakeOne();
        it->Next = Inv;
        Inv = it->myHandle;
        it->SetOwner(e.EActor->myHandle);
        it->IFlags &= ~IF_WORN;
        e.EItem = it;
    }
    if (it = InSlot(paramslot)) {
        if (Throw(EV_TAKEOFF,this,NULL,it) == ABORT)
            return ABORT;
        ASSERT(!InSlot(paramslot))
    }

    if (paramslot == SL_ARMOUR && m && isThreatened()) {
        IPrint("You cannot put on armour while threatened by hostile creatures.");
        return ABORT;
    }

    /* Monsters can only wield things in their active slots,
    which is fine because that's all they need. We don't
    keep track of whether Joe kobold has his Wand of Striking
    in his belt slot or his ready hand slot -- we just want
    to make sure he can't get the benefit of two suits of
    armour at once. */
    if (!e.EItem->activeSlot(paramslot))
        return DONE;

    DPrint(e,NULL,"An <EActor> readies an <EItem>."); 
    e.EItem->IFlags |= IF_WORN;
    /* inc-jy2wg probe. Value "drain": the first unplaced wielder is made good,
       its item unholy, and play mode forced, to log what the drain does to it.
       Any other value: kill that monster, to test Death with no map. */
    bool pdrain = false, pwas = false;
    if (!m && getenv("INCURSION_UNPLACED_DEATH_PROBE")) {
        static bool fired = false;
        if (!fired) {
            fired = true;
            pdrain = !strcmp(getenv("INCURSION_UNPLACED_DEATH_PROBE"), "drain");
            FILE *pf = fopen(Format("%slogs/unplaced-death.log",
                (const char*)T1->IncursionDirectory), "a");
            if (pf) { fprintf(pf, pdrain ? "drain probe armed\n" :
                "forced death of unplaced monster\n"); fclose(pf); }
            if (pdrain) {
                GainPermStati(ALIGNMENT, NULL, SS_MISC, AL_GOOD);
                e.EItem->AddQuality(WQ_UNHOLY);
                pwas = theGame->PlayMode;
                theGame->PlayMode = true;
            } else {
                ThrowDmg(EV_DEATH,AD_DREX,0,"negative energy",this,this);
                if (Flags & F_DELETE)
                    return DONE;
            }
        }
    }
    /* inc-jy2wg: a port defect from inc-qaav4, not upstream. The drain is for
       wielding in play. A monster still being built has no map (m == NULL),
       even during play (summon, rest encounter); equipping its generated gear
       is not a wield, and the drain could kill it at birth. */
    if (theGame->InPlay() && m && opposesAlignmentOf(e.EItem)) {
        /* Two levels, as for a character: lower the A_AID neglev total by 2. */
        if (HasStati(ADJUST_DMG,A_AID))
            GetStati(ADJUST_DMG,A_AID)->Mag -= 2;
        else
            GainPermStati(ADJUST_DMG,NULL,SS_ATTK,A_AID,-2);
        if (max(1,ChallengeRating()) + SumStatiMag(ADJUST_DMG,A_AID) <= 0) {
            ThrowDmg(EV_DEATH,AD_DREX,0,"negative energy",this,this);
            if (Flags & F_DELETE)
                return DONE;
        }
    }
    if (pdrain) {
        theGame->PlayMode = pwas;
        FILE *pf = fopen(Format("%slogs/unplaced-death.log",
            (const char*)T1->IncursionDirectory), "a");
        if (pf) { fprintf(pf, "drain=%d died=%d\n",
            (int)SumStatiMag(ADJUST_DMG,A_AID), (int)((Flags & F_DELETE) != 0)); fclose(pf); }
    }
    if (HasFeat(FT_SOULBLADE) && e.EItem->activeSlot(paramslot))
        wieldSoulblade(e.EItem);

    if (e.EItem->eID && e.EItem->activeSlot(paramslot)) {
        e.eID = e.EItem->eID;
        e.isWield = true;  
        if (TEFF(e.EItem->eID)->HasFlag(EF_CURSED)) {
            if (e.EItem->isKnown(KN_MAGIC|KN_BLESS)) 
                e.EActor->IPrint("The <EITem> curses itself!");
            e.EItem->IFlags &= ~(IF_BLESSED);
            e.EItem->IFlags |= (IF_CURSED);
        } 
        ReThrow(EV_EFFECT,e);
        ASSERT(e.EActor); 
    } 

    Timeout += QD(2000) / (100 + 10 * Mod(A_DEX));
    return DONE;
}

EvReturn Monster::TakeOff(EventInfo &e)
  {
    if (e.EItem->IFlags & IF_CURSED)
      return ABORT;
      
    if (e.EParam == SL_ARMOUR && m && isThreatened())
      {
        IPrint("You cannot take off armour while threatened by hostile creatures.");
        return ABORT;
      }
      
    e.EItem->IFlags &= ~IF_WORN;
		e.EItem->RemoveEffStati(FIND("soulblade"));
		if (e.EItem->isType(T_ARMOUR) || e.EItem->isType(T_SHIELD))
      if (e.EItem->HasQuality(AQ_ETHEREALNESS))
		    RemoveStati(PHASED);
		Timeout += QD(2000) / (100 + 10 * Mod(A_DEX));
    return DONE;
  }

EvReturn Monster::PickUp(EventInfo &e)
  {
    if (HasMFlag(M_NOHANDS))
      return ABORT;
    if (HasStati(DO_NOT_PICKUP))
      return ABORT;
    if (e.EItem->Weight() > MaxPress())
      return ABORT;
    if ((e.EItem->Material() == MAT_SILVER || e.EItem->isBlessed()) && 
        (isMType(MA_DEMON) || isMType(MA_LYCANTHROPE) ||
         isMType(MA_DEVIL) || isMType(MA_UNDEAD)))
      return ABORT; 
    if(onPlane() != e.EItem->onPlane()) {
      if (!e.EItem->isGhostTouch() && !e.EActor->HasStati(MANIFEST)) {
        return ABORT; 
      } 
    } 
    
      

    if (e.EItem->isIllusion() && !e.EItem->isShade())
      {
        Thing *t; int16 i;
        IDPrint("As you reach to pick up the <Obj1>, your hand passes "
                "through it, and it winks out of existence!",
                "As the <Obj2> reaches to pick up the <Obj1>, <his:Obj2> hand passes "
                "through it, and it winks out of existence!", e.EItem, this);
        
        /* This warrants a disbelief check! */
        MapIterate(m,t,i)
          if (t->isCreature() && ((Creature*)t)->Perceives(e.EItem)) {
            e.EItem->DisbeliefCheck((Creature*)t);
            if (!e.EItem->HasStati(ILLUSION))  /* inc-yam9: removed by disbelief */
              break;
          }
        if (e.EItem->HasStati(ILLUSION))  /* inc-yam9: already gone */
          e.EItem->Remove(true);
        if (!HasFeat(FT_FASTER_THAN_THE_EYE)) {
          e.EActor->ProvokeAoO(); // WW: SRD Combat I
          if (e.EActor->isDead()) 
            return DONE;
          }
        Timeout += FE(1000) / (100 + 10 * Mod(A_DEX));        
        return DONE;
      }

    DPrint(e,NULL,"An <EActor> picks up an <EItem>."); 
    if (!HasFeat(FT_FASTER_THAN_THE_EYE)) {
      e.EActor->ProvokeAoO(); // WW: SRD Combat I
      if (e.EActor->isDead()) return ABORT; 
      }
    Timeout += FE(1500) / (100 + 10 * Mod(A_DEX));
    
    /* Remove the Item from the Map */
    e.EItem->Remove(false);

    /* Place the newly picked up item at the head
       of our Inventory linked list. */
    e.EItem->Next = Inv;
    Inv = e.EItem->myHandle;
    
    e.EItem->SetOwner(e.EActor->myHandle);
    LootClaimTaken(e.EItem, e.EActor);
    if (e.EActor && e.EActor->m)
      HideTrigger(e.EActor, ItemSizePenalty(e.EItem));
    return DONE;
  }

EvReturn Monster::Drop(EventInfo &e) {
  if (HasMFlag(M_NOHANDS))
    return ABORT;
  /* Take off the item, if necessary */
  if (e.EItem->IFlags & IF_WORN)
    if (Throw(EV_TAKEOFF,this,NULL,e.EItem) == ABORT)
      return ABORT;

  int16 sizePen = ItemSizePenalty(e.EItem);
  /* Place it on the map */
  e.EItem->Remove(false);
  e.EItem->PlaceAt(m,x,y);
  Timeout += FE(1000) / (100 + 10 * Mod(A_DEX));
  DPrint(e,NULL,"An <EActor> drops an <EItem>."); 
  if (e.EActor && e.EActor->m)
    HideTrigger(e.EActor, sizePen);
  return DONE; // ww: had no return value!
}

void Monster::DropAll()
  {
    Item *it;
    while(Inv) {
      it = oItem(Inv);
      it->Remove(false);
      it->IFlags &= ~IF_PROPERTY;
      if (Throw(EV_TAKEOFF,this,NULL,it) != ABORT)
        it->PlaceAt(m,x,y);
      }
  }

/* upstream: FirstInv()/NextInv() kept the walk cursor in one function-local
   static per class, so a walk begun inside another walk of the same class
   moved the outer cursor. INVARIANT: a nested walk leaves the outer cursor
   where it was (InvCursorGuard). Upstream's: plain shared state, no platform
   or typedef dependence, so Win32 fails the same way. Observed via
   tools/check_inv_cursor.sh (inc-y2fkq); not sent. */
struct MonInvCursor { Item *it, *it2; hObj itH, owner; };
static MonInvCursor g_monCur;

Item* Monster::GetInv(bool first)
  {
    Item *&it = g_monCur.it, *&it2 = g_monCur.it2;
    hObj &itH = g_monCur.itH;
    Thing *t;

    if (first)
      { it = oItem(Inv); itH = it ? it->myHandle : 0; g_monCur.owner = myHandle; }
    
    if (!it)
      return NULL;

    it2 = it;
    if (it->isType(T_CONTAIN) && ((Container*)it)->Contents) {
      it = oItem(((Container*)it)->Contents); itH = it ? it->myHandle : 0;
      return it2;
      }

    if (it->Next) {
      it = oItem(it->Next); itH = it ? it->myHandle : 0;
      return it2;
      }

    t = oThing(it->Parent);
    if (!t)
      it = NULL;
    else if (t->isItem())
      it = oItem(t->Next);
    else if (t->isMonster())
      it = NULL;
    else
      Error("Glitch in Monster::GetInv!");
    itH = it ? it->myHandle : 0;

    return it2;
}

/*****************************************************************************\
 *                            CHARACTER INVENTORY                            *
\*****************************************************************************/

Item* Character::InSlot(int8 sl, bool eff) {
    if (eff && HasStati(ALT_ITEM,sl)) {
        ASSERT (GetStatiObj(ALT_ITEM,sl)->isItem());
        return (Item*) (GetStatiObj(ALT_ITEM,sl));
    }
    if (sl != SL_LIGHT && sl != SL_INAIR && !TMON(mID)->HasSlot(sl))
        return NULL;
    return sl > SL_LAST ? NULL : oItem(Inv[sl]);
}

/* inc-h5aql: Wield's two-hand test, shared with the weapon-set picker. */
bool Character::NeedsBothHands(Item *it) {
    return (TITEM(it->iID)->HasFlag(WT_EXOTIC_1H) && !HasEffStati(WEP_SKILL,it->iID) && !HasFeat(FT_MONKEY_GRIP)) ||
           (it->Size(this) + TITEM(it->iID)->HasFlag(WT_TWO_HANDED) > (Attr[A_SIZ] + (it->isType(T_SHIELD) ? 0 : HasFeat(FT_MONKEY_GRIP))));
}

EvReturn Character::Wield(EventInfo &e) {
    int8 paramslot = (int8)e.EParam;
    if (!TMON(mID)->HasSlot(paramslot)) {
        IPrint("You can't use that inventory slot in your current form.");
        return ABORT;
    }
    if (e.EItem->GetQuantity() > 1 && e.EItem->activeSlot(paramslot) && !e.EItem->isGroup(WG_THROWN)) {
        IPrint("You can't wield multiple items in an active slot.");
        return ABORT;
    }
    if (e.EItem->isType(T_CLOTHES) && paramslot == SL_CLOTHES && e.EItem->eID)
        if (InSlot(SL_CLOAK) && InSlot(SL_CLOAK)->eID) {
            IPrint("You can't wear both a magical cloak and magical "
                "clothing; both occupy the same metaphysical 'niche'.");
            return ABORT;
        }
    if (e.EItem->isType(T_CLOAK) && paramslot == SL_CLOAK && e.EItem->eID)
        if (InSlot(SL_CLOTHES) && InSlot(SL_CLOTHES)->eID) {
            IPrint("You can't wear both a magical cloak and magical "
                "clothing; both occupy the same metaphysical 'niche'.");
            return ABORT;
        }

    Item *other;
    if ((paramslot == SL_WEAPON && (other = InSlot(SL_READY))) || (paramslot == SL_READY && (other = InSlot(SL_WEAPON))))
        if (e.EItem->HasIFlag(WT_REACH) != other->HasIFlag(WT_REACH))
            if (e.EItem->isType(T_WEAPON) && other->isType(T_WEAPON)) {
                IPrint("You cannot wield a reach weapon along with a non-reach weapon.");
                return ABORT;
            }

    if (paramslot == SL_ARMOUR && m && isThreatened()) {
        IPrint("You cannot put on armour while threatened by hostile creatures.");
        return ABORT;
    }
    if (paramslot == SL_ARMOUR && m && (HasStati(STUCK) || HasStati(PRONE))) {
        IPrint("You cannot put on armour while stuck or prone.");
        return ABORT;
    }

    if (m && theGame->InPlay() && x != -1) { 
        if ((isMType(MA_DEMON) || isMType(MA_LYCANTHROPE) || isMType(MA_DEVIL) || isMType(MA_UNDEAD))) {
            if (e.EItem->Material() == MAT_SILVER) {
                IPrint("You are too fiendish to use silver items."); 
                return ABORT; 
            } else if (e.EItem->isBlessed()) {
                e.EItem->MakeKnown(KN_BLESS);
                IPrint("You are too unholy to use blessed items."); 
                return ABORT; 
            } 
        }

        if (onPlane() != PHASE_MATERIAL) {
            if (!e.EItem->isGhostTouch()) {
                IPrint("You are incorporeal and cannot use material items."); 
                return ABORT; 
            } 
        } 
    }

    if (paramslot == SL_ARCHERY)
        Error("Character attempting to use the fake SL_ARCHERY slot!");
    if (paramslot == SL_WEAPON || paramslot == SL_READY) 
        if (e.EItem->isType(T_WEAPON) || e.EItem->isType(T_BOW) || e.EItem->isType(T_SHIELD)) {
            if (e.EItem->Size(this) > Attr[A_SIZ]+1) {
                IPrint("The <Obj> is too large for you to wield effectively.",e.EItem);
                return ABORT;
            }

            /* Monkey Grip lets a character hold a one-handed exotic weapon
               (e.g. a bastard sword) in a single hand without its exotic
               proficiency, freeing the off hand for a shield. This is a port
               design choice, not an upstream defect, so it carries no
               upstream: mark. Values.cpp grants such a grip the two-handed
               1.5x Strength bonus at a -2 to hit. */
            if (NeedsBothHands(e.EItem)) {
                if (Inv[SL_WEAPON] || Inv[SL_READY]) {
                    IPrint("You grip the <Obj> experimentally, and find you would need both hands free to wield it well.", e.EItem);
                    return ABORT;
                }
                Inv[SL_WEAPON] = e.EItem->myHandle;
                Inv[SL_READY]  = e.EItem->myHandle;
            } else if (!Inv[SL_WEAPON] && !Inv[SL_READY] && theGame->InPlay() && e.EItem->isType(T_WEAPON) && (isExchange || yn(XPrint("Wield the <Obj> two-handed?",e.EItem)))) {
                Inv[SL_WEAPON] = e.EItem->myHandle;
                Inv[SL_READY]  = e.EItem->myHandle;
            }
        }

    Inv[paramslot] = e.EItem->myHandle;
    e.EItem->SetOwner(e.EActor->myHandle);

    if (e.EItem->activeSlot(paramslot))
        e.EItem->IFlags |= IF_WORN;
    if (theGame->InPlay()) {
        Timeout += QD(2000) / (100 + 10 * Mod(A_DEX));
        DPrint(e,NULL,"An <EActor> readies an <EItem>."); 
    }

    if (opposesAlignmentOf(e.EItem)) {
        IPrint("Wielding the <Obj> makes you feel uneasy.",e.EItem);
        /* One wield event drains two levels, even when it fills two slots. */
        if (theGame->InPlay() && e.EItem->activeSlot(paramslot))
            DrainLevels(2);
        /* A death ends the wield: nothing below may touch a dead wielder. */
        if (isDead())
            return DONE;
    }

    if (HasFeat(FT_SOULBLADE) && e.EItem->activeSlot(paramslot))
        wieldSoulblade(e.EItem);		  

    if (e.EItem->eID && e.EItem->activeSlot(paramslot)) {
        e.eID = e.EItem->eID;
        e.isWield = true;  
        if (TEFF(e.EItem->eID)->HasFlag(EF_CURSED)) {
            if (e.EItem->isKnown(KN_MAGIC|KN_BLESS)) 
                e.EActor->IPrint("The <EITem> curses itself!");
            e.EItem->IFlags &= ~(IF_BLESSED);
            e.EItem->IFlags |= (IF_CURSED);
        } 
        ReThrow(EV_EFFECT,e);
        ASSERT(e.EActor); 
    }

    if (paramslot == SL_LIGHT && isPlayer())
        thisp->UpdateMap = true;
    return DONE;
}

EvReturn Character::TakeOff(EventInfo &e) {
      int16 i;
      for (i=0;i!=SL_LAST;i++)
          if (Inv[i] == e.EItem->myHandle)
              if (!TMON(mID)->HasSlot(i)) { 
                  IPrint("You can't access that inventory slot in your current form.");
                  return ABORT;
              }

      if (e.EParam == SL_ARMOUR && m && isThreatened()) {
          IPrint("You cannot take off armour while threatened by hostile creatures.");
          return ABORT;
      }
      if (e.EParam == SL_ARMOUR && m && (HasStati(STUCK) || HasStati(PRONE))) {
          IPrint("You cannot remove armour while stuck or prone.");
          return ABORT;
      }

      if (isPlayer() && e.EParam == SL_WEAPON)
          if (thisp->DigMode) {
              IPrint("You stop digging.");
              thisp->DigMode = false;
          }

      Timeout += QD(2000) / (100 + 10 * Mod(A_DEX));
      if (e.EItem->IFlags & IF_CURSED) {
          for(i=0;i!=SL_LAST;i++)
              if (Inv[i] == e.EItem->myHandle)
                  if (e.EItem->activeSlot(i)) {
                      if (i == SL_WEAPON || i == SL_READY)
                          IPrint("Try as you might, you can't seem to "
                          "let go of your <Obj>.", e.EItem);
                      else
                          IPrint("Try as you might, you can't seem to "
                          "get the <Obj> off.", e.EItem);
                      e.EItem->MakeKnown(KN_CURSE);
                      return ABORT;
                  }
      }

      /* upstream: taking a held weapon off provokes an attack of opportunity
         (SRD 3.5, sheathing); no take-off path called ProvokeAoO. Plain game
         logic, so Win32 misbehaves the same. Observed (tools/check_weapon_sets.sh
         AC8); inc-h5aql; not sent. Exchange provokes once itself (isExchange). */
      if (!isExchange && m && !HasFeat(FT_FASTER_THAN_THE_EYE) &&
          (e.EParam == SL_WEAPON || e.EParam == SL_READY) &&
          (e.EItem->isType(T_WEAPON) || e.EItem->isType(T_BOW))) {
          ProvokeAoO();
          if (isDead())
              return DONE;
      }

      for(i=0;i!=SL_LAST;i++)
          if (Inv[i] == e.EItem->myHandle)
              Inv[i] = 0;
      e.EItem->IFlags &= ~IF_WORN;
      e.EItem->RemoveEffStati(FIND("soulblade"));
      if (e.EItem->isType(T_ARMOUR) || e.EItem->isType(T_SHIELD))
          if (e.EItem->HasQuality(AQ_ETHEREALNESS))
              RemoveStati(PHASED);
      if (e.EItem->isType(T_LIGHT) && isPlayer())
          thisp->UpdateMap = true;
      return DONE;
  }

/* upstream: part of the same defect marked at Creature::WAttack
   (src/Fight.cpp) -- picking an item up was one of the nine actions
   STUCK wrongly forbade an anchored creature, though the SRD's entangled
   condition permits it. Observed, tools/check_stuck_fights.sh. inc-18q6.
   Not sent. */
EvReturn Character::PickUp(EventInfo &e) {
    uint8 i;
    if (HasMFlag(M_NOHANDS)) {
        IPrint("But you have no hands!");
        return ABORT;
    }

    if (HasStati(GRAPPLED) || HasStati(GRABBED) || HasStati(GRAPPLING)) {
        IPrint("You can't pick something up while grappling.");
        return ABORT;
    }
    if (HasStati(CHARGING) && !HasFeat(FT_SPIRITED_CHARGE)) {
        if (HasStati(AUTO_CHARGE)) {
            RemoveStati(CHARGING);
        } else {
            IPrint("You can't pick something up while charging unless you have the Spirited Charge feat.");
            return ABORT;
        } 
    } 

    if (e.EItem->isIllusion() && !e.EItem->isShade()) {
        Thing *t; int16 i;
        if (!e.EItem->isRealTo(e.EActor)) {
            IPrint("You can't pick up an illusionary item.");
            return ABORT;
        }
        /* upstream: the item must reuse argument 1 after Obj2.
           Base-code token dispatch also advances bare Obj on Win32;
           no platform typedef or compiler-specific construct is involved.
           Traced. inc-ur9b. Not sent upstream. */
        IDPrint("As you reach to pick up the <Obj>, your hand passes "
            "through it, and it winks out of existence!",
            "As the <Obj2> reaches to pick up the <Obj1>, <his:Obj2> hand passes "
            "through it, and it winks out of existence!", e.EItem, this);

        /* This warrants a disbelief check! */
        MapIterate(m,t,i)
            if (t->isCreature() && ((Creature*)t)->Perceives(e.EItem)) {
                e.EItem->DisbeliefCheck((Creature*)t);
                if (!e.EItem->HasStati(ILLUSION))  /* inc-yam9: removed by disbelief */
                    break;
            }
        if (e.EItem->HasStati(ILLUSION))  /* inc-yam9: already gone */
            e.EItem->Remove(true);
        if (!HasFeat(FT_FASTER_THAN_THE_EYE)) {
            e.EActor->ProvokeAoO(); // WW: SRD Combat I
            if (e.EActor->isDead()) 
                return DONE;
        } 
        Timeout += FE(1000) / (100 + 10 * Mod(A_DEX));
        return DONE;
    }

    if (e.EItem->Weight() > MaxPress()) {
        IPrint(Format("%s weighs %d and you cannot lift more than %d.",
            (const char*)e.EItem->Name(NA_THE),
            e.EItem->Weight() / 10, 
            MaxPress() / 10));
        return ABORT;
    }
    if((isMType(MA_DEMON) || isMType(MA_LYCANTHROPE) ||
        isMType(MA_DEVIL) || isMType(MA_UNDEAD))) {
            if (e.EItem->Material() == MAT_SILVER) {
                IPrint("You are too fiendish to pick up silver items."); 
                return ABORT; 
            } else if (e.EItem->isBlessed()) {
                e.EItem->MakeKnown(KN_BLESS);
                IPrint("You are too unholy to pick up blessed items."); 
                return ABORT; 
            } 
    }
    if(onPlane() != e.EItem->onPlane()) {
        TextVal PhaseDesc2[] = {
            { PHASE_MATERIAL, "material" },
            { PHASE_ETHEREAL, "ethereal" },
            { PHASE_ASTRAL,   "astral" },
            { PHASE_SHADOW,   "in the Demiplane of Shadows" },
            { PHASE_NEGATIVE, "in the Negative Material Plane" },
            { 0, NULL } };      

            if (!e.EItem->isGhostTouch() && !e.EActor->HasStati(MANIFEST)) {
                IPrint("You are <str> and thus the <Obj> <Str> intangible to you.",
                    Lookup(PhaseDesc2,onPlane()),e.EItem,
                    e.EItem->isPlural() ? "are" : "is"); 
                return ABORT; 
            } 
    } 

    DPrint(e,NULL,"An <EActor> picks up an <EItem>.");
    e.EItem->MakeKnown(KN_HANDLED);

    if (!HasFeat(FT_FASTER_THAN_THE_EYE)) {
        e.EActor->ProvokeAoO(); // WW: SRD Combat I
        if (e.EActor->isDead()) return ABORT; 
    }
    Timeout += FE(1500) / (100 + 10 * Mod(A_DEX));

    int16 sizePen = ItemSizePenalty(e.EItem);
    e.EItem->Remove(false);
    e.EItem->SetOwner(e.EActor->myHandle);
    LootClaimTaken(e.EItem, e.EActor);
    LegendIdent(e.EItem); 
    /* ww: do this before stacking, otherwise if you have a healing potion and
    * you have wiz-ident you pick up an unidentified one */
    for(i=0;i!=SL_LAST;i++)
        if (InSlot(i) && !e.EItem->activeSlot(i))
            if (InSlot(i)->TryStack(e.EItem)) {
                e.EItem = NULL;
                if (e.EActor && e.EActor->m)
                    HideTrigger(e.EActor, sizePen);
                return DONE;
            }
    if (this->isPlayer()) {
        int ap = thisp->Opt(OPT_AUTOPICKUP);
        Container *pack; 
        if (ap == 2 && Inv[SL_PACK] && 
            oItem(Inv[SL_PACK])->Type == T_CONTAIN &&
            (InSlot(SL_PACK) || AbilityLevel(CA_WILD_SHAPE))) { 
                // also check pack
                pack = (Container*)oItem(Inv[SL_PACK]);
                if (pack)
                    for (int j=0; (*pack)[j] != NULL; j++) {
                        if (*((*pack)[j]) == *e.EItem) {
                            IPrint("AutoStowing: <Obj>.",e.EItem);
                            if (Throw(EV_INSERT,this,NULL,pack,e.EItem)==DONE) {
                                if (e.EActor && e.EActor->m)
                                    HideTrigger(e.EActor, sizePen);
                                return DONE;
                            }
                        }
                    } 
        } 
    }

    e.EItem->RemoveStati(DROPPED,SS_MISC,-1,-1,e.EActor);
    Inv[SL_INAIR] = e.EItem->myHandle;
    e.EItem->SetOwner(e.EActor->myHandle);
    if (isPlayer() && !HasEffStati(ACTING,FIND("AutoLoot")))
        thisp->MyTerm->InventoryManager(true);
    else if (!isPlayer())
        Error("NPC Inventory?!");
    if (e.EActor && e.EActor->m)
        HideTrigger(e.EActor, sizePen);
    return DONE;
}

EvReturn Character::Drop(EventInfo &e)
  {
    uint16 i;
    if (HasMFlag(M_NOHANDS) && (Inv[SL_INAIR] != e.EItem->myHandle))
      {
        IPrint("But you have no hands!");
        return ABORT;
      }
      
    if (HasStati(ENGULFED))
      {
        IPrint("You can't drop items while engulfed.");
        return ABORT;
      }
      
    e.EItem->SetOwner(0);
    for(i=0;i!=SL_LAST;i++)
      if (Inv[i] == e.EItem->myHandle)
        Inv[i] = 0;

    int16 sizePen = ItemSizePenalty(e.EItem);
    e.EItem->PlaceAt(m,x,y);
    Timeout += FE(1000) / (100 + 10 * Mod(A_DEX));
    DPrint(e,NULL,"An <EActor> drops an <EItem>."); 
    e.EItem->GainPermStati(DROPPED,e.EActor,SS_MISC);
    
    if (e.EActor && e.EActor->m)
      HideTrigger(e.EActor, sizePen);
    return DONE;
  }

void Character::DropAll()
  {
    Item *it; int16 i;
    for(i=0;i!=SL_LAST;i++)
      if (Inv[i]) {
        it = oItem(Inv[i]);
        it->Remove(false);
        it->PlaceAt(m,x,y);
        }
  }

bool Character::Swap(int8 s) {
    Item *i, *i2; bool split = false;
    ASSERT(s != SL_INAIR);
    i = i2 = NULL;
    static TextVal BadSlotMsg[] = {
        { SL_READY, "That's too big for you to grip properly." },
        { SL_WEAPON, "That's too big for you to grip properly." },
        { SL_LSHOULDER, "That won't sit well on your shoulder." },
        { SL_RSHOULDER, "That won't sit well on your shoulder." },
        { SL_BELT, "Only girdles and belts can go there." },
        { SL_LIGHT, "Only a light source can go there." },
        { SL_EYES, "Only eyes, monocles and masks can go there." },
        { SL_CLOTHES, "Only robes and outfits can go in that slot." },
        { SL_ARMOUR, "Only body armour can go there." },
        { SL_BOOTS, "Only footwear can go there." },
        { SL_CLOAK, "Only cloaks can go in that slot.",  },
        { SL_CLOTHES, "Only clothing can go there." },
        { SL_LRING, "Only rings can be worn on your left finger." },
        { SL_RRING, "Only rings can be work on your right finger." },
        { SL_AMULET, "Only amulets, necklaces, periapts and brooches can go in that slot." },
        { SL_GAUNTLETS, "Only gauntlets or gloves can be worn on your hands." },
        { SL_HELM, "Only caps, helms, circlets, tiaras, headbands and helmets go there." },
        { SL_BRACERS, "Only bracers can go in that slot." },
        { SL_BELT1, "That's too large to fit well on your belt." },
        { SL_BELT2, "That's too large to fit well on your belt." },
        { SL_BELT3, "That's too large to fit well on your belt." },
        { SL_BELT4, "That's too large to fit well on your belt." },
        { SL_BELT5, "That's too large to fit well on your belt." },
        { SL_PACK, "Only a backpack or bag can serve as your pack." },
        { 0, NULL } };
        /* Assumption: everything can go in the 'inair' slot, and everything
        can be taken out of the 'inair' slot without problems. Further,
        items have no special behaviour when placed in/taken out of this
        slot. This makes sense, really. */

    if (!TMON(mID)->HasSlot(s)) {
        IPrint("You can't use that inventory slot in your current form.");
        return false;
    }

    if (s == SL_ARMOUR || s == SL_CLOAK || s == SL_CLOTHES)
        if (HasStati(RAGING)) {
            IPrint("You can't do that while raging.");
            return false;
        }

    if (Inv[SL_INAIR]) {
        i2 = oItem(Inv[SL_INAIR]);
        if (!i2->allowedSlot(s,this)) {
            IPrint(Lookup(BadSlotMsg,s));
            return false;
        }
    }

    if (i2 && i2->GetQuantity() > 1)
        if (i2->activeSlot(s) && !i2->isGroup(WG_THROWN)) {
            if (Inv[s]) {
                IPrint("You need to put the <Obj> somewhere else first.", oThing(Inv[s]));
                return false;
            }
            split = true;
            i2 = i2->TakeOne();
        }

    if (Inv[s]) {
        i = oItem(Inv[s]);
        if (i2 && !i2->activeSlot(s))
            if (i->TryStack(i2)) {
                Inv[SL_INAIR] = 0;
                return true;
            }
        if (i->activeSlot(s)) {
            if (ThrowVal(EV_REMOVE,s,this,NULL,i,NULL)==ABORT)
                return false;
            if (Inv[s])
                return false;
        } else
            Inv[s] = 0;
    }

    if (Inv[SL_INAIR] && !i2->isDead()) 
        if (ThrowVal(EV_WIELD,s,this,NULL,i2,NULL)==ABORT) {
            if (split) {
                /* Add i2 back to the stack in SL_INAIR */
                oItem(Inv[SL_INAIR])->Quantity++;
                i2->Remove(true);
                return false;
            }
            /* Assumption: anything that can be removed from a slot
            can be placed back into it as well. */
            if (!i || ThrowVal(EV_WIELD,s,this,NULL,i) != ABORT)
                Inv[s] = i ? i->myHandle : 0;
            Inv[SL_INAIR] = i2 ? i2->myHandle: 0;

            return false;
        }

    /* The wield may have killed the wielder; CalcValues on a dead character
       reads stale item handles. */
    if (isDead())
        return true;

    if (i && thisp->MyTerm->AltDown() && i->GetQuantity() > 1 && !Inv[SL_INAIR]) {
        Item *_i;
        _i = OneSomeAll(i,this);
        if (_i != i) {
            Inv[SL_INAIR] = _i->myHandle;
            _i->SetOwner(myHandle);
            Inv[s]        = i->myHandle;
            i->SetOwner(myHandle);
            CalcValues();
            return true;
        }
        i = _i;
    } else if (i2 && thisp->MyTerm->AltDown() && i2->GetQuantity() > 1 && !Inv[s]) {
        Item *_i2;
        _i2 = OneSomeAll(i2,this);
        if (_i2 != i2) {
            Inv[s] = _i2->myHandle;
            _i2->SetOwner(myHandle);
            Inv[SL_INAIR]        = i2->myHandle;
            i2->SetOwner(myHandle);
            CalcValues();
            return true;
        }
        i2 = _i2;
    }

    if (!split)
        Inv[SL_INAIR] = (i && !i->isDead()) ? i->myHandle : 0;
    Inv[s]       = (i2 && !i2->isDead()) ? i2->myHandle : 0;
    CalcValues();
    return true;
}

// ww: return the best item of the given iID (or make one) ... used by Gods
// in IRH files to make your best matching weapon a chosen weapon, etc. 
Item* Creature::FindBestItemOrCreate(rID iID)
{
  Item * best = NULL;
  int best_level = 0; 

  Item * it;
  for(it=FirstInv();it;it=NextInv()) {
    if (it->iID == iID) {
      if (!best || it->ItemLevel() > best_level) {
        best = it; best_level = it->ItemLevel();
      } 
    } 
  } 
  if (!best)
    best = Item::Create(iID);

  return best; 
}

struct ChrInvCursor { Item *it, *it2; hObj itH; int8 sl; hObj owner; };
static ChrInvCursor g_chrCur;

/* The walk cursors are saved and restored together; see InvCursorGuard. */
InvCursorGuard::InvCursorGuard() {
    chIt = g_chrCur.itH;
    chIt2 = g_chrCur.it2; chSl = g_chrCur.sl; chOwner = g_chrCur.owner;
    mnIt = g_monCur.itH;
    mnIt2 = g_monCur.it2; mnOwner = g_monCur.owner;
}

/* True when handle h is a live item inside the pack of creature owner. Reads
   every link with GetQuiet: a dead link ends the walk up the chain, silently. */
static bool InPackOf(hObj h, hObj owner) {
    Object *o = theRegistry->GetQuiet(h);
    if (!o || !owner || !o->isItem() || !theRegistry->GetQuiet(owner))
        return false;
    Thing *t = ((Item*)o)->GetParentQuiet();
    for (int depth = 0; t && depth < 64; depth++) {
        if (t->isCreature())
            return t->myHandle == owner;
        if (!t->isItem())
            return false;
        t = ((Item*)t)->GetParentQuiet();
    }
    return false;
}

InvCursorGuard::~InvCursorGuard() {
    g_chrCur.it2 = chIt2; g_chrCur.sl = chSl; g_chrCur.owner = chOwner;
    if (!chIt)
        g_chrCur.it = NULL;
    else if (InPackOf(chIt, chOwner))
        g_chrCur.it = (Item*)theRegistry->GetQuiet(chIt);
    else {
        g_chrCur.it = NULL;
        g_chrCur.sl = SL_LAST;
    }
    g_chrCur.itH = g_chrCur.it ? chIt : 0;
    g_monCur.it2 = mnIt2; g_monCur.owner = mnOwner;
    if (!mnIt)
        g_monCur.it = NULL;
    else if (InPackOf(mnIt, mnOwner))
        g_monCur.it = (Item*)theRegistry->GetQuiet(mnIt);
    else
        g_monCur.it = NULL;
    g_monCur.itH = g_monCur.it ? mnIt : 0;
}

Item* Character::GetInv(bool first) {
    Item *&it = g_chrCur.it, *&it2 = g_chrCur.it2;
    int8 &sl = g_chrCur.sl;
    hObj &itH = g_chrCur.itH;
    Thing *t;

    if (first) {
        sl = 0;
        it = oItem(Inv[sl]); itH = it ? it->myHandle : 0;
        g_chrCur.owner = myHandle;
    }

    if (!it) {
        if (sl == SL_LAST)
            return NULL;

        do {
            sl++;
        } while ( (sl != SL_LAST && !Inv[sl]) ||
            // ww: previously we would return a two-handed weapon twice!
            (sl == SL_READY && Inv[sl] == Inv[sl+1]) );
        if (sl == SL_LAST)
            return NULL;
        it = oItem(Inv[sl]); itH = it ? it->myHandle : 0;
    }

    it2 = it;
    if (it->isType(T_CONTAIN) && ((Container*)it)->Contents) {
        it = oItem(((Container*)it)->Contents); itH = it ? it->myHandle : 0;
        return it2;
    }

    if (it->Next) {
        it = oItem(it->Next); itH = it ? it->myHandle : 0;
        return it2;
    }

    t = oThing(it->Parent);    
    if (!t)
        it = NULL;
    else if (t->isItem())
        it = oItem(t->Next);
    else if (t->isCharacter())
        it = NULL;
    else
        Error("Glitch in Character::GetInv!");
    itH = it ? it->myHandle : 0;

    return it2;
}

/* inc-h5aql: where Exchange puts a weapon away: a belt slot first, then a
   shoulder, by Item::allowedSlot. occ is the slot table to judge against. */
static int8 StowSlotFor(Character *c, Item *it, hObj *occ) {
    static const int8 order[] = { SL_BELT1, SL_BELT2, SL_BELT3, SL_BELT4,
                                  SL_BELT5, SL_LSHOULDER, SL_RSHOULDER };
    for (size_t i = 0; i != sizeof(order) / sizeof(order[0]); i++)
        if (!occ[order[i]] && it->allowedSlot(order[i], c))
            return order[i];
    return -1;
}

/* inc-h5aql: the four sets in the fixed order R, X, M, S (WSET_*). */
void Character::WeaponSetRefs(hObj **mainp, hObj **offp)
  {
    mainp[WSET_R] = &defRanged; mainp[WSET_X] = &defReach;
    mainp[WSET_M] = &defMelee;  mainp[WSET_S] = &defShort;
    offp[WSET_R] = NULL;        offp[WSET_X] = &defReachOff;
    offp[WSET_M] = &defOffhand; offp[WSET_S] = &defShortOff;
  }

/* Clears stale handles; fills configured[] and cur (the set whose main item
   is in SL_WEAPON, or -1); returns how many sets are configured. A martial
   artist or unarmed striker with no melee weapon set has bare hands as the
   M main item, and that set counts. */
int Character::WeaponSets(bool *configured, int &cur)
  {
    hObj *setMain[WSET_COUNT], *setOff[WSET_COUNT];
    int k, ns = 0;
    bool bareM;
    WeaponSetRefs(setMain, setOff);
    for (k = 0; k != WSET_COUNT; k++)
      if (!theRegistry->Exists(*setMain[k])) *setMain[k] = 0;
    for (k = 0; k != WSET_COUNT; k++)
      if (setOff[k] && !theRegistry->Exists(*setOff[k])) *setOff[k] = 0;
    if (!theRegistry->Exists(defAmmo))    defAmmo = 0;
    /* Bare hands count as the M set only when another set (R, X or S) exists. */
    bareM = !defMelee && (HasFeat(FT_MARTIAL_MASTERY) || HasAbility(CA_UNARMED_STRIKE)) &&
            (*setMain[WSET_R] || *setMain[WSET_X] || *setMain[WSET_S]);
    cur = -1;
    for (k = 0; k != WSET_COUNT; k++) {
      configured[k] = *setMain[k] != 0 || (k == WSET_M && bareM);
      if (configured[k]) ns++;
      if (configured[k] && Inv[SL_WEAPON] == *setMain[k]) cur = k;
      }
    return ns;
  }

/* A set is usable when its main item (and off-hand item) sit in an
   equipment slot. */
bool Character::WeaponSetUsable(int k)
  {
    hObj *setMain[WSET_COUNT], *setOff[WSET_COUNT];
    int8 si;
    bool ok = false;
    WeaponSetRefs(setMain, setOff);
    if (!*setMain[k]) ok = true;
    else for (si = 0; si != SL_LAST; si++)
      if (Inv[si] == *setMain[k]) { ok = true; break; }
    if (ok && setOff[k] && *setOff[k]) {
      ok = false;
      for (si = 0; si != SL_LAST; si++)
        if (Inv[si] == *setOff[k]) { ok = true; break; }
      }
    return ok;
  }

/* True (after the message) when a cursed weapon or shield cannot be let go. */
bool Character::CursedGrip()
  {
    if (Inv[SL_WEAPON] && oItem(Inv[SL_WEAPON])->isCursed())
      {
        IPrint("You try to change weapons, but find that you cannot "
               "release your grip on the <Obj>!", oItem(Inv[SL_WEAPON]));
        oItem(Inv[SL_WEAPON])->MakeKnown(KN_CURSE);
        return true;
      }
    if (Inv[SL_READY] && oItem(Inv[SL_READY])->isCursed())
      {
        IPrint("You try to change weapons, but find that you cannot "
               "release your grip on the <Obj>!", oItem(Inv[SL_READY]));
        oItem(Inv[SL_READY])->MakeKnown(KN_CURSE);
        return true;
      }
    return false;
  }

/* Wield set `pick` (a WSET_* index). The `-` key calls it after it has picked
   a set; the C menu calls it for the set the player chose. It has no range
   test and no grapple test. */
void Character::ChangeToSet(int pick)
  {
    Item *new1, *new2, *old1, *old2;
    int8 si, sl1, sl2;
    hObj *setMain[WSET_COUNT], *setOff[WSET_COUNT];
    bool configured[WSET_COUNT];
    int cur, k;

    new1 = new2 = old1 = old2 = NULL; sl1 = sl2 = 0;
    isExchange = true;
    WeaponSetRefs(setMain, setOff);
    WeaponSets(configured, cur);
    if (pick < 0 || pick >= WSET_COUNT || !configured[pick] || pick == cur)
      goto XAbortNoItem;
    if (CursedGrip())
      /* upstream: Exchange returned with isExchange still true (cursed
         grip, death mid-swap), so later Wield calls skipped their
         two-handed prompt. Plain control flow, no platform dependence,
         so Win32 misbehaves the same. Traced; inc-h5aql; not sent. */
      goto XAbortNoItem;
    if (!WeaponSetUsable(pick))
      { IPrint("That set's weapon is not in your hand, shoulder or belt slots.");
        goto XAbortNoItem; }

    new1 = oItem(*setMain[pick]);
    new2 = setOff[pick] ? oItem(*setOff[pick]) : NULL;
    for (si = 0; si != SL_LAST; si++) {
      if (Inv[si] == *setMain[pick]) sl1 = si;
      if (new2 && Inv[si] == *setOff[pick]) sl2 = si;
      }
    old1 = InSlot(SL_WEAPON);
    if (Inv[SL_READY] && ((new1 && NeedsBothHands(new1)) || new2))
      old2 = InSlot(SL_READY);
    else
      old2 = 0;
    if (old2 == old1) old2 = NULL;

    /* Before anything moves, check that each weapon put away has a slot. */
    {
      hObj occ[NUM_SLOTS];
      memcpy(occ, Inv, sizeof(occ));
      if (new1) occ[sl1] = 0;
      if (new2) occ[sl2] = 0;
      Item *away[2] = { old1, old2 };
      for (k = 0; k != 2; k++)
        if (away[k]) {
          if ((si = StowSlotFor(this, away[k], occ)) < 0) {
            IPrint("You have nowhere to put away the <Obj>.", away[k]);
            goto XAbortNoItem;
          }
          occ[si] = away[k]->myHandle;
        }
    }

    /* upstream: sheathing a weapon provokes an attack of opportunity (SRD
       3.5) and drawing one does not; no wield, take-off or Exchange path
       called ProvokeAoO. Plain game logic, so Win32 misbehaves the same.
       Observed (tools/check_weapon_sets.sh AC8); inc-h5aql; not sent.
       Faster Than The Eye provokes none. */
    if (!HasFeat(FT_FASTER_THAN_THE_EYE) &&
        ((old1 && (old1->isType(T_WEAPON) || old1->isType(T_BOW))) ||
         (old2 && (old2->isType(T_WEAPON) || old2->isType(T_BOW))))) {
      ProvokeAoO();
      if (isDead())
        { isExchange = false; return; }
      }

    ASSERT(!Inv[SL_INAIR]);
    /* Take the new weapons out of their current slots. */
    if (new1) {
      if (!Swap(sl1))
        goto XAbort;
      if (Inv[SL_INAIR] != new1->myHandle)
        Error("Weapon Exchange wierdness!");
      Inv[SL_INAIR] = 0;
      }
    if (new2) {
      if (!Swap(sl2))
        goto XAbort;
      if (Inv[SL_INAIR] != new2->myHandle)
        Error("Weapon Exchange wierdness!");
      Inv[SL_INAIR] = 0;
      }

    /* Find some place to put the first old weapon */
    if (old1) {

      if ((si = StowSlotFor(this,old1,Inv)) >= 0)
        ;
      else {
        IPrint("You have no slot open to hold your <Obj>.",old1);
        goto XAbort;
        }
      if (!Swap(SL_WEAPON))
        goto XAbort;
      if (!Swap(si))
        { Swap(SL_WEAPON);
          goto XAbort; }
      }

    // ww: problem with holding a small weapon (like a rapier) in both
    // hands ...
    if (old2 == old1) old2 = NULL;

    /* Find some place to put the second old weapon */
    if (old2) {
      if ((si = StowSlotFor(this,old2,Inv)) >= 0)
        ;
      else {
        IPrint("You have no slot open to hold your <Obj>!",old2);
        goto XAbort;
        }

      if (!Swap(SL_READY))
        goto XAbort;
      if (!Swap(si))
        { Swap(SL_READY);
          goto XAbort; }
      }

    /* Wield the offhand item, if any */
    if (new2) {
      if (Inv[SL_INAIR] || Inv[SL_READY] || Inv[SL_WEAPON])
        Error("Weapon Exchange wierdness");
      Inv[SL_INAIR] = new2->myHandle;
      if (!Swap(SL_READY))
        goto Abort;
      if (isDead())
        { isExchange = false; return; }
      Inv[SL_WEAPON] = 0;
      if ((Inv[SL_READY] != new2->myHandle) || Inv[SL_INAIR])
        Error("Weapon Exchange wierdness");
      }

    /* Wield the primary weapon */
    if (new1) {
      if (Inv[SL_INAIR] || Inv[SL_WEAPON])
        Error("Weapon Exchange wierdness");
      Inv[SL_INAIR] = new1->myHandle;
      if (!Swap(SL_WEAPON))
        { Inv[SL_INAIR] = 0; goto Abort; }
      if (isDead())
        { isExchange = false; return; }
      if ((Inv[SL_WEAPON] != new1->myHandle) || Inv[SL_INAIR])
        Error("Weapon Exchange wierdness");
      }

    if (new1 && new2)
      IPrint("You are now wielding an <Obj> and an <Obj>.",new1,new2);
    else if (new1)
      IPrint("You are now wielding an <Obj>.",new1);
    else if (new2)
      IPrint("You are now fighting unarmed, with an <Obj> in your off hand.",new2);
    else
      IPrint("You are now fighting unarmed.");

    Timeout += 3000 / (100 + 10 * Mod(A_DEX));
    if (HasFeat(FT_QUICK_DRAW))
      Timeout /= 4;
      
    isExchange = false;
    if (isPlayer())
      thisp->MyTerm->ShowTraits();
    return;

Abort:
    Timeout += 3000 / (100 + 10 * Mod(A_DEX));
    if (HasFeat(FT_QUICK_DRAW))
      Timeout /= 4;
      
XAbortNoItem:
    /* upstream: the fumble message MUST appear only when an item is actually
       dropped. The early paths (no default weapons, a default not accessible,
       none selected) arrive before old1/old2/new1/new2 are set and drop
       nothing; XAbort below still prints it wherever something can drop.
       Tier Observed; inc-3ax; not sent. */
    isExchange = false;
    return;

XAbort:
    /* Put everything back where it was by the brute force method. */
    IPrint("You fumble the items you were trying to exchange, dropping them!");
    if (old1)
      old1->PlaceAt(m,x,y);
    if (old2)
      old2->PlaceAt(m,x,y);
    if (new1)
      new1->PlaceAt(m,x,y);
    if (new2)
      new2->PlaceAt(m,x,y);
    isExchange = false;
    return;
}

/* The `-` key: pick the next set by the rules of the weapon-sets spec
   section 3, then change to it. */
void Character::Exchange()
  {
    hObj *setMain[WSET_COUNT], *setOff[WSET_COUNT];
    int cur = -1, pick = -1, k, n, ns;
    bool configured[WSET_COUNT], usable[WSET_COUNT];
    Creature *target = NULL, *c;
    bool held = false;
    const char *why = NULL;

    WeaponSetRefs(setMain, setOff);
    isExchange = true;
    ns = WeaponSets(configured, cur);

    if (!ns)
      { IPrint("You have no weapon sets. Set them up in the Inventory Manager, "
               "and type '?' there for help.");
        goto XAbortNoItem; }

    if (CursedGrip())
      goto XAbortNoItem;

    for (k = 0; k != WSET_COUNT; k++)
      usable[k] = configured[k] && k != cur && WeaponSetUsable(k);

    /* Rules 3 and 4 of the spec: a hold, or an aware enemy in melee range,
       limits the sets. */
    held = HasStati(GRABBED) || HasStati(GRAPPLED) ||
           HasStati(GRAPPLING) || HasStati(ENGULFED);
    if (!held && m) {
      /* Melee range is the reach distance the engine uses for a player. */
      int extra = (*setMain[WSET_X] || (StateFlags & MS_HAS_REACH)) ? 1 : 0;
      int best = 99;
      MapIterate(m,c,n)
        if (c->isCreature() && c != this && isBeside(c,extra)) {
          /* What the look command shows: a creature the player perceives
             and the game labels hostile (Creature::Name). */
          if (!Perceives(c) || !c->isHostileTo(this)) continue;
          int d = max(abs(x - c->x), abs(y - c->y));
          if (d < best) { best = d; target = c; }
          }
      }

    for (n = 1; n <= WSET_COUNT; n++) {
      k = (cur < 0 ? WSET_R - 1 + n : cur + n) % WSET_COUNT;
      if (k == cur || !configured[k]) continue;
      if (!usable[k]) { why = "isn't easily accessible right now."; continue; }
      if (held) {
        Item *mi = oItem(*setMain[k]);
        if (mi && (mi->isType(T_BOW) ? FireHoldRefusal(mi) : HoldRefusesMelee(mi)))
          continue;
        }
      else if (target && !CanStrikeWith(oItem(*setMain[k]), target))
        continue;
      pick = k;
      break;
      }

    if (pick < 0) {
      if (held)
        IPrint(HasStati(ENGULFED)
          ? "None of your other weapon sets can be used while you are engulfed."
          : "None of your other weapon sets can be used while you are grappled.");
      else if (target)
        IPrint("None of your other weapon sets can reach the <Obj>.", target);
      else if (why)
        IPrint("That set's weapon is not in your hand, shoulder or belt slots.");
      else
        IPrint("You have no other weapon set to change to.");
      goto XAbortNoItem;
      }

    ChangeToSet(pick);
    return;

XAbortNoItem:
    isExchange = false;
    return;
}


/*****************************************************************************\
*                             CONTAINER INVENTORY                            *
\*****************************************************************************/

void Creature::AccessTime(Item *it)
  {
    Thing *t; int16 n;
    t = it; n = 0;
    do {
      t = ((Item*)t)->GetParent();
      if (!t || !t->isItem())
        break;
      if (t->isType(T_CONTAIN))
        n += TITEM(((Item*)t)->iID)->u.c.Timeout;
      }
    while(1);
    if (HasFeat(FT_FASTER_THAN_THE_EYE))
      Timeout += n / 4;
    else
      Timeout += n;
  }


EvReturn Container::Event(EventInfo &e)
  {
    if (e.EItem != this)
      return NOTHING;
    switch(e.Event)
      {
        case EV_INSERT:   return Insert(e,false);
        case EV_TAKEOUT:  return TakeOut(e);
        default: return NOTHING;
      }
  }

Item* Container::operator[](int16 i)
  {
    hObj ho = Contents;
    while(ho && i)
      {
        i--;
        ho = oThing(ho)->Next;
      }
    return oItem(ho);
  }

void Container::Unlist(Item *it)
  {
    Item *c;
    if (Contents == it->myHandle)
      {
        Contents = it->Next;
        return;
      }
    c = oItem(Contents);
    if (!c)
      {
        Error("Miscall of Container::Unlist()!");
        return;
      }
    while(c->Next)
      {
        if (c->Next == it->myHandle)
          {
            c->Next = oThing(c->Next)->Next;
            return;
          }
        c = oItem(c->Next);
      }
    Error("Miscall of Container::Unlist()!");
  }
    
EvReturn Container::PickLock(EventInfo &e)
{
  if (!(HasStati(LOCKED)))
    return NOTHING;
  if (e.EActor->HasMFlag(M_NOHANDS)) { 
    e.EActor->IPrint("But you have no hands."); return ABORT; 
  } else if (e.EActor->onPlane() != PHASE_MATERIAL) { 
    e.EActor->IPrint("Your hands pass through the <Obj>.",this); 
    return ABORT; 
  } 
  /* inc-h22n: a repeating pick was already approved; do not ask again. An
     untrained player is refused before the prompt and stops. */
  /* inc-1xr3: one base DC for the prompt and the attempt. */
  int16 lockDC = 25 + 2 * m->Depth;
  if (!e.EActor->HasStati(ACTING, EV_PICKLOCK)) {
    if (!CanPickLock(e.EActor))
      return ABORT;
    String lockPrompt = XPrint("Pick the <Obj>'s lock?",this);
    if (e.EActor->isPlayer())
      lockPrompt = Format("%s (Lockpicking %d~)",
          (const char*)lockPrompt,
          e.EActor->SkillCheckChance(SK_LOCKPICKING, PickLockDC(e.EActor, lockDC)));
    if (!((e.EActor->isPlayer() &&
            ((Player *)e.EActor)->Opt(OPT_AUTOOPEN)) ||
          e.EActor->yn(lockPrompt,true)))
      return ABORT;
  }
  /* inc-h22n: the attempt (DC, wizard lock, roll, messages, XP, repeat) is
     shared with doors; the chest keeps its own unlock step and, on failure,
     stops. DC is 25 + 2*depth, +10 if wizard-locked by another. */
  if (PickLockAttempt(e.EActor, lockDC, EV_PICKLOCK)) {
    RemoveStati(LOCKED); 
    return NOTHING; 
  }
  return ABORT; 
}

/* The normal-limit tests that govern a container in play: weight, item count,
   size and content type, each doubled by Faster-Than-The-Eye where Insert
   doubles it. Returns which test the item fails, or FITS. The caller supplies
   packrat so this and KitToPack's spare-weapon placement read one rule. */
int Container::FitsNormal(Item *it, bool packrat)
{
  TItem *ti = TITEM(iID);
  int32 w = Weight();

  /* Creation seats items in the pack before arranging them; when the item is
     already a child, Weight() counts it, so subtract it to ask whether the
     pack could hold it. Insert always calls with an unparented item. */
  if (it->GetParent() == (Thing*)this)
    w -= it->Weight();

  if (ti->u.c.WeightLim)
    if (w + it->Weight() >
        (ti->u.c.WeightLim * (packrat ? 2 : 1)))
      return FITS_WEIGHT;

  int cap = ti->u.c.Capacity * (packrat ? 2 : 1);
  if (cap)
    if ((*this)[cap])
      return FITS_COUNT;

  if (it->Size() > ti->u.c.MaxSize + packrat)
    return FITS_SIZE;

  if (ti->u.c.CType && !it->isType(ti->u.c.CType))
    return FITS_TYPE;

  return FITS;
}

EvReturn Container::Insert(EventInfo &e, bool force)
{
  String s; Item *it; TItem *ti = TITEM(iID);

  if (!force && e.EActor->HasMFlag(M_NOHANDS))
  {
    e.EActor->IPrint("You need to have hands to do that.");
    return ABORT;
  }
  
  if (e.EActor->HasStati(RAGING))
    {
      e.EActor->IPrint("You can't do that while raging.");
      return ABORT;
    }

  if (e.EItem == e.EItem2) 
    {
      e.EActor->IPrint("You are not authorized to fold spacetime.");
      return ABORT;
    }

  if (!force) { 
    if (((e.EItem2->Material() == MAT_SILVER || e.EItem2->isBlessed()) || 
        (e.EItem->Material() == MAT_SILVER || e.EItem->isBlessed())) && 
        (e.EActor->isMType(MA_DEMON) || e.EActor->isMType(MA_LYCANTHROPE) ||
         e.EActor->isMType(MA_DEVIL) || e.EActor->isMType(MA_UNDEAD))) {
      if (e.EActor->isCharacter()) {
        e.EItem2->MakeKnown(KN_BLESS);
        e.EItem->MakeKnown(KN_BLESS);
      }
      e.EActor->IPrint("You cannot manipulate silver or blessed items.");
      return ABORT; 
    } 
    if(e.EActor->onPlane() != PHASE_MATERIAL) {
      if (!e.EItem2->isGhostTouch() || !e.EItem->isGhostTouch()) {
        e.EActor->IPrint("You cannot manipulate material items.");
        return ABORT; 
      } 
    } 
  }

  if (!force && (HasStati(LOCKED))) {
    e.EActor->IPrint("The <obj> is locked.",this);
    if (PickLock(e) == ABORT) return ABORT; 
  }

  bool packrat = e.EActor && e.EActor->HasFeat(FT_FASTER_THAN_THE_EYE); 

  if (force || (Owner() && Owner()->x == -1))
    ; // when we are creating a character for the first time, always 
  // put anything in the backpack ... because there isn't really
  // anywhere to drop it if we fail! 
  else { 
    /* Check Capacity, Weight, etc. The tests live in FitsNormal so creation's
       spare-weapon placement reads the same rule (inc-zzwm). */
    switch (FitsNormal(e.EItem2, packrat))
    {
    case FITS_WEIGHT:
      e.EActor->IPrint("The <Obj> can't hold that much weight.",e.EItem);
      return ABORT;
    case FITS_COUNT:
      {
        int cap = ti->u.c.Capacity * (packrat ? 2 : 1);
        e.EActor->IPrint("The <Obj> can only hold <Num> item<Str>.",
            e.EItem,cap,cap == 1 ? "" : "s"); 
      }
      return ABORT;
    case FITS_SIZE:
      e.EActor->IPrint("The <Obj> is too large to fit in the <Obj2>.",
          e.EItem2, e.EItem);
      return ABORT;
    case FITS_TYPE:
      s = Lookup(ITypeNames, ti->u.c.CType);
      s = s.Lower();
      e.EActor->IPrint("The <Obj> can only hold <Str>.",
          e.EItem, (const char*)Lower(Pluralize(s)));
      return ABORT;
    }
  }

  e.EItem2->Remove(false);

  if (!Contents)
    Contents = e.EItem2->myHandle;
  else {
    it = oItem(Contents);
    if (it->TryStack(e.EItem2))
      goto Done;
    while(it->Next) {
      if (it->TryStack(e.EItem2))
        goto Done;
      it = oItem(it->Next);
    }
    if (it->TryStack(e.EItem2))
      goto Done;
    it->Next = e.EItem2->myHandle;
  }
  e.EItem2->Next   = 0;
  e.EItem2->Parent = myHandle;

Done:
  if (e.EActor && !packrat)
    e.EActor->Timeout += ti->u.c.Timeout;
  Sort(NULL);

  return DONE;
}    

bool Container::XInsert(Item *it)
  {
    Thing *t; TItem *ti = TITEM(iID);

    if (ti->u.c.WeightLim)
      if ((Weight() + it->Weight() - ti->Weight) > ti->u.c.WeightLim)
        return false;

    if (ti->u.c.Capacity)
      if ((*this)[ti->u.c.Capacity])
        return false;
        
    if (it->Size() > ti->u.c.MaxSize)
      return false;

    if (ti->u.c.CType && !it->isType(ti->u.c.CType))
      return false;
         
    it->Remove(false);
    
    Item *it2;
    for (it2=oItem(Contents);it2;it2=oItem(it2->Next))
      if (it2->TryStack(it))
        goto Done;
    
    if (!Contents)
      Contents = it->myHandle;
    else {
      t = oThing(Contents);
      while(t->Next)
        t = oThing(t->Next);
      t->Next = it->myHandle;
      }
    it->Next   = 0;
    it->Parent = myHandle;

    Done:

    Sort(NULL);
    return true;
  }    


EvReturn Container::TakeOut(EventInfo &e)
  {
    /* Needed as an event to allow a container (i.e., a bag
       of tricks) to _prevent_ you from removing something. */

    if (e.EActor->HasMFlag(M_NOHANDS))
      {
        e.EActor->IPrint("You need to have hands to do that.");
        return ABORT;
      }

    if (e.EActor->HasStati(RAGING))
      {
        e.EActor->IPrint("You can't do that while raging.");
        return ABORT;
      }


    if (HasStati(LOCKED)) {
      e.EActor->IPrint("The <obj> is locked.",this);
      if (PickLock(e) == ABORT) return ABORT; 
      }

    e.EItem2->Remove(false);
    DPrint(e,NULL,"An <EActor> takes an <EItem2> out of an an <EItem>.");
    if (!e.EActor->HasFeat(FT_FASTER_THAN_THE_EYE)) {
      if (TITEM(iID)->u.c.Timeout > 0) {
         
        e.EActor->ProvokeAoO(); // WW: SRD Combat I
        if (e.EActor->isDead()) return ABORT; 
      }
    }
    e.EActor->Timeout += FE(TITEM(iID)->u.c.Timeout);
    /* Set the item's new owner, with the assumption that the item is moving
     * from the container to the actor's inventory. */
    e.EItem2->SetOwner(e.EActor->myHandle);
    if (e.EActor->isPlayer())
      e.EPActor->LegendIdent(e.EItem2);
    Sort(NULL);
    return DONE;
  }

/* ww: if you think about it, upending a backpack and dumping everything
 * onto the ground takes about as much time as fishing for any particular
 * object */
EvReturn Container::DumpOutContents(EventInfo &e)
  {
    /* Needed as an event to allow a container (i.e., a bag
       of tricks) to _prevent_ you from removing something. */

    if (e.EActor->HasMFlag(M_NOHANDS))
      {
        e.EActor->IPrint("You need to have hands to do that.");
        return ABORT;
      }

    if (e.EActor->HasStati(RAGING))
      {
        e.EActor->IPrint("You can't do that while raging.");
        return ABORT;
      }

    if (HasStati(LOCKED)) {
      e.EActor->IPrint("The <obj> is locked.",this);
      if (PickLock(e) == ABORT) return ABORT; 
    }

    hObj h = Contents;

    DPrint(e,NULL,"An <EActor> dumps out an <EItem>."); 
    if (h && !e.EActor->HasFeat(FT_FASTER_THAN_THE_EYE))  {
      e.EActor->ProvokeAoO();
      if (e.EActor->isDead()) return ABORT; 
      }
    e.EActor->Timeout += FE(TITEM(iID)->u.c.Timeout*2);

    int count = 0; 
    while (h) {
      Item *it = oItem(h);
      if (e.EActor->isPlayer())
        e.EPActor->LegendIdent(it);
      it->Remove(false);
      it->PlaceAt(e.EPActor->m,e.EPActor->x,e.EPActor->y);
      count++;
      h = Contents; 
    } 
    return DONE;
  }

/* ww: similarly, pouring stuff from one backpack into a chest is
 * not all the time-consuming */ 
EvReturn Container::PourInContents(EventInfo &e)
  {
    /* Needed as an event to allow a container (i.e., a bag
       of tricks) to _prevent_ you from removing something. */

    if (e.EActor->HasMFlag(M_NOHANDS))
      {
        e.EActor->IPrint("You need to have hands to do that.");
        return ABORT;
      }

    if (e.EActor->HasStati(RAGING))
      {
        e.EActor->IPrint("You can't do that while raging.");
        return ABORT;
      }

    if (HasStati(LOCKED)) {
      e.EActor->IPrint("The <obj> is locked.",this);
      if (PickLock(e) == ABORT) return ABORT; 
    }

    if ((Material() == MAT_SILVER || isBlessed()) && 
        (e.EActor->isMType(MA_DEMON) || e.EActor->isMType(MA_LYCANTHROPE) ||
         e.EActor->isMType(MA_DEVIL) || e.EActor->isMType(MA_UNDEAD))) {
      if (e.EActor->isCharacter())
        MakeKnown(KN_BLESS);
      e.EActor->IPrint("You cannot dump items into a silver or blessed container.");
      return ABORT; 
    } 
    if(e.EActor->onPlane() != PHASE_MATERIAL) {
      if (!isGhostTouch()) {
        e.EActor->IPrint("You cannot dump items into a material container.");
        return ABORT; 
      } 
    } 

    Thing * it = e.EItem2; 
    int count = 0; 
    int16 origTimeout = e.EPActor->Timeout; 
    EvReturn ret; 

    while (it) { 
      Item * it2 = (Item *)oThing(it->Next); 
      if (it->isItem() && it != this) {
        Item * i = (Item *)it; 
        if (e.EActor->isPlayer())
          e.EPActor->LegendIdent(i);

    if ((i->Material() == MAT_SILVER || i->isBlessed()) && 
        (e.EActor->isMType(MA_DEMON) || e.EActor->isMType(MA_LYCANTHROPE) ||
         e.EActor->isMType(MA_DEVIL) || e.EActor->isMType(MA_UNDEAD))) 
      continue; 
     
    if(e.EActor->onPlane() != PHASE_MATERIAL) 
      if (!i->isGhostTouch()) 
        continue;

        EventInfo e2 = e;
        e2.EItem2 = i; 
        ret = Insert(e2,false); 
        if (ret != ABORT) count++; 
      } 
      it = it2; 
    } 

    if (count) 
      e.EActor->Timeout = origTimeout + FE(TITEM(iID)->u.c.Timeout);

    return DONE; 
  }

int32 Container::Weight(bool psych_might)
  {
    int32 j; hObj h;
    j = 0;
    h = Contents;
    while (h) {
      j += oItem(h)->Weight(psych_might);
      h = oItem(h)->Next;
      }
    j -= ((TITEM(iID)->u.c.WeightMod * j) / 100);
    j += TITEM(iID)->Weight;
    return j;
  }

static int ContainerItemSort(const void *a, const void *b)
{
  hObj aa = *(hObj *)a,
       bb = *(hObj *)b;
  Item *l = oItem(aa),
       *r = oItem(bb);
  int it_l = TITEM(l->iID)->IType,
      it_r = TITEM(r->iID)->IType;
  PurgeStrings();
  if (it_l == it_r) 
          return (strcmp((const char*)l->Name(NA_LONG|NA_SINGLE),
                                  (const char*)r->Name(NA_LONG|NA_SINGLE)));
  else
          return it_l - it_r; 
}

void Container::Sort(int comparison(const void *,const void *))
{
   hObj h;
   hObj CArray[1024];
   int max = 0;

   h = Contents;

   while (h) {
           if (max == 1024) return; // cannot sort, too many, hack 
           CArray[max++] = h;
           h = oItem(h)->Next;
   }
   CArray[max] = 0;

   if (comparison == NULL) 
           qsort(CArray,max,sizeof(CArray[0]),ContainerItemSort);
   else
           qsort(CArray,max,sizeof(CArray[0]),comparison);


   for (int i=0;i<max;i++) {
     oItem(CArray[i])->Next = (CArray[i+1]);
   }

   Contents = CArray[0]; 

   return;
}

Thing** Creature::GetEnumeratedInv() {
    size_t thing_count = 100;
    Thing **list = (Thing**)malloc(sizeof(Thing*) * thing_count);
    Thing *thing;
    int32 cnt = 0;

    if (thing = this->FirstInv())
        do {
            list[cnt++] = thing;
            if (cnt == thing_count) {
                thing_count *= 2;
                list = (Thing**)realloc(list, sizeof(Thing*) * thing_count);
            }
        } while (thing = this->NextInv());
    list[cnt] = NULL;

    return list;
}

Item* Creature::RandInv()
  {
    Item *it; 
    int16 i = 0, j = 0;
    for(it=FirstInv();it;it=NextInv())
      i++;
    if (!i)
      return NULL;
    i = random(i);
    for(it=FirstInv();it;it=NextInv())
      if (j++ == i)
        break;
    return it;
  }
  
Item* Creature::RandGoodInv(int32 minval)
  {
    Item *it; 
    int16 i = 0, j = 0;
    for(it=FirstInv();it;it=NextInv())
      if (it->getShopCost(NULL,NULL) >= minval &&
           !it->isType(T_POTION) && !it->isType(T_SCROLL))
        i++;
    if (!i)
      return NULL;
    i = random(i);
    for(it=FirstInv();it;it=NextInv())
      if (it->getShopCost(NULL,NULL) >= minval &&
           !it->isType(T_POTION) && !it->isType(T_SCROLL))
        if (j++ == i)
          break;
    return it;
  }

/* inc-a7jq: the loot claim. LootClaimant walks the killer's leader chain
   (at most 4 steps, stopping at NULL or a repeat) looking for the player who
   owns the claim on a kill's drops. */
Player *LootClaimant(Creature *killer)
  {
    int16 i;
    Creature *c = killer;
    if (!c)
      return NULL;
    for (i = 0; i < 4 && c; i++)
      {
        if (c->isPlayer())
          return (Player*)c;
        {
          Creature *nxt = c->getLeader();
          if (!nxt || nxt == c)
            break;
          c = nxt;
        }
      }
    return NULL;
  }

/* inc-a7jq: the loot claim. LootRoomHolds is true when (px,py) lies in the
   same room as the drop (dx,dy): a corridor is never a room, and otherwise an
   8-connected flood over squares sharing the drop square's Region index.
   ponytail: the fill stops at 1500 squares, so a single region larger than
   that counts as no room and only the view test applies; the upgrade path is
   a per-room id stored at level generation. */
bool LootRoomHolds(Map *m, int16 dx, int16 dy, int16 px, int16 py)
  {
    const int16 FILL_CAP = 1500;
    int16 sx, sy, nx, ny, k;
    uint8 reg;
    int16 i;
    std::vector<int16> fx, fy;
    std::vector<bool> seen;

    if (!m || !m->InBounds(dx,dy) || !m->InBounds(px,py))
      return false;
    if (TREG(m->RegionAt(dx,dy))->HasFlag(RF_CORRIDOR))
      return false;

    if (dx == px && dy == py)
      return true;

    reg = (uint8)m->At(dx,dy).Region;
    seen.assign((size_t)m->SizeX() * m->SizeY(), false);
    fx.push_back(dx);
    fy.push_back(dy);
    seen[(size_t)dy * m->SizeX() + dx] = true;

    for (i = 0; i < (int16)fx.size(); i++)
      {
        if ((int16)fx.size() > FILL_CAP)
          return false;
        sx = fx[i];
        sy = fy[i];
        for (k = 0; k < 8; k++)
          {
            static const int8 ox[8] = { -1, 0, 1, -1, 1, -1, 0, 1 };
            static const int8 oy[8] = { -1, -1, -1, 0, 0, 1, 1, 1 };
            nx = sx + ox[k];
            ny = sy + oy[k];
            if (!m->InBounds(nx,ny))
              continue;
            if ((uint8)m->At(nx,ny).Region != reg)
              continue;
            if (seen[(size_t)ny * m->SizeX() + nx])
              continue;
            if (nx == px && ny == py)
              return true;
            seen[(size_t)ny * m->SizeX() + nx] = true;
            fx.push_back(nx);
            fy.push_back(ny);
          }
      }
    return false;
  }

/* inc-a7jq: the loot claim. LootClaimLive is true while a claimed item's
   claimant is a player on the same map, the item lies on the map floor, and
   the player either sees the square or shares the drop's room. A claim that
   fails this ends for good: both the item's LOOT_CLAIM and the player's
   matching LOOT_CLAIMS are removed. */
bool LootClaimLive(Item *it)
  {
    Status *claim = NULL;
    Player *p;
    bool live = false;

    if (!it || !it->isItem())
      return false;

    StatiIterNature(it, LOOT_CLAIM)
      claim = S;
      break;
    StatiIterEnd(it)

    if (!claim || !claim->h)
      return false;

    {
      Object *o = theRegistry->GetQuiet((hObj)claim->h);
      p = (o && o->isPlayer()) ? (Player*)o : NULL;
    }

    if (p && p->m == it->m && it->m &&
        !it->Owner() &&
        ((it->m->At(it->x,it->y).Visibility & VI_VISIBLE) ||
         LootRoomHolds(it->m, it->x, it->y, p->x, p->y)))
      live = true;

    if (!live)
      {
        it->RemoveStati(LOOT_CLAIM);
        if (p)
          p->RemoveStati(LOOT_CLAIMS, -1, -1, -1, it);
      }
    return live;
  }

/* inc-a7jq: the loot claim. LootClaimTaken ends the claim on an item that has
   just become a creature's, so a later viewer sees no live claim; a taker who
   is not the claimant is marked LOOT_THIEF with the item it took. */
void LootClaimTaken(Item *it, Creature *taker)
  {
    Player *p = NULL;

    if (!it || !it->isItem() || !it->HasStati(LOOT_CLAIM))
      return;

    {
      Thing *o = it->GetStatiObj(LOOT_CLAIM);
      p = (o && o->isPlayer()) ? (Player*)o : NULL;
    }
    it->RemoveStati(LOOT_CLAIM);
    if (p)
      p->RemoveStati(LOOT_CLAIMS, -1, -1, -1, it);

    if (p && taker && taker != p)
      taker->GainPermStati(LOOT_THIEF, it, SS_MISC);
  }

/* inc-a7jq: the loot claim. LootIsThiefOf is true when actor is the player and
   victim still carries an item it took under a claim. A LOOT_THIEF whose item
   no longer resolves or is no longer carried by victim is dropped. */
bool LootIsThiefOf(Creature *victim, Creature *actor)
  {
    std::vector<hObj> dead;
    bool thief = false;

    if (!victim || !actor || !actor->isPlayer())
      return false;

    StatiIterNature(victim, LOOT_THIEF)
      Object *o = theRegistry->GetQuiet((hObj)S->h);
      if (!o || !o->isItem())
        dead.push_back((hObj)S->h);
      else if (((Item*)o)->Owner() == victim)
        thief = true;
      else
        dead.push_back((hObj)S->h);
    StatiIterEnd(victim)

    for (size_t d = 0; d != dead.size(); d++)
      StatiIterNature(victim, LOOT_THIEF)
        if (S->h == dead[d])
          StatiIter_RemoveCurrent(victim);
      StatiIterEnd(victim)

    return thief;
  }


/* inc-3hklb: the items a creature exposes to fire. Snapshot them first: a pack
   that burns up spills its contents and changes the inventory. A slot counts
   when the creature's body has it (the AD_RUST loop's test, src/Fight.cpp). */
void Creature::BurnExposed(EventInfo &src, int16 dmg, int8 which)
{
  hObj snap[SL_LAST]; int n = 0, s;
  Item *it;
  if (dmg <= 0)
    return;
  for (it = FirstInv(); it; it = NextInv()) {
    if (it->GetParent() != this)
      continue;
    for (s = 1; s < SL_LAST; s++) {
      if (it != EInSlot(s) || !TMON(mID)->HasSlot(s))
        continue;
      if (which == BURN_WEAPON && s != SL_WEAPON)
        continue;
      if (which == BURN_BOOTS && s != SL_BOOTS)
        continue;
      if (n < SL_LAST)
        snap[n++] = it->myHandle;
      break;
    }
  }
  for (s = 0; s < n; s++) {
    if (!isValidHandle(snap[s]))
      continue;
    it = oItem(snap[s]);
    if (it->Flags & F_DELETE)
      continue;
    DAMAGE(src.EActor, it, AD_FIRE, dmg, NULL, xe.ownerResistApplied = true);
  }
}
