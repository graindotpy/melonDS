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

#ifndef VANILLA_GAMEFILES_H
#define VANILLA_GAMEFILES_H

// Names, levels and icons from the player's own copy of the game. Nothing of it
// is built in, and nothing here goes into the running game.

#include <array>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Feature.h"
#include "FollowerArt.h"

namespace Vanilla
{

// 32 * 32 pixels, rows from the top, RGB555 with bit 15 set where opaque
using Icon = std::shared_ptr<const std::vector<u16>>;

class GameFiles
{
public:
    GameFiles() = default;
    GameFiles(const GameFiles&) = delete;           // art reads through this very object
    GameFiles& operator=(const GameFiles&) = delete;

    void Open(const Context& c);                    // reads what the rest needs, the first time

    std::string Species(int species) const;         // "Mr. Mime". The game has it in capitals. "" if unknown
    std::string Area(int area) const;               // a met location up to 143, as the summary has it
    int Level(int species, u32 exp) const;          // 0 if unknown
    Icon Picture(const Context& c, int species, int form, bool egg);    // null if there is none

private:
    FollowerArt::Source Source();
    std::vector<std::string> Texts(int bank);

    bool opened = false, hasArt = false;
    const Context* now = nullptr;                   // while something may read the game
    std::vector<std::string> species, areas;
    std::vector<u8> rates;                          // a growth rate for each species
    std::vector<std::vector<u32>> growth;           // the experience for each level, by rate
    FollowerArt art;
    std::map<int, Icon> icons;
};

}

#endif // VANILLA_GAMEFILES_H
