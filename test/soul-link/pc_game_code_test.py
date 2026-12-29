#!/usr/bin/env python3
"""Tests SoulLinkPCGame against the game's own compiled code.

Makes random parties and PCs with the functions of the real game, run in a CPU
emulator, and checks that the C++ code reads the same from them. Then has both
put a Pokemon in the PC, and compares the memory afterwards byte by byte.

    pip install unicorn
    python3 test/soul-link/pc_game_code_test.py <arm9.bin> <pl_waza_tbl.narc> [rounds] [seed]

These are the decompressed ARM9 program and the file poketool/waza/pl_waza_tbl.narc
from Project PM 0.4.7 (English). They are part of the game, so they aren't
included here.
"""
import ctypes
import mmap
import os
import random
import struct
import subprocess
import sys
import tempfile

from unicorn import UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB, UC_PROT_ALL, Uc
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1,
                               UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP)

SHIM = r'''
#include "SoulLinkPCGame.cpp"
using namespace SoulLinkPCGame;
extern "C" {
// Without the checks for a running game, which need more than its main program
int read_area(uint8_t* ram, int area, uint32_t* pid, uint32_t* otid, char* name, uint32_t* trainer, uint32_t* count) {
    static Contents c; std::string problem;
    if (area == 0) {
        if (!Read(Memory(ram, 0x3FFFFF), c, problem)) { strncpy(name, problem.c_str(), 100); return -1; }
        *trainer = c.Trainer; *count = c.SaveCount; return 0; }
    *pid = c.Areas[area].PID; *otid = c.Areas[area].OTID; strcpy(name, c.Areas[area].Name.c_str());
    return (int)c.Areas[area].Where; }
int move(uint8_t* ram, uint32_t pid, uint32_t otid, int* box) {
    std::string detail;
    return (int)MoveToPC(Memory(ram, 0x3FFFFF), pid, otid, [] { return true; }, *box, detail); }
}
'''

RAM, RAM_SIZE = 0x02000000, 0x400000
RETURN, SCRATCH, STACK = 0x02390000, 0x02391000, 0x0239F000
SAVE, FIELD = 0x02300000, 0x02380000
SAVE_PTR, FIELD_PTR = 0x021CFF94, 0x021CFFF4
FULL_SAVE, PARTY_CHANGED = SAVE + 0x0C, 0x0229E2B8

# The game's functions
SAVE_PAGE_INFO_INIT, SAVE_TABLE, GET_PARTY, GET_BOXES = 0x02025FC8, 0x020252BC, 0x02080660, 0x02025038
MON_INIT, BOX_MON_INIT, MON_GET, BOX_GET, MON_SET = 0x02079300, 0x02079328, 0x02079BC8, 0x02079CC8, 0x0207A288
STORE_IN_BOX, PARTY_INIT, PARTY_ADD, PARTY_REMOVE = 0x0207FC38, 0x0208040C, 0x02080440, 0x02080478
PARTY_COUNT, PARTY_MON, READ_FILE = 0x020804F0, 0x020804F4, 0x02006C24

# MON_DATA_*
PID, CHECKSUM_FAILED, SPECIES, ITEM, OTID, MOVE1, PP1, PPUPS1 = 0, 3, 5, 6, 7, 54, 58, 62
IS_EGG, FORM, NICKNAME, MET, STATUS, LEVEL, CAPSULE, HP, MAX_HP = 76, 112, 117, 153, 160, 161, 162, 163, 164

MON, BOX_MON = 236, 136
NONE, PARTY, BOX, DEAD, SEVERAL = range(5)
MOVED = 0
HMS = {15, 57, 70, 249, 127, 431}
LETTERS = {i + 0x12B: chr(65 + i) for i in range(26)} | {i + 0x145: chr(97 + i) for i in range(26)} \
    | {i + 0x121: chr(48 + i) for i in range(10)} | {0x1AB: '!', 0x1AC: '?', 0x1AD: ',', 0x1AE: '.', 0x1B3: "'",
                                                    0x1BB: 'm', 0x1BC: 'f', 0x1BE: '-', 0x1DE: ' ', 0x1AF: '?'}


