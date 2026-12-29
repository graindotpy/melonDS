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

// Tests SoulLinkPCGame, which reads the party and the PC of a soul link game.
//
//   g++ -std=c++17 -fsanitize=address,undefined -I src/frontend/qt_sdl -o /tmp/pc_game_test
//       test/soul-link/pc_game_test.cpp src/frontend/qt_sdl/SoulLinkPCGame.cpp
//   /tmp/pc_game_test

#include <random>

#include "SoulLinkPCGame.h"
#include "pc_fakegame.h"

using namespace SoulLinkPCGame;

static Memory Mem(FakeGame& g) { return Memory(g.Ram.data(), FakeGame::Mask); }

static FakeMon Mon(uint32_t pid, uint16_t met, const char* name)
{
    FakeMon m;
    m.PID = pid; m.Met = met; m.Name = name;
    return m;
}

static void MemoryStaysInBounds()
{
    FakeGame g;
    Memory m = Mem(g);
    CHECK(m.At(0x02000000, 4) != nullptr);
    CHECK(m.At(0x023FFFFC, 4) != nullptr);
    CHECK(m.At(0x023FFFFD, 4) == nullptr);
    CHECK(m.At(0x02400000, 1) == nullptr);
    CHECK(m.At(0x01FFFFFF, 1) == nullptr);
    CHECK(m.At(0, 4) == nullptr);
    CHECK(m.At(0x023FFFFC, 0xFFFFFFFF) == nullptr);
    CHECK(m.Get32(0x03000000) == 0);
    g.Put(0x02000010, 0x89ABCDEF);
    CHECK(m.Get32(0x02000010) == 0x89ABCDEF && m.Get16(0x02000012) == 0x89AB && m.Get8(0x02000011) == 0xCD);

    // With less memory than a DS has, there are fewer addresses to go around
    std::vector<uint8_t> small(0x1000);
    Memory s(small.data(), 0xFFF);
    CHECK(s.At(0x02001004, 4) == &small[4]);
    CHECK(s.At(0x02000FFC, 4) == &small[0xFFC] && s.At(0x02000FFD, 4) == nullptr);
    CHECK(s.At(0x02000000, 0x1001) == nullptr);
}

static void KnowsTheSoulLinkGame()
{
    FakeGame g;
    CHECK(IsRunning(Mem(g), false));
    CHECK(IsRunning(Mem(g), true));

    g.At(0x023DD300)[0] ^= 1;               // another version of the add-on
    CHECK(IsRunning(Mem(g), false));
    CHECK(!IsRunning(Mem(g), true));

    g.Boot();
    g.Put(0x023DDF08, 0);                   // Project PM without the add-on
    CHECK(!IsRunning(Mem(g), false));
    g.Boot();
    g.Put(0x023DDF0C, 3, 2);                // the add-on with another layout
    CHECK(!IsRunning(Mem(g), false));
    g.Boot();
    g.Put(0x0229E768, 0);
    CHECK(!IsRunning(Mem(g), false));
    g.Boot();
    g.Put(0x0229E76C, 0);
    CHECK(!IsRunning(Mem(g), false));
    g.Boot();
    g.Put(0x0229D3C0, 0);
    CHECK(!IsRunning(Mem(g), false));

    std::fill(g.Ram.begin(), g.Ram.end(), 0);
    CHECK(!IsRunning(Mem(g), false));
}

