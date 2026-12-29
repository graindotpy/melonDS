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

// Remembers failed soul link areas across restarts.
//
// The soul link add-on (ProjectPM-Addon-Patcher 1.1.0 on Project PM 0.4.7,
// English) keeps its list of dead areas in memory only. After a restart it
// rebuilds the list from the Pokemon in the graveyard boxes, so an area where
// the first encounter was defeated or fled from, with no Pokemon to show for
// it, is forgotten. Once both players have restarted, the partner can catch
// there again.
//
// This notes the list each time the game saves, in a small text file beside
// the save, and puts it back when that same save is loaded. So a restart never
// makes a difference, and going back to a backup brings back the list as it was
// in that backup. A save it has no note of is left as the add-on has it: a
// wrongly restored area would send living Pokemon to the graveyard.
//
// Only this player's own list is kept. The partner's comes from the partner's
// game once connected. Noting it here would be wrong if the partner quit
// without saving or went back to a backup: nothing in this save tells.
//
// No Qt, sockets or emulator types here, so it can be tested by itself.

#ifndef SOULLINKAREAS_H
#define SOULLINKAREAS_H

#include <array>
#include <cstdint>
#include <string>
#include <vector>

class SoulLinkAreas
{
public:
    // Where the record is kept. Read and Write are only called when the game
    // has just started and when it has just saved, and again if they fail.
    class Storage
    {
    public:
        enum class ReadResult { Missing, Ok, Failed };

        virtual ~Storage() = default;
        virtual ReadResult Read(std::string& text) = 0;
        virtual bool Write(const std::string& text) = 0;
    };

    enum class Event
    {
        None,
        Restored,       // GetRestoredCount() areas were put back
        RecordDamaged,  // some of the record made no sense and was skipped
        ReadFailed,     // the record is there but can't be read; still trying
        WriteFailed,    // still trying
    };

    // Call once per emulated frame, between frames. ram is the DS main RAM,
    // mirrored by ramMask. save is the cartridge's save memory.
    Event Frame(uint8_t* ram, uint32_t ramMask, const uint8_t* save, uint32_t saveLength, Storage& storage);

    // How many areas the last Restored event put back.
    int GetRestoredCount() const { return RestoredCount; }

    // One particular save, as the game itself has it in memory.
    struct SaveID
    {
        bool Valid = false;
        uint32_t Trainer = 0;       // public and secret trainer ID
        uint32_t Counter = 0;       // goes up with each save
        uint8_t Footer[20] = {};    // counters, sizes and checksum

        bool operator==(const SaveID& o) const;
        bool operator!=(const SaveID& o) const { return !(*this == o); }
    };

    // One bit per area, laid out as the add-on has it
    using List = std::array<uint8_t, 18>;

    // The list as it was in one save
    struct Entry
    {
        uint32_t Trainer = 0;
        uint32_t Counter = 0;
        uint32_t Checksum = 0;
        List Areas = {};

        bool IsFor(const SaveID& id) const;
        bool SameSave(const Entry& o) const;
    };
    // Oldest first
    using Record = std::vector<Entry>;

    static std::string ToText(const Record& record);
    // Gives whatever can be made sense of. False if that isn't everything.
    static bool FromText(const std::string& text, Record& out);

private:
    enum class Phase
    {
        Idle,           // the add-on isn't running (yet)
        Unsupported,    // something else is there; ignore it until a reset
        Settling,       // letting the add-on finish its own setup
        Tracking,
    };

    void Start(const SaveID& id);
    Event Read(uint8_t* ram, uint32_t ramMask, Storage& storage);
    // Notes the list as it is in the save being made...
    void TakeSnapshot(const uint8_t* ram, uint32_t ramMask);
    // ...and stores it once that save is on the cartridge.
    void Commit();
    Event Write(Storage& storage);

    Phase CurPhase = Phase::Idle;
    uint32_t LastTicks = 0;
    uint32_t LastSavePtr = 0;
    uint32_t PhaseTicks = 0;

    SaveID Current;             // the save in the game's memory
    bool Saving = false;        // it isn't on the cartridge yet
    Entry Snapshot;             // the list that belongs to it, while Saving

    SaveID Loaded;              // the save the game started from
    bool NeedsRead = false;     // Loaded's list hasn't been put back yet
    Record Unmerged;            // saves made until then, which lack that list

    Record Known;
    bool NeedsWrite = false;    // Known has something the file doesn't
    bool Failing = false;       // the last read or write went wrong
    uint32_t RetryTicks = 0;
    int RestoredCount = 0;
};

#endif // SOULLINKAREAS_H
