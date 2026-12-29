// What both halves of the "menu" feature share.
#ifndef VP_MENU_H
#define VP_MENU_H

#include <stdint.h>

typedef struct
{
    uint32_t repel;     // 1: the endless Repel is on. Set by the emulator at every start, then by the game
} MenuBox;

#endif // VP_MENU_H
