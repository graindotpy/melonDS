// The quick menu: Select opens it while walking around. It has an endless
// Repel, healing, the PC, status conditions, happiness, Rotom's forms, raising everyone
// to the level cap, earlier moves and skipped evolutions.
//
// It is one of the game's own field tasks, like the X menu. So it can't open in a
// battle, a conversation or a scene, and nothing else goes on while it is open.
// The party screen, PC, move and evolution screens in it are the game's own.
#include "vp.h"
#include "menu.h"
#include "items.h"
#include "rules.h"

static MenuBox box VP_SECTION(".vpshared");

typedef void Mon;
typedef void BoxMon;
typedef void Task;
typedef void String;
typedef struct { uint16_t method, param, target; } Evolution;
typedef struct
{
    void* before[2];
    void* bgConfig;
    void* save;
    Task* task;
    void* between[2];
    const int* location;    // begins with the map's number
    void* more[6];
    void* mapObjects;
    void* player;
} Field;
typedef struct { uint32_t words[4]; } Window;
typedef struct { void* choices; Window* window; uint8_t font, columns, rows, flags; } MenuTemplate;
typedef struct { uint8_t layer, left, top, width, height, palette; uint16_t tile; } WindowTemplate;
typedef struct { void* save; int mode; int journal; } StorageSession;
typedef struct
{
    Mon* mon;
    void *trainer, *options;
    uint16_t *moves, cursor, list;
    uint8_t contest, tutor, keptOldMove, slot;
} MoveReminder;

enum
{
    HEAP_APPLICATION = 3, HEAP_FIELD = 11, HEAP_EVOLUTION = 73, HEAP_EVOLUTION_SIZE = 0x30000,
    KEY_A = 1, KEY_B = 2, KEY_SELECT = 4, KEY_START = 8, KEY_R = 0x100, KEY_L = 0x200, KEY_X = 0x400, KEY_Y = 0x800,
    MOVE_STATE_NONE = 0, MOVE_STATE_END = 3,
    LAYER = 3, FRAME_TILE = 1024 - 30 - 9, FRAME_PALETTE = 11, TEXT_PALETTE = 12, MESSAGE_TILE = 567,
    FONT_MESSAGE = 1, NOTHING_CHOSEN = -1, CANCEL = -2,
    PARTY = 6, NO_SLOT = 7, BOXES = 18, BOX_SIZE = 30, MOVES = 4, MAX_LEVEL = 100, MAX_HAPPINESS = 255, MAX_EVOLUTIONS = 7,
    MOVES_END = 0xFFFF, MAX_OLD_MOVES = 80, SPECIES_COUNT = 493, SPECIES_SHAYMIN = 492, SPECIES_ROTOM = 479, ROTOM_FORMS = 6,

    MON_SPECIES = 5, MON_EXP = 8, MON_HAPPINESS = 9, MON_ABILITY = 10, MON_MOVE1 = 54, MON_MOVE1_PP = 58, MON_MOVE1_PP_UPS = 62,
    MON_IS_EGG = 76, MON_FORM = 112, MON_RULES_MARK = 114, MON_NICKNAME = 117, MON_STATUS = 160, MON_LEVEL = 161,
    MON_HP = 163, MON_MAX_HP = 164, MON_EXISTS = 172, MON_TYPE1 = 177, MON_TYPE2 = 178,

    TYPE_POISON = 3, TYPE_STEEL = 8, TYPE_FIRE = 10, TYPE_ICE = 15,
    ABILITY_LIMBER = 7, ABILITY_INSOMNIA = 15, ABILITY_IMMUNITY = 17, ABILITY_MAGMA_ARMOR = 40,
    ABILITY_WATER_VEIL = 41, ABILITY_VITAL_SPIRIT = 72,

    SOUND_CHOICE = 1501, SOUND_REPEL = 1504, SOUND_HEAL = 1516, SOUND_OPEN = 1533,
    SOUND_PC_ON = 1548, SOUND_PC_OFF = 1550, MUSIC_EVOLUTION = 1141,

    MAP_AMITY_SQUARE = 253
};

#define pressedKeys (*(volatile uint32_t*)(0x021BF67C + 0x48))
#define heldKeys    (*(volatile uint32_t*)(0x021BF67C + 0x44))

#define FieldInput_Process          ((int (*)(const void*, Field*))VP_FN(0x021D1DA4))
#define FieldSystem_CreateTask      ((void (*)(Field*, int (*)(Task*), void*))VP_FN(0x02050904))
#define FieldTask_GetFieldSystem    ((Field* (*)(Task*))VP_FN(0x02050A60))
#define FieldTransition_FadeOutAndFinishMap ((void (*)(Task*))VP_FN(0x02055974))
#define FieldTransition_StartMap    ((void (*)(Task*))VP_FN(0x02055868))
#define FieldTransition_FadeIn      ((void (*)(Task*))VP_FN(0x020558F0))
#define FieldSystem_IsRunningApplication ((int (*)(Field*))VP_FN(0x020509B4))
#define FieldSystem_IsInValidLocation ((int (*)(Field*))VP_FN(0x0203A9C8))
#define FieldSystem_IsInBattleTowerSalon ((int (*)(Field*))VP_FN(0x0206C0D0))
#define SystemFlag_CheckSafariGameActive ((int (*)(void*))VP_FN(0x0206AE5C))
#define SystemFlag_CheckInPalPark   ((int (*)(void*))VP_FN(0x0206AE8C))
#define MapHeader_GetMapEvolutionMethod ((int (*)(int))VP_FN(0x0203A354))
#define MapObjectMan_PauseAllMovement ((void (*)(void*))VP_FN(0x02062C48))
#define MapObjectMan_UnpauseAllMovement ((void (*)(void*))VP_FN(0x02062C78))
#define PlayerAvatar_CheckForceStopMovement ((int (*)(void*))VP_FN(0x0205F588))
#define PlayerAvatar_ForceStopMovement ((void (*)(void*, int))VP_FN(0x0205F5E4))
#define PlayerAvatar_GetFacingDir   ((int (*)(void*))VP_FN(0x0205EA78))
#define PlayerAvatar_GetPlayerMoveState ((int (*)(void*))VP_FN(0x0205EB14))
#define SpecialEncounter_RepelStepsEmpty ((int (*)(void*))VP_FN(0x0202D9D8))
#define Sound_PlayEffect            ((void (*)(uint16_t))VP_FN(0x02005748))
#define Sound_StopWaveOutAndSequences ((void (*)(void))VP_FN(0x0200569C))
#define Sound_StopBGM               ((void (*)(uint16_t, int))VP_FN(0x020055D0))
#define Sound_SetScene              ((void (*)(int))VP_FN(0x02004234))
#define FieldBGM_PlayEffectiveForMapHeader ((void (*)(Field*, int))VP_FN(0x020556A0))

