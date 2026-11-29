/* SAVEV1.CPP -- See the Incursion LICENSE file for copyright information.

     The v1 tagged-record save schema (docs/SAVE-SCHEMA-SPEC.md). A v1 file
   keeps the 96-byte fileHeader and 28-byte groupHeader shapes of the v0
   format, but the payload is a stream of tagged records -- one per object,
   each field carrying a stable tag and a wire kind. A resource reference is
   the plain rID; each module's save-time array lengths and entry names ride
   along in a manifest, and the reader converts every reference through its
   position. Field declarations live inside the ARCHIVE_CLASS bodies as
   FIELD_* macro lines (inc/Base.h) and serve the v0 path, the v1 write, the
   v1 read, and the DEBUG coverage check from one declaration.

     EVERY piece of v1 state lives in the file-scope context objects below,
   never in Registry data members: sizeof(Registry) is an input to
   SaveLayoutDigest() (src/AbiCheck.cpp:144-163), and moving it orphans
   every v0 save.

     Name resolution is case-SENSITIVE: strcmp only, never stricmp.
   Measured basis (2026-08-24, lib/program.i, 3430 named resources): names
   are same-case unique in every pool except Flavour.

     int16 Registry::SaveGroupV1(Term&, hObj)
     int16 Registry::LoadGroupV1(Term&, fileHeader&, hObj)
     void  Registry::V1Field/V1Str/V1Blob/V1Rid/V1RidStatus/V1Array/
           V1EmbedBegin/V1EmbedEnd/V1Cover
     void  SaveV1_ResolveNames()
     const char* SaveSchemaID();  bool SaveV1_Raw();
     bool  RunSchemaTest(const char*);  bool RunSchemaLoad(const char*)
*/

#include <vector>
#include <map>
#include "Incursion.h"
#include "SaveLegacyTags.h"
#include "SaveRetiredNames.h"
#if defined(__has_include)
# if __has_include("RecordLayout.h")
#  include "RecordLayout.h"      /* tools/gen_record_layout.py; build_macos.sh -I */
# endif
#endif
#ifndef LAYOUT_MEASURED
# define LAYOUT_MEASURED 0
#endif
#include <zlib.h>   /* IS1.x compressed payloads are zlib-6; libz was
                       already a link dependency (CFile's LZ path) */

/* src/Registry.cpp's staged-write-failure probe; shared so the fired-once
   state covers both writers, keeping tools/check_save_fail.sh meaningful. */
extern void SaveFailProbe(bool isData, int32 index);

/* src/Registry.cpp: bytes per whole object of a given type byte. */
extern size_t typeSize(int8 Type);

/* The decimal after "IS1." in fileHeader.Version. Any change to the meaning
   of an existing tag or record shape bumps it (wire-format section, schema
   revisions). History: 0 -> 1, Map's tag 672 (the grid) changed from one
   raw K_BLOB of LocationInfo to the packed K_EMBED grid record
   (Map::GridFieldsV1 below). 1 -> 2, Game's tag 816 (the per-module
   resource memory segment) changed from raw K_BLOB slots to per-slot
   K_EMBED segment records: script blob + name-keyed memory rows
   (SaveV1_SegmentFields below), so a module rebuild that adds, removes or
   reorders a resource no longer shifts every row or renumbers the stored
   flavour rIDs. 2 -> 3, each module slot's tag-816 scope gained its
    21-array length and position-ordered resource-name manifest.
   4 -> 5, the meaning of Player spell flags changed: SP_PENDING (0x1000)
   and SP_GRANTED (0x2000) now exist, so a file written before revision 5
   needs its spell flags migrated on load (bead inc-j5yo).
   5 -> 6, a Player spell flag's kind bit means the source the spell is held
   from, and pending is per source (bead inc-4999).
   6 -> 7, a field is named by a string, not a number: each group ends with
   a name-table record (V1_REC_NAMES) and every field carries the id of its
   row in that table (bead inc-cjos0). Revisions 3 to 6 carry the old tag
   numbers; the reader maps them to names through inc/SaveLegacyTags.h. */
#define SCHEMA_REV 7 /* rev owner: inc-cjos0 */
static uint32 v1FileRevision = 0;

/* The OLDEST revision this binary can still read. A file older than this is
   refused by revision, not left to fail on its own shape.

   Revisions 0 to 2 are unreadable here because phases 3 and 4 of the manifest
   work deleted the only code that understood them. A revision-2 reference
   travelled as an index into a per-file name table, and a revision-2 resource
   memory row carried an inline pool, ordinal and name; a revision-3 reference
   is a plain rID and a revision-3 row is (array, position). The rows live
   inside one K_BLOB, so the scanner cannot see that the interior cuts have
   moved -- it would hand the old bytes to the new reader, which would read a
   pool byte as an array id and an ordinal as a position. Some of those files
   would throw on a bounds check and some would load a character wearing the
   wrong items. Neither is acceptable, and only the revision stamp separates
   them from a good file before the first byte is believed.

   Raise this in step with any future change that deletes a reader. */
#define MIN_READ_REV 3

const char* SaveSchemaID()
  {
    static char id[12];
    if (!id[0])
      snprintf(id, sizeof(id), "IS1.%d", SCHEMA_REV);
    return id;
  }

uint32 SaveV1_FileRevision()
  {
    return v1FileRevision;
  }

/* Named data migrations (inc-cjos0). A migration is a name; the Game record
   saves the names applied. impliedRev: a file of that revision or later
   already holds the effect though its list lacks the name; 0 = never implied.
   Row order is run order. THE one table: a new migration is a new row. */
struct V1Migration {
    const char *name;
    uint32      impliedRev;
    void      (Player::*fn)();
};
static const V1Migration v1Migrations[] = {
    { "SpellFlagsRev5", 5, &Player::MigrateSpellFlagsRev5 },
    { "SpellFlagsRev6", 6, &Player::MigrateSpellFlagsRev6 },
};
#define V1_NMIGRATIONS (sizeof(v1Migrations)/sizeof(v1Migrations[0]))
static std::string v1FileMigrations;   /* the loaded file's Migrations field */
static std::string v1RanMigrations;    /* what the last load ran */

/* Two rows under one name write the name twice and one recorded occurrence
   satisfies both rows. Refuse at first use; tools/check_save_names.py refuses the
   same table at build time. inc-cjos0 phase 7e (F11). */
static void v1CheckMigrationNames(void)
  {
    static bool checked = false;
    if (checked)
      return;
    for (size_t i = 0; i != V1_NMIGRATIONS; i++)
      for (size_t j = i + 1; j != V1_NMIGRATIONS; j++)
        if (!strcmp(v1Migrations[i].name, v1Migrations[j].name))
          {
            fprintf(stderr, "incursion: migration \"%s\" is registered twice "
                    "(v1Migrations in src/SaveV1.cpp)\n", v1Migrations[i].name);
            throw ECORRUPT;
          }
    checked = true;
  }

const char* SaveV1_MigrationList()
  {
    v1CheckMigrationNames();
    static std::string all;
    all.clear();
    for (size_t i = 0; i != V1_NMIGRATIONS; i++)
      {
        if (i) all += ",";
        all += v1Migrations[i].name;
      }
    return all.c_str();
  }

void SaveV1_NoteFileMigrations(const char *list)
  { v1FileMigrations = list ? list : ""; }

const char* SaveV1_RanMigrations()
  { return v1RanMigrations.c_str(); }

/* Run every migration the file lacks; true when any ran. */
bool SaveV1_RunMigrations(Player *pl)
  {
    v1CheckMigrationNames();
    std::string have = "," + v1FileMigrations + ",";
    v1RanMigrations.clear();
    size_t pos = 0;
    while (!v1FileMigrations.empty() && pos <= v1FileMigrations.size())
      {
        size_t end = v1FileMigrations.find(',', pos);
        if (end == std::string::npos) end = v1FileMigrations.size();
        std::string nm = v1FileMigrations.substr(pos, end - pos);
        bool known = false;
        for (size_t i = 0; i != V1_NMIGRATIONS; i++)
          if (nm == v1Migrations[i].name) known = true;
        if (!nm.empty() && !known)
          fprintf(stderr, "SaveV1: ignoring unknown migration \"%s\" "
                  "in the save\n", nm.c_str());
        pos = end + 1;
      }
    for (size_t i = 0; i != V1_NMIGRATIONS; i++)
      {
        const V1Migration &m = v1Migrations[i];
        if (m.impliedRev && m.impliedRev <= v1FileRevision)
          continue;
        if (have.find(std::string(",") + m.name + ",") != std::string::npos)
          continue;
        (pl->*m.fn)();
        if (!v1RanMigrations.empty()) v1RanMigrations += ",";
        v1RanMigrations += m.name;
      }
    return !v1RanMigrations.empty();
  }

/* Raw (uncompressed) payload mode, for the mutation tools: DEBUG builds
   write Compression = 0 when INCURSION_V1_RAW=1. The reader always follows
   the file's own Compression field, so this only affects writers. */
bool SaveV1_Raw()
  {
#ifdef DEBUG
    const char *e = getenv("INCURSION_V1_RAW");
    return e && !strcmp(e, "1");
#else
    return false;
#endif
  }

/* ------------------------------------------------------------------------ */
/*                          the file-scope context                          */
/* ------------------------------------------------------------------------ */

enum { V1_OFF = 0, V1_SAVE = 1, V1_LOAD = 2 };

#define V1_MAX_DEPTH 10   /* record scope + nested embeds */

/* -- writer ---------------------------------------------------------------*/

struct V1Buf {
    uint8 *p;
    size_t len, cap;
};

static V1Buf v1Out;

static void v1BufFree(V1Buf *b)
  { free(b->p); b->p = NULL; b->len = b->cap = 0; }

static void v1BufNeed(V1Buf *b, size_t extra)
  {
    if (b->len + extra <= b->cap)
      return;
    size_t ncap = b->cap ? b->cap * 2 : 65536;
    while (ncap < b->len + extra)
      ncap *= 2;
    uint8 *np = (uint8*) realloc(b->p, ncap);
    if (!np)
      throw EMEMORY;
    b->p = np; b->cap = ncap;
  }

static void v1Put(V1Buf *b, const void *src, size_t n)
  { v1BufNeed(b, n); memcpy(b->p + b->len, src, n); b->len += n; }

static void v1PutU8(V1Buf *b, uint8 v)   { v1Put(b, &v, 1); }
static void v1PutU16(V1Buf *b, uint16 v) { v1Put(b, &v, 2); }
static void v1PutU16(V1Buf *b, int v) { uint16 w = (uint16)v; v1Put(b, &w, 2); }   /* the literal 0 terminators */
static void v1PutU16(V1Buf *b, const char *name);   /* a field id, by name; defined with the writer's name table */
static void v1PutU32(V1Buf *b, uint32 v) { v1Put(b, &v, 4); }

/* inc-cjos0: the owner scope; INCURSION_TAG_SCAN logs the full path (v1Path). Restored at V1EmbedEnd. */
static const char *v1ProbeScope = "-";
static const char *v1ProbeStack[V1_MAX_DEPTH + 1];
static int v1ProbeDepth = 0;
static std::string v1Path = "-";   /* inc-cjos0: the scope of the next field: owner, then each open embed */
static std::string v1PathStack[V1_MAX_DEPTH + 1];
static int v1PathDepth = 0;
void Registry::V1ProbeScope(const char *name) { v1ProbeScope = name; v1Path = name; }
static void v1PathReset(void) { v1Path = "-"; v1PathDepth = 0; }
static void v1PathPush(const char *base)
  {
    if (v1PathDepth <= V1_MAX_DEPTH)
      v1PathStack[v1PathDepth++] = v1Path;
    v1Path += '.';
    v1Path += base;
  }
static void v1PathPop(void)
  { if (v1PathDepth > 0) v1Path = v1PathStack[--v1PathDepth]; }

static void v1Patch32(V1Buf *b, size_t off, uint32 v)
  { memcpy(b->p + off, &v, 4); }

/* Embed scopes open on the writer: the byte offset of each scope's length
   placeholder. */
struct V1Ctx {
    int mode;                       /* V1_OFF / V1_SAVE / V1_LOAD */

    /* writer */
    size_t wEmbedPatch[V1_MAX_DEPTH];
    int    wEmbedDepth;

    /* reader: deferred rID resolution queues */
    rID  **slotQ;    uint32 slotQCount,   slotQCap;
    Status **statQ;  uint32 statQCount,   statQCap;
};

static V1Ctx v1;

/* -- reader ---------------------------------------------------------------*/

struct V1Ent {
    uint16 tag;
    uint8  kind;
    uint8  used;         /* set by v1Find; v1PopFrame refuses a frame that
                            still holds an entry no field list asked for */
    const uint8 *pay;
    uint32 size;
};

struct V1Frame {
    V1Ent *ents;
    int count;
};

static V1Frame v1Frames[V1_MAX_DEPTH];
static int v1FrameDepth;

/* -- field names (inc-cjos0, spec 5) ------------------------------------------
   A field travels as (id, kind, payload). The id is a row of the group's name
   table: (scope, name), numbered from 1 in the order the writer first needs
   it, written as one V1_REC_NAMES record at the end of the group. A scope is
   the owner (the last V1ProbeScope) plus "." and the name of each embed opened
   since. An indexed name is "<name>#<i>". */

// family: t_type stored ordinal u8 field-of Envelope.Type, t_all stored ordinal i16
#define V1_REC_NAMES 200   /* record type byte of the name table; no T_ value is this large */
// end family: t_type, t_all

struct V1NameRow { std::string scope, name; };

static std::string v1NameKey(const std::string &scope, const char *name)
  { std::string k = scope; k += '\1'; k += name; return k; }

/* writer */
static std::map<std::string, uint16> v1WIds;
static std::vector<V1NameRow> v1WNames;
static std::vector<uint32> v1WSeen[V1_MAX_DEPTH + 1];   /* per frame depth: stamp of the frame that last wrote each id */
static uint32 v1WStamp[V1_MAX_DEPTH + 1];
static uint32 v1WStampCtr;
static uint32 v1WCalls;

/* reader */
static std::map<std::string, uint16> v1RIds;    /* key -> id (revision 7: the file's table; 3-6: LEGACY_TAG_ROWS in range) */
static std::map<uint16, V1NameRow> v1RById;     /* revision 7 only */
static bool v1RLegacy;
static uint32 v1RRev;

static void v1NamesReset(void)
  {
    v1WIds.clear();
    v1WNames.clear();
    for (int i = 0; i != V1_MAX_DEPTH + 1; i++)
      { v1WSeen[i].clear(); v1WStamp[i] = 0; }
    v1WStampCtr = 0;
    v1WCalls = 0;
    v1RIds.clear();
    v1RById.clear();
    v1RLegacy = false;
    v1RRev = 0;
  }

static void v1WFrameOpen(int depth)
  { v1WStamp[depth] = ++v1WStampCtr; }

/* One name, once, per frame (spec 5.3). A frame is one record's top level or
   one embed instance; sibling embeds repeat names legitimately. Two branches
   that chose one name for two meanings in one scope meet here. */
static void v1WSeenCheck(uint16 id)
  {
    int d = v1.wEmbedDepth;
    std::vector<uint32> &seen = v1WSeen[d];
    if (seen.size() <= (size_t)id)
      seen.resize((size_t)id + 256, 0);
    bool dup = seen[id] == v1WStamp[d];
    ASSERT(!dup);
    if (dup)
      {
        fprintf(stderr,
            "incursion: refusing to write a save: field \"%s\" in scope \"%s\" "
            "is written twice in one frame\n",
            v1WNames[id - 1].name.c_str(), v1WNames[id - 1].scope.c_str());
        throw ECORRUPT;
      }
    seen[id] = v1WStamp[d];
  }

static bool v1NameRetired(const std::string &scope, const std::string &name);

/* A retired name, or the old side of a rename, is never asked for again: a branch
   that adds a field of that name would read (or write) the retired field's
   bytes. tools/check_save_names.py refuses the literal case at build time; this
   catches a name a macro argument carries. inc-cjos0 phase 7e (F01, F02). */
static bool v1NameBarred(const std::string &scope, const std::string &name)
  {
    if (v1NameRetired(scope, name))
      return true;
    for (const RenamedFieldName *rn = RENAMED_FIELD_NAMES; rn->scope; rn++)
      if (scope == rn->scope && name == rn->oldName)
        return true;
    return false;
  }

static void v1RefuseBarred(const char *what, const char *name)
  {
    fprintf(stderr,
        "incursion: refusing to %s: field \"%s\" in scope \"%s\" is a retired "
        "name, or the old name of a rename (tools/retired_field_names.txt)\n",
        what, name, v1Path.c_str());
    throw ECORRUPT;
  }

const char *Registry::v1MemText = NULL;
static std::vector<std::string> v1FvMembers;   /* INCURSION_FIELD_VALUES: the member text of each field written, in order */
static bool v1FvOn(void);
static void v1FvMember(void)
  {
    if (v1FvOn())
      v1FvMembers.push_back(Registry::v1MemText ? Registry::v1MemText : "-");
    Registry::v1MemText = NULL;
  }

static uint16 v1WNameId(const char *name)
  {
    if (v1NameBarred(v1Path, name))
      v1RefuseBarred("write a save", name);
    std::string key = v1NameKey(v1Path, name);
    uint16 id;
    std::map<std::string, uint16>::iterator it = v1WIds.find(key);
    if (it != v1WIds.end())
      id = it->second;
    else
      {
        if (v1WNames.size() >= 0xFFFF)
          { Error("SaveV1: more than 65535 distinct field names in one group"); throw ECORRUPT; }
        id = (uint16)(v1WNames.size() + 1);
        V1NameRow row; row.scope = v1Path; row.name = name;
        v1WNames.push_back(row);
        v1WIds[key] = id;
      }
    v1FvMember();
    v1WSeenCheck(id);
#ifdef DEBUG
    /* inc-cjos0: INCURSION_NAMES_PLANT=dup writes the third name of a group
       twice, so tools/check_field_names.sh can watch the refusal fire. */
    static const char *plant = getenv("INCURSION_NAMES_PLANT");
    if (plant && !strcmp(plant, "dup") && ++v1WCalls == 3)
      v1WSeenCheck(id);
#endif
    return id;
  }

static void v1PutU16(V1Buf *b, const char *name)
  {
    ASSERT(b == &v1Out);
    v1PutU16(b, v1WNameId(name));
  }

/* The name table, as one record at the end of the group:
   u8 V1_REC_NAMES, u32 0 (handle), u32 length, then per name
   u16 id, u16 scopeLen, scope, u16 nameLen, name. */
static void v1WriteNameTable(void)
  {
    V1Buf t = {};
    try
      {
        for (size_t i = 0; i != v1WNames.size(); i++)
          {
            const V1NameRow &row = v1WNames[i];
            if (row.scope.size() > 0xFFFF || row.name.size() > 0xFFFF)
              throw ECORRUPT;
            v1PutU16(&t, (uint16)(i + 1));
            v1PutU16(&t, (uint16)row.scope.size());
            v1Put(&t, row.scope.data(), row.scope.size());
            v1PutU16(&t, (uint16)row.name.size());
            v1Put(&t, row.name.data(), row.name.size());
          }
        v1PutU8(&v1Out, V1_REC_NAMES);
        v1PutU32(&v1Out, 0);
        v1PutU32(&v1Out, (uint32)t.len);
        if (t.len)
          v1Put(&v1Out, t.p, t.len);
      }
    catch (...) { v1BufFree(&t); throw; }
    v1BufFree(&t);
  }

/* -- retired and renamed names (inc/SaveRetiredNames.h) -------------------- */

static bool v1NameRetired(const std::string &scope, const std::string &name)
  {
    for (const RetiredFieldName *r = RETIRED_FIELD_NAMES; r->scope; r++)
      if (scope == r->scope && name == r->name)
        return true;
#ifdef DEBUG
    /* inc-cjos0: INCURSION_RETIRED_EXTRA="scope:name,scope:name" retires more
       names for one run, so tools/check_field_names.sh can watch a retired
       name pass. */
    const char *x = getenv("INCURSION_RETIRED_EXTRA");
    if (x)
      {
        std::string list = x, item;
        size_t a = 0;
        while (a <= list.size())
          {
            size_t b = list.find(',', a);
            if (b == std::string::npos) b = list.size();
            item = list.substr(a, b - a);
            if (item == scope + ":" + name)
              return true;
            a = b + 1;
          }
      }
#endif
    return false;
  }

/* -- the reader's name table -----------------------------------------------*/

static bool v1RFindDirect(const std::string &scope, const char *name, uint16 *id)
  {
    std::map<std::string, uint16>::iterator it = v1RIds.find(v1NameKey(scope, name));
    if (it != v1RIds.end())
      { *id = it->second; return true; }
    if (!v1RLegacy)
      return false;
    /* A computed run of a revision 3-6 file: tag base+i is "<name>#<i>". */
    const char *h = strrchr(name, '#');
    if (!h || h == name || !h[1])
      return false;
    unsigned long idx = 0;
    for (const char *c = h + 1; *c; c++)
      {
        if (*c < '0' || *c > '9' || idx > 0xFFFFUL)
          return false;
        idx = idx * 10 + (unsigned long)(*c - '0');
      }
    size_t blen = (size_t)(h - name);
    for (size_t i = 0; i != LEGACY_TAG_RANGE_COUNT; i++)
      {
        const LegacyTagRange &r = LEGACY_TAG_RANGES[i];
        if (scope == r.scope && strlen(r.name) == blen && !strncmp(r.name, name, blen) &&
            idx < r.count && r.baseTag + idx <= 0xFFFFUL)
          { *id = (uint16)(r.baseTag + idx); return true; }
      }
    return false;
  }

static bool v1RFind(const std::string &scope, const char *name, uint16 *id)
  {
    if (v1RFindDirect(scope, name, id))
      return true;
    for (const RenamedFieldName *rn = RENAMED_FIELD_NAMES; rn->scope; rn++)
      if (scope == rn->scope)
        {
          if (!strcmp(name, rn->newName) && v1RFindDirect(scope, rn->oldName, id))
            return true;
          if (!strcmp(name, rn->oldName) && v1RFindDirect(scope, rn->newName, id))
            return true;
        }
    return false;
  }

/* May the reader ignore an entry no field list asked for? */
static bool v1RIgnorable(uint16 id)
  {
    if (!v1RLegacy)
      {
        std::map<uint16, V1NameRow>::iterator it = v1RById.find(id);
        return it != v1RById.end() && v1NameRetired(it->second.scope, it->second.name);
      }
    for (size_t i = 0; i != LEGACY_TAG_ROW_COUNT; i++)
      {
        const LegacyTagRow &r = LEGACY_TAG_ROWS[i];
        if (r.tag == id && v1RRev >= r.revLo && v1RRev <= r.revHi && v1NameRetired(r.scope, r.name))
          return true;
      }
    return false;
  }

static void v1RDescribe(uint16 id, char *out, size_t n)
  {
    std::map<uint16, V1NameRow>::iterator it = v1RLegacy ? v1RById.end() : v1RById.find(id);
    if (it != v1RById.end())
      snprintf(out, n, "\"%s\" in scope \"%s\"", it->second.name.c_str(), it->second.scope.c_str());
    else
      snprintf(out, n, "id %u", (unsigned)id);
  }

static bool v1ReadStr(const uint8 *p, size_t len, size_t *pos, std::string *out)
  {
    uint16 l;
    if (*pos + 2 > len)
      return false;
    memcpy(&l, p + *pos, 2); *pos += 2;
    if (l > len - *pos)
      return false;
    out->assign((const char*)(p + *pos), l); *pos += l;
    return true;
  }

/* Build the reader's table for one group: from the group's own name-table
   record (revision 7), or from the frozen legacy table (revisions 3-6). The
   records are walked by length alone, before any field is read. */
static void v1BuildReaderNames(const uint8 *buf, size_t len, int32 objCount, uint32 rev)
  {
    v1RIds.clear();
    v1RById.clear();
    v1RRev = rev;
    v1RLegacy = rev < 7;
    if (v1RLegacy)
      {
        for (size_t i = 0; i != LEGACY_TAG_ROW_COUNT; i++)
          {
            const LegacyTagRow &r = LEGACY_TAG_ROWS[i];
            if (rev >= r.revLo && rev <= r.revHi)
              v1RIds[v1NameKey(r.scope, r.name)] = (uint16)r.tag;
          }
        return;
      }
    size_t pos = 0;
    bool found = false;
    for (int32 i = 0; i != objCount; i++)
      {
        uint32 recLen;
        if (pos + 9 > len)
          throw ECORRUPT;
        memcpy(&recLen, buf + pos + 5, 4);
        uint8 type = buf[pos];
        pos += 9;
        if (recLen > len - pos)
          throw ECORRUPT;
        if (type == V1_REC_NAMES)
          {
            if (found)
              throw ECORRUPT;   /* two name tables */
            found = true;
            size_t q = 0;
            while (q != recLen)
              {
                uint16 id;
                V1NameRow row;
                if (q + 2 > recLen)
                  throw ECORRUPT;
                memcpy(&id, buf + pos + q, 2); q += 2;
                if (!id || !v1ReadStr(buf + pos, recLen, &q, &row.scope) ||
                    !v1ReadStr(buf + pos, recLen, &q, &row.name) || row.name.empty())
                  throw ECORRUPT;
                if (v1RById.count(id) || v1RIds.count(v1NameKey(row.scope, row.name.c_str())))
                  throw ECORRUPT;   /* an id or a (scope, name) twice */
                v1RById[id] = row;
                v1RIds[v1NameKey(row.scope, row.name.c_str())] = id;
              }
          }
        pos += recLen;
      }
    if (!found)
      throw ECORRUPT;   /* a revision 7 group always ends with its name table */
  }

/* -- the pending resource memory segment (phase 4) ------------------------*/

/* One parsed memory row, held between the record read and the deferred
   placement. The payload is copied out of the group buffer because
   LoadGroupV1 frees that buffer before SaveV1_ResolveNames() runs. */
#define V1_SEG_MAX_PAY 13   /* the largest packed row payload (MonMem) */

struct V1SegRow {
    uint8  kind;                 /* 0 MonMem, 1 ItemMem, 2 EffMem, 3 RegMem */
    uint32 position;             /* its position in that array, SAVE numbering */
    uint8  payLen;
    uint8  pay[V1_SEG_MAX_PAY];
};

/* Per-slot pending state: what the segment record carried, plus WHERE the
   placement must land -- captured at record-read time so the -schematest /
   -schemaload drivers place into the object the record loaded into, not
   into some global. */
struct V1Variable {
    uint32 owner;
    uint8 type;
    char name[256];
    int32 value;
};

struct V1SegPending {
    bool variableRecord;
    bool recovered, rawRecovery;
    V1Variable *variables;
    uint32 variableCount;
    bool     present;            /* this slot's record was in the file */
    char   **target;             /* &Game::MDataSeg[slot] of the loaded Game */
    uint32  *sizeTarget;         /* &Game::MDataSegSize[slot] */
    uint8   *script;             /* the script data segment blob (owned) */
    uint32   scriptLen;          /* its saved length (== saved szDataSeg) */
    V1SegRow *rows;              /* owned */
    uint32   rowCount;
};

static V1SegPending v1Seg[MAX_MODULES];

/* The module manifest is parsed while the save group still owns its input
   buffer, then consumed by later phases after the modules have reloaded.
   Keep owned copies here, beside the pending segment state with the same
   lifetime. */
struct V1ManifestPending {
    bool    present;
    uint32  lengths[21];
    char  **names;              /* owned, in pool/position wire order */
    uint32  nameCount;
};

static V1ManifestPending v1Manifest[MAX_MODULES];
/* True once a v1 Game record's segment loop ran this load: the deferred
   placement then DEMANDS a record for every loaded module (a module whose
   record is missing would otherwise play with a NULL MDataSeg). */
static bool v1SegSawGame;

/* -- coverage (DEBUG, save direction only) --------------------------------*/

struct SchemaPad { uint32 off, len; };
struct SchemaPin { const char *cls; size_t size;
                   const SchemaPad *pads; int npads; };
/* One row per archived class. size pins sizeof(Class): a member added or
   removed by upstream moves it and the v1 field list must be revisited ON
   PURPOSE (add the FIELD_/FIELD_SKIP line, re-pin). pads lists the byte
   ranges the compiler leaves between members plus the vptr at offset 0;
   the failing check PRINTS the actual uncovered ranges, so filling a row
   is mechanical. Anything uncovered, double-covered, or outside its pinned
   pad is an Error() naming class, offset and length.

   The lookup key is ObjectSize(), NEVER typeSize(): the two disagree on the
   purpose-preserved upstream defects (spec risk 3) -- typeSize(T_STAFF)
   returns sizeof(Weapon) while the placement-new switch constructs a bare
   Item, and typeSize's default returns sizeof(Item) for T_COIN while the
   switch news a Coin. ObjectSize() reports the class the object really is.

   ROW SELECTION does not use ObjectSize() alone. v1CovBegin (below) first
   maps the record's Type byte to a class name through v1PinClassForType,
   which is a direct transcription of the placement-new switch in
   Registry::LoadGroup (src/Registry.cpp:941-983) and Registry::LoadGroupV1
   (src/SaveV1.cpp, "the placement-new switch, as LoadGroup's"): several
   Type bytes construct the SAME C++ class -- T_CHEST and T_CONTAIN both
   placement-new a Container, T_WEAPON/T_BOW/T_MISSILE all placement-new a
   Weapon, T_ARMOUR/T_SHIELD/T_GAUNTLETS/T_BOOTS all placement-new an
   Armour, T_STATUE/T_FIGURE/T_CORPSE all placement-new a Corpse -- and
   every one of those aliases must resolve to the ONE row for its class.
   size is then a CROSS-CHECK against that row, not the selector: a
   mismatch is a fatal SCHEMA COVERAGE finding (upstream moved the class
   without the field list being revisited), never a silent fall-through to
   another row. Before this, the code matched by (size, type) exact-match
   then size-only fallback; several 232-byte rows shared that size, so a
   real T_CONTAIN or T_BOW record -- built via an alias this table's single
   `type` field never named -- fell through to whichever 232-byte row
   happened to sit first in the array, and any of that row's pinned pads
   that the falling-through object's own fields actually covered fired a
   false "pinned pad is covered by a field" fatal (inc-review, Task 5
   follow-up). T_STAFF is the one alias the placement-new switch does NOT
   list for Weapon (T_MISSILE/T_BOW/T_WEAPON only) -- v1PinClassForType
   mirrors that omission and maps T_STAFF to Item, matching what actually
   gets constructed: a staff record loads as a bare Item. Its QItem/Weapon-
   range tags are now a REFUSAL, not a skip -- phase 6 made an unknown tag
   ECORRUPT at v1PopFrame, and a bare Item never asks for them. This is
   unreachable today (no T_STAFF record exists until Task 10 converts an old
   save that names one), it is a preserved v0 quirk (spec risk 3, see above),
   and the shipping module declares every staff resource T_WEAPON at compile
   time -- but a save that outlived a staff's removal from a module, or
   hand-crafted test data, could still carry a T_STAFF record. Task 10's
   convert-guard must know this when it reasons about which old records
   are safe to carry forward. */

/* Sizes and pad rows are not written here. tools/gen_record_layout.py asks
   the compiler for them on every build (build_macos.sh runs it first) and
   writes LAYOUT_<Class>_SIZE and LAYOUT_<Class>_PADS into RecordLayout.h: the
   vptr and each byte no data member covers. A member the field list does not
   save must carry FIELD_SKIP, or the coverage check below fails on it. Where
   the compiler cannot dump layouts, LAYOUT_MEASURED is 0 and the check reports
   "not measured" instead of passing (inc-cjos0 phase 8a). */
#if LAYOUT_MEASURED
static_assert(sizeof(Item) == LAYOUT_Item_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(QItem) == LAYOUT_QItem_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Food) == LAYOUT_Food_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Corpse) == LAYOUT_Corpse_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Container) == LAYOUT_Container_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Weapon) == LAYOUT_Weapon_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Coin) == LAYOUT_Coin_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Armour) == LAYOUT_Armour_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Creature) == LAYOUT_Creature_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Monster) == LAYOUT_Monster_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Character) == LAYOUT_Character_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Player) == LAYOUT_Player_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Feature) == LAYOUT_Feature_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Door) == LAYOUT_Door_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Trap) == LAYOUT_Trap_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Portal) == LAYOUT_Portal_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Map) == LAYOUT_Map_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Game) == LAYOUT_Game_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");
static_assert(sizeof(Module) == LAYOUT_Module_SIZE,
              "RecordLayout.h is stale: rebuild with build_macos.sh");

static const SchemaPad ItemPads[] = { LAYOUT_Item_PADS };
static const SchemaPad QItemPads[] = { LAYOUT_QItem_PADS };
static const SchemaPad FoodPads[] = { LAYOUT_Food_PADS };
static const SchemaPad CorpsePads[] = { LAYOUT_Corpse_PADS };
static const SchemaPad ContainerPads[] = { LAYOUT_Container_PADS };
static const SchemaPad WeaponPads[] = { LAYOUT_Weapon_PADS };
static const SchemaPad CoinPads[] = { LAYOUT_Coin_PADS };
static const SchemaPad ArmourPads[] = { LAYOUT_Armour_PADS };
static const SchemaPad CreaturePads[] = { LAYOUT_Creature_PADS };
static const SchemaPad MonsterPads[] = { LAYOUT_Monster_PADS };
static const SchemaPad CharacterPads[] = { LAYOUT_Character_PADS };
static const SchemaPad PlayerPads[] = { LAYOUT_Player_PADS };
static const SchemaPad FeaturePads[] = { LAYOUT_Feature_PADS };
static const SchemaPad DoorPads[] = { LAYOUT_Door_PADS };
static const SchemaPad TrapPads[] = { LAYOUT_Trap_PADS };
static const SchemaPad PortalPads[] = { LAYOUT_Portal_PADS };
static const SchemaPad MapPads[] = { LAYOUT_Map_PADS };
static const SchemaPad GamePads[] = { LAYOUT_Game_PADS };
static const SchemaPad ModulePads[] = { LAYOUT_Module_PADS };

