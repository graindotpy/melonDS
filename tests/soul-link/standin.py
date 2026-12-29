"""A tiny DS program that stands in for Project PM, and the emulator running it.

The bridge finds the game through a table in main RAM that starts with two
magic numbers. This program has such a table, laid out the way the bridge reads
it, and counts frames where the game does. It contains no game code or data.
"""

import os
import queue
import re
import shutil
import struct
import subprocess
import tempfile
import threading
import time

CODE = 0x02000000
DISC = 0x02000100       # the table the bridge looks for
CTL = 0x02000200        # bridge control block
EXPORT = 0x02001000     # our battle block, and where the partner's goes
IMPORT = 0x02001200
PARTY_EXP = 0x02002000
PARTY_IMP = 0x02003000
PKT_EXP = 0x02004000
PKT_IMP = 0x02005000    # one per role
OW_EXP = 0x02007000     # overworld state (position and so on)
OW_IMP = 0x02007100     # one per role
WAIT = 0x02007400
SHIM = 0x02007500
BLK_N = 0x02008000      # everyone's battle block, one per role
PARTY_N = 0x0200A000    # everyone's party, one per role

BLK_SIZE = 256
PARTY_SIZE = 1416
PKT_SIZE = 512
OW_SIZE = 48

BEAT, STATUS, ROLE, MASK = CTL + 6, CTL + 7, CTL + 8, CTL + 9
IN_BATTLE, BATTLE_SHARED = EXPORT + 0x10, EXPORT + 0x1F
FRAMES = OW_EXP + 0x0C


def arm9_program():
    """Once a frame, count up in the two places the bridge watches."""
    code = [
        0xE59F002C,     #       ldr r0, =0x04000000
        0xE59F102C,     #       ldr r1, =EXPORT
        0xE59F202C,     #       ldr r2, =OW_EXP
        0xE3A03000,     #       mov r3, #0
        0xE1D040B6,     # loop: ldrh r4, [r0, #6]       (the current line)
        0xE35400C0,     #       cmp r4, #192
        0x1AFFFFFC,     #       bne loop
        0xE2833001,     #       add r3, r3, #1
        0xE5813000,     #       str r3, [r1]
        0xE582300C,     #       str r3, [r2, #12]
        0xE1D040B6,     # wait: ldrh r4, [r0, #6]
        0xE35400C0,     #       cmp r4, #192
        0xEA000002,     #       b next                  (over the constants)
        0x04000000, EXPORT, OW_EXP,
        0x0AFFFFF8,     # next: beq wait
        0xEAFFFFF1,     #       b loop
    ]
    image = bytearray(0x8000 + 0x2000 + 8 * PARTY_SIZE)
    struct.pack_into("<%dI" % len(code), image, 0, *code)

    disc = [0] * 32
    disc[0], disc[1] = 0xCAFE1234, 0x5678CAFE
    disc[2], disc[3] = EXPORT, IMPORT
    disc[4], disc[5] = PARTY_EXP, PARTY_IMP
    disc[9] = WAIT
    disc[12], disc[13] = PKT_EXP, PKT_IMP
    disc[14], disc[15] = OW_EXP, OW_IMP
    disc[16] = SHIM
    disc[20] = BLK_SIZE
    disc[25], disc[26] = BLK_N, PARTY_N
    disc[31] = CTL
    struct.pack_into("<32I", image, DISC - CODE, *disc)

    ctl = CTL - CODE
    struct.pack_into("<IBBBBBBHH", image, ctl, 0x42524731, 1, 0, 0, 0, 0, 0,
                     PARTY_SIZE, PKT_SIZE)
    return bytes(image)


