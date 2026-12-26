"""Rooms: templates, matching, lag compensation, the state and its binary format, and WebTransport."""
import base64
from datetime import datetime, timezone
import ctypes
import email
import email.policy
import hashlib
import hmac
import http.client
import http.server
import json
import os
import re
import socket
import shutil
import socketserver
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import uuid

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey
from cryptography.hazmat.primitives.asymmetric.mlkem import MLKEM768PrivateKey, MLKEM1024PrivateKey
from cryptography.hazmat.primitives.ciphers.aead import AESGCM, AESGCMSIV, ChaCha20Poly1305
from cryptography.hazmat.primitives.hashes import SHA256
from cryptography.hazmat.primitives.kdf.hkdf import HKDF

from concurrent.futures import ThreadPoolExecutor

from harness import *  # noqa: F401,F403
from clients import *  # noqa: F401,F403
from wire import *  # noqa: F401,F403


def test_rooms():
    owner = new_account("room.owner@example.com")
    small = new_account("room.small@example.com")
    check(give_plan(owner, "live") == 200, "plan for room tests")
    game_id = json.loads(create_game(owner, "Room Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for room tests")

    def player(email):
        session = json.loads(call("POST", "/api/players/register", {"email": email, "password": "a good password"}, extra=key)[2])
        return {**key, "Authorization": f"Bearer {session['token']}"}, session["player"]["id"]

    alice, alice_id = player("room.alice@example.com")
    bob, bob_id = player("room.bob@example.com")
    carol, carol_id = player("room.carol@example.com")

    def panel(path, body, cookie=owner, game=game_id):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game, **body}, cookie=cookie)
        return status, json.loads(text) if text else {}

    def make(name, source, **settings):
        status, body = panel("templates/create", {"name": name, "source": source, **settings})
        check(status == 201, f"create {name}, got {status} {body}")
        status, published = panel("templates/publish", {"templateId": body["id"]})
        check(status == 200, f"publish {name}, got {status} {published}")
        return body["id"]

    def listing():
        return json.loads(call("GET", f"/api/game/rooms?id={game_id}", cookie=owner)[2])

    def read(path):
        status, _, text = call("POST", "/api/realtime/get", {"path": path}, extra=key)
        return json.loads(text)["node"]["value"] if status == 200 else None

    def wait_for(condition, what, seconds=5):
        ending = time.time() + seconds

        while time.time() < ending:
            if condition():
                return

            time.sleep(0.05)

        check(False, what)

    def join(who, room):
        status, _, text = call("POST", "/api/rooms/join", {"room": room}, extra=who)
        return status, json.loads(text)

    def enter(who, room):
        status, body = join(who, room)
        check(status == 200 and body["ticket"], f"join a room, got {status} {body}")
        sock = Socket(None, ticket=body["ticket"])
        check(sock.status == 101, "the socket of a room opens")
        return sock

    def say(sock, kind, data=None):
        sock.next_id += 1
        sock.socket.sendall(sock.frame(1, json.dumps({"id": sock.next_id, "type": kind, "data": data}).encode()))

        while True:
            message = sock.read_text()

            if "event" in message:
                sock.events.append(message)
            elif message["id"] == sock.next_id:
                return message["reply"]

    def event(sock, name):
        ending = time.time() + 5

        while time.time() < ending:
            message = sock.wait_event()

            if message["event"] == name:
                return message

        check(False, f"no {name}")

    # Templates
    check(panel("templates/create", {"name": "x"}, cookie=small)[0] == 404, "the game of someone else")
    check(panel("templates/create", {"name": "bad name"})[0] == 400, "a bad name")
    check(panel("templates/create", {"name": "odd", "tickRate": 10})[0] == 400, "a rate is a power of two")
    check(panel("templates/create", {"name": "huge", "maxPlayers": 1001})[0] == 400, "players have a limit")
    check(panel("templates/create", {"name": "short", "lifetime": 5})[0] == 400, "a room lives at least ten seconds")
    draft = panel("templates/create", {"name": "draft"})[1]["id"]
    check(panel("templates/create", {"name": "draft"})[0] == 409, "a name is once")
    check(panel("open", {"template": "draft"})[1]["error"] == "template_not_published", "a draft can't open")
    check(panel("open", {"template": "nothing"})[0] == 404, "a missing template")
    check(panel("templates/save", {"templateId": draft, "source": "ansekai.on('jump', function() end)"})[0] == 200, "save a template")
    check("join, leave, message and cheat" in panel("templates/publish", {"templateId": draft})[1]["message"], "a room hears only its players")
    panel("templates/save", {"templateId": draft, "source": "ansekai.on('join', function() end)\nansekai.on('join', function() end)"})
    check("twice" in panel("templates/publish", {"templateId": draft})[1]["message"], "one join")
    panel("templates/save", {"templateId": draft, "source": "ansekai.on('join', function() end)", "tickRate": 64, "emptyClose": 30})
    check(panel("templates/publish", {"templateId": draft})[0] == 200, "a room needs no tick")
    detail = json.loads(call("GET", f"/api/game/room-template?id={game_id}&templateId={draft}", cookie=owner)[2])["template"]
    check(detail["tickRate"] == 64 and detail["emptyClose"] == 30 and detail["liveVersion"] == 1 and len(detail["versions"]) == 1, f"the numbers are saved, got {detail}")
    check(panel("templates/delete", {"templateId": draft})[0] == 200, "delete a template")

    # A plan has its rate
    check(give_plan(small, "solo") == 200, "a small plan")
    small_game = json.loads(create_game(small, "Small Rooms")[2])["game"]["id"]
    check(panel("templates/create", {"name": "fast", "tickRate": 16}, cookie=small, game=small_game)[1]["error"] == "tick_rate_over_plan", "solo ticks at most 8")
    check(panel("templates/create", {"name": "fast", "tickRate": 8}, cookie=small, game=small_game)[0] == 201, "solo ticks at 8")

    # A room runs code with its players
    arena = make("arena", """
local scores = {}

ansekai.start(function(ctx)
  ansekai.realtime.set("room/opened", { id = ansekai.room.id, mode = ansekai.room.data.mode })
end)

ansekai.tick(function(ctx, seconds)
  ansekai.realtime.set("room/ticks", ctx.tick)
end)

ansekai.on("join", function(ctx, player)
  scores[player] = 0
  ansekai.room.broadcast({ joined = player, count = #ansekai.room.players() })
end)

ansekai.on("message", function(ctx, player, message)
  if message.kind == "score" then
    scores[player] = scores[player] + message.points
    ansekai.room.send(player, { score = scores[player] })
  elseif message.kind == "kick" then
    ansekai.room.kick(message.player)
  elseif message.kind == "end" then
    ansekai.room.close({ winner = player, score = scores[player] })
  end
end)

ansekai.on("leave", function(ctx, player)
  ansekai.realtime.set("room/left", player)
end)

ansekai.stop(function(ctx)
  ansekai.realtime.set("room/stopped", true)
end)
""", tickRate=32, maxPlayers=2)

    status, body = panel("open", {"template": "arena", "data": {"mode": "duel"}})
    check(status == 201, f"open a room from the panel, got {status} {body}")
    room = body["id"]
    wait_for(lambda: (read("room/opened") or {}).get("id") == room, "the room starts")
    check(read("room/opened")["mode"] == "duel", "the room reads its data")
    wait_for(lambda: (read("room/ticks") or 0) >= 16, "the room ticks", 3)
    opened = listing()
    check([item["id"] for item in opened["open"]] == [room] and opened["open"][0]["tickRate"] == 32 and opened["open"][0]["region"] is not None, f"the panel sees it, got {opened['open']}")
    check(opened["plan"] == {"maxTickRate": 128, "maxRooms": 1000} and opened["tickRates"] == [1, 2, 4, 8, 16, 32, 64, 128], "the plan and the rates")

    check(join(alice, "00000000-0000-0000-0000-000000000000")[0] == 404, "a room that isn't there")
    check(call("POST", "/api/rooms/join", {"room": room}, extra=key)[0] == 401, "joining needs a player")
    check(Socket(None, ticket="nothing").status == 401, "a socket needs a ticket")
    first = enter(alice, room)
    check(say(first, "message", {"kind": "score"})["status"] == 409, "hello comes first")
    check(say(first, "hello")["body"]["players"] == [alice_id], "alice is in")

    # A type that isn't text is an unknown call like any other, a player can't take the server down with it
    for kind in (5, {"a": 1}, [1], None, True):
        reply = say(first, kind)
        check(reply == {"status": 404, "body": {"error": "unknown_type"}}, f"a type of {json.dumps(kind)} is refused, got {reply}")

    check(call("GET", "/api/hello")[0] == 200, "and the server is still up")
    check(event(first, "room.message")["data"] == {"joined": alice_id, "count": 1}, "the room greets her")
    status, body = join(alice, room)
    check(Socket(None, ticket=body["ticket"]).status == 101 and Socket(None, ticket=body["ticket"]).status == 401, "a ticket is used once")
    second = enter(bob, room)
    say(second, "hello")
    check(event(first, "room.message")["data"] == {"joined": bob_id, "count": 2}, "everyone hears a join")
    check(join(carol, room)[1]["error"] == "room_full", "the room has a limit")
    check(say(first, "message", {"kind": "score", "points": 5})["status"] == 202, "send to the room")
    check(event(first, "room.message")["data"] == {"score": 5}, "the room answers one player")
    check(say(first, "message", "x" * 13000)["status"] == 400, "messages have a size")

    # The bytes of the room both ways are on the graphs of the game
    def room_bytes():
        status, _, text = call("GET", f"/api/game/metrics?id={game_id}&range=1h", cookie=owner)
        points = json.loads(text).get("points", []) if status == 200 else []
        return sum(point.get("roomSent", 0) for point in points), sum(point.get("roomReceived", 0) for point in points)

    wait_for(lambda: all(value > 0 for value in room_bytes()), "the graphs of the game count the bytes of its room both ways")

    current = json.loads(call("POST", "/api/rooms/current", {}, extra=alice)[2])
    check(current["room"] is None, "a room from the panel isn't sent to anyone")

    say(first, "message", {"kind": "kick", "player": bob_id})
    event(second, "room.kicked")
    check(second.closed(), "a kicked player is out")
    wait_for(lambda: read("room/left") == bob_id, "the room hears the kick")

    say(first, "message", {"kind": "score", "points": 2})
    event(first, "room.message")
    say(first, "message", {"kind": "end"})
    closed = event(first, "room.closed")
    check(closed["reason"] == "code" and closed["result"] == {"winner": alice_id, "score": 7}, f"code ends a room with a result, got {closed}")
    check(first.closed(), "the sockets of an ended room close")
    wait_for(lambda: read("room/stopped") is True, "the room stops")
    wait_for(lambda: listing()["open"] == [], "the room is gone")
    check(listing()["recent"][0]["closeReason"] == "code", "the record says why")

    # Code opens rooms for players, they find them
    lobby = make("lobby", "ansekai.on('join', function() end)", tickRate=1, emptyClose=1, lifetime=600)
    plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "matcher", "source": """
ansekai.rpc("match", function(ctx, params)
  local room = ansekai.rooms.create("lobby", { players = { ctx.player }, lifetime = 30, data = { level = 3 } })
  ansekai.rooms.add(room, params.friend)
  return { room = room, open = #ansekai.rooms.list() }
end)

ansekai.rpc("bad", function(ctx)
  local ok, problem = pcall(ansekai.rooms.create, "nothing")
  return { ok = ok, problem = tostring(problem) }
end)
"""}, cookie=owner)[2])["id"]
    check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)[0] == 200, "publish the matcher")
    status, _, text = call("POST", "/api/plugins/call", {"name": "match", "params": {"friend": bob_id}}, extra=alice)
    check(status == 200, f"a plugin opens a room, got {status} {text}")
    matched = json.loads(text)["result"]["room"]
    current = json.loads(call("POST", "/api/rooms/current", {}, extra=bob)[2])["room"]
    check(current["id"] == matched and current["template"] == "lobby" and 25 <= current["closesIn"] <= 30, f"the friend finds the room, got {current}")
    check(json.loads(call("POST", "/api/rooms/current", {}, extra=alice)[2])["room"]["id"] == matched, "the player finds it too")
    check(join(carol, matched)[1]["error"] == "not_invited", "a room for some players")
    status, _, text = call("POST", "/api/plugins/call", {"name": "bad", "params": {}}, extra=alice)
    check("template_not_found" in text, f"code hears what went wrong, got {status} {text}")

    # Rooms end when they are empty, by the panel and by time
    lone = enter(bob, matched)
    say(lone, "hello")
    say(lone, "leave")
    wait_for(lambda: matched not in [item["id"] for item in listing()["open"]], "an empty room ends", 4)
    check(next(item for item in listing()["recent"] if item["id"] == matched)["closeReason"] == "empty", "it was empty")

    timed = panel("open", {"template": "arena", "lifetime": 10})[1]["id"]
    check(panel("open", {"template": "lobby", "lifetime": 5})[1]["error"] == "invalid_lifetime", "a lifetime has a floor")
    other = panel("open", {"template": "arena"})[1]["id"]
    watcher = enter(alice, other)
    say(watcher, "hello")
    check(panel("close", {"roomId": other})[0] == 200, "the panel ends a room")
    check(event(watcher, "room.closed")["reason"] == "panel", "the players hear it")
    check(panel("close", {"roomId": other}, cookie=small)[0] == 404, "only the owner")
    wait_for(lambda: timed not in [item["id"] for item in listing()["open"]], "a room ends on time", 13)
    check(next(item for item in listing()["recent"] if item["id"] == timed)["closeReason"] == "lifetime", "its time was up")

    # A template says how its players connect, like the settings of a module
    relay = """
ansekai.on("message", function(ctx, player, message)
  ansekai.room.send(player, { echo = message })
  if message == "end" then ansekai.room.close({ over = true }) end
end)
"""
    check(panel("templates/create", {"name": "moon", "connection": {"mode": "carrier"}})[1]["error"] == "invalid_mode", "a connection mode is known")
    check(panel("templates/create", {"name": "moon", "connection": {"mode": "udp", "encryption": "rot13"}})[1]["error"] == "invalid_encryption", "an encryption is known")
    tcp_template = make("over_tcp", relay, connection={"mode": "tcp"})
    make("over_udp", relay, connection={"mode": "udp", "delivery": "unreliable", "encryption": "aes_256_gcm"})
    saved = json.loads(call("GET", f"/api/game/room-template?id={game_id}&templateId={tcp_template}", cookie=owner)[2])["template"]["connection"]
    check(saved == {"mode": "tcp", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"}, f"the connection is saved, got {saved}")

    for template, link_class in (("over_tcp", TcpLink), ("over_udp", UdpLink)):
        room = panel("open", {"template": template})[1]["id"]
        status, body = join(carol, room)
        check(body["room"]["connection"]["mode"] == template[5:], "the join says how to connect")
        check(call("POST", "/api/rooms/link", {"ticket": body["ticket"]}, extra=key)[0] == 403, "a key of a room needs TLS too")
        status, _, text = call("POST", "/api/rooms/link", {"ticket": body["ticket"]}, extra=key, base=SECURE_BASE)
        check(status == 201, f"a ticket opens a link, got {status} {text}")
        session = json.loads(text)
        check(session["mode"] == template[5:] and session["encryption"] == ("aes_256_gcm" if template == "over_udp" else "chacha20_poly1305"), "the template picks the cipher")
        check(call("POST", "/api/rooms/link", {"ticket": body["ticket"]}, extra=key, base=SECURE_BASE)[0] == 401, "a link ticket is used once")
        link = link_class(session)
        check(link.call("message", {"data": 1})["status"] == 409, f"{template}: hello comes first")
        check(link.call("hello")["body"]["players"] == [carol_id], f"{template}: hello")
        check(link.call("message", {"data": {"x": 2}})["status"] == 202, f"{template}: send")
        check(link.wait_push() == {"event": "room.message", "data": {"echo": {"x": 2}}}, f"{template}: the room answers over the link")
        link.call("message", {"data": "end"})
        pushes = [link.wait_push(), link.wait_push()]
        check({"event": "room.closed", "reason": "code", "result": {"over": True}} in pushes, f"{template}: the end comes over the link, got {pushes}")

        # A browser has no TCP or UDP, the same room takes its WebSocket
        other_room = panel("open", {"template": template})[1]["id"]
        browser = enter(alice, other_room)
        check(say(browser, "hello")["status"] == 200, f"{template}: a browser joins with a WebSocket")
        panel("close", {"roomId": other_room})

    plain = panel("open", {"template": "arena"})[1]["id"]
    status, body = join(carol, plain)
    check(call("POST", "/api/rooms/link", {"ticket": body["ticket"]}, extra=key, base=SECURE_BASE)[1] and json.loads(call("POST", "/api/rooms/link", {"ticket": join(carol, plain)[1]["ticket"]}, extra=key, base=SECURE_BASE)[2])["error"] == "room_wants_websocket", "a WebSocket room has no link")
    panel("close", {"roomId": plain})

    # Matching puts waiting players together, the template says how many and how long they wait
    make("duel", "ansekai.on('join', function() end)", tickRate=1, matchSize=2, matchWait=1)

    def client(path, body, who):
        status, _, text = call("POST", f"/api/rooms/{path}", body, extra=who)
        return status, json.loads(text) if text else {}

    check(client("match", {"template": "nothing"}, alice)[0] == 404, "matching needs a template")
    check(client("match", {"template": "duel", "region": "Mars"}, alice)[1]["error"] == "region_not_allowed", "only the regions of the game")
    status, body = client("match", {"template": "duel"}, alice)
    check(status == 200 and body["waiting"] is True and body["region"] == client("regions", {}, alice)[1]["default"], f"a player waits, got {status} {body}")
    check(client("current", {}, alice)[1]["waiting"] is True, "it knows it waits")
    check(client("cancel", {}, alice)[1]["was"] is True and client("current", {}, alice)[1]["waiting"] is False, "it can stop waiting")
    client("match", {"template": "duel"}, alice)
    client("match", {"template": "duel"}, bob)
    wait_for(lambda: (client("current", {}, alice)[1]["room"] or {}).get("template") == "duel", "two players get a room")
    duel = client("current", {}, alice)[1]["room"]
    check(client("current", {}, bob)[1]["room"]["id"] == duel["id"] and duel["url"] == "", "the same room for both, on this server")
    refused = join(carol, duel["id"])
    check(refused[1].get("error") == "not_invited", f"a matched room is for its players, got {refused}")
    client("match", {"template": "duel"}, carol)
    wait_for(lambda: (client("current", {}, carol)[1]["room"] or {}).get("template") == "duel", "a lone player gets a room when the wait is over", 4)
    check(client("current", {}, carol)[1]["room"]["id"] != duel["id"], "a room of its own")

    # A template can let players open rooms, they list the ones they can join
    check(client("create", {"template": "duel"}, alice)[1]["error"] == "players_cant_open", "players open rooms only when the template says so")
    duel_template = next(item for item in listing()["templates"] if item["name"] == "duel")
    check(panel("templates/save", {"templateId": duel_template["id"], "playersOpen": True})[0] == 200, "let players open rooms")
    check(client("create", {"template": "duel", "region": "Mars"}, alice)[1]["error"] == "region_not_allowed", "a player opens rooms in the regions of the game")
    status, body = client("create", {"template": "duel", "data": {"map": "docks"}}, alice)
    check(status == 201 and body["room"]["template"] == "duel", f"a player opens a room, got {status} {body}")
    opened = body["room"]["id"]
    check(opened in [room["id"] for room in client("list", {"template": "duel"}, bob)[1]["rooms"]], "others find it")
    check(duel["id"] not in [room["id"] for room in client("list", {"template": "duel"}, carol)[1]["rooms"]], "a room for others isn't listed")
    check(client("list", {"region": "Mars"}, bob)[1]["rooms"] == [], "rooms of a region")

    # The regions of the game, one server here
    regions = json.loads(call("GET", f"/api/game/rooms/regions?id={game_id}", cookie=owner)[2])
    check(regions["selected"] == [] and regions["active"] == [regions["home"]] and regions["max"] == 10, f"rooms stay in the region of the game, got {regions}")
    check(panel("regions", {"regions": ["Mars"]})[1]["error"] == "unknown_region", "a region of the network")
    check(panel("regions", {"regions": [regions["home"]]})[1]["active"] == [regions["home"]], "pick a region")
    check(panel("open", {"template": "duel", "region": "Mars"})[1]["error"] == "region_not_allowed", "the panel opens rooms in them too")

    # A fast room has a thread of its own and the last second of hit shapes, a shot looks back to where the target was
    make("range", """
local start = 0
local ticks = 0
local counted = 0
local speed = 20

local function x_at(at)
  return (at - start) * speed
end

ansekai.start(function(ctx)
  start = ansekai.room.time()
end)

ansekai.tick(function(ctx, seconds)
  ticks += 1
  local x = x_at(ansekai.room.time())
  ansekai.history.record("target", {
    body = { capsule = { vector.create(x, 0, 10), vector.create(x, 1.2, 10) }, radius = 0.4 },
    head = { sphere = vector.create(x, 1.7, 10), radius = 0.25 },
  })
  ansekai.history.record("wall", { side = { box = vector.create(0, 0, 40), size = vector.create(400, 10, 1) } })
end)

ansekai.on("message", function(ctx, player, message)
  if message.kind == "count" then
    counted = ticks
    ansekai.room.send(player, { counted = true })
  elseif message.kind == "rate" then
    ansekai.room.send(player, { ticks = ticks - counted })
  elseif message.kind == "shoot" then
    local now = ansekai.room.time()
    local at = now - message.back
    local aim = vector.create(x_at(at), message.height, 10)
    local options = message.player and { player = player } or nil
    local hit = ansekai.history.raycast(at, vector.create(aim.x, aim.y, 0), vector.create(0, 0, 1), 100, options)
    local past = ansekai.history.at(at, "target")
    ansekai.room.send(player, {
      hit = hit and hit.id, part = hit and hit.part, distance = hit and hit.distance, rewound = hit and (now - hit.at),
      pastX = past and past.body.capsule[1].x, aimX = aim.x,
      near = #ansekai.history.overlap(at, aim, 0.1, { ignore = "wall" }),
      kept = ansekai.history.newest() - ansekai.history.oldest(),
      ping = ansekai.room.ping(player),
    })
  end
end)
""", tickRate=128)

    status, body = panel("open", {"template": "range"})
    check(status == 201, f"open a fast room, got {status} {body}")
    fast_room = body["id"]
    shooter = enter(alice, fast_room)
    check(say(shooter, "hello")["status"] == 200, "the shooter is in")

    def ask(message):
        say(shooter, "message", message)
        return event(shooter, "room.message")["data"]

    # The room pings, an answer gives the player a ping in the room
    ping = event(shooter, "room.ping")
    check(isinstance(ping["time"], float) and abs(ping["time"] - time.time()) < 5 and ping["rtt"] is None, f"a ping carries the clock of the room, got {ping}")
    check(say(shooter, "pong", {"time": ping["time"] + 1})["status"] == 200, "a pong for a ping that wasn't sent is ignored")
    check(say(shooter, "pong", {"time": ping["time"]})["status"] == 200, "answer the ping")
    second = event(shooter, "room.ping")
    check(second["rtt"] is not None and 0 <= second["rtt"] < 1, f"the next ping knows the ping, got {second}")

    check(ask({"kind": "count"})["counted"], "start counting ticks")
    time.sleep(1)
    rate = ask({"kind": "rate"})["ticks"]
    check(110 <= rate <= 140, f"a room of 128 Hz keeps its rate on its own thread, got {rate} ticks in a second")

    shot = ask({"kind": "shoot", "back": 0.3, "height": 0.6})
    check(shot["hit"] == "target" and shot["part"] == "body" and abs(shot["distance"] - 9.6) < 0.05, f"a shot hits where the target was 0.3 seconds ago, got {shot}")
    check(abs(shot["pastX"] - shot["aimX"]) < 0.3 and shot["near"] == 1 and shot["kept"] >= 0.9, f"the history knows where it was, got {shot}")
    check(ask({"kind": "shoot", "back": 0.3, "height": 1.7})["part"] == "head", "the head is a part of its own")
    check(ask({"kind": "shoot", "back": 0.3, "height": 3})["hit"] == "wall", "above the target the wall is hit")
    check(ask({"kind": "shoot", "back": 0, "height": 0.6})["hit"] == "target", "a shot of now hits now")
    held = ask({"kind": "shoot", "back": 0.9, "height": 0.6, "player": True})
    check(held["hit"] == "wall" and held["rewound"] < 0.4 and held["ping"] is not None, f"a player can't look back further than its ping allows, got {held}")
    shooter.socket.close()
    check(panel("close", {"roomId": fast_room})[0] == 200, "the fast room ends and its thread with it")

    # A 2D game: circles and rects, a shot on the plane doesn't care about z even when it drifts
    make("arcade", """
local start = 0

local function x_at(at)
  return (at - start) * 10
end

ansekai.start(function(ctx)
  start = ansekai.room.time()
end)

ansekai.tick(function(ctx, seconds)
  ansekai.history.record("blob", { body = { circle = vector.create(x_at(ansekai.room.time()), 5), radius = 1 } })
  ansekai.history.record("wall", { side = { rect = { x = 0, y = 20 }, size = { x = 400, y = 2 } } })
end)

ansekai.on("message", function(ctx, player, message)
  local at = ansekai.room.time() - message.back
  local x = x_at(at)
  local hit = ansekai.history.raycast2d(at, vector.create(x, 0, 3.5), vector.create(0, 1, -2), 100)
  local up = ansekai.history.raycast2d(at, { x = x + 3, y = 0 }, { x = 0, y = 1 })
  local past = ansekai.history.at(at)
  local ok, problem = pcall(ansekai.history.record, "bad", { side = { rect = vector.create(0, 0) } })
  ansekai.room.send(player, {
    hit = hit and hit.id, distance = hit and hit.distance, z = hit and hit.point.z,
    up = up and up.id, upDistance = up and up.distance,
    near = #ansekai.history.overlap2d(at, { x = x, y = 6.5 }, 0.6, { ignore = "wall" }),
    circle = past.blob.body.circle ~= nil and past.blob.body.sphere == nil, width = past.wall.side.size.x, depth = past.wall.side.size.z,
    problem = not ok and tostring(problem) or nil,
  })
end)
""", tickRate=16)

    status, body = panel("open", {"template": "arcade"})
    check(status == 201, f"open a 2D room, got {status} {body}")
    arcade = body["id"]
    player2d = enter(alice, arcade)
    check(say(player2d, "hello")["status"] == 200, "the 2D player is in")
    time.sleep(0.5)
    say(player2d, "message", {"back": 0.25})
    flat = event(player2d, "room.message")["data"]
    check(flat["hit"] == "blob" and abs(flat["distance"] - 4) < 0.1 and flat["z"] == 0, f"a 2D shot hits the circle where it was, z left out, got {flat}")
    check(flat["up"] == "wall" and abs(flat["upDistance"] - 19) < 0.05, f"beside it the rect of the wall, got {flat}")
    check(flat["near"] == 1 and flat["circle"] and flat["width"] == 400 and flat["depth"] == 0, f"overlap2d and at speak 2D, got {flat}")
    check("rect side needs a size" in (flat["problem"] or ""), f"a rect without a size is told, got {flat}")
    player2d.socket.close()
    check(panel("close", {"roomId": arcade})[0] == 200, "the 2D room ends")

    # A value of the state that holds the same table many times, or goes deep, is refused on the way and not after
    make("hostile", """
local function doubled()
  local value = {}
  for i = 1, 30 do value = { value, value } end
  return value
end

local function deep(inner)
  for i = 1, 31 do inner = { inner = inner } end
  return inner
end

local tries = {
  doubled = function() ansekai.room.state.set("doubled", doubled()) end,
  same = function()
    local same, text = {}, string.rep("x", 100000)
    for i = 1, 200 do same[i] = text end
    ansekai.room.state.set("same", same)
  end,
  send = function(player) ansekai.room.send(player, doubled()) end,
  deep = function() ansekai.room.state.set("deep", deep({ last = true })) end,
  list = function()
    local list = { 1 }
    for i = 1, 31 do list = { list } end
    ansekai.room.state.set("list", list)
  end,
}

ansekai.on("message", function(ctx, player, message)
  local ok, problem = pcall(tries[message.kind], player)
  ansekai.room.send(player, { ok = ok, problem = tostring(problem) })
end)
""", tickRate=16)

    status, body = panel("open", {"template": "hostile"})
    check(status == 201, f"open a room for hostile state, got {status} {body}")
    hostile = body["id"]
    target = enter(alice, hostile)
    check(say(target, "hello")["status"] == 200, "a player is in")

    def attempt(kind):
        started = time.time()
        say(target, "message", {"kind": kind})
        reply = event(target, "room.message")["data"]
        check(time.time() - started < 1, f"{kind} is answered at once, logs {listing()['logs'][:2]}")
        return reply

    for kind, why in (("doubled", "KB at most"), ("same", "KB at most"), ("send", "too big")):
        reply = attempt(kind)
        check(not reply["ok"] and why in reply["problem"], f"a value too big is refused on the way: {kind}, got {reply}")

    for kind in ("deep", "list"):
        reply = attempt(kind)
        check(reply["ok"], f"a value 32 tables deep is fine: {kind}, got {reply}")
    target.socket.close()
    check(panel("close", {"roomId": hostile})[0] == 200, "the hostile room ends")

    # The state of a room goes to its players, each one gets only what changed, in JSON or in the binary format
    make("board", """
ansekai.on("join", function(ctx, player)
  ansekai.room.state.set("players/" .. player, { hp = 100, at = vector.create(1, 2, 3) })
end)

ansekai.on("message", function(ctx, player, message)
  local key = "players/" .. player
  if message.kind == "hit" then
    local me = ansekai.room.state.get(key)
    me.hp -= message.damage
    ansekai.room.state.set(key, me)
  elseif message.kind == "echo" then
    ansekai.room.send(player, { got = message.value, keys = ansekai.room.state.keys("players/"), at = ansekai.room.state.get(key).at.y })
  end
end)

ansekai.tick(function(ctx, seconds)
  ansekai.room.state.set("round", 1)
end)
""", tickRate=16)

    status, body = panel("open", {"template": "board"})
    check(status == 201, f"open a room with state, got {status} {body}")
    board = body["id"]
    viewer = enter(alice, board)
    check(say(viewer, "hello")["status"] == 200, "a player of JSON is in")
    first = event(viewer, "room.state")
    check(first["full"] and first["set"][f"players/{alice_id}"] == {"hp": 100, "at": {"x": 1, "y": 2, "z": 3}} and first["set"]["round"] == 1, f"the whole state comes first, got {first}")
    say(viewer, "message", {"kind": "hit", "damage": 30})
    change = event(viewer, "room.state")
    check(not change["full"] and change["set"] == {f"players/{alice_id}": {"hp": 70, "at": {"x": 1, "y": 2, "z": 3}}} and change["seq"] > first["seq"], f"then only what changed, got {change}")

    binary = enter(bob, board)
    calls = iter(range(1, 1000))

    def packet(kind, *parts):
        return bytes([kind]) + b"".join(parts)

    def call_binary(kind, data=None):
        number = next(calls)
        binary.socket.sendall(binary.frame(2, packet(0x81, wire_varint(number), wire_text(kind), wire_value(data))))

        while True:
            opcode, payload = binary.read_frame()

            if opcode == 2 and payload[0] == 0x91:
                index, (got, status, reply) = 1, (None, None, None)
                got, index = wire_read_varint(payload, index)
                status, index = wire_read_varint(payload, index)
                reply, index = wire_read(payload, index)

                if got == number:
                    return status, reply
            elif opcode == 2:
                binary.events.append(payload)

    def next_binary(kind):
        ending = time.time() + 5

        while time.time() < ending:
            payload = binary.events.pop(0) if binary.events else binary.read_frame()[1]

            if payload and payload[0] == kind:
                return payload

        check(False, f"no binary packet {kind:#x}")

    names = {}

    def read_state(payload):
        index = 1
        seq, index = wire_read_varint(payload, index)
        full = payload[index]
        index += 9
        count, index = wire_read_varint(payload, index)
        defined = []

        for _ in range(count):
            number, index = wire_read_varint(payload, index)
            name, index = wire_read_text(payload, index)
            names[number] = name
            defined.append(name)

        count, index = wire_read_varint(payload, index)
        changes = {}

        for _ in range(count):
            number, index = wire_read_varint(payload, index)
            changes[names[number]], index = wire_read(payload, index)

        count, index = wire_read_varint(payload, index)
        check(index + count <= len(payload), "a state packet is whole")
        return seq, full, defined, changes

    status, reply = call_binary("hello")
    check(status == 200 and sorted(reply["players"]) == sorted([alice_id, bob_id]), f"a binary player says hello, got {status} {reply}")
    seq, full, defined, changes = read_state(next_binary(0x93))
    check(full == 1 and changes[f"players/{bob_id}"] == {"hp": 100, "at": {"x": 1, "y": 2, "z": 3}} and changes[f"players/{alice_id}"]["hp"] == 70 and changes["round"] == 1,
          f"the binary player gets the whole state with names, got {changes}")
    binary.socket.sendall(binary.frame(2, packet(0x82, wire_value({"kind": "hit", "damage": 5}))))
    seq, full, defined, changes = read_state(next_binary(0x93))
    check(full == 0 and defined == [] and changes == {f"players/{bob_id}": {"hp": 95, "at": {"x": 1, "y": 2, "z": 3}}}, f"an input without a reply, then only the change by number, got {defined} {changes}")
    binary.socket.sendall(binary.frame(2, packet(0x83, wire_varint(seq))))

    call_binary("message", {"kind": "echo", "value": WireVector(4, 5, 6)})
    echoed = next_binary(0x92)
    name, index = wire_read_text(echoed, 1)
    data, _ = wire_read(echoed, index)
    check(name == "room.message" and data["got"] == {"x": 4, "y": 5, "z": 6} and data["at"] == 2 and sorted(data["keys"]) == sorted([f"players/{alice_id}", f"players/{bob_id}"]),
          f"a vector travels both ways, got {name} {data}")

    ping = next_binary(0x94)
    sent = struct.unpack("<d", ping[1:9])[0]
    check(abs(sent - time.time()) < 5, "a binary ping has the clock of the room")
    binary.socket.sendall(binary.frame(2, packet(0x84, struct.pack("<d", sent))))
    rtt = struct.unpack("<d", next_binary(0x94)[9:17])[0]
    check(0 <= rtt < 1, f"a binary pong gives a ping, got {rtt}")
    viewer.socket.close()
    binary.socket.close()

    # The Web SDK in the same room, it needs Node and a built SDK
    script = os.path.join(os.path.dirname(os.path.abspath(__file__)), "sdk_room.mjs")
    built = os.path.join(os.path.dirname(script), "..", "..", "..", "SDKs", "web", "dist", "index.js")

    if shutil.which("node") and os.path.exists(built):
        board_source = json.loads(call("GET", f"/api/game/room-template?id={game_id}&templateId={next(item['id'] for item in listing()['templates'] if item['name'] == 'board')}", cookie=owner)[2])["template"]["source"]
        make("board_tcp", board_source, tickRate=16, connection={"mode": "tcp"})
        over_tcp = panel("open", {"template": "board_tcp"})[1]["id"]

        # The keys of TCP come over TLS, the certificate of the test is made for this run only
        for room_id, base, format in ((board, BASE, "binary"), (board, BASE, "json"), (over_tcp, SECURE_BASE, "binary")):
            run = subprocess.run(["node", script, base, key["X-Ansekai-Key"], "room.carol@example.com", room_id, format], capture_output=True, text=True, timeout=30,
                                 env={**os.environ, "NODE_TLS_REJECT_UNAUTHORIZED": "0"})
            check(run.returncode == 0, f"the SDK plays in {format}, got {run.stderr[-500:]}")
            seen = json.loads(run.stdout.strip().splitlines()[-1])
            check(seen["protocol"] == ("tcp" if room_id == over_tcp else "websocket"), f"the SDK takes the connection of the template, got {seen['protocol']}")
            check(seen["format"] == format and seen["first"]["hp"] == 100 and seen["first"]["at"] == {"x": 1, "y": 2, "z": 3} and seen["hit"]["hp"] == 90, f"the SDK keeps the state in {format}, got {seen}")
            check(seen["echo"]["got"] == {"x": 7, "y": 8, "z": 9} and seen["round"] == 1 and 0 <= seen["ping"] < 1 and abs(seen["clock"]) < 1, f"the SDK talks to the room in {format}, got {seen}")

        check(panel("close", {"roomId": over_tcp})[0] == 200, "close the room over TCP")
    else:
        print("skipped the SDK in a room: no node or no SDKs/web/dist")

    check(panel("close", {"roomId": board})[0] == 200, "close the room with state")

    check(any(line["template"] == "arena" for line in listing()["logs"]), "rooms keep logs")
    usage = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])
    check(usage is not None, "usage still reads")



