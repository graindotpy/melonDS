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

// The soul link rule for the PC: if one of a linked pair is in the PC, the
// other has to be too.
//
// When the friend puts one in the PC, its partner here is moved there as well,
// as soon as this player is out of battle and menus. When the friend takes one
// out, a reminder says to take out its partner; that isn't done automatically,
// as the party may be full. If a move isn't possible or something looks wrong,
// there is only a reminder.
//
// The two emulators tell each other about once a second where each of their
// Pokemon is, by the area it was caught in, which is how the add-on pairs them.
// Nothing is sent about single moves, so nothing can get lost or be applied
// twice: each side compares where the pair is now with where the two last
// agreed it was, and from that knows who changed something. What they last
// agreed on is kept in a file beside the save, and goes with that save: after
// going back to an older save, what was agreed then counts.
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
        virtual bool BackupSave() = 0;      // false if it couldn't be made
        enum class ReadResult { Ok, Missing, Failed };  // Failed: it's there
        virtual ReadResult ReadRecord(std::string& text) = 0;
        virtual bool WriteRecord(const std::string& text) = 0;
        virtual void Message(const std::string& text) = 0;  // for the player
        virtual void Log(const std::string& text) = 0;
    };

    // Call once per emulated frame, between frames. ram is the DS main RAM,
    // mirrored by ramMask. partnerInGame is whether another player's game is
    // linked at all. Without autoMove there are only reminders.
    void Frame(uint8_t* ram, uint32_t ramMask, bool partnerInGame, bool autoMove, Host& host);

    // What another player's Host::Send sent. role is the player's number.
    void Receive(int role, const uint8_t* data, uint32_t len, Host& host);

    static constexpr int kAreas = SoulLinkPCGame::kMaxArea + 1;    // 0 is unused

    // Where the two last agreed a pair was
    enum class Base : uint8_t
    {
        Unknown,
        Out,        // not in the PC, or not a pair yet
        Boxed,
    };

    struct Agreement
    {
        Base Where = Base::Unknown;
        uint16_t Age = 0;           // goes up with each new agreement
        // We took ours out of the PC, and the friend's side hasn't heard yet.
        // If theirs turns out to be in, that isn't because of what we did, so
        // it's their turn to take one out.
        bool TookBack = false;

        bool operator==(const Agreement& o) const { return Where == o.Where && Age == o.Age && TookBack == o.TookBack; }
        bool operator!=(const Agreement& o) const { return !(*this == o); }
    };

    enum class Action
    {
        Nothing,
        BoxOurs,        // the friend put theirs in the PC
        TakeOursOut,    // the friend took theirs out
        WaitForFriend,  // it's the friend who has to do something
        Ask,            // they don't match, and there is no telling why
    };
    // Works out the same thing on both sides, seen from each side.
    static Action Decide(SoulLinkPCGame::Place ours, const Agreement& ourBase,
                         SoulLinkPCGame::Place theirs, const Agreement& theirBase);
    // What the two agree on now, or ours if they don't
    static Agreement Agree(SoulLinkPCGame::Place ours, const Agreement& ourBase,
                           SoulLinkPCGame::Place theirs, const Agreement& theirBase);

    // What each side sends
    struct Packet
    {
        uint32_t Session = 0;       // changes when the game is restarted
        uint32_t Seq = 0;           // counts the changes in what is sent
        // The friend's packet that was known when the places in this one were
        // looked at, and acted on
        uint32_t SeenSession = 0, SeenSeq = 0;
        uint32_t Trainer = 0;
        struct Area
        {
            SoulLinkPCGame::Place Where = SoulLinkPCGame::Place::None;
            Agreement Agreed;
            std::string Name;
        } Areas[kAreas];

        std::vector<uint8_t> ToBytes() const;
        static bool FromBytes(const uint8_t* data, uint32_t len, Packet& out);
    };
    static constexpr uint32_t kPacketSize = 28 + 13 * SoulLinkPCGame::kMaxArea;

    // The file beside the save
    struct Record
    {
        using Table = std::vector<Agreement>;       // kAreas of them

        uint32_t Trainer = 0, FriendTrainer = 0;
        std::map<uint32_t, Table> Saves;            // by the game's save count

        std::string ToText() const;
        static bool FromText(const std::string& text, Record& out);
    };
    static constexpr int kMaxSaves = 20;

private:
    using Place = SoulLinkPCGame::Place;

    // A reminder about one pair. What tells which one, so a new one starts over.
    struct Reminder
    {
        int What = 0;
        int Count = 0;
        uint64_t Next = 0;
    };

    void EndSession();
    bool Begin(const SoulLinkPCGame::Contents& now, Host& host);
    bool LoadRecord(const SoulLinkPCGame::Contents& now, Host& host);
    void NoteSaveCount(uint32_t saveCount, Host& host);
    void NotePlaces(const SoulLinkPCGame::Contents& now);
    void Scan(const SoulLinkPCGame::Memory& mem, bool autoMove, Host& host);
    void Compare(const SoulLinkPCGame::Memory& mem, const Packet& theirs, bool autoMove, Host& host);
    void BoxOurs(const SoulLinkPCGame::Memory& mem, int area, const Packet& theirs, bool autoMove, Host& host);
    void Remind(int area, int what, uint64_t delay, bool repeat, const std::string& text, Host& host);
    // The other player's last packet, if there's just one and it's recent
    const Packet* Friend(Host& host);
    void Send(Host& host);
    void StoreRecord(Host& host);
    void TellOnce(bool& told, const std::string& text, Host& host);

    uint64_t LastFrame = 0;

    // Since the game started, was reset, or a savestate was loaded
    bool Running = false;
    bool Unsupported = false;
    bool FromSavestate = false;
    uint32_t LastCount = 0;         // of the game's frames
    int FreeFrames = 0;
    uint64_t LastPause = 0;         // when it was last between two loops, or not free
    uint64_t NextScan = 0;
    uint64_t LinkBusySince = 0;     // 0 if it isn't
    uint64_t LinkedSince = 0;       // same
    bool ToldDamaged = false, ToldLinkBusy = false, ToldNoPackets = false, ToldThree = false, ToldNoPause = false;
    int RecordTries = 0;

    // Since it was first seen with a save loaded and nothing going on
    bool Started = false;
    bool Damaged = false;           // the last look at the game's data failed
    uint32_t Session = 0, Seq = 0;
    uint32_t SeenSession = 0, SeenSeq = 0;
    uint64_t NextSend = 0;
    SoulLinkPCGame::Contents Ours;
    Record::Table Agreed;
    bool ChangedSinceSave[kAreas] = {};
    uint32_t TookBackSeq[kAreas] = {};
    bool MovesFailed = false;
    uint64_t NextTry[kAreas] = {};
    Reminder Reminders[kAreas];
    uint64_t NextReminder = 0;

    Record Stored;
    std::string StoredText;
    bool KeepOffRecord = false;     // it's there, but can't be read
    uint64_t NextStore = 0;
    bool LoggedStore = false;

    struct Arrived
    {
        Packet Data;
        uint64_t At = 0;
    };
    std::map<int, Arrived> Others;  // by player number
    bool LoggedBadPacket = false;
};

#endif // SOULLINKPC_H
