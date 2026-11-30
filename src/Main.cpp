/* MAIN.CPP -- See the Incursion LICENSE file for copyright information.

     This file implements the main game loop, and also contains
   functions to handle gamestates other than normal play, such
   as the gravestone screen at the end and the opening menu.

     void main()
     Game::Game()
     void Game::NewGame(rID mID)
     void Game::Play()
     void Game::StartMenu()
     void Player::Gravestone()

     void BuildSpellList()

*/

#ifdef UNDEF_WIN32
#include <windows.h>
#include <Winbase.h>
#include <tchar.h>
#endif

#include "Incursion.h"
#include "HideCheck.h"
#include "MapAudit.h"
#include <time.h>

#include <stdio.h>  /* defines FILENAME_MAX */
#ifdef WIN32
    #include <direct.h>
    #define platf_getcwd _getcwd
#else
    #include <unistd.h>
    #define platf_getcwd getcwd
#endif

/* A scripted session is only a regression test if it plays the same game
   twice, and the game could not: it reached for the clock as a source of
   randomness in six places -- twice here, twice while a character is built
   (src/Create.cpp), once per equipment roll (src/Annot.cpp) and once after
   choosing spell formulas (src/Skills.cpp). Every one of them now calls this.

   Unset, which is the normal case for anybody playing the game, this is
   time(NULL) and nothing has changed. Set, it counts up from the given
   number: each call still sees a different value, as it did from the clock,
   but the series repeats exactly on the next run. */
static unsigned long seedTick = 0;
unsigned long NextSeed(void) {
    const char *s = getenv("INCURSION_SEED");

    if (s && *s)
        return strtoul(s, NULL, 10) + seedTick++;
    return (unsigned long)time(NULL);
}
unsigned long NextSeedTick(void) { return seedTick; }
void SetNextSeedTick(unsigned long t) { seedTick = t; }

/* Seed the cosmetic stream, ONCE, WITHOUT TOUCHING NextSeed()'S TICK.

   NextSeed() above hands out seed+0, seed+1, seed+2 in call order, and every
   re-seed point in the game draws from that series: store stock, equipment
   rolls, spell formulas, and the two in this file. Calling it here for the
   cosmetic seed would consume a tick and shift every later gameplay seed --
   which is the defect the cosmetic stream exists to prevent, reappearing one
   level up and harder to see. So this reads INCURSION_SEED directly and offsets
   it by a constant, and the tick is left exactly where it was.

   The offset keeps the two streams from starting on the same value, which
   would make a cosmetic draw and a gameplay draw agree for a while and hide a
   mistaken call behind a coincidence. bd inc-rir0. */
static void SeedCosmeticStream(void) {
    const char *s = getenv("INCURSION_SEED");
    unsigned long base = (s && *s) ? strtoul(s, NULL, 10)
                                   : (unsigned long)time(NULL);
    init_cosmetic_rand(base + 0x5EED0C05UL);

    /* Both hooks exist for tools/check_rng_split.sh and are documented in
       tools/README.md: they spend draws off one stream so the check can prove
       the other is unmoved. A burn on the cosmetic stream MUST change nothing
       a session does; a burn on the gameplay stream MUST change it, which is
       what stops the check passing for the wrong reason. bd inc-rir0. */
    {
        const char *cb = getenv("INCURSION_COSMETIC_BURN");
        const char *gb = getenv("INCURSION_RNG_BURN");
        long i, n;
        if (cb && *cb)
            for (i = 0, n = strtol(cb, NULL, 10); i < n; i++)
                (void)cosmetic_int32();
        if (gb && *gb)
            for (i = 0, n = strtol(gb, NULL, 10); i < n; i++)
                (void)genrand_int32();
    }
}

Map* TheMainMap;
extern bool QuestMode;
Tile *MapLetterArray[127];

void BuildSpellList();

Game * theGame;
//#define BUILD_SPELL_LIST

extern String * StrBufDelQueue[STRING_QUEUE_SIZE];
extern int32    iStrBufDelQueue;

Game::Game() : Object(T_GAME) {
    memset(StrBufDelQueue,0,sizeof(String*)*STRING_QUEUE_SIZE);
    iStrBufDelQueue = 0;

    memset(Modules,0,sizeof(Module*)*MAX_MODULES);
    memset(MDataSeg,0,sizeof(const char*)*MAX_MODULES);
    memset(MDataSegSize,0,sizeof(uint32)*MAX_MODULES);

    memset(DungeonLevels,0,sizeof(hObj*)*MAX_DUNGEONS);
    memset(DungeonSize,0,sizeof(int16)*MAX_DUNGEONS);
    memset(DungeonID,0,sizeof(rID)*MAX_DUNGEONS);

    Timestopper = 0;
    PlayMode = false;
    ItemGenNum = 10;
    DestroyCount = 0;
    srand((unsigned)NextSeed());
    SeedCosmeticStream();
}


extern hObj excessItems[30];

void Game::NewGame(rID mID, bool reincarnate) {
    int16 i;
    Player *pp;

    T1->SetWin(WIN_SCREEN);
    T1->Clear();
    T1->SetMode(MO_CREATE);

    memset(DungeonLevels, 0, sizeof(hObj*) * MAX_DUNGEONS);
    memset(DungeonID, 0, sizeof(rID) * MAX_DUNGEONS);
    memset(DungeonSize, 0, sizeof(int16) * MAX_DUNGEONS);

    for (i = 0; i != MAX_MODULES; i++)
        if (Modules[i]) {
            MDataSegSize[i] = Modules[i]->szDataSeg + 
                (Modules[i]->szMon * sizeof(MonMem) +
                Modules[i]->szItm * sizeof(ItemMem) +
                Modules[i]->szEff * sizeof(EffMem) +
                Modules[i]->szReg * sizeof(RegMem)) * NumPlayers();
            MDataSeg[i] = (char*)malloc(MDataSegSize[i]);
            memset(MDataSeg[i], 0, MDataSegSize[i]);
        }

    Turn = 198000L;

    pp = new Player(T1);
    p[0] = pp->myHandle;
    pp->LoadOptions(true);

    SetFlavors();
    if (reincarnate) {
        if (!pp->Reincarnate())
            return;
    } else if (!pp->Create(false))
        return;

    NewGameTail(mID, pp);
}

/* Everything NewGame does once Player::Create has returned (spec A1). It is
   a function of its own so the fixture builder can run it after the File
   source made the character; the old path calls it and nothing else changed. */
void Game::NewGameTail(rID mID, Player *pp) {
    int16 x, y, i;
    Map *mp;
    rID dID;

    /* The map below is made from wherever the random streams stand. A walk that
       records a character (INCURSION_RECORD_CHAR) writes that position beside
       its walk save: the tick of NextSeed, then the seed and draw count of the
       gameplay stream (tools/char_convert.sh). A build that is given the same
       three numbers in INCURSION_MAP_STREAM ("tick:seed:draws", kept by
       tools/build_fixture.sh) stands there before it makes the map, so it makes
       the walk's map. Unset, nothing changes. */
    {
        std::string walkSave = CreationWalkSavePath();
        if (walkSave.size() > 3) {
            unsigned long seed;
            unsigned long long draws;
            RngPosition(&seed, &draws);
            std::string sp = walkSave.substr(0, walkSave.size() - 3) + "stream";
            FILE *sf = fopen(sp.c_str(), "w");
            if (sf) {
                fprintf(sf, "%lu:%lu:%llu\n", NextSeedTick(), seed, draws);
                fclose(sf);
            }
        }
        /* fixture builder hook (inc-10v7f). */
        const char *ms = getenv("INCURSION_MAP_STREAM");
        if (ms && *ms) {
            unsigned long tick, seed;
            unsigned long long draws;
            char tail;
            if (sscanf(ms, "%lu:%lu:%llu%c", &tick, &seed, &draws, &tail) != 3)
                Error("INCURSION_MAP_STREAM=%s: not <tick>:<seed>:<draws>", ms);
            SetNextSeedTick(tick);
            RngRestore(seed, draws);
        }
    }

    if (mID) {
        mp = new Map;
        mp->Load(mID);
        x = 7;
        y = 7;
        m[0] = mp->myHandle;
        (new Portal(FIND("ancient passage")))->
            PlaceAt(oMap(m[0]), 20, 20);
        mp->RegisterPlayer(p[0]);
    } else {
        dID = FIND("The Goblin Caves");
        // dID = FIND("Monster Evaluation Arena");
        if (!dID)
            Error("Can't load the default dungeon!");
        mp = GetDungeonMap(dID, 1, pp);
        m[0] = mp->myHandle;
        oMap(m[0])->RegisterPlayer(p[0]);

        x = y = 0;
        if (mp->EnterX) {
            x = mp->EnterX;
            y = mp->EnterY;
        } else
            while (oMap(m[0])->At(x, y).Solid || TTER(mp->TerrainAt(x, y))->HasFlag(TF_WATER) ||
                TTER(mp->TerrainAt(x, y))->HasFlag(TF_FALL) || TTER(mp->TerrainAt(x, y))->HasFlag(TF_WARN) ||
                TREG(mp->RegionAt(x, y))->HasFlag(RF_VAULT)) {
                x = random(mp->SizeX());
                y = random(mp->SizeY());
            }
    }
    pp->PlaceAt(oMap(m[0]), x, y);
    pp->CalcValues();

    pp->InitCompanions();

    if (pp->getGod())
        pp->GodMessage(pp->getGod(), MSG_SALUTATION);

    pp->NoteArrival();

    for (i = 0; i != 30; i++)
        if (excessItems[i]) {
            oItem(excessItems[i])->PlaceAt(pp->m, pp->x, pp->y);
            excessItems[i] = 0;
        }

    {
        std::string walkSave = CreationWalkSavePath();
        if (!walkSave.empty() && !SaveRecordedWalk(*pp, walkSave.c_str()))
            Error("INCURSION_RECORD_CHAR: cannot write %s", walkSave.c_str());
        /* Beside the walk save: how far into the key script creation ran.
           tools/char_convert.sh replays the rest on the built character. */
        if (!walkSave.empty()) {
            std::string kp = walkSave.substr(0, walkSave.size() - 3) + "keypos";
            long pos = T1->KeyScriptPosition();
            FILE *kf = fopen(kp.c_str(), "w");
            if (kf) {
                if (pos >= 0)
                    fprintf(kf, "%ld\n", pos);
                else
                    fprintf(kf, "unsplittable: %s\n", pos == -2 ?
                        "creation ended inside a pass of a @while/@until/@cursorto" :
                        "the walk played no key script");
                fclose(kf);
            }
        }
    }
}

/* Say, once per session, that the game reached actual play.

     An unattended run has to be able to tell a session that played from one
   whose keystrokes were all eaten by character generation. The second kind
   exits cleanly, draws screens and measures NOTHING, and counting it as a pass
   is how 250 empty sessions became the evidence for a fix on 2026-08-14.

     tools/headless.sh used to answer that question by asking whether
   logs/mapaudit.log existed. That worked only while the audit could not be
   turned off. It can now, and a disabled audit writes no log, so every timing
   run -- the exact case the switch exists for -- reported itself as having
   played nothing. Same seed and script on 2026-08-15: audit on reached turn
   199900, audit off was called NO GAMEPLAY.

     So the marker lives here instead, beside the turn counter it describes,
   and no diagnostic switch can silence it. It is written from inside the turn
   loop rather than on entry to Play(), because reaching this function is not
   the same as completing a turn. */
static void NoteGameplayReached() {
    static bool noted = false;
    char path[1024], stamp[32];
    time_t now;
    FILE *f;

    if (noted)
        return;
    noted = true;

    snprintf(path, sizeof(path), "%slogs/session.log",
        (const char*)T1->IncursionDirectory);
    f = fopen(path, "a");
    if (!f)
        return;
    time(&now);
    strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", localtime(&now));
    fprintf(f, "=== entered a map %s  " FORK_NAME " release " FORK_RELEASE
               " (base %s)  built %s %s ===\n",
        stamp, VERSION_STRING, __DATE__, __TIME__);
    fclose(f);
}

/* inc-3nvr4: direct innate Detonate reproduction; no monster AI selection.
   One scene per process keeps the control observable when the NULL case crashes. */
static void DetonateProbe(Player *pl) {
    const char *scene = getenv("INCURSION_DETONATE_PROBE");
    if (!scene) return;
    char path[1024];
    snprintf(path, sizeof(path), "%slogs/detonate-probe.log",
        (const char*)T1->IncursionDirectory);
    FILE *log = fopen(path, "w");
    if (!log) return;
    setvbuf(log, NULL, _IONBF, 0);
    const bool control = !strcmp(scene, "control");
    const rID effect = FIND("Detonate"), monster = FIND("kobold"),
        item = FIND("dagger"), floor = FIND("floor");
    if ((!control && strcmp(scene, "null")) || !pl || !pl->m ||
        !effect || !monster || !item || !floor ||
        pl->m->SizeX() < 25 || pl->m->SizeY() < 25) {
        fprintf(log, "SETUP_FAIL resources/map/scene\n");
        fclose(log); return;
    }
    Map *mp = pl->m;
    const bool wasInPlay = theGame->PlayMode;
    theGame->PlayMode = true;
    Thing *obj; int index;
    for (;;) {
        Thing *remove = NULL;
        MapIterate(mp, obj, index)
            if (obj != pl) { remove = obj; break; }
        if (!remove) break;
        remove->Remove(true);
    }
    const rID region = mp->RegionAt(pl->x, pl->y);
    Rect rect(0, 0, mp->SizeX()-1, mp->SizeY()-1);
    for (int y = 5; y <= 22; ++y)
        for (int x = 5; x <= 22; ++x) {
            mp->RemoveTerraXY(x, y);
            mp->WriteAt(rect, x, y, floor, region, PRIO_MAX, true);
        }
    pl->PlaceAt(mp, 20, 20);
    Monster *caster = new Monster(monster), *victim = new Monster(monster);
    caster->CalcValues(); victim->CalcValues();
    caster->PlaceAt(mp, 10, 10, true);
    victim->PlaceAt(mp, 13, 10, true);
    caster->mHP = caster->cHP = victim->mHP = victim->cHP = 10000;
    caster->mMana = 10000; caster->uMana = caster->hMana = 0;
    caster->cFP = 100;
    Item *plain = control ? Item::Create(item) : NULL;
    if (plain) victim->GainItem(plain, true);
    Item *first = victim->FirstInv();
    const bool inventoryOK = control ?
        (plain && first == plain && !plain->isMagic() &&
         plain->Owner() == victim && !victim->NextInv()) : !first;
    extern int8 LOFGetForcedSaveThrowRoll();
    const int fort = caster->GetAttr(A_SAV_FORT);
    const bool ready = inventoryOK && fort < 8 &&
        !victim->isMType(MA_UNDEAD) && !victim->isMType(MA_CONSTRUCT) &&
        LOFGetForcedSaveThrowRoll() == 1 &&
        caster->m == mp && victim->m == mp &&
        caster->x == 10 && caster->y == 10 &&
        victim->x == 13 && victim->y == 10 && pl->x == 20 && pl->y == 20;
    hObj itemHandle = plain ? plain->myHandle : 0;
    fprintf(log, "READY scene=%s ready=%d items=%d fort=%d fatigue=%d save_roll=%d\n",
        scene, (int)ready, first ? 1 : 0, fort, caster->cFP,
        (int)LOFGetForcedSaveThrowRoll());
    if (ready) {
        /* Monster::ChooseAction: innate Source==(Item*)1, Q_TAR, it==NULL. */
        EvReturn result = ThrowEff(EV_INVOKE, effect, caster, victim, NULL);
        Item *after = itemHandle ? oItem(itemHandle) : NULL;
        const bool gone = itemHandle && (!after || (after->Flags & F_DELETE));
        fprintf(log, "RESULT scene=%s returned=1 result=%d fatigue=%d item_gone=%d\n",
            scene, (int)result, caster->cFP, (int)gone);
    }
    caster->Remove(true); victim->Remove(true);
    theGame->PlayMode = wasInPlay;
    fclose(log);
}