def crc16(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def write_rom(path):
    arm9 = arm9_program()
    arm7 = struct.pack("<I", 0xEAFFFFFE)            # b .
    arm9_at = 0x200                                 # below the secure area, as homebrew has it
    arm7_at = (arm9_at + len(arm9) + 0x1FF) & ~0x1FF
    size = 1 << 17
    assert arm7_at + len(arm7) <= size
    rom = bytearray(size)
    rom[0x000:0x00C] = b"SOULLINKTEST"
    rom[0x00C:0x010] = b"####"                      # homebrew
    struct.pack_into("<4I", rom, 0x20, arm9_at, CODE, CODE, len(arm9))
    struct.pack_into("<4I", rom, 0x30, arm7_at, 0x02380000, 0x02380000, len(arm7))
    struct.pack_into("<2I", rom, 0x80, size, 0x200)
    rom[0x1E0:0x1E8] = b"PPM\1\0\0\1\0"            # the patcher's mark for soul link mode
    struct.pack_into("<H", rom, 0x15E, crc16(rom[:0x15E]))
    rom[arm9_at:arm9_at + len(arm9)] = arm9
    rom[arm7_at:arm7_at + len(arm7)] = arm7
    with open(path, "wb") as f:
        f.write(rom)


class Timeout(AssertionError):
    pass


def wait_for(what, check, timeout=15.0):
    """Poll until check() is truthy, and return that value."""
    end = time.monotonic() + timeout
    while True:
        value = check()
        if value:
            return value
        if time.monotonic() > end:
            raise Timeout("timed out after %gs waiting for: %s" % (timeout, what))
        time.sleep(0.05)


class Emulator:
    """One running copy of the emulator, with its own settings folder."""

    def __init__(self, name, config=""):
        self.name = name
        self.dir = tempfile.mkdtemp(prefix="soul-link-%s-" % name)
        self.rom = os.path.join(self.dir, "standin.nds")
        write_rom(self.rom)
        confdir = os.path.join(self.dir, "config", "melonDS")
        os.makedirs(confdir)
        with open(os.path.join(confdir, "melonDS.toml"), "w") as f:
            f.write("[Library]\nShowOnStartup = false\n" + config)
        env = dict(os.environ,
                   HOME=self.dir,
                   XDG_CONFIG_HOME=os.path.join(self.dir, "config"),
                   XDG_RUNTIME_DIR=self.dir,
                   QT_QPA_PLATFORM="offscreen",
                   SDL_VIDEODRIVER="dummy",
                   SDL_AUDIODRIVER="dummy")
        self.log = []
        self.replies = queue.Queue()
        self.proc = subprocess.Popen(
            [os.environ["SOUL_LINK_TESTAPP"], self.rom],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            cwd=self.dir, env=env, text=True, errors="replace", bufsize=1)
        threading.Thread(target=self._read, daemon=True).start()
        try:
            wait_for("%s to start the stand-in game" % name,
                     lambda: self.cmd("ping") == "active" and self.frames() > 5)
        except Exception:
            self.close()
            raise

    def _read(self):
        for line in self.proc.stdout:
            line = line.rstrip("\n")
            if line.startswith("@"):
                self.replies.put(line[1:])
            else:
                self.log.append(line)
        self.replies.put(None)

    def cmd(self, *args, timeout=20):
        assert self.proc.poll() is None, self.died()
        self.proc.stdin.write(" ".join(str(a) for a in args) + "\n")
        self.proc.stdin.flush()
        try:
            reply = self.replies.get(timeout=timeout)
        except queue.Empty:
            raise Timeout("%s: no reply to %r, so its window is stuck" % (self.name, args))
        assert reply is not None, self.died()
        assert not reply.startswith("ERR"), "%s: %r gave %s" % (self.name, args, reply)
        return reply

    def died(self):
        return "%s exited with %s. Last output:\n%s" % (
            self.name, self.proc.poll(), "\n".join(self.log[-25:]))

    def peek(self, addr, length):
        return bytes.fromhex(self.cmd("peek", "%x" % addr, length))

    def poke(self, addr, data):
        self.cmd("poke", "%x" % addr, data.hex())

    def u8(self, addr):
        return self.peek(addr, 1)[0]

    def frames(self):
        return struct.unpack("<I", self.peek(FRAMES, 4))[0]

    def fps(self, seconds=1.5):
        start, t = self.frames(), time.monotonic()
        time.sleep(seconds)
        return (self.frames() - start) / (time.monotonic() - t)

    def status(self):
        mode, peers, role, code, text, names = self.cmd("status").split("|")
        return {"mode": int(mode), "peers": int(peers), "role": int(role),
                "code": code, "text": text, "names": names.split(",")}

    def sees(self, role):
        """Whether this game is told that the given player is there."""
        return bool(self.u8(MASK) & (1 << (role - 1)))

    def close(self):
        if self.proc.poll() is None:
            self.proc.kill()
        self.proc.wait()
        self.proc.stdin.close()
        self.proc.stdout.close()
        shutil.rmtree(self.dir, ignore_errors=True)
