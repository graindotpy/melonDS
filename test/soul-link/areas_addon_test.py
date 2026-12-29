#!/usr/bin/env python3
"""Tests SoulLinkAreas against the soul link add-on's real compiled code.

Runs the add-on's code for two linked players in a CPU emulator, with small
stand-ins for the game functions it calls, and the C++ class compiled from
this repository. No ROM is needed, only a checkout of the add-on patcher:

    pip install unicorn
    python3 test/soul-link/areas_addon_test.py <ProjectPM-Addon-Patcher>/payloads/soullocke_en_047.json
"""
import ctypes
import json
import mmap
import os
import random
import struct
import subprocess
import sys
import tempfile
import zlib

from unicorn import UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB, UC_PROT_ALL, Uc
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1,
                               UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP)

SHIM = r'''
#include <cstdio>
#include "SoulLinkAreas.h"
struct File : SoulLinkAreas::Storage {
    std::string Path;
    ReadResult Read(std::string& t) override {
        FILE* f = fopen(Path.c_str(), "rb"); if (!f) return ReadResult::Missing;
        char b[65536]; t.assign(b, fread(b, 1, sizeof b, f)); fclose(f); return ReadResult::Ok; }
    bool Write(const std::string& t) override {
        FILE* f = fopen(Path.c_str(), "wb"); if (!f) return false;
        fwrite(t.data(), 1, t.size(), f); fclose(f); return true; }
};
struct Inst { SoulLinkAreas A; File F; };
extern "C" {
Inst* sl_new(const char* p) { Inst* i = new Inst; i->F.Path = p; return i; }
void sl_free(Inst* i) { delete i; }
int sl_frame(Inst* i, uint8_t* ram, const uint8_t* save, uint32_t len) {
    return (int)i->A.Frame(ram, 0x3FFFFF, save, len, i->F); }
}
'''

RAM = 0x02000000
RAM_SIZE = 0x400000
ORIGIN = 0x023DD240
OWN_DEAD, PARTNER_DEAD = 0x023DDF10, 0x023DDF22
BALL_ALLOWED = 0x023DDF04

# Made-up places for the game's own data. Only the add-on's code is real.
BOXES, PARTY, VARS, BAG = 0x02300000, 0x02320000, 0x02330000, 0x02331000
SAVED = ((BOXES, 0x13000), (PARTY, 0x600), (VARS, 0x800), (BAG, 0x800))
SAVE_DATA = 0x02360000     # its block with the trainer starts at +0x14
BATTLE, ENCOUNTER, RETURN = 0x02332000, 0x02350000, 0x02000F00
MAILBOX, EXPORT, IMPORT, CONTROL, IMPORT_ALL = 0x0229E768, 0x022B0000, 0x022B1000, 0x0229D3C0, 0x022A1360
MON, BOX_MON, BLOCK = 236, 136, 0xCC

DEFEATED, CAUGHT, FLED = 1, 4, 5