void Game::Play() {
    Thing *t; int16 i,j;
    uint32 relative_turn;
    Map    *mp = oMap(m[0]);
    Player *pp = oPlayer(p[0]);
    ASSERT(mp && pp)

    DetonateProbe(pp);

    /* inc-qpiyc: off unless INCURSION_NECR_HEAL_PROBE is set; see
       src/NecrHealProbe.cpp and tools/check_necr_heals_undead.sh. */
    extern void NecrHealProbe(Player *pl);
    NecrHealProbe(pp);

    /* inc-procw: off unless INCURSION_MONSTER_DISARM_PROBE is set; see
       src/MonsterDisarmProbe.cpp and tools/check_monster_disarm.sh. */
    extern void MonsterDisarmProbe(Player *pl);
    MonsterDisarmProbe(pp);

    /* inc-s1m5: opt-in reproduction only; see tools/check_belt_potion_stack.sh. */
    extern void BeltPotionProbe(Player *pl);
    BeltPotionProbe(pp);

    // inc-yj4cz: opt-in summoned inventory reproductions.
    extern void SummonInvProbe(Player *pl);
    SummonInvProbe(pp);

    /* Off unless INCURSION_QUIET_PROBE is set, and run here because it needs a
       registry with objects in it. See Registry::QuietProbe and
       tools/check_quiet_lookup.sh. inc-upw.39. */
    theRegistry->QuietProbe();

    /* inc-h22n: off unless INCURSION_DOORPICK_PROBE is set; needs a live
       player and map. See DoorPickProbe (src/DoorPickProbe.cpp) and
       tools/check_door_pick_kick.sh. */
    extern void DoorPickProbe(Player *pl);
    DoorPickProbe(pp);

    /* inc-m2c6: off unless INCURSION_MAPREAD_PROBE is set. See
       src/MapReadProbe.cpp and tools/check_script_map_read.sh. */
    extern void MapReadProbe(Player *pl);
    MapReadProbe(pp);

    /* inc-qaav4: off unless INCURSION_MONWIELD_PROBE is set; needs a live
       player and map. See MonWieldProbe (src/MonWieldProbe.cpp) and
       tools/check_monwield_drain.sh. */
    extern void MonWieldProbe(Player *pl);
    MonWieldProbe(pp);

    /* Off unless INCURSION_XPDRAIN_PROBE is set, and run here because it
       needs a live player. See Character::XPDrainProbe and
       tools/check_xp_drain.sh. inc-3gli. */
    pp->XPDrainProbe();

    /* Off unless INCURSION_LOF_PROBE is set, and run here for the same
       reason as the others above -- it needs a live player and a live map.
       A free function (src/Fight.cpp), not a Creature method: this phase's
       brief forbids touching inc/Creature.h, which phase 1 (TouchDef)
       already has uncommitted changes in. See LineOfFireProbe and
       tools/check_line_of_fire.sh. inc-30ps phase 2. */
    extern void LineOfFireProbe(Player *shooter);
    LineOfFireProbe(pp);

    /* Off unless INCURSION_RANGED_ILLUSION_PROBE is set. inc-6w5x. */
    extern void RangedIllusionProbe(Player *shooter);
    RangedIllusionProbe(pp);

    /* Off unless INCURSION_TRUE_ILLUSION_PROBE is set. inc-yam9. */
    extern void TrueIllusionProbe(Player *pl);
    TrueIllusionProbe(pp);

    /* Off unless INCURSION_DAMAGE_CLASS_PROBE is set. inc-kx693. See
       src/DamageClassProbe.cpp and tools/check_damage_class.sh. */
    extern void DamageClassProbe(Player *pl);
    DamageClassProbe(pp);

    /* Off unless INCURSION_QUALITY_CLASS_PROBE is set. inc-rddai. See
       src/QualityClassProbe.cpp and tools/check_quality_class.sh. */
    extern void QualityClassProbe(Player *pl);
    QualityClassProbe(pp);

    /* Off unless INCURSION_CONCENT_MONSTER_PROBE is set. inc-59lq. */
    extern void ConcentMonsterProbe(Player *pl);
    ConcentMonsterProbe(pp);

    /* Off unless INCURSION_SAVECHANCE_PROBE is set, and run here because it
       needs a live player. See SaveChanceProbe (src/Fight.cpp) and
       tools/check_save_chance.sh. inc-o6xj. */
    extern void SaveChanceProbe(Player *pl);
    SaveChanceProbe(pp);

    /* Off unless INCURSION_LOF_SPELL_PROBE is set, needs the same live
       player and map. See LOFSpellProbe (src/Magic.cpp) and
       tools/check_line_of_fire_spell.sh. inc-30ps phase 3. */
    extern void LOFSpellProbe(Player *shooter);
    LOFSpellProbe(pp);

    /* Off unless INCURSION_MUSIC_CHOIR_PROBE is set, needs the same live
       player and map. See MusicChoirProbe (src/Magic.cpp) and
       tools/check_music_choir.sh. */
    extern void MusicChoirProbe(Player *caster);
    MusicChoirProbe(pp);

    /* inc-ctee: off unless INCURSION_MUSIC_AREA_PROBE is set. See
       MusicAreaProbe (src/MusicAreaProbe.cpp). */
    extern void MusicAreaProbe(Player *pl);
    MusicAreaProbe(pp);

    /* inc-t05z9: off unless INCURSION_BONUS_ORDER_PROBE is set. See
       BonusOrderProbe (src/BonusOrderProbe.cpp). */
    extern void BonusOrderProbe(Player *pl);
    BonusOrderProbe(pp);

    /* inc-q33r: off unless INCURSION_STUN_DUR_PROBE is set. See
       StunDurProbe (src/StunDurProbe.cpp). */
    extern void StunDurProbe(Player *pl);
    StunDurProbe(pp);

    /* inc-nm59: off unless INCURSION_OWNER_DAMAGE_PROBE is set. See
       OwnerDamageProbe (src/OwnerDamageProbe.cpp). */
    extern void OwnerDamageProbe(Player *pl);
    OwnerDamageProbe(pp);

    /* inc-dwfc: off unless INCURSION_WROUGHT_HARDNESS_PROBE is set. See
       WroughtHardnessProbe (src/WroughtHardnessProbe.cpp). */
    extern void WroughtHardnessProbe(Player *pl);
    WroughtHardnessProbe(pp);

    /* inc-b2wd: off unless INCURSION_SOAK_TORCH_PROBE is set. See
       SoakTorchProbe (src/SoakTorchProbe.cpp). */
    extern void SoakTorchProbe(Player *pl);
    SoakTorchProbe(pp);

    /* inc-y2fkq: off unless INCURSION_INV_CURSOR_PROBE is set. See
       InvCursorProbe (src/InvCursorProbe.cpp). */
    extern void InvCursorProbe(Player *pl);
    InvCursorProbe(pp);

    /* inc-pt7h: off unless INCURSION_STONING_DUR_PROBE is set. See
       StoningDurProbe (src/StoningDurProbe.cpp). */
    extern void StoningDurProbe(Player *pl);
    StoningDurProbe(pp);

    /* inc-4hk3: off unless INCURSION_FEAR_DUR_PROBE is set. See
       FearDurProbe (src/FearDurProbe.cpp). */
    extern void FearDurProbe(Player *pl);
    FearDurProbe(pp);

    /* inc-nt3z: off unless INCURSION_DURATION_PROBE is set. See
       DurationProbe (src/DurationProbe.cpp) and
       tools/check_spell_durations.sh. */
    extern void DurationProbe(Player *pl);
    DurationProbe(pp);
    extern void BlasTierProbe(Player *pl);
    BlasTierProbe(pp);

    /* inc-7xcu: off unless INCURSION_BANE_PROBE is set; needs a live map. */
    extern void BaneRadiusProbe(Player *caster);
    BaneRadiusProbe(pp);

    /* inc-lmw4: off unless INCURSION_AREA_PROBE is set; needs a live map.
       See AreaRadiusProbe (src/AreaRadiusProbe.cpp). */
    extern void AreaRadiusProbe(Player *pl);
    AreaRadiusProbe(pp);
    /* inc-az4d2: off unless INCURSION_BALL_PROBE is set. See
       BallShapeProbe (src/BallShapeProbe.cpp). */
    extern void BallShapeProbe(Player *pl);
    BallShapeProbe(pp);
    /* inc-epzc0: off unless INCURSION_CONE_PROBE is set. See
       ConeShapeProbe (src/ConeShapeProbe.cpp). */
    extern void ConeShapeProbe(Player *pl);
    ConeShapeProbe(pp);
    /* inc-jw0hw: off unless INCURSION_EFFECT_LIGHT_PROBE is set. See
       EffectLightProbe (src/EffectLightProbe.cpp). */
    extern void EffectLightProbe(Player *pl);
    EffectLightProbe(pp);
    /* inc-as123: off unless INCURSION_WEAPON_LIGHT_PROBE is set. See
       WeaponLightProbe (src/WeaponLightProbe.cpp). */
    extern void WeaponLightProbe(Player *pl);
    WeaponLightProbe(pp);
    /* inc-0hdyu: off unless INCURSION_CONE_LIGHT_PROBE is set. See
       ConeLightProbe (src/ConeLightProbe.cpp). */
    extern void ConeLightProbe(Player *pl);
    ConeLightProbe(pp);
    /* inc-jw0hw: off unless INCURSION_EFFECT_REEL is set. See
       EffectReelProbe (src/EffectReelProbe.cpp). */
    extern void EffectReelProbe(Player *pl);
    EffectReelProbe(pp);
    /* inc-9r189: off unless INCURSION_UNSEEN_GLYPH_PROBE is set. See
       UnseenGlyphProbe (src/UnseenGlyphProbe.cpp). */
    extern void UnseenGlyphProbe(Player *pl);
    UnseenGlyphProbe(pp);
    /* inc-s87gl: off unless INCURSION_SQUARE_BOLT_PROBE is set. See
       SquareBoltProbe (src/SquareBoltProbe.cpp). */
    extern void SquareBoltProbe(Player *pl);
    SquareBoltProbe(pp);
    extern void TerraformEdgeProbe(Player *pl);
    TerraformEdgeProbe(pp);
    extern void TrapAttackProbe(Player *pl);
    TrapAttackProbe(pp);
    extern void CompanionTrapProbe(Player *pl);
    CompanionTrapProbe(pp);
    /* inc-06ndv: off unless INCURSION_CHASM_SWAP_PROBE is set; see
       tools/check_chasm_swap.sh. */
    extern void ChasmSwapProbe(Player *pl);
    ChasmSwapProbe(pp);

    /* inc-tmys: off unless INCURSION_MONINIT_PROBE is set; needs a live map.
       See MonsterInitProbe (src/MonsterInitProbe.cpp) and
       tools/check_monster_init_hp.sh. */
    extern void MonsterInitProbe(Player *pl);
    MonsterInitProbe(pp);

    /* inc-ceujm: off unless INCURSION_SHAPEHP_PROBE is set; needs a live map.
       See src/ShapeshiftHpProbe.cpp and tools/check_shapeshift_hp.sh. */
    extern void ShapeshiftHpProbe(Player *pl);
    ShapeshiftHpProbe(pp);

    /* inc-4trf: off unless INCURSION_MONSTER_FEAT_PROBE is set; needs a live
       map. See MonsterFeatProbe (src/MonsterFeatProbe.cpp) and
       tools/check_monster_feats_live.sh. */
    extern void MonsterFeatProbe(Player *pl);
    MonsterFeatProbe(pp);

    /* inc-n0ie: opt-in template alignment reproduction. */
    extern void TemplateAlignmentProbe(Player *pl);
    TemplateAlignmentProbe(pp);

    /* inc-946vn: opt-in KillXP loop scene; see src/KillXPProbe.cpp and
       tools/check_killxp_loop.sh. */
    extern void KillXPLoopProbe(Player *pl);
    KillXPLoopProbe(pp);

    /* inc-5lval: opt-in Remove/EV_FIELDOFF scenes; see src/RemoveProbe.cpp. */
    extern void RemoveFieldScenes(Player *pl);
    RemoveFieldScenes(pp);

    /* inc-pp9w: opt-in template chooser/builder pair oracle. */
    extern void TemplatePairProbe(Player *pl);
    TemplatePairProbe(pp);

    /* inc-u1xj: opt-in undead-mount oracle; see UndeadMountProbe. */
    extern void UndeadMountProbe(Player *pl);
    UndeadMountProbe(pp);

    /* inc-2mea: opt-in mount-size reproduction. */
    extern void MountSizeProbe(Player *pl);
    MountSizeProbe(pp);

    /* inc-30ur: opt-in WQ_SLEEP oracle; see SleepQualityProbe. */
    extern void SleepQualityProbe(Player *pl);
    SleepQualityProbe(pp);

    /* inc-6qmk: opt-in exact-monster depth oracle; see ExactMonProbe. */
    extern void ExactMonProbe(Player *pl);
    ExactMonProbe(pp);

    /* inc-e46n: opt-in Seneschal follower-ladder oracle. */
    extern void SeneschalProbe(Player *pl);
    SeneschalProbe(pp);

    /* inc-fdi2: opt-in live Blasphemy fatigue and area-hit oracle. */
    extern void BlasphemyProbe(Player *caster);
    BlasphemyProbe(pp);

    /* inc-rk030: opt-in eating-restores-fatigue oracle; see EatFatigueProbe. */
    extern void EatFatigueProbe(Player *pl);
    EatFatigueProbe(pp);

    /* inc-93mxz: opt-in fatigue-band recalculation oracle; see FatigueFloorProbe. */
    extern void FatigueFloorProbe(Player *pl);
    FatigueFloorProbe(pp);

    /* inc-jahch: opt-in interrupted-rest, waiting and AutoRest fatigue oracle. */
    extern void FatigueRestProbe(Player *pl);
    FatigueRestProbe(pp);

    /* inc-n3eni: opt-in WAS_FRIENDLY-once oracle; see WasFriendlyProbe. */
    extern void WasFriendlyProbe(Player *pl);
    WasFriendlyProbe(pp);
    /* inc-h5v6o: opt-in mount field-event oracle; see MountFieldProbe. */
    extern void MountFieldProbe(Player *pl);
    MountFieldProbe(pp);
    /* inc-8vxk6: opt-in dead-spell-target oracle; see FieldDeadTargetProbe. */
    extern void FieldDeadTargetProbe(Player *pl);
    FieldDeadTargetProbe(pp);

    /* inc-g1q1: opt-in live bolt count and fear-save oracle. */
    extern void GloryProbe(Player *caster);
    GloryProbe(pp);

    /* inc-p0h1: off unless INCURSION_BESTOW_PROBE is set; needs a live player
       and map. See BestowProbe (src/Magic.cpp) and tools/check_bestow_curse.sh. */
    extern void BestowProbe(Player *caster);
    BestowProbe(pp);

    /* Off unless INCURSION_IBLESSING_PROBE is set, and run here because it
       needs a live player and map. See Character::IBlessingProbe
       (src/Prayer.cpp) and tools/check_bow_blessing.sh. inc-rnp9. */
    pp->IBlessingProbe();

    /* Off unless INCURSION_WEAPONTYPE_PROBE is set; needs a live player. See
       WeaponTypeProbe (src/WeaponTypeProbe.cpp) and
       tools/check_weapon_types.sh. inc-f38k. */
    extern void WeaponTypeProbe(Player *p);
    WeaponTypeProbe(pp);

    /* inc-0t9ol: off unless INCURSION_ZEN_DEFENSE_PROBE is set. See
       ZenDefenseProbe (src/ZenDefenseProbe.cpp), tools/check_zen_defense.sh. */
    extern void ZenDefenseProbe(Player *p);
    ZenDefenseProbe(pp);

    /* inc-nel5: off unless INCURSION_SHOP_MARKUP_PROBE is set. See
       ShopMarkupProbe (src/ShopMarkupProbe.cpp), tools/check_shop_markup.sh. */
    extern void ShopMarkupProbe(Player *p);
    ShopMarkupProbe(pp);

    /* inc-icp3: opt-in Roark necessities stock reproduction. */
    extern void RoarkStockProbe(Player *p);
    RoarkStockProbe(pp);

    /* inc-1qyv: opt-in True Blows reproduction. */
    extern void TrueBlowsProbe(Player *p);
    TrueBlowsProbe(pp);

    /* inc-2rws: opt-in Water Walking potion reproduction. */
    extern void WaterWalkingProbe(Player *p);
    WaterWalkingProbe(pp);

    /* inc-gzkn: opt-in elemental resistance potion reproduction. */
    extern void ElementalResistanceProbe(Player *p);
    ElementalResistanceProbe(pp);

    /* Off unless INCURSION_CLOAK_DMG_PROBE is set. inc-7s7n. */
    extern void CloakDamageProbe(Player *p);
    CloakDamageProbe(pp);

    /* inc-3hklb: off unless INCURSION_FIRE_ITEMS_PROBE is set. See
       FireItemsProbe (src/FireItemsProbe.cpp), tools/check_fire_items.sh. */
    extern void FireItemsProbe(Player *p);
    FireItemsProbe(pp);

    /* inc-khgjs: off unless INCURSION_STUCK_PUSH_PROBE is set. See
       StuckPushProbe (src/StuckPushProbe.cpp), tools/check_stuck_push.sh. */
    extern void StuckPushProbe(Player *p);
    StuckPushProbe(pp);

    /* inc-w6t0: opt-in Stone to Flesh reproduction. */
    extern void StoneToFleshProbe(Player *p);
    StoneToFleshProbe(pp);

    /* inc-8rrt: opt-in proof the random potion generator makes Stone to Flesh. */
    extern void StoneToFleshLootProbe(Player *p);
    StoneToFleshLootProbe(pp);

    /* inc-qt2c: opt-in generated quality/plus invariant. */
    extern void QualityPlusProbe(Player *p);
    QualityPlusProbe(pp);

    /* inc-3lsp: off unless INCURSION_ACT_OVERFLOW_PROBE is set. See
       ActOverflowProbe (src/ActOverflowProbe.cpp) and
       tools/check_act_overflow.sh. */
    extern void ActOverflowProbe(Player *pl);
    ActOverflowProbe(pp);

    /* inc-a9m3: off unless INCURSION_DOOR_BOLT_PROBE is set. See
       DoorBoltProbe (src/DoorBoltProbe.cpp) and tools/check_door_bolt.sh. */
    extern void DoorBoltProbe(Player *pl);
    DoorBoltProbe(pp);

    /* inc-o37m: off unless INCURSION_GROW_NOROOM_PROBE is set. See
       GrowNoRoomProbe (src/GrowNoRoomProbe.cpp) and tools/check_grow_noroom.sh. */
    extern void GrowNoRoomProbe(Player *pl);
    GrowNoRoomProbe(pp);

    /* Off unless INCURSION_TRUESIGHT_PROBE is set, and run here because it
       needs a live player and a live map. See Creature::TrueSightProbe and
       tools/check_true_sight.sh. inc-5bl3. */
    pp->TrueSightProbe();

    /* inc-u3dp: off unless INCURSION_HIDE_PROBE is set. See HideProbe
       (src/HideProbe.cpp) and tools/check_hide_no_spot_roll.sh. */
    extern void HideProbe(Player *pl);
    HideProbe(pp);

    /* inc-j5yo phase 1: off unless INCURSION_MULTISELECT_PROBE is set. See
       MultiSelectProbe (src/MultiSelectProbe.cpp) and
       tools/keys/multiselect-probe.keys. */
    extern void MultiSelectProbe();
    MultiSelectProbe();

    /* inc-u3dp phase 1, part 3: off unless INCURSION_HIDE_MOD_PROBE is set.
       See HideModProbe (src/HideModProbe.cpp) and
       tools/check_hide_modifiers.sh. */
    extern void HideModProbe(Player *pl);
    HideModProbe(pp);

    /* inc-u3dp phase 2a-1: off unless INCURSION_HIDE_ROLL_PROBE is set. See
       HideRollProbe (src/HideRollProbe.cpp) and tools/check_hide_roll.sh. */
    extern void HideRollProbe(Player *pl);
    HideRollProbe(pp);

    /* inc-u3dp: command-event action checks; env-gated in the probe. */
    extern void HideTriggerProbe(Player *pl);
    HideTriggerProbe(pp);

    /* inc-yp23: hide-strike scene, env-gated. */
    extern void HideStrikeProbe(Player *pl);
    HideStrikeProbe(pp);

    /* inc-yp23: loaded-scene pair scan probe, env-gated at entry. */
    extern void HidePairsProbe(Player *pl);
    HidePairsProbe(pp);

    /* inc-f99j: opt-in AutoLoot multi-pack reproduction; see tools/check_autoloot_packs.sh. */
    extern void AutoLootPacksProbe(Player *pl);
    AutoLootPacksProbe(pp);

    /* inc-ibzyp: off unless INCURSION_MULTISELECT_COLOR_PROBE is set. See
       src/MultiSelectColorProbe.cpp and tools/check_multiselect_colors.sh. */
    extern void MultiSelectColorProbe(Player *pl);
    MultiSelectColorProbe(pp);

    /* inc-4reo: opt-in AutoPickupFloor multi-pack reproduction. */
    extern void AutoPickupPacksProbe(Player *pl);
    AutoPickupPacksProbe(pp);

    /* inc-8fl6: off unless INCURSION_WROUGHT_METAL_PROBE=1. */
    extern void WroughtMetalProbe(Player *pl);
    WroughtMetalProbe(pp);

    /* inc-u3dp phase 5: searching finds hidden creatures. Off unless
       INCURSION_HIDE_SEARCH_PROBE is set. See HideSearchProbe
       (src/HideSearchProbe.cpp) and tools/check_hide_search.sh. */
    extern void HideSearchProbe(Player *pl);
    HideSearchProbe(pp);

    /* inc-6lwjk: a watcher's spot-result notes stay bounded. Off unless
       INCURSION_HIDE_NOTE_PROBE is set. See src/HideNoteProbe.cpp and
       tools/check_hide_note_cap.sh. */
    extern void HideNoteProbe(Player *pl);
    HideNoteProbe(pp);

    /* inc-9622: opt-in lost-enemy/heard-noise reproduction. */
    extern void LostEnemyProbe(Player *pl);
    LostEnemyProbe(pp);

    /* inc-u3dp phase 4: distraction/roar/step writers through real events.
       Off unless INCURSION_HIDE_DIST_PROBE is set. See HideDistProbe
       (src/HideDistProbe.cpp) and tools/check_hide_distraction.sh. */
    extern void HideDistProbe(Player *pl);
    HideDistProbe(pp);

    /* inc-40l9: off unless INCURSION_MULTIPLY_STAGE is set. Places a gremlin
       beside the player and water beside the gremlin so the game's EV_TURN
       trigger calls Creature::Multiply, letting tools/check_multiply_noroom.sh
       reach the INCURSION_MULTIPLY_NOROOM refusal whatever the seed. See
       MultiplyNoroomProbe (src/MultiplyNoroomProbe.cpp). */
    extern void MultiplyNoroomProbe(Player *pl);
    MultiplyNoroomProbe(pp);

    /* Off unless INCURSION_MANA_FLOOR_PROBE is set, and run here because it
       needs a live loaded player. See Character::ManaFloorProbe and
       tools/check_mana_regen_floor.sh. inc-41kg. */
    pp->ManaFloorProbe();

    /* Off unless INCURSION_NATHEAL_PROBE is set; needs a live loaded player.
       See Character::NatHealProbe and tools/check_natural_healing.sh. inc-wrfz. */
    pp->NatHealProbe();

    /* Off unless INCURSION_HUNGER_PROBE is set, and run here because it needs
       a live loaded player. See Character::HungerProbe and
       tools/check_hunger_clock.sh. inc-i9q.2. */
    pp->HungerProbe();

    /* Off unless INCURSION_REVERIE_PROBE is set. inc-mknk; see
       ReverieRestProbe (src/Player.cpp) and tools/check_reverie_rest.sh. */
    pp->ReverieRestProbe();

    /* Off unless INCURSION_STUDY_PROBE is set, and run here because it needs
       a live loaded caster. See Character::StudySlotsProbe and
       tools/check_study_slots.sh. inc-ngku. */
    pp->StudySlotsProbe();

    /* Off unless INCURSION_LEVELUP_PROBE is set. The no-study control for
       inc-ngku: an ordinary caster level-up must still grant the chart's
       slots. See Character::LevelUpSlotsProbe. */
    pp->LevelUpSlotsProbe();
    /* Off unless INCURSION_ALIGN_PROBE is set, and run here because it needs
       a live player. See Character::AlignLawChaosProbe and
       tools/check_align_lawchaos.sh. inc-r6ae. */
    pp->AlignLawChaosProbe();

    doSave = false;
    doLoad = true;
    doAutoSave = false;

    bool seedTickDone = false;   /* the seed-tick code below runs once per game, not on each resurrection */
Resurrected:
    PlayMode = true;
    //T1->RecreateViewList();

    MapIterate(mp,t,i)
        if (t->isCreature())
            ((Creature*)t)->CalcValues();

    pp->MyTerm->SetMode(MO_PLAY);
    pp->Timeout = 0;
    pp->MyTerm->RefreshMap();

    /* inc-o4y1 reproduction only: print ONE message whose format the __XPrint
       net rejects, so Player::__IPrint stores through the read-only literal
       __XPrint returns on that path. Fires once, here where the player is on
       a map with a terminal. Do not fix __IPrint here. */
    if (getenv("INCURSION_XPRINT_REJECT_PROBE")) {
        static bool xprint_reject_probe_done = false;
        if (!xprint_reject_probe_done) {
            xprint_reject_probe_done = true;
            pp->IPrint("<Obj> xprint reject probe.", (Thing*)3);
        }
    }

    /* The gameplay stream is seeded from the tick of NextSeed, and a loaded
       game has made fewer ticks than a walked one. A walk that records a
       character (INCURSION_RECORD_CHAR) writes the tick it is at, and a run
       that loads the built character sets it back with INCURSION_SEED_TICK, so
       both play their first turn on one stream (tools/char_convert.sh). */
    if (!seedTickDone) {
        seedTickDone = true;
        std::string walkSave = CreationWalkSavePath();
        const char *tickEnv = getenv("INCURSION_SEED_TICK");
        if (tickEnv && *tickEnv)
            SetNextSeedTick(strtoul(tickEnv, NULL, 10));
        else if (walkSave.size() > 3) {
            std::string tp = walkSave.substr(0, walkSave.size() - 3) + "tick";
            FILE *tf = fopen(tp.c_str(), "w");
            if (tf) {
                fprintf(tf, "%lu\n", NextSeedTick());
                fclose(tf);
            }
        }
    }
    srand(NextSeed());

    /* NOTE(rmtew): This is the main game loop.  Once we're in here, we have to
                    pretty much die or save and exit the game, to exit the
                    loop.*/
    do {
        /* If the player changed maps, we follow him around rather than
        * continuing to run through turns for a map that has only monsters
        * on it. We can cache the old map to disk at this point, if needed.
        * The map the player is going to visit should already have been
        * loaded by whatever moved the player.
        */
        PurgeStrings();
        { extern void StoneToFleshPoll(Player *p); StoneToFleshPoll(pp); } /* inc-w6t0 */
        if (pp->m != mp) {
            /* GameRegistry->UnloadGroup(m[0]); */
            m[0] = pp->m->myHandle;
            mp   = pp->m;
        }
        TheMainMap = mp;

        pp->MyTerm->AdjustMap(pp->x,pp->y);

        if (doAutoSave) {
            doAutoSave = false;
            pp->IPrint("Autosave... ");
            pp->MyTerm->Update();
            if (!SaveGame(*pp))
                pp->IPrint("failed.");
            else
                pp->IPrint("done.");
        }

        pp->MyTerm->ShowTime();
        if (pp->HasStati(PARALYSIS))
            pp->MyTerm->Update();

        if ((pp->Flags & F_DELETE) || doSave)
            break;

        MapIterate(mp,t,i) {
            if (Timestopper || doSave)
                break;

            if (doLoad && !t->isPlayer())
                continue;

            doLoad = false;

            Silence = 0;
            if (!t->m || t->x == -1)
                continue;
            ASSERT(theGame->inPerceive == 0);
            ASSERT(theGame->inCalcVal == 0);

            /* inc-yp23: every creature on the level acts each turn, at any distance. */
            if (!(t->Flags & F_DELETE)) {
                if (t->Timeout < 0)
                    continue;
NowDoTheMount:
                if (t->Timeout) {
                    t->Timeout--;
                    /*
                    t->IPrint(Format("%s->Timeout = %d.",(const char*)t->Name() ,
                    t->Timeout));
                    */
                } else if (t->isCreature()) {
                    t->RemoveStati(TELEPORTED);
                    if (((Creature*)t)->AttrDeath) {
                        ((Creature*)t)->DoAttrDeath();
                        goto FauxContinue;
                    }

                    if ((t->HasStati(PARALYSIS) && !t->isPlayer()) || t->HasStati(SLEEPING))
                        goto FauxContinue;

                    if (t->HasStati(ACTING)) {
                        /* inc-u3dp 2b: the extended-action path skips
                           ChooseAction, so run the hide per-action hook here. */
                        HideTurnStart((Creature*)t);
                        ((Creature*)t)->ExtendedAction();
                    }
                    else if (t->isMonster() && pp->Opt(OPT_FREEZE_MON))
                        t->Timeout += 30; 
                    else do {
                        ASSERT(t->__Stati.Nested == 0);
#ifdef DIVERGE_PROBE
                        { extern unsigned long long RNGCalls;
                          fprintf(stderr, "PROBE act turn=%ld thing=%lu type=%d rng=%llu\n",
                                  (long)Turn, (unsigned long)t->myHandle,
                                  (int)t->Type, RNGCalls); fflush(stderr); }
#endif
                        ((Creature*)t)->ChooseAction();
                        ASSERT(t->__Stati.Nested == 0);
                    } while (t->Type == T_PLAYER && !t->Timeout && !t->HasStati(ACTING));
                }
FauxContinue:
                if (t->HasStati(MOUNTED)) {
                    t = t->GetStatiObj(MOUNTED);
                    goto NowDoTheMount;
                }
            }
        }

        if (Timestopper) {
            relative_turn = 0;

            while(oCreature(Timestopper)->HasStati(TIMESTOP)) {
                Silence = 0;
                oCreature(Timestopper)->ChooseAction();
                relative_turn += oCreature(Timestopper)->Timeout;

                while (relative_turn > 10) {
                    relative_turn -= 10;
                    Throw(EV_TURN, oCreature(Timestopper));
                }
            }
            Timestopper = 0;
        }

        /* We needed to update this to prevent crashes when accounting for
        recursive object destruction -- i.e., destroying a monster also
        destroys everything that it has summoned (in RemoveStati). Hence
        the copying of the DestroyQueue into a new array and such -- the
        original DestroyQueue might be refilled at the same time as the
        cDestroyQueue is emptied. */
        bool skip_delete = Opt(OPT_NO_FREE) != 0;
        while(DestroyCount && !skip_delete) {
            memcpy(cDestroyQueue,DestroyQueue,sizeof(Thing*)*min(20048,DestroyCount+1));
            cDestroyCount = DestroyCount;
            DestroyCount = 0;            
            while (cDestroyCount) {
                cDestroyCount--;
                j = -1;
                if (!cDestroyQueue[cDestroyCount])
                    continue;

                MapIterate(mp,t,i) {
                    if (t == cDestroyQueue[cDestroyCount])
                        j = i;
                    ASSERT(cDestroyQueue[cDestroyCount])
                    t->NotifyGone(cDestroyQueue[cDestroyCount]->myHandle);
                    ASSERT(cDestroyQueue[cDestroyCount])
                }

                mp->NotifyGone(cDestroyQueue[cDestroyCount]->myHandle);
                if (j!=-1)
                    mp->Things.Remove(j);
                T1->NotifyGone(cDestroyQueue[cDestroyCount]->myHandle);
                delete cDestroyQueue[cDestroyCount];
                cDestroyQueue[cDestroyCount] = NULL;

#if 0
                /* Wes, I think you fixed the same bug I did? */

restartDestroyCount: 
                DestroyCount--; j = -1;
                if (!DestroyQueue[DestroyCount])
                    continue;
                MapIterate(mp,t,i) {
                    if (t == DestroyQueue[DestroyCount])
                        j = i;
                    ASSERT(DestroyQueue[DestroyCount]);
                    t->NotifyGone(DestroyQueue[DestroyCount]->myHandle);
                    if (!DestroyQueue[DestroyCount])
                        goto restartDestroyCount; 
#endif
            }
        }

        if (!(Turn%60)) { // refill AoO's; Terrain SPFX
            mp->UpdateFields();
            mp->UpdateTerra();
            for(i=0;mp->Things[i];i++)
                Throw(EV_TURN, oThing(mp->Things[i]));
        }

        /* Sweep the map for state that disagrees with itself. Off unless
           INCURSION_MAP_AUDIT is set. Every ten turns rather than every turn:
           the sweep walks every square and every live handle, and a drift this
           slow does not need finer resolution to be caught. */
        if (MapAuditEnabled() && !(Turn % 10))
            AuditMap(mp, "end of turn");

        /* Unconditional, and deliberately not beside the audit's switch: this
           is what tells an unattended run that the session played at all. */
        NoteGameplayReached();

        /* inc-vhkei: once per player turn, log the RouteUnseenProbe creature's
           square and distance and re-clear its room's memory. Off unless
           INCURSION_ROUTE_UNSEEN is set. */
        { extern void RouteUnseenPerTurn(Player *); RouteUnseenPerTurn(pp); }

        /* inc-nx0z: off unless INCURSION_GRAVESTONE_PROBE is set; fires once,
           after the first completed turn. See GravestoneProbe
           (src/GravestoneProbe.cpp) and tools/check_gravestone.sh. */
        extern void GravestoneProbe(Player *pl);
        GravestoneProbe(pp);

        Turn++;
    } while(1);

    PlayMode = false;
    Silence = 0;
    pp->UpdateOptions(true);
    pp->Timeout = 0;

    if (doSave) {
        pp->IPrint("Saving game... ");
        pp->MyTerm->Update();
        if (!SaveGame(*pp)) {
            T1->Clear();
            return;
        }
        pp->IPrint("done.");

        pp->MyTerm->SetWin(WIN_INPUT);
        pp->MyTerm->Color(WHITE);
        if (theGame->getQuitFlag()) {
            T1->ShutDown();
            exit(0);
        }

        pp->MyTerm->CursorOn();
        pp->MyTerm->Write(0,0,"Press [ENTER] to continue... ");
        while(pp->MyTerm->GetCharRaw() != KY_ENTER)
            pp->MyTerm->SetWin(WIN_SCREEN);
        pp->MyTerm->Clear();
        return;
    } else {
        if (pp->VictoryFlag) {
            pp->IPrint("<14>You have won...<7>");
        } else
            pp->IPrint("You die...");
        pp->MyTerm->SetWin(WIN_INPUT);
        pp->MyTerm->Color(WHITE);

        pp->MyTerm->Write("Press [ENTER] to continue... ");
        pp->MyTerm->CursorOn();
        while(pp->MyTerm->GetCharRaw() != KY_ENTER)
            ;
        pp->MyTerm->CursorOff();
        if (!(pp->VictoryFlag || pp->QuitFlag)) {
            int16 res = NOTHING;
            if (pp->getGod())
                res = ThrowEff(EV_GOD_RAISE,pp->getGod(),pp);
            for(i=0;res == NOTHING && i != nGods;i++)
                if (GodIDList[i] != pp->getGod())
                    res = ThrowEff(EV_GOD_RAISE,GodIDList[i],pp);
        }
        if (!(pp->Flags & F_DELETE))
            goto Resurrected;

        if (SaveFile.GetLength()) { 
            T1->ChangeDirectory(T1->SaveSubDir());
            T1->Delete(SaveFile);
            T1->ChangeDirectory(T1->IncursionDirectory);
            SaveFile.Empty(); 
        }
        pp->Gravestone();
    }
}


void Init();
void DoResFile();
void Done();
void MakeDict(int);

static int ResourceNameSort(const void *a, const void *b)
{
  rID aa = *(rID *)a,
      bb = *(rID *)b;
  return (strcmp( theGame->GetText(aa,theGame->Get(aa)->Name),
                  theGame->GetText(bb,theGame->Get(bb)->Name)));
}


/* ww: Sun Nov  2 10:22:34 PST 2003
 * I have doubts about some of the challenge ratings for monsters and
 * templates in the context of Incursion. In pnp with creative GMs and
 * players, they probably fit. But in this combat-centric dungeon crawl,
 * they're often strange. I want to look for inconsistencies by comparing
 * them against each other. */ 
void Game::MonsterEvaluation(void)
{
  Thing *t;
  int i, mi; 
  String above_desc, below_desc;


  T1->SetWin(WIN_SCREEN); 

  if (!LoadModules())
    return; 

  int total_resources = 0; 
  rID mIdx; 
  for (mIdx=0;theGame->Modules[mIdx];mIdx++) {
    Module * m = theGame->Modules[mIdx];
    total_resources += m->NumResources(); 
  }
  rID *r ; 
  r = (rID *)calloc(sizeof(*r),total_resources);
  int ri = 0;

  for (mIdx=0;theGame->Modules[mIdx];mIdx++) {
    Module * m = theGame->Modules[mIdx];
    for (i=0; i<m->NumResources(); i++) 
      r[ri++] = m->MonsterID(i);
    }
  ASSERT(ri == total_resources);

  qsort(r,ri,sizeof(r[0]),ResourceNameSort);

  rID mID = T1->MonsterPrompt("Choose A Monster To Evaluate");

  if (mID <= 0) 
    return; 

  bool found_any = false; 
  for (mi=0; mi<total_resources; mi++) {
    Resource *resi = (Resource *)theGame->Get(r[mi]);
    if (resi->Type == T_TTEMPLATE) {
      TTemplate * t = TTEM(r[mi]);
      if (!TMON(mID)->isMType(mID,t->ForMType))
        continue; 
      T1->LOption(NAME(r[mi]),r[mi],DESC(r[mi]));
      found_any = true; 
    } 
  }


  rID tID = found_any ? T1->LMenu(MENU_3COLS|MENU_DESC|MENU_ESC,
      "Choose A Template (optional)", WIN_SCREEN) : 0;
  if (tID == (rID)-1) tID = 0; 

  T1->SetWin(WIN_SCREEN); 
  T1->Clear();
  T1->Color(WHITE); 
  T1->Write("Clearing data structures ...\n");
  T1->Update(); 

  memset(DungeonLevels,0,sizeof(hObj*)*MAX_DUNGEONS);
  memset(DungeonID,0,sizeof(rID)*MAX_DUNGEONS);
  memset(DungeonSize,0,sizeof(int16)*MAX_DUNGEONS);

  for(i=0;i!=MAX_MODULES;i++)
    if (Modules[i])
    {
      MDataSegSize[i] = Modules[i]->szDataSeg + 
        ( Modules[i]->szMon * sizeof(MonMem) +
          Modules[i]->szItm * sizeof(ItemMem) +
          Modules[i]->szEff * sizeof(EffMem) +
          Modules[i]->szReg * sizeof(RegMem) )
        * NumPlayers();
      MDataSeg[i] = (char*)malloc(Modules[i]->szDataSeg + 
          ( Modules[i]->szMon * sizeof(MonMem) +
            Modules[i]->szItm * sizeof(ItemMem) +
            Modules[i]->szEff * sizeof(EffMem) +
            Modules[i]->szReg * sizeof(RegMem) )
          * NumPlayers());
      memset(MDataSeg[i],0,Modules[i]->szDataSeg + 
          ( Modules[i]->szMon * sizeof(MonMem) +
            Modules[i]->szItm * sizeof(ItemMem) +
            Modules[i]->szEff * sizeof(EffMem) +
            Modules[i]->szReg * sizeof(RegMem) )
          * NumPlayers());
    } 

  SetFlavors();
  Silence = 1 ; 

  T1->Write("Generating arena ...\n");
  T1->Update(); 

  rID dID = FIND("Monster Evaluation Arena");
  if (!dID)
    Error("Can't load the arena!");
  Player *pp = new Player(T1); 
  p[0] = pp->myHandle; 
  pp->x = -1;
  pp->y = -1;
  pp->m = NULL;
  Map * mp   = GetDungeonMap(dID,1,pp);
  pp->m = mp;
  // mp->pl[0] = pp->myHandle; 
  m[0] = mp->myHandle; 
  int x,y;
  if (mp->EnterX) { 
    x = mp->EnterX; 
    y = mp->EnterY; 
  } else Error("Can't find arena start!");

  LocationInfo backupGrid[128*128]; // ww: HACK 
        while (mp->Things[0]) {
          oThing(mp->Things[0])->Remove(true);
        } 
        while (mp->Fields[0]) {
          mp->Fields.Remove(0); 
        } 
  memcpy(backupGrid, mp->Grid, 128 * 128 * sizeof(LocationInfo));

  T1->SetWin(WIN_SCREEN); 
  T1->Clear();
  T1->Write(Format("The %s (rID %d) %s (tID %d) fights...\n",NAME(mID),mID,
        tID ? NAME(tID) : "", tID));
  T1->Update(); 

  int row = 3; 

#define MAX_CR_CONSIDERED       25
  int WonAgainstCR[10+MAX_CR_CONSIDERED],
      LostAgainstCR[10+MAX_CR_CONSIDERED],
      CostOfMakingItCR[10+MAX_CR_CONSIDERED];
  memset(WonAgainstCR,0,sizeof(WonAgainstCR));
  memset(LostAgainstCR,0,sizeof(LostAgainstCR));
  memset(CostOfMakingItCR,0,sizeof(CostOfMakingItCR));

  for (int mj=0; mj<total_resources; mj++) {
    Resource *resj = (Resource *)theGame->Get(r[mj]);
    if (resj->Type == T_TMONSTER && 
        r[mj] != mID && 
        !((TMonster *)resj)->HasFlag(M_NOGEN) &&
        !((TMonster *)resj)->isMType(r[mj],MA_DRAGON)) {

      T1->SetWin(WIN_SCREEN); 
      T1->Color(EMERALD + (row & 1)); 
      T1->Write(0,row,resj->GetName(0));
      T1->Update(); 

      int wins = 0, losses = 0, ties = 0;
      for (int battle = 0; battle < 3; battle++) { 

        /*
         * (0) Clear the playing field.
         */

        while (mp->Things[0]) {
          oThing(mp->Things[0])->Remove(true);
        } 
        while (mp->Fields[0]) {
          mp->Fields.Remove(0); 
        } 
//RestartTerra:
        while (mp->TerraList[0]) {
          mp->RemoveTerra(mp->TerraList[0]->key); 
        }
        memcpy(mp->Grid, backupGrid, 128 * 128 * sizeof(LocationInfo));
        // T1->Write(Format("The playing field is clear (%d,%d).\n",x,y));
        PlayMode = true; 
        Turn= 0L;
        mp->BreedCount = 0; 

        /*
         * (1) Create the combatants. 
         */
        Monster *m1 = new Monster(mID); 
        Monster *m2 = new Monster(r[mj]);
        m1->GainPermStati(ENEMY_TO,m1,SS_PERM,-1,-1,0,9);
  //      if (m1->ChallengeRating() >= 6)
          m1->GainPermStati(EXTRA_ABILITY,m1,SS_PERM,CA_KI_STRIKE,2,0,9);
        m2->GainPermStati(ENEMY_TO,m2,SS_PERM,-1,-1,0,9);
  //      if (((TMonster *)resj)->CR >= 6)
          m2->GainPermStati(EXTRA_ABILITY,m1,SS_PERM,CA_KI_STRIKE,2,0,9);
        m1->PlaceAt(mp,x-3,y);
        m2->PlaceAt(mp,x+3,y);
        m1->m = mp;
        m2->m = mp;
        mp->Depth = m1->ChallengeRating(); 
        TMON(mID)->GrantGear(m1,mID,true);
        if (tID) {
          m1->AddTemplate(tID);
          mp->Depth = m1->ChallengeRating(); 
          RES(tID)->GrantGear(m1,tID,true);
        }
        mp->Depth = m2->ChallengeRating(); 
        resj->GrantGear(m2,r[mj],true);
        TMON(mID)->PEvent(EV_BIRTH,m1,m1->mID);
        resj->PEvent(EV_BIRTH,m2,m2->mID);
        m1->Initialize(true);
        m2->Initialize(true);
        m1->CalcValues();
        m2->CalcValues();
        m1->ts.Retarget(m1,true);
        m2->ts.Retarget(m2,true);
        m1->GainPermStati(IGNORES_WEAPON_IMMUNITY,m1,SS_MISC);
        m2->GainPermStati(IGNORES_WEAPON_IMMUNITY,m2,SS_MISC);
        m1->RemoveStati(TELEPORTED);
        m2->RemoveStati(TELEPORTED);
        if (m1->HasStati(HIDING))
          SpotCheck(m2, m1, 0);
        if (m2->HasStati(HIDING))
          SpotCheck(m1, m2, 0);
        /* ww: if neither of them can see the other, it would be a boring
         * fight so we make one of them visible */
        if (m1->HasStati(HIDING) && !IsSpotted(m2, m1) &&
            m2->HasStati(HIDING) && !IsSpotted(m1, m2)) {
          if (m1->SkillLevel(SK_HIDE) < m2->SkillLevel(SK_HIDE))
            m1->RemoveStati(HIDING);
          else
            m2->RemoveStati(HIDING);
        } 

        /* 
         * (2) Fight, fight, fight! 
         */
        bool done = false; 
        time_t start_time = time(NULL);
        time_t now_time; 
        SetSilence();
        while (!done) { 
          MapIterate(mp,t,i) {
            if (!t->m || t->x == -1)
              continue;
            if(!(t->Flags & F_DELETE)) {
              if (t->Timeout < 0)
                continue;
              if (t->Timeout)
                t->Timeout--;
              else if (t->isCreature()) {
                t->RemoveStati(TELEPORTED);
                if (((Creature*)t)->AttrDeath) {
                  ((Creature*)t)->DoAttrDeath();
                  continue;
                }
                if ((t->HasStati(PARALYSIS) && !t->isPlayer()) || t->HasStati(SLEEPING))
                  continue;
                if (t->HasStati(ACTING)) {
                  /* inc-u3dp 2b: extended-action path skips ChooseAction. */
                  HideTurnStart((Creature*)t);
                  ((Creature*)t)->ExtendedAction();
                }
                else do {
                  ((Creature*)t)->ChooseAction();
                  now_time = time(NULL);
                  if (now_time - start_time > 5) { ties++; done = true; goto done_jump; } 
                } while (t->Type == T_PLAYER && !t->Timeout && !t->HasStati(ACTING));
              }
            } 
          } 
          PurgeStrings();
          if(!(Turn%60)) { // refill AoO's; Terrain SPFX 
            MapIterate(mp,t,i) {
              Silence = 0;
              if(t->isCreature()) {
                ((Creature*)t)->AoO =
                  ((Creature*)t)->HasFeat(FT_COMBAT_REFLEXES) ?
                  max(1,1 + ((Creature*)t)->Mod2(A_DEX)) : 1;
                if (((Creature*)t)->HasAttk(A_GAZE))
                  ((Creature*)t)->DoGazeAttack();
                if (((Creature*)t)->HasAttk(A_PROX) || 
                    ((Creature*)t)->HasAttk(A_CPRX))
                  ((Creature*)t)->DoProxAttack();
              }
            }      

            mp->UpdateFields();
            mp->UpdateTerra();

            for(i=0;mp->Things[i];i++)
              Throw(EV_TURN, oThing(mp->Things[i]));
          }

          Turn++;
          now_time = time(NULL);
          if (now_time - start_time > 5) { ties++; done = true; } 

          if (Turn > 60000) { 
            ties++; done = true; 
          } else if (m1->cHP <= 0 || (m1->Flags & F_DELETE)) { 
            losses++; done = true; 
          } else if (m2->cHP <= 0 || (m2->Flags & F_DELETE)) { 
            wins++; done = true; 
          } 
done_jump: ;
        }
      }
      UnsetSilence();
      if (3 * wins > 2 * (wins + losses + ties)) {
        // we won! 
        WonAgainstCR[ 10 + ((TMonster *)resj)->CR ] ++;
      } else if (3 * losses > 2 * (wins + losses + ties)) {
        // we lost!
        LostAgainstCR[ 10 + ((TMonster *)resj)->CR ] ++;
      } 

      T1->Write(30,row,Format(" %d-%d-%d",wins,losses,ties));
      T1->Update(); 
      row++;
      if (row == 45) row = 3; 
      T1->Write(0,row,"                                                                             ");
      T1->Write(0,row+1,"                                                                             ");

      while(DestroyCount) {
        DestroyCount--; 
        int j = -1;
        if (!DestroyQueue[DestroyCount])
          continue;
        MapIterate(mp,t,i) {
          if (t == DestroyQueue[DestroyCount])
            j = i;
          // t->NotifyGone(DestroyQueue[DestroyCount]->myHandle);
        }
        //      mp->NotifyGone(DestroyQueue[DestroyCount]->myHandle);
        if (j!=-1)
          mp->Things.Remove(j);
        //       T1->NotifyGone(DestroyQueue[DestroyCount]->myHandle);
        // delete DestroyQueue[DestroyCount];
        DestroyQueue[DestroyCount] = NULL;
      }

    }
  }
  T1->SetWin(WIN_SCREEN);
  T1->Clear();
  T1->Write(Format("%s %s results ...\n",NAME(mID),
        tID ? NAME(tID) : ""));
  T1->Color(GREY);
  int j; 

  for (i=0;i<10+MAX_CR_CONSIDERED;i++) {
    for (j=0; j<i; j++)
      CostOfMakingItCR[i] += LostAgainstCR[j];
    for (j=i+1; j<10+MAX_CR_CONSIDERED; j++)
      CostOfMakingItCR[i] += WonAgainstCR[j];
  } 

  int best_CR = 0;
  int best_CR_cost = 999999;
  for (i=0;i<10+MAX_CR_CONSIDERED;i++) {
    if (CostOfMakingItCR[i] < best_CR_cost) {
      best_CR_cost = CostOfMakingItCR[i];
      best_CR = i; 
    }
  } 

  for (i=0;i<10+MAX_CR_CONSIDERED;i++) {
    if (WonAgainstCR[i] || LostAgainstCR[i])
      T1->Write(Format("Against CR %3d: Wins %3d  Losses %3d\n",
            i-10,
            WonAgainstCR[i],
            LostAgainstCR[i]
            ));
  } 
  T1->Color(YELLOW);
  T1->Write(Format("\nThese results suggest CR %d (with cost %d).\n",
      best_CR - 10,
      best_CR_cost));
  T1->Write(Format("Existing CR for %s is %d.\n", NAME(mID), TMON(mID)->CR));

//done: 
  Cleanup();
  Silence = 0 ; 
  T1->Color(GREY);
  T1->Write("\n\nPress [SPACE] to continue...");
  do
    ;
  while (T1->GetCharRaw() != KY_SPACE);
  T1->Clear();
} 

/* find more information about a specific challenge rating */
void Game::MonsterEvaluationCR(void)
{
  Thing *t;
  int i, mi; 
  String above_desc, below_desc;

  T1->SetWin(WIN_SCREEN); 

  if (!LoadModules())
    return; 

  int num_per_cr[10+MAX_CR_CONSIDERED];
  String desc_per_cr[10+MAX_CR_CONSIDERED];

  for (i=0;i<10+MAX_CR_CONSIDERED;i++) {
    num_per_cr[i] = 0;
    desc_per_cr[i] = "";
  } 

  int total_resources = 0; 
  rID mIdx; 
  for (mIdx=0;theGame->Modules[mIdx];mIdx++) {
    Module * m = theGame->Modules[mIdx];
    total_resources += m->NumResources(); 
  }
  rID *r ; 
  r = (rID *)calloc(sizeof(*r),total_resources);
  int ri = 0;

  for (mIdx=0;theGame->Modules[mIdx];mIdx++) {
    Module * m = theGame->Modules[mIdx];
    for (i=0; i<m->NumResources(); i++) 
      r[ri++] = m->MonsterID(i);
  }
  ASSERT(ri == total_resources);

  qsort(r,ri,sizeof(r[0]),ResourceNameSort);

  // massive hackery
#define WIN_BY_TM(x) (((TMonster *)x)->Weight)
#define LOSS_BY_TM(x) (((TMonster *)x)->Nutrition)


  for (mi=1; mi<total_resources; mi++) {
    Resource *resi = (Resource *)theGame->Get(r[mi]);
    if (resi->Type == T_TMONSTER) {
      TMonster * tm = ((TMonster *)resi);
      if (tm->isMType(r[mi],MA_DRAGON))
        continue; 
      if (tm->HasFlag(M_NOGEN))
        continue;
      int8 CR = tm->CR + 10;
      num_per_cr[CR]++;
      desc_per_cr[CR] = 
          Format("%s %s.",(const char*)desc_per_cr[CR],NAME(r[mi]));
      WIN_BY_TM(tm) = 0;
      LOSS_BY_TM(tm) = 0; 
    }
  }

  for (i=0; i<10+MAX_CR_CONSIDERED;i++) {
    if (num_per_cr[i]) {
      T1->LOption((const char*)Format("CR %2d (%2d monsters)",i-10,
            num_per_cr[i]),
          i,
          (const char*)desc_per_cr[i]);
    }
  } 

  int8 the_CR = (int8)T1->LMenu(MENU_DESC|MENU_ESC,
      "Choose A Monster CR To Disambiguate", WIN_SCREEN);

  if (the_CR == -1) 
    return; 

  the_CR -= 10; 

  for (i=0; i<10+MAX_CR_CONSIDERED;i++) {
    if (num_per_cr[i] && i != (the_CR+10)) {
      T1->LOption((const char*)Format("CR %2d (%2d monsters)",i-10,
            num_per_cr[i]),
          i,
          (const char*)desc_per_cr[i]);
    }
  } 

  int8 the_CR2 = (int8)T1->LMenu(MENU_DESC|MENU_ESC,
      "Choose A Second Monster CR To Disambiguate", WIN_SCREEN);

  the_CR2 -= 10; 

  T1->SetWin(WIN_SCREEN); 
  T1->Clear();
  T1->Color(WHITE); 
  T1->Write("Clearing data structures ...\n");
  T1->Update(); 

  memset(DungeonLevels,0,sizeof(hObj*)*MAX_DUNGEONS);
  memset(DungeonID,0,sizeof(rID)*MAX_DUNGEONS);
  memset(DungeonSize,0,sizeof(int16)*MAX_DUNGEONS);

  for(i=0;i!=MAX_MODULES;i++)
    if (Modules[i])
    {
      MDataSegSize[i] = Modules[i]->szDataSeg + 
        ( Modules[i]->szMon * sizeof(MonMem) +
          Modules[i]->szItm * sizeof(ItemMem) +
          Modules[i]->szEff * sizeof(EffMem) +
          Modules[i]->szReg * sizeof(RegMem) )
        * NumPlayers();
      MDataSeg[i] = (char*)malloc(Modules[i]->szDataSeg + 
          ( Modules[i]->szMon * sizeof(MonMem) +
            Modules[i]->szItm * sizeof(ItemMem) +
            Modules[i]->szEff * sizeof(EffMem) +
            Modules[i]->szReg * sizeof(RegMem) )
          * NumPlayers());
      memset(MDataSeg[i],0,Modules[i]->szDataSeg + 
          ( Modules[i]->szMon * sizeof(MonMem) +
            Modules[i]->szItm * sizeof(ItemMem) +
            Modules[i]->szEff * sizeof(EffMem) +
            Modules[i]->szReg * sizeof(RegMem) )
          * NumPlayers());
    } 

  SetFlavors();
  Silence = 1 ; 

  T1->Write("Generating arena ...\n");
  T1->Update(); 

  rID dID = FIND("Monster Evaluation Arena");
  if (!dID)
    Error("Can't load the arena!");
  Player *pp = new Player(T1); 
  p[0] = pp->myHandle; 
  pp->x = -1;
  pp->y = -1;
  pp->m = NULL;
  Map * mp   = GetDungeonMap(dID,1,pp);
  pp->m = mp;
  // mp->pl[0] = pp->myHandle; 
  m[0] = mp->myHandle; 
  int x,y;
  if (mp->EnterX) { 
    x = mp->EnterX; 
    y = mp->EnterY; 
  } else Error("Can't find arena start!");

  LocationInfo backupGrid[128*128]; // ww: HACK 
        while (mp->Things[0]) {
          oThing(mp->Things[0])->Remove(true);
        } 
        while (mp->Fields[0]) {
          mp->Fields.Remove(0); 
        } 
  memcpy(backupGrid, mp->Grid, 128 * 128 * sizeof(LocationInfo));

  T1->SetWin(WIN_SCREEN); 
  T1->Clear();
  T1->Write(Format("The CR %d and %d creatures fight...\n",the_CR,the_CR2));
  T1->Update(); 

  int row = 3; 

  for (int mk=0; mk<total_resources; mk++) {
    Resource *resk = (Resource *)theGame->Get(r[mk]);
    if (resk->Type == T_TMONSTER && 
        (((TMonster *)resk)->CR == the_CR || 
         ((TMonster *)resk)->CR == the_CR2)&& 
        !((TMonster *)resk)->HasFlag(M_NOGEN) &&
        !((TMonster *)resk)->isMType(r[mk],MA_DRAGON)) 
      ;
    else
      continue; 

    for (int mj=mk+1; mj<total_resources; mj++) {
      Resource *resj = (Resource *)theGame->Get(r[mj]);
      if (resj->Type == T_TMONSTER && 
          (((TMonster *)resj)->CR == the_CR || 
           ((TMonster *)resj)->CR == the_CR2)&& 
          !((TMonster *)resj)->HasFlag(M_NOGEN) &&
          !((TMonster *)resj)->isMType(r[mj],MA_DRAGON)) 
        ;
      else
        continue; 

      T1->SetWin(WIN_SCREEN); 
      T1->Color(EMERALD + (row & 1)); 
      T1->Write(0,row,(const char*)Format("%-30s %-30s", 
            (const char*)resk->GetName(0), (const char*)resj->GetName(0)));
      T1->Update(); 

      int wins = 0, losses = 0, ties = 0;
      for (int battle = 0; battle < 3; battle++) { 

        /*
         * (0) Clear the playing field.
         */

        while (mp->Things[0]) {
          oThing(mp->Things[0])->Remove(true);
        } 
        while (mp->Fields[0]) {
          mp->Fields.Remove(0); 
        } 
//RestartTerra:
        while (mp->TerraList[0]) {
          mp->RemoveTerra(mp->TerraList[0]->key); 
        }
        memcpy(mp->Grid, backupGrid, 128 * 128 * sizeof(LocationInfo));
        // T1->Write(Format("The playing field is clear (%d,%d).\n",x,y));
        PlayMode = true; 
        Turn= 0L;
        mp->BreedCount = 0; 

        /*
         * (1) Create the combatants. 
         */
        Monster *m1 = new Monster(r[mk]); 
        Monster *m2 = new Monster(r[mj]);
        m1->GainPermStati(ENEMY_TO,m1,SS_PERM,-1,-1,0,9);
  //      if (m1->ChallengeRating() >= 6)
          m1->GainPermStati(EXTRA_ABILITY,m1,SS_PERM,CA_KI_STRIKE,2,0,9);
        m2->GainPermStati(ENEMY_TO,m2,SS_PERM,-1,-1,0,9);
  //      if (((TMonster *)resj)->CR >= 6)
          m2->GainPermStati(EXTRA_ABILITY,m1,SS_PERM,CA_KI_STRIKE,2,0,9);
        m1->PlaceAt(mp,x-3,y);
        m2->PlaceAt(mp,x+3,y);
        m1->m = mp;
        m2->m = mp;
        mp->Depth = m1->ChallengeRating(); 
        ((TMonster *)resk)->GrantGear(m1,r[mk],true);
        mp->Depth = m2->ChallengeRating(); 
        ((TMonster *)resj)->GrantGear(m2,r[mj],true);
        resk->PEvent(EV_BIRTH,m1,m1->mID);
        resj->PEvent(EV_BIRTH,m2,m2->mID);
        m1->Initialize(true);
        m2->Initialize(true);
        m1->CalcValues();
        m2->CalcValues();
        m1->ts.Retarget(m1,true);
        m2->ts.Retarget(m2,true);
        m1->GainPermStati(IGNORES_WEAPON_IMMUNITY,m1,SS_MISC);
        m2->GainPermStati(IGNORES_WEAPON_IMMUNITY,m2,SS_MISC);
        m1->RemoveStati(TELEPORTED);
        m2->RemoveStati(TELEPORTED);
        if (m1->HasStati(HIDING))
          SpotCheck(m2, m1, 0);
        if (m2->HasStati(HIDING))
          SpotCheck(m1, m2, 0);
        /* ww: if neither of them can see the other, it would be a boring
         * fight so we make one of them visible */
        if (m1->HasStati(HIDING) && !IsSpotted(m2, m1) &&
            m2->HasStati(HIDING) && !IsSpotted(m1, m2)) {
          if (m1->SkillLevel(SK_HIDE) < m2->SkillLevel(SK_HIDE))
            m1->RemoveStati(HIDING);
          else
            m2->RemoveStati(HIDING);
        } 

        /* 
         * (2) Fight, fight, fight! 
         */
        bool done = false; 
        time_t start_time = time(NULL);
        time_t now_time; 
        while (!done) { 
          MapIterate(mp,t,i) {
            if (!t->m || t->x == -1)
              continue;
            if(!(t->Flags & F_DELETE)) {
              if (t->Timeout < 0)
                continue;
              if (t->Timeout)
                t->Timeout--;
              else if (t->isCreature()) {
                t->RemoveStati(TELEPORTED);
                if (((Creature*)t)->AttrDeath) {
                  ((Creature*)t)->DoAttrDeath();
                  continue;
                }
                if ((t->HasStati(PARALYSIS) && !t->isPlayer()) || t->HasStati(SLEEPING))
                  continue;
                if (t->HasStati(ACTING)) {
                  /* inc-u3dp 2b: extended-action path skips ChooseAction. */
                  HideTurnStart((Creature*)t);
                  ((Creature*)t)->ExtendedAction();
                }
                else do
                  ((Creature*)t)->ChooseAction();
                while (t->Type == T_PLAYER && !t->Timeout && !t->HasStati(ACTING));
              }
            } 
          } 
          PurgeStrings();
          if(!(Turn%60)) { // refill AoO's; Terrain SPFX 
            MapIterate(mp,t,i) {
              Silence = 0;
              if(t->isCreature()) {
                ((Creature*)t)->AoO =
                  ((Creature*)t)->HasFeat(FT_COMBAT_REFLEXES) ?
                  max(1,1 + ((Creature*)t)->Mod2(A_DEX)) : 1;
                if (((Creature*)t)->HasAttk(A_GAZE))
                  ((Creature*)t)->DoGazeAttack();
                if (((Creature*)t)->HasAttk(A_PROX) || 
                    ((Creature*)t)->HasAttk(A_CPRX))
                  ((Creature*)t)->DoProxAttack();
              }
            }      

            mp->UpdateFields();
            mp->UpdateTerra();

            for(i=0;mp->Things[i];i++)
              Throw(EV_TURN, oThing(mp->Things[i]));
          }

          Turn++;
          now_time = time(NULL);
          if (now_time - start_time > 5) { ties++; done = true; } 

          if (Turn > 60000) { 
            ties++; done = true; 
          } else if (m1->cHP <= 0 || (m1->Flags & F_DELETE)) { 
            losses++; done = true; 
          } else if (m2->cHP <= 0 || (m2->Flags & F_DELETE)) { 
            wins++; done = true; 
          } 
        }
      }

      if (3 * wins >= 2 * (wins + losses + ties)) {
        // resk won! 
        WIN_BY_TM(resk) += 1;
        LOSS_BY_TM(resj) += 1;
      } else if (3 * losses >= 2 * (wins + losses + ties)) {
        // resk lost!
        WIN_BY_TM(resj) += 1;
        LOSS_BY_TM(resk) += 1;
      } 

      T1->Write(62,row,Format(" %d-%d-%d",wins,losses,ties));
      T1->Update(); 
      row++;
      if (row == 45) row = 3; 
      T1->Write(0,row,"                                                                             ");
      T1->Write(0,row+1,"                                                                             ");

      while(DestroyCount) {
        DestroyCount--; 
        int j = -1;
        if (!DestroyQueue[DestroyCount])
          continue;
        MapIterate(mp,t,i) {
          if (t == DestroyQueue[DestroyCount])
            j = i;
          // t->NotifyGone(DestroyQueue[DestroyCount]->myHandle);
        }
        //      mp->NotifyGone(DestroyQueue[DestroyCount]->myHandle);
        if (j!=-1)
          mp->Things.Remove(j);
        //       T1->NotifyGone(DestroyQueue[DestroyCount]->myHandle);
        // delete DestroyQueue[DestroyCount];
        DestroyQueue[DestroyCount] = NULL;
      }

    }
  }
  T1->Color(GREY);
  T1->Write("\n\nPress [SPACE] to continue...");
  do
    ;
  while (T1->GetCharRaw() != KY_SPACE);
  T1->Clear();

  int with_x_wins[128];
  String desc_x_wins[128];
  for (i=0;i<128;i++) {
    with_x_wins[i] = 0;
    desc_x_wins[i] = "";
  } 

  int total_fighters = 0;

  for (mi=1; mi<total_resources; mi++) {
    Resource *resi = (Resource *)theGame->Get(r[mi]);
    if (resi->Type == T_TMONSTER) {
      TMonster * tm = ((TMonster *)resi);
      if (tm->isMType(r[mi],MA_DRAGON))
        continue; 
      if (tm->HasFlag(M_NOGEN))
        continue;
      if (tm->CR != the_CR && tm->CR != the_CR2)
        continue; 
      with_x_wins[ (WIN_BY_TM(tm)) ] += 1;
      total_fighters += 1; 
      desc_x_wins[ (WIN_BY_TM(tm)) ] += Format(" %s %d.",(const char*)NAME(r[mi]),
          tm->CR);
    }
  }

  int fighters_sofar = 0; 
  int fighters_halfway = 0; 
  bool did_barrier = false; 
  above_desc = ""; 
  below_desc = "";

  for (i=0;i<128;i++) 
    if (with_x_wins[i]) {
      T1->LOption((const char*)Format("%2d Wins (%2d monsters)",
            i, with_x_wins[i]),
          i,
          (const char*)desc_x_wins[i]);
      fighters_sofar += with_x_wins[i];
      if (!did_barrier) 
        above_desc += desc_x_wins[i]; 
      else
        below_desc += desc_x_wins[i]; 
      if ((fighters_sofar >= (total_fighters / 2)) && !did_barrier) {
        did_barrier = true; 
        fighters_halfway = fighters_sofar; 
        T1->LOption((const char*)Format("--- %d above of %d total ---",fighters_sofar, total_fighters),-fighters_sofar,above_desc);
      } 
    } 
  T1->LOption((const char*)Format("--- %d above of %d total ---",total_fighters - fighters_halfway, total_fighters),-total_fighters,below_desc);


  int8 foo = (int8)T1->LMenu(MENU_DESC|MENU_ESC,
      (const char*)Format("CR %d and %d Results",the_CR,the_CR2), WIN_SCREEN);

//done: 
  Cleanup();
  Silence = 0 ; 
  T1->Color(GREY);
  T1->Write("\n\nPress [SPACE] to continue...");
  do
    ;
  while (T1->GetCharRaw() != KY_SPACE);
  T1->Clear();
} 

/* ww: Sun Dec 14 09:32:20 PST 2003
 * Now I have doubts about the weapons. Some are clearly vastly 
 * superior to others, even given their differing costs and feat
 * requirements. Notably, a bunch of the exotic weapons seem 
 * really dippy (e.g., two-bladed flail) and some of the normal
 * ones aren't so hot (e.g., the axe) either. */ 
/* I should abstract away the "arena engine" here, but I'm too lazy,
 * so right now we get a massive copy-and-past. */
void Game::WeaponEvaluation(void)
{
  Thing *t;
  int i, mi; 

  T1->SetWin(WIN_SCREEN); 

  if (!LoadModules())
    return; 

  int total_resources = 0; 
  rID mIdx; 
  for (mIdx=0;theGame->Modules[mIdx];mIdx++) {
    Module * m = theGame->Modules[mIdx];
    total_resources += m->NumResources(); 
  }
  rID *r ; 
  r = (rID *)calloc(sizeof(*r),total_resources);
  int ri = 0;

  for (mIdx=0;theGame->Modules[mIdx];mIdx++) {
    Module * m = theGame->Modules[mIdx];
    for (i=0; i<m->NumResources(); i++) 
      r[ri++] = m->MonsterID(i);
  }
  ASSERT(ri <= total_resources);

  qsort(r,total_resources,sizeof(r[0]),ResourceNameSort);

  for (mi=1; mi<total_resources; mi++) {
    Resource *resi = (Resource *)theGame->Get(r[mi]);
    if (resi->Type == T_TITEM &&
        ( ((TItem *)resi)->IType == T_WEAPON /* || 
          ((TItem *)resi)->IType == T_BOW */ )
        // && !((TMonster *)resi)->HasFlag(M_NOGEN) 
        // && !((TMonster *)resi)->isMType(MA_DRAGON)
        ) {
      T1->LOption(resi->GetName(0),r[mi],DESC(r[mi]));
    }
  }

  rID mID = T1->LMenu(MENU_3COLS|MENU_DESC|MENU_ESC,
      "Choose A Weapon To Evaluate", WIN_SCREEN);

  if (mID == (rID)-1) 
    return; 

  T1->SetWin(WIN_SCREEN); 
  T1->Clear();
  T1->Color(WHITE); 
  T1->Write("Clearing data structures ...\n");
  T1->Update(); 

  memset(DungeonLevels,0,sizeof(hObj*)*MAX_DUNGEONS);
  memset(DungeonID,0,sizeof(rID)*MAX_DUNGEONS);
  memset(DungeonSize,0,sizeof(int16)*MAX_DUNGEONS);

  for(i=0;i!=MAX_MODULES;i++)
    if (Modules[i])
    {
      MDataSegSize[i] = Modules[i]->szDataSeg + 
        ( Modules[i]->szMon * sizeof(MonMem) +
          Modules[i]->szItm * sizeof(ItemMem) +
          Modules[i]->szEff * sizeof(EffMem) +
          Modules[i]->szReg * sizeof(RegMem) )
        * NumPlayers();
      MDataSeg[i] = (char*)malloc(Modules[i]->szDataSeg + 
          ( Modules[i]->szMon * sizeof(MonMem) +
            Modules[i]->szItm * sizeof(ItemMem) +
            Modules[i]->szEff * sizeof(EffMem) +
            Modules[i]->szReg * sizeof(RegMem) )
          * NumPlayers());
      memset(MDataSeg[i],0,Modules[i]->szDataSeg + 
          ( Modules[i]->szMon * sizeof(MonMem) +
            Modules[i]->szItm * sizeof(ItemMem) +
            Modules[i]->szEff * sizeof(EffMem) +
            Modules[i]->szReg * sizeof(RegMem) )
          * NumPlayers());
    } 

  SetFlavors();
  Silence = 1 ; 

  T1->Write("Generating arena ...\n");
  T1->Update(); 

  rID dID = FIND("Monster Evaluation Arena");
  if (!dID)
    Error("Can't load the arena!");
  Player *pp = new Player(T1); 
  p[0] = pp->myHandle; 
  pp->x = -1;
  pp->y = -1;
  pp->m = NULL;
  Map * mp   = GetDungeonMap(dID,1,pp);
  pp->m = mp;
  // mp->pl[0] = pp->myHandle; 
  m[0] = mp->myHandle; 
  int x,y;
  if (mp->EnterX) { 
    x = mp->EnterX; 
    y = mp->EnterY; 
  } else Error("Can't find arena start!");

  LocationInfo backupGrid[128*128]; // ww: HACK 
        while (mp->Things[0]) {
          oThing(mp->Things[0])->Remove(true);
        } 
        while (mp->Fields[0]) {
          mp->Fields.Remove(0); 
        } 
  memcpy(backupGrid, mp->Grid, 128 * 128 * sizeof(LocationInfo));

  T1->SetWin(WIN_SCREEN); 
  T1->Clear();
  T1->Write(Format("The %s (rID %d) fights...\n",NAME(mID),mID));
  T1->Update(); 

  int row = 3; 

  rID my_monster = FIND("bugbear");
  rID temp1 = FIND("warrior;template");
  rID arm = FIND("scale mail");
  rID shield = FIND("kite shield");

  int total_wins = 0, total_losses =0, total_ties =0 ; 

  for (int mj=0; mj<total_resources; mj++) {
    Resource *resj = (Resource *)theGame->Get(r[mj]);
    if (resj->Type == T_TITEM && 
        r[mj] != mID && 
        ( ((TItem *)resj)->IType == T_WEAPON /* ||
          ((TItem *)resj)->IType == T_BOW */ )
        ) {

      T1->SetWin(WIN_SCREEN); 
      T1->Color(EMERALD + (row & 1)); 
      T1->Write(0,row,resj->GetName(0));
      T1->Update(); 

      int wins = 0, losses = 0, ties = 0;
      for (int battle = 0; battle < 13; battle++) { 

        /*
         * (0) Clear the playing field.
         */

        while (mp->Things[0]) {
          oThing(mp->Things[0])->Remove(true);
        } 
        while (mp->Fields[0]) {
          mp->Fields.Remove(0); 
        } 
//RestartTerra:
        while (mp->TerraList[0]) {
          mp->RemoveTerra(mp->TerraList[0]->key); 
        }
        memcpy(mp->Grid, backupGrid, 128 * 128 * sizeof(LocationInfo));
        // T1->Write(Format("The playing field is clear (%d,%d).\n",x,y));
        PlayMode = true; 
        Turn= 0L;
        mp->BreedCount = 0; 

        /*
         * (1) Create the combatants. 
         */
        Monster *m1 = new Monster(my_monster); 
        Monster *m2 = new Monster(my_monster);

        m1->GainPermStati(ENEMY_TO,m1,SS_PERM,-1,-1,0,9);
        m2->GainPermStati(ENEMY_TO,m2,SS_PERM,-1,-1,0,9);
        m1->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,CA_INFRAVISION,12);
        m2->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,CA_INFRAVISION,12);
        m1->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_MONKEY_GRIP,1);
        m2->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_MONKEY_GRIP,1);
        m1->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_TWO_WEAPON_STYLE,1);
        m2->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_TWO_WEAPON_STYLE,1);
        m1->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_AMBIDEXTERITY,1);
        m2->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_AMBIDEXTERITY,1);
        m1->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_EXPERTISE,1);
        m2->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_EXPERTISE,1);
        m1->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_GUARDED_STANCE,1);
        m2->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_GUARDED_STANCE,1);
        m1->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_WEAPON_SPECIALIST,1);
        m2->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_WEAPON_SPECIALIST,1);
        m1->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_DEFENSIVE_SHOT,1);
        m2->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_DEFENSIVE_SHOT,1);
        m1->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_SPEAR_AND_SHIELD,1);
        m2->GainPermStati(EXTRA_ABILITY,NULL,SS_MISC,FT_SPEAR_AND_SHIELD,1);
        m1->PlaceAt(mp,x-6,y);
        m2->PlaceAt(mp,x+6,y);
        m1->m = mp;
        m2->m = mp;
        mp->Depth = m1->ChallengeRating(); 
          m1->AddTemplate(temp1);
        mp->Depth = m2->ChallengeRating(); 
          m2->AddTemplate(temp1);
        TMON(my_monster)->PEvent(EV_BIRTH,m1,m1->mID);
        TMON(my_monster)->PEvent(EV_BIRTH,m2,m2->mID);
        m1->Initialize(true);
        m2->Initialize(true);
        m1->CalcValues();
        m2->CalcValues();
        m1->ts.Retarget(m1,true);
        m2->ts.Retarget(m2,true);
        m1->RemoveStati(TELEPORTED);
        m2->RemoveStati(TELEPORTED);
        m1->RemoveStati(HIDING);
        m2->RemoveStati(HIDING);
        Item *i1 = new Weapon(mID);
        i1->MakeMagical(0,+3);
        if (TITEM(mID)->Group & WG_THROWN) {
          i1->SetQuantity(10);
        } 
        else if (TITEM(mID)->IType == T_BOW) {
          int ammoID = TITEM(mID)->FirstRes(AN_FIRES);
          Item * ammo = Item::Create(ammoID);
          ammo->SetQuantity(80 + random(20));
          m1->GainItem(ammo,true);
        } 
        Item *i2 = new Weapon(r[mj]);
        i2->MakeMagical(0,+3);
        if (TITEM(r[mj])->Group & WG_THROWN) {
          i2->SetQuantity(10);
        } 
        else if (TITEM(r[mj])->IType == T_BOW) {
          int ammoID = TITEM(r[mj])->FirstRes(AN_FIRES);
          Item * ammo = Item::Create(ammoID);
          ammo->SetQuantity(80 + random(20));
          m2->GainItem(ammo,true);
        } 
        m1->GainPermStati(EXTRA_FEAT,NULL,SS_CLAS,FT_EXOTIC_WEAPON);
        m2->GainPermStati(EXTRA_FEAT,NULL,SS_CLAS,FT_EXOTIC_WEAPON);
        m1->GainItem(i1,true);
        m1->GainItem(new Armour(arm), true);
        m1->GainItem(new Armour(shield), true);
        m2->GainItem(i2,true);
        m2->GainItem(new Armour(arm), true);
        m2->GainItem(new Armour(shield), true);


        /* 
         * (2) Fight, fight, fight! 
         */
        bool done = false; 
        while (!done) { 
          MapIterate(mp,t,i) {
            if (!t->m || t->x == -1)
              continue;
            if(!(t->Flags & F_DELETE)) {
              if (t->Timeout < 0)
                continue;
              if (t->Timeout)
                t->Timeout--;
              else if (t->isCreature()) {
                t->RemoveStati(TELEPORTED);
                if (((Creature*)t)->AttrDeath) {
                  ((Creature*)t)->DoAttrDeath();
                  continue;
                }
                if ((t->HasStati(PARALYSIS) && !t->isPlayer()) || t->HasStati(SLEEPING))
                  continue;
                if (t->HasStati(ACTING)) {
                  /* inc-u3dp 2b: extended-action path skips ChooseAction. */
                  HideTurnStart((Creature*)t);
                  ((Creature*)t)->ExtendedAction();
                }
                else do
                  ((Creature*)t)->ChooseAction();
                while (t->Type == T_PLAYER && !t->Timeout && !t->HasStati(ACTING));
              }
            } 
          } 
          PurgeStrings();
          if(!(Turn%60)) { // refill AoO's; Terrain SPFX 
            MapIterate(mp,t,i) {
              Silence = 0;
              if(t->isCreature()) {
                ((Creature*)t)->AoO =
                  ((Creature*)t)->HasFeat(FT_COMBAT_REFLEXES) ?
                  max(1,1 + ((Creature*)t)->Mod2(A_DEX)) : 1;
                if (((Creature*)t)->HasAttk(A_GAZE))
                  ((Creature*)t)->DoGazeAttack();
                if (((Creature*)t)->HasAttk(A_PROX) || 
                    ((Creature*)t)->HasAttk(A_CPRX))
                  ((Creature*)t)->DoProxAttack();
              }
            }      

            mp->UpdateFields();
            mp->UpdateTerra();

            for(i=0;mp->Things[i];i++)
              Throw(EV_TURN, oThing(mp->Things[i]));
          }

          Turn++;
          if (Turn > 60000) { 
            ties++; done = true; 
          } else if (m1->cHP <= 0 || (m1->Flags & F_DELETE)) { 
            losses++; done = true; 
          } else if (m2->cHP <= 0 || (m2->Flags & F_DELETE)) { 
            wins++; done = true; 
          } 
        }
      }

      if (3 * wins > 2 * (wins + losses + ties)) {
        // we won! 
      } else if (3 * losses > 2 * (wins + losses + ties)) {
        // we lost!
      } 
      total_wins += wins;
      total_losses += losses; 

      T1->Write(30,row,Format(" %2d-%2d-%2d",wins,losses,ties));
      T1->Update(); 
      row++;
      if (row == 45) row = 3; 
      T1->Write(0,row,"                                                                             ");
      T1->Write(0,row+1,"                                                                             ");

      while(DestroyCount) {
        DestroyCount--; 
        int j = -1;
        if (!DestroyQueue[DestroyCount])
          continue;
        MapIterate(mp,t,i) {
          if (t == DestroyQueue[DestroyCount])
            j = i;
          // t->NotifyGone(DestroyQueue[DestroyCount]->myHandle);
        }
        //      mp->NotifyGone(DestroyQueue[DestroyCount]->myHandle);
        if (j!=-1)
          mp->Things.Remove(j);
        //       T1->NotifyGone(DestroyQueue[DestroyCount]->myHandle);
        // delete DestroyQueue[DestroyCount];
        DestroyQueue[DestroyCount] = NULL;
      }

    }
  }
  T1->Color(YELLOW);
  T1->Write(40,5,Format("%s won ...",NAME(mID)));
  T1->Write(40,6,Format("%d%% of its battles.",
        (100 * total_wins) / (total_wins + total_losses)));
