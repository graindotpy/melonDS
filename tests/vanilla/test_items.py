#!/usr/bin/env python3
"""Tests for the "items" feature in the real game: Rare Candies that never run
out, the level cap, evolutions without a trade, reusable TMs, honey trees
without the wait, Rotom at any time of day, the shop with berries, free prizes at
the Game Corner, and Spiritomb without the Underground. See README.md.

    cd tests/vanilla && python3 -m unittest -v test_items
"""

import struct
import unittest

from linked import LinkedPlatinum, Pair
from platinum import GUEST, Platinum, enum, ready_to_travel

OFF, GYMS, BOSSES = 0, 1, 2
MON = 236                       # bytes of a Pokemon in the party
EXP, LEVEL, PID, SPECIES, ITEM, HP, HP_EV = 8, 161, 0, 5, 6, 163, 13
MOVE, MOVE_PP, PP_UPS = 54, 58, 62
RARE_CANDY = enum("items")["ITEM_RARE_CANDY"]
BLOCK, BLOCK_END = 0x023C1000, 0x023C5000

# The best Pokemon of the next leader by badges, then Cynthia's
GYM_CAPS = [14, 22, 26, 32, 37, 41, 44, 50, 62]
GYM_ORDER = [0, 1, 4, 2, 3, 5, 6, 7]
# What the story sets after each fight, and the cap from then on
STORY = [("var", 16518, 2, 9), ("var", 16520, 1, 14), ("badge", 0, 1, 17), ("var", 16521, 2, 22), ("badge", 1, 1, 23),
         ("flag", 129, 1, 26), ("badge", 4, 1, 27), ("var", 16507, 2, 32), ("badge", 2, 1, 36), ("var", 16508, 2, 37),
         ("badge", 3, 1, 37), ("var", 16500, 1, 38), ("var", 16504, 1, 41), ("badge", 5, 1, 41), ("flag", 318, 1, 41),
         ("flag", 186, 1, 44), ("badge", 6, 1, 46), ("var", 16598, 1, 46), ("flag", 173, 1, 46), ("var", 16536, 2, 48),
         ("var", 16469, 10, 50), ("badge", 7, 1, 51), ("var", 16623, 1, 62), ("flag", 176, 1, 62), ("flag", 180, 1, 62),
         ("flag", 2404, 1, 100)]

PLAIN = {"KADABRA": "ALAKAZAM", "MACHOKE": "MACHAMP", "GRAVELER": "GOLEM", "HAUNTER": "GENGAR"}
HELD = [("POLIWHIRL", "KINGS_ROCK", "POLITOED"), ("ONIX", "METAL_COAT", "STEELIX"), ("SCYTHER", "METAL_COAT", "SCIZOR"),
        ("RHYDON", "PROTECTOR", "RHYPERIOR"), ("SEADRA", "DRAGON_SCALE", "KINGDRA"),
        ("ELECTABUZZ", "ELECTIRIZER", "ELECTIVIRE"), ("MAGMAR", "MAGMARIZER", "MAGMORTAR"),
        ("PORYGON", "UPGRADE", "PORYGON2"), ("PORYGON2", "DUBIOUS_DISC", "PORYGON_Z"),
        ("DUSCLOPS", "REAPER_CLOTH", "DUSKNOIR"), ("CLAMPERL", "DEEPSEATOOTH", "HUNTAIL"),
        ("CLAMPERL", "DEEPSEASCALE", "GOREBYSS")]
BY_LEVEL, BY_TRADE, BY_ITEM = 0, 1, 3


def items(candies=0, cap=OFF, trades=0, tms=0, honey=0, rotom=0, berries=0, prizes=0, spiritomb=0):
    return {"Vanilla.Items": 1, "Vanilla.InfiniteCandies": candies, "Vanilla.LevelCap": cap,
            "Vanilla.TradeEvolutions": trades, "Vanilla.ReusableTMs": tms, "Vanilla.InstantHoneyTrees": honey, "Vanilla.RotomAnyTime": rotom,
            "Vanilla.BerryShop": berries, "Vanilla.FreePrizes": prizes, "Vanilla.SpiritombAlone": spiritomb}


