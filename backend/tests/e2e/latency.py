import json
import os
import signal
import subprocess
import sys
import time

from harness import *  # noqa: F401,F403
from clients import *  # noqa: F401,F403
from wire import *  # noqa: F401,F403

# A room on a node far from its game: every packet between the servers waits, like between two regions
DELAY_MS = int(os.environ.get("LATENCY_DELAY_MS", "100"))  # Each way, so a trip takes 200 ms or more
EXACT = os.environ.get("LATENCY_EXACT") != "0"  # A build with a sanitizer runs slower than a tick allows, some ticks end early and counts can't match
PLAYERS = 15  # A tick may make 50 calls: 3 for each player, 3 for the game, 1 for the numbers and 1 for a shared counter

# What every tick does for every player, LATENCY_WORK=none measures the room alone
WORK = "" if os.environ.get("LATENCY_WORK") == "none" else """
    ansekai.data.increment(player, "steps", 1)
    local mark = ansekai.data.get(player, "mark") or 0
    ansekai.data.set(player, "mark", mark + 1)
"""
SECONDS = 20
TICK_RATE = 128


def delay(on):
    # Ports 4096 to 4223 of the tests wait, PostgreSQL and ScyllaDB stay quick; needs root through sudo
    check(SLOT == 0, "the delay is of the ports of slot 0 and of the whole machine, this test runs alone")
    run = lambda *command: subprocess.run(["sudo", "-n", "tc", *command], check=False, capture_output=True)
    run("qdisc", "del", "dev", "lo", "root")

    if not on:
        return

    run("qdisc", "add", "dev", "lo", "root", "handle", "1:", "prio", "bands", "3", "priomap", *["1"] * 16)
    loss = os.environ.get("LATENCY_LOSS")  # Percent of packets lost on top of the delay, TCP sends them again
    run("qdisc", "add", "dev", "lo", "parent", "1:3", "handle", "30:", "netem", "delay", f"{DELAY_MS}ms", *(["loss", f"{loss}%"] if loss else []))

    # The proxies before the databases are in that range too, every server has its databases near it
    for side in ("dport", "sport"):
        for port in (DATABASE_PROXY_PORT, SCYLLA_PROXY_PORT):
            run("filter", "add", "dev", "lo", "parent", "1:", "protocol", "ip", "prio", "1", "u32", "match", "ip", side, str(port), "0xffff", "flowid", "1:2")

        run("filter", "add", "dev", "lo", "parent", "1:", "protocol", "ip", "prio", "2", "u32", "match", "ip", side, "4096", "0xff80", "flowid", "1:3")


