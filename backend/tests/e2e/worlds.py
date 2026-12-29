"""Worlds: the file of a world checked to its last number, a ticket that opens only its upload, versions, and the bytes they leave behind."""

import base64
import json
import math
import os
import socket
import struct
import time
import urllib.error
import urllib.parse
import urllib.request

from harness import *  # noqa: F401,F403


def world_file(bodies, data=b"", source=None, magic=b"AWLD", form=1, json_size=None):
    """The file of a world like the exporters write it: a head, the JSON of the bodies and the binary data after it."""
    text = json.dumps({"bodies": bodies, "source": source or {"engine": "unity", "scene": "Test"}}).encode()
    head = magic + struct.pack("<II", form, len(text) if json_size is None else json_size)
    padding = b"\0" * ((4 - (len(head) + len(text)) % 4) % 4)

    return head + text + padding + data


def world_file_with_objects(bodies, objects, data=b""):
    """The file of a world with objects that move, part 2 of docs/worlds.md."""
    text = json.dumps({"bodies": bodies, "objects": objects, "source": {"engine": "godot", "scene": "Test"}}).encode()
    head = b"AWLD" + struct.pack("<II", 1, len(text))
    padding = b"\0" * ((4 - (len(head) + len(text)) % 4) % 4)

    return head + text + padding + data


def upload_raw(cookie, game_id, file, name):
    """An upload whose answer may be a refusal: the status and the JSON."""
    ticket = json.loads(call("POST", "/api/worlds/ticket", {"gameId": game_id}, cookie=cookie)[2])["ticket"]
    request = urllib.request.Request(f"{BASE}/api/worlds/upload?" + urllib.parse.urlencode({"name": name, "engine": "godot"}), data=file, method="POST",
                                     headers={**PANEL, "X-Ansekai-Ticket": ticket, "Content-Type": "application/octet-stream"})

    try:
        with urllib.request.urlopen(request, timeout=10) as response:
            return response.status, json.loads(response.read())
    except urllib.error.HTTPError as error:
        return error.code, json.loads(error.read() or b"{}")


def floats(*values):
    return struct.pack(f"<{len(values)}f", *values)


def uints(*values):
    return struct.pack(f"<{len(values)}I", *values)


def every_shape():
    """A body of each of the seven shapes, the binary ones in one block of data."""
    hull = floats(0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 1, 1)
    vertices = floats(0, 0, 0, 4, 0, 0, 0, 0, 4, 4, 0, 4)
    indices = uints(0, 2, 1, 1, 2, 3)
    samples = floats(*[0.5 * (row + column) for row in range(4) for column in range(4)])
    data = hull + vertices + indices + samples
    at_vertices = len(hull)
    at_indices = at_vertices + len(vertices)
    at_samples = at_indices + len(indices)

    bodies = [
        {"name": "Floor", "position": [0, -0.5, 0], "shape": {"type": "box", "halfExtents": [20, 0.5, 20]}},
        {"name": "Ball", "position": [2, 1, 0], "rotation": [0, 0, 0, 1], "shape": {"type": "sphere", "radius": 0.5}},
        {"name": "Pillar", "position": [-3, 1, 0], "friction": 0.2, "restitution": 0.4, "shape": {"type": "capsule", "radius": 0.4, "halfHeight": 1}},
        {"name": "Drum", "position": [0, 1, 3], "rotation": [0, math.sin(0.4), 0, math.cos(0.4)], "shape": {"type": "cylinder", "radius": 0.6, "halfHeight": 0.8}},
        {"name": "Rock", "position": [5, 0, 5], "shape": {"type": "convex", "points": {"offset": 0, "count": 5}}},
        {"name": "Ramp", "position": [-8, 0, -8],
         "shape": {"type": "mesh", "vertices": {"offset": at_vertices, "count": 4}, "indices": {"offset": at_indices, "count": 6}}},
        {"name": "Hills", "position": [10, 0, 10], "shape": {"type": "heightfield", "size": 4, "scale": [2, 1, 2], "samples": {"offset": at_samples, "count": 16}}},
    ]

    return bodies, data