class Game:
    def __init__(self, arm9, moves):
        self.moves = moves
        self.mem = mmap.mmap(-1, RAM_SIZE)
        self.ram = (ctypes.c_uint8 * RAM_SIZE).from_buffer(self.mem)
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        self.uc.mem_map_ptr(RAM, RAM_SIZE, UC_PROT_ALL, ctypes.addressof(self.ram))
        self.w(RAM, arm9)
        self.w(RETURN, b'\xfe\xe7')
        # The only thing loaded from the cartridge here: what there is to know
        # about a move, for its PP
        self.w(READ_FILE, b'\x70\x47')
        self.uc.hook_add(UC_HOOK_CODE, self.read_file, None, READ_FILE, READ_FILE)

        self.w32(SAVE_PTR, SAVE)
        self.call(SAVE_PAGE_INFO_INIT, SAVE + 0x20024)
        self.party = self.call(GET_PARTY, SAVE)
        self.boxes = self.call(GET_BOXES, SAVE)
        self.player = self.call(SAVE_TABLE, SAVE, 1)

        # What the C++ code looks at to see that nothing is going on
        code = bytearray(range(256)) * 13
        code = code[:0xCC4]
        self.w(0x023DD240, forge(code, 0x9545F201))
        self.w(0x023DDF08, b'KNLS\2\0')
        for a in (0x023DDF64, 0x0229E99C, 0x0229E9AB, 0x0229E9E1, 0x0229E9E2, 0x0229E915, 0x0229E916, 0x0229E101, 0x0229E1F6):
            self.w(a, b'\0')
        for a in (0x0229E2BC, 0x0229E30C, 0x0229E1B0, 0x0229E2DC, 0x0229E2E0, 0x0229E328, 0x0229E294):
            self.w32(a, 0)
        self.w32(0x0229E768, 0xCAFE1234)
        self.w32(0x0229E76C, 0x5678CAFE)
        self.w32(0x0229D3C0, 0x42524731)
        self.w32(0x0229E3D8, 0x44)
        self.w32(FIELD_PTR, FIELD)
        self.w32(FIELD, FIELD + 0x100)
        self.w32(FIELD + 0x100, FIELD + 0x200)
        self.w32(FIELD + 0x0C, SAVE)
        self.w32(FIELD + 0x1C, FIELD + 0x300)
        self.w32(FIELD + 0x300, 411)
        self.w32(FIELD + 0x68, 1)

    def r(self, addr, n):
        return bytes(self.mem[addr - RAM:addr - RAM + n])

    def w(self, addr, data):
        self.mem[addr - RAM:addr - RAM + len(data)] = bytes(data)

    def r32(self, addr):
        return struct.unpack('<I', self.r(addr, 4))[0]

    def w32(self, addr, v):
        self.w(addr, struct.pack('<I', v))

    def read_file(self, uc, addr, size, _):
        dst, member = uc.reg_read(UC_ARM_REG_R0), uc.reg_read(UC_ARM_REG_R2)
        self.w(dst, self.moves[member])

    def call(self, fn, *args):
        for reg, v in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
            self.uc.reg_write(reg, v & 0xFFFFFFFF)
        self.uc.reg_write(UC_ARM_REG_SP, STACK)
        self.uc.reg_write(UC_ARM_REG_LR, RETURN | 1)
        self.uc.emu_start(fn | 1, RETURN, count=50_000_000)
        assert self.uc.reg_read(UC_ARM_REG_PC) == RETURN, hex(self.uc.reg_read(UC_ARM_REG_PC))
        return self.uc.reg_read(UC_ARM_REG_R0)

    def put(self, mon, what, value, fmt='<I'):
        self.w(SCRATCH, struct.pack(fmt, value))
        self.call(MON_SET, mon, what, SCRATCH)

    def make(self, addr, m):
        """A party Pokemon, through the game's own functions."""
        self.call(MON_INIT, addr)
        # The PID decides how the rest is stored, so it goes in first
        self.w(addr, struct.pack('<I', m['pid']))
        self.w(addr + BOX_MON, crypt(bytes(MON - BOX_MON), m['pid']))
        self.put(addr, SPECIES, m['species'], '<H')
        self.put(addr, ITEM, m['item'], '<H')
        self.put(addr, OTID, m['otid'])
        self.put(addr, FORM, m['form'], '<B')
        for i in range(4):
            self.put(addr, MOVE1 + i, m['moves'][i], '<H')
            self.put(addr, PP1 + i, m['pp'][i], '<B')
            self.put(addr, PPUPS1 + i, m['ups'][i], '<B')
        self.put(addr, MET, m['met'], '<H')
        self.put(addr, IS_EGG, m['egg'], '<B')
        self.w(SCRATCH, struct.pack('<11H', *(m['name'] + [0xFFFF] * (11 - len(m['name'])))))
        self.call(MON_SET, addr, NICKNAME, SCRATCH)
        for what, key, fmt in ((STATUS, 'status', '<I'), (LEVEL, 'level', '<B'), (HP, 'hp', '<H'), (MAX_HP, 'maxhp', '<H')):
            self.put(addr, what, m[key], fmt)


