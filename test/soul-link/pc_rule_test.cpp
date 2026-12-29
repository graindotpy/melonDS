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

// Tests SoulLinkPC, the rule that keeps linked Pokemon together in the PC,
// with two stand-in games linked to each other.
//
//   g++ -std=c++17 -fsanitize=address,undefined -I src/frontend/qt_sdl -o /tmp/pc_rule_test
//       test/soul-link/pc_rule_test.cpp src/frontend/qt_sdl/SoulLinkPC.cpp src/frontend/qt_sdl/SoulLinkPCGame.cpp
//   /tmp/pc_rule_test
//
// With two numbers, it only plays at random with the seeds from the first up to
// the second. Any pair of numbers should pass.

#include <cstdlib>
#include <deque>
#include <random>

#include "SoulLinkPC.h"
#include "pc_fakegame.h"

using SoulLinkPCGame::Place;
using Base = SoulLinkPC::Base;
using Action = SoulLinkPC::Action;
using Agreement = SoulLinkPC::Agreement;

struct World;

struct Player : SoulLinkPC::Host
{
    World& W;
    int Role;
    FakeGame Game;
    SoulLinkPC Rule;
    bool AutoMove = true;
    bool Paused = false;            // the emulator isn't running
    bool BackupWorks = true;

    int Backups = 0;
    std::vector<std::string> Messages, Logs;
    std::string File;
    bool ReadWorks = true, WriteWorks = true;
    int Reads = 0, Writes = 0;
    int TitleFrames = 30;           // until it's in the field

    // What a savestate holds too
    struct State
    {
        std::vector<uint8_t> Ram;
        std::vector<uint8_t> Cartridge;     // the memory as of the last save
        uint32_t SaveCount = 0;
    };
    std::vector<uint8_t> Cartridge;
    uint32_t SaveCount = 0;
    std::vector<uint8_t> LastSent;

    Player(World& w, int role) : W(w), Role(role)
    {
        Game.Put(FakeGame::Save + 0x14 + FakeGame::PlayerAt + 0x14, 0x1000 + role);
        SaveGame();
    }

    uint64_t NowMs() override;
    void Send(const uint8_t* data, uint32_t len) override;
    bool BackupSave() override { Backups++; return BackupWorks; }
    ReadResult ReadRecord(std::string& text) override
    {
        Reads++;
        if (!ReadWorks) return ReadResult::Failed;
        text = File;
        return File.empty() ? ReadResult::Missing : ReadResult::Ok;
    }
    bool WriteRecord(const std::string& text) override
    {
        Writes++;
        if (WriteWorks) File = text;
        return WriteWorks;
    }
    void Message(const std::string& text) override { Messages.push_back(text); }
    void Log(const std::string& text) override { Logs.push_back(text); }

    void SaveGame() { Game.SetSaveCount(++SaveCount); Cartridge = Game.Ram; }
    void Reset()
    {
        Game.Ram = Cartridge;
        SaveCount = Game.Get(FakeGame::Save + 0x20018);
        Game.Put(FakeGame::VBlanks, 5);
        Game.Put(FakeGame::LoopNote, 2);
        Game.SetBusy(false);
        TitleFrames = 30;
    }
    // Closes melonDS and starts it again
    void Restart() { Rule = SoulLinkPC(); Reset(); }
    State MakeState() { return {Game.Ram, Cartridge, SaveCount}; }
    void LoadState(const State& s)
    {
        Game.Ram = s.Ram;
        Cartridge = s.Cartridge;
        SaveCount = s.SaveCount;
        TitleFrames = 0;
    }
    // Uses the PC by hand
    void Deposit(const FakeMon& m)
    {
        int slot = Game.FindInParty(m.PID);
        if (slot < 0) return;
        Game.RemoveFromParty(slot);
        for (int i = 0; i < 14 * 30; i++)
            if (Game.Get(Game.BoxSlot(i / 30, i % 30)) == 0) { Game.PutInBox(i / 30, i % 30, m); return; }
    }
    void Withdraw(const FakeMon& m)
    {
        int at = Game.FindInBoxes(m.PID);
        if (at < 0) return;
        Game.ClearBox(at / 30, at % 30);
        Game.AddToParty(m);
    }
    // Leaves one at the Day Care, or takes it to be traded
    void GiveAway(const FakeMon& m) { Game.RemoveFromParty(Game.FindInParty(m.PID)); }
    bool InParty(const FakeMon& m) { return Game.FindInParty(m.PID) >= 0; }
    bool InBox(const FakeMon& m) { return Game.FindInBoxes(m.PID) >= 0; }
    // Where it says the two last agreed a pair was
    Base Agreed(int area)
    {
        SoulLinkPC::Packet p;
        CHECK(SoulLinkPC::Packet::FromBytes(LastSent.data(), (uint32_t)LastSent.size(), p));
        return p.Areas[area].Agreed.Where;
    }
    static int Count(const std::vector<std::string>& in, const std::string& part)
    {
        int n = 0;
        for (const auto& m : in) n += m.find(part) != std::string::npos;
        return n;
    }
    int Told(const std::string& part) { return Count(Messages, part); }
    int Logged(const std::string& part) { return Count(Logs, part); }
};

struct World
{
    uint64_t Now = 100000;
    bool Linked = true;
    int Lag = 0;                    // how long something is on its way, in ms
    struct Sent
    {
        int To, From;
        std::vector<uint8_t> Data;
        uint64_t Arrives;
    };
    std::deque<Sent> Wire;
    Player A{*this, 1}, B{*this, 2};
    // A pair each from areas 16 and 17, and one of B's that has no partner
    FakeMon A1, A2, B1, B2, B3;

    World()
    {
        A1.PID = 0xA1; A1.Name = "STARLY";
        A2.PID = 0xA2; A2.Name = "SHINX"; A2.Met = 17;
        B1.PID = 0xB1; B1.Name = "BIDOOF";
        B2.PID = 0xB2; B2.Name = "KRICKETOT"; B2.Met = 17;
        B3.PID = 0xB3; B3.Name = "ZUBAT"; B3.Met = 46;
        A.Game.AddToParty(A1); A.Game.AddToParty(A2);
        B.Game.AddToParty(B1); B.Game.AddToParty(B2); B.Game.AddToParty(B3);
        A.SaveGame(); B.SaveGame();
    }

    void Frame()
    {
        Now += 17;
        while (!Wire.empty() && Wire.front().Arrives <= Now)
        {
            Sent sent = std::move(Wire.front());
            Wire.pop_front();
            Player& p = sent.To == 1 ? A : B;
            if (!p.Paused) p.Rule.Receive(sent.From, sent.Data.data(), (uint32_t)sent.Data.size(), p);
        }
        for (Player* p : {&A, &B})
        {
            if (p->Paused) continue;
            if (p->TitleFrames > 0) p->Game.Put(0x021CFFF4, --p->TitleFrames ? 0 : FakeGame::Field);
            p->Game.NewFrame();
            p->Rule.Frame(p->Game.Ram.data(), FakeGame::Mask, Linked, p->AutoMove, *p);
        }
    }
    void Seconds(double s) { for (int i = 0; i < s * 60; i++) Frame(); }
    void Unlink() { Linked = false; Wire.clear(); }
};

uint64_t Player::NowMs() { return W.Now; }
void Player::Send(const uint8_t* data, uint32_t len)
{
    LastSent.assign(data, data + len);
    if (W.Linked) W.Wire.push_back({3 - Role, Role, {data, data + len}, W.Now + W.Lag});
}

// ---- The decision by itself

static Agreement Ag(Base b, int age, bool back = false) { Agreement a; a.Where = b; a.Age = age; a.TookBack = back; return a; }

