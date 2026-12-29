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

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "SoulLinkPC.h"

using namespace SoulLinkPCGame;

namespace
{
// How long the player has to be free before anything is read or changed. The
// game looks idle for a moment between two events.
constexpr int kSettleFrames = 45;
constexpr uint64_t kScanInterval = 500;
constexpr uint64_t kSendInterval = 1000;
// A packet older than this says nothing about now
constexpr uint64_t kFresh = 5000;

constexpr uint64_t kReminderDelay = 3000;       // it may just be out of step
constexpr uint64_t kReminderInterval = 120000;
constexpr uint64_t kReminderGap = 8000;         // between any two
constexpr uint64_t kTryAgain = 5000;
constexpr uint64_t kTryBackupAgain = 60000;
constexpr uint64_t kLinkBusyLimit = 180000;
constexpr uint64_t kNoPacketsLimit = 600000;
constexpr uint64_t kNoPauseLimit = 20000;

// If the emulator hasn't run for this long, packets have piled up, and the
// first ones to come in are old
constexpr uint64_t kPaused = 1000;
constexpr uint64_t kCatchUp = 3000;

constexpr int kMaxRecordTries = 20;             // one with each scan
constexpr uint64_t kStoreAgain = 30000;

// The game counts one at most in a frame. A larger step means a savestate was
// loaded.
constexpr uint32_t kMaxStep = 4;

constexpr uint8_t kPacketMagic[4] = {'S', 'L', 'P', 'C'};
constexpr uint8_t kPacketVersion = 1;
constexpr uint32_t kPacketHeader = 28;
constexpr uint32_t kPacketArea = 13;
constexpr int kNameLength = 10;
static_assert(SoulLinkPC::kPacketSize == kPacketHeader + kPacketArea * kMaxArea);

const char* const kRecordHeader = "melonDS soul link PC rule 1\n";

void Put16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
void Put32(uint8_t* p, uint32_t v) { Put16(p, v); Put16(p + 2, v >> 16); }
uint32_t Get16(const uint8_t* p) { return p[0] | (p[1] << 8); }
uint32_t Get32(const uint8_t* p) { return Get16(p) | (Get16(p + 2) << 16); }

bool TakeWord(const char*& p, const char* word)
{
    size_t len = strlen(word);
    if (strncmp(p, word, len) != 0) return false;
    p += len;
    return true;
}

// Reads one number and moves past it
bool TakeNumber(const char*& p, int base, uint32_t max, uint32_t& out)
{
    if (!(*p >= '0' && *p <= '9') && !(base == 16 && *p >= 'A' && *p <= 'F')) return false;
    char* end;
    unsigned long long value = strtoull(p, &end, base);
    if (value > max) return false;
    out = (uint32_t)value;
    p = end;
    return true;
}

std::string Or(const std::string& name, const char* other)
{
    return name.empty() ? other : name;
}
}

// Both sides run this with the same four facts. They may briefly have different
// ones, while news is on its way, but then act on the same.
SoulLinkPC::Action SoulLinkPC::Decide(Place ours, const Agreement& ourBase, Place theirs, const Agreement& theirBase)
{
    bool weBoxed = ours == Place::Box && theirs == Place::Party;
    bool theyBoxed = ours == Place::Party && theirs == Place::Box;
    if (!weBoxed && !theyBoxed) return Action::Nothing;
    if (ourBase.Where == Base::Unknown || theirBase.Where == Base::Unknown) return Action::Ask;

    // Normally both remember the same, and the one who isn't there any more
    // has moved. If not, one side went back to an older save or missed the
    // last agreement, and it's up to them to follow the other.
    bool wasBoxed;
    if (ourBase.Where == theirBase.Where) wasBoxed = ourBase.Where == Base::Boxed;
    else if (ourBase.Age == theirBase.Age) return Action::Ask;
    else wasBoxed = (ourBase.Age > theirBase.Age) == theyBoxed;

    if (wasBoxed) return weBoxed ? Action::TakeOursOut : Action::WaitForFriend;
    return weBoxed ? Action::WaitForFriend : Action::BoxOurs;
}