class Player:
    """What the tests do in a game, through the game's own functions"""

    def __init__(self, settings, seed=1):
        self.game = ready_to_travel(seed, LinkedPlatinum(settings))
        self.find()

    def find(self):
        self.save = self.game.call("SaveData_Ptr")
        self.bag = self.game.call("SaveData_GetBag", self.save)
        self.trainer = self.game.call("SaveData_GetTrainerInfo", self.save)
        self.flags = self.game.call("SaveData_GetVarsFlags", self.save)
        self.party = self.game.call("SaveData_GetParty", self.save)

    def start_again(self):
        """Saves, and reads the game anew. ready_to_travel() begins with a savestate of the
        original's code, which only gets the hooks, not what Feature::FileChanges does to code."""
        self.game.save()
        self.game.restart()
        self.game.continue_game()
        self.game.run(150)              # start_battle() can't come while the place's name is still shown
        self.game.install_agent()
        self.find()

    def mon(self, slot): return self.game.call("Party_GetPokemonBySlotIndex", self.party, slot)
    def get(self, mon, what): return self.game.call("Pokemon_GetValue", mon, what, 0)

    def set(self, mon, what, value):
        self.game.w32(GUEST + 0x800, value)
        self.game.call("Pokemon_SetValue", mon, what, GUEST + 0x800)
        if what == EXP:
            self.game.call("Pokemon_CalcLevelAndStats", mon)

    def base_exp(self, mon, level):
        return self.game.call("Pokemon_GetSpeciesBaseExpAt", self.get(mon, SPECIES), level)

    def count(self, item): return self.game.call("Bag_GetItemQuantity", self.bag, item, 11)
    def candies(self): return self.count(RARE_CANDY)

    def reach(self, kind, number, value):
        if kind == "badge":
            self.game.call("TrainerInfo_SetBadge", self.trainer, number)
        elif kind == "flag":
            self.game.call("VarsFlags_SetFlag", self.flags, number)
        else:
            at = self.game.call("VarsFlags_GetVarAddress", self.flags, number)
            self.game.write(at, struct.pack("<H", value))

    def candy_works(self, mon):
        return self.game.call("Pokemon_CheckItemEffects", mon, RARE_CANDY, 0, 11) & 0xFF

    def cap(self, mon):
        """The first level at which a candy has no effect"""
        low, high = 1, 100
        while low < high:
            level = (low + high) // 2
            self.set(mon, EXP, self.base_exp(mon, level))
            low, high = (level + 1, high) if self.candy_works(mon) else (low, level)
        return low

    def open_bag(self, pocket):
        self.game.write(self.game.u32(self.game.field + 0x98), bytes(20))      # the bag's first pocket and line
        self.game.write(self.game.field + 0x90, bytes(4))                       # the menu's first line
        self.game.press("x", 3, 30)
        self.game.press("a", 3, 110)            # Bag comes first, as this player has no Pokedex yet
        assert self.game.u32(self.game.u32(self.game.field) + 4), "the bag is open"
        for _ in range(pocket):
            self.game.press("right", 3, 50)

    def open_medicine(self): self.open_bag(1)

    def press_a_until(self, done, most=60):
        for _ in range(most):
            if done():
                return
            self.game.press("a", 3, 27)
        raise TimeoutError("it didn't happen")

    def teach(self, mon, move):
        """The first TM in the bag to the first Pokemon, over its first move if it has four"""
        self.open_bag(3)
        self.press_a_until(lambda: move in self.moves(mon))
        self.leave_menus()

    def moves(self, mon): return [self.get(mon, MOVE + n) for n in range(4)]
    def pp(self, mon): return [self.get(mon, MOVE_PP + n) for n in range(4)]

    def leave_menus(self):
        for _ in range(60):
            if self.game.walking():
                return
            self.game.press("b", 3, 27)
        raise TimeoutError("still in a menu")

    def win(self, species=396, level=2):
        self.game.start_battle(species=species, level=level)
        self.game.run(120)
        for _ in range(900):
            if self.game.walking():
                return
            self.game.press("a", 3, 9)
        raise TimeoutError("the battle didn't end")


class Candies(unittest.TestCase):
    def test_never_runs_out(self):
        me = Player(items(candies=1))
        self.assertEqual(me.candies(), 0)
        me.open_medicine()
        self.assertEqual(me.candies(), 1, "one is there when the bag opens")
        me.leave_menus()
        me.game.call("Bag_TryRemoveItem", me.bag, enum("items")["ITEM_POTION"], 20, 11)     # so that it's on top
        mon, before = me.mon(0), me.get(me.mon(0), LEVEL)
        for n in (1, 2):
            me.open_medicine()
            me.game.press("a", 3, 40)       # the candy
            me.game.press("a", 3, 100)      # Use
            for _ in range(20):             # on the first one, and through the messages
                if me.get(mon, LEVEL) == before + n:
                    break
                me.game.press("a", 3, 27)
            me.leave_menus()
            self.assertEqual(me.get(mon, LEVEL), before + n)
            self.assertEqual(me.candies(), 1)

    def test_off(self):
        me = Player(items(cap=GYMS, trades=1))
        me.open_medicine()
        me.leave_menus()
        self.assertEqual(me.candies(), 0)


class LevelCap(unittest.TestCase):
    def test_gyms(self):
        me = Player(items(cap=GYMS))
        mon = me.mon(0)
        self.assertEqual(me.cap(mon), GYM_CAPS[0])
        for badge, cap in zip(GYM_ORDER, GYM_CAPS[1:]):
            me.reach("badge", badge, 1)
            self.assertEqual(me.cap(mon), cap)
        me.reach("flag", 2404, 1)
        self.assertEqual(me.cap(mon), 100)
        me.game.run(60)
        self.assertEqual(me.game.shown()[-1], "No level cap any more")

    def test_bosses(self):
        me = Player(items(cap=BOSSES))
        mon, before = me.mon(0), 9
        self.assertEqual(me.cap(mon), before)
        for kind, number, value, cap in STORY:
            if kind == "var":
                me.reach(kind, number, value - 1)
                self.assertEqual(me.cap(mon), before, "too early: %s %d" % (kind, number))
            me.reach(kind, number, value)
            self.assertEqual(me.cap(mon), cap, "%s %d" % (kind, number))
            before = cap

    def test_other_features_can_ask_for_it(self):
        for cap, want in ((OFF, 100), (GYMS, 14), (BOSSES, 9)):
            me = Player(items(cap=cap, candies=1))
            self.assertEqual(me.game.call(me.game.u32(BLOCK + 48)), want)      # ITEMS_LEVEL_CAP

    def test_fainted_at_the_cap_stays_so(self):
        me = Player(items(cap=GYMS))
        mon = me.mon(1)
        me.set(mon, EXP, me.base_exp(mon, 14))
        me.set(mon, HP, 0)
        self.assertFalse(me.candy_works(mon))

    def battle(self, cap, exp_of):
        me = Player(items(cap=cap, candies=1))
        mon = me.mon(0)
        me.set(mon, EXP, exp_of(me, mon))
        before = [me.get(mon, what) for what in (EXP, LEVEL)] + [sum(me.get(mon, HP_EV + n) for n in range(6))]
        most = me.base_exp(mon, 14)
        me.win()
        after = [me.get(mon, what) for what in (EXP, LEVEL)] + [sum(me.get(mon, HP_EV + n) for n in range(6))]
        self.assertEqual(after[2], before[2] + 1, "effort values as always")
        return before, after, most

    def test_battle_stops_at_the_cap(self):
        almost = lambda me, mon: me.base_exp(mon, 14) - 1
        _, after, most = self.battle(GYMS, almost)
        self.assertEqual(after[:2], [most, 14])
        _, after, most = self.battle(OFF, almost)
        self.assertGreater(after[0], most)

    def test_battle_at_or_over_the_cap(self):
        for level in (14, 20):
            before, after, _ = self.battle(GYMS, lambda me, mon: me.base_exp(mon, level) + 7)
            self.assertEqual(after[:2], before[:2])


