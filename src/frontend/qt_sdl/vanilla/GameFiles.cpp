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

#include "GameFiles.h"

#include <cctype>

#include "RulesPokemon.h"

namespace Vanilla
{

namespace
{

constexpr const char* kTexts = "msgdata/pl_msg.narc";
constexpr int kSpeciesNames = 412, kAreaNames = 433;    // files in there
constexpr const char* kSpecies = "poketool/personal/pl_personal.narc";
constexpr u32 kGrowthRate = 0x13;                       // in each of those
constexpr const char* kGrowth = "poketool/personal/pl_growtbl.narc";
constexpr int kSpeciesCount = 493, kMaxLevel = 100;

u32 Get16(const u8* p) { return p[0] | (p[1] << 8); }
u32 Get32(const u8* p) { return Get16(p) | (Get16(p + 2) << 16); }

std::string Capitalized(std::string name)
{
    bool first = true;
    for (char& ch : name)
    {
        if (!first) ch = (char)tolower((unsigned char)ch);
        first = ch == ' ' || ch == '-';
    }
    return name;
}

}

FollowerArt::Source GameFiles::Source()
{
    FollowerArt::Source source;
    source.Size = now->GameSize();
    source.Read = [this](uint64_t offset, void* data, size_t len)
        { return now && offset <= 0xFFFFFFFF && len <= 0xFFFFFFFF && now->ReadGame((u32)offset, data, (u32)len); };
    return source;
}

// A file of texts: how many, a seed, the place and length of each, then their characters
std::vector<std::string> GameFiles::Texts(int bank)
{
    std::vector<std::string> list;
    FollowerArt::Archive archive;
    archive.File = Source();
    if (FollowerArt::OpenArchive(archive, kTexts)) return list;
    const std::vector<u8> file = FollowerArt::ReadMember(archive, bank);
    if (file.size() < 4) return list;
    const u32 count = Get16(&file[0]), seed = Get16(&file[2]);
    if (4 + (size_t)count * 8 > file.size()) return list;
    for (u32 i = 0; i < count; i++)
    {
        const u32 half = (seed * 765 * (i + 1)) & 0xFFFF, key = half | (half << 16);
        const u32 start = Get32(&file[4 + i * 8]) ^ key, len = Get32(&file[8 + i * 8]) ^ key;
        if (start > file.size() || len > (file.size() - start) / 2) return {};
        std::vector<u8> text(file.begin() + start, file.begin() + start + len * 2);
        u32 mask = (596947 * (i + 1)) & 0xFFFF;
        for (u32 k = 0; k < len; k++, mask = (mask + 18749) & 0xFFFF)
        {
            text[k * 2] ^= (u8)mask;
            text[k * 2 + 1] ^= (u8)(mask >> 8);
        }
        list.push_back(FromGameText(text.data(), (int)len));
    }
    return list;
}

void GameFiles::Open(const Context& c)
{
    if (opened) return;
    opened = true;
    now = &c;
    species = Texts(kSpeciesNames);
    areas = Texts(kAreaNames);

    FollowerArt::Archive archive;
    archive.File = Source();
    if (!FollowerArt::OpenArchive(archive, kSpecies))
    {
        for (int i = 0; i <= kSpeciesCount; i++)
        {
            const std::vector<u8> data = FollowerArt::ReadMember(archive, i);
            rates.push_back(data.size() > kGrowthRate ? data[kGrowthRate] : 0xFF);
        }
    }
    archive = {};
    archive.File = Source();
    if (!FollowerArt::OpenArchive(archive, kGrowth))
    {
        for (size_t i = 0; i < archive.Members.size(); i++)
        {
            const std::vector<u8> data = FollowerArt::ReadMember(archive, i);
            std::vector<u32> levels;
            for (size_t at = 0; at + 4 <= data.size() && levels.size() <= kMaxLevel; at += 4) levels.push_back(Get32(&data[at]));
            growth.push_back(std::move(levels));
        }
    }
    hasArt = art.OpenGame(Source());
    if (species.empty() || areas.empty() || rates.empty() || growth.empty() || !hasArt)
        c.Log("[Vanilla] tracker: some of the names or pictures couldn't be read\n");
    now = nullptr;
}

std::string GameFiles::Species(int which) const
{
    return which > 0 && which <= kSpeciesCount && which < (int)species.size() ? Capitalized(species[which]) : "";
}

std::string GameFiles::Area(int area) const
{
    return area > 0 && area < (int)areas.size() ? areas[area] : "";
}

int GameFiles::Level(int which, u32 exp) const
{
    if (which <= 0 || which >= (int)rates.size() || rates[which] >= growth.size()) return 0;
    const std::vector<u32>& levels = growth[rates[which]];
    int level = 0;
    for (int n = 1; n < (int)levels.size() && levels[n] <= exp; n++) level = n;
    return level;
}

Icon GameFiles::Picture(const Context& c, int which, int form, bool egg)
{
    if (!hasArt) return nullptr;
    if (egg) { which = FollowerArt::Egg; form = 0; }
    const auto [it, added] = icons.try_emplace(which * 64 + (form & 63));
    if (!added) return it->second;
    now = &c;
    if (const FollowerSprite* sprite = art.Get(which, form, false, false))
        if (sprite->Size == 32) it->second = std::make_shared<const std::vector<u16>>(sprite->Frames[0]);
    now = nullptr;
    return it->second;
}

}
