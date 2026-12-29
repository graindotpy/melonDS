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

// Tests FollowerArt on its own, with made-up game files.
//
//   g++ -std=c++17 -O1 -fsanitize=address,undefined -I src/frontend/qt_sdl -o /tmp/art_test
//       test/follower/art_test.cpp src/frontend/qt_sdl/FollowerArt.cpp
//   /tmp/art_test

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <set>

#include "FollowerArt.h"

static int Failures = 0, Checks = 0;
#define CHECK(cond) do { Checks++; if (!(cond)) { Failures++; printf("line %d: %s\n", __LINE__, #cond); } } while (0)

using Bytes = std::vector<uint8_t>;

static void Put16(Bytes& b, size_t o, uint32_t v) { b.at(o) = v; b.at(o+1) = v >> 8; }
static void Put32(Bytes& b, size_t o, uint32_t v) { Put16(b, o, v); Put16(b, o+2, v >> 16); }
static void PutText(Bytes& b, size_t o, const std::string& s) { for (size_t i = 0; i < s.size(); i++) b.at(o+i) = s[i]; }
static void Append(Bytes& b, const Bytes& more) { b.insert(b.end(), more.begin(), more.end()); }

// Made-up pictures that differ for every member, frame and pixel
static uint32_t Hash(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h = a*0x9E3779B1u ^ b*0x85EBCA77u ^ c*0xC2B2AE3Du;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12;
    return h;
}
static int TestColor(int member, int frame, int pixel) { return Hash(member, frame, pixel) & 0xF; }
static uint16_t TestPalette(int member, int palette, int color) { return Hash(member + 5000, palette, color); }

static bool Matches(const FollowerSprite* s, int member, int palette, int size)
{
    if (!s || !s->Walks || s->Size != size || s->Frames.size() != 8) return false;
    for (int f = 0; f < 8; f++)
    {
        if (s->Frames[f].size() != (size_t)size*size) return false;
        for (int p = 0; p < size*size; p++)
        {
            int c = TestColor(member, f, p);
            if (s->Frames[f][p] != (c ? TestPalette(member, palette, c) | 0x8000 : 0)) return false;
        }
    }
    return true;
}

static Bytes NameList(const std::vector<std::string>& names, const std::vector<Bytes>& entries)
{
    size_t n = names.size(), tree = 8 + 4*(n + 1), unit = entries[0].size();
    Bytes b(tree + 4 + n*(unit + 16));
    b[1] = n;
    Put16(b, 2, b.size());
    Put16(b, 4, 8);
    Put16(b, 6, tree);
    Put16(b, tree, unit);
    Put16(b, tree + 2, 4 + n*unit);
    for (size_t i = 0; i < n; i++)
    {
        std::copy(entries[i].begin(), entries[i].end(), b.begin() + tree + 4 + i*unit);
        PutText(b, tree + 4 + n*unit + i*16, names[i]);
    }
    return b;
}

static Bytes Sheet(int member, int size, const std::string& name)
{
    std::vector<std::string> names;
    std::vector<Bytes> entries;
    int log = size == 64 ? 3 : 2;
    size_t frameSize = size*size/2;
    for (int f = 0; f < 8; f++)
    {
        names.push_back(name + "." + std::to_string(f + 1));
        Bytes e(8);
        Put32(e, 0, (f*frameSize/8) | (log << 20) | (log << 23) | (3 << 26) | (1 << 29));
        entries.push_back(e);
    }
    Bytes textures = NameList(names, entries);
    Bytes palettes = NameList({name + "0", name + "1"}, {{0, 0, 0, 0}, {4, 0, 0, 0}});

    Bytes tex(0x3C);
    PutText(tex, 0, "TEX0");
    Put16(tex, 0x0C, frameSize);
    Put16(tex, 0x0E, tex.size());
    Append(tex, textures);
    Put32(tex, 0x34, tex.size());
    Append(tex, palettes);
    size_t pixels = tex.size(), colors = pixels + 8*frameSize;
    Put32(tex, 0x14, pixels);
    Put32(tex, 0x38, colors);
    tex.resize(colors + 64);
    for (int f = 0; f < 8; f++)
    {
        for (int p = 0; p < size*size; p++) tex[pixels + f*frameSize + p/2] |= TestColor(member, f, p) << ((p & 1)*4);
    }
    for (int i = 0; i < 32; i++) Put16(tex, colors + i*2, TestPalette(member, i/16, i%16));
    Put32(tex, 4, tex.size());

    Bytes b(0x14);
    PutText(b, 0, "BTX0");
    Put16(b, 0x0E, 1);
    Put32(b, 0x10, b.size());
    Append(b, tex);
    Put32(b, 8, b.size());
    return b;
}

