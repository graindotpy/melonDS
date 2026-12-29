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

// Tests SoulLinkPC, which warns when a linked pair is split between a party and
// the PC, with two stand-in games linked to each other.
//
//   g++ -std=c++17 -fsanitize=address,undefined -I src/frontend/qt_sdl -o /tmp/pc_warning_test
//       test/soul-link/pc_warning_test.cpp src/frontend/qt_sdl/SoulLinkPC.cpp src/frontend/qt_sdl/SoulLinkPCGame.cpp
//   /tmp/pc_warning_test
//
// With two numbers, it only plays at random with the seeds from the first up to
// the second. Any pair of numbers should pass.

#include <cstdlib>
#include <deque>
#include <random>

#include "SoulLinkPC.h"
#include "pc_fakegame.h"

using SoulLinkPCGame::Place;

struct World;

struct Player : SoulLinkPC::Host
{
    World& W;
    int Role;
    FakeGame Game;
    SoulLinkPC Rule;
    enum { Runs, Paused, Hangs, Closed } State = Runs;     // the emulator
    bool Menu = false;              // something covers the game
    int Sent = 0;
    // Each time something was put on screen, and that without the repeats
    struct OnScreen { uint64_t At; std::string Text; };
    std::vector<OnScreen> Shown;
    std::vector<std::string> Messages, Logs;

    Player(World& w, int role) : W(w), Role(role) {}

    uint64_t NowMs() override;
    void Send(const uint8_t* data, uint32_t len) override;
    bool CanShow() override { return !Menu; }
    void Show(const std::string& text) override;
    void Log(const std::string& text) override { Logs.push_back(text); }

    // Uses the PC by hand
    void Deposit(const FakeMon& m)
    {
        Game.RemoveFromParty(Game.FindInParty(m.PID));
        for (int i = 0; i < 14 * 30; i++)
            if (Game.Get(Game.BoxSlot(i / 30, i % 30)) == 0) { Game.PutInBox(i / 30, i % 30, m); return; }
    }
    void Withdraw(const FakeMon& m)
    {
        int at = Game.FindInBoxes(m.PID);
        Game.ClearBox(at / 30, at % 30);
        Game.AddToParty(m);
    }
    bool InParty(const FakeMon& m) { return Game.FindInParty(m.PID) >= 0; }
    void SetTitleScreen(bool on) { Game.Put(0x021CFFF4, on ? 0 : FakeGame::Field); }
};

struct World
{
    uint64_t Now = 100000;
    bool Linked = true;
    struct Packet { int To, From; std::vector<uint8_t> Data; };
    std::deque<Packet> Wire;
    Player A{*this, 1}, B{*this, 2};
    // Pairs from areas 16 and 17, and one of B's that has no partner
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
    }

    void Frame()
    {
        Now += 17;
        while (!Wire.empty())
        {
            Packet packet = std::move(Wire.front());
            Wire.pop_front();
            Player& p = packet.To == 1 ? A : B;
            if (p.State != Player::Hangs) p.Rule.Receive(packet.From, packet.Data.data(), (uint32_t)packet.Data.size(), p);
        }
        for (Player* p : {&A, &B})
        {
            if (p->State == Player::Runs) p->Rule.Frame(p->Game.Ram.data(), FakeGame::Mask, *p);
            if (p->State == Player::Paused) p->Rule.Paused(*p);
            if (p->State == Player::Closed) p->Rule.Frame(nullptr, 0, *p);
        }
    }
    void Seconds(double s) { for (int i = 0; i < s * 60; i++) Frame(); }
    void Unlink() { Linked = false; Wire.clear(); }
    size_t Messages() { return A.Messages.size() + B.Messages.size(); }
};

uint64_t Player::NowMs() { return W.Now; }
void Player::Show(const std::string& text)
{
    CHECK(!Menu);
    CHECK(text.size() <= 255);          // more doesn't fit
    if (Shown.empty() || Shown.back().Text != text || W.Now - Shown.back().At > 3000) Messages.push_back(text);
    Shown.push_back({W.Now, text});
}
void Player::Send(const uint8_t* data, uint32_t len)
{
    Sent++;
    if (W.Linked) W.Wire.push_back({3 - Role, Role, {data, data + len}});
}

static const std::string kSplitInBox = "Soul link: STARLY is in your PC, but its partner BIDOOF is in your friend's party.";
static const std::string kSplitInParty = "Soul link: BIDOOF is in your party, but its partner STARLY is in your friend's PC.";

static void SaysNothingWhileTheyMatch()
{
    World w;
    w.Seconds(1500);
    CHECK(w.Messages() == 0);
    w.A.Deposit(w.A1); w.B.Deposit(w.B1);
    w.Seconds(1500);
    CHECK(w.Messages() == 0);
}

