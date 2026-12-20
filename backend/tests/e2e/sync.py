"""Synced objects of a room with a world: moves that keep to the rules reach the others, moves through walls and jumps come back corrected and reported."""

import json
import math
import struct
import time

import worlds
from clients import Socket
from harness import *  # noqa: F401,F403
from wire import wire_read, wire_read_text, wire_read_varint, wire_text, wire_value, wire_varint


class Player:
    """A player of a room on the binary format, like the native SDK speaks it."""

    def __init__(self, ticket):
        self.sock = Socket(None, ticket=ticket)
        self.calls = 0
        self.events = []    # (name, data)
        self.snapshots = []  # {object: (position, rotation, velocity)}
        self.fulls = []      # The count of every full snapshot
        self.seq = 0

    def send(self, payload):
        self.sock.socket.sendall(self.sock.frame(2, payload))

    def take(self, payload):
        if payload[0] == 0x92:
            name, index = wire_read_text(payload, 1)
            data, index = wire_read(payload, index)
            self.events.append((name, data))
        elif payload[0] == 0x95:
            full = payload[9] == 1
            index = 10

            if full:
                total, index = wire_read_varint(payload, index)
                self.fulls.append(total)

            count, index = wire_read_varint(payload, index)
            objects = {}

            for _ in range(count):
                number, index = wire_read_varint(payload, index)
                values = struct.unpack_from("<10f", payload, index)
                index += 40
                objects[number] = (values[0:3], values[3:7], values[7:10])

            check(index == len(payload), "a snapshot is whole")
            self.snapshots.append(objects)

    def call(self, kind, data=None):
        self.calls += 1
        self.send(bytes([0x81]) + wire_varint(self.calls) + wire_text(kind) + wire_value(data))

        while True:
            opcode, payload = self.sock.read_frame()

            if opcode != 2:
                continue

            if payload[0] == 0x91:
                got, index = wire_read_varint(payload, 1)
                status, index = wire_read_varint(payload, index)
                reply, index = wire_read(payload, index)

                if got == self.calls:
                    return status, reply
            else:
                self.take(payload)

    def move(self, number, epoch, position, moment, rotation=(0, 0, 0, 1), velocity=(0, 0, 0)):
        self.seq += 1
        self.send(bytes([0x85]) + wire_varint(number) + wire_varint(epoch) + wire_varint(self.seq) + struct.pack("<d", moment) +
                  struct.pack("<10f", *position, *rotation, *velocity))

    def listen(self, seconds):
        """Take what comes for a while."""
        ending = time.time() + seconds
        self.sock.socket.settimeout(0.05)

        while time.time() < ending:
            try:
                opcode, payload = self.sock.read_frame()
            except (TimeoutError, OSError):
                continue

            if opcode == 2:
                self.take(payload)

        self.sock.socket.settimeout(5)

    def events_named(self, name):
        return [data for kind, data in self.events if kind == name]

    def last_seen(self, number):
        for objects in reversed(self.snapshots):
            if number in objects:
                return objects[number][0]

        return None


def course():
    """A floor whose top is at y 0, a wall across x at 5 whose near face is at 4.5, and a step of 0.2 m beyond x -4."""
    return worlds.world_file([
        {"name": "Floor", "position": [0, -0.5, 0], "shape": {"type": "box", "halfExtents": [30, 0.5, 30]}},
        {"name": "Wall", "position": [5, 3, 0], "shape": {"type": "box", "halfExtents": [0.5, 3, 10]}},
        {"name": "Step", "position": [-8, 0.1, 0], "shape": {"type": "box", "halfExtents": [4, 0.1, 10]}},
    ])