def watch_trash():
    """Writes down every object that is put in the trash due now: the sweep of the server may take it a moment later, before a test looks."""
    sql(DATABASE, "CREATE TABLE IF NOT EXISTS e2e_trashed (object text); "
                  "CREATE OR REPLACE FUNCTION e2e_trashed() RETURNS trigger AS $$ BEGIN IF NEW.due_at <= now() THEN INSERT INTO e2e_trashed VALUES (NEW.object); END IF; RETURN NULL; END; $$ LANGUAGE plpgsql; "
                  "CREATE OR REPLACE TRIGGER e2e_trashed AFTER INSERT OR UPDATE ON storage_trash FOR EACH ROW EXECUTE FUNCTION e2e_trashed()")


def unwatch_trash():
    sql(DATABASE, "DROP TRIGGER IF EXISTS e2e_trashed ON storage_trash; DROP FUNCTION IF EXISTS e2e_trashed(); DROP TABLE IF EXISTS e2e_trashed")


def trashed(prefix):
    """How many objects under the prefix went to the trash since watch_trash()."""
    return sql(DATABASE, f"SELECT count(DISTINCT object) FROM e2e_trashed WHERE object LIKE '{prefix}%'")


def swept(prefix):
    """Waits until the sweep took every object under the prefix out of the trash, and out of Kura with it."""
    ending = time.time() + 30

    while time.time() < ending and sql(DATABASE, f"SELECT count(*) FROM storage_trash WHERE object LIKE '{prefix}%'") != "0":
        time.sleep(0.3)

    return sql(DATABASE, f"SELECT count(*) FROM storage_trash WHERE object LIKE '{prefix}%'") == "0"


