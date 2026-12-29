"""Tests of the following Pokemon, in the real game."""

import os
import struct
import tempfile
import unittest

from PIL import Image, ImageChops

from linked import LinkedPlatinum, Pair
from platinum import ready_to_travel
from witness import compare

OFF = {}
ON = {"Vanilla.Followers": 1}
BOTH = {"Vanilla.Followers": 1, "Vanilla.Multiplayer": 1}
BLOCK = 0x023C5000
SPRITES = os.environ.get("FOLLOWER_SPRITES")
THERE, AT_REST = 1, 2           # guest/followers.h
OWN, OTHER = 1, 2               # bits of drawn
FEMALE, SHINY = 1 << 24, 1 << 25
TURTWIG, STARLY, SHINX = 387, 396, 403


def console(settings=ON):
    game = LinkedPlatinum(settings)
    if SPRITES:
        game.pick_file("Vanilla.FollowerSprites", SPRITES)
        game.restart()
    return game


class Box:
    """What the feature's half in the game says"""
    def __init__(self, game):
        at = game.u32(BLOCK + 28)
        self.key, self.dx, self.dy, self.dz, self.dir, self.flags = struct.unpack("<I3b2B", game.read(at, 9))
        self.want, _, self.drawn = struct.unpack("<3I", game.read(at + 12, 12))
        self.other_key = game.u32(at + 24)
        self.species = self.key & 0xFFFF


