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

// The eight HMs work in the overworld with only their gym badge. All of it
// happens inside the game, see guest/hms.c.

#include "Features.h"
#include "blobs/hms.h"

namespace Vanilla
{

namespace
{

class Hms : public Feature
{
public:
    int Id() const override { return VP_ID_HMS; }
    const char* Label() const override { return "HMs need only the badge"; }
    const char* Key() const override { return "Vanilla.Hms"; }
    const u8* Code() const override { return VanillaBlobs::hms; }
    u32 CodeSize() const override { return sizeof(VanillaBlobs::hms); }
};

}

std::unique_ptr<Feature> MakeHms() { return std::make_unique<Hms>(); }

}