class Player:
    """One console: RAM, save chip, and the add-on running on it."""

    def __init__(self, lib, code, role, record):
        self.lib, self.code, self.role, self.record = lib, code, role, record
        self.chip = (ctypes.c_uint8 * 0x80000)(*([0xFF] * 0x80000))
        self.stored = {}        # what each of the chip's two copies stands for
        self.counter = 0
        self.areas = None
        self.boot()
        self.w(BAG + 0x6BC, struct.pack('<HH', 4, 10))  # some Poke Balls

    def boot(self):
        if self.areas:
            self.lib.sl_free(self.areas)
        self.areas = self.lib.sl_new(self.record.encode()) if self.record else None
        self.mem = mmap.mmap(-1, RAM_SIZE)
        self.ram = (ctypes.c_uint8 * RAM_SIZE).from_buffer(self.mem)
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        self.uc.mem_map_ptr(RAM, RAM_SIZE, UC_PROT_ALL, ctypes.addressof(self.ram))

        self.w(ORIGIN, self.code)
        self.w(0x021CFF94, struct.pack('<I', SAVE_DATA))
        if self.counter:
            for (addr, _), data in zip(SAVED, self.stored[self.counter & 1]):
                self.w(addr, data)
            self.w(SAVE_DATA + 0x14, bytes(self.chip[self.copy():self.copy() + 0xCF2C]))
        for i, v in {0: 0xCAFE1234, 1: 0x5678CAFE, 2: EXPORT, 3: IMPORT}.items():
            self.w(MAILBOX + 4 * i, struct.pack('<I', v))
        self.w(CONTROL, struct.pack('<I', 0x42524731))
        self.w(CONTROL + 8, bytes([self.role]))

        stubs = {
            0x02025294: lambda a: SAVE_DATA,                        # SaveData_Ptr
            0x02025038: lambda a: BOXES,                        # SaveData_GetPCBoxes
            0x020252BC: lambda a: PARTY,                        # SaveData_SaveTable
            0x02053EA0: lambda a: VARS,                         # SaveData_GetVarsFlags
            0x02083E50: lambda a: BAG,                          # SaveData_GetBag
            0x020804F0: lambda a: self.party_count(),           # Party_GetCurrentCount
            0x020804F4: lambda a: a[0] + 8 + a[1] * MON,        # Party_GetPokemonBySlotIndex
            0x02080478: lambda a: self.party_remove(a[1]),      # Party_RemovePokemonBySlotIndex
            0x02079BC8: self.mon_value, 0x02079CC8: self.mon_value,
            0x0207FC38: self.box_store, 0x0207FD00: self.box_clear,
            0x02080614: lambda a: self.w(a[1], self.r(a[0], 0x594)),    # Party_Copy
            0x02292C18: lambda a: 0,                            # main loop work
        }
        self.w(RETURN, b'\xfe\xe7')
        for addr, fn in stubs.items():
            self.w(addr, b'\x70\x47')
            self.uc.hook_add(UC_HOOK_CODE, self.stub, fn, addr, addr)

    def r(self, addr, n):
        return bytes(self.mem[addr - RAM:addr - RAM + n])

    def w(self, addr, data):
        self.mem[addr - RAM:addr - RAM + len(data)] = data

    def stub(self, uc, addr, size, fn):
        args = [uc.reg_read(x) for x in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)]
        uc.reg_write(UC_ARM_REG_R0, (fn(args) or 0) & 0xFFFFFFFF)

    def call(self, fn, *args):
        for reg, v in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
            self.uc.reg_write(reg, v)
        self.uc.reg_write(UC_ARM_REG_SP, 0x02380000)
        self.uc.reg_write(UC_ARM_REG_LR, RETURN | 1)
        self.uc.emu_start(fn | 1, RETURN, count=50_000_000)
        assert self.uc.reg_read(UC_ARM_REG_PC) == RETURN

    # Stand-in Pokemon: id u32, species u32, met area u16, HP u16
    def party_count(self):
        return struct.unpack('<I', self.r(PARTY + 4, 4))[0]

    def party_remove(self, slot):
        data = bytearray(self.r(PARTY + 8, 6 * MON))
        del data[slot * MON:(slot + 1) * MON]
        self.w(PARTY + 8, bytes(data) + bytes(MON))
        self.w(PARTY + 4, struct.pack('<I', self.party_count() - 1))

    def mon_value(self, a):
        _, species, met, hp = struct.unpack('<IIHH', self.r(a[0], 12))
        return {5: species, 76: 0, 153: met, 163: hp}[a[1]]

    def box_store(self, a):
        for slot in range(30):
            p = a[0] + 4 + (a[1] * 30 + slot) * BOX_MON
            if self.r(p, 8) == bytes(8):
                self.w(p, self.r(a[2], BOX_MON))
                return 1
        return 0

    def box_clear(self, a):
        self.w(a[0] + 4 + (a[1] * 30 + a[2]) * BOX_MON, bytes(BOX_MON))

    def give(self, area):
        mon = struct.pack('<IIHH', 0x1000 + area, 25, area, 20)
        n = self.party_count()
        if n < 6:
            self.w(PARTY + 8 + n * MON, mon)
            self.w(PARTY + 4, struct.pack('<I', n + 1))
        else:
            for slot in range(14 * 30):
                p = BOXES + 4 + slot * BOX_MON
                if self.r(p, 8) == bytes(8):
                    self.w(p, mon)
                    return

    def party(self):
        return [struct.unpack('<H', self.r(PARTY + 8 + i * MON + 8, 2))[0] for i in range(self.party_count())]

    def boxed(self, first, last):
        mons = (self.r(BOXES + 4 + i * BOX_MON, 12) for i in range(first * 30, last * 30))
        return sorted(struct.unpack('<H', m[8:10])[0] for m in mons if m[:4] != bytes(4))

    # What a player does
    def tick(self):
        self.call(0x023DD804)
        if self.areas:
            return self.lib.sl_frame(self.areas, self.ram, self.chip, len(self.chip))
        return 0

    def battle(self, area, result):
        """Walks into a wild battle. Returns whether a ball could be thrown."""
        self.w(BATTLE, bytes(0x300))
        self.w(BATTLE + 0x178, struct.pack('<I', area))
        self.w(ENCOUNTER, bytes(0x100))
        self.call(0x023DDB18, area, BATTLE, SAVE_DATA)
        ball = self.r(BALL_ALLOWED, 1)[0] == 1
        self.call(0x023DDC00, ENCOUNTER, BATTLE)
        if result == CAUGHT and not ball:
            result = FLED
        if result == CAUGHT:
            self.give(area)
        self.w(BATTLE + 0x14, struct.pack('<I', result))
        self.call(0x023DDD5C, PARTY, BATTLE)
        return ball

    def faint(self, slot):
        self.w(PARTY + 8 + slot * MON + 10, bytes(2))

    def copy(self):
        return (self.counter & 1) * 0x40000

    def save(self, cut_short=False):
        """Saves like the game does: footer in memory, then the block to the
        chip, footer last. A save that is cut short is not used by the game."""
        before = self.counter
        self.counter += 1
        data = [self.r(a, n) for a, n in SAVED]
        base = SAVE_DATA + 0x14
        self.w(base + 0x78, struct.pack('<I', 0xABCD0000 + self.role))
        checksum = zlib.crc32(b''.join(data)) & 0xFFFF
        self.w(base + 0xCF18, struct.pack('<IIIIBxH', 1, self.counter, 0xCF2C, 0x20060623, 0, checksum))
        self.tick()
        block = self.r(base, 0xCF2C)
        for end in (0xCF18, 0xCF2C):
            self.chip[self.copy():self.copy() + end] = block[:end]
            self.tick()
        if cut_short:
            for _ in range(20):
                self.tick()
            self.counter = before
        else:
            self.stored[self.counter & 1] = data

    def backup(self):
        return bytes(self.chip), dict(self.stored), self.counter

    def load(self, backup):
        ctypes.memmove(self.chip, backup[0], len(self.chip))
        self.stored, self.counter = dict(backup[1]), backup[2]
        self.boot()

    def bits(self, addr):
        b = self.r(addr, 18)
        return [i for i in range(144) if b[i >> 3] >> (i & 7) & 1]

    def state(self):
        return {'dead': sorted(set(self.bits(OWN_DEAD)) | set(self.bits(PARTNER_DEAD))),
                'party': self.party(), 'boxes': self.boxed(0, 14), 'graveyard': self.boxed(14, 18)}


