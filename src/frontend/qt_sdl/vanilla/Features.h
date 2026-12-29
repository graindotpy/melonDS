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

#ifndef VANILLA_FEATURES_H
#define VANILLA_FEATURES_H

#include <memory>

#include "Feature.h"

namespace Vanilla
{

// Every feature there is. Each has its own .cpp, and a line in Features.cpp.
std::unique_ptr<Feature> MakeMultiplayer();
std::unique_ptr<Feature> MakeItems();
std::unique_ptr<Feature> MakeHms();
std::unique_ptr<Feature> MakeRules();
std::unique_ptr<Feature> MakeFollowers();
std::unique_ptr<Feature> MakeMenu();

}

#endif // VANILLA_FEATURES_H
