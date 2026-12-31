#!/usr/bin/env python3
"""Tests for the "menu" feature in the real game: the quick menu on Select. They
press the buttons a player would, and read what is on the screen from the menu's
own memory. See README.md.

    cd tests/vanilla && python3 -m unittest -v test_menu
"""

import functools
import os
import pathlib
import random
import re
import struct
import subprocess
import sys
import tempfile
import unittest

from linked import LinkedPlatinum
from platinum import GUEST, Platinum, enum, ready_to_travel

VANILLA = pathlib.Path(__file__).resolve().parents[2] / "src/frontend/qt_sdl/vanilla"
BLOCK, BLOCK_END = 0x023B4000, 0x023B9000
MON, BOX_MON = 236, 136         # bytes of a Pokemon in the party and in a box
PID, SPECIES, ITEM, EXP, FRIENDSHIP, MOVE, MOVE_PP, PP_UPS, IS_EGG, FORM = 0, 5, 6, 8, 9, 54, 58, 62, 76, 112
RULES_MARK, STATUS, LEVEL, HP, MAX_HP = 114, 160, 161, 163, 164
DEAD = 0xD1ED                   # the soul link rules' mark, guest/rules.h
GYMS = {"Vanilla.Items": 1, "Vanilla.LevelCap": 1, "Vanilla.InfiniteCandies": 0, "Vanilla.TradeEvolutions": 1,
        "Vanilla.ReusableTMs": 0}
CAP = 14                        # without a badge
MAIN = ["Infinite Repel: off", "Heal the party", "PC", "Give a status", "Max happiness", "Level all to 14",
        "Edge party Exp.", "Moves and forms", "Evolve", "Close"]


@functools.cache
def variables():
    """Where the menu keeps its own variables"""
    with tempfile.TemporaryDirectory() as tmp:
        sys.path.insert(0, str(VANILLA / "guest"))
        import build
        elf = pathlib.Path(tmp) / "menu.elf"
        base, size = build.block("menu")
        subprocess.run(["arm-none-eabi-gcc", *build.CFLAGS, "-I" + str(build.HERE), str(build.HERE / "menu.c"),
                        f"-Wl,-T,{build.HERE / 'vp.ld'},--defsym=VP_BASE={base},--defsym=VP_SIZE={size},--build-id=none",
                        "-lgcc", "-o", str(elf)], check=True)
        lines = subprocess.run(["arm-none-eabi-nm", str(elf)], check=True, capture_output=True, text=True).stdout
    return {name: int(at, 16) for at, _, name in map(str.split, lines.splitlines())}


OTHERS = {0x1DE: " ", 0x188: "e", 0x1AB: "!", 0x1AC: "?", 0x1AD: ",", 0x1AE: ".", 0x1B1: "/", 0x1B3: "'", 0x1BE: "-",
          0x1C4: ":", 0xE000: "\n", 0x25BC: "|"}


def words(codes):
    out = ""
    for c in codes:
        if c == 0xFFFF:
            break
        out += (chr(c - 0x121 + 48) if 0x121 <= c <= 0x12A else chr(c - 0x12B + 65) if 0x12B <= c <= 0x144
                else chr(c - 0x145 + 97) if 0x145 <= c <= 0x15E else OTHERS.get(c, "~"))
    return out


