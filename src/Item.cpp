/* ITEM.CPP -- See the Incursion LICENSE file for copyright information.

     Contains all the member functions for the Item class that
   do not thematically fit elsewhere (GenItem in Encounter.Cpp),
   as well as the member functions for derived classes Weapon,
   Armour, Food, Corpse, etc.

     Item::Item(rID _iID,int16 _Type)
     Item::Item(Item *i)
     Item* Item::Create(rID iID)
     void Item::SetFlavors()
     Item* Item::TakeOne()
     Item* Item::TryStack(Item*i)
     Item* Item::TryStack(Map *m, int16 x, int16 y)
     bool Item::operator==(Item &i)
     void Item::MakeMagical(rID _eID, int16 spe)
     void Item::MakeKnown(uint8 k)
     void Item::VisibleID(Creature *user)
     EvReturn Item::Event(EventInfo &e)
     bool Item::isActivatable()
     bool Item::isEdible(Creature *p)
     int16 Item::Material()
     void Player::IdentByTrial(Item *it, int16 Quality)
     bool Item::allowedSlot(int16 slot)
     bool Item::activeSlot(int16 slot)
     int16 Item::Hardness(int8 DType)
     bool Item::isCorporeal()
     bool Item::isMetallic()
     bool Item::isOrganic()
     EvReturn Item::Damage(EventInfo &e)

     Corpse::Corpse(Creature *c, int16 _Type)
     int32 Corpse::Weight()
     EvReturn Food::Eat(EventInfo &e)
     EvReturn Corpse::Event(EventInfo &e)
     EvReturn Food::Event(EventInfo &e)
     EvReturn Weapon::Event(EventInfo &e)
     EvReturn Creature::LoadCrossbow(EventInfo &e)
     EvReturn Armour::Event(EventInfo &e)
     int16 Armour::ArmVal(int16 typ)
     uint32 Creature::ArmourType()
     Dice Weapon::SDmg()
     Dice Weapon::LDmg()
     bool Item::HasSpell(uint16 sp)
     int16 Item::ItemLevel()
     int16 Weapon::ItemLevel()
     bool Weapon::QualityOK(uint32 q,uint8 lev)
     void Weapon::AddQuality(int8 q)
     int16 Weapon::Material()
     int16 Weapon::Size(bool wield)
     int16 Weapon::Threat(Creature* cr)
     int16 Weapon::CritMult(Creature* cr)
     int16 Weapon::RangeInc()
     int16 Weapon::DamageType()
     int32 Weapon::Weight()
     int16 Weapon::Hardness(int8 DType)
     String Item::Describe(Player *p)
     String Weapon::Describe(Player *p)

*/

#include "Incursion.h"
#include "HideCheck.h"
#include "DamageClassProbe.h" /* inc-kx693 */

int16 CorpseNut[] = { 0, 1, 10, 25, 50, 100, 300, 500, 800 };

Item::Item(rID _iID,int16 _Type) : Thing(0,_Type) {
    ASSERT(TITEM(_iID));
    iID=_iID; Timeout = -1;
    /* upstream: this constructor read eID and Plus inside MaxHP() before it
       assigned them, and never assigned Parent, homeID, Flavor, DmgType or
       swingCount at all -- it leaned on the zero-fill that Object::operator new
       does (inc/Base.h). Reading a member the constructor leaves indeterminate
       is undefined, so an optimising compiler that does not preserve that fill
       reads stale heap bytes. GCC -O2 does exactly that: a garbage Plus makes
       cHP wrong (the Item.cpp ASSERT), and a wild Parent handle is dereferenced
       during character creation and segfaults. clang keeps the fill and hides
       it. Richard Tew's code (7b8504a, 2014), so it misbehaves the same way on
       the original Win32 compiler; it is not a port artifact. The fix sets each
       member before use, which equals the zero-fill clang already produced, so
       clang runs are unchanged. Observed, inc-nw0v, not sent. */
    eID = 0; Plus = 0;                 /* MaxHP() reads both; assign them first */
    cHP = MaxHP();
	Image=TITEM(iID)->Image;
    Quantity = 1;
    Known = IFlags = 0;
    Inscrip = NULL;
    Parent = 0; homeID = 0; Flavor = 0; DmgType = 0; swingCount = 0;
    Charges = 0; Age = 0;              /* defaults; set below for WAND/STAFF/LIGHT */
    GenNum = theGame->ItemGenNum++;
    if (_Type == T_WAND)
      Charges = 30+random(21);
    else if (_Type == T_STAFF)
      Charges = 20 + random(10);
    if (_Type == T_LIGHT)
      Age = TITEM(iID)->u.l.Lifespan;
	}

Item::Item(Item *i)
  : Thing(i->Image,i->Type)
  {
    iID = i->iID;
    Known = i->Known; IFlags = i->IFlags;
    Plus  = i->Plus; Charges = i->Charges;
    GenNum = i->GenNum; Quantity = i->Quantity;
    eID = i->eID; Parent = i->Parent;
    /* upstream: this copy constructor never assigned homeID, Next, hm or
       StoredMovementTimeout; it leaned on Object::operator new's zero-fill.
       A compiler that drops that dead fill writes stale heap into the save
       (homeID read back as a bad module slot). Original author's code, so it
       misbehaves the same way on Win32. Observed, inc-hbksk, not sent. */
    homeID = i->homeID;
    Next = 0; hm = 0; StoredMovementTimeout = 0;   /* a fresh copy is on no map */
    Flavor = i->Flavor;
    Inscrip = i->Inscrip;
    Named = i->Named;
    DmgType = i->DmgType;
    cHP = i->cHP;
    Age = i->Age;
    swingCount = i->swingCount;
    eID = i->eID;
    // ww: must also copy over Stati, otherwise when you TakeOne from a
    // pile of poisoned arrows you get a non-poisoned arrow
    i->__Stati.CopyTo(& this->__Stati);
}
  
void Item::ChangeIID(rID _iID, bool mult) {
    /* QItem / Item sanity */
    Item *it = Item::Create(_iID);
    ASSERT(it->isQItem() == isQItem() ||  it->Type == T_HELMET || it->Type == T_CLOTHES);
    delete it;

    iID   = _iID;  
    cHP   = MaxHP();
    Image = TITEM(iID)->Image;
    Type  = TITEM(iID)->IType;
    if (mult && TITEM(iID)->HasFlag(IT_GROUP))
        Quantity = 10 + random(10);
    if (mult && TITEM(iID)->HasFlag(IT_BGROUP))
        Quantity = 40 + random(40);

    int8 oldQual[8], c, i;
    int16 b;
    c = 0;
    if (!isQItem())
        return;

    b = GetBane();

    for (i=0;i!=100;i++)
        if (HasQuality(i))
            oldQual[c++] = i;
    PurgeAllQualities();
    for(i=0;i!=c;i++)
        if (QualityOK(oldQual[i]))
            AddQuality(oldQual[i]);

    if (b)
        SetBane(b);
}
  
int16 Item::MaxHP() {
    return TITEM(iID)->hp + 
     GetInherentPlus()*10 + (
     (eID && !GetInherentPlus() &&
      Type != T_SCROLL && Type != T_POTION) ?
       TEFF(eID)->Level*5 : 0);
}

void Item::Initialize(bool in_play) {
    static rID QualList[33];
    int16 i;
    if (TITEM(iID)->HasFlag(IT_ROPE))
        SetQuantity(random(2) ? 20 : 6);

    if (eID) {
        if (TEFF(eID)->GetConst(BASE_ITEM))
            ChangeIID(TEFF(eID)->GetConst(BASE_ITEM), true);
        else if (TITEM(iID)->IType == T_WONDER)
            Error("T_WONDER item %s has no BASE_ITEM.", NAME(eID));

        if (TEFF(eID)->GetConst(INITIAL_PLUS))
            Plus = (int8)TEFF(eID)->GetConst(INITIAL_PLUS);

        if (TEFF(eID)->GetList(ITEM_QUALITIES, QualList, 32)) {
            for (i = 0; i != 32 && QualList[i]; i++)
                AddQuality((int8)QualList[i]);
        }

        if (isWeapon() && TEFF(eID)->GetList(BANE_LIST, QualList, 32))
            SetBane(-2);
    }

    TITEM(iID)->PEvent(EV_BIRTH, this, this, iID);
    if (eID)
        TEFF(eID)->PEvent(EV_BIRTH, this, this, eID);
}

void Item::ReApply() {
    Creature *cr;
    if (!(IFlags & IF_WORN))
      return;
    if (IFlags & IF_REAPPLYING)
      return;
    cr = Owner();
    if (!cr)
      return;
    if (cr->isCharacter())
      {
        bool inActSlot = false;
        for (int16 i=0;i!=SL_LAST;i++)
          if (((Character*)cr)->Inv[i] == myHandle)
            if (activeSlot(i))
              inActSlot = true;
        if (!inActSlot)
          return;
      }
      
    IFlags |= IF_REAPPLYING;
    SetSilence();
    /* upstream: the wearer must end with exactly one copy of each standing
       grant. RemoveStatiFrom(this) cleared the item's own rows, never the
       wearer's, so every re-apply added a second copy. Now only the rows the
       isWield rethrow below re-creates are removed, silently, and only when
       it re-adds them -- which also keeps the removal out of Magic::Dispel's
       own walk over the wearer. HP is held at max across the swap, as
       Character::UpdateTattoos does, so losing a CON grant cannot kill.
       Plain base-code control flow, identical in upstream/master; it
       misbehaves the same on Win32 with the original typedefs and
       the upstream compiler. Observed, bd inc-7wmu, NOT sent. */
    int16 ocHP = cr->cHP;
    cr->cHP = cr->mHP;
    if (eID && !HasStati(DISPELLED))
      {
        StatiIter(cr)
            if (S->h == myHandle && S->eID == eID &&
                S->Source == SS_ITEM && S->Duration == 0)
                Stati_RemoveInline(S, cr);
        StatiIterEnd(cr)
        EventInfo xe;
        xe.Clear();
        xe.isWield = true;
        xe.isItem = true;
        xe.EActor = cr;
        xe.EItem = this;
        xe.eID = eID;
        ReThrow(EV_EFFECT,xe);
      }
    if (isType(T_ARMOUR)) {
      String str;
      for (int16 i=0;i!=8;i++)
        if (GetQuality(i))
          {
            EventInfo xe;
            str = "quality::";
            if (LookupOnly(APreQualNames,GetQuality(i)))
              str += Lookup(APreQualNames,GetQuality(i));
            else
              str += Lookup(APostQualNames,GetQuality(i));
            xe.Clear();
            xe.eID = FIND(str);
            xe.EActor = cr;
            if (!xe.eID)
              continue;
            xe.EActor->RemoveEffStati(xe.eID);
            if (HasStati(DISPELLED))
              continue;
            xe.EItem = this;
            xe.isWield = true;
            xe.isItem = true;  
            xe.efNum = 0;
            ReThrow(EV_EFFECT,xe);
          }
      }
    cr->cHP = ocHP;
    UnsetSilence();
    IFlags &= ~IF_REAPPLYING;
  }

Item* Item::Create(rID iID)
	{
		Item *it; TItem *ti;
    if (!iID)
      return NULL;
    ti = TITEM(iID);
    
		switch(ti->IType)
			{   
        case T_STATUE:
        case T_FIGURE:               
				case T_CORPSE:
					it=new Corpse(iID, ti->IType);
				 break;
				case T_FOOD:
					it=new Food(iID,ti->IType);
				 break;
				case T_WEAPON:
				case T_BOW:
        case T_MISSILE:
        case T_STAFF:
        	it=new Weapon(iID,ti->IType);
				 break;
        case T_CONTAIN:
        case T_CHEST:
          it = new Container(iID);
         break;
        case T_ARMOUR:
        case T_BOOTS:
        case T_GAUNTLETS:
        case T_SHIELD:
          it = new Armour(iID,ti->IType);
         break;
        case T_AMULET:
        case T_BOOK:
        case T_TOME:
        case T_BRACERS:
        case T_CLOAK:
        case T_CROWN:
        case T_DECK:
        case T_DUST:
        case T_EYES:
        case T_GEM:
        case T_GIRDLE:
        case T_HERB:
        case T_LIGHT:
        case T_MUSH:
        case T_POTION:
        case T_RING:
        case T_ROD:
        case T_SCROLL:
        case T_TOOL:
        case T_WAND:
        case T_COIN:
        case T_WONDER:
        case T_FOUNTAIN:
        case T_SYMBOL:
        case T_CLOTHES:
        case T_HELMET:
          it = new Item(iID,ti->IType);
         break;
				default:
					Fatal("Unimplemented Item Type!");
					it=NULL;
			}
	  ASSERT(it->GetHP() == it->MaxHP());
		return it;
	}


void Game::SetFlavors()
{
  int16 pn,i,j,k,_k,m,c; 
  rID eID, fID;
  Player *pl;

  for (pn=0;p[pn];pn++) {
    pl = oPlayer(p[pn]);
    for (i=0;DungeonItems[i].Type;i++)
      if (DungeonItems[i].Flavored)
        {
          c = 0;
          /* List all the flavours for the item type in Candidates */
          for (m=0;theGame->Modules[m];m++)
            for (j=0;j!=theGame->Modules[m]->szFla;j++)
              if ((theGame->Modules[m]->QFla+j)->IType == DungeonItems[i].Source) {
                Candidates[c++] = theGame->Modules[m]->FlavorID(j);
                if (c >= 2000)
                  Fatal("Too many flavours!");
                }
          if (!c)
            continue;

          /* Scroll through every effect in the game that has the
             given source and assign it a flavour */
          for (m=0;theGame->Modules[m];m++)
            for (j=0;j!=theGame->Modules[m]->szEff;j++) 
              if ((theGame->Modules[m]->QEff+j)->
                HasSource(DungeonItems[i].Source)) {
                  
                  /* Determine the Effect ID */
                  eID = theGame->Modules[m]->EffectID(j);
                  
                  /* Pick a random unused flavour */
                  k = _k = random(c);
                  while (!Candidates[k]) {
                    k = (++k) % c;
                    if (k == _k)
                      break; 
                    }
                  if (!Candidates[k])
                    Error(Format("Insufficient flavours of type %s!",
                      Lookup(AI_CONSTNAMES, DungeonItems[i].Source)));
                  fID = Candidates[k];
                  Candidates[k] = 0;

                  /* Assign the Flavor to the Effect */
                  if (DungeonItems[i].Source == AI_POTION)
                    EFFMEM(eID,pl)->PFlavorID = fID;
                  else
                    EFFMEM(eID,pl)->FlavorID = fID;
                  }
        }
    }
}

