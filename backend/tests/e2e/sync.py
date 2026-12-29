"""Synced objects of a room with a world: moves that keep to the rules reach the others, moves through walls and jumps come back corrected and reported."""

import json
import math
import os
import shutil
import struct
import subprocess
import time

import worlds
from clients import Socket
from harness import *  # noqa: F401,F403
from wire import wire_read, wire_read_text, wire_read_varint, wire_text, wire_value, wire_varint


def rules(speed, prefab="Hero", center=(0, 0.9, 0), **shape):
    """What a template says about a prefab: the shape and the speed the server checks its objects with, a capsule on its feet when nothing else is said."""
    return {"prefab": prefab, "shape": {"kind": "capsule", "radius": 0.4, "height": 1, **shape}, "center": list(center), "maxSpeed": speed}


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
    check(panel("templates/save", {"templateId": template, "worldId": world["id"], "syncObjects": [rules(6)]})[0] == 200 and panel("templates/publish", {"templateId": template})[0] == 200, "a template with the course")
    status, body = panel("open", {"template": "course"})
    room = body["id"]

    def enter(who):
        status, _, text = call("POST", "/api/rooms/join", {"room": room}, extra=who)
        joined = Player(json.loads(text)["ticket"])
        check(joined.call("hello")[0] == 200, "a binary player says hello")
        return joined

    alice = enter(alice_key)
    bob = enter(bob_key)

    # The template says how fast and how big a hero is, what a client says about it counts for nothing
    capsule = {"prefab": "Hero", "data": {"name": "Alice"}, "shape": {"kind": "sphere", "radius": 0.01, "center": [0, 15, 0]}, "maxSpeed": 1000, "position": [0, 0, 0]}
    check(alice.call("sync.spawn", {**capsule, "authority": "server"}) == (400, {"error": "invalid_authority"}), "only a player authority comes in the first part")

    for wrong in ([{"prefab": "Hero", "shape": {"kind": "teapot"}}], [rules(0)], [rules(6), rules(8)], [{"shape": {}}], "Hero", [rules(6, prefab=f"p{index}") for index in range(65)]):
        check(panel("templates/save", {"templateId": template, "syncObjects": wrong})[1].get("error") == "invalid_sync_objects", f"rules the server can check, not {str(wrong)[:80]}")

    kept = json.loads(call("GET", f"/api/game/room-template?id={game_id}&templateId={template}", cookie=owner)[2])["template"]["syncObjects"]
    check(kept == [rules(6)], f"the template keeps the ones it had, got {kept}")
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
    ending = time.time() + 5  # The player hears it a moment before the code does
    while time.time() < ending and not read(f"cheat/{alice_id}"):
        time.sleep(0.1)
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
    bob.listen(0.4)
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

    # The panel lists the reports with the players they are about: alice went through the wall, carol was kicked
    cheats = json.loads(call("GET", f"/api/game/rooms/cheats?id={game_id}", cookie=owner)[2])
    walls = [item for item in cheats["reports"] if item["player"] == alice_id and item["kind"] == "wall"]
    kicked = [item for item in cheats["reports"] if item["player"] == carol_id and item["kicked"]]
    check(walls and walls[0]["template"] == "course" and len(walls[0]["room"]) == 36 and 0 < walls[0]["suspicion"] < 1 and walls[0]["by"] > 0 and walls[0]["at"],
          f"the wall of alice is a report, got {[item for item in cheats['reports'] if item['player'] == alice_id]}")
    check(kicked and kicked[0]["suspicion"] >= 0.5, f"carol is kicked in the reports, got {kicked}")
    check(cheats["players"].get(alice_id) == "sync.alice@example.com", f"a report names its player, got {cheats['players']}")
    check(call("GET", f"/api/game/rooms/cheats?id={game_id}", cookie=new_account("sync.stranger@example.com"))[0] == 404, "nobody else reads them")

    # A deploy key that reads gets the reports by the ids of the players, never their emails
    status, _, text = call("POST", "/api/deploy-keys/create", {"gameId": game_id, "name": "reports", "scopes": ["read"]}, cookie=owner)
    status, _, text = call("GET", f"/api/game/rooms/cheats?id={game_id}", extra={"Authorization": f"Bearer {json.loads(text)['secret']}"})
    keyed = json.loads(text)
    check(status == 200 and keyed["reports"] and keyed["players"] == {} and "sync.alice@example.com" not in text, f"a deploy key reads no emails, got {status} {text[:300]}")


def playground():
    """A floor whose top is at y 0, a ball of the server that starts 3 m up at x 0, and a door at x 6 that the code of the room opens."""
    return worlds.world_file_with_objects([
        {"name": "Floor", "position": [0, -0.5, 0], "shape": {"type": "box", "halfExtents": [30, 0.5, 30]}},
    ], [
        {"key": "ball", "name": "Ball", "position": [0, 3, 0], "motion": "dynamic", "mass": 1, "friction": 0.5, "restitution": 0,
         "shape": {"type": "sphere", "radius": 0.5}},
        {"key": "door", "name": "Door", "position": [6, 1, 0], "motion": "kinematic", "shape": {"type": "box", "halfExtents": [0.25, 1, 1]}},
    ])


