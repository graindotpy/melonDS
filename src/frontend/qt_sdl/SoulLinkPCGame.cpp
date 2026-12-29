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
constexpr uint32_t kPartyChanged = 0x0229E2B8;      // u32, sends the party again

// Set while Project PM has a battle, trade, co-op encounter, menu or request
// going, also in the short gaps where the game itself looks idle
constexpr uint32_t kLinkBusy8[] = {
    0x0229E99C, 0x0229E9AB, 0x0229E9E1, 0x0229E9E2,
    0x0229E915, 0x0229E916, 0x0229E101, 0x0229E1F6,
};
constexpr uint32_t kLinkBusy32[] = {
    0x0229E2BC, 0x0229E30C, 0x0229E1B0, 0x0229E2DC, 0x0229E2E0, 0x0229E328, 0x0229E294,
};

// gSystem.vblankCounter. Project PM has a loop counter of its own as well, at
// 0x0229E3D4, but also writes other things there.
constexpr uint32_t kFrameCount = 0x021CEE74;
// The main loop notes how far it is. This is its last step, waiting for the
// next frame to start.
constexpr uint32_t kLoopStep = 0x0229E3D8;
constexpr uint32_t kStepWaiting = 0x44;

constexpr uint32_t kSaveData = 0x021CFF94;          // SaveData*
constexpr uint32_t kFullSaveRequired = 0x0C;
constexpr uint32_t kSaveBody = 0x14;
constexpr uint32_t kSaveBodySize = 0x20000;
constexpr uint32_t kSaveCount = 0x20018;
constexpr uint32_t kSaveParts = 0x20024;
constexpr uint32_t kSavePartEntry = 0x10;           // ID, size, offset, checksum

constexpr uint32_t kFieldSystem = 0x021CFFF4;       // FieldSystem*
constexpr uint32_t kFieldProcesses = 0x00;          // -> parent, child
constexpr uint32_t kFieldSaveData = 0x0C;
constexpr uint32_t kFieldTask = 0x10;
constexpr uint32_t kFieldLocation = 0x1C;           // -> map ID
constexpr uint32_t kFieldMap = 0x68;
constexpr uint32_t kFieldMapType = 0x70;

constexpr uint32_t kPartPlayer = 1, kPlayerSize = 0x2C, kPlayerTrainerID = 0x14;
constexpr uint32_t kPartParty = 2;
constexpr uint32_t kPartBoxes = 0x25, kBoxesSize = 0x121C8;

// A party is its capacity, how many there are, and six Pokemon
constexpr uint32_t kPartyMons = 8;
constexpr int kPartyMax = 6;
// The PC is the current box, then the Pokemon, then names and wallpapers
constexpr uint32_t kBoxMons = 4;
constexpr int kBoxes = 18;
constexpr int kBoxSlots = 30;
constexpr int kNormalBoxes = 14;    // the rest is the add-on's graveyard

constexpr uint32_t kBoxMonSize = 136;
constexpr uint32_t kPartyMonSize = 236;
constexpr uint32_t kPartySize = kPartyMons + kPartyMax * kPartyMonSize;
static_assert(kPartySize == 0x590);

constexpr uint32_t kAmitySquare = 253;

constexpr uint16_t kMaxSpecies = 493;
constexpr uint16_t kShaymin = 492;
constexpr uint16_t kFirstMail = 137, kLastMail = 148;
constexpr uint16_t kPlatinumMetLocation = 3002;     // "see the other field"

struct { uint16_t ID; const char* Name; } constexpr kTravelMoves[] = {
    {15, "Cut"}, {57, "Surf"}, {70, "Strength"}, {249, "Rock Smash"}, {127, "Waterfall"}, {431, "Rock Climb"},
};