class TradeEvolutions(unittest.TestCase):
    def check(self, on):
        me = Player(items(trades=on, candies=1))
        species, item = enum("species"), enum("items")

        def target(name, level, held, how, param=0):
            mon = me.game.call("Pokemon_New", 11)
            me.game.call("Pokemon_InitWith", mon, species["SPECIES_" + name], level, 32, 0, 0, 0, 0)
            if held:
                me.set(mon, ITEM, item["ITEM_" + held])
            got = me.game.call("Pokemon_GetEvolutionTargetSpecies", 0, mon, how, param, 0) & 0xFFFF
            me.game.call("Heap_Free", mon)
            return got

        def expect(to, *args):
            self.assertEqual(target(*args), species["SPECIES_" + to] if to else 0, args)

        stone = item["ITEM_WATER_STONE"]
        for name, to in PLAIN.items():
            expect(None, name, 36, None, BY_LEVEL)
            expect(on and to, name, 37, None, BY_LEVEL)
            expect(None, name, 60, "EVERSTONE", BY_LEVEL)
            expect(to, name, 5, None, BY_TRADE)
        expect("ALAKAZAM", "KADABRA", 20, "EVERSTONE", BY_TRADE)
        for name, held, to in HELD:
            expect(on and to, name, 20, held, BY_LEVEL)
            expect(None, name, 60, None, BY_LEVEL)
            expect(None, name, 60, "POTION", BY_LEVEL)
            expect(to, name, 20, held, BY_TRADE)
            expect(None, name, 20, None, BY_TRADE)
        expect(on and "SLOWKING", "SLOWPOKE", 20, None, BY_ITEM, stone)
        expect(None, "SLOWPOKE", 36, "KINGS_ROCK", BY_LEVEL)
        expect("SLOWBRO", "SLOWPOKE", 37, "KINGS_ROCK", BY_LEVEL)
        expect("SLOWKING", "SLOWPOKE", 20, "KINGS_ROCK", BY_TRADE)
        expect("POLIWRATH", "POLIWHIRL", 20, None, BY_ITEM, stone)

    def test_on(self): self.check(1)
    def test_off(self): self.check(0)


class TMs(unittest.TestCase):
    def play(self, on):
        """Teaches three moves, and gives the count of TMs and the PP after each"""
        me = Player(items(tms=on, candies=1))
        item, move = enum("items"), enum("moves")
        mon, result = me.mon(0), []         # Turtwig, with three moves at this level
        self.assertEqual(me.moves(mon)[3], 0)
        # In an empty place, over a move with little PP left, over one with more than the new one can have
        for tm, name, left in (("TM21", "FRUSTRATION", 7), ("TM22", "SOLAR_BEAM", 3), ("TM27", "RETURN", 35)):
            me.game.call("Bag_TryAddItem", me.bag, item["ITEM_" + tm], 1, 11)
            me.set(mon, MOVE_PP, left)
            me.set(mon, PP_UPS, 2)
            before = me.moves(mon)
            slot = before.index(0) if 0 in before else 0
            me.teach(mon, move["MOVE_" + name])
            before[slot] = move["MOVE_" + name]
            self.assertEqual(me.moves(mon), before)
            result.append((me.count(item["ITEM_" + tm]), me.pp(mon)[slot], me.get(mon, PP_UPS + slot)))
            me.game.call("Bag_TryRemoveItem", me.bag, item["ITEM_" + tm], 1, 11)
        # A move learned by levelling up is as new
        me.set(mon, MOVE_PP, 3)
        me.game.call("Bag_TryRemoveItem", me.bag, item["ITEM_POTION"], 20, 11)
        me.open_medicine()
        me.press_a_until(lambda: move["MOVE_RAZOR_LEAF"] in me.moves(mon))
        me.leave_menus()
        self.assertEqual((me.moves(mon)[0], me.pp(mon)[0]), (move["MOVE_RAZOR_LEAF"], 25))
        return result

    def test_on(self): self.assertEqual(self.play(1), [(1, 20, 0), (1, 3, 0), (1, 20, 0)])
    def test_off(self): self.assertEqual(self.play(0), [(0, 20, 0), (0, 10, 0), (0, 20, 0)])

    def test_again_on_another(self):
        me = Player(items(tms=1))
        tm, move = enum("items")["ITEM_TM21"], enum("moves")["MOVE_FRUSTRATION"]
        me.game.call("Bag_TryAddItem", me.bag, tm, 1, 11)
        me.teach(me.mon(0), move)
        me.game.call("Party_SwapSlots", me.party, 0, 1)
        self.assertNotIn(move, me.moves(me.mon(0)))
        me.teach(me.mon(0), move)
        self.assertEqual(me.count(tm), 1)