def test_remote_latency(admin, path):
    node, node_url = start_node(0)
    code = forget_member(admin, path, node_url)
    node_port = int(node_url.rsplit(":", 1)[1])

    try:
        status, _, text = call("POST", "/api/setup", {"role": "node", "code": code, "name": node_url, "language": "en", "region": "Europe"}, base=node_url)
        check(status == 201, f"the node joins, got {status} {text}")

        owner = new_account("latency@example.com")
        check(give_plan(owner, "live") == 200, "a plan with fast rooms")
        game_id = json.loads(create_game(owner, "Far Rooms")[2])["game"]["id"]
        game_key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
        check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "players for the room")

        def panel(where, body):
            status, _, text = call("POST", f"/api/game/rooms/{where}", {"gameId": game_id, **body}, cookie=owner)
            return status, json.loads(text) if text else {}

        # Every tick of every player: an increment, a read and a write of its data, a read and a write of the data of the game
        # The room counts in its own memory too, the data of the home must end the same
        status, _, text = call("POST", "/api/game/rooms/templates/create", {"gameId": game_id, "name": "far", "matchSize": 2, "matchWait": 30, "playersOpen": True,
                                                                            "tickRate": TICK_RATE, "source": """
local WORK = """ + ("false" if os.environ.get("LATENCY_WORK") == "none" else "true") + """
local counted = {}
local issued = 0
local outside = nil
local outside_lag = nil
local stopped = false
local last = nil
local slowest = 0
local ticks = 0
local since = ansekai.room.time()

ansekai.tick(function(ctx)
  local now = ansekai.room.time()

  if last then
    slowest = math.max(slowest, now - last)
  end

  last = now
  ticks += 1

  if stopped then
    ansekai.realtime.set("lat/ticks", { ticks = ticks, counted = counted, issued = issued, stopped = true })
    return
  end

  for _, player in ansekai.room.players() do
    counted[player] = (counted[player] or 0) + 1
    """ + WORK + """
  end

  if WORK then
    local seen = ansekai.realtime.get("lat/seen") or 0
    ansekai.realtime.set("lat/seen", seen + 1)

    -- A value the test writes on the home with the time it wrote it: how late the room sees it
    local written = ansekai.realtime.get("lat/outside")

    if written ~= nil and written ~= outside then
      outside = written
      outside_lag = now - written
    end
  end

  ansekai.realtime.set("lat/ticks", { ticks = ticks, rate = ticks / math.max(now - since, 0.001), slowest = slowest, counted = counted, issued = issued, outside_lag = outside_lag })

  -- A shared counter needs the answer of the home: this handler waits for it, the room ticks on meanwhile
  if WORK then
    issued += 1
    local hits = ansekai.cache.increment("lat:hits", 1)
    assert(hits >= 1)
  end
end)

ansekai.on("message", function(ctx, player, message)
  if message.stop then
    stopped = true
  end

  if message.reset then
    slowest = 0
    ticks = 0
    since = ansekai.room.time()
  end
end)
"""}, cookie=owner)
        template = json.loads(text)["id"]
        check(status == 201 and panel("templates/publish", {"templateId": template})[0] == 200, "a room that touches the data every tick")
        check(panel("regions", {"regions": ["Default", "Europe"]})[0] == 200, "rooms in the region of the node")

        # From here every packet between the servers waits, as between two regions; turned on under open connections, TCP stops for seconds
        delay(True)

        # The connection between the servers was open before, it needs a few seconds to get used to the way
        settled = time.time() + 30
        quick = False

        while not quick and time.time() < settled:
            started = time.time()

            try:
                asked = call("GET", "/api/admin/network/databases", cookie=admin, extra={"X-Ansekai-Admin": path})[2]
                quick = json.loads(asked)["members"].get(node_url) is not None and time.time() - started < 2
            except TimeoutError:
                pass

        check(quick, "the servers talk over the slow way")
        status, body = panel("open", {"template": "far", "region": "Europe"})
        check(status == 201, f"a room on the node, got {status} {body}")
        room = body["id"]

        players = []

        for index in range(PLAYERS):
            session = json.loads(call("POST", "/api/players/register", {"email": f"far{index}@example.com", "password": "a good password"}, extra=game_key)[2])
            who = {**game_key, "Authorization": f"Bearer {session['token']}"}
            ending = time.time() + 10

            # The node takes a moment to start the room
            while "ticket" not in (joined := json.loads(call("POST", "/api/rooms/join", {"room": room}, extra=who)[2])) and time.time() < ending:
                time.sleep(0.2)

            ended = main_sql(f"SELECT close_reason FROM rooms WHERE id = '{room}'") if "ticket" not in joined else ""
            check("ticket" in joined, f"player {index} gets a ticket, got {joined}, the room ended with: {ended}")
            sock = Socket(None, port=node_port, ticket=joined["ticket"])
            check(sock.status == 101, f"player {index} joins on the node")
            sock.next_id += 1
            sock.socket.sendall(sock.frame(1, json.dumps({"id": sock.next_id, "type": "hello"}).encode()))

            while "reply" not in (message := sock.read_text()):
                pass

            players.append((session["player"]["id"], who, sock))

        def realtime(path_name):
            status, _, text = call("POST", "/api/realtime/get", {"path": path_name}, extra=game_key)
            return json.loads(text)["node"]["value"] if status == 200 else None

        def data(who, name):
            status, _, text = call("POST", "/api/data/get", {"key": name}, extra=who)
            return (json.loads(text).get("entry") or {}).get("value") if status == 200 else None

        try:
            # Time to warm up: the first touch of every player takes its data over the slow road once
            time.sleep(3)
            sock = players[0][2]
            sock.next_id += 1
            sock.socket.sendall(sock.frame(1, json.dumps({"id": sock.next_id, "type": "message", "data": {"reset": True}}).encode()))
            started = time.time()
            time.sleep(SECONDS / 2)
            elapsed = time.time() - started
            state = realtime("lat/ticks") or {}

            # The room measures by its own clock, the reset reached it a trip after it was sent
            rate = state.get("rate", 0)
            print(f"latency: {rate:.1f} ticks a second of {TICK_RATE}, slowest tick gap {state.get('slowest', 0) * 1000:.1f} ms, {DELAY_MS * 2} ms a trip")
            check(rate > TICK_RATE * 0.8, f"the room keeps its tick rate with a slow home, got {rate:.1f}")
            check(state.get("slowest", 1) < 0.1, f"no tick waits for a trip, the slowest gap was {state.get('slowest', 0) * 1000:.1f} ms")

            # A change on the home reaches the copy of the node by itself, sent by the home rather than read again later
            if os.environ.get("LATENCY_WORK") != "none":
                lags = []

                for _ in range(3):
                    written = time.time()
                    check(call("POST", "/api/game/realtime/set", {"gameId": game_id, "path": "lat/outside", "value": written}, cookie=owner)[0] == 200, "the panel writes on the home")
                    ending = time.time() + 5

                    while time.time() < ending and (realtime("lat/ticks") or {}).get("outside_lag") is None or abs((realtime("lat/ticks") or {}).get("outside_lag", 0) - 0) < 0:
                        time.sleep(0.1)

                    time.sleep(1.5)
                    lags.append((realtime("lat/ticks") or {}).get("outside_lag"))

                print(f"latency: a change on the home reached the room in {', '.join(f'{lag * 1000:.0f} ms' for lag in lags if lag is not None)}")
                check(all(lag is not None for lag in lags) and sorted(lags)[1] < 1.0, f"the home sends changes to the copies, the room saw them after {lags} seconds")

            # Then the home writes the data of some players: the node gives it back and takes it again, nothing may be lost meanwhile
            sock.next_id += 1
            sock.socket.sendall(sock.frame(1, json.dumps({"id": sock.next_id, "type": "message", "data": {"reset": True}}).encode()))
            started = time.time()

            while time.time() - started < SECONDS / 2:
                for _, who, _ in players[:4]:
                    call("POST", "/api/data/set", {"key": "bonus", "value": int(time.time())}, extra=who)

                time.sleep(1)

            state = realtime("lat/ticks") or {}
            print(f"latency with the home writing: {state.get('rate', 0):.1f} ticks a second, slowest gap {state.get('slowest', 0) * 1000:.1f} ms")
        finally:
            delay(False)

        # Stop the counting, let the handlers that wait finish and the last changes arrive: the home ends with exactly what the room counted
        sock.next_id += 1
        sock.socket.sendall(sock.frame(1, json.dumps({"id": sock.next_id, "type": "message", "data": {"stop": True}}).encode()))
        stopping = time.time() + 10

        while time.time() < stopping and not (realtime("lat/ticks") or {}).get("stopped"):
            time.sleep(0.2)

        time.sleep(2)
        panel("close", {"roomId": room})

        for _, _, sock in players:
            sock.socket.close()

        time.sleep(3)
        counted = (realtime("lat/ticks") or {}).get("counted", {})
        ending = time.time() + 15

        # The last changes may still be on their way
        while time.time() < ending and any(counted.get(player) != data(who, "steps") for player, who, _ in players):
            time.sleep(0.5)

        lost = {player: (counted.get(player), data(who, "steps")) for player, who, _ in players if counted.get(player) != data(who, "steps")}

        if lost:
            logs = json.loads(call("GET", f"/api/game/rooms?id={game_id}", cookie=owner)[2]).get("logs", [])
            print("room logs:", json.dumps([line for line in logs if line.get("failed") or "wait" in line.get("message", "")][:20]))

        check(not lost or not EXACT, f"no step is lost or counted twice, the room and the home differ for {lost}")
        # A read and a write in one tick count exactly, also for the players whose data the home took: a handler waits for the one before it
        marks = {player: (counted.get(player), data(who, "mark")) for player, who, _ in players if data(who, "mark") != counted.get(player)}
        check(not marks or not EXACT, f"a read and a write in one tick keep counting, the room and the home differ for {marks}")

        # Every increment the handlers sent reached the home once, those that waited when the room closed too
        if os.environ.get("LATENCY_WORK") != "none":
            issued = (realtime("lat/ticks") or {}).get("issued", 0)
            status, _, text = call("POST", "/api/cache/get", {"key": "lat:hits", "shared": True}, extra=players[0][1])
            hits = (json.loads(text).get("entry") or {}).get("value") if status == 200 else None
            # The numbers were written before the increment of their tick, that one may be counted too
            check(hits is not None and issued <= hits <= issued + 1, f"the shared counter has every increment once, issued {issued}, got {hits} ({status} {text})")
    finally:
        delay(False)
        stop_node(node)


