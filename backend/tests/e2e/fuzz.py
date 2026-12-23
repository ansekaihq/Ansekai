"""Broken and random requests over the network against the real server, like an attacker would send them, while it has to stay up.

Runs only when named: python3 tests/e2e build/ansekai fuzz. FUZZ_SECONDS sets how long (300), FUZZ_OUT where the findings go.
"""
import json
import os
import random
import re
import socket
import struct
import tempfile
import threading
import time
from collections import Counter
from pathlib import Path

from clients import Socket
from harness import *  # noqa: F401,F403

SOURCE = Path(__file__).resolve().parents[2] / "src"
WORKERS = 12

# Every path and every name a route reads, taken from the code so a new route is fuzzed without touching this
PATHS = sorted({match for file in SOURCE.rglob("*.cpp") for match in re.findall(r'"(/api/[a-zA-Z0-9_/.-]*)"', file.read_text())})
FIELDS = sorted({match for file in SOURCE.rglob("*.cpp")
                 for match in re.findall(r'(?:value|contains|query_value|find)\("([a-zA-Z][a-zA-Z0-9_]*)"|\["([a-zA-Z][a-zA-Z0-9_]*)"\]', file.read_text())
                 for match in match if match})

# Text that broke parsers before somewhere: sizes, encodings, paths, queries, formats. Addresses stay on this machine or on names that never resolve
TEXTS = ["", " ", "a", "0", "-1", "null", "true", "{}", "[]", "\x00", "\u0000x", "é", "\U0001F600", "퟿", "a" * 70000, "../../../../etc/passwd", "..\\..\\x",
         "%00", "%zz", "%", "' OR 1=1 --", "\"; DROP TABLE users; --", "${jndi:ldap://x.invalid/a}", "<script>alert(1)</script>", "\r\nX-Injected: 1",
         "00000000-0000-0000-0000-000000000000", "ffffffff-ffff-ffff-ffff-ffffffffffff", "not-a-uuid", "http://127.0.0.1:1/", "https://x.invalid/",
         "ansekai_dk_" + "0" * 48, "ansekai-join:000000000000:" + "0" * 64 + ":" + "0" * 64 + ":http://127.0.0.1", "bytes=0-", "bytes=-1", "bytes=5-1", "bytes=0-18446744073709551615",
         "bytes=99999999999999999999-", "*", "\t", "a\nb", "1e400", "NaN", "-0", "0x10", "+1", "1" * 400]
NUMBERS = [0, 1, -1, 2, 7, 255, 256, 65535, 65536, 2 ** 31 - 1, 2 ** 31, -2 ** 31, 2 ** 53, 2 ** 63 - 1, 2 ** 63, -2 ** 63, 2 ** 64, 10 ** 30, 0.5, -0.0, 1e308, -1e308, 5e-324]
METHODS = ["GET", "POST", "POST", "POST", "PUT", "DELETE", "OPTIONS", "HEAD", "PATCH", "BREW"]
# A room that sends back what it is told, so what a player sends is written out again too
ROOM = """
ansekai.on("message", function(ctx, player, message)
  ansekai.room.send(player, message)
  ansekai.room.broadcast({ from = player, said = message })
end)
"""

CONTENT_TYPES = ["application/json", "application/json", "text/plain", "application/octet-stream", "multipart/form-data; boundary=x", "", "application/json; charset=utf-7"]


