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
#define PartyOf        ((void* (*)(void* save))VP_FN(0x0207A268))           // SaveData_GetParty
#define PartyCount     ((int (*)(const void* party))VP_FN(0x0207A0F8))
#define PartyMember    ((void* (*)(void* party, int slot))VP_FN(0x0207A0FC))
#define MonValue       ((uint32_t (*)(void* mon, int what, void* out))VP_FN(0x02074470))
#define IsShiny        ((int (*)(void* mon))VP_FN(0x02075E0C))
enum { MON_SPECIES = 5, MON_IS_EGG = 76, MON_GENDER = 111, MON_FORM = 112, MON_HP = 163 };
#define FlushDrawing   ((void (*)(void))0x020B2628)                         // NNS_G3dGeFlushBuffer, ARM code
#define EffectShared   ((uint32_t* (*)(void* effects, uint32_t id))VP_FN(0x021DF55C))   // FieldEffectManager_GetRendererContext
#define DrawModel      ((void (*)(void* model, const Vec* at, const Vec* scale, const int32_t* turn))VP_FN(0x02073BA4))

#define ONE 4096                // a pixel
#define TILE (16 * ONE)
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

    // the Pokemon
    Vec at;
    uint8_t dir, step, rest, grown;
    uint8_t back;               // it was out when the overworld closed, for a menu or a battle
    uint32_t key;               // that is or should be in video memory

    // its pictures, copied while the screen is blank
    volatile uint32_t loadKey;  // 0: nothing to load
    volatile uint8_t chunk, chunks;
    uint8_t size, frames;       // 0 if there is no picture
} Follower;

static FoBox box VP_SECTION(".vpshared");
static Follower followers[FO_SLOTS];
static const uint32_t* fieldNow;        // the game's FieldSystem, between its own work and the drawing
static uint32_t ticks;
static volatile uint8_t bankOurs;

static int abs32(int v) { return v < 0 ? -v : v; }

// ---- pictures ------------------------------------------------------------
// Video memory bank D (128 KB) is free in the overworld: it is used for
// pictures of the overworld by some other parts of the game and by a few
// scenes. The game's own list says who has it, and we step back for anybody.

#define VRAMCNT_D (*(volatile uint8_t*)0x04000243)
#define BANK_D ((volatile uint32_t*)0x06860000)
#define BANK_LIST ((const volatile uint16_t*)0x021CCBA0)    // gGXState: a bit per bank for each of 13 uses
#define D_OFF 0x00
#define D_LCDC 0x80
#define D_TEXTURE3 0x9B                 // the last quarter of the texture memory
#define SLOT_BYTES 0x10000

