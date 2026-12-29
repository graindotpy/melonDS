"""What the soul link window shows, with two linked copies of the real game."""

import json
import os
import unittest

from platinum import SOURCE, enum
from test_rules import (BIDOOF, LINKED, MAGIKARP, ROUTE_202, ROUTE_203, RULES, SHINX, STARLY, STARTER, TURTWIG,
                        Rules, agent, catch, flee, give, lose_first, party_at, start, to_box)

TOGETHER, SPLIT, DEAD, WAITING, SEVERAL, UNKNOWN, NONE = range(7)     # vanilla/Tracker.h: PairState
NOBODY, AWAY, NOT_YET, IS_LINKED, STRANGER, CROWD = range(6)          # FriendState
NO_CATCH, DIED = 1, 2                                                 # Missing
DETAILS = b"SLD1"


def ivs(game, slot):
    """As the game itself has them, in the order of the summary"""
    agent(game)
    mon = game.call("Party_GetPokemonBySlotIndex", party_at(game), slot)
    names = ("HP", "ATK", "DEF", "SPATK", "SPDEF", "SPEED")
    return [game.call("Pokemon_GetValue", mon, enum("pokemon_data_params")["MON_DATA_%s_IV" % n], 0) for n in names]


class Tracker(Rules):
    def pairs(self, game):
        return {p["key"]: p for p in game.tracker()["pairs"]}

    def test_a_pair(self):
        self.link(LINKED, LINKED)
        self.pair.run(60)
        a, b = self.a.tracker(), self.b.tracker()
        self.assertEqual((a["playing"], a["other"], a["other_details"]), (1, IS_LINKED, 1))
        pair, other = self.pairs(self.a)[ROUTE_202], self.pairs(self.b)[ROUTE_202]
        self.assertEqual((pair["place"], pair["state"]), ("Route 202", TOGETHER))
        self.assertEqual((pair["mine"]["name"], pair["mine"]["species_name"], pair["mine"]["box"]), ("SHINX", "Shinx", -1))
        # both sides see the same two
        self.assertEqual((pair["mine"], pair["theirs"]), (other["theirs"], other["mine"]))
        self.assertEqual([p["key"] for p in a["party"]], [p["key"] for p in b["party"]])
        self.assertEqual(pair["mine"]["icon"], 32 * 32)
        # and what the game says of them
        for game, seen in ((self.a, a), (self.b, b)):
            for slot, row in enumerate([p for p in seen["party"] if p["mine"]]):
                self.assertEqual(row["mine"]["ivs"], ivs(game, slot))
                mon = game.call("Party_GetPokemonBySlotIndex", party_at(game), slot)
                level = game.call("Pokemon_GetValue", mon, enum("pokemon_data_params")["MON_DATA_LEVEL"], 0)
                self.assertEqual(row["mine"]["level"], level)
        # nothing new, nothing told
        updates = self.a.tracker()["updates"]
        self.pair.run(300)
        self.assertEqual(self.a.tracker()["updates"], updates)

    def test_split(self):
        self.link(LINKED, LINKED)
        to_box(self.a, 0, 3)
        self.pair.run(120)
        for game, mine, theirs in ((self.a, 2, -1), (self.b, -1, 2)):
            seen = game.tracker()
            row, = [p for p in seen["party"] if p["key"] == ROUTE_202]
            self.assertEqual((row["state"], row["mine"]["box"], row["theirs"]["box"]), (SPLIT, mine, theirs))
            self.assertEqual(self.pairs(game)[ROUTE_202]["state"], SPLIT)

    def test_one_catches_and_the_other_does_not(self):
        self.link()
        catch(self.a, BIDOOF)
        self.pair.run(300)
        for game, mine, theirs in ((self.a, True, False), (self.b, False, True)):
            pair = self.pairs(game)[ROUTE_202]
            self.assertEqual((pair["state"], pair["mine"] is not None, pair["theirs"] is not None), (WAITING, mine, theirs))
        flee(self.b)
        self.pair.run(400)
        pair = self.pairs(self.a)[ROUTE_202]
        self.assertEqual((pair["state"], pair["theirs"], pair["theirs_missing"]), (DEAD, None, NO_CATCH))
        self.assertEqual((pair["mine"]["dead"], pair["mine"]["box"]), (1, 14))
        self.assertNotIn(BIDOOF, [p["mine"]["species"] for p in self.a.tracker()["party"] if p["mine"]])

    def test_death(self):
        self.link(LINKED, LINKED)
        lose_first(self.a)
        self.pair.run(400)
        for game in (self.a, self.b):
            pair = self.pairs(game)[ROUTE_202]
            self.assertEqual((pair["state"], pair["mine"]["dead"], pair["theirs"]["dead"]), (DEAD, 1, 1))
            self.assertEqual(game.tracker()["pairs"][-1]["key"], ROUTE_202)       # after the living
            self.assertNotIn(ROUTE_202, [p["key"] for p in game.tracker()["party"]])

    def test_the_friend_leaves_and_comes_back(self):
        self.link(LINKED, LINKED)
        self.pair.run(60)
        before = self.a.tracker()
        self.pair.disconnect()
        self.pair.run(60)
        after = self.a.tracker()
        self.assertEqual(after["other"], AWAY)
        self.assertEqual((after["party"], after["pairs"]), (before["party"], before["pairs"]))
        to_box(self.b, 0, 1)
        self.pair.run(60)
        self.assertEqual(self.a.tracker()["party"], before["party"])
        self.pair.connect()
        self.pair.run(120)
        self.assertEqual(self.a.tracker()["other"], IS_LINKED)
        self.assertEqual(self.pairs(self.a)[ROUTE_202]["state"], SPLIT)
        self.pair.restart("a")
        self.pair.run(60)
        self.assertEqual((self.a.tracker()["playing"], self.a.tracker()["party"]), (0, []))

    def test_a_friend_whose_version_has_no_tracker(self):
        """Their Pokemon still show, by name only"""
        self.link(LINKED, LINKED, connect=False)
        deliver = self.a.deliver
        self.a.deliver = lambda role, message: deliver(role, message.replace(DETAILS, b"????"))
        self.pair.connect()
        self.pair.run(200)
        seen, pair = self.a.tracker(), self.pairs(self.a)[ROUTE_202]
        self.assertEqual((seen["other"], seen["other_details"]), (IS_LINKED, 0))
        self.assertEqual((pair["state"], pair["theirs"]["name"], pair["theirs"]["details"]), (TOGETHER, "SHINX", 0))

    def test_alone(self):
        game = start(1, **LINKED)
        self.addCleanup(game.close)
        game.run(60)
        seen = game.tracker()
        self.assertEqual((seen["playing"], seen["other"]), (1, NOBODY))
        self.assertEqual({p["state"] for p in seen["pairs"]}, {UNKNOWN})

    def test_several_and_what_cannot_be_linked(self):
        two = {"mons": ((TURTWIG, 14, STARTER), (SHINX, 5, ROUTE_202), (BIDOOF, 6, ROUTE_202), (MAGIKARP, 5, None))}
        self.link(two, LINKED)
        self.pair.run(60)
        rows = self.a.tracker()["party"]
        self.assertEqual([p["mine"]["species"] if p["mine"] else None for p in rows][:4], [TURTWIG, SHINX, BIDOOF, MAGIKARP])
        self.assertEqual([p["state"] for p in rows][1:4], [SEVERAL, SEVERAL, NONE])
        self.assertEqual([p["theirs"] for p in rows][1:4], [None] * 3)
        self.assertEqual(self.pairs(self.b)[ROUTE_202]["state"], SEVERAL)

    def test_more_than_fit_in_one_message(self):
        self.link(LINKED, LINKED)
        for area in range(ROUTE_203, ROUTE_203 + 90):
            give(self.b, STARLY, 5, area, box=2 + area % 5)
        self.pair.run(300)
        seen = self.pairs(self.a)
        with open(os.path.join(SOURCE, "res/text/location_names.json")) as f:
            names = [m["en_US"] for m in json.load(f)["messages"]]
        for area in range(ROUTE_203, ROUTE_203 + 90):
            self.assertEqual(seen[area]["place"], names[area].replace("\u00e9", "e").replace("\u2019", "'"))
            self.assertEqual((seen[area]["state"], seen[area]["theirs"]["box"]), (WAITING, 1 + area % 5))
        # one part goes missing: they notice, and send it again
        self.pair.lose = lambda sender, message: DETAILS in message[:8]
        to_box(self.b, 0, 1)
        self.pair.run(30)
        self.pair.lose = None
        self.pair.run(200)
        self.assertEqual(self.pairs(self.a)[ROUTE_202]["state"], SPLIT)

    def test_names_and_levels(self):
        """From the player's own game file, for each speed of growing"""
        game = start(1, **LINKED)
        self.addCleanup(game.close)
        given = ((BIDOOF, 2, "Bidoof"), (122, 37, "Mr. Mime"), (439, 99, "Mime Jr."), (474, 100, "Porygon-Z"), (290, 44, "Nincada"),
                 (285, 71, "Shroomish"), (129, 1, "Magikarp"), (315, 50, "Roselia"), (113, 8, "Chansey"), (493, 80, "Arceus"))
        for n, (species, level, _) in enumerate(given):
            give(game, species, level, ROUTE_203 + n, box=1)
        game.run(120)
        seen = self.pairs(game)
        self.assertEqual([(m["species"], m["level"], m["species_name"]) for m in (seen[ROUTE_203 + n]["mine"] for n in range(len(given)))],
                         list(given))

    def test_nothing_is_written_for_it(self):
        self.link(LINKED, LINKED)
        self.pair.run(60)
        for game in (self.a, self.b):
            game.record_writes()
        self.pair.run(600)
        for game in (self.a, self.b):
            self.assertEqual((game.writes(), game.refused_writes), ([], 0))


if __name__ == "__main__":
    unittest.main()
