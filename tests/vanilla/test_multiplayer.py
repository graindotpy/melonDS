"""Two players of the original Platinum see each other in the overworld:
Multiplayer.cpp and guest/multiplayer.c in src/frontend/qt_sdl/vanilla.

Each side is asked where the other one's character stands, and that is compared
with where the other one really is."""

import functools
import os
import random
import struct
import unittest

from linked import LinkedPlatinum, Pair
from platinum import PLAYER, Platinum, enum, ready_to_travel

ON = {"Vanilla.Multiplayer": 1}
FIRST, LAST = 0x5600, 0x56FF        # local IDs of the characters we add
HIDDEN = 1 << 9                     # Character.status
MAPS = enum("map_headers")
SANDGEM, CENTER, CENTER_2F, ROUTE_201, ROUTE_202 = (MAPS["MAP_HEADER_" + name] for name in (
    "SANDGEM_TOWN", "SANDGEM_TOWN_POKECENTER_1F", "SANDGEM_TOWN_POKECENTER_2F", "ROUTE_201", "ROUTE_202"))
NORTH, SOUTH, WEST, EAST = range(4)
SECOND = 60
FRIEND = 0x5600                     # local ID of the only one in a pair
SURFING = 4                         # PlayerAvatar transition


@functools.lru_cache(None)
def traveller(seed):
    """Stands in Sandgem Town, made without any feature"""
    game = ready_to_travel(seed)
    game.quiet()
    game.warp("MAP_HEADER_SANDGEM_TOWN", 180 if seed == 1 else 182, 850)
    state = game.store(), game.site
    game.close()
    return state


def start(game, seed):
    state, game.site = traveller(seed)
    game.load(state)
    return game


def friends(game):
    return [c for c in game.characters() if FIRST <= c.id <= LAST]


def people(game):
    """The map's own: (map, id, graphics)"""
    return sorted((c.map, c.id, c.graphics) for c in game.characters() if c.id != PLAYER and not FIRST <= c.id <= LAST)


def look(c):
    return c and (c.graphics, c.direction, c.x, c.y, c.z, bool(c.status & HIDDEN))


class Together(unittest.TestCase):
    def setUp(self):
        self.pair = Pair(start(LinkedPlatinum(ON), 1), start(LinkedPlatinum(ON), 2))
        self.a, self.b = self.pair.a, self.pair.b
        self.addCleanup(self.pair.close)
        self.pair.connect()
        self.pair.run(20)

    def other(self, game):
        return self.b if game is self.a else self.a

    def friend(self, game):
        """What game shows of the other player, or None"""
        found = friends(game)
        self.assertLessEqual(len(found), 1, "the friend is there twice")
        return found[0] if found else None

    def right(self, game):
        """Whether the other one's character is just like they are"""
        return look(self.friend(game)) == look(self.other(game).player())

    def assertSeen(self, within=5 * SECOND, by=None):
        """How fast it has to be is for Movement to test"""
        games = (by,) if by else (self.a, self.b)
        for _ in range(within):
            if all(map(self.right, games)):
                break
            self.pair.run(1)
        self.pair.run(8)
        for game in games:
            self.assertEqual(look(self.friend(game)), look(self.other(game).player()))
        self.assertEqual([game.refused_writes for game in games], [0] * len(games))

    def assertGone(self, *by):
        for game in by or (self.a, self.b):
            self.assertIsNone(self.friend(game))

    def travel(self, a=None, b=None, to="SANDGEM_TOWN", direction=SOUTH):
        """One or both, to (x, z) there"""
        trips = [(game, at) for game, at in ((self.a, a), (self.b, b)) if at]
        for game, at in trips:
            game.start_warp("MAP_HEADER_" + to, *at, direction)
        self.pair.until("the map change", lambda: all(
            game.walking() and game.location()[1:3] == at for game, at in trips), 1200)
        self.pair.run(20)

    def walk_to(self, *trips, keys=""):
        """(game, x, z) of one or more who walk at once: sideways, then up or down"""
        def way(game, x, z):
            at = game.player()
            if (at.x, at.z) == (x, z):
                return ""
            return (("right" if at.x < x else "left") if at.x != x else "down" if at.z < z else "up") + keys
        for _ in range(600):
            ways = {game: way(game, x, z) for game, x, z in trips}
            if not any(ways.values()):
                break
            if len(trips) == 1:
                trips[0][0].run(1, *ways.values())
            else:
                self.pair.run(1, ways[self.a], ways[self.b])
        for game, x, z in trips:
            self.assertEqual(game.player()[6::2], (x, z))

    def on(self, game, keys):
        """Presses that until menus, texts and battles are over"""
        for _ in range(500):
            if game.walking():
                return
            game.press(keys, 2, 6)
        self.fail("it doesn't end")

    def through_door(self, game, way, map_id):
        for _ in range(60):
            if game.walking():
                game.run(1, way)
        self.pair.until("the door", lambda: game.walking() and game.location()[0] == map_id, 600)