static void DecidesTheSameOnBothSides()
{
    const Place P = Place::Party, X = Place::Box;
    struct { Agreement InParty, InBox; Action PartySide; } cases[] = {
        // Both remember the same
        {Ag(Base::Out, 4), Ag(Base::Out, 4), Action::BoxOurs},
        {Ag(Base::Boxed, 4), Ag(Base::Boxed, 4), Action::WaitForFriend},
        {Ag(Base::Out, 3), Ag(Base::Out, 4), Action::BoxOurs},
        // One went back to an older save, or missed the last agreement. The
        // other one knows better.
        {Ag(Base::Out, 3), Ag(Base::Boxed, 4), Action::BoxOurs},
        {Ag(Base::Out, 5), Ag(Base::Boxed, 4), Action::WaitForFriend},
        {Ag(Base::Boxed, 3), Ag(Base::Out, 4), Action::BoxOurs},
        {Ag(Base::Boxed, 5), Ag(Base::Out, 4), Action::WaitForFriend},
        // No telling
        {Ag(Base::Out, 4), Ag(Base::Boxed, 4), Action::Ask},
        {Ag(Base::Boxed, 4), Ag(Base::Out, 4), Action::Ask},
        {Ag(Base::Unknown, 0), Ag(Base::Boxed, 4), Action::Ask},
        {Ag(Base::Boxed, 4), Ag(Base::Unknown, 0), Action::Ask},
        {Ag(Base::Unknown, 0), Ag(Base::Unknown, 0), Action::Ask},
    };
    for (auto& c : cases)
    {
        Action other = c.PartySide == Action::BoxOurs ? Action::WaitForFriend
                     : c.PartySide == Action::WaitForFriend ? Action::TakeOursOut : Action::Ask;
        CHECK(SoulLinkPC::Decide(P, c.InParty, X, c.InBox) == c.PartySide);
        CHECK(SoulLinkPC::Decide(X, c.InBox, P, c.InParty) == other);
    }

    // Nothing to do unless exactly one of the two is in the PC
    const Place all[] = {Place::None, Place::Party, Place::Box, Place::Dead, Place::Several};
    for (Place o : all) for (Place t : all)
        if (!((o == P && t == X) || (o == X && t == P)))
            CHECK(SoulLinkPC::Decide(o, Ag(Base::Out, 1), t, Ag(Base::Boxed, 2)) == Action::Nothing);
}

static void AgreesOnce()
{
    const Place P = Place::Party, X = Place::Box, N = Place::None;
    auto both = [](Place a, Agreement ab, Place b, Agreement bb) {
        // However the news travels, both end up with the same
        Agreement a1 = SoulLinkPC::Agree(a, ab, b, bb), b1 = SoulLinkPC::Agree(b, bb, a, a1);
        Agreement b2 = SoulLinkPC::Agree(b, bb, a, ab), a2 = SoulLinkPC::Agree(a, ab, b, b2);
        Agreement a3 = SoulLinkPC::Agree(a, a1, b, b2), b3 = SoulLinkPC::Agree(b, b2, a, a1);
        CHECK(SoulLinkPC::Agree(a, a1, b, b1) == b1);
        CHECK(a2 == b2);
        CHECK(a3 == b3);
        return b1;
    };
    CHECK(both(P, Ag(Base::Unknown, 0), P, Ag(Base::Unknown, 0)) == Ag(Base::Out, 1));
    CHECK(both(X, Ag(Base::Out, 4), X, Ag(Base::Out, 4)) == Ag(Base::Boxed, 5));
    CHECK(both(P, Ag(Base::Boxed, 4), P, Ag(Base::Boxed, 4)) == Ag(Base::Out, 5));
    CHECK(both(X, Ag(Base::Boxed, 4), X, Ag(Base::Out, 3)) == Ag(Base::Boxed, 4));
    CHECK(both(X, Ag(Base::Boxed, 4), X, Ag(Base::Boxed, 6)) == Ag(Base::Boxed, 6));
    // One that went back in time can't win from a newer agreement
    CHECK(both(X, Ag(Base::Boxed, 4), X, Ag(Base::Out, 7)) == Ag(Base::Boxed, 8));
    CHECK(both(X, Ag(Base::Boxed, 4), X, Ag(Base::Out, 4)) == Ag(Base::Boxed, 5));

    // They don't agree, so what was agreed before stays
    CHECK(SoulLinkPC::Agree(P, Ag(Base::Boxed, 4), X, Ag(Base::Out, 5)) == Ag(Base::Boxed, 4));
    CHECK(SoulLinkPC::Agree(X, Ag(Base::Out, 4), P, Ag(Base::Out, 5)) == Ag(Base::Out, 4));
    // It isn't a pair yet
    CHECK(SoulLinkPC::Agree(P, Ag(Base::Unknown, 0), N, Ag(Base::Unknown, 0)) == Ag(Base::Out, 0));
    CHECK(SoulLinkPC::Agree(N, Ag(Base::Unknown, 0), X, Ag(Base::Unknown, 0)) == Ag(Base::Out, 0));
    CHECK(SoulLinkPC::Agree(N, Ag(Base::Boxed, 3), X, Ag(Base::Boxed, 3)) == Ag(Base::Boxed, 3));
    CHECK(SoulLinkPC::Agree(Place::Dead, Ag(Base::Boxed, 3), X, Ag(Base::Boxed, 3)) == Ag(Base::Boxed, 3));

    // Or it is, but one of us has lost the record
    CHECK(both(N, Ag(Base::Unknown, 0), X, Ag(Base::Boxed, 5)) == Ag(Base::Boxed, 5));
    CHECK(both(P, Ag(Base::Unknown, 0), N, Ag(Base::Out, 5)) == Ag(Base::Out, 5));

    // Ours was taken out, and the friend's side doesn't know yet
    CHECK(SoulLinkPC::Agree(P, Ag(Base::Out, 4, true), X, Ag(Base::Boxed, 5)) == Ag(Base::Boxed, 5, true));
    CHECK(SoulLinkPC::Agree(P, Ag(Base::Out, 4, true), X, Ag(Base::Out, 4)) == Ag(Base::Boxed, 5, true));
    CHECK(SoulLinkPC::Agree(P, Ag(Base::Boxed, 4, true), X, Ag(Base::Boxed, 4)) == Ag(Base::Boxed, 4, true));
    CHECK(SoulLinkPC::Agree(P, Ag(Base::Boxed, 4, true), X, Ag(Base::Out, 5)) == Ag(Base::Boxed, 6, true));
    CHECK(SoulLinkPC::Agree(P, Ag(Base::Boxed, 6, true), X, Ag(Base::Out, 5)) == Ag(Base::Boxed, 6, true));
    CHECK(SoulLinkPC::Agree(P, Ag(Base::Unknown, 0, true), X, Ag(Base::Unknown, 0)) == Ag(Base::Boxed, 1, true));
    CHECK(SoulLinkPC::Agree(P, Ag(Base::Out, 4, true), P, Ag(Base::Out, 4)) == Ag(Base::Out, 4, true));
    // The counter doesn't wrap
    CHECK(SoulLinkPC::Agree(P, Ag(Base::Boxed, 0xFFFF), P, Ag(Base::Boxed, 0xFFFF)).Age == 0xFFFF);
}

static void PacketsSurviveTheTrip()
{
    SoulLinkPC::Packet p, q;
    p.Session = 0x01020304; p.Seq = 5; p.SeenSession = 0xFFFFFFFF; p.SeenSeq = 7; p.Trainer = 0x89ABCDEF;
    p.Areas[1].Where = Place::Party; p.Areas[1].Agreed = Ag(Base::Boxed, 0x1234); p.Areas[1].Name = "ABCDEFGHIJ";
    p.Areas[143].Where = Place::Several; p.Areas[143].Agreed = Ag(Base::Out, 1); p.Areas[143].Name = "X";
    std::vector<uint8_t> bytes = p.ToBytes();
    CHECK(bytes.size() == SoulLinkPC::kPacketSize && bytes.size() <= 2096);     // what the link can carry
    CHECK(SoulLinkPC::Packet::FromBytes(bytes.data(), (uint32_t)bytes.size(), q));
    CHECK(q.Session == p.Session && q.Seq == 5 && q.SeenSession == p.SeenSession && q.SeenSeq == 7 && q.Trainer == p.Trainer);
    CHECK(q.Areas[1].Where == Place::Party && q.Areas[1].Agreed == p.Areas[1].Agreed && q.Areas[1].Name == "ABCDEFGHIJ");
    CHECK(q.Areas[2].Where == Place::None && q.Areas[2].Agreed == Agreement() && q.Areas[2].Name.empty());
    CHECK(q.Areas[143].Where == Place::Several && q.Areas[143].Name == "X");

    for (uint32_t len : {0u, 4u, 28u, SoulLinkPC::kPacketSize - 1})
        CHECK(!SoulLinkPC::Packet::FromBytes(bytes.data(), len, q));
    std::vector<uint8_t> bad = bytes; bad.push_back(0);
    CHECK(!SoulLinkPC::Packet::FromBytes(bad.data(), (uint32_t)bad.size(), q));
    // Whatever arrives, only places and letters that make sense come out
    std::mt19937 rng(1);
    int accepted = 0;
    for (int i = 0; i < 20000; i++)
    {
        bad = bytes;
        bad[rng() % bad.size()] = (uint8_t)rng();
        SoulLinkPC::Packet r;
        if (!SoulLinkPC::Packet::FromBytes(bad.data(), (uint32_t)bad.size(), r)) continue;
        accepted++;
        for (auto& a : r.Areas)
        {
            CHECK((int)a.Where <= (int)Place::Several && (int)a.Agreed.Where <= (int)Base::Boxed && a.Name.size() <= 10);
            for (char c : a.Name) CHECK(c >= ' ' && c <= '~');
        }
    }
    CHECK(accepted > 0);
}