Item* Item::TakeOne()
  {
    if (Quantity == 1)
      {
        Remove(false);
        return this;
      }
    else
      {
        Quantity--;
        Item *i;
        switch(Type) {
  				case T_CORPSE:
	  				i=new Corpse(this);
		  		 break;
			  	case T_FOOD:
  					i=new Food(this);
	  			 break;
          case T_BOW:
          case T_MISSILE:
          case T_WEAPON:
            i=new Weapon(this);
            i->SetBane(GetBane()); 
           break;
          case T_CONTAIN:
            i = new Container(this);
           break;
          /*case T_FIGURE:
          case T_STAFF:
            it = new Figure(x,y,_m,iID,ti);
           break;*/
          case T_COIN:
            i = new Coin(this); 
           break;

          case T_ARMOUR:
          case T_BOOTS:
          case T_GAUNTLETS:
          case T_SHIELD:
            i = new Armour(this);
           break;
          case T_CLOTHES:
          case T_HELMET:
          case T_AMULET:
          case T_BOOK:
          case T_BRACERS:
          case T_CLOAK:
          case T_CROWN:
          case T_DECK:
          case T_DUST:
          case T_EYES:
          case T_GEM:
          case T_GIRDLE:
          case T_HERB:
          case T_LIGHT:
          case T_MUSH:
          case T_POTION:
          case T_RING:
          case T_ROD:
          case T_SCROLL:
          case T_STAFF:
          case T_TOOL:
          case T_TOME:
          case T_WAND:
          case T_FOUNTAIN:
          case T_SYMBOL:
            i = new Item(this);
           break;
			  	default:
				  	Error("Unimplemented Item Type in Item::TakeOne!");
				  	return this;
        }

        i->Quantity = 1;
        i->Parent = 0;
        return i;
      }
  }

/* The other half of TakeOne(): put a split-off unit back where it came from.

   TakeOne() always leaves its unit outside the actor's pack -- it either
   Remove(false)s the last one of a stack or hands back a fresh, parentless
   copy -- so every caller owes that unit a disposal on every path it can
   take. A caller that returns without one loses the unit, which is the same
   thing to the player as destroying it. GainItem's `starting` flag is set so
   giving a consumable back cannot open the inventory manager in the middle of
   somebody's turn; Item::ReadScroll's preserve branch already does it that
   way. */
void Item::GiveBackTo(Creature *cr)
  {
    if (Owner() != cr)
      cr->GainItem(this,true);
  }

Item* Item::TryStack(Item*i)
  {
    if (*this == *i)
      //if (TITEM(iID)->HasFlag(IF_STACKABLE))
        {
          Quantity += i->Quantity;
          Known |= i->Known;
          homeID = i->homeID;
          
          if (GetStatiMag(POISONED) != i->GetStatiMag(POISONED))
            {
              int16 chance;
              chance = random((int16)Quantity);
              if ((int16)i->Quantity > chance)
                SetStatiMag(POISONED,-1,NULL,i->GetStatiMag(POISONED));
            }
          i->Remove(true);
          return this;
        }
    return NULL;
  }

Item* Item::TryStack(Map *m, int16 x, int16 y)
  {
    Item *newp; int16 i; Thing *t;
    MapIterate(m,t,i)
    if (t->x == x)
      if (t->y == y)
        if (t != this)
          if (t->isItem())
            if (newp = ((Item*)t)->TryStack(this))
              return newp;
    return this;
  }

bool Item::operator==(Item &i)
  {
    bool easyStack;
    easyStack = false;
    if (Type != i.Type)
      return false;

    switch (Type)
      {
        case T_COIN:
          goto VeryEasyStack;
        case T_CONTAIN:
        case T_WAND:
          /* Never stack containers, due to contents */
          // ww: never stack wands unless we add code to look at the charges
          return false;
        case T_MISSILE:
          easyStack = true;
        case T_WEAPON:
        case T_BOW:
        case T_ARMOUR:
          for (int16 c=0;c!=8;c++)
            if (GetQuality(c) != i.GetQuality(c))
              return false;
         break;
        case T_TOOL:
        case T_FOOD:
        case T_POTION:
        case T_SCROLL:
        /* upstream: every item gets a fresh GenNum (Item.cpp:89) and the
           fully-identified rule below is the only thing that lets a book from
           another generation group stack, so two identical unidentified books
           take two pack entries. Books are as little distinguishable by
           generation as scrolls, which are exempted here, so T_BOOK belongs in
           this group. Upstream's, not the port's: the switch and the GenNum
           rule are base code with no typedef, pointer or compiler dependence,
           so the Win32 0.6.9 build misbehaves identically. Observed:
           tools/check_book_stack.sh, red before and green after. inc-elhn.
           Not sent. */
        case T_BOOK:
          easyStack = true;
         break;
        case T_CORPSE:
          if (GetCorpseType() != i.GetCorpseType())
            return false;
         break;
      }
    
    /* Anything that doesn't easy-stack, or was generated in
       different groups initially, must be identified in order
       to stack. */
    if (GenNum != i.GenNum && !easyStack) { 
      if ((Known & i.Known & (KN_MAGIC|KN_PLUS|KN_BLESS)) != 
                             (KN_MAGIC|KN_PLUS|KN_BLESS))
        return false;
      }
    
    if (!easyStack) {
      if (Named.GetLength() && i.Named.GetLength())
        if (stricmp(Named,i.Named))
          return false;
      }

    static const uint8 exceptFor[] = { 
      POISONED,
      SUMMONED,
      BOOST_PLUS,
      EXTRA_QUALITY,
      HOME_REGION,
      // A kill drop's LOOT_CLAIM MUST NOT stop it stacking with the same
      // item the player carries. Tracking: inc-s1m5; tier Observed,
      // tools/check_belt_potion_stack.sh. Port defect (port-added status).
      LOOT_CLAIM,
      0
    } ;

    if (!hasSameStati(&i,exceptFor))
      return false; 

    if (HasStati(POISONED) || i.HasStati(POISONED))
      {
        StatiIterNature(this, POISONED)
          if (!i.HasEffStati(POISONED,S->eID))
            StatiIterBreakout(this,return false);
          if (i.GetEffStatiMag(POISONED,S->eID,S->Val) != S->Mag)
            if (!theGame->Opt(OPT_POISON_MERGE))
              StatiIterBreakout(this,return false);
        StatiIterEnd(this)
        StatiIterNature((&i), POISONED)
          if (!HasEffStati(POISONED,S->eID))
            StatiIterBreakout((&i),return false);
          if (GetEffStatiMag(POISONED,S->eID,S->Val) != S->Mag)
            if (!theGame->Opt(OPT_POISON_MERGE))
              StatiIterBreakout((&i),return false);
        StatiIterEnd((&i))
        
      }
      
    if (isType(T_LIGHT) && i.isType(T_LIGHT))
      if (Age != i.Age)
        return false;

    // ww: don't check for Known again here -- we already did it above 
    VeryEasyStack:
    if (((IFlags|IF_WORN|IF_INTUITED|IF_DECIPHERED|IF_LEGEND_ROLLED) == 
       (i.IFlags|IF_WORN|IF_INTUITED|IF_DECIPHERED|IF_LEGEND_ROLLED)) &&
      (Plus == i.Plus) &&
      (cHP == i.cHP) &&
      (Flavor == i.Flavor) &&
      (iID == i.iID) &&
      (eID == i.eID)) {
        /* ww: merge inscriptions, handle Intuition. Without something like
         * this, after you sleep all of your healing potions are "pasty
         * potions {weak}" and all new pasty potions you pick up fail to
         * merge */

        if (Inscrip.GetLength() && !(i.Inscrip.GetLength()))
            i.Inscrip = Inscrip;
        else if (i.Inscrip.GetLength())
            Inscrip = i.Inscrip;
        return true; 

      } 
    return false; 
  }

void Item::MakeMagical(rID _eID, int16 spe)
	{
	
    if (_eID > 0) {
        int32 dmg = (GetHP() * 1000) / MaxHP();
        eID = _eID;
		cHP = (int16)((dmg * MaxHP()) / 1000);

      if (TEFF(eID)->HasFlag(EF_CURSED))
        IFlags |= IF_CURSED;
      if (TEFF(eID)->HasFlag(EF_HALF_CURSED))
        if (random(100) < 50)
          IFlags |= IF_CURSED;
      }
    if (spe > 0) 
      SetInherentPlus((int8)spe);
    
    if (eID) {
      EffMem *em = EFFMEM(eID,theGame->GetPlayer(0));
      if (isType(T_POTION)) {
        if (em->PFlavorID)
          if (TFLA(em->PFlavorID)->Color != -1)
            Image = (Image & ~GLYPH_FORE_MASK) | 
              GLYPH_FORE(TFLA(em->PFlavorID)->Color);
        }
      else {
        if (em->PFlavorID)
          if (TFLA(em->PFlavorID)->Color != -1)
			  Image = (Image & ~GLYPH_FORE_MASK) |
              GLYPH_FORE(TFLA(em->PFlavorID)->Color);
        }
      }

	}

void Item::MakeKnown(uint8 k)
  {
    Known |= k;
    if ((Known & KN_MAGIC) && (Known & KN_PLUS))
      Inscrip.Empty();

    /* upstream: identifying one item taught the KIND only for a hand-written
       list of item types, and that list had drifted from the Flavored column
       of DungeonItems (src/Tables.cpp:2947), which is what decides whether a
       kind has a flavour name to learn in the first place. Amulets, bracers,
       lenses, mushrooms and horns are flavoured and were
       all missing, so identifying one of them taught nothing and the next one
       of the same kind arrived unknown again; tomes and crowns were in the
       list and are not flavoured at all. Nothing here is a port artefact: the
       list is byte-identical in cea33d8, Julian's own 0.6.9H3 source, and
       behaves the same on Win32 with the original typedefs. Observed, seed 1:
       an unidentified Periapt of Wisdom reads "? pearl amulet", and after
       Identify Whole Pack a second one of the SAME effect still reads
       "? pearl amulet", while a ring in the same run, by the same route, goes
       from "? electrum ring" to "? Ring of Good Fortune". See
       tools/check_item_type_id.sh. inc-bj4z, not sent.

       The test below is now the one the reader already uses. Item::Name
       (src/Message.cpp:1131 and 1145) prints the true name when the effect
       carries a flavour and that flavour is Known, so this records Known
       under exactly that condition. There is no second list to drift. */
    if (k & KN_MAGIC)
      if (eID) {
        EffMem *em = EFFMEM(eID,theGame->GetPlayer(0));
        if (isType(T_POTION)) {
          if (em->PFlavorID)
            em->PKnown = true;
          }
        else if (em->FlavorID || TEFF(eID)->HasSource(AI_WONDER))
          em->Known = true; /* inc-dd5m: a wondrous kind has no flavour */
        }
    if (theGame->GetPlayer(0))
      if (theGame->GetPlayer(0)->Perceives(this))
        theGame->GetPlayer(0)->JournalNoteItem(this);
  }


void Item::VisibleID(Creature *user)
  {
    int8 i; uint16 v; Player *p;
    ASSERT(user && this);
    // ww: This seems to fire when the player is nowhere nearby ... 
    // commenting it out for now. 
    for (i=0;i!=MAX_PLAYERS && (p = theGame->GetPlayer(i));i++) {
      if (p->x == -1)
        continue;
      v = p->Perceives(user);
      /*
        This seems to be the root of the "This must be a
          Potion of Fire Breath" messages that appear
          intermittedly with no discernable reason.
      
      if (!(Flags & F_DELETE))
        v |= p->Perceives(this);*/
        
      // ww: parens are really needed here ...
      if ((v & PER_DETECT) || (v & ~PER_SHADOW))
        p->IdentByTrial(this);
      }
  }
  
rID Item::GetCurrentRegion()
  {
    if (m)
      return m->RegionAt(x,y);
    if (Parent)
      {
        if (oThing(Parent)->isItem())
          return oItem(Parent)->GetCurrentRegion();
        if (oThing(Parent)->isCreature())
          if (oCreature(Parent)->m)
            return oCreature(Parent)->m->RegionAt(
              oCreature(Parent)->x, oCreature(Parent)->y);
     }
   return 0;
 }