class Places(Together):
    def test_in_and_out_of_a_building(self):
        self.travel((177, 845), (179, 846))
        self.assertSeen()
        seen = set()
        self.b.after.append(lambda game: seen.update(c[6::2] for c in friends(game)))
        self.through_door(self.a, "up", CENTER)
        self.pair.run(20)
        self.assertGone()
        self.walk_to((self.b, 175, 846))
        self.assertGone()
        self.through_door(self.a, "down", SANDGEM)
        self.assertSeen()
        self.assertEqual(self.a.location(), (SANDGEM, 177, 843, SOUTH))
        self.assertEqual(seen, {(177, z) for z in (842, 843, 844, 845)})

    def test_both_inside_and_upstairs(self):
        self.travel((177, 843), (177, 844), direction=NORTH)
        self.pair.run(30, "up", "up")
        self.pair.until("the door", lambda: all(
            game.walking() and game.location()[0] == CENTER for game in (self.a, self.b)), 900)
        self.assertSeen()
        for game in (self.a, self.b):
            self.walk_to((game, 8, 10))
            self.walk_to((game, 3, 10))
        self.assertSeen()

        self.through_door(self.a, "left", CENTER_2F)
        self.pair.run(20)
        self.assertGone()
        self.through_door(self.b, "left", CENTER_2F)
        self.assertSeen()
        self.walk_to((self.b, 5, 8))
        self.through_door(self.a, "left", CENTER)
        self.pair.run(20)
        self.assertGone()
        self.walk_to((self.b, 3, 10))
        self.through_door(self.b, "left", CENTER)
        self.assertSeen()

    def test_same_tile_in_two_buildings(self):
        self.travel((8, 9), (8, 8), to="SANDGEM_TOWN_POKECENTER_1F")
        self.assertSeen()
        self.travel((8, 9), to="JUBILIFE_CITY_POKECENTER_1F")
        self.pair.run(20)
        self.assertGone()

    def test_next_zone_together(self):
        alone = start(Platinum(), 1)
        self.addCleanup(alone.close)
        self.travel((184, 836), (185, 837), direction=NORTH)
        alone.warp("MAP_HEADER_SANDGEM_TOWN", 184, 836, NORTH)
        self.assertSeen()
        for z, zone in ((827, ROUTE_202), (836, SANDGEM)):
            self.walk_to((self.a, 184, z), (self.b, 185, z + 1))
            self.walk_to((alone, 184, z))
            alone.run(20)
            self.assertSeen()
            self.assertEqual((self.a.location()[0], self.b.location()[0]), (zone, zone))
            self.assertEqual(people(self.a), people(alone))
            self.assertEqual(people(self.a), people(self.b))

    def test_next_zone_one_by_one(self):
        self.travel((163, 846), (163, 847), direction=WEST)
        self.assertSeen()
        self.walk_to((self.a, 157, 846))
        self.assertSeen()
        self.assertEqual((self.a.location()[0], self.b.location()[0]), (ROUTE_201, SANDGEM))
        self.walk_to((self.b, 158, 847))
        self.assertSeen()
        self.walk_to((self.a, 163, 846))
        self.assertSeen()
        self.assertEqual((self.a.location()[0], self.b.location()[0]), (SANDGEM, ROUTE_201))

    def test_out_of_sight(self):
        self.travel((162, 846), (183, 846))
        self.pair.run(20)
        self.assertGone()
        self.walk_to((self.b, 175, 846))
        self.assertSeen()
        self.walk_to((self.b, 183, 846), keys=" b")
        self.pair.run(5 * SECOND)
        self.assertGone()