static Bytes Narc(const std::vector<Bytes>& members)
{
    Bytes b(0x1C + members.size()*8 + 0x10 + 8), data;
    size_t names = 0x1C + members.size()*8;
    for (size_t i = 0; i < members.size(); i++)
    {
        Put32(b, 0x1C + i*8, data.size());
        Append(data, members[i]);
        Put32(b, 0x20 + i*8, data.size());
    }
    PutText(b, 0, "NARC");
    PutText(b, 0x10, "BTAF");
    Put32(b, 0x14, 12 + members.size()*8);
    Put16(b, 0x18, members.size());
    PutText(b, names, "BTNF");
    Put32(b, names + 4, 0x10);
    PutText(b, names + 0x10, "GMIF");
    Append(b, data);
    return b;
}

// Where parts of the finished image are, to aim the damage at them
struct Image
{
    Bytes Data;
    size_t Archive = 0;
};

constexpr uint32_t ProgramStart = 0x400, ProgramSize = 0xF1000;

// folder/sub/file, with a file and a folder ahead of each to step over
static Image Game(const std::string& folder, const std::string& sub, const std::string& file, const Bytes& narc,
                  uint32_t programSize)
{
    auto entry = [](Bytes& b, const std::string& name, int folderID)
    {
        b.push_back(name.size() | (folderID ? 0x80 : 0));
        for (char c : name) b.push_back(c);
        if (folderID) { b.push_back(folderID); b.push_back(0xF0); }
    };
    Bytes names(4*8);
    auto start = [&](int id, int firstFile) { Put32(names, id*8, names.size()); Put16(names, id*8 + 4, firstFile); };
    start(0, 2);
    entry(names, folder, 0); // a file with the name of the folder
    entry(names, "other", 3);
    entry(names, folder, 1);
    names.push_back(0);
    start(1, 3);
    entry(names, "x", 0);
    entry(names, sub, 2);
    names.push_back(0);
    start(2, 4);
    entry(names, file + "x", 0);
    entry(names, file, 0);
    names.push_back(0);
    start(3, 6);
    names.push_back(0);

    Image g;
    g.Data.resize(ProgramStart + programSize);
    PutText(g.Data, 0x0C, "CPUE");
    g.Data[0x1E] = 1;
    Put32(g.Data, 0x20, ProgramStart);
    Put32(g.Data, 0x28, 0x02000000);
    Put32(g.Data, 0x2C, programSize);
    Put32(g.Data, 0x40, g.Data.size());
    Put32(g.Data, 0x44, names.size());
    Append(g.Data, names);
    size_t table = g.Data.size();
    Put32(g.Data, 0x48, table);
    Put32(g.Data, 0x4C, 6*8);
    g.Data.resize(table + 6*8);
    g.Archive = g.Data.size();
    Put32(g.Data, table + 5*8, g.Archive);
    Append(g.Data, narc);
    Put32(g.Data, table + 5*8 + 4, g.Data.size());
    g.Data.resize(g.Data.size() + 0x40, 0xFF);
    return g;
}

constexpr int SheetCount = 566, SheetsBefore = 3;

