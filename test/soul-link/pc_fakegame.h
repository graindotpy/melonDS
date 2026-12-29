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

// A stand-in for the memory of a running soul link game, for the tests of the
// PC rule. It holds only what the rule looks at. The encryption here is
// written separately from the code under test, straight from what
// pret/pokeplatinum documents.

#ifndef PC_FAKEGAME_H
#define PC_FAKEGAME_H

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

inline int Failures = 0, Checks = 0;
#define CHECK(cond) do { Checks++; if (!(cond)) { Failures++; printf("%s:%d: %s\n", __func__, __LINE__, #cond); } } while (0)

struct FakeMon
{
    uint32_t PID = 0x12345678, OTID = 0xCAFE0001;
    uint16_t Species = 396;         // Starly
    uint16_t Item = 0;
    uint16_t Moves[4] = {33, 45, 0, 0};
    uint8_t PP[4] = {3, 4, 0, 0};
    uint8_t PPUps[4] = {0, 1, 0, 0};
    uint8_t Form = 0;
    bool Egg = false;
    uint16_t Met = 16;              // where it was caught
    bool MetInPlatinumField = true; // Platinum stores a newer area number apart
    std::string Name = "STARLY";
    // Party only
    uint8_t Level = 5, Capsule = 0;
    uint16_t HP = 20, MaxHP = 21;
};

struct FakeGame
{
    static constexpr uint32_t Base = 0x02000000, Size = 0x400000, Mask = Size - 1;
    static constexpr uint32_t Save = 0x02270000, Field = 0x02290000;
    // The save's parts are anywhere the game's own table says
    static constexpr uint32_t PlayerAt = 0x64, PartyAt = 0xA0, BoxesAt = 0xCF2C;
    static constexpr uint32_t BoxMonSize = 136, PartyMonSize = 236;
    // The game counts the VBlanks its main loop has waited for. Project PM
    // counts the loops too, but also leaves notes for itself in that place.
    static constexpr uint32_t VBlanks = 0x021CEE74, LoopNote = 0x0229E3D4;

    std::vector<uint8_t> Ram = std::vector<uint8_t>(Size);

    uint8_t* At(uint32_t a) { return &Ram[a - Base]; }
    uint32_t Get(uint32_t a, int n = 4) { uint32_t v = 0; for (int i = 0; i < n; i++) v |= (uint32_t)At(a)[i] << (8*i); return v; }
    void Put(uint32_t a, uint32_t v, int n = 4) { for (int i = 0; i < n; i++) At(a)[i] = v >> (8*i); }

    static uint32_t Next(uint32_t s) { return s * 0x41C64E6D + 0x6073; }
    static void Crypt(uint8_t* p, int len, uint32_t seed)
    {
        for (int i = 0; i < len; i += 2)
        {
            seed = Next(seed);
            p[i] ^= seed >> 16;
            p[i+1] ^= seed >> 24;
        }
    }

    // Which of the four stored blocks holds each of A, B, C, D
    static const int* Order(uint32_t pid)
    {
        static const int orders[24][4] = {
            {0,1,2,3},{0,1,3,2},{0,2,1,3},{0,3,1,2},{0,2,3,1},{0,3,2,1},
            {1,0,2,3},{1,0,3,2},{2,0,1,3},{3,0,1,2},{2,0,3,1},{3,0,2,1},
            {1,2,0,3},{1,3,0,2},{2,1,0,3},{3,1,0,2},{2,3,0,1},{3,2,0,1},
            {1,2,3,0},{1,3,2,0},{2,1,3,0},{3,1,2,0},{2,3,1,0},{3,2,1,0}};
        return orders[((pid >> 13) & 31) % 24];
    }

    static void P16(uint8_t* p, uint32_t v) { p[0] = v; p[1] = v >> 8; }
    static uint32_t G16(const uint8_t* p) { return p[0] | (p[1] << 8); }

    static std::vector<uint8_t> EncodeBox(const FakeMon& m)
    {
        std::vector<uint8_t> out(BoxMonSize);
        for (int i = 0; i < 4; i++) out[i] = m.PID >> (8*i);
        const int* order = Order(m.PID);
        uint8_t* a = &out[8 + 32*order[0]];
        uint8_t* b = &out[8 + 32*order[1]];
        uint8_t* c = &out[8 + 32*order[2]];
        uint8_t* d = &out[8 + 32*order[3]];
        P16(a, m.Species);
        P16(a + 2, m.Item);
        P16(a + 4, m.OTID); P16(a + 6, m.OTID >> 16);
        for (int i = 0; i < 4; i++) { P16(b + 2*i, m.Moves[i]); b[8+i] = m.PP[i]; b[12+i] = m.PPUps[i]; }
        b[0x13] = m.Egg ? 0x40 : 0;
        b[0x18] = m.Form << 3;
        if (m.MetInPlatinumField) { P16(b + 0x1E, m.Met); P16(d + 0x18, 3002); }
        else P16(d + 0x18, m.Met);
        int n = 0;
        for (char ch : m.Name)
            P16(c + 2*n++, ch >= 'A' && ch <= 'Z' ? 0x12B + ch - 'A' : ch >= 'a' && ch <= 'z' ? 0x145 + ch - 'a' : 0x1DE);
        P16(c + 2*n, 0xFFFF);
        uint16_t sum = 0;
        for (int i = 8; i < (int)BoxMonSize; i += 2) sum += G16(&out[i]);
        P16(&out[6], sum);
        Crypt(&out[8], 128, sum);
        return out;
    }
    static std::vector<uint8_t> EncodeParty(const FakeMon& m)
    {
        std::vector<uint8_t> out = EncodeBox(m);
        out.resize(PartyMonSize);
        out[0x8C] = m.Level; out[0x8D] = m.Capsule;
        P16(&out[0x8E], m.HP); P16(&out[0x90], m.MaxHP);
        Crypt(&out[0x88], PartyMonSize - 0x88, m.PID);
        return out;
    }
    static std::vector<uint8_t> Empty(int size)
    {
        std::vector<uint8_t> out(size);
        Crypt(&out[8], 128, 0);
        if (size > (int)BoxMonSize) Crypt(&out[0x88], size - 0x88, 0);
        return out;
    }