def test_room_fairness():
    # A free game opens four rooms whose messages each take most of their budget and floods them: the rooms of another game on the server still tick
    def game(email, name, plan=None):
        owner = new_account(email)

        if plan:
            check(give_plan(owner, plan) == 200, f"plan for {name}")

        game_id = json.loads(create_game(owner, name)[2])["game"]["id"]
        key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
        check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, f"players of {name}")
        return owner, game_id, key

    def make(owner, game_id, name, source, **settings):
        status, _, text = call("POST", "/api/game/rooms/templates/create", {"gameId": game_id, "name": name, "source": source, **settings}, cookie=owner)
        check(status == 201, f"create {name}, got {status} {text}")
        template = json.loads(text)["id"]
        check(call("POST", "/api/game/rooms/templates/publish", {"gameId": game_id, "templateId": template}, cookie=owner)[0] == 200, f"publish {name}")

    def open_room(owner, game_id, template):
        status, _, text = call("POST", "/api/game/rooms/open", {"gameId": game_id, "template": template}, cookie=owner)
        check(status == 201, f"open {template}, got {status} {text}")
        return json.loads(text)["id"]

    hog_owner, hog_game, hog_key = game("hog.owner@example.com", "Hog Game")
    make(hog_owner, hog_game, "hog", """
ansekai.on("message", function(ctx, player, message)
  local started = os.clock()
  while os.clock() - started < 0.018 do end
end)
""", tickRate=8, maxPlayers=4)

    calm_owner, calm_game, calm_key = game("calm.owner@example.com", "Calm Game", "live")
    make(calm_owner, calm_game, "calm", """
ansekai.tick(function(ctx, seconds)
  ansekai.realtime.set("calm/ticks", ctx.tick)
end)
""", tickRate=16, maxPlayers=4)

    calm_room = open_room(calm_owner, calm_game, "calm")

    def ticks():
        status, _, text = call("POST", "/api/realtime/get", {"path": "calm/ticks"}, extra=calm_key)
        return json.loads(text)["node"]["value"] if status == 200 else 0

    ending = time.time() + 5

    while time.time() < ending and ticks() < 8:
        time.sleep(0.1)

    check(ticks() >= 8, "the calm room ticks")

    sockets = []

    for index in range(4):
        room = open_room(hog_owner, hog_game, "hog")
        session = json.loads(call("POST", "/api/players/register", {"email": f"hog{index}@example.com", "password": "a good password"}, extra=hog_key)[2])
        player = {**hog_key, "Authorization": f"Bearer {session['token']}"}
        status, _, text = call("POST", "/api/rooms/join", {"room": room}, extra=player)
        check(status == 200, f"join a hog room, got {status} {text}")
        sock = Socket(None, ticket=json.loads(text)["ticket"])
        check(sock.status == 101, "the socket of a hog room opens")
        sock.socket.sendall(sock.frame(1, json.dumps({"id": 1, "type": "hello"}).encode()))
        sockets.append(sock)

    time.sleep(0.5)

    # A thousand messages in each, 18 ms each: sent at once, nobody waits for the answers
    for sock in sockets:
        sock.socket.sendall(b"".join(sock.frame(1, json.dumps({"id": 100 + index, "type": "message", "data": {"n": index}}).encode()) for index in range(1000)))

    time.sleep(0.5)
    before = ticks()
    time.sleep(3)
    after = ticks()

    for sock in sockets:
        sock.socket.close()

    check(after - before >= 30, f"the calm room keeps ticking while the hog rooms are flooded, {after - before} ticks in 3 seconds at 16 a second")

    # Rooms whose every tick takes most of its time: together they pass what the plan gives the game, so their ticks come late and the log says why
    make(hog_owner, hog_game, "slow", """
ansekai.on("join", function(ctx, player) end)
ansekai.tick(function(ctx, seconds)
  local started = os.clock()
  while os.clock() - started < 0.04 do end
  -- A key that isn't text for the clients is an error of the code, the room goes on
  local fine = pcall(ansekai.room.state.set, "\\xff", 1)
  if fine then ansekai.log("a broken key went in") end
end)
""", tickRate=8, maxPlayers=4)

    for room in json.loads(call("GET", f"/api/game/rooms?id={hog_game}", cookie=hog_owner)[2])["open"]:
        call("POST", "/api/game/rooms/close", {"gameId": hog_game, "roomId": room["id"]}, cookie=hog_owner)

    ending = time.time() + 10

    while time.time() < ending and main_sql(f"SELECT count(*) FROM rooms WHERE game_id = '{hog_game}' AND open") != "0":
        time.sleep(0.2)

    slow = [open_room(hog_owner, hog_game, "slow") for _ in range(5)]
    time.sleep(1)
    before = ticks()
    started = time.time()
    time.sleep(3)
    after = ticks()
    passed = time.time() - started
    check(after - before >= 30, f"the calm room keeps ticking next to slow ones, {after - before} ticks in 3 seconds at 16 a second")
    answer = json.loads(call("GET", f"/api/game/rooms?id={hog_game}", cookie=hog_owner)[2])
    messages = [line["message"] for line in answer["logs"]]
    check(any("more time than the plan" in message for message in messages), f"the log says that the slow rooms take too much, got {messages[:5]}")
    check(not any("broken key" in message for message in messages), "a key of the state is UTF-8")
    check({room["id"] for room in answer["open"]} >= set(slow), f"the slow rooms are still open after {passed:.0f} s, got {answer['open']}")


