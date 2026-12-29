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

// The party and the PC boxes of a running soul link game: reading them, and
// putting one Pokemon in the PC the way the game itself would.
//
// Only for the English soul link ROM made by ProjectPM-Addon-Patcher 1.1.0
// from Project PM 0.4.7. Everything here first checks that this is what is
// running. There is no Qt, socket or emulator code here, so it can be tested
// by itself.

#ifndef SOULLINKPCGAME_H
#define SOULLINKPCGAME_H

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace SoulLinkPCGame
{

// The add-on tells areas apart by met location, and knows 1 to 143.
constexpr int kMaxArea = 143;

// The DS main RAM, by the addresses the game uses.
class Memory
{
public:
    Memory(uint8_t* ram, uint32_t mask) : Ram(ram), Mask(mask) {}

    // The bytes at an address, or null if they aren't all in main RAM
    uint8_t* At(uint32_t addr, uint32_t len) const;

    // These read 0 if the address is bad, and don't write to one
    uint8_t Get8(uint32_t addr) const;
    uint16_t Get16(uint32_t addr) const;
    uint32_t Get32(uint32_t addr) const;
    void Set32(uint32_t addr, uint32_t value) const;

private:
    uint8_t* Ram;
    uint32_t Mask;
};

// Whether the soul link game is running. Cheap enough for every frame, apart
// from checkCode, which also makes sure the add-on is the version we know.
bool IsRunning(const Memory& mem, bool checkCode);

// Goes up by one with each frame that the game's main loop has waited for, and
// starts again at a reset.
uint32_t FrameCount(const Memory& mem);

enum class Activity
{
    NoSave,     // title screen, or something doesn't add up
    Busy,       // battle, menu, dialogue, PC, saving, changing maps...
    LinkBusy,   // walking around, but the multiplayer part has something going
    Free,       // walking around, or standing still
};
Activity GetActivity(const Memory& mem);

// Whether the game is between two passes of its main loop, with nothing half
// done. True at the end of at least every other frame while walking around.
bool IsBetweenLoops(const Memory& mem);

enum class Place : uint8_t
{
    None,       // no Pokemon from this area
    Party,
    Box,
    Dead,       // fainted, in the graveyard boxes, or the area is lost
    Several,    // more than one, so there is no telling which is linked
};

struct AreaMon
{
    Place Where = Place::None;
    uint32_t PID = 0, OTID = 0;
    std::string Name;           // plain ASCII, at most 10 letters
};

struct Contents
{
    uint32_t Trainer = 0;       // public and secret trainer ID
    uint32_t SaveCount = 0;
    AreaMon Areas[kMaxArea + 1];
};

// Goes up by one with each save. The same as Contents::SaveCount, but cheap.
uint32_t SaveCount(const Memory& mem);

// Reads everything. Returns false if any Pokemon in the party or the PC has a
// bad checksum, or if anything else looks wrong; problem then says what.
bool Read(const Memory& mem, Contents& out, std::string& problem);

enum class MoveResult
{
    Moved,
    // The game doesn't allow it, or it could leave the player stuck
    LastMon,            // no other Pokemon that can fight
    HoldsMail,
    HasBallCapsule,
    OnlyOneWithMove,    // nobody else in the party knows detail (Surf etc.)
    WrongForm,          // the PC would change its form
    BoxesFull,
    // Something is wrong
    NotFound,
    BadData,            // detail says what
    BackupFailed,
    WriteFailed,        // everything was put back
};

// Puts a party Pokemon in the first free PC slot, starting at the box the
// player last used. Only call this while the game is Free and between loops.
// backup is called when everything else has been checked, just before the
// first write; nothing is written if it fails.
MoveResult MoveToPC(const Memory& mem, uint32_t pid, uint32_t otid,
                    const std::function<bool()>& backup, int& box, std::string& detail);

}

#endif // SOULLINKPCGAME_H