//done: 
  Cleanup();
  Silence = 0 ; 
  T1->Color(GREY);
  T1->Write(40,7,"Press [SPACE] to continue...");
  do
    ;
  while (T1->GetCharRaw() != KY_SPACE);
  T1->Clear();
} 

/* Look for some common problems ... */ 
void Game::CheckConsistency(void)
{
  int16 q, mc; String Report;
  Report = "";
  T1->SetWin(WIN_SCREEN); T1->Color(EMERALD); T1->Clear();
  T1->Write(0,0,"Incursion Module Consistency Check\n");

  T1->GotoXY(0,2); T1->Color(WHITE);
  T1->Write("Loading Modules ..."); 

  //T1->Scour("Incursion.Exe",true);
  if (!LoadModules()) {
    T1->Write(" failed!\n"); 
    goto done;
  }


  for (q=0,mc=0;q!=MAX_MODULES;q++)
    if (Modules[q])
      mc++;

  T1->Write(Format(" %d modules\n",mc));

  T1->Write("Counting resources ..."); 

  int total_resources; 
  total_resources = 0;
  int i,ri;

  for (q=0;theGame->Modules[q];q++) {
    Module * m = theGame->Modules[q];
    total_resources += m->NumResources(); 
  }


  T1->Write(Format(" %d resources\n",total_resources));

  rID *r ; 
  r = (rID *)calloc(sizeof(*r),total_resources);
  ri = 0;

  for (q=0;theGame->Modules[q];q++) {
    Module * m = theGame->Modules[q];
    for (i=0; i<m->NumResources(); i++) 
      r[ri++] = i + ((q+1) * 0x01000000);
  }

  T1->Write(Format("Sorting by name ..."));

  qsort(r,total_resources,sizeof(r[0]),ResourceNameSort);

  T1->Write(Format(" done\n"));

  T1->Write(Format("Checking for non-flavour duplicates.\n"));

  Report = "Non-Flavour Duplicate Resources:\n";

  for (i=0; i<total_resources-1; i++) {
    ASSERT(r[i])
    ASSERT(r[i+1])
    if (theGame->Get(r[i])->Name && 
        (theGame->Get(r[i])->Type != T_TFLAVOR || 
         theGame->Get(r[i+1])->Type != T_TFLAVOR) && 
        !strcmp( theGame->GetText(r[i],theGame->Get(r[i])->Name),
                 theGame->GetText(r[i+1],theGame->Get(r[i+1])->Name))) {
      Report += Format("  \"%s\" is used by rID %d and %d\n",
            NAME(r[i]),
            r[i], r[i+1]);
    } 
  } 
  T1->Write(Format("  done.\n"));

  T1->Write(Format("Checking for no-purpose effects."));
  Report += "Purposeless Effects:\n";
  
  for (i=0; i<total_resources; i++) {
    Resource *res = (Resource *)theGame->Get(r[i]);
    if (res->Type == T_TEFFECT) {
      TEffect *eff = (TEffect *)res;
      if (eff->ef.eval == EA_NOTIMP) continue; 
      else if (eff->ef.aval == AR_POISON ||
               eff->ef.aval == AR_DISEASE) continue; 
      if (strstr((const char*)NAME(r[i]),"quality::")) continue; 
      bool okay = true;
      for (int j =0; j < 4 ; j++)
        if (eff->Sources[j] > 0 && eff->Sources[j] < AI_WIZARDRY)
          okay = false;
      if (!okay) continue; 
      if (eff->Purpose == 0) {
        Report += Format(" \"%s\"", (const char*)NAME(r[i]));

      } 
    } 
  } 
  Report += "\n\n";
  T1->Write(Format(".\n"));

  T1->Write(Format("Checking for no-base, yes-purpose effects:\n "));
  Report += Format("Checking for no-base, yes-purpose effects:\n ");
  
  for (i=0; i<total_resources; i++) {
    Resource *res = (Resource *)theGame->Get(r[i]);
    if (res->Type == T_TEFFECT) {
      TEffect *eff = (TEffect *)res;
      if (eff->ef.eval == EA_NOTIMP) continue; 
      else if (eff->ef.aval == AR_POISON ||
               eff->ef.aval == AR_DISEASE) continue; 
      if (strstr((const char*)NAME(r[i]),"quality::")) continue; 
      bool okay = false;
      if (eff->HasSource(AI_WIZARDRY) || eff->HasSource(AI_THEURGY))
        okay = true;
      if (okay && eff->BaseChance == 0) 
        Report += Format(" \"%s\"", (const char*)NAME(r[i]));
    } 
  } 
  Report += "\n\n";
  T1->Write(Format(".\n"));

  T1->Write(Format("Checking for unreachable wizard spells effects:\n"));
  Report += Format("Unreachable wizard spells effects:\n");
  for (i=0; i<total_resources; i++) {
    Resource *res = (Resource *)theGame->Get(r[i]);
    if (res->Type == T_TEFFECT) {
      TEffect *eff = (TEffect *)res;
      if (eff->ef.eval == EA_NOTIMP) continue; 
      if (eff->HasSource(AI_WIZARDRY)) {
        // find a spellbook!
        bool found = false; 
        for (int j=0; !found && j<total_resources; j++) {
          Resource *resj = (Resource *)theGame->Get(r[j]);
          if (resj->Type == T_TITEM) {
            TItem * ti = (TItem *)resj;
            if (ti->IType == T_BOOK && ti->FirstRes(AN_SPELLS)) 
              for(rID sID=ti->FirstRes(AN_SPELLS);
                  sID;
                  sID=ti->NextRes(AN_SPELLS))
                if (sID == r[i]) found = true; 
          } 
        } 
        if (!found) 
          Report += Format("  \"%s\" (%d) is in no spellbook.\n",
            (const char*)NAME(r[i]), r[i]);
      } 
    } 
  } 
  T1->Write(Format("  done.\n"));
  Report += "\n\n";
  

  T1->Write(Format("Checking for < 50%% A_MOV\n"));
  Report += Format("Checking for < 50%% A_MOV\n");
  for (i=0; i<total_resources; i++) {
    Resource *res = (Resource *)theGame->Get(r[i]);
    if (res->Type == T_TMONSTER) {
      TMonster *mon = (TMonster *)res;
      if (100 + mon->Mov * 5 <= 50 && 
          100 + mon->Mov * 5 > 0) {
        Report += Format("  %s",
              (const char*)theGame->GetText(r[i],theGame->Get(r[i])->Name));
      } 
    }
  }
  T1->Write(Format(".\n"));
  Report += "\n\n";

  T1->Write(Format("Checking for no-sight, no-torch:\n"));
  Report += Format("Checking for no-sight, no-torch:\n");
  for (i=0; i<total_resources; i++) {
    Resource *res = (Resource *)theGame->Get(r[i]);
    if (res->Type == T_TMONSTER) {
      TMonster *mon = (TMonster *)res;
      bool see = false; 
      for (int j=0;j<NUM_TMON_STATI;j++)
        if (mon->Stati[j].Nature == EXTRA_ABILITY && 
            (mon->Stati[j].Val == CA_INFRAVISION ||
             mon->Stati[j].Val == CA_TREMORSENSE ||
             mon->Stati[j].Val == CA_BLINDSIGHT))
            see = true; 
      if (mon->HasFlag(M_NOHANDS) && !see) {
        Report += Format(" %s",
              (const char*)theGame->GetText(r[i],theGame->Get(r[i])->Name));
      } 
    }
  }
  T1->Write(Format(".\n"));
  Report += "\n\n";

done:
  T1->Color(GREY);

  /* Also to a file. This report is a complete inventory of what the ruleset
     declares but does not implement -- hundreds of purposeless effects, the
     duplicate names, the spells no spellbook contains -- and until now the
     only way to read it was to sit at the keyboard and scroll a box. Nothing
     could count it, diff it against last week's, or turn it into work items. */
  {
    char path[MAX_PATH_LENGTH];
    FILE *f;

    snprintf(path, sizeof(path), "%slogs/consistency.txt",
      (const char*)T1->IncursionDirectory);
    f = fopen(path, "w");
    if (f) {
      fputs((const char*)Report, f);
      fclose(f);
    }
  }

  T1->Box(Report);
  return ;
}

