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

#ifndef SOULLINKGAME_H
#define SOULLINKGAME_H

#include "types.h"

namespace SoulLinkGame
{

// ProjectPM-Addon-Patcher marks the ROMs it makes in an unused part of the
// header: "PPM", 1, two bytes of option flags, then the game mode. The rest of
// the header is retail Platinum's, so this is the only quick way to tell.
constexpr melonDS::u32 kTagOffset = 0x1E0;
constexpr melonDS::u32 kModeOffset = kTagOffset + 6;
constexpr melonDS::u8 kModeSoulLink = 1; // 0 is plain Project PM, 2 is Nuzlocke

inline bool IsSoulLinkROM(const melonDS::u8* rom, melonDS::u32 length)
{
    if (!rom || length <= kModeOffset) return false;

    const melonDS::u8* tag = rom + kTagOffset;
    return tag[0] == 'P' && tag[1] == 'P' && tag[2] == 'M' && tag[3] == 1 &&
        rom[kModeOffset] == kModeSoulLink;
}

}

#endif // SOULLINKGAME_H