static void RecordsSurviveTheTrip()
{
    SoulLinkPC::Record r, q;
    r.Trainer = 0x12345678; r.FriendTrainer = 0xABCDEF01;
    r.Saves[7] = SoulLinkPC::Record::Table(SoulLinkPC::kAreas);
    r.Saves[9] = r.Saves[7];
    r.Saves[9][1] = Ag(Base::Boxed, 12);
    r.Saves[9][2] = Ag(Base::Out, 65535);
    r.Saves[9][143] = Ag(Base::Out, 3, true);
    r.Saves[9][142] = Ag(Base::Unknown, 0, true);
    std::string text = r.ToText();
    CHECK(SoulLinkPC::Record::FromText(text, q));
    CHECK(q.Trainer == r.Trainer && q.FriendTrainer == r.FriendTrainer && q.Saves == r.Saves);

    std::string windows;
    for (char c : text) { if (c == '\n') windows += '\r'; windows += c; }
    CHECK(SoulLinkPC::Record::FromText(windows, q) && q.Saves == r.Saves);

    // Cut short anywhere, it's not used
    for (size_t n = 0; n < text.size() - 1; n++) CHECK(!SoulLinkPC::Record::FromText(text.substr(0, n), q));
    std::mt19937 rng(2);
    for (int i = 0; i < 20000; i++)
    {
        std::string bad = text;
        bad[rng() % bad.size()] = (char)rng();
        if (!SoulLinkPC::Record::FromText(bad, q)) continue;
        for (auto& s : q.Saves) CHECK(s.second.size() == (size_t)SoulLinkPC::kAreas);
    }
}

// ---- Two linked games

static void DepositTakesThePartnerAlong()
{
    World w;
    w.Seconds(5);
    CHECK(w.A.Messages.empty() && w.B.Messages.empty());
    CHECK(w.A.Backups == 0 && w.B.Backups == 0);

    w.A.Deposit(w.A1);
    w.Seconds(3);
    CHECK(w.B.InBox(w.B1) && !w.B.InParty(w.B1));
    CHECK(w.B.Game.PartyCount() == 2 && w.B.Backups == 1);
    CHECK(w.B.Told("STARLY went into your friend's PC, so BIDOOF was put in yours (box 1)") == 1);
    CHECK(w.B.Messages.size() == 1 && w.A.Messages.empty());
    CHECK(w.A.Backups == 0);

    // That's it; nothing else happens
    std::vector<uint8_t> before = w.B.Game.Still();
    w.Seconds(300);
    CHECK(w.B.Game.Still() == before);
    CHECK(w.B.Messages.size() == 1 && w.A.Messages.empty());
}

static void SeveralAtOnce()
{
    World w;
    FakeMon extra; extra.PID = 0xA9; extra.Met = 90; extra.Name = "ABRA";
    w.A.Game.AddToParty(extra);
    w.Seconds(3);
    w.A.Deposit(w.A1); w.A.Deposit(w.A2);
    w.Seconds(5);
    CHECK(w.B.InBox(w.B1) && w.B.InBox(w.B2) && w.B.InParty(w.B3) && w.B.Backups == 2);
}

static void WaitsUntilThePlayerIsFree()
{
    World w;
    w.Seconds(3);
    w.B.Game.SetBusy(true);
    std::vector<uint8_t> before = w.B.Game.Still();
    auto untouched = [&] { return w.B.Game.Still() == before; };
    w.A.Deposit(w.A1);
    w.Seconds(600);
    CHECK(untouched() && w.B.Backups == 0);

    // Not in the instant between two events either
    for (int i = 0; i < 20; i++)
    {
        w.B.Game.SetBusy(false); w.Seconds(0.5);
        w.B.Game.SetBusy(true); w.Seconds(0.1);
    }
    CHECK(untouched() && w.B.Backups == 0);

    // Nor halfway through the game's own work
    w.B.Game.SetBusy(false);
    w.B.Game.Put(0x0229E3D8, 0x3E);
    before = w.B.Game.Still();
    w.Seconds(5);
    CHECK(untouched());
    w.B.Game.Put(0x0229E3D8, 0x44);
    w.Seconds(1);
    CHECK(w.B.InBox(w.B1));
}

static void TakingOutGivesAReminder()
{
    World w;
    w.Seconds(3);
    w.A.Deposit(w.A1);
    w.Seconds(3);
    w.B.Messages.clear();

    w.A.Withdraw(w.A1);
    w.Seconds(10);
    CHECK(w.B.Told("your friend took STARLY out of the PC. Take BIDOOF out too") == 1);
    CHECK(w.A.Told("your friend has to take BIDOOF out too") == 1);
    CHECK(w.A.InParty(w.A1) && w.B.InBox(w.B1) && w.A.Backups == 0 && w.B.Backups == 1);
    w.Seconds(600);
    CHECK(w.B.Told("Take BIDOOF out too") >= 3 && w.B.Told("Take BIDOOF out too") <= 7);
    CHECK(w.A.Messages.size() == 1);

    w.B.Withdraw(w.B1);
    w.Seconds(3);
    w.A.Messages.clear(); w.B.Messages.clear();
    w.Seconds(600);
    CHECK(w.A.Messages.empty() && w.B.Messages.empty());
    CHECK(w.A.InParty(w.A1) && w.B.InParty(w.B1));

    // And in again, from the other side
    w.B.Deposit(w.B1);
    w.Seconds(3);
    CHECK(w.A.InBox(w.A1) && w.A.Backups == 1);
}

static void InAndOutBeforeTheFriendAnswers()
{
    World w;
    w.Seconds(3);
    // The friend never sees it, or sees it and comes out of battle too late
    w.B.Game.SetBusy(true);
    w.A.Deposit(w.A1);
    w.Seconds(5);
    w.A.Withdraw(w.A1);
    w.Seconds(5);
    w.B.Game.SetBusy(false);
    w.Seconds(10);
    CHECK(w.A.InParty(w.A1) && w.B.InParty(w.B1) && w.A.Backups == 0 && w.B.Backups == 0);
    CHECK(w.A.Messages.empty() && w.B.Messages.empty());

    // The friend's follows just as it is taken out again: it doesn't go back
    // in, the friend is asked to take theirs out
    for (int gap = 1; gap < 200; gap += 3)
    {
        World x;
        x.Seconds(3);
        x.A.Deposit(x.A1);
        for (int i = 0; i < gap; i++) x.Frame();
        x.A.Withdraw(x.A1);
        x.Seconds(10);
        CHECK(x.A.InParty(x.A1) && x.A.Backups == 0);
        CHECK(x.B.InParty(x.B1) || x.B.Told("Take BIDOOF out too") == 1);
    }
}