static void TellsBothWhenAPairIsSplit()
{
    World w;
    w.Seconds(5);
    w.A.Deposit(w.A1);
    std::vector<uint8_t> a = w.A.Game.Ram, b = w.B.Game.Ram;
    w.Seconds(15);
    CHECK(w.A.Messages == std::vector<std::string>{kSplitInBox});
    CHECK(w.B.Messages == std::vector<std::string>{kSplitInParty});
    CHECK(w.A.Game.Ram == a && w.B.Game.Ram == b);      // it only looks

    // And when it's split again, but not in between
    w.B.Deposit(w.B1);
    w.Seconds(15);
    CHECK(w.Messages() == 2);
    w.B.Withdraw(w.B1);
    w.Seconds(15);
    CHECK(w.A.Messages.size() == 2 && w.B.Messages.size() == 2);
    CHECK(!w.B.Messages.empty() && w.B.Messages.back() == kSplitInParty);
}

static void DoesntNag()
{
    World w;
    w.A.Deposit(w.A1);
    w.Seconds(60);
    CHECK(w.Messages() == 2);
    w.Seconds(3600);
    CHECK(w.B.Messages.size() >= 5 && w.B.Messages.size() <= 8);
    CHECK(!w.B.Messages.empty() && w.B.Messages.back() == kSplitInParty);

    // The link going up and down isn't news
    size_t before = w.Messages();
    w.Seconds(610);
    before = w.Messages();
    for (int i = 0; i < 10; i++) { w.Unlink(); w.Seconds(10); w.Linked = true; w.Seconds(10); }
    CHECK(w.Messages() == before);
}

static void OneMessageForSeveralPairs()
{
    World w;
    const char* names[][2] = {{"ABRA", "BUDEW"}, {"ONIX", "GIBLE"}};
    for (int i = 0; i < 2; i++)
    {
        FakeMon a = w.A1, b = w.B1;
        a.PID = 0xA10 + i; b.PID = 0xB10 + i; a.Met = b.Met = 40 + i;
        a.Name = names[i][0]; b.Name = names[i][1];
        if (i == 0) { w.A.Game.AddToParty(a); w.B.Game.PutInBox(3, i, b); }
        else { w.A.Game.PutInBox(3, i, a); w.B.Game.AddToParty(b); }
    }
    w.Seconds(30);
    CHECK(w.A.Messages == std::vector<std::string>{"Soul link: 2 pairs are split: your ABRA (party) and your friend's BUDEW (PC), your ONIX (PC) and your friend's GIBLE (party)."});
    CHECK(w.B.Messages == std::vector<std::string>{"Soul link: 2 pairs are split: your BUDEW (PC) and your friend's ABRA (party), your GIBLE (party) and your friend's ONIX (PC)."});

    // A new one is told by itself, and in the reminder they're all together
    w.A.Deposit(w.A1);
    w.Seconds(30);
    CHECK(w.A.Messages.size() == 2 && w.A.Messages[1] == kSplitInBox);
    w.A.Deposit(w.A2);
    w.Seconds(660);
    CHECK(w.A.Messages.size() == 4 && w.A.Messages[3] ==
          "Soul link: 4 pairs are split: your STARLY (PC) and your friend's BIDOOF (party), your SHINX (PC) and your friend's KRICKETOT (party), your ABRA (party) and your friend's BUDEW (PC) and 1 more.");
}

static void JoinsOneThatIsOnScreen()
{
    World w;
    w.A.Deposit(w.A1);
    w.Seconds(3);
    w.A.Deposit(w.A2);
    w.Seconds(30);
    CHECK(w.B.Messages.size() == 2 && w.B.Messages[0] == kSplitInParty);
    CHECK(w.B.Messages.size() == 2 && w.B.Messages[1] ==
          "Soul link: 2 pairs are split: your BIDOOF (party) and your friend's STARLY (PC), your KRICKETOT (party) and your friend's SHINX (PC).");
}

static void LongNamesFit()
{
    World w;
    for (int i = 0; i < 5; i++)
    {
        FakeMon a = w.A1, b = w.B1;
        a.PID = 0xA10 + i; b.PID = 0xB10 + i; a.Met = b.Met = 139 + i;      // up to the last area
        a.Name = "WWWWWWWWWW"; b.Name = i == 4 ? "" : "MMMMMMMMMM";
        w.A.Game.PutInBox(4, i, a);
        if (i < 3) w.B.Game.AddToParty(b); else w.B.Game.PutInBox(4, i, b);
    }
    w.Seconds(30);          // Show checks the length
    CHECK(w.B.Messages.size() == 1 && w.B.Messages[0].find("WWWWWWWWWW") != std::string::npos);

    // The last area counts too, and there may be no name
    World v;
    FakeMon a = v.A1, b = v.B1;
    a.Met = b.Met = 143; a.PID = 0xA10; b.PID = 0xB10; a.Name = "";
    v.A.Game.AddToParty(a); v.B.Game.PutInBox(0, 0, b);
    v.Seconds(30);
    CHECK(v.B.Messages == std::vector<std::string>{"Soul link: BIDOOF is in your PC, but its partner (no name) is in your friend's party."});
}

