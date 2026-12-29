// Rare Candies that never run out, a level cap, evolutions without a trade,
// TMs that can be used again, and honey trees without the wait.
// Each is a part of its own: its changes are only made if it is switched on.
//
// The level cap: a Pokemon at the cap is treated like one at level 100 by the
// Rare Candy, by experience after a battle and by the Day Care, except that it
// still gets its effort values from battles.
#include "vp.h"
#include "items.h"

static ItemsBox box VP_SECTION(".vpshared");

typedef void Mon;
typedef struct { uint16_t method, param, target; } Evolution;

enum
{
    MAX_LEVEL = 100, MAX_EVOLUTIONS = 7,
    MON_SPECIES = 5, MON_EXP = 8, MON_MOVE1 = 54, MON_MOVE1_PP = 58, MON_LEVEL = 161,
    ITEM_RARE_CANDY = 50, ITEM_WATER_STONE = 84,
    ITEM_PARAM_PRICE = 0, HOLD_EFFECT_NO_EVOLVE = 64,
    SPECIES_KADABRA = 64, SPECIES_SLOWPOKE = 79,
    EVO_LEVEL = 4, EVO_TRADE = 5, EVO_TRADE_WITH_HELD_ITEM = 6, EVO_USE_ITEM = 7,
    EVO_LEVEL_WITH_HELD_ITEM_DAY = 18, EVO_LEVEL_WITH_HELD_ITEM_NIGHT = 19,
    TRADE_EVOLUTION_LEVEL = 37
};

#define Pokemon_GetValue            ((uint32_t (*)(Mon*, int, void*))VP_FN(0x02074470))
#define Pokemon_SetValue            ((void (*)(Mon*, int, const void*))VP_FN(0x02074B30))
#define BoxPokemon_GetValue         ((uint32_t (*)(void*, int, void*))VP_FN(0x02074570))
#define BoxPokemon_SetValue         ((void (*)(void*, int, const void*))VP_FN(0x02074C60))
#define BoxPokemon_GetLevel         ((uint32_t (*)(void*))VP_FN(0x02075B40))
#define Pokemon_GetSpeciesBaseExpAt ((uint32_t (*)(int, int))VP_FN(0x02075AD0))
#define Pokemon_ShouldLevelUp       ((int (*)(Mon*))VP_FN(0x02076B14))
#define LoadSpeciesEvolutions       ((void (*)(int, Evolution*))VP_FN(0x0207821C))
#define Item_LoadParam              ((int (*)(uint16_t, int, int))VP_FN(0x0207CFF0))
#define Bag_TryAddItem              ((int (*)(void*, uint16_t, uint16_t, int))VP_FN(0x0207D570))
#define Bag_TryRemoveItem           ((int (*)(void*, uint16_t, uint16_t, int))VP_FN(0x0207D60C))
#define Bag_GetItemQuantity         ((uint16_t (*)(void*, uint16_t, int))VP_FN(0x0207D730))
#define BagContext_CreateWithPockets ((void* (*)(void*, const uint8_t*, int))VP_FN(0x0207D824))
#define SaveData_Ptr                ((void* (*)(void))VP_FN(0x020245A4))
#define SaveData_GetTrainerInfo     ((void* (*)(void*))VP_FN(0x02025E38))
#define TrainerInfo_HasBadge        ((int (*)(const void*, int))VP_FN(0x02025F34))
#define TrainerInfo_BadgeCount      ((int (*)(const void*))VP_FN(0x02025F58))
#define SaveData_GetVarsFlags       ((void* (*)(void*))VP_FN(0x020507E4))
#define VarsFlags_CheckFlag         ((int (*)(void*, uint16_t))VP_FN(0x020507F0))
#define VarsFlags_GetVarAddress     ((uint16_t* (*)(void*, uint16_t))VP_FN(0x020508B8))
#define BattleSystem_GetParty       ((void* (*)(void*, int))VP_FN(0x0223DF20))
#define BattleScript_CalcEffortValues ((void (*)(void*, int, int, int))VP_FN(0x022499C0))

