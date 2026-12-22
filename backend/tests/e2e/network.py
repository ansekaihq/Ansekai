"""A network of servers: joining, homes of games, rooms on other servers, calls between members, quotas, holds and gossip."""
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

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey
from cryptography.hazmat.primitives.asymmetric.mlkem import MLKEM768PrivateKey, MLKEM1024PrivateKey
from cryptography.hazmat.primitives.ciphers.aead import AESGCM, AESGCMSIV, ChaCha20Poly1305
from cryptography.hazmat.primitives.hashes import SHA256
from cryptography.hazmat.primitives.kdf.hkdf import HKDF

import worlds
from harness import *  # noqa: F401,F403
from clients import *  # noqa: F401,F403
from wire import *  # noqa: F401,F403


def test_network(admin, path):
    def network(extra=None):
        status, _, text = call("GET", "/api/admin/network", cookie=admin, extra={"X-Ansekai-Admin": path, **(extra or {})})
        return status, json.loads(text) if status == 200 else {}

    status, body = network()
    key = body["key"]
    check(status == 200 and re.fullmatch(r"ansekai-net:[0-9a-f]{12}:[0-9a-f]{48}", key), "the setup made a network")
    check([(member["name"], member["role"], member["status"]) for member in body["members"]] == [(MAIN_NAME, "main", "alive")], "the main is its first member")
    check(network({"X-Ansekai-Admin": "0" * 16})[0] == 404, "the network page is part of the admin side")

    def join(body, base=BASE):
        # A node names the formats it reads and the key it made like a real one does, a body without them is a build from before them
        body = {"protocol": {"oldest": 2, "newest": 2}, "memberKey": fresh_key(), **body}
        status, _, text = call("POST", "/api/network/join", body, extra={"X-Ansekai-Client": "203.0.113.7"}, base=base)
        return status, json.loads(text) if text else {}

    check(join({"key": key[:-1] + ("0" if key[-1] != "0" else "1"), "name": "n9.example.com"})[0] == 403, "a wrong key is refused")
    check(join({"key": "nothing", "name": "n9.example.com"})[0] == 403, "so is something that isn't a key")
    check(join({"key": key, "name": "bad name"})[0] == 400, "a name is a domain or an address")
    check(join({"key": key, "name": MAIN_NAME})[0] == 409, "nobody joins under the name of the main")

    # Servers that share no format are told so instead of joining and never understanding each other
    status, body = join({"key": key, "name": "n7.example.com", "protocol": {"software": "9.0.0", "oldest": 5, "newest": 6}})
    check(status == 426 and body["error"] == "protocol_unsupported" and body["protocol"]["newest"] == 2, "a node of a far newer build can't join")
    status, _, text = call("POST", "/api/network/join", {"key": key, "name": "n7.example.com"}, extra={"X-Ansekai-Protocol": "9"})
    check(status == 426 and json.loads(text)["error"] == "protocol_unsupported", "a call in a format this build doesn't read is refused")
    status, body = network()
    check(body["format"] == 2 and body["newestFormat"] == 2 and body["members"][0]["software"] == "1.16.1" and body["members"][0]["protocol"] == [2, 2],
          "the network page shows the build and the formats of every member")

    # The join carries the keys of the network, a server outside a machine of a developer refuses plain HTTP
    strict, strict_url = start_node(1, ANSEKAI_INSECURE_NETWORK="false")

    try:
        status, _, text = call("POST", "/api/setup", {"role": "node", "key": key, "seed": BASE, "name": "n1.example.com", "language": "en", "region": "Europe"}, base=strict_url)
        check(status == 400 and json.loads(text)["error"] == "insecure_seed", "a seed over plain HTTP is refused")
        status, _, text = call("POST", "/api/setup", {"role": "node", "key": key, "seed": "example.com", "name": "10.0.0.5:4000", "language": "en", "region": "Europe"},
                               base=strict_url)
        check(status == 400 and json.loads(text)["error"] == "insecure_name", "a member is named by its subdomain, not by an IP")
    finally:
        stop_node(strict)

    node, node_url = start_node(0)

    try:
        def setup(body, extra=None):
            status, _, text = call("POST", "/api/setup", body, extra=extra, base=node_url)
            return status, json.loads(text) if text else {}

        good = {"role": "node", "key": key, "seed": BASE, "name": node_url, "language": "en", "region": "Europe"}
        check(setup(good, {"X-Ansekai-Client": "203.0.113.7"})[0] == 404, "a node is set up from its own machine too")
        check(setup({**good, "key": "ansekai-net:x:y"})[1].get("error") == "invalid_key", "a key that can't be one")
        check(setup({**good, "seed": "http://127.0.0.1:1"})[1].get("error") == "seed_unreachable", "a seed that doesn't answer")
        check(setup({**good, "region": "<b>"})[1].get("error") == "invalid_region", "a region is a plain name")
        check(setup({**good, "key": key.replace(key[-6:], "000000")})[1].get("error") == "wrong_key", "the seed refuses a wrong key")

        status, body = setup(good)
        check(status == 201 and [member["name"] for member in body["members"]] == [MAIN_NAME, node_url], "the node joins and learns the members")
        check(setup(good)[0] == 404, "a node joins once")

        # A node only runs games and the network, even this machine finds no panel or site on it
        _, _, text = call("GET", "/api/site", base=node_url)
        check(json.loads(text) == {"setup": True, "local": True, "public": False, "role": "node"}, "the node tells the frontend that it has no site")
        check(call("GET", "/api/games", base=node_url)[0] == 404, "no panel on a node")
        check(call("POST", "/api/auth/login", {"email": "root", "password": "a good password"}, base=node_url)[0] == 404, "no signing in on a node")
        check(call("POST", "/api/players/login", {"email": "a@b.co", "password": "a good password"}, extra={"X-Ansekai-Key": "nothing"}, base=node_url)[0] == 401, "games reach a node")

        check([member["name"] for member in network()[1]["members"]] == [MAIN_NAME, node_url], "the main knows the node")

        status, _, text = call("POST", "/api/admin/setup", {"language": "tr", "public": True, "landing": True, "region": "Default", "name": "http://other.test"},
                               cookie=admin, extra={"X-Ansekai-Admin": path})
        check(status == 409 and json.loads(text)["error"] == "name_locked", "the name of a server stays once others know it")

        homes = test_homes(admin, node_url)

        # The strip of the landing counts every member: the main asks the node for its matches of the day
        node_sql(f"INSERT INTO rooms (game_id, template_name, version, node, region, tick_rate, closes_at, open) "
                 f"VALUES ('{homes['remote']}', 'duel', 1, 'here', 'Europe', 20, now(), false)")
        day = "SELECT count(*) FROM rooms WHERE created_at > now() - interval '1 day'"
        deadline = time.time() + 10

        while time.time() < deadline and json.loads(call("GET", "/api/site/numbers")[2])["matches"] != int(main_sql(day)) + int(node_sql(day)):
            time.sleep(0.25)

        check(json.loads(call("GET", "/api/site/numbers")[2])["matches"] == int(main_sql(day)) + int(node_sql(day)), "the main adds up the matches of every member")
        check(call("GET", "/api/network/numbers", base=node_url)[0] == 404, "a node tells its numbers only to the main")
        test_room_network(node_url)
        test_peer_transports(admin, path, node_url, homes["remote"])
        test_peer_strangers(admin, node_url, homes["remote"])
        test_quotas(admin, node_url, homes)
        test_delete_games(admin, node_url)
        node = test_holds(admin, path, node, node_url)
        node = test_updates(admin, path, node, node_url)

        # The node remembers what it is after a restart
        stop_node(node)

        # A game made while its home doesn't answer waits, and opens when the home is back
        status, _, text = call("POST", "/api/games", {"name": "Late Game", "region": "Europe"}, cookie=admin)
        late = json.loads(text)["game"]
        check(status == 202 and late["pending"] is True, "a game whose home didn't answer is pending")
        check(json.loads(call("GET", f"/api/game?id={late['id']}", cookie=admin)[2])["error"] == "game_pending", "its pages wait")

        node, _ = start_node_again(node, 0)
        deadline = time.time() + 20

        def late_pending():
            return next(game for game in json.loads(call("GET", "/api/games", cookie=admin)[2])["games"] if game["id"] == late["id"])["pending"]

        while time.time() < deadline and late_pending():
            time.sleep(0.25)

        check(not late_pending(), "the main opens it when the home is back")
        check(call("GET", f"/api/game?id={late['id']}", cookie=admin)[0] == 200, "and its pages open")
        _, _, text = call("GET", "/api/site", base=node_url)
        check(json.loads(text)["role"] == "node", "a node stays a node")

        # A second node joins from .env through the first one, any member can admit
        second, second_url = start_node(1, ANSEKAI_NETWORK_KEY=key, ANSEKAI_NETWORK_SEEDS=f"http://127.0.0.1:1, {node_url}", ANSEKAI_NODE_NAME="http://127.0.0.1:4120", ANSEKAI_REGION="Europe")

        try:
            _, _, text = call("GET", "/api/site", base=second_url)
            check(json.loads(text).get("role") == "node", "a node joins from .env")

            # The key of the network alone takes no place of a member: a name that is taken needs the secret of that node
            status, _, text = call("POST", "/api/network/join", {"key": key, "name": second_url, "protocol": {"oldest": 2, "newest": 2}, "memberKey": fresh_key()}, base=node_url)
            check(status == 409 and json.loads(text)["error"] == "name_taken", f"nobody joins under the name of a member, got {status} {text}")

            # The seed the node joined through passed the answer on and saw its secret: with it a join under that name gives it no key of its own,
            # nor takes the key away so that a key of its own could follow
            def rejoin(extra):
                now = int(time.time())
                network_id = main_sql("SELECT network_id FROM site_settings")
                secret = node_sql("SELECT member_secret FROM site_settings")
                proof = hmac.new(secret.encode(), f"{network_id}\n{node_url}\n{now}".encode(), hashlib.sha256).hexdigest()
                body = {"key": key, "name": node_url, "time": now, "proof": proof, "protocol": {"oldest": 2, "newest": 2}, **extra}
                status, _, text = call("POST", "/api/network/join", body)
                return status, json.loads(text) if text else {}

            held = main_sql(f"SELECT member_key FROM network_members WHERE name = '{node_url}'")
            status, body = rejoin({"memberKey": fresh_key()})
            check(status == 403 and body.get("error") == "key_signature", f"a join with the secret alone doesn't change the key of the member, got {status} {body}")
            status, body = rejoin({})
            check(status == 400, f"nor does one without a key take it away, got {status} {body}")
            check(main_sql(f"SELECT member_key FROM network_members WHERE name = '{node_url}'") == held, "the key of the member stays")

            kept = sorted(main_sql("SELECT name FROM network_members").split("\n"))
            check(kept == sorted([MAIN_NAME, node_url, second_url]), f"the main admitted it through the first node, got {kept}")

            # The others hear of it only with gossip, which comes in the next step

            # Gossip carries it to the main, which never saw it join
            def statuses():
                return {member["name"]: member["status"] for member in network()[1]["members"]}

            def wait_until(condition, seconds, name):
                deadline = time.time() + seconds

                while time.time() < deadline:
                    if condition():
                        return

                    time.sleep(0.25)

                check(False, name)

            wait_until(lambda: statuses().get(second_url) == "alive", 10, "the main hears of a node that joined through another one")
            check(statuses() == {MAIN_NAME: "alive", node_url: "alive", second_url: "alive"}, "every member is healthy")
            wait_until(lambda: next(member for member in network()[1]["members"] if member["name"] == second_url)["lastSeen"] > 0, 10, "then pings it itself")
            test_member_keys(network, node_url, second_url)

            # A node that stops answering is suspect, then dead, the others don't vote, they only stop hearing it
            stop_node(second)
            wait_until(lambda: statuses()[second_url] == "dead", 25, "a node that stopped is dead")
            check(statuses()[node_url] == "alive", "the others stay healthy")

            # Only a member itself signs that it is alive, the first node can't keep a dead one alive with a higher incarnation
            liar = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            alive = {"n": second_url, "r": "node", "g": "Europe", "p": 4125, "s": "alive", "i": int(time.time() * 1000) * 2}
            liar.sendto(gossip_packet({"t": "sync", "f": node_url, "x": [alive, {**alive, "k": "00" * 64}]}, 2, member_private(NODE_DATABASES[0])), ("127.0.0.1", GOSSIP_PORT))
            liar.close()
            time.sleep(2)
            check(statuses()[second_url] == "dead", "a member can't say that another one is alive")

            # It comes back with a higher incarnation and everyone takes it
            second, _ = start_node_again(second, 1)
            wait_until(lambda: statuses()[second_url] == "alive", 15, "a node that came back is alive")

            test_gossip_attacks(network, node_url)

            # The admin takes the second node out: its name is never admitted again and the rest get a new key of gossip
            old_key = main_sql("SELECT gossip_key FROM site_settings")
            status, _, text = call("POST", "/api/admin/network/remove", {"name": second_url}, cookie=admin, extra={"X-Ansekai-Admin": path})
            check(status == 200 and json.loads(text) == {"removed": second_url, "games": 0}, "the admin takes a node out")
            new_key = main_sql("SELECT gossip_key FROM site_settings")
            check(new_key != old_key and second_url not in statuses(), "the main has a new key and forgets the node")
            check(node_sql("SELECT gossip_key FROM site_settings") == new_key, "the main hands the new key to the others at once")

            # It knew the key of the network too, that turns as well: under another name it would be a member again at once
            outside = {"X-Ansekai-Client": "203.0.113.7"}
            check(json.loads(call("POST", "/api/network/join", {"key": key, "name": "http://127.0.0.1:4199", "protocol": {"oldest": 2, "newest": 2}, "memberKey": fresh_key()}, extra=outside)[2])["error"] == "wrong_key",
                  "the key it knew admits nobody")
            key = network()[1]["key"]
            check(node_sql("SELECT network_secret FROM site_settings") == key.split(":")[2], "the others get the new key of the network for their releases")
            check(json.loads(call("POST", "/api/network/join", {"key": key, "name": second_url, "protocol": {"oldest": 2, "newest": 2}, "memberKey": fresh_key()}, extra=outside)[2])["error"] == "name_removed",
                  "a node that was taken out can't come back by joining")

            def ask_key(name, secret, extra=None):
                now = int(time.time())
                network_id = main_sql("SELECT network_id FROM site_settings")
                proof = hmac.new(secret.encode(), f"{network_id}\n{name}\n{now}".encode(), hashlib.sha256).hexdigest()
                status, _, text = call("POST", "/api/network/key", {"name": name, "time": now, "proof": proof, **(extra or {})})
                return status, json.loads(text)

            second_secret = subprocess.run(["psql", *ADMIN, "-d", NODE_DATABASES[1], "-tAc", "SELECT member_secret FROM site_settings"], check=True,
                                           capture_output=True, text=True).stdout.strip()
            check(ask_key(second_url, second_secret)[1].get("error") == "removed", "and it can't get the new key either")
            status, body = ask_key(node_url, node_sql("SELECT member_secret FROM site_settings"))
            check(status == 200 and body["gossipKey"] == new_key and second_url in body["removed"], "a node that was away asks for the key with its secret")
            check(ask_key(node_url, "0" * 64)[1].get("error") == "wrong_proof", "a wrong secret gets nothing")

            # The seed a node joined through passed the answer of the main on and saw its secret: with it alone the seed can't give the node a key of its own
            kept = main_sql(f"SELECT member_key FROM network_members WHERE name = '{node_url}'")
            seized = Ed25519PrivateKey.generate().public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw).hex()
            status, body = ask_key(node_url, node_sql("SELECT member_secret FROM site_settings"), {"memberKey": seized})
            check(status == 403 and main_sql(f"SELECT member_key FROM network_members WHERE name = '{node_url}'") == kept,
                  f"the secret alone doesn't change the key of a member, got {status} {body}")

            # Gossip goes on with the new key
            seen = next(member for member in network()[1]["members"] if member["name"] == node_url)["lastSeen"]
            wait_until(lambda: next(member for member in network()[1]["members"] if member["name"] == node_url)["lastSeen"] > seen, 10, "gossip goes on with the new key")
        finally:
            stop_node(second)

        # A new key keeps the members but an old key admits nobody
        status, _, text = call("POST", "/api/admin/network/rotate", cookie=admin, extra={"X-Ansekai-Admin": path})
        new_key = json.loads(text)["key"]
        check(status == 200 and new_key != key and new_key.split(":")[1] == key.split(":")[1], "the key rotates and the network stays")
        check(join({"key": key, "name": "n9.example.com"})[0] == 403, "the old key is refused")
        n9_private = Ed25519PrivateKey.generate()
        n9_key = n9_private.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw).hex()
        status, admitted = join({"key": new_key, "name": "n9.example.com", "memberKey": n9_key})
        check(status == 200, "the new key admits")

        # A node that comes back under its name proves it with its secret, the key of the network alone would let anyone take its place
        check(join({"key": new_key, "name": "n9.example.com"})[1].get("error") == "name_taken", "the key alone takes no name that is taken")
        now = int(time.time())
        proof = hmac.new(admitted["memberSecret"].encode(), f"{admitted['network']}\nn9.example.com\n{now}".encode(), hashlib.sha256).hexdigest()
        check(join({"key": new_key, "name": "n9.example.com", "time": now, "proof": "0" * 64})[1].get("error") == "name_taken", "nor a wrong secret")
        check(join({"key": new_key, "name": "n9.example.com", "time": now, "proof": proof})[1].get("error") == "key_signature", "and its secret with another key is no comeback")
        # The secret went through the seed: the same key with it alone would give the seed a new secret and keep the node out
        check(join({"key": new_key, "name": "n9.example.com", "time": now, "proof": proof, "memberKey": n9_key})[1].get("error") == "key_signature",
              "nor the secret with the same key and no signature of it")
        signature = n9_private.sign(f"member-key\n{admitted['network']}\nn9.example.com\n{now}\n{n9_key}".encode()).hex()
        check(join({"key": new_key, "name": "n9.example.com", "time": now, "proof": proof, "memberKey": n9_key, "keySignature": signature})[0] == 200,
              "a node that comes back with its secret and a signature of its key is the same node")

        # The home of a game goes down, its pages wait and nothing moves
        stop_node(node)
        game_id = homes["remote"]

        def remote_down():
            listed = json.loads(call("GET", "/api/games", cookie=admin)[2])["games"]
            return next(game for game in listed if game["id"] == game_id)["down"]

        deadline = time.time() + 25

        while time.time() < deadline and not remote_down():
            time.sleep(0.25)

        check(remote_down(), "the panel sees that the home of the game is down")

        # A region without a server that answers is an outage on the status of the landing
        def region_outage():
            incidents = json.loads(call("GET", "/api/site/status")[2])["incidents"]
            return next((item for item in incidents if item["cause"] == "region_down" and item["region"] == "Europe" and item["endedAt"] is None), None)

        deadline = time.time() + 10

        while time.time() < deadline and not region_outage():
            time.sleep(0.25)

        check(region_outage() is not None and json.loads(call("GET", "/api/site/status")[2])["operational"] is False, "an outage opens by itself when a region is down")
        status, _, text = call("GET", f"/api/game?id={game_id}", cookie=admin)
        check(status == 503 and json.loads(text)["error"] == "node_down", "its pages say so")
        check(call("GET", f"/api/game?id={homes['local']}", cookie=admin)[0] == 200, "games of other servers go on")
    finally:
        stop_node(node)

        for database in NODE_DATABASES:
            subprocess.run(["dropdb", *ADMIN, "--if-exists", "--force", database], stdout=subprocess.DEVNULL)

    # n9 only ever joined by a call, its name leads nowhere and nobody heard from it: gossip finds it dead and new games stay away from it
    head = {"X-Ansekai-Admin": path}

    def n9_status():
        members = json.loads(call("GET", "/api/admin/network", cookie=admin, extra=head)[2])["members"]
        return next((member["status"] for member in members if member["name"] == "n9.example.com"), None)

    deadline = time.time() + 20

    while time.time() < deadline and n9_status() == "alive":
        time.sleep(0.25)

    check(n9_status() in ("suspect", "dead"), f"a member whose name leads nowhere isn't alive, got {n9_status()}")
    owner = new_account("after.network@example.com")
    status, _, text = create_game(owner, "After the network")
    check(status == 201 and json.loads(text)["game"].get("home", MAIN_NAME) in (MAIN_NAME, ""), f"a new game stays on a server that answers, got {status} {text}")
    status, _, text = call("GET", f"/api/game?id={json.loads(text)['game']['id']}", cookie=owner)
    check(status == 200, f"and opens, got {status} {text}")


