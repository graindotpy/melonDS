"""Whatever is not one of the features plays as in the original game."""

import random
import unittest

from linked import LinkedPlatinum, Pair
from platinum import Platinum, enum, ready_to_travel
from witness import compare

# All of them. Their options are what a new player has, so no level cap
FEATURES = ("Vanilla.Multiplayer", "Vanilla.Rules", "Vanilla.Items", "Vanilla.Followers", "Vanilla.Hms", "Vanilla.Menu")
FRIEND = 0x5601         # local ID of player 2's character
PLACES = {
    "a route with trainers": ("ROUTE_202", 171, 820),
    "a town": ("SANDGEM_TOWN", 180, 850),
    "a building": ("SANDGEM_TOWN_POKECENTER_1F", 8, 9),
    "a gym with a puzzle": ("SNOWPOINT_CITY_GYM", 12, 25),
    "at the water": ("ROUTE_219", 176, 872),
}


def everything(**more):
    return dict({name: 1 for name in FEATURES}, **{"Vanilla." + k: v for k, v in more.items()})


def fighting(seed, loops, others=("b", "down", "right")):
    """Mostly the first choice of everything, or only that"""
    r, out = random.Random(seed), []
    while len(out) < loops:
        out += [r.choice(("a",) * 5 + others)] * 3 + [""] * r.randint(3, 25)
    return out[:loops]


class Vanilla(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.plain = LinkedPlatinum()
        cls.other = LinkedPlatinum(everything())
        ready_to_travel(1, cls.plain)
        cls.start = cls.plain.store()

    @classmethod
    def tearDownClass(cls):
        cls.plain.close()
        cls.other.close()

    def assertSame(self, state, **how):
        result = compare(self.plain, self.other, state, **how)
        self.assertIsNone(result.difference)
        return result

    def test_nothing_changes_when_all_is_off(self):
        self.assertEqual(self.plain.changes(), "")
        original = Platinum()
        self.addCleanup(original.close)
        self.plain.load(self.start)
        self.plain.remove_agent()
        state = self.plain.store()
        result = compare(original, self.plain, state)
        self.assertIsNone(result.difference)
        self.assertEqual(*result.frames)
        self.assertEqual(original.read(0x02000000, 0x400000), self.plain.read(0x02000000, 0x400000))

    def test_random_play(self):
        for name, place in PLACES.items():
            self.plain.load(self.start)
            self.plain.warp("MAP_HEADER_" + place[0], *place[1:])
            self.plain.run(30)
            self.plain.remove_agent()
            state = self.plain.store()
            with self.subTest(name):
                result = self.assertSame(state, seed=len(name))
                self.assertGreater(len({note[6] for note in result.notes}), 5)      # it got around
                self.assertLess(abs(result.frames[0] - result.frames[1]), 20)

    def test_random_play_next_to_a_friend(self):
        # the friend is one more character, and the rules write their record
        a, b = LinkedPlatinum(everything()), LinkedPlatinum(everything())
        pair = Pair(a, b)
        self.addCleanup(pair.close)
        b.load(ready_to_travel(2).store())
        b.warp("MAP_HEADER_ROUTE_202", 172, 830)
        pair.connect()
        self.plain.load(self.start)
        self.plain.remove_agent()
        seen = []
        result = compare(self.plain, a, self.plain.store(), 3, 1500, lambda game: seen.append(
            any(c.id == FRIEND for c in game.characters())), ignore=("save data", "list of characters", "characters"))
        self.assertIsNone(result.difference)
        self.assertGreater(sum(seen), 100)
        self.assertGreater(len({note[6] for note in result.notes}), 10)

    def experience(self, game):
        party = game.call("SaveData_GetParty", game.call("SaveData_Ptr"))
        first = game.call("Party_GetPokemonBySlotIndex", party, 0)
        return game.call("Pokemon_GetValue", first, enum("pokemon_data_params")["MON_DATA_EXPERIENCE"], 0)

    def battle(self, *buttons, **how):
        self.plain.load(self.start)
        self.plain.start_battle(**how)
        self.plain.remove_agent()
        state = self.plain.store()
        result = self.assertSame(state, buttons=fighting(*buttons))
        self.assertLess(abs(result.frames[0] - result.frames[1]), 20)
        return result

    def test_battle_with_bag_and_party(self):
        self.battle(1, 2500, species=77, level=30)

    def test_trainer_battle(self):
        self.battle(1, 2500, trainer=1)

    def test_battle_won(self):
        # what it earned is in the save data once it is over
        self.plain.load(self.start)
        before = self.experience(self.plain)
        self.battle(1, 3000, (), species=399, level=5)
        self.assertTrue(self.plain.walking() and self.other.walking())
        chips = []
        for game in (self.plain, self.other):
            game.install_agent()
            self.assertGreater(self.experience(game), before)
            game.save()
            chips.append(game.save_chip())
        self.assertEqual(*chips)


if __name__ == "__main__":
    unittest.main()
