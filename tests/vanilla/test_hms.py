"""Tests of vanilla/Hms.cpp: HMs that need only the badge, and can be forgotten. About five minutes:

    cd tests/vanilla && python3 -m unittest -v test_hms
"""

import unittest

from linked import LinkedPlatinum
from platinum import Platinum, enum, ready_to_travel
from test_items import EXP, LEVEL, RARE_CANDY, Player

ON = {"Vanilla.Hms": 1}
COAL, FOREST, COBBLE, FEN, RELIC, MINE, ICICLE, BEACON = range(8)
IS_EGG, HP = 76, 163      # MON_DATA_...

# Badge, and where to stand, facing north to what is in the way
PLACES = {
    "Rock Smash": (COAL, "OREBURGH_GATE_1F", 12, 11),
    "Cut": (FOREST, "ROUTE_204_NORTH", 181, 679),
    "Surf": (FEN, "ROUTE_208", 412, 723),
    "Strength": (MINE, "OREBURGH_GATE_B1F", 8, 13),
    "Rock Climb": (ICICLE, "MT_CORONET_1F_SOUTH", 27, 10),
}


class Hms(unittest.TestCase):
    def start(self, settings=ON):
        self.game = game = ready_to_travel(1, LinkedPlatinum(settings))
        self.addCleanup(game.close)
        self.save = game.call("SaveData_Ptr")
        self.flags = game.call("SaveData_GetVarsFlags", self.save)
        self.party = game.call("SaveData_GetParty", self.save)
        game.call("SystemVars_SetPlayerStarter", self.flags, 387)    # or there is no party menu
        for town in ("JUBILIFE_CITY", "SANDGEM_TOWN"):
            game.call("TryUnlockFlyLocationByMap", game.field, enum("map_headers")["MAP_HEADER_" + town])
        return game

    def badge(self, *badges):
        for badge in badges:
            self.game.call("TrainerInfo_SetBadge", self.game.call("SaveData_GetTrainerInfo", self.save), badge)

    def mon(self, slot): return self.game.call("Party_GetPokemonBySlotIndex", self.party, slot)

    def go(self, name, x, z, direction=0):
        self.game.warp("MAP_HEADER_" + name, x, z, direction)
        self.game.run(30)

    def finish(self, key="a"):
        """Through whatever is on the screen, until the player can walk"""
        for _ in range(60):
            self.game.press(key, 4, 26)
            if self.game.walking():
                return self.game.run(10)
        self.fail("the game didn't go on")

    def passes(self, name, z):
        """Whether A and then up get the player past the obstacle"""
        self.finish()
        self.game.run(40, "up")
        self.game.run(20)
        self.assertTrue(self.game.walking(), name)
        return self.game.location()[2] < z

    def party_menu(self, slot=0):
        """What the menu of a Pokemon offers, by the names of the game's functions"""
        game = self.game
        self.assertTrue(game.walking())
        game.press("x", 4, 40)
        game.press("a", 4, 150)
        for _ in range(slot):
            game.press("right", 4, 20)
        game.press("a", 4, 50)
        process = game.u32(game.u32(game.field) + 4)
        menu, app = game.u32(process + 0x18), game.u32(process + 0x1C)
        self.assertEqual(game.u32(app + 0x5A4), menu)
        names = {game.sym(n): n[len("PartyMenu_Select"):] for n in (
            "PartyMenu_SelectCut", "PartyMenu_SelectFly", "PartyMenu_SelectSurf", "PartyMenu_SelectDefog",
            "PartyMenu_SelectSummary", "PartyMenu_SelectSwitch", "PartyMenu_SelectItem")}
        for at in range(app + 0x5A8, app + 0x900, 4):       # its StringList: pairs of text and function
            choices = game.u32(at)
            if choices >> 24 == 2 and names.get(game.u32(choices + 4) & ~1) == "Summary":
                out = []
                while game.u32(choices + 8 * len(out)) >> 24 == 2 and len(out) < 9:
                    out.append(names.get(game.u32(choices + 8 * len(out) + 4) & ~1, "Cancel"))
                    if out[-1] == "Cancel":
                        break
                return out
        self.fail("there is no menu")

    def close_menu(self):
        self.finish("b")

    def knows(self, slot, *moves):
        for n, move in enumerate(moves):
            self.game.call("Pokemon_ResetMoveSlot", self.mon(slot), move, n)

    # ---- the ones that start with A ----
    def test_with_the_badge(self):
        self.start()
        for name, (badge, place, x, z) in PLACES.items():
            with self.subTest(name):
                self.go(place, x, z)
                self.assertFalse(self.passes(name, z), "without the badge")
                self.badge(badge)
                self.go(place, x, z)
                self.assertTrue(self.passes(name, z), "with the badge")

    def test_switched_off(self):
        self.start({})
        self.badge(*range(8))
        for name, (badge, place, x, z) in PLACES.items():
            with self.subTest(name):
                self.go(place, x, z)
                self.assertFalse(self.passes(name, z))
        self.go("ROUTE_202", 170, 830)
        self.assertNotIn("Fly", self.party_menu())

    def test_waterfall(self):
        game = self.start()
        self.badge(FEN)
        self.go("ROUTE_208", 412, 723)
        self.finish()
        game.run(200, "up")
        game.run(20)
        self.assertEqual(game.location()[2], 712)           # below it, on the water
        self.finish()
        self.assertEqual(game.location()[2], 712)
        self.badge(BEACON)
        self.finish()
        self.assertEqual(game.location()[2], 710)
        game.run(60, "down")                                # and down again without asking
        game.until("the bottom", game.walking, 600)
        self.assertGreater(game.location()[2], 711)

    def test_who_does_it(self):
        """The first who can, unless somebody knows the move"""
        game = self.start()
        self.badge(FOREST)
        helper = lambda move: game.call(self.hook(0x021D2832), self.party, move)
        self.assertEqual(helper(15), 0)
        self.set(0, HP, 0)
        self.assertEqual(helper(15), 1)
        self.set(1, IS_EGG, 1)
        self.assertEqual(helper(15), 2)
        self.set(2, HP, 0)
        self.assertEqual(helper(15), 0)                     # all fainted: still not the egg
        self.knows(2, 15)
        self.assertEqual(helper(15), 2)
        self.assertEqual(helper(57), 0xFF)                  # Surf's badge isn't there
        self.assertEqual(helper(148), 0xFF)                 # Flash isn't an HM in this game

    def set(self, slot, what, value):
        self.game.w32(0x023DEE00, value)
        self.game.call("Pokemon_SetValue", self.mon(slot), what, 0x023DEE00)

    def hook(self, site):
        """Where the call at site goes"""
        a, b = self.game.u16(site), self.game.u16(site + 2)
        offset = (a & 0x7FF) << 12 | (b & 0x7FF) << 1
        return (site + 4 + offset - (offset >> 22 << 23)) & 0xFFFFFFFF

    def test_the_rival_at_the_library_still_wants_the_hm(self):
        """He lets the player on in the story with HM04 or a Pokemon that knows
        Strength, and asks for that in the same way as the boulders do"""
        game = self.start()
        self.badge(MINE)
        hidden = enum("vars_flags")["FLAG_HIDE_CANALAVE_CITY_RIVAL_LIBRARY"]
        game.call("VarsFlags_ClearFlag", self.flags, hidden)
        self.go("CANALAVE_CITY", 37, 720)
        self.finish()
        self.assertEqual(game.call("VarsFlags_CheckFlag", self.flags, hidden), 0)
        game.give_item("ITEM_HM04")
        self.finish()
        self.assertEqual(game.call("VarsFlags_CheckFlag", self.flags, hidden), 1)   # he went in

    # ---- Fly and Defog, in the party menu ----
    def test_fly(self):
        game = self.start()
        plain = ["Summary", "Switch", "Item", "Cancel"]
        self.assertEqual(self.party_menu(), plain)
        self.close_menu()
        self.badge(COBBLE, RELIC)
        for slot in (2, 0):
            self.assertEqual(self.party_menu(slot), ["Summary", "Fly"] + plain[1:])     # and no fog here
            self.close_menu()
        self.party_menu()
        game.press("down")
        game.press("a", 4, 200)
        game.press("up", 4, 30)                             # from Route 202 to Jubilife City on the map
        game.press("a", 4, 60)
        self.finish()
        self.assertEqual(game.location()[0], enum("map_headers")["MAP_HEADER_JUBILIFE_CITY"])

    def test_moves_that_are_known(self):
        self.start()
        self.badge(COBBLE)
        self.knows(0, 19, 15)
        self.assertEqual(self.party_menu(), ["Summary", "Fly", "Cut", "Switch", "Item", "Cancel"])
        self.close_menu()
        self.knows(0, 15, 57, 432, 15)                      # full: the game has room for four
        self.assertEqual(len(self.party_menu()), 8)
        self.close_menu()
        self.set(0, IS_EGG, 1)
        self.assertNotIn("Fly", self.party_menu())

    def test_defog(self):
        game = self.start()
        self.go("MT_CORONET_B1F", 16, 16)
        self.assertNotIn("Defog", self.party_menu())
        self.close_menu()
        self.badge(RELIC)
        self.assertEqual(self.party_menu()[1], "Defog")
        game.press("down")
        game.press("a", 4, 60)
        self.finish()
        self.assertEqual(game.call("SystemFlag_CheckDefogActive", self.flags), 1)
        self.assertNotIn("Defog", self.party_menu())

    # ---- the rest of the game ----
    def test_without_a_badge_the_game_is_the_same(self):
        games = [ready_to_travel(1, LinkedPlatinum(settings)) for settings in (ON, {})]
        for game in games:
            self.addCleanup(game.close)
            game.start_battle(species=399, level=5)
            game.remove_agent()
        for n in range(60):
            for game in games:
                game.press(("a", "down", "a", "x", "b", "up")[n % 6], 4, 26)
            self.assertEqual(games[0].rng(), games[1].rng())
            self.assertEqual(games[0].save_body(), games[1].save_body())

    def test_the_plain_game_goes_on_from_the_water(self):
        game = self.start()
        self.badge(FEN)
        self.go("ROUTE_208", 412, 723)
        self.finish()
        game.save()
        plain = Platinum(game.save_chip())
        self.addCleanup(plain.close)
        plain.continue_game()
        self.assertEqual(plain.location()[:3], game.location()[:3])
        plain.run(40, "down")
        plain.run(60)
        self.assertGreaterEqual(plain.location()[2], 723)   # on land