class Movement(Together):
    """In step with the other one: a second behind at most, and at rest on the
    same tile soon after them."""

    def follow(self, moves, slack=SECOND):
        """moves are (keys, frames) for a"""
        off = 0
        paths, looks = ([], []), set()
        for keys, frames in moves:
            for _ in range(frames):
                self.pair.run(1, keys)
                me, friend = self.a.player(), self.friend(self.b)
                self.assertIsNotNone(friend)
                looks.add(look(me))
                for path, c in zip(paths, (me, friend)):
                    if path[-1:] != [c[6::2]]:
                        path.append(c[6::2])
                off = off + 1 if max(abs(me.x - friend.x), abs(me.z - friend.z)) > 3 else 0
                self.assertLessEqual(off, SECOND, "too far behind for too long: %s, not %s" % (look(friend), look(me)))
        self.pair.run(16)                               # a's last step
        self.assertSeen(slack)
        # the same way too, without a step back
        self.assertGreater(len(looks), 1)
        self.assertEqual(paths[1], paths[0][:len(paths[1])])

    def test_walking(self):
        self.travel((163, 846), (172, 847))
        self.follow([("right", 160), ("up", 40), ("left", 90), ("down", 40)])

    def test_turning_and_walls(self):
        self.travel((177, 845), (179, 846))
        self.follow([("left", 2), (0, 20), ("up", 2), (0, 20), ("right", 2), (0, 20)])
        self.walk_to((self.a, 178, 843))
        self.assertSeen(SECOND)
        self.follow([("up", 100), (0, 5), ("down", 30)])

    def test_along_a_wall(self):
        self.travel((189, 844), (182, 847))
        self.follow([("right", 14), ("down", 16)] * 6 + [("left b", 70)])

    def test_running(self):
        self.travel((163, 846), (172, 847))
        self.follow([("right b", 120), ("up b", 20), ("left b", 100), ("right b", 40), ("right", 40)])

    def test_cycling(self):
        self.travel((165, 846), (172, 847))
        self.a.become("CYCLING")
        self.assertSeen(SECOND)
        self.follow([("right", 70), ("left", 40), ("up", 20), ("right", 40)])
        self.a.become("WALKING")
        self.assertSeen(SECOND)

    def test_surfing(self):
        self.travel((176, 872), (175, 871), to="ROUTE_219")
        self.a.place(176, 0, 875, SOUTH)
        self.a.become("SURFING")
        self.assertSeen(SECOND)
        self.assertEqual(self.friend(self.b).graphics, 178)
        self.follow([("down", 60), ("left", 40), ("up", 30), ("right", 60)])
        self.a.become("WALKING")
        self.assertSeen(SECOND)

    def test_fishing(self):
        self.travel((176, 872), (175, 871), to="ROUTE_219")
        self.assertSeen()
        self.a.fish()
        poses = set()
        for _ in range(3 * SECOND):
            self.pair.run(1)
            if self.a.player().graphics == self.friend(self.b).graphics == 188:
                poses.add(self.b.u32(self.friend(self.b).addr + 40 * 4))
        self.assertGreater(len(poses), 1)
        self.on(self.a, "b")
        self.assertSeen(SECOND)
        self.assertEqual(self.friend(self.b).graphics, 0)

    def test_moved_by_a_script(self):
        self.travel((177, 846), (179, 847))
        for x, direction in ((177, WEST), (177, NORTH), (175, NORTH), (176, EAST), (176, SOUTH)):
            self.a.place(x, 2, 846, direction)
            self.pair.run(SECOND)
            self.assertEqual(look(self.friend(self.b))[1:3], (direction, x))
            self.assertSeen(1)

    def test_ledge(self):
        self.travel((169, 821), (171, 821), to="ROUTE_202")
        self.follow([("down", 80)])
        self.assertGreater(self.a.player().z, 824)

    def test_ice(self):
        self.travel((12, 25), (11, 26), to="SNOWPOINT_CITY_GYM")
        self.assertSeen()
        self.follow([("right", 10), (0, 60)])
        self.assertEqual(self.a.player().x, 17)