EvReturn Item::Event(EventInfo &e) {
    EvReturn res;
    static String str;

    if (eID && eID != e.eID) {
        e.Event = EITEM(e.Event);
        res = TEFF(eID)->Event(e,eID);
        e.Event -= EITEM(0);
        if (res == DONE || res == ERROR)
            return res;
        if (res == NOMSG)
            e.Terse = true;
    }
    res = TITEM(iID)->Event(e,iID);
    if (res != NOTHING)
        return res;
    if (res == NOMSG)
        e.Terse = true;

    switch(e.Event) {
    case EV_PICKLOCK:
        if (e.EItem == this)
            if (isType(T_CONTAIN) || isType(T_CHEST))
                return ((Container*)this)->PickLock(e);
        break;
    case EV_DAMAGE:
        if (e.ETarget == this)
            return Damage(e);
        break;
    case EV_EFFECT:
        res = MagicEvent(e);
        return res;
    case EV_MAGIC_HIT:
        return MagicHit(e);
    case EV_LOSEITEM:
    case EV_REMOVE:
        if (isCursed() && e.Event == EV_REMOVE)
            break;
        if (IFlags & IF_WORN) {
            EventInfo e;
            e.Clear();

            e.eID = eID;
            e.EActor = Owner();
            e.EItem = this;
            e.isRemove = true;
            e.isItem = true;
            e.efNum = 0;
            if (e.eID)
                ReThrow(EV_EFFECT,e);

            if (isType(T_ARMOUR)) {
                int16 q, i;
                for (i=0;i!=8;i++)
                    if (q = GetQuality(i)) {
                        str = "quality::";
                        if (LookupOnly(APreQualNames,q))
                            str += Lookup(APreQualNames,q);
                        else
                            str += Lookup(APostQualNames,q);
                        e.eID = FIND(str);
                        if (!e.eID)
                            continue;
                        e.isRemove = true;  
                        e.isItem = true;
                        e.efNum = 0;
                        ReThrow(EV_EFFECT,e);
                    }
            }
            /* If you get disarmed, lose the parry bonus! */
            e.EActor->CalcValues();                    
        }    
        return NOTHING;
    case EV_PLACE:
    case POST(EV_LOSEITEM):
        IFlags &= ~IF_PROPERTY;
        return NOTHING;
    case EV_ZAP:
        if (Type == T_WAND)
            {
            EvReturn zr = ZapWand(e);
            if (zr != ABORT && e.EActor && e.EActor->m)
                HideTrigger(e.EActor, 0);
            return zr;
            }
        if (Type == T_STAFF)
            return UseStaff(e);
        e.EActor->IPrint("That can't be zapped.");
        return ABORT;
    case EV_DRINK:
        if (Type == T_POTION)
            return DrinkPotion(e);
        if (Type == T_FOUNTAIN)
            return ReThrow(EV_EFFECT, e);
        e.EActor->IPrint("That can't be drank.");
        return ABORT;
    case EV_READ:
        if (Type == T_SCROLL)
            return ReadScroll(e);
        if (Type == T_BOOK) {
            /*
            if (yn("Do you want to learn new spells?",false))
            {
            thisp->LearnSpells(e.EItem);
            return DONE;
            }
            Examine(e.EItem);
            */
            return DONE;
        }
        e.EActor->IPrint("That's not readable.");
        return ABORT;
    case EV_ACTIVATE:
        if (e.EActor->inField(FI_SILENCE)) {
            e.EActor->IPrint("You can't say the command word in this silence!");
            return ABORT;
        }
        if (isActivatable() || e.eID)
            {
            EvReturn ar = Activate(e);
            if (ar != ABORT && e.EActor && e.EActor->m)
                HideTrigger(e.EActor, 0);
            return ar;
            }
        e.EActor->IPrint("That can't be activated.");
        return ABORT;
    case POST(EV_EFFECT):
        if (eID && TEFF(eID)->HasFlag(EF_USERID))
            e.EActor->IdentByTrial(this);
        if (eID && TEFF(eID)->HasFlag(EF_AUTOID))
            VisibleID(e.EActor);
        if (eID && e.EActor->isPlayer() && !(Known & KN_MAGIC)) {
            /* Single-Player Kludge */
            if (isType(T_POTION))
                EFFMEM(eID,theGame->GetPlayer(0))->PTried = true;
            else
                EFFMEM(eID,theGame->GetPlayer(0))->Tried = true;
            if (!Inscrip.GetLength())
                Inscrip = "tried";
        }
        return NOTHING;   
    case POST(EV_MAGIC_HIT):
        if (eID && TEFF(eID)->HasFlag(EF_STRIKEID))
            if (!e.Resist && !e.Immune)
                VisibleID(e.EActor);
        break;                                  
    case POST(EV_REMOVE):
        swingCount = 0;
        return NOTHING;
    case EV_STRIKE:
        if (e.ETarget == this) {
            bool is_acting = e.EActor->HasStati(ACTING);
            if (isCursed() && (IFlags & IF_WORN) && Owner() == e.EActor) {
                IPrint("Strangely, you have no desire to damage that item.");
                MakeKnown(KN_CURSE);
                e.EActor->RemoveStati(ACTING);
                return DONE;
            }
            if (e.AType == A_KICK) {
                DPrint(e,is_acting ? "WHAMM!" : "You kick the <Obj>.",
                    "The <EActor> kicks the <Obj>.",this);
            } else if (e.eID) {
                String bname;
                bname = TEFF(e.eID)->GetMessages(MSG_BLASTNAME)[0];
                if (!bname.GetLength())
                    bname = "blast";
                DPrint(e,"Your <str> strikes the <ETarget>.",
                    "The <EActor>'s <str> strikes the <ETarget>.",
                    (const char*) bname);
            } else if (e.EItem)
                DPrint(e,is_acting ? "THWACK!" : "You strike the <ETarget> with your <EItem>.",
                    "The <EActor> strikes the <ETarget> with his <EItem>.");
            else
                DPrint(e, is_acting ? "RRRACK!" : "You <Str> the <ETarget>.",
                    "The <EActor> <Str2> the <ETarget>.", 
                    Lookup(AttkVerbs1,e.AType), 
                    Lookup(AttkVerbs2,e.AType));

            e.vDmg = e.Dmg.Roll();
            if (e.EActor->HasFeat(FT_SUNDER)) {
                e.vDmg *= 2; 
                e.strDmg += " (x2 Sunder)"; 
            }
            if (e.EItem && e.EItem->isWeapon() && 
                ((Weapon *)e.EItem)->HasQuality(WQ_SUNDERING)) {
                    e.vDmg *= 2; 
                    e.strDmg += " (x2 Sundering)"; 
            } 
            ReThrow(EV_DAMAGE,e);
            if (e.EItem2 && e.EItem2->isWeapon())  
                ((Weapon *)e.EItem2)->DoQualityDmgSingle(e);
            if (e.EItem && e.EItem->isWeapon())  
                ((Weapon *)e.EItem)->DoQualityDmgSingle(e);
            e.EActor->MakeNoise(max(10 - (e.EActor->SkillLevel(SK_MOVE_SIL) / 2),1));
            if (cHP <= 0) {
                e.Died = true; 
                e.EActor->RemoveStati(ACTING); 
            } else {
                if (e.EActor->isPlayer() && e.EPActor->Opt(OPT_REPEAT_KICK) && (e.AType == A_KICK || e.AType == A_SWNG) && !e.EActor->GetStatiEID(ACTING)) {
                    if (!e.EActor->HasStati(ACTING)) {
                        e.EActor->GainPermStati(ACTING,this,SS_MISC,EV_SATTACK,20);
                    } else {
                        int16 mag = e.EActor->GetStatiMag(ACTING);
                        if (mag <= 0) {
                            e.EActor->HaltAction("not broken after 20 attacks", false); 
                            if (e.EActor->HasStati(ACTING)) {
                                e.EActor->RemoveStati(ACTING); 
                                e.EActor->GainPermStati(ACTING,this,SS_MISC,EV_SATTACK,20);
                            } else
                                return ABORT;
                        } else {
                            e.EActor->SetStatiMag(ACTING,-1,NULL,mag-1);
                        } 
                    }
                } 
            } 
            return DONE;
        } else
            return NOTHING; 

    default:
        return NOTHING;
    }
    return NOTHING; 
}

bool Item::isActivatable()
  {
    int16 i=0;
    if (TITEM(iID)->HasFlag(IT_ACTIVATE))
      return true;
    if (!eID) 
      return false;
    if (!(Known & KN_MAGIC))
      return false;
    TEffect *te = TEFF(eID);
    return te->HasFlag(EF_ACTIVATE) ||
           te->HasFlag(EF_ACTIVATE2) ||
           te->HasFlag(EF_ACTIVATE3) ||
           te->HasFlag(EF_ACTIVATE4) ||
           te->HasFlag(EF_ACTIVATE5);

  }

bool Item::isEdible(Creature *p)
  {
    return (Type == T_FOOD || Type == T_CORPSE || HasIFlag(IT_EDIBLE));
  }

int16 Item::GetLightRange()
  {
    if (Type != T_LIGHT)
      return 0;
    if (Age == 0)
      return 0;
    return TITEM(iID)->u.l.LightRange;
  }

void Player::IdentByTrial(Item *it, int16 Quality)
  {
    if (!it || !it->isItem())
      return;
    if (it->isKnown(KN_MAGIC))
      return;
    it->MakeKnown(KN_MAGIC);
    /* We use "<str>" here because the scroll has already
       been removed from the player's inventory, thus <Obj>
       would produce "This must be something!" */
    if (TITEM(it->iID)->HasFlag(IT_PLURAL))
      IPrint("These must be <Str>!",(const char*)it->Name());
    else
      IPrint("This must be <Str>!",(const char*)it->Name(NA_A));
    Exercise(A_INT,random(6)+max(1,it->ItemLevel()/2),EINT_IDENT,60);
  }

bool Item::allowedSlot(int16 slot, Creature *me)
  {
    int16 Isz = Size(me);
    int16 Msz = me->Attr[A_SIZ];
    // ww: massive overhaul here -- if your size was not Medium, these
    // hard-coded values didn't make much sense
    if (Isz > Msz + 1 && slot != SL_LSHOULDER && slot != SL_RSHOULDER) 
      return false; 
    // medium man can put large longbow on shoulder, or large tower shield
    // in both hands, but that's the limit!
    switch(slot)
      {
        case SL_INAIR:
        case SL_READY:
        case SL_WEAPON:
          return true;
        case SL_LIGHT:
          return Type == T_LIGHT;
        case SL_LSHOULDER:
        case SL_RSHOULDER:
          /* I'm not sure what the point of all of this was -- it's clear
           * that you can sling a sword or a bow over your shoulder, and
           * that seems to be what you were going for, but if I'm wearing a
           * sash or a harness it's no problem to put a small knife or
           * stone on my shoulder either. Heck, I've had babies on my
           * shoulders. */
          return true; 
        case SL_BELT:
          return Type == T_GIRDLE;
        case SL_EYES:
          return Type == T_EYES;
        case SL_ARMOUR:
          return Type == T_ARMOUR;
        case SL_CLOTHES:
          return Type == T_CLOTHES;
        case SL_BOOTS:
          return Type == T_BOOTS;
        case SL_CLOAK:
          return Type == T_CLOAK;
        case SL_LRING:
        case SL_RRING:
          return Type == T_RING;
        case SL_AMULET:
          return Type == T_AMULET ||
                 Type == T_SYMBOL;
        case SL_GAUNTLETS:
          return Type == T_GAUNTLETS;
        case SL_HELM:
          return Type == T_HELMET || Type == T_CROWN;
        case SL_BRACERS:
          return Type == T_BRACERS;
        case SL_BELT1:
        case SL_BELT2:
        case SL_BELT3:
        case SL_BELT4:
        case SL_BELT5:
          /* inc-h5aql: a melee weapon rides a belt up to the wearer's own size. */
          if (Type == T_WEAPON && Isz <= Msz)
            return true;
          return (Isz <= SZ_SMALL) || (Isz <= Msz - 1);
          // ww: a giant can put bigger things on its belt!
        case SL_PACK:
          // ww: this used to be medium, but that ruled out the kobold
          // backpack
          return (Type == T_CONTAIN) && (Isz <= Msz);
        default:
          Error("Unknown slot in Item::allowedSlots");
          return false;
      }

  }

bool Item::activeSlot(int16 slot)
  {
    /* Stones are active in any slot. */
    if (Type == T_TOOL || Type == T_GEM)
      if (eID && TEFF(eID)->HasSource(AI_STONE))
        return true;

    /* upstream: two items promise a bonus they never paid. The Ring of Good
       Fortune and the Boots of Providence each open their page with "When
       carried or worn, this item bestows good luck upon its wielder", and
       that wording is not copied from the Luckstone above them -- the
       Luckstone says "When carried" and somebody deliberately added "or
       worn" to these two. Only worn paid. An item's grant is thrown from
       Wield (src/Inv.cpp:396 and 111) and only for a slot this function
       calls active, and the only exemption was the stone one above, so a
       ring or a pair of boots on the belt was inert. Nothing here is a port
       artefact: no typedef, pointer width or compiler extension is involved,
       the description and this function are byte-identical in Julian's own
       source, and a Win32 build reads the same page and pays the same
       nothing. Evidence: Observed, seed 1 -- Boots +3 of Providence in a
       belt slot read LUC: 15/00 (base 15) and on the feet read LUC: 18/00
       (base 15, +3 magic); see tools/check_boots_providence.sh. inc-izuu,
       not sent.

       The five belt slots, and not every slot, because that is what the
       player's own inventory screen calls carrying: the stone exemption
       above is wider, and a wider test here would make Monster::InSlot
       (src/Inv.cpp:48-69) answer "what is in my armour slot?" with a pair
       of boots. An item is still active in its own slot through the switch
       below. */
    if (eID && TEFF(eID)->HasFlag(EF_CARRIED))
      switch (slot)
        {
          case SL_BELT1: case SL_BELT2: case SL_BELT3:
          case SL_BELT4: case SL_BELT5:
            return true;
        }


    switch (slot)
      {
        case SL_READY:
        case SL_WEAPON:
          return Type == T_ROD || Type == T_STAFF ||
            Type == T_WEAPON || Type == T_SHIELD ||
            Type == T_BOW || Type == T_SYMBOL;
        case SL_LIGHT:
          return Type == T_LIGHT;
        case SL_BELT:
          return Type == T_GIRDLE;
        case SL_EYES:
          return Type == T_EYES;
        case SL_CLOTHES:
          return Type == T_CLOTHES;
        case SL_ARMOUR:
          return Type == T_ARMOUR;
        case SL_BOOTS:
          return Type == T_BOOTS;
        case SL_CLOAK:
          return Type == T_CLOAK;
        case SL_LRING:
        case SL_RRING:
          return Type == T_RING;
        case SL_AMULET:
          return Type == T_AMULET || 
                 Type == T_SYMBOL;
        case SL_GAUNTLETS:
          return Type == T_GAUNTLETS;
        case SL_HELM:
          return Type == T_CROWN || Type == T_HELMET;
        case SL_BRACERS:
          return Type == T_BRACERS;
        case SL_ARCHERY:
          return Type == T_BOW;
        default:
          return false;
      }
  }

