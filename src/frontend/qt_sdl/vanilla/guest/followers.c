// The first Pokemon of the party walks behind the player. It is only a picture:
// the game doesn't know about it, so nobody can bump into it, talk to it, see
// it or save it. It goes where its player was, one tile behind, and is drawn
// along with the game's own characters. No random numbers, no save data, and
// no memory but our own.
#include "vp.h"
#include "followers.h"

typedef uint32_t MapObj;    // the game's MapObject, as words
enum { STATUS = 0, LOCAL_ID = 2, GRAPHICS = 4, POS = 28, JUMP = 31, OFFSET = 34, TERRAIN = 37 };
#define ST_USED (1u << 0)
#define ST_STILL (1u << 8)      // moves without walking, as on ice
#define ST_HIDE (1u << 9)
#define OBJECT_WORDS (0x128 / 4)
#define NO_PICTURE 0x2000       // the graphics ID of characters that can't be seen

typedef struct { int32_t x, y, z; } Vec;

// FieldSystem, as words
enum { FS_SAVE = 3, FS_LOCATION = 7, FS_OBJECTS = 14, FS_PLAYER = 15, FS_EFFECTS = 16 };

#define PlayerObject   ((const MapObj* (*)(const void* avatar))VP_FN(0x0205EB3C))
#define PlayerState    ((int (*)(const void* avatar))VP_FN(0x0205EB74))     // PlayerAvatar_GetPlayerState: 0 on foot
#define MaxObjects     ((int (*)(const void* man))VP_FN(0x02062824))
#define FirstObject    ((const MapObj* (*)(const void* man))VP_FN(0x02062878))
#define PartyOf        ((uint32_t* (*)(void* save))VP_FN(0x0207A268))       // SaveData_GetParty
#define MonValue       ((uint32_t (*)(void* mon, int what, void* out))VP_FN(0x02074470))
#define IsShiny        ((int (*)(void* mon))VP_FN(0x02075E0C))
enum { MON_SPECIES = 5, MON_IS_EGG = 76, MON_GENDER = 111, MON_FORM = 112, MON_HP = 163 };
#define FlushDrawing   ((void (*)(void))0x020B2628)                         // NNS_G3dGeFlushBuffer, ARM code
#define EffectShared   ((uint32_t* (*)(void* effects, uint32_t id))VP_FN(0x021DF55C))   // FieldEffectManager_GetRendererContext
#define DrawModel      ((void (*)(void* model, const Vec* at, const Vec* scale, const int32_t* turn))VP_FN(0x02073BA4))

#define ONE 4096                // a pixel
#define TILE (16 * ONE)
#define FAR (28 * ONE)          // how far behind the big ones are, or they would cover the player
#define JUMPED (24 * ONE)       // no step is this long: the player was put somewhere else
#define TRAIL 64                // a power of two. Points are at least a pixel apart, so this is 4 tiles
#define GROWN 6                 // drawn frames until it has its full size

typedef struct { Vec at; int32_t along; uint8_t dir; } Point;

typedef struct
{
    // where its player went
    Point trail[TRAIL];
    uint32_t points;            // since the trail began. The last TRAIL are there
    int32_t ground;             // the player's height without jumps
    uint16_t map;
    uint8_t reopened;           // the overworld closed since the last point
    uint8_t placed;             // the first point is where another player says it stands

    // the Pokemon
    Vec at;
    uint8_t dir, step, rest, grown;
    uint8_t back;               // it was out when the overworld closed, for a menu or a battle
    uint32_t key;               // that is or should be in video memory

    // its pictures, copied while the screen is blank
    volatile uint32_t loadKey;  // 0: nothing to load
    volatile uint8_t chunk, part, chunks;
    uint8_t size, frames;       // 0 if there is no picture
} Follower;

static FoBox box VP_SECTION(".vpshared");
static Follower followers[FO_SLOTS];
static const uint32_t* fieldNow;        // the game's FieldSystem, between its own work and the drawing
static uint32_t ownKey, partySum;
static uint8_t partySeen;
static volatile uint8_t bankOurs;

