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

#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>

#include "FollowerArt.h"

namespace
{
constexpr int SpeciesCount = 493;

// Party icons: files 0 to 6 are shared, then one file for each icon. An icon is
// numbered by species, and past the last species come the eggs and the forms.
constexpr const char* IconPath = "poketool/icongra/pl_poke_icon.narc";
constexpr size_t IconPaletteFile = 0;
constexpr size_t FirstIconFile = 7;
constexpr size_t IconCount = 540;
// Which of the shared palettes an icon uses: a byte for each, in the main
// program (sPokemonIconPaletteIndex). US Rev 1 stores that uncompressed.
constexpr uint32_t IconPaletteTable = 0x020F0780;

// Walking sprites: a file for each species in order, with extra files after a
// species for its other forms, or for the female where she looks different.
// This is the order of HeartGold and SoulSilver. Later species follow.
constexpr const char* SheetPath = "data/mmodel/mmodel.narc";
constexpr const char* SheetTextureName = "tsure_poke";
constexpr int SheetFrames = 8;

struct Variant { int Species, Extra; };
constexpr Variant SheetForms[] =
{
    {172, 1},   // Pichu
    {201, 27},  // Unown
    {386, 3},   // Deoxys
    {412, 2},   // Burmy
    {413, 2},   // Wormadam
    {422, 1},   // Shellos
    {423, 1},   // Gastrodon
    {479, 5},   // Rotom
    {487, 1},   // Giratina
    {492, 1},   // Shaymin
    {493, 17},  // Arceus
};
// Venusaur, Pikachu, Meganium, Wobbuffet, Steelix, Heracross, Combee, Gible,
// Gabite, Garchomp, Hippopotas, Hippowdon
constexpr int SheetFemales[] = {3, 25, 154, 202, 208, 214, 415, 443, 444, 445, 449, 450};

size_t SheetIndex(int species, int form, bool female)
{
    size_t index = species - 1;
    for (const Variant& v : SheetForms)
    {
        if (v.Species < species) index += v.Extra;
        else if (v.Species == species && form > 0 && form <= v.Extra) index += form;
    }
    for (int s : SheetFemales)
    {
        if (s < species || (s == species && female)) index++;
    }
    return index;
}

// PokeIconSpriteIndex in the game
struct IconForm { int Species, First, Extra; };
constexpr IconForm IconForms[] =
{
    {386, 496, 3},   // Deoxys
    {201, 500, 27},  // Unown. 499 is a second A.
    {412, 527, 2},   // Burmy
    {413, 529, 2},   // Wormadam
    {422, 531, 1},   // Shellos
    {423, 532, 1},   // Gastrodon
    {487, 533, 1},   // Giratina
    {492, 534, 1},   // Shaymin
    {479, 535, 5},   // Rotom
};

size_t IconIndex(int species, int form)
{
    for (const IconForm& f : IconForms)
    {
        if (f.Species == species && form > 0 && form <= f.Extra) return f.First + form - 1;
    }
    return species;
}

// Reads past the end give 0 and set Bad, so checking once at the end is enough
struct View
{
    const std::vector<uint8_t>& Data;
    bool Bad = false;

    explicit View(const std::vector<uint8_t>& data) : Data(data) {}

    bool Has(uint64_t offset, uint64_t length)
    {
        if (offset <= Data.size() && length <= Data.size() - offset) return true;
        Bad = true;
        return false;
    }
    uint32_t Get8(uint64_t o) { return Has(o, 1) ? Data[o] : 0; }
    uint32_t Get16(uint64_t o) { return Has(o, 2) ? Data[o] | (Data[o+1] << 8) : 0; }
    uint32_t Get32(uint64_t o) { return Get16(o) | (Get16(o + 2) << 16); }
    bool Is(uint64_t o, const char* text)
    {
        size_t length = strlen(text);
        return Has(o, length) && !memcmp(&Data[o], text, length);
    }
};

std::vector<uint8_t> ReadBytes(const FollowerArt::Source& file, uint64_t offset, uint64_t length)
{
    std::vector<uint8_t> data;
    if (!length || offset > file.Size || length > file.Size - offset) return data;
    data.resize((size_t)length);
    if (!file.Read(offset, data.data(), data.size())) data.clear();
    return data;
}

// Colour 0 is see-through unless told otherwise
uint16_t Pixel(View& data, uint64_t palette, int color, bool transparent)
{
    if (!color && transparent) return 0;
    return data.Get16(palette + color*2) | 0x8000;
}

// The name lists in a texture file
struct Dictionary
{
    uint32_t Count, EntrySize;
    uint64_t Entries, Names;

