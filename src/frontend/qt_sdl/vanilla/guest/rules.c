// The soul link rules inside the game: one encounter per area, and Pokemon
// that faint are dead. What the friend's game has to say comes in as orders
// from the emulator. See rules.h for everything this changes.
#include "vp.h"
#include "rules.h"

typedef struct { uint32_t words[59]; } Mon;     // a Pokemon in a party
typedef struct { uint32_t words[34]; } BoxMon;  // and as it is in a box

#define GetValue      ((uint32_t (*)(void* mon, int what, void* out))VP_FN(0x02074470))         // Pokemon_
#define SetValue      ((void (*)(void* mon, int what, const void* value))VP_FN(0x02074B30))
#define GetBoxValue   ((uint32_t (*)(void* mon, int what, void* out))VP_FN(0x02074570))         // BoxPokemon_
#define SetBoxValue   ((void (*)(void* mon, int what, const void* value))VP_FN(0x02074C60))
#define PartyCount    ((int (*)(const void* party))VP_FN(0x0207A0F8))
#define PartyMon      ((Mon* (*)(void* party, int slot))VP_FN(0x0207A0FC))
#define PartyRemove   ((int (*)(void* party, int slot))VP_FN(0x0207A080))
#define PartyHas      ((int (*)(void* party, int species))VP_FN(0x0207A230))
#define StoreInBox    ((int (*)(void* boxes, uint32_t box, BoxMon* mon))VP_FN(0x020798A0))      // the first free place
#define ClearInBox    ((void (*)(void* boxes, uint32_t box, uint32_t slot))VP_FN(0x02079968))
#define MonInBox      ((BoxMon* (*)(void* boxes, uint32_t box, uint32_t slot))VP_FN(0x02079C9C))
#define BoxesChanged  ((void (*)(void))VP_FN(0x02024804))       // SaveData_SetFullSaveRequired: or they aren't saved
#define SaveParty     ((void* (*)(void* save))VP_FN(0x0207A268))
#define SaveBoxes     ((void* (*)(void* save))VP_FN(0x02024420))
#define SaveBag       ((void* (*)(void* save))VP_FN(0x0207D990))
#define SaveMailbox   ((void* (*)(void* save))VP_FN(0x02028430))
#define SaveChatot    ((void* (*)(void* save))VP_FN(0x0202CC98))
#define HasItems      ((int (*)(void* bag, uint32_t pocket))VP_FN(0x0207D69C))
#define MailToMailbox ((int (*)(void* mailbox, Mon* mon, int heap))VP_FN(0x02097788))
#define ItemIsMail    ((int (*)(uint32_t item))VP_FN(0x0207D2D0))
#define ResetChatot   ((void (*)(void* cry))VP_FN(0x0202CCA8))
#define AreaOfMap     ((uint32_t (*)(int map))VP_FN(0x0203A138))        // MapHeader_GetMapLabelTextID
#define OpenText      ((void* (*)(int mode, int narc, uint32_t bank, int heap))VP_FN(0x0200B144))   // MessageLoader_
#define CloseText     ((void (*)(void* loader))VP_FN(0x0200B190))
#define GetText       ((void (*)(const void* loader, uint32_t entry, void* string))VP_FN(0x0200B1B8))
#define NewString     ((void* (*)(uint32_t length, int heap))VP_FN(0x02023790))
#define FreeString    ((void (*)(void* string))VP_FN(0x020237BC))
#define StringOut     ((void (*)(const void* string, uint16_t* out, uint32_t max))VP_FN(0x02023DF0))
#define StringIn      ((void (*)(void* string, const uint16_t* text))VP_FN(0x02023D28))

enum { SPECIES = 5, HELD_ITEM = 6, OT_ID = 7, IS_EGG = 76, MARK = 114, HP = 163, MAX_HP = 164 };
// These are ARM code
#define FS_InitFile   ((void (*)(void* file))0x020C7DA0)
#define FS_OpenFile   ((int (*)(void* file, const char* path))0x020C8080)
#define FS_ReadFile   ((int (*)(void* file, void* out, int size))0x020C81D4)
#define FS_CloseFile  ((int (*)(void* file))0x020C80C8)

