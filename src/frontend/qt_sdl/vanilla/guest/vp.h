// What every piece of code we put inside the game shares: how it is laid out
// in memory, how it asks for changes to the game, and when it is called.
// Read by the ARM compiler for the game side and by the emulator (Feature.h).
//
// The game is the unmodified US Rev 1 Platinum. Nothing here contains game
// code: addresses come from the pret/pokeplatinum decompilation.

#ifndef VP_H
#define VP_H

#include <stdint.h>

#define VP_MAGIC 0x31465056u // "VPF1"
#define VP_ABI   1u

// ---- memory map ----------------------------------------------------------
// The game never claims 0x023B0EBC to 0x023E0000. Each feature gets a block of
// its own and may only use that. Its header sits at the start of the block.
#define VP_CORE_BASE        0x023B1000
#define VP_CORE_SIZE        0x1000
#define VP_MULTIPLAYER_BASE 0x023B2000
#define VP_MULTIPLAYER_SIZE 0x2000
#define VP_MENU_BASE        0x023B4000
#define VP_MENU_SIZE        0x5000
#define VP_RULES_BASE       0x023B9000
#define VP_RULES_SIZE       0x8000
#define VP_ITEMS_BASE       0x023C1000
#define VP_ITEMS_SIZE       0x4000
#define VP_FOLLOWERS_BASE   0x023C5000
#define VP_FOLLOWERS_SIZE   0x8000
// 0x023CD000 to 0x023DD000 is spare
#define VP_HMS_BASE         0x023DD000
#define VP_HMS_SIZE         0x3000
#define VP_FREE_START       0x023B1000
#define VP_FREE_END         0x023E0000

enum
{
    VP_ID_CORE = 0,
    VP_ID_MULTIPLAYER = 1,
    VP_ID_RULES = 2,
    VP_ID_ITEMS = 3,
    VP_ID_FOLLOWERS = 4,
    VP_ID_HMS = 5,
    VP_ID_MENU = 6,
    VP_ID_COUNT
};

// Map objects we add to the overworld must use a local ID in this range. They
// are then kept out of the save file. The game's own IDs are all below 0x100.
#define VP_LOCALID_FIRST 0x5600
#define VP_LOCALID_LAST  0x56FF

// ---- changes to the game -------------------------------------------------
enum
{
    VP_HOOK_CALL = 1,   // a Thumb BL at `site` that calls `expect` calls ours instead
    VP_HOOK_WORD = 2,   // the 32-bit value at `site` changes from `expect` to `replace`
    VP_HOOK_HALF = 3,   // the same for a 16-bit value
    VP_HOOK_ENTRY = 4   // the Thumb function at `site` becomes ours. `expect` is its first 4 bytes.
                        // Its first 12 bytes are lost (14 when site isn't a multiple of 4)
};
#define VP_STATIC 0xFFFFFFFFu   // `overlay` for code that is always loaded
// Added to `kind`: the change belongs to part n, 1 to 31, of the feature and is
// only made if Feature::Parts asks for it. Part 0 always comes with the feature.
#define VP_PART(n) ((n) << 8)
#define VP_HOOK_KIND(kind) ((kind) & 0xFFu)
#define VP_HOOK_PART(kind) (((kind) >> 8) & 31u)

typedef struct
{
    uint32_t kind;
    uint32_t site;      // address in the game. Not below 0x02004000
    uint32_t overlay;   // the overlay that holds it, or VP_STATIC
    uint32_t expect;
    uint32_t replace;
} VpHook;

// ---- a feature's header --------------------------------------------------
#ifdef __arm__
typedef void (*VpBoot)(void);
typedef void (*VpFrame)(void);
typedef void (*VpField)(void* fieldSystem);
#else
typedef uint32_t VpBoot, VpFrame, VpField;
#endif

typedef struct
{
    uint32_t magic;
    uint32_t abi;
    uint32_t id;
    uint32_t codeEnd;       // from the header to here is fixed: the emulator checks it every frame
    uint32_t ramEnd;        // from codeEnd to here is the feature's own data, zeroed at every start
    uint32_t hooks;
    uint32_t hooksEnd;
    uint32_t mailbox;       // where the emulator's half finds the shared struct, or 0
    uint32_t mailboxSize;

    // Called by the core, each may be 0. Thumb code.
    VpBoot boot;            // the game starts, or restarts after L+R+Start+Select
    VpFrame frame;          // every pass of the game's main loop, in menus and battles too
    VpField field;          // every overworld frame, just before the game's own work
} VpHeader;

// ---- the core's shared struct, at a fixed place --------------------------
#define VP_CORE_SHARED (VP_CORE_BASE + 0xC00)
typedef struct
{
    uint32_t enabled;       // set by the emulator: bit n is feature n
    uint32_t started;       // 1 once the features' boot functions have run
    uint32_t boots;         // game starts since the emulator put the code in
    uint32_t frames;
    uint32_t fieldFrames;
} VpCoreShared;

#ifdef __arm__
#define VP_SECTION(name) __attribute__((section(name), used))

extern char vp_code_end[], vp_ram_end[], vp_hooks[], vp_hooks_end[];

// One per feature: VP_FEATURE(VP_ID_RULES, &mailbox, sizeof(mailbox), boot, frame, field);
#define VP_FEATURE(id_, mailbox_, size_, boot_, frame_, field_) \
    const VpHeader vpHeader VP_SECTION(".vpheader") = { VP_MAGIC, VP_ABI, id_, \
        (uint32_t)vp_code_end, (uint32_t)vp_ram_end, (uint32_t)vp_hooks, (uint32_t)vp_hooks_end, \
        (uint32_t)(mailbox_), size_, boot_, frame_, field_ }

#define VP_CAT2(a, b) a##b
#define VP_CAT(a, b) VP_CAT2(a, b)
#define VP_HOOK(kind_, site_, overlay_, expect_, replace_) \
    static const VpHook VP_CAT(vpHook, __LINE__) VP_SECTION(".vphooks") = \
        { kind_, site_, overlay_, expect_, (uint32_t)(replace_) }

// Replace one call. `mine` must take and return what the game's function does,
// and normally calls it itself: ((void (*)(int))VP_FN(0x02001234))(x);
#define VP_CALL(site_, overlay_, target_, mine_) VP_HOOK(VP_HOOK_CALL, site_, overlay_, target_, mine_)
#define VP_CALL_PART(part_, site_, overlay_, target_, mine_) \
    VP_HOOK(VP_HOOK_CALL | VP_PART(part_), site_, overlay_, target_, mine_)

// A Thumb function of the game, by address
#define VP_FN(address) ((address) | 1)
#endif

#endif // VP_H
