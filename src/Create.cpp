/* CREATE.CPP -- See the Incursion LICENSE file for copyright information.

Routines describing character creation, attribute determination,
feat selection and the advancement of class-based and racial abilities.
Also, general functions relating specifically to the Character class
that describe traits of full characters not shared by monsters.

String PickName(const char*NameList)
void Player::Create()
void Player::RollAttributes()
void Player::ChooseDomains()
void Character::AddAbilities(rID resID, int16 Lev)
uint32 Character::NextLevXP()
void Character::GainXP(uint32 _XP)
void Character::LoseXP(uint32 _XP)
void Character::GainXP(Creature *kill)
int16 Character::XPPenalty()
void Character::DrainXP(int32 amt)
void Player::AdvanceLevel()
void Player::GainFeat(int16 feat, int32 param)
void Player::GainAbility(int16 ab, uint32 pa, rID sourceID)
bool Character::FeatPrereq(int16 feat)
int8 Character::WepSkill(rID wID)
int8 Creature::WepSkill(rID wID)
bool Character::HasFeat(int16 ft)
int16 Character::MaxRanks(int16 sk)
bool Creature::HasSkill(int16 sk)
bool Character::HasSkill(int16 sk)
int16 Character::LevelAs(rID cl)
int16 Character::IAttr(int8 a)
int16 Character::CasterLev()
int16 Creature::SkillLevel(int16 sk)
int16 Creature::SkillAttr(int16 sk)
void  Character::TrainAs(rID cID)
void  Player::LearnSpell()
*/


#include "Incursion.h"
#define RF(a) (a^2)

int16 Studies[9][4] =
//    Study Index, Class Ability, Increase, Rate Ability is Gained
{ { STUDY_TURNING, CA_TURNING, 2, 1 } ,
{ STUDY_SMITE, CA_SMITE, 4, 1 },
{ STUDY_UNARMED, CA_UNARMED_STRIKE, 2, 1 },
{ STUDY_SNEAK, CA_SNEAK_ATTACK, 1, 2 },
{ STUDY_CASTING, CA_SPELLCASTING, 1, 1 },
{ STUDY_BARDIC, CA_LEGEND_LORE, 2, 1 },
{ STUDY_SHAPES, CA_WILD_SHAPE, 2, 1 },
{ STUDY_MOUNT, CA_SACRED_MOUNT, 3, 1 },
{ 0, 0 } };


int16 s_racial, s_enhance, s_feat, s_domain, s_item, s_train, s_syn,
s_armour, s_comp, s_circ, s_inh, s_size, s_ins, s_kit, s_focus;    

ReincarnationInfo RInf;

String & DescribeSkill(int16 sk);

/* The skill ranks and the attribute set are screens that return many numbers
   at once. Each number is one SourcedRoll key (the skill's name, or its
   attribute key); a source that holds them answers all of them. */
static const char *SkillSubName(int16 sk)
{
    static char buf[48];
    if (SkillInfo[sk].name)
        snprintf(buf, sizeof buf, "%s", SkillInfo[sk].name);
    else
        snprintf(buf, sizeof buf, "skill %d", (int)sk);
    return buf;
}

/* The one commit of a skill-rank screen. The Skill Manager calls it with the
   ranks it kept and the points it left unspent; the creation source calls it
   with a recorded answer and no points unspent. */
void Player::CommitSkillRanks(const int8 *ranks, const int8 *unspent)
{
    for (int16 i = 0; i != SK_LASTSKILL; i++)
        SkillRanks[i] = ranks[i];
    for (int16 i = 0; i != 6; i++)
        SpentSP[i] = TotalSP[i] - unspent[i];
}

static bool AttributesFromSource(int16 *attr)
{
    int32 v[7];
    /* Four dice keep three (3 to 18); point buy runs 3 to 18 as well. */
    for (int16 i = 0; i != 7; i++)
        if (!CreationAnswerRoll((CreationKey)(CK_ATTR_STR + i), NULL, v[i],
                CreationRange(3, 18)))
            return false;
    for (int16 i = 0; i != 7; i++)
        attr[i] = (int16)v[i];
    return true;
}

static void NoteAttributes(const int16 *attr)
{
    for (int16 i = 0; i != 7; i++)
        CreationNoteRoll((CreationKey)(CK_ATTR_STR + i), NULL, attr[i]);
}

static void GrantPerks(PerkSet& p, Player *target);
static Item *BuildPerkItem(Perk &pk, Perk &qsrc);
static void PerkCurseProbe(Player *p);
static int16 KitArmourValue(Item *it);
static void PerkQualityProbe(Player *p);
/* inc-4qni probe capture: when perkQualityCapture is set, CreatePerk copies
   the rolled item qualities into perkQualityGen for PerkQualityProbe. */
static bool perkQualityCapture = false;
static bool perkQualityGot = false;
static int16 perkQualityGen[8];

static bool AttributesFromSource(int16 *attr);
static void NoteAttributes(const int16 *attr);

String & PickName(const char*NameList, CreationKey key) {
    int16 i, NamePos[128], n;
    String Name;
    if (!NameList)
        return SC("Bob");

    n = 1; NamePos[0] = 0;
    for(i=0;NameList[i];i++)
        if (NameList[i] == '/')
            NamePos[n++] = i+1;

    /* The pick is among the names in the list, answered by name (spec B12). */
    {
        CreationPickList names;
        for (int16 q=0;q!=n;q++) {
            String one;
            for (int16 j=NamePos[q];NameList[j] && NameList[j]!='/';j++)
                one += NameList[j];
            names.Add((const char*)one.Trim());
        }
        int16 count = n;
        n = (int16)SourcedPick(key, names, [&]() { return (int32)random(count); });
    }
    for(i=NamePos[n];NameList[i] && NameList[i]!='/';i++)
        Name += NameList[i];

    return *tmpstr(Name.Trim());
}

hObj excessItems[30];

bool isExploreMode(Player *p) { 
    if (p->Opt(OPT_BEGINKIT) ||
        p->Opt(OPT_MAX_MANA) ||
        p->Opt(OPT_MAX_HP) ||
        (p->Opt(OPT_EASY_INTUIT) == 1) ||
        (p->Opt(OPT_POWER_STATS) >= 2) ||
        (p->Opt(OPT_DIFFICULTY) < 2) ||
        (p->Opt(OPT_ELUDE_DEATH) == 4))
        return true;
    return false;
}

/* The yes/no list every confirmation shares. */
static const CreationPickList &YesNoList()
{
    static CreationPickList list;
    if (list.names.empty()) {
        list.Add("no", 0);
        list.Add("yes", 1);
    }
    return list;
}

bool Player::AbandonCreation() {
    CreationMarkStep();
    return SourcedPick(CK_ABANDON, YesNoList(), [&]() {
        return yn("Abandon this character and return to the main menu?") ? 1 : 0; }) != 0;
}

/* INCURSION_KIT_PROBE -- logs where every starting item sits, plus the facts
   tools/check_kit_arrangement.sh needs to derive the expected arrangement
   (skill, dice, grip). Called once, at the end of Player::Create. It reads
   only; with the variable unset it returns at once. inc-zzwm. */
static void KitProbe(Player *p)
{
    Item *it; int16 i, sl; const char *where;
    if (!getenv("INCURSION_KIT_PROBE"))
        return;
    bool packrat = p->HasFeat(FT_FASTER_THAN_THE_EYE);
    Error("KIT_PROBE race=%s class=%s siz=%d twf=%d packrat=%d",
        NAME(p->RaceID), NAME(p->ClassID[0]), (int)p->Attr[A_SIZ],
        p->HasFeat(FT_TWO_WEAPON_STYLE) ? 1 : 0, packrat ? 1 : 0);
    /* The pack's normal limits, so the oracle can derive whether a spare weapon
       would fit it (inc-zzwm). weight/count are the live state, the rest come
       from the pack's template; count is the number of child stacks. */
    Item *pack = p->InSlot(SL_PACK);
    if (pack && pack->isType(T_CONTAIN))
    {
        TItem *pt = TITEM(pack->iID);
        int count = 0;
        hObj h = ((Container*)pack)->Contents;
        while (h) { count++; h = oItem(h)->Next; }
        Error("KIT_PACK weight=%d wlim=%d cap=%d count=%d maxsize=%d",
            (int)pack->Weight(), (int)pt->u.c.WeightLim,
            (int)pt->u.c.Capacity, count, (int)pt->u.c.MaxSize);
    }
    else
        Error("KIT_PACK none");
    for (it = p->FirstInv(); it; it = p->NextInv()) {
        sl = (p->InSlot(SL_WEAPON) == it) ? SL_WEAPON : -1;
        for (i = 0; i < SL_LAST && sl < 0; i++)
            if (p->InSlot(i) == it)
                sl = i;
        where = (sl >= 0) ? SlotNames[sl] : "loose";
        if (sl < 0 && it->GetParent() != (Thing*)p)
            where = "pack";
        TItem *ti = TITEM(it->iID);
        int grip2 = ((ti->HasFlag(WT_EXOTIC_1H) && !p->HasEffStati(WEP_SKILL,it->iID) &&
                      !p->HasFeat(FT_MONKEY_GRIP)) ||
                     (it->Size(p) + ti->HasFlag(WT_TWO_HANDED) >
                      (p->Attr[A_SIZ] + (it->isType(T_SHIELD) ? 0 : p->HasFeat(FT_MONKEY_GRIP))))) ? 1 : 0;
        Error("KIT_ITEM sl=%d slot=%s name=\"%s\" type=%d group=%u qty=%d eid=%d "
              "skill=%d size=%d grip2=%d weight=%d sd=%d,%d,%d ld=%d,%d,%d "
              "reach=%d near=%d arm=%d",
            (int)(sl >= 0 ? sl : (!strcmp(where,"pack") ? -2 : -1)), where, NAME(it->iID), (int)it->Type, (unsigned)ti->Group,
            (int)it->Quantity, (int)it->eID, (int)p->WepSkill(it),
            (int)it->Size(p), grip2, (int)it->Weight(),
            (int)ti->u.w.SDmg.Number, (int)ti->u.w.SDmg.Sides, (int)ti->u.w.SDmg.Bonus,
            (int)ti->u.w.LDmg.Number, (int)ti->u.w.LDmg.Sides, (int)ti->u.w.LDmg.Bonus,
            ti->HasFlag(WT_REACH) ? 1 : 0, ti->HasFlag(WT_STRIKE_NEAR) ? 1 : 0,
            it->isType(T_ARMOUR) ? (int)KitArmourValue(it) : 0);
    }
    /* inc-rt8l: the facts tools/check_beginner_kit.sh needs. dark is the
       monster-torch predicate; ranks lists every skill with ranks. */
    {
        String ranks;
        for (int k = 0; k < SK_COUNT; k++)
            if (p->GetSkillRanks(SkillByIndex(k)) > 0)
                ranks += Format("%d,", SkillByIndex(k));
        Error("KIT_FACTS dark=%d ranks=%s",
            (p->HasAbility(CA_INFRAVISION) || p->HasAbility(CA_TREMORSENSE) ||
             p->HasAbility(CA_BLINDSIGHT)) ? 1 : 0, (const char*)ranks);
        for (it = p->FirstInv(); it; it = p->NextInv())
            Error("KIT_STACK item=\"%s\" eff=\"%s\" qty=%d", NAME(it->iID),
                it->eID ? NAME(it->eID) : "", (int)it->Quantity);
    }
    Error("KIT_PROBE end");
}

/* INCURSION_KIT arrange -- the settled starting-kit design, rules 1-5, for the
   creation path only (inc-zzwm). Called once at the end of Player::Create,
   after all gear is granted, so it neither touches Character::GainItem (which
   NPCs and the in-play path also reach) nor changes monster behaviour. The
   five rules here:

     R1 worn gear: non-proficient armour or shield goes to the pack; the best
        proficient armour is worn.
     R2 weapon in hand: Creature::getPrimaryMelee picks the highest WepSkill,
        ties broken by average damage.
     R3 off hand: without Two-Weapon Style a proficient shield goes to the
        ready slot unless a two-handed weapon or the shield's own grip blocks
        it; with the feat the second-best melee weapon takes the ready slot
        and no shield is worn.
     R4 other weapons: a bow on a shoulder; thrown-only weapons in a pouch (or
        the pack when the five pouches are full); every other weapon in the
        pack.
     R5 belt pouches: only quick-use stacks (potions, ammunition, thrown
        weapons, wands, herbs, dusts, mushrooms) sit in SL_BELT1..SL_BELT5;
        quick-use beyond five pouches and everything else go to the pack.

   A weapon's candidate test and its damage key match
   tools/check_kit_arrangement.py exactly, which is the oracle. */
static bool KitMeleeCandidate(Creature *p, Item *it)
{
    if (!it->isType(T_WEAPON) || it->isType(T_BOW) || it->isType(T_MISSILE))
        return false;
    if (it->iID == FIND("pickaxe"))
        return false;
    if (it->isGroup(WG_THROWN) && !it->isGroup(WG_DAGGERS))
        return false;
    if (it->eID)
        return false;
    /* A weapon that cannot strike an adjacent square may not be the one in
       hand (inc-zzwm): it becomes a spare and follows R4. */
    if (it->isReachOnly())
        return false;
    if (it->Size(p) > p->Attr[A_SIZ] + 1)
        return false;
    return true;
}

static int16 KitDmg2(Item *it)
{
    Dice d = TITEM(it->iID)->u.w.SDmg;
    return d.Number * (d.Sides + 1) + 2 * d.Bonus;
}

/* Total armour value of an armour item across all three damage types. ArmVal
   is called with knownOnly=false so the plus and the adamant/orcish/dwarven
   qualities always count, even before the item is identified (inc-kzp1). */
static int16 KitArmourValue(Item *it)
{
    return ((Armour*)it)->ArmVal(0,false) + ((Armour*)it)->ArmVal(1,false) +
           ((Armour*)it)->ArmVal(2,false);
}

/* Quick-use items the design puts in a belt pouch: potions, ammunition,
   thrown-only weapons, wands, herbs, dusts and mushrooms. This matches the
   oracle (tools/check_kit_arrangement.py) and rule 5 of inc-zzwm. A thrown
   dagger is not thrown-only and so is a melee weapon, not quick-use. */
static bool KitQuickUse(Item *it)
{
    switch (it->Type)
    {
    case T_POTION: case T_MISSILE: case T_WAND:
    case T_HERB:   case T_DUST:    case T_MUSH:
        return true;
    default:
        return it->isType(T_WEAPON) && it->isGroup(WG_THROWN) &&
               !it->isGroup(WG_DAGGERS);
    }
}

/* The probe's grip2 test, reproduced here so the arrangement and the oracle
   agree on whether a shield needs both hands. See KitProbe above. */
static int KitGrip2(Player *p, Item *it, TItem *ti)
{
    return ((ti->HasFlag(WT_EXOTIC_1H) && !p->HasEffStati(WEP_SKILL,it->iID) &&
             !p->HasFeat(FT_MONKEY_GRIP)) ||
            (it->Size(p) + ti->HasFlag(WT_TWO_HANDED) >
             (p->Attr[A_SIZ] + (it->isType(T_SHIELD) ? 0 : p->HasFeat(FT_MONKEY_GRIP)))))
           ? 1 : 0;
}

/* Arrange's snapshot bound. A creation kit is a few dozen stacks; the cap is
   generous and the caller packs nothing if it is exceeded, so the arrange step
   can never truncate a character's kit silently. */
#define KIT_ARR_MAX 512

/* The arrange code must never place an item while iterating the owner's
   inventory. Character::GetInv (src/Inv.cpp:799) keeps its position in STATIC
   variables, and GainItem's TryStack loop, EV_INSERT and EV_WIELD all run their
   own FirstInv loops, so a placement inside a for(it=FirstInv();...) loop resets
   that loop's cursor and items are skipped or revisited. Snapshot the stacks
   first (inc-zzwm). Returns false, changing nothing, when the inventory holds
   more than `cap` stacks. */
static bool KitSnapshot(Player *p, Item **out, int cap, int *n)
{
    Item *it; int c = 0;
    for (it = p->FirstInv(); it; it = p->NextInv())
    {
        if (c >= cap)
            return false;
        out[c++] = it;
    }
    *n = c;
    return true;
}

/* Detach one item and place it in one inventory slot, silently. A WEAPON stack
   bound for a hand (SL_WEAPON, SL_READY) is split -- one unit is wielded and
   the remainder stays where it was, so the character never holds a whole stack
   (inc-zzwm). Everywhere else the stack is placed whole: a belt slot or the
   pack is not an active wield, and the design keeps quick-use stacks intact.
   Returns the placed item, or NULL when the placement fell through to GainItem
   and that did not seat it. */
static Item* KitToSlot(Player *p, Item *it, int16 slot)
{
    Item *one = it;
    if (it->isType(T_WEAPON) && it->GetQuantity() > 1 &&
        (slot == SL_WEAPON || slot == SL_READY))
        one = it->TakeOne();
    SetSilence();
    one->Remove(false);
    ThrowVal(EV_WIELD,slot,p,NULL,one);
    UnsetSilence();
    if (one->Owner() != p)
        p->GainItem(one,true);
    if (p->InSlot(slot) != one)
        p->GainItem(one,true);
    return (p->InSlot(slot) == one) ? one : NULL;
}

/* Detach an item and put it inside the pack container, silently. Falls back
   to the pack slot, then to GainItem, so nothing is ever dropped. */
static void KitToPack(Player *p, Item *it)
{
    Item *pack = p->InSlot(SL_PACK);
    SetSilence();
    it->Remove(false);
    /* inc-j12i0: a held pack that already holds a stack the item joins comes first */
    if (pack && pack->isType(T_CONTAIN) && p->AutoStackIntoPack(it,false))
    {
        UnsetSilence();
        return;
    }
    if (pack && pack->isType(T_CONTAIN))
        Throw(EV_INSERT,p,NULL,pack,it);
    else if (!p->InSlot(SL_PACK))
        ThrowVal(EV_WIELD,SL_PACK,p,NULL,it);
    UnsetSilence();
    if (pack && it->GetParent() == pack)
        return;
    if (it->Owner() != p || p->InSlot(SL_PACK) == it)
        return;
    p->GainItem(it,true);
}

/* Does the pack hold this item within the NORMAL limits Insert applies in
   play (weight, item count, size, content type), including the
   Faster-Than-The-Eye doubling? Creation's Insert path skips those limits, so
   the arrangement asks Container::FitsNormal directly -- one source of truth
   (inc-zzwm). False when there is no pack container. */
static bool KitPackFits(Player *p, Item *it)
{
    Item *pack = p->InSlot(SL_PACK);
    if (!pack || !pack->isType(T_CONTAIN))
        return false;
    return ((Container*)pack)->FitsNormal(it, p->HasFeat(FT_FASTER_THAN_THE_EYE))
           == Container::FITS;
}

/* Place one spare weapon by the settled rule (inc-zzwm): the pack only when it
   can hold the weapon within its normal limits; otherwise a free shoulder;
   only when both shoulders are taken, the pack regardless. A weapon already
   riding a shoulder is left there when the pack cannot hold it. Inventory
   order is preserved; no heavier-first priority. */
static void KitSpareWeapon(Player *p, Item *it)
{
    if (KitPackFits(p, it))
    {
        KitToPack(p,it);
        return;
    }
    if (p->InSlot(SL_LSHOULDER)==it || p->InSlot(SL_RSHOULDER)==it)
        return;
    if (!p->InSlot(SL_LSHOULDER))
        KitToSlot(p,it,SL_LSHOULDER);
    else if (!p->InSlot(SL_RSHOULDER))
        KitToSlot(p,it,SL_RSHOULDER);
    else
        KitToPack(p,it);
}

/* True when `it` is a spare weapon the R4 pass governs: a weapon that is
   neither in hand nor in the ready slot, nor a bow, nor a thrown-only stack
   (those are seated with the quick-use items). */
static bool KitIsSpareWeapon(Player *p, Item *it)
{
    if (it->Type != T_WEAPON || it->isType(T_BOW))
        return false;
    if (p->InSlot(SL_WEAPON)==it || p->InSlot(SL_READY)==it)
        return false;
    if (it->isGroup(WG_THROWN) && !it->isGroup(WG_DAGGERS))
        return false;
    return true;
}

/* A new character's starting inventory must not hold two copies of the same
   base item, from whatever source (class kit, race kit, Universal Gear, perks,
   god gifts); when copies collide creation keeps the better one and discards
   the rest (inc-6fii). "Same" is the same base item (same iID), whatever its
   plus or qualities. The kinds below may repeat or stack and are exempt: gold,
   food, potions, scrolls, ammunition, thrown-only weapons, herbs, mushrooms,
   dusts and light sources. Every other kind appears at most once. */
static bool KitDedupeExempt(Item *it)
{
    switch (it->Type)
    {
    case T_COIN: case T_FOOD: case T_POTION: case T_SCROLL:
    case T_MISSILE: case T_HERB: case T_MUSH: case T_DUST: case T_LIGHT:
        return true;
    default:
        /* Thrown-only weapons may stack; a thrown dagger is not thrown-only
           and follows the same test as KitIsSpareWeapon/KitQuickUse. */
        return it->isType(T_WEAPON) && it->isGroup(WG_THROWN) &&
               !it->isGroup(WG_DAGGERS);
    }
}

/* True when copy `cand` is the better of two copies of one base item: higher
   GetPlus, then one carrying an effect over one without, then (both being
   ties) the earlier copy wins, so callers scanning a snapshot in order reach
   the same keeper. DedupeStartingKit uses one keeper for a whole run, and its
   container rescue must agree with it, or an item could be moved into a copy
   that the pass then destroys. */
static bool KitBetterCopy(Item *cand, Item *best)
{
    return cand->GetPlus() > best->GetPlus() ||
           (cand->GetPlus() == best->GetPlus() &&
            cand->eID != 0 && best->eID == 0);
}

/* Move every item out of a duplicate container and into the copy that will be
   kept, before the duplicate is destroyed. An item the kept container will not
   accept within its normal limits goes to the character instead. The invariant
   this protects: a container is never destroyed while it still holds an item,
   so Remove(true) can never take the contents with it (inc-6fii). The contents
   are collected first; a removal would otherwise reset the walk's cursor. */
static void KitDrainContainer(Player *p, Container *keep, Container *doomed)
{
    Item *it, *snap[KIT_ARR_MAX]; int sn, k; hObj h;

    sn = 0;
    for (h = doomed->Contents; h && sn < KIT_ARR_MAX; h = oItem(h)->Next)
        snap[sn++] = oItem(h);
    for (k = 0; k < sn; k++)
    {
        it = snap[k];
        SetSilence();
        it->Remove(false);
        if (keep->FitsNormal(it, p->HasFeat(FT_FASTER_THAN_THE_EYE))
            == Container::FITS)
            Throw(EV_INSERT,p,NULL,keep,it);
        UnsetSilence();
        /* Insert either appended `it` to the keeper or merged it into an
           identical child, which destroys `it` (Item::TryStack). Only an item
           that went neither way -- the keeper refused it -- goes to the
           character, so a merged stack is never handed back to GainItem. */
        if (it->GetParent() != (Thing*)keep && !(it->Flags & F_DELETE))
            p->GainItem(it,true);
    }
}

/* Remove duplicate base items from the starting kit (inc-6fii). Called once at
   the end of Player::Create, after all gear is granted and before the kit is
   arranged. The inventory is collected first: KitSnapshot covers worn, carried
   and pack contents, and the removal calls below reset the static inventory
   cursor. A non-exempt stack (one iID, Quantity > 1) is cut to a single unit;
   several items with the same iID keep the better one -- higher GetPlus, then
   one with an effect over one without, then the first in inventory order -- and
   the rest are removed from the character and destroyed.

   A duplicate that is a container (T_CONTAIN: backpack, pouch, quiver) must
   not be destroyed with its contents: the rescue pass moves each doomed
   container's contents into the keeper first, then the inventory is collected
   again so the moved items -- now loose -- take their turn in the duplicate
   pass instead of vanishing with the container. */
static void DedupeStartingKit(Player *p)
{
    Item *it, *snap[KIT_ARR_MAX]; int sn, a, b;

    if (!KitSnapshot(p,snap,KIT_ARR_MAX,&sn))
        return;

    /* Pass one: drain every doomed duplicate container into its keeper. */
    for (a=0;a<sn;a++)
    {
        Item *keep = snap[a];
        if (!keep || KitDedupeExempt(keep) || !keep->isType(T_CONTAIN))
            continue;
        for (b=a+1;b<sn;b++)
        {
            Item *cand = snap[b];
            if (!cand || cand->iID != keep->iID || KitDedupeExempt(cand))
                continue;
            if (KitBetterCopy(cand, keep))
                keep = cand;
        }
        for (b=a;b<sn;b++)
            if (snap[b] && snap[b] != keep && !KitDedupeExempt(snap[b]) &&
                snap[b]->iID == keep->iID)
                KitDrainContainer(p, (Container*)keep, (Container*)snap[b]);
    }

    /* Pass two: the inventory changed above, so collect it again. Contents the
       rescue freed now appear as loose items and are deduped like any other. */
    if (!KitSnapshot(p,snap,KIT_ARR_MAX,&sn))
        return;

    /* A single non-exempt stack of one base item is cut to one unit. */
    for (a=0;a<sn;a++)
        if (!KitDedupeExempt(snap[a]) && snap[a]->GetQuantity() > 1)
            snap[a]->SetQuantity(1);

    /* Among several items with the same iID, keep the best and destroy the
       rest. GetInv walks pack contents too, so a packed copy collides with a
       worn or carried one; a removed item is skipped by later comparisons. */
    for (a=0;a<sn;a++)
    {
        Item *best = snap[a];
        if (!best || KitDedupeExempt(best))
            continue;
        for (b=a+1;b<sn;b++)
        {
            Item *cand = snap[b];
            if (!cand || cand->iID != best->iID || KitDedupeExempt(cand))
                continue;
            if (KitBetterCopy(cand, best))
                best = cand;
        }
        for (b=a;b<sn;b++)
            if (snap[b] && snap[b] != best && !KitDedupeExempt(snap[b]) &&
                snap[b]->iID == best->iID)
            {
                /* inc-6fii: never destroy a container that still holds an
                   item. Pass one drains duplicates, so this should not fire. */
                if (snap[b]->isType(T_CONTAIN) &&
                    ((Container*)snap[b])->Contents)
                    continue;
                snap[b]->Remove(true);
                snap[b] = NULL;
            }
    }
}

/* True when the character holds an item of base type `iID`, in the pack too. */
static bool KitHolds(Player *p, rID iID)
{
    Item *it;
    for (it = p->FirstInv(); it; it = p->NextInv())
        if (it->iID == iID)
            return true;
    return false;
}

/* Beginner's Kit (OPT_BEGINKIT): a share of Roark's NECESSITIES list, read at
   creation so a row added to the list reaches the kit by its item type. Kit
   count 0 skips a row, N gives N, KIT_BY_TYPE applies the type rule. Must run
   after the base skill-tool grant, which it does not duplicate. inc-rt8l. */
static void GrantBeginnerKit(Player *p)
{
    rID list[256], rid = FIND("Roark Ironbeard");
    rID klist[32];
    int i, j;
    if (!p->Opt(OPT_BEGINKIT))
        return;
    if (rid && TMON(rid)->GetList(NECESSITIES, list, 256))
        for (i = 0; i + 3 < 253 && list[i]; i += 4)
        {
            rID iID = list[i], eID = list[i + 1];
            int32 tier = (int32)list[i + 2], kit = (int32)list[i + 3], n;
            int16 itype = TITEM(iID)->IType;
            if (kit == 0 || itype == T_FOOD)
                continue;
            n = (kit == KIT_BY_TYPE) ? (tier + 1) / 2 : kit;
            if (kit == KIT_BY_TYPE && itype != T_POTION && itype != T_SCROLL)
            {
                if (itype == T_LIGHT)
                {
                    if (p->HasAbility(CA_INFRAVISION) ||
                        p->HasAbility(CA_TREMORSENSE) ||
                        p->HasAbility(CA_BLINDSIGHT))
                        continue;
                }
                else if (TEFF(iID)->GetList(SKILL_KIT_FOR, klist, 32))
                {
                    bool ranked = false;
                    for (j = 0; j < 31 && klist[j]; j++)
                        if (p->GetSkillRanks(klist[j]) > 0)
                            ranked = true;
                    if (!ranked || KitHolds(p, iID))
                        continue;
                    n = 1;
                }
            }
            Item *it = NULL;
            CreationItem made;
            if (SourcedItem(CK_BEGINKIT_ITEM, made, [&](CreationItem &io) {
                it = Item::Create(iID);
                if (!it)
                    return;
                it->MakeMagical(eID, it->GetInherentPlus());
                it->SetQuantity(n);
                it->IFlags &= (IF_CURSED | IF_BLESSED);
                CreationDescribeItem(io, it);
            }))
                it = CreationMakeItem(made);
            if (!it)
                continue;
            p->GainItem(it, true);
        }
    Item *food = Item::Create(FIND("food ration"));
    if (food)
    {
        food->SetQuantity(SourcedRoll(CK_BEGINKIT_FOOD,
            []() { return (int32)Dice::Roll(3, 2, 4); }, NULL, CreationRange(7, 10)));
        p->GainItem(food, true);
    }
}

/* Best melee candidate by the design's key, excluding one item. `skip` may be
   NULL. Returns NULL when none remains. */
static Item* KitBestMelee(Player *p, Item *skip)
{
    Item *it, *best = NULL; bool have = false;
    int16 bskill = 0, bdmg2 = 0;
    for (it=p->FirstInv();it;it=p->NextInv())
        if (it != skip && KitMeleeCandidate(p,it))
        {
            int16 skill = p->WepSkill(it);
            int16 dmg2 = KitDmg2(it);
            if (!have || skill > bskill || (skill == bskill && dmg2 > bdmg2))
            {
                best = it; bskill = skill; bdmg2 = dmg2; have = true;
            }
        }
    return best;
}

static void ArrangeStartingKit(Player *p)
{
    Item *it, *main, *second, *wear = NULL;
    Item *snap[KIT_ARR_MAX]; int16 i; int sn, k;

    /* R1: no non-proficient armour or shield is worn or pocketed; the best
       proficient armour is worn. T_ARMOUR and T_SHIELD are the only worn
       types the oracle's R1 proficiency test covers. Collected first: the
       placement calls below reset the static inventory cursor (inc-zzwm). */
    if (!KitSnapshot(p,snap,KIT_ARR_MAX,&sn))
        return;
    for (k=0;k<sn;k++)
        if ((snap[k]->isType(T_ARMOUR) || snap[k]->isType(T_SHIELD)) &&
            p->WepSkill(snap[k]) <= 0)
            KitToPack(p,snap[k]);
    /* Read-only, so the static cursor is safe to use directly. */
    for (it=p->FirstInv();it;it=p->NextInv())
        if (it->isType(T_ARMOUR) && p->WepSkill(it) > 0)
            /* Best proficient armour by total armour value including its
               enchantment, so a plate mail +2 can beat a plain field plate
               (inc-kzp1). Proficiency stays the primary key. */
            if (!wear || p->WepSkill(it) > p->WepSkill(wear) ||
                (p->WepSkill(it) == p->WepSkill(wear) &&
                 KitArmourValue(it) > KitArmourValue(wear)))
                wear = it;
    if (wear && p->InSlot(SL_ARMOUR) != wear)
    {
        Item *old = p->InSlot(SL_ARMOUR);
        KitToSlot(p,wear,SL_ARMOUR);
        /* A displaced worn armour goes to the pack, never orphaned: Wield
           overwrites the slot without removing the old armour (inc-kzp1). */
        if (old && old != wear && old->GetParent() == p)
            KitToPack(p,old);
    }

    /* R2: the weapon in hand is the design's best melee weapon. */
    main = p->getPrimaryMelee();
    bool main_two = main && KitGrip2(p,main,TITEM(main->iID));

    /* Character::Wield refuses a two-handed weapon while either the weapon
       or the ready slot is occupied (src/Inv.cpp:367), so vacate both before
       attempting such a wield. Without this the two-handed polearm is turned
       back, KitToSlot's GainItem fallback packs it, and the hand ends empty.
       The shield that normally sits in the ready slot is one such occupant;
       rule 3 blocks it anyway when the weapon needs both hands. */
    if (main && main_two)
    {
        if (p->InSlot(SL_READY) && p->InSlot(SL_READY) != main)
            KitToPack(p,p->InSlot(SL_READY));
        if (p->InSlot(SL_WEAPON) && p->InSlot(SL_WEAPON) != main)
            KitToPack(p,p->InSlot(SL_WEAPON));
    }

    if (main && p->InSlot(SL_WEAPON) != main)
    {
        Item *old = p->InSlot(SL_WEAPON);
        Item *placed = KitToSlot(p,main,SL_WEAPON);
        /* If `main` was a stack, only one unit is now in hand; the rest of the
           stack stays in inventory and is packed by R4 below. Track the unit
           actually wielded so R3 and R4 reason about the item, not the stack. */
        if (placed)
            main = placed;
        if (old && old != main && old->GetParent() == p)
            KitToPack(p,old);
    }

    /* Clear any worn shield before putting the off hand in order. */
    if (p->InSlot(SL_READY))
        if (p->InSlot(SL_READY) != main)
            KitToPack(p,p->InSlot(SL_READY));

    if (p->HasFeat(FT_TWO_WEAPON_STYLE))
    {
        /* R3 with the feat: the second-best melee weapon is readied and no
           shield is worn. A two-item stack of the best weapon supplies both
           hands: the remainder of `main`'s stack is still a candidate. */
        second = KitBestMelee(p,main);
        if (second && !main_two && p->InSlot(SL_READY) != second)
            KitToSlot(p,second,SL_READY);
    }
    else
    {
        /* R3 without the feat: a proficient, one-hand shield is readied,
           unless the weapon in hand needs both hands. Read-only loop. */
        Item *shield = NULL;
        for (it=p->FirstInv();it;it=p->NextInv())
            if (it->isType(T_SHIELD) && p->WepSkill(it) > 0 &&
                !KitGrip2(p,it,TITEM(it->iID)))
                if (!shield)
                    shield = it;
        if (!main_two && shield && p->InSlot(SL_READY) != shield)
            KitToSlot(p,shield,SL_READY);
    }

    /* A non-weapon on a shoulder (a scroll creation mis-seated, say) never
       belongs there; clear it before a bow or a spare weapon needs the slot.
       Slot-keyed, and only non-weapons, so a spare already riding a shoulder
       is not disturbed here (inc-zzwm). */
    for (i=SL_LSHOULDER; i<=SL_RSHOULDER; i++)
        if (p->InSlot(i) && !p->InSlot(i)->isType(T_BOW) &&
            p->InSlot(i)->Type != T_WEAPON)
            KitToPack(p,p->InSlot(i));

    /* R4: bows ride on a shoulder; thrown-only weapons go to a belt pouch
       (or the pack when the pouches are full); every other spare weapon goes
       to the pack only when the pack can hold it within its normal limits --
       otherwise a free shoulder, and only when both shoulders are taken the
       pack regardless (Brian's ruling, inc-zzwm). A bow on a shoulder is left
       alone only if it is already there; more than one bow goes to the pack,
       since the design gives the shoulders to a single bow. Collected first:
       placement resets the static cursor (inc-zzwm). */
    if (!KitSnapshot(p,snap,KIT_ARR_MAX,&sn))
        return;
    bool bow_placed = false;
    for (k=0;k<sn;k++)
        if (snap[k]->isType(T_BOW))
        {
            it = snap[k];
            if (!bow_placed && (p->InSlot(SL_LSHOULDER)==it || p->InSlot(SL_RSHOULDER)==it))
                bow_placed = true;
            else if (!bow_placed && !p->InSlot(SL_LSHOULDER))
            {
                KitToSlot(p,it,SL_LSHOULDER);
                bow_placed = true;
            }
            else if (!bow_placed && !p->InSlot(SL_RSHOULDER))
            {
                KitToSlot(p,it,SL_RSHOULDER);
                bow_placed = true;
            }
            else if (p->InSlot(SL_LSHOULDER)!=it && p->InSlot(SL_RSHOULDER)!=it)
                KitToPack(p,it);
        }
    /* Pass 1: every spare the pack can hold goes there, freeing a shoulder a
       later spare may need. Without this, a spare considered while both
       shoulders held weapons that themselves belong in the pack would be
       packed although a shoulder frees up moments later (inc-zzwm). */
    if (!KitSnapshot(p,snap,KIT_ARR_MAX,&sn))
        return;
    for (k=0;k<sn;k++)
        if (KitIsSpareWeapon(p,snap[k]) && KitPackFits(p,snap[k]))
            KitToPack(p,snap[k]);
    /* Pass 2: the spares the pack cannot hold ride a free shoulder; only when
       both are taken does one go to the pack regardless. Snapshot again: pass 1
       moved items and reset the inventory cursor (inc-zzwm). */
    if (!KitSnapshot(p,snap,KIT_ARR_MAX,&sn))
        return;
    for (k=0;k<sn;k++)
        if (KitIsSpareWeapon(p,snap[k]))
            KitSpareWeapon(p,snap[k]);

    /* R5: belt pouches hold only quick-use stacks; quick-use beyond five
       pouches and every non-quick-use item that wandered onto the belt go to
       the pack. Quick-use items stack, so the design fills at most one pouch
       per stack, in belt order. Thrown-only weapons are quick-use too and are
       seated here; a melee weapon already placed in hand/ready is left alone.
       No inventory iteration here: each pouch is read by slot. */
    {
        int16 pouch[5] = { SL_BELT1, SL_BELT2, SL_BELT3, SL_BELT4, SL_BELT5 };
        int16 qi;
        for (qi=0; qi<5; qi++)
        {
            Item *here = p->InSlot(pouch[qi]);
            if (here && !KitQuickUse(here))
                KitToPack(p,here);
        }
        if (!KitSnapshot(p,snap,KIT_ARR_MAX,&sn))
            return;
        for (k=0;k<sn;k++)
        {
            it = snap[k];
            if (KitQuickUse(it))
            {
                bool seated = false;
                for (qi=0; qi<5; qi++)
                    if (p->InSlot(pouch[qi]) == it)
                        seated = true;
                if (seated)
                    continue;
                if (p->InSlot(SL_LSHOULDER)==it || p->InSlot(SL_RSHOULDER)==it ||
                    p->InSlot(SL_WEAPON)==it || p->InSlot(SL_READY)==it)
                    continue;
                for (qi=0; qi<5 && !seated; qi++)
                    if (!p->InSlot(pouch[qi]))
                    {
                        Item *placed = KitToSlot(p,it,pouch[qi]);
                        if (placed)
                            seated = true;
                    }
                if (!seated)
                    KitToPack(p,it);
            }
        }
    }

    /* R4/R5 tidy-up: only a bow, or a spare weapon the pack cannot hold within
       its normal limits, may sit on a shoulder; no non-quick-use item may sit
       on the belt. Anything else there is packed, and a spare weapon that has
       come to fit the pack is moved to it. Slot-keyed, not inventory-iterated. */
    for (i=SL_LSHOULDER; i<=SL_RSHOULDER; i++)
        if (p->InSlot(i) && !p->InSlot(i)->isType(T_BOW))
        {
            Item *s = p->InSlot(i);
            if (KitPackFits(p,s))
                KitToPack(p,s);
            else if (s->Type == T_WEAPON)
                ;   /* legitimately riding a shoulder: the pack cannot hold it */
            else
                KitToPack(p,s);
        }
    for (i=SL_BELT1; i<=SL_BELT5; i++)
        if (p->InSlot(i) && !KitQuickUse(p->InSlot(i)))
            KitToPack(p,p->InSlot(i));
}

