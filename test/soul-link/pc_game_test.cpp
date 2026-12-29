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

// Tests SoulLinkPCGame: reading the party and PC, knowing when it is safe to
// change them, and moving one Pokemon.
//
//   g++ -std=c++17 -fsanitize=address,undefined -I src/frontend/qt_sdl -o /tmp/pc_game_test
//       test/soul-link/pc_game_test.cpp src/frontend/qt_sdl/SoulLinkPCGame.cpp
//   /tmp/pc_game_test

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

struct Mover
{
    explicit Mover(FakeGame& g) : G(g) {}

    FakeGame& G;
    int Backups = 0;
    bool BackupWorks = true;
    int Box = -1;
    std::string Detail;
    std::vector<uint8_t> AtBackup;

    MoveResult Move(uint32_t pid, uint32_t otid = 0xCAFE0001)
    {
        Box = -1;
        return MoveToPC(Mem(G), pid, otid, [&] { Backups++; AtBackup = G.Ram; return BackupWorks; }, Box, Detail);
    }
};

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
    m.Set32(0x02000010, 0x89ABCDEF);
    CHECK(m.Get32(0x02000010) == 0x89ABCDEF && m.Get16(0x02000012) == 0x89AB && m.Get8(0x02000011) == 0xCD);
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
    g.Put(0x0229D3C0, 0);
    CHECK(!IsRunning(Mem(g), false));

    std::fill(g.Ram.begin(), g.Ram.end(), 0);
    CHECK(!IsRunning(Mem(g), false));
}

static void FreeOnlyWhenNothingIsGoingOn()
{
    FakeGame g;
    CHECK(GetActivity(Mem(g)) == Activity::Free);

    g.Put(0x021CFF94, 0); CHECK(GetActivity(Mem(g)) == Activity::NoSave); g.Boot();
    g.Put(0x021CFF94, 0x02FFFFF0); CHECK(GetActivity(Mem(g)) == Activity::NoSave); g.Boot();
    g.Put(0x021CFFF4, 0); CHECK(GetActivity(Mem(g)) == Activity::NoSave); g.Boot();
    g.Put(FakeGame::Field + 0x0C, 0x02100000); CHECK(GetActivity(Mem(g)) == Activity::NoSave); g.Boot();
    // The save's table of contents has to be what we expect
    g.Put(FakeGame::Save + 0x20024 + 0x20, 3); CHECK(GetActivity(Mem(g)) == Activity::NoSave); g.Boot();
    g.Put(FakeGame::Save + 0x20024 + 0x24, 0x594); CHECK(GetActivity(Mem(g)) == Activity::NoSave); g.Boot();
    g.Put(FakeGame::Save + 0x20024 + 0x250 + 8, 0x1F000); CHECK(GetActivity(Mem(g)) == Activity::NoSave); g.Boot();

    g.Put(FakeGame::Field + 0x10, 0x02293000); CHECK(GetActivity(Mem(g)) == Activity::Busy); g.Boot();  // a script or menu
    g.Put(0x02291004, 0x02293000); CHECK(GetActivity(Mem(g)) == Activity::Busy); g.Boot();              // a battle or the PC
    g.Put(0x02291000, 0); CHECK(GetActivity(Mem(g)) == Activity::Busy); g.Boot();
    g.Put(FakeGame::Field, 0); CHECK(GetActivity(Mem(g)) == Activity::Busy); g.Boot();
    g.Put(FakeGame::Field + 0x68, 0); CHECK(GetActivity(Mem(g)) == Activity::Busy); g.Boot();           // between maps
    g.Put(FakeGame::Field + 0x70, 1); CHECK(GetActivity(Mem(g)) == Activity::Busy); g.Boot();           // Union Room etc.
    g.Put(0x023DDF64, 1, 1); CHECK(GetActivity(Mem(g)) == Activity::Busy); g.Boot();
    // Amity Square, where one of the party walks along, known by its slot
    g.Put(0x02294000, 253); CHECK(GetActivity(Mem(g)) == Activity::Busy); g.Boot();
    g.Put(FakeGame::Field + 0x1C, 0); CHECK(GetActivity(Mem(g)) == Activity::Busy); g.Boot();

    for (uint32_t a : {0x0229E99Cu, 0x0229E9ABu, 0x0229E9E1u, 0x0229E9E2u, 0x0229E915u, 0x0229E916u, 0x0229E101u, 0x0229E1F6u})
    {
        g.Put(a, 1, 1); CHECK(GetActivity(Mem(g)) == Activity::LinkBusy); g.Boot();
    }
    for (uint32_t a : {0x0229E2BCu, 0x0229E30Cu, 0x0229E1B0u, 0x0229E2DCu, 0x0229E2E0u, 0x0229E328u, 0x0229E294u})
    {
        g.Put(a, 0x100); CHECK(GetActivity(Mem(g)) == Activity::LinkBusy); g.Boot();
    }

    CHECK(IsBetweenLoops(Mem(g)));
    g.Put(0x0229E3D8, 0x42);
    CHECK(!IsBetweenLoops(Mem(g)));
    CHECK(FrameCount(Mem(g)) == 1000);
}