enum { SPECIES_COUNT = 494, SHEDINJA = 292, CHATOT = 441, POCKET_BALLS = 2, HEAP_FIELD2 = 11, NARC_TEXT = 26, TEXT_LOCATIONS = 433 };
enum { BOXES = 18, SLOTS = 30, FIRST_GRAVE = 14 };

// FieldBattleDTO.battleType, whole or in parts
enum { WILD = 0, SAFARI = 0x20, ROAMER = 0x100, WILD_WITH_PARTNER = 0x4A,
    LINK = 0x4, FRONTIER = 0x80, PAL_PARK = 0x200, TUTORIAL = 0x400 };
enum { CAUGHT = 4 };
// Words of the game's structs
enum { FS_PROCESSES = 0, FS_SAVE = 3, FS_TASK = 4, FS_LOCATION = 7, FS_HAS_MAP = 26, FS_MAP_KIND = 28 };
enum { DTO_TYPE = 0, DTO_PARTY = 1, DTO_ENEMIES = 2, DTO_ENEMIES2 = 4, DTO_RESULT = 5, DTO_BAG = 66, DTO_AREA = 86 };

#define FIELD_SYSTEM (*(uint32_t* volatile*)0x021C07DC)
#define SAVE_DATA    (*(uint8_t* volatile*)0x021C0794)
#define NO_SLEEP     (*(volatile uint8_t*)0x021BF6E3)   // bit 0 while saving, bit 2 while others are connected
#define BATTLE_MAIN  0x0203D1BDu                        // the battle's main function

_Static_assert(sizeof(RulesSave) == RULES_SAVE_SIZE, "that is all there is");

static RulesBox box VP_SECTION(".vpshared");
static const uint8_t* knownSave;    // the save that box.ready is about
static uint32_t calm;               // free frames in a row
static uint32_t noRoom;             // every box was full for a dead one

static struct
{
    const uint32_t* dto;    // 0: none
    uint32_t counts;        // whether fainting does
    uint32_t meaning;       // of a wild one, or 0
    uint32_t area;
    uint32_t seen;          // bit per place in the party: had HP
    uint32_t fainted;       // bit per place in the party. It keeps its order during a battle
} battle;

// ---- small things ----

static int isMain(const void* p) { return ((uint32_t)p >> 24) == 2 && !((uint32_t)p & 3) && (uint32_t)p < 0x023E0000; }
static int has(const uint8_t* list, uint32_t area) { return area < RULES_AREAS && (list[area >> 3] >> (area & 7) & 1); }
static void add(uint8_t* list, uint32_t area) { if (area < RULES_AREAS) list[area >> 3] |= (uint8_t)(1 << (area & 7)); }

static void tell(int type, uint32_t area, uint32_t value, uint32_t pid)
{
    RulesEvent* e = &box.event[box.events % RULES_EVENTS];
    e->type = (uint16_t)type;
    e->area = (uint16_t)area;
    e->value = value;
    e->pid = pid;
    __asm__ volatile("" ::: "memory");
    box.events++;
}

// ---- what we keep in the save ----

static RulesSave* kept(void) { return (RulesSave*)(SAVE_DATA + RULES_SAVE_OFFSET); }

static uint32_t checksum(const RulesSave* s)
{
    const uint8_t* p = &s->version;
    const uint8_t* end = (const uint8_t*)(s + 1);
    uint32_t crc = 0xFFFF;
    int i;
    for (; p < end; p++)
        for (crc ^= *p, i = 0; i < 8; i++) crc = (crc >> 1) ^ ((crc & 1) ? 0xA001 : 0);
    return crc;
}

static void changed(void)
{
    kept()->magic = RULES_SAVE_MAGIC;
    kept()->version = RULES_SAVE_VERSION;
    kept()->crc = (uint16_t)checksum(kept());
    box.changes++;
}

// Whether the rules can go by what is in the save. All zero is a save in which
// they haven't started, and it stays like that until they do.
static int ready(void)
{
    const uint8_t* save = SAVE_DATA;
    RulesSave* s;
    if (!isMain(save)) return 0;
    if (save == knownSave && box.ready) return box.ready == RULES_READY;

    s = (RulesSave*)(save + RULES_SAVE_OFFSET);
    knownSave = save;
    if (s->magic == 0)
    {
        const uint32_t* p = (const uint32_t*)s;
        const uint32_t* end = (const uint32_t*)(s + 1);
        while (p < end && !*p) p++;
        if (p == end) { box.ready = RULES_READY; return 1; }
    }
    box.ready = (s->magic == RULES_SAVE_MAGIC && s->version == RULES_SAVE_VERSION && s->crc == checksum(s))
        ? RULES_READY : RULES_BAD_SAVE;
    return box.ready == RULES_READY;
}

