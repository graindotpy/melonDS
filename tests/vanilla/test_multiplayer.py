"""The other player in the overworld (vanilla/Multiplayer.cpp, guest/multiplayer.c)"""

import struct
import unittest

from linked import LinkedPlatinum, Pair
from platinum import ready_to_travel

ON = {"Vanilla.Multiplayer": 1}
PLAYER, FRIEND = 0xFF, 0x5600       # local IDs. The friend's is 0x5600 + role - 1
SURFING = 4


def person(game, local_id):
    """(graphics, x, y, z, direction) of someone on the map, or None"""
    people = game.u32(game.field + 0x38)
    first, count = game.u32(people + 0x124), game.u32(people + 4)
    raw = game.read(first, 0x128 * count)
    for n in range(count):
        o = struct.unpack_from("<28i", raw, 0x128 * n)
        if o[0] & 1 and o[2] == local_id:
            return o[4], o[25], o[26], o[27], o[10]
    return None


class TwoPlayers(unittest.TestCase):
    def start(self, place_a, place_b, settings_b=ON):
        a, b = ready_to_travel(1, LinkedPlatinum(ON)), ready_to_travel(2, LinkedPlatinum(settings_b))
        self.pair = Pair(a, b)
        self.addCleanup(self.pair.close)
        a.warp(*place_a)
        b.warp(*place_b)
        return a, b

    def test_ashore_at_the_right_height(self):
        for delay in (0, 13):
            with self.subTest(delay=delay):
                a, b = self.start(("MAP_HEADER_TWINLEAF_TOWN", 108, 892), ("MAP_HEADER_TWINLEAF_TOWN", 113, 888))
                avatar = a.u32(a.field + 0x3C)
                a.call("PlayerAvatar_SetTransitionState", avatar, SURFING)
                a.call("PlayerAvatar_RequestChangeState", avatar)
                self.pair.delay = delay
                self.pair.connect()
                self.pair.run(120)
                water = person(a, PLAYER)
                self.assertEqual(person(b, FRIEND), water)
                self.pair.run(16, "left")
                self.pair.run(48)           # so that the friend is seen landing, not much later
                self.pair.run(16, "up")
                self.pair.run(120)
                land = person(a, PLAYER)
                self.assertNotEqual((land[0], land[2]), (water[0], water[2]))
                self.assertEqual(person(b, FRIEND), land)

    def test_down_a_ledge(self):
        for delay in (0, 3):
            with self.subTest(delay=delay):
                a, b = self.start(("MAP_HEADER_ROUTE_202", 169, 821), ("MAP_HEADER_ROUTE_202", 171, 820))
                self.pair.delay = delay
                self.pair.connect()
                self.pair.run(120)
                paths = [], []
                for n in range(240):
                    self.pair.frame("down" if n < 24 else 0)
                    for path, who in zip(paths, (person(a, PLAYER), person(b, FRIEND))):
                        if not path or path[-1] != who[1:4:2]:
                            path.append(who[1:4:2])
                self.assertEqual(paths[0], [(169, 821), (169, 822), (169, 823), (169, 824)])
                self.assertEqual(paths[1], paths[0])

    def test_both_are_told_that_one_has_it_off(self):
        spot = ("MAP_HEADER_TWINLEAF_TOWN", 113, 888)
        a, b = self.start(spot, spot, {})
        self.pair.connect()
        self.pair.run(300)
        self.assertEqual(a.shown(), ["See each other is off for the other player"])
        self.assertEqual(b.shown(), ["See each other is only on for the other player"])
        # also when the game is opened later than the other one's
        self.pair.restart("b")
        self.pair.run(600)
        self.assertEqual(len(a.shown()), 1)
        self.pair.restart("b", settings=ON)
        self.pair.until("the start", lambda: a.peers(), 900)
        self.pair.run(120)
        self.assertEqual((len(a.shown()), len(b.shown())), (1, 1))

    def test_nobody_is_told_when_both_have_it_off(self):
        self.pair = Pair(LinkedPlatinum({}), LinkedPlatinum({}))
        self.addCleanup(self.pair.close)
        self.pair.connect()
        self.pair.run(300)
        self.assertEqual((self.pair.shown("a"), self.pair.shown("b")), ([], []))


if __name__ == "__main__":
    unittest.main()