bool Player::Create(bool) {
    CensusWindow censusWindow("Create");
    CreationWindow creationWindow;
    CreationSource *src = CreationSourceNow();
    CreationPickList raceList, subraceList, classList, alignList;
    rID xID, endID; int16 i, q, rv; char ch;
    static rID Choices[32]; bool b;

    ClassID[0] = ClassID[1] = ClassID[2] = 0;
    RaceID = 0; BAttr[A_STR] = -1;
    Level[0] = 1; Level[1] = Level[2] = 0;
    memset(excessItems,0,sizeof(excessItems));
    NotifiedLevel = 1;
    XP = 0;

    x = -1; 
    for(i=0;i!=(FEATBITS_LAST/8)+1;i++)
        Feats[i] = 0;
    for(i=0;i!=(MAX_SPELLS/8)+1;i++)
        Spells[i] = 0;
    for(i=0;i!=MAX_SPELLS;i++)
        MMArray[i] = 0;
    // upstream: off-by-one wrote SkillRanks[SK_LAST] (index 49) into
    // SkillRanks[SK_LASTSKILL==49], one past the end (valid indices 0-48).
    // In upstream's tree every other loop bounded by SK_LAST stops at
    // "i!=SK_LAST" with no "+1"; this is the only outlier. For example:
    // https://github.com/rmtew/incursion-roguelike/blob/7469d3eddf1c4347928854a9494eeefb301d358e/src/Debug.cpp#L1653
    // https://github.com/rmtew/incursion-roguelike/blob/7469d3eddf1c4347928854a9494eeefb301d358e/src/Create.cpp#L2622
    // https://github.com/rmtew/incursion-roguelike/blob/7469d3eddf1c4347928854a9494eeefb301d358e/src/Managers.cpp#L1762
    // https://github.com/rmtew/incursion-roguelike/blob/7469d3eddf1c4347928854a9494eeefb301d358e/src/Help.cpp#L82
    // UBSan, Traced, inc-bd2, not sent.
    for(i=0;i!=SK_COUNT;i++)
        SkillRanks[i] = 0;

    MyTerm->SetMode(MO_PLAY);
    {
        /* The yes/no list both questions share. */
        CreationPickList yesNo;
        yesNo.Add("no", 0);
        yesNo.Add("yes", 1);
        /* The option screen is reached only through CK_ALTER_OPTIONS. Declining
           Explore Mode sends the player back to it, which is that decision
           again, without the first question. */
        bool backToOptions = false;
        do {
            SourcedPick(CK_ALTER_OPTIONS, yesNo,
                [&]() {
                    if (!backToOptions && !yn("Alter the character generation options?"))
                        return 0;
                    int8 before[OPT_LAST];
                    memcpy(before, Options, OPT_LAST);
                    MyTerm->SetMode(MO_SPLASH);
                    MyTerm->OptionManager(OPC_CHARGEN);
                    UpdateOptions(true);
                    MyTerm->Clear();
                    MyTerm->SetMode(MO_CREATE);
                    if (memcmp(before, Options, OPT_LAST) != 0)
                        CreationNoteOptions((const int8*)Options, OPT_LAST);
                    return 1;
                });
            backToOptions = false;
            if (isExploreMode(this))
                if (!SourcedPick(CK_EXPLORE_CONTINUE, yesNo,
                        [&]() { return yn("Your options will place the game in Explore Mode. Continue?") ? 1 : 0; }))
                    backToOptions = true;
        } while (backToOptions);
    }

    if (isExploreMode(this))
        ExploreMode = true;

    for(i=0;i!=CA_LAST;i++)
        Abilities[i] = 0;

    MyTerm->SetMode(src->TermMode());
    src->BeginState(this);
    formulaSeed = SourcedRoll(CK_FORMULA_SEED, []() { return (int32)NextSeed(); });

    /* INCURSION_TRIPWIRE_PROBE: tools/check_fixture_tripwires.sh puts one fault
       here at a time. Unset, none of this runs. */
    if (CreationTripwireProbe("yn")) {
        CreationPickList probeYn;
        probeYn.Add("no", 0);
        probeYn.Add("yes", 1);
        SourcedPick(CK_SCRIPT_YN, probeYn,
            [&]() { return yn("Tripwire probe: a prompt nobody stated?") ? 1 : 0; },
            "tripwire probe");
    }
    if (CreationTripwireProbe("rawkey"))
        CreationTripwireRawKeyScreen(MyTerm);
    if (CreationTripwireProbe("random-unstated")) {
        unstatedDraw("tripwire probe: a draw the probe makes on purpose");
        (void)random(2);
    }
    CREATION_TRIPWIRE_PROBE_RANDOM("random-create");

    if (Opt(OPT_ATTR_FIRST)) {
        RollAttributes();
        CalcValues(true);
        MyTerm->ShowTraits(); MyTerm->ShowStatus();
        MyTerm->SetWin(WIN_CREATION);
    }

    switch (Opt(OPT_GENDER)) {
    case 0: {
        CreationPickList sexes;
        sexes.Add("male", 'm');
        sexes.Add("female", 'f');
        do
            ch = (char)SourcedPick(CK_GENDER, sexes,
                [&]() { return (int32)MyTerm->ChoicePrompt("Is this character male or female?", "mf"); });
        while(ch == -1);
        if (ch == 'f')
            StateFlags |= MS_FEMALE;
        else
            StateFlags &= ~MS_FEMALE;
        } break;
    case 1:
        StateFlags |= MS_FEMALE;
        break;
    case 2:
        StateFlags &= ~MS_FEMALE;
        break;
    case 3: { // random, please!
        CreationPickList sexes;
        sexes.Add("male", 'm');
        sexes.Add("female", 'f');
        if (SourcedPick(CK_GENDER, sexes,
                [&]() { return random(100) < 50 ? (int32)'f' : (int32)'m'; }) == 'f')
            StateFlags |= MS_FEMALE;
        else 
            StateFlags &= ~MS_FEMALE;
        } break;
    }

RepeatRace:
    MyTerm->Clear();
    MyTerm->ShowTraits(); MyTerm->ShowStatus();
    MyTerm->SetWin(WIN_CREATION);

    i = 0;
    raceList.Clear();
    for (q=0;q!=MAX_MODULES;q++)
        if (theGame->Modules[q]) {
            xID = xID=theGame->Modules[q]->RaceID(0);
            endID = xID + theGame->Modules[q]->szRac;
            for(;xID!=endID;xID++) {            
                /* This seems strange, but it needs to be here for the drow gender thing. */        
                rv = TRACE(xID)->PEvent(EV_PREREQ,this,this,xID);
                if (rv == ABORT)
                    continue;            
                if (rv != DONE)
                    if (TRACE(xID)->BaseRace)
                        continue;      
                Choices[i] = xID;
                MyTerm->LOption(NAME(xID),i,DESC(xID) ? 
                    DESC(xID) : "Description not found.");
                raceList.Add(NAME(xID), i);
                i++;
            }
        }
    if (!i)
        Fatal("No core races to choose from among the loaded resources!");
    i = (int16)SourcedPick(CK_RACE, raceList, [&]() { return (int32)MyTerm->LMenu(MENU_3COLS | MENU_DESC | MENU_ESC,
        "<15>  Your race grants you a number of special abilities in the game, "
        "including modifiers to your Attributes, additional skills and "
        "often potent supernatural powers. Newer players are recommended "
        "to take a hardy race that increases physical toughness as these "
        "require the least understanding of game nuances to play effectively "
        "and tend to increase character survivability. Orcs are a good choice, "
        "as are dwarves and lizardfolk. Elves make good archers. Small races "
        "have a unique set of challenges that may be difficult for a new "
        "player, but halflings start with items allowing safe rest, which "
        "can be valuable to a new player learning about the game. You can "
        "scroll through the descriptions of races using [PGUP] and [PGDN].",
        WIN_CREATION,"help::chargen,R"); });
    if (i == -1 && src->CanBackUp()) {
        if (AbandonCreation())
            return false;
        src->PopResponse(this);
        goto RepeatRace;
    }
    RaceID = Choices[i];
    if (!TRACE(RaceID)->mID) {
        MyTerm->Message("That race isn't implemented yet. Please choose another.");
        goto RepeatRace;
    }
    if (!Opt(OPT_SUBRACES))
        goto SkipSubraces;

RepeatSubrace:
    i = 0;
    Choices[i++] = RaceID;
    MyTerm->LOptionClear();
    MyTerm->LOption(Format("%s (Standard)",NAME(RaceID)), 0,
        DESC(RaceID) ? DESC(RaceID) : "Description Not Found.");
    subraceList.Clear();
    subraceList.Add(NAME(RaceID), 0);
    for (q=0;q!=MAX_MODULES;q++)
        if (theGame->Modules[q]) {
            xID = xID=theGame->Modules[q]->RaceID(0);
            endID = xID + theGame->Modules[q]->szRac;
            for(;xID!=endID;xID++) {
                if (TRACE(xID)->BaseRace != RaceID)
                    continue;              
                /* This seems strange, but it needs to be here for the
                drow gender thing. */        
                rv = TRACE(xID)->PEvent(EV_PREREQ,this,this,xID);
                if (rv == ABORT)
                    continue;            
                Choices[i] = xID;
                MyTerm->LOption(NAME(xID),i,DESC(xID) ? 
                    DESC(xID) : "Description not found.");
                subraceList.Add(NAME(xID), i);
                i++;
            }
        }
    if (i == 1) {
        MyTerm->LOptionClear();
        goto SkipSubraces;
    }
    i = (int16)SourcedPick(CK_SUBRACE, subraceList, [&]() { return (int32)MyTerm->LMenu(MENU_2COLS | MENU_DESC | MENU_ESC,
        "<15>__Subraces provide additional permutations of the existing "
        "set of races, opening new challenges and play styles for advanced "
        "players. The race you have chosen has one or more available subraces "
        "as shown in the list below. Unless otherwise noted, a subrace shares "
        "all traits with its base race. You can scroll through the descriptions "
        "of races using [PGUP] and [PGDN].", WIN_CREATION,"help::chargen,R"); });
    if (i == -1 && src->CanBackUp()) {
        if (AbandonCreation())
            return false;
        src->PopResponse(this);
        goto RepeatSubrace;
    }
    RaceID = Choices[i];


SkipSubraces:
    mID  = TRACE(RaceID)->mID;
    tmID = TRACE(RaceID)->mID;
    GainStatiFromBody(mID);
    resChance = (int16)TRACE(RaceID)->GetConst(RES_SURVIVAL_CHANCE);
    if (!resChance)
        resChance = 100;

    if (StateFlags & MS_FEMALE)
        Named = PickName(theGame->GetText(RaceID,TRACE(RaceID)->FNames),CK_NAME);
    else
        Named = PickName(theGame->GetText(RaceID,TRACE(RaceID)->MNames),CK_NAME);

    if (TRACE(RaceID)->SNames)
        Named += SC(" ") + PickName(theGame->GetText(RaceID,TRACE(RaceID)->SNames),CK_SURNAME);

    for(i=0;i!=12;i++)
        if (TRACE(RaceID)->Skills[i] == SK_ANY) {
            b = HasFeat(FT_NATURAL_APTITUDE);
            GainFeat(FT_NATURAL_APTITUDE);
            if (!b)
                Feats[FT_NATURAL_APTITUDE/8] &= ~(1 << (FT_NATURAL_APTITUDE%8));
        }

    CalcValues(true);

    MyTerm->ShowTraits(); MyTerm->ShowStatus();
    MyTerm->SetWin(WIN_CREATION);

RepeatClass:
    i = 0;
    classList.Clear();
    for (q=0;q!=MAX_MODULES;q++)
        if (theGame->Modules[q]) {
            xID = xID=theGame->Modules[q]->ClassID(0);
            endID = xID + theGame->Modules[q]->szCla;
            for(;xID!=endID;xID++)
            {
                if (TCLASS(xID)->HasFlag(CF_PRESTIGE))
                    continue;
                if (TCLASS(xID)->HasFlag(CF_PSEUDO))
                    continue;
                Choices[i] = xID;
                MyTerm->LOption(NAME(xID),i,DESC(xID) ? 
                    DESC(xID) : "Description not found.");
                classList.Add(NAME(xID), i);
                i++;
            }
        }
    if (!i)
        Fatal("No classes to choose from among the loaded resources!");
    i = (int16)SourcedPick(CK_CLASS, classList, [&]() { return (int32)MyTerm->LMenu(MENU_3COLS | MENU_DESC | MENU_ESC,
        "<15>  Your class describes the fundamental abilities your character "
        "possesses, and will determine your overall strategy in the game. "
        "Incursion characters can become multi-classed later in the game, "
        "investing earned levels in up to three different classes in total. "
        "The easiest class for a completely new player is probably ranger. "
        "Mages and heavy-armour wearers can be more difficult to keep alive. "
        "For players who understand the skill system, magic system and "
        "religion system, rogue and priest are probably the easiest classes "
        "to win the game with. Human Warriors are useful for experimenting with the "
        "feat system, and any flavour of Rogue likewise for the skill system. "
        "Once a player understands the skill system, it is commonly believed "
        "that Rogue is the easiest class to complete the game with. "
        "In Incursion, every race/class combination is intended "
        "to be viable, though some may be less optimal. You can scroll the "
        "class descriptions using [PGUP] and [PGDN].", 
        WIN_CREATION, "help::chargen,C"); });
    if (i == -1 && src->CanBackUp()) {
        if (AbandonCreation())
            return false;
        src->PopResponse(this);
        goto RepeatClass;
    }
    ClassID[0] = Choices[i];
    if (!TCLASS(ClassID[0])->HitDie)
    {
        MyTerm->Message("That class isn't implemented yet. Please choose another.");
        goto RepeatClass;
    }
    if (TCLASS(ClassID[0])->PEvent(EV_ISTARGET,this,ClassID[0]) == ABORT) {
        MyTerm->Message("You do not meet the requirements for that class.");
        goto RepeatClass;
    } 
    CalcValues(true);
    MyTerm->ShowTraits(); MyTerm->ShowStatus();
    MyTerm->SetWin(WIN_CREATION);

    GodID = 0;

    if (TCLASS(ClassID[0])->HasFlag(CF_RELIGIOUS))
        if (!ChooseGod(true))
            return false;

    if (!Opt(OPT_ATTR_FIRST)) { 
        RollAttributes();
        CalcValues(true);
        MyTerm->ShowTraits(); MyTerm->ShowStatus();
        MyTerm->SetWin(WIN_CREATION);
    }

    {
        PerkSet retained;
        if (CreationAnswerPerks(retained))
            GrantPerks(retained,this);
    }

    Level[0] = 0;

RepeatAlignment:
    alignList.Clear();
    for (i=0;i<9;i++) {
        if (TCLASS(ClassID[0])->HasFlag(CF_LAWFUL) &&
            !(AlignmentInfo[i].align & AL_LAWFUL)) 
            continue;
        if (TCLASS(ClassID[0])->HasFlag(CF_CHAOTIC) &&
            !(AlignmentInfo[i].align & AL_CHAOTIC)) 
            continue;
        if (TCLASS(ClassID[0])->HasFlag(CF_EVIL) &&
            !(AlignmentInfo[i].align & AL_EVIL)) 
            continue;
        if (TCLASS(ClassID[0])->HasFlag(CF_GOOD) &&
            !(AlignmentInfo[i].align & AL_GOOD)) 
            continue;

        if (TCLASS(ClassID[0])->HasFlag(CF_NONLAWFUL) &&
            (AlignmentInfo[i].align & AL_LAWFUL)) 
            continue;
        if (TCLASS(ClassID[0])->HasFlag(CF_NONCHAOTIC) &&
            (AlignmentInfo[i].align & AL_CHAOTIC)) 
            continue;
        if (TCLASS(ClassID[0])->HasFlag(CF_NONEVIL) &&
            (AlignmentInfo[i].align & AL_EVIL)) 
            continue;
        if (TCLASS(ClassID[0])->HasFlag(CF_NONGOOD) &&
            (AlignmentInfo[i].align & AL_GOOD)) 
            continue;

        if (GodID && TGOD(GodID)->HasFlag(GF_LAWFUL) &&
            !(AlignmentInfo[i].align & AL_LAWFUL)) 
            continue;
        if (GodID && TGOD(GodID)->HasFlag(GF_CHAOTIC) &&
            !(AlignmentInfo[i].align & AL_CHAOTIC)) 
            continue;
        if (GodID && TGOD(GodID)->HasFlag(GF_EVIL) &&
            !(AlignmentInfo[i].align & AL_EVIL)) 
            continue;
        if (GodID && TGOD(GodID)->HasFlag(GF_GOOD) &&
            !(AlignmentInfo[i].align & AL_GOOD)) 
            continue;      

        if (GodID && TGOD(GodID)->HasFlag(GF_NO_LAWFUL) &&
            (AlignmentInfo[i].align & AL_LAWFUL)) 
            continue;
        if (GodID && TGOD(GodID)->HasFlag(GF_NO_CHAOTIC) &&
            (AlignmentInfo[i].align & AL_CHAOTIC)) 
            continue;
        if (GodID && TGOD(GodID)->HasFlag(GF_NO_EVIL) &&
            (AlignmentInfo[i].align & AL_EVIL)) 
            continue;
        if (GodID && TGOD(GodID)->HasFlag(GF_NO_GOOD) &&
            (AlignmentInfo[i].align & AL_GOOD)) 
            continue;            

        MyTerm->LOption(AlignmentInfo[i].name,i,AlignmentInfo[i].desc);
        alignList.Add(AlignmentInfo[i].name, i);
    } 

    i = (int16)SourcedPick(CK_ALIGNMENT, alignList, [&]() { return (int32)MyTerm->LMenu(MENU_3COLS|MENU_DESC|MENU_ESC,"__Alignment determines a character's "
        "moral and ethical outlook on the world. In the game, many different "
        "actions influence alignment, and alignment in turn impacts how gods "
        "react to your character, the prerequisites or certain classes, feats "
        "and divine spells and the attitude other characters take to you. Unless "
        "you have a high Bluff skill rating, your aligned actions are assumed "
        "to have generated a reputation for you, and NPCs will react accordingly."
        "Good, lawful and to a lesser extent chaotic alignments essentially "
        "operate as conducts in Incursion -- you must be very careful what actions "
        "you take, and you receive bonuses or holding to this code. As such, "
        "new players might find it best to play True Neutral or Neutral Evil "
        "characters until they have a firm grasp on what things good and lawful "
        "characters are proscribed from doing. Press '?' to view the manual "
        "section on alignments for more information.",
        WIN_CREATION,"help::adventuring,AC"); });
    if (i == -1 && src->CanBackUp()) {
        if (AbandonCreation())
            return false;
        src->PopResponse(this);
        goto RepeatAlignment;
    }
    GainPermStati(ALIGNMENT,this,SS_PERM,AlignmentInfo[i].align);
    if (AlignmentInfo[i].align & AL_LAWFUL)
        alignLC = -50;
    if (AlignmentInfo[i].align & AL_CHAOTIC)
        alignLC = 50;
    if (AlignmentInfo[i].align & AL_GOOD)
        alignGE = -50;
    if (AlignmentInfo[i].align & AL_EVIL)
        alignGE = 50;
    desiredAlign = AlignmentInfo[i].align;

    AdvanceLevel();

    CalcValues(true);
    MyTerm->ShowTraits(); MyTerm->ShowStatus();
    MyTerm->SetWin(WIN_CREATION);

    {
        /* The skill screen is one decision: the ranks it keeps. A source that
           holds them replaces the whole screen (its confirm and abort prompts
           included) and commits them through the same function. */
        int32 ranks[SK_LASTSKILL];
        CreationRange rankCap[SK_LASTSKILL];
        bool screenRan = false;
        /* The rank cap the skill screen enforces (Managers.cpp, MaxRanks). */
        for (int16 i = 0; i != SK_LASTSKILL; i++)
            rankCap[i] = CreationRange(0, MaxRanks(i));
        SourcedRoll(CK_SKILL_RANKS, ranks, SK_LASTSKILL, SkillSubName,
            [&]() {
                MyTerm->SkillManager(true);
                screenRan = true;
                for (int16 i = 0; i != SK_LASTSKILL; i++)
                    ranks[i] = SkillRanks[i];
            }, rankCap);
        if (!screenRan) {
            int8 kept[SK_LASTSKILL], none[6] = { 0, 0, 0, 0, 0, 0 };
            for (int16 i = 0; i != SK_LASTSKILL; i++)
                kept[i] = (int8)ranks[i];
            CalcSP();
            CommitSkillRanks(kept, none);
        }
    }

    mHP = cHP = 0;
    mMana = uMana = 0;
    CalcValues(true);
    MyTerm->ShowTraits(); MyTerm->ShowStatus();
    MyTerm->SetWin(WIN_CREATION);

    GainTempStati(HUNGER,NULL,SATIATED-10,SS_MISC);

    if (GodID)
        RES(GodID)->PEvent((PRE(EV_BIRTH)),this,ClassID[0]);
    TRACE(RaceID)->PEvent(PRE(EV_BIRTH),this,RaceID);
    TCLASS(ClassID[0])->PEvent(PRE(EV_BIRTH),this,ClassID[0]);
    RES(FIND("Universal Gear"))->PEvent(PRE(EV_BIRTH),this,FIND("Universal Gear"));


    TRACE(RaceID)->GrantGear(this,RaceID);
    TCLASS(ClassID[0])->GrantGear(this,ClassID[0]);

    if (FIND("Universal Gear"))
        RES(FIND("Universal Gear"))->GrantGear(this,FIND("Universal Gear"));



    /* ww: if you have weapon focus in a weapon or skill with an exotic
    * weapon, you get one to start the game -- so a rogue might start with
    * a sap, for example */
    StatiIterNature(this,WEP_SKILL)
        TItem * wep = TITEM(S->eID);
        if ((S->Val >= WS_FOCUSED || wep->Group & WG_EXOTIC) && !wep->HasFlag(IT_NOGEN)) {
            Item * item;

            /* An orc might not be strong enough to use the shotput. */
            if (WepSkill(S->eID) == WS_NOT_PROF &&
                S->Source == SS_RACE)
                goto SkipThisFocus;

            for (item=FirstInv();item;item=NextInv())
                if (item->iID == S->eID)
                    goto SkipThisFocus;

            item = Item::Create(S->eID);
            item->MakeKnown(-1);
            /* ww: halflings focus with the 'rock' which counts as a missile.
            * But having just one rock isn't that exciting. */
            if (item->isType(T_MISSILE))
                item->SetQuantity(SourcedRoll(CK_MISSILE_QUANTITY,
                    []() { return (int32)(80 + random(20)); }, NULL, CreationRange(80, 99)));
            else if (item->isGroup(WG_THROWN))
                item->SetQuantity(SourcedRoll(CK_THROWN_QUANTITY,
                    []() { return (int32)(4 + random(4)); }, NULL, CreationRange(4, 7)));
            GainItem(item,true);
SkipThisFocus:;
        }
    StatiIterEnd(this)

    /* ww: give ammo for any bow you might have! */
    Item *bows[6], *bow; int16 c = 0;
    for (bow = FirstInv(); bow != NULL; bow = NextInv()) {
        if (!(bow->isType(T_BOW))) continue; 
        bows[c++] = bow;
        if (c == 6)
            break;
    }
    for (i=0;i!=c;i++) {
        bow = bows[i];

        /* find the first ammo it can fire */
        int ammoID = TITEM(bow->iID)->FirstRes(AN_FIRES);
        if (ammoID <= 0) continue;

        Item * ammo = Item::Create(ammoID);
        /* 2d10 or whatnot is a bad idea here: no one would go into the
        * dungeon with one bow and only 3 arrows ...
        * FJM: the problem here is that rogues start with poisoned arrows,
        * and 180 arrows equals out to a lifetime supply of poison! Bad for
        * balance. Fourty arrows seems roughly like a sensible "full quiver"
        * anyway. */
        ammo->SetQuantity(SourcedRoll(CK_AMMO_QUANTITY,
            []() { return (int32)(30 + random(11)); }, NULL, CreationRange(30, 40)));
        ammo->MakeKnown(-1);
        GainItem(ammo,true);
    }

    if (HasFeat(FT_CAPTIVATING))
    {
        Item *gold = Item::Create(FIND("gold piece"));
        gold->SetQuantity(250);
        GainItem(gold,true);
    }

#if 0
    for (q=0;q!=MAX_MODULES;q++)
        if (theGame->Modules[q]) {
            xID = theGame->Modules[q]->ItemID(0);
            endID = xID + theGame->Modules[q]->szItm;
            for(;xID!=endID;xID++) {
                if(RES(xID)->Type == T_TITEM && TITEM(xID)->IType == T_SHIELD &&
                    TITEM(xID)->Size <= Attr[A_SIZ] && 
                    WepSkill(xID) != WS_NOT_PROF && TITEM(xID)->Cost <= 500*100) { 
                        Armour * a = (Armour *)Item::Create(xID); 
                        a->MakeKnown(-1);
                        GainItem(a,true);
                        goto DoneShield; 
                }
            }
        }
#endif

//DoneShield:
    if (GodID)
        RES(GodID)->PEvent((EV_BIRTH),this,ClassID[0]);
    TRACE(RaceID)->PEvent(EV_BIRTH,this,RaceID);
    TCLASS(ClassID[0])->PEvent(EV_BIRTH,this,ClassID[0]);
    RES(FIND("Universal Gear"))->PEvent(EV_BIRTH,this,FIND("Universal Gear"));

    TextVal SkillKits[] = {
        { SK_HEAL,        "healing kit" },
        { SK_DISGUISE,    "disguise kit" },
        { SK_ALCHEMY,     "alchemy set" },
        { SK_MINING,      "pickaxe" },
        { SK_CRAFT,       "craftsman's tools" },
        { SK_HANDLE_DEV,  "mechanical tools" },
        //{ SK_CLIMB,       "climbing rig" },
        //{ SK_LOCKPICKING, "lockpicks" },
        { 0, NULL } };
    for (i=0;SkillKits[i].Val;i++)
        if (SkillRanks[SkillIndex(SkillKits[i].Val)]) {
            Item * it = Item::Create(FIND(SkillKits[i].Text));
            GainItem(it,true);
        }

    GrantBeginnerKit(this);

    /* ww: if you start the game with a healing potion, you can recognize
    * healing potions. */
    for (Item *inv = FirstInv(); inv != NULL; inv = NextInv()) {
        inv->MakeKnown(-1);
        if (GodID)
            RES(GodID)->PEvent(EV_STARTING_ITEM,this,inv,ClassID[0]);
        TRACE(RaceID)->PEvent(EV_STARTING_ITEM,this,inv,RaceID);
        TCLASS(ClassID[0])->PEvent(EV_STARTING_ITEM,this,inv,ClassID[0]);
        /*
        if (GodID && inv->isType(T_SHIELD) && !inv->eID) {
        char buf[1024];
        sprintf(buf,"%s;symbol",NAME(GodID));
        rID eID = FIND(buf);
        ASSERT(eID);
        inv->eID = eID; 
        }
        */ 
    }

    // ww: currently the personality types, while cute and reminding one of
    // the Enneagram, don't serve a purpose. Let's replace this with an
    // alignment choice, which does matter (monsters have unholy weapons,
    // there are magic circles vs evil, etc.). 
    /* No MENU_ESC here, unlike the menus above. This is the last question in
       creation, so the character it would throw away is already finished --
       gear, skills and spells granted. Personality is also the one answer
       that changes nothing: src/Sheet.cpp:25 prints it on the sheet banner
       and no other code reads it. inc-gd3c. */
    CreationPickList personalities;
    for(i=0;PersonalityNames[i];i++) {
        MyTerm->LOption(PersonalityNames[i],i);
        personalities.Add(PersonalityNames[i], i);
    }
    Personality = SourcedPick(CK_PERSONALITY, personalities, [&]() { return (int32)MyTerm->LMenu(MENU_2COLS,
        "<15>__Your personality archetype has little direct influence on "
        "gameplay and is largely a 'colour' choice. In later releases, it "
        "will strongly colour how NPCs relate to you, as well as affecting "
        "psionic combat, the Greater Soulblade feat and follower loyalty.",
        WIN_CREATION,"help::chargen,P"); });

    /* ww: unlikely, but it could happen ... */
    if (isMType(MA_DEMON) || isMType(MA_LYCANTHROPE) || isMType(MA_DEVIL) || isMType(MA_UNDEAD))
        for(Item *it=FirstInv();it;it=NextInv()) {
            if (it->Material() == MAT_SILVER)
                it->RemoveQuality(IQ_SILVER);
            if (it->Material() == MAT_SILVER)
                it->Remove(true);
            if (it->isBlessed())
                it->IFlags &= ~IF_BLESSED; 
        } 

    if (onPlane() != PHASE_MATERIAL)
        for(Item *it=FirstInv();it;it=NextInv())
            it->GainPermStati(PHASED,NULL,SS_MISC,onPlane());

    /* The old rule wielded getPrimaryMelee unless it was a dagger, which left
       daggers out of hand and let the first weapon in inventory hold the slot.
       ArrangeStartingKit now implements the settled design (inc-zzwm rules
       1-3); a dagger may win and be wielded. */
    /* upstream: the original data gives a shield-feat Paladin or Warrior a kit
       shield and a Universal Gear shield, so the character started with two;
       upstream because it is plain resource data and misbehaves identically on
       Win32; Observed; tracking inc-6fii; not sent. */
    /* INCURSION_KIT_GRANT=<item name>: test hook. Adds that item to the
       starting kit as a perk item is added, before the kit is arranged. An
       unresolved name logs an Error and adds nothing. inc-b4l3g.20. */
    if (const char *grant = getenv("INCURSION_KIT_GRANT")) {
        rID gID = FIND(grant);
        if (gID)
            GainItem(Item::Create(gID), true);
        else
            Error("INCURSION_KIT_GRANT: no item named \"%s\"", grant);
    }
    DedupeStartingKit(this);
    ArrangeStartingKit(this);

    while (SpellSlots[0] + BonusSlots[0] > SpellsLearned[0] && LearnSpell(true))
        ;

    CalcValues();
    SetImage();
    // ww: mages start with extra mana items, so fix up the total
    cHP = mHP + KAttr[A_THP]; 
    LastRest = theGame->GetTurn();
    KitProbe(this);
    PerkCurseProbe(this);
    PerkQualityProbe(this);

    /* Hist.Create(this,MyTerm); */
    MyTerm->SetMode(MO_PLAY);

    /* NextSeed is a tick counter: it ticks whether or not a stored seed
       answers (spec A9). The decision is the seed the character keeps. */
    {
        int32 tick = (int32)NextSeed();
        storeSeed = SourcedRoll(CK_STORE_SEED, [&]() { return tick; });
    }
    {
        /* The name is the value after the race and class scripts have run
           (a Monk's birth script sets it), so it is its own decision. */
        CreationPickList mine;
        int32 v; std::string text; bool inList;
        mine.Add((const char*)Named, 0);
        if (CreationAnswerPick(CK_CHARACTER_NAME, NULL, mine, v, text, inList))
            Named = text.c_str();
        else
            CreationNotePick(CK_CHARACTER_NAME, NULL, (const char*)Named);
    }
    WizardMode = SourcedRoll(CK_WIZARD_MODE, [&]() { return (int32)WizardMode; }) != 0;
    ExploreMode = SourcedRoll(CK_EXPLORE_MODE, [&]() { return (int32)ExploreMode; }) != 0;
    rerolledPerks = SourcedRoll(CK_REROLLED_PERKS, [&]() { return (int32)rerolledPerks; }) != 0;
    rerollCount = SourcedRoll(CK_REROLLS, [&]() { return (int32)rerollCount; });
    statMethod = (int16)SourcedRoll(CK_STAT_METHOD, [&]() { return (int32)statMethod; });
    {
        int16 slot = -2;
        src->Finish(this, &slot);
        if (slot != -2)
            GallerySlot = slot;
    }
    /* inc-4999: a fresh character can be probed without a save. */
    SpellFlagProbe(false);
    creationWindow.done = true;
    return true;
}

static void NamePerk(Perk& p, String& str);

bool Player::Reincarnate()
{
    String desc, ps; int16 sz,i, j;
    ReincarnationInfo *ri;
    bool found;
    MyTerm->ChangeDirectory(
        MyTerm->SaveSubDir());
    if (!MyTerm->Exists("gallery.dat"))
    {
        IPrint("You need to turn the Use Reincarnation Gallery option on "
            "and then play one or more characters before you can "
            "reincarnate a character.");  
        return false;
    }
    MyTerm->OpenRead("gallery.dat");
    MyTerm->Seek(0,SEEK_END);
    sz = (int16)(MyTerm->Tell() / sizeof(ReincarnationInfo));
    MyTerm->Seek(0,SEEK_SET);
    ri = new ReincarnationInfo[sz];
    MyTerm->FRead(ri,sz * sizeof(ReincarnationInfo));
    MyTerm->Close();

    found = false;
    for (i=0;i!=sz;i++)
    {
        if (ri[i].Disabled)
            continue;
        found = true;
        desc = Format("%c%s -- %s %s%c\n",-YELLOW,ri[i].Name,
            NAME(ri[i].RaceID), NAME(ri[i].ClassID), -GREY);
        if (ri[i].Active)
            desc += "[ In Play ]\n";
        else {
            desc += "Last Played: ";
            desc += ctime(&ri[i].Touched);
        }
        for (j=0;j!=7;j++)
            desc += Format("%s %c%d%c%s ",
            AttrTitle[j],
            ri[i].Attr[j] >= 16 ? -EMERALD : -GREY,
            ri[i].Attr[j],-GREY,
            j == 6 ? ".\n" : ",");
        for (j=0;j!=3;j++)
            if (ri[i].Perks.elt[j].type != PERK_NONE)
            {
                NamePerk(ri[i].Perks.elt[j],ps);
                desc += ps;
                desc += "\n";
            }
            desc += "Created: ";
            desc += ctime(&ri[i].Created);
            desc += Format("Reincarnated %d times to date.", ri[i].Count);

            MyTerm->LOption(ri[i].Name,i,desc);
    }

    if (!found) {
        IPrint("All of the characters in your gallery are either "
            "currently being played, or have advanced beyond the level "
            "suitable for reincarnation and then died. You'll have to "
            "make a new character from scratch, or load a saved game.");
        delete[] ri;
        return false;  
    }
    i = (int16)MyTerm->LMenu(MENU_DESC|MENU_ESC|MENU_BORDER|MENU_WIDE|MENU_2COLS,"Choose a character:",WIN_MENUBOX);

    if (i == -1)
    {
        delete[] ri;
        return false;
    }

    /*
    if (ri[i].Active)
    {
    IPrint("You're already playing one incarnation of that character.");
    return false;
    }
    */


    memcpy(&RInf,&ri[i],sizeof(ReincarnationInfo));


    ri[i].Count++;
    if (ri[i].Count >= 9)
        ri[i].Disabled = true;

    ri[i].Active = true;
    time(&ri[i].Touched);
    MyTerm->OpenWrite("gallery.dat");
    MyTerm->FWrite(ri,sz * sizeof(ReincarnationInfo));
    MyTerm->Close();


    delete[] ri;


    GallerySlot = i;
    {
        /* The gallery entry answers what it holds; every other decision is
           made as in normal play (spec A6). */
        CreationSource *playing = SetCreationSource(&CreationReplaySource());
        Create(true);
        SetCreationSource(playing);
    }

    Named += " ";
    Named += RomanNumerals[min(10,RInf.Count+2)];


    return true;

}  

void Player::TouchGallery(bool active)
{
    ReincarnationInfo *ri; int16 sz;

    if (GallerySlot < 0)
        return;
    MyTerm->ChangeDirectory(
        MyTerm->SaveSubDir());
    if (!MyTerm->Exists("gallery.dat"))
        return;

    MyTerm->OpenRead("gallery.dat");
    MyTerm->Seek(0,SEEK_END);
    sz = (int16)(MyTerm->Tell() / sizeof(ReincarnationInfo));
    MyTerm->Seek(0,SEEK_SET);
    /* upstream: the two writes below index an array sized from gallery.dat
       with GallerySlot, which is restored from the SAVE file and was checked
       only for being negative. A save whose GallerySlot is past the gallery's
       length -- a corrupt file, a hand-edited one, or a gallery.dat the
       player replaced with a shorter one -- writes past the end of this heap
       allocation. Nothing here depends on the platform, the compiler or the
       typedefs: a Win32 build with the original types writes out of bounds
       from the same line, so the defect is upstream's and not this port's.
       Evidence: Traced -- read out of the code while auditing every
       file-fed index for the v1 save schema; never seen to fire.
       Tracking: inc-3c6x. Not sent. */
    if (GallerySlot >= sz)
      {
        MyTerm->Close();
        return;
      }
    ri = new ReincarnationInfo[sz];
    MyTerm->FRead(ri,sz * sizeof(ReincarnationInfo));
    MyTerm->Close();

    ri[GallerySlot].Active = active;
    time(&ri[GallerySlot].Touched);

    MyTerm->OpenWrite("gallery.dat");
    MyTerm->FWrite(ri,sz * sizeof(ReincarnationInfo));
    MyTerm->Close();    

}

