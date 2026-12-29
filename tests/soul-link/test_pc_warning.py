"""The warning about a linked pair that is split between a party and the PC, in
two real copies of the emulator.

Only what the warning looks at is there of the game, see
test/soul-link/pc_fakegame.h. The rules for when it warns are tested in
test/soul-link/pc_warning_test.cpp, without an emulator.
"""

import os
import subprocess
import tempfile
import time
import unittest

from standin import wait_for
from test_bridge import SoulLinkTest

RAM = 0x02000000
BUSY = 0x02290010           # not 0 while a menu or script is running

IN_HOSTS_PC = "Soul link: STARLY is in your PC, but its partner BIDOOF is in your friend's party."
IN_GUESTS_PARTY = "Soul link: BIDOOF is in your party, but its partner STARLY is in your friend's PC."


def messages(emu):
    return [line.split("SoulLinkPC: ", 1)[1] for line in emu.log if "SoulLinkPC: " in line]


class PCWarning(SoulLinkTest):
    @classmethod
    def setUpClass(cls):
        cls.images = {}
        with tempfile.TemporaryDirectory() as path:
            subprocess.run([os.environ["SOUL_LINK_PC_IMAGES"], path], check=True)
            for name in os.listdir(path):
                with open(os.path.join(path, name), "rb") as f:
                    cls.images[name] = f.read()

    def put(self, emu, boxed):
        """The player has used the PC, and this many are in there now."""
        image = self.images["%s-%d" % (emu.name.lower(), boxed)]
        old = getattr(emu, "image", None)
        if old:
            emu.poke(BUSY, b"\1\0\0\0")
            time.sleep(0.1)
        else:
            old = bytes(len(image))
        for at in range(0, len(image), 0x400):
            if image[at:at + 0x400] != old[at:at + 0x400]:
                emu.poke(RAM + at, image[at:at + 0x400])
        emu.poke(BUSY, bytes(4))
        emu.image = image

    def assertGameUnchanged(self, emu):
        for at in range(0, len(emu.image), 0x8000):
            want = emu.image[at:at + 0x8000]
            if any(want):
                self.assertEqual(emu.peek(RAM + at, len(want)), want, "%x" % (RAM + at))

    def play(self, *configs):
        host, guest = self.connect(*configs)
        self.put(host, 0)
        self.put(guest, 0)
        return host, guest

    def test_both_are_told(self):
        host, guest = self.play()
        time.sleep(12)
        self.assertEqual((messages(host), messages(guest)), ([], []))

        self.put(host, 1)
        wait_for("the host's warning", lambda: messages(host) == [IN_HOSTS_PC], 20)
        wait_for("the guest's warning", lambda: messages(guest) == [IN_GUESTS_PARTY], 5)
        self.assertGameUnchanged(host)
        self.assertGameUnchanged(guest)

        # Put right. A dropped link in between doesn't bring it back
        self.put(guest, 1)
        self.relay.cut_guests()
        wait_for("the drop to show", lambda: not guest.sees(1))
        self.wait_linked(host, guest)
        time.sleep(12)
        self.assertEqual((messages(host), messages(guest)), ([IN_HOSTS_PC], [IN_GUESTS_PARTY]))

        self.put(host, 3)
        wait_for("a warning about two pairs", lambda: len(messages(guest)) == 2, 20)
        self.assertEqual(messages(guest)[1],
                         "Soul link: 2 pairs are split: your KRICKETOT (party) and your friend's SHINX (PC), "
                         "your BUTTERFREE (party) and your friend's CHARMELEON (PC).")

    def test_waits_for_the_menu_and_a_pause(self):
        host, guest = self.play()
        guest.cmd("menukey")
        wait_for("the menu", lambda: guest.cmd("overlay") == "1")
        self.put(host, 1)
        wait_for("the host's warning", lambda: messages(host) == [IN_HOSTS_PC], 20)
        time.sleep(3)
        self.assertEqual(messages(guest), [])
        guest.cmd("menukey")
        wait_for("the guest's warning", lambda: messages(guest) == [IN_GUESTS_PARTY], 5)

        # A paused friend still has what they have
        self.put(host, 0)
        self.assertEqual(guest.cmd("action", "Pause"), "ok")
        time.sleep(3)
        self.put(host, 1)
        wait_for("the host's second warning", lambda: len(messages(host)) == 2, 20)

    def test_starts_over_with_a_new_link_or_game(self):
        host, guest = self.play()
        # The same two, but the other one opens the room, so their numbers change
        guest.cmd("leave")
        host.cmd("leave")
        wait_for("both to be alone", lambda: host.status()["mode"] == guest.status()["mode"] == 0)
        guest.cmd("host", self.relay.addr, "Guest")
        code = wait_for("a room code", lambda: guest.status()["code"])
        host.cmd("join", self.relay.addr, code, "Host")
        self.wait_linked(guest, host)
        self.put(host, 1)
        wait_for("the guest's warning", lambda: messages(guest) == [IN_GUESTS_PARTY], 20)
        wait_for("the host's warning", lambda: messages(host) == [IN_HOSTS_PC], 5)

        # Another look at the save tells it again, but not before it's loaded
        guest.cmd("open", guest.rom)
        time.sleep(12)
        self.assertEqual(messages(guest), [IN_GUESTS_PARTY])
        del guest.image
        self.put(guest, 0)
        wait_for("the warning again", lambda: messages(guest) == [IN_GUESTS_PARTY] * 2, 25)
        self.assertEqual(messages(host), [IN_HOSTS_PC])

    def test_can_be_turned_off(self):
        # By one player, here. The other still gets theirs
        host, guest = self.play("", "[SoulLink]\nWarnSplitPairs = false\n")
        self.put(host, 1)
        wait_for("the host's warning", lambda: messages(host) == [IN_HOSTS_PC], 20)
        time.sleep(5)
        self.assertEqual(messages(guest), [])


if __name__ == "__main__":
    unittest.main()