static void NothingIsLostWhenTheLinkDrops()
{
    // Cut the link at every moment around a deposit
    for (int gap = 0; gap < 200; gap += 3)
    {
        World w;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        for (int i = 0; i < gap; i++) w.Frame();
        w.Unlink();
        w.Seconds(60);
        w.Linked = true;
        w.Seconds(5);
        CHECK(w.A.InBox(w.A1) && w.B.InBox(w.B1));
        CHECK(w.B.Backups == 1 && w.A.Backups == 0);
        CHECK(w.B.Messages.size() == 1 && w.A.Messages.empty());
    }
    // And take it out while it's down
    for (int gap = 0; gap < 200; gap += 3)
    {
        World w;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        for (int i = 0; i < gap; i++) w.Frame();
        w.Unlink();
        w.Seconds(3);
        w.A.Withdraw(w.A1);
        w.Seconds(60);
        w.Linked = true;
        w.Seconds(10);
        CHECK(w.A.InParty(w.A1) && w.A.Backups == 0);
        CHECK(w.B.InParty(w.B1) ? w.B.Backups == 0 : w.B.Told("Take BIDOOF out too") == 1);
    }
    // The one who followed takes it out while the link is down
    for (int gap = 0; gap < 200; gap += 3)
    {
        World w;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        for (int i = 0; i < 600 && !w.B.InBox(w.B1); i++) w.Frame();
        for (int i = 0; i < gap; i++) w.Frame();
        w.Unlink();
        w.Seconds(3);
        w.B.Withdraw(w.B1);
        w.Seconds(3);
        w.Linked = true;
        w.Seconds(10);
        CHECK(w.B.InParty(w.B1) && w.B.Backups == 1);
        CHECK(w.A.Told("Take STARLY out too") == 1);
    }
}

static void OldNewsIsNotActedOn()
{
    World w;
    w.Seconds(3);
    w.B.Game.SetBusy(true);
    w.A.Deposit(w.A1);
    w.Seconds(3);
    w.Unlink();
    w.Seconds(10);
    w.B.Game.SetBusy(false);
    w.Seconds(60);
    CHECK(w.B.InParty(w.B1) && w.B.Backups == 0);
    w.Linked = true;
    w.Seconds(3);
    CHECK(w.B.InBox(w.B1));
}

static void GoingBackToTheLastSave()
{
    // The one who followed didn't save: it's moved again
    {
        World w;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.A.SaveGame();
        CHECK(w.B.InBox(w.B1));
        w.B.Reset();
        CHECK(w.B.InParty(w.B1));
        w.Seconds(10);
        CHECK(w.B.InBox(w.B1) && w.A.InBox(w.A1) && w.A.Messages.empty());
    }
    // The one who put it in didn't save: the friend's is still in the PC
    {
        World w;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.A.Reset();
        w.Seconds(10);
        CHECK(w.B.InBox(w.B1) && w.A.InBox(w.A1) && w.A.Backups == 1);
    }
    // Both went back
    {
        World w;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.A.Reset(); w.B.Reset();
        w.Seconds(10);
        CHECK(w.A.InParty(w.A1) && w.B.InParty(w.B1) && w.A.Messages.empty() && w.B.Messages.size() == 1);
    }
    // Taken out and saved, then a restart before the friend did the same
    {
        World w;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.A.Withdraw(w.A1);
        w.Seconds(3);
        w.A.SaveGame(); w.B.SaveGame();
        w.Seconds(3);
        w.A.Reset(); w.B.Reset();
        w.B.Messages.clear();
        w.Seconds(10);
        CHECK(w.A.InParty(w.A1) && w.A.Backups == 0 && w.B.Told("Take BIDOOF out too") == 1);
    }
    // Taken out by both, but the friend didn't save
    {
        World w;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.A.SaveGame(); w.B.SaveGame();
        w.Seconds(3);
        w.A.Withdraw(w.A1); w.B.Withdraw(w.B1);
        w.Seconds(3);
        w.A.SaveGame();
        w.B.Reset();
        w.B.Messages.clear();
        w.Seconds(10);
        CHECK(w.A.InParty(w.A1) && w.A.Backups == 0 && w.B.Told("Take BIDOOF out too") == 1);
    }
    // A restart while the friend is away, who then puts one in the PC
    {
        World w;
        w.Seconds(3);
        w.A.SaveGame(); w.B.SaveGame();
        w.Seconds(3);
        w.Unlink();
        w.B.Reset();
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.A.SaveGame();
        w.Seconds(3);
        w.A.Reset();
        w.Seconds(3);
        w.Linked = true;
        w.Seconds(5);
        CHECK(w.B.InBox(w.B1));
    }
}

static void TheFirstTimeItAsks()
{
    // They already don't match, and there's no telling why
    World w;
    w.A.Deposit(w.A1);
    w.A.SaveGame();
    w.Seconds(10);
    CHECK(w.B.InParty(w.B1) && w.B.Backups == 0);
    CHECK(w.B.Told("STARLY is in your friend's PC but BIDOOF isn't in yours") == 1);
    CHECK(w.A.Told("STARLY is in your PC but BIDOOF isn't in your friend's") == 1);

    // Either way of fixing it is fine
    w.B.Deposit(w.B1);
    w.Seconds(3);
    w.A.Messages.clear(); w.B.Messages.clear();
    w.Seconds(300);
    CHECK(w.A.Messages.empty() && w.B.Messages.empty());
    w.A.Withdraw(w.A1);
    w.Seconds(10);
    CHECK(w.B.Told("Take BIDOOF out too") == 1);
}

static void AnotherFriendStartsOver()
{
    World w;
    w.Seconds(3);
    w.A.Deposit(w.A1);
    w.Seconds(3);
    w.A.Withdraw(w.A1);
    w.Seconds(1);
    w.A.SaveGame(); w.B.SaveGame();
    w.Seconds(1);
    // Same areas, but a different game: what was agreed means nothing
    w.A.Game.Put(FakeGame::Save + 0x14 + FakeGame::PlayerAt + 0x14, 0x7777);
    w.B.Messages.clear();
    w.Seconds(10);
    CHECK(w.B.Told("Take BIDOOF out too") == 0 && w.B.Told("STARLY isn't in your friend's") == 1);
}

static void KeepsThePartyUsable()
{
    World w;
    w.B.Game.RemoveFromParty(w.B.Game.FindInParty(w.B3.PID));
    w.Seconds(3);
    w.A.Game.AddToParty(w.B3);
    w.A.Deposit(w.A1);
    w.Seconds(3);
    CHECK(w.B.InBox(w.B1));
    w.A.Deposit(w.A2);
    w.Seconds(10);
    CHECK(w.B.InParty(w.B2) && w.B.Backups == 1);
    CHECK(w.B.Told("SHINX is in your friend's PC. Put KRICKETOT in yours when you can: it's your last one that can fight") == 1);
    w.Seconds(300);
    CHECK(w.B.Told("your last one") >= 2 && w.B.Told("your last one") <= 4);
    // Then it can go after all
    w.B.Game.AddToParty(w.B3);
    w.Seconds(10);
    CHECK(w.B.InBox(w.B2));
}

static void OnlyRemindsWhenItCantMove()
{
    {
        World w;
        w.B.AutoMove = false;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        w.Seconds(10);
        CHECK(w.B.InParty(w.B1) && w.B.Backups == 0 && w.B.Told("STARLY is in your friend's PC. Put BIDOOF in yours too") == 1);
    }
    {
        World w;
        w.B.BackupWorks = false;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        std::vector<uint8_t> before = w.B.Game.Still();
        w.Seconds(10);
        CHECK(w.B.Game.Still() == before && w.B.Backups == 1 && w.B.Told("couldn't back up your save") == 1);
        w.B.BackupWorks = true;
        w.Seconds(90);
        CHECK(w.B.InBox(w.B1));
    }
    {
        World w;
        w.Seconds(3);
        w.B.Game.At(w.B.Game.BoxSlot(5, 5) + 40)[0] ^= 1;
        std::vector<uint8_t> before = w.B.Game.Still();
        w.A.Deposit(w.A1);
        w.Seconds(300);
        CHECK(w.B.Game.Still() == before && w.B.Backups == 0);
        CHECK(w.B.Messages.size() == 1 && w.B.Told("doesn't look right") == 1);
    }
}

