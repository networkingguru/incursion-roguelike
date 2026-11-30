/* MAGIC.CPP -- See the Incursion LICENSE file for copyright information.

     This file implements the core system for handling magical effects
   in Incursion; the specific precoded effect archetypes are handled
   in Effects.Cpp. All code general to all effects goes here, as does
   code for areas of effect and specific magical actions (casting spells,
   blasting wands, reading scrolls, etc.

     void Player::ToggleMM(uint32 mm,int16 sp)
     String TEffect::Power(int8 Mod)
     EffectValues* TEffect::Vals(int8 num)

     bool Magic::isTarget(EventInfo &e, Thing *t)
     void Magic::CalcEffect(EventInfo &e)
     EvReturn Magic::MagicEvent(EventInfo &e)
     EvReturn Magic::MagicStrike(EventInfo &e)
     EvReturn Magic::MagicHit(EventInfo &e)
     EvReturn Magic::MagicXY(EventInfo &e,int16 tx,int16 ty)

     EvReturn Magic::AGlobe(EventInfo &e)
     EvReturn Magic::ABarrier(EventInfo &e)
     EvReturn Magic::AField(EventInfo &e)
     EvReturn Magic::ABeam(EventInfo &e)
     EvReturn Magic::ABall(EventInfo &e)
     EvReturn Magic::ABolt(EventInfo &e)
     EvReturn Magic::ATouch(EventInfo &e)

     EvReturn Creature::Cast(EventInfo &e)
     EvReturn Creature::Invoke(EventInfo &e)
     int16 Creature::SpellRating(rID eID, uint32 mm, bool perceived)
     int16 Character::SpellRating(rID eID, uint32 mm, bool perceived)
     EvReturn Item::DrinkPotion(EventInfo &e)
     EvReturn Item::ReadScroll(EventInfo &e)
     EvReturn Item::Activate(EventInfo &e)
     EvReturn Item::UseStaff(EventInfo &e)
     EvReturn Item::ZapWand(EventInfo &e)

*/

#include <cmath> /* inc-eikp.5: floor(); port defect, MSVC headers pulled it in */
#include "Incursion.h"
#include "HideCheck.h"

/* inc-nxuus: the forced damage-die roll of src/Fight.cpp (INCURSION_FORCE_DAMAGE_ROLL), also used by spell damage. */
extern int16 ForcedDmgRoll(Dice &d);
#include <memory>

/* inc-8vxk6: opt-in dead-target oracle hooks; see FieldDeadTargetProbe. */
void FieldDeadTargetKill(EventInfo &e);
void FieldDeadTargetEnter();

#define is_elemental_dmg(i) (i == AD_FIRE || i == AD_COLD || i == AD_ELEC || \
                             i == AD_TOXI || i == AD_SONI || i == AD_ACID)  

/* inc-1xr3: the overchannel success chance, in one place for the "Attempt
   spell anyway?" prompt and the deciding roll. The cast fails when
   random(25)+80 > rating, so it succeeds for rating-80+1 of the 25 equally
   likely rolls; both callers pass the same SpellRating(e.eID,0,false,e.SpellSource). */
static int16 OverchannelChance(int16 rating) {
    int16 passing = rating - 79;
    if (passing < 0)
        passing = 0;
    if (passing > 25)
        passing = 25;
    return (int16)((passing * 100) / 25);
}

/* inc-z1ba: the current illusion cast's Spellcraft identifier list. Non-NULL
   only while Creature::Cast resolves an illusion, so a grant site reached in
   that call can find the watchers that identified the cast. */
struct Counterspeller;
static Counterspeller *IllusSpottedCsp = NULL;

/* inc-z1ba: clears the identifier list on every return path of Creature::Cast.
   Constructed at the top of the function (so the SpellFails gotos never jump
   over its initialization) and armed once the identifier loop has filled csp. */
struct IllusSpottedScope {
    IllusSpottedScope() { IllusSpottedCsp = NULL; }
    void Arm(Counterspeller *csp, bool isIllusion)
        { IllusSpottedCsp = isIllusion ? csp : NULL; }
    ~IllusSpottedScope() { IllusSpottedCsp = NULL; }
};

/* inc-z1ba: the invariant -- identifying the cast earns +4 on this illusion's
   disbelief save only. Obj is the illusion, eID the cast's spell. */
void GrantIllusionSpotted(Thing *illusion, rID eID) {
    if (!IllusSpottedCsp || !illusion)
        return;
    for (int16 i = 0; IllusSpottedCsp[i].cr; i++)
        IllusSpottedCsp[i].cr->GainTempStati(ILLUS_SPOTTED, illusion, -2,
            SS_MISC, 0, 0, eID);
}

/* inc-z1ba: the invariant -- a victim counts as having identified the illusion
   cast in progress when it appears in the current cast's identifier list. */
static bool IllusSpottedNow(Creature *c) {
    if (!IllusSpottedCsp || !c)
        return false;
    for (int16 i = 0; IllusSpottedCsp[i].cr; i++)
        if (IllusSpottedCsp[i].cr == c)
            return true;
    return false;
}

/* inc-z1ba: the terrain form; Obj is the field's creator, as DISB_TERRAIN uses. */
void GrantIllusionSpottedTerrain(Creature *creator, rID eID) {
    if (!IllusSpottedCsp || !creator)
        return;
    for (int16 i = 0; IllusSpottedCsp[i].cr; i++)
        IllusSpottedCsp[i].cr->GainTempStati(ILLUS_SPOTTED, creator, -2,
            SS_MISC, 0, 0, eID);
}

bool effectGivesStati(rID eID)
  {
    EffectValues *ev; int8 i;
    TEffect *te = TEFF(eID);
    for(i=0,ev=te->Vals(i);ev;ev=te->Vals(++i))
      if (ev->eval == EA_GRANT || ev->eval == EA_INFLICT ||
          ev->eval == EA_OVERRIDE)
        return true;
    return false;
  }

void Player::ToggleMM(uint32 mm,int16 sp)
  {
    int16 ft;
    // ww: no meta-magic on innate spells currently
    if (Spells[sp] & SP_INNATE)
      return; 
    if (MMArray[sp] & mm)
      {
        MMArray[sp] &= ~mm;
        return;
      }
    switch(mm)
      {
        case MM_AMPLIFY:    ft = FT_AMPLIFY_SPELL;    break;
        case MM_AUGMENT:    ft = FT_AUGMENT_SUMMONING;break;
        case MM_ANCHOR:     ft = FT_ANCHOR_SPELL;     break;
        case MM_BIND:       ft = FT_BIND_SPELL;       break;
        case MM_CONSECRATE: ft = FT_CONSECRATE_SPELL; break;
        case MM_CONTROL:    ft = FT_CONTROL_SPELL;    break;
        case MM_DEFENSIVE:  ft = FT_DEFENSIVE_SPELL;  break;
        // case MM_DEFILING:   ft = FT_DEFILING_SPELL;   break;
        case MM_EMPOWER:    ft = FT_EMPOWER_SPELL;    break;
        case MM_ENLARGE:    ft = FT_ENLARGE_SPELL;    break;
        case MM_FOCUS:      ft = FT_FOCUS_SPELL;      break;
        case MM_FORTIFY:    ft = FT_FORTIFY_SPELL;    break;
        case MM_HEIGHTEN:   ft = FT_HEIGHTEN_SPELL;   break;
        case MM_JUDICIOUS:  ft = FT_JUDICIOUS_SPELL;  break;
        case MM_MAXIMIZE:   ft = FT_MAXIMIZE_SPELL;   break;
        case MM_EXTEND:     ft = FT_EXTEND_SPELL;     break;
        case MM_PROJECT:    ft = FT_PROJECT_SPELL;    break;
        case MM_QUICKEN:    ft = FT_QUICKEN_SPELL;    break;
        case MM_REPEAT:     ft = FT_REPEAT_SPELL;     break;
        case MM_STILL:      ft = FT_STILL_SPELL;      break;
        case MM_SURE:       ft = FT_SURE_SPELL;       break;
        case MM_TRANSMUTE:  ft = FT_TRANSMUTE_SPELL;  break;
        case MM_UNSEEN:     ft = FT_UNSEEN_SPELL;     break;
        case MM_VILE:       ft = FT_VILE_SPELL;       break;
        case MM_VOCALIZE:   ft = FT_VOCALIZE_SPELL;   break;
        case MM_WARP:       ft = FT_WARP_SPELL;       break;
        default: Error("Illegal metamagic value in Player::ToggleMM!");
                            ft = FT_STILL_SPELL;      break;
      }
    if (!HasFeat(ft))
      return;
    MMArray[sp] |= mm;
  }

/* inc-4999 phase 4a: the source a cast of the given packed version uses. A
   non-zero source code in the version is used as-is. When it is 0 (old quick
   key, autobuff, script, any non-menu cast) and the spell is held from exactly
   one source, that source is used; when held from several, the first in the
   order arcane, divine, primal, bardic; when held from none, 0. */
int16 Player::CastSourceFor(int16 version)
  {
    static const uint16 kinds[4] = { SP_ARCANE, SP_DIVINE, SP_PRIMAL, SP_BARDIC };
    int16 sp, srcCode, i;
    sp = SpellVersionSpell(version);
    if (sp < 0 || sp > MAX_SPELLS)
      return 0;
    srcCode = SpellVersionSrcCode(version);
    if (srcCode != SP_SRC_NONE)
      return SpellSrcCodeKind(srcCode);
    for (i = 0; i != 4; i++)
      if (Spells[sp] & kinds[i])
        return kinds[i];
    return 0;
  }

/* inc-4999 phase 4b: Spells[sp] with the four kind bits replaced by the cast's
   source. When src is 0 and this is a Player, CastSourceFor(sp) picks the
   fallback version. Non-kind bits are kept as held. */
uint32 Character::SpellCastFlags(int16 sp, uint16 src)
  {
    static const uint16 kinds[4] = { SP_ARCANE, SP_DIVINE, SP_PRIMAL, SP_BARDIC };
    uint32 flags = Spells[sp];
    int16 i;
    if (sp < 0 || sp > MAX_SPELLS)
      return flags;
    for (i = 0; i != 4; i++)
      flags &= ~kinds[i];
    if (!src && Type == T_PLAYER)
      src = thisp->CastSourceFor(SpellVersionPack(sp, SP_SRC_NONE));
    if (src & (SP_ARCANE|SP_DIVINE|SP_PRIMAL|SP_BARDIC))
      flags |= (src & (SP_ARCANE|SP_DIVINE|SP_PRIMAL|SP_BARDIC));
    return flags;
  }

int16 Creature::SpellDmgBonus(rID eID) 
  { 
    TEffect *te = TEFF(eID);
    int16 db;
    if (te->HasFlag(EF_NO_BONUS_DMG)) 
      return 0;
    db = Mod(A_WIS) + AbilityLevel(CA_ARCANE_WILL);
    if (( (te->Vals(0)->eval == EA_BLAST && 
           DTypeTakesHP(te->Vals(0)->xval)) ||
          (te->Vals(1) && te->Vals(1)->eval == EA_BLAST && 
           DTypeTakesHP(te->Vals(1)->xval)) ||
          (te->Vals(2) && te->Vals(2)->eval == EA_BLAST && 
           DTypeTakesHP(te->Vals(2)->xval)) ||
          (te->Vals(3) && te->Vals(3)->eval == EA_BLAST && 
           DTypeTakesHP(te->Vals(3)->xval))) &&
        HasAbility(CA_SPELL_FURY) &&
        (te->HasSource(AI_WIZARDRY) || te->HasSource(AI_SORCERY)))
      {
        if (isCharacter())
          if (!(thisc->Spells[theGame->SpellNum(eID)] & (SP_ARCANE | 
                                                        SP_SORCERY)))
            return db;
        /* For monsters, we assume that orcs get it for any spell
          that has AI_WIZARDRY/AI_SORCERY as a spell, even if it's,
          say, a staff spell or cleric spell. Not technically
          correct, but not a huge deal. */
        db += max(0,Mod(A_WIS));
      }
    return db;
  } 

String & TEffect::Power(int8 Mod, Creature *Caster, rID spID, Item *it)
  {
    EffectValues *ef; bool printed,percent;
    String str; printed = false;
    Dice d; EventInfo e;
    unstatedDraw("builds a description string; the rolled value reaches no saved field");
    e.Clear();
    e.EActor = Caster;
    e.EVictim = Caster;
    e.EItem = it;
    if (it)
      e.isItem = true;
    e.eID = spID;
    e.vCasterLev = Mod;
    str = "";
    for(int8 i=0;ef = Vals(i);i++)
      {
        e.EMagic = ef;
        e.efNum = i;
        if (Caster)
          Caster->CalcEffect(e);
        /* inc-q4kjl: a script's SetPVal leaves its value in e.EMagic, not in ef. */
        if (Mod)
          d = e.EMagic->pval.LevelAdjust(Mod,Mod);
        else
          d = e.EMagic->pval.LevelAdjust(e.vCasterLev,Mod);
          
        if (Caster) { 
          if (ef->eval == EA_BLAST || ef->eval == EA_DRAIN)
            if (ef->xval <= 16) /* i.e., hit point damage */
              d.Bonus += Caster->SpellDmgBonus(spID);
          if (ef->eval == EA_INFLICT)
            if (IsAdjustStati(ef->xval) && ef->yval == A_ARM)
              d.Bonus += Caster->SpellDmgBonus(spID); 
          }
        // ww: don't display "[+4, +4]" --> "[+4]" suffices
        if (i > 0 && Vals(i-1)->eval == Vals(i)->eval &&
                     Vals(i-1)->xval == Vals(i)->xval &&
                     Vals(i-1)->pval == Vals(i)->pval)
            continue; 
        switch(Vals(i)->eval)
          {
            case EA_TRAVEL:
            case EA_BLAST:
            case EA_DRAIN:
            case EA_HEALING:
              if (printed)
                str += ", ";
              str += d.Str();
              printed = true;
             break;
            case EA_GRANT:
            case EA_INFLICT:
                if  (!IsAdjustStati(ef->xval) && 
                      ef->xval != RESIST &&
                      ef->xval != SAVE_BONUS && 
                      ef->xval != DETECTING && 
                      ef->xval != SKILL_BONUS)
                break;
              percent = false;
              if (ef->xval != RESIST && ef->xval != SAVE_BONUS &&
                  ef->xval != SKILL_BONUS)
                if (ef->yval == A_SPD_ARCHERY || ef->yval == A_SPD_BRAWL ||
                     ef->yval == A_SPD_MELEE || ef->yval == A_SPD_OFFHAND ||
                     ef->yval == A_SPD_THROWN || ef->yval == A_MOV ||
                     ef->yval == A_SPD || ef->yval == A_MAG || ef->yval == A_ARC ||
                     ef->yval == A_DIV)
                percent = true;
              if (printed)
                str += ", ";
              if (e.EMagic->pval.LevelAdjust(Mod,Mod).Sides == 1 ||
                  e.EMagic->pval.LevelAdjust(Mod,Mod).Sides == 0)
                str += Format("%+d%s",d.Roll() * (percent?5:1),
                  percent ? "~" : ""); 
              else 
                str += Format("%s%s",(const char*)d.Str(),
                  percent ? "x5~" : ""); 
              printed = true;
            default:
              break;
          }
      }
    return *tmpstr(str);
  }
                  
                                   
uint8 BlastColourSets[] = {
 /* BLACK */       BLACK, BLACK, BLACK, BLACK,
 /* BLUE */        BLUE, BLUE, BLUE, BLUE,
 /* GREEN */       GREEN, GREEN, GREEN, GREEN,
 /* CYAN */        CYAN, CYAN, CYAN, CYAN,
 /* RED */         RED, RED, RED, RED,
 /* PURPLE */      PURPLE, PURPLE, PURPLE, PURPLE,
 /* BROWN */       BROWN, BROWN, BROWN, BROWN,
 /* GREY */        GREY, GREY, GREY, GREY,
 /* SHADOW */      SHADOW, SHADOW, SHADOW, SHADOW,
 /* AZURE */       AZURE, AZURE, AZURE, AZURE,
 /* EMERALD */     EMERALD, EMERALD, EMERALD, EMERALD,
 /* SKYBLUE */     SKYBLUE, SKYBLUE, SKYBLUE, SKYBLUE,
 /* PINK */        PINK, PINK, PINK, PINK,
 /* MAGENTA */     MAGENTA, MAGENTA, MAGENTA, MAGENTA,
 /* YELLOW */      YELLOW, YELLOW, YELLOW, YELLOW,
 /* WHITE */       WHITE, WHITE, WHITE, WHITE,
 /* COL_FIRE */    RED, PINK, YELLOW, RED, 
 /* COL_COLD */    SKYBLUE, SKYBLUE, BLUE, WHITE,
 /* COL_MAGIC */   PINK, GREY, YELLOW, GREY,
 /* COL_NECRO */   SHADOW, SHADOW, BLACK, GREY,
 /* COL_ELEC */    YELLOW, CYAN, YELLOW, WHITE,
 /* COL_RAINBOW */ PINK, EMERALD, MAGENTA, SKYBLUE,
 /* COL_LIGHT */   WHITE, YELLOW, WHITE, WHITE,
 /* COL_POISON */  GREEN, GREEN, BLUE, GREY,
 /* COL_ACID */    GREEN, GREEN, EMERALD, BLACK,
 /* COL_DISINT */  EMERALD, EMERALD, GREEN, EMERALD,
 /* COL_PETRI */   GREY, GREY, BROWN, RED,
 /* COL_POLY */    PINK, PINK, RED, MAGENTA,
 /* COL_SONIC */   GREY, WHITE, WHITE, BROWN,
 /* COL_SILVERY */ WHITE, GREY, WHITE, SKYBLUE, 
 /* COL_CRIMSON */ PINK, RED, PINK, RED,
 /* COL_DARKRED */ RED, RED, RED, SHADOW,
 /* COL_SUNYELLOW */ YELLOW, YELLOW, WHITE, YELLOW,
 /* COL_AZURE */   AZURE, SKYBLUE, AZURE, BLUE,
                   0,0,0,0 };


EffectValues* TEffect::Vals(int8 num)
  {
    Annotation *a;
    if (num == 0)
      return &ef;
    for(a=FAnnot();a;a=NAnnot()) {
      if (a->AnType == AN_EFFECT)
        if (!--num)
          return &(a->u.ef);
      }
    return NULL;
  }


/* This should really be rewritten to accept a rID instead of an
   event, for ease of use. Perhaps two overloaded functions? c.f.
   Thing::Event for PRE(EV_FIELDON/OFF) */

bool Magic::isTarget(EventInfo &_e, Thing *t) {
    EventInfo e = _e;
    e.ETarget = t;
    Creature *c;
    TEffect *te = TEFF(e.eID);
    int16 lev, mt;
    if (!te)
        return true; 
    if (e.EMagic == NULL)
      e.EMagic = &TEFF(e.eID)->ef;
    // ww: no matter what, there must be open air between you and the other
    // guy -- getting nuked by an orbital laser strike while the mage sits
    // in the bunker is too strong in incursion
    // fjm: ACKACKACK! Divination spells like Detect Objects et al use the
    // isTarget routine. I agree with this, but there needs to be a condition
    // to account for this. Later.
    // ww: however, you are a valig target for yourself even if you are not
    // InBounds() -- this happens when you put on your equipment at the
    // beginning of the game! 
    if (e.EActor && t && e.EActor != t) {
      if (!e.EActor->m ||
          (t->isCreature() && 
            (!t->m ||
             !(e.EActor->m == t->m) || 
             !(e.EActor->m->InBounds(e.EActor->x,e.EActor->y)) ||
             !(t->m->InBounds(t->x,t->y)) ||
             !(TEFF(e.eID)->HasFlag(EF_DISTANT) ||
               e.EActor->m->LineOfFire(e.EActor->x,e.EActor->y,t->x,t->y,e.EActor))))) 
        return false; 
      }
      
    /* Catch here things like Glyph of Warding across walls */
	  if (e.isLoc && !TEFF(e.eID)->HasFlag(EF_DISTANT) && e.EActor->m)
      if (!e.EActor->m->LineOfFire(e.EActor->x,e.EActor->y,e.EXVal,e.EYVal,e.EActor))
        if (e.EMagic->aval != AR_BOLT &&
            e.EMagic->aval != AR_BEAM &&
            e.EMagic->aval != AR_BALL &&
            e.EMagic->aval != AR_CONE &&
            e.EMagic->aval != AR_RAY &&
            e.EMagic->aval != AR_BURST &&
            e.EMagic->aval != AR_CHAIN &&
            !(e.MM & MM_WARP))
          return false;

    if (t->isCreature())
      {
        if (e.MM & MM_BIND)
          if (e.EActor == t)
            return false;
            
        if (e.MM & MM_JUDICIOUS)
          if (!((Creature*)t)->isHostileTo(e.EActor))
            return false;

            
        int16 test;
        e.Terse = false;
        switch (test = te->Event(e,e.eID,EV_ISTARGET)) {
          case CANNOT_CAST_IT: return false;
          case SHOULD_CAST_IT: 
          case CAN_CAST_IT: 
           break; 
          default: Error("EV_ISTARGET for %s returned?",NAME(e.eID));
          }
        if (te->HasFlag(EF_ITEMS_ONLY))
          return false;
        c = (Creature*)t;
        if (c == e.EActor && te->HasFlag(EF_CASTER_IMMUNE))
          return false;
        if (te->HasFlag(EF_ALLIES_IMMUNE) && c->isFriendlyTo(e.EActor))
          return false;
        if (te->HasFlag(EF_DEATH))
          if (c->ResistLevel(AD_NECR) == -1) /* "Death Ward" spell */
            return false;
        if (te->HasFlag(EF_MENTAL))
          if ((c->ResistLevel(AD_MIND) == -1) || !c->isMType(MA_LIVING)) 
            return false;

        if (te->HasFlag(EF_LIM_LEVEL)) {
          /* Skip this check for the EffectPrompt call */
          if (e.vCasterLev) {
            /* ww: this logic was a little weird before -- a level 1 mage
             * casting a heigtened sleep would get (1/2)*2 = 0. 
             * There was a mysterious 'lev+7,lev*2' min ... but since 
             * the greatest game enemy is CR 7, we'll skip that for now. */
            lev = LevelAdjust(e.EMagic->tval,e.vCasterLev*
                (e.MM & MM_HEIGHTEN) ? 2 : 1,
                (e.EItem && e.EItem->isItem()) ? e.EItem->GetPlus() : 0);

            if (lev < c->ChallengeRating())
              return false;
          }
        }
        if (te->HasFlag(EF_LIM_MTYPE)) {
          /* If you specify a tval only in the first segment, that
             goes for the entire effect. However, different segments
             can have different tvals, as MCvsE shows. */
          mt = e.EMagic->tval ? e.EMagic->tval :
                               TEFF(e.eID)->ef.tval;  
          switch(mt)
            {
              case MA_SUMMONED:
                if (c->HasStati(SUMMONED))
                  return true;
                return false;
              case MA_ENEMIES:
              case MA_HOSTILES:
                if (c->isHostileTo(e.EActor))
                  return true;
                return false;
              case MA_ALLIES:
                if (c == e.EActor || c->isFriendlyTo(e.EActor))
                  return true;
                return false;
              default:
                if (c->isMType(mt))
                  return true;
                return false;
            }
          }
        return true;
      }
    /* else if (t->Type == T_DOOR) return true; */ 
    else if (t->isItem() || t->isFeature()) {
      if (!te->HasFlag(EF_AFFECTS_ITEMS)) {
        /* inc-3hklb: area fire burns an item lying on the map, with no save
           and without asking the effect's EV_ISTARGET. A carried item is
           reached through its owner. Reasoned; not sent. */
        if (t->isItem() && t->m && !((Item*)t)->Owner() &&
            e.EMagic->eval == EA_BLAST &&
            ((e.MM & MM_TRANSMUTE) ? e.DType : e.EMagic->xval) == AD_FIRE &&
            (e.EMagic->aval == AR_BALL || e.EMagic->aval == AR_BURST ||
             e.EMagic->aval == AR_CONE || e.EMagic->aval == AR_BEAM ||
             e.EMagic->aval == AR_BREATH || e.EMagic->aval == AR_GLOBE ||
             e.EMagic->aval == AR_BOLT || e.EMagic->aval == AR_RAY))
          return true;
        return false;
      }
      switch (te->Event(e,e.eID,EV_ISTARGET)) {
          case CAN_CAST_IT: 
          case SHOULD_CAST_IT:
            break;
          case CANNOT_CAST_IT: return false; 
          default: Error("EV_ISTARGET for %s",NAME(e.eID));
        }
      if (te->HasFlag(EF_LIM_ITYPE))
        return t->isType(e.EMagic->tval);
      return true;
      }
    else if (e.EMagic->eval == EA_TERRAFORM)
      return true; // you can aim that anywhere 
    else if (e.EMagic->aval == AR_BALL)
      return true; // you can aim a fireball nowhere special and hope
                   // that things get caught in the blast 
    /* What the hell IS it?! */
    else return false;
  }

  /* Metamagic on a duration in status units (inc-nt3z). EffectDuration and the
   scripts that set e.vDuration both call it. The sum is 32-bit through every
   doubling; a result above 32767 does not fit vDuration (int16) and becomes
   -2, persistent. */
int16 ApplyDurationMetamagic(int32 d, uint32 MM, bool mystic) {
    if ((MM & MM_ANCHOR) && d > 1)
        d *= 2;
    if (mystic && d > 1)
        d *= 2;
    if ((MM & MM_PERSISTANT) && d >= 10)
        d = -2;
    else if ((MM & MM_EXTEND) && d >= 1)
        d *= 2;
    if (d > 32767)
        d = -2;
    return (int16)d;
}

/* Duration of an effect in status units (inc-nt3z). CalcEffect and
   DurationProbe both call it, so a check measures the code the game runs. The
   sum is 32-bit through every doubling; a result above 32767 does not fit
   vDuration (int16) and becomes -2, persistent. */
int16 EffectDuration(TEffect *te, int casterLev, uint32 MM, bool mystic) {
    int32 d;
    if (te->HasFlag(EF_DSHORT))
        d = Dice::Roll(1,4)+1;
    else if (te->HasFlag(EF_D1ROUND))
        d = 2;
    else if (te->HasFlag(EF_DLONG))
        d = 100 + casterLev*10;
    else if (te->HasFlag(EF_DXLONG))
        d = 1000 + casterLev*100;
    else if (te->HasFlag(EF_DROUND))
        d = max(1, (casterLev+1)/2);
    else if (te->HasFlag(EF_DMIN))
        d = 5*casterLev;
    else if (te->HasFlag(EF_D10MIN))
        d = 50*casterLev;
    else if (te->HasFlag(EF_DHOUR))
        d = 300*casterLev;
    else if (te->HasFlag(EF_PERSISTANT))
        d = -2;
    else if (te->HasFlag(EF_PERMANANT))
        d = -1;
    else
        d = 10 + casterLev*2;

    return ApplyDurationMetamagic(d, MM, mystic);
}

  void Magic::CalcEffect(EventInfo &e) {
      TEffect *te = TEFF(e.eID); 
      int32 sp_flags = 0;
      int16 efNum;

      efNum = te->Vals(e.efNum) ? e.efNum : 0;
      e.EMagic = te->Vals(e.efNum);
      // TODO: Remove when bug has been tracked down.  Reported on bay12forums, access violation down below where this is the case.
      if ((e.isSpell || (e.isItem && e.EItem->isType(T_SCROLL))) && e.EMagic == NULL)
          Error("Crash imminent, id=%d, effect='%s', num=%d, actor='%s'", (int)e.EActor->myHandle, NAME(e.eID), (int)e.efNum, (const char*)e.EActor->Name());

      if (e.isItem && e.EItem->isItem()) {
          if (e.EItem->isBlessed())
              e.isBlessed = true;
          if (e.EItem->isCursed())
              e.isCursed = true;
      }

      if (e.isTrap || e.isItem)
          sp_flags = 0;
      else if (e.EActor->isCharacter())
          sp_flags = e.EPActor->SpellCastFlags(theGame->SpellNum(e.eID), e.SpellSource);
      else {
          sp_flags = SP_ARCANE | SP_DIVINE | SP_SORCERY | SP_PRIMAL;

          // ugly kludge; sometimes gives higher caster level
          if (e.EActor->HasMFlag(M_INNATE))
              sp_flags |= SP_INNATE;
      }

      // The resource census uses BaseChance to count spells (Debug.cpp).
      rID dcID = RedirectDCSource(e);
      if (!dcID || e.isItem || te->BaseChance)
          dcID = e.eID;
      TEffect *dcEffect = TEFF(dcID);
      if (e.isItem) {
          e.saveDC = 10 + (e.EItem->GetPlus() * 2);
          if (e.EActor)
              e.saveDC += e.EActor->Mod(A_WIS);
          if (te->HasFlag(EF_HARDSAVE2))
              e.saveDC += 2;
          if (te->HasFlag(EF_HARDSAVE4))
              e.saveDC += 4;
          if (te->HasFlag(EF_HARDSAVE8))
              e.saveDC += 8;
      } else if ((e.AType == A_BREA || e.AType == A_SPIT || e.DType == AD_SPE1 || e.DType == AD_SPE2) && e.EActor->HasAttk(e.AType))
          e.saveDC = (int8)e.EActor->GetPower(e.EActor->GetAttk(e.AType)->u.a.DC);
      else if (e.isTrap || !e.EActor)
          e.saveDC = 10 + dcEffect->Level;
      else if (dcEffect->HasFlag(EF_SPECABIL))
          e.saveDC = 10 + e.EActor->ChallengeRating() + e.EActor->Mod(A_CHA);
      else 
          e.saveDC = (int8)e.EActor->getSpellDC(dcID, e.isArcaneTrickery,(e.MM & MM_HEIGHTEN) == MM_HEIGHTEN, e.SpellSource);

      if (e.isItem && e.EItem && e.EItem->isType(T_SCROLL))
          e.vCasterLev = max(TEFF(e.EItem->eID)->Level*2-1,e.EActor->SkillLevel(SK_DECIPHER) - 2); 

      if (e.isItem && e.EItem && e.EItem->isItem())
          e.vCasterLev = (int8)e.EItem->ItemLevel();
      else if (!e.EActor)
          e.vCasterLev = te->Level;
      else if (e.isTrap) 
          e.vCasterLev = TEFF(e.eID)->Level; 
      else if (te->ef.aval == AR_POISON || te->ef.aval == AR_DISEASE)
          e.vCasterLev = te->Level;
      else if (sp_flags & SP_INNATE) 
          e.vCasterLev = max(1,e.EActor->ChallengeRating());
      else
          e.vCasterLev = (int8)e.EActor->CasterLev();

      StatiIterNature(e.EActor,BONUS_SCHOOL_CASTING_LEVEL) {
          if (S->Val & te->Schools)
              e.vCasterLev += S->Mag; 
      }
      StatiIterEnd(e.EActor)

      if ( (e.EActor->isMType(MA_LIZARDFOLK) && (TEFF(e.eID)->Schools & SC_WATER)) ||
        (e.EActor->isMType(MA_DWARF) && (TEFF(e.eID)->Schools & SC_EARTH)) ) {
        e.vCasterLev += 1;
        if (e.isItem)
        e.saveDC += 2;
      }

      if (e.EItem && e.EItem->isItem())
          e.vAlchemy = max(10,e.EItem->GetStatiMag(ALCHEMY_LEV));

      if (e.effIllusion && !(e.illFlags & IL_SHADE))
          if (e.EActor->isPlayer())
              e.vCasterLev += ((Player*)e.EActor)->Opt(OPT_OVERCAST); 

      e.vRange = (te->ef.lval && !te->ef.aval) ? LevelAdjust(te->Vals((int8)efNum)->lval,
          e.vCasterLev, (e.EItem && e.EItem->isItem()) ? abs(e.EItem->GetPlus()) : 0) :
          5 + e.vCasterLev/2;
      e.vRadius = te->ef.lval ? LevelAdjust(te->Vals((int8)efNum)->lval,
          e.vCasterLev, (e.EItem && e.EItem->isItem()) ? abs(e.EItem->GetPlus()) : 0) : 5;
      if (e.MM & MM_ENLARGE)
          e.vRadius *= 2;
      if (e.MM & MM_EXTEND)
          e.vRange *= 2;

      /* Calculate duration */
      /* upstream: modifier-field grants must inherit their field's lifetime.
         The base-code mismatch removes the aura identically on Win32; the
         local light port only makes that removal visible as darkness.
         Observed, inc-hzy1, not sent. */
      if (!e.isEnter) {
          e.vDuration = EffectDuration(te, e.vCasterLev, e.MM,
              (te->Purpose & EP_BUFF) && e.EActor &&
              e.EActor->HasFeat(FT_MYSTIC_PREPARATION));
      }

      if (e.MM & MM_TRANSMUTE) {
          char ch = e.Transmute;
          switch (ch) {
          case 'f': e.DType = AD_FIRE; break;
          case 'c': e.DType = AD_COLD; break;
          case 'a': e.DType = AD_ACID; break;
          case 'l': e.DType = AD_ELEC; break;
          case 'p': e.DType = AD_TOXI; break;
          case 's': e.DType = AD_SONI; break;
          }
      } else if (TEFF(e.eID)->Vals((int8)efNum)->eval == EA_BLAST)
          e.DType = TEFF(e.eID)->Vals((int8)efNum)->xval;

      /* inc-q4kjl: after a script's SetPVal, e.EMagic is the event's own copy
         and holds the power value; the module's resource keeps the original. */
      auto curPval = [&]() -> Dice& {
          return e.EMagic == &e.EMagicCopy ? e.EMagicCopy.pval
              : TEFF(e.eID)->Vals((int8)efNum)->pval;
      };
      auto damageDice = [&]() -> Dice {
          Dice damage = curPval().LevelAdjust(e.vCasterLev,
              ((e.EItem && e.EItem->isItem())) ? e.EItem->GetPlus() : 0);
          if (e.isSpell || (e.isItem && e.EItem->isType(T_SCROLL))) {
              if (e.EMagic->eval == EA_BLAST || e.EMagic->eval == EA_DRAIN)
                  if (e.EMagic->xval <= 16) /* i.e., hit point damage */
                      damage.Bonus += e.EActor->SpellDmgBonus(e.eID);
              if (e.EMagic->eval == EA_INFLICT)
                  if (IsAdjustStati(e.EMagic->xval) && e.EMagic->yval == A_ARM)
                      damage.Bonus += e.EActor->SpellDmgBonus(e.eID);
          }

          return damage;
      };
      /* In the creation window a damage roll that draws is a stated decision,
         keyed by the effect's name (inc-10v7f R2). A dice count of 0 draws
         nothing and stays outside the decision, and so does a roll inside an
         unstatedDraw scope (it decides no saved fact). Live: the same Roll(),
         in the same order. */
      auto dmgRoll = [&]() -> int16 {
          if (!CreationWindowOpen() || g_unstatedDepth > 0 || e.Dmg.Number == 0)
              return ForcedDmgRoll(e.Dmg);
          CreationScope effectScope(NAME(e.eID), 0);
          /* Dice::Roll(): |Number| dice of Sides (0 sides counts 1), then the bonus; a
             positive Number floors at 0, a negative one subtracts the bonus and caps at 0. */
          int32 dice = abs((int32)e.Dmg.Number), face = e.Dmg.Sides > 0 ? (int32)e.Dmg.Sides : 1;
          int32 lo = dice, hi = dice * face;
          if (e.Dmg.Number > 0) { lo = max(0, lo + e.Dmg.Bonus); hi = max(0, hi + e.Dmg.Bonus); }
          else { lo = min(0, lo - e.Dmg.Bonus); hi = min(0, hi - e.Dmg.Bonus); }
          return (int16)SourcedRoll(CK_EFFECT_ROLL, [&]() -> int32 { return ForcedDmgRoll(e.Dmg); },
              NULL, CreationRange(lo, hi));
      };
      auto rollDamage = [&]() {
          if (e.MM & MM_MAXIMIZE)
              e.vDmg = max(0,e.Dmg.Number) * abs(e.Dmg.Sides) + e.Dmg.Bonus;
          else {
              if (e.Dmg.Sides < 0)
                  e.Dmg.Sides = -e.Dmg.Sides;
              if (e.Dmg.Number < 0)
                  e.Dmg.Number = 0;
              e.vDmg = dmgRoll();
          }
          if (e.MM & MM_EMPOWER)
              e.vDmg = (e.vDmg*150)/100;

      };
      e.Dmg = damageDice();
      rollDamage();

      Dice od = e.Dmg;
      const int16 oldCasterLev = e.vCasterLev;
      const int32 oldVDmg = e.vDmg;

      e.vChainMax = e.vCasterLev/4;

      int16 oldEvent = e.Event;
      e.Event = EV_CALC_EFFECT;
      TEFF(e.eID)->Event(e,e.eID);
      e.Event = oldEvent;

      /* Special kludge -- if EV_CALC_EFFECT changed e.Dmg, recalculate
      e.vDmg based on new e.Dmg, but otherwise let EV_CALC_EFFECT set
      e.vDmg on its own and don't overwrite. */
      if (!(od == e.Dmg)) {
          e.Dmg = curPval().LevelAdjust(e.vCasterLev,
              ((e.EItem && e.EItem->isItem())) ? e.EItem->GetPlus() : 0);
          if (e.MM & MM_MAXIMIZE)
              e.vDmg = e.Dmg.Number * e.Dmg.Sides + e.Dmg.Bonus;
          else
              e.vDmg = dmgRoll();
          if (e.MM & MM_EMPOWER)
              e.vDmg = (e.vDmg*150)/100;
      } else if (e.vCasterLev != oldCasterLev || e.EMagic == &e.EMagicCopy) {
          /* upstream: EV_CALC_EFFECT caster-level changes must reach damage.
             Plain control flow misbehaves identically on Win32. Observed via
             tools/check_music_choir.sh; inc-s3bb, not sent. */
          Dice damage = damageDice();
          if (!(e.MM & MM_MAXIMIZE)) {
              damage.Sides = abs(damage.Sides);
              damage.Number = max(0,damage.Number);
          }
          if (!(od == damage)) {
              e.Dmg = damage;
              /* A script that set e.vDmg itself keeps its value. */
              if (e.vCasterLev != oldCasterLev || e.vDmg == oldVDmg)
                  rollDamage();
          }
      }
      if (getenv("INCURSION_MUSIC_CHOIR_PROBE") && e.eID == FIND("Chain Lightning"))
          Error("MUSIC_CHOIR_PROBE: CHAIN calc target=%d count=%d level=%d damage=%d",
              e.ETarget ? (int)e.ETarget->myHandle : 0, (int)e.vChainCount,
              (int)e.vCasterLev, (int)e.vDmg);

  }

/* Diagnostic: set INCURSION_SELFAIM_PROBE=1 to record every cast that reaches
   the "no victim and no coordinates means aim at me" fallback in MagicEvent
   below. Two unlike callers share that fallback -- a monster curing itself,
   which needs it, and a monster firing an attack effect at itself, which is
   inc-aocw -- so the log says whether the effect carries EP_ATTACK. It is the
   oracle tools/check_drain_selfaim.sh reads. */
static void SelfAimProbe(const char *fmt, ...) {
    static FILE *f = NULL;
    va_list ap;
    if (!getenv("INCURSION_SELFAIM_PROBE"))
        return;
    if (!f) {
        char path[1024];
        snprintf(path, sizeof(path), "%slogs/selfaimprobe.log",
            (const char*)T1->IncursionDirectory);
        f = fopen(path, "a");
    }
    if (!f)
        return;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fflush(f);
}

/* forward declarations for the Phase 2 helpers below (defined further down this file) */
bool PossiblyPause(Term *T1, int x, int y, int timeout);
extern void (*BallRingHook)(int ring, int ntaken, const int16 *tx, const int16 *ty,
    int ndrawn, const int16 *dx, const int16 *dy, int waitMs);

/* inc-jw0hw: where the last bolt segment of an effect struck. A ball segment that follows it in the same effect bursts
   there and does not fly again (Force Missiles). Set when the bolt ends, cleared when an effect starts and when a ball takes it. */
static struct { bool valid; rID eID; hObj actor; int16 x, y; int8 efNum; } LastBolt = { false, 0, 0, 0, 0, 0 };

static bool LastBoltTake(EventInfo &e, int16 &x, int16 &y)
  {
    if (!LastBolt.valid || LastBolt.eID != e.eID || !e.EActor ||
        LastBolt.actor != e.EActor->myHandle || LastBolt.efNum >= e.efNum)
      return false;
    x = LastBolt.x; y = LastBolt.y;
    LastBolt.valid = false;
    return true;
  }

/* inc-jw0hw: a burst of glyphs over a circle of squares, ring by ring, as a ball draws it; the light follows each ring and holds
   at the end. The glyph is a blast glyph, or a fog glyph for an effect flagged EF_GLYPH_FOG. The caller ends the light.
   Draws nothing in the area where the player has no line of sight. */
static void BurstRings(Map &m, TEffect *te, EffectLight &fx, int16 cx, int16 cy, int16 radius, int16 Color)
  {
    Overlay &o = m.ov;
    const int16 gid = (te && te->HasFlag(EF_GLYPH_FOG)) ? GLYPH_FOG : GLYPH_BLAST;
    int16 DrawX[160], DrawY[160];
    bool anyDrawn = false;
    o.Activate();
    if (BallRingHook) {
      int16 bcx = cx, bcy = cy;
      BallRingHook(-2, 1, &bcx, &bcy, 0, NULL, NULL, 0);
      }
    for (int16 ring = 0; ring <= radius; ring++) {
      int nDraw = 0, nTaken = 0;
      for (int16 x = cx - radius; x <= cx + radius; x++)
        for (int16 y = cy - radius; y <= cy + radius; y++) {
          if (!m.InBounds(x,y) || dist(cx,cy,x,y) != ring || m.At(x,y).Solid)
            continue;
          nTaken++;
          if (PossiblyPause(T1,x,y,0) && nDraw < 160) {
            const Glyph g = GLYPH_VALUE(gid, BlastColourSets[Color * 4 + 1 + random(3)]);
            o.AddGlyph(x,y,g);
            if (EffectStepHook) EffectStepHook(ES_BURST, x, y, g);
            DrawX[nDraw] = x; DrawY[nDraw] = y;
            fx.Light(x,y);
            nDraw++;
            }
          }
      o.ShowGlyphs();
      if (nDraw) {
        fx.Refresh();
        fx.Wait(70);
        anyDrawn = true;
        }
      if (BallRingHook)
        BallRingHook(ring, min(nTaken,160), NULL, NULL, nDraw, DrawX, DrawY, nDraw ? 70 : 0);
      }
    if (BallRingHook)
      BallRingHook(-1, 0, NULL, NULL, 0, NULL, NULL, anyDrawn ? 300 : 0);
    if (anyDrawn)
      fx.Hold(300);
    o.DeActivate();
    if (anyDrawn)
      T1->ShowMap();
  }

/* inc-jw0hw (Phase 4a): the formation of an environment effect. The effect's squares appear in batches in an order, with a
   short wait between batches, as the thing really forms: water floods ring by ring, spikes pop up at random, the ground falls
   away from its center, caltrops scatter, fog billows. Only the drawing is ordered. The game writes the same squares at the
   same moment as before, and the glyphs drawn here are an overlay that goes when the real terrain or field takes over.
   Only cosmetic_random() chooses, so no gameplay roll moves. A creature's square draws nothing: the creature keeps its glyph.
   An order is a flag on the effect (EF_FORM_*), never a spell name. To add an order, add an enum value, a flag in
   Defines.h/ConstNam.h, a case in FormOrderOf, FormationBatches and FormTiming. Phase 4b added growth (FORM_CLUMP, FORM_GROW)
   and the sweep of a wall's line (FORM_SWEEP); a wall's line is drawn by FormationBarrier, a caltrop's flight by FormationFling,
   and a fall's changed squares by FormationMask and FormationFinish. */
// family: form internal
enum { FORM_NONE = 0, FORM_RINGS, FORM_POP, FORM_FALL, FORM_SCATTER, FORM_BILLOW, FORM_SWEEP, FORM_CLUMP, FORM_GROW, FORM_RISE };
// end family: form
struct FormSq { int16 x, y; };
typedef std::vector<FormSq> FormBatch;

/* Test hook. batch >= 0: a batch of n squares has been drawn (first is its first drawn glyph, drawn how many showed);
   -1: the whole formation is on show; -2: the overlay is gone. */
void (*FormationHook)(int order, int batch, int n, const int16 *xs, const int16 *ys, Glyph first, int drawn,
    int16 cx, int16 cy, int16 radius, rID terrain) = NULL;

static int FormOrderOf(TEffect *te)
  {
    if (!te) return FORM_NONE;
    if (te->HasFlag(EF_FORM_RINGS))   return FORM_RINGS;
    if (te->HasFlag(EF_FORM_POP))     return FORM_POP;
    if (te->HasFlag(EF_FORM_FALL))    return FORM_FALL;
    if (te->HasFlag(EF_FORM_SCATTER)) return FORM_SCATTER;
    if (te->HasFlag(EF_FORM_BILLOW))  return FORM_BILLOW;
    if (te->HasFlag(EF_FORM_SWEEP))   return FORM_SWEEP;
    if (te->HasFlag(EF_FORM_CLUMP))   return FORM_CLUMP;
    if (te->HasFlag(EF_FORM_GROW))    return FORM_GROW;
    if (te->HasFlag(EF_FORM_RISE))    return FORM_RISE;
    return FORM_NONE;
  }

static void FormShuffle(FormBatch &v, size_t from)
  {
    for (size_t i = v.size(); i > from + 1; i--) {
      const size_t j = from + (size_t)cosmetic_random((int16)(i - from));
      const FormSq t = v[i-1]; v[i-1] = v[j]; v[j] = t;
      }
  }

static int FormCheb(const FormSq &a, const FormSq &b)
  {
    return max(abs(a.x - b.x), abs(a.y - b.y));
  }

/* Growth: `seeds` squares come first, one per batch, each at least 2 squares (4 where the area allows) from every square grown
   so far; then every batch adds one square that borders a grown square, so each seed swells into a clump. A square that
   borders nothing grown (the area has a gap) starts a new seed. */
static void FormGrowth(const FormBatch &sq, size_t seeds, std::vector<FormBatch> &out)
  {
    const size_t n = sq.size();
    std::vector<char> done(n, 0);
    std::vector<int> touch(n, 0);
    size_t left = n;
    for (size_t s = 0; s < seeds && left; s++) {
      std::vector<size_t> ok;
      for (int gap = 4; gap >= 2 && ok.empty(); gap--)
        for (size_t j = 0; j < n; j++) {
          bool far = !done[j];
          for (size_t k = 0; k < out.size() && far; k++)
            if (FormCheb(sq[j], out[k][0]) < gap)
              far = false;
          if (far)
            ok.push_back(j);
          }
      if (ok.empty())
        break;
      const size_t i = ok[(size_t)cosmetic_random((int16)ok.size())];
      done[i] = 1; left--;
      FormBatch b; b.push_back(sq[i]); out.push_back(b);
      for (size_t j = 0; j < n; j++)
        if (!done[j] && FormCheb(sq[i], sq[j]) <= 1)
          touch[j]++;
      }
    while (left) {
      std::vector<size_t> edge;
      for (size_t j = 0; j < n; j++)
        if (!done[j] && touch[j])
          edge.push_back(j);
      if (edge.empty())
        for (size_t j = 0; j < n; j++)
          if (!done[j])
            edge.push_back(j);
      const size_t i = edge[(size_t)cosmetic_random((int16)edge.size())];
      done[i] = 1; left--;
      FormBatch b; b.push_back(sq[i]); out.push_back(b);
      for (size_t j = 0; j < n; j++)
        if (!done[j] && FormCheb(sq[i], sq[j]) <= 1)
          touch[j]++;
      }
  }

static void FormationBatches(int order, int16 cx, int16 cy, FormBatch sq, std::vector<FormBatch> &out)
  {
    out.clear();
    if (sq.empty())
      return;
    if (order == FORM_CLUMP || order == FORM_GROW) {
      size_t seeds = order == FORM_GROW ? 2 : sq.size() / 10;
      if (order == FORM_CLUMP)
        seeds = seeds < 2 ? 2 : seeds > 5 ? 5 : seeds;
      FormGrowth(sq, seeds > sq.size() ? sq.size() : seeds, out);
      return;
      }
    if (order == FORM_SWEEP) {   /* the squares come in line order: one section per batch */
      for (size_t i = 0; i < sq.size(); i++) {
        FormBatch b; b.push_back(sq[i]); out.push_back(b);
        }
      return;
      }
    if (order == FORM_RINGS || order == FORM_BILLOW) {
      for (int16 ring = 0; ring <= 40; ring++) {
        FormBatch b;
        for (size_t i = 0; i < sq.size(); i++)
          if (dist(cx,cy,sq[i].x,sq[i].y) == ring)
            b.push_back(sq[i]);
        if (!b.empty())
          out.push_back(b);
        }
      return;
      }
    if (order == FORM_FALL) {
      size_t best = 0;   /* the center first: the square nearest it */
      for (size_t i = 1; i < sq.size(); i++)
        if (dist(cx,cy,sq[i].x,sq[i].y) < dist(cx,cy,sq[best].x,sq[best].y))
          best = i;
      const FormSq t = sq[0]; sq[0] = sq[best]; sq[best] = t;
      FormShuffle(sq, 1);
      }
    else if (order == FORM_SCATTER) {
      /* thrown outward: nearer squares tend to come first, with enough jitter that the order is scattered */
      std::vector<int> key(sq.size());
      for (size_t i = 0; i < sq.size(); i++)
        key[i] = dist(cx,cy,sq[i].x,sq[i].y) * 2 + cosmetic_random(5);
      for (size_t i = 1; i < sq.size(); i++)
        for (size_t j = i; j > 0 && key[j-1] > key[j]; j--) {
          const int kt = key[j]; key[j] = key[j-1]; key[j-1] = kt;
          const FormSq st = sq[j]; sq[j] = sq[j-1]; sq[j-1] = st;
          }
      }
    else
      FormShuffle(sq, 0);   /* FORM_POP, FORM_RISE */
    const size_t per = order == FORM_SCATTER ? 2 : 1;
    for (size_t i = 0; i < sq.size(); i += per) {
      FormBatch b;
      for (size_t k = i; k < i + per && k < sq.size(); k++)
        b.push_back(sq[k]);
      out.push_back(b);
      }
  }

static void FormTiming(int order, size_t nBatches, int &waitMs, int &holdMs)
  {
    const int n = nBatches ? (int)nBatches : 1;
    holdMs = 150;
    switch (order) {
      case FORM_RINGS:   waitMs = 90; break;
      case FORM_BILLOW:  waitMs = 110; holdMs = 250; break;
      case FORM_POP:     waitMs = max(8, min(60, 1000 / n)); break;
      case FORM_FALL:    waitMs = max(10, min(80, 1000 / n)); break;
      case FORM_CLUMP:
      case FORM_GROW:    waitMs = max(15, min(70, 1500 / n)); break;
      case FORM_SWEEP:   waitMs = max(30, min(80, 1200 / n)); break;
      case FORM_RISE:    waitMs = 250; holdMs = 250; break;   /* a corpse stands up about each quarter second */
      default:           waitMs = max(10, min(60, 700 / n)); break;   /* FORM_SCATTER */
      }
  }

/* The glyph a square of the formation draws: img as given, or, with colourSet (a cval), the fog colors of that set. */
static Glyph FormGlyph(Glyph img, int16 colourSet)
  {
    if (colourSet < 0)
      return img;
    return GLYPH_VALUE(GLYPH_ID_VALUE(img), colourSet >= 16 ?
        BlastColourSets[colourSet * 4 + 1 + cosmetic_random(3)] : colourSet);
  }

/* A caltrop trap throws its caltrops from the center of the trap: each flies, with the tool glyph, along a straight line to the
   square it lands on, two start at each step, and several are in the air at once. A landed caltrop shows the terrain's glyph.
   The test hook gets each flight step as phase -3 (n: which caltrop, xs/ys: where it is, drawn: its step) and each landing
   as an ordinary batch. */
static void FormationFling(Map &m, int order, int16 cx, int16 cy, int16 radius, const std::vector<FormBatch> &batches,
    Glyph img, rID terrain, int waitMs, int holdMs)
  {
    Player *pl = theGame->GetPlayer(0);
    Overlay &o = m.ov;
    struct Caltrop { int16 x, y; int len, launched; bool seen; };
    std::vector<Caltrop> c;
    std::vector<FormSq> landed;
    std::vector<Glyph> landedGlyph;
    int landings = 0;
    bool anyDrawn = false;
    const Glyph flying = GLYPH_TOOL | GLYPH_FORE(GREY);
    for (size_t b = 0; b < batches.size(); b++)
      for (size_t i = 0; i < batches[b].size(); i++) {
        Caltrop k = { batches[b][i].x, batches[b][i].y, 0, (int)b, false };
        k.len = max(1, max(abs(k.x - cx), abs(k.y - cy)));
        k.seen = PossiblyPause(T1,k.x,k.y,0);
        c.push_back(k);
        }
    if (c.empty())
      return;
    o.Activate();
    const int lastTick = (int)batches.size() + 6;
    for (int tick = 0; tick <= lastTick; tick++) {
      o.DeActivate();
      o.Activate();
      for (size_t i = 0; i < landed.size(); i++)
        o.AddGlyph(landed[i].x, landed[i].y, landedGlyph[i]);
      bool drew = false;
      for (size_t i = 0; i < c.size(); i++) {
        const int step = tick - c[i].launched + 1;   /* the first step is the tick after the launch */
        if (step < 1 || step > c[i].len)
          continue;
        const int16 x = (int16)(cx + (int)floor((double)(c[i].x - cx) * step / c[i].len + 0.5));
        const int16 y = (int16)(cy + (int)floor((double)(c[i].y - cy) * step / c[i].len + 0.5));
        if (FormationHook)
          FormationHook(order, -3, (int)i, &x, &y, flying, step - 1, cx, cy, radius, terrain);
        if (step == c[i].len) {   /* it lands */
          const int16 lx = c[i].x, ly = c[i].y;
          const bool show = c[i].seen && !m.FCreatureAt(lx,ly);
          if (show) {
            FormSq ls = { lx, ly };
            landed.push_back(ls);
            landedGlyph.push_back(img);
            o.AddGlyph(lx, ly, img);
            anyDrawn = true;
            }
          if (FormationHook)
            FormationHook(order, landings, 1, &lx, &ly, show ? img : 0, show ? 1 : 0, cx, cy, radius, terrain);
          landings++;
          }
        else if (c[i].seen) {
          o.AddGlyph(x, y, flying);
          drew = true;
          }
        }
      if (drew || tick < (int)batches.size()) {
        o.ShowGlyphs();
        pl->UpdateMap = 1;
        T1->ShowMap();
        T1->StopWatch((int16)waitMs);
        }
      }
    if (anyDrawn)
      T1->StopWatch((int16)holdMs);
    if (FormationHook)
      FormationHook(order, -1, landings, NULL, NULL, 0, anyDrawn ? 1 : 0, cx, cy, radius, terrain);
    o.DeActivate();
    if (anyDrawn)
      T1->ShowMap();
    if (FormationHook)
      FormationHook(order, -2, 0, NULL, NULL, 0, 0, cx, cy, radius, terrain);
  }

/* masked: every square of sq already carries a mask on the overlay (FormationMask: the glyph the screen shows now), and the game
   has written the squares since. Each batch takes the masks off, so the real terrain shows one batch at a time; the squares the
   game did not change have lost their masks and are not in sq. */
static void FormationPlay(Map &m, int order, int16 cx, int16 cy, int16 radius, const FormBatch &sq,
    Glyph img, int16 colourSet, rID terrain, bool clearAtEnd, bool masked = false, TEffect *glow = NULL)
  {
    Player *pl = theGame->GetPlayer(0);
    Overlay &o = m.ov;
    std::vector<FormBatch> batches;
    /* inc-jw0hw (Phase 6b): a wall whose effect glows lights each square from the batch that draws it; the light ends with the
       formation, and the terrain sweep that follows lights the same squares as its standing wall. */
    std::unique_ptr<EffectLight> glowFx;
    int waitMs, holdMs;
    bool anyDrawn = false;
    if (!pl || pl->Opt(OPT_ANIMATION) == 2 || sq.empty()) {
      if (masked)
        o.DeActivate();
      return;
      }
    FormationBatches(order, cx, cy, sq, batches);
    FormTiming(order, batches.size(), waitMs, holdMs);
    if (order == FORM_SCATTER) {
      FormationFling(m, order, cx, cy, radius, batches, img, terrain, waitMs, holdMs);
      return;
      }
    if (!masked)
      o.Activate();
    if (glow && !masked && EffectLightDecide(glow, 0).lit) {
      glowFx.reset(new EffectLight(&m, WHITE, EL_AREA, 0, glow));
      glowFx->Stand(true);
      }
    for (size_t b = 0; b < batches.size(); b++) {
      int16 xs[256], ys[256];
      int n = 0, drawn = 0;
      Glyph first = 0;
      for (size_t i = 0; i < batches[b].size() && n < 256; i++) {
        const int16 x = batches[b][i].x, y = batches[b][i].y;
        xs[n] = x; ys[n] = y; n++;
        if (masked) {
          if (!o.IsGlyphAt(x,y))
            continue;
          o.RemoveGlyph(x,y);
          m.Update(x,y);
          if (!drawn) first = order == FORM_RISE && m.FCreatureAt(x,y) ? m.FCreatureAt(x,y)->Image : m.At(x,y).Glyph;   /* a risen corpse shows the undead's glyph */
          drawn++;
          continue;
          }
        if (m.FCreatureAt(x,y) || !PossiblyPause(T1,x,y,0))
          continue;
        const Glyph g = FormGlyph(img, colourSet);
        o.AddGlyph(x,y,g);
        if (glowFx) glowFx->Light(x,y);
        if (!drawn) first = g;
        drawn++;
        }
      if (FormationHook)
        FormationHook(order, (int)b, n, xs, ys, first, drawn, cx, cy, radius, terrain);
      if (drawn) {
        o.ShowGlyphs();
        pl->UpdateMap = 1;
        T1->ShowMap();
        T1->StopWatch((int16)waitMs);
        anyDrawn = true;
        }
      }
    if (anyDrawn)
      T1->StopWatch((int16)holdMs);
    if (FormationHook)
      FormationHook(order, -1, (int)sq.size(), NULL, NULL, 0, anyDrawn ? 1 : 0, cx, cy, radius, terrain);
    o.DeActivate();
    if (anyDrawn && clearAtEnd)
      T1->ShowMap();
    if (FormationHook)
      FormationHook(order, -2, 0, NULL, NULL, 0, 0, cx, cy, radius, terrain);
  }

/* Would Magic::Terraform (src/Effects.cpp) write this square? The same test, so the formation shows the squares the game
   changes and no others. */
static bool TerraformApplies(Map &m, EffectValues *ev, int16 x, int16 y)
  {
    TTerrain *ct = TTER(m.TerrainAt(x,y));
    switch (ev->xval) {
      case TERRA_EMPTY: if (m.SolidAt(x,y) || m.FCreatureAt(x,y)) return false; break;
      case TERRA_ROCK: {
        const int i = ct->Material;
        if (i != MAT_GRANITE && i != MAT_MAGMA && i != MAT_QUARTZ && i != MAT_MINERAL) return false;
        if (!m.SolidAt(x,y)) return false;
        break; }
      case TERRA_ALL: break;
      case TERRA_FLOOR:
        if (m.SolidAt(x,y) || (GLYPH_ID_VALUE(m.At(x,y).Glyph) != GLYPH_FLOOR && GLYPH_ID_VALUE(m.At(x,y).Glyph) != GLYPH_FLOOR2))
          return false;
        break;
      case TERRA_OPEN: if (m.SolidAt(x,y)) return false; break;
      case TERRA_CLOSED: if (!m.SolidAt(x,y)) return false; break;
      case TERRA_WATER: if (!ct->HasFlag(TF_WATER)) return false; break;
      case TERRA_CHASM: if (ct->Material != MAT_EMPTYNESS) return false; break;
      case TERRA_BRIDGE:
        if (!m.FallAt(x,y) && !ct->HasFlag(TF_DEEP_LIQ)) return false;
        break;
      }
    return TTER(ev->rval) != ct;   /* Terraform writes nothing where the terrain already is the result */
  }

/* A fall (EF_FORM_FALL) shows only the squares the game really changes, and the game's own loop decides them: it writes the
   area in raster order and stops writing once the creature that sprang the trap has fallen off the map (a trapdoor), so the
   squares after that creature's keep their floor. FormationMask runs before the loop: it puts the glyph the screen shows now on
   every square the game may change, so the writes show nothing yet. FormationFinish runs after the loop: it takes the mask off
   the squares the game left alone, then off the changed squares one batch at a time, so the new terrain appears in the order. */
static struct {
  bool on; Map *m; int16 cx, cy, radius; rID terrain; FormBatch sq; std::vector<rID> before; bool rise;
  } gFormMask = { false, NULL, 0, 0, 0, 0, FormBatch(), std::vector<rID>(), false };

/* A corpse lies on the square. */
static bool CorpseAt(Map &m, int16 x, int16 y)
  {
    for (Thing *t = m.FirstAt(x,y); t; t = m.NextAt(x,y))
      if (t->isItem() && t->isType(T_CORPSE))
        return true;
    return false;
  }

static void FormationMask(Map &m, int16 cx, int16 cy, int16 radius, const FormBatch &sq, rID terrain)
  {
    Player *pl = theGame->GetPlayer(0);
    if (!pl || pl->Opt(OPT_ANIMATION) == 2)
      return;
    gFormMask.on = false; gFormMask.rise = false;
    gFormMask.sq.clear(); gFormMask.before.clear();
    m.ov.Activate();
    for (size_t i = 0; i < sq.size(); i++) {
      if (!PossiblyPause(T1,sq[i].x,sq[i].y,0))
        continue;
      m.ov.AddGlyph(sq[i].x, sq[i].y, T1->GetGlyph(sq[i].x, sq[i].y));
      gFormMask.sq.push_back(sq[i]);
      gFormMask.before.push_back(m.TerrainAt(sq[i].x, sq[i].y));
      }
    gFormMask.on = true; gFormMask.m = &m;
    gFormMask.cx = cx; gFormMask.cy = cy; gFormMask.radius = radius; gFormMask.terrain = terrain;
  }

static void FormationFinish()
  {
    if (!gFormMask.on)
      return;
    gFormMask.on = false;
    Map &m = *gFormMask.m;
    Player *pl = theGame->GetPlayer(0);
    FormBatch changed;
    for (size_t i = 0; i < gFormMask.sq.size(); i++) {
      const FormSq s = gFormMask.sq[i];
      if (gFormMask.rise ? (!CorpseAt(m, s.x, s.y) && m.FCreatureAt(s.x, s.y) != NULL)   /* the corpse is gone and a creature stands there */
          : (m.TerrainAt(s.x, s.y) == gFormMask.terrain && gFormMask.before[i] != gFormMask.terrain))
        changed.push_back(s);
      else if (pl && pl->m == &m) {
        m.ov.RemoveGlyph(s.x, s.y);   /* the game left this square alone: its mask shows what the screen showed */
        m.Update(s.x, s.y);
        }
      }
    if (!pl || pl->m != &m || changed.empty()) {
      m.ov.DeActivate();
      return;
      }
    FormationPlay(m, gFormMask.rise ? FORM_RISE : FORM_FALL, gFormMask.cx, gFormMask.cy, gFormMask.radius, changed, 0, -1, gFormMask.terrain, false, true);
  }

/* A globe with a formation order (EF_FORM_*): a terraform part draws its terrain's glyph on each square the game will
   change; any other part (a vapor trap) draws fog glyphs in its cval colors, and clears them at the end. */
static void FormationGlobe(EventInfo &e, int16 cx, int16 cy)
  {
    TEffect *te = TEFF(e.eID);
    Map *m = e.EActor->m;
    EffectValues *ev = e.EMagic;
    const bool terra = ev->eval == EA_TERRAFORM;
    Glyph img; int16 colourSet = -1;
    rID terrain = 0;
    FormBatch sq;
    if (terra) {
      TTerrain *tt = TTER(ev->rval);
      if (!ev->rval || !tt)
        return;
      terrain = ev->rval;
      img = tt->Type == T_TFEATURE ? TFEAT(ev->rval)->Image : tt->Image;
      }
    else {
      img = GLYPH_FOG;
      colourSet = ev->cval ? ev->cval : GREY;
      }
    for (int16 x = cx - e.vRadius; x <= cx + e.vRadius; x++)
      for (int16 y = cy - e.vRadius; y <= cy + e.vRadius; y++) {
        if (!m->InBounds(x,y) || dist(cx,cy,x,y) > e.vRadius)
          continue;
        if (terra ? !TerraformApplies(*m, ev, x, y) : m->At(x,y).Solid)
          continue;
        FormSq s = { x, y };
        sq.push_back(s);
        }
    if (terra && FormOrderOf(te) == FORM_FALL) {
      FormationMask(*m, cx, cy, (int16)e.vRadius, sq, terrain);   /* shown after the game's writes, over the squares it really changed */
      return;
      }
    FormationPlay(*m, FormOrderOf(te), cx, cy, (int16)e.vRadius, sq, img, colourSet, terrain, !terra);
  }

/* A field that makes a fog bank (FI_FOG, or EF_GLYPH_FOG) billows outward from its source before the field takes over. */
static void FormationFieldAt(Map *m, int16 tx, int16 ty, int16 radius, Glyph g)
  {
    FormBatch sq;
    if (!m || m->isGenerating() || !PossiblyPause(T1,tx,ty,0))
      return;
    for (int16 x = tx - radius; x <= tx + radius; x++)
      for (int16 y = ty - radius; y <= ty + radius; y++)
        if (m->InBounds(x,y) && dist(tx,ty,x,y) <= radius && !m->At(x,y).Solid) {
          FormSq s = { x, y };
          sq.push_back(s);
          }
    FormationPlay(*m, FORM_BILLOW, tx, ty, radius, sq, g, -1, 0, false);
  }

static void FormationField(EventInfo &e, int16 tx, int16 ty, Glyph g)
  {
    FormationFieldAt(e.EActor->m, tx, ty, (int16)e.vRadius, g);
  }

/* inc-jw0hw: a script that makes a fog field itself (a thunderbeast's own cloud, lib/mon1.irh) calls Map::NewField. Map::NewField
   calls this for an FI_FOG field, so the cloud billows as a cast fog does. AField sets the suppression: it has already billowed
   its own fog, and Creature::PlaceAt (src/Display.cpp) sets it while it re-creates the fields a creature carries to a new level. */
int FormationFieldSuppress = 0;
void FormationScriptFog(Map *m, int16 x, int16 y, int16 radius, Glyph g)
  {
    Player *pl = theGame->GetPlayer(0);
    if (FormationFieldSuppress || !m || m->isGenerating() || !pl || pl->m != m)
      return;
    FormationFieldAt(m, x, y, radius, g);
  }

/* A barrier (AR_BARRIER) with a formation order: its line forms in that order before the game writes it. The line is the one
   Magic::ABarrier walks: the square in front of the caster, then outward both ways along the line until a solid square. A
   terraform wall draws its terrain's glyph where Terraform would write it; a wall of doors draws a door on every open square.
   Sweep order runs from the far end of one side to the far end of the other; rings and billow run outward from the middle.
   Returns true when a formation played. */
static bool FormationBarrier(EventInfo &e, int16 sx, int16 sy)
  {
    TEffect *te = TEFF(e.eID);
    Map *m = e.EActor->m;
    EffectValues *ev = e.EMagic;
    const int order = FormOrderOf(te);
    const bool terra = ev->eval == EA_TERRAFORM;
    Glyph img; rID terrain = 0;
    if (!order || !m || m->isGenerating() || !PossiblyPause(T1,sx,sy,0))
      return false;
    if (terra) {
      TTerrain *tt = TTER(ev->rval);
      if (!ev->rval || !tt)
        return false;
      terrain = ev->rval;
      img = tt->Type == T_TFEATURE ? TFEAT(ev->rval)->Image : tt->Image;
      }
    else
      img = GLYPH_VALUE((e.EDir == NORTH || e.EDir == SOUTH) ? GLYPH_HDOOR : GLYPH_VDOOR, BROWN);
    /* the line: side 1 runs the way ABarrier's first walker goes, side 2 the other; each stops at a solid square */
    FormBatch side1, side2, sq;
    for (int16 x = sx, y = sy; m->InBounds(x,y) && !m->SolidAt(x,y); x += DirY[e.EDir], y += DirX[e.EDir]) {
      FormSq s = { x, y };
      side1.push_back(s);
      }
    for (int16 x = sx - DirY[e.EDir], y = sy - DirX[e.EDir]; m->InBounds(x,y) && !m->SolidAt(x,y);
         x -= DirY[e.EDir], y -= DirX[e.EDir]) {
      FormSq s = { x, y };
      side2.push_back(s);
      }
    for (size_t i = side2.size(); i > 0; i--)
      sq.push_back(side2[i-1]);
    for (size_t i = 0; i < side1.size(); i++)
      sq.push_back(side1[i]);
    if (terra) {
      FormBatch kept;
      for (size_t i = 0; i < sq.size(); i++)
        if (TerraformApplies(*m, ev, sq[i].x, sq[i].y))
          kept.push_back(sq[i]);
      sq = kept;
      }
    if (sq.empty())
      return false;
    const int16 radius = (int16)max(side1.size(), side2.size());
    FormationPlay(*m, order, sx, sy, radius, sq, img, -1, terrain, false, false, terra ? te : NULL);
    return true;
  }

/* inc-jw0hw: a pillar falls from the top of the view onto a square: a short streak of glyphs with a point of light on its head.
   The light ends when the pillar lands. */
static void PillarFall(Map &m, EventInfo &e, TEffect *te, int16 Color, int16 tx, int16 ty)
  {
    Overlay &o = m.ov;
    const int16 top = max((int16)0, (int16)T1->OffsetY());
    if (ty < top || !PossiblyPause(T1,tx,ty,0))
      return;
    std::unique_ptr<EffectLight> fx(new EffectLight(&m, Color, EL_MISSILE, e.DType, te));
    o.Activate();
    for (int16 y = top; y <= ty; y++) {
      Glyph head = 0;
      for (int16 k = 0; k < 3 && y - k >= top; k++) {
        const Glyph g = (k ? '|' : GLYPH_BLAST) | GLYPH_FORE(BlastColourSets[Color * 4 + (k ? 1 + random(3) : 0)]);
        o.AddGlyph(tx, y - k, g);
        if (!k) head = g;
        }
      o.ShowGlyphs();
      fx->MoveTo(tx, y);
      fx->Refresh();
      if (EffectStepHook) EffectStepHook(ES_PILLAR, tx, y, head);
      fx->Wait(35);
      o.DeActivate();
      o.Activate();
      }
    fx->End();
    fx.reset();
    o.DeActivate();
    T1->ShowMap();
  }

/* inc-jw0hw (Phase 5): one victim's motion. The creature at (x, y) shakes for `ms`, as the earth bites it. The player must see the
   square. The SDL build moves the pixels (MotionStart, inc/EffectLight.h); the text terminal only waits. */
static void MotionPlayOne(int16 x, int16 y, uint8 mode, int16 ms)
  {
    if (!PossiblyPause(T1,x,y,0))
      return;
    const uint8 md = mode;
    MotionStart(&x, &y, &md, 1);
    T1->StopWatch(ms);
    MotionStop();
    T1->RefreshMap();
    T1->Update();
  }

/* inc-jw0hw (Phase 5): spores. A spreader's attack (Creature::Damage, AD_POIS, src/Fight.cpp) whose poison carries EF_SPORES blasts them: they fly from the spreader in every direction, like arrows, each drawn with the glyph of its flight's
   direction: '-' along a row, '|' along a column, '\\' and '/' on the diagonals. Eight flights follow the compass lines to
   SPORE_RANGE squares or the first solid square, and one more flies to the victim. Several are in the air at once, each at its own
   square in turn; a creature's square keeps its glyph. No light: spores are material. The test hook gets each glyph that shows. */
// no-family
static const int SPORE_RANGE = 4;
// end no-family
void (*SporeHook)(int id, int step, int16 x, int16 y, int16 dx, int16 dy, Glyph g) = NULL;

static int SporeChar(int dx, int dy)
  {
    const int ax = abs(dx), ay = abs(dy);
    if (ay * 2 <= ax) return '-';
    if (ax * 2 <= ay) return '|';
    return (dx > 0) == (dy > 0) ? '\\' : '/';
  }

void SporeBlast(Map &m, Thing *from, Thing *victim)
  {
    Player *pl = theGame->GetPlayer(0);
    if (!pl || pl->Opt(OPT_ANIMATION) == 2 || !from || from->m != &m)
      return;
    struct Flight { std::vector<FormSq> sq; int16 dx, dy; Glyph g; };
    std::vector<Flight> fl;
    static const int DX[8] = { 1, 1, 0, -1, -1, -1, 0, 1 }, DY[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
    for (int d = 0; d < 8; d++) {
      Flight f; f.dx = (int16)DX[d]; f.dy = (int16)DY[d];
      f.g = GLYPH_VALUE(SporeChar(f.dx, f.dy), GREEN);
      for (int i = 1; i <= SPORE_RANGE; i++) {
        const int16 x = (int16)(from->x + DX[d] * i), y = (int16)(from->y + DY[d] * i);
        if (!m.InBounds(x,y) || m.SolidAt(x,y))
          break;
        FormSq q = { x, y }; f.sq.push_back(q);
        }
      if (!f.sq.empty()) fl.push_back(f);
      }
    if (victim && victim->m == &m && victim != from) {   /* the flight to the victim, along the straight line to it */
      Flight f; f.dx = (int16)(victim->x - from->x); f.dy = (int16)(victim->y - from->y);
      f.g = GLYPH_VALUE(SporeChar(f.dx, f.dy), GREEN);
      const int n = max(abs(f.dx), abs(f.dy));
      for (int i = 1; i <= n; i++) {
        const int16 x = (int16)(from->x + (int)floor((double)f.dx * i / n + 0.5));
        const int16 y = (int16)(from->y + (int)floor((double)f.dy * i / n + 0.5));
        if (!m.InBounds(x,y) || m.SolidAt(x,y))
          break;
        FormSq q = { x, y }; f.sq.push_back(q);
        }
      if (!f.sq.empty()) fl.push_back(f);
      }
    if (fl.empty() || !PossiblyPause(T1,from->x,from->y,0))
      return;
    Overlay &o = m.ov;
    size_t longest = 0;
    for (size_t k = 0; k < fl.size(); k++)
      longest = max(longest, fl[k].sq.size());
    o.Activate();
    for (size_t step = 0; step < longest; step++) {
      o.DeActivate();
      o.Activate();
      for (size_t k = 0; k < fl.size(); k++) {
        if (step >= fl[k].sq.size())
          continue;
        const int16 x = fl[k].sq[step].x, y = fl[k].sq[step].y;
        const bool shown = !m.FCreatureAt(x,y) && PossiblyPause(T1,x,y,0);
        if (shown)
          o.AddGlyph(x, y, fl[k].g);
        if (SporeHook)   /* glyph 0: the flight is on this square, but a creature stands there and keeps its glyph */
          SporeHook((int)k, (int)step, x, y, fl[k].dx, fl[k].dy, shown ? fl[k].g : 0);
        }
      o.ShowGlyphs();
      pl->UpdateMap = 1;
      T1->ShowMap();
      T1->StopWatch(60);
      }
    o.DeActivate();
    T1->ShowMap();
  }

/* inc-jw0hw: a thrown item flies from the thrower to the square it lands on. ponytail: one glyph (the tool glyph) for every thrown
   effect; the item is gone by the time its script runs, so it names no image. Upgrade: an image field on the effect. */
static void ThrownFlight(Map &m, EventInfo &e, int16 tx, int16 ty)
  {
    Overlay &o = m.ov;
    const int16 sx = e.EActor->x, sy = e.EActor->y;
    const int n = max(abs(tx - sx), abs(ty - sy));
    if (n < 1 || !PossiblyPause(T1,tx,ty,0))
      return;
    const Glyph g = GLYPH_TOOL | GLYPH_FORE(BROWN);
    o.Activate();
    for (int i = 1; i <= n; i++) {
      const int16 x = (int16)(sx + (int)floor((double)(tx - sx) * i / n + 0.5));
      const int16 y = (int16)(sy + (int)floor((double)(ty - sy) * i / n + 0.5));
      if (m.At(x,y).Solid)
        break;
      o.AddGlyph(x, y, g);
      if (EffectStepHook) EffectStepHook(ES_THROWN, x, y, g);
      o.ShowGlyphs();
      T1->StopWatch(35);
      o.DeActivate();
      o.Activate();
      }
    o.DeActivate();
    T1->ShowMap();
  }

/* inc-jw0hw: where a trap's dart comes from. The squares of the flight, the source first and the square next to the victim
   last, in a straight line from the nearest wall: a flight of 1 to 3 squares. With no wall within 3 squares the flight
   starts 3 squares away, toward the nearest wall. Returns the count, and the direction the dart flies in dxs, dys. */
int DartFlightPlan(Map *m, int16 vx, int16 vy, int16 *px, int16 *py, int max_n, int16 *dxs, int16 *dys)
  {
    /* north, east, south, west, then the diagonals: at one distance a straight wall wins */
    static const int8 DX[8] = { 0, 1, 0, -1, 1, 1, -1, -1 }, DY[8] = { -1, 0, 1, 0, -1, 1, 1, -1 };
    int dir = 0, wall = 3;
    bool found = false;
    for (int d = 1; d <= 60 && !found; d++)
      for (int k = 0; k < 8 && !found; k++) {
        const int x = vx + DX[k] * d, y = vy + DY[k] * d;
        if (!m->InBounds(x,y) || m->At(x,y).Solid) {
          dir = k; wall = d; found = true;
          }
        }
    const int len = min(wall, 3);
    int n = 0;
    for (int d = len; d >= 1 && n < max_n; d--) {
      px[n] = (int16)(vx + DX[dir] * d); py[n] = (int16)(vy + DY[dir] * d);
      n++;
      }
    if (dxs) *dxs = -DX[dir];
    if (dys) *dys = -DY[dir];
    return n;
  }

/* inc-jw0hw: a trap's dart flies the plan's squares to the victim, with the thrown-weapon glyph and no light. */
static void DartFlight(Map &m, int16 vx, int16 vy)
  {
    int16 px[3], py[3], ddx = 0, ddy = 0;
    if (!PossiblyPause(T1,vx,vy,0))
      return;
    const int n = DartFlightPlan(&m, vx, vy, px, py, 3, &ddx, &ddy);
    const rID dartR = FIND("dart");
    const Glyph col = dartR ? (TITEM(dartR)->Image & GLYPH_COLOUR_MASK) : GLYPH_FORE(GREEN);
    Glyph g;
    if (ddx == 0) g = ddy < 0 ? GLYPH_ARROW_UP : GLYPH_ARROW_DOWN;
    else if (ddy == 0) g = ddx > 0 ? GLYPH_ARROW_RIGHT : GLYPH_ARROW_LEFT;
    else g = ((ddx < 0) == (ddy < 0)) ? '\\' : '/';
    g |= col;
    Overlay &o = m.ov;
    o.Activate();
    for (int i = 0; i < n; i++) {
      o.AddGlyph(px[i], py[i], g);
      if (EffectStepHook) EffectStepHook(ES_DART, px[i], py[i], g);
      o.ShowGlyphs();
      T1->StopWatch(35);
      o.DeActivate();
      o.Activate();
      }
    o.DeActivate();
    T1->ShowMap();
  }

  EvReturn Magic::MagicEvent(EventInfo &e) {
      EvReturn r; Thing *t; int16 i;
      bool FieldDone = false,
          TransmutePromptDone = false;
      TEffect *te = TEFF(e.eID);

      /* Let's work out illusionary magic later. */
      if (e.EActor->isIllusion() || (e.EItem && e.EItem->isIllusion()))
          return ABORT; 

      r = NOTHING;

      /* fjm Mar 2006: removed something for "pseudo-effects" here
      because efNum wasn't being set properly. It should be set
      to 0 at the start of EV_EFFECT, which iterates through the
      whole Effect, right? If you change this, verify that the
      dragonshield doesn't fire when you equip it. */
      e.efNum = 0;

      /* Cases with magical throwing items (i.e., Javelin of Lightning),
      where we have it in Item2 and want it in Item for the Effect. */
      if (e.EItem2 && !e.EItem)
          e.EItem = e.EItem2;

      if (e.isActivation && e.EActor->m->FieldAt(e.EActor->x,e.EActor->y,FI_SILENCE)) {
          e.EActor->IPrint("You cannot speak command words in fields of magical silence.");
          return ABORT;
      }

      if (e.eID == 0 || (e.EItem && e.EItem->HasStati(DISPELLED))) {
Nothing:
          if (e.isWield || e.isRemove || e.isEnter || e.isLeave)
              return DONE;

          switch(random(4)) {
          case 0:e.EActor->IPrint("Nothing happens.");break;
          case 1:e.EActor->IPrint("There's no effect.");break;
          case 2:e.EActor->IPrint("It doesn't do anything.");break;
          case 3:e.EActor->IPrint("Nothing unusual occurs.");break;
          }
          return DONE;
      }

      if (e.MM & MM_TRANSMUTE)
          do {
              e.Transmute = e.EActor->ChoicePrompt("Fire, Cold, Acid, Lightning, Poison or Sonic damage?", "fcalps", "fcalps"[random(6)]);
          } while (e.Transmute == -1);

      {
          uint16 align = 0;
          if (TEFF(e.eID)->HasFlag(EF_EVIL))
              align |= AL_NONGOOD;
          if (TEFF(e.eID)->HasFlag(EF_CHAOTIC))
              align |= AL_NONLAWFUL;
          if (TEFF(e.eID)->HasFlag(EF_LAWFUL))
              align |= AL_NONCHAOTIC;
          if (align && !(e.isTrap && e.isActOfGod))
              e.EActor->AlignedAct(align,1,"using aligned magic");
      }

      if (!e.isActivation && !e.isWield && !e.isRemove && !e.isEnter && !e.isLeave) {
          e.Event = MSG_CAST;
          te->Event(e,e.eID);
          e.Event = EV_EFFECT;
      }

      /* upstream: activation ignored the source square's light on Win32 too;
         Reasoned, inc-tek.8.8, NOT sent. */
      if (e.isActivation && te && te->HasFlag(EF_NEEDS_DARK) &&
          e.EActor && e.EActor->m &&
          e.EActor->m->LightAt(e.EActor->x, e.EActor->y)) {
          e.EActor->IDPrint("There are no shadows here to step into.",
                            "Nothing happens.", e.eID);
          return ABORT;
      }

      if (e.isActivation && (e.EItem && e.EItem->isItem()))
          if (te->HasFlag(EF_3PERDAY) || te->HasFlag(EF_7PERDAY) || te->HasFlag(EF_1PERDAY)) {
              if (te->HasFlag(EF_1PERDAY) && e.EItem->GetCharges() >= 1)
                  goto Nothing;
              if (te->HasFlag(EF_3PERDAY) && e.EItem->GetCharges() >= 3)
                  goto Nothing;
              if (te->HasFlag(EF_7PERDAY) && e.EItem->GetCharges() >= 7)
                  goto Nothing;

              e.EItem->SetCharges(e.EItem->GetCharges()+1);
          }

      if (te->HasFlag(EF_SOUND) && e.EMap) {
          if (e.EMap->FieldAt(e.EActor->x,e.EActor->y,FI_SILENCE)) {
              e.EActor->IDPrint("The magical silence negates your <Res>.",
                  "Nothing happens.", e.eID);
              return ABORT;
          }

          MapIterate(e.EMap,t,i)
              if (t->isCreature() && e.EActor->DistFrom(t) <= 30)
                  if (t->HasStati(SINGING) && !e.EMap->FieldAt(e.EActor->x,e.EActor->y,FI_SILENCE))
                      if (t->GetStati(SINGING)->Val == BARD_COUNTER) {
                          ((Creature*)t)->IDPrint("Your singing negates the effect.",
                              "The <Obj>'s singing negates the effect.",t);
                          return ABORT;
                      }
      }


      LastBolt.valid = false;   /* inc-jw0hw: a ball takes only the bolt of its own effect */
      while (e.EMagic = te->Vals(e.efNum)) {
//SkipLoop:

          CalcEffect(e);

          e.isFirstBlastXY = true;

          if (e.isActivation != te->HasFlag(EF_ACTIVATE+min(e.efNum,4)))
              { e.efNum++; continue; }

          if (te->HasFlag(EF_PERIODIC) && !e.isPeriodic) {                                         
              if (e.isWield || e.isEnter)
                  e.EActor->GainPermStati(PERIODIC, e.isWield ? e.EItem : NULL,SS_ITEM,e.EMagic->lval,0,e.eID);
              else if (e.isRemove || e.isLeave)
                  e.EActor->RemoveStati(PERIODIC, SS_ITEM, -1, -1, e.isItem ? e.EItem : NULL);
              else
                  e.EActor->GainTempStati(PERIODIC, e.isItem ? e.EItem : NULL,e.vDuration,SS_ITEM, e.EMagic->lval,0,e.eID);
              { e.efNum++; continue; }
          }

          if (e.isWield || e.isRemove || e.isEnter || e.isLeave)
              if (e.EMagic->eval != EA_GRANT)
                  if (e.EMagic->aval != AR_MFIELD) {
                    e.efNum++;
                    continue;
                  }

          e.Dmg = e.EMagic->pval.LevelAdjust(e.vCasterLev,((e.EItem && e.EItem->isItem())) ? e.EItem->GetPlus() : 0);

          if (e.isSpell || (e.isItem && e.EItem->isType(T_SCROLL))) { 
              if (e.EMagic->eval == EA_BLAST || e.EMagic->eval == EA_DRAIN) {
                  if (e.EMagic->xval <= 16) /* i.e., hit point damage */
                      e.Dmg.Bonus += e.EActor->SpellDmgBonus(e.eID); 
              } else if (e.EMagic->eval == EA_INFLICT) {
                  if (IsAdjustStati(e.EMagic->xval) && e.EMagic->yval == A_ARM)
                      e.Dmg.Bonus += e.EActor->SpellDmgBonus(e.eID); 
              }
          }

          // ww: this looks very suspicious to me: you can't tell the
          // difference between a self hit and aiming a fireball at some floor
          // to hit some nearby monsters ... so I'll add the EXVal check
          if (!e.EVictim && e.EXVal <= 0) {
              /* isDir and isLoc matter more than the fallback itself: the
                 caster is only really the victim when neither is set, since
                 ABallBeamBolt takes its self-hit shortcut on exactly that
                 condition. A player aiming with the cursor trips the fallback
                 too, and his bolt still flies. */
              SelfAimProbe("selfaim actor=%lu kind=%s effect=%s attack=%d "
                  "dir=%d loc=%d\n",
                  (unsigned long)(e.EActor ? e.EActor->myHandle : 0),
                  (e.EActor && e.EActor->isMonster()) ? "monster" : "other",
                  NAME(e.eID),
                  (e.eID && (TEFF(e.eID)->Purpose & EP_ATTACK)) ? 1 : 0,
                  e.isDir ? 1 : 0, e.isLoc ? 1 : 0);
              e.EVictim = e.EActor;
          }

          r = te->Event(e,e.eID,0);

          switch(r) {
          case NOTHING: break;
          case DONE:    goto NextSegment;
          case ABORT:   return ABORT;
          }

          if (e.EMagic->eval == EA_HEALING && e.EMagic->xval & HEAL_HP && e.EMagic->aval == AR_NONE) {
              Creature *cr, *cr2, *ot; bool isPhoenix; int16 i;
              isPhoenix = false;
              /* Optimization -- only PCs sing! */
              cr = theGame->GetPlayer(0);
              if (cr && cr->HasStati(SINGING))
                  if (cr->GetStatiVal(SINGING) == BARD_PHOENIX)
                      if (cr->isFriendlyTo(e.EActor))
                          if (cr->DistFrom(e.EActor) <= cr->SkillLevel(SK_PERFORM)+2)
                              isPhoenix = true;

              if (isPhoenix) { 
                  ot = e.EVictim;
                  MapIterate(e.EMap,cr2,i)
                      if (cr2->isCreature() && cr2->isFriendlyTo(e.EActor) &&
                          cr2->DistFrom(cr) <= cr->SkillLevel(SK_PERFORM)+2)
                          if (cr2 == e.EActor ||
                              !e.EActor->m->FieldAt(cr2->x,cr2->y,FI_SILENCE))
                          {
                              e.EVictim = cr2;
                              ReThrow(EV_MAGIC_STRIKE,e);
                          }
                          e.EVictim = ot;
                          return DONE;
              }
          }

          switch(e.EMagic->aval) {
          case AR_BOLT:
          case AR_BEAM:
          case AR_BREATH:
          case AR_RAY:
          case AR_CHAIN:
          case AR_BALL:
          case AR_BURST:
          case AR_CONE:
              e.EActor->Reveal(true);
              // r = ABolt(e); break;
              r = ABallBeamBolt(e); break;
          case AR_TOUCH:
              r = ATouch(e); break;
          case AR_FIELD:
          case AR_MFIELD:
              /* We only ever want to create one field per effect, even if
              that effect has a whole slew of EffectValues. */
              /* The logic of the isActivbation thing is this: when a field
              has a continual effect, we use the isActivation flag to
              signify its heartbeat (i.e., damage from Summon Swarm).
              In this case, e.EItem will be NULL. If we're activing an
              item that produces a field (Horn of Fog), e.EItem will not
              be NULL, so we go to AField(). */
              if ((e.isActivation && !e.EItem && (e.EMagic->rval & FI_CONTINUAL)) || e.isEnter || e.isLeave)
                  r = ReThrow(EV_MAGIC_STRIKE,e);
              else if (!FieldDone) {
                  FieldDone = true;
                  r = AField(e); 
              }
              break;
          case AR_BARRIER:
              e.EActor->Reveal(true);
              r = ABarrier(e); break;
          case AR_GLOBE:
              /* Globes don't *inherently* give away your pos. */
              r = AGlobe(e); break;
          case AR_NONE:
              /* inc-jw0hw: a targeted blast with no stroke shows only the target flash. */
              if (e.EMagic->eval == EA_BLAST && e.EVictim && e.EVictim->isCreature()) {
                  Thing *stroke = e.EVictim;
                  /* inc-jw0hw: a dart trap's dart flies from the wall; a pillar trap's pillar falls and bursts around the victim. */
                  if (te->HasFlag(EF_DART))
                      DartFlight(*e.EMap, e.EVictim->x, e.EVictim->y);
                  if (te->HasFlag(EF_PILLAR)) {
                      PillarFall(*e.EMap, e, te, e.EMagic->cval, e.EVictim->x, e.EVictim->y);
                      EffectLight burst(e.EMap, e.EMagic->cval, EL_AREA, e.DType, te);
                      BurstRings(*e.EMap, te, burst, e.EVictim->x, e.EVictim->y, 1, e.EMagic->cval);
                      burst.Tail();
                      burst.End();
                  }
                  EffectLight::FlashStruck(e.EMap, e.EMagic->cval, EL_MISSILE,
                      e.DType, te, &stroke, 1);
                  /* inc-jw0hw (Phase 5): the earth bites its victim, who shakes */
                  if (te->HasFlag(EF_SHAKE_VICTIM))
                      MotionPlayOne(e.EVictim->x, e.EVictim->y, MOT_SHAKE, e.EActor && e.EActor->isPlayer() ? 750 : 250);
              }
              r = ReThrow(EV_MAGIC_STRIKE,e); 
              break;
          case AR_POISON:
              if (e.EVictim->ResistLevel(AD_TOXI)!=-1)
                  if (isTarget(e,e.EVictim))
                      r = ReThrow(EV_MAGIC_STRIKE,e);
              break;
          case AR_DISEASE:
              if (e.EVictim->ResistLevel(AD_DISE)!=-1)
                  if (isTarget(e,e.EVictim))
                      r = ReThrow(EV_MAGIC_STRIKE,e);
              break;
          default:
              Error("Unknown aval in effect (aval %d, effect %s)!",
                  e.EMagic->aval,(const char*)NAME(e.eID));
              return ABORT;
          }

          if (e.efNum == -1) /* Pseudo-effects */
              return DONE;

          while(te->Vals(e.efNum+1) && 
              (te->Vals(e.efNum+1)->aval == te->Vals(e.efNum)->aval))
              e.efNum++;

          if (r == ERROR || r == ABORT)
              return r;
NextSegment:
          e.efNum++;
      }

      if (e.EMap)
          e.EMap->PrintQueue(QUEUE_DAMAGE_MSG);    

      if (e.doVUpdate && e.EActor && e.EActor->m)
          e.EActor->m->VUpdate(e.EActor->x,e.EActor->y);

      if (!e.isSomething && !(r == DONE) && !FieldDone)
          goto Nothing;
      return r;
}

/* inc-30ps: the cover-and-band rule ("The rule", docs/specs/2026-09-21-
   line-of-fire-spec.md), shared with Creature::RAttack (src/Fight.cpp) so
   an arrow and a spell bolt cannot drift onto two different rules for the
   same event. Definitions live there; LOFSquare must match that
   definition member-for-member, the same way the extern declarations
   below match their real signatures. */
const int16 LOFMaxSquareMembers = 16;
struct LOFSquare {
    Thing *member[LOFMaxSquareMembers];
    int16 count;
};
extern Thing *LineOfFireBand(const LOFSquare squares[], int16 N, int8 D,
    int16 total);
extern int8 LineOfFireCoverPenalty(int16 N);
extern void LOFSetLastVHit(int8 v);
extern void LOFSetLastDmg(const Dice &d, int8 dtype);

EvReturn Magic::MagicStrike(EventInfo &e) {
    int8 first_efNum = e.efNum;
    uint32 save_fl;
    bool nonPartialSave = false;
    Creature *c;
    EvReturn r;
    Item *it;
    TEffect *te = TEFF(e.eID);

    if (te->HasFlag(EF_ATTACK) && e.AType != A_SPEL) {
        e.AType   = A_SPEL;
        /* This is a kludge to represent the fact that we can't get
        Base Attack Bonus easily -- it should be the character's
        BAB that's applied here. */
        e.vHit    = (int8)e.EActor->GetBAB(S_ARCHERY);

        /* inc-30ps rework: a bolt, ray or projected touch spell (item 6 --
           MM_PROJECT carries aval==AR_TOUCH, so it needs naming here
           explicitly or it is unblockable and takes no cover penalty at
           all) must know how many bodies stand in its way before it
           rolls, so the cover-adjusted defence is ready for the one roll
           this rule allows. Reuse PredictVictimsOfBallBeamBolt's own walk
           rather than write a third copy of the line-walk geometry
           Creature::RAttack and Magic::ABallBeamBolt each already have;
           manageOverlay=false because this call is reentrant, from inside
           ABallBeamBolt's own already-active overlay region (item 7).
           isBeam mirrors ABallBeamBolt's own dispatch table exactly (a ray
           and a projected touch spell are both beams there) so the cover
           count walks the same squares the real shot does. Anything else
           with EF_ATTACK (an unprojected touch spell, for instance) has no
           line to walk, so lofCount stays 0 and nothing here changes for
           it. */
        LOFSquare squares[128]; int16 lofCount = 0;
        if (!e.EMagic)
            e.EMagic = &TEFF(e.eID)->ef;
        const bool isProjectedTouch = (e.MM & MM_PROJECT) != 0;
        if (e.EVictim && !e.isNAttack && e.EMagic &&
            (e.EMagic->aval == AR_BOLT || e.EMagic->aval == AR_RAY ||
             isProjectedTouch)) {
            const bool wasBeam = isProjectedTouch ||
                e.EMagic->aval == AR_BEAM || e.EMagic->aval == AR_RAY;
            Creature *lofVictims[1024]; int16 lofNumVic = 0;
            PredictVictimsOfBallBeamBolt(e, wasBeam,
                e.EMagic->aval == AR_BALL, false, lofVictims, lofNumVic,
                false);
            if (lofNumVic && lofVictims[lofNumVic-1] == e.EVictim)
                lofCount = lofNumVic - 1;
            if (lofCount > 128) /* item 5: clamp, matching Fight.cpp */
                lofCount = 128;
            /* Rebuild each recorded square's full membership (contents-
               chain order) for the save walk -- the predictor's own
               output is heads only. Nothing moves the map between that
               call and this one, so re-querying it here is safe. */
            for (int16 i = 0; i < lofCount; i++) {
                Thing *head = lofVictims[i];
                LOFSquare &sq = squares[i];
                sq.count = 0;
                Creature *cr;
                for (cr = e.EActor->m->FCreatureAt(head->x, head->y);
                     cr && sq.count < LOFMaxSquareMembers;
                     cr = e.EActor->m->NCreatureAt(head->x, head->y))
                    sq.member[sq.count++] = cr;
            }
        }

        /* inc-30ps phase 1/3: a spell's ranged touch attack rolls against
           TouchDef (A_DEF less BONUS_ARMOUR and BONUS_SHIELD, src/Values.
           cpp:1491/:1526), not the full A_DEF -- see "Touch defence" --
           plus 4 per recorded square of cover, same as an arrow. */
        int8 D = (int8)e.EVictim->TouchDef;
        e.vDef    = (int8)(D + LineOfFireCoverPenalty(lofCount));
        e.vThreat = 20;
        r = ReThrow(EV_STRIKE,e);
        /* e is passed through Strike by reference, so e.vHit here already
           carries every modifier the roll compared against e.vDef --
           stashed for LOFSpellProbe's calibration shot, which is called
           through DoHits' own per-target eCopy (Magic.cpp) and so cannot
           read this e directly. See the comment on LOFSetLastVHit,
           src/Fight.cpp. */
        LOFSetLastVHit(e.vHit);

        /* inc-30ps rework, item 2: gate the band on an arithmetic miss,
           never on !e.isHit -- a non-arithmetic miss (e.isWildMiss:
           displacement/blur and the rest, see Creature::RAttack) leaves
           the whole line alone regardless of total; total < e.vDef
           excludes FLAWLESS_DODGE and vRideCheck the same way RAttack's
           own gate does (see the comment there): both can only clear
           isHit when total already reached e.vDef. FLAWLESS_DODGE's own
           gate (src/Fight.cpp:5249) now excludes a bare natural 20 as
           well as requiring e.isHit (ruled 2026-09-22: a nat 20 always
           hits and Flawless Dodge cannot stop it), so the only isHit it
           can still revert is one that reached e.vDef by arithmetic. On a
           genuine arithmetic miss, the band names a square and a Reflex
           save inside it decides who is hit (item 1); land that on a
           COPY, without a second roll -- e.AType is already A_SPEL, so
           this re-entry skips straight past this branch to the effect
           application below, the same way Creature::RAttack's own
           redirect (src/Fight.cpp) lands an already-decided hit. The
           original e stays a genuine miss against the chosen target;
           Creature::Strike has already printed that message. Spell damage
           is not size-scaled the way a weapon's is (item 3 does not apply
           here), so no damage recompute is needed for the new victim. */
        if (!e.isHit && lofCount > 0) {
            int16 total = e.vHit + e.vRoll;
            if (!e.isWildMiss && total < e.vDef) {
                Thing *bandVictim = LineOfFireBand(squares, lofCount, D, total);
                if (bandVictim) {
                    EventInfo re2 = e;
                    re2.ETarget = bandVictim;
                    re2.EVictim = (Creature*)bandVictim;
                    re2.isHit   = true;
                    ReThrow(EV_MAGIC_STRIKE, re2);
                }
            }
        }
        return r;
    }

    e.Resist = false;
    e.Immune = false;
    /* Kludge to prevent multiple EV_MAGIC_HIT messages for one target; see Resource::Event. */
    e.MHMessageDone = false;
    e.BlastMessageDone = false;

    // inc-w91w: an empty remote square has no victim, before the common fallback.
    if (e.remoteTrapID && !e.ETarget)
        return NOTHING;

    /* At this point we need to have one concrete target that we are effecting, even if it's the caster. Thus, ensure that we have a valid EVictim. */
    if (!e.ETarget)
        e.ETarget = e.EActor;

    if (e.eID && TEFF(e.eID)->HasFlag(EF_GAZE)) {
        if (e.EVictim->HasStati(GAZE_REFLECTION,GR_IMMUNE))
            e.Immune = true;
        else if (e.EVictim->HasStati(GAZE_REFLECTION,GR_REFLECT)) {
            // upstream: both tags must reuse the sole argument; base string and formatter misbehave on Win32 with the
            // original typedefs too. Observed: reverted, __XPrint logs "parameter mismatch ... Subject=0", then SIGBUS
            // in Thing::IDPrint, headless exit 138; tools/check_gaze_reflect_message.sh. inc-upw.30; not sent to rmtew.
            e.EActor->IDPrint("Your gaze is reflected back at you!",
                "The <Obj1>'s gaze is reflected back at <him:Obj1>!", e.EActor);
            e.EVictim = e.EActor;
        }
    }

    if (e.ETarget->isCreature() && !TEFF(e.eID)->HasSource(AI_PSIONIC) && !TEFF(e.eID)->HasFlag(EF_MUNDANE)) {
        if (e.EActor->isHostileTo(e.EVictim) || e.EVictim->isHostileTo(e.EActor)) {
            int16 victim_mr = e.EVictim->GetAttr(A_MR);
            if (victim_mr > 0) { 
                int victim_mr_final = e.EActor->HasFeat(FT_AMPLIFY_SPELL) ? (victim_mr * 75) / 100 : victim_mr;
                int roll = random(100) + 1; 
                int actor_side = (roll + e.EActor->ChallengeRating() * 2) + (e.EActor->HasFeat(FT_SPELL_PENETRATION) ? 20 : 0);
                bool bypass_mr = actor_side > (victim_mr_final + e.EVictim->ChallengeRating() * 2);

                Term * TActor = e.EActor->ShowCombatNumbers();
                Term * TVictim = e.EVictim->ShowCombatNumbers();

                if (TActor || TVictim) { 
                    String smr;
                    smr = XPrint((const char *)Format("<10>Magic Res:<7> 1d100 (%d) %+d%s = %d vs %d %+d%s = %d [%s]",
                        roll, 
                        e.EActor->ChallengeRating() * 2,
                        (e.EActor->HasFeat(FT_SPELL_PENETRATION) ?  " +20 feat" : ""),
                        actor_side, 
                        victim_mr,
                        e.EVictim->ChallengeRating() * 2,
                        e.EActor->HasFeat(FT_AMPLIFY_SPELL) ? "-25% feat" : "",
                        victim_mr_final + e.EVictim->ChallengeRating() * 2,
                        bypass_mr ? "bypassed" : "resisted"));
                    if (TActor) {
                        TActor->SetWin(WIN_NUMBERS3);
                        TActor->Clear();
                        TActor->Write(smr);
                        if (theGame->Opt(OPT_STORE_ROLLS))
                            TActor->AddMessage(smr);
                    } 
                    if (TVictim) {
                        TVictim->SetWin(WIN_NUMBERS3);
                        TVictim->Clear();
                        TVictim->Write(smr);
                        if (theGame->Opt(OPT_STORE_ROLLS))
                            TVictim->AddMessage(smr);
                    } 
                }

                if (!bypass_mr)  
                    e.MagicRes = true;
            }       
        } 
    }

    if (e.effIllusion) {
        uint16 saveFlags, ocast;
        int16 ill_focus;
        Creature *Illusionist;

        if (e.EActor->m)
            e.EActor->m->SetQueue(QUEUE_DISBELIEF_MSG);

        if (!e.ETarget->isCreature())
        { e.effDisbelieved = true; goto Disbelieved; }
        if (e.EVictim->HasStati(TRUE_SIGHT))
        { e.effDisbelieved = true; goto Disbelieved; }
        if (e.EVictim->HasMFlag(M_MINDLESS))
        { e.effDisbelieved = true; goto Disbelieved; }

        if (!(e.illFlags & IL_IMPROVED))
            if (e.EVictim->HasAbility(CA_SHARP_SENSES) ||
                e.EVictim->HasAbility(CA_TREMORSENSE)  ||
                e.EVictim->HasAbility(CA_BLINDSIGHT) ||
                e.EVictim->HasAbility(CA_SCENT) )
            { e.effDisbelieved = true; goto Disbelieved; }
        if (!e.EActor->isRealTo(e.EVictim))
        { e.effDisbelieved = true; goto Disbelieved; }

        saveFlags = SA_ILLUS | SA_MAGIC;
        if (TEFF(e.ill_eID)->HasSource(AI_WIZARDRY) ||
            TEFF(e.ill_eID)->HasSource(AI_SORCERY) ||
            TEFF(e.ill_eID)->HasSource(AI_THEURGY) ||
            TEFF(e.ill_eID)->HasSource(AI_BARDIC) ||
            TEFF(e.ill_eID)->HasSource(AI_WITCHCRAFT) )
            saveFlags |= SA_SPELLS;
        if (TEFF(e.ill_eID)->HasFlag(EF_EVIL))
            saveFlags |= SA_EVIL;
        if (TEFF(e.ill_eID)->Schools & SC_NEC)
            saveFlags |= SA_NECRO;

        Illusionist = e.EActor;
        while (Illusionist && Illusionist->HasStati(ILLUSION))
            Illusionist = (Creature*) Illusionist->GetStatiObj(ILLUSION);
        if (Illusionist->isPlayer() && !(e.illFlags & IL_SHADE))
            ocast = -theGame->Opt(OPT_OVERCAST)*2;
        else
            ocast = 0; 

        /* upstream: School Focus files its school in the stati's Mag
           (src/Create.cpp), so it must be read out of Mag and masked, the way
           getSpellDC does below. This asked HasStati(SCHOOL_FOCUS,SC_ILL),
           and HasStati matches its second argument against Val, which the
           feat always leaves 0 -- so the illusionist's +2 reached no
           disbelief save ever. The defect is upstream's and not the port's:
           a plain C++ argument mismatch against a shared stati layout, which
           misbehaves identically on Win32 with the original typedefs and
           compiler. Observed, inc-q1ei, not sent. */
        ill_focus = 0;
        StatiIterNature(e.EActor,SCHOOL_FOCUS)
            if (S->Mag & SC_ILL)
              ill_focus = 2;
        StatiIterEnd(e.EActor)

        /* inc-z1ba: identifying the cast with Spellcraft gives +4 on its save. */
        {
        int16 baseDC = 10 + (Illusionist ? Illusionist->SkillLevel(SK_ILLUSION) / 2 : 10)
            + ocast + (e.isArcaneTrickery ? 8 : 0) + ill_focus;
        bool spotted = IllusSpottedNow(e.EVictim)
            || e.EVictim->HasStati(ILLUS_SPOTTED, -1, e.EActor);
        int16 usedDC = spotted ? baseDC - 4 : baseDC;

        if (e.EVictim->SavingThrow(WILL,usedDC, saveFlags))
        {
            DisbeliefProbeForce(e.EVictim, baseDC, spotted, usedDC, true);
            e.EActor->IPrint("The <Obj> disbelieves!", e.EVictim);
            e.effDisbelieved = true;
            goto DisbeliefMessageDone;
        }

        DisbeliefProbeForce(e.EVictim, baseDC, spotted, usedDC, false);
        }

Disbelieved:
        if (e.effDisbelieved && e.EVictim->isCreature())
            e.EActor->IPrint("The <Obj> sees through your illusion automatically.", e.EVictim);
        else if (e.effDisbelieved)
            APrint(e,"The <Obj> is unaffected.", e.EVictim);
DisbeliefMessageDone:
        if (e.EActor->m)
            e.EActor->m->UnsetQueue(QUEUE_DISBELIEF_MSG);
    }            

    bool doResistDeath;
    doResistDeath = false;
    if (TEFF(e.eID)->HasFlag(EF_DEATH))
        if (e.EVictim && e.EVictim->isCreature())
            if (e.EVictim->HasFeat(FT_RESIST_DEATH)) {
                int16 count;
                count = e.EVictim->GetStatiMag(TRIED,FT_RESIST_DEATH);
                if (count < e.EVictim->Mod(A_CON)*2) {
                    e.EVictim->IncStatiMag(TRIED,SS_MISC,FT_RESIST_DEATH,NULL,1);
                    doResistDeath = true;
                    TPrint(e,"The <EVictim> shrugs off your death magic with sheer toughness!",
                        "You shrug off the <EActor>'s death magic with sheer toughness! (<Num> left).", 
                        NULL, max(0,e.EVictim->Mod(A_CON)*2 - (count+1)));
                }
            }

    do {
        /* Set EMagic to the current effect component */
        e.EMagic = te->Vals(e.efNum);

        if (e.isActivation != te->HasFlag(EF_ACTIVATE+min(e.efNum,4)))
            goto SkipSegment;

        /* upstream: base-code defect, fix is ours. Tier Observed -- a leave or
           an unwield UNDOES what an enter or a wield applied (Magic::Grant and
           Magic::Inflict both open with an isRemove/isLeave branch that only
           calls RemoveEffStati). Testing immunity on that pass asks the wrong
           question: it decides whether the effect may be APPLIED, and the
           answer is irrelevant to taking it away. A creature that becomes
           immune while standing in a field -- by gaining a resistance, by
           being polymorphed, or, as here, by becoming friendly to the field's
           caster -- was refused the removal and kept a permanent stati it
           could never shed. Seen directly: adding EF_ALLIES_IMMUNE to Spook
           (inc-9mhh) made a tamed caster's -2 stick to its master for ever,
           with 'You are unaffected.' printed on the way out. Only EA_GRANT and
           AR_MFIELD segments reach this on a leave (see the filter at
           Magic.cpp:724-729), so no blast or save is skipped by this. The defect
           is upstream's: plain control flow, no dependence on integer width,
           the typedefs or the compiler. Tracking inc-9mhh. Not sent. */
        e.Immune = e.MagicRes || doResistDeath || !isTarget(e,e.ETarget);
        if (e.isLeave || e.isRemove)
            e.Immune = false;

        /* Changed to accomidate Magic C vs. E */
        if (e.Immune)
            goto SkipSegment;

        CalcEffect(e);

        /* Handle DType & Transmute Spell */
        if (e.EMagic->eval == EA_BLAST)
            if (!(e.MM & MM_TRANSMUTE) || !is_elemental_dmg(e.EMagic->xval))
                e.DType = e.EMagic->xval;

        /* We make a new saving throw for a given effect component if and
        only if A) it's the first component in this strike, or B) if it
        has a different sval from the component immediately before it. */      
        if (e.EMagic->aval != AR_POISON && e.EMagic->aval != AR_DISEASE)
            if (!e.Resist && ((!te->HasFlag(EF_PARTIAL)) || e.EMagic->eval != EA_BLAST))
                if (e.ETarget->isCreature() && e.EActor != e.EVictim)
                    if ((e.efNum == first_efNum) || (te->Vals(e.efNum-1)->sval != e.EMagic->sval)) {
                        save_fl = SA_MAGIC | SA_SPELLS;
                        if (te->HasFlag(EF_DEATH))
                            save_fl |= SA_DEATH;
                        if (e.EMagic->eval == EA_INFLICT && e.EMagic->xval == PARALYSIS)
                            save_fl |= SA_PARA;
                        if (te->HasFlag(EF_EVIL) || e.EActor->isMType(MA_EVIL))
                            save_fl |= SA_EVIL;
                        if (te->Schools & SC_NEC)
                            save_fl |= SA_NECRO;
                        if (te->Schools & SC_ENC)
                            save_fl |= SA_ENCH;
                        if (te->Schools & SC_ILL)
                            save_fl |= SA_ILLUS;
                        if (e.EMagic->eval == EA_INFLICT && e.EMagic->xval == CONFUSED)
                            save_fl |= SA_CONF;
                        if (e.EMagic->eval == EA_INFLICT && e.EMagic->xval == CHARMED &&
                            e.EMagic->yval == CH_DOMINATE)
                            save_fl |= SA_COMP;
                        if (e.EMagic->eval == EA_INFLICT && e.EMagic->xval == STONING)
                            save_fl |= SA_PETRI;
                        if (e.EMagic->eval == EA_INFLICT && e.EMagic->xval == AFRAID)
                            save_fl |= SA_FEAR;
                        if (TEFF(e.eID)->HasFlag(EF_FEAR))
                            save_fl |= SA_FEAR;

                        e.Resist = false;
                        if (e.EMagic->sval != NOSAVE && e.EMagic->sval < 10 && !(e.EVictim->HasStati(ANIMAL_COMPANION,TA_LEADER,e.EActor)))
                            if (e.EVictim->SavingThrow(e.EMagic->sval, e.saveDC, save_fl)) {
                                e.Resist = true;
                                nonPartialSave = true;
                            }
                    }

        /* If we haven't resisted the effect, or we did resist but still
        need to apply half damage, throw the effect. */
        if (!e.Immune)
            if ((!e.Resist) || (te->HasFlag(EF_PARTIAL) && 
                // ww: previously breath weapons never did any damage -- they
                // have no EMagic field
                (!e.EMagic || e.EMagic->eval == EA_BLAST)))
            {
                r = ReThrow(EV_MAGIC_HIT,e);
                /* inc-g1q1: observe the resolved child effect and its real DC. */
                extern void GloryProbeHit(EventInfo &e);
                GloryProbeHit(e);
                extern void BlasphemyProbeHit(EventInfo &e);
                BlasphemyProbeHit(e);
                if (r == ABORT)
                    return ABORT;
                if (!e.Immune)
                    e.notFullyImmune = true;
            }

SkipSegment:
        /* If there's another effect component right after this one, and
        it has the same aval as this one, perform it as well immediately. */
        if (te->Vals(e.efNum+1) && (te->Vals(e.efNum+1)->aval == e.EMagic->aval))
            e.efNum++;
        else
            break;
    } while (1);

    /* If the target was immune, skip over all the segments that have the same
    area as this one. */
    while(te->Vals(e.efNum+1) && te->Vals(e.efNum+1)->aval == te->Vals(e.efNum)->aval)
        e.efNum++;

    /* We do not print the "unaffected" message when:
    1. The target is not immune. (duh)
    2. The target was affected by a different segment.
    3. The target is not a creature, and the spell has an area.
    4. The target is a creature, and the spell affects items only.
    5. The target is the caster, and the spell has an area.
    6. The spell is going to affect the target's equipment.
    */

    if (e.EActor->m)
        e.EActor->m->PrintQueue(QUEUE_DISBELIEF_MSG);

    if (e.Immune && !e.notFullyImmune)
        if (e.EVictim->isCreature() || te->Vals(e.efNum)->aval == 0)
            if (e.EVictim != e.EActor || te->Vals(e.efNum)->aval == 0)
                if (e.EVictim->isItem() || !TEFF(e.eID)->HasFlag(EF_ITEMS_ONLY))
                    if (!(te->Vals(e.efNum)->qval & Q_EQU)) {
                        VPrint(e,"You are unaffected.", 
                            "The <EVictim> is unaffected.");
                        goto SkipResistMsg;
                    }

    if (nonPartialSave)
        if (!(e.EVictim->Flags & F_DELETE)) {
            TPrint(e,"The <EVictim> resists your magic.",
                "You resist the <EActor>'s magic.",NULL);
        }
SkipResistMsg:

    if (TEFF(e.eID)->ef.qval & Q_EQU)
        if (e.EVictim->isCreature()) {
            // ww: as with EV_DAMAGE/AD_RUST, if you are polymorphed this won't
            // hurt merged equipment
            for (it = e.EVictim->FirstInv(); it; it = e.EVictim->NextInv()) {
                if (it->GetParent() == e.EVictim) /* Exposed Equipment Only */ {
                    bool goodSlot = false;
                    for (int s =0; s<SL_LAST; s++)
                        if (e.EVictim->InSlot(s) == it)
                            goodSlot = true;
                    if (goodSlot) { 
                        EventInfo eCopy = e; 
                        eCopy.ETarget = it;
                        int res = ReThrow(EV_DAMAGE,eCopy);
                    }
                }
            }
        }

    if (e.EMagic->aval == AR_BALL || TEFF(e.eID)->HasFlag(EF_HIT_MOUNT))
        if (e.EVictim->HasStati(MOUNTED)) {
            c = e.EVictim;
            e.ETarget = c->GetStatiObj(MOUNTED);
            ReThrow(EV_MAGIC_STRIKE,e);
            e.EVictim = c;
        }

    if (e.EMap && e.AType != A_TUCH)
        e.EMap->PrintQueue(QUEUE_DAMAGE_MSG);    
    return DONE;
}

EvReturn Magic::MagicHit(EventInfo &e) {
    EvReturn r;       

    if (!e.EMagic)
      e.EMagic = &TEFF(e.eID)->ef;       

    switch(e.EMagic->eval)
      {
        case EA_BLAST: r = Blast(e); break;
        case EA_GRANT: r = Grant(e); break;
        case EA_DRAIN: r = Drain(e); break;
        case EA_INFLICT: r = Inflict(e); break;
        case EA_OVERRIDE: r = Override(e); break;
        case EA_DETECT: r = Detect(e); break;
        case EA_TRAVEL: r = Travel(e); break;
        case EA_HEALING: r = Healing(e); break;
        case EA_DISPEL: r = Dispel(e); break;
        case EA_POLYMORPH: r = Polymorph(e); break;
        case EA_REVEAL: r = Reveal(e); break;
        case EA_SUMMON: r = Summon(e); break;
        case EA_ILLUSION: r = Illusion(e); break;
        case EA_CONSTRUCT: r = EConstruct(e); break;
        case EA_VISION: r = Vision(e); break;
        case EA_TERRAFORM: r = Terraform(e); break;
        case EA_CREATION: r = Creation(e); break;
        case EA_GENERIC: r = NOTHING; break;
        default: e.EActor->IPrint("That effect isn't implemented yet.");
          return ABORT;
      }
    return r;
  }

/* inc-lmw4: set only by AreaRadiusProbe (src/AreaRadiusProbe.cpp). */
void (*AreaProbeXYHook)(int16,int16) = NULL;
void (*GlobeGlyphHook)(int16,int16,Glyph,Glyph) = NULL;
/* Test hook: the effect clock before and after a plain globe's hold, and its light life. */
void (*GlobeHoldHook)(float fromMs, float toMs, float lifeMs) = NULL;
/* Test hook: each step of a barrier sweep, after the squares of that step are placed. */
void (*WallSweepHook)(void) = NULL;

/* inc-jw0hw: test hook, NULL unless a probe sets it. Called each time a fireworks
   square changes shape: stage 0 small, 1 full, 2 burst, 3 gone; g is the glyph
   drawn (0 for gone). */
void (*FireworksHook)(int16 x, int16 y, int stage, float clockMs, Glyph g) = NULL;

/* The fireworks of a globe flagged EF_FIREWORKS: the center grows from a dot to
   a star to a flower and goes; ring r starts when ring r-1 reaches its star, and
   its squares point away from the center. A square's light is born with its ring. */
static Glyph FireworksShape(int16 dx, int16 dy, int stage)
  {
    int16 id;
    if (stage == 0)
      id = 250;                                   /* CP437 middle dot */
    else if (!dx && !dy)
      id = stage == 1 ? '*' : 15;                 /* star, then the CP437 sun */
    else if (stage == 2)
      id = '*';                                   /* a spark */
    else {
      const int16 ax = abs(dx), ay = abs(dy);
      if (ay * 2 <= ax)      id = '-';
      else if (ax * 2 <= ay) id = '|';
      else if ((dx > 0) == (dy > 0)) id = '\\';   /* screen y grows downward */
      else                   id = '/';
    }
    return (Glyph)id;
  }

static void GlobeFireworks(EventInfo &e, EffectLight &fx, int16 cx, int16 cy)
  {
    Map *m = e.EActor->m;
    Overlay &o = m->ov;
    const int16 R = (int16)e.vRadius;
    const int16 stageMs = (int16)max(40, 900 / (R + 3));  /* ~900 ms, first dot to last gone */
    const int cv = e.EMagic->cval;
    int16 x, y;
    bool seen[33][33];
    memset(seen, 0, sizeof(seen));
    if (R > 16)
      return;
    for (x = cx-R; x <= cx+R; x++)
      for (y = cy-R; y <= cy+R; y++)
        if (dist(cx,cy,x,y) <= R && m->InBounds(x,y))
          seen[x-(cx-R)][y-(cy-R)] = PossiblyPause(T1,x,y,0);
    o.Activate();
    float clk = 0.0f;
    for (int k = 0; k <= R + 3; k++) {
      o.DeActivate();
      o.Activate();
      for (x = cx-R; x <= cx+R; x++)
        for (y = cy-R; y <= cy+R; y++) {
          const int16 r = dist(cx,cy,x,y);
          if (r > R || !m->InBounds(x,y) || !seen[x-(cx-R)][y-(cy-R)])
            continue;
          const int stage = k - r;
          if (stage == 0)
            fx.Light(x,y);
          if (stage < 0 || stage > 2)
            continue;
          const int16 col = cv >= 16 ?
              BlastColourSets[cv * 4 + 1 + (x + y + stage) % 3] : cv;
          o.AddGlyph(x,y, GLYPH_VALUE(FireworksShape(x-cx,y-cy,stage), col));
          }
      o.ShowGlyphs();
      fx.Refresh();
      if (FireworksHook)
        for (x = cx-R; x <= cx+R; x++)
          for (y = cy-R; y <= cy+R; y++) {
            const int16 r = dist(cx,cy,x,y);
            const int stage = k - r;
            if (r > R || !m->InBounds(x,y) || !seen[x-(cx-R)][y-(cy-R)] ||
                stage < 0 || stage > 3)
              continue;
            FireworksHook(x,y,stage,clk, stage == 3 ? 0 : FireworksShape(x-cx,y-cy,stage));
            }
      if (k <= R + 2) {
        fx.Wait(stageMs);
        clk += stageMs;
        }
      }
    o.DeActivate();
    T1->RefreshMap();
    T1->Update();
  }
/* inc-jw0hw: test hook, NULL unless a probe sets it. Called once per pick: the
   square, the glyph and its palette color, and the effect clock in ms. */
void (*PatternHook)(int16 x, int16 y, Glyph g, int16 colour, float clockMs) = NULL;

/* The color pattern of an effect flagged EF_COLOR_PATTERN (Hypnotic Pattern, Colour
   Spray, Chromatic Orb): every square it draws shows a random symbol in a random
   color and picks again each 100 ms of the effect's own clock. The square's light
   takes the color of its glyph; its age on the cooling ramp does not restart. Only
   cosmetic_random() chooses, so no gameplay roll moves. */
static const Glyph PatternGlyphs[] = { '~', '*', '+', '=', '%', '&', '^', 15 };
static const int16 PatternColours[] = { RED, GREEN, AZURE, SKYBLUE, PINK, MAGENTA, YELLOW, PURPLE };
// no-family
static const float PATTERN_REPICK_MS = 100.0f;
// end no-family

static bool PatternOn(TEffect *te)
  {
    Player *p = theGame->GetPlayer(0);
    return te && te->HasFlag(EF_COLOR_PATTERN) && p && p->Opt(OPT_ANIMATION) != 2;
  }

/* One pick of the pattern's pool, shared by the traveling pattern and the standing one. A glyph first, then a color: col 0 and
   COL_RAINBOW take the full pool of eight, any other COL_* set one of its four, a palette color itself. */
static Glyph PatternPickGlyph()
  {
    return PatternGlyphs[cosmetic_random(sizeof(PatternGlyphs)/sizeof(PatternGlyphs[0]))];
  }

static int16 PatternPickColour(int16 col)
  {
    if (col <= 0 || col == COL_RAINBOW || col > COL_AZURE)
      return PatternColours[cosmetic_random(sizeof(PatternColours)/sizeof(PatternColours[0]))];
    if (col < 16)
      return col;
    return BlastColourSets[col * 4 + cosmetic_random(4)];
  }

struct ColorPattern
  {
    struct Sq { int16 x, y; float last; Glyph g; int16 col; };
    EffectLight &fx; Overlay &o; std::vector<Sq> sq;
    ColorPattern(EffectLight &f, Overlay &ov) : fx(f), o(ov) {}
    void Add(int16 x, int16 y)
      {
        Sq s; s.x = x; s.y = y; s.last = 0.0f; s.g = 0; s.col = 0;
        sq.push_back(s);
        Pick(sq.back());
      }
    void Pick(Sq &s)
      {
        s.g = PatternPickGlyph();
        s.col = PatternPickColour(0);
        s.last = fx.Clock();
        fx.SetCellColour(s.x, s.y, s.col);
        if (PatternHook) PatternHook(s.x, s.y, s.g, s.col, s.last);
      }
    void Draw()
      {
        o.DeActivate();
        o.Activate();
        for (size_t i = 0; i < sq.size(); i++)
          o.AddGlyph(sq[i].x, sq[i].y, GLYPH_VALUE(sq[i].g, sq[i].col));
        o.ShowGlyphs();
      }
    /* A bolt shows one square at a time; a beam keeps the squares it has drawn. */
    void Square(int16 x, int16 y, bool replace)
      {
        if (replace) sq.clear();
        Add(x, y);
        Draw();
      }
    void Wait(int16 ms)
      {
        while (ms > 0) {
          const int16 step = ms > 33 ? 33 : ms;
          fx.Wait(step);
          ms -= step;
          bool again = false;
          for (size_t i = 0; i < sq.size(); i++)
            if (fx.Clock() - sq[i].last >= PATTERN_REPICK_MS) { Pick(sq[i]); again = true; }
          if (again) { Draw(); fx.Redraw(); }
          }
      }
  };

static void GlobePattern(EventInfo &e, EffectLight &fx, int16 cx, int16 cy, int16 hold)
  {
    Map *m = e.EActor->m;
    Overlay &o = m->ov;
    ColorPattern pat(fx, o);
    int16 x, y;
    for (x = cx-e.vRadius; x <= cx+e.vRadius; x++)
      for (y = cy-e.vRadius; y <= cy+e.vRadius; y++)
        if (dist(cx,cy,x,y) <= e.vRadius && m->InBounds(x,y) && PossiblyPause(T1,x,y,0)) {
          fx.Light(x,y);
          pat.Add(x,y);
          }
    o.Activate();
    pat.Draw();
    fx.Refresh();
    fx.SetGlyphTime(hold);
    pat.Wait(hold);
    o.DeActivate();
    T1->RefreshMap();
    T1->Update();
  }

/* inc-jw0hw: the standing pattern (inc/EffectLight.h). ponytail: a table of 8 patterns, enough for the creatures a screen
   shows at once; a ninth start returns false. Upgrade path: a std::vector with no cap, once a use needs more than 8. A pattern
   keeps no overlay between repaints: ShowMap fills it in StandingPatternPrepare and StandingPatternDone switches it off, so an
   effect that owns the overlay (Active at Prepare) is never wiped and a save never holds a pattern's glyphs. */
// no-family
static const int SP_MAX = 8, SP_RADIUS_MAX = 8;
static const uint32 SP_REPICK_MS = 100;
// end no-family
struct SPSq { int16 x, y; Glyph g; int16 col; };
struct StandPat
  {
    hObj anchor; rID owner; int16 radius, col, stati;
    EffectLight *fx; std::vector<SPSq> sq;
    uint32 last; bool clocked;
  };
static std::vector<StandPat> SP;
static bool SPOwn = false;   /* StandingPatternPrepare switched the overlay on and Done must switch it off */
static int SPDepth = 0;      /* ShowMap calls nest: a monster seen for the first time makes Map::Update repaint the whole map from inside it */

static Creature *SPAnchor(const StandPat &p)
  {
    Player *pl = theGame->GetPlayer(0);
    if (!pl || !pl->m || pl->Opt(OPT_ANIMATION) == 2 || !theRegistry->Exists(p.anchor))
      return NULL;
    Thing *t = oThing(p.anchor);
    if (!t || !t->isCreature() || ((Creature*)t)->isDead() || t->m != pl->m || t->x < 0)
      return NULL;
    if (p.stati && !t->HasEffStati(p.stati, p.owner))
      return NULL;
    return (Creature*)t;
  }

static void SPEnd(StandPat &p)
  {
    if (p.fx) { p.fx->End(); delete p.fx; p.fx = NULL; }
  }

static void SPRepick(StandPat &p)
  {
    for (size_t i = 0; i < p.sq.size(); i++) {
      p.sq[i].g = PatternPickGlyph();
      p.sq[i].col = PatternPickColour(p.col);
      }
  }

bool StandingPatternStart(Thing *anchor, int16 radius, int16 col, rID owner, int16 stati)
  {
    Player *pl = theGame->GetPlayer(0);
    if (!anchor || !anchor->isCreature() || !pl || pl->Opt(OPT_ANIMATION) == 2 || radius < 1)
      return false;
    StandingPatternStop(anchor, owner);
    if ((int)SP.size() >= SP_MAX)
      return false;
    StandPat p;
    p.anchor = anchor->myHandle; p.owner = owner; p.radius = radius > SP_RADIUS_MAX ? SP_RADIUS_MAX : radius;
    p.col = col; p.stati = stati; p.fx = NULL; p.last = 0; p.clocked = false;
    SP.push_back(p);
    pl->UpdateMap = 1;
    T1->RefreshMap();
    return true;
  }

void StandingPatternStop(Thing *anchor, rID owner)
  {
    bool any = false;
    for (size_t i = 0; i < SP.size(); ) {
      if (anchor && SP[i].anchor == anchor->myHandle && (!owner || SP[i].owner == owner)) {
        SPEnd(SP[i]);
        SP.erase(SP.begin() + i);
        any = true;
        }
      else
        i++;
      }
    Player *pl = theGame->GetPlayer(0);
    if (any && pl) {
      pl->UpdateMap = 1;
      T1->RefreshMap();   /* the squares show the true map at once */
      }
  }

void StandingPatternStopAll()
  {
    for (size_t i = 0; i < SP.size(); i++)
      SPEnd(SP[i]);
    SP.clear();
    StandingWallStopAll();
  }

int StandingPatternCount()
  {
    return (int)SP.size();
  }

int StandingPatternSquares(int16 *x, int16 *y, Glyph *g, int16 *col, int max)
  {
    int n = 0;
    for (size_t i = 0; i < SP.size(); i++)
      for (size_t k = 0; k < SP[i].sq.size() && n < max; k++, n++) {
        x[n] = SP[i].sq[k].x; y[n] = SP[i].sq[k].y; g[n] = SP[i].sq[k].g; col[n] = SP[i].sq[k].col;
        }
    return n;
  }

static void StandingWallPrepare(Map *m);

/* inc-jw0hw (Phase 5): a creature holds the Dancing status when one of its statuses came from an effect with EF_DANCE. */
static bool HoldsDance(Creature *c)
  {
    StatiIter(c)
      if (S->Nature != WEP_SKILL && S->eID) {
        Resource *r = theGame->Get(S->eID);
        if (r && r->isType(T_TEFFECT) && ((TEffect*)r)->HasFlag(EF_DANCE)) StatiIterBreakout(c,return true)
        }
    StatiIterEnd(c)
    return false;
  }

/* At each repaint: the creatures the player sees that hold the Dancing status dance where they stand now, and none dances once
   the status ends. Only the drawing moves. */
static void DancersPrepare(Map *m, Player *pl)
  {
    std::vector<int16> xs, ys;
    if (pl->m == m && pl->Opt(OPT_ANIMATION) != 2 && !m->isGenerating()) {
      Thing *t; int i;
      MapIterate(m, t, i) {
        if (!t->isCreature() || t->x < 0 || !m->InBounds(t->x, t->y) || ((Creature*)t)->isDead())
          continue;
        if (!(m->At(t->x, t->y).Visibility & VI_VISIBLE) || !HoldsDance((Creature*)t))
          continue;
        xs.push_back(t->x); ys.push_back(t->y);
        }
      }
    MotionDancers(xs.empty() ? NULL : &xs[0], ys.empty() ? NULL : &ys[0], (int)xs.size());
  }

void StandingPatternPrepare(Map *m)
  {
    Player *pl = theGame->GetPlayer(0);
    SPDepth++;
    if (m && pl) {
      StandingWallPrepare(m);
      DancersPrepare(m, pl);
      }
    if (SP.empty() || !m || !pl)
      return;
    Overlay &o = m->ov;
    const bool glyphs = !o.Active;   /* Done switches the overlay off, so an Active one belongs to an effect that is drawing */
    if (glyphs) { o.Activate(); SPOwn = true; }
    for (size_t i = 0; i < SP.size(); ) {
      Creature *c = SPAnchor(SP[i]);
      if (!c || c->m != m) {
        SPEnd(SP[i]);
        SP.erase(SP.begin() + i);
        continue;
        }
      StandPat &p = SP[i++];
      if (!p.fx) {
        p.fx = new EffectLight(m, WHITE, EL_MISSILE);
        p.fx->Stand();
        }
      p.fx->ClearCells();
      std::vector<SPSq> was(p.sq);
      p.sq.clear();
      for (int16 x = c->x - p.radius; x <= c->x + p.radius; x++)
        for (int16 y = c->y - p.radius; y <= c->y + p.radius; y++) {
          if (dist(c->x, c->y, x, y) > p.radius || !m->InBounds(x, y) || !p.fx->Sees(x, y))
            continue;
          SPSq s; s.x = x; s.y = y; s.g = 0; s.col = 0;
          for (size_t k = 0; k < was.size(); k++)
            if (was[k].x == x && was[k].y == y) s = was[k];
          if (!s.g) { s.g = PatternPickGlyph(); s.col = PatternPickColour(p.col); }
          p.sq.push_back(s);
          p.fx->Light(x, y);
          p.fx->SetCellColour(x, y, s.col);
          /* a creature keeps its glyph on its own square; a big one's body squares (its size field) take the pattern */
          Creature *host = m->FCreatureAt(x, y);
          if (glyphs && !(host && host->x == x && host->y == y))
            o.AddGlyph(x, y, GLYPH_VALUE(s.g, s.col));
          }
      }
  }

/* inc-jw0hw (Phase 5): the standing wall lights. See inc/EffectLight.h. */
struct StandWall { Map *m; rID terrain; EffectLight *fx; std::vector<FormSq> sq; bool forming; };   /* forming: the wall's sweep still adds squares */
static std::vector<StandWall> SW;
static Map *SWScanned = NULL;   /* the map whose standing walls were last looked for in the map itself; StopAll forgets it */

static void SWEnd(StandWall &w)
  {
    if (w.fx) { w.fx->End(); delete w.fx; w.fx = NULL; }
  }

bool StandingWallStart(Map *m, rID terrain, const int16 *xs, const int16 *ys, int n, TEffect *te)
  {
    Player *pl = theGame->GetPlayer(0);
    if (!m || !pl || pl->Opt(OPT_ANIMATION) == 2 || n < 1 || !te || !EffectLightDecide(te, 0).lit)
      return false;
    StandWall w; w.m = m; w.terrain = terrain; w.forming = false; w.fx = new EffectLight(m, WHITE, EL_AREA, 0, te);
    w.fx->Stand(true);
    for (int i = 0; i < n; i++) {
      FormSq q = { xs[i], ys[i] }; w.sq.push_back(q);
      }
    SW.push_back(w);
    pl->UpdateMap = 1;
    return true;
  }

int StandingWallCount() { return (int)SW.size(); }

/* inc-jw0hw (Phase 6b): a wall that forms square by square lights each square from the frame it forms. The first square starts the
   standing wall; the next squares join it until StandingWallEndForming. A sweep that places no square leaves no wall. */
static void StandingWallAdd(Map *m, rID terrain, int16 x, int16 y, TEffect *te)
  {
    for (size_t i = 0; i < SW.size(); i++)
      if (SW[i].forming && SW[i].m == m && SW[i].terrain == terrain) {
        FormSq q = { x, y }; SW[i].sq.push_back(q);
        Player *pl = theGame->GetPlayer(0);
        if (pl) pl->UpdateMap = 1;
        return;
        }
    if (StandingWallStart(m, terrain, &x, &y, 1, te))
      SW.back().forming = true;
  }

static void StandingWallEndForming(Map *m, rID terrain)
  {
    for (size_t i = 0; i < SW.size(); i++)
      if (SW[i].m == m && SW[i].terrain == terrain)
        SW[i].forming = false;
  }

void StandingWallStopAll()
  {
    for (size_t i = 0; i < SW.size(); i++)
      SWEnd(SW[i]);
    SW.clear();
    SWScanned = NULL;
  }

/* A load or a map entry keeps no wall light, so the walls are found again in the map: every square that holds the terrain of a
   glowing barrier effect (Wall of Fire) is a wall square, whatever cast it. Squares a standing wall already covers are skipped. */
static void StandingWallRebuild(Map *m)
  {
    for (int ms = 0; ms < MAX_MODULES; ms++) {
      Module *mod = Game::Modules[ms];
      if (!mod)
        continue;
      for (int32 j = 0; j < mod->szEff; j++) {
        TEffect *te = TEFF(mod->EffectID((uint16)j));
        if (!te || te->ef.eval != EA_TERRAFORM || te->ef.aval != AR_BARRIER || !te->ef.rval || !EffectLightDecide(te, 0).lit)
          continue;
        std::vector<int16> xs, ys;
        for (int16 x = 0; x < m->SizeX(); x++)
          for (int16 y = 0; y < m->SizeY(); y++) {
            if (m->TerrainAt(x, y) != te->ef.rval)
              continue;
            bool have = false;
            for (size_t i = 0; i < SW.size() && !have; i++)
              if (SW[i].m == m)
                for (size_t k = 0; k < SW[i].sq.size(); k++)
                  if (SW[i].sq[k].x == x && SW[i].sq[k].y == y) { have = true; break; }
            if (!have) { xs.push_back(x); ys.push_back(y); }
          }
        if (!xs.empty())
          StandingWallStart(m, te->ef.rval, &xs[0], &ys[0], (int)xs.size(), te);
        }
      }
  }

/* ShowMap's light pass: each wall keeps the squares that still hold its terrain, and lights those the player sees. */
static void StandingWallPrepare(Map *m)
  {
    Player *pl = theGame->GetPlayer(0);
    if (pl && pl->m == m && m != SWScanned && !m->isGenerating() && pl->Opt(OPT_ANIMATION) != 2) {
      SWScanned = m;
      StandingWallRebuild(m);
      }
    for (size_t i = 0; i < SW.size(); ) {
      StandWall &w = SW[i];
      if (!pl || pl->m != w.m || pl->Opt(OPT_ANIMATION) == 2) {
        SWEnd(w); SW.erase(SW.begin() + i);
        continue;
        }
      if (w.m != m) { i++; continue; }
      std::vector<FormSq> kept;
      for (size_t k = 0; k < w.sq.size(); k++)
        if (m->InBounds(w.sq[k].x, w.sq[k].y) && m->TerrainAt(w.sq[k].x, w.sq[k].y) == w.terrain)
          kept.push_back(w.sq[k]);
      w.sq = kept;
      if (kept.empty()) {
        SWEnd(w); SW.erase(SW.begin() + i);
        continue;
        }
      w.fx->ClearCells();
      for (size_t k = 0; k < kept.size(); k++)
        w.fx->Light(kept[k].x, kept[k].y);
      i++;
      }
  }

bool StandingPatternDrawsAt(int16 x, int16 y, Glyph g)
  {
    for (size_t i = 0; i < SP.size(); i++)
      for (size_t k = 0; k < SP[i].sq.size(); k++)
        if (SP[i].sq[k].x == x && SP[i].sq[k].y == y && GLYPH_ID_VALUE(SP[i].sq[k].g) == GLYPH_ID_VALUE(g))
          return true;
    return false;
  }

void StandingPatternDone(Map *m)
  {
    if (SPDepth > 0)
      SPDepth--;
    if (SPDepth == 0 && SPOwn && m) {
      m->ov.Active = false;
      SPOwn = false;
      }
  }

bool StandingPatternFrame(uint32 nowMs)
  {
    bool again = false;
    Player *pl = theGame->GetPlayer(0);
    if (SP.empty() || !pl)
      return false;
    for (size_t i = 0; i < SP.size(); ) {
      if (!SPAnchor(SP[i])) {
        SPEnd(SP[i]);
        SP.erase(SP.begin() + i);
        again = true;
        continue;
        }
      StandPat &p = SP[i++];
      if (!p.clocked) { p.last = nowMs; p.clocked = true; }
      else if (nowMs - p.last >= SP_REPICK_MS) { SPRepick(p); p.last = nowMs; again = true; }
      }
    if (again)
      pl->UpdateMap = 1;
    return again;
  }

void StandingPatternRepick()
  {
    Player *pl = theGame->GetPlayer(0);
    for (size_t i = 0; i < SP.size(); i++)
      SPRepick(SP[i]);
    if (!SP.empty() && pl)
      pl->UpdateMap = 1;
  }

/* inc-jw0hw: test hook, NULL unless a probe sets it. Called after each rain step's
   refresh. stage 0: a falling glyph shows at (x,y). 1: a drop lands; its square's light
   is born; g is the landing glyph, 0 on a creature's square. 2: the landing glyph is
   gone. 3: the step ends (x and y are -1). clockMs is the effect clock. */
void (*RainHook)(int stage, int16 x, int16 y, Glyph g, float clockMs) = NULL;

/* The rain of a globe flagged EF_RAIN (Dance of Ruin): one drop per square the player
   sees. A drop starts at a random 40 ms step of the hold, up to 3 rows above its square
   (lower where a square above is unseen, out of bounds or solid), falls one row a step,
   lands as '*' for 120 ms and lights its square at the landing. The color comes from
   cval, never the damage type. A creature keeps its own glyph. Only cosmetic_random()
   chooses. */
static void GlobeRain(EventInfo &e, EffectLight &fx, int16 cx, int16 cy, int16 hold)
  {
    struct Drop { int16 x, y, rows, start; };
    const int16 stepMs = 40, landSteps = 3, maxRows = 3;
    Map *m = e.EActor->m;
    Overlay &o = m->ov;
    Player *pl = theGame->GetPlayer(0);
    const int16 R = (int16)e.vRadius;
    const int cv = e.EMagic->cval;
    const int16 col = cv >= 16 ? BlastColourSets[cv * 4] : cv;
    int16 x, y;
    if (R > 16 || !pl || pl->Opt(OPT_ANIMATION) == 2)
      return;
    const int16 slots = max(1, (hold - (maxRows + landSteps) * stepMs) / stepMs);
    std::vector<Drop> drops;
    int last = 0;
    for (x = cx-R; x <= cx+R; x++)
      for (y = cy-R; y <= cy+R; y++)
        if (dist(cx,cy,x,y) <= R && m->InBounds(x,y) && PossiblyPause(T1,x,y,0)) {
          Drop d; d.x = x; d.y = y; d.rows = 0;
          while (d.rows < maxRows) {
            const int16 ay = y - d.rows - 1;
            if (!m->InBounds(x,ay) || m->At(x,ay).Solid || !PossiblyPause(T1,x,ay,0))
              break;
            d.rows++;
            }
          d.start = (int16)cosmetic_random(slots);
          drops.push_back(d);
          if (d.start + d.rows + landSteps > last)
            last = d.start + d.rows + landSteps;
          }
    for (int s = 0; s <= last; s++) {
      o.DeActivate();
      o.Activate();
      for (size_t i = 0; i < drops.size(); i++) {
        const Drop &d = drops[i];
        const int rel = s - d.start;
        if (rel < 0 || rel >= d.rows + landSteps)
          continue;
        if (rel == d.rows)
          fx.Light(d.x,d.y);
        const int16 gy = rel < d.rows ? d.y - d.rows + rel : d.y;
        if (!m->FCreatureAt(d.x,gy))
          o.AddGlyph(d.x,gy, GLYPH_VALUE(rel < d.rows ? '|' : '*', col));
        }
      o.ShowGlyphs();
      fx.Refresh();
      if (RainHook) {
        for (size_t i = 0; i < drops.size(); i++) {
          const Drop &d = drops[i];
          const int rel = s - d.start;
          if (rel < 0 || rel > d.rows + landSteps)
            continue;
          const int16 gy = rel < d.rows ? d.y - d.rows + rel : d.y;
          const bool host = m->FCreatureAt(d.x,gy) != NULL;
          if (rel < d.rows && !host)
            RainHook(0, d.x, gy, '|', fx.Clock());
          else if (rel == d.rows)
            RainHook(1, d.x, d.y, host ? 0 : '*', fx.Clock());
          else if (rel == d.rows + landSteps)
            RainHook(2, d.x, d.y, 0, fx.Clock());
          }
        RainHook(3, -1, -1, 0, fx.Clock());
        }
      if (s < last)
        fx.Wait(stepMs);
      }
    o.DeActivate();
    T1->RefreshMap();
    T1->Update();
  }

/* inc-az4d2: set only by BallShapeProbe (src/BallShapeProbe.cpp). ring -2
   opens the ball fill (taken[0] is its center), ring >= 0 closes one ring,
   ring -1 is the final hold. waitMs is what the ring asks StopWatch for. */
void (*BallRingHook)(int ring, int ntaken, const int16 *tx, const int16 *ty,
    int ndrawn, const int16 *dx, const int16 *dy, int waitMs) = NULL;

/* inc-9r189: set only by UnseenGlyphProbe (src/UnseenGlyphProbe.cpp). kind 1
   is Overlay::AddGlyph (an overlay glyph is queued), 2 is the overlay draw in
   Map::Update, 3 is a direct T1->PutGlyph effect highlight. */
void (*GlyphDrawHook)(int kind, int x, int y) = NULL;

EvReturn Magic::MagicXY(EventInfo &e,int16 tx,int16 ty)
  {
    Map *m; EvReturn r, r2; int16 oe, o_efNum;

    e.EXVal = tx; e.EYVal = ty;
    if (AreaProbeXYHook) AreaProbeXYHook(tx,ty);
    if (!e.EActor) return DONE;
    m = e.EActor->m;
    if (!m) return DONE; 

    oe = e.Event;
    e.Event = EV_MAGIC_XY;
    if (m->dID) {
      r = RES(m->dID)->Event(e,m->dID);
      if (r != NOTHING && r != NOMSG)
        { e.Event = oe; return r; }
      }
    r = TREG(m->RegionAt(tx,ty))->Event(e,m->RegionAt(tx,ty));
    if (r != NOTHING && r != NOMSG)
      { e.Event = oe; return r; }
    r = TTER(m->TerrainAt(tx,ty))->Event(e,m->TerrainAt(tx,ty));
    if (r != NOTHING && r != NOMSG)
      { e.Event = oe; return r; }
    r = TEFF(e.eID)->Event(e,e.eID);
    if (r != NOTHING && r != NOMSG)
      { e.Event = oe; return r; }
    e.Event = oe;

    r = NOTHING;
    r2 = NOTHING;
    o_efNum = e.efNum;
    do {
      e.EMagic = TEFF(e.eID)->Vals(e.efNum);
      if (!e.EMagic) 
        break;
      switch(e.EMagic->eval)
        {
          case EA_BLAST:
            /* Melt ice, etc. */
            break;
          case EA_TERRAFORM:          
            CalcEffect(e);
            r2 = Terraform(e, true);
            if (r2 == ABORT)
              return ABORT;
            if (r2 != NOTHING && r2 != NOMSG)
              r = r2;
          default:
           break;
        }
      e.efNum++;
      }
    while (TEFF(e.eID)->Vals(e.efNum) &&
           TEFF(e.eID)->Vals(e.efNum)->aval ==
             TEFF(e.eID)->Vals(e.efNum-1)->aval);
    e.efNum = (int8)o_efNum; 
    
    return r2;
  }

#if 0
Construct::Construct(int16 _Type, Creature *_Creator,rID _mID,
  rID _spID, int16 _Duration)
  : Monster(_mID)
  {
    Creator = _Creator->myHandle;
    spID = _spID;
    CType = _Type;
    Duration = _Duration;
  }

void Construct::CalcValues()
  {
    Creature::CalcValues();
  }

void Construct::ChooseAction()
  {
    Monster::ChooseAction();
  }
#endif


// ww: before these effects were calling StopWatch even if the player was
// nowhere nearby 
bool PossiblyPause(Term *T1, int x, int y, int timeout)
{
  Player *p = theGame->GetPlayer(0);
  if (p && p->m->isGenerating())
    return false;
  if (!p->m->InBounds(p->x,p->y) ||
      !p->m->InBounds(x,y))
    return false;
  else if (p->m->LineOfSight(p->x,p->y,x,y,p)) {
    if (timeout) T1->StopWatch(timeout);
    return true; 
  } 
  return false; 
} 


/* inc-kgzx: a creature's Hit Dice, the value Undeath to Death's pool spends.
   The engine has no single accessor -- Creature::CalcHP (src/Values.cpp:2295)
   derives hit points from it and Creature::ChallengeRating (src/Creature.cpp:
   2216) substitutes class levels for characters -- so this repeats that same
   rule rather than inventing one: a character's HD is his total class levels,
   a monster's is its TMON HitDice with each TEMPLATE's HitDice.Adjust applied
   exactly as CalcHP applies them. The spell caps at EF_HD_POOL_CAP, so a
   negative or zero HD simply never fills the pool. */
static int16 HDPoolCreatureHD(Creature *c)
{
    int16 hd;
    if (c->isCharacter())
        return ((Character*)c)->TotalLevel();
    hd = (int16)TMON(c->mID ? c->mID : c->tmID)->HitDice;
    StatiIterNature(c,TEMPLATE)
        hd = (int16)TTEM(S->eID)->HitDice.Adjust(hd);
    StatiIterEnd(c)
    return hd;
}

/* inc-kgzx: set INCURSION_HDPOOL_PROBE=1 to record, per cast, the rolled pool
   and the walk it was spent on -- one line per candidate in walk order with
   name, square, Hit Dice, distance to the centre, the pool remaining before it
   and the action (STRIKE, SKIP-CAP, WASTE-STOP), plus a line for every
   creature in the radius that isTarget rejected (REJECT-TARGET). Writes
   logs/hdpoolprobe.log. The oracle tools/check_undeath_to_death_pool.sh reads. */
static bool HDPoolProbeOn(void)
{
    return getenv("INCURSION_HDPOOL_PROBE") != NULL;
}

static void HDPoolProbe(const char *fmt, ...)
{
    static FILE *f = NULL;
    va_list ap;
    if (!f) {
        char path[1024];
        snprintf(path, sizeof(path), "%slogs/hdpoolprobe.log",
            (const char*)T1->IncursionDirectory);
        f = fopen(path, "a");
    }
    if (!f)
        return;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fflush(f);
}

/* inc-jw0hw: test hook, NULL unless a probe sets it. Called for each square of a
   wave: after each ring's wait with the glyph on show, and once with g 0 when the
   wave's glyphs go. clockMs is that wave's own clock. */
void (*WaveHook)(int wave, int16 x, int16 y, Glyph g, float clockMs) = NULL;
/* Called when a wave's ring reaches a struck creature's square and its flash starts. */
void (*WaveFlashHook)(int wave, int16 x, int16 y) = NULL;

/* The waves of a globe flagged EF_WAVES: one per EA_BLAST part whose damage type
   has a wave glyph, in part order. Rings move out from the center, 10 ms apiece;
   each square shows the glyph and lights on its own type's ramp, and a creature
   the ring reaches starts its own flash on that ramp; the glyphs hold
   60 ms and go, and the next wave starts as they go while this wave's light
   cools. Only data picks the waves; a type with no row here, or that does not
   glow (sonic), makes none. */
struct WaveSpec { int16 dtype; Glyph glyph; int16 col; };
static const WaveSpec WaveSpecs[] = {
  { AD_FIRE, 247, PINK },     /* CP437 double tilde, as Burning Hands */
  { AD_NECR, 177, SHADOW },   /* CP437 medium shade */
};

static const WaveSpec *WaveFor(int16 dtype)
  {
    for (size_t i = 0; i < sizeof(WaveSpecs)/sizeof(WaveSpecs[0]); i++)
      if (WaveSpecs[i].dtype == dtype)
        return &WaveSpecs[i];
    return NULL;
  }

/* a wait of `ms` for wave light fx while the other lights (cooling, or this wave's struck flash) age */
static void WaveWait(EffectLight &fx, const std::vector<EffectLight*> &ages, int16 ms)
  {
    while (ms > 0) {
      const int16 step = ms > 33 ? 33 : ms;
      for (size_t i = 0; i < ages.size(); i++)
        ages[i]->Age(step);
      fx.Wait(step);
      ms -= step;
      }
  }

/* The creatures a globe strikes: the set its struck flash lights. */
static int16 GlobeStruck(EventInfo &e, int16 cx, int16 cy, Thing **struck, int16 cap)
  {
    TEffect *te = TEFF(e.eID);
    Map *m = e.EActor->m;
    Thing *t; int16 i, n = 0;
    MapIterate(m,t,i)
      if (t->isCreature() && n < cap &&
          dist(t->x,t->y,cx,cy) <= (int16)e.vRadius &&
          !(t == e.EActor && te && te->HasFlag(EF_CASTER_IMMUNE)))
        struck[n++] = t;
    return n;
  }

static void GlobeWaves(EventInfo &e, int16 cx, int16 cy)
  {
    TEffect *te = TEFF(e.eID);
    Map *m = e.EActor->m;
    Overlay &o = m->ov;
    Player *pl = theGame->GetPlayer(0);
    const int16 R = (int16)e.vRadius;
    const int16 ringMs = 10, holdMs = 60;   /* a ring step and the hold after the last ring */
    const float waveLife = 1.5f * (float)((R + 1) * ringMs + holdMs);   /* the light cools within the wave's own glyph time */
    int16 x, y;
    bool seen[33][33];
    memset(seen, 0, sizeof(seen));
    if (R > 16 || !pl || pl->Opt(OPT_ANIMATION) == 2)
      return;
    for (x = cx-R; x <= cx+R; x++)
      for (y = cy-R; y <= cy+R; y++)
        if (dist(cx,cy,x,y) <= R && m->InBounds(x,y))
          seen[x-(cx-R)][y-(cy-R)] = PossiblyPause(T1,x,y,0);
    Thing *struck[128];
    const int16 nStruck = GlobeStruck(e, cx, cy, struck, 128);
    std::vector<EffectLight*> cool;
    int wave = 0;
    for (int8 n = 0; te->Vals(n); n++) {
      const EffectValues *ev = te->Vals(n);
      const WaveSpec *ws = ev->eval == EA_BLAST ? WaveFor(ev->xval) : NULL;
      if (!ws)
        continue;
      EffectLight *fx = new EffectLight(m, e.EMagic->cval, EL_AREA, ev->xval, te);
      fx->SetLife(waveLife);
      EffectLight *tf = NULL;   /* the struck creatures' flash on this wave's ramp, started as the ring reaches each */
      std::vector<EffectLight*> ages(cool);
      std::vector<int16> sx, sy;
      bool host[33][33];   /* a struck creature's square: it keeps its own glyph, which takes the flash's color */
      bool drawn = false;
      memset(host, 0, sizeof(host));
      o.Activate();
      for (int16 ring = 0; ring <= R; ring++) {
        bool ringHad = false;
        for (int16 k = 0; k < nStruck; k++)
          if (dist(cx,cy,struck[k]->x,struck[k]->y) == ring) {
            if (!tf) {
              tf = new EffectLight(m, e.EMagic->cval, EL_AREA, ev->xval, te, true);
              ages.push_back(tf);
              }
            if (tf->LightStruck(struck[k]->x, struck[k]->y)) {
              host[struck[k]->x-(cx-R)][struck[k]->y-(cy-R)] = true;
              ringHad = true;
              if (WaveFlashHook)
                WaveFlashHook(wave, struck[k]->x, struck[k]->y);
              }
            }
        for (x = cx-R; x <= cx+R; x++)
          for (y = cy-R; y <= cy+R; y++)
            if (dist(cx,cy,x,y) == ring && m->InBounds(x,y) && seen[x-(cx-R)][y-(cy-R)]) {
              ringHad = true;
              fx->Light(x,y);
              if (host[x-(cx-R)][y-(cy-R)])
                continue;
              o.AddGlyph(x,y, GLYPH_VALUE(ws->glyph, ws->col));
              sx.push_back(x); sy.push_back(y);
              }
        if (!ringHad)
          continue;
        drawn = true;
        o.ShowGlyphs();
        fx->Refresh();
        WaveWait(*fx, ages, ringMs);
        if (WaveHook)
          for (size_t i = 0; i < sx.size(); i++)
            WaveHook(wave, sx[i], sy[i], ws->glyph, fx->Clock());
        }
      if (drawn) {
        WaveWait(*fx, ages, holdMs);
        if (WaveHook)
          for (size_t i = 0; i < sx.size(); i++)
            WaveHook(wave, sx[i], sy[i], ws->glyph, fx->Clock());
        }
      o.DeActivate();
      fx->GlyphsOff();
      fx->Redraw();
      if (WaveHook)
        for (size_t i = 0; i < sx.size(); i++)
          WaveHook(wave, sx[i], sy[i], 0, fx->Clock());
      for (size_t i = 0; i < cool.size(); i++) {   /* the previous wave's lights finish cooling */
        cool[i]->Tail(false);
        cool[i]->End();
        delete cool[i];
        }
      cool.clear();
      cool.push_back(fx);
      if (tf)
        cool.push_back(tf);
      wave++;
      }
    for (size_t i = 0; i < cool.size(); i++) {
      cool[i]->Tail(i > 0);
      cool[i]->End();
      delete cool[i];
      }
    T1->RefreshMap();
    T1->Update();
  }

EvReturn Magic::AGlobe(EventInfo &e)
  {
    Map *m; Thing *t; Glyph g;
      TEffect *te = TEFF(e.eID);
    int16 i, cx,cy,x, y,_efNum = e.efNum;
    m = e.EActor->m;
    if (e.isLoc)
      { cx = e.EXVal; cy = e.EYVal; }
    else
      { cx = e.ETarget->x; cy = e.ETarget->y; }

    /*
    e.vRange = e.EMagic->lval;

    if (e.MM & MM_ENLARGE)
      e.vRange *= 2;
    if (e.MM & MM_FOCUS)
      e.vRange /= 2;
    */
    
    /* inc-jw0hw: a thrown effect (a bag) shows its flight before it bursts. */
    if (m && !m->isGenerating() && te && te->HasFlag(EF_THROWN))
      ThrownFlight(*m, e, cx, cy);

    /* Do Highlight Effect */
    if (m && (!m->isGenerating()) && (e.EMagic->cval || FormOrderOf(te)) && PossiblyPause(T1,cx,cy,0)) {
      /* inc-jw0hw: the globe lights its area; the light ends before any hit. */
      if (te && te->HasFlag(EF_WAVES))
        GlobeWaves(e, cx, cy);
      else if (FormOrderOf(te) == FORM_RISE) {
        /* Phase 5: every corpse the effect will raise shows its corpse glyph until the game has raised it; then each stands up as
           undead, one at a time in a random order (FormationFinish). The squares masked are the engine's own target set. */
        FormBatch sq;
        Thing *ot = e.ETarget; Creature *ov = e.EVictim;
        MapIterate(m,t,i)
          if (t->isItem() && !((Item*)t)->Owner() && dist(cx,cy,t->x,t->y) <= e.vRadius && m->InBounds(t->x,t->y)) {
            e.ETarget = t;
            if (isTarget(e,t)) {
              FormSq q = { t->x, t->y }; sq.push_back(q);
              }
            }
        e.ETarget = ot; e.EVictim = ov;
        FormationMask(*m, cx, cy, (int16)e.vRadius, sq, 0);
        gFormMask.rise = true;
        }
      else if (FormOrderOf(te))
        FormationGlobe(e, cx, cy);   /* Phase 4a: the area forms in an order, with no recolor and no light */
      else {
      EffectLight fx(m, e.EMagic->cval, EL_AREA, e.DType, te);
      if (te && te->HasFlag(EF_FIREWORKS))
        GlobeFireworks(e, fx, cx, cy);
      else if (PatternOn(te))
        GlobePattern(e, fx, cx, cy, e.EActor->isPlayer() ? 750 : 250);
      else if (te && te->HasFlag(EF_RAIN))
        GlobeRain(e, fx, cx, cy, e.EActor->isPlayer() ? 750 : 250);
      else if (te && te->HasFlag(EF_BLAST_RINGS))
        BurstRings(*m, te, fx, cx, cy, e.vRadius, e.EMagic->cval);
      else {
      for(x = cx-e.vRadius; x <= cx+e.vRadius; x++)
        for(y = cy-e.vRadius; y <= cy+e.vRadius; y++)
          if ((dist(cx,cy,x,y) <= e.vRadius) && m->InBounds(x,y))
            fx.Light(x,y);
      fx.Refresh();   /* before the highlight: ShowMap repaints every cell */
      for(x = cx-e.vRadius; x <= cx+e.vRadius; x++)
        for(y = cy-e.vRadius; y <= cy+e.vRadius; y++)
          if ((dist(cx,cy,x,y) <= e.vRadius) && m->InBounds(x,y))
            {
              g = T1->GetGlyph(x,y);
              /* upstream: a foreground has COLOUR_BITS (4); a color set (cval >= 16)
                 spills into the background, on the original glyph layout too.
                 Observed (Fire Lotus). inc-6dd41; not sent. */
              Glyph was = g;
              g = (g & GLYPH_ID_MASK) | GLYPH_FORE(e.EMagic->cval >= 16 ?
                    BlastColourSets[e.EMagic->cval * 4] : e.EMagic->cval);
              if (GlyphDrawHook) GlyphDrawHook(3,x,y);
              T1->PutGlyph(x,y,g);
              if (GlobeGlyphHook) GlobeGlyphHook(x,y,was,T1->GetGlyph(x,y));
            }
      T1->Update();
      const int16 globeHold = e.EActor->isPlayer() ? 750 : 250;   /* inc-jw0hw: half of the old 1500 / 500 */
      fx.SetGlyphTime(globeHold);
      if (PossiblyPause(T1,cx,cy,0)) {
        /* inc-jw0hw (Phase 5): the things the effect shakes (EF_SHAKE_GLOBE, EF_SHAKE_ITEMS) or makes dance (EF_DANCE) move for the hold.
           The set is the engine's own: every creature and item in the globe, the items isTarget accepts (a held item shakes its
           holder's square), the creatures isTarget accepts. */
        if (te && (te->HasFlag(EF_SHAKE_GLOBE) || te->HasFlag(EF_SHAKE_ITEMS) || te->HasFlag(EF_DANCE))) {
          std::vector<int16> mxs, mys; std::vector<uint8> mmd;
          Thing *ot = e.ETarget; Creature *ov = e.EVictim;
          MapIterate(m,t,i) {
            if (dist(cx,cy,t->x,t->y) > e.vRadius || !m->InBounds(t->x,t->y) || !fx.Sees(t->x,t->y))
              continue;
            if (t->isItem() && ((Item*)t)->Owner())   /* a carried item moves with its carrier's square */
              continue;
            bool take = false;
            uint8 mode = MOT_SHAKE;
            if (te->HasFlag(EF_SHAKE_GLOBE))
              take = t->isCreature() || t->isItem();
            else if (te->HasFlag(EF_DANCE)) {
              mode = MOT_DANCE;
              if (t->isCreature()) { e.ETarget = t; take = isTarget(e,t); }
              }
            else if (t->isItem()) { e.ETarget = t; take = isTarget(e,t); }
            if (take) { mxs.push_back(t->x); mys.push_back(t->y); mmd.push_back(mode); }
            }
          e.ETarget = ot; e.EVictim = ov;
          if (!mxs.empty())
            MotionStart(&mxs[0], &mys[0], &mmd[0], (int)mxs.size());
          }
        const float from = fx.Clock();
        fx.Wait(globeHold);
        MotionStop();
        if (GlobeHoldHook) GlobeHoldHook(from, fx.Clock(), fx.Life());
        }
      T1->RefreshMap();
      T1->Update();
      }
      fx.Tail();
      fx.End();
      }
      /* inc-jw0hw: the globe's last stage flashes every creature it strikes,
         before any hit. */
      if (!(te && te->HasFlag(EF_WAVES)) && !FormOrderOf(te)) {   /* a wave globe flashed each creature as its waves arrived */
        Thing *struck[128];
        const int16 nStruck = GlobeStruck(e, cx, cy, struck, 128);
        EffectLight::FlashStruck(m, e.EMagic->cval, EL_AREA, e.DType, te,
            struck, nStruck);
        }
      }
    
    for(x = cx-e.vRadius; x <= cx+e.vRadius; x++)
      for(y = cy-e.vRadius; y <= cy+e.vRadius; y++)
        /* upstream: a globe/field's first pass must use Field::inArea's dist <= radius test, so lval N reaches N squares; the original source ships '<' on every platform. Observed, tools/check_area_radius.sh. inc-lmw4, not sent. */
        if ((dist(cx,cy,x,y) <= e.vRadius) && m->InBounds(x,y))
          {
            MagicXY(e,x,y);
            e.isFirstBlastXY = false;
          }
    if (!gFormMask.rise)
      FormationFinish();   /* inc-jw0hw: a fall shows the squares the loop changed (the dead rise in the strike loop below) */
    e.EXVal = cx; 
    e.EYVal = cy;

    if (!m)
      return DONE;

    /* inc-kgzx: an EF_HD_POOL effect (Undeath to Death) does not strike every
       creature in the area independently. It rolls one pool of Hit Dice from
       the effect's own pval -- the engine's already-rolled vDmg, so Maximize
       and Empower behave exactly as they do for a blast's damage -- and spends
       it on the eligible undead fewest Hit Dice first, ties to the one nearest
       the centre. A creature of EF_HD_POOL_CAP HD or more is skipped without
       touching the pool; when what remains cannot cover the next creature, the
       rest is wasted and the walk stops. A creature's Hit Dice are subtracted
       BEFORE its save, so a saved creature still spends them; the save itself,
       its SR check and the EV_MAGIC_HIT handler remain in MagicStrike, reached
       by the same ReThrow below. */
    if (te && te->HasFlag(EF_HD_POOL)) {
        struct HDPoolEntry { Creature *cr; int16 hd; int16 d; };
        struct HDPoolEntry pool[256];
        int16 poolNum = 0, p, q;
        int16 remaining = e.vDmg;

        if (HDPoolProbeOn())
            HDPoolProbe("cast centre=(%d,%d) pool=%d radius=%d\n",
                (int)cx, (int)cy, (int)remaining, (int)e.vRadius);

        MapIterate(m,t,i)
            if (dist(t->x,t->y,cx,cy) <= (int16)e.vRadius) {
                if (!t->isCreature())
                    continue;
                if (t == e.EActor && te->HasFlag(EF_CASTER_IMMUNE))
                    continue;
                e.ETarget = t;
                if (!isTarget(e,t)) {
                    if (HDPoolProbeOn())
                        HDPoolProbe("REJECT-TARGET name=\"%s\" x=%d y=%d\n",
                            (const char*)t->Name(), (int)t->x, (int)t->y);
                    continue;
                }
                if (poolNum < (int16)(sizeof(pool)/sizeof(pool[0]))) {
                    pool[poolNum].cr = (Creature*)t;
                    pool[poolNum].hd = HDPoolCreatureHD((Creature*)t);
                    pool[poolNum].d  = dist(t->x,t->y,cx,cy);
                    poolNum++;
                }
            }

        /* Fewest Hit Dice first, then nearest the centre. Insertion sort over
           the handful a burst can hold; stable, so MapIterate order breaks any
           remaining tie and the walk is deterministic. */
        for (p = 1; p < poolNum; p++) {
            struct HDPoolEntry key = pool[p];
            for (q = p - 1; q >= 0 &&
                 (pool[q].hd > key.hd ||
                  (pool[q].hd == key.hd && pool[q].d > key.d)); q--)
                pool[q + 1] = pool[q];
            pool[q + 1] = key;
        }

        for (p = 0; p < poolNum; p++) {
            if (pool[p].hd >= EF_HD_POOL_CAP) {
                if (HDPoolProbeOn())
                    HDPoolProbe("WALK name=\"%s\" x=%d y=%d hd=%d dist=%d "
                        "remaining=%d action=SKIP-CAP\n",
                        (const char*)pool[p].cr->Name(), (int)pool[p].cr->x,
                        (int)pool[p].cr->y, (int)pool[p].hd,
                        (int)pool[p].d, (int)remaining);
                continue;
            }
            if (remaining < pool[p].hd) {
                if (HDPoolProbeOn())
                    HDPoolProbe("WALK name=\"%s\" x=%d y=%d hd=%d dist=%d "
                        "remaining=%d action=WASTE-STOP\n",
                        (const char*)pool[p].cr->Name(), (int)pool[p].cr->x,
                        (int)pool[p].cr->y, (int)pool[p].hd,
                        (int)pool[p].d, (int)remaining);
                break;
            }
            if (HDPoolProbeOn())
                HDPoolProbe("WALK name=\"%s\" x=%d y=%d hd=%d dist=%d "
                    "remaining=%d action=STRIKE\n",
                    (const char*)pool[p].cr->Name(), (int)pool[p].cr->x,
                    (int)pool[p].cr->y, (int)pool[p].hd,
                    (int)pool[p].d, (int)remaining);
            remaining -= pool[p].hd;
            e.ETarget = pool[p].cr;
            e.efNum = (int8)_efNum;
            ReThrow(EV_MAGIC_STRIKE,e);
        }
        return DONE;
    }

    /* upstream: a strike that takes a thing off the map shifts every later entry of m->Things down one slot, so a
       walk by index skipped the next thing (plain control flow, no platform dependence). Observed (effect reel,
       Animate Objects: 3 of 6 floor items skipped). inc-jve92, inc-etic. Not sent. */
    std::vector<hObj> hit;
    MapIterate(m,t,i)
        if (dist(t->x,t->y,cx,cy) <= (int16)e.vRadius &&
            !(t == e.EActor && te && te->HasFlag(EF_CASTER_IMMUNE)))
          hit.push_back(t->myHandle);
    for (size_t k = 0; k < hit.size(); k++) {
        t = (Thing*)theRegistry->GetQuiet(hit[k]);
        if (!t || t->m != m || dist(t->x,t->y,cx,cy) > (int16)e.vRadius)
          continue;
        e.ETarget = t;
        e.efNum = (int8)_efNum;
        ReThrow(EV_MAGIC_STRIKE,e);
      }
    FormationFinish();   /* inc-jw0hw (Phase 5): the corpses the strikes raised stand up one at a time */
    return DONE;
  }

EvReturn Magic::ABarrier(EventInfo &e)
  {
    int16 x1,y1,x2,y2,lim, _efNum = e.efNum; 
    bool stop1, stop2;
    Creature *cr; Map *m = e.EActor->m;
    /* Later, metamagic feat to allow set hemisphere effect around
       player, like so:
           ###
          ## ##
          # @ #
          ## ##
           ###

      Hemisphere Spell
    */
    /* The ABarrier area of effect is normally only used with the
       EA_TERRAFORM archetype, and I can't guarantee its function
       with any other archetype. That said, I can't imagine how it
       would be useful with any other archetype, either. */

    if (e.EDir != NORTH && e.EDir != SOUTH && e.EDir != EAST &&
      e.EDir != WEST)
      {
        e.EActor->IPrint("A <9><Res><7> can only be erected along a cardinal direction.",
          e.eID);
        return ABORT;
      }

    if (e.EMagic->eval == EA_TERRAFORM) {
      if (GLYPH_ID_VALUE(TTER(e.EMagic->rval)->Image) == GLYPH_VDOOR)
        if (e.EDir == NORTH || e.EDir == SOUTH)
          TTER(e.EMagic->rval)->Image = 
            (TTER(e.EMagic->rval)->Image & GLYPH_ATTR_MASK) | GLYPH_HDOOR;
      if (GLYPH_ID_VALUE(TTER(e.EMagic->rval)->Image) == GLYPH_STORE_VWALL)
        if (e.EDir == NORTH || e.EDir == SOUTH)
          TTER(e.EMagic->rval)->Image = 
            (TTER(e.EMagic->rval)->Image & GLYPH_ATTR_MASK) | GLYPH_STORE_HWALL;
      }

    x1 = x2 = e.EActor->x + DirX[e.EDir];
    y1 = y2 = e.EActor->y + DirY[e.EDir];

      if (!m)
        return ABORT; 


      if (m->SolidAt(x1,y1))
      {
        e.EActor->IPrint("You can't conjure a wall into solid stone!");
        return DONE;
      }

    /* inc-jw0hw (Phase 4b): a wall with a formation order forms in it before the loop writes it; the loop then needs no pause. */
    const bool formed = FormationBarrier(e, x1, y1);
    stop1 = stop2 = false;
    /* inc-jw0hw (Phase 6b): a wall of terrain whose effect glows (Wall of Fire) lights each square from the frame it forms. */
    const bool wallLit = e.EMagic->eval == EA_TERRAFORM && !m->isGenerating() && EffectLightDecide(TEFF(e.eID), 0).lit;
    if (e.MM & MM_ENLARGE)
      lim = max(e.vRadius*2,20);
    else
      lim = max(e.vRadius,10);

    while ((!stop1) || (!stop2)) {
      if (!stop1) {
          if (m->SolidAt(x1,y1))
          stop1 = true;
        else
          {
            MagicXY(e,x1,y1);
            if (wallLit && m->TerrainAt(x1,y1) == e.EMagic->rval) StandingWallAdd(m, e.EMagic->rval, x1, y1, TEFF(e.eID));
            e.isFirstBlastXY = false;            
            lim--;
          }
          if (!m->SolidAt(x1,y1))
          for (cr=m->FCreatureAt(x1,y1);cr;cr=m->NCreatureAt(x1,y1))
            if (!cr->HasMFlag(M_INCOR))
              cr->PlaceNear(x1,y1);

        }
      if (!stop2 && ((x1 != x2) || (y1 != y2))) {
          if (m->SolidAt(x2,y2))
          stop2 = true;
        else
          {
            MagicXY(e,x2,y2);
            if (wallLit && m->TerrainAt(x2,y2) == e.EMagic->rval) StandingWallAdd(m, e.EMagic->rval, x2, y2, TEFF(e.eID));
            e.isFirstBlastXY = false;            
            lim--;
          }
          if (!m->SolidAt(x2,y2))
          for (cr=m->FCreatureAt(x2,y2);cr;cr=m->NCreatureAt(x2,y2))
            if (!cr->HasMFlag(M_INCOR))
              cr->PlaceNear(x2,y2);
        }
      x1 += DirY[e.EDir];
      y1 += DirX[e.EDir];
      x2 -= DirY[e.EDir];
      y2 -= DirX[e.EDir];
      if (wallLit) {   /* Update only flushes the screen: the light pass runs in ShowMap, so each step repaints to draw the squares formed so far lit */
        Player *wp = theGame->GetPlayer(0);
        if (wp && wp->m == m) { wp->UpdateMap = 1; T1->ShowMap(); }
        }
      if (WallSweepHook) WallSweepHook();
      T1->Update();
      if (!formed && !PossiblyPause(T1,x1,y1,15)) PossiblyPause(T1,x2,y2,15);
      /*if (lim <= 0)
        goto LimitBarrier;*/
      }

      { Thing * t; int i; 
        MapIterate(e.EMap,t,i) {
          if (t->isType(T_DOOR))
            t->SetImage();
        } 
      }

    if (wallLit) StandingWallEndForming(m, e.EMagic->rval);

    return DONE;

#if 0
    LimitBarrier:
    DPrint(e,"Since your caster level does not let you create a wall large "
      "enough to anchor itself on both sides, it ceases to form.",
      "The <EActor>'s conjured wall collapses.");
    b->Remove();
    return DONE;

    DropBarrier:
    DPrint(e,"Since there is a creature in its path, the wall ceases to form.",
      "Since there is a creature in its path, the wall ceases to form.");
    b->Remove();

#endif
  }


EvReturn Magic::AField(EventInfo &e)
  {
    Glyph g; int16 tx,ty,x, y;
    FieldDeadTargetEnter();
    if (!e.EActor || !e.EActor->m) return ABORT;
    
      /* Later, figure out if blast, hit, target, self, etc. */
    if (e.isRemove) {
      e.EMap->RemoveEffField(e.eID);
      return DONE;
      }
    else if (e.isWield) 
      e.vDuration = -1;
      
    if (TEFF(e.eID)->HasFlag(EF_GLYPH_INSECTS))
      g = '`';
    else if (TEFF(e.eID)->HasFlag(EF_GLYPH_FOG))
      g = GLYPH_FOG;
    else if (TEFF(e.eID)->HasFlag(EF_GLYPH_FLOOR))
      g = GLYPH_FLOOR;
    else
      g = GLYPH_FLOOR2;

    /* upstream: same 4-bit foreground spill as AGlobe (COL_LIGHT, COL_RAINBOW
       fields). Traced. inc-6dd41; not sent. */
    g |= GLYPH_FORE(e.EMagic->cval >= 16 ? BlastColourSets[e.EMagic->cval * 4] : e.EMagic->cval);

    tx = e.EXVal ? e.EXVal : e.ETarget ? e.ETarget->x : e.EActor->x;
    ty = e.EYVal ? e.EYVal : e.ETarget ? e.ETarget->y : e.EActor->y;
    /* upstream: a field center outside the map must not reach Map::NewField.
       The original code does the same on every platform. Observed, inc-8vxk6,
       not sent. */
    if (!e.EActor->m->InBounds(tx,ty)) return ABORT;

    e.vRadius = (int8)LevelAdjust(e.EMagic->lval,e.vCasterLev,(e.EItem && e.EItem->isItem()) ? e.EItem->GetPlus() : 0);
    e.vRadius = abs(e.vRadius); 
    if (e.MM & MM_ENLARGE)
      e.vRadius *= 2;
    else if (e.MM & MM_FOCUS)
      e.vRadius = max(1,e.vRadius/2);
    
    /* inc-jw0hw (Phase 4a): a fog bank billows outward from its source before the field takes over. */
    if (!e.isWield && !e.EActor->m->isGenerating() &&
        ((e.EMagic->rval & FI_FOG) || TEFF(e.eID)->HasFlag(EF_GLYPH_FOG)))
      FormationField(e, tx, ty, g);
    for(x = tx-e.vRadius; x <= tx+e.vRadius; x++)
      for(y = ty-e.vRadius; y <= ty+e.vRadius; y++)
        if ((dist(tx,ty,x,y) <= e.vRadius) && e.EActor->m->InBounds(x,y))
          {
            MagicXY(e,x,y);
            e.isFirstBlastXY = false;
          }
    e.EXVal = tx; 
    e.EYVal = ty;

    FormationFieldSuppress++;   /* the fog has billowed above; Map::NewField must not billow it again */
    e.EActor->m->NewField(e.EMagic->rval | (e.EMagic->aval == AR_MFIELD ? FI_MOBILE : 0),
        tx,ty,e.vRadius, g, e.vDuration,e.eID,e.EActor);
    FormationFieldSuppress--;
    /* inc-z1ba: illusory terrain marks its identifiers against the field's
       creator and spell, matching DISB_TERRAIN (src/Creature.cpp). */
    if (e.EMagic->rval & FI_ITERRAIN)
      GrantIllusionSpottedTerrain(e.EActor, e.eID);
    return DONE;
  }


// ww: Beam, Ball and Bolt should all work the same way, more or less
// let's remove these arbitrary distinctions that make beams only work on
// cardinal directions and balls occasionally do weird things ...
// If isBeam is true, we travel through creatures and continue to strike
// things.
// If isBall is true, at the end of our travels we explode outward.

/* inc-az4d2: squares in the disc of radius r: 4(x^2+y^2) <= (2r+1)^2. */
int16 Magic::BallDiscCount(int r)
  {
    int n = 0;
    for (int x = -r - 1; x <= r + 1; x++)
      for (int y = -r - 1; y <= r + 1; y++)
        if (4*(x*x + y*y) <= (2*r + 1)*(2*r + 1))
          n++;
    return (int16)n;
  }

/* inc-az4d2: how many squares a ball takes, used by the strike and by the
   prediction. lval is the radius; Enlarge doubles the disc, Focus divides it
   by 3, then the volume snaps to the nearest disc count (a tie takes the
   larger). Compared in thirds, so the division by 3 stays exact. */
int16 Magic::BallVolume(EventInfo &e, int16 lval)
  {
    const int r = lval < 0 ? 0 : lval;
    const int base = BallDiscCount(r);
    const int want3 = (e.MM & MM_ENLARGE) ? 6*base :
                      (e.MM & MM_FOCUS)   ? base : 3*base;
    int best = base, bestDiff = abs(3*base - want3);
    for (int rr = 0; rr < 100; rr++) {
      const int c = BallDiscCount(rr);
      const int diff = abs(3*c - want3);
      if (diff <= bestDiff) { best = c; bestDiff = diff; }
      if (3*c > want3 && diff > bestDiff)
        break;
      }
    return (int16)best;
  }

/* inc-az4d2: the rounded true distance of an offset: band k holds
   (2k-1)^2 < 4(x^2+y^2) <= (2k+1)^2; band 0 is the center. */
static int16 BallBand(int dx, int dy)
  {
    const int d4 = 4*(dx*dx + dy*dy);
    int k = 0;
    while ((2*k + 1)*(2*k + 1) < d4)
      k++;
    return (int16)k;
  }

/* inc-az4d2: the ball's squares, grouped by distance band. Nothing is drawn or
   struck here. Order: each step takes the whole shell of the smallest x^2+y^2
   in the frontier, only if the total stays within count; a square found behind
   that value is taken in the next step. Solid terrain and solid features are
   recorded once (kind 1, 2) and never expanded. */
void Magic::BallFill(Map &m, int16 cx, int16 cy, int16 count,
    std::vector<BallSquare> &out)
  {
    out.clear();
    /* upstream: the fill must record taken squares itself; the original marks them only by drawn glyphs (o.IsGlyphAt), so out of the player's sight it takes a square twice, and the original code does so on every platform. Observed, tools/check_ball_shape.sh C1. inc-az4d2, not sent. */
    const int sx = m.SizeX();
    std::vector<char> seen(sx * m.SizeY(), 0);
    struct Fr { int x, y, d2; };
    std::vector<Fr> frontier, shell;
    Fr c = { cx, cy, 0 };
    seen[cy*sx + cx] = 1;
    frontier.push_back(c);
    int taken = 0;
    int16 wesCount = 0; // no infinite loops
    while (!frontier.empty() && wesCount++ < 5000) {
      int d = frontier[0].d2;
      for (size_t i = 1; i < frontier.size(); i++)
        if (frontier[i].d2 < d) d = frontier[i].d2;
      shell.clear();
      std::vector<Fr> rest;
      for (size_t i = 0; i < frontier.size(); i++)
        (frontier[i].d2 == d ? shell : rest).push_back(frontier[i]);
      if (taken + (int)shell.size() > count)
        break;
      frontier.swap(rest);
      for (size_t k = 0; k < shell.size(); k++) {
        const Fr s = shell[k];
        BallSquare t = { (int16)s.x, (int16)s.y,
            BallBand(s.x - cx, s.y - cy), 0 };
        out.push_back(t);
        taken++;
        for (int j = 0; j != 8; j++) {
          const int nx = s.x + DirX[j], ny = s.y + DirY[j];
          if (!m.InBounds(nx,ny) || seen[ny*sx + nx])
            continue;
          seen[ny*sx + nx] = 1;
          BallSquare n = { (int16)nx, (int16)ny,
              BallBand(nx - cx, ny - cy), 1 };
          if (!m.At(nx,ny).Solid) {
            n.kind = 0;
            for (Feature *ft=m.FFeatureAt(nx,ny);ft;ft=m.NFeatureAt(nx,ny))
              if (ft->Flags & F_SOLID) { n.kind = 2; break; }
            }
          if (n.kind == 0) {
            Fr f = { nx, ny, (nx-cx)*(nx-cx) + (ny-cy)*(ny-cy) };
            frontier.push_back(f);
            }
          else
            out.push_back(n);
          }
        }
      }
    std::stable_sort(out.begin(), out.end(),
        [](const BallSquare &a, const BallSquare &b) { return a.ring < b.ring; });
  }

/* inc-epzc0: true when offset (dx,dy) lies within 45 degrees of aim (ax,ay),
   the 45 degree edge included: dot > 0 and cos^2 >= 1/2, in integers. */
static bool ConeAngleOK(int dx, int dy, int ax, int ay)
  {
    const int dot = dx*ax + dy*ay;
    return dot > 0 && 2*dot*dot >= (dx*dx + dy*dy)*(ax*ax + ay*ay);
  }

/* inc-epzc0: squares of a cone of whole length L (never the source): inside
   the ball's disc test and within 45 degrees of aim (ax,ay). */
int16 Magic::ConeDiscCount(int L, int ax, int ay)
  {
    int n = 0;
    for (int x = -L - 1; x <= L + 1; x++)
      for (int y = -L - 1; y <= L + 1; y++)
        if (4*(x*x + y*y) <= (2*L + 1)*(2*L + 1) && ConeAngleOK(x, y, ax, ay))
          n++;
    return (int16)n;
  }

/* inc-epzc0: the cone's volume, as BallVolume: Enlarge doubles, Focus divides
   by 3, then it snaps to the nearest whole-length cone count (a tie takes the
   larger). The count depends on the aim, so the caller passes it; the default
   is an axis aim. */
int16 Magic::ConeVolume(EventInfo &e, int16 lval, int ax, int ay)
  {
    const int r = lval < 0 ? 0 : lval;
    const int base = ConeDiscCount(r, ax, ay);
    const int want3 = (e.MM & MM_ENLARGE) ? 6*base :
                      (e.MM & MM_FOCUS)   ? base : 3*base;
    int best = base, bestDiff = abs(3*base - want3);
    for (int rr = 0; rr < 100; rr++) {
      const int c = ConeDiscCount(rr, ax, ay);
      const int diff = abs(3*c - want3);
      if (diff <= bestDiff) { best = c; bestDiff = diff; }
      if (3*c > want3 && diff > bestDiff)
        break;
      }
    return (int16)best;
  }

/* inc-epzc0: the cone's squares, grouped by BallBand from the source. Stage 1
   floods best-first by d^2 from the source and takes only in-cone squares
   (inside the length disc, within 45 degrees of the aim line; this leaves out
   the source), whole shells while they fit. Stage 2 runs only if stage 1 ran
   out of reachable cone squares with count left: it takes the open squares
   next to the taken set (the source and unreached cone squares included), by
   the least d^2 to a stage-1 square (to the source if stage 1 took none),
   whole shells while they fit. The length L is derived from count: the first
   whole length whose cone holds count squares (exact for a ConeVolume count). */
void Magic::ConeFill(Map &m, int16 sx0, int16 sy0, int16 tx, int16 ty,
    int16 count, std::vector<BallSquare> &out)
  {
    out.clear();
    const int ax = tx - sx0, ay = ty - sy0;
    int L = 0;
    while (L < 100 && ConeDiscCount(L, ax, ay) < count)
      L++;
    const int sx = m.SizeX();
    std::vector<char> seen(sx * m.SizeY(), 0);
    struct Fr { int x, y, d2; };
    std::vector<Fr> frontier, shell, cand; // cand: open, found, not in the cone flood
    seen[sy0*sx + sx0] = 1;
    int taken = 0;
    int16 wesCount = 0; // no infinite loops
    auto inCone = [&](int nx, int ny) {
      const int dx = nx - sx0, dy = ny - sy0;
      return 4*(dx*dx + dy*dy) <= (2*L + 1)*(2*L + 1) &&
          ConeAngleOK(dx, dy, ax, ay);
      };
    // expand(): record the 8 neighbors of (x,y) as BallFill does; open ones
    // go to the frontier when in the cone (stage 1), else to cand.
    auto expand = [&](int x, int y, bool stage1) {
      for (int j = 0; j != 8; j++) {
        const int nx = x + DirX[j], ny = y + DirY[j];
        if (!m.InBounds(nx,ny) || seen[ny*sx + nx])
          continue;
        seen[ny*sx + nx] = 1;
        BallSquare n = { (int16)nx, (int16)ny,
            BallBand(nx - sx0, ny - sy0), 1 };
        if (!m.At(nx,ny).Solid) {
          n.kind = 0;
          for (Feature *ft=m.FFeatureAt(nx,ny);ft;ft=m.NFeatureAt(nx,ny))
            if (ft->Flags & F_SOLID) { n.kind = 2; break; }
          }
        if (n.kind == 0) {
          Fr f = { nx, ny, (nx-sx0)*(nx-sx0) + (ny-sy0)*(ny-sy0) };
          (stage1 && inCone(nx, ny) ? frontier : cand).push_back(f);
          }
        else
          out.push_back(n);
        }
      };
    expand(sx0, sy0, true);
    Fr src = { sx0, sy0, 0 };
    cand.push_back(src);
    bool fits = true;
    while (!frontier.empty() && wesCount++ < 5000) {
      int d = frontier[0].d2;
      for (size_t i = 1; i < frontier.size(); i++)
        if (frontier[i].d2 < d) d = frontier[i].d2;
      shell.clear();
      std::vector<Fr> rest;
      for (size_t i = 0; i < frontier.size(); i++)
        (frontier[i].d2 == d ? shell : rest).push_back(frontier[i]);
      if (taken + (int)shell.size() > count)
        { fits = false; break; }
      frontier.swap(rest);
      for (size_t k = 0; k < shell.size(); k++) {
        const Fr s = shell[k];
        BallSquare t = { (int16)s.x, (int16)s.y,
            BallBand(s.x - sx0, s.y - sy0), 0 };
        out.push_back(t);
        taken++;
        expand(s.x, s.y, true);
        }
      }
    if (fits && taken < count) {
      std::vector<Fr> cone; // the stage-1 squares
      for (size_t i = 0; i < out.size(); i++)
        if (out[i].kind == 0) { Fr f = { out[i].x, out[i].y, 0 }; cone.push_back(f); }
      if (cone.empty()) cone.push_back(src);
      auto key = [&](Fr &f) {
        int best = 1 << 30;
        for (size_t i = 0; i < cone.size(); i++) {
          const int dx = f.x - cone[i].x, dy = f.y - cone[i].y;
          if (dx*dx + dy*dy < best) best = dx*dx + dy*dy;
          }
        f.d2 = best;
        };
      for (size_t i = 0; i < cand.size(); i++) key(cand[i]);
      // frontier is empty here (stage 1 ran dry), so cand is the whole list
      while (!cand.empty() && wesCount++ < 5000) {
        int d = cand[0].d2;
        for (size_t i = 1; i < cand.size(); i++)
          if (cand[i].d2 < d) d = cand[i].d2;
        shell.clear();
        std::vector<Fr> rest;
        for (size_t i = 0; i < cand.size(); i++)
          (cand[i].d2 == d ? shell : rest).push_back(cand[i]);
        if (taken + (int)shell.size() > count)
          break;
        cand.swap(rest);
        for (size_t k = 0; k < shell.size(); k++) {
          const Fr s = shell[k];
          BallSquare t = { (int16)s.x, (int16)s.y,
              BallBand(s.x - sx0, s.y - sy0), 0 };
          out.push_back(t);
          taken++;
          const size_t before = cand.size();
          expand(s.x, s.y, false);
          for (size_t i = before; i < cand.size(); i++) key(cand[i]);
          }
        }
      }
    std::stable_sort(out.begin(), out.end(),
        [](const BallSquare &a, const BallSquare &b) { return a.ring < b.ring; });
  }

/* inc-jw0hw: a lit lightning stroke is drawn as a jagged path. The line walk of
   ABallBeamBolt is replayed here; the plan only moves the glyph and the light. A
   drawn square D stays within 1 of its line square L, is exactly 1 from the
   previous D, sits on L at a creature, at both ends and where no open square is
   beside the line, and is never solid or the caster's square. Test hook: NULL
   unless a probe sets it; (-1,-1,-1,-1,0) ends an arc. */
void (*MeanderHook)(int16 lx, int16 ly, int16 dx, int16 dy, Glyph g) = NULL;

// no-family
static const int MEANDER_MAX = 160;
// end no-family
struct MeanderPlan { int n; int16 lx[MEANDER_MAX], ly[MEANDER_MAX], dx[MEANDER_MAX], dy[MEANDER_MAX]; Glyph g[MEANDER_MAX]; Glyph prev; };

static Glyph MeanderStroke(int dx, int dy)
  {
    if (dy == 0) return '-';
    if (dx == 0) return '|';
    return ((dx > 0) == (dy > 0)) ? '\\' : '/';   /* screen y grows downward */
  }

static bool MeanderOpen(Map &m, int x, int y)
  {
    Feature *ft;
    if (!m.InBounds(x,y) || m.At(x,y).Solid)
      return false;
    for (ft = m.FFeatureAt(x,y); ft; ft = m.NFeatureAt(x,y))
      if (ft->Flags & F_SOLID)
        return false;
    return true;
  }

static bool MeanderOpposite(Glyph a, Glyph b)
  { return (a == '/' && b == '\\') || (a == '\\' && b == '/'); }

/* Picks the drawn square for line square i, then the rest; false when no pick fits. */
static bool MeanderChoose(MeanderPlan &p, Map &m, Creature *actor, int i, int n, int &budget)
  {
    int16 cxs[9], cys[9]; int nc = 0, ox, oy;
    if (i == n) return true;
    if (budget-- <= 0) return false;
    p.dx[i] = p.lx[i]; p.dy[i] = p.ly[i];
    if (i == 0 || i == n-1 || m.FCreatureAt(p.lx[i],p.ly[i]))
      cxs[nc] = p.lx[i], cys[nc] = p.ly[i], nc++;
    else {
      for (oy = -1; oy <= 1; oy++)
        for (ox = -1; ox <= 1; ox++) {
          const int x = p.lx[i] + ox, y = p.ly[i] + oy;
          if (dist(x,y,p.dx[i-1],p.dy[i-1]) != 1)
            continue;
          if (dist(x,y,p.lx[i+1],p.ly[i+1]) > 1 || (x == p.lx[i+1] && y == p.ly[i+1]))
            continue;
          if ((ox || oy) && (!MeanderOpen(m,x,y) || (actor && x == actor->x && y == actor->y)))
            continue;
          cxs[nc] = x; cys[nc] = y; nc++;
          }
      if (!nc) { cxs[0] = p.lx[i]; cys[0] = p.ly[i]; nc = 1; }
      }
    while (nc) {
      const int pick = (nc > 1) ? cosmetic_random(nc) : 0;
      p.dx[i] = cxs[pick]; p.dy[i] = cys[pick];
      cxs[pick] = cxs[nc-1]; cys[pick] = cys[nc-1]; nc--;
      if (i >= 2 && MeanderOpposite(MeanderStroke(p.dx[i-1] - p.dx[i-2], p.dy[i-1] - p.dy[i-2]),
                                    MeanderStroke(p.dx[i] - p.dx[i-1], p.dy[i] - p.dy[i-1])))
        continue;
      /* the first glyph of a chain's later arc follows the last glyph of the arc before it */
      if (i == 1 && MeanderOpposite(p.prev, MeanderStroke(p.dx[1] - p.dx[0], p.dy[1] - p.dy[0])))
        continue;
      if (MeanderChoose(p, m, actor, i+1, n, budget))
        return true;
      }
    return false;
  }

static void MeanderPlanBuild(MeanderPlan &p, Map &m, Creature *actor, Creature *victim,
    bool isChain, bool isDir, int dir, int8 dirX, int8 dirY, const Fraction &slope,
    int16 sx, int16 sy, int16 cx, int16 cy, int distSoFar, int range, int warp, Glyph prevG)
  {
    Feature *ft; Fraction test; int i, n = 0;
    p.n = 0; p.prev = prevG;
    /* the same stops and the same step as the walk in ABallBeamBolt */
    while (n < MEANDER_MAX && m.InBounds(cx/2,cy/2)) {
      if (distSoFar++ >= range)
        break;
      bool stop = false;
      for (ft = m.FFeatureAt(cx/2,cy/2); ft && !stop; ft = m.NFeatureAt(cx/2,cy/2))
        if (ft->Flags & F_SOLID) {
          if (warp) warp--; else stop = true;
          }
      if (stop)
        break;
      if (m.At(cx/2,cy/2).Solid) {
        if (warp) warp--; else break;
        }
      p.lx[n] = cx/2; p.ly[n] = cy/2; n++;
      if (isDir) {
        cx += DirX[dir]*2; cy += DirY[dir]*2;
        }
      else {
        test.Set(abs((cy + dirY)-sy), abs((cx + dirX)-sx));
        if (test > slope) cx += 2 * dirX;
        else if (test < slope) cy += 2 * dirY;
        else { cx += 2 * dirX; cy += 2 * dirY; }
        }
      if (!m.InBounds(cx/2,cy/2))
        break;
      if (isChain && victim && victim->x == cx/2 && victim->y == cy/2)
        break;
      }
    p.n = n;
    /* inc-jw0hw: back-to-back opposite diagonals ("/" then "\\") never draw; the search
       picks other squares, and falls back to the line itself when none exist. */
    int budget = 20000;
    if (!MeanderChoose(p, m, actor, 0, n, budget))
      for (i = 0; i < n; i++) { p.dx[i] = p.lx[i]; p.dy[i] = p.ly[i]; }
    for (i = 0; i < n; i++) {
      if (n < 2) { p.g[i] = 0; continue; }
      const int a = (i == 0) ? 0 : i-1, b = (i == 0) ? 1 : i;   /* the step into square i; square 0 takes the step out */
      p.g[i] = MeanderStroke(p.dx[b] - p.dx[a], p.dy[b] - p.dy[a]);
      }
    /* inc-jw0hw: the line itself may turn from the arc before it ("/" then "\\"): a bar sits between them. */
    if (n >= 2 && MeanderOpposite(p.prev, p.g[0]))
      p.g[0] = (abs(p.dx[1] - p.dx[0]) >= abs(p.dy[1] - p.dy[0])) ? '-' : '|';
  }

/* inc-epzc0: the squares a cone effect strikes, from the caster's square. The
   aim is the target square, or source + 8 x direction for a direction effect
   (an aim equal to the source gives an empty cone). Strike and prediction both
   call this, so they cannot differ. */
static void ConeStrikeFill(EventInfo &e, Map &m, std::vector<BallSquare> &out)
  {
    const int16 sx = e.EActor->x, sy = e.EActor->y;
    int16 tx = sx, ty = sy;
    if (e.isDir && e.EDir != CENTER)   /* first: MagicEvent sets ETarget to the caster for a direction cast */
      { tx = sx + 8*DirX[e.EDir]; ty = sy + 8*DirY[e.EDir]; }
    else if (e.ETarget)
      { tx = e.ETarget->x; ty = e.ETarget->y; }
    else if (e.isLoc)
      { tx = e.EXVal; ty = e.EYVal; }
    else if (e.EVictim)
      { tx = e.EVictim->x; ty = e.EVictim->y; }
    /* inc-epzc0: no lval means length 5, the floor a wand beam gets (max(5,vRange) in ABallBeamBolt). */
    const int16 len = e.EMagic->lval ? e.EMagic->lval : 5;
    Magic::ConeFill(m, sx, sy, tx, ty,
        Magic::ConeVolume(e, len, tx - sx, ty - sy), out);
  }

EvReturn Magic::ABallBeamBolt(EventInfo &e)
{
  EventInfo eCopy; Feature *ft; Creature *cr;
  TEffect *te = NULL; int16 tc, j, k, ti, ac;
  static Thing* TargetList[128], *ArcList[64];
  bool isBeam, isMulti, isChain, isBall,
       isProject, wasEngulfed;
  bool isCone = false;   /* inc-epzc0: a ball-shaped strike from the caster's square */

  if (!e.EActor->m)
    return ABORT;

  if (e.MM & MM_PROJECT)
    { isBeam = true; isMulti = false;
      isChain = false; isBall = false;
      isProject = true; }
  else switch (e.EMagic ? e.EMagic->aval : AR_BEAM)
    {
      case AR_BOLT:
        isBeam = false; isMulti = false;
        isChain = false; isBall = false;
        isProject = true;
       break; 
      case AR_BEAM:
      case AR_BREATH:
        isBeam = true; isMulti = true;
        isChain = false; isBall = false;
        isProject = true;
       break;        
      case AR_RAY:
        isBeam = true; isMulti = false;
        isChain = false; isBall = false;
        isProject = true;
       break;        
      case AR_CHAIN:
        isBeam = true; isMulti = true;
        isChain = true; isBall = false;
        isProject = true;
       break;        
      case AR_BALL:
        isBeam = false; isMulti = false;
        isChain = false; isBall = true;
        isProject = true;
       break;        
      case AR_BURST:
        isBeam = false; isMulti = false;
        isChain = false; isBall = true;
        isProject = false;
       break;        
      case AR_CONE:
        isBeam = false; isMulti = false;
        isChain = false; isBall = true;
        isProject = false; isCone = true;
       break;        
    }

  #define ADD_TARGET(t)                         \
     if (tc < 127) {                            \
       for(k=ti;k!=tc;k++)                      \
         if (TargetList[k] == t)                \
           break;                               \
       if (k == tc)                             \
         TargetList[tc++] = t;                  \
       }                                        
  /* inc-jw0hw: fade the travel's light and end it. Runs before any hit. */
  #define FINISH_TRAIL                          \
     if (trail) {                               \
       if (chainProbe) Error("CHAIN_BRANCH_PROBE: fade"); \
       pat.reset();                             \
       if (!isBall) {                           \
         o.DeActivate();                        \
         overlayOff = true;                     \
         T1->ShowMap();                         \
         trail->Tail();                         \
         }                                      \
       trail->End();                            \
       trail.reset();                           \
       }
  tc = 0; ti = 0; ac = 0;

  if (e.eID) te = TEFF(e.eID);

  // ww: WarpCount 
  int16 WarpCount;
  if (e.MM & MM_WARP)
    WarpCount = max(2,3+e.EActor->Mod(A_INT));
  else
    WarpCount = 0;

  int ourEvent = e.isNAttack ? EV_HIT : EV_MAGIC_STRIKE;

  // use the default colour unless we're transmuting the elemental type
  int16 Color = e.EMagic ? e.EMagic->cval : 1 + random(15);
  if ((e.MM & MM_TRANSMUTE) || !e.EMagic || e.EMagic->aval == AR_BREATH)
    switch(e.DType) {
      case AD_ACID: Color = GREEN; break;
      case AD_COLD: Color = SKYBLUE; break;
      case AD_DISN: Color = EMERALD; break;
      case AD_DREX: case AD_DRST: case AD_DRCO: Color = SHADOW; break;
      case AD_ELEC: Color = YELLOW; break;
      case AD_FIRE: Color = RED; break;
      case AD_SONI: Color = WHITE; break;
      case AD_SUNL: Color = YELLOW; break;
      case AD_TOXI: Color = PURPLE; break;
    }

  // glyph (colour set below) 
  int16 g = GLYPH_BLAST;

  // where do we start? 
  int16 sx, sy, cx, cy; 
  sx=cx=e.EActor->x*2;
  sy=cy=e.EActor->y*2;

  int8 dirX = 0, dirY = 0;
  // if we're not a direction, keep track of slopes
  bool AdjustDone = false;
  Fraction slope, test;

  // inc-jw0hw: a beam or missile lights its path; the light ends before any hit.
  std::unique_ptr<EffectLight> trail;
  std::unique_ptr<ColorPattern> pat;   /* inc-jw0hw: set while an EF_COLOR_PATTERN effect travels */
  bool overlayOff = false;
  MeanderPlan meander; int meanderAt = 0; bool meanders = false; Glyph meanderPrevG = 0;
  // do we think something happened? 
  bool vis = true; 
    if (!e.EActor->isBlind())
    e.isSomething = true; 

  // minimum range for wand beams ...
  if (isBeam && e.EItem && 
      (e.EItem->isType(T_WAND) || e.EItem->isType(T_POTION)))
    e.vRange = max(5,e.vRange);
  
  // map overlay 
  Map &m = *(e.EActor->m);

  Overlay &o = e.EActor->m->ov;
  o.Activate();

  int distSoFar = 0;
  int16 chainPx = 0, chainPy = 0;   /* inc-nrxo8: the primary's square, where every secondary arc starts */
  Glyph chainPrevG = 0;
  const bool chainProbe = isChain && getenv("INCURSION_CHAIN_BRANCH_PROBE") != NULL;   /* inc-nrxo8 */

  Thing * possTarget = NULL;
  bool hitSelf = false;
  int16 boltX = 0, boltY = 0;
  /* inc-s87gl: a bolt with no chosen creature -- candidates on its path,
     the next one to test, the cover penalty, and the one roll's total. */
  Creature *lofCands[1024]; int16 lofCount = 0, lofIdx = 0, lofTotal = 0;
  int8 lofPenalty = 0; bool lofActive = false;

  wasEngulfed = false;
  // inc-w91w: a remotely sprung ball/burst starts at the trap, without travel.
  if (e.remoteTrapID && isBall && !isCone && e.isLoc) {
      sx=cx=e.remoteTrapX*2; sy=cy=e.remoteTrapY*2;
      goto DoneProject;
  }
  /* inc-jw0hw: a ball that follows a bolt in one effect bursts where the bolt struck; it does not fly again. */
  if (isBall && isProject && LastBoltTake(e, boltX, boltY)) {
      sx=cx=boltX*2; sy=cy=boltY*2;
      goto DoneProject;
  }
  if (e.EActor->HasStati(ENGULFED))
    {
      if (isBall)
        {
          ADD_TARGET(e.EActor);
          ADD_TARGET(e.EActor->GetStatiObj(ENGULFED));
        }
      else if ((e.isLoc && (e.EXVal == e.EActor->x && e.EYVal == e.EActor->y)) || 
               (e.isDir && (e.EDir == CENTER)) || 
               (!e.isDir && !e.isLoc && e.EActor == e.EVictim))
        {
          ADD_TARGET(e.EActor);
        }
      else {
        ADD_TARGET(e.EActor->GetStatiObj(ENGULFED));
        }
      wasEngulfed = true;
      goto DoHits;
    }
  
  
  /* inc-epzc0: a cone starts at the caster; it has no flight. */
  if (isCone)
    goto DoneProject;

  // if you're intentionally striking yourself, skip the travel phase
  if ((e.isLoc && (e.EXVal == e.EActor->x && e.EYVal == e.EActor->y)) || 
      (e.isDir && (e.EDir == CENTER)) || 
      (!e.isDir && !e.isLoc && e.EActor == e.EVictim))
  {
    ADD_TARGET(e.EActor);
    hitSelf = true;
    EventInfo eCopy;
    eCopy = e; eCopy.isLoc = true;
    eCopy.EXVal = e.EActor->x; 
    eCopy.EYVal = e.EActor->y;
    MagicXY(eCopy,e.EActor->x,e.EActor->y);
    goto DoneProject; 
  }
  
    if (e.EVictim && !e.isDir)
      if (e.EActor->x == e.EVictim->x &&
          e.EActor->y == e.EVictim->y)
        {
          ADD_TARGET(e.EVictim);
          goto DoneProject;
        }
  
  /* inc-jw0hw: a pillar (EF_PILLAR) falls onto the target square from the top of the view; no projectile leaves the caster. */
  if (isBall && te && te->HasFlag(EF_PILLAR)) {
      const Thing *tt = e.ETarget ? e.ETarget : (e.isLoc ? NULL : e.EVictim);
      const int16 px = tt ? tt->x : e.EXVal, py = tt ? tt->y : e.EYVal;
      PillarFall(m, e, te, Color, px, py);
      sx=cx=px*2; sy=cy=py*2;
      goto DoneProject;
  }

  if (!isProject)
    { if (dist(e.EActor->x,e.EActor->y,e.EXVal,e.EYVal) > e.vRange)
        return ABORT;
      sx=cx=e.EXVal*2;
      sy=cy=e.EYVal*2;
      goto DoneProject; }

  /* inc-30ps rework, item 4: "A shot with no chosen creature", docs/specs/
     2026-09-21-line-of-fire-spec.md, applied to a bolt or ray exactly as
     Creature::RAttack (src/Fight.cpp) already applies it to an arrow. One
     candidate along the whole path is the target, resolved normally with
     no penalty; more than one compares a single roll, at a flat -4,
     against each candidate's own TouchDef in turn, nearest the shooter
     first -- the first the roll beats is struck. No saving throw and no
     band here: there is no intended target to supply a DC. isMulti
     effects (beam, breath, chain) strike everyone by design and are
     unaffected; ball/burst and a natural attack are unchanged, out of
     scope here as in PredictVictimsOfBallBeamBolt's matching branch. */
  /* inc-55jl item 6: a real direction cast (EDir != CENTER -- CENTER is
     "at myself" and is already sent to DoneProject by the self-hit
     shortcut above, so it never reaches here) arrives with EVictim
     already set to the caster by MagicEvent's own fallback (:774, upstream,
     shared by every effect archetype -- left alone). That fallback's mark
     is not a chosen creature; treat it as none, exactly as a genuine
     !EVictim square aim is, so a bolt or ray fired down a corridor takes
     this walk instead of the branch below it that can only ever find a
     target by re-crossing the caster's own square -- which a shot moving
     AWAY from the caster never does. */
  if ((!e.EVictim ||
       (e.isDir && e.EDir != CENTER && e.EVictim == e.EActor)) &&
      !isMulti && !isBall && !e.isNAttack) {
      PredictVictimsOfBallBeamBolt(e, isBeam, false, false, lofCands,
          lofCount, false);
      if (lofCount > 128) /* item 5: clamp, matching Fight.cpp */
          lofCount = 128;
      lofPenalty = (lofCount == 1) ? 0 : LineOfFireCoverPenalty(1);
      /* inc-s87gl: the shot flies the travel loop below; the one roll and
         the strike happen when the flight reaches a candidate's square. */
      lofActive = lofCount > 0;
  }

   NextChain:
   if (chainProbe) Error("CHAIN_BRANCH_PROBE: arc %d start %d,%d", (int)e.vChainCount, (int)(cx/2), (int)(cy/2));

   if (e.EVictim)
     ArcList[ac++] = e.EVictim;

  // where are we going? 
  // if (!e.isLoc && !e.isDir) {
  if (e.ETarget) {
    e.EXVal = e.ETarget->x;
    e.EYVal = e.ETarget->y;
  }
  if (!e.isDir) {
    // first, handle degenerate cases to avoid slope division by 0
    if (e.EXVal * 2 == cx) {
      e.isDir = true;
      e.EDir = (sy < e.EYVal * 2) ? SOUTH : NORTH;
    } else if (e.EYVal * 2 == cy) {
      e.isDir = true;
      e.EDir = (sx < e.EXVal * 2) ? EAST : WEST;
    } else { 
      dirX = (e.EXVal * 2 == cx) ? 0 : ((e.EXVal*2 >= cx) ? 1 : -1);
      dirY = (e.EYVal * 2 == cy) ? 0 : ((e.EYVal*2 >= cy) ? 1 : -1);
      slope.Set(abs((e.EYVal*2 - dirY) - cy), 
          abs((e.EXVal*2 - dirX) - cx)); 
    } 
  }


  // travel! 
  if (overlayOff) { o.Activate(); overlayOff = false; }
  if (!hitSelf)
    trail.reset(new EffectLight(&m, Color, isMulti ? EL_BEAM : EL_MISSILE, e.DType, TEFF(e.eID)));
  pat.reset();
  if (!hitSelf && EffectStepHook) EffectStepHook(ES_TRAVEL, e.EActor->x, e.EActor->y, 0);
  if (trail && !isBall && PatternOn(te))
    pat.reset(new ColorPattern(*trail, o));
  meanders = false; meanderAt = 0;
  if (!hitSelf && isMulti && e.DType == AD_ELEC && EffectLightDecide(TEFF(e.eID), e.DType).lit) {
    MeanderPlanBuild(meander, m, e.EActor, e.EVictim, isChain, e.isDir, e.EDir, dirX, dirY, slope,
        sx, sy, cx, cy, distSoFar, e.vRange, WarpCount, meanderPrevG);
    meanders = meander.n > 0;
    if (meander.n >= 2) meanderPrevG = meander.g[meander.n-1];
    }
    while(!hitSelf && m.InBounds(cx/2,cy/2)) {

    // are we out of range? 
    if (distSoFar++ >= e.vRange)
      break; 

      // features are things like doors and gravestones
      for (ft=m.FFeatureAt(cx/2,cy/2);ft;ft=m.NFeatureAt(cx/2,cy/2))
        if (ft->Flags & F_SOLID)
          {
            ADD_TARGET(ft);
            if (WarpCount)
              WarpCount--;
            else
              goto DoneProject;
          }

    // can we pass through this solid wall? 
      if (m.At(cx/2,cy/2).Solid) {
      // i.e., wand of fire vs. wall of ice
      eCopy = e; eCopy.isLoc = true;
      eCopy.EXVal = cx / 2; 
      eCopy.EYVal = cy / 2;
      MagicXY(eCopy,cx/2,cy/2); 
      if (m.At(cx/2,cy/2).Solid) {
        if (WarpCount)
          WarpCount--;
        else
          break;
        }
      if (!isMulti)
        break;
      }

    /* upstream: a bolt or beam glyph draws only where the player has line
       of sight, as light does, dark or not. `vis = true` at the top never
       closed, so every square drew. Original source, every platform.
       Observed via tools/check_unseen_spell_glyphs.sh; inc-9r189, not sent. */
    if (chainProbe) Error("CHAIN_BRANCH_PROBE: step %d arc %d %d,%d", distSoFar, (int)e.vChainCount, (int)(cx/2), (int)(cy/2));
    vis = PossiblyPause(T1,cx/2,cy/2,0);


    int16 drawX = cx/2, drawY = cy/2; Glyph drawG = g;
    if (meanders && meanderAt < meander.n && meander.lx[meanderAt] == cx/2 &&
        meander.ly[meanderAt] == cy/2) {
      drawX = meander.dx[meanderAt]; drawY = meander.dy[meanderAt];
      if (meander.g[meanderAt]) drawG = meander.g[meanderAt];
      }
    meanderAt++;

    if (vis) {
      uint16 colour; 
      if (isBeam) 
        colour = BlastColourSets[(Color * 4)+random(4)];
      else 
        colour = BlastColourSets[Color * 4];
      if (!pat) o.AddGlyph(drawX,drawY, drawG | GLYPH_FORE(colour));
      if (GlyphDrawHook) GlyphDrawHook(5,drawX,drawY); /* inc-9r189 probe */
      if (EffectStepHook) EffectStepHook(ES_STEP, drawX, drawY, drawG | GLYPH_FORE(colour));
      if (meanders && MeanderHook) MeanderHook(cx/2,cy/2,drawX,drawY,drawG);
      if (!pat) o.ShowGlyphs();
      if (trail) {
        if (isMulti) trail->Light(drawX,drawY);
        else trail->MoveTo(cx/2,cy/2);
        if (pat) pat->Square(drawX,drawY,!isBeam);
        trail->Refresh();
        }
      if (trail) {
        if (PossiblyPause(T1,cx/2,cy/2,0)) {
          if (pat) pat->Wait(35);
          else trail->Wait(35);
          }
      } else
        PossiblyPause(T1,cx/2,cy/2,35);
      if (!isBeam) {
        o.DeActivate();
        o.Activate();
        }
    }

    {
      EventInfo eCopy;
      eCopy = e; eCopy.isLoc = true;
      eCopy.EXVal = cx / 2; 
      eCopy.EYVal = cy / 2;
      MagicXY(eCopy,cx/2,cy/2); 
    }
    // move to the next spot! 
    if (e.isDir) {
      cx += DirX[e.EDir]*2;
      cy += DirY[e.EDir]*2;
      // beams get special pretty glyphs
      if (isBeam) switch (e.EDir) {
        case NORTH: case SOUTH: g='|'; break;
        case EAST: case WEST: g='-'; break;
        case NORTHEAST: case SOUTHWEST: g='/'; break;
        case NORTHWEST: case SOUTHEAST: g='\\'; break;
        default: g='*';
      }
    }
    else if (!isBeam && (!AdjustDone) && dist(cx/2,cy/2,e.EXVal,e.EYVal)==1) {
      AdjustDone = true;
      cx = e.EXVal*2;
      cy = e.EYVal*2;        
    }
    else {
      // ww: FIXME: currently diagonal beams don't go as far as they should
      test.Set(abs((cy + dirY)-sy), abs((cx + dirX)-sx));
      if (test > slope) {
        cx += 2 * dirX;
        if (isBeam) g = '-'; 
      } else if (test < slope) {
        cy += 2 * dirY;
        if (isBeam) g = '|'; 
      } else {
        cx += 2 * dirX;
        cy += 2 * dirY;
        if (isBeam) {
          if ((dirX < 0 && dirY < 0) /* NE */ ||
              (dirX > 0 && dirY > 0) /* SW */)
            g = '\\';
          else
            g= '/';
        } 
      }
    }
    if (!m.InBounds(cx/2,cy/2))
      break;

    /* inc-3hklb: fire that travels burns the unowned items lying on each square
       it enters, as a ball burns those in its area. The same fire-only test as
       Magic::isTarget; every other element collects none. Reasoned; not sent. */
    if (e.DType == AD_FIRE && e.EMagic && e.EMagic->eval == EA_BLAST && !isBall)
      for (Thing *ft2=m.FirstAt(cx/2,cy/2);ft2;ft2=m.NextAt(cx/2,cy/2))
        if (ft2->isItem() && !((Item*)ft2)->Owner())
          { ADD_TARGET(ft2); }

    if (lofActive) {
      /* One roll for the whole shot (inc-55jl item 5): the first candidate
         rolls ReThrow(EV_STRIKE), which applies the effect on a hit through
         Strike's own DoHit; a later candidate the same total beats takes
         the explicit EV_MAGIC_STRIKE. Struck creatures never join
         TargetList, so DoHits cannot roll a second time. */
      /* Candidates are each square's head creature, in path order. */
      if (lofIdx < lofCount && lofCands[lofIdx]->x==cx/2 &&
                               lofCands[lofIdx]->y==cy/2) {
        Creature *c = lofCands[lofIdx];
        if (lofIdx == 0) {
          EventInfo se = e;
          se.ETarget = c;
          /* Strike() takes its range-dependent vHit from EXVal/EYVal, so aim
             at the creature, not at the shot's aim point. */
          se.EXVal   = c->x;
          se.EYVal   = c->y;
          se.vHit    = (int8)e.EActor->GetBAB(S_ARCHERY);
          se.vDef    = (int8)((int8)c->TouchDef + lofPenalty);
          se.vThreat = 20;
          se.AType   = A_SPEL;
          /* se.Dmg's dice are consumed by a hit: capture them first. */
          LOFSetLastDmg(se.Dmg, se.DType);
          ReThrow(EV_STRIKE, se);
          LOFSetLastVHit(se.vHit);
          if (se.isHit)
            goto OuterBreak;
          lofTotal = se.vHit + se.vRoll;
        } else if (lofTotal >= (int8)c->TouchDef + lofPenalty) {
          /* Land the hit directly: DoHits would enter MagicStrike's kludge
             branch again and roll a second time. */
          EventInfo re2 = e;
          re2.ETarget = c;
          re2.EVictim = c;
          re2.isHit   = true;
          re2.AType   = A_SPEL;
          ReThrow(EV_MAGIC_STRIKE, re2);
          goto OuterBreak;
        }
        lofIdx++;
      }
    } else if (isMulti) {
      /* Beams, breaths and chains: unchanged. They strike everything in
         the line by design (see "The rule" in
         docs/specs/2026-09-21-line-of-fire-spec.md, "Phase 3"). */
      if (e.EVictim && e.EVictim->x==cx/2 &&
                       e.EVictim->y==cy/2)
        { ADD_TARGET(e.EVictim)
          if (isChain)
            break; }
      for(cr=m.FCreatureAt(cx/2,cy/2);cr;cr=m.NCreatureAt(cx/2,cy/2))
        if (cr!=e.EActor || e.vChainCount != 0)
          if (cr != e.EVictim)
            { ADD_TARGET(cr); }
    } else if (isBall || e.isNAttack || !e.EVictim) {
      /* Out of scope for inc-30ps phase 3: AR_BALL/AR_BURST (a different
         mechanic -- an area effect, not a single ranged touch attack; see
         the report to Brian), a natural attack (isNAttack, which never
         rolls through MagicStrike here), and a bolt with no chosen
         creature to route the cover rule around. Preserved exactly as
         upstream had it. */
      if (e.EVictim && e.EVictim->x==cx/2 &&
                       e.EVictim->y==cy/2)
        { ADD_TARGET(e.EVictim)
          if (!isBeam)
            break; }
      for(cr=m.FCreatureAt(cx/2,cy/2);cr;cr=m.NCreatureAt(cx/2,cy/2))
        if (cr!=e.EActor || e.vChainCount != 0)
          {
            if (cr != e.EVictim)
              { ADD_TARGET(cr); }
            goto OuterBreak;
          }
    } else {
      /* upstream: a bolt or ray must reach the creature the caster chose,
         not whichever body the line-of-fire walk meets first -- the old
         ADD_TARGET(cr); if (!isMulti) goto OuterBreak; here added the
         first creature crossed and stopped before e.EVictim's own square
         was ever reached. Tier Reasoned (the walk depends on no integer
         width, typedef or platform). Tracking id inc-30ps.3. Not sent to
         rmtew. */

      /* inc-30ps phase 3: pass every intervening body and reach e.EVictim's
         own square. The cover-and-band rule itself (docs/specs/2026-09-21-
         line-of-fire-spec.md, "Phase 3") is resolved upstream of this walk,
         in Magic::MagicStrike's kludge branch: for an EF_ATTACK effect it
         has already rolled once against the cover-adjusted touch defence
         and, on a miss, already reassigned e.EVictim to whichever body the
         band named, before this function was even called a second time. An
         unerring effect (no EF_ATTACK) never enters that branch, so
         e.EVictim here is simply whichever creature the caster chose.
         Either way, this walk's only remaining job is to get there.
         inc-30ps rework, item 6: a ray, and a projected touch spell
         (MM_PROJECT), also land in this branch (isMulti is false for
         both in the dispatch above) -- deliberately: a ray is a bolt for
         this rule, and MagicStrike's guard now rolls a projected touch
         spell the same way. */
      if (e.EVictim->x==cx/2 && e.EVictim->y==cy/2) {
        ADD_TARGET(e.EVictim);
        goto OuterBreak;
      }
    }

    // finally, if we aimed at *this specific spot* (e.g., to throw a
    // fireball in empty middle square between two enemies), stop here
      if (cx / 2 == e.EXVal && cy / 2 == e.EYVal && !isBeam) {
        for (ft=m.FFeatureAt(cx/2,cy/2);ft;ft=m.NFeatureAt(cx/2,cy/2)) {
          ADD_TARGET(ft);
          }
        break; 
        }
    }
  OuterBreak:

  if (meanders && MeanderHook) MeanderHook(-1,-1,-1,-1,0);
  if (chainProbe) Error("CHAIN_BRANCH_PROBE: arc %d end %d,%d target %d,%d", (int)e.vChainCount, (int)(cx/2), (int)(cy/2), e.ETarget ? (int)e.ETarget->x : -1, e.ETarget ? (int)e.ETarget->y : -1);
  /* inc-nrxo8: Chain Lightning branches: the primary's light stays, every secondary arc is chosen from the primary's square, and
     all of them are drawn together, one square each per step, then fade together. */
  if (isChain && e.vChainCount == 0 && !hitSelf && trail)
    {
      struct ChainHookRec { int16 lx, ly, dx, dy; Glyph g; };
      struct ChainArc {
        Thing *tgt; int16 sx, sy, cx, cy; int8 dirX, dirY; bool isDir; int dir;
        Fraction slope; int dist; Glyph g; MeanderPlan plan; int at; bool meanders, done;
        std::vector<Thing*> mine; std::vector<ChainHookRec> hooks;
        ChainArc() : tgt(NULL), sx(0), sy(0), cx(0), cy(0), dirX(0), dirY(0), isDir(false), dir(0),
                     dist(0), g(0), at(0), meanders(false), done(false) { plan.n = 0; plan.prev = 0; }
      };
      std::vector<ChainArc> arcs;
      chainPx = cx; chainPy = cy; chainPrevG = meanderPrevG;
      e.vChainCount = 1;
      /* every secondary target, nearest to the primary first; each creature is the target of at most one arc */
      for (int16 n = 1; n <= e.vChainMax && ac < 63; n++)
        {
          Thing *t, *best = NULL; int16 bdist = 1000;
          for (t = m.FirstThing(); t; t = m.NextThing())
            {
              if (dist(chainPx/2,chainPy/2,t->x,t->y) > e.vRange)
                continue;
              /* Don't arc to doors and such */
              if (!(t->isItem() || t->isCreature()))
                continue;
              /* Don't arc to items unless we affect them */
              if (t->isItem() && !TEFF(e.eID)->HasFlag(EF_AFFECTS_ITEMS))
                continue;
              /* Don't arc to friends unless benevolent effect */
              if (t->isCreature())
                if (((Creature*)t)->isFriendlyTo(e.EActor))
                  if (!TEFF(e.eID)->HasFlag(EF_NOTBAD))
                    continue;
              /* Don't arc to same target twice */
              if (t == e.EVictim)
                continue;
              bool arced = false;
              for (int16 i=0;i!=ac;i++)
                if (t == ArcList[i])
                  arced = true;
              if (arced)
                continue;
              /* Need clear line of fire */
              if (!m.LineOfFire(chainPx/2,chainPy/2,t->x,t->y,e.EActor))
                continue;
              /* Choose the closest valid target; equally near ones are chosen at random. */
              if ((dist(chainPx/2,chainPy/2,t->x,t->y) < bdist) ||
                  (dist(chainPx/2,chainPy/2,t->x,t->y) == bdist && !random(2)))
                {
                  best = t;
                  bdist = dist(chainPx/2,chainPy/2,t->x,t->y);
                }
            }
          if (bdist == 1000)
            break;
          ArcList[ac++] = best;
          ChainArc a;
          a.tgt = best; a.sx = a.cx = chainPx; a.sy = a.cy = chainPy; a.g = g;
          if (best->x*2 == a.cx)
            { a.isDir = true; a.dir = (a.sy < best->y*2) ? SOUTH : NORTH; }
          else if (best->y*2 == a.cy)
            { a.isDir = true; a.dir = (a.sx < best->x*2) ? EAST : WEST; }
          else
            {
              a.dirX = (best->x*2 >= a.cx) ? 1 : -1;
              a.dirY = (best->y*2 >= a.cy) ? 1 : -1;
              a.slope.Set(abs((best->y*2 - a.dirY) - a.cy), abs((best->x*2 - a.dirX) - a.cx));
            }
          if (e.DType == AD_ELEC && EffectLightDecide(TEFF(e.eID), e.DType).lit)
            {
              e.ETarget = best;
              MeanderPlanBuild(a.plan, m, e.EActor, e.EVictim, isChain, a.isDir, a.dir, a.dirX, a.dirY, a.slope,
                  a.sx, a.sy, a.cx, a.cy, 0, e.vRange, WarpCount, chainPrevG);
              a.meanders = a.plan.n > 0;
            }
          arcs.push_back(a);
        }
      for (size_t i = 0; i != arcs.size(); i++)
        {
          if (chainProbe) Error("CHAIN_BRANCH_PROBE: arc %d start %d,%d", (int)(i+1), (int)(chainPx/2), (int)(chainPy/2));
          if (EffectStepHook) EffectStepHook(ES_TRAVEL, e.EActor->x, e.EActor->y, 0);
        }
      /* one square of one arc: the loop body above, run for each unfinished arc in turn. Returns false when the arc ends. */
      bool anyVis = false; int16 visX = 0, visY = 0;
      auto chainStep = [&](ChainArc &a, int n, int step) -> bool
        {
          Feature *aft; Creature *acr;
          #define ADD_ARC_TARGET(t)                                  \
            if (tc < 127) {                                          \
              bool dup = false;                                      \
              if ((t) != a.tgt)                                      \
                for (int16 q2 = 0; q2 != ac; q2++)                   \
                  if (ArcList[q2] == (t)) dup = true;                \
              for (size_t q = 0; q != a.mine.size(); q++)            \
                if (a.mine[q] == (t)) dup = true;                    \
              if (!dup) { TargetList[tc++] = (t); a.mine.push_back(t); } \
            }
          if (!m.InBounds(a.cx/2,a.cy/2))
            return false;
          if (a.dist++ >= e.vRange)
            return false;
          for (aft=m.FFeatureAt(a.cx/2,a.cy/2);aft;aft=m.NFeatureAt(a.cx/2,a.cy/2))
            if (aft->Flags & F_SOLID)
              {
                ADD_ARC_TARGET(aft);
                if (WarpCount)
                  WarpCount--;
                else
                  return false;
              }
          if (m.At(a.cx/2,a.cy/2).Solid) {
            EventInfo sc = e; sc.isLoc = true;
            sc.EXVal = a.cx / 2; sc.EYVal = a.cy / 2;
            MagicXY(sc,a.cx/2,a.cy/2);
            if (m.At(a.cx/2,a.cy/2).Solid) {
              if (WarpCount)
                WarpCount--;
              else
                return false;
              }
            }
          if (chainProbe) Error("CHAIN_BRANCH_PROBE: step %d arc %d %d,%d", step, n, (int)(a.cx/2), (int)(a.cy/2));
          const bool avis = PossiblyPause(T1,a.cx/2,a.cy/2,0);
          int16 drawX = a.cx/2, drawY = a.cy/2; Glyph drawG = a.g;
          if (a.meanders && a.at < a.plan.n && a.plan.lx[a.at] == a.cx/2 && a.plan.ly[a.at] == a.cy/2) {
            drawX = a.plan.dx[a.at]; drawY = a.plan.dy[a.at];
            if (a.plan.g[a.at]) drawG = a.plan.g[a.at];
            }
          a.at++;
          if (avis) {
            const uint16 colour = BlastColourSets[(Color * 4)+random(4)];
            if (!pat) o.AddGlyph(drawX,drawY, drawG | GLYPH_FORE(colour));
            if (GlyphDrawHook) GlyphDrawHook(5,drawX,drawY);
            if (EffectStepHook) EffectStepHook(ES_STEP, drawX, drawY, drawG | GLYPH_FORE(colour));
            if (a.meanders && MeanderHook) { ChainHookRec hr = { (int16)(a.cx/2), (int16)(a.cy/2), drawX, drawY, drawG }; a.hooks.push_back(hr); }
            trail->Light(drawX,drawY);
            if (pat) pat->Square(drawX,drawY,!isBeam);
            anyVis = true; visX = a.cx/2; visY = a.cy/2;
            }
          {
            EventInfo sc = e; sc.isLoc = true;
            sc.EXVal = a.cx / 2; sc.EYVal = a.cy / 2;
            MagicXY(sc,a.cx/2,a.cy/2);
          }
          if (a.isDir) {
            a.cx += DirX[a.dir]*2;
            a.cy += DirY[a.dir]*2;
            switch (a.dir) {
              case NORTH: case SOUTH: a.g='|'; break;
              case EAST: case WEST: a.g='-'; break;
              case NORTHEAST: case SOUTHWEST: a.g='/'; break;
              case NORTHWEST: case SOUTHEAST: a.g='\\'; break;
              default: a.g='*';
            }
          } else {
            Fraction atest;
            atest.Set(abs((a.cy + a.dirY)-a.sy), abs((a.cx + a.dirX)-a.sx));
            if (atest > a.slope) {
              a.cx += 2 * a.dirX;
              a.g = '-';
            } else if (atest < a.slope) {
              a.cy += 2 * a.dirY;
              a.g = '|';
            } else {
              a.cx += 2 * a.dirX;
              a.cy += 2 * a.dirY;
              if ((a.dirX < 0 && a.dirY < 0) || (a.dirX > 0 && a.dirY > 0))
                a.g = '\\';
              else
                a.g = '/';
            }
          }
          if (!m.InBounds(a.cx/2,a.cy/2))
            return false;
          if (a.tgt->x==a.cx/2 && a.tgt->y==a.cy/2)
            { ADD_ARC_TARGET(a.tgt); return false; }
          for(acr=m.FCreatureAt(a.cx/2,a.cy/2);acr;acr=m.NCreatureAt(a.cx/2,a.cy/2))
            if (acr != (Creature*)a.tgt)
              { ADD_ARC_TARGET(acr); }
          return true;
          #undef ADD_ARC_TARGET
        };
      size_t live = arcs.size();
      for (int step = 1; live; step++)
        {
          anyVis = false;
          for (size_t i = 0; i != arcs.size(); i++)
            {
              ChainArc &a = arcs[i];
              if (a.done) continue;
              e.ETarget = a.tgt; e.EXVal = a.tgt->x; e.EYVal = a.tgt->y;
              e.isDir = a.isDir; e.EDir = a.dir;
              if (!chainStep(a, (int)(i+1), step))
                {
                  a.done = true; live--;
                  if (chainProbe) Error("CHAIN_BRANCH_PROBE: arc %d end %d,%d target %d,%d", (int)(i+1), (int)(a.cx/2), (int)(a.cy/2), (int)a.tgt->x, (int)a.tgt->y);
                }
            }
          if (anyVis)
            {
              if (!pat) o.ShowGlyphs();
              trail->Refresh();
              if (PossiblyPause(T1,visX,visY,0)) {
                if (pat) pat->Wait(35);
                else trail->Wait(35);
                }
            }
        }
      if (MeanderHook)
        for (size_t i = 0; i != arcs.size(); i++)
          if (arcs[i].meanders)
            {
              for (size_t q = 0; q != arcs[i].hooks.size(); q++)
                MeanderHook(arcs[i].hooks[q].lx, arcs[i].hooks[q].ly, arcs[i].hooks[q].dx, arcs[i].hooks[q].dy, arcs[i].hooks[q].g);
              MeanderHook(-1,-1,-1,-1,0);
            }
      e.isDir = false;
      e.vChainCount = 1 + (int)arcs.size();
      FINISH_TRAIL
      goto DoneChain;
    }
  /* inc-jw0hw: the travel is over; fade the light and end it before any hit. */
  FINISH_TRAIL

  if (isChain)
    {
      Thing *t, *best; int16 bdist;
      /* inc-nrxo8: d20 Chain Lightning; every secondary arc starts at the primary's square. */
      if (e.vChainCount == 0)
        { chainPx = cx; chainPy = cy; chainPrevG = meanderPrevG; }
      e.vChainCount++;
      if (e.vChainCount > e.vChainMax)
        goto DoneChain;
      
      bdist = 1000;
      for (t = m.FirstThing(); t; t = m.NextThing())
        {
          if (dist(chainPx/2,chainPy/2,t->x,t->y) > e.vRange)
            continue;
          
          /* Don't arc to doors and such */
          if (!(t->isItem() || t->isCreature()))
            continue;
          
          /* Don't arc to items unless we affect them */
          if (t->isItem() && !TEFF(e.eID)->HasFlag(EF_AFFECTS_ITEMS))
            continue;
          
          /* Don't arc to friends unless benevolent effect */
          if (t->isCreature())
            if (((Creature*)t)->isFriendlyTo(e.EActor))
             if (!TEFF(e.eID)->HasFlag(EF_NOTBAD))
                continue;
          
          /* Don't arc to same target twice */
          if (t == e.EVictim)
            continue;
          
              
          for (int16 i=0;i!=ac;i++)
            if (t == ArcList[i])
              { goto OuterContinue; }
              
          /* Need clear line of fire */
          if (!m.LineOfFire(chainPx/2,chainPy/2,t->x,t->y,e.EActor))
            continue;
          
          /* Choose the closest valid target to arc to; if there
             are multiple targets the same distance away, it should
             be random which one we arc to. */
          if ((dist(chainPx/2,chainPy/2,t->x,t->y) < bdist) || 
              (dist(chainPx/2,chainPy/2,t->x,t->y) == bdist && !random(2)))
            {  
              best = t;
              bdist = dist(chainPx/2,chainPy/2,t->x,t->y);
            }   
          
          OuterContinue:;
        }
        
      if (bdist != 1000)
        {
          distSoFar = 0;
          sx = cx = chainPx;
          sy = cy = chainPy;
          meanderPrevG = chainPrevG;
          e.ETarget = best;
          e.EXVal = best->x;
          e.EYVal = best->y;
          e.isDir = false;
          ti = max(0,tc-1);
          goto NextChain;
        }
    }
  DoneChain:
  
  DoneProject:

  FINISH_TRAIL   /* a leave by goto from the travel loop */

  

  if (isBall) { 
    int x = cx / 2;
    int y = cy / 2; 

    m.SetQueue(QUEUE_AREA_EFFECT);

    std::vector<BallSquare> fill;
    if (isCone)
      ConeStrikeFill(e, m, fill);   /* x,y is the caster's square: sx=cx at the top */
    else
      BallFill(m, x, y, BallVolume(e, e.EMagic->lval), fill);

    int16 RingX[160], RingY[160], DrawX[160], DrawY[160];
    bool anyDrawn = false;
    /* inc-jw0hw: the ball lights ring by ring and ends before any hit. */
    EffectLight fx(&m, Color, EL_AREA, e.DType, TEFF(e.eID));
    if (BallRingHook) {
      int16 bcx = x, bcy = y;
      BallRingHook(-2, 1, &bcx, &bcy, 0, NULL, NULL, 0);
    }
    for (size_t first = 0; first < fill.size(); ) {
      const int16 ringNo = fill[first].ring;
      int nTaken = 0, nDraw = 0;
      size_t i;
      for (i = first; i < fill.size() && fill[i].ring == ringNo; i++) {
        const int16 sqx = fill[i].x, sqy = fill[i].y;
        eCopy = e; eCopy.isLoc = true;
        eCopy.EXVal = sqx; eCopy.EYVal = sqy;
        MagicXY(eCopy,sqx,sqy);
        if (fill[i].kind == 1)
          continue;
        for (ft=m.FFeatureAt(sqx,sqy);ft;ft=m.NFeatureAt(sqx,sqy)) {
          ADD_TARGET(ft);
          if (ft->Flags & F_SOLID)
            break;
          }
        if (fill[i].kind == 2)
          continue;
        for (Thing *t=m.FirstAt(sqx,sqy);t;t=m.NextAt(sqx,sqy))
          { ADD_TARGET(t); }
        if (nTaken < 160) { RingX[nTaken] = sqx; RingY[nTaken] = sqy; }
        nTaken++;
        if (PossiblyPause(T1,sqx,sqy,0) && nDraw < 160) {
          const Glyph ringG = GLYPH_VALUE((te && te->HasFlag(EF_GLYPH_FOG)) ? GLYPH_FOG : GLYPH_BLAST,
              BlastColourSets[Color * 4 + 1 + random(3)]);
          o.AddGlyph(sqx,sqy,ringG);
          if (EffectStepHook) EffectStepHook(ES_BURST, sqx, sqy, ringG);
          DrawX[nDraw] = sqx; DrawY[nDraw] = sqy;
          fx.Light(sqx,sqy);
          nDraw++;
          }
        }
      first = i;
      o.ShowGlyphs();
      if (nDraw) {
        fx.Refresh();
        fx.Wait(70);
        anyDrawn = true;
        }
      if (BallRingHook)
        BallRingHook(ringNo, min(nTaken,160), RingX, RingY, nDraw, DrawX, DrawY,
            nDraw ? 70 : 0);
      }
    if (BallRingHook)
      BallRingHook(-1, 0, NULL, NULL, 0, NULL, NULL, anyDrawn ? 300 : 0);
    if (anyDrawn)
      fx.Hold(300);
    o.DeActivate();
    if (anyDrawn) {
      T1->ShowMap();
      fx.Tail();
    }
    fx.End();
    m.UnsetQueue(QUEUE_AREA_EFFECT);
    m.PrintQueue(QUEUE_AREA_EFFECT);
  } else if (!isBeam) {
    // a bolt terraforming spell, for example
    eCopy = e; eCopy.isLoc = true;
    eCopy.EXVal = cx / 2; 
    eCopy.EYVal = cy / 2; 
    MagicXY(eCopy,eCopy.EXVal,eCopy.EYVal);
    } 

  /* inc-jw0hw: the animation's last stage flashes every creature struck; the
     light ends before any hit below. */
  EffectLight::FlashStruck(&m, Color, isBall ? EL_AREA : (isMulti ? EL_BEAM : EL_MISSILE),
      e.DType, TEFF(e.eID), TargetList, tc);

  DoHits:
  for (j=0;j!=tc;j++)
    {
      Creature *cr;
      eCopy = e;
      eCopy.ETarget = TargetList[j];
      eCopy.EXVal = TargetList[j]->x;
      eCopy.EYVal = TargetList[j]->y;
      cr = (Creature*) TargetList[j];
      if (chainProbe) Error("CHAIN_BRANCH_PROBE: strike %d,%d", (int)TargetList[j]->x, (int)TargetList[j]->y);
      if (e.EMagic && (e.EMagic->aval == AR_BOLT || e.EMagic->aval == AR_RAY))
        if (cr->isCreature() && cr->HasFeat(FT_DEFLECT_MAGIC))
          if (cr->AoO && cr->Perceives(e.EActor) && !cr->isFlatFooted())
            if (cr->SavingThrow(REF,15))
              {
                cr->AoO--;
                TPrint(eCopy,"The <EVictim> deflects your <9><Res><7>!",
                    "You deflect the <9><Res><7>!",
                    "The <EVictim> deflects the <9><Res><7>!",e.eID);
                continue;
              }

      /* upstream: EV_HIT goes only to creatures; Creature::Hit treats its
         victim as a Creature. Re-throwing a natural attack at a door (or other
         solid feature) as EV_HIT calls a Creature virtual through a Door and
         misbehaves on Win32 too. Observed, inc-a9m3, not sent. */
      ReThrow((e.isNAttack && !cr->isCreature()) ? EV_MAGIC_STRIKE : ourEvent, eCopy);
    }

  if (wasEngulfed && !e.EActor->HasStati(ENGULFED)) {
    wasEngulfed = false;
    e.EVictim = NULL;
    goto NextChain;
    }

  // now we're done projecting
  o.DeActivate();
  e.EActor->MakeNoise(10);
  e.doVUpdate = true; 
  /* inc-jw0hw: remember where a bolt struck, for a ball that follows it in this effect. */
  if (!isBall && !isBeam && e.EActor && !hitSelf) {
    LastBolt.valid = true; LastBolt.eID = e.eID; LastBolt.actor = e.EActor->myHandle;
    LastBolt.x = cx/2; LastBolt.y = cy/2; LastBolt.efNum = e.efNum;
    }
  return DONE;
}

void Magic::PredictVictimsOfBallBeamBolt(EventInfo &e,
  bool isBeam, bool isBall, bool isChain, Creature * victim[], int16 & numVic,
  bool manageOverlay)
{
  Feature *ft; Creature *cr;
  TEffect *te = NULL;
  if (e.eID) te = TEFF(e.eID);

  numVic = 0; 

  // ww: WarpCount 
  int16 WarpCount;
  if (e.MM & MM_WARP)
    WarpCount = max(2,3+e.EActor->Mod(A_INT));
  else
    WarpCount = 0;

  /* inc-epzc0: a cone is the strike's own fill; no walk. */
  if (e.EMagic && e.EMagic->aval == AR_CONE) {
    std::vector<BallSquare> fill;
    ConeStrikeFill(e, *(e.EActor->m), fill);
    for (size_t i = 0; i < fill.size(); i++) {
      if (fill[i].kind != 0)
        continue;
      for (Thing *t=e.EActor->m->FirstAt(fill[i].x,fill[i].y);t;
                  t=e.EActor->m->NextAt(fill[i].x,fill[i].y))
        if (t->isCreature()) {
          bool dup = false;
          for (int16 v = 0; v < numVic; v++)
            if (victim[v] == (Creature *)t) dup = true;
          if (!dup)
            victim[numVic++] = (Creature *)t;
          }
      }
    return;
  }

  // where do we start? 
  int16 sx, sy, cx, cy; 
  sx=cx=e.EActor->x*2;
  sy=cy=e.EActor->y*2;

  int8 dirX = 0, dirY = 0;
  // if we're not a direction, keep track of slopes
  bool AdjustDone = false;
  Fraction slope, test;

  // where are we going? 
  if (e.ETarget) {
    e.EXVal = e.ETarget->x;
    e.EYVal = e.ETarget->y;
  }
  if (!e.isDir) {
    // first, handle degenerate cases to avoid slope division by 0
    if (e.EXVal * 2 == cx) {
      e.isDir = true;
      e.EDir = (sy < e.EYVal * 2) ? SOUTH : NORTH;
    } else if (e.EYVal * 2 == cy) {
      e.isDir = true;
      e.EDir = (sx < e.EXVal * 2) ? EAST : WEST;
    } else { 
      dirX = (e.EXVal * 2 == cx) ? 0 : ((e.EXVal*2 >= cx) ? 1 : -1);
      dirY = (e.EYVal * 2 == cy) ? 0 : ((e.EYVal*2 >= cy) ? 1 : -1);
      slope.Set(abs((e.EYVal*2 - dirY) - cy), 
          abs((e.EXVal*2 - dirX) - cx)); 
    } 
  }

  // minimum range for wand beams ...
  if (isBeam && e.EItem && 
      (e.EItem->isType(T_WAND) || e.EItem->isType(T_POTION)))
    e.vRange = max(5,e.vRange);

  // map overlay
  Map &m = *(e.EActor->m);
  Overlay &o = e.EActor->m->ov;
  if (manageOverlay)
    o.Activate();

  int distSoFar = 0;

  Thing * possTarget = NULL;
  bool hitSelf = false;
  // if you're intentionally striking yourself, skip the travel phase
  if ((e.isLoc && (e.EXVal == e.EActor->x && e.EYVal == e.EActor->y)) || 
      (e.isDir && (e.EDir == CENTER)) || 
      (!e.isDir && !e.isLoc && e.EActor == e.EVictim))
  {
    victim[numVic++] = e.EActor;
    hitSelf = true; 
    goto DoneProject; 
  }

  // travel! 
    while(!hitSelf && m.InBounds(cx/2,cy/2) 
         // && (!m.At(cx/2,cy/2).Solid || WarpCount)
          ) {

    // are we out of range on a beam? 
    if (isBeam && distSoFar++ >= e.vRange)
      break; 

      // features are things like doors and gravestones
      for (ft=m.FFeatureAt(cx/2,cy/2);ft;ft=m.NFeatureAt(cx/2,cy/2))
        if (ft->Flags & F_SOLID)
          {
            if (WarpCount)
              WarpCount--;
            else
              goto OuterBreak;
          }

      // can we pass through this solid wall? 
      else if (m.At(cx/2,cy/2).Solid) {
      if (WarpCount)
        WarpCount--;
      else
        break;
    }

    // move to the next spot! 
    if (e.isDir) {
      cx += DirX[e.EDir]*2;
      cy += DirY[e.EDir]*2;
      // beams get special pretty glyphs
      }
    else if (!isBeam && (!AdjustDone) && dist(cx/2,cy/2,e.EXVal,e.EYVal)==1) {
      AdjustDone = true;
      cx = e.EXVal*2;
      cy = e.EYVal*2;        
      }
    else {
      // ww: FIXME: currently diagonal beams don't go as far as they should
      test.Set(abs((cy + dirY)-sy), abs((cx + dirX)-sx));
      if (test > slope) {
        cx += 2 * dirX;
      } else if (test < slope) {
        cy += 2 * dirY;
      } else {
        cx += 2 * dirX;
        cy += 2 * dirY;
        }
      }
    if (!m.InBounds(cx/2,cy/2))
      break;


    if (isBeam) {
      /* Unchanged: a beam strikes everything in the line. */
      if (e.EVictim && e.EVictim->x==cx/2 && e.EVictim->y==cy/2)
        victim[numVic++] = e.EVictim;
      for(cr=m.FCreatureAt(cx/2,cy/2);cr;cr=m.NCreatureAt(cx/2,cy/2))
        if (cr!=e.EActor) {
          possTarget = cr;
          if (e.EVictim != cr)
            victim[numVic++] = cr;
        }
    } else if (isBall || !e.EVictim) {
      /* isBall: out of scope for inc-30ps (a different mechanic -- an area
         effect, not a single ranged touch attack); preserved exactly as
         upstream had it, one candidate square and stop. !e.EVictim (rework,
         item 4): "A shot with no chosen creature", docs/specs/2026-09-21-
         line-of-fire-spec.md -- the caller (Magic::ABallBeamBolt) needs
         every occupied square's head in order, not just the first, so it
         can compare its one roll against each in turn; keep walking
         instead of stopping the whole scan. */
      if (e.EVictim && e.EVictim->x==cx/2 && e.EVictim->y==cy/2)
        { victim[numVic++] = e.EVictim; break; }
      for(cr=m.FCreatureAt(cx/2,cy/2);cr;cr=m.NCreatureAt(cx/2,cy/2))
        if (cr!=e.EActor)
          {
            possTarget = cr;
            if (e.EVictim != cr)
              victim[numVic++] = cr;
            if (isBall)
              goto OuterBreak;
            break;
          }
    } else {
      /* inc-30ps phase 3: mirror the real walk in Magic::ABallBeamBolt so
         a monster does not aim by a rule the game no longer uses. Every
         recorded square's head creature is a possible victim of an
         EF_ATTACK effect (the band could name any of them); an unerring
         effect (no EF_ATTACK) can only ever reach the chosen target. */
      Creature *sqList[16]; int16 sqc = 0;
      for (cr = m.FCreatureAt(cx/2,cy/2); cr && sqc < 16;
           cr = m.NCreatureAt(cx/2,cy/2))
        sqList[sqc++] = cr;

      bool onTargetSquare = (e.EVictim->x==cx/2 && e.EVictim->y==cy/2);
      if (te && te->HasFlag(EF_ATTACK))
        if (sqc && (!onTargetSquare || sqList[0] != e.EVictim))
          victim[numVic++] = sqList[0];

      if (onTargetSquare) {
        possTarget = e.EVictim;
        victim[numVic++] = e.EVictim;
        goto OuterBreak;
      }
    }

    if (cx / 2 == e.EXVal && cy / 2 == e.EYVal && !isBeam)
      break; 
  }
  OuterBreak:
  
  /* TODO: Add Chain Predict code */
  
  DoneProject:

  if (isBall) { 
    /* upstream: the prediction must count squares by lval as the strike does; the original counted from e.vRadius, so with Enlarge it predicted 10 x lval squares while the strike fills 20 x lval (it also had no repeat test and skipped solid features), on every platform. Traced, inc-az4d2, not sent. */
    std::vector<BallSquare> fill;
    BallFill(m, cx / 2, cy / 2,
        BallVolume(e, e.EMagic ? e.EMagic->lval : e.vRadius), fill);
    for (size_t i = 0; i < fill.size(); i++) {
      if (fill[i].kind != 0)
        continue;
      for (Thing *t=m.FirstAt(fill[i].x,fill[i].y);t;
                  t=m.NextAt(fill[i].x,fill[i].y))
        if (t->isCreature()) {
          bool dup = false;
          for (int16 v = 0; v < numVic; v++)
            if (victim[v] == (Creature *)t) dup = true;
          if (!dup)
            victim[numVic++] = (Creature *)t;
          }
      }
  } 

  // now we're done projecting
  if (manageOverlay)
    o.DeActivate();
  return;
}

/* INCURSION_LOF_SPELL_PROBE -- the runnable check behind the phase-3
   cover-and-band rule for a spell bolt (inc-30ps). tools/check_line_of_
   fire_spell.sh drives it; read that script for the pass condition.

   Places the same four-rat line LineOfFireProbe (src/Fight.cpp) uses:
   "near" (distance 2) and "far" (distance 3) each alone in their own
   square, "cover" and "target" sharing the square at distance 4, cover
   placed first (so it is that square's head) and target placed second (so
   it is NOT its head, the second -4 the rule adds). N=3, the shape "The
   rule"'s worked example uses (docs/specs/2026-09-21-line-of-fire-spec.
   md). TouchDef is pinned to the shooter's own BAB(S_ARCHERY) plus 6, the
   same offset LineOfFireProbe pins A_DEF to, so every band's forced roll
   stays inside the d20's 1-20 range.

   Three effects, cast directly through EV_MAGIC_STRIKE (bypassing Cast/
   Invoke's mana and message overhead, the level LineOfFireProbe bypasses
   RAttack's own higher setup at): "Eldritch Bolt" (EF_ATTACK, AR_BOLT) for
   the band matrix; "Magic Missile" (no EF_ATTACK, AR_BOLT) for the
   unerring case this epic exists to fix (inc-c4l4); "Lightning Bolt"
   (AR_BEAM) to confirm a beam still strikes every body in the line. Off
   unless the variable is set, like every other probe in this file; every
   rat it creates is removed before it returns. */
void LOFSpellProbe(Player *shooter) {
    if (!getenv("INCURSION_LOF_SPELL_PROBE"))
        return;

    if (!shooter || !shooter->m) {
        Error("LOF_SPELL_PROBE: INCONCLUSIVE -- no live player and map yet");
        return;
    }

    const rID ratID      = FIND("giant rat");
    const rID eldritchID = FIND("Eldritch Bolt");
    const rID missileID  = FIND("Magic Missile");
    const rID beamID     = FIND("Lightning Bolt");
    if (!ratID || !eldritchID || !missileID || !beamID) {
        Error("LOF_SPELL_PROBE: INCONCLUSIVE -- a required resource is "
            "missing (rat=%d eldritch=%d missile=%d beam=%d)",
            (int)ratID, (int)eldritchID, (int)missileID, (int)beamID);
        return;
    }

    extern void LOFSetForcedRoll(int8 r);
    extern void LOFSetForcedSave(int8 failAt);
    extern void LOFClearForcedSave();
    extern int8 LOFGetLastSaveDC();

    Map *mp = shooter->m;
    const int16 px = shooter->x, py = shooter->y;

    /* Find a clear line of 4 squares -- the same requirement
       LOFProbeFindLine (src/Fight.cpp) searches for, duplicated here in
       miniature because it is test scaffolding, not the rule this file
       shares with Fight.cpp via LineOfFireBand/LineOfFireCoverPenalty. */
    static const int16 DX[4] = {1,-1,0,0}, DY[4] = {0,0,1,-1};
    int16 dx = 0, dy = 0; bool foundLine = false;
    for (int8 dir = 0; dir < 4 && !foundLine; dir++) {
        bool ok = true;
        for (int16 d = 1; d <= 4; d++) {
            const int16 tx = px + DX[dir]*d, ty = py + DY[dir]*d;
            if (!mp->InBounds(tx,ty) || mp->SolidAt(tx,ty)) { ok = false; break; }
            if (mp->FCreatureAt(tx,ty)) { ok = false; break; }
        }
        if (ok && mp->LineOfFire(px, py, px+DX[dir]*4, py+DY[dir]*4, shooter))
            { dx = DX[dir]; dy = DY[dir]; foundLine = true; }
    }
    if (!foundLine) {
        Error("LOF_SPELL_PROBE: INCONCLUSIVE -- no open line of 4 clear "
            "squares from the player");
        return;
    }

    const bool wasInPlay = theGame->PlayMode;
    theGame->PlayMode = true;

    /* "extra" shares the distance-4 square with cover and target, so the
       band-2 square holds three creatures. Contents-chain order splices
       each newcomer in right after the head, reversing arrival order
       after position 1 (see LineOfFireProbe, src/Fight.cpp), so placing
       target before extra is what makes the final chain read [cover,
       extra, target]; share_square=true, or the second and third rat
       placed here are silently redirected off this square entirely. */
    struct Body { const char *name; Monster *c; };
    Body b[5] = { {"near",NULL}, {"far",NULL}, {"cover",NULL}, {"target",NULL},
        {"extra",NULL} };
    const int16 dist[5] = {2, 3, 4, 4, 4};
    for (int i = 0; i < 5; i++) {
        const int16 tx = px + dx*dist[i], ty = py + dy*dist[i];
        mp->At(tx,ty).Lit = 1;
        Monster *mn = new Monster(ratID);
        TMON(mn->tmID)->GrantGear(mn, mn->tmID, true);
        TMON(mn->tmID)->PEvent(EV_BIRTH, mn, mn->tmID);
        mn->PlaceAt(mp, tx, ty, true);
        mn->Initialize(true);
        mn->mHP = mn->cHP = 10000;
        b[i].c = mn;
    }
    Monster *target = b[3].c;

    /* A level-scaled damage effect (e.g. Eldritch Bolt's "(LEVEL_SCALED)
       d8") reads Magic::CalcEffect's e.vCasterLev, which CalcEffect always
       recomputes from e.EActor->CasterLev() -- an EventInfo field set by
       the caller (as the earlier version of this probe tried) is
       overwritten before the roll ever happens. Zero caster levels means
       zero damage dice, and a genuine hit then looks identical to a miss.
       Grant real spellcasting levels instead, the same way this probe
       already grants Precise Shot for the phase-2 case. */
    shooter->GainAbility(CA_SPELLCASTING, 10, 0, SS_PERM);

    auto resetHP = [&]() {
        for (int i = 0; i < 5; i++)
            b[i].c->mHP = b[i].c->cHP = 10000;
    };
    /* close the "first casualty only" hole: report every creature that
       lost hit points, and fail a case on MULTIPLE rather than silently
       passing it on the first one found. */
    auto whoWasHit = [&]() -> const char* {
        int n = 0; const char *name = "none";
        for (int i = 0; i < 5; i++)
            if (b[i].c->cHP < 10000) { n++; name = b[i].name; }
        return (n == 0) ? "none" : (n > 1) ? "MULTIPLE" : name;
    };
    /* touchDef is re-pinned on every call, not once before the loop:
       TouchDef is real per-creature state, and something in the effect
       pipeline (plausibly a post-damage CalcValues()) recomputes it from
       the target's actual attributes after the first cast, silently
       discarding an earlier pin. Measured: the first shot of an unpinned
       run read the target's real TouchDef; every shot after read a
       DIFFERENT, stable value -- never the pin. */
    auto castOnce = [&](rID eID, int8 roll, int16 touchDef) {
        resetHP();
        target->TouchDef = touchDef;
        LOFSetForcedRoll(roll);
        EventInfo xe; xe.Clear();
        xe.EActor     = shooter;
        xe.EVictim    = target;
        xe.eID        = eID;
        xe.vRange     = 20;
        xe.EMap       = mp;
        /* EV_EFFECT, not EV_MAGIC_STRIKE: a real cast (Creature::Cast)
           throws EV_EFFECT, which Magic::MagicEvent walks via
           Magic::ABallBeamBolt and only then dispatches EV_MAGIC_STRIKE
           per target from DoHits (below in this file). Casting straight
           to EV_MAGIC_STRIKE would skip that walk entirely and could not
           exercise the fix this phase makes to it. */
        ReThrow(EV_EFFECT, xe);
        LOFSetForcedRoll(0);
    };

    /* Calibration: an arbitrary forced roll against an arbitrary defence,
       graded on nothing. Its only job is to learn the REAL vHit
       Creature::Strike compares against vDef: Strike() adds its own
       modifiers (range, actUnseen and the rest) on top of MagicStrike's
       BAB kludge, so shooter->GetBAB() alone is not what a later roll must
       be computed relative to. A bolt is cast through DoHits' own
       per-target eCopy (below in this file), which ReThrow never copies
       back to castOnce's xe, so LOFGetLastVHit() is read instead --
       mirrors LineOfFireProbe's identical need for LOFLastVHit
       (src/Fight.cpp), for the identical reason. */
    extern int8 LOFGetLastVHit();
    extern int8 LOFGetLastDmgNumber();
    extern int8 LOFGetLastDmgSides();
    extern int8 LOFGetLastDmgBonus();
    castOnce(eldritchID, 10, 30);
    const int16 vHit = LOFGetLastVHit();

    /* D is pinned relative to the calibrated vHit -- not to a fixed number
       like the worked example's 10 -- so every band's forced roll
       (total-vHit, total in D..D+11) stays inside the d20's 1-20 range
       regardless of what this shooter's modifiers turn out to be. +6
       centres that 13-wide span in the middle of the die, the same offset
       LineOfFireProbe pins A_DEF to. */
    const int16 D = vHit + 6;

    int pass = 0, fail = 0;

    /* item 7 (inc-55jl phase 3): "An unerring bolt is cast only at a
       chosen target", docs/specs/2026-09-21-line-of-fire-spec.md. Reads
       the compiled qval bitmask directly off each resource's first effect
       segment -- no map or creature needed, so this runs before any of
       the gameplay setup above. */
    {
        static const char *unerringNames[4] = {
            "Magic Missile", "Force Missiles", "Acid;wand", "Major Drain"
        };
        for (int i = 0; i < 4; i++) {
            const rID qid = FIND(unerringNames[i]);
            if (!qid) {
                Error("LOF_SPELL_PROBE: case=qval-%s INCONCLUSIVE -- "
                    "resource not found", unerringNames[i]);
                fail++;
                continue;
            }
            EffectValues *ev = TEFF(qid)->Vals(0);
            const bool ok = ev && !(ev->qval & (Q_DIR | Q_LOC));
            Error("LOF_SPELL_PROBE: case=qval-%s qval=%d %s",
                unerringNames[i], (int)(ev ? ev->qval : -1),
                ok ? "PASS" : "FAIL");
            if (ok) pass++; else fail++;
        }
    }

    auto checkCase = [&](const char *caseName, const char *expect) {
        const char *got = whoWasHit();
        const bool ok = !strcmp(got, expect);
        Error("LOF_SPELL_PROBE: case=%s expected=%s got=%s %s",
            caseName, expect, got, ok ? "PASS" : "FAIL");
        if (ok) pass++; else fail++;
    };
    /* Bands 0 and 1 hold one creature apiece, so a real (unforced) save
       roll would make these boundary cases flaky. Force the one member
       present to fail -- position 1, the square's head -- so every case
       here tests only the BAND the roll lands in; tryCaseSave below tests
       the save walk itself. */
    auto tryCase = [&](int16 total, const char *name, const char *expect) {
        const int16 r = total - vHit;
        if (r < 1 || r > 20) {
            Error("LOF_SPELL_PROBE: case=%s INCONCLUSIVE -- forced roll %d "
                "is outside 1-20 (vHit=%d)", name, (int)r, (int)vHit);
            return;
        }
        LOFSetForcedSave(1);
        castOnce(eldritchID, (int8)r, D);
        LOFClearForcedSave();
        checkCase(name, expect);
    };

    tryCase(D,    "near-lower",  "near");
    tryCase(D+3,  "near-upper",  "near");
    tryCase(D+4,  "far-lower",   "far");
    tryCase(D+7,  "far-upper",   "far");
    tryCase(D+8,  "cover-lower", "cover");
    tryCase(D+11, "cover-upper", "cover");
    tryCase(D-1,  "below-bare",  "none");

    LOFSetForcedSave(1);
    castOnce(eldritchID, 20, D);
    LOFClearForcedSave();
    checkCase("nat20", "target");

    /* item 1 rework: the band names a square; a Reflex save inside it
       decides who -- cover/target/extra share the band-2 square, in that
       contents-chain order. */
    auto tryCaseSave = [&](int16 total, int8 failAt, const char *name,
            const char *expect) {
        const int16 r = total - vHit;
        if (r < 1 || r > 20) {
            Error("LOF_SPELL_PROBE: case=%s INCONCLUSIVE -- forced roll %d "
                "is outside 1-20 (vHit=%d)", name, (int)r, (int)vHit);
            return;
        }
        LOFSetForcedSave(failAt);
        castOnce(eldritchID, (int8)r, D);
        LOFClearForcedSave();
        checkCase(name, expect);
    };
    tryCaseSave(D+8, 1, "band2-first-fails",  "cover");
    tryCaseSave(D+8, 2, "band2-second-fails", "extra");
    tryCaseSave(D+8, 3, "band2-third-fails",  "target");
    tryCaseSave(D+8, 0, "band2-all-save",     "none");

    /* The save DC is 10+(total-D) -- confirm the probe's own logged DC at
       two different bands. */
    auto checkDC = [&](int16 total, const char *name) {
        const int8 want = (int8)(10 + (total - D));
        const int8 got = LOFGetLastSaveDC();
        const bool ok = (want == got);
        Error("LOF_SPELL_PROBE: case=%s-dc want=%d got=%d %s",
            name, (int)want, (int)got, ok ? "PASS" : "FAIL");
        if (ok) pass++; else fail++;
    };
    tryCaseSave(D,   1, "band0-dc-setup", "near");
    checkDC(D, "band0");
    tryCaseSave(D+8, 1, "band2-dc-setup", "cover");
    checkDC(D+8, "band2");

    /* defect 2 (must be RED before the fix in this brief): displacement is
       a miss outright for a spell bolt exactly as it is for an arrow --
       gate on e.isWildMiss, never on !e.isHit. A 100%-chance MISS_CHANCE
       on the target must produce a clean miss whether the roll is in band
       territory or high enough that the bolt would otherwise auto-hit
       with no save. A literal natural 20 bypasses MISS_CHANCE by design
       (Creature::Strike's own check is gated vRoll<20) and is confirmed
       separately rather than asserted as this defect -- see the report. */
    target->GainTempStati(MISS_CHANCE, target, 50, SS_MISC, 0, 100, 0);
    tryCase(D+8,  "displaced-band-roll",      "none");
    tryCase(D+12, "displaced-would-auto-hit", "none");
    LOFSetForcedSave(1);
    castOnce(eldritchID, 20, D);
    LOFClearForcedSave();
    checkCase("displaced-nat20-bypass", "target");
    target->RemoveStati(MISS_CHANCE);

    /* defect 4, RULED 2026-09-22: a natural 20 always hits, and Flawless
       Dodge does not protect against one -- Creature::Strike's own gate
       (src/Fight.cpp:5249) now excludes e.vRoll == 20 as well as requiring
       e.isHit, so a nat 20 always lands on the target. Pin touchDef well
       above this probe's other cases so touchDef+4N (N=3) exceeds
       vHit+19, the highest total any NON-20 roll could produce here --
       proving this is the natural-20 clause doing the work, not an
       ordinary hit that happened to clear the inflated defence. */
    target->GainPermStati(FLAWLESS_DODGE, NULL, SS_MISC, 1, 0);
    target->GainPermStati(EXTRA_ABILITY, NULL, SS_MISC, CA_FLAWLESS_DODGE, 5);
    castOnce(eldritchID, 20, vHit + 16);
    checkCase("flawless-dodge-nat20", "target");

    /* The real point of job 2, unchanged by the ruling above: an ORDINARY
       hit -- reached by arithmetic, not the natural-20 clause -- is still
       a clean miss outright when Flawless Dodge fires, leaving the whole
       line alone. total here equals touchDef+4N exactly (the would-auto-
       hit boundary), reached by a forced roll of D+12-vHit -- never 20 --
       so :5249's nat-20 exclusion does not apply and Flawless Dodge fires
       as it always did; total already >= e.vDef whenever it does, so the
       band at the call site is excluded (see the comment at Magic.cpp
       :1004) and nobody is struck. */
    castOnce(eldritchID, (int8)(D + 12 - vHit), D);
    checkCase("flawless-dodge-ordinary-hit", "none");
    target->RemoveStati(FLAWLESS_DODGE);
    target->RemoveStati(EXTRA_ABILITY, -1, CA_FLAWLESS_DODGE);

    /* Magic Missile carries no EF_ATTACK: it rolls nothing, so it passes
       every body in the line -- the defect this whole epic exists to fix
       (inc-c4l4). */
    resetHP();
    { EventInfo xe; xe.Clear(); xe.EActor=shooter; xe.EVictim=target;
      xe.eID=missileID; xe.vRange=20; xe.vCasterLev=10; xe.EMap=mp;
      ReThrow(EV_EFFECT, xe); }
    {
        const bool allyOK = b[0].c->cHP==10000 && b[1].c->cHP==10000 &&
            b[2].c->cHP==10000 && b[4].c->cHP==10000;
        const bool targetOK = target->cHP < 10000;
        const bool ok = allyOK && targetOK;
        Error("LOF_SPELL_PROBE: case=unerring-missile near_hp=%d far_hp=%d "
            "cover_hp=%d target_hp=%d extra_hp=%d %s",
            (int)b[0].c->cHP, (int)b[1].c->cHP, (int)b[2].c->cHP,
            (int)target->cHP, (int)b[4].c->cHP, ok ? "PASS" : "FAIL");
        if (ok) pass++; else fail++;
    }

    /* A beam strikes everyone in the line by design (isMulti, unchanged by
       this phase) -- confirm all five still take damage. */
    resetHP();
    { EventInfo xe; xe.Clear(); xe.EActor=shooter; xe.EVictim=target;
      xe.eID=beamID; xe.vRange=20; xe.vCasterLev=10; xe.EMap=mp;
      ReThrow(EV_EFFECT, xe); }
    {
        bool allHit = true;
        for (int i = 0; i < 5; i++)
            if (b[i].c->cHP == 10000)
                allHit = false;
        Error("LOF_SPELL_PROBE: case=beam-strikes-all near_hp=%d far_hp=%d "
            "cover_hp=%d target_hp=%d extra_hp=%d %s",
            (int)b[0].c->cHP, (int)b[1].c->cHP, (int)b[2].c->cHP,
            (int)target->cHP, (int)b[4].c->cHP, allHit ? "PASS" : "FAIL");
        if (allHit) pass++; else fail++;
    }

    /* item 4 rework: "A shot with no chosen creature", docs/specs/2026-09-
       21-line-of-fire-spec.md, applied to a spell bolt exactly as
       Creature::RAttack already applies it to an arrow -- fixing the
       defect this epic exists to fix, a bolt aimed down a corridor
       killing the first ally it met with certainty. Cast eldritchID at an
       EMPTY square (isLoc, no EVictim/ETarget) so Magic::ABallBeamBolt's
       own no-target walk runs. */
    /* checkExactLoss is true for all three: candCount==1 for loc-lone-hit;
       at roll=14 loc-multi-first's own cands[0] ("near", TouchDef
       vHit+10) hits directly (measured: cand0 touchDef=19 isHit=1,
       vHit+vRoll==vDef exactly), the "cands[0] hit directly" dispatch
       item 5 fixes; loc-multi-second's cands[0] ("near") MISSES instead
       at roll=6 (cand0 touchDef=19 isHit=0), and its winner ("far") is
       struck through the walk's own separate ReThrow(EV_MAGIC_STRIKE,
       re2) dispatch -- traced and confirmed single-application on both
       dispatches (inc-55jl item-5 follow-up), so checking it exactly too
       cannot prove or disprove item 5 by itself, but costs nothing now
       that the oracle below is deterministic.

       expectedFull is read back from Magic::MagicStrike's own se.Dmg
       (LOFSetLastDmg, :1962) -- the maximized dice CalcEffect already
       fixed before ANY strike, hit/miss or save touches them. Eldritch
       Bolt carries EF_PARTIAL (lib/wspells.irh): Magic::Blast (src/
       Effects.cpp:192) rolls a Fortitude save per cast and halves e.vDmg
       on success. An earlier version of this check tolerated "loss ==
       full OR half" instead of forcing the save -- but a DOUBLE
       application where both saves happen to succeed sums to
       half+half == full, passing with the defect present. castLoc now
       forces the save itself to fail (LOFSetForcedSaveThrowRoll, src/
       Fight.cpp, wired into Creature::SavingThrow, src/Creature.cpp:3407)
       so "loss == expectedFull" is the only value that can ever pass. */
    extern void LOFSetForcedSaveThrowRoll(int8 r);
    extern void LOFClearForcedSaveThrowRoll();
    auto castLoc = [&](int16 tx, int16 ty, int8 roll, const char *caseName,
            const char *expect, bool checkExactLoss = false) {
        resetHP();
        LOFSetForcedRoll(roll);
        /* item 5 follow-up: roll==1 makes Creature::SavingThrow's own
           natural-1-always-fails SRD rule apply to the FORCED roll, so
           Eldritch Bolt's EF_PARTIAL save (src/Effects.cpp:192) never
           resists and never halves -- the only way "loss == expectedFull"
           can be an exact, non-tolerant assertion instead of "== full OR
           half" (which a double application can also produce: two halved
           applications sum to a full-looking total). */
        if (checkExactLoss)
            LOFSetForcedSaveThrowRoll(1);
        EventInfo xe; xe.Clear();
        xe.EActor = shooter;
        xe.eID    = eldritchID;
        xe.vRange = 20;
        xe.EMap   = mp;
        xe.isLoc  = true;
        xe.EXVal  = tx;
        xe.EYVal  = ty;
        xe.MM     = MM_MAXIMIZE;
        ReThrow(EV_EFFECT, xe);
        LOFSetForcedRoll(0);
        LOFClearForcedSaveThrowRoll();
        const char *got = whoWasHit();
        bool ok = !strcmp(got, expect);
        int32 loss = -1, expectedFull = -1;
        if (ok && checkExactLoss && strcmp(expect, "none") != 0) {
            Monster *hitC = NULL;
            for (int i = 0; i < 5; i++)
                if (b[i].c->cHP < 10000)
                    hitC = b[i].c;
            loss = hitC ? (int32)(10000 - hitC->cHP) : -1;
            expectedFull = (int32)LOFGetLastDmgNumber() *
                LOFGetLastDmgSides() + LOFGetLastDmgBonus();
            ok = ok && (loss == expectedFull);
        }
        Error("LOF_SPELL_PROBE: case=%s roll=%d expected=%s got=%s "
            "loss=%d want=%d %s", caseName, (int)roll, expect,
            got, (int)loss, (int)expectedFull, ok ? "PASS" : "FAIL");
        if (ok) pass++; else fail++;
    };

    /* Take far, cover, target and extra off the map, leaving only "near"
       on the line, so a bolt aimed past it sees exactly one creature.
       Distance 3 (far's old square) is now empty and still a valid, in-
       bounds, non-solid aim point. */
    b[1].c->Remove(false);
    b[2].c->Remove(false);
    b[3].c->Remove(false);
    b[4].c->Remove(false);
    const int16 farX = px + dx*dist[1], farY = py + dy*dist[1];
    /* Re-calibrate, graded on nothing: with far/cover/target/extra off the
       map, "near" no longer gets whatever flanking bonus the original
       (five-body) calibration measured, so vHit itself is a few points
       lower here. One throwaway shot learns the real value for THIS
       layout, the same reason the outer calibration shot exists at all. */
    resetHP();
    b[0].c->TouchDef = 30;
    LOFSetForcedRoll(10);
    { EventInfo xe; xe.Clear(); xe.EActor=shooter; xe.eID=eldritchID;
      xe.vRange=20; xe.EMap=mp; xe.isLoc=true; xe.EXVal=farX; xe.EYVal=farY;
      ReThrow(EV_EFFECT, xe); }
    LOFSetForcedRoll(0);
    const int16 aloneVHit = LOFGetLastVHit();
    /* Eldritch Bolt carries EF_PARTIAL (lib/wspells.irh: "allowing a
       Fortitude save for half damage") -- a SEPARATE save from the cover-
       and-band Reflex save LOFSetForcedSave controls, resolved inside
       Creature::SavingThrow (src/Creature.cpp:3407). castLoc forces it to
       fail via LOFSetForcedSaveThrowRoll(1) whenever checkExactLoss is
       set, so no Attr pin is needed here. */
    b[0].c->TouchDef = aloneVHit + 6;
    // Boundary Brian corrected: the lone creature takes no penalty at all.
    castLoc(farX, farY, (int8)6, "loc-lone-hit",  "near", true);
    castLoc(farX, farY, (int8)5, "loc-lone-miss", "none");

    /* Put far back for the multi-creature cases; cover/target/extra stay
       off so their square (distance 4) is the empty aim point. near and
       far get pinned to different TouchDefs so "first" and "second" are
       distinct roll thresholds under the flat -4. */
    b[1].c->PlaceAt(mp, farX, farY);
    const int16 coverX = px + dx*dist[2], coverY = py + dy*dist[2];
    b[0].c->TouchDef = vHit + 10; // near
    b[1].c->TouchDef = vHit + 2;  // far
    castLoc(coverX, coverY, (int8)14, "loc-multi-first",  "near", true);
    castLoc(coverX, coverY, (int8)6,  "loc-multi-second", "far", true);
    castLoc(coverX, coverY, (int8)1,  "loc-multi-none",   "none");

    /* item 6 (inc-55jl phase 3): "A bolt fired in a direction strikes the
       first creature in its path", docs/specs/2026-09-21-line-of-fire-
       spec.md. dirVal is the same line (dx,dy) as every case above, just
       named as a Dir instead of a destination square -- "near" (distance
       2) is still the first (and, with cover/target/extra off the map,
       only) body in that direction, "far" (distance 3) the second.
       xe carries ONLY what EffectPrompt's key path sets (src/Term.cpp:
       2546): Clear(), EActor, eID, isDir, EDir -- no EXVal/EYVal/vRange,
       matching the actual bug report exactly rather than a friendlier
       approximation of it. */
    const Dir dirVal = (dx == 1) ? EAST : (dx == -1) ? WEST :
        (dy == 1) ? SOUTH : NORTH;
    auto castDir = [&](int8 roll, const char *caseName, const char *expect,
            bool checkExactLoss) {
        resetHP();
        LOFSetForcedRoll(roll);
        if (checkExactLoss)
            LOFSetForcedSaveThrowRoll(1);
        EventInfo xe; xe.Clear();
        xe.EActor = shooter;
        xe.eID    = eldritchID;
        xe.isDir  = true;
        xe.EDir   = dirVal;
        /* MM_MAXIMIZE is not a field the key path sets either -- unlike
           isDir/EDir, it changes no aiming/routing decision, only makes
           the damage number deterministic enough for checkExactLoss to
           assert on, the same test-precision role it plays in castLoc
           above. */
        if (checkExactLoss)
            xe.MM = MM_MAXIMIZE;
        ReThrow(EV_EFFECT, xe);
        LOFSetForcedRoll(0);
        LOFClearForcedSaveThrowRoll();
        const char *got = whoWasHit();
        bool ok = !strcmp(got, expect);
        int32 loss = -1, expectedFull = -1;
        if (ok && checkExactLoss && strcmp(expect, "none") != 0) {
            Monster *hitC = NULL;
            for (int i = 0; i < 5; i++)
                if (b[i].c->cHP < 10000)
                    hitC = b[i].c;
            loss = hitC ? (int32)(10000 - hitC->cHP) : -1;
            expectedFull = (int32)LOFGetLastDmgNumber() *
                LOFGetLastDmgSides() + LOFGetLastDmgBonus();
            ok = ok && (loss == expectedFull);
        }
        Error("LOF_SPELL_PROBE: case=%s roll=%d expected=%s got=%s "
            "loss=%d want=%d %s", caseName, (int)roll, expect, got,
            (int)loss, (int)expectedFull, ok ? "PASS" : "FAIL");
        if (ok) pass++; else fail++;
    };
    b[0].c->TouchDef = vHit + 6; // near, the first body on the line
    castDir((int8)10, "dir-hit-first",  "near", true);
    castDir((int8)1,  "dir-miss-first", "none", false);

    /* A beam fired by direction is unchanged (isMulti, out of scope for
       item 6) -- both bodies still on the line (near, far) take damage. */
    resetHP();
    { EventInfo xe; xe.Clear();
      xe.EActor = shooter; xe.eID = beamID; xe.isDir = true; xe.EDir = dirVal;
      xe.vCasterLev = 10;
      ReThrow(EV_EFFECT, xe); }
    {
        const bool ok = b[0].c->cHP < 10000 && b[1].c->cHP < 10000;
        Error("LOF_SPELL_PROBE: case=dir-beam-hits-all near_hp=%d far_hp=%d "
            "%s", (int)b[0].c->cHP, (int)b[1].c->cHP, ok ? "PASS" : "FAIL");
        if (ok) pass++; else fail++;
    }

    /* item 6 cascade check: EDir==CENTER -- a self-cast by direction, e.g.
       KY_CMD_TARGET_SELF && Q_DIR (src/Term.cpp:2429-2432) -- must behave
       exactly as before this change. The self-hit shortcut earlier in
       this function (isDir && EDir==CENTER, :1890) sends it to
       DoneProject before it can ever reach the kludge branch the item-6
       fix touches, so this measures "same" as: the CASTER takes the
       spell's ordinary damage, once. Confirmed on this tree with the
       fallback (:774) AND the item-6 condition both reverted -- master's
       own behaviour -- and again with the fix restored: identical. */
    {
        const int32 beforeHP = shooter->cHP;
        EventInfo xe; xe.Clear();
        xe.EActor = shooter; xe.eID = eldritchID; xe.isDir = true;
        xe.EDir = CENTER;
        ReThrow(EV_EFFECT, xe);
        const bool ok = shooter->cHP < beforeHP;
        Error("LOF_SPELL_PROBE: case=dir-center-hits-self beforeHP=%d "
            "afterHP=%d %s", (int)beforeHP, (int)shooter->cHP,
            ok ? "PASS" : "FAIL");
        if (ok) pass++; else fail++;
        shooter->cHP = beforeHP;
    }

    Error("LOF_SPELL_PROBE: RESULT pass=%d fail=%d", pass, fail);

    LOFSetForcedRoll(0);
    for (int i = 0; i < 5; i++)
        b[i].c->Remove(true);
    theGame->PlayMode = wasInPlay;
}

/* inc-fdi2: observers and input queue are armed only during the live probe. */
static rID blasphemyProbeID = 0;
static int blasphemyHits = 0, blasphemyKey = 0, blasphemyAnswers = 0;
int BlasphemyProbeKey() {
    int key = blasphemyKey;
    blasphemyKey = 0;
    if (key) ++blasphemyAnswers;
    return key;
}
void BlasphemyProbeHit(EventInfo &e) {
    if (blasphemyProbeID && e.eID == blasphemyProbeID) ++blasphemyHits;
}
void BlasphemyProbe(Player *caster) {
    if (!getenv("INCURSION_BLASPHEMY_PROBE")) return;
    const rID spell = FIND("Blasphemy"), animal = FIND("pony");
    if (!caster || !caster->m || !spell || !animal) {
        Error("BLASPHEMY_PROBE: setup INCONCLUSIVE missing caster/map/resources");
        return;
    }
    Map *mp = caster->m;
    Monster *targets[2] = {NULL, NULL};
    int count = 0;
    const bool oldPlay = theGame->PlayMode;
    theGame->PlayMode = true;
    for (int dx = -1; dx <= 1 && count < 2; ++dx)
        for (int dy = -1; dy <= 1 && count < 2; ++dy) {
            int x = caster->x + dx, y = caster->y + dy;
            if ((!dx && !dy) || !mp->InBounds(x,y) || mp->SolidAt(x,y)
                || mp->FCreatureAt(x,y)) continue;
            Monster *target = new Monster(animal);
            target->PlaceAt(mp,x,y,true);
            target->Initialize(true);
            targets[count++] = target;
        }
    if (count != 2) {
        Error("BLASPHEMY_PROBE: setup INCONCLUSIVE fewer than two adjacent targets");
        for (int i = 0; i < count; ++i) targets[i]->Remove(true);
        theGame->PlayMode = oldPlay;
        return;
    }
    const int oldFP = caster->cFP, oldCL = caster->CasterLev();
    const int oldOption = caster->Options[OPT_NO_FATIGUE];
    const int oldAlign = caster->GetStatiVal(ALIGNMENT);
    const int8 oldLevel1 = caster->Level[1];
    caster->SetStatiVal(ALIGNMENT,NULL,AL_EVIL);
    caster->Options[OPT_NO_FATIGUE] = 0;
    const int adjustment = 2*(targets[0]->ChallengeRating()+1)
        - caster->Mod(A_CHA) - oldCL;
    caster->GainAbility(CA_SPELLCASTING,adjustment,0,SS_PERM);
    /* The globe includes its own centre, so the caster would be one of its own
       victims. Raise only the caster's CR, which the spell compares with its
       caster level, so she is out of her own spell's reach while the ponies
       stay in it. */
    caster->Level[1] = oldLevel1 + 30;
    caster->CalcValues();
    blasphemyProbeID = spell;
    const char *names[] = {"paid", "one-fatigue", "declined"};
    for (int test = 0; test < 3; ++test) {
        for (int i = 0; i < 2; ++i) targets[i]->RemoveStati(PARALYSIS,-1,PARA_DAZED);
        caster->RemoveStati(PARALYSIS,-1,PARA_DAZED);
        caster->cFP = test == 0 ? 20 : test == 1 ? 1 : -caster->Attr[A_FAT]-1;
        const int before = caster->cFP;
        blasphemyHits = blasphemyAnswers = 0;
        blasphemyKey = test == 2 ? 'n' : 0;
        EventInfo cast; cast.Clear();
        cast.EActor = caster; cast.ETarget = caster; cast.EMap = mp;
        cast.eID = spell; cast.isSpell = true;
        EvReturn result = ReThrow(EV_EFFECT,cast);
        int affected = 0;
        for (int i = 0; i < 2; ++i) affected += targets[i]->HasStati(PARALYSIS,PARA_DAZED) ? 1 : 0;
        bool pass = test == 2
            ? result == ABORT && caster->cFP == before && !blasphemyHits
                && !affected && blasphemyAnswers == 1
            : result != ABORT && caster->cFP == before-2
                && blasphemyHits >= 2 && affected == 2 && !blasphemyAnswers;
        Error("BLASPHEMY_PROBE: %s before=%d after=%d hits=%d affected=%d declined=%d abort=%d %s",
            names[test],before,(int)caster->cFP,blasphemyHits,affected,
            blasphemyAnswers,(int)(result == ABORT),pass ? "PASS" : "FAIL");
        blasphemyKey = 0;
    }
    blasphemyProbeID = 0;
    for (int i = 0; i < 2; ++i) targets[i]->Remove(true);
    caster->RemoveStati(PARALYSIS,-1,PARA_DAZED);
    caster->GainAbility(CA_SPELLCASTING,-adjustment,0,SS_PERM);
    caster->SetStatiVal(ALIGNMENT,NULL,oldAlign);
    caster->Options[OPT_NO_FATIGUE] = oldOption;
    caster->Level[1] = oldLevel1;
    caster->cFP = oldFP;
    caster->CalcValues();
    theGame->PlayMode = oldPlay;
}

/* inc-g1q1: fixture-only targeting and observations, inert outside GloryProbe. */
static Monster *gloryTarget = NULL;
static rID gloryBoltID = 0;
static bool gloryCancel = false;
static int gloryThrown = 0, gloryDC = 0;
static int gloryQueuedKey = 0;
int GloryProbeKey() { int key = gloryQueuedKey; gloryQueuedKey = 0; return key; }
static rID gloryObserveID = 0;
static int gloryObservedDC = -1;
static uint32 gloryObservedMM = 0;

void GloryProbeRedirect(EventInfo &e) {
    if (e.eID == gloryObserveID) {
        gloryObservedDC = e.saveDC;
        gloryObservedMM = e.MM;
    }
}

int GloryProbeTarget(EventInfo &e) {
    if (!gloryTarget || e.eID != gloryBoltID) return -1;
    if (gloryCancel) return 0;
    e.ETarget = gloryTarget;
    e.EXVal = gloryTarget->x;
    e.EYVal = gloryTarget->y;
    e.isLoc = e.isDir = false;
    return 1;
}

void GloryProbeHit(EventInfo &e) {
    if (!gloryTarget || e.eID != gloryBoltID || e.EVictim != gloryTarget)
        return;
    ++gloryThrown;
    gloryDC = e.saveDC;
    Error("GLORY_PROBE: hit=%d saveDC=%d fear=%d", gloryThrown, gloryDC,
        (int)gloryTarget->HasStati(AFRAID));
}

void GloryProbe(Player *caster) {
    if (!getenv("INCURSION_GLORY_PROBE")) return;
    if (!caster || !caster->m) {
        Error("GLORY_PROBE: INCONCLUSIVE no live caster/map");
        return;
    }
    Error("GLORY_PROBE: sizes Game=%d VMachine=%d EventInfo=%d Resource=%d Magic=%d",
        (int)sizeof(Game),(int)sizeof(VMachine),(int)sizeof(EventInfo),
        (int)sizeof(Resource),(int)sizeof(Magic));
    const rID parent = FIND("Bolts of Glory"), targetID = FIND("quasit");
    gloryBoltID = FIND("Bolt of Glory");
    if (!parent || !gloryBoltID || !targetID) {
        Error("GLORY_PROBE: INCONCLUSIVE missing resources");
        return;
    }
    Map *mp = caster->m;
    int16 tx = -1, ty = -1;
    for (int dx = -1; dx <= 1 && tx < 0; ++dx)
        for (int dy = -1; dy <= 1 && tx < 0; ++dy) {
            int nx = caster->x + dx, ny = caster->y + dy;
            if ((!dx && !dy) || !mp->InBounds(nx,ny) || mp->SolidAt(nx,ny)
                || mp->FCreatureAt(nx,ny)) continue;
            tx = nx; ty = ny;
        }
    if (tx < 0) {
        Error("GLORY_PROBE: INCONCLUSIVE no adjacent floor");
        return;
    }
    const bool wasInPlay = theGame->PlayMode;
    theGame->PlayMode = true;
    Monster *target = new Monster(targetID);
    TMON(targetID)->GrantGear(target,targetID,true);
    TMON(targetID)->PEvent(EV_BIRTH,target,targetID);
    target->PlaceAt(mp,tx,ty,true);
    target->Initialize(true);
    target->ts.addCreatureTarget(caster,TargetEnemy);
    caster->ts.addCreatureTarget(target,TargetEnemy);
    if (target->m != mp || !target->isMType(MA_EVIL) ||
        !target->HasMFlag(M_IALIGN) || target->ResistLevel(AD_FEAR) == -1 ||
        target->ResistLevel(AD_MIND) == -1) {
        Error("GLORY_PROBE: INCONCLUSIVE invalid inherently evil target");
        target->Remove(true);
        theGame->PlayMode = wasInPlay;
        return;
    }
    extern void LOFSetForcedRoll(int8 r);
    extern void LOFSetForcedSaveThrowRoll(int8 r);
    extern void LOFClearForcedSaveThrowRoll();
    const int oldCL = caster->CasterLev();
    caster->GainAbility(CA_SPELLCASTING,5-oldCL,0,SS_PERM);
    const uint32 oldFlags = caster->getSpellFlags(parent);
    caster->setSpellFlags(parent,oldFlags | SP_KNOWN | SP_DIVINE);
    const int cl = caster->CasterLev();
    gloryTarget = target;
    gloryThrown = 0;
    LOFSetForcedRoll(20);
    LOFSetForcedSaveThrowRoll(1);
    auto resetTarget = [&]() {
        target->mHP = target->cHP = 10000;
        target->RemoveStati(AFRAID);
    };
    resetTarget();
    EventInfo cast; cast.Clear();
    cast.EActor = caster; cast.ETarget = caster; cast.EMap = mp;
    cast.eID = parent; cast.isSpell = true;
    ReThrow(EV_EFFECT,cast);
    const int first = gloryThrown;
    const int storedCL = caster->GetEffStatiCLev(TRAP_EVENT,parent);
    gloryCancel = true;
    const int beforeCancel = gloryThrown;
    Throw(EV_TURN,caster);
    const int cancelled = gloryThrown - beforeCancel;
    gloryCancel = false;
    caster->GainAbility(CA_SPELLCASTING,2,0,SS_PERM);
    for (int turn = 0; turn < cl+3; ++turn) {
        resetTarget();
        Throw(EV_TURN,caster);
    }
    const bool active = caster->HasEffStati(TRAP_EVENT,parent) ||
        caster->HasEffStati(EFF_FLAG1,parent) || caster->HasEffStati(EFF_FLAG2,parent);
    Error("GLORY_PROBE: cap thrown=%d cl=%d first=%d cancelled=%d storedCL=%d active=%d %s",
        gloryThrown,cl,first,cancelled,storedCL,(int)active,
        gloryThrown == cl && first == 1 && cancelled == 0 && storedCL == cl && !active
            ? "PASS" : "FAIL");
    caster->RemoveEffStati(parent);
    for (int pass = 1; pass >= 0; --pass) {
        resetTarget();
        const int before = gloryThrown;
        LOFSetForcedSaveThrowRoll(pass ? 20 : 1);
        EventInfo bolt; bolt.Clear();
        bolt.EActor = caster; bolt.ETarget = target; bolt.EMap = mp;
        bolt.eID = gloryBoltID; bolt.isSpell = true;
        ReThrow(EV_EFFECT,bolt);
        const bool fear = target->HasStati(AFRAID);
        Error("GLORY_PROBE: save forced=%s fear=%d saveDC=%d resolved=%d %s",
            pass ? "pass" : "fail",(int)fear,gloryDC,gloryThrown-before,
            fear == !pass && gloryDC > 0 && gloryThrown-before == 1 ? "PASS" : "FAIL");
    }
    caster->GainAbility(CA_SPELLCASTING,5-caster->CasterLev(),0,SS_PERM);
    const uint32 mm = MM_HEIGHTEN | MM_MAXIMIZE;
    const char *parents[] = {"Bolts of Glory", "Flame Arrow", "Pyrotechnics", "Pyrotechnics"};
    const char *children[] = {"Bolt of Glory", "Flame Arrow;blast", "Pyrotechnics;smoke", "Pyrotechnics;flash"};
    for (int i = 0; i < 4; ++i) {
        rID source = FIND(parents[i]);
        uint32 flags = caster->getSpellFlags(source);
        caster->setSpellFlags(source,flags | SP_KNOWN | SP_DIVINE);
        gloryObserveID = FIND(children[i]);
        gloryBoltID = gloryObserveID;
        gloryObservedDC = -1; gloryObservedMM = 0;
        resetTarget();
        EventInfo test; test.Clear();
        test.EActor = caster; test.ETarget = caster; test.EMap = mp;
        test.eID = source; test.isSpell = true; test.MM = i < 2 ? mm : 0;
        test.EXVal = tx; test.EYVal = ty;
        test.vCasterLev = 5; test.vDuration = 10;
        if (i < 2) {
            // Run the actual storage and immediate-turn script handlers.
            TEFF(source)->Event(test,source,EV_MAGIC_HIT);
            TEFF(source)->Event(test,source,POST(EV_MAGIC_HIT));
        } else {
            // EV_EFFECT owns the real choice/redirect; no synthetic child cast.
            gloryQueuedKey = i == 2 ? 's' : 'f';
            TEFF(source)->Event(test,source,EV_EFFECT);
        }
        int expected = caster->getSpellDC(source,false,i < 2);
        Error("GLORY_PROBE: dc child=%s actual=%d parent=%d wis=%d %s",
            children[i],gloryObservedDC,expected,caster->Mod(A_WIS),
            gloryObservedDC == expected && expected != 10 ? "PASS" : "FAIL");
        if (i < 2)
            Error("GLORY_PROBE: mm child=%s actual=%u expected=%u low=%d high=%d %s",
                children[i],gloryObservedMM,mm,
                (gloryObservedMM & MM_HEIGHTEN) != 0,
                (gloryObservedMM & MM_MAXIMIZE) != 0,
                gloryObservedMM == mm ? "PASS" : "FAIL");
        caster->RemoveEffStati(source);
        if (i < 2) {
            // A borrow across bit 16 makes the 65535 mutation lose QUICKEN.
            const uint32 scaleMM = MM_AMPLIFY | MM_QUICKEN;
            test.MM = scaleMM;
            gloryObservedMM = 0;
            resetTarget();
            TEFF(source)->Event(test,source,EV_MAGIC_HIT);
            TEFF(source)->Event(test,source,POST(EV_MAGIC_HIT));
            Error("GLORY_PROBE: mm-scale child=%s actual=%u expected=%u low=%d high=%d %s",
                children[i],gloryObservedMM,scaleMM,
                (gloryObservedMM & MM_AMPLIFY) != 0,
                (gloryObservedMM & MM_QUICKEN) != 0,
                gloryObservedMM == scaleMM ? "PASS" : "FAIL");
            caster->RemoveEffStati(source);
        }
        caster->setSpellFlags(source,flags);
    }
    {
        rID trap = FIND("stinking cloud trap"), spell = FIND("stinking cloud");
        gloryObserveID = spell; gloryObservedDC = -1;
        EventInfo test; test.Clear();
        test.EActor = caster; test.ETarget = target; test.EMap = mp;
        test.eID = trap; test.isTrap = true; test.EXVal = tx; test.EYVal = ty;
        TEFF(trap)->Event(test,trap,EV_MAGIC_HIT);
        int expected = 10 + TEFF(spell)->Level;
        Error("GLORY_PROBE: fullspell actual=%d expected=%d sourceDC=%d base=%d %s",
            gloryObservedDC,expected,10+TEFF(trap)->Level,TEFF(spell)->BaseChance,
            gloryObservedDC == expected && expected != 10+TEFF(trap)->Level ? "PASS" : "FAIL");
    }
    {
        rID shadows = FIND("Animate Shadows");
        target->RemoveStati(BLIND);
        caster->GainTempStati(EFF_FLAG1,NULL,10,SS_ENCH,0,23,shadows,5);
        EventInfo test; test.Clear();
        test.EActor = caster; test.ETarget = target; test.EMap = mp;
        test.eID = shadows; test.isSpell = true;
        caster->CalcEffect(test);
        TEFF(shadows)->Event(test,shadows,EV_MAGIC_HIT);
        Error("GLORY_PROBE: shadows actual=%d stored=23 %s",test.saveDC,
            test.saveDC == 23 ? "PASS" : "FAIL");
        caster->RemoveEffStati(shadows);
    }
    gloryObserveID = 0;
    LOFSetForcedRoll(0);
    LOFClearForcedSaveThrowRoll();
    gloryTarget = NULL;
    caster->setSpellFlags(parent,oldFlags);
    caster->GainAbility(CA_SPELLCASTING,oldCL-caster->CasterLev(),0,SS_PERM);
    target->Remove(true);
    theGame->PlayMode = wasInPlay;
}

/* inc-p0h1: the runnable oracle behind the Bestow Curse redesign. It needs
   the live player and map, so it runs from Main.cpp beside the others. Off
   unless INCURSION_BESTOW_PROBE is set. Every case writes one
   "BESTOW_PROBE: <case> ... PASS|FAIL|INCONCLUSIVE" line; the menu answers
   and the timed player keys come from the queues below (src/Wposix.cpp). */
static int32 bestowMenuQueue[8];
static int   bestowMenuCount = 0, bestowMenuAt = 0;
static int   bestowMenuCalls = 0;
static int   bestowKeyCount = 0;
/* inc-p0h1 review: the ESC-safety case drives the REAL LMenu (the menu-
   answer queue above left empty) with a scripted raw-key sequence read
   through KY_CMD_ARROW_MODE, distinct from bestowKeyCount's NORMAL_MODE
   queue above. */
static int32 bestowRawKeyQueue[8];
static int   bestowRawKeyCount = 0, bestowRawKeyAt = 0;
/* bestowHesLost counts an actual hesitation loss; bestowRollCount counts
   every tick the coin flip was actually evaluated (inc-p0h1 review: the
   roll MUST fire once per game tick, never once per ChooseAction call) --
   comparing it against the number of ticks a run drove proves the guard,
   where bestowHesLost alone cannot. */
static int   bestowHesLost = 0, bestowRollCount = 0;
/* inc-w3xn: true only for the duration of BestowProbe, so src/Wposix.cpp's
   normal-mode hook can answer every read the probe provokes (see
   BestowProbeKey) instead of letting a stray prompt eat a harness key. */
static bool  bestowProbeActive = false;

bool BestowProbeMenuAnswer(const char *title, int32 *out) {
    ++bestowMenuCalls;
    if (bestowMenuAt >= bestowMenuCount)
        return false;
    *out = bestowMenuQueue[bestowMenuAt++];
    return true;
}

int BestowProbeKey() {
    /* inc-w3xn: while the probe itself is running, EVERY normal-mode read
       must be answered from here, not from the harness key script. The
       probe casts spells at a kobold that fights back; each strike prints
       attack messages, and once the message window fills, TextTerm::Message
       shows "-- more --" and reads GetCharCmd(KY_CMD_NORMAL_MODE)
       (src/TextTerm.cpp:362). That read used to fall through to dive.keys
       and eat the script one key per attack -- on seed 2 it swallowed the
       "w y" that enters wizard mode, so the later "Enter wizard mode? [yn]"
       prompt spun through the rest of the script and the session stalled.
       bestowKeyCount is only armed for the deliberate player-turn loop, so
       it did not cover the monster loop or the cast/dispel cases; the
       active flag covers all of them. On the player loop this returns the
       same KY_CMD_REST it did before, so that measurement is unchanged. */
    if (bestowProbeActive)
        return KY_CMD_REST;
    if (bestowKeyCount <= 0)
        return 0;
    --bestowKeyCount;
    return KY_CMD_REST;
}

int BestowProbeMenuKey() {
    if (bestowRawKeyAt >= bestowRawKeyCount)
        return 0;
    return bestowRawKeyQueue[bestowRawKeyAt++];
}

void BestowProbeNoteLoss() { ++bestowHesLost; }
void BestowProbeNoteRoll() { ++bestowRollCount; }

static bool bestowHas(Creature *c, int nature, rID eid, int val = -1) {
    return c->HasEffStati((int16)nature, eid, (int16)val);
}

void BestowProbe(Player *caster) {
    extern void LOFSetForcedRoll(int8 r);
    if (!getenv("INCURSION_BESTOW_PROBE"))
        return;
    if (!caster || !caster->m) {
        Error("BESTOW_PROBE: INCONCLUSIVE no live caster/map");
        return;
    }
    const rID curseID = FIND("Bestow Curse"), removeID = FIND("Remove Curse");
    const rID curseEID = FIND("bestow curse");
    const rID monsterID = FIND("kobold");
    if (!curseID || !removeID || !monsterID) {
        Error("BESTOW_PROBE: INCONCLUSIVE missing resources");
        return;
    }
    Map *mp = caster->m;
    int16 tx = -1, ty = -1, mx = -1, my = -1;
    for (int dx = -2; dx <= 2 && tx < 0; ++dx)
        for (int dy = -2; dy <= 2 && tx < 0; ++dy) {
            int nx = caster->x + dx, ny = caster->y + dy;
            if ((!dx && !dy) || !mp->InBounds(nx,ny) || mp->SolidAt(nx,ny)
                || mp->FCreatureAt(nx,ny)) continue;
            tx = nx; ty = ny;
        }
    for (int dx = -2; dx <= 2 && mx < 0; ++dx)
        for (int dy = -2; dy <= 2 && mx < 0; ++dy) {
            int nx = caster->x + dx, ny = caster->y + dy;
            if ((!dx && !dy) || (nx == tx && ny == ty)
                || !mp->InBounds(nx,ny) || mp->SolidAt(nx,ny)
                || mp->FCreatureAt(nx,ny)) continue;
            mx = nx; my = ny;
        }
    if (tx < 0 || mx < 0) {
        Error("BESTOW_PROBE: INCONCLUSIVE no adjacent floor");
        return;
    }
    const bool wasInPlay = theGame->PlayMode;
    theGame->PlayMode = true;
    /* inc-w3xn: from here until the drain at the end, every normal-mode key
       read is answered by BestowProbeKey, so no probe prompt can consume a
       harness key (see bestowProbeActive's definition). */
    bestowProbeActive = true;
    Monster *target = new Monster(monsterID);
    TMON(monsterID)->GrantGear(target,monsterID,true);
    TMON(monsterID)->PEvent(EV_BIRTH,target,monsterID);
    target->PlaceAt(mp,tx,ty,true);
    target->Initialize(true);
    caster->ts.addCreatureTarget(target,TargetEnemy);
    target->ts.addCreatureTarget(caster,TargetEnemy);
    /* inc-p0h1: a real monster actor, not the player, for the "monster
       casts it" case below -- EActor->isPlayer() must read false so the
       menu gate is skipped the same way it is for a live monster caster,
       not because the menu queue happens to be empty. Using the player as
       EActor here previously fell through to the real (non-probe) LMenu,
       which desynced the whole session (0 turns for the rest of the run). */
    Monster *monsterCaster = new Monster(monsterID);
    TMON(monsterID)->GrantGear(monsterCaster,monsterID,true);
    TMON(monsterID)->PEvent(EV_BIRTH,monsterCaster,monsterID);
    monsterCaster->PlaceAt(mp,mx,my,true);
    monsterCaster->Initialize(true);

    EventInfo e; 
    auto fresh = [&](Creature *t) {
        t->RemoveStatiSource(SS_CURS);
        t->CalcValues();
    };
    auto castEffect = [&](Creature *actor, Creature *victim, bool isTrap) {
        EventInfo ev; ev.Clear();
        ev.EActor = actor; ev.ETarget = victim; ev.EVictim = victim;
        ev.EMap = mp; ev.eID = curseID; ev.isSpell = true; ev.isTrap = isTrap;
        TEFF(curseID)->Event(ev, curseID, EV_EFFECT);
    };
    auto castHit = [&](Creature *actor, Creature *victim, bool isTrap) {
        EventInfo ev; ev.Clear();
        ev.EActor = actor; ev.ETarget = victim; ev.EVictim = victim;
        ev.EMap = mp; ev.eID = curseID; ev.isSpell = true; ev.isTrap = isTrap;
        TEFF(curseID)->Event(ev, curseID, EV_MAGIC_HIT);
        victim->CalcValues();
    };

    /* -- player menu, ability chosen and honoured ------------------------ */
    {
        fresh(target);
        bestowMenuAt = bestowMenuCount = bestowMenuCalls = 0;
        bestowMenuQueue[bestowMenuCount++] = 0;   /* ability curse */
        bestowMenuQueue[bestowMenuCount++] = 3;   /* Intelligence */
        castEffect(caster, target, false);
        castHit(caster, target, false);
        const bool got = bestowHas(target, ADJUST_LUCK, curseEID, A_INT);
        const int16 mag = target->GetStatiMag(ADJUST_LUCK, A_INT);
        Error("BESTOW_PROBE: menu-ability calls=%d int=%d mag=%d %s",
            bestowMenuCalls, (int)got, (int)mag,
            bestowMenuCalls == 2 && got && mag == -6 ? "PASS" : "FAIL");
    }

    /* -- player menu, each curse chosen ---------------------------------- */
    {
        const int kinds[3] = {0,1,2};
        const char *names[3] = {"ability","misfortune","hesitation"};
        for (int k = 0; k < 3; ++k) {
            fresh(target);
            bestowMenuAt = bestowMenuCount = bestowMenuCalls = 0;
            bestowMenuQueue[bestowMenuCount++] = kinds[k];
            bestowMenuQueue[bestowMenuCount++] = 1; /* Dexterity, if asked */
            castEffect(caster, target, false);
            castHit(caster, target, false);
            bool ok = false;
            if (k == 0) ok = bestowHas(target,ADJUST_LUCK,curseEID,A_DEX);
            if (k == 1) ok = bestowHas(target,ADJUST_LUCK,curseEID,A_HIT);
            if (k == 2) ok = bestowHas(target,HESITATION,curseEID);
            /* Every curse MUST carry SS_CURS (Remove Curse clears by
               source, Dispel Magic skips by source) -- checked directly
               here rather than only through Remove Curse/Dispel Magic
               downstream, because RemoveEffStati removes every stati
               sharing one eID once any one of them matches (src/Status.cpp
               Thing::RemoveEffStati), which would mask a dropped SS_CURS on
               just one curse, and Dispel Magic's own resist roll can
               protect a low-CR target regardless of source. */
            ok = ok && target->HasStatiFromSource(SS_CURS);
            Error("BESTOW_PROBE: menu-%s present=%d %s", names[k], (int)ok,
                ok ? "PASS" : "FAIL");
        }
    }

    /* -- ESC cannot escape either menu (inc-p0h1 review) -------------------
       Creature::Cast has already spent mana (LoseMana, src/Magic.cpp:4561)
       and the casting Timeout ("Timeout += castingTimeout", ~4681) before
       EV_EFFECT fires (res = ReThrow(EV_EFFECT,e), ~4714, whose result Cast
       returns UNCHANGED at ~4736 with no rollback of either) -- so an ESC-
       driven ABORT there would waste the cast, not cancel it. MENU_ESC was
       dropped from both LMenu calls instead, matching "Contagion"
       (lib/wspells.irh ~6790, LMenu(0,...) with no MENU_ESC). This drives
       the REAL LMenu (the menu-answer queue left empty) with two ESC
       presses then ENTER on each menu, and confirms ESC did nothing: the
       highlighted (index 0) option lands on both -- the ability curse, then
       Strength -- so curseAbility never reaches GainPermStati outside
       0..6, and every queued key is consumed (a still-escapable menu
       returns after the first ESC, leaving keys unread). */
    {
        fresh(target);
        bestowMenuAt = bestowMenuCount = bestowMenuCalls = 0;   /* real LMenu */
        bestowRawKeyAt = bestowRawKeyCount = 0;
        bestowRawKeyQueue[bestowRawKeyCount++] = KY_ESC;
        bestowRawKeyQueue[bestowRawKeyCount++] = KY_ESC;
        bestowRawKeyQueue[bestowRawKeyCount++] = KY_ENTER;  /* curseKind=0 */
        bestowRawKeyQueue[bestowRawKeyCount++] = KY_ESC;
        bestowRawKeyQueue[bestowRawKeyCount++] = KY_ENTER;  /* curseAbility=0 */
        castEffect(caster, target, false);
        castHit(caster, target, false);
        const bool gotStr = bestowHas(target,ADJUST_LUCK,curseEID,A_STR);
        const int16 mag = target->GetStatiMag(ADJUST_LUCK, A_STR);
        const int keysLeft = bestowRawKeyCount - bestowRawKeyAt;
        Error("BESTOW_PROBE: esc-safety keysLeft=%d str=%d mag=%d %s",
            keysLeft, (int)gotStr, (int)mag,
            keysLeft == 0 && gotStr && mag == -6 ? "PASS" : "FAIL");
    }

    /* -- non-player sources: random, no menu ----------------------------- */
    auto randomSource = [&](const char *label, Creature *actor, bool isTrap) {
        int sawAbility = 0, sawMisf = 0, sawHes = 0;
        for (int i = 0; i < 200; ++i) {
            fresh(target);
            bestowMenuAt = bestowMenuCount = bestowMenuCalls = 0;
            castEffect(actor, target, isTrap);
            castHit(actor, target, isTrap);
            if (bestowHas(target,HESITATION,curseEID)) sawHes++;
            else if (bestowHas(target,ADJUST_LUCK,curseEID,A_HIT)) sawMisf++;
            else if (target->HasStatiFromSource(SS_CURS)) sawAbility++;
        }
        Error("BESTOW_PROBE: %s menuCalls=%d a=%d m=%d h=%d %s", label,
            bestowMenuCalls, sawAbility, sawMisf, sawHes,
            bestowMenuCalls == 0 && sawAbility && sawMisf && sawHes
                ? "PASS" : "FAIL");
    };
    /* trap-random: the player is the actor, isTrap=true (a player triggers
       a cursing trap on himself) -- the gate's !e.isTrap already skips the
       menu, so this covers the trap path faithfully. monster-random: a real
       Monster actor, isTrap=false -- the gate's EActor->isPlayer() skips the
       menu because the actor truly is not the player, not because the probe
       queue happens to be empty. */
    randomSource("trap-random", caster, true);
    randomSource("monster-random", monsterCaster, false);

    /* -- ability curse floors at 1 ----------------------------------------
       The kobold's own template gives it Str 6 (lib/mon2.irh), so the -6
       curse drives it to exactly 0 before the floor and to 1 after -- a
       real exercise of the floor in src/Values.cpp, not a forced value. */
    {
        fresh(target);
        bestowMenuAt = bestowMenuCount = bestowMenuCalls = 0;
        bestowMenuQueue[bestowMenuCount++] = 0;
        bestowMenuQueue[bestowMenuCount++] = 0;   /* Strength */
        const int16 before = target->Attr[A_STR];
        castEffect(caster, target, false);
        castHit(caster, target, false);
        const int16 mag = target->GetStatiMag(ADJUST_LUCK, A_STR);
        const int16 after = target->Attr[A_STR];
        Error("BESTOW_PROBE: ability-floor before=%d mag=%d after=%d %s",
            (int)before, (int)mag, (int)after,
            before == 6 && mag == -6 && after == 1 ? "PASS" : "FAIL");
    }

    /* -- misfortune: -4 attack/saves/skill, AC unchanged ----------------- */
    {
        fresh(target);
        bestowMenuAt = bestowMenuCount = bestowMenuCalls = 0;
        bestowMenuQueue[bestowMenuCount++] = 1;
        bestowMenuQueue[bestowMenuCount++] = 1;
        const int16 aDef0 = target->Attr[A_DEF];
        const int16 hit0 = target->Attr[A_HIT_MELEE];
        const int16 f0 = target->Attr[A_SAV_FORT], r0 = target->Attr[A_SAV_REF],
                    w0 = target->Attr[A_SAV_WILL];
        const int16 sk0 = target->SkillLevel(SK_SPOT);
        castEffect(caster, target, false);
        castHit(caster, target, false);
        const int16 aDef1 = target->Attr[A_DEF];
        const int16 hit1 = target->Attr[A_HIT_MELEE];
        const int16 f1 = target->Attr[A_SAV_FORT], r1 = target->Attr[A_SAV_REF],
                    w1 = target->Attr[A_SAV_WILL];
        const int16 sk1 = target->SkillLevel(SK_SPOT);
        Error("BESTOW_PROBE: misfortune hit=%d sav=%d,%d,%d skill=%d ac=%d %s",
            (int)(hit1-hit0),(int)(f1-f0),(int)(r1-r0),(int)(w1-w0),
            (int)(sk1-sk0),(int)(aDef1-aDef0),
            hit1-hit0 == -4 && f1-f0 == -4 && r1-r0 == -4 && w1-w0 == -4
              && sk1-sk0 == -4 && aDef1-aDef0 == 0 ? "PASS" : "FAIL");
    }

    /* -- hesitation share: 200 timed actions, player and monster ---------
       Each iteration is its own game tick (theGame->Turn advances once per
       iteration, matching src/Main.cpp's real per-tick loop), so the
       once-per-tick guard (src/Player.cpp, src/Monster.cpp) sees a genuine
       new tick every time. After any tick whose roll passed, one EXTRA
       same-tick call is made (Timeout zeroed, Turn unchanged) to stand in
       for a free action leaving ChooseAction free to run again in the same
       tick (src/Main.cpp: "while (t->Type==T_PLAYER && !t->Timeout &&
       !t->HasStati(ACTING))") -- bestowRollCount, incremented only where
       the coin flip is actually evaluated, proves that extra call does not
       re-roll. A loss's own Timeout charge is read back and compared
       against the standard-action formula Creature::Attack charges a melee
       swing (3000/max(100+Attr[A_SPD_MELEE]*5,10), src/Fight.cpp:1057), and
       the "time lost" share is measured on that cost, not the flat 15 an
       ordinary wait charges. */
    auto hesitateShare = [&](const char *label, Creature *c, bool isPlayer) {
        fresh(c);
        c->GainPermStati(HESITATION,NULL,SS_CURS,-1,0,curseEID);
        c->CalcValues();
        bestowHesLost = 0;
        bestowRollCount = 0;
        const int runs = 200;
        const int stdCost = 3000 / max((100 + c->Attr[A_SPD_MELEE]*5),10);
        int observedLossCost = -1, extraCalls = 0, extraRolls = 0;
        /* The probe freezes time, so timed stati never expire (inc-rgqd):
           clear the states PreStrike (src/Fight.cpp:5999) turns into a
           HIT_WHILE_UNREADY stati, or 200 attacks overflow the array. */
        c->RemoveStati(STUCK);
        c->RemoveStati(PRONE);
        c->RemoveStati(BLIND);
        c->RemoveStati(PARALYSIS);
        for (int i = 0; i < runs; ++i) {
            /* inc-w3xn: in the monster case the live caster is the kobold's
               attack target, and its own attacks can drop a level-1 character
               to 0 mid-probe (seed 2), which raises the "Die? [yn]" prompt and
               strands the whole session. Top the caster back up to full every
               iteration so no random sequence can kill him here; the player
               case never damages him, so this is a no-op for it. */
            caster->cHP = caster->mHP;
            theGame->Turn++;
            c->Timeout = 0;
            const int lostBefore = bestowHesLost;
            if (isPlayer) {
                bestowKeyCount = 1;   /* one '.' -> KY_CMD_REST -> Timeout 15 */
                ((Player*)c)->ChooseAction();
            } else {
                ((Monster*)c)->ChooseAction();
            }
            if (bestowHesLost > lostBefore && observedLossCost < 0)
                observedLossCost = c->Timeout;
            if (bestowHesLost == lostBefore) {
                extraCalls++;
                c->Timeout = 0;
                const int rollsBefore2 = bestowRollCount;
                if (isPlayer) {
                    bestowKeyCount = 1;
                    ((Player*)c)->ChooseAction();
                } else {
                    ((Monster*)c)->ChooseAction();
                }
                if (bestowRollCount > rollsBefore2)
                    extraRolls++;
            }
            /* The probe freezes time, so timed stati never expire
               (inc-rgqd): drop any HIT_WHILE_UNREADY the attack just added
               so the count cannot grow across the 200 iterations. */
            while (c->HasStati(HIT_WHILE_UNREADY))
                c->RemoveStati(HIT_WHILE_UNREADY);
        }
        const int lost = bestowHesLost;
        const int pct = (100 * lost) / runs;
        Error("BESTOW_PROBE: hesitate-%s lost=%d runs=%d pct=%d %s",
            label, lost, runs, pct,
            pct >= 35 && pct <= 65 ? "PASS" : "FAIL");
        Error("BESTOW_PROBE: hesitate-%s-once-per-tick rolls=%d ticks=%d "
            "extraCalls=%d extraRolls=%d %s",
            label, bestowRollCount, runs, extraCalls, extraRolls,
            bestowRollCount == runs && extraRolls == 0 ? "PASS" : "FAIL");
        const int timePct = (observedLossCost > 0 && stdCost > 0)
            ? (100 * (lost * observedLossCost)) / (runs * stdCost) : -1;
        Error("BESTOW_PROBE: hesitate-%s-time cost=%d stdCost=%d timepct=%d %s",
            label, observedLossCost, stdCost, timePct,
            observedLossCost == stdCost && timePct >= 35 && timePct <= 65
                ? "PASS" : "FAIL");
        /* inc-p0h1: the player case curses the LIVE caster -- restore him
           (and his Timeout) so the rest of the headless session, and the
           key script driving it, plays on as an uncursed character. */
        fresh(c);
        c->Timeout = 0;
    };
    hesitateShare("player", caster, true);
    hesitateShare("monster", target, false);

    /* -- remove curse clears all three, dispel clears none ---------------
       Cast the real spell three times (menu path, one curse per cast) so
       this exercises whatever Source/eID the script itself grants, rather
       than a hand-built stati that would pass even if the script forgot
       SS_CURS on one curse. */
    {
        fresh(target);
        for (int k = 0; k < 3; ++k) {
            bestowMenuAt = bestowMenuCount = bestowMenuCalls = 0;
            bestowMenuQueue[bestowMenuCount++] = k;
            bestowMenuQueue[bestowMenuCount++] = 2;   /* Constitution, if asked */
            castEffect(caster, target, false);
            castHit(caster, target, false);
        }
        target->CalcValues();
        EventInfo rv; rv.Clear();
        rv.EActor = caster; rv.ETarget = target; rv.EVictim = target;
        rv.EMap = mp; rv.eID = removeID; rv.isSpell = true;
        rv.vCasterLev = 20;
        TEFF(removeID)->Event(rv,removeID,EV_MAGIC_HIT);
        target->CalcValues();
        /* Remove Curse clears by Source (RemoveStatiSource(SS_CURS),
           lib/pspells.irh); a curse granted under any other source would
           survive this call while HasStatiFromSource(SS_CURS) still reads
           false once the other two are gone, so the nature itself is
           checked too, not just the source bucket. */
        const bool gone = !target->HasStatiFromSource(SS_CURS)
            && !bestowHas(target,ADJUST_LUCK,curseEID,A_CON)
            && !target->HasStati(HESITATION);
        Error("BESTOW_PROBE: remove-curse cleared=%d %s", (int)gone,
            gone ? "PASS" : "FAIL");
    }

    /* -- repeat curse does nothing --------------------------------------- */
    {
        fresh(target);
        bestowMenuAt = bestowMenuCount = bestowMenuCalls = 0;
        bestowMenuQueue[bestowMenuCount++] = 2;   /* hesitation */
        bestowMenuQueue[bestowMenuCount++] = 1;
        castEffect(caster, target, false);
        castHit(caster, target, false);
        const int first = target->CountEffStati(HESITATION,curseEID);
        castEffect(caster, target, false);
        castHit(caster, target, false);
        const int second = target->CountEffStati(HESITATION,curseEID);
        Error("BESTOW_PROBE: repeat-curse first=%d second=%d %s",
            first, second, first == 1 && second == 1 ? "PASS" : "FAIL");
    }

    /* -- dispel magic clears no curse (SS_CURS is skipped) ---------------
       Cast the real spell (menu path, hesitation) rather than hand-build
       the stati, and check the NATURE, not only the Source bucket -- a
       curse a dropped SS_CURS moved to another source would still read
       "no SS_CURS left" after Dispel Magic even though the affliction
       itself is gone, which is the opposite of what this proves. */
    {
        fresh(target);
        bestowMenuAt = bestowMenuCount = bestowMenuCalls = 0;
        bestowMenuQueue[bestowMenuCount++] = 2;   /* hesitation */
        bestowMenuQueue[bestowMenuCount++] = 2;
        castEffect(caster, target, false);
        castHit(caster, target, false);
        const rID dispelID = FIND("Dispel Magic");
        bool still;
        if (!dispelID) {
            Error("BESTOW_PROBE: dispel-keeps INCONCLUSIVE no Dispel Magic");
        } else {
            EventInfo dv; dv.Clear();
            dv.EActor = caster; dv.ETarget = target; dv.EVictim = target;
            dv.EMap = mp; dv.eID = dispelID; dv.isSpell = true;
            dv.EMagic = TEFF(dispelID)->Vals(0);
            dv.vCasterLev = 20;
            if (dv.EMagic) {
                dv.EMagic->xval = DIS_DISPEL;
                dv.EMagic->yval = 0;
            }
            LOFSetForcedRoll(20);
            Magic mg;
            mg.MagicHit(dv);
            LOFSetForcedRoll(0);
            target->CalcValues();
            still = target->HasStati(HESITATION) && bestowHas(target,HESITATION,curseEID);
            Error("BESTOW_PROBE: dispel-keeps curse=%d %s", (int)still,
                still ? "PASS" : "FAIL");
        }
    }

    fresh(target);
    caster->CalcValues();
    target->Remove(true);
    monsterCaster->Remove(true);
    theGame->PlayMode = wasInPlay;
    /* inc-w3xn: the probe is over; stop answering normal-mode reads so the
       live session reads the harness key script again. Then drain every
       input queue the probe armed. src/Wposix.cpp's LMenu and GetCharCmd
       consult these queues for ANY menu or key read while
       INCURSION_BESTOW_PROBE is set, so a leftover answer is fed to the
       next REAL prompt -- on seed 2 the dive key script's "Enter wizard
       mode? [yn]" got a stale menu answer instead of 'y' and the session
       stalled, never completing a turn. Clearing them hands the live
       session back its own keys. */
    bestowProbeActive = false;
    bestowKeyCount = 0;
    bestowRawKeyAt = bestowRawKeyCount = 0;
    bestowMenuAt = bestowMenuCount = 0;
}

/* inc-7xcu: opt-in live Bane radius oracle; no spell data is overridden. */
void BaneRadiusProbe(Player *caster) {
    if (!getenv("INCURSION_BANE_PROBE"))
        return;
    if (!caster || !caster->m) {
        Error("BANE_PROBE: INCONCLUSIVE -- no live player and map");
        return;
    }
    const rID baneID = FIND("Bane"), koboldID = FIND("kobold");
    if (!baneID || !koboldID) {
        Error("BANE_PROBE: INCONCLUSIVE -- missing Bane or kobold");
        return;
    }
    Map *mp = caster->m;
    const int16 px = caster->x, py = caster->y;
    const int distances[4] = {5, 6, 7, 9};
    Monster *targets[4] = {NULL, NULL, NULL, NULL};
    const bool wasInPlay = theGame->PlayMode;
    theGame->PlayMode = true;
    bool ready = true;
    for (int i = 0; i < 4; ++i) {
        const int d = distances[i];
        int16 tx = -1, ty = -1;
        for (int dx = -d; dx <= d && tx < 0; ++dx)
            for (int dy = -d; dy <= d && tx < 0; ++dy) {
                const int16 nx = px + dx, ny = py + dy;
                if (dist(px, py, nx, ny) != d) continue;
                if (!mp->InBounds(nx, ny) || mp->SolidAt(nx, ny)) continue;
                if (mp->FCreatureAt(nx, ny)) continue;
                tx = nx; ty = ny;
            }
        if (tx < 0) {
            Error("BANE_PROBE: dist=%d INCONCLUSIVE -- no open floor", d);
            ready = false;
            continue;
        }
        Monster *mn = targets[i] = new Monster(koboldID);
        TMON(mn->tmID)->GrantGear(mn, mn->tmID, true);
        TMON(mn->tmID)->PEvent(EV_BIRTH, mn, mn->tmID);
        mn->PlaceAt(mp, tx, ty, true);
        mn->Initialize(true);
        mn->ts.addCreatureTarget(caster, TargetEnemy);
        caster->ts.addCreatureTarget(mn, TargetEnemy);
        if (mn->m != mp || dist(px, py, mn->x, mn->y) != d ||
            !mn->isHostileTo(caster) || mn->ResistLevel(AD_FEAR) == -1 ||
            mn->ResistLevel(AD_MIND) == -1 || !mn->isMType(MA_LIVING) ||
            mn->HasEffStati(ADJUST_MOR, baneID, A_AID)) {
            Error("BANE_PROBE: dist=%d INCONCLUSIVE -- invalid target", d);
            ready = false;
        }
    }
    if (ready) {
        /* Like MusicChoirProbe, dispatch the normal effect path directly:
           learned-spell selection is bypassed, radius and infliction are not. */
        extern void LOFSetForcedSaveThrowRoll(int8 r);
        extern void LOFClearForcedSaveThrowRoll();
        EventInfo xe; xe.Clear();
        xe.EActor = caster;
        xe.ETarget = caster;
        xe.EVictim = caster;
        xe.EMap = mp;
        xe.eID = baneID;
        xe.isSpell = true;
        LOFSetForcedSaveThrowRoll(1);
        ReThrow(EV_EFFECT, xe);
        LOFClearForcedSaveThrowRoll();
        bool pass = true;
        for (int i = 0; i < 4; ++i) {
            const bool affected =
                targets[i]->GetEffStatiMag(ADJUST_MOR, baneID, A_AID) == -1;
            Error("BANE_PROBE: dist=%d affected=%d", distances[i], (int)affected);
            pass = pass && (affected == (i == 0));
        }
        if (pass)
            Error("BANE_PROBE: PASS");
        else
            Error("BANE_PROBE: FAIL -- expected dist 5 affected=1, dist 6/7/9 affected=0");
    } else {
        Error("BANE_PROBE: INCONCLUSIVE -- target setup incomplete");
    }
    for (int i = 0; i < 4; ++i)
        if (targets[i]) targets[i]->Remove(true);
    theGame->PlayMode = wasInPlay;
}

/* inc-s3bb: opt-in live choir, Chain Lightning and Shadow Step oracle.
   tools/check_music_choir.sh loads the priest fixture and grades these logs. */
void MusicChoirProbe(Player *caster) {
    if (!getenv("INCURSION_MUSIC_CHOIR_PROBE"))
        return;

    if (!caster || !caster->m) {
        Error("MUSIC_CHOIR_PROBE: INCONCLUSIVE -- no live player and map");
        return;
    }

    const rID musicID = FIND("Music of the Spheres");
    const rID koboldID = FIND("kobold");
    if (!musicID || !koboldID) {
        Error("MUSIC_CHOIR_PROBE: INCONCLUSIVE -- missing resource "
            "(music=%d kobold=%d)", (int)musicID, (int)koboldID);
        return;
    }

    extern void LOFSetForcedSaveThrowRoll(int8 r);
    extern void LOFClearForcedSaveThrowRoll();

    /* The PRE handler's own target alignment for THIS caster, read out of
       the handler rather than guessed. */
    int16 targ;
    if (caster->isCharacter() && caster->GodID == FIND("Maeve"))
        targ = MA_LAWFUL;
    else if (caster->isCharacter() && caster->GodID == FIND("Mara"))
        targ = MA_EVIL;
    else if (caster->isCharacter() && caster->GodID == FIND("Essiah"))
        targ = MA_EVIL;
    else
        targ = caster->isMType(MA_EVIL) ? MA_GOOD : MA_EVIL;

    Map *mp = caster->m;
    const int16 px = caster->x, py = caster->y;

    /* A clear square for the target, strictly within the globe's test
       dist < 5 (the engine default radius). */
    int16 tx = -1, ty = -1;
    for (int16 dx = -4; dx <= 4 && tx < 0; dx++)
        for (int16 dy = -4; dy <= 4 && tx < 0; dy++) {
            if (!dx && !dy) continue;
            const int16 nx = px + dx, ny = py + dy;
            if (dist(px, py, nx, ny) >= 5) continue;
            if (!mp->InBounds(nx, ny) || mp->SolidAt(nx, ny)) continue;
            if (mp->FCreatureAt(nx, ny)) continue;
            tx = nx; ty = ny;
        }
    if (tx < 0) {
        Error("MUSIC_CHOIR_PROBE: INCONCLUSIVE -- no clear target square "
            "within 4 of the caster");
        return;
    }

    /* A clear square for the ally within 8 of the caster. */
    int16 ax = -1, ay = -1;
    for (int16 dx = -8; dx <= 8 && ax < 0; dx++)
        for (int16 dy = -8; dy <= 8 && ax < 0; dy++) {
            if (!dx && !dy) continue;
            const int16 nx = px + dx, ny = py + dy;
            if (dist(px, py, nx, ny) > 8) continue;
            if (nx == tx && ny == ty) continue;
            if (!mp->InBounds(nx, ny) || mp->SolidAt(nx, ny)) continue;
            if (mp->FCreatureAt(nx, ny)) continue;
            ax = nx; ay = ny;
        }
    if (ax < 0) {
        Error("MUSIC_CHOIR_PROBE: INCONCLUSIVE -- no clear ally square "
            "within 8 of the caster");
        return;
    }

    const bool wasInPlay = theGame->PlayMode;
    theGame->PlayMode = true;

    auto makeMonster = [&](rID mID, int16 x, int16 y) -> Monster* {
        mp->At(x, y).Lit = 1;
        Monster *mn = new Monster(mID);
        TMON(mn->tmID)->GrantGear(mn, mn->tmID, true);
        TMON(mn->tmID)->PEvent(EV_BIRTH, mn, mn->tmID);
        mn->PlaceAt(mp, x, y, true);
        mn->Initialize(true);
        mn->mHP = mn->cHP = 10000;
        return mn;
    };

    Monster *target = makeMonster(koboldID, tx, ty);
    Monster *ally   = makeMonster(koboldID, ax, ay);

    auto bail = [&](const char *why) {
        Error("MUSIC_CHOIR_PROBE: INCONCLUSIVE -- %s", why);
        target->Remove(true);
        ally->Remove(true);
        theGame->PlayMode = wasInPlay;
    };

    if (!target->isMType(targ)) {
        bail("the target monster is not of the PRE handler's alignment");
        return;
    }

    /* How the engine makes an ally: the caster holds a TargetAlly memory of
       it, and it holds the caster as its TargetLeader. */
    caster->ts.addCreatureTarget(ally, TargetAlly);
    ally->ts.addCreatureTarget(caster, TargetLeader);

    const bool friendly = ally->isFriendlyTo(caster) &&
        caster->isFriendlyTo(ally);
    if (!friendly) {
        bail("the created ally does not read as friendly to the caster");
        return;
    }

    caster->GainAbility(CA_SPELLCASTING, 8 - caster->CasterLev(), 0, SS_PERM);
    const int16 casterLev = caster->CasterLev();
    const int16 bonus = caster->SpellDmgBonus(musicID);
    const int16 perLev = 4;
    const int16 bardLev = 6;
    const int32 expectedA = perLev * casterLev + bonus;

    auto castAtTarget = [&]() -> int32 {
        target->mHP = target->cHP = 10000;
        LOFSetForcedSaveThrowRoll(1);
        EventInfo xe; xe.Clear();
        xe.EActor    = caster;
        xe.ETarget   = target;
        xe.EVictim   = target;
        xe.eID       = musicID;
        xe.vRange    = 20;
        xe.EMap      = mp;
        xe.MM        = MM_MAXIMIZE;
        xe.isSpell   = true;
        ReThrow(EV_EFFECT, xe);
        LOFClearForcedSaveThrowRoll();
        return (int32)(10000 - target->cHP);
    };

    const int32 lossA = castAtTarget();
    /* Case B: same cast, but the bardic ally is now in the choir. A monster
       carries an ability as an EXTRA_ABILITY stati (Creature::AbilityLevel,
       src/Creature.cpp:3116), not through Player::GainAbility. */
    ally->GainPermStati(EXTRA_ABILITY, NULL, SS_PERM, CA_BARDIC_MUSIC,
        bardLev, 0);
    const int32 lossB = castAtTarget();

    const int32 expectBoost = perLev * (bardLev / 2);
    const int32 expectedB = expectedA + expectBoost;

    Error("MUSIC_CHOIR_PROBE: caster_lev=%d bonus=%d expectedA=%d lossA=%d "
        "expectedB=%d lossB=%d boost=%d",
        (int)casterLev, (int)bonus, (int)expectedA, (int)lossA,
        (int)expectedB, (int)lossB, (int)expectBoost);

    if (lossA != expectedA) {
        Error("MUSIC_CHOIR_PROBE: INCONCLUSIVE -- case A (no ally) lost %d, "
            "the engine's own maximized value is %d", (int)lossA,
            (int)expectedA);
        bail("case A did not match the engine's value");
        return;
    }

    if (lossB == expectedB)
        Error("MUSIC_CHOIR_PROBE: PASS");
    else
        Error("MUSIC_CHOIR_PROBE: FAIL -- case B (bardic ally) lost %d, "
            "want %d (case A %d + %d)", (int)lossB, (int)expectedB,
            (int)lossA, (int)expectBoost);

    /* Measure the value Travel uses as its range, without opening its prompt.
       SHADOW0 keeps the fixture's own level: 0 Aiswin favour, 0 shadowdancer
       levels, so the hard-coded maximized range is 12 + 2*0 = 12. */
    EventInfo shadow0; shadow0.Clear();
    shadow0.EActor = caster;
    shadow0.ETarget = caster;
    shadow0.EMap = mp;
    shadow0.eID = FIND("Shadow Step");
    shadow0.MM = MM_MAXIMIZE;
    caster->CalcEffect(shadow0);
    Error("MUSIC_CHOIR_PROBE: SHADOW0 %s level=%d expected=12 range=%d",
        shadow0.vCasterLev == 0 && shadow0.vDmg == 12 ? "PASS" : "FAIL",
        (int)shadow0.vCasterLev, (int)shadow0.vDmg);

    /* SHADOW3 gives the caster a known shadowdancer class level of 3. The
       simplest real route is Character::LevelAs (src/Create.cpp:4096), which
       reads ClassID[1]/Level[1] directly. Save the exact prior pair and
       restore it afterwards. Expected is the HARD-CODED constant 18:
       maximized 12 + 2*3. */
    const rID shadowdancerID = FIND("shadowdancer");
    const rID savedClass1 = caster->ClassID[1];
    const int8 savedLevel1 = caster->Level[1];
    caster->ClassID[1] = shadowdancerID;
    caster->Level[1] = 3;

    const int16 srcLev = max(caster->getGodLevel(FIND("Aiswin")),
        caster->LevelAs(shadowdancerID));
    if (srcLev != 3) {
        Error("MUSIC_CHOIR_PROBE: SHADOW3 INCONCLUSIVE -- the source reads "
            "3? god=%d class=%d class0=%d class1=%d level0=%d level1=%d",
            (int)caster->getGodLevel(FIND("Aiswin")),
            (int)caster->LevelAs(shadowdancerID),
            (int)caster->ClassID[0], (int)caster->ClassID[1],
            (int)caster->Level[0], (int)caster->Level[1]);
        caster->ClassID[1] = savedClass1;
        caster->Level[1] = savedLevel1;
    } else {
        EventInfo shadow3; shadow3.Clear();
        shadow3.EActor = caster;
        shadow3.ETarget = caster;
        shadow3.EMap = mp;
        shadow3.eID = FIND("Shadow Step");
        shadow3.MM = MM_MAXIMIZE;
        caster->CalcEffect(shadow3);
        Error("MUSIC_CHOIR_PROBE: SHADOW3 %s level=%d expected=18 range=%d",
            shadow3.vCasterLev == 3 && shadow3.vDmg == 18 ? "PASS" : "FAIL",
            (int)shadow3.vCasterLev, (int)shadow3.vDmg);
        caster->ClassID[1] = savedClass1;
        caster->Level[1] = savedLevel1;
    }

    target->Remove(true);
    ally->Remove(true);
    static const int16 DX[4] = {1,-1,0,0}, DY[4] = {0,0,1,-1};
    int16 dx = 0, dy = 0;
    bool foundLine = false;
    for (int dir = 0; dir < 4 && !foundLine; ++dir) {
        bool clear = true;
        for (int d = 1; d <= 3; ++d) {
            int16 x = px + DX[dir]*d, y = py + DY[dir]*d;
            if (!mp->InBounds(x,y) || mp->SolidAt(x,y) || mp->FCreatureAt(x,y)) {
                clear = false;
                break;
            }
        }
        if (clear && mp->LineOfFire(px,py,px+DX[dir]*3,py+DY[dir]*3,caster)) {
            dx = DX[dir]; dy = DY[dir]; foundLine = true;
        }
    }
    if (!foundLine) {
        Error("MUSIC_CHOIR_PROBE: CHAIN INCONCLUSIVE -- no clear line");
    } else {
        Monster *chainTargets[3];
        for (int i = 0; i < 3; ++i) {
            chainTargets[i] = makeMonster(koboldID,px+dx*(i+1),py+dy*(i+1));
            chainTargets[i]->ts.addCreatureTarget(caster,TargetEnemy);
            caster->ts.addCreatureTarget(chainTargets[i],TargetEnemy);
        }
        EventInfo chain; chain.Clear();
        chain.EActor = caster;
        chain.ETarget = chainTargets[0];
        chain.EVictim = chainTargets[0];
        chain.EMap = mp;
        chain.eID = FIND("Chain Lightning");
        chain.MM = MM_MAXIMIZE;
        chain.isSpell = true;
        const int16 chainBonus = caster->SpellDmgBonus(chain.eID);
        LOFSetForcedSaveThrowRoll(1);
        ReThrow(EV_EFFECT,chain);
        LOFClearForcedSaveThrowRoll();
        bool pass = true;
        for (int i = 0; i < 3; ++i) {
            const int32 loss = 10000 - chainTargets[i]->cHP;
            /* Chain Lightning keeps today's full damage on every target:
               the chain collects all targets first and strikes them with the
               final arc count, so per-arc reduction cannot apply. inc-5vfs. */
            const int32 expected = 6*casterLev + chainBonus;
            Error("MUSIC_CHOIR_PROBE: CHAIN target=%d handle=%d hostile=%d loss=%d expected=%d",
                i,(int)chainTargets[i]->myHandle,
                (int)chainTargets[i]->isHostileTo(caster),(int)loss,(int)expected);
            pass = pass && loss == expected;
            chainTargets[i]->Remove(true);
        }
        Error("MUSIC_CHOIR_PROBE: CHAIN %s final_count=%d caster_lev=%d bonus=%d",
            pass ? "PASS" : "FAIL",(int)chain.vChainCount,(int)casterLev,(int)chainBonus);
    }
    theGame->PlayMode = wasInPlay;
}

EvReturn Magic::ATouch(EventInfo &e)
  {
    if (e.MM & MM_PROJECT) {
      e.vRange = 6;
      //return ABeam(e);
      return ABallBeamBolt(e);
      }

    /* Set up the touch attack Stati */
    e.EActor->RemoveStati(TOUCH_ATTACK);
    e.EActor->GainTempStati(TOUCH_ATTACK,e.EActor,e.vDuration,SS_ENCH,0,
      LevelAdjust(e.EMagic->lval,e.vCasterLev, (e.EItem && e.EItem->isItem()) ? e.EItem->GetPlus() : 0),e.eID);   
    
    /* Skip over all the effect components with AR_TOUCH */
    while(TEFF(e.eID)->Vals(e.efNum+1) &&
      TEFF(e.eID)->Vals(e.efNum+1)->aval == AR_TOUCH)
      e.efNum++;
    return DONE;
}

/* upstream: a spell's creature target can die in the caster's attack of
   opportunity and then has no map position; the spell must not run on it.
   The original code does the same on every platform. Observed, inc-8vxk6,
   not sent. */
static bool SpellTargetGone(EventInfo &e) {
    Thing *t = e.ETarget;
    if (!t || !t->isCreature()) return false;
    return t->isDead() || !t->m || t->x == -1;
}

/* True when c carries an item that a cast of spell eID summoned. A redirected
   spell marks the item with its sub-effect ("Flame Blade" -> "flame blade;conjure"),
   whose displayed name is the spell's name in lower case. */
static bool HoldsSummonedItemOf(Creature *c, rID eID) {
    /* NAME() hands back one shared buffer: copy each name before the next call. */
    String spell = NAME(eID);
    Item *it;
    for (it = c->FirstInv(); it; it = c->NextInv()) {
        StatiIterNature(it,SUMMONED)
            if (S->h == c->myHandle && S->eID) {
                String nm = NAME(S->eID);
                if (S->eID == eID || !stricmp((const char*)nm, (const char*)spell))
                    StatiIterBreakout(it,return true)
            }
        StatiIterEnd(it)
    }
    return false;
}

/* Test hook (bd inc-qple2): INCURSION_SPEC_DRAIN_ROLL=<0..99> replaces the
   opposed-school drain roll in Creature::Cast. Unset or invalid: random(100). */
static int SpecDrainRoll() {
    static int fixed = -2;
    if (fixed == -2) {
        const char *s = getenv("INCURSION_SPEC_DRAIN_ROLL");
        char *end = NULL;
        long v = (s && *s) ? strtol(s, &end, 10) : -1;
        fixed = (s && *s && *end == 0 && v >= 0 && v <= 99) ? (int)v : -1;
    }
    return fixed >= 0 ? fixed : random(100);
}

/* upstream: a single-target attack spell at a fleeing creature skipped the
   terms offer and the confirm prompt a weapon attack gets, then charged the
   breach. Cast and Invoke (a learned spell the player holds as innate) both
   call this before any cost; false means abort. Area spells keep their own
   rule. Reasoned, inc-g1zfl (terms part ours, inc-gfq2), not sent. */
static bool AttackSpellFleeingOk(Creature *c, EventInfo &e) {
    if (!c->isPlayer() || !e.EVictim || e.EVictim == c ||
        !(TEFF(e.eID)->Purpose & EP_ATTACK) || !TEFF(e.eID)->Vals(0))
        return true;
    int8 av = TEFF(e.eID)->Vals(0)->aval;
    if (av != AR_BOLT && av != AR_RAY && av != AR_TOUCH)
        return true;
    return fleeingTermsConfirm(e, NULL);
}

EvReturn Creature::Cast(EventInfo &e) {
    int16 mCost, rating, dmg_pen, roll; 
    EvReturn res; Item *it; bool dmgFail, wasThreatened;
    int16 i, j, oHP, fc, sc; Creature *c; String MMStr;
    int16 castingTimeout = 
        3000 / max(25,100+10*(1 + e.EActor->Mod(A_INT) -
        TEFF(e.eID)->Level));
    int16 specMod; 
    Counterspeller csp[64]; int16 cc; EvReturn csr;
    /* inc-z1ba: clears the illusion identifier pointer on every return path. */
    IllusSpottedScope illusSpottedGuard;
    /* inc-4999 phase 4b: the focus this cast needs, for the CAST_RULES probe. */
    const char *focusReq = "none";

    dmgFail = false;
    roll = 1;
    rating = dmg_pen = 0;

    e.sp = theGame->SpellNum(e.eID);

    /* inc-4999 phase 4b: a Player cast that carries no chosen source (autobuff,
       script, quick key from an old save) follows one version too -- the first
       held source CastSourceFor names. Set before the probe so the probe, the
       focus tests and the rule readers all see the same version. */
    if (isPlayer() && !e.SpellSource)
        e.SpellSource = thisp->CastSourceFor(e.sp);

    /* inc-4999 phase 4a: when INCURSION_CAST_PROBE is set, write one
       errors.log line per player cast at entry, naming the spell (spaces as
       underscores) and the source this cast uses. Read by
       tools/check_cast_version.sh. */
    if (isPlayer() && getenv("INCURSION_CAST_PROBE")) {
        const char *srcName, *s;
        String sn = NAME(theGame->SpellID(e.sp));
        char nm[160];
        int32 nj;
        for (nj = 0, s = (const char*)sn; *s && nj < (int32)sizeof(nm) - 1;
             s++, nj++)
            nm[nj] = (*s == ' ') ? '_' : *s;
        nm[nj] = '\0';
        switch (e.SpellSource) {
            case SP_ARCANE: srcName = "arcane"; break;
            case SP_DIVINE: srcName = "divine"; break;
            case SP_PRIMAL: srcName = "primal"; break;
            case SP_BARDIC: srcName = "bardic"; break;
            default:        srcName = "none";   break;
        }
        Error("CAST_PROBE spell=%s source=%s", nm, srcName);
    }

    if (isCharacter())
        if (thisc->Spells[e.sp] & SP_INNATE)
            if (!e.MM)
                return ReThrow(EV_INVOKE,e);

    if (isMType(MA_ELF) && (TEFF(e.eID)->Schools & SC_NEC) && !(TEFF(e.eID)->Schools & SC_ABJ)) {
        IPrint("You can't cast necromatic spells.");
        return ABORT;
    } 

    if (HasStati(PARALYSIS))
        if (!(e.MM & MM_STILL) || !(e.MM & MM_VOCALIZE)) {
            IPrint("You can only cast still, vocalized spells while paralyzed.");
            return ABORT;
        }

    if (HasStati(POLYMORPH))
        if (HasMFlag(M_NOHANDS))
            if (!(e.MM & MM_STILL)) {
                IPrint("You cannot perform arcane gestures without hands!");
                return ABORT;
            }

    if (e.EVictim && e.EVictim->HasEffStati(-1,e.eID) && 
        (TEFF(e.eID)->HasFlag(EF_PERSISTANT) || TEFF(e.eID)->HasFlag(
        EF_PERMANANT) || TEFF(e.eID)->HasFlag(EF_CURSE)) &&
        e.eID != FIND("Bestow Curse")) {
        IPrint("Since the <Obj> already has <9><Res><7> cast on them, "
            "a second casting would have no effect.", e.EVictim, e.eID);
        return ABORT;
    }

    if (TEFF(e.eID)->HasFlag(EF_PERSISTANT) || TEFF(e.eID)->HasFlag(EF_PERMANANT))
        for(j=0;m->Fields[j];j++)
            if (m->Fields[j]->eID == e.eID && m->Fields[j]->Creator == myHandle)
                if (m->Fields[j]->FType & FI_MOBILE) {
                    IPrint("You already have <9><Res><7> cast on you, "
                        "a second casting would have no effect.", e.eID);
                    return ABORT;
                }

    /* upstream: a weapon-summoning spell (CREA_TEMP|CREA_WIELD) marks the
       ITEM with its SUMMONED stati, so the two refusals above never see it
       and a second cast makes a second weapon; a redirected spell marks the
       item with its sub-effect ("Flame Blade" -> "flame blade;conjure").
       Same code on Win32. Observed, inc-m790r, not sent. */
    if (TEFF(e.eID)->HasFlag(EF_PERSISTANT) || TEFF(e.eID)->HasFlag(EF_PERMANANT))
        if (HoldsSummonedItemOf(this, e.eID)) {
            IPrint("You already have <9><Res><7> cast on you, "
                "a second casting would have no effect.", e.eID);
            return ABORT;
        }

    if (isCharacter())
        if (thisc->Spells[e.sp] & SP_STAFF)
            e.isStaffSpell = true;

    e.isSpell = true;

    // ww: spellcasting requires real concentration! you can still
    // invoke innate abilities, though ...

    /* fjm: staff spells can be used in these conditions... */
    if (!e.isStaffSpell) {
        if (HasStati(RAGING)) {
            IPrint("You can't cast spells while you are in a killing rage!");
            return ABORT;
        } else if (HasStati(SPRINTING) || HasStati(TUMBLING)) {
            IPrint("You can't cast spells while you are sprinting or tumbling!");
            return ABORT;
        } else if (HasStati(CHARGING))  {
            if (HasStati(AUTO_CHARGE))
                RemoveStati(CHARGING);
            else {
                IPrint("You can't cast spells while charging!");
                return ABORT;
            }
        } else if (HasStati(ENRAGED))  {
            IPrint("You can't cast spells while enraged!");
            return ABORT;
        }
    }

    if (!AttackSpellFleeingOk(this, e))
        return ABORT;

    if (e.isStaffSpell)
        if (!(thisc->Spells[e.sp] & SP_KNOWN)) {
            int16 fc = GetStaffFatigueCost(e.eID);
            if (!LoseFatigue(fc,true))
                return ABORT;
        }

    if (e.sp == -1) {
        Error("Creature::Cast -- eID is not a valid spell!");
        return ABORT;
    }

    if (isPlayer())
        e.MM = MMFeats(e.sp) & ~MM_INHERANT;
    else
        e.MM = thism->SetMetamagic(e.eID,e.ETarget,(uint16)TEFF(e.eID)->Purpose);

    /* ww: are stuck in no-cast webbing or somesuch? */
    if (TTER(m->TerrainAt(x,y))->Event(e,m->TerrainAt(x,y)) == ABORT)
        return ABORT; 

    /* Silence DOES block staff-spells, though. */
    if (inField(FI_SILENCE) && !(e.MM & MM_VOCALIZE)) {
        IPrint("You can't cast spells in areas of magical silence.");
        return ABORT;
    }

    if (isPlayer())    
        if (InSlot(SL_WEAPON) && InSlot(SL_READY) && !(e.MM & MM_STILL))
            if (InSlot(SL_WEAPON) != InSlot(SL_READY)) {
                /* One might wonder why mages can cast spells while wielding
                a two-handed weapon, but not while wielding two weapons,
                or a weapon and a shield. The in-game reason is that with
                a 2H weapon, you can /hold/ (as opposed to fight with) it
                with one hand long enough to cast, whereas two weapons
                keep both hands continually occupied. The real reason, 
                though, is that the quarterstaff -- the most traditional
                mage weapon -- is two-handed, and would otherwise be
                nearly unusable by mages. */
                // ww: however, this just ends up being annoying: the player
                // can waste wall-clock time swapping the weapon out, casting
                // the spell and putting it back. Just adding the timeout here
                // is a very close approximation. 
                if (!HasFeat(FT_QUICK_DRAW) && !(e.MM & MM_STILL)) {
                    IPrint("You need a hand free for somatic components, so you stow something, cast the spell, and then put it back: this takes extra time.");
                    castingTimeout += 3000 / (100 + 10 * Mod(A_DEX));
                } 
            }

    if (!isCharacter())
        goto HasComponent;

    if (e.isStaffSpell)
        goto HasComponent;

    if (isPlayer() && (thisp->Spells[e.sp] & SP_INHERENT))
        goto HasComponent;

    /* inc-4999 phase 4b: the focus tests read the CAST version's flags, so an
       arcane cast needs no holy symbol (and no god) and a divine cast of a
       spell also held arcane still needs both. */
    {
    uint32 castFlags = thisc->SpellCastFlags(e.sp, e.SpellSource);

    if (castFlags & (SP_DIVINE|SP_DOMAIN))
        focusReq = "symbol";
    else if (!(castFlags & (SP_ARCANE|SP_PRIMAL|SP_BARDIC|SP_STAFF|SP_SORCERY)))
        focusReq = "book";

    /* An arcane spell needs no spellbook to cast; the book matters only
       when a Mage memorizes at a full rest. (inc-q04n) */
    if (castFlags & (SP_ARCANE|SP_PRIMAL|SP_BARDIC|SP_STAFF|SP_SORCERY))
        goto HasComponent;

    if (castFlags & (SP_DIVINE|SP_DOMAIN))
        if (HasHolySymbol(thisc->GodID))
            goto HasComponent;

    if (castFlags & (SP_DIVINE|SP_DOMAIN))
        IPrint("You need to have a holy symbol equipped to cast divine spells.");
    else
        IPrint("You don't have a spellbook with that spell currently in your inventory.");
    return ABORT;
    }

HasComponent:

    if (isCharacter() && thisc->SpellCastFlags(e.sp, e.SpellSource) & (SP_DIVINE|SP_DOMAIN)) {
        if (!thisp->GodID) {
            IPrint("You must have a god to cast spells.");
            return ABORT;
        }
        if (!thisp->isWorthyOf(thisp->GodID,false)) {
            IPrint("<Res> has revoked your access to <str> divine magic.",
                thisp->GodID, GodPronoun(thisp->GodID, true));
            return ABORT;
        }
    }

    if (HasStati(SINGING) && !(e.MM & MM_VOCALIZE)) {
        if (yn("Stop singing?",true))
            RemoveStati(SINGING);
        else
            return ABORT;
    }
    if (HasStati(ELEVATED) && !(e.MM & MM_STILL)) {
        if (!SkillCheck(SK_CLIMB, (GetStatiVal(ELEVATED) == ELEV_CEILING) ? 25: 15)) {
            IPrint("You try to perform arcane gestures from your perch, but "
                "instead slip and fall!");
            ClimbFall();
            goto SpellFails;
        }
    } else if (HasStati(LEVITATION) && !(e.MM & MM_STILL)) {
        if (!SkillCheck(SK_BALANCE, 7 + TEFF(e.eID)->Level*3)) {
            IDPrint("You are unable to perform the gestures correctly without "
                "solid footing!", "The <Obj> is unable to perform magical gestures "
                "successfully without solid footing!", this);
            goto SpellFails;
        }
    }

    if (!(e.MM & MM_VOCALIZE)) {
        Creature *cr; i;
        /* Optimization -- only PCs sing! 
        MapIterate(m,cr,i)
        if (cr->isCreature())
        */
        cr = theGame->GetPlayer(0);
        if (cr && cr->HasStati(SINGING))
            if (cr->GetStatiVal(SINGING) == BARD_SPELLBREAK)
                if (cr->DistFrom(this) <= cr->SkillLevel(SK_PERFORM)+2) {
                    int16 bardCheck, casterCheck;
                    SkillCheck(SK_CONCENT,0,true);
                    casterCheck = LastSkillCheckResult;
                    cr->SkillCheck(SK_PERFORM,0,true);
                    bardCheck = LastSkillCheckResult;
                    if (casterCheck >= bardCheck) {
                        IDPrint("You manage to cast correctly despite the "
                            "distracting chant.", "The <Obj> manages to cast "
                            "correctly despite the distracting chant.", this);
                    } else if (SavingThrow(WILL,10+cr->AbilityLevel(CA_BARDIC_MUSIC)/2
                        +cr->Mod(A_CHA), SA_CONF)) {
                            IDPrint("The chanting distracts you, spoiling your spell!",
                                "The chanting distracts the <Obj>, spoiling <his:Obj1> "
                                "spell!", this);
                            goto SpellFails;
                    } else {
                        IDPrint("The chanting confuses you utterly as you try to cast!",
                            "The chanting confuses the <Obj> utterly as <he:Obj1> tries "
                            "to cast!", this);
                        GainTempStati(CONFUSED,NULL,Dice::Roll(2,4),SS_ATTK,0,0);
                        goto SpellFails;
                    }
                }
    }

    mCost = getSpellMana(e.eID,e.MM,&specMod,e.SpellSource);

    if (e.MM & MM_QUICKEN) 
        castingTimeout /= 2; 

    /* Lower Mana, Test Spell Failure, etc.
    The actual effects of the spell are handled
    by the Magic class. */
    if ((cMana() < mCost) && !(Type == T_PLAYER && thisp->Opt(OPT_INF_MANA))) {
        IPrint("You don't have enough mana.");
        if (Type == T_PLAYER && cMana() >= (mCost / 2))
            if (thisp->MyTerm->yn(Format("Attempt spell anyway? (%d~%s)",
                    OverchannelChance(SpellRating(e.eID,0,false,e.SpellSource)),
                    mCost > cMana() ? "; all remaining mana" : ""))) {
                /* take damage */
                LoseMana(mCost);
                if (random(25)+80 > SpellRating(e.eID,0,false,e.SpellSource))
                    goto SpellFails;
                goto ContinueCasting;
            }
        return ABORT;
    }
ContinueCasting:

    /* inc-0hdyu: an aimed spell turns the light cone toward its target. */
    if (e.ETarget) FaceThing(e.ETarget);
    else if (e.isLoc) FaceSquare(e.EXVal, e.EYVal);

    if (e.MM && e.EActor->HasSkill(SK_METAMAGIC)) {
        fc = MMFeatLevels(e.MM);
        /* Since we're reducing skill inflation, let's make this a
        tad bit easier. DC 20 -> 10. */
        e.EActor->SkillCheck(SK_METAMAGIC,10,true,false); 
        sc = LastSkillCheckResult - 10;
        if (sc > 0) { 
            fc -= 1 + (sc / 5); 
            if (fc < 0) fc = 0; 
        } 
        if (fc) {
            e.EActor->IPrint(Format("Metamagic Fatigue Cost: %d (out of %d).",fc,
                MMFeatLevels(e.MM)));
            if (!LoseFatigue(fc,true)) return ABORT;
        }
    }

    /* upstream: the chance is the penalty, as the getSpellMana comment says; the
       2014 import (7b8504a) doubled it, on any compiler. Traced; inc-qple2; not sent. */
    if (specMod < 0)
        if (SpecDrainRoll() < abs(specMod)) {
            int16 sc = GetStatiVal(SPECIALTY_SCHOOL), worst, mod, i;
            mod = 50; worst = 0;
            for (i=0;i!=9;i++)
                if (TEFF(e.eID)->Schools & XBIT(i))
                    if (mod > SpecialistTable[sc][i]) {
                        mod = SpecialistTable[sc][i];
                        worst = i;
                    }
            e.EActor->IPrint("Lacking aptitude for <Str>, you find casting <9><Str2><7> draining.",
                Lookup(SchoolNames,XBIT(worst)),NAME(e.eID));
            LoseFatigue(1,false); 
            if (HasStati(ASLEEP))
                return DONE;
        }

    if (HasStati(POLYMORPH) && !(e.MM & MM_STILL)) {
        e.EActor->IPrint("Arcane gestures in this strange form take you extra time.");
        castingTimeout += 15;
    }
    if (HasStati(ELEVATED) && (GetStatiVal(ELEVATED) == ELEV_CEILING)) {
        e.EActor->IPrint("Your awkward perch causes casting to take extra time.");
        castingTimeout += 15;
    }
    if (HasStati(MOUNTED) && !(e.MM & MM_STILL) && SkillLevel(SK_BALANCE) < 20
            && SkillLevel(SK_RIDE) < 10) {
        e.EActor->IPrint("Casting on a moving mount takes you extra time.");
        castingTimeout += 15;
    }

    if (Type != T_PLAYER || !thisp->Opt(OPT_INF_MANA)) 
        SpendSpellMana(e.eID,mCost,TEFF(e.eID)->HasFlag(EF_LOSEMANA));

    MMStr = "";
    if (e.MM & MM_QUICKEN)
        MMStr += "quickened ";
    if (e.MM & MM_MAXIMIZE)
        MMStr += "maximized ";
    if (e.MM & MM_EMPOWER)
        MMStr += "empowered ";
    if (e.MM & MM_STILL)
        MMStr += "stilled ";
    if (e.MM & MM_VOCALIZE)
        MMStr += "vocalized ";
    if (e.MM & MM_TRANSMUTE)
        MMStr += "transmuted ";
    if (e.MM & MM_CONSECRATE)
        MMStr += "consecrated ";

    cc = 0;
    MapIterate(m,c,i)
        if (c->isCreature() && c != this)
            if (c->Perceives(this)) {
                bool identified = c->HasSkill(SK_SPELLCRAFT) && c->SkillCheck(SK_SPELLCRAFT,10+TEFF(e.eID)->Level,true);
                DisbeliefProbeIdentify(c, this, e.eID, identified);
                if (identified) {
                    c->IPrint("The <Obj> begins casting <Str><Str><5><Res><7><Str>.",this,
                        MMStr.GetLength() ? "a ":"", (const char*)MMStr,e.eID,
                        e.MM & MM_DEFENSIVE ? " defensively" : "");
                    if (cc < 62) {
                        csp[cc].Check = LastSkillCheckResult;
                        csp[cc].cr = c;
                        cc++;
                    }
                } else
                    c->IPrint("The <Obj> begins casting a spell<Str>.",this,
                    e.MM & MM_DEFENSIVE ? "defensively " : "");
            }

    csp[cc].cr = NULL;
    csp[cc].Check = 0;

    /* inc-z1ba: expose this cast's identifiers to the illusion grant sites for
       the rest of this call; the guard clears the pointer on every return. */
    illusSpottedGuard.Arm(csp, (TEFF(e.eID)->Schools & SC_ILL) != 0);

    oHP = cHP;

    if (!(e.MM & MM_VOCALIZE))
        e.EActor->MakeNoise(12);

    StateFlags |= MS_CASTING;
    if (e.MM & MM_STILL)
        StateFlags |= MS_STILL_CAST;
    if (isPlayer())
        thisp->statiChanged = true;

    if (!(e.MM & MM_DEFENSIVE || TEFF(e.eID)->HasFlag(EF_DEFENSIVE)))
        e.EActor->ProvokeAoO();
    if (e.EActor->isDead()) {
        StateFlags &= ~(MS_CASTING|MS_STILL_CAST);
        return ABORT;
    }
    FieldDeadTargetKill(e);
    /* upstream: see SpellTargetGone. Observed, inc-8vxk6, not sent. */
    if (SpellTargetGone(e)) {
        StateFlags &= ~(MS_CASTING|MS_STILL_CAST);
        return DONE;
    }

    if (e.EActor->HasStati(INVIS))
        if (!(e.EActor->GetStatiVal(INVIS) == INV_IMPROVED)) 
            if ((TEFF(e.eID)->Purpose & (EP_ATTACK|EP_CURSE|EP_SUMMON)) ||
                !((e.EVictim && e.EVictim->isCreature() && e.EVictim->isFriendlyTo(e.EActor)) || TEFF(e.eID)->HasFlag(EF_NOTBAD)))
                RemoveStati(INVIS);
    StatiIterNature(e.EActor,INVIS_TO)
        if (S->Val != INV_IMPROVED)
            if ((TEFF(e.eID)->Purpose & (EP_ATTACK|EP_CURSE|EP_SUMMON)) ||
                !((e.EVictim && e.EVictim->isCreature() && e.EVictim->isFriendlyTo(e.EActor)) || TEFF(e.eID)->HasFlag(EF_NOTBAD)))
                StatiIter_RemoveCurrent(e.EActor);
    StatiIterEnd(e.EActor)     

    /* Get Spell Rating */
    rating = SpellRating(e.eID,e.MM,false,e.SpellSource);
    roll   = random(100)+1;

    /* inc-4999 phase 4b: the CAST_RULES probe, once the cast's success chance,
       save DC and its attribute are known. Read by tools/check_cast_rules.sh.
       dcattr names the save-DC attribute; focus is the focus this version
       required. */
    if (isPlayer() && getenv("INCURSION_CAST_PROBE")) {
        const char *srcName, *s;
        String sn = NAME(theGame->SpellID(e.sp));
        char nm[160];
        int32 nj;
        for (nj = 0, s = (const char*)sn; *s && nj < (int32)sizeof(nm) - 1;
             s++, nj++)
            nm[nj] = (*s == ' ') ? '_' : *s;
        nm[nj] = '\0';
        switch (e.SpellSource) {
            case SP_ARCANE: srcName = "arcane"; break;
            case SP_DIVINE: srcName = "divine"; break;
            case SP_PRIMAL: srcName = "primal"; break;
            case SP_BARDIC: srcName = "bardic"; break;
            default:        srcName = "none";   break;
        }
        getSpellDC(e.eID, e.isArcaneTrickery,
                   (e.MM & MM_HEIGHTEN) == MM_HEIGHTEN, e.SpellSource);
        Error("CAST_RULES spell=%s source=%s chance=%d raw=%d dcattr=%s focus=%s",
              nm, srcName, (int)rating,
              (int)(p_base + p_int + p_lev + p_meta + p_spec + p_calc + p_circ + p_conc),
              dcs_attr ? dcs_attr : "?", focusReq);    }

    dmg_pen = 0;
    if (oHP > cHP) {
        dmg_pen = ((oHP-cHP)*300) / (mHP+GetAttr(A_THP));
        dmg_pen = max(0,dmg_pen - ((ConcentBuffer() - (concentUsed + p_conc))*5));
        rating -= dmg_pen;
    }  

    if (dmgFail) {
        IPrint("You fail to evoke the blurred runes in your damaged "
            "spellbook properly!");
        goto SpellFails;
    }

    if (!(isPlayer() && thisp->Opt(OPT_NO_SPELLFAIL)))
        if (roll > rating) {
SpellFails:
            // ww: now combat casting and quicken stack -- before you might
            // have had the un-intuitive situation where a spell cast with
            // quicken takes 15 but a spell disrupted with quicken takes 30!
            if (HasFeat(FT_COMBAT_CASTING))
                castingTimeout /= 2; 
            Timeout += castingTimeout; 

            if (roll <= rating + dmg_pen)
                IDPrint("Your spell is disrupted!",
                "The <Obj>'s spell is disrupted!", this);
            else {
                switch(random(3)) {
                case 0:
                    IDPrint("The spell fizzles.","The casting fails.",this);
                    break;
                case 1:
                    IDPrint("You fail to get the spell off.","The spell fails.", this);
                    break;
                case 2:
                    IDPrint("The magic fails you.","The casting fails.",this);
                    break;
                }
                Abuse(A_INT,1);
            }
            if (random(20) == 3) {
                IPrint("The incomplete spell drains your physical reserves.");
                LoseFatigue(1,false);
            } 
            return ABORT;
        }

    /* Set timeout for spellcasting */
    Timeout += castingTimeout; 

    csr = Counterspell(e,csp);
    if (csr == ABORT)
        return DONE;

    /* Spell Disruption Check */

    if (TEFF(e.eID)->ef.eval == EA_HEALING)
        if (e.EActor->HasAbility(CA_MAXIMIZE_HEALING))
            if (e.EActor->AbilityLevel(CA_MAXIMIZE_HEALING) >= TEFF(e.eID)->Level)
                e.MM |= MM_MAXIMIZE;

    if (isPlayer() && csr == NOTHING && // ww: optimization, can be removed later
        (e.EActor == e.EVictim || 
        (!e.EVictim && TEFF(e.eID)->ef.qval == 0))) { 
            Status * s = GetStati(HAS_ANIMAL,-1,0);
            if (s) {
                Creature *c = oCreature(s->h);
                EventInfo eCopy = e;
                eCopy.EVictim = c;
                if (ReThrow(EV_EFFECT,eCopy) != ABORT) 
                    e.EActor->IPrint(Format("%s is affected through your special bond.", (const char*)c->Name(0)));
            } 
    } 

    if (isCharacter())
        wasThreatened = isThreatened();
    else
        wasThreatened = false;

    res = ReThrow(EV_EFFECT,e);

    /* inc-59lq phase A1: a listed maintained spell leaves the caster
       concentrating once its effect has resolved. */
    if (res != ABORT)
        StartConcentration(e);

    if (e.MM && TEFF(e.eID)->HasFlag(EF_LOSEMANA))
        if (HasEffStati(-1,e.eID))
            GainTempStati(STORED_MM,
                GetEffStatiObj(-1,e.eID),
                GetEffStatiDur(-1,e.eID),
                SS_ENCH,
                e.MM & 0x0000FFFF,
                (e.MM & 0xFFFF0000) >> 16,
                e.eID, (int8)GetEffStatiCLev(-1,e.eID));    

    if (isCharacter() && wasThreatened) {
        if (TEFF(e.eID)->BaseChance <= 30) // SP_VERY_HARD
            Exercise(A_INT,random(12)+1,EINT_CASTING,30);
        else if (TEFF(e.eID)->BaseChance <= 60) // SP_HAND
            Exercise(A_INT,random(4)+1,EINT_CASTING,30);

        if (e.MM)
            Exercise(A_INT,random(MMFeatLevels(e.MM)*2)+1,EINT_CASTING,45);
    }    

    return res;
}

EvReturn Creature::Invoke(EventInfo &e)
  {
    EvReturn res, csr;

    if (HasStati(NAUSEA)) {
      IPrint("You can't use innate abilities while you are nauseated!");
      return ABORT;
      }
    if (HasStati(NEGATED))
      {
        HandleNegate(e);
        return ABORT;
      }  

    if (e.EVictim && e.EVictim->HasEffStati(-1,e.eID))
      {
        IPrint("Since the <Obj> already has <9><Res><7> cast on them, "
          "a second invocation would have no effect.", e.EVictim, e.eID);
        return ABORT;
      }
       
    if (!AttackSpellFleeingOk(this, e))
      return ABORT;

    if (!TEFF(e.eID)->HasFlag(EF_SPECABIL))
      IDPrint(NULL,"An <Obj> concentrates.",this);
    
    if (isMType(MA_ELF) && (TEFF(e.eID)->Schools & SC_NEC)
                        && !(TEFF(e.eID)->Schools & SC_ABJ))
      {
        Timeout += 20;
        IPrint("Nothing happens.");
        return DONE;
      } 
       
    int32 mCost = (TEFF(e.eID)->ManaCost);    

    // ww: this used to be one third of the cost, but that made enemy
    // innate spellcasters *way too strong*
    if (!isCharacter() || 
        !(thisp->Spells[theGame->SpellNum(e.eID)] & SP_KNOWN)) {
      /* Only charge mana for innate abilities that we /don't/ also
         know as spells proper. */
      if (cMana() < mCost) {
        IPrint("You don't have enough mana.");
        return ABORT;
      }


    if (TEFF(e.eID)->Purpose & EP_BUFF && HasFeat(FT_MYSTIC_PREPARATION)) {
      mCost = max( (mCost-2), 1);
    }
    SpendSpellMana(e.eID,mCost,TEFF(e.eID)->HasFlag(EF_LOSEMANA));
    } 

    Timeout += 20;
    
    e.isSpell = true; // ww: I think we want this. Otherwise we don't 
    // get the wis damage bonus on an innate magic missile, etc. 
    
    if (!HasFeat(FT_GUARDED_INVOCATION) && !TEFF(e.eID)->HasFlag(EF_DEFENSIVE))
      e.EActor->ProvokeAoO();
    // ww: we weren't checking this before!
    if (e.EActor->isDead())
      return DONE; 
    FieldDeadTargetKill(e);
    /* upstream: see SpellTargetGone. Observed, inc-8vxk6, not sent. */
    if (SpellTargetGone(e))
      return DONE;

    csr = Counterspell(e,NULL);
    if (csr == ABORT)
      return DONE;

    if (isPlayer() && // ww: optimization, can be removed later
        (e.EActor == e.EVictim || 
         (!e.EVictim && TEFF(e.eID)->ef.qval == 0))) { 
      Status * s = GetStati(HAS_ANIMAL,-1,0);
      if (s) {
        Creature *c = oCreature(s->h);
        EventInfo eCopy = e;
        eCopy.EVictim = c;
        eCopy.isSharedSpell = true;
        if ( ReThrow(EV_EFFECT,eCopy) != ABORT) 
          e.EActor->IPrint(
            Format("%s is affected through your special bond.", (const char*)c->Name(0)));
      } 
    } 

    res = ReThrow(EV_EFFECT,e);

    /* inc-59lq: an innate (SP_INNATE) cast arrives here, not in Cast. */
    if (res != ABORT)
        StartConcentration(e);

    return res;

  }
  
int SortBySpellcraftCheck(const void *a, const void *b) {
    return ((Counterspeller*)b)->Check - ((Counterspeller*)a)->Check;
} 
  
EvReturn Creature::Counterspell(EventInfo &e, Counterspeller *csp) {
    int16 cc, i, sn, lv, mCost;
    bool isDispel;
    rID csID, xID, dispID;
    Counterspeller _csp[64];
    Creature *c;

    if (csp) {    
        cc = 0;
        while(csp[cc].cr)
            cc++;
    } else {
        cc = 0;
        csp = _csp;

        MapIterate(m,c,i)
            if (c->isCreature() && c != this)
                if (c->Perceives(this)) 
                    if (c->HasSkill(SK_SPELLCRAFT)) {
                        if (e.Event != EV_CAST && !c->HasFeat(FT_BROAD_COUNTERSPELL))
                            continue;

                        c->SkillCheck(SK_SPELLCRAFT,0,true);
                        if (cc < 62) {
                            csp[cc].Check = LastSkillCheckResult;
                            csp[cc].cr = c;
                            cc++;
                        }
                    }

        csp[cc].cr = NULL;
        csp[cc].Check = 0;
    }

    qsort(csp,cc,sizeof(Counterspeller),&SortBySpellcraftCheck);

    lv = TEFF(e.eID)->Level + (e.MM & MM_FORTIFY ? 3 : 0);
    dispID = FIND("dispel magic");

    for (i=0;csp[i].cr;i++) {
        if (!(csp[i].cr->isHostileTo(this)))
            continue;

        /* For now, monsters only counterspell 33% of the time.
        Why? Because they know ALL the spells they have the
        caster level to cast, which would be tremendously
        unfair to a PC mage -- and the messages would just
        serve to hilight this fudge. */
        if (random(3) && !csp[i].cr->isPlayer())
            continue;

        /* We need to recheck this below -- this is an optimization. */
        if (!(csp[i].Check > 15 + TEFF(e.eID)->Level))
            continue;

        csID = 0;
        isDispel = false;
        for (sn=0;sn!=theGame->LastSpell();sn++)
            if (csp[i].cr->getSpellFlags(xID = theGame->SpellID(sn))  & SP_KNOWN)
                if (TEFF(xID)->Level >= lv)
                    if (TEFF(xID)->Schools & TEFF(e.eID)->Schools & (SC_ABJ|SC_ARC|SC_DIV|SC_ENC|SC_EVO|SC_ILL|SC_NEC|SC_THA|SC_WEA))
                        if (csID == 0 || TEFF(xID)->ManaCost < TEFF(csID)->ManaCost) {
                            csID = xID; mCost = max(TEFF(csID)->ManaCost, TEFF(e.eID)->ManaCost);
                        }

        if (!csID)
            if ((csp[i].cr->getSpellFlags(dispID) & SP_KNOWN)) {
                isDispel = true; mCost = max(TEFF(dispID)->ManaCost, TEFF(e.eID)->ManaCost);
            }

        if (!csID)
            continue;   

        if (!(csp[i].Check > 15 + TEFF(e.eID)->Level + (isDispel ? 5 : 0)))
            continue;

        if (csp[i].cr->SkillLevel(SK_SPELLCRAFT) >= 25)
            mCost = mCost / 3;
        else if (csp[i].cr->SkillLevel(SK_SPELLCRAFT) >= 20)
            mCost = mCost / 2;
        else if (csp[i].cr->SkillLevel(SK_SPELLCRAFT) >= 15)
            mCost = (mCost * 2) / 3;

        switch (csp[i].cr->isPlayer() ? ((Player*)csp[i].cr)->Opt(OPT_COUNTERSPELL) : 3) {
        case 0:  // do not counterspell
            goto DoNotCounter;
        case 1:  // always counterspell
            goto DoCounterspell;
        case 2:  // ask player
            if (csp[i].cr->yn(XPrint("Best opt. is <9><Res><5> (mana <Num>). Timeout <Num>. Counter?", csID, mCost, csp[i].cr->Timeout)))
                goto DoCounterspell;
            else
                goto DoNotCounter;
        case 3: // smart choice
            if (csp[i].cr->cMana() - mCost >= nhMana() / 2)
                if (e.EActor->Timeout < 50)
                    goto DoCounterspell;
            goto DoNotCounter;
        }

DoCounterspell:
        if (csp[i].cr->cMana() < TEFF(csID)->ManaCost) {
            csp[i].cr->IPrint("You lack the mana to counterspell.");
            continue;
        }          
        if (csp[i].cr->Timeout > 80) {
            csp[i].cr->IPrint("You're too busy to counterspell.");
            continue;
        }

        goto Counterspelled;
DoNotCounter:;
    } 

    // nobody's able to counterspell
    return NOTHING;

Counterspelled:
    EventInfo xe;
    xe.Clear();
    xe.EActor = csp[i].cr;
    xe.EVictim = this;
    TPrint(xe,"You mutter a quick counterspell using <9><Res><7>.",
        "The <EActor> counters your spell with <9><Res><7>.",
        "The <EActor> mutters a quick counterspell!", csID);

    csp[i].cr->Timeout += max(3, (isDispel ? 20 : 15) - csp[i].cr->SkillLevel(SK_SPELLCRAFT));
    LoseMana(mCost);

    if (csp[i].cr->HasFeat(FT_REFLECTIVE_COUNTERSPELL))
        if (e.EActor != e.EVictim && e.EVictim != NULL)
            if (e.EXVal != e.EActor->x ||  e.EYVal != e.EActor->y)
                if (TEFF(e.eID)->Purpose & (EP_ATTACK|EP_CURSE)) {
                    TPrint(xe, "Your counterspell turns the magic back on the <EVictim>!",
                        "The <EActor>'s counterspell turns your magic back on you!",
                        "The <EActor>'s counterspell turns the <EVictim>'s magic "
                        "back on <him:EVictim>.");
                    e.EVictim = e.EActor;
                    return NOTHING;
                }

    return ABORT;
}
   

int16 Creature::SpellRating(rID eID, uint32 mm, bool perceived, uint16 src)
  {
    int16 Chance;

    if (isMType(MA_ELF) && (TEFF(eID)->Schools & SC_NEC)
                        && !(TEFF(eID)->Schools & SC_ABJ))
      return 0;

    Chance = TEFF(eID)->BaseChance;
    Chance += Mod(A_INT)*5;
    Chance += CasterLev()*3;

    Chance -= MMFeatLevels(mm) * 10;

    /* This is not always correct -- it lets NPC wizards in plate
       mail cast spells that are shared on both the arcane and
       divine list without spell failure due to armour -- but its
       close enough for now. */
    if ( TEFF(eID)->HasSource(AI_THEURGY) || 
         TEFF(eID)->HasSource(AI_DRUIDIC) )
      Chance += max(Attr[A_ARC],Attr[A_DIV])*5;
    else
      Chance += Attr[A_ARC]*5;

    if (Chance > 90)
      Chance = 90 + ((Chance - 90) / 10);

    if (Chance > 50 && (mm & MM_SURE))
      return 100;

    return max(2,min((uint16)98,Chance));
  }

int16 p_base, p_int, p_lev, p_conc,
      p_meta, p_spec, p_calc, p_circ;
String ps_circ;
const char* ps_perfect, *ps_calc;

int16 Character::SpellRating(rID eID, uint32 mm, bool perceived, uint16 src)
  {
    int16 Chance,j; uint32 i;
    int16 concentLeft;
    int16 sp = theGame->SpellNum(eID);
    TEffect *te = TEFF(eID);
    uint32 flags = SpellCastFlags(sp, src);
    
    p_base = p_lev = p_circ = p_spec = p_meta = p_calc = p_int = p_conc = 0;
    ps_circ.Empty(); ps_perfect = NULL; ps_calc = NULL;
    
    if (isMType(MA_ELF) && (te->Schools & SC_NEC)
                        && !(te->Schools & SC_ABJ))
      return -1;
    
    /* Does the character have the needed spellbook equipped? */
    // ignore for now...
    if ((flags & (SP_INNATE|SP_STAFF))) {
      ps_perfect = (flags & SP_INNATE) ? "innate" : "staff";
      return 100;
    } 
    if (HasStati(POLYMORPH)) {
      TMonster * tm = TMON(mID);
      for(rID sID = tm->FirstRes(AN_INNATE); sID; 
          sID = tm->NextRes(AN_INNATE)) {
        if (sID == eID) {
          ps_perfect = "innate"; 
          return 100; 
          }
      } 
    }

    /* Is the spell known? */
    if (!(flags & (SP_KNOWN|SP_DOMAIN|SP_INHERENT))) {
      if (Type == T_PLAYER)
        if (thisp->Opt(OPT_ALL_SPELLS)) {
          if (TEFF(eID)->Level > ((CasterLev()+1)/2))
            return -1;            
          if (TEFF(eID)->HasSource(AI_WIZARDRY))
            goto KnowAnyway;
          if (TEFF(eID)->HasSource(AI_SORCERY))
            goto KnowAnyway;
          if (TEFF(eID)->HasSource(AI_THEURGY))
            goto KnowAnyway;
          if (TEFF(eID)->HasSource(AI_DRUIDIC))
            goto KnowAnyway;
          }
      return -1;
      }
    KnowAnyway:

    if (!te->BaseChance) /* Turn Undead or something for */
      return 99;                /* Wizard mode debugging.       */

    /* return the base chance + modifier */
    p_base = te->BaseChance;
    p_int  = Mod2(A_INT)*5;

    /*
        I want wizards to have some choice about where to put
      their skill points, rather than having Concentration be
      so utterly manditory. It's the skill you buy if you want
      to cast spells while distracted, not if you want to cast
      spells full-stop.
      Chance += 5 * (SkillLevel(SK_CONCENT) - (te->Level *3));
    */

    p_lev  = (CasterLev() - SAL(te->Level))*2;

    p_meta = -MMFeatLevels(mm)*5;
    
    if (HasStati(SPECIALTY_SCHOOL) && (flags & (SP_ARCANE))) {
      i = GetStatiVal(SPECIALTY_SCHOOL);
      p_spec = -50;
      /* Choose the most favourable modifier out of all the
         schools that the spell belongs to. */
      for(j = 0;j!=9;j++)
        if (TEFF(eID)->Schools & XBIT(j))
          p_spec = max(p_spec,SpecialistTable[i][j]);

      if (p_spec == -50)
        p_spec = 0;
      }     

    int16 *at;
    if (perceived) 
      at = KAttr;
    else
      at = Attr;
      
    p_calc = -100;
    if (flags & (SP_DIVINE|SP_DOMAIN))
      if (at[A_DIV]*5 > p_calc)
        { p_calc = at[A_DIV]*5; ps_calc = "divine"; }
    if (flags & (SP_BARDIC))
      if (at[A_BAR]*5 > p_calc)
        { p_calc = at[A_BAR]*5; ps_calc = "bardic"; }
    if (flags & (SP_PRIMAL))
      if (at[A_PRI]*5 > p_calc)
        { p_calc = at[A_PRI]*5; ps_calc = "primal"; }
    if (flags & (SP_SORCERY))
      if (at[A_SOR]*5 > p_calc)
        { p_calc = at[A_SOR]*5; ps_calc = "sorcery"; }
    if (flags & (SP_ARCANE))
      if (at[A_ARC]*5 > p_calc)
        { p_calc = at[A_ARC]*5; ps_calc = "arcane"; }
    if (p_calc == -100)
      p_calc = 0;
    
    
    /* upstream: STUCK used to share a grapple's -60 spell-success
       penalty here, though an anchored-but-ungrappled caster still has
       both hands and a functioning voice free -- a grapple binds those,
       an anchored foot does not. STUCK now takes -40, the same penalty
       a prone caster already took two lines down, and a grapple keeps
       -60. Plain event-flow logic, not a port artefact. Traced.
       inc-18q6. Not sent. */
    p_circ = 0; ps_circ.Empty();
    if (!(mm & MM_STILL)) {
      if (HasStati(GRAPPLED) || HasStati(GRAPPLING) || HasStati(GRABBED))
        { p_circ = -60; ps_circ += "grapple/"; }
      else if (HasStati(STUCK))
        { p_circ = -40; ps_circ += "stuck/"; }
      else if (HasStati(ENTANGLED))
        { p_circ = -20; ps_circ += "entangled/"; }
      else if (HasStati(PRONE))
        { p_circ = -20; ps_circ += "prone/"; }
      else if (m && TTER(m->TerrainAt(x,y))->HasFlag(TF_DEEP_LIQ))
        { p_circ = -40; ps_circ += "water/"; }
      else if (m && TTER(m->TerrainAt(x,y))->HasFlag(TF_STICKY))
        { p_circ = -40; ps_circ += "terrain/"; }
      }
    if (HasStati(MOUNTED) && isThreatened())
      { p_circ -= max(0,40 - SkillLevel(SK_RIDE)*2);
        ps_circ += "mounted/"; }
    
    concentLeft = ConcentBuffer() - concentUsed;
    p_conc = min(abs(p_circ),concentLeft*5);

    Chance = p_base + p_int + p_lev + p_meta + p_spec + p_calc + p_circ + p_conc;

    if (Chance > max(90,p_base))
      Chance = max(90,p_base) + ((Chance - max(90,p_base)) / 5);

    if (Chance > 50 && (mm & MM_SURE))
      return 100;

    return max(2,min((uint16)100,Chance));

  }
  
int16 dc_base, dc_attr, dc_focus, dc_trick, dc_will,
      dc_beguile, dc_hard, dc_lev, dc_height, dc_affinity;
const char *dcs_attr;
  
int16 Creature::getSpellDC(rID spID, bool isTrick, bool isHeight, uint16 src)
  {
    int32 sp_flags;
    dc_base = 10;
    
    dc_lev = TEFF(spID)->Level;
  
    if (isCharacter())
      sp_flags = ((Character*)this)->SpellCastFlags(theGame->SpellNum(spID), src);
    else
      sp_flags = SP_ARCANE | SP_DIVINE | SP_SORCERY | SP_PRIMAL;
      
    dc_attr = -20;
    if (sp_flags & SP_ARCANE)
      if (Mod(A_INT) > dc_attr)
        { dc_attr = Mod(A_INT); dcs_attr = "Int"; }
    if (sp_flags & (SP_DIVINE|SP_PRIMAL|SP_DOMAIN))
      if (Mod(A_WIS) > dc_attr)
        { dc_attr = Mod(A_WIS); dcs_attr = "Wis"; }
    if (sp_flags & (SP_SORCERY|SP_BARDIC|SP_INNATE))
      if (Mod(A_CHA) > dc_attr)
        { dc_attr = Mod(A_CHA); dcs_attr = "Cha"; }
    if (dc_attr == -20)
      dc_attr = 0;
    
    dc_focus = 0;
    StatiIterNature(this,SCHOOL_FOCUS)
        if (S->Mag & TEFF(spID)->Schools)
          dc_focus = 2;
    StatiIterEnd(this)

    if (sp_flags & SP_DOMAIN) {
      if (HasFeat(FT_DOMAIN_MASTERY))
        dc_focus += 4; 
      else if (HasFeat(FT_DOMAIN_FOCUS))
        dc_focus += 2; 
      }

    dc_beguile = 0;
    if (HasAbility(CA_BEGUILING_MAGIC))
      if (TEFF(spID)->HasFlag(EF_MENTAL))
        dc_beguile = max(0,Mod(A_CHA));
      
    dc_trick = isTrick ? 8 : 0;
    dc_height = isHeight ? 4 : 0;

    dc_hard = 0;
    if (TEFF(spID)->HasFlag(EF_HARDSAVE2))
      dc_hard += 2;
    if (TEFF(spID)->HasFlag(EF_HARDSAVE4))
      dc_hard += 4;
    if (TEFF(spID)->HasFlag(EF_HARDSAVE8))
      dc_hard += 8;
      
    dc_will = AbilityLevel(CA_ARCANE_WILL);

    dc_affinity = 0;
    if ( (isMType(MA_LIZARDFOLK) && (TEFF(spID)->Schools & SC_WATER)) ||
         (isMType(MA_DWARF) &&      (TEFF(spID)->Schools & SC_EARTH)) )
      dc_affinity += 2;

    return dc_base + dc_lev + dc_attr + dc_focus + dc_will +
           dc_beguile + dc_trick + dc_hard + dc_height + dc_affinity; 
  }
  
int16 Creature::getSpellMana(rID spID, uint32 MM, int16 *specMod2, uint16 src)
  {
    int16 mCost, mult, sp, specMod, j, sch;
    sp = theGame->SpellNum(spID);
    uint32 flags = isCharacter() ? ((Character*)this)->SpellCastFlags(sp, src)
                                 : (uint32)(SP_ARCANE|SP_DIVINE|SP_SORCERY|SP_PRIMAL);
    
    mCost = TEFF(spID)->ManaCost;

    if (specMod2)
      *specMod2 = 0;
    
    if (!(isPlayer() && (flags & SP_KNOWN)))
      if (HasEffStati(INNATE_SPELL,spID) || (isPlayer() && 
             (flags & SP_INNATE)))
        goto SkipSpellSpecifics;
        
    if (MM)
      {
        mult = 2 + MMFeatLevels(MM);
        mCost = (mCost * mult + 1) / 2;
        mCost = max(mCost,TEFF(spID)->ManaCost + (3*(mult-2)));
      }

    /* New rule -- specialist wizards suffer more for casting from thier
       opposition schools. The mana cost is modified by the specialist
       cost, and there is a percentage chance equal to the specialist
       penalty that the opposition spell drains a point of fatigue. Thus,
       wizards can use opposition spells, but not use them as staples of
       their strategy. This serves to diffrentiate the specialists from
       each other in play. */
    specMod = 0;
    if ((!isPlayer()) || (flags & SP_ARCANE))
      if (HasStati(SPECIALTY_SCHOOL)) {
        sch = GetStatiVal(SPECIALTY_SCHOOL);
        specMod = -50;
        /* Choose the most favourable modifier out of all the
           schools that the spell belongs to. */
        for(j = 0;j!=9;j++)
          if (TEFF(spID)->Schools & XBIT(j)) 
            specMod = max(specMod,SpecialistTable[sch][j]);
              
        if (specMod == -50)
          specMod = 0;
        }     

    
    if (TEFF(spID)->Purpose & EP_BUFF)
      {
        if (AbilityLevel(CA_PREPATORY_MAGIC))          
          {
            int16 percent = 100 - AbilityLevel(CA_PREPATORY_MAGIC)*5;
            mCost = max( (mCost*percent)/100 , 1);
          }
        if (HasFeat(FT_MYSTIC_PREPARATION))
          mCost = max( (mCost-2), 1);
      }
      
    if (specMod < 0)
      mCost += (mCost * abs(specMod)) / 10;
    else if (specMod > 0)
      mCost = max (1, mCost - ((mCost * abs(specMod)) / 50));

    if (specMod2)
      *specMod2 = specMod;
    
    SkipSpellSpecifics:
    
    if ( (isMType(MA_LIZARDFOLK) && (TEFF(spID)->Schools & SC_WATER)) ||
         (isMType(MA_DWARF) && (TEFF(spID)->Schools & SC_EARTH)) ) 
      mCost = (mCost+1)/2;
    
    return mCost;
  }

uint32 Creature::getStoredMM(rID spID) {
    uint32 MM = 0;
    StatiIterNature(this,STORED_MM)
        if (S->eID == spID)
            MM |= (S->Val + (S->Mag << 16));
    StatiIterEnd(this)
    return MM;
}

void Creature::getBuffInfo(int16 *pBuffCount, int16 *pManaCost, rID **pBuffList)
  {
    static rID buffList[64]; TEffect *te;
    int16 buffCount, manaCost, i; 
    
    buffCount = manaCost = 0;
    
    StatiIter(this)
      if (!(S->eID && S->Source == SS_ENCH))
        continue;
      for (i=0;i!=buffCount;i++)
        if (buffList[i] == S->eID)
          continue;
      te = TEFF(S->eID);
      if (!(te->HasFlag(EF_LOSEMANA) && te->HasFlag(EF_NOTBAD)))
        continue;
      buffList[buffCount] = S->eID;
      buffCount++;
      
      manaCost += getSpellMana(S->eID,getStoredMM(S->eID),NULL);
    StatiIterEnd(this)
    buffList[buffCount] = 0;
    if (pBuffCount)
      *pBuffCount = buffCount;
    if (pManaCost)
      *pManaCost = manaCost;
    if (pBuffList)
      *pBuffList = &buffList[0];
  }
   
void Character::RecalcStaffSpells()
  {
    int16 i, j; Item *it;
    rID StaffSpellList[64];
    
    for (i=0;i!=MAX_SPELLS;i++)
      Spells[i] &= ~SP_STAFF;
      
    if (!HasStati(STAFF_SPELLS))
      return;
      
    StatiIterNature(this,STAFF_SPELLS)
      it = oItem(S->h);
      if (!it->isKnown(KN_MAGIC))
        continue;
      memset(StaffSpellList,0,sizeof(rID)*64);
      RES(S->eID)->GetList(
            STAFF_SPELL_LIST,
            StaffSpellList, 63);
      for (j=0;j!=60;j++)
        {
          if (StaffSpellList[j] >= 256) {
            if (isMType(MA_ELF))
              if ((TEFF(StaffSpellList[j])->Schools & SC_NEC) &&
                  !(TEFF(StaffSpellList[j])->Schools & SC_ABJ))
                goto SkipNecro;
            Spells[theGame->SpellNum(
              StaffSpellList[j])] |= SP_STAFF;
            }
          else
            if (S->h && oThing(S->h)->isType(T_ITEM))
              if ((int32)oItem(S->h)->GetPlus() < (int32)StaffSpellList[j])
                goto FinishedThisList;
          SkipNecro:
          if (!(StaffSpellList[j] ||
                StaffSpellList[j+1] ||
                StaffSpellList[j+2]))
            break;
        }
      FinishedThisList:;
    StatiIterEnd(this)
  }
       
int16 Creature::GetStaffFatigueCost(rID spID)
  {
    int16 j, cost; Item *it;
    rID StaffSpellList[64];
    
    if (!HasStati(STAFF_SPELLS))
      return -1;
      
    StatiIterNature(this,STAFF_SPELLS)
      it = oItem(S->h);
      if (!it->isKnown(KN_MAGIC))
        continue;
      memset(StaffSpellList,0,sizeof(rID)*64);
      RES(S->eID)->GetList(
            STAFF_SPELL_LIST,
            StaffSpellList, 63);
      cost = 1;
      for (j=0;j!=60;j++) {
        if (StaffSpellList[j] < 256)
          cost = (int16)StaffSpellList[j];
        else if (StaffSpellList[j] == spID)
          StatiIterBreakout(this,return cost);
        if (!(StaffSpellList[j] ||
              StaffSpellList[j+1] ||
              StaffSpellList[j+2]))
          break;
        }
    StatiIterEnd(this)
    return -1;
  }

EvReturn Item::DrinkPotion(EventInfo &e)
  {
    EvReturn result;
    e.EActor->AccessTime(e.EItem);
    e.EItem = e.EItem->TakeOne();
    DPrint(e,NULL,"The <EActor> drinks <Str>.",(const char*)e.EItem->Name(NA_A));
    e.EItem->Remove(false);

    /*
       This is way too harsh for a roguelike, where potions of
       dimension door are supposed to keep you alive.
       e.EActor->ProvokeAoO();  // ww: SRD, Combat I
     */
    if (e.EActor->isDead())
      {
        e.EItem->Remove(true);
        return ABORT;
      }

    e.eID = eID;

    if (e.EActor->isMType(MA_ELF))
      if (e.eID && (TEFF(e.eID)->Schools & SC_NEC)
           && !(TEFF(e.eID)->Schools & SC_ABJ))
        {
          e.EActor->Timeout += 30;
          e.EActor->IPrint("Nothing happens.");
          e.EItem->Remove(true);
          return DONE;
        }

    result = ReThrow(EV_EFFECT,e);
    e.EActor->Timeout += 30;
    if (!e.EItem->isKnown(KN_MAGIC) && e.EActor->HasSkill(SK_ALCHEMY))
      if (e.EActor->SkillCheck(SK_ALCHEMY, 10 + e.EItem->ItemLevel(),true))
        e.EActor->IdentByTrial(e.EItem);

    // upstream: plain control-flow, not a port artefact -- no typedef,
    // pointer width, endianness or compiler extension is involved, so a
    // Win32/MSVC build of the original source loses the unit in exactly the
    // same places. TakeOne() above always leaves its unit outside the pack,
    // and this function used to end with an unconditional Remove(true) plus
    // two early returns that disposed of nothing: an ABORT from EV_EFFECT
    // destroyed the potion the effect had refused to produce, and the dead
    // and elf branches leaked their unit out of the world instead. The
    // sibling defect in Food::Eat is inc-i9q.1 at src/Item.cpp; Food::Eat's
    // StopEating branch is the give-back this path never had.
    // Evidence: Traced for the potion -- the ABORT is unreachable with the
    // effects lib/ ships today, so it is proved on Item::ReadScroll below,
    // which is the same function shape and whose ABORT a player can reach
    // with two keystrokes. See tools/check_consumable_abort.sh. inc-bp2.
    // Not sent.
    if (result == ABORT)
      e.EItem->GiveBackTo(e.EActor);
    else
      e.EItem->Remove(true);

    if (result != ABORT && e.EActor && e.EActor->m)
      HideTrigger(e.EActor, 0);
    return result;
  }

/* How a scroll unit leaves ReadScroll, in one place because there is one rule.
   TakeOne() at the top of ReadScroll always puts the unit outside the pack, so
   every exit owes it a disposal, and the exits must not be able to disagree
   about preservation. They DID disagree: the counterspell exit disposed of the
   unit with a bare Remove and never read preserved, so a reader whose scroll
   preservation should have saved the scroll lost it whenever an opponent
   countered him. inc-bp2. */
static void DisposeScroll(Item *it, Creature *cr, bool preserved)
  {
    if (preserved)
      it->GiveBackTo(cr);
    else
      it->Remove(true);
  }

/* inc-caq8: logs one line of light facts for the reader's square when a scroll
   is read. No game effect; a no-op unless INCURSION_READ_LIGHT_PROBE is set.
   Appends to logs/read-light.log key=value: turn, actor, x, y, mapfor, level,
   bright, lit, lightrange, infra, stack. Reader: tools/check_read_light.sh. */
static void ReadLightProbe(EventInfo &e)
  {
    FILE *f;
    if (!(f = fopen("logs/read-light.log", "a")))
      return;
    Creature *cr = e.EActor;
    Map *m = cr->m;
    fprintf(f, "turn=%u actor=%d x=%d y=%d mapfor=%d level=%d bright=%d"
      " lit=%d lightrange=%d infra=%d stack=%u\n",
      (unsigned)theGame->Turn, cr->isPlayer() ? 1 : 0, cr->x, cr->y,
      LightMapIsFor(m) ? 1 : 0, (int)LightLevelAt(cr->x, cr->y),
      m->BrightAt(cr->x, cr->y) ? 1 : 0, m->LightAt(cr->x, cr->y) ? 1 : 0,
      (int)cr->LightRange, (int)cr->InfraRange,
      (unsigned)e.EItem->Quantity);
    fclose(f);
  }

/* inc-caq8: reading magic writing needs light on the reader's square.
   Bands: dark (level < LIGHT_SEE_MIN) cannot read -> -1; dim (up to
   LIGHT_HIDE_MIN) -> +10 DC unless low-light vision -> 0; bright -> 0;
   infravision counts as bright. bead inc-caq8 */
int16 Creature::ReadLightDCMod()
  {
    if (InfraRange > 0) return 0;
    if (LightMapIsFor(m)) {
      uint8 lv = LightLevelAt(x, y);
      if (lv < LIGHT_SEE_MIN) return -1;
      if (lv < LIGHT_HIDE_MIN) return AbilityLevel(CA_LOWLIGHT) > 0 ? 0 : 10;
      return 0;
    }
    if (m->BrightAt(x, y) || LightRange > 0) return 0;
    if (m->LightAt(x, y)) return AbilityLevel(CA_LOWLIGHT) > 0 ? 0 : 10;
    return -1;
  }

EvReturn Item::ReadScroll(EventInfo &e)
  {
    EvReturn result, csr; int8 sLevel, cLevel;
    bool preserved;
    bool didRead = false;
    if (getenv("INCURSION_READ_LIGHT_PROBE"))
      ReadLightProbe(e);
    if (e.EActor->ConcentrationBlocks("item"))
      return ABORT;
    int16 rlm = e.EActor->ReadLightDCMod();
    if (rlm < 0)
      {
        e.EActor->IPrint("It is too dark to read the scroll.");
        return ABORT;
      }
    e.EActor->AccessTime(e.EItem);
    e.EItem = e.EItem->TakeOne();
    preserved = false;

    if (e.EActor->isMType(MA_ELF))
      if (e.eID && (TEFF(e.eID)->Schools & SC_NEC)
           && !(TEFF(e.eID)->Schools & SC_ABJ))
        {
          e.EActor->Timeout += 30;
          e.EActor->IPrint("Nothing happens.");
          e.EItem->Remove(true);
          return DONE;
        }

    sLevel = TEFF(eID)->Level*2-1;
    cLevel = (int8)e.EActor->SkillLevel(SK_DECIPHER);

    /*
    if (!cLevel) {
      e.EActor->IPrint("It's all just gibberish to you.");
      return ABORT;
      }
    */
    
    DPrint(e,NULL,"The <EActor> reads <Str>.", (const char*)e.EItem->Name(NA_A));

    if (TEFF(eID)->HasFlag(EF_STAPLE))
      sLevel -= 5;  // very easy to use a staple scroll 

    if (sLevel > cLevel)
      {
        e.EActor->IPrint("This scroll is powerful, and possibly beyond you!");
        if (!Inscrip.GetLength())
          Inscrip = "scary";  
        if (e.EActor->SavingThrow(WILL,15))
          if (e.EActor->yn("Stop reading?",false))
            {
              // upstream: plain control-flow, not a port artefact -- no
              // typedef, pointer width, endianness or compiler extension is
              // involved, so a Win32/MSVC build of the original source loses
              // the scroll here too. TakeOne() above has already taken this
              // unit out of the pack, and this branch returned without
              // giving it back, so a reader who accepted the offer to stop
              // paid a scroll for reading nothing. Same defect as inc-i9q.1
              // in Food::Eat (src/Item.cpp), whose refusal branch had to be
              // routed through StopEating for the same reason.
              // Evidence: Observed -- tools/check_consumable_abort.sh, seed
              // 5: before, "3 Scrolls of Wizard Sight" became 2 on answering
              // yes; after, the stack stays at 3. inc-bp2. Not sent.
              e.EItem->GiveBackTo(e.EActor);
              return ABORT;
            }
      }
      
    if (!e.EActor->SkillCheck(SK_DECIPHER,10 + sLevel + rlm,true))
      {
        DPrint(e,"The magic runs amok!","The magic runs amok!");
        /* WildMagic(e,sLevel); */               
        result = DONE;
        goto Failed;
      }

//DoScroll:
    if (LastSkillCheckResult > 20 + sLevel && !random(2)) {
      e.EActor->IPrint("You manage to preserve the power within the ancient writing!");
      preserved = true;
      }
    else {
      if (sLevel > cLevel)  
        e.EActor->IPrint("You manage to read the eldritch magic properly.");
      }
    e.EItem->Remove(false);
      
    e.eID = eID;

    didRead = true;

    csr = e.EActor->Counterspell(e,NULL);
    if (csr == ABORT)
      {
        /* The scroll was read and then countered, so it is spent -- unless
           this reader preserves his scrolls, which the exit below honours
           and this one used to ignore. */
        DisposeScroll(e.EItem, e.EActor, preserved);
        if (e.EActor && e.EActor->m)
          HideTrigger(e.EActor, 0);
        return DONE;
      }

    result = ReThrow(EV_EFFECT,e);

    /* inc-59lq phase A2 Part 3c: a scroll cast of a listed spell concentrates
       the reader too -- the path reaches EV_EFFECT without Creature::Cast. */
    if (result != ABORT)
      e.EActor->StartConcentration(e);

    if (!e.EItem->isKnown(KN_MAGIC) && e.EActor->HasSkill(SK_KNOW_MAGIC))
      if (e.EActor->SkillCheck(SK_KNOW_MAGIC,10 + e.EItem->ItemLevel(),true))
        e.EActor->IdentByTrial(e.EItem);

Failed:
    e.EActor->Timeout += max(10,50 - cLevel*2);

    if (e.EActor->SpellRating(eID) <= 0)
      {
        if (e.EActor->cMana() <= (TEFF(eID)->ManaCost*2)/3) 
          ThrowDmg(EV_DAMAGE,AD_NORM,TEFF(eID)->Level*2,
            "scroll strain",e.EActor,e.EActor,e.EItem);
        e.EActor->SpendSpellMana(eID,(TEFF(eID)->ManaCost*2)/3,TEFF(eID)->HasFlag(EF_LOSEMANA));
      }   
    DisposeScroll(e.EItem, e.EActor, preserved);
    if (didRead && e.EActor && e.EActor->m)
      HideTrigger(e.EActor, 0);
    return result;
  }
      
EvReturn Item::Activate(EventInfo &e)
  {
    EvReturn r; Item *unit = NULL;
    e.isActivation = true;
    if (!e.eID)
      e.eID = eID;

    if (e.EActor->ConcentrationBlocks("item"))
      return ABORT;

    e.EActor->Timeout += 30;
    e.EActor->AccessTime(e.EItem);
    
    if (e.EActor->isMType(MA_ELF))
      if (e.eID && (TEFF(e.eID)->Schools & SC_NEC)
           && !(TEFF(e.eID)->Schools & SC_ABJ))
        {
          e.EActor->IPrint("Nothing happens.");
          return DONE;
        }        

    if (e.EItem->Quantity > 1)
      unit = e.EItem = e.EItem->TakeOne();
    e.isItem = true;
    r = ReThrow(EV_EFFECT,e);

    /* inc-59lq phase A2 Part 3c: an activated item that casts a listed spell
       concentrates the user too -- EV_EFFECT without Creature::Cast. */
    if (r != ABORT)
      e.EActor->StartConcentration(e);

    // upstream: plain control-flow, not a port artefact -- no typedef, pointer
    // width, endianness or compiler extension is involved, so a Win32/MSVC
    // build of the original source loses the unit in exactly the same place.
    // TakeOne() above always leaves its unit outside the pack, so every exit
    // owes it a disposal, and this function had none on any exit, success
    // included. Activating a rod or a horn does not spend it, so one unit of
    // every stack died on every activation. The give-back was commented out
    // upstream because it fired for a Quantity-1 item too, and the Rod of the
    // Python (lib/m_items.irh) Remove(false)s the very rod it turns into a
    // snake; `unit` is what makes that safe, because it is set only when this
    // function did the splitting. Ceiling: a player carrying a STACK of those
    // transforming rods still gets one back, which no cheap test here can
    // tell apart from an ordinary activation.
    // Evidence: Observed -- tools/check_activate_stack.sh, seed 4: before,
    // "3 Horns of Plenty" became 2 on blowing one; after, the stack stays at
    // 3 and the horn still conjures the food. inc-od6j. Not sent.
    if (unit && !(unit->Flags & F_DELETE))
      unit->GiveBackTo(e.EActor);

    return r;

  }
      
EvReturn Item::UseStaff(EventInfo &e)
  {

    if (e.EActor && e.EActor->m)
      HideTrigger(e.EActor, 0);
    return DONE;
  }

EvReturn Item::ZapWand(EventInfo &e)
  {
    int16 Cost, roll, rollA, rollB, rollC, Rating, Lev, Supercharge, SpecBonus;
    EvReturn r, csr;
    if (!Charges)
      {
        Nothing:
        e.eID = 0;
        return ABORT; 
        // ww: previously this let you zap wands even when
        // you were out of chages! really! ReThrow(EV_EFFECT,e);
      }

    if (!e.eID && e.EItem)
      e.eID = e.EItem->eID;
    if (!e.eID)
      goto Nothing;

    if (e.EActor->ConcentrationBlocks("item"))
      return ABORT;

    int16 zappingTimeout = 
            2000 / max(25,100+e.EActor->Mod(A_INT)*5);  
    // ww: let's bring that INT mod into play here
    e.EActor->Timeout += zappingTimeout;
    e.EActor->AccessTime(e.EItem);

    if (e.EActor->isMType(MA_ELF))
      if ((TEFF(eID)->Schools & SC_NEC)
           && !(TEFF(eID)->Schools & SC_ABJ))
        goto Nothing;

    Cost = TEFF(eID)->ManaCost;
    if (e.EActor->isPlayer() && e.EPActor->Opt(OPT_INF_MANA))
      Cost = 0;

    if (e.EActor->cMana() < Cost)
      {
        if (e.EItem->isKnown(KN_PLUS|KN_MAGIC)) {
          e.EActor->IPrint("You don't have enough mana.");
          return ABORT;
          }
        if (e.EActor->cMana() >= max(1,Cost/2))
          {
            /* inc-1xr3: the wand-drain die count, shared by the prompt and
               the damage roll so the shown NdN cannot drift from the roll. */
            int16 drainDice = TEFF(e.eID)->ManaCost - (int16)e.EActor->cMana();
          if ((e.EItem->isKnown(KN_PLUS|KN_MAGIC)) &&
              e.EActor->yn(Format("Fire it anyway? (takes %dd4 damage)", drainDice),true))
            {
              ThrowDmg(EV_DAMAGE,AD_NORM,Dice::Roll(drainDice, 4,0),"wand drain",NULL,e.EActor,e.EItem);
              e.EActor->SpendSpellMana(e.eID,Cost,TEFF(e.eID)->HasFlag(EF_LOSEMANA));
              goto Success;
            }
          }
        if (!(e.EItem->isKnown(KN_PLUS|KN_MAGIC))) {
          e.EActor->IPrint("Your remaining mana fails to activate the wand.");
          e.EActor->SpendSpellMana(e.eID,Cost,TEFF(e.eID)->HasFlag(EF_LOSEMANA));
          }
        return DONE;
                  
      }
    Success:
    
    Supercharge = 0;

    Rating = e.EActor->SkillLevel(SK_USE_MAGIC); 
    
    rollA  = Dice::Roll(1,20);
    rollB  = Dice::Roll(1,20);
    rollC  = 0; 
    StatiIterNature(e.EActor, SKILL_BONUS)
      if (S->Val == SK_USE_MAGIC && S->Source == SS_PERM)
        rollC = Dice::Roll(1,20);
    StatiIterEnd(e.EActor)
    
    roll   = max(rollA,rollB);
    roll   = max(roll ,rollC);
    Lev    = e.EItem->ItemLevel();
    SpecBonus = 0; 
    if (TEFF(eID)->HasFlag(EF_STAPLE))
      Lev -= 5;  // very easy to use a staple wand 

    // ww: if you are a transmuter, you're better at using wands of
    // polymorph (or whatever). However, negative school bonuses don't
    // apply here -- otherwise an otherwise-equal wizard might actually be
    // worse than a warrior with a wand ...
    if (e.EActor->HasStati(SPECIALTY_SCHOOL)) {
      int i = e.EActor->GetStatiVal(SPECIALTY_SCHOOL);
      int m = -50;
      /* Choose the most favourable modifier out of all the
         schools that the spell belongs to. */
      for(int j = 0;j!=9;j++)
        if (TEFF(eID)->Schools & XBIT(j))
          m = max(m,SpecialistTable[i][j]);

      if (m > 0)
        SpecBonus = m / 5;
      }     
    Rating += SpecBonus;

    if (e.EActor->isPlayer()) {
      e.EPActor->MyTerm->SetWin(WIN_NUMBERS);
      e.EPActor->MyTerm->Clear();
      String skillStr;
      if (rollC)
        skillStr = Format("%cUse Magic Check:%c 1d20 (%d [%d/%d/%d]) %+d ",
        -MAGENTA, -GREY, roll, rollA, rollB, rollC, Rating - SpecBonus);
      else
        skillStr = Format("%cUse Magic Check:%c 1d20 (%d [%d/%d]) %+d ",
        -MAGENTA, -GREY, roll, rollA, rollB, Rating - SpecBonus);
      if (SpecBonus)
        skillStr += Format("%+d (spec) ",SpecBonus);
      skillStr += Format("= %d vs DC %d %c[%s]%c.",
        Rating+roll, 10+Lev/2, 
        Rating+roll >= 10+(Lev/2) ? -EMERALD: -RED,
        Rating+roll >= 20+Lev   ? "*success*" :
        Rating+roll >= 10+(Lev/2) ? "success" : "failure",
        -GREY);
      e.EPActor->MyTerm->Write(skillStr);
      if (e.EPActor->Opt(OPT_STORE_ROLLS))
        e.EPActor->MyTerm->AddMessage(skillStr);
      }

    /* ww: this was unbalanced -- supercharged wands that don't cost mana
     * *and* don't cast charges were infinite deathsticks --
     * now wands always drain charges and cost mana */
         if (Rating + roll >= 30 + Lev) { Supercharge = 4; }
    else if (Rating + roll >= 25 + Lev) { Supercharge = 3; }
    else if (Rating + roll >= 20 + Lev) { Supercharge = 2; }
    else if (Rating + roll >= 15 + Lev) { Supercharge = 1; }
    else if (Rating + roll >= 10 + Lev/2) { /* normal success */ }
    else goto Failure; 

    e.EActor->SpendSpellMana(e.eID,Cost + (Cost * Supercharge / ((Cost+1) * (Supercharge+1))),
                        TEFF(e.eID)->HasFlag(EF_LOSEMANA));

    Charges--;
    e.eID = eID;
    if (e.EVictim == e.EActor)
      DPrint(e,NULL,"The <EActor> fires an <EItem> at <him:EActor>self.");
    else if (e.EVictim) 
      TPrint(e,NULL,"The <EActor> fires an <EItem> at you.",
                    "The <EActor> fires an <EItem> at <ETarget>.");
    else
      DPrint(e,NULL,"The <EActor> fires an <EItem>.");
    if (Supercharge) {
      IPrint("It was a <str> shot!",
        Supercharge == 1 ? "good" : "great");
      e.EItem->SetInherentPlus(e.EItem->GetInherentPlus() + Supercharge);
      }

    csr = e.EActor->Counterspell(e,NULL);
    if (csr != ABORT) 
      r = ReThrow(EV_EFFECT,e);
    else
      r = DONE;
      
    /* inc-59lq phase A2 Part 3c: a wand cast of a listed spell concentrates
       the user too -- EV_EFFECT without Creature::Cast. */
    if (r != ABORT)
      e.EActor->StartConcentration(e);

    e.EItem->SetInherentPlus(e.EItem->GetInherentPlus() - Supercharge);
    
    //if (!Charges) { IPrint("The worn-out wand disappears!"); Remove(true); }

    return r;

    Failure:
    e.EActor->SpendSpellMana(e.eID,Cost/3,TEFF(e.eID)->HasFlag(EF_LOSEMANA));
    Charges--;
    e.eID = eID;
    DPrint(e,"You fail to activate the <EItem>.",
             "The <EActor> fails to activate an <EItem>.");
    if (!Charges) { IPrint("The worn-out wand disappears!"); Remove(true); }
    return DONE;

  }
