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

#ifndef VANILLA_TRACKER_H
#define VANILLA_TRACKER_H

// What the soul link window shows: both players' Pokemon, who is linked with
// whom, and where something doesn't match. Rules.cpp fills it in and hands it to
// the Host, ready to show, so that the window needs to know nothing of the game.

#include <array>
#include <functional>
#include <string>
#include <vector>

#include "GameFiles.h"

namespace Vanilla
{

struct TrackedPokemon
{
    int key = 0;                // RulesKey, 0 if it can't be linked
    int box = -1;               // from 0, or -1: in the party
    int species = 0, form = 0, level = 0;
    bool egg = false, dead = false, shiny = false;
    bool several = false;       // the player has more than one with this key, so none is linked
    bool details = true;        // false: only its key, name and party or PC are known
    std::array<int, 6> ivs = {};    // HP, Attack, Defense, Sp. Atk, Sp. Def, Speed: as the summary has them
    std::string name, speciesName;
    Icon icon;

    bool InParty() const { return box < 0; }
};

enum class PairState
{
    Together,   // both in the party, or both in the PC
    Split,      // one in the party, the other in the PC
    Dead,       // or about to be: the other one's is dead, or its area is lost
    Waiting,    // the other player has none from there yet
    Several,    // not linked: one of them has more than one from there
    Unknown,    // there's no friend to compare with
    None        // an Egg, or one that is never linked
};

enum class Missing { NotYet, NoCatch, Died, Lost };     // why a player has none. Lost: one of the two before

struct TrackedPair
{
    int key = 0;
    std::string place;          // where they were met
    PairState state = PairState::None;
    bool hasMine = false, hasTheirs = false;
    TrackedPokemon mine, theirs;
    Missing mineMissing = Missing::NotYet, theirsMissing = Missing::NotYet;
};

enum class FriendState
{
    Nobody,     // since the game was started
    Away,       // was here. What we know of them is from then
    Waiting,    // here, but the rules haven't started for both
    Linked,
    Stranger,   // this save can't be linked with theirs
    Crowd       // more than two players
};

struct TrackerView
{
    bool playing = false;       // a save is loaded. Nothing else counts until then
    FriendState other = FriendState::Nobody;
    bool otherDetails = true;   // false: their version doesn't send them, or they aren't here yet
    std::string trainer;        // our name
    melonDS::u32 trainerId = 0;     // the whole of it, with the secret half
    melonDS::u32 friendId = 0;      // of the one this save is linked with, 0 if there is none
    // The party screen of both: ours in order, each next to its partner wherever that
    // is, and then those of theirs whose partner isn't in our party
    std::vector<TrackedPair> party;
    std::vector<TrackedPair> pairs;     // everything that can be linked, the living first
    std::vector<TrackedPair> lost;      // gone without a Pokemon on either side, so not in pairs

    bool HasFriend() const { return other == FriendState::Away || other == FriendState::Waiting || other == FriendState::Linked; }
};

bool operator==(const TrackedPokemon& a, const TrackedPokemon& b);
bool operator==(const TrackedPair& a, const TrackedPair& b);
bool operator==(const TrackerView& a, const TrackerView& b);

// One player's half
struct TrackedPlayer
{
    std::vector<TrackedPokemon> mons;       // the party first, in order
    // By key: caught nothing there, lost the one from there, or one of the two
    std::vector<bool> failed, died, lost;
};

// Fills in party, pairs and lost. other must be set. place gives a key's place in words
void Arrange(TrackerView& view, const TrackedPlayer& mine, const TrackedPlayer& theirs,
    const std::function<std::string(int key)>& place);

// What the local data server's /soul-link answers (LOCAL_API.md). It leaves out what
// only the window shows
std::string Json(const TrackerView& view);

}

#endif // VANILLA_TRACKER_H