static void ReadsWhereEverythingIs()
{
    FakeGame g;
    g.SetSaveCount(41);
    // Every order the four data blocks can be stored in
    for (uint32_t i = 0; i < 32; i++)
    {
        FakeMon m = Mon((i << 13) | 0x55, 20 + i, "BIDOOF");
        m.OTID = i;
        g.PutInBox(i / 30 + 2, i % 30, m);
    }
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
    CHECK(c.Trainer == 0x11112222 && c.SaveCount == 41);
    CHECK(c.Areas[16].Where == Place::Party && c.Areas[16].PID == 1 && c.Areas[16].OTID == 0xCAFE0001 && c.Areas[16].Name == "STARLY");
    CHECK(c.Areas[17].Where == Place::Party && c.Areas[17].Name == "Mr Mime");
    CHECK(c.Areas[18].Where == Place::None);
    CHECK(c.Areas[19].Where == Place::Dead);
    for (uint32_t i = 0; i < 32; i++)
        CHECK(c.Areas[20 + i].Where == Place::Box && c.Areas[20 + i].OTID == i && c.Areas[20 + i].Name == "BIDOOF");
    int others = 0;
    for (int i = 0; i <= kMaxArea; i++) others += c.Areas[i].Where != Place::None;
    CHECK(others == 3 + 32);

    // One in the party and one in the PC from the same area
    g.PutInBox(0, 0, Mon(9, 16, "OTHER"));
    CHECK(Read(Mem(g), c, problem));
    CHECK(c.Areas[16].Where == Place::Several);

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
    fresh(); g.Put(g.BoxesAddr(), 18); CHECK(damaged());
    fresh(); { FakeMon m = Mon(5, 5, "X"); m.Species = 600; g.PutInBox(0, 0, m); CHECK(damaged()); }
    fresh(); { FakeMon m = Mon(5, 5, "X"); m.Level = 0; g.AddToParty(m); CHECK(damaged()); }
    fresh(); { FakeMon m = Mon(5, 5, "X"); m.HP = 50; g.AddToParty(m); CHECK(damaged()); }
}

static void MovesOneToThePC()
{
    FakeGame g;
    FakeMon a = Mon(1, 16, "STARLY"), b = Mon(2, 17, "SHINX"), c = Mon(3, 18, "BUDEW");
    g.AddToParty(a); g.AddToParty(b); g.AddToParty(c);
    g.Put(g.BoxesAddr(), 2);                    // the PC was last used at box 3
    g.PutInBox(2, 0, Mon(4, 20, "ONE"));
    g.PutInBox(2, 2, Mon(5, 21, "TWO"));
    std::vector<uint8_t> before = g.Ram;

    Mover m(g);
    CHECK(m.Move(2) == MoveResult::Moved);
    CHECK(m.Box == 2 && m.Backups == 1);
    CHECK(m.AtBackup == before);                // nothing is written before the backup

    // Exactly what should have changed, with full PP as from the game's own PC
    std::vector<uint8_t> after = g.Ram;
    g.Ram = before;
    b.PP[0] = 35; b.PP[1] = 48;                 // Tackle; Growl with one PP Up
    g.PutInBox(2, 1, b);
    g.PutBytes(g.PartySlot(1), FakeGame::EncodeParty(c));
    g.PutBytes(g.PartySlot(2), FakeGame::Empty(FakeGame::PartyMonSize));
    g.Put(g.PartyAddr() + 4, 2);
    g.Put(FakeGame::Save + 0x0C, 1);            // the next save has to include the PC
    g.Put(0x0229E2B8, 1);                       // tell the other player's game about the party
    CHECK(g.Ram == after);

    Contents contents;
    std::string problem;
    CHECK(Read(Mem(g), contents, problem));
    CHECK(contents.Areas[17].Where == Place::Box && contents.Areas[16].Where == Place::Party && contents.Areas[18].Where == Place::Party);

    // Asking again doesn't do it twice
    before = g.Ram;
    CHECK(m.Move(2) == MoveResult::NotFound);
    CHECK(m.Backups == 1 && g.Ram == before);
}