static int isArmed(void) { return kept()->magic == RULES_SAVE_MAGIC && (kept()->flags & RULES_ARMED); }

// Somebody who plays alone may not even know that the rules are on
static void arm(void* bag)
{
    if ((kept()->flags & RULES_ARMED) || !box.friendHere || !HasItems(bag, POCKET_BALLS)) return;
    kept()->flags |= RULES_ARMED;
    changed();
}

// ---- the dupes clause ----

// The game's own list of what every species hatches as, for its eggs. The same
// for a whole family, such as Pichu for Raichu
static uint16_t family[SPECIES_COUNT] __attribute__((aligned(32)));

static uint32_t familyOf(uint32_t species)
{
    if (species == 0 || species >= SPECIES_COUNT) return 0;
    if (!family[1])
    {
        uint32_t file[32];      // more than an FSFile
        FS_InitFile(file);
        if (FS_OpenFile(file, "poketool/personal/pms.narc"))
        {
            FS_ReadFile(file, family, sizeof(family));
            FS_CloseFile(file);
        }
    }
    return family[species] ? family[species] : species;
}

// Whether this player caught, hatched or got one before, alive or dead. What
// the friend caught and traded over isn't ours.
static int hasFamily(uint8_t* save, uint32_t wanted)
{
    void* party = SaveParty(save);
    void* boxes = SaveBoxes(save);
    const uint32_t other = (kept()->flags & RULES_BOUND) ? kept()->friend_ : 0;
    uint32_t b, s;
    int i;
    if (!wanted) return 0;
    for (i = PartyCount(party) - 1; i >= 0; i--)
    {
        Mon* mon = PartyMon(party, i);
        if (familyOf(GetValue(mon, SPECIES, 0)) == wanted && !GetValue(mon, IS_EGG, 0)
            && (!other || GetValue(mon, OT_ID, 0) != other)) return 1;
    }
    for (b = 0; b < BOXES; b++) for (s = 0; s < SLOTS; s++)
    {
        BoxMon* mon = MonInBox(boxes, b, s);
        if (familyOf(GetBoxValue(mon, SPECIES, 0)) == wanted && !GetBoxValue(mon, IS_EGG, 0)
            && (!other || GetBoxValue(mon, OT_ID, 0) != other)) return 1;
    }
    return 0;
}

// Two come at once next to a partner. One that is new is enough for an encounter
static int isDupe(const uint32_t* dto)
{
    static const uint8_t sides[2] = { DTO_ENEMIES, DTO_ENEMIES2 };
    int i, k, any = 0;
    if (!box.dupes) return 0;
    for (k = 0; k < 2; k++)
    {
        void* party = (void*)dto[sides[k]];
        if (!isMain(party)) continue;
        for (i = PartyCount(party) - 1; i >= 0; i--)
        {
            const uint32_t species = GetValue(PartyMon(party, i), SPECIES, 0);
            if (!species) continue;
            if (!hasFamily(SAVE_DATA, familyOf(species))) return 0;
            any = 1;
        }
    }
    return any;
}

// ---- battles ----

static int countsAsEncounter(uint32_t type)
{
    return type == WILD || type == SAFARI || type == ROAMER || type == WILD_WITH_PARTNER;
}

static void battleStarts(const uint32_t* dto)
{
    const uint32_t type = dto[DTO_TYPE];
    battle.dto = dto;
    battle.counts = battle.meaning = battle.seen = battle.fainted = 0;
    battle.area = dto[DTO_AREA];
    if (!ready()) return;

    if (type & (LINK | FRONTIER | PAL_PARK | TUTORIAL)) return;     // not with one's own things
    arm((void*)dto[DTO_BAG]);
    battle.counts = kept()->flags & RULES_ARMED;
    if (!countsAsEncounter(type) || battle.area == 0 || battle.area >= RULES_AREAS) return;

    if (!battle.counts) battle.meaning = RULES_NO_BALLS;
    else if (has(kept()->used, battle.area)) battle.meaning = RULES_USED;
    else if (has(kept()->lost, battle.area)) battle.meaning = RULES_LOST;
    else if (type == SAFARI || HasItems((void*)dto[DTO_BAG], POCKET_BALLS))
        battle.meaning = isDupe(dto) ? RULES_DUPE : RULES_ENCOUNTER;
    else battle.meaning = RULES_NO_BALLS;
    box.battle = battle.meaning;
    tell(RULES_EV_BATTLE, battle.area, battle.meaning, 0);
}