class Fuzzer:
    def __init__(self, admin, path, out):
        self.admin = admin
        self.path = path
        self.out = out
        self.random = random.Random(int(os.environ.get("FUZZ_SEED", time.time_ns())))
        self.lock = threading.Lock()
        self.sent = 0
        self.statuses = Counter()
        self.errors = {}  # A path that answered 500, with the first request that did it
        self.stopped = None
        self.recent = []
        self.owner_number = 0
        self.fixtures()
        self.methods = self.learn_methods()

    # The methods a path takes, asked once: a request with a method the path doesn't take never reaches its route
    def learn_methods(self):
        methods = {}

        for path in PATHS:
            taken = [method for method in ("GET", "POST", "PUT", "DELETE") if call(method, path, {} if method != "GET" else None, cookie=self.owner)[0] != 405]
            methods[path] = taken or ["GET", "POST"]

        return methods

    # An account, a game with guests and a guest, made again when a request of the fuzzer took them away
    def fixtures(self):
        self.owner_number += 1
        self.owner = new_account(f"fuzz.owner{self.owner_number}@example.com")
        give_plan(self.owner, "studio")
        self.game = json.loads(create_game(self.owner, f"Fuzz {self.owner_number}")[2])["game"]["id"]
        self.key = game_detail(self.owner, self.game)["apiKey"]
        call("POST", "/api/game/auth-method", {"gameId": self.game, "method": "guest", "enabled": True}, cookie=self.owner)
        status, _, text = call("POST", "/api/players/guest", {}, extra={"X-Ansekai-Key": self.key})
        self.player = json.loads(text).get("token", "") if status == 201 else ""

        # A room the players of the fuzzer join, its sockets take the messages
        def panel(path, body):
            status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": self.game, **body}, cookie=self.owner)
            return status, json.loads(text) if text else {}

        status, made = panel("templates/create", {"name": "fuzz", "source": ROOM, "tickRate": 8, "maxPlayers": 64})
        panel("templates/publish", {"templateId": made.get("id", "")})
        self.room_id = panel("open", {"template": "fuzz"})[1].get("id", "")

    def value(self, depth=0):
        pick = self.random.random()

        if depth > 3 or pick < 0.3:
            return self.random.choice(TEXTS + [self.game, self.key])
        if pick < 0.55:
            return self.random.choice(NUMBERS)
        if pick < 0.65:
            return self.random.choice([None, True, False])
        if pick < 0.8:
            return [self.value(depth + 1) for _ in range(self.random.randint(0, 4))]
        if pick < 0.82:
            # Deeper than any route takes
            deep = 0

            for _ in range(self.random.choice([40, 200, 2000])):
                deep = [deep]

            return deep

        return {self.random.choice(FIELDS): self.value(depth + 1) for _ in range(self.random.randint(0, 5))}

    def body(self):
        fields = {self.random.choice(FIELDS): self.value() for _ in range(self.random.randint(0, 8))}

        if self.random.random() < 0.8:
            fields["gameId"] = self.game

        return fields

    def target(self, path):

        if self.random.random() < 0.15:
            path += self.random.choice(["x", "/", "/..", "%2e%2e", "//", "/" + self.game, "?", "#", "%00", ";a"])

        query = [(self.random.choice(FIELDS), self.value(3)) for _ in range(self.random.randint(0, 3))]

        if self.random.random() < 0.7:
            query.append(("gameId" if self.random.random() < 0.5 else "id", self.game))

        text = "&".join(f"{name}={quote(str(value))}" for name, value in query)

        return path + ("?" + text if text else "")

    def headers(self):
        headers = {"Host": "127.0.0.1", "X-Ansekai-Client": f"10.{self.random.randint(0, 255)}.{self.random.randint(0, 255)}.{self.random.randint(1, 254)}"}
        who = self.random.random()

        if who < 0.4:
            headers["Cookie"] = self.owner
        elif who < 0.55:
            headers["Cookie"] = self.admin
            headers["X-Ansekai-Admin"] = self.path
        elif who < 0.6:
            headers["Cookie"] = "ansekai_session=" + self.random.choice(TEXTS)[:200]

        if self.random.random() < 0.4:
            headers["X-Ansekai-Key"] = self.key if self.random.random() < 0.8 else self.random.choice(TEXTS)[:200]
        if self.random.random() < 0.3:
            headers["Authorization"] = "Bearer " + (self.player if self.random.random() < 0.8 else self.random.choice(TEXTS)[:200])
        if self.random.random() < 0.15:
            headers["Range"] = self.random.choice([text for text in TEXTS if "bytes" in text] + TEXTS[:8])[:200]
        if self.random.random() < 0.05:
            headers.update({"Upgrade": "websocket", "Connection": "Upgrade", "Sec-WebSocket-Key": "dGhlIHNhbXBsZSBub25jZQ==", "Sec-WebSocket-Version": "13"})

        return headers

    def request(self):
        path = self.random.choice(PATHS)
        method = self.random.choice(self.methods[path]) if self.random.random() < 0.9 else self.random.choice(METHODS)
        headers = self.headers()
        body = b""

        if method in ("POST", "PUT", "PATCH") or self.random.random() < 0.05:
            body = json.dumps(self.body()).encode() if self.random.random() < 0.85 else self.random.randbytes(self.random.randint(0, 2000))
            headers["Content-Type"] = self.random.choice(CONTENT_TYPES)

        headers.setdefault("Connection", "close")
        headers["Content-Length"] = str(len(body))
        head = f"{method} {self.target(path)} HTTP/1.1\r\n" + "".join(f"{name}: {value}\r\n" for name, value in headers.items()) + "\r\n"

        return head.encode("utf-8", "surrogatepass") + body

    # Bytes of a real request with a few changed, what a parser sees from a broken or hostile client
    def mutate(self, data):
        data = bytearray(data)

        for _ in range(self.random.randint(1, 8)):
            kind = self.random.random()
            at = self.random.randint(0, max(len(data) - 1, 0))

            if kind < 0.3 and data:
                data[at] = self.random.randint(0, 255)
            elif kind < 0.5:
                data[at:at] = self.random.choice([b"\r\n", b"\r\n\r\n", b"\x00", b" ", b":", b"Content-Length: 99999999\r\n", b"Transfer-Encoding: chunked\r\n",
                                                  b"Content-Length: -1\r\n", b"Content-Length: 18446744073709551616\r\n", self.random.randbytes(16)])
            elif kind < 0.7:
                del data[at:at + self.random.randint(1, 64)]
            elif kind < 0.85:
                data[at:at] = data[at:at + self.random.randint(1, 256)] * self.random.randint(1, 50)
            else:
                data = data[:at]

        return bytes(data)

    def send(self, data, port=PORT, read=True):
        # A request a broken length keeps waiting for its body gets no answer, a second is plenty for the rest
        with socket.create_connection(("127.0.0.1", port), timeout=1) as connection:
            # A part now and the rest later, the server must not take half a request for a whole one
            if self.random.random() < 0.1 and len(data) > 2:
                cut = self.random.randint(1, len(data) - 1)
                connection.sendall(data[:cut])
                time.sleep(0.02)
                data = data[cut:]

            connection.sendall(data)

            if not read:
                return b""

            answer = b""

            try:
                while len(answer) < 64:
                    chunk = connection.recv(4096)

                    if not chunk:
                        break

                    answer += chunk
            except (socket.timeout, ConnectionResetError):
                pass

            return answer

    # A value in the binary format of rooms, with what a hostile client puts in: vectors of NaN, deep lists, wrong lengths
    def wire(self, depth=0):
        def varint(value):
            out = b""

            while True:
                byte = value & 0x7F
                value >>= 7

                if not value:
                    return out + bytes([byte])

                out += bytes([byte | 0x80])

        def text(value):
            data = value.encode("utf-8", "surrogatepass")
            return varint(len(data)) + data

        pick = self.random.random()

        if depth > 40 or pick < 0.15:
            return bytes([self.random.choice([0, 1, 2])])
        if pick < 0.3:
            number = self.random.choice([0, 1, -1, 2 ** 62, -2 ** 62, 2 ** 63 - 1])
            return b"\x03" + varint(((number << 1) ^ (number >> 63)) & (2 ** 64 - 1))
        if pick < 0.4:
            return b"\x04" + struct.pack("<d", self.random.choice([0.5, -0.0, float("inf"), float("-inf"), float("nan"), 1e308]))
        if pick < 0.5:
            return b"\x05" + text(self.random.choice(TEXTS)[:300])
        if pick < 0.65:
            parts = [self.random.choice([1.0, -0.0, float("inf"), float("nan"), 3.4e38, 1e-45]) for _ in range(3)]
            return b"\x08" + struct.pack("<fff", *parts)
        if pick < 0.8:
            items = [self.wire(depth + 1) for _ in range(self.random.randint(0, 4))]
            return b"\x06" + varint(len(items) + self.random.choice([0, 0, 0, 1, 1000])) + b"".join(items)
        if pick < 0.9:
            # Deeper than a value may be
            return b"\x06\x01" * self.random.choice([33, 40, 500]) + b"\x00"

        entries = [text(self.random.choice(FIELDS + ["kind", "x", ""])) + self.wire(depth + 1) for _ in range(self.random.randint(0, 4))]
        return b"\x07" + varint(len(entries)) + b"".join(entries)

    def room_message(self):
        pick = self.random.random()

        if pick < 0.45:
            body = {"id": self.random.choice([1, "x", None, 2 ** 64, [1]]), "type": self.random.choice(["message", "hello", "ack", "pong", "leave", self.value()]),
                    "data": self.value()}
            return 1, json.dumps(body).encode()
        if pick < 0.9:
            kind = self.random.choice([0x81, 0x82, 0x83, 0x84, 0x91, 0x00, 0xFF])
            body = bytes([kind])

            if kind == 0x81:
                body += bytes([self.random.randint(0, 255)]) + bytes([7]) + b"message" + self.wire()
            elif kind in (0x83, 0x84):
                body += self.random.randbytes(self.random.randint(0, 12))
            else:
                body += self.wire()

            return 2, body if self.random.random() < 0.8 else self.mutate(body)

        return self.random.choice([1, 2, 8, 9, 10, 0, 3]), self.random.randbytes(self.random.randint(0, 300))

    # A player joins the room and sends what a broken or hostile client would, the room has to keep running
    def play_room(self):
        status, _, text = call("POST", "/api/rooms/join", {"room": self.room_id}, extra={"X-Ansekai-Key": self.key, "Authorization": f"Bearer {self.player}"})

        if status != 200:
            return

        sock = Socket(None, ticket=json.loads(text)["ticket"])

        try:
            if sock.status != 101:
                return

            sock.socket.settimeout(1)
            sock.socket.sendall(sock.frame(1, json.dumps({"id": 1, "type": "hello"}).encode()))

            for _ in range(self.random.randint(1, 30)):
                opcode, payload = self.room_message()
                sock.socket.sendall(sock.frame(opcode, payload))

            try:
                sock.socket.recv(65536)
            except (socket.timeout, OSError):
                pass
        finally:
            sock.socket.close()

    def one(self):
        pick = self.random.random()

        if pick < 0.15 and self.room_id:
            self.play_room()
            return

        if pick < 0.03:
            # Game ports that aren't HTTP get noise too, TCP and UDP of the link, gossip and calls of members
            port = self.random.choice([TCP_PORT, TLS_PORT, PEER_PORT])
            self.send(self.random.randbytes(self.random.randint(1, 4000)), port, read=False)
            return
        if pick < 0.05:
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
                udp.sendto(self.random.randbytes(self.random.randint(1, 1400)), ("127.0.0.1", self.random.choice([UDP_PORT, GOSSIP_PORT, TLS_PORT])))
            return

        data = self.request()

        if pick < 0.35:
            data = self.mutate(data)

        answer = self.send(data)
        status = re.match(rb"HTTP/1\.[01] (\d{3})", answer)

        with self.lock:
            self.statuses[status.group(1).decode() if status else "none"] += 1

        if status and status.group(1) == b"500":
            path = data.split(b" ", 2)[1].split(b"?")[0].decode("utf-8", "replace") if data.count(b" ") >= 2 else "?"

            with self.lock:
                if path not in self.errors:
                    self.errors[path] = data
                    (self.out / f"error-{len(self.errors)}.bin").write_bytes(data)

    def worker(self, until):
        while time.time() < until and self.stopped is None:
            try:
                self.one()
            except (ConnectionRefusedError, ConnectionResetError, BrokenPipeError, socket.timeout, OSError):
                pass

            with self.lock:
                self.sent += 1

    # The server has to answer a plain request all along, one that doesn't is the finding
    def watch(self, until):
        while time.time() < until and self.stopped is None:
            time.sleep(2)

            try:
                if call("GET", "/api/hello")[0] != 200:
                    raise OSError("not 200")
            except OSError as error:
                self.stopped = f"the server stopped answering after {self.sent} requests: {error}"
                return

            # A request of the fuzzer can take the account away, like deleting it or changing its password
            try:
                if call("GET", "/api/auth/me", cookie=self.owner)[0] != 200:
                    self.fixtures()
            except OSError:
                pass

    def run(self, seconds):
        until = time.time() + seconds
        threads = [threading.Thread(target=self.worker, args=(until,), daemon=True) for _ in range(WORKERS)]
        watcher = threading.Thread(target=self.watch, args=(until,), daemon=True)

        for thread in threads + [watcher]:
            thread.start()

        for thread in threads + [watcher]:
            thread.join()


def quote(text):
    return "".join(character if character.isalnum() or character in "-_.~" else "".join(f"%{byte:02X}" for byte in character.encode("utf-8", "surrogatepass")) for character in text)


def test_network_fuzz(admin, path):
    out = Path(os.environ.get("FUZZ_OUT") or tempfile.mkdtemp(prefix="ansekai-fuzz-"))
    out.mkdir(parents=True, exist_ok=True)
    fuzzer = Fuzzer(admin, path, out)
    seconds = int(os.environ.get("FUZZ_SECONDS", "300"))

    print(f"  fuzzing {len(PATHS)} paths with {len(FIELDS)} names for {seconds} s, findings go to {out}", flush=True)
    fuzzer.run(seconds)
    print(f"  {fuzzer.sent} requests, {len(fuzzer.errors)} paths answered 500", flush=True)
    print("  answers: " + ", ".join(f"{status} {count}" for status, count in fuzzer.statuses.most_common()), flush=True)

    for name in sorted(fuzzer.errors):
        print(f"    500 on {name}")

    check(fuzzer.stopped is None, fuzzer.stopped)
    check(not fuzzer.errors, f"no route answers 500 to what a client sends, the requests are in {out}")