static void RestoresPPAsProjectPMHasIt()
{
    // Tackle, Cut, Horn Drill (Project PM has changed the last two), and one
    // that only it has. The last may not exist at all.
    struct { uint16_t Move; int PP; } moves[] = {{33, 35}, {15, 25}, {32, 10}, {468, 20}, {471, 25}, {472, 1}, {467, 5}, {1, 35}};
    FakeGame g;
    g.AddToParty(Mon(9, 16, "STARLY"));
    g.Put(0x0229E2B8, 0);
    FakeMon helper = Mon(8, 17, "HELPER");
    helper.Moves[2] = 15;                       // so that Cut may go
    g.AddToParty(helper);
    for (int n = 0; n < 2; n++)
    {
        FakeMon m = Mon(1 + n, 20 + n, "X");
        for (int i = 0; i < 4; i++) { m.Moves[i] = moves[n*4 + i].Move; m.PP[i] = 1; m.PPUps[i] = 0; }
        g.AddToParty(m);
        CHECK(Mover(g).Move(1 + n) == MoveResult::Moved);
        for (int i = 0; i < 4; i++) m.PP[i] = moves[n*4 + i].PP;
        std::vector<uint8_t> want = FakeGame::EncodeBox(m);
        CHECK(memcmp(g.At(g.BoxSlot(0, n)), want.data(), want.size()) == 0);
    }
}

static void FindsRoomInOtherBoxes()
{
    FakeGame g;
    g.AddToParty(Mon(1, 16, "STARLY")); g.AddToParty(Mon(2, 17, "SHINX")); g.AddToParty(Mon(3, 18, "BUDEW"));
    auto fill = [&](int box) { for (int i = 0; i < 30; i++) g.PutInBox(box, i, Mon(1000 + box * 30 + i, 60, "X")); };

    // From the current box up, then from the first
    g.Put(g.BoxesAddr(), 13);
    fill(13); fill(0);
    Mover m(g);
    CHECK(m.Move(1) == MoveResult::Moved && m.Box == 1 && g.FindInBoxes(1) == 30);

    // Never into the graveyard, even if that is where the player last looked
    g.Put(g.BoxesAddr(), 15);
    CHECK(m.Move(2) == MoveResult::Moved && m.Box == 1 && g.FindInBoxes(2) == 31);

    g.AddToParty(Mon(4, 19, "ABRA"));
    for (int i = 0; i < 14; i++) fill(i);
    std::vector<uint8_t> before = g.Ram;
    CHECK(m.Move(3) == MoveResult::BoxesFull && g.Ram == before && m.Backups == 2);
}