class Forget(unittest.TestCase):
    """HM moves are forgotten like any other, wherever the game asks which one"""
    MOVES = [enum("moves")["MOVE_" + m] for m in ("SURF", "CUT", "FLY", "STRENGTH")]
    FRUSTRATION, ROCK_SMASH = enum("moves")["MOVE_FRUSTRATION"], enum("moves")["MOVE_ROCK_SMASH"]
    OFF = {"Vanilla.Hms": 1, "Vanilla.ForgetHms": 0}
    PLAIN = {"Vanilla.Hms": 0, "Vanilla.Items": 1, "Vanilla.ReusableTMs": 0}      # the original's way

    def start(self, settings=ON):
        me = Player(settings)
        self.addCleanup(me.game.close)
        me.start_again()
        me.game.call("Options_SetTextSpeed", me.game.call("SaveData_GetOptions", me.save), 2)
        for n, move in enumerate(self.MOVES):
            me.game.call("Pokemon_ResetMoveSlot", me.mon(0), move, n)
        return me

    def forgets(self, me, slot=0, presses=60):
        """In the bag, A until the first Pokemon forgot the move in this slot, and what it knows then"""
        game, mon = me.game, me.mon(0)
        for _ in range(presses):
            if me.moves(mon) != self.MOVES:
                break
            choosing = self.choosing(game)
            if choosing is not None and choosing != slot:
                game.press("down", 3, 27)
            else:
                game.press("a", 3, 27)
        return me.moves(mon)

    def choosing(self, game):
        """The line in the summary screen where a move is chosen, if that is there"""
        process = game.u32(game.u32(game.field) + 4)
        if not process or game.u32(process) != game.u32(game.sym("gPokemonSummaryScreenApp")):
            return None
        data = game.u32(process + 0x1C)
        return game.u8(data + self.CURSOR) & 15 if data else None
    CURSOR = 0x6A5

    def tm(self, me, name):
        item = enum("items")["ITEM_" + name]
        me.game.call("Bag_TryAddItem", me.bag, item, 1, 11)
        me.open_bag(3)
        return item

    def test_for_a_tm(self):
        me = self.start(self.PLAIN | ON)
        item = self.tm(me, "TM21")
        self.assertEqual(self.forgets(me), [self.FRUSTRATION] + self.MOVES[1:])
        me.leave_menus()
        self.assertEqual(me.count(item), 0)                 # the TM is used up, as always

    def test_for_an_hm(self):
        me = self.start()
        item = self.tm(me, "HM06")
        self.assertEqual(self.forgets(me), [self.ROCK_SMASH] + self.MOVES[1:])
        me.leave_menus()
        self.assertEqual(me.count(item), 1)                 # and the HM isn't

    def test_any_of_the_four(self):
        for slot in (1, 3):
            with self.subTest(slot):
                me = self.start()
                self.tm(me, "TM21")
                want = self.MOVES[:]
                want[slot] = self.FRUSTRATION
                self.assertEqual(self.forgets(me, slot), want)

    def level_up(self, me):
        """The first Pokemon is one point from the level where it learns Razor Leaf"""
        mon, level = me.mon(0), 13
        me.set(mon, EXP, me.base_exp(mon, level) - 1)
        for n, move in enumerate(self.MOVES):
            me.game.call("Pokemon_ResetMoveSlot", mon, move, n)
        self.assertEqual(me.get(mon, LEVEL), level - 1)

    def test_at_a_new_level(self):
        me = self.start(self.PLAIN | ON)
        self.level_up(me)
        me.game.call("Bag_TryRemoveItem", me.bag, enum("items")["ITEM_POTION"], 20, 11)
        me.game.call("Bag_TryAddItem", me.bag, RARE_CANDY, 1, 11)
        me.open_medicine()
        self.assertEqual(self.forgets(me), [enum("moves")["MOVE_RAZOR_LEAF"]] + self.MOVES[1:])

    def on_with_a(self, me, presses):
        """Whether the battle ends"""
        for _ in range(presses):
            if me.game.walking():
                return True
            me.game.press("a", 3, 27)
        return False

    def battle(self, settings):
        me = self.start(settings)
        self.level_up(me)
        me.game.start_battle(species=enum("species")["SPECIES_BIDOOF"], level=5)
        me.game.run(120)
        return me

    def test_in_a_battle(self):
        me = self.battle(ON)
        self.assertTrue(self.on_with_a(me, 140))
        self.assertEqual(me.get(me.mon(0), LEVEL), 13)
        self.assertEqual(me.moves(me.mon(0)), [enum("moves")["MOVE_RAZOR_LEAF"]] + self.MOVES[1:])

    # ---- off: the original's refusal ----
    def off_in_a_battle(self, settings):
        me = self.battle(settings)
        self.assertFalse(self.on_with_a(me, 140))       # it keeps saying no
        me.game.press("b", 3, 60)                       # back to the four moves
        me.game.press("b", 3, 120)                      # none of them
        self.assertTrue(self.on_with_a(me, 40))
        self.assertEqual(me.get(me.mon(0), LEVEL), 13)
        self.assertEqual(me.moves(me.mon(0)), self.MOVES)

    def test_off_in_a_battle(self): self.off_in_a_battle(self.OFF)
    def test_all_off_in_a_battle(self): self.off_in_a_battle(self.PLAIN)

    def test_off(self):
        for settings in (self.OFF, self.PLAIN):
            with self.subTest(settings):
                me = self.start(settings)
                item = self.tm(me, "TM21")
                self.assertEqual(self.forgets(me), self.MOVES)
                self.assertEqual(self.choosing(me.game), 0)     # still asking for another one
                self.assertEqual(me.count(item), 1)


if __name__ == "__main__":
    unittest.main()