int16 MaterialHardness(int8 mat, int8 DType)
{
  if (mat == MAT_INDESTRUCTABLE_STONE)
    return -1;
  else if ((DType >= AD_DREX && DType <= AD_TLPT) || 
      (DType >= AD_CURS && DType <= AD_DALU) || 
      DType == AD_PSYC || DType == AD_SLEE || DType == AD_STUN || 
      DType == AD_TOXI || DType == AD_POLY || DType == AD_CHRM || 
      DType == AD_BLND || DType == AD_SLOW || DType == AD_CONF || 
      DType == AD_DISE || DType == AD_FEAR || DType == AD_SUBD || 
      DType == AD_WERE || DType == AD_BLEE || DType == AD_POIS || 
      DType == AD_KNOC)
    return -1;
  else switch (DType) {

    case AD_RUST: // copper, silver, gold, platinum == no rust
      return (mat == MAT_IRON || mat == MAT_WROUGHT ||
          mat == MAT_METAL) ? 0 : -1; 


    case AD_SOAK: 
      switch (mat) {
        case MAT_ICE: return 5; 
        case MAT_OIL: case MAT_LIQUID: case MAT_MUD: return 0; 
        case MAT_PAPER: return 5;
        case MAT_GLASS: return 20;
        default: return -1; 
      } 

    case AD_DCAY: // hurts organices
      if (!MaterialIsOrganic(mat))
        return -1;
      else
        return 0; 
      break; 

    case AD_NECR: 
      if (!MaterialIsOrganic(mat))
        return -1;
      break;

    case AD_MAGC:
    case AD_DISN:
      return (mat == MAT_ADAMANT) ? 20 : 0;

    case AD_SUNL:
      if (mat != MAT_WAX)
        return -1;
      break; 

    case AD_ACID: 
      if (mat == MAT_GLASS || mat == MAT_GEMSTONE)
        return -1;
      break; 

    case AD_SONI: 
      if (mat == MAT_GLASS) 
        return 0;
      else if (MaterialIsOrganic(mat))
        return -1; 
      break; 
  } // end: switch (Dtype)

  switch (mat) {
    case MAT_PAPER:
      if (DType == AD_FIRE)
        return 0;
      else if (DType == AD_SLASH || DType == AD_SOAK)
        return 5;
      return -1;
    case MAT_WAX:
      if (DType == AD_FIRE)
        return 0;
      return 3;
    case MAT_LIQUID:
      if (DType == AD_COLD)
        return 3;
      return 10;
    case MAT_WEBBING:
      return (DType == AD_FIRE) ? 0 : 10;

    case MAT_CLOTH:
      return (DType == AD_FIRE) ? 0 : 5;
    case MAT_VEGGY:
    case MAT_FLESH:
      return 5;
    case MAT_BONE:
      return 6; 
    case MAT_LEATHER:
      return (DType == AD_FIRE) ? 0 : 10;
    case MAT_DRAGON_HIDE:
      return 15;

    case MAT_WOOD: // SRD: wood has 5 hardness
      return (DType == AD_FIRE) ? 0 : 5;

    case MAT_SILVER:
    case MAT_PLATINUM:
    case MAT_GOLD:
      return 5;
    case MAT_COPPER:
      return 7;
    case MAT_METAL:
      return 8;
    case MAT_IRONWOOD:
      return 10;
    case MAT_IRON:
    /* upstream: wrought and orcish iron must not reach the -1 immunity
       sentinel; same switch on Win32, not a port artefact. Observed (bead
       2026-09-11 combat line) and Traced, inc-dwfc, not sent. */
    case MAT_WROUGHT:
      return 10;
    case MAT_MITHRIL:
      return 15;
    case MAT_ADAMANT:
      return 20;
    case MAT_DARKWOOD:
      return (DType == AD_FIRE) ? 20 : 15;

    case MAT_GLASS:
      return (DType == AD_BLUNT || DType == AD_SONI) ? 0 : 5;
    case MAT_GEMSTONE:
      return (DType == AD_BLUNT || DType == AD_SONI) ? 5 : 10;
    case MAT_ICE:
      return (DType == AD_FIRE) ? 3 : 7;

    case MAT_MAGMA:
      return (DType == AD_COLD) ? 5 : -1;
    case MAT_MINERAL:
      return 5;
    case MAT_QUARTZ:
      return 7;
    case MAT_GRANITE:
      return 10;

    case MAT_FORCE:
      if (DType == AD_MAGC) return -1;
      return 20;
    case MAT_EMPTYNESS:
      return -1;
  }
  return -1; // ww: paranoia
} 

/* inc-to9x: an item of BLAH is immune to BLAH. The six resistance qualities
   make the item that carries one immune to that one damage type, ON TOP OF
   the resistance lib/m_items.irh still grants the wearer; nobody loses
   anything. The item-type gate is not optional: AQ_* and WQ_* share one
   number space and collide on all six -- AQ_FIRE_RES == WQ_LAWFUL == 4,
   AQ_COLD_RES == WQ_BALANCE == 5, AQ_ACID_RES == WQ_CORROSIVE == 6,
   AQ_LIGHT_RES == WQ_FLAMING == 7, AQ_SONIC_RES == WQ_SHOCKING == 8,
   AQ_LIFEKEEPING == WQ_WITHERING == 39 -- so an ungated HasQuality would make
   every flaming weapon immune to lightning. isArmour() is true for class
   Armour alone, which the factory builds for T_ARMOUR, T_BOOTS, T_GAUNTLETS
   and T_SHIELD (src/Item.cpp:282-286); every WQ_* bearer is a Weapon and
   answers false. quality::poison resistance is out of scope: MaterialHardness
   returns -1 for AD_TOXI on every material, so every item already is immune.
   Hardness's existing IQ_* tests need no such gate because IQ_* rows answer
   no in both columns of the quality table. */
bool Item::QualityImmune(int8 DType)
{
  if (!isArmour())
    return false;
  switch (DType) {
    case AD_FIRE: return HasQuality(AQ_FIRE_RES);
    case AD_COLD: return HasQuality(AQ_COLD_RES);
    case AD_ACID: return HasQuality(AQ_ACID_RES);
    case AD_ELEC: return HasQuality(AQ_LIGHT_RES);
    case AD_SONI: return HasQuality(AQ_SONIC_RES);
    case AD_NECR: return HasQuality(AQ_LIFEKEEPING);
  }
  return false;
}

int16 Item::Hardness(int8 DType)
{
  /* inc-to9x: the quality returns IMMUNITY, not hardness, so the test stands
     before every branch below and nothing is ever added to it. -1 is the
     sentinel Item::Damage tests exactly; it must also beat the hd == 0 early
     return, because a leather jerkin has fire hardness 0 and that is the very
     case this rule is about. */
  if (QualityImmune(DType))
    return -1;
  int16 hd = MaterialHardness(Material(),DType);
  /* inc-m2zi: immunity is never modified; zero hardness still gets the plus. */
  if (hd < 0)
    return hd;
  if (hd == 0) {
    if (GetPlus() >= 0)
      hd += GetPlus()*5;
    else
      hd += 50;
    return hd;
  }
  if (HasQuality(IQ_DWARVEN))
    hd += 10;
  if (HasQuality(IQ_ORCISH) || HasQuality(IQ_SILVER))
    hd /= 2;
  if (HasQuality(IQ_ADAMANT) || HasQuality(IQ_DARKWOOD))
    hd *= 2;
  if (HasQuality(IQ_MITHRIL))
    hd = (hd * 150) / 100;
  if (GetPlus() >= 0)
    hd += GetPlus()*5;
  else
    hd += 50;     /* Cursed weapons are hard to destroy */
  return hd;
}

bool MaterialIsMetallic(int8 mat)
{
    // upstream: MAT_WROUGHT (wrought and orcish iron) is metal; same on Win32, not a port artefact. Observed, inc-8fl6, not sent.
    return (mat == MAT_IRON || mat == MAT_WROUGHT || mat == MAT_COPPER || mat == MAT_GOLD ||
            mat == MAT_SILVER || mat == MAT_METAL || mat == MAT_MITHRIL ||
            mat == MAT_ADAMANT || mat == MAT_PLATINUM); 
}

bool MaterialIsWooden(int8 mat) 
{ 
  return (mat == MAT_WOOD || mat == MAT_IRONWOOD || mat == MAT_DARKWOOD);
} 

bool MaterialIsOrganic(int8 mat)
{
  return (mat == MAT_VEGGY || mat == MAT_WAX || mat == MAT_FLESH ||
      mat == MAT_CLOTH || mat == MAT_LEATHER || mat == MAT_PAPER ||
      mat == MAT_BONE || mat == MAT_DRAGON_HIDE ||
      mat == MAT_WEBBING || MaterialIsWooden(mat));
}

bool MaterialIsCorporeal(int8 mat)
{ 
  return  (mat != MAT_EMPTYNESS && mat != MAT_FORCE); 
} 

bool Thing::isMetallic()
{ 
  return MaterialIsMetallic(Material()); 
} 

bool Thing::isWooden()
{ 
  return MaterialIsWooden(Material());
}

bool Thing::isOrganic()
{ 
  return MaterialIsOrganic(Material());
}

bool Thing::isCorporeal()
{ 
  return MaterialIsCorporeal(Material());
}

bool Thing::isGhostTouch()
{ 
  return (!isCorporeal());
} 

bool Item::isGhostTouch()
{ 
  return (!isCorporeal() || (IFlags & IF_GHOST_TOUCH));
} 


EvReturn Item::Damage(EventInfo &e) {
    int16 hard, dcount, i, ox, oy; Map *om;
    const char *damage, *destroy, *name, *oname;
    String pre, s;
    int posthard;
    bool plural = false, destroyed = false;

    DamageClassItemDamage(this); /* inc-kx693 */
    if (!isCorporeal())
        return DONE;

    bool no_msg = false;
    if (e.EActor && e.EActor == Owner() && e.EActor->GetStatiObj(ACTING) == this)   /* inc-3hklb: fire terrain damages a floor item with no actor */
        no_msg = true;

    /* upstream: an energy weapon cannot be damaged -- the test covers
       T_WEAPON, T_BOW and T_MISSILE because isType is an exact match;
       T_STAFF excluded. Upstream's: an exact type comparison present since
       the 2014 import. Observed via tools/check_weapon_types.sh, inc-f38k,
       not sent. */
    if ((isType(T_WEAPON) || isType(T_BOW) || isType(T_MISSILE)) &&
        HasQuality(WQ_ENERGY))
        return DONE;

    ox = x;
    oy = y;
    om = m;

    Creature *owner = Owner();
    hard = Hardness(e.DType);
    int16 gear = 0;
    /* inc-w26h: an owner's defences reach his gear only where the grant says
       so. inc-kapn: the grant is READ here and ADDED below, after the bypass. */
    if (owner) {
        gear = owner->GearResistLevel(e.DType);
        if (gear == -1)
            return DONE;
    }

        /* inc-m2zi: Hardness returns -1 as an immunity sentinel, not as a
           hardness. Arithmetic on it destroys the immunity: -1/2 is 0, and
           forcing 0 makes an immune item take the full roll. Neither flag
           may touch a negative value. Both flags speak about the MATERIAL
           only; the owner's grant is added after them, below. */
        if (hard >= 0) {
            if (e.ignoreHardness == true)
                hard = 0;
            else if (e.halfHardness == true)
                hard /= 2;
        }

        /* inc-kapn: a magical protection that reaches the bearer's gear
           survives the hardness bypass. ignoreHardness says iron does not
           resist acid, and halfHardness says iron resists it by half; neither
           says the spell stopped, so each may only zero or halve what
           Hardness() returned. The >= 0 test is inc-m2zi's sentinel guard:
           nothing is ever added to an immune -1. */
        if (hard >= 0)
            hard += gear;
        /* inc-3hklb: fire that burns an owner's gear carries the damage the
           owner took, already reduced by every resistance he has, including
           this grant. Counting the grant again would subtract it twice.
           Reasoned; not sent. */
        if (e.ownerResistApplied && hard >= 0)
            hard -= gear;

        posthard = e.vDmg - hard; 

        /* If you are attacking your own items, ignore their hardness.
           upstream: the owner override must not erase the -1 immunity
           sentinel; present since the 2014 import (7b8504a3), so wrong on
           every platform. Traced, then Observed by tools/check_owner_damage_immune.sh,
           inc-nm59, not sent. */
        if ((e.EActor == owner) && !e.isTrap && !e.eID && !e.ownerResistApplied && hard >= 0) {
            posthard = e.vDmg;
            hard = 0;
        }

        /* upstream: e.aDmg, the damage the item takes below, was set only inside
           the combat-number block for a player, so an item hurt where no player
           is actor or owner took no damage at all. Plain control flow, so Win32
           misbehaves identically. Observed via tools/check_fire_items.sh, a
           kobold's Fireball on a floor scroll; inc-3hklb; not sent. */
        e.aDmg = posthard;

        /*
        if (owner && owner->HasFeat(FT_SIGNATURE_ITEMS)) {
        if (posthard <= 1 || owner->SavingThrow(REF,posthard)) {
        owner->IDPrint((const char*)Format("You avoid harm to your %s.",
        (const char*)Name()),
        (const char*)Format("%s avoids harm to %s.",
        (const char*)owner->Name(NA_THE),
        (const char*)Name(NA_THE)));
        return DONE; 
        } 
        owner->IDPrint((const char*)Format("You reduce the damage to your %s.",
        (const char*)Name()),
        (const char*)Format("%s reduces the damage to %s.",
        (const char*)owner->Name(NA_THE),
        (const char*)Name(NA_THE)));
        posthard /= 2; 
        } 
        */

        if ((e.EActor && e.EActor->isPlayer()) || (owner && owner->isPlayer())) {
            s = Format("%c%s:%c %s%s %s",-13,(const char*)(Name(0).Capitalize()),
                -GREY,
                (e.Dmg.Number == 0 && e.Dmg.Sides == 0 && e.Dmg.Bonus == 0) ?
                "Residual" : (const char*)e.Dmg.Str(),
                e.strDmg ? (const char*)e.strDmg : "",
                Lookup(DTypeNames,e.DType));

            //if (owner && owner->HasFeat(FT_SIGNATURE_ITEMS)) 
            //  s += " / 2"; 

            s += Format(" = %d",e.vDmg);
            // inc-o94cu: omit the material note when the item's name already carries it.
            const char *matDesc = (const char*)Lookup(MaterialDescs,Material());
            String nameStr = Name(0);
            const bool nameHasMat = matDesc && *matDesc && strstr((const char*)nameStr, matDesc) != NULL;
            if (hard == -1) 
                s += nameHasMat ? Format(" vs. Immune") : Format(" vs. Immune (%s)",matDesc);
            else 
                s += nameHasMat ? Format(" vs. %d",hard) : Format(" vs. %d (%s)",hard,matDesc);

            e.aDmg = posthard; 

            s += Format(" <%d>[%s]<7>",
                (e.vDmg > hard) && (hard != -1) ? PINK : EMERALD,
                (e.vDmg > hard) && (hard != -1) ? (const char*)Format("%d damage",e.aDmg) : "unhurt");

            if (e.EActor && e.EActor->isPlayer()) {
                e.EPActor->MyTerm->SetWin(WIN_NUMBERS);
                e.EPActor->MyTerm->Clear();
                e.EPActor->MyTerm->Write(0,0,XPrint(s));
            } else if (owner && owner->isPlayer()) { 
                ((Player*)owner)->MyTerm->SetWin(WIN_NUMBERS);
                ((Player*)owner)->MyTerm->Clear();
                ((Player*)owner)->MyTerm->Write(0,0,XPrint(s));
            }
        }

        if (hard >= e.vDmg || hard == -1)
            return DONE;

        int totalHP = cHP + ((Quantity-1)*MaxHP()); 

        ASSERT(Quantity >= 1); 
        ASSERT(MaxHP()); 

        totalHP -= e.aDmg; 

        if (totalHP <= 0) {
            dcount = (int16)Quantity; 
        } else if (Quantity == 1) {
            if (totalHP < 1) {
                cHP = 0;
                dcount = 1;
            } else {
                cHP = totalHP;
                dcount = 0; 
            } 
        } else { 
            uint32 oldQuantity = Quantity; 
            Quantity = (totalHP + (MaxHP()-1))/ MaxHP(); 
            cHP = (int16)(totalHP - (Quantity * MaxHP()));
            if (cHP <= 0)
                cHP = MaxHP(); 
            dcount = (int16)(oldQuantity - Quantity); 
        } 

        if (dcount == 0) { 
            destroyed = false;
            plural = Quantity > 1;
            pre = ""; 
        } else if (dcount == Quantity) { 
            destroyed = true;
            plural = dcount > 1;
            pre = ""; 
        } else { 
            pre = XPrint("<Num> of ",dcount); 
            destroyed = true;
            plural = dcount > 1; 
        }

        damage = plural ? "are damaged" : "is damaged";
        destroy = plural ? "are destroyed" : "is destroyed";

        if (e.DType == AD_SONI || isType(T_POTION))
        {
            damage = plural ? "crack" : "cracks";
            destroy = plural ? "shatter" : "shatters";
        }

        if (e.DType == AD_FIRE)
        {
            if (isType(T_POTION))
            {
                damage = plural ? "boil" : "boils";
                destroy = plural ? "boil and explode" : "boils and explodes";
            }
            else if (isMetallic()) {
                damage = plural ? "melt" : "melts";
                destroy = plural ? "melt into slag" : "melts into slag";
            }
            else {
                damage = plural ? "burn" : "burns";
                destroy = plural ? "burn up" : "burns up";
            }
        }

        if (e.DType == AD_ACID)
        {                
            damage = plural ? "melt" : "melts";
            destroy = plural ? "melt away" : "melts away";
        }

        if (e.DType == AD_DISN)
            destroy = plural ? "disintegrate" : "disintegrates";

        if (e.DType == AD_NECR)
        {
            damage = plural ? "wither" : "withers";
            destroy = plural ? "wither away" : "withers away";
        }

        if (e.DType == AD_RUST)
        {
            damage = plural ? "rust" : "rusts";
            destroy = plural ? "rust away completely" : "rusts away completely";
        }

        /* Get the item name, but cut off the initial number */
        oname = name = strdup(Name());
        while(isdigit(name[0]) || name[0] == ' ')
            name++;

        if (destroyed)
            no_msg = false;

        if (Owner())
            Owner()->IDPrint(no_msg ? NULL : "<Str1>your <Str3> <Str4>.",
            "<Str1>the <Obj2>'s <Str3> <Str4>.",
            (const char*)pre,Owner(),name,
            destroyed ? destroy : damage);
        else
            IDPrint(NULL,"<Str>the <Str> <Str>.",
            (const char*)pre,name,
            destroyed ? destroy : damage);

        free((void*)oname);

        if (dcount == Quantity) {

            if ((isType(T_CONTAIN) || isType(T_CHEST)) && 
                ((Container*)this)->Contents) {
                    hObj h = ((Container *)this)->Contents;
                    int dmg = Hardness(e.DType) * 3 / 2; 
                    if (h) {
                        e.ETarget = this; 
                        if (e.EActor)
                            e.EActor->IPrint("The <hObj>'s contents are damaged and spill out.",myHandle);
                    } 
                    while (h) {
                        Item *it = oItem(h);
                        it->Remove(false);
                        it->PlaceAt(owner ? owner->m : om,
                            owner ? owner->x : ox,
                            owner ? owner->y : oy);
                        if (dmg > 0) { 
                            EventInfo eCopy = e;
                            eCopy.Dmg.Number = eCopy.Dmg.Sides = eCopy.Dmg.Bonus = 0; 
                            eCopy.ETarget = it; 
                            eCopy.vDmg = dmg; 
                            ReThrow(EV_DAMAGE,eCopy);
                        }
                        h = ((Container *)this)->Contents; 
                    }
            } 

            e.Died = true; 

            /* Animated Object Crash Prevention */
            for (i=0;backRefs[i];i++)
                if (isValidHandle(backRefs[i]))
                    if (oThing(backRefs[i])->HasStati(TRANSFORMED,-1,this))
                    {
                        Flags |= F_DELETE;
                        oThing(backRefs[i])->RemoveStati(TRANSFORMED);
                        Flags &= ~F_DELETE;
                        break;
                    }
                    Remove(true);
        } 

        if (DmgType == 0)
            DmgType = e.DType;
        else if (DmgType == e.DType)
            ;
        else
            DmgType = -1;

        if (e.Died && e.EActor && e.EActor->isCharacter())
            if (e.EActor->HasAbility(CA_SPELLBREAKER))
            {
                int32 Percent = (e.EActor->AbilityLevel(
                    CA_SPELLBREAKER) * 100) / e.EPActor->TotalLevel();
                int32 GainedXP[] = { 2, 5, 10, 25, 50, 100, 250, 500, 1000,
                    2500, 5000 };
                int16 Factor;
                Factor = (ItemLevel() + 2) - e.EPActor->TotalLevel();
                Factor = min(Factor,10);
                if (Factor >= 0) {
                    if (isType(T_POTION) || isType(T_SCROLL))
                        e.EActor->GainXP((GainedXP[Factor] * Percent) / 1000);
                    else
                        e.EActor->GainXP((GainedXP[Factor] * Percent) / 100);
                }  
            }

            if (GetHP() != MaxHP())
                RemoveStati(MASTERWORK);

            return DONE;

}