def crypt(data, seed):
    out = bytearray()
    for i in range(0, len(data), 2):
        seed = (seed * 0x41C64E6D + 0x6073) & 0xFFFFFFFF
        out += struct.pack('<H', struct.unpack_from('<H', data, i)[0] ^ (seed >> 16))
    return bytes(out)


def forge(code, target):
    """Changes the last four bytes so that the CRC-32 is the wanted one."""
    crc = 0xFFFFFFFF
    for b in code[:-4]:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ (0xEDB88320 if crc & 1 else 0)
    want = target ^ 0xFFFFFFFF
    for _ in range(32):
        want = (((want ^ 0xEDB88320) << 1) | 1) & 0xFFFFFFFF if want & 0x80000000 else want << 1
    return bytes(code[:-4]) + struct.pack('<I', crc ^ want)


def read_narc(data):
    """The files in a NARC, which has a table of where they start and end."""
    assert data[:4] == b'NARC' and data[0x10:0x14] == b'BTAF'
    count = struct.unpack_from('<I', data, 0x18)[0]
    table = [struct.unpack_from('<2I', data, 0x1C + 8 * i) for i in range(count)]
    at = 0x10
    while data[at:at + 4] != b'GMIF':
        at += struct.unpack_from('<I', data, at + 4)[0]
    return [data[at + 8 + start:at + 8 + end] for start, end in table]


def random_mon(rng, met):
    maxhp = rng.randint(1, 700)
    pid = rng.getrandbits(32) or 1
    return dict(pid=pid, otid=rng.getrandbits(32), species=rng.randint(1, 491), item=rng.choice([0, 0, rng.randint(1, 136), rng.randint(149, 460)]),
                form=rng.randint(0, 27), moves=[rng.choice([0, rng.randint(1, 471)]) for _ in range(4)],
                pp=[rng.randint(0, 40) for _ in range(4)], ups=[rng.randint(0, 3) for _ in range(4)], met=met,
                egg=rng.random() < 0.1, name=[rng.choice(list(LETTERS)) for _ in range(rng.randint(1, 10))],
                status=rng.choice([0, 0, 8, 64]), level=rng.randint(1, 100), maxhp=maxhp,
                hp=rng.choice([0, maxhp, rng.randint(1, maxhp), rng.randint(1, maxhp)]))


def main():
    arm9 = open(sys.argv[1], 'rb').read()
    moves = read_narc(open(sys.argv[2], 'rb').read())
    assert len(moves) == 472 and all(len(m) == 16 for m in moves)
    rounds = int(sys.argv[3]) if len(sys.argv) > 3 else 60
    seed = int(sys.argv[4]) if len(sys.argv) > 4 else 1
    source = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../src/frontend/qt_sdl')
    with tempfile.TemporaryDirectory() as tmp:
        with open(tmp + '/shim.cpp', 'w') as f:
            f.write(SHIM)
        subprocess.run(['g++', '-std=c++17', '-O2', '-shared', '-fPIC', '-I', source, '-o', tmp + '/shim.so', tmp + '/shim.cpp'], check=True)
        lib = ctypes.CDLL(tmp + '/shim.so')

        game = Game(arm9, moves)
        game.call(BOX_MON_INIT, SCRATCH)
        empty = game.r(SCRATCH, BOX_MON)
        moved = refused = 0
        for n in range(rounds):
            rng = random.Random(seed * 100003 + n)
            moved_now = play(game, lib, rng, empty)
            moved += moved_now
            refused += not moved_now
    print(f'{rounds} rounds: {moved} moved, {refused} refused, all as in the game')
    assert moved > rounds / 3


