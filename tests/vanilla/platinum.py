"""Pokemon Platinum (US, Rev 1) for the tests, on top of ds.py.

The ROM and all names and addresses come from a build of pret/pokeplatinum:
set POKEPLATINUM to its folder. None of it belongs in this repository.

A test's starting point is made with call(), which has the game run one of its
own functions. That needs a piece of code in the game, so take it out again
with remove_agent(), or save in the game and start from that save.
"""

import collections
import functools
import hashlib
import json
import os
import random
import struct
import subprocess
import tempfile

from ds import DS

SOURCE = os.environ.get("POKEPLATINUM", "/home/user/vanilla/pokeplatinum")
ROM_SHA1 = "0862ec35b24de5c7e2dcb88c9eea0873110d755c"

# Where call() puts its code and data. The game doesn't use this, but the
# features may: only for making starting points.
AGENT, BOX, GUEST = 0x023DE000, 0x023DE100, 0x023DE200

# Someone or something in the overworld. y counts in half tiles, direction is N, S, W, E
Character = collections.namedtuple("Character", "addr status id map graphics direction x y z")
PLAYER = 0xFF       # its id


@functools.lru_cache(None)
def rom():
    with open(os.path.join(SOURCE, "build/pokeplatinum.us.nds"), "rb") as f:
        data = f.read()
    if hashlib.sha1(data).hexdigest() != ROM_SHA1:
        raise ValueError("not the original game")
    return data


@functools.lru_cache(None)
def symbols():
    out = {}
    text = subprocess.run(["arm-none-eabi-readelf", "-sW", os.path.join(SOURCE, "build/main.nef")],
                          capture_output=True, text=True, check=True).stdout
    for line in text.splitlines():
        p = line.split()
        if len(p) >= 8 and p[3] in ("FUNC", "OBJECT"):
            out.setdefault(p[7], int(p[1], 16) & (~1 if p[3] == "FUNC" else ~0))
    return out


@functools.lru_cache(None)
def enum(name):
    """The numbers of a list in the game's source, like enum("items")["ITEM_POTION"]"""
    out, n = {}, 0
    with open(os.path.join(SOURCE, "generated", name + ".txt")) as f:
        for line in f:
            key, _, value = line.split("//")[0].partition("=")
            if key.strip():
                n = (out[value.strip()] if value.strip() in out else int(value, 0)) if value.strip() else n
                out[key.strip()] = n
                n += 1
    return out


# Calls what replaced it, then a function with up to 10 arguments if BOX has one
_AGENT = bytes.fromhex("70b50c4b98470c4c2568002d11d086b00026a0194169684681510436182ef8d16068a168e2682369a84706b060600020206070bd")


def bl(src, dst):
    o = (dst - src - 4) >> 1
    return struct.pack("<HH", 0xF000 | (o >> 11 & 0x7FF), 0xF800 | (o & 0x7FF))


@functools.lru_cache(None)
def compile_guest(source, addr):
    """C code to run in the game, as (bytes, address of each function)"""
    with tempfile.TemporaryDirectory() as path:
        c, elf, raw = (os.path.join(path, n) for n in ("g.c", "g.elf", "g.bin"))
        with open(c, "w") as f:
            f.write(source)
        subprocess.run(["arm-none-eabi-gcc", "-mcpu=arm946e-s", "-mthumb", "-Os", "-ffreestanding", "-nostdlib",
                        "-fno-toplevel-reorder", "-w", "-Wl,-e0,-Ttext=%#x" % addr, "-o", elf, c], check=True)
        subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", elf, raw], check=True)
        text = subprocess.run(["arm-none-eabi-nm", elf], capture_output=True, text=True, check=True).stdout
        names = {p[2]: int(p[0], 16) for p in map(str.split, text.splitlines()) if len(p) == 3 and p[1] in "Tt"}
        with open(raw, "rb") as f:
            return f.read(), names


