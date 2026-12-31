"""The Operations page of the admin side: the stores the SDKs are on and the servers the admin pays for.

GitHub, npm, the two stores of Godot and Cost Explorer of AWS answer on OPERATIONS_PORT, the server never reaches the real ones.
"""

import http.server
import json
import threading
import time
from datetime import datetime, timezone

import alerts
from harness import *  # noqa: F401,F403

OPERATIONS_PORT = PORT + 45
KEY_ID = "AKIATESTOPERATIONS"
# What the fakes tell, the tests change them
fake = {"godot": "v1.1.0", "web": "v1.0.0", "npm": "1.0.0", "assetlib": "1.0.3", "store": ["v1.0.3", "v1.1.0"], "costs": []}


class FakeOutside(http.server.BaseHTTPRequestHandler):
    def log_message(self, *arguments):
        pass

    def answer(self, status, body):
        data = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        paths = {
            "/repos/ansekaihq/Ansekai-Godot/releases/latest": {"tag_name": fake["godot"]},
            "/repos/ansekaihq/Ansekai-Web/releases/latest": {"tag_name": fake["web"]},
            "/@ansekai%2Fweb": {"dist-tags": {"latest": fake["npm"]}},
            "/asset-library/api/asset/1234": {"version_string": fake["assetlib"]},
            "/api/v1/releases/ansekai/ansekai-godot/": [{"version": version} for version in fake["store"]],
        }
        self.answer(200, paths[self.path]) if self.path in paths else self.answer(404, {"message": "Not Found"})

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers.get("Content-Length", "0"))) or b"{}")
        signed = self.headers.get("Authorization", "").startswith(f"AWS4-HMAC-SHA256 Credential={KEY_ID}/")
        fake["costs"].append(body)

        if not signed or self.headers.get("X-Amz-Target") != "AWSInsightsIndexService.GetCostAndUsage":
            self.answer(403, {"message": "The security token included in the request is invalid."})
            return

        today = datetime.now(timezone.utc).strftime("%Y-%m-%d")
        group = lambda region, amount: {"Keys": [region], "Metrics": {"UnblendedCost": {"Amount": amount, "Unit": "USD"}}}
        self.answer(200, {"ResultsByTime": [{"TimePeriod": {"Start": today}, "Groups": [group("eu-central-1", "1.25"), group("us-east-1", "0.75")]}]})


def start_fake():
    server = http.server.ThreadingHTTPServer(("127.0.0.1", OPERATIONS_PORT), FakeOutside)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


def environment():
    return {"ANSEKAI_OPERATIONS_URL": f"http://127.0.0.1:{OPERATIONS_PORT}", "ANSEKAI_OPERATIONS_EVERY": "2", "ANSEKAI_STORE_GRACE": "0",
            "ANSEKAI_AWS_ACCESS_KEY_ID": KEY_ID, "ANSEKAI_AWS_SECRET_ACCESS_KEY": "test-secret"}