def test_sync():
    owner = new_account("sync.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for synced rooms")
    game_id = json.loads(create_game(owner, "Sync Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for synced rooms")

    def player(email):
        session = json.loads(call("POST", "/api/players/register", {"email": email, "password": "a good password"}, extra=key)[2])
        return {**key, "Authorization": f"Bearer {session['token']}"}, session["player"]["id"]

    alice_key, alice_id = player("sync.alice@example.com")
    bob_key, bob_id = player("sync.bob@example.com")

    def panel(path, body):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    def read(path):
        status, _, text = call("POST", "/api/realtime/get", {"path": path}, extra=key)
        return json.loads(text)["node"]["value"] if status == 200 else None

    world = worlds.upload_world(owner, game_id, course(), "Course")["world"]

    # The code of the room hears each report, here it only keeps the last one of each player
    status, made = panel("templates/create", {"name": "course", "tickRate": 32, "source": """
ansekai.on("cheat", function(ctx, player, report)
  ansekai.realtime.set("cheat/" .. player, report)
end)
"""})
    template = made["id"]
    check(panel("templates/save", {"templateId": template, "worldId": world["id"]})[0] == 200 and panel("templates/publish", {"templateId": template})[0] == 200, "a template with the course")
    status, body = panel("open", {"template": "course"})
    room = body["id"]

    def enter(who):
        status, _, text = call("POST", "/api/rooms/join", {"room": room}, extra=who)
        joined = Player(json.loads(text)["ticket"])
        check(joined.call("hello")[0] == 200, "a binary player says hello")
        return joined

    alice = enter(alice_key)
    bob = enter(bob_key)

    capsule = {"prefab": "Hero", "data": {"name": "Alice"}, "shape": {"kind": "capsule", "radius": 0.4, "height": 1, "center": [0, 0.9, 0]},
               "maxSpeed": 6, "position": [0, 0, 0]}
    check(alice.call("sync.spawn", {**capsule, "authority": "server"}) == (400, {"error": "invalid_authority"}), "only a player authority comes in the first part")
    check(alice.call("sync.spawn", {**capsule, "shape": {"kind": "teapot"}})[1] == {"error": "invalid_object"}, "a shape the server can check")
    status, reply = alice.call("sync.spawn", capsule)
    hero = reply.get("object")
    check(status == 200 and hero, f"alice makes her hero, got {status} {reply}")

    bob.listen(0.3)
    spawned = bob.events_named("sync.spawned")
    check(any(item["object"] == hero and item["owner"] == alice_id and item["prefab"] == "Hero" and item["data"] == {"name": "Alice"} for item in spawned),
          f"bob hears of it with its prefab and data, got {spawned}")

    clock = time.time()  # The clock of the room is the wall clock of the server, here the same machine
    epoch = 0

    def walk(points, every=1 / 30):
        """A client moves in real time like a game does, a move a frame: the server never lets a client claim more time than it took to arrive."""
        nonlocal clock

        for point in points:
            clock += every
            time.sleep(max(clock - time.time(), 0))
            alice.move(hero, epoch, point, clock)

        alice.listen(0.25)
        bob.listen(0.25)

    # Walking along at 4.5 m/s keeps to the rules, bob sees her move and she gets nothing back
    walk([(0.15 * step, 0, 0) for step in range(1, 11)])
    check(bob.last_seen(hero) is not None and abs(bob.last_seen(hero)[0] - 1.5) < 0.01, f"bob sees her where she walked, got {bob.last_seen(hero)}")
    check(alice.events_named("sync.correction") == [] and read(f"cheat/{alice_id}") is None, "a fair walk is neither corrected nor reported")

    # Close along the wall, she touches it with her skin, and up the step of 0.2 m: neither is a hit
    # Steps of 0.3 m every 0.06 s are 5 m/s, under her 6
    walk([(1.5 + 0.3 * step, 0, 0) for step in range(1, 9)], every=0.06)
    walk([(4.1, 0, 0.15 * step) for step in range(1, 11)])  # Her side at 4.5 is on the face of the wall
    walk([(4.1 - 0.3 * step, 0, 1.5) for step in range(1, 11)], every=0.06)
    walk([(1.1 - 0.3 * step, 0, 1.5) for step in range(1, 21)], every=0.06)
    walk([(-4.9 - 0.3 * step, 0.2 if step > 1 else 0, 1.5) for step in range(1, 6)], every=0.06)
    check(alice.events_named("sync.correction") == [] and read(f"cheat/{alice_id}") is None,
          f"sliding along a wall and climbing a step are fair, got {alice.events_named('sync.correction')} {read(f'cheat/{alice_id}')}")
    back = bob.last_seen(hero)
    check(back is not None and abs(back[0] + 6.4) < 0.01 and abs(back[1] - 0.2) < 0.01, f"she stands on the step, got {back}")

    # Back near the wall, then through it a second later: slow enough for her speed, but the way crosses the wall
    walk([(-6.4 + 0.3 * step, 0, 1.5) for step in range(1, 36)], every=0.06)
    standing = bob.last_seen(hero)
    time.sleep(1)
    walk([(7, 0, 1.5)], every=1)
    corrections = alice.events_named("sync.correction")
    check(len(corrections) == 1 and corrections[0]["object"] == hero and corrections[0]["epoch"] == 1 and abs(corrections[0]["position"][0] - standing[0]) < 0.01,
          f"a move through the wall comes back to where she stood, got {corrections}")
    report = read(f"cheat/{alice_id}")
    check(report and report["kind"] == "wall" and report["object"] == hero and 0 < report["suspicion"] < 1, f"the code of the room hears it, got {report}")
    bob.listen(1.2)
    check(bob.last_seen(hero)[0] < 4.5, f"bob never sees her beyond the wall, got {bob.last_seen(hero)}")

    # Moves made before the correction came from the refused place: dropped, and once a round trip passed the correction goes again,
    # it may have been lost like a push of UDP
    for x in (7.3, 7.4, 7.5):
        clock += 1 / 30
        alice.move(hero, 0, (x, 0, 1.5), clock)

    alice.listen(0.3)
    corrections = alice.events_named("sync.correction")
    check(len(corrections) == 2 and corrections[1] == corrections[0], f"moves of the old epoch bring the same correction again, once, got {corrections}")
    time.sleep(0.6)
    epoch = 1
    walk([(standing[0] - 0.2, 0, 1.5)])
    bob.listen(0.3)
    check(abs(bob.last_seen(hero)[0] - (standing[0] - 0.2)) < 0.01, f"the next epoch moves her again, got {bob.last_seen(hero)}")

    # Twenty meters in a frame is a jump, the suspicion grows with each report
    walk([(standing[0] - 20, 0, 1.5)])
    corrections = alice.events_named("sync.correction")
    second = read(f"cheat/{alice_id}")
    check(len(corrections) == 3 and corrections[2]["epoch"] == 2, f"a jump is corrected too, got {corrections}")
    check(second["kind"] == "teleport" and second["suspicion"] > report["suspicion"], f"and reported with more suspicion, got {second}")

    ending = time.time() + 5

    while time.time() < ending and not any("cheat:" in line["message"] and alice_id in line["message"]
                                           for line in json.loads(call("GET", f"/api/game/rooms?id={game_id}", cookie=owner)[2])["logs"]):
        time.sleep(0.2)

    check(time.time() < ending, "the log of the room has the reports")

    # A client that saw an object in a snapshot it was never told of asks for every object, and a full snapshot says how many there are
    status, listed = bob.call("sync.list")
    check(status == 200 and [item["object"] for item in listed["objects"]] == [hero] and listed["objects"][0]["prefab"] == "Hero", f"the objects of the room, got {listed}")
    bob.listen(1.2)
    check(bob.fulls and bob.fulls[-1] == 1, f"bob gets full snapshots with one object of others in all, got {bob.fulls}")
    alice.listen(1.2)
    check(alice.fulls and alice.fulls[-1] == 0, f"alice gets them too, empty since her own isn't in them, got {alice.fulls}")

    # A player takes away one of its objects, only its own
    status, spare = alice.call("sync.spawn", {**capsule, "position": [0, 0, -3]})
    check(bob.call("sync.despawn", {"object": spare["object"]}) == (404, {"error": "object_not_found"}), "nobody else takes it away")
    check(alice.call("sync.despawn", {"object": spare["object"]}) == (200, {}), "its owner does")
    bob.listen(0.4)
    check(spare["object"] in [item["object"] for item in bob.events_named("sync.despawned")], "and the others hear it")

    # Her objects go with her
    alice.call("leave")
    bob.listen(0.4)
    check(hero in [item["object"] for item in bob.events_named("sync.despawned")], "bob hears that her hero is gone")

    # The room has no objects now, full snapshots with nothing in them go on a while: a client that missed the last despawn learns it from them
    bob.fulls.clear()
    bob.listen(1.5)
    check(0 in bob.fulls, f"full snapshots go on after the last object went, got {bob.fulls}")

    # A template can kick a player whose suspicion passes a line, nobody is kicked without one
    for wrong in (0, 1, 1.5, "high"):
        check(panel("templates/save", {"templateId": template, "kickSuspicion": wrong})[1].get("error") == "invalid_kick_suspicion", f"{wrong!r} is no line")

    check(panel("templates/save", {"templateId": template, "kickSuspicion": 0.5})[0] == 200, "a line of 0.5")
    check(json.loads(call("GET", f"/api/game/room-template?id={game_id}&templateId={template}", cookie=owner)[2])["template"]["kickSuspicion"] == 0.5, "the template keeps it")
    room = panel("open", {"template": "course"})[1]["id"]
    carol_key, carol_id = player("sync.carol@example.com")
    carol = enter(carol_key)
    jumper = carol.call("sync.spawn", capsule)[1]["object"]
    start = time.time()
    carol.move(jumper, 0, (0, 0, 0), start)
    carol.listen(0.2)
    carol.move(jumper, 0, (20, 0, 0), start + 0.03)
    carol.listen(0.3)
    carol.move(jumper, 1, (-20, 0, 0), start + 0.06)
    carol.listen(0.5)
    check("room.kicked" in [name for name, _ in carol.events], f"two jumps pass the line and she is out, got {carol.events}")

    # The logs of a room are written a moment later
    def logged(text, who):
        ending = time.time() + 5

        while time.time() < ending:
            logs = json.loads(call("GET", f"/api/game/rooms?id={game_id}", cookie=owner)[2])["logs"]

            if any(text in line["message"] and who in line["message"] for line in logs):
                return True

            time.sleep(0.2)

        return False

    check(logged("kicked", carol_id), "the log says why")
