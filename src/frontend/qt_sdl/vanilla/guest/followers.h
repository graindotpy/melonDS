// What the two halves of the following Pokemon share.

#ifndef VP_FOLLOWERS_H
#define VP_FOLLOWERS_H

#include <stdint.h>

#define FO_SLOTS 2          // our own, and another player's
#define FO_CHUNK 8192       // bytes of picture that go over at a time: one of 64x64, or four of 32x32
#define FO_FRAMES 8         // direction * 2 + step, with the game's directions N, S, W, E

// Which Pokemon it is: species | form << 16 | FO_FEMALE | FO_SHINY. 0 is none
#define FO_FEMALE (1u << 24)
#define FO_SHINY  (1u << 25)
#define FO_SPECIES(key) ((key) & 0xFFFF)
#define FO_FORM(key) ((key) >> 16 & 0xFF)

enum    // FoOther.flags
{
    FO_THERE = 1,           // it is out. Else it has no place, or their player rides a bicycle, or ...
    FO_AT_REST = 2          // dx, dy, dz, dir say where it stands, from its player
};

typedef struct
{
    uint32_t key;
    int8_t dx, dy, dz;      // in pixels: a tile is 16
    uint8_t dir;
    uint8_t flags;
    uint8_t unused[3];
} FoPlace;

typedef struct
{
    // written by the game's half
    FoPlace own;            // what the other players should know
    uint32_t want;          // the Pokemon whose pictures are needed, and
    uint32_t wantChunk;     // which part of them. want is 0 while this changes
    uint32_t drawn;         // bit n: slot n is on screen. Only for tests

    // written by the emulator's half
    FoPlace other;          // the other player's Pokemon
    uint32_t otherId;       // local ID of their character in the overworld, or 0
    uint32_t key;           // what is in pixels. 0 while that changes
    uint32_t chunk;
    uint32_t size;          // width and height, 32 or 64. 0: there is no picture of this one
    uint32_t frames;        // FO_FRAMES, or 2 of an icon that has no directions
    uint16_t pixels[FO_CHUNK / 2];
} FoBox;

#endif // VP_FOLLOWERS_H