/////////////////////////////////////////////////////////////////////////////
//                          Specific Types of Items                        //
/////////////////////////////////////////////////////////////////////////////

Corpse::Corpse(Creature *c, int16 _Type)
	: Food(FIND("corpse"),_Type)
  {
    int t = 0;
    Image &= GLYPH_ID_MASK;
    if (c) {
      mID=c->tmID;
      StatiIterNature(c,TEMPLATE)
          GainPermStati(TEMPLATE,0,SS_MISC,1, 1, S->eID,0);
      StatiIterEnd(c)
      StatiIterNature(c,CORPSE_FLAG)
          GainPermStati(CORPSE_FLAG,oThing(S->h),
            S->Source,S->Val, S->Mag, S->eID,S->CLev);
      StatiIterEnd(c)


      Named = c->Named;
      Image |= (c->Image & GLYPH_FORE_MASK);
    } else {
      mID = FIND("human");
	  Image |= TMON(mID)->Image & GLYPH_FORE_MASK;
    } 
    TurnCreated = theGame->Turn;
    LastDiseaseDCCheck = -1; 
    Type=T_CORPSE;
  }

void Corpse::SetImage()
  {
    Image = TITEM(iID)->Image;
    if (Type == T_CORPSE) {
      Image &= GLYPH_ID_MASK;
  		Image |= (TMON(mID)->Image & GLYPH_ATTR_MASK);
      }
  }

int32 Item::Weight(bool psych_might)
  {
    int32 w;
    w = TITEM(iID)->Weight * Quantity; 
    if (!w)
      switch (Type)
        {
          case T_COIN:
            return Quantity / 500;
          case T_MISSILE:
            return Quantity / 5;
          default:
            return Quantity / 2;
        }
    return w;
  }

int32 Food::Weight(bool psych_might)
  { 
    if (psych_might)
      return Item::Weight(psych_might) / 3;
    else
      return Item::Weight();
  }  

int32 Corpse::Weight(bool psych_might)
  {
    int32 i = 1500;
    switch (Size()) {
      case SZ_MINISCULE: i = 5; break;
      case SZ_TINY:      i = 50; break;
      case SZ_SMALL:     i = 500; break;
      case SZ_MEDIUM:    i = 1500; break;
      case SZ_LARGE:     i = 4000; break;
      case SZ_HUGE:      i = 10000; break;
      case SZ_GARGANTUAN:i = 250000; break;
      case SZ_COLLOSAL:  i = 1000000; break;
      }
    switch(Type) {
      case T_FIGURE: return Item::Weight();
      case T_STATUE: return i*5 * Quantity;
      case T_CORPSE: return i * Quantity;
      default:       return i * Quantity; // ww: make the compiler happy
      }
  }


EvReturn Food::Eat(EventInfo &e)
  {
    int16 nut, full; rID dID;
    static bool confirm = false;

    if (e.EActor->HasAbility(CA_BURNING_HUNGER)) {
      bool okFood = false;
      if (isType(T_CORPSE)) {
        Corpse *c = (Corpse *)this;
        Monster *m = new Monster(c->mID);
        StatiIterNature(c,TEMPLATE)
            m->AddTemplate(S->eID);
        StatiIterEnd(this)
        m->CalcValues();
        int CR = m->ChallengeRating(); 
        if (!c->isFresh())
          e.EActor->IPrint(Format("%s is no longer fresh!",(const char*)Name(NA_THE)));
        else if (!m->isMType(MA_HAS_BLOOD))
          e.EActor->IPrint(Format("%s has no blood!",(const char*)Name(NA_THE)));
        else if (!m->HasMFlag(M_CARNI))
          e.EActor->IPrint(Format("%s was not a carnivore!",(const char*)Name(NA_THE)));
        else 
          okFood = true;
        delete m; 
      } 
      if (!okFood) {
        e.EActor->IPrint("Only the blood of a carnivorous creature will feed your burning hunger.");
        // upstream: this is a plain control-flow bug in game logic, not a
        // port artefact -- no typedef, pointer width, endianness or compiler
        // extension is involved, so it would misbehave identically on the
        // original Win32/MSVC build. The eat menu (Player.cpp) already
        // TakeOne()s the food off the stack before EV_EAT fires, and the
        // sibling vomit/full branches below both give that split-off unit
        // back via "goto StopEating" -- this refusal branch used to
        // "return ABORT" instead, skipping the give-back, so every refused
        // bite destroyed one ration even though nothing was eaten.
        // Evidence: Observed -- tools/keys/dragonkin-ration.keys, seed 1:
        // pre-fix, "9 food rations" decremented by one on every refusal,
        // reaching quantity 1 ("food ration") after 8 refused attempts;
        // post-fix, the same 8 refusals leave "9 food rations" unchanged.
        // inc-i9q.1. Not sent.
        goto StopEating;
      }
    }

    /* inc-rk030: a meal started satiated restores no fatigue; mark it. */
    if (Eaten == 0 && e.EActor->HungerState() >= SATIATED)
      GainPermStati(TRIED,e.EActor,SS_MISC,100*EV_EAT);

    Eaten += 5;

    if (isType(T_CORPSE))
      nut = CorpseNut[((Corpse *)this)->Size()];
    else
      nut = TITEM(iID)->Nutrition;

    /* Balance Adjustment */
    // ww: not needed for game balance, IMHO: 
    // nut *= 2;

    if (e.EActor->HasStati(HUNGER)) {
      full = e.EActor->GetStatiDur(HUNGER);
      if (e.EActor->HasAbility(CA_SLOW_METABOLISM))
        e.EActor->SetStatiDur(HUNGER,-1,NULL,full + max(nut / 3,1));
      else  
        e.EActor->SetStatiDur(HUNGER,-1,NULL,full + nut);
      }
    else
      full = CONTENT;

    if (TMON(e.EActor->mID)->Size >= SZ_LARGE) 
      full /= 2; // ww: large creatures can hold more food
    if (full > BLOATED + 500)
      if (e.EActor->AbilityLevel(CA_BURNING_HUNGER)) {
        full = BLOATED + 500;
      } else if (!random(20))
        {
          DPrint(e,"You vomit!",
                   "The <EActor> vomits!");
          e.EActor->SetStatiDur(HUNGER,-1,NULL,min(full/2,HUNGRY));
          e.EActor->LoseFatigue(1,false); /* inc-rk030: a vomit costs 1 fatigue */
          if (!confirm && e.EActor->yn("Stop eating?"))
                  goto StopEating;
          confirm = true; 
        } 

    if (e.EActor->HungerState() >= SATIATED && !confirm) {
      if (e.EActor->yn("You are full. Stop eating?"))
        {
          DPrint(e,"You stop eating the <EItem>.",
                   "The <EActor> stop eating the <EItem>.");
          goto StopEating;
        }
      else
        confirm = true;
      }

    if (isType(T_CORPSE)) {
      Corpse * c = (Corpse *)this;
      
      if (TMON(c->mID)->isMType(c->mID,MA_SAPIENT) &&
          !c->HasStati(TRIED,SK_WILD_LORE + 100*EV_ALIGNED,e.EActor))
        {
          /* inc-08js: first bite. Any sapient corpse is non-lawful unless the
             eater is orc/kobold/lizardfolk/drow; eating one's own race is
             non-good cannibalism for every eater. */
          bool isCannibal = e.EActor->isSameRaceAs(c->mID);
          c->GainPermStati(TRIED,e.EActor,SS_MISC,SK_WILD_LORE + 100*EV_ALIGNED);
          if (!(e.EActor->isMType(MA_ORC) || e.EActor->isMType(MA_KOBOLD) ||
                e.EActor->isMType(MA_REPTILE) || e.EActor->isMType(MA_DROW)))
            e.EActor->AlignedAct(AL_NONLAWFUL,2,"eating sapient creatures");
          if (isCannibal)
            e.EActor->AlignedAct(AL_NONGOOD,5,"cannibalism");
        } 
              
      
      int16 DC = c->noDiseaseDC();
      int16 res = e.EActor->ResistLevel(AD_DISE);

      if (res == -1 || res >= DC || c->LastDiseaseDCCheck == DC)
        ; // no disease, we're good!
      else if (DC > 60 || !e.EActor->SkillCheck(SK_WILD_LORE,DC - res,true)) {
        // yes, disease ...
        for (int trials = 0; trials < 5; trials++) { 
          dID = theGame->GetEffectID(PUR_DISEASE,0,10,0);
          if (dID && !e.EActor->HasEffStati(DISEASED,dID)) {
            e.EActor->GainPermStati(DISEASED,NULL,SS_MISC,0,0,dID);
            e.EActor->IPrint("You've contracted <Res>!",dID);
            break; 
          } 
        } 
      } 
      c->LastDiseaseDCCheck = DC; 
    } 

    /* M_POISON corpses */
    /* M_ACIDIC corpses */
        
    if (Eaten >= 100) { // ww: was == 100, that was an annoying bug!
      Eaten = 0; /* avoid 'finish eating the partly eaten food' */
      DPrint(e,"You finish eating the <EItem>.",
                 "The <EActor> finishes eating the <EItem>.");
      EvReturn res = RES(iID)->Event(e,iID);
      /* inc-rk030: finishing a meal restores max(1,nut/10) fatigue, capped at
         the maximum, unless the meal was started satiated. */
      if (!HasStati(TRIED,100*EV_EAT,e.EActor) &&
          e.EActor->cFP < e.EActor->Attr[A_FAT]) {
        e.EActor->cFP = min((int)e.EActor->Attr[A_FAT],
                            e.EActor->cFP + max(1,nut / 10));
        e.EActor->IPrint("You feel less tired.");
        }
      Remove(true);
      e.EActor->RemoveStati(ACTING);
      confirm = false; 
      if (isType(T_CORPSE))
        e.EActor->Devour(((Corpse*)this));
      return DONE;
      }

    return DONE;

StopEating:                                
    confirm = false;
    e.EActor->RemoveStati(ACTING);     
    if (Owner() != e.EActor) {
      if (Weight() > e.EActor->MaxPress())
        PlaceAt(e.EMap,e.EActor->x,e.EActor->y);
      else
        e.EActor->GainItem(this,false);     
      }
    return DONE;
}