static void FreeOnlyWhenNothingIsGoingOn()
{
    FakeGame g;
    CHECK(GetActivity(Mem(g)) == Activity::Free);

    auto with = [&](uint32_t addr, uint32_t value, int bytes = 4) {
        g.Boot();
        g.Put(addr, value, bytes);
        return GetActivity(Mem(g));
    };
    CHECK(with(0x021CFF94, 0) == Activity::NoSave);
    CHECK(with(0x021CFF94, 0x02FFFFF0) == Activity::NoSave);
    CHECK(with(0x021CFFF4, 0) == Activity::NoSave);
    CHECK(with(FakeGame::Field + 0x0C, 0x02100000) == Activity::NoSave);
    // The save's table of contents has to be what we expect
    CHECK(with(FakeGame::Save + 0x20024 + 0x20, 3) == Activity::NoSave);
    CHECK(with(FakeGame::Save + 0x20024 + 0x24, 0x594) == Activity::NoSave);
    CHECK(with(FakeGame::Save + 0x20024 + 0x250 + 8, 0x1F000) == Activity::NoSave);

    CHECK(with(FakeGame::Field + 0x10, 0x02293000) == Activity::Busy);  // a script or menu
    CHECK(with(0x02291004, 0x02293000) == Activity::Busy);              // a battle or the PC
    // Pointers are to whole words
    CHECK(with(FakeGame::Save + 0x20024 + 0x28, FakeGame::PartyAt + 2) == Activity::NoSave);
    g.Boot();
    memmove(g.At(FakeGame::Save + 2), g.At(FakeGame::Save), 0x20300);
    g.Put(0x021CFF94, FakeGame::Save + 2); g.Put(FakeGame::Field + 0x0C, FakeGame::Save + 2);
    CHECK(GetActivity(Mem(g)) == Activity::NoSave);
    CHECK(with(0x02291000, 0) == Activity::Busy);
    CHECK(with(FakeGame::Field, 0) == Activity::Busy);
    CHECK(with(FakeGame::Field + 0x68, 0) == Activity::Busy);           // between maps
    CHECK(with(FakeGame::Field + 0x70, 1) == Activity::Busy);           // the Underground
    CHECK(with(FakeGame::Field + 0x70, 2) == Activity::Busy);           // the Union Room
    CHECK(with(0x023DDF64, 1, 1) == Activity::Busy);
}

static void ReadsWhereEverythingIs()
{
    FakeGame g;
    // Every order the four data blocks can be stored in
    for (uint32_t i = 0; i < 32; i++) g.PutInBox(i / 30 + 2, i % 30, Mon((i << 13) | 0x55, 20 + i, "BIDOOF"));
    g.AddToParty(Mon(1, 16, "STARLY"));
    FakeMon dp = Mon(2, 17, "Mr Mime");
    dp.MetInPlatinumField = false;
    g.AddToParty(dp);
    FakeMon egg = Mon(3, 18, "EGG");
    egg.Egg = true;
    g.AddToParty(egg);
    FakeMon fainted = Mon(4, 19, "SHINX");
    fainted.HP = 0;
    g.AddToParty(fainted);
    g.AddToParty(Mon(5, 2002, "GIFT"));     // not from an area the add-on knows

    Contents c;
    std::string problem;
    CHECK(Read(Mem(g), c, problem));
    CHECK(c.Areas[16].Where == Place::Party && c.Areas[16].Name == "STARLY");
    CHECK(c.Areas[17].Where == Place::Party && c.Areas[17].Name == "Mr Mime");
    CHECK(c.Areas[18].Where == Place::None);
    CHECK(c.Areas[19].Where == Place::Dead);
    for (uint32_t i = 0; i < 32; i++)
        CHECK(c.Areas[20 + i].Where == Place::Box && c.Areas[20 + i].Name == "BIDOOF");
    int others = 0;
    for (int i = 0; i <= kMaxArea; i++) others += c.Areas[i].Where != Place::None;
    CHECK(others == 3 + 32);

    // Areas that are lost, here or on the friend's side, and the graveyard
    g.PutInBox(14, 5, Mon(10, 100, "GONE"));
    g.PutInBox(13, 29, Mon(11, 101, "FINE"));
    g.At(0x023DDF08 + 0x08 + (17 >> 3))[0] |= 1 << (17 & 7);
    g.At(0x023DDF08 + 0x1A + (20 >> 3))[0] |= 1 << (20 & 7);
    CHECK(Read(Mem(g), c, problem));
    CHECK(c.Areas[17].Where == Place::Dead);
    CHECK(c.Areas[20].Where == Place::Dead);
    CHECK(c.Areas[100].Where == Place::Dead);
    CHECK(c.Areas[101].Where == Place::Box);
}

