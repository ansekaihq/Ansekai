"""Plans paid through Paddle: checkouts, the signed webhook, cancels and the use above a plan charged once a month.

A Paddle of the tests answers on PADDLE_PORT, the server never reaches the real one.
"""
import hashlib
import hmac
import http.server
import itertools
import json
import subprocess
import sys
import threading
import time
import urllib.parse
from datetime import datetime, timedelta, timezone

import alerts
from faultproxy import FaultProxy
from harness import *  # noqa: F401,F403

WEBHOOK_SECRET = "pdl_ntfset_test_secret"
PRICES = {("studio", "month"): "pri_studio_month", ("studio", "year"): "pri_studio_year", ("live", "month"): "pri_live_month", ("live", "year"): "pri_live_year"}
# What Paddle sells them for, Studio a month comes with two free weeks
AMOUNTS = {"pri_studio_month": "4900", "pri_studio_year": "49000", "pri_live_month": "29900", "pri_live_year": "299000"}
# Prices the admin can type on the admin side: a cheaper Studio with its twin without the trial, one archived and one that doesn't renew. The tests of plans add
# their own: amount, interval, status, and more when it isn't the usual
OTHER_PRICES = {"pri_studio_month_again": ("4900", "month", "active"), "pri_studio_month_new": ("3900", "month", "active"), "pri_studio_month_new_again": ("3900", "month", "active"),
                "pri_studio_archived": ("4900", "month", "archived"), "pri_studio_once": ("4900", None, "active")}


def paddle_price(price):
    # Production has the prices of the sandbox with _live behind their name
    known = price.removesuffix("_live")
    amount, interval, status, *more = OTHER_PRICES[known] if known in OTHER_PRICES else (AMOUNTS[known], "year" if "year" in known else "month", "active")
    trial = {"interval": "day", "frequency": 14} if known in ("pri_studio_month", "pri_studio_month_new") else None
    cycle = {"interval": interval, "frequency": 1} if interval else None
    return {"id": price, "description": price, "status": status, "unit_price": {"amount": amount, "currency_code": "USD"}, "trial_period": trial, "billing_cycle": cycle,
            "product": {"name": "Studio" if "studio" in price else "Live"}, **(more[0] if more else {})}


def known_price(price):
    return price.removesuffix("_live") in {**AMOUNTS, **OTHER_PRICES}


USAGE_PRODUCT = "pro_usage"

# What the server asked the Paddle of the tests, the tests read it back
paddle = {"customers": {}, "transactions": [], "subscriptions": {}, "patches": [], "charges": [], "portals": [], "notifications": [], "replays": [], "calls": [],
          "charge_answer": "ok", "charged": [], "refusing": set(), "answering": threading.Event(), "holding": "/prices/", "looked_up": [], "no_products": False,
          "links": {}, "links_asked": [], "events": [], "customer_data": {}, "events_away": False, "events_refused": False}
paddle["answering"].set()  # Cleared, calls under the path of holding are taken and never answered
KEYS = ("Bearer pdl_sdbx_apikey_test", "Bearer pdl_live_apikey_test")
ids = itertools.count(1)


def environment():
    return {
        "ANSEKAI_PADDLE_ENVIRONMENT": "sandbox",
        "ANSEKAI_PADDLE_API_URL": f"http://127.0.0.1:{PADDLE_PORT}",
        "ANSEKAI_PADDLE_API_KEY": "pdl_sdbx_apikey_test",
        "ANSEKAI_PADDLE_WEBHOOK_SECRET": WEBHOOK_SECRET,
        "ANSEKAI_PADDLE_CLIENT_TOKEN": "test_client_token",
        # The first start takes these prices into the database, like on a server that had them in its env file. Studio by the month has a trial and the same price
        # without it, for an account that had a subscription before
        "ANSEKAI_PADDLE_PRICES": ",".join(f"{plan}:{interval}:{price}" + (":pri_studio_month_again" if price == "pri_studio_month" else "") for (plan, interval), price in PRICES.items()),
        "ANSEKAI_PADDLE_USAGE_PRODUCT": USAGE_PRODUCT,
        # Production has its own account, the admin switches to it on the admin side
        "ANSEKAI_PADDLE_PRODUCTION_API_KEY": "pdl_live_apikey_test",
        "ANSEKAI_PADDLE_PRODUCTION_WEBHOOK_SECRET": "pdl_ntfset_live_secret",
        "ANSEKAI_PADDLE_PRODUCTION_CLIENT_TOKEN": "live_client_token",
        "ANSEKAI_PADDLE_PRODUCTION_PRICES": ",".join(f"{plan}:{interval}:{price}_live" for (plan, interval), price in PRICES.items()),
        "ANSEKAI_BILLING_USAGE_EVERY": "2",
        "ANSEKAI_BILLING_CHECK_EVERY": "2",
        "ANSEKAI_BILLING_WEEK": "3",
        "ANSEKAI_SPEND_CHECK_EVERY": "1",
    }


def stamp(moment=None):
    return (moment or datetime.now(timezone.utc)).strftime("%Y-%m-%dT%H:%M:%S.%fZ")


# What the checkout of an account carries: the server gives it the proof that this customer is of this account
def carried(customer):
    return carried_by(main_sql(f"SELECT user_id FROM billing_customers WHERE customer_id = '{customer}'"), customer)


def carried_by(user, customer):
    return {"user_id": user, "proof": hmac.new(WEBHOOK_SECRET.encode(), f"checkout:{user}:{customer}".encode(), hashlib.sha256).hexdigest()}


def subscription(sub_id, customer, price, status="active", scheduled=None):
    now = datetime.now(timezone.utc)

    return {
        "id": sub_id,
        "status": status,
        "customer_id": customer,
        "updated_at": stamp(),
        "started_at": stamp(now),
        "current_billing_period": None if status == "canceled" else {"starts_at": stamp(now), "ends_at": stamp(now + timedelta(days=30))},
        "scheduled_change": scheduled,
        "items": [{"status": "active", "quantity": 1, "recurring": True, "price": paddle_price(price) if known_price(price) else {"id": price}}],
        "custom_data": carried(customer),
    }


class FakePaddle(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def answer(self, status, data, **meta):
        body = json.dumps({"data": data, "meta": {"request_id": "req_test", **meta}} if status < 400 else {"error": data}).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def hold(self):
        # A Paddle that takes the call and says nothing
        if self.path.startswith(paddle["holding"]):
            paddle["answering"].wait(30)

    def page(self, url, items, most, name="id"):
        """A list the way Paddle gives it: in the order of the ids, what comes after one of them, and never more at once than it allows."""
        asked = {key: value[0] for key, value in urllib.parse.parse_qs(url.query).items()}
        items = sorted((item for item in items if item[name] > asked.get("after", "")), key=lambda item: item[name], reverse=asked.get("order_by", "id[DESC]").endswith("[DESC]"))
        size = min(int(asked.get("per_page", most)), most)
        pagination = {"per_page": len(items[:size]), "next": f"https://api.paddle.test{url.path}?after={items[:size][-1][name] if items else ''}", "has_more": len(items) > size,
                      "estimated_total": len(items)}
        return self.answer(200, items[:size], pagination=pagination)

    def body(self):
        return json.loads(self.rfile.read(int(self.headers.get("Content-Length") or 0)) or b"null")

    def do_GET(self):
        url = urllib.parse.urlparse(self.path)

        if url.path == "/customers":
            email = urllib.parse.parse_qs(url.query).get("email", [""])[0]
            return self.answer(200, [{"id": customer, "email": email} for customer, known in paddle["customers"].items() if known == email])

        if url.path.startswith("/subscriptions/") and url.path.split("/")[2] in paddle["subscriptions"]:
            return self.answer(200, paddle["subscriptions"][url.path.split("/")[2]])

        # Notifications Paddle gave up on, the server sends them again
        if url.path == "/notifications":
            wanted = urllib.parse.parse_qs(url.query).get("status", [""])[0]
            return self.answer(200, [notification for notification in paddle["notifications"] if notification["status"] == wanted])

        # The transactions of one-time charges of a subscription, a charge whose answer was lost is among them. Or all of them since a moment
        if url.path == "/transactions":
            asked = {key: value[0] for key, value in urllib.parse.parse_qs(url.query).items()}
            return self.page(url, [transaction for transaction in paddle["charged"] if transaction["subscription_id"] == asked.get("subscription_id", transaction["subscription_id"])
                                   and transaction["origin"] == asked.get("origin", transaction["origin"]) and transaction["created_at"] >= asked.get("created_at[GTE]", "")], 30)

        # Everything that happened, also what no webhook took
        if url.path == "/events":
            since = urllib.parse.parse_qs(url.query).get("from", [""])[0]

            if paddle["events_away"]:
                return self.answer(503, {"type": "api_error", "code": "service_unavailable", "detail": "come back later"})

            # A key from before this server asked for events
            if paddle["events_refused"]:
                return self.answer(403, {"type": "request_error", "code": "forbidden", "detail": "You aren't permitted to perform this request."})

            return self.page(url, [event for event in paddle["events"] if event["occurred_at"] >= since], 200, "event_id")

        if url.path.startswith("/customers/") and url.path.split("/")[2] in paddle["customer_data"]:
            return self.answer(200, paddle["customer_data"][url.path.split("/")[2]])

        self.hold()

        # One transaction, of the account whose key asks: the sandbox knows nothing of production
        if url.path.startswith("/transactions/"):
            linked = paddle["links"].get((KEYS.index(self.headers.get("Authorization")), url.path.split("/")[2]))
            paddle["links_asked"].append(url.path.split("/")[2])

            if isinstance(linked, int):
                return self.answer(linked, {"type": "request_error", "code": "forbidden", "detail": "the key pdl_sdbx_apikey_test may not read this"})

            if linked:
                return self.answer(200, linked)

        if url.path.startswith("/prices/"):
            price = url.path.split("/")[2]

            # The admin side asks for the product too, the prices of the site are read without it
            if "include=product" in url.query:
                if paddle["no_products"]:
                    return self.answer(403, {"type": "request_error", "code": "forbidden", "detail": "the key may not read products"})

                paddle["looked_up"].append(price)

            if known_price(price):
                return self.answer(200, paddle_price(price))

        self.answer(404, {"type": "request_error", "code": "not_found", "detail": "nothing here"})

    def do_POST(self):
        body = self.body()
        path = self.path
        self.hold()

        if self.headers.get("Authorization") not in KEYS or self.headers.get("Paddle-Version") != "1":
            return self.answer(403, {"type": "request_error", "code": "forbidden", "detail": "bad key or version"})

        if path == "/customers":
            if body["email"] in paddle["customers"].values():
                return self.answer(409, {"type": "request_error", "code": "customer_already_exists", "detail": "exists"})

            customer = f"ctm_{next(ids):026d}"
            paddle["customers"][customer] = body["email"]
            paddle["customer_data"][customer] = {"id": customer, "status": "active", "name": body.get("name"), "email": body["email"], "custom_data": body.get("custom_data"), "created_at": stamp()}
            return self.answer(201, paddle["customer_data"][customer])

        if path == "/transactions":
            transaction = {"id": f"txn_{next(ids):026d}", "status": "draft", "origin": "api", "subscription_id": None, **body}
            paddle["transactions"].append(transaction)
            return self.answer(201, transaction)

        if path.startswith("/subscriptions/") and path.endswith("/cancel"):
            paddle["calls"].append(("cancel", path.split("/")[2]))
            sub = paddle["subscriptions"][path.split("/")[2]]
            if body.get("effective_from") == "immediately":
                sub.update(status="canceled", current_billing_period=None, scheduled_change=None, updated_at=stamp())
                return self.answer(200, sub)

            sub.update(scheduled_change={"action": "cancel", "effective_at": sub["current_billing_period"]["ends_at"], "resume_at": None}, updated_at=stamp())
            return self.answer(200, sub)

        if path.startswith("/notifications/") and path.endswith("/replay"):
            notification = next(item for item in paddle["notifications"] if item["id"] == path.split("/")[2])
            paddle["replays"].append(notification["id"])
            # Paddle sends a new notification of the same event, after it answered
            threading.Timer(0.2, lambda: send_event(notification["type"], notification["payload"]["data"], event_id=notification["payload"]["event_id"])).start()
            return self.answer(202, {"notification_id": f"ntf_{next(ids):026d}"})

        if path.startswith("/subscriptions/") and path.endswith("/charge"):
            paddle["calls"].append(("charge", path.split("/")[2]))
            paddle["charges"].append({"subscription": path.split("/")[2], **body})

            if paddle["charge_answer"] == "refused":
                return self.answer(400, {"type": "request_error", "code": "subscription_payment_declined", "detail": "the card refused it"})

            # lost: Paddle charged and the answer never came, broken: Paddle failed before it charged
            if paddle["charge_answer"] != "broken":
                cents = sum(int(item["price"]["unit_price"]["amount"]) for item in body["items"])
                paddle["charged"].append({"id": f"txn_{next(ids):026d}", "status": "completed", "origin": "subscription_charge", "subscription_id": path.split("/")[2],
                                          "customer_id": paddle["subscriptions"][path.split("/")[2]]["customer_id"], "created_at": stamp(), "custom_data": None, "currency_code": "USD",
                                          "items": [{"quantity": item["quantity"], "proration": None, "price": {"id": f"pri_{next(ids):026d}", "type": "custom", **item["price"]}} for item in body["items"]],
                                          "details": {"totals": {"subtotal": str(cents), "discount": "0", "tax": "0", "total": str(cents), "currency_code": "USD"}}})

            if paddle["charge_answer"] in ("lost", "broken"):
                return self.answer(502, {"type": "api_error", "code": "internal_error", "detail": "the answer got lost"})

            return self.answer(200, paddle["subscriptions"][path.split("/")[2]])

        # Ending a trial now charges the subscription and makes it active
        if path.startswith("/subscriptions/") and path.endswith("/activate"):
            paddle["calls"].append(("activate", path.split("/")[2]))
            sub = paddle["subscriptions"][path.split("/")[2]]

            if sub["id"] in paddle["refusing"]:
                return self.answer(400, {"type": "request_error", "code": "subscription_payment_declined", "detail": "the card refused it"})

            sub.update(status="active", updated_at=stamp())
            return self.answer(200, sub)

        if path.startswith("/customers/") and path.endswith("/portal-sessions"):
            paddle["portals"].append({"customer": path.split("/")[2], **body})
            return self.answer(201, {"id": "cpls_test", "urls": {"general": {"overview": "https://customer-portal.paddle.test/overview"},
                                                                  "subscriptions": [{"id": "x", "update_subscription_payment_method": "https://customer-portal.paddle.test/card"}]}})

        self.answer(404, {"type": "request_error", "code": "not_found", "detail": "nothing here"})

    def do_PATCH(self):
        body = self.body()
        sub = paddle["subscriptions"][self.path.split("/")[2]]
        paddle["patches"].append({"subscription": sub["id"], **body})

        if "items" in body:
            sub["items"] = [{"status": "active", "quantity": 1, "recurring": True, "price": {"id": body["items"][0]["price_id"]}}]

        if "scheduled_change" in body:
            sub["scheduled_change"] = body["scheduled_change"]

        sub["updated_at"] = stamp()
        self.answer(200, sub)


def start_paddle():
    server = http.server.ThreadingHTTPServer(("127.0.0.1", PADDLE_PORT), FakePaddle)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


# An event of Paddle to the webhook, signed like Paddle signs: HMAC-SHA256 of the time, a colon and the raw body
def send_event(event_type, data, event_id=None, secret=WEBHOOK_SECRET, when=None, base=BASE, occurred=None):
    event = {"event_id": event_id or f"evt_{next(ids):026d}", "event_type": event_type, "occurred_at": occurred or stamp(), "data": json.loads(json.dumps(data))}
    body = json.dumps({**event, "notification_id": "ntf_test"})

    # Paddle keeps what happened for ninety days, whether anybody heard of it or not
    if secret == WEBHOOK_SECRET and all(known["event_id"] != event["event_id"] for known in paddle["events"]):
        paddle["events"].append(event)

    moment = str(int(when if when is not None else time.time()))
    signature = hmac.new(secret.encode(), f"{moment}:{body}".encode(), hashlib.sha256).hexdigest()
    request = urllib.request.Request(base + "/api/billing/paddle", data=body.encode(), method="POST",
                                     headers={**PANEL, "Content-Type": "application/json", "Paddle-Signature": f"ts={moment};h1={signature}"})

    try:
        with urllib.request.urlopen(request, timeout=10) as response:
            return response.status
    except urllib.error.HTTPError as error:
        return error.code


def plan_of(cookie):
    return json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]["plan"]


def wait_until(condition, what, seconds=15):
    ending = time.time() + seconds

    while time.time() < ending:
        if condition():
            return

        time.sleep(0.2)

    check(False, what)


class PlansPage:
    """The page Plans of the admin side. The server of the tests asks for no second step, so a critical change only takes the state it was decided on"""

    def __init__(self, admin, path):
        self.cookie, self.head = admin, {"X-Ansekai-Admin": path}

    def get(self, route="", cookie=None):
        status, _, text = call("GET", "/api/admin/plans" + route, cookie=cookie or self.cookie, extra=self.head)
        return status, json.loads(text) if text else {}

    def plan(self, plan):
        return next((item for item in self.get()[1]["plans"] if item["id"] == plan), None)

    def post(self, route, body, cookie=None):
        body = {"revision": self.get()[1]["revision"], **body}
        status, _, text = call("POST", "/api/admin/plans/" + route, body, cookie=cookie or self.cookie, extra=self.head)
        return status, json.loads(text) if text else {}

    def sell_for(self, plan, month, year, environment="sandbox"):
        """Codes of a plan, each like pri_a, pri_a:pri_without_its_trial or None"""
        typed = lambda code: code and dict(zip(("id", "again"), (code + ":").split(":")))
        return self.post("save", {"id": plan, "prices": {environment: {"month": typed(month), "year": typed(year)}}})