    Dictionary(View& data, uint64_t offset)
    {
        Count = data.Get8(offset + 1);
        uint64_t list = offset + data.Get16(offset + 6);
        EntrySize = data.Get16(list);
        Entries = list + 4;
        Names = list + data.Get16(list + 2);
    }
};

// The start of the texture block if this is the sprite of a follower, or else 0
uint32_t FindSheet(View& data)
{
    if (!data.Is(0, "BTX0")) return 0;
    uint32_t tex = data.Get32(0x10);
    if (!data.Is(tex, "TEX0")) return 0;
    Dictionary textures(data, (uint64_t)tex + data.Get16((uint64_t)tex + 0x0E));
    return textures.Count == SheetFrames && data.Is(textures.Names, SheetTextureName) ? tex : 0;
}
}

FollowerArt::Source FollowerArt::OpenFile(const std::string& path)
{
    Source source;
    try
    {
        auto file = std::make_shared<std::ifstream>(std::filesystem::u8path(path), std::ios::binary);
        if (!file->is_open()) return source;
        file->seekg(0, std::ios::end);
        std::streamoff size = file->tellg();
        if (size <= 0 || !*file) return source;

        source.Size = (uint64_t)size;
        source.Read = [file](uint64_t offset, void* data, size_t length)
        {
            file->clear();
            file->seekg((std::streamoff)offset);
            file->read((char*)data, (std::streamsize)length);
            return (bool)*file;
        };
    }
    catch (const std::exception&) {} // a path that is not valid UTF-8
    return source;
}

// Finds an archive in a DS game and reads its index. Returns what went wrong.
const char* FollowerArt::OpenArchive(Archive& archive, const char* path)
{
    constexpr const char* notGame = "is not the right DS game, or is damaged";
    const Source& file = archive.File;
    if (!file.Read) return "could not be opened";

    std::vector<uint8_t> headerData = ReadBytes(file, 0, 0x200);
    if (headerData.empty()) return notGame;
    View header(headerData);
    uint32_t namesSize = header.Get32(0x44);
    if (namesSize > 0x100000) return notGame;
    std::vector<uint8_t> nameData = ReadBytes(file, header.Get32(0x40), namesSize);
    if (nameData.empty()) return notGame;

    // Walk down the folders
    View names(nameData);
    uint32_t id = 0xF000;
    for (const char* part = path; part; )
    {
        const char* slash = strchr(part, '/');
        std::string wanted = slash ? std::string(part, slash) : std::string(part);
        uint64_t folder = (id & 0xFFF) * 8;
        uint64_t pos = names.Get32(folder);
        uint32_t fileID = names.Get16(folder + 4);
        for (;;)
        {
            uint32_t type = names.Get8(pos++);
            uint32_t length = type & 0x7F;
            if (!length || !names.Has(pos, length)) return notGame;
            bool isFolder = type & 0x80;
            bool found = isFolder == !!slash && length == wanted.size() && names.Is(pos, wanted.c_str());
            pos += length;
            if (found)
            {
                id = isFolder ? names.Get16(pos) : fileID;
                break;
            }
            if (isFolder) pos += 2;
            else fileID++;
        }
        part = slash ? slash + 1 : nullptr;
    }

    if (names.Bad || (uint64_t)id*8 + 8 > header.Get32(0x4C)) return notGame;
    std::vector<uint8_t> extentData = ReadBytes(file, (uint64_t)header.Get32(0x48) + id*8, 8);
    View extent(extentData);
    uint64_t start = extent.Get32(0), end = extent.Get32(4);
    if (extent.Bad || start >= end || end > file.Size) return notGame;

    // The archive: a header, the index, names (unused), then the data
    constexpr const char* damaged = "is damaged";
    std::vector<uint8_t> narcData = ReadBytes(file, start, 0x1C);
    View narc(narcData);
    if (!narc.Is(0, "NARC") || !narc.Is(0x10, "BTAF")) return damaged;
    uint64_t namesStart = start + 0x10 + narc.Get32(0x14);
    uint32_t count = narc.Get16(0x18);
    if (!count || namesStart > end || start + 0x1C + (uint64_t)count*8 > namesStart) return damaged;
    std::vector<uint8_t> chunkData = ReadBytes(file, namesStart, 8);
    View chunk(chunkData);
    if (!chunk.Is(0, "BTNF")) return damaged;
    uint64_t base = namesStart + chunk.Get32(4) + 8;
    if (base > end) return damaged;

    std::vector<uint8_t> indexData = ReadBytes(file, start + 0x1C, (uint64_t)count*8);
    View index(indexData);
    std::vector<std::pair<uint64_t, uint32_t>> members;
    members.reserve(count);
    for (uint32_t i = 0; i < count; i++)
    {
        uint32_t from = index.Get32((uint64_t)i*8), to = index.Get32((uint64_t)i*8 + 4);
        if (from > to || to > end - base) return damaged;
        members.emplace_back(base + from, to - from);
    }
    if (index.Bad) return damaged;
    archive.Members = std::move(members);
    return nullptr;
}