static void KeepsWhatThePlayerNeeds()
{
    FakeGame g;
    Mover m(g);
    FakeMon a = Mon(1, 16, "STARLY");
    FakeMon egg = Mon(2, 17, "EGG"), fainted = Mon(3, 18, "SHINX");
    egg.Egg = true;
    fainted.HP = 0;

    auto refused = [&](uint32_t pid, MoveResult why) {
        std::vector<uint8_t> before = g.Ram;
        int backups = m.Backups;
        MoveResult r = m.Move(pid);
        return r == why && g.Ram == before && m.Backups == backups;
    };

    // With one other that can fight, the game allows it
    g.AddToParty(a);
    CHECK(refused(1, MoveResult::LastMon));
    g.AddToParty(egg); g.AddToParty(fainted);
    CHECK(refused(1, MoveResult::LastMon));
    g.AddToParty(Mon(4, 19, "ABRA"));
    CHECK(m.Move(1) == MoveResult::Moved);

    // The PC doesn't take mail or ball capsules
    for (uint16_t item : {137, 148})
    {
        g.Boot();
        FakeMon mail = a; mail.Item = item;
        g.AddToParty(mail); g.AddToParty(Mon(4, 19, "ABRA"));
        CHECK(refused(1, MoveResult::HoldsMail));
    }
    for (uint16_t item : {136, 149})
    {
        g.Boot();
        FakeMon other = a; other.Item = item;
        g.AddToParty(other); g.AddToParty(Mon(4, 19, "ABRA"));
        CHECK(m.Move(1) == MoveResult::Moved);
    }
    g.Boot();
    FakeMon capsule = a; capsule.Capsule = 2;
    g.AddToParty(capsule); g.AddToParty(Mon(4, 19, "ABRA"));
    CHECK(refused(1, MoveResult::HasBallCapsule));

    // Sky Forme Shaymin would change back
    g.Boot();
    FakeMon shaymin = a; shaymin.Species = 492; shaymin.Form = 1;
    g.AddToParty(shaymin); g.AddToParty(Mon(4, 19, "ABRA"));
    CHECK(refused(1, MoveResult::WrongForm));

    // Without this one, the player might not get off an island or out of a cave
    struct { uint16_t Move; const char* Name; } moves[] = {{15, "Cut"}, {57, "Surf"}, {70, "Strength"}, {249, "Rock Smash"}, {127, "Waterfall"}, {431, "Rock Climb"}};
    for (auto& hm : moves)
    {
        g.Boot();
        FakeMon s = a; s.Moves[3] = hm.Move;
        g.AddToParty(s); g.AddToParty(Mon(4, 19, "ABRA"));
        CHECK(refused(1, MoveResult::OnlyOneWithMove) && m.Detail == hm.Name);

        FakeMon t = Mon(5, 20, "TWO"); t.Moves[0] = hm.Move; t.HP = 0;
        g.AddToParty(t);
        CHECK(refused(1, MoveResult::OnlyOneWithMove));
        t.PID = 6; t.HP = 10;
        g.AddToParty(t);
        CHECK(m.Move(1) == MoveResult::Moved);
    }

    g.Boot();
    g.AddToParty(a);
    g.AddToParty(egg);
    g.AddToParty(Mon(4, 19, "ABRA"));
    CHECK(refused(2, MoveResult::NotFound));        // eggs aren't linked
}

static void WritesNothingIfAnythingIsWrong()
{
    FakeGame g;
    Mover m(g);
    g.AddToParty(Mon(1, 16, "STARLY")); g.AddToParty(Mon(2, 17, "SHINX"));

    std::vector<uint8_t> before = g.Ram;
    m.BackupWorks = false;
    CHECK(m.Move(1) == MoveResult::BackupFailed && g.Ram == before);
    m.BackupWorks = true;

    CHECK(m.Move(1, 0x999) == MoveResult::NotFound && g.Ram == before);     // someone else's

    m.Backups = 0;
    g.At(g.BoxSlot(9, 9) + 20)[0] ^= 1;
    before = g.Ram;
    CHECK(m.Move(1) == MoveResult::BadData && !m.Detail.empty() && g.Ram == before && m.Backups == 0);

    g.Boot();
    g.AddToParty(Mon(1, 16, "STARLY")); g.AddToParty(Mon(2, 17, "SHINX")); g.AddToParty(Mon(1, 16, "STARLY"));
    before = g.Ram;
    CHECK(m.Move(1) == MoveResult::BadData && g.Ram == before && m.Backups == 0);   // which one?

    // Not at a moment when the game may be using the party
    g.Boot();
    g.AddToParty(Mon(1, 16, "STARLY")); g.AddToParty(Mon(2, 17, "SHINX"));
    g.SetBusy(true);
    before = g.Ram;
    CHECK(m.Move(1) == MoveResult::BadData && g.Ram == before && m.Backups == 0);
    g.SetBusy(false);
    g.Put(0x0229E3D8, 0x3E);
    before = g.Ram;
    CHECK(m.Move(1) == MoveResult::BadData && g.Ram == before && m.Backups == 0);
}

int main()
{
    MemoryStaysInBounds();
    KnowsTheSoulLinkGame();
    FreeOnlyWhenNothingIsGoingOn();
    ReadsWhereEverythingIs();
    ReadsANewGame();
    WontReadDamagedData();
    MovesOneToThePC();
    RestoresPPAsProjectPMHasIt();
    FindsRoomInOtherBoxes();
    KeepsWhatThePlayerNeeds();
    WritesNothingIfAnythingIsWrong();
    printf("%d checks, %d failed\n", Checks, Failures);
    return Failures != 0;
}
