/* See the Incursion LICENSE file for copyright information.

     This file contains class definitions for LocationInfo,
   Field, Overlay, Map, Status and Thing. 
*/


#ifdef INCURSION_OOB_PROBE
/* Diagnostic only, for bead inc-5xn and upstream issue #40. Defined in
   src/Display.cpp. Counts every out-of-bounds Map::At() by the call stack that
   made it, so the callers can be named instead of inferred from the one stack
   the error log keeps per message. Delete with the Display.cpp block. */
extern void OobProbeAtCensus(int x, int y, int sizeX, int sizeY);
#endif

class Map;
class Thing;
#ifdef INCURSION_OPENXY_PROBE
void OpenXYProbe(Map *, Thing *, int);
#endif
class Creature;
class Character;
class Player;
class Monster;
class NPC;
class Item;
class Term;
class TextTerm;
class VMachine;
class Magic;
#ifdef WIN32
//STRUCTLIST(Thing);
#endif
extern int8 MapMakerMode;

struct LocationInfo
  {
    uint32 Glyph;
	unsigned int Region      :8;
    unsigned int Terrain     :8;
    unsigned int Opaque      :1;   // Opaque (from map)
    unsigned int Obscure     :1;   // foggy
	  unsigned int Lit         :1;
    unsigned int Bright      :1;
	  unsigned int Solid       :1;
    unsigned int Shade       :1;   // Shade by presence of light
    unsigned int hasField    :1;
    unsigned int Dark        :1;   // Magical Darkness
    unsigned int mLight      :1;   // Magical Light
    unsigned int mTerrain    :1;   // Magical Terrain (for Dispel)
    unsigned int cOpaque     :1;   // Opaque (figured in game)
    unsigned int Special     :1;   // Special Terrain
    unsigned int isWall      :1;   // For monster pathfinding
    unsigned int isVault     :1;   // Scrying, Teleport, Dun Design
    unsigned int isSkylight  :1;   
    unsigned int mObscure    :1;   
	  unsigned int Visibility  :16;
	  uint32       Memory;
    hObj         Contents;
  };

/* v1 packed tile (docs/SAVE-SCHEMA-SPEC.md §map grid). 8 bytes, fixed:
   byte 0: Region        byte 1: Terrain     (8-bit TerraList indices)
   bytes 2-3, little-endian, bit 0 first, DECLARATION ORDER of the flag
   bitfields: Opaque, Obscure, Lit, Bright, Solid, Shade, hasField, Dark,
   mLight, mTerrain, cOpaque, Special, isWall, isVault, isSkylight, mObscure
   bytes 4-5: Visibility (16 bits)   bytes 6-7: reserved, write 0
   Glyph, Memory and Contents travel as sibling blobs in the grid record;
   they are not part of this element. Append new flags to the reserved
   bytes; never renumber a bit. */
static_assert(sizeof(LocationInfo) == 20,
    "LocationInfo changed size: a member was added, removed or resized. "
    "Extend the packed layout into the reserved bytes and re-verify the "
    "pack/unpack loops deliberately. (This assert only sees SIZE changes; "
    "a new :1 flag in the spare flag bits keeps sizeof at 20 and is caught "
    "only by the DEBUG grid probe's fill list -- add the flag there too.)");
/* offsetof lives in <cstddef>. Apple's libc++ drags it in transitively and
   libstdc++ does not, so the asserts below compiled on macOS and failed on
   the first Linux build. */
#include <cstddef>
static_assert(offsetof(LocationInfo, Glyph) == 0 &&
              offsetof(LocationInfo, Memory) == 12 &&
              offsetof(LocationInfo, Contents) == 16,
    "LocationInfo members moved: re-verify the packed layout and the "
    "pack/unpack loops.");

extern Tile* MapLetterArray[127];

#define VI_VISIBLE  1
#define VI_DEFINED  2
#define VI_EXTERIOR 4
#define VI_TORCHED  8  /* lit by mobile light source */

struct Field
  {
    rID eID;
    uint32 FType;
    Glyph Image;
    uint8 cx,cy, rad;
    int16 Dur;
    hObj Creator;
    hObj Next;
    int8 Color;
    bool inArea(int16 x,int16 y)
      { return dist(x,y,cx,cy) <= rad; }
    bool Affects(Thing *t);
    uint8 FieldDC();
    /* v1 per-element field list (src/SaveV1.cpp): eID is an rID and must go
       through the name table, so this struct can never travel as raw POD. */
    void FieldsV1(Registry &r);
  };

/* Declared here, before any use, so no TU ever instantiates the generic
   raw-POD FieldsV1 for an element type that carries rIDs. Definitions in
   src/SaveV1.cpp. */
template<> void Array<Field,10,5>::FieldsV1(Registry &r);

class Term;
struct RoomInfo;

class Overlay
	{
		private:
			int16 GlyphX[MAX_OVERLAY_GLYPHS];
			int16 GlyphY[MAX_OVERLAY_GLYPHS];
			Glyph GlyphImage[MAX_OVERLAY_GLYPHS];
			int16 GlyphCount;
			static_assert(MAX_OVERLAY_GLYPHS <= 32767,
			  "GlyphCount is an int16 and travels as K_I16; MAX_OVERLAY_GLYPHS may not pass 32767");
			hObj m;
		public:
			Overlay(hObj _m) { Active=false;m=_m; }
      Overlay() {}
			bool Active;
			void Activate();
			void DeActivate();
			void AddGlyph(int16 x,int16 y,Glyph g);
			void RemoveGlyph(int16 x,int16 y);
			void RemoveGlyph(int16 n);
      bool IsGlyphAt(int16 x, int16 y);

			void ShowGlyphs();
			friend class Map;
			friend class Registry;   /* -schematest and -schemaload (src/SaveV1.cpp) read the glyph arrays */
	};

struct MTerrain 
  {
    uint8 x,y;
    uint8 old;
    uint8 pri;
    int16 key;
  };

struct TerraRecord
  {
    int16 key;
    int16 Duration;
    int8  SaveDC;
    int8  DType;
    Dice  pval;
    rID   eID;
    hObj  Creator;      // ww: if a wall of fire burns something to death,
                        // who gets the XP?
    /* v1 per-element field list (src/SaveV1.cpp): eID is an rID and must go
       through the name table, so this struct can never travel as raw POD. */
    void FieldsV1(Registry &r);
  };

/* See the note above Array<Field,10,5>'s specialisation declaration. */
template<> void Array<TerraRecord,0,5>::FieldsV1(Registry &r);

struct EncMember
  {
    rID mID, tID, tID2, tID3,
        iID, pID, hmID, htID, htID2;
    uint16 Flags, Align; hObj hMon;
    int8 Part; int8 xxx; 
  };
  
#define MAX_ENC_MEMBERS  100

/* GetOpenXY's refusal, distinct from the solid corner (0,0).
   Precondition: (255,255) must not be an eligible open square. It holds for
   the shipped module -- LEVEL_SIZEX/Y default to 128 (src/Annot.cpp:485-486)
   and no dungeon in lib/ overrides them -- but it is data-driven, so a module
   declaring a map wider than 255 breaks it. OpenX/OpenY are uint8, so such a
   map already truncates every coordinate GetOpenXY returns; this sentinel
   neither causes that nor extends the API's range. tools/check_open_xy.sh
   tests the precondition at run time through the probe's `inband` counter. */
#define NO_OPEN_XY 0xFFFF

