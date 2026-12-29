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
#include <cstring>

#include "SoulLinkPC.h"

using namespace SoulLinkPCGame;

namespace
{
// How long the player has to be walking around before anything is read. The
// game looks idle for a moment between two events.
constexpr int kSettleFrames = 45;
constexpr uint64_t kLookInterval = 500;
constexpr uint64_t kSendInterval = 1000;
// News older than this says nothing about now
constexpr uint64_t kFresh = 5000;

// How many looks in a row a pair has to be split: ten seconds. The two sides
// are often a bit apart when both players put theirs in or take them out.
constexpr int kSplitLooks = 20;
constexpr uint64_t kReminderInterval = 600000;
constexpr size_t kMaxNamed = 3;     // pairs in one message

// A text on screen is gone after 2.5 seconds, which is short for a whole
// sentence. Showing it again just before that makes it last.
constexpr uint64_t kShowInterval = 2400;
constexpr int kShowTimes = 4;
constexpr int kEnoughTimes = 2;     // if something gets in between after that, it's over

constexpr uint8_t kMagic[4] = {'S', 'L', 'P', 'C'};
constexpr uint8_t kPacketVersion = 2;
constexpr uint32_t kHeaderSize = 8;     // the magic, version, whether it's certain, and two unused
constexpr uint32_t kAreaSize = 1 + kNameLength;
static_assert(SoulLinkPC::kPacketSize == kHeaderSize + kAreaSize * kMaxArea);
}

std::vector<uint8_t> SoulLinkPC::ToBytes(const News& news)
{
    std::vector<uint8_t> out(kPacketSize);
    memcpy(out.data(), kMagic, 4);
    out[4] = kPacketVersion;
    out[5] = news.Certain;
    for (int i = 1; i <= kMaxArea; i++)
    {
        const Area& area = news.Where.Areas[i];
        uint8_t* p = &out[kHeaderSize + (i - 1) * kAreaSize];
        p[0] = (uint8_t)area.Where;
        memcpy(p + 1, area.Name.data(), std::min<size_t>(area.Name.size(), kNameLength));
    }
    return out;
}

bool SoulLinkPC::FromBytes(const uint8_t* data, uint32_t len, News& out)
{
    if (len != kPacketSize || memcmp(data, kMagic, 4) != 0 || data[4] != kPacketVersion) return false;

    News news;
    news.Certain = data[5] == 1;
    for (int i = 1; i <= kMaxArea; i++)
    {
        const uint8_t* p = data + kHeaderSize + (i - 1) * kAreaSize;
        if (p[0] > (uint8_t)Place::Both) return false;
        Area& area = news.Where.Areas[i];
        area.Where = (Place)p[0];
        for (int c = 1; c <= kNameLength && p[c] != 0; c++)
        {
            if (p[c] < ' ' || p[c] > '~') return false;
            area.Name += (char)p[c];
        }
    }
    out = std::move(news);
    return true;
}

void SoulLinkPC::Receive(int role, const uint8_t* data, uint32_t len, Host& host)
{
    News news;
    if (!FromBytes(data, len, news))
    {
        if (!LoggedBadPacket)
            host.Log("ignored " + std::to_string(len) + " bytes from player " + std::to_string(role) + ", which may have another version of melonDS");
        LoggedBadPacket = true;
        return;
    }
    Others[role] = {std::move(news), host.NowMs()};
}

void SoulLinkPC::NewLink()
{
    Others.clear();
}

void SoulLinkPC::Frame(const uint8_t* ram, uint32_t ramMask, Host& host)
{
    Memory mem(ram, ramMask);
    Activity activity = ram && IsRunning(mem, false) ? GetActivity(mem) : Activity::NoSave;
    if (activity == Activity::NoSave)
    {
        // Another save may be next, or another game
        if (Addon != Version::Unchecked) *this = SoulLinkPC();
        return;
    }
    if (Addon == Version::Unchecked)
    {
        Addon = IsRunning(mem, true) ? Version::Known : Version::Unknown;
        if (Addon == Version::Unknown) host.Log("unknown version of the soul link add-on, doing nothing");
    }
    if (Addon != Version::Known) return;

    if (activity == Activity::Free)
        FreeFrames = std::min(FreeFrames + 1, kSettleFrames);
    else
    {
        FreeFrames = 0;
        Ours.Certain = false;
    }
    uint64_t now = host.NowMs();
    if (now >= NextLook)
    {
        NextLook = now + kLookInterval;
        if (FreeFrames >= kSettleFrames) Look(mem, host);
        if (const News* theirs = Known ? Friend(host) : nullptr) Compare(*theirs, host);
        else for (Pair& pair : Pairs) pair.Split = 0;
    }
    SendNews(host);
    Show(host);
}

void SoulLinkPC::Paused(Host& host)
{
    SendNews(host);
}

