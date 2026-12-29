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

// Tells both players when a linked pair is split: one in a party, the other in
// the PC. They can go on like that, it's only a warning.
//
// The two emulators tell each other once a second where each of their Pokemon
// is, by the area it was caught in, which is how the soul link add-on pairs
// them. Each compares that with its own side. Nothing in the game or in a file
// is changed, and nothing goes wrong if some of it doesn't arrive.
//
// No Qt, sockets or emulator types here, so it can be tested by itself.

#ifndef SOULLINKPC_H
#define SOULLINKPC_H

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "SoulLinkPCGame.h"

class SoulLinkPC
{
public:
    // What the emulator does for this
    class Host
    {
    public:
        virtual ~Host() = default;
        virtual uint64_t NowMs() = 0;       // any clock that only goes forward
        virtual void Send(const uint8_t* data, uint32_t len) = 0;
        virtual bool CanShow() = 0;         // whether the player would see it now
        virtual void Show(const std::string& text) = 0;     // on screen, for 2.5 seconds
        virtual void Log(const std::string& text) = 0;
    };

    // Call once per emulated frame, between frames. ram is the DS main RAM,
    // mirrored by ramMask, or null if no game is running.
    void Frame(const uint8_t* ram, uint32_t ramMask, Host& host);
    // Call this now and then instead while the game is paused
    void Paused(Host& host);

    // What another player's Host::Send sent. role is the player's number.
    void Receive(int role, const uint8_t* data, uint32_t len, Host& host);
    // The link was set up again, so the players may have other numbers
    void NewLink();

    // What is sent
    struct News
    {
        SoulLinkPCGame::Contents Where;
        // The player has done nothing since that could have changed it. If not,
        // they may be at the PC right now.
        bool Certain = false;
    };
    static constexpr uint32_t kPacketSize = 8 + (1 + SoulLinkPCGame::kNameLength) * SoulLinkPCGame::kMaxArea;
    static std::vector<uint8_t> ToBytes(const News& news);
    static bool FromBytes(const uint8_t* data, uint32_t len, News& out);

private:
    void Look(const SoulLinkPCGame::Memory& mem, Host& host);
    void SendNews(Host& host);
    // The other player's last news, if there's just one and it's recent
    const News* Friend(Host& host);
    void Compare(const News& theirs, Host& host);
    void Show(Host& host);
    std::string Text() const;       // about the pairs in Telling

    enum class Version { Unchecked, Known, Unknown };
    Version Addon = Version::Unchecked;
    int FreeFrames = 0;
    uint64_t NextLook = 0, NextSend = 0;
    bool LoggedBadData = false, LoggedThree = false, LoggedBadPacket = false;

    bool Known = false;         // Ours is what the last look showed
    News Ours;
    struct Arrived
    {
        News Last;
        uint64_t At = 0;
    };
    std::map<int, Arrived> Others;      // by player number

    struct Pair
    {
        int Split = 0;          // for how many looks in a row
        bool Told = false;
        // As of the last look, if it's split
        bool OursInParty = false;
        std::string Ours, Theirs;
    };
    Pair Pairs[SoulLinkPCGame::kMaxArea + 1];
    bool Certain = false;       // whether both sides were, when they were compared
    int SplitPairs = 0;         // how many are split for long enough to tell

    std::vector<int> Telling;   // the areas of the pairs in the message on screen
    int TimesToShow = 0;
    uint64_t LastShow = 0, NextShow = 0, NextReminder = 0;
};

#endif // SOULLINKPC_H