static int abs32(int v) { return v < 0 ? -v : v; }

// ---- pictures ------------------------------------------------------------
// Video memory bank D (128 KB) is normally free in the overworld. A few scenes
// use it, and so does everything wireless, the Underground included: the other
// processor runs its driver from there. The game keeps two lists of who has a
// bank, and we step back for anybody.

#define VRAMCNT_D (*(volatile uint8_t*)0x04000243)
#define BANK_D ((volatile uint32_t*)0x06860000)
#define BANK_LIST ((const volatile uint16_t*)0x021CCBA0)    // gGXState: a bit per bank for each of 13 uses
#define BANKS_LOCKED (*(const volatile uint32_t*)0x021CCFE8) // OSi_vramExclusive: a bit per bank for the wireless driver
#define D_OFF 0x00
#define D_LCDC 0x80
#define D_TEXTURE3 0x9B                 // the last quarter of the texture memory
#define SLOT_BYTES 0x10000

// The picture for the next frame is drawn from line 214 on, and must find the
// bank as a texture. The game's own work ends around line 210, and a part takes
// two lines.
#define LINE (*(volatile uint16_t*)0x04000006)
#define LAST_LINE 210
#define PARTS 4
#define PART_BYTES (FO_CHUNK / PARTS)

static int bankFree(void)
{
    int i;
    if (BANKS_LOCKED & 8) return 0;
    for (i = 0; i < 13; i++) if (BANK_LIST[i] & 8) return 0;
    return 1;
}

static void forgetPictures(void)
{
    int i;
    for (i = 0; i < FO_SLOTS; i++)
    {
        Follower* f = &followers[i];
        f->loadKey = f->key = 0;
        f->reopened = 1;
        if (f->grown == GROWN) f->back = 1;
        f->grown = 0;
    }
    box.want = 0;
}

static void releaseBank(void)
{
    if (bankOurs && bankFree()) VRAMCNT_D = D_OFF;
    bankOurs = 0;
    forgetPictures();
}

// Asks for the next part of what is missing, one follower after the other
static void ask(void)
{
    int i;
    for (i = 0; i < FO_SLOTS; i++)
    {
        const Follower* f = &followers[i];
        if (!f->loadKey || f->chunk >= f->chunks) continue;
        if (box.want == f->loadKey && box.wantChunk == f->chunk) return;
        box.want = 0;
        box.wantChunk = f->chunk;
        box.want = f->loadKey;
        return;
    }
    box.want = 0;
}

// While the screen is blank
static void onBlank(void)
{
    int i;
    ((void (*)(void))VP_FN(0x0200A858))();      // RenderOam_Transfer
    if (!bankFree()) { if (bankOurs) { bankOurs = 0; forgetPictures(); } return; }
    for (i = 0; i < FO_SLOTS; i++)
    {
        Follower* f = &followers[i];
        const uint32_t* from = (const uint32_t*)box.pixels;
        volatile uint32_t* to;
        int n;
        if (!f->loadKey || f->chunk >= f->chunks || box.key != f->loadKey || box.chunk != f->chunk) continue;
        f->size = (uint8_t)box.size;
        f->frames = (uint8_t)box.frames;
        if (!box.size) { f->chunk = f->chunks; break; }
        f->chunks = box.size == 64 ? FO_FRAMES : FO_FRAMES / 4;
        if (LINE < 192 || LINE > LAST_LINE) return;     // the next time, then
        from += f->part * PART_BYTES / 4;
        to = BANK_D + (i * SLOT_BYTES + f->chunk * FO_CHUNK + f->part * PART_BYTES) / 4;
        VRAMCNT_D = D_LCDC;
        for (n = 0; n < PART_BYTES / 4; n += 8)
        {
            to[n] = from[n]; to[n + 1] = from[n + 1]; to[n + 2] = from[n + 2]; to[n + 3] = from[n + 3];
            to[n + 4] = from[n + 4]; to[n + 5] = from[n + 5]; to[n + 6] = from[n + 6]; to[n + 7] = from[n + 7];
        }
        VRAMCNT_D = D_TEXTURE3;
        bankOurs = 1;
        if (++f->part == PARTS) { f->part = 0; f->chunk++; }
        break;
    }
    ask();
}
VP_CALL(0x021D0D8E, 5, 0x0200A858, onBlank);                // in fieldmap

