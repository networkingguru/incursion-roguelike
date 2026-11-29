/* LIGHT.H -- See the Incursion LICENSE file for copyright information.

   The runtime light map: coloured light from every source on the displayed
   level, rebuilt once per turn and re-evaluated with noise once per frame.
   It feeds the SDL backend's true-colour drawing and the engine's source-lit
   visibility test (docs/superpowers/plans/2026-08-30-ascii-lighting-brief.md).

   It lives in file-scope storage in src/Light.cpp, not in Map, because Map,
   Term and LocationInfo are in SaveLayoutDigest() (src/AbiCheck.cpp) and a
   new member there orphans every save. */

#ifndef LIGHT_H
#define LIGHT_H

struct LightRGB { uint8 r, g, b; };

class Map;
class Player;
class Creature;
class Item;

/* inc-as123: the radius, in squares, of the light a weapon gives while this creature holds it; 0 when it gives none. */
int16 LightHeldRadius(Creature *c, Item *w);
/* inc-as123: the color of that light; false when the weapon gives none. */
bool LightHeldColour(Creature *c, Item *w, LightRGB &rgb);
/* inc-as123: the light a thrown or fired missile carries in flight: the held verdict of the missile, or a flaming launcher.
   col is the light row it starts from; rgb is its own color. False when the missile carries none. */
bool LightMissileOf(Item *missile, Item *launcher, int16 &col, LightRGB &rgb);

/* Per turn. Scans the level for sources, casts each one's footprint through
   line of sight, and sums the steady light. Cheap enough to call from every
   ShowMap. Pass the same map twice and it rebuilds anyway. Returns true when the
   set of cells LightLitAt calls lit changed since the last rebuild (always false
   in legacy mode), so the caller knows sight is stale. inc-znk1w */
bool LightRebuild(Map *m, Player *p);
/* inc-0hdyu: the cone predicate (offset in the 45-degree cone about facing vector
   fdx,fdy) and the 8-way direction whose cone holds an offset; CENTER for 0,0. */
bool ConeHolds(int32 sx, int32 sy, int32 fdx, int32 fdy);
Dir ConeFacing(int32 sx, int32 sy);
/* inc-0hdyu: one source's footprint as a grid, for src/ConeLightProbe.cpp; see Light.cpp. */
bool LightSourceReport(Map *m, int16 cx, int16 cy, int *nAtCarrier, int16 *r, LightRGB *c,
                       int *fdx, int *fdy, char *grid, int cap, uint8 *bright);
/* inc-znk1w: INCURSION_VIS_PROBE log of sight against the light map; see Light.cpp. */
void LightVisProbe(Map *m, Player *p);

/* Per frame. Advances each flickering source's noise to wall-clock time
   `ms` and recomputes the frame buffer LightAt reads. */
void LightTick(uint32 ms);

/* The light on one map cell, source light plus ambient, after the last
   LightTick (or the steady value if no tick has run since the rebuild).
   Returns false, and leaves `out` alone, when the cell is off the map or
   receives no light at all. */
bool LightAt(int16 x, int16 y, LightRGB &out);
/* The fog colour on one map cell, when it carries fog. */
bool LightFogAt(int16 x, int16 y, LightRGB &out);

/* The light map's answer to the engine's Lit flag; reads the steady footprint
   so flicker cannot make vision blink. */
bool LightLitAt(int16 x, int16 y);
uint8 LightLevelAt(int16 x, int16 y);  /* authoritative 0..255 brightness */
bool LightBrightAt(int16 x, int16 y);  /* LightLevelAt >= LIGHT_HIDE_MIN */
bool LightMapIsFor(Map *m);             /* is the light map authoritative for m? */

/* True when the light map is built and not in legacy mode, so the source-lit
   vision test can distinguish the new lighting from the classic path. */
bool LightMapActive();

/* The backend's 16-colour palette, so a source whose colour comes from its
   glyph lights in the same colour the glyph is drawn in. Defaults to the
   classic libtcod palette until a backend calls this. */
void LightSetPalette(const LightRGB *sixteen);

/* One 16-colour index as the backend's RGB, and that colour shaded and lifted
   by light L, so unlit is the brightness of a cell no light reaches (0..1). */
LightRGB LightPaletteRGB(int idx);
LightRGB LightShadeBase(LightRGB base, LightRGB L, float unlit);
LightRGB LightShade(int idx, LightRGB L, float unlit);
/* A remembered cell is drawn from memory rather than seen, so it keeps its
   shape and loses most of its colour. `step` is OPT_LIGHT_EXPLORED, which
   scales how far memory lifts above unlit; LIGHT_STEP_NORMAL reproduces the
   picture exactly as it was before that option existed. */
