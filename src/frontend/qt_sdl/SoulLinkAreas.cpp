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

// Counters wrap in theory; the game treats 0 as newer than the highest value.
bool Newer(uint32_t a, uint32_t b)
{
    if (a == 0 && b == 0xFFFFFFFF) return true;
    if (a == 0xFFFFFFFF && b == 0) return false;
    return a > b;
}

// Reads one number in the given base and moves past it and one separator.
bool TakeNumber(const char*& p, int base, char separator, uint32_t& out)
{
    char* end;
    bool digit = (*p >= '0' && *p <= '9') || (base == 16 && *p >= 'A' && *p <= 'F');
    if (!digit) return false;
    unsigned long long value = strtoull(p, &end, base);
    if (value > 0xFFFFFFFFull || *end != separator) return false;
    out = (uint32_t)value;
    p = end + 1;
    return true;
}

bool TakeWord(const char*& p, const char* word)
{
    size_t len = strlen(word);
    if (strncmp(p, word, len) != 0) return false;
    p += len;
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

std::string SoulLinkAreas::Record::ToText() const
{
    char line[64];
    std::string text = kHeader;
    snprintf(line, sizeof(line), "\ntrainer %08X\n", (unsigned)Trainer);
    text += line;
    for (const auto& [area, counter] : Areas)
    {
        snprintf(line, sizeof(line), "area %d save %u\n", area, (unsigned)counter);
        text += line;
    }
    snprintf(line, sizeof(line), "end %u\n", (unsigned)Areas.size());
    text += line;
    return text;
}

bool SoulLinkAreas::Record::FromText(const std::string& input, Record& out)
{
    // Someone may have opened it in Notepad
    std::string text = input;
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());

    Record record;
    uint32_t area, counter, count;
    const char* p = text.c_str();
    if (!TakeWord(p, kHeader) || !TakeWord(p, "\ntrainer ") || !TakeNumber(p, 16, '\n', record.Trainer))
        return false;
    while (TakeWord(p, "area "))
    {
        if (!TakeNumber(p, 10, ' ', area) || !TakeWord(p, "save ") || !TakeNumber(p, 10, '\n', counter))
            return false;
        if (area < 1 || area > (uint32_t)kMaxArea || !record.Areas.emplace((int)area, counter).second)
            return false;
    }
    // The count shows that nothing is missing
    if (!TakeWord(p, "end ") || !TakeNumber(p, 10, '\n', count) || count != record.Areas.size())
        return false;

    out = record;
    return true;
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
        return Restore(ram, ramMask, SaveInMemory(ram, ramMask, savePtr), storage);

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
        return Commit(storage);
    return Event::None;
}

SoulLinkAreas::Event SoulLinkAreas::Restore(uint8_t* ram, uint32_t ramMask, const SaveID& id, Storage& storage)
{
    bool sameSave = id.Valid && id == Current && !Saving;
    CurPhase = Phase::Tracking;
    Current = id;
    Saving = false;
    StoredText.clear();
    RestoredCount = 0;

    std::string text;
    switch (storage.Read(text))
    {
    case Storage::ReadResult::Missing:
        // Changing the save folder restarts the game with the same save in a
        // new place, so the list has to come along
        if (!sameSave || Known.Areas.empty())
        {
            Known = Record();
            return Event::None;
        }
        text = Known.ToText();
        if (storage.Write(text)) StoredText = text;
        break;
    case Storage::ReadResult::Failed:
        // Leave the file alone rather than replace it with a shorter list
        Known = Record();
        CurPhase = Phase::Unsupported;
        return Event::ReadFailed;
    case Storage::ReadResult::Ok:
        StoredText = text;
        if (!Record::FromText(text, Known))
        {
            Known = Record();
            return Event::RecordDamaged;
        }
        break;
    }

    // Someone else's save, or a new game: nothing in the record applies
    if (!id.Valid || Known.Trainer != id.Trainer)
    {
        Known = Record();
        return Event::None;
    }

    for (const auto& [area, counter] : Known.Areas)
    {
        // Recorded after this copy of the save was made
        if (Newer(counter, id.Counter)) continue;
        // The save itself says whether the encounter there has been used
        if (!HasArea(ram, ramMask, kOwnUsed, area)) continue;
        if (HasArea(ram, ramMask, kOwnDead, area)) continue;

        // The same three changes the add-on makes when it marks an area
        ram[(kOwnDead + (area >> 3)) & ramMask] |= 1 << (area & 7);
        ram[kDeadCount & ramMask]++;
        uint8_t* total = &ram[kDeadTotal & ramMask];
        uint32_t value = Get16(total) + 1;
        total[0] = value & 0xFF;
        total[1] = (value >> 8) & 0xFF;
        RestoredCount++;
    }
    return RestoredCount ? Event::Restored : Event::None;
}

void SoulLinkAreas::TakeSnapshot(const uint8_t* ram, uint32_t ramMask)
{
    // Take the whole list as it is now, so that anything from an abandoned
    // later save or another game drops out.
    Snapshot = Record();
    Snapshot.Trainer = Current.Trainer;
    for (int area = 1; area <= kMaxArea; area++)
    {
        if (!HasArea(ram, ramMask, kOwnDead, area) || !HasArea(ram, ramMask, kOwnUsed, area)) continue;

        uint32_t counter = Current.Counter;
        auto known = Known.Areas.find(area);
        if (Known.Trainer == Current.Trainer && known != Known.Areas.end() && Newer(counter, known->second))
            counter = known->second;
        Snapshot.Areas[area] = counter;
    }
}

SoulLinkAreas::Event SoulLinkAreas::Commit(Storage& storage)
{
    Saving = false;
    Known = Snapshot;

    if (Known.Areas.empty() && StoredText.empty()) return Event::None;
    std::string text = Known.ToText();
    if (text == StoredText) return Event::None;
    if (!storage.Write(text)) return Event::WriteFailed;
    StoredText = text;
    return Event::None;
}