def play(game, lib, rng, empty):
    ram = game.ram
    mets = rng.sample(range(1, 144), 60)
    game.call(PARTY_INIT, game.party, 6)
    game.w(game.boxes + 4, empty * 540)
    game.w32(game.player + 0x14, rng.getrandbits(32))
    game.w32(SAVE + 0x20018, rng.randint(0, 5000))
    game.w32(FULL_SAVE, rng.randint(0, 1))
    game.w32(PARTY_CHANGED, 0)
    current = rng.randint(0, 17)
    game.w32(game.boxes, current)

    party = [random_mon(rng, mets.pop()) for _ in range(rng.randint(1, 6))]
    for m in party:
        game.make(SCRATCH + 0x100, m)
        assert game.call(PARTY_ADD, game.party, SCRATCH + 0x100) == 1
    assert game.call(PARTY_COUNT, game.party) == len(party)
    boxed = []
    for _ in range(rng.randint(0, 25)):
        m = random_mon(rng, mets.pop())
        # Mostly around the box that is used next, to have some gaps to find
        m['box'], m['slot'] = rng.choice([current, current, rng.randint(0, 17)]), rng.randint(0, rng.choice([3, 29]))
        if any((b['box'], b['slot']) == (m['box'], m['slot']) for b in boxed):
            continue
        game.make(SCRATCH + 0x100, m)
        game.w(game.boxes + 4 + (m['box'] * 30 + m['slot']) * BOX_MON, game.r(SCRATCH + 0x100, BOX_MON))
        boxed.append(m)
    if rng.random() < 0.3:      # a full box
        box = rng.choice([current % 14, rng.randint(0, 13)])
        for slot in range(30):
            if not any((b['box'], b['slot']) == (box, slot) for b in boxed):
                m = random_mon(rng, 2000) | {'box': box, 'slot': slot}
                game.make(SCRATCH + 0x100, m)
                game.w(game.boxes + 4 + (box * 30 + slot) * BOX_MON, game.r(SCRATCH + 0x100, BOX_MON))
                boxed.append(m)

    # Reading: what we put in, what the game says, and what the C++ code says
    pid, otid, name, trainer, count = ctypes.c_uint32(), ctypes.c_uint32(), ctypes.create_string_buffer(200), ctypes.c_uint32(), ctypes.c_uint32()
    refs = (ctypes.byref(pid), ctypes.byref(otid), name, ctypes.byref(trainer), ctypes.byref(count))
    assert lib.read_area(ram, 0, *refs) == 0, name.value
    assert (trainer.value, count.value) == (game.r32(game.player + 0x14), game.r32(SAVE + 0x20018))
    expected = {}
    for i, m in enumerate(party):
        addr = game.call(PARTY_MON, game.party, i)
        assert game.call(MON_GET, addr, SPECIES, 0) == m['species'] and game.call(MON_GET, addr, MET, 0) == m['met']
        assert game.call(MON_GET, addr, HP, 0) == m['hp'] and game.call(MON_GET, addr, IS_EGG, 0) == m['egg']
        assert game.call(MON_GET, addr, CHECKSUM_FAILED, 0) == 0
        if not m['egg']:
            expected[m['met']] = (PARTY if m['hp'] else DEAD, m)
    for m in boxed:
        if not m['egg'] and m['met'] < 144:
            expected[m['met']] = (BOX if m['box'] < 14 else DEAD, m)
    for area in range(1, 144):
        where = lib.read_area(ram, area, *refs)
        want = expected.get(area)
        assert where == (want[0] if want else NONE), (area, where, want)
        if want:
            m = want[1]
            assert (pid.value, otid.value, name.value.decode()) == (m['pid'], m['otid'], ''.join(LETTERS[c] for c in m['name']))

    # Moving one
    slot = rng.randrange(len(party))
    m = party[slot]
    others = [o for i, o in enumerate(party) if i != slot and not o['egg'] and o['hp'] > 0]
    allowed = not m['egg'] and bool(others) and all(any(h in o['moves'] for o in others) for h in HMS & set(m['moves']))
    before = bytes(game.mem)
    box = ctypes.c_int(-1)
    result = lib.move(ram, ctypes.c_uint32(m['pid']), ctypes.c_uint32(m['otid']), ctypes.byref(box))
    ours = bytes(game.mem)
    assert (result == MOVED) == allowed, (result, m, party)
    if not allowed:
        assert ours == before
        return False

    # The same with the game's own functions, on a copy as its PC does it
    game.mem[:] = before
    game.w(SCRATCH + 0x200, game.r(game.call(PARTY_MON, game.party, slot), BOX_MON))
    first = current if current < 14 else 0
    stored = -1
    for n in range(14):
        b = (first + n) % 14
        if game.call(STORE_IN_BOX, game.boxes, b, SCRATCH + 0x200):
            stored = b
            break
    game.call(PARTY_REMOVE, game.party, slot)
    game.w32(PARTY_CHANGED, 1)      # for Project PM, not the game's
    assert stored == box.value
    # All of memory but the scratch space and the stack
    theirs = bytes(game.mem)
    keep = SCRATCH - RAM
    assert ours[:keep] == theirs[:keep], [hex(RAM + i) for i in range(keep) if ours[i] != theirs[i]][:20]
    assert game.r32(FULL_SAVE) == 1
    game.mem[:] = ours
    return True


if __name__ == '__main__':
    main()
