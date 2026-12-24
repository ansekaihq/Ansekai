"""A member that is broken or in wrong hands: what it answers, how it reads, what it says in gossip and what it still hears once it is out."""
import asyncio
import hashlib
import hmac
import http.client
import http.server
import json
import os
import socket
import ssl
import subprocess
import sys
import threading
import time

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey

from harness import *  # noqa: F401,F403
from network import member_call, signed_by


def raw_public(private):
    return private.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw).hex()


class Member:
    """A server of the network the test plays: it joined with a code and has its own key, its answers and its silence are up to the test."""

    def __init__(self, admin, path, region, offset=50):
        self.port = PORT + offset
        self.name = f"http://127.0.0.1:{self.port}"
        self.region = region
        self.key = Ed25519PrivateKey.generate()
        self.private = self.key.private_bytes(serialization.Encoding.Raw, serialization.PrivateFormat.Raw, serialization.NoEncryption()).hex()
        self.answer = lambda path: (200, [("Content-Type", "application/json")], b"{}")
        self.requests = []   # The calls that came over HTTP
        self.packets = []    # The messages of gossip that came
        self.links = []      # The connections of other members on the peer port
        self.calls = 0       # Calls it took there and never answered
        self.peer = 0        # The port it tells for them, 0 while it has none
        self.incarnation = int(time.time() * 1000)
        self.running = True
        self.quiet = False   # Says and answers nothing in gossip
        self.hangs_up = False  # Takes a call on its peer port and goes away before it answers
        self.software = "1.19.0"
        self.newest = 3      # The newest format of calls and gossip it speaks, 2 is a build of 1.18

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

        # The thread that waits for a connection holds the port until it wakes up
        try:
            self.tcp.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass

        self.tcp.close()

        for link in self.links:
            link.close()

    def itself(self):
        stamp = signed_by(self.private, f"ansekai-alive\n{self.network}\n{self.name}\n{self.incarnation}\n{self.port + 5}".encode()).decode()
        return {"n": self.name, "r": "node", "g": self.region, "p": self.port + 5, "s": "alive", "i": self.incarnation, "c": self.certificate, "k": stamp,
                "v": {"software": self.software, "oldest": 2, "newest": self.newest, "peer": self.peer}}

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
                    more = link.recv(4096)

                    if not more:
                        raise OSError("the other side went away")

                    hello += more

                rest = hello[5 + hello[4] + 8:]
                client_nonce, client_exchange = rest[:16], rest[16:80]
                nonce = os.urandom(8).hex().encode()
                exchange = raw_public(X25519PrivateKey.generate()).encode()
                signed = b"peer-welcome-2\n" + self.network.encode() + b"\n" + self.name.encode() + b"\n" + client_nonce + nonce + b"\n" + client_exchange + b"\n" + exchange
                link.sendall(b"AKP2" + nonce + exchange + signed_by(self.private, signed))

                if self.hangs_up:
                    self.calls += 1 if link.recv(65536) else 0
                    link.shutdown(socket.SHUT_RDWR)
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

        # The name of its build is cut at a whole letter, the page of the network shows it
        member.software = "ş" * 20 + "x" + "ü" * 40
        member.incarnation += 1
        wait_for(lambda: listed().get("software", "").startswith("şş"), "the page shows the name of its build")
        check(listed()["software"] == "ş" * 20 + "x" + "ü" * 11, f"as far as it goes, got {listed()['software']!r}")
        member.software = "1.19.0"
        member.incarnation += 1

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

        # Each piece of news goes to members picked by chance a few times, all of them may miss this one. A member asks for a name it doesn't know then,
        # and it gets one that is alive: nobody answers under this name, it is suspect a few seconds after it joined
        def known():
            if not told(newcomer["name"]):
                member.say({"t": "who", "x": [newcomer["name"]]})

            return told(newcomer["name"])

        wait_for(known, "the news of it comes with its certificate")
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


