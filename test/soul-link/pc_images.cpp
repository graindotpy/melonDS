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

// Writes what is in memory in the stand-in game of pc_fakegame.h, for
// tests/soul-link/test_pc_warning.py, which puts it into the real emulator.
// Each file is the 4 MB of main RAM: <player>-<how many Pokemon are in the PC>.

#include <fstream>

#include "pc_fakegame.h"

int main(int argc, char** argv)
{
    if (argc != 2) { printf("usage: %s <directory>\n", argv[0]); return 1; }

    const char* names[2][3] = {{"STARLY", "SHINX", "CHARMELEON"}, {"BIDOOF", "KRICKETOT", "BUTTERFREE"}};
    for (int player = 0; player < 2; player++)
    {
        FakeGame game;
        FakeMon mons[3];
        for (int i = 0; i < 3; i++)
        {
            mons[i].PID = 0x1000 * (player + 1) + i;
            mons[i].Met = 16 + i;
            mons[i].Name = names[player][i];
            game.AddToParty(mons[i]);
        }
        for (int boxed = 0; boxed <= 3; boxed++)
        {
            if (boxed > 0)
            {
                game.RemoveFromParty(0);
                game.PutInBox(player, boxed, mons[boxed - 1]);
            }
            std::ofstream file(std::string(argv[1]) + (player ? "/guest-" : "/host-") + std::to_string(boxed), std::ios::binary);
            file.write((const char*)game.Ram.data(), game.Ram.size());
            if (!file) { printf("can't write to %s\n", argv[1]); return 1; }
        }
    }
    return 0;
}
