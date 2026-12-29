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

// Tests SoulLinkAreas on its own, with a stand-in for the game's memory.
//
//   g++ -std=c++17 -fsanitize=address,undefined -I src/frontend/qt_sdl -o /tmp/areas_test
//       test/soul-link/areas_test.cpp src/frontend/qt_sdl/SoulLinkAreas.cpp
//   /tmp/areas_test

#include <cstdio>
#include <cstring>
#include <vector>

#include "SoulLinkAreas.h"

using Event = SoulLinkAreas::Event;
using Storage = SoulLinkAreas::Storage;

static int Failures = 0, Checks = 0;
#define CHECK(cond) do { Checks++; if (!(cond)) { Failures++; printf("line %d: %s\n", __LINE__, #cond); } } while (0)

struct MemoryStorage : Storage
{
    bool Exists = false, FailRead = false, FailWrite = false;
    std::string Text;
    int Reads = 0, Writes = 0;

    ReadResult Read(std::string& text) override
    {
        Reads++;
        if (FailRead) return ReadResult::Failed;
        if (!Exists) return ReadResult::Missing;
        text = Text;
        return ReadResult::Ok;
    }
    bool Write(const std::string& text) override
    {
        Writes++;
        if (FailWrite) return false;
        Exists = true;
        Text = text;
        return true;
    }
};

static void Put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = v >> (8*i); }
static uint32_t Get32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

struct Game
{
    static constexpr uint32_t Mask = 0x3FFFFF;
    static constexpr uint32_t Code = 0x3DD240, State = 0x3DDF08, Block = 0x300014;

    std::vector<uint8_t> Ram = std::vector<uint8_t>(Mask + 1);
    std::vector<uint8_t> Save = std::vector<uint8_t>(0x80000, 0xFF);
    MemoryStorage File;
    SoulLinkAreas Areas;
    uint32_t Trainer = 0x12345678;
    uint32_t Counter = 0;
    uint32_t Checksum = 0;

    // Fills the code area with bytes that have the CRC of the real thing
    void LoadCode(uint32_t target = 0x9545F201)
    {
        const uint32_t end = 0x3DDF04;
        for (uint32_t a = Code; a < end; a++) Ram[a] = a * 7;
        uint32_t table[256];
        for (uint32_t i = 0; i < 256; i++)
        {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c >> 1) ^ ((c & 1) ? 0xEDB88320 : 0);
            table[i] = c;
        }
        uint32_t crc = ~0u;
        for (uint32_t a = Code; a < end - 4; a++) crc = (crc >> 8) ^ table[(crc ^ Ram[a]) & 0xFF];
        uint32_t want = ~target;
        uint8_t index[4];
        for (int i = 3; i >= 0; i--)
        {
            int j = 0;
            while ((table[j] >> 24) != (want >> 24)) j++;
            index[i] = j;
            want = (want ^ table[j]) << 8;
        }
        for (int i = 0; i < 4; i++)
        {
            Ram[end - 4 + i] = (crc ^ index[i]) & 0xFF;
            crc = (crc >> 8) ^ table[index[i]];
        }
    }

    void Boot()
    {
        std::fill(Ram.begin(), Ram.end(), 0);
        LoadCode();
        memcpy(&Ram[State], "KNLS\2\0", 6);
        LoadSave();
    }
    void Mark(uint32_t list, int area) { Ram[State + list + (area >> 3)] |= 1 << (area & 7); }
    bool Dead(int area) { return Ram[State + 8 + (area >> 3)] & (1 << (area & 7)); }
    void Use(int area) { Mark(0x2C, area); }
    void Fail(int area) { Use(area); Mark(8, area); }
    void PartnerFails(int area) { Mark(0x1A, area); }
    bool PartnerDead(int area) { return Ram[State + 0x1A + (area >> 3)] & (1 << (area & 7)); }
    // The line the record should have for the last save
    std::string Line(const std::string& areas)
    {
        char start[64];
        snprintf(start, sizeof(start), "save %08X %u %04X areas", Trainer, Counter, Checksum);
        return start + areas + "\n";
    }

    // The game fills in the footer in memory, then writes it all out
    void StartSave(uint32_t counter)
    {
        Counter = counter;
        uint8_t* block = &Ram[Block];
        Put32(block + 0x78, Trainer);
        uint8_t* footer = block + 0xCF18;
        Put32(footer, 1);
        Put32(footer + 4, counter);
        Put32(footer + 8, 0xCF2C);
        Put32(footer + 12, 0x20060623);
        Put32(footer + 16, ++Checksum << 16);
    }
    uint8_t* Copy() { return &Save[(Counter & 1) ? 0x40000 : 0]; }
    void FinishSave() { memcpy(Copy(), &Ram[Block], 0xCF2C); }
    void LoadSave() { memcpy(&Ram[Block], Copy(), 0xCF2C); }
    void WriteSave(uint32_t counter)
    {
        StartSave(counter);
        CHECK(Tick() == Event::None);
        FinishSave();
    }

    Event Tick(bool advance = true)
    {
        if (advance)
        {
            Put32(&Ram[0x3DDF68], Get32(&Ram[0x3DDF68]) + 1);
            Put32(&Ram[0x3DDF6C], 0x02300000);
        }
        return Areas.Frame(Ram.data(), Mask, Save.data(), Save.size(), File);
    }
    // Runs a while and returns the one event that wasn't None
    Event Run(int frames = 30)
    {
        Event seen = Event::None;
        for (int i = 0; i < frames; i++)
            if (Event e = Tick(); e != Event::None) { CHECK(seen == Event::None); seen = e; }
        return seen;
    }
};