static int isRefused(void) { return battle.meaning == RULES_USED || battle.meaning == RULES_LOST; }

// A Pokemon that is revived later in the battle has died all the same
static void lookForFainted(void* party)
{
    const int count = PartyCount(party);
    int i;
    for (i = 0; i < count && i < 6; i++)
    {
        Mon* mon = PartyMon(party, i);
        if (battle.fainted >> i & 1) continue;
        if (GetValue(mon, MAX_HP, 0) == 0 || GetValue(mon, IS_EGG, 0)) continue;
        if (GetValue(mon, HP, 0) != 0) battle.seen |= 1u << i;
        else if (battle.seen >> i & 1) battle.fainted |= 1u << i;
    }
}

// Every pass of the main loop, so between two steps of whatever the game does
static void frame(void)
{
    const uint32_t* fs = FIELD_SYSTEM;
    const uint32_t* child = 0;
    const uint32_t* dto = 0;
    if (isMain(SAVE_DATA)) box.save = isArmed() ? RULES_SAVE_ARMED : RULES_SAVE_PLAIN;
    if (isMain(fs) && isMain((void*)fs[FS_PROCESSES])) child = (const uint32_t*)((const uint32_t*)fs[FS_PROCESSES])[1];
    if (isMain(child) && child[1] == BATTLE_MAIN) dto = (const uint32_t*)child[6];
    if (!isMain(dto)) return;

    if (dto != battle.dto) battleStarts(dto);
    // The battle's own copy of the party is there only in this state
    if (battle.counts && child[4] == 2 && child[5] == 9 && isMain((void*)child[7]))
    {
        void* party = (void*)((const uint32_t*)child[7])[26];
        if (isMain(party)) lookForFainted(party);
    }
}

// The battle is over, and the game copies its party and bag back to the save.
// All that the battle decided goes in with it, before anything else can happen.
static void afterBattle(const uint32_t* dto, uint32_t* fs)
{
    const int same = dto == battle.dto;
    void* party;
    int i, count;
    if (same && battle.counts) lookForFainted((void*)dto[DTO_PARTY]);
    ((void (*)(const uint32_t*, uint32_t*))VP_FN(0x020526E8))(dto, fs);     // FieldBattleDTO_UpdateFieldSystem

    if (same && ready())
    {
        party = SaveParty((void*)fs[FS_SAVE]);
        count = PartyCount(party);
        for (i = 0; i < count && i < 6; i++)
        {
            const uint16_t mark = RULES_DEAD;
            Mon* mon = PartyMon(party, i);
            if (!(battle.fainted >> i & 1) || GetValue(mon, MARK, 0) == RULES_DEAD) continue;
            SetValue(mon, MARK, &mark);
            tell(RULES_EV_FAINTED, GetValue(mon, SPECIES, 0), 0, mon->words[0]);
            box.changes++;
        }
        const int caught = dto[DTO_RESULT] == CAUGHT;
        if (battle.meaning == RULES_ENCOUNTER || (battle.meaning == RULES_DUPE && caught))
        {
            add(kept()->used, battle.area);
            if (!caught) add(kept()->failed, battle.area);
            changed();
            tell(caught ? RULES_EV_CAUGHT : RULES_EV_FAILED, battle.area, dto[DTO_RESULT], 0);
        }
    }
    battle.dto = 0;
    battle.counts = battle.meaning = 0;
    box.battle = 0;
}
VP_CALL(0x02050B28, VP_STATIC, 0x020526E8, afterBattle);    // in UpdateFieldSystemFromDTO

// ---- no more balls once the area's encounter is over ----
// The bag in a battle already refuses balls when the party and every box are
// full. That is the refusal we use, with another text. The ball isn't lost.

