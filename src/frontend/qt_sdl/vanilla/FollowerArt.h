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

// Reads the pictures of the Pokemon that walks behind the player from the
// player's own game files. Nothing is built in and nothing is written to disk.

#ifndef FOLLOWERART_H
#define FOLLOWERART_H

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

struct FollowerSprite
{
    // Width and height: 32 or 64
    int Size = 0;
    // True: eight frames, direction*2 + step, with the game's directions
    // 0 up, 1 down, 2 left, 3 right. False: the two frames of a party icon.
    bool Walks = false;
    // Size*Size pixels each, rows from the top, RGB555 with bit 15 set where
    // opaque: texture format 7 of the DS.
    std::vector<std::vector<uint16_t>> Frames;
};

// Not thread safe: use one from a single thread.
class FollowerArt
{
public:
    // A file to read from. Read fills the whole buffer or returns false, and is
    // never asked for anything beyond Size.
    struct Source
    {
        std::function<bool(uint64_t offset, void* data, size_t length)> Read;
        uint64_t Size = 0;
    };

    // Only icons exist for these two, as species of their own
    static constexpr int Egg = 494;
    static constexpr int ManaphyEgg = 495;

    // The original game (Platinum, US, Rev 1), for its party icons. Paths are
    // UTF-8. On failure GetError() says why, in words for the player.
    bool OpenGame(const std::string& path);
    bool OpenGame(Source source);

    // The modded copy, for its walking sprites
    bool OpenSprites(const std::string& path);
    bool OpenSprites(Source source);

    const std::string& GetError() const { return Error; }
    bool HasGame() const { return !Icons.Members.empty(); }
    bool HasSprites() const { return !Sheets.Members.empty(); }

    // The walking sprite, or else the icon, or else null. Icons look the same
    // for both genders and for shiny Pokemon. form is the game's own number.
    // The result stays valid until either file is opened again.
    const FollowerSprite* Get(int species, int form, bool female, bool shiny);

    // ---- any archive in a game, also for others ----
    // A NARC inside the game. Members are offsets in the source and lengths.
    struct Archive
    {
        Source File;
        std::vector<std::pair<uint64_t, uint32_t>> Members;
    };
    // Set archive.File first. Null, or what went wrong
    static const char* OpenArchive(Archive& archive, const char* path);
    static std::vector<uint8_t> ReadMember(const Archive& archive, size_t index);   // empty if it can't

private:
    static Source OpenFile(const std::string& path);
    bool Fail(Archive& archive, const std::string& text);

    FollowerSprite DecodeSheet(size_t member, bool shiny) const;
    FollowerSprite DecodeIcon(size_t icon) const;

    Archive Icons, Sheets;
    size_t FirstSheet = 0;
    std::vector<uint8_t> IconPalettes; // the palette of each icon
    std::vector<uint8_t> IconColors;
    // Pictures decoded so far. Empty ones could not be read.
    std::map<size_t, FollowerSprite> IconCache, SheetCache;
    std::string Error;
};

#endif // FOLLOWERART_H