// PP of each move without PP Ups. Project PM has changed some, and added four.
constexpr uint8_t kMovePP[] = {
    0, 35, 25, 10, 15, 20, 20, 15, 15, 15, 35, 30, 5, 10, 30, 25, 35, 35, 20, 15,
    20, 20, 15, 20, 30, 5, 25, 15, 15, 15, 25, 20, 10, 35, 15, 20, 20, 20, 15, 30,
    35, 20, 20, 30, 25, 40, 20, 15, 20, 20, 20, 30, 25, 15, 30, 25, 5, 15, 10, 5,
    20, 15, 15, 5, 35, 20, 10, 20, 20, 20, 15, 25, 15, 10, 40, 25, 10, 35, 30, 15,
    20, 40, 10, 15, 30, 15, 20, 10, 15, 10, 5, 10, 10, 25, 10, 20, 40, 30, 30, 20,
    20, 15, 10, 40, 15, 10, 30, 20, 20, 10, 40, 40, 30, 30, 30, 20, 30, 10, 10, 20,
    5, 10, 30, 20, 15, 20, 5, 15, 10, 20, 15, 15, 10, 20, 15, 10, 20, 30, 15, 40,
    10, 15, 10, 5, 10, 30, 10, 15, 20, 15, 40, 40, 10, 5, 15, 10, 10, 10, 15, 30,
    30, 10, 10, 20, 10, 1, 1, 10, 10, 10, 5, 15, 15, 15, 10, 15, 30, 5, 40, 15,
    10, 25, 10, 30, 10, 20, 10, 10, 10, 10, 10, 20, 5, 40, 5, 5, 15, 5, 10, 5,
    15, 10, 10, 10, 20, 20, 40, 15, 10, 20, 20, 25, 5, 15, 10, 5, 20, 15, 20, 25,
    20, 5, 30, 5, 10, 20, 40, 5, 20, 40, 20, 15, 35, 10, 5, 5, 5, 15, 5, 10,
    5, 5, 15, 20, 10, 5, 5, 15, 15, 15, 15, 10, 10, 10, 20, 10, 10, 10, 10, 15,
    15, 15, 10, 20, 20, 10, 20, 20, 20, 20, 20, 10, 10, 10, 20, 20, 5, 15, 10, 10,
    15, 10, 20, 5, 5, 10, 10, 20, 5, 10, 20, 10, 20, 20, 20, 10, 15, 15, 20, 10,
    15, 20, 15, 10, 10, 15, 10, 5, 5, 10, 15, 10, 5, 20, 25, 5, 40, 10, 5, 40,
    15, 20, 20, 5, 15, 15, 30, 15, 15, 5, 10, 30, 20, 30, 15, 5, 40, 15, 5, 20,
    5, 15, 15, 40, 15, 20, 15, 20, 15, 20, 10, 20, 20, 5, 5, 10, 5, 40, 10, 10,
    5, 10, 15, 15, 10, 20, 30, 30, 10, 20, 5, 10, 10, 15, 10, 10, 5, 15, 5, 10,
    10, 30, 20, 20, 10, 10, 5, 5, 10, 5, 20, 10, 20, 10, 15, 10, 20, 20, 20, 15,
    15, 10, 15, 20, 15, 10, 10, 10, 20, 10, 30, 5, 10, 15, 10, 10, 5, 20, 30, 10,
    30, 15, 15, 15, 15, 30, 10, 20, 15, 10, 10, 10, 15, 5, 5, 15, 15, 5, 10, 5,
    15, 5, 15, 20, 5, 20, 20, 20, 15, 10, 20, 10, 15, 20, 15, 10, 10, 5, 10, 5,
    5, 15, 5, 5, 10, 5, 5, 5, 20, 10, 10, 25,
};
static_assert(sizeof(kMovePP) == 472);

uint32_t Load16(const uint8_t* p) { return p[0] | (p[1] << 8); }
uint32_t Load32(const uint8_t* p) { return Load16(p) | (Load16(p + 2) << 16); }
void Store16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
void Store32(uint8_t* p, uint32_t v) { Store16(p, v); Store16(p + 2, v >> 16); }

