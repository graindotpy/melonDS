// What the two halves of the multiplayer feature share.

#ifndef VP_MULTIPLAYER_H
#define VP_MULTIPLAYER_H

#include <stdint.h>

#define MP_STEPS 32     // a power of two
#define MP_PLAYERS 8    // by role: player n is at n - 1

enum    // MpState.flags
{
    MP_HIDDEN = 1,      // as in a doorway, or while flying
    MP_BRIDGE = 2,      // up on a bridge that others can go under
    MP_LOCK_DIR = 4,    // sliding on ice
    MP_PAUSE_ANIM = 8
};

enum    // MpState.space: where players see each other
{
    MP_NOWHERE = 0,     // in no place that works, such as the Underground
    MP_SAME_MAP = 1,    // only if the map is the same
    MP_OVERWORLD = 2,   // towns and routes: one big map
    MP_MARSH = 3        // so are the areas of the Great Marsh
};

typedef struct
{
    uint16_t map;       // map header
    uint16_t graphics;  // object event graphics
    int16_t x, y, z;    // y in half tiles, as the game has it
    uint8_t space;      // 0 as well if there's no player
    uint8_t dir;        // N, S, W, E
    uint8_t flags;
    uint8_t anim;       // the picture while fishing
    uint8_t unused[2];
} MpState;

typedef struct          // one movement, from where it starts
{
    uint16_t map;
    uint16_t graphics;
    int16_t x, y, z;
    uint8_t space;
    uint8_t action;     // movement action of the game
} MpStep;

typedef struct
{
    MpState state;
    uint32_t stepCount;     // so far. The last MP_STEPS are in steps[n % MP_STEPS]
    MpStep steps[MP_STEPS];
} MpPlayer;

typedef struct
{
    // written by the game's half
    uint32_t writing;       // our own player below is being changed
    uint32_t reading;       // the other players below are in use: don't write
    MpPlayer own;
    uint32_t shown;         // bit n: player n + 1 is on screen or near it

    // written by the emulator's half
    uint32_t present;       // bit n: player n + 1 is there
    MpPlayer players[MP_PLAYERS];
} MpBox;

#endif // VP_MULTIPLAYER_H
