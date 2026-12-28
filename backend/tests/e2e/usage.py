"""What games use and what it costs."""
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


def test_usage():
    owner = new_account("usage.owner@example.com")
    stranger = new_account("usage.stranger@example.com")
    check(give_plan(owner, "studio") == 200, "plan for usage tests")
    first = json.loads(create_game(owner, "Usage One")[2])["game"]["id"]
    second = json.loads(create_game(owner, "Usage Two")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, first)["apiKey"]}

    def usage(game=first, cookie=owner):
        return json.loads(call("GET", f"/api/game/usage?id={game}", cookie=cookie)[2])

    def sql(text):
        return subprocess.run(["psql", *ADMIN, DATABASE, "-Atc", text], check=True, capture_output=True, text=True).stdout.strip()

    def panel(path, body, game=first):
        return call("POST", f"/api/game/realtime/{path}", {"gameId": game, **body}, cookie=owner)

    check(call("GET", f"/api/game/usage?id={first}", cookie=stranger)[0] == 404, "usage of someone else")
    check(call("GET", f"/api/game/usage?id={first}")[0] == 401, "usage needs an account")
    start = usage()
    check(start["storage"] == {"playerData": 0, "realtime": 0, "content": 0, "files": 0, "cache": 0, "accountUsed": 0, "accountLimit": 50000000000, "plan": "studio"}, "a new game is empty")
    check(start["live"] == {"loops": 0, "loopMemory": 0, "cacheMemory": 0, "cacheMemoryLimit": 32000000, "ticksPerSecond": 0, "cpuPercent": 0, "budgetPercent": 0}, f"nothing runs yet, got {start['live']}")
    bill = start["bill"]
    check(bill["planDollars"] == 49 and bill["gameDollars"] == 0 and bill["spentDollars"] == 0 and bill["estimatedDollars"] == 0, f"nothing used, nothing estimated, got {bill}")
    check(start["realtime"]["readBytes"] == 0 and start["realtime"]["readDollarsPerGb"] > 0, "no traffic yet")

    check(call("POST", "/api/game/auth-method", {"gameId": first, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for usage tests")
    session = json.loads(call("POST", "/api/players/register", {"email": "usage@example.com", "password": "a good password"}, extra=key)[2])
    player = {**key, "Authorization": f"Bearer {session['token']}"}

    def data(path, body):
        return call("POST", f"/api/data/{path}", body, extra=player)

    # Sizes: the name and the value as they are saved
    check(data("set", {"key": "gold", "value": 123})[0] == 200, "save a value")
    check(usage()["storage"]["playerData"] == 7, "a key and a number")
    check(data("set", {"key": "gold", "value": 123456})[0] == 200, "a bigger value")
    check(usage()["storage"]["playerData"] == 10, "an update counts the difference")
    check(data("increment", {"key": "gold", "by": 1})[0] == 200, "an increment")
    check(data("delete", {"key": "gold"})[0] == 200, "a delete")
    check(usage()["storage"]["playerData"] == 0, "a delete gives the bytes back")
    check(data("set", {"key": "hero", "value": "abcd"})[0] == 200, "save for the cascade")

    check(panel("set", {"path": "config/v", "value": "1"})[0] == 200, "a realtime value")
    check(panel("set", {"path": "x", "value": 1}, second)[0] == 200, "a value in the other game")
    storage = usage()["storage"]
    check(storage["playerData"] == 10 and storage["realtime"] == 11 and storage["accountUsed"] == 23, "the account adds up all games")
    check(usage(second)["storage"]["realtime"] == 2 and usage(second)["storage"]["accountUsed"] == 23, "the other game sees the same account")

    check(call("POST", "/api/game/player/delete", {"gameId": first, "playerId": session["player"]["id"]}, cookie=owner)[0] == 200, "delete a player")
    check(usage()["storage"]["playerData"] == 0 and usage()["storage"]["accountUsed"] == 13, "a cascade gives the bytes back")

    check(panel("delete", {"path": "x"}, second)[0] == 200, "empty the other game")
    sql(f"DELETE FROM games WHERE id = '{second}'")
    check(usage()["storage"]["accountUsed"] == 11, "a deleted game leaves the account right")

    # The plan is a wall
    session = json.loads(call("POST", "/api/players/register", {"email": "usage2@example.com", "password": "a good password"}, extra=key)[2])
    player = {**key, "Authorization": f"Bearer {session['token']}"}
    check(data("set", {"key": "keep", "value": "abcdefghij"})[0] == 200, "a value before the wall")
    sql("UPDATE users SET storage_bytes = 50000000000 - 5 WHERE email = 'usage.owner@example.com'")

    status, _, text = data("set", {"key": "new", "value": "abcdefghij"})
    check(status == 403 and json.loads(text)["error"] == "storage_full", "a full plan refuses a write")
    check(panel("set", {"path": "config/more", "value": "abcdefghij"})[0] == 403, "the panel hits the same wall")
    check(data("increment", {"key": "count", "by": 1000000})[0] == 403, "an increment hits it too")
    check(usage()["storage"]["accountUsed"] == 49999999995, "a refused write changes nothing")

    fits = data("set", {"key": "ab", "value": 1})
    check(fits[0] == 200, "a write that fits goes through")
    check(data("set", {"key": "keep", "value": "ab"})[0] == 200, "making a value smaller always works")
    sql("UPDATE users SET storage_bytes = 50000000000 + 50 WHERE email = 'usage.owner@example.com'")
    check(data("set", {"key": "keep", "value": "a"})[0] == 200, "over the wall a smaller value still works")
    check(data("delete", {"key": "keep"})[0] == 200, "and a delete too")
    check(data("set", {"key": "ab", "value": 2})[0] == 200, "a value of the same size too")
    check(data("set", {"key": "ab", "value": 22})[0] == 403, "but nothing bigger")

    status, _, text = call("POST", "/api/plan", {"plan": "solo"}, cookie=owner)
    check(status == 409, "a smaller plan needs room")
    sql("UPDATE users SET storage_bytes = 30 WHERE email = 'usage.owner@example.com'")

    # Traffic: what left, what was written
    written = usage()["realtime"]["writeBytes"]
    check(panel("set", {"path": "t", "value": "abc"})[0] == 200, "a write for the meter")
    check(usage()["realtime"]["writeBytes"] == written + 6, "the path and the value are counted")
    check(panel("set", {"path": "t", "value": "toolarge" * 800})[0] == 413, "a refused write")
    check(usage()["realtime"]["writeBytes"] == written + 6, "a refused write costs nothing")

    before = usage()["realtime"]["readBytes"]
    status, _, text = call("POST", "/api/realtime/get", {"path": "t"}, extra=key)
    check(usage()["realtime"]["readBytes"] == before + len(text), "a read counts the bytes that left")
    before += len(text)
    check(call("POST", "/api/realtime/get", {"path": "nothing"}, extra=key)[0] == 404, "a miss")
    check(usage()["realtime"]["readBytes"] == before, "a miss costs nothing")
    json.loads(call("GET", f"/api/game/realtime?id={first}", cookie=owner)[2])
    check(usage()["realtime"]["readBytes"] == before, "the panel reads for free")

    listeners = [Socket(key["X-Ansekai-Key"]) for _ in range(3)]

    for listener in listeners:
        before += len(json.dumps(listener.call("realtime.subscribe", {"path": "t"})["body"], separators=(",", ":")))
        check(listener.call("realtime.ping")["status"] == 200, "a ping")

    check(usage()["realtime"]["readBytes"] == before, "a subscribe counts what it gave, a ping is free")
    check(panel("set", {"path": "t", "value": "def"})[0] == 200, "a write for three listeners")
    size = len(json.dumps(listeners[0].wait_event(), separators=(",", ":")))
    check(usage()["realtime"]["readBytes"] == before + 3 * size, "every listener that hears is a read")

    cost = usage()["realtime"]
    check(abs(cost["readDollars"] - cost["readBytes"] / 1e9 * cost["readDollarsPerGb"]) < 1e-12 and abs(cost["totalDollars"] - cost["readDollars"] - cost["writeDollars"]) < 1e-12, "the bill follows the bytes")

    time.sleep(5.5)
    check(int(sql(f"SELECT read_bytes FROM realtime_usage WHERE game_id = '{first}'")) == cost["readBytes"], "the counts reach the database")
    check(usage()["realtime"]["readBytes"] == cost["readBytes"], "nothing is counted twice")


ROOM_THAT_RUNS = """
ansekai.start(function(ctx) end)
ansekai.tick(function(ctx) local sum = 0 for index = 1, 2000 do sum = sum + index end end)
"""


def costs(cookie, month="", **more):
    status, _, text = call("GET", f"/api/costs{'?month=' + month if month else ''}", cookie=cookie, **more)
    return status, json.loads(text) if text else {}


def near(one, other):
    return abs(one - other) < 2e-6


def adds_up(page):
    """Each game is the sum of its services and of its days, and the page the sum of its games."""
    for game in page["games"]:
        check(near(game["dollars"], sum(service["dollars"] for service in game["services"].values())), f"the services of a game, got {game}")
        check(abs(game["dollars"] - game["undatedDollars"] - sum(sum(day[1:]) for day in game["days"])) < 1e-4, f"the days of a game, got {game}")
    check(abs(page["dollars"] - sum(game["dollars"] for game in page["games"])) < 1e-4, f"the games of a page, got {page['dollars']}")


def test_costs():
    # What each game and each service cost in a month, and on which day
    owner, stranger = new_account("costs.owner@example.com"), new_account("costs.stranger@example.com")
    check(give_plan(owner, "studio") == 200, "a plan for the costs")
    first, second, third = (json.loads(create_game(owner, name)[2])["game"]["id"] for name in ("Costs One", "Costs Two", "Costs Three"))
    check(costs("")[0] == 401, "costs need an account")

    status, page = costs(owner)
    check(status == 200 and page["dollars"] == 0 and page["estimatedDollars"] == 0 and [game["name"] for game in page["games"]] == ["Costs One", "Costs Two", "Costs Three"], f"nothing used yet, got {page}")
    credit = json.loads(call("GET", "/api/billing", cookie=owner)[2])
    check(page["free"] is not credit["enabled"] and (page["plan"] == {"creditDollars": 20.0, "usedDollars": 0.0, "freeDollars": 0.0} if credit["enabled"] else page["plan"] is None), f"the credit is there once something is charged, got {page['free']} {page['plan']}")
    check(page["silent"] == [] and page["months"] == [page["month"]] and 1 <= page["today"] <= page["days"], f"and all of the credit is there, got {page}")
    check(costs(stranger)[1]["games"] == [], "somebody else sees none of it")
    for month in ("x", "2026-13", "1999-01", "2026-1", "2026-01-01", "%27"):
        check(costs(owner, month)[0] == 400, f"{month} is no month of the account")

    # A month that is over. Days are counted since its fifth, and the two were one until then
    sql(DATABASE, "UPDATE users SET created_at = now() - interval '3 months' WHERE email = 'costs.owner@example.com'")
    last = sql(DATABASE, "SELECT to_char(date_trunc('month', now() AT TIME ZONE 'UTC') - interval '1 day', 'YYYY-MM')")
    sql(DATABASE, f"UPDATE games SET created_at = created_at - interval '3 months' WHERE id IN ('{first}', '{second}', '{third}')")
    sql(DATABASE, f"INSERT INTO realtime_usage (game_id, month, read_bytes, write_bytes) VALUES ('{first}', '{last}-01', 10000000000, 1000000000)")
    sql(DATABASE, f"INSERT INTO loop_usage (game_id, month, ticks, cpu_micros, byte_seconds) VALUES ('{first}', '{last}-01', 30000000, 10000000, 6000000000)")
    sql(DATABASE, f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{first}', '{last}-01', 8000000), ('{second}', '{last}-01', 6000000)")
    sql(DATABASE, f"INSERT INTO storage_usage (game_id, month, download_bytes) VALUES ('{second}', '{last}-01', 5000000000)")
    sql(DATABASE, f"INSERT INTO usage_days (game_id, day, read_bytes, write_bytes, runs, room_ticks, loop_ticks, room_cpu_micros) VALUES ('{first}', '{last}-05', 4000000000, 1000000000, 5000000, 20000000, 4000000, 10000000)")
    sql(DATABASE, f"INSERT INTO usage_days (game_id, day, runs, download_bytes) VALUES ('{second}', '{last}-06', 6000000, 5000000000)")
    status, page = costs(owner, last)
    one, two, three = page["games"]
    check(status == 200 and page["plan"] is None and page["estimatedDollars"] is None and page["today"] is None and last in page["months"] and len(page["months"]) == 4, f"a month that is over, got {page}")
    adds_up(page)
    check(near(one["services"]["realtime"]["dollars"], 1.2) and near(one["services"]["rooms"]["countDollars"], 1.0) and near(one["services"]["loops"]["dollars"], 0.2) and near(one["services"]["rooms"]["cpuDollars"], 0.0002),
          f"each service by its price, got {one['services']}")
    check(near(one["services"]["mixed"]["countDollars"], 0.3) and near(one["services"]["mixed"]["memoryDollars"], 0.005) and near(one["undatedDollars"], 0.6 + 0.305), f"what came before has no day, got {one}")
    check([day[0] for day in one["days"]] == [5] and near(one["days"][0][3], 0.6), f"the others have theirs, got {one['days']}")
    # Ten million runs are in the plan. Eight are used up when the second game makes its six, so it pays for four
    check(one["services"]["plugins"]["dollars"] == 0 and two["services"]["plugins"]["paidRuns"] == 4000000 and near(two["days"][0][2], 0.8) and near(two["dollars"], 1.2), f"the plan pays for the first runs, got {two}")
    check(three["dollars"] == 0 and three["services"] == {} and three["days"] == [], "and a game that did nothing says so")

    # The month keeps the plan it had, whichever the account has today. The best one of a month counts, like on the bill
    sql(DATABASE, "DELETE FROM plan_history WHERE user_id = (SELECT id FROM users WHERE email = 'costs.owner@example.com')")
    sql(DATABASE, f"INSERT INTO plan_history (user_id, plan, since) SELECT id, h.name, h.at::timestamptz FROM users, (VALUES ('live', '{last}-02'), ('studio', '{last}-28')) h (name, at) WHERE email = 'costs.owner@example.com'")
    one, two, three = costs(owner, last)[1]["games"]
    check(two["services"]["plugins"]["paidRuns"] == 0 and near(two["dollars"], 0.4), f"a month on Live has the runs of Live, got {two}")

    # A deleted game stays where it cost something, and nowhere else
    for game, name in ((second, "Costs Two"), (third, "Costs Three")):
        check(call("POST", "/api/game/delete", {"gameId": game, "name": name}, cookie=owner)[0] == 200, "delete a game")
    check([(game["name"], game["deleted"]) for game in costs(owner, last)[1]["games"]] == [("Costs One", False), ("Costs Two", True)], "it is still on the bill of that month")
    check([game["name"] for game in costs(owner)[1]["games"]] == ["Costs One"], "and gone from this one")

    # Real use of this month: a loop and a room of one game stand apart, like the bill of the game has them together
    def panel(route, body):
        status, _, text = call("POST", f"/api/game/{route}", {"gameId": first, **body}, cookie=owner)
        check(status in (200, 201), f"{route}, got {status} {text}")
        return json.loads(text) if text else {}

    loop = panel("loops/create", {"name": "clock", "source": "ansekai.tick(function(ctx) end)", "tickRate": 8})["id"]
    panel("loops/publish", {"loopId": loop})
    panel("loops/start", {"loopId": loop})
    template = panel("rooms/templates/create", {"name": "arena", "source": ROOM_THAT_RUNS, "tickRate": 16, "playersOpen": True, "matchSize": 2, "matchWait": 30, "emptyClose": 60})["id"]
    panel("rooms/templates/publish", {"templateId": template})
    panel("rooms/open", {"template": "arena"})
    ending = time.time() + 40
    services = {}
    # The memory of a room that goes on is counted every five seconds
    while time.time() < ending and not (services.get("rooms", {}).get("cpuSeconds", 0) > 0 and services["rooms"]["megabyteMinutes"] > 0 and services.get("loops", {}).get("ticks", 0) > 20):
        time.sleep(0.7)
        page = costs(owner)[1]
        services = page["games"][0]["services"]
    check(set(services) == {"rooms", "loops"} and services["rooms"]["ticks"] > services["loops"]["ticks"] > 0 and services["rooms"]["megabyteMinutes"] > 0, f"the two are apart, got {services}")
    adds_up(page)
    check(len(page["games"][0]["days"]) in (1, 2) and page["games"][0]["undatedDollars"] < 1e-6, f"all of it has a day, got {page['games'][0]}")
    ending = time.time() + 20
    while time.time() < ending and sql(DATABASE, f"SELECT COALESCE(sum(room_ticks), 0) > 0 AND COALESCE(sum(loop_ticks), 0) > 0 FROM usage_days WHERE game_id = '{first}' AND day >= date_trunc('month', now() AT TIME ZONE 'UTC')") != "t":
        time.sleep(0.5)
    kept = sql(DATABASE, f"SELECT (SELECT sum(ticks) FROM loop_usage WHERE game_id = '{first}' AND month = date_trunc('month', now() AT TIME ZONE 'UTC')::date) = sum(room_ticks + loop_ticks) FROM usage_days "
                         f"WHERE game_id = '{first}' AND day >= date_trunc('month', now() AT TIME ZONE 'UTC')")
    check(kept == "t", "the days say the same as the month")
    bill = json.loads(call("GET", f"/api/game/usage?id={first}", cookie=owner)[2])["bill"]
    check(abs(bill["gameDollars"] - costs(owner)[1]["dollars"]) < 1e-3, f"and the page the same as the bill, got {bill['gameDollars']} and {costs(owner)[1]['dollars']}")
    panel("loops/delete", {"loopId": loop})

    answers = [costs(owner)[0] for _ in range(62)]
    check(429 in answers and costs(stranger)[0] == 200, "it asks every region, so it has an end")


def test_costs_nodes(admin, path):
    # Games on other servers: the main asks each of them and says who didn't answer
    node, url = start_node(0)
    code = forget_member(admin, path, url)
    status, _, text = call("POST", "/api/setup", {"role": "node", "code": code, "name": url, "language": "en", "region": "Europe"}, base=url)
    check(status == 201, f"a node joins, got {status} {text}")

    try:
        owner = new_account("costs.far@example.com")
        check(give_plan(owner, "studio") == 200, "a plan")
        near_by = json.loads(create_game(owner, "Near")[2])["game"]["id"]
        ending = time.time() + 30
        while time.time() < ending:
            status, _, text = call("POST", "/api/games", {"name": "Far", "region": "Europe"}, cookie=owner)
            if status == 201:
                break
            time.sleep(0.5)
        check(status == 201, f"a game there, got {status} {text}")
        far = json.loads(text)["game"]["id"]
        today = "(now() AT TIME ZONE 'UTC')::date"
        node_sql(f"INSERT INTO realtime_usage (game_id, month, read_bytes) VALUES ('{far}', date_trunc('month', {today})::date, 20000000000)")
        node_sql(f"INSERT INTO usage_days (game_id, day, read_bytes) VALUES ('{far}', {today}, 20000000000)")
        main_sql(f"INSERT INTO storage_usage (game_id, month, download_bytes) VALUES ('{near_by}', date_trunc('month', {today})::date, 10000000000)")
        main_sql(f"INSERT INTO storage_usage (game_id, month, download_bytes) VALUES ('{far}', date_trunc('month', {today})::date, 5000000000)")
        status, page = costs(owner)
        games = {game["name"]: game for game in page["games"]}
        check(status == 200 and page["silent"] == [] and near(games["Far"]["services"]["realtime"]["dollars"], 2) and near(games["Near"]["services"]["files"]["dollars"], 0.8) and near(games["Far"]["dollars"], 2.4) and games["Far"]["region"] == "Europe", f"both games, got {page}")
        adds_up(page)
        check(len(games["Far"]["days"]) == 1 and near(games["Near"]["undatedDollars"], 0.8), "with their days")

        # Only the main asks, and nobody through it for somebody else
        month = page["month"]
        check(call("GET", f"/api/network/costs?month={month}", base=url)[0] == 404 and call("GET", f"/api/network/costs?month={month}", cookie=owner)[0] == 404, "no ticket, no answer")
        ticket = json.loads(call("POST", "/api/game/ticket", {"gameId": far}, cookie=owner)[2])["ticket"]
        check(call("GET", f"/api/network/costs?month={month}", extra={"X-Ansekai-Ticket": ticket}, base=url)[0] == 404, "nor with a ticket for something else")

        stop_node(node)
        node = None
        status, page = costs(owner)
        check(status == 200 and page["silent"] == ["Europe"] and {game["name"]: game["dollars"] for game in page["games"]} == {"Near": 0.8, "Far": 0.4}, f"the others are there when one is away, got {page}")
    finally:
        if node:
            stop_node(node)
        main_sql(f"UPDATE games SET deleted_at = now(), home_stopped = true WHERE home = '{url}' AND deleted_at IS NULL")
        call("POST", "/api/admin/network/remove", {"name": url, "forget": True}, cookie=admin, extra={"X-Ansekai-Admin": path})