EvReturn Corpse::Event(EventInfo &e) {
    return NOTHING;
}
	
bool Corpse::isFresh() { 
    return (theGame->Turn - TurnCreated) / HOUR_TURNS < 12; 
}
  
bool Corpse::fullyDecayed() {
    uint32 hours = (theGame->Turn - TurnCreated) / HOUR_TURNS;
    /* Takes two weeks for a corpse to decay fully. */
    return hours > 24 * 14;
}
   
int16 Corpse::noDiseaseDC() { 
    int16 baseDC;
    uint32 hours;
    
    if (TMON(mID)->isMType(mID,MA_ANIMAL))
      baseDC = 8;
    else if (TMON(mID)->isMType(mID,MA_BEAST))
      baseDC = 10;
    else if (TMON(mID)->isMType(mID,MA_UNDEAD))
      baseDC = 25;
    else if (TMON(mID)->HasFlag(M_HUMANOID))
      baseDC = 20;
    else
      baseDC = 15;
    
    StatiIterNature(this,TEMPLATE)
        if (TTEM(S->eID)->TType & TM_UNDEAD)
            baseDC = max(baseDC,25);
    StatiIterEnd(this)
        
    hours = (theGame->Turn - TurnCreated) / HOUR_TURNS;
    if (hours <= 6)
        return baseDC;
    return (int16)(baseDC + (hours - 6) / 2); 
}

EvReturn Food::Event(EventInfo &e)
	{
    switch(e.Event)
      {
        case EV_EAT:   return Eat(e);
        default: return NOTHING;
      }
	}

EvReturn Weapon::Event(EventInfo &e)
	{
		return NOTHING;
	}

EvReturn Creature::LoadCrossbow(EventInfo &e)
  {
    if (e.EActor->HasMFlag(M_NOHANDS)) {
      IPrint("You need to have hands to do that.");
      return ABORT;
      }
    /* upstream: RAPID_RELOAD must give the BETTER reload on all three
       counts -- 10 segments (not 30), no attack of opportunity, and a cock
       twice as long (40, not 20). The branch bodies were swapped, so the
       feat cost 30 and this plain crank 10. Upstream source, not a port
       artefact, so Win32 behaves the same. Tier: Observed
       (check_rapid_reload.sh red then green). inc-l59x, not sent. */
    if (HasFeat(FT_RAPID_RELOAD)) {
      DPrint(e,"You rapidly crank your <Obj>.",
             "The <EActor> rapidly reloads <his:EActor> <Obj>.",e.EItem);
      e.EActor->Timeout += 10;
      e.EItem->GainTempStati(COCKED,NULL,40,SS_MISC);
    } else {
      DPrint(e,"You crank your <Obj>.",
             "The <EActor> reloads <his:EActor> <Obj>.",e.EItem);
      e.EActor->Timeout += 30;
      e.EItem->GainTempStati(COCKED,NULL,20,SS_MISC);
      e.EActor->ProvokeAoO();
    } 
    return DONE;
  }

EvReturn Armour::Event(EventInfo &e) {
    int16 i; String str; bool id;
    switch (e.Event) {
        case POST(EV_WIELD):
          if (!activeSlot((int16)e.EParam))
            return NOTHING;
          if (!(IFlags & IF_WORN))
            return NOTHING;    
          id = false;
          for (i=0;i!=8;i++)
            if (Qualities[i])
              {
                str = "quality::";
                if (LookupOnly(APreQualNames,Qualities[i]))
                  str += Lookup(APreQualNames,Qualities[i]);
                else
                  str += Lookup(APostQualNames,Qualities[i]);
                e.eID = FIND(str);
                if (!e.eID)
                  continue;
                e.isWield = true;
                e.isItem = true;  
                e.efNum = 0;
                ReThrow(EV_EFFECT,e);
                if (i == AQ_RADIANT)
                  id = true;
              }
          if (id)
            VisibleID(e.EActor);
          return NOTHING;
        case EV_LOSEITEM:
        case EV_REMOVE:
          return NOTHING;
      }
		return NOTHING;
	}

int16 Item::ParryVal(Creature *c, bool knownOnly)
{
  return 0;
}

int16 Weapon::ParryVal(Creature *c, bool knownOnly)
{ 
  TItem * ti = TITEM(iID);
  if (!ti) return 0; 
  int val = 0; 
  val = ti->u.w.ParryMod;
  /*if (knownOnly || Known & KN_PLUS)
    val += GetPlus();*/
  // ww: adamant from the SRD 
  if (HasQuality(IQ_ELVEN)) val++;
  if (HasQuality(IQ_ORCISH)) val--;
  int8 sk = c->WepSkill(this);
  if (sk == WS_NOT_PROF) 
    val -= 4; /* if you're not trained, don't expect miracles */
  else
    val += (sk-WS_PROFICIENT) * 2; /* if you're a grand master, do expect 'em */
  /* WW: Important: no matter how amazing you are, you're not going to be
   * parrying bullets with a rock in your hand. */
  val = min(ti->u.w.ParryMod * 2,val); 
  return max(0,val);
}

bool Weapon::isBaneOf(Creature *c)
  {
    static rID BaneList[33]; int16 i;
    if (Bane == 0)
      return false;
    else if (Bane == -2)
      {
        if (!eID)
          return false;
        if (!TEFF(eID)->GetList(BANE_LIST,BaneList,32))
          { Error("Bane is -2, but eID has no BANE_LIST.");
            return false; }
        for (i=0;i!=32 && BaneList[i];i++)
          if (c->isMType(BaneList[i]))
            return true;
        return false;
      }
    else 
      return c->isMType(Bane);
  }

bool Weapon::isBaneOf(int16 MType)
  {
    static rID BaneList[33]; int16 i;
    if (Bane == 0)
      return false;
    else if (Bane == -2)
      {
        if (!eID)
          return false;
        if (!TEFF(eID)->GetList(BANE_LIST,BaneList,32))
          { Error("Bane is -2, but eID has no BANE_LIST.");
            return false; }
        for (i=0;i!=32 && BaneList[i];i++)
          if (BaneList[i] == MType)
            return true;
        return false;
      }
    else 
      return MType == Bane;
  }

        
int16 Item::ArmVal(int16 typ, bool knownOnly) { return 0; }
int16 Item::CovVal(Creature *c, bool knownOnly) { return 0; }
int16 Item::DefVal(Creature *c, bool knownOnly) { return 0; }

int16 Armour::ArmVal(int16 typ, bool knownOnly)
{ 
  TItem * ti = TITEM(iID);
  if (!ti) return 0; 
  int val = 0; 
  if (isType(T_ARMOUR)) val = ti->u.a.Arm[typ];
  if (knownOnly || Known & KN_PLUS)
    val += GetPlus();
  // ww: adamant from the SRD 
  if (HasQuality(IQ_ADAMANT)) {
    if (GetGroup() & WG_HARMOUR) val += 3; 
    else if (GetGroup() & WG_MARMOUR || isType(T_SHIELD)) val += 2; 
    else if (GetGroup() & WG_LARMOUR) val += 1; 
  } 
  if (HasQuality(IQ_ORCISH) || HasQuality(IQ_DWARVEN)) val += 1;
  return max(0,val);
}

int16 Armour::CovVal(Creature *c, bool knownOnly) 
{ 
  if (isType(T_SHIELD)) {
    int sSize = Size();
    int cSize = c ? c->GetAttr(A_SIZ) : SZ_MEDIUM; 
    int res; 
    if (c && !c->HasFeat(FT_SHIELD_EXPERT))
      return 0;
    if (sSize > cSize) res = 10;
    else if (sSize == cSize) res = 8;
    else if (sSize + 1 == cSize) res = 4;
    else if (sSize + 2 == cSize) res = 2;
    else res = 1;
    if (isKnown(KN_PLUS) || !knownOnly) 
      res += GetPlus(); 
    return res; 
  } else { 
    int base = TITEM(iID)->u.a.Cov;
    base += (isKnown(KN_PLUS) || !knownOnly) ? GetPlus() : 0; 
    return base; 
  }
}

int16 Armour::DefVal(Creature *c, bool knownOnly) 
{
  if (isType(T_SHIELD)) {
    int sSize = Size();
    int cSize = c ? c->GetAttr(A_SIZ) : SZ_MEDIUM; 
    int res; 
    if (sSize > cSize) res = 8;
    else if (sSize == cSize) res = 6;
    else if (sSize + 1 == cSize) res = 4;
    else if (sSize + 2 == cSize) res = 2;
    else res = 1;
    if (c && c->HasFeat(FT_SHIELD_FOCUS)) res += 2;
    if (isKnown(KN_PLUS) || !knownOnly) res += GetPlus(); 
    return res; 
  } else { 
    int base = TITEM(iID)->u.a.Def;
    base += (isKnown(KN_PLUS) || !knownOnly) ? GetPlus() : 0; 
    return base; 
  }
}

// ww: since things like adamant affect this and multiple places (e.g.,
// describe and calcvalues) need this, let's factor it out here
int16 Armour::PenaltyVal(Creature * c, bool for_skills)
{ 
  // note that penalties are stored negative, so 'cord armour' has '-2'
  TItem * ti = TITEM(iID);
  if (!ti) return 0; 
  int val = 0; 
  int sSize = Size();
  int cSize = c ? c->GetAttr(A_SIZ) : SZ_MEDIUM; 
  if (isType(T_SHIELD)) {
    /* upstream: a shield's check penalty is the item's own authored figure,
       not a size comparison alone. The original ladder priced every shield of
       a size the same and never read Penalty:, so the data had no say; its -10
       rung was dead as well, because the line below it repeated the test that
       selected -10 and doubled it. Upstream's defect, not the port's: the
       ladder is in the original source and behaves the same on Win32 under the
       original typedefs. Observed -- a Medium kite shield on a Medium
       character cost -6 to skills where the SRD heavy steel shield costs -2,
       and a buckler cost nothing at all. inc-rsps. Not sent. */
    val = ti->u.a.Penalty;
    if (!val)
      /* A shield from data written before Penalty: falls back to the ladder
         lib/weapons.irh now authors, so no shield is ever free. */
      val = sSize >= SZ_HUGE   ? -20 :
            sSize == SZ_LARGE  ? -10 :
            sSize == SZ_MEDIUM ?  -4 :
            sSize == SZ_SMALL  ?  -2 : -1;
    /* Penalty: states what a Medium character pays. A smaller bearer carries
       relatively more shield and a larger one relatively less: one doubling or
       halving per size step, and two steps at most in either direction. */
    int steps = max(-2, min(2, SZ_MEDIUM - cSize));
    for (; steps > 0; steps--) val *= 2;
    for (; steps < 0; steps++) val = val < 0 ? min(-1, val / 2) : val / 2;
  } else val = ti->u.a.Penalty; 
  /* The +2 answers body armour, whose Penalty: is authored two worse than the
     figure it must show: full plate is -8 in lib/weapons.irh and -6 on the
     sheet, the SRD number. A shield authors the shown figure itself. */
  if (for_skills && !isType(T_SHIELD)) val += 2; 
  // ww: magical plusses specifically don't make the armour more limber
  if (HasQuality(AQ_GRACEFUL)) 
    val /= 2;
  if (HasQuality(IQ_ELVEN))
    val += 2;
  if (HasQuality(IQ_ORCISH))
    val -= 1;
  if (HasQuality(IQ_DARKWOOD))
    // ww: from the SRD, penalty reduced by 2
    val += 2;
  if (HasQuality(IQ_MITHRIL)) 
    // ww: mithral from the SRD, armour check penalties reduced by 3
    val += 3; 
  if (HasQuality(AQ_AGILITY)) 
    val = 0;
  if (for_skills && c && c->HasFeat(FT_ARMOUR_OPTIMIZATION))
    val = (val-2)/3; 
  return min(0,val);
}

// ww: since things like adamant affect this and multiple places (e.g.,
// describe and calcvalues) need this, let's factor it out here
int32 QItem::GetGroup(void)
{ 
  TItem * ti = TITEM(iID);
  if (!ti) return 0; 
  int val = ti->Group;
  if (HasQuality(IQ_MITHRIL)) {
    // www: srd: mithril shifts heavy->med and med->light
    if (val & WG_MARMOUR) {
      val |= WG_LARMOUR; val &= ~WG_MARMOUR;
    } 
    if (val & WG_HARMOUR) {
      val |= WG_MARMOUR; val &= ~WG_HARMOUR;
    } 
  } 
  return val;
}

int32 Item::GetGroup(void)
{
  TItem * ti = TITEM(iID);
  if (!ti) return 0; 
  return ti->Group;
}

// ww: this should really be a separate field associated with the TItem,
// but we'll just use the Penalty for now
int16 Armour::MaxDexBonus(Creature * c)
{
  int pen = PenaltyVal(c,false);
  return max(0, 9 + pen);
}

uint32 Creature::ArmourType() {
    int32 at = 0;
    for(uint8 i=0;i!=SL_LAST;i++)
      if (InSlot(i))
        if (InSlot(i)->Type == T_ARMOUR)
          if (InSlot(i)->GetGroup() > at)
            at = InSlot(i)->GetGroup();
    return at;
}

Dice Weapon::SDmg()
  {
    static Dice d;
    d = TITEM(iID)->u.w.SDmg;
    // ww: already in CalcValues d.Bonus += Plus;
    return d;
  }

Dice Weapon::LDmg()
  {
    static Dice d;
    d = TITEM(iID)->u.w.LDmg;
    // ww: already in CalcValues d.Bonus += Plus;
    return d;
  }

bool Item::HasSpell(uint16 sp)
  {
    rID sID, sID2 = theGame->SpellID(sp);
    TItem *ti = TITEM(iID);
    for(sID = ti->FirstRes(AN_SPELLS); sID ;sID = ti->NextRes(AN_SPELLS))
      if (sID == sID2)
        return true;
    return false;
  }

const char * const IntuitLevels[INTUIT_LEVEL_COUNT] = {
    "<7>mundane<7>",
    "<3>magical<7>",
    "<5>good<7>",
    "<6>great<7>",
    "<4>excellent<7>",
    "<12>superior<7>",
    "<14>legendary<7>",
    "<15>unearthly<7>"
};