// The overworld closes, and whatever comes next may count on the bank being off
static void onLeave(void* callback, void* arg)
{
    ((void (*)(void*, void*))VP_FN(0x02017798))(callback, arg);     // SetVBlankCallback
    releaseBank();
    fieldNow = 0;
}
VP_CALL(0x021D1124, 5, 0x02017798, onLeave);                // in FieldMap_Exit

static void load(Follower* f, uint32_t key)
{
    f->loadKey = 0;             // in this order: onBlank may come in between
    f->chunk = f->part = 0;
    f->chunks = 1;              // until we know its size
    f->size = 0;
    f->key = key;
    f->loadKey = key;
}

static int loaded(const Follower* f) { return f->key && f->loadKey == f->key && f->chunk >= f->chunks && f->size; }

// ---- where it goes -------------------------------------------------------

static Point* point(Follower* f, uint32_t n) { return &f->trail[n % TRAIL]; }

static void beginTrail(Follower* f, const Vec* at, int dir)
{
    Point* p = point(f, 0);
    p->at = *at;
    p->along = 0;
    p->dir = (uint8_t)dir;
    f->points = 1;
    f->placed = 0;
}

static int length(int dx, int dz)       // near enough: nobody walks far off a straight line
{
    dx = abs32(dx);
    dz = abs32(dz);
    return dx > dz ? dx + dz / 2 : dz + dx / 2;
}

static int direction(int dx, int dz)
{
    return abs32(dx) > abs32(dz) ? (dx < 0 ? 2 : 3) : (dz < 0 ? 0 : 1);
}

// The player's place in this frame, jumps included
static void extend(Follower* f, const MapObj* o, int map)
{
    const Vec* pos = (const Vec*)&o[POS];
    const Point* last = point(f, f->points - 1);
    Vec at;
    int d;

    at.x = pos->x;
    at.y = pos->y + (int32_t)o[JUMP + 1] + (int32_t)o[TERRAIN + 1];
    at.z = pos->z;
    if (!f->points) { f->map = (uint16_t)map; f->ground = pos->y; f->reopened = 0; beginTrail(f, &at, 1); return; }
    d = length(at.x - last->at.x, at.z - last->at.z);
    // A door, a warp, or a lift: start again from here
    if (d > JUMPED || (d < ONE && abs32(pos->y - f->ground) > 4 * ONE) || (f->map != map && (f->reopened || d > TILE)))
    {
        f->back = f->reopened = 0;
        f->map = (uint16_t)map;
        f->ground = pos->y;
        beginTrail(f, &at, 1);
        return;
    }
    f->map = (uint16_t)map;
    f->reopened = 0;
    if (d < ONE) return;
    {
        const int along = last->along + d, dir = direction(at.x - last->at.x, at.z - last->at.z);
        Point* p = point(f, f->points++);
        p->at = at;
        p->along = along;
        p->dir = (uint8_t)dir;
        f->ground = pos->y;
    }
}

// One tile behind on the trail, or a bit more. False if it isn't that long yet
static int behind(const Follower* f, Vec* at, int* dir)
{
    const uint32_t have = f->points < TRAIL ? f->points : TRAIL;
    uint32_t i;
    int target;
    if (!f->points) return 0;
    target = f->trail[(f->points - 1) % TRAIL].along - (f->size == 64 ? FAR : TILE);
    if (target < 0 && f->placed) target = 0;
    for (i = 1; i < have; i++)
    {
        const Point* b = &f->trail[(f->points - i) % TRAIL];
        const Point* a = &f->trail[(f->points - i - 1) % TRAIL];
        int part, whole;
        if (a->along > target) continue;
        part = (target - a->along) >> 4;
        whole = (b->along - a->along) >> 4;
        at->x = a->at.x + (b->at.x - a->at.x) / 16 * part / whole * 16;
        at->y = a->at.y + (b->at.y - a->at.y) / 16 * part / whole * 16;
        at->z = a->at.z + (b->at.z - a->at.z) / 16 * part / whole * 16;
        *dir = b->dir;
        return 1;
    }
    return 0;
}