def test_remote_shutdown(admin, path):
    # A node that stops sends its last changes and gives the data of its players back before it goes
    node, node_url = start_node(0)
    code = forget_member(admin, path, node_url)
    node_port = int(node_url.rsplit(":", 1)[1])
    stopped = False

    try:
        check(call("POST", "/api/setup", {"role": "node", "code": code, "name": node_url, "language": "en", "region": "Europe"}, base=node_url)[0] == 201,
              "the node joins")
        owner = new_account("shutdown@example.com")
        check(give_plan(owner, "live") == 200, "a plan with rooms in two regions")
        game_id = json.loads(create_game(owner, "Stopping Rooms")[2])["game"]["id"]
        game_key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
        check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "players")

        def panel(where, body):
            status, _, text = call("POST", f"/api/game/rooms/{where}", {"gameId": game_id, **body}, cookie=owner)
            return status, json.loads(text) if text else {}

        status, _, text = call("POST", "/api/game/rooms/templates/create", {"gameId": game_id, "name": "busy", "playersOpen": True, "tickRate": 64, "source": """
local counted = {}

ansekai.tick(function(ctx)
  for _, player in ansekai.room.players() do
    ansekai.data.increment(player, "steps", 1)
    counted[player] = (counted[player] or 0) + 1
  end

  ansekai.realtime.set("stop/counted", counted)
end)
"""}, cookie=owner)
        check(status == 201 and panel("templates/publish", {"templateId": json.loads(text)["id"]})[0] == 200, "a room that counts")
        check(panel("regions", {"regions": ["Default", "Europe"]})[0] == 200, "rooms on the node")

        # The node of the tests before had this name and died, gossip pings it again within a few rounds and its region opens then
        ending = time.time() + 15

        while (opened := panel("open", {"template": "busy", "region": "Europe"}))[1].get("error") == "region_unavailable" and time.time() < ending:
            time.sleep(0.5)

        check(opened[0] == 201, f"a room on the node, got {opened}")
        room = opened[1]["id"]
        players = []

        for index in range(3):
            session = json.loads(call("POST", "/api/players/register", {"email": f"stop{index}@example.com", "password": "a good password"}, extra=game_key)[2])
            who = {**game_key, "Authorization": f"Bearer {session['token']}"}
            ending = time.time() + 10

            while "ticket" not in (joined := json.loads(call("POST", "/api/rooms/join", {"room": room}, extra=who)[2])) and time.time() < ending:
                time.sleep(0.2)

            sock = Socket(None, port=node_port, ticket=joined["ticket"])
            sock.next_id += 1
            sock.socket.sendall(sock.frame(1, json.dumps({"id": sock.next_id, "type": "hello"}).encode()))

            while "reply" not in sock.read_text():
                pass

            players.append((session["player"]["id"], who, sock))

        time.sleep(2)
        check(main_sql(f"SELECT count(*) FROM data_leases WHERE game_id = '{game_id}'") == "3", "the node holds the data of the three players")

        stop_node(node)
        stopped = True
        time.sleep(1)

        status, _, text = call("POST", "/api/realtime/get", {"path": "stop/counted"}, extra=game_key)
        counted = json.loads(text)["node"]["value"]

        def steps(who):
            status, _, text = call("POST", "/api/data/get", {"key": "steps"}, extra=who)
            return (json.loads(text).get("entry") or {}).get("value", 0)

        # The last tick may have been sent with or without the counts of the room
        apart = {player: (counted.get(player), steps(who)) for player, who, _ in players if abs((counted.get(player) or 0) - steps(who)) > 1}
        check(not apart, f"the home has the steps the room counted until it stopped, they differ for {apart}")
        check(main_sql(f"SELECT count(*) FROM data_leases WHERE game_id = '{game_id}'") == "0", "the node gave the data back")
    finally:
        if not stopped:
            stop_node(node)


# The rooms of a game on nodes of other regions, each test below starts from this. A step counts once it is saved: a busy machine ends a tick
# that runs out of its time, and the call it ends in saves nothing
COUNTING = """
local counted = {}

ansekai.tick(function(ctx)
  for _, player in ansekai.room.players() do
    ansekai.data.increment(player, "steps", 1)
    counted[player] = (counted[player] or 0) + 1
  end

  ansekai.realtime.set("count/" .. ansekai.room.id, counted)
end)
"""