static void LeavesOthersAlone()
{
    // No partner, dead, or no telling which
    World w;
    FakeMon twin = w.B1; twin.PID = 0xB9; twin.Name = "TWIN";
    w.B.Game.AddToParty(twin);
    w.A.Game.PutInBox(1, 1, w.B3);
    w.Seconds(3);
    w.B.Deposit(w.B3);
    w.B.Game.At(0x023DDF08 + 8 + 2)[0] |= 2;     // area 17
    w.A.Deposit(w.A1);
    w.Seconds(200);
    CHECK(w.B.InParty(w.B1) && w.B.InParty(twin) && w.B.InParty(w.B2) && w.B.Backups == 0);
    CHECK(w.B.Told("more than one") == 1 && w.B.Messages.size() == 1);

    World x;
    x.Seconds(3);
    x.B.Game.At(0x023DDF08 + 8 + 2)[0] |= 2;
    FakeMon extra = x.B3; extra.PID = 0xA9;
    x.A.Game.AddToParty(extra);
    x.A.Deposit(x.A2);
    x.Seconds(200);
    CHECK(x.B.InParty(x.B2) && x.B.Backups == 0 && x.B.Messages.empty() && x.A.Messages.empty());
}

static void ANewCatchGoesWhereItsPartnerIs()
{
    World w;
    FakeMon a; a.PID = 0xA4; a.Met = 30; a.Name = "BUDEW";
    FakeMon b; b.PID = 0xB4; b.Met = 30; b.Name = "PSYDUCK";
    w.Seconds(3);
    w.A.Game.PutInBox(0, 3, a);
    w.Seconds(10);
    CHECK(w.A.Messages.empty() && w.B.Messages.empty());
    w.B.Game.AddToParty(b);
    w.Seconds(3);
    CHECK(w.B.InBox(b) && w.B.Told("PSYDUCK was put in yours") == 1);
}

static void NeedsExactlyOneFriendWithTheRule()
{
    {
        World w;
        SoulLinkPC::Packet p;
        p.Session = 9; p.Trainer = 0x3000;
        p.Areas[16].Where = Place::Box;
        std::vector<uint8_t> bytes = p.ToBytes();
        w.Seconds(3);
        for (int i = 0; i < 600; i++)
        {
            if (i % 60 == 0) w.B.Rule.Receive(3, bytes.data(), (uint32_t)bytes.size(), w.B);
            if (i == 60) w.A.Deposit(w.A1);
            w.Frame();
        }
        CHECK(w.B.InParty(w.B1) && w.B.Backups == 0 && w.B.Told("two players") == 1 && w.B.Messages.size() == 1);
        // The third left
        w.Seconds(10);
        CHECK(w.B.InBox(w.B1));
    }
    {
        World w;
        w.A.Paused = true;      // linked, but nothing about the PC arrives
        w.Seconds(300);         // they may take a while to load their game
        CHECK(w.B.Messages.empty());
        w.Seconds(600);
        CHECK(w.B.Messages.size() == 1 && w.B.Told("same version") == 1);
    }
    {
        World w;
        std::vector<uint8_t> bytes = SoulLinkPC::Packet().ToBytes();
        bytes[4]++;
        w.A.Paused = true;
        for (int i = 0; i < 5; i++) { w.B.Rule.Receive(1, bytes.data(), (uint32_t)bytes.size(), w.B); w.Seconds(1); }
        CHECK(w.B.Messages.size() == 1 && w.B.Told("same version") == 1);
        w.Seconds(600);
        CHECK(w.B.Messages.size() == 1);
    }
}

static void OnlyInTheSoulLinkGame()
{
    World w;
    w.A.Game.At(0x023DD300)[0] ^= 1;            // another version of the add-on
    std::vector<uint8_t> before = w.A.Game.Still();
    int sent = 0;
    for (int i = 0; i < 600; i++) { w.Frame(); for (auto& m : w.Wire) sent += m.From == 1; }
    CHECK(sent == 0 && w.A.Game.Still() == before && w.A.Messages.empty() && w.A.File.empty());

    World x;
    x.A.Game.Put(0x023DDF08, 0);
    before = x.A.Game.Still();
    x.Seconds(10);
    CHECK(x.A.Game.Still() == before && x.A.Messages.empty() && x.A.Logs.empty());
}

static void SaysWhenMultiplayerKeepsItWaiting()
{
    World w;
    w.Seconds(3);
    w.B.Game.Put(0x0229E9E2, 3, 1);
    w.A.Deposit(w.A1);
    w.Seconds(60);
    CHECK(w.B.InParty(w.B1) && w.B.Messages.empty());
    w.Seconds(600);
    CHECK(w.B.Messages.size() == 1 && w.B.Told("multiplayer") == 1);
    w.B.Game.Put(0x0229E9E2, 0, 1);
    w.Seconds(3);
    CHECK(w.B.InBox(w.B1));
}

static void TheRecordStaysSmall()
{
    World w;
    w.Seconds(3);
    for (int i = 0; i < 60; i++) { w.B.SaveGame(); w.Seconds(2); }
    SoulLinkPC::Record r;
    CHECK(SoulLinkPC::Record::FromText(w.B.File, r));
    CHECK((int)r.Saves.size() == SoulLinkPC::kMaxSaves && r.Saves.rbegin()->first == w.B.SaveCount);
    CHECK(r.Trainer == 0x1002 && r.FriendTrainer == 0x1001);
    // Going back to an older copy of the save and saving again replaces what
    // came after it
    w.B.Game.SetSaveCount(w.B.SaveCount - 5);
    w.Seconds(3);
    w.B.SaveCount -= 5;
    w.B.SaveGame();
    w.Seconds(3);
    CHECK(SoulLinkPC::Record::FromText(w.B.File, r) && r.Saves.rbegin()->first == w.B.SaveCount);
}

// Project PM writes notes for itself over its own loop counter
static void ProjectPMsNotesAreNoReset()
{
    for (uint32_t note : {0xC0DE0001u, 0xC1A30005u, 0xBAD60002u, 1u})
    {
        World w;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.Unlink();
        w.A.Withdraw(w.A1);
        w.Seconds(3);
        w.A.Game.Put(FakeGame::LoopNote, note);
        w.Seconds(3);
        w.Linked = true;
        w.Seconds(10);
        CHECK(w.A.InParty(w.A1) && w.A.Backups == 0 && w.B.Told("Take BIDOOF out too") == 1);
        CHECK(w.A.Logged("loaded") == 1);
    }
}

// Uses the PC as a player does: nothing else can happen until they leave it
template<class F> static void InThePC(World& w, Player& p, double before, F what, double after)
{
    p.Game.SetBusy(true);
    w.Seconds(before);
    what();
    w.Seconds(after);
    p.Game.SetBusy(false);
}

static void SavingAndClosingAtOnce()
{
    // Saves from the menu, and closes melonDS as soon as it's done
    {
        World w;
        w.Seconds(3);
        w.Unlink();
        w.B.Game.SetBusy(true);
        w.Seconds(1);
        w.B.SaveGame();
        w.Seconds(0.5);
        w.B.Restart();
        w.A.Deposit(w.A1);
        w.Seconds(5);
        w.Linked = true;
        w.Seconds(5);
        CHECK(w.B.InBox(w.B1) && w.B.Logged("without a record") == 1);  // only the first time
    }
    // Saves right after leaving the PC. Later, it still knows that the friend
    // had theirs in too, and didn't put it in after.
    {
        World w;
        w.Seconds(3);
        InThePC(w, w.A, 1, [&] { w.A.Deposit(w.A1); }, 1);
        w.Seconds(1.5);
        CHECK(w.B.InBox(w.B1));
        InThePC(w, w.A, 0.5, [&] { w.A.Withdraw(w.A1); }, 1);
        w.Seconds(0.5);
        w.A.Game.SetBusy(true);
        w.Seconds(3);
        w.A.SaveGame();
        w.Seconds(1);
        w.A.Reset();
        w.Seconds(10);
        CHECK(w.A.InParty(w.A1) && w.A.Backups == 0 && w.B.Told("Take BIDOOF out too") == 1);
    }
    // The save count goes back when saving fails
    {
        World w;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.A.Withdraw(w.A1);
        w.Seconds(3);
        w.A.Game.SetBusy(true);
        w.A.Game.SetSaveCount(w.A.SaveCount + 1);
        w.Seconds(3);
        w.A.Game.SetSaveCount(w.A.SaveCount);
        w.Seconds(1);
        w.A.Game.SetBusy(false);
        w.Seconds(10);
        CHECK(w.A.InParty(w.A1) && w.A.Backups == 0 && w.A.Logged("loaded") == 1);
        // It's still the old save, in which it was in the party and theirs too
        w.A.Reset(); w.B.Reset();
        w.A.Messages.clear(); w.B.Messages.clear();
        w.Seconds(10);
        CHECK(w.A.Backups == 0 && w.B.Backups == 1 && w.A.Messages.empty() && w.B.Messages.empty());
        w.A.Deposit(w.A1);
        w.Seconds(3);
        CHECK(w.B.InBox(w.B1));
    }
}

