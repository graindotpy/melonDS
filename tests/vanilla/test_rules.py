"""Plays the soul link rules with two linked copies of the real game."""

import struct
import unittest

from linked import LinkedPlatinum, Pair
from platinum import AGENT, BOX, Platinum, bl, enum, new_game

RULES = {"Vanilla.Rules": 1}
SAVE_AT, SAVE_SIZE = 0x4428, 88         # rules.h: RULES_SAVE_OFFSET
DEAD = 0xD1ED
ROUTE_201, ROUTE_202, ROUTE_203, ROUTE_207, ROUTE_209 = 16, 17, 18, 22, 24
STARTER = (16, 24)                      # met there, and as a gift
BIDOOF, STARLY, SHINX, TURTWIG, CHIMCHAR, MUNCHLAX, MAGIKARP = 399, 396, 403, 387, 390, 446, 129
NINJASK, SHEDINJA, BIBAREL, SNORLAX, KRICKETOT, BURMY, SPIRITOMB = 291, 292, 400, 143, 401, 412, 442
YOUNGSTER = 2                           # Tristan, with a Lv 5 Burmy
CHERYL = 608
LABELS = {ROUTE_202: ("MAP_HEADER_ROUTE_202", 170, 830), ROUTE_203: ("MAP_HEADER_ROUTE_203", 210, 750),
          ROUTE_207: ("MAP_HEADER_ROUTE_207", 310, 710, 0),     # in front of its honey tree
          ROUTE_209: ("MAP_HEADER_ROUTE_209", 566, 715, 0)}     # in front of the Hallowed Tower


# ---- what is in the game's memory, read without any of the code under test ----

def save_data(game): return game.u32(0x021C0794)
def party_at(game): return save_data(game) + 0xAC
def boxes_at(game): return save_data(game) + 0xCF40


class Mon:
    ORDERS = [o for o in __import__("itertools").permutations(range(4))]

    def __init__(self, raw, where):
        self.where = where      # -1 is the party, or a box from 1
        self.pid, _, checksum = struct.unpack("<IHH", raw[:8])
        words, seed = [], checksum
        for (word,) in struct.iter_unpack("<H", raw[8:136]):
            seed = (seed * 0x41C64E6D + 0x6073) & 0xFFFFFFFF
            words.append(word ^ seed >> 16)
        assert sum(words) & 0xFFFF == checksum, "damaged Pokemon"
        order = self.ORDERS[(self.pid >> 13 & 31) % 24]
        a, b, c, d = (words[16 * order.index(n):][:16] for n in range(4))
        self.species, self.item = a[0], a[1]
        self.dead = b[13] == DEAD
        self.words = words
        self.hp = None
        if len(raw) > 136:
            seed, rest = self.pid, []
            for (word,) in struct.iter_unpack("<H", raw[136:]):
                seed = (seed * 0x41C64E6D + 0x6073) & 0xFFFFFFFF
                rest.append(word ^ seed >> 16)
            self.hp, self.max_hp = rest[3], rest[4]

    def __repr__(self):
        return "<%d in %d%s>" % (self.species, self.where, " dead" if self.dead else "")


def party(game):
    at = party_at(game)
    return [Mon(game.read(at + 8 + 236 * n, 236), -1) for n in range(game.u32(at + 4))]