class Network:
    def __init__(self, admin, path, email, regions):
        self.nodes = []

        # The second node of test_network was taken out of the network for good under its name, these use the first and the third
        for index, region in zip((0, 2), regions):
            node, url = start_node(index)
            code = forget_member(admin, path, url)
            self.nodes.append({"process": node, "url": url, "port": int(url.rsplit(":", 1)[1]), "region": region, "index": index})
            check(call("POST", "/api/setup", {"role": "node", "code": code, "name": url, "language": "en", "region": region}, base=url)[0] == 201,
                  f"a node joins in {region}")

        self.owner = new_account(email)
        check(give_plan(self.owner, "live") == 200, "a plan with rooms in many regions")
        self.game = json.loads(create_game(self.owner, "Far Rooms")[2])["game"]["id"]
        self.key = {"X-Ansekai-Key": game_detail(self.owner, self.game)["apiKey"]}
        check(call("POST", "/api/game/auth-method", {"gameId": self.game, "method": "email_password", "enabled": True}, cookie=self.owner)[0] == 200, "players")
        status, body = self.panel("templates/create", {"name": "count", "playersOpen": True, "tickRate": 64, "source": COUNTING})
        check(status == 201 and self.panel("templates/publish", {"templateId": body["id"]})[0] == 200, "a room that counts the steps of its players")
        check(self.panel("regions", {"regions": ["Default", *regions]})[0] == 200, "rooms in every region")

    def panel(self, where, body):
        status, _, text = call("POST", f"/api/game/rooms/{where}", {"gameId": self.game, **body}, cookie=self.owner)
        return status, json.loads(text) if text else {}

    def open(self, region):
        # A node that comes back under the name of one gossip saw die is pinged again within a few rounds, its region opens then
        ending = time.time() + 15

        while (result := self.panel("open", {"template": "count", "region": region}))[1].get("error") == "region_unavailable" and time.time() < ending:
            time.sleep(0.5)

        status, body = result
        check(status == 201, f"a room in {region}, got {status} {body}")
        return body["id"]

    def player(self, email):
        session = json.loads(call("POST", "/api/players/register", {"email": email, "password": "a good password"}, extra=self.key)[2])
        return session["player"]["id"], {**self.key, "Authorization": f"Bearer {session['token']}"}

    def join(self, room, who):
        ending = time.time() + 10

        while "ticket" not in (joined := json.loads(call("POST", "/api/rooms/join", {"room": room}, extra=who)[2])) and time.time() < ending:
            time.sleep(0.2)

        said = "" if "ticket" in joined else main_sql(f"SELECT open, node, close_reason, beat_at > created_at, now() - created_at FROM rooms WHERE id = '{room}'")
        check("ticket" in joined, f"a ticket for the room, got {joined}, its record says {said}")
        node = next((node for node in self.nodes if node["url"] == joined.get("url")), None)
        sock = Socket(None, port=node["port"] if node else PORT, ticket=joined["ticket"])
        sock.next_id += 1
        sock.socket.sendall(sock.frame(1, json.dumps({"id": sock.next_id, "type": "hello"}).encode()))

        while "reply" not in sock.read_text():
            pass

        return sock

    def steps(self, who):
        status, _, text = call("POST", "/api/data/get", {"key": "steps"}, extra=who)
        return (json.loads(text).get("entry") or {}).get("value", 0) if status == 200 else None

    def counted(self, room, player):
        status, _, text = call("POST", "/api/realtime/get", {"path": f"count/{room}"}, extra=self.key)
        # A room with nobody counted yet sends an empty table, which is an empty list in JSON
        value = json.loads(text)["node"]["value"] if status == 200 else {}
        return value.get(player, 0) if isinstance(value, dict) else 0

    def failures(self):
        # What went wrong in the rooms, for the message of a check that fails
        logs = json.loads(call("GET", f"/api/game/rooms?id={self.game}", cookie=self.owner)[2]).get("logs", [])
        return [line["message"] for line in logs if line.get("failed")][:12]

    def leases(self, player):
        return int(main_sql(f"SELECT count(*) FROM data_leases WHERE player_id = '{player}'"))

    def stop(self):
        for node in self.nodes:
            if node["process"].poll() is None:
                node["process"].send_signal(signal.SIGCONT)
                stop_node(node["process"])


def wait(condition, what, seconds=15):
    ending = time.time() + seconds

    while time.time() < ending:
        if condition():
            return

        time.sleep(0.2)

    check(False, what() if callable(what) else what)


def test_remote_crash(admin, path):
    # A node that dies with the data of players: the home takes it back at the first write, the players go on in another room
    network = Network(admin, path, "crash@example.com", ["Europe"])

    try:
        room = network.open("Europe")
        players = [network.player(f"crash{index}@example.com") for index in range(2)]
        sockets = [network.join(room, who) for _, who in players]
        wait(lambda: all(network.leases(player) == 1 for player, _ in players), "the node holds the data of both players")
        wait(lambda: all((network.steps(who) or 0) > 50 for _, who in players), "the steps reach the home")

        network.nodes[0]["process"].kill()
        network.nodes[0]["process"].wait()

        # A write on the home doesn't wait long for the dead node, it takes the data back and writes
        started = time.time()
        status, _, text = call("POST", "/api/data/set", {"key": "steps", "value": 1000}, extra=players[0][1])
        took = time.time() - started
        check(status == 200 and took < 4, f"a write on the home goes on without the dead node, it took {took:.1f} s and got {status} {text}")
        check(network.leases(players[0][0]) == 0 and network.steps(players[0][1]) == 1000, "the home holds the data again and has the write")

        # The other player plays on in a room on the home, its data comes back for that room too
        before = network.steps(players[1][1])
        home_room = network.open("Default")
        sockets.append(network.join(home_room, players[1][1]))
        wait(lambda: (network.steps(players[1][1]) or 0) > before + 20, "a room on the home counts on from what the dead node had sent")
    finally:
        network.stop()