static void PickingOneUpFromTheDayCare()
{
    // The record is gone too, so only the friend's side remembers
    {
        World w;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.A.Withdraw(w.A1);
        w.Seconds(3);
        w.A.GiveAway(w.A1);
        w.Seconds(3);
        w.A.SaveGame();
        w.Seconds(3);
        w.A.File.clear();
        w.A.Restart();
        w.Seconds(5);
        w.B.Messages.clear();
        w.A.Game.AddToParty(w.A1);
        w.Seconds(10);
        CHECK(w.A.InParty(w.A1) && w.A.Backups == 0 && w.B.Told("Take BIDOOF out too") == 1);
    }
    // Taken out and left there while the link was down
    {
        World w;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        for (int i = 0; i < 600 && !w.B.InBox(w.B1); i++) w.Frame();
        w.Unlink();
        w.Seconds(2);
        w.A.Withdraw(w.A1);
        w.Seconds(3);
        w.A.GiveAway(w.A1);
        w.Seconds(3);
        w.Linked = true;
        w.Seconds(5);
        w.A.Game.AddToParty(w.A1);
        w.Seconds(10);
        CHECK(w.A.InParty(w.A1) && w.A.Backups == 0 && w.B.Told("Take BIDOOF out too") == 1);
    }
}

static void TakingOutIsNeverUndone()
{
    // The friend put theirs in by hand, and is still at the PC when ours comes
    // out. What they send meanwhile is what was so before they got there.
    {
        World w;
        w.Seconds(3);
        InThePC(w, w.A, 1, [&] { w.A.Deposit(w.A1); }, 1);
        w.B.Game.SetBusy(true);
        w.Seconds(2);
        w.B.Deposit(w.B1);
        w.Seconds(2);
        InThePC(w, w.A, 1, [&] { w.A.Withdraw(w.A1); }, 1);
        w.Seconds(5);
        w.B.Game.SetBusy(false);
        w.Seconds(10);
        CHECK(w.A.InParty(w.A1) && w.A.Backups == 0 && w.B.Told("Take BIDOOF out too") == 1);
    }
    // Over a link that is down: ours comes out, and then theirs went in, came
    // out and went in again. Nobody can say in what order, so ours stays.
    {
        World w;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        w.Seconds(3);
        CHECK(w.B.InBox(w.B1));
        w.A.Withdraw(w.A1); w.B.Withdraw(w.B1);
        for (int i = 0; i < 600 && w.A.Agreed(16) != Base::Out; i++) w.Frame();
        w.Unlink();                 // only one of them knows that both are out
        w.Seconds(3);
        Player& behind = w.B.Agreed(16) == Base::Out ? w.A : w.B;
        CHECK(behind.Agreed(16) == Base::Boxed);
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.B.Deposit(w.B1);
        w.Seconds(3);
        w.B.Withdraw(w.B1);
        w.Seconds(3);
        w.Linked = true;
        w.Seconds(10);
        CHECK(w.B.InParty(w.B1) && w.A.Told("Take STARLY out too") == 1);
    }
    // The friend follows with two, one look at a time, over a slow link
    for (int gap = 0; gap < 180; gap += 5)
    {
        World w;
        w.Lag = 1000;
        FakeMon spare = w.B3;
        spare.PID = 0xA9;
        spare.Met = 90;
        w.A.Game.AddToParty(spare);
        w.Seconds(5);
        w.A.Deposit(w.A1); w.A.Deposit(w.A2);
        w.Seconds(0.6);
        for (int i = 0; i < gap; i++) w.Frame();
        w.A.Withdraw(w.A2);
        w.Seconds(15);
        CHECK(w.A.InParty(w.A2) && w.A.Backups == 0 && w.B.InBox(w.B1));
        CHECK(w.B.InParty(w.B2) || w.B.Told("Take KRICKETOT out too") == 1);
    }
    // A friend who still answers what was sent before a restart
    {
        World w;
        w.Seconds(3);
        for (int i = 0; i < 5; i++)
        {
            w.A.Deposit(w.A2); w.Seconds(1);
            w.A.Withdraw(w.A2); w.B.Withdraw(w.B2); w.Seconds(1);
        }
        int before = w.A.Backups;
        w.Lag = 2000;
        w.Seconds(5);
        w.A.Reset();
        w.Seconds(1.5);
        w.A.Deposit(w.A1);
        w.Seconds(1.5);
        w.A.Withdraw(w.A1);
        w.Seconds(20);
        CHECK(w.A.InParty(w.A1) && w.A.Backups == before);
        CHECK(w.B.InBox(w.B1) && w.B.Told("Take BIDOOF out too") == 1);
    }
}

static void InAndOutIsForgottenOnceTheFriendKnows()
{
    // The friend saw it go in and out, and did nothing. Later they put theirs
    // in, and that is new.
    World w;
    w.Seconds(3);
    w.B.Game.SetBusy(true);
    w.A.Deposit(w.A1);
    w.Seconds(3);
    w.A.Withdraw(w.A1);
    w.Seconds(3);
    w.B.Game.SetBusy(false);
    w.Seconds(3);
    w.B.Deposit(w.B1);
    w.Seconds(3);
    CHECK(w.A.InBox(w.A1) && w.A.Backups == 1);
}

static void LoadingASavestate()
{
    // Made right after taking one out, before the friend did the same
    {
        World w;
        w.Seconds(3);
        w.A.SaveGame(); w.B.SaveGame();
        w.Seconds(3);
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.A.Withdraw(w.A1);
        w.Seconds(5);
        Player::State state = w.A.MakeState();
        w.Seconds(60);
        w.A.LoadState(state);
        w.Seconds(10);
        CHECK(w.A.InParty(w.A1) && w.A.Backups == 0);

        // The same, but in a melonDS that was just started
        w.A.Restart();
        w.Seconds(0.2);
        w.A.LoadState(state);
        w.Seconds(10);
        CHECK(w.A.InParty(w.A1) && w.A.Backups == 0);

        // Once they match, it's all as usual
        w.B.Withdraw(w.B1);
        w.Seconds(3);
        w.B.Deposit(w.B1);
        w.Seconds(3);
        CHECK(w.A.InBox(w.A1));
    }
    // What is agreed on in a savestate doesn't change what goes with the save
    {
        World w;
        w.Seconds(3);
        w.A.SaveGame(); w.B.SaveGame();
        w.Seconds(3);
        w.A.Deposit(w.A1);
        w.Seconds(3);
        Player::State state = w.A.MakeState();
        w.Seconds(3);
        w.A.LoadState(state);
        w.Seconds(3);
        w.A.Reset();
        w.Seconds(10);
        CHECK(w.A.InBox(w.A1) && w.A.Backups == 1 && w.A.Messages.size() == 1);
    }
}

static void OldNewsAfterAPause()
{
    World w;
    w.Seconds(3);
    w.B.Paused = true;
    w.A.Deposit(w.A1);
    std::vector<uint8_t> old;
    for (int i = 0; i < 200; i++)
    {
        for (auto& m : w.Wire) if (m.To == 2) old = m.Data;
        w.Frame();
    }
    w.A.Withdraw(w.A1);
    w.Seconds(600);
    w.Wire.clear();
    w.B.Paused = false;
    // What had piled up comes in first
    for (int i = 0; i < 120; i++)
    {
        std::deque<World::Sent> wire;
        for (auto& m : w.Wire) if (m.To == 1) wire.push_back(m);
        if (i % 5 == 0) wire.push_back({2, 1, old, w.Now});
        w.Wire = wire;
        w.Frame();
    }
    w.Seconds(10);
    CHECK(w.B.InParty(w.B1) && w.B.Backups == 0 && w.B.Messages.empty() && w.A.Messages.empty());
}