class Map: public Object
  {
   friend struct DumpPlanter;   /* src/Dump.cpp: INCURSION_PLANT sets a cell's terrain or region */
   friend class Magic;
   friend void Game::MonsterEvaluation(); 
   friend void Game::MonsterEvaluationCR(); 
   friend void Game::WeaponEvaluation(); 
	 private:
	 	int16 sizeX,sizeY;
    int16 nextAvailableTerraKey;
    bool inGenerate;

    LocationInfo *Grid; 
    static Fraction slope1, slope2, slope3, test;
    rID RegionList[256]; uint8 SpecialDepths[16];
    rID TerrainList[256]; int16 CurrThing;
    

    /* Stuff used during map generation */
	 	static int32 TotalCorridorLength;
    static int32 RoomsTouched[32];
    static int32 PanelsDrawn[32];
    static rID   RoomWeights[1024];
    static rID   CorridorWeights[1024];
    static rID   VaultWeights[1024];
    static rID   StreamWeights[1024];
    static uint8 OpenX[2048], OpenY[2048];
    static int16 OpenC;
    static uint16 Corners[32], nCorners;
    static uint16 Centers[16], nCenters;
    static Rect cPanel, cRoom;
    static uint32 Con[LAST_DUNCONST];
    static uint32 RM_Weights[RM_LAST*2];
    static uint32 RC_Weights[RC_LAST*2];
    static int8  panelsX, panelsY, disX, disY, mLuck;
    static uint8 *FloodArray, *FloodStack, *EmptyArray;
    static uint8 PlayerStartX, PlayerStartY;
    static bool IndividualRooms;

    /* Encounter Gen stuff */
    static EncMember EncMem[MAX_ENC_MEMBERS];
    static int16 cEncMem;
    static int32 uniformKey[50];
    static rID   uniformChoice[50];
    static int16 cUniform;
    
    /* Print Queues */
    int8 QueueStack[32], QueueSP;

   public:
    rID dID; int16 PercentSI;
    bool inDaysPassed;
    int16 Depth, Level, EnterX, EnterY;
    int8 SpecialsLevels[64]; int16 Day;
	 	Overlay ov;
    NArray<hObj,1000,10> Things;
    // ww: I'm so tempted to put a canary word here --
    // it really looks like something is scribbling over
    // "Fields" ...
    OArray<Field,10,5> Fields;
    OArray<MTerrain,0,10>   TerraXY;
    OArray<TerraRecord,0,5> TerraList;
    NArray<uint16,20,20> TorchList;
    int16 FieldCount;
    hObj pl[4];
    int16 PlayerCount, BreedCount;
    int16 PreviousAuguries;
    /* Generic Class Functions */
	  Map();
    ~Map();
    virtual void Dump();
    virtual String & Name(int16 Flags=0);
    virtual String & Describe(Player *p);
    virtual void NotifyGone(hObj h);
		EvReturn Event(EventInfo &e);

    /* Basic Queries */
    const inline bool InBounds(int16 x,int16 y)
	     { return (x>=0) && (y>=0) && (x<sizeX) && (y<sizeY); }
	     
	  bool isGenerating() { return inGenerate; }
	     
		Glyph GlyphAt(int16 x,int16 y)
		  { return At(x,y).Glyph; }
		void SetAt(int16,int16,LocationInfo &);
		inline LocationInfo & At(int16 x,int16 y)
		  { ASSERT(InBounds(x,y));
        if (!InBounds(x,y))
          {
#ifdef INCURSION_OOB_PROBE
            OobProbeAtCensus(x,y,sizeX,sizeY);
#endif
            return Grid[0];
          }
        return Grid[y*sizeX + x]; }
		rID inline RegionAt(int16 x,int16 y)
		  { ASSERT(InBounds(x,y));
        if (!InBounds(x,y))
          return RegionList[At(0,0).Region];
        return RegionList[At(x,y).Region]; }
		rID inline TerrainAt(int16 x, int16 y)
      { ASSERT(InBounds(x,y));
        if (!InBounds(x,y))
          return TerrainList[At(0,0).Terrain];
        return TerrainList[At(x,y).Terrain]; }
    rID PTerrainAt(int16 x, int16 y, Creature * watcher);
    void TerrainDisbelief(int16 x, int16 y, Creature * watcher);
    uint32 inline FlagsAt(int16 x, int16 y)
      { ASSERT(InBounds(x,y));
        return 0; }
    bool   SolidAt(int16 x, int16 y);
    bool   TreeAt(int16 x, int16 y);
    bool   OpaqueAt(int16 x, int16 y);
    bool   ObscureAt(int16 x, int16 y);
    rID   StickyAt(int16 x, int16 y);
    bool besideWall(int16 x,int16 y);
    int16 SizeX() { return sizeX; }
		int16 SizeY() { return sizeY; }
    Thing* GetAt(int16 x, int16 y, int16 t, bool first);
    
    Creature* FCreatureAt(int16 x, int16 y) 
      { return (Creature*)GetAt(x,y,T_CREATURE,true); }
    Creature* NCreatureAt(int16 x, int16 y) 
      { return (Creature*)GetAt(x,y,T_CREATURE,false); }
    bool      MCreatureAt(int16 x, int16 y) 
      { GetAt(x,y,T_CREATURE,true);
        return GetAt(x,y,T_CREATURE,false) != NULL; }

    Trap* FTrapAt(int16 x, int16 y) 
      { return (Trap*)GetAt(x,y,T_TRAP,true); }
    Trap* NTrapAt(int16 x, int16 y) 
      { return (Trap*)GetAt(x,y,T_TRAP,false); }
    bool  MTrapAt(int16 x, int16 y) 
      { GetAt(x,y,T_TRAP,true);
        return GetAt(x,y,T_TRAP,false) != NULL; }

    Container* FChestAt(int16 x, int16 y) 
      { return (Container*)GetAt(x,y,T_CHEST,true); }
    Container* NChestAt(int16 x, int16 y) 
      { return (Container*)GetAt(x,y,T_CHEST,false); }
    bool       MChestAt(int16 x, int16 y) 
      { GetAt(x,y,T_CHEST,true);
        return GetAt(x,y,T_CHEST,false) != NULL; }

    Item* FItemAt(int16 x, int16 y) 
      { return (Item*)GetAt(x,y,T_ITEM,true); }
    Item* NItemAt(int16 x, int16 y) 
      { return (Item*)GetAt(x,y,T_ITEM,false); }
    bool  MItemAt(int16 x, int16 y) 
      { GetAt(x,y,T_ITEM,true);
        return GetAt(x,y,T_ITEM,false) != NULL; }

    Feature* FFeatureAt(int16 x, int16 y) 
      { return (Feature*)GetAt(x,y,T_FEATURE,true); }
    Feature* NFeatureAt(int16 x, int16 y) 
      { return (Feature*)GetAt(x,y,T_FEATURE,false); }
    bool     MFeatureAt(int16 x, int16 y) 
      { GetAt(x,y,T_FEATURE,true);
        return GetAt(x,y,T_FEATURE,false) != NULL; }

    Door* FDoorAt(int16 x, int16 y) 
      { return (Door*)GetAt(x,y,T_DOOR,true); }
    Door* NDoorAt(int16 x, int16 y) 
      { return (Door*)GetAt(x,y,T_DOOR,false); }
    bool  MDoorAt(int16 x, int16 y) 
      { GetAt(x,y,T_DOOR,true);
        return GetAt(x,y,T_DOOR,false) != NULL; }

    Thing* FirstAt(int16 x, int16 y) 
      { return (Thing*)GetAt(x,y,T_THING,true); }
    Thing* NextAt(int16 x, int16 y) 
      { return (Thing*)GetAt(x,y,T_THING,false); }
    bool   MultiAt(int16 x, int16 y) 
      { GetAt(x,y,T_CREATURE,true);
        return GetAt(x,y,T_CREATURE,false) != NULL; }
    bool  PileAt(int16 x, int16 y)
      { GetAt(x,y,T_ITEM,true);
        return GetAt(x,y,T_ITEM,false) != NULL; }
    
		bool   PMultiAt(int16 x, int16 y, Creature *POV);
    bool   OpenAt(int16 x,int16 y);
		Feature* KnownFeatureAt(int16 x,int16 y);
    bool   LightAt(int16 x, int16 y);
    bool   BrightAt(int16 x, int16 y);
    bool   FallAt(int16 x, int16 y);
    
    Thing* FirstThing()
      { CurrThing = 0; return oThing(Things[CurrThing]); }
    Thing* NextThing()
      { return oThing(Things[++CurrThing]); }

    /* Dungeon-Generation Functions */
    void WriteAt(Rect &r,int16 x, int16 y,rID terID,rID regID,int32 Pri, bool Force=false);
    void WriteBox(Rect &r,rID regID);
    void WriteRoom(Rect &r,rID regID);
    void WriteCircle(Rect &r, rID regID);
    void WriteWalls(Rect &r,rID regID);
    void WriteStreamer(Rect &r, uint8 sx, uint8 sy, Dir d, rID regID);
    void WriteLifeCave(Rect &r, rID regID);
    void WriteCastle(Rect &r, rID regID);
    void WriteRCavern(Rect &r, rID regID);
    void WriteOctagon(Rect &r,rID regID);
    void WriteDiamond(int16 x, int16 y, rID regID);
    void WriteDestroyed(Rect &r,rID regID);
    void WriteMaze(Rect &r,rID regID, int16 inset_count=0,...);
    void WriteCross(Rect &r, rID regID);
    void WriteMap(Rect &r,rID mID);
    void WriteBlobs(Rect &r, rID regID, rID bID);

    void LoadFixedMap(rID mID, int16 _Depth, Map *Above, int8 _Luck);
    void Generate(rID dunID, int16 Depth, Map *Above,int8 Luck, bool noNewChasm = false);
    void GeneratePrompt();
    void DrawPanel(uint8 x, uint8 y,rID regID=0);
    void PopulatePanel(Rect &r, uint16 extraFlags=0); /* HACKFIX */
    void FurnishArea(Rect &r);
    Monster* BuildMonster(rID mID, int16 x, int16 y); /* inc-w6t0 */
    rID CorpseMonID(); /* inc-w6t0: a statue's monster type at this depth */
    void LightPanel(Rect &r, rID regID);
    void PopulateChest(Container *c); 
    int16 isTorched(uint8 x, uint8 y, int16 t);
    void calcLight(Rect &r);
    uint16 Tunnel(uint8 sx, uint8 sy,uint8 dx, uint8 dy, 
                  uint8 TFlags, Dir StartDir,int8 TType);
    Dir  CorrectDir(int16 cx, int16 cy, int16 dx,int16 dy,Dir Curr);
    int32 FloodConnectA(int16 x, int16 y,int32 fCount);
    int32 FloodConnectB(int16 x, int16 y);
    void MakeDoor(uint8 x,uint8 y, rID fID);
    void MakeSecretDoor(uint8 x,uint8 y, rID fID);
    void SetGlyphAt(int16 x, int16 y, Glyph g)
      { if (GLYPH_ID_VALUE(g)) 
          At(x,y).Glyph &= GLYPH_ATTR_MASK;
        if (g & GLYPH_BACK_MASK)  
			At(x, y).Glyph &= (GLYPH_FORE_MASK | GLYPH_ID_MASK);
        if (g & GLYPH_FORE_MASK)  
			At(x, y).Glyph &= (GLYPH_BACK_MASK | GLYPH_ID_MASK);
        At(x,y).Glyph |= g; }

    bool FindOpenAreas(Rect r, rID regID=0, int16 Flags=0);
    void SetRegion(Rect r, rID regID);
    /* Returns x + y*256, or NO_OPEN_XY when no square is open. (0,0) cannot
       carry that meaning: it is a real square, and it is always solid rock. */
    uint16 GetOpenXY();

    /* inc-5caj: door-aware connectivity. PortalsConnected is the cheap,
       silent, read-only predicate -- Game::GetDungeonMap (src/Feature.cpp)
       polls it after Generate to decide whether to keep a level or
       regenerate it. RepairStrandedPortals is the corridor carve Generate
       itself runs, once, before the level is handed back. Both share the
       door-aware walk PortalReachProbe measures with; see src/MakeLev.cpp. */
    bool PortalsConnected();
    /* inc-2f085: is the stair at (x,y) in a chasm (on TF_FALL, or on a floor
       island the chasm cuts off)? AnyStairInChasm tests every up and down
       stair; Game::GetDungeonMap regenerates a level when it is true. */
    bool StairInChasm(int16 x, int16 y, int *reason = NULL, int32 *reached = NULL);
    bool AnyStairInChasm();
    void RepairStrandedPortals(int16 Depth);

    EvReturn thEnGen(rID xID, uint32 fl, int8 CR, uint16 enAlign);
    EvReturn thEnGenXY(rID xID, uint32 fl, int8 CR, uint16 enAlign, int16 x, int16 y);
    EvReturn thEnGenSummXY(rID xID, uint32 fl, int8 CR, uint16 enAlign, Creature* crea, int16 x, int16 y);
    EvReturn thEnGenMon(rID xID, rID mID, uint32 fl, int8 CR, uint16 enAlign);
    EvReturn thEnGenMonXY(rID xID, rID mID, uint32 fl, int8 CR, uint16 enAlign, int16 x, int16 y);
    EvReturn thEnGenMType(rID xID, int16 mt, uint32 fl, int8 CR, uint16 enAlign);
    EvReturn thEnGenMTypeXY(rID xID, int16 mt, uint32 fl, int8 CR, uint16 enAlign, int16 x, int16 y);
    EvReturn thEnGenMonSummXY(rID xID, rID mID, uint32 fl, int8 CR, uint16 enAlign, Creature *crea, int16 x, int16 y);
    EvReturn thEnGenMTypeSummXY(rID xID, int16 mt, uint32 fl, int8 CR, uint16 enAlign, Creature *crea, int16 x, int16 y)
      { return thEnGenMonSummXY(xID,mt,fl,CR,enAlign,crea,x,y); }
    EvReturn rtEnGen(EventInfo &e, rID xID, uint32 fl, int8 CR, uint16 enAlign);
    
    
    void  PlaceEncounter(int16 ex=0, int16 ey=0, Creature*creator=NULL); 
    Creature * GetEncounterCreature(int32 i);
    String & PrintEncounter();
    /* Vision Functions */
    bool LineOfSight(int16 sx, int16 sy, int16 tx, int16 ty, Creature *c);
    bool LineOfVisualSight(int16 sx, int16 sy, int16 tx, int16 ty, Creature *c);
    bool LineOfFire(int16 sx, int16 sy, int16 tx, int16 ty, Creature *c);
    bool LineOfLight(int16 sx, int16 sy, int16 tx, int16 ty);
    void VisionThing(int16 pn, Creature *c, bool do_clear);
    bool VisionPath(int8 pn, 
        const int16 sx, const int16 sy, 
        const int16 tx, const int16 ty, 
        Creature *c, const int16 SightRange, const int16 LightRAnge,
        const int16 ShadowRange, const int16 TrueRange = 0);
    bool BlindsightVisionPath(int8 pn, 
        const int16 sx, const int16 sy, 
        const int16 tx, const int16 ty, 
        Creature *c, const int16 BlindRange);
    bool MarkAsSeen(const int8 pn, const int16 lx, const int16 ly,
        const int16 dist, const int16 SightRange = 1, 
        const int16 LightRange = 1, const int16 ShadowOrBlindRange = 1,
        const int16 TrueRange = 0);
		void Update(int16 x,int16 y);
    void VUpdate(int16 x, int16 y);

    /* Field Functions */
    void UpdateFields();
    void NewField(int32 FType, int16 x, int16 y, uint8 rad,
      Glyph Img, int16 Dur = -1, rID eID = 0, Creature* Creator=NULL);
    void RemoveField(Field *);
    void RemoveEffField(rID eID);
    void RemoveFieldFrom(hObj h);
    void RemoveEffFieldFrom(rID eID, hObj h);
    EvReturn MoveField(Field *f, int16 x,int16 y, bool is_walk);
    inline bool FieldAt(int16 x,int16 y, uint32 FType = -1);
    inline Glyph FieldGlyph(int16 x,int16 y, Glyph og);
    bool DispelField(int16 x, int16 y, uint32 FType, rID eID, int16 clev);
		
    /* Message Queues */
    void SetQueue(int16 Queue);
    void UnsetQueue(int16 Queue); 
    void PrintQueue(int16 Queue);
    void EmptyQueue(int16 Queue);
    int16 QueueNum() { return QueueStack[QueueSP]; }

    /* Terraform Support */
    int8 GetTerraDC(int16 x,int16 y);
    Creature * GetTerraCreator(int16 x,int16 y);
    int8 GetTerraDType(int16 x,int16 y);
    Dice GetTerraDice(int16 x, int16 y);
    int16 GetTerraDmg(int16 x, int16 y);
    void RemoveTerra(int16 key);
    void RemoveTerraXY(int16 x,int16 y,rID xID=0);
    void UpdateTerra();
    void BurnFloorItems();   /* inc-3hklb: fire terrain burns the items lying on it */
    void WriteTerra(int16 x,int16 y,rID tID);

    void MakeNoiseXY(int16 x, int16 y, int16 radius); 

    /* Djikstra's Shortest Path Algorithm */
    void   PQInsert(uint16 Node, int16 Weight, int16 Breaks = 0);
    int32  PQPeekMin();
    bool   PQPopMin();
    /* outCost, when given, receives the total cost of the route found. It is
       written only when the function returns true. Callers that must compare
       two destinations need this; the path itself does not carry the cost.
       memonly, when true, floods over the player's map MEMORY only: a square
       the player has not seen is impassable. The default is the player's own
       travel (RunTo, travel), which must route on the player's memory. A
       monster's own route search passes memonly=false so it uses the real
       map; see Monster::SmartDirTo. */
    bool   ShortestPath(uint8 sx, uint8 sy, uint8 tx, uint8 ty,
                        Creature *c, int32 dangerFactor,
                        uint16 *ThePath = NULL, int32 *outCost = NULL,
                        bool memonly = true);
// family: path_flags internal
#define DF_ALL_SAFE             0
#define DF_IGNORE_TRAPS         1
#define DF_IGNORE_TERRAIN       2
/* A closed door that is neither locked nor secret counts as passable (the
   walker opens it). */
#define DF_OPEN_DOORS           4
/* inc-zm6li: the walker may route through a door it can only break down: a
   locked door when it also has DF_OPEN_DOORS, any closed door when it does not.
   ShortestPath minimises the number of such doors first, then the distance. */
#define DF_BASH_DOORS           8
// end family: path_flags

    uint16 PathPoint(int16 n);
    uint16 RunOver(uint8 x, uint8 y, bool memonly, Creature *c,
                   int32 dangerFactor, bool Incor, bool Meld,
                   bool isTarget = false, bool *breaks = NULL);

/* Why RunTo (src/Creature.cpp) refused a destination, so the overview-map 'R'
   command can name the cause instead of one catch-all line. See
   Map::RunToFailReason (src/Djikstra.cpp). */
#define RTF_NONE        0   /* no cause found -- fall back to the old message */
#define RTF_NOROUTE     1   /* no open corridor to the target at all */
#define RTF_UNEXPLORED  2   /* a corridor exists but crosses unremembered ground */
#define RTF_HOSTILE     3   /* a perceived hostile stands on every route */
#define RTF_DOOR        4   /* an impassable door blocks every route */
#define RTF_TOOSMALL    5   /* a region too small for the runner blocks every route */
    int    RunToFailReason(Creature *runner, int16 tx, int16 ty);

    /* Encounter Generation */
    EvReturn enGenerate(EventInfo &e);
    EvReturn enGenPart(EventInfo &e);
    EvReturn enBuildMon(EventInfo &e);
    EvReturn enSelectTemps(EventInfo &e);
    EvReturn enChooseMID(EventInfo &e);
    EvReturn enChooseTemp(EventInfo &e);
    EvReturn enGenMount(EventInfo &e);
    EvReturn enGenAlign(EventInfo &e);
    
    void  enUniformAdd(int32 key, rID choice);
    rID   enUniformGet(int32 key);
    void  enAddMon(EventInfo &e);
    void  enAddTemp(EventInfo &e, rID tID);
    void  enAddMountTemp(EventInfo &e, rID tID);
    void  enUndeadMount(EventInfo &e);
    void  enCalcCurrPartXCR(EventInfo &e);
    bool  enTemplateOk(EventInfo &e, rID tID, bool force=false);    
    void  enWarn(const char*msg,...);

    void GenEncounterStats(Term *t);

    /* Miscellaneous Stuff */
    bool Filled(int16 x,int16 y);
    void Load(rID mID);
    void RegisterPlayer(hObj h);
    /* inc-qhux: re-derive .Opaque from terrain for bare cells, healing walls
       that upstream generation left solid but see-through in a stored save. */
    void FixWallOpacity();
    /* This function updates the map when the player rests, adding new monsters and such. */
    void DaysPassed();
    void ResetImages();
    
    friend class Term;
    /* v1 only: the pack/unpack loops for the tag-672 grid record, called
       from the embed in the ARCHIVE_CLASS body below. Non-virtual, defined
       in src/SaveV1.cpp beside the packed-tile helpers it uses. */
    void GridFieldsV1(Registry &r);
    ARCHIVE_CLASS(Map,Object,r)
      /* v1 tags 672-767, in the declaration order of the members above --
         except Grid, whose tag is 672 by the plan's naming of "the tag-672
         grid line". Every static member of this class is generation scratch
         shared by all maps and is not part of the object; nothing here names
         one. Widths measured on arm64/LP64, 2026-08-24.

         LINE ORDER, not tag order, is replay order. The sizeX/sizeY lines
         MUST stay above the Grid line: on load the Grid line's size
         expression reads them when it runs (load-direction ordering,
         docs/superpowers/plans/2026-08-24-save-schema-v1.md wire format).
         And the Grid line MUST stay the first line that writes to the v0
         stream, followed by the five container lines in their old order --
         FIELD_BLOB and FIELD_OBJ take the legacy Block/Serialize branch on
         the v0 path, and reordering them would break every existing save.
         Every scalar macro is a no-op on the v0 path. */
      static_assert(sizeof(bool) == 1, "the staged bools travel as K_U8");
      int i;
      FIELD_I16("sizeX", sizeX);
      FIELD_I16("sizeY", sizeY);
      FIELD_I16("nextAvailableTerraKey", nextAvailableTerraKey);
      /* Bools staged through uint8s, as Character::isFallenPaladin is
         (inc/Creature.h): a byte off a crafted file is any of 256 values,
         and a bool holding one of the other 254 is undefined behaviour. */
      uint8 bGenerate = 0, bDaysPassed = 0, bOvActive = 0;
      if (isSave)
        {
          bGenerate   = inGenerate ? 1 : 0;
          bDaysPassed = inDaysPassed ? 1 : 0;
          bOvActive   = ov.Active ? 1 : 0;
        }
      FIELD_U8 ("bGenerate", bGenerate);    FIELD_SKIP(inGenerate);
      /* RegionList and TerrainList are rID arrays: per-element FIELD_RID
         inside an embed, never FIELD_ARRAY -- raw pool indices are exactly
         what the name table exists to replace. */
      r.V1EmbedBegin("RegionList", RegionList, sizeof(RegionList));
      for (i = 0; i != 256; i++)
        FIELD_RID_AT("RegionList", i, RegionList[i]);
      r.V1EmbedEnd();
      FIELD_ARRAY("SpecialDepths", SpecialDepths, sizeof(uint8), 16);
      r.V1EmbedBegin("TerrainList", TerrainList, sizeof(TerrainList));
      for (i = 0; i != 256; i++)
        FIELD_RID_AT("TerrainList", i, TerrainList[i]);
      r.V1EmbedEnd();
      FIELD_I16("CurrThing", CurrThing);
      FIELD_ARRAY("QueueStack", QueueStack, sizeof(int8), 32);
      FIELD_I8 ("QueueSP", QueueSP);
      FIELD_RID("dID", dID);
      FIELD_I16("PercentSI", PercentSI);
      FIELD_U8 ("bDaysPassed", bDaysPassed);  FIELD_SKIP(inDaysPassed);
      FIELD_I16("Depth", Depth);
      FIELD_I16("Level", Level);
      FIELD_I16("EnterX", EnterX);
      FIELD_I16("EnterY", EnterY);
      FIELD_ARRAY("SpecialsLevels", SpecialsLevels, sizeof(int8), 64);
      FIELD_I16("Day", Day);
      /* The overlay carries a handle (ov.m), so it cannot travel as one raw
         blob; the embed also takes the struct's interior padding with it.
         Map is a friend of Overlay, which is why this can sit here and not
         in a FieldsV1 of Overlay's own. */
      r.V1EmbedBegin("ov", &ov, sizeof(ov));
      FIELD_ARRAY("ov_GlyphX", ov.GlyphX, sizeof(int16), MAX_OVERLAY_GLYPHS);
      FIELD_ARRAY("ov_GlyphY", ov.GlyphY, sizeof(int16), MAX_OVERLAY_GLYPHS);
      FIELD_ARRAY("ov_GlyphImage", ov.GlyphImage, sizeof(Glyph), MAX_OVERLAY_GLYPHS);
      FIELD_I16("ov_GlyphCount", ov.GlyphCount);
      FIELD_H  ("ov_m", ov.m);
      FIELD_U8 ("bOvActive", bOvActive);      FIELD_SKIP(ov.Active);
      r.V1EmbedEnd();
      FIELD_I16("FieldCount", FieldCount);
      FIELD_H  ("pl#0", pl[0]);
      FIELD_H  ("pl#1", pl[1]);
      FIELD_H  ("pl#2", pl[2]);
      FIELD_H  ("pl#3", pl[3]);
      FIELD_I16("PlayerCount", PlayerCount);
      FIELD_I16("BreedCount", BreedCount);
      FIELD_I16("PreviousAuguries", PreviousAuguries);
      /* Bounds before the allocation-sizing use below: both dimensions just
         came off the file, and a negative one turns the Grid size expression
         into a huge size_t (file-fed impossible value: ECORRUPT, never
         clamp). */
      if (!isSave && r.V1Active())
        if (sizeX < 0 || sizeY < 0)
          throw ECORRUPT;
      /* The grid MUST NOT travel field-by-field (an 80x100 map would emit
         ~120,000 field records), and since SCHEMA_REV 1 it does not travel
         as one raw K_BLOB of LocationInfo either: the compiler owns the
         bitfield order and padding of that struct, and letting them reach
         the file was the layout defect being removed. Tag 672 is now a
         K_EMBED whose pack/unpack loops live in Map::GridFieldsV1
         (src/SaveV1.cpp); the packed 8-byte element is pinned by the
         comment and static_asserts beside LocationInfo above. Grid is a
         pointer member: the embed covers the pointer slot, and the
         pointed-to storage travels as the K_BLOBs inside the record. */
      if (r.V1Active())
        {
          r.V1EmbedBegin("Grid", &Grid, sizeof(Grid));
          GridFieldsV1(r);
          r.V1EmbedEnd();
        }
      else
        r.Block((void**)&Grid, sizeof(LocationInfo)*sizeX*sizeY);
      FIELD_OBJ("Things", Things);
      FIELD_OBJ("Fields", Fields);
      FIELD_OBJ("TerraXY", TerraXY);
      FIELD_OBJ("TerraList", TerraList);
      FIELD_OBJ("TorchList", TorchList);
      /* Load-direction fixups, below every field they read. V1Active()
         guards them because this body also runs on the v0 path, where the
         raw dump already carried the real bytes and the staging uint8s
         would still be 0. */
      if (!isSave && r.V1Active())
        {
          inGenerate   = bGenerate != 0;
          inDaysPassed = bDaysPassed != 0;
          ov.Active    = bOvActive != 0;
          /* A file that declares a non-empty grid must deliver one:
             Registry::V1Blob leaves a NULL pointer for an absent or empty
             blob record, and every At() would dereference it. */
          if (sizeX && sizeY && !Grid)
            throw ECORRUPT;
        }
    END_ARCHIVE


	};