class HoneyTrees(unittest.TestCase):
    HONEY = enum("items")["ITEM_HONEY"]

    def at_the_tree(self, on, honey=1, minutes=0, roll=None):
        """On Route 207. minutes: what is left of an earlier honey, and roll: the
        random number out of 100 that decides which Pokemon can come"""
        self.me = me = Player(items(candies=1, honey=on))
        self.game = game = me.game
        game.quiet()                    # with a Pokemon that beats anything
        if honey:
            game.give_item("ITEM_HONEY", honey)
        game.warp("MAP_HEADER_ROUTE_207", 310, 710, 0)
        game.run(60)
        self.tree = game.call("SpecialEncounter_GetHoneyTree", 3, game.call("SpecialEncounter_GetPlayerHoneyTreeStates",
                              game.call("SaveData_GetSpecialEncounters", me.save)))
        if minutes:
            game.write(self.tree, struct.pack("<i4B", minutes, 1, 0, 1, 1))
        if roll is not None:
            self.roll(roll)

    def roll(self, value):
        seed = next(n for n in range(1 << 32) if ((n * 0x41C64E6D + 0x6073 & 0xFFFFFFFF) >> 16) // 656 == value)
        self.game.w32(self.game.sym("sLCRNGState"), seed)

    def minutes(self): return self.game.u32(self.tree)
    def in_battle(self): return self.game.u32(self.game.u32(self.game.field) + 4) != 0

    def press_on(self, presses=20):
        """Talks to the tree, says yes, and tells whether that ends in a battle"""
        for _ in range(presses):
            self.game.press("a", 3, 27)
            if self.in_battle():
                return True
            if self.game.walking():
                return False
        raise TimeoutError("still talking")

    def end_battle(self):
        """Wins it, up to the overworld or the tree's next question"""
        for _ in range(900):
            if not self.in_battle() and self.game.u32(self.game.u32(self.game.field)):
                return
            self.game.press("a", 3, 9)
        raise TimeoutError("the battle didn't end")

    def test_straight_away(self):
        self.at_the_tree(1)
        self.assertTrue(self.press_on())
        self.assertEqual(self.minutes(), 0)
        self.end_battle()
        self.game.run(200)
        self.assertTrue(self.game.walking(), "no honey left, so it asks for no more")
        self.assertEqual(self.me.count(self.HONEY), 0)
        self.assertFalse(self.press_on(), "the tree is bare again")

    def test_off(self):
        self.at_the_tree(0)
        self.assertFalse(self.press_on())
        self.assertGreater(self.minutes(), 1430)
        self.assertEqual(self.me.count(self.HONEY), 0)
        self.assertFalse(self.press_on(), "it takes its time")

    def test_the_same_pokemon_as_without(self):
        found = []
        for on in (1, 0):
            self.at_the_tree(on, roll=50)
            for frame in range(600):
                if self.minutes():
                    break
                self.game.frame("a" if frame % 30 < 3 else 0)
            found.append((self.game.read(self.tree, 8), self.game.rng(), frame))
        self.assertEqual(self.minutes(), 1440)
        self.assertEqual(*found)

    def test_trees_from_before(self):
        for minutes, honey, on, battle in ((1400, 0, 1, True), (1400, 1, 1, True), (1400, 0, 0, False),
                                           (1000, 0, 1, True), (1000, 0, 0, True)):
            with self.subTest(minutes=minutes, honey=honey, on=on):
                self.at_the_tree(on, honey, minutes)
                self.assertEqual(self.press_on(), battle)
                self.assertEqual(self.minutes() == 0, battle)

    def test_nothing_comes(self):
        """One time in ten, as always. Also when it's the second honey in a row"""
        self.at_the_tree(1, honey=3, roll=5)
        self.assertFalse(self.press_on())
        self.assertEqual((self.minutes(), self.me.count(self.HONEY)), (0, 2))
        said = "The honey didn't attract any Pokemon this time"
        self.assertEqual(self.game.shown().count(said), 1)
        self.roll(50)
        self.assertTrue(self.press_on())
        self.end_battle()
        self.game.run(300)
        # The tree asks for more. The same tree gives the same kind again nine times
        # in ten, so make the first number 95 and the second 5
        seed = next(n for n in range(1 << 32) if self.numbers(n) == [95, 5])
        self.game.w32(self.game.sym("sLCRNGState"), seed)
        self.assertFalse(self.press_on())
        self.assertEqual((self.minutes(), self.me.count(self.HONEY)), (0, 0))
        self.assertEqual(self.game.shown().count(said), 2)

    def test_losing(self):
        self.at_the_tree(1, honey=2)
        me, game = self.me, self.game
        for slot in (2, 1):
            game.call("Party_RemovePokemonBySlotIndex", me.party, slot)
        game.call("Pokemon_InitWith", me.mon(0), 129, 2, 32, 0, 0, 0, 0)    # a Magikarp that only splashes
        me.set(me.mon(0), HP, 1)
        game.call("FieldOverworldState_SetBlackOutWarpId", game.call("SaveData_GetFieldOverworldState", me.save), 1)
        self.assertTrue(self.press_on())
        for _ in range(900):
            if game.walking():
                break
            game.press("a", 3, 9)
        self.assertNotEqual(game.location()[0], enum("map_headers")["MAP_HEADER_ROUTE_207"])
        self.assertEqual((me.count(self.HONEY), self.minutes()), (1, 0))

    @staticmethod
    def numbers(seed):
        out = []
        for _ in range(2):
            seed = seed * 0x41C64E6D + 0x6073 & 0xFFFFFFFF
            out.append((seed >> 16) // 656)
        return out


class Rotom(unittest.TestCase):
    """The television in the Old Chateau"""
    TODAY, CAUGHT = (enum("vars_flags")["FLAG_" + x] for x in ("DAILY_BATTLED_OLD_CHATEAU_ROTOM", "CAUGHT_OLD_CHATEAU_ROTOM"))

    def at_the_tv(self, on, hour, *flags):
        self.me = me = Player(items(honey=1, rotom=on))
        self.game = game = me.game
        game.quiet()
        for flag in flags:
            me.reach("flag", flag, 1)
        game.set_hour(hour)
        game.warp("MAP_HEADER_OLD_CHATEAU_BACK_MIDDLE_WEST_ROOM", 11, 4, 0)
        game.run(120)

    def flag(self, flag): return self.game.call("VarsFlags_CheckFlag", self.me.flags, flag)
    def in_battle(self): return self.game.u32(self.game.u32(self.game.field) + 4) != 0

    def thump(self):
        """Presses A at it, says yes, and tells whether that ends in a battle"""
        self.game.press("a", 3, 27)
        self.assertFalse(self.game.walking(), "it says something")
        for _ in range(30):
            if self.in_battle():
                return True
            if self.game.walking():
                return False
            self.game.press("a", 3, 27)
        raise TimeoutError("still talking")

    def test_any_hour(self):
        for hour in (3, 4, 12, 19, 20):
            night = hour < 4 or hour >= 20
            for on in (1, 0):
                with self.subTest(hour=hour, on=on):
                    self.at_the_tv(on, hour)
                    self.assertEqual(self.thump(), bool(on or night))
                    self.assertEqual(self.flag(self.TODAY), int(on or night))

    def test_once_a_day(self):
        self.at_the_tv(1, 12)
        self.assertTrue(self.thump())
        self.game.run(900)
        self.game.tap(128, 175, 4, 200)     # Run
        for _ in range(60):             # "ROTOM disappeared into the TV". B doesn't press the TV again
            self.game.press("b", 3, 9)
        self.assertTrue(self.game.walking())
        self.assertFalse(self.flag(self.CAUGHT))
        self.assertFalse(self.thump())
        self.game.call("VarsFlags_ClearFlag", self.me.flags, self.TODAY)    # the next day
        self.assertTrue(self.thump())

    def test_never_again_once_caught(self):
        self.at_the_tv(1, 12, self.CAUGHT)
        self.assertFalse(self.thump())

    def test_the_same_as_at_night(self):
        """At night the option changes nothing at all"""
        found = []
        for on in (1, 0):
            self.at_the_tv(on, 22)
            self.assertTrue(self.thump())
            self.game.run(900)
            found.append((self.game.rng(), self.game.save_body()))
        self.assertEqual(*found)

    def test_switched_off_again(self):
        """The game's copy in memory is the original's again"""
        self.at_the_tv(1, 12)
        self.game.save()
        for on, battle in ((0, False), (1, True)):
            self.game.restart(settings=items(honey=1, rotom=on))
            self.game.continue_game()
            self.assertEqual(self.thump(), battle)

    def test_a_different_setting_is_said(self):
        pair = Pair(ready_to_travel(1, LinkedPlatinum(items(honey=1, rotom=1))), ready_to_travel(2, LinkedPlatinum(items(honey=1))))
        pair.connect()
        pair.run(300)
        self.assertEqual([[x for x in pair.shown(who) if "other player" in x] for who in "ab"],
                         [["Rotom at any time of day is off for the other player"],
                          ["Rotom at any time of day is only on for the other player"]])


class Prizes(unittest.TestCase):
    """The Prize Exchange in Veilstone City"""
    PRIZES = [("SILK_SCARF", 1000), ("WIDE_LENS", 1000), ("ZOOM_LENS", 1000), ("METRONOME", 1000), ("TM90", 2000),
              ("TM58", 2000), ("TM75", 4000), ("TM32", 4000), ("TM44", 6000), ("TM89", 6000), ("TM10", 6000),
              ("TM27", 8000), ("TM21", 8000), ("TM35", 10000), ("TM24", 10000), ("TM13", 10000), ("TM29", 10000),
              ("TM74", 15000), ("TM68", 20000)]

    def at_the_counter(self, on, coins=0):
        self.me = me = Player(items(honey=1, prizes=on))
        self.game = game = me.game
        game.quiet()
        game.warp("MAP_HEADER_VEILSTONE_CITY_PRIZE_EXCHANGE", 4, 6, 0)
        game.run(120)
        self.purse = game.call("SaveData_GetCoins", me.save)
        game.write(self.purse, struct.pack("<H", coins))

    def coins(self): return self.game.u16(self.purse)
    def have(self, name): return self.me.count(enum("items")["ITEM_" + name])

    def talk(self):
        """Up to the list of prizes"""
        self.game.press("a", 3, 90)
        self.assertFalse(self.game.walking(), "it says something")
        for _ in range(2):
            self.game.press("a", 3, 90)

    def choose(self, down):
        """Goes down in the list, asks for that prize, says yes, and is back at the list"""
        for _ in range(down):
            self.game.press("down", 3, 9)
        self.game.press("a", 3, 90)
        self.game.press("a", 3, 240)

    def leave(self):
        for _ in range(20):
            if self.game.walking():
                return
            self.game.press("b", 3, 40)
        raise TimeoutError("still talking")

    def test_all_free(self):
        """Each prize in turn, without a Coin or a Coin Case"""
        self.at_the_counter(1)
        self.assertEqual(self.have("COIN_CASE"), 0)
        before = [self.have(name) for name, _ in self.PRIZES]
        self.talk()
        for n in range(len(self.PRIZES)):
            self.choose(1 if n else 0)          # the list opens where it was
            self.assertEqual([self.have(name) for name, _ in self.PRIZES],
                             [b + (k <= n) for k, b in enumerate(before)])
        self.leave()
        self.assertEqual(self.coins(), 0)

    def test_coins_stay(self):
        for coins in (1, 999, 50000):
            with self.subTest(coins=coins):
                self.at_the_counter(1, coins)
                self.talk()
                self.choose(0)
                self.assertEqual((self.have("SILK_SCARF"), self.coins()), (1, coins))

    def test_no_room(self):
        self.at_the_counter(1)
        self.game.give_item("ITEM_TM90", 99)
        self.assertEqual(self.have("TM90"), 99)
        self.talk()
        self.choose(4)
        self.leave()
        self.assertEqual((self.have("TM90"), self.coins()), (99, 0))

    def test_off_costs_the_original_price(self):
        for coins, got in ((0, 0), (999, 0), (1000, 1), (1500, 1)):
            with self.subTest(coins=coins):
                self.at_the_counter(0, coins)
                self.talk()
                self.choose(0)
                self.leave()
                self.assertEqual((self.have("SILK_SCARF"), self.coins()), (got, coins - 1000 * got))

    def test_only_the_coins_differ(self):
        """For someone who can pay, the option changes nothing but the Coins"""
        found = []
        for on in (1, 0):
            self.at_the_counter(on, 1000)
            self.talk()
            self.choose(0)
            self.leave()
            self.assertEqual(self.coins(), 1000 if on else 0)
            self.game.write(self.purse, bytes(2))
            found.append((self.game.rng(), self.game.save_body()))
        self.assertEqual(*found)

    def test_switched_off_again(self):
        """Also for a save made in the building"""
        self.at_the_counter(1)
        self.game.save()
        for on in (0, 1):
            self.game.restart(settings=items(honey=1, prizes=on))
            self.game.continue_game()
            self.talk()
            self.choose(0)
            self.leave()
            self.game.install_agent()       # the restart threw it out
            self.assertEqual(self.have("SILK_SCARF"), on)
            self.game.remove_agent()

    def test_a_different_setting_is_said(self):
        pair = Pair(ready_to_travel(1, LinkedPlatinum(items(honey=1, prizes=1))), ready_to_travel(2, LinkedPlatinum(items(honey=1))))
        pair.connect()
        pair.run(300)
        self.assertEqual([[x for x in pair.shown(who) if "other player" in x] for who in "ab"],
                         [["Free Game Corner prizes are off for the other player"],
                          ["Free Game Corner prizes are only on for the other player"]])


class Spiritomb(unittest.TestCase):
    """The Hallowed Tower on Route 209"""
    TOWER, MET = (enum("vars_flags")["VAR_" + x] for x in ("HALLOWED_TOWER_STATE", "SPIRITOMB_COUNTER"))

    def at_the_tower(self, on, keystones=0, inside=0, met=0):
        self.me = me = Player(items(honey=1, spiritomb=on))
        self.game = game = me.game
        game.quiet()
        if keystones:
            game.give_item("ITEM_ODD_KEYSTONE", keystones)
        me.reach("var", self.TOWER, inside)
        me.reach("var", self.MET, met)
        game.warp("MAP_HEADER_ROUTE_209", 566, 715, 0)
        game.run(120)

    def var(self, var):
        return struct.unpack("<H", self.game.read(self.game.call("VarsFlags_GetVarAddress", self.me.flags, var), 2))[0]

    def keystones(self): return self.me.count(enum("items")["ITEM_ODD_KEYSTONE"])

    def talk(self):
        """Presses A at the tower until that ends, and tells whether it's in a battle"""
        g = self.game
        g.press("a", 3, 27)
        self.assertFalse(g.walking(), "it says something")
        for _ in range(30):
            if g.u32(g.u32(g.field) + 4):
                return True
            if g.walking():
                return False
            g.press("a", 3, 27)
        raise TimeoutError("still talking")

    def test_keystone_then_battle(self):
        for on in (1, 0):
            with self.subTest(on=on):
                self.at_the_tower(on, keystones=1)
                self.assertFalse(self.talk())
                self.assertEqual((self.var(self.TOWER), self.keystones()), (1, 0))
                self.assertEqual(self.talk(), bool(on))
                self.assertEqual(self.var(self.MET), 0)

    def test_without_a_keystone(self):
        self.at_the_tower(1)
        self.assertFalse(self.talk())
        self.assertEqual(self.var(self.TOWER), 0)
        self.assertFalse(self.talk())

    def test_a_keystone_from_before(self):
        """Already in the tower, with any number of meetings"""
        for met in (0, 7, 8, 31, 32):
            for on in (1, 0):
                with self.subTest(met=met, on=on):
                    self.at_the_tower(on, inside=1, met=met)
                    self.assertEqual(self.talk(), bool(on or met >= 32))

    def test_used_up_by_the_battle(self):
        self.at_the_tower(1, inside=1, met=5)
        self.assertTrue(self.talk())
        self.game.run(1100)
        for _ in range(4):
            self.game.press("b", 4, 40)
        for _ in range(20):
            if self.game.walking():
                break
            self.game.tap(128, 178, 4, 60)      # Run
        self.assertTrue(self.game.walking())
        self.game.run(60)
        self.assertEqual((self.var(self.TOWER), self.var(self.MET)), (0, 0))
        self.assertFalse(self.talk())

    def test_the_same_as_after_32_meetings(self):
        """There the option changes nothing at all"""
        found = []
        for on in (1, 0):
            self.at_the_tower(on, inside=1, met=32)
            self.assertTrue(self.talk())
            self.game.run(900)
            found.append((self.game.rng(), self.game.save_body()))
        self.assertEqual(*found)

    def test_switched_off_again(self):
        self.at_the_tower(1, inside=1)
        self.game.save()
        for on in (0, 1):
            self.game.restart(settings=items(honey=1, spiritomb=on))
            self.game.continue_game()
            self.assertEqual(self.talk(), bool(on))

    def test_a_different_setting_is_said(self):
        pair = Pair(*(ready_to_travel(n, LinkedPlatinum(items(honey=1, spiritomb=n == 1))) for n in (1, 2)))
        pair.connect()
        pair.run(300)
        self.assertEqual([[x for x in pair.shown(who) if "other player" in x] for who in "ab"],
                         [["Spiritomb without the Underground is off for the other player"],
                          ["Spiritomb without the Underground is only on for the other player"]])


class Vanilla(unittest.TestCase):
    """The rest of the game stays as it is"""

    def test_everything_off(self):
        game = LinkedPlatinum(items())
        self.assertFalse(game.active)
        self.assertEqual(game.changes(), "")

    def test_only_what_is_on(self):
        lines = {}
        for name, settings in (("candies", items(candies=1)), ("cap", items(cap=GYMS)), ("trades", items(trades=1)),
                               ("tms", items(tms=1)), ("honey", items(honey=1)), ("rotom", items(rotom=1)),
                               ("prizes", items(prizes=1)), ("spiritomb", items(spiritomb=1))):
            game = LinkedPlatinum(settings)
            lines[name] = [x for x in game.changes().splitlines() if "feature 3 changes" in x]
            game.close()
        self.assertEqual({k: len(v) for k, v in lines.items()}, {"candies": 3, "cap": 6, "trades": 2, "tms": 2, "honey": 2, "rotom": 1,
                                                                  "prizes": 3, "spiritomb": 1})

    def test_savestates_fit_the_same_options(self):
        choices = [items(1, OFF, 1, 1), items(1, GYMS, 1, 1), items(candies=1), items(tms=1), items(honey=1), items()]
        game = LinkedPlatinum(choices[0])
        states = []
        for settings in choices:
            game.restart(settings=settings)
            game.run(900)
            states.append(game.store())
            game.run(60)
        for n, settings in enumerate(choices):
            game.restart(settings=settings)
            game.run(900)
            self.assertEqual([game.fits(state) for state in states], [n == k for k in range(len(choices))], settings)

    def test_writes_stay_in_our_block(self):
        me = Player(items(1, BOSSES, 1, 1))
        me.game.restart()               # so that the start is recorded as well
        me.game.record_writes()
        me.game.run(600)
        for w in me.game.writes():
            self.assertTrue(w.name == "" and BLOCK <= w.addr < BLOCK_END, w)
        self.assertEqual(me.game.refused_writes, 0)

    def test_save_works_in_the_original(self):
        me = Player(items(1, BOSSES, 1, 1))
        me.open_medicine()
        me.leave_menus()
        me.game.save()
        want = [(me.get(me.mon(n), PID), me.get(me.mon(n), LEVEL)) for n in range(3)]
        original = Platinum(me.game.save_chip())
        original.continue_game()
        original.install_agent()
        party = original.call("SaveData_GetParty", original.call("SaveData_Ptr"))
        mons = [original.call("Party_GetPokemonBySlotIndex", party, n) for n in range(3)]
        self.assertEqual([(original.call("Pokemon_GetValue", m, PID, 0), original.call("Pokemon_GetValue", m, LEVEL, 0))
                          for m in mons], want)
        bag = original.call("SaveData_GetBag", original.call("SaveData_Ptr"))
        self.assertEqual(original.call("Bag_GetItemQuantity", bag, RARE_CANDY, 11), 1)


class Berries(unittest.TestCase):
    """The left clerk of the Poke Mart in Jubilife City"""
    AIR_MAIL, HEAL_BALL = (enum("items")["ITEM_" + x] for x in ("AIR_MAIL", "HEAL_BALL"))
    BERRIES = [enum("items")["ITEM_%s_BERRY" % x] for x in
               ("SITRUS", "CHERI", "CHESTO", "PECHA", "RAWST", "ASPEAR", "PERSIM", "LUM")]
    SHOP_ITEMS, SHOP_COUNT, SHOP_TYPE = 0x22C, 0x230, 0x245     # in the game's ShopMenu

    def in_the_mart(self, on, city="JUBILIFE", x=2):
        """The game starts once more, because a savestate brings the shop from before"""
        self.me = me = Player(items(berries=on, honey=1))
        self.game = game = me.game
        game.quiet()
        game.warp("MAP_HEADER_%s_CITY_MART" % city, x, 7, 0)
        game.save()
        self.start_again()

    def start_again(self, **how):
        me, game = self.me, self.game
        game.restart(**how)
        game.continue_game()
        game.install_agent()
        me.save = game.call("SaveData_Ptr")
        me.bag, me.trainer = (game.call("SaveData_Get" + x, me.save) for x in ("Bag", "TrainerInfo"))

    def money(self): return self.game.call("TrainerInfo_Money", self.me.trainer)

    def stock(self):
        """Talks to the clerk, picks BUY, and gives what is for sale"""
        g = self.game
        g.press("a", 3, 57)
        g.press("a", 3, 117)
        shop = g.u32(g.u32(g.field + 0x10) + 12)        # what the field task works with
        count = g.read(shop + self.SHOP_COUNT, 1)[0]
        return list(struct.unpack("<%dH" % count, g.read(g.u32(shop + self.SHOP_ITEMS), count * 2)))

    def buy(self, line, count=1):
        """In the list, from its first line, and back to that"""
        g = self.game
        for key, times, wait in (("down", line, 12), ("a", 1, 57), ("up", count - 1, 12), ("a", 3, 87),
                                 ("a", 1, 57), ("up", line, 12)):
            for _ in range(times):
                g.press(key, 3, wait)

    def test_buying_and_selling(self):
        self.in_the_mart(1)
        self.game.call("TrainerInfo_SetMoney", self.me.trainer, 3000)
        self.assertEqual(self.stock(), [self.AIR_MAIL, self.HEAL_BALL] + self.BERRIES)
        for n in range(len(self.BERRIES)):
            self.buy(2 + n, 1 + n % 3)
        self.buy(1)
        self.me.leave_menus()
        self.assertEqual([self.me.count(b) for b in self.BERRIES], [1 + n % 3 for n in range(8)])
        self.assertEqual(self.me.count(self.HEAL_BALL), 1)
        self.assertEqual(self.money(), 3000 - 100 * 15 - 300)
        self.game.press("a", 3, 57)
        self.game.press("down", 3, 12)      # SELL
        self.game.press("a", 3, 150)
        for _ in range(4):                  # to the berries, where Cheri comes first
            self.game.press("right", 3, 50)
        for _ in range(8):
            if self.me.count(self.BERRIES[1]) < 2:
                break
            self.game.press("a", 3, 57)
        self.me.leave_menus()
        self.assertEqual(self.me.count(self.BERRIES[1]), 1)
        self.assertEqual(self.money(), 1200 + 10)

    def test_too_little_money(self):
        self.in_the_mart(1)
        self.game.call("TrainerInfo_SetMoney", self.me.trainer, 99)
        self.stock()
        self.buy(2)
        self.me.leave_menus()
        self.assertEqual((self.me.count(self.BERRIES[0]), self.money()), (0, 99))

    def test_on_and_off_with_the_same_save(self):
        self.in_the_mart(0)
        for on in (0, 1, 0):
            self.start_again(settings=items(berries=on, honey=1))
            self.assertEqual(self.stock(), [self.AIR_MAIL, self.HEAL_BALL] + (self.BERRIES if on else []))

    def test_other_clerks_are_as_before(self):
        for city, x in (("JUBILIFE", 3), ("OREBURGH", 2)):
            with self.subTest(city=city):
                found = []
                for on in (1, 0):
                    self.in_the_mart(on, city, x)
                    found.append(self.stock())
                self.assertEqual(*found)
                self.assertFalse(set(found[0]) & set(self.BERRIES))

    def test_all_other_prices_are_as_before(self):
        """Items, things for the Underground, seals, and items for Battle Points"""
        last = (467, 100, 80, 467)
        found = []
        for on in (1, 0):
            self.in_the_mart(on)
            shop = GUEST + 0x800
            prices = {}
            for kind in range(4):
                self.game.write(shop + self.SHOP_TYPE, bytes([kind]))
                for item in range(1, last[kind] + 1):
                    prices[kind, item] = self.game.call("Shop_GetItemPrice", shop, item)
            found.append(prices)
        ours, original = found
        self.assertGreater(len({k for k, v in original.items() if k[0] == 3 and v}), 30, "it has the Battle Points")
        for item in range(149, 159):        # also Leppa and Oran, which nobody sells
            self.assertEqual((ours.pop((0, item)), original.pop((0, item))), (100, 20))
        self.assertEqual(ours, original)

    def test_a_savestate_from_before(self):
        """It still fits. The shop is the old one then, until the game starts again."""
        self.in_the_mart(0)
        state = self.game.store()
        self.game.restart(settings=items(berries=1, honey=1))
        self.assertTrue(self.game.fits(state))
        self.game.warp("MAP_HEADER_JUBILIFE_CITY", 180, 760, 0)      # so that the shop's code is read again
        self.game.warp("MAP_HEADER_JUBILIFE_CITY_MART", 2, 7, 0)
        self.assertEqual(self.stock(), [self.AIR_MAIL, self.HEAL_BALL])

    def test_a_different_setting_is_said(self):
        pair = Pair(*(ready_to_travel(n, LinkedPlatinum(items(honey=1, berries=n == 1))) for n in (1, 2)))
        pair.connect()
        pair.run(300)
        self.assertEqual([[x for x in pair.shown(who) if "other player" in x] for who in "ab"],
                         [["Berries at the Jubilife Poke Mart are off for the other player"],
                          ["Berries at the Jubilife Poke Mart are only on for the other player"]])


class TwoPlayers(unittest.TestCase):
    def test_different_settings_are_said_once(self):
        a = ready_to_travel(1, LinkedPlatinum(items(1, GYMS, 1)))
        b = ready_to_travel(2, LinkedPlatinum(items(1, OFF, 1)))
        pair = Pair(a, b)
        pair.connect()
        pair.run(300)
        pair.disconnect("b")
        pair.run(30)
        pair.connect()
        pair.run(300)
        self.assertEqual([x for x in pair.shown("a") if "other player" in x],
                         ["Your level cap is set to Gyms, the other player's to Off"])
        self.assertEqual([x for x in pair.shown("b") if "other player" in x],
                         ["Your level cap is set to Off, the other player's to Gyms"])

    def test_same_settings_say_nothing(self):
        pair = Pair(*(ready_to_travel(n, LinkedPlatinum(items(1, GYMS, 1))) for n in (1, 2)))
        pair.connect()
        pair.run(300)
        self.assertEqual([x for x in pair.shown("a") + pair.shown("b") if "other player" in x], [])


if __name__ == "__main__":
    unittest.main()