static int ballPartyCount(const void* party) { return isRefused() ? 6 : PartyCount(party); }
VP_CALL(0x02226C0A, 13, 0x0207A0F8, ballPartyCount);        // in TryUseItem

static uint32_t ballFreeBox(const void* boxes)
{
    if (isRefused()) return BOXES;
    return ((uint32_t (*)(const void*))VP_FN(0x020799A0))(boxes);   // PCBoxes_FirstEmptyBox
}
VP_CALL(0x02226C14, 13, 0x020799A0, ballFreeBox);           // in TryUseItem

static void toGame(const char* text, uint16_t* out)
{
    for (; *text; text++)
    {
        const char c = *text;
        *out++ = (c >= 'a') ? 0x145 + c - 'a' : (c >= 'A') ? 0x12B + c - 'A' : (c == '\n') ? 0xE000
            : (c == '!') ? 0x1AB : (c == '\'') ? 0x1B3 : (c == '.') ? 0x1AE : 0x1DE;
    }
    *out = 0xFFFF;
}

static void ballText(const void* loader, uint32_t entry, void* string)
{
    uint16_t text[64];
    if (!isRefused()) { GetText(loader, entry, string); return; }
    toGame(battle.meaning == RULES_USED ? "You already had your\nencounter in this area!"
        : "This area is lost for\nyou and your friend!", text);
    StringIn(string, text);
    tell(RULES_EV_REFUSED, battle.area, battle.meaning, 0);
}
VP_CALL(0x02226C22, 13, 0x0200B1B8, ballText);              // in TryUseItem

// Safari Balls don't come from the bag. They always miss instead.
static int shakes(void* sys, void* ctx)
{
    if (isRefused()) { tell(RULES_EV_REFUSED, battle.area, battle.meaning, 0); return 0; }
    return ((int (*)(void*, void*))VP_FN(0x0224A724))(sys, ctx);    // BattleScript_CalcCatchShakes
}
VP_CALL(0x02249D2E, 16, 0x0224A724, shakes);                // in BattleScript_CatchMonTask

// ---- the dead ----

static int isDead(Mon* mon) { return GetValue(mon, MARK, 0) == RULES_DEAD; }

// Whether the party has a living Pokemon to go on with
static int hasLiving(void* party)
{
    int i;
    for (i = PartyCount(party) - 1; i >= 0; i--)
    {
        Mon* mon = PartyMon(party, i);
        if (!isDead(mon) && !GetValue(mon, IS_EGG, 0) && GetValue(mon, HP, 0) != 0) return 1;
    }
    return 0;
}

// Into the graveyard. mon is a copy. Returns the box, or -1 if every one is full
static int storeDead(void* boxes, BoxMon* mon, int last)
{
    int i;
    for (i = FIRST_GRAVE; i < BOXES; i++) if (StoreInBox(boxes, i, mon)) return i;
    for (i = FIRST_GRAVE - 1; i >= last; i--) if (StoreInBox(boxes, i, mon)) return i;
    return -1;
}

// Where a dead one stays in the party: the way out may need one that can use
// Surf or Strength. A Giratina there has another form, too.
static int isDistorted(int map) { return map == 221 || (map >= 573 && map <= 583); }

static void bury(uint8_t* save, int map)
{
    void* party = SaveParty(save);
    int i;
    noRoom = 0;
    // The last living one never goes: the game can't do without. Neither do the
    // dead, until there's a living one again.
    if (!hasLiving(party)) return;
    for (i = PartyCount(party) - 1; i >= 0; i--)
    {
        const uint32_t none = 0;
        Mon* mon = PartyMon(party, i);
        BoxMon copy;
        int where = -1, k;
        if (!isDead(mon) || GetValue(mon, IS_EGG, 0)) continue;

        // In Amity Square the game remembers which place in the party walks along
        if (*(uint16_t*)(save + 0xEF2) == 0 && !isDistorted(map)
            && (!ItemIsMail(GetValue(mon, HELD_ITEM, 0)) || MailToMailbox(SaveMailbox(save), mon, HEAP_FIELD2) != -1))
        {
            for (k = 0; k < 34; k++) copy.words[k] = mon->words[k];
            where = storeDead(SaveBoxes(save), &copy, 0);
            noRoom |= where < 0;
        }
        if (where >= 0)
        {
            PartyRemove(party, i);
            if (!PartyHas(party, CHATOT)) ResetChatot(SaveChatot(save));    // as the PC does
            tell(RULES_EV_BURIED, GetBoxValue(&copy, SPECIES, 0), where, copy.words[0]);
            box.changes++;
        }
        else if (GetValue(mon, HP, 0) != 0)
        {
            SetValue(mon, HP, &none);       // healed, but it has no place to go yet
            box.changes++;
        }
    }
}