std::vector<uint8_t> FollowerArt::ReadMember(const Archive& archive, size_t index)
{
    // The largest real one has 17 KB
    if (index >= archive.Members.size() || archive.Members[index].second > 0x10000) return {};
    return ReadBytes(archive.File, archive.Members[index].first, archive.Members[index].second);
}

bool FollowerArt::Fail(Archive& archive, const std::string& text)
{
    archive = Archive();
    Error = text;
    return false;
}

bool FollowerArt::OpenGame(const std::string& path) { return OpenGame(OpenFile(path)); }
bool FollowerArt::OpenSprites(const std::string& path) { return OpenSprites(OpenFile(path)); }

bool FollowerArt::OpenGame(Source source)
{
    const std::string name = "The original game ";
    Error.clear();
    IconCache.clear();
    Icons = Archive();
    Icons.File = std::move(source);
    if (const char* error = OpenArchive(Icons, IconPath)) return Fail(Icons, name + error);

    std::vector<uint8_t> headerData = ReadBytes(Icons.File, 0, 0x200);
    View header(headerData);
    if (!header.Is(0x0C, "CPUE") || header.Get8(0x1E) != 1)
        return Fail(Icons, name + "is not the US version (Rev 1) of Pokemon Platinum");

    uint64_t table = (uint64_t)IconPaletteTable - header.Get32(0x28);
    if (header.Get32(0x28) > IconPaletteTable || table + IconCount > header.Get32(0x2C)
        || Icons.Members.size() < FirstIconFile + IconCount)
        return Fail(Icons, name + "is damaged");
    IconPalettes = ReadBytes(Icons.File, header.Get32(0x20) + table, IconCount);

    std::vector<uint8_t> colorData = ReadMember(Icons, IconPaletteFile);
    View colors(colorData);
    uint64_t start = 0x18 + (uint64_t)colors.Get32(0x24);
    if (!colors.Is(0, "RLCN") || !colors.Is(0x10, "TTLP") || !colors.Has(start, 0x20))
        return Fail(Icons, name + "is damaged");
    IconColors.assign(colorData.begin() + (size_t)start, colorData.end());

    // Icons use the first three palettes. Anything else here means that the
    // program was changed or packed.
    uint8_t used = 0;
    for (uint8_t palette : IconPalettes) used |= 1 << (palette < 3 ? palette : 3);
    if (used != 7 || IconColors.size() < 3*0x20) return Fail(Icons, name + "has an unknown layout");
    return true;
}

bool FollowerArt::OpenSprites(Source source)
{
    const std::string name = "The modded copy ";
    Error.clear();
    SheetCache.clear();
    Sheets = Archive();
    Sheets.File = std::move(source);
    if (const char* error = OpenArchive(Sheets, SheetPath)) return Fail(Sheets, name + error);

    size_t count = Sheets.Members.size();
    for (FirstSheet = 0; FirstSheet < count; FirstSheet++)
    {
        // Enough for the names
        const auto& member = Sheets.Members[FirstSheet];
        std::vector<uint8_t> start = ReadBytes(Sheets.File, member.first, member.second < 0x200 ? member.second : 0x200);
        View data(start);
        if (FindSheet(data)) break;
    }
    if (FirstSheet == count) return Fail(Sheets, name + "has no walking Pokemon in it");

    // A few of the largest Pokemon have sprites of twice the size. Finding
    // those where they belong shows that the order is the known one.
    static constexpr struct { int Species, Form, Size; } landmarks[] =
    {
        {1, 0, 32}, {207, 0, 32}, {208, 0, 64}, {209, 0, 32}, {248, 0, 32}, {249, 0, 64}, {251, 0, 32},
        {381, 0, 32}, {382, 0, 64}, {385, 0, 32}, {482, 0, 32}, {483, 0, 64}, {485, 0, 32},
        {492, 1, 32}, {493, 0, 64}, {493, 17, 64},
    };
    for (const auto& l : landmarks)
    {
        if (DecodeSheet(FirstSheet + SheetIndex(l.Species, l.Form, false), false).Size != l.Size)
            return Fail(Sheets, name + "keeps its walking Pokemon in an unknown order");
    }
    return true;
}

