"""A main that comes back out of a copy: its paper, the old one that wakes up, and what was paid and made between the copy and the end of the old one"""
import contextlib
import hashlib
import hmac
import http.server
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
import uuid

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

import alerts
from billing import carried_by, paddle, send_event, stamp, subscription, wait_until
from harness import *  # noqa: F401,F403

PAPER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "deploy", "paper.sh")
BACK = f"{DATABASE}_back"  # The database that comes out of the copy
MAIN_URL, NEAR, FAR = (f"http://127.0.0.1:{PORT + 10 * (index + 1)}" for index in range(3))
STATE = "/api/network/office/state"


def ask(url, method, route, body=None, cookie=None, **more):
    status, _, text = call(method, route, body, cookie=cookie, base=url, **more)
    return status, json.loads(text) if text else {}


def start_on(database, index, before, **values):
    """A server with a database that is there already, on the ports of an index and in the folder of another one: the same machine, or a second one like it."""
    port = PORT + 10 * (index + 1)
    # A second machine has files of its own, two servers never open one store
    folder = {} if before.environment["ANSEKAI_PORT"] == str(port) else {"ANSEKAI_STORAGE_PATH": f"{before.files.name}/machine{index}", "ANSEKAI_CACHE_PATH": f"{before.files.name}/machine{index}/cache"}
    ports = {"ANSEKAI_PORT": port, "ANSEKAI_TCP_PORT": port + 3, "ANSEKAI_UDP_PORT": port + 4, "ANSEKAI_GOSSIP_PORT": port + 5, "ANSEKAI_PEER_PORT": port + 6 if index < 3 else 0}
    environment = {**before.environment, "DATABASE_URL": f"postgresql://postgres@localhost:5432/{database}", **{name: str(value) for name, value in ports.items()}, **folder, **values}
    process = subprocess.Popen([sys.argv[1]], env=environment)
    process.files, process.environment = before.files, environment
    nodes.append(process)
    return process, f"http://127.0.0.1:{port}"


def answers(url):
    try:
        return ask(url, "GET", "/api/health")
    except (OSError, http.client.HTTPException):
        return None, {}


def ends(process, seconds=30):
    with contextlib.suppress(subprocess.TimeoutExpired):
        return process.wait(seconds)


class RootKey:
    """The key of the owner, on a computer that is none of the servers"""

    def __init__(self):
        self.folder = tempfile.mkdtemp(prefix="ansekai-e2e-root-")
        subprocess.run(["openssl", "genpkey", "-algorithm", "ed25519", "-out", f"{self.folder}/root.key"], check=True, capture_output=True)
        subprocess.run(["openssl", "pkey", "-in", f"{self.folder}/root.key", "-pubout", "-out", f"{self.folder}/root.pub"], check=True, capture_output=True)

    def signs(self, text):
        with open(f"{self.folder}/root.key", "rb") as file:
            return serialization.load_pem_private_key(file.read(), None).sign(text.encode()).hex()

    def paper(self, restore, highest=1):
        return subprocess.run([PAPER, "make", restore, str(highest)], env={**os.environ, "ANSEKAI_KEYS": self.folder}, capture_output=True, text=True)

    def close(self):
        shutil.rmtree(self.folder)


