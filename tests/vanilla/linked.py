"""The original Platinum with the emulator's features on, and two of them linked.

    a = LinkedPlatinum({"Vanilla.Rules": 1})
    b = LinkedPlatinum({"Vanilla.Rules": 1})
    for game, seed in ((a, 1), (b, 2)):
        ready_to_travel(seed, game)
        game.remove_agent()
    pair = Pair(a, b)
    pair.connect()
    pair.run(60, "up", "down")
    pair.disconnect("b")
    pair.restart("b", save=an_older_chip)
    print(pair.shown("a"))

Everything runs as it does in the emulator (vanilla/Link.h), only the time is
that of the emulated frames and the network is a list in here.
"""

import collections
import ctypes
import json

from ds import DS
from platinum import Platinum

Peer = collections.namedtuple("Peer", "role features build same_build")
Write = collections.namedtuple("Write", "feature name addr before after")     # name is "" in its own block


def _declare(lib):
    p, u, i, b = ctypes.c_void_p, ctypes.c_uint32, ctypes.c_int, ctypes.c_char_p
    out = ctypes.POINTER(p)
    for name, result, args in (
            ("link_open", p, [b, u, b, u, i, b]), ("link_restart", None, [p, b, u, b]),
            ("link_frame", None, [p, u, i, i]), ("link_wait", None, [p, u]), ("link_state_loaded", None, [p]),
            ("link_fits", i, [p]),
            ("link_active", i, [p]), ("link_blocks_savestates", i, [p]), ("link_time", u, [p]),
            ("link_save_path", None, [p, b]), ("link_file", None, [p, b, b]), ("link_known", i, [p, b]), ("link_session", None, [p, u, i]),
            ("link_message", u, [p, out]), ("link_deliver", None, [p, i, b, u]), ("link_peers", u, [p, p, u]),
            ("link_shown", b, [p, u]), ("link_logged", b, [p, u]), ("link_changes", b, [p]), ("link_tracker", b, [p]), ("link_soul_link", b, [p]),
            ("link_record_writes", None, [p, i]), ("link_refused_writes", u, [p]),
            ("link_write", i, [p, u, ctypes.POINTER(i), ctypes.POINTER(b), ctypes.POINTER(u), out, out])):
        f = getattr(lib, name)
        f.restype, f.argtypes = result, args


def _settings(settings):
    return "\n".join("%s=%d" % s for s in settings.items()).encode()


class LinkedPlatinum(Platinum):
    """settings are those of the emulator's menu, like {"Vanilla.Rules": 1}. A
    choice is its place in the list. A feature that isn't named is off, and an
    option that isn't is what it is for a new player. "Vanilla.Test" is only
    here, and takes the place of all others: see LinkRunner.cpp."""

    def __init__(self, settings=None, save=None, jit=True):
        self.settings = dict(settings or {})
        self.pair = None
        self.session = self.role = 0
        super().__init__(save, jit)
        self._check()

    def _check(self):
        for name in self.settings:
            if not self.lib.link_known(self.con, name.encode()):
                raise ValueError("no setting is called " + name)

    def open(self, rom, save, jit):
        _declare(self.lib)
        return self.lib.link_open(rom, len(rom), save, len(save or b""), jit, _settings(self.settings))

    def step(self, keys, x, y):
        self.lib.link_frame(self.con, keys, x, y)

    def frame(self, keys=0, touch=None):
        # The other one keeps up, with no button down, also in things like warp()
        if self.pair:
            mine = (keys, touch)
            self.pair.frame(*((mine, (0, None)) if self is self.pair.a else ((0, None), mine)))
        else:
            super().frame(keys, touch)

    def load(self, state):
        """Also one that was made without features, or with others"""
        super().load(state)
        self.lib.link_state_loaded(self.con)

    def fits(self, state):
        """Loads it, and tells whether the emulator would have kept it"""
        super().load(state)
        fits = bool(self.lib.link_fits(self.con))
        self.lib.link_state_loaded(self.con)
        return fits

    def restart(self, save=None, settings=None):
        """Off and on: only what is on the save chip stays. save, another chip's
        contents, replaces that. New settings count from here, as in the menu."""
        if settings is not None:
            self.settings = dict(settings)
            self._check()
        self.lib.link_restart(self.con, save, len(save or b""), _settings(self.settings))
        self.guest = {}         # the test's own code is gone too

    def wait(self, ms):
        """Time goes by, but the game is paused"""
        self.lib.link_wait(self.con, ms)

    @property
    def active(self): return bool(self.lib.link_active(self.con))
    @property
    def blocks_savestates(self): return bool(self.lib.link_blocks_savestates(self.con))
    @property
    def time(self): return self.lib.link_time(self.con)

    def save_path(self, path):
        """What the features are told is the game's .sav. "" (no file) until this"""
        self.lib.link_save_path(self.con, path.encode())

    def pick_file(self, option, path):
        """In the menu, for an option that is a file. Counts from the next restart"""
        self.lib.link_file(self.con, option.encode(), str(path).encode())

    # ---- the other players: usually Pair does this ----
    def online(self, session, role):
        """A new session for every online game. 0, 0 is none"""
        self.session, self.role = session, role
        self.lib.link_session(self.con, session, role)

    def sent(self):
        """Takes what was sent since the last time"""
        out, data = [], ctypes.c_void_p()
        while True:
            size = self.lib.link_message(self.con, ctypes.byref(data))
            if not size:
                return out
            out.append(ctypes.string_at(data, size))

    def deliver(self, role, message):
        """A message from the player with that role, read when the next frame starts"""
        self.lib.link_deliver(self.con, role, message, len(message))

    def peers(self):
        """The others who have the game running"""
        rows = (ctypes.c_uint32 * 32)()
        n = self.lib.link_peers(self.con, rows, 8)
        return [Peer(*rows[4 * k:4 * k + 3], bool(rows[4 * k + 3])) for k in range(n)]

    # ---- what happened ----
    def _lines(self, get):
        out = []
        while (line := get(self.con, len(out))) is not None:
            out.append(line.decode())
        return out

    def shown(self):
        """The lines the player got to see so far"""
        return self._lines(self.lib.link_shown)

    def log(self):
        return "".join(self._lines(self.lib.link_logged))

    def changes(self):
        """What is different from the original game"""
        return self.lib.link_changes(self.con).decode()

    def tracker(self):
        """What the soul link window shows: see TrackerView in vanilla/Tracker.h"""
        return json.loads(self.lib.link_tracker(self.con))

    def soul_link(self):
        """What the local data server answers to /soul-link: see LOCAL_API.md"""
        return json.loads(self.lib.link_soul_link(self.con))

    def record_writes(self, on=True):
        self.lib.link_record_writes(self.con, on)

    def writes(self):
        """What the emulator's half of the features wrote since record_writes()"""
        out = []
        feature, name, addr = ctypes.c_int(), ctypes.c_char_p(), ctypes.c_uint32()
        before, after = ctypes.c_void_p(), ctypes.c_void_p()
        while True:
            size = self.lib.link_write(self.con, len(out), *map(ctypes.byref, (feature, name, addr, before, after)))
            if size < 0:
                return out
            out.append(Write(feature.value, name.value.decode(), addr.value,
                             ctypes.string_at(before, size), ctypes.string_at(after, size)))

    @property
    def refused_writes(self): return self.lib.link_refused_writes(self.con)