def test_billing():
    owner = new_account("billing.owner@example.com")

    def billing(path="", body=None, cookie=owner):
        status, _, text = call("POST" if body is not None else "GET", "/api/billing" + path, body, cookie=cookie)
        return status, json.loads(text) if text else {}

    status, state = billing()
    check(status == 200 and state["enabled"] and state["environment"] == "sandbox" and state["clientToken"] == "test_client_token", f"payments are on, got {status} {state}")
    check(state["intervals"] == {"studio": ["month", "year"], "live": ["month", "year"]} and state["subscription"] is None, "with the plans Paddle sells and no subscription yet")
    check(state["offers"]["studio"]["month"] == {"cents": 4900, "currency": "USD", "trial": {"interval": "day", "frequency": 14}}, f"the price and trial come from Paddle, got {state['offers']}")
    check(state["offers"]["live"]["year"] == {"cents": 299000, "currency": "USD", "trial": None}, "a price without a trial has none")
    check(call("GET", "/api/billing")[0] == 401, "only for an account")
    status, _, text = call("GET", "/api/billing/offers")
    check(status == 200 and json.loads(text)["offers"] == state["offers"] and "clientToken" not in json.loads(text), "the prices are public for the landing, nothing else is")

    # A checkout: the server makes the customer of the account, Paddle.js opens with it and the price; the webhook places the subscription by that customer
    check(billing("/checkout", {"plan": "solo", "interval": "month", "acceptTerms": True})[0] == 400, "the free plan isn't sold")
    check(billing("/checkout", {"plan": "studio", "interval": "week", "acceptTerms": True})[0] == 400, "nor an interval Paddle has no price for")
    status, body = billing("/checkout", {"plan": "studio", "interval": "month"})
    check(status == 400 and body["error"] == "terms_required", "nothing is sold without the terms and the refund policy accepted")
    status, made = billing("/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True})
    check(sql_count(f"SELECT count(*) FROM terms_acceptances WHERE user_id = '{made.get('userId')}' AND kind = 'purchase' AND detail = 'studio:month'") == "1", "the acceptance of a purchase is kept")
    user_id = json.loads(call("GET", "/api/auth/me", cookie=owner)[2])["user"]["id"]
    customer = made["customerId"]
    check(status == 200 and made["priceId"] == "pri_studio_month" and made["userId"] == user_id, f"a checkout gives Paddle.js the customer and the price, got {status} {made}")
    check({"user_id": user_id, "proof": made["proof"]} == carried(customer), "and the proof that they belong together")
    check(paddle["customers"][customer] == "billing.owner@example.com" and not paddle["transactions"], "the customer of Paddle has the email of the account, no draft is left in Paddle")
    check(billing("/checkout", {"plan": "live", "interval": "year", "acceptTerms": True})[1]["customerId"] == customer, "a second checkout keeps the customer")

    # The webhook only takes what Paddle signed, recently
    sub = subscription("sub_owner", customer, "pri_studio_month")
    paddle["subscriptions"]["sub_owner"] = sub
    check(send_event("subscription.created", sub, secret="pdl_ntfset_someone_else") == 401, "a wrong signature is refused")
    check(send_event("subscription.created", sub, when=time.time() - 3600) == 401, "and a signature an hour old")
    check(plan_of(owner) == "solo", "the plan didn't move")
    check(send_event("subscription.created", sub, event_id="evt_first") == 200 and plan_of(owner) == "studio", "a signed subscription gives the account its plan")
    check(sql_count(f"SELECT count(*) FROM billing_events WHERE id = 'evt_first'") == "1", "the event is kept")
    check(send_event("subscription.created", sub, event_id="evt_first") == 200, "the same event again is answered")

    status, state = billing()
    check(state["subscription"]["plan"] == "studio" and state["subscription"]["status"] == "active" and state["subscription"]["periodEndsAt"], f"the panel sees the subscription, got {state}")
    check((state["subscription"]["planName"], state["subscription"]["cents"], state["subscription"]["currency"]) == ("Studio", 4900, "USD"), f"with its name and what it pays, got {state['subscription']}")
    check(billing("/checkout", {"plan": "live", "interval": "month", "acceptTerms": True})[0] == 409, "a second subscription isn't sold to the same account")
    check(call("POST", "/api/plan", {"plan": "solo"}, cookie=owner)[0] == 409, "a plan paid through Paddle doesn't change around it")

    # A running subscription keeps its plan and interval: no move up, down or to a year, only a cancel, and a new plan after it ends
    check(billing("/change", {"plan": "live", "interval": "month"})[0] == 404, "a running subscription isn't changed")
    check(billing("/checkout", {"plan": "studio", "interval": "year", "acceptTerms": True})[1].get("error") == "already_subscribed", "nor bought again for a year")

    late = dict(paddle["subscriptions"]["sub_owner"], updated_at=stamp(datetime.now(timezone.utc) - timedelta(days=1)), items=[{"price": {"id": "pri_live_year"}}])
    send_event("subscription.updated", late)
    check(billing()[1]["subscription"]["plan"] == "studio" and plan_of(owner) == "studio", "an older copy that comes late is left alone")

    # A cancel waits for the end of the period and can be taken back until then
    status, body = billing("/cancel", {})
    check(status == 200 and body["subscription"]["cancelAt"] and plan_of(owner) == "studio", f"a cancel keeps the plan until the period ends, got {status} {body}")
    check(billing("/checkout", {"plan": "live", "interval": "month", "acceptTerms": True})[1].get("error") == "already_subscribed", "a new plan waits until the canceled one ends")
    status, body = billing("/resume", {})
    check(status == 200 and body["subscription"]["cancelAt"] is None and paddle["patches"][-1] == {"subscription": "sub_owner", "scheduled_change": None}, "taking it back")

    status, body = billing("/portal", {})
    check(status == 200 and body["url"].endswith("/overview") and body["paymentUrl"].endswith("/card"), f"the portal of Paddle for the card and the invoices, got {body}")
    check(paddle["portals"][-1] == {"customer": customer, "subscription_ids": ["sub_owner"]}, "for this customer and subscription")

    # A payment that failed keeps the plan while Paddle tries again, a canceled subscription ends it
    send_event("subscription.past_due", dict(paddle["subscriptions"]["sub_owner"], status="past_due", updated_at=stamp()))
    check(plan_of(owner) == "studio" and billing()[1]["subscription"]["status"] == "past_due", "past due keeps the plan")
    send_event("subscription.canceled", dict(paddle["subscriptions"]["sub_owner"], status="canceled", current_billing_period=None, updated_at=stamp()))
    check(plan_of(owner) == "solo" and billing()[1]["subscription"] is None, "a canceled subscription moves the account to the free plan")

    # Once it ended any plan can be bought again
    status, made = billing("/checkout", {"plan": "live", "interval": "year", "acceptTerms": True})
    check(status == 200 and made["priceId"] == "pri_live_year" and made["customerId"] == customer, f"after the end a new plan is sold, got {status} {made}")

    # Use above the credit of the plan is charged every week, up to the overage limit the developer set
    other = new_account("billing.usage@example.com")
    game = json.loads(create_game(other, "Billed Game")[2])["game"]["id"]
    usage_customer = billing("/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True}, cookie=other)[1]["customerId"]
    paddle["subscriptions"]["sub_usage"] = subscription("sub_usage", usage_customer, "pri_studio_month")
    send_event("subscription.created", paddle["subscriptions"]["sub_usage"])
    check(plan_of(other) == "studio", "a second account subscribes")

    def charges_of(sub_id):
        return [charge for charge in paddle["charges"] if charge["subscription"] == sub_id]

    def add_runs(runs):
        main_sql(f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{game}', date_trunc('month', now() AT TIME ZONE 'UTC')::date, {runs}) "
                 f"ON CONFLICT (game_id, month) DO UPDATE SET runs = plugin_usage.runs + EXCLUDED.runs")

    # The limits: the account never under its games together, a game never above what the account leaves
    check(billing("/game-limit", {"gameId": game, "cents": 100}, cookie=other)[1].get("error") == "limit_above_account", "a game can't pass the limit of the account")
    check(billing("/limit", {"cents": 2500}, cookie=other)[0] == 200, "the account allows 25 dollars")
    status, body = billing("/game-limit", {"gameId": game, "cents": 2500}, cookie=other)
    check(status == 200 and body["overage"]["gamesLimit"] == 2500 and body["overage"]["credit"] == 2000, f"the game allows all of it, got {body}")
    check(billing("/limit", {"cents": 2000}, cookie=other)[1].get("error") == "limit_below_games", "the account can't go under its games")
    check(billing("/limit", {"cents": -1}, cookie=other)[0] == 400 and billing("/game-limit", {"gameId": game, "cents": 1}, cookie=owner)[0] == 404,
          "a limit is a number, a game only takes the limit of its owner")

    # 10 million runs come with Studio, each million above costs 20 cents: 160 million is 30 dollars of use, 10 above the credit of 20
    add_runs(160000000)
    wait_until(lambda: len(charges_of("sub_usage")) == 1, "a week later the use above the credit is charged")
    price = charges_of("sub_usage")[0]["items"][0]["price"]
    check(charges_of("sub_usage")[0]["effective_from"] == "immediately" and price["unit_price"] == {"amount": "1000", "currency_code": "USD"} and price["product_id"] == USAGE_PRODUCT,
          f"10 dollars under the product of usage, got {charges_of('sub_usage')}")
    check(price["description"].startswith("Use above the Studio plan in "), f"named for its month, got {price['description']}")

    # Paddle tells the transaction of the charge, then a refund of a part of it: the charge shows it and nothing is charged again for it
    send_event("transaction.completed", {"id": "txn_usage", "status": "completed", "origin": "subscription_charge", "subscription_id": "sub_usage",
                                         "details": {"totals": {"subtotal": "1000", "total": "1180", "currency_code": "USD"}}})
    wait_until(lambda: main_sql("SELECT transaction_id FROM overage_charges WHERE subscription_id = 'sub_usage'") == "txn_usage", "the charge knows its transaction")
    refund = {"id": "adj_usage", "action": "refund", "status": "pending_approval", "transaction_id": "txn_usage", "subscription_id": "sub_usage",
              "customer_id": usage_customer, "reason": "asked by the customer", "totals": {"subtotal": "400", "total": "472", "currency_code": "USD"},
              "created_at": stamp(), "updated_at": stamp()}
    send_event("adjustment.created", refund)
    check(main_sql("SELECT refunded_cents FROM overage_charges WHERE transaction_id = 'txn_usage'") == "0", "a refund that waits for approval returns nothing yet")
    late = stamp()
    send_event("adjustment.updated", {**refund, "status": "approved", "updated_at": late})
    check(main_sql("SELECT refunded_cents FROM overage_charges WHERE transaction_id = 'txn_usage'") == "400", "an approved refund shows on the charge")
    send_event("adjustment.updated", {**refund, "status": "pending_approval", "updated_at": stamp(datetime.now(timezone.utc) - timedelta(minutes=5))})
    check(main_sql("SELECT status FROM billing_adjustments WHERE id = 'adj_usage'") == "approved", "an older copy of the refund doesn't undo it")
    check(billing(cookie=other)[1]["charges"][0]["refundedCents"] == 400, "the panel shows the refund")

    # Under a dollar waits for the next week
    add_runs(2000000)
    time.sleep(7)
    check(len(charges_of("sub_usage")) == 1, "40 cents isn't charged")

    # Past the limit nothing more is owed: 25 dollars at most, 15 more
    add_runs(500000000)
    wait_until(lambda: len(charges_of("sub_usage")) == 2, "the next week charges the rest")
    check(charges_of("sub_usage")[1]["items"][0]["price"]["unit_price"]["amount"] == "1500", f"up to the limit, got {charges_of('sub_usage')[1]}")
    # Paddle has the charge a moment before the server heard that it went through
    wait_until(lambda: billing(cookie=other)[1]["charges"][0]["status"] != "unsure", "Paddle answered the charge")
    state = billing(cookie=other)[1]
    check(state["charges"][0]["cents"] == 1500 and state["charges"][0]["status"] == "charged" and state["overage"]["reached"], f"the panel lists the charges, got {state['charges']}")

    # The limit was reached: what costs stops, signing in goes on
    check(call("POST", "/api/game/auth-method", {"gameId": game, "method": "email_password", "enabled": True}, cookie=other)[0] == 200, "players for the limit")
    key = {"X-Ansekai-Key": game_detail(other, game)["apiKey"]}
    signed = call("POST", "/api/players/register", {"email": "limit.player@example.com", "password": "a good password"}, extra=key)
    check(signed[0] == 201, f"a player still signs up, got {signed[0]}")
    player = {**key, "Authorization": f"Bearer {json.loads(signed[2])['token']}"}
    status, _, text = call("POST", "/api/cache/set", {"key": "x", "value": 1}, extra=player)
    check(status == 403 and json.loads(text)["error"] == "overage_limit", f"the cache waits, got {status} {text}")
    check(mail_to("billing.usage@example.com", "overage_limit") is not None, "the developer hears of it")

    # A limit that goes up lets it go on; the weekly look waits now so the cancel below is the one that charges
    main_sql(f"UPDATE overage_weeks SET next_at = now() + interval '1 hour' WHERE user_id = (SELECT id FROM users WHERE email = 'billing.usage@example.com')")
    check(billing("/limit", {"cents": 100000}, cookie=other)[0] == 200 and billing("/game-limit", {"gameId": game, "cents": 100000}, cookie=other)[0] == 200, "the limits go up")
    wait_until(lambda: call("POST", "/api/cache/set", {"key": "x", "value": 1}, extra=player)[0] == 200, "the cache works again")

    # A cancel charges what is owed first, then cancels
    add_runs(100000000)
    paddle["calls"].clear()
    status, body = billing("/cancel", {}, cookie=other)
    check(status == 200 and body["subscription"]["cancelAt"], f"the subscription is canceled, got {status} {body}")
    check(paddle["calls"][:2] == [("charge", "sub_usage"), ("cancel", "sub_usage")], f"after its use is charged, got {paddle['calls']}")
    # 762 million runs in all is 150.40 dollars of use, 130.40 above the credit, 25 of it charged already
    check(main_sql("SELECT reason || ' ' || cents FROM overage_charges WHERE subscription_id = 'sub_usage' ORDER BY id DESC LIMIT 1") == "cancel 10540",
          "the rest under the higher limit")
    check(not charges_of("sub_owner"), "an account without use above its plan isn't charged")

    # Without a subscription nothing can be charged: the credit of Solo is all a game may use
    solo = new_account("billing.solo@example.com")
    solo_game = json.loads(create_game(solo, "Solo Game")[2])["game"]["id"]
    check(call("POST", "/api/game/auth-method", {"gameId": solo_game, "method": "email_password", "enabled": True}, cookie=solo)[0] == 200, "players of solo")
    solo_key = {"X-Ansekai-Key": game_detail(solo, solo_game)["apiKey"]}
    solo_player = {**solo_key, "Authorization": f"Bearer {json.loads(call('POST', '/api/players/register', {'email': 'solo.player@example.com', 'password': 'a good password'}, extra=solo_key)[2])['token']}"}
    check(call("POST", "/api/cache/set", {"key": "x", "value": 1}, extra=solo_player)[0] == 200, "under the credit of 2 dollars the cache works")
    check(billing("/limit", {"cents": 5000}, cookie=solo)[0] == 200 and billing(cookie=solo)[1]["overage"]["chargeable"] is False, "a limit without a subscription allows nothing")
    # 1 million runs come with Solo, 20 million is 3.80 dollars
    main_sql(f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{solo_game}', date_trunc('month', now() AT TIME ZONE 'UTC')::date, 20000000) "
             f"ON CONFLICT (game_id, month) DO UPDATE SET runs = plugin_usage.runs + EXCLUDED.runs")
    wait_until(lambda: call("POST", "/api/cache/set", {"key": "x", "value": 1}, extra=solo_player)[0] == 403, "past the credit the cache waits")

    # A subscription past its period without news from Paddle: the server asks Paddle itself and learns that it ended
    lost = new_account("billing.lost@example.com")
    lost_customer = billing("/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True}, cookie=lost)[1]["customerId"]
    paddle["subscriptions"]["sub_lost"] = subscription("sub_lost", lost_customer, "pri_studio_month")
    send_event("subscription.created", paddle["subscriptions"]["sub_lost"])
    check(plan_of(lost) == "studio" and main_sql("SELECT started_at IS NOT NULL AND period_starts_at IS NOT NULL FROM billing_subscriptions WHERE id = 'sub_lost'") == "t",
          "a subscription keeps when it started and when its period began")
    paddle["subscriptions"]["sub_lost"].update(status="canceled", current_billing_period=None, updated_at=stamp())
    main_sql("UPDATE billing_subscriptions SET period_ends_at = now() - interval '2 days' WHERE id = 'sub_lost'")
    wait_until(lambda: plan_of(lost) == "solo", "the end that never arrived is learned from Paddle")

    # A notification that never arrived is sent again and taken once
    replayed = new_account("billing.replayed@example.com")
    replayed_customer = billing("/checkout", {"plan": "live", "interval": "month", "acceptTerms": True}, cookie=replayed)[1]["customerId"]
    paddle["subscriptions"]["sub_replayed"] = subscription("sub_replayed", replayed_customer, "pri_live_month")
    paddle["notifications"].append({"id": "ntf_lost", "type": "subscription.created", "status": "failed", "origin": "event",
                                    "payload": {"event_id": "evt_lost", "event_type": "subscription.created", "data": paddle["subscriptions"]["sub_replayed"]}})
    wait_until(lambda: plan_of(replayed) == "live", "a notification Paddle gave up on is sent again")
    time.sleep(5)
    check(paddle["replays"] == ["ntf_lost"], f"and only once, its event was taken, got {paddle['replays']}")


def test_plan_ends(admin, path):
    head = {"X-Ansekai-Admin": path}

    def me(cookie):
        return json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]

    def subscribe(email, sub_id):
        cookie = new_account(email)
        customer = json.loads(call("POST", "/api/billing/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True}, cookie=cookie)[2])["customerId"]
        paddle["subscriptions"][sub_id] = subscription(sub_id, customer, "pri_studio_month")
        send_event("subscription.created", paddle["subscriptions"][sub_id])
        check(plan_of(cookie) == "studio", f"{email} pays for Studio")

        for number in range(3):
            check(create_game(cookie, f"Ends {number}")[0] == 201, "games under the plan")

        return cookie

    def locked_ids(cookie):
        return [game["id"] for game in json.loads(call("GET", "/api/games", cookie=cookie)[2])["games"] if game["locked"]]

    # A payment that fails and then ends the subscription: the plan goes down, the games above the free plan are locked and the notice says why
    payer = subscribe("ends.payment@example.com", "sub_ends_pay")
    send_event("subscription.past_due", dict(paddle["subscriptions"]["sub_ends_pay"], status="past_due", updated_at=stamp()))
    state = me(payer)
    check(state["paymentFailed"] and state["lockedGames"] == 0 and plan_of(payer) == "studio", "a failed payment only warns while Paddle tries again")
    send_event("subscription.canceled", dict(paddle["subscriptions"]["sub_ends_pay"], status="canceled", current_billing_period=None, updated_at=stamp()))
    state = me(payer)
    check(state["plan"] == "solo" and state["lockedGames"] == 2 and state["lockedByPayment"] and not state["paymentFailed"], f"the subscription ended after a failed payment, got {state}")
    locked = locked_ids(payer)
    check(len(locked) == 2 and call("POST", "/api/game/loops/create", {"gameId": locked[0], "name": "x"}, cookie=payer)[0] == 423, "the locked games change nothing")

    # The admin ends a plan that is paid through Paddle: the subscription is canceled at once, not at the end of its period
    canceled = subscribe("ends.admin@example.com", "sub_ends_admin")
    paddle["calls"].clear()
    user_id = me(canceled)["id"]
    status, _, text = call("POST", "/api/admin/users/cancel-plan", {"userId": user_id}, cookie=admin, extra=head)
    check(status == 200 and json.loads(text)["user"]["plan"] == "solo", f"the admin ends the plan, got {status} {text}")
    check(("cancel", "sub_ends_admin") in paddle["calls"] and paddle["subscriptions"]["sub_ends_admin"]["status"] == "canceled", "Paddle canceled it at once")
    state = me(canceled)
    check(state["lockedGames"] == 2 and not state["lockedByPayment"], f"the games are locked and the notice doesn't blame a payment, got {state}")

    # Two subscriptions of one account, like a checkout made twice: the admin ends both, the second one doesn't keep the plan
    twice = subscribe("ends.twice@example.com", "sub_ends_twice_a")
    customer = paddle["subscriptions"]["sub_ends_twice_a"]["customer_id"]
    paddle["subscriptions"]["sub_ends_twice_b"] = subscription("sub_ends_twice_b", customer, "pri_live_month")
    send_event("subscription.created", paddle["subscriptions"]["sub_ends_twice_b"])
    check(plan_of(twice) == "live", "the second subscription gives Live")

    # Paddle answers the cancel of one with a price this server sells no more, the answer can't be kept but the subscription still ends here
    paddle["subscriptions"]["sub_ends_twice_b"]["items"][0]["price"]["id"] = "pri_gone"
    paddle["calls"].clear()
    status, _, text = call("POST", "/api/admin/users/cancel-plan", {"userId": me(twice)["id"]}, cookie=admin, extra=head)
    check(status == 200 and json.loads(text)["user"]["plan"] == "solo", f"the admin ends the plan of both, got {status} {text}")
    check(("cancel", "sub_ends_twice_a") in paddle["calls"] and ("cancel", "sub_ends_twice_b") in paddle["calls"], f"Paddle canceled both, got {paddle['calls']}")

    # An older event of the second one that comes late doesn't start it again
    late = dict(subscription("sub_ends_twice_b", customer, "pri_live_month"), updated_at=stamp(datetime.now(timezone.utc) - timedelta(minutes=5)))
    send_event("subscription.updated", late)
    check(plan_of(twice) == "solo", "a late event of before the cancel leaves the plan down")

    # A gift that runs out: the billing loop takes the plan back by itself
    gifted = new_account("ends.gift@example.com")
    gift_id = me(gifted)["id"]

    check(call("POST", "/api/admin/users/gift", {"userId": gift_id, "plan": "live", "months": 1}, cookie=admin, extra=head)[0] == 200 and plan_of(gifted) == "live", "a month of Live is given")

    for number in range(3):
        check(create_game(gifted, f"Gift {number}")[0] == 201, "games the gift has room for")

    main_sql(f"UPDATE plan_gifts SET starts_at = now() - interval '2 months', ends_at = now() - interval '1 minute' WHERE user_id = '{gift_id}'")
    wait_until(lambda: plan_of(gifted) == "solo", "the gift ended and the plan went back", 30)
    # The plan shows a moment before the games are locked
    wait_until(lambda: me(gifted)["lockedGames"] == 2, "and the games above the free plan are locked")
    check(not me(gifted)["lockedByPayment"], "without a word of a payment that failed")


def test_balance():
    buyer = new_account("balance.buyer@example.com")

    def billing(path="", body=None):
        status, _, text = call("POST" if body is not None else "GET", "/api/billing" + path, body, cookie=buyer)
        return status, json.loads(text) if text else {}

    def balance():
        return billing()[1]["balance"]

    check(balance()["cents"] == 0 and balance()["stopRegionsCents"] == 200 and balance()["stopGameCents"] == 50 and balance()["amounts"] == [1000, 2500, 5000], f"a new account has nothing paid ahead, got {balance()}")
    check(billing("/topup", {"cents": 499, "acceptTerms": True})[1].get("error") == "invalid_amount" and billing("/topup", {"cents": 1000001, "acceptTerms": True})[1].get("error") == "invalid_amount",
          "a top-up is 5 dollars at least and 10 thousand at most")
    check(billing("/topup", {"cents": 1000})[1].get("error") == "terms_required", "a top-up takes the terms")

    status, answer = billing("/topup", {"cents": 2500, "acceptTerms": True})
    check(status == 200 and answer["transactionId"].startswith("txn_") and answer["customerId"].startswith("ctm_"), f"a top-up gives a transaction for the checkout, got {status} {answer}")
    sent = next(item for item in paddle["transactions"] if item["id"] == answer["transactionId"])
    price = sent["items"][0]["price"]
    check(price["unit_price"] == {"amount": "2500", "currency_code": "USD"} and price["product_id"] == USAGE_PRODUCT and sent["customer_id"] == answer["customerId"],
          f"25 dollars under the product of usage for the customer, got {sent}")
    check(balance()["cents"] == 0, "nothing is on the balance before it is paid")

    paid = {"id": answer["transactionId"], "status": "completed", "origin": "web", "customer_id": answer["customerId"],
            "details": {"totals": {"subtotal": "2500", "tax": "500", "total": "3000", "fee": "200", "earnings": "2300", "currency_code": "USD"}}}
    send_event("transaction.completed", paid)
    send_event("transaction.completed", paid)
    check(balance()["cents"] == 2500 and len(balance()["topups"]) == 1, f"once paid it is on the balance once, got {balance()}")
    check(main_sql(f"SELECT fee_cents || ' ' || earnings_cents FROM balance_topups WHERE transaction_id = '{answer['transactionId']}'") == "200 2300",
          "what Paddle kept of it is known")

    # A refund of a part comes off the balance when it is approved, a chargeback reversed puts it back
    refund = {"id": "adj_balance", "action": "refund", "status": "pending_approval", "transaction_id": answer["transactionId"], "customer_id": answer["customerId"],
              "reason": "asked", "totals": {"subtotal": "1000", "total": "1200", "currency_code": "USD"}, "created_at": stamp(), "updated_at": stamp()}
    send_event("adjustment.created", refund)
    check(balance()["cents"] == 2500, "a refund that waits takes nothing yet")
    send_event("adjustment.updated", {**refund, "status": "approved", "updated_at": stamp()})
    check(balance()["cents"] == 1500 and balance()["topups"][0]["refundedCents"] == 1000, f"an approved refund comes off, got {balance()}")
    send_event("adjustment.created", {**refund, "id": "adj_balance_back", "action": "chargeback", "status": "approved", "totals": {"subtotal": "1500", "currency_code": "USD"}})
    check(balance()["cents"] == 0, f"a chargeback takes the rest, got {balance()}")
    send_event("adjustment.created", {**refund, "id": "adj_balance_won", "action": "chargeback_reverse", "status": "approved", "totals": {"subtotal": "1500", "currency_code": "USD"}})
    check(balance()["cents"] == 1500, f"and a chargeback won gives it back, got {balance()}")

    # On a plan the balance pays the use above it first, the card only what the balance doesn't cover
    game = json.loads(create_game(buyer, "Balance Game")[2])["game"]["id"]
    sub_customer = billing("/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True})[1]["customerId"]
    paddle["subscriptions"]["sub_balance"] = subscription("sub_balance", sub_customer, "pri_studio_month")
    send_event("subscription.created", paddle["subscriptions"]["sub_balance"])
    check(billing("/limit", {"cents": 2500})[0] == 200 and billing("/game-limit", {"gameId": game, "cents": 2500})[0] == 200, "the plan allows use above it")

    # 160 million runs are 10 dollars above the credit: 15 on the balance pay all of it, the card nothing
    main_sql(f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{game}', date_trunc('month', now() AT TIME ZONE 'UTC')::date, 160000000) "
             f"ON CONFLICT (game_id, month) DO UPDATE SET runs = plugin_usage.runs + EXCLUDED.runs")
    wait_until(lambda: balance()["cents"] == 500, f"a week later the balance paid the 10 dollars, got {balance()}")
    check(not [charge for charge in paddle["charges"] if charge["subscription"] == "sub_balance"], "and nothing went to the card")
    check(billing()[1]["charges"][0]["fromBalance"] and billing()[1]["charges"][0]["cents"] == 1000, f"the panel shows it paid from the balance, got {billing()[1]['charges']}")

    # 40 million more are 8 dollars: 5 from the balance, 3 on the card
    main_sql(f"UPDATE plugin_usage SET runs = runs + 40000000 WHERE game_id = '{game}'")
    wait_until(lambda: [charge for charge in paddle["charges"] if charge["subscription"] == "sub_balance"], "the rest goes to the card")
    price = [charge for charge in paddle["charges"] if charge["subscription"] == "sub_balance"][0]["items"][0]["price"]
    check(balance()["cents"] == 0 and price["unit_price"]["amount"] == "300", f"the balance gave all it had and the card the 3 dollars left, got {balance()['cents']} {price}")
    check(main_sql("SELECT sum(cents) || ' ' || count(*) FILTER (WHERE topup_id IS NULL) FROM balance_entries WHERE kind = 'use' "
                   "AND user_id = (SELECT id FROM users WHERE email = 'balance.buyer@example.com')") == "-1500 0",
          "every cent spent is taken from the top-up it came from, what is left of it after the refund")


def test_solo_balance():
    solo = new_account("balance.solo@example.com")

    def billing(path="", body=None):
        status, _, text = call("POST" if body is not None else "GET", "/api/billing" + path, body, cookie=solo)
        return status, json.loads(text) if text else {}

    def rules():
        return json.loads(main_sql("SELECT spend_rules::text FROM users WHERE email = 'balance.solo@example.com'"))

    game = json.loads(create_game(solo, "Solo Balance")[2])["game"]["id"]

    # Where the balance stops: never under the floors, the regions never under the game
    check(billing("/stops", {"regionsCents": 50, "gameCents": 50})[1].get("error") == "invalid_amount", "the regions keep a dollar at least")
    check(billing("/stops", {"regionsCents": 100, "gameCents": 20})[1].get("error") == "invalid_amount", "the game keeps 50 cents at least")
    check(billing("/stops", {"regionsCents": 100, "gameCents": 200})[1].get("error") == "regions_below_game", "the regions stop before the game")
    check(billing("/stops", {"regionsCents": 300, "gameCents": 100})[1]["balance"]["stopRegionsCents"] == 300, "the stops are saved")

    # Every region needs more balance than where they stop
    check(billing("/extra-regions", {"gameId": game, "on": True})[1].get("error") == "balance_low", "no regions without a balance")
    customer = billing("/topup", {"cents": 1000, "acceptTerms": True})[1]
    send_event("transaction.completed", {"id": customer["transactionId"], "status": "completed", "origin": "web", "customer_id": customer["customerId"],
                                         "details": {"totals": {"subtotal": "1000", "currency_code": "USD"}}})
    check(rules()["account"] == 900 and rules()["hard"] == 1000, f"Solo may spend its balance less the stop of the game, got {rules()}")
    check(billing("/extra-regions", {"gameId": game, "on": True})[0] == 200, "with a balance the game opens rooms everywhere")
    check(rules()["extraRegions"] == [game] and rules()["multiplier"] == 2, f"the servers hear of it with the multiplier, got {rules()}")
    status, _, text = call("GET", f"/api/game/rooms/regions?id={game}", cookie=solo)
    check(json.loads(text)["extraRegions"], f"the regions of the game show it, got {text}")

    # Above the credit of 2 dollars Solo goes on from the balance: 31 million runs are 6 dollars, 4 above
    main_sql(f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{game}', date_trunc('month', now() AT TIME ZONE 'UTC')::date, 31000000) "
             f"ON CONFLICT (game_id, month) DO UPDATE SET runs = plugin_usage.runs + EXCLUDED.runs")
    wait_until(lambda: billing()[1]["balance"]["cents"] == 600, f"the use above the credit is taken from the balance, got {billing()[1]['balance']}")
    check(not billing()[1]["overage"]["reached"] and rules()["account"] == 900, f"and the game goes on, got {billing()[1]['overage']}")

    # Down at the stop of the regions only the free region takes rooms
    main_sql(f"UPDATE plugin_usage SET runs = runs + 15000000 WHERE game_id = '{game}'")
    wait_until(lambda: billing()[1]["balance"]["cents"] == 300, f"3 dollars more are taken, got {billing()[1]['balance']}")
    wait_until(lambda: rules()["extraRegions"] == [], f"at the stop of the regions they open nothing new, got {rules()}")
    check(rules()["multiplier"] == 2, "what still runs there counts at the multiplier")

    # Down at the stop of the game nothing new starts, past the balance what runs stops too
    main_sql(f"UPDATE plugin_usage SET runs = runs + 11000000 WHERE game_id = '{game}'")
    wait_until(lambda: billing()[1]["overage"]["reached"], f"at the stop of the game it takes nothing new, got {billing()[1]['overage']}")
    check(rules()["hard"] > rules()["account"], f"what is left pays for a smooth stop, got {rules()}")

    # What the developer hears of: the balance low, more regions and the game stopped, each once until it clears
    def told():
        return main_sql("SELECT string_agg(event, ',' ORDER BY event) FROM notices_told WHERE user_id = (SELECT id FROM users WHERE email = 'balance.solo@example.com')")

    # The month cost more than $10 with no month before, so it is above the curve of an account that drew none too
    wait_until(lambda: told() == "balance_low,game_stopped,regions_stopped,spend_fast", f"each stop is told, got {told()}")
    check(main_sql("SELECT count(*) FROM mail_outbox WHERE template = 'notice' AND to_address = 'balance.solo@example.com'") == "4", "by mail, as the defaults want")


def test_gifted_balance(admin, path):
    # A plan that was given has no card behind it: what goes above it comes from the balance, like on Solo. And its credit counts until the end of the month it ends in
    cookie = new_account("balance.gifted@example.com")
    owner = main_sql("SELECT id FROM users WHERE email = 'balance.gifted@example.com'")
    game = json.loads(create_game(cookie, "Gifted Balance")[2])["game"]["id"]

    def billing(path="", body=None):
        status, _, text = call("POST" if body is not None else "GET", "/api/billing" + path, body, cookie=cookie)
        return json.loads(text) if text else {}

    def rules():
        return json.loads(main_sql(f"SELECT spend_rules::text FROM users WHERE id = '{owner}'"))

    def used(runs):
        main_sql(f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{game}', date_trunc('month', now() AT TIME ZONE 'UTC')::date, {runs}) "
                 "ON CONFLICT (game_id, month) DO UPDATE SET runs = plugin_usage.runs + EXCLUDED.runs")

    bought = billing("/topup", {"cents": 1000, "acceptTerms": True})
    send_event("transaction.completed", {"id": bought["transactionId"], "status": "completed", "origin": "web", "customer_id": bought["customerId"],
                                         "details": {"totals": {"subtotal": "1000", "currency_code": "USD"}}})
    check(rules()["account"] == 950, f"Solo spends its balance, got {rules()}")
    head = {"X-Ansekai-Admin": path}
    check(call("POST", "/api/admin/users/gift", {"userId": owner, "plan": "studio", "months": 1}, cookie=admin, extra=head)[0] == 200, "a plan for a month")
    check(rules()["credit"] == 2000 and rules()["account"] == 950 and rules()["hard"] == 1000 and rules()["games"][game] == 950 and rules()["extraRegions"] == [], f"the balance goes on above the plan, got {rules()}")

    # 125 million runs above the ones of Studio are 25 dollars, 5 above its credit
    used(135000000)
    wait_until(lambda: billing()["balance"]["cents"] == 500, f"the balance pays them, got {billing()['balance']}")
    check(not billing()["overage"]["reached"] and rules()["account"] == 950, f"and the game goes on, got {billing()['overage']}")

    # The gift ends within the month: what it covered stays covered, and what comes on top is paid like before
    check(call("POST", "/api/admin/users/cancel-plan", {"userId": owner}, cookie=admin, extra=head)[0] == 200, "the gift ends")
    check(rules()["credit"] == 2000 and rules()["runs"] == 10000000 and rules()["account"] == 950, f"its credit and its runs count until the month ends, got {rules()}")
    time.sleep(3)
    check(not billing()["overage"]["reached"] and billing()["balance"]["cents"] == 500, f"nothing stops and nothing is taken twice, got {billing()['overage']} {billing()['balance']}")
    used(5000000)
    wait_until(lambda: billing()["balance"]["cents"] == 400, f"a dollar more is taken, got {billing()['balance']}")


def test_balance_after_subscription(admin, path):
    # A subscription ends within the month: from there on the balance pays, and what the card paid before isn't asked for again
    cookie = new_account("balance.after@example.com")
    owner = main_sql("SELECT id FROM users WHERE email = 'balance.after@example.com'")
    game = json.loads(create_game(cookie, "After Balance")[2])["game"]["id"]

    def billing(path="", body=None):
        status, _, text = call("POST" if body is not None else "GET", "/api/billing" + path, body, cookie=cookie)
        return json.loads(text) if text else {}

    def rules():
        return json.loads(main_sql(f"SELECT spend_rules::text FROM users WHERE id = '{owner}'"))

    def used(runs):
        main_sql(f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{game}', date_trunc('month', now() AT TIME ZONE 'UTC')::date, {runs}) "
                 "ON CONFLICT (game_id, month) DO UPDATE SET runs = plugin_usage.runs + EXCLUDED.runs")

    customer = billing("/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True})["customerId"]
    paddle["subscriptions"]["sub_after"] = subscription("sub_after", customer, "pri_studio_month")
    send_event("subscription.created", paddle["subscriptions"]["sub_after"])
    check(rules()["account"] == 0 and rules()["credit"] == 2000, f"a subscription with a limit of nothing, got {rules()}")
    paddle["subscriptions"]["sub_after"] = {**paddle["subscriptions"]["sub_after"], "status": "canceled", "updated_at": stamp()}
    send_event("subscription.canceled", paddle["subscriptions"]["sub_after"])
    check(main_sql(f"SELECT plan FROM users WHERE id = '{owner}'") == "solo", "it ended")
    bought = billing("/topup", {"cents": 1000, "acceptTerms": True})
    send_event("transaction.completed", {"id": bought["transactionId"], "status": "completed", "origin": "web", "customer_id": bought["customerId"],
                                         "details": {"totals": {"subtotal": "1000", "currency_code": "USD"}}})
    check(rules()["account"] == 950 and rules()["credit"] == 2000 and rules()["multiplier"] == 1, f"the credit of the month stays and the balance is above it, got {rules()}")
    used(125000000)
    wait_until(lambda: billing()["balance"]["cents"] == 700, f"3 dollars above the credit come from the balance, got {billing()['balance']}")

    # A gift on top of that changes nothing about who pays
    check(call("POST", "/api/admin/users/gift", {"userId": owner, "plan": "studio", "months": 1}, cookie=admin, extra={"X-Ansekai-Admin": path})[0] == 200, "a gift")
    check(rules()["account"] == 950 and rules()["hard"] == 1000 and not billing()["overage"]["reached"] and billing()["overage"]["byBalance"], f"the game goes on, got {rules()} {billing()['overage']}")
    used(5000000)
    wait_until(lambda: billing()["balance"]["cents"] == 600, f"and the balance pays, got {billing()['balance']}")


def test_revenue(admin, path):
    head = {"X-Ansekai-Admin": path}

    check(call("GET", "/api/admin/revenue", cookie=admin)[0] == 404, "the revenue is on the admin side only")
    status, _, text = call("GET", "/api/admin/revenue", cookie=admin, extra=head)
    body = json.loads(text)
    check(status == 200 and body["environment"] == "sandbox" and body["since"], f"the revenue answers, got {status} {text}")

    # The tests before paid a 10 dollar charge of use with 4 given back, and top-ups of 25 and 10 dollars with 10 given back
    overage = body["total"]["overage"][0]
    check(overage["grossCents"] == 1000 and overage["refundedCents"] == 400, f"the use above plans, got {overage}")
    added = body["total"]["balance"][0]
    check(added["grossCents"] == 3500 and added["feeCents"] == 200 and added["earningsCents"] == 2300 and added["refundedCents"] == 1000, f"the top-ups with what Paddle kept, got {added}")
    check(body["month"]["balance"][0]["grossCents"] == 3500, "all of them this month")

    held = body["balance"]
    check(held["addedCents"] == 3500 and held["refundedCents"] == 1000 and held["heldCents"] == held["addedCents"] - held["refundedCents"] - held["spentCents"] and held["accounts"] == 2,
          f"the balance: added, spent, given back and what is held, got {held}")


def test_payment_attacks(admin, path):
    attacker = new_account("pay.attacker@example.com")
    victim = new_account("pay.victim@example.com")
    victim_game = json.loads(create_game(victim, "Victim Game")[2])["game"]["id"]

    def billing(cookie, route="", body=None, extra=None, content_type="application/json"):
        status, _, text = call("POST" if body is not None else "GET", "/api/billing" + route, body, cookie=cookie, extra=extra, content_type=content_type)
        return status, json.loads(text) if text.startswith("{") else {}

    def balance(cookie):
        return billing(cookie)[1]["balance"]["cents"]

    # Nothing of payments answers without an account
    for route, body in (("", None), ("/spend", None), ("/topup", {"cents": 1000, "acceptTerms": True}), ("/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True}),
                        ("/cancel", {}), ("/portal", {}), ("/extra-regions", {"gameId": victim_game, "on": True}), ("/stops", {"regionsCents": 200, "gameCents": 50}),
                        ("/limit", {"cents": 100}), ("/game-limit", {"gameId": victim_game, "cents": 100})):
        check(billing(None, route, body)[0] == 401, f"{route or '/'} wants an account")

    # A page of another site can't spend with the cookie of the developer, nor a form post
    check(billing(attacker, "/topup", {"cents": 1000, "acceptTerms": True}, extra={"Origin": "https://evil.example"})[0] == 403, "a foreign origin is refused")
    check(billing(attacker, "/topup", {"cents": 1000, "acceptTerms": True}, content_type="text/plain")[0] == 400, "a body that isn't JSON is refused")

    # Amounts that aren't whole cents in the range
    for cents in (2500.5, "2500", True, -1000, 0, 2**63 - 1, None, [2500], {"cents": 2500}):
        status, answer = billing(attacker, "/topup", {"cents": cents, "acceptTerms": True})
        check(status == 400 and answer.get("error") == "invalid_amount", f"a top-up of {cents!r} is refused, got {status} {answer}")

    for regions, game in ((200.5, 50), ("200", 50), (200, -50), (2**62, 50), (None, 50)):
        check(billing(attacker, "/stops", {"regionsCents": regions, "gameCents": game})[0] == 400, f"stops of {regions!r}/{game!r} are refused")

    # The game of another account is not the attacker's to change
    check(billing(attacker, "/extra-regions", {"gameId": victim_game, "on": False})[0] == 404, "regions of another game")
    check(billing(attacker, "/game-limit", {"gameId": victim_game, "cents": 0})[0] == 404, "the limit of another game")
    check(billing(attacker, "/extra-regions", {"gameId": victim_game.upper(), "on": False})[0] == 404, "nor written another way")

    # The admin side only for the admin, the path alone isn't enough
    for method, route, body in (("GET", "/api/admin/revenue", None), ("GET", "/api/admin/payments", None), ("POST", "/api/admin/payments", {"enabled": False})):
        check(call(method, route, body, cookie=attacker, extra={"X-Ansekai-Admin": path})[0] == 404, f"{method} {route} refuses a developer")

    # A transaction of the victim only goes on the balance by a webhook Paddle signed, never by one the attacker made
    made = billing(victim, "/topup", {"cents": 5000, "acceptTerms": True})[1]
    paid = {"id": made["transactionId"], "status": "completed", "origin": "web", "customer_id": made["customerId"],
            "details": {"totals": {"subtotal": "5000", "discount": "0", "tax": "0", "total": "5000", "currency_code": "USD"}}}
    check(send_event("transaction.completed", paid, secret="guessed") == 401, "a webhook with another secret is refused")
    check(send_event("transaction.completed", paid, when=time.time() - 3600) == 401, "an old signature is refused")
    status, _, _ = call("POST", "/api/billing/paddle", {"event_id": "evt_forged", "event_type": "transaction.completed", "occurred_at": stamp(), "data": paid})
    check(status == 401 and balance(victim) == 0, "an unsigned one too, and nothing was added")

    # Paid for less than asked, a discount in the checkout: only what was paid goes on the balance
    discounted = billing(attacker, "/topup", {"cents": 5000, "acceptTerms": True})[1]
    send_event("transaction.completed", {"id": discounted["transactionId"], "status": "completed", "origin": "web", "customer_id": discounted["customerId"],
                                         "details": {"totals": {"subtotal": "5000", "discount": "4000", "tax": "0", "total": "1000", "currency_code": "USD"}}})
    check(balance(attacker) == 1000, f"a discount of 40 dollars puts 10 on the balance, got {balance(attacker)}")

    # Settings of notices that aren't whole cents are refused, not a failure of the server
    for low in (5.5, 1e30, -1):
        status, _, _ = call("POST", "/api/account/notifications", {"notifications": {"balance_low": {"cents": low}}}, cookie=attacker)
        check(status == 400, f"a balance notice at {low!r} is refused, got {status}")

    # A chargeback after the balance was spent leaves it under zero: nothing more is allowed until a top-up fills it
    solo = new_account("pay.chargeback@example.com")
    game = json.loads(create_game(solo, "Chargeback Game")[2])["game"]["id"]
    bought = billing(solo, "/topup", {"cents": 1000, "acceptTerms": True})[1]
    send_event("transaction.completed", {"id": bought["transactionId"], "status": "completed", "origin": "web", "customer_id": bought["customerId"],
                                         "details": {"totals": {"subtotal": "1000", "currency_code": "USD"}}})
    main_sql(f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{game}', date_trunc('month', now() AT TIME ZONE 'UTC')::date, 31000000) "
             f"ON CONFLICT (game_id, month) DO UPDATE SET runs = plugin_usage.runs + EXCLUDED.runs")
    wait_until(lambda: balance(solo) == 600, f"4 dollars are spent, got {balance(solo)}")
    send_event("adjustment.created", {"id": "adj_attack_cb", "action": "chargeback", "status": "approved", "transaction_id": bought["transactionId"], "customer_id": bought["customerId"],
                                      "reason": "fraud", "totals": {"subtotal": "1000", "currency_code": "USD"}, "created_at": stamp(), "updated_at": stamp()})
    check(balance(solo) == -400, f"the chargeback leaves 4 dollars owed, got {balance(solo)}")
    rules = json.loads(main_sql("SELECT spend_rules::text FROM users WHERE email = 'pay.chargeback@example.com'"))
    check(rules["hard"] == rules["account"] and billing(solo, "/extra-regions", {"gameId": game, "on": True})[1].get("error") == "balance_low",
          f"nothing above the credit and no regions, got {rules}")

    # Many top-ups in a row are many transactions in Paddle: an account can't flood it
    statuses = [billing(attacker, "/topup", {"cents": 500, "acceptTerms": True})[0] for _ in range(30)]
    check(429 in statuses, f"30 top-ups in a row are held back, got {statuses}")


def test_billing_fixes():
    def billing(cookie, path="", body=None):
        status, _, text = call("POST" if body is not None else "GET", "/api/billing" + path, body, cookie=cookie)
        return status, json.loads(text) if text else {}

    def subscribe(cookie, sub_id, plan="studio", status="active", price=None):
        customer = billing(cookie, "/checkout", {"plan": plan, "interval": "month", "acceptTerms": True})[1]["customerId"]
        paddle["subscriptions"][sub_id] = subscription(sub_id, customer, price or f"pri_{plan}_month", status=status)
        check(send_event("subscription.created", paddle["subscriptions"][sub_id]) == 200, f"{sub_id} is placed")
        return customer

    def runs(game, count, months_back=0):
        main_sql(f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{game}', (date_trunc('month', now() AT TIME ZONE 'UTC') - interval '{months_back} month')::date, {count}) "
                 f"ON CONFLICT (game_id, month) DO UPDATE SET runs = plugin_usage.runs + EXCLUDED.runs")

    def charges(user_id):
        return main_sql(f"SELECT count(*) FROM overage_charges WHERE user_id = '{user_id}' AND transaction_id NOT LIKE 'balance:%'")

    def me(cookie):
        return json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]["id"]

    # A trial is for the first subscription: the next checkout takes the price without it, and one opened by hand with the trial is activated at once
    trier = new_account("billing.trier@example.com")
    status, first = billing(trier, "/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True})
    check(status == 200 and first["priceId"] == "pri_studio_month" and first["trial"] is True, f"a first checkout has the trial, got {first}")
    subscribe(trier, "sub_trial_one", status="trialing")
    check(("activate", "sub_trial_one") not in paddle["calls"], "a first trial runs")
    send_event("subscription.canceled", dict(paddle["subscriptions"]["sub_trial_one"], status="canceled", current_billing_period=None, updated_at=stamp()))
    status, again = billing(trier, "/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True})
    check(status == 200 and again["priceId"] == "pri_studio_month_again" and again["trial"] is False, f"a second checkout takes the price without the trial, got {again}")
    check(billing(trier)[1]["offers"]["studio"]["month"]["trial"] is None, "and the panel shows no trial to it")
    subscribe(trier, "sub_trial_two", status="trialing")
    wait_until(lambda: ("activate", "sub_trial_two") in paddle["calls"], "a second trial opened with the price that has one is ended at once")
    wait_until(lambda: main_sql("SELECT status FROM billing_subscriptions WHERE id = 'sub_trial_two'") == "active", "and the subscription is active")

    # Two cancels at the same moment charge the use above the plan once
    racer = new_account("billing.racer@example.com")
    race_game = json.loads(create_game(racer, "Race Game")[2])["game"]["id"]
    subscribe(racer, "sub_race")
    racer_id = me(racer)
    main_sql(f"UPDATE overage_weeks SET next_at = now() + interval '1 hour' WHERE user_id = '{racer_id}'")
    main_sql(f"INSERT INTO overage_weeks (user_id, next_at) VALUES ('{racer_id}', now() + interval '1 hour') ON CONFLICT (user_id) DO UPDATE SET next_at = EXCLUDED.next_at")
    check(billing(racer, "/limit", {"cents": 100000})[0] == 200 and billing(racer, "/game-limit", {"gameId": race_game, "cents": 100000})[0] == 200, "the racer allows use above its plan")
    runs(race_game, 160000000)
    answers = []
    racers = [threading.Thread(target=lambda: answers.append(billing(racer, "/cancel", {})[0])) for _ in range(4)]

    for thread in racers:
        thread.start()

    for thread in racers:
        thread.join()

    check(charges(racer_id) == "1" and sum(1 for call_ in paddle["calls"] if call_ == ("charge", "sub_race")) == 1, f"one charge for four cancels, got {charges(racer_id)} and {answers}")

    # A month is charged against the plan it had: Live last month, Studio now, the use of last month fit in the credit of Live
    mover = new_account("billing.mover@example.com")
    move_game = json.loads(create_game(mover, "Move Game")[2])["game"]["id"]
    subscribe(mover, "sub_mover")
    mover_id = me(mover)
    check(billing(mover, "/limit", {"cents": 100000})[0] == 200 and billing(mover, "/game-limit", {"gameId": move_game, "cents": 100000})[0] == 200, "the mover allows use above its plan")
    main_sql(f"INSERT INTO plan_history (user_id, plan, since) VALUES ('{mover_id}', 'live', date_trunc('month', now() AT TIME ZONE 'UTC') - interval '20 days')")
    # 200 million runs: 38 dollars on Studio, 18 above its credit; 20 dollars on Live, inside its credit of 75
    runs(move_game, 200000000, months_back=1)
    time.sleep(9)
    check(charges(mover_id) == "0", f"last month fit in the plan it had then, got {charges(mover_id)} charges")
    check(main_sql(f"SELECT plan FROM plan_history WHERE user_id = '{mover_id}' ORDER BY since DESC LIMIT 1") == "studio", "the database keeps every plan an account takes")

    # A charge whose answer got lost isn't sent again: the transactions of Paddle show it happened
    lost = new_account("billing.lostcharge@example.com")
    lost_game = json.loads(create_game(lost, "Lost Game")[2])["game"]["id"]
    subscribe(lost, "sub_lostcharge")
    lost_id = me(lost)
    check(billing(lost, "/limit", {"cents": 100000})[0] == 200 and billing(lost, "/game-limit", {"gameId": lost_game, "cents": 100000})[0] == 200, "the account allows use above its plan")
    paddle["charge_answer"] = "lost"
    runs(lost_game, 160000000)

    try:
        wait_until(lambda: main_sql(f"SELECT status FROM overage_charges WHERE user_id = '{lost_id}'") == "unsure", "a charge without an answer is unsure")
        time.sleep(5)
        check(sum(1 for call_ in paddle["calls"] if call_ == ("charge", "sub_lostcharge")) == 1, "and it isn't sent again blindly")
        main_sql(f"UPDATE overage_charges SET updated_at = now() - interval '11 minutes' WHERE user_id = '{lost_id}'")
        wait_until(lambda: main_sql(f"SELECT status FROM overage_charges WHERE user_id = '{lost_id}'") == "charged", "Paddle shows the charge, it is charged")
        check(main_sql(f"SELECT transaction_id FROM overage_charges WHERE user_id = '{lost_id}'").startswith("txn_")
              and sum(1 for call_ in paddle["calls"] if call_ == ("charge", "sub_lostcharge")) == 1, "with its transaction, and Paddle charged once")

        # One that Paddle broke on before it charged goes again
        paddle["charge_answer"] = "broken"
        runs(lost_game, 100000000)
        wait_until(lambda: main_sql(f"SELECT count(*) FROM overage_charges WHERE user_id = '{lost_id}' AND status = 'unsure'") == "1", "the next charge gets no answer")
        paddle["charge_answer"] = "ok"
        main_sql(f"UPDATE overage_charges SET updated_at = now() - interval '11 minutes' WHERE user_id = '{lost_id}' AND status = 'unsure'")
        wait_until(lambda: main_sql(f"SELECT count(*) FROM overage_charges WHERE user_id = '{lost_id}' AND status = 'charged'") == "2", "Paddle has no transaction of it, it goes again")
        check(len([item for item in paddle["charged"] if item["subscription_id"] == "sub_lostcharge"]) == 2, "and each charge happened once")
    finally:
        paddle["charge_answer"] = "ok"

    # A second trial whose payment the card refuses gives no plan, it ends at once
    paddle["refusing"].add("sub_trial_three")
    send_event("subscription.canceled", dict(paddle["subscriptions"]["sub_trial_two"], status="canceled", current_billing_period=None, updated_at=stamp()))
    subscribe(trier, "sub_trial_three", status="trialing")
    wait_until(lambda: main_sql("SELECT status FROM billing_subscriptions WHERE id = 'sub_trial_three'") == "canceled", "a second trial nobody pays for ends")
    check(plan_of(trier) == "solo", "and leaves no plan behind")


def test_overage_escapes():
    """Ways around paying for use above the plan: a limit taken down before the charge, a card that refuses, a checkout made up by hand, games that are gone."""
    def billing(cookie, path="", body=None):
        status, _, text = call("POST" if body is not None else "GET", "/api/billing" + path, body, cookie=cookie)
        return status, json.loads(text) if text else {}

    def subscribe(cookie, sub_id, plan="studio"):
        customer = billing(cookie, "/checkout", {"plan": plan, "interval": "month", "acceptTerms": True})[1]["customerId"]
        paddle["subscriptions"][sub_id] = subscription(sub_id, customer, f"pri_{plan}_month")
        check(send_event("subscription.created", paddle["subscriptions"][sub_id]) == 200 and plan_of(cookie) == plan, f"{sub_id} is placed")
        return customer

    def me(cookie):
        return json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]["id"]

    def runs(game, count):
        main_sql(f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{game}', date_trunc('month', now() AT TIME ZONE 'UTC')::date, {count}) "
                 f"ON CONFLICT (game_id, month) DO UPDATE SET runs = plugin_usage.runs + EXCLUDED.runs")

    def rules(user):
        return json.loads(main_sql(f"SELECT spend_rules FROM users WHERE id = '{user}'"))

    def wait_a_week(user):
        main_sql(f"INSERT INTO overage_weeks (user_id, next_at) VALUES ('{user}', now() + interval '1 hour') ON CONFLICT (user_id) DO UPDATE SET next_at = EXCLUDED.next_at")

    # The limit goes to nothing a moment before the weekly charge: what was used under it is charged anyway, and no more than that
    dodger = new_account("escape.dodger@example.com")
    game = json.loads(create_game(dodger, "Dodge Game")[2])["game"]["id"]
    customer = subscribe(dodger, "sub_dodger")
    dodger_id = me(dodger)
    wait_a_week(dodger_id)
    check(billing(dodger, "/limit", {"cents": 100000})[0] == 200 and billing(dodger, "/game-limit", {"gameId": game, "cents": 100000})[0] == 200, "use above the plan is allowed")
    runs(game, 160000000)  # 30 dollars of runs above the ten million of the plan, its credit is 20
    owed = billing(dodger)[1]["overage"]["overage"]
    check(owed > 500, f"it used something above its plan, got {owed}")
    check(billing(dodger, "/game-limit", {"gameId": game, "cents": 0})[0] == 200 and billing(dodger, "/limit", {"cents": 0})[0] == 200, "then the limits go to nothing")
    runs(game, 100000000)
    main_sql(f"UPDATE overage_weeks SET next_at = now() WHERE user_id = '{dodger_id}'")
    wait_until(lambda: main_sql(f"SELECT status FROM overage_charges WHERE user_id = '{dodger_id}'") == "charged", "the week is charged")
    charged = int(main_sql(f"SELECT cents FROM overage_charges WHERE user_id = '{dodger_id}'"))
    check(charged == owed, f"what was used under the limit is charged and nothing after it, got {charged} of {owed}")

    # A card that refuses twice: the use above the plan stops until the charge is paid
    wait_a_week(dodger_id)
    check(billing(dodger, "/limit", {"cents": 100000})[0] == 200 and rules(dodger_id)["account"] == 100000, "the limit is up again")
    paddle["charge_answer"] = "refused"

    try:
        main_sql(f"UPDATE overage_weeks SET next_at = now() WHERE user_id = '{dodger_id}'")
        wait_until(lambda: main_sql(f"SELECT attempts FROM overage_charges WHERE user_id = '{dodger_id}' AND status = 'failed'") == "1", "the card refuses the charge")
        check(rules(dodger_id)["account"] == 100000, "one refusal stops nothing")
        main_sql(f"UPDATE overage_charges SET updated_at = now() - interval '2 hours' WHERE user_id = '{dodger_id}' AND status = 'failed'")
        wait_until(lambda: main_sql(f"SELECT attempts FROM overage_charges WHERE user_id = '{dodger_id}' AND status = 'failed'") == "2", "and again")
        wait_until(lambda: rules(dodger_id)["account"] == 0, "then nothing above the plan is left")
        overage = billing(dodger)[1]["overage"]
        check(overage["unpaid"] > 0 and overage["limit"] == 100000, f"the panel says what is open, got {overage}")
        check(billing(dodger, "/retry", {})[1]["overage"]["unpaid"] > 0, "a try with the same card changes nothing")
    finally:
        paddle["charge_answer"] = "ok"

    status, body = billing(dodger, "/retry", {})
    check(status == 200 and body["overage"]["unpaid"] == 0 and rules(dodger_id)["account"] == 100000, f"with a good card it goes on, got {status} {body}")

    # One that found no subscription counts like two refusals once there is one again: a card that refuses it opens nothing, and neither does a Paddle
    # that says nothing
    bounced = new_account("escape.bounced@example.com")
    bounced_customer = subscribe(bounced, "sub_bounced")
    bounced_id = me(bounced)
    wait_a_week(bounced_id)
    main_sql(f"INSERT INTO overage_charges (user_id, environment, months, cents, reason, status) VALUES ('{bounced_id}', 'sandbox', '{{\"2026-12\": 900}}', 900, 'week', 'uncollectible')")
    check(billing(bounced, "/limit", {"cents": 100000})[0] == 200 and rules(bounced_id)["account"] == 0, "an account that owes gets nothing above its plan")
    paddle["charge_answer"] = "refused"

    try:
        overage = billing(bounced, "/retry", {})[1]["overage"]
        check(overage["unpaid"] > 0 and not overage["asking"] and rules(bounced_id)["account"] == 0, f"a refusal is no payment, got {overage}")
        paddle["charge_answer"] = "broken"
        overage = billing(bounced, "/retry", {})[1]["overage"]
        check(overage["unpaid"] > 0 and overage["asking"] and rules(bounced_id)["account"] == 0, f"nor is silence, got {overage}")
    finally:
        paddle["charge_answer"] = "ok"

    main_sql(f"UPDATE overage_charges SET updated_at = now() - interval '11 minutes' WHERE user_id = '{bounced_id}' AND status = 'unsure'")
    wait_until(lambda: rules(bounced_id)["account"] == 100000, "Paddle is asked, the charge goes again and with it the use above the plan")

    # A payment taken back through the bank stops the use above the plan at once, no card pays that one, and the bank gives it back
    main_sql(f"UPDATE overage_charges SET transaction_id = 'txn_escape_bank' WHERE user_id = '{bounced_id}'")
    bank = {"id": "adj_escape_taken", "action": "chargeback", "status": "approved", "transaction_id": "txn_escape_bank", "customer_id": bounced_customer, "created_at": stamp(),
            "totals": {"subtotal": "900", "currency_code": "USD"}}
    check(send_event("adjustment.created", bank) == 200 and rules(bounced_id)["account"] == 0, "the bank took a payment back")
    overage = billing(bounced, "/retry", {})[1]["overage"]
    check(overage["unpaid"] == overage["takenBack"] == 900, f"a card can't pay it, got {overage}")
    check(send_event("adjustment.created", {**bank, "id": "adj_escape_given", "action": "chargeback_reverse"}) == 200 and rules(bounced_id)["account"] == 100000, "and gave it back")

    # The last day of a subscription: it is charged once more and nothing above the plan comes after that
    main_sql(f"UPDATE billing_subscriptions SET cancel_at = now() + interval '20 hours' WHERE id = 'sub_dodger'")
    wait_until(lambda: rules(dodger_id)["account"] == 0, "the last day has no use above the plan")

    # A checkout made up in the browser: the customer of someone else, or nobody's, gives no plan to anyone
    victim = new_account("escape.victim@example.com")
    victim_customer = billing(victim, "/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True})[1]["customerId"]
    thief = new_account("escape.thief@example.com")

    for name, by, custom in (("sub_made_up", victim_customer, {"user_id": me(thief)}), ("sub_nobody", "ctm_nobody", {"user_id": me(thief)}),
                             ("sub_other_proof", victim_customer, carried(customer))):
        paddle["subscriptions"][name] = dict(subscription(name, by, "pri_studio_month"), custom_data=custom)
        check(send_event("subscription.created", paddle["subscriptions"][name]) == 200, "the event is taken")
        check(main_sql(f"SELECT count(*) FROM billing_subscriptions WHERE id = '{name}'") == "0" and plan_of(thief) == "solo" and plan_of(victim) == "solo", f"{name} belongs to nobody")

    check(billing(victim, "/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True})[0] == 200, "and the victim can still buy")

    # An account has so many calls to Paddle in an hour
    statuses = [billing(victim, "/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True})[0] for _ in range(25)]
    check(statuses.count(429) >= 5, f"checkouts have a limit, got {statuses}")


def test_payment_orders(admin, path):
    """Events and clicks in any order: a refund before its payment, a gift and an end at once, two checkouts open at the same time."""
    head = {"X-Ansekai-Admin": path}

    def billing(cookie, route="", body=None):
        status, _, text = call("POST" if body is not None else "GET", "/api/billing" + route, body, cookie=cookie)
        return status, json.loads(text) if text else {}

    def me(cookie):
        return json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]["id"]

    # The refund of a top-up comes before the payment it is of
    early = new_account("orders.early@example.com")
    bought = billing(early, "/topup", {"cents": 2000, "acceptTerms": True})[1]
    send_event("adjustment.created", {"id": "adj_orders_early", "action": "refund", "status": "approved", "transaction_id": bought["transactionId"], "customer_id": bought["customerId"],
                                      "totals": {"subtotal": "1500", "currency_code": "USD"}, "created_at": stamp(), "updated_at": stamp()})
    send_event("transaction.completed", {"id": bought["transactionId"], "status": "completed", "origin": "web", "customer_id": bought["customerId"],
                                         "details": {"totals": {"subtotal": "2000", "currency_code": "USD"}}})
    check(billing(early)[1]["balance"]["cents"] == 500, f"what was given back isn't on the balance, got {billing(early)[1]['balance']}")

    # A subscription ends while the admin gives a plan: whichever is first, the gift counts in the end
    both = new_account("orders.both@example.com")
    user = me(both)
    customer = billing(both, "/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True})[1]["customerId"]
    lost = 0

    for number in range(12):
        name = f"sub_orders_{number}"
        paddle["subscriptions"][name] = subscription(name, customer, "pri_studio_month")
        send_event("subscription.created", paddle["subscriptions"][name])
        ended = dict(paddle["subscriptions"][name], status="canceled", current_billing_period=None, updated_at=stamp())
        paddle["subscriptions"][name] = ended
        answers = []
        ways = [threading.Thread(target=lambda: answers.append(send_event("subscription.canceled", ended))),
                threading.Thread(target=lambda: answers.append(call("POST", "/api/admin/users/gift", {"userId": user, "plan": "live", "months": 1}, cookie=admin, extra=head)[0]))]

        for way in ways:
            way.start()

        for way in ways:
            way.join()

        check(answers == [200, 200], f"both are taken, got {answers}")
        lost += plan_of(both) != "live"
        main_sql(f"DELETE FROM plan_gifts WHERE user_id = '{user}'")
        main_sql(f"UPDATE users SET plan = 'solo' WHERE id = '{user}'")

    check(lost == 0, f"the gift is lost {lost} times of 12")

    # A payment and what came back of it at the same moment: neither misses the other, for a top-up and for a charge on the card
    pairs = [new_account(f"orders.pair{index}@example.com") for index in range(4)]
    card = new_account("orders.card@example.com")
    card_id = me(card)
    card_customer = billing(card, "/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True})[1]["customerId"]
    paddle["subscriptions"]["sub_orders_card"] = subscription("sub_orders_card", card_customer, "pri_studio_month")
    send_event("subscription.created", paddle["subscriptions"]["sub_orders_card"])

    def together(payment, back):
        start = threading.Barrier(2)

        def send(kind, data):
            start.wait()
            check(send_event(kind, data) == 200, f"{kind} is taken")

        ways = [threading.Thread(target=send, args=("transaction.completed", payment)), threading.Thread(target=send, args=("adjustment.created", back))]

        for way in ways:
            way.start()

        for way in ways:
            way.join()

    def refund(transaction, customer_id, cents):
        return {"id": f"adj_{transaction}", "action": "refund", "status": "approved", "transaction_id": transaction, "customer_id": customer_id,
                "totals": {"subtotal": str(cents), "currency_code": "USD"}, "created_at": stamp(), "updated_at": stamp()}

    lost = 0

    for number in range(16):
        cookie = pairs[number % 4]
        bought = billing(cookie, "/topup", {"cents": 2000, "acceptTerms": True})[1]
        together({"id": bought["transactionId"], "status": "completed", "origin": "web", "customer_id": bought["customerId"],
                  "details": {"totals": {"subtotal": "2000", "currency_code": "USD"}}}, refund(bought["transactionId"], bought["customerId"], 2000))
        lost += main_sql(f"SELECT refunded_cents FROM balance_topups WHERE transaction_id = '{bought['transactionId']}'") != "2000"
        transaction = f"txn_orders_card_{number}"
        main_sql(f"INSERT INTO overage_charges (user_id, environment, months, cents, reason, status, subscription_id) "
                 f"VALUES ('{card_id}', 'sandbox', '{{\"2026-01\": {500 + number}}}', {500 + number}, 'week', 'charged', 'sub_orders_card')")
        together({"id": transaction, "status": "completed", "origin": "subscription_charge", "subscription_id": "sub_orders_card", "customer_id": card_customer,
                  "details": {"totals": {"subtotal": str(500 + number), "currency_code": "USD"}}}, refund(transaction, card_customer, 500 + number))
        lost += main_sql(f"SELECT refunded_cents FROM overage_charges WHERE transaction_id = '{transaction}'") != str(500 + number)

    check(lost == 0, f"{lost} of 32 refunds are lost")

    # Two checkouts open at once make two subscriptions: the panel shows both, a cancel ends both and taking it back keeps the one that was shown
    twice = new_account("orders.twice@example.com")
    customer = billing(twice, "/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True})[1]["customerId"]

    for name, plan in (("sub_twice_one", "studio"), ("sub_twice_two", "live")):
        paddle["subscriptions"][name] = subscription(name, customer, f"pri_{plan}_month")
        send_event("subscription.created", paddle["subscriptions"][name])

    state = billing(twice)[1]
    shown = state["subscription"]["id"]
    check(shown == "sub_twice_two" and [other["id"] for other in state["otherSubscriptions"]] == ["sub_twice_one"], f"the panel shows the better one and the other, got {state}")
    paddle["calls"].clear()
    status, answer = billing(twice, "/cancel", {})
    check(status == 200 and {("cancel", "sub_twice_one"), ("cancel", "sub_twice_two")} <= set(paddle["calls"]) and answer["subscription"]["cancelAt"] and answer["subscription"]["id"] == shown,
          f"a cancel ends both, got {status} {answer} {paddle['calls']}")
    kept = lambda: [name for name in ("sub_twice_one", "sub_twice_two") if not paddle["subscriptions"][name]["scheduled_change"]]
    status, answer = billing(twice, "/resume", {})
    check(status == 200 and kept() == [shown] and answer["subscription"]["id"] == shown and not answer["subscription"]["cancelAt"], f"the one that was shown goes on, got {status} {answer} {kept()}")

    # The panel names the one it shows, another tab may show another one
    billing(twice, "/cancel", {})
    check(billing(twice, "/resume", {"subscriptionId": "sub_of_nobody"})[0] == 409, "one the account doesn't have")
    status, answer = billing(twice, "/resume", {"subscriptionId": "sub_twice_one"})
    check(status == 200 and kept() == ["sub_twice_one"], f"the named one goes on, got {status} {kept()}")

    # The first subscription keeps its trial whatever comes next to it, and one that was canceled ends without a payment
    trier = new_account("orders.trier@example.com")
    customer = billing(trier, "/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True})[1]["customerId"]

    def place(name, price, status):
        paddle["subscriptions"][name] = subscription(name, customer, price, status=status)
        send_event("subscription.created", paddle["subscriptions"][name])

    activated = lambda name: ("activate", name) in paddle["calls"]
    place("sub_trier_first", "pri_studio_month", "trialing")
    place("sub_trier_second", "pri_live_month", "active")
    check(billing(trier, "/cancel", {})[0] == 200, "both are canceled")
    time.sleep(8)
    check(not activated("sub_trier_first") and paddle["subscriptions"]["sub_trier_first"]["status"] == "trialing", "a canceled trial is never charged")
    place("sub_trier_third", "pri_studio_month", "trialing")
    wait_until(lambda: activated("sub_trier_third"), "a later trial is a payment at once")
    check(not activated("sub_trier_first"), "the first one keeps its trial")


def test_payments_switched(admin, path):
    """Payments off, on, off and on again: only what is used while they are on is ever paid for."""
    head = {"X-Ansekai-Admin": path}

    def billing(cookie, route="", body=None):
        status, _, text = call("POST" if body is not None else "GET", "/api/billing" + route, body, cookie=cookie)
        return status, json.loads(text) if text else {}

    def payments(body):
        status, _, text = call("POST", "/api/admin/payments", body, cookie=admin, extra=head)
        check(status == 200, f"the admin switches payments to {body}, got {status} {text}")

    def settled():
        wait_until(lambda: main_sql("SELECT started_at IS NOT NULL FROM billing_spans WHERE ended_at IS NULL") == "t", "use is counted")
        # Written for one account after the other by the first round after the switch, until then an account has none
        wait_until(lambda: all(json.loads(main_sql(f"SELECT spend_rules FROM users WHERE id = '{user}'")).get("enforced") for user in (solo_id, payer_id)), "and the limits hold")

    def me(cookie):
        return json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]["id"]

    def runs(game, millions, months_back=0):
        main_sql(f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{game}', (date_trunc('month', now() AT TIME ZONE 'UTC') - interval '{months_back} month')::date, {millions}000000) "
                 f"ON CONFLICT (game_id, month) DO UPDATE SET runs = plugin_usage.runs + EXCLUDED.runs")

    def top_up(cookie, cents):
        bought = billing(cookie, "/topup", {"cents": cents, "acceptTerms": True})[1]
        send_event("transaction.completed", {"id": bought["transactionId"], "status": "completed", "origin": "web", "customer_id": bought["customerId"],
                                             "details": {"totals": {"subtotal": str(cents), "currency_code": "USD"}}})

    def subscribe(cookie, name, plan="studio"):
        customer = billing(cookie, "/checkout", {"plan": plan, "interval": "month", "acceptTerms": True})[1]["customerId"]
        paddle["subscriptions"][name] = subscription(name, customer, f"pri_{plan}_month")
        check(send_event("subscription.created", paddle["subscriptions"][name]) == 200, f"{name} is placed")

    def charged(user):
        return int(main_sql(f"SELECT COALESCE(sum(cents), 0) FROM overage_charges WHERE user_id = '{user}'"))

    if not main_sql("SELECT email FROM users WHERE is_admin"):
        main_sql("UPDATE users SET email = 'switch.admin@example.com' WHERE is_admin")

    solo = new_account("switch.solo@example.com")
    solo_id = me(solo)
    solo_game = json.loads(create_game(solo, "Switch Solo")[2])["game"]["id"]
    # Seven dollars from the first day to the last: on the first of a month any use is above the curve of an account that drew none
    check(call("POST", "/api/account/notifications", {"notifications": {"spend_fast": {"email": True, "telegram": False, "curve": [700] * 5}}}, cookie=solo)[0] == 200, "a curve of its own")
    payer = new_account("switch.payer@example.com")
    payer_id = me(payer)
    payer_game = json.loads(create_game(payer, "Switch Payer")[2])["game"]["id"]
    subscribe(payer, "sub_switch_payer")
    main_sql(f"INSERT INTO overage_weeks (user_id, next_at) VALUES ('{payer_id}', now() + interval '1 hour') ON CONFLICT (user_id) DO UPDATE SET next_at = EXCLUDED.next_at")
    check(billing(payer, "/limit", {"cents": 100000})[0] == 200 and billing(payer, "/game-limit", {"gameId": payer_game, "cents": 100000})[0] == 200, "use above the plan is allowed")

    # Studio has ten million runs and 20 dollars: 160 million are 30 dollars, ten above, and those are owed
    runs(payer_game, 160)
    check(billing(payer)[1]["overage"]["overage"] == 1000, f"ten dollars above the plan, got {billing(payer)[1]['overage']}")

    wait_until(lambda: main_sql(f"SELECT counted -> 'sandbox' ->> 'runs' FROM overage_use WHERE user_id = '{payer_id}'") == "160000000.0", "it is measured")

    # Payments are off and everybody goes on, this month and with what the last one still has
    payments({"enabled": False})
    status, _, text = call("POST", "/api/admin/jams/gift", {"id": solo_id, "audience": "all", "cents": 500}, cookie=admin, extra=head)
    check((status, json.loads(text)) == (409, {"error": "payments_off"}), f"without them the people of a game jam get no balance, got {status} {text}")
    runs(payer_game, 300)
    runs(solo_game, 400)
    runs(solo_game, 500, months_back=1)
    check(main_sql("SELECT count(*) FROM users WHERE spend_rules @> '{\"enforced\": true}'") == "0", "nothing is held back")
    payments({"enabled": True})
    settled()
    overage = billing(solo)[1]["overage"]
    check(overage["used"] == 0 and overage["overage"] == 0 and not overage["reached"] and overage["credit"] == 200, f"nobody starts with a debt, and with the whole credit, got {overage}")
    # What is paid in stays, and use from now on is paid like it always was: 31 million runs are 6 dollars, 2 of them the credit
    top_up(solo, 1000)
    time.sleep(5)
    check(billing(solo)[1]["balance"]["cents"] == 1000 and charged(solo_id) == 0, f"what was used before costs nothing, got {billing(solo)[1]['balance']}")
    runs(solo_game, 31)
    wait_until(lambda: billing(solo)[1]["balance"]["cents"] < 1000, "use from now on is paid")
    left = billing(solo)[1]["balance"]["cents"]
    check(560 <= left <= 600, f"and only that, got {left}")

    # The one with a card owes its ten dollars from before the pause and nothing of the pause
    overage = billing(payer)[1]["overage"]
    check(overage["overage"] == 1000, f"the pause added nothing, got {overage}")
    main_sql(f"UPDATE overage_weeks SET next_at = now() WHERE user_id = '{payer_id}'")
    wait_until(lambda: charged(payer_id) > 0, "the week is charged")
    time.sleep(4)
    check(charged(payer_id) == 1000, f"ten dollars and no more, got {charged(payer_id)}")

    # Off and on in a moment, and once more: use from before the first of them never counts, whenever it is heard of
    payments({"enabled": False})
    runs(payer_game, 50)

    for _ in range(3):
        payments({"enabled": True})
        payments({"enabled": False})
        runs(payer_game, 40)

    payments({"enabled": True})
    settled()
    overage = billing(payer)[1]["overage"]
    time.sleep(0 if overage["overage"] == 1000 else 6)
    check(overage["overage"] == 1000, f"it stands where it stood, got {overage}, six seconds later {billing(payer)[1]['overage']}")
    time.sleep(7)
    check(charged(payer_id) == 1000, f"and nothing is charged again, got {charged(payer_id)}")

    # The mails and the curve of the month count what the panel counts, not the hundreds of dollars of the time without payments
    used = billing(solo)[1]["overage"]["used"]
    check(billing(solo, "/spend")[1]["usedCents"] == used < 700, f"the curve shows what has a price, got {billing(solo, '/spend')[1]['usedCents']} of {used}")
    check(main_sql(f"SELECT max(used_cents) < 700 FROM spend_samples WHERE user_id = '{solo_id}'") == "t", "so do its samples")
    check(main_sql(f"SELECT count(*) FROM notices_told WHERE user_id = '{solo_id}' AND event = 'spend_fast'") == "0", "nobody hears of a month that costs too much")

    # The admin ends a plan right after payments came back: what was owed before the pause is charged with it
    runs(payer_game, 100)
    wait_until(lambda: billing(payer)[1]["overage"]["overage"] == 3000, f"20 dollars more, got {billing(payer)[1]['overage']}")
    main_sql(f"INSERT INTO overage_weeks (user_id, next_at) VALUES ('{payer_id}', now() + interval '1 hour') ON CONFLICT (user_id) DO UPDATE SET next_at = EXCLUDED.next_at")
    wait_until(lambda: main_sql(f"SELECT counted -> 'sandbox' ->> 'runs' FROM overage_use WHERE user_id = '{payer_id}'") == "260000000.0", "it is measured")
    payments({"enabled": False})
    payments({"enabled": True})
    status, _, text = call("POST", "/api/admin/users/cancel-plan", {"userId": payer_id}, cookie=admin, extra=head)
    check(status == 200 and charged(payer_id) == 3000, f"30 dollars in all, got {status} {text} {charged(payer_id)}")

    # A month of Solo that its balance didn't cover: a card that comes with a plan later never pays it
    later = new_account("switch.later@example.com")
    later_id = me(later)
    later_game = json.loads(create_game(later, "Switch Later")[2])["game"]["id"]
    main_sql(f"UPDATE plan_history SET since = now() - interval '70 days' WHERE user_id = '{later_id}'")
    runs(later_game, 200, months_back=1)
    subscribe(later, "sub_switch_later")
    check(billing(later, "/limit", {"cents": 100000})[0] == 200, "with a limit far above it")
    time.sleep(9)
    check(charged(later_id) == 0, f"the last month was Solo, the card pays nothing of it, got {charged(later_id)}")


def test_paddle_hangs(admin, path):
    """Paddle takes calls and answers none: the site goes on without its prices, and one thread waits for it."""
    head = {"X-Ansekai-Admin": path}
    took = []

    def offers():
        started = time.time()
        status, _, text = call("GET", "/api/billing/offers")
        took.append(time.time() - started)
        check(status == 200, f"the prices of the landing answer, got {status}")
        return json.loads(text)

    check(offers()["offers"]["live"]["month"]["cents"] == 29900, "the prices are there")
    paddle["answering"].clear()

    try:
        # Nothing of production was ever read here
        check(call("POST", "/api/admin/payments", {"environment": "production"}, cookie=admin, extra=head)[0] == 200, "the admin moves to production")
        took.clear()
        askers = [threading.Thread(target=offers) for _ in range(40)]

        for asker in askers:
            asker.start()

        started = time.time()
        check(call("GET", "/api/auth/me", cookie=admin)[0] == 200 and time.time() - started < 2, "an account is served meanwhile")

        for asker in askers:
            asker.join()

        check(len(took) == 40 and max(took) < 4, f"nobody waits for Paddle, got {max(took):.1f} s and {len(took)} answers")
        check(offers()["enabled"] and offers()["offers"]["studio"]["month"] == {"cents": 4900, "currency": "USD", "trial": {"interval": "day", "frequency": 14}}, "the plans are sold for what is kept with their prices")

        # Nothing is kept about these: the site shows its own prices, after a moment for a Paddle that is only slow
        kept = main_sql("SELECT prices FROM site_settings")
        main_sql("""UPDATE site_settings SET prices = jsonb_set(prices, '{production,sell}', (SELECT jsonb_agg(p - 'cents') FROM jsonb_array_elements(prices->'production'->'sell') p))""")
        check(call("POST", "/api/admin/payments", {"note": ""}, cookie=admin, extra=head)[0] == 200, "the server reads its settings again")
        took.clear()
        check(offers()["enabled"] and offers()["offers"] is None and max(took) < 4, f"without them there are none, got {took}")
        main_sql(f"UPDATE site_settings SET prices = '{kept}'")
    finally:
        paddle["answering"].set()
        check(call("POST", "/api/admin/payments", {"environment": "sandbox"}, cookie=admin, extra=head)[0] == 200, "back to the sandbox")

    wait_until(lambda: offers()["offers"] is not None, "the prices come back with Paddle")

    # Buying, canceling and the customer page do wait for Paddle: a few at once, the others hear it at once and have used up nothing
    buyers = [new_account(f"hangs.buyer{index}@example.com") for index in range(10)]
    answers = []

    def buy(cookie):
        started = time.time()

        try:
            status, headers, text = call("POST", "/api/billing/topup", {"cents": 1000, "acceptTerms": True}, cookie=cookie)
            answers.append((status, json.loads(text).get("error"), time.time() - started))
        except OSError:
            answers.append((0, "waits", time.time() - started))

    paddle["holding"] = "/"
    paddle["answering"].clear()

    try:
        ways = [threading.Thread(target=buy, args=(cookie,)) for cookie in buyers]

        for way in ways:
            way.start()

        time.sleep(1.5)
        started = time.time()
        check(all(call("GET", "/api/auth/me", cookie=cookie)[0] == 200 for cookie in buyers) and time.time() - started < 2, "everybody is served meanwhile")

        for way in ways:
            way.join()
    finally:
        paddle["answering"].set()
        paddle["holding"] = "/prices/"

    refused = [answer for answer in answers if answer[1] == "paddle_busy"]
    check(len(refused) == 7 and all(answer[0] == 503 and answer[2] < 2 for answer in refused), f"three wait and seven come back later, got {answers}")
    wait_until(lambda: call("POST", "/api/billing/topup", {"cents": 1000, "acceptTerms": True}, cookie=buyers[0])[0] == 200, "with Paddle back they buy")


def test_payments_on_servers(admin, path):
    """Payments are switched while ScyllaDB or a server is away: what was used before is never held back or charged, whenever it is heard of, and what had a price keeps it."""
    if not WITH_SCYLLA:
        return

    head = {"X-Ansekai-Admin": path}
    scylla = proxies["scylla"]
    line = FaultProxy(PORT + 47, SCYLLA_PORT)  # Between the node and ScyllaDB
    status, _, text = call("POST", "/api/admin/alerts", {"discordWebhook": f"http://127.0.0.1:{alerts.ALERTS_PORT}/discord"}, cookie=admin, extra=head)
    check(status == 200, f"the admins hear of problems, got {status} {text}")
    told = lambda words: alerts.waited("discord", words, 40)

    if not main_sql("SELECT email FROM users WHERE is_admin"):
        main_sql("UPDATE users SET email = 'switch.admin@example.com' WHERE is_admin")

    def payments(on):
        status, _, text = call("POST", "/api/admin/payments", {"enabled": on}, cookie=admin, extra=head)
        check(status == 200, f"payments are turned {'on' if on else 'off'}, got {status} {text}")

        if not on:
            wait_until(lambda: node_sql("SELECT count(*) FROM users WHERE spend_rules @> '{\"enforced\": true}'") == "0", "the node lets everybody go")

    def billing(cookie, route="", body=None):
        return json.loads(call("POST" if body is not None else "GET", "/api/billing" + route, body, cookie=cookie)[2])

    def counted_runs(user, server):
        return float(main_sql(f"SELECT counted -> 'sandbox' ->> 'runs' FROM overage_use WHERE user_id = '{user}' AND server = '{server}'") or 0)

    def seen_runs(user, server):
        return float(main_sql(f"SELECT seen ->> 'runs' FROM overage_use WHERE user_id = '{user}' AND server = '{server}'") or 0)

    def running():
        return main_sql("SELECT started_at IS NOT NULL FROM billing_spans WHERE ended_at IS NULL") == "t"

    # A server in another region, with two games that live there: one of Solo, one of an account with a card
    name = f"http://127.0.0.1:{PORT + 10}"
    code = forget_member(admin, path, name)
    node, url = start_node(0, ANSEKAI_SCYLLA_PORT=str(PORT + 47))
    status, _, text = call("POST", "/api/setup", {"role": "node", "code": code, "name": url, "language": "en", "region": "Far"}, base=url)
    check(status == 201, f"the node joins, got {status} {text}")
    solo, payer = new_account("servers.solo@example.com"), new_account("servers.payer@example.com")
    solo_id, payer_id = (json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]["id"] for cookie in (solo, payer))
    customer = billing(payer, "/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True})["customerId"]
    paddle["subscriptions"]["sub_servers"] = subscription("sub_servers", customer, "pri_studio_month")
    send_event("subscription.created", paddle["subscriptions"]["sub_servers"])
    main_sql(f"INSERT INTO overage_weeks (user_id, next_at) VALUES ('{payer_id}', now() + interval '1 hour') ON CONFLICT (user_id) DO UPDATE SET next_at = EXCLUDED.next_at")

    def far_game(cookie, called):
        status, _, text = call("POST", "/api/games", {"name": called, "region": "Far"}, cookie=cookie)
        check(status == 201, f"a game on the node, got {status} {text}")
        game = json.loads(text)["game"]["id"]
        wait_until(lambda: node_sql(f"SELECT count(*) FROM games WHERE id = '{game}'") == "1", "the node has it")
        return game, {"X-Ansekai-Key": game_detail(cookie, game)["apiKey"]}

    solo_game, solo_key = far_game(solo, "Far Solo")
    payer_game, _ = far_game(payer, "Far Payer")
    billing(payer, "/limit", {"cents": 100000})
    billing(payer, "/game-limit", {"gameId": payer_game, "cents": 100000})

    def runs(game, millions):
        node_sql(f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{game}', date_trunc('month', now() AT TIME ZONE 'UTC')::date, {millions}000000) "
                 "ON CONFLICT (game_id, month) DO UPDATE SET runs = plugin_usage.runs + EXCLUDED.runs")

    # The game of Solo is asked all the time, held back it answers 403
    refused = []
    asking = threading.Event()

    def ask():
        while not asking.is_set():
            status = call("POST", "/api/realtime/get", {"path": "x"}, extra=solo_key, base=url)[0]

            if status == 403:
                refused.append(time.time())

            time.sleep(0.1)

    try:
        # What the card owes: 160 million runs are ten dollars above Studio. Then ScyllaDB is away for the main, and payments end meanwhile
        runs(payer_game, 160)
        wait_until(lambda: counted_runs(payer_id, name) == 160000000, "the use on the node has a price", 60)
        scylla.set("down")
        time.sleep(7)
        payments(False)
        check(told("Payments stopped while ScyllaDB was away") is not None, "the admins hear what isn't charged")
        runs(payer_game, 300)
        runs(solo_game, 100)
        asker = threading.Thread(target=ask)
        asker.start()

        # On while it is still away: nobody knows what was used on the node, so nothing is held back and nothing counts
        payments(True)
        check(told("Payments run, but use isn't counted yet") is not None, "the admins hear that it waits")
        rules = json.loads(main_sql(f"SELECT spend_rules FROM users WHERE id = '{solo_id}'"))
        check(not running() and not rules.get("enforced"), f"nothing is held back, got {rules}")
        scylla.set("up")
        wait_until(running, "use is counted once ScyllaDB answers", 60)
        check(told("Resolved: Payments run, but use isn't counted yet") is not None, "and they hear that too")
        wait_until(lambda: json.loads(main_sql(f"SELECT spend_rules FROM users WHERE id = '{solo_id}'")).get("waiting") == {}, "the node told its part", 90)
        time.sleep(4)
        check(refused == [], f"the game on the node never stopped, got {len(refused)}")
        check(counted_runs(solo_id, name) == 0 and counted_runs(payer_id, name) == 160000000, "what was used without payments has no price, what was used before them keeps its one")
        wait_until(lambda: billing(payer)["overage"]["overage"] == 1000, f"ten dollars are owed as before, got {billing(payer)['overage']}")

        # The node loses ScyllaDB, payments end and start again: what it used in between is heard of much later
        line.set("down")
        time.sleep(4)
        payments(False)
        runs(solo_game, 200)
        payments(True)
        wait_until(lambda: json.loads(main_sql(f"SELECT spend_rules FROM users WHERE id = '{solo_id}'")).get("waiting") == {name: 0}, "use is counted, the limits leave the node out")
        check(told(f"The use of accounts on {name} isn't counted") is not None, "the admins hear of it")
        runs(solo_game, 50)
        time.sleep(5)
        line.set("up")
        wait_until(lambda: seen_runs(solo_id, name) == 350000000, "the node tells everything at last", 90)
        wait_until(lambda: json.loads(main_sql(f"SELECT spend_rules FROM users WHERE id = '{solo_id}'")).get("waiting") == {}, "and counts from there", 90)
        time.sleep(4)
        check(refused == [] and counted_runs(solo_id, name) == 0, f"it is free however late it came, got {len(refused)} refused and {counted_runs(solo_id, name)}")

        # The regions of the game change: what was free in its first region is free in one that counts twice too
        region = main_sql(f"SELECT region FROM network_members WHERE name = '{MAIN_NAME}'")
        bought = billing(solo, "/topup", {"cents": 1000, "acceptTerms": True})
        send_event("transaction.completed", {"id": bought["transactionId"], "status": "completed", "origin": "web", "customer_id": bought["customerId"],
                                             "details": {"totals": {"subtotal": "1000", "currency_code": "USD"}}})
        main_sql(f"UPDATE games SET room_regions = ARRAY['{region}', 'Far'], home = '{MAIN_NAME}' WHERE id = '{solo_game}'")
        check(call("POST", "/api/billing/extra-regions", {"gameId": solo_game, "on": True}, cookie=solo)[0] == 200, "it opens rooms in every region")
        check(json.loads(main_sql(f"SELECT spend_rules FROM users WHERE id = '{solo_id}'"))["multiplier"] == 2, "the far one counts twice")
        time.sleep(6)
        check(billing(solo)["balance"]["cents"] == 1000 and billing(solo)["overage"]["overage"] == 0, f"and free use costs nothing there either, got {billing(solo)['overage']}")

        # Use from now on has its price: 10 million runs on the node are two dollars, twice, and Solo has two dollars of its own
        runs(solo_game, 10)
        wait_until(lambda: counted_runs(solo_id, name) == 10000000, "what comes now counts", 90)
        wait_until(lambda: billing(solo)["balance"]["cents"] == 800, f"and is paid, got {billing(solo)['balance']}", 30)
        main_sql(f"UPDATE games SET home = '{name}' WHERE id = '{solo_game}'")
    finally:
        asking.set()
        scylla.set("up")
        line.close()
        stop_nodes()
        main_sql(f"UPDATE games SET deleted_at = now(), home_stopped = true WHERE home = '{name}' AND deleted_at IS NULL")
        call("POST", "/api/admin/network/remove", {"name": name, "forget": True}, cookie=admin, extra=head)
        call("POST", "/api/admin/alerts", {"discordWebhook": ""}, cookie=admin, extra=head)


class UseOfMember:
    """What a server the test plays tells ScyllaDB of one account, and what the main makes of it."""

    def __init__(self, admin, path, mail):
        from members import Member, signed_by  # Those need the network tests, the other tests of payments don't

        self.admin, self.path, self.head, self.make, self.sign = admin, path, {"X-Ansekai-Admin": path}, Member, signed_by
        status, _, text = call("POST", "/api/admin/payments", {"enabled": True}, cookie=admin, extra=self.head)
        check(status == 200, f"payments run, got {status} {text}")
        self.cookie = new_account(mail)
        self.account = json.loads(call("GET", "/api/auth/me", cookie=self.cookie)[2])["user"]["id"]
        check(create_game(self.cookie, "Members Use")[0] == 201, "a game, an account without one is measured by nobody")
        self.month = main_sql("SELECT to_char(now() AT TIME ZONE 'UTC', 'YYYY-MM')")
        self.member = None

    def join(self, offset=87):
        """The server joins, again under the same name when it was here before."""
        if self.member:
            self.leave()

        self.member = self.make(self.admin, self.path, "Faraway", offset)
        time.sleep(3)  # The clocks of two servers may differ this much, what comes sooner after payments started has no price
        return self.member

    def leave(self):
        self.member.close()
        call("POST", "/api/admin/network/remove", {"name": self.member.name, "forget": True}, cookie=self.admin, extra=self.head)
        time.sleep(1.1)

    def signs(self, month=None, **numbers):
        """The rows of a build of now: a signed one, the unsigned ones for servers of before, and until when it told everything."""
        moment = int(time.time() * 1000)
        kind = month or self.month

        for owner, kind, body in ((self.account, kind, {**numbers, "at": moment}), ("00000000-0000-0000-0000-000000000000", "told", {"until": moment, "at": moment})):
            text = json.dumps(body)
            signature = self.sign(self.member.private, f"usage\n{self.member.network}\n{owner}\n{kind}\n{self.member.name}\n{text}".encode()).decode()
            cql(f"INSERT INTO {SCYLLA_KEYSPACE}.signed_usage (account, kind, node, body, signature) VALUES ({owner}, '{kind}', '{self.member.name}', '{text}', '{signature}')")

        self.tells(month, **numbers)

    def tells(self, month=None, runs=0, readBytes=0, ticks=0):
        """The rows of a build of 1.18, nobody signs them. The one about code is only written for an account that ran some."""
        key = f"{self.account}, '{month or self.month}', '{self.member.name}'"
        cql(f"INSERT INTO {SCYLLA_KEYSPACE}.monthly_usage (account, month, node, runs, read_bytes, updated_at) VALUES ({key}, {runs}, {readBytes}, toTimestamp(now()))")

        if ticks:
            cql(f"INSERT INTO {SCYLLA_KEYSPACE}.monthly_compute (account, month, node, ticks, updated_at) VALUES ({key}, {ticks}, toTimestamp(now()))")

    def speaks(self, newest, software):
        self.member.newest, self.member.software = newest, software
        self.member.incarnation += 1
        time.sleep(11)  # The keys and the builds of members are read again every ten seconds

    def counted(self, what="runs", month=None):
        return float(main_sql(f"SELECT counted -> 'sandbox' ->> '{what}' FROM overage_use WHERE user_id = '{self.account}' AND month = '{month or self.month}' "
                              f"AND server = '{self.member.name}'") or 0)

    def settles(self, millions, about, what="runs"):
        # Nothing may come on top a little later either
        wait_until(lambda: self.counted(what) == millions * 1000000, f"{about}: {millions} million, got {self.counted(what)}", 40)
        time.sleep(12)
        check(self.counted(what) == millions * 1000000, f"{about} and stay {millions} million, got {self.counted(what)}")

    def rules(self):
        return json.loads(main_sql(f"SELECT spend_rules FROM users WHERE id = '{self.account}'"))

    def shown(self):
        return json.loads(call("GET", "/api/billing", cookie=self.cookie)[2])["overage"]["used"]

    def left_by_before(self, seen, counted):
        """The row as the release before left it."""
        main_sql(f"UPDATE overage_use SET joined = NULL, joined_for = NULL, seen = jsonb_set(seen, '{{runs}}', '{seen * 1000000}'), counted = '{{\"sandbox\": {{\"runs\": {counted * 1000000}}}}}' "
                 f"WHERE user_id = '{self.account}' AND month = '{self.month}' AND server = '{self.member.name}'")


def test_use_of_members(admin, path):
    """What a server used counts once: one that goes back to a build that signs nothing and comes again, and one that joins again under its name with its old rows
    still in ScyllaDB. The limits hold where the bill says."""
    if not WITH_SCYLLA:
        return

    use = UseOfMember(admin, path, "members.use@example.com")
    use.join()

    try:
        use.signs(runs=100000000)
        use.settles(100, "the runs of the server count")

        # Back to the release before, which knows only its old rows, and forward again, twice
        for back, forward in ((150, 170), (180, 200)):
            use.speaks(2, "1.18.0")
            use.tells(runs=back * 1000000)
            use.settles(back, "gone back it tells everything in one row")
            use.speaks(3, "1.20.0")
            use.signs(runs=forward * 1000000)
            use.settles(forward, "and forward again in the signed one")

        # A month that is still charged counts, also the oldest one
        oldest = main_sql("SELECT to_char(date_trunc('month', now() AT TIME ZONE 'UTC') - interval '2 months', 'YYYY-MM')")
        use.signs(oldest, runs=7000000)
        wait_until(lambda: use.counted(month=oldest) == 7000000, f"the oldest open month counts, got {use.counted(month=oldest)}", 40)

        # Forgotten and in the network again under the same name: its rows of before are still there and say nothing new
        use.join()
        use.settles(200, "what it used before it was forgotten counts once")
        use.signs(runs=30000000)
        use.settles(230, "and what it used since comes on top")

        # The servers see only what the one of now counted. The limits hold where the bill says all the same: what is in no row anymore comes off the credit
        wait_until(lambda: use.rules().get("free", 0) < 0, f"the limits know of the 200 million before, got {use.rules()}", 40)
        check(abs(use.shown() - 4580) <= 2, f"the panel shows 230 million runs at twenty cents, the first million is free with Solo, got {use.shown()}")
        use.speaks(2, "1.18.0")
        use.tells(runs=40000000)
        use.settles(240, "also when it goes back then")
        use.speaks(3, "1.20.0")
        use.signs(runs=50000000)
        use.settles(250, "and forward")
    finally:
        use.leave()


def test_use_of_two_rows(admin, path):
    """A build of before tells runs and code in rows of their own. When a server joins again under its name, one of them may still be of the one before.
    And runs that the plan includes are free once, however often the server joins."""
    if not WITH_SCYLLA:
        return

    use = UseOfMember(admin, path, "members.rows@example.com")
    use.join(90)

    try:
        use.signs(ticks=1000000000, runs=900000)
        use.settles(1000, "the ticks of the first server count", "ticks")
        before = use.shown()
        use.join(90)
        time.sleep(9)
        use.signs(readBytes=5000000000, runs=50000)
        use.settles(5000, "the second one only serves reads", "readBytes")
        check(use.counted("ticks") == 1000000000 and use.counted() == 950000, f"with what the first one did, got {use.counted('ticks')} ticks and {use.counted()} runs")
        wait_until(lambda: abs(use.shown() - before - 50) <= 1, f"five gigabytes are fifty cents and 950,000 runs are free, got {use.shown()} after {before}", 40)
        use.speaks(2, "1.18.0")
        use.tells(readBytes=6000000000, runs=50000)
        use.settles(6000, "it goes back", "readBytes")
        check(use.counted("ticks") == 1000000000, f"the row about code is of the one before it, got {use.counted('ticks')} ticks")
    finally:
        use.leave()


def test_use_that_waits_with_scylla(admin, path):
    """A network got a ScyllaDB while use of a server waited for the admin, and the server tells the same use there. Nobody pays before the admin looked, nor is held
    back. And a server that stops telling is missed, also with ScyllaDB."""
    if not WITH_SCYLLA:
        return

    import alerts  # Like the network tests above
    import shares

    use = UseOfMember(admin, path, "members.waits@example.com")
    use.join(92)
    heard = lambda title: alerts.waited("discord", title, 60)
    page = lambda: json.loads(call("GET", "/api/admin/network/usage", cookie=admin, extra=use.head)[2])["apart"]
    call("POST", "/api/admin/alerts", {"discordWebhook": f"http://127.0.0.1:{alerts.ALERTS_PORT}/discord"}, cookie=admin, extra=use.head)

    try:
        # It joined and nobody gave it the address of ScyllaDB: since then it told nothing
        silent = heard(f"Problem: The use of accounts on {use.member.name} isn't counted")
        check(silent is not None and "didn't tell ScyllaDB what it counted since 20" in silent["text"] and "ANSEKAI_SCYLLA_HOSTS" in silent["text"], f"the admins hear of a server that never told anything, got {silent}")
        use.signs(runs=100000000)
        use.settles(100, "what it tells counts")
        main_sql("INSERT INTO usage_apart (account, kind, server, body, signature, told_at, dollars, since, heard) "
                 f"SELECT '{use.account}', '{use.month}', '{use.member.name}', '{json.dumps({'runs': 3100000000})}', '', now, 600, now, now FROM (SELECT (extract(epoch FROM now()) * 1000)::bigint AS now) t")
        shares.restart_main()  # With the address of ScyllaDB in its settings
        check(heard(f"{use.member.name} tells more use than it should") is not None, "the admins hear of it, whichever way the servers share")
        use.signs(runs=3100000000)
        use.settles(100, "six hundred dollars wait")
        wait_until(lambda: use.rules().get("waiting", {}).get(use.member.name, 0) > 0, f"the limits leave out what the server tells, got {use.rules()}", 40)
        row = page()[0]
        status, _, text = call("POST", "/api/admin/network/usage/decide", {"server": row["server"], "account": row["account"]["id"], "kind": row["kind"], "dollars": row["dollars"], "through": False},
                               cookie=admin, extra=use.head)
        check(status == 200 and page() == [], f"the admin throws it away, got {status} {text}")
        use.settles(100, "and it stays off the bill")
        check(heard(f"Resolved: {use.member.name} tells more use than it should") is not None, "nothing waits anymore")
        use.signs(runs=3101000000)
        use.settles(101, "what comes on top counts again")

        # It tells everything for a while, and then nothing anymore although it is alive
        title = f"The use of accounts on {use.member.name} isn't counted"
        alerts.received.clear()
        wait_until(lambda: use.signs(runs=3101000000) or alerts.waited("discord", f"Resolved: {title}", 1) is not None, "a server that tells is no problem", 40)
        alerts.received.clear()
        message = heard(f"Problem: {title}")
        check(message is not None and "didn't tell ScyllaDB what it counted since" in message["text"] and "ANSEKAI_SCYLLA_HOSTS" in message["text"], f"the admins hear what is missing, got {message}")
    finally:
        use.leave()
        call("POST", "/api/admin/alerts", {"discordWebhook": ""}, cookie=admin, extra=use.head)


def test_use_counted_twice(admin, path):
    """The release before counted a server twice that went back to 1.18. It is taken back once the main knows which build the server runs, and nothing else is."""
    if not WITH_SCYLLA:
        return

    use = UseOfMember(admin, path, "members.twice@example.com")
    member = use.join(91)

    def restart():
        process = server_process["process"]
        process.terminate()
        process.wait()
        fresh = subprocess.Popen([sys.argv[1]], env=server_environment)
        server_process["pid"], server_process["process"] = fresh.pid, fresh
        wait_for_server()

    try:
        use.signs(runs=100000000)
        use.settles(100, "the signed row")
        use.speaks(2, "1.18.0")
        use.tells(runs=120000000)
        use.settles(120, "the unsigned one goes on")

        # The main starts with rows of the release before while gossip hears nothing of the server: it only knows the signed row then and may take back nothing
        member.quiet = True
        use.left_by_before(220, 220)
        restart()
        time.sleep(8)
        check(use.counted() == 220000000, f"nobody knows yet, got {use.counted()}")
        member.quiet = False
        use.settles(120, "the hundred million that came twice are gone")
        use.tells(runs=121000000)
        use.settles(121, "and it goes on from there")

        # A server on a build of now that tells less than was seen may be back from a backup: that is no use that came twice
        use.speaks(3, "1.20.0")
        use.signs(runs=122000000)
        use.settles(122, "forward again")
        use.left_by_before(150, 150)
        use.signs(runs=123000000)
        use.settles(150, "what was used stays used")
        use.signs(runs=160000000)
        use.settles(160, "and it counts again once it is past that")
    finally:
        use.leave()

def test_payment_links(admin, path):
    """A link of a mail of Paddle is opened without signing in: it says whose payment it is and no more, only for payments of this site, and a stranger who tries
    links costs nobody anything."""
    head = {"X-Ansekai-Admin": path}
    visitors = itertools.count(1)

    def look(transaction, cookie=None, client=None, query=None):
        # Everybody from an address of their own unless the test says so, one address may only open a few
        query = query if query is not None else urllib.parse.urlencode({"id": transaction})
        status, headers, text = call("GET", f"/api/billing/link?{query}", cookie=cookie, extra={"X-Ansekai-Client": client or f"203.0.113.{next(visitors)}"})
        return status, json.loads(text)

    def linked(name, status="past_due", customer=None, live=False, **more):
        transaction = "txn_01" + (name * 24)[:24]
        paddle["links"][(1 if live else 0, transaction)] = {"id": transaction, "status": status, "customer_id": customer, "origin": "subscription_recurring", "custom_data": None, **more}
        return transaction

    def payments(body):
        status, _, text = call("POST", "/api/admin/payments", body, cookie=admin, extra=head)
        check(status == 200, f"the admin switches payments to {body}, got {status} {text}")

    def customer_of(cookie):
        return json.loads(call("POST", "/api/billing/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True}, cookie=cookie)[2])["customerId"]

    if not main_sql("SELECT email FROM users WHERE is_admin"):
        main_sql("UPDATE users SET email = 'links.admin@example.com' WHERE is_admin")

    payments({"environment": "sandbox"})
    payments({"enabled": True})
    paddle["links_asked"].clear()
    payer, attacker = new_account("links.payer@example.com"), new_account("evil.links@example.com")
    customer, other = customer_of(payer), customer_of(attacker)
    victim = json.loads(call("GET", "/api/auth/me", cookie=payer)[2])["user"]["id"]
    nothing = (404, {"error": "link_not_found"})

    # What isn't an id of a transaction never reaches Paddle
    wrong = ["", "txn_", "txn_01", "txn_" + "A" * 26, "txn_" + "a" * 27, "sub_" + "a" * 26, "txn_" + "a" * 20 + "/../x", "txn_" + "a" * 25 + "?", "txn_" + "a" * 25 + "\n", "txn_" + "a" * 25 + "'", "ş" * 15]
    check([look(one) for one in wrong] == [nothing] * len(wrong) and look("", query="") == nothing and not paddle["links_asked"], f"only ids are asked for, got {paddle['links_asked']}")

    # A renewal that failed: a stranger with the link can pay it, and hears whose it is without the name
    renewal = linked("a", customer=customer)
    seen = {"environment": "sandbox", "clientToken": "test_client_token", "state": "open", "account": "l•••@example.com", "yours": False}
    check(look(renewal) == (200, seen), f"what the page needs and nothing more, got {look(renewal)}")
    check(look(renewal, payer) == (200, {**seen, "yours": True}) and look(renewal, attacker) == (200, seen), "only the owner hears that it is theirs")
    check(paddle["links_asked"] == [renewal], f"opened again it asks Paddle once, got {paddle['links_asked']}")
    check([look(linked(letter, status=status, customer=customer))[1]["state"] for letter, status in (("b", "ready"), ("c", "billed"), ("d", "paid"), ("e", "completed"), ("f", "canceled"))]
          == ["open", "open", "paid", "paid", "canceled"], "a payment that is done or over says so")

    # A stranger builds links: the data he puts into his own transaction says that it is of somebody else, but the customer is his
    trap = linked("g", status="ready", customer=other, origin="web", custom_data={"user_id": victim, "proof": "0" * 64})
    check(look(trap)[1]["account"] == "e•••@example.com" and look(trap, payer)[1]["yours"] is False, f"the page says for whom it really is, got {look(trap)}")
    check(look(linked("h", status="ready", customer="ctm_nobody", origin="web", custom_data={"user_id": victim})) == nothing, "one a browser made for no account of this site isn't opened")
    check(look(linked("j", status="billed", customer="ctm_firm", origin="api"))[1]["account"] is None, "an invoice the admin wrote at Paddle is, and says that no account has it")
    check(look("txn_01" + "k" * 24) == nothing, "a payment of another seller isn't there")

    # The words of Paddle may tell about the key, they stay in the log
    refused = "txn_01" + "m" * 24
    paddle["links"][(0, refused)] = 403
    check(look(refused) == (502, {"error": "paddle_error"}), f"got {look(refused)}")

    # Real money and the sandbox don't mix, and with payments off nothing opens
    live = linked("n", customer=customer, live=True)
    check(look(live) == nothing, "a link of production opens nothing in the sandbox")
    payments({"environment": "production"})
    check(look(live)[1]["environment"] == "production" and look(live)[1]["clientToken"] == "live_client_token" and look(live)[1]["account"] is None, "and where real money is taken it does, its customers are others")
    check(look(renewal) == nothing, "there a link of the sandbox opens nothing, also one it had seen")
    payments({"environment": "sandbox"})
    payments({"enabled": False})
    asked = len(paddle["links_asked"])
    check(look(renewal) == (404, {"error": "payments_off"}) and look("nonsense") == (404, {"error": "payments_off"}) and len(paddle["links_asked"]) == asked, "payments are off")
    payments({"enabled": True})

    # Paddle hangs: two of them wait, the next one is told to come back, and who buys isn't held up by strangers
    time.sleep(60)  # The minute of the limit for all of them begins anew
    paddle["holding"] = "/transactions/"
    paddle["answering"].clear()
    answers = []
    waiting = [threading.Thread(target=lambda name=name: answers.append(look(linked(name, customer=customer))[0])) for name in ("p", "q")]

    try:
        for thread in waiting:
            thread.start()

        time.sleep(1)
        started = time.time()
        status, body = look(linked("r", customer=customer))
        check(status == 503 and body["error"] == "paddle_busy" and time.time() - started < 2, f"the third one hears it at once, got {status} {body}")
        bought = [call("POST", "/api/billing/topup", {"cents": 1000, "acceptTerms": True}, cookie=payer)[0] for _ in range(2)]
        check(bought == [200, 200], f"somebody who is signed in buys meanwhile, got {bought}")
    finally:
        paddle["answering"].set()
        paddle["holding"] = "/prices/"

        for thread in waiting:
            thread.join()

    check(answers == [200, 200], f"and the two get theirs, got {answers}")

    # Somebody tries one link after the other: his address is done after a few, and all addresses together after some more. The calls of the server itself go on
    several = [look("txn_02" + format(number, "024d"), client="198.51.100.7")[0] for number in range(14)]
    check(several == [404] * 10 + [429] * 4, f"ten of one address in a minute, got {several}")
    status, body = look("txn_02" + "z" * 24, client="198.51.100.7")
    check((status, body["error"], body["retryAfter"]) == (429, "too_many_links", 60), f"and it hears for how long, got {status} {body}")
    check(look(linked("s", customer=customer))[0] == 200, "somebody else opens a link all the same")
    before = len(paddle["links_asked"])
    three = [look("txn_03" + format(number, "024d"), client=f"198.51.100.{20 + number % 3}")[0] for number in range(30)]
    check(429 in three, f"three addresses use up what all share, got {three}")
    check(look(linked("t", customer=customer))[0] == 200, "somebody who opens a single link still sees it")
    many = [look("txn_04" + format(number, "024d"), client=f"198.18.{number // 200}.{number % 200 + 1}")[0] for number in range(100)]
    asked = len(paddle["links_asked"]) - before
    check(many.count(429) >= 60 and asked <= 60, f"with many addresses it ends too, got {asked} calls")
    check(look(linked("u", customer=customer), attacker)[0] == 429, "for somebody who is signed in and buys nothing here as well")

    # Whose renewal failed is signed in and subscribes: no stranger takes his place away, and he has no more than one himself
    main_sql(f"INSERT INTO billing_subscriptions (id, user_id, customer_id, plan, billing_interval, status, environment, updated_at) VALUES ('sub_links', '{victim}', '{customer}', 'studio', 'month', 'past_due', 'sandbox', now())")
    late = linked("v", customer=customer)
    check(look(late, payer) == (200, {**seen, "yours": True}), "the page opens for the one who has to pay")
    mine = [look("txn_05" + format(number, "024d"), payer)[0] for number in range(12)]
    check(mine.count(429) == 3, f"ten in a minute from wherever he asks, got {mine}")
    main_sql("DELETE FROM billing_subscriptions WHERE id = 'sub_links'")
    check(call("POST", "/api/billing/topup", {"cents": 1000, "acceptTerms": True}, cookie=payer)[0] == 200, "buying goes on")


def test_payments_of_many(admin, path):
    """Turning payments on and off is quick whatever the number of accounts, and holds nobody up."""
    head = {"X-Ansekai-Admin": path}

    def payments(body):
        started = time.time()
        status, _, text = call("POST", "/api/admin/payments", body, cookie=admin, extra=head)
        check(status == 200, f"the admin switches payments to {body}, got {status} {text}")
        return time.time() - started

    main_sql("INSERT INTO users (email, display_name) SELECT 'many' || n || '@example.com', 'Many' FROM generate_series(1, 1500) n")
    main_sql("INSERT INTO games (owner_id, name, api_key) SELECT id, 'Many', 'many-' || id FROM users WHERE email LIKE 'many%'")
    main_sql("INSERT INTO plugin_usage (game_id, month, runs) SELECT id, date_trunc('month', now() AT TIME ZONE 'UTC')::date, 100000000 FROM games WHERE name = 'Many'")
    took = payments({"enabled": False})
    check(took < 4, f"off, got {took:.1f} s")
    took = payments({"enabled": True})
    check(took < 4, f"on, got {took:.1f} s")
    slow = 0
    ending = time.time() + 60

    while main_sql("SELECT started_at IS NOT NULL FROM billing_spans WHERE ended_at IS NULL") != "t":
        started = time.time()
        check(call("GET", "/api/auth/me", cookie=admin)[0] == 200 and time.time() < ending, "the server answers while everybody is measured")
        slow = max(slow, time.time() - started)

    check(slow < 1.5, f"nobody waits for the measure, got {slow:.1f} s")
    check(main_sql("SELECT count(*) FROM overage_use o JOIN users u ON u.id = o.user_id WHERE u.email LIKE 'many%' AND o.server <> '' AND o.counted = '{}'") == "1500", "what they used until then has no price")
    main_sql("DELETE FROM users WHERE email LIKE 'many%'")

    # They go while the server writes the rules of each of them: one that is gone is left out, whatever it was doing with it
    for moment in range(6):
        main_sql("INSERT INTO users (email, display_name) SELECT 'many' || n || '@example.com', 'Many' FROM generate_series(1, 1500) n")
        main_sql("INSERT INTO games (owner_id, name, api_key) SELECT id, 'Many', 'many-' || id FROM users WHERE email LIKE 'many%'")
        payments({"enabled": False})
        payments({"enabled": True})
        wait_until(lambda: main_sql("SELECT started_at IS NOT NULL FROM billing_spans WHERE ended_at IS NULL") == "t", "everybody is measured")
        time.sleep(0.05 * moment)
        main_sql("DELETE FROM users WHERE email LIKE 'many%'")
        time.sleep(0.3)
        check(server_process["process"].poll() is None and call("GET", "/api/auth/me", cookie=admin)[0] == 200, "the server goes on without them")


def test_trials(admin, path):
    page = PlansPage(admin, path)
    studio = page.plan("studio")
    check(studio["trial"] is True and studio["prices"]["sandbox"]["month"]["trial"] == {"interval": "day", "frequency": 14}, f"the admin sees the trial of Studio from Paddle, got {studio['prices']}")
    check(page.plan("live")["prices"]["sandbox"]["month"]["trial"] is None, "and that Live has none")
    check(page.post("trial", {"id": "solo", "on": False})[1]["error"] == "invalid_id" and page.post("trial", {"id": "studio", "on": "no"})[0] == 400 and page.post("trial", {"id": "nothing", "on": False})[0] == 404,
          "only paid plans, on or off")
    check(page.post("trial", {"id": "studio", "on": False}, cookie=new_account("trial.stranger@example.com"))[0] == 404, "only the admin turns it")
    status, _, text = call("POST", "/api/admin/payments", {"trials": {"studio": False}}, cookie=admin, extra=page.head)
    check(status == 400 and page.plan("studio")["trial"] is True, f"the page of the payments has no trials any more, got {status} {text}")

    # A trial that runs since before 1.25.0, when a subscription didn't keep its price yet, beside a paid one of that time
    for name, state in (("sub_long_trial", "trialing"), ("sub_long_paid", "active")):
        owner = json.loads(call("POST", "/api/billing/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True}, cookie=new_account(f"{name}@example.com"))[2])
        paddle["subscriptions"][name] = subscription(name, owner["customerId"], "pri_studio_month", status=state)
        send_event("subscription.created", paddle["subscriptions"][name])

    # Two looks at the subscriptions without a price are over once the paid one got its own back twice
    def looked():
        for _ in range(2):
            main_sql("UPDATE billing_subscriptions SET price_id = NULL, checked_at = NULL WHERE id IN ('sub_long_trial', 'sub_long_paid')")
            wait_until(lambda: main_sql("SELECT price_id FROM billing_subscriptions WHERE id = 'sub_long_paid'") == "pri_studio_month", "a paid one is asked about")

    looked()

    # Off, nobody gets the trial: the prices show none, the checkout takes the price without it, a trial that starts anyway is charged at once
    status, body = page.post("trial", {"id": "studio", "on": False})
    check(status == 200 and next(plan["trial"] for plan in body["plans"] if plan["id"] == "studio") is False, "the admin turns the trial of Studio off")

    try:
        check(json.loads(call("GET", "/api/billing/offers")[2])["offers"]["studio"]["month"]["trial"] is None, "the landing shows no trial")
        newcomer = new_account("trial.newcomer@example.com")
        status, _, text = call("POST", "/api/billing/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True}, cookie=newcomer)
        made = json.loads(text)
        check(status == 200 and made["trial"] is False and made["priceId"] == "pri_studio_month_again", f"even a first checkout has no trial, got {made}")
        paddle["subscriptions"]["sub_no_trial"] = subscription("sub_no_trial", made["customerId"], "pri_studio_month", status="trialing")
        send_event("subscription.created", paddle["subscriptions"]["sub_no_trial"])
        wait_until(lambda: ("activate", "sub_no_trial") in paddle["calls"], "a trial that starts while it is off is ended at once")

        # Canceled before that, and taken back later: it isn't a way around it
        turner = new_account("trial.turner@example.com")
        made = json.loads(call("POST", "/api/billing/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True}, cookie=turner)[2])
        paddle["subscriptions"]["sub_turned"] = subscription("sub_turned", made["customerId"], "pri_studio_month", status="trialing", scheduled={"action": "cancel", "effective_at": stamp(datetime.now(timezone.utc) + timedelta(days=14))})
        send_event("subscription.created", paddle["subscriptions"]["sub_turned"])
        looked()
        check(("activate", "sub_turned") not in paddle["calls"], "a canceled one is never charged")
        paddle["subscriptions"]["sub_turned"].update(scheduled_change=None, updated_at=stamp())
        send_event("subscription.updated", paddle["subscriptions"]["sub_turned"])
        wait_until(lambda: ("activate", "sub_turned") in paddle["calls"], "one that goes on after all is ended then")

        # Who had the trial before keeps it as it was sold, also when something about the subscription changes
        send_event("subscription.updated", paddle["subscriptions"]["sub_long_trial"])
        looked()
        check(("activate", "sub_long_trial") not in paddle["calls"] and paddle["subscriptions"]["sub_long_trial"]["status"] == "trialing", "a trial somebody has isn't ended early")
    finally:
        status, body = page.post("trial", {"id": "studio", "on": True})

    check(status == 200 and page.plan("studio")["trial"] is True and json.loads(call("GET", "/api/billing/offers")[2])["offers"]["studio"]["month"]["trial"] is not None, "and on again")


def test_prices(admin, path):
    page = PlansPage(admin, path)
    offer = lambda: json.loads(call("GET", "/api/billing/offers")[2])["offers"]["studio"]["month"]
    error = lambda answer: (answer[0], answer[1].get("error"), answer[1].get("price"))
    month, year = "pri_studio_month:pri_studio_month_again", "pri_studio_year"

    # The first start took the prices of the env file, and Paddle told what each of them costs
    first = {"id": "pri_studio_month", "again": "pri_studio_month_again", "cents": 4900, "currency": "USD", "trial": {"interval": "day", "frequency": 14}}
    check(page.plan("studio")["prices"]["sandbox"]["month"] == first, f"the prices of the env file show, got {page.plan('studio')['prices']}")
    check(page.get(cookie=new_account("prices.stranger@example.com"))[0] == 404 and call("GET", "/api/admin/payments/prices?environment=sandbox", cookie=admin, extra=page.head)[0] == 404, "only for the admin, and only here")

    # The way of before changes nothing, and it doesn't move the payments to the environment it names
    for sell in ([{"plan": "studio", "interval": "month", "id": "pri_studio_month_new", "again": ""}], None):
        status, _, text = call("POST", "/api/admin/payments", {"environment": "production", "sell": sell}, cookie=admin, extra=page.head)
        check(status == 400 and page.get()[1]["environment"] == "sandbox" and page.plan("studio")["prices"]["sandbox"]["month"] == first, f"prices don't change with the payments, got {status} {text}")

    # Paddle is asked about each one before it is kept
    check(error(page.sell_for("studio", "pri_studio_archived", year)) == (400, "price_not_sold", "pri_studio_archived"), "an archived price isn't sold")
    check(error(page.sell_for("studio", "pri_studio_once", year)) == (400, "price_not_sold", "pri_studio_once"), "nor one that doesn't renew")
    check(error(page.sell_for("studio", "pri_studio_nowhere", year)) == (400, "price_not_sold", "pri_studio_nowhere"), "nor one Paddle doesn't know")
    check(error(page.sell_for("studio", "pri_studio_month_new:pri_studio_month_again", year)) == (400, "price_not_same", "pri_studio_month_again"), "the price without the trial costs the same")
    check(error(page.sell_for("studio", "pri_studio_month_new:pri_studio_month", year)) == (400, "price_not_same", "pri_studio_month"), "and has no trial")
    check(offer()["cents"] == 4900, "nothing changed meanwhile")

    # A subscriber on the old price before the change
    keeper = new_account("prices.keeper@example.com")
    customer = json.loads(call("POST", "/api/billing/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True}, cookie=keeper)[2])["customerId"]
    paddle["subscriptions"]["sub_old_price"] = subscription("sub_old_price", customer, "pri_studio_month")
    check(send_event("subscription.created", paddle["subscriptions"]["sub_old_price"]) == 200, "a subscription on the first price")
    reader = main_sql("SELECT email FROM users WHERE is_admin AND email IS NOT NULL LIMIT 1")
    before = len(code_mails(reader, "payments_changed"))

    try:
        status, body = page.sell_for("studio", "pri_studio_month_new:pri_studio_month_new_again", year)
        check(status == 200, f"a cheaper Studio, got {status} {body}")
        check(offer()["cents"] == 3900, f"the landing shows it at once, got {offer()}")
        status, _, text = call("POST", "/api/billing/checkout", {"plan": "studio", "interval": "month", "acceptTerms": True}, cookie=new_account("prices.buyer@example.com"))
        check(status == 200 and json.loads(text)["priceId"] == "pri_studio_month_new", f"a checkout sells it, got {status} {text}")
        wait_until(lambda: not reader or len(code_mails(reader, "payments_changed")) == before + 1, "without a second step the admin still hears of it")

        # The old price is sold no more, but its subscriptions still come in with their plan, and their page says what they pay
        paddle["subscriptions"]["sub_old_price"] = dict(paddle["subscriptions"]["sub_old_price"], status="past_due", updated_at=stamp())
        check(send_event("subscription.updated", paddle["subscriptions"]["sub_old_price"]) == 200, "the old subscription misses a payment")
        check(main_sql("SELECT status || ' ' || price_id || ' ' || price_cents || ' ' || currency FROM billing_subscriptions WHERE id = 'sub_old_price'") == "past_due pri_studio_month 4900 USD", "the change is taken")
        check(main_sql("SELECT plan FROM users WHERE email = 'prices.keeper@example.com'") == "studio", "and it keeps Studio")
        shown = json.loads(call("GET", "/api/billing", cookie=keeper)[2])
        check(shown["subscription"]["cents"] == 4900 and shown["offers"]["studio"]["month"]["cents"] == 3900, f"it pays its own price, got {shown['subscription']}")
    finally:
        status, body = page.sell_for("studio", month, year)

    check(status == 200 and page.plan("studio")["prices"]["sandbox"]["month"] == first and offer()["cents"] == 4900, f"the first price may come back to its plan, got {status} {body}")
    check("pri_studio_month_new" in main_sql("SELECT prices->'sandbox'->'old' FROM site_settings"), "and the other one is kept as old")