// ---- the level cap -------------------------------------------------------
enum { LEAGUE_CAP = 62, FLAG_GAME_COMPLETED = 2404 };

// The best Pokemon of the next leader, by the number of badges. After those,
// Cynthia's.
static const uint8_t gymCaps[] = { 14, 22, 26, 32, 37, 41, 44, 50, LEAGUE_CAP };

// The fights that the story can't go on without, in its order. `cap` is the
// best Pokemon of the one that comes next, never lower than before. The first,
// against a single Pokemon at level 5, isn't in here.
// The League counts as one: the game forgets which of the Elite Four were
// beaten whenever the player leaves.
enum { BADGE, FLAG, VAR };
static const struct { uint8_t kind, cap; uint16_t id, atLeast; } bosses[] = {
    { VAR,   14, 16520, 1 },    // Barry, Route 203
    { BADGE, 17, 0, 0 },        // Roark
    { VAR,   22, 16521, 2 },    // Mars, Valley Windworks
    { BADGE, 23, 1, 0 },        // Gardenia
    { FLAG,  26, 129, 0 },      // Jupiter, Eterna City
    { BADGE, 27, 4, 0 },        // Fantina
    { VAR,   32, 16507, 2 },    // Barry, Hearthome City
    { BADGE, 36, 2, 0 },        // Maylene
    { VAR,   37, 16508, 2 },    // Barry, Pastoria City
    { BADGE, 37, 3, 0 },        // Wake
    { VAR,   38, 16500, 1 },    // Cyrus, Celestic Town
    { VAR,   41, 16504, 1 },    // Barry, Canalave City
    { BADGE, 41, 5, 0 },        // Byron
    { FLAG,  41, 318, 0 },      // Saturn, Lake Valor
    { FLAG,  44, 186, 0 },      // Mars, Lake Verity
    { BADGE, 46, 6, 0 },        // Candice
    { VAR,   46, 16598, 1 },    // Cyrus, Galactic HQ
    { FLAG,  46, 173, 0 },      // Saturn, Galactic HQ
    { VAR,   48, 16536, 2 },    // Mars and Jupiter, Spear Pillar
    { VAR,   50, 16469, 10 },   // Cyrus, Distortion World
    { BADGE, 51, 7, 0 },        // Volkner
    { VAR,   LEAGUE_CAP, 16623, 1 },    // Barry, Pokemon League
};
enum { FIRST_BOSS_CAP = 9 };

static int levelCap(void)
{
    void* save = SaveData_Ptr();
    void* trainer = SaveData_GetTrainerInfo(save);
    void* flags = SaveData_GetVarsFlags(save);
    int i, cap = FIRST_BOSS_CAP;

    if (box.capMode == ITEMS_CAP_OFF || VarsFlags_CheckFlag(flags, FLAG_GAME_COMPLETED)) return MAX_LEVEL;
    if (box.capMode == ITEMS_CAP_GYMS) return gymCaps[TrainerInfo_BadgeCount(trainer)];

    for (i = 0; i < (int)(sizeof(bosses) / sizeof(bosses[0])); i++)
    {
        const int id = bosses[i].id;
        int beaten;
        if (bosses[i].kind == BADGE) beaten = TrainerInfo_HasBadge(trainer, id);
        else if (bosses[i].kind == FLAG) beaten = VarsFlags_CheckFlag(flags, id);
        else beaten = *VarsFlags_GetVarAddress(flags, id) >= bosses[i].atLeast;
        if (beaten) cap = bosses[i].cap;
    }
    return cap;
}

const ItemsLevelCap itemsExports[] VP_SECTION(".vpexports") = { levelCap };    // see ITEMS_LEVEL_CAP

// The level, but 100 for a Pokemon that may not go higher
static uint32_t cappedLevel(Mon* mon, int param, void* out)
{
    const uint32_t level = Pokemon_GetValue(mon, param, out);
    return (level >= (uint32_t)levelCap()) ? MAX_LEVEL : level;
}
VP_CALL_PART(ITEMS_PART_CAP, 0x0209656A, VP_STATIC, 0x02074470, cappedLevel);  // in Pokemon_CheckItemEffects
VP_CALL_PART(ITEMS_PART_CAP, 0x021E648C, 5, 0x02074470, cappedLevel);          // in Daycare_MoveToPartyFromDaycareMon