class Pair:
    """Two consoles that take turns, one frame each, a as player 1 and b as 2.
    Both go on when one of them does, so pair.a.warp(...) works as usual.

    delay   frames that a message takes on top of the one it always needs
    lose    lose(sender, message) is asked about each one, if set
    """

    def __init__(self, a, b, delay=0):
        self.a, self.b, self.delay = a, b, delay
        self.lose = None
        self.frames = 0
        self._sessions = 0
        self._way = []          # (frame it arrives, to, role, message)
        a.pair = b.pair = self

    def __getitem__(self, which):
        return {"a": self.a, "b": self.b}[which]

    def close(self):
        for game in (self.a, self.b):
            game.pair = None
            game.close()

    # keys, or (keys, touch)
    def frame(self, keys_a=0, keys_b=0):
        for game, keys in ((self.a, keys_a), (self.b, keys_b)):
            DS.frame(game, *(keys if isinstance(keys, tuple) else (keys,)))
        self.frames += 1
        for sender, to in ((self.a, self.b), (self.b, self.a)):
            for message in sender.sent():
                if sender.role and to.role and not (self.lose and self.lose(sender, message)):
                    self._way.append((self.frames + self.delay, to, sender.role, message))
        # In order, also when the delay just got shorter
        while self._way and self._way[0][0] <= self.frames:
            _, to, role, message = self._way.pop(0)
            to.deliver(role, message)

    def run(self, frames, keys_a=0, keys_b=0):
        for _ in range(frames):
            self.frame(keys_a, keys_b)

    def until(self, what, condition, timeout, keys_a=0, keys_b=0):
        for _ in range(timeout):
            if condition():
                return
            self.frame(keys_a, keys_b)
        raise TimeoutError("%s didn't happen in %d frames" % (what, timeout))

    # ---- the online game ----
    def connect(self):
        """Whoever isn't in the online game joins it"""
        self._sessions += 1
        for role, game in ((1, self.a), (2, self.b)):
            if not game.role:
                game.online(self._sessions, role)

    def disconnect(self, which=None):
        """Both leave, or only "a" or "b", while the other stays and waits.
        For a line that just goes dead, set lose instead."""
        for game in (self[which],) if which else (self.a, self.b):
            game.online(0, 0)
        self._way.clear()

    # ---- the consoles ----
    def restart(self, which, save=None, settings=None):
        self[which].restart(save, settings)

    def shown(self, which):
        return self[which].shown()
