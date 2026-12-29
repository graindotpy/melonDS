// HMs work in the overworld as soon as the player has the badge for them: no
// Pokemon in the party has to know the move, and the HM needn't be found yet.
// Without the badge everything is as it was, and so is a move that is known.
//
// Six of them start by pressing A at the tree, rock, boulder, wall or water.
// Fly and Defog have only the party menu, so they are added there.
#include "vp.h"

enum { CUT = 15, FLY = 19, SURF = 57, STRENGTH = 70, WATERFALL = 127, ROCK_SMASH = 249, ROCK_CLIMB = 431, DEFOG = 432 };

// In the order of the badges in the trainer's data
static const uint16_t moves[8] = { ROCK_SMASH, CUT, FLY, SURF, DEFOG, STRENGTH, ROCK_CLIMB, WATERFALL };

#define PARTY_SIZE  6
#define SLOT_NONE   0xFF
#define DATA_IS_EGG 76
#define DATA_HP     163

static int hasBadgeFor(uint32_t move)
{
    int badge;
    for (badge = 0; badge < 8; badge++)
        if (moves[badge] == move)
        {
            void* save = ((void* (*)(void))VP_FN(0x020245A4))();                    // SaveData_Ptr
            void* trainer = ((void* (*)(void*))VP_FN(0x02025E38))(save);            // SaveData_GetTrainerInfo
            return ((int (*)(void*, int))VP_FN(0x02025F34))(trainer, badge);        // TrainerInfo_HasBadge
        }
    return 0;
}

static uint32_t monData(void* mon, int what)
{
    return ((uint32_t (*)(void*, int, void*))VP_FN(0x02074470))(mon, what, 0);      // Pokemon_GetValue
}

// Who does it when nobody knows the move: the first in the party, but not an
// egg, and not one that has fainted if there is another
static int helper(void* party)
{
    int count = ((int (*)(void*))VP_FN(0x0207A0F8))(party);                         // Party_GetCurrentCount
    int slot, fainted = SLOT_NONE;
    for (slot = 0; slot < count; slot++)
    {
        void* mon = ((void* (*)(void*, int))VP_FN(0x0207A0FC))(party, slot);        // Party_GetPokemonBySlotIndex
        if (monData(mon, DATA_IS_EGG)) continue;
        if (monData(mon, DATA_HP)) return slot;
        if (fainted == SLOT_NONE) fainted = slot;
    }
    return fainted;
}

// ---- in the overworld ----------------------------------------------------

// Whether A at the water asks to surf, and whether a surfing player may go down a waterfall
static int onHasMonWithMove(void* party, uint16_t move)
{
    int slot = ((int (*)(void*, uint16_t))VP_FN(0x020549A0))(party, move);          // Party_HasMonWithMove
    if (slot == SLOT_NONE && hasBadgeFor(move)) slot = helper(party);
    return slot;
}
VP_CALL(0x021D1E72, 5, 0x020549A0, onHasMonWithMove);   // in FieldInput_Process, for Waterfall
VP_CALL(0x021D2832, 5, 0x020549A0, onHasMonWithMove);   // in Field_TileBehaviorToScript, for Surf

// The script command that looks for a Pokemon with a move. Only the scripts of
// the field moves get another answer. The rival at Canalave's library asks it
// too, to see whether the player has been to Iron Island for Strength.
#define SCRIPTS_FIRST 10000
#define SCRIPTS_LAST  10099

static int onFindPartySlotWithMove(uint8_t* ctx)
{
    const uint8_t* args = *(const uint8_t**)(ctx + 8);                              // scriptPtr
    void* field = *(void**)(ctx + 0x80);
    int result = ((int (*)(void*))VP_FN(0x0204D2D8))(ctx);                          // ScrCmd_FindPartySlotWithMove
    uint16_t* slot = ((uint16_t* (*)(void*, uint16_t))VP_FN(0x0203F118))(field, args[0] | args[1] << 8);   // FieldSystem_GetVarPointer
    const uint16_t* script = ((const uint16_t* (*)(void*, uint32_t))VP_FN(0x0203F098))(field, 8);          // FieldSystem_GetScriptMemberPtr
    uint16_t move;

    if (*slot != PARTY_SIZE || *script < SCRIPTS_FIRST || *script > SCRIPTS_LAST) return result;
    move = ((uint16_t (*)(void*, uint16_t))VP_FN(0x0203F150))(field, args[2] | args[3] << 8);              // FieldSystem_TryGetVar
    if (hasBadgeFor(move))
    {
        int who = helper(((void* (*)(void*))VP_FN(0x0207A268))(*(void**)((uint8_t*)field + 0xC)));         // SaveData_GetParty
        if (who != SLOT_NONE) *slot = who;
    }
    return result;
}
VP_HOOK(VP_HOOK_WORD, 0x020EAEC0, VP_STATIC, 0x0204D2D9, onFindPartySlotWithMove);  // in gFieldScriptCommands

// ---- in the party menu ---------------------------------------------------

// The menu of a Pokemon: Summary, up to four moves, Switch, Item, Quit. The
// game made room for four moves, which one Pokemon can have at most.
#define APP_PARTY_MENU 0x5A4  // in PartyMenuApplication
#define MENU_MAX      8
#define ENTRY_SWITCH  0
#define ENTRY_MOVES   16        // then in the order of the game's list
#define ENTRY_FLY     (ENTRY_MOVES + 1)
#define ENTRY_DEFOG   (ENTRY_MOVES + 4)

static int addMove(void* app, uint8_t* menu, int count, uint8_t entry, uint16_t move)
{
    int at, i;
    for (at = 1; at < count && menu[at] != ENTRY_SWITCH; at++)
        if (menu[at] == entry) return count;                                        // it knows the move
    if (at == count || count >= MENU_MAX) return count;
    for (i = count; i > at; i--) menu[i] = menu[i - 1];
    menu[at] = entry;
    ((void (*)(void*, uint16_t, uint8_t))VP_FN(0x02081CAC))(app, move, at - 1);     // PartyMenu_SetKnownFieldMove
    return count + 1;
}

static uint8_t onMonMenu(uint8_t* app, uint8_t* menu)
{
    int count = ((uint8_t (*)(void*, uint8_t*))VP_FN(0x020800B4))(app, menu);       // GetContextMenuEntriesForPartyMon
    const uint8_t* partyMenu = *(const uint8_t**)(app + APP_PARTY_MENU);
    const void* where = *(void* const*)(partyMenu + 0x18);                          // fieldMoveContext

    if (count < 4 || !where) return count;      // an egg has 3 entries, the Battle Tower's salon 2
    if (hasBadgeFor(FLY)) count = addMove(app, menu, count, ENTRY_FLY, FLY);
    // Only where there is fog to clear
    if (hasBadgeFor(DEFOG) && !((int (*)(const void*))VP_FN(0x02070B98))(where))    // FieldMoves_CheckDefog
        count = addMove(app, menu, count, ENTRY_DEFOG, DEFOG);
    return count;
}
VP_CALL(0x02080024, VP_STATIC, 0x020800B4, onMonMenu);  // in sub_0207FFC8

VP_FEATURE(VP_ID_HMS, 0, 0, 0, 0, 0);