SoulLinkPC::Agreement SoulLinkPC::Agree(Place ours, const Agreement& ourBase, Place theirs, const Agreement& theirBase)
{
    Agreement next = ourBase;
    if (ours == Place::Box && theirs == Place::Box)
        next.Where = Base::Boxed;
    else if (ours == Place::Party && theirs == Place::Party)
        next.Where = Base::Out;
    else if (theirs == Place::Box && ourBase.TookBack)
        next.Where = Base::Boxed;   // as if they were in the PC together
    else
    {
        if ((ours == Place::None || theirs == Place::None) && ourBase.Where == Base::Unknown)
        {
            // Not a pair yet, unless the friend's side remembers one
            next.Where = theirBase.Where == Base::Unknown ? Base::Out : theirBase.Where;
            next.Age = theirBase.Age;
        }
        return next;
    }

    bool oursIsThis = ourBase.Where == next.Where, theirsIsThis = theirBase.Where == next.Where;
    uint16_t newest = std::max(ourBase.Age, theirBase.Age);
    if ((oursIsThis && theirsIsThis) || (oursIsThis && ourBase.Age > theirBase.Age) || (theirsIsThis && theirBase.Age > ourBase.Age))
        next.Age = newest;      // one of us is just catching up
    else
        next.Age = newest < 0xFFFF ? newest + 1 : newest;
    return next;
}

std::vector<uint8_t> SoulLinkPC::Packet::ToBytes() const
{
    std::vector<uint8_t> out(kPacketSize);
    memcpy(&out[0], kPacketMagic, 4);
    out[4] = kPacketVersion;
    Put32(&out[8], Session);
    Put32(&out[12], Seq);
    Put32(&out[16], SeenSession);
    Put32(&out[20], SeenSeq);
    Put32(&out[24], Trainer);
    for (int i = 1; i < kAreas; i++)
    {
        const Area& area = Areas[i];
        uint8_t* p = &out[kPacketHeader + (i - 1) * kPacketArea];
        p[0] = (uint8_t)((int)area.Where | ((int)area.Agreed.Where << 4));
        Put16(p + 1, area.Agreed.Age);
        memcpy(p + 3, area.Name.data(), std::min<size_t>(area.Name.size(), kNameLength));
    }
    return out;
}

bool SoulLinkPC::Packet::FromBytes(const uint8_t* data, uint32_t len, Packet& out)
{
    if (len != kPacketSize || memcmp(data, kPacketMagic, 4) != 0 || data[4] != kPacketVersion) return false;

    Packet packet;
    packet.Session = Get32(data + 8);
    packet.Seq = Get32(data + 12);
    packet.SeenSession = Get32(data + 16);
    packet.SeenSeq = Get32(data + 20);
    packet.Trainer = Get32(data + 24);
    for (int i = 1; i < kAreas; i++)
    {
        const uint8_t* p = data + kPacketHeader + (i - 1) * kPacketArea;
        if ((p[0] & 0xF) > (int)Place::Several || (p[0] >> 4) > (int)Base::Boxed) return false;
        Area& area = packet.Areas[i];
        area.Where = (Place)(p[0] & 0xF);
        area.Agreed.Where = (Base)(p[0] >> 4);
        area.Agreed.Age = (uint16_t)Get16(p + 1);
        for (int c = 0; c < kNameLength && p[3 + c] != 0; c++)
        {
            if (p[3 + c] < ' ' || p[3 + c] > '~') return false;
            area.Name += (char)p[3 + c];
        }
    }
    out = std::move(packet);
    return true;
}

// One letter and a number for each area: unknown, out or boxed, and the age.
// Capitals mean TookBack.
std::string SoulLinkPC::Record::ToText() const
{
    char line[64];
    std::string text = kRecordHeader;
    snprintf(line, sizeof(line), "trainer %08X friend %08X\n", (unsigned)Trainer, (unsigned)FriendTrainer);
    text += line;
    for (const auto& [count, table] : Saves)
    {
        snprintf(line, sizeof(line), "save %u", (unsigned)count);
        text += line;
        for (int i = 1; i < kAreas; i++)
        {
            snprintf(line, sizeof(line), " %c%u", (table[i].TookBack ? "UOB" : "uob")[(int)table[i].Where], table[i].Age);
            text += line;
        }
        text += '\n';
    }
    snprintf(line, sizeof(line), "end %u\n", (unsigned)Saves.size());
    text += line;
    return text;
}