def test_worlds():
    owner = new_account("worlds.owner@example.com")
    stranger = new_account("worlds.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for deploy keys")
    game_id = json.loads(create_game(owner, "World Game")[2])["game"]["id"]

    def panel(method, path, body=None, cookie=owner):
        status, _, text = call(method, path, body, cookie=cookie)
        return status, json.loads(text) if text else {}

    def ticket(cookie=owner, extra=None, game=game_id):
        status, _, text = call("POST", "/api/worlds/ticket", {"gameId": game}, cookie=cookie, extra=extra)
        return status, json.loads(text) if text else {}

    def upload(data, name="Arena", engine="unity", given=None):
        if given is None:
            given = ticket()[1]["ticket"]

        query = urllib.parse.urlencode({"name": name, "engine": engine})
        request = urllib.request.Request(f"{BASE}/api/worlds/upload?{query}", data=data, method="POST",
                                         headers={**PANEL, "X-Ansekai-Ticket": given, "Content-Type": "application/octet-stream"})

        try:
            response = urllib.request.urlopen(request, timeout=10)
        except urllib.error.HTTPError as error:
            response = error

        text = response.read().decode()
        return response.status if hasattr(response, "status") else response.code, json.loads(text) if text else {}

    def worlds():
        return panel("GET", f"/api/game/worlds?id={game_id}")[1]

    check(worlds()["worlds"] == [] and worlds()["limits"]["worlds"] == 20, "a game starts without worlds")
    check(panel("GET", f"/api/game/worlds?id={game_id}", cookie=stranger)[0] == 404, "only the owner sees them")

    # A world of the panel starts empty and is never locked
    status, made = panel("POST", "/api/game/worlds/create", {"gameId": game_id, "name": "Sketch"})
    check(status == 201 and made["world"]["locked"] is False and made["world"]["version"] == 0 and made["world"]["engine"] == "panel", f"a world of the panel, got {status} {made}")
    check(panel("POST", "/api/game/worlds/create", {"gameId": game_id, "name": "Sketch"})[1].get("error") == "name_taken", "names are once in a game")

    for bad in ("", " Lead", "a/b", "x" * 65, "<script>"):
        check(panel("POST", "/api/game/worlds/create", {"gameId": game_id, "name": bad})[1].get("error") == "invalid_name", f"{bad!r} isn't a name")

    check(panel("POST", "/api/game/worlds/create", {"gameId": game_id, "name": "Mine"}, cookie=stranger)[0] == 404, "nor in a game of someone else")

    # The ticket says where the home is, here it is this server; it opens nothing but the upload
    status, given = ticket()
    check(status == 200 and given["url"] == "" and given["ticket"] and given["maxSize"] == 32 * 1024 * 1024, f"a ticket, got {status} {given}")
    check(ticket(cookie=None)[0] == 401 and ticket(cookie=stranger)[0] == 404, "only for the owner")
    check(call("GET", f"/api/game/worlds?id={game_id}", extra={"X-Ansekai-Ticket": given["ticket"]})[0] == 404, "the ticket of an upload opens no route of the panel")

    # A file is checked to its last number before anything of it stays
    bodies, data = every_shape()

    def refused(file, reason, why):
        status, body = upload(file)
        check(status == 400 and body.get("error") == "invalid_world" and reason in body.get("message", ""), f"{why}, got {status} {body}")

    refused(b"NOPE" + b"\0" * 20, "isn't the file of a world", "another file")
    refused(world_file(bodies, data, form=2), "format 2", "a format from the future")
    refused(world_file(bodies, data, json_size=10**6), "cut off", "a JSON longer than the file")
    refused(world_file([{"position": [0, 0, 0], "shape": {"type": "box", "halfExtents": [1, float("nan"), 1]}}]), "list of bodies", "NaN isn't JSON")
    refused(world_file([{"position": [0, 0, 0], "shape": {"type": "mesh", "vertices": {"offset": 0, "count": 3}, "indices": {"offset": 36, "count": 3}}}],
                       floats(0, 0, 0, float("nan"), 0, 0, 0, 0, 1) + uints(0, 1, 2)), "isn't finite", "NaN in the data")
    refused(world_file([{"position": [0, 1e9, 0], "shape": {"type": "sphere", "radius": 1}}]), "position", "a body 1000000 km away")
    refused(world_file([{"position": [0, 0, 0], "rotation": [0, 0, 0, 1.5], "shape": {"type": "sphere", "radius": 1}}]), "quaternion", "a rotation that isn't one")
    refused(world_file([{"position": [0, 0, 0], "shape": {"type": "sphere", "radius": 0}}]), "radius must be more than 0", "a shape of nothing")
    refused(world_file([{"position": [0, 0, 0], "shape": {"type": "teapot"}}]), "needs a type", "an unknown shape")
    refused(world_file([{"position": [0, 0, 0], "shape": {"type": "mesh", "vertices": {"offset": 0, "count": 3}, "indices": {"offset": 36, "count": 3}}}],
                       floats(0, 0, 0, 1, 0, 0, 0, 0, 1) + uints(0, 1, 7)), "indices name vertex 7", "an index past the vertices")
    refused(world_file([{"position": [0, 0, 0], "shape": {"type": "mesh", "vertices": {"offset": 0, "count": 3}, "indices": {"offset": 36, "count": 3000}}}],
                       floats(0, 0, 0, 1, 0, 0, 0, 0, 1) + uints(0, 1, 2)), "outside of the data", "a part past the end of the data")
    refused(world_file([{"position": [0, 0, 0], "shape": {"type": "convex", "points": {"offset": 2, "count": 4}}}], floats(*[0] * 13)), "outside of the data", "a part off its alignment")
    refused(world_file([{"position": [0, 0, 0], "shape": {"type": "heightfield", "size": 4, "scale": [1, 1, 1], "samples": {"offset": 0, "count": 9}}}], floats(*[0] * 9)),
            "size x size", "a heightfield with the wrong count")
    refused(world_file([{"position": [0, 0, 0], "shape": {"type": "box", "halfExtents": [1, 1, 1]}}] * 16385), "16384 bodies", "too many bodies")
    # Bodies may name the same data again and again, what they name together has a limit: a small file can't ask for gigabytes of shapes
    field = {"position": [0, 0, 0], "shape": {"type": "heightfield", "size": 1024, "scale": [1, 1, 1], "samples": {"offset": 0, "count": 1024 * 1024}}}
    started = time.monotonic()
    refused(world_file([field] * 2000, b"\0" * (4 * 1024 * 1024)), "more samples than", "2000 heightfields of the same data")
    check(time.monotonic() - started < 5 * SLOWER, f"and quickly, it took {time.monotonic() - started:.1f} s")
    mesh = {"position": [0, 0, 0], "shape": {"type": "mesh", "vertices": {"offset": 12, "count": 300000}, "indices": {"offset": 0, "count": 3}}}
    refused(world_file([mesh] * 2000, uints(0, 1, 2) + b"\0" * 3600000), "more vertices than", "2000 meshes of the same vertices")
    hull = {"position": [0, 0, 0], "shape": {"type": "convex", "points": {"offset": 0, "count": 256}}}
    refused(world_file([hull] * 5000, b"\0" * 3072), "more points than", "5000 hulls of the same points")

    # Numbers that pass the checks of the file but make no shape in Jolt are refused at the upload too, never in a room
    refused(world_file([{"name": "Flat", "position": [0, 0, 0], "shape": {"type": "convex", "points": {"offset": 0, "count": 4}}}], floats(*[1, 2, 3] * 4)),
            "bodies[0] (Flat)", "a hull of one point four times")
    check(worlds()["bytes"] == 0 and sql(DATABASE, "SELECT count(*) FROM storage_trash WHERE object LIKE 'worlds/%'") == "0", "a refused file leaves nothing")

    # A file bigger than a world may be is refused from its head, none of its body is read
    with socket.create_connection(("127.0.0.1", PORT), timeout=5) as raw:
        head = (f"POST /api/worlds/upload?name=Big&engine=unity HTTP/1.1\r\nHost: x\r\nX-Ansekai-Ticket: {ticket()[1]['ticket']}\r\n"
                f"X-Ansekai-Frontend: {PANEL['X-Ansekai-Frontend']}\r\nX-Ansekai-Client: 127.0.0.1\r\nContent-Length: {33 * 1024 * 1024}\r\n\r\n")
        raw.sendall(head.encode())
        answer = ""

        # The head and the body of the answer may come in two pieces
        while "world_too_large" not in answer:
            piece = raw.recv(4096)

            if not piece:
                break

            answer += piece.decode(errors="replace")
    check(answer.startswith("HTTP/1.1 413") and "world_too_large" in answer, f"a file over 32 MB, got {answer[:120]}")

    status, body = upload(world_file(bodies, data), given="x.y.z")
    check(status == 401 and body.get("error") == "invalid_ticket", "a wrong ticket opens no upload")
    check(upload(world_file(bodies, data), engine="unreal")[1].get("error") == "invalid_engine", "an export comes from Unity or Godot")
    check(upload(world_file(bodies, data), name="Sketch")[1].get("error") == "world_of_the_panel", "an export never writes over a world of the panel")

    # The editor of the panel saves its own world as the next version, an export or someone else can't
    def save(world_id, payload, cookie=owner):
        return panel("POST", "/api/game/worlds/save", {"gameId": game_id, "worldId": world_id, "file": base64.b64encode(payload).decode()}, cookie=cookie)

    sketch = made["world"]["id"]
    status, body = save(sketch, world_file(bodies[:2]))
    check(status == 201 and body["version"] == 1 and body["world"]["engine"] == "panel" and body["world"]["locked"] is False and body["world"]["bodies"] == 2,
          f"the panel saves its world, got {status} {body}")
    check(save(sketch, world_file(bodies[:1]))[1].get("version") == 2, "a save is the next version")
    check(save(sketch, b"AWLD broken")[1].get("error") == "invalid_world", "a broken file is no version")

    # A field a shape lacks is an error of the file, not a read past the end of the JSON: the server answers and lives on
    floor = {"name": "Floor", "position": [0, 0, 0]}
    lacking = [
        {**floor, "shape": {"halfExtents": [1, 1, 1]}},
        {**floor, "shape": {"type": "heightfield", "samples": {"offset": 0, "count": 16}, "scale": [1, 1, 1]}},
        {**floor, "shape": {"type": "convex", "points": {"offset": 0}}},
        {**floor, "shape": {"type": "convex", "points": {}}},
        {**floor, "shape": {"type": "mesh", "vertices": {"count": 3}, "indices": {"offset": 0, "count": 3}}},
    ]

    for body in lacking:
        status, answer = save(sketch, world_file([body], b"\0" * 64))
        check(status == 400 and answer.get("error") == "invalid_world", f"a shape without a field of it, got {status} {answer}")

    for shape in ({}, {"radius": 1}):
        status, answer = save(sketch, world_file_with_objects([], [{"key": "a", "position": [0, 0, 0], "rotation": [0, 0, 0, 1], "shape": shape}]))
        check(status == 400 and answer.get("error") == "invalid_world", f"an object without the type of its shape, got {status} {answer}")
    check(save(sketch, world_file(bodies[:1]), cookie=stranger)[0] == 404, "nor a save in a game of someone else")

    # Every shape at once, as a locked world
    first = world_file(bodies, data)
    status, body = upload(first)
    world = body.get("world", {})
    check(status == 201 and body["version"] == 1 and world["locked"] is True and world["bodies"] == 7 and world["triangles"] == 2 and world["size"] == len(first),
          f"a world of every shape, got {status} {body}")
    status, body = upload(first)
    check(status == 200 and body.get("unchanged") is True and body["version"] == 1, f"the same bytes again are no new version, got {status} {body}")
    check(save(world["id"], world_file(bodies[:1]))[1].get("error") == "world_locked", "the panel never saves over an export")

    bodies[1]["shape"]["radius"] = 0.75
    second = world_file(bodies, data)
    status, body = upload(second)
    check(status == 201 and body["version"] == 2, f"a changed scene is the next version, got {status} {body}")

    status, detail = panel("GET", f"/api/game/world?id={game_id}&worldId={world['id']}")
    versions = detail["world"]["versions"]
    check(status == 200 and [version["version"] for version in versions] == [2, 1] and versions[1]["source"] == {"engine": "unity", "scene": "Test"}, f"the versions, got {detail}")

    def file(version, cookie=owner):
        request = urllib.request.Request(f"{BASE}/api/game/world/file?id={game_id}&worldId={world['id']}&version={version}",
                                         headers={**PANEL, "Cookie": cookie or ""})
        try:
            with urllib.request.urlopen(request, timeout=10) as response:
                return response.status, response.read()
        except urllib.error.HTTPError as error:
            return error.code, b""

    check(file(1) == (200, first) and file(2) == (200, second), "each version gives its own bytes")
    check(file(3)[0] == 404 and file(1, cookie=stranger)[0] == 404, "no version that isn't there, nor for someone else")

    # A deploy key of the CI writes worlds with its ticket, one that may only read doesn't get one
    status, _, text = call("POST", "/api/deploy-keys/create", {"gameId": game_id, "name": "export", "scopes": ["read", "write"]}, cookie=owner)
    writer = json.loads(text)["secret"]
    status, _, text = call("POST", "/api/deploy-keys/create", {"gameId": game_id, "name": "look", "scopes": ["read"]}, cookie=owner)
    reader = json.loads(text)["secret"]
    status, given = ticket(cookie=None, extra={"Authorization": f"Bearer {writer}"})
    check(status == 200 and upload(world_file(bodies[:3], b""), name="From CI", engine="godot", given=given["ticket"])[0] == 201, f"a key that writes exports, got {status} {given}")
    check(ticket(cookie=None, extra={"Authorization": f"Bearer {reader}"})[0] == 401, "a key that only reads gets no ticket")
    check(call("GET", f"/api/game/worlds?id={game_id}", extra={"Authorization": f"Bearer {reader}"})[0] == 200, "but it lists the worlds")

    # Nothing new goes into a game its plan has no room for, or of an account that is held: with a ticket from before it neither
    status, given = ticket()
    sql(DATABASE, f"UPDATE games SET locked_at = now() WHERE id = '{game_id}'")
    check(ticket()[1].get("error") == "game_locked", "a locked game gets no ticket")
    check(upload(world_file(bodies[:2]), name="Late", given=given["ticket"]) == (423, {"error": "game_locked"}), "nor takes a file with an older one")
    status, _, text = call("POST", f"/api/storage/upload?gameId={game_id}&name=late.txt", {"late": True}, cookie=owner)
    check(status == 423 and "game_locked" in text, f"nor a file of the panel, got {status} {text}")
    sql(DATABASE, f"UPDATE games SET locked_at = NULL WHERE id = '{game_id}'")
    sql(DATABASE, f"UPDATE users SET status = 'suspended' WHERE id = (SELECT owner_id FROM games WHERE id = '{game_id}')")
    check(upload(world_file(bodies[:2]), name="Late", given=given["ticket"]) == (403, {"error": "account_suspended", "until": None}), "nor a game of a held account")
    sql(DATABASE, f"UPDATE users SET status = 'active' WHERE id = (SELECT owner_id FROM games WHERE id = '{game_id}')")

    # Every upload takes a processor to check, a game has 120 of them in an hour
    given = ticket()[1]["ticket"]
    statuses = [upload(b"NOPE", given=given)[0] for _ in range(121)]
    check(statuses[-1] == 429, f"then it waits, got {statuses[-5:]}")

    # A new name, then the world goes and takes its bytes along
    check(panel("POST", "/api/game/worlds/rename", {"gameId": game_id, "worldId": world["id"], "name": "Sketch"})[1].get("error") == "name_taken", "a rename to a taken name")
    check(panel("POST", "/api/game/worlds/rename", {"gameId": game_id, "worldId": world["id"], "name": "Arena 2"})[0] == 200, "a new name")
    check(panel("POST", "/api/game/worlds/delete", {"gameId": game_id, "worldId": world["id"]}, cookie=stranger)[0] == 404, "nobody else deletes it")
    had = sql(DATABASE, f"SELECT string_agg(DISTINCT 'worlds/' || game_id || '/' || hash, ' ') FROM world_versions WHERE world_id = '{world['id']}'").split()
    watch_trash()
    check(panel("POST", "/api/game/worlds/delete", {"gameId": game_id, "worldId": world["id"]})[0] == 200, "the owner does")

    # Only its own: the comparison of the files may put one that went before into the trash a second time
    gone = [name for name in had if trashed(name) == "1"]
    check(len(had) == 2 and gone == had, f"both of its files go to the trash, got {gone} of {had}")
    check(swept(f"worlds/{game_id}/"), "and the sweep takes them from Kura")
    unwatch_trash()
    check([item["name"] for item in worlds()["worlds"]] == ["From CI", "Sketch"], "the others stay")


