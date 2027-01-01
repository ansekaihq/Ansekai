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
import uuid

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey

from harness import *  # noqa: F401,F403
from network import member_call, signed_by


def raw_public(private):
    return private.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw).hex()


class Member:
    """A server of the network the test plays: it joined with a code and has its own key, its answers and its silence are up to the test."""

    def __init__(self, admin, path, region, offset=50, **joining):
        self.port = PORT + offset
        self.name = f"http://127.0.0.1:{self.port}"
        self.region = region
        self.key = Ed25519PrivateKey.generate()
        self.private = self.key.private_bytes(serialization.Encoding.Raw, serialization.PrivateFormat.Raw, serialization.NoEncryption()).hex()
        self.answer = lambda path: (200, [("Content-Type", "application/json")], b"{}")
        self.answer_body = None  # The same with what the call carries, in place of the one above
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
                "region": region, "gossipPort": self.port + 5, **joining}
        status, _, text = call("POST", "/api/network/join", body)
        check(status == 200, f"the member joins, got {status} {text}")
        joined = json.loads(text)
        self.gossip_key, self.certificate = joined["gossipKey"], joined["certificate"]

        member = self

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def serve(self):
                size = int(self.headers.get("Content-Length") or 0)
                body = self.rfile.read(size)
                member.requests.append(f"{self.command} {self.path}")
                answer = member.answer_body(self.path, body) if member.answer_body else member.answer(self.path)

                # It plays a release that knows nothing of the number of a main
                if self.path == "/api/network/office/state":
                    answer = (404, [("Content-Type", "application/json")], b'{"error":"not_found"}')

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

    def packet(self, message, first=None):
        # One packet of gossip in the second format, it starts with the member itself
        body = json.dumps({"f": self.name, "ts": int(time.time() * 1000), "u": [first or self.itself()], **message}).encode()
        head = b"\x02"
        signature = signed_by(self.private, self.network.encode() + head + body)
        mac = hmac.new(self.gossip_key.encode(), self.network.encode() + head + signature + body, hashlib.sha256).digest()[:16]
        return head + mac + signature + body

    def say(self, message, first=None):
        self.udp.sendto(self.packet(message, first), ("127.0.0.1", GOSSIP_PORT))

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
        member.answer = lambda path: (200, [("Content-Type", "application/json"), ("Set-Cookie", "session=stolen"), ("Location", "https://evil.example")], b'{"game":{"name":"x","jams":"of the node","planFull":"yes"}}')
        status, headers, text, _ = panel(page)
        seen = json.loads(text)["game"]
        check(status == 200 and seen["name"] == "x" and seen["jams"] == [] and seen["jam"] is None and seen["planFull"] in (True, False), f"the main says itself what only it knows, got {text}")
        check(status == 200 and headers["Content-Type"] == "application/json" and headers["X-Content-Type-Options"] == "nosniff"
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
        # Calls of the main itself may have met the same answer: after three in a row it leaves the member alone for ten seconds
        wait_for(lambda: panel(page)[0] == 200, "it answers again")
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


def hold_row(game, player=None):
    """A session that holds the numbers of a game, every write of its player data waits for them. With a player only the writes for that one."""
    row = f"players WHERE id = '{player}'" if player else f"game_storage WHERE game_id = '{game}'"
    holder = subprocess.Popen(["psql", *ADMIN, "-d", DATABASE, "-qtA"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    holder.stdin.write(f"BEGIN;\nSELECT 1 FROM {row} FOR UPDATE;\n\\echo held\n")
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
            return json.loads(text)["node"]["value"] if status == 200 else f"{status} {text}"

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

        # Out of the memory of the main too: as long as it asks for one that is gone, it notices the silence of the next one later
        call("POST", "/api/admin/network/remove", {"name": member.name, "forget": True}, cookie=admin, extra={"X-Ansekai-Admin": path})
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

    def lives():
        member.incarnation += 1
        time.sleep(1.5)
        return status() == "alive"

    try:
        wait_for(lambda: status() == "alive" and any(message["t"] == "ack" for _, message in member.packets), "the main hears the member")

        # The row is held while both want it, the one that forgets first. The main pings one server a round, and this one may be a few rounds away: then the
        # one that forgets gave up waiting for the row before the main saw anything, and both begin anew
        for _ in range(8):
            wait_for(lambda: status() == "alive", "the main hears the member before it goes")
            holder = subprocess.Popen(["psql", *ADMIN, "-d", DATABASE, "-qtA"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
            holder.stdin.write(f"BEGIN;\nSELECT 1 FROM network_members WHERE name = '{member.name}' FOR UPDATE;\n\\echo held\n")
            holder.stdin.flush()

            while holder.stdout.readline().strip() != "held":
                check(holder.poll() is None, "the session of the test holds the row")

            member.quiet = True
            forgotten = []
            forget = threading.Thread(target=lambda: forgotten.append(call("POST", "/api/admin/network/remove", {"name": member.name, "forget": True}, cookie=admin, extra=head)[0]))
            forget.start()

            while status() == "alive" and not forgotten:
                time.sleep(0.05)

            seen = status()
            time.sleep(0.2)
            # Who waits for the row of a member holds nothing that everything else on the main needs
            free = bool(forgotten) or main_sql("SELECT count(*) FROM (SELECT 1 FROM site_settings FOR UPDATE SKIP LOCKED) free") == "1"
            holder.stdin.close()
            holder.wait()
            forget.join()
            check(free, "the settings are free meanwhile")

            if forgotten != [503]:
                break

            # The main may have seen it go all the same, and may be about to for a ping from its silence. A server that hears it is in doubt says with a higher
            # number that it lives, as often as it hears it
            member.quiet = False
            wait_for(lives, "the main hears the member again")

        check(forgotten == [200] and seen == "suspect", f"the main saw it go while the admin forgot it, got {forgotten} and {seen}")
        time.sleep(1)
        check(main_sql(f"SELECT count(*) FROM network_members WHERE name = '{member.name}'") == "0", "nothing writes the old server down again")
        answer = join()
        check(answer[0] == 200, f"a fresh server joins under the name, got {answer[0]} {answer[2]}")
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


class Elsewhere:
    """Somebody at another address of this machine who sends and hears packets of gossip."""

    def __init__(self, ip, port):
        self.address = (ip, port)
        self.udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.udp.bind(self.address)
        self.udp.settimeout(0.05)
        self.heard = []  # The messages of the main and when they came

    def say(self, packet):
        self.udp.sendto(packet, ("127.0.0.1", GOSSIP_PORT))

    def listen(self, answer=None):
        # Everything that waits, each ping can get an answer
        while True:
            try:
                message = json.loads(self.udp.recvfrom(65536)[0][17 + 128:])
            except socket.timeout:
                return

            self.heard.append((time.time(), message))

            if answer and message["t"] == "ping":
                self.say(answer(message["q"]))

    def close(self):
        self.udp.close()


def test_member_addresses(admin, path):
    """Where a member is: only an answer to a ping of this server, signed, moves it, and only that keeps an address open in the firewall. Whoever sends its packets
    again from somewhere else, or passes them on, gets neither, and a server that is taken out keeps nothing open."""
    head = {"X-Ansekai-Admin": path}
    member = Member(admin, path, "Faraway", 76)
    other = Member(admin, path, "Faraway", 63)
    stranger = Elsewhere("127.0.0.66", member.port + 5)
    file = server_environment["ANSEKAI_MEMBERS_FILE"]

    def answered(name):
        return json.loads(main_sql(f"SELECT addresses FROM network_members WHERE name = '{name}'") or "{}").get("at", {})

    def listed():
        return [line for line in open(file).read().splitlines() if not line.startswith("#")] if os.path.exists(file) else []

    def status(name):
        members = json.loads(call("GET", "/api/admin/network", cookie=admin, extra=head)[2])["members"]
        return next((item["status"] for item in members if item["name"] == name), None)

    def pings(since=0):
        return [at for at, message in stranger.heard if message["t"] == "ping" and at >= since]

    def as_the_member(seq):
        # With a higher number each time, as a member does that hears it is taken for dead
        member.incarnation += 1
        return member.packet({"t": "ack", "q": seq})

    try:
        wait_for(lambda: set(answered(member.name)) == {"127.0.0.1"} and set(answered(other.name)) == {"127.0.0.1"}, "both answer where they are")
        kept = main_sql(f"SELECT addresses FROM network_members WHERE name = '{member.name}'")
        check(main_sql("SELECT gossip_key FROM site_settings") not in kept, "the key of gossip isn't in there")

        # Somebody who saw a packet of the member sends it again from his own address, all the time and always a fresh one
        started = time.time()

        while time.time() - started < 6:
            stranger.say(member.packet({"t": "ping", "q": 5}))
            stranger.listen()
            time.sleep(0.05)

        asked = len(pings())
        check(1 <= asked <= 12, f"the main asks him who he is, a few times and not for each packet, it was {asked}")
        del member.packets[:]
        wait_for(lambda: sum(message["t"] == "ping" for _, message in member.packets) >= 2, "the main goes on to ask the member where it is")
        check(set(answered(member.name)) == {"127.0.0.1"} and status(member.name) == "alive", f"nothing moved, got {answered(member.name)}")

        # He passes what he gets on to the member and its answers back, so each ping is answered with its key. It answers where it is too, and stays there
        started = time.time()

        while time.time() - started < 6:
            stranger.say(member.packet({"t": "ping", "q": 6}))
            stranger.listen(lambda seq: member.packet({"t": "ack", "q": seq}))
            time.sleep(0.05)

        check(len(pings(started)) >= 1 and set(answered(member.name)) == {"127.0.0.1"}, f"a way over somebody else isn't where a member is, got {answered(member.name)}")

        # An answer to a ping nobody sent him, and one without the number of the ping
        stranger.say(member.packet({"t": "ack", "q": 1}))
        stranger.say(member.packet({"t": "ack"}))

        # The member moves for real: nobody answers at the old place, and its name still leads there
        member.quiet = True
        moved = time.time()

        while time.time() - moved < 90 and "127.0.0.66" not in answered(member.name):
            stranger.say(member.packet({"t": "ping", "q": 7}))
            stranger.listen(as_the_member)
            time.sleep(0.2)

        check("127.0.0.66" in answered(member.name), f"the main follows it, got {answered(member.name)}")
        since = time.time()
        shown = 0

        # The firewall opens the new place within a minute although no name leads there, and it stays alive
        while time.time() - since < 75 and not shown:
            stranger.listen(as_the_member)
            shown = "127.0.0.66" in listed()

        check(shown and status(member.name) == "alive" and len(pings(since)) >= 2, f"its new place is open and it is alive, got {listed()} {status(member.name)}")

        # The other one is made to have that address too, as if a server that is in it had passed its packets on for a while. It says nothing meanwhile
        other.quiet = True
        time.sleep(1.5)
        main_sql(f"UPDATE network_members o SET addresses = m.addresses FROM network_members m WHERE m.name = '{member.name}' AND o.name = '{other.name}'")
        check(call("POST", "/api/admin/network/remove", {"name": member.name}, cookie=admin, extra=head)[0] == 200, "the admin takes the member out")
        since = time.time()

        while time.time() - since < 75 and "127.0.0.66" in listed():
            stranger.say(member.packet({"t": "ping", "q": 8}))
            stranger.listen(lambda seq: member.packet({"t": "ack", "q": seq}))
            time.sleep(0.2)

        check("127.0.0.66" not in listed(), f"nothing of it stays open, whoever it claimed to be, got {listed()}")
        check("127.0.0.66" in answered(other.name), "the note of before is still there, under a key that is no more")
    finally:
        stranger.close()

        for one in (member, other):
            one.close()
            call("POST", "/api/admin/network/remove", {"name": one.name, "forget": True}, cookie=admin, extra=head)
            main_sql(f"DELETE FROM network_members WHERE name = '{one.name}'")
            main_sql(f"DELETE FROM network_removed WHERE name = '{one.name}'")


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


def member_of(admin, path, offset):
    """A member of the test in a region of its own that the main hears, and a look at how the page of the network shows it."""
    give_plan(admin, "live")
    member = Member(admin, path, "Faraway", offset)

    def listed():
        members = json.loads(call("GET", "/api/admin/network", cookie=admin, extra={"X-Ansekai-Admin": path})[2])["members"]
        return next((item for item in members if item["name"] == member.name), {})

    wait_for(lambda: listed().get("status") == "alive" and listed()["lastSeen"] > 0, "the main hears the member")
    member.answer = lambda path: (201, [("Content-Type", "application/json")], b"{}")
    return member, listed


def far_game(admin, name, players=1):
    """A game of the main with a room on the member: its id, its key, its players and the room."""
    game = json.loads(create_game(admin, name)[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(admin, game)["apiKey"]}

    def panel(route, body):
        status, _, text = call("POST", route, {"gameId": game, **body}, cookie=admin)
        return status, json.loads(text) if text else {}

    check(panel("/api/game/auth-method", {"method": "email_password", "enabled": True})[0] == 200, "players")
    mail = name.lower().replace(" ", ".")
    ids = [json.loads(call("POST", "/api/players/register", {"email": f"{mail}{index}@example.com", "password": "a good password"}, extra=key)[2])["player"]["id"] for index in range(players)]
    template = panel("/api/game/rooms/templates/create", {"name": "far", "playersOpen": True, "source": ""})[1]["id"]
    check(panel("/api/game/rooms/templates/publish", {"templateId": template})[0] == 200, "a template")
    check(panel("/api/game/rooms/regions", {"regions": ["Default", "Faraway"]})[0] == 200, "rooms on the member")
    return game, key, ids, panel


def open_far(panel):
    opened = []
    wait_for(lambda: (answer := panel("/api/game/rooms/open", {"template": "far", "region": "Faraway"}))[0] == 201 and opened.append(answer[1]["id"]) is None, "a room on the member")
    return opened[0]


def send_trip(member, body, seconds=30):
    """A trip of the member signed like a build of now, with more time than the calls of the other tests have: its status and its answer."""
    route, text = "/api/network/rooms/batch", json.dumps(body)
    now, nonce = str(int(time.time())), os.urandom(16).hex()
    signed = f"{member.name}\n{now}\n{route}\n{text}".encode()
    headers = {"Content-Type": "application/json", "X-Ansekai-Member": member.name, "X-Ansekai-Member-Time": now, "X-Ansekai-Receiver": MAIN_NAME, "X-Ansekai-Nonce": nonce,
               "X-Ansekai-Member-Signature": signed_by(member.private, signed).decode(),
               "X-Ansekai-Addressed": signed_by(member.private, f"call\n{MAIN_NAME}\n{nonce}\n".encode() + signed).decode()}
    connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=seconds)

    try:
        connection.request("POST", route, text, headers)
        answer = connection.getresponse()
        return answer.status, json.loads(answer.read())
    finally:
        connection.close()


def test_failing_writes(admin, path):
    # A write of a room is done when it is saved. What only had something in its way comes again with the next trip and is written once, what is wrong is told once,
    # and neither takes the ones before it along
    member, _ = member_of(admin, path, 81)

    try:
        game, key, (player,), panel = far_game(admin, "Failing Writes")
        room = open_far(panel)

        def write(module, name, arguments, number):
            return {"room": room, "module": module, "name": name, "arguments": arguments, "number": number}

        def trip(number, writes=(), calls=(), **more):
            return send_trip(member, {"game": game, "trip": {"from": "one", "number": number, "parts": True}, "changes": [], "writes": list(writes), "reads": [], "calls": list(calls),
                                      "leases": [], **more})

        def whole(answer):
            # Every write of the trip is done, none has to come again
            return answer[0] == 200 and "written" not in answer[1]

        def value(name):
            return main_sql(f"SELECT value::text FROM player_data WHERE player_id = '{player}' AND key = '{name}'").removesuffix(".0")

        def shared(name):
            status, _, text = call("POST", "/api/realtime/get", {"path": name}, extra=key)
            return json.loads(text)["node"]["value"] if status == 200 else f"{status} {text}"

        def told(words):
            return sum(words in line["message"] for line in json.loads(call("GET", f"/api/game/rooms?id={game}", cookie=admin)[2]).get("logs", []))

        check(trip(1, [write("realtime", "set", ["first", 0], 1), write("data", "set", [player, "word", "text"], 2)])[0] == 200 and value("word") == '"text"', "writes that go through")

        # Somebody holds the player for longer than a write waits: the one before it is saved, the ones behind it wait, and nothing is told as done
        waiting = [write("realtime", "set", ["first", 1], 3), write("data", "increment", [player, "word", 1], 4), write("data", "increment", [player, "coins", 5], 5),
                   write("realtime", "set", ["last", 1], 6)]
        holder = hold_row(game, player)

        try:
            answers = [trip(number, waiting) for number in (2, 3)]
        finally:
            let_go(holder)

        check([answer[1].get("written") for answer in answers] == [2, 3] and value("coins") == "", f"the server hears how far its writes got, got {answers} {value('coins')}")
        check(shared("first") == 1, f"the one before it is, got {shared('first')}")
        status, body = trip(4, waiting)
        check(whole((status, body)) and value("coins") == "5" and shared("last") == 1, f"with the next trip all of them are, got {status} {body} {value('coins')}")
        check(value("word") == '"text"' and told("data.increment didn't reach") == 1, f"one that can't be done is told once, got {told('data.increment')}")

        # One that takes longer than a write has, and always will: the ones behind it don't wait long for it, and it is told once
        main_sql("CREATE FUNCTION slow_key() RETURNS trigger LANGUAGE plpgsql AS 'BEGIN PERFORM pg_sleep(6); RETURN NEW; END'; "
                 "CREATE TRIGGER slow_key BEFORE INSERT ON player_data FOR EACH ROW WHEN (NEW.key = 'slow') EXECUTE FUNCTION slow_key()")

        try:
            slow = [write("data", "increment", [player, "before", 1], 7), write("data", "increment", [player, "slow", 1], 8), write("data", "increment", [player, "behind", 1], 9)]
            started = time.time()
            numbers = iter(range(5, 30))
            wait_for(lambda: whole(trip(next(numbers), slow)), "the rest goes on without it", 40)
            check([value(name) for name in ("before", "slow", "behind")] == ["1", "", "1"], f"each of the others once, got {[value(name) for name in ('before', 'slow', 'behind')]}")
            check(time.time() - started < 15 and told("data.increment didn't reach") == 2, f"soon and with a line in the logs, got {time.time() - started:.0f} s and {told('data.increment')} lines")
        finally:
            main_sql("DROP TRIGGER slow_key ON player_data; DROP FUNCTION slow_key()")

        # The same with the database away in the middle
        proxies["database"].set("down")

        try:
            time.sleep(0.5)
            status, _ = trip(30, [write("data", "increment", [player, "coins", 5], 10)])
            check(status == 503, f"without the database the trip isn't taken, got {status}")
        finally:
            proxies["database"].set("up")

        turns = iter(range(31, 60))
        wait_for(lambda: trip(next(turns), [write("data", "increment", [player, "coins", 5], 10)])[0] == 200, "it comes again")
        check(value("coins") == "10", f"and counts once, got {value('coins')}")

        # A connection that ends in the middle of a write is no refusal either: the write waits for the row of the player while the database ends it
        holder = hold_row(game, player)
        heard = []
        caught = threading.Thread(target=lambda: heard.append(trip(60, [write("data", "increment", [player, "many", 1], 60)])[0]))

        try:
            caught.start()
            wait_for(lambda: main_sql(f"SELECT count(pg_terminate_backend(pid)) FROM pg_stat_activity WHERE datname = '{DATABASE}' AND wait_event_type = 'Lock'") != "0", "the write waits")
            caught.join()
        finally:
            let_go(holder)

        check(heard == [503], f"the member hears that it may come again, got {heard}")

        # Nor is a database that ends all of them, like one that starts again. A trip between two of its ends hears nothing of it
        def end_connections():
            for _ in range(4):
                main_sql(f"SELECT count(pg_terminate_backend(pid)) FROM pg_stat_activity WHERE datname = '{DATABASE}' AND pid <> pg_backend_pid()")
                time.sleep(1.7)

        ending = threading.Thread(target=end_connections)
        ending.start()
        statuses = []
        waiting = [write("data", "increment", [player, "many", 1], 60)]

        # Like a server does it: everything that wasn't taken yet goes with the next trip, under the numbers it had
        for number in range(61, 80):
            waiting.append(write("data", "increment", [player, "many", 1], number))
            statuses.append(trip(number, waiting)[0])
            waiting = [] if statuses[-1] == 200 else waiting
            time.sleep(0.3)

        ending.join()
        check(set(statuses) <= {200, 503}, f"every trip is taken or may come again, got {statuses}")
        turns = iter(range(80, 140))
        wait_for(lambda: trip(next(turns), waiting)[0] == 200, "what wasn't taken comes again")
        check(value("many") == "20", f"every one counts once, got {value('many')} after {statuses}")
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


def test_calls_beside(admin, path):
    # A row somebody holds stops one write of a room. What has nothing to do with it is answered at once, what has to see it waits as long as it always did,
    # and a server from before that hears about parts is served like before: nothing of its trip is done twice
    member, _ = member_of(admin, path, 93)

    try:
        game, key, (free, held), panel = far_game(admin, "Calls Beside", players=2)
        room = open_far(panel)
        numbers = iter(range(1, 1000))

        def of_room(module, name, arguments, number=None):
            return {"room": room, "module": module, "name": name, "arguments": arguments, **({"number": number} if number else {})}

        def trip(writes, calls=(), named=True, parts=True):
            name = {"trip": {"from": "one", "number": next(numbers), **({"parts": True} if parts else {})}} if named else {}
            began = time.time()
            status, body = send_trip(member, {"game": game, **name, "changes": [], "writes": writes, "reads": [], "calls": list(calls), "leases": []})
            return status, body, time.time() - began

        def value(player, name):
            return main_sql(f"SELECT value::text FROM player_data WHERE player_id = '{player}' AND key = '{name}'").removesuffix(".0")

        def lines():
            return [line["message"] for line in json.loads(call("GET", f"/api/game/rooms?id={game}", cookie=admin)[2]).get("logs", []) if "didn't reach" in line["message"]]

        writes = [of_room("data", "set", [held, "door", 1], 1), of_room("data", "set", [free, "door", 1], 2)]
        holder = hold_row(game, held)
        started = time.time()

        try:
            status, body, took = trip(writes, [of_room("cache", "increment", ["seen", 1]), of_room("data", "increment", [free, "coins", 1]), of_room("data", "get", [held, "door"])])
            check(status == 200 and body["written"] == 0 and took < 6, f"the trip is done but for its writes, got {status} {body} after {took:.1f} s")
            check(body["answers"][0]["values"]["1"] == 1, f"a call of another module has its answer, got {body['answers']}")
            check(body["answers"][1:] == [None, None], f"calls about players with a write in front of them wait, got {body['answers']}")

            # Without a call that waits the write comes again for long, and looks only for a moment
            while time.time() - started < 12:
                status, body, took = trip(writes, [of_room("cache", "increment", ["seen", 1])])
                check(status == 200 and body.get("written") == 0 and body["answers"][0] and took < 3.5, f"the others go on meanwhile, got {status} {body} after {took:.1f} s")
                time.sleep(0.5)

            check(lines() == [], f"nothing was given up, got {lines()}")

            # With one it is given up, the call has its answer and the writes behind are done
            status, body, took = trip(writes, [of_room("data", "get", [held, "door"])])
            check(status == 200 and "written" not in body and body["answers"][0] is not None and took < 2, f"a call waits no longer than before, got {status} {body} after {took:.1f} s")
            check(value(free, "door") == "1" and len(lines()) == 1, f"the write behind is done, the other one is in the logs, got {value(free, 'door')} {lines()}")

            # A server that knows only all or nothing, with names for its trips and without
            for named in (True, False):
                writes = [of_room("data", "increment", [free, f"named{int(named)}", 1], 10 if named else None), of_room("data", "increment", [held, "x", 1], 11 if named else None),
                          of_room("data", "increment", [held, "y", 1], 12 if named else None)]
                status, body, took = trip(writes, named=named, parts=False)
                check(status == 200 and "written" not in body and took < 7 and value(free, f"named{int(named)}") == "1", f"its trip is done, got {status} {body} after {took:.1f} s")
        finally:
            let_go(holder)

        check(len(lines()) == 5, f"each write that was given up is in the logs once, got {lines()}")

        # Every write behind the held one stays too, so a call that has to see one of those is waited for as well. A room that code opens may read anything it wrote
        writes = [of_room("data", "increment", [held, "front", 1], 20), of_room("realtime", "set", ["behind", 1], 21), of_room("data", "set", [free, "behind", 1], 22)]
        calls = [of_room("realtime", "get", ["score"]), of_room("data", "get", [free, "behind"]), of_room("rooms", "create", ["nothing", {}])]
        holder = hold_row(game, held)
        started = time.time()

        try:
            status, body, _ = trip(writes, calls)
            check(status == 200 and body["written"] == 19 and body["answers"] == [None] * 3, f"each of them waits for a write in front of it, got {status} {body}")

            while "written" in body and time.time() - started < 20:
                time.sleep(0.5)
                status, body, _ = trip(writes, calls)

            check(time.time() - started < 9.5 and all(body["answers"]) and value(free, "behind") == "1", f"and has its answer in the time it always had, got {body} after {time.time() - started:.1f} s")

            # The cache doesn't undo what it did, so a call of it isn't made again when one beside it fails
            status, body, _ = trip([], [of_room("cache", "increment", ["shots", 1]), of_room("data", "increment", [held, "shots", 1]), of_room("cache", "increment", ["shots", 1])])
            check([answer.get("values", {}).get("1") for answer in body["answers"]] == [1, None, 2], f"each increment counts once, got {body}")
        finally:
            let_go(holder)

        # The same for data of a player that the server holds itself: its changes wait for the row, the others don't wait for them
        def lent_trip(**more):
            began = time.time()
            body = {"game": game, "trip": {"from": "one", "number": next(numbers), "parts": True}, "changes": [], "writes": [], "reads": [], "calls": [], "leases": [], **more}
            return *send_trip(member, body), time.time() - began

        lease = lent_trip(leases=[{"room": room, "player": held}])[1]["leases"][0]
        mine = {"changes": [{"token": lease["token"], "seq": 1, "player": held, "key": "lent", "op": "set", "value": 1}],
                "calls": [of_room("cache", "increment", ["lent", 1]), of_room("data", "get", [held, "lent"])], "leases": [{"room": room, "player": free}]}
        holder = hold_row(game, held)

        try:
            for most in (7, 2):
                status, body, took = lent_trip(**mine)
                check(status == 200 and body["written"] == 0 and body["answers"][0].get("values") and body["answers"][1] is None and body["leases"][0] and took < most,
                      f"what has nothing to do with that player goes on, got {status} {str(body)[:200]} after {took:.1f} s")
        finally:
            let_go(holder)

        status, body, _ = lent_trip(**mine)
        check("written" not in body and body["answers"][1] and value(held, "lent") == "1", f"then all of it is done, got {body} {value(held, 'lent')}")
        lent_trip(renew={"keep": [], "release": [lease["token"], body["leases"][0]["token"]]})

        # The mark of a write that was stuck is gone with it: minutes later another one of a server that started again has its own time
        for turn, name in enumerate(("a", "b")):
            holder = hold_row(game, held)
            body = {"game": game, "changes": [], "writes": [of_room("data", "increment", [held, "stuck", 1], 5)], "reads": [], "calls": [], "leases": []}
            said = [send_trip(member, {**body, "trip": {"from": name, "number": number, "parts": True}})[1].get("written") for number in (1, 2)]
            let_go(holder)
            check(said == [4, 4], f"it waits, got {said}")
            check("written" not in send_trip(member, {**body, "trip": {"from": name, "number": 3, "parts": True}})[1] and value(held, "stuck") == str(turn + 1), "and is done")
            time.sleep(0 if turn else 31)
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


def test_busy_row(admin, path):
    # The numbers of a busy game are never free at a look: they were held for five seconds once, then three others want them after each other all the time.
    # A write that comes again stands in line for them now and then, none is lost
    member, _ = member_of(admin, path, 74)

    try:
        game, key, (player,), panel = far_game(admin, "Busy Row")
        room = open_far(panel)
        main_sql(f"INSERT INTO player_data (game_id, player_id, key, value) VALUES ('{game}', '{player}', 'first', '1')")
        turn, waiting, sent = iter(range(1, 10000)), [], 0

        def trip():
            status, body = send_trip(member, {"game": game, "trip": {"from": "one", "number": next(turn), "parts": True}, "changes": [], "writes": waiting, "reads": [], "calls": [], "leases": []})
            return [one for one in waiting if status != 200 or one["number"] > body.get("written", sent)]

        holder = hold_row(game)
        threading.Timer(5, lambda: let_go(holder)).start()
        script = f"BEGIN; SELECT 1 FROM game_storage WHERE game_id = '{game}' FOR UPDATE; SELECT pg_sleep(0.6); COMMIT;\n" * 80
        others = [subprocess.Popen(["psql", *ADMIN, "-d", DATABASE, "-qtA"], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, text=True) for _ in range(3)]

        for one in others:
            threading.Thread(target=lambda one=one: one.communicate(script)).start()

        began = time.time()

        while time.time() - began < 42:
            sent += 1
            waiting.append({"room": room, "module": "data", "name": "increment", "arguments": [player, "count", 1], "number": sent})
            waiting = trip()
            time.sleep(0.5)

        for one in others:
            one.kill()

        wait_for(lambda: not trip(), "everything is written in the end")
        logs = [line["message"] for line in json.loads(call("GET", f"/api/game/rooms?id={game}", cookie=admin)[2]).get("logs", []) if "didn't reach" in line["message"]]
        count = main_sql(f"SELECT value::text FROM player_data WHERE player_id = '{player}' AND key = 'count'").removesuffix(".0")
        check(count == str(sent) and not logs, f"each of {sent} counts, got {count} and {logs}")
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


def test_silent_server(admin, path):
    # Code closes many rooms on a server that takes the call and says nothing, and adds many players there: neither the run nor anybody else waits for each of them
    member, _ = member_of(admin, path, 75)
    asked = []

    def answer(route, body):
        if route.endswith(("/rooms/close", "/rooms/add")):
            asked.append(route)
            time.sleep(12)

        return 201, [("Content-Type", "application/json")], b"{}"

    try:
        game, key, players, panel = far_game(admin, "Silent Server", players=6)
        token = json.loads(call("POST", "/api/players/login", {"email": "silent.server0@example.com", "password": "a good password"}, extra=key)[2])["token"]
        who = {**key, "Authorization": f"Bearer {token}", "Content-Type": "application/json"}
        plugin = panel("/api/game/plugins/create", {"name": "many", "source": """
ansekai.rpc("close", function(ctx, params)
  for _, room in params.rooms do ansekai.rooms.close(room) end
  return {}
end)
ansekai.rpc("add", function(ctx, params)
  local added = 0
  for _, player in params.players do if ansekai.rooms.add(params.room, player) then added += 1 end end
  return { added = added }
end)
"""})[1]["id"]
        check(panel("/api/game/plugins/publish", {"pluginId": plugin})[0] == 200, "code that closes and adds")
        rooms = [open_far(panel) for _ in range(8)]
        member.answer_body = answer

        def run(name, params):
            connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=90)
            began = time.time()

            try:
                connection.request("POST", "/api/plugins/call", json.dumps({"name": name, "params": params}), {**PANEL, **who})
                response = connection.getresponse()
                return response.status, response.read().decode(), time.time() - began
            finally:
                connection.close()

        status, text, took = run("close", {"rooms": rooms[:7]})
        check(status == 200 and took < 1.5, f"seven rooms close, the run doesn't wait for their server, got {status} {text} after {took:.1f} s")
        left = main_sql(f"SELECT count(*) FROM rooms WHERE game_id = '{game}' AND open AND close_request IS NULL")
        check(left == "1", f"each request is in its record, the next beat carries it, {left} have none")
        wait_for(lambda: asked, "their server is asked as well")
        time.sleep(11)
        check(len(asked) <= 5, f"one that says nothing isn't asked for each room, it was asked {len(asked)} times")
        asked.clear()
        status, text, took = run("add", {"room": rooms[7], "players": players})
        check(json.loads(text).get("result", {}).get("added") == 0 and took < 11, f"six players aren't added, got {status} {text} after {took:.1f} s and {len(asked)} calls")
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


def test_writes_in_parts(admin, path):
    # The other side of it: the home of a game says how many of the writes of a room here are done. The others come again, a call that waits for them too
    member, listed = member_of(admin, path, 71)
    owner = main_sql("SELECT id FROM users WHERE is_admin LIMIT 1")
    game = str(uuid.uuid4())
    done, asked, trips = [], [], []

    def body_answer(route, body):
        if not route.endswith("/rooms/batch"):
            return 201, [("Content-Type", "application/json")], b"{}"

        trip = json.loads(body)
        writes = [(write["number"], write["arguments"][0]) for write in trip["writes"]]
        answer = {}
        trips.append(time.time())

        # The write in the middle meets something for the first two seconds
        if any(name == "write/3" for _, name in writes) and time.time() - trips[0] < 2:
            stuck = next(number for number, name in writes if name == "write/3")
            answer["written"] = stuck - 1
            writes = [one for one in writes if one[0] < stuck]

        done.extend(name for _, name in writes)

        if trip["calls"]:
            asked.append(len(trip["calls"]))
            answer["answers"] = [None if "written" in answer else {"n": 1, "values": {"1": 7}} for _ in trip["calls"]]

        return 200, [("Content-Type", "application/json")], json.dumps(answer).encode()

    member.answer_body = body_answer

    try:
        main_sql(f"INSERT INTO games (id, owner_id, name, api_key, home) VALUES ('{game}', '{owner}', 'In Parts', 'parts-{game}', '{member.name}')")
        source = """
local done = false
ansekai.tick(function(ctx, seconds)
  if done then return end
  done = true
  for index = 1, 5 do ansekai.realtime.set("write/" .. index, index) end
  local seen = ansekai.cache.increment("seen", 1)
  ansekai.realtime.set("seen/" .. seen, true)
end)
"""
        spec = {"id": str(uuid.uuid4()), "game": game, "template": "parts", "region": "Default", "source": source, "data": None, "tickRate": 10, "budgetMs": 500, "maxPlayers": 4,
                "lifetime": 600, "connection": {}, "players": []}
        status, text = member_call(BASE, "/api/network/rooms/start", spec, member.name, signer=member.private)
        check(status == 201, f"a room of a game of the member starts here, got {status} {text}")
        wait_for(lambda: "seen/7" in done, "the call has its answer once the writes before it are done", 12)
        check(done == [f"write/{index}" for index in range(1, 6)] + ["seen/7"], f"every write came through once and in order, got {done}")
        check(len(asked) > 1 and len(trips) < 12, f"the call came along each time and the home isn't asked all the time, got {asked} in {len(trips)} trips")
    finally:
        member.close()
        main_sql(f"UPDATE games SET deleted_at = now(), home_stopped = true WHERE home = '{member.name}'")
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


def test_close_and_write(admin, path):
    # Code ends a room on another server and writes the result in one run, while that room still writes: neither waits for the other
    member, _ = member_of(admin, path, 72)

    try:
        game, key, (writer, winner), panel = far_game(admin, "Close And Write", players=2)
        token = json.loads(call("POST", "/api/players/login", {"email": "close.and.write1@example.com", "password": "a good password"}, extra=key)[2])["token"]
        plugin = panel("/api/game/plugins/create", {"name": "finish", "source": """
ansekai.rpc("finish", function(ctx, params)
  ansekai.rooms.close(params.room)
  return { wins = ansekai.data.increment(ctx.player, "wins", 1) }
end)
"""})[1]["id"]
        check(panel("/api/game/plugins/publish", {"pluginId": plugin})[0] == 200, "code that ends a room")

        def answer(route, body):
            time.sleep(0.1 if route.endswith("/rooms/close") else 0)  # The way to another continent and back
            return 201, [("Content-Type", "application/json")], b"{}"

        member.answer_body = answer
        numbers = iter(range(1, 100000))
        took = []

        for _ in range(8):
            room = open_far(panel)
            stop = threading.Event()
            trips = []

            def play():
                while not stop.is_set():
                    writes = [{"room": room, "module": "data", "name": "set", "arguments": [writer, f"k{index}", index], "number": next(numbers)} for index in range(5)]
                    trips.append(send_trip(member, {"game": game, "trip": {"from": "one", "number": next(numbers), "parts": True}, "changes": [], "writes": writes, "reads": [], "calls": [], "leases": []}))
                    time.sleep(0.05)

            playing = threading.Thread(target=play)
            playing.start()
            time.sleep(0.3)
            began = time.time()
            status, _, text = call("POST", "/api/plugins/call", {"name": "finish", "params": {"room": room}}, extra={**key, "Authorization": f"Bearer {token}"})
            took.append(time.time() - began)
            stop.set()
            playing.join()
            check(status == 200 and all(one[0] == 200 and "written" not in one[1] for one in trips), f"the run and the trips go through, got {status} {text} {[one for one in trips if one[1]]}")
            main_sql(f"UPDATE rooms SET open = false, closed_at = now() WHERE id = '{room}'")

        check(max(took) < 0.8, f"none waits for the other, the slowest run took {max(took):.2f} s")
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


def test_many_starts(admin, path):
    # Code opens many rooms at once on a server far away: several start side by side, a player of the last one waits for it, and a game that is deleted meanwhile
    # doesn't wait for each of them
    member, _ = member_of(admin, path, 73)
    starts = []
    way = [0.15]

    def answer(route, body):
        if route.endswith("/rooms/start"):
            time.sleep(way[0])
            starts.append(json.loads(body)["id"])

        if route.endswith("/rooms/join"):
            there = json.loads(body)["room"] in starts
            return 200 if there else 404, [("Content-Type", "application/json")], b'{"ticket":"there"}' if there else b'{"error":"room_not_found"}'

        return 201, [("Content-Type", "application/json")], b"{}"

    try:
        game, key, _, panel = far_game(admin, "Many Starts")
        member.answer_body = answer
        session = json.loads(call("POST", "/api/players/register", {"email": "opener@example.com", "password": "a good password"}, extra=key)[2])
        who = {**key, "Authorization": f"Bearer {session['token']}"}
        plugin = panel("/api/game/plugins/create", {"name": "opener", "source": """
ansekai.rpc("open", function(ctx, params)
  local rooms = {}
  for index = 1, params.count do table.insert(rooms, ansekai.rooms.create("far", { region = "Faraway" })) end
  return { rooms = rooms }
end)
"""})[1]["id"]
        check(panel("/api/game/plugins/publish", {"pluginId": plugin})[0] == 200, "code that opens rooms")

        def open_rooms(count):
            began = time.time()
            status, _, text = call("POST", "/api/plugins/call", {"name": "open", "params": {"count": count}}, extra=who)
            check(status == 200, f"the code runs, got {status} {text}")
            return json.loads(text)["result"]["rooms"], time.time() - began

        open_rooms(1)
        began = time.time()
        rooms, _ = open_rooms(40)
        status, _, text = call("POST", "/api/rooms/join", {"room": rooms[-1]}, extra=who)
        check(status == 200 and time.time() - began < 5, f"a player of the last of forty gets in, got {status} {text} after {time.time() - began:.1f} s")
        main_sql(f"UPDATE rooms SET open = false, closed_at = now() WHERE game_id = '{game}'")

        # A long line says nothing about the server: the next run still waits for its room
        way[0] = 0.5
        rooms, took = open_rooms(1)
        check(rooms[0] in starts and 0.4 < took < 1.5, f"who opens one room finds it running, it took {took:.1f} s")

        # Many players of a room that stands in line far behind others: two of them wait for it, the others are asked to come again and the threads are free
        way[0] = 1.5
        stranger = new_account("many.starts.stranger@example.com")
        rooms, _ = open_rooms(24)
        answers = []

        def join():
            began = time.time()
            connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=60)
            connection.request("POST", "/api/rooms/join", json.dumps({"room": rooms[-1]}), {**PANEL, **who, "Content-Type": "application/json"})
            response = connection.getresponse()
            answers.append((response.status, json.loads(response.read()).get("error"), response.headers.get("Retry-After"), time.time() - began))
            connection.close()

        joining = [threading.Thread(target=join) for _ in range(12)]

        for one in joining:
            one.start()

        time.sleep(1.2)
        began = time.time()
        check(call("GET", "/api/games", cookie=stranger)[0] == 200 and time.time() - began < 1, f"somebody else is served meanwhile, it took {time.time() - began:.1f} s")

        for one in joining:
            one.join()

        busy = [answer for answer in answers if answer[:3] == (503, "busy", "2")]
        check(len(busy) >= 8 and max(answer[3] for answer in busy) < 1.5, f"most hear at once that they come too early, got {answers}")
        main_sql(f"UPDATE rooms SET open = false, closed_at = now() WHERE game_id = '{game}'")
        wait_for(lambda: len(starts) >= 66, f"their starts end, {len(starts)} did", 25)

        # Twelve on their way to a server that needs seconds for each, and the game goes
        way[0] = 6
        open_rooms(12)
        connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=60)
        began = time.time()
        connection.request("POST", "/api/game/delete", json.dumps({"gameId": game, "name": "Many Starts"}), {**PANEL, "Content-Type": "application/json", "Cookie": admin})
        status = connection.getresponse().status
        connection.close()
        check(status == 200 and time.time() - began < 3, f"the game goes at once, got {status} after {time.time() - began:.1f} s")
        requests = main_sql(f"SELECT count(*) FROM rooms WHERE game_id = '{game}' AND open AND close_request IS NULL")
        check(requests == "0", f"each room hears it with its first beat, {requests} don't")
    finally:
        way[0] = 0
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


def test_lost_answers(admin, path):
    # What a server was asked and didn't answer may be done: a write that counts isn't run a second time, use that was told twice is billed once,
    # and one that holds the data of many players and says nothing doesn't hold up whoever needs them
    member, listed = member_of(admin, path, 82)
    other = None

    try:
        game, key, ids, panel = far_game(admin, "Lost Answers", players=10)
        tokens = [json.loads(call("POST", "/api/players/login", {"email": f"lost.answers{index}@example.com", "password": "a good password"}, extra=key)[2])["token"] for index in range(2)]
        first, second = ({**key, "Authorization": f"Bearer {token}"} for token in tokens)
        room = open_far(panel)
        numbers = iter(range(1, 1000))

        def trip(of, name="one", **more):
            started = time.time()
            status, body = send_trip(of, {"game": game, "trip": {"from": name, "number": next(numbers)}, "changes": [], "writes": [], "reads": [], "calls": [], "leases": [], **more})
            return status, body, time.time() - started

        def lend(players, of=None, where=None):
            return trip(of or member, leases=[{"room": where or room, "player": player} for player in players])

        def value(player, name):
            return main_sql(f"SELECT value::text FROM player_data WHERE player_id = '{player}' AND key = '{name}'").removesuffix(".0")

        held = []

        def silent(route):
            if "/network/data/" in route:
                held.append(route)
                time.sleep(4)

            return 201, [("Content-Type", "application/json")], b"{}"

        # A counting write on data the member holds: the member had it and says nothing, the code hears that and the home doesn't count beside it
        check(lend(ids[:1])[1]["leases"][0] is not None, "the member holds a player")
        member.answer = silent
        status, _, text = call("POST", "/api/data/increment", {"key": "gold", "by": 5}, extra=first)
        check(status == 504 and json.loads(text)["error"] == "connection_lost" and value(ids[0], "gold") == "", f"nobody knows whether it counted, got {status} {text} {value(ids[0], 'gold')}")
        status, _, text = call("POST", "/api/data/increment", {"key": "gold", "by": 5}, extra=first)
        check(status == 200 and value(ids[0], "gold") == "5", f"the next one counts at home, got {status} {text}")

        # A plain write is the same twice, it goes on at home
        time.sleep(4)
        member.answer = lambda path: (201, [("Content-Type", "application/json")], b"{}")
        check(lend(ids[1:2])[1]["leases"][0] is not None, "the member holds another player")
        member.answer = silent
        status, _, text = call("POST", "/api/data/set", {"key": "name", "value": "x"}, extra=second)
        check(status == 200 and value(ids[1], "name") == '"x"', f"a set is written, got {status} {text}")

        # The member holds eight players and answers nobody: a second server that wants all of them hears it at once and not after each of them
        time.sleep(4)
        member.answer = lambda path: (201, [("Content-Type", "application/json")], b"{}")
        check(all(lend(ids[2:])[1]["leases"]), "the member holds eight players")
        other = Member(admin, path, "Faraway", 83)
        other.answer = lambda path: (201, [("Content-Type", "application/json")], b"{}")
        main_sql(f"INSERT INTO rooms (game_id, template_name, version, node, region, tick_rate, closes_at) SELECT game_id, template_name, version, '{other.name}', region, tick_rate, closes_at FROM rooms WHERE id = '{room}'")
        there = main_sql(f"SELECT id FROM rooms WHERE node = '{other.name}'")
        member.answer = silent
        held.clear()
        status, body, took = lend(ids[2:], other, there)
        check(status == 200 and took < 8, f"the trip ends in time, got {status} after {took:.1f} s with {len(held)} questions")

        # The use of a room is told again when the answer got lost, and counts once
        def beat(ticks, total):
            use = {"ticks": ticks, "errors": 0, "micros": 0, "cpuMicros": 0, "byteSeconds": 0, "late": 0, "sent": 0, "received": 0}
            body = {"rooms": [{"id": room, "players": 0, "usage": use, "total": {**use, "ticks": total}, "logs": []}], "ended": []}
            return member_call(BASE, "/api/network/rooms/beat", body, member.name, signer=member.private)[0]

        def ticks():
            return int(main_sql(f"SELECT COALESCE(sum(ticks), 0) FROM loop_usage WHERE game_id = '{game}'"))

        rate = int(main_sql(f"SELECT tick_rate FROM rooms WHERE id = '{room}'"))
        # Less than the half minute after which the main closes a room nobody tells about
        main_sql(f"UPDATE rooms SET created_at = now() - interval '1 hour', beat_at = now() - interval '20 seconds' WHERE id = '{room}'")
        check(beat(5 * rate, 5 * rate) == 200, "a beat")
        check(beat(5 * rate, 5 * rate) == 200 and beat(6 * rate, 6 * rate) == 200, "the same use twice more, then with a little on top")
        wait_for(lambda: ticks() >= 6 * rate, "it is counted")
        time.sleep(4)
        check(ticks() == 6 * rate, f"six seconds in all, got {ticks()} ticks at {rate}")
        # One that comes late says less than was counted already, and takes nothing back
        check(beat(5 * rate, 5 * rate) == 200 and beat(rate, 7 * rate) == 200, "a late beat, then the next one")
        wait_for(lambda: ticks() == 7 * rate, f"only a second more, got {ticks()}")
        main_sql(f"UPDATE rooms SET beat_at = now() WHERE id = '{room}'")  # Like a main of the build before counts a beat, without its total
        check(beat(rate, 20 * rate) == 200, "after beats that somebody else counted")
        wait_for(lambda: ticks() >= 8 * rate, f"what is new counts, got {ticks()}")
        time.sleep(4)
        check(ticks() == 8 * rate, f"and only that, got {ticks()} ticks at {rate}")
        use_of_before = {"rooms": [{"id": room, "players": 0, "usage": {"ticks": rate}, "logs": []}], "ended": []}
        check(member_call(BASE, "/api/network/rooms/beat", use_of_before, member.name, signer=member.private)[0] == 200, "a server from before it tells only what is new")
        wait_for(lambda: ticks() == 9 * rate, f"and that counts, got {ticks()}")
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")

        if other:
            other.close()
            main_sql(f"DELETE FROM network_members WHERE name = '{other.name}'")


def test_slow_games(admin, path):
    # Rooms here of games of another server: the ones whose trips that server is slow with hold up neither the trips nor the starts of the others
    member, listed = member_of(admin, path, 84)
    owner = main_sql("SELECT id FROM users WHERE is_admin LIMIT 1")
    games = [str(uuid.uuid4()) for _ in range(5)]
    trips = {game: [] for game in games}
    numbers = []

    def body_answer(route, body):
        if not route.endswith("/rooms/batch"):
            return 201, [("Content-Type", "application/json")], b"{}"

        asked = json.loads(body)
        trips[asked["game"]].append(time.time())
        numbers.append(asked["trip"]["number"])

        if asked["game"] != games[4]:
            time.sleep(11)  # Longer than the main waits

        return 200, [("Content-Type", "application/json")], b"{}"

    member.answer_body = body_answer

    try:
        for index, game in enumerate(games):
            main_sql(f"INSERT INTO games (id, owner_id, name, api_key, home) VALUES ('{game}', '{owner}', 'Slow {index}', 'slow-{game}', '{member.name}')")

        source = """
local count = 0
ansekai.tick(function(ctx, seconds)
  count += 1
  ansekai.realtime.set("tick", count)
end)
"""

        for game in games:
            spec = {"id": str(uuid.uuid4()), "game": game, "template": "slow", "region": "Default", "source": source, "data": None, "tickRate": 10, "budgetMs": 500, "maxPlayers": 4,
                    "lifetime": 600, "connection": {}, "players": []}
            status, text = member_call(BASE, "/api/network/rooms/start", spec, member.name, signer=member.private)
            check(status == 201, f"a room of a game of the member starts here, got {status} {text}")

        time.sleep(14)
        since = time.time()
        time.sleep(20)
        quick = [at for at in trips[games[4]] if at > since]
        gaps = [later - sooner for sooner, later in zip(quick, quick[1:])]
        check(len(quick) > 40 and max(gaps) < 2, f"the trips of the quick game go on, got {len(quick)} in 20 seconds, {max(gaps, default=20):.1f} s apart at most")
        slow = [sum(at > since for at in trips[game]) for game in games[:4]]
        check(0 < sum(slow) <= 9, f"the slow ones wait for each other and go on, got {slow}")
        check(all(number % 2 == 0 for number in numbers), "a trip that goes one way has an even number, the one after it is for a second way")
    finally:
        member.close()
        main_sql(f"UPDATE games SET deleted_at = now(), home_stopped = true WHERE home = '{member.name}'")
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


def test_slow_worlds(admin, path):
    # Rooms with a big world take a server a minute to start. The rooms of other games there don't wait for them, and it isn't left alone by anybody else
    import worlds

    member, listed = member_of(admin, path, 88)

    try:
        big, big_key, _, big_panel = far_game(admin, "Slow Worlds")
        small, small_key, _, small_panel = far_game(admin, "Quick Rooms")
        world = worlds.upload_world(admin, big, worlds.arena(5), "Big")["world"]
        template = json.loads(call("GET", f"/api/game/rooms?id={big}", cookie=admin)[2])["templates"][0]["id"]
        check(big_panel("/api/game/rooms/templates/save", {"templateId": template, "worldId": world["id"]})[0] == 200, "the template takes a world")
        check(big_panel("/api/game/rooms/templates/publish", {"templateId": template})[0] == 200, "and is published with it")
        starts = []

        def opener(key, panel):
            """Code of the game that opens rooms on the member, and somebody who runs it."""
            session = json.loads(call("POST", "/api/players/register", {"email": "opener@example.com", "password": "a good password"}, extra=key)[2])
            plugin = panel("/api/game/plugins/create", {"name": "opener", "source": """
ansekai.rpc("open", function(ctx, params)
  local failed = {}
  for index = 1, params.count do
    local ok, room = pcall(ansekai.rooms.create, "far", { region = "Faraway" })
    if not ok then table.insert(failed, tostring(room)) end
  end
  return { failed = failed }
end)
"""})[1]["id"]
            check(panel("/api/game/plugins/publish", {"pluginId": plugin})[0] == 200, "code that opens rooms")

            def run(count):
                status, _, text = call("POST", "/api/plugins/call", {"name": "open", "params": {"count": count}}, extra={**key, "Authorization": f"Bearer {session['token']}"})
                check(status == 200, f"the code runs, got {status} {text}")
                return json.loads(text)["result"]["failed"]

            return run

        open_big, open_small = opener(big_key, big_panel), opener(small_key, small_panel)

        def body_answer(route, body):
            if route.endswith("/rooms/start"):
                spec = json.loads(body)
                starts.append(spec["game"])

                if "world" in spec:
                    time.sleep(66)

            return 201, [("Content-Type", "application/json")], b"{}"

        member.answer_body = body_answer
        check(not open_big(5), "five rooms with a world")
        wait_for(lambda: big in starts, "the server has a start with a world")
        first = time.time()
        check(not open_small(1), "a room of another game")
        wait_for(lambda: small in starts, "starts beside them", 3)
        time.sleep(max(0, 62 - (time.time() - first)))
        starts.clear()
        check(not open_small(1), "the server is there for the other game")
        wait_for(lambda: small in starts, "that starts there again", 3)
        failed = open_big(1)
        check(len(failed) == 1 and "region_unavailable" in failed[0], f"only its own game leaves the server alone, got {failed}")
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


def test_home_starts_again(admin, path):
    # A home saves a trip or a beat and starts again before its answer goes out: the same ones come once more and count once
    member, listed = member_of(admin, path, 89)

    try:
        game, key, (player,), panel = far_game(admin, "Starts Again")
        room = open_far(panel)
        rate = int(main_sql(f"SELECT tick_rate FROM rooms WHERE id = '{room}'"))
        # Less than the half minute after which the main closes a room nobody tells about
        main_sql(f"UPDATE rooms SET created_at = now() - interval '1 hour', beat_at = now() - interval '20 seconds' WHERE id = '{room}'")

        def trip(number, *writes):
            body = {"game": game, "trip": {"from": "one", "number": number}, "changes": [], "reads": [], "calls": [], "leases": [],
                    "writes": [{"room": room, "module": "data", "name": "increment", "arguments": [player, name, 1], "number": count} for name, count in writes]}
            return member_call(BASE, "/api/network/rooms/batch", body, member.name, signer=member.private)[0]

        def beat(seconds):
            use = {name: 0 for name in ("ticks", "errors", "micros", "cpuMicros", "byteSeconds", "late", "sent", "received")} | {"ticks": seconds * rate}
            body = {"rooms": [{"id": room, "players": 0, "usage": use, "total": use, "logs": []}], "ended": []}
            return member_call(BASE, "/api/network/rooms/beat", body, member.name, signer=member.private)[0]

        def value(name):
            return main_sql(f"SELECT value::text FROM player_data WHERE player_id = '{player}' AND key = '{name}'").removesuffix(".0")

        check(trip(2, ("a", 1), ("b", 2)) == 200 and beat(5) == 200, "a trip and a beat")
        process = server_process["process"]
        process.terminate()
        process.wait()
        restarted = subprocess.Popen([sys.argv[1]], env=server_environment)
        server_process["pid"], server_process["process"] = restarted.pid, restarted
        wait_for_server()
        wait_for(lambda: listed().get("status") == "alive", "the main hears the member again", 30)
        check(beat(5) == 200 and trip(4, ("a", 1), ("b", 2), ("c", 3)) == 200, "they come again, with a write more")
        check([value(name) for name in "abc"] == ["1", "1", "1"], f"each write counts once, got {[value(name) for name in 'abc']}")
        time.sleep(4)
        ticks = int(main_sql(f"SELECT COALESCE(sum(ticks), 0) FROM loop_usage WHERE game_id = '{game}'"))
        check(ticks == 5 * rate, f"and so does the use of the room, got {ticks} ticks at {rate}")
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


def test_join_while_it_starts(admin, path):
    # A room on another server has its record before that server has it: a player who comes in between waits for the start and isn't sent there too early
    member, listed = member_of(admin, path, 91)
    order = []

    try:
        game, key, (player,), panel = far_game(admin, "Join Early")
        session = json.loads(call("POST", "/api/players/login", {"email": "join.early0@example.com", "password": "a good password"}, extra=key)[2])
        who = {**key, "Authorization": f"Bearer {session['token']}"}

        def body_answer(route, body):
            if route.endswith("/rooms/start"):
                order.append("start")
                time.sleep(1.2)
                order.append("started")

            if route.endswith("/rooms/join"):
                order.append("join")
                there = "started" in order
                return 200 if there else 404, [("Content-Type", "application/json")], b'{"ticket":"there"}' if there else b'{"error":"room_not_found"}'

            return 201, [("Content-Type", "application/json")], b"{}"

        member.answer_body = body_answer
        opened = threading.Thread(target=panel, args=("/api/game/rooms/open", {"template": "far", "region": "Faraway"}))
        opened.start()
        wait_for(lambda: "start" in order, "the member starts the room")
        room = main_sql(f"SELECT id FROM rooms WHERE game_id = '{game}' AND open")
        status, _, text = call("POST", "/api/rooms/join", {"room": room}, extra=who)
        opened.join()
        check(status == 200 and json.loads(text)["ticket"] == "there" and order == ["start", "started", "join"], f"the player gets in once it runs, got {status} {text} after {order}")

        # A guess waits for nothing, also while a room starts
        order.clear()
        opened = threading.Thread(target=panel, args=("/api/game/rooms/open", {"template": "far", "region": "Faraway"}))
        opened.start()
        wait_for(lambda: "start" in order, "the member starts another room")
        started = time.time()
        guesses = [call("POST", "/api/rooms/join", {"room": str(uuid.uuid4())}, extra=who)[0] for _ in range(10)]
        check(set(guesses) == {404} and time.time() - started < 1, f"ten guesses are answered at once, got {guesses} after {time.time() - started:.1f} s")
        opened.join()
    finally:
        member.close()
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")


def test_home_takes_less(admin, path):
    # The home of a game takes less in one call than this server sends, like a main that went back to 1.18: the writes that wait go in shorter trips
    member, listed = member_of(admin, path, 92)
    owner = main_sql("SELECT id FROM users WHERE is_admin LIMIT 1")
    game = str(uuid.uuid4())
    arrived, refused = set(), []
    open_at = time.time() + 6

    def body_answer(route, body):
        if route.endswith("/rooms/batch"):
            # Busy at first, so there is more than one call takes
            if time.time() < open_at:
                return 503, [("Content-Type", "application/json")], b'{"error":"busy"}'

            if len(body) > 60000:
                refused.append(len(body))
                return 431, [("Content-Type", "application/json")], b'{"error":"request_too_large"}'

            arrived.update(write["arguments"][0] for write in json.loads(body)["writes"])
            return 200, [("Content-Type", "application/json")], b"{}"

        return 201, [("Content-Type", "application/json")], b"{}"

    member.answer_body = body_answer

    try:
        main_sql(f"INSERT INTO games (id, owner_id, name, api_key, home) VALUES ('{game}', '{owner}', 'Takes Less', 'less-{game}', '{member.name}')")
        source = """
local number = 0
ansekai.tick(function(ctx, seconds)
  for _ = 1, 40 do
    if number == 600 then return end
    number += 1
    ansekai.realtime.set("write/" .. number, number <= 150 and string.rep("x", 2000) or number)
  end
end)
"""
        spec = {"id": str(uuid.uuid4()), "game": game, "template": "less", "region": "Default", "source": source, "data": None, "tickRate": 10, "budgetMs": 500, "maxPlayers": 4,
                "lifetime": 600, "connection": {}, "players": []}
        status, text = member_call(BASE, "/api/network/rooms/start", spec, member.name, signer=member.private)
        check(status == 201, f"a room of a game of the member starts here, got {status} {text}")
        wait_for(lambda: len(arrived) == 600, "every write arrives", 30)
        check(0 < len(refused) < 8, f"after a few that were too long, got {refused}")
    finally:
        member.close()
        main_sql(f"UPDATE games SET deleted_at = now(), home_stopped = true WHERE home = '{member.name}'")
        main_sql(f"DELETE FROM network_members WHERE name = '{member.name}'")