// Never a Shedinja: it isn't linked, but has all the numbers of the one that is
static void kill(uint8_t* save, uint32_t pid, uint32_t otid)
{
    const uint16_t mark = RULES_DEAD;
    void* party = SaveParty(save);
    void* boxes = SaveBoxes(save);
    uint32_t b, s;
    int i;
    for (i = PartyCount(party) - 1; i >= 0; i--)
    {
        Mon* mon = PartyMon(party, i);
        if (mon->words[0] != pid || GetValue(mon, OT_ID, 0) != otid || GetValue(mon, IS_EGG, 0) || isDead(mon)
            || GetValue(mon, SPECIES, 0) == SHEDINJA) continue;
        SetValue(mon, MARK, &mark);
        tell(RULES_EV_KILLED, GetValue(mon, SPECIES, 0), 0, pid);
        box.changes++;
    }
    for (b = 0; b < BOXES; b++) for (s = 0; s < SLOTS; s++)
    {
        BoxMon* mon = MonInBox(boxes, b, s);
        BoxMon copy;
        uint32_t species;
        int k;
        if (mon->words[0] != pid || (species = GetBoxValue(mon, SPECIES, 0)) == 0 || species == SHEDINJA || GetBoxValue(mon, OT_ID, 0) != otid
            || GetBoxValue(mon, IS_EGG, 0) || GetBoxValue(mon, MARK, 0) == RULES_DEAD) continue;
        SetBoxValue(mon, MARK, &mark);
        BoxesChanged();
        tell(RULES_EV_KILLED, species, 0, pid);
        box.changes++;
        if (b >= FIRST_GRAVE) continue;
        for (k = 0; k < 34; k++) copy.words[k] = mon->words[k];
        k = storeDead(boxes, &copy, BOXES);
        if (k < 0) continue;                // the graveyard is full: it stays where it is
        ClearInBox(boxes, b, s);
        tell(RULES_EV_BURIED, species, k, pid);
    }
}

// For an area that is opened again. It stays where it is
static void revive(uint8_t* save, uint32_t pid, uint32_t otid)
{
    const uint16_t none = 0;
    void* party = SaveParty(save);
    void* boxes = SaveBoxes(save);
    uint32_t b, s;
    int i;
    for (i = PartyCount(party) - 1; i >= 0; i--)
    {
        Mon* mon = PartyMon(party, i);
        if (mon->words[0] != pid || GetValue(mon, OT_ID, 0) != otid || !isDead(mon) || GetValue(mon, SPECIES, 0) == SHEDINJA) continue;
        SetValue(mon, MARK, &none);
        tell(RULES_EV_REVIVED, GetValue(mon, SPECIES, 0), -1, pid);
        box.changes++;
    }
    for (b = 0; b < BOXES; b++) for (s = 0; s < SLOTS; s++)
    {
        BoxMon* mon = MonInBox(boxes, b, s);
        uint32_t species;
        if (mon->words[0] != pid || (species = GetBoxValue(mon, SPECIES, 0)) == 0 || species == SHEDINJA
            || GetBoxValue(mon, OT_ID, 0) != otid || GetBoxValue(mon, MARK, 0) != RULES_DEAD) continue;
        SetBoxValue(mon, MARK, &none);
        BoxesChanged();
        tell(RULES_EV_REVIVED, species, b, pid);
        box.changes++;
    }
}

// ---- in the overworld ----

// Nobody but us is about to touch the party or the boxes
static int isFree(const uint32_t* fs)
{
    const uint32_t* processes = (const uint32_t*)fs[FS_PROCESSES];
    int map;
    if ((uint8_t*)fs[FS_SAVE] != SAVE_DATA || fs[FS_TASK] || !fs[FS_HAS_MAP] || fs[FS_MAP_KIND]) return 0;
    if (!processes[0] || processes[1] || processes[2] || NO_SLEEP) return 0;
    // The Battle Frontier remembers places in the party between challenges
    map = *(const int*)fs[FS_LOCATION];
    return !((map >= 326 && map <= 331) || map == 493 || (map >= 559 && map <= 565));
}