#define Heap_Create                 ((int (*)(int, int, uint32_t))VP_FN(0x02017FC8))
#define Heap_Destroy                ((void (*)(int))VP_FN(0x0201807C))
#define Heap_Free                   ((void (*)(void*))VP_FN(0x020181C4))
#define Window_Add                  ((void (*)(void*, Window*, uint8_t, uint8_t, uint8_t, uint8_t, uint8_t, uint8_t, uint16_t))VP_FN(0x0201A7E8))
#define Window_Remove               ((void (*)(Window*))VP_FN(0x0201A8FC))
#define Window_ScheduleCopyToVRAM   ((void (*)(Window*))VP_FN(0x0201A9A4))
#define Window_DrawStandardFrame    ((void (*)(Window*, uint8_t, uint16_t, uint8_t))VP_FN(0x0200DC48))
#define Window_EraseStandardFrame   ((void (*)(Window*, uint8_t))VP_FN(0x0200DC9C))
#define Window_EraseMessageBox      ((void (*)(Window*, uint8_t))VP_FN(0x0200E084))
#define LoadStandardWindowGraphics  ((void (*)(void*, uint8_t, uint16_t, uint8_t, uint8_t, int))VP_FN(0x0200DAA4))
#define Bg_ScheduleTilemapTransfer  ((void (*)(void*, uint8_t))VP_FN(0x0201C3C0))
#define StringList_New              ((void* (*)(uint32_t, int))VP_FN(0x02013A04))
#define StringList_Free             ((void (*)(void*))VP_FN(0x02013A3C))
#define StringList_AddFromString    ((void (*)(void*, const String*, uint32_t))VP_FN(0x02013A6C))
#define String_Init                 ((String* (*)(uint32_t, uint32_t))VP_FN(0x02023790))
#define String_Free                 ((void (*)(String*))VP_FN(0x020237BC))
#define String_CopyChars            ((void (*)(String*, const uint16_t*))VP_FN(0x02023D28))
#define String_GetData              ((const uint16_t* (*)(const String*))VP_FN(0x02023E2C))
#define MessageUtil_SpeciesName     ((String* (*)(uint32_t, uint32_t))VP_FN(0x0200B32C))
#define MessageUtil_MoveName        ((String* (*)(uint32_t, uint32_t))VP_FN(0x0200B2EC))
#define Menu_New                    ((void* (*)(const MenuTemplate*, uint8_t, uint8_t, uint8_t, uint8_t, uint32_t))VP_FN(0x02001AF4))
#define Menu_Free                   ((void (*)(void*, uint8_t*))VP_FN(0x02001BC4))
#define Menu_ProcessInputWithSound  ((int (*)(void*, uint16_t))VP_FN(0x02001C94))
#define Menu_MakeYesNoChoice        ((void* (*)(void*, const WindowTemplate*, uint16_t, uint8_t, uint32_t))VP_FN(0x02002100))
#define Menu_ProcessInputAndHandleExit ((int (*)(void*, uint32_t))VP_FN(0x02002114))
#define FieldMessage_LoadTextPalettes ((void (*)(int, uint32_t))VP_FN(0x0205D8CC))
#define FieldMessage_AddWindow      ((void (*)(void*, Window*, uint32_t))VP_FN(0x0205D8F4))
#define FieldMessage_DrawWindow     ((void (*)(Window*, const void*))VP_FN(0x0205D944))
#define FieldMessage_Print          ((uint8_t (*)(Window*, String*, const void*, uint8_t))VP_FN(0x0205D994))
#define FieldMessage_FinishedPrinting ((uint8_t (*)(uint8_t))VP_FN(0x0205DA04))