def test_operations(admin, path):
    head = {"X-Ansekai-Admin": path}

    def post(route, body):
        status, _, text = call("POST", f"/api/admin/operations{route}", body, cookie=admin, extra=head)
        return status, json.loads(text) if text else {}

    def overview():
        status, _, text = call("GET", "/api/admin/operations", cookie=admin, extra=head)
        return status, json.loads(text) if text else {}

    def listing(body, name):
        return next(item for item in body["listings"] if item["name"] == name)

    check(call("GET", "/api/admin/operations", cookie=admin)[0] == 404, "the operations are on the admin side only")

    # The costs of AWS came once at the start, signed with the key of AWS
    status, body = overview()
    check(status == 200 and body["costs"]["configured"] and body["costs"]["problem"] == "", f"the costs are set, got {status} {body.get('costs')}")
    check(fake["costs"] and "Filter" not in fake["costs"][0] and fake["costs"][0]["GroupBy"] == [{"Type": "DIMENSION", "Key": "REGION"}], "every service of the account is asked, by region")
    check(abs(body["costs"]["month"] - 2.0) < 0.001 and {r["region"] for r in body["costs"]["regions"]} == {"eu-central-1", "us-east-1"},
          f"this month by region, got {body['costs']}")
    asked = len(fake["costs"])

    # Every store needs an address it knows and a repository on GitHub
    check(post("/listings", {"name": "Web", "kind": "npm", "url": "https://example.com/web", "github": "ansekaihq/Ansekai-Web"})[1].get("error") == "invalid_url",
          "an address of the store")
    check(post("/listings", {"name": "Web", "kind": "npm", "url": "https://www.npmjs.com/package/@ansekai/web", "github": "nothing"})[1].get("error") == "invalid_github",
          "and a repository")
    check(post("/listings", {"name": "Web", "kind": "steam", "url": "https://www.npmjs.com/package/@ansekai/web", "github": "ansekaihq/Ansekai-Web"})[1].get("error") ==
          "invalid_url", "a store it knows")

    added = [
        {"name": "Web SDK", "kind": "npm", "url": "https://www.npmjs.com/package/@ansekai/web", "github": "https://github.com/ansekaihq/Ansekai-Web"},
        {"name": "Godot", "kind": "godot_assetlib", "url": "https://godotengine.org/asset-library/asset/1234", "github": "ansekaihq/Ansekai-Godot"},
        {"name": "Godot", "kind": "godot_store", "url": "https://store.godotengine.org/asset/ansekai/ansekai-godot/", "github": "ansekaihq/Ansekai-Godot"},
        {"name": "Unity", "kind": "unity", "url": "https://assetstore.unity.com/packages/tools/network/ansekai-123456", "github": "ansekaihq/Ansekai-Godot",
         "version": "v1.1.0"},
    ]

    for item in added:
        status, body = post("/listings", item)
        check(status == 200, f"{item['kind']} is added, got {status} {body}")

    check(listing(body, "Web SDK")["github"] == "ansekaihq/Ansekai-Web", "the address of a repository is kept as owner/repo")
    check(listing(body, "Unity")["version"] == "1.1.0", "Unity keeps the version the admin typed")

    # A look by hand: npm is up to date, the old library of Godot is behind, the new store has the latest
    # AWS was asked not quite an hour ago, however long this server runs already
    main_sql("UPDATE site_settings SET aws_costs_checked_at = now() - interval '59 minutes'")
    status, body = post("/check", {})
    by_kind = {item["kind"]: item for item in body["listings"]}
    check(status == 200 and by_kind["npm"]["version"] == "1.0.0" and by_kind["npm"]["latest"] == "1.0.0" and not by_kind["npm"]["behindSince"],
          f"npm shows the latest, got {by_kind.get('npm')}")
    check(by_kind["godot_assetlib"]["version"] == "1.0.3" and by_kind["godot_assetlib"]["latest"] == "1.1.0" and by_kind["godot_assetlib"]["behindSince"],
          f"the Asset Library is behind, got {by_kind.get('godot_assetlib')}")
    check(by_kind["godot_store"]["version"] == "1.1.0" and not by_kind["godot_store"]["behindSince"], f"the Asset Store has the highest release, got {by_kind.get('godot_store')}")
    check(not by_kind["unity"]["behindSince"] and body["behind"] == 1, f"one store is behind, got {body['behind']}")
    check(len(fake["costs"]) == asked, "a look by hand doesn't ask AWS again within the hour")
    main_sql("UPDATE site_settings SET aws_costs_checked_at = now() - interval '61 minutes'")
    check(post("/check", {})[0] == 200 and len(fake["costs"]) == asked + 1, "and once more after it")

    # Behind longer than the grace, the admins hear of it on their channels
    status, _, text = call("POST", "/api/admin/alerts", {"discordWebhook": f"http://127.0.0.1:{alerts.ALERTS_PORT}/discord"}, cookie=admin, extra=head)
    check(status == 200, f"a channel for the alerts, got {status} {text}")
    check(alerts.waited("discord", "Godot is behind on the Godot Asset Library") is not None, "the admins hear that a store is behind")

    # A new release on the store catches it up, the alert is over
    fake["assetlib"] = "1.1.0"
    ending = time.time() + 15

    while time.time() < ending and overview()[1]["behind"]:
        time.sleep(0.3)

    check(overview()[1]["behind"] == 0, "the loop sees the store catch up")
    ending = time.time() + 30
    resolved = lambda: any(m["channel"] == "discord" and "Resolved" in m["text"] and "Godot is behind on the Godot Asset Library" in m["text"] for m in alerts.received)

    while time.time() < ending and not resolved():
        time.sleep(0.2)

    check(resolved(), "and the alert is over")

    # A new release on GitHub puts Unity behind until the admin types the new version
    fake["godot"] = "v1.2.0"
    unity = next(item for item in post("/check", {})[1]["listings"] if item["kind"] == "unity")
    check(unity["behindSince"] and unity["latest"] == "1.2.0", f"Unity is behind a new release, got {unity}")
    status, body = post("/listings", {**added[3], "id": unity["id"], "version": "1.2.0"})
    check(status == 200 and next(item for item in post("/check", {})[1]["listings"] if item["kind"] == "unity")["behindSince"] == "",
          "the version typed by hand catches it up")

    # Servers: where each comes from, one on EC2 shows the cost of its region this month
    check(post("/servers", {"name": "fra-1", "provider": "AWS", "monthlyCost": -1, "currency": "USD"})[1].get("error") == "invalid_cost", "a cost of zero or more")
    check(post("/servers", {"name": "fra-1", "provider": "AWS", "monthlyCost": 0, "currency": "dollar"})[1].get("error") == "invalid_currency", "a currency of three letters")
    check(post("/servers", {"name": "fra-1", "provider": "AWS", "monthlyCost": 0, "currency": "USD", "renewsOn": "2026-02-31"})[1].get("error") == "invalid_date",
          "a real date")
    status, body = post("/servers", {"name": "fra-1", "provider": "AWS", "region": "Frankfurt", "monthlyCost": 0, "currency": "USD", "awsRegion": "eu-central-1",
                                     "address": "203.0.113.10"})
    check(status == 200, f"a server on EC2 is added, got {status} {body}")
    status, body = post("/servers", {"name": "ist-1", "provider": "Hetzner", "region": "Istanbul", "monthlyCost": 12.5, "currency": "EUR", "renewsOn": "2027-01-05",
                                     "panelUrl": "https://console.example.com", "notes": "bought in December"})
    servers = {server["name"]: server for server in body["servers"]}
    check(abs(servers["fra-1"]["awsMonth"] - 1.25) < 0.001, f"EC2 shows the cost of its region, got {servers['fra-1']}")
    check(servers["ist-1"]["monthlyCost"] == 12.5 and servers["ist-1"]["renewsOn"] == "2027-01-05" and "awsMonth" not in servers["ist-1"], "a server added by hand")

    status, body = post("/servers/delete", {"id": servers["ist-1"]["id"]})
    check(status == 200 and [server["name"] for server in body["servers"]] == ["fra-1"], "a server goes")
    status, body = post("/listings/delete", {"id": unity["id"]})
    check(status == 200 and len(body["listings"]) == 3, "a listing goes")
    check(post("/listings/delete", {"id": unity["id"]})[0] == 404, "once")