def test_updates(admin, path, node, node_url):
    # A node that takes a new release opens no new rooms, lets its rooms end with stop and installs once they are gone
    owner = new_account("rooms.update@example.com")
    check(give_plan(owner, "live") == 200, "plan for updates")
    game_id = json.loads(create_game(owner, "Update Rooms")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for updates")
    node_port = int(node_url.rsplit(":", 1)[1])
    folder = f"{node.files.name}/update"
    head = {"X-Ansekai-Admin": path}
    session = json.loads(call("POST", "/api/players/register", {"email": "update.alice@example.com", "password": "a good password"}, extra=key)[2])
    alice = {**key, "Authorization": f"Bearer {session['token']}"}

    def panel(route, body):
        status, _, text = call("POST", f"/api/game/rooms/{route}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    def read(name):
        status, _, text = call("POST", "/api/realtime/get", {"path": name}, extra=key)
        return json.loads(text)["node"]["value"] if status == 200 else None

    def wait_for(condition, what, seconds=10):
        ending = time.time() + seconds

        while time.time() < ending:
            if condition():
                return

            time.sleep(0.2)

        check(False, what)

    def reason(room):
        return main_sql(f"SELECT coalesce(close_reason, '') FROM rooms WHERE id = '{room}'")

    def member():
        members = json.loads(call("GET", "/api/admin/network", cookie=admin, extra=head)[2])["members"]
        return next(item for item in members if item["name"] == node_url)

    def ask(deadline):
        os.makedirs(folder, exist_ok=True)

        with open(f"{folder}/request.json", "w") as file:
            json.dump({"deadline": deadline}, file)

    status, _, text = call("POST", "/api/game/rooms/templates/create", {"gameId": game_id, "name": "upd", "tickRate": 16, "playersOpen": True, "source": """
-- stop runs when the room ends for any reason, the data it keeps goes to the home
ansekai.stop(function(ctx)
  local seen = ansekai.realtime.get("upd/stopped") or 0
  ansekai.realtime.set("upd/stopped", seen + 1)
end)
"""}, cookie=owner)
    check(status == 201, f"a template for updates, got {status} {text}")
    status, body = panel("templates/publish", {"templateId": json.loads(text)["id"]})
    check(status == 200, f"it publishes, got {status} {body}")
    check(panel("regions", {"regions": ["Europe", "Default"]})[1]["active"] == ["Europe", "Default"], "the game picks Europe first and Default after it")

    # Two rooms on the node: one stays empty, one has a player in it
    empty = panel("open", {"template": "upd", "region": "Europe"})[1]["id"]
    busy = panel("open", {"template": "upd", "region": "Europe"})[1]["id"]
    body = json.loads(call("POST", "/api/rooms/join", {"room": busy}, extra=alice)[2])
    sock = Socket(None, port=node_port, ticket=body["ticket"])
    check(sock.status == 101, "a player reaches the busy room")
    sock.socket.sendall(sock.frame(1, json.dumps({"id": 1, "type": "hello", "data": None}).encode()))
    said = sock.read_text()

    while "event" in said:
        sock.events.append(said)
        said = sock.read_text()

    check(said["reply"]["body"]["players"] == [session["player"]["id"]], f"and is in it, got {said}")
    check(member()["update"] is None, "the node isn't updating yet")
    check(call("POST", "/api/admin/network/update", {"name": node_url, "deadline": 0}, cookie=admin, extra=head)[0] == 409, "nothing to move on a node that doesn't update")

    # release.sh asks for an update: gossip tells the main, the SDK stops seeing the region and new rooms go to the next one the game picked
    ask(int(time.time() * 1000) + 600_000)
    wait_for(lambda: member()["update"] is not None, "gossip tells the main that the node updates")
    wait_for(lambda: json.load(open(f"{folder}/status.json")).get("rooms") == 2 if os.path.exists(f"{folder}/status.json") else False, "the node tells release.sh its rooms")
    regions = json.loads(call("POST", "/api/rooms/regions", {}, extra=alice)[2])
    check([region["name"] for region in regions["regions"]] == ["Default"], f"the SDK only pings the regions that take rooms, got {regions}")
    status, body = panel("open", {"template": "upd", "region": "Europe"})
    check(status == 201 and main_sql(f"SELECT region || ' ' || node FROM rooms WHERE id = '{body['id']}'") == f"Default {MAIN_NAME}",
          f"a new room of Europe goes to the next region of the game, got {status} {body}")
    check(panel("close", {"roomId": body["id"]})[0] == 200, "it closes")

    # A game that picked only Europe waits instead of going somewhere its owner didn't pick
    check(panel("regions", {"regions": ["Europe"]})[1]["active"] == ["Europe"], "the game keeps only Europe")
    status, body = panel("open", {"template": "upd", "region": "Europe"})
    check(status == 503 and body["error"] == "region_updating", f"no room in a region the game didn't pick, got {status} {body}")

    # The empty room ends after a while with stop, the room with a player goes on
    wait_for(lambda: reason(empty) == "update", "the empty room ends for the update")
    wait_for(lambda: (read("upd/stopped") or 0) >= 1, "its stop ran and its data reached the home")
    check(reason(busy) == "", "the room with a player goes on")

    # The admin ends the update now: the last room closes, its player hears why
    status, _, text = call("POST", "/api/admin/network/update", {"name": node_url, "deadline": int(time.time() * 1000)}, cookie=admin, extra=head)
    check(status == 200, f"the admin moves the deadline, got {status} {text}")
    closed = sock.wait_event()

    while closed["event"] != "room.closed":
        closed = sock.wait_event()

    check(closed["reason"] == "update", f"the player hears that the server updates, got {closed}")
    wait_for(lambda: reason(busy) == "update", "the last room ends")
    wait_for(lambda: json.load(open(f"{folder}/status.json")).get("rooms") == 0, "release.sh sees that no room is left")

    # release.sh installed and took the request back, the node takes rooms again
    os.remove(f"{folder}/request.json")
    wait_for(lambda: member()["update"] is None, "the node takes rooms again")
    check(not os.path.exists(f"{folder}/status.json"), "and its status is gone")
    status, body = panel("open", {"template": "upd", "region": "Europe"})
    check(status == 201 and main_sql(f"SELECT node FROM rooms WHERE id = '{body['id']}'") == node_url, f"rooms of Europe run on the node again, got {status} {body}")

    # A server that stops ends its rooms like they would end: stop runs and the home hears it at once, not after the room is lost
    stopped = read("upd/stopped")
    stop_node(node)
    check(reason(body["id"]) == "the server stopped", f"the home hears that the room ended, got {reason(body['id'])}")
    wait_for(lambda: read("upd/stopped") == stopped + 1, "its stop ran before the server went")
    node, _ = start_node_again(node, 0)

    return node


def test_peer_transports(admin, path, node_url, remote_game):
    # Members call each other over TCP unless the main picks QUIC or HTTP, the routes don't see a difference
    def network():
        return json.loads(call("GET", "/api/admin/network", cookie=admin, extra={"X-Ansekai-Admin": path})[2])

    def pick(transport):
        status, _, text = call("POST", "/api/admin/network/transport", {"transport": transport}, cookie=admin, extra={"X-Ansekai-Admin": path})
        return status, json.loads(text)

    body = network()
    node = next(member for member in body["members"] if member["name"] == node_url)
    check(body["transport"] == "tcp" and node["peerPort"] == int(node_url.rsplit(":", 1)[1]) + 6, f"members call each other over TCP and gossip tells the port, got {body['transport']} {node}")
    check(pick("pigeon")[1].get("error") == "invalid_transport", "a transport the network knows")

    for transport in ("tcp", "quic", "http"):
        check(pick(transport) == (200, {"transport": transport}), f"pick {transport}")
        before = network()["transports"][transport]

        for _ in range(3):
            check(game_detail(admin, remote_game)["id"] == remote_game, f"the panel reaches a game on the node over {transport}")

        after = network()["transports"][transport]
        check(after["calls"] >= before["calls"] + 3 and after["fellBack"] == before["fellBack"], f"the calls went over {transport}, got {before} then {after}")

    check(pick("tcp")[0] == 200, "back to TCP")


def test_peer_strangers(admin, node_url, remote_game):
    # Anyone who reaches the peer port can connect, only members get past the hello: the rest are capped and closed soon
    port = int(node_url.rsplit(":", 1)[1]) + 6

    def closed(connection):
        try:
            return connection.recv(1) == b""
        except BlockingIOError:
            return False
        except OSError:
            return True

    strangers = []

    for _ in range(300):
        connection = socket.create_connection(("127.0.0.1", port), timeout=2)
        connection.setblocking(False)
        strangers.append(connection)

    garbage = socket.create_connection(("127.0.0.1", port), timeout=2)
    garbage.sendall(b"GET / HTTP/1.1\r\nHost: x\r\n\r\n" + b"x" * 400)
    time.sleep(0.5)
    garbage.setblocking(False)

    try:
        held = sum(not closed(connection) for connection in strangers)
        check(held <= 256, f"no more than 256 connections wait for a hello, {held} do")
        check(closed(garbage), "bytes that aren't a hello close the connection at once")
        check(game_detail(admin, remote_game)["id"] == remote_game, "the members still reach each other")

        deadline = time.time() + 10

        while time.time() < deadline and not all(closed(connection) for connection in strangers):
            time.sleep(0.25)

        check(all(closed(connection) for connection in strangers), "a connection without a hello is closed after a few seconds")
    finally:
        for connection in strangers + [garbage]:
            connection.close()

    check(game_detail(admin, remote_game)["id"] == remote_game, "and after them")


def test_room_network(node_url):
    # A game of the main opens rooms on a server of another region, its code still reaches the data of the game
    owner = new_account("rooms.net@example.com")
    check(give_plan(owner, "live") == 200, "plan for rooms on the network")
    game_id = json.loads(create_game(owner, "Net Rooms")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for rooms on the network")
    node_port = int(node_url.rsplit(":", 1)[1])

    def player(email):
        session = json.loads(call("POST", "/api/players/register", {"email": email, "password": "a good password"}, extra=key)[2])
        return {**key, "Authorization": f"Bearer {session['token']}"}, session["player"]["id"]

    alice, alice_id = player("net.alice@example.com")
    bob, bob_id = player("net.bob@example.com")

    def panel(path, body, cookie=owner):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game_id, **body}, cookie=cookie)
        return status, json.loads(text) if text else {}

    def client(path, body, who):
        status, _, text = call("POST", f"/api/rooms/{path}", body, extra=who)
        return status, json.loads(text) if text else {}

    def listing():
        return json.loads(call("GET", f"/api/game/rooms?id={game_id}", cookie=owner)[2])

    def read(path):
        status, _, text = call("POST", "/api/realtime/get", {"path": path}, extra=key)
        return json.loads(text)["node"]["value"] if status == 200 else None

    def wait_for(condition, what, seconds=6):
        ending = time.time() + seconds

        while time.time() < ending:
            if condition():
                return

            time.sleep(0.1)

        check(False, what)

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
        ending = time.time() + 6

        while time.time() < ending:
            message = sock.wait_event()

            if message["event"] == name:
                return message

        check(False, f"no {name}")

    status, _, text = call("POST", "/api/game/rooms/templates/create", {"gameId": game_id, "name": "far", "matchSize": 2, "matchWait": 30, "playersOpen": True, "tickRate": 32, "source": """
ansekai.start(function(ctx)
  ansekai.realtime.set("net/started", { id = ansekai.room.id, map = ansekai.room.data.map })
end)

-- Every tick reads and writes the data of the game, on the node that is a copy and a write that waits for the next trip
ansekai.tick(function(ctx)
  local seen = ansekai.realtime.get("net/ticks") or 0
  ansekai.realtime.set("net/ticks", seen + 1)

  -- The data of the players in the room is held on the node, increments and versions answer at once
  for _, player in ansekai.room.players() do
    ansekai.data.increment(player, "steps", 1)
    local mark = ansekai.data.get(player, "mark")
    ansekai.data.set(player, "mark", (mark or 0) + 1)
  end
end)

ansekai.on("join", function(ctx, player)
  local visits = ansekai.data.increment(player, "visits", 1)
  ansekai.room.broadcast({ joined = player, visits = visits })
end)

ansekai.on("message", function(ctx, player, message)
  if message.peek then
    ansekai.room.send(player, { flag = ansekai.cache.get("flag") })
    return
  end

  if message.big then
    local ok, problem = pcall(ansekai.data.set, player, "big", string.rep("x", message.big))
    ansekai.room.send(player, { big = ok, problem = tostring(problem) })
    return
  end

  local ok = pcall(ansekai.data.get, player, "bad key!")
  ansekai.cache.set("last", message)
  ansekai.room.send(player, { echo = message, badKeyFailed = not ok, cached = ansekai.cache.get("last"), outside = ansekai.realtime.get("net/outside") })
end)
"""}, cookie=owner)
    template = json.loads(text)["id"]
    check(status == 201 and panel("templates/publish", {"templateId": template})[0] == 200, "a template for the network")

    # The game picks its regions, the plan says how many
    regions = json.loads(call("GET", f"/api/game/rooms/regions?id={game_id}", cookie=owner)[2])
    check(regions["active"] == ["Default"] and {item["name"]: item["probe"] for item in regions["available"]} == {"Default": "", "Europe": node_url}, f"the regions of the network, got {regions}")
    check(panel("open", {"template": "far", "region": "Europe"})[1]["error"] == "region_not_allowed", "a region the game didn't pick")
    check(client("match", {"template": "far", "region": "Europe"}, alice)[1]["error"] == "region_not_allowed", "players can't go there either")
    check(panel("regions", {"regions": ["Default", "Europe"]})[1]["active"] == ["Default", "Europe"], "the game picks two regions")
    small = new_account("rooms.small@example.com")
    check(give_plan(small, "solo") == 200, "a small plan")
    small_game = json.loads(create_game(small, "Small Net")[2])["game"]["id"]
    status, _, text = call("POST", "/api/game/rooms/regions", {"gameId": small_game, "regions": ["Default", "Europe"]}, cookie=small)
    check(status == 403 and json.loads(text)["error"] == "too_many_regions", "solo picks one region")
    regions = json.loads(call("GET", "/api/rooms/regions", {}, extra=alice)[2]) if False else client("regions", {}, alice)[1]
    check(regions == {"regions": [{"name": "Default", "probe": ""}, {"name": "Europe", "probe": node_url}], "default": "Default"}, f"the SDK learns where to ping, got {regions}")

    # A room in Europe runs on the node, the record stays on the main
    status, body = panel("open", {"template": "far", "region": "Europe", "data": {"map": "docks"}})
    check(status == 201, f"a room in another region, got {status} {body}")
    room = body["id"]
    wait_for(lambda: (read("net/started") or {}).get("id") == room, "the code of the room writes to the data of the game")
    check(read("net/started")["map"] == "docks", "with the data it was opened with")
    opened = listing()["open"]
    check([(item["id"], item["region"], item["node"]) for item in opened] == [(room, "Europe", node_url)], f"the panel sees where it runs, got {opened}")

    status, body = client("join", {"room": room}, alice)
    check(status == 200 and body["url"] == node_url and body["room"]["region"] == "Europe", f"the join sends the player to the node, got {status} {body}")
    check(Socket(None, ticket=body["ticket"]).status == 401, "the ticket is for the node")
    status, body = client("join", {"room": room}, alice)
    sock = Socket(None, port=node_port, ticket=body["ticket"])
    check(sock.status == 101, "the node takes the socket")
    check(say(sock, "hello")["body"]["players"] == [alice_id], "hello on the node")
    check(event(sock, "room.message")["data"] == {"joined": alice_id, "visits": 1}, "the room counts with the data of the game")

    # Only the home of a game lets players into its room on the node, the node itself or any other member gets nothing there
    node_key = member_private(NODE_DATABASES[0])
    join_body = {"room": room, "game": game_id, "player": bob_id}
    check(member_call(node_url, "/api/network/rooms/join", join_body, node_url, node_key)[0] == 404, "a member that isn't the home mints no ticket for a room")
    check(member_call(node_url, "/api/network/rooms/close", {"room": room, "reason": "taken"}, node_url, node_key)[0] == 404, "nor closes it")
    status, text = member_call(node_url, "/api/network/rooms/join", join_body, MAIN_NAME, member_private(DATABASE))
    check(status == 200 and json.loads(text)["ticket"], f"the home does, got {status} {text}")

    # A member that only says it is the home of a game opens no room of it: its code would run for that game and reach its data on the real home
    status, text = member_call(BASE, "/api/network/rooms/home", {"game": game_id}, node_url, node_key)
    check(status == 200 and json.loads(text)["home"] == MAIN_NAME, f"a member asks the main for the home of a game, got {status} {text}")
    fake = {"id": str(uuid.uuid4()), "game": game_id, "template": "far", "region": "Europe", "source": "ansekai.tick(function() end)"}
    check(member_call(node_url, "/api/network/rooms/start", fake, node_url, node_key)[0] == 404, "a member that isn't the home of a game opens no room of it")

    # A member reaches the data of a game only while it runs a room of it, a room it ran an hour ago opens nothing anymore
    main_sql(f"INSERT INTO rooms (game_id, template_name, version, node, region, tick_rate, closes_at, open, closed_at) "
             f"VALUES ('{small_game}', 'old', 1, '{node_url}', 'Europe', 20, now(), false, now() - interval '1 hour')")
    batch = {"writes": [], "reads": [{"module": "realtime", "name": "get", "arguments": ["net/outside"], "room": room}]}
    check(member_call(BASE, "/api/network/rooms/batch", {**batch, "game": small_game}, node_url, node_key)[0] == 404, "a game the member ran a room of long ago stays closed")
    check(member_call(BASE, "/api/network/rooms/batch", {**batch, "game": game_id}, node_url, node_key)[0] == 200, "the game of its room is open to it")
    # The node holds the data of alice and sends its changes a moment later, a read on the home doesn't wait for it
    wait_for(lambda: (json.loads(call("POST", "/api/data/get", {"key": "visits"}, extra=alice)[2]).get("entry") or {}).get("value") == 1, "the write reaches the home")
    say(sock, "message", {"hi": 1})
    check(event(sock, "room.message")["data"] == {"echo": {"hi": 1}, "badKeyFailed": True, "cached": {"hi": 1}}, "errors and answers come back from the home")

    # The tick reads what it wrote before the home has it, the writes reach the home in order
    wait_for(lambda: (read("net/ticks") or 0) >= 20, "the writes of the ticks reach the home")
    first = read("net/ticks")
    time.sleep(0.5)
    check(read("net/ticks") > first, "and keep coming, each tick counts on the one before")

    # A change on the home reaches the copy of the node by itself
    check(call("POST", "/api/game/realtime/set", {"gameId": game_id, "path": "net/outside", "value": 7}, cookie=owner)[0] == 200, "the panel writes on the home")

    def outside():
        say(sock, "message", {"hi": 2})
        return event(sock, "room.message")["data"].get("outside")

    wait_for(lambda: outside() == 7, "the copy of the node follows the home")

    # The node holds the data of alice: a read on the home takes the changes the node didn't send yet
    def steps():
        status, _, text = call("POST", "/api/data/get", {"key": "steps"}, extra=alice)
        return json.loads(text)["entry"]["value"] if status == 200 else None

    wait_for(lambda: (steps() or 0) >= 10, "the ticks count the steps of alice on the node")

    # The graphs of the game on the main count its room on the node, the beats bring its ticks
    def graphs():
        status, _, text = call("GET", f"/api/game/metrics?id={game_id}&range=1h", cookie=owner)
        return json.loads(text).get("points", []) if status == 200 else []

    wait_for(lambda: any(point.get("rooms", 0) >= 1 and point.get("roomPlayers", 0) >= 1 for point in graphs()), "the graphs of the game count its room on the node", 10)
    wait_for(lambda: sum(point.get("ticks", 0) for point in graphs()) >= 10, "and the ticks its beats told", 10)
    wait_for(lambda: sum(point.get("roomSent", 0) for point in graphs()) > 0 and sum(point.get("roomReceived", 0) for point in graphs()) > 0,
             "and the bytes of its players", 10)
    check(main_sql(f"SELECT node FROM data_leases WHERE player_id = '{alice_id}'") != "", "the node holds the data of alice")
    first = steps()
    time.sleep(0.3)
    check(steps() > first, "a read on the home sees the steps a moment after the node")

    # A write of alice on the home goes to the node that holds the data, the room counts on from it and nothing is lost
    check(call("POST", "/api/data/set", {"key": "steps", "value": 100000}, extra=alice)[0] == 200, "alice writes on the home")
    check(main_sql(f"SELECT count(*) FROM data_leases WHERE player_id = '{alice_id}'") == "1", "the node keeps the data")
    wait_for(lambda: (steps() or 0) > 100000, "the room counts on from the write of the home", seconds=15)
    status, _, text = call("POST", "/api/data/set", {"key": "steps", "value": 5, "version": 1}, extra=alice)
    check(status == 409, f"a version the node doesn't have is refused there, got {status} {text}")

    # A plugin of the home reads and writes in one transaction: the data comes home for it, then goes back to the room
    plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "shop", "source": """
ansekai.rpc("buy", function(ctx)
  local steps = ansekai.data.get(ctx.player, "steps") or 0
  ansekai.data.set(ctx.player, "steps", steps + 1000000)
  return steps
end)
"""}, cookie=owner)[2])["id"]
    check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)[0] == 200, "a plugin that buys with steps")
    status, _, text = call("POST", "/api/plugins/call", {"name": "buy", "params": {}}, extra=alice)
    check(status == 200, f"the plugin runs on the home, got {status} {text}")
    before = json.loads(text)["result"]
    check(before > 100000, f"it read the steps the room counted, got {before}")
    wait_for(lambda: (steps() or 0) > before + 1000000, "the room counts on from what the plugin wrote", seconds=15)
    wait_for(lambda: main_sql(f"SELECT count(*) FROM data_leases WHERE player_id = '{alice_id}'") == "1", "and holds the data again", seconds=15)

    # A key of the Cache that changes on the home reaches the copy of the node by itself
    flags = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "flags", "source": """
ansekai.rpc("flag", function(ctx, params)
  ansekai.cache.set("flag", params.value)
  return true
end)
"""}, cookie=owner)[2])["id"]
    check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": flags}, cookie=owner)[0] == 200, "a plugin that sets a flag in the cache")

    def flag(value=None):
        if value is not None:
            check(call("POST", "/api/plugins/call", {"name": "flag", "params": {"value": value}}, extra=alice)[0] == 200, "the home sets the flag")

        say(sock, "message", {"peek": True})
        return event(sock, "room.message")["data"].get("flag")

    flag(0)
    wait_for(lambda: flag() == 0, "the node keeps a copy of the flag")
    lags = []

    for value in (1, 2, 3):
        started = time.time()
        flag(value)
        wait_for(lambda: flag() == value, "the copy follows the home", seconds=10)
        lags.append(time.time() - started)

    print(f"network: a change of the Cache reached the room in {', '.join(f'{lag * 1000:.0f} ms' for lag in lags)}")
    check(sorted(lags)[1] < 0.5, f"the home sends changes of the Cache to the copies, they arrived after {lags} seconds")

    # Data the home takes back again and again stays there longer each time: one second, then two, then four
    def held_again_after():
        check(call("POST", "/api/plugins/call", {"name": "buy", "params": {}}, extra=alice)[0] == 200, "the plugin takes the data back")
        started = time.time()
        wait_for(lambda: main_sql(f"SELECT count(*) FROM data_leases WHERE player_id = '{alice_id}'") == "1", "the node holds it again", seconds=20)
        return time.time() - started

    waits = [held_again_after() for _ in range(2)]
    check(waits[1] > waits[0] + 1, f"the node waits longer each time the home takes the data back, it waited {waits}")

    # The node keeps to the cloud saves the account has left, as the home told it with the lease
    owner_id = main_sql(f"SELECT owner_id FROM games WHERE id = '{game_id}'")
    saved = main_sql(f"SELECT storage_bytes FROM users WHERE id = '{owner_id}'")
    main_sql(f"UPDATE users SET storage_bytes = 500000000000 - 8000 WHERE id = '{owner_id}'")

    try:
        held_again_after()
        say(sock, "message", {"big": 11000})
        answer = event(sock, "room.message")["data"]
        check(answer.get("big") is False and "storage_full" in answer.get("problem", ""), f"a write past the cloud saves is refused on the node, got {answer}")
        say(sock, "message", {"big": 100})
        check(event(sock, "room.message")["data"].get("big") is True, "a small one fits")
    finally:
        main_sql(f"UPDATE users SET storage_bytes = {saved} WHERE id = '{owner_id}'")
    status, _, text = call("POST", "/api/data/get", {"key": "mark"}, extra=alice)
    check(status == 200 and json.loads(text)["entry"]["value"] > 10, f"a read and a write in one tick keep counting, got {text}")
    check(call("POST", "/api/game/realtime/set", {"gameId": game_id, "path": "net/outside", "value": 8}, cookie=owner)[0] == 200, "another change")
    wait_for(lambda: outside() == 8, "the copy follows again without a new read")
    wait_for(lambda: listing()["open"][0]["players"] == 1, "the node tells the home its players")
    wait_for(lambda: any(line["template"] == "far" and line["message"] == "opened" for line in listing()["logs"]), "and its logs")

    # Closing goes to the node, the players hear it there
    check(panel("close", {"roomId": room})[0] == 200, "the panel closes a room on the node")
    check(event(sock, "room.closed")["reason"] == "panel", "the player hears it")
    wait_for(lambda: listing()["open"] == [] and listing()["recent"][0]["closeReason"] == "panel", "the record ends")

    # Matching in a region opens the room there
    client("match", {"template": "far", "region": "Europe"}, alice)
    client("match", {"template": "far", "region": "Europe"}, bob)
    wait_for(lambda: (client("current", {}, alice)[1]["room"] or {}).get("region") == "Europe", "matched players get a room in their region")
    matched = client("current", {}, alice)[1]["room"]
    check(matched["url"] == node_url and client("current", {}, bob)[1]["room"]["id"] == matched["id"], "both are sent to the node")
    status, body = client("join", {"room": matched["id"]}, bob)
    check(status == 200, "a matched player joins on the node")

    # A player opens a room in a region, others find it there
    status, body = client("create", {"template": "far", "region": "Europe"}, alice)
    check(status == 201 and body["room"]["url"] == node_url, "a player opens a room on the node")
    check(body["room"]["id"] in [item["id"] for item in client("list", {"region": "Europe"}, bob)[1]["rooms"]], "others find it")

    # Code opens rooms in other regions too
    plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "net_matcher", "source": """
ansekai.rpc("far_room", function(ctx)
  return { room = ansekai.rooms.create("far", { region = "Europe", players = { ctx.player } }) }
end)
"""}, cookie=owner)[2])["id"]
    check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)[0] == 200, "a plugin that opens rooms")
    status, _, text = call("POST", "/api/plugins/call", {"name": "far_room", "params": {}}, extra=alice)
    check(status == 200 and next(item for item in listing()["open"] if item["id"] == json.loads(text)["result"]["room"])["node"] == node_url, f"a plugin opens a room on the node, got {text}")

    for item in listing()["open"]:
        panel("close", {"roomId": item["id"]})

    wait_for(lambda: listing()["open"] == [], "every room closes")

    # A room on the node opens with the world of its template: the node fetches the file from the home in pieces, only while it runs a room with it
    world = worlds.upload_world(owner, game_id, worlds.arena(5), "Docks")["world"]
    world_hash = json.loads(call("GET", f"/api/game/world?id={game_id}&worldId={world['id']}", cookie=owner)[2])["world"]["versions"][0]["hash"]
    drawn = urllib.request.urlopen(urllib.request.Request(f"{BASE}/api/game/world/file?id={game_id}&worldId={world['id']}&version=1", headers={"Cookie": owner, **PANEL}), timeout=5).read()
    check(drawn[:4] == b"AWLD", "the panel draws a world of a game on a node through the main")
    piece = {"game": game_id, "hash": world_hash, "offset": 0}
    check(member_call(BASE, "/api/network/worlds/piece", piece, node_url, node_key)[0] == 404, "a member without a room of the world gets none of it")
    status, _, text = call("POST", "/api/game/rooms/templates/create", {"gameId": game_id, "name": "docks", "source": """
ansekai.start(function(ctx)
  local wall = ansekai.room.world:castShape({ shape = "sphere", radius = 0.5 }, vector.create(0, 1, 0), vector.create(20, 1, 0))
  ansekai.room.close({ wall = math.floor(wall.point.x * 100 + 0.5) / 100 })
end)
"""}, cookie=owner)
    docks = json.loads(text)["id"]
    check(panel("templates/save", {"templateId": docks, "worldId": world["id"]})[0] == 200 and panel("templates/publish", {"templateId": docks})[0] == 200, "a template with the world")
    status, body = panel("open", {"template": "docks", "region": "Europe"})
    check(status == 201, f"a room with a world on the node, got {status} {body}")
    wait_for(lambda: main_sql(f"SELECT result::text FROM rooms WHERE id = '{body['id']}' AND NOT open") == '{"wall": 4.5}', "the room on the node measures the world of its home")