// Somebody else stands there
static int taken(const uint32_t* fs, const Vec* at, const MapObj* owner)
{
    const void* man = (const void*)fs[FS_OBJECTS];
    const MapObj* o = FirstObject(man);
    int n = MaxObjects(man);
    for (; n > 0; n--, o += OBJECT_WORDS)
    {
        const Vec* p = (const Vec*)&o[POS];
        if (!(o[STATUS] & ST_USED) || (o[STATUS] & ST_HIDE) || o == owner || o[GRAPHICS] == NO_PICTURE) continue;
        if (o[LOCAL_ID] >= VP_LOCALID_FIRST && o[LOCAL_ID] <= VP_LOCALID_LAST) continue;
        if (abs32(p->x - at->x) < 11 * ONE && abs32(p->z - at->z) < 11 * ONE && abs32(p->y - at->y) < TILE) return 1;
    }
    return 0;
}

// ---- which Pokemon -------------------------------------------------------

// The game's Party: a limit, a count, and up to 6 Pokemon. Each starts with its
// personality and the checksum of what it is, and has its HP further on
#define MON_WORDS (0xEC / 4)
#define MON_HP_WORD (0x8E / 4)

static uint32_t firstAble(uint32_t* party)
{
    const uint32_t count = party[1];
    uint32_t i;
    for (i = 0; i < count && i < 6; i++)
    {
        void* mon = party + 2 + i * MON_WORDS;
        uint32_t species;
        if (MonValue(mon, MON_IS_EGG, 0) || !MonValue(mon, MON_HP, 0)) continue;
        species = MonValue(mon, MON_SPECIES, 0);
        if (!species || species > 493) continue;
        return species | (MonValue(mon, MON_FORM, 0) & 0xFF) << 16 | (MonValue(mon, MON_GENDER, 0) == 1 ? FO_FEMALE : 0)
            | (IsShiny(mon) ? FO_SHINY : 0);
    }
    return 0;
}

// The game takes a while to decode a Pokemon, so only look again after a change
static void lookAtParty(void* save)
{
    uint32_t* party = PartyOf(save);
    uint32_t sum = party[1], i;
    for (i = 0; i < 6; i++)
    {
        const uint32_t* mon = party + 2 + i * MON_WORDS;
        if (i < party[1]) sum = ((sum * 33 ^ mon[0]) * 33 ^ mon[1]) * 33 ^ mon[MON_HP_WORD];
    }
    if (sum == partySum && partySeen) return;
    partySum = sum;
    partySeen = 1;
    ownKey = firstAble(party);
}

// Places where nothing can follow: the Underground, wireless rooms, the Distortion
// World, and the gyms of Canalave and Sunyshore, where the floor itself moves
static int isPlace(int map)
{
    return !(map <= 2 || map == 332 || map == 333 || map == 466 || map == 35 || (map >= 154 && map <= 156) || (map >= 573 && map <= 583));
}

// ---- drawing -------------------------------------------------------------

#define GX(reg) (*(volatile uint32_t*)(0x04000400 + (reg) * 4))
enum { GX_MTX_MODE = 0x10, GX_MTX_LOAD_4x3 = 0x17, GX_MTX_SCALE = 0x1B, GX_NORMAL = 0x21, GX_TEXCOORD = 0x22, GX_VTX_16 = 0x23,
    GX_DIF_AMB = 0x30, GX_SPE_EMI = 0x31, GX_POLYGON = 0x29, GX_TEXIMAGE = 0x2A, GX_BEGIN = 0x40, GX_END = 0x41 };

// NNS_G3dGlb, where the game keeps the camera and the light of the moment
#define GLB(offset) ((const int32_t*)(0x021C5A8C + (offset)))
#define GLB_CAMERA GLB(76)
#define GLB_DIF_AMB ((uint32_t)*GLB(148))
#define GLB_SPE_EMI ((uint32_t)*GLB(152))
#define GLB_POLYGON ((uint32_t)*GLB(156))