static const std::string Header = "melonDS failed soul link areas 1\n";

static void TestRemembers()
{
    Game g;
    g.WriteSave(5);
    g.Boot();
    CHECK(g.Run() == Event::None);
    CHECK(g.File.Reads == 1 && g.File.Writes == 0);

    // Nothing is written until the game saves, or if there's nothing to note
    g.Use(21);
    g.WriteSave(6);
    g.Run();
    CHECK(g.File.Writes == 0);
    g.Fail(20);
    g.PartnerFails(33);     // not noted: it may not have been saved over there
    g.Run(500);
    CHECK(g.File.Writes == 0);
    g.WriteSave(7);
    CHECK(g.Run() == Event::None);
    CHECK(g.File.Writes == 1);
    std::string line7 = g.Line(" 20");
    CHECK(g.File.Text == Header + line7 + "end 1\n");

    g.Boot();
    g.Use(20);
    g.Use(21);
    CHECK(g.Tick() == Event::None && !g.Dead(20));
    CHECK(g.Run() == Event::Restored);
    CHECK(g.Areas.GetRestoredCount() == 1);
    CHECK(g.Ram[Game::State + 6] == 1 && g.Ram[Game::State + 0x54] == 1);
    for (int a = 0; a < 144; a++) CHECK(g.Dead(a) == (a == 20) && !g.PartnerDead(a));

    g.Fail(143);
    g.Fail(1);
    g.WriteSave(8);
    g.Run();
    CHECK(g.File.Text == Header + line7 + g.Line(" 1 20 143") + "end 2\n");

    // What the add-on worked out for itself isn't counted again
    g.Boot();
    g.Mark(8, 20);
    CHECK(g.Run() == Event::Restored && g.Areas.GetRestoredCount() == 2);
}

// The add-on clears its lists in the first tick that sees the save, and a
// frame can end in the middle of that tick.
static void TestWaitsForSetup()
{
    Game g;
    g.WriteSave(5);
    g.Boot();
    g.Run();
    g.Fail(20);
    g.WriteSave(6);
    g.Run();

    g.Boot();
    g.Use(20);
    CHECK(g.Tick() == Event::None);
    for (int i = 0; i < 5; i++) CHECK(g.Tick(false) == Event::None);
    CHECK(g.File.Reads == 1 && !g.Dead(20));
    memset(&g.Ram[Game::State + 8], 0, 18);
    CHECK(g.Run() == Event::Restored && g.Dead(20));
}

static void TestUnsavedIsForgotten()
{
    Game g;
    g.WriteSave(5);
    g.Boot();
    g.Run();
    g.Fail(20);
    g.Run();
    g.Boot();
    CHECK(g.Run() == Event::None);
    CHECK(!g.Dead(20) && !g.File.Exists);
}