def test_fps_example():
    """The FPS of the examples of the Web SDK: its arena and its profile are Kumi graphs, two players in Node walk, shoot and die."""
    example = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "SDKs", "web", "examples", "fps")
    script = os.path.join(os.path.dirname(os.path.abspath(__file__)), "sdk_fps.mjs")
    built = os.path.join(example, "..", "..", "dist", "index.js")

    if not shutil.which("node") or not os.path.exists(built):
        print("skipped the FPS example: no node or no SDKs/web/dist")
        return

    def read(name):
        with open(os.path.join(example, name)) as file:
            return file.read()

    owner = new_account("fps.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for the arena")
    game_id = json.loads(create_game(owner, "Ridgeline Arena")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]

    def panel(path, body):
        status, _, text = call("POST", f"/api/game/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "guest", "enabled": True}, cookie=owner)[0] == 200, "guests play")
    check(panel("data/rules", {"defaultAccess": "private", "keys": {"kills": "server", "deaths": "server", "wins": "server"}})[0] == 200, "only the arena counts")

    status, template = panel("rooms/templates/create", {"name": "arena", "source": read("arena.luau"), "graph": json.loads(read("arena.kumi.json")), "tickRate": 32, "maxPlayers": 12,
                                                        "emptyClose": 60, "lifetime": 3600, "playersOpen": True})
    check(status == 201, f"the arena is a template, got {status} {template}")
    status, published = panel("rooms/templates/publish", {"templateId": template["id"]})
    check(status == 200, f"publish the arena, got {status} {published}")

    status, plugin = panel("plugins/create", {"name": "profile", "source": read("profile.luau"), "graph": json.loads(read("profile.kumi.json"))})
    check(status == 201, f"the profile is a plugin, got {status} {plugin}")
    check(panel("plugins/publish", {"pluginId": plugin["id"]})[0] == 200, "publish the profile")

    page = call("GET", "/api/docs/page?slug=kumi")[2]
    check("(lag-compensation)" in page and "Get damage" in page, "the page of Kumi names lag compensation and the variables of a branch")

    run = subprocess.run(["node", script, BASE, game_key], capture_output=True, text=True, timeout=120)
    logs = json.loads(call("GET", f"/api/game/rooms?id={game_id}", cookie=owner)[2]).get("logs", [])
    check(run.returncode == 0 and run.stdout.strip().endswith("ok"), f"two players play the arena, got {(run.stdout + run.stderr)[-1500:]}, logs of the arena {logs[-5:]}")


def test_cubes_example():
    """Cube Party, the room of the Godot demo: a Kumi graph where the first cube on a gem gets the point."""
    demo = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "SDKs", "godot", "demo")
    script = os.path.join(os.path.dirname(os.path.abspath(__file__)), "sdk_cubes.mjs")

    if not shutil.which("node") or not os.path.exists(os.path.join(demo, "..", "..", "web", "dist", "index.js")):
        print("skipped Cube Party: no node or no SDKs/web/dist")
        return

    owner = new_account("cubes.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for 16 ticks")
    game_id = json.loads(create_game(owner, "Cube Party")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "guest", "enabled": True}, cookie=owner)[0] == 200, "guests play")

    with open(os.path.join(demo, "cubes.luau")) as code, open(os.path.join(demo, "cubes.kumi.json")) as graph:
        body = {"gameId": game_id, "name": "cubes", "source": code.read(), "graph": json.load(graph), "tickRate": 16, "maxPlayers": 16, "emptyClose": 60, "playersOpen": True}

    status, _, text = call("POST", "/api/game/rooms/templates/create", body, cookie=owner)
    check(status == 201, f"Cube Party is a template, got {status} {text}")
    check(call("POST", "/api/game/rooms/templates/publish", {"gameId": game_id, "templateId": json.loads(text)["id"]}, cookie=owner)[0] == 200, "publish it")

    run = subprocess.run(["node", script, BASE, game_key], capture_output=True, text=True, timeout=120)
    check(run.returncode == 0 and run.stdout.strip().endswith("ok"), f"two cubes play, got {(run.stdout + run.stderr)[-1500:]}")


