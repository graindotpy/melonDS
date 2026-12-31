"""Compares two consoles that get the same input, as the game itself sees it.

A small function in both games takes notes once per main loop, always at the
same quiet moment, and hands the game its buttons. So a feature may take some
time of the processor, and a loop may end a frame later, without that showing up
as a difference. Everything else would."""

import collections
import random
import struct

from ds import KEYS
from platinum import bl, compile_guest

# In the followers' block, behind all that they use
CODE, NOTES, BUTTONS = 0x023D8000, 0x023D8800, 0x023DA000
RING, MAX_LOOPS = 64, 4000
WHAT = ["random numbers (LCRNG)", "random numbers (MT index)", "random numbers (MT)", "save data",
        "list of characters", "characters", "place", "running task"]
Result = collections.namedtuple("Result", "difference frames notes")

_SOURCE = """
typedef unsigned u32;
struct Notes { u32 loops, unused, r[%d][8]; };
#define N ((struct Notes*)0x%x)
static u32 sum(const u32 *p, u32 words) { u32 h = 5381; while (words--) h = h * 33 ^ *p++; return h; }
void note(void *arg)
{
    u32 *r = N->r[N->loops %% %d];
    const u32 *field = *(const u32 **)@sFieldSystem;
    char *save = *(char **)@sSaveDataPtr;
    int i;
    ((void (*)(void *))(@PlayTime_IncrementTimer | 1))(arg);
    for (i = 0; i < 8; i++) r[i] = 0;
    r[0] = *(u32 *)@sLCRNGState;
    r[1] = *(u32 *)@sMTRNGIndex;
    r[2] = sum((u32 *)@sMTRNGState, 624);
    if (save)
    {
        /* A 16th of it each time. The frames of the play time are left out: they count lost ones */
        u32 *body = (u32 *)(save + 0x14), frames = body[0x23];
        body[0x23] = 0;
        r[3] = sum(body + (N->loops & 15) * 2048, 2048);
        body[0x23] = frames;
    }
    if (field && (u32)field >> 24 == 2 && field[26] && field[14])
    {
        const u32 *objects = (const u32 *)field[14];
        const int *at = (const int *)field[7];
        r[4] = sum(objects, 5);
        r[5] = sum((const u32 *)objects[0x124 / 4], objects[1] * (0x128 / 4));
        r[6] = at[0] << 20 ^ at[2] << 10 ^ at[3];
        r[7] = field[4] != 0;
    }
    N->loops++;
}
/* The console holds down every button, and this is the other half of what the game reads */
void buttons(void)
{
    *(volatile unsigned short *)0x027FFFA8 = ((unsigned short *)0x%x)[N->loops] ^ 0x2FFF;
    ((void (*)(void))(@ReadKeypadAndTouchpad | 1))();
}
""" % (RING, NOTES, RING, BUTTONS)


def random_buttons(seed, loops):
    """Mostly walking and running, some talking and menus"""
    r, out, way = random.Random(seed), [], "up"
    while len(out) < loops:
        p = r.random()
        if p < 0.10:
            out += ["a"] * 3 + [""] * r.randint(5, 20)
        elif p < 0.13:
            out += ["x"] * 3 + [""] * 15 + ["b"] * 3 + [""] * 15
        elif p < 0.16:      # the menu's second entry, and back
            out += ["x"] * 3 + [""] * 15 + ["down"] * 2 + [""] * 3 + ["a"] * 3 + [""] * 60 + (["b"] * 3 + [""] * 70) * 2
        elif p < 0.19:
            out += ["y"] * 3 + [""] * 20
        elif p < 0.85:
            way = r.choice(["up", "down", "left", "right"]) if r.random() < 0.6 else way
            out += [way + (" b" if r.random() < 0.35 else "")] * r.randint(4, 50)
        else:
            out += ["b"] * 3 + [""] * r.randint(4, 30)
    return out[:loops]


def play(game, buttons, each_frame=None):
    """The notes of every loop, and how many frames it took"""
    if len(buttons) > MAX_LOOPS:
        raise ValueError("too long")
    source = _SOURCE
    for name in ("sFieldSystem", "sSaveDataPtr", "PlayTime_IncrementTimer", "sLCRNGState", "sMTRNGIndex",
                 "sMTRNGState", "ReadKeypadAndTouchpad"):
        source = source.replace("@" + name, "%#x" % game.sym(name))
    code, names = compile_guest(source, CODE)
    assert len(code) <= NOTES - CODE
    game.write(CODE, code)
    game.write(NOTES, bytes(8 + RING * 32))
    masks = [sum(KEYS[k] for k in b.split()) for b in buttons] + [0] * 8
    game.write(BUTTONS, struct.pack("<%dH" % len(masks), *masks))
    main, calls = game.sym("NitroMain"), {}
    for target, mine in (("PlayTime_IncrementTimer", "note"), ("ReadKeypadAndTouchpad", "buttons")):
        site = next(a for a in range(main, main + 0x1B4, 2) if game.read(a, 4) == bl(a, game.sym(target)))
        calls[site] = game.read(site, 4)
        game.write(site, bl(site, names[mine]))

    notes, frames = [], 0
    while len(notes) < len(buttons):
        game.frame(0xFFF)
        frames += 1
        while len(notes) < game.u32(NOTES):
            notes.append(struct.unpack("<8I", game.read(NOTES + 8 + len(notes) % RING * 32, 32)))
        if each_frame:
            each_frame(game)
        if frames > 6 * len(buttons):
            raise TimeoutError("the game hangs")
    for site, call in calls.items():        # as it was, for whoever goes on
        game.write(site, call)
    return notes[:len(buttons)], frames


def compare(plain, other, state, seed=1, loops=1000, each_frame=None, buttons=None, ignore=()):
    """Both from state. each_frame(game) is called for the other one.
    buttons, like ["a", "up b", ""] with one for each loop, replace the random
    ones. ignore has names from WHAT. difference is None or (loop, what), of the
    first one"""
    buttons = buttons or random_buttons(seed, loops)
    runs = []
    for game, look in ((plain, None), (other, each_frame)):
        game.load(state)
        runs.append(play(game, buttons, look))
    difference = None
    for loop, (a, b) in enumerate(zip(runs[0][0], runs[1][0])):
        what = [name for name, x, y in zip(WHAT, a, b) if x != y and name not in ignore]
        if what:
            difference = loop, what
            break
    return Result(difference, (runs[0][1], runs[1][1]), runs[0][0])