def test_remote_hang(admin, path):
    # A node that stops answering for a while, as if the network between them broke: the home takes the data back and writes,
    # what the node changed meanwhile can't come back over it when it answers again
    network = Network(admin, path, "hang@example.com", ["Europe"])

    try:
        room = network.open("Europe")
        player, who = network.player("hang@example.com")
        sock = network.join(room, who)
        wait(lambda: network.leases(player) == 1 and (network.steps(who) or 0) > 50, "the node holds the data and counts")

        network.nodes[0]["process"].send_signal(signal.SIGSTOP)
        time.sleep(0.5)
        started = time.time()
        status, _, text = call("POST", "/api/data/set", {"key": "steps", "value": 100000}, extra=who)
        took = time.time() - started
        check(status == 200 and took < 4.5, f"a write on the home goes on without the stuck node, it took {took:.1f} s and got {status} {text}")

        network.nodes[0]["process"].send_signal(signal.SIGCONT)

        # The node finds its lease gone, takes the data again from what the home has and counts on from there
        wait(lambda: (network.steps(who) or 0) > 100000 + 20, "the room counts on from the write of the home", seconds=30)
        time.sleep(2)
        check(network.steps(who) > 100000, "what the node changed before it stopped never came back over the write")
    finally:
        network.stop()


def test_remote_move(admin, path):
    # A player plays in Europe, then in Asia: the data goes from one node to the other through the home and no step is lost
    network = Network(admin, path, "move@example.com", ["Europe", "Asia"])

    try:
        player, who = network.player("move@example.com")
        europe = network.open("Europe")
        sock = network.join(europe, who)
        wait(lambda: network.counted(europe, player) > 100, "the room in Europe counts")

        # The player leaves, the count of the room stays where it ended
        sock.socket.close()
        time.sleep(2)
        first = network.counted(europe, player)
        time.sleep(1)
        check(network.counted(europe, player) == first, "the room in Europe stopped counting the player")

        asia = network.open("Asia")
        sock = network.join(asia, who)
        wait(lambda: network.counted(asia, player) > 100, "the room in Asia counts")
        sock.socket.close()
        time.sleep(1.5)
        second = network.counted(asia, player)

        wait(lambda: network.steps(who) == first + second, lambda: f"the home has every step of both rooms: {first} + {second}, got {network.steps(who)}")
    finally:
        network.stop()


def test_home_away(admin, path):
    # The home of a game dies and comes back after more than the life of a lease: its room on the node played on meanwhile, the players stay in it and
    # everything it counted arrives
    network = Network(admin, path, "away@example.com", ["Europe"])

    try:
        room = network.open("Europe")
        player, who = network.player("away@example.com")
        sock = network.join(room, who)
        wait(lambda: network.leases(player) == 1 and (network.steps(who) or 0) > 50, "the node holds the data and counts")

        os.kill(server_process["pid"], signal.SIGKILL)
        server_process["process"].wait()
        before = float(main_sql(f"SELECT value::text FROM player_data WHERE player_id = '{player}' AND key = 'steps'"))
        time.sleep(35)
        restarted = subprocess.Popen([sys.argv[1]], env=server_environment)
        server_process["pid"] = restarted.pid
        server_process["process"] = restarted
        wait_for_server()

        # A tick is a 64th of a second, half of the 35 seconds is far more than what a new lease could count until the look
        wait(lambda: (network.steps(who) or 0) > before + 35 * 32, f"the steps of the time without the home arrive, before it were {before:.0f}", seconds=20)
        time.sleep(8)
        check(main_sql(f"SELECT open FROM rooms WHERE id = '{room}'") == "t", "the room is still open, its server gets time to tell about it")
        sock.socket.close()
        time.sleep(2)
        wait(lambda: network.steps(who) == network.counted(room, player), lambda: f"every step is there, the room counted {network.counted(room, player)}, got {network.steps(who)}, it heard {network.failures()}")
        check(network.panel("close", {"roomId": room})[0] == 200, "the room closes")
    finally:
        network.stop()


def test_node_comes_back(admin, path):
    # A node that died starts again before its leases ran out: it holds the same lease, and its first changes count like any others
    network = Network(admin, path, "again@example.com", ["Europe"])

    try:
        player, who = network.player("again@example.com")
        first_sock = network.join(network.open("Europe"), who)
        wait(lambda: network.leases(player) == 1 and (network.steps(who) or 0) > 200, "the node holds the data and counts")
        node = network.nodes[0]
        node["process"].kill()
        node["process"].wait()
        first_sock.socket.close()
        node["process"], _ = start_node_again(node["process"], node["index"])
        before = network.steps(who)
        check(network.leases(player) == 1, "the home still knows the lease")

        room = network.open("Europe")
        sock = network.join(room, who)
        wait(lambda: network.counted(room, player) > 30, "the new room counts")
        sock.socket.close()
        time.sleep(2)
        wait(lambda: network.steps(who) == before + network.counted(room, player),
             lambda: f"the first steps after the start aren't taken for old ones, before {before} and {network.counted(room, player)} in the new room, got {network.steps(who)}, it heard {network.failures()}")

        # One player is one player, in whatever letters the code writes its id
        status, body = network.panel("templates/create", {"name": "names", "playersOpen": True, "tickRate": 16, "source": """
ansekai.on("join", function(ctx, player)
  local loud = string.upper(player)
  ansekai.data.set(player, "coins", 100)
  ansekai.data.set(loud, "coins", 7)
  local nobody, problem = pcall(ansekai.data.get, "nobody", "coins")
  -- Half a letter is no text the servers can send each other as it is, what comes after it still arrives
  ansekai.realtime.set("names/cut", string.sub("\\195\\169", 1, 1))
  ansekai.realtime.set("names/done", { quiet = ansekai.data.get(player, "coins"), loud = ansekai.data.get(loud, "coins"), nobody = nobody, problem = tostring(problem) })
end)
"""})
        check(status == 201, f"a room that writes an id in two ways, got {status} {body}")
        check(network.panel("templates/publish", {"templateId": body["id"]})[0] == 200, "it is published")
        status, body = network.panel("open", {"template": "names", "region": "Europe"})
        check(status == 201, f"it opens on the node, got {status} {body}")
        names_sock = network.join(body["id"], who)

        def done():
            status, _, text = call("POST", "/api/realtime/get", {"path": "names/done"}, extra=network.key)
            return json.loads(text)["node"]["value"] if status == 200 else None

        wait(lambda: done() is not None, "the room did it")
        check(done()["quiet"] == 7 and done()["loud"] == 7, f"both names are the same data, got {done()}")
        check(done()["nobody"] is False and "no such player" in done()["problem"], f"what is no id is no player, got {done()}")
        check(network.leases(player) == 1 and int(main_sql(f"SELECT count(*) FROM data_leases WHERE lower(player_id::text) = '{player}'")) == 1, "one lease for one player")
        names_sock.socket.close()
    finally:
        network.stop()


