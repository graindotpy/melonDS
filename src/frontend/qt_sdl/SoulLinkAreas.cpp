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

#include "SoulLinkAreas.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace
{
// The add-on's code and data. They are the same in every ROM made with it.
constexpr uint32_t kCodeStart = 0x023DD240;
constexpr uint32_t kCodeEnd = 0x023DDF04;
constexpr uint32_t kCodeCRC = 0x9545F201;       // CRC-32 of the above

constexpr uint32_t kState = 0x023DDF08;
constexpr uint32_t kStateMagic = 0x534C4E4B;    // "KNLS"
constexpr uint32_t kStateVersion = 2;           // u16 at +4
constexpr uint32_t kDeadCount = kState + 0x06;  // u8
constexpr uint32_t kOwnDead = kState + 0x08;    // bit per area, 18 bytes
constexpr uint32_t kOwnUsed = kState + 0x2C;    // same; copied from the save
constexpr uint32_t kDeadTotal = kState + 0x54;  // u16

constexpr uint32_t kTicks = 0x023DDF68;         // u32, one per main loop
constexpr uint32_t kSavePtr = 0x023DDF6C;       // u32, 0 until set up

// Areas are met-location numbers. The add-on ignores anything above this.
constexpr int kMaxArea = 143;

// The add-on clears its lists in the first tick that sees the save, and we
// may be looking at it halfway through that tick.
constexpr uint32_t kSettleTicks = 2;
// On Windows a virus scanner or backup program may hold the file for a moment.
constexpr uint32_t kRetryTicks = 120;

// Far more saves than anyone keeps backups of
constexpr size_t kMaxEntries = 1000;

// Platinum's save starts with the block that holds the trainer, and that block
// ends with a footer. The cartridge has two copies, written in turn. The game
// keeps one in memory, and fills in its footer just before writing it out.
constexpr uint32_t kSaveInMemory = 0x14;        // from kSavePtr's target
constexpr uint32_t kSaveCopy2 = 0x40000;
constexpr uint32_t kBlockSize = 0xCF2C;
constexpr uint32_t kFooter = kBlockSize - 0x14;
constexpr uint32_t kFooterMagic = 0x20060623;
constexpr uint32_t kFooterSize = sizeof(SoulLinkAreas::SaveID::Footer);
constexpr uint32_t kTrainerID = 0x78;
static_assert(kFooter + kFooterSize == kBlockSize);

const char* const kHeader = "melonDS failed soul link areas 1";

uint32_t Get16(const uint8_t* p) { return p[0] | (p[1] << 8); }
uint32_t Get32(const uint8_t* p) { return Get16(p) | (Get16(p + 2) << 16); }

uint32_t CodeCRC(const uint8_t* ram, uint32_t mask)
{
    uint32_t crc = 0xFFFFFFFF;
    for (uint32_t addr = kCodeStart; addr < kCodeEnd; addr++)
    {
        crc ^= ram[addr & mask];
        for (int i = 0; i < 8; i++)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320 : 0);
    }
    return ~crc;
}

bool HasArea(const uint8_t* ram, uint32_t mask, uint32_t list, int area)
{
    return ram[(list + (area >> 3)) & mask] & (1 << (area & 7));
}

// Splits off the text up to the separator. False if there is no separator.
bool TakePart(std::string& text, char separator, std::string& out)
{
    size_t end = text.find(separator);
    if (end == std::string::npos) return false;
    out = text.substr(0, end);
    text.erase(0, end + 1);
    return true;
}

bool ToNumber(const std::string& text, int base, uint32_t max, uint32_t& out)
{
    const char* digits = (base == 16) ? "0123456789ABCDEF" : "0123456789";
    if (text.empty() || text.size() > 10 || text.find_first_not_of(digits) != std::string::npos)
        return false;
    unsigned long long value = strtoull(text.c_str(), nullptr, base);
    if (value > max) return false;
    out = (uint32_t)value;
    return true;
}

bool ParseEntry(const std::string& text, SoulLinkAreas::Entry& entry)
{
    std::string line = text + " ", part;
    if (!TakePart(line, ' ', part) || part != "save") return false;
    if (!TakePart(line, ' ', part) || !ToNumber(part, 16, 0xFFFFFFFF, entry.Trainer)) return false;
    if (!TakePart(line, ' ', part) || !ToNumber(part, 10, 0xFFFFFFFF, entry.Counter)) return false;
    if (!TakePart(line, ' ', part) || !ToNumber(part, 16, 0xFFFF, entry.Checksum)) return false;
    if (!TakePart(line, ' ', part) || part != "areas") return false;
    while (TakePart(line, ' ', part))
    {
        uint32_t area;
        if (!ToNumber(part, 10, kMaxArea, area) || area == 0) return false;
        entry.Areas[area >> 3] |= 1 << (area & 7);
    }
    return true;
}

