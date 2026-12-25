"""Graphs of the admin side and of a game, and /metrics for Prometheus

A minute of the graphs is a second in the tests, so an hour is a minute.
"""

import json
import time

from harness import *  # noqa: F401,F403

TOKEN = "test-metrics-token-0123456789"


def environment():
    return {"ANSEKAI_METRICS_MINUTE": "1", "ANSEKAI_METRICS_TOKEN": TOKEN}


def test_metrics(admin, path):
    head = {"X-Ansekai-Admin": path}

    # Prometheus on this machine needs nothing, elsewhere the token of the env file
    status, headers, text = call("GET", "/metrics")
    check(status == 200 and headers.get("Content-Type", "").startswith("text/plain"), f"/metrics answers this machine, got {status}")

    for name in ("ansekai_requests_total{class=\"5xx\"}", "ansekai_request_duration_seconds_bucket{le=\"+Inf\"}", "ansekai_db_queries_total",
                 "process_resident_memory_bytes", "ansekai_connections", "ansekai_late_ticks_total"):
        check(name in text, f"/metrics has {name}")

    stranger = {"X-Ansekai-Client": "203.0.113.5"}
    check(call("GET", "/metrics", extra=stranger)[0] == 404, "a stranger without the token gets nothing")
    check(call("GET", "/metrics", extra={**stranger, "Authorization": "Bearer wrong"})[0] == 404, "nor with a wrong one")
    check(call("GET", "/metrics", extra={**stranger, "Authorization": f"Bearer {TOKEN}"})[0] == 200, "the token lets it in")

    # A game with players calling it
    owner = new_account("metrics.owner@example.com")
    status, _, text = create_game(owner, "Graphs")
    game_id = json.loads(text)["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}

    for index in range(5):
        call("POST", "/api/players/register", {"email": f"graph{index}@example.com", "password": "a good password"}, extra=key)

    def admin_metrics(query):
        status, _, text = call("GET", f"/api/admin/metrics?{query}", cookie=admin, extra=head)
        return status, json.loads(text) if text else {}

    def game_metrics(query, cookie=owner):
        status, _, text = call("GET", f"/api/game/metrics?id={game_id}&{query}", cookie=cookie)
        return status, json.loads(text) if text else {}

    check(call("GET", "/api/admin/metrics?range=1h", cookie=admin)[0] == 404, "the graphs of the server are on the admin side only")
    check(admin_metrics("range=forever")[0] == 400, "a range it knows")

    # A point every second here, the calls above land in one of the next ones
    ending = time.time() + 15
    server = None
    calls = 0

    while time.time() < ending:
        status, body = admin_metrics("range=1h")
        points = body.get("series", {}).get("points", [])
        server = next((point for point in points if point.get("requests", 0) > 0), None)
        # The calls may lie in two points, a second ends whenever it likes
        calls = sum(point.get("calls", 0) for point in game_metrics("range=1h")[1].get("points", []))

        if server and calls >= 5:
            break

        time.sleep(0.5)

    check(server is not None and body["node"] and body["nodes"], f"the server has points with its requests, got {body}")
    check(all(key in server for key in ("p95", "queries", "cpu", "memory", "connections", "rooms", "lateTicks")) and server["memory"] > 0, f"and every number, got {server}")
    check(server["queries"] > 0, "PostgreSQL is counted too")
    check(calls >= 5, f"the game has points with its calls, got {calls}")

    other = new_account("metrics.other@example.com")
    check(game_metrics("range=24h", cookie=other)[0] == 404, "another account sees no graphs of this game")
    check(game_metrics("range=7d")[0] == 200, "longer ranges are hours")

    # An hour of the tests is a minute: its minutes become one point
    ending = time.time() + 75
    hours = []

    while time.time() < ending and not hours:
        hours = admin_metrics("range=7d")[1].get("series", {}).get("points", [])
        time.sleep(2)

    check(hours and hours[0].get("requests", 0) > 0, f"the minutes of an hour become one point, got {hours[:1]}")
    check(admin_metrics("range=7d")[1]["series"]["resolution"] == 60, "the points of an hour")