class Busy(Together):
    def setUp(self):
        super().setUp()
        self.travel((180, 846), (182, 847))
        self.assertSeen()

    def test_wild_battle(self):
        self.b.start_battle(species=399, level=5)
        self.pair.until("the battle", lambda: not self.b.walking(), 300)
        self.walk_to((self.a, 176, 846))
        self.assertSeen(by=self.a)          # b still stands there
        self.pair.run(3 * SECOND)
        self.travel((8, 9), to="SANDGEM_TOWN_POKECENTER_1F")
        self.pair.run(20)
        self.assertGone(self.a)
        self.travel((181, 845))
        self.assertSeen(by=self.a)
        self.assertFalse(self.b.walking())
        while not self.b.walking():
            self.b.tap(128, 180, 2, 6)      # run, or the next text
            self.assertLess(self.pair.frames, 6000)
        self.assertSeen()
        self.walk_to((self.a, 183, 847))
        self.assertSeen()

    def test_trainer_battle(self):
        self.b.start_battle(trainer=enum("trainers")["TRAINER_YOUNGSTER_TRISTAN"])
        self.pair.until("the battle", lambda: not self.b.walking(), 300)
        self.travel((8, 9), to="SANDGEM_TOWN_POKECENTER_1F")
        self.on(self.b, "a")
        self.assertGone()
        self.travel((181, 845))
        self.assertSeen()

    def test_menu_and_bag(self):
        self.b.press("x", 4, 40)
        self.assertFalse(self.b.walking())
        self.walk_to((self.a, 177, 846))
        self.assertSeen()
        process = self.b.u32(self.b.field)
        self.b.press("a", 4, 10)            # the bag is on top
        self.pair.until("the bag", lambda: self.b.u32(process + 4), 200)
        self.walk_to((self.a, 183, 844))
        self.travel((8, 9), to="SANDGEM_TOWN_POKECENTER_1F")
        self.on(self.b, "b")
        self.assertGone()
        self.travel((181, 845))
        self.assertSeen()

    def test_friend_goes_while_you_talk(self):
        self.travel((183, 847), (183, 853), direction=NORTH)
        self.assertSeen()
        self.b.press("a")
        self.assertFalse(self.b.walking())
        self.walk_to((self.a, 178, 847))
        self.assertSeen()
        self.assertFalse(self.b.walking())
        self.travel((8, 9), to="SANDGEM_TOWN_POKECENTER_1F")
        self.on(self.b, "b")
        self.pair.run(SECOND)
        self.assertGone()
        self.travel((181, 845))
        self.assertSeen()