#define SaveData_GetOptions         ((void* (*)(void*))VP_FN(0x02025E44))
#define SaveData_GetTrainerInfo     ((void* (*)(void*))VP_FN(0x02025E38))
#define SaveData_GetParty           ((void* (*)(void*))VP_FN(0x0207A268))
#define SaveData_GetPCBoxes         ((void* (*)(void*))VP_FN(0x02024420))
#define SaveData_GetPokedex         ((void* (*)(void*))VP_FN(0x02027560))
#define SaveData_GetBag             ((void* (*)(void*))VP_FN(0x0207D990))
#define SaveData_GetGameRecords     ((void* (*)(void*))VP_FN(0x0202CD88))
#define SaveData_GetPoketch         ((void* (*)(void*))VP_FN(0x02056B24))
#define SaveData_GetVarsFlags       ((void* (*)(void*))VP_FN(0x020507E4))
#define SaveData_SetFullSaveRequired ((void (*)(void))VP_FN(0x02024804))
#define FieldSystem_OpenPokemonStorage ((void (*)(Field*, StorageSession*))VP_FN(0x0203D754))
#define FieldSystem_OpenPartyMenu_SelectPokemon ((void* (*)(int, Field*))VP_FN(0x0203D3C0))
#define PartyMenu_GetSelectedSlot   ((int (*)(void*))VP_FN(0x0203D408))
#define FieldSystem_OpenMoveReminderMenu ((void (*)(Field*, MoveReminder*))VP_FN(0x0203E284))
#define PokemonSummaryScreen_ShowContestData ((int (*)(void*))VP_FN(0x0208C324))
#define FieldSystem_OpenSummaryScreenTeachMove ((void* (*)(int, Field*, uint16_t, uint16_t))VP_FN(0x0203E63C))
#define PokemonSummary_GetSelectedMoveSlot ((int (*)(void*))VP_FN(0x0203D750))
#define Pokedex_Capture             ((void (*)(void*, Mon*))VP_FN(0x0202736C))
#define Party_GetCurrentCount       ((int (*)(void*))VP_FN(0x0207A0F8))
#define Party_GetPokemonBySlotIndex ((Mon* (*)(void*, int))VP_FN(0x0207A0FC))
#define PCBoxes_GetBoxMonAt         ((BoxMon* (*)(void*, uint32_t, uint32_t))VP_FN(0x02079C9C))
#define Pokemon_GetValue            ((uint32_t (*)(Mon*, int, void*))VP_FN(0x02074470))
#define Pokemon_SetValue            ((void (*)(Mon*, int, const void*))VP_FN(0x02074B30))
#define BoxPokemon_GetValue         ((uint32_t (*)(BoxMon*, int, void*))VP_FN(0x02074570))
#define BoxPokemon_SetValue         ((void (*)(BoxMon*, int, const void*))VP_FN(0x02074C60))
#define Pokemon_FromBoxPokemon      ((void (*)(BoxMon*, Mon*))VP_FN(0x020774C8))
#define Pokemon_CalcLevelAndStats   ((void (*)(Mon*))VP_FN(0x0207418C))
#define Pokemon_SetRotomForm        ((int (*)(Mon*, int, int))VP_FN(0x02077C20))
#define Pokemon_GetSpeciesBaseExpAt ((uint32_t (*)(int, int))VP_FN(0x02075AD0))
#define Pokemon_GetEvolutionTargetSpecies ((uint16_t (*)(void*, Mon*, uint8_t, uint16_t, int*))VP_FN(0x02076B94))
#define Pokemon_GetBaseSpeciesFromPersonalData ((uint16_t (*)(uint16_t))VP_FN(0x02076F84))
#define Pokemon_LoadLevelUpMovesOf  ((void (*)(int, int, uint16_t*))VP_FN(0x02077D28))
#define LoadSpeciesEvolutions       ((void (*)(int, Evolution*))VP_FN(0x0207821C))
#define MoveTable_CalcMaxPP         ((uint8_t (*)(uint16_t, uint8_t))VP_FN(0x020790DC))
#define Evolution_Begin             ((void* (*)(void*, Mon*, int, void*, int, void*, void*, void*, void*, int, int, int))VP_FN(0x0207AE68))
#define Evolution_IsDone            ((int (*)(void*))VP_FN(0x0207B0D0))
#define Evolution_Free              ((void (*)(void*))VP_FN(0x0207B0E0))

// ---- steps that take more than a frame ------------------------------------
// A function between STEPS and END_STEPS goes on where it was at the next call.
// It returns 1 once it is through, and then starts over. What it still needs after
// a wait has to be static, and no wait may stand inside a switch.
#define STEPS       static uint16_t at; switch (at) { case 0:
#define NEXT_FRAME  do { at = __LINE__; return 0; case __LINE__:; } while (0)
#define WAIT(what)  do { at = __LINE__; __attribute__((fallthrough)); case __LINE__: if (!(what)) return 0; } while (0)
#define END_STEPS   } at = 0; return 1

static Field* field;
static Task* task;

// ---- words ---------------------------------------------------------------
static uint16_t text[256];
static int textLen;

static void putChar(uint16_t c)
{
    if (textLen < (int)(sizeof(text) / sizeof(text[0])) - 1) text[textLen++] = c;
    text[textLen] = 0xFFFF;
}

// In the game's own characters. '#' is the e of Pokemon, and '|' waits for a
// button and clears the message.
static void put(const char* s)
{
    static const struct { char c; uint16_t code; } others[] = {
        { ' ', 0x1DE }, { '#', 0x188 }, { '!', 0x1AB }, { '?', 0x1AC }, { ',', 0x1AD }, { '.', 0x1AE },
        { '/', 0x1B1 }, { '\'', 0x1B3 }, { '-', 0x1BE }, { ':', 0x1C4 }, { '\n', 0xE000 }, { '|', 0x25BC } };
    for (; *s; s++)
    {
        const char c = *s;
        unsigned int i;
        if (c >= '0' && c <= '9') putChar(0x121 + c - '0');
        else if (c >= 'A' && c <= 'Z') putChar(0x12B + c - 'A');
        else if (c >= 'a' && c <= 'z') putChar(0x145 + c - 'a');
        else for (i = 0; i < sizeof(others) / sizeof(others[0]); i++) if (others[i].c == c) putChar(others[i].code);
    }
}

static void putNumber(unsigned int n)
{
    if (n >= 10) putNumber(n / 10);
    putChar(0x121 + n % 10);
}

static void putChars(const uint16_t* s)
{
    while (*s != 0xFFFF) putChar(*s++);
}

static void putName(Mon* mon)
{
    uint16_t name[12];
    name[0] = 0xFFFF;
    Pokemon_GetValue(mon, MON_NICKNAME, name);
    name[11] = 0xFFFF;
    putChars(name);
}

static void putSpecies(int species)
{
    String* name = MessageUtil_SpeciesName(species, HEAP_FIELD);
    putChars(String_GetData(name));
    String_Free(name);
}

static void putMove(int move)
{
    String* name = MessageUtil_MoveName(move, HEAP_FIELD);
    putChars(String_GetData(name));
    String_Free(name);
}

static void begin(const char* s) { textLen = 0; put(s); }

static String* makeString(void)
{
    String* s = String_Init(textLen + 1, HEAP_FIELD);
    String_CopyChars(s, text);
    return s;
}

// ---- a message at the bottom, as in a conversation ------------------------
static Window messageWindow;

static int printMessage(void)
{
    static String* string;
    static uint8_t printer;
    const void* options = SaveData_GetOptions(field->save);
    STEPS;
    FieldMessage_LoadTextPalettes(0, 1);
    FieldMessage_AddWindow(field->bgConfig, &messageWindow, LAYER);
    FieldMessage_DrawWindow(&messageWindow, options);
    string = makeString();
    printer = FieldMessage_Print(&messageWindow, string, options, 1);
    WAIT(FieldMessage_FinishedPrinting(printer));
    String_Free(string);
    END_STEPS;
}

static void closeMessage(void)
{
    Window_EraseMessageBox(&messageWindow, 0);
    Window_Remove(&messageWindow);
}

// Shows what begin() and put() wrote until A or B
static int say(void)
{
    STEPS;
    WAIT(printMessage());
    NEXT_FRAME;         // the button that hurried the text along doesn't count
    WAIT(pressedKeys & (KEY_A | KEY_B));
    Sound_PlayEffect(SOUND_CHOICE);
    closeMessage();
    NEXT_FRAME;
    END_STEPS;
}