void Player::DisableReincarnation()
{
    int16 sz; ReincarnationInfo *ri;

    /* Char not in gallery */
    if (GallerySlot == -1)
        return;

    MyTerm->ChangeDirectory(
        MyTerm->SaveSubDir());
    if (!MyTerm->Exists("gallery.dat"))
        return;
    MyTerm->OpenRead("gallery.dat");
    MyTerm->Seek(0,SEEK_END);
    sz = (int16)(MyTerm->Tell() / sizeof(ReincarnationInfo));
    MyTerm->Seek(0,SEEK_SET);
    /* The same defect and the same fix as TouchGallery above; the base-code
       note is on that site (inc-3c6x). The ASSERT below was the only upper
       guard this site had, and it was off by one -- sz == GallerySlot passes
       it and indexes one past the end -- and an ASSERT is DEBUG-only anyway,
       so a shipping build had no guard at all. */
    if (GallerySlot >= sz)
      {
        MyTerm->Close();
        return;
      }
    ri = new ReincarnationInfo[sz];
    MyTerm->FRead(ri,sz * sizeof(ReincarnationInfo));
    MyTerm->Close();

    ASSERT(sz > GallerySlot);
    ri[GallerySlot].Disabled = true;

    MyTerm->OpenWrite("gallery.dat");
    MyTerm->FWrite(ri,sz * sizeof(ReincarnationInfo));
    MyTerm->Close();    

    delete[] ri;

}

int16 AttrDice(int16 dice) {
    static int16 roll[12], best[3], i;
    for(i = 0; i != dice; i++)
        roll[i] = random(6) + 1;

    best[0] = 0;
    best[1] = 1;
    best[2] = 2;

    for (i=0;i!=dice;i++) {
        if (roll[i] > roll[best[0]] && i != best[1] && i != best[2])
            best[0] = i;
        if (roll[i] > roll[best[1]] && i != best[0] && i != best[2])
            best[1] = i;
        if (roll[i] > roll[best[2]] && i != best[0] && i != best[1])
            best[2] = i;
    }

    return roll[best[0]] + roll[best[1]] + roll[best[2]];
}

static char * DesiredPerk = NULL;

static void NamePerk(Perk& p, String& str) {
    String s2; Item *it;
    switch (p.type) {
    case PERK_ITEM: {
        unstatedDraw("a perk item made only to read its name, then deleted");
        it = Item::Create(p.p.i.iID);
        it->MakeMagical(p.p.i.eID,p.p.i.Plus);
        it->IFlags &= (~IF_CURSED);
        for (int16 q=0;q!=7;q++)
            if (p.p.i.q[q])
                it->AddQuality((int8)p.p.i.q[q]);
        if (p.p.i.Bane)
            it->SetBane(p.p.i.Bane); 
        if (it->isType(T_MISSILE))
            it->SetQuantity(30);
        s2 = it->Name(NA_MECH|NA_IDENT|NA_MONO|NA_NO_TERSE);
        delete it;
        s2.Replace("uncursed ","");
        str = Format("Starting Item: %s", (const char*) s2);
        return;
        }
    case PERK_FEAT: 
        str = Format("   Bonus Feat: %s",FeatName(p.p.feat)); 
        return; 
    case PERK_ABILITY: 
        if (p.p.ability.ca_ability == CA_FAV_ENEMY)
            str = Format("Favoured Enemy: %s",(const char*)Pluralize(Capitalize(
            Lookup(MTypeNames,p.p.ability.ability_value & 0xffff))));
        else {
            str = Format("Extra Ability: %s",Lookup(ClassAbilities,
                p.p.ability.ca_ability)); 
            if (p.p.ability.ca_ability == CA_SMITE) {
                str += " "; str += Pluralize(Capitalize(Lookup(MTypeNames,
                    p.p.ability.ability_value)));
            }
            else if (p.p.ability.ability_value > 1)
                str += Format(" %+d",p.p.ability.ability_value);
        }
        return; 
    case PERK_SPELL:   
        str = Format(" Innate Spell: %s", NAME(p.p.spell)); 
        return; 
    case PERK_TALENT:   
        str = Format("  Wild Talent: %s", NAME(p.p.spell)); 
        return; 
    case PERK_RESIST: 
        if (p.p.resist < 0)
            str = Format("   Save Bonus: +4 vs. %s", (const char*)
            Capitalize(Lookup(SaveBonusNames, -p.p.resist))); 
        else
            str = Format("   Resistance: %s +10", Lookup(DTypeNames, p.p.resist)); 
        return; 
    case PERK_IMMUNE: 
        str = Format("     Immunity: %s", Lookup(DTypeNames, p.p.immune)); 
        return; 

    case PERK_NONE: str = "None?"; return; 
    } 
}

int16 MaxItemPlus(int16 maxlev, rID eID);

void CreatePerk(PerkSet& Perks, int i, PerkType type, Player *p)
{
    int redo = 0, others;

    Perks.elt[I(i,3)].type = type; 

    switch (type) {

    case PERK_IMMUNE: 
        do { 
            redo = 0; 
            int possibleImmune[7] = { 
                AD_TOXI, // "Poison" },
                AD_DISE, // "Disease" },
                AD_PLYS,
                AD_STUK,
                AD_CONF,
                AD_SLEE,
                AD_FEAR, // "Fear" },
            } ; 
            Perks.elt[I(i,3)].p.resist = possibleImmune[random(7)]; 
            for (others = 0; others < i; others++) 
                if (Perks.elt[I(others,3)].type == PERK_IMMUNE &&
                    Perks.elt[I(others,3)].p.immune == Perks.elt[I(i,3)].p.immune)
                    redo = 1;
        } while (redo); 
        break; 

    case PERK_RESIST: 
        do { 
            redo = 0; 
            int possibleResists[] = { 
                AD_FIRE, // "Fire" },
                AD_COLD, // "Cold" },
                AD_ACID, // "Acid" },
                AD_ELEC, // "Lightning" },
                AD_NECR, // "Life Drain" },
                AD_MAGC, // "Pure Magic" },
                AD_SONI, // "Sonic Damage" },
                AD_SUNL, // "Light Damage" },
                AD_DREX, // "Experience Drain" },
                /* fjm: Add bonuses to saving throws along with
                elemental resistances. Wes had AD_FEAR here,
                which doesn't work as an elemental resistance
                because there's no damage number. */
#ifndef WEIMER
                -SN_DISEASE, // Save vs. Disease
                -SN_EVIL,    // Save vs. Evil Magic
                -SN_PETRI,   // Save vs. Petrification
                -SN_POISON,  // Save vs. Poison
                -SN_ENCH,    // Save vs. Enchantment
                -SN_TRAPS,   // Save vs. Traps
                -SN_FEAR,    // Save vs. Fear
                -SN_ILLUS,   // Save vs. Illusion
                -SN_CONF,    // Save vs. Confusion
                -SN_COMP,    // Save vs. Compulsion
                -SN_THEFT,   // Save vs. Theft
                -SN_DISINT,  // Save vs. Disint
#endif
            } ; 
            Perks.elt[I(i,3)].p.resist = possibleResists[random(
                sizeof(possibleResists) / 
                sizeof(possibleResists[0])
                )]; 
            for (others = 0; others < i; others++) 
                if (Perks.elt[I(others,3)].type == PERK_RESIST &&
                    Perks.elt[I(others,3)].p.resist == Perks.elt[I(i,3)].p.resist)
                    redo = 1;

            /* fjm: Don't give away things gotten from race/class */
            if (Perks.elt[I(i,3)].p.resist > 0)
                if (p->ResistLevel((int16)Perks.elt[I(i,3)].p.resist) != 0)
                    redo = 1;
            if (Perks.elt[I(i,3)].p.resist < 0)
                if (p->HasStati(SAVE_BONUS,(int16)-Perks.elt[I(i,3)].p.resist))
                    redo = 1;

        } while (redo); 
        break; 

        /* start with a random item that might be found around depth 50' */
    case PERK_ITEM: 
        while (1) {
            Item *it = Item::GenItem(IG_KNOWN|IG_GOOD|IG_GREAT,0,5,(int8)p->Attr[A_LUC],DungeonItems);
            TItem *ti = TITEM(it->iID);

            redo = 0;
            if (it->isCursed())
                redo = 1;
            else if (it->Name(NA_LONG).GetLength() > 48) 
                redo = 1; 
            /* fjm: Why no shields? */
            else if (ti->IType == T_POTION || ti->IType == T_SCROLL ||
                ti->IType == T_TOME || ti->IType == T_FOUNTAIN /*||
                                                               ti->IType == T_THRONE || ti->IType == T_SHIELD*/) 
                                                               redo = 1;
            else if (it->ItemLevel() < 3) 
                redo = 1; 
            else if (it->eID && TEFF(it->eID)->HasFlag(EF_CURSED))
                redo = 1; 
            else if (p->ClassID[0] && TCLASS(p->ClassID[0])->HasFlag(CF_PALADIN) 
                && (it->HasQuality(WQ_UNHOLY) || it->HasQuality(WQ_CHAOTIC) ||
                it->HasQuality(WQ_CORROSIVE) || it->HasQuality(WQ_VAMPIRIC) ||
                it->HasQuality(WQ_SOULDRINK) || it->HasQuality(WQ_BALANCE) ||
                (it->eID && TEFF(it->eID)->HasFlag(EF_EVIL)) ||
                (it->eID && TEFF(it->eID)->HasFlag(EF_CHAOTIC))))
                redo = 1;
            else if (p->RaceID && p->isSmallRace() && it->Size() >= SZ_LARGE)
                redo = 1; 
            for (others = 0; others < i; others++) 
                if (Perks.elt[I(others,3)].type == PERK_ITEM &&
                    TITEM(Perks.elt[I(others,3)].p.i.iID)->IType == 
                    ti->IType)
                    redo = 1;

            /* fjm: just don't _give out_ unusable weapons */
            if (it->isType(T_WEAPON) || it->isType(T_BOW) || it->isType(T_MISSILE)
                || it->isType(T_ARMOUR) || it->isType(T_SHIELD) ) {
                    /* ww: this check just isn't working: it always returns false!
                    if (p->WepSkill(it->iID) == WS_NOT_PROF)
                    */
                    // redo = 1;

                    it->SetInherentPlus(min(3,it->GetInherentPlus()));

                    while ((!it->eID) && it->ItemLevel() <= 5 &&
                        it->GetPlus() < 5)
                        it->SetInherentPlus(it->GetInherentPlus()+1);

                    if (it->isType(T_MISSILE))
                        it->SetQuantity(30);

            }
            if (redo) {
                delete it; 
            } else { 
                /* fjm: +1 wands as being equal to bonus feats and innate
                resistances? I think the plus should be better. */
                if (it->GetPlus() && it->eID && !it->isType(T_WEAPON) &&
                    !it->isType(T_ARMOUR) &&
                    !it->isType(T_BOW) &&
                    !it->isType(T_MISSILE)) 
                    it->SetInherentPlus((int8)MaxItemPlus(6,it->eID));
                else if (it->GetPlus() && it->ItemLevel() <= 5)
                    it->SetInherentPlus(it->GetPlus()+1);
                Perks.elt[I(i,3)].p.i.iID    = it->iID;
                Perks.elt[I(i,3)].p.i.Plus   = it->GetInherentPlus();
                Perks.elt[I(i,3)].p.i.eID    = it->eID;
                if (perkQualityCapture) {
                    for (int16 k=0;k!=8;k++)
                        perkQualityGen[I(k,8)] = it->GetQuality(k);
                    perkQualityGot = true;
                }
                /* upstream: copy each quality slot q; the original read GetQuality(i),
                   the perk number, so every slot held one quality and the granted item
                   lost the rest (original game's logic: plain array indexing, no platform
                   or typedef dependence, same on Win32). Observed via
                   tools/check_perk_quality.sh; inc-4qni; not sent upstream. */
                for (int16 q=0;q!=8;q++)
                    Perks.elt[I(i,3)].p.i.q[I(q,8)] = it->GetQuality(q);
                Perks.elt[I(i,3)].p.i.Bane   = it->GetBane();
                delete it;
                break; 
            }
        } 
        break;

        /* start with a random feat */
    case PERK_FEAT: 
        do {
            redo = 0; 

            Perks.elt[I(i,3)].p.feat = random(FT_LAST - FT_FIRST) + FT_FIRST;
            if (FeatUnimplemented(Perks.elt[I(i,3)].p.feat))
                redo = 1; 

            for (others=0; badStartingFeats[others] ; others++)
                if (Perks.elt[I(i,3)].p.feat == badStartingFeats[others])
                    redo = 1; 

            for (others = 0; others < i; others++) 
                if (Perks.elt[I(others,3)].type == PERK_FEAT &&
                    Perks.elt[I(others,3)].p.feat == Perks.elt[I(i,3)].p.feat)
                    redo = 1;

            /* fjm: Check the prerequisites! */
            if (!p->FeatPrereq(Perks.elt[I(i,3)].p.feat))
                redo = 1;

        } while (redo); 
        break; 

        /* start with a class ability */
    case PERK_ABILITY: 
        do {
            int16 c;
            redo = 0; 
            for (c=0;okStartingAbils[c].ability_value;c++)
                ;
            Perks.elt[I(i,3)].p.ability = 
                okStartingAbils[random(c)];

            for (others = 0; others < i; others++) 
                if (Perks.elt[I(others,3)].type == PERK_ABILITY &&
                    Perks.elt[I(others,3)].p.ability.ca_ability == 
                    Perks.elt[I(i,3)].p.ability.ca_ability)
                    redo = 1;

            /* fjm: Don't give away things gotten from race/class */
            if (p->HasAbility(Perks.elt[I(i,3)].p.ability.ca_ability))
                redo = 1;
        } while (redo); 
        break; 

        /* start with the ability to cast some spell inherently */
    case PERK_SPELL: 
        /* start with a single psionic wild talent */
    case PERK_TALENT:
        do {
            redo = 0; 
            // ww: hack, one module
            Module * m = theGame->Modules[0];
            int idx = random(m->szEff);

            rID id = m->EffectID(idx);

            TEffect * eff = TEFF(id);

            if (!eff) redo = 1; 

            /* getting the "resist cold" spell always seems innately inferior
            * to just getting permanent cold resistance ... and other buffs
            * like mage armour can be very strong when cast with 0% fail
            * by fighters ... */
            if (type == PERK_SPELL)
                if (eff->Purpose & EP_BUFF ||
                    eff->Purpose & EP_RESIST) redo = 1; 

            if (eff->ef.eval == EA_NOTIMP) redo = 1; 

            if (type == PERK_SPELL)
                if (eff->ManaCost <= 0 || eff->BaseChance <= 0) redo = 1; 

            if (type == PERK_SPELL)
                if (!eff->HasSource(AI_WIZARDRY) && 
                    !eff->HasSource(AI_THEURGY) && 
                    !eff->HasSource(AI_DRUIDIC))
                    redo = 1;

            if (type == PERK_TALENT)
                if (!eff->HasSource(AI_PSIONIC))
                    redo = 1;

            if (type == PERK_SPELL)
                if (eff && eff->Level <= 0) redo = 1; 

            Perks.elt[I(i,3)].p.spell = id;

            for (others = 0; others < i; others++) 
                if ((Perks.elt[I(others,3)].type == PERK_SPELL || 
                    Perks.elt[I(others,3)].type == PERK_TALENT) &&
                    Perks.elt[I(others,3)].p.spell == Perks.elt[I(i,3)].p.spell)
                    redo = 1;

        } while (redo); 
        break; 

    default: 
        break; 


    } 
}

/* Build one starting-perk item from stored perk data. The caller grants it.
   `pk` carries the item id, effect and plus/bane; `qsrc` is the quality
   source, which GrantPerks reads from the raw p.elt[i] slot (see the note in
   inc-70nj). Kept separate from GrantPerks so the item builder can be probed
   directly. Behavior is unchanged. */
static Item *BuildPerkItem(Perk &pk, Perk &qsrc)
{
    Item *it;
    {
        unstatedDraw("overwritten by stated perk_charges");
        it = Item::Create(pk.p.i.iID);
    }
    ASSERT(it->GetHP() == it->MaxHP());
    it->MakeMagical(pk.p.i.eID, pk.p.i.Plus);
    /* upstream: CreatePerk rejects cursed items and NamePerk shows the item
       uncursed, but MakeMagical rolls a fresh 50% curse for an EF_HALF_CURSED
       effect (Ring of Polymorphing, cloak of Quietus) and the grant never
       cleared it; this is the original game's logic (plain item flags and RNG,
       no platform or typedef dependence, same on Win32). Observed in play
       2026-10-14 and Traced; inc-70nj; not sent upstream. */
    it->IFlags &= (~IF_CURSED);
    ASSERT(it->GetHP() == it->MaxHP());
    for (int16 q=0;q!=7;q++)
        if (qsrc.p.i.q[q])
            it->AddQuality((int8)pk.p.i.q[q]);
    if (pk.p.i.Bane)
        it->SetBane(pk.p.i.Bane);
    ASSERT(it->GetHP() == it->MaxHP());
    if (it->isType(T_MISSILE))
        it->SetQuantity(30);
    /* Item::Create drew the charges of a wand or a staff. The charges the
       character keeps are the decision, named by the item. */
    if (it->isType(T_WAND) || it->isType(T_STAFF))
        it->SetCharges((int8)SourcedRoll(CK_PERK_CHARGES,
            [&]() { return (int32)it->GetCharges(); }, NAME(pk.p.i.iID),
            CreationRange(0, 127)));
    return it;
}

/* INCURSION_PERK_CURSE_PROBE -- measures how often a starting-perk item
   comes out cursed. The Polymorphing ring effect is flagged EF_HALF_CURSED,
   so MakeMagical rolls a 50% curse; BuildPerkItem now clears it (inc-70nj). This
   builds N such rings through BuildPerkItem and logs the curse count.
   Measurement only; with the variable unset it returns at once. N defaults
   to 100 when the variable is set but not a number. */
static void PerkCurseProbe(Player *p)
{
    const char *env = getenv("INCURSION_PERK_CURSE_PROBE");
    if (!env)
        return;
    int N = atoi(env);
    if (N <= 0)
        N = 100;

    rID eID = FIND("Polymorphing"), iID = FIND("ring");
    if (!eID || !iID) {
        Error("PERK_CURSE_PROBE error=%s", (!eID && !iID) ? "effect+item" :
              (!eID ? "effect" : "item"));
        return;
    }

    Perk pk, qsrc;
    memset(&pk, 0, sizeof(pk));
    memset(&qsrc, 0, sizeof(qsrc));
    pk.type = PERK_ITEM;
    pk.p.i.iID = iID;
    pk.p.i.eID = eID;
    pk.p.i.Plus = 0;
    pk.p.i.Bane = 0;

    int cursed = 0;
    for (int n = 0; n < N; n++) {
        Item *it = BuildPerkItem(pk, qsrc);
        if (it->isCursed())
            cursed++;
        delete it;
    }
    Error("PERK_CURSE_PROBE grants=%d cursed=%d eff=%s item=%s",
        N, cursed, NAME(eID), NAME(iID));
}

/* INCURSION_PERK_QUALITY_PROBE -- measures whether a granted starting-perk
   item carries the qualities the generator rolled. CreatePerk once copied
   quality i (the perk number) into every stored slot (inc-4qni). This builds
   N item perks per perk slot, captures the rolled qualities inside CreatePerk
   (perkQualityCapture), rebuilds each item through BuildPerkItem, and logs
   how many quality sets differ. Measurement only; with the variable unset it
   returns at once. N defaults to 100 when set but not a number. */
static void PerkQualityProbe(Player *p)
{
    const char *env = getenv("INCURSION_PERK_QUALITY_PROBE");
    if (!env)
        return;
    int N = atoi(env);
    if (N <= 0)
        N = 100;

    int built = 0, withq = 0, mismatch = 0, nocapture = 0;
    for (int n = 0; n < N; n++)
        for (int i = 0; i < 3; i++) {
            PerkSet ps;
            memset(&ps, 0, sizeof(ps));
            perkQualityCapture = true;
            perkQualityGot = false;
            CreatePerk(ps, i, PERK_ITEM, p);
            perkQualityCapture = false;
            if (!perkQualityGot) {
                nocapture++;
                continue;
            }
            Item *it = BuildPerkItem(ps.elt[i], ps.elt[i]);
            built++;
            bool gen[256], grt[256];
            memset(gen, 0, sizeof(gen));
            memset(grt, 0, sizeof(grt));
            int gcount = 0;
            for (int k = 0; k < 8; k++)
                if (perkQualityGen[k]) {
                    if (!gen[(unsigned char)perkQualityGen[k]]) gcount++;
                    gen[(unsigned char)perkQualityGen[k]] = true;
                }
            for (int k = 0; k < 8; k++) {
                int qv = it->GetQuality(k);
                if (qv)
                    grt[(unsigned char)qv] = true;
            }
            if (gcount)
                withq++;
            bool diff = false;
            for (int c = 0; c < 256; c++)
                if (gen[c] != grt[c])
                    diff = true;
            if (diff)
                mismatch++;
            delete it;
        }

    Error("PERK_QUALITY_PROBE items=%d withq=%d mismatch=%d nocapture=%d",
        built, withq, mismatch, nocapture);
}

static void GrantPerks(PerkSet& p, Player *target)
{
    int32 i; Item *it; int16 nPerks;
    String journal;

    nPerks = 2;
    if (TRACE(target->RaceID)->BaseRace)
        nPerks--;
    if (target->isMType(MA_HUMAN))
        nPerks++;

    journal = "Starting Perks:";
    for (i=0; i<NUM_PERKS_PER_SET; i++) {
        String this_one;
        if (p.elt[I(i,3)].type == PERK_NONE)
            continue;
        if (i >= nPerks)
            continue;
        NamePerk(p.elt[I(i,3)], this_one);
        journal += Format("\n  %s.",(const char*)this_one);

        switch (p.elt[I(i,3)].type) {
      case PERK_ITEM: {
          it = BuildPerkItem(p.elt[I(i,3)], p.elt[i]);
          target->GainItem(it,true);
#if 0 
          rID iID = p.elt[i].p.item->iID;
          /* fjm: Giving starting mages a +3 flaming greatsword AND
          proficiency in its use is just too excessive, especially
          when warriors still have to struggle with poor Use Magic
          on their shiny new wand. If you get a nice weapon as a
          perk, you have the option to invest feats in it, or to
          take a level of warrior. */
          if (TITEM(iID)->IType == T_WEAPON ||
              TITEM(iID)->IType == T_BOW ||
              (TITEM(iID)->IType == T_ARMOUR &&
              TITEM(iID)->Group))
              target->GainPermStati(WEP_SKILL,NULL,SS_PERM,WS_PROFICIENT,0,iID);
#endif
                      } break;

      case PERK_FEAT: target->GainFeat(p.elt[I(i,3)].p.feat,0); break;

      case PERK_ABILITY: target->GainAbility(p.elt[I(i,3)].p.ability.ca_ability,
                             p.elt[I(i,3)].p.ability.ability_value,0,SS_PERM); break;

      case PERK_SPELL:
      case PERK_TALENT: 
          target->GainAbility(CA_INNATE_SPELL,p.elt[I(i,3)].p.spell,0,SS_PERM); break;

      case PERK_RESIST: 
          if (p.elt[i].p.resist < 0)
              target->GainPermStati(SAVE_BONUS,NULL,SS_PERM,(int16)-p.elt[I(i,3)].p.resist,4,0);
          else
              target->GainPermStati(RESIST,NULL,SS_PERM,(int16)p.elt[I(i,3)].p.resist,10,0);
          break; 

      case PERK_IMMUNE: 
          target->GainPermStati(IMMUNITY,NULL,SS_PERM,(int16)p.elt[I(i,3)].p.immune,0,0);
          break; 
        } 
    } 

    target->AddJournalEntry(journal);
    return; 
} 

void Player::RollAttributes() {
    int16 nPerks, ch, wanted, sel = 0;
    bool do_redraw = false, perk_warn = 0;
    int8 BestStats[7][5], i, j, k, l, c, tot, Points, PCost;
    int8 PointCosts[] = { 0, 0, 0, -5, -4, -3, -2, -1, 0, 1, 2, 3, 4, 5, 6, 8, 10, 13, 16 };
    PerkSet PerkSets[5];
    CreationPickList attrCmds;

    if (AttributesFromSource(BAttr))
        return;

    MyTerm->SetMode(MO_ROLLING);

    if (RaceID) {
        nPerks = 2;
        if (isMType(MA_HUMAN))
            nPerks = 3;
        if (TRACE(RaceID)->BaseRace)
            nPerks = 1;
    } else 
        nPerks = 3;

    memset(PerkSets, 0, sizeof(PerkSets));
    int linesPerSet = 3 + nPerks;
    statMethod = Opt(OPT_STATS);

Redraw:;
    MyTerm->SetWin(WIN_CREATION);
    MyTerm->Clear();

    uint32 milli0[5];
Reroll:;
    switch(statMethod) {
    case 0: linesPerSet = 3; /* 4d6 in order */
    case 1: /* 4d6 + Perks */

MethodI:
        MyTerm->Clear(); 
        MyTerm->Color(WHITE);
        MyTerm->Write(1,1,"Rolling attributes...");
        MyTerm->Write(2,3+linesPerSet*5,"[p]     Abort to Point Buy");
        if (Opt(OPT_REROLL)) {
            MyTerm->Write(2,3+linesPerSet*5+1,"[x]     Reroll Five More Sets");
            if (statMethod == 1)
                MyTerm->Write(2,3+linesPerSet*5+2,"[w]     Reroll Without Perks");
        }

        for (i=0,j=0;i!=5;i++) {
            /* The five sets are candidates of the set pick, not decisions. */
            CreationCandidates candidates;
            if (do_redraw)
                goto JustDrawIt;

            milli0[i] = MyTerm->GetElapsedMilli();
RerollThisOne: 
            MyTerm->Color(BLUE+i);
            MyTerm->Write(10,3+linesPerSet*i,"STR DEX CON INT WIS CHA LUC");
            MyTerm->Write(2,4+i*linesPerSet,Format("[%c]",'a'+i));

            switch (Opt(OPT_POWER_STATS)) {
            case 0: wanted = 75; break;
            case 1: wanted = 100; break;
            case 2: wanted = 115; break;
            case 3: wanted = 125; break;
            }

            do {
                for (k = 0; k != 7; k++)
                    Attr[k] = BAttr[k] = AttrDice(4);

                if (MyTerm->GetElapsedMilli() - milli0[i] < 500)
                    if (Opt(OPT_ANIMATION) != 2) {
                        MyTerm->Write(10,4+linesPerSet*i,
                            Format("%2d  %2d  %2d  %2d  %2d  %2d  %2d  ", BAttr[A_STR],
                            BAttr[A_DEX], BAttr[A_CON], BAttr[A_INT], 
                            BAttr[A_WIS], BAttr[A_CHA], BAttr[A_LUC]));
                        MyTerm->Update();
                        MyTerm->StopWatch(3);
                    }

                tot = BAttr[A_STR] + BAttr[A_DEX] + BAttr[A_CON] + BAttr[A_INT] + BAttr[A_WIS] + BAttr[A_CHA] + BAttr[A_LUC];
                j++;
            } while (tot < 95 || tot > 100 || j < 100);

            MyTerm->Write(10,4+linesPerSet*i,
                Format("%2d  %2d  %2d  %2d  %2d  %2d  %2d  ", BAttr[A_STR],
                BAttr[A_DEX], BAttr[A_CON], BAttr[A_INT], 
                BAttr[A_WIS], BAttr[A_CHA], BAttr[A_LUC]));
            MyTerm->Update();

            for (j=0;j!=7;j++) {
                BestStats[j][i] = (int8)BAttr[j];
                /* We need to load the stat set into the player's data so that
                FeatPrereq() works properly with the bonus feats gained by
                perks. Thus, for example, a stat+perk set that has Strength
                7 will not also grant Power Attack, which has Strength 13 as
                a prerequisite. */
                Attr[j] = BAttr[j];
            }

JustDrawIt:

            if (statMethod == 1) {
                bool OK = false; 
                for (j=0; j < NUM_PERKS_PER_SET; j++) {
                    PerkSets[I(i,5)].elt[I(j,3)].type = PERK_NONE;
                    if (j >= nPerks)
                        continue;

                    int r;
                    PerkType type;
                    /* fjm: I changed the odds a little bit here, now that so
                    much of the ability array consists of favoured enemies
                    and smite choices instead of truly "wierd" things. */
                    // ability  25
                    // spell    15
                    // item     30
                    // feat     15
                    // resist   10
                    // immunity  5


                    static int16 PerkWeights[][2] = {
                        { PERK_ABILITY,  10 },
                        { PERK_SPELL,    5  },
                        { PERK_TALENT,   15 },
                        { PERK_RESIST,   10 },
                        { PERK_FEAT,     25 },
                        { PERK_ITEM,     30 },
                        { PERK_IMMUNE,   5  },
                        { 0,             0  }
                    };

                    for(tot=0,l=0;PerkWeights[l][0];l++)
                        tot += PerkWeights[l][1];

                    r = random(tot);
                    for(l=0;PerkWeights[l][0];l++) {
                        tot -= PerkWeights[l][1];
                        if (r >= tot)
                            break;
                    }
                    type = (PerkType) PerkWeights[l][0];

                    if (!do_redraw)
                        CreatePerk(PerkSets[I(i,5)],j,type,this);

                    String desc;
                    NamePerk(PerkSets[I(i,5)].elt[I(j,3)],desc);
                    /*
                    if (j == 0 && DesiredPerk) {
                        if (strstr((const char*)desc,DesiredPerk) == 0) {
                            j--; 
                            continue;
                        } 
                    } 
                    */
                    OK = true; 

                    MyTerm->Write(10, (5+j)+linesPerSet*i, "                                                                    ");
                    MyTerm->Write(10, (5+j)+linesPerSet*i, desc);
                } 
                if (!OK)
                    goto RerollThisOne;
            }

            MyTerm->Color(AZURE+i);
            MyTerm->Write(10,4+linesPerSet*i,
                Format("%2d  %2d  %2d  %2d  %2d  %2d  %2d  ", BAttr[A_STR],
                BAttr[A_DEX], BAttr[A_CON], BAttr[A_INT], 
                BAttr[A_WIS], BAttr[A_CHA], BAttr[A_LUC]));

        }
Reprompt:
        if (rerollCount) {
            MyTerm->Color(PINK);
            MyTerm->Write(MyTerm->WinSizeX()-12,MyTerm->WinSizeY()-1,Format(
                "(%d reroll%s)", rerollCount, rerollCount == 1 ? "" : "s"));
        }
        MyTerm->PrePrompt();
        MyTerm->SetWin(WIN_CREATION);
        MyTerm->Color(GREY);
        MyTerm->Write(1,1,Format("Which of the five attribute sets do you want? [abcdep%s%s?] ",
            Opt(OPT_REROLL) ? "x" : "",
            (Opt(OPT_REROLL) && statMethod == 1) ? "w" : ""));
        MyTerm->CursorOn();

        /* Let a player pick a set with the arrow keys and Enter, not only the
           letters a-e: a controller's sticks send arrow keys and the on-screen
           keyboard is otherwise the only way to reach a letter. The '>' marker
           shows the current set; Up/Down move it, Enter confirms it. The letter
           keys still work exactly as before. inc-es62. */
        for (c = 0; c != 5; c++)
            MyTerm->Write(0, 4 + c * linesPerSet, c == sel ? ">" : " ");

        do_redraw = false;
        /* The command the player chose on this screen. Redraw and help are
           not decisions, so they are not on the list and are not recorded. */
        attrCmds.Clear();
        attrCmds.Add("a", 'a'); attrCmds.Add("b", 'b'); attrCmds.Add("c", 'c');
        attrCmds.Add("d", 'd'); attrCmds.Add("e", 'e');
        attrCmds.Add("point buy", 'p');
        attrCmds.Add("reroll", 'x');
        attrCmds.Add("reroll without perks", 'w');
        ch = (int16)SourcedPick(CK_ATTR_SET, attrCmds, [&]() -> int32 {
            int16 key;
            for (;;) {
                key = MyTerm->GetCharRaw();
                if (key == KY_UP || key == KY_DOWN) {
                    MyTerm->Write(0, 4 + sel * linesPerSet, " ");
                    sel = (int16)((key == KY_UP ? sel + 4 : sel + 1) % 5);
                    MyTerm->Write(0, 4 + sel * linesPerSet, ">");
                    MyTerm->Update();
                    continue;
                }
                if (key == KY_ENTER) { key = 'a' + sel; break; }
                key = tolower(key);
                if (key == KY_REDRAW || (key >= 'a' && key <= 'e') || key == '?' || key == 'p'
                    || ((key == 'x' || key == 'w') && Opt(OPT_REROLL)))
                    break;
            }
            return key;
        });
        PurgeStrings();
        MyTerm->CursorOff();
        if (ch == KY_REDRAW)
        { do_redraw = true; goto Redraw; }
        if (ch == '?')
        {
            MyTerm->HelpTopic("help::chargen","A");
            goto Reprompt;
        }
        if (ch == 'x') {
            if (Opt(OPT_STATS) == 1 && !perk_warn) {
                perk_warn = true; 
                MyTerm->Box(0,0,YELLOW,GREY,"  Rerolling stats with the perks option "
                    "enabled can be exceptionally abusive. They are intended to make "
                    "every game of Incursion unique and add an element of random excitement " 
                    "to the character creation process. As a result of this, rerolling perks "
                    "is not considered a 'legitimate' play strategy for a serious Incursion "
                    "game. If you want to be able to reroll your attributes and still gain "
                    "a legitimate win, you can turn perks off in the options panel. If you "
                    "just want to play a more powerful character for fun or to experiment, "
                    "please feel free (just select 'x' again to reroll). Rerolling perks will "
                    "place the game in Explore Mode.");
                // ww: this 'yn' messes the display up ... 
                /*
                if (!SourcedPick(CK_REROLL_CONFIRM, YesNoList(), [&]() { return yn("Proceed with reroll?") ? 1 : 0; }))
                */
                goto Reprompt;
            }
            ExploreMode = true;
            rerollCount++;
            rerolledPerks = true;
            goto Reroll;
        }
        if (ch == 'p')
        {
            statMethod = 2;
            goto Redraw;
        }
        if (ch == 'w')
        {
            statMethod = 0;
            rerollCount++;
            goto Redraw;
        }

        for(j=0;j!=7;j++)
            BAttr[j] = BestStats[j][ch - 'a'];

        // did you want some starting perks? 
        if (Opt(OPT_STATS) == 1) { 
            i = ch - 'a'; 

            // remove unused perks
            for (j=0; j < 5; j++)
                if (i != j) 
                    for (int k=0;k<NUM_PERKS_PER_SET;k++)
                        PerkSets[I(j,5)].elt[I(k,3)].type = PERK_NONE;

            CreationNotePerks(PerkSets[I(i,5)]);
        }

        break;

    case 2: /* Point Buy Method */
        switch (Opt(OPT_POWER_STATS)) {
    case 0: Points = 30; break;
    case 1: Points = 42; break;
    case 2: Points = 54; break;
    case 3: Points = 75; break;
        }
        for (i=0;i!=7;i++)
            BAttr[i] = 8;
        c = 0;
        /* The whole point-buy screen is the decision "are these your final
           stats"; the attributes it leaves are recorded at Done. */
        SourcedPick(CK_POINTBUY_CONFIRM, YesNoList(), [&]() -> int32 {
        do {
RedrawPoints:
            MyTerm->SetWin(WIN_CREATION);
            MyTerm->Clear();
            PCost = 0;
            for (i=0;i!=7;i++)
                PCost += PointCosts[BAttr[i]];
            MyTerm->Color(EMERALD);
            MyTerm->Write(3,8,"Points Remaining: ");
            MyTerm->Color(WHITE);
            MyTerm->Write(Format("%d",Points - PCost));
            for (i=0;i!=7;i++) {
                MyTerm->Color(i == c ? PINK : RED);
                MyTerm->Write(5,10+i,AttrTitle[i]);
                MyTerm->Color(WHITE);
                MyTerm->Write(10,10+i,Format("%d",BAttr[i]));
            }
GetNewKey:
            ch = MyTerm->GetCharCmd(KY_CMD_ARROW_MODE);
            switch (ch) {
    case KY_REDRAW:
        goto RedrawPoints;
    case KY_CMD_SOUTH:
        if (c < 6)
            c++;
        break;
    case KY_CMD_NORTH:
        if (c)
            c--;
        break;
    case KY_CMD_EAST: 
    case '+': 
    case '=':
        if (BAttr[c] >= 18)
            break;
        // if (PCost - PointCosts[BAttr[c]] + PointCosts[BAttr[c]+1] > Points) break;
        BAttr[c]++;
        break;
    case KY_CMD_WEST:
    case '-':
    case '_':
        if (BAttr[c] <= 3)
            break;
        BAttr[c]--;
        break;

    default: 
        if (Points > PCost)
        {
            MyTerm->Color(MAGENTA);
            MyTerm->Write(1,6,Format("You still have %d points to spend.",Points-PCost));
            goto GetNewKey;
        }
        else if (Points < PCost && (Opt(OPT_STATS) != 4))
        {
            MyTerm->Color(MAGENTA);
            MyTerm->Write(1,6,Format("You have spent %d more points than you have.",PCost-Points));
            goto GetNewKey;
        }
        if (yn("Are these your final stats?"))
            return 1;
        MyTerm->SetWin(WIN_CREATION);
            }
        }
        while(1);
        });
        goto Done;

    default:
        goto MethodI;
    }
Done:
    MyTerm->SetWin(WIN_CREATION);
    MyTerm->Clear();

    NoteAttributes(BAttr);

    MyTerm->SetMode(MO_CREATE);

    return;
}

