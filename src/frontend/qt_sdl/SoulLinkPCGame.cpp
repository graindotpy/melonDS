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

#include <cstring>

#include "SoulLinkPCGame.h"

// Structure layouts and rules are from pret/pokeplatinum. The addresses were
// found in Project PM 0.4.7's own code, and are only right for that version.

namespace SoulLinkPCGame
{
namespace
{
constexpr uint32_t kMainRAM = 0x02000000;
constexpr uint32_t kMainRAMSize = 0x400000;

// The add-on's code, and the state it keeps after it
constexpr uint32_t kAddonCode = 0x023DD240;
constexpr uint32_t kAddonCodeEnd = 0x023DDF04;
constexpr uint32_t kAddonCodeCRC = 0x9545F201;      // CRC-32
constexpr uint32_t kAddonState = 0x023DDF08;
constexpr uint32_t kAddonMagic = 0x534C4E4B;        // "KNLS"
constexpr uint32_t kAddonVersion = 2;               // u16 at +4
constexpr uint32_t kOwnDeadAreas = kAddonState + 0x08;      // a bit per area
constexpr uint32_t kFriendDeadAreas = kAddonState + 0x1A;   // same
constexpr uint32_t kAddonInBattle = 0x023DDF64;     // u8

// Project PM's shared memory
constexpr uint32_t kLinkTable = 0x0229E768;
constexpr uint32_t kLinkControl = 0x0229D3C0;

constexpr uint32_t kSaveData = 0x021CFF94;          // SaveData*
constexpr uint32_t kSaveBody = 0x14;
constexpr uint32_t kSaveBodySize = 0x20000;
constexpr uint32_t kSaveParts = 0x20024;
constexpr uint32_t kSavePartEntry = 0x10;           // ID, size, offset, checksum

constexpr uint32_t kFieldSystem = 0x021CFFF4;       // FieldSystem*
constexpr uint32_t kFieldProcesses = 0x00;          // -> parent, child
constexpr uint32_t kFieldSaveData = 0x0C;
constexpr uint32_t kFieldTask = 0x10;
constexpr uint32_t kFieldMap = 0x68;
constexpr uint32_t kFieldMapType = 0x70;

constexpr uint32_t kPartParty = 2;
constexpr uint32_t kPartBoxes = 0x25, kBoxesSize = 0x121C8;

// A party is its capacity, how many there are, and six Pokemon
constexpr uint32_t kPartyMons = 8;
constexpr int kPartyMax = 6;
// The PC is the last used box, then the Pokemon, then names and wallpapers
constexpr uint32_t kBoxMons = 4;
constexpr int kBoxes = 18;
constexpr int kBoxSlots = 30;
constexpr int kNormalBoxes = 14;    // the rest is the add-on's graveyard

constexpr uint32_t kBoxMonSize = 136;
constexpr uint32_t kPartyMonSize = 236;
constexpr uint32_t kPartySize = kPartyMons + kPartyMax * kPartyMonSize;
static_assert(kPartySize == 0x590);

constexpr uint16_t kMaxSpecies = 493;
constexpr uint16_t kPlatinumMetLocation = 3002;     // "see the other field"

uint32_t Load16(const uint8_t* p) { return p[0] | (p[1] << 8); }
uint32_t Load32(const uint8_t* p) { return Load16(p) | (Load16(p + 2) << 16); }

void Decrypt(uint8_t* data, uint32_t len, uint32_t seed)
{
    for (uint32_t i = 0; i < len; i += 2)
    {
        seed = seed * 0x41C64E6D + 0x6073;
        uint32_t value = Load16(data + i) ^ (seed >> 16);
        data[i] = (uint8_t)value;
        data[i + 1] = (uint8_t)(value >> 8);
    }
}

// The part of a Pokemon that is also stored in the PC, decrypted
struct BoxMon
{
    uint8_t Raw[kBoxMonSize];

    // False if the checksum is wrong, or the game is working on it right now
    bool Load(const uint8_t* data)
    {
        memcpy(Raw, data, sizeof(Raw));
        if (Load16(Raw + 4) != 0) return false;
        Decrypt(Raw + 8, 128, Load16(Raw + 6));
        return Load16(Raw + 6) == Sum() && Species() <= kMaxSpecies;
    }
    uint16_t Sum() const
    {
        uint16_t sum = 0;
        for (uint32_t i = 8; i < kBoxMonSize; i += 2) sum = (uint16_t)(sum + Load16(Raw + i));
        return sum;
    }