static bool IsLarge(int index)
{
    // Steelix, Lugia, Ho-Oh, Wailord, Kyogre to Rayquaza, Dialga, Palkia, Giratina, Arceus
    static const std::set<int> large = {239, 240, 282, 283, 354, 415, 416, 417, 536, 537, 540, 541};
    return large.count(index) || index >= 548;
}

static Image ModdedGame(int skip = -1)
{
    std::vector<Bytes> members;
    members.push_back(Bytes(100, 0x55));
    members.push_back(Sheet(9000, 32, "somebody"));
    members.push_back({});
    for (int i = 0; i < SheetCount + 5; i++)
    {
        if (i != skip) members.push_back(Sheet(i, IsLarge(i) && i < SheetCount ? 64 : 32, "tsure_poke"));
    }
    return Game("data", "mmodel", "mmodel.narc", Narc(members), 0x100);
}

static int IconTestPalette(int icon) { return icon*7 % 3; }

static Image OriginalGame()
{
    std::vector<Bytes> members;
    Bytes colors(0x28 + 0x200);
    PutText(colors, 0, "RLCN");
    PutText(colors, 0x10, "TTLP");
    Put32(colors, 0x18, 3);
    Put32(colors, 0x20, 0x200);
    Put32(colors, 0x24, 0x10);
    for (int i = 0; i < 256; i++) Put16(colors, 0x28 + i*2, TestPalette(7000, i/16, i%16));
    members.push_back(colors);
    for (int i = 1; i < 7; i++) members.push_back(Bytes(16, i));
    for (int i = 0; i < 540; i++)
    {
        Bytes b(0x30 + 0x400);
        PutText(b, 0, "RGCN");
        PutText(b, 0x10, "RAHC");
        Put32(b, 0x1C, 3);
        Put32(b, 0x28, 0x400);
        Put32(b, 0x2C, 0x18);
        // One tile after the other, the second frame after the first
        size_t o = 0x30*2;
        for (int f = 0; f < 2; f++)
        for (int ty = 0; ty < 32; ty += 8)
        for (int tx = 0; tx < 32; tx += 8)
        for (int y = ty; y < ty + 8; y++)
        for (int x = tx; x < tx + 8; x++, o++) b[o/2] |= TestColor(i + 6000, f, y*32 + x) << ((o & 1)*4);
        members.push_back(b);
    }
    Image g = Game("poketool", "icongra", "pl_poke_icon.narc", Narc(members), ProgramSize);
    for (int i = 0; i < 540; i++) g.Data[ProgramStart + 0xF0780 + i] = IconTestPalette(i);
    return g;
}

static bool IconMatches(const FollowerSprite* s, int icon)
{
    if (!s || s->Walks || s->Size != 32 || s->Frames.size() != 2) return false;
    for (int f = 0; f < 2; f++)
    {
        if (s->Frames[f].size() != 32*32) return false;
        for (int p = 0; p < 32*32; p++)
        {
            int c = TestColor(icon + 6000, f, p);
            if (s->Frames[f][p] != (c ? TestPalette(7000, IconTestPalette(icon), c) | 0x8000 : 0)) return false;
        }
    }
    return true;
}

static uint64_t BytesRead = 0;

static FollowerArt::Source From(const Bytes& data, size_t size)
{
    FollowerArt::Source source;
    source.Size = size;
    source.Read = [&data, size](uint64_t offset, void* out, size_t length)
    {
        bool inside = offset <= size && length <= size - offset;
        CHECK(inside);
        if (!inside) return false;
        memcpy(out, data.data() + offset, length);
        BytesRead += length;
        return true;
    };
    return source;
}
static FollowerArt::Source From(const Image& image) { return From(image.Data, image.Data.size()); }