// The same with Yes and No. The answer is in `yes`.
static int yes;
static int ask(void)
{
    static const WindowTemplate place = { LAYER, 25, 13, 6, 4, 13, 543 };
    static void* menu;
    static int answer;
    STEPS;
    WAIT(printMessage());
    LoadStandardWindowGraphics(field->bgConfig, LAYER, FRAME_TILE, FRAME_PALETTE, 1, HEAP_FIELD);
    menu = Menu_MakeYesNoChoice(field->bgConfig, &place, FRAME_TILE, FRAME_PALETTE, HEAP_FIELD);
    NEXT_FRAME;
    WAIT((answer = Menu_ProcessInputAndHandleExit(menu, HEAP_FIELD)) != NOTHING_CHOSEN);
    yes = answer == 0;
    closeMessage();
    Bg_ScheduleTilemapTransfer(field->bgConfig, LAYER);
    NEXT_FRAME;
    END_STEPS;
}

// ---- a list on the right, as the X menu ------------------------------------
static struct { void *strings, *menu; Window window; int count, chosen; } list;

static void beginList(int most)
{
    list.strings = StringList_New(most, HEAP_FIELD);
    list.count = 0;
}

// What begin() and put() wrote becomes an entry
static void addEntry(int value)
{
    String* string = makeString();
    StringList_AddFromString(list.strings, string, value);
    String_Free(string);
    list.count++;
}

static void add(const char* s, int value)
{
    begin(s);
    addEntry(value);
}

// Puts the value of what was picked into list.chosen, or CANCEL
static int chooseFrom(int width, uint8_t* cursor)
{
    MenuTemplate t;
    STEPS;
    Window_Add(field->bgConfig, &list.window, LAYER, 31 - width, 1, width, list.count * 2, TEXT_PALETTE,
        MESSAGE_TILE - width * list.count * 2);
    LoadStandardWindowGraphics(field->bgConfig, LAYER, FRAME_TILE, FRAME_PALETTE, 1, HEAP_FIELD);
    Window_DrawStandardFrame(&list.window, 1, FRAME_TILE, FRAME_PALETTE);
    t.choices = list.strings;
    t.window = &list.window;
    t.font = FONT_MESSAGE;
    t.columns = 1;
    t.rows = list.count;
    t.flags = 1 << 6;       // no extra line spacing, with a cursor, and round from the last to the first
    list.menu = Menu_New(&t, 10, 0, *cursor, HEAP_FIELD, KEY_B | KEY_SELECT);
    Window_ScheduleCopyToVRAM(&list.window);
    NEXT_FRAME;         // the button that led here doesn't count
    WAIT((list.chosen = Menu_ProcessInputWithSound(list.menu, SOUND_CHOICE)) != NOTHING_CHOSEN);
    Menu_Free(list.menu, cursor);
    StringList_Free(list.strings);
    Window_EraseStandardFrame(&list.window, 0);
    Window_Remove(&list.window);
    Bg_ScheduleTilemapTransfer(field->bgConfig, LAYER);
    END_STEPS;
}

// ---- to the game's own screens and back -----------------------------------
static int leaveMap(void)
{
    STEPS;
    FieldTransition_FadeOutAndFinishMap(task);
    NEXT_FRAME;
    END_STEPS;
}

static int backToMap(void)
{
    STEPS;
    FieldTransition_StartMap(task);
    NEXT_FRAME;
    MapObjectMan_PauseAllMovement(field->mapObjects);
    FieldTransition_FadeIn(task);
    NEXT_FRAME;
    NEXT_FRAME;         // or a message that follows shows up half drawn
    END_STEPS;
}

static int slot;

static void* party(void) { return SaveData_GetParty(field->save); }
static Mon* picked(void) { return Party_GetPokemonBySlotIndex(party(), slot); }

// From the map to the party screen, and stays there. The answer is in `slot`: -1 for none.
static int pickMon(void)
{
    static void* screen;
    STEPS;
    WAIT(leaveMap());
    screen = FieldSystem_OpenPartyMenu_SelectPokemon(0, field);
    NEXT_FRAME;
    WAIT(!FieldSystem_IsRunningApplication(field));
    slot = PartyMenu_GetSelectedSlot(screen);
    Heap_Free(screen);
    if (slot >= Party_GetCurrentCount(party())) slot = -1;
    END_STEPS;
}

// ---- Pokemon ---------------------------------------------------------------
static uint32_t get(Mon* mon, int what) { return Pokemon_GetValue(mon, what, 0); }
static void set(Mon* mon, int what, uint32_t value) { Pokemon_SetValue(mon, what, &value); }

// A real Pokemon that isn't an egg, nor dead by the soul link rules
static int mayChangeBox(BoxMon* mon)
{
    return BoxPokemon_GetValue(mon, MON_EXISTS, 0) && !BoxPokemon_GetValue(mon, MON_IS_EGG, 0)
        && BoxPokemon_GetValue(mon, MON_RULES_MARK, 0) != RULES_DEAD;
}
static int mayChange(Mon* mon) { return mayChangeBox(mon); }     // a party Pokemon begins with its boxed form

static int healParty(void)
{
    static int healed;
    int i, j;
    STEPS;
    healed = 0;
    for (i = 0; i < Party_GetCurrentCount(party()); i++)
    {
        Mon* mon = Party_GetPokemonBySlotIndex(party(), i);
        if (!mayChange(mon)) continue;
        healed++;
        set(mon, MON_HP, get(mon, MON_MAX_HP));
        set(mon, MON_STATUS, 0);
        for (j = 0; j < MOVES; j++)
        {
            const uint32_t move = get(mon, MON_MOVE1 + j);
            if (move) set(mon, MON_MOVE1_PP + j, MoveTable_CalcMaxPP(move, get(mon, MON_MOVE1_PP_UPS + j)));
        }
    }
    if (healed) Sound_PlayEffect(SOUND_HEAL);
    begin(healed ? "Your party is fully healed." : "Nobody in your party can be healed.");
    WAIT(say());
    END_STEPS;
}