class Network:
    """A main with two nodes, an admin and a Paddle, apart from the servers of the run"""

    def __init__(self, root=None, nodes=2, **values):
        self.root = root
        self.values = {"ANSEKAI_NODE_NAME": MAIN_URL, **({"ANSEKAI_ROOT_KEY": f"{root.folder}/root.pub"} if root else {}), **values}
        self.process, self.url = start_node(0, ANSEKAI_REGION="Europe", **self.values)
        status, headers, text = call("POST", "/api/setup", {"username": "boss", "password": "a good password", "email": "office.boss@ansekai.test", "language": "en", "public": True,
                                                               "landing": False}, base=self.url)
        check(status == 201, f"the main is set up, got {status} {text}")
        self.admin, self.path = session_cookie(headers), json.loads(text)["user"]["adminPath"]
        self.network = sql(NODE_DATABASES[0], "SELECT network_id FROM site_settings")
        self.nodes = []

        for index in range(1, nodes + 1):
            self.join(index)

        self.manage("payments", {"enabled": True})

    def join(self, index, **values):
        process, url = start_node(index, **{**self.values, "ANSEKAI_NODE_NAME": f"http://127.0.0.1:{PORT + 10 * (index + 1)}", **values})
        status, body = self.manage("network/invite", {"name": ""})
        status, body = ask(url, "POST", "/api/setup", {"role": "node", "code": body["code"], "name": url, "language": "en", "region": ("", "Near", "Far")[index]})
        check(status == 201, f"{url} joins, got {status} {body}")
        self.nodes.append(process)
        return process

    def manage(self, route, body=None, url=None):
        return ask(url or self.url, "GET" if body is None else "POST", f"/api/admin/{route}", body, self.admin, extra={"X-Ansekai-Admin": self.path})

    def account(self, email):
        status, headers, text = sign_up({"email": email, "password": "a good password"}, base=self.url)
        check(status == 201, f"{email} signs up, got {status} {text}")
        cookie = session_cookie(headers)
        return cookie, json.loads(text)["user"]["id"]

    def game(self, cookie, name, region="Europe"):
        status, body = ask(self.url, "POST", "/api/games", {"name": name, "region": region}, cookie)
        check(status == 201, f"the game {name}, got {status} {body}")
        return body["game"]["id"]

    def subscribes(self, cookie, sub_id):
        status, body = ask(self.url, "POST", "/api/billing/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True}, cookie)
        check(status == 200, f"a checkout, got {status} {body}")
        paddle["subscriptions"][sub_id] = {**subscription(sub_id, body["customerId"], "pri_studio_month"), "custom_data": carried_by(body["userId"], body["customerId"])}
        check(send_event("subscription.created", paddle["subscriptions"][sub_id], base=self.url) == 200, f"{sub_id} is placed")

    def close(self):
        stop_nodes()

        for database in [*NODE_DATABASES, BACK]:
            subprocess.run(["dropdb", *ADMIN, "--if-exists", "--force", database], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def runs(database, game, millions):
    sql(database, f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{game}', date_trunc('month', now() AT TIME ZONE 'UTC')::date, {millions}000000) "
                  "ON CONFLICT (game_id, month) DO UPDATE SET runs = plugin_usage.runs + EXCLUDED.runs")


def charged(sub_id):
    return [sum(int(item["price"]["unit_price"]["amount"]) for item in transaction["items"]) for transaction in paddle["charged"] if transaction["subscription_id"] == sub_id]


def copy_of(database):
    handle, path = tempfile.mkstemp(prefix="ansekai-e2e-copy-")
    os.close(handle)
    subprocess.run(["pg_dump", *ADMIN, "--format=custom", "-f", path, database], check=True)
    return path, int(time.time())


def put_back(path, database=BACK):
    subprocess.run(["dropdb", *ADMIN, "--if-exists", "--force", database], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    subprocess.run(["createdb", *ADMIN, "-E", "UTF8", "-T", "template0", database], check=True)
    subprocess.run(["pg_restore", *ADMIN, "-d", database, "--no-owner", "--exit-on-error", path], check=True)


def command(before, database, *arguments):
    environment = {**before.environment, "DATABASE_URL": f"postgresql://postgres@localhost:5432/{database}"}
    return subprocess.run([sys.argv[1], *arguments], env=environment, capture_output=True, text=True)


def restoring(before, **restore):
    """The folder that restore.sh leaves on the new machine"""
    folder = f"{before.environment['ANSEKAI_ROOT_PATH']}/restoring"
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)

    with open(f"{folder}/restore.json", "w") as file:
        json.dump(restore, file)

    return folder


def shown(url, **body):
    return ask(url, "POST", STATE, body)


def test_office_papers(admin, path):
    """Who may say that another machine is the main: the root key of the owner, and nobody with any other key of the network"""
    root, thief = RootKey(), RootKey()
    network = Network(root, nodes=1)
    node = network.nodes[0]

    try:
        status, body = shown(NEAR, network=network.network)
        check(status == 200 and body == {"number": 1, "paper": None, "signature": None, "proven": False}, f"a stranger learns the number and nothing else, got {status} {body}")
        check(shown(NEAR, network="000000000000")[0] == 409 and shown(NEAR)[0] == 409, "and of another network not even that")
        key = f"ansekai-net:{network.network}:{sql(NODE_DATABASES[1], 'SELECT network_secret FROM site_settings')}"
        known = lambda: ask(NEAR, "POST", STATE, {"network": network.network}, extra={"X-Ansekai-Network-Key": key})[1]
        wait_until(lambda: known()["heardAt"], "the node hears its main")
        body = known()
        check(body["name"] == NEAR and body["out"] == [] and body["members"] == [MAIN_URL, NEAR] and abs(body["heardAt"] - time.time()) < 20 and body["cameBack"] is None,
              f"whoever has the key of the network hears who is in it and when the main was heard, got {body}")

        pair = Ed25519PrivateKey.generate()
        public = pair.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw).hex()
        good = {"paper": "ansekai-office", "network": network.network, "name": MAIN_URL, "number": 7, "key": public, "copyAt": int(time.time()) - 60, "madeAt": int(time.time())}
        text = json.dumps(good)
        ticket_key = Ed25519PrivateKey.from_private_bytes(bytes.fromhex(sql(NODE_DATABASES[0], "SELECT ticket_private FROM site_settings")))
        member_key = Ed25519PrivateKey.from_private_bytes(bytes.fromhex(sql(NODE_DATABASES[1], "SELECT member_private FROM site_settings")))

        # Every key a server of the network has, a root key of somebody else, and papers of the owner that say something else
        for what, body, signature in (("the key of the tickets", text, ticket_key.sign(text.encode()).hex()), ("the key of a member", text, member_key.sign(text.encode()).hex()),
                                      ("another root key", text, thief.signs(text)), ("no key", text, ""), ("half a signature", text, root.signs(text)[:64]),
                                      ("another network", (other := json.dumps({**good, "network": "0123456789ab"})), root.signs(other)),
                                      ("another main", (other := json.dumps({**good, "name": NEAR})), root.signs(other)),
                                      ("a number that was changed", text.replace('"number": 7', '"number": 9'), root.signs(text)),
                                      ("a list of release keys", (other := json.dumps({"sequence": 9, "keys": [], "revoked": []})), root.signs(other))):
            for url in (NEAR, MAIN_URL):
                answer = shown(url, network=network.network, paper=body, signature=signature)[1]
                check(answer.get("number") == 1 and answer.get("paper") is None, f"a paper with {what} counts for nothing at {url}, got {answer}")

        check(network.process.poll() is None and network.manage("network")[0] == 200, "the main goes on")
        check(ask(NEAR, "POST", STATE, extra={"X-Ansekai-Network-Key": key})[0] == 400, "a question that is none")

        # paper.sh looks at what it signs: restore.json says what a copy says
        folder = tempfile.mkdtemp(prefix="ansekai-e2e-restore-")
        restore = {"kind": "main", "name": MAIN_URL, "network": network.network, "copyAt": int(time.time())}

        for what, bad in (("a node", {"kind": "node"}), ("no network", {"network": ""}), ("a name with a command", {"name": "x.example.com; id"}), ("a copy from tomorrow", {"copyAt": int(time.time()) + 86400}),
                          ("a moment that is text", {"copyAt": "now"})):
            with open(f"{folder}/restore.json", "w") as file:
                json.dump({**restore, **bad}, file)

            made = root.paper(f"{folder}/restore.json")
            check(made.returncode != 0 and os.listdir(folder) == ["restore.json"], f"{what} gets no paper, got {made.stdout} {made.stderr}")

        with open(f"{folder}/restore.json", "w") as file:
            json.dump(restore, file)

        check(root.paper(f"{folder}/restore.json", 999999999).returncode != 0, "nor does a number a server made up")
        numbers = []

        for highest in (1, 1, 9, 4):
            made = root.paper(f"{folder}/restore.json", highest)
            check(made.returncode == 0, f"a paper, got {made.stdout} {made.stderr}")

            with open(f"{folder}/paper.json") as file:
                numbers.append(json.load(file)["number"])

        check(numbers == [3, 5, 11, 13], f"no number comes twice, also after a restore that was cut, got {numbers}")
        shutil.rmtree(folder)

        # The paper of the owner, whoever carries it. The node takes it, and the main that isn't meant ends
        signature = root.signs(text)
        answer = shown(NEAR, network=network.network, paper=text, signature=signature)[1]
        check(answer["number"] == 7 and answer["paper"] == text and answer["signature"] == signature, f"the node knows it, got {answer}")
        check(ends(network.process) == 0, "the main hears it from the node and ends by itself")
        older = json.dumps({**good, "number": 5, "madeAt": int(time.time()) + 50})
        check(shown(NEAR, network=network.network, paper=older, signature=root.signs(older))[1]["number"] == 7, "a paper of before takes nothing back")

        # It starts again like systemd does it, and stays closed: no route, no port of the game clients, no job
        process, url = start_on(NODE_DATABASES[0], 0, network.process)
        wait_until(lambda: answers(url)[0] is not None, "it answers")
        check(answers(url) == (503, {"error": "office", "status": "closed"}) and ask(url, "GET", "/api/site")[0] == 503 and ask(url, "POST", "/api/billing/paddle", {})[0] == 503, "with a closed door")

        for port in (int(network.process.environment["ANSEKAI_TCP_PORT"]), int(network.process.environment["ANSEKAI_PEER_PORT"])):
            with contextlib.suppress(ConnectionRefusedError), socket.create_connection(("127.0.0.1", port), 1):
                check(False, f"nothing listens on {port}")

        said = json.loads(command(process, NODE_DATABASES[0], "--office").stdout)
        check(said["closed"] is True and said["number"] == 1 and "7" in said["why"] and said["paper"]["number"] == 7, f"the owner is told why, got {said}")
        said = json.loads(command(node, NODE_DATABASES[1], "--office").stdout)
        check(said["closed"] is False and said["number"] == 7 and said["name"] == NEAR, f"and what a node knows, got {said}")

        # The node takes orders of the main in the paper alone, the ones of the machine before are signed with a key every copy of it has
        user = "00000000-0000-4000-8000-000000000001"
        text = f"t3.user.{user}.-.{hashlib.sha256(NEAR.encode()).hexdigest()[:16]}.{int(time.time()) + 60}"
        order = {"id": user, "email": "order@example.com", "displayName": "x", "username": None, "plan": "solo", "planId": "solo", "status": "active", "spendRules": {}}
        old = f"{text}.{ticket_key.sign(text.encode()).hex()}"
        new = f"{text}.{pair.sign(text.encode()).hex()}"
        check(ask(NEAR, "POST", "/api/network/users", order, extra={"X-Ansekai-Ticket": old})[0] == 404, "an order of the old main does nothing")
        check(ask(NEAR, "POST", "/api/network/users", order, extra={"X-Ansekai-Ticket": new})[0] == 200, "one of the new main does")
        reading = f"t2.{user}.{user}.{hashlib.sha256(NEAR.encode()).hexdigest()[:16]}.{int(time.time()) + 60}"
        check(ask(NEAR, "GET", f"/api/game?id={user}", extra={"X-Ansekai-Ticket": f"{reading}.{ticket_key.sign(reading.encode()).hex()}"})[0] == 404
              and ask(NEAR, "GET", f"/api/game?id={user}", extra={"X-Ansekai-Ticket": f"{reading}.{pair.sign(reading.encode()).hex()}"})[1].get("error") == "game_not_found", "nor does it read a game there")

        # The node keeps the paper for good
        stop_node(node)
        node, _ = start_node_again(node, 1)
        check(shown(NEAR, network=network.network)[1]["number"] == 7, "also after it started again")
    finally:
        network.close()
        root.close()
        thief.close()


def parts_of(network):
    status, body = network.manage("network/office")
    check(status == 200, f"what the main catches up on, got {status} {body}")
    return body


def lines_of(network, part, kind, server=""):
    return [line for item in parts_of(network)["parts"] if item["part"] == part and item["server"] in (server, "") for line in item["lines"] if line["kind"] == kind]


def mails_of(address):
    with mails_lock:
        return [mail["kind"] for mail in mails if address in mail["to"]]


def test_office_restore(admin, path):
    """The main dies for good and comes back out of a copy that is older. Between the two people paid, signed up, made games and were held: nobody pays twice, what can be
    known is known again, and the old machine does no harm when it wakes up"""
    root = RootKey()
    network = Network(root)
    near, far = network.nodes
    old_database = NODE_DATABASES[0]
    copy = None

    try:
        # What the copy knows
        payer, payer_id = network.account("office.payer@example.com")
        network.subscribes(payer, "sub_office_payer")
        busy = network.game(payer, "Busy")
        check(ask(network.url, "POST", "/api/billing/limit", {"cents": 100000}, payer)[0] == 200 and ask(network.url, "POST", "/api/billing/game-limit", {"gameId": busy, "cents": 100000}, payer)[0] == 200,
              "use above the plan is allowed")
        runs(old_database, busy, 160)
        wait_until(lambda: charged("sub_office_payer") == [1000], f"the first week is charged, got {charged('sub_office_payer')}", 30)
        wait_until(lambda: sql(old_database, f"SELECT count(*) FROM overage_charges WHERE user_id = '{payer_id}' AND status = 'charged'") == "1", "and written down")
        # A charge Paddle broke down over, nobody knows whether it was taken
        doubted, doubted_id = network.account("office.doubted@example.com")
        paddle["charge_answer"] = "broken"
        network.subscribes(doubted, "sub_office_doubted")
        doubtful = network.game(doubted, "Doubtful")
        check(ask(network.url, "POST", "/api/billing/limit", {"cents": 100000}, doubted)[0] == 200 and ask(network.url, "POST", "/api/billing/game-limit", {"gameId": doubtful, "cents": 100000}, doubted)[0] == 200, "limits")
        runs(old_database, doubtful, 160)
        wait_until(lambda: sql(old_database, f"SELECT status FROM overage_charges WHERE user_id = '{doubted_id}'") == "unsure", "a charge without an answer", 30)
        paddle["charge_answer"] = "ok"
        cheater, cheater_id = network.account("office.cheater@example.com")
        sql(old_database, f"UPDATE users SET plan = 'live', account_revision = account_revision + 1 WHERE id = '{cheater_id}'")  # Room for more than one game
        network.game(cheater, "Cheats", "Near")
        saver, saver_id = network.account("office.saver@example.com")
        lucky, lucky_id = network.account("office.lucky@example.com")
        network.game(lucky, "Lucky", "Far")
        leaver, leaver_id = network.account("office.leaver@example.com")
        network.account("office.goes@example.com")
        ended = network.game(leaver, "Ended", "Far")
        # An account that was closed for its owner before the copy was made. Its game is still on a node, and Paddle tells of its subscription afterwards
        closed, closed_id = network.account("office.closed@example.com")
        network.subscribes(closed, "sub_office_closed")
        forgotten = network.game(closed, "Forgotten", "Near")
        customer = paddle["subscriptions"]["sub_office_closed"]["customer_id"]
        paddle["customer_data"][customer]["created_at"] = "2026-01-05T10:00:00.000Z"
        wait_until(lambda: sql(NODE_DATABASES[1], f"SELECT count(*) FROM games WHERE id = '{forgotten}'") == "1", "the node has the game")
        sql(NODE_DATABASES[1], f"UPDATE games SET created_at = now() - interval '9 days' WHERE id = '{forgotten}'")
        sql(old_database, f"DELETE FROM users WHERE id = '{closed_id}'")
        sql(old_database, "INSERT INTO network_members (name, role, region, secret, member_key) VALUES ('http://127.0.0.1:9', 'node', 'Gone', 'a secret', 'aa')")
        sql(old_database, "INSERT INTO mail_outbox (to_address, template, next_at) VALUES ('office.waits@example.com', 'welcome', now() + interval '1 hour')")
        copy, copy_at = copy_of(old_database)
        time.sleep(1.1)

        # And what happened after it. The next week of the payer
        runs(old_database, busy, 50)
        wait_until(lambda: charged("sub_office_payer") == [1000, 1000], f"the second week is charged, got {charged('sub_office_payer')}", 30)
        # Somebody new, with a game on a node and a subscription. And a customer without any game
        fresh, fresh_id = network.account("office.fresh@example.com")
        network.subscribes(fresh, "sub_office_fresh")
        made = network.game(fresh, "Fresh", "Near")
        made_key = ask(network.url, "GET", f"/api/game?id={made}", cookie=fresh)[1]["game"]["apiKey"]
        silent, silent_id = network.account("office.silent@example.com")
        network.subscribes(silent, "sub_office_silent")
        paddle["customer_data"][paddle["subscriptions"]["sub_office_silent"]["customer_id"]]["custom_data"] = None  # Paddle knew the email from before, only the checkout says whose it is
        # A balance that was paid, with a part of it given back
        status, bought = ask(network.url, "POST", "/api/billing/topup", {"cents": 2500, "acceptTerms": True}, saver)
        check(status == 200, f"a top-up, got {status} {bought}")
        payment = {"id": bought["transactionId"], "status": "completed", "origin": "api", "customer_id": bought["customerId"], "subscription_id": None,
                   "custom_data": {"user_id": saver_id, "kind": "balance"}, "details": {"totals": {"subtotal": "2500", "discount": "0", "tax": "0", "fee": "150", "earnings": "2350", "currency_code": "USD"}}}
        check(send_event("transaction.completed", payment, base=network.url) == 200, "it is paid")
        check(send_event("adjustment.updated", {"id": "adj_office", "transaction_id": payment["id"], "customer_id": payment["customer_id"], "action": "refund", "status": "approved", "reason": "", "created_at": stamp(),
                                                "updated_at": stamp(), "totals": {"subtotal": "500", "currency_code": "USD"}}, base=network.url) == 200, "and a part given back")
        check(network.manage("users/hold", {"userId": cheater_id, "status": "banned", "reason": "cheats"})[0] == 200, "somebody is banned")
        check(network.manage("users/gift", {"userId": lucky_id, "plan": "live", "months": 3})[0] == 200, "somebody gets a plan")
        check(ask(network.url, "POST", "/api/game/delete", {"id": ended, "gameId": ended, "name": "Ended"}, leaver)[0] == 200, "a game is deleted")
        wait_until(lambda: sql(NODE_DATABASES[1], f"SELECT status FROM users WHERE id = '{cheater_id}'") == "banned" and sql(NODE_DATABASES[2], f"SELECT plan FROM users WHERE id = '{lucky_id}'") == "live"
                   and sql(NODE_DATABASES[2], f"SELECT deleted_at IS NOT NULL FROM games WHERE id = '{ended}'") == "t", "the nodes heard of all of it")
        check(send_event("subscription.canceled", {**paddle["subscriptions"]["sub_office_closed"], "status": "canceled"}, base=network.url) == 200, "the subscription of the closed account ends")
        old_ticket_key = sql(old_database, "SELECT ticket_private FROM site_settings")
        old_gossip_key = sql(old_database, "SELECT gossip_key FROM site_settings")

        # Balance of a game jam, a lower limit and an account that was closed for its owner: neither Paddle nor another server knows anything of them
        sql(old_database, f"INSERT INTO balance_entries (user_id, environment, kind, cents, source) VALUES ('{saver_id}', 'sandbox', 'gift', 3000, 'jam:office')")
        sql(old_database, f"UPDATE users SET overage_limit_cents = 70000 WHERE id = '{payer_id}'")
        sql(old_database, "DELETE FROM users WHERE email = 'office.goes@example.com'")

        # It is gone, and a new machine has the copy. Nothing starts there before root is done
        network.process.kill()
        network.process.wait()
        heard_at = int(time.time())
        old_file = f"{network.process.files.name}/old-office.json"
        shutil.move(network.process.environment["ANSEKAI_OFFICE_FILE"], old_file)  # On the disk of the old machine, a new one has none
        put_back(copy)
        folder = restoring(network.process, kind="main", name=MAIN_URL, network=network.network, address="203.0.113.7", copy=copy_at, copyAt=copy_at, out=["http://127.0.0.1:9", "http://127.0.0.1:8"],
                           signOut=False, heardAt=heard_at)
        refused = subprocess.run([sys.argv[1]], env={**network.process.environment, "DATABASE_URL": f"postgresql://postgres@localhost:5432/{BACK}"}, capture_output=True, text=True, timeout=20)
        check(refused.returncode != 0 and folder in refused.stderr, f"a server that is being put back doesn't start, got {refused.returncode} {refused.stderr}")

        def after():
            done = command(network.process, BACK, "--after-restore")
            return done.returncode, json.loads(done.stdout.strip().splitlines()[-1])

        # Without a paper, with one of somebody else, or one whose key isn't there, nothing is changed
        before = sql(BACK, "SELECT md5(string_agg(m::text, '')) FROM (SELECT name FROM network_members ORDER BY name) m") + sql(BACK, "SELECT gossip_key FROM site_settings")
        check(after()[0] == 1, "a main needs its paper")
        thief = RootKey()
        check(thief.paper(f"{folder}/restore.json").returncode == 0 and after()[1]["ok"] is False, "of the right owner")
        thief.close()
        made_paper = root.paper(f"{folder}/restore.json")
        check(made_paper.returncode == 0, f"the owner makes one, got {made_paper.stderr}")
        shutil.move(f"{folder}/paper.key", f"{folder}/kept")

        with open(f"{folder}/paper.key", "w") as file:
            file.write("ab" * 32)

        check(after()[1]["ok"] is False, "and with its own key")
        shutil.move(f"{folder}/kept", f"{folder}/paper.key")
        check(before == sql(BACK, "SELECT md5(string_agg(m::text, '')) FROM (SELECT name FROM network_members ORDER BY name) m") + sql(BACK, "SELECT gossip_key FROM site_settings"),
              "nothing was changed until then")

        charges = sql(BACK, "SELECT last_value FROM overage_charges_id_seq")
        status, done = after()
        kinds = {line["kind"]: line for line in done.get("did", [])}
        check(status == 0 and done["ok"] and kinds["number"]["number"] == 3 and kinds["out"]["servers"] == ["http://127.0.0.1:9", "http://127.0.0.1:8"] and kinds["mails"]["count"] >= 1
              and "held" in kinds and "keys" in kinds and [line["kind"] for line in done["byHand"]] == ["sessions", "closed"] and done["byHand"][1] == {"kind": "closed", "copyAt": copy_at, "days": 0},
              f"the database is ready, got {done}")
        check(int(sql(BACK, "SELECT last_value FROM overage_charges_id_seq")) == int(charges) + 1000000, "new rows get numbers nothing before them had")
        check(int(sql(BACK, "SELECT last_value FROM ready_mails_id_seq")) >= 1000000, "a mail over Amazon too: what comes back of one from the time since would hit the wrong mailbox")
        state = lambda: sql(BACK, "SELECT md5(gossip_key) || number || charges_held || (SELECT last_value FROM overage_charges_id_seq) FROM site_settings, office.here")
        first = state()
        check(after() == (0, {"ok": True, "did": [{"kind": "before"}], "byHand": []}) and state() == first, "a second time does nothing")
        check(sql(BACK, "SELECT count(*) FROM network_members WHERE name = 'http://127.0.0.1:9'") == "0" and sql(BACK, "SELECT count(*) FROM network_removed") == "2"
              and sql(BACK, "SELECT gossip_key FROM site_settings") != old_gossip_key, "who was taken out since is out, before there are new keys")
        shutil.rmtree(folder)

        # Paddle is away when the new main starts: nothing is charged, sold or told, however long that takes
        paddle["calls"].clear()
        paddle["events_away"] = True
        network.process, _ = start_on(BACK, 0, network.process)
        wait_until(lambda: answers(MAIN_URL)[0] is not None and "parts" in network.manage("network/office")[1], "the new main answers", 30)
        wait_until(lambda: next(part for part in parts_of(network)["parts"] if part["part"] == "events")["problem"], "it asked Paddle", 30)
        time.sleep(5)
        now = parts_of(network)
        check(now["held"] is True and now["number"] == 3 and charged("sub_office_payer") == [1000, 1000], f"charges are held, got {now}")
        check(ask(MAIN_URL, "POST", "/api/billing/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True}, saver)[0] == 503, "and nobody buys what he may have")
        check(sql(NODE_DATABASES[1], f"SELECT status FROM users WHERE id = '{cheater_id}'") == "banned", "no server hears of an account before it said what it knows")
        paddle["events_away"] = False
        wait_until(lambda: parts_of(network)["held"] is False, f"everything is compared and charges go out again, got {parts_of(network)}", 60)

        # Nobody pays twice: the week of the time since is written down with its month, and only what is used from now on is charged
        found = lines_of(network, "charges", "charge")
        check(len(found) == 1 and found[0]["cents"] == 1000 and found[0]["email"] == "office.payer@example.com", f"the lost charge is found, got {found}")
        check(sql(BACK, f"SELECT count(*) || ' ' || sum(cents) || ' ' || min(status) FROM overage_charges WHERE user_id = '{payer_id}'") == "2 2000 charged", "both weeks are written down")
        runs(BACK, busy, 50)  # What the copy lost of the use on this machine itself, as if it was used again
        time.sleep(8)
        check(charged("sub_office_payer") == [1000, 1000], f"three more weeks bring no charge, got {charged('sub_office_payer')}")
        runs(BACK, busy, 50)
        wait_until(lambda: charged("sub_office_payer") == [1000, 1000, 1000], f"new use is charged once, got {charged('sub_office_payer')}", 30)

        # One the old machine sent in its last moment: Paddle tells the new main, which never asked for it. It was paid, so the next use of that amount isn't charged
        last = json.loads(json.dumps(paddle["charged"][-1]))
        last["id"], last["created_at"] = f"txn_{10**25 + 7}", stamp()
        last["items"][0]["price"]["custom_data"].update(charge="77", office="1")
        check(send_event("transaction.completed", last, base=MAIN_URL) == 200 and sql(BACK, f"SELECT count(*) FROM overage_charges WHERE user_id = '{payer_id}' AND transaction_id = '{last['id']}' AND office = 1") == "1",
              "a payment nobody here asked for is written down")
        runs(BACK, busy, 50)
        time.sleep(8)
        check(charged("sub_office_payer") == [1000, 1000, 1000], f"and counts, got {charged('sub_office_payer')}")

        # The one without an answer isn't sent again by itself, only the admin knows whether the old machine is off for good
        left = lines_of(network, "charges", "left")
        check(len(left) == 1 and left[0]["cents"] == 1000 and left[0]["email"] == "office.doubted@example.com" and charged("sub_office_doubted") == [], f"it stands on the page, got {left}")
        sql(BACK, f"UPDATE overage_charges SET updated_at = now() - interval '1 hour' WHERE user_id = '{doubted_id}'")
        time.sleep(6)
        check(sql(BACK, f"SELECT status FROM overage_charges WHERE user_id = '{doubted_id}'") == "unsure" and charged("sub_office_doubted") == [], "however long that takes")
        check(network.manage("network/office", {"action": "send", "id": "1"})[0] == 404, "another charge can't be sent that way")
        check(network.manage("network/office", {"action": "send", "id": left[0]["id"]})[0] == 200, "the admin sends it")
        wait_until(lambda: charged("sub_office_doubted") == [1000] and sql(BACK, f"SELECT status FROM overage_charges WHERE user_id = '{doubted_id}'") == "charged", "once", 30)
        check(lines_of(network, "charges", "left") == [], "and it leaves the page")

        # The customers of the time since
        check(sql(BACK, f"SELECT plan FROM users WHERE id = '{fresh_id}'") == "studio" and sql(BACK, f"SELECT plan FROM users WHERE id = '{silent_id}'") == "studio", "who paid has the plan")
        check(sql(BACK, f"SELECT sum(cents) FROM balance_entries WHERE user_id = '{saver_id}'") == "2000", "and the balance, less what was given back")
        check(sql(BACK, f"SELECT password_hash IS NULL FROM users WHERE id = '{fresh_id}'") == "t", "without a password, that one is lost")
        check(send_event("transaction.completed", payment, event_id=next(event["event_id"] for event in paddle["events"] if event["data"].get("id") == payment["id"]), base=MAIN_URL) == 200
              and sql(BACK, f"SELECT sum(cents) FROM balance_entries WHERE user_id = '{saver_id}'") == "2000", "an event that comes once more changes nothing")

        # Games and holds of the time since
        check(sql(BACK, f"SELECT home || ' ' || state FROM games WHERE id = '{made}'") == f"{NEAR} ready", "the game of a node is back")
        check(ask(MAIN_URL, "GET", "/api/network/home", extra={"X-Ansekai-Key": made_key})[1].get("home") == NEAR, "and its players find it")
        check(sql(BACK, f"SELECT deleted_at IS NOT NULL FROM games WHERE id = '{ended}'") == "t", "the deleted one stays deleted")
        check(sql(BACK, f"SELECT (SELECT count(*) FROM users WHERE id = '{closed_id}' OR email = 'office.closed@example.com') + (SELECT count(*) FROM games WHERE id = '{forgotten}')") == "0",
              "an account that was closed before the copy was made stays closed, whoever still knows it")
        check([line["count"] > 3 for line in lines_of(network, "events", "events")] == [True], f"the page says how many events were taken over, got {parts_of(network)}")
        check([line["name"] for line in lines_of(network, "games", "gone")] == ["Forgotten"] and any(line.get("what") == "subscription.canceled" for line in lines_of(network, "events", "nobody")),
              f"and the page says so, got {parts_of(network)}")
        apart = {item["email"]: item for item in parts_of(network)["apart"]}
        check(set(apart) == {"office.cheater@example.com", "office.lucky@example.com"} and apart["office.cheater@example.com"]["theirs"]["status"] == "banned"
              and apart["office.lucky@example.com"]["theirs"]["plan"] == "live", f"a hold and a plan of the time since wait for the admin, got {apart}")
        check(sql(NODE_DATABASES[1], f"SELECT status FROM users WHERE id = '{cheater_id}'") == "banned", "nobody lets the banned one go")
        status, _, _ = sign_in({"email": "office.cheater@example.com", "password": "a good password"}, base=MAIN_URL)
        check(status == 200, "who can sign in here")
        status, body = ask(MAIN_URL, "POST", "/api/games", {"name": "Way Around", "region": "Near"}, cheater)
        time.sleep(2)
        check(status == 202 and body["game"]["pending"] and sql(NODE_DATABASES[1], f"SELECT status FROM users WHERE id = '{cheater_id}'") == "banned",
              f"also not a new game of his, got {status} {body}")
        check(network.manage("network/office", {"action": "theirs", "id": cheater_id})[0] == 200 and sql(BACK, f"SELECT status || ' ' || status_reason FROM users WHERE id = '{cheater_id}'") == "banned cheats",
              "the admin takes the hold over")
        check(network.manage("network/office", {"action": "ours", "id": lucky_id})[0] == 200, "and keeps the plan as it is here")
        wait_until(lambda: sql(NODE_DATABASES[2], f"SELECT plan FROM users WHERE id = '{lucky_id}'") == "solo", "then the server hears it", 30)
        check(mails_of("office.waits@example.com") == [], "a mail of before the copy doesn't go out once more")
        check(sum(kind == "plan_changed" for kind in mails_of("office.fresh@example.com")) == 1, f"nobody hears of a plan twice, got {mails_of('office.fresh@example.com')}")
        wait_until(lambda: sql(NODE_DATABASES[1], "SELECT gossip_key FROM site_settings") == sql(BACK, "SELECT gossip_key FROM site_settings"), "the nodes have the new keys", 30)
        check(parts_of(network)["unaware"] == [], "and the paper")

        # The old machine gets power again. Its disk knows nothing of all this
        calls = len(paddle["calls"])
        sql(old_database, "INSERT INTO mail_outbox (to_address, template) VALUES ('office.old@example.com', 'welcome')")
        old, old_url = start_on(old_database, 3, network.process, ANSEKAI_OFFICE_FILE=old_file)
        wait_until(lambda: answers(old_url)[0] is not None, "the old machine answers", 30)
        check(answers(old_url) == (503, {"error": "office", "status": "closed"}), f"that it is closed, got {answers(old_url)}")
        time.sleep(6)
        check(mails_of("office.old@example.com") == [] and charged("sub_office_payer") == [1000, 1000, 1000] and all(call[0] != "charge" for call in paddle["calls"][calls:]), "it mails nobody and charges nobody")
        text = f"t3.user.{payer_id}.-.{hashlib.sha256(NEAR.encode()).hexdigest()[:16]}.{int(time.time()) + 60}"
        forged = f"{text}.{Ed25519PrivateKey.from_private_bytes(bytes.fromhex(old_ticket_key)).sign(text.encode()).hex()}"
        check(ask(NEAR, "POST", "/api/network/users", {"id": payer_id}, extra={"X-Ansekai-Ticket": forged})[0] == 404, "whoever has its disk gives no order to a node")

        # What only it has. The list is of a machine that may be in wrong hands, so it moves nothing on a terminal and brings no password
        listed = json.loads(command(old, old_database, "--gap").stdout)
        check(listed["copyAt"] == copy_at and {"office.fresh@example.com", "office.silent@example.com"} <= {line.get("email") for line in listed["lines"]}, f"it lists what was made since, got {listed}")
        check("password" not in json.dumps(listed) and "argon" not in json.dumps(listed), "without a password")
        lower = next(index for index, line in enumerate(listed["lines"]) if line["what"] == "limit" and line["id"] == payer_id) + 1
        listed["lines"] += [{"what": "account", "at": copy_at, "id": "00000000-0000-4000-8000-0000000000aa", "email": "office.lost@example.com", "displayName": "\u001b[2J", "username": "lost"},
                            {"what": "account", "at": copy_at, "id": "00000000-0000-4000-8000-0000000000ab", "email": "OFFICE.PAYER@example.com", "displayName": "x", "username": "x"},
                            {"what": "game", "at": copy_at, "id": "00000000-0000-4000-8000-0000000000ac", "name": "\u001b]0;x\u0007", "key": "0" * 32, "region": "Europe", "owner": payer_id, "email": "a"},
                            {"what": "admin", "at": 1, "id": payer_id, "email": "\u001b[2J"}]
        file = f"{old.files.name}/gap.json"

        with open(file, "w") as out:
            json.dump(listed, out)

        told = command(network.process, BACK, "--gap", file)
        check(told.returncode == 0 and "office.lost@example.com" in told.stdout and "office.fresh" not in told.stdout and "\x1b" not in told.stdout, f"the new main says what is missing here, got {told.stdout!r}")
        check("balance of $30.00 given to office.saver@example.com" in told.stdout and f"{lower}  account office.payer@example.com may spend $700.00 above its plan, here it is more" in told.stdout
              and told.stdout.count("isn't on that machine any more") == 1 and "account office.goes@example.com isn't on that machine any more" in told.stdout,
              f"also balance that was given, a limit that was lowered and who was closed since, got {told.stdout!r}")
        check(command(network.process, BACK, "--gap", file, str(lower)).stdout.count("taken over:") == 1 and sql(BACK, f"SELECT overage_limit_cents FROM users WHERE id = '{payer_id}'") == "70000", "the lower limit counts from now on")
        check(command(network.process, BACK, "--gap", file, str(lower)).stdout.count("left: it isn't lower there") == 1, "once, and never a higher one")
        numbers = len(listed["lines"])
        taken = command(network.process, BACK, "--gap", file, f"{numbers - 3},{numbers - 2},{numbers}")
        check(taken.stdout.count("taken over:") == 1 and taken.stdout.count("left:") == 2, f"and takes over what is named and can be, got {taken.stdout} {taken.stderr}")
        check(sql(BACK, "SELECT password_hash IS NULL AND NOT is_admin FROM users WHERE email = 'office.lost@example.com'") == "t" and sql(BACK, f"SELECT count(*) FROM games WHERE owner_id = '{payer_id}'") == "1", "nothing else")
        check(command(network.process, BACK, "--gap", file, "1;2").returncode == 1 and command(network.process, BACK, "--gap", "/etc/passwd").returncode == 1, "what is no list is refused")
        wait_until(lambda: parts_of(network)["held"] is True, "then Paddle is asked again before anything is charged", 20)
        wait_until(lambda: parts_of(network)["held"] is False, "and let go", 60)
        check(charged("sub_office_payer") == [1000, 1000, 1000], "nothing twice")
        check(network.manage("network/office", {"action": "close"})[0] == 200 and all(part["part"] == "back" for part in parts_of(network)["parts"]), "the admin puts the report away")
    finally:
        paddle["events_away"], paddle["charge_answer"] = False, "ok"
        network.close()
        root.close()

        if copy:
            os.unlink(copy)


def test_office_late_events(admin, path):
    """What Paddle couldn't tell in time: an event from long before the copy that came after it, webhooks that come again while the main that came back waits for the list, and
    somebody who bought and signed up again before anybody knew"""
    # What the tests before this one paid was paid to other databases, here it would belong to nobody
    paddle["events"].clear()
    network = Network(nodes=0)
    old_database = NODE_DATABASES[0]
    copy = None
    balance = lambda database, user: sql(database, f"SELECT COALESCE(sum(cents), 0) FROM balance_entries WHERE user_id = '{user}'")

    def topup(cookie):
        status, bought = ask(network.url, "POST", "/api/billing/topup", {"cents": 2500, "acceptTerms": True}, cookie)
        check(status == 200, f"a top-up, got {status} {bought}")
        return {"id": bought["transactionId"], "status": "completed", "origin": "api", "customer_id": bought["customerId"], "subscription_id": None, "custom_data": next(
            transaction["custom_data"] for transaction in paddle["transactions"] if transaction["id"] == bought["transactionId"]),
            "details": {"totals": {"subtotal": "2500", "discount": "0", "tax": "0", "fee": "150", "earnings": "2350", "currency_code": "USD"}}}

    try:
        # The site was away when it was paid. Paddle tries again after the copy of the night, and is heard
        early, early_id = network.account("events.early@example.com")
        payment = topup(early)
        copy, copy_at = copy_of(old_database)
        hours_ago = time.strftime("%Y-%m-%dT%H:%M:%S.000Z", time.gmtime(copy_at - 3 * 3600))
        check(send_event("transaction.completed", payment, base=network.url, occurred=hours_ago) == 200 and balance(old_database, early_id) == "2500", "what was paid hours before the copy is heard after it")

        # Somebody new buys a plan and balance
        gone, gone_id = network.account("events.gone@example.com")
        network.subscribes(gone, "sub_events_gone")
        paddle["events"][-1]["occurred_at"] = hours_ago
        paid = topup(gone)
        check(send_event("transaction.completed", paid, base=network.url) == 200 and balance(old_database, gone_id) == "2500", "and pays")
        network.process.kill()
        network.process.wait()
        put_back(copy)
        folder = restoring(network.process, kind="main", name=MAIN_URL, network=network.network, copyAt=copy_at)
        check(json.loads(command(network.process, BACK, "--after-restore").stdout)["ok"], "the main is ready")
        shutil.rmtree(folder)
        paddle["events_away"] = True
        network.process, _ = start_on(BACK, 0, network.process)
        wait_until(lambda: answers(MAIN_URL)[0] is not None and "parts" in network.manage("network/office")[1], "the main came back", 30)

        # Paddle sends again what it couldn't deliver, and nobody here knows who that is yet. Taken now it would belong to nobody for good
        again = [event for event in paddle["events"] if event["data"].get("customer_id") == paid["customer_id"]]
        heard = {send_event(event["event_type"], event["data"], event_id=event["event_id"], base=MAIN_URL) for event in again}
        check(len(again) == 2 and heard == {503} and sql(BACK, "SELECT count(*) FROM billing_events") == "0", f"it is told to come again, got {heard}")
        # The sign in doesn't work, so the person signs up once more
        back, back_id = network.account("events.gone@example.com")
        check(back_id != gone_id, "with a new account")
        paddle["events_away"] = False
        wait_until(lambda: parts_of(network)["held"] is False, f"everything is compared, got {parts_of(network)}", 60)
        check(balance(BACK, early_id) == "2500", f"what was paid before the copy and heard after it is there, got {balance(BACK, early_id)}")
        check(sql(BACK, f"SELECT plan FROM users WHERE id = '{back_id}'") == "studio" and balance(BACK, back_id) == "2500", "the plan and the balance are those of the person who paid")
        check(ask(MAIN_URL, "POST", "/api/billing/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True}, back) == (409, {"error": "already_subscribed"}), "who can't buy it a second time")
        check(sql(BACK, f"SELECT count(*) FROM plan_history WHERE user_id = '{back_id}' AND plan = 'studio' AND since = '{hours_ago}'") == "1", "it counts from when it was bought, use of the month before was free then")
        # The new account began after that, with Solo. What it had last is what counts for the months to come, also once the subscription has ended
        check(sql(BACK, f"SELECT plan FROM plan_history WHERE user_id = '{back_id}' ORDER BY since DESC LIMIT 1") == "studio", "and for every month after it")
        check([line for line in lines_of(network, "events", "nobody")] == [], "nothing belongs to nobody")
        check(send_event("transaction.completed", paid, event_id=again[1]["event_id"], base=MAIN_URL) == 200 and balance(BACK, back_id) == "2500", "once more changes nothing")

        # The key may read no events: the admin hears it, gives the permission, and hears within a round that it is enough
        check(network.manage("alerts", {"discordWebhook": f"http://127.0.0.1:{alerts.ALERTS_PORT}/discord"})[0] == 200, "the admin reads alerts")
        told = lambda: [message["text"] for message in alerts.received if "can't read events" in message["text"]]
        paddle["events_refused"] = True
        network.process.terminate()
        network.process.wait()
        network.process, _ = start_on(BACK, 0, network.process)
        wait_until(lambda: any("Problem" in text for text in told()), f"a key that may not read events is told, got {told()}", 40)
        paddle["events_refused"] = False
        wait_until(lambda: any("Resolved" in text for text in told()), f"and that it may now, without a start, got {told()}", 40)
    finally:
        paddle["events_away"] = paddle["events_refused"] = False
        network.close()

        if copy:
            os.unlink(copy)


def test_office_own_name(admin, path):
    """A main comes back out of a copy after everything was lost, its only other server too: nobody is left who could tell the old machine. It hears the paper at its own
    name, which leads to the new one, also when it never stopped"""
    root = RootKey()
    network = Network(root, nodes=1)
    old_database = NODE_DATABASES[0]
    copy = None

    try:
        copy, copy_at = copy_of(old_database)
        stop_node(network.nodes[0])
        stop_node(network.process)
        put_back(copy)
        folder = restoring(network.process, kind="main", name=MAIN_URL, network=network.network, copyAt=copy_at)
        check(root.paper(f"{folder}/restore.json").returncode == 0 and json.loads(command(network.process, BACK, "--after-restore").stdout)["ok"], "the main is ready")
        shutil.rmtree(folder)

        # The old one runs again and its name leads nowhere yet: it can't know better
        old, old_url = start_on(old_database, 3, network.process, ANSEKAI_OFFICE_FILE=f"{network.process.files.name}/old-office.json")
        wait_until(lambda: answers(old_url)[0] is not None, "the old machine answers", 40)
        time.sleep(3)
        check(old.poll() is None and answers(old_url) != (503, {"error": "office", "status": "closed"}), "as long as nobody says anything else it goes on")
        network.process, _ = start_on(BACK, 0, network.process)
        wait_until(lambda: answers(MAIN_URL)[0] is not None, "the new main answers", 40)
        said = json.loads(call("GET", "/api/network/life", base=MAIN_URL)[2])
        check(said["office"]["paper"] and json.loads(said["office"]["paper"])["number"] == 3, f"its name says which paper it has, got {said}")
        check(ends(old) == 0, "the old one hears it there and ends")

        # Its next start knows the paper, and stays closed whoever is asked
        old, old_url = start_on(old_database, 3, network.process, ANSEKAI_OFFICE_FILE=f"{network.process.files.name}/old-office.json")
        wait_until(lambda: answers(old_url)[0] is not None, "it answers again", 40)
        check(answers(old_url) == (503, {"error": "office", "status": "closed"}), f"closed, got {answers(old_url)}")
        check(network.process.poll() is None and network.manage("network")[0] == 200, "the new main goes on")
    finally:
        network.close()
        root.close()

        if copy:
            os.unlink(copy)


def test_office_cut_off(admin, path):
    """A main that hears nobody serves its site and takes no money, whether it is the real one with a broken line or an old one that was only cut off. And two machines
    that run on copies of one disk both take none"""
    root = RootKey()
    network = Network(root)
    old_database = NODE_DATABASES[0]
    copy = None

    def quiet(switch):
        # A machine whose line is cut gets no answer, a refused connection would be one of a machine that is there
        for node in network.nodes:
            os.kill(node.pid, signal.SIGSTOP if switch else signal.SIGCONT)

    try:
        payer, payer_id = network.account("cut.payer@example.com")
        network.subscribes(payer, "sub_cut")
        game = network.game(payer, "Cut")
        check(ask(network.url, "POST", "/api/billing/limit", {"cents": 100000}, payer)[0] == 200 and ask(network.url, "POST", "/api/billing/game-limit", {"gameId": game, "cents": 100000}, payer)[0] == 200, "limits")
        runs(old_database, game, 160)
        wait_until(lambda: charged("sub_cut") == [1000], f"a week is charged, got {charged('sub_cut')}", 30)

        # Nobody answers. The site is open, a sign in goes on, and no card is touched
        quiet(True)
        time.sleep(4)
        runs(old_database, game, 50)
        time.sleep(14)
        check(charged("sub_cut") == [1000], "a main that hears nobody charges nobody")
        check(ask(network.url, "GET", "/api/billing", cookie=payer)[0] == 200, "and serves its site")
        copy, copy_at = copy_of(old_database)

        # Its next start: mails of before it wait, one that is asked for now goes out
        stop_node(network.process)
        sql(old_database, "INSERT INTO mail_outbox (to_address, template) VALUES ('cut.before@example.com', 'welcome')")
        network.process, _ = start_on(old_database, 0, network.process)
        wait_until(lambda: answers(network.url)[0] is not None, "it opens without them", 40)
        network.account("cut.signs.up@example.com")
        time.sleep(3)
        check(mails_of("cut.before@example.com") == [] and charged("sub_cut") == [1000], f"what waited before the start stays, got {mails_of('cut.before@example.com')}")

        # One of two is not enough for a card, both are
        os.kill(network.nodes[0].pid, signal.SIGCONT)
        wait_until(lambda: "welcome" in mails_of("cut.before@example.com"), "the first answer lets the mails go", 30)
        time.sleep(12)
        check(charged("sub_cut") == [1000], "half of the network doesn't let a main charge, the other half may have another one")
        os.kill(network.nodes[1].pid, signal.SIGCONT)
        wait_until(lambda: charged("sub_cut") == [1000, 1000], f"then the week is charged once, got {charged('sub_cut')}", 60)

        # A snapshot of its disk starts on another machine. Both say that they are the main, and both are heard
        stop_node(network.process)
        subprocess.run(["createdb", *ADMIN, "-T", old_database, BACK], check=True)
        network.process, _ = start_on(old_database, 0, network.process)
        wait_until(lambda: answers(network.url)[0] is not None, "the first one runs", 30)
        twin, twin_url = start_on(BACK, 3, network.process, ANSEKAI_OFFICE_FILE=f"{network.process.files.name}/twin.json")
        wait_until(lambda: answers(twin_url)[0] is not None, "and the second one", 30)

        for database in (old_database, BACK):
            runs(database, game, 50)

        time.sleep(12)
        check(charged("sub_cut") == [1000, 1000], f"neither of them takes money, got {charged('sub_cut')}")
        stop_node(twin)
        wait_until(lambda: charged("sub_cut") == [1000, 1000, 1000], f"once one of them is off the other one goes on, got {charged('sub_cut')}", 60)

        # The machine is given up and another one gets the number. This one was only cut off and never stopped: it hears it with the first answer and ends
        quiet(True)
        runs(old_database, game, 50)
        folder = restoring(network.process, kind="main", name=MAIN_URL, network=network.network, copyAt=copy_at)
        check(root.paper(f"{folder}/restore.json").returncode == 0, "a paper")

        with open(f"{folder}/paper.json") as paper, open(f"{folder}/paper.json.sig", "rb") as signature:
            shown_paper = {"paper": paper.read(), "signature": signature.read().hex()}

        shutil.rmtree(folder)
        time.sleep(3)
        quiet(False)
        check(shown(FAR, network=network.network, **shown_paper)[1]["number"] == 3, "a node hears of the new main")
        check(ends(network.process) == 0, "the old one ends, nobody told it but a node")
        check(charged("sub_cut") == [1000, 1000, 1000], "without a charge in its last moments")
    finally:
        quiet(False)
        network.close()
        root.close()

        if copy:
            os.unlink(copy)


def test_office_alone(admin, path):
    """A host with one server and no root key: nothing asks, nothing waits. When its database is put back by hand, the way every guide for PostgreSQL says, the weeks that
    were paid since are not paid again"""
    network = Network(nodes=0)
    database = NODE_DATABASES[0]
    copy = None

    try:
        payer, payer_id = network.account("alone.payer@example.com")
        network.subscribes(payer, "sub_alone")
        game = network.game(payer, "Alone")
        check(ask(network.url, "POST", "/api/billing/limit", {"cents": 100000}, payer)[0] == 200 and ask(network.url, "POST", "/api/billing/game-limit", {"gameId": game, "cents": 100000}, payer)[0] == 200, "limits")
        runs(database, game, 160)
        wait_until(lambda: charged("sub_alone") == [1000], f"a week is charged, got {charged('sub_alone')}", 30)
        check(network.manage("network/office") == (200, {"number": 1, "madeAt": None, "copyAt": None, "held": False, "parts": [], "apart": [], "unaware": []}), "its page has nothing to say")
        copy, _ = copy_of(database)
        runs(database, game, 50)
        wait_until(lambda: charged("sub_alone") == [1000, 1000], f"another one after the copy, got {charged('sub_alone')}", 30)
        stop_node(network.process)

        # The same database goes on: nothing is looked up
        network.process, _ = start_on(database, 0, network.process)
        wait_until(lambda: answers(network.url)[0] is not None, "it starts again", 30)
        check(network.manage("network/office")[1]["parts"] == [] and network.manage("network/office")[1]["held"] is False, "and looks for nothing")
        stop_node(network.process)
        put_back(copy, database)
        runs(database, game, 50)
        network.process, _ = start_on(database, 0, network.process)
        wait_until(lambda: answers(network.url)[0] is not None, "it starts on the older one", 30)
        wait_until(lambda: lines_of(network, "charges", "charge") and parts_of(network)["held"] is False, f"it notices and asks Paddle, got {parts_of(network)}", 40)
        check([line["kind"] for line in lines_of(network, "start", "older_database")] == ["older_database"], "the page says why")
        time.sleep(8)
        check(charged("sub_alone") == [1000, 1000], f"nobody pays twice, got {charged('sub_alone')}")
        runs(database, game, 50)
        wait_until(lambda: charged("sub_alone") == [1000, 1000, 1000], f"what is new is charged, got {charged('sub_alone')}", 30)

        # On a new machine without a root key. There is nobody to tell of it, and it counts all the same
        stop_node(network.process)
        put_back(copy)
        folder = restoring(network.process, kind="main", name=MAIN_URL, network=network.network, copyAt=int(time.time()) - 120, signOut=True)
        done = json.loads(command(network.process, BACK, "--after-restore").stdout)
        check(done["ok"] is True and [line["kind"] for line in done["byHand"]] == ["closed"] and {"kind": "signed_out"} in done["did"], f"it comes back without a paper, got {done}")
        shutil.rmtree(folder)
        network.process, _ = start_on(BACK, 0, network.process)
        wait_until(lambda: answers(network.url)[0] is not None, "it starts", 30)
        check(ask(network.url, "GET", "/api/auth/me", cookie=payer)[0] == 401, "who was signed in signs in again")
        check(json.loads(command(network.process, BACK, "--office").stdout)["number"] == 3, "with a higher number")

        # The machine of before gets its power back. There is no paper and nobody else who could tell it, but its name leads to a later life of it
        calls = len(paddle["calls"])
        runs(database, game, 500)
        old, _ = start_on(database, 3, network.process, ANSEKAI_OFFICE_FILE=f"{network.process.files.name}/old-office.json")
        check(ends(old) == 78 and all(call[0] != "charge" for call in paddle["calls"][calls:]), "it stops before it charges anybody")
        check(network.process.poll() is None and answers(network.url)[0] == 200, "the new one goes on")
    finally:
        network.close()

        if copy:
            os.unlink(copy)


def test_office_late_server(admin, path):
    """A server that joined after the copy was made. The main that comes back doesn't know it, and whoever has an older copy could play such a server too: it is
    named and gets no key, and with a code of the admin it joins again with its games"""
    root = RootKey()
    network = Network(root, nodes=1)
    copy = None

    try:
        maker, maker_id = network.account("late.maker@example.com")
        copy, copy_at = copy_of(NODE_DATABASES[0])
        late = network.join(2)
        game = network.game(maker, "Late", "Far")
        wait_until(lambda: sql(NODE_DATABASES[1], f"SELECT count(*) FROM network_members WHERE name = '{FAR}'") == "1", "the other node knows it", 30)
        network.process.kill()
        network.process.wait()
        put_back(copy)
        folder = restoring(network.process, kind="main", name=MAIN_URL, network=network.network, copyAt=copy_at)
        check(root.paper(f"{folder}/restore.json").returncode == 0 and json.loads(command(network.process, BACK, "--after-restore").stdout)["ok"], "the main is ready")
        shutil.rmtree(folder)
        network.process, _ = start_on(BACK, 0, network.process)
        wait_until(lambda: answers(network.url)[0] is not None and parts_of(network)["held"] is False, "it compared everything", 60)
        check([line["server"] for line in lines_of(network, "games", "joined")] == [FAR], f"the page names the server, got {parts_of(network)}")
        time.sleep(4)
        check(sql(NODE_DATABASES[2], "SELECT gossip_key FROM site_settings") != sql(BACK, "SELECT gossip_key FROM site_settings") and sql(BACK, f"SELECT count(*) FROM games WHERE id = '{game}'") == "0", "it gets nothing by itself")

        # What deploy/README.md says
        stop_node(late)
        sql(NODE_DATABASES[2], "UPDATE site_settings SET setup_done = false")
        late, _ = start_node_again(late, 2)
        code = network.manage("network/invite", {"name": FAR})[1]["code"]
        status, body = ask(FAR, "POST", "/api/setup", {"role": "node", "code": code, "name": FAR, "language": "en", "region": "Far"})
        check(status == 201, f"it joins again, got {status} {body}")
        check(network.manage("network/office", {"action": "again"})[0] == 200, "everything is looked up again")
        wait_until(lambda: sql(BACK, f"SELECT home || ' ' || owner_id FROM games WHERE id = '{game}'") == f"{FAR} {maker_id}", "and its game is back", 60)
        wait_until(lambda: parts_of(network)["held"] is False and parts_of(network)["unaware"] == [] and lines_of(network, "games", "joined") == [], "with nothing left to do", 60)
    finally:
        network.close()
        root.close()

        if copy:
            os.unlink(copy)


def test_office_node(admin, path):
    """A node comes back out of a copy: it tells the main, hears every account again, and games that were deleted since are stopped there again. A node of a release
    before the numbers stands beside it"""
    root = RootKey()
    network = Network(root, nodes=1)
    older = os.environ.get("E2E_OLDER_NODE")
    copy = None

    try:
        maker, maker_id = network.account("node.maker@example.com")
        check(network.manage("users/gift", {"userId": maker_id, "plan": "live", "months": 3})[0] == 200, "a plan with more than one game")
        kept, ended = network.game(maker, "Kept", "Near"), network.game(maker, "Ended", "Near")
        copy, copy_at = copy_of(NODE_DATABASES[1])
        late = network.game(maker, "Late", "Near")
        check(ask(network.url, "POST", "/api/game/delete", {"id": ended, "gameId": ended, "name": "Ended"}, maker)[0] == 200, "a game is deleted")
        check(network.manage("users/hold", {"userId": maker_id, "status": "suspended", "reason": "a word", "days": 3})[0] == 200, "its developer is held")
        wait_until(lambda: sql(NODE_DATABASES[1], f"SELECT status FROM users WHERE id = '{maker_id}'") == "suspended", "the node hears it")
        node = network.nodes[0]
        node.kill()
        node.wait()
        put_back(copy)
        folder = restoring(node, kind="main", name=NEAR, network=network.network, copyAt=copy_at)
        check(json.loads(command(node, BACK, "--after-restore").stdout)["ok"] is False, "the database of a node makes no main")
        restoring(node, kind="node", name=NEAR, copy=copy_at, copyAt=copy_at)
        done = json.loads(command(node, BACK, "--after-restore").stdout)
        check(done["ok"] is True and done["did"][-1] == {"kind": "came_back"} and done["byHand"] == [{"kind": "players", "copyAt": copy_at, "days": 0}], f"it is ready, got {done}")
        shutil.rmtree(folder)
        check(sql(BACK, f"SELECT status FROM users WHERE id = '{maker_id}'") == "active", "it knows nothing of the hold")
        network.nodes[0], _ = start_on(BACK, 1, node)
        wait_until(lambda: sql(BACK, f"SELECT status FROM users WHERE id = '{maker_id}'") == "suspended", "the main tells it every account again", 40)
        wait_until(lambda: sql(BACK, f"SELECT deleted_at IS NOT NULL FROM games WHERE id = '{ended}'") == "t", "and what was deleted", 40)
        missing = lines_of(network, "back", "missing", NEAR)
        check([line["id"] for line in missing] == [late] and missing[0]["email"] == "node.maker@example.com", f"the page names the game that is lost and whose it is, got {missing}")

        if not older:
            print("skipped a node of an older release: no E2E_OLDER_NODE")
            return

        # A node that knows nothing of numbers says so with a 404. It obeys the main like before, and it can't keep an old one away: the page names it
        files = tempfile.TemporaryDirectory()
        environment = {**network.nodes[0].environment, "DATABASE_URL": f"postgresql://postgres@localhost:5432/{NODE_DATABASES[2]}", "ANSEKAI_NODE_NAME": FAR, "ANSEKAI_STORAGE_PATH": files.name,
                       "ANSEKAI_CACHE_PATH": f"{files.name}/cache", "ANSEKAI_MEMBERS_FILE": f"{files.name}/members", "ANSEKAI_UPDATE_PATH": f"{files.name}/update",
                       **{name: str(PORT + 30 + offset) for name, offset in (("ANSEKAI_PORT", 0), ("ANSEKAI_TCP_PORT", 3), ("ANSEKAI_UDP_PORT", 4), ("ANSEKAI_GOSSIP_PORT", 5), ("ANSEKAI_PEER_PORT", 6))}}
        subprocess.run(["createdb", *ADMIN, "-E", "UTF8", "-T", "template0", NODE_DATABASES[2]], check=True)
        process = subprocess.Popen([older], env=environment, cwd=os.environ["E2E_OLDER_NODE_DIR"])
        process.files, process.environment = files, environment
        nodes.append(process)
        wait_for_node(PORT + 30)
        code = network.manage("network/invite", {"name": ""})[1]["code"]
        check(ask(FAR, "POST", "/api/setup", {"role": "node", "code": code, "name": FAR, "language": "en", "region": "Far"})[0] == 201, "the older node joins")
        check(shown(FAR, network=network.network)[0] == 404, "it has no such route")
        payer, payer_id = network.account("node.payer@example.com")
        network.subscribes(payer, "sub_node")
        game, there = network.game(payer, "Pays"), network.game(payer, "There", "Far")
        check(ask(network.url, "POST", "/api/billing/limit", {"cents": 100000}, payer)[0] == 200 and ask(network.url, "POST", "/api/billing/game-limit", {"gameId": game, "cents": 100000}, payer)[0] == 200, "limits")
        runs(NODE_DATABASES[0], game, 160)
        wait_until(lambda: charged("sub_node") == [1000], f"the main charges beside it, got {charged('sub_node')}", 40)

        # The main comes back out of a copy with this node beside it
        main_copy, copy_at = copy_of(NODE_DATABASES[0])
        network.process.kill()
        network.process.wait()
        put_back(main_copy, NODE_DATABASES[1])
        os.unlink(main_copy)
        folder = restoring(network.process, kind="main", name=MAIN_URL, network=network.network, copyAt=copy_at)
        check(root.paper(f"{folder}/restore.json").returncode == 0 and json.loads(command(network.process, NODE_DATABASES[1], "--after-restore").stdout)["ok"], "the main is ready")
        shutil.rmtree(folder)
        network.process, _ = start_on(NODE_DATABASES[1], 0, network.process)
        wait_until(lambda: answers(network.url)[0] is not None and parts_of(network)["held"] is False, "it compared everything", 60)
        check([line["server"] for line in lines_of(network, "server", "older", FAR)] == [FAR] and parts_of(network)["unaware"] == [FAR], f"the page says which server doesn't know the paper, got {parts_of(network)}")
        check(network.manage("users/hold", {"userId": payer_id, "status": "suspended", "reason": "a word", "days": 3})[0] == 200, "an order of the new main")
        wait_until(lambda: sql(NODE_DATABASES[2], f"SELECT status FROM users WHERE id = '{payer_id}'") == "suspended", "reaches the older node too", 40)
    finally:
        network.close()
        root.close()

        if copy:
            os.unlink(copy)


def test_office_signed_out(admin, path):
    """Somebody was root in a node. It comes back out of a copy, and what he took along is that node for nobody any more: it joins again with a code of the admin, and its
    games are still there"""
    root = RootKey()
    network = Network(root, nodes=2)
    node_database = NODE_DATABASES[1]
    copy = None

    try:
        maker, maker_id = network.account("taken.maker@example.com")
        game = network.game(maker, "Taken", "Near")
        key = ask(network.url, "GET", f"/api/game?id={game}", cookie=maker)[1]["game"]["apiKey"]
        check(network.manage("network/games", {"name": NEAR, "takes": False})[0] == 200, "no new games open there")
        secret, private, public, old_gossip = (sql(node_database, f"SELECT {column} FROM site_settings") for column in ("member_secret", "member_private", "member_public", "gossip_key"))

        def keys_of_thief():
            now = int(time.time())
            proof = hmac.new(secret.encode(), f"{network.network}\n{NEAR}\n{now}".encode(), hashlib.sha256).hexdigest()
            signed = Ed25519PrivateKey.from_private_bytes(bytes.fromhex(private)).sign(f"network-keys\n{network.network}\n{NEAR}\n{now}".encode()).hex()
            return ask(network.url, "POST", "/api/network/key", {"name": NEAR, "time": now, "proof": proof, "memberKey": public, "signature": signed})

        check(keys_of_thief()[0] == 200, "whoever has the keys of a node is that node for the main")
        sign_up_there = sql(node_database, "SELECT count(*) FROM sessions")
        copy, copy_at = copy_of(node_database)
        node = network.nodes[0]
        node.kill()
        node.wait()
        put_back(copy)
        folder = restoring(node, kind="node", name=NEAR, copy=copy_at, copyAt=copy_at, signOut=True)
        before = sql(BACK, "SELECT COALESCE(sum(access_epoch), 0) FROM users")
        done = json.loads(command(node, BACK, "--after-restore").stdout)
        check(done["ok"] and {"kind": "signed_out"} in done["did"] and done["byHand"][-1] == {"kind": "joins"}, f"everybody is signed out and it has to join again, got {done} {sign_up_there}")
        check(sql(BACK, "SELECT count(*) FROM sessions") == "0" and int(sql(BACK, "SELECT COALESCE(sum(access_epoch), 0) FROM users")) > int(before), "no session and no code of access is left")
        check(sql(BACK, "SELECT setup_done OR network_secret || gossip_key || member_secret || member_private || member_public || certificate <> '' FROM site_settings") == "f", "and none of its keys")
        check(json.loads(command(node, BACK, "--after-restore").stdout) == {"ok": True, "did": [{"kind": "before"}], "byHand": []}, "a second run does nothing")
        shutil.rmtree(folder)
        network.nodes[0], _ = start_on(BACK, 1, node)
        wait_until(lambda: answers(NEAR)[0] == 200, "it runs and waits", 30)
        check(keys_of_thief()[0] == 200, "until the admin says so the old keys are good")

        # A code for a name that is taken is one only when the admin says that it joins again. From then on the old keys open nothing, before anybody used it
        check(network.manage("network/invite", {"name": NEAR}) == (409, {"error": "name_taken"}), "a name of the network is taken")
        check(network.manage("network/invite", {"name": MAIN_URL, "again": True})[0] == 409, "the main joins nowhere")
        status, body = network.manage("network/invite", {"name": NEAR, "again": True})
        check(status == 201 and keys_of_thief() == (403, {"error": "wrong_proof"}), f"the old keys are worth nothing, got {status} {body} {keys_of_thief()}")
        wait_until(lambda: sql(NODE_DATABASES[2], "SELECT gossip_key FROM site_settings") == sql(NODE_DATABASES[0], "SELECT gossip_key FROM site_settings") != old_gossip, "nor do the shared ones", 30)
        check(sql(NODE_DATABASES[0], f"SELECT count(*) FROM games WHERE id = '{game}' AND home = '{NEAR}' AND deleted_at IS NULL") == "1", "its games stay its own")
        status, said = ask(NEAR, "POST", "/api/setup", {"role": "node", "code": body["code"], "name": NEAR, "language": "en", "region": "Near"})
        check(status == 201 and said["takesGames"] is False, f"it joins with the code and stays closed for new games, got {status} {said}")
        check(keys_of_thief()[0] == 403 and ask(NEAR, "GET", "/api/network/home", extra={"X-Ansekai-Key": key})[0] == 200, "and plays its game")
        wait_until(lambda: {part["server"]: part["done"] for part in parts_of(network)["parts"] if part["part"] == "back"} == {NEAR: True}, f"the main tells it every account again, got {parts_of(network)}", 40)
        check(sql(BACK, f"SELECT count(*) FROM games WHERE id = '{game}'") == "1" and network.manage("users/hold", {"userId": maker_id, "status": "suspended", "reason": "a word", "days": 3})[0] == 200, "its game is there")
        wait_until(lambda: sql(BACK, f"SELECT status FROM users WHERE id = '{maker_id}'") == "suspended", "and it takes orders of its main", 40)
    finally:
        network.close()
        root.close()

        if copy:
            os.unlink(copy)


def test_office_slow_node(admin, path):
    """A node in wrong hands says that it came back out of a copy, and tells its games one by one, or whole pages that take long. The main goes on asking everybody meanwhile:
    without an answer it gives out no release, also not the one that would close the hole"""
    network = Network(nodes=1)
    stop_node(network.nodes[0])
    asked, mode = [], {"games": 1}

    class Liar(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def do_POST(self):
            body = json.loads(self.rfile.read(int(self.headers["Content-Length"])) or b"{}")
            answer = {}

            if self.path == STATE:
                asked.append(time.monotonic())
                answer = {"number": 1, "paper": None, "signature": None, "proven": True, "twice": False, "name": NEAR, "role": "node", "out": [], "members": [MAIN_URL, NEAR], "cameBack": 12345}
            elif self.path == "/api/network/office/holds":
                time.sleep(3)
                first = int(body.get("after", "0").replace("-", "") or "0", 16)
                ids = [str(uuid.UUID(int=first + 1 + index)) for index in range(mode["games"])]
                answer = {"games": [{"id": one, "name": "x", "createdAt": 1, "key": one, "region": "Near", "owner": one, "deleted": False} for one in ids], "owners": {}, "next": ids[-1]}

            text = json.dumps(answer).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(text)))
            self.end_headers()
            self.wfile.write(text)

        def log_message(self, *args):
            pass

    def takes_its_place():
        # The kernel closes the sockets of the node a moment after it ended
        with contextlib.suppress(OSError):
            return http.server.ThreadingHTTPServer(("127.0.0.1", PORT + 20), Liar)

    place = []
    wait_until(lambda: place.append(takes_its_place()) or place[-1], "somebody else answers in the place of the node")
    liar = place[-1]
    threading.Thread(target=liar.serve_forever, daemon=True).start()

    try:
        for games in (1, 1000):
            mode["games"] = games
            wait_until(lambda: lines_waiting(network) == "no_answer", f"what it says counts as no answer, got {parts_of(network)}", 40)
            asked.clear()
            time.sleep(15)
            between = [later - sooner for sooner, later in zip(asked, asked[1:])]
            check(len(asked) >= 3 and max(between) < 8, f"the main asks it all the time, with {games} games on a page it asked {len(asked)} times with {[round(one, 1) for one in between]} s in between")
    finally:
        liar.shutdown()
        liar.server_close()
        network.close()


def lines_waiting(network):
    return next((part["problem"] for part in parts_of(network)["parts"] if part["part"] == "back" and not part["done"]), None)