// Going between two versions of one run, whatever their save numbers
static void TestBackups()
{
    Game g;
    g.WriteSave(5);
    g.Boot();
    g.Run();
    g.Fail(20);
    g.WriteSave(6);
    g.Run();
    auto early = g.Save;
    g.Fail(40);
    for (int i = 7; i <= 10; i++) { g.WriteSave(i); g.Run(); }
    auto late = g.Save;

    g.Save = early;
    g.Counter = 6;
    g.Boot();
    CHECK(g.Run() == Event::Restored);
    CHECK(g.Dead(20) && !g.Dead(40));
    g.Use(20);
    g.Fail(30);
    for (int i = 7; i <= 9; i++) { g.WriteSave(i); g.Run(); }

    g.Save = late;
    g.Counter = 10;
    g.Boot();
    CHECK(g.Run() == Event::Restored);
    CHECK(g.Dead(20) && !g.Dead(30) && g.Dead(40));
}

static void TestOtherSaves()
{
    // Another trainer's save under the same name, and back again
    Game g;
    g.WriteSave(5);
    g.Boot();
    g.Run();
    g.Fail(20);
    g.WriteSave(6);
    g.Run();
    auto mine = g.Save;
    uint32_t checksum = g.Checksum;
    g.Trainer = 0x99999999;
    g.Checksum = checksum - 1;
    g.StartSave(6);
    g.FinishSave();
    g.Boot();
    CHECK(g.Run() == Event::None && !g.Dead(20));
    g.Fail(50);
    g.WriteSave(7);
    g.Run();
    g.Save = mine;
    g.Counter = 6;
    g.Boot();
    CHECK(g.Run() == Event::Restored && g.Dead(20) && !g.Dead(50));

    // No save at all
    Game n;
    n.File = g.File;
    int writes = n.File.Writes;
    n.Boot();
    CHECK(n.Run() == Event::None);
    CHECK(!n.Dead(20) && n.File.Writes == writes);
}

static void TestBadRecords()
{
    const std::string good = Header + "save 12345678 1 ABCD areas 20 143\nsave 12345678 2 0001 areas 1\nend 2\n";
    SoulLinkAreas::Record r;
    CHECK(SoulLinkAreas::FromText(good, r) && r.size() == 2 && SoulLinkAreas::ToText(r) == good);
    std::string crlf = "\xEF\xBB\xBF";
    for (char c : good) { if (c == '\n') crlf += '\r'; crlf += c; }
    CHECK(SoulLinkAreas::FromText(crlf, r) && r.size() == 2);
    // Cut short anywhere, it's noticed, and never gives an area that wasn't there
    for (size_t i = 0; i < good.size(); i++)
    {
        CHECK(!SoulLinkAreas::FromText(good.substr(0, i), r));
        CHECK(good.find(SoulLinkAreas::ToText(r).substr(0, SoulLinkAreas::ToText(r).find("end"))) == 0);
    }

    const std::string save = "save 12345678 5 0001 areas";
    for (std::string bad : {std::string(), std::string(5000, '\0'), std::string(5000, 'x'), std::string(5000, '\n'),
        std::string("melonDS failed soul link areas 2\nend 0\n"),
        Header + save + " 0\nend 1\n", Header + save + " 144\nend 1\n", Header + save + " -1\nend 1\n",
        Header + save + " 99999999999999999999\nend 1\n", Header + save + " 20 x\nend 1\n",
        Header + save + "  20\nend 1\n", Header + save + " 20 \nend 1\n", Header + save + " 20",
        Header + "save 12345678 5 10001 areas 20\nend 1\n", Header + "save 12345678 5\nend 1\n"})
    {
        Game g;
        g.File.Exists = true;
        g.File.Text = bad;
        g.StartSave(5);
        g.FinishSave();
        g.Boot();
        CHECK(g.Run() == Event::RecordDamaged);
        for (int a = 0; a < 144; a++) CHECK(!g.Dead(a) && !g.PartnerDead(a));
        // It recovers with the next save
        g.Fail(20);
        g.WriteSave(6);
        CHECK(g.Run() == Event::None);
        CHECK(g.File.Text == Header + g.Line(" 20") + "end 1\n");
    }

    // One bad line doesn't cost the others
    const std::string other = "save 12345678 4 ABCD areas 7\n";
    for (std::string bad : {Header + "x\n" + other + save + " 20\nend 3\n", "x\n" + other + save + " 20\nend 2\n",
        Header + other + save + " 20\n", Header + other + save + " 20\nend 3\n",
        Header + other + "end 1\n" + save + " 20\nend 2\n", Header + other + save + " 20\nend 2\nend 2\n"})
    {
        Game g;
        g.File.Exists = true;
        g.File.Text = bad;
        g.StartSave(5);
        g.FinishSave();
        std::string line5 = g.Line(" 20");
        g.Boot();
        CHECK(g.Run() == Event::RecordDamaged && g.Dead(20));
        g.Use(20);
        g.WriteSave(6);
        g.Run();
        CHECK(g.File.Text == Header + other + line5 + g.Line(" 20") + "end 3\n");
    }
}