def hold_row(game):
    """A session that holds the numbers of a game, every write of its player data waits for them."""
    holder = subprocess.Popen(["psql", *ADMIN, "-d", DATABASE, "-qtA"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    holder.stdin.write(f"BEGIN;\nSELECT 1 FROM game_storage WHERE game_id = '{game}' FOR UPDATE;\n\\echo held\n")
    holder.stdin.flush()

    while holder.stdout.readline().strip() != "held":
        check(holder.poll() is None, "the session of the test holds its row")

    return holder


def let_go(holder):
    holder.stdin.close()
    holder.wait()


def test_member_trips(admin, path):
    # The home of a game runs what a member sends for its rooms once and in order: a trip that comes late or a second time does nothing again
    give_plan(admin, "live")
    member = Member(admin, path, "Faraway", 80)

    def panel(route, body):
        status, _, text = call("POST", route, body, cookie=admin)
        return status, json.loads(text) if text else {}

    def listed():
        members = json.loads(call("GET", "/api/admin/network", cookie=admin, extra={"X-Ansekai-Admin": path})[2])["members"]
        return next((item for item in members if item["name"] == member.name), {})

    try:
        wait_for(lambda: listed().get("status") == "alive" and listed()["lastSeen"] > 0, "the main hears the member")
        member.answer = lambda path: (201, [("Content-Type", "application/json")], b"{}")
        game = json.loads(create_game(admin, "Trips")[2])["game"]["id"]
        key = {"X-Ansekai-Key": game_detail(admin, game)["apiKey"]}
        check(call("POST", "/api/game/auth-method", {"gameId": game, "method": "email_password", "enabled": True}, cookie=admin)[0] == 200, "players")
        player = json.loads(call("POST", "/api/players/register", {"email": "trips@example.com", "password": "a good password"}, extra=key)[2])["player"]["id"]
        template = panel("/api/game/rooms/templates/create", {"gameId": game, "name": "far", "playersOpen": True, "source": ""})[1]["id"]
        check(panel("/api/game/rooms/templates/publish", {"gameId": game, "templateId": template})[0] == 200, "a template")
        check(panel("/api/game/rooms/regions", {"gameId": game, "regions": ["Default", "Faraway"]})[0] == 200, "rooms on the member")

        bodies = []

        # A call that got no answer may have run: the server that hangs up with it doesn't get it a second time over HTTP
        member.peer, member.hangs_up = member.port + 6, True
        member.incarnation += 1
        wait_for(lambda: listed().get("peerPort") == member.peer, "the main hears of its peer port")

        # Another call may be the one it hangs up on, then the main leaves the peer port alone for ten seconds and this one goes over HTTP
        ending = time.time() + 60

        while time.time() < ending:
            member.requests.clear()
            status, body = panel("/api/game/rooms/open", {"gameId": game, "template": "far", "region": "Faraway"})

            if status != 201:
                break

            check(panel("/api/game/rooms/close", {"gameId": game, "roomId": body["id"]})[0] == 200, "the room closes")
            time.sleep(0.1)

        check(status == 503 and body["error"] == "region_unavailable" and member.calls > 0, f"the server took the call and went away, got {status} {body}, {member.calls} calls")
        check(not [item for item in member.requests if item.endswith("/rooms/start")], f"it isn't asked to start the room again, got {member.requests}")
        member.peer, member.hangs_up = 0, False
        member.incarnation += 1
        wait_for(lambda: not listed().get("peerPort"), "the main forgets its peer port")

        # One that said nothing to a start is left alone for ten seconds
        wait_for(lambda: (opened := panel("/api/game/rooms/open", {"gameId": game, "template": "far", "region": "Faraway"}))[0] == 201 and bodies.append(opened[1]) is None,
                 "a room on the member")
        room = bodies[0]["id"]

        def add(path, amount, number=None):
            return {"room": room, "module": "data", "name": "increment", "arguments": [player, path, amount], **({"number": number} if number else {})}

        def put(path, value, number=None):
            return {"room": room, "module": "realtime", "name": "set", "arguments": [path, value], **({"number": number} if number else {})}

        def trip(number, writes=(), calls=(), name="first", **more):
            named = {"trip": {"from": name, "number": number}} if number else {}
            body = {"game": game, **named, "changes": [], "writes": list(writes), "reads": [], "calls": list(calls), "leases": [], **more}
            status, text = member_call(BASE, "/api/network/rooms/batch", body, member.name, signer=member.private)
            return status, json.loads(text)

        def value(key_name):
            return main_sql(f"SELECT value::text FROM player_data WHERE player_id = '{player}' AND key = '{key_name}'").removesuffix(".0")

        def shared(path):
            status, _, text = call("POST", "/api/realtime/get", {"path": path}, extra=key)
            return json.loads(text)["node"]["value"] if status == 200 else None

        check(trip(1, [add("a", 1, 1), add("a", 1, 2)])[0] == 200 and value("a") == "2", f"writes of a trip, got {value('a')}")
        check(trip(2, [add("a", 1, 1), add("a", 1, 2), add("a", 1, 3)])[0] == 200 and value("a") == "3", f"the ones that came before aren't done again, got {value('a')}")
        check(trip(4, [add("a", 1, 4)], [add("b", 1)])[1]["answers"][0]["values"]["1"] == 1, "a call with its answer")

        for number, name in ((3, "first"), (4, "first")):
            status, body = trip(number, [add("a", 1, 9)], [add("b", 1)], name)
            check(status == 503 and value("a") == "4" and value("b") == "1", f"a trip that was overtaken does nothing, got {status} {body} {value('a')} {value('b')}")

        # A server that started again counts from one, what is left of the time before that comes too late
        check(trip(1, [add("a", 1, 1)], name="second")[0] == 200 and value("a") == "5", "the first trip after a start")
        check(trip(5, [add("a", 1, 20)])[0] == 503 and value("a") == "5", "a trip from before the start does nothing")
        check(trip(None, [add("a", 1)])[0] == 200 and value("a") == "6", "a build from before the numbers goes on like before")

        # The first trip waits for a row that somebody holds, the member gives up on it and sends the write again with a newer one behind it
        holder = hold_row(game)
        answers = []
        trips = [threading.Thread(target=lambda number=number, writes=writes: answers.append(trip(number, writes, name="second")[0]))
                 for number, writes in ((10, [put("x", 1, 10), add("c", 1, 11)]), (11, [put("x", 1, 10), add("c", 1, 11), put("x", 2, 12)]))]

        for one in trips:
            one.start()
            time.sleep(0.7)

        let_go(holder)

        for one in trips:
            one.join()

        # The first one stops where it finds the second one behind it, what it wrote until then isn't written again
        check(sorted(answers) in ([200, 200], [200, 503]) and shared("x") == 2 and value("c") == "1", f"the newer value stays and nothing counts twice, got {answers} {shared('x')} {value('c')}")

        # A trip without writes and calls is a trip too: one from before it that comes now does nothing, the member may have the data of the player already
        lent = trip(14, name="second", leases=[{"room": room, "player": player}])[1]["leases"][0]
        status, body = trip(13, calls=[add("a", 100)], name="second")
        check(lent and status == 503 and value("a") == "6", f"a call of a trip that was overtaken by a lease doesn't run, got {status} {body} {value('a')}")

        # The member dies with changes on their way and is back at once: it gets a lease of its own, what comes from before neither goes over what it
        # writes now nor makes that look old
        def change(token, seq, item):
            return {"token": token, "seq": seq, "player": player, "key": "gold", "op": "set", "value": item}

        check(trip(15, name="second", changes=[change(lent["token"], 1, 1)])[0] == 200 and value("gold") == "1", "a change under the lease")
        holder = hold_row(game)
        late = []
        dying = threading.Thread(target=lambda: late.append(trip(16, name="second", changes=[change(lent["token"], 9, 1000)])[0]))
        dying.start()
        time.sleep(0.5)
        again = trip(1, name="third", leases=[{"room": room, "player": player}])[1]["leases"][0]
        let_go(holder)
        dying.join()
        check(again["token"] != lent["token"] and [entry["value"] for entry in again["entries"] if entry["key"] == "gold"] == [1], f"another lease with what the home has, got {again}")
        check([trip(number, name="third", changes=[change(again["token"], number - 1, number)])[0] for number in (2, 3)] == [200, 200], "the changes after the start")
        check(value("gold") == "3" and late == [200], f"the newest one stays, got {value('gold')} and {late} for the late trip")
        check(trip(4, name="third", renew={"keep": [], "release": [again["token"]]})[0] == 200, "the lease goes back")
        time.sleep(1.1)

        # A lease that is named a thousand times is kept once, and what is no key stops nothing
        lease = trip(20, name="third", leases=[{"room": room, "player": player}])[1]["leases"][0]
        started = time.time()
        status, body = trip(21, name="third", renew={"keep": [lease["token"]] * 15000 + ["nothing", 5], "release": []})
        took = time.time() - started
        check(status == 200 and body["kept"] == [lease["token"]] and took < 1.5, f"a lease is renewed once, got {status} {str(body)[:100]} after {took:.1f} s")
        changes = [{"token": lease["token"], "seq": number, "player": player, "key": name, "op": "set", "value": item}
                   for number, name, item in ((1, "no key", 1), (2, "k" * 5000, 1), (3, "long", "x" * 20000), (4, "coins", 5))]
        status, body = trip(22, name="third", changes=changes)
        check(status == 200 and value("coins") == "5" and int(main_sql(f"SELECT count(*) FROM player_data WHERE player_id = '{player}'")) == 5,
              f"only the good change is written, got {status} {body}")
        status, body = trip(23, name="third", renew={"keep": [], "release": [lease["token"]] * 100})
        check(status == 200 and main_sql(f"SELECT count(*) FROM data_leases WHERE player_id = '{player}'") == "0", f"the lease goes back, got {status} {body}")
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


def test_member_quic(admin, path):
    # A member that was taken out has no connection over QUIC anymore, the one it opened before that closes too
    try:
        from aioquic.asyncio import connect
        from aioquic.asyncio.protocol import QuicConnectionProtocol
        from aioquic.quic.configuration import QuicConfiguration
        from aioquic.quic.events import ConnectionTerminated, StreamDataReceived
        from aioquic.tls import KeySchedule, hkdf_expand_label
    except ImportError:
        print("skipped members over QUIC: no aioquic")
        return

    head = {"X-Ansekai-Admin": path}
    member = Member(admin, path, "Faraway", 70)  # Its name is out of the network for good after this
    secrets = {}
    derive = KeySchedule.derive_secret

    def keep(schedule, label):
        # The secret both ends can take more secrets from, aioquic has no call for it
        if label == b"c ap traffic":
            secrets["exporter"] = derive(schedule, b"exp master")

        return derive(schedule, label)

    KeySchedule.derive_secret = keep

    class Link(QuicConnectionProtocol):
        def __init__(self, *args, **kwargs):
            super().__init__(*args, **kwargs)
            self.answers = asyncio.Queue()
            self.closed = asyncio.get_event_loop().create_future()

        def quic_event_received(self, event):
            if isinstance(event, ConnectionTerminated) and not self.closed.done():
                self.closed.set_result(True)
            elif isinstance(event, StreamDataReceived) and event.data:
                self.answers.put_nowait(event.data)

        def call(self):
            size = 48 if len(secrets["exporter"]) == 48 else 32
            algorithm = hashes.SHA384() if size == 48 else hashes.SHA256()
            digest = hashlib.sha384 if size == 48 else hashlib.sha256
            derived = hkdf_expand_label(algorithm, secrets["exporter"], b"EXPORTER-ansekai-peer", digest(b"").digest(), size)
            secret = hkdf_expand_label(algorithm, derived, b"exporter", digest(b"").digest(), 32)
            signature = signed_by(member.private, f"peer-quic\n{member.network}\n{member.name}\n{hashlib.sha256(secret).hexdigest()}".encode())
            text = lambda value: len(value).to_bytes(4) + value
            request = text(b"GET") + text(b"/api/site") + text(b"") + (0).to_bytes(4) + text(b"")
            stream = self._quic.get_next_available_stream_id()
            self._quic.send_stream_data(stream, bytes([len(member.name)]) + member.name.encode() + signature + request, end_stream=True)
            self.transmit()

    async def play():
        configuration = QuicConfiguration(is_client=True, alpn_protocols=["ansekai-peer/2"], verify_mode=ssl.CERT_NONE)

        async with connect("127.0.0.1", PEER_PORT, configuration=configuration, create_protocol=Link) as link:
            link.call()
            check(len(await asyncio.wait_for(link.answers.get(), 5)) > 0, "a member gets its answer over QUIC")
            await asyncio.sleep(5)
            link.call()
            check(len(await asyncio.wait_for(link.answers.get(), 5)) > 0 and not link.closed.done(), "and keeps its connection")
            status, _, text = call("POST", "/api/admin/network/remove", {"name": member.name}, cookie=admin, extra=head)
            check(status == 200, f"the admin takes the server out, got {status} {text}")
            await asyncio.wait_for(link.closed, 8)

    try:
        wait_for(lambda: any(message["t"] == "ack" for _, message in member.packets), "the main hears the member")
        time.sleep(1)
        asyncio.run(play())
    finally:
        KeySchedule.derive_secret = derive
        member.close()


def test_far_clock(admin, path):
    # The clock of the main was a month ahead once: others say that it is down with the number from then, and it still says that it isn't
    member = Member(admin, path, "Faraway", 90)
    month = 30 * 24 * 3600 * 1000

    def number():
        return next((message["u"][0]["i"] for _, message in reversed(member.packets) if message["f"] == MAIN_NAME), 0)

    def restart(kept):
        process = server_process["process"]
        process.terminate()
        process.wait()
        main_sql(f"UPDATE site_settings SET gossip_incarnation = {kept}")
        member.packets.clear()
        restarted = subprocess.Popen([sys.argv[1]], env=server_environment)
        server_process["pid"] = restarted.pid
        server_process["process"] = restarted
        wait_for_server()
        wait_for(lambda: number() > 0, "the main is back in gossip", 30)

    def down(at, **more):
        member.say({"t": "sync", "x": [{"n": MAIN_NAME, "r": "main", "g": "", "p": GOSSIP_PORT, "s": "suspect", "i": at, **more}]})

    try:
        wait_for(lambda: number() > 0, "the main hears the member")
        before = number()
        far = int(time.time() * 1000) + month
        restart(far)
        at = number()
        check(at >= far, f"the main remembers its number, got {at}")
        stamp = next(message["u"][0]["k"] for _, message in reversed(member.packets) if message["f"] == MAIN_NAME and message["u"][0]["i"] == at)
        down(at)
        wait_for(lambda: number() == at + 1, "it says that it is alive with the next one", 5)

        # What it remembers is lost, like with a database from a backup: the others show it what it signed. One that nobody signed is made up
        restart(0)
        check(number() < far, f"the number of its clock, got {number()}")
        down(at)
        down(at + 5, k=stamp)
        time.sleep(2)
        check(number() < far, "a number it never said is made up")
        down(at, k=stamp)
        wait_for(lambda: number() == at + 1, "its own signature brings it back above that", 5)
        restart(before)
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


def test_forgotten_member(admin, path):
    # The admin forgets a server in the moment the main writes down that it is gone: its name is free, a fresh server joins under it
    member = Member(admin, path, "Faraway", 60)
    head = {"X-Ansekai-Admin": path}

    def status():
        members = json.loads(call("GET", "/api/admin/network", cookie=admin, extra=head)[2])["members"]
        return next((item["status"] for item in members if item["name"] == member.name), None)

    def join():
        body = {"protocol": {"oldest": 2, "newest": 3}, "memberKey": raw_public(Ed25519PrivateKey.generate()), "network": member.network,
                "invite": join_code(admin, path).split(":")[2], "name": member.name, "region": "Faraway", "gossipPort": member.port + 5}
        return call("POST", "/api/network/join", body)

    try:
        wait_for(lambda: status() == "alive" and any(message["t"] == "ack" for _, message in member.packets), "the main hears the member")

        # The row is held while both want it, the one that forgets first
        holder = subprocess.Popen(["psql", *ADMIN, "-d", DATABASE, "-qtA"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        holder.stdin.write(f"BEGIN;\nSELECT 1 FROM network_members WHERE name = '{member.name}' FOR UPDATE;\n\\echo held\n")
        holder.stdin.flush()

        while holder.stdout.readline().strip() != "held":
            check(holder.poll() is None, "the session of the test holds the row")

        member.quiet = True
        forgotten = []
        forget = threading.Thread(target=lambda: forgotten.append(call("POST", "/api/admin/network/remove", {"name": member.name, "forget": True}, cookie=admin, extra=head)[0]))
        forget.start()
        ending = time.time() + 2.5

        while status() == "alive" and time.time() < ending:
            time.sleep(0.05)

        seen = status()
        time.sleep(0.2)
        holder.stdin.close()
        holder.wait()
        forget.join()
        check(forgotten == [200] and seen == "suspect", f"the main saw it go while the admin forgot it, got {forgotten} and {seen}")
        time.sleep(1)
        check(main_sql(f"SELECT count(*) FROM network_members WHERE name = '{member.name}'") == "0", "nothing writes the old server down again")
        answer = join()
        check(answer[0] == 200, f"a fresh server joins under the name, got {answer[0]} {answer[2]}")
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


def test_older_member(admin, path):
    # A server of 1.18 gives up the writes of a trip with any answer but a good one, and sends those of a trip without an answer again. A home that has no
    # room for its trip now says nothing, over HTTP too, where a proxy would answer in its place if the connection closed
    give_plan(admin, "live")
    member = Member(admin, path, "Faraway", 85)
    member.newest = 2
    member.answer = lambda path: (201, [("Content-Type", "application/json")], b"{}")

    def panel(route, body):
        status, _, text = call("POST", route, body, cookie=admin)
        return status, json.loads(text) if text else {}

    def listed():
        members = json.loads(call("GET", "/api/admin/network", cookie=admin, extra={"X-Ansekai-Admin": path})[2])["members"]
        return next((item for item in members if item["name"] == member.name), {})

    def send(body, extra=None, seconds=6):
        """A trip of the member like 1.18 signs it, on a connection of its own: its status, or silence, or closed."""
        text = json.dumps(body)
        now = str(int(time.time()))
        signed = f"{member.name}\n{now}\n/api/network/rooms/batch\n{text}".encode()
        headers = {"Content-Type": "application/json", "X-Ansekai-Member": member.name, "X-Ansekai-Member-Time": now,
                   "X-Ansekai-Member-Signature": signed_by(member.private, signed).decode(), **(extra or {})}
        connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=seconds)

        try:
            connection.request("POST", "/api/network/rooms/batch", text, headers)
            return connection.getresponse().status
        except TimeoutError:
            return "silence"
        except (OSError, http.client.HTTPException):
            return "closed"
        finally:
            connection.close()

    try:
        wait_for(lambda: listed().get("status") == "alive" and listed().get("protocol") == [2, 2], "the main hears a server of 1.18")
        game = json.loads(create_game(admin, "Older")[2])["game"]["id"]
        key = {"X-Ansekai-Key": game_detail(admin, game)["apiKey"]}
        check(call("POST", "/api/game/auth-method", {"gameId": game, "method": "email_password", "enabled": True}, cookie=admin)[0] == 200, "players")
        player = json.loads(call("POST", "/api/players/register", {"email": "older@example.com", "password": "a good password"}, extra=key)[2])["player"]["id"]
        template = panel("/api/game/rooms/templates/create", {"gameId": game, "name": "far", "playersOpen": True, "source": ""})[1]["id"]
        check(panel("/api/game/rooms/templates/publish", {"gameId": game, "templateId": template})[0] == 200, "a template")
        check(panel("/api/game/rooms/regions", {"gameId": game, "regions": ["Default", "Faraway"]})[0] == 200, "rooms on the member")
        status, body = panel("/api/game/rooms/open", {"gameId": game, "template": "far", "region": "Faraway"})
        check(status == 201, f"a room on the member, got {status} {body}")
        room = body["id"]

        def trip(name, value, **more):
            write = {"room": room, "module": "data", "name": "set", "arguments": [player, name, value]}
            return {"game": game, "changes": [], "writes": [write], "reads": [], "calls": [], "leases": [], **more}

        def value(name):
            return main_sql(f"SELECT value::text FROM player_data WHERE player_id = '{player}' AND key = '{name}'")

        check(send(trip("a", 1)) == 200 and value("a") == "1", "a trip of it is written")

        # The first trip waits for a row that somebody holds and stands in the way of the second one meanwhile
        holder = hold_row(game)
        answers = {}
        trips = [threading.Thread(target=lambda name=name: answers.update({name: send(trip(name, 2), seconds=12)})) for name in ("b", "c")]

        for one in trips:
            one.start()
            time.sleep(0.4)

        time.sleep(1)
        let_go(holder)

        for one in trips:
            one.join()

        check(answers == {"b": 200, "c": 200} and value("b") == value("c") == "2", f"both are written, got {answers} {value('b')} {value('c')}")

        # Without its database the home can't write now, and says so only to servers that keep the writes
        proxies["database"].set("down")

        try:
            time.sleep(0.5)
            check(send(trip("d", 3)) == "silence", "nothing is said while the database is away")
            status, _ = member_call(BASE, "/api/network/rooms/beat", {"rooms": [], "ended": []}, member.name, signer=member.private, receiver="")
            check(status == 503, f"a beat hears it, it comes again whatever the answer is, got {status}")
        finally:
            proxies["database"].set("up")

        wait_for(lambda: send(trip("d", 3)) == 200, "the same trip is written once the database is back")
        check(value("d") == "3", "with its value")

        # More than HTTP takes: it goes over the transport of the network a moment later
        filler = {"room": room, "module": "cache", "name": "set", "arguments": ["big", "x" * 9000]}
        check(send(trip("e", 4, writes=[filler] * 100)) == "silence", "a trip that is too long for HTTP hears nothing")
        status = send(trip("e", 4, writes=[filler] * 100), extra={"X-Ansekai-Nonce": "0" * 32})
        check(status in (431, "closed"), f"a server of now hears it at once, got {status}")
        check(call("GET", "/api/site")[0] == 200, "the main goes on")
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


def test_silent_region(admin, path):
    # Code opens rooms in a region whose server takes the call and never answers: the code waits a moment for all of them together, the server is asked
    # once, and the rooms are closed when it is clear that they didn't start
    give_plan(admin, "live")
    member = Member(admin, path, "Faraway", 86)
    starts = []

    def answer(route):
        if route.endswith("/rooms/start"):
            starts.append(time.time())
            time.sleep(25)

        return 201, [("Content-Type", "application/json")], b"{}"

    member.answer = answer

    def panel(where, body):
        status, _, text = call("POST", f"/api/game/rooms/{where}", {"gameId": game, **body}, cookie=admin)
        return status, json.loads(text) if text else {}

    def listed():
        members = json.loads(call("GET", "/api/admin/network", cookie=admin, extra={"X-Ansekai-Admin": path})[2])["members"]
        return next((item for item in members if item["name"] == member.name), {})

    try:
        wait_for(lambda: listed().get("status") == "alive" and listed()["lastSeen"] > 0, "the main hears the member")
        game = json.loads(create_game(admin, "Silent")[2])["game"]["id"]
        key = {"X-Ansekai-Key": game_detail(admin, game)["apiKey"]}
        check(call("POST", "/api/game/auth-method", {"gameId": game, "method": "email_password", "enabled": True}, cookie=admin)[0] == 200, "players")
        session = json.loads(call("POST", "/api/players/register", {"email": "silent@example.com", "password": "a good password"}, extra=key)[2])
        who = {**key, "Authorization": f"Bearer {session['token']}"}
        template = panel("templates/create", {"name": "count", "playersOpen": True, "source": ""})[1]["id"]
        check(panel("templates/publish", {"templateId": template})[0] == 200 and panel("regions", {"regions": ["Default", "Faraway"]})[0] == 200, "a template and the region")
        plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game, "name": "opener", "source": """
ansekai.rpc("open", function(ctx, params)
  local opened, failed = {}, {}
  for index = 1, params.count do
    local ok, room = pcall(ansekai.rooms.create, "count", { region = "Faraway" })
    table.insert(ok and opened or failed, tostring(room))
  end
  return { opened = opened, failed = failed }
end)
"""}, cookie=admin)[2])["id"]
        check(call("POST", "/api/game/plugins/publish", {"gameId": game, "pluginId": plugin}, cookie=admin)[0] == 200, "code that opens rooms")

        def open_rooms(count):
            started = time.time()
            status, _, text = call("POST", "/api/plugins/call", {"name": "open", "params": {"count": count}}, extra=who)
            check(status == 200, f"the code runs, got {status} {text}")
            return json.loads(text)["result"], time.time() - started

        def open_records():
            return int(main_sql(f"SELECT count(*) FROM rooms WHERE game_id = '{game}' AND open"))

        first, took = open_rooms(6)
        check(len(first["opened"]) == 6 and took < 3.5, f"six rooms wait together and not one after the other, it took {took:.1f} s")
        _, took = open_rooms(2)
        check(took < 1, f"the next run doesn't wait for that server, it took {took:.1f} s")
        wait_for(lambda: open_records() == 0, "none of them stays open", 14)
        check(len(starts) <= 3, f"the server isn't asked for each of them once it said nothing, it was {len(starts)} times")
        third, took = open_rooms(1)
        check(not third["opened"] and "region_unavailable" in third["failed"][0] and took < 1, f"then the code hears it at once, got {third} after {took:.1f} s")
        logs = [line["message"] for line in json.loads(call("GET", f"/api/game/rooms?id={game}", cookie=admin)[2]).get("logs", [])]
        check(sum("didn't start" in line for line in logs) == 8, f"and the logs name the ones before, got {logs}")
        check(int(main_sql(f"SELECT count(*) FROM rooms WHERE game_id = '{game}' AND open")) == 0, "no room counts for the plan")
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")