// No more experience than it takes to reach the cap, for one still below it
static uint32_t cappedExp(int species, uint32_t level, uint32_t exp)
{
    const uint32_t cap = levelCap();
    uint32_t most;
    if (level >= cap) return exp;
    most = Pokemon_GetSpeciesBaseExpAt(species, cap);
    return (exp > most) ? most : exp;
}

static void clampExp(Mon* mon)
{
    const uint32_t exp = Pokemon_GetValue(mon, MON_EXP, 0);
    const uint32_t now = cappedExp(Pokemon_GetValue(mon, MON_SPECIES, 0), Pokemon_GetValue(mon, MON_LEVEL, 0), exp);
    if (now != exp) Pokemon_SetValue(mon, MON_EXP, &now);
}

// The game does the same for level 100 in here
static int shouldLevelUp(Mon* mon)
{
    clampExp(mon);
    return Pokemon_ShouldLevelUp(mon);
}
VP_CALL_PART(ITEMS_PART_CAP, 0x022491C6, 16, 0x02076B14, shouldLevelUp);       // in BattleScript_GetExpTask

// Experience after a battle. At level 100 the game skips the effort values too,
// so for a Pokemon at the cap we have it work them out here.
static uint32_t __attribute__((used)) battleLevel(Mon* mon, void** data, int slot, int battler)
{
    const uint32_t level = Pokemon_GetValue(mon, MON_LEVEL, 0);
    if (level >= MAX_LEVEL || level < (uint32_t)levelCap()) return level;

    const uint8_t* context = data[1];
    const uint8_t* fainted = context + *(const int*)(context + 0x74) * 0xC0;
    BattleScript_CalcEffortValues(BattleSystem_GetParty(data[0], battler), slot,
        *(const uint16_t*)(fainted + 0x2D40), fainted[0x2D66] & 0x1F);
    return MAX_LEVEL;
}

// The call has none of what that needs, but the caller keeps it in r4, r5 and r7
static void __attribute__((naked)) battleLevelCall(void)
{
    __asm__("push {r3, lr}\n mov r1, r4\n mov r2, r5\n mov r3, r7\n bl battleLevel\n pop {r3, pc}\n");
}
VP_CALL_PART(ITEMS_PART_CAP, 0x02249004, 16, 0x02074470, battleLevelCall);     // in BattleScript_GetExpTask

// The Day Care: what it gives back, and what it says and charges before that.
// Its count of steps stays as it is, because eggs depend on it.
static void daycareSetExp(Mon* mon, int param, const uint32_t* exp)
{
    Pokemon_SetValue(mon, param, exp);
    clampExp(mon);
}
VP_CALL_PART(ITEMS_PART_CAP, 0x021E64B2, 5, 0x02074B30, daycareSetExp);        // in Daycare_MoveToPartyFromDaycareMon

static void daycareSetBoxExp(void* mon, int param, const uint32_t* exp)
{
    const uint32_t level = BoxPokemon_GetLevel(mon);
    uint32_t now;
    if (level >= (uint32_t)levelCap()) return;
    now = cappedExp(BoxPokemon_GetValue(mon, MON_SPECIES, 0), level, *exp);
    BoxPokemon_SetValue(mon, param, &now);
}
VP_CALL_PART(ITEMS_PART_CAP, 0x021E6552, 5, 0x02074C60, daycareSetBoxExp);     // in BoxPokemon_GiveExperience

// ---- Rare Candies --------------------------------------------------------
// There is always one in the bag when it's opened from the menu, and using it
// doesn't take it. The shops don't buy any, or they would be endless money.
static void* openBag(void* bag, const uint8_t* pockets, int heap)
{
    if (!Bag_GetItemQuantity(bag, ITEM_RARE_CANDY, heap)) Bag_TryAddItem(bag, ITEM_RARE_CANDY, 1, heap);
    return BagContext_CreateWithPockets(bag, pockets, heap);
}
VP_CALL_PART(ITEMS_PART_CANDY, 0x0203D21C, VP_STATIC, 0x0207D824, openBag);    // in FieldSystem_OpenBag