static void TestLongRecord()
{
    Game g;
    g.WriteSave(5);
    g.Boot();
    g.Run();
    g.Fail(20);
    for (int i = 6; i < 1106; i++) { g.WriteSave(i); g.Run(3); }
    SoulLinkAreas::Record r;
    CHECK(SoulLinkAreas::FromText(g.File.Text, r) && r.size() == 1000);
    CHECK(r.front().Counter == 106 && r.back().Counter == 1105);
}

static void TestFileErrors()
{
    // Held for a moment when the game starts: told once, then it works
    Game g;
    g.WriteSave(5);
    g.Boot();
    g.Run();
    g.Fail(20);
    g.WriteSave(6);
    g.Run();
    g.File.FailRead = true;
    g.Boot();
    CHECK(g.Run(400) == Event::ReadFailed);
    CHECK(g.File.Reads < 8 && !g.Dead(20) && g.File.Writes == 1);
    g.File.FailRead = false;
    CHECK(g.Run(200) == Event::Restored && g.Dead(20));

    // Even if the game saves before it works, once finished and once not
    g.File.FailRead = true;
    g.Boot();
    g.Use(20);
    CHECK(g.Run() == Event::ReadFailed);
    std::string text = g.File.Text;
    g.WriteSave(7);
    g.Run();
    std::string line7 = g.Line(" 20");
    g.Fail(25);
    g.WriteSave(8);
    g.Run(200);
    CHECK(g.File.Text == text);
    g.StartSave(9);
    g.Run(5);
    g.File.FailRead = false;
    CHECK(g.Run(200) == Event::Restored && g.Dead(20));
    g.FinishSave();
    g.Run();
    SoulLinkAreas::Record r;
    CHECK(SoulLinkAreas::FromText(g.File.Text, r) && r.size() == 4);
    CHECK(g.File.Text.find(line7) != std::string::npos);
    CHECK(g.File.Text.find(g.Line(" 20 25")) != std::string::npos);
    g.Boot();
    CHECK(g.Run() == Event::Restored && g.Dead(20) && g.Dead(25));

    // The same for writing
    g.Use(20);
    g.Use(25);
    g.Fail(30);
    g.File.FailWrite = true;
    g.File.Writes = 0;
    g.WriteSave(10);
    CHECK(g.Run(400) == Event::WriteFailed);
    CHECK(g.File.Writes < 8);
    g.File.FailWrite = false;
    CHECK(g.Run(200) == Event::None);
    CHECK(g.File.Text.find(g.Line(" 20 25 30")) != std::string::npos);
    int writes = g.File.Writes;
    g.Run(500);
    CHECK(g.File.Writes == writes);

    // A restart in between doesn't lose it either
    g.Fail(31);
    g.File.FailWrite = true;
    g.WriteSave(11);
    CHECK(g.Run() == Event::WriteFailed);
    g.File.FailWrite = false;
    g.Boot();
    CHECK(g.Run() == Event::Restored && g.Dead(31));
    CHECK(g.File.Text.find(g.Line(" 20 25 30 31")) != std::string::npos);
}

static void TestLeavesOtherGamesAlone()
{
    // No add-on, a different build of it, and one that hasn't started
    for (int kind = 0; kind < 3; kind++)
    {
        Game g;
        g.File.Exists = true;
        g.File.Text = Header + "save 12345678 5 0001 areas 20\nend 1\n";
        g.StartSave(5);
        g.FinishSave();
        g.Boot();
        g.Use(20);
        if (kind == 0) g.Ram[Game::State] = 'X';
        if (kind == 1) g.Ram[Game::Code + 100] ^= 1;
        auto before = g.Ram;
        for (int i = 0; i < 200; i++)
        {
            if (i == 100) { g.StartSave(6); memcpy(&before[Game::Block], &g.Ram[Game::Block], 0xCF2C); }
            if (i == 110) g.FinishSave();
            CHECK(g.Tick(kind != 2) == Event::None);
        }
        if (kind != 2)
        {
            memcpy(&before[0x3DDF68], &g.Ram[0x3DDF68], 8);
        }
        CHECK(g.Ram == before);
        CHECK(g.File.Reads == 0 && g.File.Writes == 0);
    }
}

