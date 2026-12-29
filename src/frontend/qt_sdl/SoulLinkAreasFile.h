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

// Connects SoulLinkAreas to the running game and to a file beside its save.

#ifndef SOULLINKAREASFILE_H
#define SOULLINKAREASFILE_H

#include <string>

#include "SoulLinkAreas.h"

namespace melonDS
{
class NDS;
}

class SoulLinkAreasFile
{
public:
    // Call on the emulation thread after each frame. Returns a message for the
    // player, or an empty string.
    std::string Frame(melonDS::NDS& nds, const std::string& savePath);

private:
    SoulLinkAreas Areas;
};

#endif // SOULLINKAREASFILE_H