bool SoulLinkPC::Record::FromText(const std::string& input, Record& out)
{
    std::string text = input;
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());

    Record record;
    const char* p = text.c_str();
    if (!TakeWord(p, kRecordHeader)
        || !TakeWord(p, "trainer ") || !TakeNumber(p, 16, 0xFFFFFFFF, record.Trainer)
        || !TakeWord(p, " friend ") || !TakeNumber(p, 16, 0xFFFFFFFF, record.FriendTrainer)
        || !TakeWord(p, "\n"))
        return false;

    uint32_t number;
    while (TakeWord(p, "save "))
    {
        if (!TakeNumber(p, 10, 0xFFFFFFFF, number) || record.Saves.count(number)) return false;
        Table& table = record.Saves[number];
        table.resize(kAreas);
        for (int i = 1; i < kAreas; i++)
        {
            static const char letters[] = "uobUOB";
            const char* letter;
            if (!TakeWord(p, " ") || !*p || !(letter = strchr(letters, *p))) return false;
            p++;
            table[i].Where = (Base)((letter - letters) % 3);
            table[i].TookBack = letter - letters >= 3;
            if (!TakeNumber(p, 10, 0xFFFF, number)) return false;
            table[i].Age = (uint16_t)number;
        }
        if (!TakeWord(p, "\n")) return false;
    }
    // The count shows that nothing is missing
    if (!TakeWord(p, "end ") || !TakeNumber(p, 10, 0xFFFFFFFF, number) || number != record.Saves.size() || !TakeWord(p, "\n"))
        return false;

    out = std::move(record);
    return true;
}

void SoulLinkPC::Receive(int role, const uint8_t* data, uint32_t len, Host& host)
{
    Packet packet;
    if (!Packet::FromBytes(data, len, packet))
    {
        if (!LoggedBadPacket)
            host.Log("ignored a packet from player " + std::to_string(role) + " of " + std::to_string(len) + " bytes");
        LoggedBadPacket = true;
        if (len >= 5 && memcmp(data, kPacketMagic, 4) == 0 && data[4] != kPacketVersion && Running)
            TellOnce(ToldNoPackets, "you and your friend have different versions of melonDS, so nothing will be moved to the PC. Do you both have the same version?", host);
        return;
    }
    Arrived& other = Others[role];
    other.Data = std::move(packet);
    other.At = host.NowMs();
}

void SoulLinkPC::Frame(uint8_t* ram, uint32_t ramMask, bool partnerInGame, bool autoMove, Host& host)
{
    Memory mem(ram, ramMask);
    uint64_t now = host.NowMs();
    bool paused = LastFrame && now - LastFrame > kPaused;

    if (!IsRunning(mem, false))
    {
        EndSession();
        return;
    }
    Activity activity = GetActivity(mem);
    uint32_t count = FrameCount(mem);
    if (Running && (count < LastCount || count - LastCount > kMaxStep))
        EndSession();
    LastCount = count;
    if (!Running)
    {
        Running = true;
        Unsupported = !IsRunning(mem, true);
        // The game itself always begins at the title screen
        FromSavestate = activity != Activity::NoSave;
        LastPause = now;
        host.Log(Unsupported ? "unknown version of the soul link add-on, doing nothing"
                 : FromSavestate ? "savestate loaded" : "soul link game started");
    }
    if (Unsupported) return;

    LastFrame = now;
    if (paused) NextScan = now + kCatchUp;

    if (!partnerInGame) LinkedSince = 0;
    else if (!LinkedSince) LinkedSince = now;
    if (Started && Others.empty() && LinkedSince && now - LinkedSince > kNoPacketsLimit)
        TellOnce(ToldNoPackets, "nothing has come in about your friend's PC, so nothing will be moved. If they are playing, check that you both have the same version of melonDS.", host);

    // What is agreed goes with the save, so it has to be noted right when the
    // game saves. The player may be gone a moment later.
    if (Started && activity != Activity::NoSave && SaveCount(mem) != Ours.SaveCount)
    {
        Contents saved;
        std::string problem;
        if (Read(mem, saved, problem) && saved.Trainer == Ours.Trainer)
        {
            NotePlaces(saved);
            NoteSaveCount(saved.SaveCount, host);
        }
    }

    FreeFrames = activity == Activity::Free ? std::min(FreeFrames + 1, kSettleFrames) : 0;
    if (activity != Activity::LinkBusy) LinkBusySince = 0;
    else if (!LinkBusySince) LinkBusySince = now;
    else if (now - LinkBusySince > kLinkBusyLimit)
        TellOnce(ToldLinkBusy, "the PC rule is waiting for the multiplayer part of the game to finish something.", host);

    if (activity != Activity::Free || IsBetweenLoops(mem)) LastPause = now;
    else if (now - LastPause > kNoPauseLimit)
        TellOnce(ToldNoPause, "the PC rule can't look at your party and PC while the game runs like this. If its 60 FPS option is on, turn it off.", host);

    if (FreeFrames >= kSettleFrames && now >= NextScan && IsBetweenLoops(mem))
    {
        NextScan = now + kScanInterval;
        Scan(mem, autoMove, host);
    }
    if (Started && !Damaged && now >= NextSend)
    {
        NextSend = now + kSendInterval;
        Send(host);
    }
}