// Encrypts or decrypts, it's the same thing
void Crypt(uint8_t* data, uint32_t len, uint32_t seed)
{
    for (uint32_t i = 0; i < len; i += 2)
    {
        seed = seed * 0x41C64E6D + 0x6073;
        Store16(data + i, Load16(data + i) ^ (seed >> 16));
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
        Crypt(Raw + 8, 128, Load16(Raw + 6));
        return Load16(Raw + 6) == Sum() && Species() <= kMaxSpecies;
    }
    void Store(uint8_t* data)
    {
        uint8_t out[kBoxMonSize];
        memcpy(out, Raw, sizeof(out));
        Store16(out + 6, Sum());
        Crypt(out + 8, 128, Sum());
        memcpy(data, out, sizeof(out));
    }
    uint16_t Sum() const
    {
        uint16_t sum = 0;
        for (uint32_t i = 8; i < kBoxMonSize; i += 2) sum = (uint16_t)(sum + Load16(Raw + i));
        return sum;
    }

    // Its four blocks are stored in an order that depends on the PID
    uint8_t* Block(int which)
    {
        static constexpr uint8_t orders[24][4] = {
            {0,1,2,3}, {0,1,3,2}, {0,2,1,3}, {0,3,1,2}, {0,2,3,1}, {0,3,2,1},
            {1,0,2,3}, {1,0,3,2}, {2,0,1,3}, {3,0,1,2}, {2,0,3,1}, {3,0,2,1},
            {1,2,0,3}, {1,3,0,2}, {2,1,0,3}, {3,1,0,2}, {2,3,0,1}, {3,2,0,1},
            {1,2,3,0}, {1,3,2,0}, {2,1,3,0}, {3,1,2,0}, {2,3,1,0}, {3,2,1,0},
        };
        return Raw + 8 + 32 * orders[((PID() >> 13) & 31) % 24][which];
    }
    const uint8_t* Block(int which) const { return const_cast<BoxMon*>(this)->Block(which); }
    const uint8_t* A() const { return Block(0); }
    const uint8_t* B() const { return Block(1); }
    const uint8_t* C() const { return Block(2); }
    const uint8_t* D() const { return Block(3); }

    uint32_t PID() const { return Load32(Raw); }
    uint32_t OTID() const { return Load32(A() + 4); }
    uint32_t Species() const { return Load16(A()); }
    uint32_t Item() const { return Load16(A() + 2); }
    uint32_t Move(int i) const { return Load16(B() + 2*i); }
    bool Egg() const { return Load32(B() + 0x10) & (1 << 30); }
    int Form() const { return B()[0x18] >> 3; }
    bool Knows(uint32_t move) const
    {
        for (int i = 0; i < 4; i++) if (Move(i) == move) return true;
        return false;
    }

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

    void RestorePP()
    {
        uint8_t* b = Block(1);
        for (int i = 0; i < 4; i++)
        {
            uint32_t move = Move(i);
            if (move == 0 || move >= sizeof(kMovePP)) continue;
            uint32_t base = kMovePP[move], ups = b[12 + i] > 3 ? 3 : b[12 + i];
            b[8 + i] = (uint8_t)(base + base * 20 * ups / 100);
        }
    }
};

struct PartyMon : BoxMon
{
    uint8_t Extra[kPartyMonSize - kBoxMonSize];

    bool Load(const uint8_t* data)
    {
        if (!BoxMon::Load(data)) return false;
        memcpy(Extra, data + kBoxMonSize, sizeof(Extra));
        Crypt(Extra, sizeof(Extra), PID());
        // There is no checksum for this part
        return Species() != 0 && Level() >= 1 && Level() <= 100 && MaxHP() > 0 && HP() <= MaxHP();
    }