static int removeUsedItem(void* bag, uint16_t item, uint16_t count, int heap)
{
    return (item == ITEM_RARE_CANDY) ? 1 : Bag_TryRemoveItem(bag, item, count, heap);
}
VP_CALL_PART(ITEMS_PART_CANDY, 0x02081140, VP_STATIC, 0x0207D60C, removeUsedItem);  // in ApplyItemEffectOnPokemon

static int salePrice(uint16_t item, int param, int heap)
{
    return (item == ITEM_RARE_CANDY) ? 0 : Item_LoadParam(item, param, heap);
}
VP_CALL_PART(ITEMS_PART_CANDY, 0x0223E44E, 84, 0x0207CFF0, salePrice);         // in ProcessItemListInput_SellItems

// ---- evolutions without a trade ------------------------------------------
// Trading still works too. Ways to evolve as in the Universal Pokemon Randomizer:
// - without an item: at level 37
// - with a held item: when it levels up holding that. The game then takes it
// - Slowking: a Water Stone, because Slowpoke at level 37 becomes Slowbro
static uint32_t holdEffect;     // of the Pokemon that is being checked

static int heldItemEffect(uint16_t item, int param, int heap)
{
    holdEffect = Item_LoadParam(item, param, heap);
    return holdEffect;
}
VP_CALL_PART(ITEMS_PART_TRADE, 0x02076BF4, VP_STATIC, 0x0207CFF0, heldItemEffect);  // in Pokemon_GetEvolutionTargetSpecies

static void loadEvolutions(int species, Evolution* list)
{
    int i, end = MAX_EVOLUTIONS;

    LoadSpeciesEvolutions(species, list);
    while (end > 0 && !list[end - 1].method) end--;
    // An Everstone doesn't stop Kadabra in the original, where it can only be traded
    if (species == SPECIES_KADABRA && (uint8_t)holdEffect == HOLD_EFFECT_NO_EVOLVE) return;

    for (i = 0; i < MAX_EVOLUTIONS && list[i].method; i++)
    {
        const Evolution trade = list[i];
        Evolution* add = &list[end];
        if (trade.method == EVO_TRADE && end < MAX_EVOLUTIONS)
        {
            *add = (Evolution){ EVO_LEVEL, TRADE_EVOLUTION_LEVEL, trade.target };
            end++;
        }
        else if (trade.method == EVO_TRADE_WITH_HELD_ITEM && species == SPECIES_SLOWPOKE && end < MAX_EVOLUTIONS)
        {
            *add = (Evolution){ EVO_USE_ITEM, ITEM_WATER_STONE, trade.target };
            end++;
        }
        else if (trade.method == EVO_TRADE_WITH_HELD_ITEM && end + 1 < MAX_EVOLUTIONS)
        {
            add[0] = (Evolution){ EVO_LEVEL_WITH_HELD_ITEM_DAY, trade.param, trade.target };
            add[1] = (Evolution){ EVO_LEVEL_WITH_HELD_ITEM_NIGHT, trade.param, trade.target };
            end += 2;
        }
    }
}
VP_CALL_PART(ITEMS_PART_TRADE, 0x02076C24, VP_STATIC, 0x0207821C, loadEvolutions);  // in Pokemon_GetEvolutionTargetSpecies

// ---- TMs -----------------------------------------------------------------
// Teaching a move doesn't take the TM. As in the fifth generation, the new move
// then gets no more PP than the forgotten one had left, or a TM would refill it.
// HMs stay as they are: they could always be used again. Moves learned by
// levelling up come through here too, but only a TM is taken from the bag.
static struct { Mon* mon; int slot; uint8_t forgot, pp; } taught;