extern Map* TheMainMap;

#define ADDED_SIZE      128

#define NO_STATI_ENTRY 0xFFFF

                                
void ReleaseHeldMana(const Status &s, Thing *holder); /* src/Status.cpp */

#define Stati_RemoveInline_(s, targ, logic) {             \
    Status sCopy = *s;                                    \
    targ->__Stati.Removed++;                              \
    s->Nature = 0; s->eID = 0; FixupBackrefs(&sCopy,targ);\
    s->h = NULL;                                          \
    logic;                                                \
    targ->StatiOff(sCopy);                                \
    ReleaseHeldMana(sCopy, targ);                         \
}

#define Stati_RemoveInline(s, targ)                    \
    Stati_RemoveInline_(s, targ, ;)

#define StatiIter(targ)                                \
  { Status *S; int16 __i; targ->__Stati.Nested++;      \
    ASSERT (targ->__Stati.Nested > 0);                 \
    for (__i=0,S=SN(0,targ);S;S=SN(++__i,targ)) {      \
      if (!S->Nature) continue;
    
#define StatiIterEnd(targ)                             \
      }                                                \
    ASSERT(targ->__Stati.Nested > 0);                  \
    targ->__Stati.Nested--;                            \
    if ((targ->__Stati.Removed ||                      \
         targ->__Stati.szAdded) &&                     \
          !targ->__Stati.Nested)                       \
      targ->_FixupStati();                             \
    }