void Player::ChooseDomains()
{
    String name, desc;
    int16 i, j, n, q;
    int choices = 3; 
    static EventInfo xe;
    TGod * god = TGOD(GodID); 

    /* Multitude kludge */
    /* ww: there was a kludge for The Multitude that
    * involves lines like this: 
    case 0:  TGOD(GodID)->Domains[i] = FIND("Death"); break;
    * The problem is that this information is not saved with a saved
    * game, so if you load that game your priest is toast. Rather than
    * using this bitfield theory in Character, we'll use Stati (for
    * simplicity) to keep track of Domains. */
    if (GodID == FIND("the Multitude")) {
        // you get Evil for free
        GainPermStati(HAS_DOMAIN,this,SS_CLAS,0,0,FIND("Evil"));
        // and two other domains
        choices--;

        rID possDom[256]; 
        int max = 0;

        // enumerate all possibilities 
        for (q=0;q!=MAX_MODULES;q++)
            if (theGame->Modules[q]) {
                rID xID = theGame->Modules[q]->DomainID(0);
                rID endID = xID + theGame->Modules[q]->szDom;
                for (;xID != endID;xID++)
                    possDom[max++] = xID; 
            }

            // the following cannot be chosen at random 
            god->Domains[0] = FIND("Evil"); 
            god->Domains[1] = FIND("Good"); 
            srand(formulaSeed);
            CreationPickList domainPool;
            for (int d=0;d!=max;d++)
                domainPool.Add(NAME(possDom[d]), d);
            for (i=2;i<2+8;) {
                /* A draw that repeats a domain is thrown away, so only a
                   draw the god keeps is a decision (spec B1: eight lines). */
                int32 pooled; std::string pooledName; bool pooledInList;
                bool stated = CreationAnswerPick(CK_DOMAIN_POOL, NULL, domainPool,
                    pooled, pooledName, pooledInList) && pooledInList;
                if (!stated)
                    pooled = (int32)random(max);
                rID choice = possDom[pooled];
                bool already = false; 
                for (j=0;j<i;j++)
                    if (god->Domains[j] == choice)
                        already = true;
                if (!already) {
                    god->Domains[i++] = choice;
                    if (!stated)
                        CreationNotePick(CK_DOMAIN_POOL, NULL, NAME(choice));
                }
            } 
            god->Domains[0] = god->Domains[1] = 0; 
    } 

    // For almost everyone, choices=3. The Multitude offers more. 
    for (i=0;i!=choices;i++) {
        CreationPickList domains;
        for (j=0;j!=12;j++)
            if (TGOD(GodID)->Domains[j])
                if (!HasEffStati(HAS_DOMAIN,god->Domains[j])) {
                    if (TDOM(god->Domains[j])->PEvent(EV_PREREQ,this,
                        god->Domains[j]) == -1)
                        continue;
                    name = NAME(god->Domains[j]);
                    desc = TDOM(god->Domains[j])->Describe(true);
                    MyTerm->LOption(name,j,desc);
                    domains.Add(NAME(god->Domains[j]), j);
                }

        n = (int16)SourcedPick(CK_DOMAIN, domains, [&]() { return (int32)MyTerm->LMenu(MENU_3COLS|MENU_DESC,"Choose a Domain:",WIN_CREATION,"help::domains"); });
        GainPermStati(HAS_DOMAIN,this,SS_CLAS,0,0,god->Domains[n]);
    }
}

/* --- Abilities whose levels stack across classes ------------------------

   Six classes grant Uncanny Dodge, four grant Sneak Attack, and nearly every
   one of them tells the player that levels of the ability from the other
   classes stack -- lib/classes.irh:118, lib/classes.irh:2395,
   lib/prestige.irh:526, lib/prestige.irh:547, lib/prestige.irh:802,
   lib/prestige.irh:2566 and lib/prestige.irh:3125 among others. A Grants: line cannot say that. It counts
   the levels of its own class and nothing else, so:

     * A character who splits his levels between two of them serves BOTH
       classes' waiting periods. Barbarian 3 / Rogue 3 held Uncanny Dodge 3
       where a Rogue 6 holds 4, so splitting six levels cost him the ability
       his two class descriptions both promised him.
     * Two half-rate classes each round their own odd level up. Rogue 7 /
       Assassin 3 held Sneak Attack +6d6 where ten rogue levels earn +5d6.
     * Two classes with a one-off grant both fire it. Both the ranger and
       the twilight huntsman open with +10 at their own 2nd level, and the
       huntsman's description stacks his levels with the ranger's, so the
       character is owed that opening once. Ranger 3 / Twilight Huntsman 5
       held Tracking 28 where the rule gives him 22.

   The rule this restores, in the player's words: the character serves ONE
   waiting period, the shortest his classes offer, and only once he has
   actually reached the level in that class where it starts. After that every
   level in every granting class counts at that class's own rate, fractions
   included, and the total is rounded down.

   So a class that gives one point per two levels starting at its 2nd, held
   at level 1, is worth half a point -- but it is worth nothing at all unless
   some class has reached its own starting level. That is why a character
   with one level of each of two such classes has nothing, and why adding a
   third level of the slower one gives 1.5 and not 1 or 2.

   The two quantities each class contributes:

     rate      points per level, summed over its repeating grant lines.
     penalty   the points its waiting period costs: its starting level
               multiplied by its rate, less the points it actually holds at
               that level. A rogue's Uncanny Dodge starts at his 3rd and is
               worth 1 there, so his penalty is 3 - 1 = 2. A barbarian's
               starts at his 2nd, so his is 1. A rogue's Sneak Attack starts
               at his 1st and is worth 1 there, so his penalty is -1/2: a
               head start rather than a wait, and it too is counted once.

   Nothing here is remembered between level-ups. Both totals are rebuilt from
   the character's class levels every time, so the ORDER the levels were
   taken in cannot matter -- Monk 5, Sorcerer 1, Monk 6 lands where Monk 11
   would. The difference between the rule and what the grant lines actually
   handed out is carried by one EXTRA_ABILITY stati per ability, which
   Creature::AbilityLevel already adds in (src/Creature.cpp:2981), so no
   other reader needs to know about any of this.

   upstream: the defect is Julian Mensch's, not the port's -- it is in the
   class data and the grant machinery, identical on Win32 and under the
   original typedefs. Evidence tier: Observed -- all three failure modes above
   are measured on both sides, not argued. tools/check_stacked_abilities.sh
   covers the first two and tools/check_huntsman_live.sh covers the third.
   Tracking id inc-tek.8.3, finding PA-03-F21, and bd inc-0rw for the general
   defect. NOT SENT upstream. */

#define STACK_SCALE 60   /* whole halves, thirds, quarters and fifths */

static const int16 StackedAbilities[] = {
    CA_UNCANNY_DODGE, CA_SNEAK_ATTACK, CA_EVASION, CA_TRACKING,
    CA_LORE_OF_ARMS, 0 };

/* Points one grant line has handed over by class level L. Mirrors the
   arithmetic of AddAbilities below, which is what actually hands them out. */
static int32 StackedGrantPoints(int16 lev1, int16 lev2, int32 par, int16 L) {
    if (L < lev1)
        return 0;
    if (!lev2)
        return par;
    return par * (((L - lev1) / lev2) + 1);
}

void Character::CorrectStackedAbilities() {
    const int16 *ab;

    for (ab = StackedAbilities; *ab; ab++) {
        int32 sum = 0, best = 0, held = 0, wanted = 0;
        bool any = false, reached = false;
        int16 c;

        for (c = 0; c != 3; c++) {
            Annotation *a;
            int16 i, first = 0;
            int32 rate = 0, atFirst = 0, now = 0;
            Resource *r;

            if (!ClassID[c] || Level[c] <= 0)
                continue;
            r = RES(ClassID[c]);

            /* First pass: the class's rate, and the earliest level at which
               it gives anything. */
            for (a = r->Annot(r->AnHead); a; a = r->Annot(a->Next)) {
                if (a->AnType != AN_ABILITY)
                    continue;
                for (i = 0; i != 4; i++) {
                    if (a->u.ab[i].AbType != AB_ABILITY)
                        continue;
                    if (a->u.ab[i].Ability != *ab)
                        continue;
                    if (a->u.ab[i].Lev2)
                        rate += max((int32)a->u.ab[i].Param,(int32)1)
                                * (STACK_SCALE / a->u.ab[i].Lev2);
                    if (!first || a->u.ab[i].Lev1 < first)
                        first = a->u.ab[i].Lev1;
                }
            }
            if (!first)
                continue;   /* this class does not grant it at all */

            /* Second pass, now that the starting level is known: what the
               class holds at that level, and what it holds right now. */
            for (a = r->Annot(r->AnHead); a; a = r->Annot(a->Next)) {
                if (a->AnType != AN_ABILITY)
                    continue;
                for (i = 0; i != 4; i++) {
                    if (a->u.ab[i].AbType != AB_ABILITY)
                        continue;
                    if (a->u.ab[i].Ability != *ab)
                        continue;
                    atFirst += StackedGrantPoints(a->u.ab[i].Lev1,
                        a->u.ab[i].Lev2, max((int32)a->u.ab[i].Param,(int32)1),
                        first);
                    now += StackedGrantPoints(a->u.ab[i].Lev1,
                        a->u.ab[i].Lev2, max((int32)a->u.ab[i].Param,(int32)1),
                        Level[c]);
                }
            }

            any = true;
            sum += (int32)Level[c] * rate;
            held += now;
            if (Level[c] >= first) {
                int32 pen = (int32)first * rate - atFirst * STACK_SCALE;
                if (!reached || pen < best) {
                    best = pen;
                    reached = true;
                }
            }
        }

        if (!any)
            continue;
        if (reached && sum - best > 0)
            wanted = (sum - best) / STACK_SCALE;

        RemoveStati(EXTRA_ABILITY,SS_CLAS,*ab,-1,NULL);
        if (wanted != held)
            GainPermStati(EXTRA_ABILITY,NULL,SS_CLAS,*ab,
                          (int16)(wanted - held),0);
    }
}

void Character::AddAbilities(rID resID,int16 Lev) {
    Annotation *a; int16 i, ss;
    Resource *r = RES(resID);
    /* No FAnnot / NAnnot here, because it can be called recursively when processing Domains. */
    for (a = r->Annot(r->AnHead); a; a = r->Annot(a->Next)) {
        if (a->AnType == AN_ABILITY)
            for (i = 0; i != 4; i++)
                if (a->u.ab[i].AbType) {
                    if (a->u.ab[i].Lev2 == 0) {
                        if (a->u.ab[i].Lev1 != Lev)
                            continue;
                    } else {
                        if (a->u.ab[i].Lev1 > Lev)
                            continue;
                        if ((Lev-a->u.ab[i].Lev1) % a->u.ab[i].Lev2)
                            continue;
                    }

                    if (r->Type == T_TDOMAIN)
                        ss = SS_DOMA; 
                    else if (r->Type == T_TRACE)
                        ss = SS_RACE; 
                    else if (r->Type == T_TGOD)
                        ss = SS_BLES;
                    else
                        ss = SS_CLAS; 

                    switch (a->u.ab[i].AbType) {
                    case AB_ABILITY:
                        GainAbility(a->u.ab[i].Ability,a->u.ab[i].Param,resID,ss);
                        break;
                    case AB_FEAT:
                        GainFeat(a->u.ab[i].Ability,a->u.ab[i].Param);
                        break;
                    case AB_STATI:
                        StatiIterNature(this,a->u.ab[i].Ability)
                            if (S->Val == (a->u.ab[i].Param & 0xFFFF))
                                if (S->Source == ss && (a->u.ab[i].Ability != SPELL_ACCESS || S->eID == resID)) {
                                    if (!(a->u.ab[i].Param & 0xFFFF0000))
                                        S->Mag++;
                                    else
                                        S->Mag += a->u.ab[i].Param >> 16;
                                    StatiIterBreakout(this,goto DoneStati)         
                                }
                        StatiIterEnd(this)

                        GainPermStati(
                            (int16)a->u.ab[i].Ability, /* n */
                            NULL, /* Thing */
                            (int8)ss, /* Cause */
                            a->u.ab[i].Param & 0xFFFF, /* Val */
                            a->u.ab[i].Param & 0xFFFF0000 ? 
                            a->u.ab[i].Param >> 16 : 0, /* Mag */
                            resID /* eID */);
    DoneStati:;
                        break;
                    default:
                        Fatal("Wierd AbType in Character::AddAbilities!");
                        break;
                    }
                    CalcValues(true);
                    if (isPlayer()) { 
                        thisp->MyTerm->ShowTraits(); thisp->MyTerm->ShowStatus();
                    } 
                }
    }
}

void Character::GainBonusSkills(rID cID, int16 sp)
{
    int16 i;
    for (i=0;i!=6;i++)
        if (ClassID[i] == cID)
        { BonusSP[i] += sp; return; }
        for (i=3;i!=6;i++)
            if (!ClassID[i])
            { ClassID[i] = cID; BonusSP[i] += sp; return; }
            Error("Too many pseudoclass bonus skill allocations!");
}

uint32 Character::NextLevXP()
{
    return ExperienceChart[Level[0] + Level[1] + Level[2] + 1];
}


void Character::GainXP(uint32 _XP)
{
    int16 i; String msg;

    if (isPlayer())
        thisp->statiChanged = true;

    _XP -= (((int32)_XP) * XPPenalty()) / 100;

    XP += max(0,_XP);
    xpTicks++;
    for (i=0;i!=MAX_GODS;i++)
        if (PrayerTimeout[i])
            PrayerTimeout[i]--;

    /* Requiring an EID excludes this clause from working with
    druidic wildshape, but includes polymorph spells, traps,
    etc. */
    if (HasStati(POLYMORPH) &&
        GetStatiEID(POLYMORPH))
    {
        polyTicks++;
        if (polyTicks > 20)
            RemoveStati(POLYMORPH);
    }
    else
        polyTicks = 0;

    if (!random(10) && hMana >= 80) {
        int16 manaCost, buffCount, bleedCost,sp; 
        rID *buffList;
        getBuffInfo(&buffCount,&manaCost,&buffList);
        manaCost -= (80 + AbilityLevel(CA_MAGICAL_NATURE)*20);
        if (manaCost >= 0 && buffCount)
        {
            bleedCost = 1 + (manaCost / 50);
            if (cMana() < bleedCost) {
                sp = random(buffCount);
                IPrint("Lacking mana to bleed, your <9><Res><7> "
                    "spell collapses.", buffList[sp]);
                RemoveEffStati(buffList[sp]);
            }
            else {
                IPrint("You bleed mana.");
                LoseMana(bleedCost,true);
            }
        }
    }

    if (HasStati(TRIED,SK_LISTEN))
    {
        if (GetStatiMag(TRIED,SK_LISTEN))
            SetStatiMag(TRIED,SK_LISTEN,NULL,
            GetStatiMag(TRIED,SK_LISTEN) - 1);
        else
            RemoveStati(TRIED,-1,SK_LISTEN);
    }  

    if ((XP - XP_Drained) > NextLevXP())
        if ((XP - XP_Drained) > (uint32)ExperienceChart[NotifiedLevel+1])
        { 
            msg = Format("You have enough experience to advance to level %s.", NumberNames[NotifiedLevel+1]); 
            IPrint(msg);
            if (isPlayer()) {
                Player * p = (Player *)this;
                p->AddJournalEntry(msg);
            }
            NotifiedLevel++; 
            theGame->SetAutoSaveFlag(); 
        }

        // later, penalty and advancement

        if (Type == T_PLAYER)
            thisp->MyTerm->ShowTraits();

}

void Character::LoseXP(uint32 _XP)
{
    XP = max(0,(int32)XP - (int32)_XP);
    if (isPlayer())
        thisp->statiChanged = true;
}

// ww: If your druid animal kills something, you get the XP as well.
// Note that it might be tempted to divide it by two (or something), but
// that will just encourage players to waste time micromanaging things so
// that they get the last blow in. 
void KillXPProbe(Creature *me, Creature *kill, bool enter);
void Creature::KillXP(Creature *kill, int16 percent)
{
    /* upstream: a loop in the leader/diplomacy links (A leads B, B holds a
       DIPLOMACY_TAG on A) recursed without end on any platform, so this is not
       a port artefact. Observed, inc-946vn, not sent. Each creature now takes
       one pass per top-level kill. */
    static hObj visited[256];
    static int nVisited = 0, depth = 0;
    int i;

    if (depth == 0)
        nVisited = 0;
    for (i = 0; i < nVisited; i++)
        if (visited[i] == myHandle)
            return;
    if (nVisited >= 256)
        return;
    visited[nVisited++] = myHandle;
    depth++;
    KillXPProbe(this, kill, true);
    Creature * c = ts.getLeader();
    if (c && kill != this)
        ((Creature *)c)->KillXP(kill);
    StatiIterNature(this,DIPLOMACY_TAG)
        if (S->h && oCreature(S->h))
            oCreature(S->h)->KillXP(kill,75);
    StatiIterEnd(this)
    KillXPProbe(this, kill, false);
    depth--;
}

void Character::KillXP(Creature *kill, int16 percent)
{
    int16 s, Scale[] = { 10, 20, 30, 40, 50, 60, 70, 80, 90, 100,
        125, 150, 175, 200, 250, 300, 400, 500, 600, 800 },
        SlowAdvance[] = { 100, 100, 100, 125, 150, 200, 300 };
    int32 nXP;

    percent -= kill->SumStatiMag(XP_GAINED,-1,this);

    if (percent <= 0)
        return;

    kill->IncStatiMag(XP_GAINED,SS_MISC,0,this,percent);

    if (kill->HasStati(SUMMONED))
        return;
    switch (kill->ChallengeRating()) {
      case -6: nXP = 10; break;
      case -5: nXP = 15; break;
      case -4: nXP = 20; break;
      case -3: nXP = 25; break;
      case -2: nXP = 35; break;
      case -1: nXP = 50; break;
      case 0:  nXP = 75; break;
      default:
          if (kill->ChallengeRating() > 0)
              nXP = 100 * kill->ChallengeRating();
          else
              nXP = 5;
          break;
    }
    if (theGame->Opt(OPT_DIFFICULTY) == DIFF_EXPLORE)
        nXP *= 2;
    else if (theGame->Opt(OPT_DIFFICULTY) == DIFF_TRAINING)
        nXP = (nXP * 3) / 2;

    int16 ECL;
    ECL = ChallengeRating();
    if (HasStati(POLYMORPH))
        ECL += max(0,TMON(mID)->CR);
    s = kill->ChallengeRating() - ECL;
    if (s > 10)
        s = 10;
    if (s < -9)
        s = -9;
    nXP = (nXP * Scale[s+9]) / 100;

    nXP = (nXP * 100) / SlowAdvance[min(ChallengeRating(),6)];

    if (kill->HasStati(WAS_FRIENDLY,-1,this))
        nXP /= 3;

    if (kill->HasStati(GENERATION))
        nXP /= 1 + kill->GetStatiMag(GENERATION);

    nXP = (nXP * percent) / 100;

    GainXP(nXP);
}


int16 Character::XPPenalty()
{
    rID f1, f2, f3; int16 alignXP;
    int16 n, counted, highest, penalty; int8 kept[3];
    /* Here's how we figure the XP penalty. Humans with Versatility never
    suffer one. Every class that is a favoured class of the character's race
    leaves the comparison, and so does every prestige class. Of the classes
    that are left, each one standing two or more levels below the highest of
    them costs 20% of all experience earned, and those costs add. A character
    with one class left, or none, pays nothing. */
    alignXP = 0;
    if ((-alignLC) > 40)
        alignXP = alignLC + 40;
    if (TotalLevel() < 3)
        alignXP = 0;

    if (HasAbility(CA_VERSATILITY) || 
        (isPlayer() && thisp->Opt(OPT_FAVOURED_CLASS) == 1))
        return 0 + SumStatiMag(XP_PENALTY) + alignXP;
    f1 = TRACE(RaceID)->FavouredClass[0];
    f2 = TRACE(RaceID)->FavouredClass[1];
    f3 = TRACE(RaceID)->FavouredClass[2];

    /* upstream: base-code defect, the fix is ours. It is upstream's because
       the rule and the number are both wrong in the original, and wrongly in
       a way that has nothing to do with this port: the arithmetic is plain
       C++ on int8 level counts and rID class ids, so it misbehaves
       identically on Win32 with the original typedefs and the original
       compiler. Tier Observed. Tracked as inc-by8. NOT SENT to rmtew.

       The original asked whether the character's HIGHEST class was one his
       race favours, and charged a flat 25% when it was not. Three things
       follow from that and all three are wrong. A favoured class that is not
       the highest one did nothing at all, so a dwarf Fighter 7 / Cleric 2 --
       the Player's Handbook's own worked example, which is supposed to cost
       nothing -- paid. A prestige class carrying CF_FAVOURED, the flag that
       says the class counts as favoured for everybody, was honoured only
       while it was also the highest, and a prestige class can never be the
       highest because its entry requirements guarantee core levels beneath
       it; so every prestige character paid from the level he entered the
       class, against his own class description. And the manual said 20%
       while the code took 25% (lib/help.irh).

       The rule built here is the one Brian ruled on, which is the OGL rule
       with one deliberate difference. Remove ALL of the race's favoured
       classes, not the single one D&D grants: Incursion gives each race two
       and the Wood Elf three (lib/races.irh, lib/subraces.irh), and D&D
       assumes a party where Incursion sends the player in alone. Remove every
       prestige class. Then charge 20% for EACH remaining class that stands
       two or more levels below the highest remaining class. The costs add, so
       a three-class character can reach 40%.

       It reproduces both of the Player's Handbook worked examples. A gnome
       Rogue 9 / Bard 2 with bard favoured pays nothing, because only the
       rogue is left; add Fighter 1 and he pays 20%; add a fourth class at 1st
       level and he pays 40%. A dwarf Fighter 7 / Cleric 2 with fighter
       favoured pays nothing, and still pays nothing when Rogue 1 is added,
       because the fighter leaves the comparison and the cleric and the rogue
       are one level apart -- the favoured class does not set the bar for the
       others.

       The evidence is Observed, and tools/check_xp_penalty_rule.sh holds the
       measurement. On builds differing only in this function, an Elf
       Barbarian 3 / Rogue 1 read 25% and now reads 20%; the same character
       with Warrior 1 added read 25% and now reads 40%; at Barbarian 3 /
       Rogue 2 / Warrior 2 he read 25% and now reads nothing; an Elf Rogue 5
       / Assassin 2 read 25% and now reads nothing; and a Wood Elf Rogue 2 /
       Warrior 1 read 25% and now reads nothing. A single-classed Elf
       Barbarian 3 read nothing on both sides. */
    counted = 0; highest = 0;
    for (n = 0; n != 3; n++) {
        /* upstream: this NULL test is a second base-code defect, tracked
           separately as inc-5y8; tier Observed; not sent upstream. The
           original asked TCLASS(ClassID[n])->HasFlag(CF_FAVOURED) of every
           class slot, including an empty one. Game::Get returns NULL for a
           zero id (src/Res.cpp:320), so a character who holds fewer than
           three classes dereferenced NULL and the process died. Nothing about
           that is platform, compiler or width dependent -- the missing NULL
           check is plain C++ and misbehaves identically on Win32 with the
           original typedefs and the original compiler.

           The evidence is Observed. tools/headless.sh
           tools/keys/xp-penalty-crash.keys 7 builds a Wood Elf Rogue 2 /
           Warrior 1 and asks for his character sheet. Before the guard the
           run ended in SIGSEGV, exit 139, with EXC_BAD_ACCESS at 0x4d in
           Character::XPPenalty under TextTerm::CreateCharSheet, and wrote no
           dump. After it the run ends 0 and writes the sheet.
           tools/check_xp_penalty.sh holds that measurement.

           The guard changes no result for a character who does not crash. A
           class slot carries a level only when it carries a class --
           Player::AdvanceLevel reads TCLASS(ClassID[c]) before it reaches
           Level[c]++, and Player::Create starts the two spare slots at zero
           id and zero level -- so a zero id implies a zero level, and an
           empty slot could never have joined the counted set anyway. (The
           inc-5y8 marker this replaces cited src/Create.cpp:1990 for that
           sentence. That line is the pseudoclass bonus-skill allocation and
           says nothing about it, so the citation is dropped rather than
           carried forward.) */
        if (!ClassID[n] || Level[n] <= 0)
            continue;
        if (ClassID[n] == f1 || ClassID[n] == f2 || ClassID[n] == f3)
            continue;
        if (TCLASS(ClassID[n])->HasFlag(CF_PRESTIGE) ||
            TCLASS(ClassID[n])->HasFlag(CF_FAVOURED))
            continue;
        kept[counted++] = Level[n];
        if (Level[n] > highest)
            highest = Level[n];
    }

    /* One class left, or none, leaves this loop at zero: its own level is the
       highest, so nothing is two below it. */
    penalty = 0;
    for (n = 0; n != counted; n++)
        if (kept[n] <= highest - 2)
            penalty += 20;

    return penalty + SumStatiMag(XP_PENALTY) + alignXP;
}

void Character::DrainXP(int32 amt)
{
    int8 neglev, lev;
    XP_Drained += amt;
    if (XP_Drained > XP) {
        ThrowDmg(EV_DEATH,AD_DREX,0,"negative energy",this,this);
        if (!(Flags & F_DELETE)) {
            /* We got raised -- wizard mode, AoLS, etc. */
            RemoveStati(ADJUST_DMG,-1,A_AID);
            XP_Drained = 0;
        }
        return;
    }
    lev = 0;
    while ((XP - XP_Drained) >= (uint32)ExperienceChart[lev+1])
        lev++;
    if (lev < TotalLevel()) {
        neglev = TotalLevel() - lev;
        if (HasStati(ADJUST_DMG,A_AID))
            GetStati(ADJUST_DMG,A_AID)->Mag = -neglev;
        else
            GainPermStati(ADJUST_DMG,NULL,SS_ATTK,A_AID,-neglev);
    }
    if (isPlayer())
        thisp->statiChanged = true;

}

/* Drains exactly the XP that lowers the effective level by n. A target below
   level 1 drains one XP more than remains, so DrainXP's own death rule fires. */
void Character::DrainLevels(int n)
{
    int32 lev, target, remaining;
    remaining = (int32)XP - (int32)XP_Drained;
    lev = 0;
    while (remaining >= ExperienceChart[lev+1])
        lev++;
    lev = min(lev, (int32)TotalLevel());
    target = lev - n;
    if (target >= 0)
        DrainXP(remaining - ExperienceChart[target]);
    else
        DrainXP(remaining + 1);
}

/* INCURSION_XPDRAIN_PROBE -- the runnable check behind the RestoreXP fix
   below. tools/check_xp_drain.sh drives it; read that script for the pass
   condition. Measures effective XP (TotalXP() - XPDrained()) where it lands,
   not the two counters in isolation. Off unless the variable is set, like
   the other probes in this codebase. inc-3gli. */
void Character::XPDrainProbe()
{
    int32 e0, e1, e2;

    if (!getenv("INCURSION_XPDRAIN_PROBE"))
        return;

    GainXP(10000);
    e0 = TotalXP() - (int32)XPDrained();
    DrainXP(500);
    e1 = TotalXP() - (int32)XPDrained();
    RestoreXP(500);
    e2 = TotalXP() - (int32)XPDrained();

    Error("XPDRAIN_PROBE e0=%d e1=%d e2=%d", e0, e1, e2);
}

/* INCURSION_MANA_FLOOR_PROBE -- the runnable check behind the mana-regen
   floor fix in Creature::DoTurn (src/Creature.cpp; see that fix site's own
   marker comment). Forces held mana to 0 and spent mana to 40% of the pool,
   forces Concentration LOW then HIGH, clears ManaPulse, and drives 50 real
   ticks through DoTurn() -- the same per-tick code the live game runs, not
   a copy of the formula. tools/check_mana_regen_floor.sh reads the two
   logged lines. inc-41kg. */
void Character::ManaFloorProbe()
{
    if (!getenv("INCURSION_MANA_FLOOR_PROBE"))
        return;

    int32 before, after; int16 lvl; int16 i;
    static const char *CASE[2] = {"low","high"};
    static const int8 RANKS[2] = {0,30};

    for (i = 0; i < 2; i++) {
        SkillRanks[SK_CONCENT] = RANKS[i];
        hMana = 0;
        RemoveStati(HELD_MANA);
        uMana = tMana() - (tMana()*40/100);
        ManaPulse = 0;
        lvl = SkillLevel(SK_CONCENT);
        before = cMana();
        for (int16 t = 0; t < 50; t++)
            DoTurn();
        after = cMana();
        Error("MANA_FLOOR_PROBE case=%s skill=%d before=%d after=%d",
            CASE[i], lvl, before, after);
    }
}

/* INCURSION_NATHEAL_PROBE -- the runnable check behind waking natural healing
   (Creature::DoTurn; bd inc-wrfz). For one game hour it sets Turn to each of
   the 300 EV_TURN steps (60 ticks apart) and calls the live DoTurn() once per
   step. Three cases, one Error() line each: no Heal skill, Heal ranks, and
   full HP. tools/check_natural_healing.sh reads them. */
void Character::NatHealProbe()
{
    if (!getenv("INCURSION_NATHEAL_PROBE"))
        return;

    static const char *CASE[3] = {"noheal","heal","full"};
    uint32 oldTurn = theGame->Turn;
    int16 oldHP = cHP;
    int8 oldRanks = SkillRanks[SK_HEAL];
    int16 oldHunger = HasStati(HUNGER) ? GetStatiDur(HUNGER) : -1;
    int16 oldGain[15];
    int16 c, i;
    bool addedHeal = false;
    uint32 hour0 = ((oldTurn / HOUR_TURNS) + 1) * HOUR_TURNS;

    for (i = 0; i < 15; i++)
        oldGain[i] = GainAttr[A_CON][i];

    for (c = 0; c < 3; c++) {
        int32 hpBefore, hpAfter, exBefore = 0, exAfter = 0, X;
        int16 a_hp = A_CON;
        bool one_body = (HasFeat(FT_ONE_BODY_ONE_SOUL) || Attr[A_CON] == 0);
        if (one_body && Mod(A_WIS) > Mod(A_CON))
            a_hp = A_WIS;
        SkillRanks[SK_HEAL] = (c == 1) ? 30 : 0;
        if (c == 1 && !HasSkill(SK_HEAL, true)) {
            GainPermStati(EXTRA_SKILL, NULL, SS_MISC, SK_HEAL, 0, 0);
            addedHeal = true;
        }
        for (i = 0; i < 15; i++)
            GainAttr[A_CON][i] = 0;
        cHP = (c == 2) ? mHP + Attr[A_THP] : 1;
        X = (ChallengeRating() + 3) * Attr[a_hp] * 5;
        if (HasSkill(SK_HEAL, true))
            X += SkillLevel(SK_HEAL) * Attr[a_hp] * 8;
        hpBefore = cHP;
        exBefore = GainAttr[A_CON][ECON_HEAL];
        for (int32 t = 0; t < HOUR_TURNS / 60; t++) {
            theGame->Turn = hour0 + t * 60;
            /* keep hunger CONTENT: SATIATED/HUNGRY abuse CON, which undoes exercise */
            SetStatiDur(HUNGER, -1, NULL, (SATIATED + HUNGRY) / 2);
            DoTurn();
        }
        hpAfter = cHP;
        exAfter = GainAttr[A_CON][ECON_HEAL];
        Error("NATHEAL_PROBE case=%s heal=%d X=%d mHP=%d hpBefore=%d hpAfter=%d exBefore=%d exAfter=%d",
            CASE[c], (int)SkillLevel(SK_HEAL), (int)X, (int)mHP,
            (int)hpBefore, (int)hpAfter, (int)exBefore, (int)exAfter);
    }

    if (addedHeal)
        RemoveStati(EXTRA_SKILL, -1, SK_HEAL);
    SkillRanks[SK_HEAL] = oldRanks;
    for (i = 0; i < 15; i++)
        GainAttr[A_CON][i] = oldGain[i];
    cHP = oldHP;
    if (oldHunger >= 0)
        SetStatiDur(HUNGER, -1, NULL, oldHunger);
    theGame->Turn = oldTurn;
}

/* INCURSION_HUNGER_PROBE -- the runnable check behind the per-turn hunger
   clock (inc-i9q.2). Drives the SAME drain the live update runs,
   Creature::GetHungrier, for 17000 updates (the base drain is 6 hundredths
   of a point per update, so about 1020), and reads the multiplier
   Creature::HungerDrainPercent for each forced input. Inputs are forced
   through Attr[A_SPD] and Abilities[] and restored. One Error() line per
   case; tools/check_hunger_clock.sh reads them. */
void Character::HungerProbe()
{
    if (!getenv("INCURSION_HUNGER_PROBE"))
        return;

    int16 oldSpd, oldHunger; uint8 oldBH, oldFast;
    int32 before, after, t;

    oldSpd = Attr[A_SPD];
    oldBH = Abilities[CA_BURNING_HUNGER];
    oldFast = Abilities[CA_FASTING];
    oldHunger = HasStati(HUNGER) ? GetStatiDur(HUNGER) : -1;
    /* inc-4us6: the character's own, unforced values. */
    Error("HUNGER_PROBE case=live fasting=%d M=%d", (int)AbilityLevel(CA_FASTING), HungerDrainPercent(false));

    /* a. base drain over 17000 turns, driven through the LIVE path: DoTurn()
       itself, not GetHungrier() directly, so disabling the per-turn drain call
       in Creature::DoTurn turns this case red. Attr[A_SPD] is recomputed by
       DoTurn, so it is not forced here; the fixture must have normal speed. */
    Abilities[CA_BURNING_HUNGER] = 0;
    Abilities[CA_FASTING] = 0;
    SetStatiDur(HUNGER,-1,NULL,2890);
    before = GetStatiDur(HUNGER);
    HungerProbeResetCalls();
    for (t = 0; t < 17000; t++)
        DoTurn();
    after = GetStatiDur(HUNGER);
    Error("HUNGER_PROBE case=base before=%d after=%d drop=%d spd=%d M=%d calls=%d",
        before, after, before - after, (int)Attr[A_SPD],
        HungerDrainPercent(false), HungerProbeGetCalls());

    /* b. HungerDrainPercent for each forced input. */
    Attr[A_SPD] = 0;
    Abilities[CA_BURNING_HUNGER] = 0;
    Abilities[CA_FASTING] = 0;
    Error("HUNGER_PROBE case=M name=base M=%d", HungerDrainPercent(false));
    Abilities[CA_BURNING_HUNGER] = 3;
    Error("HUNGER_PROBE case=M name=rank3 M=%d", HungerDrainPercent(false));
    Abilities[CA_BURNING_HUNGER] = 9;
    Error("HUNGER_PROBE case=M name=rank9 M=%d", HungerDrainPercent(false));
    Abilities[CA_BURNING_HUNGER] = 0;
    Attr[A_SPD] = 10;
    Error("HUNGER_PROBE case=M name=spd+10 M=%d", HungerDrainPercent(false));
    Attr[A_SPD] = -4;
    Error("HUNGER_PROBE case=M name=spd-4 M=%d", HungerDrainPercent(false));
    Attr[A_SPD] = 20;
    Error("HUNGER_PROBE case=M name=spd+20 M=%d", HungerDrainPercent(false));
    Attr[A_SPD] = 0;
    Error("HUNGER_PROBE case=M name=healing M=%d", HungerDrainPercent(true));
    Abilities[CA_FASTING] = 1;
    Error("HUNGER_PROBE case=M name=fasting M=%d", HungerDrainPercent(false));

    /* c. Fasting drains less than base over the same 17000 updates. */
    Abilities[CA_BURNING_HUNGER] = 0;
    Attr[A_SPD] = 0;
    Abilities[CA_FASTING] = 1;
    SetStatiDur(HUNGER,-1,NULL,2890);
    before = GetStatiDur(HUNGER);
    for (t = 0; t < 17000; t++)
        GetHungrier(false);
    after = GetStatiDur(HUNGER);
    Error("HUNGER_PROBE case=fasting before=%d after=%d drop=%d",
        before, after, before - after);

    /* c2. inc-i9q.2 phase 3: Slow Metabolism drains less than base over the
       same 17000 updates, awake as well as resting. */
    Abilities[CA_BURNING_HUNGER] = 0;
    Attr[A_SPD] = 0;
    Abilities[CA_FASTING] = 0;
    Abilities[CA_SLOW_METABOLISM] = 1;
    SetStatiDur(HUNGER,-1,NULL,2890);
    before = GetStatiDur(HUNGER);
    for (t = 0; t < 17000; t++)
        GetHungrier(false);
    after = GetStatiDur(HUNGER);
    Abilities[CA_SLOW_METABOLISM] = 0;
    Error("HUNGER_PROBE case=slowmet before=%d after=%d drop=%d",
        before, after, before - after);

    /* d. inc-i9q.2: whenever rest and SpendHours cost hunger by elapsed time.
       Force the same neutral inputs the M cases above use (Burning Hunger off,
       Fasting off, speed neutral) so only the rest factors vary. A raw
       Abilities[] write IS what HasAbility reads for a character
       (Creature.cpp:3172-3174), so no status wrapper is needed. */
    Abilities[CA_BURNING_HUNGER] = 0;
    Attr[A_SPD] = 0;
    Abilities[CA_FASTING] = 0;
    Error("HUNGER_PROBE case=rest name=base pts=%d",
        HungerForTicks(HOUR_TURNS * 8, true));
    Abilities[CA_SLOW_METABOLISM] = 1;
    Error("HUNGER_PROBE case=rest name=slowmet pts=%d",
        HungerForTicks(HOUR_TURNS * 8, true));
    Abilities[CA_SLOW_METABOLISM] = 0;
    Abilities[CA_REVERIE] = 1;
    Error("HUNGER_PROBE case=rest name=reverie pts=%d",
        HungerForTicks(HOUR_TURNS * 8, true));
    Abilities[CA_REVERIE] = 0;
    Abilities[CA_SLOW_METABOLISM] = 1;
    Error("HUNGER_PROBE case=rest name=hours8 pts=%d",
        HungerForTicks(HOUR_TURNS * 8, false));
    Abilities[CA_SLOW_METABOLISM] = 0;

    Attr[A_SPD] = oldSpd;
    Abilities[CA_BURNING_HUNGER] = oldBH;
    Abilities[CA_FASTING] = oldFast;
    if (oldHunger >= 0)
        SetStatiDur(HUNGER,-1,NULL,oldHunger);

    if (getenv("INCURSION_HUNGER_DEATH_PROBE")) {
        SetStatiDur(HUNGER,-1,NULL,0);
        Error("HUNGER_PROBE death before has=%d", (int)HasStati(HUNGER));
        /* HUNGER is a Nature with no effect id (Create.cpp:979 gains it with
           no eID), so Thing::UpdateStati's HUNGER-at-0 branch removes it
           through Stati_RemoveInline, which calls StatiOff with elapsed=false
           and so skips the starvation branch. Take a copy before the removal
           and then drive the elapsed StatiOff explicitly, which is the branch
           that fires the starvation death. */
        Status deathStati = *GetStati(HUNGER);
        /* Player::Death answers OPT_NODEATH and OPT_ELUDE_DEATH with a
           blocking "You die... Die?" prompt, which no key script can answer
           from here. Silence the fixture's escape hatches for the one call so
           the death walks the real code path (F_DELETE set, corpse placed)
           instead of the prompt, and restore them afterwards. */
        int8 savedNodeath = thisp->Options[OPT_NODEATH];
        int8 savedElude  = thisp->Options[OPT_ELUDE_DEATH];
        thisp->Options[OPT_NODEATH] = 0;
        thisp->Options[OPT_ELUDE_DEATH] = 0;
        UpdateStati();
        StatiOff(deathStati, true);
        thisp->Options[OPT_NODEATH] = savedNodeath;
        thisp->Options[OPT_ELUDE_DEATH] = savedElude;
        Error("HUNGER_PROBE death after has=%d dead=%d",
            (int)HasStati(HUNGER), (int)isDead());
        /* The death above is the one measured; put the fixture back on his
           feet so the key script that runs after the probes (which reads the
           character sheet) still has a live character. F_DELETE is what
           isDead() reports. */
        Flags &= ~(F_DELETE | F_INVIS);
    }
}