int Item::IntuitTier()
  {
    if (!Inscrip.GetLength())
      return -1;
    for (int k = 0; k != INTUIT_LEVEL_COUNT; k++)
      {
        String w = XPrint(IntuitLevels[k]);
        if (w.GetLength() && !strncmp(Inscrip, w, w.GetLength()))
          return k;
      }
    return -1;
  }

/* inc-ibzyp: the value a viewer may learn from this item, on one scale (gp
   after the shop /3): known magic and plus gives the true price; an intuition
   hint gives the price of an item at the middle of the levels that hint spans;
   anything else gives the plain base item. It never reads an unidentified
   item's effect or plus, so a sort on it reveals nothing. Hint k covers levels
   3(k-1)..3(k-1)+2, so the midpoint is 3(k-1)+1 (PROVISIONAL, inc-ibzyp). The
   result is clamped so that the difference of two keys fits an int32. */
int32 Item::KnownValue(Creature *viewer)
  {
    int32 v;
    int t;
    if (isKnown(KN_MAGIC) && isKnown(KN_PLUS))
      v = getShopCost(NULL,NULL);
    else if ((t = IntuitTier()) >= 1)
      v = getShopCost(NULL,NULL,3 * (t - 1) + 1);
    else
      v = getShopCost(NULL,NULL,-2);
    return min(v,(int32)1000000000);
  }

int16 Item::PItemLevel(Creature *cr)
  {
    if (cr->HasStati(TRUE_SIGHT))
      return ItemLevel();
    return max(ItemLevel(),GetStatiMag(MAGIC_AURA));
  }

/* True for a god emblem the autopickup sweep must leave alone: an eID that is
   some god's HOLY_SYMBOL effect. A holy symbol ITEM (T_SYMBOL) qualifies whatever
   its god grants -- Hesani's granting symbol (EA_GRANT) is still a holy symbol,
   and the priest who rolled Hesani drops one that must stay exempt just like the
   other 16 gods'. A god-marked SHIELD qualifies only when the emblem grants
   nothing (EA_GENERIC): a real shield enchantment -- Hesani's buckler -- is magic
   the player wants, so it still hoards. bd inc-upw.52. */
bool Item::isFlavorGodMark()
  {
    int16 i;
    if (!eID || !TEFF(eID))
      return false;
    for (i = 0; i != theGame->LastGod(); i++)
      if (eID == TGOD(theGame->GodID(i))->GetConst(HOLY_SYMBOL))
        return isType(T_SYMBOL) || TEFF(eID)->ef.eval == EA_GENERIC;
    return false;
  }

int16 Item::ItemLevel(bool bounded)
  {
    int16 eff_lev, cost_lev;

    /* fjm: I'm getting iID == 0 here, with a valid Item object.
       Need to track this down. For now, use this to prevent
       crashes. */
    if (!iID)
      return 1;

    cost_lev = TITEM(iID)->Level;

    if (eID > 0)
      eff_lev = LevelAdjust(TEFF(eID)->Level,0,Plus);
    else
      eff_lev = 0; 

    return max(eff_lev,cost_lev);
  }

int16 Weapon::ItemLevel(bool bounded)
  {
    int16 i,j,QPlus,base; 
    /* This is HUGELY generous by the standards of the original
       OGL system. It means that by the time a PC of 7th level
       has finished completely to the 10th level of the dungeon,
       they'll have a weapon with an effective plus of about +12.
       Then again, it bears noting that we give the spellcasters
       a similar huge boost with the mana system, warriors lose
       their multiple high attacks from high BAB, and in the base
       system, throwing a single lone character into a dungeon
       would be unplayable. So I think (hope) that this balances
       out. */    
       // ww: it *is* too generous ...
    int8 PlusLevels[] =
      { 0, 0, 1, 2, 3, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 
        13, 14, 15, 16, 17, 18, 19, 20 };
    base = Item::ItemLevel(bounded);
    /* Specific weapons have their level calculated taking their
       qualities into account. */
    if (eID)
      return base;
    QPlus = Plus;
    for(i=0;i!=8;i++)
      if (Qualities[i] && QualityIsWeapon(Qualities[i])) {
        for (j=0;QualityMods[j][0] != -1;j++)
          if (QualityMods[j][0] == Qualities[i])
            QPlus += QualityMods[j][1];
        }

    //base += PlusLevels[min(22,QPlus)];
    //base += min(22,(QPlus*150)/100);
    base = min(22,(QPlus*100)/100);
    
    // a +5 sword with no other qualities should be level
    // 10, even though a +5 flaming sword is also level
    // 10, otherwise high-bonus swords are too easy for
    // dwarves and bards to make.
    if (bounded)
      base = max(base,Plus*2);
    
    return base;
  }

int16 Armour::ItemLevel(bool bounded)
  {
    int16 i,j,QPlus,base; 
    int8 PlusLevels[] =
      { 0, 0, 1, 2, 3, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 
        13, 14, 15, 16, 17, 18, 19, 20 };
    base = Item::ItemLevel(bounded);
    /* Specific weapons have their level calculated taking their
       qualities into account. */
    if (eID)
      return base;
    if (Type != T_ARMOUR && Type != T_SHIELD)
      return base; 
    QPlus = Plus;
    for(i=0;i!=8;i++)
      if (Qualities[i] && QualityIsArmor(Qualities[i])) {
        for (j=0;AQualityMods[j][0] != -1;j++)
          if (AQualityMods[j][0] == Qualities[i])
            QPlus += AQualityMods[j][1];
        }

    // base += PlusLevels[min(22,QPlus)];
    base += min(22,(QPlus*150)/100);
    
    // a +5 sword with no other qualities should be level
    // 10, even though a +5 flaming sword is also level
    // 10, otherwise high-bonus swords are too easy for
    // dwarves and bards to make.
    if (bounded)
      base = max(base,Plus*2);
    
    return base;
  }

int16 QItem::ItemLevel(bool bounded)
  {
    int16 i,j,QPlus,base; 
    int8 PlusLevels[] =
      { 0, 0, 1, 2, 3, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 
        13, 14, 15, 16, 17, 18, 19, 20 };
    base = Item::ItemLevel(bounded);
    if (Type != T_ARMOUR && Type != T_SHIELD)
      return base; 
    QPlus = Plus;
    for(i=0;i!=8;i++)
      if (Qualities[i] && QualityIsArmor(Qualities[i])) {
        for (j=0;AQualityMods[j][0] != -1;j++)
          if (AQualityMods[j][0] == Qualities[i])
            QPlus += AQualityMods[j][1];
        }

    // base += PlusLevels[min(22,QPlus)];
    base += min(22,(QPlus*150)/100);
    return base;
  }

// ww: otherwise a +0 corrosive long bow of speed is "mundane" 
bool Weapon::isMagic() {
  return Item::isMagic() || ItemLevel() > Item::ItemLevel();
}
bool Armour::isMagic() {
  return Item::isMagic() || ItemLevel() > Item::ItemLevel();
}
// ww: can you use your Strength bonus with this weapon? 
bool Weapon::useStrength() {
  return (!HasIFlag(WT_NO_STRENGTH) || HasQuality(WQ_MIGHTY));
}
// ww: can you use this weapon in a grapple? 
bool Weapon::useInGrapple(Creature *c) {
  return (Size(c) <= SZ_TINY || 
      Size(c) <= c->Attr[A_SIZ] - 2 ||
      HasIFlag(WT_ENTANGLE) ||
      (c->HasStati(ENGULFED) && Size(c) <= c->Attr[A_SIZ]));
}

bool Weapon::QualityOK(int8 q,uint8 lev) {

    /*
  theGame->GetPlayer(0)->IPrint(Format("Weapon::QOK(%d) %s HasQuality(q) = %d, IQ_SILV = %d.", q, (const char*)Name(), HasQuality(q), HasQuality(IQ_SILVER)));
  */

    if (Qualities[7])
      return false;
    if (HasQuality(q))
      return false;
    /* Don't generate orcish rocks or flaming boulders! */
    if (iID == FIND("rock") || iID == FIND("boulder"))
      return false;
    switch(q)
      {
        case WQ_QUICK_LOADING:
          if (!HasIFlag(WT_CROSSBOW))
            return false; 
          break; 

        case WQ_IMPACT: 
          if (TITEM(iID)->Weight < 40)
            return false; 
          break; 
          // long swords, light maces: yes
          // rapier, whip: no

        case WQ_VENOM:
        case WQ_NIGHT:
          if (!(TITEM(iID)->HasFlag(WT_SUPER_SNEAK)))
            return false; 
          break; 

        case WQ_DEFENDING:
          if (TITEM(iID)->u.w.ParryMod == 0) return false;
          else break; 

        case WQ_MIGHTY: 
          if (!HasIFlag(WT_NO_STRENGTH)) return false;
          else break; 

        case WQ_STUNNING: 
          if (HasIFlag(WT_STUNNING)) return false;
          else break; 

        case WQ_ENERGY: 
          if (HasIFlag(WT_PENETRATING)) return false;
          else break; 

        case IQ_FEATHERLIGHT: 
          /* ww: massive weapon size hack: there's no point in generating
           * featherlight daggers for any player or featherlight longswords
           * for a human player ... */
          /* fjm: They should still exist, in a "game world continuity" sense,
             but let's make them *rare*. */
          if (random(20)) {
            if (Size(NULL) <= TMON(theGame->GetPlayer(0)->mID)->Size)
              return false; 
            else if (!QItem::QualityOK(q,lev))
              return false;
          }
          break; 

        case WQ_FLAMING:
        case WQ_FROST:
        case WQ_THUNDERING:
        case WQ_CORROSIVE:
        case WQ_SHOCKING:
          if (HasQuality(WQ_FLAMING) || HasQuality(WQ_FROST) ||
                HasQuality(WQ_SHOCKING) || HasQuality(WQ_CORROSIVE) ||
                HasQuality(WQ_THUNDERING))
            return false;
         break;
        case WQ_LAWFUL:
          if (HasQuality(WQ_CHAOTIC) || HasQuality(WQ_BALANCE))
            return false;
         break;
        case WQ_CHAOTIC:
          if (HasQuality(WQ_LAWFUL) || HasQuality(WQ_BALANCE))
            return false;
         break;
        case WQ_DISRUPTION:
          if (!TITEM(iID)->HasFlag(WT_BLUNT))
            return false;
         break;
        case IQ_PROFICIENT: 
          if (isType(T_MISSILE))
            return false; 
          break; 
        case WQ_WARNING: 
          if (isType(T_MISSILE) || TITEM(iID)->HasFlag(WT_NO_MELEE))
            return false; 
          break; 
        case WQ_SUNDERING: 
          if (isType(T_MISSILE) || isType(T_BOW))
            return false;
          break; 
        case WQ_KEEN: 
          if (isType(T_MISSILE))
            return false; 
          /* fall through */
        case WQ_VORPAL:
          if (!TITEM(iID)->HasFlag(WT_SLASHING) &&
              !TITEM(iID)->HasFlag(WT_PIERCING))
            return false;
          if (theGame->GetPlayer(0))
            if (theGame->GetPlayer(0)->ChallengeRating() < 5)
              return false;
         break;
        case WQ_HOLY:
          if (HasQuality(WQ_UNHOLY) || HasQuality(WQ_SOULDRINK) ||
              HasQuality(WQ_VAMPIRIC) || HasQuality (WQ_UNHOLY) ||
              HasQuality(WQ_BALANCE))
            return false;
         break;
        case WQ_UNHOLY: case WQ_SOULDRINK: case WQ_VAMPIRIC:
          if (HasQuality(WQ_HOLY) || HasQuality(WQ_BALANCE))
            return false;
         break;
        case WQ_BURST:
          if (!(HasQuality(WQ_FLAMING) || HasQuality(WQ_FROST) ||
                HasQuality(WQ_SHOCKING) || HasQuality(WQ_CORROSIVE) ||
                HasQuality(WQ_THUNDERING)))
            return false;
         break;
        case WQ_SLEEP:
          /* upstream: the original source refused WQ_SLEEP unconditionally and
             applied no on-hit effect, so no weapon (Kysul's blessed trident
             included) ever got it; identical on Win32 and the original
             compiler. Observed, inc-30ur, NOT sent. */
         break;
        case WQ_DANCING:
        case WQ_PARRYING:
        case WQ_ENTROPIC:
          /* Not Implemented Yet */
          return false;

        case WQ_SLAYING: 
          if (theGame->GetPlayer(0))
            if (theGame->GetPlayer(0)->ChallengeRating() < 5)
              return false;
         break;      

        case WQ_RETURNING:
          if (!(TITEM(iID)->Group & WG_THROWN) || isType(T_BOW))
            return false;
          break; 

        case WQ_DISTANCE:
          if (!TITEM(iID)->u.w.RangeInc)
            return false;
         break;

        // ww: previously cleaving and smiting keyed off RangeInc, but that
        // led to some non-intuitive rule-outs
        case WQ_CLEAVING:
        // cleaving involves swinging through one enemy and hitting
        // another: it makes sense with swords and mauls, but not with
        // spears -- rule out piercing and bows
          if (TITEM(iID)->Type == T_BOW || TITEM(iID)->Type == T_MISSILE ||
              HasIFlag(WT_NO_MELEE))
            return false; // no bows
          if (!HasIFlag(WT_SLASHING) && !HasIFlag(WT_BLUNT)) return false;
            return false; // must be a swing
          break; 

        case WQ_SPEED:  // ww: no missiles
          if (TITEM(iID)->Type == T_MISSILE)
            return false;
          break; 

        case WQ_SMITING:
          if (TITEM(iID)->Type == T_BOW || 
              TITEM(iID)->Type == T_MISSILE ||
              HasIFlag(WT_NO_MELEE))
            return false; // no bows
          break;

    case IQ_SILVER: case IQ_MITHRIL: case IQ_ADAMANT:
    case IQ_IRONWOOD: case IQ_DARKWOOD: 
    case IQ_ELVEN: case IQ_DWARVEN: case IQ_ORCISH:
          if (!QItem::QualityOK(q,lev))
            return false;
          break; 

    }
    // TODO: Should this be pointless?
    Qualities[7] = q;
    if (ItemLevel() > lev)
      { Qualities[7] = 0; return false; }
    Qualities[7] = 0;
    return true;
}

