// Shows the other players in the overworld. Each game reports every movement
// that its own player makes, and the others repeat it on a character that
// nobody can bump into, talk to or save.
#include "vp.h"
#include "multiplayer.h"

typedef uint32_t MapObj;    // the game's MapObject, as words
enum { STATUS = 0, LOCAL_ID = 2, GRAPHICS = 4, FACING = 10, X_PREV = 22, Y_PREV = 23, Z_PREV = 24,
    X = 25, Y = 26, Z = 27, ANIM = 40, ACTION = 41, STEP = 42 };

// MapObject.status
#define ST_USED        (1u << 0)
#define ST_ACTION      (1u << 4)
#define ST_ACTION_DONE (1u << 5)
#define ST_LOCK_DIR    (1u << 7)
#define ST_PAUSE_ANIM  (1u << 8)
#define ST_HIDE        (1u << 9)
#define ST_PERSISTENT  (1u << 10)
#define ST_13          (1u << 13)

#define AddMapObject      ((MapObj* (*)(void* man, int x, int z, int dir, int graphics, int movement, int map))VP_FN(0x020619DC))
#define DeleteMapObject   ((void (*)(MapObj*))VP_FN(0x02061AF4))
#define SetPosDir         ((void (*)(MapObj*, int x, int y, int z, int dir))VP_FN(0x02063340))
#define SetAction         ((void (*)(MapObj*, int action))VP_FN(0x02065638))   // LocalMapObj_SetAnimationCode
#define ActionFinished    ((int (*)(const MapObj*))VP_FN(0x02065684))          // LocalMapObj_CheckAnimationFinished
#define SetSolid          ((void (*)(MapObj*, int))VP_FN(0x02062D80))
#define SetIgnored        ((void (*)(MapObj*, int))VP_FN(0x02062DB4))
#define SetDynamicHeight  ((void (*)(MapObj*, int))VP_FN(0x02062F90))
#define SetOnBridge       ((void (*)(MapObj*, int))VP_FN(0x02062F14))
#define IsOnBridge        ((int (*)(const MapObj*))VP_FN(0x02062F30))
#define PlayerObject      ((MapObj* (*)(void* avatar))VP_FN(0x0205EB3C))
#define MatrixOf          ((int (*)(int map))VP_FN(0x0203A060))                // MapHeader_GetMapMatrixID
#define WirelessOn        ((int (*)(void))VP_FN(0x02036780))                   // CommManager_IsInitialized
// overlay 5, which holds the code that calls us
#define SetGraphics       ((void (*)(MapObj*, int, void*, void*))VP_FN(0x021EE3FC))
#define FreeGraphics      ((void (*)(void* man, int graphics, MapObj*))VP_FN(0x021EDBC4))
#define SurfBegin         ((void* (*)(MapObj*, int, int, int dir, int sync))VP_FN(0x021F261C))
#define EndEffect         ((void (*)(void*))VP_FN(0x021DF74C))

#define NEAR 14             // tiles: a little more than the screen shows
#define FAR 18
#define TEXTURE_ROOM 0x3000 // the most that one player's picture needs (walking; the others are smaller)
#define TEXTURE_PAUSE 8     // frames between two of them, as they load a bit later
#define START_DELAY 3       // frames, so that uneven delivery doesn't make them stop and go
#define SETTLE 12           // frames of standing in the wrong place before they're moved

typedef struct
{
    MapObj* obj;
    void* man;              // the game's list that obj is in
    void* mount;            // the Pokemon under a surfing player
    uint32_t done;          // steps repeated so far
    uint16_t graphics;
    uint8_t wait, wrong;
} Ghost;

static MpBox box VP_SECTION(".vpshared");
static Ghost ghosts[MP_PLAYERS];
static uint32_t sinceField, texturePause;
static struct { int16_t x, z; uint8_t action, step, valid, tiles; } last;   // tiles moved in this action

static int isSurf(int graphics) { return graphics == 178 || graphics == 179; }

// The pictures of the player that know the walking movements. The others belong
// to fishing, saving and so on: with those, a movement would crash the game.
static int canMove(int graphics)
{
    return graphics == 0 || graphics == 97 || graphics == 21 || graphics == 98 || isSurf(graphics);
}

static int isPlayerGraphics(int graphics)
{
    return canMove(graphics) || graphics == 188 || graphics == 189 || (graphics >= 196 && graphics <= 201);
}

static int isMove(int action)
{
    return (action >= 4 && action < 60) || (action >= 76 && action < 100);
}

// Steps on the spot
static int isBump(int action) { return action >= 24 && action < 40; }

// How many tiles it goes. Down a ledge it is two, one after the other
static int tilesOf(int action)
{
    return (action >= 56 && action < 60) ? 2 : (action == 94 || action == 95) ? 3 : 1;
}

static int spaceOf(int map)
{
    int matrix;
    if (map <= 2 || map == 332 || map == 333 || map == 466 || (map >= 573 && map <= 583)) return MP_NOWHERE;
    matrix = MatrixOf(map);
    return matrix == 0 ? MP_OVERWORLD : matrix == 240 ? MP_MARSH : MP_SAME_MAP;
}