LightRGB LightMemoryBase(LightRGB base, float unlit,
                         int step = LIGHT_STEP_NORMAL);
LightRGB LightMemory(int idx, float unlit, int step = LIGHT_STEP_NORMAL);

/* OPT_LIGHT_BRIGHT: how bright the finished picture looks, and nothing else.
   A backend applies this to a colour it is about to draw, after every
   gameplay test has already read the ungained light. The map is uniform over
   the whole screen and scales all three channels by one factor, so a cell's
   hue and the ratios between its channels survive exactly. Dimming is a plain
   scale; brightening rolls off as a cell nears full brightness, so raising
   this can never clip a channel and never washes a lit cell toward white.
   Black stays black at every step. LIGHT_STEP_NORMAL returns `c` unchanged. */
LightRGB LightGain(LightRGB c, int step);
/* Darkvision discards a surface's hue and shows only how bright it is, so
   the picture is monochrome gray and cannot be mistaken for torchlight. */
LightRGB LightInfra(int idx);
/* Darkvision over a lit colour. 'infra' is the spatial strength,
   0..1, and any light at LIGHT_INFRA_YIELD or above wins outright. */
LightRGB LightInfraMix(LightRGB lit, int idx,
                       LightRGB L, float infra);
/* The glow a lit cell paints across its whole square, behind the glyph. */
LightRGB LightGlow(int idx, LightRGB L);
/* Blend a rendered colour toward fog in proportion to arriving light. */
LightRGB LightFogMix(LightRGB c, LightRGB fog, LightRGB L);

/* Effect light (inc-jw0hw). A flash is one lit AREA: the effect's own squares
   plus a spill of `reach` squares. It survives LightRebuild. Each flash keeps
   its own clock in milliseconds, set by spell code, never read from the wall
   clock. Every effect square stores the clock at which it lit; its color and
   level follow the flash's cooling ramp by that square's own age, and a spill
   square takes the age of its nearest effect square. The level scales only the
   drawn color: vision counts a live flash at full weight whatever its level. */
// family: light-flash-style internal
enum { LF_STEADY = 0, LF_FIRE = 1, LF_ARC = 2, LF_RAINBOW = 3 };
// end family: light-flash-style
// family: light-flash-ramp internal
enum { LR_GENERIC = 0, LR_FIRE = 1, LR_DARK = 2, LR_RAINBOW = 3 };
// end family: light-flash-ramp
LightRGB LightEffectColour(int16 blastColour);  /* COL_FIRE..COL_AZURE, or a palette index 0..15 */
uint8 LightFlashRampFor(int16 blastColour);     /* the LR_* ramp a light color takes */
int32 LightFlashAdd(LightRGB c, uint8 style, float gain, int16 reach,
                    uint8 ramp = LR_GENERIC);  /* id >= 0, or -1 when disabled */
void  LightFlashCell(int32 id, int16 x, int16 y);   /* add one effect square, born at the flash clock */
void  LightFlashCellColour(int32 id, int16 x, int16 y, LightRGB c); /* inc-jw0hw: this square takes its own base color; its age keeps running */
bool  LightFlashTintAt(int16 x, int16 y, LightRGB &c);   /* the base color a square was given, or false */
void  LightFlashMoveTo(int32 id, int16 x, int16 y); /* the area becomes this one square */
void  LightFlashClearCells(int32 id);               /* inc-jw0hw: the flash lights no square until LightFlashCell adds one */
void  LightFlashLevel(int32 id, float level);       /* 0..1; render only */
void  LightFlashSetStyle(int32 id, uint8 style);    /* LF_*: a flash that must not flicker is set steady */
void  LightFlashSetRise(int32 id, bool on);         /* a rise: base color at full brightness, scaled by the level (see EffectLight::Rise) */
void  LightFlashRecolour(int32 id, LightRGB c, uint8 style, float gain, uint8 ramp); /* the whole flash takes this color */
void  LightFlashSetClock(int32 id, float ms);       /* the flash clock; recomposes the frame */
void  LightFlashSetGrade(int32 id, int grade);      /* inc-jw0hw: grade extra lights of the flash, light k reaching k squares farther */
void  LightFlashSetLife(int32 id, float ms);        /* how long a square's light lives (default 900) */
void  LightFlashGlyphs(int32 id, bool shown);       /* the effect's glyphs are on screen */
bool  LightFlashSpent(int32 id);                    /* every square's age has passed the life */
void  LightFlashRemove(int32 id);
void  LightFlashClearAll();
int32 LightFlashCount();
bool  LightFlashDisabled();                         /* INCURSION_EFFECT_LIGHT_OFF is set */
/* The SDL glyph ramp: true when a live flash whose glyphs are shown has an
   effect square at x,y with level above zero; rgb is that square's ramp color
   at full value. */