// ---- status conditions ------------------------------------------------------
enum { NO_STATUS = 0, POISON = 8, BURN = 0x10, FREEZE = 0x20, PARALYSIS = 0x40, BAD_POISON = 0x80, SLEEP = 1 };

static int isImmune(Mon* mon, int status)
{
    const uint32_t ability = get(mon, MON_ABILITY);
    const uint32_t type1 = get(mon, MON_TYPE1), type2 = get(mon, MON_TYPE2);
    #define IS(type) (type1 == (type) || type2 == (type))
    if (status == POISON || status == BAD_POISON) return IS(TYPE_POISON) || IS(TYPE_STEEL) || ability == ABILITY_IMMUNITY;
    if (status == BURN) return IS(TYPE_FIRE) || ability == ABILITY_WATER_VEIL;
    if (status == PARALYSIS) return ability == ABILITY_LIMBER;
    if (status == SLEEP) return ability == ABILITY_INSOMNIA || ability == ABILITY_VITAL_SPIRIT;
    // Freezing would also have to turn a Sky Forme Shaymin back
    if (status == FREEZE) return IS(TYPE_ICE) || ability == ABILITY_MAGMA_ARMOR
        || (get(mon, MON_SPECIES) == SPECIES_SHAYMIN && get(mon, MON_FORM));
    #undef IS
    return 0;
}

static int giveStatus(void)
{
    static uint8_t cursor, turns;
    static int status;
    int i;
    STEPS;
    WAIT(pickMon());
    WAIT(backToMap());
    if (slot < 0) goto done;
    if (!mayChange(picked()) || !get(picked(), MON_HP))
    {
        begin("That won't work on an Egg\nor a fainted Pok#mon.");
        WAIT(say());
        goto done;
    }
    beginList(8);
    add("Burn", BURN);
    add("Poison", POISON);
    add("Bad poison", BAD_POISON);
    add("Paralysis", PARALYSIS);
    add("Freeze", FREEZE);
    add("Sleep", SLEEP);
    add("No status", NO_STATUS);
    add("Cancel", CANCEL);
    WAIT(chooseFrom(12, &cursor));
    status = list.chosen;
    if (status == CANCEL) goto done;
    if (isImmune(picked(), status))
    {
        begin("");
        putName(picked());
        put(" can't get\nthat status.");
        WAIT(say());
        goto done;
    }
    if (status == SLEEP)
    {
        beginList(5);
        for (i = 1; i <= 4; i++)
        {
            begin("");
            putNumber(i);
            put((i == 1) ? " turn" : " turns");
            addEntry(i);
        }
        add("Cancel", CANCEL);
        WAIT(chooseFrom(12, &turns));
        if (list.chosen == CANCEL) goto done;
        status = list.chosen + 1;       // the turn it wakes up in counts too
    }
    set(picked(), MON_STATUS, status);
    begin("");
    putName(picked());
    if (status == NO_STATUS) put(" has no status\ncondition now.");
    else if (status == BURN) put(" is burned now.");
    else if (status == POISON) put(" is poisoned now.");
    else if (status == BAD_POISON) put(" is badly\npoisoned now.");
    else if (status == PARALYSIS) put(" is paralyzed now.");
    else if (status == FREEZE) put(" is frozen now.");
    else
    {
        put(" will sleep for\n");
        putNumber(status - 1);
        put((status == 2) ? " turn in battle." : " turns in battle.");
    }
    WAIT(say());
done:
    cursor = turns = 0;
    END_STEPS;
}

// ---- happiness -----------------------------------------------------------------
static int maxHappiness(void)
{
    STEPS;
    WAIT(pickMon());
    WAIT(backToMap());
    if (slot < 0) goto done;
    // For an Egg, the same number says how long it takes to hatch
    if (!mayChange(picked())) begin("That won't work on an Egg\nor a Pok#mon that has died.");
    else
    {
        begin("");
        putName(picked());
        if (get(picked(), MON_HAPPINESS) == MAX_HAPPINESS) put(" is already\nas happy as can be.");
        else
        {
            set(picked(), MON_HAPPINESS, MAX_HAPPINESS);
            Sound_PlayEffect(SOUND_HEAL);
            put(" is as happy\nas can be now.");
        }
    }
    WAIT(say());
done:
    END_STEPS;
}

// ---- Rotom's forms ---------------------------------------------------------------
// As the appliances in Rotom's room do it: each form brings a move, which takes the
// place of the last form's and goes when Rotom is normal again.
static const char* const rotomForms[ROTOM_FORMS] = { "Normal Rotom", "Heat Rotom", "Wash Rotom", "Frost Rotom", "Fan Rotom", "Mow Rotom" };
static const uint16_t rotomMoves[ROTOM_FORMS] = { 0, 315, 56, 59, 403, 437 };

static int isRotom(Mon* mon) { return get(mon, MON_SPECIES) == SPECIES_ROTOM && mayChange(mon); }

// How many can change, and the first of them in `slot`
static int findRotoms(void)
{
    int i, count = 0;
    for (i = Party_GetCurrentCount(party()) - 1; i >= 0; i--)
        if (isRotom(Party_GetPokemonBySlotIndex(party(), i))) slot = i, count++;
    return count;
}

// Whether it knows four moves and none of them is a form's, so that one has to go
static int mustForget(Mon* mon)
{
    int i, j;
    for (i = 0; i < MOVES; i++)
    {
        const uint32_t move = get(mon, MON_MOVE1 + i);
        for (j = 0; j < ROTOM_FORMS; j++) if (move == rotomMoves[j]) return 0;
    }
    return 1;
}