void Game::GenerateRarityTable()
  {

    int16 i, j, k, num[256];
    rID dID; Map *mp; Player *pp;

    memset(num,0,sizeof(num[0])*256);
  
    T1->SetWin(WIN_SCREEN); 
    T1->Clear();
    T1->Color(WHITE); 
    T1->Write("Clearing data structures ...\n");
    T1->Update(); 

    if (!LoadModules())
      Error("Can't load main module!");

    pp = new Player(T1);
    p[0] = pp->myHandle;

    memset(DungeonLevels,0,sizeof(hObj*)*MAX_DUNGEONS);
    memset(DungeonID,0,sizeof(rID)*MAX_DUNGEONS);
    memset(DungeonSize,0,sizeof(int16)*MAX_DUNGEONS);

    for(i=0;i!=MAX_MODULES;i++)
      if (Modules[i])
        {
          MDataSegSize[i] = Modules[i]->szDataSeg + 
            ( Modules[i]->szMon * sizeof(MonMem) +
              Modules[i]->szItm * sizeof(ItemMem) +
              Modules[i]->szEff * sizeof(EffMem) +
              Modules[i]->szReg * sizeof(RegMem) )
            * NumPlayers();
          MDataSeg[i] = (char*)malloc(Modules[i]->szDataSeg + 
              ( Modules[i]->szMon * sizeof(MonMem) +
                Modules[i]->szItm * sizeof(ItemMem) +
                Modules[i]->szEff * sizeof(EffMem) +
                Modules[i]->szReg * sizeof(RegMem) )
              * NumPlayers());
          memset(MDataSeg[i],0,Modules[i]->szDataSeg + 
              ( Modules[i]->szMon * sizeof(MonMem) +
                Modules[i]->szItm * sizeof(ItemMem) +
                Modules[i]->szEff * sizeof(EffMem) +
                Modules[i]->szReg * sizeof(RegMem) )
              * NumPlayers());
        } 

    SetFlavors();
    Silence = 1 ; 

    T1->Write("Generating dungeon ...\n");
    T1->Update();
      
    dID = FIND("The Goblin Caves");
    if (!dID)
      Error("Can't load the default dungeon!");
    

    for (i=1;i!=11;i++)
      {
        T1->Write(0,i+10,Format("Dungeon Level %d...\n",i));
        mp = GetDungeonMap(dID,i,pp);
        for(j=0;mp->Things[j];j++)
          if (oThing(mp->Things[j])->isMonster())
            {
              Monster *mn = (Monster*)oThing(mp->Things[j]);
              for(k=0;FavEnemies[k];k++)
                if (mn->isMType(FavEnemies[k]))
                  num[FavEnemies[k]]++;
            }
        T1->SetWin(WIN_SCREEN);
        T1->Color(WHITE);
      }

    for (i=0,j=0;FavEnemies[i];i++)
      j += num[FavEnemies[i]];
    j /= i;

    T1->Write(0,25,"Done.");
    T1->GetCharRaw();

    T1->Clear();
    
    T1->Write("int16 MonGroupRarities[] = {\n");
    for (i=0;FavEnemies[i];i++)
      T1->Write(Format("  %15s, %s, /* %d */\n",
        Lookup(MA_CONSTNAMES,FavEnemies[i]),
        num[FavEnemies[i]] >= j*4 ? "MR_VCOMMON  " :
        num[FavEnemies[i]] >= j*2 ? "MR_COMMON   " :
        num[FavEnemies[i]] >= j   ? "MR_UNCOMMON " :
        num[FavEnemies[i]] >= j/2 ? "MR_RARE     " :
        num[FavEnemies[i]] >= j*4 ? "MR_VRARE    " :
                                    "MR_XRARE    ",
        num[FavEnemies[i]]));
    T1->Write("  0, 0 };");

    T1->GetCharRaw();
    Cleanup();
  } 
  
