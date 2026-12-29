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
        && a.party == b.party && a.pairs == b.pairs;
}

void Arrange(TrackerView& view, const TrackedPlayer& mine, const TrackedPlayer& theirs,
    const std::function<std::string(int key)>& place)
{
    view.party.clear();
    view.pairs.clear();

    std::vector<int> keys;
    keys.push_back(kKeyStarter);        // the first of all, and then the places
    for (int key = 1; key < kKeyCount; key++) if (key != kKeyStarter) keys.push_back(key);
    for (int key : keys)
    {
        if (!Find(mine, key) && !Find(theirs, key)) continue;
        TrackedPair pair = PairOf(view, mine, theirs, key);
        pair.place = place(key);
        view.pairs.push_back(std::move(pair));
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

}