static int changeRotom(void)
{
    static uint8_t cursor;
    static int form, forgotten;
    static void* screen;
    int i;
    STEPS;
    if (findRotoms() > 1)
    {
        WAIT(pickMon());
        WAIT(backToMap());
        if (slot < 0) goto done;
        if (!isRotom(picked()))
        {
            begin("That one can't change its form.");
            WAIT(say());
            goto done;
        }
    }
    beginList(ROTOM_FORMS + 1);
    for (i = 0; i < ROTOM_FORMS; i++) if (i != (int)get(picked(), MON_FORM)) add(rotomForms[i], i);
    add("Cancel", CANCEL);
    WAIT(chooseFrom(14, &cursor));
    form = list.chosen;
    if (form == CANCEL) goto done;

    forgotten = 0;
    if (form && mustForget(picked()))
    {
        begin("");
        putName(picked());
        put(" knows four moves.\nForget one for ");
        putMove(rotomMoves[form]);
        put("?");
        WAIT(ask());
        if (!yes) goto unchanged;
        WAIT(leaveMap());
        screen = FieldSystem_OpenSummaryScreenTeachMove(0, field, slot, rotomMoves[form]);
        NEXT_FRAME;
        WAIT(!FieldSystem_IsRunningApplication(field));
        forgotten = PokemonSummary_GetSelectedMoveSlot(screen);
        Heap_Free(screen);
        WAIT(backToMap());
        if (forgotten >= MOVES) goto unchanged;
        begin("");
        putMove(get(picked(), MON_MOVE1 + forgotten));
        put(" will be forgotten.\nIs that OK?");
        WAIT(ask());
        if (!yes) goto unchanged;
    }
    Pokemon_SetRotomForm(picked(), form, forgotten);
    Pokedex_Capture(SaveData_GetPokedex(field->save), picked());    // it notes the form
    Sound_PlayEffect(SOUND_HEAL);
    begin("");
    putName(picked());
    put(" is now a\n");
    put(rotomForms[form]);
    if (form)
    {
        put(" and knows ");
        putMove(rotomMoves[form]);
    }
    put(".");
    WAIT(say());
    goto done;
unchanged:
    begin("");
    putName(picked());
    put(" stays as it is.");
    WAIT(say());
done:
    cursor = 0;
    END_STEPS;
}

// ---- the PC ------------------------------------------------------------------
static int isDistortionWorld(int map) { return map >= 573 && map <= 583; }

static int usePC(void)
{
    static StorageSession session;
    static uint8_t cursor;
    STEPS;
    if (isDistortionWorld(field->location[0]) || SystemFlag_CheckSafariGameActive(SaveData_GetVarsFlags(field->save)))
    {
        begin("The PC can't be reached from here.");
        WAIT(say());
    }
    else
    {
        Sound_PlayEffect(SOUND_PC_ON);
        cursor = 0;
        for (;;)
        {
            beginList(5);
            add("Deposit", 0);
            add("Withdraw", 1);
            add("Move Pok#mon", 2);
            add("Move items", 3);
            add("Back", CANCEL);
            WAIT(chooseFrom(14, &cursor));
            if (list.chosen == CANCEL) break;
            session.save = field->save;
            session.mode = list.chosen;
            session.journal = 0;
            WAIT(leaveMap());
            FieldSystem_OpenPokemonStorage(field, &session);
            NEXT_FRAME;
            WAIT(!FieldSystem_IsRunningApplication(field));
            WAIT(backToMap());
        }
        Sound_PlayEffect(SOUND_PC_OFF);
    }
    END_STEPS;
}

// ---- evolutions that were missed ---------------------------------------------
// Some depend on the time of day. So what was asked about, or checked, is kept here
// and is what happens, however long the answer takes.
static int evolutionType, evolutionTarget;

static int evolutionOf(Mon* mon)
{
    evolutionType = 0;
    evolutionTarget = Pokemon_GetEvolutionTargetSpecies(party(), mon, 0, MapHeader_GetMapEvolutionMethod(field->location[0]),
        &evolutionType);
    return evolutionTarget;
}

// The game's evolution screen for `slot`, into what evolutionOf() found last, with
// the map already gone
static int evolve(void)
{
    static void* scene;
    void* save = field->save;
    STEPS;
    if (!evolutionTarget) goto done;        // the game would make it nothing at all
    Sound_StopWaveOutAndSequences();
    Heap_Create(HEAP_APPLICATION, HEAP_EVOLUTION, HEAP_EVOLUTION_SIZE);
    scene = Evolution_Begin(party(), picked(), evolutionTarget, SaveData_GetOptions(save), PokemonSummaryScreen_ShowContestData(save),
        SaveData_GetPokedex(save), SaveData_GetBag(save), SaveData_GetGameRecords(save), SaveData_GetPoketch(save),
        evolutionType, 1, HEAP_EVOLUTION);
    WAIT(Evolution_IsDone(scene));
    Evolution_Free(scene);
    Heap_Destroy(HEAP_EVOLUTION);
    Sound_StopBGM(MUSIC_EVOLUTION, 0);
    Sound_SetScene(0);
    FieldBGM_PlayEffectiveForMapHeader(field, field->location[0]);
done:
    END_STEPS;
}

static int pickAndEvolve(void)
{
    static int none;
    STEPS;
    WAIT(pickMon());
    none = slot >= 0 && !(mayChange(picked()) && evolutionOf(picked()));
    if (slot >= 0 && !none) WAIT(evolve());
    WAIT(backToMap());
    if (none)
    {
        if (get(picked(), MON_IS_EGG)) begin("An Egg can't evolve.");
        else
        {
            begin("");
            putName(picked());
            put(" can't evolve\nby levelling up right now.");
        }
        WAIT(say());
    }
    END_STEPS;
}

// ---- everyone to the level cap ------------------------------------------------
static int levelCap(void)
{
    const VpHeader* items = (const VpHeader*)VP_ITEMS_BASE;
    if (!(((const VpCoreShared*)VP_CORE_SHARED)->enabled & (1u << VP_ID_ITEMS))
        || items->magic != VP_MAGIC || items->id != VP_ID_ITEMS) return MAX_LEVEL;
    return ITEMS_LEVEL_CAP();
}

// The experience that it's short of the cap, or 0 if there's nothing to do
static uint32_t missingExp(BoxMon* mon, int cap)
{
    uint32_t target;
    if (!mayChangeBox(mon)) return 0;
    target = Pokemon_GetSpeciesBaseExpAt(BoxPokemon_GetValue(mon, MON_SPECIES, 0), cap);
    return (BoxPokemon_GetValue(mon, MON_EXP, 0) < target) ? target : 0;
}