FollowerSprite FollowerArt::DecodeSheet(size_t member, bool shiny) const
{
    std::vector<uint8_t> bytes = ReadMember(Sheets, member);
    View data(bytes);
    uint64_t tex = FindSheet(data);
    if (!tex) return {};

    Dictionary textures(data, tex + data.Get16(tex + 0x0E));
    Dictionary palettes(data, tex + data.Get32(tex + 0x34));
    if (!palettes.Count) return {};
    uint32_t choice = shiny && palettes.Count > 1 ? 1 : 0;
    uint64_t pixels = tex + data.Get32(tex + 0x14);
    uint64_t colors = tex + data.Get32(tex + 0x38)
                    + data.Get16(palettes.Entries + choice*palettes.EntrySize)*8;

    FollowerSprite sprite;
    sprite.Walks = true;
    for (uint32_t i = 0; i < SheetFrames; i++)
    {
        uint32_t params = data.Get32(textures.Entries + i*textures.EntrySize);
        int width = 8 << ((params >> 20) & 7), height = 8 << ((params >> 23) & 7);
        int format = (params >> 26) & 7;
        // Format 3 has 16 colours, the left pixel in the low half of a byte
        if (format != 3 || width != height || (width != 32 && width != 64)) return {};
        if (i && width != sprite.Size) return {};
        sprite.Size = width;

        uint64_t start = pixels + (params & 0xFFFF)*8;
        std::vector<uint16_t> frame(width*height);
        for (int p = 0; p < width*height; p++)
        {
            int color = (data.Get8(start + p/2) >> ((p & 1)*4)) & 0xF;
            frame[p] = Pixel(data, colors, color, params & (1 << 29));
        }
        sprite.Frames.push_back(std::move(frame));
    }
    if (data.Bad) return {};
    return sprite;
}

FollowerSprite FollowerArt::DecodeIcon(size_t icon) const
{
    std::vector<uint8_t> bytes = ReadMember(Icons, FirstIconFile + icon);
    View data(bytes);
    // Format 3 has 16 colours. The tiles are stored in order, frame by frame.
    if (!data.Is(0, "RGCN") || !data.Is(0x10, "RAHC") || data.Get32(0x1C) != 3) return {};
    uint64_t tiles = 0x18 + (uint64_t)data.Get32(0x2C);

    View colors(IconColors);
    FollowerSprite sprite;
    sprite.Size = 32;
    for (int i = 0; i < 2; i++)
    {
        std::vector<uint16_t> frame(32*32);
        for (int y = 0; y < 32; y++)
        {
            for (int x = 0; x < 32; x++)
            {
                int tile = i*16 + (y/8)*4 + x/8;
                int color = (data.Get8(tiles + tile*32 + (y & 7)*4 + (x & 7)/2) >> ((x & 1)*4)) & 0xF;
                frame[y*32 + x] = Pixel(colors, IconPalettes[icon]*0x20, color, true);
            }
        }
        sprite.Frames.push_back(std::move(frame));
    }
    if (data.Bad || colors.Bad) return {};
    return sprite;
}

const FollowerSprite* FollowerArt::Get(int species, int form, bool female, bool shiny)
{
    if (species < 1 || species > ManaphyEgg) return nullptr;

    if (HasSprites() && species <= SpeciesCount)
    {
        size_t member = FirstSheet + SheetIndex(species, form, female);
        auto entry = SheetCache.try_emplace(member*2 + shiny);
        FollowerSprite& sprite = entry.first->second;
        if (entry.second) sprite = DecodeSheet(member, shiny);
        if (!sprite.Frames.empty()) return &sprite;
    }
    if (HasGame())
    {
        size_t icon = IconIndex(species, form);
        auto entry = IconCache.try_emplace(icon);
        FollowerSprite& sprite = entry.first->second;
        if (entry.second) sprite = DecodeIcon(icon);
        if (!sprite.Frames.empty()) return &sprite;
    }
    return nullptr;
}
