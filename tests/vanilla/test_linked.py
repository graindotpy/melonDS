"""Tests of LinkedPlatinum and Pair, and of the link between two games itself.
The features have tests of their own."""

import hashlib
import struct
import unittest

from linked import LinkedPlatinum, Pair
from platinum import AGENT, BOX, Platinum, new_game

TEST = {"Vanilla.Test": 1}      # the small feature in LinkRunner.cpp
TEST_BOX = 0x023C5030
CORE_SHARED = 0x023B1C00        # vp.h: enabled, started, boots, ...


def ram(game):
    return hashlib.md5(game.ram).hexdigest()


def say(game, value):
    """Has the test feature tell the other player a number"""
    game.write(TEST_BOX, struct.pack("<II", game.u32(TEST_BOX) + 1, value))


def heard(game): return game.u32(TEST_BOX + 8)
def counts(game): return struct.unpack("<4I", game.read(TEST_BOX + 12, 16))   # messages, resets, joined, left


class OneConsole(unittest.TestCase):
    def play(self, game, frames):
        for n in range(frames // 20):
            game.press(("a", "down", "a", "start", "right")[n % 5], 4, 16)
        return game

    def test_without_features_it_is_the_plain_game(self):
        games = [Platinum(), LinkedPlatinum()]
        self.assertFalse(games[1].active)
        for start in (None, new_game()):
            if start:
                for game in games:
                    game.load(start)
            before = ram(games[0])
            for _ in range(3):
                for game in games:
                    self.play(game, 300)
                self.assertEqual(ram(games[0]), ram(games[1]))
                self.assertEqual(games[0].save_chip(), games[1].save_chip())
            self.assertNotEqual(before, ram(games[0]))
        self.assertEqual(games[1].changes(), "")
        for game in games:
            game.close()

    def test_same_input_same_result(self):
        hashes = set()
        for _ in range(2):
            game = LinkedPlatinum(TEST)
            game.load(new_game())
            hashes.add(ram(self.play(game, 300)))
            game.close()
        self.assertEqual(len(hashes), 1)

    def test_settings(self):
        with self.assertRaises(ValueError):
            LinkedPlatinum({"Vanilla.NoSuchThing": 1})
        game = LinkedPlatinum({"Vanilla.Test": 0})
        self.assertFalse(game.active)
        game.restart(settings=TEST)
        self.assertTrue(game.active)
        self.assertIn("adds", game.changes())
        self.assertIn(game.changes(), game.log())
        game.close()

    def test_helpers_work_next_to_the_features(self):
        game = LinkedPlatinum(TEST)
        game.record_writes()
        game.load(new_game())           # which was made without features
        game.run(10)
        self.assertEqual(struct.unpack("<3I", game.read(CORE_SHARED, 12)), (1 | 1 << 4, 1, 1))
        self.assertEqual(counts(game)[1], 1)
        self.assertEqual({(w.feature, w.name) for w in game.writes()}, {(4, "")})

        game.install_agent()
        self.assertLess(game.site, 0x02004000)      # no feature may change anything there
        self.assertTrue(game.give_mon(387, 20))
        game.warp("MAP_HEADER_ROUTE_202", 170, 830)
        self.assertEqual(game.location()[:3], (343, 170, 830))
        game.start_battle(species=399, level=5)
        game.remove_agent()
        game.run(600)
        self.assertFalse(game.walking())
        self.assertEqual(game.read(AGENT, BOX - AGENT), bytes(BOX - AGENT))
        # nothing of ours was overwritten or had to be put in again
        self.assertEqual(struct.unpack("<3I", game.read(CORE_SHARED, 12)), (1 | 1 << 4, 1, 1))
        self.assertEqual(counts(game)[1], 1)
        self.assertEqual(game.refused_writes, 0)
        game.close()

    def test_restart_keeps_the_save_chip(self):
        game = LinkedPlatinum(TEST)
        game.load(new_game())
        empty = game.save_chip()
        game.install_agent()
        game.give_item("ITEM_POTION", 7)
        game.save()
        saved, where = game.save_chip(), game.location()
        self.assertNotEqual(saved, empty)
        game.give_item("ITEM_POTION", 50)       # not saved
        time = game.time

        game.restart()
        self.assertEqual(game.save_chip(), saved)
        self.assertEqual(game.time, time)
        self.assertFalse(game.field)
        game.continue_game()
        self.assertEqual(game.location(), where)
        self.assertEqual(self.potions(game), 7)
        self.assertEqual(counts(game)[1], 2)

        # Another chip, where nothing was ever saved: there is nothing to continue
        game.restart(save=empty)
        self.assertEqual(game.save_chip(), empty)
        with self.assertRaises(TimeoutError):
            game.continue_game()
        game.close()

    def potions(self, game):
        game.install_agent()
        bag = game.call("SaveData_GetBag", game.call("SaveData_Ptr"))
        return game.call("Bag_GetItemQuantity", bag, 17, 11)


class TwoConsoles(unittest.TestCase):
    def setUp(self):
        self.pair = Pair(LinkedPlatinum(TEST), LinkedPlatinum(TEST))
        self.a, self.b = self.pair.a, self.pair.b
        for game in (self.a, self.b):
            game.load(new_game())
        self.pair.run(5)
        self.addCleanup(self.pair.close)

    def meet(self):
        self.pair.connect()
        self.pair.run(10)

    def test_both_see_one_player(self):
        self.pair.run(60)
        self.assertEqual((self.a.peers(), self.b.peers()), ([], []))
        self.meet()
        for game, role in ((self.a, 2), (self.b, 1)):
            peer, = game.peers()
            self.assertEqual((peer.role, peer.features, peer.same_build), (role, 1 | 1 << 4, True))
            self.assertGreaterEqual(counts(game)[2], 1)
            self.assertEqual(counts(game)[3], 0)
        joined = [counts(game)[2] for game in (self.a, self.b)]
        self.pair.run(600)
        # and nothing happens again after that
        self.assertEqual([counts(game)[2] for game in (self.a, self.b)], joined)
        for game in (self.a, self.b):
            self.assertEqual((counts(game)[1], counts(game)[3]), (1, 0))
            self.assertEqual(game.shown(), [])

    def test_messages(self):
        self.meet()
        say(self.a, 11)
        self.pair.run(3)
        self.assertEqual((heard(self.a), heard(self.b)), (0, 11))
        self.pair.delay = 30
        say(self.b, 22)
        self.pair.run(28)
        self.assertEqual(heard(self.a), 0)
        self.pair.run(5)
        self.assertEqual((heard(self.a), heard(self.b)), (22, 11))

    def test_a_lost_message_comes_again(self):
        self.meet()
        lost = []
        self.pair.lose = lambda sender, message: message[0] != 0 and not lost.append(message)
        say(self.a, 11)
        self.pair.run(3)
        self.pair.lose = None
        self.assertEqual(len(lost), 1)
        self.assertEqual(heard(self.b), 0)
        self.pair.run(60)               # until the next hello
        self.assertEqual(heard(self.b), 11)

    def test_disconnect_and_connect(self):
        self.meet()
        say(self.a, 11)
        say(self.b, 22)
        self.pair.run(3)
        self.pair.disconnect()
        self.pair.run(3)
        for game in (self.a, self.b):
            self.assertEqual(game.peers(), [])
            self.assertEqual(heard(game), 0)
            self.assertEqual(counts(game)[3], 1)
        self.meet()
        self.assertEqual((len(self.a.peers()), len(self.b.peers())), (1, 1))
        self.assertEqual((heard(self.a), heard(self.b)), (22, 11))

    def test_a_dead_line(self):
        self.meet()
        self.pair.lose = lambda sender, message: True
        self.pair.run(240)
        self.assertEqual((len(self.a.peers()), len(self.b.peers())), (1, 1))
        self.pair.run(120)              # they give up after 5 seconds
        self.assertEqual((self.a.peers(), self.b.peers()), ([], []))
        self.pair.lose = None
        self.pair.run(60)
        self.assertEqual((len(self.a.peers()), len(self.b.peers())), (1, 1))

    def test_one_leaves_and_comes_back_later(self):
        self.meet()
        say(self.a, 11)
        say(self.b, 22)
        self.pair.run(3)
        self.pair.disconnect("b")
        self.pair.run(360)
        self.assertEqual((self.a.peers(), self.b.peers()), ([], []))
        self.meet()
        self.pair.run(60)
        self.assertEqual((heard(self.a), heard(self.b)), (22, 11))

    @unittest.expectedFailure       # Link.cpp doesn't do this yet. Remove this line once it does
    def test_one_leaves_and_comes_back_at_once(self):
        # Sooner than the other one notices
        self.meet()
        say(self.a, 11)
        say(self.b, 22)
        self.pair.run(3)
        self.pair.disconnect("b")
        self.pair.run(30)
        self.meet()
        self.pair.run(300)
        self.assertEqual((heard(self.a), heard(self.b)), (22, 11))

    @unittest.expectedFailure       # Link.cpp doesn't do this yet. Remove this line once it does
    def test_one_hears_nothing_for_a_while(self):
        self.meet()
        say(self.a, 11)
        say(self.b, 22)
        self.pair.run(3)
        self.pair.lose = lambda sender, message: sender is self.a
        self.pair.run(360)
        self.pair.lose = None
        self.pair.run(300)
        self.assertEqual((heard(self.a), heard(self.b)), (22, 11))

    def test_restart(self):
        self.meet()
        say(self.a, 11)
        self.pair.run(3)
        self.pair.restart("b")
        self.pair.run(3)
        self.assertEqual((self.a.peers(), len(self.b.peers())), ([], 1))
        self.assertEqual(counts(self.a)[3], 1)
        self.pair.until("the start", lambda: self.b.u32(CORE_SHARED + 4), 600)
        self.pair.run(10)
        self.assertEqual(len(self.a.peers()), 1)
        self.assertEqual(heard(self.b), 11)

    def test_restart_with_the_buttons(self):
        self.meet()
        say(self.a, 11)
        self.pair.run(3)
        self.pair.run(10, 0, "l r start select")
        self.pair.until("the start", lambda: self.b.u32(CORE_SHARED + 8) == 2, 600)
        self.pair.run(10)
        self.assertEqual(counts(self.b)[1], 2)
        self.assertEqual(heard(self.b), 11)

    def test_a_feature_only_one_has_on(self):
        self.pair.restart("b", settings={"Vanilla.Test": 0})
        self.meet()
        self.pair.run(300)
        self.assertFalse(self.b.active)
        self.assertEqual(self.a.peers(), [])
        self.assertEqual(counts(self.a)[2], 0)

    def test_one_goes_on_with_the_other(self):
        before = self.b.frames
        self.a.press("a")
        self.assertEqual(self.b.frames, before + 16)


if __name__ == "__main__":
    unittest.main()