class Player:
    def __init__(self, settings=GYMS, seed=1):
        self.game = ready_to_travel(seed, LinkedPlatinum({"Vanilla.Menu": 1, **settings}))
        self.find()
        self.game.call("Options_SetTextSpeed", self.game.call("SaveData_GetOptions", self.save), 2)

    def find(self):
        self.save = self.game.call("SaveData_Ptr")
        self.party = self.game.call("SaveData_GetParty", self.save)
        self.boxes = self.game.call("SaveData_GetPCBoxes", self.save)
        self.flags = self.game.call("SaveData_GetVarsFlags", self.save)

    def start_again(self):
        """Saves, and reads the game anew: see the one in test_items.py"""
        self.game.save()
        self.game.restart()
        self.game.continue_game()
        self.game.install_agent()
        self.find()

    def x(self): return self.game.call("PlayerAvatar_GetXPos", self.game.u32(self.game.field + 60))

    # ---- Pokemon ----
    def count(self): return self.game.call("Party_GetCurrentCount", self.party)
    def mon(self, slot): return self.game.call("Party_GetPokemonBySlotIndex", self.party, slot)
    def boxed(self, n): return self.game.call("PCBoxes_GetBoxMonAt", self.boxes, n // 30, n % 30)
    def get(self, mon, what): return self.game.call("Pokemon_GetValue", mon, what, 0)
    def get_boxed(self, n, what): return self.game.call("BoxPokemon_GetValue", self.boxed(n), what, 0)

    def set(self, mon, what, value):
        self.game.w32(GUEST + 0x800, value)
        self.game.call("Pokemon_SetValue", mon, what, GUEST + 0x800)

    def make(self, name, level, **values):
        """A new Pokemon's bytes"""
        mon = self.game.call("Pokemon_New", 11)
        self.game.call("Pokemon_InitWith", mon, enum("species")["SPECIES_" + name], level, 32, 0, 0, 0, 0)
        for what, value in values.items():
            self.set(mon, globals()[what], value)
        data = self.game.read(mon, MON)
        self.game.call("Heap_Free", mon)
        return data

    def set_party(self, *mons):
        self.game.call("Party_Init", self.party)
        for data in mons:
            self.game.write(GUEST + 0x800, data)
            self.game.call("Party_AddPokemon", self.party, GUEST + 0x800)

    def store(self, n, data): self.game.write(self.boxed(n), data[:BOX_MON])

    # ---- the menu ----
    def var(self, name, offset=0): return self.game.u32(variables()[name] + offset)
    def list_open(self): return self.var("list", 8) != 0
    def message_open(self): return self.var("messageWindow") != 0

    def choices(self):
        strings, out = self.var("list"), []
        for n in range(self.var("list", 24)):
            at = self.game.u32(strings + 8 * n)     # a String: capacity, length, integrity, text
            out.append(words(struct.unpack("<40H", self.game.read(at + 8, 80))))
        return out

    def open(self):
        self.game.press("select", 4, 6)
        self.wait_list()

    def wait_list(self):
        self.game.until("a list", self.list_open, 900)
        self.game.run(6)

    def pick(self, start):
        """The entry that begins like this, after leaving the list of Pokemon"""
        if self.mons_open():
            self.leave_mons()
        self.wait_list()
        want = next(i for i, c in enumerate(self.choices()) if c.startswith(start))
        cursor = self.cursor()
        for _ in range(abs(want - cursor)):
            self.game.press("down" if want > cursor else "up", 3, 5)
        assert self.cursor() == want, "the cursor is on it"
        self.game.press("a", 3, 6)

    def cursor(self):
        # Menu: the template's 12 bytes, then a pointer, the cancel keys and the place
        return self.game.u8(self.var("list", 4) + 12 + 4 + 4 + self.CURSOR)
    CURSOR = 1

    def message(self):
        """What the message says, once it is all there, also over several pages"""
        self.game.until("a message", self.message_open, 1500)
        return words(struct.unpack("<256H", self.game.read(variables()["text"], 512)))

    def through(self):
        """On with A until the message is gone"""
        said = self.message()
        for _ in range(60):
            if not self.message_open() or not said.startswith(self.message()):
                return said
            self.game.press("a", 3, 13)
        raise TimeoutError("the message stays")

    def answer(self, yes):
        said = self.message()
        self.game.run(150)
        self.game.press("a" if yes else "b", 3, 3)
        return said

    def in_screen(self):
        """One of the game's own screens is there, instead of the map"""
        processes = self.game.u32(self.game.field)
        return self.game.u32(processes) == 0 and self.game.u32(processes + 4) != 0

    def wait_screen(self):
        self.game.until("a screen", self.in_screen, 600)
        self.game.run(150)

    # The list of Pokemon: its pages are the ones that something can be done with, the
    # party and the boxes
    def mons_open(self): return self.var("titleWindow") != 0

    def places(self):
        """Who is on the page: places in the party, or 6 and more for the boxes"""
        return [self.game.u32(self.var("list") + 8 * n + 4) for n in range(self.var("list", 24))]

    def page(self): return self.game.u8(variables()["picking"] + 4)

    def wait_mons(self):
        self.game.until("the list of Pokemon", self.mons_open, 900)
        self.game.run(6)

    def pick_mon(self, place, page=None):
        self.wait_mons()
        if page is None:
            page = 1 if place < 6 else 2 + (place - 6) // 30
        for _ in range(20):
            if self.page() == page:
                break
            self.game.press("right", 3, 12)
        assert self.page() == page, "the page is there"
        want = self.places().index(place)
        for _ in range(60):
            now = sum(struct.unpack("<2H", self.game.read(variables()["picking"] + 6, 4)))
            if now == want:
                break
            self.game.press("down" if want > now else "up", 3, 6)
        assert now == want, "the cursor is on it"
        self.game.press("a", 3, 6)

    def leave_mons(self):
        self.wait_mons()
        self.game.press("b", 3, 12)
        self.game.until("the menu", lambda: self.list_open() and not self.mons_open(), 300)

    def close(self):
        self.wait_list()
        if self.mons_open():
            self.leave_mons()
        if self.choices()[-1] == "Back":
            self.pick("Back")
        self.pick("Close")
        self.game.until("walking", self.game.walking, 60)


class Opens(unittest.TestCase):
    def test_entries_and_closing(self):
        me = Player()
        me.game.warp("MAP_HEADER_SANDGEM_TOWN", 178, 844)
        for how in ("b", "select", "close"):
            me.game.run(20)
            me.open()
            self.assertEqual(me.choices(), MAIN)
            self.assertFalse(me.game.walking())
            if how == "close":
                me.close()
            else:
                me.game.press(how, 3, 12)
            self.assertTrue(me.game.walking(), how)
            x = me.x()
            me.game.run(60, "left" if how != "select" else "right")
            self.assertNotEqual(me.x(), x, "can walk again")

    def test_without_the_level_cap(self):
        for settings in ({}, {**GYMS, "Vanilla.LevelCap": 0}):
            me = Player(settings)
            before = me.get(me.mon(0), EXP)
            me.open()
            self.assertEqual(me.choices()[5], "Level all to cap")
            me.pick("Level")
            self.assertIn("no level cap", me.through())
            me.close()
            self.assertEqual(me.get(me.mon(0), EXP), before)

    def test_only_select_and_only_while_walking(self):
        me = Player()
        me.game.press("select l", 4, 20)
        self.assertTrue(me.game.walking())
        me.game.press("x", 4, 40)               # the game's own menu
        me.game.press("select", 4, 20)
        self.assertFalse(me.list_open())
        me.game.press("b", 4, 40)
        me.game.start_battle(species=396, level=2)
        for _ in range(30):
            me.game.press("select", 4, 26)
            self.assertFalse(me.list_open() or me.message_open())

    def test_blocked_places(self):
        me = Player()
        for name, x, z in (("MAP_HEADER_AMITY_SQUARE", 32, 32), ("MAP_HEADER_BATTLE_TOWER", 10, 10)):
            me.game.warp(name, x, z)
            me.game.press("select", 4, 6)
            self.assertIn("can't be used here", me.through())
            me.game.run(20)
            self.assertFalse(me.list_open())
        me.game.warp("MAP_HEADER_ROUTE_202", 170, 830)
        me.open()

    def test_soft_reset(self):
        me = Player()
        me.game.save()
        me.game.remove_agent()
        me.open()
        me.game.run(4, "l r start select")
        me.game.run(30)
        me.game.continue_game()
        me.open()
        self.assertEqual(me.choices(), MAIN)


class Repel(unittest.TestCase):
    def encounters(self, on, first_level):
        me = Player()
        me.set_party(me.make("TURTWIG", first_level))
        me.game.warp("MAP_HEADER_ROUTE_202", 164, 826)
        if on:
            me.open()
            me.pick("Infinite Repel: off")
            me.wait_list()
            self.assertEqual(me.choices()[0], "Infinite Repel: on")
            me.close()
        steps = me.game.call("SpecialEncounter_RepelStepsEmpty",
                             me.game.call("SaveData_GetSpecialEncounters", me.save))
        self.assertEqual(steps, 1, "the save knows nothing of it")
        for n in range(150):
            me.game.run(24, ("up", "down")[n % 2])
            if not me.game.walking():
                return n
        return None

    def test_off(self): self.assertIsNotNone(self.encounters(False, 40))
    def test_on(self): self.assertIsNone(self.encounters(True, 40))
    def test_on_with_a_weak_first(self): self.assertIsNotNone(self.encounters(True, 1), "as with a normal Repel")

    def test_is_remembered(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "Pok\u00e9mon.sav")
            me = Player()
            me.game.save()
            me.game.save_path(path)
            for want in ("on", "off"):
                shown = len(me.game.shown())
                me.open()
                me.pick("Infinite")
                me.wait_list()
                self.assertEqual(os.listdir(tmp), ["Pok\u00e9mon.sav.menu"] if want == "on" else [])
                me.game.restart()
                me.game.continue_game()
                self.assertEqual("Infinite Repel is on" in me.game.shown()[shown:], want == "on")
                me.open()
                self.assertEqual(me.choices()[0], "Infinite Repel: " + want)
                me.game.press("b", 3, 12)


class Heal(unittest.TestCase):
    def test_heal(self):
        me = Player()
        hurt = {"HP": 1, "STATUS": 0x10, "MOVE_PP": 0, "PP_UPS": 1}
        me.set_party(me.make("TURTWIG", 10, **hurt), me.make("STARLY", 10, **{**hurt, "HP": 0}),
                     me.make("STARLY", 10, **{**hurt, "HP": 0, "RULES_MARK": DEAD}), me.make("SHINX", 10, IS_EGG=1, **hurt))
        same = [me.game.read(me.mon(n), MON) for n in (2, 3)]
        me.open()
        me.pick("Heal")
        self.assertIn("fully healed", me.through())
        me.close()
        for n in (0, 1):
            mon = me.mon(n)
            self.assertEqual(me.get(mon, HP), me.get(mon, MAX_HP))
            self.assertEqual(me.get(mon, STATUS), 0)
            self.assertEqual(me.get(mon, MOVE_PP), me.game.call("MoveTable_CalcMaxPP", me.get(mon, MOVE), 1))
        self.assertEqual([me.game.read(me.mon(n), MON) for n in (2, 3)], same, "the dead and eggs stay as they are")


class Status(unittest.TestCase):
    def give(self, me, slot, *picks):
        me.pick("Give")
        me.pick_mon(slot)
        for p in picks:
            me.pick(p)
        return me.through()

    def test_each(self):
        me = Player()
        me.open()
        for picks, want in ((["Burn"], 0x10), (["Poison"], 8), (["Bad"], 0x80), (["Paralysis"], 0x40), (["Freeze"], 0x20),
                            (["Sleep", "1"], 2), (["Sleep", "4"], 5), (["No"], 0)):
            self.give(me, 0, *picks)
            self.assertEqual(me.get(me.mon(0), STATUS), want, picks)
        self.assertEqual(me.get(me.mon(1), STATUS), 0)
        me.close()

    def test_refused(self):
        me = Player()
        me.set_party(me.make("MAGMAR", 10), me.make("STEELIX", 10), me.make("STARLY", 10, HP=0),
                     me.make("STARLY", 10, IS_EGG=1), me.make("STARLY", 10, RULES_MARK=DEAD))
        me.open()
        self.assertIn("can't get", self.give(me, 0, "Burn"))
        self.assertIn("can't get", self.give(me, 1, "Bad"))
        for slot in (2, 3, 4):
            self.assertIn("won't work", self.give(me, slot))
        self.assertEqual([me.get(me.mon(n), STATUS) for n in range(5)], [0] * 5)

    def test_cancel(self):
        me = Player()
        me.open()
        me.pick("Give")
        me.leave_mons()                         # nobody
        self.assertEqual(me.choices(), MAIN)
        me.pick("Give")
        me.pick_mon(1)
        me.pick("Sleep")
        me.pick("Cancel")
        me.wait_mons()
        self.assertEqual(me.places(), [0, 1, 2])
        me.leave_mons()
        self.assertEqual(me.choices(), MAIN)
        self.assertEqual([me.get(me.mon(n), STATUS) for n in range(3)], [0] * 3)


class Happiness(unittest.TestCase):
    def give(self, me, slot):
        me.pick("Max")
        me.pick_mon(slot)
        return me.through()

    def test_max(self):
        """Only that number changes, and only for the one that was picked"""
        me = Player()
        me.set_party(me.make("GOLBAT", 30, FRIENDSHIP=10), me.make("STARLY", 10, FRIENDSHIP=70, HP=0),
                     me.make("STARLY", 10, FRIENDSHIP=20, IS_EGG=1), me.make("STARLY", 10, FRIENDSHIP=0, HP=0, RULES_MARK=DEAD))
        want = [me.game.read(me.mon(n), MON) for n in range(4)]
        for n in (0, 1):                        # as the game itself would write it
            me.game.write(GUEST + 0xA00, want[n])
            me.set(GUEST + 0xA00, FRIENDSHIP, 255)
            want[n] = me.game.read(GUEST + 0xA00, MON)
        me.open()
        self.assertIn("is as happy", self.give(me, 0))
        self.assertEqual([me.get(me.mon(n), FRIENDSHIP) for n in range(4)], [255, 70, 20, 0])
        self.assertIn("is already", self.give(me, 0))
        self.assertIn("is as happy", self.give(me, 1))
        for slot in (2, 3):
            self.assertIn("won't work", self.give(me, slot))
        self.assertEqual([me.get(me.mon(n), FRIENDSHIP) for n in range(4)], [255, 255, 20, 0])
        self.assertEqual([me.game.read(me.mon(n), MON) for n in range(4)], want)
        me.pick("Max")
        me.leave_mons()                         # nobody
        self.assertEqual(me.choices(), MAIN)

        # It counts for evolving, and the game without features reads it from the save
        me.pick("Evolve")
        me.pick_mon(0)
        for _ in range(400):
            if me.list_open():
                break
            me.game.press("a", 3, 13)
        self.assertEqual(me.get(me.mon(0), SPECIES), enum("species")["SPECIES_CROBAT"])
        me.close()
        me.game.save()
        original = Platinum(me.game.save_chip())
        original.continue_game()
        original.install_agent()
        party = original.call("SaveData_GetParty", original.call("SaveData_Ptr"))
        self.assertEqual(original.call("Pokemon_GetValue", original.call("Party_GetPokemonBySlotIndex", party, 0),
                                       FRIENDSHIP, 0), 255)


class Rotom(unittest.TestCase):
    """Its forms, as the appliances in Rotom's room change them"""
    ENTRY = "Change Rotom's form"
    THUNDER_SHOCK, ASTONISH, TRICK, CONFUSE_RAY = 84, 310, 271, 109
    OVERHEAT, HYDRO_PUMP, BLIZZARD, AIR_SLASH, LEAF_STORM = 315, 56, 59, 403, 437
    FORMS = (("Heat", OVERHEAT), ("Wash", HYDRO_PUMP), ("Frost", BLIZZARD), ("Fan", AIR_SLASH), ("Mow", LEAF_STORM))
    FULL = (THUNDER_SHOCK, ASTONISH, TRICK, CONFUSE_RAY)
    CUT = 15

    def rotom(self, me, *moves, **values):
        at = GUEST + 0xA00
        me.game.write(at, me.make("ROTOM", 20, **values))
        for n in range(4):
            me.set(at, MOVE + n, moves[n] if n < len(moves) else 0)
            me.set(at, MOVE_PP + n, 5 if n < len(moves) else 0)
        return me.game.read(at, MON)

    def appliance(self, me, mon, form, slot=0):
        """What the game itself makes of it"""
        me.game.write(GUEST + 0xA00, mon)
        me.game.call("Pokemon_SetRotomForm", GUEST + 0xA00, form, slot)
        return me.game.read(GUEST + 0xA00, MON)

    def change(self, me, form):
        """From the first list or the one of moves and forms"""
        if me.mons_open():
            me.leave_mons()
        me.wait_list()
        if me.choices()[-1] == "Close":
            me.pick("Moves")
        me.pick("Change")
        if form:
            me.pick(form)

    def moves(self, me, slot=0): return [me.get(me.mon(slot), MOVE + n) for n in range(4)]
    def bytes(self, me): return [me.game.read(me.mon(n), MON) for n in range(me.count())]

    def test_only_with_a_rotom(self):
        me = Player()
        egg, dead = self.rotom(me, 84, IS_EGG=1), self.rotom(me, 84, HP=0, RULES_MARK=DEAD)
        for party, want in (([me.make("STARLY", 5)], 0), ([egg, dead], 0), ([egg, dead, self.rotom(me, 84)], 1)):
            me.set_party(me.make("TURTWIG", 5), *party)
            me.open()
            me.pick("Moves")
            me.wait_list()
            self.assertEqual(me.choices(), ["Relearn a move", "Tutor moves"] + [self.ENTRY] * want + ["Back"])
            me.close()

    def test_every_form(self):
        """With only one there's no need to say which"""
        me = Player()
        want = self.rotom(me, self.THUNDER_SHOCK, self.ASTONISH)
        me.set_party(me.make("TURTWIG", 5), want)
        me.open()
        names = ["Normal"] + [name for name, _ in self.FORMS]
        now = 0
        for form in (1, 2, 3, 4, 5, 0, 5, 1, 0):
            self.change(me, None)
            me.wait_list()
            self.assertEqual(me.choices(), [n + " Rotom" for i, n in enumerate(names) if i != now] + ["Cancel"])
            me.pick(names[form])
            said = me.through()
            self.assertIn(names[form] + " Rotom", said)
            want = self.appliance(me, want, form)
            self.assertEqual(self.bytes(me)[1], want)
            self.assertEqual(self.moves(me, 1), [84, 310, self.FORMS[form - 1][1] if form else 0, 0])
            now = form
        dex = me.game.call("SaveData_GetPokedex", me.save)
        self.assertEqual(me.game.call("Pokedex_NumFormsSeen", dex, enum("species")["SPECIES_ROTOM"]), 6)
        me.close()

        # The game without features reads it from the save
        me.open()
        self.change(me, "Wash")
        me.through()
        me.close()
        me.game.save()
        original = Platinum(me.game.save_chip())
        original.continue_game()
        original.install_agent()
        party = original.call("SaveData_GetParty", original.call("SaveData_Ptr"))
        self.assertEqual(original.read(original.call("Party_GetPokemonBySlotIndex", party, 1), MON), self.bytes(me)[1])

    def test_cancel(self):
        me = Player()
        me.set_party(self.rotom(me, 84))
        before = self.bytes(me)
        me.open()
        self.change(me, "Cancel")
        me.wait_list()
        self.assertIn(self.ENTRY, me.choices())
        self.assertEqual(self.bytes(me), before)

    def test_only_its_own_move(self):
        """Back to normal it can't be left without a move"""
        me = Player()
        me.set_party(self.rotom(me, self.OVERHEAT, FORM=1))
        me.open()
        self.change(me, "Normal")
        me.through()
        self.assertEqual(self.moves(me), [self.THUNDER_SHOCK, 0, 0, 0])

    def forget(self, me, down):
        """In the game's screen for it, the move that is this far down, or none"""
        me.wait_screen()
        for _ in range(down or 0):
            me.game.press("down", 3, 12)
        me.game.press("b" if down is None else "a", 3, 12)

    def test_four_moves(self):
        me = Player()
        start = self.rotom(me, *self.FULL)
        me.set_party(start)
        me.open()

        def wash(): self.change(me, "Wash")
        wash()
        said = me.answer(False)
        self.assertIn("Hydro Pump", said)
        self.assertIn("stays as it is", me.through())
        for down, sure in ((None, None), (4, None), (2, False)):
            wash()
            me.answer(True)
            self.forget(me, down)
            if sure is not None:
                self.assertIn("Trick", me.answer(sure))
            self.assertIn("stays as it is", me.through())
        self.assertEqual(self.bytes(me), [start])
        wash()
        me.answer(True)
        self.forget(me, 2)
        me.answer(True)
        self.assertIn("Hydro Pump", me.through())
        self.assertEqual(self.bytes(me), [self.appliance(me, start, 2, 2)])
        self.assertEqual(self.moves(me), [84, 310, self.HYDRO_PUMP, 109])
        self.change(me, "Mow")                  # from now on one takes the other's place
        me.through()
        self.assertEqual(self.moves(me), [84, 310, self.LEAF_STORM, 109])

    def test_an_hm_move_can_go(self):
        """An option of "hms" does it"""
        me = Player({"Vanilla.Hms": 1})
        me.start_again()
        start = self.rotom(me, *self.FULL)
        me.set_party(start)
        me.game.call("Pokemon_ResetMoveSlot", me.mon(0), self.CUT, 1)
        me.open()
        self.change(me, "Wash")
        me.answer(True)
        self.forget(me, 1)
        self.assertIn("Cut", me.answer(True))
        self.assertIn("Hydro Pump", me.through())
        self.assertEqual(self.moves(me)[1], self.HYDRO_PUMP)

    def test_several(self):
        me = Player()
        me.set_party(self.rotom(me, 84), me.make("STARLY", 5), self.rotom(me, 84, 310),
                     self.rotom(me, 84, HP=0, RULES_MARK=DEAD), self.rotom(me, 84, IS_EGG=1))
        me.store(33, self.rotom(me, *self.FULL))
        me.store(34, self.rotom(me, 84, RULES_MARK=DEAD))
        before, boxed = self.bytes(me), [me.game.read(me.boxed(n), BOX_MON) for n in (33, 34)]
        me.open()
        self.change(me, None)
        me.wait_mons()
        self.assertEqual(me.places(), [0, 2, 6 + 33])
        me.game.press("right", 3, 12)           # there's only this page
        self.assertEqual((me.page(), me.places()), (0, [0, 2, 6 + 33]))
        me.pick_mon(2, page=0)
        me.pick("Fan")
        me.through()
        before[2] = self.appliance(me, before[2], 4)
        self.assertEqual(self.bytes(me), before)

        # The one in the box needs the game's screen to forget a move
        me.pick_mon(6 + 33, page=0)
        me.pick("Wash")
        self.assertIn("Hydro Pump", me.answer(True))
        self.forget(me, 1)
        self.assertIn("Astonish", me.answer(True))
        me.through()
        me.wait_mons()
        self.assertEqual(sum(me.choices()[2].endswith(x) for x in ("Wash Rotom",)), 1)
        self.assertEqual([me.get_boxed(33, MOVE + n) for n in range(4)], [84, self.HYDRO_PUMP, 271, 109])
        self.assertEqual(me.get_boxed(33, FORM), 2)
        self.assertEqual((self.bytes(me), me.game.read(me.boxed(34), BOX_MON)), (before, boxed[1]))
        me.close()


class PC(unittest.TestCase):
    def test_boxes_and_items(self):
        me = Player()
        me.open()
        me.pick("PC")
        for name in ("Deposit", "Withdraw", "Move Pok", "Move items"):
            me.pick(name)
            me.wait_screen()
            me.game.press("b", 3, 60)
            me.game.press("down", 3, 20)        # Continue Box operations? No
            me.game.press("a", 3, 60)
            me.wait_list()
            self.assertEqual(me.choices()[-1], "Back", name)
        me.pick("Back")
        me.close()

    def test_mailbox(self):
        """Away from a PC, reading a letter and giving it to somebody"""
        me = Player()
        game, mailbox = me.game, me.game.call("SaveData_GetMailbox", me.save)
        me.open()
        me.pick("PC")
        me.pick("Mailbox")
        self.assertIn("no Mail", me.through())
        me.close()
        letter = game.call("Mail_New", 11)
        game.call("Mail_SetTrainerAndIconData", letter, 1, 0, me.save)
        game.call("Mailbox_CopyMailToSlot", mailbox, 0, 0, letter)
        game.call("Heap_Free", letter)
        memory = game.free_memory()
        for entry in (0, 2):                    # Read, Give
            me.open()
            me.pick("PC")
            me.pick("Mailbox")
            game.run(60)
            game.press("a", 3, 120)
            for _ in range(entry):
                game.press("down", 3, 12)
            game.press("a", 3, 12)
            me.wait_screen()
            if entry == 0:
                game.press("b", 3, 60)
            else:
                game.press("a", 3, 60)          # the first in the party holds nothing
            for _ in range(20):
                if me.list_open():
                    break
                game.press("b", 3, 60)
            self.assertEqual(me.choices()[4], "Mailbox")
            me.close()
            self.assertEqual(game.free_memory(), memory)
        self.assertEqual(game.call("Mailbox_CountMail", mailbox, 0), 0, "given away")
        self.assertEqual(me.get(me.mon(0), ITEM), enum("items")["ITEM_FLAME_MAIL"])

    def test_ball_capsules(self):
        me = Player()
        me.open()
        me.pick("PC")
        me.pick("Ball")
        self.assertIn("Seal", me.through())
        me.close()
        case = me.game.call("SaveData_GetSealCase", me.save)
        me.game.call("SealCase_SetSealQuantity", me.game.call("SealCase_GetSealsObtained", case), 1, 5)
        me.open()
        me.pick("PC")
        me.pick("Ball")
        me.wait_screen()
        for _ in range(20):
            if me.list_open():
                break
            me.game.press("b", 3, 60)
        self.assertEqual(me.choices()[5], "Ball Capsules")
        me.close()

    def test_hall_of_fame(self):
        me = Player()
        game = me.game
        game.call("SystemFlag_SetGameCompleted", me.flags)
        hall = game.call("SaveData_HallOfFame", me.save, 4, GUEST + 0x900)
        game.call("HallOfFame_Init", hall)
        game.write(GUEST + 0x910, struct.pack("<4I", 9, 5, 6, 2))
        game.call("HallOfFame_AddEntry", hall, me.party, GUEST + 0x910)
        game.call("SaveData_SaveHallOfFame", me.save, hall, timeout=3000)
        game.call("Heap_Free", hall)
        me.open()
        me.pick("PC")
        me.pick("Hall")
        me.wait_screen()
        for _ in range(20):
            if me.list_open():
                break
            game.press("b", 3, 60)
        self.assertEqual(me.choices()[6:], ["Hall of Fame", "Back"])
        me.close()

    def test_not_in_the_distortion_world(self):
        me = Player()
        me.game.warp("MAP_HEADER_DISTORTION_WORLD_1F", 55, 55)
        for _ in range(100):                    # Cynthia talks first
            me.game.press("b", 3, 27)
        me.open()
        me.pick("PC")
        self.assertIn("can't be reached", me.through())


class LevelAll(unittest.TestCase):
    def test_party_and_boxes(self):
        me = Player()
        me.set_party(me.make("BIDOOF", 5, HP=1), me.make("TAUROS", 20), me.make("SHINX", 5, IS_EGG=1),
                     me.make("SHINX", 5, HP=0, RULES_MARK=DEAD), me.make("SHINX", 5, HP=0))
        for n, (name, level, values) in enumerate((("GEODUDE", 3, {}), ("GEODUDE", 3, {"RULES_MARK": DEAD}),
                                                   ("GEODUDE", 3, {"IS_EGG": 1}), ("GEODUDE", 50, {}),
                                                   ("CATERPIE", 3, {}))):
            me.store((0, 1, 31, 45, 539)[n], me.make(name, level, **values))
        same = {n: me.game.read(me.boxed(n), BOX_MON) for n in (1, 2, 31, 45, 538)}
        max_hp = me.get(me.mon(0), MAX_HP)
        me.open()
        me.pick("Level")
        self.assertEqual(me.answer(False), "Raise 4 Pokemon in your party\nand PC to Lv. 14?")
        self.assertEqual(me.get(me.mon(0), LEVEL), 5)
        me.pick("Level")
        me.answer(True)
        self.assertIn("1 in the PC can evolve", me.through())
        me.close()
        self.assertEqual([me.get(me.mon(n), LEVEL) for n in range(5)], [14, 20, 5, 5, 14])
        self.assertEqual(me.get(me.mon(0), HP), me.get(me.mon(0), MAX_HP) - max_hp + 1)
        self.assertEqual([me.get(me.mon(n), HP) for n in (3, 4)], [0, 0], "nobody is brought back")
        self.assertEqual([me.game.call("BoxPokemon_GetLevel", me.boxed(n)) for n in (0, 539)], [14, 14])
        self.assertEqual({n: me.game.read(me.boxed(n), BOX_MON) for n in same}, same)
        me.open()
        me.pick("Level")
        self.assertIn("already", me.through())
        # It is in the save, also the boxes, and the original game reads it
        me.game.press("b", 3, 12)
        me.game.save()
        original = Platinum(me.game.save_chip())
        original.continue_game()
        original.install_agent()
        save = original.call("SaveData_Ptr")
        party, boxes = original.call("SaveData_GetParty", save), original.call("SaveData_GetPCBoxes", save)
        self.assertEqual(original.call("Pokemon_GetValue", original.call("Party_GetPokemonBySlotIndex", party, 0), LEVEL, 0), 14)
        self.assertEqual(original.call("BoxPokemon_GetLevel", original.call("PCBoxes_GetBoxMonAt", boxes, 17, 29)), 14)

    def test_full_boxes(self):
        me = Player()
        mon = me.make("BIDOOF", 3)
        for n in range(540):
            me.store(n, mon)
        me.set_party(mon, mon)
        me.open()
        me.pick("Level")
        start = me.game.frames
        self.assertIn("Raise 542", me.answer(True))      # with two of the party
        me.message()
        self.assertLess(me.game.frames - start, 1200, "20 seconds at most, with the questions")
        me.through()
        me.close()
        self.assertEqual({me.game.call("BoxPokemon_GetLevel", me.boxed(n)) for n in range(0, 540, 7)}, {14})

    def test_evolutions_are_offered(self):
        me = Player()
        me.set_party(me.make("CATERPIE", 3), me.make("CATERPIE", 3), me.make("CATERPIE", 3))
        me.open()
        me.pick("Level")
        me.answer(True)
        me.through()
        self.assertEqual(me.answer(False), "CATERPIE can evolve into\nMETAPOD. Evolve it now?")
        me.answer(True)
        for want in ("BUTTERFREE", "METAPOD"):
            for _ in range(400):
                if me.message_open():
                    break
                me.game.press("a", 3, 13)
            self.assertIn("into\n" + want, me.message())
            if want == "BUTTERFREE":
                me.answer(True)
        me.answer(False)
        me.close()
        species = enum("species")
        self.assertEqual([me.get(me.mon(n), SPECIES) for n in range(3)],
                         [species["SPECIES_" + n] for n in ("CATERPIE", "BUTTERFREE", "CATERPIE")])


    def test_night_falls_during_the_question(self):
        me = Player()
        table = self.times_of_day(me)
        me.set_party(me.make("RIOLU", 5, FRIENDSHIP=255), me.make("TAUROS", 30))
        me.game.write(table, bytes([1] * 24))       # always day
        me.open()
        me.pick("Level")
        me.answer(True)
        me.through()
        self.assertEqual(me.message(), "RIOLU can evolve into\nLUCARIO. Evolve it now?")
        me.game.write(table, bytes([3] * 24))       # always night
        me.answer(True)
        for _ in range(400):
            if me.list_open():
                break
            me.game.press("a", 3, 13)
        self.assertEqual(me.get(me.mon(0), SPECIES), enum("species")["SPECIES_LUCARIO"])
        me.close()

    def times_of_day(self, me):
        """Where the game keeps which hour is morning, day or night"""
        start = me.game.sym("TimeOfDayForHour")
        for at in range(start, start + 64, 4):
            table = me.game.u32(at)
            if table >> 24 == 2 and me.game.read(table, 24) == bytes([4] * 4 + [0] * 6 + [1] * 7 + [2] * 3 + [3] * 4):
                return table
        raise ValueError("no table")


def learnset(me, species, form=0):
    me.game.write(GUEST + 0x800, b"\xff" * 128)
    me.game.call("Pokemon_LoadLevelUpMovesOf", species, form, GUEST + 0x800)
    out = []
    for w in struct.unpack("<64H", me.game.read(GUEST + 0x800, 128)):
        if w == 0xFFFF:
            break
        out.append((w >> 9, w & 511))
    return out


class Relearn(unittest.TestCase):
    def test_moves_of_everyone(self):
        """The list for every species, against its evolutions worked out from the other end"""
        me = Player()
        before = {}
        for s in range(1, 494):
            me.game.call("LoadSpeciesEvolutions", s, GUEST + 0x800)
            for method, _, target in struct.iter_unpack("<3H", me.game.read(GUEST + 0x800, 42)):
                if method:
                    before[target] = s
        names = {v: k for k, v in enum("species").items() if k.startswith("SPECIES_") and v < 494}
        for s in range(1, 494):
            mon = me.make(names[s][8:], 40)
            me.game.write(GUEST + 0x800, mon)
            known = [me.get(GUEST + 0x800, MOVE + n) for n in range(4)]
            line = [s]
            while line[-1] in before:
                line.append(before[line[-1]])
            me.game.write(GUEST + 0xA00, mon)
            me.game.call(variables()["findOldMoves"], GUEST + 0xA00)
            got = struct.unpack("<81H", me.game.read(variables()["oldMoves"], 162))
            got = got[:got.index(0xFFFF)]
            want = {m for x in line for level, m in learnset(me, x) if level <= 40} - set(known)
            self.assertEqual((set(got), len(got)), (want, len(want)), names[s])

    def test_teach(self):
        me = Player()
        me.set_party(me.make("SHINX", 5), me.make("LUXRAY", 40), me.make("CATERPIE", 3), me.make("STARLY", 30, IS_EGG=1))
        me.open()
        me.pick("Moves")
        for slot, said in ((2, "no move"), (3, "won't work")):
            me.pick("Relearn")
            me.pick_mon(slot)
            self.assertIn(said, me.through())
        before = [me.get(me.mon(1), MOVE + n) for n in range(4)]
        me.pick("Relearn")
        me.pick_mon(1)
        me.game.run(200)
        me.wait_screen()
        for _ in range(60):
            if me.list_open():
                break
            me.game.press("a", 3, 27)
        after = [me.get(me.mon(1), MOVE + n) for n in range(4)]
        self.assertEqual(sum(a != b for a, b in zip(after, before)), 1, (before, after))
        self.assertTrue(set(after) - set(before) <= {m for s in (403, 404, 405) for _, m in learnset(me, s)})
        me.close()

    def test_instead_of_an_hm_move(self):
        me = Player({"Vanilla.Hms": 1})
        me.start_again()
        me.set_party(me.make("LUXRAY", 40))
        hms = [enum("moves")["MOVE_" + m] for m in ("STRENGTH", "CUT", "FLY", "SURF")]
        for n, move in enumerate(hms):
            me.game.call("Pokemon_ResetMoveSlot", me.mon(0), move, n)
        me.open()
        me.pick("Moves")
        me.pick("Relearn")
        me.pick_mon(0)
        me.game.run(200)
        me.wait_screen()
        for _ in range(60):
            if me.list_open():
                break
            me.game.press("a", 3, 27)
        after = [me.get(me.mon(0), MOVE + n) for n in range(4)]
        self.assertNotIn(after[0], hms + [0])
        self.assertEqual(after[1:], hms[1:])
        me.close()


class Evolve(unittest.TestCase):
    def evolve(self, me, slot):
        me.pick("Evolve")
        me.pick_mon(slot)
        for _ in range(400):
            if me.list_open():
                return
            me.game.press("a", 3, 13)
        raise TimeoutError("still evolving")

    def test_evolve(self):
        species, items = enum("species"), enum("items")
        me = Player()
        me.set_party(me.make("STARLY", 20), me.make("STARLY", 5), me.make("ONIX", 30, ITEM=items["ITEM_METAL_COAT"]),
                     me.make("NINCADA", 25), me.make("STARLY", 40, RULES_MARK=DEAD))
        me.open()
        for slot, said in ((1, "can't evolve"), (4, "won't work")):
            me.pick("Evolve")
            me.pick_mon(slot)
            self.assertIn(said, me.through())
        for slot, want in ((0, "STARAVIA"), (2, "STEELIX"), (3, "NINJASK")):
            self.evolve(me, slot)
            self.assertEqual(me.get(me.mon(slot), SPECIES), species["SPECIES_" + want])
        self.assertEqual(me.get(me.mon(2), ITEM), 0, "the Metal Coat is used up")
        self.assertEqual((me.count(), me.get(me.mon(5), SPECIES)), (6, species["SPECIES_SHEDINJA"]))
        me.close()

    def test_stopped_with_b(self):
        me = Player()
        me.set_party(me.make("STARLY", 20))
        me.open()
        me.pick("Evolve")
        me.pick_mon(0)
        for _ in range(400):
            if me.list_open():
                break
            me.game.press("b", 3, 9)
        self.assertEqual(me.get(me.mon(0), SPECIES), enum("species")["SPECIES_STARLY"])


class Edge(unittest.TestCase):
    def test_edge(self):
        """One point before the next level, and that is where it stays"""
        me = Player()
        me.set_party(me.make("TURTWIG", 9), me.make("STARLY", 100), me.make("SHINX", 9, IS_EGG=1),
                     me.make("SHINX", 9, HP=0, RULES_MARK=DEAD), me.make("SHINX", 9))
        same = [me.game.read(me.mon(n), MON) for n in (1, 2, 3)]
        me.open()
        me.pick("Edge")
        me.answer(True)
        me.through()
        self.assertEqual([me.game.read(me.mon(n), MON) for n in (1, 2, 3)], same)
        for slot in (0, 4):
            self.assertEqual(me.get(me.mon(slot), LEVEL), 9)
            self.assertEqual(me.game.call("Pokemon_GetLevel", me.mon(slot)), 9)
            me.set(me.mon(slot), EXP, me.get(me.mon(slot), EXP) + 1)
            self.assertEqual(me.game.call("Pokemon_GetLevel", me.mon(slot)), 10)
            me.set(me.mon(slot), EXP, me.get(me.mon(slot), EXP) - 1)
        me.pick("Edge")
        self.assertIn("Nobody", me.through())
        me.close()


class Tutor(unittest.TestCase):
    def test_teach(self):
        """For nothing, from anywhere. Afterwards the list is there again"""
        me = Player()
        me.set_party(me.make("CATERPIE", 9), me.make("CHIMCHAR", 9))
        me.store(3, me.make("CHIMCHAR", 9))
        me.open()
        me.pick("Moves")
        me.pick("Tutor")
        me.pick_mon(1)
        for place in (1, 6 + 3):
            me.wait_screen()
            for _ in range(60):
                if me.mons_open():
                    break
                me.game.press("a", 3, 27)
            mon = me.mon(1) if place == 1 else None
            moves = [me.get(mon, MOVE + n) if mon else me.get_boxed(3, MOVE + n) for n in range(4)]
            self.assertIn(enum("moves")["MOVE_MUD_SLAP"], moves)
            self.assertIn(place, me.places())
            if mon:
                me.pick_mon(6 + 3)
        me.close()


class Boxes(unittest.TestCase):
    """The list of Pokemon, and what is done with those in the boxes"""
    def with_boxes(self):
        me = Player()
        me.set_party(me.make("STARLY", 20), me.make("TAUROS", 20))
        for n, (name, level, values) in {0: ("STARLY", 20, {}), 2: ("STARLY", 20, {"RULES_MARK": DEAD}), 3: ("STARLY", 20, {"IS_EGG": 1}),
                                         29: ("NINCADA", 25, {}), 65: ("LUXRAY", 40, {}), 539: ("CATERPIE", 9, {})}.items():
            me.store(n, me.make(name, level, **values))
        return me

    def through_screen(self, me, button="a"):
        me.game.run(120)
        for _ in range(400):
            if me.mons_open():
                me.game.run(8)
                return
            me.game.press(button, 3, 13)
        raise TimeoutError("still there")

    def boxed_bytes(self, me, *left_out):
        return {n: me.game.read(me.boxed(n), BOX_MON) for n in range(540) if n not in left_out}

    def test_pages(self):
        me = self.with_boxes()
        memory = me.game.free_memory()
        me.open()
        me.pick("Evolve")
        me.wait_mons()
        seen = []
        for _ in range(6):
            seen.append((me.page(), me.places()))
            me.game.press("right", 3, 12)
        found = [0, 6, 6 + 29, 6 + 539]
        self.assertEqual(seen, [(0, found), (1, [0, 1]), (2, [6, 8, 9, 35]), (4, [6 + 65]), (19, [6 + 539]), (0, found)])
        me.game.press("left", 3, 12)
        self.assertEqual(me.page(), 0)
        self.assertEqual([c.rsplit("~", 1)[1] for c in me.choices()], ["STARAVIA", "STARAVIA", "NINJASK", "METAPOD"])
        me.game.press("select", 3, 12)          # closes only this list
        me.close()
        self.assertEqual(me.game.free_memory(), memory)

    def test_evolve(self):
        species = {k[8:]: v for k, v in enum("species").items()}
        me = self.with_boxes()
        same = self.boxed_bytes(me, 0, 29, 539)
        me.open()
        me.pick("Evolve")
        me.pick_mon(6, page=0)
        self.through_screen(me)
        self.assertEqual(me.get_boxed(0, SPECIES), species["STARAVIA"])
        self.assertEqual((me.page(), me.places()), (0, [0, 6 + 29, 6 + 539]), "back in the list, without that one")
        me.pick_mon(6 + 539, page=0)
        self.through_screen(me)
        me.pick_mon(6 + 29, page=0)
        self.through_screen(me)
        self.assertEqual([me.get_boxed(n, SPECIES) for n in (29, 539)], [species["NINJASK"], species["METAPOD"]])
        self.assertEqual((me.count(), me.get(me.mon(2), SPECIES)), (3, species["SHEDINJA"]))
        self.assertEqual((me.get(me.mon(0), SPECIES), me.places()), (species["STARLY"], [0]))
        for place in (6 + 2, 6 + 3):            # died, and an Egg
            me.pick_mon(place)
            self.assertIn("won't work", me.through())
        self.assertEqual(self.boxed_bytes(me, 0, 29, 539), same)
        me.close()
        want = self.boxed_bytes(me)
        me.start_again()
        self.assertTrue(self.boxed_bytes(me) == want, "it is in the save")

    def test_stopped_with_b(self):
        me = self.with_boxes()
        before = self.boxed_bytes(me)
        me.open()
        me.pick("Evolve")
        me.pick_mon(6, page=0)
        self.through_screen(me, "b")
        self.assertTrue(self.boxed_bytes(me) == before)
        self.assertEqual(me.places(), [0, 6, 6 + 29, 6 + 539])

    def test_relearn(self):
        me = self.with_boxes()
        same, before = self.boxed_bytes(me, 65), [me.get_boxed(65, MOVE + n) for n in range(4)]
        party = [me.game.read(me.mon(n), MON) for n in range(2)]
        me.open()
        me.pick("Moves")
        me.pick("Relearn")
        me.pick_mon(6 + 65)
        self.through_screen(me)
        self.assertEqual((me.page(), me.places()), (4, [6 + 65]), "back in the same box")
        after = [me.get_boxed(65, MOVE + n) for n in range(4)]
        self.assertEqual(sum(a != b for a, b in zip(after, before)), 1, (before, after))
        me.pick_mon(6 + 2)
        self.assertIn("won't work", me.through())
        self.assertEqual(self.boxed_bytes(me, 65), same)
        self.assertEqual([me.game.read(me.mon(n), MON) for n in range(2)], party)
        me.close()
        want = self.boxed_bytes(me)
        me.start_again()
        self.assertTrue(self.boxed_bytes(me) == want, "it is in the save")

    def test_happiness(self):
        """As the game would write it, and the list stays where it was"""
        me = self.with_boxes()
        want = self.boxed_bytes(me)
        me.game.w32(GUEST + 0xA00, 255)
        me.game.write(GUEST + 0xA10, want[29])
        me.game.call("BoxPokemon_SetValue", GUEST + 0xA10, FRIENDSHIP, GUEST + 0xA00)
        want[29] = me.game.read(GUEST + 0xA10, BOX_MON)
        me.open()
        me.pick("Max")
        me.pick_mon(6 + 29)
        self.assertIn("is as happy", me.through())
        me.wait_mons()
        self.assertEqual((me.page(), me.game.u16(variables()["picking"] + 8)), (2, 3))
        self.assertTrue(me.choices()[3].endswith("255/255"))
        for place in (6 + 2, 6 + 3):
            me.pick_mon(place)
            self.assertIn("won't work", me.through())
        self.assertTrue(self.boxed_bytes(me) == want)
        me.close()

    def test_full_boxes(self):
        me = Player()
        mon = me.make("CATERPIE", 20)
        for n in range(540):
            me.store(n, mon)
        me.set_party(*[mon] * 6)
        memory = me.game.free_memory()
        me.open()
        me.pick("Evolve")
        start = me.game.frames
        me.wait_mons()
        self.assertLess(me.game.frames - start, 600)
        self.assertEqual(me.places(), list(range(200)), "the rest are on the pages of their boxes")
        self.assertGreater(me.game.free_memory()[11], 0x8000)
        for _ in range(19):
            me.game.press("right", 3, 30)       # 30 levels to look up
        self.assertEqual((me.page(), me.places()), (19, list(range(516, 546))))
        me.close()
        self.assertEqual(me.game.free_memory(), memory)


class Vanilla(unittest.TestCase):
    """The rest of the game stays as it is"""

    def test_what_it_changes(self):
        lines = [x for x in LinkedPlatinum({"Vanilla.Menu": 1}).changes().splitlines() if "feature 6 changes" in x]
        self.assertEqual(len(lines), 7)
        self.assertEqual(LinkedPlatinum({"Vanilla.Menu": 0}).changes(), "")

    def play(self, settings):
        """Buttons at random, by the count of the game's own frames: with any of our
        features on, one of those takes longer now and then"""
        game = ready_to_travel(1, LinkedPlatinum(settings))
        game.remove_agent()
        r, keys = random.Random(5), []
        for _ in range(200):
            keys += [r.choice(("left", "right", "up", "down", "a", "b", "x", "y"))] * r.randrange(2, 20) + [0] * r.randrange(8)
        count = game.sym("gSystem") + 0x2C
        start, seen = game.u32(count), []
        while (now := game.u32(count) - start) < len(keys):
            game.frame(keys[now])
            if now % 50 == 0:
                seen.append((now, game.rng(), game.save_body(), game.location()))
        return seen

    def test_unused_it_changes_nothing(self):
        other = {"Vanilla.Multiplayer": 1}      # so that the core is there in both
        self.assertTrue(self.play({**other, "Vanilla.Menu": 1}) == self.play(other))

    def test_writes_stay_in_our_block(self):
        me = Player()
        me.game.record_writes()
        me.open()
        me.pick("Infinite")
        me.game.run(60)
        for w in me.game.writes():
            self.assertTrue(w.name == "" and w.feature != 6 or BLOCK <= w.addr < BLOCK_END, w)
        self.assertEqual(me.game.refused_writes, 0)


if __name__ == "__main__":
    unittest.main()