String & ItemNameFromEffect(rID eID)
  {
    String n, base; int16 i;
    if (TEFF(eID)->HasFlag(EF_NAMEONLY))
      return *tmpstr(NAME(eID));
      
    if (TEFF(eID)->ef.aval == AR_POISON)
      return *tmpstr(NAME(eID));
      
    base = "Item";
    for (i=0;DungeonItems[i].Type;i++)
      if (DungeonItems[i].Source && DungeonItems[i].Prototype)
        if (TEFF(eID)->HasSource(DungeonItems[i].Source))
          base = Capitalize(DungeonItems[i].Prototype);
        
    if (TEFF(eID)->GetConst(BASE_ITEM))
      base = Capitalize(NAME(
        TEFF(eID)->GetConst(BASE_ITEM)));
    
    if (TEFF(eID)->HasFlag(EF_PROPER))
      n = SC("The ") + base + SC(" '") +
            SC(NAME(eID)) + SC("'");
    else if (TEFF(eID)->HasFlag(EF_NAMEFIRST))
      n = SC(NAME(eID)) + SC(" ") + base;
    else if (TEFF(eID)->HasFlag(EF_POSTFIX))
      n = Capitalize(base + SC(", ") + SC(NAME(eID)),true);
    else
      n = Capitalize(base) + SC(" of ") + SC(NAME(eID));
      
    return *tmpstr(n);
  }
  