static int samePlace(int map, int space)
{
    return space != MP_NOWHERE && space == box.own.state.space
        && (space != MP_SAME_MAP || map == box.own.state.map);
}

// ---- our own player ----

static void report(const uint32_t* field)
{
    const MapObj* me = PlayerObject((void*)field[15]);
    MpState* s = &box.own.state;
    const uint32_t st = me[STATUS];
    const int map = *(const int*)field[7], action = (int)me[ACTION], step = (int)me[STEP];
    const int x = (int)me[X], z = (int)me[Z];
    const int moved = last.valid && (x != last.x || z != last.z);
    int started;

    box.writing = 1;
    __asm__ volatile("" ::: "memory");
    if (s->map != map || s->space == MP_NOWHERE) s->space = (uint8_t)spaceOf(map);
    s->map = (uint16_t)map;
    s->graphics = (uint16_t)me[GRAPHICS];
    s->dir = (uint8_t)me[FACING];
    s->anim = (uint8_t)me[ANIM];
    s->flags = (uint8_t)((st & ST_HIDE ? MP_HIDDEN : 0) | (IsOnBridge(me) ? MP_BRIDGE : 0)
        | (st & ST_LOCK_DIR ? MP_LOCK_DIR : 0) | (st & ST_PAUSE_ANIM ? MP_PAUSE_ANIM : 0));

    // A movement is normally seen just before its first step
    started = (st & ST_ACTION) && !(st & ST_ACTION_DONE) && isMove(action)
        && (!last.valid || action != last.action || step < last.step
            // the same again, seen late both times. After step 0 the position changes in any case
            || (step == last.step && moved && last.tiles >= tilesOf(action)));
    if (started)
    {
        MpStep* m = &box.own.steps[box.own.stepCount % MP_STEPS];
        const int late = step > 0 && !(action >= 24 && action < 52);
        m->map = (uint16_t)map;
        m->space = s->space;
        m->graphics = s->graphics;
        m->action = (uint8_t)action;
        m->x = (int16_t)(late ? me[X_PREV] : me[X]);
        m->y = (int16_t)(late ? me[Y_PREV] : me[Y]);
        m->z = (int16_t)(late ? me[Z_PREV] : me[Z]);
        box.own.stepCount++;
        last.tiles = (uint8_t)late;
    }
    else if (moved) last.tiles++;
    last.valid = (st & ST_ACTION) && !(st & ST_ACTION_DONE);
    last.action = (uint8_t)action;
    last.step = (uint8_t)step;
    last.x = (int16_t)x;
    last.z = (int16_t)z;

    s->x = (int16_t)x;
    s->y = (int16_t)me[Y];
    s->z = (int16_t)z;
    __asm__ volatile("" ::: "memory");
    box.writing = 0;
}

// ---- the others ----

static int localId(int n) { return VP_LOCALID_FIRST + n; }

// The game deletes all characters on a warp, and its list may be a new one
static int alive(const Ghost* g, int n, const void* man)
{
    return g->obj && g->man == man && (g->obj[STATUS] & ST_USED) && g->obj[LOCAL_ID] == (uint32_t)localId(n);
}

static void removeGhost(Ghost* g)
{
    if (g->mount) EndEffect(g->mount);
    DeleteMapObject(g->obj);
    FreeGraphics(g->man, g->graphics, 0);
    g->obj = 0;
    g->mount = 0;
}

// Never take the last texture memory: the map's own people need it. The game
// itself doesn't check, and would show them black.
static int roomForGraphics(void)
{
    typedef uint32_t (*Alloc)(uint32_t size, int compressed, uint32_t option);
    typedef int (*Free)(uint32_t);
    uint32_t key;
    if (texturePause) return 0;
    key = (*(Alloc*)0x02100DEC)(TEXTURE_ROOM, 0, 0);    // NNS_GfdDefaultFuncAllocTexVram
    if (!key) return 0;
    (*(Free*)0x02100DF0)(key);                          // NNS_GfdDefaultFuncFreeTexVram
    texturePause = TEXTURE_PAUSE;
    return 1;
}

static void spawn(Ghost* g, int n, void* man, const MpState* s)
{
    const uint32_t* list = man;
    MapObj* o;
    const int graphics = isPlayerGraphics(s->graphics) ? s->graphics : 0;

    if ((int)list[2] + 6 > (int)list[1] || !roomForGraphics()) return;  // leave room for the map's own people
    o = AddMapObject(man, s->x, s->z, s->dir & 3, graphics, 0, 1);
    if (!o) return;
    o[LOCAL_ID] = (uint32_t)localId(n);
    o[STATUS] = (o[STATUS] | ST_PERSISTENT | ST_13) & ~(ST_LOCK_DIR | ST_PAUSE_ANIM);
    SetSolid(o, 0);
    SetIgnored(o, 1);
    SetDynamicHeight(o, 1);
    SetPosDir(o, s->x, s->y, s->z, s->dir & 3);
    SetOnBridge(o, (s->flags & MP_BRIDGE) != 0);
    g->obj = o;
    g->man = man;
    g->graphics = (uint16_t)graphics;
    g->mount = 0;
    g->wait = START_DELAY;
    g->wrong = 0;
}