    int Level() const { return Extra[0x04]; }
    int BallCapsule() const { return Extra[0x05]; }
    uint32_t HP() const { return Load16(Extra + 0x06); }
    uint32_t MaxHP() const { return Load16(Extra + 0x08); }
    bool CanFight() const { return !Egg() && HP() > 0; }
};

// What the game leaves in a slot after taking a Pokemon out: zeroes, encrypted
void StoreEmptyPartySlot(uint8_t* data)
{
    memset(data, 0, kPartyMonSize);
    Crypt(data + 8, kBoxMonSize - 8, 0);
    Crypt(data + kBoxMonSize, kPartyMonSize - kBoxMonSize, 0);
}

// Part of the save in the game's memory. It has a table of its parts; if that
// doesn't say what we expect, this isn't the game we know.
uint8_t* SavePart(const Memory& mem, uint32_t part, uint32_t size)
{
    uint32_t save = mem.Get32(kSaveData);
    const uint8_t* info = mem.At(save + kSaveParts + part * kSavePartEntry, kSavePartEntry);
    if ((save & 3) || !info) return nullptr;

    uint32_t offset = Load32(info + 8);
    if (Load32(info) != part || Load32(info + 4) != size + (4 - (size % 4)) + 4) return nullptr;
    if ((offset & 3) || offset > kSaveBodySize || size > kSaveBodySize - offset) return nullptr;
    return mem.At(save + kSaveBody + offset, size);
}

struct Loaded
{
    int PartyCount = 0;
    PartyMon Party[kPartyMax];
    BoxMon Boxes[kBoxes][kBoxSlots];
    int CurrentBox = 0;
};

bool Load(const Memory& mem, Loaded& out, std::string& problem)
{
    const uint8_t* party = SavePart(mem, kPartParty, kPartySize);
    const uint8_t* boxes = SavePart(mem, kPartBoxes, kBoxesSize);
    if (!party || !boxes)
    {
        problem = "the party or PC isn't where it should be";
        return false;
    }

    uint32_t capacity = Load32(party), count = Load32(party + 4), current = Load32(boxes);
    if (capacity != kPartyMax || count > kPartyMax || current >= kBoxes)
    {
        problem = "party of " + std::to_string(count) + "/" + std::to_string(capacity) + ", box " + std::to_string(current);
        return false;
    }
    out.PartyCount = (int)count;
    out.CurrentBox = (int)current;

    for (int i = 0; i < out.PartyCount; i++)
    {
        if (!out.Party[i].Load(party + kPartyMons + i * kPartyMonSize))
        {
            problem = "party slot " + std::to_string(i + 1);
            return false;
        }
    }
    for (int box = 0; box < kBoxes; box++)
    {
        for (int i = 0; i < kBoxSlots; i++)
        {
            if (!out.Boxes[box][i].Load(boxes + kBoxMons + (box * kBoxSlots + i) * kBoxMonSize))
            {
                problem = "box " + std::to_string(box + 1) + " slot " + std::to_string(i + 1);
                return false;
            }
        }
    }
    return true;
}
}

uint8_t* Memory::At(uint32_t addr, uint32_t len) const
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