static void setTaughtMove(Mon* mon, int param, const uint32_t* move)
{
    taught.mon = mon;
    taught.slot = param - MON_MOVE1;
    taught.forgot = Pokemon_GetValue(mon, param, 0) != 0;
    taught.pp = Pokemon_GetValue(mon, MON_MOVE1_PP + taught.slot, 0);
    Pokemon_SetValue(mon, param, move);
}
VP_CALL_PART(ITEMS_PART_TM, 0x020865AA, VP_STATIC, 0x02074B30, setTaughtMove);  // in TeachMove

static int keepTM(void* bag, uint16_t item, uint16_t count, int heap)
{
    const int param = MON_MOVE1_PP + taught.slot;
    const uint32_t pp = taught.pp;
    (void)bag; (void)item; (void)count; (void)heap;
    if (taught.forgot && Pokemon_GetValue(taught.mon, param, 0) > pp) Pokemon_SetValue(taught.mon, param, &pp);
    return 1;
}
VP_CALL_PART(ITEMS_PART_TM, 0x020865F8, VP_STATIC, 0x0207D60C, keepTM);         // in TeachMove

// ---- honey trees ---------------------------------------------------------
// The Pokemon is there as soon as the honey is on the tree, not after six hours.
// The game picks it at that moment anyway, with the same random numbers and the
// same chances, also the one in ten for none at all. Only the wait is left out:
// nothing in the save is different from a tree whose time has come.
enum { TREE_BARE = 1, TREE_WAITING = 2, TREE_ENCOUNTER = 3 };

#define HoneyTree_GetTreeSlatherStatus ((uint16_t (*)(void*))VP_FN(0x021EFB94))
#define ScrCmd_SlatherHoneyTree     ((int (*)(void*))VP_FN(0x0204346C))
#define ScriptContext_Call          ((void (*)(void*, const uint8_t*))VP_FN(0x0203E81C))

typedef struct { uint8_t unused[8]; const uint8_t* next; uint8_t unused2[0x74]; void* field; } ScriptContext;
_Static_assert(sizeof(ScriptContext) == 0x84, "ScriptContext");

// A tree that got its honey earlier, maybe without this, has waited long enough too
static uint16_t treeStatus(void* fieldSystem)
{
    const uint16_t status = HoneyTree_GetTreeSlatherStatus(fieldSystem);
    return (status == TREE_WAITING) ? TREE_ENCOUNTER : status;
}
VP_CALL_PART(ITEMS_PART_HONEY, 0x02043498, VP_STATIC, 0x021EFB94, treeStatus);  // in ScrCmd_GetHoneyTreeStatus

// The tree's script says that the honey is on (13 bytes), and then lets go of
// everyone and ends (4). Right behind that is its part for a tree with a Pokemon.
// So we have it say that from a copy which returns, and return to there.
enum { SCRIPT_MESSAGE = 13, SCRIPT_END = 4, SCRIPT_CMD_RETURN = 27 };

static int slatherTree(ScriptContext* script)
{
    static uint8_t message[SCRIPT_MESSAGE + 2];
    const int result = ScrCmd_SlatherHoneyTree(script);
    int i;

    if (HoneyTree_GetTreeSlatherStatus(script->field) == TREE_BARE)
    {
        box.honeyWasted++;
        return result;
    }
    for (i = 0; i < SCRIPT_MESSAGE; i++) message[i] = script->next[i];
    message[SCRIPT_MESSAGE] = SCRIPT_CMD_RETURN;
    script->next += SCRIPT_MESSAGE + SCRIPT_END;
    ScriptContext_Call(script, message);
    return result;
}
VP_HOOK(VP_HOOK_WORD | VP_PART(ITEMS_PART_HONEY), 0x020EB0F4, VP_STATIC, 0x0204346D, slatherTree);  // in gFieldScriptCommands

// --------------------------------------------------------------------------
static void field(void* fieldSystem)
{
    static uint32_t wait;
    (void)fieldSystem;
    if (wait++ & 15) return;
    box.cap = levelCap();
}

VP_FEATURE(VP_ID_ITEMS, &box, sizeof(box), 0, 0, field);
