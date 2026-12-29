/*
    Copyright 2016-2026 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    melonDS is distributed in the hope that it will be useful, but WITHOUT ANY
    WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
    FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

    You should have received a copy of the GNU General Public License along
    with melonDS. If not, see http://www.gnu.org/licenses/.
*/

// Reads the party and the PC boxes of a running soul link game. Nothing here
// can change the game.
//
// Only for the English soul link ROM made by ProjectPM-Addon-Patcher 1.1.0
// from Project PM 0.4.7. There is no Qt, socket or emulator code here, so it
// can be tested by itself.

#ifndef SOULLINKPCGAME_H
#define SOULLINKPCGAME_H

#include <cstdint>
#include <string>

namespace SoulLinkPCGame
{

// The add-on tells areas apart by met location, and knows 1 to 143.
constexpr int kMaxArea = 143;

// The DS main RAM, by the addresses the game uses.
class Memory
{
public:
    Memory(const uint8_t* ram, uint32_t mask) : Ram(ram), Mask(mask) {}

    // The bytes at an address, or null if they aren't all in main RAM
    const uint8_t* At(uint32_t addr, uint32_t len) const;

    // These are 0 if the address is bad
    uint8_t Get8(uint32_t addr) const;
    uint16_t Get16(uint32_t addr) const;
    uint32_t Get32(uint32_t addr) const;

private:
    const uint8_t* Ram;
    uint32_t Mask;
};

// Whether the soul link game is running. Cheap enough for every frame, apart
// from checkCode, which also makes sure the add-on is the version we know.
bool IsRunning(const Memory& mem, bool checkCode);

enum class Activity
{
    NoSave,     // title screen, or something doesn't add up
    Busy,       // battle, menu, dialogue, PC, saving, changing maps...
    Free,       // walking around, or standing still
};
Activity GetActivity(const Memory& mem);

enum class Place : uint8_t
{
    None,       // no Pokemon from this area
    Party,
    Box,
    Dead,       // fainted, in the graveyard boxes, or the area is lost
    Both,       // some in the party and some in the PC, so there is no telling
};

struct Area
{
    Place Where = Place::None;
    std::string Name;           // plain ASCII, at most kNameLength letters
};
constexpr int kNameLength = 10;

struct Contents
{
    Area Areas[kMaxArea + 1];   // 0 is unused
};

// Reads everything. Returns false if any Pokemon in the party or the PC has a
// bad checksum, or if anything else looks wrong; problem then says what.
bool Read(const Memory& mem, Contents& out, std::string& problem);

}

#endif // SOULLINKPCGAME_H
