"""Plays a DS game without a window, as fast as it goes. The same input always
gives the same result.

    ds = DS(rom)            # bytes
    ds.run(600)             # frames
    ds.press("a")
    ds.u32(0x021C07DC)      # reads the game's memory
"""

import ctypes
import os
import struct

LIB = os.environ.get("VANILLA_RUNNER", os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                    "../../build/tests/vanilla/libvanilla-runner.so"))
KEYS = {k: 1 << i for i, k in enumerate(["a", "b", "select", "start", "right", "left", "up", "down", "r", "l", "x", "y"])}
RAM = 0x02000000


def _load():
    lib = ctypes.CDLL(LIB)
    p, u, i, b = ctypes.c_void_p, ctypes.c_uint32, ctypes.c_int, ctypes.c_char_p
    for name, result, args in (
            ("ds_open", p, [b, u, b, u, i]), ("ds_close", None, [p]), ("ds_frame", None, [p, u, i, i]),
            ("ds_ram", p, [p]), ("ds_ram_size", u, [p]), ("ds_code_changed", None, [p, u, u]),
            ("ds_read", u, [p, u]), ("ds_reg", u, [p, i]), ("ds_save", u, [p, p, u]), ("ds_save_writes", u, [p]),
            ("ds_set_hour", None, [p, i]),
            ("ds_store_state", u, [p, ctypes.POINTER(p)]), ("ds_load_state", i, [p, b, u]), ("ds_screen", i, [p, p])):
        f = getattr(lib, name)
        f.restype, f.argtypes = result, args
    return lib


class DS:
    lib = None

    def __init__(self, rom, save=None, jit=True):
        DS.lib = DS.lib or _load()
        self.con = self.open(rom, save, jit)
        if not self.con:
            raise ValueError("not a DS game")
        size = self.lib.ds_ram_size(self.con)
        self.ram = memoryview((ctypes.c_uint8 * size).from_address(self.lib.ds_ram(self.con))).cast("B")
        self.mask = size - 1
        self.frames = 0
        self.after = []         # called with this after every frame

    # linked.py has other ones of these two
    def open(self, rom, save, jit):
        return self.lib.ds_open(rom, len(rom), save, len(save or b""), jit)

    def step(self, keys, x, y):
        self.lib.ds_frame(self.con, keys, x, y)

    def close(self):
        if self.con:
            self.lib.ds_close(self.con)
            self.con = self.ram = None

    # keys is a mask or names with spaces in between
    def frame(self, keys=0, touch=None):
        if isinstance(keys, str):
            keys = sum(KEYS[k] for k in keys.split())
        x, y = touch or (-1, -1)
        self.step(keys, x, y)
        self.frames += 1
        for f in self.after:
            f(self)

    def run(self, frames, keys=0, touch=None):
        for _ in range(frames):
            self.frame(keys, touch)

    def press(self, keys, hold=4, wait=12):
        self.run(hold, keys)
        self.run(wait)

    def tap(self, x, y, hold=4, wait=12):
        self.run(hold, touch=(x, y))
        self.run(wait)

    def until(self, what, condition, timeout, keys=0):
        for _ in range(timeout):
            if condition():
                return
            self.frame(keys)
        raise TimeoutError("%s didn't happen in %d frames" % (what, timeout))

    # Main memory
    def read(self, addr, size):
        at = addr & self.mask
        return bytes(self.ram[at:at + size])

    def write(self, addr, data):
        at = addr & self.mask
        self.ram[at:at + len(data)] = data
        self.lib.ds_code_changed(self.con, addr, len(data))

    def u8(self, addr): return self.ram[addr & self.mask]
    def u16(self, addr): return struct.unpack("<H", self.read(addr, 2))[0]
    def u32(self, addr): return struct.unpack("<I", self.read(addr, 4))[0]
    def w32(self, addr, value): self.write(addr, struct.pack("<I", value & 0xFFFFFFFF))

    def set_hour(self, hour):
        """On the DS's clock, which starts at noon"""
        self.lib.ds_set_hour(self.con, hour)

    def save_chip(self):
        size = self.lib.ds_save(self.con, None, 0)
        out = ctypes.create_string_buffer(size)
        self.lib.ds_save(self.con, out, size)
        return out.raw

    def store(self):
        out = ctypes.c_void_p()
        size = self.lib.ds_store_state(self.con, ctypes.byref(out))
        return ctypes.string_at(out, size)

    def load(self, state):
        if not self.lib.ds_load_state(self.con, state, len(state)):
            raise ValueError("bad state")

    def screenshot(self, path):
        from PIL import Image
        out = ctypes.create_string_buffer(256 * 384 * 4)
        if self.lib.ds_screen(self.con, out):
            Image.frombytes("RGB", (256, 384), out.raw, "raw", "BGRX").save(path)