def test_remote_gift(admin, path):
    # Code of the home writes one player and then another one who plays in a room on the node: it goes through each time, and neither the gift nor a step
    # of the room is lost
    network = Network(admin, path, "gift@example.com", ["Europe"])

    try:
        room = network.open("Europe")
        giver, giver_who = network.player("gift.giver@example.com")
        taker, taker_who = network.player("gift.taker@example.com")
        sock = network.join(room, taker_who)
        wait(lambda: network.leases(taker) == 1 and (network.steps(taker_who) or 0) > 50, "the node holds the data of the one who gets the gifts")
        plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": network.game, "name": "gifts", "source": """
ansekai.rpc("gift", function(ctx, params)
  ansekai.data.increment(ctx.player, "given", 1)
  ansekai.data.increment(params.to, "coins", 5)
  return true
end)
"""}, cookie=network.owner)[2])["id"]
        check(call("POST", "/api/game/plugins/publish", {"gameId": network.game, "pluginId": plugin}, cookie=network.owner)[0] == 200, "code that gives coins")
        took = []

        for _ in range(5):
            started = time.time()
            status, _, text = call("POST", "/api/plugins/call", {"name": "gift", "params": {"to": taker}}, extra=giver_who)
            took.append(time.time() - started)
            check(status == 200, f"a gift goes through, got {status} {text} after {took[-1]:.1f} s")
            time.sleep(1.5)

        print(f"network: a gift to a player on another server took {', '.join(f'{one:.2f} s' for one in took)}")
        sock.socket.close()
        time.sleep(3)

        def value(who, name):
            status, _, text = call("POST", "/api/data/get", {"key": name}, extra=who)
            return (json.loads(text).get("entry") or {}).get("value") if status == 200 else None

        wait(lambda: value(giver_who, "given") == 5 and value(taker_who, "coins") == 25, f"every gift is there once, got {value(giver_who, 'given')} and {value(taker_who, 'coins')}")
        lost = network.counted(room, taker) - network.steps(taker_who)
        logs = json.loads(call("GET", f"/api/game/rooms?id={network.game}", cookie=network.owner)[2]).get("logs", [])
        print("network: the room heard", json.dumps([line["message"] for line in logs if line.get("failed")])[:1500])
        print(f"network: the room counted {network.counted(room, taker)} steps meanwhile, {lost} of them are missing")
        check(lost == 0, f"and no step of the room is lost, {lost} are")
    finally:
        network.stop()


def test_remote_open(admin, path):
    # Code of the game opens rooms in the middle of its transaction: they start once it is saved, find what the code wrote before, and there is none
    # when the code fails
    network = Network(admin, path, "open@example.com", ["Europe"])

    try:
        first, first_who = network.player("open.first@example.com")
        second, second_who = network.player("open.second@example.com")
        _, third_who = network.player("open.third@example.com")

        for name, source in (("reader", """
ansekai.start(function(ctx)
  ansekai.realtime.set("seen/" .. ansekai.room.data, { plan = ansekai.realtime.get("plan/" .. ansekai.room.data), room = ansekai.room.id })
end)
"""), ("broken", 'if ansekai.room.data then error("this room never starts") end')):
            status, body = network.panel("templates/create", {"name": name, "playersOpen": True, "source": source})
            check(status == 201, f"the template {name}, got {status} {body}")
            status, body = network.panel("templates/publish", {"templateId": body["id"]})
            check(status == 200, f"it is published, got {status} {body}")

        plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": network.game, "name": "opener", "source": """