/* INCURSION_STUDY_PROBE -- reproduction of inc-ngku: Intensive Study
   ("Improve Caster Level") raises AbilityLevel(CA_SPELLCASTING) through
   IntStudy[STUDY_CASTING] (Creature::AbilityLevel) but Player::GainAbility's
   CA_SPELLCASTING slot grant indexes SpellTable by the raw Abilities[ab], so
   no slot follows. lib/help.irh:4076-4086 and src/FeatTab.cpp:507 promise the
   caster-level rise gives higher-level spell slots. Applies the study exactly
   as the level-up case does -- IntStudy[choice]++ followed by the
   RaiseSpellSlotsToChart() call Player::GainFeat now makes for STUDY_CASTING --
   and logs the raw ability, the effective level, the live SpellSlots[], and
   SpellTable at both. One line, so it costs one of Error()'s nine distinct
   messages. Off unless the variable is set. tools/check_study_slots.sh reads
   it. inc-ngku. */
void Character::StudySlotsProbe()
{
    char slots[128], rawchart[128], effchart[128];
    int16 i, raw, eff;
    size_t pos;

    if (!getenv("INCURSION_STUDY_PROBE"))
        return;

    raw = Abilities[CA_SPELLCASTING];
    if (raw < 0) raw = 0;
    if (raw >= 27) raw = 26;
    IntStudy[STUDY_CASTING]++;
    RaiseSpellSlotsToChart();
    eff = AbilityLevel(CA_SPELLCASTING);
    if (eff < 0) eff = 0;
    if (eff >= 27) eff = 26;

    pos = 0;
    for (i = 0; i < 9; i++)
        pos += snprintf(slots + pos, sizeof(slots) - pos, "%s%d",
            i ? "," : "", SpellSlots[i]);
    pos = 0;
    for (i = 0; i < 9; i++)
        pos += snprintf(rawchart + pos, sizeof(rawchart) - pos, "%s%d",
            i ? "," : "", SpellTable[raw][i]);
    pos = 0;
    for (i = 0; i < 9; i++)
        pos += snprintf(effchart + pos, sizeof(effchart) - pos, "%s%d",
            i ? "," : "", SpellTable[eff][i]);

    Error("STUDY_PROBE raw=%d eff=%d slots=%s rawchart=%s effchart=%s",
        raw, eff, slots, rawchart, effchart);
}

/* INCURSION_LEVELUP_PROBE -- the no-study control for inc-ngku. Grants one
   ordinary caster level through the real Player::GainAbility(CA_SPELLCASTING)
   path a level-up takes (src/Create.cpp AddAbilities -> GainAbility), with no
   Intensive Study, and logs the new raw level, the live SpellSlots[] and the
   chart at that level. An ordinary level-up must still equal the chart. One
   line, so it costs one of Error()'s nine distinct messages. Off unless the
   variable is set. inc-ngku. */
void Character::LevelUpSlotsProbe()
{
    char slots[128], chart[128];
    int16 i, lv;
    size_t pos;

    if (!getenv("INCURSION_LEVELUP_PROBE"))
        return;

    GainAbility(CA_SPELLCASTING, 1, 0, SS_CLAS);

    lv = Abilities[CA_SPELLCASTING];
    if (lv < 0) lv = 0;
    if (lv >= 27) lv = 26;

    pos = 0;
    for (i = 0; i < 9; i++)
        pos += snprintf(slots + pos, sizeof(slots) - pos, "%s%d",
            i ? "," : "", SpellSlots[i]);
    pos = 0;
    for (i = 0; i < 9; i++)
        pos += snprintf(chart + pos, sizeof(chart) - pos, "%s%d",
            i ? "," : "", SpellTable[lv][i]);

    Error("LEVELUP_PROBE raw=%d slots=%s chart=%s", lv, slots, chart);
}

void Creature::ThiefXP(rID regID)
{
    bool foundTreasure, foundMon;

    int16 i, mc, percent; 
    Monster *mn, *ml[2048]; 
    Thing *t;
    Container *cn;
    Item *it;

    foundTreasure = false;
    foundMon = false;
    mc = 0;

    if (!isCharacter())
        return;

    for (t=m->FirstThing();t;t=m->NextThing())
    {
        if (t->isItem())
            if (((Item*)t)->GetStatiEID(HOME_REGION) == regID)
            {
                it = (Item*)t;
                if (it->isMagic() || it->isType(T_COIN))
                {
                    foundTreasure = true;
                    if (!it->isKnown(KN_HANDLED))
                        return;
                }
                if (it->isType(T_CONTAIN))
                {
                    cn = (Container*)it;
                    for (it = oItem(cn->Contents);it;it = oItem(it->Next))
                        if (it->isMagic() || it->isType(T_COIN))
                        {
                            foundTreasure = true;
                            if (!it->isKnown(KN_HANDLED))
                                return; /* Untouched Item == Incomplete */
                        }
                }
            }
            if (t->isMonster() && !t->isDead())
                if (t->HasEffStati(HOME_REGION,regID)) {
                    mn = (Monster*)t;
                    if (!t->HasStati(XP_GAINED))
                        foundMon = true;
                    if (mn->ts.hasTargetThing(this))
                        if (!mn->isFriendlyTo(this))
                            return;  /* Aware Monster == Failure */
                    if (mc < 2000)
                        ml[mc++] = mn;            
                }
    }  

    if (foundTreasure && foundMon) {
        IDPrint("You slip out like a thief in the night!", "The <Obj> slips out like a thief in the night!",this);
        percent = (AbilityLevel(CA_THIEF_IN_THE_NIGHT) * 
            100) / max(1,ChallengeRating());
        for (i=0;i!=mc;i++)
            KillXP(ml[i],percent);
    }
}

#define CG_LIMIT 50

bool Player::ChooseGod(bool required) {
    int i = 0, q;
    rID GodList[CG_LIMIT], xID;
    bool pally = false;
    String desc;
    bool worthy;

    i = 0;
    /* First look to the class for a restricted list of allowed gods, and if
       that doesn't exist, find and create a list of all gods in any module. */
    if (!TCLASS(ClassID[0])->GetList(ALLOWED_GODS, GodList, CG_LIMIT - 1)) {
        for (q = 0; q != MAX_MODULES && i < CG_LIMIT - 1; q++)
            if (theGame->Modules[q]) {
                rID xID = xID = theGame->Modules[q]->GodID(0);
                rID endID = xID + theGame->Modules[q]->szGod;
                for (; xID != endID; xID++) {
                    GodList[i++] = xID;
                    if (i == CG_LIMIT - 1)
                        break;
                }
            }
        GodList[i] = 0;
    }

RepeatGod:
    CreationPickList godPicks;
    for (i = 0; GodList[i]; i++) {
        xID = GodList[i];

        SetSilence();
        worthy = isWorthyOf(xID, true);
        UnsetSilence();
        if (!worthy)
            continue;

        Candidates[i] = xID;
        desc = DESC(xID);
        for (int d = 0; d < 6; d++) {
            if (TGOD(xID)->Domains[d])
                desc += Format("\n\n%s", (const char*)
                TDOM(TGOD(xID)->Domains[d])->Describe());
        }
        MyTerm->LOption(NAME(xID), i, desc);
        godPicks.Add(NAME(xID), i);
    }

    if (!i)
        Fatal("No suitable God to choose from among the loaded resources!");

    int flags = MENU_3COLS | MENU_DESC | MENU_ESC;
    i = (int)SourcedPick(CK_GOD, godPicks, [&]() { return (int32)MyTerm->LMenu(flags, "<15>Choose a God:",
        thisp->MyTerm->GetMode() == MO_CREATE ? WIN_CREATION :
        WIN_SCREEN, "help::domains"); });

    if (i == -1 && required && CreationSourceNow()->CanBackUp()) {
        if (AbandonCreation())
            return false;
        CreationSourceNow()->PopResponse(this);
        goto RepeatGod;
    }

    if (i >= 0)
        GodID = Candidates[i];

    setGodFlags(GodID, GS_INVOLVED);
    return true;
}

int16 TotalClassLevels(rID clID) {
    int16 tl;
    tl = (int16)TCLASS(clID)->GetConst(TOTAL_CLASS_LEVELS);
    if (tl)
        return tl;
    return TCLASS(clID)->HasFlag(CF_PRESTIGE) ? 10 : 20;
}

void Player::AdvanceLevel() {
    CensusWindow censusWindow("AdvanceLevel");
    int16 c,i, j; TClass *tc;
    CREATION_TRIPWIRE_PROBE_RANDOM("random-advance");
    if (TotalLevel() >= MAX_CHAR_LEVEL) {
        IPrint(Format("The maximum character level in this version of Incursion is %d.",MAX_CHAR_LEVEL));
        return;
    }

    if (ClassID[1] && Level[0]) {
        CreationPickList advClasses;
        MyTerm->LOption(NAME(ClassID[0]),0);
        advClasses.Add(NAME(ClassID[0]), 0);
        MyTerm->LOption(NAME(ClassID[1]),1);
        advClasses.Add(NAME(ClassID[1]), 1);
        if(ClassID[2]) {
            MyTerm->LOption(NAME(ClassID[2]),2);
            advClasses.Add(NAME(ClassID[2]), 2);
        }

        c = (int16)SourcedPick(CK_LEVEL_CLASS, advClasses, [&]() { return (int32)MyTerm->LMenu(MENU_3COLS | (TotalLevel() ? MENU_ESC : 0) | MENU_BORDER,
            "Which class do you wish to advance in?",WIN_MENUBOX,"help::chargen,C"); });
        if (c == -1)
            return; 
    } else
        c = 0;

    tc = TCLASS(ClassID[c]);

    if (TotalLevel() > 1) {
        if (LevelAs(ClassID[c]) >= TotalClassLevels(ClassID[c])) {
            IPrint("The <res> class only has <Num> levels. You must choose a "
                "different class to continue to advance.", ClassID[c],
                TotalClassLevels(ClassID[c]));
            return;
        }

        if (tc->HasFlag(CF_PALADIN) && isFallenPaladin) {
            IPrint("You have fallen. You may advance no farther as a paladin.");
            return;
        }

        if (tc->HasFlag(CF_RELIGIOUS) && !GodID) {
            IPrint("You must have a suitable god to advance in that class.");
            return;
        }

        uint16 align; bool bad_align;
        align = GetStatiVal(ALIGNMENT);
        bad_align = false;
        if (tc->HasFlag(CF_LAWFUL) && !(align & AL_LAWFUL)) 
            bad_align = true;
        if (tc->HasFlag(CF_CHAOTIC) && !(align & AL_CHAOTIC)) 
            bad_align = true;
        if (tc->HasFlag(CF_EVIL) && !(align & AL_EVIL)) 
            bad_align = true;
        if (tc->HasFlag(CF_GOOD) && !(align & AL_GOOD)) 
            bad_align = true;

        if (tc->HasFlag(CF_NONLAWFUL) && (align & AL_LAWFUL)) 
            bad_align = true;
        if (tc->HasFlag(CF_NONCHAOTIC) && (align & AL_CHAOTIC)) 
            bad_align = true;
        if (tc->HasFlag(CF_NONEVIL) && (align & AL_EVIL)) 
            bad_align = true;
        if (tc->HasFlag(CF_NONGOOD) && (align & AL_GOOD)) 
            bad_align = true;

        if (bad_align) {
            IPrint("You do not meet the alignment requirements of that class.");
            return;
        }

        rID GodList[CG_LIMIT];
        if (tc->GetList(ALLOWED_GODS, GodList, CG_LIMIT-1) && GodID) {
            for (int n=0;GodList[n];n++)
                if (GodList[n] == GodID)
                    goto GodIsOkay;
            IPrint("You cannot advance as a <Res> because <Res> is not a <Res> god.", ClassID[c], GodID, ClassID[c]);
            return;
GodIsOkay:;
        }
    }

    Level[c]++;
    Proficiencies |= tc->Proficiencies;


    if (Opt(OPT_ATTR_ON_LEVEL) && 
        ((TotalLevel() % 4 == 0) && (TotalLevel() >= 4))) {
            int16 MaxBonus, CurrBonus, foundOne = 0;
            static const char*AttrNames[] = { "Strength", "Dexterity", "Constitution", "Intelligence", "Wisdom", "Charisma", "Luck" };
            CreationPickList bonusAttrs;
            MaxBonus = 5 + AbilityLevel(CA_INHERANT_POTENTIAL);
            for (i=A_STR; i<= A_LUC; i++) {
                CurrBonus = SumStatiMag(ADJUST_INH,i);
                if (CurrBonus < MaxBonus) {
                    MyTerm->LOption(AttrNames[i],i);
                    bonusAttrs.Add(AttrNames[i], i);
                    foundOne = 1; 
                } 
            } 
            if (foundOne) {
                i = (int16)SourcedPick(CK_LEVEL_ATTR, bonusAttrs, [&]() { return (int32)MyTerm->LMenu(MENU_2COLS,"-- Gain A Bonus To Which Attribute --"); });
                GainInherentBonus(i,1,true); 
                CalcValues(); 
            }
    }

    {
        EventInfo xe;
        xe.Clear();
        xe.Event = PRE(EV_ADVANCE);
        xe.eID = ClassID[c];
        xe.EActor = this;
        RES(RaceID)->Event(xe,RaceID);
        RES(ClassID[c])->Event(xe,ClassID[c]);

        if (GodID)
            RES(GodID)->Event(xe,ClassID[c]);

        StatiIterNature(this,HAS_DOMAIN)
            RES(S->eID)->Event(xe,ClassID[c]);
        StatiIterEnd(this)
    }

    /* In this order so human wizards can choose a metamagic feat
    as their bonus human feat at 1st level. */
    AddAbilities(ClassID[c],Level[c]);
    AddAbilities(RaceID,TotalLevel());
    /* Rebuilt from the class levels, so it does not matter which order the
       levels were taken in. See CorrectStackedAbilities above. */
    CorrectStackedAbilities();
    CalcValues(); // For Attribute-based feat prereqs

#if 0
    // ww: give feats for following favoured classes, rather than an xp
    // penalty for avoiding them, as per the Conan d20 game
    // fjm: see TABLES.CPP for my rationale for removing this.
    if (Opt(OPT_FAVOURED_CLASS) == 1) { 
        int16 racialLevels = 0;
        for (i=0;i<3;i++) 
            if (ClassID[i] && 
                (ClassID[i] == TRACE(RaceID)->FavouredClass[0] ||
                ClassID[i] == TRACE(RaceID)->FavouredClass[1] ||
                ClassID[i] == TRACE(RaceID)->FavouredClass[2] ||
                HasAbility(CA_VERSATILITY)))
                racialLevels += Level[i];
        if ((racialLevels + 1) % 3 == 0) {
            GainFeat(FT_FULL_LIST);
            CalcValues(); 
        }
    }
#endif 

    {
        EventInfo xe;
        xe.Clear();
        xe.Event = EV_ADVANCE;
        xe.eID = ClassID[c];
        xe.EActor = this;
        RES(RaceID)->Event(xe,RaceID);
        RES(ClassID[c])->Event(xe,ClassID[c]);

        if (LevelAs(ClassID[c]) == 1) {
            rID spList[32];
            if (TCLASS(ClassID[c])->GetList(SPECIALTY_SPELLS, spList, 31)) {
                int32 nSpells = 0;
                while (nSpells < 31 && spList[nSpells])
                    nSpells++;
                if (nSpells >= 18) {
                    int16 school = GetStatiVal(SPECIALTY_SCHOOL);
                    if (school >= 0 && school <= 8) {
                        GainSpell(spList[school*2], SP_KNOWN|SP_ARCANE);
                        GainSpell(spList[school*2+1], SP_KNOWN|SP_ARCANE);
                    }
                }
            }
        }

        if (GodID)
            RES(GodID)->Event(xe,ClassID[c]);

        StatiIterNature(this,HAS_DOMAIN)
            RES(S->eID)->Event(xe,ClassID[c]);
        StatiIterEnd(this)
    }

    /* Moved after EV_ADVANCE so that War domain Shield Prof will
    count for the prereqs of your first two feats. */
    if ((TotalLevel() % 3 == 0) || (TotalLevel() == 1)) {
        GainFeat(FT_FULL_LIST);
        CalcValues(); 
    }

    /* Let's try out a 2nd feat at 1st level. */
    if (TotalLevel() == 1)
        GainFeat(FT_FULL_LIST);


    if (Level[c] == 1)                           
        for(i=0;i!=40 && tc->Skills[i];i++)
            Feats[tc->Skills[i]/8] |= 1 << (tc->Skills[i]%8);
    if (TotalLevel() == 1) {
        for(i=0;i!=12 && TRACE(RaceID)->Skills[i];i++)
            Feats[TRACE(RaceID)->Skills[i]/8] |= 1 << (TRACE(RaceID)->Skills[i]%8);
    }  

    tStoryPluses = AbilityLevel(CA_STORYCRAFT);


    /* ww: rather than just "random" or "full" hp, allow "half" (which is
    * no more powerful than "random" on average, but not in fact random)
    */
    int16 HD = tc->HitDie;

    /* Thaumaturges get d8's instead of d4's */
    if (HasEffStati(SPECIALTY_SCHOOL,ClassID[c],7/*SC_THA*/))
        HD = 8;

    /* The value each level keeps, whether the option fixed it or the die
       rolled it, is the decision; the clamp stays in the roll. */
    hpRolls[c][Level[c]-1] = (int8)SourcedRoll(CK_HP_ROLL, [&]() -> int32 {
        switch (Opt(OPT_MAX_HP)) {
          case 1: /* half */ return (int8)(HD / 2);
          case 2: /* full */ return (int8)HD;
          default: /* no */
              return (int8)max(random(HD)+1,(HD/2));
        }
    }, NAME(ClassID[c]), CreationRange(1, max(1, (int)HD)));

    manaRolls[c][Level[c]-1] = (int8)SourcedRoll(CK_MANA_ROLL, [&]() -> int32 {
        switch (Opt(OPT_MAX_MANA)) {
          case 1: /* half */ return tc->ManaDie / 2;
          case 2: /* full */ return tc->ManaDie;
          default: /* no */
              return max(random(tc->ManaDie)+1,(tc->ManaDie/2));
        }
    }, NAME(ClassID[c]), CreationRange(0, max(1, (int)tc->ManaDie)));

    for (i=0;GodIDList[i];i++)
        if (j = (int16)TGOD(GodIDList[i])->GetConst(LEVEL_BLEEDOFF))
            FavPenalty[theGame->GodNum(GodIDList[i])] = max(0,FavPenalty[theGame->GodNum(GodIDList[i])] - j);

    CalcValues();

    {
        EventInfo xe;
        xe.Clear();
        xe.Event = POST(EV_ADVANCE);
        xe.eID = ClassID[c];
        xe.EActor = this;
        RES(RaceID)->Event(xe,RaceID);
        RES(ClassID[c])->Event(xe,ClassID[c]);

        if (GodID)
            RES(GodID)->Event(xe,ClassID[c]);

        StatiIterNature(this,HAS_DOMAIN)
            RES(S->eID)->Event(xe,ClassID[c]);
        StatiIterEnd(this)
    }

    UpdateTattoos();

    if (TotalLevel() >= 5)
        DisableReincarnation();

    if (isPlayer())
        thisp->statiChanged = true;

    /* inc-e46n: on level-up, give every follower a chance to spend its kill
       tally on the next skill rung, now that SK_SENESCHAL and the pools may
       have grown. */
    if (m) {
        Creature *c; int32 fi;
        MapIterate(m, c, fi)
            if (c->isMonster() && c->ts.isLeader(this))
                ((Monster *)c)->SeneschalPromote(this);
    }
}

// TODO(unreliable-code): Verify that the loss of abilities in a Paladin-fall is correct.
void Character::PaladinFall() {
    int16 lev;
    lev = LevelAs(FIND("Paladin"));
    IPrint("<1>You experience a wrenching, soul-destroying sense of loss: you are no longer a paladin.<7>");
    AddJournalEntry("You experience a wrenching, soul-destroying sense of loss: you are no longer a paladin.");
    isFallenPaladin = true;

    Abilities[CA_SACRED_MOUNT] = 0;
    Abilities[CA_DIVINE_GRACE] = 0;
    Abilities[CA_LAY_ON_HANDS] = 0;
    Abilities[CA_AURA_OF_VALOUR] = 0;

    Spells[theGame->SpellNum(FIND("Mount"))] &= ~(SP_INNATE);
    Spells[theGame->SpellNum(FIND("Cure Disease"))] &= ~(SP_INNATE);
    Spells[theGame->SpellNum(FIND("Magic Circle vs. Evil"))] &= ~(SP_INNATE);
    Spells[theGame->SpellNum(FIND("Protection from Evil"))] &= ~(SP_INNATE);
    Spells[theGame->SpellNum(FIND("Detect Evil"))] &= ~(SP_INNATE);

    if (lev >= 3)
        Abilities[CA_TURNING] -= (lev-2);
    RemoveEffStati(FIND("Paladin"));

    if (isPlayer())
        thisp->statiChanged = true;

}

// TODO(unimplemented): Paladin atonement.
void Character::PaladinAtone() {
}

/* inc-1xr3: the Strength a weapon needs to be used proficiently. WepSkill and
   CheckWeapon both ask it, so the prompt and the play rule cannot differ. */
static int16 WeaponMinStr(rID wID) {
    int16 mstr = 5;
    if (TITEM(wID)->HasFlag(WT_STR1))
        mstr += 8;
    if (TITEM(wID)->HasFlag(WT_STR2))
        mstr += 4;
    if (TITEM(wID)->HasFlag(WT_STR3))
        mstr += 2;
    return mstr;
}

inline bool CheckWeapon(Player *p, rID wID) {
    /* Inv.cpp refuses to wield a weapon of this size at all (the same test). */
    if (p->GetAttr(A_SIZ) + 1 < TITEM(wID)->Size)
        if (!SourcedPick(CK_WEAPON_UNFIT_CONFIRM, YesNoList(), [&]() {
                return p->yn("That weapon is too large for you normally; you will not be able to wield it. Continue?") ? 1 : 0; }, "size"))
            return false;

    {
        int16 mstr = WeaponMinStr(wID);
        /* WepSkill returns WS_NOT_PROF here; Values.cpp applies the penalties. */
        if (p->GetAttr(A_STR) < mstr && mstr > 5)
            if (!SourcedPick(CK_WEAPON_UNFIT_CONFIRM, YesNoList(), [&]() {
                    return p->yn(Format("You lack that weapon's Minimum Strength (%d). You will not be proficient with it: %d to hit and %d to speed. Continue?",
                        mstr, -NOT_PROF_HIT_PENALTY, -NOT_PROF_SPD_PENALTY)) ? 1 : 0; }, "strength"))
                return false;
    }

    return true;
}

void Player::GainFeat(int16 feat, int32 param) {
    int16 *list; const char*title; String desc;
    int16 i,lv,q,j; int8 Win; int16 ofeat = feat;
    bool OneFeat, Found; rID wID, endID;
    String chooseWeaponStr, name; 
    CreationPickList pl;
    static bool showAll = false; 
    bool bardic = false; 
    bool focusToggle = false;

Restart:
    Win = MyTerm->GetMode() == MO_CREATE ? WIN_CREATION : WIN_MENUBOX;
    //Win = WIN_SCREEN; 
    OneFeat = false;

    if (feat >= FT_FIRST && !IsSkill(feat))
        goto SelectedFeat;

    switch(ofeat) {
    case FT_WIZARD_LIST: 
        title = "Choose a bonus metamagic Feat:";
        break;
    case FT_WARRIOR_LIST: 
        title = "Advancing as a Warrior, choose a Warrior Feat:";
        break;
        /*
        case FT_RANGER_LIST: list = RangerFeats;
        title = "Choose a feats from the Ranger bonus feat list:";
        break;
        case FT_ROGUE_LIST: list = NULL;
        title = "Choose a feat from this list for high-level Rogues:";
        break;
        case FT_MONK_LIST: list = MonkFeats;
        title = "Choose a martial arts Feat from this list:";
        break;
        */
    case FT_BARD_LIST: list = NULL; bardic = true; 
        title = "Choose any feat without another feat as prerequisite:"; 
        break;
    case FT_FULL_LIST:
    default:
        list = NULL;
        title = "Choose a feat; the following are available:";
        break;
    }

pick_again: 
    pl.Clear();
    {
        extern bool FeatUnimplemented(int16 ft);
        extern const char * FeatName(int16 ft);
        extern String & DescribeFeat(int16 ft); 

        for(i=FT_FIRST;i!=FT_LAST;i++) 
            if (/*!FeatUnimplemented(i)*/1) {
                for (j=0;FeatInfo[j].feat;j++)
                    if (FeatInfo[j].feat == i)
                        goto FoundFeat;
                continue;
FoundFeat: 
                /* is it on our list, if any? */
                bool onList;
                onList = false;
                switch (ofeat) {
                case FT_WIZARD_LIST:
                    if (FeatInfo[j].flags & (FF_META|FF_WIZARD))
                        onList = true;
                    break;
                case FT_WARRIOR_LIST:
                    if (FeatInfo[j].flags & (FF_WARRIOR))
                        onList = true; 
                    break;
                case FT_BARD_LIST:
                    onList = true;
                    bardic = true;
                    break;
                default:
                    onList = true;
                    break;
                }

                if (!onList) continue; 
                bool prereq = FeatPrereq(i,bardic); 
                bool unimp  = FeatUnimplemented(i);
                if (prereq || showAll) {
                    name = XPrint(Format("<%d>%s<7>",
                        unimp ? RED : (prereq ? YELLOW : SHADOW), 
                        FeatName(i)));
                    MyTerm->LOption( name , i, DescribeFeat(i), 2 - (2*prereq));
                } 
                if (prereq) { OneFeat = true; pl.Add(FeatName(i), i); } 
            } 
    }
    if (!showAll) 
        MyTerm->LOption("(Show All Feats)",-1,"Show all feats, even those you do not currently have the prerequisites for. This can be useful for planning out your character development.",1);
    else
        MyTerm->LOption("(Hide Unavailable Feats)",-1,"Hide all feats for which you do not currently have the prerequisites. This removes clutter.",1);

    if (!OneFeat) /* No Feats on list available! */
        return;

    /* The toggle row (-1) and an unavailable feat are not on the list, so only
       the feat that is kept is recorded. */
    feat = (int16)SourcedPick(CK_FEAT, pl, [&]() { return (int32)MyTerm->LMenu(MENU_SORTED|MENU_3COLS|MENU_DESC|(Win == WIN_MENUBOX ? MENU_BORDER : 0),title,Win,"help::feats",focusToggle ? -1 : 0); });
    focusToggle = false;
    if (feat == -1) {
        showAll = !showAll;
        focusToggle = true;
        goto pick_again;
    } 

    if (!FeatPrereq(feat)) {
        if (FeatUnimplemented(feat))
            MyTerm->Box("That feat isn't implemented (or isn't working correctly) in this version of Incursion. Please select another.");
        else
            MyTerm->Box("You do not have the prerequisites for that feat. Please select another.");
        goto pick_again; 
    } 

SelectedFeat:
    if (feat != FT_WEAPON_PROFICIENCY || OneFeat)
        Feats[feat/8] |= 1 << (feat%8);

//ChooseParam:
    switch(feat) {
    case FT_LION_HEART:
        GainPermStati(SAVE_BONUS,NULL,SS_MISC,SN_FEAR,+2);
        break;
    case FT_SKILL_FOCUS:
        if (param) 
            i = (int16)param;
        else {
            Found = false;
            pl.Clear();
            for(int k=1;k!=SK_COUNT;k++) {
                i = SkillByIndex(k);
                if (SkillInfo[k].imp) {
                    bool taken; taken = false;
                    StatiIterNature(this, SKILL_BONUS)
                        if (S->Val == i && S->Source == SS_PERM)
                            taken = true;
                    StatiIterEnd(this)
                        if (taken)
                            continue;
                    if (!SkillInfo[k].name)
                        continue;
                    MyTerm->LOption(SkillInfo[k].name,i,
                        DescribeSkill(SkillInfo[k].sk));
                    pl.Add(SkillInfo[k].name, i);
                    Found = true; 
                }
            }
                if (!Found) {
                    if (ofeat != feat)
                        feat = ofeat; 
                    else
                        feat = FT_FULL_LIST;
                    goto Restart; 
                }
                i = (int16)SourcedPick(CK_SKILL_FOCUS, pl, [&]() { return (int32)MyTerm->LMenu(MENU_SORTED|MENU_3COLS|MENU_DESC|MENU_BORDER,
                    "Choose a skill:",WIN_MENUBOX,"help::skills"); });
        }
        GainPermStati(SKILL_BONUS,this,SS_PERM,i,2,0);
        break;
    case FT_NATURAL_APTITUDE:
        if (param) 
            i = (int16)param;
        else {
            Found = false;
            pl.Clear();
            for(int k=0;k!=SK_COUNT;k++) {
                i = SkillByIndex(k);
                if (!HasSkill(i))                
                    if (SkillInfo[k].name && SkillInfo[k].imp)
                        if (!HasStati(EXTRA_SKILL,i)) {
                            MyTerm->LOption(SkillInfo[k].name,i,DescribeSkill(SkillInfo[k].sk));
                            pl.Add(SkillInfo[k].name, i);
                            Found = true;
                        }
            }
            if (!Found) {
                if (ofeat != feat)
                    feat = ofeat; 
                else
                    feat = FT_FULL_LIST;
                goto Restart; 
            }
            i = (int16)SourcedPick(CK_NATURAL_APTITUDE, pl, [&]() { return (int32)MyTerm->LMenu(MENU_SORTED|MENU_3COLS|MENU_BORDER|MENU_DESC,"Choose a skill:",WIN_MENUBOX,"help::skills"); });
        }
        GainPermStati(EXTRA_SKILL,NULL,SS_CLAS,i,0,0);
        break;
    case FT_INTENSIVE_STUDY:
        uint16 eli, choice;
        eli = getEligableStudies();
        for (i=0;Studies[i][0];i++)
            if (eli == XBIT(Studies[i][0])) {
                choice = Studies[i][0];
                goto ChosenStudy;
            }
            if (eli == XBIT(STUDY_BAB)) {
                choice = STUDY_BAB;
                goto ChosenStudy;
            }
            pl.Clear();
            for (i=0;StudyNames[i].Val;i++)
                if (eli & XBIT(StudyNames[i].Val)) {
                    MyTerm->LOption(StudyNames[i].Text, StudyNames[i].Val);
                    pl.Add(StudyNames[i].Text, StudyNames[i].Val);
                }
            choice = (uint16)SourcedPick(CK_STUDY_AREA, pl, [&]() { return (int32)MyTerm->LMenu(MENU_SORTED|MENU_BORDER,"Choose an area to improve:",WIN_MENUBOX); });
ChosenStudy:
            IntStudy[choice]++;
            if (choice == STUDY_CASTING)
                RaiseSpellSlotsToChart();
            tStoryPluses = AbilityLevel(CA_STORYCRAFT);
            break;
    case FT_SCHOOL_FOCUS:
        if (param)
            i = (int16)param;
        else {
            /* upstream: the schools already focused on, as one bitmask.
               These nine guards asked HasEffStati(SCHOOL_FOCUS,SC_x), whose
               second argument is a RESOURCE ID matched against the stati's
               eID; the feat stores no eID and files the school in Mag
               (below), so every guard was false forever and the menu offered
               a school the character already held. School Focus is
               FF_MULTIPLE for DIFFERENT schools, and a duplicate is worth
               nothing, because the reader in getSpellDC assigns +2 rather
               than adding it -- so the feat slot was simply lost. The defect
               is upstream's and not the port's: a plain C++ argument
               mismatch against a shared stati layout, which misbehaves
               identically on Win32 with the original typedefs and compiler.
               Observed, inc-q1ei, not sent. */
            int16 focused; focused = 0;
            pl.Clear();
            StatiIterNature(this, SCHOOL_FOCUS)
                focused |= S->Mag;
            StatiIterEnd(this)
            if (!(focused & SC_ABJ)) {
                MyTerm->LOption("Abjuration",SC_ABJ);
                pl.Add("Abjuration", SC_ABJ);
            }
            if (!(focused & SC_ARC)) {
                MyTerm->LOption("Arcana",SC_ARC);
                pl.Add("Arcana", SC_ARC);
            }
            if (!(focused & SC_DIV)) {
                MyTerm->LOption("Divination",SC_DIV);
                pl.Add("Divination", SC_DIV);
            }
            if (!(focused & SC_ENC)) {
                MyTerm->LOption("Enchantment",SC_ENC);
                pl.Add("Enchantment", SC_ENC);
            }
            if (!(focused & SC_EVO)) {
                MyTerm->LOption("Evocation",SC_EVO);
                pl.Add("Evocation", SC_EVO);
            }
            if (!(focused & SC_ILL)) {
                MyTerm->LOption("Illusion",SC_ILL);
                pl.Add("Illusion", SC_ILL);
            }
            if (!((focused & SC_NEC) || isMType(MA_ELF))) {
                MyTerm->LOption("Necromancy",SC_NEC);
                pl.Add("Necromancy", SC_NEC);
            }
            if (!(focused & SC_THA)) {
                MyTerm->LOption("Thaumaturgy",SC_THA);
                pl.Add("Thaumaturgy", SC_THA);
            }
            if (!(focused & SC_WEA)) {
                MyTerm->LOption("Weavecraft",SC_WEA);
                pl.Add("Weavecraft", SC_WEA);
            }
            i = (int16)SourcedPick(CK_SCHOOL_FOCUS, pl, [&]() { return (int32)MyTerm->LMenu(MENU_3COLS|MENU_BORDER,"Choose a focus school:",
                WIN_MENUBOX,"help::magic,SC"); });
        }
        GainPermStati(SCHOOL_FOCUS,NULL,SS_MISC,0,i,0);
        break;

    case FT_INHERANT_SPELL:
        if (isPlayer())
            thisp->ChooseInherentSpell();
        break;

    case FT_LUCUBRATION:
        if (isPlayer())
            thisp->ChooseLucubrationBook();
        break;

#if 0
    case FT_WILD_SHAPE_TYPE: 
        if (param)
            i = param;
        else {
            int16 poss[] = { 
                MA_GIANT,
                MA_ABERRATION,
                MA_MYTHIC,
                MA_TROLL,
                MA_HOMINID,
                MA_OOZE, 
                MA_FAERIE,
                MA_NAGA,
                0
            };
            for (i=0;poss[i];i++) {
                if (!HasStati(ADDITIONAL_WILD_SHAPE_MA_TYPE,poss[i])) {
                    desc = ""; 
                    for (int modIdx = 0; modIdx < 1; modIdx++) {
                        Module *mod = theGame->Modules[modIdx];
                        for (int idx = 0; idx < mod->szMon; idx++) {
                            if (!(mod->QMon[idx].isMType(poss[i])))
                                continue;
                            if (mod->QMon[idx].HasFlag(M_NOGEN))
                                continue;

							uint32 gid = GLYPH_ID_VALUE(mod->QMon[idx].Image);
                            int32 color = -(int32)GLYPH_COLOUR_VALUE(mod->QMon[idx].Image);
                            if (color == BLACK) color = -SHADOW;
                            desc += Format("%c%s (%c%c%c%c%c, CR %d, HD %d). ",
								-GREY, (const char*)(RES(idx)->GetName(0).Capitalize()),
								color, LITERAL_CHAR, LITERAL_CHAR1(gid), LITERAL_CHAR2(gid), -GREY,
                                mod->QMon[idx].CR,
                                mod->QMon[idx].HitDice);
                        }
                    } 
                    if (desc.GetLength())
                        MyTerm->LOption(Pluralize(Lookup(MTypeNames,poss[i])),
                        poss[i],desc,0);
                }
            }
            i = MyTerm->LMenu(MENU_3COLS|MENU_DESC|MENU_BORDER,
                "Choose a Wild Shape type:", WIN_MENUBOX);
        }
        GainPermStati(ADDITIONAL_WILD_SHAPE_MA_TYPE,NULL,SS_PERM,i,0,0);
        break;
#endif


    case FT_IMPROVED_CRIT:
        if (param)
            wID = param;
        else {
            Found = false;
ImpCritChoice:
            pl.Clear();
            for (q=0;q!=MAX_MODULES;q++)
                if (theGame->Modules[q]) {
                    wID = theGame->Modules[q]->ItemID(0);
                    endID = wID + theGame->Modules[q]->szItm;
                    for(;wID!=endID;wID++)
                        if (TITEM(wID)->IType == T_WEAPON || TITEM(wID)->IType == T_BOW)
                            if (WepSkill(wID,true) >= WS_PROFICIENT) { 
                                Item * i = Item::Create(wID); 
                                Weapon * w = (Weapon *)i; 
                                if (TITEM(wID)->HasFlag(IT_NOGEN))
                                    name = Format("(%s)",NAME(wID));
                                else
                                    name = NAME(wID);
                                MyTerm->LOption(name,wID,w->Describe(this),TITEM(wID)->HasFlag(IT_NOGEN));
                                pl.Add(CreationFullName(wID).c_str(), (int32)wID);
                                RemoveStatiFrom(w); 
                                delete i; 
                                Found = true; 
                            }
                }
                if (!Found) {
                    if (ofeat != feat)
                        feat = ofeat; 
                    else
                        feat = FT_FULL_LIST;
                    goto Restart; 
                }
                wID = (rID)SourcedPick(CK_IMPCRIT_WEAPON, pl, [&]() { return (int32)MyTerm->LMenu(MENU_SORTED|MENU_3COLS|MENU_DESC|MENU_BORDER,
                    "Choose a Weapon for Improved Critical:",WIN_MENUBOX); });
                if (!CheckWeapon(this,wID))
                    goto ImpCritChoice;
        }
        GainPermStati(IMP_CRIT,NULL,SS_CLAS,0,0,wID);
        break;
    case FT_WEAPON_PROFICIENCY:
        lv = WS_PROFICIENT;
        chooseWeaponStr = "Train in which Weapon:";
        goto ChooseWeapon;
    case FT_WEAPON_FOCUS:
        lv = WS_FOCUSED;
        chooseWeaponStr = "Focus on which Weapon:";
        goto ChooseWeapon;
    case FT_WEAPON_SPECIALIST:
        lv = WS_SPECIALIST;
        chooseWeaponStr = "Specialize in which Weapon:";
        goto ChooseWeapon;
    case FT_WEAPON_MASTERY:
        lv = WS_MASTERY;
        chooseWeaponStr = "Master which Weapon:";
        goto ChooseWeapon;
    case FT_WEAPON_HIGH_MASTERY:
        lv = WS_HIGH_MASTERY;
        chooseWeaponStr = "High Mastery in which Weapon:";
        goto ChooseWeapon;
    case FT_WEAPON_GRAND_MASTERY:
        lv = WS_GRAND_MASTERY;
        chooseWeaponStr = "Grand Mastery in which Weapon:";
        goto ChooseWeapon;

ChooseWeapon:
        if (param)
            wID = param;
        else {
            Found = false;
            pl.Clear();
            for (q=0;q!=MAX_MODULES;q++)
                if (theGame->Modules[q]) {
                    wID = theGame->Modules[q]->ItemID(0);
                    endID = wID + theGame->Modules[q]->szItm;
                    for(;wID!=endID;wID++)
                        if (TITEM(wID)->IType == T_WEAPON || TITEM(wID)->IType == T_BOW)
                            if (WepSkill(wID,true) == lv-1)
                                if (lv != WS_PROFICIENT || !(TITEM(wID)->Group & WG_EXOTIC)) { 
                                    Item * i = Item::Create(wID); 
                                    Weapon * w = (Weapon *)i; 
                                    /* ww: for the purposes of this list, pretend that
                                    * you are one level better than you really are! */
                                    GainPermStati(WEP_SKILL,w,SS_MISC,lv,-1,wID);
                                    // GainTempStati(WEP_SKILL,NULL,1,SS_ONCE,lv,0,wID);
                                    if (TITEM(wID)->HasFlag(IT_NOGEN))
                                        name = Format("(%s)",NAME(wID));
                                    else
                                        name = NAME(wID);
                                    MyTerm->LOption(name,wID,w->Describe(this),TITEM(wID)->HasFlag(IT_NOGEN));
                                    pl.Add(CreationFullName(wID).c_str(), (int32)wID);
                                    RemoveStatiFrom(w); 
                                    delete i; 
                                    Found = true; 
                                }
                }
                if (!Found) {
                    if (ofeat != feat)
                        feat = ofeat; 
                    else
                        feat = FT_FULL_LIST;
                    goto Restart; 
                }
                wID = (rID)SourcedPick(CK_FEAT_WEAPON, pl, [&]() { return (int32)MyTerm->LMenu(MENU_SORTED|MENU_3COLS|MENU_DESC|MENU_BORDER,
                    chooseWeaponStr,WIN_MENUBOX); });
                if (!CheckWeapon(this,wID))
                    goto ChooseWeapon;
        }
        if (HasEffStati(WEP_SKILL,wID))
            SetEffStatiVal(WEP_SKILL,wID,lv);
        else
            GainPermStati(WEP_SKILL,NULL,SS_CLAS,lv,0,wID);
        break;
    case FT_EXOTIC_WEAPON:
        lv = WS_PROFICIENT;
        if (param) 
            wID = param;
        else {
ChooseExotic:
            Found = false;
            pl.Clear();
            for (q=0;q!=MAX_MODULES;q++)
                if (theGame->Modules[q]) {
                    wID = theGame->Modules[q]->ItemID(0);
                    endID = wID + theGame->Modules[q]->szItm;
                    for(;wID!=endID;wID++)
                        if (TITEM(wID)->IType == T_WEAPON || TITEM(wID)->IType == T_BOW)
                            if (TITEM(wID)->Group & WG_EXOTIC)
                                if (WepSkill(wID,true) == WS_NOT_PROF)
                                    if ((TITEM(wID)->Group & (~WG_EXOTIC) & Proficiencies) ||
                                        (TITEM(wID)->Group == WG_EXOTIC))
                                    { 
                                        Item * i = Item::Create(wID); 
                                        Weapon * w = (Weapon *)i; 
                                        /* ww: for the purposes of this list, pretend that
                                        * you are one level better than you really are! */
                                        GainPermStati(WEP_SKILL,w,SS_MISC,lv,-1,wID);
                                        if (TITEM(wID)->HasFlag(IT_NOGEN))
                                            name = Format("(%s)",NAME(wID));
                                        else
                                            name = NAME(wID);
                                        MyTerm->LOption(name,wID,w->Describe(this),TITEM(wID)->HasFlag(IT_NOGEN));
                                        pl.Add(CreationFullName(wID).c_str(), (int32)wID);
                                        RemoveStatiFrom(w); 
                                        delete i; 
                                        Found = true; 
                                    }
                }
                if (!Found)
                {
                    if (ofeat != feat)
                        feat = ofeat; 
                    else
                        feat = FT_FULL_LIST;
                    goto Restart; 
                }
                wID = (rID)SourcedPick(CK_EXOTIC_WEAPON, pl, [&]() { return (int32)MyTerm->LMenu(MENU_SORTED|MENU_3COLS|MENU_DESC,
                    "Choose a weapon:",Win); });
                if (!CheckWeapon(this,wID))
                    goto ChooseExotic;
        }
        RemoveEffStati(wID);
        GainPermStati(WEP_SKILL,NULL,SS_CLAS,WS_PROFICIENT,0,wID);
        break;
    case FT_AP_LIGHT:
        Proficiencies |= WG_LARMOUR;
        break;
    case FT_AP_MEDIUM:
        Proficiencies |= WG_MARMOUR;
        break;
    case FT_AP_HEAVY:
        Proficiencies |= WG_HARMOUR;
        break;

    case FT_WILD_SHAPE_MASTERY: 
        GainAbility(CA_WILD_SHAPE,2,0,SS_PERM);
        break; 
    case FT_CIRCLE_KICK:
        GainPermStati(ACTIVATION,NULL,SS_MISC,0,0,FIND("Circle Kick"),0);
        break;

    default:
        break;
    }
}