bool  LightEffectGlyphAt(int16 x, int16 y, LightRGB &rgb);
/* inc-jw0hw: true on the square of a limned (ILLUMINATED) creature; glyph is its glow color and bg a tint of it, both at the current flicker. */
bool  LightLimnAt(int16 x, int16 y, LightRGB &glyph, LightRGB &bg);

/* Aura circles (inc-jw0hw): one per modifier or blocker field that gives no light. */
int32 LightAuraCount();
bool  LightAuraAt(int32 i, int16 &cx, int16 &cy, int16 &rad, LightRGB &c, float &noise);

/* How the SDL build should draw, from OPT_ANIMATION: None = the classic
   16-colour path, Fast = steady coloured light, Normal/Player = shimmer. */
enum { LIGHT_LEGACY = 0, LIGHT_STEADY = 1, LIGHT_SHIMMER = 2 };
#define LIGHT_DOMINANCE   1.5f  /* how sharply the stronger colour wins the cell */
#define LIGHT_SOFTEN      2.0f  /* the inverse-square softening distance, in cells */
#define LIGHT_UNLIT_FLOOR 0.15f /* an unlit floor, as a fraction of its own colour */
#define LIGHT_UNLIT_SOLID 0.35f /* an unlit wall: higher, so walls keep their shape at the edge of the light */
#define LIGHT_MEMORY_GREY 0.95f /* how far a remembered surface is drained toward grey */
#define LIGHT_MEMORY_FLAT 0.50f /* how far a remembered surface's brightness is pulled toward mid, so memory reads flat */
#define LIGHT_MEMORY_LIFT 0.22f /* how far a remembered surface is lifted above unlit, so its greyness is visible at all */
#define LIGHT_WASH        0.35f /* how far light beyond a surface's own ceiling blows it toward white */
#define LIGHT_BG_GAIN     0.18f /* the whole-square glow painted into a cell's background */
#define LIGHT_SEE_MIN     48    /* least source light, 0..255, at which the engine counts a cell as lit */
/* Provisional tuning knobs for the unified light model. */
#define LIGHT_HIDE_MIN    90    /* 0..255; at/above this a cell is "brightly lit": breaks hide and triggers light aversion */
#define LIGHT_LEGACY_BRIGHT 160 /* the 0..255 level a legacy .Bright cell contributes (>= LIGHT_HIDE_MIN) */
#define LIGHT_LEGACY_LIT  64    /* the level a legacy .Lit-but-not-.Bright cell contributes (visible, still hideable) */
static const LightRGB LIGHT_LEGACY_COLOUR = { 255, 160, 60 }; /* render colour of legacy static lighting; by-eye tuning knob */
static const LightRGB LIGHT_ICE_BASE = { 70, 115, 235 }; /* ice glyph base colour; by-eye tuning knob */
#define LIGHT_FOG_GLOW    0.55f /* how far a fully lit fog cell is pulled toward its own colour */
#define LIGHT_ICE_PASS    0.75f /* fraction of light that survives one cell of ice */
#define LIGHT_FOG_PASS    0.45f /* fraction of light that survives one cell of fog */
#define LIGHT_FILTER_TINT 0.10f /* how far a crossed cell pulls light toward its own colour */
#define LIGHT_FILTER_MIN  8     /* least surviving light, 0..255, still worth storing */
#define LIGHT_REFLECT     1.00f /* fraction of the light on a reflective wall it re-emits */
#define LIGHT_REFLECT_RADIUS 5  /* how far a reflected glint carries, in cells */
#define LIGHT_REFLECT_MIN 16    /* least light, 0..255, on a wall for it to reflect at all */
#define LIGHT_REFLECT_SAT 1.00f /* how far the glint keeps its selected colour vs white; separate from the through-light tint */
#define LIGHT_GLINT_MODE   1     /* glint colour: 0 = incoming light only, 1 = light x material colour */
#define LIGHT_INFRA_R      85   /* the darkvision ramp: neutral gray, hue only (inc-moh9) */
#define LIGHT_INFRA_G      85
#define LIGHT_INFRA_B      85
#define LIGHT_INFRA_FLOOR 0.35f /* the darkest a surface reads under darkvision */
#define LIGHT_INFRA_YIELD 0.35f /* the light at which darkvision has wholly given way */
#define LIGHT_INFRA_FADE  2     /* cells over which the edge of darkvision tapers out */
int LightMode(Player *p);

#endif