    // Its four blocks are stored in an order that depends on the PID
    const uint8_t* Block(int which) const
    {
        static constexpr uint8_t orders[24][4] = {
            {0,1,2,3}, {0,1,3,2}, {0,2,1,3}, {0,3,1,2}, {0,2,3,1}, {0,3,2,1},
            {1,0,2,3}, {1,0,3,2}, {2,0,1,3}, {3,0,1,2}, {2,0,3,1}, {3,0,2,1},
            {1,2,0,3}, {1,3,0,2}, {2,1,0,3}, {3,1,0,2}, {2,3,0,1}, {3,2,0,1},
            {1,2,3,0}, {1,3,2,0}, {2,1,3,0}, {3,1,2,0}, {2,3,1,0}, {3,2,1,0},
        };
        return Raw + 8 + 32 * orders[((PID() >> 13) & 31) % 24][which];
    }
    const uint8_t* A() const { return Block(0); }
    const uint8_t* B() const { return Block(1); }
    const uint8_t* C() const { return Block(2); }
    const uint8_t* D() const { return Block(3); }

    uint32_t PID() const { return Load32(Raw); }
    uint32_t Species() const { return Load16(A()); }
    bool Egg() const { return Load32(B() + 0x10) & (1 << 30); }
    // As the game's MON_DATA_MET_LOCATION
    uint32_t MetLocation() const
    {
        uint32_t dp = Load16(D() + 0x18), pt = Load16(B() + 0x1E);
        return (dp == kPlatinumMetLocation && pt != 0) ? pt : dp;
    }

    std::string Name() const
    {
        std::string name;
        for (int i = 0; i < 10; i++)
        {
            uint32_t c = Load16(C() + 2*i);
            if (c == 0xFFFF) break;
            if (c >= 0x121 && c <= 0x12A) name += (char)('0' + c - 0x121);
            else if (c >= 0x12B && c <= 0x144) name += (char)('A' + c - 0x12B);
            else if (c >= 0x145 && c <= 0x15E) name += (char)('a' + c - 0x145);
            else switch (c)
            {
            case 0x1AB: name += '!'; break;
            case 0x1AD: name += ','; break;
            case 0x1AE: name += '.'; break;
            case 0x1B3: name += '\''; break;
            case 0x1BB: name += 'm'; break;     // male sign
            case 0x1BC: name += 'f'; break;     // female sign
            case 0x1BE: name += '-'; break;
            case 0x1DE: name += ' '; break;
            default: name += '?';
            }
        }
        return name;
    }
};

struct PartyMon : BoxMon
{
    uint8_t Extra[kPartyMonSize - kBoxMonSize];

    bool Load(const uint8_t* data)
    {
        if (!BoxMon::Load(data)) return false;
        memcpy(Extra, data + kBoxMonSize, sizeof(Extra));
        Decrypt(Extra, sizeof(Extra), PID());
        // There is no checksum for this part
        return Species() != 0 && Level() >= 1 && Level() <= 100 && MaxHP() > 0 && HP() <= MaxHP();
    }

    int Level() const { return Extra[0x04]; }
    uint32_t HP() const { return Load16(Extra + 0x06); }
    uint32_t MaxHP() const { return Load16(Extra + 0x08); }
};

// Part of the save in the game's memory. It has a table of its parts; if that
// doesn't say what we expect, this isn't the game we know.
const uint8_t* SavePart(const Memory& mem, uint32_t part, uint32_t size)
{
    uint32_t save = mem.Get32(kSaveData);
    const uint8_t* info = mem.At(save + kSaveParts + part * kSavePartEntry, kSavePartEntry);
    if ((save & 3) || !info) return nullptr;

    uint32_t offset = Load32(info + 8);
    if (Load32(info) != part || Load32(info + 4) != size + (4 - (size % 4)) + 4) return nullptr;
    if ((offset & 3) || offset > kSaveBodySize || size > kSaveBodySize - offset) return nullptr;
    return mem.At(save + kSaveBody + offset, size);
}
}

const uint8_t* Memory::At(uint32_t addr, uint32_t len) const
{
    if (addr < kMainRAM || len > kMainRAMSize || addr - kMainRAM > kMainRAMSize - len) return nullptr;
    uint32_t offset = addr & Mask;
    if (offset > Mask || Mask - offset + 1 < len) return nullptr;
    return Ram + offset;
}

uint8_t Memory::Get8(uint32_t addr) const
{
    const uint8_t* p = At(addr, 1);
    return p ? *p : 0;
}

uint16_t Memory::Get16(uint32_t addr) const
{
    const uint8_t* p = At(addr, 2);
    return p ? (uint16_t)Load16(p) : 0;
}

uint32_t Memory::Get32(uint32_t addr) const
{
    const uint8_t* p = At(addr, 4);
    return p ? Load32(p) : 0;
}

bool IsRunning(const Memory& mem, bool checkCode)
{
    if (mem.Get32(kAddonState) != kAddonMagic || mem.Get16(kAddonState + 4) != kAddonVersion) return false;
    if (mem.Get32(kLinkTable) != 0xCAFE1234 || mem.Get32(kLinkTable + 4) != 0x5678CAFE) return false;
    if (mem.Get32(kLinkControl) != 0x42524731) return false;
    if (!checkCode) return true;

    const uint8_t* code = mem.At(kAddonCode, kAddonCodeEnd - kAddonCode);
    if (!code) return false;
    uint32_t crc = 0xFFFFFFFF;
    for (uint32_t i = 0; i < kAddonCodeEnd - kAddonCode; i++)
    {
        crc ^= code[i];
        for (int bit = 0; bit < 8; bit++) crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320 : 0);
    }
    return ~crc == kAddonCodeCRC;
}

