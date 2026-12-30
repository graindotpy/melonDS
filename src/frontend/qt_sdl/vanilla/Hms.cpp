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
// happens inside the game, see guest/hms.c. As nobody has to know them any more,
// they can also be forgotten: that only needs two changes to the game's files.

#include "Features.h"
#include "blobs/hms.h"

namespace Vanilla
{

namespace
{

const char* const kForget = "Vanilla.ForgetHms";
constexpr u32 kPartForget = 1;      // without any code of ours in the game's memory

class Hms : public Feature
{
public:
    int Id() const override { return VP_ID_HMS; }
    const char* Label() const override { return "HMs need only the badge"; }
    const char* Key() const override { return "Vanilla.Hms"; }
    const u8* Code() const override { return VanillaBlobs::hms; }
    u32 CodeSize() const override { return sizeof(VanillaBlobs::hms); }

    std::vector<Option> Options() const override { return { { kForget, "HM moves can be forgotten", {}, 1 } }; }

    u32 Parts(const std::function<int(const std::string&)>& setting) const override
    {
        return 1 | (setting(kForget) ? 1u << kPartForget : 0);
    }

    // The game asks which move to forget in two places: in the summary, for TMs, tutors,
    // new levels and evolutions, and on the touch screen of a battle. Both ask Item_IsHMMove,
    // which others need too, such as what decides whether a TM is used up. So that one stays.
    // In SelectMove the jump past the refusal, for other moves, is now always taken.
    // CheckSelectedMoveIsHM (overlay 13) ends with a jump to Item_IsHMMove, and now with a no.
    std::vector<FileChange> FileChanges() const override
    {
        return {
            { "the summary's refusal to forget an HM move", kPartForget, 0x90DD8, {},
                { 0x12, 0xE0 }, 0xECA37D2C },                     // b, was bne
            { "the refusal to forget an HM move in a battle", kPartForget, 0x1C49DA, {},
                { 0x00, 0x20, 0x70, 0x47 }, 0xC3D01260 },         // return 0
        };
    }
};

}

std::unique_ptr<Feature> MakeHms() { return std::make_unique<Hms>(); }

}
