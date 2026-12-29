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


@unittest.skipUnless(test_rules, "needs the soul link rules")
class Reopen(unittest.TestCase):
    """A route that somebody lost, such as to a Pokemon they already had, for another try"""
    ENTRY = "Reopen this route"

    def link(self, *settings):
        r = test_rules
        self.pair = Pair(*(r.start(n, SETTINGS, ((r.TURTWIG, 30, r.STARTER), (r.STARLY, 30, None))) for n in (1, 2)))
        self.addCleanup(self.pair.close)
        self.a, self.b = self.pair.a, self.pair.b
        self.pair.connect()
        self.pair.run(200)

    def ask(self, game, says="Open this route again"):
        """What the menu says to it, and yes if it can be done"""
        hands = Hands(game)
        hands.open()
        hands.pick(self.ENTRY)
        if says.startswith("Open"):
            self.assertIn(says, hands.answer(True))
            self.assertIn("save the game, both of you", hands.through())
        else:
            self.assertIn(says, hands.through())
        hands.close()

    def lists(self, game):
        record = test_rules.Record(game)
        return record.used, record.failed, record.lost

    def said(self, game, text):
        self.assertIn(text, " | ".join(game.shown()))

    def test_another_try(self):
        r = test_rules
        self.link()
        a, b, here = self.a, self.b, {r.ROUTE_202}
        r.flee(a)
        self.pair.run(200)
        self.assertEqual((self.lists(a), self.lists(b)), ((here, here, set()), (set(), set(), here)))
        self.ask(a)
        self.pair.run(400)
        for game in (a, b):
            self.assertEqual(self.lists(game), (set(), set(), set()))
            self.said(game, "Route 202 is open again for you and your friend")
        r.agent(a)
        self.ask(a, "Nobody has lost this route")
        r.catch(a, r.BIDOOF)
        r.catch(b, r.SHINX)
        self.pair.run(600)
        self.said(a, "your BIDOOF and your friend's SHINX are linked now (Route 202)")
        self.assertEqual((self.lists(a), self.lists(b)), ((here, set(), set()),) * 2)

        # after that it counts like any other
        r.swap(a, 0, 2)
        r.lose_first(a)
        self.pair.run(600)
        self.assertTrue(r.find(a, r.BIDOOF).dead and r.find(b, r.SHINX).dead)
        self.ask(b, "has died, so")

    def test_the_friends_one_comes_back(self):
        """It was only dead because the other one caught nothing. Its player asks"""
        r = test_rules
        self.link()
        a, b, here = self.a, self.b, {r.ROUTE_202}
        r.catch(b, r.SHINX)
        self.pair.run(200)
        r.flee(a)
        self.pair.run(400)
        self.assertEqual((r.find(b, r.SHINX).dead, r.find(b, r.SHINX).where), (True, 15))
        self.ask(b)
        self.pair.run(400)
        self.assertEqual((r.find(b, r.SHINX).dead, r.find(b, r.SHINX).where), (False, 15))
        self.said(b, "your SHINX is alive again, in PC box 15")
        self.assertEqual((self.lists(a), self.lists(b)), ((set(),) * 3, (here, set(), set())))
        r.catch(a, r.BIDOOF)
        self.pair.run(600)
        self.said(b, "your SHINX and your friend's BIDOOF are linked now (Route 202)")
        self.assertFalse(r.find(b, r.SHINX).dead)
        # it can die like any other
        r.agent(a)
        r.swap(a, 0, 2)
        r.lose_first(a)
        self.pair.run(600)
        self.assertTrue(r.find(b, r.SHINX).dead)

    def test_the_friend_is_busy(self):
        """Then it waits, for both. Being apart for long ends it, and nothing has changed"""
        r = test_rules
        self.link()
        a, b, here = self.a, self.b, {r.ROUTE_202}
        r.flee(a)
        self.pair.run(200)
        lost = (here, here, set()), (set(), set(), here)
        r.fight(b)                  # refused there, but a battle all the same
        self.ask(a)
        self.pair.run(300)
        self.assertEqual((self.lists(a), self.lists(b)), lost)
        r.run_away(b)
        self.pair.run(300)
        self.assertEqual((self.lists(a), self.lists(b)), ((set(),) * 3,) * 2)

        r.flee(a)
        self.pair.run(200)
        self.assertEqual((self.lists(a), self.lists(b)), lost)
        r.fight(b)
        self.ask(a)
        self.pair.disconnect()
        r.run_away(b)
        self.pair.run(1300)
        self.pair.connect()
        self.pair.run(500)
        self.assertEqual((self.lists(a), self.lists(b)), lost)

    def test_something_else_while_it_waits(self):
        """The route stays closed for the one who isn't busy as well"""
        r = test_rules
        self.link()
        a, b, here = self.a, self.b, {r.ROUTE_202}
        r.flee(a)
        self.pair.run(200)
        r.fight(a)
        self.ask(b)
        r.agent(b)
        r.give(b, r.SHINX, 5, r.ROUTE_203)      # used, but the record doesn't have it yet
        self.pair.run(300)
        self.assertEqual((self.lists(a), self.lists(b)), ((here, here, set()), ({r.ROUTE_203}, set(), here)))
        r.run_away(a)
        self.pair.run(400)
        self.assertEqual((self.lists(a), self.lists(b)), ((set(),) * 3, ({r.ROUTE_203}, set(), set())))

    def test_dropped_at_once(self): self.dropped(0, 6, 12, 18)
    def test_dropped_later(self): self.dropped(24, 40, 60)

    def dropped(self, *moments):
        """The connection goes at any moment while a route is being opened"""
        r = test_rules
        self.link()
        a, b = self.a, self.b
        r.catch(b, r.SHINX)
        self.pair.run(100)
        r.flee(a)
        self.pair.run(300)
        r.agent(a), r.agent(b)
        states = a.store(), b.store()
        for frames in moments:
            self.pair.disconnect()
            for game, state in zip((a, b), states):
                game.load(state)
            self.pair.connect()
            self.pair.run(200)
            hands = Hands(a)
            hands.open()
            hands.pick(self.ENTRY)
            hands.answer(True)
            hands.through()
            hands.wait_list()
            a.press("b", 3, 1)
            self.pair.run(frames)
            self.pair.disconnect()
            self.pair.run(120)
            self.pair.connect()
            self.pair.run(500)
            self.assertEqual((self.lists(a), self.lists(b)), ((set(),) * 3, ({r.ROUTE_202}, set(), set())), frames)
            self.assertFalse(r.find(b, r.SHINX).dead)

    def test_saved_and_not_saved(self):
        """It stays open after both saved. If only one did, it's as lost as before"""
        r = test_rules
        self.link()
        a, b, here = self.a, self.b, {r.ROUTE_202}
        r.flee(a)
        self.pair.run(200)
        for game in (a, b):
            r.agent(game)
            game.save()
        before = b.save_chip()
        self.ask(a)
        self.pair.run(300)
        for game in (a, b):
            r.agent(game)
            game.save()
        chips = a.save_chip(), b.save_chip()
        for friend, want in ((chips[1], ((set(),) * 3,) * 2), (before, ((here, here, set()), (set(), set(), here)))):
            self.pair.restart("a", chips[0])
            self.pair.restart("b", friend)
            a.continue_game()
            b.continue_game()
            self.pair.run(500)
            self.assertEqual((self.lists(a), self.lists(b)), want)

    def test_not_connected(self):
        r = test_rules
        self.link()
        r.flee(self.a)
        self.pair.run(200)
        self.pair.disconnect()
        self.pair.run(30)
        before = r.Record(self.a).raw
        self.ask(self.a, "You have to be connected")
        self.pair.connect()
        self.pair.run(300)
        self.assertEqual(r.Record(self.a).raw, before)

    def test_only_with_the_rules(self):
        """Without them, or before they have started, the menu doesn't have it"""
        for settings in (SETTINGS, {**SETTINGS, "Vanilla.Rules": 0}):
            game = test_rules.start(1, settings)
            hands = Hands(game)
            hands.open()
            self.assertEqual(hands.choices(), test_menu.MAIN)
            hands.close()
            game.close()


if __name__ == "__main__":
    unittest.main()