static void KnowsEveryLostArea()
{
    // Each player's list has a bit for every area
    for (int area = 1; area <= kMaxArea; area++)
        for (uint32_t list : {0x023DDF10u, 0x023DDF22u})
        {
            static FakeGame g;
            g.PutInBox(0, 0, Mon(1, area, "LOST"));
            g.PutInBox(0, 1, Mon(2, area % kMaxArea + 1, "FINE"));
            g.At(list + area / 8)[0] = 1 << (area % 8);
            Contents c;
            std::string problem;
            CHECK(Read(Mem(g), c, problem) && c.Areas[area].Where == Place::Dead && c.Areas[area % kMaxArea + 1].Where == Place::Box);
            g.At(list + area / 8)[0] = 0;
        }
}

static void ReadsWhereItWasCaught()
{
    auto met = [](FakeMon m)
    {
        FakeGame g;
        g.AddToParty(m);
        Contents c;
        std::string problem;
        CHECK(Read(Mem(g), c, problem));
        for (int i = 0; i <= kMaxArea; i++) if (c.Areas[i].Where != Place::None) return i;
        return -1;
    };
    FakeMon m = Mon(1, 143, "X");
    CHECK(met(m) == 143);
    m.Met = 1; CHECK(met(m) == 1);
    m.Met = 144; CHECK(met(m) == -1);
    m.Met = 0; CHECK(met(m) == -1);         // then it's 3002 itself
    // The other field only counts if it's asked for
    m = Mon(1, 20, "X"); m.MetInPlatinumField = false; m.OtherMet = 30;
    CHECK(met(m) == 20);
    m.Met = 0;
    CHECK(met(m) == -1);
}

static void ReadsNames()
{
    auto name = [](std::vector<uint16_t> codes)
    {
        FakeGame g;
        FakeMon m = Mon(1, 16, "");
        m.NameCodes = codes;
        g.AddToParty(m);
        Contents c;
        std::string problem;
        CHECK(Read(Mem(g), c, problem));
        return c.Areas[16].Name;
    };
    CHECK(name({0x121, 0x12A, 0x12B, 0x144, 0x145, 0x15E}) == "09AZaz");
    CHECK(name({0x138, 0x13F, 0x13A, 0x145, 0x152, 0x1BB, 0x1BC}) == "NUPanmf");   // male and female signs
    CHECK(name({0x13A, 0x1BE, 0x1DE, 0x1AB, 0x1AD, 0x1AE, 0x1B3}) == "P- !,.'");
    CHECK(name({0x120, 0x15F, 1, 0xFFFE}) == "????");
    CHECK(name({0x12B, 0xFFFF, 0x12C}) == "A");
    CHECK(name({0xFFFF}) == "");
    CHECK(name(std::vector<uint16_t>(11, 0x12B)) == "AAAAAAAAAA");      // ten at most
}

static void ReadsSeveralFromOneArea()
{
    FakeGame g;
    FakeMon fainted = Mon(9, 40, "GONE");
    fainted.HP = 0;
    g.AddToParty(Mon(1, 30, "ONE")); g.AddToParty(Mon(2, 30, "TWO"));
    g.AddToParty(Mon(3, 31, "THREE"));
    g.AddToParty(fainted);
    g.PutInBox(0, 0, Mon(4, 31, "FOUR"));
    g.PutInBox(0, 1, Mon(5, 32, "FIVE")); g.PutInBox(3, 2, Mon(6, 32, "SIX"));
    g.PutInBox(0, 2, Mon(7, 40, "SEVEN"));
    g.PutInBox(15, 3, Mon(8, 31, "EIGHT"));
    Contents c;
    std::string problem;
    CHECK(Read(Mem(g), c, problem));
    CHECK(c.Areas[30].Where == Place::Party && c.Areas[30].Name == "ONE");
    CHECK(c.Areas[31].Where == Place::Both);
    CHECK(c.Areas[32].Where == Place::Box && c.Areas[32].Name == "FIVE");
    // If one is dead, there is no telling whether that was the linked one
    CHECK(c.Areas[40].Where == Place::Both);
}

static void ReadsANewGame()
{
    FakeGame g;
    Contents c;
    std::string problem;
    CHECK(Read(Mem(g), c, problem));        // no starter yet
    for (int i = 0; i <= kMaxArea; i++) CHECK(c.Areas[i].Where == Place::None);
}