void SoulLinkPC::EndSession()
{
    if (Running) *this = SoulLinkPC();
}

// Reads the record. False if that should be tried again in a while.
bool SoulLinkPC::LoadRecord(const Contents& now, Host& host)
{
    Stored = Record();
    StoredText.clear();
    KeepOffRecord = false;

    std::string text;
    Host::ReadResult result = host.ReadRecord(text);
    if (result == Host::ReadResult::Failed)
    {
        // Something else may have the file open for a moment
        if (++RecordTries < kMaxRecordTries) return false;
        host.Log("couldn't read the record, going on without it");
        KeepOffRecord = true;
    }
    else if (result == Host::ReadResult::Ok)
    {
        if (!Record::FromText(text, Stored))
            host.Log("the record is damaged, starting a new one");
        else if (Stored.Trainer != now.Trainer)
            host.Log("the record is from another game, starting a new one");
        else
            StoredText = text;
    }
    if (StoredText.empty()) Stored = Record();
    Stored.Trainer = now.Trainer;
    return true;
}

bool SoulLinkPC::Begin(const Contents& now, Host& host)
{
    Started = false;
    if (!LoadRecord(now, host)) return false;
    Started = true;
    Session = (uint32_t)host.NowMs();
    Seq = 1;
    NextSend = 0;
    Ours = now;
    Others.clear();     // if we both restarted, theirs is from before that too
    SeenSession = SeenSeq = 0;
    std::fill(std::begin(TookBackSeq), std::end(TookBackSeq), 0);
    std::fill(std::begin(NextTry), std::end(NextTry), 0);
    std::fill(std::begin(Reminders), std::end(Reminders), Reminder());

    // There is no telling what was agreed when a savestate was made. It isn't
    // what goes with the save either, so that is left as it is.
    auto found = Stored.Saves.find(now.SaveCount);
    bool known = found != Stored.Saves.end() && !FromSavestate;
    Agreed = known ? found->second : Record::Table(kAreas);
    std::fill(std::begin(ChangedSinceSave), std::end(ChangedSinceSave), FromSavestate);
    host.Log("save " + std::to_string(now.SaveCount) + " loaded, " + (known ? "with" : "without") + " a record");
    return true;
}

// The save count goes up when the game starts to save, and back down if that
// fails.
void SoulLinkPC::NoteSaveCount(uint32_t saveCount, Host& host)
{
    bool saving = saveCount > Ours.SaveCount;
    Ours.SaveCount = saveCount;
    if (saving)
    {
        // Anything from here on is from a time that was undone
        Stored.Saves.erase(Stored.Saves.lower_bound(saveCount), Stored.Saves.end());
        Stored.Saves[saveCount] = Agreed;
        while (Stored.Saves.size() > (size_t)kMaxSaves) Stored.Saves.erase(Stored.Saves.begin());
    }
    std::fill(std::begin(ChangedSinceSave), std::end(ChangedSinceSave), !saving);
    StoreRecord(host);
}

void SoulLinkPC::StoreRecord(Host& host)
{
    if (Stored.FriendTrainer == 0 || KeepOffRecord) return;     // nothing to remember yet
    uint64_t now = host.NowMs();
    if (now < NextStore) return;
    std::string text = Stored.ToText();
    if (text == StoredText) return;
    if (host.WriteRecord(text))
    {
        StoredText = text;
        return;
    }
    NextStore = now + kStoreAgain;
    if (!LoggedStore) host.Log("couldn't write the record, trying again every now and then");
    LoggedStore = true;
}

void SoulLinkPC::NotePlaces(const Contents& now)
{
    bool changed = false;
    for (int i = 1; i < kAreas; i++)
    {
        const AreaMon& before = Ours.Areas[i];
        const AreaMon& after = now.Areas[i];
        if (after.Where != before.Where)
        {
            changed = true;
            ChangedSinceSave[i] = true;
            if (before.Where == Place::Box)
            {
                Agreed[i].TookBack = true;
                TookBackSeq[i] = Seq + 1;
            }
        }
        if (after.Name != before.Name) changed = true;
    }
    uint32_t saveCount = Ours.SaveCount;    // for NoteSaveCount
    Ours = now;
    Ours.SaveCount = saveCount;
    if (changed)
    {
        Seq++;
        NextSend = 0;
    }
}