/* upstream: SpellSlots must equal the spellcasting chart at the character's
   effective caster level -- AbilityLevel(CA_SPELLCASTING), which includes
   Intensive Study's STUDY_CASTING steps -- not the raw class level. The old
   CA_SPELLCASTING grant indexed SpellTable by Abilities[ab] alone, so a study
   raised the caster level and no slot followed, though the game's own help and
   feat text (lib/help.irh, src/FeatTab.cpp) promise slots at the higher level.
   Upstream's, not the port's: plain table indexing and integer arithmetic with
   no typedef, pointer-width or compiler dependence, so a Win32 build misbehaves
   identically. Observed, inc-ngku, not sent. tools/check_study_slots.sh.
   Gameplay: tools/keys/intensive-study-caster-sheet.keys takes the study
   through the level-up feat menu; tools/check_intensive_study_play.sh reads
   the sheet. Before: "Spell Slots    5th  3+5 (7) / 2+2 (4)". After:
   "Spell Slots    5th  3+5 (7) / 2+2 (4) / 1+1 (2)". */
void Character::RaiseSpellSlotsToChart()
{
    int16 i, lv;

    lv = AbilityLevel(CA_SPELLCASTING);
    if (lv < 0)
        lv = 0;
    if (lv >= 27)
        lv = 26;
    for (i = 0; i != 9; i++)
        while (SpellTable[lv][i] > SpellSlots[i])
            SpellSlots[i]++;
}

void Player::GainAbility(int16 ab, uint32 pa, rID sourceID, int16 statiSource) {
    CreationPickList pl;
    int16 st;
    const char* MTypePrompt;
    /* New spell levels -- the caster level at which a player
    receives access to a new level of spells. */
    static int16 NSL[] = { 0, 1, 0, 2, 0, 3, 0, 4, 0, 5, 0, 0, 6, 0, 7, 0, 8, 0, 9, 0, 0 };
    String desc, category;
    int16 i,j;

    if (ab != CA_SMITE)
        pa = max(pa,1);

    switch (ab) {
    case CA_AURA_OF_VALOUR:
        Map *om;
        int16 ox,oy;

        Abilities[ab] += (uint8)pa;
        /* Refresh the field */
        om = m; ox = x; oy = y;
        Remove(false);
        PlaceAt(om,ox,oy);
        break;
    case CA_SPELLCASTING:
        Abilities[ab] += (uint8)pa;
        RaiseSpellSlotsToChart();
        if (Abilities[ab] == 1) // 1st level
            BonusSlots[0] = BonusSpells[min(max(IAttr(A_INT)-9,0),21)][0];
        break;     
    case CA_DOMAINS:
        /* Learn the Spells */
        if (!Abilities[ab])
            ChooseDomains();
        Abilities[ab] += (uint8)pa;
        ASSERT(GodID)
        StatiIterNature(this,HAS_DOMAIN)
            TDomain *td = TDOM(S->eID);
            if (td->Spells[NSL[Abilities[ab]]-1])
                Spells[theGame->SpellNum(td->Spells[NSL[Abilities[ab]]-1])] |= SP_DOMAIN | SP_DIVINE | SP_KNOWN;
        StatiIterEnd(this)
        /* Gain the Perks */
        if (RES(sourceID)->Type == T_TDOMAIN)
            Error("Some idiot put CA_DOMAINS as a domain special ability!");
        StatiIterNature(this,HAS_DOMAIN)
            AddAbilities(S->eID,Abilities[CA_DOMAINS]);
        StatiIterEnd(this)
        break;
    case CA_INNATE_SPELL:
        Abilities[ab] = 1;
        i = theGame->SpellNum(pa);
        if (i != -1)
            Spells[i] |= SP_INNATE;
        break;
    case CA_STORYCRAFT:
        tStoryPluses += (int16)pa;
        Abilities[ab] += (uint8)pa;
        break; 
    case CA_TATTOOS:
        {
            bool found = false;  /* upstream: was uninitialised; if the loop
              offers no tattoo (all already taken or filtered by EV_PREREQ) the
              !found guard at ~3297 reads indeterminate storage. Unreachable in
              play (13 of 14 tattoos have no prereq, at most 5 are gained), but
              wrong on any compiler. Traced (clang). inc-5yb, not sent. */
            int16 i, j;
            rID tatID;

            pl.Clear();
            for (i = 0;i != theGame->LastSpell(); i++) {
                tatID = theGame->SpellID(i);
                if (!TEFF(tatID)->HasSource(AI_TATTOO))
                    continue;
                if (TEFF(tatID)->PEvent(EV_PREREQ,this,tatID) == ABORT)
                    continue;
                for (j = 0; j != 10; j++)
                    if (Tattoos[j] == tatID)
                        goto SkipThisOne;
                found = true;
                MyTerm->LOption(NAME(tatID),tatID, TEFF(tatID)->Describe(this));
                pl.Add(CreationFullName(tatID).c_str(), (int32)tatID);
SkipThisOne:;
            }
            if (!found) {
                IPrint("Unfortunately, there are no remaining tattoos that you are eligable to take, so you do not gain a new tattoo this level.");
                break;
            }
            tatID = (rID)SourcedPick(CK_TATTOO, pl, [&]() { return (int32)MyTerm->LMenu(MENU_2COLS|MENU_SORTED|MENU_BORDER|MENU_DESC, "Choose a new Mystic Tattoo:"); });
            ASSERT(tatID);
            for (j =0 ; j != 10; j++)
                if (!Tattoos[j]) {
                    Tattoos[j] = tatID;
                    break;
                }
        }
        break;      
    case CA_FAV_ENEMY:
        MTypePrompt = "Choose a favoured enemy type:";
        st = FAV_ENEMY;
        goto DoCAStati;
    case CA_SMITE:
        MTypePrompt = NULL;
        st = SMITE_ABILITY;
        goto DoCAStati;
    case CA_TURNING:
        MTypePrompt = NULL;
        st = TURN_ABILITY;
        goto DoCAStati;
    case CA_GREATER_TURNING:
        MTypePrompt = NULL;
        st = GTURN_ABILITY;
        goto DoCAStati;
    case CA_COMMAND:
        MTypePrompt = NULL;
        st = COMMAND_ABILITY;
        goto DoCAStati;
    case CA_SPECIES_AFFINITY:
        MTypePrompt = NULL;
        st = SPECIES_AFFINITY;
        goto DoCAStati;

DoCAStati:
        Abilities[ab] = 1;
        StatiIterNature(this,st)
            if ((S->Source == statiSource) && (!(pa & 0x0000FFFF) || (S->Val == (pa & 0x0000FFFF)) || (S->CLev == (pa - MA_CHOICE1 + 1)))) {
                if (pa & 0xFFFF0000)
                    S->Mag += (pa >> 16);
                else
                    S->Mag++;
                StatiIterBreakout(this,return)
            }
        StatiIterEnd(this)

        if (pa >= MA_CHOICE1 && pa <= MA_CHOICE5) {
            // ww: let's restructure this a bit, because RangerEnemies
            // falls out of sync with what's really there ...
            pl.Clear();
            for (i=0; FavEnemies[i]; i++) {
                /*if (i == MA_MISC_OUTSIDER || 
                i == MA_NATIVE ||
                i == MA_OUTSIDER ||
                i == MA_HUMANOID ||
                i == MA_NLIVING ||
                i == MA_ANIMAL ||
                i == MA_EARTH_ELEM ||
                i == MA_AIR_ELEM ||
                i == MA_FIRE_ELEM ||
                i == MA_WATER_ELEM ||
                i == MA_JELLY || // ww: covered by ooze = pudding + jelly
                i == MA_ELEMENTAL ||
                // i == MA_ADVENTURER ||
                (i >= MA_FORCE_D12 && i <=  MA_FORCE_D4))
                continue;      */
                desc = "";
                category = "";
                int count_in_this_ma = 0; 

                desc += -EMERALD;
                for (j=1;j!=12;j++) {
                    if (j != 1)
                        desc += "/";
                    desc += Format("%+d",CalcFEBonus(FavEnemies[i],j));
                }
                desc += "\n";
                desc += -GREY;

                for (int modIdx = 0; modIdx < 1; modIdx++) {
                    Module *mod = theGame->Modules[modIdx];
                    for (int idx = 0; idx < mod->szMon; idx++) { 
                        rID _mID = mod->MonsterID(idx);
                        if (!(mod->QMon[idx].isMType(_mID,FavEnemies[i])))
                            continue;
                        if (mod->QMon[idx].HasFlag(M_NOGEN))
                            continue;

						uint32 gid = GLYPH_ID_VALUE(mod->QMon[idx].Image);
                        int32 color = -(int32)GLYPH_COLOUR_VALUE(mod->QMon[idx].Image);
                        if (color == BLACK) color = -SHADOW;
                        desc += Format("%c%s (%c%c%c%c%c CR %d). ",
							-GREY, (const char*)Capitalize(NAME(_mID)),
							color, LITERAL_CHAR, LITERAL_CHAR1(gid), LITERAL_CHAR2(gid) , - GREY,
                            mod->QMon[idx].CR);
                        count_in_this_ma++;
                    }
                } 
                if (count_in_this_ma) {
                    const char *Rarities[] = { "", "Common", "Uncommon", "Rare", "Very Rare", "Obscure" };
                    for (j=0;MonGroupRarities[j];j+=2) 
                        if (MonGroupRarities[j] == FavEnemies[i]) {
                            category = Format("%s [%s]", (const char*)
                                Pluralize(Lookup(MTypeNames,FavEnemies[i])),
                                Rarities[MonGroupRarities[j+1]]);
                            goto Found;
                        }
                    Error("Favoured Enemy MA_TYPE not found in MonGroupRarities!");
                    continue;
Found: 
                    MyTerm->LOption(category,FavEnemies[i],desc);
                    pl.Add((const char*)category, FavEnemies[i]);
                }
            } 
            j = (int16)SourcedPick(CK_FAV_ENEMY, pl, [&]() { return (int32)MyTerm->LMenu(MENU_SORTED|MENU_2COLS|MENU_DESC|MENU_BORDER,MTypePrompt); });
#if 0
            do { 
                j = MyTerm->MonsterTypePrompt(MTypePrompt,10,50);
            } 
            while (j <= 0);
#endif
        } else
            j = (int16)pa;                                                      
        /* was sourceID */
        /* ww: this looks a little wrong to me ... 
        * The source isn't kept correctly, yada yada. 
        GainPermStati(st,NULL,statiSource,j,
        (pa & 0xFFFF0000) ? (pa >> 16) : 1,0);
        */
        if (pa >= MA_CHOICE1 && pa <= MA_CHOICE5)
            GainPermStati(st,NULL,(int8)statiSource,j,
            (pa & 0xFFFF0000) ? (pa >> 16) : 1,sourceID,
            (int8)(pa - MA_CHOICE1 + 1));
        else
            GainPermStati(st,NULL,(int8)statiSource,j,
            (pa & 0xFFFF0000) ? (pa >> 16) : 1,sourceID,0);
        // GetStati(st,j)->Duration = (pa & 0xFFFF);
        break;
    case CA_SPECIALIST:
        if (!Abilities[ab]) {
            pl.Clear();
            for(i=0;i!=9;i++) {
                if (isMType(MA_ELF) && XBIT(i) == SC_NEC)
                    continue;
                MyTerm->LOption(Lookup(SchoolNames,XBIT(i)),i,"");
                pl.Add(Lookup(SchoolNames,XBIT(i)), i);
            }
            i = (int16)SourcedPick(CK_SPECIALIST_SCHOOL, pl, [&]() { return (int32)MyTerm->LMenu(MENU_3COLS,
                "__As a Wizard, you are entitled to choose "
                "one of the nine schools of magic to be your special area of "
                "focus. Every specialty makes for a distinctly different style "
                "of spellcaster, so choose carefully. Type '?' for a description "
                "of the various specialties and their impact on spellcasting.",WIN_CREATION,
                "help::magic,SC"); });
            GainPermStati(SPECIALTY_SCHOOL,NULL,(int8)statiSource,i,0,sourceID);
        }
        Abilities[ab] += (uint8)pa;
        break;    
    case CA_UNCANNY_DODGE:
        Abilities[ab] += (uint8)pa;
        if (Abilities[ab] >= 6 && (Abilities[ab] % 3 == 0)) {
            StatiIterNature(this,SAVE_BONUS)
                if (S->Val == SN_TRAPS)
                    if (S->Source == SS_CLAS) {
                        S->Mag++;
                        StatiIterBreakout(this,goto DoneTrapBonus)         
                    }
            StatiIterEnd(this)
            GainPermStati(SAVE_BONUS,NULL,(int8)statiSource,SN_TRAPS,1);
DoneTrapBonus:;
        }
        break;
    case CA_GRANT_ITEM:
        Item *it;
        it = Item::Create(pa);
        if (it)
            GainItem(it);
        Abilities[ab] = 0;
        break;
    default:
        Abilities[ab] += (uint8)pa;
        break;
    }
}

void Character::UpdateTattoos() {
    int16 i, ocHP; EventInfo e;

    if (!Tattoos[0])
        return;

    SetSilence();

    /* Let's not drop dead on the spot upon losing a Con-
    granting tattoo! */
    ocHP = cHP;
    cHP  = mHP;

    for (i=0;Tattoos[i];i++)
        RemoveEffStati(Tattoos[i]);

    for (i=0;Tattoos[i];i++)
    {
        e.Clear();
        e.eID = Tattoos[i];
        e.EActor = this;
        e.EVictim = this;
        e.isWield = true;
        ReThrow(EV_EFFECT,e);
        if (TEFF(Tattoos[i])->HasFlag(EF_ACTIVATE) ||
            TEFF(Tattoos[i])->HasFlag(EF_ACTIVATE2) ||
            TEFF(Tattoos[i])->HasFlag(EF_ACTIVATE3) ||
            TEFF(Tattoos[i])->HasFlag(EF_ACTIVATE4) ||
            TEFF(Tattoos[i])->HasFlag(EF_ACTIVATE5))
            GainPermStati(ACTIVATION,NULL,SS_MISC,0,0,Tattoos[i],0);
    }

    cHP = ocHP;

    UnsetSilence();
}

/* inc-2jd0: the Lucubration feat. A pick is a LUCUBRATION status whose eID is
   the item resource (book kind) of a carried spellbook. A status from the
   retired LUCUBRATION spell has the spell's eID, not an item resource, so every
   reader must ignore a status whose eID is not a T_BOOK item resource. */
static bool IsLucubrationPick(Status *S) {
    return S->eID && RES(S->eID)->Type == T_TITEM && TITEM(S->eID)->IType == T_BOOK;
}


bool Character::FeatPrereq(int16 feat, bool fail_if_feat_requires_a_feat)
{
    int8 BAB[5] = {0,0,0,0,0};
    int16 i; 

    if (feat == FT_INTENSIVE_STUDY)
        if (getEligableStudies() == 0)
            return false;

    /* Fix for War Domain & Shield feats */    
    if (feat == FT_AP_LIGHT)
        if (Proficiencies & WG_LARMOUR)
            return false;
    if (feat == FT_AP_MEDIUM)
        if (Proficiencies & WG_MARMOUR)
            return false;
    if (feat == FT_AP_HEAVY)
        if (Proficiencies & WG_HARMOUR)
            return false;

    /* inc-08js: Cannibalism has no FP_ kind for alignment; only a
       character who is not good may learn it. */
    if (feat == FT_CANNIBALISM && isMType(MA_GOOD))
        return false;

    /* inc-2jd0: Inherent Spell dropped FF_META, so restore its old
       caster-level prereq explicitly. */
    if (feat == FT_INHERANT_SPELL && CasterLev() == 0)
        return false;

    /* inc-2jd0: the feat also needs at least one spell eligible to be taken. */
    if (feat == FT_INHERANT_SPELL && isPlayer()) {
        bool any = false;
        /* inc-zg50j: one learnable-spell list per test, not one per spell. */
        LearnableSpell *ils = CalcSpellAccess();
        for (int16 sn = 0; sn < (int16)theGame->LastSpell(); sn++)
            if (((Player*)this)->InherentPickable(sn, ils)) {
                any = true;
                break;
            }
        free(ils);
        if (!any)
            return false;
    }

    /* inc-2jd0: Lucubration needs a Mage level, room under the Intelligence
       bonus, and at least one carried book kind not yet picked. */
    if (feat == FT_LUCUBRATION) {
        if (!isPlayer())
            return false;
        if (LevelAs(FIND("Mage")) == 0)
            return false;
        Player *lp = (Player*)this;
        int16 picks = 0;
        StatiIterNature(this, LUCUBRATION)
            if (IsLucubrationPick(S))
                picks++;
        StatiIterEnd(this)
        if (picks >= Mod(A_INT))
            return false;
        bool any = false;
        Item *it;
        for (it = FirstInv(); it; it = NextInv())
            if (TITEM(it->iID)->IType == T_BOOK && lp->LucubrationPickable(it->iID)) {
                any = true;
                break;
            }
        if (!any)
            return false;
    }

    for (i=0; FeatInfo[i].feat; i++) 
        if (FeatInfo[i].feat == feat) {
            if (FeatInfo[i].flags & (FF_UNIMP|FF_MONSTER)) 
                return false;
            else if (HasFeat(feat) && (!(FeatInfo[i].flags & FF_MULTIPLE)))
                return false; 
            else if (FeatInfo[i].flags & FF_META && CasterLev() == 0)
                return false;
            else if (FeatInfo[i].pre.Or[0].And[0].elt == FP_ALWAYS)
                return true;
            /* otherwise we have to interpret the conditions! */

            for (int16 d=0; d<FP_MAX_DISJUNCTS; d++) {
                if (FeatInfo[i].pre.Or[d].And[0].elt == FP_ALWAYS)
                    break; 
                bool all_true_so_far = true;
                for (int16 c=0; c<FP_MAX_CONJUNCTS; c++) {
                    struct FeatConjunct * fc = &FeatInfo[i].pre.Or[d].And[c];
                    if (fc->elt == FP_ALWAYS) break; 
                    switch (fc->elt) {
              case FP_FEAT: 
                  if (fail_if_feat_requires_a_feat)
                      all_true_so_far = false;
                  else if (!IHasFeat((int16)fc->arg))
                      all_true_so_far = false; 
                  break;
              case FP_ABILITY:
                  if ( (!IHasAbility((int16)fc->arg)) ||
                      (AbilityLevel((int16)fc->arg) < fc->val) )
                      all_true_so_far = false; 
                  break; 
              case FP_BAB: 
                  if (GetBAB((int16)fc->arg) < fc->val) 
                      all_true_so_far = false;
                  break; 
              case FP_NOT_PROF:
                  if (Proficiencies & fc->arg)
                      all_true_so_far = false;
                  break;
              case FP_PROF:
                  if (!(Proficiencies & fc->arg))
                      all_true_so_far = false;
                  break;
              case FP_CR: 
                  if (ChallengeRating() < fc->arg)
                      all_true_so_far = false;
                  break;
              case FP_ATTR: 
                  /* Do *not* let a player put on a Headband of Intellect
                  just long enough to learn a feat! */
                  if (IAttr((int8)fc->arg) < fc->val)
                      all_true_so_far = false;
                  break;
              case FP_SKILL: 
                  if (ISkillLevel((int16)fc->arg) < fc->val) 
                      all_true_so_far = false;
                  break; 
              case FP_CASTER_LEVEL: 
                  if (CasterLev() < fc->arg)
                      all_true_so_far = false;
                  break;
              case FP_WEP_SKILL: 
                  if (!HasStati(WEP_SKILL,(int16)fc->arg))
                      all_true_so_far = false;
                  break;
              case FP_ATTACK: 
                  if (!TMON(tmID)->HasAttk((int8)fc->arg))
                      all_true_so_far = false;
                  break;
              case FP_MTYPE: 
                  if (!TMON(tmID)->isMType(tmID,fc->arg))
                      all_true_so_far = false;
                  break;              
              default: Error("Character::FeatPrereq unknown FP_");
                  break; 
                    } 
                } 
                if (all_true_so_far)
                    return true; 
                // else try the next disjunct
            } 
            return false; 
        } 
        // should never get here
        return false; 
}


uint16 Character::getEligableStudies()
{
    uint16 eli;
    int16 clev = TotalLevel();
    int16 mlev = ((clev*4)+4)/5;
    int16 i, j;

    /* If you want to tweak the numbers for Intensive
    study, make sure they match both here and in
    Creature::AbilityLevel()! */

    eli = 0;
    for (i=0;Studies[i][0];i++)
        if (Abilities[Studies[i][1]])
            if (Studies[i][3] * (Abilities[Studies[i][1]] + 
                IntStudy[Studies[i][0]] * Studies[i][2]) < mlev)
                if (Abilities[Studies[i][1]] > IntStudy[Studies[i][0]]*Studies[i][2])
                    eli |= XBIT(Studies[i][0]);


    int8 warriorLevels[4] = { 0, 0, 0, 0 };

    for (i=0;i!=4;i++)
        for (j=0;j!=3 && ClassID[j];j++)
            if (TCLASS(ClassID[j])->AttkVal[i] >= 100)
                warriorLevels[i] += Level[j];

    for (i=0;i!=4;i++)
        if (warriorLevels[i] > IntStudy[STUDY_BAB])
            if (GetBAB(i) < TotalLevel())
                eli |= XBIT(STUDY_BAB);

    return eli;    
}

int8 Creature::WepSkill(Item *it)
{
    if (!it) return WepSkill((rID)0);
    else return WepSkill(it->iID) + it->HasQuality(IQ_PROFICIENT); 
} 
int8 Character::WepSkill(Item *it)
{
    if (!it) return WepSkill((rID)0);
    else return WepSkill(it->iID) + it->HasQuality(IQ_PROFICIENT); 
} 

int8 Character::WepSkill(rID wID, bool ignore_str)
{     
    int16 mstr;
    int8 best = 0;

    if (wID && !ignore_str) {
        mstr = WeaponMinStr(wID);
        if (GetAttr(A_STR) < mstr && mstr > 5)
            return WS_NOT_PROF;
    }

    StatiIterNature(this,WEP_SKILL)
        if (S->eID == wID)
            best = max(best,S->Val);
    StatiIterEnd(this)
        if (best) return best; 
    if (wID == 0) return WS_NOT_PROF; 
    if (TITEM(wID)->Group & WG_LARMOUR)
        if (HasFeat(FT_AP_LIGHT))
            return WS_PROFICIENT;
    if (TITEM(wID)->Group & WG_MARMOUR)
        if (HasFeat(FT_AP_MEDIUM))
            return WS_PROFICIENT;
    if (TITEM(wID)->Group & WG_HARMOUR)
        if (HasFeat(FT_AP_HEAVY))
            return WS_PROFICIENT;
    if (TITEM(wID)->Group & WG_SHIELDS)
        if (HasFeat(FT_SHIELD_PROFICIENCY))
            return WS_PROFICIENT;

    if (TITEM(wID)->Group & WG_EXOTIC)
        return WS_NOT_PROF;

    return (Proficiencies & TITEM(wID)->Group) ? 
WS_PROFICIENT : WS_NOT_PROF;
}

int8 Creature::WepSkill(rID wID, bool ignore_str)
{
    if (wID != 0 && TITEM(wID)->Group & WG_EXOTIC) 
        if (!HasFeat(FT_EXOTIC_WEAPON)) 
            return WS_NOT_PROF;
    if (HasFeat(FT_WEAPON_MASTERY))
        return WS_MASTERY; 
    else if (HasFeat(FT_WEAPON_SPECIALIST))
        return WS_SPECIALIST; 
    else if (HasFeat(FT_WEAPON_FOCUS))
        return WS_FOCUSED; 
    else 
        return WS_PROFICIENT;
}


/* Florentine Style and Two-Weapon Tempest both name FT_TWO_WEAPON_STYLE as a
   prerequisite, and a monk reaches them without paying for it (see HasFeat
   below). He may buy them, but they work only while he fights the way that
   granted him the prerequisite -- fists, or a martial-arts weapon in each hand.

   Anyone who genuinely PURCHASED Two-Weapon Style is untouched and keeps those
   feats working with any pair of weapons. That is why this reads the raw Feats[]
   bit instead of calling HasFeat(): HasFeat() is precisely the function the monk
   grant makes answer yes, so asking it here would defeat the distinction. */
bool Character::TwoWeaponFeatWorks()
{
    if (Feats[FT_TWO_WEAPON_STYLE/8] & (1 << (FT_TWO_WEAPON_STYLE%8)))
        return true;
    return MartialTwoWeapon();
}

bool Character::HasFeat(int16 ft, bool inh, bool list)
{
    /*
    if (ft <= SK_LAST)
    if (GetStatiMag(SKILL_BONUS,ft) >= 5)
    return true;
    */

    if (!list) {
        if (ft == FT_AP_LIGHT)
            if (Proficiencies & WG_LARMOUR)
                return true;
        if (ft == FT_AP_MEDIUM)
            if (Proficiencies & WG_MARMOUR)
                return true;
        if (ft == FT_AP_HEAVY)
            if (Proficiencies & WG_HARMOUR)
                return true;
        if (ft == FT_SHIELD_PROFICIENCY)
            if (Proficiencies & WG_SHIELDS)
                return true;
    }

    StatiIter(this) 
        if (S->Nature == EXTRA_FEAT && S->Val == ft)
            if ((!inh) || S->Source == SS_DOMA || S->Source == SS_BLES ||
                S->Source == SS_CLAS || S->Source == SS_PERM)
                StatiIterBreakout(this,return true)
                if (S->Nature == EXTRA_SKILL && S->Val == ft) 
                    if ((!inh) || S->Source == SS_DOMA || S->Source == SS_BLES ||
                        S->Source == SS_CLAS || S->Source == SS_PERM)
                        StatiIterBreakout(this,return true)
                        if (S->Nature == TEMPLATE && TTEM(S->eID)->HasFeat(ft) && !inh)
                            StatiIterBreakout(this,return true)
                            if (S->Nature == CONDITIONAL_FEAT && S->Val == ft && !inh)
                            {
                                EvReturn r;
                                PEVENT(EV_ISTARGET,this,S->eID,,r);
                                if (r)
                                    StatiIterBreakout(this,return true)
                            }   
                            /* Allow conditional feats from class or race (i.e., ranger
                            light armour feats) to serve as prerequisites, but not
                            conditional feats from items or spells. */
                            if (S->Nature == CONDITIONAL_FEAT && S->Val == ft && inh)
                                if (S->Source == SS_CLAS || S->Source == SS_RACE)
                                    StatiIterBreakout(this,return true);
                            StatiIterEnd(this)

                                /* upstream: this is a defect in the BASE CODE, not a port
                                artefact, and the fix below is ours. It misbehaves
                                identically on Win32 with the original typedefs -- nothing
                                here is platform, compiler or width dependent; the #if 0
                                that caused it is in the original source. Evidence tier is
                                Observed: same seed and key script, the Dragonkin character
                                sheet had no Mantis Leap before this change and has it
                                after (tools/check_race_feats.sh). Tracked as inc-2a0. Not
                                sent to rmtew. See docs/REPORTING-GATE.md.

                                Feats the character's own species is born with. A Race
                                resource has no feat field of its own (inc/Res.h:535), so
                                its Monster: template is the only place a racial feat can
                                be written other than an explicit Grants: Feat[...] entry.
                                Without this line the template list is read by nobody and
                                the player silently never gets the feat: Dragonkin lost
                                FT_MANTIS_LEAP (lib/subraces.irh:731), dwarves lost
                                FT_LOADBEARER, halflings lost FT_SLIPAWAY, and grey dwarves
                                lost three. Monsters were never affected, because
                                Creature::HasFeat (src/Creature.cpp:2664) does read the
                                template; only this Character override dropped it.

                                YOU STILL DO NOT GET A CREATURE'S FEATS WHEN YOU CHANGE
                                INTO IT, which is what the old comment here was protecting.
                                tmID is the body you were BORN in, and mID is the body you
                                are WEARING. Shapeshift writes mID (src/Effects.cpp:1034)
                                and never tmID; tmID is assigned in exactly two places, the
                                Creature constructor (src/Creature.cpp:55) and race
                                selection (src/Create.cpp:264). So reading tmID is safe
                                under polymorph and reading mID would not be. This code was
                                disabled rather than fixed because its polymorph branch had
                                them the wrong way round. Never read mID here.

                                The range guard keeps skill ids out: Feats[] is shared
                                between feats and class/race skills, and a template's
                                Feats: list may hold either. */
                                if (ft >= FT_FIRST && !IsSkill(ft) && TMON(tmID)->HasFeat(ft))
                                    return true;

                                /* A monk's training IS Two-Weapon Style and
                                   Ambidexterity. The two questions are answered
                                   differently on purpose:

                                   inh -- "may he BUY something gated behind
                                   this?" Always yes. A monk qualifies for
                                   Florentine Style at 1st level without
                                   spending two feat slots reaching it. (Only
                                   FT_TWO_WEAPON_STYLE is ever a prerequisite;
                                   nothing in FeatTab.cpp gates on
                                   Ambidexterity, which needs only DEX 15.)

                                   !inh -- "does it apply RIGHT NOW?" Only while
                                   he fights the way the training covers: two
                                   fists, or a martial-arts weapon in each hand.
                                   A monk holding two greatswords pays the
                                   ordinary two-weapon penalties like anyone
                                   else, which is what MartialTwoWeapon() is
                                   for. */
                                if (ft == FT_TWO_WEAPON_STYLE || ft == FT_AMBIDEXTERITY)
                                    if (HasAbility(CA_UNARMED_STRIKE))
                                        if (inh || MartialTwoWeapon())
                                            return true;

                                return (Feats[ft/8] & (1 << (ft%8))) != 0;
}