static void follow(uint8_t* save, const RulesOrders* o)
{
    RulesSave* s = kept();
    uint32_t i;
    int different = 0;
    if (o->bind && !((s->flags & RULES_BOUND) && s->friend_ == o->friend_))
    {
        s->flags |= RULES_BOUND;
        s->friend_ = o->friend_;
        different = 1;
    }
    for (i = 0; i < RULES_BYTES; i++)
    {
        different |= (s->failed[i] | s->lost[i] | s->died[i]) & o->open[i];
        different |= s->used[i] & o->unuse[i];
        s->used[i] &= ~o->unuse[i];
        s->failed[i] &= ~o->open[i];
        s->lost[i] &= ~o->open[i];
        s->died[i] &= ~o->open[i];
    }
    for (i = 0; i < RULES_BYTES; i++)
    {
        const uint8_t lost = o->setLost ? o->lost[i] : s->lost[i];
        const uint8_t failed = s->failed[i] | (o->failed[i] & ~s->used[i]);   // not if we just caught one there
        const uint8_t used = s->used[i] | o->used[i] | failed;
        different |= lost != s->lost[i] || failed != s->failed[i] || used != s->used[i];
        s->lost[i] = lost;
        s->failed[i] = failed;
        s->used[i] = used;
    }
    for (i = 0; i < RULES_KEY_BYTES; i++)
    {
        different |= o->died[i] & ~s->died[i];
        s->died[i] |= o->died[i];
    }
    if (o->switched && !(s->flags & RULES_SWITCHED) == (o->switched == 1))
    {
        s->flags ^= RULES_SWITCHED;
        different = 1;
    }
    if (different) changed();
    for (i = 0; i < RULES_REVIVES; i++) if (o->revive[i].pid || o->revive[i].otid) revive(save, o->revive[i].pid, o->revive[i].otid);
    for (i = 0; i < o->kills && i < RULES_KILLS; i++) kill(save, o->kill[i].pid, o->kill[i].otid);
}

static void readName(uint32_t area)
{
    void* loader = OpenText(1, NARC_TEXT, TEXT_LOCATIONS, HEAP_FIELD2);
    void* string;
    if (!loader) return;
    string = NewString(64, HEAP_FIELD2);
    if (string)
    {
        uint16_t text[65];
        int i;
        GetText(loader, area, string);
        StringOut(string, text, 65);
        for (i = 0; i < RULES_NAME - 1 && text[i] != 0xFFFF; i++) box.name[i] = text[i];
        box.name[i] = 0xFFFF;
        __asm__ volatile("" ::: "memory");
        box.nameOf = area;
        FreeString(string);
    }
    CloseText(loader);
}

static void field(void* fieldSystem)
{
    const uint32_t* fs = fieldSystem;
    uint8_t* save = SAVE_DATA;
    int map;
    if (!isFree(fs)) { calm = 0; return; }
    if (++calm < 3 || !ready()) return;
    battle.dto = 0;
    box.battle = 0;
    map = *(const int*)fs[FS_LOCATION];
    box.area = AreaOfMap(map);

    // Before the rules start in it, nothing here touches the save. Even looking
    // for the dead would: the game takes a Pokemon's encryption off for that
    if (!isArmed()) box.done = box.orders.seq;
    else if (box.orders.seq != box.done)
    {
        follow(save, &box.orders);
        bury(save, map);
        __asm__ volatile("" ::: "memory");
        box.done = box.orders.seq;
    }
    else if ((calm & (noRoom ? 255 : 7)) == 3) bury(save, map);     // looking for room takes a while
    if ((calm & 31) == 5) arm(SaveBag(save));
    if (box.nameWanted && box.nameWanted < RULES_AREAS && box.nameWanted != box.nameOf) readName(box.nameWanted);

    __asm__ volatile("" ::: "memory");
    box.freeFrames++;
}

VP_FEATURE(VP_ID_RULES, &box, sizeof(box), 0, frame, field);