// Uses whatever opened. Only the sanitizers and From() have something to say.
static int Exercise(FollowerArt& art)
{
    int found = 0;
    for (int species : {1, 25, 201, 208, 493, 494})
    {
        const FollowerSprite* s = art.Get(species, species == 201 ? 27 : 0, true, true);
        if (!s) continue;
        found++;
        CHECK(s->Frames.size() == (s->Walks ? 8 : 2));
        for (const auto& f : s->Frames) CHECK(f.size() == (size_t)s->Size*s->Size);
    }
    return found;
}

static void TestSheets(const Image& modded)
{
    FollowerArt art;
    CHECK(!art.HasSprites() && !art.Get(1, 0, false, false));
    BytesRead = 0;
    CHECK(art.OpenSprites(From(modded)) && art.HasSprites() && !art.HasGame());
    CHECK(art.GetError().empty());
    CHECK(BytesRead < 250000 && modded.Data.size() > 2000000);

    // Places in the list, as counted on the real one
    struct { int Species, Form; bool Female; int Index; } places[] =
    {
        {1, 0, false, 0}, {1, 0, true, 0}, {3, 0, false, 2}, {3, 0, true, 3}, {4, 0, false, 4},
        {25, 0, false, 25}, {25, 0, true, 26}, {26, 0, true, 27}, {154, 0, false, 155}, {154, 0, true, 156},
        {155, 0, false, 157}, {172, 0, false, 174}, {172, 1, true, 175}, {173, 0, false, 176},
        {200, 0, false, 203}, {201, 0, false, 204}, {201, 1, false, 205}, {201, 27, false, 231},
        {202, 0, false, 232}, {202, 0, true, 233}, {203, 0, true, 234}, {208, 0, false, 239}, {208, 0, true, 240},
        {209, 0, false, 241}, {214, 0, false, 246}, {214, 0, true, 247}, {215, 0, false, 248}, {249, 0, false, 282},
        {385, 0, false, 418}, {386, 0, false, 419}, {386, 1, false, 420}, {386, 3, false, 422}, {387, 0, false, 423},
        {412, 0, false, 448}, {412, 2, true, 450}, {413, 0, true, 451}, {413, 1, true, 452}, {414, 0, false, 454},
        {415, 0, false, 455}, {415, 0, true, 456}, {416, 0, true, 457}, {422, 1, false, 464}, {423, 0, false, 465},
        {423, 1, true, 466}, {424, 0, false, 467}, {443, 0, false, 486}, {443, 0, true, 487}, {444, 0, true, 489},
        {445, 0, true, 491}, {446, 0, true, 492}, {449, 0, true, 496}, {450, 0, false, 497}, {450, 0, true, 498},
        {451, 0, false, 499}, {479, 0, false, 527}, {479, 1, false, 528}, {479, 5, false, 532}, {480, 0, false, 533},
        {487, 0, false, 540}, {487, 1, false, 541}, {488, 0, true, 542}, {492, 0, false, 546}, {492, 1, false, 547},
        {493, 0, false, 548}, {493, 17, false, 565},
        // Forms that have no sprite of their own
        {1, 5, false, 0}, {201, 28, false, 204}, {201, -1, false, 204}, {493, 18, false, 548}, {421, 1, false, 462},
    };
    for (const auto& p : places)
    {
        int size = IsLarge(p.Index) ? 64 : 32;
        CHECK(Matches(art.Get(p.Species, p.Form, p.Female, false), p.Index, 0, size));
        CHECK(Matches(art.Get(p.Species, p.Form, p.Female, true), p.Index, 1, size));
    }

    // Every sprite belongs to exactly one Pokemon
    std::set<const FollowerSprite*> seen;
    for (int s = 1; s <= 493; s++)
    {
        for (int f = 0; f < 28; f++) { seen.insert(art.Get(s, f, false, false)); seen.insert(art.Get(s, f, true, false)); }
    }
    CHECK(seen.size() == SheetCount && !seen.count(nullptr));
    uint64_t before = BytesRead;
    CHECK(art.Get(77, 0, false, false) == art.Get(77, 0, false, false) && BytesRead == before);

    for (int s : {-1, 0, 494, 495, 496, 100000, INT32_MAX, INT32_MIN}) CHECK(!art.Get(s, 0, false, false));

    // One sprite too few, so all that follow are off by one
    for (int skip : {0, 150, 230, 300, 418, 500, 560})
    {
        CHECK(!art.OpenSprites(From(ModdedGame(skip))) && !art.HasSprites() && !art.GetError().empty());
        CHECK(!art.Get(1, 0, false, false));
    }
}

