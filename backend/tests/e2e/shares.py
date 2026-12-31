"""What accounts use on the servers of a network that has no ScyllaDB: every server tells the main, the main tells the others, and nobody is believed blindly."""
import functools
import json
import pathlib
import re
import signal
import subprocess
import sys
import threading
import time
import uuid

import alerts
from harness import *  # noqa: F401,F403
from members import Member
from network import member_call, signed_by

EVERYBODY = "00000000-0000-0000-0000-000000000000"
MONTH = "to_char(now() AT TIME ZONE 'UTC', 'YYYY-MM')"


def soon(condition, what, seconds=60):
    ending = time.time() + seconds

    while time.time() < ending:
        if condition():
            return

        time.sleep(0.3)

    check(False, what() if callable(what) else what)


def month_now():
    return main_sql(f"SELECT {MONTH}")


def node3_sql(text):
    return sql(NODE_DATABASES[2], text)


def account_of(cookie):
    return json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]["id"]


def counted(user, server=None, what="runs"):
    """What has a price of an account in this month, on one server or on all."""
    where = f"AND server = '{server}'" if server is not None else ""
    return float(main_sql(f"SELECT COALESCE(sum((counted -> 'sandbox' ->> '{what}')::float8), 0) FROM overage_use WHERE user_id = '{user}' AND month = {MONTH} {where}"))


def seen(user, server, what="runs"):
    return float(main_sql(f"SELECT COALESCE(max((seen ->> '{what}')::float8), 0) FROM overage_use WHERE user_id = '{user}' AND month = {MONTH} AND server = '{server}'"))


def counts(server):
    return main_sql(f"SELECT counts_from IS NOT NULL FROM billing_servers WHERE server = '{server}'") == "t"


def rules_of(user):
    return json.loads(main_sql(f"SELECT spend_rules FROM users WHERE id = '{user}'"))


def add_runs(ask, game, millions):
    ask(f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{game}', date_trunc('month', now() AT TIME ZONE 'UTC')::date, {millions}000000) "
        "ON CONFLICT (game_id, month) DO UPDATE SET runs = plugin_usage.runs + EXCLUDED.runs")


def set_payments(admin, path, **values):
    status, _, text = call("POST", "/api/admin/payments", values, cookie=admin, extra={"X-Ansekai-Admin": path})
    check(status == 200, f"the admin sets payments to {values}, got {status} {text}")


def turn_payments(admin, path):
    set_payments(admin, path, enabled=True)
    soon(lambda: main_sql("SELECT started_at IS NOT NULL FROM billing_spans WHERE ended_at IS NULL") == "t", "use is counted")


def use_page(admin, path):
    status, _, text = call("GET", "/api/admin/network/usage", cookie=admin, extra={"X-Ansekai-Admin": path})
    check(status == 200, f"the use on the Network page, got {status} {text}")
    return json.loads(text)


def decided(admin, path, row, through):
    asked = {"server": row["server"], "account": row["account"]["id"], "kind": row["kind"], "dollars": row["dollars"], "through": through}
    return call("POST", "/api/admin/network/usage/decide", asked, cookie=admin, extra={"X-Ansekai-Admin": path})[0]


def leave(admin, path, name):
    main_sql(f"UPDATE games SET deleted_at = now(), home_stopped = true WHERE home = '{name}' AND deleted_at IS NULL")
    call("POST", "/api/admin/network/remove", {"name": name, "forget": True}, cookie=admin, extra={"X-Ansekai-Admin": path})


def hear_alerts(admin, path, on=True):
    status, _, text = call("POST", "/api/admin/alerts", {"discordWebhook": f"http://127.0.0.1:{alerts.ALERTS_PORT}/discord" if on else ""}, cookie=admin, extra={"X-Ansekai-Admin": path})
    check(status == 200, f"the alerts go to the tests, got {status} {text}")


def restart_main():
    process = server_process["process"]
    process.terminate()
    process.wait()
    fresh = subprocess.Popen([sys.argv[1]], env=server_environment)
    server_process["pid"], server_process["process"] = fresh.pid, fresh
    wait_for_server()


def without_scylla(test):
    """The main and its nodes run without a ScyllaDB in this test, also when the run has one."""

    @functools.wraps(test)
    def run(*arguments):
        if not WITH_SCYLLA:
            return test(*arguments)

        server_environment["ANSEKAI_SCYLLA_HOSTS"] = ""
        restart_main()

        try:
            return test(*arguments)
        finally:
            stop_nodes()
            server_environment["ANSEKAI_SCYLLA_HOSTS"] = "127.0.0.1"
            restart_main()

    return run


