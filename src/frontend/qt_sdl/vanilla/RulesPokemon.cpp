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

#include "RulesPokemon.h"

namespace Vanilla
{

namespace
{

constexpr u32 kSaveData = 0x021C0794;       // SaveData*
// From SaveData. The game has these in a table, but they never change
constexpr u32 kTrainerName = 0x7C, kTrainerNameMax = 7;
constexpr u32 kTrainerId = 0x8C;
constexpr u32 kParty = 0xAC;
constexpr u32 kBoxes = 0xCF40;

constexpr u32 kPartyMons = 8, kPartyMax = 6;            // after its size and count
constexpr u32 kBoxMons = 4, kBoxCount = 18, kSlots = 30;
constexpr u32 kPartyMonSize = 236, kBoxMonSize = 136;

constexpr u32 kPlatinumPlace = 3002;    // "see the other field"
constexpr u32 kGiftTerrain = 24;
constexpr u32 kPlatinumGame = 12;
constexpr u32 kShedinja = 292;

u32 Get16(const u8* p) { return p[0] | (p[1] << 8); }
u32 Get32(const u8* p) { return Get16(p) | (Get16(p + 2) << 16); }

// The part of a Pokemon that boxes keep too
struct Mon
{
    u8 raw[kBoxMonSize];

    // Without its encryption. False if it's damaged
    bool Load(const u8* data)
    {
        memcpy(raw, data, sizeof(raw));
        if (Get16(raw + 4) != 0) return false;
        u32 seed = Get16(raw + 6), sum = 0;
        for (u32 i = 8; i < kBoxMonSize; i += 2)
        {
            seed = seed * 0x41C64E6D + 0x6073;
            const u32 v = Get16(raw + i) ^ (seed >> 16);
            raw[i] = (u8)v;
            raw[i + 1] = (u8)(v >> 8);
            sum += v;
        }
        return (sum & 0xFFFF) == Get16(raw + 6) && Species() <= 493;
    }
    const u8* Block(int which) const
    {
        static constexpr u8 orders[24][4] = {
            {0,1,2,3}, {0,1,3,2}, {0,2,1,3}, {0,3,1,2}, {0,2,3,1}, {0,3,2,1},
            {1,0,2,3}, {1,0,3,2}, {2,0,1,3}, {3,0,1,2}, {2,0,3,1}, {3,0,2,1},
            {1,2,0,3}, {1,3,0,2}, {2,1,0,3}, {3,1,0,2}, {2,3,0,1}, {3,2,0,1},
            {1,2,3,0}, {1,3,2,0}, {2,1,3,0}, {3,1,2,0}, {2,3,1,0}, {3,2,1,0},
        };
        return raw + 8 + 32 * orders[((Get32(raw) >> 13) & 31) % 24][which];
    }
    u32 Species() const { return Get16(Block(0)); }
    u32 OT() const { return Get32(Block(0) + 4); }
    u32 Exp() const { return Get32(Block(0) + 8); }
    u32 IVs() const { return Get32(Block(1) + 0x10) & 0x3FFFFFFF; }
    int Form() const { return Block(1)[0x18] >> 3; }
    bool Egg() const { return Get32(Block(1) + 0x10) & (1 << 30); }
    bool Dead() const { return Get16(Block(1) + 0x1A) == RULES_DEAD; }
    u32 Game() const { return Block(2)[0x17]; }
    u32 Terrain() const { return Block(3)[0x1D]; }
    // Places are in two fields, one of them for those that Diamond doesn't have
    u32 Place(u32 diamond, u32 platinum) const
    {
        const u32 d = Get16(Block(3) + diamond), p = Get16(Block(1) + platinum);
        return (d == kPlatinumPlace && p != 0) ? p : d;
    }
    u32 Met() const { return Place(0x18, 0x1E); }
    u32 EggFrom() const { return Place(0x16, 0x1C); }