static void StaysLongEnoughToRead()
{
    World w;
    w.A.Deposit(w.A1);
    w.Seconds(60);
    CHECK(w.B.Shown.size() == 4);
    for (size_t i = 1; i < w.B.Shown.size(); i++)
    {
        uint64_t gap = w.B.Shown[i].At - w.B.Shown[i-1].At;
        CHECK(gap >= 2300 && gap < 2500);       // one is gone after 2.5 seconds
    }
}

static void InTime()
{
    // Soon enough to go back to the PC, but not while the friend is on the way to theirs
    World w;
    w.Seconds(5);
    uint64_t start = w.Now;
    w.A.Deposit(w.A1);
    w.Seconds(660);
    for (Player* p : {&w.A, &w.B})
    {
        CHECK(p->Shown.size() == 8);
        if (p->Shown.size() != 8) continue;
        CHECK(p->Shown[0].At - start >= 9000 && p->Shown[0].At - start <= 13000);
        uint64_t reminder = p->Shown[4].At - p->Shown[3].At;
        CHECK(reminder >= 600000 && reminder <= 602000);
    }
}

static void NothingOutdatedOnScreen()
{
    // It's gone when the pair is together again
    {
        World w;
        w.A.Deposit(w.A1);
        while (w.B.Shown.empty() && w.Now < 200000) w.Frame();
        CHECK(w.B.Shown.size() == 1);
        w.B.Deposit(w.B1);
        w.Seconds(1);
        size_t before = w.A.Shown.size() + w.B.Shown.size();
        w.Seconds(30);
        CHECK(w.A.Shown.size() + w.B.Shown.size() <= before + 1);
        CHECK(w.B.Shown.size() == 1);
    }
    // With two of them, the other one stays
    {
        World w;
        w.A.Deposit(w.A1); w.A.Deposit(w.A2);
        while (w.B.Shown.empty() && w.Now < 200000) w.Frame();
        w.B.Deposit(w.B2);
        w.Seconds(30);
        CHECK(w.B.Messages.size() == 2 && w.B.Messages[1] == kSplitInParty);
        CHECK(w.B.Shown.size() == 4);
    }
    // It waits for a menu to close, and then says what is so by then
    {
        World w;
        w.A.Menu = w.B.Menu = true;
        w.A.Deposit(w.A1); w.A.Deposit(w.A2);
        w.Seconds(1000);
        w.A.Withdraw(w.A2);
        w.Seconds(3);
        w.A.Menu = w.B.Menu = false;
        w.Seconds(1);
        CHECK(w.A.Shown.size() == 1 && w.B.Shown.size() == 1);
        w.Seconds(60);
        CHECK(w.A.Messages == std::vector<std::string>{kSplitInBox});
        CHECK(w.B.Messages == std::vector<std::string>{kSplitInParty});
        CHECK(w.B.Shown.size() == 4);
    }
    {
        World w;
        w.A.Menu = w.B.Menu = true;
        w.A.Deposit(w.A1);
        w.Seconds(60);
        w.A.Withdraw(w.A1);
        w.Seconds(3);
        w.A.Menu = w.B.Menu = false;
        w.Seconds(60);
        CHECK(w.Messages() == 0);
    }
    // And doesn't stay for another save or game
    for (int i = 0; i < 2; i++)
    {
        World w;
        w.A.Deposit(w.A1);
        while (w.B.Shown.empty() && w.Now < 200000) w.Frame();
        if (i == 0) w.B.SetTitleScreen(true); else w.B.State = Player::Closed;
        w.Seconds(30);
        CHECK(w.B.Shown.size() == 1);
    }
    // Nor when the friend is gone before it could be shown
    {
        World w;
        w.B.Menu = true;
        w.A.Deposit(w.A1);
        w.Seconds(30);
        w.Unlink();
        w.Seconds(30);
        w.B.Menu = false;
        w.Seconds(30);
        CHECK(w.B.Shown.empty());
        w.Linked = true;
        w.Seconds(20);
        CHECK(w.B.Messages.size() == 1);
    }
}