void SoulLinkPC::Look(const Memory& mem, Host& host)
{
    std::string problem;
    Known = Ours.Certain = Read(mem, Ours.Where, problem);
    if (Known) return;
    // The game may be working on one of them right now
    if (!LoggedBadData) host.Log("couldn't read the party and PC: " + problem);
    LoggedBadData = true;
}

void SoulLinkPC::SendNews(Host& host)
{
    uint64_t now = host.NowMs();
    if (!Known || now < NextSend) return;
    NextSend = now + kSendInterval;
    std::vector<uint8_t> bytes = ToBytes(Ours);
    host.Send(bytes.data(), (uint32_t)bytes.size());
}

const SoulLinkPC::News* SoulLinkPC::Friend(Host& host)
{
    const News* only = nullptr;
    for (const auto& [role, other] : Others)
    {
        if (host.NowMs() - other.At > kFresh) continue;
        if (only)
        {
            if (!LoggedThree) host.Log("more than one other player, so there is no telling who is linked to whom");
            LoggedThree = true;
            return nullptr;
        }
        only = &other.Last;
    }
    return only;
}

void SoulLinkPC::Compare(const News& theirs, Host& host)
{
    bool remind = host.NowMs() >= NextReminder;
    std::vector<int> tell;
    bool news = false;
    SplitPairs = 0;
    // Whoever is at the PC may be about to put it right
    Certain = Ours.Certain && theirs.Certain;
    for (int i = 1; i <= kMaxArea; i++)
    {
        Pair& pair = Pairs[i];
        const Area& a = Ours.Where.Areas[i];
        const Area& b = theirs.Where.Areas[i];
        if (!(a.Where == Place::Party && b.Where == Place::Box) && !(a.Where == Place::Box && b.Where == Place::Party))
        {
            pair = Pair();
            continue;
        }
        pair.OursInParty = a.Where == Place::Party;
        pair.Ours = a.Name;
        pair.Theirs = b.Name;
        if (Certain && pair.Split < kSplitLooks) pair.Split++;
        if (pair.Split < kSplitLooks) continue;
        SplitPairs++;

        bool onScreen = TimesToShow > 0 && std::find(Telling.begin(), Telling.end(), i) != Telling.end();
        if (!onScreen && (!pair.Told || remind)) news = true;
        if (onScreen || !pair.Told || remind) tell.push_back(i);
    }
    if (!news) return;
    Telling = std::move(tell);
    TimesToShow = kShowTimes;
}

void SoulLinkPC::Show(Host& host)
{
    uint64_t now = host.NowMs();
    if (TimesToShow == 0 || now < NextShow) return;

    // Some may have been put right since
    Telling.erase(std::remove_if(Telling.begin(), Telling.end(), [&](int i) { return Pairs[i].Split < kSplitLooks; }), Telling.end());
    if (Telling.empty())
    {
        TimesToShow = 0;
        return;
    }
    // The game may go on under a menu, where nobody sees it
    if (!Certain || !Ours.Certain || !host.CanShow())
    {
        NextShow = now + kLookInterval;
        return;
    }
    int shown = kShowTimes - TimesToShow;
    if (shown >= kEnoughTimes && now - LastShow > 2 * kShowInterval)
    {
        TimesToShow = 0;
        return;
    }

    std::string text = Text();
    host.Show(text);
    if (shown == 0) host.Log(text);
    TimesToShow--;
    if (shown + 1 >= kEnoughTimes)
        for (int i : Telling) Pairs[i].Told = true;
    // One about only some of them doesn't put off the reminder for the others
    if ((int)Telling.size() == SplitPairs) NextReminder = now + kReminderInterval;
    LastShow = now;
    NextShow = now + kShowInterval;
}

std::string SoulLinkPC::Text() const
{
    auto name = [](const std::string& name) { return name.empty() ? std::string("(no name)") : name; };
    auto place = [](bool inParty) { return std::string(inParty ? "party" : "PC"); };
    if (Telling.size() == 1)
    {
        const Pair& pair = Pairs[Telling[0]];
        return "Soul link: " + name(pair.Ours) + " is in your " + place(pair.OursInParty) + ", but its partner "
               + name(pair.Theirs) + " is in your friend's " + place(!pair.OursInParty) + ".";
    }
    std::string text = "Soul link: " + std::to_string(Telling.size()) + " pairs are split: ";
    size_t named = std::min(Telling.size(), kMaxNamed);
    for (size_t n = 0; n < named; n++)
    {
        const Pair& pair = Pairs[Telling[n]];
        text += (n ? ", your " : "your ") + name(pair.Ours) + " (" + place(pair.OursInParty) + ") and your friend's "
                + name(pair.Theirs) + " (" + place(!pair.OursInParty) + ")";
    }
    if (Telling.size() > named) text += " and " + std::to_string(Telling.size() - named) + " more";
    return text + ".";
}