class Platinum(DS):
    def __init__(self, save=None, jit=True):
        super().__init__(rom(), save, jit)
        self.guest = {}

    # ---- what the game is doing ----
    def sym(self, name):
        return symbols()[name]

    @property
    def field(self):
        """The game's FieldSystem, or 0 when there is none"""
        fs = self.u32(self.sym("sFieldSystem"))
        return fs if fs >> 24 == 2 else 0

    def location(self):
        """(map, x, z, direction)"""
        at = self.u32(self.field + 0x1C) if self.field else 0
        if at >> 24 != 2:
            return None
        m, _, x, z, d = struct.unpack("<5i", self.read(at, 20))
        return m, x, z, d

    def characters(self):
        """Everyone in the overworld now: people, signs, items and the player"""
        man = self.u32(self.field + 0x38) if self.field else 0
        if man >> 24 != 2:
            return []
        count, first = self.u32(man + 4), self.u32(man + 0x124)
        out = []
        for addr in range(first, first + count * 0x128, 0x128):
            w = struct.unpack("<74I", self.read(addr, 0x128))
            if w[0] & 1:
                out.append(Character(addr, w[0], *w[2:5], w[10], *w[25:28]))
        return out

    def player(self):
        """The player as a Character, or None while there is none"""
        return next((c for c in self.characters() if c.id == PLAYER), None)

    def walking(self):
        """Whether the player can walk around: no menu, script, battle or map change"""
        fs = self.field
        if not fs:
            return False
        processes = self.u32(fs)
        return (processes >> 24 == 2 and self.u32(processes) != 0 and self.u32(processes + 4) == 0
                and self.u32(fs + 0x10) == 0 and self.u32(fs + 0x68) != 0)

    def continue_game(self):
        """From switching it on to walking around, with what is on the save chip"""
        for _ in range(80):
            if self.walking():
                return
            self.press("a", 4, 26)
        raise TimeoutError("there was nothing to continue")

    def save_body(self):
        """All that a save consists of, as it is in memory now"""
        return self.read(self.u32(self.sym("sSaveDataPtr")) + 0x14, 0x20000)

    def rng(self):
        """The state of both of the game's random number generators"""
        return (self.u32(self.sym("sLCRNGState")), self.u32(self.sym("sMTRNGIndex")),
                hashlib.md5(self.read(self.sym("sMTRNGState"), 624 * 4)).hexdigest())

    # ---- making a starting point ----
    def install_agent(self):
        start, target = self.sym("NitroMain"), self.sym("PlayTime_IncrementTimer")
        self.site = next(a for a in range(start, start + 0x1B4, 2) if self.read(a, 4) == bl(a, target))
        self.write(AGENT, _AGENT + struct.pack("<II", target | 1, BOX))
        self.write(BOX, bytes(44))
        self.write(self.site, bl(self.site, AGENT))

    def remove_agent(self):
        self.write(self.site, bl(self.site, self.sym("PlayTime_IncrementTimer")))
        self.write(AGENT, bytes(GUEST - AGENT))       # a battle it started still needs the rest

    def call(self, function, *args, timeout=600):
        """Has the game call one of its functions, by name or address"""
        if isinstance(function, str):
            function = self.guest.get(function) or self.sym(function)
        args = [a & 0xFFFFFFFF for a in args] + [0] * (10 - len(args))
        self.write(BOX + 4, struct.pack("<10I", *args))
        self.w32(BOX, function | 1)
        self.until("the call", lambda: self.u32(BOX) == 0, timeout)
        return self.u32(BOX + 4)

    def add_guest(self, source):
        code, self.guest = compile_guest(source, GUEST)
        self.write(GUEST, code)

    def start_warp(self, map_name, x, z, direction=1):
        self.call("FieldTask_StartMapChangeFly", self.field, enum("map_headers")[map_name], -1, x, z, direction)

    def warp(self, map_name, x, z, direction=1):
        """Any map by its name in map_headers. x and z count from the map's own
        corner indoors, and from Sinnoh's outside."""
        self.start_warp(map_name, x, z, direction)
        self.until("the map change", self.walking, 1200)

    def give_mon(self, species, level):
        """Into the party. species is a National Dex number"""
        mon = self.call("Pokemon_New", 11)
        self.call("Pokemon_InitWith", mon, species, level, 32, 0, 0, 0, 0)
        party = self.call("SaveData_GetParty", self.call("SaveData_Ptr"))
        ok = self.call("Party_AddPokemon", party, mon)
        self.call("Heap_Free", mon)
        return ok

    def give_item(self, name, count=1):
        bag = self.call("SaveData_GetBag", self.call("SaveData_Ptr"))
        return self.call("Bag_TryAddItem", bag, enum("items")[name], count, 11)

    def quiet(self):
        """From here on no wild Pokemon, trainer or scene of the story gets in the
        way around Sandgem Town. The player gets running shoes, and texts and
        battles are fast."""
        save = self.call("SaveData_Ptr")
        for name in ("SANDGEM_TOWN_STATE", "FOLLOWER_RIVAL_STATE", "ROUTE_202_STATE"):
            var = self.call("FieldSystem_GetVarPointer", self.field, enum("vars_flags")["VAR_" + name])
            self.write(var, struct.pack("<H", 9))
        for name in ("YOUNGSTER_TRISTAN", "LASS_NATALIE", "YOUNGSTER_LOGAN", "TUBER_TRENTON", "TUBER_MARIEL"):
            self.call("Script_SetTrainerDefeated", self.field, enum("trainers")["TRAINER_" + name])
        first = self.call("Party_GetPokemonBySlotIndex", self.call("SaveData_GetParty", save), 0)
        self.call("Pokemon_InitWith", first, 384, 100, 32, 0, 0, 0, 0)      # a repel needs a strong one
        for badge in range(8):                                              # and it has to obey
            self.call("TrainerInfo_SetBadge", self.call("SaveData_GetTrainerInfo", save), badge)
        self.write(self.call("SpecialEncounter_GetRepelSteps", self.call("SaveData_GetSpecialEncounters", save)), b"\xFA")
        options = self.call("SaveData_GetOptions", save)
        self.call("Options_SetTextSpeed", options, 2)
        self.call("Options_SetBattleScene", options, 1)
        self.call("PlayerData_SetRunningShoes",
                  self.call("FieldOverworldState_GetPlayerData", self.call("SaveData_GetFieldOverworldState", save)), 1)

    def become(self, how):
        """One of player_transitions, like "CYCLING". "WALKING" before a warp()"""
        avatar = self.u32(self.field + 0x3C)
        self.call("PlayerAvatar_SetTransitionState", avatar, 1 << enum("player_transitions")["PLAYER_TRANSITION_" + how])
        self.call("PlayerAvatar_RequestChangeState", avatar)

    def place(self, x, y, z, direction):
        """Puts the player on a tile of the same map, without a map change"""
        self.call("MapObject_SetPosDirFromCoords", self.player().addr, x, y, z, direction)

    def fish(self):
        """With the old rod. The player must face water."""
        self.call("FieldSystem_CreateTask", self.field, self.sym("FieldTask_Fishing") | 1,
                  self.call("FishingContext_Init", self.field, 4, 0))

    def free_memory(self):
        """What is left in the heaps that stay around in the overworld, by HeapID"""
        return {heap: self.call("HeapExp_FndGetTotalFreeSize", heap) for heap in (0, 3, 4, 11, 32)}

    def sprites(self):
        """(models, animations, pictures, those in use) loaded for characters"""
        at = self.u32(self.field + 0x38) + 0x18
        def used(first, count, size=4):
            return sum(self.u32(first + n * size) != 0xFFFF for n in range(count))
        return used(at + 0x20, 8), used(at + 0x40, 8), used(at + 0x60, 32), used(self.u32(at + 0xF4), self.u32(at + 4), 8)

    def mounts(self):
        """How many Pokemon that somebody surfs on are drawn"""
        effects = self.u32(self.u32(self.field + 0x40) + 0x1C)
        first, tick = self.u32(effects + 12), self.sym("SurfMountRenderer_AnimTick") | 1
        return sum(self.u32(at) & 1 and self.u32(at + 0xD4) == tick
                   for at in range(first, first + self.u32(effects) * 0xE8, 0xE8))

    def save(self):
        """Saves like the game's menu does. Takes up to 1400 frames."""
        if not self.call("FieldSystem_Save", self.field, timeout=5000):
            raise ValueError("the game couldn't save")

    def start_battle(self, trainer=0, species=0, level=0):
        """Against a trainer by number, or a wild Pokemon. remove_agent() can
        come right after it."""
        source = _BATTLE
        for name in ("FieldTask_GetState", "FieldTask_GetEnv", "Encounter_NewVsTrainer",
                     "Encounter_NewVsSpeciesAtLevel", "FieldSystem_CreateTask",
                     "FieldTask_StartBlackOutFromBattle"):
            source = source.replace("@" + name, "%#x" % (self.sym(name) | 1))
        self.add_guest(source)
        self.call("start_battle", self.field, trainer, species, level)