// The save the game has in memory: the one it loaded, or last made. Going by
// the cartridge instead would be wrong after a save that was cut short, when
// the game goes back to the one before.
SoulLinkAreas::SaveID SaveInMemory(const uint8_t* ram, uint32_t mask, uint32_t savePtr)
{
    SoulLinkAreas::SaveID id;
    uint32_t start = (savePtr + kSaveInMemory) & mask;
    if ((savePtr >> 24) != 0x02 || start + kBlockSize > mask) return id;

    const uint8_t* footer = &ram[start + kFooter];
    if (Get32(footer + 8) != kBlockSize || Get32(footer + 12) != kFooterMagic || footer[16] != 0)
        return id;

    id.Valid = true;
    id.Trainer = Get32(&ram[start + kTrainerID]);
    id.Counter = Get32(footer + 4);
    memcpy(id.Footer, footer, kFooterSize);
    return id;
}

// The game writes the footer after everything else in the block.
bool OnCartridge(const SoulLinkAreas::SaveID& id, const uint8_t* save, uint32_t saveLength)
{
    for (uint32_t copy : {0u, kSaveCopy2})
    {
        if (save && copy + kBlockSize <= saveLength && memcmp(save + copy + kFooter, id.Footer, kFooterSize) == 0)
            return true;
    }
    return false;
}
}

bool SoulLinkAreas::SaveID::operator==(const SaveID& o) const
{
    // The trainer can't change without a new game, which clears the footer
    return Valid == o.Valid && memcmp(Footer, o.Footer, sizeof(Footer)) == 0;
}

bool SoulLinkAreas::Entry::IsFor(const SaveID& id) const
{
    return id.Valid && Trainer == id.Trainer && Counter == id.Counter && Checksum == Get16(id.Footer + 18);
}

bool SoulLinkAreas::Entry::SameSave(const Entry& o) const
{
    return Trainer == o.Trainer && Counter == o.Counter && Checksum == o.Checksum;
}

// A line for each save: "save <trainer> <number> <checksum> areas 5 20 31"
std::string SoulLinkAreas::ToText(const Record& record)
{
    std::string text = std::string(kHeader) + "\n";
    for (const Entry& entry : record)
    {
        char start[64];
        snprintf(start, sizeof(start), "save %08X %u %04X areas", (unsigned)entry.Trainer,
            (unsigned)entry.Counter, (unsigned)entry.Checksum);
        text += start;
        for (int area = 1; area <= kMaxArea; area++)
            if (entry.Areas[area >> 3] & (1 << (area & 7)))
                text += " " + std::to_string(area);
        text += "\n";
    }
    return text + "end " + std::to_string(record.size()) + "\n";
}

bool SoulLinkAreas::FromText(const std::string& input, Record& out)
{
    // Someone may have saved it in Notepad, which can add a mark at the start
    std::string text = input;
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);

    out.clear();
    bool good = true;
    bool ended = false;
    size_t pos = 0;
    for (size_t end; (end = text.find('\n', pos)) != std::string::npos; pos = end + 1)
    {
        std::string line = text.substr(pos, end - pos);
        if (pos == 0)
        {
            good = (line == kHeader);
            continue;
        }
        // The last line shows that nothing is missing
        if (ended) good = false;
        ended = (line == "end " + std::to_string(out.size()));
        if (ended) continue;

        Entry entry;
        if (ParseEntry(line, entry))
            out.push_back(entry);
        else
            good = false;
    }
    return good && ended && pos == text.size();
}

SoulLinkAreas::Event SoulLinkAreas::Frame(uint8_t* ram, uint32_t ramMask, const uint8_t* save, uint32_t saveLength, Storage& storage)
{
    const uint8_t* state = &ram[kState & ramMask];
    if (Get32(state) != kStateMagic || Get16(state + 4) != kStateVersion)
    {
        CurPhase = Phase::Idle;
        return Event::None;
    }

    // A restart loads a fresh copy of the add-on, which starts counting again.
    // It also starts over if the save moves in memory.
    uint32_t ticks = Get32(&ram[kTicks & ramMask]);
    uint32_t savePtr = Get32(&ram[kSavePtr & ramMask]);
    if (ticks < LastTicks || savePtr != LastSavePtr)
        CurPhase = Phase::Idle;
    LastTicks = ticks;
    LastSavePtr = savePtr;
    if (savePtr == 0) return Event::None;

    switch (CurPhase)
    {
    case Phase::Idle:
        PhaseTicks = ticks;
        CurPhase = (CodeCRC(ram, ramMask) == kCodeCRC) ? Phase::Settling : Phase::Unsupported;
        return Event::None;

    case Phase::Unsupported:
        return Event::None;

    case Phase::Settling:
        if (ticks - PhaseTicks < kSettleTicks) return Event::None;
        Start(SaveInMemory(ram, ramMask, savePtr));
        return Read(ram, ramMask, storage);

    case Phase::Tracking:
        break;
    }

    SaveID id = SaveInMemory(ram, ramMask, savePtr);
    if (id != Current)
    {
        // Writing a save takes the game many frames. If this one is on the
        // cartridge already, a savestate was loaded.
        if (id.Valid && OnCartridge(id, save, saveLength))
        {
            CurPhase = Phase::Idle;
            return Event::None;
        }

        Current = id;
        Saving = id.Valid;
        if (Saving) TakeSnapshot(ram, ramMask);
        return Event::None;
    }
    if (Saving && OnCartridge(id, save, saveLength))
        Commit();
    if (Failing && ticks - RetryTicks < kRetryTicks) return Event::None;
    // Writing before the file has been read would lose what's in it
    if (NeedsRead) return Read(ram, ramMask, storage);
    if (NeedsWrite) return Write(storage);
    return Event::None;
}