static int32_t mul(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 12); }

static void drawPicture(const Follower* f, int slot)
{
    const int32_t* m = GLB_CAMERA;
    const int size = f->size, frame = f->frames == FO_FRAMES ? f->dir * 2 + f->step : f->step;
    const int scale = f->grown * (16 * ONE) / GROWN;
    const uint32_t address = 0x60000 + (uint32_t)slot * SLOT_BYTES + (uint32_t)(frame * size * size * 2);
    Vec v = f->at;
    int i;

    v.z += 6 * ONE;             // as the game does for its characters
    GX(GX_MTX_MODE) = 2;
    for (i = 0; i < 9; i++) GX(GX_MTX_LOAD_4x3) = i % 4 ? 0 : ONE;
    for (i = 0; i < 3; i++)
        GX(GX_MTX_LOAD_4x3) = (uint32_t)(mul(v.x, m[i]) + mul(v.y, m[3 + i]) + mul(v.z, m[6 + i]) + m[9 + i]);
    for (i = 0; i < 3; i++) GX(GX_MTX_SCALE) = (uint32_t)scale;
    GX(GX_DIF_AMB) = GLB_DIF_AMB;
    GX(GX_SPE_EMI) = GLB_SPE_EMI;
    GX(GX_POLYGON) = GLB_POLYGON | 1;
    GX(GX_TEXIMAGE) = address >> 3 | (size == 64 ? 3u << 20 | 3u << 23 : 2u << 20 | 2u << 23) | 7u << 26;
    GX(GX_BEGIN) = 1;
    GX(GX_NORMAL) = 0x1FF00000;
    for (i = 0; i < 4; i++)
    {
        const int right = i == 1 || i == 2, up = i >= 2;
        // whole pixels are too big for a coordinate, so 1/16 of them: see the scale
        const int x = (right ? size : -size) / 2, y = up ? size : 0;
        GX(GX_TEXCOORD) = (uint32_t)((right ? size : 0) << 4) | (uint32_t)((up ? 0 : size) << 4) << 16;
        GX(GX_VTX_16) = (uint32_t)(x * (ONE / 16) & 0xFFFF) | (uint32_t)(y * (ONE / 16)) << 16;
        GX(GX_VTX_16) = 0;
    }
    GX(GX_END) = 0;
}

// The same shadow as the game draws under everybody (ov5_021F1670)
static void drawShadow(const uint32_t* fs, const Follower* f)
{
    static const int32_t straight[9] = { ONE, 0, 0, 0, ONE, 0, 0, 0, ONE };
    uint32_t* shared = EffectShared((void*)fs[FS_EFFECTS], 0);
    Vec at = { f->at.x - ONE / 2, f->at.y - 4 * ONE, f->at.z + ONE };
    if (shared) DrawModel(shared + 0x64 / 4, &at, (const Vec*)(shared + 0x14 / 4), straight);
}

// ---- every frame ---------------------------------------------------------