#define SCHEMA_PIN(C) { #C, sizeof(C), C##Pads, \
                        (int)(sizeof(C##Pads)/sizeof(C##Pads[0])) }
static const SchemaPin SchemaPins[] = {
    SCHEMA_PIN(Item),
    SCHEMA_PIN(QItem),
    SCHEMA_PIN(Food),
    SCHEMA_PIN(Corpse),
    SCHEMA_PIN(Container),
    SCHEMA_PIN(Weapon),
    SCHEMA_PIN(Coin),
    SCHEMA_PIN(Armour),
    SCHEMA_PIN(Creature),
    SCHEMA_PIN(Monster),
    SCHEMA_PIN(Character),
    SCHEMA_PIN(Player),
    SCHEMA_PIN(Feature),
    SCHEMA_PIN(Door),
    SCHEMA_PIN(Trap),
    SCHEMA_PIN(Portal),
    SCHEMA_PIN(Map),
    SCHEMA_PIN(Game),
    SCHEMA_PIN(Module),
};

/* Embedded structs whose own compiler padding an embed may leave. An embed no
   longer marks its whole range covered: the FIELD_ lines inside it mark their
   own bytes, and v1CovCloseEmbed requires every other byte to be this struct's
   padding, generated like the class pads above. The first column is the embed's
   name as the field list gives it. An embed listed here or in SchemaStrictWrappers
   is STRICT. Every other embed (a FIELD_OBJ over a sub-object whose bytes other
   code saves, ClassID, Tattoos, the Map and Res lists) still marks its whole range
   covered, as before phase 8b. */
#define SCHEMA_EMBED_TYPES(X) \
    X("JournalInfo", JournalInfoType) \
    X("GameTimeInfo", GameTimeInfoType) \
    X("QuickKey", QuickKey)

/* Embeds that wrap an array of strict things and hold no struct of their own:
   no padding, and they must not hide an inner member either. */
static const char *const SchemaStrictWrappers[] = { "Macros", "QuickKeys", "MessageQueue" };

struct SchemaEmbed { const char *name; const SchemaPad *pads; };
#define X(N, T) \
    static_assert(sizeof(T) == LAYOUT_EMBED_##T##_SIZE, \
                  "RecordLayout.h is stale: rebuild with build_macos.sh"); \
    static const SchemaPad T##EmbedPads[] = { LAYOUT_EMBED_##T##_PADS { 0, 0 } };
SCHEMA_EMBED_TYPES(X)
#undef X
#define X(N, T) { N, T##EmbedPads },
static const SchemaEmbed SchemaEmbeds[] = { SCHEMA_EMBED_TYPES(X) };
#undef X
#else
static const SchemaPin SchemaPins[1] = { { NULL, 0, NULL, 0 } };
#endif

/* The members of String that V1Str accounts for. V1Str saves a String by its
   text, so no FIELD_ line exists per member: it marks the whole String covered.
   tools/gen_record_layout.py fails the build when the compiler's member list
   for String (inc/Base.h) differs from this one, naming the member. */
#define V1STR_MEMBERS "Canary", "Buffer", "Length"
#define SCHEMA_NPINS ((int)(sizeof(SchemaPins)/sizeof(SchemaPins[0])) - (LAYOUT_MEASURED ? 0 : 1))

/* Maps a record's Type byte to the class its row is filed under, by
   transcribing the placement-new switch's arms (Registry::LoadGroup,
   src/Registry.cpp:941-983, and Registry::LoadGroupV1, src/SaveV1.cpp)
   exactly -- see the SchemaPin comment above for why this replaced the old
   (size, type) exact-match / size-only-fallback selector, and for the
   T_STAFF arm's absence below. Returns NULL only for a Type neither switch
   constructs; such a record never reaches v1CovBegin, because the writer
   only ever sees objects the registry holds. */
static const char* v1PinClassForType(int16 type)
  {
    switch (type)
      {
        case T_GAME:     return "Game";
        case T_MAP:      return "Map";
        case T_MODULE:   return "Module";
        case T_MONSTER:  return "Monster";
        case T_PLAYER:   return "Player";
        case T_PORTAL:   return "Portal";
        case T_DOOR:     return "Door";
        case T_TRAP:     return "Trap";
        case T_FEATURE:  return "Feature";
        case T_CHEST:    case T_CONTAIN:  return "Container";
        case T_COIN:     return "Coin";
        case T_FOOD:     return "Food";
        case T_STATUE:   case T_FIGURE:   case T_CORPSE:
          return "Corpse";
        case T_MISSILE:  case T_BOW:      case T_WEAPON:
          return "Weapon";
        case T_ARMOUR:   case T_SHIELD:   case T_GAUNTLETS: case T_BOOTS:
          return "Armour";
        default:
          /* T_STAFF deliberately falls through to here: it is absent from
             both placement-new switches' own Weapon arm, so a T_STAFF
             record actually placement-news a bare Item (spec risk 3;
             see the SchemaPin comment). */
          if (type >= T_FIRSTITEM && type <= T_LASTITEM)
            return "Item";
          return NULL;
      }
  }

static const SchemaPin* v1FindPinByClass(const char *cls)
  {
    for (int i = 0; i != SCHEMA_NPINS; i++)
      if (!strcmp(SchemaPins[i].cls, cls))
        return &SchemaPins[i];
    return NULL;
  }

#ifdef DEBUG
struct V1Cov {
    uint8 *map;                    /* one byte per object byte */
    size_t len;
    const char *base;              /* the object being written */
    const SchemaPin *pin;          /* NULL when no row matched */
    const char *cls;
    struct { size_t off, len; const SchemaPad *pads; const char *name; bool strict; }
        open[V1_MAX_DEPTH];        /* embed ranges */
    int openDepth;
};
static V1Cov v1Cov;
#endif

static long v1CovFindings;         /* per -schematest run; never reset by a
                                      single record */

static void v1CovBegin(Object *o)
  {
#ifdef DEBUG
#if !LAYOUT_MEASURED
    /* No record layout from this compiler: say so once and measure nothing.
       v1Cov.map stays NULL, so every v1Cov* call below is a no-op. */
    static bool said;
    if (!said)
      { said = true;
        fprintf(stderr, "coverage: record layout not measured on this compiler\n"); }
    (void)o;
    return;
#else
    size_t sz = o->ObjectSize();
    v1Cov.map = (uint8*) calloc(1, sz);
    v1Cov.len = sz;
    v1Cov.base = (const char*) o;
    v1Cov.openDepth = 0;
    v1Cov.pin = NULL;
    v1Cov.cls = "?";
    /* Select the row by what the record's Type byte ACTUALLY constructs
       (v1PinClassForType, a transcription of the placement-new switch),
       never by ObjectSize() alone -- see the SchemaPin comment for why.
       size is then a cross-check, not the selector: a real mismatch (the
       class moved and the field list was not revisited) is its own fatal
       finding, distinct from "no row at all" so the two are never
       conflated in the log. */
    {
      const char *cls = v1PinClassForType((int16)o->Type);
      const SchemaPin *p = cls ? v1FindPinByClass(cls) : NULL;
      if (p && p->size == sz)
        { v1Cov.pin = p; v1Cov.cls = p->cls; }
      else if (p)
        {
          v1CovFindings++;
          Error("SCHEMA COVERAGE: %s: pin row size %lu does not match "
                "ObjectSize() %lu for a real type %d object -- the class "
                "moved and its field list needs revisiting",
                p->cls, (unsigned long)p->size, (unsigned long)sz,
                (int)o->Type);
        }
      else
        {
          v1CovFindings++;
          Error("SCHEMA COVERAGE: no pin row for class of size %lu (type %d)",
                (unsigned long)sz, (int)o->Type);
        }
    }
#endif
#else
    (void)o;
#endif
  }

static bool v1CovInsideOpen(size_t b)
  {
    for (int i = 0; i != v1Cov.openDepth; i++)
      if (!v1Cov.open[i].strict &&
          b >= v1Cov.open[i].off && b < v1Cov.open[i].off + v1Cov.open[i].len)
        return true;
    return false;
  }

static void v1CovMark(const void *p, size_t size)
  {
#ifdef DEBUG
    if (!v1Cov.map || !size)
      return;
    const char *cp = (const char*) p;
    if (cp < v1Cov.base || cp + size > v1Cov.base + v1Cov.len)
      return;   /* a stack temporary or other out-of-object staging: legal */
    size_t off = (size_t)(cp - v1Cov.base);
    for (size_t b = off; b != off + size; b++)
      {
        if (v1Cov.map[b])
          {
            if (v1CovInsideOpen(b))
              continue;      /* redundant mark inside an open whole-range embed: legal */
            v1CovFindings++;
            Error("SCHEMA COVERAGE: %s: byte at offset %lu is covered twice",
                  v1Cov.cls, (unsigned long)b);
            return;
          }
        v1Cov.map[b] = 1;
      }
#else
    (void)p; (void)size;
#endif
  }

static void v1CovOpenEmbed(const char *name, const void *p, size_t size)
  {
#ifdef DEBUG
    if (!v1Cov.map)
      return;
    const char *cp = (const char*) p;
    size_t off = 0, len = 0;
    bool inside = cp >= v1Cov.base && cp + size <= v1Cov.base + v1Cov.len;
    if (inside)
      {
        off = (size_t)(cp - v1Cov.base);
        len = size;
      }
    if (v1Cov.openDepth < V1_MAX_DEPTH)
      {
        const SchemaPad *pads = NULL;
        bool strict = false;
#if LAYOUT_MEASURED
        for (size_t i = 0; i != sizeof(SchemaStrictWrappers)/sizeof(SchemaStrictWrappers[0]); i++)
          if (!strcmp(SchemaStrictWrappers[i], name))
            strict = true;
        for (size_t i = 0; i != sizeof(SchemaEmbeds)/sizeof(SchemaEmbeds[0]); i++)
          if (!strcmp(SchemaEmbeds[i].name, name))
            { pads = SchemaEmbeds[i].pads; strict = true; }
#endif
        if (inside && !strict)
          v1CovMark(p, size);   /* whole-range embed: interior padding too */
        v1Cov.open[v1Cov.openDepth].strict = strict;
        v1Cov.open[v1Cov.openDepth].off = off;
        v1Cov.open[v1Cov.openDepth].len = len;
        v1Cov.open[v1Cov.openDepth].pads = pads;
        v1Cov.open[v1Cov.openDepth].name = name;
        v1Cov.openDepth++;
      }
#else
    (void)name; (void)p; (void)size;
#endif
  }

/* An embed does not mark its range covered; the FIELD_ lines inside it do.
   At close, each byte of the range must be covered by one of them or be the
   embedded struct's own padding (the generated rows for its name). The padding
   is then marked covered, so an enclosing embed (QuickKeys over its elements)
   sees every byte accounted for and cannot hide an inner member. */
static void v1CovCloseEmbed(void)
  {
#ifdef DEBUG
    if (!v1Cov.map || v1Cov.openDepth <= 0)
      return;
    v1Cov.openDepth--;
    if (!v1Cov.open[v1Cov.openDepth].strict)
      return;
    size_t off = v1Cov.open[v1Cov.openDepth].off, len = v1Cov.open[v1Cov.openDepth].len;
    const SchemaPad *pads = v1Cov.open[v1Cov.openDepth].pads;
    if (pads)
      for (; pads->len; pads++)
        for (uint32 b = 0; b != pads->len; b++)
          if (pads->off + b < len && !v1Cov.map[off + pads->off + b])
            v1Cov.map[off + pads->off + b] = 1;
    size_t b = 0;
    while (b != len)
      {
        if (v1Cov.map[off + b])
          { b++; continue; }
        size_t start = b;
        while (b != len && !v1Cov.map[off + b])
          b++;
        v1CovFindings++;
        Error("SCHEMA COVERAGE: %s: embed %s: uncovered bytes at offset %lu, length %lu "
              "(offset %lu in the embed)",
              v1Cov.cls, v1Cov.open[v1Cov.openDepth].name,
              (unsigned long)(off + start), (unsigned long)(b - start),
              (unsigned long)start);
        for (size_t k = start; k != b; k++)
          v1Cov.map[off + k] = 1;   /* one finding per gap, not one per enclosing embed */
      }
#endif
  }

static void v1CovEnd(void)
  {
#ifdef DEBUG
    if (!v1Cov.map)
      return;
    /* Compare the uncovered set against the pinned pads, exactly. */
    uint8 *want = (uint8*) calloc(1, v1Cov.len);
    if (v1Cov.pin)
      for (int i = 0; i != v1Cov.pin->npads; i++)
        {
          const SchemaPad *pad = &v1Cov.pin->pads[i];
          for (uint32 b = 0; b != pad->len && pad->off + b < v1Cov.len; b++)
            want[pad->off + b] = 1;
        }
    size_t b = 0;
    while (b != v1Cov.len)
      {
        bool covered = v1Cov.map[b] != 0, padded = want[b] != 0;
        if (covered == !padded)
          { b++; continue; }
        size_t start = b;
        while (b != v1Cov.len &&
               (v1Cov.map[b] != 0) == covered && (want[b] != 0) == padded)
          b++;
        v1CovFindings++;
        if (!covered)
          Error("SCHEMA COVERAGE: %s: uncovered bytes at offset %lu, length %lu",
                v1Cov.cls, (unsigned long)start, (unsigned long)(b - start));
        else
          Error("SCHEMA COVERAGE: %s: pinned pad at offset %lu, length %lu is covered by a field",
                v1Cov.cls, (unsigned long)start, (unsigned long)(b - start));
      }
    free(want);
    free(v1Cov.map);
    v1Cov.map = NULL;
#endif
  }

/* ------------------------------------------------------------------------ */
/*                              teardown                                    */
/* ------------------------------------------------------------------------ */

static void v1QueuesFree(void)
  {
    free(v1.slotQ); v1.slotQ = NULL; v1.slotQCount = v1.slotQCap = 0;
    free(v1.statQ); v1.statQ = NULL; v1.statQCount = v1.statQCap = 0;
  }

static void v1FramesFree(void)
  {
    while (v1FrameDepth > 0)
      {
        v1FrameDepth--;
        free(v1Frames[v1FrameDepth].ents);
        v1Frames[v1FrameDepth].ents = NULL;
        v1Frames[v1FrameDepth].count = 0;
      }
  }

static void v1WriterTeardown(void)
  {
    v1.mode = V1_OFF;
    v1.wEmbedDepth = 0;
    v1BufFree(&v1Out);
    v1NamesReset();
    v1PathReset();
#ifdef DEBUG
    free(v1Cov.map);
    v1Cov.map = NULL;
#endif
  }

static void v1ReaderTeardown(void)
  {
    v1.mode = V1_OFF;
    v1FramesFree();
    v1NamesReset();
    v1PathReset();
  }

static void v1SegFree(void)
  {
    for (int i = 0; i != MAX_MODULES; i++)
      {
        V1ManifestPending *mp = &v1Manifest[i];
        if (mp->names)
          {
            for (uint32 k = 0; k != mp->nameCount; k++)
              free(mp->names[k]);
            free(mp->names);
          }
        memset(mp, 0, sizeof(*mp));

        V1SegPending *sp = &v1Seg[i];
        free(sp->variables);
        free(sp->rows);
        free(sp->script);
        memset(sp, 0, sizeof(*sp));
      }
    v1SegSawGame = false;
  }

/* The resolve state (queues + pending manifests and memory segments)
   outlives LoadGroupV1 on purpose: SaveV1_ResolveNames() consumes it after
   the module reload. */
static void v1ResolveTeardown(void)
  {
    v1QueuesFree();
    v1SegFree();
  }

/* RAII: however SaveGroupV1/LoadGroupV1 leave, the context is not left
   armed -- a later, unrelated Serialize call must not see V1Active(). */
struct V1SaveScope {
    bool *saving;
    V1SaveScope(bool *s) : saving(s) {}
    ~V1SaveScope() { *saving = false; v1WriterTeardown(); }
};

struct V1LoadScope {
    bool committed;
    V1LoadScope() : committed(false) {}
    ~V1LoadScope()
      {
        v1ReaderTeardown();
        if (!committed)
          v1ResolveTeardown();
      }
};

/* ------------------------------------------------------------------------ */
/*                    resource pools and the manifest                       */
/* ------------------------------------------------------------------------ */

struct V1Pool { char *base; size_t stride; int32 count; };

static bool V1GetPool(Module *mod, int pool, V1Pool *out)
  {
    switch (pool)
      {
        case SP_MON: out->base=(char*)mod->QMon; out->stride=sizeof(TMonster);   out->count=mod->szMon; return true;
        case SP_ITM: out->base=(char*)mod->QItm; out->stride=sizeof(TItem);      out->count=mod->szItm; return true;
        case SP_FEA: out->base=(char*)mod->QFea; out->stride=sizeof(TFeature);   out->count=mod->szFea; return true;
        case SP_EFF: out->base=(char*)mod->QEff; out->stride=sizeof(TEffect);    out->count=mod->szEff; return true;
        case SP_ART: out->base=(char*)mod->QArt; out->stride=sizeof(TArtifact);  out->count=mod->szArt; return true;
        case SP_QUE: out->base=(char*)mod->QQue; out->stride=sizeof(TQuest);     out->count=mod->szQue; return true;
        case SP_DGN: out->base=(char*)mod->QDgn; out->stride=sizeof(TDungeon);   out->count=mod->szDgn; return true;
        case SP_ROU: out->base=(char*)mod->QRou; out->stride=sizeof(TRoutine);   out->count=mod->szRou; return true;
        case SP_NPC: out->base=(char*)mod->QNPC; out->stride=sizeof(TNPC);       out->count=mod->szNPC; return true;
        case SP_CLA: out->base=(char*)mod->QCla; out->stride=sizeof(TClass);     out->count=mod->szCla; return true;
        case SP_RAC: out->base=(char*)mod->QRac; out->stride=sizeof(TRace);      out->count=mod->szRac; return true;
        case SP_DOM: out->base=(char*)mod->QDom; out->stride=sizeof(TDomain);    out->count=mod->szDom; return true;
        case SP_GOD: out->base=(char*)mod->QGod; out->stride=sizeof(TGod);       out->count=mod->szGod; return true;
        case SP_REG: out->base=(char*)mod->QReg; out->stride=sizeof(TRegion);    out->count=mod->szReg; return true;
        case SP_TER: out->base=(char*)mod->QTer; out->stride=sizeof(TTerrain);   out->count=mod->szTer; return true;
        case SP_TXT: out->base=(char*)mod->QTxt; out->stride=sizeof(TText);      out->count=mod->szTxt; return true;
        case SP_VAR: out->base=(char*)mod->QVar; out->stride=sizeof(TVariable);  out->count=mod->szVar; return true;
        case SP_TEM: out->base=(char*)mod->QTem; out->stride=sizeof(TTemplate);  out->count=mod->szTem; return true;
        case SP_FLA: out->base=(char*)mod->QFla; out->stride=sizeof(TFlavor);    out->count=mod->szFla; return true;
        case SP_BEV: out->base=(char*)mod->QBev; out->stride=sizeof(TBehaviour); out->count=mod->szBev; return true;
        case SP_ENC: out->base=(char*)mod->QEnc; out->stride=sizeof(TEncounter); out->count=mod->szEnc; return true;
      }
    return false;
  }

/* Shared by the variable driver and the later save/load placement checks. */
bool ScriptVariableOwner(Module *mod, rID owner, int &array, int32 &position)
  {
    if (((uint32)owner >> 24) != 1)
      return false;
    uint32 index = (uint32)owner & 0x00ffffff;
    for (int p = SP_MON; p <= SP_ENC; ++p)
      {
        V1Pool pool;
        if (!V1GetPool(mod, p, &pool) || pool.count < 0)
          return false;
        if (index < (uint32)pool.count)
          {
            if (!pool.base) return false;
            array = p;
            position = (int32)index;
            return true;
          }
        index -= (uint32)pool.count;
      }
    return false;
  }

bool ValidateScriptVariables(Module *mod, int slot, String &reason)
  {
    reason = "";
    int32 count = 0;
    for (int i = 0; i < mod->Symbols.Total(); ++i)
      if (mod->Symbols[i]->BType == GLOB_VAR || mod->Symbols[i]->BType == RES_VAR)
        ++count;
    if (count && slot != 0)
      reason = Format("module slot %d has %d variable rows; only slot 0 may have variables",
                      slot, (int)count);
    else if (mod->szDataSeg != count * 4)
      reason = Format("szDataSeg=%d; %d variable rows require %d bytes",
                      (int)mod->szDataSeg, (int)count, (int)(count * 4));
    if (reason.GetLength()) return false;
    std::vector<bool> seen(count, false);
    for (int i = 0; i < mod->Symbols.Total(); ++i)
      {
        DebugInfo *d = mod->Symbols[i];
        if (d->BType != GLOB_VAR && d->BType != RES_VAR) continue;
        if (d->Address < 0 || d->Address >= count)
          reason = Format("variable '%.*s' address %d outside 0..%d",
                          31, d->Ident, (int)d->Address, (int)count - 1);
        else if (seen[d->Address])
          reason = Format("variable '%.*s' repeats address %d", 31, d->Ident, (int)d->Address);
        else
          seen[d->Address] = true;
        if (reason.GetLength()) return false;
        int array; int32 position;
        if (d->BType == RES_VAR && !ScriptVariableOwner(mod, d->xID, array, position))
          {
            reason = Format("variable '%.*s' owner 0x%08x is not inside a slot-0 resource array",
                            31, d->Ident, (unsigned)d->xID);
            return false;
          }
      }
    return true;
  }

static bool v1VariableType(uint8 type)
  {
    return type == 2 || type == 3 || type == 4 || type == 5 ||
           type == 7 || type == 8 || type == 9 || type == 10 ||
           type == 11 || type == 12;
  }

static std::vector<DebugInfo*> v1VariableTable(Module *mod)
  {
    std::vector<DebugInfo*> rows(mod->szDataSeg / 4, (DebugInfo*)NULL);
    for (int i = 0; i < mod->Symbols.Total(); ++i)
      {
        DebugInfo *d = mod->Symbols[i];
        if (d->BType == GLOB_VAR || d->BType == RES_VAR)
          rows[d->Address] = d;
      }
    return rows;
  }

static uint32 v1VariableOwner(DebugInfo *d)
  { return d->BType == GLOB_VAR ? 0 : (uint32)d->xID; }

static void v1WriteVariables(Module *mod, const char *seg)
  {
    std::vector<DebugInfo*> table = v1VariableTable(mod);
    V1Buf records = {};
    try
      {
        for (size_t i = 0; i < table.size(); ++i)
          {
            DebugInfo *d = table[i];
            if (!v1VariableType(d->DataType))
              {
                Error("SaveV1: variable owner %u ordinal slot %u recorded '%.*s' found '%.*s': unsupported type %u",
                      v1VariableOwner(d), (unsigned)i, 31, d->Ident, 31, d->Ident,
                      (unsigned)d->DataType);
                throw ECORRUPT;
              }
            size_t len = strnlen(d->Ident, 31);
            int32 value;
            memcpy(&value, seg + i * 4, 4);
            if (d->DataType == DT_HTEXT) value = 0;
            v1PutU32(&records, v1VariableOwner(d));
            v1PutU8(&records, d->DataType);
            v1PutU8(&records, (uint8)len);
            v1Put(&records, d->Ident, len);
            v1PutU32(&records, (uint32)value);
            { extern void V1FvVariable(Module*, DebugInfo*, int32); V1FvVariable(mod, d, value); }
          }
        v1PutU16(&v1Out, "VariableCount");
        v1PutU8(&v1Out, K_U32);
        v1PutU32(&v1Out, (uint32)table.size());
        v1PutU16(&v1Out, "Variables");
        v1PutU8(&v1Out, K_BLOB);
        v1PutU32(&v1Out, (uint32)records.len);
        if (records.len) v1Put(&v1Out, records.p, records.len);
      }
    catch (...) { v1BufFree(&records); throw; }
    v1BufFree(&records);
  }

static const char* V1PoolName(int pool)
  {
    static const char *names[] = {
      "Monster", "Item", "Feature", "Effect", "Artifact", "Quest",
      "Dungeon", "Routine", "NPC", "Class", "Race", "Domain", "God",
      "Region", "Terrain", "Text", "Variable", "Template", "Flavour",
      "Behaviour", "Encounter" };
    if (pool >= 0 && pool <= SP_ENC)
      return names[pool];
    return "?";
  }

static const char* V1ResName(Module *mod, const V1Pool *pool, int32 i)
  {
    Resource *res = (Resource*)(pool->base + (size_t)i * pool->stride);
    const char *nm = mod->GetText(res->Name);
    return nm ? nm : "";
  }

/* The manifest order is a wire constant. The explicit enum checks catch an
   accidental pool-id reorder at compile time; the boundary probes catch a
   disagreement between V1GetPool's switch and Module::__GetResource's walk
   at save time. */
static void v1AssertPoolOrder(Module *mod, const V1Pool pools[21])
  {
    static_assert(SP_MON == 0 && SP_ITM == 1 && SP_FEA == 2 &&
                  SP_EFF == 3 && SP_ART == 4 && SP_QUE == 5 &&
                  SP_DGN == 6 && SP_ROU == 7 && SP_NPC == 8 &&
                  SP_CLA == 9 && SP_RAC == 10 && SP_DOM == 11 &&
                  SP_GOD == 12 && SP_REG == 13 && SP_TER == 14 &&
                  SP_TXT == 15 && SP_VAR == 16 && SP_TEM == 17 &&
                  SP_FLA == 18 && SP_BEV == 19 && SP_ENC == 20,
                  "save manifest pool order is a wire constant");
    uint32 running = 0;
    for (int p = SP_MON; p <= SP_ENC; p++)
      {
        if (pools[p].count < 0)
          throw ECORRUPT;
        if (pools[p].count &&
            (mod->__GetResource((rID)running) !=
                 (Resource*)pools[p].base ||
             mod->__GetResource((rID)(running + pools[p].count - 1)) !=
                 (Resource*)(pools[p].base +
                    (size_t)(pools[p].count - 1) * pools[p].stride)))
          {
            Error("SaveV1: resource pool order disagrees at %s",
                  V1PoolName(p));
            throw ECORRUPT;
          }
        running += (uint32)pools[p].count;
      }
  }

/* Tags inside Game's tag-816 / tag-(1+slot) scope:
     4: K_ARRAY, count 21, element size 4, the pool lengths in wire order.
     5: K_BLOB, for every pool in that order and every position in the pool,
        uint16 name length followed by that many bytes (no NUL).
   Phase 1 deliberately writes these fields only; phase 2 will parse them. */
static void v1WriteModuleManifest(Module *mod)
  {
    V1Pool pools[21];
    uint32 lengths[21];
    for (int p = SP_MON; p <= SP_ENC; p++)
      {
        if (!V1GetPool(mod, p, &pools[p]) || pools[p].count < 0)
          throw ECORRUPT;
        lengths[p] = (uint32)pools[p].count;
      }
    v1AssertPoolOrder(mod, pools);

    v1PutU16(&v1Out, "PoolLengths");
    v1PutU8(&v1Out, K_ARRAY);
    v1PutU32(&v1Out, 21);
    v1PutU32(&v1Out, sizeof(uint32));
    v1Put(&v1Out, lengths, sizeof(lengths));

    V1Buf names;
    memset(&names, 0, sizeof(names));
    try
      {
        for (int p = SP_MON; p <= SP_ENC; p++)
          for (int32 i = 0; i != pools[p].count; i++)
            {
              const char *name = V1ResName(mod, &pools[p], i);
              size_t len = strlen(name);
              if (len > 0xFFFF)
                {
                  Error("SaveV1: %s resource name at position %d is too long",
                        V1PoolName(p), (int)i);
                  throw ECORRUPT;
                }
              v1PutU16(&names, (uint16)len);
              if (len)
                v1Put(&names, name, len);
            }
        if (names.len > 0xFFFFFFFFu)
          throw ECORRUPT;
        v1PutU16(&v1Out, "PoolNames");
        v1PutU8(&v1Out, K_BLOB);
        v1PutU32(&v1Out, (uint32)names.len);
        if (names.len)
          v1Put(&v1Out, names.p, names.len);
      }
    catch (...)
      {
        v1BufFree(&names);
        throw;
      }
    v1BufFree(&names);
  }

/* Before resolving ANY resource reference, verify the append-only premise for
   every manifest the save carried. A shrink is a broken module, whether or
   not this particular save happens to reference the removed position. */
static long v1ManifestPreflight(void)
  {
    long failures = 0;
    for (int slot = 0; slot != MAX_MODULES; slot++)
      {
        V1ManifestPending *mp = &v1Manifest[slot];
        if (!mp->present)
          continue;
        Module *mod = Game::Modules[slot];
        if (!mod)
          {
            failures++;
            fprintf(stderr,
                "incursion: v1 manifest names module slot %d, which did "
                "not load\n", slot);
            continue;
          }
        for (int p = SP_MON; p <= SP_ENC; p++)
          {
            V1Pool pl;
            if (!V1GetPool(mod, p, &pl) || pl.count < 0)
              {
                failures++;
                fprintf(stderr,
                    "incursion: loaded module slot %d has invalid %s "
                    "array geometry\n", slot, V1PoolName(p));
                continue;
              }
            if ((uint32)pl.count < mp->lengths[p])
              {
                failures++;
                fprintf(stderr,
                    "incursion: module slot %d %s array shrank: manifest "
                    "recorded %u entries, loaded module has %u\n",
                    slot, V1PoolName(p), (unsigned)mp->lengths[p],
                    (unsigned)pl.count);
              }
          }
      }
    return failures;
  }

static int v1NameCmp(const void *a, const void *b)
  { return strcmp(*(const char* const*)a, *(const char* const*)b); }

/* The drift rules (docs/SAVE-SCHEMA-SPEC.md, "Drift rules"), run after the
   shrink pre-flight and BEFORE any reference is converted.

   For each array the manifest's names are compared with the loaded module's,
   over positions 0 to (recorded length - 1). The load is refused ONLY on
   positive evidence that entries MOVED. Two shapes count:

     a SLIDE   -- two or more consecutive positions where the name now present
                  is the one the manifest recorded one place EARLIER (an
                  insertion) or one place LATER (a removal). One such match
                  can be coincidence, so one is not enough. Only a position
                  that MISMATCHES counts: a position still holding its
                  recorded name has not moved, whatever its neighbours are
                  called, and Flavour is the one pool with same-case duplicate
                  names to trip over.

     a SHUFFLE -- the compared range holds the same names the manifest
                  recorded, as a multiset, but at least one is elsewhere.

   Everything else loads in silence. One changed name, ten, or every name in
   the array is a rename or a deliberate replacement, and the project rule
   says it MUST load. That is not negotiable and this function MUST NOT grow
   a heuristic that second-guesses it.

   TWO CASES THIS CANNOT SEE, stated so nobody later believes it is total.
   An insertion at the LAST compared position slides exactly one entry inside
   the range, which is one short of a slide; the file cannot tell it from a
   rename. And renaming every entry of an array WHILE reordering it leaves no
   surviving name to line up and no multiset to compare. The build-time order
   ledger sees both, because there they are moved lines in a diff. */
static long v1ManifestDrift(void)
  {
    long failures = 0;
    for (int slot = 0; slot != MAX_MODULES; slot++)
      {
        V1ManifestPending *mp = &v1Manifest[slot];
        Module *mod = Game::Modules[slot];
        if (!mp->present || !mod)
          continue;               /* absent, or the pre-flight refused it */
        uint32 base = 0;
        for (int p = SP_MON; p <= SP_ENC; p++)
          {
            uint32 len = mp->lengths[p];
            V1Pool pl;
            if (!V1GetPool(mod, p, &pl) || pl.count < 0 ||
                (uint32)pl.count < len)
              { base += len; continue; }   /* diagnosed by the pre-flight */

            /* The common case: nothing was renamed and nothing moved. One
               strcmp per recorded position, and no allocation. */
            uint32 firstBad = len;
            for (uint32 i = 0; i != len; i++)
              if (strcmp(mp->names[base + i], V1ResName(mod, &pl, (int32)i)))
                { firstBad = i; break; }
            if (firstBad == len)
              { base += len; continue; }

            int run = 0, dir = 0;
            uint32 runAt = 0;
            for (uint32 i = 0; i != len; i++)
              {
                const char *found = V1ResName(mod, &pl, (int32)i);
                int here = 0;
                if (!strcmp(found, mp->names[base + i]))
                  here = 0;
                else if (i && !strcmp(found, mp->names[base + i - 1]))
                  here = -1;      /* an insertion pushed this one down */
                else if (i + 1 < len && !strcmp(found, mp->names[base + i + 1]))
                  here = 1;       /* a removal pulled this one up */
                if (!here)
                  { run = 0; dir = 0; continue; }
                if (here == dir)
                  run++;
                else
                  { dir = here; run = 1; runAt = i; }
                if (run >= 2)
                  break;
              }
            if (run >= 2)
              {
                failures++;
                fprintf(stderr,
                    "incursion: module slot %d %s array slid at position %u: "
                    "the save's manifest recorded \"%s\" there and the loaded "
                    "module has \"%s\" -- a resource was %s in the middle of "
                    "the array, which the append-only rule forbids\n",
                    slot, V1PoolName(p), (unsigned)runAt,
                    mp->names[base + runAt],
                    V1ResName(mod, &pl, (int32)runAt),
                    dir < 0 ? "inserted" : "removed");
                base += len;
                continue;
              }

            /* Same names, different places: a reorder. */
            const char **rec = (const char**) malloc(len * sizeof(char*));
            const char **cur = (const char**) malloc(len * sizeof(char*));
            if (!rec || !cur)
              { free(rec); free(cur); throw EMEMORY; }
            for (uint32 i = 0; i != len; i++)
              {
                rec[i] = mp->names[base + i];
                cur[i] = V1ResName(mod, &pl, (int32)i);
              }
            qsort(rec, len, sizeof *rec, v1NameCmp);
            qsort(cur, len, sizeof *cur, v1NameCmp);
            bool sameSet = true;
            for (uint32 i = 0; i != len; i++)
              if (strcmp(rec[i], cur[i]))
                { sameSet = false; break; }
            free(rec); free(cur);
            if (sameSet)
              {
                failures++;
                fprintf(stderr,
                    "incursion: module slot %d %s array was reordered: "
                    "position %u recorded \"%s\" and the loaded module has "
                    "\"%s\", with the same names present throughout\n",
                    slot, V1PoolName(p), (unsigned)firstBad,
                    mp->names[base + firstBad],
                    V1ResName(mod, &pl, (int32)firstBad));
              }
            base += len;
          }
      }
    return failures;
  }

/* Convert one plain saved rID through its manifest position. The pre-flight
   above guarantees that rebuilding from the loaded lengths succeeds: every
   covered array position still exists because an array can only have grown.

   EVERY reference goes through here, including one from a file that carries
   no manifest at all. That case is not a formality. The wire value is now
   the rID itself, so an unchecked one reaches Modules[(rID >> 24) - 1] and
   Module::__GetResource straight from the file, and neither is safe to feed
   an arbitrary 32-bit number: a zero slot byte indexes Modules[-1]. The walk
   below is what bounds the index, so it MUST run whether or not a manifest
   supplied the lengths. */
static bool v1ConvertManifestRid(uint32 saved, rID *resolved, bool quiet = false)
  {
    int slot = (int)(saved >> 24) - 1;
    uint32 index = saved & 0x00FFFFFFu;
    if (slot < 0 || slot >= MAX_MODULES)
      {
        if (!quiet) fprintf(stderr,
            "incursion: v1 rID %u names module slot %d outside [0, %d)\n",
            (unsigned)saved, slot, MAX_MODULES);
        return false;
      }
    Module *mod = Game::Modules[slot];
    if (!mod)
      {
        if (!quiet) fprintf(stderr,
            "incursion: v1 rID %u names module slot %d, which did not "
            "load\n", (unsigned)saved, slot);
        return false;
      }

    /* Which lengths describe the SAVE's numbering. A file with a Game record
       carries a manifest for every slot it loaded, so a referenced slot
       without one is corruption. The -schematest / -schemaload class groups
       have no Game record, so no manifest: they are not complete saves and
       they reload against the very module geometry they were written from,
       which makes the loaded lengths the save's own numbering. */
    uint32 loaded[21];
    const uint32 *lengths;
    V1ManifestPending *mp = &v1Manifest[slot];
    if (mp->present)
      lengths = mp->lengths;
    else if (v1SegSawGame)
      {
        if (!quiet) fprintf(stderr,
            "incursion: v1 rID %u names module slot %d, which has no "
            "manifest\n", (unsigned)saved, slot);
        return false;
      }
    else
      {
        for (int p = SP_MON; p <= SP_ENC; p++)
          {
            V1Pool pl;
            if (!V1GetPool(mod, p, &pl) || pl.count < 0)
              {
                if (!quiet) fprintf(stderr,
                    "incursion: loaded module slot %d has invalid %s array "
                    "geometry\n", slot, V1PoolName(p));
                return false;
              }
            loaded[p] = (uint32)pl.count;
          }
        lengths = loaded;
      }

    int array = -1;
    uint32 position = index;
    for (int p = SP_MON; p <= SP_ENC; p++)
      if (position < lengths[p])
        { array = p; break; }
      else
        position -= lengths[p];
    if (array < 0)
      {
        if (!quiet) fprintf(stderr,
            "incursion: v1 rID module slot %d index %u is past the last "
            "resource array\n", slot, (unsigned)index);
        return false;
      }

    uint32 running = 0;
    for (int p = SP_MON; p < array; p++)
      {
        V1Pool pl;
        if (!V1GetPool(mod, p, &pl) || pl.count < 0)
          return false;          /* already diagnosed by the pre-flight */
        running += (uint32)pl.count;
      }
    *resolved = (rID)(running + position + ((uint32)(slot + 1) << 24));
    return true;
  }

/* ------------------------------------------------------------------------ */
/*             the resource memory segment record (phase 4)                 */
/* ------------------------------------------------------------------------ */

static const V1Ent* v1Find(const char *name, int v1Line = __builtin_LINE(), const char *v1File = __builtin_FILE(), bool legacyRead = false);   /* reader primitive, below; inc-cjos0 scan site */

/* Row kind -> wire pool byte, memory row stride, and packed payload size.
   Indexed by the row's kind byte (0 MonMem, 1 ItemMem, 2 EffMem, 3 RegMem).
   The payload layouts are fixed for IS1.2; any change bumps SCHEMA_REV. */
static const uint8  v1SegPool[4]   = { SP_MON, SP_ITM, SP_EFF, SP_REG };
static const size_t v1SegStride[4] = { sizeof(MonMem), sizeof(ItemMem),
                                       sizeof(EffMem), sizeof(RegMem) };
static const uint8  v1SegPayLen[4] = { 13, 1, 9, 4 };

/* The block starts inside MDataSeg[slot], exactly as Module::GetMemoryPtr
   (src/Res.cpp:711) computes them: the script data segment first, then one
   block per pool in Mon/Itm/Eff/Reg order. GetMemoryPtr multiplies the
   in-pool index by NumPlayers() but not the skipped blocks; NumPlayers()
   is 1, which makes the two conventions agree, and GetMemoryPtr is the
   authority this mirrors. */
static void v1SegStarts(Module *mod, size_t np, size_t start[4], size_t *total)
  {
    start[0] = (size_t)mod->szDataSeg;
    start[1] = start[0] + sizeof(MonMem)  * (size_t)mod->szMon * np;
    start[2] = start[1] + sizeof(ItemMem) * (size_t)mod->szItm * np;
    start[3] = start[2] + sizeof(EffMem)  * (size_t)mod->szEff * np;
    *total   = start[3] + sizeof(RegMem)  * (size_t)mod->szReg * np;
  }

/* Pack one memory row's bitfields BY NAME into the fixed little-endian
   payload (never memcpy: the in-memory bitfield layout is the compiler's,
   the wire layout is ours). EffMem is handled by the caller because its
   two flavour values are ordinary resource references. Returns false for an
   all-zero row, which is not written at all: a resource with no row keeps
   zeroed memory, as a new game gives it. */
static bool v1SegPackRow(int kind, const char *rowp, uint8 *out)
  {
    switch (kind)
      {
        case 0:
          {
            const MonMem *m = (const MonMem*)rowp;
            if (!m->Battles && !m->Deaths && !m->Kills && !m->pKills &&
                !m->Attacks && !m->Resists && !m->Immune && !m->Seen &&
                !m->Fought && !m->Feats && !m->Flags)
              return false;
            out[0] = (uint8)m->Battles;
            out[1] = (uint8)m->Deaths;
            out[2] = (uint8)m->Kills;
            out[3] = (uint8)m->pKills;
            out[4] = (uint8)(m->Attacks & 0xFF);
            out[5] = (uint8)(m->Attacks >> 8);
            out[6] = (uint8)m->Resists;
            out[7] = (uint8)(m->Immune & 0xFF);
            out[8] = (uint8)(m->Immune >> 8);
            out[9] = (uint8)((m->Seen ? 1 : 0) | (m->Fought ? 2 : 0));
            out[10] = (uint8)(m->Feats & 0xFF);
            out[11] = (uint8)(m->Feats >> 8);
            out[12] = (uint8)m->Flags;
            return true;
          }
        case 1:
          {
            const ItemMem *m = (const ItemMem*)rowp;
            if (!m->Known && !m->ProfLevel && !m->Tried && !m->Mastered &&
                !m->Unused)
              return false;
            out[0] = (uint8)((m->Known ? 1 : 0) | (m->ProfLevel << 1) |
                             (m->Tried ? 16 : 0) | (m->Mastered ? 32 : 0) |
                             (m->Unused << 6));
            return true;
          }
        case 3:
          {
            const RegMem *m = (const RegMem*)rowp;
            if (!m->Seen)
              return false;
            out[0] = (uint8)(m->Seen & 0xFF);
            out[1] = (uint8)((m->Seen >> 8) & 0xFF);
            out[2] = (uint8)((m->Seen >> 16) & 0xFF);
            out[3] = (uint8)((m->Seen >> 24) & 0xFF);
            return true;
          }
      }
    return false;
  }

/* The other direction, payload -> bitfields by name, for the deferred
   placement. EffMem's flavour values are resolved by the caller. */
static void v1SegUnpackRow(int kind, const uint8 *pay, char *rowp)
  {
    switch (kind)
      {
        case 0:
          {
            MonMem *m = (MonMem*)rowp;
            m->Battles = pay[0];
            m->Deaths  = pay[1];
            m->Kills   = pay[2];
            m->pKills  = pay[3];
            m->Attacks = (unsigned)(pay[4] | (pay[5] << 8)) & 0x1FF;
            m->Resists = pay[6];
            m->Immune  = (unsigned)(pay[7] | (pay[8] << 8));
            m->Seen    = pay[9] & 1;
            m->Fought  = (pay[9] >> 1) & 1;
            m->Feats   = (unsigned)(pay[10] | (pay[11] << 8));
            m->Flags   = pay[12] & 0x1F;
            break;
          }
        case 1:
          {
            ItemMem *m = (ItemMem*)rowp;
            m->Known     = pay[0] & 1;
            m->ProfLevel = (pay[0] >> 1) & 7;
            m->Tried     = (pay[0] >> 4) & 1;
            m->Mastered  = (pay[0] >> 5) & 1;
            m->Unused    = (pay[0] >> 6) & 3;
            break;
          }
        case 3:
          {
            RegMem *m = (RegMem*)rowp;
            m->Seen = (unsigned)pay[0] | ((unsigned)pay[1] << 8) |
                      ((unsigned)pay[2] << 16) | ((unsigned)pay[3] << 24);
            break;
          }
      }
  }

/* Write pre-flight, shared by Game::SaveGame and RunSaveConvert: the same
   segment-geometry refusals SaveV1_SegmentFields makes at write time, made
   BEFORE any destructive step, so a refused save leaves the existing file
   byte-intact (inc-ew8r fails safe). It catches a module that GREW past the
   save's segment -- the 4ba035b class of mismatch; a same-size renumbering
   is invisible to any size check and remains the operator's responsibility,
   per docs/SAVE-SCHEMA-SPEC.md "Compatibility". The write-time checks in
   SaveV1_SegmentFields stay: this is the early copy of them. */
bool SaveV1_CanWrite(Game &g, String &whyNot)
  {
    for (int i = 0; i != MAX_MODULES; i++)
      {
        if (!g.MDataSeg[i])
          continue;
        Module *mod = Game::Modules[i];
        if (!mod)
          {
            whyNot = Format("MDataSeg[%d] is allocated but module slot %d "
                            "is not loaded", i, i);
            return false;
          }
        String variableReason;
        if (!ValidateScriptVariables(mod, i, variableReason))
          { whyNot = variableReason; return false; }
        size_t start[4], total;
        v1SegStarts(mod, (size_t)g.NumPlayers(), start, &total);
        if (total > (size_t)g.MDataSegSize[i])
          {
            whyNot = Format("the save's memory segment for module slot %d "
                            "is %u bytes but the loaded module needs %lu "
                            "-- the module does not match the save's "
                            "numbering", i, (unsigned)g.MDataSegSize[i],
                            (unsigned long)total);
            return false;
          }
      }
    return true;
  }

/* The per-slot segment record, called from Game's ARCHIVE_CLASS body inside
   the slot's K_EMBED scope (inc/Res.h, tag 816 scope, inner tag 1+slot).
   Revision 4 writes variable records instead of an opaque script segment:

     1: retired in revision 4; revision 3 requires an empty K_BLOB.
     6: K_U32 variable count.
     7: K_BLOB owner/type/name/value records in slot order.
     2: K_U32   rowCount
     3: K_BLOB  rowCount packed row sub-records, memory-layout order:
                  u8  rowKind   0=MonMem 1=ItemMem 2=EffMem 3=RegMem
                  u8  pool      SP_MON/SP_ITM/SP_EFF/SP_REG (must match
                                rowKind; the redundancy is a cheap check)
                  u32 position  the resource's position within that array,
                                in the SAVE's numbering. The slot's manifest
                                bounds it, and under append-only the same
                                position in the loaded module is the same
                                resource. There is no discard-on-missing
                                case any more: a position the manifest does
                                not cover is ECORRUPT.
                  u8  payLen  + payload (v1SegPackRow's layouts; EffMem is
                                the two plain flavour rIDs for FlavorID and
                                PFlavorID -- converted by position, abort
                                semantics, rID 0 is the null reference --
                                plus one Known/Tried/PKnown/PTried flags
                                byte)

   On load this only PARSES into v1Seg[] -- no resolution, no allocation
   from module geometry: Game::Modules is stale or zeroed here, because
   both load paths reload modules only AFTER the save group
   (src/Registry.cpp:1317-1334, src/Dump.cpp:151-172). v1SegPlace() does
   the real work from SaveV1_ResolveNames(), after the reload. */
void SaveV1_SegmentFields(Registry &r, Game &g, int slot)
  {
    (void)r;
    if (v1.mode == V1_SAVE)
      {
        Module *mod = Game::Modules[slot];
        if (mod)
          v1WriteModuleManifest(mod);
        if (!g.MDataSeg[slot])
          return;               /* no segment fields for this slot */
        if (!mod)
          {
            Error("SaveV1: MDataSeg[%d] is allocated but module slot %d "
                  "is not loaded", slot, slot);
            throw ECORRUPT;
          }
        String variableReason;
        if (!ValidateScriptVariables(mod, slot, variableReason))
          { Error("SaveV1: %s", (const char*)variableReason); throw ECORRUPT; }
        const char *seg = g.MDataSeg[slot];
        size_t start[4], total;
        v1SegStarts(mod, (size_t)g.NumPlayers(), start, &total);
        if (total > (size_t)g.MDataSegSize[slot])
          {
            Error("SaveV1: MDataSeg[%d] is %u bytes but the loaded module "
                  "needs %lu", slot, (unsigned)g.MDataSegSize[slot],
                  (unsigned long)total);
            throw ECORRUPT;
          }

        v1WriteVariables(mod, seg);

        /* The rows, in memory-layout order (pool by pool, declaration
           order within the pool) -- deterministic, so the fixpoint's
           byte-identity holds. */
        V1Buf rows;
        memset(&rows, 0, sizeof(rows));
        uint32 rowCount = 0;
        try
          {
            for (int kind = 0; kind != 4; kind++)
              {
                V1Pool pl;
                if (!V1GetPool(mod, v1SegPool[kind], &pl))
                  throw ECORRUPT;
                for (int32 j = 0; j != pl.count; j++)
                  {
                    const char *rowp = seg + start[kind] +
                        (size_t)j * v1SegStride[kind] *
                        (size_t)g.NumPlayers();
                    uint8 pay[V1_SEG_MAX_PAY];
                    if (kind == 2)
                      {
                        /* EffMem: the flavour rID VALUES are ordinary
                           resource references. They travel as the plain
                           rID, like every other reference since phase 3,
                           and convert by position on load (abort
                           semantics; rID 0 is the null reference). */
                        const EffMem *m = (const EffMem*)rowp;
                        if (!m->FlavorID && !m->PFlavorID && !m->Known &&
                            !m->Tried && !m->PKnown && !m->PTried)
                          continue;
                        uint32 fi = (uint32)m->FlavorID;
                        uint32 pfi = (uint32)m->PFlavorID;
                        memcpy(pay, &fi, 4);
                        memcpy(pay + 4, &pfi, 4);
                        pay[8] = (uint8)((m->Known ? 1 : 0) |
                                         (m->Tried ? 2 : 0) |
                                         (m->PKnown ? 4 : 0) |
                                         (m->PTried ? 8 : 0));
                      }
                    else if (!v1SegPackRow(kind, rowp, pay))
                      continue;
                    v1PutU8(&rows, (uint8)kind);
                    v1PutU8(&rows, v1SegPool[kind]);
                    v1PutU32(&rows, (uint32)j);
                    v1PutU8(&rows, v1SegPayLen[kind]);
                    v1Put(&rows, pay, v1SegPayLen[kind]);
                    rowCount++;
                  }
              }
            /* 2: rowCount.  3: the packed rows. */
            v1PutU16(&v1Out, "RowCount");
            v1PutU8(&v1Out, K_U32);
            v1PutU32(&v1Out, rowCount);
            v1PutU16(&v1Out, "Rows");
            v1PutU8(&v1Out, K_BLOB);
            v1PutU32(&v1Out, (uint32)rows.len);
            if (rows.len)
              v1Put(&v1Out, rows.p, rows.len);
          }
        catch (...)
          {
            v1BufFree(&rows);
            throw;
          }
        v1BufFree(&rows);
        return;
      }

    if (v1.mode != V1_LOAD)
      return;   /* v0: the raw dump path never calls this (inc/Res.h) */

    /* Record read, phase 1: parse into the file-scope context ONLY. */
    v1SegSawGame = true;
    const V1Ent *eScript = v1Find("ScriptSegment");
    const V1Ent *eCount  = v1Find("RowCount");
    const V1Ent *eRows   = v1Find("Rows");
    const V1Ent *eLengths = v1Find("PoolLengths");
    const V1Ent *eNames   = v1Find("PoolNames");
    const V1Ent *eVarCount = v1Find("VariableCount");
    const V1Ent *eVariables = v1Find("Variables");

    /* The writer emits a manifest even when this slot has no memory
       segment, so this must precede the empty-embed return below. */
    if (!!eLengths != !!eNames)
      {
        Error("SaveV1: module slot %d has only one of manifest tags 4 and 5",
              slot);
        throw ECORRUPT;
      }
    if (eLengths)
      {
        V1ManifestPending *mp = &v1Manifest[slot];
        if (mp->present)
          {
            Error("SaveV1: module slot %d has two manifests", slot);
            throw ECORRUPT;
          }
        if (eLengths->kind != K_ARRAY)
          {
            Error("SaveV1: module slot %d manifest tag 4 is not an array",
                  slot);
            throw ECORRUPT;
          }
        uint32 count, elemSize;
        memcpy(&count, eLengths->pay, 4);
        memcpy(&elemSize, eLengths->pay + 4, 4);
        if (count != 21 || elemSize != sizeof(uint32))
          {
            Error("SaveV1: module slot %d manifest lengths have count %u "
                  "and element size %u; expected 21 and %lu", slot,
                  (unsigned)count, (unsigned)elemSize,
                  (unsigned long)sizeof(uint32));
            throw ECORRUPT;
          }
        if (eNames->kind != K_BLOB)
          {
            Error("SaveV1: module slot %d manifest tag 5 is not a blob",
                  slot);
            throw ECORRUPT;
          }

        unsigned long long total = 0;
        for (int p = 0; p != 21; p++)
          {
            uint32 length;
            memcpy(&length, eLengths->pay + 8 + p * sizeof(uint32),
                   sizeof(length));
            if (length > 0xFFFFFFu)
              {
                Error("SaveV1: module slot %d manifest array %d length %u "
                      "exceeds 0xFFFFFF", slot, p, (unsigned)length);
                throw ECORRUPT;
              }
            total += (unsigned long long)length;
            if (total > 0xFFFFFFu)
              {
                Error("SaveV1: module slot %d manifest length sum exceeds "
                      "0xFFFFFF at array %d", slot, p);
                throw ECORRUPT;
              }
            mp->lengths[p] = length;
          }

        if (total)
          {
            mp->names = (char**) calloc((size_t)total, sizeof(char*));
            if (!mp->names)
              throw EMEMORY;
          }
        const uint8 *p = eNames->pay;
        size_t len = eNames->size, pos = 0;
        for (uint32 k = 0; k != (uint32)total; k++)
          {
            uint16 nameLen;
            if (len - pos < sizeof(nameLen))
              {
                Error("SaveV1: module slot %d manifest name %u has no "
                      "complete length", slot, (unsigned)k);
                throw ECORRUPT;
              }
            memcpy(&nameLen, p + pos, sizeof(nameLen));
            pos += sizeof(nameLen);
            if (nameLen > len - pos)
              {
                Error("SaveV1: module slot %d manifest name %u length %u "
                      "runs past the blob", slot, (unsigned)k,
                      (unsigned)nameLen);
                throw ECORRUPT;
              }
            mp->names[k] = (char*) malloc((size_t)nameLen + 1);
            if (!mp->names[k])
              throw EMEMORY;
            memcpy(mp->names[k], p + pos, nameLen);
            mp->names[k][nameLen] = 0;
            mp->nameCount = k + 1; /* now, so a later throw frees this name */
            pos += nameLen;
          }
        if (pos != len)
          {
            Error("SaveV1: module slot %d manifest blob has %lu trailing "
                  "bytes after %u names", slot, (unsigned long)(len - pos),
                  (unsigned)mp->nameCount);
            throw ECORRUPT;
          }
        mp->present = true;
      }

    if (!eScript && !eCount && !eRows && !eVarCount && !eVariables)
      return;
    if (v1FileRevision == 3)
      {
        if (!eScript || !eCount || !eRows)
          throw ECORRUPT;
        if (eScript->kind != K_BLOB || eCount->kind != K_U32 ||
            eRows->kind != K_BLOB)
          throw ECORRUPT;
        if (eScript->size || eVarCount || eVariables)
          { Error("SaveV1: revision 3 requires empty tag 1 and forbids tags 6/7"); throw ECORRUPT; }
      }
    else
      {
        if (eScript || !eCount || !eRows || !eVarCount || !eVariables)
          { Error("SaveV1: revision 4 requires tags 2/3/6/7 and forbids tag 1"); throw ECORRUPT; }
        if (eCount->kind != K_U32 || eRows->kind != K_BLOB ||
            eVarCount->kind != K_U32 || eVariables->kind != K_BLOB)
          throw ECORRUPT;
      }

    V1SegPending *sp = &v1Seg[slot];
    if (sp->present)
      throw ECORRUPT;           /* two records for one slot */

    /* Every row keys by a position in the SAVE's numbering, so the manifest
       that supplies that numbering MUST be in the file beside it. The writer
       emits the manifest for any slot that has a module, and refuses to
       write a segment record for a slot that has none, so the two always
       travel together. */
    if (!v1Manifest[slot].present)
      {
        Error("SaveV1: module slot %d has a memory segment record but no "
              "manifest to number its rows by", slot);
        throw ECORRUPT;
      }

    uint32 rowCount;
    memcpy(&rowCount, eCount->pay, 4);
    /* Every row is 7 header bytes (kind, pool, position, payLen) plus at
       least one payload byte, so this bounds the allocation below by the
       blob the scanner already bounded. */
    if (rowCount > eRows->size / 7)
      throw ECORRUPT;

    /* Copied OUT of the group buffer: LoadGroupV1 frees it before the
       deferred placement runs. */
    if (eScript)
      {
        sp->scriptLen = eScript->size;
        if (eScript->size)
          {
            sp->script = (uint8*) malloc(eScript->size);
            if (!sp->script) throw EMEMORY;
            memcpy(sp->script, eScript->pay, eScript->size);
          }
      }
    if (eVarCount)
      {
        sp->variableRecord = true;
        memcpy(&sp->variableCount, eVarCount->pay, 4);
        if (sp->variableCount > eVariables->size / 10) throw ECORRUPT;
        sp->variables = (V1Variable*)calloc(sp->variableCount, sizeof(V1Variable));
        if (sp->variableCount && !sp->variables) throw EMEMORY;
        size_t pos = 0;
        for (uint32 k = 0; k < sp->variableCount; ++k)
          {
            V1Variable *var = &sp->variables[k];
            if (eVariables->size - pos < 6) throw ECORRUPT;
            memcpy(&var->owner, eVariables->pay + pos, 4);
            var->type = eVariables->pay[pos + 4];
            uint8 len = eVariables->pay[pos + 5];
            pos += 6;
            if (eVariables->size - pos < (size_t)len + 4) throw ECORRUPT;
            memcpy(var->name, eVariables->pay + pos, len);
            pos += len;
            memcpy(&var->value, eVariables->pay + pos, 4);
            pos += 4;
          }
        if (pos != eVariables->size) throw ECORRUPT;
      }
    if (rowCount)
      {
        sp->rows = (V1SegRow*) calloc(rowCount, sizeof(V1SegRow));
        if (!sp->rows)
          throw EMEMORY;
      }
    {
      const uint8 *p = eRows->pay;
      size_t len = eRows->size, pos = 0;
      for (uint32 k = 0; k != rowCount; k++)
        {
          V1SegRow *row = &sp->rows[k];
          uint32 position;
          if (pos + 6 > len)
            throw ECORRUPT;
          uint8 kind = p[pos];
          uint8 pool = p[pos + 1];
          if (kind > 3 || pool != v1SegPool[kind])
            throw ECORRUPT;
          memcpy(&position, p + pos + 2, 4);
          pos += 6;
          row->kind = kind;
          row->position = position;
          sp->rowCount = k + 1;   /* the placement walks this many */
          if (pos + 1 > len)
            throw ECORRUPT;
          row->payLen = p[pos];
          pos += 1;
          if (row->payLen != v1SegPayLen[kind] || row->payLen > len - pos)
            throw ECORRUPT;       /* IS1.2 payloads are fixed-size */
          memcpy(row->pay, p + pos, row->payLen);
          pos += row->payLen;
        }
      if (pos != len)
        throw ECORRUPT;           /* trailing bytes after the last row */
    }
    sp->present = true;
    sp->target = &g.MDataSeg[slot];
    sp->sizeTarget = &g.MDataSegSize[slot];
  }

/* A saved variable whose name its owner lost may sit under the other side of a
   `rename Game.ScriptVariable <Owner>.<old> <Owner>.<new>` row, with each space in
   <Owner> written as _ (tools/retired_field_names.txt; inc-cjos0). Returns the other
   side's variable name, or "". */
static std::string v1VariableRenamedName(Module *mod, rID owner, const char *saved)
  {
    std::string on = "(module)";
    if (owner)
      {
        Resource *res = mod->__GetResource(owner);
        if (!res) return "";
        const char *nm = mod->GetText(res->Name);
        on = nm ? nm : "";
      }
    for (size_t i = 0; i != on.size(); i++) if (on[i] == ' ') on[i] = '_';
    std::string key = on + "." + saved, prefix = on + ".";
    for (const RenamedFieldName *rn = RENAMED_FIELD_NAMES; rn->scope; rn++)
      if (!strcmp(rn->scope, "Game.ScriptVariable"))
        {
          std::string o = rn->oldName, n = rn->newName;
          if (key == o && n.compare(0, prefix.size(), prefix) == 0) return n.substr(prefix.size());
          if (key == n && o.compare(0, prefix.size(), prefix) == 0) return o.substr(prefix.size());
        }
#ifdef DEBUG
    /* inc-cjos0: INCURSION_RENAMED_EXTRA="Owner.old Owner.new|Owner.old Owner.new" adds
       Game.ScriptVariable rows for one run, so tools/script_vars_survive.py can watch a
       renamed variable keep its value without a row in the engine's table. */
    const char *x = getenv("INCURSION_RENAMED_EXTRA");
    if (x)
      {
        std::string list = x;
        size_t a = 0;
        while (a <= list.size())
          {
            size_t b = list.find('|', a);
            if (b == std::string::npos) b = list.size();
            std::string item = list.substr(a, b - a);
            a = b + 1;
            size_t sp = item.find(' ');
            if (sp == std::string::npos) continue;
            std::string o = item.substr(0, sp), n = item.substr(sp + 1);
            if (key == o && n.compare(0, prefix.size(), prefix) == 0) return n.substr(prefix.size());
            if (key == n && o.compare(0, prefix.size(), prefix) == 0) return o.substr(prefix.size());
          }
      }
#endif
    return "";
  }

/* A value lands in the loaded variable of its converted owner with the same
   name, or the other side of a Game.ScriptVariable rename row; a name the owner
   lost is dropped, one the file lacks keeps its default (inc-cjos0). */
static long v1PlaceVariables(V1SegPending *sp, Module *mod, char *seg)
  {
    std::vector<DebugInfo*> table = v1VariableTable(mod);
    std::vector<uint32> owners(sp->variableCount, 0);
    std::vector<bool> valid(sp->variableCount, true);
    long failures = 0;
    for (uint32 k = 0; k < sp->variableCount; ++k)
      {
        V1Variable *var = &sp->variables[k];
        rID owner = 0;
        if (sp->recovered) owner = (rID)var->owner;
        else if (var->owner && !v1ConvertManifestRid(var->owner, &owner))
          valid[k] = false;
        owners[k] = (uint32)owner;
      }
    for (uint32 k = 0; k < sp->variableCount; ++k)
      {
        V1Variable *var = &sp->variables[k];
        DebugInfo *match = NULL;
        bool duplicate = false;
        for (uint32 j = 0; j < k; ++j)
          if (sp->variables[j].owner == var->owner &&
              !strcmp(sp->variables[j].name, var->name)) duplicate = true;
        if (valid[k])
          for (size_t j = 0; j < table.size(); ++j)
            if (v1VariableOwner(table[j]) == owners[k] &&
                !strcmp(var->name, table[j]->Ident)) { match = table[j]; break; }
        if (valid[k] && !match)
          {
            std::string other = v1VariableRenamedName(mod, (rID)owners[k], var->name);
            if (other.size())
              for (size_t j = 0; j < table.size(); ++j)
                if (v1VariableOwner(table[j]) == owners[k] &&
                    !strcmp(other.c_str(), table[j]->Ident)) { match = table[j]; break; }
          }
        const char *reason = NULL;
        if (!valid[k]) reason = "owner conversion failed";
        else if (!v1VariableType(var->type)) reason = "unsupported recorded type";
        else if (duplicate) reason = "name appears twice for one owner";
        else if (!match)
          {
            fprintf(stderr, "incursion: variable owner %u '%s' no longer exists; value dropped\n",
                    var->owner, var->name);
            continue;
          }
        else
          {
            if (!v1VariableType(match->DataType)) reason = "unsupported loaded type";
            else if (match->DataType != var->type) reason = "recorded type differs from loaded type";
            if (match->Address < 0 ||
                (size_t)match->Address >= table.size()) reason = "slot outside variable table";
          }
        int32 value = var->value;
        if (!reason && var->type == DT_RID && value)
          {
            rID converted;
            int array; int32 position;
            bool ok = sp->rawRecovery
                ? ScriptVariableOwner(mod, (rID)value, array, position)
                : v1ConvertManifestRid((uint32)value, &converted, sp->recovered);
            if (!ok && sp->recovered)
              {
                fprintf(stderr, "incursion: recovered variable '%s' rID %u cannot convert; loading 0\n",
                        var->name, (unsigned)value);
                value = 0;
              }
            else if (!ok) reason = "value conversion failed";
            else if (!sp->rawRecovery) value = (int32)converted;
          }
        if (reason)
          {
            ++failures;
            fprintf(stderr, "incursion: variable owner %u '%s': %s\n",
                    var->owner, var->name, reason);
            continue;
          }
        if (var->type == DT_HTEXT) value = 0;
        memcpy(seg + match->Address * 4, &value, 4);
      }
    return failures;
  }

#include "SaveV1PrefixVars.inc"

/* The frozen owner positions select owners; names select slots (inc-cjos0). */
static long v1RecoverVariables(Module *mod, char *seg, const uint8 image[400], bool raw)
  {
    V1Variable vars[97] = {};
    for (unsigned k = 0; k < 97; ++k)
      {
        const V1PrefixVariable &row = v1PrefixVariables[k];
        uint32 owner = 0;
        if (row.array >= 0)
          {
            V1Pool pool;
            if (!V1GetPool(mod, row.array, &pool) || row.position >= (uint32)pool.count)
              {
                fprintf(stderr, "incursion: recovery row %u owner array %d position %u is missing\n",
                        k, row.array, row.position);
                return 1;
              }
            owner = (1u << 24) + row.position;
            for (int p = 0; p < row.array; ++p)
              { V1GetPool(mod, p, &pool); owner += pool.count; }
          }
        vars[k].owner = owner;
        vars[k].type = row.type;
        strcpy(vars[k].name, row.name);
        memcpy(&vars[k].value, image + 4*k, 4);
        if (!raw && k % 4 && (row.type == DT_RID || row.type == DT_HOBJ))
          vars[k].value = 0;
      }
    V1SegPending sp = {};
    sp.variables = vars;
    sp.variableCount = 97;
    sp.recovered = true;
    sp.rawRecovery = raw;
    return v1PlaceVariables(&sp, mod, seg);
  }

static bool v1PrefixMatches(V1ManifestPending *mp)
  {
    for (int p = 0; p < 21; ++p)
      if (mp->lengths[p] > v1PrefixLengths[p])
        {
          fprintf(stderr, "incursion: recovery array %s length %u exceeds 391e353 length %u\n",
                  V1PoolName(p), mp->lengths[p], v1PrefixLengths[p]);
          return false;
        }
    for (unsigned k = 0; k < 97; ++k)
      {
        const V1PrefixVariable &row = v1PrefixVariables[k];
        if (row.array < 0) continue;
        uint32 index = row.position;
        for (int p = 0; p < row.array; ++p) index += mp->lengths[p];
        const char *found = row.position < mp->lengths[row.array] ? mp->names[index] : "<missing>";
        if (strcmp(found, row.owner))
          {
            fprintf(stderr, "incursion: recovery row %u array %s position %u owner '%s' found '%s'\n",
                    k, V1PoolName(row.array), row.position, row.owner, found);
            return false;
          }
      }
    return true;
  }

void SaveV0_RecoverVariables(Game &g)
  {
    for (int slot = 0; slot < MAX_MODULES; ++slot)
      {
        Module *mod = Game::Modules[slot];
        if (!mod) continue;
        String reason;
        if (!ValidateScriptVariables(mod, slot, reason))
          { fprintf(stderr, "incursion: v0 recovery: %s\n", (const char*)reason); throw ECORRUPT; }
        size_t start[4], total;
        v1SegStarts(mod, g.NumPlayers(), start, &total);
        size_t oldSize = total - mod->szDataSeg;
        if (!g.MDataSeg[slot] || g.MDataSegSize[slot] != oldSize ||
            (slot == 0 && oldSize < 400))
          {
            fprintf(stderr, "incursion: v0 block slot %d size %u does not match loaded row total %u\n",
                    slot, g.MDataSegSize[slot], (unsigned)oldSize);
            throw ECORRUPT;
          }
        char *seg = (char*)calloc(total ? total : 1, 1);
        if (!seg) throw EMEMORY;
        size_t prefix = slot == 0 ? 25 * sizeof(MonMem) * g.NumPlayers() : 0;
        if (slot == 0 && v1RecoverVariables(mod, seg, (const uint8*)g.MDataSeg[slot], true))
          { free(seg); throw ECORRUPT; }
        memcpy(seg + mod->szDataSeg + prefix, g.MDataSeg[slot] + prefix, oldSize - prefix);
        free(g.MDataSeg[slot]);
        g.MDataSeg[slot] = seg;
        g.MDataSegSize[slot] = (uint32)total;
      }
  }

static long v1SegPlace(void)
  {
    long failures = 0;
    size_t np = theGame ? (size_t)theGame->NumPlayers() : 1;

    /* Only a load that replayed a Game record has a segment to place.
       A group without one -- the -schematest/-schemaload class groups --
       must not have modules-without-records demanded of it. */
    if (!v1SegSawGame)
      return 0;

    for (int slot = 0; slot != MAX_MODULES; slot++)
      {
        V1SegPending *sp = &v1Seg[slot];
        Module *mod = Game::Modules[slot];
        if (!sp->present)
          {
            if (mod)
              {
                /* The save must carry a record for every module it lists
                   in ModFiles: a missing one would leave the VM and every
                   memory accessor a NULL MDataSeg to walk. */
                failures++;
                fprintf(stderr,
                    "incursion: v1 save carries no memory segment record "
                    "for loaded module slot %d\n", slot);
              }
            continue;
          }
        if (!mod)
          {
            failures++;
            fprintf(stderr,
                "incursion: v1 memory segment record names module slot %d, "
                "which did not load\n", slot);
            continue;
          }
        /* The parser refuses a segment record without one, so this cannot
           fire on a file the parser accepted. It stands because the row walk
           below reads mp->lengths and MUST NOT read an absent manifest. */
        V1ManifestPending *mp = &v1Manifest[slot];
        if (!mp->present)
          {
            failures++;
            fprintf(stderr,
                "incursion: v1 memory segment record for module slot %d has "
                "no manifest to number its rows by\n", slot);
            continue;
          }

        String variableReason;
        if (!ValidateScriptVariables(mod, slot, variableReason))
          {
            ++failures;
            fprintf(stderr, "incursion: script variables slot %d: %s\n", slot,
                    (const char*)variableReason);
            continue;
          }
        if (!sp->variableRecord && !v1PrefixMatches(mp))
          { ++failures; continue; }
        if (!sp->variableRecord && sp->scriptLen != 0)
          {
            ++failures;
            fprintf(stderr, "incursion: IS1.3 recovery requires an empty script segment\n");
            continue;
          }

        size_t start[4], total;
        v1SegStarts(mod, np, start, &total);
        char *seg = (char*) malloc(total ? total : 1);
        if (!seg)
          throw EMEMORY;
        memset(seg, 0, total);
        if (sp->scriptLen)
          memcpy(seg, sp->script, sp->scriptLen);

        if (sp->variableRecord)
          failures += v1PlaceVariables(sp, mod, seg);

        else if (slot == 0)
          {
            static_assert(sizeof(MonMem) == 16, "IS1.3 recovery row image");
            MonMem image[25] = {};
            for (uint32 k = 0; k < sp->rowCount; ++k)
              if (sp->rows[k].kind == 0 && sp->rows[k].position < 25)
                v1SegUnpackRow(0, sp->rows[k].pay, (char*)&image[sp->rows[k].position]);
            failures += v1RecoverVariables(mod, seg, (const uint8*)image, false);
          }

        for (uint32 k = 0; k != sp->rowCount; k++)
          {
            V1SegRow *row = &sp->rows[k];
            int pool = v1SegPool[row->kind];
            V1Pool pl;
            if (!V1GetPool(mod, pool, &pl) || pl.count < 0)
              { failures++; continue; }
            /* Append-only makes a position stable: an array only grows at
               its end, so position P in the save is position P in the loaded
               module. A position the save's own manifest never numbered, or
               one past the loaded array, is corruption -- NOT a row to drop.
               The discard-on-missing case is gone with the name key. */
            if (row->position >= mp->lengths[pool] ||
                row->position >= (uint32)pl.count)
              {
                failures++;
                fprintf(stderr,
                    "incursion: v1 memory row for module slot %d names %s "
                    "position %u; the save's manifest recorded %u entries "
                    "and the loaded module has %u\n",
                    slot, V1PoolName(pool), (unsigned)row->position,
                    (unsigned)mp->lengths[pool], (unsigned)pl.count);
                continue;
              }
            if (!sp->variableRecord && slot == 0 && row->kind == 0 && row->position < 25)
              continue;
            char *rowp = seg + start[row->kind] +
                (size_t)row->position * v1SegStride[row->kind] * np;
            if (row->kind == 2)
              {
                EffMem *m = (EffMem*)rowp;
                uint32 saved[2];
                rID val[2] = { 0, 0 };
                memcpy(&saved[0], row->pay, 4);
                memcpy(&saved[1], row->pay + 4, 4);
                for (int f = 0; f != 2; f++)
                  {
                    if (!saved[f])
                      continue;               /* the null reference */
                    if (!v1ConvertManifestRid(saved[f], &val[f]))
                      { failures++; val[f] = 0; }
                  }
                m->FlavorID  = (unsigned)val[0];
                m->PFlavorID = (unsigned)val[1];
                m->Known  = row->pay[8] & 1;
                m->Tried  = (row->pay[8] >> 1) & 1;
                m->PKnown = (row->pay[8] >> 2) & 1;
                m->PTried = (row->pay[8] >> 3) & 1;
              }
            else
              v1SegUnpackRow(row->kind, row->pay, rowp);
          }

        *(sp->target) = seg;
        *(sp->sizeTarget) = (uint32) total;
      }
    return failures;
  }

/* Deferred resolution: called once after each load path's module-reload
   loop (Game::LoadGame, RunSaveDump, and the -schematest/-schemaload
   drivers). Converts every queued reference or aborts naming EVERY failure
   -- an unconvertible reference MUST NOT be zeroed and MUST NOT be skipped
   (constraint 3). A v0 load queues nothing and returns immediately. */
void SaveV1_ResolveNames()
  {
    uint32 i;
    long failures = 0;

    if (!v1.slotQCount && !v1.statQCount && !v1SegSawGame)
      return;

    failures += v1ManifestPreflight();
    if (failures)
      {
        v1ResolveTeardown();
        throw ECORRUPT;
      }

    /* The drift rules run on the surviving arrays, before ANY reference is
       converted: a slid or reordered array makes every position in it a lie,
       so there is nothing to be gained by converting first and reporting
       after. */
    failures += v1ManifestDrift();
    if (failures)
      {
        v1ResolveTeardown();
        throw ECORRUPT;
      }

    for (i = 0; i != v1.slotQCount; i++)
      {
        rID resolved;
        if (!v1ConvertManifestRid((uint32)*(v1.slotQ[i]), &resolved))
          { failures++; continue; }
        *(v1.slotQ[i]) = resolved;
      }

    for (i = 0; i != v1.statQCount; i++)
      {
        rID resolved;
        if (!v1ConvertManifestRid((uint32)v1.statQ[i]->eID, &resolved))
          { failures++; continue; }
        v1.statQ[i]->eID = (int32)resolved;
      }

    /* Phase 2 of the memory segment record: allocation from the LOADED
       modules' geometry, script-blob placement, and the position-keyed row
       walk. Its EffMem flavour values convert through the manifest, exactly
       like the queued references above. */
    failures += v1SegPlace();

    v1ResolveTeardown();
    if (failures)
      throw ECORRUPT;
  }

/* Drop any pending (unconsumed) resolve state. A load path that parks
   state in LoadGroupV1 and then fails before its SaveV1_ResolveNames() call
   runs -- Game::LoadGame's null-map/player return is one such path -- must
   not leave it behind for the NEXT load attempt to consume against the
   wrong file. Game::LoadGame calls this at entry. */
void SaveV1_DiscardPending()
  {
    v1ResolveTeardown();
  }

/* ------------------------------------------------------------------------ */
/*                            reader primitives                             */
/* ------------------------------------------------------------------------ */

static size_t v1KindFixedSize(uint8 kind)
  {
    switch (kind)
      {
        case K_U8: case K_I8:   return 1;
        case K_U16: case K_I16: return 2;
        case K_U32: case K_I32:
        case K_RID: case K_H:   return 4;
      }
    return 0;   /* variable or unknown */
  }

/* Scan one field stream [p, p+len) into an entry list. The stream must end
   with its tag-0 terminator exactly at len. An unknown KIND cannot be sized
   and is corruption, caught here. An unknown TAG is sized fine, so it is
   kept, marked unused, and caught by v1PopFrame once the record's field list
   has run and had its chance to ask for it. Strict bounds on every read. */
static void v1ScanFields(const uint8 *p, size_t len, V1Ent **outEnts,
                         int *outCount)
  {
    V1Ent *ents = NULL;
    int count = 0, cap = 0;
    size_t pos = 0;
    for (;;)
      {
        uint16 tag; uint8 kind;
        if (pos + 2 > len)
          { free(ents); throw ECORRUPT; }
        memcpy(&tag, p + pos, 2); pos += 2;
        if (tag == 0)
          break;
        if (pos + 1 > len)
          { free(ents); throw ECORRUPT; }
        kind = p[pos]; pos += 1;
        const uint8 *pay; uint32 size;
        size_t fixed = v1KindFixedSize(kind);
        if (fixed)
          {
            if (pos + fixed > len)
              { free(ents); throw ECORRUPT; }
            pay = p + pos; size = (uint32)fixed; pos += fixed;
          }
        else if (kind == K_STR || kind == K_BLOB || kind == K_EMBED)
          {
            uint32 l;
            if (pos + 4 > len)
              { free(ents); throw ECORRUPT; }
            memcpy(&l, p + pos, 4); pos += 4;
            if (l > len - pos)
              { free(ents); throw ECORRUPT; }
            pay = p + pos; size = l; pos += l;
          }
        else if (kind == K_ARRAY)
          {
            uint32 c, e;
            if (pos + 8 > len)
              { free(ents); throw ECORRUPT; }
            memcpy(&c, p + pos, 4);
            memcpy(&e, p + pos + 4, 4);
            unsigned long long total = (unsigned long long)c * e;
            if (total > (unsigned long long)(len - pos - 8))
              { free(ents); throw ECORRUPT; }
            pay = p + pos;                       /* count field included */
            size = 8 + (uint32)total;
            pos += size;
          }
        else
          { free(ents); throw ECORRUPT; }        /* unknown kind */
        if (count == cap)
          {
            cap = cap ? cap * 2 : 16;
            V1Ent *ne = (V1Ent*) realloc(ents, cap * sizeof(V1Ent));
            if (!ne)
              { free(ents); throw EMEMORY; }
            ents = ne;
          }
        ents[count].tag = tag;
        ents[count].kind = kind;
        ents[count].used = 0;
        ents[count].pay = pay;
        ents[count].size = size;
        count++;
      }
    if (pos != len)
      { free(ents); throw ECORRUPT; }
    *outEnts = ents;
    *outCount = count;
  }

static void v1PushFrame(V1Ent *ents, int count)
  {
    if (v1FrameDepth == V1_MAX_DEPTH)
      { free(ents); throw ECORRUPT; }
    v1Frames[v1FrameDepth].ents = ents;
    v1Frames[v1FrameDepth].count = count;
    v1FrameDepth++;
  }

/* Close the current scope and enforce the unknown-tag rule.

   A field list has now run over this frame and asked for every tag it knows.
   Any entry still unmarked is a tag this binary does not read. The old rule
   skipped it, on the theory that a reader should ignore what it does not
   understand. That is the wrong half of the extensibility contract: a MISSING
   tag is safe, because the constructed default stands and the object is
   merely older than the code; an EXTRA tag means the file carries state this
   binary cannot honour, and loading it produces an object that is silently
   incomplete. Refuse instead, and name the tag so the file can be identified.

   The scan is O(entries) once per scope and reads a byte already in cache.

   The entry list is freed BEFORE the throw. v1PopFrame is the only owner of
   it at this point, and an exception path that skipped the free would leak
   the whole frame on every refused file. */
static void v1PopFrame(void)
  {
    if (v1FrameDepth == 0)
      return;
    v1FrameDepth--;

    V1Frame *f = &v1Frames[v1FrameDepth];
    uint16 orphan = 0;
    bool   found  = false;
    for (int i = 0; i != f->count; i++)
      if (!f->ents[i].used && !v1RIgnorable(f->ents[i].tag))
        { orphan = f->ents[i].tag; found = true; break; }

    free(f->ents);
    f->ents = NULL;
    f->count = 0;

    if (found)
      {
        /* stderr, not Error(): this fires under -schemaload too, where the
           terminal is never initialised and Error() falls back to stdout --
           and stdout is where the field dump goes, so a refusal printed
           there would be indistinguishable from a load that worked. The
           revision gate above prints the same way, for the same reason. */
        char what[300];
        v1RDescribe(orphan, what, sizeof(what));
        fprintf(stderr,
            "incursion: this file carries field %s, which is not one "
            "this binary reads; it was written by a build that knows "
            "something this one does not\n", what);
        throw ECORRUPT;
      }
  }

/* inc-cjos0: INCURSION_TAG_SCAN=<file> appends "<scope path: owner, then each open embed> <tag> <kind> <file:line>" for
   every tag a LOADED save holds that a field list asked for; tools/check_number_values.sh
   part 4 maps each to a dump row. Off (one cached getenv) when unset. */
static void v1ScanProbe(uint16 tag, uint8 kind, const char *file, int line)
  {
    static FILE *f = NULL;
    static bool init = false;
    if (!init)
      { init = true; const char *p = getenv("INCURSION_TAG_SCAN"); if (p) f = fopen(p, "a"); }
    if (f)
      { fprintf(f, "%s %u %u %s:%d\n", v1Path.c_str(), (unsigned)tag, (unsigned)kind, file, line); fflush(f); }
  }

/* legacyRead: V1ArrayWiden16 reads a retired name on purpose; no other request may. */
static const V1Ent* v1Find(const char *name, int v1Line, const char *v1File, bool legacyRead)
  {
    if (!legacyRead && v1NameBarred(v1Path, name))
      v1RefuseBarred("read a save", name);
    if (v1FrameDepth == 0)
      return NULL;
    uint16 tag;
    if (!v1RFind(v1Path, name, &tag))
      return NULL;   /* the file has no such name: the constructed default stands */
    V1Frame *f = &v1Frames[v1FrameDepth - 1];
    for (int i = 0; i != f->count; i++)
      if (f->ents[i].tag == tag)
        {
          f->ents[i].used = 1;   /* asked for, so not unknown */
          v1ScanProbe(tag, f->ents[i].kind, v1File, v1Line);
          return &f->ents[i];
        }
    return NULL;
  }

/* ------------------------------------------------------------------------ */
/*                          the Registry methods                            */
/* ------------------------------------------------------------------------ */

bool Registry::V1Active()
  { return v1.mode != V1_OFF; }

void Registry::V1Field(const char *name, uint8 kind, void *p, size_t size, int v1Line, const char *v1File)
  {
    if (v1.mode == V1_OFF)
      return;   /* v0: the raw dump already carries scalars */
    ASSERT(v1KindFixedSize(kind) == size);
    if (v1.mode == V1_SAVE)
      {
        v1CovMark(p, size);
        uint16 tag = v1WNameId(name);
        v1PutU16(&v1Out, tag);
        v1PutU8(&v1Out, kind);
        v1Put(&v1Out, p, size);
        return;
      }
    const V1Ent *e = v1Find(name, v1Line, v1File);
    if (!e)
      return;   /* absent field: the constructed (zero) default stands */
    if (e->kind != kind)
      throw ECORRUPT;   /* known tag, unexpected kind */
    memcpy(p, e->pay, size);
  }

void Registry::V1Str(const char *name, String &s, int v1Line, const char *v1File)
  {
    if (v1.mode == V1_OFF)
      return;   /* unreached: FIELD_STR takes the legacy branch in v0 */
    if (v1.mode == V1_SAVE)
      {
        v1CovMark(&s, sizeof(String));
        const char *data = s.GetData();
        uint32 len = data ? (uint32)s.GetLength() : 0;
        uint16 tag = v1WNameId(name);
        v1PutU16(&v1Out, tag);
        v1PutU8(&v1Out, K_STR);
        v1PutU32(&v1Out, len);
        if (len)
          v1Put(&v1Out, data, len);
        return;
      }
    const V1Ent *e = v1Find(name, v1Line, v1File);
    if (!e)
      return;
    if (e->kind != K_STR)
      throw ECORRUPT;
    if (!e->size)
      return;   /* empty writes as len 0 and loads as the zeroed default */
    char *tmp = (char*) malloc((size_t)e->size + 1);
    if (!tmp)
      throw EMEMORY;
    memcpy(tmp, e->pay, e->size);
    tmp[e->size] = 0;
    s = tmp;
    free(tmp);
  }

void Registry::V1Blob(const char *name, void **p, size_t sz, int v1Line, const char *v1File)
  {
    if (v1.mode == V1_OFF)
      return;   /* unreached: FIELD_BLOB takes the legacy branch in v0 */
    if (v1.mode == V1_SAVE)
      {
        v1CovMark(p, sizeof(void*));
        uint32 len = *p ? (uint32)sz : 0;
        uint16 tag = v1WNameId(name);
        v1PutU16(&v1Out, tag);
        v1PutU8(&v1Out, K_BLOB);
        v1PutU32(&v1Out, len);
        if (len)
          v1Put(&v1Out, *p, len);
        return;
      }
    const V1Ent *e = v1Find(name, v1Line, v1File);
    if (!e)
      return;
    if (e->kind != K_BLOB)
      throw ECORRUPT;
    if (!e->size)
      { *p = NULL; return; }
    /* Every FIELD_BLOB caller loads its size fields before its blob line
       (load-direction ordering), so sz here is what the object's own loaded
       counts say the blob must be. A non-empty blob of any other length is
       corruption: the consumers index the allocation by those counts, so a
       shorter blob is a heap overread waiting in At()/GetText()/Execute.
       (The empty case above stays permissive: a NULL pointer wrote len 0
       regardless of what sz evaluated to at save time.)

       BOTH checks below are load-bearing, in this order. sz is a size_t
       computed from file-fed counts (sizeX*sizeY, DungeonSize, the module
       counts), so a crafted pair like sizeX=32767 sizeY=6554 makes it
       4,295,106,360 -- and a compare truncated to 32 bits would pass a
       139,064-byte blob (the product's low half) that the game then
       indexes as 214 million cells. The ceiling rejects any expected size
       past the same CFILE_SANE_MAX_SIZE bound every reader allocation
       honours; the full-width compare rejects any lie the ceiling lets
       through. The adversarial mutant map_grid_size_overflow
       (tools/craft_bad_v1_saves.py) holds this exact door shut. */
    if ((unsigned long long)sz > (unsigned long long)CFILE_SANE_MAX_SIZE)
      throw ECORRUPT;
    if ((unsigned long long)e->size != (unsigned long long)sz)
      throw ECORRUPT;
    void *blk = malloc(e->size);
    if (!blk)
      throw EMEMORY;
    memcpy(blk, e->pay, e->size);
    *p = blk;
  }

void Registry::V1Rid(const char *name, rID &m, int v1Line, const char *v1File)
  {
    if (v1.mode == V1_OFF)
      return;   /* v0: the raw dump already carries the rID */
    if (v1.mode == V1_SAVE)
      {
        v1CovMark(&m, sizeof(rID));
        uint16 tag = v1WNameId(name);
        v1PutU16(&v1Out, tag);
        v1PutU8(&v1Out, K_RID);
        v1PutU32(&v1Out, (uint32)m);
        return;
      }
    const V1Ent *e = v1Find(name, v1Line, v1File);
    if (!e)
      { m = 0; return; }
    if (e->kind != K_RID)
      throw ECORRUPT;
    uint32 saved;
    memcpy(&saved, e->pay, 4);
    if (saved == 0)
      { m = 0; return; }
    /* Deferred: park the saved rID in the slot and queue its address for
       SaveV1_ResolveNames(), which runs after the modules are reloaded. */
    m = (rID)saved;
    if (v1.slotQCount == v1.slotQCap)
      {
        v1.slotQCap = v1.slotQCap ? v1.slotQCap * 2 : 64;
        rID **nq = (rID**) realloc(v1.slotQ, v1.slotQCap * sizeof(rID*));
        if (!nq)
          throw EMEMORY;
        v1.slotQ = nq;
      }
    v1.slotQ[v1.slotQCount++] = &m;
  }

/* Status's members are bitfields: FIELD_RID cannot bind Status::eID to an
   rID&, and a stack temporary cannot be queued (it dies before the deferred
   resolve runs). So the Status itself -- heap-stable inside its collection's
   S array -- is queued, and the index parks in the eID bitfield. */
void Registry::V1RidStatus(const char *name, Status &s, int v1Line, const char *v1File)
  {
    if (v1.mode == V1_OFF)
      return;
    if (v1.mode == V1_SAVE)
      {
        rID e = (rID)s.eID;
        uint16 tag = v1WNameId(name);
        v1PutU16(&v1Out, tag);
        v1PutU8(&v1Out, K_RID);
        v1PutU32(&v1Out, (uint32)e);
        return;
      }
    const V1Ent *e = v1Find(name, v1Line, v1File);
    if (!e)
      { s.eID = 0; return; }
    if (e->kind != K_RID)
      throw ECORRUPT;
    uint32 saved;
    memcpy(&saved, e->pay, 4);
    if (saved == 0)
      { s.eID = 0; return; }
    s.eID = (int32)saved;
    if (v1.statQCount == v1.statQCap)
      {
        v1.statQCap = v1.statQCap ? v1.statQCap * 2 : 64;
        Status **nq = (Status**)
            realloc(v1.statQ, v1.statQCap * sizeof(Status*));
        if (!nq)
          throw EMEMORY;
        v1.statQ = nq;
      }
    v1.statQ[v1.statQCount++] = &s;
  }

void Registry::V1Array(const char *name, void *p, size_t elemSize, uint32 count, int v1Line, const char *v1File)
  {
    if (v1.mode == V1_OFF)
      /* REACHED, and it must stay a no-op return. FIELD_ARRAY sits in an
         ARCHIVE_CLASS body -- Creature's Attr[ATTR_LAST] (inc/Creature.h) --
         so the v0 save and load paths run this line for every creature. The
         v0 raw dump already carries the array's bytes; writing anything here
         would corrupt the v0 format. */
      return;
    if (v1.mode == V1_SAVE)
      {
        /* A fixed array is a field like any other, so it covers its own
           bytes. Without this, the first array member declared -- Creature's
           Attr[ATTR_LAST] -- read as 82 uncovered bytes and no pin row could
           honestly account for them. */
        v1CovMark(p, (size_t)count * elemSize);
        uint16 tag = v1WNameId(name);
        v1PutU16(&v1Out, tag);
        v1PutU8(&v1Out, K_ARRAY);
        v1PutU32(&v1Out, count);
        v1PutU32(&v1Out, (uint32)elemSize);
        if (count)
          v1Put(&v1Out, p, (size_t)count * elemSize);
        return;
      }
    const V1Ent *e = v1Find(name, v1Line, v1File);
    if (!e)
      return;
    if (e->kind != K_ARRAY)
      throw ECORRUPT;
    uint32 c, es;
    memcpy(&c, e->pay, 4);
    memcpy(&es, e->pay + 4, 4);
    /* A limit that sizes a saved array may grow (spec section 6.1): a saved
       array shorter than this build's loads into the front of it, and the
       rest stays as the zeroed object holds it. A longer one is a shrink and
       refuses, as does a different element size. */
    if (c > count || es != (uint32)elemSize)
      throw ECORRUPT;
    if (c)
      memcpy(p, e->pay + 8, (size_t)c * es);
  }

void Registry::V1ArrayRows(const char *name, void *p, size_t elemSize, uint32 rows, uint32 rowLen, uint32 savedRowLen, uint32 tail, int v1Line, const char *v1File)
  {
    if (v1.mode != V1_LOAD)
      {
        V1Array(name, p, elemSize, rows * rowLen, v1Line, v1File);   /* V1_OFF: no-op; V1_SAVE: the flat array */
        return;
      }
    const V1Ent *e = v1Find(name, v1Line, v1File);
    if (!e)
      return;
    if (e->kind != K_ARRAY)
      throw ECORRUPT;
    uint32 c, es;
    memcpy(&c, e->pay, 4);
    memcpy(&es, e->pay + 4, 4);
    if (es != (uint32)elemSize)
      throw ECORRUPT;
    /* A row that grew is the only change this accepts: the file's rows are no
       longer than this build's, and no more of them. */
    if (savedRowLen == 0 || savedRowLen > rowLen || tail > savedRowLen
        || c % savedRowLen != 0 || c / savedRowLen > rows)
      throw ECORRUPT;
    uint32 savedRows = c / savedRowLen;
    const uint8 *src = e->pay + 8;
    uint8 *dst = (uint8*) p;
    uint32 head = savedRowLen - tail;
    for (uint32 r = 0; r != savedRows; r++)
      {
        const uint8 *s = src + (size_t)r * savedRowLen * es;
        uint8 *d = dst + (size_t)r * rowLen * es;
        if (head)
          memcpy(d, s, (size_t)head * es);
        if (tail)
          memcpy(d + (size_t)(rowLen - tail) * es, s + (size_t)head * es, (size_t)tail * es);
      }
  }

/* inc-vqla: read a fixed uint16 array written under a retired tag and widen
   it into the uint32 array this build holds. V1_OFF (v0 raw dump) and V1_SAVE
   (writes newTag through FIELD_ARRAY instead, never oldTag) are no-ops. On a
   load, v1Find marks oldTag used so v1PopFrame does not refuse the frame; the
   shape must be exactly a uint16 array of `count` elements. If newTag is also
   in the frame, the new form is the truth: consume oldTag but copy nothing. */
void Registry::V1ArrayWiden16(const char *newName, const char *oldName, uint32 *p,
                              uint32 count, int v1Line, const char *v1File)
  {
    if (v1.mode != V1_LOAD)
      return;
    const V1Ent *e = v1Find(oldName, v1Line, v1File, true);
    if (!e)
      return;
    if (e->kind != K_ARRAY)
      throw ECORRUPT;
    uint32 c, es;
    memcpy(&c, e->pay, 4);
    memcpy(&es, e->pay + 4, 4);
    if (c > count || es != 2)
      throw ECORRUPT;
    if (v1Find(newName, v1Line, v1File))
      return;   /* the widened form supersedes the old one */
    for (uint32 i = 0; i != c; i++)
      {
        uint16 v;
        memcpy(&v, e->pay + 8 + (size_t)i * 2, 2);
        p[i] = (uint32)v;
      }
  }

static void v1EmbedBegin(const char *base, const char *idname, void *member, size_t size, int v1Line, const char *v1File)
  {
    if (v1.mode == V1_OFF)
      return;
    if (v1.mode == V1_SAVE)
      {
        v1CovOpenEmbed(base, member, size);
        uint16 tag = v1WNameId(idname);   /* in the parent frame, under the parent scope */
        if (v1ProbeDepth < V1_MAX_DEPTH) v1ProbeStack[v1ProbeDepth++] = v1ProbeScope;
        v1PutU16(&v1Out, tag);
        v1PutU8(&v1Out, K_EMBED);
        if (v1.wEmbedDepth == V1_MAX_DEPTH)
          { Error("SaveV1: embed nesting too deep"); throw ECORRUPT; }
        v1.wEmbedPatch[v1.wEmbedDepth++] = v1Out.len;
        v1PutU32(&v1Out, 0);   /* length placeholder */
        v1PathPush(base);
        v1WFrameOpen(v1.wEmbedDepth);
        return;
      }
    const V1Ent *e = v1Find(idname, v1Line, v1File);
    if (v1ProbeDepth < V1_MAX_DEPTH) v1ProbeStack[v1ProbeDepth++] = v1ProbeScope;   /* inc-cjos0 */
    v1PathPush(base);
    if (!e)
      { v1PushFrame(NULL, 0); return; }   /* absent: defaults stand */
    if (e->kind != K_EMBED)
      throw ECORRUPT;
    V1Ent *ents; int count;
    v1ScanFields(e->pay, e->size, &ents, &count);
    v1PushFrame(ents, count);
  }

void Registry::V1EmbedBegin(const char *name, void *member, size_t size, int v1Line, const char *v1File)
  { v1EmbedBegin(name, name, member, size, v1Line, v1File); }

/* "<name>#<i>" for the i-th element of a run. */
#define V1_IDX_NAME(buf, name, idx) char buf[160]; snprintf(buf, sizeof(buf), "%s#%u", (name), (unsigned)(idx))

void Registry::V1EmbedBegin_AT(const char *name, uint32 idx, void *member, size_t size, int v1Line, const char *v1File)
  { V1_IDX_NAME(n, name, idx); v1EmbedBegin(name, n, member, size, v1Line, v1File); }

void Registry::V1Str_AT(const char *name, uint32 idx, String &s, int v1Line, const char *v1File)
  { V1_IDX_NAME(n, name, idx); V1Str(n, s, v1Line, v1File); }

void Registry::V1Blob_AT(const char *name, uint32 idx, void **p, size_t sz, int v1Line, const char *v1File)
  { V1_IDX_NAME(n, name, idx); V1Blob(n, p, sz, v1Line, v1File); }

void Registry::V1Rid_AT(const char *name, uint32 idx, rID &m, int v1Line, const char *v1File)
  { V1_IDX_NAME(n, name, idx); V1Rid(n, m, v1Line, v1File); }

void Registry::V1EmbedEnd()
  {
    if (v1.mode == V1_OFF)
      return;
    if (v1.mode == V1_SAVE)
      {
        v1PutU16(&v1Out, 0);   /* the nested scope's terminator */
        if (v1ProbeDepth > 0) v1ProbeScope = v1ProbeStack[--v1ProbeDepth];
        v1PathPop();
        ASSERT(v1.wEmbedDepth > 0);
        size_t patch = v1.wEmbedPatch[--v1.wEmbedDepth];
        v1Patch32(&v1Out, patch, (uint32)(v1Out.len - (patch + 4)));
        v1CovCloseEmbed();
        return;
      }
    if (v1ProbeDepth > 0) v1ProbeScope = v1ProbeStack[--v1ProbeDepth];   /* inc-cjos0 */
    v1PathPop();
    v1PopFrame();
  }

void Registry::V1Cover(const void *p, size_t size)
  {
    if (v1.mode != V1_SAVE)
      return;
    v1CovMark(p, size);
  }

/* ------------------------------------------------------------------------ */
/*              per-element field lists for non-POD array elements          */
/* ------------------------------------------------------------------------ */

/* These run only on the v1 path: the arrays' owners reach them through
   FIELD_OBJ's V1Active() branch, and the elements through FIELD_EMBED,
   which has no v0 branch at all. The v0 path still raw-dumps the arrays
   through Array::Serialize, exactly as before. Embedded tag scopes start
   at 1. */

void Field::FieldsV1(Registry &r)
  {
    r.V1ProbeScope("Field");
    FIELD_RID("eID", eID);
    FIELD_U32("FType", FType);
    FIELD_U32("Image", Image);          /* Glyph */
    FIELD_U8 ("cx", cx);
    FIELD_U8 ("cy", cy);
    FIELD_U8 ("rad", rad);
    FIELD_I16("Dur", Dur);
    FIELD_H  ("Creator", Creator);
    FIELD_H  ("Next", Next);
    FIELD_I8 ("Color", Color);
  }

void TerraRecord::FieldsV1(Registry &r)
  {
    r.V1ProbeScope("TerraRecord");
    FIELD_I16("key", key);
    FIELD_I16("Duration", Duration);
    FIELD_I8 ("SaveDC", SaveDC);
    FIELD_I8 ("DType", DType);
    FIELD_I8 ("pval_Number", pval.Number);
    FIELD_I8 ("pval_Sides", pval.Sides);
    FIELD_I8 ("pval_Bonus", pval.Bonus);
    FIELD_RID("eID", eID);
    FIELD_H  ("Creator", Creator);
  }

void LimboEntry::FieldsV1(Registry &r)
  {
    r.V1ProbeScope("LimboEntry");
    FIELD_H  ("h", h);
    FIELD_H  ("Target", Target);
    FIELD_U8 ("x", x);
    FIELD_U8 ("y", y);
    FIELD_RID("mID", mID);
    FIELD_I8 ("Depth", Depth);
    FIELD_I8 ("OldDepth", OldDepth);
    FIELD_U32("Arrival", Arrival);
    /* v0 raw-dumped the String struct itself, restoring a Buffer pointer
       into the writing process's dead heap; v1 stores the text. A zeroed
       String (the load side's memset below) is a valid empty one -- Buffer
       NULL, Length 0, Canary 0 -- so plain assignment works. */
    FIELD_STR("Message", Message);
  }

void ModuleRecord::FieldsV1(Registry &r)
  {
    r.V1ProbeScope("ModuleRecord");
    FIELD_U8 ("Slot", Slot);
    FIELD_H  ("hMod", hMod);
    FIELD_ARRAY("FName", FName, 1, 1024);
  }

/* ------------------------------------------------------------------------ */
/*                     the packed map grid (Map tag 672)                    */
/* ------------------------------------------------------------------------ */

/* The 8-byte packed tile the grid record carries. The comment and
   static_asserts beside LocationInfo (inc/Map.h) are the normative layout
   statement; these two loops implement it, reading and writing every
   bitfield BY NAME -- never a memcpy of the bitfield block, because the
   compiler owns that block's bit order and padding, and letting them reach
   the file was the layout defect this record removed (SCHEMA_REV 0 -> 1).
   Glyph, Memory and Contents travel as sibling blobs in the grid record;
   they are not part of this element. */
static void v1PackTile(const LocationInfo *t, uint8 *d)
  {
    uint16 flags = (uint16)
        ( ((uint16)t->Opaque     << 0)  | ((uint16)t->Obscure    << 1)
        | ((uint16)t->Lit        << 2)  | ((uint16)t->Bright     << 3)
        | ((uint16)t->Solid      << 4)  | ((uint16)t->Shade      << 5)
        | ((uint16)t->hasField   << 6)  | ((uint16)t->Dark       << 7)
        | ((uint16)t->mLight     << 8)  | ((uint16)t->mTerrain   << 9)
        | ((uint16)t->cOpaque    << 10) | ((uint16)t->Special    << 11)
        | ((uint16)t->isWall     << 12) | ((uint16)t->isVault    << 13)
        | ((uint16)t->isSkylight << 14) | ((uint16)t->mObscure   << 15) );
    d[0] = (uint8)t->Region;
    d[1] = (uint8)t->Terrain;
    d[2] = (uint8)(flags & 0xFF);
    d[3] = (uint8)(flags >> 8);
    d[4] = (uint8)(t->Visibility & 0xFF);
    d[5] = (uint8)((t->Visibility >> 8) & 0xFF);
    d[6] = 0;   /* reserved */
    d[7] = 0;   /* reserved */
  }

static void v1UnpackTile(const uint8 *d, LocationInfo *t)
  {
    uint16 flags = (uint16)(d[2] | ((uint16)d[3] << 8));
    t->Region     = d[0];
    t->Terrain    = d[1];
    t->Opaque     = (flags >> 0)  & 1;
    t->Obscure    = (flags >> 1)  & 1;
    t->Lit        = (flags >> 2)  & 1;
    t->Bright     = (flags >> 3)  & 1;
    t->Solid      = (flags >> 4)  & 1;
    t->Shade      = (flags >> 5)  & 1;
    t->hasField   = (flags >> 6)  & 1;
    t->Dark       = (flags >> 7)  & 1;
    t->mLight     = (flags >> 8)  & 1;
    t->mTerrain   = (flags >> 9)  & 1;
    t->cOpaque    = (flags >> 10) & 1;
    t->Special    = (flags >> 11) & 1;
    t->isWall     = (flags >> 12) & 1;
    t->isVault    = (flags >> 13) & 1;
    t->isSkylight = (flags >> 14) & 1;
    t->mObscure   = (flags >> 15) & 1;
    t->Visibility = (uint16)(d[4] | ((uint16)d[5] << 8));
    /* d[6], d[7]: reserved, ignored until a flag is appended there */
  }

#ifdef DEBUG
/* Runs once, at the first grid write. Fills one LocationInfo with all-ones
   in EVERY declared field -- the fill list below is maintained WITH the
   pack loop -- packs it, unpacks into a zeroed second tile, and memcmps
   the two. Any field the pack or the unpack loop drops, truncates or
   mis-orders fails immediately; a field added to the struct and to this
   fill list but not to both loops fails the same way. Glyph, Memory and
   Contents travel as sibling blobs in the grid record, so the probe routes
   them the way the real loops do: whole-word copies. */
static void v1GridProbe(void)
  {
    static bool fired;
    if (fired)
      return;
    fired = true;
    LocationInfo a, b;
    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    a.Glyph = 0xFFFFFFFFu;
    a.Region = 0xFF;   a.Terrain = 0xFF;
    a.Opaque = 1;      a.Obscure = 1;    a.Lit = 1;        a.Bright = 1;
    a.Solid = 1;       a.Shade = 1;      a.hasField = 1;   a.Dark = 1;
    a.mLight = 1;      a.mTerrain = 1;   a.cOpaque = 1;    a.Special = 1;
    a.isWall = 1;      a.isVault = 1;    a.isSkylight = 1; a.mObscure = 1;
    a.Visibility = 0xFFFF;
    a.Memory = 0xFFFFFFFFu;
    a.Contents = (hObj)-1;
    uint8 d[8];
    v1PackTile(&a, d);
    v1UnpackTile(d, &b);
    b.Glyph    = a.Glyph;      /* sibling blob, as GridFieldsV1's copy */
    b.Memory   = a.Memory;     /* sibling blob */
    b.Contents = a.Contents;   /* sibling blob */
    if (memcmp(&a, &b, sizeof(a)))
      Fatal("SaveV1: the packed tile layout dropped or mis-ordered a "
            "LocationInfo field; fix the pack/unpack loops and the fill "
            "list in v1GridProbe together");
  }
#endif

/* Map's grid record (tag 672, K_EMBED -- the SCHEMA_REV 0 -> 1 change):
     1: K_I16 sizeX      2: K_I16 sizeY     3: K_U8 elemSize (= 8)
     4: K_BLOB packed    sizeX*sizeY*8 bytes -- the tile image above
     5: K_BLOB glyphs    sizeX*sizeY*4 bytes -- LocationInfo::Glyph
     6: K_BLOB memory    sizeX*sizeY*4 bytes -- LocationInfo::Memory
     7: K_BLOB contents  sizeX*sizeY*4 bytes -- LocationInfo::Contents
   Called only from the tag-672 embed in Map's ARCHIVE_CLASS body, so it
   runs on the v1 path alone. Map's own sizeX/sizeY field lines sit ABOVE
   the embed line (load-direction ordering), so on load they hold the
   file's values by the time this runs; the record's own dimensions are
   cross-checked against them, and elemSize must be 8 -- either
   disagreement is corruption, named on stderr. The blob sizes are computed
   in size_t from the already-bounded dimensions, and V1Blob's
   CFILE_SANE_MAX_SIZE ceiling + full-width compare (see its own comment)
   reject any lie about their lengths -- nothing is re-truncated here. */
void Map::GridFieldsV1(Registry &r)
  {
    r.V1ProbeScope("MapGrid");   /* its own scope: gx and gy are not Map's sizeX and sizeY (spec 5.1) */
    size_t n = (size_t)sizeX * (size_t)sizeY;
    int16 gx = 0, gy = 0;
    uint8 elem = 0;
    uint8 *packed = NULL;
    uint32 *glyphs = NULL, *memw = NULL;
    hObj *conts = NULL;
    size_t i;

    if (r.Saving())
      {
#ifdef DEBUG
        v1GridProbe();
#endif
        gx = sizeX; gy = sizeY; elem = 8;
        if (Grid && n)
          {
            packed = (uint8*)  malloc(n * 8);
            glyphs = (uint32*) malloc(n * 4);
            memw   = (uint32*) malloc(n * 4);
            conts  = (hObj*)   malloc(n * 4);
            if (!packed || !glyphs || !memw || !conts)
              {
                free(packed); free(glyphs); free(memw); free(conts);
                throw EMEMORY;
              }
            for (i = 0; i != n; i++)
              {
                v1PackTile(&Grid[i], packed + i * 8);
                glyphs[i] = Grid[i].Glyph;
                memw[i]   = Grid[i].Memory;
                conts[i]  = Grid[i].Contents;
              }
          }
      }

    try
      {
        FIELD_I16("gx", gx);
        FIELD_I16("gy", gy);
        FIELD_U8 ("elem", elem);
        if (r.Loading())
          if (gx != sizeX || gy != sizeY || elem != 8)
            {
              fprintf(stderr,
                  "incursion: the grid record claims %d x %d cells of %d "
                  "bytes; the map's own fields say %d x %d of 8\n",
                  (int)gx, (int)gy, (int)elem, (int)sizeX, (int)sizeY);
              throw ECORRUPT;
            }
        r.V1Blob("packed", (void**)&packed, n * 8);
        r.V1Blob("glyphs", (void**)&glyphs, n * 4);
        r.V1Blob("memw", (void**)&memw,   n * 4);
        r.V1Blob("conts", (void**)&conts,  n * 4);
        if (r.Loading())
          {
            Grid = NULL;
            if (n && packed && glyphs && memw && conts)
              {
                Grid = (LocationInfo*) malloc(sizeof(LocationInfo) * n);
                if (!Grid)
                  throw EMEMORY;
                memset(Grid, 0, sizeof(LocationInfo) * n);
                for (i = 0; i != n; i++)
                  {
                    v1UnpackTile(packed + i * 8, &Grid[i]);
                    Grid[i].Glyph    = glyphs[i];
                    Grid[i].Memory   = memw[i];
                    Grid[i].Contents = conts[i];
                  }
              }
            else if (packed || glyphs || memw || conts)
              {
                /* Some of the four payload blobs are empty and others are
                   not: no writer produces that. (All four empty with a
                   non-empty size leaves Grid NULL, and the trailing check
                   in Map's ARCHIVE_CLASS body refuses that file.) */
                fprintf(stderr, "incursion: the grid record is missing "
                        "part of its payload\n");
                throw ECORRUPT;
              }
          }
      }
    catch (...)
      {
        free(packed); free(glyphs); free(memw); free(conts);
        throw;
      }
    free(packed); free(glyphs); free(memw); free(conts);
  }

/* The four Array member specialisations, declared in inc/Map.h and
   inc/Res.h beside their element structs. Same shape as the generic POD
   FieldsV1 in src/Base.cpp -- Count, bound it, allocate, then the elements
   -- except each element is an embed of named fields instead of raw bytes,
   because these element types carry rIDs, handles or a String. The 0xFFF0
   ceiling keeps 3+i inside the uint16 tag space; every one of these arrays
   counts in the tens at most in a real game, so only a crafted file can
   reach it (file-fed impossible value: ECORRUPT). */
#define V1_ELEM_ARRAY_FIELDS(S)                                           \
    {                                                                     \
      uint32 i;                                                           \
      r.V1ProbeScope("Array");   /* inc-cjos0 tag probe */                  \
      FIELD_U32("Count", Count);                                                \
      if (r.Loading())                                                    \
        {                                                                 \
          if (Count > 0xFFF0 ||                                           \
              (unsigned long long)Count * sizeof(S) >                     \
              (unsigned long long)CFILE_SANE_MAX_SIZE)                    \
            throw ECORRUPT;                                               \
          Size = Count;                                                   \
          Items = NULL;                                                   \
          if (Size)                                                       \
            {                                                             \
              Items = (S*) malloc(sizeof(S)*Size);                        \
              if (!Items)                                                 \
                throw EMEMORY;                                            \
              memset(Items,0,sizeof(S)*Size);                             \
            }                                                             \
        }                                                                 \
      for (i = 0; i != Count; i++)                                        \
        FIELD_EMBED_AT("Element", i, Items[i]);                             \
    }

template<> void Array<Field,10,5>::FieldsV1(Registry &r)
    V1_ELEM_ARRAY_FIELDS(Field)

template<> void Array<TerraRecord,0,5>::FieldsV1(Registry &r)
    V1_ELEM_ARRAY_FIELDS(TerraRecord)

template<> void Array<LimboEntry,20,10>::FieldsV1(Registry &r)
    V1_ELEM_ARRAY_FIELDS(LimboEntry)

template<> void Array<ModuleRecord,5,5>::FieldsV1(Registry &r)
    V1_ELEM_ARRAY_FIELDS(ModuleRecord)

#undef V1_ELEM_ARRAY_FIELDS

/* ------------------------------------------------------------------------ */
/*                               the writer                                 */
/* ------------------------------------------------------------------------ */

/* The caller writes the complete fileHeader first -- SaveSchemaID() into
   Version, Compression = SaveV1_Raw() ? 0 : 1 -- exactly as v0's callers
   write theirs. This writes one group: placeholder groupHeader, the records,
   SIGNATURE_TWO, then backpatches the real header. */
int16 Registry::SaveGroupV1(Term &t, hObj hGroup)
  {
    groupHeader gh;
    int32 i;
    RegNode *r;
    uint32 ghPos;

    v1WriterTeardown();   /* stale state from an aborted run, if any */
    V1SaveScope guard(&saveMode);
#ifdef DEBUG
    long covBefore = v1CovFindings;
#endif

    t.Seek(0, SEEK_END);
    ghPos = t.Tell();
    memset(&gh, 0, sizeof(gh));
    t.FWrite(&gh, sizeof(gh));

    v1.mode = V1_SAVE;
    saveMode = true;

    gh.objCount = 0;
    for (i = 0; i != OBJ_TABLE_SIZE; i++)
      if (ObjTable[i].pObj)
        {
          r = &(ObjTable[i]);
          while (r)
            {
              if (!r->pObj->inGroup(hGroup))
                { r = r->Next; continue; }

              Object *o = r->pObj;
              hCurrent = o->myHandle;
              gh.objCount++;
              SaveFailProbe(false, gh.objCount);

              v1PathReset();
              v1WFrameOpen(0);
              v1CovBegin(o);
              /* The envelope carries Type and myHandle; no FIELD_ line
                 does, and they must not be absorbed into pad rows. */
              V1Cover(&(o->Type), sizeof(o->Type));
              V1Cover(&(o->myHandle), sizeof(o->myHandle));

              size_t fvStart = v1Out.len;
              v1FvMembers.clear();
              v1PutU8(&v1Out, (uint8)o->Type);
              v1PutU32(&v1Out, (uint32)o->myHandle);
              size_t lenPos = v1Out.len;
              v1PutU32(&v1Out, 0);   /* length placeholder */

              o->Serialize(*this, true);

              v1PutU16(&v1Out, 0);   /* record terminator */
              v1Patch32(&v1Out, lenPos, (uint32)(v1Out.len - (lenPos + 4)));
              ASSERT(v1.wEmbedDepth == 0);
              { extern void V1FvRec(size_t, uint8, uint32); V1FvRec(fvStart, (uint8)o->Type, (uint32)o->myHandle); }
              v1CovEnd();

              r = r->Next;
            }
        }

    /* The name table is the group's last record. */
    v1WriteNameTable();
    gh.objCount++;

#ifdef DEBUG
    /* Constraint 8: the coverage check is non-optional, and a finding on the
       REAL save path must refuse the save loudly, never write a file whose
       records silently miss (or double-carry) bytes. Each finding was
       already reported by Error() as it was found; this turns the batch
       into a save failure. The file is left with its zeroed placeholder
       groupHeader, which no reader accepts (Signature check), and
       Game::SaveGame's catch shows the player "Error writing save file
       (Corrupt File)". DEBUG only: a shipping build carries no coverage
       map to judge by. */
    if (v1CovFindings != covBefore)
      {
        fprintf(stderr,
            "incursion: refusing to write a v1 save: %ld schema coverage "
            "finding(s) -- see the SCHEMA COVERAGE errors above\n",
            v1CovFindings - covBefore);
        throw ECORRUPT;
      }
#endif

    { uint32 sig = SIGNATURE_TWO; v1Put(&v1Out, &sig, 4); }

    gh.groupSize = (int32)v1Out.len;
    if (SaveV1_Raw())
      {
        t.FWrite(v1Out.p, v1Out.len);
        gh.compSize = (int32)v1Out.len;
      }
    else
      {
        /* WIRE FORMAT: for IS1.x files, fileHeader.Compression == 1 MEANS
           zlib level 6 (0 stays raw). v0 keeps its CFile RLE untouched.
           RLE was measured hopeless on tagged records -- it compresses
           runs, and a tag stream has none: seed-1 smoke save, 2026-08-24,
           552,209 raw -> 332,517 RLE (60.2%) but 26,430 zlib-6 (4.8%);
           the v0 file of the same seed is 239,535. libz is already a link
           dependency (CFile's LZ path). */
        uLongf clen = compressBound((uLong)v1Out.len);
        Bytef *cbuf = (Bytef*) malloc(clen);
        if (!cbuf)
          throw EMEMORY;
        if (compress2(cbuf, &clen, (const Bytef*)v1Out.p,
                      (uLong)v1Out.len, 6) != Z_OK)
          {
            free(cbuf);
            throw EMEMORY;   /* compress2 fails only on memory/param */
          }
        t.FWrite(cbuf, (size_t)clen);
        free(cbuf);
        gh.compSize = (int32)clen;
      }

    gh.Signature  = SIGNATURE;
    gh.hGroup     = hGroup;
    gh.dataCount  = 0;   /* v1 has no data-block section */
    gh.LastHandle = LastUsedHandle;
    t.Seek(ghPos, SEEK_SET);
    t.FWrite(&gh, sizeof(gh));
    t.Seek(0, SEEK_END);

    /* guard clears saveMode and tears the writer context down. No
       SaveFixupScope: v1 never parks handles in pointer slots and never
       mutates the object -- the hand-written per-mode staging lines in the
       bodies (Thing's hm) are idempotent. */
    return 0;
  }

/* ------------------------------------------------------------------------ */
/*                               the reader                                 */
/* ------------------------------------------------------------------------ */

static bool v1KnownRecordType(uint8 t)
  {
    switch (t)
      {
        case T_GAME: case T_MAP: case T_MONSTER: case T_PLAYER:
        case T_MODULE: case T_PORTAL: case T_DOOR: case T_TRAP:
        case T_FEATURE:
          return true;
      }
    return t >= T_FIRSTITEM && t <= T_LASTITEM;
  }

/* Read the decimal revision out of fileHeader.Version ("IS1." + digits).
   The buffer is char[12] straight off the file with NO NUL guarantee, so
   every read here is bounded by verLen and nothing in it may reach strcmp,
   atoi or a bare %s. Returns false unless the tail after the prefix is one
   or more decimal digits followed only by NUL padding, which is what makes
   "IS1.0AAAAAAA" a malformed stamp and not revision 0. */
static bool v1ParseRevision(const char *ver, size_t verLen, uint32 *out)
  {
    size_t i = 4;   /* the "IS1." prefix is checked by LoadGroup's dispatch */
    uint32 rev = 0;
    int digits = 0;

    for (; i != verLen && ver[i] >= '0' && ver[i] <= '9'; i++)
      {
        if (digits == 9)
          return false;   /* nine digits already exceeds any real revision,
                             and a tenth could overflow the accumulator */
        rev = rev * 10 + (uint32)(ver[i] - '0');
        digits++;
      }
    if (!digits)
      return false;
    for (; i != verLen; i++)
      if (ver[i] != '\0')
        return false;     /* trailing junk after the digits */
    *out = rev;
    return true;
  }

int16 Registry::LoadGroupV1(Term &t, fileHeader &fh, hObj hGroup)
  {
    groupHeader gh;
    int32 i;
    uint8 *buf = NULL;
    /* Pass-1 bookkeeping for the two-pass load below: each record's scanned
       entry list (pointing into buf) and its constructed object, held until
       pass 2 replays them. */
    struct V1Loaded { V1Ent *ents; int count; Object *o; };
    V1Loaded *loaded = NULL;
    uint32 loadedCount = 0, loadedCap = 0;

    /* The schema-revision gate (wire-format section, schema revisions). Three
       refusals, each naming the file's stamp and this binary's, and each
       printing the file's stamp with a BOUNDED %.12s: fh.Version has no NUL
       guarantee, so a bare %s would run on into fh.Name on a crafted header
       of 12 non-NUL bytes.

       A revision BETWEEN MIN_READ_REV and SCHEMA_REV loads. Every field it
       lacks takes the constructed default, which is the rule that lets a tag
       be added without invalidating the saves written before it. What that
       rule does NOT cover is a tag whose meaning changed or whose reader was
       deleted, and MIN_READ_REV is where that is declared. */
    uint32 fileRev;
    if (!v1ParseRevision(fh.Version, sizeof(fh.Version), &fileRev))
      {
        fprintf(stderr,
            "incursion: this file's save-schema revision \"%.12s\" is not "
            "\"IS1.\" followed by a decimal number; this binary implements "
            "\"%s\"\n", fh.Version, SaveSchemaID());
        throw EBADVER;
      }
    if (fileRev > (uint32)SCHEMA_REV)
      {
        fprintf(stderr,
            "incursion: this file is save-schema revision \"%.12s\", NEWER "
            "than the \"%s\" this binary implements; a later build wrote it, "
            "and this one cannot know what it added\n",
            fh.Version, SaveSchemaID());
        throw EBADVER;
      }
    if (fileRev < (uint32)MIN_READ_REV)
      {
        fprintf(stderr,
            "incursion: this file is save-schema revision \"%.12s\", OLDER "
            "than revision %d, the oldest this binary still reads; it "
            "implements \"%s\"\n",
            fh.Version, MIN_READ_REV, SaveSchemaID());
        throw EBADVER;
      }

    v1ReaderTeardown();
    v1ResolveTeardown();   /* stale state from an aborted load, if any */
    V1LoadScope guard;
    v1.mode = V1_LOAD;
    v1FileRevision = fileRev;

    /* The group walk, as LoadGroup's (src/Registry.cpp). */
    for (i = 0; i != fh.numGroups; i++)
      {
        t.FRead(&gh, sizeof(gh));
        if (gh.Signature != SIGNATURE)
          throw ECORRUPT;
        if ((gh.hGroup == hGroup) || !hGroup)
          goto foundGroup;
        t.Seek(gh.groupSize, SEEK_CUR);
      }
    throw ENOCHUNK;

foundGroup:
    /* The compSize/groupSize range checks, verbatim from LoadGroup
       (src/Registry.cpp:909-920): same ECORRUPT behaviour, same
       CFILE_SANE_MAX_SIZE ceiling. */
    {
        int32 herePos = t.Tell();
        int32 fileEnd;
        t.Seek(0, SEEK_END);
        fileEnd = t.Tell();
        t.Seek(herePos, SEEK_SET);

        if (gh.compSize <= 0 || gh.groupSize <= 0 ||
            gh.compSize > (fileEnd - herePos) ||
            gh.groupSize > CFILE_SANE_MAX_SIZE)
            throw ECORRUPT;
    }

    buf = (uint8*) malloc(gh.groupSize);
    if (!buf)
      throw EMEMORY;

    try
      {
        if (fh.Compression == 0)
          {
            /* Raw payload: exactly groupSize bytes on disk. The adversarial
               suite crafts and loads raw-mode files, so this branch is
               load-bearing, not a debug nicety. */
            if (gh.compSize != gh.groupSize)
              throw ECORRUPT;
            t.FRead(buf, gh.groupSize);
          }
        else if (fh.Compression == 1)
          {
            /* WIRE FORMAT: for IS1.x files, Compression == 1 MEANS zlib
               level 6 -- see the matching note in SaveGroupV1. Bounds: buf
               is groupSize bytes and groupSize passed the
               CFILE_SANE_MAX_SIZE ceiling above, so a crafted header
               cannot drive an unbounded inflate -- uncompress() caps its
               output at dlen; compSize passed the bytes-left-in-file
               check, so cbuf is bounded too. A stream that inflates to
               any size other than groupSize exactly is corruption. */
            Bytef *cbuf = (Bytef*) malloc(gh.compSize);
            if (!cbuf)
              throw EMEMORY;
            uLongf dlen = (uLongf)gh.groupSize;
            int zr;
            try
              {
                t.FRead(cbuf, gh.compSize);
              }
            catch (...)
              { free(cbuf); throw; }
            zr = uncompress((Bytef*)buf, &dlen, cbuf, (uLong)gh.compSize);
            free(cbuf);
            if (zr != Z_OK || dlen != (uLongf)gh.groupSize)
              throw ECORRUPT;
          }
        else
          throw ECORRUPT;

        LastUsedHandle = max(LastUsedHandle, gh.LastHandle);

        /* The names first (spec 5.2): found by skipping records by length,
           or built from the frozen legacy table for a revision 3-6 file. */
        v1BuildReaderNames(buf, (size_t)gh.groupSize, gh.objCount, fileRev);

        /* TWO PASSES, for the same reason v0's LoadGroup ends with a
           whole-group Serialize loop over LoadedObjects
           (src/Registry.cpp:1050-1054): a body's load fixup can look
           another object up by handle -- Thing's `m = oMap(hm)` is the
           one that found this -- and the objects arrive in ObjTable hash
           order, so the referenced object is registered later than the
           referencing one about half the time. Pass 1 constructs and
           registers every object; pass 2 replays every field list against
           a registry that already knows every handle. */
        size_t pos = 0, len = (size_t)gh.groupSize;
        for (i = 0; i != gh.objCount; i++)
          {
            uint8 oType; uint32 handle, recLen;
            if (pos + 9 > len)
              throw ECORRUPT;
            oType = buf[pos];
            memcpy(&handle, buf + pos + 1, 4);
            memcpy(&recLen, buf + pos + 5, 4);
            pos += 9;
            if (recLen > len - pos)
              throw ECORRUPT;

            if (!v1KnownRecordType(oType))
              {
                /* An unknown record type is skipped whole via length --
                   the extensibility rule one level up from unknown tags. */
                pos += recLen;
                continue;
              }

            /* Scanned NOW, in pass 1, so a malformed field stream rejects
               the whole load before any object's fields have landed; kept
               (it points into buf) for pass 2 to replay. */
            V1Ent *ents; int entCount;
            v1ScanFields(buf + pos, recLen, &ents, &entCount);
            if (loadedCount == loadedCap)
              {
                loadedCap = loadedCap ? loadedCap * 2 : 64;
                V1Loaded *nl = (V1Loaded*)
                    realloc(loaded, loadedCap * sizeof(V1Loaded));
                if (!nl)
                  { free(ents); throw EMEMORY; }
                loaded = nl;
              }
            loaded[loadedCount].ents = ents;
            loaded[loadedCount].count = entCount;
            loaded[loadedCount].o = NULL;
            loadedCount++;   /* now, so a throw below still frees ents */

            Object *o;
            if (oType == T_GAME)
              {
                o = theGame;
                memset((void*)o, 0, typeSize(T_GAME));
              }
            else
              {
                o = (Object*) malloc(typeSize(oType));
                if (!o)
                  throw EMEMORY;
                memset((void*)o, 0, typeSize(oType));
              }

            /* The placement-new switch, as LoadGroup's
               (src/Registry.cpp:948-990) -- including the T_COIN/T_STAFF
               behaviour as-is: spec risk 3 says v1 must not fix or be
               blamed for those. */
            switch (oType)
              {
                /* Core game objects */
                case T_GAME:     new(o) Game(this); break;
                case T_MAP:      new(o) Map(this); break;
                case T_MONSTER:  new(o) Monster(this); break;
                case T_PLAYER:   new(o) Player(this); break;
                case T_MODULE:   new(o) Module(this); break;
                /* Features */
                case T_PORTAL:   new(o) Portal(this); break;
                case T_DOOR:     new(o) Door(this); break;
                case T_TRAP:     new(o) Trap(this); break;
                case T_FEATURE:  new(o) Feature(this); break;

                /* Containers */
                case T_CHEST:
                case T_CONTAIN:  new(o) Container(this); break;

                /* Items */
                case T_COIN:     new(o) Coin(this); break;
                case T_FOOD:     new(o) Food(this); break;
                case T_STATUE:
                case T_FIGURE:
                case T_CORPSE:   new(o) Corpse(this); break;
                case T_MISSILE:  case T_BOW:
                case T_WEAPON:   new(o) Weapon(this); break;
                case T_ARMOUR:    case T_SHIELD:
                case T_GAUNTLETS:
                case T_BOOTS:
                                 new(o) Armour(this); break;

                default:
                  if (oType >= T_FIRSTITEM && oType <= T_LASTITEM)
                    new(o) Item(this);
                  else
                    Fatal("Wrong Type right after v1KnownRecordType?!");
              }

            /* v0 got these from the raw bytes; v1's envelope carries them. */
            o->Type = oType;
            o->myHandle = (hObj)handle;

            RegisterObject(o, true);
            loaded[loadedCount - 1].o = o;
            pos += recLen;
          }

        /* Pass 2: every handle is registered; now the field lists replay
           and their load fixups can resolve cross-references. */
        for (i = 0; i != (int32)loadedCount; i++)
          {
            Object *o = loaded[i].o;
            hCurrent = o->myHandle;
            v1PathReset();
            v1PushFrame(loaded[i].ents, loaded[i].count);
            loaded[i].ents = NULL;   /* the frame owns (and frees) it now */
            o->Serialize(*this, false);
            ASSERT(v1FrameDepth == 1);
            v1PopFrame();

            if (o->isCreature())
              ((Creature*)o)->ts.SanitizeLoadedTargets();
          }

        {
          uint32 sep;
          if (pos + 4 > len)
            throw ECORRUPT;
          memcpy(&sep, buf + pos, 4); pos += 4;
          if (sep != SIGNATURE_TWO)
            throw ECORRUPT;
        }

        if (pos != len)
          throw ECORRUPT;   /* trailing bytes: SIGNATURE_TWO ends the group */
      }
    catch (...)
      {
        for (uint32 li = 0; li != loadedCount; li++)
          free(loaded[li].ents);   /* NULL once pass 2's frame took it */
        free(loaded);
        free(buf);
        throw;
      }
    free(loaded);   /* every ents was consumed (and freed) by pass 2 */
    free(buf);

    /* Conversion is deferred: the modules the references point into are
       reloaded AFTER the save group in both load paths, so the queues and
       the parsed manifests survive this return and SaveV1_ResolveNames()
       consumes them there. */
    guard.committed = true;
    return 0;
  }

/* ------------------------------------------------------------------------ */
/*                        -schematest / -schemaload                         */
/* ------------------------------------------------------------------------ */

/* These live on Registry (statics) because ARCHIVE_CLASS makes Registry a
   friend of every archived class, and the test populates and compares
   protected members directly. */

static long v1TestMismatches;

static void v1Mismatch(int item, const char *field, long a, long b)
  {
    v1TestMismatches++;
    printf("MISMATCH item %d %s: a=%ld b=%ld\n", item, field, a, b);
  }

static void v1MismatchStr(int item, const char *field,
                          const char *a, const char *b)
  {
    if (!a) a = "";
    if (!b) b = "";
    if (!strcmp(a, b))
      return;
    v1TestMismatches++;
    printf("MISMATCH item %d %s: a=\"%s\" b=\"%s\"\n", item, field, a, b);
  }

#define V1CMP(n, fld) do { if ((long)(a->fld) != (long)(b->fld)) \
    v1Mismatch(n, #fld, (long)(a->fld), (long)(b->fld)); } while (0)

static bool v1FilesIdentical(const char *pa, const char *pb, long *outSize)
  {
    FILE *fa = fopen(pa, "rb"), *fb = fopen(pb, "rb");
    bool same = true;
    long size = 0;
    if (!fa || !fb)
      {
        if (fa) fclose(fa);
        if (fb) fclose(fb);
        return false;
      }
    for (;;)
      {
        int ca = fgetc(fa), cb = fgetc(fb);
        if (ca != cb)
          { same = false; break; }
        if (ca == EOF)
          break;
        size++;
      }
    fclose(fa); fclose(fb);
    *outSize = size;
    return same;
  }

bool Registry::V1RunSchemaTest(const char *outDir)
  {
    static const int16 types[4] = { T_RING, T_AMULET, T_POTION, T_SCROLL };
    Item *items[4];
    hObj h[4];
    int i, j;
    bool ok = true;

    v1TestMismatches = 0;
    v1CovFindings = 0;

    /* 1. The modules, the way game start loads them. */
    if (!theGame->LoadModules())
      {
        fprintf(stderr, "incursion -schematest: LoadModules failed\n");
        return false;
      }
    Module *mod = Game::Modules[0];
    if (!mod)
      {
        fprintf(stderr, "incursion -schematest: no module in slot 0\n");
        return false;
      }

    /* Local registries: keeps theGame and everything else in MainRegistry
       OUT of the test group -- their classes have no field lists until
       Tasks 2-6. Heap-allocated because sizeof(Registry) is over a
       megabyte of object table; deliberately leaked, the process exits
       right after this. */
    Registry *regA = new Registry();
    Registry *regB = new Registry();
    Registry *savedReg = theRegistry;

    /* Assignment, not copy-construction: String's implicit copy constructor
       would share the Buffer and double-free it; operator= deep-copies. */
    String pa, pb;
    pa = Format("%s/a.sav", outDir);
    pb = Format("%s/b.sav", outDir);
    fileHeader fh;

    try
      {
        theRegistry = regA;

        /* ---------------------------------------------------------- group 1 --
           items. Four Item instances via the LoadGroup allocation idiom --
           types in the T_FIRSTITEM..T_LASTITEM default branch, so the
           class is exactly Item. */
        for (i = 0; i != 4; i++)
          {
            size_t sz = typeSize((int8)types[i]);
            Item *it = (Item*) malloc(sz);
            if (!it)
              throw EMEMORY;
            memset((void*)it, 0, sz);
            new((Object*)it) Item(regA);
            it->Type = types[i];
            it->myHandle = regA->RegisterObject(it);
            items[i] = it;
            h[i] = it->myHandle;
          }

        /* 3. Every Thing/Item field, distinct and non-zero. hm stays 0:
           a non-zero hm without its Map in the group would turn the load
           fixup (m = oMap(hm)) into an invalid-handle error. */
        for (i = 0; i != 4; i++)
          {
            Item *it = items[i];
            it->Next = h[(i + 1) % 4];
            it->hm = 0;
            it->x = (int16)(11 + i);
            it->y = (int16)(22 + i);
            it->Image = (Glyph)(0x01020300u + (uint32)i);
            it->Timeout = (int16)(100 + i);
            it->StoredMovementTimeout = (int16)(200 + i);
            it->Flags = 0xA5000000u + (uint32)i;
            it->Named = (const char*) Format("Test item %d", i);

            StatiCollection *sc = &it->__Stati;
            sc->Initialize();
            sc->Allocated = 4;
            sc->S = (Status*) malloc(sizeof(Status) * 4);
            sc->Idx = (uint16*) malloc(sizeof(uint16) * LAST_STATI);
            if (!sc->S || !sc->Idx)
              throw EMEMORY;
            memset(sc->S, 0, sizeof(Status) * 4);
            memset(sc->Idx, NO_STATI_ENTRY, sizeof(uint16) * LAST_STATI);
            sc->Last = 2;
            sc->S[0].Nature = 10;
            sc->S[0].Val = (int16)(3 + i);
            sc->S[0].Mag = (int16)(-4 - i);
            sc->S[0].Duration = (int16)(50 + i);
            sc->S[0].Source = 2;
            sc->S[0].CLev = (unsigned)(5 + i) & 0x3F;
            sc->S[0].Dis = i & 1;
            sc->S[0].Once = 1;
            sc->S[0].eID = (int32) mod->EffectID((uint16)(3 + i));
            sc->S[0].h = 0;
            sc->S[1].Nature = (unsigned)(20 + i);
            sc->S[1].Val = (int16)(30 + i);
            sc->S[1].Mag = (int16)(40 + i);
            sc->S[1].Duration = (int16)(-60 - i);
            sc->S[1].Source = 3;
            sc->S[1].CLev = (unsigned)(7 + i) & 0x3F;
            sc->S[1].Dis = (i + 1) & 1;
            sc->S[1].Once = 0;
            sc->S[1].eID = (int32) mod->EffectID((uint16)(8 + i));
            sc->S[1].h = (int32) h[(i + 2) % 4];
            sc->Idx[sc->S[0].Nature] = 0;
            sc->Idx[sc->S[1].Nature] = 1;

            { hObj br = h[(i + 1) % 4]; it->backRefs.Add(br); }
            { hObj br = h[(i + 2) % 4]; it->backRefs.Add(br); }

            it->Known = (uint16)(0x0101 + i);
            it->Plus = (int8)(2 + i);
            it->Charges = (int8)(3 + i);
            it->DmgType = (int8)(4 + i);
            it->GenNum = (int16)(500 + i);
            it->Parent = h[(i + 3) % 4];
            it->homeID = mod->RegionID(1);
            it->Flavor = (int16)(6 + i);
            it->cHP = (int16)(70 + i);
            it->Age = (int16)(80 + i);
            it->swingCount = (uint8)(9 + i);
            it->Quantity = 1000u + (uint32)i;
            it->Inscrip = (const char*) Format("engraved %d", i);
            it->GenStats = (const char*) Format("genstats %d", i);
            it->iID = mod->ItemID((uint16)i);
            it->eID = mod->EffectID((uint16)(3 + i));
            it->IFlags = (uint16)(0x0300 + i);
          }

        /* 4. Save a.sav. The caller writes the complete fileHeader. */
        memset(&fh, 0, sizeof(fh));
        fh.Sig = SIGNATURE;
        strcpy(fh.Version, SaveSchemaID());
        strncpy(fh.Name, "schematest items", 71);
        fh.numGroups = 1;
        fh.Compression = SaveV1_Raw() ? 0 : 1;
        T1->OpenWrite(pa);
        T1->FWrite(&fh, sizeof(fh));
        regA->SaveGroupV1(*T1, 0);
        T1->Close();

        /* 5. Load it back into a second, fresh registry, and resolve. */
        theRegistry = regB;
        T1->OpenRead(pa);
        regB->LoadGroup(*T1, 0, false);
        T1->Close();
        SaveV1_ResolveNames();

        /* 6. Compare every field by direct accessor. */
        for (i = 0; i != 4; i++)
          {
            Item *a = items[i];
            Item *b = (Item*) regB->Get(h[i]);
            if (!b)
              {
                v1Mismatch(i, "object missing after load", (long)h[i], 0);
                continue;
              }
            V1CMP(i, Type);
            V1CMP(i, myHandle);
            V1CMP(i, Next);
            V1CMP(i, hm);
            if (b->m != NULL)
              v1Mismatch(i, "m (should rebuild to NULL)", 0,
                         (long)(intptr_t)b->m);
            V1CMP(i, x);
            V1CMP(i, y);
            V1CMP(i, Image);
            V1CMP(i, Timeout);
            V1CMP(i, StoredMovementTimeout);
            V1CMP(i, Flags);
            v1MismatchStr(i, "Named", a->Named.GetData(), b->Named.GetData());
            V1CMP(i, __Stati.Last);
            V1CMP(i, __Stati.Allocated);
            V1CMP(i, __Stati.szAdded);
            V1CMP(i, __Stati.Removed);
            V1CMP(i, __Stati.Nested);
            if (b->__Stati.Added != NULL)
              v1Mismatch(i, "__Stati.Added (should be NULL)", 0, 1);
            for (j = 0; j != a->__Stati.Last; j++)
              {
                Status *sa = &a->__Stati.S[j], *sb = &b->__Stati.S[j];
                if (sa->Nature != sb->Nature || sa->Val != sb->Val ||
                    sa->Mag != sb->Mag || sa->Duration != sb->Duration ||
                    sa->Source != sb->Source || sa->CLev != sb->CLev ||
                    sa->Dis != sb->Dis || sa->Once != sb->Once ||
                    sa->eID != sb->eID || sa->h != sb->h)
                  v1Mismatch(i, "__Stati.S[j]", j, j);
              }
            if (memcmp(a->__Stati.Idx, b->__Stati.Idx,
                       sizeof(uint16) * LAST_STATI))
              v1Mismatch(i, "__Stati.Idx", 0, 1);
            V1CMP(i, backRefs.Total());
            for (j = 0; j != a->backRefs.Total() &&
                        j != b->backRefs.Total(); j++)
              if (a->backRefs[j] != b->backRefs[j])
                v1Mismatch(i, "backRefs[j]",
                           (long)a->backRefs[j], (long)b->backRefs[j]);
            V1CMP(i, Known);
            V1CMP(i, Plus);
            V1CMP(i, Charges);
            V1CMP(i, DmgType);
            V1CMP(i, GenNum);
            V1CMP(i, Parent);
            V1CMP(i, homeID);
            V1CMP(i, Flavor);
            V1CMP(i, cHP);
            V1CMP(i, Age);
            V1CMP(i, swingCount);
            V1CMP(i, Quantity);
            v1MismatchStr(i, "Inscrip",
                          a->Inscrip.GetData(), b->Inscrip.GetData());
            v1MismatchStr(i, "GenStats",
                          a->GenStats.GetData(), b->GenStats.GetData());
            V1CMP(i, iID);
            V1CMP(i, eID);
            V1CMP(i, IFlags);
          }

        /* 7. Save b.sav from the second registry; byte-compare. */
        T1->OpenWrite(pb);
        T1->FWrite(&fh, sizeof(fh));
        regB->SaveGroupV1(*T1, 0);
        T1->Close();
      }
    catch (int error_number)
      {
        fprintf(stderr, "incursion -schematest: %s\n",
                Lookup(FileErrors, error_number));
        theRegistry = savedReg;
        return false;
      }
    theRegistry = savedReg;

    {
      long fsize = 0;
      bool grpOk = true;
      if (v1FilesIdentical((const char*)pa, (const char*)pb, &fsize))
        printf("a.sav and b.sav are byte-identical (%ld bytes)\n", fsize);
      else
        {
          printf("a.sav and b.sav DIFFER\n");
          grpOk = false;
        }
      if (v1TestMismatches)
        {
          printf("%ld field mismatches\n", v1TestMismatches);
          grpOk = false;
        }
      if (v1CovFindings)
        {
          printf("%ld coverage findings\n", v1CovFindings);
          grpOk = false;
        }
      printf("SCHEMATEST GROUP items %s\n", grpOk ? "PASS" : "FAIL");
      ok = ok && grpOk;
    }

    /* ------------------------------------------------------------ group 2 --
       creature. One Monster: the smallest concrete class whose chain reaches
       Creature, so the record exercises Thing's field list and Creature's.
       Monster's own members are not declared until Task 3; the pin table
       carries a pending row that covers them meanwhile. */
    v1TestMismatches = 0;
    v1CovFindings = 0;

    Registry *regC = new Registry();
    Registry *regD = new Registry();
    Monster *mon = NULL;
    hObj mh = 0;
    String pc, pd;
    pc = Format("%s/c.sav", outDir);
    pd = Format("%s/d.sav", outDir);

    try
      {
        theRegistry = regC;

        size_t sz = typeSize((int8)T_MONSTER);
        mon = (Monster*) malloc(sz);
        if (!mon)
          throw EMEMORY;
        memset((void*)mon, 0, sz);
        new((Object*)mon) Monster(regC);
        mon->Type = T_MONSTER;
        mon->myHandle = regC->RegisterObject(mon);
        mh = mon->myHandle;

        /* Thing's own fields, so the chain is exercised end to end. hm stays
           0 for the reason the items group gives. */
        mon->Next = 0;
        mon->hm = 0;
        mon->x = 51;
        mon->y = 52;
        mon->Image = (Glyph)0x0A0B0C0Du;
        mon->Timeout = 53;
        mon->StoredMovementTimeout = 54;
        mon->Flags = 0x5A5A0001u;
        mon->Named = (const char*) Format("Test monster");
        mon->__Stati.Initialize();

        /* Creature's own members, in declaration order, all distinct. */
        mon->mID = mod->MonsterID(1);
        mon->tmID = mod->TemplateID(1);
        mon->PartyID = 61;
        mon->cHP = 62;
        mon->mHP = 63;
        mon->Subdual = 64;
        mon->cFP = 65;
        mon->uMana = 1001;
        mon->mMana = 1002;
        mon->hMana = 1003;
        mon->ManaPulse = 1004;
        mon->concentUsed = 66;
        for (i = 0; i != ATTR_LAST; i++)
          mon->Attr[i] = (int16)(700 + i);
        mon->LastMoveDir = (Dir)5;
        mon->Facing = (Dir)3;
        mon->AoO = 67;
        mon->FFCount = 68;
        mon->HideVal = 69;
        mon->StateFlags = 0x0F0F;
        mon->AttrDeath = 70;
        mon->TremorRange = 71;
        mon->SightRange = 72;
        mon->LightRange = 73;
        mon->BlindRange = 74;
        mon->InfraRange = 75;
        mon->PercepRange = 76;
        mon->TelepRange = 77;
        mon->ScentRange = 78;
        mon->ShadowRange = 79;
        mon->NatureSight = 80;
        mon->TouchDef = 87;

        /* Three live targets, one per arm of Target::data. All three types
           are on SanitizeLoadedTargets's keep list (src/Target.cpp:1549),
           which runs on the v1 load path too (LoadGroupV1 above): a type off
           that list would have its data zeroed after load and the second
           save could not be byte-compared with the first.

           Slot 1 also carries an rID inside TargetWhy's union, which the
           field list moves as raw words -- see the ponytail note in
           TargetSystem::FieldsV1 (src/Target.cpp). */
        mon->ts.tCount = 3;
        mon->ts.shouldRetarget = true;
        mon->ts.t[0].type = TargetEnemy;
        mon->ts.t[0].priority = 81;
        mon->ts.t[0].vis = 1;
        mon->ts.t[0].why.type = TargetHitMe;
        mon->ts.t[0].why.turnOfBirth = 9001;
        mon->ts.t[0].data.Creature.c = mh;
        mon->ts.t[0].data.Creature.damageDoneToMe = 82;
        mon->ts.t[1].type = TargetArea;
        mon->ts.t[1].priority = 83;
        mon->ts.t[1].vis = 0;
        mon->ts.t[1].why.type = TargetSpelledMe;
        mon->ts.t[1].why.turnOfBirth = 9002;
        mon->ts.t[1].why.data.SpelledMe.spellID = mod->EffectID(5);
        mon->ts.t[1].data.Area.x = 84;
        mon->ts.t[1].data.Area.y = 85;
        mon->ts.t[2].type = TargetItem;
        mon->ts.t[2].priority = 86;
        mon->ts.t[2].vis = 1;
        mon->ts.t[2].why.type = TargetGreedy;
        mon->ts.t[2].why.turnOfBirth = 9003;
        mon->ts.t[2].data.Item.i = mh;

        memset(&fh, 0, sizeof(fh));
        fh.Sig = SIGNATURE;
        strcpy(fh.Version, SaveSchemaID());
        strncpy(fh.Name, "schematest creature", 71);
        fh.numGroups = 1;
        fh.Compression = SaveV1_Raw() ? 0 : 1;
        T1->OpenWrite(pc);
        T1->FWrite(&fh, sizeof(fh));
        regC->SaveGroupV1(*T1, 0);
        T1->Close();

        theRegistry = regD;
        T1->OpenRead(pc);
        regD->LoadGroup(*T1, 0, false);
        T1->Close();
        SaveV1_ResolveNames();

        {
          Monster *a = mon;
          Monster *b = (Monster*) regD->Get(mh);
          if (!b)
            v1Mismatch(0, "monster missing after load", (long)mh, 0);
          else
            {
              V1CMP(0, Type);
              V1CMP(0, myHandle);
              V1CMP(0, Next);
              V1CMP(0, hm);
              V1CMP(0, x);
              V1CMP(0, y);
              V1CMP(0, Image);
              V1CMP(0, Timeout);
              V1CMP(0, StoredMovementTimeout);
              V1CMP(0, Flags);
              v1MismatchStr(0, "Named",
                            a->Named.GetData(), b->Named.GetData());
              V1CMP(0, mID);
              V1CMP(0, tmID);
              V1CMP(0, PartyID);
              V1CMP(0, cHP);
              V1CMP(0, mHP);
              V1CMP(0, Subdual);
              V1CMP(0, cFP);
              V1CMP(0, uMana);
              V1CMP(0, mMana);
              V1CMP(0, hMana);
              V1CMP(0, ManaPulse);
              V1CMP(0, concentUsed);
              for (i = 0; i != ATTR_LAST; i++)
                if (a->Attr[i] != b->Attr[i])
                  v1Mismatch(0, "Attr[i]", (long)a->Attr[i], (long)b->Attr[i]);
              V1CMP(0, LastMoveDir);
              V1CMP(0, Facing);
              V1CMP(0, AoO);
              V1CMP(0, FFCount);
              V1CMP(0, HideVal);
              V1CMP(0, StateFlags);
              V1CMP(0, AttrDeath);
              V1CMP(0, TremorRange);
              V1CMP(0, SightRange);
              V1CMP(0, LightRange);
              V1CMP(0, BlindRange);
              V1CMP(0, InfraRange);
              V1CMP(0, PercepRange);
              V1CMP(0, TelepRange);
              V1CMP(0, ScentRange);
              V1CMP(0, ShadowRange);
              V1CMP(0, NatureSight);
              V1CMP(0, TouchDef);
              V1CMP(0, ts.tCount);
              V1CMP(0, ts.shouldRetarget);
              for (i = 0; i != NUM_TARGETS; i++)
                {
                  Target *ta = &a->ts.t[i], *tb = &b->ts.t[i];
                  if (ta->type != tb->type)
                    v1Mismatch(i, "ts.t[].type",
                               (long)ta->type, (long)tb->type);
                  if (ta->priority != tb->priority)
                    v1Mismatch(i, "ts.t[].priority",
                               (long)ta->priority, (long)tb->priority);
                  if (ta->vis != tb->vis)
                    v1Mismatch(i, "ts.t[].vis", (long)ta->vis, (long)tb->vis);
                  if (ta->why.type != tb->why.type)
                    v1Mismatch(i, "ts.t[].why.type",
                               (long)ta->why.type, (long)tb->why.type);
                  if (ta->why.turnOfBirth != tb->why.turnOfBirth)
                    v1Mismatch(i, "ts.t[].why.turnOfBirth",
                               (long)ta->why.turnOfBirth,
                               (long)tb->why.turnOfBirth);
                  if (memcmp(&ta->why.data, &tb->why.data,
                             sizeof(ta->why.data)))
                    v1Mismatch(i, "ts.t[].why.data", i, i);
                  if (memcmp(&ta->data, &tb->data, sizeof(ta->data)))
                    v1Mismatch(i, "ts.t[].data", i, i);
                }
            }
        }

        T1->OpenWrite(pd);
        T1->FWrite(&fh, sizeof(fh));
        regD->SaveGroupV1(*T1, 0);
        T1->Close();
      }
    catch (int error_number)
      {
        fprintf(stderr, "incursion -schematest: %s\n",
                Lookup(FileErrors, error_number));
        theRegistry = savedReg;
        return false;
      }
    theRegistry = savedReg;

    {
      long fsize = 0;
      bool grpOk = true;
      if (v1FilesIdentical((const char*)pc, (const char*)pd, &fsize))
        printf("c.sav and d.sav are byte-identical (%ld bytes)\n", fsize);
      else
        {
          printf("c.sav and d.sav DIFFER\n");
          grpOk = false;
        }
      if (v1TestMismatches)
        {
          printf("%ld field mismatches\n", v1TestMismatches);
          grpOk = false;
        }
      if (v1CovFindings)
        {
          printf("%ld coverage findings\n", v1CovFindings);
          grpOk = false;
        }
      printf("SCHEMATEST GROUP creature %s\n", grpOk ? "PASS" : "FAIL");
      ok = ok && grpOk;
    }

    /* ------------------------------------------------------------ group 3 --
       character. One Player -- the only concrete class whose chain reaches
       Character, so the record exercises Character's field list and
       Player's -- plus one Monster, whose own four members no other group
       gives a value to. Every rID-bearing member of the two classes is
       filled with a real resource, because those are the renumbering
       victims the whole schema exists for (spec, "Why"). */
    v1TestMismatches = 0;
    v1CovFindings = 0;

    Registry *regE = new Registry();
    Registry *regF = new Registry();
    Player *pl = NULL;
    Monster *mon2 = NULL;
    hObj ph = 0, m2h = 0;
    String pe, pf;
    pe = Format("%s/e.sav", outDir);
    pf = Format("%s/f.sav", outDir);

    try
      {
        theRegistry = regE;

        size_t psz = typeSize((int8)T_PLAYER);
        pl = (Player*) malloc(psz);
        if (!pl)
          throw EMEMORY;
        memset((void*)pl, 0, psz);
        new((Object*)pl) Player(regE);
        pl->Type = T_PLAYER;
        pl->myHandle = regE->RegisterObject(pl);
        ph = pl->myHandle;

        size_t msz = typeSize((int8)T_MONSTER);
        mon2 = (Monster*) malloc(msz);
        if (!mon2)
          throw EMEMORY;
        memset((void*)mon2, 0, msz);
        new((Object*)mon2) Monster(regE);
        mon2->Type = T_MONSTER;
        mon2->myHandle = regE->RegisterObject(mon2);
        m2h = mon2->myHandle;

        /* Thing/Creature slices, so the chain runs end to end. hm stays 0
           for the reason the items group gives. */
        pl->Named = (const char*) Format("Test player");
        pl->__Stati.Initialize();
        pl->x = 91; pl->y = 92;
        pl->mID = mod->MonsterID(2);
        pl->cHP = 93; pl->mHP = 94;
        mon2->Named = (const char*) Format("Test monster two");
        mon2->__Stati.Initialize();
        mon2->x = 95; mon2->y = 96;
        mon2->mID = mod->MonsterID(3);

        /* Monster's own members. */
        mon2->Inv = ph;
        mon2->BuffCount = 11;
        mon2->FoilCount = 12;
        for (i = 0; i != 6; i++)
          mon2->Recent[i] = (uint8)(200 + i);

        /* Character's own members, in declaration order. */
        for (i = 0; i != NUM_SLOTS; i++)
          pl->Inv[i] = (hObj)(i ? 0 : m2h);
        pl->defMelee = m2h; pl->defRanged = ph;
        pl->defAmmo = 0;    pl->defOffhand = m2h;
        pl->defReach = ph;  pl->defReachOff = m2h;
        pl->defShort = m2h; pl->defShortOff = ph;
        for (i = 0; i != 7; i++)
          pl->BAttr[i] = (int16)(10 + i);
        for (i = 0; i != ATTR_LAST; i++)
          pl->KAttr[i] = (int16)(300 + i);
        for (i = 0; i != ATTR_LAST; i++)
          pl->Attr[i] = (int16)(500 + i);   /* tools/check_array_growth.sh compares these */
        for (i = 0; i != SK_COUNT; i++)
          pl->SkillRanks[i] = (int8)(i % 20);
        for (i = 0; i != (FEATBITS_LAST/8)+1; i++)
          pl->Feats[i] = (uint16)(0x0101u * (uint16)(i + 1));
        for (i = 0; i != CA_LAST; i++)
          pl->Abilities[i] = (uint8)(i % 7);
        for (i = 0; i != 6; i++)
          { pl->SpentSP[i] = (uint16)(i + 1);
            pl->BonusSP[i] = (uint16)(i + 10);
            pl->TotalSP[i] = (uint16)(i + 20); }
        for (i = 0; i != 4; i++)
          { pl->TurnTypes[i] = (uint8)(i + 1);
            pl->TurnLevels[i] = (uint8)(i + 5); }
        for (i = 0; i != 12; i++)
          { pl->FavTypes[i] = (uint8)(i + 2);
            pl->FavLevels[i] = (uint8)(i + 3); }
        for (i = 0; i != STUDY_LAST; i++)
          pl->IntStudy[i] = (uint8)(i + 4);
        pl->FocusWCount = 101; pl->FocusSCount = 102; pl->ExoticCount = 103;
        pl->aStoryPluses = 104; pl->tStoryPluses = 105;
        pl->RageCount = 106; pl->xpTicks = 107;
        pl->Personality = 0xC0FFEE01u; pl->polyTicks = 108;
        pl->alignGE = -109; pl->alignLC = 110;
        pl->LastRest = 111; pl->fracFatigue = 112;
        pl->isFallenPaladin = true;
        pl->Level[0] = 3; pl->Level[1] = 2; pl->Level[2] = 4;
        for (i = 0; i != 3; i++)
          for (j = 0; j != MAX_CHAR_LEVEL; j++)
            { pl->hpRolls[i][j] = (int8)(i * 3 + j);
              pl->manaRolls[i][j] = (int8)(i * 5 + j); }
        for (i = 0; i != 16; i++)
          pl->SaveBonus[i] = (int8)(i - 8);
        for (i = 0; i != 7; i++)
          for (j = 0; j != 15; j++)
            pl->GainAttr[i][j] = (int16)(i * 15 + j);
        pl->NotifiedLevel = 9;
        for (i = 0; i != 6; i++)
          pl->ClassID[i] = mod->ClassID((uint16)(i + 1));
        pl->RaceID = mod->RaceID(2);
        pl->GodID = mod->GodID(1);
        pl->Mount = m2h;
        pl->XP = 123456; pl->XP_Drained = 789;
        for (i = 0; i != 10; i++)
          { pl->SpellsLearned[i] = (uint8)(i + 1);
            pl->SpellSlots[i] = (uint8)(i + 11);
            pl->BonusSlots[i] = (uint8)(i + 21);
            pl->RecentSpells[i] = (uint16)(i + 31); }
        for (i = 0; i != 5; i++)
          { pl->RecentSkills[i] = (uint16)(i + 41);
            pl->RecentItems[i] = (uint16)(i + 51); }
        for (i = 0; i != MAX_SPELLS + 1; i++)
          pl->Spells[i] = (uint32)((i & 0xFF) | ((i & 0xFF) << 16));
        for (i = 0; i != 10; i++)
          pl->Tattoos[i] = mod->EffectID((uint16)(20 + i));
        pl->resChance = 113;
        for (i = 0; i != MAX_GODS; i++)
          { pl->FavourLev[i] = (int16)(i + 1);
            pl->TempFavour[i] = (int32)(1000 + i);
            pl->Anger[i] = (int16)(i + 2);
            pl->FavPenalty[i] = (int16)(i + 3);
            pl->PrayerTimeout[i] = (int16)(i + 4);
            pl->AngerThisTurn[i] = (int16)(i + 5);
            pl->lastPulse[i] = (int32)(2000 + i);
            pl->godFlags[i] = (uint16)(i + 6);
            for (j = 0; j != MAX_SAC_CATS + 2; j++)
              pl->SacVals[i][j] = (int32)(i * 100 + j); }
        pl->desiredAlign = 0xBEEF;
        pl->Proficiencies = 0xDEADBEEFu;

        /* Player's own members, in declaration order. */
        pl->MapMemoryMask = 201;
        pl->GallerySlot = 202;
        pl->MapSP = 3;
        for (i = 0; i != MAX_DUNGEONS; i++)
          pl->MaxDepths[i] = (int16)(i + 1);
        for (i = 0; i != MAX_SPELLS; i++)
          pl->MMArray[i] = (uint32)(i * 3u);
        for (i = 0; i != MAX_MACROS; i++)
          pl->Macros[i] = mod->EffectID((uint16)(40 + i));
        for (i = 0; i != MAX_QKEYS; i++)
          { pl->QuickKeys[i].Value = (uint32)(i + 300);
            pl->QuickKeys[i].Type = (int16)(i % 4);
            pl->QuickKeys[i].hItem = (hObj)(i & 1 ? ph : m2h);
            pl->QuickKeys[i].MM = (uint32)(i * 7u); }
        for (i = 0; i != 8; i++)
          pl->MessageQueue[i] = (const char*) Format("message %d", (int)i);
        /* 63 entries and a terminator, not 64 entries: the load rules
           require a zero somewhere in AutoBuffs, because every walk of it
           stops only on one. */
        for (i = 0; i != 63; i++)
          pl->AutoBuffs[i] = (int16)(i + 1);
        pl->AutoBuffs[63] = 0;
        pl->cAutoBuff = 7;
        pl->GraveText = "Here lies a test player.";
        pl->HungerShown = 203;
        pl->Journal = "Day one: the schema test began.";
        pl->JournalInfo.bestMonster = "Balrog";
        pl->JournalInfo.bestMonsterVal = 204;
        pl->JournalInfo.bestItem = "Vorpal Blade";
        pl->JournalInfo.bestItemVal = 205;
        pl->JournalInfo.numMonSeen = 206;
        for (i = 0; i != MA_COUNT; i++)
          pl->JournalInfo.numMonOfType[i] = (int)(i + 1);
        /* Real YuseCommands indexes, plus the -1 "empty" sentinel in one
           slot: the load rules accept those two shapes and nothing else. */
        for (i = 0; i != 5; i++)
          pl->RecentVerbs[i] = (int16)(i == 2 ? -1 : i);
        for (i = 0; i != 11; i++)   /* LTI[11], inc/Creature.h */
          { pl->GameTimeInfo.LTI[i].turns = (uint32)(i + 1);
            pl->GameTimeInfo.LTI[i].actions = (uint32)(i + 2);
            pl->GameTimeInfo.LTI[i].keystrokes = (uint32)(i + 3);
            pl->GameTimeInfo.LTI[i].seconds = (time_t)(1700000000 + i);
            pl->GameTimeInfo.LTI[i].xp = (int32)(i + 4); }
        pl->GameTimeInfo.start_turn = 301;
        pl->GameTimeInfo.actions = 302;
        pl->GameTimeInfo.keystrokes = 303;
        pl->GameTimeInfo.start_second = (time_t)1700000999;
        pl->GameTimeInfo.start_xp = 304;
        pl->statiChanged = true;
        pl->formulaSeed = 401; pl->storeSeed = 402;
        for (i = 0; i != 12; i++)
          pl->SpellKeys[i] = (int16)(i + 71);
        for (i = 0; i != OPT_LAST; i++)
          pl->Options[i] = (int8)(i % 5);
        pl->shownFF = true;
        pl->VictoryFlag = false; pl->QuitFlag = true;
        pl->UpdateMap = true;    pl->DigMode = false;
        pl->WizardMode = true;   pl->ExploreMode = false;
        pl->rerolledPerks = true;
        pl->deathCount = 403; pl->rerollCount = 404;
        pl->statMethod = 405;

        memset(&fh, 0, sizeof(fh));
        fh.Sig = SIGNATURE;
        strcpy(fh.Version, SaveSchemaID());
        strncpy(fh.Name, "schematest character", 71);
        fh.numGroups = 1;
        fh.Compression = SaveV1_Raw() ? 0 : 1;
        T1->OpenWrite(pe);
        T1->FWrite(&fh, sizeof(fh));
        regE->SaveGroupV1(*T1, 0);
        T1->Close();

        theRegistry = regF;
        T1->OpenRead(pe);
        regF->LoadGroup(*T1, 0, false);
        T1->Close();
        SaveV1_ResolveNames();

        {
          Player *a = pl;
          Player *b = (Player*) regF->Get(ph);
          if (!b)
            v1Mismatch(0, "player missing after load", (long)ph, 0);
          else
            {
              /* Character's own members. */
              for (i = 0; i != NUM_SLOTS; i++)
                if (a->Inv[i] != b->Inv[i])
                  v1Mismatch(i, "Inv[i]", (long)a->Inv[i], (long)b->Inv[i]);
              V1CMP(0, defMelee);   V1CMP(0, defRanged);
              V1CMP(0, defAmmo);    V1CMP(0, defOffhand);
              V1CMP(0, defReach);   V1CMP(0, defReachOff);
              V1CMP(0, defShort);   V1CMP(0, defShortOff);
              for (i = 0; i != 7; i++)
                if (a->BAttr[i] != b->BAttr[i])
                  v1Mismatch(i, "BAttr[i]", (long)a->BAttr[i],
                             (long)b->BAttr[i]);
              for (i = 0; i != ATTR_LAST; i++)
                if (a->KAttr[i] != b->KAttr[i])
                  v1Mismatch(i, "KAttr[i]", (long)a->KAttr[i],
                             (long)b->KAttr[i]);
              if (memcmp(a->SkillRanks, b->SkillRanks, sizeof(a->SkillRanks)))
                v1Mismatch(0, "SkillRanks", 0, 1);
              if (memcmp(a->Feats, b->Feats, sizeof(a->Feats)))
                v1Mismatch(0, "Feats", 0, 1);
              if (memcmp(a->Abilities, b->Abilities, sizeof(a->Abilities)))
                v1Mismatch(0, "Abilities", 0, 1);
              if (memcmp(a->SpentSP, b->SpentSP, sizeof(a->SpentSP)) ||
                  memcmp(a->BonusSP, b->BonusSP, sizeof(a->BonusSP)) ||
                  memcmp(a->TotalSP, b->TotalSP, sizeof(a->TotalSP)))
                v1Mismatch(0, "SP arrays", 0, 1);
              if (memcmp(a->TurnTypes, b->TurnTypes, sizeof(a->TurnTypes)) ||
                  memcmp(a->TurnLevels, b->TurnLevels, sizeof(a->TurnLevels)) ||
                  memcmp(a->FavTypes, b->FavTypes, sizeof(a->FavTypes)) ||
                  memcmp(a->FavLevels, b->FavLevels, sizeof(a->FavLevels)) ||
                  memcmp(a->IntStudy, b->IntStudy, sizeof(a->IntStudy)))
                v1Mismatch(0, "turn/fav/study arrays", 0, 1);
              V1CMP(0, FocusWCount); V1CMP(0, FocusSCount);
              V1CMP(0, ExoticCount); V1CMP(0, aStoryPluses);
              V1CMP(0, tStoryPluses); V1CMP(0, RageCount);
              V1CMP(0, xpTicks);     V1CMP(0, Personality);
              V1CMP(0, polyTicks);   V1CMP(0, alignGE);
              V1CMP(0, alignLC);     V1CMP(0, LastRest);
              V1CMP(0, fracFatigue); V1CMP(0, isFallenPaladin);
              if (memcmp(a->Level, b->Level, sizeof(a->Level)) ||
                  memcmp(a->hpRolls, b->hpRolls, sizeof(a->hpRolls)) ||
                  memcmp(a->manaRolls, b->manaRolls, sizeof(a->manaRolls)) ||
                  memcmp(a->SaveBonus, b->SaveBonus, sizeof(a->SaveBonus)) ||
                  memcmp(a->GainAttr, b->GainAttr, sizeof(a->GainAttr)))
                v1Mismatch(0, "level/roll arrays", 0, 1);
              V1CMP(0, NotifiedLevel);
              for (i = 0; i != 6; i++)
                if (a->ClassID[i] != b->ClassID[i])
                  v1Mismatch(i, "ClassID[i]", (long)a->ClassID[i],
                             (long)b->ClassID[i]);
              V1CMP(0, RaceID); V1CMP(0, GodID); V1CMP(0, Mount);
              V1CMP(0, XP);     V1CMP(0, XP_Drained);
              if (memcmp(a->SpellsLearned, b->SpellsLearned,
                         sizeof(a->SpellsLearned)) ||
                  memcmp(a->SpellSlots, b->SpellSlots,
                         sizeof(a->SpellSlots)) ||
                  memcmp(a->BonusSlots, b->BonusSlots,
                         sizeof(a->BonusSlots)) ||
                  memcmp(a->RecentSpells, b->RecentSpells,
                         sizeof(a->RecentSpells)) ||
                  memcmp(a->RecentSkills, b->RecentSkills,
                         sizeof(a->RecentSkills)) ||
                  memcmp(a->RecentItems, b->RecentItems,
                         sizeof(a->RecentItems)) ||
                  memcmp(a->Spells, b->Spells, sizeof(a->Spells)))
                v1Mismatch(0, "spell/recent arrays", 0, 1);
              for (i = 0; i != 10; i++)
                if (a->Tattoos[i] != b->Tattoos[i])
                  v1Mismatch(i, "Tattoos[i]", (long)a->Tattoos[i],
                             (long)b->Tattoos[i]);
              V1CMP(0, resChance);
              if (memcmp(a->FavourLev, b->FavourLev, sizeof(a->FavourLev)) ||
                  memcmp(a->TempFavour, b->TempFavour,
                         sizeof(a->TempFavour)) ||
                  memcmp(a->Anger, b->Anger, sizeof(a->Anger)) ||
                  memcmp(a->SacVals, b->SacVals, sizeof(a->SacVals)) ||
                  memcmp(a->FavPenalty, b->FavPenalty,
                         sizeof(a->FavPenalty)) ||
                  memcmp(a->PrayerTimeout, b->PrayerTimeout,
                         sizeof(a->PrayerTimeout)) ||
                  memcmp(a->AngerThisTurn, b->AngerThisTurn,
                         sizeof(a->AngerThisTurn)) ||
                  memcmp(a->lastPulse, b->lastPulse, sizeof(a->lastPulse)) ||
                  memcmp(a->godFlags, b->godFlags, sizeof(a->godFlags)))
                v1Mismatch(0, "religion arrays", 0, 1);
              V1CMP(0, desiredAlign); V1CMP(0, Proficiencies);

              /* Player's own members. */
              V1CMP(0, MapMemoryMask); V1CMP(0, GallerySlot); V1CMP(0, MapSP);
              if (memcmp(a->MaxDepths, b->MaxDepths, sizeof(a->MaxDepths)) ||
                  memcmp(a->MMArray, b->MMArray, sizeof(a->MMArray)))
                v1Mismatch(0, "MaxDepths/MMArray", 0, 1);
              for (i = 0; i != MAX_MACROS; i++)
                if (a->Macros[i] != b->Macros[i])
                  v1Mismatch(i, "Macros[i]", (long)a->Macros[i],
                             (long)b->Macros[i]);
              for (i = 0; i != MAX_QKEYS; i++)
                if (a->QuickKeys[i].Value != b->QuickKeys[i].Value ||
                    a->QuickKeys[i].Type  != b->QuickKeys[i].Type  ||
                    a->QuickKeys[i].hItem != b->QuickKeys[i].hItem ||
                    a->QuickKeys[i].MM    != b->QuickKeys[i].MM)
                  v1Mismatch(i, "QuickKeys[i]", (long)a->QuickKeys[i].Value,
                             (long)b->QuickKeys[i].Value);
              for (i = 0; i != 8; i++)
                v1MismatchStr(i, "MessageQueue[i]",
                              a->MessageQueue[i].GetData(),
                              b->MessageQueue[i].GetData());
              if (memcmp(a->AutoBuffs, b->AutoBuffs, sizeof(a->AutoBuffs)))
                v1Mismatch(0, "AutoBuffs", 0, 1);
              V1CMP(0, cAutoBuff);
              v1MismatchStr(0, "GraveText", a->GraveText.GetData(),
                            b->GraveText.GetData());
              V1CMP(0, HungerShown);
              v1MismatchStr(0, "Journal", a->Journal.GetData(),
                            b->Journal.GetData());
              v1MismatchStr(0, "JournalInfo.bestMonster",
                            a->JournalInfo.bestMonster.GetData(),
                            b->JournalInfo.bestMonster.GetData());
              v1MismatchStr(0, "JournalInfo.bestItem",
                            a->JournalInfo.bestItem.GetData(),
                            b->JournalInfo.bestItem.GetData());
              V1CMP(0, JournalInfo.bestMonsterVal);
              V1CMP(0, JournalInfo.bestItemVal);
              V1CMP(0, JournalInfo.numMonSeen);
              if (memcmp(a->JournalInfo.numMonOfType,
                         b->JournalInfo.numMonOfType,
                         sizeof(a->JournalInfo.numMonOfType)))
                v1Mismatch(0, "JournalInfo.numMonOfType", 0, 1);
              if (memcmp(a->RecentVerbs, b->RecentVerbs,
                         sizeof(a->RecentVerbs)))
                v1Mismatch(0, "RecentVerbs", 0, 1);
              if (memcmp(a->GameTimeInfo.LTI, b->GameTimeInfo.LTI,
                         sizeof(a->GameTimeInfo.LTI)))
                v1Mismatch(0, "GameTimeInfo.LTI", 0, 1);
              V1CMP(0, GameTimeInfo.start_turn);
              V1CMP(0, GameTimeInfo.actions);
              V1CMP(0, GameTimeInfo.keystrokes);
              V1CMP(0, GameTimeInfo.start_second);
              V1CMP(0, GameTimeInfo.start_xp);
              V1CMP(0, statiChanged);
              V1CMP(0, formulaSeed); V1CMP(0, storeSeed);
              if (memcmp(a->SpellKeys, b->SpellKeys, sizeof(a->SpellKeys)) ||
                  memcmp(a->Options, b->Options, sizeof(a->Options)))
                v1Mismatch(0, "SpellKeys/Options", 0, 1);
              if (b->MyTerm != T1)
                v1Mismatch(0, "MyTerm (should rebuild to T1)", 0, 1);
              V1CMP(0, shownFF);    V1CMP(0, VictoryFlag);
              V1CMP(0, QuitFlag);   V1CMP(0, UpdateMap);
              V1CMP(0, DigMode);    V1CMP(0, WizardMode);
              V1CMP(0, ExploreMode); V1CMP(0, rerolledPerks);
              V1CMP(0, deathCount); V1CMP(0, rerollCount);
              V1CMP(0, statMethod);
            }

          Monster *ma = mon2;
          Monster *mb = (Monster*) regF->Get(m2h);
          if (!mb)
            v1Mismatch(0, "monster two missing after load", (long)m2h, 0);
          else
            {
              Monster *a = ma, *b = mb;
              V1CMP(0, Inv);
              V1CMP(0, BuffCount);
              V1CMP(0, FoilCount);
              if (memcmp(a->Recent, b->Recent, sizeof(a->Recent)))
                v1Mismatch(0, "Recent", 0, 1);
            }
        }

        T1->OpenWrite(pf);
        T1->FWrite(&fh, sizeof(fh));
        regF->SaveGroupV1(*T1, 0);
        T1->Close();
      }
    catch (int error_number)
      {
        fprintf(stderr, "incursion -schematest: %s\n",
                Lookup(FileErrors, error_number));
        theRegistry = savedReg;
        return false;
      }
    theRegistry = savedReg;

    {
      long fsize = 0;
      bool grpOk = true;
      if (v1FilesIdentical((const char*)pe, (const char*)pf, &fsize))
        printf("e.sav and f.sav are byte-identical (%ld bytes)\n", fsize);
      else
        {
          printf("e.sav and f.sav DIFFER\n");
          grpOk = false;
        }
      if (v1TestMismatches)
        {
          printf("%ld field mismatches\n", v1TestMismatches);
          grpOk = false;
        }
      if (v1CovFindings)
        {
          printf("%ld coverage findings\n", v1CovFindings);
          grpOk = false;
        }
      printf("SCHEMATEST GROUP character %s\n", grpOk ? "PASS" : "FAIL");
      ok = ok && grpOk;
    }

    /* ------------------------------------------------------------ group 4 --
       feature. One of each of Feature, Door, Trap and Portal -- the four
       concrete classes in the chain Object -> Thing -> Feature ->
       {Door, Trap, Portal} -- built through the LoadGroup allocation idiom,
       each with its own field list's members set to distinct, non-zero
       values and fID/tID pointing at real module resources. */
    v1TestMismatches = 0;
    v1CovFindings = 0;

    Registry *regG = new Registry();
    Registry *regH = new Registry();
    Feature *feat = NULL;
    Door *door = NULL;
    Trap *trap = NULL;
    Portal *portal = NULL;
    hObj hFeat = 0, hDoor = 0, hTrap = 0, hPortal = 0;
    String pgSav, phSav;
    pgSav = Format("%s/g.sav", outDir);
    phSav = Format("%s/h.sav", outDir);

    try
      {
        theRegistry = regG;

        size_t featSz = typeSize((int8)T_FEATURE);
        feat = (Feature*) malloc(featSz);
        if (!feat)
          throw EMEMORY;
        memset((void*)feat, 0, featSz);
        new((Object*)feat) Feature(regG);
        feat->Type = T_FEATURE;
        feat->myHandle = regG->RegisterObject(feat);
        hFeat = feat->myHandle;

        size_t doorSz = typeSize((int8)T_DOOR);
        door = (Door*) malloc(doorSz);
        if (!door)
          throw EMEMORY;
        memset((void*)door, 0, doorSz);
        new((Object*)door) Door(regG);
        door->Type = T_DOOR;
        door->myHandle = regG->RegisterObject(door);
        hDoor = door->myHandle;

        size_t trapSz = typeSize((int8)T_TRAP);
        trap = (Trap*) malloc(trapSz);
        if (!trap)
          throw EMEMORY;
        memset((void*)trap, 0, trapSz);
        new((Object*)trap) Trap(regG);
        trap->Type = T_TRAP;
        trap->myHandle = regG->RegisterObject(trap);
        hTrap = trap->myHandle;

        size_t portalSz = typeSize((int8)T_PORTAL);
        portal = (Portal*) malloc(portalSz);
        if (!portal)
          throw EMEMORY;
        memset((void*)portal, 0, portalSz);
        new((Object*)portal) Portal(regG);
        portal->Type = T_PORTAL;
        portal->myHandle = regG->RegisterObject(portal);
        hPortal = portal->myHandle;

        /* Feature's own members, distinct per object. */
        feat->cHP = 301; feat->mHP = 302;
        feat->fID = mod->FeatureID(1);
        feat->MoveMod = 3;

        door->cHP = 311; door->mHP = 312;
        door->fID = mod->FeatureID(2);
        door->MoveMod = -4;
        door->DoorFlags = 0x15;
        door->SecretSavedGlyph = (Glyph)0x0B0C0D0Eu;

        trap->cHP = 321; trap->mHP = 322;
        trap->fID = mod->FeatureID(3);
        trap->MoveMod = 5;
        trap->TrapFlags = 0x2A;
        trap->tID = mod->EffectID(12);

        portal->cHP = 331; portal->mHP = 332;
        portal->fID = mod->FeatureID(4);
        portal->MoveMod = -6;

        memset(&fh, 0, sizeof(fh));
        fh.Sig = SIGNATURE;
        strcpy(fh.Version, SaveSchemaID());
        strncpy(fh.Name, "schematest feature", 71);
        fh.numGroups = 1;
        fh.Compression = SaveV1_Raw() ? 0 : 1;
        T1->OpenWrite(pgSav);
        T1->FWrite(&fh, sizeof(fh));
        regG->SaveGroupV1(*T1, 0);
        T1->Close();

        theRegistry = regH;
        T1->OpenRead(pgSav);
        regH->LoadGroup(*T1, 0, false);
        T1->Close();
        SaveV1_ResolveNames();

        {
          Feature *a = feat;
          Feature *b = (Feature*) regH->Get(hFeat);
          if (!b)
            v1Mismatch(0, "feature missing after load", (long)hFeat, 0);
          else
            {
              V1CMP(0, Type);
              V1CMP(0, myHandle);
              V1CMP(0, cHP);
              V1CMP(0, mHP);
              V1CMP(0, fID);
              V1CMP(0, MoveMod);
            }
        }
        {
          Door *a = door;
          Door *b = (Door*) regH->Get(hDoor);
          if (!b)
            v1Mismatch(0, "door missing after load", (long)hDoor, 0);
          else
            {
              V1CMP(0, Type);
              V1CMP(0, myHandle);
              V1CMP(0, cHP);
              V1CMP(0, mHP);
              V1CMP(0, fID);
              V1CMP(0, MoveMod);
              V1CMP(0, DoorFlags);
              V1CMP(0, SecretSavedGlyph);
            }
        }
        {
          Trap *a = trap;
          Trap *b = (Trap*) regH->Get(hTrap);
          if (!b)
            v1Mismatch(0, "trap missing after load", (long)hTrap, 0);
          else
            {
              V1CMP(0, Type);
              V1CMP(0, myHandle);
              V1CMP(0, cHP);
              V1CMP(0, mHP);
              V1CMP(0, fID);
              V1CMP(0, MoveMod);
              V1CMP(0, TrapFlags);
              V1CMP(0, tID);
            }
        }
        {
          Portal *a = portal;
          Portal *b = (Portal*) regH->Get(hPortal);
          if (!b)
            v1Mismatch(0, "portal missing after load", (long)hPortal, 0);
          else
            {
              V1CMP(0, Type);
              V1CMP(0, myHandle);
              V1CMP(0, cHP);
              V1CMP(0, mHP);
              V1CMP(0, fID);
              V1CMP(0, MoveMod);
            }
        }

        T1->OpenWrite(phSav);
        T1->FWrite(&fh, sizeof(fh));
        regH->SaveGroupV1(*T1, 0);
        T1->Close();
      }
    catch (int error_number)
      {
        fprintf(stderr, "incursion -schematest: %s\n",
                Lookup(FileErrors, error_number));
        theRegistry = savedReg;
        return false;
      }
    theRegistry = savedReg;

    {
      long fsize = 0;
      bool grpOk = true;
      if (v1FilesIdentical((const char*)pgSav, (const char*)phSav, &fsize))
        printf("g.sav and h.sav are byte-identical (%ld bytes)\n", fsize);
      else
        {
          printf("g.sav and h.sav DIFFER\n");
          grpOk = false;
        }
      if (v1TestMismatches)
        {
          printf("%ld field mismatches\n", v1TestMismatches);
          grpOk = false;
        }
      if (v1CovFindings)
        {
          printf("%ld coverage findings\n", v1CovFindings);
          grpOk = false;
        }
      printf("SCHEMATEST GROUP feature %s\n", grpOk ? "PASS" : "FAIL");
      ok = ok && grpOk;
    }

    /* ------------------------------------------------------------ group 5 --
       items2. One each of Food, Corpse, Container, Weapon, Coin and Armour
       -- the six concrete classes below Item whose own field lists this
       task declares, built through the LoadGroup allocation idiom. QItem
       itself is never the most-derived class of any constructed object: no
       T_* type placement-news a bare QItem (T_SCROLL, the brief's
       contingency, maps to plain Item -- already exercised in group 1), so
       QItem's own members (Qualities, KnownQualities) are exercised through
       Food, Container, Weapon and Armour, all of which extend it directly.
       Coin extends Item, not QItem, and declares no own members. Corpse::mID
       is a real module Monster rID.

       Plus one Container built as T_CONTAIN and one Weapon built as T_BOW --
       ALIASES of the T_CHEST/T_WEAPON types above that the placement-new
       switch maps to the SAME classes (src/Registry.cpp:941-983,
       src/SaveV1.cpp's LoadGroupV1). Real modules use these aliases: the
       shipping module declares backpacks/scroll cases/quivers T_CONTAIN
       (lib/mundane.irh) and bows/arrows T_BOW (lib/weapons.irh). Before the
       v1PinClassForType fix, a real T_CONTAIN/T_BOW object's ObjectSize()
       still matched the Container/Weapon row's pinned size, but the row
       selector keyed on the single (size, T_CHEST)/(size, T_WEAPON) pair
       those rows carried, so the alias missed the exact match and fell
       through to whichever 232-byte row was first in the table -- QItem's
       -- and that row's own pinned pad (227, 5) collided with the real
       object's FIELD_H(112, Contents) or FIELD_I16(128, Bane) coverage,
       firing a false fatal "pinned pad is covered by a field". These two
       objects reproduce that: RED on the pre-fix selector, GREEN after. */
    v1TestMismatches = 0;
    v1CovFindings = 0;

    Registry *regI = new Registry();
    Registry *regJ = new Registry();
    Food *food = NULL;
    Corpse *corpse = NULL;
    Container *contain = NULL;
    Container *contain2 = NULL;
    Weapon *weapon = NULL;
    Weapon *weapon2 = NULL;
    Coin *coin = NULL;
    Armour *armour = NULL;
    hObj hFood = 0, hCorpse = 0, hContain = 0, hContain2 = 0, hWeapon = 0,
         hWeapon2 = 0, hCoin = 0, hArmour = 0;
    String piSav, pjSav;
    piSav = Format("%s/i.sav", outDir);
    pjSav = Format("%s/j.sav", outDir);

    try
      {
        theRegistry = regI;

        size_t foodSz = typeSize((int8)T_FOOD);
        food = (Food*) malloc(foodSz);
        if (!food)
          throw EMEMORY;
        memset((void*)food, 0, foodSz);
        new((Object*)food) Food(regI);
        food->Type = T_FOOD;
        food->myHandle = regI->RegisterObject(food);
        hFood = food->myHandle;

        size_t corpseSz = typeSize((int8)T_CORPSE);
        corpse = (Corpse*) malloc(corpseSz);
        if (!corpse)
          throw EMEMORY;
        memset((void*)corpse, 0, corpseSz);
        new((Object*)corpse) Corpse(regI);
        corpse->Type = T_CORPSE;
        corpse->myHandle = regI->RegisterObject(corpse);
        hCorpse = corpse->myHandle;

        size_t containSz = typeSize((int8)T_CHEST);
        contain = (Container*) malloc(containSz);
        if (!contain)
          throw EMEMORY;
        memset((void*)contain, 0, containSz);
        new((Object*)contain) Container(regI);
        contain->Type = T_CHEST;
        contain->myHandle = regI->RegisterObject(contain);
        hContain = contain->myHandle;

        size_t weaponSz = typeSize((int8)T_WEAPON);
        weapon = (Weapon*) malloc(weaponSz);
        if (!weapon)
          throw EMEMORY;
        memset((void*)weapon, 0, weaponSz);
        new((Object*)weapon) Weapon(regI);
        weapon->Type = T_WEAPON;
        weapon->myHandle = regI->RegisterObject(weapon);
        hWeapon = weapon->myHandle;

        /* T_CONTAIN alias of Container -- see the group comment above. */
        size_t contain2Sz = typeSize((int8)T_CONTAIN);
        contain2 = (Container*) malloc(contain2Sz);
        if (!contain2)
          throw EMEMORY;
        memset((void*)contain2, 0, contain2Sz);
        new((Object*)contain2) Container(regI);
        contain2->Type = T_CONTAIN;
        contain2->myHandle = regI->RegisterObject(contain2);
        hContain2 = contain2->myHandle;

        /* T_BOW alias of Weapon -- see the group comment above. */
        size_t weapon2Sz = typeSize((int8)T_BOW);
        weapon2 = (Weapon*) malloc(weapon2Sz);
        if (!weapon2)
          throw EMEMORY;
        memset((void*)weapon2, 0, weapon2Sz);
        new((Object*)weapon2) Weapon(regI);
        weapon2->Type = T_BOW;
        weapon2->myHandle = regI->RegisterObject(weapon2);
        hWeapon2 = weapon2->myHandle;

        size_t coinSz = typeSize((int8)T_COIN);
        coin = (Coin*) malloc(coinSz);
        if (!coin)
          throw EMEMORY;
        memset((void*)coin, 0, coinSz);
        new((Object*)coin) Coin(regI);
        coin->Type = T_COIN;
        coin->myHandle = regI->RegisterObject(coin);
        hCoin = coin->myHandle;

        size_t armourSz = typeSize((int8)T_ARMOUR);
        armour = (Armour*) malloc(armourSz);
        if (!armour)
          throw EMEMORY;
        memset((void*)armour, 0, armourSz);
        new((Object*)armour) Armour(regI);
        armour->Type = T_ARMOUR;
        armour->myHandle = regI->RegisterObject(armour);
        hArmour = armour->myHandle;

        /* QItem's own members, distinct per object, on every QItem
           descendant. Coin has none: it extends Item, not QItem. */
        for (i = 0; i != 8; i++)
          {
            food->Qualities[i]     = (int8)(1 + i);
            corpse->Qualities[i]   = (int8)(11 + i);
            contain->Qualities[i]  = (int8)(21 + i);
            weapon->Qualities[i]   = (int8)(31 + i);
            armour->Qualities[i]   = (int8)(41 + i);
            contain2->Qualities[i] = (int8)(51 + i);
            weapon2->Qualities[i]  = (int8)(61 + i);
          }
        food->KnownQualities     = 0xA5;
        corpse->KnownQualities   = 0xB6;
        contain->KnownQualities  = 0xC7;
        weapon->KnownQualities   = 0xD8;
        armour->KnownQualities   = 0xE9;
        contain2->KnownQualities = 0xFA;
        weapon2->KnownQualities  = 0x6C;

        /* Food's own member. Corpse inherits it and gets its own value. */
        food->Eaten = 501;
        corpse->Eaten = 502;

        /* Corpse's own members: mID is a real module Monster rID. */
        corpse->mID = mod->MonsterID(1);
        corpse->TurnCreated = 60606u;
        corpse->LastDiseaseDCCheck = -7;

        /* Container's own member: a handle to another object in this
           group, so FIELD_H moves a real, resolvable value. */
        contain->Contents = hFood;
        contain2->Contents = hCorpse;

        /* Weapon's own member. */
        weapon->Bane = -333;
        weapon2->Bane = -444;

        memset(&fh, 0, sizeof(fh));
        fh.Sig = SIGNATURE;
        strcpy(fh.Version, SaveSchemaID());
        strncpy(fh.Name, "schematest items2", 71);
        fh.numGroups = 1;
        fh.Compression = SaveV1_Raw() ? 0 : 1;
        T1->OpenWrite(piSav);
        T1->FWrite(&fh, sizeof(fh));
        regI->SaveGroupV1(*T1, 0);
        T1->Close();

        theRegistry = regJ;
        T1->OpenRead(piSav);
        regJ->LoadGroup(*T1, 0, false);
        T1->Close();
        SaveV1_ResolveNames();

        {
          Food *a = food;
          Food *b = (Food*) regJ->Get(hFood);
          if (!b)
            v1Mismatch(0, "food missing after load", (long)hFood, 0);
          else
            {
              V1CMP(0, Type);
              V1CMP(0, myHandle);
              if (memcmp(a->Qualities, b->Qualities, sizeof(a->Qualities)))
                v1Mismatch(0, "Food.Qualities", 0, 1);
              V1CMP(0, KnownQualities);
              V1CMP(0, Eaten);
            }
        }
        {
          Corpse *a = corpse;
          Corpse *b = (Corpse*) regJ->Get(hCorpse);
          if (!b)
            v1Mismatch(0, "corpse missing after load", (long)hCorpse, 0);
          else
            {
              V1CMP(0, Type);
              V1CMP(0, myHandle);
              if (memcmp(a->Qualities, b->Qualities, sizeof(a->Qualities)))
                v1Mismatch(0, "Corpse.Qualities", 0, 1);
              V1CMP(0, KnownQualities);
              V1CMP(0, Eaten);
              V1CMP(0, mID);
              V1CMP(0, TurnCreated);
              V1CMP(0, LastDiseaseDCCheck);
            }
        }
        {
          Container *a = contain;
          Container *b = (Container*) regJ->Get(hContain);
          if (!b)
            v1Mismatch(0, "container missing after load", (long)hContain, 0);
          else
            {
              V1CMP(0, Type);
              V1CMP(0, myHandle);
              if (memcmp(a->Qualities, b->Qualities, sizeof(a->Qualities)))
                v1Mismatch(0, "Container.Qualities", 0, 1);
              V1CMP(0, KnownQualities);
              V1CMP(0, Contents);
            }
        }
        {
          Weapon *a = weapon;
          Weapon *b = (Weapon*) regJ->Get(hWeapon);
          if (!b)
            v1Mismatch(0, "weapon missing after load", (long)hWeapon, 0);
          else
            {
              V1CMP(0, Type);
              V1CMP(0, myHandle);
              if (memcmp(a->Qualities, b->Qualities, sizeof(a->Qualities)))
                v1Mismatch(0, "Weapon.Qualities", 0, 1);
              V1CMP(0, KnownQualities);
              V1CMP(0, Bane);
            }
        }
        {
          Container *a = contain2;
          Container *b = (Container*) regJ->Get(hContain2);
          if (!b)
            v1Mismatch(0, "T_CONTAIN container missing after load",
                       (long)hContain2, 0);
          else
            {
              V1CMP(0, Type);
              V1CMP(0, myHandle);
              if (memcmp(a->Qualities, b->Qualities, sizeof(a->Qualities)))
                v1Mismatch(0, "Container(T_CONTAIN).Qualities", 0, 1);
              V1CMP(0, KnownQualities);
              V1CMP(0, Contents);
            }
        }
        {
          Weapon *a = weapon2;
          Weapon *b = (Weapon*) regJ->Get(hWeapon2);
          if (!b)
            v1Mismatch(0, "T_BOW weapon missing after load",
                       (long)hWeapon2, 0);
          else
            {
              V1CMP(0, Type);
              V1CMP(0, myHandle);
              if (memcmp(a->Qualities, b->Qualities, sizeof(a->Qualities)))
                v1Mismatch(0, "Weapon(T_BOW).Qualities", 0, 1);
              V1CMP(0, KnownQualities);
              V1CMP(0, Bane);
            }
        }
        {
          Coin *a = coin;
          Coin *b = (Coin*) regJ->Get(hCoin);
          if (!b)
            v1Mismatch(0, "coin missing after load", (long)hCoin, 0);
          else
            {
              V1CMP(0, Type);
              V1CMP(0, myHandle);
            }
        }
        {
          Armour *a = armour;
          Armour *b = (Armour*) regJ->Get(hArmour);
          if (!b)
            v1Mismatch(0, "armour missing after load", (long)hArmour, 0);
          else
            {
              V1CMP(0, Type);
              V1CMP(0, myHandle);
              if (memcmp(a->Qualities, b->Qualities, sizeof(a->Qualities)))
                v1Mismatch(0, "Armour.Qualities", 0, 1);
              V1CMP(0, KnownQualities);
            }
        }

        T1->OpenWrite(pjSav);
        T1->FWrite(&fh, sizeof(fh));
        regJ->SaveGroupV1(*T1, 0);
        T1->Close();
      }
    catch (int error_number)
      {
        fprintf(stderr, "incursion -schematest: %s\n",
                Lookup(FileErrors, error_number));
        theRegistry = savedReg;
        return false;
      }
    theRegistry = savedReg;

    {
      long fsize = 0;
      bool grpOk = true;
      if (v1FilesIdentical((const char*)piSav, (const char*)pjSav, &fsize))
        printf("i.sav and j.sav are byte-identical (%ld bytes)\n", fsize);
      else
        {
          printf("i.sav and j.sav DIFFER\n");
          grpOk = false;
        }
      if (v1TestMismatches)
        {
          printf("%ld field mismatches\n", v1TestMismatches);
          grpOk = false;
        }
      if (v1CovFindings)
        {
          printf("%ld coverage findings\n", v1CovFindings);
          grpOk = false;
        }
      printf("SCHEMATEST GROUP items2 %s\n", grpOk ? "PASS" : "FAIL");
      ok = ok && grpOk;
    }

    /* group 6 (inc-cjos0 9f-pre P4): game.sav holds the Game record and one Map
       with the arrays whose limits may grow (MAX_MODULES, MAX_DUNGEONS,
       MAX_OVERLAY_GLYPHS), each with nonzero values.
       tools/check_array_growth.sh compares them. WRITE ONLY: a load would
       overwrite theGame. */
    {
      bool grpOk = true;
      v1CovFindings = 0;
      Registry *regK = new Registry();
      String pk;
      pk = Format("%s/game.sav", outDir);
      Map *gmap = NULL;
      Game &gm = *theGame;
      char   *segSave = gm.MDataSeg[0];
      uint32  segSizeSave = gm.MDataSegSize[0];
      rID     dIDSave[3];
      int16   dSizeSave[3];
      hObj   *dLevSave[3];
      for (i = 0; i != 3; i++)
        { dIDSave[i] = gm.DungeonID[i]; dSizeSave[i] = gm.DungeonSize[i]; dLevSave[i] = gm.DungeonLevels[i]; }

      try
        {
          theRegistry = regK;
          regK->RegisterObject(theGame, true);

          size_t np = (size_t)gm.NumPlayers();
          size_t seg0 = (size_t)mod->szDataSeg;
          size_t seg1 = seg0 + sizeof(MonMem) * (size_t)mod->szMon * np;
          size_t segTotal = seg1 + sizeof(ItemMem) * (size_t)mod->szItm * np +
                            sizeof(EffMem) * (size_t)mod->szEff * np +
                            sizeof(RegMem) * (size_t)mod->szReg * np;
          gm.MDataSegSize[0] = (uint32)segTotal;
          gm.MDataSeg[0] = (char*) malloc(segTotal);
          if (!gm.MDataSeg[0])
            throw EMEMORY;
          memset(gm.MDataSeg[0], 0, segTotal);
          for (j = 0; j != 3 && (uint32)j < (uint32)mod->szMon; j++)
            {
              MonMem *mm = (MonMem*)(gm.MDataSeg[0] + seg0 + sizeof(MonMem) * (size_t)j * np);
              mm->Battles = (unsigned)(3 + j);
              mm->Kills = (unsigned)(5 + j);
              mm->Seen = 1;
            }
          for (j = 0; j != 3 && (uint32)j < (uint32)mod->szItm; j++)
            {
              ItemMem *im = (ItemMem*)(gm.MDataSeg[0] + seg1 + sizeof(ItemMem) * (size_t)j * np);
              im->Known = 1;
              im->ProfLevel = (unsigned)(1 + j);
            }

          for (i = 0; i != 3; i++)
            {
              gm.DungeonID[i] = mod->DungeonID((uint16)i);
              gm.DungeonSize[i] = (int16)(4 + i);
              gm.DungeonLevels[i] = (hObj*) malloc(sizeof(hObj) * (size_t)(gm.DungeonSize[i] + 1));
              if (!gm.DungeonLevels[i])
                throw EMEMORY;
              for (j = 0; j <= gm.DungeonSize[i]; j++)
                gm.DungeonLevels[i][j] = (hObj)(1000 + 10 * i + j);
            }

          size_t mapSz = typeSize((int8)T_MAP);
          gmap = (Map*) malloc(mapSz);
          if (!gmap)
            throw EMEMORY;
          memset((void*)gmap, 0, mapSz);
          new((Object*)gmap) Map(regK);
          gmap->Type = T_MAP;
          gmap->myHandle = regK->RegisterObject(gmap);
          gmap->ov.Activate();
          for (i = 0; i != MAX_OVERLAY_GLYPHS; i++)
            gmap->ov.AddGlyph((int16)(i + 1), (int16)(2 * i + 1), (Glyph)(0x01000000u + (uint32)i));

          memset(&fh, 0, sizeof(fh));
          fh.Sig = SIGNATURE;
          strcpy(fh.Version, SaveSchemaID());
          strncpy(fh.Name, "schematest game", 71);
          fh.numGroups = 1;
          fh.Compression = SaveV1_Raw() ? 0 : 1;
          T1->OpenWrite(pk);
          T1->FWrite(&fh, sizeof(fh));
          regK->SaveGroupV1(*T1, 0);
          T1->Close();
        }
      catch (int error_number)
        {
          fprintf(stderr, "incursion -schematest: game.sav: %s\n",
                  Lookup(FileErrors, error_number));
          grpOk = false;
        }
      theRegistry = savedReg;
      /* theGame goes back to what LoadModules left. The Map is leaked, like regK. */
      free(gm.MDataSeg[0]);
      gm.MDataSeg[0] = segSave;
      gm.MDataSegSize[0] = segSizeSave;
      for (i = 0; i != 3; i++)
        {
          free(gm.DungeonLevels[i]);
          gm.DungeonID[i] = dIDSave[i]; gm.DungeonSize[i] = dSizeSave[i]; gm.DungeonLevels[i] = dLevSave[i];
        }
      if (v1CovFindings)
        {
          printf("%ld coverage findings\n", v1CovFindings);
          grpOk = false;
        }
      printf("SCHEMATEST GROUP game %s\n", grpOk ? "PASS" : "FAIL");
      ok = ok && grpOk;
    }

    /* inc-cjos0 phase 7f-2: the skill number helpers and the array lengths
       they size, printed for tools/check_skill_numbers.sh to assert. The one
       self-check here is the round trip SkillByIndex(SkillIndex(n)) == n. */
    {
      bool grpOk = true;
      static const int probe[] = { 0, 1, 48, 49, 363, 799, 800, 999 };
      printf("SKILLNUMBERS const SK_LASTSKILL=%d SK_HIGH_FIRST=%d SK_HIGH_END=%d "
             "SK_COUNT=%d FEATBITS_LAST=%d\n",
             (int)SK_LASTSKILL, (int)SK_HIGH_FIRST, (int)SK_HIGH_END,
             (int)SK_COUNT, (int)FEATBITS_LAST);
      printf("SKILLNUMBERS len Feats=%d SkillRanks=%d RInfSkillRanks=%d\n",
             (int)(sizeof(((Player*)0)->Feats) / sizeof(((Player*)0)->Feats[0])),
             (int)sizeof(((Player*)0)->SkillRanks),
             (int)sizeof(((ReincarnationInfo*)0)->SkillRanks));
      for (size_t k = 0; k != sizeof(probe) / sizeof(probe[0]); k++)
        {
          int n = probe[k];
          printf("SKILLNUMBERS n=%d IsSkill=%d SkillIndex=%d SkillByIndex=%d\n",
                 n, (int)IsSkill(n), SkillIndex(n), SkillByIndex(n));
        }
      for (int n = 0; n != 1000; n++)
        if (IsSkill(n) && SkillByIndex(SkillIndex(n)) != n)
          {
            printf("SKILLNUMBERS round trip broken at %d\n", n);
            grpOk = false;
          }
      printf("SCHEMATEST GROUP skillnumbers %s\n", grpOk ? "PASS" : "FAIL");
      ok = ok && grpOk;
    }

    /* inc-cjos0 phase 9c: the monster type helpers and the array they size,
       printed for tools/check_monster_numbers.sh to assert. The self-checks
       here: MaByIndex(MaIndex(n)) == n for every real type, and a count
       written at MaIndex(n) of a numMonOfType read back at the same slot. */
    {
      bool grpOk = true;
      static const int probe[] = { 0, 1, 73, 74, 75, 130, 131, 132, 255, 256 };
      static int cnt[MA_COUNT];
      printf("MONNUMBERS const MA_LAST_REAL=%d MA_LAST=%d MA_HIGH_FIRST=%d MA_HIGH_END=%d MA_COUNT=%d\n",
             (int)MA_LAST_REAL, (int)MA_LAST, (int)MA_HIGH_FIRST, (int)MA_HIGH_END, (int)MA_COUNT);
      printf("MONNUMBERS len numMonOfType=%d\n",
             (int)(sizeof(((Player*)0)->JournalInfo.numMonOfType) / sizeof(int)));
      for (size_t k = 0; k != sizeof(probe) / sizeof(probe[0]); k++)
        {
          int n = probe[k];
          printf("MONNUMBERS n=%d IsRealMonType=%d MaIndex=%d MaByIndex=%d\n",
                 n, (int)IsRealMonType(n), MaIndex(n), MaByIndex(n));
        }
      for (int n = 0; n != 256; n++)
        if (IsRealMonType(n))
          {
            if (MaByIndex(MaIndex(n)) != n) { printf("MONNUMBERS round trip broken at %d\n", n); grpOk = false; }
            cnt[MaIndex(n)] = n;
          }
      int seen = 0;
      for (int k = 1; k < MA_COUNT; k++)
        {
          int n = MaByIndex(k);
          if (!IsRealMonType(n) || cnt[k] != n) { printf("MONNUMBERS slot %d does not hold type %d\n", k, n); grpOk = false; }
          seen++;
        }
      printf("MONNUMBERS walk visited=%d last=%d\n", seen, MA_COUNT > 1 ? MaByIndex(MA_COUNT - 1) : 0);
      printf("SCHEMATEST GROUP monnumbers %s\n", grpOk ? "PASS" : "FAIL");
      ok = ok && grpOk;
    }

    if (ok)
      printf("SCHEMATEST PASS\n");
    return ok;
  }

bool Registry::V1RunSchemaLoad(const char *path)
  {
    int32 i, j;

    if (!T1->Exists(path))
      {
        fprintf(stderr, "incursion -schemaload: no such file: %s\n", path);
        return false;
      }
    if (!theGame->LoadModules())
      {
        fprintf(stderr, "incursion -schemaload: LoadModules failed\n");
        return false;
      }

    Registry *reg = new Registry();   /* deliberately leaked; see above */
    Registry *savedReg = theRegistry;
    theRegistry = reg;

    try
      {
        T1->OpenRead(path);
        reg->LoadGroup(*T1, 0, false);
        T1->Close();
        SaveV1_ResolveNames();
      }
    catch (int error_number)
      {
        fprintf(stderr, "incursion -schemaload: %s: %s\n", path,
                Lookup(FileErrors, error_number));
        theRegistry = savedReg;
        return false;
      }

    /* One line per declared field of every loaded object, labeled by the
       class that DECLARES the member -- tools/check_v1_adversarial.sh greps
       these. Table order is record order: handles ascend through the
       buckets the same way SaveGroupV1 walked them. */
    for (i = 0; i != OBJ_TABLE_SIZE; i++)
      for (RegNode *r = &reg->ObjTable[i]; r; r = r->Next)
        {
          if (!r->pObj)
            continue;
          Object *o = r->pObj;
          printf("record type=%d handle=%d\n", (int)o->Type, (int)o->myHandle);
          if (o->Type == T_PLAYER)
            {
              /* Only the two members the load rules CLAMP rather than
                 refuse. A clamp that stops clamping is invisible from the
                 outside -- the file loads either way -- so
                 tools/check_v1_adversarial.sh asserts the landed values
                 here. Everything else about a Player is compared by the
                 round-trip check instead. */
              Player *pl = (Player*) o;
              printf("field Character.NotifiedLevel=%d\n",
                     (int)pl->NotifiedLevel);
              /* The saved values of the arrays whose limits may grow (spec
                 6.1), nonzero entries only, so a longer array in a grown
                 build prints the same lines. tools/check_array_growth.sh
                 reads them. */
              for (i = 0; i != ATTR_LAST; i++)
                if (pl->KAttr[i])
                  printf("field Character.KAttr[%d]=%d\n", (int)i, (int)pl->KAttr[i]);
              for (i = 0; i != 3; i++)
                for (j = 0; j != MAX_CHAR_LEVEL; j++)
                  {
                    if (pl->hpRolls[i][j])
                      printf("field Character.hpRolls[%d][%d]=%d\n", (int)i, (int)j, (int)pl->hpRolls[i][j]);
                    if (pl->manaRolls[i][j])
                      printf("field Character.manaRolls[%d][%d]=%d\n", (int)i, (int)j, (int)pl->manaRolls[i][j]);
                  }
              for (i = 0; i != 7; i++)
                for (j = 0; j != 15; j++)
                  if (pl->GainAttr[i][j])
                    printf("field Character.GainAttr[%d][%d]=%d\n", (int)i, (int)j, (int)pl->GainAttr[i][j]);
              for (i = 0; i != MAX_GODS; i++)
                for (j = 0; j != MAX_SAC_CATS + 2; j++)
                  if (pl->SacVals[i][j])
                    printf("field Character.SacVals[%d][%d]=%d\n", (int)i, (int)j, (int)pl->SacVals[i][j]);
              for (i = 0; i != OPT_LAST; i++)
                if (pl->Options[i])
                  printf("field Player.Options[%d]=%d\n", (int)i, (int)pl->Options[i]);
              printf("field Player.cAutoBuff=%d\n", (int)pl->cAutoBuff);
              continue;
            }
          if (o->Type == T_GAME || o->Type == T_MAP)
            {
              /* The Game and Map arrays whose limits may grow are printed by
                 lines tools/check_array_growth.sh plants before this one. */
              printf("field %s.present=1\n", o->Type == T_GAME ? "Game" : "Map");
              continue;
            }
          if (!o->isItem())
            continue;
          Item *it = (Item*) o;
          printf("field Thing.Next=%d\n", (int)it->Next);
          printf("field Thing.hm=%d\n", (int)it->hm);
          printf("field Thing.x=%d\n", (int)it->x);
          printf("field Thing.y=%d\n", (int)it->y);
          printf("field Thing.Image=%u\n", (unsigned)it->Image);
          printf("field Thing.Timeout=%d\n", (int)it->Timeout);
          printf("field Thing.StoredMovementTimeout=%d\n",
                 (int)it->StoredMovementTimeout);
          printf("field Thing.Flags=%u\n", (unsigned)it->Flags);
          printf("field Thing.Named=%s\n",
                 it->Named.GetData() ? it->Named.GetData() : "");
          printf("field Thing.__Stati.Last=%d\n", (int)it->__Stati.Last);
          for (j = 0; j != it->__Stati.Last; j++)
            {
              Status *s = &it->__Stati.S[j];
              printf("field Thing.__Stati.S[%d]=%u,%d,%d,%d,%u,%u,%u,%u,"
                     "%d,%d\n", (int)j, s->Nature, (int)s->Val, (int)s->Mag,
                     (int)s->Duration, s->Source, s->CLev, s->Dis, s->Once,
                     (int)s->eID, (int)s->h);
            }
          printf("field Thing.backRefs.Count=%d\n",
                 (int)it->backRefs.Total());
          for (j = 0; j != it->backRefs.Total(); j++)
            printf("field Thing.backRefs[%d]=%d\n", (int)j,
                   (int)it->backRefs[j]);
          printf("field Item.Known=%u\n", (unsigned)it->Known);
          printf("field Item.Plus=%d\n", (int)it->Plus);
          printf("field Item.Charges=%d\n", (int)it->Charges);
          printf("field Item.DmgType=%d\n", (int)it->DmgType);
          printf("field Item.GenNum=%d\n", (int)it->GenNum);
          printf("field Item.Parent=%d\n", (int)it->Parent);
          printf("field Item.homeID=%u\n", (unsigned)it->homeID);
          printf("field Item.Flavor=%d\n", (int)it->Flavor);
          printf("field Item.cHP=%d\n", (int)it->cHP);
          printf("field Item.Age=%d\n", (int)it->Age);
          printf("field Item.swingCount=%u\n", (unsigned)it->swingCount);
          printf("field Item.Quantity=%u\n", (unsigned)it->Quantity);
          printf("field Item.Inscrip=%s\n",
                 it->Inscrip.GetData() ? it->Inscrip.GetData() : "");
          printf("field Item.GenStats=%s\n",
                 it->GenStats.GetData() ? it->GenStats.GetData() : "");
          printf("field Item.iID=%u\n", (unsigned)it->iID);
          printf("field Item.eID=%u\n", (unsigned)it->eID);
          printf("field Item.IFlags=%u\n", (unsigned)it->IFlags);
        }

    theRegistry = savedReg;
    return true;
  }

bool RunSchemaTest(const char *outDir)
  { return Registry::V1RunSchemaTest(outDir); }

bool RunSchemaLoad(const char *path)
  { return Registry::V1RunSchemaLoad(path); }

/* ------------------------------------------------------------------------ */
/*            -resorder: the build-time order check's oracle                */
/* ------------------------------------------------------------------------ */

/* docs/SAVE-SCHEMA-SPEC.md, "The build-time order check": the check reads the
   compiled module and a committed ledger and refuses when, for any array or
   variable owner, the ledger's list is not a prefix of the module's. This
   driver is the module half of that comparison: it walks the loaded module's
   21 arrays in the wire order V1GetPool/v1WriteModuleManifest use, then every
   script variable grouped by owner, and prints one line per entry.

   Output is tab-separated, one record per line, no trailing whitespace. Two
   sections, in this order:

     A  <slot> <array-index> <array-name>
     E  <slot> <array-index> <position> <entry-name>
     O  <slot> <owner-array> <owner-position> <owner-name>
     V  <slot> <owner-array> <owner-position> <ordinal> <ident> <type>

   Module-level variables use owner-array -1 and owner-position -1, so every
   variable has exactly one owner key. Owners are emitted with the module list
   first, then by (owner-array, owner-position) ascending: a resource append
   moves slots but not owner keys, so the ledger must not reorder when it
   happens. Within an owner, rows are in slot order -- the ordinal order.

   The manifest walk (v1WriteModuleManifest) writes exactly these arrays and
   entries into a v1 save; this driver prints the same names so the ledger can
   be replayed against a later module without a save. It writes nothing. */
bool RunResourceOrder()
  {
    if (!theGame->LoadModules())
      return false;

    for (int ms = 0; ms < MAX_MODULES; ++ms)
      {
        Module *mod = Game::Modules[ms];
        if (!mod)
          continue;

        String reason;
        if (!ValidateScriptVariables(mod, ms, reason))
          {
            fprintf(stderr, "incursion -resorder: module=%d: %s\n",
                    ms, (const char*)reason);
            return false;
          }

        V1Pool pools[21];
        for (int p = SP_MON; p <= SP_ENC; ++p)
          {
            if (!V1GetPool(mod, p, &pools[p]) || pools[p].count < 0)
              {
                fprintf(stderr,
                    "incursion -resorder: module=%d has invalid %s geometry\n",
                    ms, V1PoolName(p));
                return false;
              }
            printf("A\t%d\t%d\t%s\n", ms, p, V1PoolName(p));
            for (int32 i = 0; i != pools[p].count; ++i)
              printf("E\t%d\t%d\t%d\t%s\n",
                     ms, p, (int)i, V1ResName(mod, &pools[p], i));
          }

        std::vector<DebugInfo*> rows(mod->szDataSeg / 4, (DebugInfo*)NULL);
        for (int i = 0; i < mod->Symbols.Total(); ++i)
          {
            DebugInfo *d = mod->Symbols[i];
            if (d->BType == GLOB_VAR || d->BType == RES_VAR)
              rows[d->Address] = d;
          }

        /* Collect each owner's rows in slot order. An owner is a resource rID
           or 0; its key is (owner-array, owner-position), module-level being
           (-1,-1). */
        std::map<rID, std::vector<DebugInfo*> > byOwner;
        for (size_t slot = 0; slot < rows.size(); ++slot)
          {
            DebugInfo *d = rows[slot];
            if (!d)
              continue;
            rID owner = d->BType == GLOB_VAR ? 0 : d->xID;
            byOwner[owner].push_back(d);
          }

        std::map<std::pair<int, int32>, rID> keyOrder;
        for (std::map<rID, std::vector<DebugInfo*> >::iterator it =
                 byOwner.begin(); it != byOwner.end(); ++it)
          {
            int array = -1; int32 position = -1;
            if (it->first)
              ScriptVariableOwner(mod, it->first, array, position);
            keyOrder[std::make_pair(array, position)] = it->first;
          }

        for (std::map<std::pair<int, int32>, rID>::iterator it =
                 keyOrder.begin(); it != keyOrder.end(); ++it)
          {
            rID owner = it->second;
            const char *name = "(module)";
            if (owner)
              name = mod->GetText(mod->__GetResource(owner)->Name);
            printf("O\t%d\t%d\t%d\t%s\n",
                   ms, it->first.first, (int)it->first.second, name);
            std::vector<DebugInfo*> &vars = byOwner[owner];
            for (size_t ord = 0; ord < vars.size(); ++ord)
              {
                DebugInfo *d = vars[ord];
                const char *type = d->DataType == DT_RECT
                    ? "Rect" : Lookup(DataTypeNames, d->DataType);
                printf("V\t%d\t%d\t%d\t%u\t%.*s\t%s\n",
                       ms, it->first.first, (int)it->first.second,
                       (unsigned)ord, 31, d->Ident, type ? type : "?");
              }
          }
      }
    return true;
  }

/* ------------------------------------------------------------------------ */
/*                      -convert: a v0 file becomes v1                      */
/* ------------------------------------------------------------------------ */

/* Byte-copy src to dst. Plain stdio, same as Game::SaveGame's backup loop
   (src/Registry.cpp:1126-1146), because this runs before any Term file
   state is involved. Returns false (with the partial dst left for the
   caller to remove) on any short read or write. */
static bool V1CopyBytes(const char *src, const char *dst)
  {
    FILE *fin = fopen(src, "rb"), *fout = NULL;
    char buf[4096];
    bool ok = false;
    size_t n;
    if (fin && (fout = fopen(dst, "wb")))
      {
        ok = true;
        while ((n = fread(buf, 1, sizeof(buf), fin)) > 0)
          if (fwrite(buf, 1, n, fout) != n)
            { ok = false; break; }
        if (ferror(fin))
          ok = false;
      }
    if (fin)
      fclose(fin);
    if (fout && fclose(fout))
      ok = false;
    return ok;
  }

/* True when the two files hold exactly the same bytes. */
static bool V1SameBytes(const char *a, const char *b)
  {
    FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
    char bufa[4096], bufb[4096];
    bool same = (fa && fb);
    while (same)
      {
        size_t na = fread(bufa, 1, sizeof(bufa), fa);
        size_t nb = fread(bufb, 1, sizeof(bufb), fb);
        if (na != nb || memcmp(bufa, bufb, na))
          same = false;
        else if (na < sizeof(bufa))
          { same = !ferror(fa) && !ferror(fb); break; }
      }
    if (fa)
      fclose(fa);
    if (fb)
      fclose(fb);
    return same;
  }

/* -convert <file> (docs/SAVE-SCHEMA-SPEC.md, "Compatibility, and Brian's
   character"): read a v0 save through the EXISTING v0 flow -- the same
   LoadGroup call and module-reload loop RunSaveDump uses
   (src/Dump.cpp:152-221) -- and write it back in place as v1, keeping the
   original bytes at <file>.v0. The conversion is where the renumbering is
   repaired: the v0 read resolves every rID against the loaded module, and
   the v1 write records the resulting names. So this MUST be run with a
   module whose numbering matches the save; that is the operator's
   responsibility and cannot be checked here.

   Returns the process exit code (tools/check_convert_guard.sh holds the
   contract):
     0  converted; the original v0 bytes are kept at <file>.v0
     2  missing / unreadable / already v1 / a load or write failure
     3  refused: the file resolves under docs/evidence/ (the committed
        fixtures are evidence of the v0 defects and are NEVER converted --
        plan constraint 7), or a <file>.v0 already exists (overwriting it
        would destroy the only v0 copy). */
int RunSaveConvert(const char *path)
  {
    char resolved[4096], v0path[4104];
    fileHeader oldfh;
    FILE *f;
    int32 i;

    /* The fixture guard matches the RESOLVED path, so a symlink from
       outside docs/evidence/ into it still refuses, and a fixture named by
       relative path is still recognised. realpath also answers "does this
       file exist" -- it fails on a path with no file behind it. */
#ifdef _WIN32
    if (!_fullpath(resolved, path, sizeof(resolved)))
#else
    if (!realpath(path, resolved))
#endif
      {
        fprintf(stderr, "incursion -convert: no such file: %s\n", path);
        return 2;
      }
    if (strstr(resolved, "/docs/evidence/") ||
        strstr(resolved, "\\docs\\evidence\\"))
      {
        fprintf(stderr,
            "incursion -convert: refused: %s\n"
            "  resolves under docs/evidence/. The committed fixtures are\n"
            "  evidence of the v0 defects and are never converted\n"
            "  (docs/SAVE-SCHEMA-SPEC.md, \"Compatibility\").\n", resolved);
        return 3;
      }

    /* The old header: its Version tells v0 from v1 before any load work,
       and its Name (the character description line) carries over into the
       converted file's header below. */
    if (!(f = fopen(resolved, "rb")))
      {
        fprintf(stderr, "incursion -convert: cannot read %s\n", resolved);
        return 2;
      }
    if (fread(&oldfh, 1, sizeof(oldfh), f) != sizeof(oldfh))
      {
        fclose(f);
        fprintf(stderr,
            "incursion -convert: %s is too short to be a save file\n",
            resolved);
        return 2;
      }
    fclose(f);
    if (!strncmp(oldfh.Version, "IS", 2))
      {
        fprintf(stderr,
            "incursion -convert: %s is already a v1 save (%.12s); there are\n"
            "  no v0 bytes to convert or to back up.\n",
            resolved, oldfh.Version);
        return 2;
      }

    /* inc-vqla: a v0 save from a build whose layout predates the Spells[]
       widening cannot be read at this build's sizes, so refuse before the
       load (and before any .v0 backup) rather than misreading it. */
    if (IsOldV0Stamp(oldfh.Version))
      {
        fprintf(stderr,
            "incursion -convert: %s: Some saved games were written by an "
            "older version of Incursion and cannot be loaded here. Open each "
            "one once in Incursion release 4, save it, then load it here.\n",
            resolved);
        return 2;
      }

    snprintf(v0path, sizeof(v0path), "%s.v0", resolved);
    if ((f = fopen(v0path, "rb")))
      {
        fclose(f);
        fprintf(stderr,
            "incursion -convert: refused: %s already exists.\n"
            "  It is the only v0 copy of a previous conversion; overwriting\n"
            "  it would destroy the original bytes. Move it aside first if\n"
            "  you really mean to re-convert.\n", v0path);
        return 3;
      }

    /* The v0 load, exactly as RunSaveDump does it: LoadGroup, then the
       module-reload loop over the ModFiles list the group restored, so the
       v1 write below has the module names to record. */
    try
      {
        T1->OpenRead(resolved);
        MainRegistry.RemoveObject(theGame);
        MainRegistry.LoadGroup(*T1, 0, false);
        T1->Close();
      }
    catch (int error_number)
      {
        fprintf(stderr, "incursion -convert: %s: %s\n", resolved,
            Lookup(FileErrors, error_number));
        if (error_number == EBADVER)
          fprintf(stderr,
              "incursion -convert: this build wants save-format %s\n",
              SaveFormatID());
        return 2;
      }
    if (!theGame->p[0] || !theGame->m[0])
      {
        fprintf(stderr,
            "incursion -convert: %s has no player/map after load\n",
            resolved);
        return 2;
      }
    theRegistry = &ResourceRegistry;
    memset(Game::Modules, 0, sizeof(Module*) * MAX_MODULES);
    for (i = 0; theGame->ModFiles[i]; i++)
      {
        try
          {
            char *filespec = theGame->ModFiles[i]->FName;
            T1->ChangeDirectory(T1->ModuleSubDir());
            T1->OpenRead(filespec);
            ResourceRegistry.LoadGroup(*T1, theGame->ModFiles[i]->hMod, true);
            T1->Close();
            if (!oThing(theGame->ModFiles[i]->hMod))
              throw EHANDLE;
            Game::Modules[theGame->ModFiles[i]->Slot] =
                oModule(theGame->ModFiles[i]->hMod);
            T1->ChangeDirectory(T1->IncursionDirectory);
          }
        catch (int error_number)
          {
            fprintf(stderr, "incursion -convert: module '%s': %s\n",
                theGame->ModFiles[i]->FName,
                Lookup(FileErrors, error_number));
            theRegistry = &MainRegistry;
            T1->ChangeDirectory(T1->IncursionDirectory);
            return 2;
          }
      }
    theRegistry = &MainRegistry;
    try { SaveV0_RecoverVariables(*theGame); }
    catch (int error_number)
      {
        fprintf(stderr, "incursion -convert: v0 recovery: %s\n", Lookup(FileErrors, error_number));
        return 2;
      }
    /* No SaveV1_ResolveNames() here: the "IS" check above already refused
       every v1 file, and a v0 load queues nothing to resolve. */

    /* Pre-flight the module-matching requirement BEFORE anything is
       written: SaveV1_CanWrite is the shared early copy of the geometry
       check SaveV1_SegmentFields makes at write time -- Game::SaveGame
       makes the same call before its own destructive steps. Made here it
       stops a mismatched run with the target file untouched, instead of
       after OpenWrite has truncated it. */
    {
      String whyNot;
      if (!SaveV1_CanWrite(*theGame, whyNot))
        {
          fprintf(stderr,
              "incursion -convert: refusing to convert %s:\n"
              "  %s. Run -convert against the module the\n"
              "  save was written with (docs/SAVE-SCHEMA-SPEC.md,\n"
              "  \"Compatibility\"). Nothing was written.\n",
              resolved, (const char*)whyNot);
          return 2;
        }
    }

    /* The backup, AFTER the load proved the file readable and BEFORE the
       write below touches it -- and verified byte for byte, because from
       here on this copy is the only v0 form of the save. */
    if (!V1CopyBytes(resolved, v0path))
      {
        remove(v0path);
        fprintf(stderr,
            "incursion -convert: could not write the backup %s;\n"
            "  nothing was converted.\n", v0path);
        return 2;
      }
    if (!V1SameBytes(resolved, v0path))
      {
        fprintf(stderr,
            "incursion -convert: the backup %s does not match the\n"
            "  original; nothing was converted.\n", v0path);
        return 2;
      }

    /* The v1 write, exactly as Game::SaveGame writes a fresh save
       (src/Registry.cpp:1195-1214): the caller writes the COMPLETE header
       -- SaveSchemaID() into Version AND the Compression flag -- because
       SaveGroupV1 trusts both. Only the Name line carries over from the
       old header. */
    try
      {
        fileHeader fh;
        T1->OpenWrite(resolved);
        memset(&fh, 0, sizeof(fh));
        strcpy(fh.Version, SaveSchemaID());
        fh.Sig = SIGNATURE;
        fh.numGroups = 1;
        fh.Compression = SaveV1_Raw() ? 0 : 1;
        memcpy(fh.Name, oldfh.Name, sizeof(fh.Name));
        T1->FWrite(&fh, sizeof(fh));
        MainRegistry.SaveGroupV1(*T1, 0);
        T1->Close();
      }
    catch (int error_number)
      {
        fprintf(stderr,
            "incursion -convert: writing %s failed: %s\n"
            "  The original v0 bytes are intact at %s; the partial file at\n"
            "  the original path must not be trusted.\n",
            resolved, Lookup(FileErrors, error_number), v0path);
        return 2;
      }

    printf("incursion -convert: %s is now %s; the v0 original is kept at\n"
           "%s\n", resolved, SaveSchemaID(), v0path);
    return 0;
  }

/* inc-cjos0: INCURSION_FIELD_VALUES=<file> appends one line per field the writer emitted:
   "<h>:<type>/<scope path> <name> <kind> <value>" (rIDs by resource name, blobs as hash+length). It decodes the
   finished record bytes, so it sees every field and cannot disagree with the file. Off when unset. */
static void v1FvQuote(std::string &o, const uint8 *p, size_t n)
  {
    o += '"';
    for (size_t i = 0; i != n; i++)
      {
        char b[8];
        if (p[i] == '"' || p[i] == '\\') { o += '\\'; o += (char)p[i]; }
        else if (p[i] < 0x20 || p[i] > 0x7e) { snprintf(b, sizeof(b), "\\x%02x", p[i]); o += b; }
        else o += (char)p[i];
      }
    o += '"';
  }

static std::string v1FvHash(const uint8 *p, size_t n)
  {
    unsigned long long h = 1469598103934665603ULL;
    for (size_t i = 0; i != n; i++) { h ^= p[i]; h *= 1099511628211ULL; }
    char b[48];
    snprintf(b, sizeof(b), "len=%lu h=%016llx", (unsigned long)n, (unsigned long long)h);
    return b;
  }

static std::string v1FvInt(const uint8 *p, size_t sz, bool sgn)
  {
    unsigned long long u = 0;
    memcpy(&u, p, sz);   /* little-endian host, as the writer */
    char b[32];
    if (sgn) { long long s = (sz == 1) ? (int8)u : (sz == 2) ? (int16)u : (sz == 4) ? (int32)u : (long long)u;
               snprintf(b, sizeof(b), "%lld", (long long)s); }
    else snprintf(b, sizeof(b), "%llu", (unsigned long long)u);
    return b;
  }


/* inc-cjos0 phase 8, D3: a member that holds a typed-family value prints the number AND the name the CURRENT
   build gives it, `nature=251(AC8_RACE_A)`, so a change of meaning shows as a changed line. The tables are
   generated on every build from the family marks (tools/gen_family_names.py -> build/gen/FamilyNames.h). */
#if defined(__has_include)
# if __has_include("FamilyNames.h")
#  include "FamilyNames.h"
# endif
#endif
#ifndef FAMNAMES_MEASURED
# define FAMNAMES_MEASURED 0
#endif

/* The name the current build gives <value> in family <fam>, or NULL (no table, or no name). */
const char *V1FamName(const char *fam, long value)
  {
#if FAMNAMES_MEASURED
    for (size_t t = 0; t != sizeof(v1FamTabsGen) / sizeof(v1FamTabsGen[0]); t++)
      if (!strcmp(v1FamTabsGen[t].fam, fam))
        for (int i = 0; i != v1FamTabsGen[t].n; i++)
          if (v1FamTabsGen[t].rows[i].value == value) return v1FamTabsGen[t].rows[i].name;
#else
    (void)fam; (void)value;
#endif
    return NULL;
  }

/* The value the current build gives <name> in family <fam>; false when it has none. */
bool V1FamValue(const char *fam, const char *name, long &value)
  {
#if FAMNAMES_MEASURED
    for (size_t t = 0; t != sizeof(v1FamTabsGen) / sizeof(v1FamTabsGen[0]); t++)
      if (!strcmp(v1FamTabsGen[t].fam, fam))
        for (int i = 0; i != v1FamTabsGen[t].n; i++)
          if (!strcmp(v1FamTabsGen[t].rows[i].name, name)) { value = v1FamTabsGen[t].rows[i].value; return true; }
#else
    (void)fam; (void)name; (void)value;
#endif
    return false;
  }

/* "(NAME)", or "(?)" for a value with no name, "(NOFAM:<fam>)" for a family with no table; "" when the build has no tables at all. */
static std::string v1FamShow(const char *fam, long value)
  {
    if (!FAMNAMES_MEASURED) return "";
    bool has = false;
#if FAMNAMES_MEASURED
    for (size_t t = 0; t != sizeof(v1FamTabsGen) / sizeof(v1FamTabsGen[0]); t++)
      if (!strcmp(v1FamTabsGen[t].fam, fam)) has = true;
#endif
    if (!has) return std::string("(NOFAM:") + fam + ")"; /* a family with no table: a misspelt name, never "(?)" */
    const char *n = V1FamName(fam, value);
    return n ? std::string("(") + n + ")" : "(?)";
  }

/* inc-cjos0 9f-pre P2: the family a status's val (or mag) holds, from the `val-of` / `mag-of` marks; NULL when the
   status holds a plain number there. */
const char *V1StatSlotFam(long stati, bool mag)
  {
#if FAMNAMES_MEASURED
    for (size_t t = 0; t != sizeof(v1StatSlotsGen) / sizeof(v1StatSlotsGen[0]); t++)
      if (v1StatSlotsGen[t].stati == stati) return mag ? v1StatSlotsGen[t].magFam : v1StatSlotsGen[t].valFam;
#else
    (void)stati; (void)mag;
#endif
    return NULL;
  }

/* Whether the family is a bits family. */
static bool v1FamIsBits(const char *fam)
  {
#if FAMNAMES_MEASURED
    for (size_t t = 0; t != sizeof(v1FamTabsGen) / sizeof(v1FamTabsGen[0]); t++)
      if (!strcmp(v1FamTabsGen[t].fam, fam)) return v1FamTabsGen[t].bits != 0;
#else
    (void)fam;
#endif
    return false;
  }

/* The value of a status's val or mag in family <fam>: "(NAME)", "(A|B)" for a bits family, "(?)" when no name or no
   exact decomposition fits. -1 (the GainPermStati default, no value given) and an empty bit set print no name. */
static std::string v1FamShowSlot(const char *fam, long value)
  {
    if (!FAMNAMES_MEASURED) return "";
    if (!v1FamIsBits(fam)) {
      if (value == -1 && !V1FamName(fam, value)) return "";
      return v1FamShow(fam, value);
    }
    bool has = false;
#if FAMNAMES_MEASURED
    for (size_t t = 0; t != sizeof(v1FamTabsGen) / sizeof(v1FamTabsGen[0]); t++)
      if (!strcmp(v1FamTabsGen[t].fam, fam)) {
        has = true;
        if (value == -1 || value == 0) return "";
        unsigned long rest = (unsigned long)value & 0xFFFFUL;   /* val and mag are 16 bits wide */
        std::string names;
        for (int i = 0; i != v1FamTabsGen[t].n && rest; i++) {
          unsigned long b = (unsigned long)v1FamTabsGen[t].rows[i].value;
          if (b == 0 || (b & (b - 1)) || !(rest & b)) continue;   /* a member that is one bit and is still unnamed */
          if (!names.empty()) names += '|';
          names += v1FamTabsGen[t].rows[i].name;
          rest &= ~b;
        }
        return rest ? std::string("(?)") : "(" + names + ")";
      }
#endif
    (void)has;
    return std::string("(NOFAM:") + fam + ")";
  }

/* inc-cjos0 9f-pre P3: the families whose `field-of` / `index-of` / `elem-of` marks claim a saved field. <key> is the
   scope path without the record prefix and without any `#N`, then the field name (Creature.LastMoveDir). mode 0 = the
   field's value, 1 = the array index, 2 = each array element. Empty when no family claims the field. */
static std::vector<const char*> v1FieldFams(const std::string &key, int mode)
  {
    std::vector<const char*> out;
#if FAMNAMES_MEASURED
    for (size_t t = 0; t != sizeof(v1FieldFamsGen) / sizeof(v1FieldFamsGen[0]); t++)
      if (v1FieldFamsGen[t].key && v1FieldFamsGen[t].mode == mode && key == v1FieldFamsGen[t].key)
        out.push_back(v1FieldFamsGen[t].fam);
#else
    (void)key; (void)mode;
#endif
    return out;
  }

/* inc-cjos0 9f-pre P5b: the family an `at-of` mark gives the element at <idx> of the saved array <key> (Player.Options),
   or NULL. */
const char *V1AtFam(const char *key, long idx)
  {
#if FAMNAMES_MEASURED
    for (size_t t = 0; t != sizeof(v1AtFamsGen) / sizeof(v1AtFamsGen[0]); t++)
      if (v1AtFamsGen[t].key && v1AtFamsGen[t].idx == idx && !strcmp(v1AtFamsGen[t].key, key)) return v1AtFamsGen[t].fam;
#else
    (void)key; (void)idx;
#endif
    return NULL;
  }

/* Every (family, mode) whose field ends in <field>: the planter's `set` verb asks which families claim a name. */
std::vector<std::pair<const char*, int> > V1FieldClaims(const char *field)
  {
    std::vector<std::pair<const char*, int> > out;
#if FAMNAMES_MEASURED
    for (size_t t = 0; t != sizeof(v1FieldFamsGen) / sizeof(v1FieldFamsGen[0]); t++)
      {
        if (!v1FieldFamsGen[t].key) continue;
        const char *dot = strrchr(v1FieldFamsGen[t].key, '.');
        if (!strcmp(dot ? dot + 1 : v1FieldFamsGen[t].key, field))
          out.push_back(std::make_pair(v1FieldFamsGen[t].fam, v1FieldFamsGen[t].mode));
      }
#else
    (void)field;
#endif
    return out;
  }

/* The key of a field line: <scope> is "hN:tT/Scope.Embed#3.Embed", <name> the table name. */
static std::string v1FvKey(const std::string &scope, const std::string &name)
  {
    size_t sl = scope.find('/');
    std::string k = sl == std::string::npos ? scope : scope.substr(sl + 1), out;
    for (size_t i = 0; i < k.size(); i++)
      {
        if (k[i] == '#') { while (i + 1 < k.size() && isdigit((unsigned char)k[i + 1])) i++; continue; }
        out += k[i];
      }
    return out + "." + name;
  }

/* "(NAME)", "(A|B)", "(?)" or "" for a stored value <raw> (the storage bytes, unsigned) of <bytes> bytes, in one of
   <fams> (the first that names it wins). The family's own width decides the decoding: a bits family reads the BIT
   PATTERN, so the sign bit of an I8 or I16 member is a flag (DF_PICKED 0x80), and a set bit outside the family's width
   is "(?)". An ordinal family reads the value signed when the family is signed. -1 and an empty bit set print nothing;
   an unnamed 0 prints nothing when <empty0> (an array element: 0 is an empty slot). */
static std::string v1FamShowField(const std::vector<const char*> &fams, unsigned long long raw, size_t bytes, bool empty0)
  {
    if (!FAMNAMES_MEASURED || fams.empty()) return "";
    std::string firstMiss, ordNames;
    bool quiet = false;
    for (size_t k = 0; k != fams.size(); k++)
      {
        const char *fam = fams[k];
        const V1FamTab *tab = NULL;
#if FAMNAMES_MEASURED
        for (size_t t = 0; t != sizeof(v1FamTabsGen) / sizeof(v1FamTabsGen[0]); t++)
          if (!strcmp(v1FamTabsGen[t].fam, fam)) tab = &v1FamTabsGen[t];
#endif
        if (!tab) return std::string("(NOFAM:") + fam + ")";
        unsigned long long wmask = tab->wbits >= 64 ? ~0ULL : ((1ULL << tab->wbits) - 1);
        if (tab->bits)
          {
            if (raw == 0) return "";
            unsigned long long rest = raw;
            std::string names;
            for (int i = 0; i != tab->n && rest; i++)
              {
                unsigned long long b = (unsigned long long)(unsigned long)tab->rows[i].value & wmask;
                if (b == 0 || (b & (b - 1)) || !(rest & b)) continue;   /* only a member that is one bit */
                if (!names.empty()) names += '|';
                names += tab->rows[i].name;
                rest &= ~b;
              }
            if (!rest) return "(" + names + ")";
            firstMiss = "(?)";
            continue;
          }
        long sv = (long)raw;
        if (tab->sgn && bytes < 8)
          { unsigned long long sb = 1ULL << (bytes * 8 - 1); sv = (long)((raw ^ sb) - sb); }
        const char *nm = V1FamName(fam, sv);
        /* two families that share one field (wq and aq: the item's kind says which) all show, `WQ_LAWFUL/AQ_FIRE_RES` */
        if (nm) { if (ordNames.empty()) ordNames = nm; else if (ordNames.find(nm) == std::string::npos) ordNames += std::string("/") + nm; continue; }
        if (sv == -1 || (sv == 0 && empty0)) { if (ordNames.empty()) quiet = true; continue; }
        firstMiss = "(?)";
      }
    if (!ordNames.empty()) return "(" + ordNames + ")";
    if (quiet && firstMiss.empty()) return "";
    return firstMiss;
  }

/* inc-cjos0 9f-pre P5a: a glyph word a `glyph-of` mark claims prints `(GLYPH_X/fore=RED/back=BLACK)`: the id (family
   glyph, bits 0-11), the fore and back colors (family colour, bits 12-15 and 16-19), and `/hi=0x..` for a bit above 19
   (no field defines one). An id below GLYPH_FIRST prints as its character, `'k'`. A part with no name prints `?`. An all-zero word prints nothing. The glyph grids `glyphs`
   and `memw` are blobs and stay hashed. */
static std::string v1GlyphShow(unsigned long long raw)
  {
    if (!FAMNAMES_MEASURED || raw == 0) return "";
    uint32 w = (uint32)raw;
    long gid = (long)GLYPH_ID_VALUE(w);
    char cb[16];   /* an id below GLYPH_FIRST is a literal character (src/Wposix.cpp:327), not a member of family glyph */
    if (gid < GLYPH_FIRST) { if (gid > 32 && gid < 127) snprintf(cb, sizeof(cb), "'%c'", (char)gid); else snprintf(cb, sizeof(cb), "char=0x%02lx", gid); }
    const char *id = gid < GLYPH_FIRST ? cb : V1FamName("glyph", gid);
    const char *fo = V1FamName("colour", (long)GLYPH_FORE_VALUE(w));
    const char *ba = V1FamName("colour", (long)GLYPH_BACK_VALUE(w));
    std::string out = std::string("(") + (id ? id : "?") + "/fore=" + (fo ? fo : "?") + "/back=" + (ba ? ba : "?");
    if (w >> (GLYPH_ID_BITS + GLYPH_ATTR_BITS))
      { char b[24]; snprintf(b, sizeof(b), "/hi=0x%x", (unsigned)(w >> (GLYPH_ID_BITS + GLYPH_ATTR_BITS))); out += b; }
    return out + ")";
  }

/* inc-cjos0 9f-pre P5a: the `word-of` marks of a blob field: (byte offset, family) of each 32-bit word. */
static std::vector<std::pair<int, const char*> > v1WordFams(const std::string &key)
  {
    std::vector<std::pair<int, const char*> > out;
#if FAMNAMES_MEASURED
    for (size_t t = 0; t != sizeof(v1FieldFamsGen) / sizeof(v1FieldFamsGen[0]); t++)
      if (v1FieldFamsGen[t].key && v1FieldFamsGen[t].mode >= 100 && key == v1FieldFamsGen[t].key)
        out.push_back(std::make_pair(v1FieldFamsGen[t].mode - 100, v1FieldFamsGen[t].fam));
#else
    (void)key;
#endif
    return out;
  }

static std::string v1FvStatScope;   /* the Status record whose nature the walk saw last */
static long v1FvWhyType = -1;       /* the t_why_type the walk saw last: it says what the t_why_data bytes hold */
static long v1FvStatNature = -1;

/* Which family names the INDEX of a saved array, or its bits. 0 = not a typed-index array. */
static const char *v1FvIndexFam(const std::string &name)
  {
    if (name == "Attr" || name == "KAttr" || name == "BAttr") return "attr";
    if (name == "SkillRanks") return "sk";
    if (name == "Abilities") return "ca";
    if (name == "Inv") return "sl";
    if (name == "JournalInfo_numMonOfType") return "ma";
    return NULL;
  }

/* A row array (hpRolls, manaRolls, SacVals) travels with its row length; the observer prints it by (row, column),
   the last two columns of a SacVals row by name, so a limit that grew moves no cell it keeps. inc-cjos0 phase 8. */
static uint32 v1FvRowLen[3];   /* hpRolls, manaRolls, SacVals */
static int v1FvRowIdx(const std::string &name)
  {
    return name == "hpRolls" ? 0 : name == "manaRolls" ? 1 : name == "SacVals" ? 2 : -1;
  }

/* Walk the fields in [p, p+len) (ends at its tag-0). Returns false on a malformed stream. */
static bool v1FvWalk(FILE *f, const uint8 *p, size_t len, const std::string &rec, const std::string *emb, size_t &mi)
  {
    size_t pos = 0;
    for (;;)
      {
        uint16 tag; uint8 kind;
        if (pos + 2 > len) return false;
        memcpy(&tag, p + pos, 2); pos += 2;
        if (tag == 0) return pos == len;
        if (pos + 1 > len || tag > v1WNames.size()) return false;
        kind = p[pos++];
        const V1NameRow &row = v1WNames[tag - 1];
        if (mi >= v1FvMembers.size()) return false;
        std::string mem;   /* the C++ member the FIELD_ line names, without spaces */
        for (size_t c = 0; c != v1FvMembers[mi].size(); c++)
          if (!isspace((unsigned char)v1FvMembers[mi][c])) mem += v1FvMembers[mi][c];
        mi++;
        mem += '=';
        std::string scope = emb ? *emb : rec + "/" + row.scope;
        std::string val;
        const char *kn = "?";
        size_t fx = v1KindFixedSize(kind);
        if (fx)
          {
            if (pos + fx > len) return false;
            if (kind == K_RID)
              {
                uint32 r; memcpy(&r, p + pos, 4);
                Resource *res = r ? theGame->Get((rID)r) : NULL;
                char b[24];
                if (!r) val = "{null}";
                else if (res) val = (const char*)res->GetName(0);
                else { snprintf(b, sizeof(b), "rid:0x%08x", r); val = b; }
                kn = "rid";
              }
            else
              {
                bool sgn = kind == K_I8 || kind == K_I16 || kind == K_I32 || kind == K_H;
                val = v1FvInt(p + pos, fx, sgn);
                kn = kind == K_H ? "h" : (sgn ? "int" : "uint");
                if (scope.find(".Status#") != std::string::npos)
                  {
                    if (row.name == "nature") { v1FvStatScope = scope; v1FvStatNature = atol(val.c_str()); }
                    if (row.name == "nature" || row.name == "src")
                      val += v1FamShow(row.name == "nature" ? "stati" : "ss", atol(val.c_str()));
                    else if ((row.name == "val" || row.name == "mag") && scope == v1FvStatScope)
                      {
                        /* the family of this slot comes from the `val-of` / `mag-of` marks of the status's nature */
                        const char *sf = V1StatSlotFam(v1FvStatNature, row.name == "mag");
                        if (sf) val += v1FamShowSlot(sf, atol(val.c_str()));
                      }
                  }
                else
                  {
                    /* a member a `field-of` mark claims prints the name beside its number (inc-cjos0 9f-pre P3) */
                    std::string fkey = v1FvKey(scope, row.name);
                    std::vector<const char*> ff = v1FieldFams(fkey, 0);
                    unsigned long long rawv = 0;
                    memcpy(&rawv, p + pos, fx);
                    if (!ff.empty()) val += v1FamShowField(ff, rawv, fx, false);
                    else if (!v1FieldFams(fkey, 3).empty()) val += v1GlyphShow(rawv);   /* a `glyph-of` mark */
                    if (row.name == "t_why_type") v1FvWhyType = (long)(int32)rawv;
                  }
              }
            pos += fx;
            fprintf(f, "%s %s %s %s%s\n", scope.c_str(), row.name.c_str(), kn, mem.c_str(), val.c_str());
            if (row.name.size() > 3 && row.name.compare(row.name.size() - 3, 3, "Row") == 0)
              { int ri = v1FvRowIdx(row.name.substr(0, row.name.size() - 3)); if (ri >= 0) v1FvRowLen[ri] = (uint32)atol(val.c_str()); }
            continue;
          }
        uint32 n, es;
        if (kind == K_STR || kind == K_BLOB || kind == K_EMBED)
          {
            if (pos + 4 > len) return false;
            memcpy(&n, p + pos, 4); pos += 4;
            if (n > len - pos) return false;
            if (kind == K_STR) { v1FvQuote(val, p + pos, n); kn = "str"; }
            else if (kind == K_BLOB) { val = v1FvHash(p + pos, n); kn = "blob"; }
            else
              {
                std::string sub = scope + "." + row.name;
                if (!v1FvWalk(f, p + pos, n, rec, &sub, mi)) return false;
                pos += n;
                continue;
              }
            pos += n;
            fprintf(f, "%s %s %s %s%s\n", scope.c_str(), row.name.c_str(), kn, mem.c_str(), val.c_str());
            continue;
          }
        if (kind != K_ARRAY || pos + 8 > len) return false;
        memcpy(&n, p + pos, 4); memcpy(&es, p + pos + 4, 4); pos += 8;
        if (es == 0 || n > (len - pos) / es) return false;
        const uint8 *a = p + pos;
        pos += (size_t)n * es;
        bool intEl = es == 1 || es == 2 || es == 4 || es == 8;
        int rowi = intEl ? v1FvRowIdx(row.name) : -1;
        if (rowi >= 0 && v1FvRowLen[rowi] > 0 && n % v1FvRowLen[rowi] == 0)
          {
            uint32 cols = v1FvRowLen[rowi];
            for (uint32 i = 0; i != n; i++)
              {
                unsigned long long ev = 0;
                memcpy(&ev, a + (size_t)i * es, es);
                if (ev == 0) continue;
                char idx[48];
                if (rowi == 2 && i % cols >= cols - 2)
                  snprintf(idx, sizeof(idx), "[%u][%s]", i / cols, (i % cols == cols - 2) ? "total" : "max");
                else
                  snprintf(idx, sizeof(idx), "[%u][%u]", i / cols, i % cols);
                fprintf(f, "%s %s%s int %s%s\n", scope.c_str(), row.name.c_str(), idx, mem.c_str(),
                        v1FvInt(a + (size_t)i * es, es, true).c_str());
              }
            continue;
          }
        /* A typed array (index = a status, skill, ability, slot, ...; Feats = one byte of feat bits) prints the
           name beside each element, and when it is long prints each NONZERO element, not a hash per 32. */
        const char *ifam = intEl ? v1FvIndexFam(row.name) : NULL;
        std::string akey = intEl ? v1FvKey(scope, row.name) : std::string();
        if (!ifam && intEl)
          { std::vector<const char*> xi = v1FieldFams(akey, 1); if (!xi.empty()) ifam = xi[0]; }   /* an `index-of` mark */
        std::vector<const char*> efams = intEl ? v1FieldFams(akey, 2) : std::vector<const char*>();   /* an `elem-of` mark */
        bool glyphArr = intEl && es == 4 && !v1FieldFams(akey, 3).empty();   /* an array of glyph words (`glyph-of`) */
        /* a long array an `index-of` mark claims (Player.Options) keeps its hash lines too; the nonzero elements follow them
           with the index name and, where an `at-of` mark names one, the name of the value (inc-cjos0 9f-pre P5b) */
        bool idxLong = intEl && n > 64 && ifam && !v1FvIndexFam(row.name);
        bool elemLong = (!efams.empty() || glyphArr) && n > 64;   /* a long array keeps its hash lines; the nonzero elements follow them */
        bool featArr = intEl && row.name == "Feats";
        bool typed = (ifam && !idxLong) || featArr || glyphArr || (!efams.empty() && !elemLong);
        uint32 step = (n <= 64 || typed) ? 1 : 32;   /* a long array logs a hash per 32 elements: a moved element still shows */
        if (step != 1)
          {
            /* inc-cjos0 9c3b: the bytes behind the hashes, so compare_values.py can re-hash a group whose bounds
               moved when the array grew. Not a field the game holds; the comparer reads it and never compares it. */
            std::string hex;
            char hb[4];
            for (size_t b = 0; b != (size_t)n * es; b++) { snprintf(hb, sizeof(hb), "%02x", a[b]); hex += hb; }
            fprintf(f, "%s %s{bytes} bytes es=%u:%s\n", scope.c_str(), row.name.c_str(), (unsigned)es, hex.c_str());
          }
        for (uint32 i = 0; i < n; i += step)
          {
            uint32 e = (i + step < n) ? i + step : n;
            char idx[40];
            if (step == 1) snprintf(idx, sizeof(idx), "[%u]", i);
            else snprintf(idx, sizeof(idx), "[%u..%u]", i, e - 1);
            unsigned long long ev = 0;
            if (typed) memcpy(&ev, a + (size_t)i * es, es);
            if (typed && n > 64 && ev == 0) continue;
            val = (step == 1 && intEl) ? v1FvInt(a + (size_t)i * es, es, false) : v1FvHash(a + (size_t)i * es, (size_t)(e - i) * es);
            if (typed && step == 1)
              {
                if (featArr)
                  {
                    std::string names;
                    for (int b = 0; b != 16; b++)
                      if (ev & (1ULL << b)) { if (!names.empty()) names += '|'; const char *fn = V1FamName("ft", (long)i * 8 + b); names += fn ? fn : "?"; }
                    if (FAMNAMES_MEASURED && !names.empty()) val += "(" + names + ")";
                  }
                else if (glyphArr)
                  val += v1GlyphShow(ev);
                else if (!efams.empty())
                  val += v1FamShowField(efams, ev, es, true);
                else if (FAMNAMES_MEASURED)
                  {
                    const char *nm = V1FamName(ifam, !strcmp(ifam, "sk") ? (long)SkillByIndex((int)i)
                                       : !strcmp(ifam, "ma") ? (long)MaByIndex((int)i) : (long)i);
                    val += nm ? std::string("(@") + nm + ")" : std::string("(?)");
                  }
              }
            fprintf(f, "%s %s%s %s %s%s\n", scope.c_str(), row.name.c_str(), idx, (step == 1 && intEl) ? "uint" : "arr", mem.c_str(), val.c_str());
          }
        if (elemLong)
          for (uint32 i = 0; i != n; i++)
            {
              unsigned long long ev = 0;
              memcpy(&ev, a + (size_t)i * es, es);
              if (ev == 0) continue;
              fprintf(f, "%s %s[%u] uint %s%s%s\n", scope.c_str(), row.name.c_str(), i, mem.c_str(),
                      v1FvInt(a + (size_t)i * es, es, false).c_str(),
                      (glyphArr ? v1GlyphShow(ev) : v1FamShowField(efams, ev, es, true)).c_str());
            }
        if (idxLong)
          for (uint32 i = 0; i != n; i++)
            {
              unsigned long long ev = 0;
              memcpy(&ev, a + (size_t)i * es, es);
              if (ev == 0) continue;
              const char *nm = V1FamName(ifam, (long)i);
              std::string show = !FAMNAMES_MEASURED ? "" : nm ? std::string("(@") + nm + ")" : std::string("(?)");
              const char *vf = V1AtFam(akey.c_str(), (long)i);
              if (vf) { std::vector<const char*> one(1, vf); show += v1FamShowField(one, ev, es, false); }
              fprintf(f, "%s %s[%u] uint %s%s%s\n", scope.c_str(), row.name.c_str(), i, mem.c_str(),
                      v1FvInt(a + (size_t)i * es, es, true).c_str(), show.c_str());
            }
        /* inc-cjos0 9f-pre P5a: the Hostility inside t_why_data (quality at byte 0, quantity at 4, why type at 8 of the
           20 bytes) when the why type carries one: WasSeenAndHostile and IsAllyOfEnemy both put a Hostility first */
        if (es == 1 && n == 20 && row.name == "t_why_data")
          {
            long wsh = -1, iae = -1;
            V1FamValue("target_why_type", "TargetWasSeenAndHostile", wsh);
            V1FamValue("target_why_type", "TargetIsAllyOfEnemy", iae);
            std::vector<std::pair<int, const char*> > wf = v1WordFams(v1FvKey(scope, row.name));
            std::string base = mem.substr(0, mem.size() - 1);
            if (v1FvWhyType >= 0 && (v1FvWhyType == wsh || v1FvWhyType == iae))
              for (size_t k = 0; k != wf.size(); k++)
                {
                  if (wf[k].first < 0 || wf[k].first + 4 > (int)n) continue;
                  unsigned long long wv = 0;
                  memcpy(&wv, a + wf[k].first, 4);
                  std::vector<const char*> one(1, wf[k].second);
                  fprintf(f, "%s %s@%d int %s@%d=%s%s\n", scope.c_str(), row.name.c_str(), wf[k].first, base.c_str(), wf[k].first,
                          v1FvInt(a + wf[k].first, 4, true).c_str(), v1FamShowField(one, wv, 4, false).c_str());
                }
          }
      }
  }

static FILE *v1FvFile(void)
  {
    static FILE *f = NULL;
    static bool init = false;
    if (!init)
      { init = true; const char *p = getenv("INCURSION_FIELD_VALUES"); if (p) f = fopen(p, "a"); }
    return f;
  }

static bool v1FvOn(void) { return v1FvFile() != NULL; }

/* inc-cjos0 phase 8, D4 (growth cases): one line per script variable, "<owner>.<ident>" with its value (an rID
   variable by resource name), so a variable is observed by owner name and not through the segment's blob hash. */
void V1FvVariable(Module *mod, DebugInfo *d, int32 value)
  {
    FILE *f = v1FvFile();
    if (!f)
      return;
    const char *owner = "(module)";
    if (d->BType != GLOB_VAR)
      {
        Resource *ores = mod->__GetResource(d->xID);
        owner = ores ? mod->GetText(ores->Name) : "?";
      }
    char b[40];
    std::string val;
    const char *kn = "int";
    if (d->DataType == DT_RID)
      {
        Resource *res = value ? theGame->Get((rID)value) : NULL;
        kn = "rid";
        if (!value) val = "{null}";
        else if (res) val = (const char*)res->GetName(0);
        else { snprintf(b, sizeof(b), "rid:0x%08x", (unsigned)value); val = b; }
      }
    else
      { snprintf(b, sizeof(b), "%d", (int)value); val = b; }
    std::string on = owner;   /* the value file is space-separated: an owner name keeps no spaces */
    for (size_t i = 0; i != on.size(); i++) if (on[i] == ' ') on[i] = '_';
    { /* the variable's type byte, named by the family a `field-of Game.ScriptVariable` mark gives (dt): inc-cjos0 9f-pre P5a */
      std::vector<const char*> tf = v1FieldFams("Game.ScriptVariable", 0);
      std::string dn = tf.empty() ? std::string() : v1FamShowField(tf, (unsigned long long)(uint8)d->DataType, 1, false);
      if (dn.size() > 2) val += "[dt=" + dn.substr(1, dn.size() - 2) + "]";   /* "(DT_INT)" -> "[dt=DT_INT]" */
    }
    fprintf(f, "h128:t1/Game.ScriptVariable %s.%.31s %s %s\n", on.c_str(), d->Ident, kn, val.c_str());
    fflush(f);
  }

void V1FvRec(size_t start, uint8 type, uint32 handle)
  {
    FILE *f = v1FvFile();
    if (!f)
      return;
    const uint8 *p = (const uint8*)v1Out.p + start;
    size_t len = v1Out.len - start;
    char rec[40];
    snprintf(rec, sizeof(rec), "h%u:t%u", (unsigned)handle, (unsigned)type);
    size_t mi = 0;
    memset(v1FvRowLen, 0, sizeof(v1FvRowLen));
    { /* the record's type byte is a saved value with no table row: one line, named by the `field-of Envelope.Type` mark */
      std::vector<const char*> tf = v1FieldFams("Envelope.Type", 0);
      if (!tf.empty())
        fprintf(f, "%s Envelope Type uint Type=%u%s\n", rec, (unsigned)type, v1FamShowField(tf, type, 1, false).c_str());
    }
    if (len < 9 || !v1FvWalk(f, p + 9, len - 9, rec, NULL, mi) || mi != v1FvMembers.size())
      fprintf(f, "%s MALFORMED-RECORD x x\n", rec);
    fflush(f);
  }

/* -dump with INCURSION_FIELD_VALUES set: run the real writer over the loaded game into <out>, so the
   probe logs what each member holds after load. The caller names a path that is not the input. */
bool SaveV1_FieldValuesResave(const char *out)
  {
    String whyNot;
    if (!SaveV1_CanWrite(*theGame, whyNot))
      { fprintf(stderr, "incursion -dump: field-values re-save refused: %s\n", (const char*)whyNot); return false; }
    try
      {
        fileHeader fh;
        T1->OpenWrite(out);
        memset(&fh, 0, sizeof(fh));
        strcpy(fh.Version, SaveSchemaID());
        fh.Sig = SIGNATURE;
        fh.numGroups = 1;
        fh.Compression = SaveV1_Raw() ? 0 : 1;
        T1->FWrite(&fh, sizeof(fh));
        MainRegistry.SaveGroupV1(*T1, 0);
        T1->Close();
      }
    catch (int error_number)
      {
        fprintf(stderr, "incursion -dump: field-values re-save: %s\n", Lookup(FileErrors, error_number));
        return false;
      }
    return true;
  }
