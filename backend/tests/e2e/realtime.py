"""The Realtime Database and the changes it pushes."""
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

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey
from cryptography.hazmat.primitives.asymmetric.mlkem import MLKEM768PrivateKey, MLKEM1024PrivateKey
from cryptography.hazmat.primitives.ciphers.aead import AESGCM, AESGCMSIV, ChaCha20Poly1305
from cryptography.hazmat.primitives.hashes import SHA256
from cryptography.hazmat.primitives.kdf.hkdf import HKDF

from harness import *  # noqa: F401,F403
from clients import *  # noqa: F401,F403
from wire import *  # noqa: F401,F403


def test_realtime():
    owner = new_account("live.owner@example.com")
    stranger = new_account("live.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for live tests")
    game_id = json.loads(create_game(owner, "Live Game")[2])["game"]["id"]
    other_game = json.loads(create_game(owner, "Other Live")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    other_key = game_detail(owner, other_game)["apiKey"]
    key = {"X-Ansekai-Key": game_key}
    check(game_detail(owner, game_id)["modules"]["realtime"]["settings"] == {}, "realtime has its settings")

    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for live tests")
    session = json.loads(call("POST", "/api/players/register", {"email": "live@example.com", "password": "a good password"}, extra=key)[2])
    token = session["token"]
    player = {**key, "Authorization": f"Bearer {token}"}

    def live(path, body, who=key):
        status, _, text = call("POST", f"/api/realtime/{path}", body, extra=who)
        return status, json.loads(text) if text else {}

    def panel(path, body, cookie=owner):
        return call("POST", f"/api/game/realtime/{path}", {"gameId": game_id, **body}, cookie=cookie)

    def rules(default, paths):
        return panel("rules", {"defaultAccess": default, "paths": paths})[0]

    # The paths and the values
    check(live("get", {"path": "config/version"})[0] == 404, "nothing yet")
    check(live("get", {"path": "/bad"})[0] == 400, "a path can't start with a slash")
    check(live("get", {"path": "a//b"})[0] == 400, "a path has no empty part")
    check(live("get", {"path": "a b"})[0] == 400, "a path has no spaces")
    check(live("get", {"path": "x" * 257})[0] == 400, "a path has a size")
    check(live("get", {"path": "/".join("x" * 17)})[0] == 400, "a path has a depth")
    check(call("POST", "/api/realtime/get", {"path": "a"}, extra={"X-Ansekai-Key": "wrong"})[0] == 401, "a wrong key")
    check(call("POST", "/api/game/realtime/set", {"gameId": game_id, "path": "a", "value": 1}, cookie=stranger)[0] == 404, "the game of someone else")

    check(panel("set", {"path": "config/version", "value": "1.0.0"})[0] == 200, "the panel writes")
    status, body = live("get", {"path": "config/version"})
    check(status == 200 and body["node"]["value"] == "1.0.0" and body["node"]["access"] == "public", "anyone with the key reads")
    first = body["node"]["version"]

    check(panel("set", {"path": "config/version", "value": "2", "version": 999})[0] == 409, "an old version")
    check(panel("set", {"path": "config/version", "value": "2", "version": 0})[0] == 409, "version zero doesn't overwrite")
    check(panel("set", {"path": "large", "value": "x" * 4097})[0] == 413, "values have a size")
    check(panel("set", {"path": "zero", "value": "a\x00"})[0] == 400, "a zero character can't be stored")
    check(panel("set", {"path": "bad path", "value": 1})[0] == 400, "the panel checks paths too")

    for path, value in (("events/summer/active", True), ("events/summer/bonus", 2), ("events/winter", False), ("events-old", 1), ("eventsnew", 1), ("events.old", 1)):
        check(panel("set", {"path": path, "value": value})[0] == 200, f"write {path}")

    status, body = live("list", {"path": "events"})
    check([entry["path"] for entry in body["entries"]] == ["events/summer/active", "events/summer/bonus", "events/winter"], "a prefix is exact")
    status, body = live("list", {"path": "events", "limit": 2})
    check(len(body["entries"]) == 2 and body["next"] == "events/summer/bonus", "a page says where it stopped")
    status, body = live("list", {"path": "events", "limit": 2, "after": body["next"]})
    check([entry["path"] for entry in body["entries"]] == ["events/winter"] and body["next"] is None, "the next page")

    children = json.loads(call("GET", f"/api/game/realtime?id={game_id}", cookie=owner)[2])["children"]
    check([child["name"] for child in children] == ["config", "events", "events-old", "events.old", "eventsnew"], "the first level of the panel")
    check(children[1]["paths"] == 3 and children[1]["node"] is None and children[2]["node"]["value"] == 1, "folders and values")
    children = json.loads(call("GET", f"/api/game/realtime?id={game_id}&path=events/summer", cookie=owner)[2])["children"]
    check([child["path"] for child in children] == ["events/summer/active", "events/summer/bonus"], "a deeper level")
    check(call("GET", f"/api/game/realtime?id={game_id}", cookie=stranger)[0] == 404, "the panel of someone else")
    check(panel("set", {"path": "events", "value": "both"})[0] == 200, "a path with a value and more paths")
    check(json.loads(call("GET", f"/api/game/realtime?id={game_id}&path=events", cookie=owner)[2])["node"]["value"] == "both", "the panel finds its value")
    check(panel("delete", {"path": "events"})[0] == 200, "the paths under it stay")
    check(live("get", {"path": "events/summer/active"})[0] == 200, "a delete takes only one path")

    for index in range(205):
        check(panel("set", {"path": f"folder/deep/{index}", "value": index})[0] == 200, "fill a folder")

    check(panel("set", {"path": "folder", "value": "own"})[0] == 200, "a folder with a value")
    check(panel("set", {"path": "folder-kept", "value": 1})[0] == 200, "a neighbor of the folder")
    check(json.loads(panel("delete-tree", {"path": "folder"})[2])["more"] is True, "a big folder goes in parts")
    check(json.loads(panel("delete-tree", {"path": "folder"})[2])["more"] is False, "until nothing is left")
    check(live("list", {"path": "folder"})[1]["entries"] == [] and live("get", {"path": "folder-kept"})[0] == 200, "only the folder is gone")
    check(panel("delete", {"path": "folder-kept"})[0] == 200, "clean the neighbor")
    check(panel("delete-tree", {"path": "x"}, stranger)[0] == 404, "the folder of someone else")

    # Rules
    check(live("set", {"path": "config/version", "value": "x"}, player)[1]["error"] == "read_only_path", "clients don't write public paths")
    check(panel("rules", {"defaultAccess": "moon", "paths": {}})[0] == 400, "unknown default")
    check(panel("rules", {"defaultAccess": "public", "paths": {"a b": "public"}})[0] == 400, "rule with a bad path")
    check(rules("public", {"events": "players", "events/winter": "server", "rooms": "shared"}) == 200, "save rules")

    check(live("get", {"path": "events/summer/bonus"})[1]["error"] == "not_signed_in", "players only")
    check(live("get", {"path": "events/summer/bonus"}, player)[0] == 200, "a rule reaches everything under it")
    check(live("get", {"path": "events/winter"}, player)[0] == 404, "the closest rule wins and server paths hide")
    check(live("list", {"path": "events"})[1]["entries"] == [], "lists follow the rules")
    check(live("list", {"path": "events", "limit": 1})[1]["next"] is None, "a page that shows nothing names no path it hid")
    seen, after = [], None

    while True:
        body = live("list", {"path": "events", "limit": 1, **({"after": after} if after else {})}, player)[1]
        seen += [entry["path"] for entry in body["entries"]] + ([body["next"]] if body["next"] else [])
        after = body["next"]

        if after is None:
            break

    check("events/winter" not in seen and "events/summer/bonus" in seen, f"pages of one never name a server path, got {seen}")

    # A page reads paths in batches whatever its limit and looks through 2000 at most: past them the cursor is sealed, it goes on without naming
    # the hidden path it stopped on. A limit of one made a query of each path, a hundred thousand hidden paths a hundred thousand queries
    sql(DATABASE, f"INSERT INTO realtime_nodes (game_id, path, value, version) SELECT '{game_id}', 'events/winter/h' || lpad(n::text, 4, '0'), '1', 1 "
                  f"FROM generate_series(1, 2500) n; INSERT INTO realtime_nodes (game_id, path, value, version) VALUES ('{game_id}', 'events/zz', '1', 1)")
    started = time.time()
    status, body = live("list", {"path": "events", "limit": 1, "after": "events/summer/bonus"}, player)
    spent = time.time() - started
    sealed = body.get("next") or ""
    check(status == 200 and body["entries"] == [] and sealed.startswith("~") and "winter" not in sealed, f"a page cut by the bound gives a sealed cursor, got {status} {body}")
    check(spent < 1, f"and it stays short, took {spent:.2f} seconds")
    status, body = live("list", {"path": "events", "limit": 1, "after": sealed}, player)
    check(status == 200 and [entry["path"] for entry in body["entries"]] == ["events/zz"], f"the sealed cursor goes on from where it stopped, got {status} {body}")
    check(live("list", {"path": "events/winter", "limit": 1, "after": sealed}, player)[1].get("error") == "invalid_cursor", "a sealed cursor is of its prefix")
    check(live("list", {"path": "events", "limit": 1, "after": sealed[:-2] + ("00" if not sealed.endswith("00") else "11")}, player)[1].get("error") == "invalid_cursor",
          "and of nobody else")
    sql(DATABASE, f"DELETE FROM realtime_nodes WHERE game_id = '{game_id}' AND (path LIKE 'events/winter/h%' OR path = 'events/zz')")
    check([entry["path"] for entry in live("list", {"path": "events"}, player)[1]["entries"]] == ["events/summer/active", "events/summer/bonus"], "players see theirs")
    check(live("set", {"path": "rooms/1", "value": 1})[1]["error"] == "not_signed_in", "shared needs a player")
    check(live("set", {"path": "rooms/1", "value": {"open": True}}, player)[0] == 200, "players write shared paths")
    check(live("delete", {"path": "rooms/1", "version": 1}, player)[0] == 409, "delete with an old version")
    check(live("delete", {"path": "rooms/1"}, player)[0] == 200, "players delete shared paths")
    check(live("delete", {"path": "rooms/1"}, player)[0] == 404, "delete twice")
    check(live("delete", {"path": "config/version"}, player)[0] == 403, "public paths stay")

    # The first connection: a WebSocket hears exactly what it listens to
    check(Socket("wrong").status == 401, "a socket needs a key")
    check(Socket(game_key, module="moon").status == 400, "a socket needs a module")
    socket_one = Socket(game_key)
    check(socket_one.status == 101 and base64.b64encode(hashlib.sha1((socket_one.client_key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode() in socket_one.head, "the upgrade")

    answer = socket_one.call("realtime.get", {"path": "config/version"})
    check(answer["status"] == 200 and answer["body"]["node"]["value"] == "1.0.0" and answer["protocol"] == "http", "calls go through a socket, it hears the road of the module")
    answer = socket_one.call("realtime.subscribe", {"path": "config"})
    check(answer["status"] == 200 and answer["body"]["entries"][0]["value"] == "1.0.0" and answer["body"]["revision"] >= first, "subscribe gives what is there now")
    check(socket_one.call("realtime.subscribe", {"path": "bad path"})["status"] == 400, "subscribe checks the path")

    check(panel("set", {"path": "config/version", "value": "1.1.0"})[0] == 200, "write a listened path")
    event = socket_one.wait_event()
    check(event["event"] == "realtime" and event["path"] == "config/version" and event["value"] == "1.1.0" and event["deleted"] is False, "the change arrives")
    revision = event["revision"]

    check(panel("set", {"path": "configs", "value": 1})[0] == 200, "write a neighbor")
    check(panel("set", {"path": "config/maintenance", "value": False})[0] == 200, "write a child")
    event = socket_one.wait_event()
    check(event["path"] == "config/maintenance", "a neighbor stays silent, a child arrives")

    check(panel("delete", {"path": "config/maintenance"})[0] == 200, "delete a listened path")
    event = socket_one.wait_event()
    check(event["deleted"] is True and event["value"] is None, "a delete arrives")

    check(socket_one.call("realtime.unsubscribe", {"path": "config"})["status"] == 200, "stop listening")
    check(panel("set", {"path": "config/version", "value": "1.2.0"})[0] == 200, "write after unsubscribe")
    check(socket_one.quiet(), "nothing after unsubscribe")

    # A subscribed parent and child still give one event
    socket_one.call("realtime.subscribe", {"path": "config"})
    socket_one.call("realtime.subscribe", {"path": "config/version"})
    socket_one.call("realtime.subscribe", {"path": ""})
    check(panel("set", {"path": "config/version", "value": "1.3.0"})[0] == 200, "write under two listens")
    check(socket_one.wait_event()["value"] == "1.3.0" and socket_one.quiet(), "one change is one event")

    for index in range(29):
        check(socket_one.call("realtime.subscribe", {"path": f"many/{index}"})["status"] == 200, "many listens")

    check(socket_one.call("realtime.subscribe", {"path": "one/more"})["body"]["error"] == "too_many_subscriptions", "listens have a limit")

    # Rules reach the changes
    guest = Socket(game_key)
    member = Socket(game_key)
    guest.call("realtime.subscribe", {"path": "events"})
    answer = member.call("realtime.subscribe", {"path": "events"}, token)
    check(len(answer["body"]["entries"]) == 2, "a player reads what the rules allow")
    check(guest.call("realtime.subscribe", {"path": "events"})["body"]["entries"] == [], "a guest reads nothing here")
    check(panel("set", {"path": "events/summer/bonus", "value": 3})[0] == 200, "write for players")
    check(member.wait_event()["value"] == 3, "a player hears it")
    check(guest.quiet(), "a guest doesn't")
    check(panel("set", {"path": "events/winter", "value": True})[0] == 200, "write a server path")
    check(member.quiet(), "nobody hears a server path")
    check(member.call("realtime.ping", {}, "wrong")["status"] == 200, "a ping with a bad token")
    check(panel("set", {"path": "events/summer/bonus", "value": 4})[0] == 200, "write after the token went bad")
    check(member.quiet(), "a bad token stops the player events")

    # A client that comes back only asks for what it missed
    status, body = live("sync", {"since": revision})
    check(status == 200 and body["reset"] is False and body["changes"][0]["path"] == "configs", "sync gives the missed changes")
    check(all(change["path"] not in ("events/summer/bonus", "events/winter") for change in body["changes"]), "sync follows the rules")
    check(live("sync", {"since": body["revision"]})[1]["changes"] == [], "nothing is missing")
    check(live("sync", {"since": body["revision"] + 5})[1]["reset"] is True, "a client from the future reads again")
    check(live("sync", {"since": -1})[0] == 400, "a bad revision")

    for index in range(205):
        panel("set", {"path": f"flood/{index % 3}", "value": index})

    check(live("sync", {"since": revision})[1]["reset"] is True, "too much missed means read again")

    # Another game hears nothing
    other = Socket(other_key)
    other.call("realtime.subscribe", {"path": "config"})
    check(panel("set", {"path": "config/version", "value": "1.4.0"})[0] == 200, "write in one game")
    check(other.quiet(), "games don't meet")

    # The rules of the protocol
    for bad in (other.frame(1, b"{}", masked=False), other.frame(2, b"x"), other.frame(0, b"x"), other.frame(1, b"x" * 17000), other.frame(3, b"x")):
        broken = Socket(game_key)
        broken.socket.sendall(bad)
        check(broken.closed(), "a frame that breaks the rules ends the connection")

    calm = Socket(game_key)
    calm.socket.sendall(calm.frame(9, b"hi"))
    check(calm.read_frame() == (10, b"hi"), "a ping gets a pong")
    text = json.dumps({"id": 1, "method": "realtime.ping"}).encode()
    calm.socket.sendall(calm.frame(1, text[:5], last=False) + calm.frame(9, b"") + calm.frame(0, text[5:]))
    check(calm.read_frame()[0] == 10 and calm.read_text()["reply"]["status"] == 200, "a message can come in frames, a ping can come between them")
    calm.socket.sendall(calm.frame(1, b"not json"))
    check(calm.read_text()["reply"]["status"] == 400, "a bad message only gets an error")
    calm.socket.sendall(b"".join(calm.frame(1, json.dumps({"id": index, "method": "realtime.ping"}).encode()) for index in range(5)))
    check([calm.read_text()["id"] for _ in range(5)] == [0, 1, 2, 3, 4], "answers keep the order")
    big = "x" * 3000
    check(panel("set", {"path": "big", "value": big})[0] == 200, "a big value")
    check(calm.call("realtime.get", {"path": "big"})["body"]["node"]["value"] == big, "a long frame")
    calm.socket.sendall(calm.frame(8, b""))
    check(calm.read_frame()[0] == 8 and calm.closed(), "a close gets a close")

    # Every module answers on a socket, through TLS too
    safe = Socket(game_key, TLS_PORT, True, "auth")
    check(safe.status == 101, "a socket through TLS")
    check(safe.call("auth.me", {}, token)["body"]["player"]["email"] == "live@example.com", "auth on a socket")
    check(safe.call("data.set", {"key": "a", "value": 1}, token)["status"] == 200, "data on a socket")
    safe.call("realtime.subscribe", {"path": "config"})
    check(panel("set", {"path": "config/version", "value": "1.5.0"})[0] == 200, "write for TLS")
    check(safe.wait_event()["value"] == "1.5.0", "a change through TLS")

    module = {"gameId": game_id, "module": "realtime", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"}
    check(call("POST", "/api/game/module", {**module, "mode": "websocket"}, cookie=owner)[0] == 200, "realtime wants a socket")
    check(call("POST", "/api/realtime/get", {"path": "config/version"}, extra=key)[1]["X-Ansekai-Protocol"] == "websocket", "http names the socket")
    check("protocol" not in safe.call("realtime.get", {"path": "config/version"}), "a socket is the right road now")

    # A client that lost its access stops hearing
    check(call("POST", "/api/game/module", {**module, "mode": "websocket", "sdkAccess": False}, cookie=owner)[0] == 200, "close realtime")
    check(panel("set", {"path": "config/version", "value": "1.6.0"})[0] == 200, "write while closed")
    check(safe.quiet(), "a closed module stays quiet")
    check(safe.call("realtime.ping")["body"]["error"] == "sdk_disabled", "a closed module refuses")
    check(call("POST", "/api/game/module", {**module, "mode": "websocket"}, cookie=owner)[0] == 200, "open realtime")
    check(panel("set", {"path": "config/version", "value": "1.7.0"})[0] == 200, "write after opening")
    check(safe.quiet(), "the refusal ended the listening")
    check(Socket(game_key).status == 101, "a new socket can come")

    check(call("POST", "/api/game/module", {**module, "mode": "websocket", "sdkAccess": False}, cookie=owner)[0] == 200, "close it again")
    check(Socket(game_key).status == 403, "a closed module refuses sockets")
    check(call("POST", "/api/game/module", {**module, "mode": "websocket"}, cookie=owner)[0] == 200, "open it again")

    # The same over TCP and UDP
    for mode, opener, delivery in (("tcp", TcpLink, "reliable"), ("udp", UdpLink, "reliable_unordered")):
        check(call("POST", "/api/game/module", {**module, "mode": mode, "delivery": delivery}, cookie=owner)[0] == 200, f"realtime on {mode}")
        link = opener(open_link(key, {"module": "realtime"}))
        answer = link.call("realtime.subscribe", {"path": "config"})
        check(answer["status"] == 200 and "protocol" not in answer, f"subscribe over {mode}")
        check(panel("set", {"path": "config/version", "value": mode})[0] == 200, f"write for {mode}")
        event = link.wait_push()
        check(event["path"] == "config/version" and event["value"] == mode, f"a change over {mode}")
        check(link.call("realtime.ping")["body"]["revision"] == event["revision"], f"ping over {mode}")

    check(call("POST", "/api/game/module", {**module, "mode": "http"}, cookie=owner)[0] == 200, "realtime back on http")

    # A connection that leaves takes its listens with it
    gone = Socket(game_key)
    gone.call("realtime.subscribe", {"path": "config"})
    gone.socket.close()
    time.sleep(0.1)
    check(panel("set", {"path": "config/version", "value": "after"})[0] == 200, "a write after a client left")

    # Limits work here apart from the other modules
    check(call("POST", "/api/game/limits", {"gameId": game_id, "module": "realtime", "limits": {"rules": [{"scope": "ip", "windowSeconds": 60, "maxRequests": 1, "blockSeconds": 1}]}}, cookie=owner)[0] == 200, "limit realtime")
    check(live("get", {"path": "config/version"})[0] == 200, "under the limit")
    check(live("get", {"path": "config/version"})[0] == 429, "over the limit")
    check(call("GET", "/api/players/me", extra=player)[0] == 200, "auth has its own limit")
    time.sleep(1.2)
    check(call("POST", "/api/game/limits", {"gameId": game_id, "module": "realtime", "limits": {"rules": []}}, cookie=owner)[0] == 200, "clear the limit")


def test_realtime_and_data():
    """Clients write the Realtime Database while code writes data of a player and then the database: both take the same rows, in one order."""
    owner = new_account("order.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for the order of locks")
    game_id = json.loads(create_game(owner, "Order Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "players")
    check(call("POST", "/api/game/realtime/rules", {"gameId": game_id, "defaultAccess": "shared", "paths": {}}, cookie=owner)[0] == 200, "clients write")
    plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "both", "source": """
ansekai.rpc("both", function(ctx, params)
  for round = 1, 4 do
    ansekai.data.increment(ctx.player, "runs", 1)
    ansekai.realtime.set("runs/" .. ctx.player, params.n * 10 + round)
  end
  return true
end)
"""}, cookie=owner)[2])["id"]
    check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)[0] == 200, "publish the code")
    players = []

    for index in range(4):
        session = json.loads(call("POST", "/api/players/register", {"email": f"order{index}@example.com", "password": "a good password"}, extra=key)[2])
        players.append({**key, "Authorization": f"Bearer {session['token']}"})

    deadlocks = "SELECT deadlocks FROM pg_stat_database WHERE datname = current_database()"
    before = int(main_sql(deadlocks))
    answers = []
    ending = time.time() + 5

    def code(player):
        n = 0

        while time.time() < ending:
            n += 1
            answers.append(("code", call("POST", "/api/plugins/call", {"name": "both", "params": {"n": n}}, extra=player)[0]))

    def client(player, index):
        n = 0

        while time.time() < ending:
            n += 1
            # A new path each time, the counters of the game change with it
            answers.append(("client", call("POST", "/api/realtime/set", {"path": f"clients/{index}/{n}", "value": "x" * (n % 50)}, extra=player)[0]))

    threads = [threading.Thread(target=code, args=(player,)) for player in players for _ in range(2)] + [threading.Thread(target=client, args=(player, index)) for index, player in enumerate(players)]

    for thread in threads:
        thread.start()

    for thread in threads:
        thread.join()

    kinds = {kind: sum(1 for name, _ in answers if name == kind) for kind in ("code", "client")}
    check(all(count > 20 for count in kinds.values()), f"both wrote at once, got {kinds}")
    bad = [answer for answer in answers if answer[1] not in (200, 201, 429)]
    check(not bad, f"every write works, got {bad[:5]} of {kinds}")
    time.sleep(1.2)  # PostgreSQL tells its numbers once a second
    check(int(main_sql(deadlocks)) == before, f"nobody waited for each other, got {int(main_sql(deadlocks)) - before} deadlocks")
