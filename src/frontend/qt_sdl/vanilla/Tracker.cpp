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

#include "Tracker.h"

#include <algorithm>
#include <tuple>

#include "RulesPokemon.h"

namespace Vanilla
{

namespace
{

auto Fields(const TrackedPokemon& p)
{
    return std::tie(p.key, p.box, p.species, p.form, p.level, p.egg, p.dead, p.shiny, p.several, p.details,
        p.ivs, p.name, p.speciesName, p.icon);
}

auto Fields(const TrackedPair& p)
{
    return std::tie(p.key, p.place, p.state, p.hasMine, p.hasTheirs, p.mine, p.theirs, p.mineMissing, p.theirsMissing);
}

// The one that counts: a living one, if the player has a dead one from there too
const TrackedPokemon* Find(const TrackedPlayer& player, int key)
{
    const TrackedPokemon* found = nullptr;
    for (const TrackedPokemon& p : player.mons)
        if (p.key == key && (!found || (found->dead && !p.dead))) found = &p;
    return found;
}

TrackedPair PairOf(const TrackerView& view, const TrackedPlayer& mine, const TrackedPlayer& theirs, int key)
{
    TrackedPair pair;
    pair.key = key;
    const auto side = [key](const TrackedPlayer& player, bool& has, TrackedPokemon& mon, Missing& missing) -> bool
    {
        if (const TrackedPokemon* p = Find(player, key)) { has = true; mon = *p; }
        const bool failed = player.failed[key], died = player.died[key], lost = player.lost[key];
        missing = failed ? Missing::NoCatch : died ? Missing::Died : lost ? Missing::Lost : Missing::NotYet;
        return failed || died || lost || (has && mon.dead);
    };
    const bool mineGone = side(mine, pair.hasMine, pair.mine, pair.mineMissing);
    const bool theirsGone = side(theirs, pair.hasTheirs, pair.theirs, pair.theirsMissing);

    if ((pair.hasMine && pair.mine.several) || (pair.hasTheirs && pair.theirs.several)) pair.state = PairState::Several;
    else if (mineGone || theirsGone) pair.state = PairState::Dead;
    else if (!view.HasFriend()) pair.state = PairState::Unknown;
    else if (!pair.hasMine || !pair.hasTheirs) pair.state = PairState::Waiting;
    else pair.state = pair.mine.InParty() == pair.theirs.InParty() ? PairState::Together : PairState::Split;
    return pair;
}

}

bool operator==(const TrackedPokemon& a, const TrackedPokemon& b) { return Fields(a) == Fields(b); }
bool operator==(const TrackedPair& a, const TrackedPair& b) { return Fields(a) == Fields(b); }
bool operator==(const TrackerView& a, const TrackerView& b)
{
    return a.playing == b.playing && a.other == b.other && a.otherDetails == b.otherDetails
        && a.trainer == b.trainer && a.trainerId == b.trainerId && a.friendId == b.friendId
        && a.party == b.party && a.pairs == b.pairs && a.lost == b.lost;
}

void Arrange(TrackerView& view, const TrackedPlayer& mine, const TrackedPlayer& theirs,
    const std::function<std::string(int key)>& place)
{
    view.party.clear();
    view.pairs.clear();
    view.lost.clear();

    std::vector<int> keys;
    keys.push_back(kKeyStarter);        // the first of all, and then the places
    for (int key = 1; key < kKeyCount; key++) if (key != kKeyStarter) keys.push_back(key);
    for (int key : keys)
    {
        TrackedPair pair = PairOf(view, mine, theirs, key);
        const bool any = pair.hasMine || pair.hasTheirs;
        if (!any && pair.state != PairState::Dead) continue;
        pair.place = place(key);
        (any ? view.pairs : view.lost).push_back(std::move(pair));
    }
    std::stable_partition(view.pairs.begin(), view.pairs.end(), [](const TrackedPair& p) { return p.state != PairState::Dead; });

    const auto pairOf = [&view](int key) -> const TrackedPair*
    {
        for (const TrackedPair& p : view.pairs) if (key && p.key == key) return &p;
        return nullptr;
    };
    std::vector<bool> shown(kKeyCount);     // their half
    for (const TrackedPokemon& mon : mine.mons)
    {
        if (!mon.InParty()) continue;
        const TrackedPair* known = pairOf(mon.key);
        TrackedPair row = known ? *known : TrackedPair();
        row.hasMine = true;
        row.mine = mon;                     // of several, this one
        if (row.state == PairState::Several || shown[mon.key]) row.hasTheirs = false;
        else shown[mon.key] = known != nullptr;
        view.party.push_back(std::move(row));
    }
    for (const TrackedPokemon& mon : theirs.mons)
    {
        if (!mon.InParty() || shown[mon.key]) continue;
        const TrackedPair* known = pairOf(mon.key);
        TrackedPair row = known ? *known : TrackedPair();
        row.hasTheirs = true;
        row.theirs = mon;
        if (row.state == PairState::Several) row.hasMine = false;
        view.party.push_back(std::move(row));
    }
}

namespace
{

std::string Quoted(const std::string& text)
{
    std::string out = "\"";
    for (char ch : text)
    {
        if (ch == '"' || ch == '\\') out += '\\';
        out += (unsigned char)ch < ' ' ? ' ' : ch;
    }
    return out + "\"";
}

const char* Bool(bool b) { return b ? "true" : "false"; }

const char* Word(PairState state)
{
    switch (state)
    {
    case PairState::Together: return "together";
    case PairState::Split: return "split";
    case PairState::Dead: return "dead";
    case PairState::Waiting: return "waiting";
    case PairState::Several: return "several";
    default: return "unknown";
    }
}

const char* Word(Missing missing)
{
    switch (missing)
    {
    case Missing::NoCatch: return "noCatch";
    case Missing::Died: return "died";
    case Missing::Lost: return "lost";
    default: return "notYet";
    }
}

const char* Word(FriendState state)
{
    switch (state)
    {
    case FriendState::Away: return "away";
    case FriendState::Waiting: return "waiting";
    case FriendState::Linked: return "linked";
    case FriendState::Stranger: return "stranger";
    case FriendState::Crowd: return "crowd";
    default: return "nobody";
    }
}

std::string Json(bool has, const TrackedPokemon& p)
{
    if (!has) return "null";
    return "{\"species\":" + std::to_string(p.species) + ",\"form\":" + std::to_string(p.form)
        + ",\"level\":" + std::to_string(p.level) + ",\"name\":" + Quoted(p.name) + ",\"box\":" + std::to_string(p.box)
        + ",\"dead\":" + Bool(p.dead) + ",\"details\":" + Bool(p.details) + "}";
}

std::string Json(const std::vector<TrackedPair>& pairs, bool mons)
{
    std::string out;
    for (const TrackedPair& p : pairs)
    {
        out += (out.empty() ? "{\"key\":" : ",{\"key\":") + std::to_string(p.key) + ",\"place\":" + Quoted(p.place);
        if (mons)
            out += std::string(",\"state\":\"") + Word(p.state) + "\",\"mine\":" + Json(p.hasMine, p.mine)
                + ",\"theirs\":" + Json(p.hasTheirs, p.theirs);
        out += std::string(",\"mineMissing\":\"") + Word(p.mineMissing) + "\",\"theirsMissing\":\"" + Word(p.theirsMissing) + "\"}";
    }
    return "[" + out + "]";
}

}

std::string Json(const TrackerView& view)
{
    if (!view.playing) return "{\"playing\":false}";
    return "{\"playing\":true,\"trainer\":{\"id\":" + std::to_string(view.trainerId) + ",\"name\":" + Quoted(view.trainer)
        + "},\"friend\":{\"state\":\"" + Word(view.other) + "\",\"id\":" + (view.friendId ? std::to_string(view.friendId) : "null")
        + ",\"details\":" + Bool(view.otherDetails) + "},\"pairs\":" + Json(view.pairs, true)
        + ",\"lost\":" + Json(view.lost, false) + "}";
}

}