def test_homes(admin, node_url):
    check(give_plan(admin, "live") == 200, "room for games")

    # The main writes where the other members are once a minute, ansekai-firewall of root opens their ports from it
    members = server_environment["ANSEKAI_MEMBERS_FILE"]
    read_members = lambda: open(members).read().splitlines() if os.path.exists(members) else []
    deadline = time.time() + 70

    while time.time() < deadline and "127.0.0.1" not in read_members():
        time.sleep(1)

    check(read_members()[0].startswith("#") and read_members()[1:] == ["127.0.0.1"], f"the main lists the address of its node, got {read_members()}")

    status, _, text = call("GET", "/api/regions", cookie=admin)
    body = json.loads(text)
    check(status == 200 and body["default"] == "Default" and {region["name"]: region["servers"] for region in body["regions"]} == {"Default": 1, "Europe": 1},
          "every region of the network")
    check(call("GET", "/api/regions")[0] == 401, "regions are for the panel")
    # Gossip hears a member that just joined within a second or two, the regions follow it
    deadline = time.time() + 10

    while time.time() < deadline and {region["name"]: region["probe"] for region in body["regions"]} != {"Default": "", "Europe": node_url}:
        time.sleep(0.25)
        body = json.loads(call("GET", "/api/regions", cookie=admin)[2])

    check({region["name"]: region["probe"] for region in body["regions"]} == {"Default": "", "Europe": node_url}, "each region has a server to ping")
    status, headers, text = call("GET", "/api/network/ping", base=node_url, extra={"Origin": "http://other.test"})
    check(status == 200 and headers["Access-Control-Allow-Origin"] and headers["Cache-Control"] == "no-store", "a browser can time a server of another region")

    def create(name, region=None):
        status, _, text = call("POST", "/api/games", {"name": name, **({"region": region} if region else {})}, cookie=admin)
        return status, json.loads(text)

    check(create("Far", "Mars")[1].get("error") == "unknown_region", "a region that has no server")
    status, body = create("Home Game")
    local = body["game"]["id"]
    check(status == 201 and body["game"]["region"] == "Default", "a game without a region stays in the region of the main")

    status, body = create("Euro Game", "Europe")
    remote = body["game"]["id"]
    check(status == 201 and body["game"]["region"] == "Europe" and body["game"]["down"] is False, "a game opens in the region it picked")

    # The panel stays on the main, the main carries it to the home
    status, _, text = call("GET", f"/api/game?id={remote}", cookie=admin)
    detail = json.loads(text)["game"]
    check(status == 200 and detail["region"] == "Europe" and detail["name"] == "Euro Game", "the main forwards the page of the game")
    check(call("POST", "/api/game/auth-method", {"gameId": remote, "method": "email_password", "enabled": True}, cookie=admin)[0] == 200, "and its changes")
    check(json.loads(call("GET", f"/api/game?id={remote}", cookie=admin)[2])["game"]["authMethods"]["emailPassword"] is True, "the home keeps them")
    check(call("GET", f"/api/game?id={remote}", cookie=new_account("other.owner@example.com"))[0] == 404, "another account can't reach it")

    # Players go to the home, the main tells a client that comes to it where that is
    key = {"X-Ansekai-Key": detail["apiKey"]}
    account = {"email": "far@example.com", "password": "a good password"}
    status, _, text = call("POST", "/api/players/register", account, extra=key)
    check(status == 421 and json.loads(text) == {"error": "wrong_home", "home": node_url}, "the main sends a player to the home")
    status, headers, _ = call("POST", "/api/players/register", account, extra=key, base=node_url)
    check(status == 201, "the home takes the player")
    # Rooms and the cache answer on a node like the other modules, before they were missing there for every game it holds
    far = {**key, "Authorization": "Bearer " + json.loads(call("POST", "/api/players/login", account, extra=key, base=node_url)[2])["token"]}
    check(call("POST", "/api/rooms/regions", {}, extra=far, base=node_url)[0] == 200, "the home answers rooms of its players")
    check(call("POST", "/api/cache/set", {"key": "x", "value": 1}, extra=far, base=node_url)[0] == 200
          and call("POST", "/api/cache/get", {"key": "x"}, extra=far, base=node_url)[0] == 200, "and their cache")
    check(json.loads(call("GET", "/api/network/home", extra=key)[2]) == {"home": node_url, "region": "Europe"}, "the main tells the SDK the home")
    check(json.loads(call("GET", "/api/network/home", extra=key, base=node_url)[2])["home"] == node_url, "so does the home")
    local_key = {"X-Ansekai-Key": json.loads(call("GET", f"/api/game?id={local}", cookie=admin)[2])["game"]["apiKey"]}
    check(json.loads(call("GET", "/api/network/home", extra=local_key)[2])["home"] == "", "a game of the main stays where the SDK asked")
    check(call("GET", "/api/network/home", extra={"X-Ansekai-Key": "nothing"})[0] == 404, "an unknown key")
    status, headers, _ = call("GET", f"/api/storage/file?id=x&key={detail['apiKey']}")
    check(status in (302, 303, 307) and headers["Location"] == f"{node_url}/api/storage/file?id=x&key={detail['apiKey']}", "a link to a file goes to the home")

    # The file browser talks to the home itself with a short ticket
    status, _, text = call("POST", "/api/game/ticket", {"gameId": remote}, cookie=admin)
    ticket = json.loads(text)
    check(status == 200 and ticket["url"] == node_url and ticket["ticket"].startswith("t2."), "a ticket for the home")
    check(json.loads(call("POST", "/api/game/ticket", {"gameId": local}, cookie=admin)[2]) == {"url": "", "ticket": ""}, "no ticket for a game of the main")
    held = {"X-Ansekai-Ticket": ticket["ticket"]}
    check(call("GET", f"/api/game/storage?id={remote}", extra=held, base=node_url)[0] == 200, "the home takes the ticket")
    check(call("GET", f"/api/game/storage?id={remote}", base=node_url)[0] == 404, "and nothing without one")
    # In the address it would end up in logs, a history or a shared link: only the bytes of a file take it there, not the list of the files or the players
    query = urllib.parse.urlencode({"id": remote, "ticket": ticket["ticket"]})
    check(call("GET", f"/api/game/storage?{query}", base=node_url)[0] == 404, "the other routes don't take a ticket in the address")
    check(call("POST", f"/api/storage/upload?gameId={remote}&name=a.txt", None, cookie=admin, content_type="text/plain")[0] == 421, "the main keeps no file of it")
    check(call("POST", f"/api/storage/upload?{urllib.parse.urlencode({'gameId': remote, 'name': 'a.txt', 'ticket': ticket['ticket']})}", None,
               content_type="text/plain", base=node_url)[0] in (401, 404), "a ticket in the address only reads")
    status, _, text = call("POST", f"/api/storage/upload?{urllib.parse.urlencode({'gameId': remote, 'name': 'a.txt'})}", None,
                           content_type="text/plain", extra={"X-Ansekai-Ticket": ticket["ticket"]}, base=node_url)
    check(status == 201 and json.loads(text)["file"]["name"] == "a.txt", "the panel uploads to the home with its ticket in a header")
    picture = urllib.parse.urlencode({"id": json.loads(text)["file"]["id"], "ticket": ticket["ticket"]})
    check(call("GET", f"/api/storage/file?{picture}", base=node_url)[0] == 200, "the bytes of a file take the ticket in the address, an img can't send a header")
    forged = ticket["ticket"][:-1] + ("0" if ticket["ticket"][-1] != "0" else "1")
    check(call("GET", f"/api/game/storage?id={remote}", extra={"X-Ansekai-Ticket": forged}, base=node_url)[0] == 404, "nor with a forged one")

    # A ticket opens one game, another game of the same account on the same server stays closed
    status, body = create("Euro Two", "Europe")
    other = body["game"]["id"]
    check(status == 201, "a second game in the region")
    check(call("GET", f"/api/game/storage?id={other}", extra={"X-Ansekai-Ticket": ticket["ticket"]}, base=node_url)[0] == 404, "a ticket opens only its game")
    check(call("POST", f"/api/storage/upload?{urllib.parse.urlencode({'gameId': other, 'name': 'b.txt'})}", None,
               content_type="text/plain", extra={"X-Ansekai-Ticket": ticket["ticket"]}, base=node_url)[0] == 404, "its files too")

    # The ticket of the panel is the developer's: what the main calls on a node takes a ticket made for that call alone
    owner_id = json.loads(call("GET", "/api/auth/me", cookie=admin)[2])["user"]["id"]
    held = {"X-Ansekai-Ticket": ticket["ticket"]}
    raised = {"game": {"id": remote, "name": "Raised"}, "owner": {"id": owner_id, "plan": "unlimited", "status": "active"}}
    check(call("POST", "/api/network/games", raised, extra=held, base=node_url)[0] == 404, "a ticket of the panel can't write the owner on the node")
    check(node_sql(f"SELECT plan FROM users WHERE id = '{owner_id}'") != "unlimited", "the plan of the owner stays")
    check(call("POST", "/api/network/games/drop", None, extra=held, base=node_url)[0] == 404, "nor drop the game")
    check(call("POST", "/api/network/games/stop", None, extra=held, base=node_url)[0] == 404, "nor stop it")
    check(call("POST", "/api/network/users", {"id": owner_id, "plan": "unlimited"}, extra=held, base=node_url)[0] == 404, "nor write the user")
    check(node_sql(f"SELECT count(*) FROM games WHERE id = '{remote}' AND deleted_at IS NULL") == "1", "the game is still there")

    return {"local": local, "remote": remote}