class Leaks(Together):
    def used(self, game):
        return game.free_memory(), game.sprites(), game.mounts(), len(game.characters())

    def test_many_map_changes(self):
        # VANILLA_CHANGES=120 for a long one. A multiple of 4
        changes = int(os.environ.get("VANILLA_CHANGES", 4))
        alone = start(Platinum(), 1)
        self.addCleanup(alone.close)
        there, back = (("SANDGEM_TOWN_POKECENTER_1F", (8, 9), (9, 9)), ("SANDGEM_TOWN", (180, 850), (182, 850)))
        used = []
        for n in range(1, changes + 1):
            name, a, b = there if n % 2 else back
            self.travel(a, b, name)
            self.assertSeen()
            if n in (2, changes // 2, changes):
                used.append(self.used(self.a))
        for name, a, _ in (there, back):
            alone.warp("MAP_HEADER_" + name, *a)
        alone.run(40)
        self.assertEqual(used, [used[0]] * len(used))
        self.assertGreater(len(used), 1)
        memory, sprites, mounts, characters = self.used(alone)
        self.assertEqual(used[0], (memory, sprites, mounts, characters + 1))

    def test_friend_comes_and_goes(self):
        self.travel((161, 846), (188, 846))
        self.assertGone()
        before = self.used(self.b)
        for how in ("CYCLING", "SURFING", "FISHING", "WALKING"):
            for back in (False, True):
                self.a.place(175, 2, 846, WEST)
                self.assertSeen()
                self.a.become(how)
                self.assertSeen()
                self.assertEqual(self.b.mounts(), how == "SURFING")
                if back:
                    self.a.become("WALKING")
                    self.assertSeen()
                self.a.place(161, 2, 846, WEST)
                self.pair.run(10)
                self.assertGone()
                self.assertEqual(self.used(self.b), before)
                self.a.become("WALKING")


class Overlap(Together):
    """The friend stands on top of something"""

    def cover(self, thing):
        """Puts it behind the friend in the game's list, where it's found last"""
        man = self.b.u32(self.b.field + 0x38)
        zone, number, y = thing.map, thing.id, self.b.player().y
        self.a.place(thing.x + 40, y, thing.z, SOUTH)
        self.pair.run(10)
        self.assertGone(self.b)
        self.b.call("MapObject_Delete", thing.addr)
        self.a.place(thing.x, y, thing.z, SOUTH)
        self.assertSeen()
        self.b.call("MapObjectMan_AddMapObjectFromLocalID", man, number,
                    self.b.call("MapHeaderData_GetNumObjectEvents", self.b.field), zone,
                    self.b.call("MapHeaderData_GetObjectEvents", self.b.field))
        again = self.thing(thing.x, thing.z)
        self.assertEqual(again.id, number)
        self.assertLess(self.friend(self.b).addr, again.addr)
        self.assertEqual(self.friend(self.b)[6:], again[6:])

    def thing(self, x, z):
        return next(c for c in self.b.characters() if c[6::2] == (x, z) and c.id < 0x100)

    def talks_to(self):
        """What the script that runs now belongs to"""
        self.assertFalse(self.b.walking())
        found = self.b.u32(self.b.call("FieldSystem_GetScriptMemberPtr", self.b.field, 10))
        return next(c.id for c in self.b.characters() if c.addr == found)

    def test_person_and_sign(self):
        for at, way in (((183, 852), SOUTH), ((174, 854), SOUTH)):
            self.travel((at[0] + 1, at[1] + 1), (at[0], at[1] + 1), direction=NORTH)
            thing = self.thing(*at)
            self.cover(thing)
            self.b.press("a")
            self.assertEqual(self.talks_to(), thing.id)
            self.on(self.b, "b")

    def test_item(self):
        def antidotes():
            bag = self.b.call("SaveData_GetBag", self.b.call("SaveData_Ptr"))
            return self.b.call("Bag_GetItemQuantity", bag, enum("items")["ITEM_ANTIDOTE"], 11)
        self.travel((170, 878), (170, 877), to="ROUTE_219", direction=WEST)
        ball = self.thing(169, 877)
        self.cover(ball)
        self.assertEqual(antidotes(), 0)
        self.b.press("a")
        self.assertEqual(self.talks_to(), ball.id)
        self.on(self.b, "a")
        self.assertEqual(antidotes(), 1)
        self.assertNotIn(ball.id, [c.id for c in self.b.characters()])
        self.assertSeen()

    def test_on_a_bridge_above(self):
        self.travel((7, 9), to="ROUTE_206_CYCLING_ROAD_NORTH_GATE")
        self.travel(b=(299, 613), to="ROUTE_206")
        self.a.become("CYCLING")            # or nobody is let through
        self.through_door(self.a, "down", MAPS["MAP_HEADER_ROUTE_206"])
        while self.a.player().z < 600:
            self.pair.run(1, "down")
        self.assertSeen()
        self.assertGreater(self.friend(self.b).y, self.b.player().y + 8)

    def test_nobody_is_in_the_way(self):
        self.travel((180, 846), (177, 846))
        self.walk_to((self.b, 183, 846))
        self.walk_to((self.a, 184, 846), (self.b, 180, 846))
        self.assertSeen()

    def test_talk_to_the_friend(self):
        self.travel((180, 846), (180, 847), direction=NORTH)
        self.b.press("a")
        self.assertTrue(self.b.walking())

    def test_crowded_map(self):
        alone = start(Platinum(), 2)
        self.addCleanup(alone.close)
        alone.warp("MAP_HEADER_HEARTHOME_CITY", 479, 696)
        self.travel((481, 696), (479, 696), to="HEARTHOME_CITY")
        self.a.become("CYCLING")
        self.assertSeen()
        self.assertGreater(len(people(alone)), 25)
        self.assertEqual(people(self.b), people(alone))

    def test_no_room(self):
        # The game has room for 64. Six stay free for its own people
        man = self.b.u32(self.b.field + 0x38)
        self.a.place(210, 2, 850, SOUTH)
        self.pair.run(10)
        self.assertGone(self.b)
        extra = []
        while len(self.b.characters()) < 59:
            extra.append(self.b.call("MapObjectMan_AddMapObject", man, 175, 856, SOUTH, 0, 0, SANDGEM))
        self.a.place(180, 2, 850, SOUTH)
        self.pair.run(40)
        self.assertGone(self.b)
        self.assertIsNotNone(self.friend(self.a))
        self.b.call("MapObject_Delete", extra.pop())
        self.assertSeen()


class Saving(Together):
    def test_save_next_to_the_friend(self):
        alone = start(LinkedPlatinum(ON), 2)
        self.addCleanup(alone.close)
        self.assertSeen()
        alone.run(self.pair.frames)
        self.b.save()
        alone.save()
        self.assertIsNotNone(self.friend(self.b))
        self.assertEqual(self.b.save_chip(), alone.save_chip())
        self.assertEqual(self.b.rng(), alone.rng())
        around = people(self.b)

        # Off and on, then L+R+Start+Select
        for again in (lambda: self.pair.restart("b"), lambda: self.pair.run(10, 0, "l r start select")):
            self.walk_to((self.b, 184, 851))
            self.assertSeen()
            again()
            self.pair.run(SECOND)
            self.assertGone(self.a)
            self.b.continue_game()
            self.assertEqual(self.b.location()[1:3], (182, 850))
            self.assertSeen()
            self.assertEqual(people(self.b), around)


class Line(Together):
    """Messages that are late, uneven or lost"""

    def wander(self, seed=1):
        """Both, but never out of each other's sight"""
        rng = random.Random(seed)
        for _ in range(3):
            self.walk_to(*((game, rng.randint(169, 180), rng.randint(844, 848)) for game in (self.a, self.b)),
                         keys=rng.choice(("", " b")))

    def setUp(self):
        super().setUp()
        self.travel((172, 846), (176, 846))

    def test_late(self):
        self.pair.delay = 30
        self.wander()
        self.assertSeen()

    def test_uneven(self):
        rng = random.Random(2)
        self.b.after.append(lambda _: setattr(self.pair, "delay", rng.choice((0, 0, 3, 25))))
        self.wander()
        self.assertSeen()

    def test_lost(self):
        rng = random.Random(3)
        self.pair.lose = lambda sender, message: rng.random() < 0.3
        self.wander()
        self.pair.lose = None
        self.assertSeen()

    def test_dead_line(self):
        self.pair.lose = lambda sender, message: True
        self.wander()
        self.pair.run(5 * SECOND)
        self.assertGone()
        self.pair.lose = None
        self.assertSeen()

    def test_leaves_for_good(self):
        self.pair.disconnect("b")
        self.pair.run(6 * SECOND)
        self.assertGone()
        self.walk_to((self.a, 178, 846))
        self.assertGone()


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
        self.assertEqual(a.shown(), ["Off for the other player: See each other"])
        self.assertEqual(b.shown(), ["Only on for the other player: See each other"])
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