Activity GetActivity(const Memory& mem)
{
    uint32_t save = mem.Get32(kSaveData), field = mem.Get32(kFieldSystem);
    if (!mem.At(field, kFieldMapType + 4) || mem.Get32(field + kFieldSaveData) != save) return Activity::NoSave;
    if (!SavePart(mem, kPartParty, kPartySize) || !SavePart(mem, kPartBoxes, kBoxesSize)) return Activity::NoSave;

    // Battles, the PC, the bag and so on are a child process, or replace the
    // map; scripts, dialogue and the start menu are a task
    uint32_t processes = mem.Get32(field + kFieldProcesses);
    if (!mem.At(processes, 8) || mem.Get32(processes) == 0 || mem.Get32(processes + 4) != 0) return Activity::Busy;
    if (mem.Get32(field + kFieldTask) != 0) return Activity::Busy;
    if (mem.Get32(field + kFieldMap) == 0 || mem.Get32(field + kFieldMapType) != 0) return Activity::Busy;
    if (mem.Get8(kAddonInBattle) != 0) return Activity::Busy;
    return Activity::Free;
}

bool Read(const Memory& mem, Contents& out, std::string& problem)
{
    const uint8_t* party = SavePart(mem, kPartParty, kPartySize);
    const uint8_t* boxes = SavePart(mem, kPartBoxes, kBoxesSize);
    if (!party || !boxes)
    {
        problem = "the party or PC isn't where it should be";
        return false;
    }
    uint32_t capacity = Load32(party), count = Load32(party + 4);
    if (capacity != kPartyMax || count > kPartyMax)
    {
        problem = "party of " + std::to_string(count) + "/" + std::to_string(capacity);
        return false;
    }

    Contents found;
    auto add = [&](const BoxMon& mon, Place where)
    {
        uint32_t met = mon.MetLocation();
        if (mon.Species() == 0 || mon.Egg() || met < 1 || met > (uint32_t)kMaxArea) return;
        Area& area = found.Areas[met];
        if (area.Where == Place::None)
        {
            area.Where = where;
            area.Name = mon.Name();
        }
        else if (area.Where != where)
            area.Where = Place::Both;
    };
    for (uint32_t i = 0; i < count; i++)
    {
        PartyMon mon;
        if (!mon.Load(party + kPartyMons + i * kPartyMonSize))
        {
            problem = "party slot " + std::to_string(i + 1);
            return false;
        }
        add(mon, mon.HP() > 0 ? Place::Party : Place::Dead);
    }
    for (int i = 0; i < kBoxes * kBoxSlots; i++)
    {
        BoxMon mon;
        if (!mon.Load(boxes + kBoxMons + i * kBoxMonSize))
        {
            problem = "box " + std::to_string(i / kBoxSlots + 1) + " slot " + std::to_string(i % kBoxSlots + 1);
            return false;
        }
        add(mon, i / kBoxSlots < kNormalBoxes ? Place::Box : Place::Dead);
    }

    for (int area = 1; area <= kMaxArea; area++)
        for (uint32_t list : {kOwnDeadAreas, kFriendDeadAreas})
            if (mem.Get8(list + (area >> 3)) & (1 << (area & 7)))
                found.Areas[area].Where = Place::Dead;
    out = std::move(found);
    return true;
}

}
