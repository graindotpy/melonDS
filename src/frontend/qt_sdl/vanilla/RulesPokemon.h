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

// Reads the Pokemon in the original Platinum's save, as it is in the game's
// memory. Nothing here can change them. Layouts are from pret/pokeplatinum.

#ifndef VANILLA_RULESPOKEMON_H
#define VANILLA_RULESPOKEMON_H

#include <string>
#include <vector>

#include "Feature.h"
#include "guest/rules.h"

namespace Vanilla
{

struct SavedPokemon
{
    u32 pid = 0, otid = 0, species = 0;
    int box = -1;           // -1: in the party
    int key = 0;            // which of the friend's it is linked with, or 0: see RulesKey
    bool dead = false;
    bool egg = false;
    std::string name;       // plain ASCII, at most 10 letters
    // For the tracker only
    u32 exp = 0, ivs = 0;   // as the game keeps them: HP, Attack, Defense, Speed, Sp. Atk, Sp. Def, 5 bits each
    int form = 0;
};

// The two players' Pokemon with the same key are linked. 1 to 143 are areas:
// caught there. Then come those that both get in the same way. A Shedinja has
// none: it comes along when a Nincada evolves, and that one is linked already.
enum RulesKey
{
    kKeyNone = 0,
    kKeyAreas = RULES_AREAS,        // below this
    kKeyStarter = kKeyAreas,
    kKeyEevee, kKeyPorygon,         // gifts
    kKeyRiolu, kKeyTogepi,          // from the eggs that Riley and Cynthia give
    kKeyAbra, kKeyChatot, kKeyHaunter, kKeyMagikarp,    // from trades inside the game
    kKeyCount
};
static_assert((kKeyCount + 7) / 8 == RULES_KEY_BYTES);

// Everything in the party and the boxes. False if the game is working on one
// right now, or if there's no save. Damaged ones (Bad Eggs) are left out. friendId is 0 if there is none:
// Pokemon that came from the friend are linked like our own.
bool ReadPokemon(const Context& c, u32 friendId, std::vector<SavedPokemon>& out, u32& trainerId);

// The player's own name, plain ASCII. Empty if there's no save
std::string TrainerName(const Context& c);

// The game's characters up to 0xFFFF, as far as they are plain letters
std::string FromGameText(const u8* chars, int max);

}

#endif // VANILLA_RULESPOKEMON_H