int StringCompare(const void *a, const void *b)
  {
    String *aa = ((String*)a);
    String *bb = ((String*)b);
    String A, B;
    A = aa->Left(3) + aa->Right(aa->GetLength() - 16);
    B = bb->Left(3) + bb->Right(bb->GetLength() - 16);
    
    return stricmp(A,B);
  }

void Game::ListItemsByLevel()
  {
    int total_resources; 
    total_resources = 0;
    int i,ri,c,q,j, t; 
    String *list;
    
    int16 IType[] = { AI_RING, AI_ROD, AI_STAFF, AI_WAND,
                      AI_WEAPON, AI_CLOAK, AI_BOOTS, AI_GAUNTLETS,
                      AI_STONE, AI_BRACERS, AI_EYES, AI_AMULET,
                      AI_GIRDLE, AI_HELM, AI_HEADBAND, AI_HORN,
                      AI_WONDER, 0 };
    
    theGame->LoadModules();

    for (q=0;theGame->Modules[q];q++) {
      Module * m = theGame->Modules[q];
      total_resources += m->NumResources(); 
    }
    
    rID *r ; 
    r = (rID *)calloc(sizeof(*r),total_resources);
    ri = 0;
    

    for (q=0;theGame->Modules[q];q++) {
      Module * m = theGame->Modules[q];
      for (i=0; i<m->NumResources(); i++) 
        r[ri++] = i + ((q+1) * 0x01000000);
      }
      
    list = new String[total_resources + 30];

     String full;
    
    for (t=0;IType[t];t++)
      {
        for (i=0,c=0;i!=total_resources;i++)
          if (RES(r[i])->Type == T_TEFFECT)
            {
              if (TEFF(r[i])->Level == 0)
                continue;
            
              TEffect *te = TEFF(r[i]);
              for (j=0;DungeonItems[j].Type;j++)
                if (DungeonItems[j].Source)
                  if (te->HasSource(DungeonItems[j].Source))
                    goto IsAnItem;
              
              /* It's a spell or special ability; skip it. */
              continue;
              
              IsAnItem:
              
              if (!te->HasSource((int8)IType[t]))
                continue;
              
              if (IType[t] == AI_WAND)               
                list[c] = Format("  [%2d/%2d/%2d/%2d/%2d] %s\n",
                    max(1,LevelAdjust(te->Level,0,1)-2),
                    max(1,LevelAdjust(te->Level,0,2)-2),
                    max(1,LevelAdjust(te->Level,0,3)-2),
                    max(1,LevelAdjust(te->Level,0,4)-2),
                    max(1,LevelAdjust(te->Level,0,5)-2),
                    (const char*)ItemNameFromEffect(r[i]) );
              else
                list[c] = Format("  [%2d/%2d/%2d/%2d/%2d] %s\n",
                    max(1,LevelAdjust(te->Level,0,1)),
                    max(1,LevelAdjust(te->Level,0,2)),
                    max(1,LevelAdjust(te->Level,0,3)),
                    max(1,LevelAdjust(te->Level,0,4)),
                    max(1,LevelAdjust(te->Level,0,5)),
                    (const char*)ItemNameFromEffect(r[i]) );

              c++;
            }  

      
      qsort(list,c,sizeof(String),StringCompare);
      
      full += Format("%c%s:%c\n", -SKYBLUE, Lookup(AI_CONSTNAMES, IType[t]), -GREY);
      
      for (i=0;i!=c;i++)
        full += list[i];
      }

    T1->Box(WIN_SCREEN,BOX_WIDEBOX,YELLOW,GREY,full);

    String path = T1->IncursionDirectory + "/notes/itemlist.txt";

    FILE * fp;
    fp = fopen((const char *)path,"wt");
    fwrite(((const char*)full),strlen((const char*)full),1,fp);
    fclose(fp);
    
    theGame->Cleanup();
          
  }
    
    