static void NotWhileSomeoneIsAtThePC()
{
    // They may be putting it right, and nobody knows until they leave
    // The reminder
    {
        World w;
        w.A.Deposit(w.A1);
        w.Seconds(590);
        w.B.Game.SetBusy(true);
        w.Seconds(3);
        size_t before = w.A.Shown.size() + w.B.Shown.size();
        w.B.Deposit(w.B1);
        w.Seconds(30);
        w.B.Game.SetBusy(false);
        w.Seconds(60);
        CHECK(before == 8 && w.A.Shown.size() + w.B.Shown.size() == before);
    }
    // One that had to wait for a menu
    {
        World w;
        w.A.Menu = true;
        w.A.Deposit(w.A1);
        w.Seconds(30);
        w.B.Game.SetBusy(true);
        w.Seconds(3);
        w.B.Deposit(w.B1);
        w.A.Menu = false;
        w.Seconds(30);
        w.B.Game.SetBusy(false);
        w.Seconds(60);
        CHECK(w.A.Shown.empty());
    }
    // The rest of one that is on screen
    {
        World w;
        w.A.Deposit(w.A1);
        while (w.B.Shown.empty() && w.Now < 200000) w.Frame();
        w.B.Game.SetBusy(true);
        w.Seconds(3);
        size_t before = w.A.Shown.size();
        w.B.Deposit(w.B1);
        w.Seconds(30);
        w.B.Game.SetBusy(false);
        w.Seconds(60);
        CHECK(w.B.Shown.size() == 1 && w.A.Shown.size() == before);
    }
}

static void Interrupted()
{
    // After one time, the rest still comes. Twice is enough
    for (int times : {1, 2, 3})
        for (int how = 0; how < 2; how++)
        {
            World w;
            w.A.Deposit(w.A1);
            while ((int)w.B.Shown.size() < times && w.Now < 200000) w.Frame();
            if (how == 0) w.B.Menu = true;
            if (how == 1) w.B.Game.SetBusy(true);
            w.Seconds(20);
            CHECK((int)w.B.Shown.size() == times);
            w.B.Menu = false; w.B.Game.SetBusy(false);
            w.Seconds(60);
            CHECK((int)w.B.Shown.size() == (times == 1 ? 4 : times));
        }
    // The same if it can't be read for a moment, which starts all over
    for (int times : {1, 2})
    {
        World w;
        w.A.Deposit(w.A1);
        while ((int)w.B.Shown.size() < times && w.Now < 200000) w.Frame();
        w.B.Game.At(w.B.Game.BoxSlot(5, 5) + 40)[0] ^= 1;
        w.Seconds(3);
        w.B.Game.At(w.B.Game.BoxSlot(5, 5) + 40)[0] ^= 1;
        w.Seconds(60);
        CHECK((int)w.B.Shown.size() == (times == 1 ? 1 + 4 : 2));
    }
    // After a long pause there's only the reminder
    {
        World w;
        w.A.Deposit(w.A1);
        while (w.B.Shown.size() < 2 && w.Now < 200000) w.Frame();
        w.B.State = Player::Paused;
        w.Seconds(700);
        w.B.State = Player::Runs;
        w.Seconds(60);
        CHECK(w.B.Shown.size() == 6);
    }
    {
        World w;
        w.A.Deposit(w.A1);
        while (w.B.Shown.empty() && w.Now < 200000) w.Frame();
        w.B.State = Player::Paused;
        w.Seconds(700);
        w.B.State = Player::Runs;
        w.Seconds(60);
        CHECK(w.B.Shown.size() == 4);
    }
    // One more pair while the last time is on screen
    {
        World w;
        w.A.Deposit(w.A1);
        w.Seconds(7);
        w.A.Deposit(w.A2);
        w.Seconds(60);
        CHECK(w.B.Messages.size() == 2 && w.B.Shown.size() == 3 + 4);
    }
}

static void EveryPairIsRemindedOf()
{
    // Also if there's always a new one
    World w;
    w.A.Deposit(w.A1);
    w.Seconds(60);
    w.B.Shown.clear();
    for (int i = 0; i < 6; i++)
    {
        w.A.Deposit(w.A2);
        w.Seconds(240);
        w.A.Withdraw(w.A2);
        w.Seconds(240);
    }
    int told = 0;
    for (auto& shown : w.B.Shown) told += shown.Text.find("BIDOOF") != std::string::npos;
    CHECK(told >= 4 * 4 && told <= 5 * 4);
}

static void IgnoresAMomentOfDifference()
{
    World w;
    w.Seconds(5);
    for (int i = 0; i < 5; i++)
    {
        w.A.Deposit(w.A1); w.Seconds(7); w.B.Deposit(w.B1); w.Seconds(5);
        w.B.Withdraw(w.B1); w.Seconds(7); w.A.Withdraw(w.A1); w.Seconds(5);
    }
    CHECK(w.Messages() == 0);
}