ansekai.rpc("open", function(ctx, params)
  ansekai.realtime.set("plan/" .. params.name, { map = params.name })
  local room = ansekai.rooms.create(params.template or "reader", { region = params.region, players = { params.first }, data = params.name })
  local added = ansekai.rooms.add(room, params.second)

  if params.close then
    ansekai.rooms.close(room, { why = "not needed" })
  end

  -- The database takes its time for these, the server of the room hears nothing of the room meanwhile and tells nothing about it
  for index = 1, 3 do
    ansekai.realtime.set("slow/" .. index, params.name)
  end

  if params.fail then
    error("the code changed its mind")
  end

  return { room = room, added = added }
end)
"""}, cookie=network.owner)[2])["id"]
        check(call("POST", "/api/game/plugins/publish", {"gameId": network.game, "pluginId": plugin}, cookie=network.owner)[0] == 200, "code that opens rooms")
        main_sql("CREATE FUNCTION e2e_slow() RETURNS trigger LANGUAGE plpgsql AS 'BEGIN PERFORM pg_sleep(0.7); RETURN NEW; END'; "
                 "CREATE TRIGGER e2e_slow BEFORE INSERT ON realtime_nodes FOR EACH ROW WHEN (NEW.path LIKE 'slow/%') EXECUTE FUNCTION e2e_slow()")

        def run(name, **params):
            status, _, text = call("POST", "/api/plugins/call", {"name": "open", "params": {"name": name, "first": first, "second": second, **params}}, extra=first_who)
            return status, json.loads(text)

        def shared(where):
            status, _, text = call("POST", "/api/realtime/get", {"path": where}, extra=network.key)
            return json.loads(text)["node"]["value"] if status == 200 else None

        def told():
            logs = json.loads(call("GET", f"/api/game/rooms?id={network.game}", cookie=network.owner)[2]).get("logs", [])
            return [line["message"] for line in logs][:8]

        def record(room):
            return main_sql(f"SELECT open || ' ' || COALESCE(close_reason, '') FROM rooms WHERE id = '{room}'")

        for region in ("Europe", "Default"):
            status, body = run(region, region=region)
            check(status == 200 and body["result"]["added"] is True, f"the code opens a room in {region}, got {status} {body}")
            room = body["result"]["room"]
            wait(lambda: shared(f"seen/{region}") is not None, lambda: f"its start ran, the room is {record(room)} and the logs say {told()}")
            check(shared(f"seen/{region}") == {"plan": {"map": region}, "room": room}, f"it found what the code wrote before, got {shared(f'seen/{region}')}")

            for who in (first_who, second_who):
                check("ticket" in json.loads(call("POST", "/api/rooms/join", {"room": room}, extra=who)[2]), "the two players of the code may join")

            check(json.loads(call("POST", "/api/rooms/join", {"room": room}, extra=third_who)[2]).get("error") == "not_invited", "nobody else")
            time.sleep(3)
            check(record(room) == "true", f"the room stays open, got {record(room)}")

            rooms = main_sql(f"SELECT count(*) FROM rooms WHERE game_id = '{network.game}'")
            status, body = run(f"undone {region}".replace(" ", "/"), region=region, fail=True)
            check(status == 500, f"the code fails, got {status} {body}")
            time.sleep(1)
            check(main_sql(f"SELECT count(*) FROM rooms WHERE game_id = '{network.game}'") == rooms and shared(f"seen/undone/{region}") is None, "no room of it is left and none ran")

            status, body = run(f"closed/{region}", region=region, close=True)
            check(status == 200 and record(body["result"]["room"]) == "false code", f"a room it closed again is closed, got {status} {body}")
            time.sleep(0.5)
            check(shared(f"seen/closed/{region}") is None, "and never started")

            # The code of the room ends at once, on this server that was before the record was saved
            status, body = run(f"broken/{region}", region=region, template="broken")
            check(status == 200, f"a room with broken code opens, got {status} {body}")
            wait(lambda: record(body["result"]["room"]).startswith("false error"), lambda: f"and its record says how it ended, got {record(body['result']['room'])}", 5)

        # A server that is gone: the room is closed again, and the logs of the game say why
        network.nodes[0]["process"].kill()
        network.nodes[0]["process"].wait()
        status, body = run("gone", region="Europe")

        if status == 200:
            wait(lambda: record(body["result"]["room"]).startswith("false"), lambda: f"the room is closed, got {record(body['result']['room'])}", 5)
            check(any("didn't start" in line for line in told()), f"the logs tell it, got {told()}")
    finally:
        main_sql("DROP TRIGGER IF EXISTS e2e_slow ON realtime_nodes; DROP FUNCTION IF EXISTS e2e_slow()")
        network.stop()


def test_remote_flood(admin, path):
    # The room of one game writes as much as it can and asks for something new all the time: its own calls still get their answers, so do the calls of
    # another game on the same server, and when the home goes quiet what waits has an end
    network = Network(admin, path, "flood@example.com", ["Europe"])

    try:
        calm = Network.__new__(Network)
        calm.nodes, calm.owner = network.nodes, new_account("calm@example.com")
        check(give_plan(calm.owner, "live") == 200, "another account")
        calm.game = json.loads(create_game(calm.owner, "Calm Rooms")[2])["game"]["id"]
        calm.key = {"X-Ansekai-Key": game_detail(calm.owner, calm.game)["apiKey"]}
        check(calm.panel("regions", {"regions": ["Default", "Europe"]})[0] == 200, "with rooms in the same region")
        counter = """
local asked, answered = 0, 0

ansekai.tick(function(ctx, dt)
  asked += 1
  -- A path nobody read before waits for the home each time
  ansekai.realtime.get("nothing/" .. asked)
  answered += 1
  ansekai.realtime.set("answered", answered)
end)
"""
        flood = """
local filler = string.rep("x", 11000)
local number = 0

ansekai.tick(function(ctx, dt)
  for index = 1, 40 do
    number += 1
    ansekai.cache.set("flood/" .. number, filler, { ttl = 60 })
  end
end)
"""
        rooms = {}

        for one, sources in ((network, {"flood": flood, "counter": counter}), (calm, {"counter": counter})):
            for name, source in sources.items():
                status, body = one.panel("templates/create", {"name": name, "tickRate": 32 if name == "flood" else 8, "source": source})
                check(status == 201 and one.panel("templates/publish", {"templateId": body["id"]})[0] == 200, f"the template {name}, got {status} {body}")

        def answered(one):
            status, _, text = call("POST", "/api/realtime/get", {"path": "answered"}, extra=one.key)
            return json.loads(text)["node"]["value"] if status == 200 else 0

        def memory():
            with open(f"/proc/{network.nodes[0]['process'].pid}/status") as file:
                return int(next(line for line in file if line.startswith("VmRSS")).split()[1]) // 1024

        def start(one, name):
            # A node under the name of one that the test before stopped is heard again within a few rounds of gossip
            ending = time.time() + 15

            while (result := one.panel("open", {"template": name, "region": "Europe"}))[1].get("error") == "region_unavailable" and time.time() < ending:
                time.sleep(0.5)

            status, body = result
            check(status == 201, f"a room of {name}, got {status} {body}")
            rooms[name] = body["id"]

        start(network, "flood")
        time.sleep(3)
        start(network, "counter")
        start(calm, "counter")
        time.sleep(4)
        before = {one.game: answered(one) for one in (network, calm)}
        time.sleep(6)
        rates = {one.game: (answered(one) - before[one.game]) / 6 for one in (network, calm)}
        print(f"network: with a flood beside it a room got {rates[calm.game]:.1f} answers in a second, a room of the same game {rates[network.game]:.1f}")
        check(rates[calm.game] > 4, f"a room of another game gets its answers, {rates[calm.game]:.1f} in a second")
        check(rates[network.game] > 1, f"and so does a room of the same game, {rates[network.game]:.1f} in a second")

        # The home goes quiet: thousands of writes wait, their bytes have a limit and not only their number
        used = memory()
        server_process["process"].send_signal(signal.SIGSTOP)
        time.sleep(15)
        grown = memory() - used
        server_process["process"].send_signal(signal.SIGCONT)
        print(f"network: the server of the rooms grew by {grown} MB while the home was quiet")
        check(grown < 150, f"what waits for a home has an end, the server grew by {grown} MB")
        wait(lambda: answered(calm) > before[calm.game] + rates[calm.game] * 6 + 20, "the rooms go on once the home answers", 40)
    finally:
        server_process["process"].send_signal(signal.SIGCONT)
        network.stop()


def test_blocked_call(admin, path):
    # A call that can't wait in the background, like one inside of a sort, ends after ten seconds however long the home stays quiet
    network = Network(admin, path, "blocked@example.com", ["Europe"])

    try:
        player, _ = network.player("blocked.player@example.com")
        status, body = network.panel("templates/create", {"name": "blocker", "playersOpen": True, "tickRate": 16, "source": """