def test_quotas(admin, node_url, homes):
    remote, local = homes["remote"], homes["local"]
    user = json.loads(call("GET", "/api/auth/me", cookie=admin)[2])["user"]["id"]
    limit = 500 * 1000 * 1000 * 1000  # Cloud saves of the live plan
    key = {"X-Ansekai-Key": json.loads(call("GET", f"/api/game?id={remote}", cookie=admin)[2])["game"]["apiKey"]}
    token = json.loads(call("POST", "/api/players/login", {"email": "far@example.com", "password": "a good password"}, extra=key, base=node_url)[2])["token"]
    player = {**key, "Authorization": f"Bearer {token}"}

    def write(value):
        return call("POST", "/api/data/set", {"key": "save", "value": value}, extra=player, base=node_url)

    def wait_until(condition, name, seconds=25):
        deadline = time.time() + seconds

        while time.time() < deadline:
            if condition():
                return

            time.sleep(0.25)

        check(False, name)

    def usage_rows():
        return {row[0]: int(row[1]) for row in scylla_rows(f"SELECT node, storage_bytes FROM {SCYLLA_KEYSPACE}.account_usage WHERE account = {user}")}

    def account_used(game):
        return json.loads(call("GET", f"/api/game/usage?id={game}", cookie=admin)[2])["storage"]["accountUsed"]

    check(write("x" * 5000)[0] == 200, "a save on the home of the game")
    node_used = int(node_sql(f"SELECT storage_bytes FROM users WHERE id = '{user}'"))
    main_used = int(main_sql(f"SELECT storage_bytes FROM users WHERE id = '{user}'"))

    # Every server writes the row of the account for itself, ScyllaDB gives it to everyone
    wait_until(lambda: usage_rows().get(node_url) == node_used, "the home writes its row")
    check(usage_rows().get(MAIN_NAME) == main_used, "the main writes its own row")
    wait_until(lambda: account_used(local) == node_used + main_used, "a server counts what the account keeps on the others")
    check(account_used(remote) == node_used + main_used, "so does the home")

    # A row of another server counts against the plan, the limit is soft and seen within seconds
    left = 4000  # A value of Player Data is at most 12 KB, the numbers stay below it
    elsewhere = limit - node_used - main_used - left
    cql(f"INSERT INTO {SCYLLA_KEYSPACE}.account_usage (account, node, storage_bytes, file_bytes, updated_at) VALUES ({user}, 'http://elsewhere.test', {elsewhere}, 0, toTimestamp(now()))")
    wait_until(lambda: account_used(remote) == limit - left, "the home hears of the third server")
    status, _, text = write("x" * (left + node_used + 1000))  # The new save takes the place of the old one
    check(status == 403 and json.loads(text)["error"] == "storage_full", "a write over the plan of the account is refused")
    check(write("x" * 8000)[0] == 200, "what is left of the plan can be used")
    check(write("x" * 5000)[0] == 200, "and given back")

    # Cut off from ScyllaDB a server only uses an even part of what was left, three servers have rows, so a third of it
    cql("SELECT now() FROM system.local")
    subprocess.run(["docker", "pause", SCYLLA_CONTAINER], check=True, capture_output=True)

    try:
        time.sleep(17)
        status, _, text = write("x" * 8000)
        check(status == 403 and json.loads(text)["error"] == "storage_full", "a cut off server keeps to its part")
        check(write("x" * 6000)[0] == 200, "and writes inside it")
    finally:
        subprocess.run(["docker", "unpause", SCYLLA_CONTAINER], check=True, capture_output=True)

    wait_until(lambda: write("x" * 8000)[0] == 200, "with ScyllaDB back the whole plan counts again", 40)
    cql(f"DELETE FROM {SCYLLA_KEYSPACE}.account_usage WHERE account = {user} AND node = 'http://elsewhere.test'")

    # The months of the bill come from every server
    status, _, text = call("POST", "/api/storage/upload?name=month.txt", "a few bytes for the bill", content_type="text/plain", extra=player, base=node_url)
    check(status == 201, "a player uploads on the home")
    month = time.strftime("%Y-%m", time.gmtime())
    wait_until(lambda: any(int(row[1]) > 0 for row in scylla_rows(f"SELECT node, upload_bytes FROM {SCYLLA_KEYSPACE}.monthly_usage WHERE account = {user} AND month = '{month}'")),
               "the home writes its month for the bill", 45)
    check(call("GET", "/api/network/usage", base=node_url)[0] == 404, "the main doesn't collect usage over HTTP anymore")