def upload_world(cookie, game_id, file, name):
    """An export from Unity: a ticket from the main, the file to the home of the game."""
    ticket = json.loads(call("POST", "/api/worlds/ticket", {"gameId": game_id}, cookie=cookie)[2])["ticket"]
    request = urllib.request.Request(f"{BASE}/api/worlds/upload?" + urllib.parse.urlencode({"name": name, "engine": "unity"}), data=file, method="POST",
                                     headers={**PANEL, "X-Ansekai-Ticket": ticket, "Content-Type": "application/octet-stream"})

    with urllib.request.urlopen(request, timeout=10) as response:
        return json.loads(response.read())


def arena(wall_x):
    """A floor whose top is at y 0 and a wall across x at wall_x, its near face half a meter before."""
    return world_file([
        {"name": "Floor", "position": [0, -0.5, 0], "shape": {"type": "box", "halfExtents": [30, 0.5, 30]}},
        {"name": "Wall", "position": [wall_x, 3, 0], "shape": {"type": "box", "halfExtents": [0.5, 3, 10]}},
    ])


def test_room_worlds():
    owner = new_account("roomworld.owner@example.com")
    other = new_account("roomworld.other@example.com")
    check(give_plan(owner, "live") == 200, "plan for rooms with worlds")
    game_id = json.loads(create_game(owner, "World Rooms")[2])["game"]["id"]
    other_game = json.loads(create_game(other, "Other World")[2])["game"]["id"]

    def panel(path, body):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    def detail(template):
        return json.loads(call("GET", f"/api/game/room-template?id={game_id}&templateId={template}", cookie=owner)[2])["template"]

    def played(template):
        """Open a room, its start measures the world and closes it with what it found."""
        status, _, text = call("POST", "/api/game/rooms/open", {"gameId": game_id, "template": template}, cookie=owner)
        check(status == 201, f"open {template}, got {status} {text}")
        room = json.loads(text)["id"]
        ending = time.time() + 5

        while time.time() < ending:
            result = sql(DATABASE, f"SELECT result::text FROM rooms WHERE id = '{room}' AND NOT open")

            if result:
                return json.loads(result)

            time.sleep(0.05)

        check(False, f"the room of {template} didn't close")

    first = upload_world(owner, game_id, arena(5), "Arena")["world"]
    foreign = upload_world(other, other_game, arena(5), "Theirs")["world"]
    empty = json.loads(call("POST", "/api/game/worlds/create", {"gameId": game_id, "name": "Blank"}, cookie=owner)[2])["world"]

    source = """
local function round(n) return math.floor(n * 100 + 0.5) / 100 end

ansekai.start(function(ctx)
  local world = ansekai.room.world

  if world == nil then
    ansekai.room.close({ world = false })
    return
  end

  local down = world:raycast(vector.create(0, 10, 0), vector.create(0, -10, 0))
  local wall = world:castShape({ shape = "capsule", radius = 0.4, height = 1 }, vector.create(0, 1, 0), vector.create(20, 1, 0))
  local free = world:castShape({ shape = "sphere", radius = 0.5 }, vector.create(0, 1, 15), vector.create(20, 1, 15))
  ansekai.room.close({ world = true, floor = round(down.point.y), wall = round(wall.point.x), free = free == nil })
end)
"""
    status, made = panel("templates/create", {"name": "duel", "source": source})
    template = made["id"]
    check(panel("templates/publish", {"templateId": template})[0] == 200 and played("duel") == {"world": False}, "a template without a world has no room.world")

    # A world of the same game only, an empty one can't be published, null takes it away
    check(panel("templates/save", {"templateId": template, "worldId": foreign["id"]})[1].get("error") == "world_not_found", "a world of another game")
    check(panel("templates/save", {"templateId": template, "worldId": "not a world"})[1].get("error") == "world_not_found", "something that isn't a world")
    check(panel("templates/save", {"templateId": template, "worldId": empty["id"]})[0] == 200, "a world of the panel without a version yet")
    check(panel("templates/publish", {"templateId": template})[1].get("error") == "world_empty", "can't be published")
    check(panel("templates/save", {"templateId": template, "worldId": None})[0] == 200 and detail(template)["world"] is None, "null takes the world away")
    check(panel("templates/save", {"templateId": template, "worldId": first["id"]})[0] == 200, "a world of the game")
    check(detail(template)["world"] == {"id": first["id"], "name": "Arena", "version": 1, "liveVersion": None}, f"the draft names it, got {detail(template)['world']}")
    check(panel("templates/publish", {"templateId": template})[0] == 200 and detail(template)["world"]["liveVersion"] == 1, "publishing keeps version 1")

    # The code of the room reaches the world it opened with
    check(played("duel") == {"world": True, "floor": 0, "wall": 4.5, "free": True}, "a room opens with its world")

    # A new export doesn't move the level of a room until the template is published again
    check(upload_world(owner, game_id, arena(8), "Arena")["version"] == 2, "the wall moves in version 2")
    check(detail(template)["world"] == {"id": first["id"], "name": "Arena", "version": 2, "liveVersion": 1}, "the template says it is behind its world")
    check(played("duel")["wall"] == 4.5, "a new room still opens with version 1")
    check(panel("templates/publish", {"templateId": template})[0] == 200 and played("duel")["wall"] == 7.5, "the next publish takes version 2")

    status, _, text = call("GET", f"/api/game/world?id={game_id}&worldId={first['id']}", cookie=owner)
    check(json.loads(text)["world"]["templates"] == [{"id": template, "name": "duel", "liveVersion": 2}], f"a world says which templates open with it, got {text}")
    status, _, text = call("POST", "/api/game/worlds/delete", {"gameId": game_id, "worldId": first["id"]}, cookie=owner)
    check(status == 409 and json.loads(text) == {"error": "world_in_use", "templates": ["duel"]}, f"a world in use stays, got {status} {text}")

    # Once no template names it, it can go; a version of the template that opened with it can't come back
    second = upload_world(owner, game_id, arena(3), "Arena B")["world"]
    check(panel("templates/save", {"templateId": template, "worldId": second["id"]})[0] == 200 and panel("templates/publish", {"templateId": template})[0] == 200, "another world")
    check(played("duel")["wall"] == 2.5, "rooms open with it")
    check(call("POST", "/api/game/worlds/delete", {"gameId": game_id, "worldId": first["id"]}, cookie=owner)[0] == 200, "the first world goes")
    check(panel("templates/rollback", {"templateId": template, "version": 3})[1].get("error") == "world_gone", "a version whose world is gone doesn't come back")
    check(panel("templates/rollback", {"templateId": template, "version": 1})[0] == 200 and played("duel") == {"world": False}, "one without a world does")

    # A deleted game takes its worlds, their files, its content, its keys and its cheat reports along when it is purged, like its players and saves
    sql(DATABASE, f"INSERT INTO content_config (game_id, key, type, value) VALUES ('{game_id}', 'speed', 'int', '5')")
    check(call("POST", "/api/deploy-keys/create", {"gameId": game_id, "name": "left", "scopes": ["read"]}, cookie=owner)[0] == 201, "a deploy key")
    check(sql(DATABASE, f"SELECT content_bytes FROM game_storage WHERE game_id = '{game_id}'") != "0", "content counts while the game is there")
    watch_trash()
    sql(DATABASE, f"INSERT INTO cheat_logs (game_id, template_name, message) VALUES ('{game_id}', 'duel', '{{\"player\":\"someone\"}}')")
    name = json.loads(call("GET", f"/api/game?id={game_id}", cookie=owner)[2])["game"]["name"]
    check(call("POST", "/api/game/delete", {"gameId": game_id, "name": name}, cookie=owner)[0] == 200, "the game of the worlds is deleted")
    time.sleep(6)  # Its rooms end now and write their last lines with the next tick, not 60 days later
    sql(DATABASE, f"UPDATE games SET deleted_at = now() - interval '61 days' WHERE id = '{game_id}'")
    ending = time.time() + 30

    while time.time() < ending and sql(DATABASE, f"SELECT purged_at IS NOT NULL FROM games WHERE id = '{game_id}'") != "t":
        time.sleep(0.3)

    check(sql(DATABASE, f"SELECT purged_at IS NOT NULL FROM games WHERE id = '{game_id}'") == "t", "it is purged after 60 days")
    check(sql(DATABASE, f"SELECT count(*) FROM worlds WHERE game_id = '{game_id}'") == "0" and sql(DATABASE, f"SELECT count(*) FROM world_versions WHERE game_id = '{game_id}'") == "0",
          "its worlds are gone")
    check(trashed(f"worlds/{game_id}/") != "0", "their files go to the trash")
    check(sql(DATABASE, f"SELECT content_bytes FROM game_storage WHERE game_id = '{game_id}'") == "0", "its content no longer counts in the cloud saves")
    check(sql(DATABASE, f"SELECT count(*) FROM deploy_keys WHERE game_id = '{game_id}'") == "0", "its deploy keys are gone")

    # Every table of games loses the rows of a purged one, but those that hold its usage and what the main knows of its mails: a new table has to be in one of the two lists.
    # The place of a jam belongs to the account, it lets go of its game when that is deleted
    kept = {"game_storage", "realtime_usage", "plugin_usage", "loop_usage", "storage_usage", "usage_days", "overage_notices", "metric_games", "mail_usage", "ready_mails", "ready_names"}
    tables = set(sql(DATABASE, "SELECT table_name FROM information_schema.columns WHERE column_name = 'game_id' AND table_schema = 'public'").split())
    left = {table for table in tables - kept if sql(DATABASE, f"SELECT count(*) FROM {table} WHERE game_id = '{game_id}'") != "0"}
    source = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../src/games/games.cpp")).read()
    unnamed = {table for table in tables - kept if f'"{table}"' not in source} - {"content_bundles", "world_versions", "room_players", "jam_members"}
    check(not left and not unnamed, f"a table forgot a purged game: {left or unnamed}")
    check(swept(f"worlds/{game_id}/"), "and the sweep takes them from Kura")
    unwatch_trash()
    check(sql(DATABASE, f"SELECT count(*) FROM cheat_logs WHERE game_id = '{game_id}'") == "0", "and its cheat reports are gone")
