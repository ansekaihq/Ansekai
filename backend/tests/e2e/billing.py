"""Plans paid through Paddle: checkouts, the signed webhook, changes up and down, cancels and the use above a plan charged once a month.

A Paddle of the tests answers on PADDLE_PORT, the server never reaches the real one.
"""
import hashlib
import hmac
import http.server
import itertools
import json
import threading
import time
import urllib.parse
from datetime import datetime, timedelta, timezone

from harness import *  # noqa: F401,F403

WEBHOOK_SECRET = "pdl_ntfset_test_secret"
PRICES = {("studio", "month"): "pri_studio_month", ("studio", "year"): "pri_studio_year", ("live", "month"): "pri_live_month", ("live", "year"): "pri_live_year"}
# What Paddle sells them for, Studio a month comes with two free weeks
AMOUNTS = {"pri_studio_month": "4900", "pri_studio_year": "49000", "pri_live_month": "29900", "pri_live_year": "299000"}
USAGE_PRODUCT = "pro_usage"

# What the server asked the Paddle of the tests, the tests read it back
paddle = {"customers": {}, "transactions": [], "subscriptions": {}, "patches": [], "charges": [], "portals": []}
ids = itertools.count(1)


def environment():
    return {
        "ANSEKAI_PADDLE_ENVIRONMENT": "sandbox",
        "ANSEKAI_PADDLE_API_URL": f"http://127.0.0.1:{PADDLE_PORT}",
        "ANSEKAI_PADDLE_API_KEY": "pdl_sdbx_apikey_test",
        "ANSEKAI_PADDLE_WEBHOOK_SECRET": WEBHOOK_SECRET,
        "ANSEKAI_PADDLE_CLIENT_TOKEN": "test_client_token",
        "ANSEKAI_PADDLE_PRICES": ",".join(f"{plan}:{interval}:{price}" for (plan, interval), price in PRICES.items()),
        "ANSEKAI_PADDLE_USAGE_PRODUCT": USAGE_PRODUCT,
        "ANSEKAI_BILLING_USAGE_EVERY": "2",
    }


def stamp(moment=None):
    return (moment or datetime.now(timezone.utc)).strftime("%Y-%m-%dT%H:%M:%S.%fZ")


def subscription(sub_id, customer, price, status="active", scheduled=None, user=None):
    now = datetime.now(timezone.utc)

    return {
        "id": sub_id,
        "status": status,
        "customer_id": customer,
        "updated_at": stamp(),
        "current_billing_period": None if status == "canceled" else {"starts_at": stamp(now), "ends_at": stamp(now + timedelta(days=30))},
        "scheduled_change": scheduled,
        "items": [{"status": "active", "quantity": 1, "recurring": True, "price": {"id": price}}],
        "custom_data": {"user_id": user} if user else None,
    }