    int Key(u32 trainer, u32 friendId) const
    {
        if (Egg() || Species() == kShedinja) return kKeyNone;
        if (Met() == 2001)
        {
            switch (OT() & 0xFFFF)
            {
            case 25643: return kKeyAbra;
            case 44142: return kKeyChatot;
            case 19248: return kKeyHaunter;
            case 53277: return kKeyMagikarp;
            }
            return kKeyNone;
        }
        if ((OT() != trainer && (!friendId || OT() != friendId)) || Game() != kPlatinumGame) return kKeyNone;
        if (EggFrom() == 2010) return kKeyRiolu;
        if (EggFrom() == 2011) return kKeyTogepi;
        if (EggFrom() != 0) return kKeyNone;        // from the day care
        const u32 met = Met();
        if (Terrain() == kGiftTerrain)
            return met == 16 ? kKeyStarter : met == 10 ? kKeyEevee : met == 12 ? kKeyPorygon : kKeyNone;
        return met < (u32)kKeyAreas ? (int)met : kKeyNone;
    }
};

}

std::string FromGameText(const u8* chars, int max)
{
    std::string text;
    for (int i = 0; i < max; i++)
    {
        const u32 c = Get16(chars + 2 * i);
        if (c == 0xFFFF) break;
        if (c >= 0x121 && c <= 0x12A) text += (char)('0' + c - 0x121);
        else if (c >= 0x12B && c <= 0x144) text += (char)('A' + c - 0x12B);
        else if (c >= 0x145 && c <= 0x15E) text += (char)('a' + c - 0x145);
        else if (c == 0x188) text += 'e';           // with an accent, as in Poke
        else switch (c)
        {
        case 0x1AB: text += '!'; break;
        case 0x1AD: text += ','; break;
        case 0x1AE: text += '.'; break;
        case 0x1B3: text += '\''; break;
        case 0x1BB: case 0x1BC: break;              // Nidoran's male and female signs
        case 0x1BE: text += '-'; break;
        case 0x1DE: text += ' '; break;
        default: text += '?';
        }
    }
    return text;
}

std::string TrainerName(const Context& c)
{
    u8 name[2 * kTrainerNameMax];
    return c.Read(c.Read32(kSaveData) + kTrainerName, name, sizeof(name)) ? FromGameText(name, kTrainerNameMax) : "";
}

bool ReadPokemon(const Context& c, u32 friendId, std::vector<SavedPokemon>& out, u32& trainerId)
{
    const u32 save = c.Read32(kSaveData);
    std::vector<u8> party(kPartyMons + kPartyMax * kPartyMonSize), boxes(kBoxMons + kBoxCount * kSlots * kBoxMonSize);
    out.clear();
    if ((save & 3) || !c.Read(save + kParty, party.data(), (u32)party.size())
        || !c.Read(save + kBoxes, boxes.data(), (u32)boxes.size())) return false;
    trainerId = c.Read32(save + kTrainerId);
    const u32 count = Get32(&party[4]);
    if (Get32(&party[0]) != kPartyMax || count > kPartyMax) return false;

    for (u32 i = 0; i < count + kBoxCount * kSlots; i++)
    {
        const bool inParty = i < count;
        const u8* data = inParty ? &party[kPartyMons + i * kPartyMonSize] : &boxes[kBoxMons + (i - count) * kBoxMonSize];
        Mon mon;
        if (Get16(data + 4) & 3) return false;      // the game has it open
        if (!mon.Load(data) || mon.Species() == 0) continue;
        SavedPokemon p;
        p.pid = Get32(mon.raw);
        p.otid = mon.OT();
        p.species = mon.Species();
        p.box = inParty ? -1 : (int)((i - count) / kSlots);
        p.key = mon.Key(trainerId, friendId);
        p.dead = mon.Dead();
        p.egg = mon.Egg();
        p.name = FromGameText(mon.Block(2), 10);
        p.exp = mon.Exp();
        p.ivs = mon.IVs();
        p.form = mon.Form();
        out.push_back(std::move(p));
    }
    return true;
}

}