void SoulLinkPC::Scan(const Memory& mem, bool autoMove, Host& host)
{
    Contents now;
    std::string problem;
    Damaged = !Read(mem, now, problem);
    if (Damaged)
    {
        if (!ToldDamaged) host.Log("not touching anything, bad data: " + problem);
        TellOnce(ToldDamaged, "something in this game's party or PC doesn't look right, so nothing will be moved. Keep linked Pokemon together by hand.", host);
        return;
    }

    if ((!Started || now.Trainer != Ours.Trainer) && !Begin(now, host)) return;
    NotePlaces(now);

    if (const Packet* theirs = Friend(host))
    {
        Compare(mem, *theirs, autoMove, host);
        SeenSession = theirs->Session;
        SeenSeq = theirs->Seq;
    }
    StoreRecord(host);
}

const SoulLinkPC::Packet* SoulLinkPC::Friend(Host& host)
{
    const Arrived* only = nullptr;
    for (const auto& [role, other] : Others)
    {
        if (host.NowMs() - other.At > kFresh) continue;
        // The same game with another number is a friend who linked up again
        if (only && only->Data.Trainer != other.Data.Trainer)
        {
            TellOnce(ToldThree, "the PC rule only works with two players, so nothing will be moved.", host);
            return nullptr;
        }
        if (!only || other.At >= only->At) only = &other;
    }
    return only ? &only->Data : nullptr;
}

void SoulLinkPC::Compare(const Memory& mem, const Packet& theirs, bool autoMove, Host& host)
{
    if (theirs.Trainer != Stored.FriendTrainer)
    {
        if (Stored.FriendTrainer != 0)
        {
            // Not the game we had agreed anything with
            host.Log("this is a different friend, or they started over");
            Agreed = Record::Table(kAreas);
            Stored.Saves.clear();
        }
        Stored.FriendTrainer = theirs.Trainer;
    }

    bool news = false;
    for (int i = 1; i < kAreas; i++)
    {
        const Packet::Area& area = theirs.Areas[i];
        Agreement next = Agree(Ours.Areas[i].Where, Agreed[i], area.Where, area.Agreed);
        if (next != Agreed[i])
        {
            Agreed[i] = next;
            news = true;
        }
        // They know by now. If theirs goes in later, that's new.
        if (theirs.SeenSession == Session && theirs.SeenSeq >= TookBackSeq[i])
            Agreed[i].TookBack = false;
        // Ours is where it was at the last save, so this goes for that save too
        if (!ChangedSinceSave[i])
        {
            Record::Table& saved = Stored.Saves[Ours.SaveCount];
            saved.resize(kAreas);
            saved[i] = Agreed[i];
        }
    }
    if (news)
    {
        Seq++;
        NextSend = 0;
    }

    bool tried = false;
    for (int i = 1; i < kAreas; i++)
    {
        const AreaMon& mine = Ours.Areas[i];
        const Packet::Area& area = theirs.Areas[i];
        std::string ourName = Or(mine.Name, "one"), theirName = Or(area.Name, "its partner");
        Action action = Decide(mine.Where, Agreed[i], area.Where, area.Agreed);
        switch (action)
        {
        case Action::BoxOurs:
            if (!tried)     // the rest can wait for a fresh look at the game
            {
                BoxOurs(mem, i, theirs, autoMove, host);
                tried = Ours.Areas[i].Where == Place::Box;
            }
            break;

        case Action::TakeOursOut:
            Remind(i, 1, kReminderDelay, true, "your friend took " + theirName + " out of the PC. Take " + ourName + " out too.", host);
            break;

        case Action::WaitForFriend:
            if (mine.Where == Place::Party)
                Remind(i, 2, kReminderDelay, false, "your friend has to take " + theirName + " out too.", host);
            else
                Reminders[i] = Reminder();
            break;

        case Action::Ask:
            if (mine.Where == Place::Party)
                Remind(i, 3, kReminderDelay, true, theirName + " is in your friend's PC but " + ourName + " isn't in yours. Put " + ourName + " in, or have " + theirName + " taken out.", host);
            else
                Remind(i, 3, kReminderDelay, true, ourName + " is in your PC but " + theirName + " isn't in your friend's. Take " + ourName + " out, or have " + theirName + " put in.", host);
            break;

        case Action::Nothing:
            if (mine.Where == Place::Several && (area.Where == Place::Party || area.Where == Place::Box))
                Remind(i, 4, kReminderDelay, false, "you have more than one from where " + ourName + " was caught, so you'll have to keep the linked one with " + theirName + " yourself.", host);
            else
                Reminders[i] = Reminder();
            break;
        }
    }
}

