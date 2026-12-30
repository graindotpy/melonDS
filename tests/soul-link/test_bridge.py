"""Two real copies of the emulator, playing through a stand-in relay."""

import http.client
import json
import os
import socket
import struct
import time
import unittest

from relay import Relay
from standin import (
    BATTLE_SHARED, BLK_N, BLK_SIZE, EXPORT, IMPORT, IN_BATTLE, MASK, OW_EXP, OW_IMP,
    OW_SIZE, PARTY_EXP, PARTY_IMP, PARTY_N, PARTY_SIZE, PKT_EXP, PKT_IMP,
    PKT_SIZE, ROLE, STATUS, Emulator, wait_for)


def pattern(seed, size):
    return bytes((seed * 31 + i * 7 + (i >> 8)) & 0xFF for i in range(size))


class SoulLinkTest(unittest.TestCase):
    def setUp(self):
        self.relay = Relay()
        self.addCleanup(self.relay.close)

    def start(self, name, config=""):
        emu = Emulator(name, config)
        self.addCleanup(emu.close)
        return emu

    def open_room(self, host):
        host.cmd("host", self.relay.addr, host.name)
        return wait_for("a room code", lambda: host.status()["code"])

    def connect(self, config="", guest_config=None):
        host = self.start("Host", config)
        guest = self.start("Guest", config if guest_config is None else guest_config)
        code = self.open_room(host)
        guest.cmd("join", self.relay.addr, code, "Guest")
        self.wait_linked(host, guest)
        return host, guest

    def wait_linked(self, host, guest, timeout=25):
        wait_for("the host's game to see the guest", lambda: host.sees(2), timeout)
        wait_for("the guest's game to see the host", lambda: guest.sees(1), timeout)

    def assertStaysLinked(self, host, guest, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.assertTrue(host.sees(2), "the host's game lost the guest")
            self.assertTrue(guest.sees(1), "the guest's game lost the host")
            time.sleep(0.25)


class Connecting(SoulLinkTest):
    def test_join_by_room_code(self):
        host, guest = self.connect()
        self.assertEqual((host.u8(ROLE), guest.u8(ROLE)), (1, 2))
        self.assertEqual((host.u8(STATUS), guest.u8(STATUS)), (2, 2))
        for emu in (host, guest):
            wait_for("both names in %s's list" % emu.name,
                     lambda: emu.status()["names"][:2] == ["Host", "Guest"])

    def test_wrong_room_code(self):
        guest = self.start("Guest")
        guest.cmd("join", self.relay.addr, "NOPE1", "Guest")
        wait_for("the reason", lambda: "no room" in guest.status()["text"])

    def test_alone_in_a_room(self):
        host = self.start("Host")
        self.open_room(host)
        time.sleep(1)
        self.assertEqual(host.u8(STATUS), 1)
        self.assertEqual(host.u8(MASK), 0)

    def test_leaving(self):
        host, guest = self.connect()
        guest.cmd("leave")
        wait_for("the host to notice", lambda: not host.sees(2))
        self.assertEqual(guest.status()["mode"], 0)

    def test_menu_entries_the_guide_names(self):
        host = self.start("Host")
        for text in ("Host Online Game...", "Join Online Game...", "Pause", "Open ROM..."):
            self.assertEqual(host.cmd("hasaction", text), "1", text)


class Exchanging(SoulLinkTest):
    def test_party_battle_block_position_and_messages(self):
        host, guest = self.connect()
        for emu, other, role in ((host, guest, 1), (guest, host, 2)):
            party = pattern(role, PARTY_SIZE)
            packet = pattern(role + 10, PKT_SIZE)
            emu.poke(PARTY_EXP, party)
            emu.poke(PKT_EXP, packet)
            # past the frame counters, and the fields the bridge reads itself
            emu.poke(EXPORT + 0x20, pattern(role + 20, BLK_SIZE - 0x20))
            emu.poke(OW_EXP + 0x20, pattern(role + 30, OW_SIZE - 0x20))

            wait_for("%s's party" % emu.name,
                     lambda: other.peek(PARTY_IMP, PARTY_SIZE) == party)
            self.assertEqual(other.peek(PARTY_N + (role - 1) * PARTY_SIZE, PARTY_SIZE), party)
            wait_for("%s's message" % emu.name,
                     lambda: other.peek(PKT_IMP + (role - 1) * PKT_SIZE, PKT_SIZE) == packet)
            want = pattern(role + 20, BLK_SIZE - 0x20)
            wait_for("%s's battle block" % emu.name,
                     lambda: other.peek(IMPORT + 0x20, BLK_SIZE - 0x20) == want)
            self.assertEqual(
                other.peek(BLK_N + (role - 1) * BLK_SIZE + 0x20, BLK_SIZE - 0x20), want)
            want = pattern(role + 30, OW_SIZE - 0x20)
            wait_for("%s's position" % emu.name,
                     lambda: other.peek(OW_IMP + (role - 1) * OW_SIZE + 0x20,
                                        OW_SIZE - 0x20) == want)

    def test_party_changes_keep_arriving(self):
        host, guest = self.connect()
        for i in range(20):
            party = pattern(i + 1, PARTY_SIZE)
            guest.poke(PARTY_EXP, party)
            wait_for("change %d" % i,
                     lambda: host.peek(PARTY_N + PARTY_SIZE, PARTY_SIZE) == party)


class StayingConnected(SoulLinkTest):
    MENU_SECONDS = float(os.environ.get("SOUL_LINK_MENU_SECONDS", 8))

    def test_reconnects_after_a_drop(self):
        host, guest = self.connect()
        self.relay.cut_guests()
        party = pattern(9, PARTY_SIZE)
        host.poke(PARTY_EXP, party)
        wait_for("the drop to show", lambda: not guest.sees(1))
        self.wait_linked(host, guest)
        wait_for("the party that changed meanwhile",
                 lambda: guest.peek(PARTY_IMP, PARTY_SIZE) == party)
        self.assertEqual(guest.u8(ROLE), 2)

    def test_fast_forward(self):
        host, guest = self.connect()
        host.cmd("fastforward", 1)
        self.assertGreater(host.fps(), 90)
        party = pattern(3, PARTY_SIZE)
        guest.poke(PARTY_EXP, party)
        wait_for("the guest's party during fast forward",
                 lambda: host.peek(PARTY_IMP, PARTY_SIZE) == party)
        host.cmd("fastforward", 0)
        self.assertStaysLinked(host, guest, 2)

    def test_shared_battle_runs_at_normal_speed(self):
        host, guest = self.connect()
        host.cmd("fastforward", 1)
        self.assertGreater(host.fps(), 90)
        host.poke(IN_BATTLE, b"\1")
        host.poke(BATTLE_SHARED, b"\1")
        time.sleep(0.5)
        self.assertLess(host.fps(), 75)
        host.poke(BATTLE_SHARED, b"\0")     # still in the same battle
        self.assertLess(host.fps(), 75)
        host.poke(IN_BATTLE, b"\0")
        time.sleep(0.5)
        self.assertGreater(host.fps(), 90)

    def test_own_battle_can_be_fast(self):
        host, _ = self.connect()
        host.cmd("fastforward", 1)
        host.poke(IN_BATTLE, b"\1")
        time.sleep(0.5)
        self.assertGreater(host.fps(), 90)

    def test_menu_does_not_drop_the_friend(self):
        host, guest = self.connect()
        host.cmd("menukey")
        wait_for("the menu", lambda: host.cmd("overlay") == "1")
        self.assertStaysLinked(host, guest, self.MENU_SECONDS)
        host.cmd("menukey")
        self.assertStaysLinked(host, guest, 2)

    def test_link_returns_after_a_pause(self):
        host, guest = self.connect()
        host.cmd("action", "Pause")
        wait_for("the pause", lambda: host.cmd("running") == "0")
        party = pattern(4, PARTY_SIZE)
        guest.poke(PARTY_EXP, party)
        time.sleep(5)
        host.cmd("action", "Pause")
        self.wait_linked(host, guest)
        wait_for("the party that changed during the pause",
                 lambda: host.peek(PARTY_IMP, PARTY_SIZE) == party)

    def shown(self, emu, text):
        """Whether the player got an on-screen message with this text."""
        return any("[BR] shown: " in line and text in line for line in emu.log)

    def test_pausing_does_not_drop_the_friend(self):
        host, guest = self.connect()
        guest.cmd("action", "Pause")
        wait_for("the pause", lambda: guest.cmd("running") == "0")
        self.assertStaysLinked(host, guest, self.MENU_SECONDS)
        party = pattern(6, PARTY_SIZE)
        host.poke(PARTY_EXP, party)
        wait_for("a party during the pause",
                 lambda: guest.peek(PARTY_IMP, PARTY_SIZE) == party)

    def test_room_code_while_paused(self):
        host = self.start("Host")
        host.cmd("action", "Pause")
        wait_for("the pause", lambda: host.cmd("running") == "0")
        self.open_room(host)

    def test_room_opened_before_the_game(self):
        host, guest = self.start("Host"), self.start("Guest")
        host.cmd("action", "Stop")
        wait_for("the stop", lambda: host.cmd("ping") == "idle")
        code = self.open_room(host)
        guest.cmd("join", self.relay.addr, code, "Guest")
        wait_for("the names", lambda: host.status()["names"][1] == "Guest")
        self.assertFalse(guest.sees(1))
        host.cmd("open", host.rom)
        self.wait_linked(host, guest)

    def test_leaving_tells_the_game(self):
        host, guest = self.connect()
        guest.cmd("leave")
        wait_for("the game to be told", lambda: guest.u8(STATUS) == 0 and guest.u8(MASK) == 0)
        # and the way back in
        guest.cmd("join", self.relay.addr, host.status()["code"], "Guest")
        self.wait_linked(host, guest)
        self.assertEqual(guest.u8(ROLE), 2)

    def test_a_new_room_code_reaches_the_friend(self):
        host, guest = self.connect()
        old = host.status()["code"]
        self.relay.cut_host_room()
        code = wait_for("a new code", lambda: host.status()["code"] not in ("", old)
                        and host.status()["code"], 20)
        self.assertTrue(self.shown(host, "New room code: " + code))
        wait_for("the friend to have it", lambda: guest.status()["code"] == code)
        self.assertStaysLinked(host, guest, 1)
        self.relay.cut_guests()
        wait_for("the drop to show", lambda: not guest.sees(1))
        self.wait_linked(host, guest)

    def test_friend_is_told_when_the_room_closes(self):
        host, guest = self.connect()
        old = host.status()["code"]
        self.relay.cut_host_room()
        self.relay.cut_guests()
        wait_for("the reason", lambda: "new room code" in guest.status()["text"], 25)
        self.assertEqual(guest.status()["mode"], 0)
        self.assertTrue(self.shown(guest, "ask the host for the new room code"))
        code = wait_for("a new code", lambda: host.status()["code"] not in ("", old)
                        and host.status()["code"], 20)
        guest.cmd("join", self.relay.addr, code, "Guest")
        self.wait_linked(host, guest)

    def test_drops_and_returns_are_shown(self):
        host, guest = self.connect()
        self.assertTrue(self.shown(host, "Guest joined"))
        self.assertTrue(self.shown(guest, "Connected to Host"))
        self.relay.cut_guests()
        wait_for("the host's message", lambda: self.shown(host, "Guest disconnected"))
        wait_for("the guest's message", lambda: self.shown(guest, "Lost the connection"))

    def test_same_role_after_a_silent_drop(self):
        host, guest = self.connect()
        self.relay.cut_guest_silently()
        wait_for("the drop to show", lambda: not guest.sees(1))
        wait_for("the guest to be back", lambda: guest.sees(1), 40)
        self.assertEqual(guest.u8(ROLE), 2)

    def test_party_returns_after_a_quick_reset(self):
        host, guest = self.connect()
        party = pattern(5, PARTY_SIZE)
        host.poke(PARTY_EXP, party)
        wait_for("the host's party", lambda: guest.peek(PARTY_IMP, PARTY_SIZE) == party)
        guest.cmd("action", "Reset")
        wait_for("the reset", lambda: guest.peek(PARTY_IMP, PARTY_SIZE) != party)
        wait_for("the host's party again",
                 lambda: guest.peek(PARTY_IMP, PARTY_SIZE) == party, 8)


class Lan(SoulLinkTest):
    """The link that goes with a LAN lobby, without the lobby itself."""

    def test_join_leave_and_return(self):
        host, guest = self.start("Host"), self.start("Guest")
        guest.cmd("lanjoin")            # nobody there yet: it keeps trying
        time.sleep(1)
        host.cmd("lanhost")
        self.wait_linked(host, guest)
        party = pattern(7, PARTY_SIZE)
        host.poke(PARTY_EXP, party)
        wait_for("the host's party", lambda: guest.peek(PARTY_IMP, PARTY_SIZE) == party)

        guest.cmd("lanstop")
        wait_for("the host to notice", lambda: not host.sees(2))
        guest.cmd("lanjoin")
        self.wait_linked(host, guest)
        self.assertEqual(guest.u8(ROLE), 2)

        host.cmd("lanstop")
        wait_for("the guest to notice", lambda: not guest.sees(1))
        host.cmd("lanhost")
        self.wait_linked(host, guest)

    def test_online_game_outlives_the_lobby(self):
        host, guest = self.connect()
        host.cmd("lanstop")
        self.assertStaysLinked(host, guest, 2)


class OnlineWindow(SoulLinkTest):
    """The Online Game window stays open next to the running game."""
    A, SELECT, START, RIGHT = 0, 2, 3, 4
    PAD = "[Instance0]\n[Instance0.Joystick]\n" + "".join(
        "%s = %d\n" % (name, i) for i, name in enumerate(
            "A B Select Start Right Left Up Down R L X Y".split()))
    WINDOW = "Online game window"

    def press(self, emu, *buttons):
        for down in (1, 0):
            for button in buttons:
                emu.cmd("pad", button, down)
            time.sleep(0.15)

    def test_controller_plays_the_game_next_to_it(self):
        _, guest = self.connect(self.PAD)
        wait_for("the menu to follow", lambda: guest.cmd("action", self.WINDOW) == "ok")
        wait_for("the window", lambda: "Online Game" in guest.cmd("windows"))

        guest.cmd("activate", "Online Game")        # the player clicked it
        wait_for("the focus", lambda: guest.cmd("active") == "Online Game")
        self.press(guest, self.RIGHT)
        self.press(guest, self.A)
        time.sleep(0.5)
        # "Leave online game" would ask first, in a window of the same name
        self.assertEqual(guest.cmd("windows").count("Online Game"), 1)
        self.assertEqual(guest.status()["mode"], 2)

        guest.cmd("pad", self.A, 1)
        wait_for("the game to get the button", lambda: guest.cmd("gameinput") == "1")
        guest.cmd("pad", self.A, 0)

        self.press(guest, self.SELECT, self.START)
        wait_for("the menu", lambda: guest.cmd("overlay") == "1")

    def test_hide_and_show_from_the_menu(self):
        host = self.start("Host")
        self.assertEqual(host.cmd("action", self.WINDOW), "disabled")
        self.open_room(host)
        for shown in (True, False, True):
            wait_for("the menu to follow", lambda: host.cmd("action", self.WINDOW) == "ok")
            self.assertEqual("Online Game" in host.cmd("windows"), shown)
            time.sleep(0.6)

    def test_leave_from_the_menu(self):
        host = self.start("Host")
        self.open_room(host)
        wait_for("the menu to follow", lambda: host.cmd("action", "Leave online game") == "ok")
        wait_for("the end", lambda: host.status()["mode"] == 0)
        wait_for("hosting to be offered again",
                 lambda: host.cmd("enabled", "Host Online Game...") == "1")


class TrackerWindow(SoulLinkTest):
    """The soul link tracker is a window of its own, that only looks."""
    WINDOW, TITLE = "Soul link tracker", "Soul Link Tracker"
    PAD, press = OnlineWindow.PAD, OnlineWindow.press
    A, SELECT, START = 0, 2, 3

    def test_controller_plays_the_game_next_to_it(self):
        emu = self.start("Host", self.PAD)
        self.assertEqual(emu.cmd("action", self.WINDOW), "ok")
        emu.cmd("activate", self.TITLE)
        wait_for("the focus", lambda: emu.cmd("active") == self.TITLE)
        emu.cmd("pad", self.A, 1)
        wait_for("the game to get the button", lambda: emu.cmd("gameinput") == "1")
        emu.cmd("pad", self.A, 0)
        self.press(emu, self.SELECT, self.START)
        wait_for("the menu", lambda: emu.cmd("overlay") == "1")

    def test_open_and_close(self):
        emu = self.start("Host")
        for shown in (True, False, True):
            self.assertEqual(emu.cmd("action", self.WINDOW), "ok")
            self.assertEqual(self.TITLE in emu.cmd("windows"), shown)
        # its own X counts for the menu, too, and leaves the game alone
        emu.cmd("closewindow", self.TITLE)
        self.assertNotIn(self.TITLE, emu.cmd("windows"))
        self.assertEqual(emu.cmd("running"), "1")
        self.assertEqual(emu.cmd("action", self.WINDOW), "ok")
        self.assertIn(self.TITLE, emu.cmd("windows"))

    def test_it_goes_and_comes_back_with_the_emulator(self):
        """Closing the game's window ends melonDS, and the tracker is back the next time"""
        emu = self.start("Host")
        emu.cmd("action", self.WINDOW)
        emu.cmd("closegame")
        wait_for("the end", lambda: emu.proc.poll() is not None)
        self.assertEqual(emu.proc.returncode, 0)
        with open(os.path.join(emu.dir, "config", "melonDS", "melonDS.toml")) as f:
            config = f.read()
        self.assertIn("TrackerOpen = true", config)
        again = self.start("Host", config[config.index("[Instance0"):])
        wait_for("the tracker", lambda: self.TITLE in again.cmd("windows"))


class LocalDataServer(SoulLinkTest):
    """What tools on the same computer get to know about the soul link. The pairs
    themselves need the real game: tests/vanilla/test_tracker.py"""

    def ask(self, path, **headers):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
        self.addCleanup(connection.close)
        connection.request("GET", path, headers=headers)
        return connection.getresponse()

    def test_soul_link(self):
        with socket.create_server(("127.0.0.1", 0)) as s:
            self.port = s.getsockname()[1]
        emu = self.start("Host", "[LocalAPI]\nEnabled = true\nPort = %d\nAllowedOrigins = \"https://tracker.example\"\n" % self.port)
        self.assertGreaterEqual(json.load(self.ask("/status"))["api"], 4)
        reply = self.ask("/soul-link", Origin="https://tracker.example")
        self.assertEqual((reply.status, reply.headers["Content-Type"]), (200, "application/json"))
        self.assertEqual(reply.headers["Access-Control-Allow-Origin"], "https://tracker.example")
        self.assertEqual(json.load(reply), {"playing": False})      # not a game that has the rules
        self.assertEqual(self.ask("/soul-link", Origin="https://other.example").status, 403)
        self.assertEqual(self.ask("/soul-link", Host="other.example").status, 403)
        emu.cmd("action", "Pause")
        self.assertEqual(json.load(self.ask("/soul-link")), {"playing": False})


class BadData(SoulLinkTest):
    """Someone else's data must never crash or confuse the emulator."""

    def join_raw(self, code):
        s = socket.create_connection(self.relay.server.getsockname(), timeout=10)
        self.addCleanup(s.close)
        s.sendall(b"PMRELAY1 JOIN %s 2 Raw\n" % code.encode())
        reply = b""
        while not reply.endswith(b"OK\n"):
            data = s.recv(1)
            self.assertTrue(data, "the relay closed the connection")
            reply += data
        return s

    @staticmethod
    def frame(payload):
        return struct.pack("<H", len(payload)) + payload

    def test_junk_frames(self):
        host = self.start("Host")
        code = self.open_room(host)
        before = host.peek(PARTY_N, 8 * PARTY_SIZE)
        s = self.join_raw(code)
        for tag in (0, 1, 2, 3, 4, 0x80, 0xFC, 0xFD, 0xFE, 0xFF):
            for role in (0, 1, 3, 8, 9, 255):       # any but 2, which is ours
                for size in (0, 1, BLK_SIZE, PARTY_SIZE, 0xFFFF):
                    s.sendall(self.frame(struct.pack("<BBH", tag, role, size)
                                         + b"\xEE" * min(size, 1500)))
        s.sendall(self.frame(b"\xFE\x02\0\0\xFF" + b"A" * 60))      # name too long
        s.sendall(self.frame(b"\1"))
        s.sendall(self.frame(b"\2\2" + struct.pack("<H", PARTY_SIZE) + b"\xEE" * 9))
        time.sleep(1)
        self.assertGreater(host.fps(), 40, host.log[-5:])
        self.assertEqual(host.peek(PARTY_N, 8 * PARTY_SIZE), before)
        self.assertEqual(host.u8(ROLE), 1)

    def test_oversized_frame_drops_only_that_player(self):
        host = self.start("Host")
        code = self.open_room(host)
        s = self.join_raw(code)
        wait_for("the link", lambda: host.status()["peers"] == 1)
        s.sendall(b"\xFF\xFF" + b"\xEE" * 4000)
        wait_for("the host to drop it", lambda: host.status()["peers"] == 0)
        guest = self.start("Guest")
        guest.cmd("join", self.relay.addr, code, "Guest")
        self.wait_linked(host, guest)

    def test_name_with_control_characters(self):
        host = self.start("Host")
        s = self.join_raw(self.open_room(host))
        s.sendall(self.frame(b"\xFE\x02\0\0\x05a\x01\x1Bb\x7F"))
        wait_for("the name", lambda: host.status()["names"][1] == "a??b?")


if __name__ == "__main__":
    unittest.main()
