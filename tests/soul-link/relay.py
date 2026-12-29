"""A stand-in for the online relay, for tests on one machine.

It speaks the PMRELAY1 lines that the emulator's client side expects (HOST,
JOIN and ACCEPT, with OK, ERR, JOIN and PING replies), worked out from that
client. It is not the community relay's code, whose timeouts may differ.
"""

import itertools
import socket
import threading


class Relay:
    def __init__(self):
        self.lock = threading.RLock()
        self.rooms = {}             # code -> {"ctl", "ver", "tickets"}
        self.codes = ("ROOM%d" % i for i in itertools.count(1))
        self.tickets = itertools.count(1)
        self.splices = []           # {"guest", "host", "silent"}
        self.sockets = []
        self.server = socket.create_server(("127.0.0.1", 0))
        self.addr = "127.0.0.1:%d" % self.server.getsockname()[1]
        threading.Thread(target=self._accept, daemon=True).start()

    def _accept(self):
        while True:
            try:
                sock, _ = self.server.accept()
            except OSError:
                return
            self.sockets.append(sock)
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            threading.Thread(target=self._serve, args=(sock,), daemon=True).start()

    @staticmethod
    def _line(sock):
        data = b""
        while not data.endswith(b"\n"):
            b = sock.recv(1)
            if not b or len(data) > 300:
                return None
            data += b
        return data.decode("utf-8", "replace").split()

    def _serve(self, sock):
        try:
            words = self._line(sock)
            if not words or words[0] != "PMRELAY1":
                sock.close()
            elif words[1] == "HOST":
                self._host(sock, words[2])
            elif words[1] == "JOIN":
                self._join(sock, words[2], words[3])
            elif words[1] == "ACCEPT":
                self._accept_ticket(sock, words[2], int(words[3]))
        except OSError:
            sock.close()

    def _host(self, sock, version):
        with self.lock:
            code = next(self.codes)
            self.rooms[code] = {"ctl": sock, "ver": version, "tickets": {}}
        sock.sendall(b"OK %s\n" % code.encode())
        while self._line(sock) is not None:     # PONGs, until the host leaves
            pass
        with self.lock:
            self.rooms.pop(code, None)
        sock.close()

    def _join(self, sock, code, version):
        with self.lock:
            room = self.rooms.get(code)
            error = b"NOROOM" if not room else b"VERSION" if room["ver"] != version else None
            if not error:
                ticket = next(self.tickets)
                room["tickets"][ticket] = sock
                room["ctl"].sendall(b"JOIN %d\n" % ticket)
        if error:
            sock.sendall(b"ERR %s\n" % error)
            sock.close()

    def _accept_ticket(self, sock, code, ticket):
        with self.lock:
            guest = self.rooms[code]["tickets"].pop(ticket)
            splice = {"guest": guest, "host": sock, "silent": False}
            self.splices.append(splice)
        guest.sendall(b"OK\n")
        sock.sendall(b"OK\n")
        for a, b in (("guest", "host"), ("host", "guest")):
            threading.Thread(target=self._copy, args=(splice, a, b), daemon=True).start()

    def _copy(self, splice, a, b):
        try:
            while True:
                data = splice[a].recv(65536)
                if not data:
                    break
                splice[b].sendall(data)
        except OSError:
            pass
        self._cut(splice["guest"])
        if not splice["silent"]:
            self._cut(splice["host"])

    @staticmethod
    def _cut(sock):
        try:
            sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass

    def cut_guests(self):
        """The players' links drop, but the host's room stays."""
        with self.lock:
            for splice in self.splices:
                self._cut(splice["guest"])
                self._cut(splice["host"])
            self.splices.clear()

    def cut_guest_silently(self):
        """The guest's link drops, and nothing tells the host."""
        with self.lock:
            splice = self.splices[-1]
            splice["silent"] = True
            self._cut(splice["guest"])

    def cut_host_room(self):
        """The host's link to the relay drops, which also ends its room."""
        with self.lock:
            for room in self.rooms.values():
                self._cut(room["ctl"])

    def close(self):
        self.server.close()
        for sock in self.sockets:
            self._cut(sock)
            sock.close()