void SoulLinkPC::BoxOurs(const Memory& mem, int area, const Packet& theirs, bool autoMove, Host& host)
{
    AreaMon& mine = Ours.Areas[area];
    const Packet::Area& other = theirs.Areas[area];
    std::string theirName = Or(other.Name, "its partner");
    std::string start = theirName + " is in your friend's PC. Put " + mine.Name + " in yours ";
    if (!autoMove || MovesFailed)
    {
        Remind(area, 10, 0, true, start + "too.", host);
        return;
    }

    uint64_t now = host.NowMs();
    if (now < NextTry[area]) return;

    int box = 0;
    std::string detail;
    MoveResult result = MoveToPC(mem, mine.PID, mine.OTID, [&] { return host.BackupSave(); }, box, detail);
    if (result == MoveResult::Moved)
    {
        mine.Where = Place::Box;
        ChangedSinceSave[area] = true;
        // Both are in there now. Saying so at once leaves no doubt about it if
        // the friend takes theirs out this very moment.
        Agreed[area] = Agree(Place::Box, Agreed[area], Place::Box, other.Agreed);
        Seq++;
        NextSend = 0;
        Reminders[area] = Reminder();
        host.Log("moved " + mine.Name + " (area " + std::to_string(area) + ") to box " + std::to_string(box + 1));
        host.Message("Soul link: " + theirName + " went into your friend's PC, so " + mine.Name + " was put in yours (box " + std::to_string(box + 1) + ").");
        return;
    }

    NextTry[area] = now + kTryAgain;
    std::string why;
    switch (result)
    {
    case MoveResult::LastMon: why = "it's your last one that can fight"; break;
    case MoveResult::HoldsMail: why = "it's holding mail"; break;
    case MoveResult::HasBallCapsule: why = "it has a ball capsule on"; break;
    case MoveResult::OnlyOneWithMove: why = "it's the only one here that knows " + detail; break;
    case MoveResult::WrongForm: why = "it has to change back to its normal form first"; break;
    case MoveResult::BoxesFull: why = "boxes 1 to 14 are full"; break;
    case MoveResult::BackupFailed:
        why = "melonDS couldn't back up your save";
        NextTry[area] = now + kTryBackupAgain;
        break;
    case MoveResult::WriteFailed:
        why = "something went wrong";
        MovesFailed = true;
        break;
    case MoveResult::NotFound:
    case MoveResult::BadData:
    case MoveResult::Moved:
        // It was fine a moment ago, so look again first
        host.Log("couldn't move " + mine.Name + ": " + (detail.empty() ? "not found" : detail));
        return;
    }
    if (Reminders[area].What != 11 + (int)result) host.Log("not moving " + mine.Name + ": " + why);
    Remind(area, 11 + (int)result, 0, true, start + "when you can: " + why + ".", host);
}

void SoulLinkPC::Remind(int area, int what, uint64_t delay, bool repeat, const std::string& text, Host& host)
{
    uint64_t now = host.NowMs();
    Reminder& reminder = Reminders[area];
    if (reminder.What != what)
    {
        reminder.What = what;
        reminder.Count = 0;
        reminder.Next = now + delay;
    }
    if (now < reminder.Next || now < NextReminder || (!repeat && reminder.Count > 0)) return;
    reminder.Count++;
    reminder.Next = now + kReminderInterval;
    NextReminder = now + kReminderGap;
    host.Message("Soul link: " + text);
}

void SoulLinkPC::TellOnce(bool& told, const std::string& text, Host& host)
{
    if (told) return;
    told = true;
    host.Message("Soul link: " + text);
}

void SoulLinkPC::Send(Host& host)
{
    Packet packet;
    packet.Session = Session;
    packet.Seq = Seq;
    packet.SeenSession = SeenSession;
    packet.SeenSeq = SeenSeq;
    packet.Trainer = Ours.Trainer;
    for (int i = 1; i < kAreas; i++)
    {
        packet.Areas[i].Where = Ours.Areas[i].Where;
        packet.Areas[i].Agreed = Agreed[i];
        packet.Areas[i].Name = Ours.Areas[i].Name;
    }
    std::vector<uint8_t> bytes = packet.ToBytes();
    host.Send(bytes.data(), (uint32_t)bytes.size());
}