def fresh_key():
    # The public key a new node makes for itself, every join names one
    return Ed25519PrivateKey.generate().public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw).hex()


def member_private(database):
    # The key a member signs with, a test that has it plays a member that was broken into
    return sql(database, "SELECT member_private FROM site_settings")


def signed_by(private, data):
    return Ed25519PrivateKey.from_private_bytes(bytes.fromhex(private)).sign(data).hex().encode()


def gossip_packet(message, packet_format=1, signer=None):
    # As a member sends it: the byte of the format, the signature of the member in the second one, the key of gossip over all of it
    network_id = main_sql("SELECT network_id FROM site_settings")
    gossip_key = main_sql("SELECT gossip_key FROM site_settings")
    body = json.dumps({**message, "ts": int(time.time() * 1000)}).encode()
    head = bytes([packet_format])
    signature = signed_by(signer, network_id.encode() + head + body) if signer else b""
    return head + hmac.new(gossip_key.encode(), network_id.encode() + head + signature + body, hashlib.sha256).digest()[:16] + signature + body


def member_call(base, path, body, member, signer=None):
    # A call of a member to another: the key of gossip signs it like a build from before member keys, a signer signs it with its key
    text = json.dumps(body)
    now = str(int(time.time()))
    signed = f"{member}\n{now}\n{path}\n{text}".encode()
    gossip_key = main_sql("SELECT gossip_key FROM site_settings")
    headers = {"X-Ansekai-Member": member, "X-Ansekai-Member-Time": now, "X-Ansekai-Member-Sign": hmac.new(gossip_key.encode(), signed, hashlib.sha256).hexdigest()}

    if signer:
        headers["X-Ansekai-Member-Signature"] = signed_by(signer, signed).decode()

    status, _, answer = call("POST", path, body, extra=headers, base=base)
    return status, answer


