// What both halves of the "items" feature share.
#ifndef VP_ITEMS_H
#define VP_ITEMS_H

#include <stdint.h>
#include "vp.h"

// Which of the feature's changes go into the game, see VP_PART
enum { ITEMS_PART_CANDY = 1, ITEMS_PART_CAP = 2, ITEMS_PART_TRADE = 3, ITEMS_PART_TM = 4, ITEMS_PART_HONEY = 5 };

enum { ITEMS_CAP_OFF = 0, ITEMS_CAP_GYMS = 1, ITEMS_CAP_BOSSES = 2, ITEMS_CAP_CHOICES };

typedef struct
{
    uint32_t capMode;   // set by the emulator at every start: ITEMS_CAP_...
    uint32_t cap;       // set by the game while in the overworld: the level cap now, 0 before that
    uint32_t honeyWasted;   // counts the times that honey on a tree drew no Pokemon
} ItemsBox;

// For other features' code in the game: `int cap = ITEMS_LEVEL_CAP();` is the
// player's level cap now, or 100 without one. Only if VP_ID_ITEMS is in the
// core's `enabled`, and only once a save is loaded.
#ifdef __arm__
typedef int (*ItemsLevelCap)(void);
#define ITEMS_LEVEL_CAP (*(const ItemsLevelCap*)(VP_ITEMS_BASE + sizeof(VpHeader)))
#endif

#endif // VP_ITEMS_H