def boxes(game):
    raw = game.read(boxes_at(game) + 4, 18 * 30 * 136)
    found = (Mon(raw[n * 136:][:136], n // 30 + 1) for n in range(18 * 30))
    return [mon for mon in found if mon.species]


def find(game, species):
    mon, = [mon for mon in party(game) + boxes(game) if mon.species == species]
    return mon


class Record:
    def __init__(self, game):
        self.raw = game.read(save_data(game) + SAVE_AT, SAVE_SIZE)
        self.magic, self.crc, self.version, self.flags, self.friend = struct.unpack("<IHBBI", self.raw[:12])
        bits = [{n for n in range(144) if self.raw[12 + 18 * k + n // 8] >> n % 8 & 1} for k in range(3)]
        self.used, self.failed, self.lost = bits


def seal(game, raw):
    """Writes a changed record, with a right checksum"""
    crc = 0xFFFF
    for byte in raw[6:]:
        crc ^= byte
        for _ in range(8):
            crc = crc >> 1 ^ (0xA001 if crc & 1 else 0)
    raw[4:6] = struct.pack("<H", crc)
    game.write(save_data(game) + SAVE_AT, bytes(raw))


def armed(game, *used):
    """As if a friend had been there: the rules start in its save"""
    raw = bytearray(SAVE_SIZE)
    raw[:4], raw[6], raw[7] = b"SLLK", 1, 1
    for area in used:
        raw[12 + area // 8] |= 1 << area % 8
    seal(game, raw)
    game.run(60)
    return game


def trainer_id(game): return game.u32(save_data(game) + 0x8C)


# ---- making something happen ----

def agent(game):
    """So that call() works. It goes when a battle starts."""
    if game.u32(game.site) != struct.unpack("<I", bl(game.site, AGENT))[0]:
        game.install_agent()


def give(game, species, level=20, met=None, item=None, box=None, trainer=None):
    """A Pokemon that was caught at met, an area or (area, terrain)"""
    save = game.call("SaveData_Ptr")
    mon = game.call("Pokemon_New", 11)
    game.call("Pokemon_InitWith", mon, species, level, 32, 0, 0, 0, 0)
    area, terrain = met if isinstance(met, tuple) else (met or 0, 2)
    if area:
        game.call("Pokemon_SetCatchData", mon, game.call("SaveData_GetTrainerInfo", save), 4, area, terrain, 11)
    if trainer:
        spare = game.call("Heap_Alloc", 11, 4)
        game.w32(spare, trainer)
        game.call("Pokemon_SetValue", mon, 7, spare)
        game.call("Heap_Free", spare)
    if item:
        spare = game.call("Heap_Alloc", 11, 4)
        game.w32(spare, enum("items")[item])
        game.call("Pokemon_SetValue", mon, 6, spare)
        game.call("Heap_Free", spare)
    if box:
        assert game.call("PCBoxes_TryStoreBoxMonInBox", game.call("SaveData_GetPCBoxes", save), box - 1,
                         game.call("Pokemon_GetBoxPokemon", mon))
        game.call("SaveData_SetFullSaveRequired")
    else:
        assert game.call("Party_AddPokemon", game.call("SaveData_GetParty", save), mon)
    game.call("Heap_Free", mon)


def shed(game, slot):
    """The Shedinja that comes along when a Nincada evolves: a copy with another species"""
    agent(game)
    mon = game.call("Pokemon_New", 11)
    game.write(mon, game.read(game.call("Party_GetPokemonBySlotIndex", party_at(game), slot), 236))
    spare = game.call("Heap_Alloc", 11, 4)
    game.w32(spare, SHEDINJA)
    game.call("Pokemon_SetValue", mon, 5, spare)
    game.call("Pokemon_SetValue", mon, 179, 0)          # its name
    game.call("Pokemon_CalcLevelAndStats", mon)
    assert game.call("Party_AddPokemon", party_at(game), mon)
    game.call("Heap_Free", spare)
    game.call("Heap_Free", mon)


def start(seed, settings=RULES, mons=((TURTWIG, 30, STARTER), (STARLY, 30, None)), balls=5, area=ROUTE_202, game=None):
    game = game or LinkedPlatinum(settings)
    game.load(new_game(seed))
    game.install_agent()
    for species, level, met in mons:
        give(game, species, level, met)
    # where one wakes up after losing. The introduction ends before it's set
    game.call("FieldOverworldState_SetBlackOutWarpId", game.call("SaveData_GetFieldOverworldState", game.call("SaveData_Ptr")), 1)
    options = game.call("SaveData_GetOptions", game.call("SaveData_Ptr"))
    game.call("Options_SetTextSpeed", options, 2)
    game.call("Options_SetBattleScene", options, 1)     # off
    if balls:
        game.give_item("ITEM_MASTER_BALL", balls)
    game.give_item("ITEM_REVIVE", 5)
    game.warp(*LABELS[area])
    game.run(40)
    return game


def go(pair, which, area):
    game = pair[which]
    agent(game)
    game.warp(*LABELS[area])
    game.run(20)


BAG, RUN, FIGHT, BACK = (40, 170), (128, 178), (128, 80), (238, 178)


def fight(game, species=BIDOOF, level=5, trainer=0):
    """Until the first choice is there"""
    agent(game)
    game.start_battle(species=species, level=level, trainer=trainer)
    game.remove_agent()
    game.run(900)
    ready_to_choose(game)


def in_the_grass(game, partner=0, safari=False):
    """An encounter like the game itself makes them, up to the first choice"""
    agent(game)
    game.warp(LABELS[ROUTE_202][0], 164, 820)
    flags = game.call("SaveData_GetVarsFlags", game.call("SaveData_Ptr"))
    if partner:
        game.call("SystemFlag_SetHasPartner", flags)
        game.call("SystemVars_SetPartnerTrainerID", flags, partner)
    if safari:
        game.call("SystemFlag_SetSafariGameActive", flags)
        state = game.call("SaveData_GetFieldOverworldState", game.call("SaveData_Ptr"))
        game.write(game.call("FieldOverworldState_GetSafariBallCount", state), b"\x1e\0")
    for _ in range(300):
        if game.call("WildEncounters_TryWildEncounter", game.field):
            game.remove_agent()
            game.run(1000)
            return ready_to_choose(game)
    raise TimeoutError("nothing in the grass")


def at_the_honey_tree(game):
    """On Route 207, up to the first choice. Needs the option to skip the wait"""
    agent(game)
    game.give_item("ITEM_HONEY", 1)
    game.warp(*LABELS[ROUTE_207])
    game.run(60)
    game.remove_agent()
    for _ in range(12):
        game.press("a", 3, 27)
        if game.u32(game.u32(game.field) + 4):
            game.run(900)
            return ready_to_choose(game)
    raise TimeoutError("nothing in the tree")


def at_the_hallowed_tower(game):
    """On Route 209, up to the first choice. Needs the option without the Underground"""
    agent(game)
    var = game.call("FieldSystem_GetVarPointer", game.field, enum("vars_flags")["VAR_HALLOWED_TOWER_STATE"])
    game.write(var, struct.pack("<H", 1))       # the keystone is in it
    game.warp(*LABELS[ROUTE_209])
    game.run(60)
    game.remove_agent()
    for _ in range(12):
        game.press("a", 3, 27)
        if game.u32(game.u32(game.field) + 4):
            game.run(900)
            return ready_to_choose(game)
    raise TimeoutError("nothing in the tower")


def ready_to_choose(game):
    for _ in range(4):
        game.press("b", 4, 40)


def back_to_walking(game, *taps):
    """Through whatever still comes, with B and by touching these places"""
    for _ in range(40):
        if game.walking():
            game.run(60)
            if game.walking():
                return
        game.press("b", 4, 25)
        for where in taps:
            game.tap(*where, 4, 25)
    raise TimeoutError("the battle didn't end")


def battle_party(game):
    """The battle's own copy of our party"""
    child = game.u32(game.u32(game.field) + 4)
    at = game.u32(game.u32(child + 0x1C) + 0x68)
    return [Mon(game.read(at + 8 + 236 * n, 236), -1) for n in range(game.u32(at + 4))]


def throw(game):
    for where in (BAG, (190, 45), (60, 45), (110, 175)):
        game.tap(*where, 6, 90)


def catch(game, species=BIDOOF):
    fight(game, species)
    throw(game)
    back_to_walking(game, (4, 4))       # the Pokedex wants a touch


def run_away(game):
    back_to_walking(game, RUN)


def flee(game):
    fight(game)
    run_away(game)


def refused(game):
    """Tries a ball in vain"""
    fight(game)
    throw(game)
    game.run(150)
    for _ in range(4):
        game.tap(*BACK, 4, 70)
    run_away(game)


def faint(game, slot=0, target=None):
    """Until that Pokemon, which is the one that fights, has fainted"""
    for _ in range(30):
        if battle_party(game)[slot].hp == 0:
            return game.run(400)
        game.tap(*FIGHT, 4, 60)
        game.tap(60, 50, 4, 60 if target else 200)
        if target:
            game.tap(*target, 4, 400)
    raise TimeoutError("it didn't faint")


def send(game, slot):
    """The next Pokemon, after one fainted"""
    for _ in range(3):              # yes, the next one
        game.tap(128, 40, 6, 80)
    for _ in range(3):              # choose it, and shift: that button is there too
        game.tap(60 + 128 * (slot % 2), 30 + 48 * (slot // 2), 6, 100)
    game.run(200)
    for _ in range(3):              # a touch too many opened the moves
        game.press("b", 4, 40)


def weaken(game, slot=0):
    """1 HP and poisoned: it faints in the first turn"""
    agent(game)
    mon = game.call("Party_GetPokemonBySlotIndex", party_at(game), slot)
    spare = game.call("Heap_Alloc", 11, 4)
    for what, value in ((163, 1), (160, 8)):
        game.w32(spare, value)
        game.call("Pokemon_SetValue", mon, what, spare)
    game.call("Heap_Free", spare)


def use_revive(game, place):
    """place: on the screen, where the one that fights comes first"""
    for where in (BAG, (60, 95), (60, 45), (110, 175)):
        game.tap(*where, 6, 90)
    game.tap(60 + 128 * (place % 2), 30 + 48 * (place // 2), 6, 400)


def swap(game, one, other):
    agent(game)
    game.call("Party_SwapSlots", party_at(game), one, other)


def to_box(game, slot, box):
    """What the PC does"""
    agent(game)
    mon = game.call("Party_GetPokemonBySlotIndex", party_at(game), slot)
    assert game.call("PCBoxes_TryStoreBoxMonInBox", boxes_at(game), box - 1, game.call("Pokemon_GetBoxPokemon", mon))
    game.call("Party_RemovePokemonBySlotIndex", party_at(game), slot)
    game.call("SaveData_SetFullSaveRequired")


def lose_first(game, **kw):
    """The first Pokemon in the party faints, and the player gets away with the second"""
    weaken(game)
    fight(game, MUNCHLAX, 60, **kw)     # hits hard, and is the slowest there is
    faint(game)
    send(game, 1)
    run_away(game)


class Rules(unittest.TestCase):
    def link(self, a=None, b=None, connect=True):
        self.pair = Pair(start(1, **(a or {})), start(2, **(b or {})))
        self.addCleanup(self.pair.close)
        self.a, self.b = self.pair.a, self.pair.b
        if connect:
            self.pair.connect()
            self.pair.run(150)
            for one, other in ((self.a, self.b), (self.b, self.a)):
                self.assertEqual(Record(one).flags, 3)
                self.assertEqual(Record(one).friend, trainer_id(other))
        return self.pair

    def said(self, game, text):
        self.assertIn(text, " | ".join(dict.fromkeys(game.shown())))

    def silent(self, game):
        self.assertEqual(game.shown(), [])


class Encounters(Rules):
    def test_both_catch_then_one_dies(self):
        self.link()
        catch(self.a, BIDOOF)
        self.assertEqual(Record(self.a).used, {ROUTE_202})
        self.assertEqual(Record(self.a).failed, set())
        self.pair.run(200)
        self.assertEqual(Record(self.b).lost, set())
        catch(self.b, SHINX)
        self.pair.run(1500)
        self.said(self.a, "your BIDOOF and your friend's SHINX are linked now (Route 202)")
        self.said(self.b, "your SHINX and your friend's BIDOOF are linked now (Route 202)")

        # put a's Bidoof first, and have it faint
        agent(self.a)
        self.a.call("Party_SwapSlots", party_at(self.a), 0, 2)
        lose_first(self.a)
        self.pair.run(600)
        for game, species in ((self.a, BIDOOF), (self.b, SHINX)):
            mon = find(game, species)
            self.assertTrue(mon.dead)
            self.assertEqual(mon.where, 15)
            self.assertEqual([m.dead for m in party(game)], [False, False])
        self.assertEqual(Record(self.a).lost, {ROUTE_202})
        self.assertEqual(Record(self.b).lost, {ROUTE_202})
        self.said(self.a, "BIDOOF died")

    def test_failed_area(self):
        self.link()
        flee(self.a)
        self.pair.run(200)
        self.assertEqual(Record(self.a).failed, {ROUTE_202})
        self.assertEqual(Record(self.b).lost, {ROUTE_202})
        self.assertEqual(Record(self.b).used, set())
        self.said(self.b, "your friend caught nothing in Route 202, so it's lost for both of you")

        # b can't throw a ball there now, and keeps it
        balls = lambda: self.b.call("Bag_GetItemQuantity", self.b.call("SaveData_GetBag", self.b.call("SaveData_Ptr")), 1, 11)
        agent(self.b)
        self.assertEqual(balls(), 5)
        refused(self.b)
        agent(self.b)
        self.assertEqual(balls(), 5)
        self.assertEqual(Record(self.b).used, set())
        self.assertEqual(len(party(self.b)), 2)

    def test_failed_after_the_friend_caught(self):
        self.link()
        catch(self.b, SHINX)
        self.pair.run(200)
        flee(self.a)
        self.pair.run(300)
        self.assertEqual((find(self.b, SHINX).dead, find(self.b, SHINX).where), (True, 15))
        self.assertEqual([mon.dead for mon in party(self.a) + party(self.b)], [False] * 4)

    def test_safari(self):
        """Safari Balls aren't in the bag. They miss when they shouldn't be thrown"""
        game = armed(start(1))
        flee(game)
        in_the_grass(game, safari=True)
        for _ in range(8):
            if game.walking():
                break
            game.tap(*FIGHT, 6, 420)        # the ball
        self.said(game, "no catching in Route 202 any more")
        run_away(game)
        self.assertEqual(len(party(game)), 2)
        self.assertEqual(Record(game).failed, {ROUTE_202})
        game.close()


class HoneyTrees(Rules):
    ON = dict(RULES, **{"Vanilla.Items": 1, "Vanilla.InstantHoneyTrees": 1})

    def test_both_catch(self):
        self.link({"settings": self.ON}, {"settings": self.ON})
        for game in (self.a, self.b):
            at_the_honey_tree(game)
            throw(game)
            back_to_walking(game, (4, 4))
            self.assertEqual((Record(game).used, Record(game).failed), ({ROUTE_207}, set()))
            self.assertEqual(len(party(game)), 3)
        self.pair.run(1500)
        for game in (self.a, self.b):
            self.said(game, "are linked now (Route 207)")

    def test_one_flees(self):
        self.link({"settings": self.ON}, {"settings": self.ON})
        at_the_honey_tree(self.a)
        run_away(self.a)
        self.pair.run(300)
        self.assertEqual(Record(self.a).failed, {ROUTE_207})
        self.assertEqual(Record(self.b).lost, {ROUTE_207})


class HallowedTower(Rules):
    ON = dict(RULES, **{"Vanilla.Items": 1, "Vanilla.SpiritombAlone": 1})

    def test_both_catch(self):
        """It's the encounter of Route 209"""
        self.link({"settings": self.ON}, {"settings": self.ON})
        for game in (self.a, self.b):
            at_the_hallowed_tower(game)
            throw(game)
            back_to_walking(game, (4, 4))
            self.assertEqual((Record(game).used, Record(game).failed), ({ROUTE_209}, set()))
            self.assertIsNotNone(find(game, SPIRITOMB))
        self.pair.run(1500)
        for game in (self.a, self.b):
            self.said(game, "are linked now (Route 209)")

    def test_route_209_already_used(self):
        """So no ball for Spiritomb, and the friend's Pokemon from there is safe"""
        self.link({"settings": self.ON}, {"settings": self.ON})
        for game in (self.a, self.b):
            agent(game)
            game.warp(*LABELS[ROUTE_209])
            catch(game)
        self.pair.run(1500)
        self.said(self.a, "are linked now (Route 209)")
        at_the_hallowed_tower(self.a)
        throw(self.a)
        self.a.run(150)
        for _ in range(4):
            self.a.tap(*BACK, 4, 70)
        run_away(self.a)
        self.pair.run(600)
        self.said(self.a, "no catching in Route 209 any more")
        self.assertEqual([m.dead for m in party(self.a) + party(self.b)], [False] * 6)


class Dupes(Rules):
    """A wild Pokemon that the player already has, or one of its family, isn't the encounter"""
    HAVE = "you already have one of its family, so Route 202 is still open"

    def open(self, *games):
        for game in games:
            record = Record(game)
            self.assertEqual((record.used, record.failed, record.lost), (set(), set(), set()))

    def beat(self, game, species, level=5):
        fight(game, species, level)
        for _ in range(4):
            game.tap(*FIGHT, 4, 60)
            game.tap(190, 50, 4, 200)           # Turtwig's Bite
            game.press("b", 4, 60)
        back_to_walking(game)

    def test_the_area_stays_open(self):
        have = {"mons": ((TURTWIG, 30, STARTER), (STARLY, 5, None), (BIDOOF, 5, None))}
        self.link(have, {})
        a, b = self.a, self.b
        flee(a)
        self.pair.run(200)
        self.said(a, self.HAVE)
        self.open(a, b)
        self.beat(a, BIBAREL)                   # it evolves to this
        self.beat(a, STARLY)
        self.pair.run(200)
        self.open(a, b)
        fight(a, SHINX)                         # a new one, and no catch
        run_away(a)
        self.pair.run(200)
        self.assertEqual((Record(a).failed, Record(b).lost), ({ROUTE_202}, {ROUTE_202}))
        # used up now, whoever comes
        refused(a)
        self.assertEqual(len(party(a)), 3)

    def test_the_friends_dont_count(self):
        """a has one, b doesn't: for b it's the encounter"""
        self.link({"mons": ((STARLY, 40, None), (BIDOOF, 5, None))}, {})
        flee(self.b)
        self.pair.run(200)
        self.assertEqual((Record(self.b).failed, Record(self.a).lost), ({ROUTE_202}, {ROUTE_202}))

    def test_one_that_the_friend_traded_over(self):
        self.link()
        a = self.a
        agent(a)
        give(a, BIBAREL, trainer=trainer_id(self.b))
        flee(a)
        self.assertEqual(Record(a).failed, {ROUTE_202})

    def test_an_egg(self):
        self.link({"mons": ((STARLY, 40, None), (BIDOOF, 5, None))})
        a = self.a
        agent(a)
        spare = a.call("Heap_Alloc", 11, 4)
        a.w32(spare, 1)
        a.call("Pokemon_SetValue", a.call("Party_GetPokemonBySlotIndex", party_at(a), 1), 76, spare)
        a.call("Heap_Free", spare)
        flee(a)
        self.assertEqual(Record(a).failed, {ROUTE_202})

    def test_a_dead_one_in_the_pc(self):
        """And its baby form, which the game puts before it"""
        self.link({"mons": ((SNORLAX, 30, None), (STARLY, 40, None))})
        a = self.a
        lose_first(a)                           # the encounter: a Munchlax
        self.pair.run(300)
        self.assertEqual((find(a, SNORLAX).dead, find(a, SNORLAX).where), (True, 15))
        self.open(a, self.b)
        self.said(a, self.HAVE)

    def test_caught_all_the_same(self):
        self.link({"mons": ((STARLY, 40, None), (BIDOOF, 5, None))}, {})
        a, b = self.a, self.b
        catch(a, BIDOOF)
        self.assertEqual((Record(a).used, Record(a).failed), ({ROUTE_202}, set()))
        catch(b, SHINX)
        self.pair.run(600)
        self.said(a, "your BIDOOF and your friend's SHINX are linked now (Route 202)")
        refused(a)

    def test_two_at_once(self):
        """Next to a partner. All that live there are dupes"""
        have = (STARLY, BIDOOF, SHINX, KRICKETOT, BURMY)
        self.link({"mons": tuple((species, 40, None) for species in have)})
        a = self.a
        in_the_grass(a, partner=CHERYL)
        run_away(a)
        self.said(a, self.HAVE)
        self.open(a, self.b)

    def test_switched_off(self):
        self.link({"mons": ((STARLY, 40, None), (BIDOOF, 5, None)), "settings": dict(RULES, **{"Vanilla.RulesDupes": 0})})
        flee(self.a)
        self.pair.run(200)
        self.assertEqual((Record(self.a).failed, Record(self.b).lost), ({ROUTE_202}, {ROUTE_202}))
        self.assertNotIn(self.HAVE, " ".join(self.a.shown()))


LINKED = {"mons": ((SHINX, 30, ROUTE_202), (STARLY, 30, None))}


class Deaths(Rules):
    def dead_in(self, game, species, box):
        mon = find(game, species)
        self.assertEqual((mon.dead, mon.where), (True, box), species)

    def alive(self, game, species, box=-1):
        mon = find(game, species)
        self.assertEqual((mon.dead, mon.where), (False, box), species)

    def test_revived_in_the_battle(self):
        self.link({"mons": ((SHINX, 30, ROUTE_202), (483, 100, None))}, LINKED)
        a = self.a
        weaken(a)
        fight(a, MUNCHLAX, 60)
        faint(a)
        send(a, 1)
        use_revive(a, 1)
        self.assertGreater(battle_party(a)[0].hp, 0)
        run_away(a)
        self.pair.run(400)
        for game in (self.a, self.b):
            self.dead_in(game, SHINX, 15)
            self.assertEqual([mon.dead for mon in party(game)], [False])

    def test_against_a_trainer(self):
        self.link({"mons": ((MAGIKARP, 10, ROUTE_202), (483, 100, None))}, LINKED)
        a = self.a
        weaken(a)
        fight(a, trainer=YOUNGSTER)
        self.assertEqual(Record(a).used, {ROUTE_202})      # from the Magikarp, not from this
        faint(a)
        send(a, 1)
        for n in range(20):
            if a.walking():
                break
            a.tap(*FIGHT, 4, 60)
            a.tap((60, 190)[n % 2], (50, 100)[n // 2 % 2], 4, 250)
            a.press("b", 4, 60)
        back_to_walking(a)
        self.pair.run(400)
        self.dead_in(a, MAGIKARP, 15)
        self.dead_in(self.b, SHINX, 15)
        self.assertEqual((Record(a).used, Record(a).failed), ({ROUTE_202}, set()))

    def test_with_a_partner(self):
        """Cheryl's Pokemon aren't ours, and all is healed after the battle"""
        self.link({"mons": ((MAGIKARP, 10, ROUTE_202), (483, 100, None))}, LINKED)
        a = self.a
        weaken(a)
        in_the_grass(a, partner=CHERYL)
        faint(a, target=(58, 115))
        send(a, 1)
        run_away(a)
        self.pair.run(400)
        self.dead_in(a, MAGIKARP, 15)
        self.dead_in(self.b, SHINX, 15)
        self.assertEqual([(mon.dead, mon.hp == mon.max_hp) for mon in party(a)], [(False, True)])

    def test_the_whole_party(self):
        self.link({"mons": ((SHINX, 30, ROUTE_202),)}, LINKED)
        a = self.a
        weaken(a)
        fight(a, MUNCHLAX, 60)
        faint(a)
        back_to_walking(a, (128, 100))
        self.pair.run(400)
        # The game goes on: with a dead one that it healed, until there's another
        mon, = party(a)
        self.assertEqual((mon.dead, mon.hp), (True, mon.max_hp))
        self.assertEqual(boxes(a), [])
        self.said(a, "every Pokemon in your party and your PC is dead")
        self.dead_in(self.b, SHINX, 15)
        agent(a)
        give(a, STARLY)
        self.pair.run(60)
        self.dead_in(a, SHINX, 15)
        self.alive(a, STARLY)

    def test_the_last_one_dies_with_its_partner(self):
        self.link(LINKED, {"mons": ((SHINX, 30, ROUTE_202),)})
        lose_first(self.a)
        self.pair.run(400)
        mon, = party(self.b)
        self.assertEqual((mon.dead, mon.hp), (True, mon.max_hp))
        give(self.b, STARLY)
        self.pair.run(60)
        self.dead_in(self.b, SHINX, 15)

    def test_partner_in_the_pc_and_the_starters(self):
        both = {"mons": ((TURTWIG, 30, STARTER), (STARLY, 30, None), (SHINX, 30, ROUTE_202))}
        self.link(both, both)
        a, b = self.a, self.b
        to_box(b, 0, 3)
        self.pair.run(60)
        self.alive(b, TURTWIG, 3)
        lose_first(a)
        self.pair.run(400)
        self.dead_in(a, TURTWIG, 15)
        self.dead_in(b, TURTWIG, 15)
        for game in (a, b):
            self.alive(game, STARLY)
            self.alive(game, SHINX)
        self.said(b, "your friend's TURTWIG died, and your TURTWIG with it")
        self.assertEqual(b.u8(save_data(b) + 0xC), 1)       # or the game wouldn't save the boxes

    def test_two_from_one_area(self):
        """Caught before the rules were on. Nobody can say which is linked, so none is"""
        two = {"mons": ((SHINX, 30, ROUTE_202), (BIDOOF, 30, ROUTE_202), (STARLY, 30, None))}
        self.link(two, LINKED)
        a, b = self.a, self.b
        self.pair.run(300)
        self.said(a, "you have more than one Pokemon from Route 202, so those aren't linked")
        lose_first(a)
        self.pair.run(600)
        self.dead_in(a, SHINX, 15)
        self.alive(a, BIDOOF)
        self.alive(b, SHINX)
        self.assertEqual(Record(b).lost, set())
        lose_first(b)
        self.pair.run(600)
        self.dead_in(b, SHINX, 15)
        self.alive(a, BIDOOF)
        lines = [line for line in a.shown() if "more than one" in line]
        self.assertEqual(len(lines), 2)         # each is shown twice, to be read

    def test_shedinja_faints(self):
        """It has 1 HP, and all that its Ninjask has. That one is linked, but not with it"""
        self.link({"mons": ((NINJASK, 30, ROUTE_202), (STARLY, 30, None))}, LINKED)
        a, b = self.a, self.b
        shed(a, 0)
        swap(a, 0, 2)
        self.pair.run(300)
        self.assertEqual(find(a, NINJASK).pid, find(a, SHEDINJA).pid)
        lose_first(a)
        self.pair.run(600)
        self.dead_in(a, SHEDINJA, 15)
        self.alive(a, NINJASK)
        self.alive(b, SHINX)
        self.said(a, "SHEDINJA died")
        self.said(a, "SHEDINJA is in PC box 15 now")
        self.assertFalse([line for line in a.shown() if "more than one" in line])

    def test_shedinja_stays(self):
        """The partner of its Ninjask dies"""
        self.link({"mons": ((NINJASK, 30, ROUTE_202), (STARLY, 30, None))}, LINKED)
        a, b = self.a, self.b
        shed(a, 0)
        shed(a, 0)
        to_box(a, 3, 2)
        lose_first(b)
        self.pair.run(600)
        self.dead_in(a, NINJASK, 15)
        self.assertEqual([(mon.dead, mon.where) for mon in party(a) + boxes(a) if mon.species == SHEDINJA],
                         [(False, -1), (False, 2)])

    def test_both_of_a_pair_in_one_save(self):
        """After a trade. Whichever dies, the other one goes too"""
        for first in (SHINX, BIDOOF):
            with self.subTest(first):
                self.link({"mons": ((STARLY, 30, None),)}, {"mons": ((STARLY, 30, None),)})
                a = self.a
                agent(a)
                give(a, SHINX, 30, ROUTE_202)
                give(a, BIDOOF, 30, ROUTE_202, trainer=trainer_id(self.b))
                self.pair.run(100)
                self.assertFalse([line for line in a.shown() if "more than one" in line])
                swap(a, 0, 1 if first == SHINX else 2)
                swap(a, 1, 2) if party(a)[1].species != STARLY else None
                lose_first(a)
                self.pair.run(300)
                self.dead_in(a, SHINX, 15)
                self.dead_in(a, BIDOOF, 15)
                self.alive(a, STARLY)
                self.pair.close()

    def test_mail(self):
        self.link(LINKED, {"mons": ((STARLY, 30, None),)})
        b = self.b
        give(b, SHINX, 30, ROUTE_202, item="ITEM_GRASS_MAIL")
        mail = b.call("Mail_New", 11)
        b.call("Mail_SetTrainerAndIconData", mail, 0, 1, b.call("SaveData_Ptr"))
        written = b.read(mail, 56)
        b.call("Pokemon_SetValue", b.call("Party_GetPokemonBySlotIndex", party_at(b), 1), 170, mail)
        b.call("Heap_Free", mail)
        mailbox = b.call("SaveData_GetMailbox", b.call("SaveData_Ptr"))
        self.assertEqual(b.call("Mailbox_CountMail", mailbox, 0), 0)
        lose_first(self.a)
        self.pair.run(400)
        self.dead_in(b, SHINX, 15)
        self.assertEqual(find(b, SHINX).item, 0)
        self.assertEqual(b.call("Mailbox_CountMail", mailbox, 0), 1)
        self.assertEqual(b.read(mailbox, 56), written)

    def fill(self, game, first, last):
        """Boxes, with copies of one Pokemon"""
        give(game, 10, box=first)
        at = boxes_at(game) + 4
        raw = game.read(at + (first - 1) * 30 * 136, 136)
        game.write(at + (first - 1) * 30 * 136, raw * (30 * (last - first + 1)))

    def test_full_graveyard(self):
        self.link(LINKED, LINKED)
        a, b = self.a, self.b
        self.fill(a, 15, 18)
        self.fill(b, 1, 18)
        lose_first(a)
        self.pair.run(400)
        self.dead_in(a, SHINX, 14)
        self.dead_in(b, SHINX, -1)      # no room at all
        self.assertEqual(party(b)[0].hp, 0)
        self.assertEqual(len(boxes(b)), 18 * 30)
        # one place gets free
        b.call("PCBoxes_InitBoxMonAt", boxes_at(b), 16, 4)
        self.pair.run(600)
        self.dead_in(b, SHINX, 17)
        self.assertEqual(len(boxes(b)), 18 * 30)


class Records(Rules):
    def reload(self, which, save=None):
        self.pair.restart(which, save)
        self.pair[which].continue_game()
        self.pair.run(40)

    def chip(self, game):
        agent(game)
        game.save()
        return game.save_chip()

    def test_failed_areas_survive(self):
        self.link({"mons": ((STARLY, 30, None),)}, {"mons": ((STARLY, 30, None),)})
        a, b = self.a, self.b
        before = self.chip(a)
        flee(a)
        self.pair.run(200)
        chips = self.chip(a), self.chip(b)

        # both off and on again, and not connected
        self.pair.disconnect()
        self.reload("a", chips[0])
        self.reload("b", chips[1])
        self.assertEqual(Record(a).failed, {ROUTE_202})
        self.assertEqual(Record(b).lost, {ROUTE_202})
        refused(b)
        self.assertEqual(Record(b).used, set())

        # a goes back to a save from before that
        self.reload("a", before)
        self.assertEqual(Record(a).used, set())
        self.pair.connect()
        self.pair.run(200)
        self.assertEqual((Record(a).used, Record(a).failed), ({ROUTE_202}, {ROUTE_202}))
        self.assertEqual(Record(b).lost, {ROUTE_202})
        self.assertEqual([mon.dead for mon in party(a) + party(b)], [False] * 2)

    def test_older_save_with_a_living_one(self):
        """b's record says that a's died. In a's older save it's alive"""
        self.link(LINKED, {"mons": ((STARLY, 30, None),)})
        a, b = self.a, self.b
        before = self.chip(a)
        lose_first(a)
        self.pair.run(200)
        self.assertEqual(Record(b).lost, {ROUTE_202})
        self.reload("a", before)
        self.pair.run(200)
        self.assertFalse(find(a, SHINX).dead)
        self.assertEqual(Record(a).failed, set())
        self.assertEqual(Record(b).lost, set())     # so b may catch one there again

    def test_death_while_not_connected(self):
        self.link(LINKED, LINKED)
        a, b = self.a, self.b
        old = self.chip(b)
        self.pair.disconnect()
        lose_first(a)
        chip = self.chip(a)
        self.pair.run(200)
        self.assertFalse(find(b, SHINX).dead)
        self.reload("a", chip)
        self.pair.connect()
        self.pair.run(200)
        self.assertTrue(find(b, SHINX).dead)
        # b's power goes before b saved: it happens again
        self.reload("b", old)
        self.pair.run(200)
        self.assertTrue(find(b, SHINX).dead)
        self.assertEqual(len(boxes(b)), 1)

    def test_lines_that_drop(self):
        """The connection goes at every moment around a death"""
        self.link(LINKED, LINKED)
        a, b = self.a, self.b
        self.pair.disconnect()
        lose_first(a)
        states = a.store(), b.store()
        half_way = 0
        for frames in range(0, 72, 9):
            for game, state in zip((a, b), states):
                game.load(state)
            self.pair.connect()
            self.pair.run(frames)
            self.pair.disconnect()
            self.pair.run(30)
            mon = find(b, SHINX)
            self.assertEqual(mon.where, 15 if mon.dead else -1)
            self.assertEqual(len(party(b)) + len(boxes(b)), 2)
            half_way += not mon.dead
            self.pair.connect()
            self.pair.run(150)
            self.assertEqual((find(b, SHINX).dead, find(b, SHINX).where), (True, 15))
            self.pair.disconnect()
        self.assertIn(half_way, range(2, 8))        # some were before it, some after

    def test_back_before_anybody_noticed(self):
        """b is away for a second, while a's Pokemon dies"""
        self.link(LINKED, LINKED)
        a, b = self.a, self.b
        weaken(a)
        fight(a, MUNCHLAX, 60)
        faint(a)
        send(a, 1)
        self.pair.disconnect("b")
        run_away(a)
        self.pair.run(30)
        self.assertFalse(find(b, SHINX).dead)
        self.pair._sessions -= 1        # the same room again, not another one
        self.pair.connect()
        self.pair.run(400)
        self.assertTrue(find(b, SHINX).dead)

    def test_a_lost_message(self):
        self.link(LINKED, LINKED)
        a, b = self.a, self.b
        self.pair.lose = lambda sender, message: sender is a
        lose_first(a)
        self.pair.run(60)
        self.assertFalse(find(b, SHINX).dead)
        self.pair.lose = None
        self.pair.run(500)
        self.assertTrue(find(b, SHINX).dead)

    def test_released(self):
        """a's dies and is released before b hears of it"""
        self.link(LINKED, LINKED)
        a, b = self.a, self.b
        self.pair.disconnect()
        lose_first(a)
        self.pair.run(100)
        self.assertEqual(find(a, SHINX).where, 15)
        agent(a)
        a.call("PCBoxes_InitBoxMonAt", boxes_at(a), 14, 0)
        a.call("SaveData_SetFullSaveRequired")
        self.reload("a", self.chip(a))
        self.assertEqual(boxes(a), [])
        self.pair.connect()
        self.pair.run(300)
        self.assertTrue(find(b, SHINX).dead)

    def test_a_new_run_against_an_old_one(self):
        """b still has the save of the last run, with everybody dead"""
        self.link(LINKED, LINKED)
        lose_first(self.a)
        self.pair.run(300)
        chip = self.chip(self.b)
        self.pair.close()
        self.link(LINKED, {}, connect=False)
        a, b = self.a, self.b
        a.w32(save_data(a) + 0x8C, 0x12345678)      # a new game has a new trainer ID
        for game in (a, b):
            agent(game)
        self.reload("b", chip)
        self.assertEqual(Record(b).lost, {ROUTE_202})
        self.pair.connect()
        self.pair.run(300)
        self.assertEqual([mon.dead for mon in party(a)], [False, False])
        self.assertEqual((Record(a).flags & 2, Record(a).lost), (0, set()))
        self.said(a, "your friend's save is linked with another player's")
        self.said(b, "this save is linked with another friend's save")

    def test_caught_before_the_rules_were_on(self):
        self.link({"mons": ((SHINX, 30, ROUTE_202), (STARLY, 30, None))})
        self.assertEqual(Record(self.a).used, {ROUTE_202})
        flee(self.a)
        self.assertEqual(Record(self.a).failed, set())

    def test_power_cut_while_saving(self):
        """At every part of a save in which b's Shinx is dead for the first time"""
        self.link({"mons": ((STARLY, 30, None), (SHINX, 30, ROUTE_202))}, LINKED)
        a, b = self.a, self.b
        self.chip(b)
        swap(a, 0, 1)
        lose_first(a)
        self.pair.run(300)
        self.pair.disconnect()
        self.assertTrue(find(b, SHINX).dead)
        agent(b)
        b.write(BOX + 4, struct.pack("<I", b.field))
        b.w32(BOX, b.sym("FieldSystem_Save") | 1)
        chips = [b.save_chip()]
        while b.u32(BOX):
            b.run(20)
            if b.save_chip() != chips[-1]:
                chips.append(b.save_chip())
        self.assertGreater(len(chips), 8)
        dead = []
        for n in {0, *range(1, len(chips) - 4, len(chips) // 4), *range(len(chips) - 4, len(chips))}:
            b.restart(chips[n])
            b.continue_game()
            b.run(40)
            mon, record = find(b, SHINX), Record(b)
            self.assertEqual(mon.where, 15 if mon.dead else -1)
            self.assertEqual(len(party(b)) + len(boxes(b)), 2)
            self.assertEqual(record.magic, 0x4B4C4C53)
            self.assertNotIn("damaged", b.log())
            self.assertEqual(record.lost, {ROUTE_202} if mon.dead else set())
            dead.append((n, mon.dead))
        dead = [is_dead for n, is_dead in sorted(dead)]
        self.assertEqual((dead[0], dead[-1]), (False, True))
        self.assertEqual(dead, sorted(dead))        # the old save until the new one is complete

    def test_strangers(self):
        self.link(LINKED, LINKED)
        a, b = self.a, self.b
        chip = self.chip(a)
        friend = Record(a).friend
        self.pair.disconnect()
        # b plays another save, where the Pokemon from Route 202 is dead
        lose_first(b)
        agent(b)
        b.w32(save_data(b) + 0x8C, 0x12345678)
        b.write(save_data(b) + SAVE_AT, bytes(SAVE_SIZE))
        self.reload("b", self.chip(b))
        self.pair.connect()
        self.pair.run(300)
        self.assertFalse(find(a, SHINX).dead)
        self.assertEqual(Record(a).friend, friend)
        self.said(a, "linked with another friend's save")
        self.assertEqual(Record(a).lost, set())

    def test_copy_of_the_same_save(self):
        self.link(LINKED, LINKED, connect=False)
        self.b.restart(self.chip(self.a))
        self.b.continue_game()
        self.pair.connect()
        self.pair.run(200)
        for game in (self.a, self.b):
            self.assertEqual(Record(game).flags & 2, 0)
            self.said(game, "a copy of your own save")

    def test_new_friend(self):
        self.link(LINKED, LINKED, connect=False)
        a, b = self.a, self.b
        armed(a, ROUTE_202)
        record = bytearray(Record(a).raw)
        record[7] |= 2
        record[8:12] = b"\1\2\3\4"         # somebody else
        record[12 + 36 + 5] |= 1
        seal(a, record)
        chip = self.chip(a)
        a.restart(chip, dict(RULES, **{"Vanilla.RulesNewFriend": 1}))
        a.continue_game()
        self.pair.connect()
        self.pair.run(300)
        self.assertEqual(Record(a).friend, trainer_id(b))
        self.assertEqual(Record(b).friend, trainer_id(a))
        self.assertEqual(Record(a).lost, set())
        self.assertEqual(Record(a).flags, 7)
        # That was it: the setting doesn't let in the next one
        record = bytearray(Record(a).raw)
        record[8:12] = b"\1\2\3\4"
        seal(a, record)
        self.pair.run(300)
        self.assertEqual(Record(a).raw, bytes(record))
        self.said(a, "linked with another friend's save")
        # until it was off once
        a.restart(self.chip(a), RULES)
        a.continue_game()
        a.run(60)
        self.assertEqual(Record(a).flags, 3)

    def test_a_new_friend_who_has_another(self):
        """The setting isn't used up by somebody who can't be linked. If both have it on, they can"""
        self.link(LINKED, LINKED, connect=False)
        a, b = self.a, self.b
        for game in (a, b):
            armed(game, ROUTE_202)
            record = bytearray(Record(game).raw)
            record[7] |= 2
            record[8:12] = b"\1\2\3\4"
            seal(game, record)
        free = dict(RULES, **{"Vanilla.RulesNewFriend": 1})
        chips = self.chip(a), self.chip(b)
        records = Record(a).raw, Record(b).raw
        a.restart(chips[0], free)
        self.reload("b", chips[1])
        a.continue_game()
        self.pair.connect()
        self.pair.run(400)
        self.assertEqual((Record(a).raw, Record(b).raw), records)
        self.said(a, "your friend's save is linked with another player's")
        self.said(b, "this save is linked with another friend's save")
        b.restart(chips[1], free)
        b.continue_game()
        self.pair.run(400)
        for one, other in ((a, b), (b, a)):
            self.assertEqual((Record(one).friend, Record(one).flags), (trainer_id(other), 7))

    def test_a_friend_without_balls(self):
        """The rules start in both saves, but nobody's is linked before both had one"""
        self.link(LINKED, dict(LINKED, balls=0), connect=False)
        a, b = self.a, self.b
        self.pair.connect()
        self.pair.run(400)
        self.assertEqual((Record(a).flags, Record(b).raw), (1, bytes(SAVE_SIZE)))
        self.pair.run(500)
        for game in (a, b):
            self.said(game, "the rules start when you and your friend both have Poke Balls")
        agent(b)
        b.give_item("ITEM_POKE_BALL", 1)
        self.pair.run(300)
        self.assertEqual((Record(a).flags, Record(b).flags), (3, 3))


class SplitPairs(Rules):
    def split(self, **settings):
        kw = dict(LINKED, settings=dict(RULES, **{"Vanilla." + k: v for k, v in settings.items()}))
        self.link(kw, kw)
        self.pair.run(400)
        self.before = [len(game.shown()) for game in (self.a, self.b)]
        to_box(self.a, 0, 1)

    def news(self):
        lines = [game.shown()[n:] for game, n in zip((self.a, self.b), self.before)]
        self.before = [len(game.shown()) for game in (self.a, self.b)]
        return lines

    def test_warning(self):
        self.split()
        self.pair.run(500)
        self.assertEqual(self.news(), [[], []])
        self.pair.run(300)
        self.said(self.a, "SHINX is in your PC, but its partner SHINX is in your friend's party")
        self.said(self.b, "SHINX is in your party, but its partner SHINX is in your friend's PC")
        self.assertEqual([len(set(lines)) for lines in self.news()], [1, 1])
        self.pair.run(1000)
        self.assertEqual(self.news(), [[], []])
        # and nothing was moved or hurt
        self.assertEqual((find(self.a, SHINX).where, find(self.b, SHINX).where), (1, -1))
        self.assertFalse(find(self.a, SHINX).dead or find(self.b, SHINX).dead)

    def test_put_right_in_time(self):
        self.split()
        self.pair.run(300)
        to_box(self.b, 0, 1)
        self.pair.run(1200)
        self.assertEqual(self.news(), [[], []])

    def test_off(self):
        self.split(RulesWarnSplit=0)
        self.pair.run(1200)
        self.assertEqual(self.news(), [[], []])


class TheSave(Rules):
    """What the rules leave in the game's save, and that the game doesn't mind"""

    def body(self, game):
        return game.read(save_data(game) + 0x14, 0x20000)

    def differences(self, one, other):
        """Without our record: that is at SAVE_AT - 0x14 here"""
        at = SAVE_AT - 0x14
        self.assertEqual(len(one), len(other))
        return [n for n in range(len(one)) if one[n] != other[n] and not at <= n < at + SAVE_SIZE]

    def same_play(self, *games):
        """The same buttons: a battle that's won, a walk, and another that one flees from"""
        for game in games:
            fight(game)
            for _ in range(3):
                game.tap(*FIGHT, 4, 60)
                game.tap(190, 50, 4, 200)       # Bite
                game.press("b", 4, 60)
            game.run(60, "left")
            back_to_walking(game)
            agent(game)
            flee(game)

    def test_nothing_else_changes(self):
        """The same play with and without the rules: also the same luck"""
        games = [start(1, {}), start(1, RULES)]
        games[0].run(60)
        armed(games[1])
        self.same_play(*games)
        self.assertEqual(Record(games[1]).used, {ROUTE_202})
        self.assertEqual(Record(games[0]).raw, bytes(SAVE_SIZE))
        self.assertEqual(self.differences(*(self.body(game) for game in games)), [])
        self.assertEqual(*(game.rng() for game in games))
        self.assertEqual(*(game.location() for game in games))
        for game in games:
            game.close()

    def test_played_alone(self):
        """The rules are on, but no friend was ever there: every byte is as without them"""
        mons = ((SHINX, 30, ROUTE_202), (STARLY, 30, None), (BIDOOF, 30, ROUTE_202))
        games = [start(1, {}, mons), start(1, RULES, mons)]
        for game in games:
            self.assertFalse(game.blocks_savestates)
            lose_first(game)
            catch(game, 401)            # Route 202 has given two already
            flee(game)
            agent(game)
            game.run(100)
        for _ in range(4):
            # The game itself goes through the party in every second frame. Not in the middle of that
            if self.body(games[0]) == self.body(games[1]):
                break
            for game in games:
                game.run(1)
        self.assertEqual(*(self.body(game) for game in games))
        self.assertEqual(*(game.rng() for game in games))
        game = games[1]
        self.assertEqual(Record(game).raw, bytes(SAVE_SIZE))
        self.assertEqual([mon.dead for mon in party(game) + boxes(game)], [False] * 4)
        self.assertFalse(game.blocks_savestates)
        self.silent(game)
        games[0].close()

        # and the first friend loses nothing by what happened before
        self.pair = Pair(game, start(2, **LINKED))
        self.addCleanup(self.pair.close)
        self.pair.connect()
        self.pair.run(500)
        self.assertEqual((Record(game).flags, Record(self.pair.b).flags), (3, 3))
        self.assertEqual([mon.dead for mon in party(game) + party(self.pair.b)], [False] * 6)

    def test_savestates(self):
        """Only once the rules have started, and then from the moment that the game is switched on"""
        self.link(LINKED, LINKED, connect=False)
        a = self.a
        self.assertFalse(a.blocks_savestates)
        agent(a)
        a.save()
        plain = a.save_chip()
        self.pair.connect()
        self.pair.run(200)
        self.assertTrue(a.blocks_savestates)
        self.pair.disconnect()
        a.run(100)
        self.assertTrue(a.blocks_savestates)
        agent(a)
        a.save()
        a.restart()
        for _ in range(100):
            self.assertTrue(a.blocks_savestates)
            a.run(10)
        a.continue_game()
        a.run(60)
        self.assertTrue(a.blocks_savestates)
        a.restart(plain)
        self.assertTrue(a.blocks_savestates)        # not known yet
        a.run(600)
        self.assertFalse(a.blocks_savestates)       # at the title

    def test_switched_off(self):
        """Next to the other features, nothing of ours runs"""
        game = start(1, {"Vanilla.Multiplayer": 1, "Vanilla.Rules": 0})
        self.assertNotIn("feature 2", game.changes())
        lose_first(game)
        game.run(200)
        self.assertEqual(Record(game).raw, bytes(SAVE_SIZE))
        self.assertEqual([mon.dead for mon in party(game)], [False, False])
        self.assertEqual(game.read(0x023B9000, 0x8000), bytes(0x8000))
        self.assertEqual(game.shown(), [])
        game.close()

    def test_the_emulator_writes_only_orders(self):
        """Next to the other features, too"""
        both = dict(LINKED, settings=dict(RULES, **{"Vanilla.Multiplayer": 1}))
        self.link(both, both)
        for game in (self.a, self.b):
            game.record_writes()
        lose_first(self.a)
        self.pair.run(300)
        self.assertTrue(find(self.b, SHINX).dead)
        for game in (self.a, self.b):
            self.assertEqual(game.refused_writes, 0)
            for write in game.writes():
                self.assertIn(write.feature, (1, 2))
                self.assertEqual(write.name, "")            # inside its own block

    def test_the_plain_game_loads_and_keeps_it(self):
        self.link(LINKED, LINKED)
        lose_first(self.a)
        self.pair.run(200)
        agent(self.a)
        self.a.save()
        body, record = self.body(self.a), Record(self.a).raw
        plain = Platinum(self.a.save_chip())
        plain.continue_game()
        # 0: neither copy in the save is damaged
        self.assertEqual(plain.u32(save_data(plain) + 0x10), 0)
        self.assertEqual(Record(plain).raw, record)
        self.assertEqual((find(plain, SHINX).dead, find(plain, SHINX).where), (True, 15))
        self.assertEqual(plain.read(boxes_at(plain), 0x121CC), self.a.read(boxes_at(self.a), 0x121CC))
        plain.install_agent()
        plain.save()
        self.assertEqual(Record(plain).raw, record)
        # and back
        self.a.restart(plain.save_chip())
        self.a.continue_game()
        self.a.run(60)
        self.assertEqual(Record(self.a).raw, record)
        self.assertNotIn("damaged", self.a.log())
        plain.close()

    def test_the_game_never_looks_at_those_bytes(self):
        """The plain game plays the same whatever is in them"""
        games = [start(1, game=Platinum()), start(1, game=Platinum())]
        filling = bytes((n * 73 + 41) & 0xFF for n in range(SAVE_SIZE))
        games[1].write(save_data(games[1]) + SAVE_AT, filling)
        self.same_play(*games)
        for game in games:
            agent(game)
            game.save()
        # the two are the checksum of the part that they're in
        self.assertEqual(self.differences(*(self.body(game) for game in games)), [0xCF2A, 0xCF2B])
        self.assertEqual(*(game.rng() for game in games))
        self.assertEqual(Record(games[1]).raw, filling)
        # and they come back from the chip, in a save that isn't damaged
        again = Platinum(games[1].save_chip())
        again.continue_game()
        self.assertEqual(again.u32(save_data(again) + 0x10), 0)
        self.assertEqual(Record(again).raw, filling)

        # A new game starts without them
        again.install_agent()
        again.call("SaveData_Clear", save_data(again))
        self.assertEqual(Record(again).raw, bytes(SAVE_SIZE))
        for game in games + [again]:
            game.close()

    def test_a_damaged_record(self):
        """Hands off, whatever it is"""
        for change in (0, 4, 6, 20, 87):
            game = start(1, mons=((SHINX, 30, ROUTE_202), (STARLY, 30, None)))
            armed(game, ROUTE_202)
            raw = bytearray(Record(game).raw)
            raw[change] ^= 0x10
            game.write(save_data(game) + SAVE_AT, bytes(raw))
            agent(game)
            game.save()
            game.restart()
            game.continue_game()
            game.run(150)
            if change == 0:
                lose_first(game)
                self.assertFalse(find(game, SHINX).dead)
            game.run(200)
            self.assertEqual(Record(game).raw, bytes(raw))
            self.said(game, "the record in this save is damaged")
            game.close()


if __name__ == "__main__":
    unittest.main()