bool QItem::QualityOK(int8 q,uint8 lev)
{
  if (isType(T_COIN) || isType(T_BOOK))
    return false;
  if (Qualities[7])
    return false;
  if (HasQuality(q))
    return false;

  const int t = TITEM(iID)->Type;
  if (t == T_POTION || t == T_COIN || t == T_FOOD || t == T_SCROLL || 
      t == T_TOOL)
    return false; 

  /*
  theGame->GetPlayer(0)->IPrint(Format("QItem::QOK %s HasQuality(q) = %d, IQ_SILV = %d.", (const char*)Name(), HasQuality(q), HasQuality(IQ_SILVER)));
  */

  switch (q) { 
    // first: the building materials! 
    case IQ_SILVER: 
      if (Material() == MAT_MITHRIL || Material() == MAT_ADAMANT)
        return false; 
    case IQ_MITHRIL:
    case IQ_ADAMANT:
      // ww: by magic fiat, you can make almost anything out of silver --
      // "mitrhil longbow", "silver spear", "adamant sling bullet" --
      // they all make sense. However, "silver hide armour" and
      // "adamant leather armour", "mitrhil void" don't work. 
      
      /* fjm: However, we want to rule out "silver robes", "adamant
         copper wand", "mithril embroidered cloak", etc. */
      if (isType(T_CLOAK) || isType(T_CLOTHES) || isType(T_WAND) ||
          isType(T_BOOTS) || isType(T_BOOK) || isType(T_STAFF) ||
          isType(T_GIRDLE) || isType(T_AMULET) || isType(T_RING) ||
          isType(T_DUST)|| isType(T_CONTAIN) || isType(T_SCROLL) ||
          isType(T_POTION) || !stricmp(NAME(iID),"hat"))
        return false;
      
      if (isWooden() && TITEM(iID)->Type==T_ARMOUR)
        return false; 
      {
        switch (Material()) {
          case MAT_GLASS:
          case MAT_GEMSTONE: 
          case MAT_INDESTRUCTABLE_STONE:
            return false;
        }
      }
      if (!isCorporeal() || (isOrganic() && !isWooden()) || Material() == MAT_IRONWOOD || Material() == MAT_DARKWOOD)
        return false; 
      else
        return true; 

    case IQ_IRONWOOD: 
      // ironwood turns iron into "wood" ...
      return ((TITEM(iID)->Material == MAT_IRON) && Material() == MAT_IRON);
    case IQ_DARKWOOD: 
      // darkwood turns wood into "wood++" 
      return ((TITEM(iID)->Material == MAT_WOOD) && Material() == MAT_WOOD);

    // first: the races materials! 
    case IQ_ELVEN:
    case IQ_DWARVEN:
    case IQ_ORCISH:
      if (!(isType(T_WEAPON) || isType(T_ARMOUR) || isType(T_BOW) ||
            isType(T_SHIELD) || isType(T_MISSILE)))
        return false;
      if (HasIFlag(WT_RACIAL))
        return false; 
      else 
        return true; 
      if (HasQuality(IQ_ELVEN) || HasQuality(IQ_DWARVEN) || HasQuality(IQ_ORCISH))
        return false;
      if (q == IQ_ELVEN && HasQuality(IQ_ADAMANT))
        return false;
      if (q == IQ_ORCISH && HasQuality(IQ_MITHRIL))
        return false;
      return true;
    case IQ_FEATHERLIGHT:
      return true; 

    default: 
      return false;
  } 
}

bool Armour::QualityOK(int8 q,uint8 lev) {
    if (Qualities[7])
        return false;
    if (HasQuality(q))
        return false;

    switch (q) {
    case AQ_FEARSOME:
    case AQ_SHIFTING:
    case AQ_BANEBLIND:
    case AQ_SPIKED:
    case AQ_MAGIC_RES:
        return false; // ww: not yet implemented
        break;
    case AQ_LIGHT_FOR:
    case AQ_MEDIUM_FOR:
    case AQ_HEAVY_FOR:
        if (HasQuality(AQ_LIGHT_FOR) || HasQuality(AQ_MEDIUM_FOR) || HasQuality(AQ_HEAVY_FOR))
            return false;
        // TODO: Should this fall through?
    case AQ_ETHEREALNESS:
    case AQ_SLICK:
    case AQ_MIGHT:
    case AQ_ENDURANCE:
    case AQ_HEALING:
    case AQ_STABILITY:
    case AQ_COMMAND:
    case AQ_RADIANT:
        if (isType(T_SHIELD))
            return false;
        break;
    case AQ_GRACEFUL: // shield OK 
        break; 
    case AQ_ARROW_DEF:
    case AQ_ANIMATED:
    case AQ_BASHING:
    case AQ_REFLECTION:
        if (!isType(T_SHIELD))
            return false;
        return false; // ww: not yet implemented 
        break;
    case AQ_SHADOW:
        if (isType(T_SHIELD))
            return false;
        // TODO: Should this fall through?
    case AQ_BLINDING:
        if (HasQuality(AQ_BLINDING) || HasQuality(AQ_SHADOW))
            return false;
        break;
    case AQ_INVULN:
    case AQ_GREAT_INV:
        if (isType(T_SHIELD))
            return false;
        if (HasQuality(AQ_INVULN) || HasQuality(AQ_GREAT_INV))
            return false;
        break;
    case AQ_SILENT:
    case AQ_AGILITY:
        if (isType(T_SHIELD))
            return false;
        if (TITEM(iID)->Group != WG_LARMOUR)
            return false;
        break;
    case IQ_SILVER:
    case IQ_MITHRIL:
    case IQ_ADAMANT:
    case IQ_IRONWOOD:
    case IQ_DARKWOOD: 
    case IQ_ELVEN:
    case IQ_DWARVEN:
    case IQ_ORCISH:
        if (!QItem::QualityOK(q,lev))
            return false;
        break; 
    }

    // TODO: Should be pointless?
    Qualities[7] = (int8)q;
    if (ItemLevel() > lev) {
        Qualities[7] = 0;
        return false;
    }
    Qualities[7] = 0;
    return true;
}

void QItem::RemoveQuality(int8 q) {
  switch (q)
    {
      case IQ_MASTERWORK:
        IFlags &= ~IF_MASTERWORK;
        return;
      case IQ_GHOST_TOUCH:
        IFlags &= ~IF_GHOST_TOUCH;
        return;
      case IQ_BLESSED:
        IFlags &= ~IF_BLESSED;
        return;
    }

  for(int16 i=0;i!=8;i++)
    if (Qualities[i] == q) 
      Qualities[i] = 0; 
  if (isType(T_WEAPON) || isType(T_MISSILE) || isType(T_BOW)) 
    if (!HasQuality(WQ_BANE) && !HasQuality(WQ_SLAYING))
      SetBane(0); 
  return; 
} 

void QItem::PurgeAllQualities()
  {
    memset(Qualities,0,sizeof(Qualities));
    /* upstream: purging must clear the bane on every combat weapon type --
       T_WEAPON, T_BOW, T_MISSILE -- as RemoveQuality just above does, because
       isType is an exact match; T_STAFF excluded. Upstream's: an exact type
       comparison present since the 2014 import. Observed via
       tools/check_weapon_types.sh, inc-f38k, not sent. */
    if (isType(T_WEAPON) || isType(T_BOW) || isType(T_MISSILE))
      SetBane(0);
  }

void Weapon::RandomBane()
  {
    int16 Targets[] = {
      MA_HUMAN, MA_ELF, MA_ILLITHID, MA_ABERRATION, MA_ANIMAL, MA_DWARF,
      MA_DROW, MA_FAERIE, MA_GOBLIN, MA_KOBOLD, MA_ORC, MA_GOBLINOID,
      MA_LYCANTHROPE, MA_NAGA, MA_CELESTIAL, MA_BEAST, MA_CONSTRUCT,
      MA_GOLEM, MA_DRAGON, MA_ELEMENTAL, MA_GIANT, MA_GENIE, MA_UNDEAD,
      MA_MYTHIC, MA_OUTSIDER, MA_QUYLTHULG, MA_REPTILE, MA_TROLL,
      MA_VAMPIRE, MA_DEMON, MA_DEMON, MA_DEVIL, MA_DEVIL, MA_UNDEAD, 
      MA_ORC, MA_TROLL, 0 };
    int16 i = 0;
    while (Targets[i])
      i++;
      
    SetBane(Targets[random(i)]);
    ASSERT(GetBane());
  }

void QItem::AddQuality(int8 q, int16 param)
  { 


    switch (q) {
      case IQ_MASTERWORK:
        IFlags |= IF_MASTERWORK;
        return;
      case IQ_GHOST_TOUCH:
        IFlags |= IF_GHOST_TOUCH;
        return;
      case IQ_BLESSED:
        IFlags |= IF_BLESSED;
        return;
        
      case IQ_SILVER: 
      case IQ_MITHRIL: 
      case IQ_ADAMANT:
      case IQ_IRONWOOD: 
      case IQ_DARKWOOD: 
        RemoveQuality(IQ_SILVER);
        RemoveQuality(IQ_MITHRIL);
        RemoveQuality(IQ_ADAMANT);
        RemoveQuality(IQ_IRONWOOD);
        RemoveQuality(IQ_DARKWOOD);
        break;

      case IQ_ELVEN: 
      case IQ_DWARVEN: 
      case IQ_ORCISH:
        RemoveQuality(IQ_ELVEN);
        RemoveQuality(IQ_DWARVEN);
        RemoveQuality(IQ_ORCISH);
        break; 
    }
    
    if (isType(T_WEAPON) || isType(T_MISSILE) || isType(T_BOW)) 
      if (q == WQ_SLAYING || q == WQ_BANE) {
        if (param && !GetBane())
          SetBane(param);
        else if (GetBane() == 0)
          RandomBane();
        }
    
    for(int16 i=0;i!=8;i++)
      if (Qualities[i] == q) 
        return;
      else if (!Qualities[i])
        { Qualities[i] = q; return; }
    //Error(">8 qualities added to one weapon!"); 
    return;
  }



int8 QItem::Material()
  {
    if (HasQuality(IQ_MITHRIL))
      return MAT_MITHRIL;
    else if (HasQuality(IQ_ADAMANT))
      return MAT_ADAMANT;
    else if (HasQuality(IQ_DARKWOOD))
      return MAT_DARKWOOD;
    else if (HasQuality(IQ_IRONWOOD))
      return MAT_IRONWOOD;
    else if (HasQuality(IQ_SILVER))
      return MAT_SILVER;
    else if (HasQuality(IQ_WROUGHT))
      return MAT_WROUGHT;
    else if (HasQuality(IQ_ORCISH) && (TITEM(iID)->Material == MAT_IRON))
      return MAT_WROUGHT;
      
    return TITEM(iID)->Material;
  }


int16 Weapon::Size(Creature * wield)
  {
    int sofar = TITEM(iID)->Size; 
    if (HasQuality(IQ_FEATHERLIGHT) && wield)
      sofar = max(SZ_TINY,sofar - 1);
    if (wield && wield->HasFeat(FT_SPEAR_AND_SHIELD) && 
        wield->InSlot(SL_READY) &&
        wield->InSlot(SL_READY)->isType(T_SHIELD) && 
        isGroup(WG_SPEARS|WG_LANCES|WG_POLEARMS))
      sofar = max(SZ_TINY,sofar - 1);
    return sofar; 
  }

int16 Weapon::Threat(Creature* cr)
  {                            
    int8 Threat, Mult = 1;
    Threat = TITEM(iID)->u.w.Threat;
    if (HasQuality(WQ_KEEN))
      Mult += 1;
    if (cr && cr->HasFeat(FT_IMPROVED_CRIT))
      if (cr->isMonster() || cr->HasEffStati(IMP_CRIT,iID))
        Mult += 1;
    if (cr && cr->WepSkill(this) >= WS_GRAND_MASTERY)
      Mult += 1; 
    return 21 - (Threat*Mult);
  }

int16 Weapon::CritMult(Creature* cr)
  {
    int16 Mult = TITEM(iID)->u.w.Crit;
    if (cr->WepSkill(this) >= WS_HIGH_MASTERY)
      Mult += 1; 
    return Mult; 
  } 

int16 Weapon::RangeInc(Creature *cr)
  {
    int16 rinc = 0;
    if (!(TITEM(iID)->Group & WG_THROWN))
      if (!isType(T_BOW))
        return 0;      
    rinc = max ( TITEM(iID)->u.w.RangeInc, 1 ) ;
    if (HasQuality(WQ_DISTANCE))
      rinc *= 2; 
    switch (cr->WepSkill(this)) {
      case WS_GRAND_MASTERY: rinc *= 3; break;
      case WS_HIGH_MASTERY:  rinc *= 2; break;
    }
    return rinc; 
  }

int16 Weapon::DamageType(Thing * target)
{
  if (TITEM(iID)->HasFlag(WT_FIRE_DAMAGE))
    return AD_FIRE;
  int def =  
      TITEM(iID)->HasFlag(WT_SLASHING) ? AD_SLASH :
      TITEM(iID)->HasFlag(WT_PIERCING) ? AD_PIERCE : AD_BLUNT;
  if (!target || !target->isCreature())
    return def;
  Creature * c = (Creature *)target;
  int def_res = c->ResistLevel(def);
  int res; 
  if (def_res == -1) def_res = 999999;


  if (TITEM(iID)->HasFlag(WT_SLASHING) &&
      (res = c->ResistLevel(AD_SLASH)) != -1 && 
      res < def_res) {
    def = AD_SLASH;
    def_res = res; 
  }
  if (TITEM(iID)->HasFlag(WT_PIERCING) &&
      (res = c->ResistLevel(AD_PIERCE)) != -1 && 
      res < def_res) {
    def = AD_PIERCE;
    def_res = res; 
  }
  if (TITEM(iID)->HasFlag(WT_BLUNT) &&
      (res = c->ResistLevel(AD_BLUNT)) != -1 && 
      res < def_res) {
    def = AD_BLUNT;
    def_res = res; 
  }
  return def; 
}

bool Item::canFinesse() { return false; }

bool Weapon::canFinesse()
  {
    return isGroup(WG_DAGGERS|WG_SBLADES|WG_LIGHT|WG_STAVES|WG_FLEXIBLE|WG_MARTIAL);
  }

int32 QItem::Weight(bool psych_might)
  {
    int base = Item::Weight(psych_might);

    if (HasQuality(IQ_ELVEN))
      base = (base * 75) / 100;
    if (HasQuality(IQ_DWARVEN))
      base = (base * 125) / 100;
    if (HasQuality(IQ_DARKWOOD) || HasQuality(IQ_MITHRIL))
      base = base / 2;
    if (HasQuality(IQ_FEATHERLIGHT))
      base = base / 4; 
    /* ww: I don't see anything in the description about this stuff being
     * heavier ... 
    if (HasQuality(WQ_ORCISH))
      return (TITEM(iID)->Weight*150)/100;
      */
    return base; 
  }

int16 QItem::Hardness(int8 DType)
  {
    return Item::Hardness(DType);
  }