# A field task of our own, that starts the battle and ends when that is over
_BATTLE = """
struct Env { int trainer, species, level, result; };
int battle(void *task)
{
    int *state = ((int *(*)(void *))@FieldTask_GetState)(task);
    struct Env *env = ((struct Env *(*)(void *))@FieldTask_GetEnv)(task);
    int now = (*state)++;
    if (now == 1 && (env->result == 2 || env->result == 3)) {   /* lost, or nobody won */
        ((void (*)(void *))@FieldTask_StartBlackOutFromBattle)(task);
        return 0;
    }
    if (now != 0) return 1;
    if (env->trainer)
        ((void (*)(void *, int, int, int, int, int *))@Encounter_NewVsTrainer)(task, env->trainer, 0, 0, 11, &env->result);
    else
        ((void (*)(void *, int, int, int *, int))@Encounter_NewVsSpeciesAtLevel)(task, env->species, env->level, &env->result, 0);
    return 0;
}
int start_battle(void *field, int trainer, int species, int level)
{
    struct Env *env = (struct Env *)0x023DEF00;
    env->trainer = trainer;
    env->species = species;
    env->level = level;
    ((void *(*)(void *, void *, void *))@FieldSystem_CreateTask)(field, (void *)((int)battle | 1), env);
    return 0;
}
"""