class Alone(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.game = console()
        ready_to_travel(1, cls.game)
        cls.game.run(60)
        cls.start = cls.game.store()

    @classmethod
    def tearDownClass(cls):
        cls.game.close()

    def setUp(self):
        self.game.load(self.start)
        self.game.run(2)

    def box(self): return Box(self.game)
    def party(self): return self.game.call("SaveData_GetParty", self.game.call("SaveData_Ptr"))

    def walk(self):
        """A few steps to and fro, so that it has room to come out"""
        for keys in ("up", "left", "down", "right"):
            self.game.run(40, keys)
        self.game.run(30)

    def test_it_comes_out_and_stays_one_tile_behind(self):
        self.assertFalse(self.box().drawn)          # nowhere to be yet
        self.walk()
        box = self.box()
        self.assertEqual((box.species, box.drawn, box.flags), (TURTWIG, OWN, THERE | AT_REST))
        self.assertEqual(abs(box.dx) + abs(box.dz), 16)
        self.assertEqual(self.game.refused_writes, 0)

    def test_it_is_on_the_screen(self):
        self.game.run(40, "up")
        self.game.run(40, "left")       # away from the trees
        with_it = self.game.store()
        with tempfile.TemporaryDirectory() as path:
            pictures = []
            for hide in (False, True):
                self.game.load(with_it)
                if hide:            # no able Pokemon, no follower
                    party = self.party()
                    self.game.w32(party + 4, 0)     # Party.currentCount
                self.game.run(40)
                self.assertEqual(self.box().drawn, 0 if hide else OWN)
                self.game.screenshot(path + "/x.png")
                with Image.open(path + "/x.png") as image:
                    pictures.append(image.convert("RGB").crop((0, 0, 256, 192)))
            left, top, right, bottom = ImageChops.difference(*pictures).crop((80, 50, 176, 130)).getbbox()
            self.assertGreater((right - left) * (bottom - top), 100)

    def test_the_first_one_that_can_fight(self):
        party = self.party()
        self.walk()
        self.game.call("Party_SwapSlots", party, 0, 1)
        self.walk()
        self.assertEqual((self.box().species, self.box().drawn), (STARLY, OWN))
        zero = self.game.sym("sLCRNGState")         # needs a place with a 0: borrowed for a moment
        kept = self.game.u32(zero)
        self.game.w32(zero, 0)
        self.game.call("Pokemon_SetValue", self.game.call("Party_GetPokemonBySlotIndex", party, 0), 163, zero)
        self.game.w32(zero, kept)
        self.walk()
        self.assertEqual((self.box().species, self.box().drawn), (TURTWIG, OWN))

    def test_a_map_change_and_a_battle(self):
        self.walk()
        self.game.start_battle(species=399, level=2)
        self.game.run(700)
        self.assertEqual(self.vram_d(), 0)
        self.game.load(self.start)
        self.walk()
        self.game.warp("MAP_HEADER_JUBILIFE_CITY", 170, 760)
        self.game.run(30)
        self.assertFalse(self.box().drawn)
        self.walk()
        self.assertEqual(self.box().drawn, OWN)

    @unittest.skipUnless(SPRITES, "needs FOLLOWER_SPRITES")
    def test_a_big_one_keeps_its_distance(self):
        """So that the player can still be seen"""
        self.game.give_mon(484, 50)
        self.game.call("Party_SwapSlots", self.party(), 0, 3)
        self.walk()
        self.game.run(40, "up")
        self.game.run(40)
        box = self.box()
        self.assertEqual((box.species, box.drawn), (484, OWN))
        self.assertEqual(abs(box.dx) + abs(box.dz), 28)

    def test_a_gym_with_moving_floors(self):
        self.walk()
        self.assertEqual(self.box().drawn, OWN)
        self.game.warp("MAP_HEADER_CANALAVE_CITY_GYM", 21, 26, 0)
        self.walk()
        self.assertEqual((self.box().drawn, self.box().flags), (0, 0))

    def vram_d(self):
        return self.game.lib.ds_read(self.game.con, 0x04000240) >> 24

    def test_the_wireless_driver_gets_its_video_memory(self):
        """As in the Underground and in the wireless rooms"""
        self.walk()
        self.game.call("WirelessDriver_Init")
        self.game.run(60)
        self.assertEqual(self.game.call("WirelessDriver_IsReady"), 1)
        self.walk()
        self.assertEqual(self.box().drawn, 0)
        self.game.call("WirelessDriver_Shutdown")
        self.walk()
        self.assertEqual(self.box().drawn, OWN)

    def test_saving(self):
        """With it out, the save is the same as without the feature"""
        chips = []
        for settings in (OFF, ON):
            game = console(settings)
            game.load(self.start)
            for keys in ("up", "left", "down", "right"):
                game.run(40, keys)
            game.run(30)
            if settings:
                self.assertEqual(Box(game).drawn, OWN)
            before = game.save_chip()
            game.save()
            self.assertNotEqual(before, game.save_chip())
            chips.append(game.save_chip())
            game.close()
        self.assertEqual(*chips)

    def test_nothing_else_changes(self):
        plain, other = console(OFF), console(ON)
        self.game.load(self.start)
        self.game.remove_agent()
        start = self.game.store()
        for seed in (1, 2, 3):
            out = []
            result = compare(plain, other, start, seed, 1000, lambda game: out.append(Box(game).drawn))
            self.assertIsNone(result.difference, "seed %d" % seed)
            self.assertGreater(sum(map(bool, out)), len(out) // 10)
            self.assertGreater(len({note[6] for note in result.notes}), 10)     # it got around
            self.assertLess(abs(result.frames[0] - result.frames[1]), 12)
        plain.close()
        other.close()


class Off(unittest.TestCase):
    def test_nothing_is_written(self):
        game = console({"Vanilla.Multiplayer": 1})
        self.assertNotIn("feature 4", game.changes())
        ready_to_travel(1, game)
        game.run(100, "up")
        self.assertEqual(game.read(BLOCK, 0x8000), bytes(0x8000))
        game.close()


class Together(unittest.TestCase):
    def test_the_other_ones_follower(self):
        a, b = (ready_to_travel(1, console(BOTH)) for _ in range(2))
        b.warp("MAP_HEADER_ROUTE_202", 172, 830)
        party = b.call("SaveData_GetParty", b.call("SaveData_Ptr"))
        b.call("Party_SwapSlots", party, 0, 1)
        for game in (a, b):
            for keys in ("up", "left", "down", "right"):
                game.run(40, keys)
            game.run(30)
            self.assertEqual(Box(game).drawn, OWN)
        pair = Pair(a, b)
        pair.connect()
        pair.run(120)
        # Both stood still, so it is where its player says
        self.assertEqual((Box(a).drawn, Box(b).drawn), (OWN | OTHER, OWN | OTHER))
        self.assertEqual((Box(a).other_key & 0xFFFF, Box(b).other_key & 0xFFFF), (STARLY, TURTWIG))
        b.call("Party_SwapSlots", party, 0, 1)
        pair.run(120)
        self.assertEqual(Box(a).other_key & 0xFFFF, TURTWIG)
        self.assertEqual(Box(a).drawn, OWN | OTHER)
        pair.disconnect("b")
        pair.run(400)                   # it takes a few seconds to notice
        self.assertEqual(Box(a).drawn, OWN)
        self.assertEqual((a.refused_writes, b.refused_writes), (0, 0))
        pair.close()


if __name__ == "__main__":
    unittest.main()