static void TestIcons(const Image& original, const Image& modded)
{
    FollowerArt art;
    CHECK(art.OpenGame(From(original)) && art.HasGame() && art.GetError().empty());
    struct { int Species, Form, Icon; } places[] =
    {
        {1, 0, 1}, {25, 0, 25}, {493, 0, 493}, {493, 5, 493}, {FollowerArt::Egg, 0, 494}, {FollowerArt::ManaphyEgg, 0, 495},
        {201, 0, 201}, {201, 1, 500}, {201, 27, 526}, {201, 28, 201}, {386, 0, 386}, {386, 1, 496}, {386, 3, 498},
        {412, 1, 527}, {412, 2, 528}, {413, 1, 529}, {413, 2, 530}, {422, 1, 531}, {423, 1, 532}, {479, 1, 535},
        {479, 5, 539}, {487, 1, 533}, {492, 1, 534}, {172, 1, 172}, {25, 3, 25},
    };
    for (const auto& p : places) CHECK(IconMatches(art.Get(p.Species, p.Form, true, true), p.Icon));
    CHECK(!art.Get(0, 0, false, false) && !art.Get(496, 0, false, false));

    // The sprite wins once there is one, and an unreadable one gives the icon
    Image broken = modded;
    size_t index = broken.Archive + 0x1C + (SheetsBefore + 4)*8; // Charmander
    broken.Data[index + 4] = broken.Data[index];
    broken.Data[index + 5] = broken.Data[index + 1];
    broken.Data[index + 6] = broken.Data[index + 2];
    CHECK(art.OpenSprites(From(broken)));
    CHECK(Matches(art.Get(5, 0, false, false), 5, 0, 32));
    CHECK(IconMatches(art.Get(4, 0, false, false), 4));
    CHECK(IconMatches(art.Get(FollowerArt::Egg, 0, false, false), 494));

    // The wrong file in either place, and what was open before is closed
    CHECK(!art.OpenSprites(From(original)) && !art.HasSprites() && art.HasGame());
    CHECK(IconMatches(art.Get(5, 0, false, false), 5));
    CHECK(!art.OpenGame(From(modded)) && !art.HasGame() && !art.Get(5, 0, false, false));

    Image other = original;
    other.Data[0x0F] = 'P';
    CHECK(!art.OpenGame(From(other)) && art.GetError().find("Rev 1") != std::string::npos);
    other = original;
    other.Data[0x1E] = 0;
    CHECK(!art.OpenGame(From(other)));
    other = original;
    other.Data[ProgramStart + 0xF0780 + 300] = 3;
    CHECK(!art.OpenGame(From(other)));
    std::fill_n(other.Data.begin() + ProgramStart + 0xF0780, 540, 0);
    CHECK(!art.OpenGame(From(other)));
}

static bool Open(FollowerArt& art, bool sprites, FollowerArt::Source source)
{
    bool ok = sprites ? art.OpenSprites(std::move(source)) : art.OpenGame(std::move(source));
    CHECK(ok == art.GetError().empty());
    CHECK(ok == (sprites ? art.HasSprites() : art.HasGame()));
    return ok;
}

