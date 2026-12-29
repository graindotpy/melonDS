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

// The emulator's half of the quick menu. The game's half does everything, see
// guest/menu.c. This one remembers whether the endless Repel is on, in a small file
// next to the save: the save itself stays one of the original game.

#include "Features.h"

#include <filesystem>
#include <fstream>
#include "blobs/menu.h"
#include "guest/menu.h"

namespace Vanilla
{

namespace
{

class Menu : public Feature
{
public:
    int Id() const override { return VP_ID_MENU; }
    const char* Label() const override { return "Quick menu (Select button)"; }
    const char* Key() const override { return "Vanilla.Menu"; }
    const u8* Code() const override { return VanillaBlobs::menu; }
    u32 CodeSize() const override { return sizeof(VanillaBlobs::menu); }

    void Reset(Context& c) override
    {
        MenuBox box = {};
        const std::string path = File(c);
        if (!path.empty())
        {
            std::ifstream f(std::filesystem::u8path(path));
            std::string word;
            box.repel = (f >> word) && word == "repel";
        }
        c.WriteMailbox(box);
        repel = box.repel;
        if (repel) c.Show("Infinite Repel is on");
    }

    void Frame(Context& c) override
    {
        const u32 now = c.ReadMailbox<MenuBox>().repel;
        if (now == repel) return;
        repel = now;
        const std::string path = File(c);
        if (path.empty()) return;
        std::error_code error;
        if (!now)
        {
            std::filesystem::remove(std::filesystem::u8path(path), error);
            return;
        }
        std::ofstream f(std::filesystem::u8path(path), std::ios::trunc);
        f << "repel\n";
        if (!f.flush()) c.Log("could not write " + path);
    }

private:
    u32 repel = 0;

    static std::string File(const Context& c)
    {
        const std::string save = c.SavePath();
        return save.empty() ? save : save + ".menu";
    }
};

}

std::unique_ptr<Feature> MakeMenu() { return std::make_unique<Menu>(); }

}