int16 Character::MaxRanks(int16 sk)
{    

    int16 mr,i,lv;
    /* The intent behind this is that the max ranks grow
    more slowly than the number of skills, allowing
    the player to broaden out as he increases in level,
    maxing out more skills as he advances while still
    having enough points to keep his original skills
    maxed. In the original OGL system, you had [Int + 2/4/8]
    skills maxed at first level, and that number could
    never increase if you wanted to keep those skills
    maxed -- I hated that as a player and a designer. */
    int8 ClassLevelRanks[] =
    { 0,  2,  4,  6,  7,  8,  9,  10,  10,  11, 12, 12, 
    13, 14, 14, 15, 16, 16, 17, 18, 18, 19, 

    /* Paranoia */
    20, 20, 20, 20, 20, 20, 20, 20, 20, 20 };

    if (TRACE(RaceID)->HasSkill(sk))
        return ClassLevelRanks[TotalLevel()];


    mr = 0; lv = 0;
    for(i=0;i!=3;i++)
        if (ClassID[i])
            if (TCLASS(ClassID[i])->HasSkill(sk))
                lv += Level[i];
    mr += ClassLevelRanks[lv];

    if (isFamiliar(sk))
        mr = max(mr,min(TotalLevel(),5));

    /* Each Intensive Study (Sneak Attack & Stealth) increases
    your maximum Hide and Move Silently ranks by 2, up to a
    maximum of what a rogue of your character level would have. */
    if (sk == SK_HIDE || sk == SK_MOVE_SIL)
        if (mr < ClassLevelRanks[TotalLevel()])
            mr = min(mr + IntStudy[STUDY_SNEAK]*2,
            ClassLevelRanks[TotalLevel()]);

    StatiIter(this)
        if (S->Nature == EXTRA_SKILL)
            if (S->Val == sk) {
                if (S->Source == SS_DOMA)
                    mr += ClassLevelRanks[AbilityLevel(CA_DOMAINS)];
                else
                    StatiIterBreakout(this,return ClassLevelRanks[TotalLevel()])
            }
            StatiIterEnd(this)

                return mr;
}

bool Creature::HasSkill(int16 sk, bool check_allies)
{ if (HasStati(EXTRA_SKILL,sk))
return true;
return HasFeat(sk); }

bool Character::HasSkill(int16 sk, bool check_allies)
{
    int16 i; Creature *cr;
    if (check_allies)       
        if (m)
            MapIterate(m,cr,i)
            if (cr->isCreature() && cr != this)
                if (DistFrom(cr) < 6 && cr->HasSkill(sk))
                    if (cr->isFriendlyTo(this))
                        if (Perceives(this) &&
                            m->LineOfFire(x,y,cr->x,cr->y,cr))
                            return true;


    if (RaceID)
        if (TRACE(RaceID)->HasSkill(sk))
            return true;
    for(i=0;i!=3;i++)
        if (ClassID[i] && Level[i])
            if (TCLASS(ClassID[i])->HasSkill(sk))
                return true;
    if (HasStati(EXTRA_SKILL,sk))
        return true;
    return false;
}

int16 Character::LevelAs(rID cl)
{
    if (ClassID[0] == cl) return max(1,Level[0]);
    if (ClassID[1] == cl) return Level[1];
    if (ClassID[2] == cl) return Level[2];
    return 0;
}

int16 Character::IAttr(int8 a)
{
    // upstream: "a" is documented (FeatTab.cpp:16) and used everywhere else
    // as a base ability-score index (A_STR..A_LUC, 0-6) -- that's the only
    // domain BAttr[7] and TRACE()->AttrAdj[7] are sized for. But
    // FeatPrereq's FP_ATTR case (Create.cpp:3660) forwards fc->arg
    // here verbatim, and two FeatTab.cpp entries (Iron Skin) pass
    // A_SAV_FORT (28), an index from the unrelated, much larger
    // A_HIT_*/A_SAV_*/... numbering used by Creature::Attr[ATTR_LAST]
    // (Defines.h A_STR..A_CDEF, 0-40) -- 42 bytes past BAttr's end. Route
    // anything outside the ability-score range to GetAttr(), which is
    // backed by the correctly-sized Attr[ATTR_LAST] array and is exactly
    // what AdvanceLevel's "CalcValues(); // For Attribute-based feat
    // prereqs" (Create.cpp:2662) was already computing for. This
    // does not change behaviour for a<=A_LUC (all 8 other call sites, and
    // ~60 other FeatTab.cpp FP_ATTR entries, only ever pass 0-6).
    // UBSan, Traced, inc-bd2, not sent.
    if (a > A_LUC)
        return GetAttr(a);
    return BAttr[a] + (RaceID ? TRACE(RaceID)->AttrAdj[a] : 0 ) +
        HasFeat(FT_IMPROVED_STRENGTH+a) +
        SumStatiMag(ADJUST_INH, a);
}

int16 Character::CasterLev()
{        
    int16 ab = AbilityLevel(CA_SPELLCASTING);
    /* Hack for 1st level bards */
    if (HasStati(BONUS_SLOTS))
        ab = max(ab,1);
    return ab;
}

int16 Creature::SkillLevel(int16 sk)
{
    int16 sr = 0, i,j,b = 0;
    /* Curse skill penalties are negative and must sum, not max -- the
       per-source buckets below discard any negative with max(). inc-p0h1. */
    int16 s_curse = 0;
#define FEAT_SKILL_BONUS        3
/* upstream: FT_PERSUASIVE (3.5 SRD) granted no Bluff/Intimidate bonus because
   it had no FeatInfo row or skill entry; a mourner or vampire template listed
   it and nothing happened. Observed, inc-4trf, not sent. */
#define FEAT_SKILL_BONUS_PERSUASIVE 2


    s_racial = s_feat = s_enhance = s_domain = s_armour = s_kit = s_syn = 
        s_item = s_comp = s_circ = s_inh = s_size = s_train = s_focus = s_ins = 0;

    if (sk == SK_LISTEN || sk == SK_SPOT)
        if (HasFeat(FT_ALERTNESS))
            s_feat = FEAT_SKILL_BONUS;
    if (sk == SK_BLUFF || sk == SK_INTIMIDATE)
        if (HasFeat(FT_PERSUASIVE))
            s_feat = FEAT_SKILL_BONUS_PERSUASIVE;
    if (sk == SK_JUMP || sk == SK_TUMBLE)
        if (HasFeat(FT_ACROBATIC))
            s_feat = FEAT_SKILL_BONUS;
    if (sk == SK_ATHLETICS || sk == SK_CLIMB || sk == SK_SWIM)
        if (HasFeat(FT_ATHLETIC))
            s_feat = FEAT_SKILL_BONUS;
    if (sk == SK_CRAFT || sk == SK_HANDLE_DEV)
        if (HasFeat(FT_ARTIFICER))
            s_feat = FEAT_SKILL_BONUS;
    if (sk >= SK_KNOW_FIRST && sk <= SK_KNOW_LAST)
        if (HasFeat(FT_EDUCATED))
            s_feat = FEAT_SKILL_BONUS;
    if (sk == SK_APPRAISE || sk == SK_INTUITION)
        if (HasFeat(FT_INSIGHTFUL)) /* Deprecated */
            s_feat = FEAT_SKILL_BONUS;
    if (sk == SK_LOCKPICKING || sk == SK_PICK_POCKET)
        if (HasFeat(FT_LARCENOUS))
            s_feat = FEAT_SKILL_BONUS;
    if (sk == SK_DIPLOMACY || sk == SK_PERFORM)
        if (HasFeat(FT_CAPTIVATING))
            s_feat = FEAT_SKILL_BONUS;
    if (sk == SK_HIDE || sk == SK_MOVE_SILENTLY) {
        if (HasFeat(FT_SNEAKY))
            s_feat += FEAT_SKILL_BONUS;
        if (HasStati(CHARGING))
            s_circ -= 20; 
    }
    if (sk == SK_WILD_LORE || sk == SK_ANIMAL_EMP)
        if (HasFeat(FT_WOODSMAN))
            s_feat = FEAT_SKILL_BONUS;
    if (sk == SK_BALANCE || sk == SK_ESCAPE_ART || sk == SK_SWIM)
        if (HasFeat(FT_GRACEFUL))
            s_feat = FEAT_SKILL_BONUS;
    if (sk == SK_APPRAISE || sk == SK_SEARCH || sk == SK_GATHER_INF)
        if (HasFeat(FT_DETECTIVE))
            s_feat = FEAT_SKILL_BONUS;    
    if (sk == SK_DECIPHER || sk == SK_USE_MAGIC)
        if (HasFeat(FT_TALENTED))
            s_feat = FEAT_SKILL_BONUS;
    if (sk == SK_METAMAGIC || sk == SK_SPELLCRAFT)
        if (HasFeat(FT_GUILDMAGE))
            s_feat = FEAT_SKILL_BONUS;
    if (sk == SK_HEAL || sk == SK_ALCHEMY)
        if (HasFeat(FT_PHYSICIAN))
            s_feat = FEAT_SKILL_BONUS;
    if (sk == SK_FIND_WEAKNESS || sk == SK_POISON_USE)
        if (HasFeat(FT_MURDEROUS))
            s_feat = FEAT_SKILL_BONUS;      
    if (sk == SK_CONCENT || sk == SK_INTUITION)
        if (HasFeat(FT_CLEAR_MINDED))
            s_feat = FEAT_SKILL_BONUS;
    if (sk == SK_RIDE || sk == SK_SENESCHAL)
        if (HasFeat(FT_LANDED_NOBLE))
            s_feat = FEAT_SKILL_BONUS;      
    if (sk == SK_BLUFF || sk == SK_DISGUISE || sk == SK_ILLUSION)
        if (HasFeat(FT_DECIEVER))
            s_feat = FEAT_SKILL_BONUS;    

    if (sk == SK_INTUITION)
        if (HasAbility(CA_FATESENSE))
            s_domain += 4; 

    if (sk == SK_HIDE) {
        if (HasStati(ELEVATED,ELEV_TREE))
            s_circ += 2 + SkillLevel(SK_CLIMB)/3;
        else if (HasStati(ELEVATED,ELEV_CEILING))
            s_circ += 2 + SkillLevel(SK_CLIMB)/3;
    }

    if (sk == SK_SPOT || sk == SK_LISTEN)
        s_inh = AbilityLevel(CA_SHARP_SENSES);

    if (sk == SK_SEARCH)
        /* upstream: Sharp Senses was left out of this line, though the two
           entities whose prose describes it both name Search beside Spot and
           Listen -- the elf, lib/races.irh:1067-1068, and the sentinel,
           lib/prestige.irh:2434-2435 -- and the line above already grants it to
           those two skills. Nothing here is port-specific: the omission is in
           the rule, so it misbehaves identically on Win32 with the original
           typedefs. Observed -- tools/check_sharp_senses.sh on seed 1, two
           builds differing in nothing but this hunk: the same elf rogue reads
           Searching +5 before and Searching +7 after, while Spot and Listen are
           identical on both. inc-tek.8.3, finding PA-03-F18. Not sent upstream.
           max, not addition, because s_inh is the single inherent-bonus slot
           and inherent bonuses do not stack. */
        s_inh = max(AbilityLevel(CA_STONEWORK_SENSE),
                    AbilityLevel(CA_SHARP_SENSES));

    if (sk == SK_KNOW_GEO || sk == SK_KNOW_INF || sk == SK_KNOW_MAGIC ||
        sk == SK_KNOW_MYTH || sk == SK_KNOW_NATURE || sk == SK_KNOW_OCEANS ||
        sk == SK_KNOW_PLANES || sk == SK_KNOW_UNDEAD || sk == SK_KNOW_THEO)
        /* Legend Lore feeds the Knowledge skills; Knowledge (Magic) is what
           actually identifies items, so it gets the full bonus. inc-8chz. */
        s_inh = (sk == SK_KNOW_MAGIC) ? AbilityLevel(CA_LEGEND_LORE)
                                      : AbilityLevel(CA_LEGEND_LORE) / 2;

    /* inc-8chz: Intuition also inherits from Legend Lore. */
    if (sk == SK_INTUITION)
        s_inh = AbilityLevel(CA_LEGEND_LORE);

    s_kit = SkillKitMod(sk);


    if (isCharacter()) {
        for (i=0;Synergies[i][0];i++)
            if (Synergies[i][0] == sk)
                if (thisp->SkillRanks[SkillIndex(Synergies[i][1])])
                    s_syn += thisp->SkillRanks[SkillIndex(Synergies[i][1])] /
                    Synergies[i][2];


        sr = thisp->SkillRanks[SkillIndex(sk)];
        if (HasStati(ANC_MEM,sk))
        {
            int16 mr = thisp->MaxRanks(sk);
            s_ins = max(s_ins,4 - abs(mr-sr));
            sr = mr;
        }
        if (thisp->RaceID)
            if (TRACE(thisp->RaceID)->HasSkill(sk))
                s_train += 1;
        for (i=0;i != 3 && thisp->ClassID[i];i++)  
            if (TCLASS(thisp->ClassID[i])->HasSkill(sk))
                s_train += 1;
        if (!s_train && HasStati(EXTRA_SKILL,sk))
            s_train = 1;
        if (s_train)
            s_train++;   
    }
    else if (HasFeat(sk)) {
        // assume monsters get Level+3 for class skills like we do!
        sr = max(1,ChallengeRating()) + 3;
        for (i=0;Synergies[i][0];i++)
            if (Synergies[i][0] == sk)
                if (HasFeat(Synergies[i][1]))
                    s_syn += (max(1,ChallengeRating())+3) /
                    Synergies[i][2];
        TMonster *tm = TMON(tmID);
        TTemplate *tt;
        for(i=0;i!=MAX_MON_FEATS-1 && tm->Feats[i];i++)
            if (tm->Feats[i] == FT_SKILL_FOCUS)
                if (tm->Feats[i+1] == sk)
                { 
                    sr += 2;           
                    goto FoundFocus; }

                StatiIter(this)
                    if (S->Nature == TEMPLATE) {
                        tt = TTEM(S->eID);
                        /* upstream: the loop read NewFeats[16] on a 16-entry list; Win32 reads past the array too. Traced; inc-h9snz; not sent. */
                        for(i=0;i!=MAX_MON_FEATS-1 && tt->NewFeats[i];i++)
                            if (tt->NewFeats[i] == FT_SKILL_FOCUS)
                                if (tt->NewFeats[i+1] == sk)
                                { 
                                    sr += 2;
                                    StatiIterBreakout(this,goto FoundFocus) 
                                }
                    }
                    StatiIterEnd(this)
FoundFocus:
                    ;      
    }
    else if (sk == SK_SPOT || sk == SK_LISTEN)
        sr = ChallengeRating() / 2;

    /* upstream: each bucket kept max(bucket,Mag) from zero, so a negative
       grant (Staff of Winter -6 Appraise) was discarded. Invariant: the
       highest positive grant of a bucket counts alone, every negative grant
       adds. Observed, inc-e7wp, tools/check_skill_bucket_rule.sh; not sent. */
    int16 n_feat = 0, n_racial = 0, n_domain = 0, n_item = 0, n_focus = 0,
        n_enhance = 0;
    StatiIterNature(this,SKILL_BONUS)
        if (S->Val == sk || S->Val == -1) {
            int16 *pos = &s_enhance, *neg = &n_enhance;
            switch (S->Source) {
          case SS_CLAS:
              pos = &s_feat; neg = &n_feat;
              break;
          case SS_BODY:
          case SS_TMPL:
          case SS_RACE:
              pos = &s_racial; neg = &n_racial;
              break;
          case SS_DOMA:
              pos = &s_domain; neg = &n_domain;
              break;
          case SS_ITEM:
              pos = &s_item; neg = &n_item;
              break;
          case SS_PERM:
              pos = &s_focus; neg = &n_focus;
              break;
          /* upstream: every other bucket takes max(), which discards the
             negative skill penalties of a bestow curse; sum them instead.
             Traced; inc-p0h1; not sent. */
          case SS_CURS:
              s_curse += S->Mag;
              pos = NULL;
              break;
          default:
              break;
            }
            if (pos) {
                if (S->Mag < 0)
                    *neg += S->Mag;
                else
                    *pos = max(*pos,S->Mag);
            }
        }
        StatiIterEnd(this)
        s_feat += n_feat; s_racial += n_racial; s_domain += n_domain;
        s_item += n_item; s_focus += n_focus; s_enhance += n_enhance;

            if (sk == SK_HIDE)
                s_size = (SZ_MEDIUM - Attr[A_SIZ])*4;

        if (HasStati(SINGING) && sk != SK_PERFORM)
            s_circ -= 2;

        if (SkillInfo[SkillIndex(sk)].armour_penalty) {
            Item *it; 
            static int16 armourSlots[] = {
                SL_ARMOUR, SL_READY, SL_WEAPON, 0
            } ;
            for (j=0; armourSlots[j]; j++) {
                i = armourSlots[j];
                if ((it = InSlot((int8)i)) && it->activeSlot(i))  {
                    /* count a two-handed shield only once! */
                    if (i == SL_WEAPON) 
                        if (InSlot(SL_READY) == InSlot(SL_WEAPON))
                            continue;
                    if (it->isType(T_SHIELD) || it->isType(T_ARMOUR)) {
                        int pval = ((Armour *)it)->PenaltyVal(this,true) ;
                        if (sk == SK_SWIM && it->HasQuality(IQ_FEATHERLIGHT))
                            s_armour += pval;
                        else
                            s_armour += SkillInfo[SkillIndex(sk)].armour_penalty * pval;
                    } 
                } 
            }
        }

        sr += s_racial + s_feat + s_enhance + s_domain + s_item + s_ins + s_syn + 
            s_comp + s_circ + s_inh + s_size + s_armour + s_train + s_kit + s_focus +
            s_curse;
        sr += Mod2((int8)SkillAttr(sk)); 

        return sr;
}

int16 Creature::ISkillLevel(int16 sk)
{
    int16 sr;
    /* Calculate the skill level with all mods */
    sr = SkillLevel(sk);

    /* Then subtract those that aren't inherent */
    sr -= (s_enhance + s_kit + s_syn + s_armour + 
        s_size + s_circ + s_comp + s_item);

    /* Remove Attribute Mod */
    sr -= Mod2((int8)SkillAttr(sk));

    /* Add Inherent Attribute Mod */
    sr += (IAttr((int8)SkillAttr(sk))-11)/2;

    return sr;
}

int16 Creature::SkillAttr(int16 sk) {
    int8 attr1, attr2; 
    attr1 = SkillInfo[SkillIndex(sk)].attr1;
    attr2 = SkillInfo[SkillIndex(sk)].attr2;
    if (HasFeat(FT_ONE_BODY_ONE_SOUL) || (Attr[A_CON] == 0))  {
        if (Attr[A_WIS] > Attr[A_CON]) {
            if (attr1 == A_CON) attr1 = A_WIS;
            if (attr2 == A_CON) attr2 = A_WIS;
        } else {
            if (attr1 == A_WIS) attr1 = A_CON;
            if (attr2 == A_WIS) attr2 = A_CON;
        } 
    } 
    if (attr1 == attr2) 
        return attr1;
    else {
        if (SkillInfo[SkillIndex(sk)].take_min) 
            return Attr[attr1] > Attr[attr2] ? attr2 : attr1;
        else 
            return Attr[attr1] > Attr[attr2] ? attr1 : attr2;
    } 
}


void Character::TrainAs(rID cID) {
    char ch;
    if (Level[2] && Level[1]) {
        IPrint("Sadly, you can possess at most three classes.");
        return;
    }
    if (!ClassID[1])
        ClassID[1] = cID;
    else if (!ClassID[2])
        ClassID[2] = cID;
    else {
        if (Type != T_PLAYER)
            return;
        if (Level[2]) {
            if (!SourcedPick(CK_TRAIN_REPLACE, YesNoList(), [&]() {
                    return yn(Format("Do you wish to replace your training as a %s? ", NAME(ClassID[1]))) ? 1 : 0; }))
                return;
            ClassID[1] = cID;
            return;
        } else if (Level[1]) {
            if (!SourcedPick(CK_TRAIN_REPLACE, YesNoList(), [&]() {
                    return yn(Format("Do you wish to replace your training as a %s? ", NAME(ClassID[2]))) ? 1 : 0; }))
                return;
            ClassID[2] = cID;
            return;
        } else {
            CreationPickList which;
            which.Add(NAME(ClassID[1]), '1');
            which.Add(NAME(ClassID[2]), '2');
            which.Add("neither", 'n');
            ch = (char)SourcedPick(CK_TRAIN_REPLACE, which, [&]() {
                return (int32)thisp->MyTerm->ChoicePrompt(Format(
                    "Replace your training as a %s [1], a %s [2] or [n]either? ",
                    NAME(ClassID[1]), NAME(ClassID[2])), "12n"); });
            if (ch == '1')
                ClassID[1] = cID;
            if (ch == '2')
                ClassID[2] = cID;
            return;
        }
    }
}

int8 Creature::rateMeleeWeapon() {
    int8 rating = 0; Item *it;
    for (it=FirstInv();it;it=NextInv())
        if (it->isType(T_WEAPON) && !it->isType(T_BOW)
            && !it->isType(T_MISSILE))
        {
            if (it->iID == FIND("pickaxe"))
                continue;
            if (it->isGroup(WG_THROWN))
                continue;
            rating = max(1,rating);
            if (!it->isGroup(WG_SIMPLE) &&
                !it->isGroup(WG_DAGGERS) &&
                !it->isGroup(WG_LIGHT) &&
                stricmp("knife",NAME(it->iID)) &&
                (stricmp("short sword",NAME(it->iID))
                || isSmallRace()))
                rating = max(2,rating);
            if (WepSkill(it->iID) >= WS_FOCUSED)
                rating = max(3,rating);
        }
        return rating;
}

int8 Creature::rateRangedWeapon()
{
    int8 rating = 0; Item *it;
    for (it=FirstInv();it;it=NextInv())
        if (it->isType(T_BOW))
        {
            rating = max(1,rating);
            if (it->iID == FIND("cranquin") ||
                it->iID == FIND("long bow") ||
                it->iID == FIND("composite long bow"))
                rating = max(2,rating);
            if (WepSkill(it->iID) >= WS_FOCUSED)
                rating = max(3,rating);
        }
        return rating;
}  

Item* Creature::getPrimaryMelee()
{
    /* upstream: this ranking's "tier 2" test is a bow-name list copied
       verbatim from getPrimaryRanged/rateRangedWeapon (cranquin, long bow,
       composite long bow). No melee weapon carries a bow's name, so tier 2
       can never fire here and the first eligible weapon in inventory wins
       unless a later one is Focused. The names are plain string comparisons
       with no typedef, pointer width or compiler dependence, so the original
       Win32 0.6.9 build misbehaves identically. The settled design (inc-zzwm)
       asks for the weapon with the highest WepSkill, ties broken by the
       average of the damage dice this character would roll; that is the test
       below. Observed -- tools/check_kit_arrangement.sh red on the unmodified
       tree: the Orc Mage (seed 37) held a knife where the rule expected a
       longspear, and the Orc Rogue (seed 25) held a knife where it expected a
       ranseur; after the fix all 8 builds pass R2. Tracking: inc-zzwm.
       Not sent. */
    int16 bskill = 0, bdmg2 = 0; Item *it, *best = NULL;
    bool have = false;
    for (it=FirstInv();it;it=NextInv())
        if (it->isType(T_WEAPON) && !it->isType(T_BOW)
            && !it->isType(T_MISSILE))
        {
            if (it->iID == FIND("pickaxe"))
                continue;
            if (it->isGroup(WG_THROWN) &&
                !it->isGroup(WG_DAGGERS))
                continue;
            if (it->eID)
                continue;
            /* A reach-only weapon cannot strike an adjacent square, so it may
               not be the one in hand; it follows the spare-weapon rule. Brian's
               ruling (inc-zzwm), the same test Values.cpp uses for
               MS_REACH_ONLY, via Item::isReachOnly. */
            if (it->isReachOnly())
                continue;
            /* A weapon too large to wield cannot be the one in hand; the
               design's "size-appropriate dice" only make sense for a weapon
               the character can actually hold. */
            if (it->Size(this) > Attr[A_SIZ] + 1)
                continue;
            int16 skill = WepSkill(it);
            Dice d = TITEM(it->iID)->u.w.SDmg;
            int16 dmg2 = d.Number * (d.Sides + 1) + 2 * d.Bonus;
            if (!have || skill > bskill ||
                (skill == bskill && dmg2 > bdmg2))
            {
                best = it;
                bskill = skill;
                bdmg2 = dmg2;
                have = true;
            }
        }
        return best;
}

Item* Creature::getPrimaryRanged()
{
    int8 brate = 0; Item *it, *best;
    best = NULL;
    for (it=FirstInv();it;it=NextInv())
        if (it->isType(T_BOW))
        {
            if (it->eID)
                continue;
            if (brate < 1) {
                brate = 1;
                best = it;
            }
            if (!it->isGroup(WG_SIMPLE) &&
                !it->isGroup(WG_DAGGERS) &&
                !it->isGroup(WG_LIGHT)) 
                if (brate < 2) {
                    brate = 2;
                    best = it;
                }
                if (WepSkill(it->iID) >= WS_FOCUSED)
                    if (brate < 3) {
                        brate = 3;
                        best = it;
                    }
        }
        return best;
}

int CompareLSpells(const void *a, const void *b) {
    LearnableSpell *A, *B;
    A = (LearnableSpell*) a;
    B = (LearnableSpell*) b;

    if (A->Level > B->Level)
        return 1;
    else if (A->Level < B->Level)
        return -1;
    else 
        return stricmp(NAME(A->spID),NAME(B->spID));
}

LearnableSpell* Character::CalcSpellAccess() {
    int16 i, j, k, sp, lev, c;
    rID spID;
    rID SpellList[MAX_SPELLS + 1];
    LearnableSpell *ls;
    bool skip, added;

    /* This is more than we'll ever need -- it assumes a player
    could have access to every spell in the game as arcane,
    divine, primal AND sorcerous -- but paranoid is better
    than obscure memory corruption errors. */
    ls = (LearnableSpell*)malloc(sizeof(LearnableSpell) * (MAX_SPELLS + 1) * 4);

    /*
    sp: rID
    lv: uint8
    typ: uint8
    */
#define ADD_SPELL(sp,lv,typ)                    \
        {                                             \
    added = false;                              \
    for (k=0;k!=c;k++)                          \
    if (ls[k].spID == sp)                     \
    if (ls[k].Type == typ)                  \
        {                                     \
    ls[k].Level = min(ls[k].Level,lv);  \
    added = true;                       \
        }                                     \
    if (!added) {                               \
    ls[c].spID = sp;                          \
    ls[c].Level = lv;                         \
    ls[c].Type = typ;                         \
    c++;                                      \
        }                                         \
    ASSERT(c < (MAX_SPELLS*4));                 \
        }                                             

    c = 0;
    lev = 1;

    StatiIter(this)
        if (S->Nature == SPELL_ACCESS) {
            if (RES(S->eID)->GetList(SPELL_LIST, SpellList, MAX_SPELLS + 1)) {
                skip = false;
                /* 3 zeros serve as the null terminator. We can't use just
                one, because if we have an illegal referance in a class
                spell list (i.e., a spell not implemented yet, or a
                misspelled spell name), we don't want to terminate the
                entire list at that point. */
                for (i = 0; SpellList[i] || SpellList[i + 1] || SpellList[i + 2]; i++) {
                    /* Less than 256 is a spell level rather than a
                    spell entry. S->Mag stores the maximum level
                    of spell access. */
                    if (SpellList[i] == 0)
                        ;
                    else if (SpellList[i] < 50) {
                        lev = (int16)SpellList[i];
                        if ((int)SpellList[i] > S->Mag)
                            skip = true;
                        else
                            skip = false;
                        continue;
                    } else if (SpellList[i] > 1000 && SpellList[i] < 2000) {
                        int16 Source = (int16)SpellList[i] - 1000;
                        for (sp = 0; sp != theGame->LastSpell(); sp++) {
                            spID = theGame->SpellID(sp);
                            if (TEFF(spID)->Level > S->Mag)
                                continue;
                            if (TEFF(spID)->HasSource((int8)Source)) {
                                /* If the spell is mentioned elsewhere on *this* list,
                                we want to avoid adding it twice. The rationale for
                                this is lists that alter levels and leave everything
                                else at its default level. For example, Call Light
                                might be a priest 1 spell and a wizard 2 spell, so
                                we want to be able to put in the wiz list:
                                ALL_SPELLS_FROM_SOURCE(AI_WIZARDRY)
                                2 $"call light"
                                and have call light be level two, not be entered twice
                                as both levels one and two. */
                                for (j = 0; SpellList[j]; j++)
                                    if (SpellList[j] == spID)
                                        goto SkipThisAdd;
                                ADD_SPELL(spID, TEFF(spID)->Level, S->Val);
                            SkipThisAdd:
                                ;
                            }
                        }

                    } else if (SpellList[i] == 100) {
                        for (sp = 0; sp != theGame->LastSpell(); sp++) {
                            spID = theGame->SpellID(sp);
                            if (TEFF(spID)->Level > S->Mag)
                                continue;
                            if (TEFF(spID)->HasSource((int8)SpellList[i + 1]))
                                if (TEFF(spID)->Schools & SpellList[i + 2]) {
                                    /* If the spell is mentioned elsewhere on *this* list,
                                    we want to avoid adding it twice. The rationale for
                                    this is lists that alter levels and leave everything
                                    else at its default level. For example, Call Light
                                    might be a priest 1 spell and a wizard 2 spell, so
                                    we want to be able to put in the wiz list:
                                    ALL_SPELLS_FROM_SOURCE(AI_WIZARDRY)
                                    2 $"call light"
                                    and have call light be level two, not be entered twice
                                    as both levels one and two, even thhough it's resource
                                    says level one. */
                                    for (j = 0; SpellList[j]; j++)
                                        if (SpellList[j] == spID)
                                            goto SkipThisAdd2;
                                    ADD_SPELL(spID, TEFF(spID)->Level, S->Val);
                                SkipThisAdd2:
                                    ;
                                }
                        }
                        i += 2;
                    } else if (SpellList[i] && !skip) {
                        ADD_SPELL(SpellList[i], (uint8)lev, (uint8)S->Val)
                    }
                }
            }
        }
    StatiIterEnd(this)

    qsort(ls, c, sizeof(LearnableSpell), &CompareLSpells);

    /* double-null terminator */
    ls[c].spID = 0;
    ls[c].Level = 0;
    ls[c].Type = 0;
    c++;
    ls[c].spID = 0;
    ls[c].Level = 0;
    ls[c].Type = 0;
    c++;

    return ls;
}

/* inc-4999: the pending bit a learnable row's source re-picks at a full rest.
   Arcane rows use SP_PENDING (its name predates this phase); divine and primal
   rows get a bit of their own so a mark on one row survives the marks on the
   others. Bardic rows never re-pick, so they have no pending bit. */
static uint16 SpellPendBit(uint16 type) {
    switch (type) {
        case SP_ARCANE: return SP_PENDING;
        case SP_DIVINE: return SP_PEND_DIV;
        case SP_PRIMAL: return SP_PEND_PRI;
        default:        return 0;
    }
}

/* inc-4999: keep SP_KNOWN in step with the kind bits. A spell is known while
   it is held from at least one source; it stops being known when its last kind
   bit goes, unless a grant, domain or innate flag still makes it castable. */
static void SpellSyncKnown(uint32 *f) {
    if (*f & (SP_ARCANE | SP_DIVINE | SP_PRIMAL | SP_BARDIC | SP_INHERENT))
        *f |= SP_KNOWN;
    else if (!(*f & (SP_GRANTED | SP_DOMAIN | SP_INNATE | SP_TINNATE)))
        *f &= ~SP_KNOWN;
}

/* inc-g045 phase 2: the Learn Spells table labels each row with a long source
   name and orders rows by that label, alphabetically. */
static const char *LearnSrcLabel(uint16 kind) {
    switch (kind) {
        case SP_ARCANE: return "Arcane";
        case SP_DIVINE: return "Divine";
        case SP_PRIMAL: return "Primal";
        case SP_BARDIC: return "Bardic";
        default:        return "";
    }
}
static int16 LearnSrcRank(uint16 kind) {
    switch (kind) {
        case SP_ARCANE: return 0;   /* Arcane */
        case SP_BARDIC: return 1;   /* Bardic */
        case SP_DIVINE: return 2;   /* Divine */
        case SP_PRIMAL: return 3;   /* Primal */
        default:        return 4;
    }
}

