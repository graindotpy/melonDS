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

// Rare Candies that never run out, the level cap, evolutions without a trade,
// reusable TMs, honey trees without the wait, Rotom at any time of day, a shop with
// berries, free prizes at the Game Corner, and Spiritomb without the Underground. The
// game's half does all of it, see guest/items.c, except for Rotom, the berries, the
// prizes and Spiritomb, which only need changes to the game's files. This one
// passes on the settings, says what the cap is, and compares them with the other players'.

#include "Features.h"

#include <map>
#include "blobs/items.h"
#include "guest/items.h"

namespace Vanilla
{

namespace
{

const char* const kCandies = "Vanilla.InfiniteCandies";
const char* const kLevelCap = "Vanilla.LevelCap";
const char* const kTrades = "Vanilla.TradeEvolutions";
const char* const kTMs = "Vanilla.ReusableTMs";
const char* const kHoney = "Vanilla.InstantHoneyTrees";
const char* const kRotom = "Vanilla.RotomAnyTime";
const char* const kBerries = "Vanilla.BerryShop";
const char* const kPrizes = "Vanilla.FreePrizes";
const char* const kSpiritomb = "Vanilla.SpiritombAlone";

// Parts without any code of ours in the game's memory, so they aren't in guest/items.h
constexpr u32 kPartRotom = 6;
constexpr u32 kPartBerries = 7;
constexpr u32 kPartPrizes = 8;
constexpr u32 kPartSpiritomb = 9;
static_assert(kPartRotom > ITEMS_PART_HONEY, "a part of its own");

class Items : public Feature
{
public:
    int Id() const override { return VP_ID_ITEMS; }
    const char* Label() const override { return "Candies, level cap, evolutions, TMs, honey trees, Rotom, berries, prizes, Spiritomb"; }
    const char* Key() const override { return "Vanilla.Items"; }
    const u8* Code() const override { return VanillaBlobs::items; }
    u32 CodeSize() const override { return sizeof(VanillaBlobs::items); }

    std::vector<Option> Options() const override
    {
        return {
            { kCandies, "Infinite Rare Candies", {}, 1 },
            { kLevelCap, "Level cap", { "Off", "Gyms", "Bosses" }, ITEMS_CAP_OFF },
            { kTrades, "Trade evolutions without trading", {}, 1 },
            { kTMs, "Reusable TMs", {}, 1 },
            { kHoney, "Honey trees without the wait", {}, 1 },
            { kRotom, "Rotom at any time of day", {}, 1 },
            { kBerries, "Berries at the Jubilife Poke Mart", {}, 1 },
            { kPrizes, "Free Game Corner prizes", {}, 1 },
            { kSpiritomb, "Spiritomb without the Underground", {}, 1 },
        };
    }

    u32 Parts(const std::function<int(const std::string&)>& setting) const override
    {
        return (setting(kCandies) ? 1u << ITEMS_PART_CANDY : 0)
            | (CapMode(setting(kLevelCap)) ? 1u << ITEMS_PART_CAP : 0)
            | (setting(kTrades) ? 1u << ITEMS_PART_TRADE : 0)
            | (setting(kTMs) ? 1u << ITEMS_PART_TM : 0)
            | (setting(kHoney) ? 1u << ITEMS_PART_HONEY : 0)
            | (setting(kRotom) ? 1u << kPartRotom : 0)
            | (setting(kBerries) ? 1u << kPartBerries : 0)
            | (setting(kPrizes) ? 1u << kPartPrizes : 0)
            | (setting(kSpiritomb) ? 1u << kPartSpiritomb : 0);
    }

    // The television in the Old Chateau. Its script asks for the time of day, and is
    // done if that is less than 3, the night. Nothing is less than 0. All else stays:
    // one try a day, until Rotom is caught.
    //
    // The left clerk of the Poke Mart in Jubilife City. Their stock is a list of items
    // that ends with 0xFFFF. The new one is too long for the old place, so it goes where
    // ScrCmd_Unused_00C is, a script command that none of the game's scripts has.
    // The shop asks Shop_GetItemPrice (overlay 7) for the price. That one is the same
    // as before, only shorter, to have room for the berries' own price. The price in the
    // item's data stays, so selling a berry still brings 10. No shop of the original
    // sells one of these ten: those in Veilstone's basement start at 159, for 20.
    //
    // The Prize Exchange in Veilstone City. Its script gets the price of a prize in
    // variable 0x8001. It shows that in the list, asks whether the player has as many
    // Coins, and takes them. All three now use variable 0x8009 instead, which the script
    // sets to 0 before it makes the list, and then never uses.
    //
    // The Hallowed Tower on Route 209. Once the Odd Keystone is in it, its script asks how
    // many players one has met in the Underground, and Spiritomb comes if that is at least
    // 32. Now it's at least 0. The count itself, in the save, stays the game's own.
    std::vector<FileChange> FileChanges() const override
    {
        const std::vector<u8> price = { 0x01, 0x80 }, nothing = { 0x09, 0x80 };
        return {
            { "the script of the Old Chateau's television", kPartRotom, 0x39A0EBE, { 3, 0 }, { 0, 0 } },
            { "an unused script command, now what the left clerk in Jubilife sells", kPartBerries, 0x4384C, {}, Halves({
                146, 14,                // Air Mail, Heal Ball: what it had before
                158,                    // Sitrus
                149, 150, 151, 152, 153, 156, 157,      // Cheri, Chesto, Pecha, Rawst, Aspear, Persim, Lum
                0xFFFF }), 0xFB72744C },
            { "where that list is", kPartBerries, 0x104B1C, { 0x78, 0xB9, 0x0E, 0x02 }, { 0x4C, 0xF8, 0x03, 0x02 } },
            { "the price of a berry in a shop", kPartBerries, 0x193130, {}, Halves({
                0x4A0D, 0x5C82,         // r2 = shop->martType
                0x2A03, 0xD019,         // 3, for Battle Points: on to Shop_GetItemBPPrice
                0xB508, 0x1C08,         // push {r3, lr}; r0 = item
                0x2A00, 0xD109,         // not 0, a normal shop: skip to the others
                0x3995, 0x2909, 0xD904,         // item 149 to 158: skip to the berries
                0x2100, 0x220B, 0xF62E, 0xFBA1, // return Item_LoadParam(item, price, heap)
                0xBD08,
                0x2064, 0xBD08,         // the berries: return 100
                0x2A01, 0xD102,         // 1, things for the Underground
                0xF608, 0xFDD0, 0xBD08, // return Good_GetMoneyPrice(item)
                0x0600, 0x0E00, 0xF649, 0xFC85, // seals: return CapsuleMenu_GetSealPrice((u8)item)
                0xBD08 }), 0x9DB7FAED },
            { "the script of the Prize Exchange, the price in the list", kPartPrizes, 0x3992E6D, price, nothing },
            { "the script of the Prize Exchange, whether there are enough Coins", kPartPrizes, 0x3992DBB, price, nothing },
            { "the script of the Prize Exchange, the Coins it takes", kPartPrizes, 0x3992DEC, price, nothing },
            { "the script of the Hallowed Tower", kPartSpiritomb, 0x39B5A56, { 32, 0 }, { 0, 0 } },
        };
    }