static void BothAtThePC()
{
    // One of them is done first. What the other has isn't known until they
    // leave the PC too
    for (double longer : {1.0, 15.0, 60.0, 600.0})
        for (bool first : {false, true})
        {
            World w;
            w.Seconds(5);
            w.A.Game.SetBusy(true); w.B.Game.SetBusy(true);
            w.Seconds(10);
            w.A.Deposit(w.A1);
            if (first) w.B.Deposit(w.B1);
            w.A.Game.SetBusy(false);
            w.Seconds(longer);
            if (!first) w.B.Deposit(w.B1);
            w.B.Game.SetBusy(false);
            w.Seconds(60);
            CHECK(w.Messages() == 0);
        }
}

static void WaitsUntilThePlayerIsWalkingAround()
{
    // While using the PC or in a battle, nothing is certain yet
    World w;
    w.Seconds(5);
    w.A.Game.SetBusy(true);
    w.A.Deposit(w.A1);
    w.Seconds(60);
    CHECK(w.Messages() == 0);
    w.A.Withdraw(w.A1);
    w.A.Game.SetBusy(false);
    w.Seconds(60);
    CHECK(w.Messages() == 0);

    // The same goes for the friend, who may be in a long battle, or at the PC
    w.B.Game.SetBusy(true);
    w.A.Deposit(w.A1);
    w.Seconds(60);
    CHECK(w.Messages() == 0);
    // Not in the instant between two events either
    for (int i = 0; i < 40; i++)
    {
        w.B.Game.SetBusy(false); w.Seconds(0.5);
        w.B.Game.SetBusy(true); w.Seconds(0.1);
    }
    CHECK(w.Messages() == 0);
    w.B.Game.SetBusy(false);
    w.Seconds(5);
    CHECK(w.Messages() == 0);           // they may go to the PC now
    w.Seconds(10);
    CHECK(w.A.Messages.size() == 1 && w.B.Messages.size() == 1);
}

static void BetweenManyBattles()
{
    // In tall grass there are only a few seconds at a time, but they add up
    World w;
    w.Seconds(5);
    w.A.Deposit(w.A1);
    for (int i = 0; i < 12; i++)
    {
        w.B.Game.SetBusy(true); w.Seconds(20);
        w.B.Game.SetBusy(false); w.Seconds(4);
    }
    for (Player* p : {&w.A, &w.B}) CHECK(p->Shown.size() >= 2 && p->Shown.size() <= 4);
}

static void WhilePaused()
{
    // The friend still gets to know what is so
    {
        World w;
        w.Seconds(5);
        w.B.State = Player::Paused;
        w.B.Sent = 0;
        w.Seconds(60);
        CHECK(w.B.Sent >= 50 && w.B.Sent <= 62);
        w.A.Deposit(w.A1);
        w.Seconds(60);
        CHECK(w.A.Messages.size() == 1 && w.B.Messages.empty());
        w.B.State = Player::Runs;
        w.Seconds(20);
        CHECK(w.B.Messages.size() == 1);
    }
    // The instant between two events isn't any longer because of a pause
    {
        World w;
        w.Seconds(5);
        w.A.Game.SetBusy(true);
        w.A.Deposit(w.A1);
        w.Seconds(5);
        w.A.Game.SetBusy(false);
        w.Seconds(0.2);
        w.A.State = Player::Paused;
        w.Seconds(60);
        CHECK(w.Messages() == 0);
        w.A.State = Player::Runs;
        w.A.Game.SetBusy(true);
        w.A.Withdraw(w.A1);
        w.Seconds(5);
        w.A.Game.SetBusy(false);
        w.Seconds(60);
        CHECK(w.Messages() == 0);
    }
    // There is nothing to tell before anything was read
    {
        World w;
        w.A.State = Player::Paused;
        w.Seconds(5);
        CHECK(w.A.Sent == 0);
    }
}

static void OnlyPairsCount()
{
    World w;
    // No partner
    w.B.Deposit(w.B3);
    // One of them died, or its area is lost
    FakeMon dead = w.A2; dead.HP = 0;
    w.A.Game.PutBytes(w.A.Game.PartySlot(1), FakeGame::EncodeParty(dead));
    w.B.Deposit(w.B2);
    // One is in the graveyard
    FakeMon a = w.A1, b = w.B1;
    a.PID = 0xA10; b.PID = 0xB10; a.Met = b.Met = 40;
    w.A.Game.AddToParty(a); w.B.Game.PutInBox(14, 0, b);
    // One player has one in the party and one in the PC from there
    a.PID = 0xA11; b.PID = 0xB11; a.Met = b.Met = 41;
    w.A.Game.AddToParty(a); w.B.Game.AddToParty(b);
    b.PID = 0xB12;
    w.B.Game.PutInBox(0, 9, b);
    w.Seconds(700);
    CHECK(w.Messages() == 0);
}