def new_game(seed=1):
    """A state right after the introduction, in the player's room. It takes a
    minute, so it's kept in VANILLA_CACHE."""
    cache = os.environ.get("VANILLA_CACHE", os.path.expanduser("~/.cache/vanilla-tests"))
    path = os.path.join(cache, "new-game-%d.state" % seed)
    if os.path.exists(path):
        with open(path, "rb") as f:
            return f.read()
    game, r = Platinum(), random.Random(seed)
    for step in range(200):
        for _ in range(6):
            game.press("a" if r.random() < 0.6 else "down", 4, 16)
        if step % 4 == 1:
            game.press("start")
        game.run(80)
        game.tap(128, r.choice([80, 98]), 6, 40)
        if game.location():
            break
    # The television and the rival's first words
    while not game.walking():
        game.press("a")
    game.run(60)
    state = game.store()
    os.makedirs(cache, exist_ok=True)
    with open(path + ".tmp%d" % os.getpid(), "wb") as f:
        f.write(state)
    os.replace(f.name, path)
    game.close()
    return state


def ready_to_travel(seed=1, game=None):
    """A game on Route 202 with three Pokemon, balls and potions. In a console
    of its own, or in the one that is given."""
    game = game or Platinum()
    game.load(new_game(seed))
    game.install_agent()
    for species, level in ((387, 12), (396, 14), (403, 13)):
        game.give_mon(species, level)
    game.give_item("ITEM_POKE_BALL", 30)
    game.give_item("ITEM_POTION", 20)
    game.warp("MAP_HEADER_ROUTE_202", 170, 830)
    return game