def test_member_keys(network, node_url, second_url):
    # Every member signs with a key of its own, the main signed it into its certificate
    members = network()[1]["members"]
    check(all(member["signs"] for member in members), f"every member signs with its own key, got {[(member['name'], member['signs']) for member in members]}")

    # The first node is broken into: it has its own key and the key of gossip, yet it can't speak for another member
    attacker = member_private(NODE_DATABASES[0])
    pinger = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    pinger.settimeout(1)

    def answered(packet):
        pinger.sendto(packet, ("127.0.0.1", GOSSIP_PORT))

        try:
            return pinger.recvfrom(2048)[0][0] == 2
        except socket.timeout:
            return False

    try:
        check(not answered(gossip_packet({"t": "ping", "q": 22, "f": second_url}, 2, attacker)), "a member can't sign gossip for another one")
        check(not answered(gossip_packet({"t": "ping", "q": 23, "f": second_url})), "nor send it in the first format, that only has the key of gossip")
        check(answered(gossip_packet({"t": "ping", "q": 21, "f": node_url}, 2, attacker)), "its own ping gets an answer")
    finally:
        pinger.close()

    # Calls between members: the key of gossip alone or the key of another member opens nothing
    beat = {"rooms": [], "ended": []}
    check(member_call(BASE, "/api/network/rooms/beat", beat, node_url, attacker)[0] == 200, "a member signs its own calls")
    check(member_call(BASE, "/api/network/rooms/beat", beat, node_url)[0] == 404, "a call with only the key of gossip is no call of a member that has a key")
    check(member_call(BASE, "/api/network/rooms/beat", beat, second_url, attacker)[0] == 404, "nor one it signed for another member")

    # A member runs rooms of games of other accounts and says how much they used: the bill of the game takes only what the time since its last beat allows,
    # nothing below zero, and the end of a room once
    owner = new_account("beat.owner@example.com")
    game = json.loads(create_game(owner, "Beat Game")[2])["game"]["id"]
    room = main_sql(f"INSERT INTO rooms (game_id, template_name, version, node, region, tick_rate, closes_at, created_at) "
                    f"VALUES ('{game}', 'beat', 1, '{node_url}', 'Europe', 8, now() + interval '1 hour', now() - interval '60 seconds') RETURNING id").splitlines()[0]

    def loops():
        return json.loads(call("GET", f"/api/game/usage?id={game}", cookie=owner)[2])["bill"]["estimate"]["loops"]

    huge = {"ticks": 10 ** 12, "errors": 10 ** 12, "micros": 10 ** 15, "cpuMicros": 10 ** 15, "byteSeconds": 10 ** 18, "late": 10 ** 12, "sent": 10 ** 15, "received": 10 ** 15}
    check(member_call(BASE, "/api/network/rooms/beat", {"rooms": [{"id": room, "players": 1, "usage": huge}], "ended": []}, node_url, attacker)[0] == 200, "a beat of its room")
    check(loops() < 1, f"a beat can't bill more than its time allows, the estimate of the loops is {loops()} dollars")

    below = {name: -(10 ** 12) for name in huge}
    member_call(BASE, "/api/network/rooms/beat", {"rooms": [{"id": room, "players": 1, "usage": below}], "ended": []}, node_url, attacker)
    check(loops() >= 0, f"nor take a bill below zero, got {loops()}")

    # The end of the room counts once, the same end again adds nothing
    usage = {"byteSeconds": 30 * 1000 * 1000}
    member_call(BASE, "/api/network/rooms/beat", {"rooms": [], "ended": [{"id": room, "reason": "done", "usage": usage}]}, node_url, attacker)
    after_end = loops()
    member_call(BASE, "/api/network/rooms/beat", {"rooms": [], "ended": [{"id": room, "reason": "done", "usage": usage}]}, node_url, attacker)
    check(loops() == after_end, f"a room ends once, got {after_end} then {loops()}")

    # A room that closed long ago and was never heard ending: its time ends where it closed, not now, and its result stays
    old = main_sql(f"INSERT INTO rooms (game_id, template_name, version, node, region, tick_rate, closes_at, created_at, beat_at, open, closed_at, result) "
                   f"VALUES ('{game}', 'beat', 1, '{node_url}', 'Europe', 8, now(), now() - interval '2 days', now() - interval '1 day', false, "
                   f"now() - interval '1 day' + interval '1 minute', '{{\"winner\": \"first\"}}') RETURNING id").splitlines()[0]
    before_old = loops()
    member_call(BASE, "/api/network/rooms/beat", {"rooms": [], "ended": [{"id": old, "reason": "done", "result": {"winner": "late"}, "usage": huge}]}, node_url, attacker)
    check(loops() - before_old < 0.01, f"a room closed a day ago bills only up to its close, got {loops() - before_old} dollars")
    check("first" in main_sql(f"SELECT result::text FROM rooms WHERE id = '{old}'"), "and keeps the result it closed with")

    # A name without a key: the main itself, whose key no one publishes, or a name the network never had. The key of gossip is on every member,
    # with it a member could speak for the main and reach the data of every game with a room there
    alert = {"action": "tell", "key": "forged", "title": "forged", "detail": "forged"}
    check(member_call(BASE, "/api/network/alert", alert, MAIN_NAME)[0] == 404, "a call that names the main is never a call of a member")
    check(member_call(BASE, "/api/network/rooms/batch", {"game": "00000000-0000-0000-0000-000000000000", "writes": [], "reads": [], "changes": []}, MAIN_NAME)[0] == 404,
          "nor does it reach the data of the games of the main")
    check(member_call(BASE, "/api/network/alert", alert, "http://nobody.test")[0] == 404, "nor one that names a member the network never had")
    check(member_call(node_url, "/api/network/rooms/beat", beat, node_url)[0] == 404, "a member takes no call in its own name either")

    # The connections between members: the hello of the key of gossip alone was only for members from before member keys, the network reads no such format now
    gossip_key = main_sql("SELECT gossip_key FROM site_settings")

    def hello(name):
        now = int(time.time())
        nonce = os.urandom(8).hex()
        mac = hmac.new(gossip_key.encode(), f"peer-hello\n{name}\n{now}\n{nonce}".encode(), hashlib.sha256).hexdigest()
        connection = socket.create_connection(("127.0.0.1", PEER_PORT), timeout=2)

        try:
            connection.sendall(b"AKP1" + bytes([len(name)]) + name.encode() + struct.pack(">II", now >> 32, now & 0xFFFFFFFF) + nonce.encode() + mac.encode())
            return connection.recv(4)
        except OSError:
            return b""
        finally:
            connection.close()

    check(hello("http://nobody.test") == b"", "the hello of the key of gossip opens for nobody, every member signs its own")
    check(hello(second_url) == b"", "but not for a member that has one")


