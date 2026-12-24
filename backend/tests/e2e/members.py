"""A member that is broken or in wrong hands: what it answers, how it reads, what it says in gossip and what it still hears once it is out."""
import hashlib
import hmac
import http.client
import http.server
import json
import os
import socket
import threading
import time

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey

from harness import *  # noqa: F401,F403
from network import signed_by


def raw_public(private):
    return private.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw).hex()


class Member:
    """A server of the network the test plays: it joined with a code and has its own key, its answers and its silence are up to the test."""

    def __init__(self, admin, path, region):
        self.port = PORT + 50
        self.name = f"http://127.0.0.1:{self.port}"
        self.region = region
        self.key = Ed25519PrivateKey.generate()
        self.private = self.key.private_bytes(serialization.Encoding.Raw, serialization.PrivateFormat.Raw, serialization.NoEncryption()).hex()
        self.answer = lambda path: (200, [("Content-Type", "application/json")], b"{}")
        self.requests = []   # The calls that came over HTTP
        self.packets = []    # The messages of gossip that came
        self.links = []      # The connections of other members on the peer port
        self.peer = 0        # The port it tells for them, 0 while it has none
        self.incarnation = int(time.time() * 1000)
        self.running = True
        self.quiet = False   # Says and answers nothing in gossip

        code = join_code(admin, path)
        self.network = code.split(":")[1]
        body = {"protocol": {"oldest": 2, "newest": 3}, "memberKey": raw_public(self.key), "network": self.network, "invite": code.split(":")[2], "name": self.name,
                "region": region, "gossipPort": self.port + 5}
        status, _, text = call("POST", "/api/network/join", body)
        check(status == 200, f"the member joins, got {status} {text}")
        joined = json.loads(text)
        self.gossip_key, self.certificate = joined["gossipKey"], joined["certificate"]

        member = self

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def serve(self):
                size = int(self.headers.get("Content-Length") or 0)
                self.rfile.read(size)
                member.requests.append(f"{self.command} {self.path}")
                answer = member.answer(self.path)

                if answer is None:
                    return self.endless()

                status, headers, body = answer
                self.send_response_only(status)

                for name, value in headers:
                    self.send_header(name, value)

                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def endless(self):
                # Bytes until the other side has enough
                self.send_response_only(200)
                self.send_header("Content-Type", "application/json")
                self.end_headers()
                self.close_connection = True
                member.sent = 0

                try:
                    while member.running and member.sent < 2 ** 31:
                        self.wfile.write(b" " * 65536)
                        member.sent += 65536
                except OSError:
                    pass

            do_GET = do_POST = serve

            def log_message(self, *_):
                pass

        self.http = http.server.ThreadingHTTPServer(("127.0.0.1", self.port), Handler)
        self.http.daemon_threads = True
        self.udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.udp.bind(("127.0.0.1", self.port + 5))
        self.udp.settimeout(0.2)
        self.tcp = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.tcp.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.tcp.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
        self.tcp.bind(("127.0.0.1", self.port + 6))
        self.tcp.listen(64)

        for work in (self.http.serve_forever, self.gossip, self.take_links):
            threading.Thread(target=work, daemon=True).start()

    def close(self):
        self.running = False
        self.http.shutdown()
        self.http.server_close()
        self.udp.close()
        self.tcp.close()

        for link in self.links:
            link.close()

    def itself(self):
        stamp = signed_by(self.private, f"ansekai-alive\n{self.network}\n{self.name}\n{self.incarnation}\n{self.port + 5}".encode()).decode()
        return {"n": self.name, "r": "node", "g": self.region, "p": self.port + 5, "s": "alive", "i": self.incarnation, "c": self.certificate, "k": stamp,
                "v": {"software": "1.19.0", "oldest": 2, "newest": 3, "peer": self.peer}}

    def say(self, message, first=None):
        # One packet of gossip in the second format, it starts with the member itself
        body = json.dumps({"f": self.name, "ts": int(time.time() * 1000), "u": [first or self.itself()], **message}).encode()
        head = b"\x02"
        signature = signed_by(self.private, self.network.encode() + head + body)
        mac = hmac.new(self.gossip_key.encode(), self.network.encode() + head + signature + body, hashlib.sha256).digest()[:16]
        self.udp.sendto(head + mac + signature + body, ("127.0.0.1", GOSSIP_PORT))

    def gossip(self):
        last = 0

        while self.running:
            if not self.quiet and time.time() - last > 1:
                last = time.time()
                self.say({"t": "ping", "q": 1})

            try:
                data = self.udp.recvfrom(65536)[0]
            except socket.timeout:
                continue
            except OSError:
                return

            message = json.loads(data[17 + 128:])
            self.packets.append((len(data), message))

            if message["t"] == "ping" and not self.quiet:
                self.say({"t": "ack", "q": message["q"]})

    def hello(self):
        """A connection to the peer port of the main with the hello of this member, and whether it was taken."""
        now = int(time.time())
        nonce = os.urandom(8).hex()
        exchange = raw_public(X25519PrivateKey.generate())
        signature = signed_by(self.private, f"peer-hello-2\n{self.network}\n{self.name}\n{now}\n{nonce}\n{exchange}".encode())
        connection = socket.create_connection(("127.0.0.1", PEER_PORT), timeout=3)
        connection.sendall(b"AKP2" + bytes([len(self.name)]) + self.name.encode() + now.to_bytes(8) + nonce.encode() + exchange.encode() + signature)

        try:
            return connection, connection.recv(4) == b"AKP2"
        except OSError:
            return connection, False

    def take_links(self):
        # The hello of a real member, the calls that follow are never read
        while self.running:
            try:
                link = self.tcp.accept()[0]
            except OSError:
                return

            self.links.append(link)

            try:
                link.settimeout(3)
                hello = b""

                while len(hello) < 5 or len(hello) < 5 + hello[4] + 8 + 16 + 64 + 128:
                    hello += link.recv(4096)

                rest = hello[5 + hello[4] + 8:]
                client_nonce, client_exchange = rest[:16], rest[16:80]
                nonce = os.urandom(8).hex().encode()
                exchange = raw_public(X25519PrivateKey.generate()).encode()
                signed = b"peer-welcome-2\n" + self.network.encode() + b"\n" + self.name.encode() + b"\n" + client_nonce + nonce + b"\n" + client_exchange + b"\n" + exchange
                link.sendall(b"AKP2" + nonce + exchange + signed_by(self.private, signed))
            except OSError:
                pass