static int levelAll(void)
{
    enum { PER_FRAME = 20 };
    static int cap, i, count, boxed, evolving;
    static uint8_t copy[0xEC] __attribute__((aligned(4)));
    void* boxes = SaveData_GetPCBoxes(field->save);
    int n;
    STEPS;
    cap = levelCap();
    if (cap >= MAX_LEVEL)
    {
        begin("There is no level cap right now, so\nnobody was changed.|You can set a level cap in the\nemulator's Platinum features.");
        WAIT(say());
        goto done;
    }

    count = 0;
    for (i = 0; i < Party_GetCurrentCount(party()); i++) if (missingExp(Party_GetPokemonBySlotIndex(party(), i), cap)) count++;
    for (i = 0; i < BOXES * BOX_SIZE;)
    {
        for (n = 0; n < PER_FRAME && i < BOXES * BOX_SIZE; n++, i++)
            if (missingExp(PCBoxes_GetBoxMonAt(boxes, i / BOX_SIZE, i % BOX_SIZE), cap)) count++;
        NEXT_FRAME;
    }
    if (!count)
    {
        begin("Everyone is at Lv. ");
        putNumber(cap);
        put(" or above\nalready.");
        WAIT(say());
        goto done;
    }
    begin("Raise ");
    putNumber(count);
    put(" Pok#mon in your party\nand PC to Lv. ");
    putNumber(cap);
    put("?");
    WAIT(ask());
    if (!yes) goto done;

    for (i = 0; i < Party_GetCurrentCount(party()); i++)
    {
        Mon* mon = Party_GetPokemonBySlotIndex(party(), i);
        const uint32_t exp = missingExp(mon, cap);
        if (!exp) continue;
        set(mon, MON_EXP, exp);
        Pokemon_CalcLevelAndStats(mon);
    }
    boxed = evolving = 0;
    for (i = 0; i < BOXES * BOX_SIZE;)
    {
        for (n = 0; n < PER_FRAME && i < BOXES * BOX_SIZE; n++, i++)
        {
            BoxMon* mon = PCBoxes_GetBoxMonAt(boxes, i / BOX_SIZE, i % BOX_SIZE);
            const uint32_t exp = missingExp(mon, cap);
            if (!exp) continue;
            BoxPokemon_SetValue(mon, MON_EXP, &exp);
            boxed = 1;
            Pokemon_FromBoxPokemon(mon, copy);
            if (evolutionOf(copy)) evolving++;
            n += 4;     // takes longer
        }
        NEXT_FRAME;
    }
    if (boxed) SaveData_SetFullSaveRequired();

    Sound_PlayEffect(SOUND_HEAL);
    begin("Done! Moves they skipped are under\nRelearn a move.");
    if (evolving)
    {
        put("|");
        putNumber(evolving);
        put(" in the PC can evolve. Take them\nout and choose Evolve.");
    }
    WAIT(say());

    // Those in the party that can evolve now, one after the other
    for (slot = 0; slot < Party_GetCurrentCount(party()); slot++)
    {
        while (mayChange(picked()) && evolutionOf(picked()))
        {
            begin("");
            putName(picked());
            put(" can evolve into\n");
            putSpecies(evolutionTarget);
            put(". Evolve it now?");
            WAIT(ask());
            if (!yes) break;
            count = get(picked(), MON_SPECIES);
            WAIT(leaveMap());
            WAIT(evolve());
            WAIT(backToMap());
            if ((int)get(picked(), MON_SPECIES) == count) break;      // stopped with B
        }
    }
done:
    END_STEPS;
}

// ---- moves from earlier ---------------------------------------------------------
static uint16_t oldMoves[MAX_OLD_MOVES + 1];
static int oldMoveCount;

static void addOldMoves(Mon* mon, int species, int form)
{
    uint16_t learned[64];
    const uint32_t level = get(mon, MON_LEVEL);
    int i, j;
    for (i = 0; i < 64; i++) learned[i] = MOVES_END;
    Pokemon_LoadLevelUpMovesOf(species, form, learned);
    for (i = 0; i < 64 && learned[i] != MOVES_END; i++)
    {
        const uint16_t move = learned[i] & 0x1FF;
        int known = (learned[i] >> 9) > level;
        for (j = 0; j < MOVES; j++) known |= get(mon, MON_MOVE1 + j) == move;
        for (j = 0; j < oldMoveCount; j++) known |= oldMoves[j] == move;
        if (!known && oldMoveCount < MAX_OLD_MOVES) oldMoves[oldMoveCount++] = move;
    }
    oldMoves[oldMoveCount] = MOVES_END;
}

static int evolvesInto(int from, int to)
{
    Evolution evolutions[MAX_EVOLUTIONS + 1];
    int i;
    LoadSpeciesEvolutions(from, evolutions);
    for (i = 0; i < MAX_EVOLUTIONS; i++) if (evolutions[i].method && evolutions[i].target == to) return 1;
    return 0;
}

// Everything it could have learned by levelling up so far, also before it evolved
__attribute__((noinline)) static void findOldMoves(Mon* mon)
{
    const int species = get(mon, MON_SPECIES);
    const int first = Pokemon_GetBaseSpeciesFromPersonalData(species);
    int i;
    oldMoveCount = 0;
    addOldMoves(mon, species, get(mon, MON_FORM));
    if (first == species || !first) return;
    if (!evolvesInto(first, species))
    {
        Evolution evolutions[MAX_EVOLUTIONS + 1];
        LoadSpeciesEvolutions(first, evolutions);
        for (i = 0; i < MAX_EVOLUTIONS; i++)
            if (evolutions[i].method && evolvesInto(evolutions[i].target, species))
            {
                addOldMoves(mon, evolutions[i].target, 0);
                break;
            }
    }
    addOldMoves(mon, first, 0);
}

static int relearnMove(void)
{
    static MoveReminder reminder;
    static int none;
    STEPS;
    WAIT(pickMon());
    none = 0;
    if (slot >= 0)
    {
        none = !mayChange(picked());
        if (!none)
        {
            findOldMoves(picked());
            none = !oldMoveCount;
        }
        if (!none)
        {
            reminder.cursor = reminder.list = 0;
            reminder.keptOldMove = reminder.slot = 0;
            reminder.mon = picked();
            reminder.trainer = SaveData_GetTrainerInfo(field->save);
            reminder.options = SaveData_GetOptions(field->save);
            reminder.moves = oldMoves;
            reminder.tutor = 1;     // as the game does it for its Move Reminder
            FieldSystem_OpenMoveReminderMenu(field, &reminder);
            NEXT_FRAME;
            WAIT(!FieldSystem_IsRunningApplication(field));
        }
    }
    WAIT(backToMap());
    if (none)
    {
        begin("There is no move it could\nremember.");
        WAIT(say());
    }
    END_STEPS;
}