static void NeedsNewsFromOneFriend()
{
    // The link is down, or the friend's game isn't running
    {
        World w;
        w.Unlink();
        w.A.Deposit(w.A1);
        w.Seconds(60);
        CHECK(w.Messages() == 0);
        w.B.SetTitleScreen(true);
        w.Linked = true;
        w.B.Sent = 0;
        w.Seconds(60);
        CHECK(w.Messages() == 0 && w.B.Sent == 0);
        w.B.SetTitleScreen(false);
        w.Seconds(15);
        CHECK(w.A.Messages.size() == 1 && w.B.Messages.size() == 1);
    }
    // It has to be split all the time, not whenever the link happens to be up
    {
        World w;
        w.Seconds(5);
        w.A.Deposit(w.A1);
        for (int i = 0; i < 10; i++) { w.Seconds(3); w.Unlink(); w.Seconds(10); w.Linked = true; }
        CHECK(w.Messages() == 0);
        w.Seconds(15);
        CHECK(w.Messages() == 2);
    }
    // Now and then something arrives late on a slow link
    {
        World w;
        w.Seconds(5);
        w.A.Deposit(w.A1);
        for (int i = 0; i < 5; i++) { w.Seconds(2); w.Unlink(); w.Seconds(2.5); w.Linked = true; }
        CHECK(w.Messages() == 2);
    }
    // What was said long ago may not be so any more
    {
        World w;
        w.Seconds(5);
        w.Unlink();
        w.A.Deposit(w.A1);
        w.Seconds(60);
        CHECK(w.Messages() == 0);
    }
    // A third player: there is no telling who is linked to whom
    {
        World w;
        w.A.Deposit(w.A1);
        std::vector<uint8_t> third = SoulLinkPC::ToBytes({});
        for (int i = 0; i < 3600; i++)
        {
            if (i % 60 == 0) for (Player* p : {&w.A, &w.B}) p->Rule.Receive(3, third.data(), (uint32_t)third.size(), *p);
            w.Frame();
        }
        CHECK(w.Messages() == 0);
        CHECK(w.A.Logs.size() == 1 && w.B.Logs.size() == 1);
        // They left
        w.Seconds(15);
        CHECK(w.Messages() == 2);
    }
    // The same friend, who got another number after linking up again
    {
        World w;
        w.Seconds(5);
        w.A.Deposit(w.A1);
        for (int i = 0; i < 1500; i++) { for (auto& p : w.Wire) if (p.From == 1) p.From = 3; w.Frame(); }
        CHECK(w.B.Messages.size() == 1);
    }
    // A new link, with the numbers the other way around, is a clean start
    {
        World w;
        w.Seconds(5);
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.A.Rule.NewLink(); w.B.Rule.NewLink();
        for (int i = 0; i < 1500; i++) { for (auto& p : w.Wire) p.From = 3 - p.From; w.Frame(); }
        CHECK(w.Messages() == 2);
        CHECK(w.A.Logs == w.A.Messages && w.B.Logs == w.B.Messages);     // so nothing about a third player
    }
    {
        World w;
        w.A.Deposit(w.A1);
        w.Seconds(3);
        w.Unlink();
        w.B.Deposit(w.B1);
        w.A.Rule.NewLink(); w.B.Rule.NewLink();
        std::vector<uint8_t> none = SoulLinkPC::ToBytes({});
        for (int i = 0; i < 20; i++) { w.A.Rule.Receive(2, none.data(), (uint32_t)none.size(), w.A); w.Seconds(1); }
        CHECK(w.Messages() == 0 && w.A.Logs.empty());
    }
}

static void OldNewsAfterAPause()
{
    World w;
    w.Seconds(5);
    w.B.State = Player::Hangs;
    w.A.Deposit(w.A1);
    w.Seconds(2);
    std::vector<uint8_t> old;
    for (int i = 0; i < 200; i++) { for (auto& p : w.Wire) if (p.To == 2) old = p.Data; w.Frame(); }
    w.A.Withdraw(w.A1);
    w.Seconds(600);
    w.A.Messages.clear();
    w.B.State = Player::Runs;
    // What had piled up comes in first
    for (int i = 0; i < 120; i++) { w.Wire.push_back({2, 1, old}); w.Frame(); }
    w.Seconds(60);
    CHECK(w.Messages() == 0);
}

static void AfterAReset()
{
    // It's another look at another save, so it's told again
    World w;
    w.A.Deposit(w.A1);
    w.Seconds(30);
    CHECK(w.Messages() == 2);
    w.B.SetTitleScreen(true);
    w.Seconds(10);
    w.B.SetTitleScreen(false);
    w.Seconds(15);
    CHECK(w.A.Messages.size() == 1 && w.B.Messages.size() == 2);
}