static int distance(const MpState* s)
{
    int dx = s->x - box.own.state.x, dz = s->z - box.own.state.z;
    if (dx < 0) dx = -dx;
    if (dz < 0) dz = -dz;
    return dx > dz ? dx : dz;
}

// False if it takes another frame
static int wear(Ghost* g, int graphics)
{
    if (graphics == g->graphics || !isPlayerGraphics(graphics)) return 1;
    if (isSurf(graphics) != isSurf(g->graphics)) { removeGhost(g); return 0; }
    if (!roomForGraphics()) return 1;       // stay as they are
    g->obj[ANIM] = 0;
    SetGraphics(g->obj, graphics, 0, 0);
    g->graphics = (uint16_t)graphics;
    return 0;
}

static void follow(Ghost* g, const MpPlayer* p)
{
    const MpState* s = &p->state;
    MapObj* o = g->obj;
    uint32_t st;

    if (isSurf(g->graphics) && !g->mount) g->mount = SurfBegin(o, 0, 0, (int)o[FACING], 1);
    // Bumping into a wall is long, and nobody needs to see its end once they walk on
    if (!ActionFinished(o) && !(isBump((int)o[ACTION]) && g->done != p->stepCount)) { g->wait = 0; return; }

    if (p->stepCount - g->done > MP_STEPS / 2) g->done = p->stepCount;     // too far behind: jump ahead
    while (g->done != p->stepCount)
    {
        const MpStep* m = &p->steps[g->done % MP_STEPS];
        if (!samePlace(m->map, m->space) || !canMove(m->graphics) || !isMove(m->action)) { g->done++; continue; }
        if (g->wait) { g->wait--; return; }
        if (!wear(g, m->graphics)) return;
        if ((int)o[X] != m->x || (int)o[Z] != m->z) SetPosDir(o, m->x, m->y, m->z, (int)o[FACING]);
        o[STATUS] &= ~(ST_LOCK_DIR | ST_PAUSE_ANIM | ST_HIDE);
        if (canMove(g->graphics)) SetAction(o, m->action);
        g->done++;
        g->wrong = 0;
        return;
    }

    // Nothing left to repeat: be as they are now
    if (!wear(g, s->graphics)) return;
    st = o[STATUS] & ~(ST_LOCK_DIR | ST_PAUSE_ANIM | ST_HIDE);
    if (s->flags & MP_LOCK_DIR) st |= ST_LOCK_DIR;
    if (s->flags & MP_PAUSE_ANIM) st |= ST_PAUSE_ANIM;
    if (s->flags & MP_HIDDEN) st |= ST_HIDE;
    o[STATUS] = st;
    SetOnBridge(o, (s->flags & MP_BRIDGE) != 0);
    if ((int)o[X] != s->x || (int)o[Y] != s->y || (int)o[Z] != s->z)
    {
        // on their way, so the next step should be here any moment. The height
        // alone changes when they jump ashore
        if (g->wrong++ < SETTLE) return;
        SetPosDir(o, s->x, s->y, s->z, s->dir & 3);
    }
    g->wrong = 0;
    g->wait = START_DELAY;
    if (!canMove(g->graphics)) { if (g->graphics == 188 || g->graphics == 189) o[ANIM] = s->anim & 3; }
    else if (o[FACING] != (s->dir & 3u)) SetAction(o, s->dir & 3);
}

static void field(void* fieldSystem)
{
    const uint32_t* fs = fieldSystem;
    void* man = (void*)fs[14];
    const int left = sinceField > 4;    // the overworld was away for a battle or a menu
    int n, ok;

    sinceField = 0;
    if (texturePause) texturePause--;
    if (!man || !fs[15] || !fs[7]) return;
    report(fs);

    box.reading = 1;
    __asm__ volatile("" ::: "memory");
    ok = box.own.state.space != MP_NOWHERE && !WirelessOn();
    box.shown = 0;
    for (n = 0; n < MP_PLAYERS; n++)
    {
        Ghost* g = &ghosts[n];
        const MpPlayer* p = &box.players[n];
        const int there = ok && (box.present & (1u << n)) && samePlace(p->state.map, p->state.space);

        if (left) g->mount = 0;         // the game ends those when it leaves the overworld
        if (g->obj && !alive(g, n, man)) { g->obj = 0; g->mount = 0; }
        if (!g->obj)
        {
            g->done = p->stepCount;
            if (there && distance(&p->state) <= NEAR) spawn(g, n, man, &p->state);
        }
        else if (!there || distance(&p->state) > FAR)
        {
            // let them finish walking through the door
            if (ok && (box.present & (1u << n)) && !ActionFinished(g->obj)) continue;
            removeGhost(g);
        }
        else follow(g, p);
        if (g->obj) box.shown |= 1u << n;
    }
    __asm__ volatile("" ::: "memory");
    box.reading = 0;
}

static void frame(void) { sinceField++; }

VP_FEATURE(VP_ID_MULTIPLAYER, &box, sizeof(box), 0, frame, field);
