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

#ifndef VANILLA_TESTS_CONSOLE_H
#define VANILLA_TESTS_CONSOLE_H

// What Runner.cpp (any game) and LinkRunner.cpp (with our features) share

#include <functional>
#include <memory>
#include <vector>

#include "types.h"
#include "NDS.h"

#ifdef _WIN32
#define API extern "C" __declspec(dllexport)
#else
#define API extern "C" __attribute__((visibility("default")))
#endif

struct Console
{
    std::unique_ptr<melonDS::NDS> DS;
    melonDS::u32 SaveWrites = 0;    // how often the game wrote to its save chip
    std::vector<melonDS::u8> State;
    std::shared_ptr<void> Linked;   // LinkRunner.cpp's part, if it opened this
};

// ds_open in two steps. The second also restarts a console: the save chip stays.
std::unique_ptr<Console> InsertCart(const melonDS::u8* rom, melonDS::u32 romLen,
    const melonDS::u8* save, melonDS::u32 saveLen, int jit);
void PowerOn(Console& con, const std::function<void()>& beforeStart = nullptr);

API void ds_frame(Console* con, melonDS::u32 keys, int x, int y);

#endif // VANILLA_TESTS_CONSOLE_H