def test_gossip_attacks(network, node_url):
    def members():
        return {member["name"]: member["status"] for member in network()[1]["members"]}

    sender = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sender.settimeout(1)

    try:
        # Even with the key of gossip nobody can make up a member, the main has to sign it
        fake = {"n": "http://evil.test", "r": "node", "g": "Europe", "p": 9999, "s": "alive", "i": 1}
        forged = {**fake, "n": "http://forged.test", "c": {"name": "http://forged.test", "role": "node", "region": "Europe", "issued": 1, "signature": "00" * 64}}
        sender.sendto(gossip_packet({"t": "sync", "f": "http://evil.test", "x": [fake, forged]}), ("127.0.0.1", GOSSIP_PORT))

        # One member alone can't take another down
        sender.sendto(gossip_packet({"t": "sync", "f": "http://evil.test", "x": [{"n": node_url, "r": "node", "g": "Europe", "p": 0, "s": "dead", "i": 2 ** 62}]}),
                      ("127.0.0.1", GOSSIP_PORT))
        time.sleep(3)
        known = members()
        check("http://evil.test" not in known and "http://forged.test" not in known, "a member without a certificate of the main is ignored")
        check(known[node_url] == "alive", "one member can't call another dead")

        # Two made up names are no two members: with the key of gossip one member could be every accuser it needs.
        # A member hears the incarnation of every other one, a sync of the node tells it here too
        syncer = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        syncer.settimeout(1)
        incarnation = None

        try:
            syncer.sendto(gossip_packet({"t": "sync", "f": node_url}, 2, member_private(NODE_DATABASES[0])), ("127.0.0.1", GOSSIP_PORT))

            while incarnation is None:
                body = json.loads(syncer.recvfrom(65536)[0][17 + 128:])

                for update in body.get("u", []) + body.get("x", []):
                    if update.get("n") == node_url:
                        incarnation = update["i"]
        finally:
            syncer.close()

        for ghost in ("http://ghost-one.test", "http://ghost-two.test"):
            sender.sendto(gossip_packet({"t": "sync", "f": ghost, "x": [{"n": node_url, "r": "node", "g": "", "p": 0, "s": "dead", "i": incarnation}]}), ("127.0.0.1", GOSSIP_PORT))

        seen = set()
        ending = time.time() + 2

        while time.time() < ending:
            seen.add(members()[node_url])
            time.sleep(0.05)

        check(seen == {"alive"}, f"names nobody knows accuse nobody, the node was {sorted(seen)}")

    finally:
        sender.close()

    # The same packet twice is a replay, the first ping gets an answer and the copy doesn't, a fresh socket hears only these
    pinger = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    pinger.settimeout(1)

    try:
        # A name nobody knows gets no answer in the first format, that one is only for a member from before member keys
        pinger.sendto(gossip_packet({"t": "ping", "q": 6, "f": "http://evil.test"}), ("127.0.0.1", GOSSIP_PORT))

        try:
            pinger.recvfrom(2048)
            check(False, "a ping of a name nobody knows is ignored")
        except socket.timeout:
            pass

        # The ping names the node, so the main sends the node its own packets here for a moment too: only the ack of this ping counts
        def acks(seq, seconds=1.0):
            found = []
            ending = time.time() + seconds

            while time.time() < ending:
                try:
                    packet = pinger.recvfrom(4096)[0]
                except socket.timeout:
                    continue

                body = json.loads(packet[17 + 128:]) if packet[0] == 2 else {}

                if body.get("t") == "ack" and body.get("q") == seq:
                    found.append(packet)

            return found

        pinger.settimeout(0.2)
        ping = gossip_packet({"t": "ping", "q": 7, "f": node_url}, 2, member_private(NODE_DATABASES[0]))
        pinger.sendto(ping, ("127.0.0.1", GOSSIP_PORT))
        check(len(acks(7)) == 1, "a ping gets an answer the main signed, in the second format")
        pinger.sendto(ping, ("127.0.0.1", GOSSIP_PORT))
        check(acks(7) == [], "a replayed packet is ignored")

        # A format this build doesn't read is left alone, the member that sent it has to fall back to one both read
        pinger.sendto(gossip_packet({"t": "ping", "q": 8, "f": node_url}, packet_format=9), ("127.0.0.1", GOSSIP_PORT))
        check(acks(8) == [], "a packet in an unknown format is ignored")
    finally:
        pinger.close()


def test_delete_games(admin, node_url):
    def create(name, region=None):
        status, _, text = call("POST", "/api/games", {"name": name, **({"region": region} if region else {})}, cookie=admin)
        game = json.loads(text)["game"]
        detail = json.loads(call("GET", f"/api/game?id={game['id']}", cookie=admin)[2])["game"]
        call("POST", "/api/game/auth-method", {"gameId": game["id"], "method": "email_password", "enabled": True}, cookie=admin)
        return game["id"], {"X-Ansekai-Key": detail["apiKey"]}

    def wait_until(condition, name, seconds=25):
        deadline = time.time() + seconds

        while time.time() < deadline:
            if condition():
                return

            time.sleep(0.25)

        check(False, name)

    far, far_key = create("Doomed Far", "Europe")
    here, here_key = create("Doomed Here")
    account = {"email": "doomed@example.com", "password": "a good password"}
    check(call("POST", "/api/players/register", account, extra=far_key, base=node_url)[0] == 201, "a player of a game that will be deleted")
    check(call("POST", "/api/players/register", account, extra=here_key)[0] == 201, "and of one on the main")

    def delete(game, name):
        status, _, text = call("POST", "/api/game/delete", {"gameId": game, "name": name}, cookie=admin)
        return status, json.loads(text)

    check(delete(far, "Wrong Name")[1].get("error") == "name_mismatch", "a game is deleted only with its name typed again")
    check(delete(far, "Doomed Far")[1].get("error") is None, "delete a game on another server")
    status, body = delete(here, "Doomed Here")
    check(status == 200 and body["purgeAt"] > body["deletedAt"], "delete a game on the main, what it kept goes in 60 days")

    # Every client stops at once, on the home too, and the panel forgets the game
    status, _, text = call("POST", "/api/players/login", account, extra=far_key, base=node_url)
    check(status == 403 and json.loads(text)["error"] == "game_stopped", "the home refuses the clients of a deleted game")
    check(json.loads(call("POST", "/api/players/login", account, extra=here_key)[2])["error"] == "game_stopped", "so does the main")
    check(call("GET", f"/api/game?id={far}", cookie=admin)[0] == 404, "a deleted game has no panel")
    listed = [game["id"] for game in json.loads(call("GET", "/api/games", cookie=admin)[2])["games"]]
    check(far not in listed and here not in listed, "nor a place in the list")
    check(delete(far, "Doomed Far")[0] == 404, "a game is deleted once")
    again, _ = create("Doomed Here")
    check(again != here, "the name of a deleted game is free again")

    # After 60 days its players, saves and files go, the record of the game and its usage stay for the bills
    node_sql(f"UPDATE games SET deleted_at = now() - interval '61 days' WHERE id = '{far}'")
    main_sql(f"UPDATE games SET deleted_at = now() - interval '61 days' WHERE id = '{here}'")
    wait_until(lambda: node_sql(f"SELECT purged_at IS NOT NULL FROM games WHERE id = '{far}'") == "t", "the home purges a deleted game after 60 days")
    wait_until(lambda: main_sql(f"SELECT purged_at IS NOT NULL FROM games WHERE id = '{here}'") == "t", "so does the main")
    check(node_sql(f"SELECT count(*) FROM players WHERE game_id = '{far}'") == "0", "its players are gone")
    check(node_sql(f"SELECT count(*) FROM games WHERE id = '{far}'") == "1" and main_sql(f"SELECT name FROM games WHERE id = '{far}'") == "Doomed Far",
          "the record of the game stays")