class FakePaddle(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def answer(self, status, data):
        body = json.dumps({"data": data, "meta": {"request_id": "req_test"}} if status < 400 else {"error": data}).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def body(self):
        return json.loads(self.rfile.read(int(self.headers.get("Content-Length") or 0)) or b"null")

    def do_GET(self):
        url = urllib.parse.urlparse(self.path)

        if url.path == "/customers":
            email = urllib.parse.parse_qs(url.query).get("email", [""])[0]
            return self.answer(200, [{"id": customer, "email": email} for customer, known in paddle["customers"].items() if known == email])

        if url.path.startswith("/prices/") and url.path.split("/")[2] in AMOUNTS:
            price = url.path.split("/")[2]
            trial = {"interval": "day", "frequency": 14} if price == "pri_studio_month" else None
            return self.answer(200, {"id": price, "unit_price": {"amount": AMOUNTS[price], "currency_code": "USD"}, "trial_period": trial})

        self.answer(404, {"type": "request_error", "code": "not_found", "detail": "nothing here"})

    def do_POST(self):
        body = self.body()
        path = self.path

        if self.headers.get("Authorization") != "Bearer pdl_sdbx_apikey_test" or self.headers.get("Paddle-Version") != "1":
            return self.answer(403, {"type": "request_error", "code": "forbidden", "detail": "bad key or version"})

        if path == "/customers":
            if body["email"] in paddle["customers"].values():
                return self.answer(409, {"type": "request_error", "code": "customer_already_exists", "detail": "exists"})

            customer = f"ctm_{next(ids):026d}"
            paddle["customers"][customer] = body["email"]
            return self.answer(201, {"id": customer, "email": body["email"]})

        if path == "/transactions":
            transaction = {"id": f"txn_{next(ids):026d}", "status": "draft", **body}
            paddle["transactions"].append(transaction)
            return self.answer(201, transaction)

        if path.startswith("/subscriptions/") and path.endswith("/cancel"):
            sub = paddle["subscriptions"][path.split("/")[2]]
            sub.update(scheduled_change={"action": "cancel", "effective_at": sub["current_billing_period"]["ends_at"], "resume_at": None}, updated_at=stamp())
            return self.answer(200, sub)

        if path.startswith("/subscriptions/") and path.endswith("/charge"):
            paddle["charges"].append({"subscription": path.split("/")[2], **body})
            return self.answer(200, paddle["subscriptions"][path.split("/")[2]])

        if path.startswith("/customers/") and path.endswith("/portal-sessions"):
            paddle["portals"].append({"customer": path.split("/")[2], **body})
            return self.answer(201, {"id": "cpls_test", "urls": {"general": {"overview": "https://customer-portal.paddle.test/overview"},
                                                                  "subscriptions": [{"id": "x", "update_subscription_payment_method": "https://customer-portal.paddle.test/card"}]}})

        self.answer(404, {"type": "request_error", "code": "not_found", "detail": "nothing here"})

    def do_PATCH(self):
        body = self.body()
        sub = paddle["subscriptions"][self.path.split("/")[2]]
        paddle["patches"].append({"subscription": sub["id"], **body})

        if body.get("on_payment_failure") == "prevent_change" and paddle.get("decline"):
            return self.answer(400, {"type": "request_error", "code": "subscription_payment_declined", "detail": "the card was declined"})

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
def send_event(event_type, data, event_id=None, secret=WEBHOOK_SECRET, when=None):
    body = json.dumps({"event_id": event_id or f"evt_{next(ids):026d}", "event_type": event_type, "occurred_at": stamp(), "notification_id": "ntf_test", "data": data})
    moment = str(int(when if when is not None else time.time()))
    signature = hmac.new(secret.encode(), f"{moment}:{body}".encode(), hashlib.sha256).hexdigest()
    request = urllib.request.Request(BASE + "/api/billing/paddle", data=body.encode(), method="POST",
                                     headers={"Content-Type": "application/json", "Paddle-Signature": f"ts={moment};h1={signature}"})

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

    # A checkout: the server makes the customer of the account, Paddle.js opens with it and the price; the webhook places the subscription by that customer
    check(billing("/checkout", {"plan": "solo", "interval": "month"})[0] == 400, "the free plan isn't sold")
    check(billing("/checkout", {"plan": "studio", "interval": "week"})[0] == 400, "nor an interval Paddle has no price for")
    status, made = billing("/checkout", {"plan": "studio", "interval": "month"})
    user_id = json.loads(call("GET", "/api/auth/me", cookie=owner)[2])["user"]["id"]
    customer = made["customerId"]
    check(status == 200 and made["priceId"] == "pri_studio_month" and made["userId"] == user_id, f"a checkout gives Paddle.js the customer and the price, got {status} {made}")
    check(paddle["customers"][customer] == "billing.owner@example.com" and not paddle["transactions"], "the customer of Paddle has the email of the account, no draft is left in Paddle")
    check(billing("/checkout", {"plan": "live", "interval": "year"})[1]["customerId"] == customer, "a second checkout keeps the customer")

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
    check(billing("/checkout", {"plan": "live", "interval": "month"})[0] == 409, "a second subscription isn't sold to the same account")
    check(call("POST", "/api/plan", {"plan": "solo"}, cookie=owner)[0] == 409, "a plan paid through Paddle doesn't change around it")

    # Up is charged at once and takes effect at once, a declined card changes nothing
    paddle["decline"] = True
    status, body = billing("/change", {"plan": "live", "interval": "month"})
    check(status == 402 and body["error"] == "payment_failed" and plan_of(owner) == "studio", f"a declined card keeps the plan, got {status} {body}")
    paddle["decline"] = False
    status, body = billing("/change", {"plan": "live", "interval": "month"})
    patch = paddle["patches"][-1]
    check(status == 200 and patch["proration_billing_mode"] == "prorated_immediately" and patch["on_payment_failure"] == "prevent_change", f"up is prorated now, got {status} {patch}")
    check(plan_of(owner) == "live" and body["subscription"]["plan"] == "live", "and the plan is there at once")

    # Down waits for the renewal: Paddle bills nothing now, the account keeps what it paid for until the period ends
    status, body = billing("/change", {"plan": "studio", "interval": "month"})
    check(status == 200 and paddle["patches"][-1]["proration_billing_mode"] == "do_not_bill", f"down bills nothing now, got {status} {paddle['patches'][-1]}")
    check(plan_of(owner) == "live" and body["subscription"]["paidPlan"] == "live" and body["subscription"]["paidUntil"], f"and keeps the plan paid for, got {body}")
    paddle["subscriptions"]["sub_owner"]["updated_at"] = stamp()
    check(send_event("subscription.updated", paddle["subscriptions"]["sub_owner"]) == 200 and plan_of(owner) == "live", "its event doesn't drop the plan early")

    late = dict(paddle["subscriptions"]["sub_owner"], updated_at=stamp(datetime.now(timezone.utc) - timedelta(days=1)), items=[{"price": {"id": "pri_studio_year"}}])
    send_event("subscription.updated", late)
    check(billing()[1]["subscription"]["interval"] == "month", "an older copy that comes late is left alone")

    # Back to the plan paid for before the period ends: no charge, nothing is held anymore
    status, body = billing("/change", {"plan": "live", "interval": "month"})
    check(paddle["patches"][-1]["proration_billing_mode"] == "do_not_bill" and body["subscription"]["paidPlan"] is None and plan_of(owner) == "live", f"going back costs nothing, got {body}")

    billing("/change", {"plan": "studio", "interval": "month"})
    main_sql("UPDATE billing_subscriptions SET paid_until = now() - interval '1 second' WHERE id = 'sub_owner'")
    wait_until(lambda: plan_of(owner) == "studio", "when the period paid for ends the account moves down")

    # A cancel waits for the end of the period and can be taken back until then
    status, body = billing("/cancel", {})
    check(status == 200 and body["subscription"]["cancelAt"] and plan_of(owner) == "studio", f"a cancel keeps the plan until the period ends, got {status} {body}")
    check(billing("/change", {"plan": "live", "interval": "month"})[0] == 409, "a plan doesn't change while a cancel waits")
    status, body = billing("/resume", {})
    check(status == 200 and body["subscription"]["cancelAt"] is None and paddle["patches"][-1] == {"subscription": "sub_owner", "scheduled_change": None}, "taking it back")

    status, body = billing("/portal", {})
    check(status == 200 and body["url"].endswith("/overview") and body["paymentUrl"].endswith("/card"), f"the portal of Paddle for the card and the invoices, got {body}")
    check(paddle["portals"][-1] == {"customer": customer, "subscription_ids": ["sub_owner"]}, "for this customer and subscription")

    # A payment that failed keeps the plan while Paddle tries again, a canceled subscription ends it
    send_event("subscription.past_due", dict(paddle["subscriptions"]["sub_owner"], status="past_due", updated_at=stamp()))
    check(plan_of(owner) == "studio" and billing()[1]["subscription"]["status"] == "past_due", "past due keeps the plan")
    check(billing("/change", {"plan": "live", "interval": "month"})[1].get("error") == "payment_overdue", "but no change is made until it is paid")
    send_event("subscription.canceled", dict(paddle["subscriptions"]["sub_owner"], status="canceled", current_billing_period=None, updated_at=stamp()))
    check(plan_of(owner) == "solo" and billing()[1]["subscription"] is None, "a canceled subscription moves the account to the free plan")
    check(billing("/change", {"plan": "live", "interval": "month"})[1].get("error") == "not_subscribed", "nothing to change anymore")

    # The use above the plan of the month that ended is charged once on the subscription
    other = new_account("billing.usage@example.com")
    game = json.loads(create_game(other, "Billed Game")[2])["game"]["id"]

    # 110 million runs last month: 10 million come with Studio, 100 million cost 0.20 dollars each
    # The use is there before the subscription, the main looks for a month to charge every two seconds
    main_sql(f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{game}', date_trunc('month', now() AT TIME ZONE 'UTC')::date - interval '1 month', 110000000)")
    usage_customer = billing("/checkout", {"plan": "studio", "interval": "month"}, cookie=other)[1]["customerId"]
    paddle["subscriptions"]["sub_usage"] = subscription("sub_usage", usage_customer, "pri_studio_month")
    send_event("subscription.created", paddle["subscriptions"]["sub_usage"])
    check(plan_of(other) == "studio", "a second account subscribes")
    ending = time.time() + 15

    while time.time() < ending and not any(charge["subscription"] == "sub_usage" for charge in paddle["charges"]):
        time.sleep(0.2)

    rows = main_sql("SELECT string_agg(to_char(month, 'YYYY-MM') || ' ' || cents || ' ' || status || ' ' || detail, ' | ') FROM usage_charges")
    check(any(charge["subscription"] == "sub_usage" for charge in paddle["charges"]), f"the use of the month that ended is charged, the charges are: {rows}")
    charge = next(charge for charge in paddle["charges"] if charge["subscription"] == "sub_usage")
    price = charge["items"][0]["price"]
    check(charge["effective_from"] == "immediately" and price["unit_price"] == {"amount": "2000", "currency_code": "USD"} and price["product_id"] == USAGE_PRODUCT,
          f"20 dollars under the product of usage, got {charge}")
    check(price["description"].startswith("Use above the Studio plan in "), f"named for its month, got {price['description']}")
    time.sleep(5)
    check(len([charge for charge in paddle["charges"] if charge["subscription"] == "sub_usage"]) == 1, "and only once")
    check(billing(cookie=other)[1]["charges"][0]["cents"] == 2000 and billing(cookie=other)[1]["charges"][0]["status"] == "charged", "the panel lists the charge")
    check(not any(charge["subscription"] == "sub_owner" for charge in paddle["charges"]), "an account without use above its plan isn't charged")
