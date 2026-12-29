#!/usr/bin/env python3
"""The quick menu together with the soul link rules, in two linked games.

    cd tests/vanilla && python3 -m unittest -v test_menu_rules
"""

import unittest

from linked import LinkedPlatinum, Pair
import test_menu
try:
    import test_rules
except ImportError:
    test_rules = None           # the soul link rules aren't in this build

SETTINGS = {"Vanilla.Rules": 1, "Vanilla.Menu": 1, "Vanilla.Items": 1, "Vanilla.LevelCap": 1}


class Hands(test_menu.Player):
    """The menu's buttons in a game that is already there"""
    def __init__(self, game):
        self.game = game
        test_rules.agent(game)
        self.find()


@unittest.skipUnless(test_rules, "needs the soul link rules")
class MenuAndRules(unittest.TestCase):
    def setUp(self):
        r = test_rules
        mons = ((r.TURTWIG, 30, r.STARTER), (r.STARLY, 30, None), (r.SHINX, 5, r.ROUTE_202))
        self.pair = Pair(*(test_rules.start(n, SETTINGS, mons) for n in (1, 2)))
        self.addCleanup(self.pair.close)
        self.a, self.b = self.pair.a, self.pair.b
        self.pair.connect()
        self.pair.run(150)

    def test_dead_stay_dead(self):
        find, party, TURTWIG = test_rules.find, test_rules.party, test_rules.TURTWIG
        hands = Hands(self.b)
        hands.open()                    # the friend has the menu open while it happens
        test_rules.lose_first(self.a)
        self.pair.run(400)
        self.assertTrue(find(self.a, TURTWIG).dead)
        self.assertFalse(find(self.b, TURTWIG).dead, "not while the menu is open")
        hands.pick("Heal")
        hands.through()
        hands.pick("Level")
        hands.answer(True)
        hands.through()
        while hands.message_open():     # those that could evolve
            hands.answer(False)
            self.b.run(20)
        hands.close()
        self.pair.run(200)
        gone = find(self.b, TURTWIG)
        self.assertTrue(gone.dead)
        self.assertEqual((gone.where, len(party(self.b))), (15, 2))

        for game in (self.a, self.b):   # and nothing brings them back
            hands = Hands(game)
            box, slot = next((n // 30, n % 30) for n in range(540) if hands.get_boxed(n, 172)
                             and hands.get_boxed(n, test_menu.SPECIES) == TURTWIG)
            before = game.read(hands.boxed(box * 30 + slot), 136)
            hands.open()
            hands.pick("Heal")
            hands.through()
            hands.pick("Level")
            hands.message()
            if game is self.a:
                hands.answer(True)
                hands.message()
            for _ in range(60):
                if hands.list_open():
                    break
                game.press("b", 3, 40)
            hands.close()
            self.pair.run(100)
            self.assertEqual(game.read(hands.boxed(box * 30 + slot), 136), before)
            self.assertTrue(find(game, TURTWIG).dead)


if __name__ == "__main__":
    unittest.main()