void Memory::Set32(uint32_t addr, uint32_t value) const
{
    if (uint8_t* p = At(addr, 4)) Store32(p, value);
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

uint32_t FrameCount(const Memory& mem)
{
    return mem.Get32(kFrameCount);
}

Activity GetActivity(const Memory& mem)
{
    uint32_t save = mem.Get32(kSaveData), field = mem.Get32(kFieldSystem);
    if (!mem.At(field, kFieldMapType + 4) || mem.Get32(field + kFieldSaveData) != save) return Activity::NoSave;
    if (!SavePart(mem, kPartPlayer, kPlayerSize) || !SavePart(mem, kPartParty, kPartySize) || !SavePart(mem, kPartBoxes, kBoxesSize))
        return Activity::NoSave;

    // Battles, the PC, the bag and so on are a child process, or replace the
    // map; scripts, dialogue and the start menu are a task
    uint32_t processes = mem.Get32(field + kFieldProcesses);
    if (!mem.At(processes, 8) || mem.Get32(processes) == 0 || mem.Get32(processes + 4) != 0) return Activity::Busy;
    if (mem.Get32(field + kFieldTask) != 0) return Activity::Busy;
    if (mem.Get32(field + kFieldMap) == 0 || mem.Get32(field + kFieldMapType) != 0) return Activity::Busy;
    if (mem.Get8(kAddonInBattle) != 0) return Activity::Busy;
    // Here one of the party walks along, and the game remembers its slot
    uint32_t location = mem.Get32(field + kFieldLocation);
    if (!mem.At(location, 4) || mem.Get32(location) == kAmitySquare) return Activity::Busy;

    for (uint32_t addr : kLinkBusy8) if (mem.Get8(addr) != 0) return Activity::LinkBusy;
    for (uint32_t addr : kLinkBusy32) if (mem.Get32(addr) != 0) return Activity::LinkBusy;
    return Activity::Free;
}

bool IsBetweenLoops(const Memory& mem)
{
    return mem.Get32(kLoopStep) == kStepWaiting;
}

uint32_t SaveCount(const Memory& mem)
{
    return mem.Get32(mem.Get32(kSaveData) + kSaveCount);
}

bool Read(const Memory& mem, Contents& out, std::string& problem)
{
    const uint8_t* player = SavePart(mem, kPartPlayer, kPlayerSize);
    if (!player)
    {
        problem = "no save";
        return false;
    }
    Loaded data;
    if (!Load(mem, data, problem)) return false;

    out = Contents();
    out.Trainer = Load32(player + kPlayerTrainerID);
    out.SaveCount = SaveCount(mem);

    auto add = [&](const BoxMon& mon, Place where)
    {
        uint32_t met = mon.MetLocation();
        if (mon.Species() == 0 || mon.Egg() || met < 1 || met > (uint32_t)kMaxArea) return;
        AreaMon& area = out.Areas[met];
        if (area.Where != Place::None)
        {
            area.Where = Place::Several;
            return;
        }
        area.Where = where;
        area.PID = mon.PID();
        area.OTID = mon.OTID();
        area.Name = mon.Name();
    };
    for (int i = 0; i < data.PartyCount; i++)
        add(data.Party[i], data.Party[i].HP() > 0 ? Place::Party : Place::Dead);
    for (int box = 0; box < kBoxes; box++)
        for (int i = 0; i < kBoxSlots; i++)
            add(data.Boxes[box][i], box < kNormalBoxes ? Place::Box : Place::Dead);

    for (int area = 1; area <= kMaxArea; area++)
        for (uint32_t list : {kOwnDeadAreas, kFriendDeadAreas})
            if (mem.Get8(list + (area >> 3)) & (1 << (area & 7)))
                out.Areas[area].Where = Place::Dead;
    return true;
}

MoveResult MoveToPC(const Memory& mem, uint32_t pid, uint32_t otid,
                    const std::function<bool()>& backup, int& box, std::string& detail)
{
    detail.clear();
    if (!IsRunning(mem, true) || GetActivity(mem) != Activity::Free || !IsBetweenLoops(mem))
    {
        detail = "the game is busy";
        return MoveResult::BadData;
    }
    Loaded data;
    if (!Load(mem, data, detail)) return MoveResult::BadData;

    int slot = -1;
    for (int i = 0; i < data.PartyCount; i++)
    {
        const PartyMon& mon = data.Party[i];
        if (mon.PID() != pid || mon.OTID() != otid || mon.Egg()) continue;
        if (slot >= 0)
        {
            detail = "two of the same in the party";
            return MoveResult::BadData;
        }
        slot = i;
    }
    if (slot < 0) return MoveResult::NotFound;
    PartyMon& mon = data.Party[slot];

    // The PC's own rules
    bool otherCanFight = false;
    for (int i = 0; i < data.PartyCount; i++)
        if (i != slot && data.Party[i].CanFight()) otherCanFight = true;
    if (!otherCanFight) return MoveResult::LastMon;
    if (mon.Item() >= kFirstMail && mon.Item() <= kLastMail) return MoveResult::HoldsMail;
    if (mon.BallCapsule() != 0) return MoveResult::HasBallCapsule;
    if (mon.Species() == kShaymin && mon.Form() != 0) return MoveResult::WrongForm;

    // At a PC the player can always walk out again. Here they may not.
    for (const auto& move : kTravelMoves)
    {
        if (!mon.Knows(move.ID)) continue;
        bool otherKnows = false;
        for (int i = 0; i < data.PartyCount; i++)
            if (i != slot && data.Party[i].CanFight() && data.Party[i].Knows(move.ID)) otherKnows = true;
        if (!otherKnows)
        {
            detail = move.Name;
            return MoveResult::OnlyOneWithMove;
        }
    }

    int toBox = -1, toSlot = -1;
    int first = data.CurrentBox < kNormalBoxes ? data.CurrentBox : 0;
    for (int n = 0; n < kNormalBoxes && toBox < 0; n++)
    {
        int b = (first + n) % kNormalBoxes;
        for (int i = 0; i < kBoxSlots; i++)
        {
            if (data.Boxes[b][i].Species() != 0) continue;
            toBox = b;
            toSlot = i;
            break;
        }
    }
    if (toBox < 0) return MoveResult::BoxesFull;

    // Put together what the party and that PC slot will hold
    uint8_t* party = SavePart(mem, kPartParty, kPartySize);
    uint8_t* target = SavePart(mem, kPartBoxes, kBoxesSize) + kBoxMons + (toBox * kBoxSlots + toSlot) * kBoxMonSize;
    uint8_t oldParty[kPartySize], newParty[kPartySize], oldTarget[kBoxMonSize], newTarget[kBoxMonSize];
    memcpy(oldParty, party, kPartySize);
    memcpy(newParty, party, kPartySize);
    memcpy(oldTarget, target, kBoxMonSize);

    BoxMon stored = mon;
    stored.RestorePP();
    stored.Store(newTarget);

    uint8_t* slots = newParty + kPartyMons;
    memmove(slots + slot * kPartyMonSize, slots + (slot + 1) * kPartyMonSize, (data.PartyCount - 1 - slot) * kPartyMonSize);
    StoreEmptyPartySlot(slots + (data.PartyCount - 1) * kPartyMonSize);
    Store32(newParty + 4, data.PartyCount - 1);

    if (!backup()) return MoveResult::BackupFailed;

    uint32_t fullSave = mem.Get32(kSaveData) + kFullSaveRequired;
    uint32_t oldFullSave = mem.Get32(fullSave);
    memcpy(target, newTarget, kBoxMonSize);
    memcpy(party, newParty, kPartySize);
    mem.Set32(fullSave, 1);     // or the next save leaves out the PC

    // Look at the result as if for the first time
    Loaded after;
    bool good = Load(mem, after, detail) && after.PartyCount == data.PartyCount - 1
        && after.Boxes[toBox][toSlot].PID() == pid && after.Boxes[toBox][toSlot].OTID() == otid;
    for (int i = 0; good && i < after.PartyCount; i++)
        good = after.Party[i].PID() == data.Party[i < slot ? i : i + 1].PID();
    if (!good)
    {
        memcpy(target, oldTarget, kBoxMonSize);
        memcpy(party, oldParty, kPartySize);
        mem.Set32(fullSave, oldFullSave);
        return MoveResult::WriteFailed;
    }

    mem.Set32(kPartyChanged, 1);
    box = toBox;
    return MoveResult::Moved;
}

}