def link(a, b, frames=40):
    for _ in range(frames):
        a.tick()
        b.tick()
        ea, eb = a.r(EXPORT, BLOCK), b.r(EXPORT, BLOCK)
        b.w(IMPORT_ALL + (a.role - 1) * BLOCK, ea)
        a.w(IMPORT_ALL + (b.role - 1) * BLOCK, eb)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    source = os.path.join(here, '..', '..', 'src', 'frontend', 'qt_sdl')
    with open(sys.argv[1], encoding='utf-8') as f:
        payload = json.load(f)
    assert payload['origin'] == ORIGIN
    code = bytes.fromhex(payload['payload_hex'])
    tmp = tempfile.TemporaryDirectory()
    shim = os.path.join(tmp.name, 'shim')
    with open(shim + '.cpp', 'w') as f:
        f.write(SHIM)
    subprocess.check_call(['g++', '-std=c++17', '-O1', '-shared', '-fPIC', '-I', source, '-o', shim + '.so',
                           shim + '.cpp', os.path.join(source, 'SoulLinkAreas.cpp')])
    lib = ctypes.CDLL(shim + '.so')
    lib.sl_new.restype = ctypes.c_void_p
    lib.sl_free.argtypes = [ctypes.c_void_p]
    lib.sl_frame.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32]

    count = [0]

    def fresh(which, remember=True):
        count[0] += 1
        player = Player(lib, code, which + 1, os.path.join(tmp.name, '%d.txt' % count[0]) if remember else None)
        player.give(16)
        return player

    def pair(remember=True):
        players = [fresh(0, remember), fresh(1, remember)]
        link(*players)
        return players

    def restart(p, q, order):
        for p_ in (p, q):
            p_.save()
        link(p, q)
        for group in order:
            for i in group:
                (p, q)[i].boot()
            link(p, q)

    orders = {'both at once': [(0, 1)], 'first, then second': [(0,), (1,)], 'second, then first': [(1,), (0,)],
              'three rounds': [(0, 1), (0,), (1,)] * 3}

    # The problem this solves: without a record, the partner may catch again
    a, b = pair(remember=False)
    a.battle(20, DEFEATED)
    link(a, b)
    restart(a, b, orders['both at once'])
    assert b.battle(20, FLED), 'the add-on copes by itself; this feature is no longer needed'
    print('without a record: forgotten, as expected')

    for name, order in orders.items():
        for result in (DEFEATED, FLED):
            for failer in (0, 1):
                players = pair()
                players[failer].battle(20, result)
                link(*players)
                restart(*players, order)
                assert not players[1 - failer].battle(20, CAUGHT), name
                assert not players[failer].battle(20, CAUGHT), name
                assert [p.party() for p in players] == [[16], [16]]
        print('failed area remembered:', name)

    # A caught pair is untouched by restarts
    a, b = pair()
    assert a.battle(20, CAUGHT)
    link(a, b)
    assert b.battle(20, CAUGHT)
    link(a, b)
    restart(a, b, orders['three rounds'])
    assert a.party() == b.party() == [16, 20]
    print('caught pair: kept')

    # Fails, then quits without saving: as if it never happened
    a, b = pair()
    a.save()
    link(a, b)
    a.battle(20, FLED)
    a.boot()
    b.boot()
    link(a, b)
    assert a.battle(20, CAUGHT)
    print('quit without saving: not recorded')

    # The game goes back to the save before if the last one was cut short,
    # even though the part with the trainer made it. It then uses the same
    # save number again, for a save in which the area was caught.
    a, b = pair()
    restart(a, b, orders['both at once'])
    a.battle(30, FLED)
    link(a, b)
    a.save(cut_short=True)
    a.boot()
    b.boot()
    link(a, b)
    assert a.battle(30, CAUGHT) and b.battle(30, CAUGHT)
    link(a, b)
    a.battle(31, FLED)
    link(a, b)
    restart(a, b, orders['both at once'])
    assert a.party() == b.party() == [16, 30]
    assert not b.battle(31, CAUGHT)
    print('save cut short: no mix-up')

    # The partner's death arrives while this player is saving
    a, b = pair()
    a.battle(20, CAUGHT)
    b.battle(20, CAUGHT)
    link(a, b)
    a.save()
    b.save()
    b.faint(1)
    b.battle(16, DEFEATED)
    link(a, b)
    a.boot()
    b.boot()
    link(a, b)
    assert a.party() == b.party() == [16, 20]
    print('death after saving: not taken for part of the save')

    # Going back to a backup, failing where the newer save has a living pair,
    # and then going back to the newer save
    for switching in ((0,), (1,), (0, 1)):
        players = pair()
        restart(*players, orders['both at once'])
        early = [p.backup() for p in players]
        for p in players:
            p.battle(30, CAUGHT)
            link(*players)
        players[0].battle(31, FLED)
        link(*players)
        for _ in range(3):
            for p in players:
                p.save()
        late = [p.backup() for p in players]
        for i in switching:
            players[i].load(early[i])
        if len(switching) == 2:
            link(*players)
        for i in switching:
            players[i].battle(30, DEFEATED)
            if len(switching) == 2:
                link(*players)
            players[i].save()
        for i in range(2):
            players[i].load(late[i])
        link(*players)
        assert [p.party() for p in players] == [[16, 30]] * 2
        assert not players[1].battle(31, CAUGHT)
    print('back and forth between backups: no mix-up')

    # Only one player goes back to before their failure: by quitting without
    # saving, with a backup, or by starting over. The other one remembering it
    # for them would bury the Pokemon they catch there this time.
    for how in ('quit', 'backup', 'new run'):
        for failer in (0, 1):
            players = pair()
            restart(*players, orders['both at once'])
            back, other = players[failer], players[1 - failer]
            before = back.backup()
            back.battle(30, FLED)
            link(*players)
            other.save()
            if how != 'quit':
                back.save()
            link(*players)
            if how == 'quit':
                back.boot()
            elif how == 'backup':
                back.load(before)
            else:
                back = players[failer] = fresh(failer)
            other.boot()
            link(*players)
            assert back.battle(30, CAUGHT), how
            link(*players)
            restart(*players, orders['three rounds'])
            assert other.battle(30, CAUGHT), how
            link(*players)
            assert [p.party() for p in players] == [[16, 30]] * 2, how
        print('only one player goes back (%s): nobody loses a Pokemon' % how)

    # Random play. Two pairs get the same luck; one pair keeps saving and
    # restarting, and must end up exactly like the pair that never does.
    rounds = int(os.environ.get('ROUNDS', '25'))
    for seed in range(rounds):
        rng = random.Random(seed)
        steady, restarting = pair(), pair()
        for step in range(40):
            kind = rng.random()
            who, area = rng.randrange(2), rng.randrange(17, 40)
            result = rng.choice((DEFEATED, CAUGHT, FLED))
            slot = rng.randrange(1, 6)
            order = rng.choice(list(orders.values()))
            for players in (steady, restarting):
                if kind < 0.75:
                    players[who].battle(area, result)
                elif kind < 0.85 and players[who].party_count() > slot:
                    players[who].faint(slot)
                link(*players)
            if kind > 0.8:
                restart(*restarting, order)
            for x, y in zip(steady, restarting):
                assert x.state() == y.state(), 'seed %d step %d\n%s\n%s' % (seed, step, x.state(), y.state())
    print('random play: %d runs, restarting never made a difference' % rounds)
    print('all passed')


if __name__ == '__main__':
    main()