def test_holds(admin, path, node, node_url):
    held = new_account("held.owner@example.com")
    check(give_plan(held, "live") == 200, "a plan for the account that will be held")
    status, _, text = call("POST", "/api/games", {"name": "Held Game", "region": "Europe"}, cookie=held)
    game = json.loads(text)["game"]["id"]
    key = {"X-Ansekai-Key": json.loads(call("GET", f"/api/game?id={game}", cookie=held)[2])["game"]["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game, "method": "email_password", "enabled": True}, cookie=held)[0] == 200, "its game takes players")
    account = {"email": "player.of.held@example.com", "password": "a good password"}
    check(call("POST", "/api/players/register", account, extra=key, base=node_url)[0] == 201, "a player on the home of the game")
    user = json.loads(call("GET", "/api/auth/me", cookie=held)[2])["user"]["id"]
    admin_id = json.loads(call("GET", "/api/auth/me", cookie=admin)[2])["user"]["id"]

    listing = json.loads(call("GET", "/api/admin/users", cookie=admin, extra={"X-Ansekai-Admin": path})[2])
    check(listing["stats"]["accounts"] >= 2 and listing["stats"]["games"] >= 1 and listing["stats"]["held"] == 0, f"the admin list counts every account, got {listing['stats']}")

    def hold(target, status, days=None, reason=""):
        status_code, _, text = call("POST", "/api/admin/users/hold", {"userId": target, "status": status, "days": days, "reason": reason}, cookie=admin,
                                    extra={"X-Ansekai-Admin": path})
        return status_code, json.loads(text)

    def player_login():
        status_code, _, text = call("POST", "/api/players/login", account, extra=key, base=node_url)
        return status_code, json.loads(text)

    status, _, text = call("GET", "/api/admin/users?search=held.owner", cookie=admin, extra={"X-Ansekai-Admin": path})
    listed = json.loads(text)
    check(status == 200 and listed["total"] == 1 and listed["users"][0]["games"] == 1 and listed["users"][0]["status"] == "active", "the admin sees the account and its games")
    check(call("GET", "/api/admin/users", cookie=held, extra={"X-Ansekai-Admin": path})[0] == 404, "only the admin sees the accounts")
    check(hold(admin_id, "banned")[1].get("error") == "cannot_hold_admin", "the admin can't hold itself out")

    # A client that is connected when the hold comes loses its connection, not only the next one
    connected = Socket(key["X-Ansekai-Key"], port=int(node_url.rsplit(":", 1)[1]))
    check(connected.status == 101, "a client of the game is connected")

    # Suspended: the games stop everywhere, the panel looks but changes nothing
    status, body = hold(user, "suspended", 7, "unpaid bill")
    check(status == 200 and body["user"]["status"] == "suspended" and body["user"]["statusUntil"] and body["user"]["statusReason"] == "unpaid bill", "suspend for a week")
    check(player_login()[1].get("error") == "game_stopped", "the home stops the games of a suspended account")

    def closed_soon(client, seconds=6):
        client.socket.settimeout(seconds)

        try:
            while True:
                opcode, _ = client.read_frame()

                if opcode == 8:
                    return True
        except (ConnectionError, OSError):
            return True

    check(closed_soon(connected), "the connected client is cut within seconds")
    check(call("GET", f"/api/game?id={game}", cookie=held)[0] == 200, "a suspended account still sees its panel")
    status, _, text = call("POST", "/api/game/auth-method", {"gameId": game, "method": "email_password", "enabled": False}, cookie=held)
    check(status == 403 and json.loads(text)["error"] == "account_suspended", "but changes nothing")
    check(json.loads(call("GET", "/api/auth/me", cookie=held)[2])["user"]["hold"]["status"] == "suspended", "and learns why")

    check(hold(user, "active")[0] == 200 and player_login()[0] == 200, "lifting the hold starts the games again")

    # Banned for good: no sign in, no session, the games stop
    check(hold(user, "banned", None, "cheating")[1]["user"]["statusUntil"] is None, "ban for good")
    check(call("GET", "/api/auth/me", cookie=held)[0] == 401, "a banned account is signed out")
    status, _, text = sign_in({"email": "held.owner@example.com", "password": "a good password"})
    check(status == 403 and json.loads(text)["error"] == "account_banned", "and can't sign in")
    check(player_login()[1].get("error") == "game_stopped", "its games stop")

    # A hold whose time passed counts as none, everywhere at once
    for run in (main_sql, node_sql):
        run(f"UPDATE users SET status_until = now() - interval '1 minute' WHERE id = '{user}'")

    check(player_login()[0] == 200, "a hold that ran out starts the games again")
    status, headers, _ = sign_in({"email": "held.owner@example.com", "password": "a good password"})
    check(status == 200, "and lets the account in")
    held = session_cookie(headers)

    # A home that is down when the plan or the hold changes gets them when it is back, the main remembers what it missed
    stop_node(node)
    status, _, _ = call("POST", "/api/admin/users/cancel-plan", {"userId": user}, cookie=admin, extra={"X-Ansekai-Admin": path})
    check(status == 200, "the admin ends the plan while the home is down")
    check(hold(user, "suspended", 7)[0] == 200, "and a hold")
    node, _ = start_node_again(node, 0)
    deadline = time.time() + 40

    while time.time() < deadline and player_login()[1].get("error") != "game_stopped":
        time.sleep(0.5)

    check(player_login()[1].get("error") == "game_stopped", "the home that was down stops the game when it is back")
    check(node_sql(f"SELECT plan FROM users WHERE id = '{user}'") == "solo", "and knows the new plan")
    check(hold(user, "active")[0] == 200 and player_login()[0] == 200, "lifting reaches it at once")

    # The observation page shows the network, the games and the accounts as the main sees them
    # The home came back a moment ago, gossip calls it suspect until a few rounds heard it, a slow machine needs more of them
    deadline = time.time() + 20

    while True:
        status, _, text = call("GET", "/api/admin/observe", cookie=admin, extra={"X-Ansekai-Admin": path})
        seen = json.loads(text)
        home = next(member for member in seen["members"] if member["name"] == node_url)

        if home["status"] == "alive" or time.time() > deadline:
            break

        time.sleep(0.5)
    check(status == 200 and seen["server"]["software"] == "1.16.1" and seen["scylla"]["connected"] is True and seen["scylla"]["lastShared"] > 0,
          "the observation page shows this server and ScyllaDB")
    check(home["status"] == "alive" and home["calls"]["total"] > 0 and home["games"] >= 1, f"and every member with the calls of the main to it, got {home}")
    check(seen["games"]["purged"] >= 1 and seen["accounts"]["total"] >= 3, "and the games and accounts")
    check(call("GET", "/api/admin/observe", cookie=held, extra={"X-Ansekai-Admin": path})[0] == 404, "only for the admin")

    return node


def test_releases(admin, path):
    # A node takes the release of its network from the main or a member: only with the key of the network, and the files byte for byte as
    # they were signed, release.sh checks the signatures itself
    key = json.loads(call("GET", "/api/admin/network", cookie=admin, extra={"X-Ansekai-Admin": path})[2])["key"]
    folder = server_environment["ANSEKAI_RELEASES_PATH"]
    keys_path = server_environment["ANSEKAI_RELEASE_KEYS"]

    def release(given=None):
        return call("GET", "/api/network/release", extra={} if given is None else {"X-Ansekai-Network-Key": given})

    def package(name, given=key):
        request = urllib.request.Request(f"{BASE}/api/network/release/package?{urllib.parse.urlencode({'name': name})}", headers={"X-Ansekai-Network-Key": given})

        try:
            with urllib.request.urlopen(request, timeout=10) as response:
                return response.status, response.read()
        except urllib.error.HTTPError as error:
            return error.code, error.read()

    check(release()[0] == 403 and release("ansekai-net:" + "0" * 32 + ":" + "0" * 64)[0] == 403, "no release without the key of the network")
    check(release(key)[0] == 404, "a server without a release says so")

    manifest = '{\n  "version": "20261208-120000",\n  "sequence": 3,\n  "package": "ansekai-20261208-120000.tar.gz"\n}'
    signature, keys, keys_signature = os.urandom(64), '{"sequence": 2, "keys": [], "revoked": []}', os.urandom(64)
    open(f"{folder}/latest.json", "w").write(manifest)
    open(f"{folder}/latest.json.sig", "wb").write(signature)
    open(keys_path, "w").write(keys)
    open(keys_path + ".sig", "wb").write(keys_signature)

    status, _, text = release(key)
    body = json.loads(text) if status == 200 else {}
    check(status == 200 and body["manifest"] == manifest and bytes.fromhex(body["signature"]) == signature and body["keys"] == keys
          and bytes.fromhex(body["keysSignature"]) == keys_signature, f"the release and its keys as they were signed, got {status} {text[:200]}")

    # More than a few pieces of the stream, and a size that isn't a whole number of them
    content = os.urandom(900 * 1024 + 17)
    open(f"{folder}/ansekai-20261208-120000.tar.gz", "wb").write(content)
    status, given = package("ansekai-20261208-120000.tar.gz")
    check(status == 200 and given == content, f"the package comes whole, got {status} and {len(given)} of {len(content)} bytes")

    check(package("ansekai-20261208-120000.tar.gz", "wrong")[0] == 403, "and only with the key")
    check(package("../release-keys.json")[0] == 400 and package("ansekai-..%2f..%2fetc.tar.gz")[0] == 400 and package("ansekai-x.tar.gz.sig")[0] == 400,
          "a name can't reach another file")
    check(package("ansekai-19990101-000000.tar.gz")[0] == 404, "a package that isn't here")



def test_rollouts(admin, path):
    # The main takes each release it signs to its nodes by itself: the canary first, a failure stops it, a newer release replaces it
    head = {"X-Ansekai-Admin": path}
    folder = server_environment["ANSEKAI_RELEASES_PATH"]
    key = json.loads(call("GET", "/api/admin/network", cookie=admin, extra=head)[2])["key"]

    def rollout():
        return json.loads(call("GET", "/api/admin/network/rollout", cookie=admin, extra=head)[2])["rollout"]

    def change(body):
        status, _, text = call("POST", "/api/admin/network/rollout", body, cookie=admin, extra=head)
        return status, json.loads(text) if text else {}

    def wait_for(condition, what, seconds=20):
        ending = time.time() + seconds

        while time.time() < ending:
            if condition():
                return

            time.sleep(0.2)

        check(False, what)

    def sign(sequence):
        manifest = {"version": f"20261208-{sequence:06d}", "sequence": sequence, "package": f"ansekai-20261208-{sequence:06d}.tar.gz"}
        open(f"{folder}/latest.json", "w").write(json.dumps(manifest))

    def member(name):
        found = rollout()
        return next((item for item in found["members"] if item["name"] == name), None) if found else None

    check(call("GET", "/api/admin/network/rollout")[0] == 404, "only the admin sees the rollout")

    # The node keeps what it installed apart from the main, its software says the release it started on
    state = tempfile.TemporaryDirectory()
    node, node_url = start_node(0, ANSEKAI_RELEASE_STATE=state.name)
    take = f"{node.files.name}/update/take.json"

    def answer(asked, progress, message=""):
        os.makedirs(os.path.dirname(take), exist_ok=True)
        json.dump({"id": asked["id"], "state": progress, "message": message, "sequence": asked["sequence"], "at": int(time.time() * 1000)},
                  open(f"{node.files.name}/update/take-state.json", "w"))

    try:
        # A fresh machine under the name of the first node of the network tests: a taken name only joins with the secret of its member,
        # this one starts empty, so the admin forgets the old member first; that leaves the name free, unlike taking it out
        status, _, text = call("POST", "/api/network/join", {"key": key, "name": node_url, "protocol": {"oldest": 2, "newest": 2}, "memberKey": fresh_key()}, extra={"X-Ansekai-Client": "203.0.113.7"})
        check(status == 409 and json.loads(text)["error"] == "name_taken", f"a fresh machine can't take the name of a member, got {status} {text}")
        # The games it still holds would open empty there, so it isn't forgotten while they live; the admin deletes them first
        held = int(main_sql(f"SELECT count(*) FROM games WHERE home = '{node_url}' AND deleted_at IS NULL"))
        status, _, text = call("POST", "/api/admin/network/remove", {"name": node_url, "forget": True}, cookie=admin, extra={"X-Ansekai-Admin": path})
        check(held > 0 and status == 409 and json.loads(text) == {"error": "member_has_games", "games": held}, f"a member with games isn't forgotten, got {held} {status} {text}")
        check(main_sql(f"SELECT count(*) FROM network_members WHERE name = '{node_url}'") == "1", "it stays a member")
        main_sql(f"UPDATE games SET deleted_at = now(), home_stopped = true WHERE home = '{node_url}' AND deleted_at IS NULL")
        gossip_key = main_sql("SELECT gossip_key FROM site_settings")
        status, _, text = call("POST", "/api/admin/network/remove", {"name": node_url, "forget": True}, cookie=admin, extra={"X-Ansekai-Admin": path})
        check(status == 200 and main_sql(f"SELECT count(*) FROM network_removed WHERE name = '{node_url}'") == "0", f"the admin forgets the old member, got {status} {text}")
        check(main_sql("SELECT gossip_key FROM site_settings") != gossip_key, "the keys it knew turn all the same")
        key = json.loads(call("GET", "/api/admin/network", cookie=admin, extra={"X-Ansekai-Admin": path})[2])["key"]
        check(call("POST", "/api/setup", {"role": "node", "key": key, "seed": BASE, "name": node_url, "language": "en", "region": "Europe"}, base=node_url)[0] == 201,
              "a node joins")
        wait_for(lambda: any(item["name"] == node_url and item["status"] == "alive"
                             for item in json.loads(call("GET", "/api/admin/network", cookie=admin, extra=head)[2])["members"]), "the main sees the node alive")

        # A release the main signed starts a rollout by itself
        sign(10)
        wait_for(lambda: (rollout() or {}).get("sequence") == 10, "a new release starts a rollout")
        started = rollout()
        check(started["state"] == "running" and started["version"] == "20261208-000010" and member(node_url) is not None, f"with every node in it, got {started}")

        # Nodes of the tests before are down, they are skipped so the canary is this node
        for item in started["members"]:
            if item["name"] != node_url:
                check(change({"action": "skip", "name": item["name"]})[0] == 200, f"{item['name']} is skipped")

        check(change({"action": "skip", "name": "http://nowhere.example"})[0] == 404, "a name that isn't in the rollout")
        check(change({"action": "settings", "wave": 0, "canaryMinutes": 30})[0] == 400, "a wave takes at least one node")
        check(change({"action": "jump"})[0] == 400, "an action that doesn't exist")

        # The canary is asked: the node writes take.json for ansekai-release take, the test plays that root unit here
        wait_for(lambda: os.path.exists(take), "the canary is asked to take the release")
        asked = json.load(open(take))
        check(asked["sequence"] == 10 and member(node_url)["state"] == "asked", f"for the release of the rollout, got {asked}")
        answer(asked, "draining")
        wait_for(lambda: member(node_url)["progress"] == "draining", "the main follows what the node does")

        # An answer of an older ask is not this one
        answer({**asked, "id": asked["id"] - 1}, "failed", "an old failure")
        time.sleep(2)
        check(member(node_url)["state"] == "asked", "an old state of the node is not taken for this ask")

        # A release that fails its health check stops the rollout, the admin tries the node again
        answer(asked, "failed", "release 20261208-000010 failed its health check, 20261208-000009 runs again")
        wait_for(lambda: rollout()["state"] == "failed", "a failed node stops the rollout")
        check(member(node_url)["message"].endswith("runs again"), f"with the reason, got {member(node_url)}")
        check(change({"action": "resume"})[1].get("error") == "rollout_failed", "a failed rollout goes on only after the node is tried again or skipped")
        os.remove(take)
        status, body = change({"action": "retry", "name": node_url})
        check(status == 200 and body["rollout"]["state"] == "running", f"the node is tried again, got {status} {body}")
        wait_for(lambda: os.path.exists(take) and json.load(open(take))["id"] != asked["id"], "it is asked once more")

        # The node installed the release and started on it, gossip tells the main and the rollout is done
        stop_node(node)
        json.dump({"version": "20261208-000010", "sequence": 10}, open(f"{state.name}/manifest.json", "w"))
        node, _ = start_node_again(node, 0)
        wait_for(lambda: member(node_url)["state"] == "done", "a node on the release is done", seconds=30)
        check(member(node_url)["software"].endswith("· release 10") and rollout()["state"] == "done", f"and so is the rollout, got {rollout()}")

        # Settings stay for the next rollout, a newer release replaces a paused one
        sign(11)
        wait_for(lambda: rollout()["sequence"] == 11, "the next release starts its own rollout")
        status, body = change({"action": "settings", "wave": 3, "canaryMinutes": 0})
        check(status == 200 and body["rollout"]["wave"] == 3 and body["rollout"]["canaryMinutes"] == 0, f"the admin changes the wave, got {status} {body}")
        check(change({"action": "pause"})[1]["rollout"]["state"] == "paused", "and pauses it")
        sign(12)
        wait_for(lambda: rollout()["sequence"] == 12, "a newer release replaces it")
        check(main_sql("SELECT state FROM rollouts WHERE sequence = 11") == "replaced" and rollout()["wave"] == 3, "with the settings of the one before")
        check(change({"action": "pause"})[0] == 200, "the rollout of the tests stops here")
    finally:
        stop_node(node)