// ---- a route that the soul link rules closed ------------------------------------
// Their struct, or 0 if they're off or haven't started in this save
static RulesBox* rules(void)
{
    const VpHeader* header = (const VpHeader*)VP_RULES_BASE;
    RulesBox* rules;
    if (!(((const VpCoreShared*)VP_CORE_SHARED)->enabled & (1u << VP_ID_RULES))
        || header->magic != VP_MAGIC || header->id != VP_ID_RULES) return 0;
    rules = (RulesBox*)header->mailbox;
    return (rules->ready == RULES_READY && rules->save == RULES_SAVE_ARMED) ? rules : 0;
}

static int reopenRoute(void)
{
    STEPS;
    if (rules()->reopen != RULES_REOPEN_YES)
    {
        if (rules()->reopen == RULES_REOPEN_APART) begin("You have to be connected with your\nfriend to open this route again.");
        else if (rules()->reopen == RULES_REOPEN_DIED) begin("A Pok#mon caught here has died, so\nthe route stays closed.");
        else begin("Nobody has lost this route, so there\nis nothing to open again.");
        WAIT(say());
        goto done;
    }
    begin("Open this route again for you and\nyour friend?");
    WAIT(ask());
    if (!yes) goto done;
    rules()->askedArea = rules()->area;
    rules()->asked++;
    begin("It opens once you have both closed\nyour menus.|Then save the game, both of you,\nbefore you catch anything there.|Or it may close again, and that catch\ncan die.");
    WAIT(say());
done:
    END_STEPS;
}

// ---- the menu itself -------------------------------------------------------------
enum { REPEL, HEAL, PC, STATUS, HAPPINESS, ROTOM, LEVEL, RELEARN, EVOLVE, REOPEN };

// Places with a party of their own, or where the game notes which of the party does what
static int isBlockedHere(void)
{
    const int map = field->location[0];
    return (map >= 326 && map <= 331) || map == 493 || (map >= 559 && map <= 565) || map == MAP_AMITY_SQUARE
        || SystemFlag_CheckInPalPark(SaveData_GetVarsFlags(field->save)) || FieldSystem_IsInBattleTowerSalon(field);
}

static int runMenu(void)
{
    static uint8_t cursor;
    int cap;
    STEPS;
    MapObjectMan_PauseAllMovement(field->mapObjects);
    NEXT_FRAME;         // Select closes the menu too, and this one opened it
    if (isBlockedHere())
    {
        begin("The quick menu can't be used here.");
        WAIT(say());
        goto done;
    }
    for (;;)
    {
        beginList(11);
        add(box.repel ? "Infinite Repel: on" : "Infinite Repel: off", REPEL);
        add("Heal the party", HEAL);
        add("PC", PC);
        add("Give a status", STATUS);
        add("Max happiness", HAPPINESS);
        if (findRotoms()) add("Change Rotom's form", ROTOM);
        cap = levelCap();
        begin("Level all to ");
        if (cap < MAX_LEVEL) putNumber(cap);
        else put("cap");
        addEntry(LEVEL);
        add("Relearn a move", RELEARN);
        add("Evolve", EVOLVE);
        if (rules()) add("Reopen this route", REOPEN);
        add("Close", CANCEL);
        WAIT(chooseFrom(16, &cursor));
        if (list.chosen == CANCEL) break;
        else if (list.chosen == REPEL)
        {
            box.repel = !box.repel;
            Sound_PlayEffect(SOUND_REPEL);
        }
        else if (list.chosen == HEAL) WAIT(healParty());
        else if (list.chosen == PC) WAIT(usePC());
        else if (list.chosen == STATUS) WAIT(giveStatus());
        else if (list.chosen == HAPPINESS) WAIT(maxHappiness());
        else if (list.chosen == ROTOM) WAIT(changeRotom());
        else if (list.chosen == LEVEL) WAIT(levelAll());
        else if (list.chosen == RELEARN) WAIT(relearnMove());
        else if (list.chosen == EVOLVE) WAIT(pickAndEvolve());
        else if (list.chosen == REOPEN) WAIT(reopenRoute());
    }
done:
    MapObjectMan_UnpauseAllMovement(field->mapObjects);
    END_STEPS;
}

static int menuTask(Task* t)
{
    task = t;
    field = FieldTask_GetFieldSystem(t);
    return runMenu();
}

// ---- where the game comes by --------------------------------------------------------
static int onFieldInput(const void* input, Field* fieldSystem)
{
    int state;
    if (FieldInput_Process(input, fieldSystem)) return 1;
    if (fieldSystem->task) return 0;        // the Distortion World may have started one all the same
    // Select does nothing here in the original
    if (!(pressedKeys & KEY_SELECT) || (heldKeys & (KEY_A | KEY_X | KEY_Y | KEY_L | KEY_R | KEY_START))) return 0;
    state = PlayerAvatar_GetPlayerMoveState(fieldSystem->player);
    if ((state != MOVE_STATE_NONE && state != MOVE_STATE_END) || !FieldSystem_IsInValidLocation(fieldSystem)
        || !Party_GetCurrentCount(SaveData_GetParty(fieldSystem->save))) return 0;
    // From here on as the X menu does it
    Sound_PlayEffect(SOUND_OPEN);
    if (PlayerAvatar_CheckForceStopMovement(fieldSystem->player) == 1)
        PlayerAvatar_ForceStopMovement(fieldSystem->player, PlayerAvatar_GetFacingDir(fieldSystem->player));
    FieldSystem_CreateTask(fieldSystem, menuTask, 0);
    return 1;
}
VP_CALL(0x0203D0B2, VP_STATIC, 0x021D1DA4, onFieldInput);       // in HandleFieldInput

// An endless Repel is a Repel whose steps never run out. The save still has the real ones.
static int noRepel(void* encounters)
{
    return box.repel ? 0 : SpecialEncounter_RepelStepsEmpty(encounters);
}
VP_CALL(0x02240DC6, 6, 0x0202D9D8, noRepel);    // in the two places that look for wild Pokemon
VP_CALL(0x02241452, 6, 0x0202D9D8, noRepel);

VP_FEATURE(VP_ID_MENU, &box, sizeof(box), 0, 0, 0);