void SoulLinkAreas::Start(const SaveID& id)
{
    // Keep what we know from before the restart, in case the save has moved to
    // another folder or the file couldn't be read or written. Notes only ever
    // apply to their own save, so there is no harm in having too many.
    Known.insert(Known.end(), Unmerged.begin(), Unmerged.end());
    Unmerged.clear();
    if (!id.Valid || !Current.Valid || id.Trainer != Current.Trainer)
        Known.clear();

    CurPhase = Phase::Tracking;
    Loaded = Current = id;
    Saving = false;
    NeedsRead = true;
    NeedsWrite = false;
    Failing = false;
}

SoulLinkAreas::Event SoulLinkAreas::Read(uint8_t* ram, uint32_t ramMask, Storage& storage)
{
    std::string text;
    Storage::ReadResult result = storage.Read(text);
    if (result == Storage::ReadResult::Failed)
    {
        bool first = !Failing;
        Failing = true;
        RetryTicks = LastTicks;
        return first ? Event::ReadFailed : Event::None;
    }
    Failing = false;
    NeedsRead = false;

    Record record;
    bool damaged = (result == Storage::ReadResult::Ok) && !FromText(text, record);
    auto add = [&](const Entry& entry)
    {
        // A save with nothing to restore needs no note
        if (entry.Areas == List()) return;
        if (std::any_of(record.begin(), record.end(), [&](const Entry& e) { return e.SameSave(entry); })) return;
        record.push_back(entry);
        NeedsWrite = true;
    };
    for (const Entry& entry : Known) add(entry);

    List areas = {};
    for (const Entry& entry : record)
    {
        if (!entry.IsFor(Loaded)) continue;
        for (size_t i = 0; i < areas.size(); i++) areas[i] |= entry.Areas[i];
    }

    // If reading took a few tries, the game may have saved in the meantime
    for (size_t i = 0; i < areas.size(); i++) Snapshot.Areas[i] |= areas[i];
    for (Entry& entry : Unmerged)
    {
        for (size_t i = 0; i < areas.size(); i++) entry.Areas[i] |= areas[i];
        add(entry);
    }
    Unmerged.clear();
    Known = std::move(record);

    RestoredCount = 0;
    for (int area = 1; area <= kMaxArea; area++)
    {
        int byte = area >> 3, bit = 1 << (area & 7);
        if (!(areas[byte] & bit) || HasArea(ram, ramMask, kOwnDead, area)) continue;

        // The same three changes the add-on makes when it marks an area
        ram[(kOwnDead + byte) & ramMask] |= bit;
        ram[kDeadCount & ramMask]++;
        uint8_t* total = &ram[kDeadTotal & ramMask];
        uint32_t value = Get16(total) + 1;
        total[0] = value & 0xFF;
        total[1] = (value >> 8) & 0xFF;
        RestoredCount++;
    }
    if (damaged) return Event::RecordDamaged;
    return RestoredCount ? Event::Restored : Event::None;
}

void SoulLinkAreas::TakeSnapshot(const uint8_t* ram, uint32_t ramMask)
{
    Snapshot = Entry();
    Snapshot.Trainer = Current.Trainer;
    Snapshot.Counter = Current.Counter;
    Snapshot.Checksum = Get16(Current.Footer + 18);
    // An area can't have failed without its encounter being used
    for (int i = 0; i < (int)Snapshot.Areas.size(); i++)
        Snapshot.Areas[i] = ram[(kOwnDead + i) & ramMask] & ram[(kOwnUsed + i) & ramMask];
    Snapshot.Areas[0] &= 0xFE;      // there is no area 0
}

void SoulLinkAreas::Commit()
{
    Saving = false;
    if (NeedsRead)
    {
        Unmerged.push_back(Snapshot);
        return;
    }

    // The very same save can be made twice, by way of a savestate
    auto old = std::remove_if(Known.begin(), Known.end(), [&](const Entry& e) { return e.SameSave(Snapshot); });
    if (old != Known.end())
    {
        Known.erase(old, Known.end());
        NeedsWrite = true;
    }

    // A save with nothing to restore needs no note
    if (Snapshot.Areas == List()) return;
    Known.push_back(Snapshot);
    if (Known.size() > kMaxEntries)
        Known.erase(Known.begin(), Known.end() - kMaxEntries);
    NeedsWrite = true;
}

SoulLinkAreas::Event SoulLinkAreas::Write(Storage& storage)
{
    if (storage.Write(ToText(Known)))
    {
        NeedsWrite = false;
        Failing = false;
        return Event::None;
    }
    bool first = !Failing;
    Failing = true;
    RetryTicks = LastTicks;
    return first ? Event::WriteFailed : Event::None;
}