    uint32_t PartyAddr() const { return Save + 0x14 + PartyAt; }
    uint32_t PartySlot(int i) const { return PartyAddr() + 8 + i * PartyMonSize; }
    uint32_t BoxesAddr() const { return Save + 0x14 + BoxesAt; }
    uint32_t BoxSlot(int box, int i) const { return BoxesAddr() + 4 + (box * 30 + i) * BoxMonSize; }
    void PutBytes(uint32_t a, const std::vector<uint8_t>& b) { memcpy(At(a), b.data(), b.size()); }

    FakeGame() { Boot(); }

    // Fresh into the field with an empty party and PC
    void Boot()
    {
        std::fill(Ram.begin(), Ram.end(), 0);

        // The add-on's code: anything with the CRC of the real thing
        const uint32_t start = 0x023DD240, end = 0x023DDF04;
        for (uint32_t a = start; a < end - 4; a++) At(a)[0] = a * 7;
        ForgeCRC(start, end, 0x9545F201);
        memcpy(At(0x023DDF08), "KNLS\2\0", 6);

        // The multiplayer part's
        Put(0x0229E768, 0xCAFE1234); Put(0x0229E76C, 0x5678CAFE);
        Put(0x0229D3C0, 0x42524731);

        // The save
        Put(0x021CFF94, Save);
        PutPart(1, 0x2C, PlayerAt);
        PutPart(2, 0x590, PartyAt);
        PutPart(0x25, 0x121C8, BoxesAt);
        Put(Save + 0x14 + PlayerAt + 0x14, 0x11112222);
        Put(PartyAddr(), 6);
        for (int i = 0; i < 6; i++) PutBytes(PartySlot(i), Empty(PartyMonSize));
        for (int b = 0; b < 18; b++) for (int i = 0; i < 30; i++) PutBytes(BoxSlot(b, i), Empty(BoxMonSize));

        // Walking around
        Put(0x021CFFF4, Field);
        Put(Field, 0x02291000);             // process manager
        Put(0x02291000, 0x02292000);        // its parent, no child
        Put(Field + 0x0C, Save);
        Put(Field + 0x1C, 0x02294000);      // the map it's on
        Put(0x02294000, 411);
        Put(Field + 0x68, 1);
        Put(0x0229E3D8, 0x44);
        Put(LoopNote, 500);
        Put(VBlanks, 1000);
    }

    void PutPart(int id, uint32_t size, uint32_t at)
    {
        uint32_t info = Save + 0x20024 + id * 0x10;
        size += 4 - (size % 4) + 4;
        Put(info, id); Put(info + 4, size); Put(info + 8, at);
    }

    void ForgeCRC(uint32_t start, uint32_t end, uint32_t target)
    {
        auto step = [](uint32_t c) { for (int i = 0; i < 8; i++) c = (c >> 1) ^ ((c & 1) ? 0xEDB88320 : 0); return c; };
        uint32_t crc = 0xFFFFFFFF;
        for (uint32_t a = start; a < end - 4; a++) crc = step(crc ^ At(a)[0]);
        // Run the last four bytes backwards from the wanted result
        uint32_t want = ~target;
        for (int n = 0; n < 32; n++) want = (want & 0x80000000) ? ((want ^ 0xEDB88320) << 1) | 1 : want << 1;
        Put(end - 4, crc ^ want);
    }

    int PartyCount() { return Get(PartyAddr() + 4); }
    void AddToParty(const FakeMon& m)
    {
        int n = PartyCount();
        PutBytes(PartySlot(n), EncodeParty(m));
        Put(PartyAddr() + 4, n + 1);
    }
    void PutInBox(int box, int slot, const FakeMon& m) { PutBytes(BoxSlot(box, slot), EncodeBox(m)); }

    // What the player does by hand
    void RemoveFromParty(int slot)
    {
        int n = PartyCount();
        for (int i = slot; i < n - 1; i++) memmove(At(PartySlot(i)), At(PartySlot(i + 1)), PartyMonSize);
        PutBytes(PartySlot(n - 1), Empty(PartyMonSize));
        Put(PartyAddr() + 4, n - 1);
    }
    void ClearBox(int box, int slot) { PutBytes(BoxSlot(box, slot), Empty(BoxMonSize)); }

    int FindInParty(uint32_t pid)
    {
        for (int i = 0; i < PartyCount(); i++) if (Get(PartySlot(i)) == pid) return i;
        return -1;
    }
    int FindInBoxes(uint32_t pid)
    {
        for (int i = 0; i < 540; i++) if (Get(BoxSlot(i / 30, i % 30)) == pid) return i;
        return -1;
    }

    void SetSaveCount(uint32_t n) { Put(Save + 0x20018, n); }
    void NewFrame()
    {
        Put(VBlanks, Get(VBlanks) + 1);
        if (Get(VBlanks) % 2) Put(LoopNote, Get(LoopNote) + 1);
    }
    void SetBusy(bool busy) { Put(Field + 0x10, busy ? 0x02293000 : 0); }

    // All of it, apart from what changes every frame
    std::vector<uint8_t> Still()
    {
        std::vector<uint8_t> ram = Ram;
        for (uint32_t a : {LoopNote, VBlanks}) memset(&ram[a - Base], 0, 4);
        return ram;
    }
};

#endif // PC_FAKEGAME_H