static void TestSaveInProgress()
{
    Game g;
    g.WriteSave(5);
    g.Boot();
    g.Run();
    g.Fail(20);

    // Nothing is stored while the save is only in memory, however long
    g.StartSave(6);
    CHECK(g.Run(500) == Event::None && g.File.Writes == 0);
    // What happens in the meantime isn't part of it
    g.Fail(21);
    memcpy(g.Copy(), &g.Ram[Game::Block], 0xCF18 + 8);
    CHECK(g.Run() == Event::None && g.File.Writes == 0);
    g.FinishSave();
    CHECK(g.Tick() == Event::None && g.File.Writes == 1);
    std::string line6 = g.Line(" 20");
    CHECK(g.File.Text == Header + line6 + "end 1\n");
    g.WriteSave(7);
    g.Run();
    CHECK(g.File.Text == Header + line6 + g.Line(" 20 21") + "end 2\n");
}

static void TestSavestates()
{
    for (uint32_t extraTicks : {0u, 100000u})
    {
        Game g;
        g.WriteSave(5);
        g.Boot();
        g.Run();
        g.Fail(20);
        g.WriteSave(6);
        g.Run();
        auto ram = g.Ram, save = g.Save;    // a state, perhaps from a longer session
        Put32(&ram[0x3DDF68], Get32(&ram[0x3DDF68]) + extraTicks);
        g.Fail(30);
        g.WriteSave(7);
        g.Run();
        std::string text = g.File.Text;

        auto undoRam = g.Ram, undoSave = g.Save;
        g.Ram = ram;
        g.Save = save;
        g.Run();
        CHECK(g.File.Text == text && !g.Dead(30));
        g.Ram = undoRam;
        g.Save = undoSave;
        g.Run();
        CHECK(g.File.Text == text && g.Dead(20) && g.Dead(30));

        g.Boot();
        CHECK(g.Run() == Event::Restored && g.Dead(20) && g.Dead(30));
    }

    // Making the very same save again, this time with nothing to note
    Game g;
    g.WriteSave(5);
    g.Boot();
    g.Run();
    auto ram = g.Ram, save = g.Save;
    uint32_t checksum = g.Checksum;
    g.Fail(20);
    g.WriteSave(6);
    g.Run();
    g.Ram = ram;
    g.Save = save;
    g.Run();
    g.Checksum = checksum;
    g.WriteSave(6);
    g.Run();
    CHECK(g.File.Text == Header + "end 0\n");
}

// Changing the save folder restarts the game with the same save elsewhere
static void TestMovedSave()
{
    for (bool same : {true, false})
    {
        Game g;
        g.WriteSave(5);
        g.Boot();
        g.Run();
        g.Fail(20);
        g.WriteSave(6);
        g.Run();
        std::string text = g.File.Text;
        g.File = MemoryStorage();
        if (!same) g.Save[0xCF18 + 18] ^= 1;    // another save, equally old
        g.Boot();
        g.Use(20);
        CHECK(g.Run() == (same ? Event::Restored : Event::None));
        CHECK(g.Dead(20) == same);
        CHECK(g.File.Text == text);

        // Back to the first folder, where the file is from before
        g.Use(20);
        std::string old = g.File.Text;
        g.Fail(21);
        g.WriteSave(7);
        g.Run();
        g.File.Text = old;
        g.Boot();
        CHECK(g.Run() == Event::Restored && g.Dead(21));
    }
}

// Nothing that turns up as the save's address may be read past the end
static void TestSaveAddress()
{
    for (uint32_t ptr : {1u, 0x023FFFF0u, 0x023F3000u, 0xFFFFFFFFu, 0x02000000u})
    {
        Game g;
        g.Boot();
        for (int i = 1; i < 50; i++)
        {
            Put32(&g.Ram[0x3DDF68], i);
            Put32(&g.Ram[0x3DDF6C], ptr);
            CHECK(g.Tick(false) == Event::None);
        }
        CHECK(g.File.Writes == 0);
    }
}

int main()
{
    TestRemembers();
    TestWaitsForSetup();
    TestUnsavedIsForgotten();
    TestBackups();
    TestOtherSaves();
    TestBadRecords();
    TestLongRecord();
    TestFileErrors();
    TestLeavesOtherGamesAlone();
    TestSaveInProgress();
    TestSavestates();
    TestMovedSave();
    TestSaveAddress();
    printf("%d checks, %d failed\n", Checks, Failures);
    return Failures != 0;
}
