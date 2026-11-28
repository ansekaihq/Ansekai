import json
import os
import subprocess
import time

from harness import *  # noqa: F401,F403
from clients import *  # noqa: F401,F403
from wire import *  # noqa: F401,F403

# A room on a node far from its game: every packet between the servers waits, like between two regions
DELAY_MS = int(os.environ.get("LATENCY_DELAY_MS", "100"))  # Each way, so a trip takes 200 ms or more
PLAYERS = 15  # A tick may make 50 calls: 3 for each player, 2 for the game and 1 for the numbers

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
    run = lambda *command: subprocess.run(["sudo", "-n", "tc", *command], check=False, capture_output=True)
    run("qdisc", "del", "dev", "lo", "root")

    if not on:
        return

    run("qdisc", "add", "dev", "lo", "root", "handle", "1:", "prio", "bands", "3", "priomap", *["1"] * 16)
    run("qdisc", "add", "dev", "lo", "parent", "1:3", "handle", "30:", "netem", "delay", f"{DELAY_MS}ms")

    for side in ("dport", "sport"):
        run("filter", "add", "dev", "lo", "parent", "1:", "protocol", "ip", "prio", "1", "u32", "match", "ip", side, "4096", "0xff80", "flowid", "1:3")


def test_remote_latency(admin, path):
    status, _, text = call("GET", "/api/admin/network", cookie=admin, extra={"X-Ansekai-Admin": path})
    key = json.loads(text)["key"]
    node, node_url = start_node(0)
    node_port = int(node_url.rsplit(":", 1)[1])

    try:
        status, _, text = call("POST", "/api/setup", {"role": "node", "key": key, "seed": BASE, "name": node_url, "language": "en", "region": "Europe"}, base=node_url)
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

  for _, player in ansekai.room.players() do
    counted[player] = (counted[player] or 0) + 1
    """ + WORK + """
  end

  if WORK then
    local seen = ansekai.realtime.get("lat/seen") or 0
    ansekai.realtime.set("lat/seen", seen + 1)
  end

  ansekai.realtime.set("lat/ticks", { ticks = ticks, rate = ticks / math.max(now - since, 0.001), slowest = slowest, counted = counted })
end)

ansekai.on("message", function(ctx, player, message)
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

        delay(True)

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

        # Close it and let the last changes arrive: the home ends with exactly what the room counted
        panel("close", {"roomId": room})

        for _, _, sock in players:
            sock.socket.close()

        time.sleep(3)
        counted = (realtime("lat/ticks") or {}).get("counted", {})
        lost = {player: (counted.get(player), data(who, "steps")) for player, who, _ in players if counted.get(player) != data(who, "steps")}

        check(not lost, f"no step is lost or counted twice, the room and the home differ for {lost}")
        check(all(data(who, "mark") == counted.get(player) for player, who, _ in players), "a read and a write in one tick keep counting")
    finally:
        delay(False)
        stop_node(node)