static void DamagedDataSaysNothing()
{
    World w;
    w.Seconds(5);
    w.A.Game.At(w.A.Game.BoxSlot(5, 5) + 40)[0] ^= 1;
    w.A.Deposit(w.A1);
    w.Seconds(2);
    w.A.Sent = 0;
    w.Seconds(60);
    CHECK(w.Messages() == 0 && w.A.Sent == 0 && w.A.Logs.size() <= 3);
    w.A.Game.At(w.A.Game.BoxSlot(5, 5) + 40)[0] ^= 1;
    w.Seconds(15);
    CHECK(w.Messages() == 2);
}

static void OnlyInTheSoulLinkGame()
{
    for (int i = 0; i < 2; i++)
    {
        World w;
        if (i == 0) w.A.Game.At(0x023DD300)[0] ^= 1;    // another version of the add-on
        else w.A.Game.Put(0x023DDF08, 0);               // none at all
        w.A.Deposit(w.A1);
        w.Seconds(60);
        CHECK(w.Messages() == 0 && w.A.Sent == 0 && w.A.Logs.size() <= 1);
        // Another game was opened
        w.A.Game.Boot();
        w.A.SetTitleScreen(true);
        w.Seconds(1);
        w.A.SetTitleScreen(false);
        w.Seconds(5);
        CHECK(w.A.Sent > 0);
    }
}

static void PacketsSurviveTheTrip()
{
    SoulLinkPC::News c, d;
    c.Certain = true;
    c.Where.Areas[1] = {Place::Party, "ABCDEFGHIJKLM"};
    c.Where.Areas[143] = {Place::Both, "X"};
    std::vector<uint8_t> bytes = SoulLinkPC::ToBytes(c);
    CHECK(bytes.size() == SoulLinkPC::kPacketSize && bytes.size() <= 2096);     // what the link can carry
    CHECK(SoulLinkPC::FromBytes(bytes.data(), (uint32_t)bytes.size(), d));
    CHECK(d.Certain);
    CHECK(d.Where.Areas[1].Where == Place::Party && d.Where.Areas[1].Name == "ABCDEFGHIJ");
    CHECK(d.Where.Areas[2].Where == Place::None && d.Where.Areas[2].Name.empty());
    CHECK(d.Where.Areas[143].Where == Place::Both && d.Where.Areas[143].Name == "X");
    c.Certain = false;
    std::vector<uint8_t> uncertain = SoulLinkPC::ToBytes(c);
    CHECK(SoulLinkPC::FromBytes(uncertain.data(), (uint32_t)uncertain.size(), d) && !d.Certain);

    for (uint32_t len : {0u, 3u, 4u, 8u, SoulLinkPC::kPacketSize - 1})
    {
        std::vector<uint8_t> part(bytes.begin(), bytes.begin() + len);
        CHECK(!SoulLinkPC::FromBytes(part.data(), len, d));
    }
    std::vector<uint8_t> bad = bytes;
    bad.push_back(0);
    CHECK(!SoulLinkPC::FromBytes(bad.data(), (uint32_t)bad.size(), d));
    for (int i = 0; i < 5; i++)                                                 // something else, or another version
    {
        bad = bytes; bad[i]++;
        CHECK(!SoulLinkPC::FromBytes(bad.data(), (uint32_t)bad.size(), d));
    }

    // Whatever arrives, only places and letters that make sense come out
    std::mt19937 rng(1);
    int accepted = 0;
    for (int i = 0; i < 20000; i++)
    {
        bad = bytes;
        bad[rng() % bad.size()] = (uint8_t)rng();
        SoulLinkPC::News r;
        if (!SoulLinkPC::FromBytes(bad.data(), (uint32_t)bad.size(), r)) continue;
        accepted++;
        bool good = true;
        for (auto& a : r.Where.Areas)
        {
            good = good && (int)a.Where <= (int)Place::Both && a.Name.size() <= 10;
            for (char ch : a.Name) good = good && ch >= ' ' && ch <= '~';
        }
        CHECK(good);
    }
    CHECK(accepted > 0);

    // And bad ones are ignored, with one line in the log
    World w;
    w.Seconds(5);
    size_t logs = w.B.Logs.size();
    bad = bytes; bad[4]++;
    for (int i = 0; i < 10; i++) w.B.Rule.Receive(1, bad.data(), (uint32_t)bad.size(), w.B);
    CHECK(w.B.Logs.size() == logs + 1);
}