local ticks = 0

ansekai.tick(function(ctx, seconds)
  ticks += 1

  if ticks > 60 and seconds > 3 then
    ansekai.realtime.set("gap", seconds)
  end

  if ticks == 60 then
    ansekai.realtime.set("ready", true)
  end

  if ticks == 100 then
    table.sort({ 2, 1 }, function(first, second)
      pcall(ansekai.data.increment, "PLAYER", "blocked", 1)
      return first < second
    end)
  end
end)
""".replace("PLAYER", player)})
        check(status == 201 and network.panel("templates/publish", {"templateId": body["id"]})[0] == 200, f"a room that waits where it can't yield, got {status} {body}")
        status, body = network.panel("open", {"template": "blocker", "region": "Europe"})
        check(status == 201, f"it opens, got {status} {body}")

        def shared(where):
            status, _, text = call("POST", "/api/realtime/get", {"path": where}, extra=network.key)
            return json.loads(text)["node"]["value"] if status == 200 else None

        wait(lambda: shared("ready"), "the room ticks")
        server_process["process"].send_signal(signal.SIGSTOP)
        time.sleep(25)
        server_process["process"].send_signal(signal.SIGCONT)
        wait(lambda: shared("gap") is not None, lambda: f"the room goes on, it heard {network.failures()}", 20)
        print(f"network: a call that couldn't yield held its room for {shared('gap'):.1f} s while the home was quiet")
        check(8 < shared("gap") < 12, f"it ends after ten seconds, got {shared('gap')}")
    finally:
        server_process["process"].send_signal(signal.SIGCONT)
        network.stop()


def test_older_node(admin, path):
    # A real server of an older release beside the main of now: E2E_OLDER_NODE is its binary, E2E_OLDER_NODE_DIR the backend folder it was built from.
    # Everything its rooms write arrives, also what they wrote while the main had no database or started again
    binary = os.environ.get("E2E_OLDER_NODE")

    if not binary:
        print("skipped a node of an older release: no E2E_OLDER_NODE")
        return

    network = Network(admin, path, "older.node@example.com", ["Europe"])

    try:
        def restart():
            server_process["process"].terminate()
            server_process["process"].wait()
            server_process["process"] = subprocess.Popen([sys.argv[1]], env=server_environment)
            server_process["pid"] = server_process["process"].pid
            wait_for_server()

        # It joined with the build of now, the build before this one knows no code of the main; a main that starts again hears of its format from it
        for node in network.nodes:
            stop_node(node["process"])

        restart()

        for node in network.nodes:
            before = node["process"]
            fresh = subprocess.Popen([binary], env=before.environment, cwd=os.environ["E2E_OLDER_NODE_DIR"])
            fresh.files, fresh.environment = before.files, before.environment
            nodes.append(fresh)
            node["process"] = fresh
            wait_for_node(node["port"])

        status, body = network.panel("templates/create", {"name": "writer", "playersOpen": True, "tickRate": 16, "source": """
local number = 1

-- Counted once it is written: a busy machine stops a tick for its time, and the next one writes the same number
ansekai.tick(function(ctx, seconds)
  if number <= 500 then
    ansekai.realtime.set("log/" .. ansekai.room.id .. "/" .. number, number)
    number += 1
  end
end)
"""})
        check(status == 201 and network.panel("templates/publish", {"templateId": body["id"]})[0] == 200, f"a room that writes, got {status} {body}")

        def written(room):
            return int(main_sql(f"SELECT count(*) FROM realtime_nodes WHERE game_id = '{network.game}' AND path LIKE 'log/{room}/%'"))

        for transport in ("tcp", "quic", "http"):
            check(call("POST", "/api/admin/network/transport", {"transport": transport}, cookie=admin, extra={"X-Ansekai-Admin": path})[0] == 200, f"calls over {transport}")
            ending = time.time() + 20

            while (result := network.panel("open", {"template": "writer", "region": "Europe"}))[0] != 201 and time.time() < ending:
                time.sleep(0.5)

            check(result[0] == 201, f"a room on the old server, got {result}")
            room = result[1]["id"]
            wait(lambda: written(room) > 30, "it writes")
            proxies["database"].set("down")
            time.sleep(6)
            proxies["database"].set("up")
            time.sleep(1)
            restart()
            missing = lambda: main_sql(f"SELECT string_agg(n::text, ', ') FROM generate_series(1, 500) n WHERE NOT EXISTS (SELECT 1 FROM realtime_nodes WHERE path = 'log/{room}/' || n)")
            wait(lambda: written(room) == 500, lambda: f"over {transport} every write arrives, of 500 there are missing: {missing()}", 60)
            check(network.panel("close", {"roomId": room})[0] == 200, "the room closes")
    finally:
        proxies["database"].set("up")
        call("POST", "/api/admin/network/transport", {"transport": "tcp"}, cookie=admin, extra={"X-Ansekai-Admin": path})
        network.stop()