static void BothRestartNotQuiteAtOnce()
{
    for (int gap = 0; gap < 60; gap += 4)
    {
        World w;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.B.Reset();
        for (int i = 0; i < gap; i++) w.Frame();
        w.A.Reset();
        w.Seconds(10);
        // The one who was back first may have followed the other again
        CHECK(w.A.InParty(w.A1) || w.B.InBox(w.B1));
        if (gap < 28) CHECK(w.B.InParty(w.B1) && w.B.Backups == 1 && w.A.Backups == 0);
    }
}

static void TheSameFriendUnderAnotherNumber()
{
    World w;
    w.Seconds(3);
    for (int i = 0; i < 300; i++)
    {
        if (i == 60) w.A.Deposit(w.A1);
        for (auto& m : w.Wire) if (m.From == 1) m.From = 3;
        w.Frame();
    }
    CHECK(w.B.Messages.size() == 1 && w.B.InBox(w.B1));
}

static void TheRecordFileMisbehaves()
{
    // It can't be written: it's tried again, but not all the time
    {
        World w;
        w.B.WriteWorks = false;
        w.Seconds(300);
        CHECK(w.B.Writes >= 2 && w.B.Writes <= 12 && w.B.Logged("couldn't write") == 1);
        w.B.WriteWorks = true;
        w.Seconds(90);
        CHECK(!w.B.File.empty());
    }
    // It can't be read for a moment
    {
        World w;
        w.Seconds(3);
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.A.SaveGame(); w.B.SaveGame();
        w.Seconds(3);
        w.Unlink();
        std::string file = w.B.File;
        w.B.ReadWorks = false;
        w.B.Restart();
        w.Seconds(3);
        CHECK(w.B.File == file && w.B.Backups == 1);
        w.B.ReadWorks = true;
        w.A.Withdraw(w.A1);
        w.Seconds(3);
        w.Linked = true;
        w.B.Messages.clear();
        w.Seconds(10);
        CHECK(w.B.Told("Take BIDOOF out too") == 1);
    }
    // Or never. The rule still works, and leaves the file alone.
    {
        World w;
        w.Seconds(3);
        std::string file = w.B.File;
        CHECK(!file.empty());
        w.B.ReadWorks = false;
        w.B.Restart();
        w.Seconds(60);
        int reads = w.B.Reads;
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.B.SaveGame();
        w.Seconds(3);
        CHECK(w.B.InBox(w.B1) && w.B.File == file && w.B.Reads == reads && w.B.Logged("couldn't read") == 1);
    }
}

static void RecordsStayWithTheirGame()
{
    // A new game over the old one, with the same friend
    World w;
    w.Seconds(3);
    for (int i = 0; i < 3; i++) { w.B.SaveGame(); w.Seconds(3); }
    SoulLinkPC::Record r;
    CHECK(SoulLinkPC::Record::FromText(w.B.File, r) && r.Saves.size() == 4 && r.Trainer == 0x1002 && r.FriendTrainer == 0x1001);
    const uint32_t trainer = FakeGame::Save + 0x14 + FakeGame::PlayerAt + 0x14;
    w.B.Game.Put(trainer, 0x5555);
    w.B.SaveGame();
    w.B.Restart();
    w.Seconds(3);
    CHECK(SoulLinkPC::Record::FromText(w.B.File, r) && r.Saves.size() == 1 && r.Trainer == 0x5555);
    CHECK(w.B.Logged("from another game") == 1);

    // The same game, with another friend
    for (int i = 0; i < 3; i++) { w.B.SaveGame(); w.Seconds(3); }
    w.A.Game.Put(trainer, 0x7777);
    w.Seconds(3);
    CHECK(SoulLinkPC::Record::FromText(w.B.File, r) && r.Saves.size() == 1 && r.FriendTrainer == 0x7777);
}

static void SaysAtOnceThatBothAreIn()
{
    World w;
    w.Seconds(3);
    w.A.Deposit(w.A1);
    for (int i = 0; i < 600 && !w.B.InBox(w.B1); i++) w.Frame();
    SoulLinkPC::Packet p;
    CHECK(!w.Wire.empty() && SoulLinkPC::Packet::FromBytes(w.Wire.back().Data.data(), SoulLinkPC::kPacketSize, p));
    CHECK(w.Wire.back().From == 2 && p.Areas[16].Where == Place::Box && p.Areas[16].Agreed.Where == Base::Boxed);
}

static void SaysNothingAboutDamagedData()
{
    World w;
    w.Seconds(3);
    w.A.Game.At(w.A.Game.BoxSlot(5, 5) + 40)[0] ^= 1;
    w.Seconds(2);
    int sent = 0;
    for (int i = 0; i < 600; i++) { w.Frame(); for (auto& m : w.Wire) sent += m.From == 1; }
    CHECK(sent == 0);
    // So the friend's side doesn't act on what may be wrong
    w.A.Game.At(w.A.Game.BoxSlot(5, 5) + 40)[0] ^= 1;
    w.A.Deposit(w.A1);
    w.Seconds(3);
    CHECK(w.B.InBox(w.B1));
}

static void SaysWhenItNeverFindsAPause()
{
    // At 60 frames a second, the game may never be waiting between two frames
    World w;
    w.Seconds(3);
    w.B.Game.Put(0x0229E3D8, 0x3E);
    std::vector<uint8_t> before = w.B.Game.Still();
    w.A.Deposit(w.A1);
    w.Seconds(10);
    CHECK(w.B.Messages.empty());
    w.Seconds(600);
    CHECK(w.B.Messages.size() == 1 && w.B.Told("60 FPS") == 1 && w.B.Game.Still() == before);
    // Now and then is enough
    World x;
    for (int i = 0; i < 6000; i++) { x.B.Game.Put(0x0229E3D8, i % 300 ? 0x3E : 0x44); x.Frame(); }
    CHECK(x.B.Messages.empty());
}

// Anything at any time: nothing gets lost or doubled, and once it's quiet the
// two sides agree on what is left to do
static void AnythingGoes(uint32_t seed, bool resets)
{
    std::mt19937 rng(seed);
    World w;
    std::vector<FakeMon> as = {w.A1, w.A2}, bs = {w.B1, w.B2};
    // Spares, so the party never runs out
    FakeMon sa = w.B3; sa.PID = 0xA9; sa.Met = 90;
    w.A.Game.AddToParty(sa);
    for (int i = 0; i < 2; i++)
    {
        FakeMon a = w.A1, b = w.B1;
        a.PID = 0xA10 + i; b.PID = 0xB10 + i; a.Met = b.Met = 40 + i;
        w.A.Game.AddToParty(a); as.push_back(a);
        w.B.Game.AddToParty(b); bs.push_back(b);
    }
    w.A.SaveGame(); w.B.SaveGame();
    w.Seconds(3);

    auto whole = [&](Player& p, std::vector<FakeMon>& mons) {
        for (auto& m : mons)
        {
            int n = 0;
            for (int i = 0; i < 540; i++) n += p.Game.Get(p.Game.BoxSlot(i / 30, i % 30)) == m.PID;
            for (int i = 0; i < p.Game.PartyCount(); i++) n += p.Game.Get(p.Game.PartySlot(i)) == m.PID;
            if (n != 1) return false;
        }
        return true;
    };

    Player::State states[2];
    for (int step = 0; step < 60; step++)
    {
        bool first = rng() % 2;
        Player& p = first ? w.A : w.B;
        FakeMon& m = (first ? as : bs)[rng() % as.size()];
        switch (rng() % 10)
        {
        case 0: case 1: case 2: case 3:
            p.InParty(m) ? p.Deposit(m) : p.Withdraw(m);
            break;
        case 4: p.Game.SetBusy(true); break;
        case 5: p.Game.SetBusy(false); break;
        case 6: if (w.Linked) w.Unlink(); else w.Linked = true; break;
        case 7: p.SaveGame(); break;
        case 8: if (resets) { if (rng() % 2) p.Reset(); else p.Restart(); } break;
        case 9:
            if (!resets) break;
            if (rng() % 2) states[first] = p.MakeState();
            else if (!states[first].Ram.empty()) p.LoadState(states[first]);
            break;
        }
        for (int i = rng() % 150; i > 0; i--) w.Frame();
        CHECK(whole(w.A, as) && whole(w.B, bs));
    }

    w.Linked = true;
    w.A.Game.SetBusy(false); w.B.Game.SetBusy(false);
    w.Seconds(15);
    // Do as the messages say until nothing is left
    for (int round = 0; round < 3; round++)
    {
        int moves = w.A.Backups + w.B.Backups;
        w.A.Messages.clear(); w.B.Messages.clear();
        w.Seconds(200);
        CHECK(moves == w.A.Backups + w.B.Backups);      // the automatic part was done
        for (size_t i = 0; i < as.size(); i++)
        {
            bool ap = w.A.InParty(as[i]), bp = w.B.InParty(bs[i]);
            if (ap == bp) continue;
            Player& boxed = ap ? w.B : w.A;
            CHECK(resets || boxed.Told("Take") > 0);
            CHECK(boxed.Told("Take") > 0 || boxed.Told("isn't in your friend's") > 0);
            boxed.Withdraw(ap ? bs[i] : as[i]);
        }
        w.Seconds(5);
    }
    for (size_t i = 0; i < as.size(); i++) CHECK(w.A.InParty(as[i]) == w.B.InParty(bs[i]));
    w.A.Messages.clear(); w.B.Messages.clear();
    w.Seconds(200);
    CHECK(w.A.Messages.empty() && w.B.Messages.empty());
    CHECK(whole(w.A, as) && whole(w.B, bs));
}