def test_webtransport():
    try:
        import asyncio
        from aioquic.asyncio import connect
        from aioquic.asyncio.protocol import QuicConnectionProtocol
        from aioquic.h3.connection import H3_ALPN, H3Connection
        from aioquic.h3.events import DatagramReceived, HeadersReceived, WebTransportStreamDataReceived
        from aioquic.quic.configuration import QuicConfiguration
        from aioquic.quic.events import ConnectionTerminated
    except ImportError:
        print("skipped WebTransport: no aioquic")
        return

    owner = new_account("wt.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for WebTransport")
    game_id = json.loads(create_game(owner, "Browser Rooms")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for WebTransport")
    session = json.loads(call("POST", "/api/players/register", {"email": "wt.player@example.com", "password": "a good password"}, extra=key)[2])
    player = {**key, "Authorization": f"Bearer {session['token']}"}
    player_id = session["player"]["id"]

    def panel(path, body):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    status, created = panel("templates/create", {"name": "browser", "tickRate": 16, "connection": {"mode": "webtransport"}, "source": """
ansekai.on("join", function(ctx, player)
  ansekai.room.state.set("players/" .. player, { hp = 100 })
end)

ansekai.on("message", function(ctx, player, message)
  local me = ansekai.room.state.get("players/" .. player)
  me.hp -= message.damage
  ansekai.room.state.set("players/" .. player, me)
end)
"""})
    check(status == 201, f"a template of WebTransport, got {status} {created}")
    check(panel("templates/publish", {"templateId": created["id"]})[0] == 200, "publish it")
    room = panel("open", {"template": "browser"})[1]["id"]

    def join():
        status, _, text = call("POST", "/api/rooms/join", {"room": room}, extra=player)
        check(status == 200, f"join for WebTransport, got {status} {text}")
        return json.loads(text)

    entry = join()
    check(entry["room"]["connection"]["mode"] == "webtransport" and entry["webtransport"]["port"] == TLS_PORT, f"the join tells where WebTransport is, got {entry}")
    check(re.fullmatch(r"[0-9a-f]{64}", entry["webtransport"]["certificateHash"] or ""), "a certificate a browser can pin gives its hash")

    class Client(QuicConnectionProtocol):
        def __init__(self, *args, **kwargs):
            super().__init__(*args, **kwargs)
            self.h3 = H3Connection(self._quic, enable_webtransport=True)
            self.status = asyncio.get_event_loop().create_future()
            self.stream_bytes = b""
            self.datagrams = asyncio.Queue()
            self.packets = asyncio.Queue()
            self.closed = asyncio.get_event_loop().create_future()

        def quic_event_received(self, event):
            if isinstance(event, ConnectionTerminated) and not self.closed.done():
                self.closed.set_result(True)

            for item in self.h3.handle_event(event):
                if isinstance(item, HeadersReceived) and not self.status.done():
                    self.status.set_result(dict(item.headers).get(b":status"))
                elif isinstance(item, WebTransportStreamDataReceived):
                    self.stream_bytes += item.data

                    while True:
                        try:
                            size, index = wire_quic_varint(self.stream_bytes, 0)
                        except IndexError:
                            break

                        if len(self.stream_bytes) < index + size:
                            break

                        self.packets.put_nowait(self.stream_bytes[index:index + size])
                        self.stream_bytes = self.stream_bytes[index + size:]
                elif isinstance(item, DatagramReceived):
                    self.datagrams.put_nowait(item.data)

        def open_session(self, ticket):
            self.session = self._quic.get_next_available_stream_id()
            self.h3.send_headers(self.session, [(b":method", b"CONNECT"), (b":protocol", b"webtransport"), (b":scheme", b"https"),
                                                (b":authority", f"127.0.0.1:{TLS_PORT}".encode()), (b":path", f"/api/rooms/webtransport?ticket={ticket}".encode())])
            self.transmit()

        def send_stream(self, packet):
            if not hasattr(self, "stream"):
                self.stream = self.h3.create_webtransport_stream(self.session)

            self._quic.send_stream_data(self.stream, wire_quic_varint_bytes(len(packet)) + packet)
            self.transmit()

        def send_datagram(self, packet):
            self.h3.send_datagram(self.session, packet)
            self.transmit()

    async def play():
        configuration = QuicConfiguration(is_client=True, alpn_protocols=H3_ALPN, verify_mode=ssl.CERT_NONE, max_datagram_frame_size=65536)

        async with connect("127.0.0.1", TLS_PORT, configuration=configuration, create_protocol=Client) as stranger:
            stranger.open_session("nothing")
            check(await asyncio.wait_for(stranger.status, 5) == b"401", "a session needs a ticket")

        async with connect("127.0.0.1", TLS_PORT, configuration=configuration, create_protocol=Client) as client:
            client.open_session(entry["ticket"])
            check(await asyncio.wait_for(client.status, 5) == b"200", "a session opens with the ticket of the join")

            client.send_stream(bytes([0x81]) + wire_varint(1) + wire_text("hello") + wire_value(None))
            reply = await asyncio.wait_for(client.packets.get(), 5)
            number, index = wire_read_varint(reply, 1)
            status, index = wire_read_varint(reply, index)
            body, _ = wire_read(reply, index)
            check(reply[0] == 0x91 and number == 1 and status == 200 and body["players"] == [player_id], f"hello goes on the stream, got {reply[:40]}")

            async def next_datagram(kind):
                while True:
                    packet = await asyncio.wait_for(client.datagrams.get(), 5)

                    if packet[0] == kind:
                        return packet

            def read_state(packet):
                index = 1
                seq, index = wire_read_varint(packet, index)
                full = packet[index]
                index += 9
                count, index = wire_read_varint(packet, index)
                names = {}

                for _ in range(count):
                    number, index = wire_read_varint(packet, index)
                    names[number], index = wire_read_text(packet, index)

                count, index = wire_read_varint(packet, index)
                changes = {}

                for _ in range(count):
                    number, index = wire_read_varint(packet, index)
                    changes[names.get(number, number)], index = wire_read(packet, index)

                return seq, full, names, changes

            seq, full, names, changes = read_state(await next_datagram(0x93))
            check(full == 1 and changes == {f"players/{player_id}": {"hp": 100}}, f"the state comes as a datagram, got {changes}")

            # Without an ack the next state still names the key, a datagram may have been lost
            client.send_datagram(bytes([0x82]) + wire_value({"damage": 10}))
            seq, full, names, changes = read_state(await next_datagram(0x93))
            check(changes == {f"players/{player_id}": {"hp": 90}} and names, f"an input as a datagram, the change comes with its key again, got {names} {changes}")

            client.send_datagram(bytes([0x83]) + wire_varint(seq))
            await asyncio.sleep(0.3)
            client.send_datagram(bytes([0x82]) + wire_value({"damage": 5}))
            seq, full, names, changes = read_state(await next_datagram(0x93))
            check(not names and list(changes.values()) == [{"hp": 85}], f"after the ack only the number of the key, got {names} {changes}")

            ping = await next_datagram(0x94)
            client.send_datagram(bytes([0x84]) + ping[1:9])
            rtt = struct.unpack("<d", (await next_datagram(0x94))[9:17])[0]
            check(0 <= rtt < 1, f"a ping over datagrams, got {rtt}")

            # The player closes its session and keeps the connection, like a page with another session on it: the room hears that at once
            check(join()["room"]["players"] == 1, "the player is in the room")
            client._quic.send_stream_data(client.session, b"", end_stream=True)
            client.transmit()
            await asyncio.sleep(1.5)
            check(join()["room"]["players"] == 0 and not client.closed.done(), "it left, and its connection is still there")

            # Another session on the same connection, with a stream of its own
            client.status = asyncio.get_event_loop().create_future()
            client.stream_bytes = b""
            del client.stream
            client.open_session(join()["ticket"])
            check(await asyncio.wait_for(client.status, 5) == b"200", "another session on the connection")
            client.send_stream(bytes([0x81]) + wire_varint(1) + wire_text("hello") + wire_value(None))

            while (await asyncio.wait_for(client.packets.get(), 5))[0] != 0x91:
                pass

            check(join()["room"]["players"] == 1, "the player is back")
            check(panel("close", {"roomId": room})[0] == 200, "close the room of the session")
            ending = await asyncio.wait_for(client.packets.get(), 5)
            name, index = wire_read_text(ending, 1)
            check(ending[0] == 0x92 and name == "room.closed", f"the player hears the end on the stream, got {ending[:30]}")
            await asyncio.wait_for(client.closed, 5)

        # The modules take WebTransport too: the key in the address and the same JSON calls as on the WebSocket
        def module_session(client, key_value):
            client.session = client._quic.get_next_available_stream_id()
            client.h3.send_headers(client.session, [(b":method", b"CONNECT"), (b":protocol", b"webtransport"), (b":scheme", b"https"),
                                                    (b":authority", f"127.0.0.1:{TLS_PORT}".encode()),
                                                    (b":path", f"/api/webtransport?key={key_value}&module=realtime".encode())])
            client.transmit()

        async with connect("127.0.0.1", TLS_PORT, configuration=configuration, create_protocol=Client) as stranger:
            module_session(stranger, "wrong")
            check(await asyncio.wait_for(stranger.status, 5) == b"401", "the modules need the key of the game")

        async with connect("127.0.0.1", TLS_PORT, configuration=configuration, create_protocol=Client) as client:
            module_session(client, key["X-Ansekai-Key"])
            check(await asyncio.wait_for(client.status, 5) == b"200", "a session for the modules")

            for number in (1, 2):
                client.send_stream(json.dumps({"id": number, "method": "realtime.get", "params": {"path": "nothing/here"}}).encode())

            answers = [json.loads(await asyncio.wait_for(client.packets.get(), 5)) for _ in range(2)]
            check([answer["id"] for answer in answers] == [1, 2] and all(answer["reply"]["body"].get("error") == "path_not_found" for answer in answers),
                  f"calls of the modules go one after another and come back in order, got {answers}")
            check("protocol" not in answers[0]["reply"], f"WebTransport is the connection the module asked for, got {answers[0]}")

    check(call("POST", "/api/game/module", {"gameId": game_id, "module": "realtime", "mode": "webtransport", "delivery": "reliable", "encryption": "chacha20_poly1305",
                                            "keyExchange": "tls"}, cookie=owner)[0] == 200, "a module asks for WebTransport")
    asyncio.run(play())

    # A real browser with the Web SDK, it needs Chromium in ANSEKAI_E2E_CHROMIUM and playwright-core in NODE_PATH
    chrome = os.environ.get("ANSEKAI_E2E_CHROMIUM")
    script = os.path.join(os.path.dirname(os.path.abspath(__file__)), "webtransport_browser.cjs")

    if not chrome or not shutil.which("node"):
        print("skipped WebTransport in a browser: no ANSEKAI_E2E_CHROMIUM")
        return

    browser_room = panel("open", {"template": "browser"})[1]["id"]
    run = subprocess.run(["node", script, chrome, BASE, key["X-Ansekai-Key"], "wt.player@example.com", browser_room], capture_output=True, text=True, timeout=60)
    check(run.returncode == 0, f"the browser joins over WebTransport, got {run.stderr[-800:]}")
    seen = json.loads(run.stdout.strip().splitlines()[-1])
    check(seen["protocol"] == "webtransport" and seen["first"] == {"hp": 100} and seen["hit"] == {"hp": 90}, f"the browser keeps the state over WebTransport, got {seen}")
    check(0 <= seen["ping"] < 1 and abs(seen["clock"]) < 1, f"the browser knows the clock of the room, got {seen}")
    check(seen["modules"] == "webtransport" and seen["node"] is None, f"the modules of the browser move to WebTransport, got {seen}")
    check(panel("close", {"roomId": browser_room})[0] == 200, "close the room of the browser")


def test_limit_races():
    # Limits hold when many requests come at once: counting and adding is one step
    owner = new_account("race.owner@example.com")
    game_id = json.loads(create_game(owner, "Race Game")[2])["game"]["id"]

    def at_once(count, path, body_of):
        with ThreadPoolExecutor(count) as pool:
            return list(pool.map(lambda index: call("POST", path, {"gameId": game_id, **body_of(index)}, cookie=owner)[0], range(count)))

    template = json.loads(call("POST", "/api/game/rooms/templates/create", {"gameId": game_id, "name": "duel", "source": "", "tickRate": 1}, cookie=owner)[2])["id"]
    check(call("POST", "/api/game/rooms/templates/publish", {"gameId": game_id, "templateId": template}, cookie=owner)[0] == 200, "a template")
    opened = at_once(24, "/api/game/rooms/open", lambda index: {"template": "duel"})
    limit = 5
    check(opened.count(201) == limit and main_sql(f"SELECT count(*) FROM rooms WHERE game_id = '{game_id}' AND open") == str(limit), f"a Solo game has {limit} rooms, got {sorted(opened)}")

    main_sql(f"INSERT INTO room_templates (game_id, name, source) SELECT '{game_id}', 'filler' || n, '' FROM generate_series(1, 46) n")
    made = at_once(16, "/api/game/rooms/templates/create", lambda index: {"name": f"late{index}", "source": ""})
    check(made.count(201) == 3 and main_sql(f"SELECT count(*) FROM room_templates WHERE game_id = '{game_id}'") == "50", f"50 templates, got {sorted(made)}")

    main_sql(f"INSERT INTO plugins (game_id, name, source) SELECT '{game_id}', 'filler' || n, '' FROM generate_series(1, 47) n")
    made = at_once(16, "/api/game/plugins/create", lambda index: {"name": f"late{index}", "source": ""})
    check(made.count(201) == 3, f"50 plugins, got {sorted(made)}")

    main_sql(f"INSERT INTO loops (game_id, name, source) SELECT '{game_id}', 'filler' || n, '' FROM generate_series(1, 47) n")
    made = at_once(16, "/api/game/loops/create", lambda index: {"name": f"late{index}", "source": ""})
    check(made.count(201) == 3, f"50 loops, got {sorted(made)}")

    made = at_once(30, "/api/deploy-keys/create", lambda index: {"name": f"key{index}", "scopes": ["read"]})
    check(made.count(201) == 20, f"20 deploy keys, got {sorted(made)}")


class RawLink:
    """A player on UDP or TCP whose packets can get lost on the way: it says which number a message has, sends it when it wants and hears what comes."""

    def __init__(self, link):
        self.link = link
        self.answers = {}
        self.events = []
        self.link.unseal = self.unseal
        link.socket.settimeout(0.05)

    def unseal(self, packet):
        message = self.link.aead.decrypt(b"\x01" + b"\x00" * 3 + packet[17:25], packet[25:], packet[:25])

        if message[0] == 2:
            self.answers.setdefault(struct.unpack(">I", message[1:5])[0], []).append(message[5:])
        elif message[0] == 3:
            event = json.loads(message[5:])

            # A room lets go of a player that answers no ping
            if event["event"] == "room.ping":
                self.link.message += 1
                self.send(self.link.message, {"method": "pong", "params": {"data": {"time": event["time"]}}})
            else:
                self.events.append(event)

        return 0, None

    def number(self):
        self.link.message += 1
        return self.link.message

    def send(self, number, body):
        text = body if isinstance(body, bytes) else json.dumps(body).encode()
        self.link.counter += 1
        header = bytes([1]) + self.link.id + struct.pack(">Q", self.link.counter)
        nonce = b"\x00" * 4 + struct.pack(">Q", self.link.counter)
        self.link.send(header + self.link.aead.encrypt(nonce, bytes([1]) + struct.pack(">I", number) + text, header))

    def hear(self, seconds, until=lambda: False):
        ending = time.monotonic() + seconds

        while time.monotonic() < ending and not until():
            try:
                self.link.receive()
            except TimeoutError:
                continue

        return until()

    def ask(self, number, body, seconds=5, every=0.25):
        """Like an SDK asks: over UDP the same message goes again until its answer comes. How long that took, nothing when none came."""
        started = time.monotonic()

        while time.monotonic() - started < seconds:
            if number not in self.answers:
                self.send(number, body)

            if self.hear(every if isinstance(self.link, UdpLink) else seconds, lambda: number in self.answers):
                return time.monotonic() - started

        return None


def test_lost_messages():
    # Moves, inputs and pongs of a player are sent once. One that gets lost on UDP, or that the SDK drops itself on a slow TCP connection, holds up nothing: the ones
    # after it arrive, calls keep their order and run once
    owner = new_account("lost.messages@example.com")
    game = json.loads(create_game(owner, "Lost Messages")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game)["apiKey"]}

    def panel(route, body):
        status, _, text = call("POST", f"/api/game/{route}", {"gameId": game, **body}, cookie=owner)
        check(status in (200, 201), f"{route}, got {status} {text}")
        return json.loads(text) if text else {}

    panel("auth-method", {"method": "email_password", "enabled": True})
    source = "ansekai.on('message', function(ctx, player, message) ansekai.room.send(player, { heard = message }) end)"
    joined = iter(range(100))

    def enter(mode):
        name = f"lost_{mode}_{next(joined)}"
        template = panel("rooms/templates/create", {"name": name, "source": source, "tickRate": 8, "connection": {"mode": mode}})["id"]
        panel("rooms/templates/publish", {"templateId": template})
        room = panel("rooms/open", {"template": name})["id"]
        session = json.loads(call("POST", "/api/players/register", {"email": f"{name}@example.com", "password": "a good password"}, extra=key)[2])
        who = {**key, "Authorization": f"Bearer {session['token']}"}

        def connect():
            ticket = json.loads(call("POST", "/api/rooms/join", {"room": room}, extra=who)[2])["ticket"]
            status, _, text = call("POST", "/api/rooms/link", {"ticket": ticket}, extra=key, base=SECURE_BASE)
            check(status == 201, f"a link over {mode}, got {status} {text}")
            player = RawLink((UdpLink if mode == "udp" else TcpLink)(json.loads(text)))
            check(player.ask(player.number(), {"method": "hello"}) is not None, f"hello over {mode}")
            player.again = connect
            return player

        return connect()

    def input_of(value):
        return bytes([0x82]) + wire_value(value)

    def message_of(value):
        return {"method": "message", "params": {"data": value}}

    def heard(player):
        return [event["data"]["heard"] for event in player.events if event["event"] == "room.message"]

    for mode in ("udp", "tcp"):
        player = enter(mode)

        # Three of a hundred inputs are gone, in both formats
        for form in (input_of, message_of):
            player.events.clear()
            wanted = []

            for index in range(100):
                number = player.number()

                if index not in (10, 40, 41):
                    player.send(number, form(index))
                    wanted.append(index)

                player.hear(0.005)

            player.hear(5 * SLOWER, lambda: len(heard(player)) >= len(wanted))
            check(heard(player) == wanted, f"{mode}: the others arrive in their order, got {len(heard(player))} of {len(wanted)}: {heard(player)}")

        # A call right behind a lost one is answered, over TCP nothing older can come any more
        player.number()
        took = player.ask(player.number(), {"method": "leaves"})
        check(took is not None and took < 2 * SLOWER, f"{mode}: a call behind a lost input is answered, after {took} s")

        # An input and a call right after it arrive as they were sent, the room reads both in one step
        player.events.clear()

        for index in range(20):
            player.send(player.number(), input_of(f"input {index}"))
            player.send(player.number(), message_of(f"call {index}"))

        player.hear(5 * SLOWER, lambda: len(heard(player)) >= 40)
        check(heard(player) == [f"{kind} {index}" for index in range(20) for kind in ("input", "call")], f"{mode}: calls and inputs keep their order, got {heard(player)}")

        # The room still has the player after the time it gives one that says nothing
        player.number()
        check(not player.hear(11, lambda: any(event["event"] == "room.kicked" or event["event"] == "room.closed" for event in player.events)), f"{mode}: the player stays")
        check(player.ask(player.number(), message_of("still here")) is not None and player.hear(2 * SLOWER, lambda: "still here" in heard(player)), f"{mode}: and plays on")

        # A leave that was held up comes when the player is in the room with a new connection already, it takes nothing from that one
        back = player.again()
        check(player.ask(player.number(), {"method": "leave"}) is not None, f"{mode}: the late leave is answered")
        check(json.loads(back.answers[1][0])["status"] == 200 and back.ask(back.number(), message_of("back again")) is not None and
              back.hear(2 * SLOWER, lambda: "back again" in heard(back)), f"{mode}: the player who came back stays, got {back.answers} {back.events}")

    # Calls keep the order they were sent in when the first packet of one got lost and it comes again in time
    player = enter("udp")
    first, second = player.number(), player.number()
    player.send(second, {"method": "nothing.second"})
    check(not player.hear(0.15, lambda: second in player.answers), "a call waits a moment for the one before it")
    player.send(first, {"method": "nothing.first"})
    check(player.hear(2 * SLOWER, lambda: second in player.answers) and list(player.answers)[-2:] == [first, second], f"both are answered in their order, got {list(player.answers)[-3:]}")

    # One that comes when nobody waited for it any more still runs, and once however often it comes
    player.events.clear()
    late, on_time = player.number(), player.number()
    check(player.ask(on_time, {"method": "nothing.here"}) is not None, "the one after it doesn't wait for ever")

    for times in range(1, 4):
        player.send(late, message_of("late"))
        check(player.hear(3 * SLOWER, lambda: len(player.answers.get(late, [])) == times), f"a late one is answered each time it comes, got {player.answers.get(late)}")

    player.hear(0.3)
    check(heard(player) == ["late"], f"and runs once, got {heard(player)}")

    # An input that comes twice counts once, a client that sends it again gets its empty answer again
    player.events.clear()
    twice = player.number()

    for times in range(1, 3):
        player.send(twice, input_of("twice"))
        check(player.hear(3 * SLOWER, lambda: player.answers.get(twice) == [b""] * times), f"an input that comes again gets its empty answer, got {player.answers.get(twice)}")

    player.hear(0.3)
    check(heard(player) == ["twice"], f"and counts once, got {heard(player)}")

    # The SDK for Node sends inputs again. One that comes after a newer one would bring back a key the player let go of
    player.events.clear()
    pressed, released = player.number(), player.number()
    player.send(released, input_of("released"))
    check(player.hear(3 * SLOWER, lambda: released in player.answers), "the newer input is taken at once")
    player.send(pressed, input_of("pressed"))
    check(player.hear(3 * SLOWER, lambda: pressed in player.answers), "the older one gets its answer")
    player.hear(0.3)
    check(heard(player) == ["released"], f"and doesn't run any more, got {heard(player)}")

    # A module is stricter, everything there is sent until its answer comes: nothing passes one that is missing
    panel("module", {"module": "data", "mode": "udp", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"})
    session = json.loads(call("POST", "/api/players/register", {"email": "strict@example.com", "password": "a good password"}, extra=key)[2])

    def module_link(kind):
        status, _, text = call("POST", "/api/link/session", {"module": "data"}, extra=key, base=SECURE_BASE)
        check(status == 201, f"a link of the module, got {status} {text}")
        return RawLink(kind(json.loads(text)))

    strict = module_link(UdpLink)
    missing, behind = strict.number(), strict.number()
    value = lambda name, amount: {"method": "data.set", "params": {"key": name, "value": amount}, "token": session["token"]}
    check(strict.ask(behind, value("order", 2), seconds=1.5) is None, "a call of a module waits for the one before it")
    check(strict.ask(missing, value("order", 1)) is not None and strict.ask(behind, value("order", 2)) is not None, "until it comes")
    check(strict.ask(strict.number(), {"method": "data.get", "params": {"key": "order"}, "token": session["token"]}) is not None, "the value is read")
    kept = json.loads(strict.answers[strict.link.message][0])["body"]
    check(kept["entry"]["value"] == 2 and kept["entry"]["version"] == 2, f"and they ran in their order, got {kept}")

    # Many calls at once on a TCP connection: none is sent again there, so each has to get an answer
    panel("module", {"module": "data", "mode": "tcp", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"})
    many = module_link(TcpLink)
    numbers = [many.number() for _ in range(200)]

    for index, number in enumerate(numbers):
        many.send(number, value(f"many{index % 5}", index))

    many.hear(20, lambda: all(number in many.answers for number in numbers))
    statuses = [json.loads(many.answers[number][0])["status"] if number in many.answers else None for number in numbers]
    check(None not in statuses and statuses.count(200) > 100, f"each of two hundred calls gets its answer, got {statuses.count(200)} done, {statuses.count(503)} busy and {statuses.count(None)} without one")

    # Ninety connections of one address each ask for something slow at once, more than its place in line holds: the ones without room keep theirs and go on with the next packet
    code = "ansekai.rpc('slow', function() local start = os.clock() while os.clock() - start < 0.02 do end return 1 end)"
    plugin = panel("plugins/create", {"name": "slow", "source": code})["id"]
    panel("plugins/publish", {"pluginId": plugin})
    panel("module", {"module": "plugins", "mode": "tcp", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"})
    crowd = [RawLink(TcpLink(open_link(key, {"module": "plugins"}))) for _ in range(90)]
    ask = {"method": "plugins.call", "params": {"name": "slow"}, "token": session["token"]}

    for one in crowd:
        one.send(1, ask)

    time.sleep(3 * SLOWER)

    for one in crowd:
        one.send(2, ask)
        check(one.hear(15 * SLOWER, lambda: 1 in one.answers and 2 in one.answers), f"a connection that found the server busy goes on, got {one.answers}")
        check([json.loads(one.answers[number][0])["status"] for number in (1, 2)] == [200, 200] and list(one.answers) == [1, 2], f"and both of its calls are done in their order, got {one.answers}")


def test_join_at_once():
    # A player who sees its match the moment the record is saved joins it: the room starts a little later, and nobody hears that it isn't there. That moment is
    # short, so the database makes it longer: the connection that saved a room reads slowly once, and only that one
    owner = new_account("atonce.owner@example.com")
    check(give_plan(owner, "live") == 200, "a plan with many rooms")
    game = json.loads(create_game(owner, "At Once")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game)["apiKey"]}

    def panel(route, body):
        status, _, text = call("POST", f"/api/game/{route}", {"gameId": game, **body}, cookie=owner)
        check(status in (200, 201), f"{route}, got {status} {text}")
        return json.loads(text) if text else {}

    def client(route, body, who):
        status, _, text = call("POST", f"/api/rooms/{route}", body, extra=who)
        return status, json.loads(text) if text else {}

    panel("auth-method", {"method": "email_password", "enabled": True})
    template = panel("rooms/templates/create", {"name": "duel", "source": "ansekai.on('join', function() end)"})["id"]
    panel("rooms/templates/save", {"templateId": template, "tickRate": 1, "matchSize": 2, "matchWait": 1})
    panel("rooms/templates/publish", {"templateId": template})
    players = []

    for index in range(2):
        session = json.loads(call("POST", "/api/players/register", {"email": f"atonce{index}@example.com", "password": "a good password"}, extra=key)[2])
        players.append({**key, "Authorization": f"Bearer {session['token']}"})

    def matched(last):
        """The room of a new match, as soon as the first of the two sees it."""
        ending = time.time() + 10

        while client("current", {}, players[0])[1].get("waiting") and time.time() < ending:
            time.sleep(0.01)

        for who in players:
            client("match", {"template": "duel"}, who)

        while time.time() < ending:
            room = client("current", {}, players[0])[1].get("room")

            if room and room["id"] != last:
                return room["id"]

        check(False, "two players get a room")

    main_sql(f"""
CREATE SCHEMA slow;
CREATE FUNCTION slow.pause() RETURNS boolean LANGUAGE plpgsql VOLATILE AS $$
BEGIN
  IF current_setting('search_path') LIKE 'slow%' THEN
    PERFORM set_config('search_path', '"$user", public', false);
    PERFORM pg_sleep(0.7);
  END IF;
  RETURN true;
END $$;
CREATE VIEW slow.games AS SELECT g.* FROM public.games g WHERE slow.pause();
CREATE FUNCTION slow.begin() RETURNS trigger LANGUAGE plpgsql AS $$
BEGIN
  PERFORM set_config('search_path', 'slow, "$user", public', false);
  RETURN NEW;
END $$;
CREATE TRIGGER slow_begin AFTER INSERT ON public.rooms FOR EACH ROW WHEN (NEW.game_id = '{game}') EXECUTE FUNCTION slow.begin();
""")

    try:
        room = matched(None)
        began = time.time()
        guesses = [client("join", {"room": str(uuid.uuid4())}, players[0])[0] for _ in range(3)]
        check(set(guesses) == {404} and time.time() - began < 0.4, f"a guess waits for nothing, got {guesses} after {time.time() - began:.1f} s")
        status, body = client("join", {"room": room}, players[0])
        took = time.time() - began
        check(status == 200 and body["ticket"] and took > 0.4, f"who was faster than the room waits for it, got {status} {body} after {took:.1f} s")
        check(client("join", {"room": room}, players[1])[0] == 200, "and so does the other one")

        # Whoever closes it in that moment waits for nothing, the end of its start does it
        room = matched(room)
        began = time.time()
        panel("rooms/close", {"roomId": room})
        took = time.time() - began
        check(took < 0.4 and main_sql(f"SELECT open FROM rooms WHERE id = '{room}'") == "t", f"closing takes no time, it took {took:.1f} s")
        ending = time.time() + 5

        while main_sql(f"SELECT open::text || ' ' || COALESCE(close_reason, '') FROM rooms WHERE id = '{room}'") != "false panel" and time.time() < ending:
            time.sleep(0.1)

        said = main_sql(f"SELECT open::text || ' ' || COALESCE(close_reason, '') FROM rooms WHERE id = '{room}'")
        check(said == "false panel", f"and the room closes once it is there, got {said}")
    finally:
        main_sql("DROP TRIGGER slow_begin ON public.rooms; DROP SCHEMA slow CASCADE")