extern void TestEncounterGen(Term *t);

bool g_titleLogoActive = false;

void Game::StartMenu() {                                      
    int16 i;

Redraw:
    do {
        g_titleLogoActive = true;
        T1->SetMode(MO_SPLASH);
        T1->Title();
        T1->LOption("Create a New Character",0);
        T1->LOption("Restore a Saved Game",1);
        T1->LOption("Reincarnate a Character",9);
        T1->LOption("Recover a Crashed Game",8);
        T1->LOption("Change System Options",4);
        /* T1->LOption("View the Scoreboard",5); */
        T1->LOption("Read the Introduction",6);
        T1->LOption("General Help",2);
        T1->LOption("Quit Incursion Completely",7);
#ifdef DEBUG
        T1->LOption("(Debugging Commands)",99);
#endif
        i = (int16)T1->LMenu(MENU_2COLS|MENU_REDRAW,"-- Initial Choices -- ",WIN_CUSTOM);
        g_titleLogoActive = false;
        T1->SetWin(WIN_SCREEN);
        T1->Clear();
        T1->Update();
        switch (i) {
        case 99:
            T1->LOption("Monster Evaluation",2);
            T1->LOption("Check Module Consistency",1);
            T1->LOption("Weapon Evaluation",3);
            T1->LOption("Name of Resource ID",4);
            T1->LOption("CR Disambiguation",5);
            T1->LOption("Generate HTML Manual",6);
            T1->LOption("Generate Rarity Table", 7);
            T1->LOption("List Items by Level",8);
            T1->LOption("Test New Encounter Gen",9);
            T1->LOption("Generate Encounter Stats",10);

            switch(T1->LMenu(MENU_2COLS|MENU_ESC|MENU_REDRAW,"-- Debugging Commands -- ",WIN_CUSTOM)) {
            case 1: CheckConsistency(); break; 
            case 2: MonsterEvaluation(); break; 
            case 5: MonsterEvaluationCR(); break; 
            case 3: WeaponEvaluation(); break; 
            case 4: {
                //T1->Scour("Incursion.Exe",true);
                if (!LoadModules())
                    break;
                T1->SetWin(WIN_INPUT);
                T1->Color(YELLOW);
                T1->Write(0,0,"Enter decimal Resource ID: ");
                T1->Color(MAGENTA);
                T1->ReadLine();
                T1->Clear();
                rID xID = atoi(T1->GetTypedString());
                T1->Box(NAME(xID));
                }
                break; 
            case 6: WriteHTMLHelp(); break;
            case 7: GenerateRarityTable(); break;
            case 8: ListItemsByLevel(); break;
            case 9:
                theGame->LoadModules();
                TestEncounterGen(T1); 
                theGame->Cleanup();
                break;
            case 10:
                theGame->LoadModules();
                Map *m;
                m = new Map();
                m->GenEncounterStats(T1);
                delete m;
                theGame->Cleanup();
            case -2:
                goto Redraw;
            } 
            break;
        case 0:
            if (!LoadModules())
                break;

#if 0
            for(i=0;i!=theGame->Modules[0]->szTem;i++)
            for(j=0;j!=6;j++)
	            if (theGame->Modules[0]->QTem[i].NewAttk[j].u.a.Dmg.Number == -52)
		            Error("-52 found!");
#endif

            NewGame(0,false);
            if (m[0] && p[0])
                Play();
            Cleanup();
            break;
        case 9:
            if (!LoadModules())
                break;
            NewGame(0,true);
            if (m[0] && p[0])
                Play();
            Cleanup();
            break; 
        case 1:
            if (!LoadGame(false))
                break;
            Play();
            Cleanup();
            break;
        case 8:
            if (!LoadGame(true))
                break;
            Play();
            Cleanup();
            break;
        case 6:
            if (!LoadModules())
                break;
            T1->HelpTopic("help::intro");
            Cleanup();
            break;
        case 2:
            if (!LoadModules())
                break;
            T1->SetWin(WIN_SCREEN);
            T1->Clear();
            T1->HelpTopic(NULL);
            Cleanup();
            break;
        case 4:
            T1->SetWin(WIN_SCREEN);
            T1->Clear();
            if (!LoadModules())
                break;
            T1->OptionManager();
            Cleanup();
            break;
        case 7:
            goto Quit;
        case -2:
            goto Redraw;
        default:
            T1->Message("Not implemented yet.");
            break;
        }
    } while(1);

Quit:
    Cleanup();
}

