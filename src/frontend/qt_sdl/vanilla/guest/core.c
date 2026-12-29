// The core inside the game: calls the enabled features at the right moments,
// and keeps the characters they add out of the save file.
#include "vp.h"

#define shared ((volatile VpCoreShared*)VP_CORE_SHARED)

static const uint32_t bases[VP_ID_COUNT] = { VP_CORE_BASE, VP_MULTIPLAYER_BASE, VP_RULES_BASE,
    VP_ITEMS_BASE, VP_FOLLOWERS_BASE, VP_HMS_BASE, VP_MENU_BASE };

static const VpHeader* feature(int id)
{
    const VpHeader* h = (const VpHeader*)bases[id];
    if (!(shared->enabled & (1u << id)) || h->magic != VP_MAGIC || h->id != (uint32_t)id) return 0;
    return h;
}

static void start(void)
{
    int id;
    for (id = 1; id < VP_ID_COUNT; id++)
    {
        const VpHeader* h = feature(id);
        uint32_t* p;
        if (!h) continue;
        for (p = (uint32_t*)h->codeEnd; p < (uint32_t*)h->ramEnd; p++) *p = 0;
        if (h->boot) h->boot();
    }
    shared->started = 1;
    shared->boots++;
}

// Early in the game's start-up, before it has any heaps
static void onStart(void* rtc)
{
    start();
    ((void (*)(void*))VP_FN(0x02013824))(rtc);          // StartRTCRead
}
VP_CALL(0x020137B6, VP_STATIC, 0x02013824, onStart);    // in InitRTC

static void onFrame(void)
{
    int id;
    if (!shared->started) start();                      // put in by the emulator mid-game
    shared->frames++;
    for (id = 1; id < VP_ID_COUNT; id++)
    {
        const VpHeader* h = feature(id);
        if (h && h->frame) h->frame();
    }
    ((void (*)(void))VP_FN(0x02036C50))();              // CommManager_Update
}
VP_CALL(0x020349EE, VP_STATIC, 0x02036C50, onFrame);    // in CommSys_Update, once per main loop

static void onField(void* fieldSystem, uint8_t arg)
{
    int id;
    if (shared->started)
    {
        shared->fieldFrames++;
        for (id = 1; id < VP_ID_COUNT; id++)
        {
            const VpHeader* h = feature(id);
            if (h && h->field) h->field(fieldSystem);
        }
    }
    ((void (*)(void*, uint8_t))VP_FN(0x021D134C))(fieldSystem, arg);
}
VP_CALL(0x021D0FA0, 5, 0x021D134C, onField);            // in FieldMap_Main

// The game saves every character in the overworld, and brings them back on
// Continue. Ours are switched off while it does that, so the save file stays
// one that the original game could have written.
static void onSaveObjects(void* fieldSystem, void* man, void* save, int count)
{
    int max = ((int (*)(const void*))VP_FN(0x02062824))(man);           // MapObjectMan_GetMaxObjects
    uint8_t* first = ((uint8_t* (*)(const void*))VP_FN(0x02062878))(man);   // MapObjectMan_GetMapObject
    uint32_t hidden[2] = { 0, 0 };
    int i;
    for (i = 0; i < max && i < 64; i++)
    {
        uint32_t* obj = (uint32_t*)(first + i * 0x128);
        if ((obj[0] & 1) && obj[2] >= VP_LOCALID_FIRST && obj[2] <= VP_LOCALID_LAST)
        {
            obj[0] &= ~1u;
            hidden[i >> 5] |= 1u << (i & 31);
        }
    }
    ((void (*)(void*, void*, void*, int))VP_FN(0x02061CA8))(fieldSystem, man, save, count);
    for (i = 0; i < 64; i++)
        if (hidden[i >> 5] & (1u << (i & 31))) *(uint32_t*)(first + i * 0x128) |= 1;
}
VP_CALL(0x0203A7BA, VP_STATIC, 0x02061CA8, onSaveObjects);  // in FieldSystem_SaveObjects

// The game asks what stands on a tile to talk to it, push it or water it, and
// takes the first it finds. Ours are never the answer: they may stand on top of
// a person, a boulder or a berry patch.
static int onTileLookup(const uint32_t* obj, uint32_t status)
{
    if (obj[2] >= VP_LOCALID_FIRST && obj[2] <= VP_LOCALID_LAST) return 0;
    return ((int (*)(const void*, uint32_t))VP_FN(0x020628D0))(obj, status);    // MapObject_CheckStatus
}
VP_CALL(0x02063288, VP_STATIC, 0x020628D0, onTileLookup);   // in sub_0206326C

VP_FEATURE(VP_ID_CORE, VP_CORE_SHARED, sizeof(VpCoreShared), 0, 0, 0);