// Both use their PC as players do, often at the same time, over a link that may
// drop. Taking one out is never undone because of something the friend did
// before that, and a pair that doesn't match never goes unmentioned.
static void OverlappingVisitsToThePC(uint32_t seed)
{
    std::mt19937 rng(seed);
    World w;
    w.Lag = seed % 4 == 3 ? 700 : 0;
    FakeMon spare = w.B3;
    spare.PID = 0xA9;
    spare.Met = 90;
    w.A.Game.AddToParty(spare);
    w.A.SaveGame(); w.B.SaveGame();
    w.Seconds(3);

    Player* players[2] = {&w.A, &w.B};
    const FakeMon* mons[2][2] = {{&w.A1, &w.A2}, {&w.B1, &w.B2}};
    uint64_t in[2][2] = {}, out[2][2] = {};     // when the player last did that
    size_t logs[2] = {};

    auto frames = [&](int n) {
        while (n-- > 0)
        {
            w.Frame();
            for (int p = 0; p < 2; p++)
            {
                auto& log = players[p]->Logs;
                for (; logs[p] < log.size(); logs[p]++)
                    for (int i = 0; i < 2; i++)
                        if (log[logs[p]].rfind("moved " + mons[p][i]->Name, 0) == 0)
                            CHECK(out[p][i] <= in[1 - p][i]);
            }
        }
    };

    for (int step = 0; step < 25; step++)
    {
        if (rng() % 4 == 0) { if (w.Linked) w.Unlink(); else w.Linked = true; }
        if (rng() % 6 == 0) players[rng() % 2]->SaveGame();

        // One or both go to the PC, and move one or two there
        struct Visit { int Start, End, Moves[2], Mons[2]; } visits[2];
        bool there[2] = {true, rng() % 2 == 0};
        if (rng() % 2) std::swap(there[0], there[1]);
        bool wasOut[2][2];
        uint64_t oldIn[2][2], oldOut[2][2];
        int length = 0;
        for (int p = 0; p < 2; p++)
        {
            Visit& v = visits[p];
            v.Start = rng() % 150;
            v.Moves[0] = v.Start + rng() % 200;
            v.Moves[1] = rng() % 4 ? -1 : v.Moves[0] + 1 + rng() % 100;
            v.End = std::max(v.Moves[0], v.Moves[1]) + rng() % 200;
            v.Mons[0] = rng() % 2;
            v.Mons[1] = rng() % 2;
            if (there[p]) length = std::max(length, v.End + 1);
        }
        for (int f = 0; f < length; f++)
        {
            for (int p = 0; p < 2; p++)
            {
                if (!there[p]) continue;
                Player& player = *players[p];
                if (f == visits[p].Start)
                {
                    player.Game.SetBusy(true);
                    for (int i = 0; i < 2; i++)
                    {
                        wasOut[p][i] = player.InParty(*mons[p][i]);
                        oldIn[p][i] = in[p][i];
                        oldOut[p][i] = out[p][i];
                    }
                }
                for (int n = 0; n < 2; n++)
                {
                    if (f != visits[p].Moves[n]) continue;
                    int i = visits[p].Mons[n];
                    const FakeMon& mon = *mons[p][i];
                    if (player.InParty(mon)) { player.Deposit(mon); in[p][i] = w.Now; }
                    else { player.Withdraw(mon); out[p][i] = w.Now; }
                }
                if (f == visits[p].End)
                {
                    player.Game.SetBusy(false);
                    // In and out again in one visit is as if nothing happened
                    for (int i = 0; i < 2; i++)
                        if (wasOut[p][i] == player.InParty(*mons[p][i])) { in[p][i] = oldIn[p][i]; out[p][i] = oldOut[p][i]; }
                }
            }
            frames(1);
        }
        frames(60 + rng() % 300);   // any shorter, and the visit went unseen
    }

    w.Linked = true;
    w.A.Messages.clear(); w.B.Messages.clear();
    frames(140 * 60);
    for (int i = 0; i < 2; i++)
        if (w.A.InParty(*mons[0][i]) != w.B.InParty(*mons[1][i]))
            CHECK(w.A.Told(mons[0][i]->Name) + w.B.Told(mons[1][i]->Name) > 0);
}

static void PlayAtRandom(int from, int to)
{
    for (int seed = from; seed < to; seed++)
    {
        AnythingGoes(seed, seed % 2);
        OverlappingVisitsToThePC(seed);
    }
}

int main(int argc, char** argv)
{
    if (argc == 3)
    {
        PlayAtRandom(atoi(argv[1]), atoi(argv[2]));
        printf("%d checks, %d failed\n", Checks, Failures);
        return Failures != 0;
    }

    DecidesTheSameOnBothSides();
    AgreesOnce();
    PacketsSurviveTheTrip();
    RecordsSurviveTheTrip();
    DepositTakesThePartnerAlong();
    SeveralAtOnce();
    WaitsUntilThePlayerIsFree();
    TakingOutGivesAReminder();
    InAndOutBeforeTheFriendAnswers();
    NothingIsLostWhenTheLinkDrops();
    OldNewsIsNotActedOn();
    GoingBackToTheLastSave();
    TheFirstTimeItAsks();
    AnotherFriendStartsOver();
    KeepsThePartyUsable();
    OnlyRemindsWhenItCantMove();
    LeavesOthersAlone();
    ANewCatchGoesWhereItsPartnerIs();
    NeedsExactlyOneFriendWithTheRule();
    OnlyInTheSoulLinkGame();
    SaysWhenMultiplayerKeepsItWaiting();
    TheRecordStaysSmall();
    ProjectPMsNotesAreNoReset();
    SavingAndClosingAtOnce();
    PickingOneUpFromTheDayCare();
    TakingOutIsNeverUndone();
    InAndOutIsForgottenOnceTheFriendKnows();
    LoadingASavestate();
    OldNewsAfterAPause();
    BothRestartNotQuiteAtOnce();
    TheSameFriendUnderAnotherNumber();
    TheRecordFileMisbehaves();
    RecordsStayWithTheirGame();
    SaysAtOnceThatBothAreIn();
    SaysNothingAboutDamagedData();
    SaysWhenItNeverFindsAPause();
    PlayAtRandom(0, 20);
    printf("%d checks, %d failed\n", Checks, Failures);
    return Failures != 0;
}