/* upstream: base-code defect, the fix is ours. The epitaph below read
   REQUISCANT IN PACE, and there is no such Latin word. The phrase R.I.P.
   abbreviates is "requiescat in pace" -- singular, because a gravestone
   belongs to one person -- and the plural is "requiescant". Either spelling
   keeps the 'e' this one dropped. Singular was chosen: the stone names one
   character, and Player::Gravestone() below writes his own name into it.
   It is upstream's because a misspelt word inside a string literal reads the
   same on Win32, with the original typedefs, on the upstream compiler; nothing
   here depends on platform, compiler or type width. It came in with 7b8504a,
   "Fixed v0.6.5B source as provided by Julian", which is Julian's code as
   Richard Tew received it, and every player who dies sees it.
   REQUISCANT and REQUIESCAT are both ten characters, so no column moves and
   no other line of the drawing changes. Tier Observed -- the same session
   (tools/keys/gravestone.keys, seed 11, tools/gates/Options.Dat) dumped
   "REQUISCANT IN PACE," before the fix and "REQUIESCAT IN PACE," after, both
   at screen column 14; tools/check_gravestone.sh. Tracking inc-r6z. Not sent
   to rmtew. */
const char* GravestoneImage =
"                                             \n\
                                              \n\
                                              \n\
            -----------------------           \n\
           /                       \\         \n\
          /                         \\        \n\
         /                           \\       \n\
        /                             \\      \n\
       /                               \\     \n\
      |                                 |     \n\
      |       <8>REQUIESCAT IN PACE,<7>       |     \n\
      |                                 |     \n\
      |                                 |     \n\
      |                                 |     \n\
      |               <8>A<7>                 |     \n\
      |                                 |     \n\
      |                                 |     \n\
      |                                 |     \n\
      |          <8>WAS KILLED BY<7>          |     \n\
      |                                 |     \n\
      |                                 |     \n\
      |                                 |     \n\
      |             <8>ON THE<7>              |     \n\
      |                                 |     \n\
      |                                 |     \n\
      |                                 |     \n\
      |                                 |     \n\
      |                                 |     \n\
      |                                 |<6>..<7>   \n\
  <2>~~~~<7>|                                 |<2>~~~~~<7>\n\
    <2>~~~~~<6>....<2>~~~~<8>--<2>~~~<8>--<2>~~~<6>\
...<2>~~~<6>..<2>~~~~<6>....<7>   \n";
void Player::Gravestone()
  {
    String DumpFile;
    char buff[40], ch = 'g';
    MyTerm->SetMode(MO_SPLASH);

    theGame->GetPlayer(0)->StoreLevelStats((uint8)m->Depth);

    TouchGallery(false);

    if (VictoryFlag) {
      MyTerm->SetWin(WIN_SCREEN);
      MyTerm->Clear();
      MyTerm->Box(XPrint("_______________<12>*** YOU HAVE WON ***<7>"
        "\n__Congratulations! You have successfully slain the goblin "
        "king and and lived to tell about it! This is the end of "
        "<5>Incursion: Halls of the Goblin King<7>, "
        "but don't despair; more adventures await! Assault is only the "
        "preview teaser-game for the roguelike epic, <5>Incursion: "
        "Return of the Forsaken<7>, due out sometime in 2011."));
      }

    for (int i=0; i<=9999; i++) {
      String filespec;

      filespec = Format("%s/dump%04d.txt",(const char*)MyTerm->LogSubDir(),i);

      FILE * fp = fopen(filespec,"rt");
      if (fp) { 
        fclose(fp);
      } else {
        filespec = Format("dump%04d",i);
        MyTerm->DumpCharacter(filespec); 
        break; 
      } 
    } 

    do {
      switch (ch) {
        case 'v':
          /* ww: you should be able to review the messages when you die:
           * sometimes that's the only way to see what killed you! */
          MyTerm->ShowMessages();
          /* intentional fall-through, otherwise it looks bad */
        case 'g':
          MyTerm->SetWin(WIN_SCREEN); MyTerm->Clear();
          MyTerm->Color(WHITE);
          MyTerm->Write(0,0,XPrint(GravestoneImage));
          MyTerm->Write(23-strlen(Named)/2,12,Named);
          if (TotalLevel() >= 5)
            sprintf(buff,"Journeyman %s",NAME(ClassID[0]));
          else
            sprintf(buff,"Novice %s",NAME(ClassID[0]));
          MyTerm->Write(23-strlen(buff)/2,16,buff);
          if (!GraveText.GetLength())
            GraveText = "causes unknown";
          GraveText = GraveText.Left(30);
          MyTerm->Write((int16)(23-GraveText.GetLength()/2),20,GraveText);
          /* upstream: base-code defect, the fix is ours. The line below read
             sprintf(buff,"12th of Suntide"), a constant, so every character who
             ever died was buried on the same day whatever turn killed him, and
             the 'g' case above is on the path of every death.
             It is upstream's because a hardcoded string literal prints the same
             on Win32, with the original typedefs, on the upstream compiler;
             nothing here depends on platform, compiler or type width, and the
             constant is wrong on every one of them. git blame puts it in
             7b8504a, "Fixed v0.6.5B source as provided by Julian", which is
             Julian's code as Richard Tew received it.
             Tier Observed -- seed 11, tools/keys/gravestone.keys, under
             tools/gates/Options.Dat: the character dies on turn 198067, and the
             dumped death screen read "12th of Suntide" before this change and
             "1st of Suntide" after it, with diff reporting that one line and no
             other. 198067/432000 is day 0, which is the 1st of Suntide.
             tools/check_gravestone.sh now derives the date from the turn the
             dump reports rather than recording what a run printed.
             Tracking inc-pg5. Not sent to rmtew.
             The date was always reachable: TextTerm::ShowTime() (src/Term.cpp)
             derives one from theGame->GetTurn(), and only its function-local
             month table stopped this site sharing it. That table is now
             MonthNames (src/Tables.cpp) and the arithmetic is now GameDate()
             (src/Term.cpp), which both readers call, so they cannot drift.
             GetTurn() here is one turn past the killing blow -- the play loop
             at the top of this file increments Turn once before it breaks out
             on F_DELETE -- which is a fifth of an in-game second and cannot
             change the day except at the exact stroke of midnight.
             The drawing does not move: the date is centred by the same
             23-length/2 rule the name, the class and the killer already use. */
          { String Died = GameDate(theGame->GetTurn());
            MyTerm->Write((int16)(23-Died.GetLength()/2),24,Died); }
          if (VictoryFlag) {
            MyTerm->Color(PURPLE);
            MyTerm->Write(7,27,"* * * A TRUE HERO OF LEGEND * * *");
            MyTerm->Color(GREY);
            }
          //MyTerm->Write(0,35,"Guild Rankings:\n  None");
          //MyTerm->Write(0,38,"Quests Completed:\n  None");
          //MyTerm->Write(0,41,"Artifacts Handled:\n  None");
         break;
        case 'q':
          MyTerm->Clear();
          MyTerm->SetWin(WIN_SCREEN);
          MyTerm->CursorOn();
          MyTerm->GotoXY(0,0);
          MyTerm->ShutDown();
          exit(0);
         break;
        case 'm':
          return;
        case 's':
          MyTerm->Clear();
          /* theGame->Scoreboard(MyTerm); */
         break;
        case 'd':
          MyTerm->GotoXY(0,MyTerm->WinSizeY()-1); 
          MyTerm->Color(YELLOW);
          MyTerm->Write("Filename:                                                             ");
          MyTerm->GotoXY(10,MyTerm->WinSizeY()-1);
          MyTerm->ReadLine();

          MyTerm->DumpCharacter(SC(MyTerm->GetTypedString())); 
         break;
        }
         
      {
        const char *choices = "dvmqs";
        int16 sel = 2, gch, i;
        String cd;
        /* Let controllers navigate this end-game prompt with arrows and Enter.
           inc-es62. */
        for (;;)
          {
            cd = "";
            for (i = 0; i != 5; i++)
              cd += Format("<%d>%c", i == sel ? WHITE : MAGENTA,
                           i == sel ? toupper(choices[i]) : choices[i]);
            MyTerm->Write(0,MyTerm->WinSizeY()-1,XPrint(Format(
              "<%d>Dump character, reView Messages, Main menu, Quit or Scoreboard? [%s<%d>%c%c] ",
              MAGENTA,(const char*)cd,MAGENTA,24,25)));
            MyTerm->CursorOn();
            gch = MyTerm->GetCharRaw();
            if (gch == KY_UP || gch == KY_LEFT)
              { sel = (int16)((sel + 4) % 5); continue; }
            if (gch == KY_DOWN || gch == KY_RIGHT)
              { sel = (int16)((sel + 1) % 5); continue; }
            if (gch == KY_ENTER)
              { ch = choices[sel]; break; }
            if (gch < 200 && strchr(choices,(char)gch))
              { ch = (char)gch; break; }
          }
        MyTerm->CursorOff();
      }
    }
    while(1);
  }

#ifdef BUILD_SPELL_LIST

// What this writes is IncursionScript resource text, not plain prose: the body
// it opens below is a quoted Text block, and the resource compiler reads the
// two characters \n inside that block as a line break. So the file must receive
// a literal backslash-n, which is why the format string says \\n\\n. The port's
// backslash-to-forward-slash sweep once read those as paths and wrote /n/n,
// which is no escape at all and would have appeared verbatim in every spell
// entry. Restored to what upstream shipped. Nothing here has run since: the
// block is behind BUILD_SPELL_LIST, which src/Main.cpp:63 leaves commented out.
void BuildSpellList()
  {
    FILE *f1, *f2, *f3; int32 i;
    TEffect *te;
    //T1->Scour("Incursion.Exe",true);
    if (!theGame->LoadModules())
      return;
    f1 = fopen("sp_list1.txt","wt");
    //f2 = fopen("sp_list2.txt");
    //f3 = fopen("sp_list3.txt");

    fprintf(f1,"Text \"help::arcane spells\"\n  { \"\n");
    for(i=0;i!=theGame->LastSpell();i++)
      {
        te = TEFF(theGame->SpellID(i));
        if (!te->HasSource(AI_WIZARDRY))
          continue;
        fprintf(f1,"\n\n      \\n\\n\n      <7>%s (<1>",NAME(theGame->SpellID(i)));
        if (te->Schools & SC_ABJ)
          fprintf(f1,"Abjuration");
        if (te->Schools & SC_ARC)
          fprintf(f1,"Arcana");
        if (te->Schools & SC_DIV)
          fprintf(f1,"Divination");
        if (te->Schools & SC_ENC)
          fprintf(f1,"Enchantment");
        if (te->Schools & SC_EVO)
          fprintf(f1,"Evocation");
        if (te->Schools & SC_ILL)
          fprintf(f1,"Illusion");
        if (te->Schools & SC_THA)
          fprintf(f1,"Thaumaturgy");
        if (te->Schools & SC_NEC)
          fprintf(f1,"Necromancy");
        if (te->Schools & SC_WEA)
          fprintf(f1,"Weavecraft");
        fprintf(f1," <9>%d<7>)\\n\n      __<2>",te->Level);
        fprintf(f1,DESC(theGame->SpellID(i)));
      }
    fprintf(f1,"\"; }\n\n");

    fprintf(f1,"Text \"help::divine spells\"\n  { \"\n");
    for(i=0;i!=theGame->LastSpell();i++)
      {
        te = TEFF(theGame->SpellID(i));
        if (!te->HasSource(AI_THEURGY))
          continue;
        fprintf(f1,"\n\n      \\n\\n\n      <7>%s (<1>",NAME(theGame->SpellID(i)));
        if (te->Schools & SC_ABJ)
          fprintf(f1,"Abjuration");
        if (te->Schools & SC_ARC)
          fprintf(f1,"Arcana");
        if (te->Schools & SC_DIV)
          fprintf(f1,"Divination");
        if (te->Schools & SC_ENC)
          fprintf(f1,"Enchantment");
        if (te->Schools & SC_EVO)
          fprintf(f1,"Evocation");
        if (te->Schools & SC_ILL)
          fprintf(f1,"Illusion");
        if (te->Schools & SC_THA)
          fprintf(f1,"Thaumaturgy");
        if (te->Schools & SC_NEC)
          fprintf(f1,"Necromancy");
        if (te->Schools & SC_WEA)
          fprintf(f1,"Weavecraft");
        fprintf(f1," <9>%d<7>)\\n\n      __<2>",te->Level);
        fprintf(f1,DESC(theGame->SpellID(i)));
      }
    fprintf(f1,"\"; }\n\n");

    fprintf(f1,"Text \"help::druid spells\"\n  { \"\n");
    for(i=0;i!=theGame->LastSpell();i++)
      {
        te = TEFF(theGame->SpellID(i));
        if (!te->HasSource(AI_DRUIDIC))
          continue;
        fprintf(f1,"\n\n      \\n\\n\n      <7>%s (<1>",NAME(theGame->SpellID(i)));
        if (te->Schools & SC_ABJ)
          fprintf(f1,"Abjuration");
        if (te->Schools & SC_ARC)
          fprintf(f1,"Arcana");
        if (te->Schools & SC_DIV)
          fprintf(f1,"Divination");
        if (te->Schools & SC_ENC)
          fprintf(f1,"Enchantment");
        if (te->Schools & SC_EVO)
          fprintf(f1,"Evocation");
        if (te->Schools & SC_ILL)
          fprintf(f1,"Illusion");
        if (te->Schools & SC_THA)
          fprintf(f1,"Thaumaturgy");
        if (te->Schools & SC_NEC)
          fprintf(f1,"Necromancy");
        if (te->Schools & SC_WEA)
          fprintf(f1,"Weavecraft");
        fprintf(f1," <9>%d<7>)\\n\n      __<2>",te->Level);
        fprintf(f1,DESC(theGame->SpellID(i)));
      }
    fprintf(f1,"\"; }\n\n");


    fclose(f1);
  }

#endif