    u32 MessageVersion() const override { return 2; }

    void Reset(Context& c) override
    {
        ItemsBox box = {};
        box.capMode = CapMode(c.Setting(kLevelCap));
        c.WriteMailbox(box);
        shownCap = honeyWasted = 0;
    }

    void Frame(Context& c) override
    {
        const ItemsBox box = c.ReadMailbox<ItemsBox>();
        // The game itself doesn't tell. Without the wait it would look like a fault.
        if (box.honeyWasted != honeyWasted) c.Show("The honey didn't attract any Pokemon this time");
        honeyWasted = box.honeyWasted;

        if (!CapMode(c.Setting(kLevelCap))) return;
        const u32 cap = box.cap;
        if (!cap || cap == shownCap) return;
        shownCap = cap;
        // The game restarts after the Hall of Fame, so this outlives a reset. On
        // a save that was already finished there is nothing to say.
        const bool say = cap < 100 || hadCap;
        hadCap = cap < 100;
        if (say) c.Show((cap >= 100) ? "No level cap any more" : "Level cap: " + std::to_string(cap));
    }

    // Everyone keeps their own settings and their own cap, which follows their
    // own badges. But a difference is most likely a mistake, so say it.
    void PeerJoined(Context& c, int) override
    {
        const u8 mine[9] = { (u8)c.Setting(kCandies), (u8)CapMode(c.Setting(kLevelCap)), (u8)c.Setting(kTrades),
            (u8)c.Setting(kTMs), (u8)c.Setting(kHoney), (u8)c.Setting(kRotom),
            (u8)c.Setting(kBerries), (u8)c.Setting(kPrizes), (u8)c.Setting(kSpiritomb) };
        c.Send(mine, sizeof(mine));
    }

    void Receive(Context& c, int role, const u8* data, u32 len) override
    {
        if (len < 5) return;
        std::string text;
        auto add = [&](const std::string& s) { text += (text.empty() ? "" : ". ") + s; };
        auto onOff = [&](const char* name, bool mine, bool theirs)
        {
            if (mine != theirs) add(std::string(name) + (mine ? " off for the other player" : " only on for the other player"));
        };
        onOff("Infinite Rare Candies are", c.Setting(kCandies) != 0, data[0] != 0);
        const int mine = CapMode(c.Setting(kLevelCap)), theirs = CapMode(data[1]);
        if (mine != theirs)
        {
            const std::vector<std::string> names = Options()[1].choices;
            add("Your level cap is set to " + names[mine] + ", the other player's to " + names[theirs]);
        }
        onOff("Trade evolutions without trading are", c.Setting(kTrades) != 0, data[2] != 0);
        onOff("Reusable TMs are", c.Setting(kTMs) != 0, data[3] != 0);
        onOff("Honey trees without the wait are", c.Setting(kHoney) != 0, data[4] != 0);
        // A version from before this one doesn't send it, and there Rotom only comes at night
        onOff("Rotom at any time of day is", c.Setting(kRotom) != 0, len > 5 && data[5] != 0);
        onOff("Berries at the Jubilife Poke Mart are", c.Setting(kBerries) != 0, len > 6 && data[6] != 0);
        onOff("Free Game Corner prizes are", c.Setting(kPrizes) != 0, len > 7 && data[7] != 0);
        onOff("Spiritomb without the Underground is", c.Setting(kSpiritomb) != 0, len > 8 && data[8] != 0);

        // It comes again after every reset or lost message: say it once
        std::string& told = toldAbout[role];
        if (text == told) return;
        told = text;
        if (!text.empty()) c.Show(text);
    }

private:
    static std::vector<u8> Halves(std::initializer_list<u16> list)
    {
        std::vector<u8> out;
        for (u16 v : list) { out.push_back((u8)v); out.push_back((u8)(v >> 8)); }
        return out;
    }

    static int CapMode(int setting) { return (setting > 0 && setting < ITEMS_CAP_CHOICES) ? setting : ITEMS_CAP_OFF; }

    u32 shownCap = 0, honeyWasted = 0;
    bool hadCap = false;
    std::map<int, std::string> toldAbout;
};

}

std::unique_ptr<Feature> MakeItems() { return std::make_unique<Items>(); }

}