def test_world_objects():
    """Objects of the server: a ball falls and rolls, the code kicks it and opens a door, a player that touches the ball holds it and is checked with
    its shape, the server takes it back after the last touch, and a closed door is a wall while an open one is a way."""
    owner = new_account("objects.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for objects of the server")
    game_id = json.loads(create_game(owner, "Objects Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for objects")
    session = json.loads(call("POST", "/api/players/register", {"email": "objects.alice@example.com", "password": "a good password"}, extra=key)[2])
    alice_key = {**key, "Authorization": f"Bearer {session['token']}"}
    alice_id = session["player"]["id"]
    session = json.loads(call("POST", "/api/players/register", {"email": "objects.bob@example.com", "password": "a good password"}, extra=key)[2])
    bob_key = {**key, "Authorization": f"Bearer {session['token']}"}

    def panel(path, body):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    def read(path):
        status, _, text = call("POST", "/api/realtime/get", {"path": path}, extra=key)
        return json.loads(text)["node"]["value"] if status == 200 else None

    # Objects need shapes that move, a mesh can't
    mesh = worlds.world_file_with_objects([], [{"key": "rock", "position": [0, 0, 0], "shape": {"type": "mesh", "vertices": {"offset": 0, "count": 3},
                                                                                             "indices": {"offset": 36, "count": 3}}}],
                                          worlds.floats(0, 0, 0, 1, 0, 0, 0, 0, 1) + worlds.uints(0, 1, 2))
    status, refused = worlds.upload_raw(owner, game_id, mesh, "Rocks")
    check(status == 400 and "can't move" in refused.get("message", ""), f"a mesh can't move, got {status} {refused}")
    twice = worlds.world_file_with_objects([], [{"key": "a", "position": [0, 0, 0], "shape": {"type": "sphere", "radius": 1}}] * 2)
    status, refused = worlds.upload_raw(owner, game_id, twice, "Twice")
    check(status == 400 and "key a is the key of another object" in refused.get("message", ""), f"a key is the key of one object, got {status} {refused}")

    world = worlds.upload_world(owner, game_id, playground(), "Playground")["world"]
    status, made = panel("templates/create", {"name": "playground", "tickRate": 32, "source": """
ansekai.on("message", function(ctx, player, message)
  local world = ansekai.room.world
  local ball = world:object("ball")

  if message.kind == "kick" then
    ball:addImpulse(vector.create(4, 0, 0))
  elseif message.kind == "open" then
    world:object("door"):moveTo(vector.create(6, 3, 0), 0.4)
  elseif message.kind == "close" then
    world:object("door"):moveTo(vector.create(6, 1, 0), 0.4)
  elseif message.kind == "reset" then
    ball:setPosition(vector.create(0, 0.5, 0))
    ball:setVelocity(vector.create(0, 0, 0))
  elseif message.kind == "aside" then
    ball:setPosition(vector.create(0, 0.5, -6))
    ball:setVelocity(vector.create(0, 0, 0))
  elseif message.kind == "who" then
    ansekai.realtime.set("holder", ball:owner() or "nobody")
  elseif message.kind == "look" then
    local ok = pcall(function() ball:moveTo(vector.create(0, 0, 0), 1) end)
    ansekai.realtime.set("look", { ball = ball:position().y, key = ball:key(), none = world:object("nothing") == nil, dynamicMoves = ok })
  end
end)

ansekai.on("cheat", function(ctx, player, report)
  ansekai.realtime.set("cheat/" .. report.kind, report.by)
end)
"""})
    template = made["id"]
    check(panel("templates/save", {"templateId": template, "worldId": world["id"], "syncObjects": [rules(8)]})[0] == 200 and panel("templates/publish", {"templateId": template})[0] == 200,
          "a template with the playground")
    room = panel("open", {"template": "playground"})[1]["id"]
    status, _, text = call("POST", "/api/rooms/join", {"room": room}, extra=alice_key)
    alice = Player(json.loads(text)["ticket"])
    check(alice.call("hello")[0] == 200, "alice says hello")
    status, _, text = call("POST", "/api/rooms/join", {"room": room}, extra=bob_key)
    bob = Player(json.loads(text)["ticket"])
    check(bob.call("hello")[0] == 200, "bob says hello")
    alice.listen(1.6)

    # Both objects of the world come with their keys, the ball falls onto the floor and stops there
    spawned = {item.get("key"): item for item in alice.events_named("sync.spawned")}
    check(set(spawned) == {"ball", "door"} and all(item["authority"] == "server" and item["owner"] == "" for item in spawned.values()),
          f"the objects of the world with their keys, got {spawned}")
    ball = spawned["ball"]["object"]
    door = spawned["door"]["object"]
    resting = alice.last_seen(ball)
    check(resting is not None and abs(resting[1] - 0.5) < 0.05 and abs(resting[0]) < 0.05, f"the ball lies on the floor, got {resting}")

    # The code of the room reads it, finds it by key and can't glide a dynamic one
    check(alice.call("message", {"kind": "look"})[0] == 202, "a look")
    alice.listen(0.4)
    look = read("look")
    check(look and abs(look["ball"] - 0.5) < 0.05 and look["key"] == "ball" and look["none"] is True and look["dynamicMoves"] is False,
          f"the code sees the ball, got {look}")

    # A kick from the code rolls it along x
    check(alice.call("message", {"kind": "kick"})[0] == 202, "a kick")
    alice.listen(0.6)
    rolled = alice.last_seen(ball)
    check(rolled is not None and rolled[0] > 0.8, f"the kick rolls the ball, got {rolled}")

    # The door glides up in 0.4 seconds
    check(alice.call("message", {"kind": "open"})[0] == 202, "open the door")
    alice.listen(0.8)
    opened = alice.last_seen(door)
    check(opened is not None and abs(opened[1] - 3) < 0.05 and abs(opened[0] - 6) < 0.01, f"the door is open, got {opened}")
    check(alice.call("message", {"kind": "close"})[0] == 202, "close the door")
    alice.listen(1.0)

    # The ball goes back to the middle, still, for the rest
    check(alice.call("message", {"kind": "reset"})[0] == 202, "the ball goes back")
    alice.listen(0.5)

    # Alice walks her hero into the ball: a touch gives her the ball, everyone hears who holds it
    status, reply = alice.call("sync.spawn", {"prefab": "Hero", "shape": {"kind": "capsule", "radius": 0.4, "height": 1, "center": [0, 0.9, 0]},
                                              "maxSpeed": 8, "position": [-3, 0, 0]})
    hero = reply.get("object")
    check(status == 200 and hero, f"alice makes her hero, got {status} {reply}")
    bob.listen(0.2)
    clock = time.time()
    frame = 0
    epoch = 0
    hero_at = -3.0

    def tick(seconds=1 / 30):
        nonlocal frame
        frame += 1
        alice.listen(seconds)
        bob.listen(0.001)

    def hero_to(x, speed=4.0):
        """Walk the hero to x a frame at a time, it stops where a correction puts it."""
        nonlocal hero_at, epoch

        while abs(x - hero_at) > 0.001:
            step = speed / 30
            hero_at = x if abs(x - hero_at) <= step else hero_at + math.copysign(step, x - hero_at)
            alice.move(hero, epoch, (hero_at, 0, 0), clock + frame / 30)
            tick()

            for correction in alice.events_named("sync.correction"):
                if correction["object"] == hero and correction["epoch"] > epoch:
                    epoch = correction["epoch"]
                    hero_at = correction["position"][0]
                    return

    for _ in range(90):
        if [item for item in alice.events_named("sync.authority") if item["object"] == ball]:
            break
        hero_to(hero_at + 0.2)

    given = [item for item in alice.events_named("sync.authority") if item["object"] == ball]
    check(given and given[0]["owner"] == alice_id and given[0]["epoch"] >= 1, f"a touch gives alice the ball, got {given}")
    check([item for item in bob.events_named("sync.authority") if item["object"] == ball and item["owner"] == alice_id], "bob hears that alice holds it")
    check(alice.call("message", {"kind": "who"})[0] == 202, "who holds it")
    alice.listen(0.3)
    check(read("holder") == alice_id, f"the code sees the holder, got {read('holder')}")

    # She carries it a meter, her moves of the ball reach bob
    ball_epoch = given[0]["epoch"]
    ball_at = given[0]["position"][0]
    start = ball_at

    for _ in range(15):
        ball_at += 1 / 15
        hero_at += 1 / 15
        alice.move(hero, epoch, (hero_at, 0, 0), clock + frame / 30)
        alice.move(ball, ball_epoch, (ball_at, 0.5, 0), clock + frame / 30)
        tick()

    alice.move(ball, ball_epoch, (ball_at, 0.5, 0), clock + frame / 30)
    tick(0.3)
    carried = bob.last_seen(ball)
    check(carried is not None and abs(carried[0] - ball_at) < 0.05 and ball_at > start + 0.9, f"bob sees the ball where alice carried it, got {carried} for {ball_at}")

    # A throw through the closed door: the ball is checked with its own shape, the door stood still all along so it is a wall
    while ball_at < 7.5:
        ball_at += 0.6
        alice.move(ball, ball_epoch, (ball_at, 0.5, 0), clock + frame / 30)
        tick()

    tick(0.3)
    thrown = [item for item in alice.events_named("sync.correction") if item["object"] == ball]
    check(thrown and thrown[-1]["position"][0] < 5.75, f"the ball comes back from the door, got {thrown}")

    # Alice walks away, a second after her last touch the server has the ball again
    hero_to(-2, speed=6)
    tick(1.4)
    back = [item for item in alice.events_named("sync.authority") if item["object"] == ball]
    check(back and back[-1]["owner"] is None, f"the server takes the ball back, got {back}")

    # Her hero walks into the closed door, a wall; the ball goes out of the way first
    check(alice.call("message", {"kind": "aside"})[0] == 202, "the ball goes aside")
    tick(0.4)
    hero_to(8, speed=5)
    stopped = [item for item in alice.events_named("sync.correction") if item["object"] == hero]
    check(stopped and stopped[-1]["position"][0] < 5.75, f"the closed door stops the hero, got {stopped}")

    # The door opens and settles up high, the hero walks under it
    check(alice.call("message", {"kind": "open"})[0] == 202, "open the door again")
    tick(1.2)
    corrections = len(alice.events_named("sync.correction"))
    hero_to(8, speed=5)
    tick(0.3)
    check(len(alice.events_named("sync.correction")) == corrections and hero_at > 7.9, f"the hero walks under the open door, at {hero_at}")

    def gives():
        return [item for item in alice.events_named("sync.authority") if item["object"] == ball and item["owner"] == alice_id]

    def take_ball():
        """The ball goes to the middle and the hero walks to it from x -3 until a touch gives alice the ball; its epoch and when. A ball
        that still spins rolls on a little, the hero follows it."""
        before = len(gives())
        hero_to(-3, speed=5)
        check(alice.call("message", {"kind": "reset"})[0] == 202, "the ball goes to the middle")
        tick(0.4)

        for _ in range(60):
            if len(gives()) > before:
                break
            hero_to(min(hero_at + 0.2, (alice.last_seen(ball) or (0,))[0] - 0.85), speed=8)
            tick()

        check(len(gives()) > before, "a touch gives alice the ball again")
        return gives()[-1]["epoch"], time.time()

    # The code moves a ball alice holds: she lets go at once, the code wins over her moves
    ball_epoch, given_at = take_ball()
    check(alice.call("message", {"kind": "aside"})[0] == 202, "the code puts the held ball aside")
    tick(0.3)
    let_go = [item for item in alice.events_named("sync.authority") if item["object"] == ball and item["epoch"] > ball_epoch]
    check(let_go and let_go[0]["owner"] is None and time.time() - given_at < 1.0, f"alice lets go of the ball the code moved, got {let_go}")
    alice.move(ball, ball_epoch, (2, 0.5, 0), clock + frame / 30)
    tick(0.3)
    aside = bob.last_seen(ball)
    check(aside is not None and abs(aside[2] + 6) < 0.1, f"the ball stays where the code put it, got {aside}")

    # A ball alice holds that she lifts with nothing under it and no touch floats: it comes back and the report says so
    ball_epoch, given_at = take_ball()
    height = 0.5

    for _ in range(30):
        hero_at = max(hero_at - 0.15, -3)
        height = min(height + 0.2, 4)
        alice.move(hero, epoch, (hero_at, 0, 0), clock + frame / 30)
        alice.move(ball, ball_epoch, (0, height, 0), clock + frame / 30)
        tick()

    tick(0.3)
    floated = [item for item in alice.events_named("sync.correction") if item["object"] == ball and item["epoch"] > ball_epoch]
    check(floated and floated[-1]["position"][1] < 2, f"a ball held up by nothing comes back, got {floated}")

    # A ball glued to the side of the hero up in the air is hers two seconds at most, then she can't take it for a second though she still touches it
    tick(1.2)
    ball_epoch, given_at = take_ball()
    taken_at = None
    retaken_at = None
    height = 0.5

    while time.time() - given_at < 5:
        hero_at += 1 / 30
        height = min(height + 0.1, 1.2)
        alice.move(hero, epoch, (hero_at, 0, 0), clock + frame / 30)
        alice.move(ball, ball_epoch, (hero_at + 0.88, height, 0), clock + frame / 30)
        tick()

        for item in alice.events_named("sync.authority")[-3:]:
            if item["object"] == ball and item["owner"] is None and item["epoch"] > ball_epoch and taken_at is None:
                taken_at = time.time()
            if item["object"] == ball and item["owner"] == alice_id and taken_at is not None and item["epoch"] > ball_epoch + 1 and retaken_at is None:
                retaken_at = time.time()

    check(taken_at is not None and 1.9 < taken_at - given_at < 3.2, f"the server takes the glued ball after two seconds, after {None if taken_at is None else taken_at - given_at}")
    check(retaken_at is None or retaken_at - taken_at > 0.9, f"and she can't take it again for a second, after {None if retaken_at is None else retaken_at - taken_at}")

    # She pushes it along the floor as long as she likes, a body pushes
    tick(1.2)
    ball_epoch, given_at = take_ball()
    ball_at = 0.0

    for _ in range(45):
        hero_at += 2 / 30
        ball_at = max(ball_at, hero_at + 0.88)
        alice.move(hero, epoch, (hero_at, 0, 0), clock + frame / 30)
        alice.move(ball, ball_epoch, (ball_at, 0.5, 0), clock + frame / 30)
        tick()

    kept = [item for item in alice.events_named("sync.authority") if item["object"] == ball and item["epoch"] > ball_epoch]
    check(kept == [], f"a ball pushed along the floor stays hers, got {kept}")

    # Glued to her feet it comes along when she walks back, a body doesn't pull: the server has it again and she rests
    taken_at = None
    walked = 0

    while walked < 30 and taken_at is None:
        walked += 1
        hero_at -= 6 / 30
        alice.move(hero, epoch, (hero_at, 0, 0), clock + frame / 30)
        alice.move(ball, ball_epoch, (hero_at + 0.88, 0.5, 0), clock + frame / 30)
        tick()

        if [item for item in alice.events_named("sync.authority") if item["object"] == ball and item["owner"] is None and item["epoch"] > ball_epoch]:
            taken_at = time.time()

    check(taken_at is not None, f"the server takes a ball glued to her feet, after {walked} frames")

    # The room writes it down after its step, a busy database takes a moment
    ending = time.time() + 5

    while read("cheat/float") is None and time.time() < ending:
        time.sleep(0.1)

    check(read("cheat/float") is not None, "the code of the room hears that the ball floated")


def test_sync_cheats():
    """What a changed client can't do: go faster with many small moves, travel by making its hero again, fill the room with events or hold a ball after
    it was kicked."""
    owner = new_account("hacks.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for hacks")
    game_id = json.loads(create_game(owner, "Hacks Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for hacks")

    def player(name):
        session = json.loads(call("POST", "/api/players/register", {"email": f"hacks.{name}@example.com", "password": "a good password"}, extra=key)[2])
        return {**key, "Authorization": f"Bearer {session['token']}"}, session["player"]["id"]

    def panel(path, body):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    world = worlds.upload_world(owner, game_id, playground(), "Field")["world"]
    template = panel("templates/create", {"name": "hacks", "tickRate": 8, "maxPlayers": 3, "source": """
ansekai.on("message", function(ctx, player, message)
  if message.kind == "kick" then ansekai.room.kick(message.player) end
  if message.kind == "say" then ansekai.room.send(player, { said = message.text }) end
end)
ansekai.on("join", function(ctx, player) ansekai.room.broadcast({ joined = player }) end)
ansekai.on("leave", function(ctx, player) ansekai.room.broadcast({ left = player }) end)
"""})[1]["id"]
    check(panel("templates/save", {"templateId": template, "worldId": world["id"], "syncObjects": [rules(6)]})[0] == 200 and panel("templates/publish", {"templateId": template})[0] == 200,
          "a template for hacks")
    room = panel("open", {"template": "hacks"})[1]["id"]

    def ticket(who):
        status, _, text = call("POST", "/api/rooms/join", {"room": room}, extra=who)
        return json.loads(text).get("ticket"), json.loads(text).get("error")

    def enter(who):
        joined = Player(ticket(who)[0])
        check(joined.call("hello")[0] == 200, "a player says hello")
        return joined

    alice_key, alice_id = player("alice")
    bob_key, bob_id = player("bob")
    carol_key, carol_id = player("carol")
    dave_key, dave_id = player("dave")
    alice = enter(alice_key)
    bob = enter(bob_key)

    # Far from the ball. Eight moves in every step that each claim half a second: together they go no further than the time that really went by
    hero = alice.call("sync.spawn", {"prefab": "Hero", "position": [20, 0, 15], "maxSpeed": 1000})[1]["object"]
    clock = started = time.time()
    epoch = 0
    z = 15.0
    alice.move(hero, 0, (20, 0, z), clock)

    while time.time() - started < 3:
        for _ in range(4):
            clock += 0.5
            z -= 0.7
            alice.move(hero, epoch, (20, 0, z), clock)

        alice.listen(1 / 16)

        for correction in alice.events_named("sync.correction"):
            if correction["epoch"] > epoch:
                epoch = correction["epoch"]
                z = correction["position"][2]

    bob.listen(0.3)
    went = 15 - bob.last_seen(hero)[2]
    check(went < 6 * 1.1 * (time.time() - started + 0.5) + 1, f"many moves at once go no further than one player can, {went:.1f} m in {time.time() - started:.1f} s at 6 m/s")
    check(epoch > 0, "and the ones past it were taken back")

    # Taking the hero away and making it again is no way to travel: a few times anywhere, then it takes a while
    far = 0
    place = [20, 0, 20]
    last = hero

    for _ in range(12):
        check(alice.call("sync.despawn", {"object": last})[0] == 200, "the hero goes")
        status, reply = alice.call("sync.spawn", {"prefab": "Hero", "position": place})

        if status != 200:
            break

        last = reply["object"]
        far += 1
        place = [-value for value in place]

    check(reply == {"error": "too_soon"} and 1 <= far <= 8, f"a hero comes back somewhere else after a death, but not all the time, got {far} times and {status} {reply}")
    place = [-value for value in place]
    status, reply = alice.call("sync.spawn", {"prefab": "Hero", "position": [place[0], 0, place[2] + 0.5]})
    check(status == 200, f"near the last place it does, got {status} {reply}")
    near = reply["object"]
    time.sleep(2)  # The flood below starts with every spawn it may have

    # A flood of objects that come and go ends, and nobody hears of the ones that were gone before the room stepped
    refused = 0

    for _ in range(40):
        status, reply = alice.call("sync.spawn", {"prefab": "Hero", "position": place})
        refused += reply == {"error": "too_many_spawns"}

        if status == 200:
            alice.call("sync.despawn", {"object": reply["object"]})

    check(refused >= 20, f"a flood of objects is refused, got {refused} of 40")
    bob.listen(0.4)
    gone = [item["object"] for item in bob.events_named("sync.despawned")]
    known = {item["object"] for item in bob.events_named("sync.spawned")}
    check(set(gone) <= known, f"bob only hears that objects are gone he heard of, got {set(gone) - known}")

    # Hello and leave as fast as the socket takes them: the code hears of a few, and bob's messages still get through
    flood = b"".join(alice.sock.frame(2, bytes([0x81]) + wire_varint(100000 + index) + wire_text("hello" if index % 2 else "leave") + wire_value(None)) for index in range(2000))
    flood += b"".join(alice.sock.frame(2, bytes([0x83]) + wire_value({"kind": "noise", "n": index})) for index in range(3000))
    alice.sock.socket.sendall(flood)
    bob.events.clear()
    check(bob.call("message", {"kind": "say", "text": "hi"})[0] == 202, "bob's message is taken next to the flood")
    heard = False
    ending = time.time() + 6

    while time.time() < ending and not heard:
        bob.listen(0.1)
        heard = any(item.get("said") == "hi" for item in bob.events_named("room.message"))

    check(heard, "and the code answers it")
    joins = [item for item in bob.events_named("room.message") if "joined" in item or "left" in item]
    check(len(joins) < 200, f"the code hears of a few of the thousand joins, got {len(joins)}")

    # Two tickets for the last place: only one gets it
    carol_ticket = ticket(carol_key)[0]
    dave_ticket = ticket(dave_key)[0]
    check(carol_ticket and dave_ticket, "both get a ticket while there is a place")
    old_ticket = ticket(dave_key)[0]
    dave_ticket, old_ticket = old_ticket, dave_ticket
    check(Socket(None, ticket=old_ticket).status == 401, "a new ticket takes the place of the one before")

    if alice.call("hello")[0] != 200:
        alice = enter(alice_key)

    carol = Player(carol_ticket)
    dave = Player(dave_ticket)
    check(carol.call("hello")[0] == 200, "carol takes the last place")
    check(dave.call("hello") == (409, {"error": "room_full"}), "dave finds the room full")

    # A ball a player holds is free again once that player is kicked, its hero is gone, and a moment later it may come back
    runner = carol.call("sync.spawn", {"prefab": "Hero", "position": [-3, 0, 0]})[1]["object"]
    carol.listen(0.5)
    ball = next(item["object"] for item in carol.events_named("sync.spawned") if item.get("key") == "ball")
    clock = time.time()
    x = -3.0

    for frame in range(1, 90):
        x = min(x + 4 / 30, -0.2)
        carol.move(runner, 0, (x, 0, 0), clock + frame / 30)
        carol.listen(1 / 30)

        if any(item["object"] == ball and item["owner"] == carol_id for item in carol.events_named("sync.authority")):
            break

    check(any(item["object"] == ball and item["owner"] == carol_id for item in carol.events_named("sync.authority")), f"carol holds the ball, got {carol.events_named('sync.authority')}")
    bob.call("message", {"kind": "kick", "player": carol_id})
    bob.listen(1)
    check(runner in [item["object"] for item in bob.events_named("sync.despawned")], "a kicked player takes its hero along")
    check(bob.events_named("sync.authority") and bob.events_named("sync.authority")[-1]["owner"] is None, f"and the server has the ball again, got {bob.events_named('sync.authority')}")
    check(ticket(carol_key) == (None, "kicked"), "she waits a moment")
    time.sleep(3)
    carol = enter(carol_key)
    check(carol.call("sync.list")[0] == 200, "then she is back")

    # A template that names its prefabs names them all, the developer hears once of one it forgot
    for _ in range(3):
        status, reply = bob.call("sync.spawn", {"prefab": "Ghost", "position": [0, 0, 10]})
        check(reply == {"error": "unknown_prefab"}, f"a name the template doesn't have is no way around its rules, got {status} {reply}")

    status, reply = bob.call("sync.spawn", {"prefab": "Hero", "position": [0, 0, 10]})
    check(status == 200, f"a hero of bob, got {status} {reply}")
    ghost = reply["object"]

    # The clock of a client is anywhere until the first ping of the room tells it the time: twenty seconds ahead first, then the right one
    clock = time.time() + 20

    for frame in range(1, 16):
        bob.move(ghost, 0, (0.1 * frame, 0, 10), clock + frame / 30)
        bob.listen(1 / 30)

    clock = time.time()

    for frame in range(1, 46):
        bob.move(ghost, 0, (1.5 + 0.1 * frame, 0, 10), clock + frame / 30)
        bob.listen(1 / 30)

    bob.listen(0.3)
    check(bob.events_named("sync.correction") == [], f"a fair walk with a clock that was ahead isn't taken back, got {bob.events_named('sync.correction')}")

    # A hero beside a hero, then the first one goes, again and again: that is a way like any other and takes its time
    bob.call("sync.despawn", {"object": ghost})
    status, reply = bob.call("sync.spawn", {"prefab": "Hero", "position": [6, 0, 10]})
    check(status == 200, f"a hero where the ghost was, got {status} {reply}")
    last = reply["object"]
    at = begin = 6.0
    started = time.time()
    refused = 0

    while time.time() - started < 5:
        status, reply = bob.call("sync.spawn", {"prefab": "Hero", "position": [at - 4.5, 0, 10]})

        if status == 200:
            bob.call("sync.despawn", {"object": last})
            last = reply["object"]
            at -= 4.5
        else:
            refused += 1
            bob.listen(0.1)

    took = time.time() - started
    # Eight times anywhere are free for each player and one in five seconds after that, the rest is as fast as a hero walks
    check(refused > 0 and begin - at <= 9 * 4.5 + 6 * 1.1 * (took + 1) + 1, f"a new hero beside the last one is no faster than walking, {begin - at:.1f} m in {took:.1f} s, {refused} refused")
    ending = time.time() + 6
    lines = []

    while time.time() < ending and not lines:
        time.sleep(0.3)
        lines = [line for line in json.loads(call("GET", f"/api/game/rooms?id={game_id}", cookie=owner)[2])["logs"] if "Ghost" in line["message"]]

    check(len(lines) == 1, f"the log names the prefab without rules, got {lines}")
    check(near is not None, "every part ran")


def test_sync_places():
    """Where a player may make an object: a hop is a way like any other and stops at a wall, a runner throws as it likes, and what a template without
    prefabs checks."""
    owner = new_account("places.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for places")
    game_id = json.loads(create_game(owner, "Places Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for places")

    def player(name):
        session = json.loads(call("POST", "/api/players/register", {"email": f"places.{name}@example.com", "password": "a good password"}, extra=key)[2])
        return {**key, "Authorization": f"Bearer {session['token']}"}

    def panel(path, body):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    world = worlds.upload_world(owner, game_id, course(), "Places")["world"]

    def open_room(name, prefabs):
        # Eight steps a second, a few calls right after each other land between two of them
        template = panel("templates/create", {"name": name, "tickRate": 8, "source": "ansekai.on('join', function() end)"})[1]["id"]
        check(panel("templates/save", {"templateId": template, "worldId": world["id"], "syncObjects": prefabs})[0] == 200 and panel("templates/publish", {"templateId": template})[0] == 200,
              f"the template {name}")
        return panel("open", {"template": name})[1]["id"]

    def enter(room, who):
        joined = Player(json.loads(call("POST", "/api/rooms/join", {"room": room}, extra=who)[2])["ticket"])
        check(joined.call("hello")[0] == 200, "a player says hello")
        return joined

    alice_key, bob_key = player("alice"), player("bob")
    named = open_room("named", [rules(6), rules(10, prefab="Crate", center=(0, 0.6, 0))])
    alice = enter(named, alice_key)
    bob = enter(named, bob_key)

    # The free places go first, the last hero stands before the wall
    places = [[-20, 0, 20], [3, 0, 0]]
    hero = None

    for index in range(8):
        if hero is not None:
            alice.call("sync.despawn", {"object": hero})

        status, reply = alice.call("sync.spawn", {"prefab": "Hero", "position": places[index % 2]})
        check(status == 200, f"a free place, got {status} {reply}")
        hero = reply["object"]

    # A second hero behind the wall and a third one beside that, before the room looks at any of them: neither the third one nor one made after the others
    # went starts from a place nobody checked
    for late in (False, True):
        time.sleep(1)
        second = alice.call("sync.spawn", {"prefab": "Hero", "position": [7, 0, 0]})[1].get("object")
        check(second is not None, "a hero behind the wall is only checked with the next step")
        third = None

        if not late:
            third = alice.call("sync.spawn", {"prefab": "Hero", "position": [7.2, 0, 0]})[1].get("object")

        alice.call("sync.despawn", {"object": hero})
        alice.call("sync.despawn", {"object": second})

        if late:
            third = alice.call("sync.spawn", {"prefab": "Hero", "position": [7.2, 0, 0]})[1].get("object")

        check(third is not None, "and the third one")
        bob.listen(0.5)
        stands = bob.last_seen(third) or next((item["position"] for item in bob.call("sync.list")[1]["objects"] if item["object"] == third), None)
        check(stands is not None and stands[0] < 4.5, f"two hops at once don't go through a wall, the hero stands at {stands}")
        hero = third

    # A hero at full speed throws a crate ahead of it every 0.6 seconds, none of them is too soon and the hero is never taken back
    runner = bob.call("sync.spawn", {"prefab": "Hero", "position": [-2, 0, -20]})[1]["object"]
    clock = time.time()
    crates = []
    answers = []

    for frame in range(1, 181):
        bob.move(runner, 0, (-2, 0, -20 + 0.2 * frame), clock + frame / 30, velocity=(0, 0, 6))

        if frame % 18 == 0:
            answers.append(bob.call("sync.spawn", {"prefab": "Crate", "position": [-2, 0, -20 + 0.2 * frame + 1.5]}))

            if answers[-1][0] == 200:
                crates.append(answers[-1][1]["object"])

            if len(crates) > 4:
                bob.call("sync.despawn", {"object": crates.pop(0)})

        bob.listen(max(clock + frame / 30 - time.time(), 0))

    check(all(status == 200 for status, _ in answers), f"a runner throws what it likes, got {answers}")
    check(bob.events_named("sync.correction") == [], f"and is never taken back, got {bob.events_named('sync.correction')[:2]}")

    # A template that names nothing: the room knows neither the shape nor where the feet are, so only the speed counts and the floor is no wall
    bare = enter(open_room("bare", []), alice_key)
    status, reply = bare.call("sync.spawn", {"prefab": "Anything", "position": [0, 0, 10]})
    check(status == 200, f"an object without rules, got {status} {reply}")
    clock = time.time()

    for frame in range(1, 31):
        bare.move(reply["object"], 0, (0.1 * frame, 0, 10), clock + frame / 30)
        bare.listen(1 / 30)

    check(bare.events_named("sync.correction") == [], "it walks")
    bare.move(reply["object"], 0, (28, 0, 10), time.time())
    bare.listen(0.4)
    check(len(bare.events_named("sync.correction")) > 0, "and jumps nowhere")


def test_interest():
    """A template with an interest radius: each player hears only of the objects near its own, one that comes near is made on its screen and one
    that goes away is taken away."""
    owner = new_account("interest.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for interest")
    game_id = json.loads(create_game(owner, "Interest Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for interest")

    def player(email):
        session = json.loads(call("POST", "/api/players/register", {"email": email, "password": "a good password"}, extra=key)[2])
        return {**key, "Authorization": f"Bearer {session['token']}"}

    def panel(path, body):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    world = worlds.upload_world(owner, game_id, course(), "Course")["world"]
    template = panel("templates/create", {"name": "far", "tickRate": 32, "source": """
ansekai.on("message", function(ctx, player, message)
  if message.kind == "watch" then ansekai.room.spectate(player, true) end
end)
"""})[1]["id"]
    check(panel("templates/save", {"templateId": template, "interestRadius": 0.5})[1].get("error") == "invalid_interest_radius", "half a meter is no radius")
    check(panel("templates/save", {"templateId": template, "worldId": world["id"], "interestRadius": 20, "syncObjects": [rules(8)]})[0] == 200 and panel("templates/publish", {"templateId": template})[0] == 200,
          "a template that sends what is within 20 m")
    check(json.loads(call("GET", f"/api/game/room-template?id={game_id}&templateId={template}", cookie=owner)[2])["template"]["interestRadius"] == 20, "the template keeps it")
    room = panel("open", {"template": "far"})[1]["id"]

    def enter(who):
        status, _, text = call("POST", "/api/rooms/join", {"room": room}, extra=who)
        joined = Player(json.loads(text)["ticket"])
        check(joined.call("hello")[0] == 200, "a player says hello")
        return joined

    alice = enter(player("interest.alice@example.com"))
    bob = enter(player("interest.bob@example.com"))
    watcher = enter(player("interest.watcher@example.com"))
    shape = {"kind": "capsule", "radius": 0.4, "height": 1, "center": [0, 0.9, 0]}
    hers = alice.call("sync.spawn", {"prefab": "Hero", "shape": shape, "maxSpeed": 8, "position": [0, 0, 15]})[1]["object"]
    his = bob.call("sync.spawn", {"prefab": "Hero", "shape": shape, "maxSpeed": 8, "position": [0, 0, -10]})[1]["object"]
    clock = time.time()
    frame = 0
    at = -10.0

    def tick():
        nonlocal frame
        frame += 1
        alice.move(hers, 0, (0, 0, 15), clock + frame / 30)
        bob.move(his, 0, (0, 0, at), clock + frame / 30)
        alice.listen(1 / 60)
        bob.listen(1 / 60)

    for _ in range(45):
        tick()

    # Someone who only watches from the door sees nothing, until the code of the room lets it
    watcher.listen(0.3)
    check(not watcher.events_named("sync.spawned") and watcher.call("sync.list")[1]["objects"] == [], f"a player without an object sees none, got {watcher.events}")
    check(watcher.call("message", {"kind": "watch"})[0] == 202, "it asks to watch")
    watcher.listen(0.5)
    check({item["object"] for item in watcher.events_named("sync.spawned")} == {hers, his}, f"the code lets it see every object, got {watcher.events}")

    # 25 m apart: neither hears of the other, nor gets it in a snapshot or a list
    check(not [item for item in bob.events_named("sync.spawned") if item["object"] == hers], "bob doesn't hear of alice far away")
    check(not [item for item in alice.events_named("sync.spawned") if item["object"] == his], "alice doesn't hear of bob far away")
    check(bob.last_seen(hers) is None, "no snapshot of her reaches him")
    check(all(item["object"] != hers for item in bob.call("sync.list")[1]["objects"]), "a list of bob hasn't her")

    # Bob walks to 10 m of her, both hear of the other
    while at < 5:
        at = min(at + 5 / 30, 5)
        tick()

    for _ in range(15):
        tick()

    check([item for item in bob.events_named("sync.spawned") if item["object"] == hers], "near her, bob hears of her")
    check([item for item in alice.events_named("sync.spawned") if item["object"] == his], "and she of him")
    near = bob.last_seen(hers)
    check(near is not None and abs(near[2] - 15) < 0.01, f"her place reaches him, got {near}")

    # He walks back to 25 m, she goes from his screen
    while at > -10:
        at = max(at - 5 / 30, -10)
        tick()

    for _ in range(15):
        tick()

    check([item for item in bob.events_named("sync.despawned") if item["object"] == hers], "far again, she goes from his screen")
    check(all(item["object"] != hers for item in bob.call("sync.list")[1]["objects"]), "and from his list")

    # Who holds a ball goes only to those near it: bob far away doesn't hear that alice took it
    field = worlds.upload_world(owner, game_id, playground(), "Field")["world"]
    template = panel("templates/create", {"name": "far_ball", "tickRate": 32})[1]["id"]
    check(panel("templates/save", {"templateId": template, "worldId": field["id"], "interestRadius": 8, "syncObjects": [rules(8)]})[0] == 200 and panel("templates/publish", {"templateId": template})[0] == 200,
          "a template with a ball and an interest")
    room = panel("open", {"template": "far_ball"})[1]["id"]
    alice = enter(player("interest.carol@example.com"))
    bob = enter(player("interest.dave@example.com"))
    hers = alice.call("sync.spawn", {"prefab": "Hero", "shape": shape, "maxSpeed": 8, "position": [-3, 0, 0]})[1]["object"]
    his = bob.call("sync.spawn", {"prefab": "Hero", "shape": shape, "maxSpeed": 8, "position": [0, 0, 25]})[1]["object"]
    clock = time.time()
    frame = 0
    x = -3.0

    for _ in range(150):
        frame += 1
        x = min(x + 0.1, -0.85)
        alice.move(hers, 0, (x, 0, 0), clock + frame / 30)
        bob.move(his, 0, (0, 0, 25), clock + frame / 30)
        alice.listen(1 / 60)
        bob.listen(1 / 60)

        if alice.events_named("sync.authority"):
            break

    for _ in range(10):
        bob.listen(0.03)

    check(alice.events_named("sync.authority"), "carol takes the ball")
    check(not bob.events_named("sync.authority"), f"dave far away doesn't hear of it, got {bob.events_named('sync.authority')}")


def test_sync_beside():
    """A player that comes in right beside a ball: it holds the ball at once, and still hears first that the ball is there, by its key."""
    owner = new_account("beside.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for beside")
    game_id = json.loads(create_game(owner, "Beside Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "guest", "enabled": True}, cookie=owner)[0] == 200, "guests for beside")

    def panel(path, body):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    world = worlds.upload_world(owner, game_id, worlds.world_file_with_objects(
        [{"name": "Floor", "position": [0, -0.5, 0], "shape": {"type": "box", "halfExtents": [30, 0.5, 30]}}],
        [{"key": "ball", "position": [0, 0.5, 0], "motion": "dynamic", "shape": {"type": "sphere", "radius": 0.5}}]), "Beside")["world"]

    # Eight steps a second: the hello and the hero right after it land between two of them. With an interest the ball comes near with the hero
    for name, interest in (("beside", None), ("beside_near", 10)):
        template = panel("templates/create", {"name": name, "tickRate": 8, "source": "ansekai.on('join', function() end)"})[1]["id"]
        check(panel("templates/save", {"templateId": template, "worldId": world["id"], "syncObjects": [rules(8)], "interestRadius": interest})[0] == 200 and
              panel("templates/publish", {"templateId": template})[0] == 200, f"the template {name}")
        room = panel("open", {"template": name})[1]["id"]
        time.sleep(1)

        for _ in range(3):
            guest = json.loads(call("POST", "/api/players/guest", {}, extra=key)[2])
            who = {**key, "Authorization": f"Bearer {guest['token']}"}
            joined = Player(json.loads(call("POST", "/api/rooms/join", {"room": room}, extra=who)[2])["ticket"])
            check(joined.call("hello")[0] == 200, "a player says hello")
            status, reply = joined.call("sync.spawn", {"prefab": "Hero", "position": [-0.88, 0, 0]})
            check(status == 200, f"a hero beside the ball, got {status} {reply}")
            joined.listen(0.8)

            order = [(kind, data.get("owner")) for kind, data in joined.events if kind in ("sync.spawned", "sync.authority") and data.get("object") == 1]
            check(order[:2] == [("sync.spawned", ""), ("sync.authority", guest["player"]["id"])], f"the ball is there first, then the player holds it, got {order}")
            check(order.count(("sync.spawned", "")) == 1, f"it hears of the ball once, got {order}")
            check([item["key"] for item in joined.events_named("sync.spawned") if item["object"] == 1] == ["ball"], "the ball comes with its key")

            # The next one finds the ball free where it was
            check(joined.call("sync.despawn", {"object": reply["object"]})[0] == 200, "the hero goes")
            joined.listen(1.5)
            check(("sync.authority", None) in [(kind, data.get("owner")) for kind, data in joined.events], "the ball goes back to the server")
            joined.sock.socket.close()


def test_sync_calls():
    """The code of a room reads the synced objects: where the first one of a player is, the objects of a player and of everyone."""
    owner = new_account("synccalls.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for the sync calls")
    game_id = json.loads(create_game(owner, "Sync Calls")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for the sync calls")
    session = json.loads(call("POST", "/api/players/register", {"email": "synccalls.alice@example.com", "password": "a good password"}, extra=key)[2])
    alice_id = session["player"]["id"]

    def panel(path, body):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    template = panel("templates/create", {"name": "where", "tickRate": 32, "source": """
ansekai.on("message", function(ctx, player, message)
  local mine = ansekai.room.sync.objects(player)
  local first = mine[1]
  local at = ansekai.room.sync.position(player)
  ansekai.room.send(player, {
    at = at and { x = at.x, y = at.y, z = at.z },
    mine = #mine,
    all = #ansekai.room.sync.objects(),
    prefab = first and first.prefab,
    owner = first and first.owner,
    turn = first and first.rotation.y,
    nobody = ansekai.room.sync.position("nobody") == nil,
  })
end)
"""})[1]["id"]
    check(panel("templates/publish", {"templateId": template})[0] == 200, "the template that reads synced objects")
    room = panel("open", {"template": "where"})[1]["id"]
    status, _, text = call("POST", "/api/rooms/join", {"room": room}, extra={**key, "Authorization": f"Bearer {session['token']}"})
    alice = Player(json.loads(text)["ticket"])
    check(alice.call("hello")[0] == 200, "alice says hello")

    def ask():
        before = len(alice.events_named("room.message"))
        alice.call("message", {"data": "where"})

        for _ in range(40):
            if len(alice.events_named("room.message")) > before:
                return alice.events_named("room.message")[-1]

            alice.listen(0.05)

        return None

    empty = ask()
    check(empty is not None and empty.get("at") is None and empty["mine"] == 0 and empty["nobody"] is True, f"nothing synced yet, got {empty}")

    # A quarter turn around y, the code reads it in radians
    turn = (0, math.sin(math.pi / 4), 0, math.cos(math.pi / 4))
    hero = alice.call("sync.spawn", {"prefab": "Hero", "shape": {"kind": "sphere", "radius": 0.4}, "position": [0, 0, 0], "rotation": list(turn)})[1]["object"]
    clock = time.time()

    for frame in range(1, 16):
        alice.move(hero, 0, (frame * 0.1, 0, 0), clock + frame / 30, rotation=turn)
        alice.listen(1 / 30)

    alice.listen(0.2)
    seen = ask()
    check(seen is not None and seen["mine"] == 1 and seen["all"] == 1 and seen["prefab"] == "Hero" and seen["owner"] == alice_id, f"her object, got {seen}")
    check(abs(seen["at"]["x"] - 1.5) < 0.01 and abs(seen["turn"] - math.pi / 2) < 0.01, f"where the room accepted it and its turn, got {seen}")


def test_web_sync():
    """The Web SDK in Node: a hero walks to a wall and through it, the other player draws it, and a touch gives the ball of a world and takes it back."""
    script = os.path.join(os.path.dirname(os.path.abspath(__file__)), "sdk_sync.mjs")
    built = os.path.join(os.path.dirname(script), "..", "..", "..", "SDKs", "web", "dist", "index.js")

    if not shutil.which("node") or not os.path.exists(built):
        print("skipped the Web SDK: no node or no build")
        return

    owner = new_account("websync.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for the Web SDK")
    game_id = json.loads(create_game(owner, "Web Sync")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for the Web SDK")

    for email in ("websync.alice@example.com", "websync.bob@example.com"):
        check(call("POST", "/api/players/register", {"email": email, "password": "a good password"}, extra=key)[0] == 201, f"{email} registers")

    def panel(path, body):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    wall = worlds.upload_world(owner, game_id, worlds.arena(5), "Wall")["world"]
    ball = worlds.upload_world(owner, game_id, worlds.world_file_with_objects(
        [{"name": "Floor", "position": [0, -0.5, 0], "shape": {"type": "box", "halfExtents": [30, 0.5, 30]}}],
        [{"key": "ball", "position": [0, 0.5, 0], "motion": "dynamic", "shape": {"type": "sphere", "radius": 0.5}}]), "Ball")["world"]
    rooms = []

    for name, world in (("web_wall", wall), ("web_ball", ball)):
        template = panel("templates/create", {"name": name, "tickRate": 32})[1]["id"]
        check(panel("templates/save", {"templateId": template, "worldId": world["id"], "syncObjects": [rules(8)]})[0] == 200 and panel("templates/publish", {"templateId": template})[0] == 200,
              f"{name} with its world")
        rooms.append(panel("open", {"template": name})[1]["id"])

    run = subprocess.run(["node", script, BASE, key["X-Ansekai-Key"], "websync.alice@example.com", "websync.bob@example.com", *rooms], capture_output=True, text=True, timeout=90)
    check(run.returncode == 0 and run.stdout.strip().endswith("ok"), f"the Web SDK syncs, got {(run.stdout + run.stderr)[-1500:]}")