#define StatiIter_IfNothingRemoved(targ)              \
    if (targ->__Stati.Removed == 0)

#define StatiIter_RemoveCurrent_(targ, _EV) {         \
    if (S->eID && S->Nature != HELD_MANA &&           \
        RES(S->eID)->Type == T_TEFFECT)               \
        targ->RemoveEffStati(S->eID, _EV);            \
    else                                              \
        Stati_RemoveInline(S, targ);                  \
}

#define StatiIter_RemoveCurrent(targ)                 \
    StatiIter_RemoveCurrent_(targ, EV_REMOVED)

#define StatiIter_DispelCurrent(targ)                 \
    StatiIter_RemoveCurrent_(targ, EV_DISPELLED)

#define StatiIter_ElapseCurrent(targ)                 \
    StatiIter_RemoveCurrent_(targ, EV_ELAPSED)

                                
#define is_adj(n) ((n) >= ADJUST && (n) <= ADJUST_LAST)


#define StatiIterNature(targ,n)                        \
  { Status *S; int16 __i, __c=0; targ->__Stati.Nested++; \
    if (targ->__Stati.Idx &&                           \
        targ->__Stati.Idx[(n)] != NO_STATI_ENTRY)      \
      for (__i=targ->__Stati.Idx[(n)];                 \
              __i<targ->__Stati.Last &&                \
              ((targ->__Stati.S[__i].Nature==n) ||     \
              (targ->__Stati.S[__i].Nature==0));__i++) \
      __c++;                                           \
    for (__i=0,S=SNBN(0,targ,__c,n);S;                 \
               S=SNBN(++__i,targ,__c,n)) {             \
      if (S->Nature != (n)) continue;

#define StatiIterAdjust(targ)                          \
  { Status *S; int16 __i, __c=0; targ->__Stati.Nested++; \
    if (targ->__Stati.Idx &&                           \
        targ->__Stati.Idx[ADJUST_IDX] != NO_STATI_ENTRY) \
      for (__i=targ->__Stati.Idx[ADJUST_IDX];          \
              __i<targ->__Stati.Last &&                \
              ((is_adj(targ->__Stati.S[__i].Nature)) || \
              (targ->__Stati.S[__i].Nature==0));__i++)  \
      __c++;                                           \
    for (__i=0,S=SNBN(0,targ,__c,ADJUST_IDX);S;        \
               S=SNBN(++__i,targ,__c,ADJUST_IDX)) {    \
      if (!is_adj(S->Nature)) continue;

/*
#define StatiIterNature(targ,n)                        \
  { Status *S; int16 __i; targ->__Stati.Nested++;      \
    ASSERT (targ->__Stati.Nested > 0); \
    for (__i=0,S=SN(0,targ);S;S=SN(++__i,targ)) {      \
      if (S->Nature != n) continue;

#define StatiIterAdjust(targ)                          \
  { Status *S; int16 __i; targ->__Stati.Nested++;      \
    for (__i=0,S=SN(0,targ);S;S=SN(++__i,targ)) {      \
      if (!is_adj(S->Nature)) continue;
*/

#define StatiIterBreakout(targ,ret)                    \
    { ASSERT(targ->__Stati.Nested > 0);                \
      targ->__Stati.Nested--;                          \
      if ((targ->__Stati.Removed ||                    \
           targ->__Stati.szAdded) &&                   \
            !targ->__Stati.Nested)                     \
        targ->_FixupStati();                           \
      ret;                                             \
    }
  
                    
// ww: we're intentionally not using an Array here ...
typedef struct StatiCollection {
    Status* S;
    Status* Added; 
    int16   szAdded;
    uint16 * Idx;        // always of size LAST_STATI if allocated 
    int16   Last;       // last used elt in array "S"
    int16   Allocated;  // allocated size of array "S"
    int16   Removed;    // # removed in this iteration sweep
    int8   Nested;      // are we removing inside someone elses remove loop?
    void Serialize(Registry &r) {
      ASSERT(Added == NULL);
      if (Allocated) {
        r.Block((void**)(&S),sizeof(S[0])*Allocated);
        r.Block((void**)(&Idx),sizeof(Idx[0])*LAST_STATI);
      }
    }

    /* v1 field list. Status is bitfields, so its members are staged through
       stack temporaries (the coverage map ignores addresses outside the
       object) and eID goes through Registry::V1RidStatus, which queues the
       Status itself for deferred name resolution. Idx is not stored: it is
       rebuilt on load with the exact index-build steps of
       Thing::_FixupStati (src/Status.cpp:304-321); S is saved already
       sorted, so no qsort is needed. Embedded tag scopes start at 1. */
    void FieldsV1(Registry &r) {
      r.V1ProbeScope("StatiCollection");   /* inc-cjos0 tag probe */
      int32 i;
      if (r.Saving())
        ASSERT(Added == NULL);
      FIELD_I16("Last", Last);
      FIELD_I16("Allocated", Allocated);
      if (r.Loading()) {
        /* Bounds first: both counts just came off the file. The live
           invariant is Allocated <= 256 (src/Status.cpp:281). */
        if (Last < 0 || Allocated < 0 || Last > Allocated || Allocated > 256)
          throw ECORRUPT;
        S = NULL; Idx = NULL; Added = NULL;
        szAdded = 0; Removed = 0; Nested = 0;
        if (Allocated) {
          S = (Status*) malloc(sizeof(Status)*Allocated);
          Idx = (uint16*) malloc(sizeof(Idx[0])*LAST_STATI);
          if (!S || !Idx)
            throw EMEMORY;
          memset(S,0,sizeof(Status)*Allocated);
          memset(Idx,NO_STATI_ENTRY,sizeof(Idx[0])*LAST_STATI);
        }
      }
      for (i=0;i<Last;i++) {
        Status &st = S[i];
        r.V1EmbedBegin_AT("Status", i, &st, sizeof(Status));
        {
          uint8 nature=0, src=0, clev=0, dis=0, once=0;
          int16 val=0, mag=0, dur=0;
          hObj sh=0;
          if (r.Saving()) {
            nature=(uint8)st.Nature; val=(int16)st.Val; mag=(int16)st.Mag;
            dur=(int16)st.Duration; src=(uint8)st.Source; clev=(uint8)st.CLev;
            dis=(uint8)st.Dis; once=(uint8)st.Once; sh=(hObj)st.h;
          }
          FIELD_U8 ("nature", nature);
          FIELD_I16("val", val);
          FIELD_I16("mag", mag);
          FIELD_I16("dur", dur);
          FIELD_U8 ("src", src);
          FIELD_U8 ("clev", clev);
          FIELD_U8 ("dis", dis);
          FIELD_U8 ("once", once);
          r.V1RidStatus("StatusRids", st);
          FIELD_H  ("sh", sh);
          if (r.Loading()) {
            /* Bounds: nature came off the file, and the Idx rebuild below
               indexes Idx[S[i].Nature] into an allocation of LAST_STATI
               uint16 entries. A nature byte of LAST_STATI..255 would write
               past it. Nature < LAST_STATI is the live invariant, so an
               out-of-range value is corruption, never something to clamp. */
            if (nature >= LAST_STATI)
              throw ECORRUPT;
            st.Nature=nature; st.Val=val; st.Mag=mag; st.Duration=dur;
            st.Source=src; st.CLev=clev; st.Dis=dis; st.Once=once; st.h=sh;
          }
        }
        r.V1EmbedEnd();
      }
      if (r.Loading() && Allocated) {
        /* Rebuild the index; the load fixup runs AFTER the field lines it
           reads, per the load-direction ordering rule. */
        int last = -1;
        for (i = 0; i < Last; i++)
          if ((int)S[i].Nature != last) {
            int nat = S[i].Nature;
            Idx[nat] = (uint16)i;
            last = nat;
          }
        for (i = ADJUST; i <= ADJUST_LAST; i++)
          if (Idx[i] != NO_STATI_ENTRY) {
            Idx[ADJUST_IDX] = Idx[i];
            break;
          }
      }
    }

    void Initialize() {
      Last = 
        Removed = 
        Allocated = 
        szAdded = 0;
        Nested = 0;
      S = NULL;
      Idx = NULL;
      Added = NULL;
    } 

    void CopyTo(StatiCollection * dest) {
      ASSERT(Added == NULL);
      if (dest->Allocated) {
        free(dest->S);
        free(dest->Idx);
      }
      dest->Last = Last;
      dest->Allocated = Allocated;
      ASSERT(Removed == 0); 
      dest->Removed = Removed;
      if (Allocated) { 
        dest->S = (Status *)malloc(sizeof(S[0]) * Allocated);
        dest->Idx = (uint16 *)malloc(sizeof(Idx[0]) * LAST_STATI);
        memcpy(dest->S,S,sizeof(S[0]) * Allocated);
        memcpy(dest->Idx,Idx,sizeof(Idx[0]) * LAST_STATI);
      }
    } 

} StatiCollection; 

class Thing: public Object
	{
    ARCHIVE_CLASS(Thing,Object,r)
      /* These were *((long*)&hm) and (long)hm. hObj is 4 bytes but long is 8
         on any LP64 system, so the write covered hm AND the x,y that follow
         it, zeroing the position of everything saved. Windows is LLP64, where
         long is 4 bytes, so the cast was harmless there. hm is already the
         right type; no cast is needed. */
      if (isSave)
        hm = m ? m->myHandle : 0;
      FIELD_SKIP(m);               /* rebuilt from hm, never stored */
      FIELD_H  ("Next", Next);
      FIELD_H  ("hm", hm);
      FIELD_I16("x", x);
      FIELD_I16("y", y);
      FIELD_U32("Image", Image);
      FIELD_I16("Timeout", Timeout);
      FIELD_I16("StoredMovementTimeout", StoredMovementTimeout);
      FIELD_U32("Flags", Flags);
      FIELD_STR("Named", Named);
      FIELD_OBJ("__Stati", __Stati);
      FIELD_OBJ("backRefs", backRefs);
      if (!isSave)
        m = oMap(hm);              /* load fixup: hm has landed by here */
    END_ARCHIVE
		public:
      Map* m;
      hObj Next, hm;
			int16 x,y;
			Glyph Image;
			int16 Timeout;
      int16 StoredMovementTimeout;
      uint32 Flags;
      String Named;
      StatiCollection __Stati; 
      NArray<hObj,10,20> backRefs;
		 public:
      Thing(Glyph _Image,int16 _Type);
      virtual String & Name(int16 Flags=0) { return *tmpstr("<Thing>"); }
      virtual void SetImage() { }
      virtual void Initialize(bool in_play = false) { }

      /* [Varargs] Display a formatted message in the player's message window. */
      virtual void __IPrint(const char*, va_list ap) {}
      /* Display a formatted message in the player's message window. */
      virtual void IPrint(const char*, ...) {}
      /* Display one message to the given player, and another to any players who xperceive the given player. */
      virtual void IDPrint(const char*, const char*, ...);

      virtual const char* His() { return "Its"; }
      virtual const char* his() { return "its"; }
      virtual const char* Him() { return "It"; }
      virtual const char* him() { return "it"; }
      virtual const char* He() { return "It"; }
      virtual const char* he() { return "it"; }

      virtual int8 Material() { return MAT_EMPTYNESS; } 
      virtual bool isMetallic();
      virtual bool isWooden();
      virtual bool isGhostTouch();
      virtual bool isOrganic();
      virtual bool isCorporeal();

      virtual bool isPlural() { return false; }
      virtual bool isRealTo(Creature*);
      virtual void DisbeliefCheck(Creature *watcher = NULL);
      virtual uint16 getIllusionFlags();
      virtual int16 getIllusioncraft();
            
      
      virtual bool isShadowShape() { return false; }
      virtual bool isIllusion() { return HasStati(ILLUSION); }
      virtual bool isShade() { if (HasStati(ILLUSION))
                                 if (getIllusionFlags() & IL_SHADE)
                                   return true;
                               return false; }
      virtual int16 getShadePercent() { uint32 fl = getIllusionFlags();
                                        return (fl & IL_SHADE10 ? 10 : 0) +
                                               (fl & IL_SHADE20 ? 20 : 0) +
                                               (fl & IL_SHADE40 ? 40 : 0); }
      virtual bool IllusionLOSCheck(bool test, int16 ix=-1, int16 iy=-1, int16 cx=-1, int16 cy=-1);
      virtual int16 onPlane();
      int16 GetX() {return x;}
      int16 GetY() {return y;}
      virtual bool isDead() { return (Flags & F_DELETE) != 0; }
      virtual void Dump();
			void Show();
			void Move(int16,int16, bool is_walk=false);
      virtual void MoveDepth(int16 NewDepth, bool safe=false);
      Thing* ProjectTo(int16, int16, int8 range=127);
      void PlaceNear(int16, int16);
      bool PlaceNearSearch(int16, int16, bool dryRun, int8 asSize);
      void PlaceAt(Map* _m,int16 _x,int16 _y, bool share_square=false);
      /* upstream: an empty OpenC must not place at the solid corner. Upstream's
         own body is `PlaceAt(_m,xy%256,xy/256);` with no test (inc/Map.h:723-725
         on upstream/master), so Win32 has it too -- there ASSERT's Error() puts
         up "[E]xit or [C]ontinue?" and RETURNS on Continue, so the placement
         follows a prompt instead of being silent as it is here.
         Precondition: the Thing must not already be on a map or in a
         container, because a refusal DISPOSES it. All six callers create it
         immediately before, in the EV_BIRTH handlers of the lib/dungeon.irh
         regions "Dragon Cave", "Kobold Warren", "Armoury" (twice) and
         "Ancient Library" (twice). There is no caller in src/.
         Observed, inc-upw.3, not sent. */
      void PlaceOpen(Map* _m)
        { uint16 xy = _m ? _m->GetOpenXY() : (uint16)NO_OPEN_XY;
#ifndef INCURSION_OPENXY_UNGUARDED
          if (xy == NO_OPEN_XY) {
            Remove(true);
#ifdef INCURSION_OPENXY_PROBE
            OpenXYProbe(_m, this, 2);
#endif
            return;
          }
#endif
          PlaceAt(_m,xy%256,xy/256);
#ifdef INCURSION_OPENXY_PROBE
          OpenXYProbe(_m, this, 1);
#endif
        }
      /* keepMobileFields spares the mobile fields this Thing created, for the
         one caller that takes a creature off the map without it going
         anywhere: Creature::Mount. Size fields are never spared -- a carried
         body fills no squares of its own. See bd inc-izzy. */
      virtual void Remove(bool isDelete, bool keepMobileFields = false);
      virtual void NotifyGone(hObj h);
      void BoostRetry(int16 sk, Creature *c);
      /* inc-h22n: one lock-picking attempt, shared by a door and a chest. */
      bool PickLockAttempt(Creature *actor, int16 baseDC, int16 repeatAction);
      /* inc-1xr3: the effective lock DC a given actor faces -- the caller's
         base DC plus 10 when the lock was wizard-locked by another. Both the
         prompt and PickLockAttempt call this, so the odds shown match the
         DC rolled. Bears the <Obj>, so IPrint is not called here. */
      int16 PickLockDC(Creature *actor, int16 baseDC);
      /* inc-h22n: at least one rank of Lockpicking; refuses, with a message,
         a creature that may not try. Callers ask before prompting. */
      bool CanPickLock(Creature *actor);
      Thing* ProjectDir(Dir d, int8 range=127)
        {
          switch (d) {
            case NORTH:     return ProjectTo(x,y-1000,range);
            case SOUTH:     return ProjectTo(x,y+1000,range);
            case EAST:      return ProjectTo(x+1000,y,range);
            case WEST:      return ProjectTo(x-1000,y,range);
            case NORTHEAST: return ProjectTo(x+1000,y-1000,range);
            case NORTHWEST: return ProjectTo(x-1000,y-1000,range);
            case SOUTHEAST: return ProjectTo(x+1000,y+1000,range);
            case SOUTHWEST: return ProjectTo(x-1000,y+1000,range);
            default: Fatal("Illegal Direction in ProjectDir!");
            }
        }
      inline Dir DirTo(Thing *t)
        {
          if (t->m != m)
            return CENTER;
          if (t->GetX() == x) {
            if (t->GetY() > y) return SOUTH;
            if (t->GetY() < y) return NORTH;
            return CENTER; }
          if (t->GetX() < x) {
            if (t->GetY() > y) return SOUTHWEST;
            if (t->GetY() < y) return NORTHWEST;
            return WEST; }
          if (t->GetY() > y) return SOUTHEAST;
          if (t->GetY() < y) return NORTHEAST;
          return EAST;
        }
      inline Dir DirTo(int16 tx, int16 ty)
        {
          if (tx == x) {
            if (ty > y) return SOUTH;
            if (ty < y) return NORTH;
            return CENTER; }
          if (tx < x) {
            if (ty > y) return SOUTHWEST;
            if (ty < y) return NORTHWEST;
            return WEST; }
          if (ty > y) return SOUTHEAST;
          if (ty < y) return NORTHEAST;
          return EAST;
        }

			virtual void DoTurn();
      int16 DistFrom(Thing*);
      inline Field* inField(int32 FType = -1)
        {
          if (x < 0 || y < 0 || !m)
            return NULL;
          if (!m->At(x,y).hasField)
            return NULL;
          for(int i=0;m->Fields[i];i++)
            if (m->Fields[i]->inArea(x,y))
              if ((FType == -1) || (FType & m->Fields[i]->FType))
                return m->Fields[i];
          return NULL;
        }
      /*inline*/ int16 DistFromPlayer();
			EvReturn Event(EventInfo &e);
			virtual EvReturn FieldOn(EventInfo &e)
        { return NOTHING; }
			virtual EvReturn FieldOff(EventInfo &e)
        { return NOTHING; }
      virtual bool inGroup(hObj h);

	  void GainPermStati(int16 n,Thing *t,int8 Cause,int16 Val=-1,int16 Mag=-1, rID eID = 0, int8 clev=0);
	  void GainTempStati(int16 n,Thing *t,int16 Duration,int8 Cause,int16 Val=-1,int16 Mag=-1, rID eID = 0, int8 clev=0);
      void CopyStati(Thing *t, int16 n);
      void RemoveStati(int16 n,int8 Cause=-1, int16 Val=-1,int16 Mag=-1, Thing *t=NULL);		  
      void RemoveEffStati(rID xID, int16 ev = EV_REMOVED, int16 butNotNature = 0,
                          Thing *source = NULL);
      void RemoveStatiFrom(Thing *t, int16 ev=EV_REMOVED);
      void RemoveStatiSource(uint8 ss);
      void RemoveOnceStati(int16 n, int16 val);
      void UpdateStati();
      void CleanupRefedStati();
      inline bool HasStati(int16 n,int16 Val=-1,Thing *t=NULL);
      inline bool HasEffStati(int16 n,rID eID, int16 Val=-1, Thing *t=NULL);
      bool HasEffField(rID eID);
      bool RedundantFieldGrant(Status *s);
      bool HasStatiFrom(Thing *t);
      Status* GetStati(int16 n,int16 Val=-1,Thing *t=NULL);
      Status* GetEffStati(int16 n,rID xID, int16 Val=-1, Thing *t=NULL);
      inline int16 CountStati(int16 n,int16 Val=-1,Thing *t=NULL);
      inline int16 CountEffStati(int16 n,rID xID, int16 Val=-1);
      
      int16 GetStatiVal(int16 n,Thing *t=NULL)
        { Status *s = GetStati(n,-1,t);
          return s ? s->Val : -1; }      
      int16 GetStatiMag(int16 n,int16 Val=-1,Thing *t=NULL)
        { Status *s = GetStati(n,Val,t);
          return s ? s->Mag : 0; }
      uint8 GetStatiCause(int16 n,int16 Val=-1,Thing *t=NULL)
        { Status *s = GetStati(n,Val,t);
          return s ? s->Source : 0; }
      Thing* GetStatiObj(int16 n,int16 Val=-1,Thing *t=NULL)
        { Status *s = GetStati(n,Val,t);
          return s && isValidHandle(s->h) ? oThing(s->h) : 0; }
      int16 GetStatiDur(int16 n,int16 Val=-1,Thing *t=NULL)
        { Status *s = GetStati(n,Val,t);
          return s ? s->Duration : 0; }
      rID GetStatiEID(int16 n,int16 Val=-1,Thing *t=NULL)
        { Status *s = GetStati(n,Val,t);
          return s ? s->eID : 0; }
      int16 GetStatiCLev(int16 n,int16 Val=-1,Thing *t=NULL)
        { Status *s = GetStati(n,Val,t);
          return s ? s->CLev : 0; }

      void SetStatiVal(int16 n,Thing *t,int16 Val)
        { Status *s = GetStati(n,-1,t);
          if (s) s->Val = Val; }
      void SetStatiMag(int16 n,int16 Val,Thing *t,int16 Mag)
        { Status *s = GetStati(n,Val,t);
          if (s) s->Mag = Mag; }
      void SetStatiCause(int16 n,int16 Val,Thing *t,uint8 Cause)
        { Status *s = GetStati(n,Val,t);
          if (s) s->Source = Cause; }
      void SetStatiObj(int16 n,int16 Val,Thing *t)
        { Status *s = GetStati(n,Val);
          if (s) s->h = t ? t->myHandle : 0; }
      void SetStatiDur(int16 n,int16 Val,Thing *t,int16 Dur)
        { Status *s = GetStati(n,Val,t);
          if (s) s->Duration = Dur; }
      void SetStatiEID(int16 n,int16 Val,Thing *t,rID eID)
        { Status *s = GetStati(n,Val,t);
          if (s) s->eID = eID; }
      void IncStatiMag(int16 n,int8 Source,int16 Val,Thing *t,int16 Inc)
        { Status *s = GetStati(n,Val,t);
          if (!s)
            {
              GainPermStati(n,t,Source,Val,Inc,0,0);
              s = GetStati(n,Val,t);
            }
          else
            s->Mag += Inc; }

      int16 GetEffStatiVal(int16 n,rID xID, int16 Val=-1, Thing *t=NULL)
        { Status *s = GetEffStati(n,xID,Val,t);
          return s ? s->Val : -1; }      
      int16 GetEffStatiMag(int16 n,rID xID, int16 Val=-1, Thing *t=NULL)
        { Status *s = GetEffStati(n,xID,Val,t);
          return s ? s->Mag : 0; }
      uint8 GetEffStatiCause(int16 n,rID xID, int16 Val=-1, Thing *t=NULL)
        { Status *s = GetEffStati(n,xID,Val,t);
          return s ? s->Source : 0; }
      Thing* GetEffStatiObj(int16 n,rID xID, int16 Val=-1, Thing *t=NULL)
        { Status *s = GetEffStati(n,xID,Val,t);
          return s ? oThing(s->h) : 0; }
      int16 GetEffStatiDur(int16 n,rID xID, int16 Val=-1, Thing *t=NULL)
        { Status *s = GetEffStati(n,xID,Val,t);
          return s ? s->Duration : 0; }
      int16 GetEffStatiCLev(int16 n,rID xID, int16 Val=-1, Thing *t=NULL)
        { Status *s = GetEffStati(n,xID,Val,t);
          return s ? s->CLev : 0; }

      void SetEffStatiVal(int16 n,rID xID,int16 Val, Thing *t=NULL)
        { Status *s = GetEffStati(n,xID,-1,t);
          if (s) s->Val = Val; }
      void SetEffStatiMag(int16 n,rID xID,int16 Mag, int16 Val=-1, Thing *t=NULL)
        { Status *s = GetEffStati(n,xID,Val,t);
          if (s) s->Mag = Mag; }
      void SetEffStatiCause(int16 n,rID xID,uint8 Cause, int16 Val=-1, Thing *t=NULL)
        { Status *s = GetEffStati(n,xID,Val,t);
          if (s) s->Source = Cause; }
      void SetEffStatiObj(int16 n,rID xID,Thing *t, int16 Val=-1);
      void SetEffStatiDur(int16 n,rID xID,int16 Dur, int16 Val=-1, Thing *t=NULL)
        { Status *s = GetEffStati(n,xID,Val,t);
          if (s) s->Duration = Dur; }
      void IncEffStatiMag(int16 n,rID xID,int8 Source,Thing *t,int16 Inc, int16 Val=-1)
        { Status *s = GetEffStati(n,xID,Val,t);
          if (!s)
            {
              GainPermStati(n,t,Source,Val == -1 ? 0 : Val,Inc,xID,0);
              s = GetEffStati(n,xID);
            }
          else
            s->Mag += Inc; }
      void __StatiRemoval(Status *S, Thing *t);
 
      inline bool containsAllStatiFrom(Thing *other, const uint8 *IgnoreNatures);
      inline bool hasSameStati(Thing *t, const uint8 *IgnoreNatures)
        { return    containsAllStatiFrom(t,IgnoreNatures) &&
                 t->containsAllStatiFrom(this,IgnoreNatures); }
      inline int16 HighSourceCLev(uint8 src);
      inline bool HasStatiFromSource(uint8 src);      

      inline int16 SumStatiMag(int16 n,int16 Val=-1, Thing *t=NULL);
      inline int16 HighStatiMag(int16 n,int16 Val=-1, Thing *t=NULL);
      inline int16 SumStatiVal(int16 n, Thing *t=NULL);
      inline int16 XORStatiVal(int16 n, Thing *t=NULL);

      void _FixupStati();
      virtual void StatiOn(Status s) {}
      virtual void StatiOff(Status s, bool elapsed = false) {}
	};

inline Status * SN(int16 i, Thing *targ)
  {
    if (i < targ->__Stati.Last)
      return &(targ->__Stati.S[i]);
    else if (i - targ->__Stati.Last >= targ->__Stati.szAdded)
      return NULL;
    else
      return &(targ->__Stati.Added[i - targ->__Stati.Last]);
  }    

inline Status * SNBN(int16 i, Thing *targ, int16 count, int16 n)
  {
    if (i < count)
      return &(targ->__Stati.S[i + targ->__Stati.Idx[(n)]]);
    else if (i - count >= targ->__Stati.szAdded)
      return NULL;
    else 
      return &(targ->__Stati.Added[(i) - count]);
  }

inline bool RemoveBackref(hObj hReferee, Thing *tReferrer) {
    for (int32 i=0;tReferrer->backRefs[i];i++)
        if (tReferrer->backRefs[i] == hReferee) {
            tReferrer->backRefs.Remove(i);
            return true;
        }
    return false;
}

inline void FixupBackrefs(Status *S, Thing *tReferee) {
    if (S->h != tReferee->myHandle)
        if (S->h && theRegistry->Exists(S->h)) {
            Thing *tReferrer = oThing(S->h);
            String eName;
            if (S->eID == NULL)
                eName = "?";
            else
                eName = NAME(S->eID);
            // When an object is removed and pending deletion, it's backrefs are cleared, but the
            // stati the backrefs refer to are not removed if those stati are on another object
            // who has already been removed and is pending deletion.
            //
            // Given that, here we are within a stati removal.  If the backref is not there, we can
            // ignore it if the object which has it is flagged as removed and pending deletion.
            if (!RemoveBackref(tReferee->myHandle, tReferrer))
#ifdef DEBUG
                if ((tReferrer->Flags & F_DELETE) != F_DELETE)
                    Error("%s->stati_removal_func(EFFECT[%s],NATURE[%d],REFERRER[%s]) with no backref to remove",
                        (const char *)tReferee->Name(0),
                        (const char *)eName,
                        S->Nature,
                        (const char *)tReferrer->Name(0));
#else
                (void)0;
#endif
        }
}