static void follow(const uint32_t* fs, int slot, const MapObj* owner, uint32_t key, const FoPlace* rest)
{
    Follower* f = &followers[slot];
    const int map = *(const int*)fs[FS_LOCATION];
    Vec at = f->at;
    int dir = f->dir, show = 0;

    // A lift carries its player up and away without moving them
    if (owner && (abs32((int32_t)owner[OFFSET]) > TILE / 2 || abs32((int32_t)owner[OFFSET + 1]) > TILE / 2
        || abs32((int32_t)owner[OFFSET + 2]) > TILE / 2)) owner = 0;
    if (owner && key && !(owner[STATUS] & ST_HIDE))
    {
        extend(f, owner, map);
        if (rest && (rest->flags & FO_AT_REST) && f->points == 1)
        {
            // Another player who was here before we came: it stands where they say
            const Point p = f->trail[0];
            Vec from = { p.at.x + rest->dx * ONE, p.at.y + rest->dy * ONE, p.at.z + rest->dz * ONE };
            beginTrail(f, &from, rest->dir & 3);
            f->trail[1].at = p.at;
            f->trail[1].along = (abs32(rest->dx) + abs32(rest->dz) + 1) * ONE;
            f->trail[1].dir = rest->dir & 3;
            f->points = 2;
            f->placed = 1;
        }
        show = behind(f, &at, &dir) && !taken(fs, &at, owner);
    }
    else { f->points = 0; f->back = 0; }

    // A different one comes when this one is gone
    if (f->points && key != f->key && !f->grown) load(f, key);
    if (key != f->key || !loaded(f)) show = 0;

    if (show)
    {
        const int moved = length(at.x - f->at.x, at.z - f->at.z);
        if (moved > 0) f->rest = 0;
        else if (f->rest < 255) f->rest++;
        f->at = at;
        f->dir = (uint8_t)dir;
        // Two steps for each tile. At rest it steps on the spot, more slowly
        if (moved > 0 && !(owner[STATUS] & ST_STILL)) f->step = (uint8_t)(((at.x ^ at.z) >> 15) & 1);
        else if (moved <= 0 && f->rest % 8 == 7) f->step ^= 1;
        if (f->back) f->grown = GROWN;
        else if (f->grown < GROWN) f->grown++;
        f->back = 0;
    }
    else if (f->grown) f->grown--;
}

static const MapObj* findObject(const uint32_t* fs, uint32_t id)
{
    const MapObj* o = FirstObject((const void*)fs[FS_OBJECTS]);
    int n = MaxObjects((const void*)fs[FS_OBJECTS]);
    for (; id && n > 0; n--, o += OBJECT_WORDS)
        if ((o[STATUS] & ST_USED) && o[LOCAL_ID] == id) return o;
    return 0;
}

// What the other players should know about ours
static void report(void)
{
    Follower* f = &followers[0];
    FoPlace own = { 0 };
    own.key = ownKey;
    if (f->points) own.flags = FO_THERE;
    if (f->points > 1 && f->grown == GROWN && f->rest > 2)
    {
        const Vec* player = &point(f, f->points - 1)->at;
        own.flags |= FO_AT_REST;
        own.dx = (int8_t)((f->at.x - player->x) / ONE);
        own.dy = (int8_t)((f->at.y - player->y) / ONE);
        own.dz = (int8_t)((f->at.z - player->z) / ONE);
        own.dir = f->dir;
    }
    box.own = own;
}

static void onDraw(void)
{
    const uint32_t* fs = fieldNow;
    int i, place, onFoot;
    ((void (*)(void))VP_FN(0x02020C08))();      // BillboardLists_Draw
    if (!fs) return;
    fieldNow = 0;
    if (!fs[FS_OBJECTS] || !fs[FS_PLAYER] || !fs[FS_LOCATION]) return;

    lookAtParty((void*)fs[FS_SAVE]);
    place = isPlace(*(const int*)fs[FS_LOCATION]);
    onFoot = PlayerState((const void*)fs[FS_PLAYER]) == 0;
    follow(fs, 0, place && onFoot ? PlayerObject((const void*)fs[FS_PLAYER]) : 0, ownKey, 0);
    follow(fs, 1, place && (box.other.flags & FO_THERE) ? findObject(fs, box.otherId) : 0, box.other.key, &box.other);
    report();

    box.drawn = 0;
    for (i = 0; i < FO_SLOTS; i++)
    {
        const Follower* f = &followers[i];
        if (!f->grown || !loaded(f)) continue;
        box.drawn |= 1u << i;
        if (f->grown > GROWN / 2) drawShadow(fs, f);
    }
    if (!box.drawn || !bankOurs || !bankFree()) { box.drawn = 0; return; }
    FlushDrawing();
    for (i = 0; i < FO_SLOTS; i++)
        if (box.drawn & (1u << i)) drawPicture(&followers[i], i);
}
VP_CALL(0x021D16A4, 5, 0x02020C08, onDraw);                 // in ov5_021D15F4

static void field(void* fieldSystem) { fieldNow = fieldSystem; }

VP_FEATURE(VP_ID_FOLLOWERS, &box, sizeof(box), 0, 0, field);