// Anything at any time: what is told was so a moment ago, and in the end nothing
// that is split goes without a warning
static void AnythingGoes(uint32_t seed)
{
    std::mt19937 rng(seed);
    World w;
    Player* players[2] = {&w.A, &w.B};
    const FakeMon* mons[2][2] = {{&w.A1, &w.A2}, {&w.B1, &w.B2}};
    bool busy[2] = {};

    // What the emulators may think: the last places while the player was free,
    // with some room for when exactly they look
    int freeFrames[2] = {}, busyFrames[2] = {};
    bool maybe[2][2][2] = {};               // player, Pokemon, in the party
    uint64_t last[2][2][2] = {};
    auto split = [&](int i) { return players[0]->InParty(*mons[0][i]) != players[1]->InParty(*mons[1][i]); };
    auto frame = [&] {
        for (int p = 0; p < 2; p++)
        {
            bool runs = players[p]->State == Player::Runs;
            if (runs) freeFrames[p] = busy[p] ? 0 : freeFrames[p] + 1;
            if (runs) busyFrames[p] = busy[p] ? busyFrames[p] + 1 : 0;
            for (int i = 0; i < 2; i++)
            {
                bool inParty = players[p]->InParty(*mons[p][i]);
                if (runs && freeFrames[p] > 0) maybe[p][i][inParty] = true;
                if (runs && freeFrames[p] > 90) maybe[p][i][!inParty] = false;
                for (int k = 0; k < 2; k++) if (maybe[p][i][k]) last[p][i][k] = w.Now;
            }
        }
        size_t before[2] = {w.A.Shown.size(), w.B.Shown.size()};
        w.Frame();
        auto recent = [&](int p, int i, bool inParty) { return w.Now - last[p][i][inParty] < 8000; };
        for (int p = 0; p < 2; p++)
            for (size_t n = before[p]; n < players[p]->Shown.size(); n++)
            {
                CHECK(busyFrames[p] == 0 && busyFrames[1 - p] * 17 < 7000);
                for (int i = 0; i < 2; i++)
                    if (players[p]->Shown[n].Text.find(mons[p][i]->Name) != std::string::npos)
                        CHECK((recent(0, i, true) && recent(1, i, false)) || (recent(0, i, false) && recent(1, i, true)));
            }
    };

    for (int step = 0; step < 60; step++)
    {
        int n = rng() % 2;
        Player& p = *players[n];
        const FakeMon& m = *mons[n][rng() % 2];
        switch (rng() % 11)
        {
        case 0: case 1: case 2: p.InParty(m) ? p.Deposit(m) : p.Withdraw(m); break;
        case 3: p.Game.SetBusy(busy[n] = true); break;
        case 4: p.Game.SetBusy(busy[n] = false); break;
        case 5: if (w.Linked) w.Unlink(); else w.Linked = true; break;
        case 6:
            p.SetTitleScreen(true);
            for (int i = 0; i < 100; i++) frame();
            p.SetTitleScreen(false);
            break;
        case 7: p.Menu = !p.Menu; break;
        case 8: p.State = p.State == Player::Runs ? Player::Paused : Player::Runs; break;
        case 9: w.A.Rule.NewLink(); w.B.Rule.NewLink(); break;
        }
        for (int i = rng() % 900; i > 0; i--) frame();
    }

    w.Linked = true;
    for (int p = 0; p < 2; p++)
    {
        players[p]->Game.SetBusy(busy[p] = false);
        players[p]->Menu = false;
        players[p]->State = Player::Runs;
    }
    for (int i = 0; i < 1200; i++) frame();
    w.A.Messages.clear(); w.B.Messages.clear();
    for (int i = 0; i < 610 * 60; i++) frame();
    for (int p = 0; p < 2; p++)
        for (int i = 0; i < 2; i++)
        {
            int told = 0;
            for (auto& text : players[p]->Messages) told += text.find(mons[p][i]->Name) != std::string::npos;
            // Two if the reminder was just about to come
            CHECK(split(i) ? told == 1 || told == 2 : told == 0);
        }
}

int main(int argc, char** argv)
{
    if (argc == 3)
    {
        for (int seed = atoi(argv[1]); seed < atoi(argv[2]); seed++) AnythingGoes(seed);
        printf("%d checks, %d failed\n", Checks, Failures);
        return Failures != 0;
    }

    SaysNothingWhileTheyMatch();
    TellsBothWhenAPairIsSplit();
    DoesntNag();
    OneMessageForSeveralPairs();
    JoinsOneThatIsOnScreen();
    LongNamesFit();
    StaysLongEnoughToRead();
    InTime();
    NothingOutdatedOnScreen();
    NotWhileSomeoneIsAtThePC();
    Interrupted();
    EveryPairIsRemindedOf();
    IgnoresAMomentOfDifference();
    BothAtThePC();
    WaitsUntilThePlayerIsWalkingAround();
    BetweenManyBattles();
    WhilePaused();
    OnlyPairsCount();
    NeedsNewsFromOneFriend();
    OldNewsAfterAPause();
    AfterAReset();
    DamagedDataSaysNothing();
    OnlyInTheSoulLinkGame();
    PacketsSurviveTheTrip();
    for (uint32_t seed = 0; seed < 5; seed++) AnythingGoes(seed);
    printf("%d checks, %d failed\n", Checks, Failures);
    return Failures != 0;
}