static void TestDamage(Image image, bool sprites)
{
    FollowerArt art;
    std::mt19937 random(1);
    size_t size = image.Data.size(), names = ProgramStart + (sprites ? 0x100 : ProgramSize);

    // Cut short: at each byte of the tables, then here and there
    std::vector<size_t> cuts;
    for (size_t i = 0; i < 0x202; i += 3) cuts.push_back(i);
    for (size_t i = names; i < image.Archive + 0x40; i++) cuts.push_back(i);
    for (int i = 0; i < 300; i++) cuts.push_back(random() % size);
    for (size_t cut : cuts) CHECK(!Open(art, sprites, From(image.Data, cut)));

    // Shorter than it says, as when a disk is pulled out
    for (int i = 0; i < 300; i++)
    {
        size_t cut = i < 150 ? names + i*4 : random() % size;
        FollowerArt::Source source = From(image);
        source.Read = [&, cut, read = source.Read](uint64_t offset, void* out, size_t length)
        {
            return offset + length <= cut && read(offset, out, length);
        };
        Open(art, sprites, source);
        Exercise(art);
    }

    // Changed bytes, mostly where they matter
    size_t sheets = image.Archive + 0x1C + (sprites ? SheetsBefore + SheetCount + 5 : 547)*8 + 0x18;
    std::vector<std::pair<size_t, size_t>> parts =
    {
        {0, 0x60}, {names, image.Archive - names}, {image.Archive, 0x40}, {image.Archive, sheets - image.Archive},
        {sheets, 0x1800}, {0, size},
    };
    if (sprites) parts.emplace_back(sheets + 100 + 4544, 0x200);
    int opened = 0;
    for (int i = 0; i < 1200; i++)
    {
        std::vector<std::pair<size_t, uint8_t>> undo;
        const auto& part = parts[i % parts.size()];
        for (int n = 1 + random() % 3; n; n--)
        {
            size_t at = part.first + random() % part.second;
            undo.emplace_back(at, image.Data[at]);
            image.Data[at] = random() % 3 ? random() : 0xFF;
        }
        opened += Open(art, sprites, From(image));
        Exercise(art);
        for (; !undo.empty(); undo.pop_back()) image.Data[undo.back().first] = undo.back().second;
    }
    CHECK(opened > 100 && opened < 1100); // both ways were tried

    // Unrelated files
    for (size_t length : {1, 0x1FF, 0x200, 0x10000})
    {
        Bytes noise(length);
        for (uint8_t& b : noise) b = random();
        CHECK(!Open(art, sprites, From(noise, length)));
        std::fill(noise.begin(), noise.end(), 0);
        CHECK(!Open(art, sprites, From(noise, length)));
    }
    CHECK(Open(art, sprites, From(image)) && Exercise(art) >= 5);
}

static void TestFiles(const Image& modded)
{
    namespace fs = std::filesystem;
    fs::path folder = fs::temp_directory_path() / ("follower-art-test-" + std::to_string(std::random_device()()));
    fs::create_directory(folder);
    const std::string name = "Pok\xC3\xA9mon \xE3\x83\x9D\xE3\x82\xB1.nds";
    fs::path file = folder / fs::u8path(name);
    std::ofstream(file, std::ios::binary).write((const char*)modded.Data.data(), modded.Data.size());

    {
        FollowerArt art;
        CHECK(art.OpenSprites(file.u8string()));
        CHECK(Matches(art.Get(25, 0, true, true), 26, 1, 32));
        CHECK(!art.OpenSprites(folder.u8string()) && !art.GetError().empty());
        CHECK(!art.OpenSprites((folder / "missing.nds").u8string()) && !art.GetError().empty());
        CHECK(!art.OpenGame("") && !art.OpenGame("\xFF\xFE"));
    }
    fs::remove_all(folder);
}

int main()
{
    Image modded = ModdedGame(), original = OriginalGame();
    TestSheets(modded);
    TestIcons(original, modded);
    TestDamage(modded, true);
    TestDamage(original, false);
    TestFiles(modded);
    printf("%d checks, %d failed\n", Checks, Failures);
    return Failures != 0;
}
