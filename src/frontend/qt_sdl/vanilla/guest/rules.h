// What the two halves of the soul link rules share.
//
// The game's half does everything that touches the save, at moments when the
// game itself could do it, and mostly with the game's own functions:
//
// - RulesSave below, kept in 88 bytes of the save that the game never uses
// - a mark on every dead Pokemon, in a field that the game never uses
// - HP 0 for a dead Pokemon that has to stay in the party for now
// - dead Pokemon go from the party, or from boxes 1 to 14, to boxes 15 to 18
//   (the others if those are full). Mail goes to the mailbox first.
//
// The emulator's half writes only `orders`, inside our own memory.

#ifndef VP_RULES_H
#define VP_RULES_H

#include <stdint.h>

#define RULES_AREAS 144     // met locations. The game's own go up to 125
#define RULES_BYTES (RULES_AREAS / 8)
#define RULES_KEY_BYTES 20  // a bit for everything that can be linked, areas first: see RulesPokemon.h

// ---- in the save ----
// The end of the Underground's part. The game clears it for a new game, and
// saves and restores it with everything else, but never looks at it.
#define RULES_SAVE_OFFSET 0x4428        // from the game's SaveData
#define RULES_SAVE_MAGIC 0x4B4C4C53u    // "SLLK"
#define RULES_SAVE_VERSION 1

enum    // RulesSave.flags
{
    RULES_ARMED = 1,    // has had a Poke Ball while a friend was there. Nothing counts before that
    RULES_BOUND = 2,    // friend is set
    RULES_SWITCHED = 4  // the setting for a different friend has done its work
};

typedef struct
{
    uint32_t magic;     // 0: not used yet, like all the rest. Only arming starts it
    uint16_t crc;       // of all that follows
    uint8_t version;
    uint8_t flags;
    uint32_t friend_;   // trainer ID of the one this run is linked with
    uint8_t used[RULES_BYTES];      // a bit per area: the encounter is over
    uint8_t failed[RULES_BYTES];    // and there was no catch
    uint8_t lost[RULES_BYTES];      // the friend's failed or died, as far as we knew
    uint8_t died[RULES_KEY_BYTES];  // a bit per key: ours died. So releasing a dead one hides nothing
    uint8_t unused[2];
} RulesSave;
#define RULES_SAVE_SIZE 88

// ---- on a Pokemon ----
#define RULES_DEAD 0xD1ED   // in MON_DATA_UNUSED_114, 16 bits that nothing reads

// ---- in memory ----
enum    // RulesBox.ready
{
    RULES_NOT_YET = 0,
    RULES_READY = 1,
    RULES_BAD_SAVE = 2      // there's something else in those bytes, or they're damaged: hands off
};

enum    // RulesBox.save
{
    RULES_SAVE_UNKNOWN = 0, // the game hasn't read it yet
    RULES_SAVE_PLAIN = 1,   // the rules haven't started in it
    RULES_SAVE_ARMED = 2
};

enum    // a wild battle's meaning
{
    RULES_NO_BALLS = 1,     // doesn't count yet
    RULES_ENCOUNTER = 2,    // this is the one
    RULES_USED = 3,         // had it already: no balls
    RULES_LOST = 4,         // the friend's is lost: no balls, and it doesn't use up ours
    RULES_DUPE = 5          // had one of its family already: only counts if it's caught
};

enum    // RulesEvent.type
{
    RULES_EV_BATTLE = 1,    // a wild battle starts: area, value is its meaning
    RULES_EV_CAUGHT = 2,    // area
    RULES_EV_FAILED = 3,    // area
    RULES_EV_FAINTED = 4,   // pid
    RULES_EV_KILLED = 5,    // pid, because of the friend's
    RULES_EV_BURIED = 6,    // pid, value is the box from 0
    RULES_EV_REFUSED = 7,   // area: a ball wasn't thrown
    RULES_EV_REVIVED = 8    // pid, value is the box from 0, or -1 for the party
};

enum    // RulesBox.reopen: can the area where the player is be opened again?
{
    RULES_REOPEN_NOTHING = 0,   // nobody failed there
    RULES_REOPEN_YES = 1,
    RULES_REOPEN_APART = 2,     // only while linked with the friend
    RULES_REOPEN_DIED = 3       // one that was caught there has died on its own
};

typedef struct
{
    uint16_t type;
    uint16_t area;          // or, for those with a pid, its species: Shedinja has Ninjask's pid
    uint32_t value;
    uint32_t pid;
} RulesEvent;

#define RULES_EVENTS 32     // a power of two
#define RULES_KILLS 24
#define RULES_REVIVES 4
#define RULES_NAME 24

typedef struct
{
    uint32_t seq;           // raised last, when the rest is complete
    uint8_t bind;           // 1: make friend_ the one we're linked with
    uint8_t setLost;        // 1: lost replaces the list in the save
    uint8_t switched;       // 1: set RULES_SWITCHED, 2: clear it
    uint8_t kills;
    uint32_t friend_;
    uint8_t lost[RULES_BYTES];
    uint8_t failed[RULES_BYTES];    // to the save's used and failed, where it isn't used: the friend knows of them
    uint8_t used[RULES_BYTES];      // added to used
    uint8_t died[RULES_KEY_BYTES];  // added to died
    struct { uint32_t pid, otid; } kill[RULES_KILLS];
    // Areas to open again, before any of the above
    uint8_t open[RULES_BYTES];      // taken out of failed, lost and died
    uint8_t unuse[RULES_BYTES];     // and out of used
    struct { uint32_t pid, otid; } revive[RULES_REVIVES];   // pid and otid 0: none
} RulesOrders;

typedef struct
{
    // written by the game's half
    uint32_t ready;
    uint32_t save;          // from the title screen on
    uint32_t freeFrames;    // overworld frames in which the player could walk
    uint32_t changes;       // goes up with every change to the save
    uint32_t done;          // the last orders.seq carried out
    uint32_t area;          // where the player is
    uint32_t battle;        // meaning of the wild battle going on, or 0
    uint32_t events;        // so far. The last RULES_EVENTS are in event[n % RULES_EVENTS]
    RulesEvent event[RULES_EVENTS];
    uint32_t nameOf;        // the area whose name this is, 0 if none
    uint16_t name[RULES_NAME];      // in the game's characters, 0xFFFF ends it
    // written by the quick menu (guest/menu.c)
    uint32_t askedArea;
    uint32_t asked;         // goes up with every wish to open askedArea again
    // written by the emulator's half
    uint32_t reopen;
    uint32_t nameWanted;
    uint32_t dupes;         // 1: with the dupes clause
    uint32_t friendHere;    // 1: with the rules on, and this save could be linked with theirs
    RulesOrders orders;
} RulesBox;

#endif // VP_RULES_H