@without_scylla
def test_use_over_main(admin, path):
    """Three servers: one bill and one plan for all of them, whoever is asked, also after a restart and while the main is away."""
    turn_payments(admin, path)
    owner = new_account("shares.owner@example.com")
    user = account_of(owner)
    give_plan(owner, "studio")  # Five games, twenty dollars and ten million runs
    here = json.loads(create_game(owner, "Shares Here")[2])["game"]["id"]
    nodes_of = []

    try:
        # The first and the third one: test_network took the second one out, and its name never comes back
        for index, region in ((0, "West"), (2, "East")):
            name = f"http://127.0.0.1:{PORT + 10 * (index + 1)}"
            code = forget_member(admin, path, name)
            process, url = start_node(index)
            status, _, text = call("POST", "/api/setup", {"role": "node", "code": code, "name": url, "language": "en", "region": region}, base=url)
            check(status == 201, f"the node joins, got {status} {text}")
            nodes_of.append((process, url))

        west, east = (url for _, url in nodes_of)

        def far_game(called, region, ask):
            made = []
            soon(lambda: (answer := call("POST", "/api/games", {"name": called, "region": region}, cookie=owner))[0] == 201 and made.append(json.loads(answer[2])["game"]["id"]) is None, f"a game in {region}")
            soon(lambda: ask(f"SELECT count(*) FROM games WHERE id = '{made[0]}'") == "1", "the node has it")
            return made[0]

        in_west, in_east = far_game("Shares West", "West", node_sql), far_game("Shares East", "East", node3_sql)

        # A server that never told anything is left out of the limits until its first whole round was seen, then everything new on it has a price
        soon(lambda: counts(west) and counts(east), "both count", 90)
        soon(lambda: not {west, east} & set(rules_of(user).get("waiting", {west: 0})), lambda: f"none of them waits, got {rules_of(user)}")  # Members of other tests that are away may
        check(counted(user) == 0, "nothing was used yet")
        add_runs(main_sql, here, 40)
        add_runs(node_sql, in_west, 60)
        add_runs(node3_sql, in_east, 80)
        soon(lambda: counted(user) == 180000000, lambda: f"180 million runs on three servers, got {counted(user)}", 90)
        check([counted(user, server) for server in (MAIN_NAME, west, east)] == [40000000, 60000000, 80000000], "each under its own name")
        check(main_sql(f"SELECT DISTINCT counted::text FROM overage_use WHERE user_id = '{user}' AND server = ''") == "{}", "the empty name of the release before has no price")

        # Ten million are free, the rest costs twenty cents a million, and every server says so. The numbers of the page are read on the home of the game
        def spent(game):
            return json.loads(call("GET", f"/api/game/usage?id={game}", cookie=owner)[2])["bill"]["spentDollars"]

        soon(lambda: all(abs(spent(game) - 34) < 0.001 for game in (here, in_west, in_east)), lambda: f"the same bill everywhere, got {[spent(game) for game in (here, in_west, in_east)]}")

        # The plan has twenty dollars and there is no balance: no server used that much alone, together they did, so all of them hold back
        key = {"X-Ansekai-Key": game_detail(owner, in_east)["apiKey"]}
        near_key = {"X-Ansekai-Key": game_detail(owner, here)["apiKey"]}
        soon(lambda: call("POST", "/api/realtime/get", {"path": "x"}, extra=key, base=east)[0] == 403, "the game in the east is held back", 40)
        soon(lambda: call("POST", "/api/realtime/get", {"path": "x"}, extra=near_key)[0] == 403, "and so is the one of the main", 40)

        # The regions a game picks on its home stand on the main too, only what the network has
        check(call("POST", "/api/game/rooms/regions", {"gameId": in_west, "regions": ["East"]}, cookie=owner)[0] == 200, "the game picks a region on its home")
        soon(lambda: main_sql(f"SELECT room_regions FROM games WHERE id = '{in_west}'") == "{East}", lambda: f"the main knows it, got {main_sql(f'''SELECT room_regions FROM games WHERE id = '{in_west}' ''')}")

        # The main starts again: nothing comes twice, and use of now still counts
        restart_main()
        time.sleep(12)
        check(counted(user) == 180000000, f"180 million after a start, got {counted(user)}")
        add_runs(node_sql, in_west, 1)
        soon(lambda: counted(user) == 181000000, lambda: f"and one more, got {counted(user)}", 60)
        stopped = stop_node_at(nodes_of, 0)
        node_sql(f"UPDATE games SET room_regions = '{{}}' WHERE id = '{in_west}'")
        node, _ = start_node_again(stopped, 0)
        nodes_of[0] = (node, west)
        time.sleep(12)
        check(counted(user) == 181000000, f"the same after a start of a node, got {counted(user)}")
        soon(lambda: main_sql(f"SELECT room_regions FROM games WHERE id = '{in_west}'") == "{}", "a game that went back to its own region is heard of, also when the node started since")
        check(call("POST", "/api/game/rooms/regions", {"gameId": in_west, "regions": ["East"]}, cookie=owner)[0] == 200, "it picks the other one again")
        soon(lambda: main_sql(f"SELECT room_regions FROM games WHERE id = '{in_west}'") == "{East}", "and the main has it")

        # The plan has one room for all servers: full in the west it is full everywhere. Deleting always goes
        limit = int(json.loads(call("GET", f"/api/game/usage?id={here}", cookie=owner)[2])["storage"]["accountLimit"])
        node_sql(f"UPDATE users SET storage_bytes = {limit - 3000} WHERE id = '{user}'")
        used = lambda game: json.loads(call("GET", f"/api/game/usage?id={game}", cookie=owner)[2])["storage"]["accountUsed"]
        soon(lambda: used(here) >= limit - 3000 and used(in_east) >= limit - 3000, lambda: f"the others know what is kept in the west, got {used(here)} and {used(in_east)}")
        check(call("POST", "/api/game/auth-method", {"gameId": here, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "players")
        home_key = {"X-Ansekai-Key": game_detail(owner, here)["apiKey"]}
        player = json.loads(call("POST", "/api/players/register", {"email": "saver@example.com", "password": "a good password"}, extra=home_key)[2])["token"]
        save = lambda size: call("POST", "/api/data/set", {"key": "save", "value": "x" * size}, extra={**home_key, "Authorization": f"Bearer {player}"})
        status, _, text = save(5000)
        check(status == 403 and json.loads(text)["error"] == "storage_full", f"a save over the room that is left, got {status} {text}")
        check(save(1000)[0] == 200, "a small one fits")

        # Over it at once, like on the day the plan began to count everywhere: a sentence for the developer, a line for the admin, and nothing is deleted
        node_sql(f"UPDATE users SET storage_bytes = {limit + 5000} WHERE id = '{user}'")
        soon(lambda: any(row["account"]["id"] == user for row in use_page(admin, path)["over"]), "the admin sees who is over")
        row = next(row for row in use_page(admin, path)["over"] if row["account"]["id"] == user)
        check(row["limit"] == limit and row["kept"] > limit and {server["name"] for server in row["servers"]} >= {MAIN_NAME, west}, f"with where it lies, got {row}")
        shown = lambda: json.loads(call("GET", f"/api/game/usage?id={in_east}", cookie=owner)[2])["storage"]
        soon(lambda: shown()["accountUsed"] > shown()["accountLimit"], lambda: f"and the panel of the game in the east, got {shown()}")
        check(save(2000)[0] == 403 and save(500)[0] == 200, "nothing that takes more room is saved, less always is")
        node_sql(f"UPDATE users SET storage_bytes = 0 WHERE id = '{user}'")
        soon(lambda: save(5000)[0] == 200, "with room in the west again it goes on here")

        # The main is away: a node goes on with the last numbers, and after fifteen seconds only with its part of what was left
        node_sql(f"UPDATE users SET storage_bytes = 1000 WHERE id = '{user}'")
        soon(lambda: used(in_east) >= 1000, "everybody has a row")
        time.sleep(6)
        server_process["process"].send_signal(signal.SIGSTOP)

        try:
            time.sleep(20)
            check(call("GET", "/api/site", base=east)[0] == 200, "a node answers while the main is away")
            add_runs(node3_sql, in_east, 2)

            # It starts again meanwhile, and still knows what the account used and keeps on the others
            node, _ = start_node_again(stop_node_at(nodes_of, 1), 2)
            nodes_of[1] = (node, east)
            soon(lambda: call("POST", "/api/realtime/get", {"path": "x"}, extra=key, base=east)[0] == 403, "the game in the east is held back as before", 30)
            check(int(node3_sql(f"SELECT count(*) FROM usage_told WHERE account = '{user}' AND kind = 'saves' AND server IN ('{MAIN_NAME}', '{west}')")) == 2, "with what is kept on the others")
        finally:
            server_process["process"].send_signal(signal.SIGCONT)

        soon(lambda: counted(user) == 183000000, lambda: f"what was used meanwhile comes after it, got {counted(user)}", 90)
        page = {server["name"]: server for server in use_page(admin, path)["servers"]}
        check(set(page) >= {MAIN_NAME, west, east} and page[west]["countsFrom"] > 0 and page[west]["toldAt"] > (time.time() - 60) * 1000 and page[MAIN_NAME]["here"], f"the page shows since when each counts, got {page}")

        # A deleted game keeps the region it picked: it freed that one for the whole month, and the bill of the month reads it here
        check(call("POST", "/api/game/delete", {"gameId": in_west, "name": "Shares West"}, cookie=owner)[0] == 200, "a game goes")
        soon(lambda: node_sql(f"SELECT deleted_at IS NOT NULL FROM games WHERE id = '{in_west}'") == "t", "also on its home")
        time.sleep(12)
        check(main_sql(f"SELECT room_regions FROM games WHERE id = '{in_west}'") == "{East}", f"its regions stay, got {main_sql(f'''SELECT room_regions FROM games WHERE id = '{in_west}' ''')}")

        # Nobody but a member reaches the route, and no node takes rows
        check(call("POST", "/api/network/usage", {"rows": []})[0] == 404 and call("GET", "/api/network/usage")[0] == 405, "a stranger finds nothing")
        private = sql(NODE_DATABASES[0], "SELECT member_private FROM site_settings")
        check(member_call(east, "/api/network/usage", {"rows": []}, west, signer=private)[0] == 404, "a node is no main")
        check(call("GET", "/api/admin/network/usage", cookie=owner, extra={"X-Ansekai-Admin": path})[0] == 404, "the page is for the admin")
        check(call("POST", "/api/admin/network/usage/decide", {}, cookie=owner, extra={"X-Ansekai-Admin": path})[0] == 404, "and so is deciding")
    finally:
        stop_nodes()

        for _, url in nodes_of:
            leave(admin, path, url)

    # A server that left: what it used in this month stays on the bill, and what it kept is no part of the plan anymore
    soon(lambda: main_sql(f"SELECT count(*) FROM usage_told WHERE server IN ('{west}', '{east}')") == "0", "its rows go where they stay")
    check(main_sql(f"SELECT count(*) FROM usage_left WHERE account = '{user}' AND server IN ('{west}', '{east}')") == "2", "one month of each")
    time.sleep(5)
    check(counted(user) == 183000000, f"nothing of the bill went with them, got {counted(user)}")


def stop_node_at(nodes_of, index):
    process = nodes_of[index][0]
    stop_node(process)
    return process


class Teller:
    """A member the test plays, with its key: it tells whatever the test wants. The names of the ports 50 and 70 are out of the network for good, see members.py."""

    def __init__(self, admin, path, region, offset, software=None):
        self.admin, self.path = admin, path
        leave(admin, path, f"http://127.0.0.1:{PORT + offset}")
        self.member = Member(admin, path, region, offset)
        self.member.software = software or main_software(admin, path)
        self.name = self.member.name
        self.last = 0

    def row(self, account, kind, at=None, name=None, signer=None, **numbers):
        body = json.dumps({**numbers, "at": at or int(time.time() * 1000)})
        text = f"usage\n{self.member.network}\n{account}\n{kind}\n{name or self.name}\n{body}"
        return [account, kind, body, signed_by(signer or self.member.private, text.encode()).decode()]

    def send(self, *rows, **more):
        status, text = member_call(BASE, "/api/network/usage", {"rows": list(rows), "last": self.last, "since": 0, **more}, self.name, signer=self.member.private)
        return status, json.loads(text) if text else {}

    def tells(self, account, **numbers):
        """A whole round: the row of an account and until when everything was told."""
        until = int(time.time() * 1000)
        status, answer = self.send(self.row(account, month_now(), **numbers), self.row(EVERYBODY, "told", until=until))
        check(status == 200 and answer["again"] is False and answer["later"] == [], f"the main takes it, got {status} {answer}")
        self.last = until
        return answer

    def close(self):
        self.member.close()
        leave(self.admin, self.path, self.name)


def main_software(admin, path):
    members = json.loads(call("GET", "/api/admin/network", cookie=admin, extra={"X-Ansekai-Admin": path})[2])["members"]
    return next(member["software"] for member in members if member["name"] == MAIN_NAME)


def game_at(cookie, called, server):
    """A game that lives on a server the test plays."""
    status, _, text = create_game(cookie, called)
    check(status == 201, f"a game, got {status} {text}")
    game = json.loads(text)["game"]["id"]
    main_sql(f"UPDATE games SET home = '{server}' WHERE id = '{game}'")
    return game


@without_scylla
def test_first_day(admin, path):
    """Payments run for weeks already. A member of the release before tells nothing, the admins hear what is missing. Once it is updated, what was used there until
    then is seen and stays free, and what comes after it has a price."""
    turn_payments(admin, path)
    hear_alerts(admin, path)
    owner = new_account("shares.first@example.com")
    user = account_of(owner)
    teller = Teller(admin, path, "Old Town", 52, software="1.24.0")

    try:
        game_at(owner, "First Day", teller.name)
        second = new_account("shares.first.too@example.com")
        late = account_of(second)
        game_at(second, "First Day Too", teller.name)
        message = alerts.waited("discord", f"The use of accounts on {teller.name} isn't counted", 60)
        check(message is not None and f"{teller.name} runs 1.24.0" in message["text"] and "no ScyllaDB is needed" in message["text"] and "Update" in message["text"], f"the admins hear what is missing, got {message}")
        soon(lambda: rules_of(user).get("waiting", {}).get(teller.name) == 0, lambda: f"the limits leave it out, got {rules_of(user)}")
        check(not counts(teller.name), "nothing there counts yet")

        # The update: the first round has the whole month so far, ten dollars of it. In parts, and the first ones alone don't make it count
        teller.member.software = main_software(admin, path)
        teller.member.incarnation += 1
        status, answer = teller.send(teller.row(user, month_now(), runs=50000000))
        check(status == 200 and answer["rows"] == [], f"rows come before it said that it told everything, got {status} {answer}")
        time.sleep(6)
        check(not counts(teller.name) and seen(user, teller.name) == 50000000 and counted(user, teller.name) == 0, "they are seen and have no price")
        until = int(time.time() * 1000)
        status, answer = teller.send(teller.row(user, month_now(), runs=51000000), teller.row(late, month_now(), runs=500000000), teller.row(EVERYBODY, "told", until=until))
        check(status == 200 and answer["later"] == [], f"the first whole round, got {status} {answer}")
        teller.last = until
        soon(lambda: counts(teller.name), "it counts now")
        check(counted(user, teller.name) == 0, f"what was used until then is free, got {counted(user, teller.name)}")
        soon(lambda: teller.name not in rules_of(user).get("waiting", {teller.name: 0}) and rules_of(user)["free"] == 1020, lambda: f"and holds nobody back: it is on top of the credit, got {rules_of(user)}")

        # A server of now tells again and again, one that stops is late after a few seconds here
        soon(lambda: teller.tells(user, runs=51000000) and alerts.waited("discord", f"Resolved: The use of accounts on {teller.name} isn't counted", 1) is not None, "the admins hear that it is over")

        # Of another account the first round has more than may come at once. It waits, and whoever lets it through charges nobody for what was free
        check(use_page(admin, path)["apart"][0]["account"]["id"] == late, "it waits for the admin")
        check(decided(admin, path, use_page(admin, path)["apart"][0], True) == 200, "let through")
        soon(lambda: seen(late, teller.name) == 500000000, "it is seen")
        time.sleep(4)
        check(counted(late) == 0, f"and is free like everything from before the server counted, got {counted(late)}")

        # From now on it has a price
        teller.tells(user, runs=53000000)
        soon(lambda: counted(user, teller.name) == 2000000, lambda: f"two million runs count, got {counted(user, teller.name)}")
        shown = json.loads(call("GET", "/api/billing", cookie=owner)[2])["overage"]
        check(shown["overage"] == 0 and rules_of(user)["free"] == 1020, f"and are inside the plan, got {shown}")

        # Its use stops coming although it is alive
        soon(lambda: alerts.waited("discord", f"{teller.name} didn't tell this server since", 1) is not None, "silence is told too", 60)
    finally:
        teller.close()
        hear_alerts(admin, path, False)


@without_scylla
def test_use_that_waited(admin, path):
    """What waits for the admin came while payments were off, or in the sandbox before real money ran. Letting it through later charges nobody for it."""
    set_payments(admin, path, enabled=False)
    hear_alerts(admin, path)
    owner = new_account("shares.waited@example.com")
    user = account_of(owner)
    give_plan(owner, "studio")
    teller = Teller(admin, path, "Waiting Room", 74, software="1.24.0")
    prices = lambda: main_sql(f"SELECT counted::text FROM overage_use WHERE user_id = '{user}' AND server = '{teller.name}'")

    def waits(runs):
        until = int(time.time() * 1000)
        status, _ = teller.send(teller.row(user, month_now(), runs=runs), teller.row(EVERYBODY, "told", until=until))
        check(status == 200, "the server tells")
        teller.last = until
        rows = use_page(admin, path)["apart"]
        check(len(rows) == 1 and rows[0]["account"]["id"] == user, f"it waits, got {rows}")

    def let_through(runs):
        teller.tells(user, runs=runs)
        time.sleep(4)
        check(decided(admin, path, use_page(admin, path)["apart"][0], True) == 200, "let through")
        soon(lambda: seen(user, teller.name) == runs, "it is seen")
        time.sleep(4)

    try:
        game_at(owner, "Waited", teller.name)

        # Without payments nothing has a price, and the admins hear of a server that tells nothing all the same: the plan isn't shared with it
        title = f"The use of accounts on {teller.name} isn't counted"
        message = alerts.waited("discord", title, 60)
        check(message is not None and f"{teller.name} runs 1.24.0" in message["text"] and "the plan of an account" in message["text"], f"the admins hear of an older release, got {message}")
        teller.tells(user, runs=1000000)
        soon(lambda: teller.tells(user, runs=1000000) and alerts.waited("discord", f"Resolved: {title}", 1) is not None, "and that it is over")

        # Payments run, the server counts, and one million has a price
        turn_payments(admin, path)
        soon(lambda: teller.tells(user, runs=1000000) and counts(teller.name), "it counts")
        time.sleep(3)
        soon(lambda: teller.tells(user, runs=2000000) and counted(user) == 1000000, lambda: f"a million has a price, got {counted(user)}")

        # Six hundred dollars come while they are off, and wait until they run again
        set_payments(admin, path, enabled=False)
        waits(3002000000)
        turn_payments(admin, path)
        time.sleep(3)
        let_through(3002000000)
        check(counted(user) == 1000000, f"what was used without payments stays free, got {prices()}")
        soon(lambda: teller.tells(user, runs=3003000000) and counted(user) == 2000000, lambda: f"what comes after it counts, got {prices()}")

        # The same in the sandbox, and real money runs by the time the admin looks
        waits(6003000000)
        set_payments(admin, path, environment="production")
        soon(lambda: main_sql("SELECT started_at IS NOT NULL FROM billing_spans WHERE ended_at IS NULL AND environment = 'production'") == "t", "real money runs")
        time.sleep(3)
        let_through(6003000000)
        check("production" not in json.loads(prices()) and counted(user) == 2000000, f"nobody pays for the sandbox, got {prices()}")

        # What came while the payments of now ran has its price
        teller.tells(user, runs=6004000000)
        waits(9004000000)
        let_through(9004000000)
        check(json.loads(prices())["production"]["runs"] == 3001000000, f"use of now is charged, got {prices()}")
    finally:
        teller.close()
        set_payments(admin, path, environment="sandbox")
        hear_alerts(admin, path, False)


@without_scylla
def test_made_up_use(admin, path):
    """A member in wrong hands has its key and tells whatever it likes: accounts of others, too much, old rows, rows of others, everything at once."""
    turn_payments(admin, path)
    hear_alerts(admin, path)
    owner, stranger = new_account("shares.victim@example.com"), new_account("shares.stranger@example.com")
    user, other = account_of(owner), account_of(stranger)
    give_plan(owner, "studio")
    check(create_game(stranger, "Not There")[0] == 201, "a game of somebody else, on the main")
    teller, second = Teller(admin, path, "Badlands", 52), Teller(admin, path, "Goodlands", 61)
    month = month_now()
    head = {"X-Ansekai-Admin": path}

    def told(account, kind, server=teller.name):
        return main_sql(f"SELECT body FROM usage_told WHERE account = '{account}' AND kind = '{kind}' AND server = '{server}'")

    def decide(row, through, dollars=None):
        return call("POST", "/api/admin/network/usage/decide", {"server": row["server"], "account": row["account"]["id"], "kind": row["kind"], "dollars": row["dollars"] if dollars is None else dollars, "through": through}, cookie=admin, extra=head)

    try:
        here = json.loads(create_game(owner, "Victim Here")[2])["game"]["id"]
        far = game_at(owner, "Victim", teller.name)
        game_at(owner, "Victim Too", second.name)

        for one in (teller, second):
            one.tells(user, runs=1000000)

        soon(lambda: counts(teller.name) and counts(second.name), "both count")
        teller.tells(user, runs=11000000)
        soon(lambda: counted(user, teller.name) == 10000000, lambda: f"honest use has a price, got {counted(user, teller.name)}")

        # Accounts it has no game of. The admins hear it once
        teller.send(teller.row(other, month, runs=5000000), teller.row(other, "saves", storage=10 ** 9, files=0), teller.row(str(uuid.uuid4()), month, runs=5000000))
        teller.send(teller.row(other, month, runs=6000000))
        check(told(other, month) == "" and told(other, "saves") == "" and counted(other) == 0, "an account without a game there has nothing of it")
        check(alerts.waited("discord", f"{teller.name} tells use of accounts that have no game there", 30) is not None, "the admins hear of it")
        check(sum(1 for message in alerts.received if f"{teller.name} tells use of accounts that have no game there" in message["text"]) == 1, "once")

        # Rows that aren't its own, or that nobody could have written now
        before = told(user, month)
        ahead = int(time.time() * 1000) + 5 * 60 * 1000
        for bad, why in ((teller.row(user, month, name=second.name, runs=900000000), "signed for another server"),
                         (second.row(user, month, runs=900000000), "of another server"),
                         (teller.row(user, month, signer=second.member.private, runs=900000000), "signed by another server"),
                         (teller.row(user, month, at=ahead, runs=12000000), "from the future"),
                         (teller.row(user, month, at=int(time.time() * 1000) - 3600000, runs=12000000), "older than the last one"),
                         (teller.row(user, "2020-01", runs=12000000), "of a month that is long over"),
                         (teller.row(user, "nonsense", runs=12000000), "of no month"),
                         (teller.row(user, month, runs=12000000, more="x" * 2000), "too long"),
                         (teller.row(EVERYBODY, month, runs=12000000), "of nobody"),
                         ([user, month, "{}", "00"], "without a signature"), (["a", 1, None], "that is none"), ("row", "that is no list")):
            status, answer = teller.send(bad)
            check(status == 200 and told(user, month) == before and told(user, "2020-01") == "" and told(user, "nonsense") == "", f"a row {why} changes nothing, got {status} {answer}")
            check(answer["later"] == ([0] if why == "older than the last one" else []), f"only one with an old time may come again with a new one, got {answer} for one {why}")

        check(told(user, month, second.name) != "" and json.loads(told(user, month, second.name))["runs"] == 1000000, "nor for the other server")
        check(teller.send(*[teller.row(user, month, runs=1)] * 502)[0] == 400 and member_call(BASE, "/api/network/usage", {"rows": "x"}, teller.name, signer=teller.member.private)[0] == 400, "too many rows are refused")
        later = f"{int(month[:4]) + 1}-01"
        status, answer = teller.send(teller.row(user, later, runs=5), teller.row(EVERYBODY, "told", until=int(time.time() * 1000) + 10 ** 9))
        check(answer["later"] == [0], f"a month that didn't begin comes again later, got {answer}")
        # Until when it told everything is a moment of now that never goes back: how much may come at once goes by it. The account is an old one, so with a moment
        # of long ago whole months of use would fit at once
        main_sql(f"UPDATE games SET created_at = now() - interval '100 days' WHERE id = '{far}'")
        honest = told(EVERYBODY, "told")
        last_month = main_sql("SELECT to_char(date_trunc('month', now() AT TIME ZONE 'UTC') - interval '1 month', 'YYYY-MM')")

        for until in (1, int(time.time() * 1000) - 2 * 3600000, int(time.time() * 1000) + 10 ** 9):
            teller.last = 0
            status, answer = teller.send(teller.row(EVERYBODY, "told", until=until))
            check(status == 200 and told(EVERYBODY, "told") == honest, f"until {until} counts for nothing, got {answer} and {told(EVERYBODY, 'told')}")
            teller.send(teller.row(user, last_month, runs=3000000000))
            check(told(user, last_month) == "" and main_sql(f"SELECT count(*) FROM usage_apart WHERE kind = '{last_month}'") == "1", "600 dollars of the month before wait")

        main_sql(f"DELETE FROM usage_apart WHERE kind = '{last_month}'")
        told_at = lambda: int(main_sql(f"SELECT told_at FROM billing_servers WHERE server = '{teller.name}'"))
        check(told_at() <= time.time() * 1000 + 1000, "nobody told anything of tomorrow")

        # A server that says it told more than the main has: the main lost it and asks for everything
        check(teller.send(last=int(time.time() * 1000) + 10 ** 10)[1]["again"] is True, "the main asks for everything")

        # Too much at once: 500 dollars wait, are on no bill and reach nobody. Time doesn't let them through, and more of it doesn't either
        good = counted(user, teller.name)
        status, _ = teller.send(teller.row(user, month, runs=2511000000))
        check(status == 200, "it is taken without a word")
        check(alerts.waited("discord", f"{teller.name} tells more use than it should", 60) is not None, "the admins hear of it")
        check(json.loads(told(user, month))["runs"] == 11000000 and counted(user, teller.name) == good, "the bill stays")
        teller.send(teller.row(user, month, runs=2512000000))
        main_sql(f"UPDATE usage_told SET used_until = 0 WHERE server = '{teller.name}'")
        teller.send(teller.row(user, month, runs=11000001))
        check(json.loads(told(user, month))["runs"] == 11000000, "small steps behind it wait too")
        teller.send(teller.row(user, month, runs=2512000000))
        heard = second.send()[1]["rows"]
        check([json.loads(row[3])["runs"] for row in heard if row[1] == month and row[2] == teller.name] == [11000000], f"the others hear what was good, got {heard}")
        row = next(row for row in use_page(admin, path)["apart"] if row["server"] == teller.name)
        check(row["account"]["id"] == user and row["kind"] == month and abs(row["dollars"] - 500.2) < 0.01, f"the page shows it, got {row}")

        # Letting through what one saw, not what it became since. And only what waits
        check(decide(row, True, dollars=10)[0] == 409, "it grew since the admin looked")
        check(decide({**row, "kind": "2020-01"}, True)[0] == 404 and call("POST", "/api/admin/network/usage/decide", {"server": teller.name}, cookie=admin, extra=head)[0] == 400, "nothing else waits")

        # Thrown away it never has a price, and it holds nobody back, not for a moment. What comes on top of it counts again
        near = {"X-Ansekai-Key": game_detail(owner, here)["apiKey"]}
        check(decide(row, False)[0] == 200, "thrown away")
        check(rules_of(user)["free"] >= 50000, f"it is on top of the credit at once, got {rules_of(user)}")
        check(403 not in [time.sleep(0.2) or call("POST", "/api/realtime/get", {"path": "x"}, extra=near)[0] for _ in range(20)], "and the game goes on")
        check(decide(row, False)[0] == 404, "once")
        soon(lambda: seen(user, teller.name) == 2512000000, "it is seen")
        time.sleep(4)
        check(counted(user, teller.name) == good, f"and has no price, got {counted(user, teller.name)}")

        # It takes back what was thrown away, somebody repaired it: that makes no room for anybody, and use counts from the real numbers on
        add_runs(main_sql, here, 150)
        soon(lambda: call("POST", "/api/realtime/get", {"path": "x"}, extra=near)[0] == 403, lambda: f"thirty dollars on the main are over the twenty of the plan, got {rules_of(user)}", 40)
        teller.tells(user, runs=11000000)
        soon(lambda: seen(user, teller.name) == 11000000 and rules_of(user)["free"] < 100, lambda: f"nothing of it is on top of the credit any more, got {rules_of(user)}")
        soon(lambda: call("POST", "/api/realtime/get", {"path": "x"}, extra=near)[0] == 403, "and the account is held back as before", 20)
        teller.tells(user, runs=13000000)
        soon(lambda: counted(user, teller.name) == good + 2000000, lambda: f"two million more have their price, got {counted(user, teller.name)}")

        # It says it once more, and it is thrown away again. This time the server counts on from there, that is honest use as well
        teller.send(teller.row(user, month, runs=2512000000))
        row = next(row for row in use_page(admin, path)["apart"] if row["server"] == teller.name)
        check(abs(row["dollars"] - 499.8) < 0.01 and decide(row, False)[0] == 200, f"what it took back waits like the first time, got {row}")
        teller.tells(user, runs=2514000000)
        soon(lambda: counted(user, teller.name) == good + 4000000, lambda: f"honest use after it counts, got {counted(user, teller.name)}")

        # Let through it has a price like any other
        teller.send(teller.row(user, month, runs=5014000000))
        row = next(row for row in use_page(admin, path)["apart"] if row["server"] == teller.name)
        check(decide(row, True)[0] == 200, "let through")
        soon(lambda: counted(user, teller.name) == good + 2504000000, lambda: f"it is on the bill, got {counted(user, teller.name)}")

        # Less than before, like out of an old copy, and the way back up: nothing counts twice. The bill has the largest numbers, so the limits of the others go on
        # with those too
        for runs in (3000000000, 4000000000, 5014000000):
            teller.tells(user, runs=runs)
            heard = [row for row in second.send()[1]["rows"] if row[1] == month and row[2] == teller.name][0]
            check(json.loads(heard[3])["runs"] == runs and [most["runs"] for most in heard[5:]] == ([5014000000] if runs < 5014000000 else []), f"the others hear both, got {heard}")
            time.sleep(3)

        check(counted(user, teller.name) == good + 2504000000, f"back from an old copy it adds nothing, got {counted(user, teller.name)}")

        # An account that is said to keep two terabytes there would fill its plan everywhere
        teller.send(teller.row(user, "saves", storage=5000, files=0))
        check(json.loads(told(user, "saves"))["storage"] == 5000, "what it keeps there counts")
        teller.send(teller.row(user, "saves", storage=2 * 10 ** 12, files=0))
        check(json.loads(told(user, "saves"))["storage"] == 5000, "two terabytes wait")
        row = next(row for row in use_page(admin, path)["apart"] if row["kind"] == "saves")
        check(row["bytes"] == 2 * 10 ** 12 and decide(row, False)[0] == 200, f"and are left out, got {row}")
        teller.send(teller.row(user, "saves", storage=3 * 10 ** 12, files=0))
        check(json.loads(told(user, "saves"))["storage"] == 5000 and not any(row["kind"] == "saves" for row in use_page(admin, path)["apart"]), "also the next time, without asking again")
        teller.send(teller.row(user, "saves", storage=6000, files=0))
        check(json.loads(told(user, "saves"))["storage"] == 6000 and main_sql("SELECT count(*) FROM usage_apart WHERE kind = 'saves'") == "0", "until it says something that can be")

        # Everything at once and all the time: one call after the other, the main serves everybody meanwhile, and nothing counts twice
        before = counted(user, teller.name)
        answers = []
        many = [teller.row(user, month, runs=5015000000)] * 400
        flood = [threading.Thread(target=lambda: answers.append(teller.send(*many)[0])) for _ in range(40)]

        for one in flood:
            one.start()

        started = time.time()
        check(call("GET", "/api/auth/me", cookie=owner)[0] == 200 and time.time() - started < 2, "the site answers meanwhile")

        for one in flood:
            one.join()

        check(set(answers) == {200, 429}, f"one at a time, the others are sent away at once, got {answers}")
        soon(lambda: counted(user, teller.name) == before + 1000000, lambda: f"it counts once, got {counted(user, teller.name) - before}")

        # What it hears: the accounts with a game on it and nobody else, and never a row of its own
        heard = teller.send()[1]["rows"]
        check({row[0] for row in heard} == {user} and {row[2] for row in heard} <= {MAIN_NAME, second.name}, f"it hears of its own accounts, got {[(row[0], row[1], row[2]) for row in heard]}")
        check(second.name in {row[2] for row in heard}, "with what the others told")

        # What waits when it is taken out of the network waits for nothing, see the end
        teller.send(teller.row(user, month, runs=9000000000))
        check(main_sql(f"SELECT count(*) FROM usage_apart WHERE server = '{teller.name}'") == "1", "more waits again")
        bill = counted(user)

        # Regions of the network for games that live there, nothing for others
        near = main_sql(f"SELECT id FROM games WHERE owner_id = '{other}' LIMIT 1")
        teller.send(regions={far: ["Goodlands", "Atlantis", 5, "Goodlands"], near: ["Goodlands"], "x' OR 1=1": ["Goodlands"]})
        check(main_sql(f"SELECT room_regions FROM games WHERE id = '{far}'") == "{Goodlands}" and main_sql(f"SELECT room_regions FROM games WHERE id = '{near}'") == "{}", "only real regions, only of its games")
    finally:
        teller.close()
        second.close()
        hear_alerts(admin, path, False)

    check(teller.send(teller.row(user, month, runs=6000000000))[0] == 404, "a server that is out isn't heard")

    # Another one comes under its name at once: what the one before told is nothing this one may tell without a look
    again = Teller(admin, path, "Badlands", 52)

    try:
        game_at(owner, "Victim Again", again.name)
        again.send(again.row(user, month, runs=5000000000))
        check(told(user, month) == "" and main_sql(f"SELECT count(*) FROM usage_apart WHERE server = '{again.name}'") == "1", f"a thousand dollars wait, got {told(user, month)}")
        check(main_sql(f"SELECT count(*) FROM usage_left WHERE account = '{user}' AND server = '{again.name}'") == "1", "the rows of the one before are where they stay")
    finally:
        again.close()

    # Out of the network it reaches nothing anymore
    soon(lambda: main_sql("SELECT count(*) FROM usage_apart") == "0", "what waited is gone")
    check(counted(user) == bill, "and is on no bill")


@without_scylla
def test_back_to_before(admin, path):
    """The main goes back to the release before, which knows its use only under no name: release.sh hands it back, and nothing of it is free or charged twice."""
    turn_payments(admin, path)
    owner = new_account("shares.back@example.com")
    user = account_of(owner)
    game = json.loads(create_game(owner, "Back")[2])["game"]["id"]
    rows = lambda: json.loads(main_sql(f"SELECT json_object_agg(server, json_build_array(seen -> 'runs', counted -> 'sandbox' -> 'runs')) FROM overage_use WHERE user_id = '{user}'"))
    add_runs(main_sql, game, 50)
    soon(lambda: counted(user) == 50000000, lambda: f"it counts, got {counted(user)}")
    script = (pathlib.Path(__file__).parents[3] / "deploy/release.sh").read_text()
    hand_back = re.search(r"cat <<'SQL'\n(.*?)\nSQL\n", script, re.DOTALL)[1]
    process = server_process["process"]
    process.terminate()
    process.wait()

    # Once from the rows of now, and once more with something the release before counted in the meantime
    main_sql(hand_back)
    check(rows() == {"": [50000000, 50000000]}, f"all of it stands where the release before looks, got {rows()}")
    main_sql(hand_back)
    check(rows() == {"": [50000000, 50000000]}, f"a second time changes nothing, got {rows()}")
    seen_too, counted_too = json.dumps({"runs": 40000000, "ticks": 7}), json.dumps({"sandbox": {"runs": 1000000}, "production": {"ticks": 7}})
    main_sql("INSERT INTO overage_use (user_id, month, server, seen, seen_at, counted, joined, joined_for) "
             f"SELECT user_id, month, '{MAIN_NAME}', '{seen_too}', seen_at, '{counted_too}', joined, joined_for FROM overage_use WHERE user_id = '{user}' AND server = ''")
    main_sql(hand_back)
    check(rows() == {"": [50000000, 51000000]}, f"what stands in both comes together, got {rows()}")
    check(main_sql(f"SELECT counted -> 'production' ->> 'ticks' FROM overage_use WHERE user_id = '{user}'") == "7", "in each environment")
    counted_once = json.dumps({"sandbox": {"runs": 50000000}})
    main_sql(f"UPDATE overage_use SET counted = '{counted_once}' WHERE user_id = '{user}'")
    restart_main()
    add_runs(main_sql, game, 2)
    soon(lambda: counted(user) == 52000000, lambda: f"forward again the new use counts and nothing twice, got {rows()}")
    check(counted(user, MAIN_NAME) == 52000000, f"under the name of the main, got {rows()}")


@without_scylla
def test_main_out_of_a_copy(admin, path):
    """The database of the main comes back out of a copy from before a server was taken out: there it is a member again. What deploy/README.md says about that keeps
    it out from the first moment on."""
    teller = Teller(admin, path, "Taken Out", 81)

    try:
        check(teller.send()[0] == 200, "a member is heard")
        guide = (pathlib.Path(__file__).parents[3] / "deploy/README.md").read_text()
        take_out = re.search(r'-c "(WITH gone .*?)"\n', guide, re.DOTALL)[1]
        process = server_process["process"]
        process.terminate()
        process.wait()
        main_sql(take_out.replace("'asia-1.example.com'", f"'{MAIN_NAME}'"))
        check(main_sql(f"SELECT count(*) FROM network_members WHERE name = '{MAIN_NAME}'") == "1", "the main itself stays")
        main_sql(take_out.replace("'asia-1.example.com'", f"'{teller.name}'"))
        restart_main()
        check(teller.send()[0] == 404, "it isn't heard, whatever keys it has")
        check(main_sql(f"SELECT count(*) FROM network_members WHERE name = '{teller.name}'") == "0", "nor does gossip bring it back")
        time.sleep(4)
        check(teller.send()[0] == 404 and main_sql(f"SELECT member_key <> '' FROM network_removed WHERE name = '{teller.name}'") == "t", "and what it signed before can still be checked")
    finally:
        teller.close()
        main_sql(f"DELETE FROM network_removed WHERE name = '{teller.name}'")  # Its name is free for the tests after this


@without_scylla
def test_new_name(admin, path):
    """The main gets another name in the middle of a month, there and back: what was used counts once."""
    check(main_sql(f"SELECT count(*) FROM network_members WHERE name <> '{MAIN_NAME}'") == "0", "nobody else is in the network, others would know the main by its name")
    turn_payments(admin, path)
    head = {"X-Ansekai-Admin": path}
    owner = new_account("shares.renamed@example.com")
    user = account_of(owner)
    game = json.loads(create_game(owner, "Renamed")[2])["game"]["id"]
    add_runs(main_sql, game, 50)
    soon(lambda: counted(user) == 50000000, lambda: f"it counts, got {counted(user)}")
    site = json.loads(main_sql("SELECT json_build_object('public', public, 'landing', landing, 'language', language, 'region', region) FROM site_settings"))
    other = f"http://localhost:{PORT}"

    # As the release before left it: one row, under no name
    main_sql(f"DELETE FROM overage_use WHERE user_id = '{user}' AND server = '{MAIN_NAME}'")
    main_sql(f"UPDATE overage_use SET counted = '{{\"sandbox\": {{\"runs\": 50000000}}}}', joined = 0, joined_for = seen_at WHERE user_id = '{user}' AND server = ''")
    main_sql(f"DELETE FROM billing_servers WHERE server = '{MAIN_NAME}'")
    restart_main()
    soon(lambda: counted(user, MAIN_NAME) == 50000000 and counted(user, "") == 0, lambda: f"the row gets its name, got {counted(user, MAIN_NAME)} and {counted(user, '')}")

    try:
        for before, name in ((MAIN_NAME, other), (other, MAIN_NAME), (MAIN_NAME, other)):
            check(call("POST", "/api/admin/setup", {**site, "name": name}, cookie=admin, extra=head)[0] == 200, f"the main is called {name}")
            time.sleep(6)
            check(counted(user) == 50000000 and counted(user, name) == 50000000, f"fifty million as before, got {counted(user)}")
            left = main_sql(f"SELECT (SELECT count(*) FROM overage_use WHERE server = '{before}') + (SELECT count(*) FROM billing_servers WHERE server = '{before}')")
            check(left == "0" and main_sql(f"SELECT count(*) FROM billing_servers WHERE server = '{name}'") == "1", f"nothing stays under the name before, got {left}")

        add_runs(main_sql, game, 1)
        soon(lambda: counted(user) == 51000000, lambda: f"and new use counts, got {counted(user)}")
    finally:
        call("POST", "/api/admin/setup", {**site, "name": MAIN_NAME}, cookie=admin, extra=head)