static void WontReadDamagedData()
{
    FakeGame g;
    Contents c;
    std::string problem;
    auto damaged = [&] { problem = ""; bool ok = Read(Mem(g), c, problem); return !ok && !problem.empty(); };
    auto fresh = [&] { g.Boot(); g.AddToParty(Mon(1, 16, "STARLY")); g.AddToParty(Mon(2, 17, "SHINX")); g.PutInBox(3, 3, Mon(3, 18, "X")); };

    fresh(); CHECK(Read(Mem(g), c, problem));
    fresh(); g.At(g.PartySlot(1) + 50)[0] ^= 1; CHECK(damaged());
    fresh(); g.At(g.BoxSlot(3, 3) + 50)[0] ^= 1; CHECK(damaged());
    fresh(); g.At(g.BoxSlot(17, 29) + 135)[0] ^= 1; CHECK(damaged());       // an empty slot counts too
    fresh(); g.At(g.PartySlot(0) + 4)[0] = 1; CHECK(damaged());             // being worked on
    fresh(); g.At(g.PartySlot(0) + 4)[0] = 4; CHECK(damaged());             // known to be bad
    fresh(); g.Put(g.PartyAddr() + 4, 7); CHECK(damaged());
    fresh(); g.Put(g.PartyAddr() + 4, 3); CHECK(damaged());                 // counts an empty slot
    fresh(); g.Put(g.PartyAddr(), 5); CHECK(damaged());
    fresh(); { FakeMon m = Mon(5, 5, "X"); m.Species = 600; g.PutInBox(0, 0, m); CHECK(damaged()); }
    fresh(); { FakeMon m = Mon(5, 5, "X"); m.Level = 0; g.AddToParty(m); CHECK(damaged()); }
    fresh(); { FakeMon m = Mon(5, 5, "X"); m.Level = 101; g.AddToParty(m); CHECK(damaged()); }
    fresh(); { FakeMon m = Mon(5, 5, "X"); m.Level = 100; g.AddToParty(m); CHECK(Read(Mem(g), c, problem)); }
    fresh(); { FakeMon m = Mon(5, 5, "X"); m.HP = 50; g.AddToParty(m); CHECK(damaged()); }
    fresh(); { FakeMon m = Mon(5, 5, "X"); m.HP = m.MaxHP = 0; g.AddToParty(m); CHECK(damaged()); }
    fresh(); { FakeMon m = Mon(5, 5, "X"); m.Species = 0; g.AddToParty(m); CHECK(damaged()); }
    fresh(); { FakeMon m = Mon(5, 5, "X"); m.Species = 493; g.PutInBox(0, 0, m); CHECK(Read(Mem(g), c, problem)); }
    fresh(); { FakeMon m = Mon(5, 5, "X"); m.Species = 494; g.PutInBox(0, 0, m); CHECK(damaged()); }
    fresh(); g.Put(0x021CFF94, 0); CHECK(damaged());
}

// Whatever is in memory, nothing is read from outside it
static void SurvivesAnything()
{
    std::mt19937 rng(1);
    for (int i = 0; i < 300; i++)
    {
        FakeGame g;
        g.AddToParty(Mon(1, 16, "STARLY"));
        // Pointers and tables are where it matters
        const uint32_t places[] = {0x021CFF94, 0x021CFFF4, FakeGame::Field, FakeGame::Field + 0x0C, 0x02291000,
                                   FakeGame::Save + 0x20024 + 0x18, FakeGame::Save + 0x20024 + 0x28, FakeGame::Save + 0x20024 + 0x258};
        for (int n = 0; n < 3; n++) g.Put(places[rng() % 8], rng() % 2 ? rng() : 0x02000000 + rng() % 0x400000);
        Contents c;
        std::string problem;
        IsRunning(Mem(g), true);
        GetActivity(Mem(g));
        Read(Mem(g), c, problem);
    }
    Checks++;
}

int main()
{
    MemoryStaysInBounds();
    KnowsTheSoulLinkGame();
    FreeOnlyWhenNothingIsGoingOn();
    ReadsWhereEverythingIs();
    KnowsEveryLostArea();
    ReadsWhereItWasCaught();
    ReadsNames();
    ReadsSeveralFromOneArea();
    ReadsANewGame();
    WontReadDamagedData();
    SurvivesAnything();
    printf("%d checks, %d failed\n", Checks, Failures);
    return Failures != 0;
}