def wait_for(condition, what, seconds=15):
    ending = time.time() + seconds

    while time.time() < ending:
        if condition():
            return

        time.sleep(0.2)

    check(False, what)


def test_broken_member(admin, path):
    head = {"X-Ansekai-Admin": path}
    give_plan(admin, "live")
    member = Member(admin, path, "Faraway")

    def listed():
        members = json.loads(call("GET", "/api/admin/network", cookie=admin, extra=head)[2])["members"]
        return next((item for item in members if item["name"] == member.name), {})

    def newer(kind, since):
        return [message for _, message in member.packets[since:] if message["t"] == kind]

    def panel(route, body=None):
        # Like call, but it waits as long as a call to a server that hangs may take
        started = time.time()
        connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=60)

        try:
            connection.request("POST" if body is not None else "GET", route, json.dumps(body) if body is not None else None,
                               {"Cookie": admin, "Content-Type": "application/json", **PANEL})
            answer = connection.getresponse()
            return answer.status, answer.headers, answer.read().decode(), time.time() - started
        finally:
            connection.close()

    try:
        wait_for(lambda: listed().get("status") == "alive" and listed()["lastSeen"] > 0, "the main hears the member")
        member.answer = lambda path: (201 if path == "/api/network/games" else 200, [("Content-Type", "application/json")], b"{}")
        status, _, text = call("POST", "/api/games", {"name": "Faraway Game", "region": "Faraway"}, cookie=admin)
        game = json.loads(text)["game"]
        check(status == 201 and any(item.startswith("POST /api/network/games") for item in member.requests), f"a game opens on it, got {status} {text}")
        page = f"/api/game?id={game['id']}"
        key = main_sql(f"SELECT api_key FROM games WHERE id = '{game['id']}'")

        # What a node answers is shown under the address of the main: data and nothing else, whatever the node calls it
        member.answer = lambda path: (200, [("Content-Type", "application/json"), ("Set-Cookie", "session=stolen"), ("Location", "https://evil.example")], b'{"game":{"name":"x"}}')
        status, headers, text, _ = panel(page)
        check(status == 200 and text == '{"game":{"name":"x"}}' and headers["Content-Type"] == "application/json" and headers["X-Content-Type-Options"] == "nosniff"
              and "sandbox" in headers["Content-Security-Policy"] and headers["Set-Cookie"] is None and headers["Location"] is None, f"an answer goes on as data, got {dict(headers)}")
        page_of_node = b"<script>alert(document.domain)</script>"

        for kind in ("text/html", "text/html; charset=utf-8", "image/svg+xml", "application/xhtml+xml", "text/javascript", "application/json, text/html"):
            member.answer = lambda path, kind=kind: (200, [("Content-Type", kind)], page_of_node)
            status, headers, text, _ = panel(page)
            check(status == 502 and "script" not in text and headers["Content-Type"] == "application/json", f"{kind!r} of a node never reaches the browser, got {status} {text}")

        member.answer = lambda path: (302, [("Content-Type", "application/json"), ("Location", "https://evil.example")], b"{}")
        check(panel(page)[0] == 502, "a node sends nobody somewhere else")
        member.answer = lambda path: (200, [("Content-Type", "application/octet-stream")], page_of_node)
        status, headers, text, _ = panel(f"/api/game/world/file?id={game['id']}&version=1")
        check(status == 200 and headers["Content-Type"] == "application/octet-stream" and headers["Content-Disposition"] == "attachment" and headers["X-Content-Type-Options"] == "nosniff",
              f"the bytes of a file are for saving, got {status} {dict(headers)}")

        # An answer that never ends is cut off, long before its time is over
        member.sent = 0
        member.answer = lambda path: None
        status, _, text, took = panel(page)
        check(status == 503 and json.loads(text)["error"] == "node_down", f"an answer without an end is none, got {status}")
        time.sleep(0.5)
        check(member.sent < 64 * 1024 * 1024, f"the main took {member.sent >> 20} MB of it")

        # A member that takes calls on its peer port and then stops reading. The calls end in time, also the ones behind the one that writes,
        # and a change that may have arrived isn't sent a second time
        member.answer = lambda path: (200, [("Content-Type", "application/json")], b'{"over":"http"}')
        check(panel(page)[0] == 200, "it answers again")
        member.peer = member.port + 6
        member.incarnation += 1
        wait_for(lambda: listed().get("peerPort") == member.peer, "the main hears of its peer port")
        since = len(member.requests)
        took = []
        body = {"gameId": game["id"], "name": "big", "source": "x" * 600_000}
        callers = [threading.Thread(target=lambda: took.append(panel("/api/game/plugins/save", body))) for _ in range(14)]

        for caller in callers:
            caller.start()

        # One address has half of the threads, somebody at another one doesn't wait behind these calls
        time.sleep(0.5)
        asked = time.time()
        status = call("GET", "/api/games", cookie=admin, extra={"X-Ansekai-Client": "203.0.113.9"})[0]
        check(time.time() - asked < 2, f"the main goes on meanwhile, got {status} after {time.time() - asked:.1f} s")

        for caller in callers:
            caller.join(60)

        check(len(took) == 14 and max(item[3] for item in took) < 20, f"every call ended in time, got {[round(item[3], 1) for item in took]}")
        check(member.links, "the calls went to the peer port")
        check({item[0] for item in took} <= {200, 503}, f"each one was answered over HTTP or says that the server is down, got {[item[0] for item in took]}")
        sent = [item for item in member.requests[since:] if "plugins/save" in item]
        check(len(sent) == sum(item[0] == 200 for item in took), f"a call that may have arrived isn't sent again, {len(sent)} came over HTTP")

        member.peer = 0
        member.incarnation += 1
        wait_for(lambda: not listed().get("peerPort"), "the main forgets its peer port")
        time.sleep(10)  # The main leaves it alone for a while after calls without an answer

        # Gossip: a field of another type is no news, and ends nothing
        first = member.itself()

        for name, value in (("name", 5), ("role", None), ("region", ["x"]), ("issued", "x"), ("signature", {}), ("key", 5), ("keySignature", 7)):
            member.say({"t": "sync", "x": [{**first, "n": "http://other.test", "c": {**member.certificate, name: value}}]})
            member.say({"t": "sync"}, first={**first, "c": {**member.certificate, name: value}})

        member.say({"t": "sync", "x": [{**first, "v": {"software": 5, "oldest": "x", "newest": [], "peer": -1, "update": "x", "rooms": {}}}, 7, "x", None, [], {"n": 5}]})
        since = len(member.packets)
        wait_for(lambda: newer("ack", since), "the main still answers", 5)

        # Its own certificate leaves the packets of the main once the member has it, news of others takes the room
        wait_for(lambda: any("c" not in message["u"][0] for _, message in member.packets[-20:]), "the main knows that the member has its certificate", 20)
        since = len(member.packets)
        newcomer = {"protocol": {"oldest": 2, "newest": 3}, "memberKey": raw_public(Ed25519PrivateKey.generate()), "network": member.network,
                    "invite": join_code(admin, path).split(":")[2], "name": "http://127.0.0.1:9", "region": "Faraway", "gossipPort": 9}
        check(call("POST", "/api/network/join", newcomer)[0] == 200, "another server joins")

        def told(name, kind=None):
            # The x of a request to ping somebody is a name
            return [item for _, message in member.packets[since:] for item in message.get("u", [])[1:] + (message["x"] if isinstance(message.get("x"), list) else [])
                    if isinstance(item, dict) and item["n"] == name and "c" in item and kind in (None, message["t"])]

        wait_for(lambda: told(newcomer["name"]), "the news of it comes with its certificate")
        check(max(size for size, _ in member.packets) <= 1400, f"every packet fits in a frame, the longest has {max(size for size, _ in member.packets)} bytes")

        # A name this server doesn't know is asked for, and one it knows is told with its certificate
        since = len(member.packets)
        member.say({"t": "sync", "x": [{"n": "http://nobody.test", "r": "node", "g": "Faraway", "p": 9, "s": "alive", "i": 1}]})
        wait_for(lambda: any("http://nobody.test" in message["x"] for message in newer("who", since)), "the main asks for a member it doesn't know", 5)

        # Others say that the main is down with a higher number than it has now, from before its clock went back: it goes on above that
        since = len(member.packets)
        ahead = int(time.time() * 1000) + 3600_000
        member.say({"t": "sync", "x": [{"n": MAIN_NAME, "r": "main", "g": "", "p": GOSSIP_PORT, "s": "dead", "i": ahead}]})
        wait_for(lambda: any(message["u"][0]["i"] == ahead + 1 for _, message in member.packets[since:]), "the main says it is alive with a higher number", 5)
        wait_for(lambda: main_sql("SELECT gossip_incarnation FROM site_settings") == str(ahead + 1), "and writes it down for its next start", 5)
        member.say({"t": "sync", "x": [{"n": MAIN_NAME, "r": "main", "g": "", "p": GOSSIP_PORT, "s": "dead", "i": 2 ** 63 - 1}]})
        time.sleep(1)
        check(main_sql("SELECT gossip_incarnation FROM site_settings") == str(ahead + 1), "but not above one that is made up")

        # One member has sixteen connections at most, and none once it is out
        links = [member.hello() for _ in range(20)]
        check([taken for _, taken in links].count(True) == 16, f"a member has sixteen connections, got {[taken for _, taken in links]}")

        # The admin takes it out: nothing about an account goes there anymore, and nobody is sent there
        player = {"X-Ansekai-Key": key}
        status, _, text = call("POST", "/api/players/login", {"email": "a@b.co", "password": "a good password"}, extra=player)
        check(status == 421 and json.loads(text)["home"] == member.name, "a player is sent to the home of its game")
        member.answer = lambda path: (200, [("Content-Type", "application/json")], b"{}")
        answer = panel(page)
        check(answer[0] == 200, f"the panel reaches the game, got {answer[0]} {answer[2]} for the member {listed()}")
        check(json.loads(panel("/api/game/ticket", {"gameId": game["id"]})[2])["url"] == member.name, "and has a ticket for its home")
        status, _, text = call("POST", "/api/admin/network/remove", {"name": member.name}, cookie=admin, extra=head)
        check(status == 200 and json.loads(text)["games"] == 1, f"the admin takes the server out, got {status} {text}")
        member.requests.clear()

        def closed(connection):
            try:
                connection.settimeout(0.05)

                while connection.recv(4096):
                    pass

                return True
            except TimeoutError:
                return False
            except OSError:
                return True

        wait_for(lambda: all(closed(link) for link, _ in links), "its connections close", 5)
        check(member.hello()[1] is False, "and it opens no new one")

        for route, body in ((page, None), ("/api/game/ticket", {"gameId": game["id"]}), ("/api/game/plugins/create", {"gameId": game["id"], "name": "x"})):
            status, _, text, _ = panel(route, body)
            check(status == 503 and json.loads(text)["error"] == "node_down", f"{route} doesn't reach it anymore, got {status} {text}")

        check(next(item for item in json.loads(call("GET", "/api/games", cookie=admin)[2])["games"] if item["id"] == game["id"])["down"] is True, "the panel shows the game as down")

        for route, body in (("/api/players/login", {"email": "a@b.co", "password": "a good password"}), ("/api/storage/file", None), ("/api/network/home", None)):
            status, headers, text = call("POST" if body else "GET", route, body, extra=player)
            check(status == 503 and member.name not in (headers["Location"] or "") and "ticket" not in text, f"a player isn't sent there by {route}, got {status} {text}")

        # A change of the account is for the homes of its games, the jobs of the main try every ten seconds
        give_plan(admin, "studio")
        give_plan(admin, "live")
        time.sleep(12)
        check(member.requests == [], f"and it hears nothing by itself, got {member.requests}")
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = 'http://127.0.0.1:9'")
        main_sql(f"DELETE FROM games WHERE home = '{member.name}'")