static int bankFree(void)
{
    int i;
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
        to = BANK_D + (i * SLOT_BYTES + f->chunk * FO_CHUNK) / 4;
        VRAMCNT_D = D_LCDC;
        for (n = 0; n < FO_CHUNK / 4; n += 8)
        {
            to[n] = from[n]; to[n + 1] = from[n + 1]; to[n + 2] = from[n + 2]; to[n + 3] = from[n + 3];
            to[n + 4] = from[n + 4]; to[n + 5] = from[n + 5]; to[n + 6] = from[n + 6]; to[n + 7] = from[n + 7];
        }
        VRAMCNT_D = D_TEXTURE3;
        bankOurs = 1;
        f->chunk++;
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
    f->chunk = 0;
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
    if (!f->points) { f->map = (uint16_t)map; f->ground = pos->y; beginTrail(f, &at, 1); return; }
    d = length(at.x - last->at.x, at.z - last->at.z);
    // A door, a warp, or a lift: start again from here
    if (d > JUMPED || (d < ONE && abs32(pos->y - f->ground) > 4 * ONE) || (f->map != map && d > TILE))
    {
        f->back = 0;
        f->map = (uint16_t)map;
        f->ground = pos->y;
        beginTrail(f, &at, 1);
        return;
    }
    f->map = (uint16_t)map;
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

// One tile behind on the trail. False if it isn't that long yet
static int behind(const Follower* f, Vec* at, int* dir)
{
    const uint32_t have = f->points < TRAIL ? f->points : TRAIL;
    uint32_t i;
    int target;
    if (!f->points) return 0;
    target = f->trail[(f->points - 1) % TRAIL].along - TILE;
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

static uint32_t firstAble(void* save)
{
    void* party = PartyOf(save);
    const int count = PartyCount(party);
    int i;
    for (i = 0; i < count && i < 6; i++)
    {
        void* mon = PartyMember(party, i);
        uint32_t species, form;
        if (MonValue(mon, MON_IS_EGG, 0) || !MonValue(mon, MON_HP, 0)) continue;
        species = MonValue(mon, MON_SPECIES, 0);
        form = MonValue(mon, MON_FORM, 0);
        if (!species || species > 493) continue;
        return species | (form & 0xFF) << 16 | (MonValue(mon, MON_GENDER, 0) == 1 ? FO_FEMALE : 0)
            | (IsShiny(mon) ? FO_SHINY : 0);
    }
    return 0;
}

// Places where nothing can follow: the Underground, wireless rooms and the Distortion World
static int isPlace(int map)
{
    return !(map <= 2 || map == 332 || map == 333 || map == 466 || (map >= 573 && map <= 583));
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
            f->trail[1].along = TILE;
            f->trail[1].dir = rest->dir & 3;
            f->points = 2;
        }
        show = behind(f, &at, &dir) && !taken(fs, &at, owner);
    }
    else { f->points = 0; f->back = 0; }

    // A different one comes when this one is gone
    if (key && key != f->key && !f->grown) load(f, key);
    if (key != f->key || !loaded(f)) show = 0;

    if (show)
    {
        const int moved = length(at.x - f->at.x, at.z - f->at.z);
        if (moved > 0) f->rest = 0;
        else if (f->rest < 255) f->rest++;
        f->at = at;
        f->dir = (uint8_t)dir;
        // Two steps for each tile. At rest it steps on the spot, more slowly
        if (moved > 0) f->step = (uint8_t)(((at.x ^ at.z) >> 15) & 1);
        else if (f->rest % 8 == 7) f->step ^= 1;
        if (f->back) f->grown = GROWN;
        else if (f->grown < GROWN) f->grown++;
        f->back = 0;
    }
    else if (f->grown) f->grown--;
}

static void onDraw(void)
{
    const uint32_t* fs = fieldNow;
    int i;
    ((void (*)(void))VP_FN(0x02020C08))();      // BillboardLists_Draw
    if (!fs) return;
    fieldNow = 0;
    if (!fs[FS_OBJECTS] || !fs[FS_PLAYER] || !fs[FS_LOCATION]) return;
    {
        const MapObj* me = PlayerObject((const void*)fs[FS_PLAYER]);
        const MapObj* friend = 0;
        const int place = isPlace(*(const int*)fs[FS_LOCATION]);
        static uint32_t key;
        Follower* f = &followers[0];

        if (ticks++ % 8 == 0) key = firstAble((void*)fs[FS_SAVE]);
        follow(fs, 0, place && PlayerState((const void*)fs[FS_PLAYER]) == 0 ? me : 0, key, 0);

        if (box.otherId && place)
        {
            const MapObj* o = FirstObject((const void*)fs[FS_OBJECTS]);
            int n = MaxObjects((const void*)fs[FS_OBJECTS]);
            for (; n > 0; n--, o += OBJECT_WORDS)
                if ((o[STATUS] & ST_USED) && o[LOCAL_ID] == box.otherId) { friend = o; break; }
        }
        follow(fs, 1, box.other.flags & FO_THERE ? friend : 0, box.other.key, &box.other);

        {
            const Point* p = point(f, f->points - 1);
            FoPlace own = { 0 };
            own.key = key;
            if (f->points) own.flags = FO_THERE;
            if (f->points > 1 && f->grown == GROWN && f->rest > 2)
            {
                own.flags |= FO_AT_REST;
                own.dx = (int8_t)((f->at.x - p->at.x) / ONE);
                own.dy = (int8_t)((f->at.y - p->at.y) / ONE);
                own.dz = (int8_t)((f->at.z - p->at.z) / ONE);
                own.dir = f->dir;
            }
            box.own = own;
        }
    }
    for (i = 0; i < FO_SLOTS; i++)
        if (followers[i].grown > GROWN / 2 && loaded(&followers[i])) drawShadow(fs, &followers[i]);
    FlushDrawing();
    for (i = 0; i < FO_SLOTS; i++)
        if (followers[i].grown && loaded(&followers[i])) drawPicture(&followers[i], i);
}
VP_CALL(0x021D16A4, 5, 0x02020C08, onDraw);                 // in ov5_021D15F4

static void field(void* fieldSystem) { fieldNow = fieldSystem; }

VP_FEATURE(VP_ID_FOLLOWERS, &box, sizeof(box), 0, 0, field);