bool Player::LearnSpell(bool left) {
    bool areSpells, noBook, hasBook, known, marked, reMem, locked, inherent;
    bool anyReMem, changed, learnedFill, reChanged, markable, heldNow;
    int16 i, n, L, cap, bardHeld, nRows, nEmitted;
    int32 sn;
    uint32 f, before, fl, pendBit;
    int8 color;
    Item *it;
    LearnableSpell *ls = CalcSpellAccess();
    unsigned char *st = NULL;
    int16 *ord = NULL, k;
    LearnRow *rows = NULL;
    int16 myCap[10];
    String levelReason[10];
    const char *replayKey, *reason;

    /* Row state, one byte per ls entry. */
    enum { LS_PASS = 1, LS_REMEM = 2, LS_LOCKED = 4, LS_NOBOOK = 8,
           LS_MARK = 16, LS_EMIT = 32 };

    if (ls[0].spID == 0) {
        /* The more technically correct message would be, "You have no levels
           in classes that grant you a spell list.", but let's not confuse
           the new player. */
        if (CasterLev()) {
            IPrint("You have casting ability but no class spell "
                "list. This is a bug or an oversight in class design.");
            free(ls);
            return false;
        }

        IPrint("You have no spellcasting ability.");
        free(ls);
        return false;
    }

    for (n = 0; ls[n].spID; n++)
        ;
    st = (unsigned char*)calloc(n + 1, 1);
    if (!st) {
        Error("LearnSpell: out of memory");
        free(ls);
        return false;
    }
    /* inc-g045 phase 2: row order inside a level is by source (alphabetical by
       the source label: Arcane, Bardic, Divine, Primal), then by spell name,
       case-insensitive. "Mark the first K rows" stays deterministic. */
    ord = (int16*)calloc(n + 1, sizeof(int16));
    if (!ord) {
        Error("LearnSpell: out of memory");
        free(ls);
        free(st);
        free(ord);
        return false;
    }
    for (i = 0; i < n; i++) {
        for (k = i; k > 0; k--) {
            int sr = LearnSrcRank(ls[ord[k-1]].Type)
                   - LearnSrcRank(ls[i].Type);
            int cmp = sr ? sr
                         : strcasecmp(NAME(ls[ord[k-1]].spID), NAME(ls[i].spID));
            if (cmp < 0 || (cmp == 0 && ls[ord[k-1]].Type <= ls[i].Type))
                break;
            ord[k] = ord[k-1];
        }
        ord[k] = i;
    }

    /* Pass 0: filters and classification. */
    areSpells = false;
    for (i = 0; i < n; i++) {
        /* Elves can't learn Necromancy spells. */
        if (isMType(MA_ELF) && (TEFF(ls[i].spID)->Schools & SC_NEC)
            && !(TEFF(ls[i].spID)->Schools & SC_ABJ))
            continue;

        if (ls[i].Level > 9 || ls[i].Level < 1)
            continue;

        if (ls[i].Type != SP_ARCANE && ls[i].Type != SP_DIVINE
            && ls[i].Type != SP_PRIMAL && ls[i].Type != SP_SORCERY
            && ls[i].Type != SP_BARDIC) {
            Error("Spell with strange Type!");
            free(ls);
            free(st);
            free(ord);
            return false;
        }

        sn = theGame->SpellNum(ls[i].spID);
        f = Spells[sn];
        L = ls[i].Level;
        pendBit = SpellPendBit(ls[i].Type);
        /* This row is held from its own source; SP_KNOWN alone would say the
           spell is held from *some* source, which may be a different row. */
        known = (f & ls[i].Type) != 0;

        /* Do we have the chart level to even consider this
        spell as an option? */
        if ((SAL(ls[i].Level) > AbilityLevel(CA_SPELLCASTING))
            && !HasStati(BONUS_SLOTS,min(9,max(1,ls[i].Level)))
            && !(f & (ls[i].Type | pendBit)))
            continue;

        /* A level with no slots still shows the spells already held or pending there. */
        if (SpellSlots[L-1] + BonusSlots[L-1] == 0 && !(f & (ls[i].Type | pendBit)))
            continue;

        /* Clerics and other divine casters can't learn spells
        that conflict with their own alignment. */
        if (ls[i].Type == SP_DIVINE) {
            TEffect *te = TEFF(ls[i].spID);
            if (te->HasFlag(EF_GOOD) && isMType(MA_EVIL))
                continue;
            if (te->HasFlag(EF_EVIL) && isMType(MA_GOOD))
                continue;
            if (te->HasFlag(EF_LAWFUL) && isMType(MA_CHAOTIC))
                continue;
            if (te->HasFlag(EF_CHAOTIC) && isMType(MA_LAWFUL))
                continue;
        }

        /* This is SLOW, SLOW, SLOW... but I don't think it's an issue
        with modern computers, since it happens only once when the
        player brings up the Learn Spell menu. If high-level mages
        get noticable delays when opening Learn Spell, I'll rewrite
        this test. */
        hasBook = false;
        if (ls[i].Type == SP_ARCANE)
            hasBook = HasBookFor(sn);
        noBook = (ls[i].Type == SP_ARCANE) && !hasBook;

        areSpells = true;
        inherent = (f & SP_INHERENT) != 0;
        if (!inherent && noBook && !(f & (ls[i].Type | pendBit))
            && !Opt(OPT_SHOW_ALL_SPELLS))
            continue;

        st[i] = LS_PASS;
        if (inherent) {
            /* An inherent spell is always shown, locked, and never counts
               toward a level's slot cap. */
            st[i] |= LS_LOCKED;
            if (noBook)
                st[i] |= LS_NOBOOK;
            continue;
        }
        /* A row re-picks at a full rest when its source memorizes: arcane,
           divine and primal. A bard's known spells are permanent. */
        if ((ls[i].Type == SP_ARCANE || ls[i].Type == SP_DIVINE
            || ls[i].Type == SP_PRIMAL) && !(f & (SP_GRANTED|SP_DOMAIN)))
            st[i] |= LS_REMEM;
        /* Granted and domain rows are locked outright; a held bardic row is
           locked too, since a bard's learned spells never change. */
        if ((f & (SP_GRANTED|SP_DOMAIN)) || (!(st[i] & LS_REMEM) && known))
            st[i] |= LS_LOCKED;
        if (noBook)
            st[i] |= LS_NOBOOK;
    }

    /* inc-g045 phase 2: build the LearnRow array, one row per emitted spell,
       grouped by level 1-9 in the new sort order, plus cap[L]. */
    anyReMem = false;
    markable = false;
    nEmitted = 0;
    myCap[0] = 0;
    for (L = 1; L <= 9; L++)
        myCap[L] = 0;
    rows = new LearnRow[n + 1];
    for (L = 1; L <= 9; L++) {
        nRows = 0;
        bardHeld = 0;
        for (i = 0; i < n; i++) {
            if (!(st[i] & LS_PASS) || ls[i].Level != L)
                continue;
            nRows++;
            /* Only a held bardic version occupies a slot permanently: arcane,
               divine and primal versions are all re-picked at a full rest, so
               their slots stay available to the checklist. Count only the
               spell's own bardic row, or a spell that also sits on another
               list would be counted once per row. */
            if (ls[i].Type != SP_BARDIC)
                continue;
            f = Spells[theGame->SpellNum(ls[i].spID)];
            if ((f & SP_INHERENT))
                continue;
            if ((f & SP_BARDIC) && !(f & (SP_GRANTED|SP_DOMAIN)))
                bardHeld++;
        }
        if (nRows == 0)
            continue;

        cap = SpellSlots[L-1] + BonusSlots[L-1] - bardHeld;
        if (cap < 0)
            cap = 0;
        myCap[L] = cap;

        levelReason[L] = Format("Level %d has no free slot.", (int)L);

        for (k = 0; k < n; k++) {
            i = ord[k];
            if (!(st[i] & LS_PASS) || ls[i].Level != L)
                continue;

            sn = theGame->SpellNum(ls[i].spID);
            f = Spells[sn];
            reMem = (st[i] & LS_REMEM) != 0;
            locked = (st[i] & LS_LOCKED) != 0;
            noBook = (st[i] & LS_NOBOOK) != 0;
            pendBit = SpellPendBit(ls[i].Type);
            known = (f & ls[i].Type) != 0;
            inherent = (f & SP_INHERENT) != 0;

            fl = 0;
            color = 0;
            reason = NULL;
            if (inherent) {
                fl |= MO_LOCKED;
                reason = "This spell is inherent and stays.";
            } else if (locked) {
                fl |= MO_LOCKED;
                if (f & (SP_GRANTED|SP_DOMAIN))
                    reason = "This spell is a class grant and stays.";
                else
                    reason = "Your learned bardic spells are permanent.";
            }
            if (noBook) {
                fl |= MO_NOMARK;
                color = BLUE;
                if (!reason)
                    reason = "You carry no spellbook with this spell.";
            } else if (reMem && known) {
                color = CYAN;
            } else if (locked) {
                color = GREY;
            }

            if (inherent)
                marked = false;
            else if (reMem) {
                if (left)
                    marked = known;
                else
                    marked = (f & pendBit) != 0;
            } else {
                marked = known;
            }

            /* Creation mode re-prompts only while a row can take a mark. */
            if (!locked && !(fl & MO_NOMARK))
                markable = true;
            if ((fl & MO_NOMARK) && marked)
                markable = true;

            {
                LearnRow *r = &rows[nEmitted];
                bool imm = (!reMem && !locked) || left;
                bool isNoMark = (fl & MO_NOMARK) != 0;

                r->Val = i + 1;
                r->Level = ls[i].Level;
                r->Spell = NAME(ls[i].spID);
                r->Source = LearnSrcLabel(ls[i].Type);
                r->School = "";
                for (int32 si = 0; SchoolNames[si].Text; si++)
                    if (TEFF(ls[i].spID)->Schools & SchoolNames[si].Val) {
                        r->School = SchoolNames[si].Text;
                        break;
                    }
                r->Mana = getSpellMana(ls[i].spID, 0, NULL, ls[i].Type);
                r->isMarked = marked;
                r->wasMarked = marked;
                r->Locked = locked;
                r->NoMark = isNoMark;
                r->Immediate = imm;
                r->Color = color;
                r->Reason = reason ? reason : "";
                r->Desc = TEFF(ls[i].spID)->Describe(thisp);

                /* Status strings, first match wins. */
                if (inherent) {
                    r->StatusMarked = "Inherent";
                    r->StatusUnmarked = "Inherent";
                } else if (f & (SP_GRANTED|SP_DOMAIN)) {
                    r->StatusMarked = "Class grant";
                    r->StatusUnmarked = "Class grant";
                } else if (locked) {
                    r->StatusMarked = "Bardic";
                    r->StatusUnmarked = "Bardic";
                } else if (isNoMark && !known) {
                    r->StatusMarked = "No spellbook";
                    r->StatusUnmarked = "No spellbook";
                } else if (imm) {
                    if (left && known) {
                        r->StatusMarked = "Memorized";
                        r->StatusUnmarked = "";
                    } else {
                        r->StatusMarked = "Learn now";
                        r->StatusUnmarked = "";
                    }
                } else if (reMem && known) {
                    r->StatusMarked = noBook ? "Needs book" : "Memorized";
                    r->StatusUnmarked = "Forget at rest";
                } else if (reMem && !known) {
                    r->StatusMarked = "Learn at rest";
                    r->StatusUnmarked = "";
                } else {
                    r->StatusMarked = "";
                    r->StatusUnmarked = "";
                }
            }
            st[i] |= LS_EMIT;
            nEmitted++;
            if (reMem)
                anyReMem = true;
        }
    }

    if (nEmitted == 0) {
        if (!areSpells)
            IPrint("There are no remaining unlearned spells on your class "
                "spell list (or lists) that you have open slots for.");
        else
            IPrint("You have no spellbooks with unlearned spells for the "
                "spell slots you have open.");
        delete[] rows;
        free(ls);
        free(st);
        free(ord);
        return false;
    }

    replayKey = left
        ? "Choose your starting spells (Space marks, Tab next level, Enter confirms)"
        : (anyReMem
            ? "Choose spells for your next rest (Space marks, Tab next level, Enter confirms)"
            : "Learn spells (Space marks, Tab next level, Enter confirms)");

    /* The table is one decision: the spells it keeps marked, named
       `<spell> [source]` and listed in the order they are learned (the order
       of the apply loop below, which is the spell list's own order). A source
       that holds them replaces the table; LearnTable still records and
       replays through RInf.Rsp when it runs. */
    {
        CreationPickList learnPick;
        std::vector<int32> chosen;
        bool tableRan = false, tableOk = true;
        for (k = 1; k <= n; k++)
            for (i = 0; i < nEmitted; i++)
                if (rows[i].Val == k && !rows[i].Locked) {
                    std::string nm = std::string((const char*)rows[i].Spell) + " ["
                        + (const char*)rows[i].Source + "]";
                    learnPick.Add(nm.c_str(), rows[i].Val);
                }
        SourcedPick(CK_SPELL_LEARN, learnPick, chosen,
            [&](std::vector<int32> &out) {
                tableRan = true;
                tableOk = MyTerm->LearnTable(rows, nEmitted, myCap, left, replayKey,
                                             "help::magic,LE");
                if (!tableOk)
                    return false;
                for (int16 v = 1; v <= n; v++)
                    for (int16 r = 0; r < nEmitted; r++)
                        if (rows[r].Val == v && rows[r].isMarked && !rows[r].Locked)
                            out.push_back(rows[r].Val);
                return true;
            });
        /* A build's file states every spell. With no spell_learn line left
           and a free slot, the creation loop asks again forever (inc-xgs1x). */
        if (!tableRan && left && chosen.empty() && markable
                && CreationSourceNow() == &CreationFileSource())
            CreationBuildFail("spell_learn: a spell slot is free and the file states no more "
                "spells; add a spell_learn line");
        if (!tableRan) {
            for (i = 0; i < nEmitted; i++)
                if (!rows[i].Locked)
                    rows[i].isMarked = false;
            for (size_t c = 0; c != chosen.size(); c++)
                for (i = 0; i < nEmitted; i++)
                    if (!rows[i].Locked && rows[i].Val == chosen[c])
                        rows[i].isMarked = true;
        }
        if (!tableOk) {
            delete[] rows;
            free(ls);
            free(st);
            free(ord);
            return false;
        }
    }

    /* A row's LS_MARK is set when its LearnRow is marked after the table. */
    for (i = 0; i < nEmitted; i++)
        if (rows[i].isMarked && rows[i].Val >= 1 && rows[i].Val <= n
            && (st[rows[i].Val - 1] & LS_EMIT))
            st[rows[i].Val - 1] |= LS_MARK;
    delete[] rows;

    /* Apply the marks. Locked rows never change. */
    changed = false;
    learnedFill = false;
    reChanged = false;
    for (i = 0; i < n; i++) {
        if (!(st[i] & LS_EMIT))
            continue;

        sn = theGame->SpellNum(ls[i].spID);
        L = ls[i].Level;
        marked = (st[i] & LS_MARK) != 0;
        pendBit = SpellPendBit(ls[i].Type);
        before = Spells[sn];
        heldNow = false;

        /* An inherent spell is never cleared or marked: leave all its flags. */
        if (Spells[sn] & SP_INHERENT)
            continue;

        if (st[i] & LS_REMEM) {
            if (!left) {
                /* inc-5p2z: a divine/primal pick into a free slot is held at
                   once; a swap (or no free slot) stays pending, taking effect
                   at the next full rest. */
                if (marked && (ls[i].Type == SP_DIVINE || ls[i].Type == SP_PRIMAL)
                    && !(Spells[sn] & ls[i].Type)
                    && SpellsLearned[L-1] < SpellSlots[L-1] + BonusSlots[L-1]) {
                    Spells[sn] |= ls[i].Type | pendBit;
                    SpellsLearned[L-1]++;
                    SpellSyncKnown(&Spells[sn]);
                    heldNow = true;
                } else if (marked) {
                    Spells[sn] |= pendBit;
                } else {
                    Spells[sn] &= ~pendBit;
                }
            } else if (marked && !(Spells[sn] & ls[i].Type)) {
                Spells[sn] |= ls[i].Type | pendBit;
                SpellsLearned[L-1]++;
                SpellSyncKnown(&Spells[sn]);
            } else if (!marked && (Spells[sn] & ls[i].Type)) {
                Spells[sn] &= ~(ls[i].Type | pendBit);
                if (SpellsLearned[L-1] > 0)
                    SpellsLearned[L-1]--;
                SpellSyncKnown(&Spells[sn]);
            } else if (marked) {
                Spells[sn] |= pendBit;
            }
        } else if (!(st[i] & LS_LOCKED) && marked) {
            if (!(Spells[sn] & ls[i].Type)) {
                Spells[sn] |= ls[i].Type;
                SpellsLearned[L-1]++;
                SpellSyncKnown(&Spells[sn]);
            }
        }

        if (Spells[sn] != before) {
            changed = true;
            if ((st[i] & LS_REMEM) && !heldNow)
                reChanged = true;
            else
                learnedFill = true;
        }
    }

    if (!left && learnedFill)
        IPrint("Learned.");
    if (!left && reChanged)
        IPrint("Your selection takes effect at your next full rest.");

    /* If we learn a spell we previously knew how to scribe scrolls of, we get
       the slot back and learn a new scroll spell. */
    if (changed)
        RecalcCraftFormulas();

    free(ls);
    free(st);
    free(ord);
    return left ? markable : changed;
}

/* inc-4999 Phase 3: apply every source's pending selection at a full rest.
   CalcSpellAccess gives one row per (spell, source); each row is judged on its
   OWN kind bit and pending bit, so forgetting one source's version never
   touches another source's version of the same spell.

   For a re-picking row (ARCANE, DIVINE or PRIMAL; bardic never changes):

     pend and held    the version stays held; nothing changes.
     pend, not held   the version becomes held (it is gained).
     held, not pend   the version is forgotten (its slot is freed).
     neither          nothing to do.

   An arcane row has one extra condition: a version can only become held while
   a carried spellbook holds the spell. A pending arcane row with no such book
   is NOT held (so a held version of it is forgotten), keeps SP_PENDING as the
   player's still-standing selection, and is named in one "could not memorize"
   message. Specialty grants (SP_GRANTED), domain spells (SP_DOMAIN) and every
   bardic row are never touched. */
void Player::ApplySpellSelection() {
    int16 i, L;
    int32 sn;
    uint32 f, kind, pendBit;
    bool changed, held, pend;
    String noBookList;
    LearnableSpell *ls = CalcSpellAccess();

    changed = false;

    for (i = 0; ls[i].spID; i++) {
        if (ls[i].Type != SP_ARCANE && ls[i].Type != SP_DIVINE
            && ls[i].Type != SP_PRIMAL)
            continue;

        sn = theGame->SpellNum(ls[i].spID);
        L = ls[i].Level;
        kind = ls[i].Type;
        pendBit = SpellPendBit(kind);

        f = Spells[sn];
        if (f & (SP_GRANTED | SP_DOMAIN))
            continue;
        if (f & SP_INHERENT)
            continue;

        held = (f & kind) != 0;
        pend = (f & pendBit) != 0;

        if (pend) {
            bool hasBook = (kind != SP_ARCANE);
            if (kind == SP_ARCANE)
                hasBook = HasBookFor(sn);

            if (hasBook) {
                if (!held) {
                    Spells[sn] |= kind;
                    SpellsLearned[L-1]++;
                    changed = true;
                    SpellSyncKnown(&Spells[sn]);
                }
            } else {
                /* No book: not held. Forget a held version, keep SP_PENDING
                   as the selection that still stands. */
                if (held) {
                    Spells[sn] &= ~kind;
                    if (SpellsLearned[L-1] > 0)
                        SpellsLearned[L-1]--;
                    changed = true;
                    SpellSyncKnown(&Spells[sn]);
                }
                if (noBookList.GetLength())
                    noBookList += ", ";
                noBookList += NAME(ls[i].spID);
            }
        } else if (held) {
            /* Held but not pending: this source forgot it. */
            Spells[sn] &= ~kind;
            if (SpellsLearned[L-1] > 0)
                SpellsLearned[L-1]--;
            changed = true;
            SpellSyncKnown(&Spells[sn]);
        }
    }

    free(ls);

    if (noBookList.GetLength())
        IPrint(Format("Without its spellbook you could not memorize: %s.",
            noBookList.GetData()));

    if (changed)
        RecalcCraftFormulas();

    /* inc-4999: the SPELLFLAG_PROBE diagnostic after a rest. */
    if (getenv("INCURSION_SPELLFLAG_PROBE"))
        SpellFlagProbe(false);
}

/* inc-2jd0: a spell the Inherent Spell feat may pick. sn is a spell index. */
bool Player::InherentPickable(int16 sn, LearnableSpell *access) {
    int16 L, i;
    uint32 f;
    bool arcane;
    LearnableSpell *ls;

    if (sn < 0 || sn >= (int16)theGame->LastSpell())
        return false;

    if (Spells[sn] & SP_INHERENT)
        return false;

    L = TEFF(theGame->SpellID(sn))->Level;
    if (L < 1 || L > 9)
        return false;

    f = Spells[sn];

    /* Arcane: carried in a spellbook, a free slot at its level, and on this
       player's arcane list. CalcSpellAccess gives one row per (spell, source),
       so ask it for an SP_ARCANE row for this spell rather than reading a
       stamped kind bit. */
    arcane = false;
    ls = access ? access : CalcSpellAccess();
    for (i = 0; ls[i].spID; i++)
        if (ls[i].Type == SP_ARCANE
            && theGame->SpellNum(ls[i].spID) == sn) {
            arcane = true;
            break;
        }
    if (!access)
        free(ls);

    if (arcane) {
        if (!HasBookFor(sn))
            return false;
        if (SpellSlots[L-1] + BonusSlots[L-1] <= 0)
            return false;
        return true;
    }

    /* Divine: held as a divine spell, or held as a domain spell. */
    return (f & (SP_DIVINE | SP_DOMAIN)) != 0;
}

bool Player::ChooseInherentSpell() {
    CreationPickList pl;
    int16 sn, L, nSpells, chosen, i;
    uint32 f;
    bool freed, arcane;
    LearnableSpell *ls;

    for (;;) {
        nSpells = 0;
        pl.Clear();
        /* inc-zg50j: one learnable-spell list per pass. */
        ls = CalcSpellAccess();
        for (sn = 0; sn < (int16)theGame->LastSpell(); sn++)
            if (InherentPickable(sn, ls)) {
                L = TEFF(theGame->SpellID(sn))->Level;
                MyTerm->LOption(Format("%s (level %d)", (const char*)NAME(theGame->SpellID(sn)), (int)L),
                    sn + 1);
                pl.Add(CreationFullName(theGame->SpellID(sn)).c_str(), sn + 1);
                nSpells++;
            }
        free(ls);

        if (nSpells == 0) {
            IPrint("You have no spell you can take as an inherent spell.");
            return false;
        }

        chosen = (int16)SourcedPick(CK_INHERENT_SPELL, pl, [&]() { return (int32)MyTerm->LMenu(MENU_BORDER, "Choose an inherent spell:", WIN_MENUBOX); });
        MyTerm->LOptionClear();

        if (chosen <= 0)
            continue;

        sn = chosen - 1;
        if (!InherentPickable(sn))
            continue;

        L = TEFF(theGame->SpellID(sn))->Level;
        f = Spells[sn];

        freed = false;
        if ((f & SP_KNOWN) && !(f & (SP_GRANTED | SP_DOMAIN))) {
            if (SpellsLearned[L-1] > 0)
                SpellsLearned[L-1]--;
            freed = true;
        }

        /* An inherent spell is held: SP_KNOWN stays, no pending bit and exactly
           one kind bit -- the source this pick is held from. inc-4999: a spell
           the player has not learned carries no kind bit, so the source comes
           from the player's list rows (as InherentPickable tests), not from the
           stamped bit. An arcane row wins; otherwise the pick is divine. */
        arcane = false;
        ls = CalcSpellAccess();
        for (i = 0; ls[i].spID; i++)
            if (ls[i].Type == SP_ARCANE
                && theGame->SpellNum(ls[i].spID) == sn) {
                arcane = true;
                break;
            }
        free(ls);

        Spells[sn] |= SP_INHERENT | SP_KNOWN;
        Spells[sn] &= ~(SP_PENDING | SP_PEND_DIV | SP_PEND_PRI);
        if (arcane)
            Spells[sn] = (Spells[sn] & ~(SP_DIVINE | SP_PRIMAL | SP_BARDIC))
                | SP_ARCANE;
        else
            Spells[sn] = (Spells[sn] & ~(SP_ARCANE | SP_PRIMAL | SP_BARDIC))
                | SP_DIVINE;

        /* If it was a known divine spell and we just freed its slot, offer the
           freed slot the same way level-up does. LearnSpell is the one
           checklist for all levels, so a single call offers the freed slot. */
        if (freed && (f & SP_DIVINE))
            LearnSpell(true);

        return true;
    }
}

/* inc-2jd0: a save made before the Inherent Spell change can hold a character
   with FT_INHERANT_SPELL but no spell with SP_INHERENT; ask for the pick now,
   the same as a new purchase. ChooseInherentSpell prints and returns false
   when nothing can be picked, so the condition stays true and the next load
   asks again. */
void Player::MigrateInherentSpell() {
    int16 sn;

    if (!HasFeat(FT_INHERANT_SPELL))
        return;
    for (sn = 0; sn < (int16)theGame->LastSpell(); sn++)
        if (Spells[sn] & SP_INHERENT)
            return;
    ChooseInherentSpell();
}

/* True when bookKind is a book kind this player carries but has not picked. */
bool Player::LucubrationPickable(rID bookKind) {
    /* The guard is port code (2dd7d5d3, inc-2jd0): ChooseLucubrationBook walks
       the pack and calls this, which walks it again. INVARIANT: the caller's
       walk survives this call. */
    InvCursorGuard invCursorGuard;
    if (!bookKind || RES(bookKind)->Type != T_TITEM || TITEM(bookKind)->IType != T_BOOK)
        return false;

    Item *it;
    bool carried = false;
    for (it = FirstInv(); it; it = NextInv())
        if (it->iID == bookKind) {
            carried = true;
            break;
        }
    if (!carried)
        return false;

    StatiIterNature(this, LUCUBRATION)
        if (IsLucubrationPick(S) && S->eID == bookKind)
            StatiIterBreakout(this, return false);
    StatiIterEnd(this)

    return true;
}

bool Player::ChooseLucubrationBook() {
    CreationPickList pl;
    rID kinds[64];
    int16 nKinds = 0, chosen, i;
    bool have;
    Item *it;

    for (it = FirstInv(); it; it = NextInv()) {
        if (TITEM(it->iID)->IType != T_BOOK)
            continue;
        if (!LucubrationPickable(it->iID))
            continue;
        have = false;
        for (i = 0; i < nKinds; i++)
            if (kinds[i] == it->iID) {
                have = true;
                break;
            }
        if (have)
            continue;
        if (nKinds < 64)
            kinds[nKinds++] = it->iID;
    }

    if (nKinds == 0) {
        IPrint("You carry no spellbook you have not already studied.");
        return false;
    }

    for (;;) {
        pl.Clear();
        for (i = 0; i < nKinds; i++) {
            MyTerm->LOption(NAME(kinds[i]), i + 1);
            pl.Add(CreationFullName(kinds[i]).c_str(), i + 1);
        }

        chosen = (int16)SourcedPick(CK_LUCUBRATION_BOOK, pl, [&]() { return (int32)MyTerm->LMenu(MENU_BORDER, "Choose a spellbook to study:", WIN_MENUBOX); });
        MyTerm->LOptionClear();

        if (chosen <= 0)
            continue;

        if (!LucubrationPickable(kinds[chosen - 1]))
            continue;

        GainPermStati(LUCUBRATION, NULL, SS_MISC, 0, 0, kinds[chosen - 1]);
        return true;
    }
}

/* True when the player can treat spell sn as present in a carried book: a
   carried item that lists the spell, or a valid Lucubration pick whose book
   kind lists it. sn is a spell index. */
bool Player::HasBookFor(int16 sn) {
    Item *it;
    rID sID, sID2 = theGame->SpellID(sn);

    for (it = FirstInv(); it; it = NextInv())
        if (it->HasSpell(sn))
            return true;

    StatiIterNature(this, LUCUBRATION)
        if (IsLucubrationPick(S))
            for (sID = TITEM(S->eID)->FirstRes(AN_SPELLS); sID; sID = TITEM(S->eID)->NextRes(AN_SPELLS))
                if (sID == sID2)
                    StatiIterBreakout(this, return true);
    StatiIterEnd(this)

    return false;
}

/* inc-j5yo revision-5 migration. Before the checklist change a Mage's known
   arcane spells were castable the moment LearnSpell set SP_KNOWN; now an
   arcane selection is SP_PENDING until the next full rest, and the two spells
   a specialist gets at first level are SP_GRANTED so the rest step leaves them
   alone (they use no slot and need no book). A file written before revision 5
   holds only SP_KNOWN bits, so on load we reconstruct which known arcane
   spells were the class grant and mark the rest pending.

   This changes NO other flag and NO SpellsLearned value: it only adds
   SP_GRANTED and SP_PENDING, so a spell that was memorized stays memorized
   until the rest step of the play session that follows. */
void Player::MigrateSpellFlagsRev5() {
    int16 c, school;
    int32 i, nSpells;
    rID spList[32];

    /* The class grant: exactly the two spells of the specialist school on the
       class's SPECIALTY_SPELLS list, and only where they already carry
       SP_KNOWN. The list is the same copy the chargen grant reads (the Phase 3
       block after EV_ADVANCE). */
    for (c = 0; c != 6; c++) {
        if (!ClassID[c])
            continue;
        if (!TCLASS(ClassID[c])->GetList(SPECIALTY_SPELLS, spList, 31))
            continue;
        for (nSpells = 0; nSpells < 31 && spList[nSpells]; nSpells++)
            ;
        if (nSpells < 18)
            continue;
        school = GetStatiVal(SPECIALTY_SCHOOL);
        if (school < 0 || school > 8)
            continue;
        if (Spells[theGame->SpellNum(spList[school*2])] & SP_KNOWN)
            Spells[theGame->SpellNum(spList[school*2])] |= SP_GRANTED;
        if (Spells[theGame->SpellNum(spList[school*2+1])] & SP_KNOWN)
            Spells[theGame->SpellNum(spList[school*2+1])] |= SP_GRANTED;
    }

    /* Everything else the old build knew how to cast was arcane and neither a
       granted spell nor a domain spell: that becomes the pending selection. */
    for (i = 0; i <= MAX_SPELLS; i++)
        if ((Spells[i] & (SP_KNOWN | SP_ARCANE)) == (SP_KNOWN | SP_ARCANE) &&
            !(Spells[i] & (SP_GRANTED | SP_DOMAIN | SP_INHERENT)))
            Spells[i] |= SP_PENDING;

    /* The caller runs SpellFlagProbe once after every migration in this load. */
}

/* SpellsLearned as rule 4 of the revision-6 migration counts it: one per held,
   non-granted, non-domain spell, at the level of its source's row (lowest if
   several). */
void Player::RecountSpellsLearned(LearnableSpell *ls) {
    int16 i, best;
    int32 sn;
    uint32 kind;

    for (i = 0; i < 10; i++)
        SpellsLearned[i] = 0;
    for (sn = 0; sn <= MAX_SPELLS; sn++) {
        uint32 f = Spells[sn];
        if (!(f & SP_KNOWN) || (f & (SP_GRANTED | SP_DOMAIN | SP_INHERENT)))
            continue;
        kind = f & (SP_ARCANE | SP_DIVINE | SP_PRIMAL | SP_BARDIC);
        if (!kind)
            continue;
        best = -1;
        for (i = 0; ls[i].spID; i++) {
            if (theGame->SpellNum(ls[i].spID) != sn)
                continue;
            if (ls[i].Type != kind)
                continue;
            if (best < 0 || ls[i].Level < best)
                best = ls[i].Level;
        }
        if (best >= 1 && best <= 9)
            SpellsLearned[best-1]++;
    }
}

/* inc-i2b3n: runs on every load. The Ranger's SPELL_ACCESS stati (saved with
   the character, granted once at level-up) is divine, not bardic. A spell held
   as bardic that no Bard row grants but a divine row does is held as divine
   (only when this load flipped that status, never a Lore gift),
   pending, so the first rest changes nothing. A spell a Bard row still grants
   stays bardic. */
void Player::ReconcileBardicToDivine() {
    int32 sn;
    int16 i;
    bool moved = false;
    rID ranger = FIND("Ranger");
    LearnableSpell *ls;

    StatiIterNature(this, SPELL_ACCESS)
        if (S->Source == SS_CLAS && S->Val == SP_BARDIC && S->eID == ranger) {
            S->Val = SP_DIVINE;
            moved = true;
        }
    StatiIterEnd(this)
    if (!moved)
        return;     /* only an old-save ranger has spells to move */
    moved = false;
    ls = CalcSpellAccess();

    for (sn = 0; sn <= MAX_SPELLS; sn++) {
        bool hasBardic = false, hasDivine = false;
        if (!(Spells[sn] & SP_BARDIC) ||
            (Spells[sn] & (SP_GRANTED | SP_DOMAIN | SP_INHERENT)))
            continue;
        for (i = 0; ls[i].spID; i++) {
            if (theGame->SpellNum(ls[i].spID) != sn)
                continue;
            if (ls[i].Type == SP_BARDIC) hasBardic = true;
            if (ls[i].Type == SP_DIVINE) hasDivine = true;
        }
        if (hasBardic || !hasDivine)
            continue;
        /* a temporary Lore gift is bardic by design: leave it */
        {
            bool gift = false;
            rID lore[2] = { FIND("Aiswin's Lore"), FIND("Maeve's Lore") };
            StatiIterNature(this, EFF_FLAG1)
                for (i = 0; i < 2; i++)
                    if (lore[i] && S->eID == lore[i] && S->Val == sn)
                        gift = true;
            StatiIterEnd(this)
            if (gift)
                continue;
        }
        Spells[sn] &= ~SP_BARDIC;
        Spells[sn] |= SP_DIVINE | SpellPendBit(SP_DIVINE);
        SpellSyncKnown(&Spells[sn]);
        moved = true;
    }
    if (moved)
        RecountSpellsLearned(ls);
    free(ls);
}

/* inc-4999 revision-6 migration. Revision 6 redefines a kind bit (SP_ARCANE,
   SP_DIVINE, SP_PRIMAL, SP_BARDIC) in Player::Spells[] to mean "held from that
   source" and tracks pending per source (SP_PENDING arcane, SP_PEND_DIV,
   SP_PEND_PRI primal; bardic has none). A file written before revision 6
   carries the old meaning: every spell on any of the character's class lists
   was stamped with that list's kind bit, learned or not, so on load a spell
   that was never learned reads as held.

   The rules (owner ruling, design rule 6 of bead inc-4999):
     - Unknown spells lose every kind bit and every pending bit.
     - A known spell keeps exactly one kind bit, chosen from its rows.
     - A known, non-granted/non-domain spell is left pending on its chosen
       source, so the first rest changes nothing.
     - SpellsLearned is recomputed from the surviving held spells.

   CalcSpellAccess() no longer writes Spells[]; it is called once here for the
   per-(spell, source) rows and the result is freed. */
void Player::MigrateSpellFlagsRev6() {
    int16 i, best;
    uint32 kind, chosen, chosenPend;
    int32 sn;
    bool differs;
    LearnableSpell *ls = CalcSpellAccess();
    uint8 oldLearned[10];

    for (i = 0; i < 10; i++)
        oldLearned[i] = SpellsLearned[i];

    /* Rule 1: an unknown spell holds nothing. The old build stamped a kind
       bit on every spell of every class list, so this is what "unlearns" the
       spells the character never learned. */
    for (i = 0; i <= MAX_SPELLS; i++) {
        if (Spells[i] & (SP_KNOWN | SP_INHERENT))
            continue;
        Spells[i] &= ~(SP_ARCANE | SP_DIVINE | SP_PRIMAL | SP_BARDIC
            | SP_PENDING | SP_PEND_DIV | SP_PEND_PRI);
    }

    /* bead inc-4999, owner ruling of 2026-10-17: the class grants a new
       character gets through GainSpell (a Priest's Bless and Cure Light
       Wounds, lib/classes.irh; a Druid's Summon Nature's Ally I and Cure
       Light Wounds) carry SP_GRANTED. A save written before revision 5 never
       had it, so restore it here for a spell the character already holds.
       SP_GRANTED leaves the spell locked in the Learn Spell checklist, using
       no slot; Rules 2-4 below then give it no pending bit and keep it out of
       SpellsLearned. The kind bit set beside it keeps the grant's own source
       (a granted Bless keeps SP_DIVINE, a Druid's grants SP_PRIMAL). */
    {
        rID sp;
        bool isPriest = LevelAs(FIND("Priest")) > 0;
        bool isDruid = LevelAs(FIND("Druid")) > 0;
        struct { bool grant; uint16 kind; const char *name; } grants[4] = {
            { isPriest, SP_DIVINE, "bless" },
            { isPriest, SP_DIVINE, "cure light wounds" },
            { isDruid,  SP_PRIMAL, "summon nature's ally i" },
            { isDruid,  SP_PRIMAL, "cure light wounds" },
        };
        int g;
        for (g = 0; g < 4; g++) {
            if (!grants[g].grant)
                continue;
            sp = FIND(grants[g].name);
            if (!sp)
                continue;
            sn = theGame->SpellNum(sp);
            if (sn <= 0 || sn > MAX_SPELLS)
                continue;
            if (Spells[sn] & SP_KNOWN)
                Spells[sn] |= SP_GRANTED | grants[g].kind;
        }
    }

    /* Rule 2 and 3: each known spell keeps one source. */
    for (sn = 0; sn <= MAX_SPELLS; sn++) {
        uint32 f = Spells[sn];
        if (!(f & (SP_KNOWN | SP_INHERENT)))
            continue;

        /* An inherent spell is held like a grant: it is known, keeps exactly
           one source and takes no pending bit. */
        if (f & SP_INHERENT)
            Spells[sn] |= SP_KNOWN;

        /* a. A domain spell is divine. */
        if (f & SP_DOMAIN) {
            chosen = SP_DIVINE;
        } else {
            /* b/c. Collect the sources of this spell's ls[] rows. A row whose
               Type is not one of the four kinds (a sorcery row) carries no
               kind bit and is not a source. */
            bool hasArcane = false, hasDivine = false, hasPrimal = false;
            bool hasBardic = false;
            for (i = 0; ls[i].spID; i++) {
                if (theGame->SpellNum(ls[i].spID) != sn)
                    continue;
                switch (ls[i].Type) {
                    case SP_ARCANE: hasArcane = true; break;
                    case SP_DIVINE: hasDivine = true; break;
                    case SP_PRIMAL: hasPrimal = true; break;
                    case SP_BARDIC: hasBardic = true; break;
                    default: break;
                }
            }
            if (hasArcane && (hasDivine || hasPrimal || hasBardic)) {
                /* Several sources and arcane is among them: arcane wins only
                   when a carried item holds the spell (as LearnSpell's hasBook
                   test does). Otherwise the first non-arcane source, in
                   divine, then primal, then bardic order. */
                bool hasBook = HasBookFor((int16)sn);
                if (hasBook)
                    chosen = SP_ARCANE;
                else if (hasDivine)
                    chosen = SP_DIVINE;
                else if (hasPrimal)
                    chosen = SP_PRIMAL;
                else
                    chosen = SP_BARDIC;
            } else if (hasArcane) {
                chosen = SP_ARCANE;
            } else if (hasDivine) {
                chosen = SP_DIVINE;
            } else if (hasPrimal) {
                chosen = SP_PRIMAL;
            } else if (hasBardic) {
                chosen = SP_BARDIC;
            } else {
                /* d. No row at all (a script grant or innate spell off every
                   list): keep whichever kind bits it has now; if it has none,
                   leave it with none. */
                chosen = f & (SP_ARCANE | SP_DIVINE | SP_PRIMAL | SP_BARDIC);
            }
        }

        Spells[sn] &= ~(SP_ARCANE | SP_DIVINE | SP_PRIMAL | SP_BARDIC
            | SP_PENDING | SP_PEND_DIV | SP_PEND_PRI);
        Spells[sn] |= chosen;
        if (!(f & (SP_GRANTED | SP_DOMAIN | SP_INHERENT))) {
            chosenPend = SpellPendBit(chosen);
            Spells[sn] |= chosenPend;
        }
    }

    /* Rule 4: recompute SpellsLearned, one per held, non-granted, non-domain
       spell, at the level of its chosen source's row (lowest if several). */
    for (i = 0; i < 10; i++)
        SpellsLearned[i] = 0;
    for (sn = 0; sn <= MAX_SPELLS; sn++) {
        uint32 f = Spells[sn];
        if (!(f & SP_KNOWN) || (f & (SP_GRANTED | SP_DOMAIN | SP_INHERENT)))
            continue;
        kind = f & (SP_ARCANE | SP_DIVINE | SP_PRIMAL | SP_BARDIC);
        if (!kind)
            continue;
        best = -1;
        for (i = 0; ls[i].spID; i++) {
            if (theGame->SpellNum(ls[i].spID) != sn)
                continue;
            if (ls[i].Type != kind)
                continue;
            if (best < 0 || ls[i].Level < best)
                best = ls[i].Level;
        }
        if (best >= 1 && best <= 9)
            SpellsLearned[best-1]++;
    }

    differs = false;
    for (i = 0; i < 10; i++)
        if (oldLearned[i] != SpellsLearned[i])
            differs = true;
    /* inc-4999: the SPELLFLAG_MIGRATE6 learned-differs diagnostic. */
    if (getenv("INCURSION_SPELLFLAG_PROBE"))
        Error("SPELLFLAG_MIGRATE6 learned_differs=%d", differs ? 1 : 0);

    free(ls);
}

/* The INCURSION_SPELLFLAG_PROBE diagnostic, off unless the variable is set.
   One line per spell index whose whole flag word is non-zero, then a summary
   line carrying whether this call followed a migration and the file's
   revision. Written through Error() so it lands in the run's logs/errors.log
   beside every other probe. Uses the same NAME() spelling the character sheet
   draws, with spaces turned to underscores so the line stays one token per
   fact. The trailing idx= and raw= fields were appended (inc-vqla phase 2) so
   an oracle can compare a pre-widening save's uint16 flag words, read
   independently from the file, against what the loader actually restored; the
   earlier fields are unchanged so every existing grep still parses. Bead
   inc-j5yo. */
void Player::SpellFlagProbe(bool migrated) {
    if (!getenv("INCURSION_SPELLFLAG_PROBE"))
        return;
    for (int32 i = 0; i <= MAX_SPELLS; i++) {
        char nm[160];
        const char *s;
        int32 j;
        uint32 fl;
        fl = Spells[i];
        /* inc-vqla: print every index whose whole flag word is non-zero, not
           only those carrying a bit named in this probe. Phase 2's old-save
           oracle (tools/check_spells_widen.sh) compares the raw words the file
           carries to these lines, so an unnamed bit must not be invisible. */
        if (!fl)
            continue;
        /* NAME() can yield a temporary String whose cast to const char* is
           only valid inside the full expression that produced it, so the
           copy below is made from `sn`, a String that owns its buffer. */
        String sn = NAME(theGame->SpellID((int16)i));
        for (j = 0, s = (const char*)sn; *s && j < (int32)sizeof(nm) - 1;
             s++, j++)
            nm[j] = (*s == ' ') ? '_' : *s;
        nm[j] = '\0';
        Error("SPELLFLAG_PROBE %s known=%d pending=%d granted=%d domain=%d "
            "arcane=%d divine=%d primal=%d bardic=%d pend_div=%d pend_pri=%d "
            "idx=%d raw=0x%08X",
            nm, (fl & SP_KNOWN) ? 1 : 0, (fl & SP_PENDING) ? 1 : 0,
            (fl & SP_GRANTED) ? 1 : 0, (fl & SP_DOMAIN) ? 1 : 0,
            (fl & SP_ARCANE) ? 1 : 0, (fl & SP_DIVINE) ? 1 : 0,
            (fl & SP_PRIMAL) ? 1 : 0, (fl & SP_BARDIC) ? 1 : 0,
            (fl & SP_PEND_DIV) ? 1 : 0, (fl & SP_PEND_PRI) ? 1 : 0,
            (int)i, (unsigned)fl);
    }
    Error("SPELLFLAG_PROBE migrated=%d rev=%d", migrated ? 1 : 0,
        (int)SaveV1_FileRevision());
}
