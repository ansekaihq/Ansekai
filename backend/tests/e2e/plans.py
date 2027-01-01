"""Plans the admin made: their limits on the main and on the servers of a network, who gets one and what stands about it, and everyone unlimited."""
import hashlib
import json
import os
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
from datetime import datetime, timedelta, timezone

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

import admin_gate
import alerts
from billing import OTHER_PRICES, PlansPage, paddle, send_event, stamp, subscription
from faults import restart_main
from game_mail import Panel, form
from harness import (BASE, DATABASE, call, check, code_mails, forget_member, give_plan, mail_text, mail_to, main_sql, new_account, node_sql, start_node, stop_node)
from jams import SOLO, account, make, plan_of, start_loops, wait_for

SEEDS = ["solo", "studio", "live"]


def new_plan(plan, like="studio", **changes):
    """A plan of the admin as it stands in the database: another one with some numbers changed. The server reads it when it starts."""
    row = json.dumps({"id": plan, "name": plan.title(), "note_en": "", "note_tr": "", "featured": False, "stopped_at": None, **changes}).replace("'", "''")
    main_sql(f"INSERT INTO plans SELECT (jsonb_populate_record(p, '{row}')).* FROM plans p WHERE id = '{like}'")


def forget_plans():
    main_sql("UPDATE users SET plan = 'solo', account_revision = account_revision + 1 WHERE plan NOT IN ('solo', 'studio', 'live')")
    main_sql("DELETE FROM plan_gifts WHERE plan NOT IN ('solo', 'studio', 'live')")
    main_sql("DELETE FROM plan_history WHERE plan NOT IN ('solo', 'studio', 'live')")
    main_sql("DELETE FROM plans WHERE id NOT IN ('solo', 'studio', 'live')")


def site():
    return json.loads(call("GET", "/api/site")[2])


def own_plan(user):
    """What the panel says about the plan of an account, without its limits"""
    return {name: value for name, value in user["planInfo"].items() if name != "limits"}


def error_of(answer):
    return answer[0], json.loads(answer[2] or "{}").get("error")


def move(cookie, plan):
    return error_of(call("POST", "/api/plan", {"plan": plan}, cookie=cookie))


# What the Paddle of the tests has for the plans of these tests: a cheap one with its twins, and what can't be sold
OTHER_PRICES.update({
    "pri_indie_month": ("900", "month", "active", {"trial_period": {"interval": "week", "frequency": 1}, "product": {"name": "Indie"}}),
    "pri_indie_month_again": ("900", "month", "active"),
    "pri_indie_year": ("9000", "year", "active"),
    "pri_indie_dearer": ("1200", "month", "active"),
    "pri_indie_other": ("900", "month", "active"),
    "pri_indie_quarter": ("900", "month", "active", {"billing_cycle": {"interval": "month", "frequency": 3}}),
    "pri_indie_euro": ("900", "month", "active", {"unit_price": {"amount": "900", "currency_code": "EUR"}}),
})


@contextmanager
def own_plans(admin, path):
    """The page Plans for a test that makes plans and sells them, everything of it is gone afterwards"""
    page = PlansPage(admin, path)
    prices, trials = main_sql("SELECT prices FROM site_settings"), main_sql("SELECT trials FROM site_settings")

    try:
        yield page
    finally:
        paddle["answering"].set()
        main_sql(f"UPDATE site_settings SET prices = '{prices}', trials = '{trials}'")
        main_sql("DELETE FROM billing_subscriptions WHERE plan NOT IN ('solo', 'studio', 'live')")
        main_sql("DELETE FROM plan_requests WHERE plan NOT IN ('solo', 'studio', 'live')")
        forget_plans()
        main_sql("UPDATE plans SET stopped_at = NULL, featured = id = 'studio'")
        look_again(page)


def look_again(page):
    # A change past the server, like one of these tests by SQL, is read again when somebody decided on something else than what is there
    check(page.post("sell", {"id": "studio", "revision": "nothing"}) == (409, {"error": "plans_changed"}), "a change on an old state isn't done")


def typed_plan(plan="indie", **changes):
    """A plan as the page sends it"""
    limits = {"games": 3, "storageBytes": 10 * 10**9, "loops": 3, "tickRate": 15, "runs": 5 * 10**6, "maxFileBytes": 10**9, "cacheMemoryBytes": 10**7, "cacheDiskBytes": 2 * 10**8, "rooms": 20, "roomTickRate": 16,
              "roomRegions": 2, "includedCents": 500, "mailAccounts": 2, "mailsADay": 300, **changes.pop("limits", {})}
    return {"id": plan, "name": plan.title(), "note": {"en": "Small teams", "tr": "Küçük ekipler"}, "cents": 900, "featured": False, "limits": limits, "budgets": {"loopMs": 100, "roomMs": 1000}, **changes}


def error_word(answer):
    return answer[0], answer[1].get("error")


def test_plan_page(admin, path):
    with own_plans(admin, path) as page:
        # What the page shows
        stranger = new_account("page.stranger@example.com")
        status, body = page.get()
        check(status == 200 and set(body) == {"plans", "keys", "environment", "most", "revision"} and body["keys"] == {"sandbox": True, "production": True} and body["environment"] == "sandbox" and body["most"] == 8, f"the page, got {status} {body}")
        solo, studio, live = body["plans"]
        check(set(studio) == {"id", "name", "note", "cents", "featured", "sold", "limits", "stoppedAt", "used", "accounts", "subscriptions", "budgets", "prices", "trial"}, f"each plan, got {set(studio)}")
        check(studio["used"] and studio["stoppedAt"] is None and studio["budgets"] == {"loopMs": 200, "roomMs": 2000} and studio["trial"], f"with what only the admin sees, got {studio}")
        check(live["prices"]["production"]["year"] == {"id": "pri_live_year_live", "again": "", "cents": 299000, "currency": "USD", "trial": None} and solo["prices"] == {"sandbox": {"month": None, "year": None}, "production": {"month": None, "year": None}},
              f"and its prices, got {live['prices']}")
        check(solo["accounts"] == int(main_sql("SELECT count(*) FROM users WHERE plan = 'solo'")) > 0, "how many have it")
        check([page.get(cookie=stranger)[0], page.get("/price?environment=sandbox&interval=month&id=pri_indie_month", cookie=stranger)[0]] + [page.post(route, {"id": "studio"}, cookie=stranger)[0] for route in ("create", "change", "save", "sell", "stop", "trial", "delete")] == [404] * 9,
              "nothing for anybody else")

        # A new plan, with every word that keeps it from being one
        make_plan = lambda prices=None, **changes: page.post("create", {"plan": typed_plan(**changes), **({"prices": prices} if prices else {})})
        for word, changes in (("invalid_id", {"plan": "Indie"}), ("invalid_id", {"plan": "unlimited"}), ("invalid_name", {"name": "x"}), ("invalid_name", {"name": None}), ("invalid_note", {"note": "words"}),
                              ("invalid_note", {"note": {"en": "x" * 81, "tr": ""}}), ("invalid_cents", {"cents": 99}), ("invalid_cents", {"cents": "9"}), ("invalid_limits", {"limits": {"loops": 51}}), ("invalid_limits", {"budgets": {"loopMs": 5, "roomMs": 1000}})):
            answer = make_plan(**changes)
            check(error_word(answer) == (400, word), f"{changes} is {word}, got {answer}")
        check(make_plan(limits={"roomTickRate": 100})[1] == {"error": "invalid_limits", "field": "roomTickRate"} and error_word(page.post("create", {"plan": "indie"})) == (400, "invalid_request"), "a limit is named")
        check(error_word(make_plan(plan="studio", name="Other")) == (409, "id_taken") and error_word(make_plan(name="sTudio")) == (409, "name_taken"), "ids and names are of one plan")
        check([plan["id"] for plan in page.get()[1]["plans"]] == SEEDS, "nothing of that was kept")

        status, body = make_plan(name="  Indie+ ")
        indie = next(plan for plan in body["plans"] if plan["id"] == "indie")
        check(status == 200 and [plan["id"] for plan in body["plans"]] == ["solo", "indie", "studio", "live"] and indie["name"] == "Indie+" and indie["sold"] and not indie["used"] and indie["accounts"] == 0, f"the answer is the whole page, got {status} {indie}")
        check(indie["limits"] == typed_plan()["limits"] and indie["budgets"] == typed_plan()["budgets"] and [plan["id"] for plan in site()["plans"]] == ["solo", "indie", "studio", "live"], "with its limits, and the site has it at once")
        check(page.post("create", {"plan": typed_plan("quiet", sold=False)})[0] == 200 and page.plan("quiet")["stoppedAt"] and "quiet" not in [plan["id"] for plan in site()["plans"]], "one that isn't sold yet")

        # What a critical change was decided on: anything that moved since then stops it, and nothing is done
        seen = page.get()[1]["revision"]
        check(page.post("change", {"id": "indie", "name": "Indie", "note": {"en": "Small", "tr": "Küçük"}, "featured": True})[0] == 200 and page.get()[1]["revision"] != seen, "words need no code, and move the state")
        check(page.plan("indie")["featured"] and not page.plan("studio")["featured"] and page.plan("indie")["note"] == {"en": "Small", "tr": "Küçük"}, "one plan is put forward")
        critical = {"create": {"plan": typed_plan("other")}, "save": {"id": "indie", "limits": typed_plan(limits={"loops": 9})["limits"], "cents": 900, "prices": {"sandbox": {"month": None, "year": None}}},
                    "sell": {"id": "quiet"}, "delete": {"id": "quiet"}}
        before = page.get()[1]
        for route, change in critical.items():
            check(page.post(route, {**change, "revision": seen}) == (409, {"error": "plans_changed"}), f"{route} on an older state")
            check(page.post(route, {**change, "revision": None})[0] == 409, f"{route} without a state")
        check(page.get()[1] == before, "nothing was done")
        main_sql("UPDATE plans SET note_en = 'Past the server' WHERE id = 'indie'")
        check(error_word(page.post("sell", {"id": "quiet"})) == (409, "plans_changed") and page.plan("indie")["note"]["en"] == "Past the server", "what changed past the server shows after that")
        check(page.post("sell", {"id": "quiet"})[0] == 200, "and then it goes on")

        # Six at once on the same state: one of them is done, whatever they are
        state = page.get()[1]["revision"]
        with ThreadPoolExecutor(6) as pool:
            answers = list(pool.map(lambda number: page.post("create", {"plan": typed_plan(f"many-{number}"), "revision": state}), range(6)))
        check(sorted(status for status, _ in answers) == [200] + [409] * 5 and len(page.get()[1]["plans"]) == 6, f"one of six, got {[error_word(answer) for answer in answers]}")
        for number in range(2):
            check(page.post("create", {"plan": typed_plan(f"more-{number}")})[0] == 200, "up to eight")
        check(page.post("create", {"plan": typed_plan("ninth")}) == (409, {"error": "too_many_plans", "most": 8}), "and no more")

        # Words change at any time, the name of the free plan never
        words = lambda plan, **changes: error_word(page.post("change", {"id": plan, "name": plan.title(), "note": {"en": "", "tr": ""}, "featured": False, **changes}))
        check(words("solo", name="Free") == (400, "invalid_name") and words("indie", name="studio") == (409, "name_taken") and words("nothing") == (404, "plan_not_found") and words("indie", note="x") == (400, "invalid_note") and words("indie", featured=None) == (400, "invalid_request"), "words that can't be")

        # Limits and the price change until somebody has the plan
        limits = lambda plan="indie", **changes: page.post("save", {"id": plan, "limits": typed_plan(limits=changes.pop("limits", {}))["limits"], "cents": 1200, **changes})
        status, body = limits(limits={"loops": 4})
        indie = page.plan("indie")
        check(status == 200 and indie["limits"]["loops"] == 4 and indie["cents"] == 1200 and indie["budgets"]["loopMs"] == 100, f"nobody had it yet, got {status} {indie}")
        check(limits(budgets={"loopMs": 300, "roomMs": 500})[0] == 200 and page.plan("indie")["budgets"] == {"loopMs": 300, "roomMs": 500}, "with its budgets")
        check(error_word(limits(cents=5)) == (400, "invalid_cents") and limits(limits={"rooms": 0})[1] == {"error": "invalid_limits", "field": "rooms"} and error_word(limits(plan="nothing")) == (404, "plan_not_found") and error_word(limits(plan="studio")) == (409, "plan_used"), "in their ranges")
        owner = new_account("page.owner@example.com")
        user = account(owner)["id"]
        check(call("POST", "/api/admin/users/gift", {"userId": user, "plan": "indie", "months": 1}, cookie=admin, extra=page.head)[0] == 200 and account(owner)["plan"] == "indie", "somebody has it")
        check(error_word(limits()) == (409, "plan_used") and page.plan("indie")["used"] and page.plan("indie")["accounts"] == 1, "from now on they stay")

        # Selling, stopping and deleting. Solo is always there
        no_price = {"prices": {"sandbox": {"month": None, "year": None}}}
        check([error_word(page.post(route, {"id": "solo", **no_price})) for route in ("stop", "sell", "delete", "save")] == [(400, "invalid_id")] * 4, "the free plan stays")
        check([error_word(page.post(route, {"id": "nothing", **no_price})) for route in ("stop", "sell", "delete", "save")] == [(404, "plan_not_found")] * 4, "a plan nobody made")
        check(page.post("delete", {"id": "indie"}) == (409, {"error": "plan_sold_lately", "until": None}), "one that is sold can't go")
        status, body = page.post("stop", {"id": "indie"})
        check(status == 200 and not page.plan("indie")["sold"] and page.plan("indie")["stoppedAt"].endswith("Z") and "indie" not in [plan["id"] for plan in site()["plans"]] and account(owner)["plan"] == "indie", "stopped, whoever has it keeps it")
        check(page.post("delete", {"id": "indie"}) == (409, {"error": "plan_in_use", "accounts": 1, "names": ["page.owner@example.com"], "subscriptions": 0, "gifts": 1, "requests": 0}), f"it says who has it, got {page.post('delete', {'id': 'indie'})}")
        check(call("POST", "/api/admin/users/cancel-plan", {"userId": user}, cookie=admin, extra=page.head)[0] == 200, "nobody has it any more")
        status, body = page.post("delete", {"id": "indie"})
        check(status == 200 and "indie" not in [plan["id"] for plan in body["plans"]] and error_word(make_plan()) == (409, "id_taken"), f"gone for good, got {status}")
        check(error_word(page.post("sell", {"id": "indie"})) == (404, "plan_not_found") and make_plan(plan="indie-two", name="Indie+")[0] == 200, "its name is free again, its id isn't")


def test_plan_prices(admin, path):
    with own_plans(admin, path) as page:
        price_of = lambda plan, interval="month", environment="sandbox": page.plan(plan)["prices"][environment][interval]
        offers = lambda: json.loads(call("GET", "/api/billing/offers")[2])
        looked = lambda: [paddle["looked_up"].pop(0) for _ in list(paddle["looked_up"])]
        looked()

        # A code as the admin types it is looked up at once
        ask = lambda code, environment="sandbox": page.get(f"/price?environment={environment}&interval=month&id={code}")
        check(ask("pri_indie_month") == (200, {"id": "pri_indie_month", "name": "Indie · pri_indie_month", "cents": 900, "currency": "USD", "interval": "month", "frequency": 1, "trial": {"interval": "week", "frequency": 1}, "active": True}), f"what Paddle says of it, got {ask('pri_indie_month')}")
        check(ask("pri_studio_archived")[1]["active"] is False and ask("pri_studio_once")[1]["interval"] is None and ask("pri_indie_euro")[1]["currency"] == "EUR", "also of one that can't be sold")
        check(error_word(ask("pri_nowhere")) == (404, "price_not_found") and error_word(ask("ctm_1")) == (404, "price_not_found") and error_word(ask("pri_indie_month", "moon")) == (400, "invalid_environment"), "or that there is none")
        paddle["no_products"] = True
        check(ask("pri_indie_month")[1].get("cents") == 900, f"a key that reads no products is enough, got {ask('pri_indie_month')}")
        paddle["no_products"] = False
        looked()
        check(error_word(ask("pri_x%2F..%2F..%2Fcustomers")) == (404, "price_not_found") and looked() == [], "what is no code never becomes an address")

        # A plan with its prices in one go. When one of them is wrong there is no plan either
        codes = {"sandbox": {"month": {"id": "pri_indie_month", "again": "pri_indie_month_again"}, "year": {"id": "pri_indie_year", "again": ""}}}
        wrong = {"sandbox": {**codes["sandbox"], "year": {"id": "pri_studio_year", "again": ""}}}
        check(page.post("create", {"plan": typed_plan(), "prices": wrong}) == (409, {"error": "price_taken", "price": "pri_studio_year", "plan": "studio", "interval": "year"}) and page.plan("indie") is None, "a price of another plan")
        looked()
        check(error_word(page.post("create", {"plan": typed_plan(name="Studio"), "prices": codes})) == (409, "name_taken") and looked() == [], "Paddle isn't asked about a plan that can't be")
        status, body = page.post("create", {"plan": typed_plan(), "prices": codes})
        check(status == 200 and price_of("indie") == {"id": "pri_indie_month", "again": "pri_indie_month_again", "cents": 900, "currency": "USD", "trial": {"interval": "week", "frequency": 1}} and price_of("indie", "year")["cents"] == 9000, f"made and priced, got {status} {body}")
        check(price_of("indie", environment="production") is None and offers()["intervals"]["indie"] == ["month", "year"] and offers()["offers"]["indie"]["month"]["cents"] == 900, "and sold in the sandbox at once")
        check(sorted(looked()) == ["pri_indie_month", "pri_indie_month_again", "pri_indie_year"], "each code was asked once")

        # Only what changed is asked, and taking one away asks nothing: a Paddle that is silent holds up no change but a new code
        check(page.sell_for("indie", "pri_indie_other", "pri_indie_year")[0] == 200 and looked() == ["pri_indie_other"], "a code that stays isn't asked again")
        check(page.sell_for("indie", "pri_indie_other:pri_indie_month_again", "pri_indie_year")[0] == 200 and looked() == ["pri_indie_month_again"], "neither is one that only gets its twin")
        paddle["answering"].clear()
        started = time.time()
        check(page.sell_for("indie", "pri_indie_other:pri_indie_month_again", None)[0] == 200 and price_of("indie", "year") is None and time.time() - started < 3 and looked() == [], "one that goes away")
        with ThreadPoolExecutor(5) as pool:
            waiting = [pool.submit(ask, "pri_indie_month") for _ in range(5)]
            time.sleep(1.5)
            paddle["answering"].set()
            words = sorted(error_word(answer.result())[0] for answer in waiting)
        check(words == [200, 200, 200, 503, 503], f"three wait for Paddle, the others come back later, got {words}")
        looked()

        # Every reason against a code, each with the code it is about
        refused = {("pri_indie_quarter", None): (400, {"error": "price_not_sold", "price": "pri_indie_quarter"}), ("pri_indie_year", None): (409, {"error": "price_taken", "price": "pri_indie_year", "plan": "indie", "interval": "year"}),
                   ("pri_indie_euro", None): (400, {"error": "price_currency", "price": "pri_indie_euro", "currency": "EUR"}), ("pri_x/../../customers", None): (400, {"error": "price_not_sold", "price": "pri_x/../../customers"}),
                   ("pri_indie_month:pri_indie_month", None): (400, {"error": "price_not_same", "price": "pri_indie_month"}), ("pri_indie_month:pri_indie_dearer", None): (400, {"error": "price_not_same", "price": "pri_indie_dearer"}),
                   ("pri_indie_month:pri_studio_month_again", None): (409, {"error": "price_taken", "price": "pri_studio_month_again", "plan": "studio", "interval": "month"})}
        before = page.get()[1]
        for (month, year), answer in refused.items():
            got = page.sell_for("indie", month, year)
            check(got == answer, f"{month} is refused with {answer}, got {got}")
        check(error_word(page.post("save", {"id": "indie", "prices": {"sandbox": {"year": None}}})) == (400, "invalid_request") and error_word(page.post("save", {"id": "indie"})) == (400, "invalid_request"), "a price that was forgotten doesn't go")
        check(error_word(page.post("save", {"id": "indie", "prices": {"moon": {"month": None, "year": None}}})) == (400, "invalid_environment") and page.get()[1] == before, "and nothing changed")

        # A code belongs for good to the plan and interval it was first saved for, also when it isn't sold any more
        check(page.sell_for("indie", None, None)[0] == 200 and page.plan("indie")["prices"]["sandbox"] == {"month": None, "year": None}, "both are gone")
        for month, year in (("pri_indie_other", None), ("pri_indie_month_again", None), (None, "pri_indie_year")):
            check(error_word(page.sell_for("live", month, year)) == (409, "price_taken"), f"{month or year} never moves to another plan")
        check(page.sell_for("indie", "pri_indie_other", "pri_indie_year")[0] == 200, "back to its own it may come")

        # For real money the month costs what the plan says. In the sandbox it may differ
        check(page.sell_for("indie", "pri_indie_dearer_live", None, "production") == (409, {"error": "price_differs", "price": "pri_indie_dearer_live", "listed": 900, "paddle": 1200}), "a price the site wouldn't name")
        check(page.sell_for("indie", "pri_indie_dearer", "pri_indie_year")[0] == 200 and page.sell_for("indie", "pri_indie_month_live", "pri_indie_year_live", "production")[0] == 200, "the sandbox takes it, production the right one")
        check(page.post("save", {"id": "indie", "cents": 1200}) == (409, {"error": "price_differs", "price": "pri_indie_month_live", "listed": 1200, "paddle": 900}), "the plan can't leave its price either")

        # Both in one save, from the old code to the new one, back again, and with the code gone. Whatever is wrong in one part, nothing of the other is kept
        save = lambda cents, month, **more: page.post("save", {"id": "indie", "cents": cents, "prices": {"production": {"month": month and {"id": month, "again": ""}, "year": None}}, **more})
        now = lambda: (page.plan("indie")["cents"], (price_of("indie", environment="production") or {}).get("id"), page.plan("indie")["limits"]["loops"])
        check(save(1200, "pri_indie_dearer_live", limits=typed_plan(limits={"loops": 7})["limits"])[0] == 200 and now() == (1200, "pri_indie_dearer_live", 7), f"the price of the plan and its code move together, got {now()}")
        check(save(900, "pri_indie_month_live")[0] == 200 and now() == (900, "pri_indie_month_live", 7), f"and back to the old one, got {now()}")
        check(save(1200, "pri_indie_month_live")[1].get("error") == "price_differs" and save(900, "pri_indie_dearer_live")[1].get("error") == "price_differs" and now() == (900, "pri_indie_month_live", 7), "never apart")
        before = page.get()[1]
        check(error_word(save(1200, "pri_indie_dearer_live", limits=typed_plan(limits={"loops": 51})["limits"])) == (400, "invalid_limits") and error_word(save(1200, "pri_indie_quarter_live")) == (400, "price_not_sold") and page.get()[1] == before, "half of a save is none")
        check(save(700, None)[0] == 200 and now() == (700, None, 7) and save(1200, "pri_indie_dearer_live")[0] == 200, "without a code any price goes")
        both = {"sandbox": {"month": {"id": "pri_indie_month", "again": "pri_indie_month_again"}, "year": None}, "production": {"month": {"id": "pri_indie_month_live", "again": ""}, "year": {"id": "pri_indie_year_live", "again": ""}}}
        check(page.post("save", {"id": "indie", "cents": 900, "budgets": {"loopMs": 50, "roomMs": 700}, "prices": both})[0] == 200 and price_of("indie")["id"] == "pri_indie_month" and price_of("indie", "year", "production")["cents"] == 9000 and page.plan("indie")["budgets"] == {"loopMs": 50, "roomMs": 700}, "every part of a plan at once")
        check(page.post("save", {"id": "indie", "cents": 1200, "prices": {"production": {"month": {"id": "pri_indie_dearer_live", "again": ""}, "year": None}}})[0] == 200 and price_of("indie")["id"] == "pri_indie_month", "an environment that isn't named stays")

        # A deleted plan leaves its prices behind, a day after it was sold last
        check(page.post("stop", {"id": "indie"})[0] == 200, "stopped")
        status, body = page.post("delete", {"id": "indie"})
        left = datetime.fromisoformat(body["until"]) - datetime.now(timezone.utc)
        check(error_word((status, body)) == (409, "plan_sold_lately") and timedelta(hours=23, minutes=58) < left < timedelta(hours=24, seconds=5), f"somebody may stand in its checkout, got {status} {body}")
        main_sql("UPDATE plans SET stopped_at = now() - interval '25 hours' WHERE id = 'indie'")
        look_again(page)
        check(page.post("delete", {"id": "indie"})[0] == 200, "a day later it goes")
        kept = json.loads(main_sql("SELECT prices FROM site_settings"))
        check(all(entry["plan"] != "indie" for book in kept.values() for entry in book["sell"]) and any(entry["id"] == "pri_indie_dearer_live" and entry["cents"] == 1200 and entry["replacedAt"] for entry in kept["production"]["old"]), "its prices are old ones")
        check(page.sell_for("live", "pri_indie_dearer_live", "pri_live_year_live", "production")[1] == {"error": "price_taken", "price": "pri_indie_dearer_live", "plan": "indie", "interval": "month"}, "which no other plan ever gets")

        # Without the keys of an environment nothing can be asked there
        restart_main(ANSEKAI_PADDLE_PRODUCTION_API_KEY="")
        try:
            check(page.get()[1]["keys"] == {"sandbox": True, "production": False}, "the page says so")
            check(error_word(ask("pri_live_month_live", "production")) == (409, "payments_not_configured") and error_word(page.sell_for("live", "pri_indie_month_live", None, "production")) in ((409, "price_taken"), (409, "payments_not_configured")), "no lookups")
            check(error_word(page.sell_for("studio", "pri_studio_month_new_live", "pri_studio_year_live", "production")) == (409, "payments_not_configured"), "and no new code")
            check(page.sell_for("studio", None, "pri_studio_year_live", "production")[0] == 200, "one that goes needs none")
            check(error_of(call("POST", "/api/admin/payments", {"environment": "production"}, cookie=admin, extra=page.head)) == (409, "payments_not_configured"), "payments don't move there")
        finally:
            restart_main()


def test_plan_checkouts(admin, path):
    # Who stands in a checkout, who pays already, and what comes from Paddle while plans and prices change
    hook = lambda url: check(call("POST", "/api/admin/alerts", {"discordWebhook": url}, cookie=admin, extra={"X-Ansekai-Admin": path})[0] == 200, "where the alerts go")
    told = lambda words: sum(words in message["text"] for message in alerts.received)
    hook(f"http://127.0.0.1:{alerts.ALERTS_PORT}/discord")

    def billing(cookie, route="", body=None):
        status, _, text = call("POST" if body is not None else "GET", "/api/billing" + route, body, cookie=cookie)
        return status, json.loads(text) if text else {}

    def buyer(name, plan="indie"):
        cookie = new_account(f"checkout.{name}@example.com")
        status, made = billing(cookie, "/checkout", {"plan": plan, "interval": "month", "acceptTerms": True})
        check(status == 200, f"{name} stands in the checkout of {plan}, got {status} {made}")
        return cookie, made["customerId"], made["priceId"]

    def pay(name, customer, price):
        paddle["subscriptions"][name] = subscription(name, customer, price)
        check(send_event("subscription.created", paddle["subscriptions"][name]) == 200, f"{name} is heard")

    def change(name, **values):
        paddle["subscriptions"][name] = dict(paddle["subscriptions"][name], updated_at=stamp(), **values)
        check(send_event("subscription.updated", paddle["subscriptions"][name]) == 200, f"{name} changes")

    has = lambda cookie: account(cookie)["plan"]
    kept = lambda name, what="status || ' ' || plan || ' ' || price_id || ' ' || COALESCE(price_cents::text, '-') || ' ' || COALESCE(currency, '-')": main_sql(f"SELECT {what} FROM billing_subscriptions WHERE id = '{name}'")

    try:
        with own_plans(admin, path) as page:
            check(page.post("create", {"plan": typed_plan(), "prices": {"sandbox": {"month": {"id": "pri_indie_month", "again": "pri_indie_month_again"}}}})[0] == 200, "a plan that is sold")

            # Stopped while somebody pays: a day long that still ends well, and nobody new comes in
            early, late = buyer("early"), buyer("late")
            check(page.post("stop", {"id": "indie"})[0] == 200, "the plan is stopped")
            check(error_word(billing(early[0], "/checkout", {"plan": "indie", "interval": "month", "acceptTerms": True})) == (400, "invalid_plan") and "indie" not in billing(early[0])[1]["intervals"], "it isn't sold any more")
            pay("sub_early", early[1], early[2])
            check(has(early[0]) == "indie" and kept("sub_early") == "active indie pri_indie_month 900 USD", f"who stood there has it, got {has(early[0])} {kept('sub_early')}")
            main_sql("UPDATE plans SET stopped_at = now() - interval '25 hours' WHERE id = 'indie'")
            look_again(page)
            pay("sub_late", late[1], late[2])
            check(has(late[0]) == "solo", "a day later nobody gets it")
            wait_for(lambda: told("sub_late of customer") == 1, "but the admin hears that Paddle took the money")

            # The same with a price that was replaced, and a price that was taken away after its plan was stopped for a day gives no day more
            check(page.post("sell", {"id": "indie"})[0] == 200, "sold again")
            before, after = buyer("before"), buyer("after")
            check(page.sell_for("indie", "pri_indie_dearer", None)[0] == 200, "for another price")
            pay("sub_before", before[1], before[2])
            check(has(before[0]) == "indie" and kept("sub_before") == "active indie pri_indie_month 900 USD", "the price of the checkout holds for a day")
            main_sql("""UPDATE site_settings SET prices = jsonb_set(prices, '{sandbox,old}', (SELECT jsonb_agg(p || '{"replacedAt": 1000}') FROM jsonb_array_elements(prices->'sandbox'->'old') p))""")
            look_again(page)
            pay("sub_after", after[1], after[2])
            check(has(after[0]) == "solo", "and not longer")
            last = buyer("last")
            check(last[2] == "pri_indie_dearer" and page.post("stop", {"id": "indie"})[0] == 200, "a checkout with the new one")
            main_sql("UPDATE plans SET stopped_at = now() - interval '25 hours' WHERE id = 'indie'")
            look_again(page)
            check(page.sell_for("indie", None, None)[0] == 200, "its price goes a day after the plan")
            pay("sub_last", last[1], last[2])
            check(has(last[0]) == "solo" and page.sell_for("indie", "pri_indie_dearer", None)[0] == 200, "that starts nothing again")

            # What comes in until the month ends goes by what each one pays
            expected = lambda: json.loads(call("GET", "/api/admin/revenue", cookie=admin, extra=page.head)[2])["expected"]["renewalsCents"]
            # On the first of a long month its thirty days end in the same one
            main_sql("UPDATE billing_subscriptions SET period_ends_at = date_trunc('month', now()) + interval '1 month 2 days' WHERE id = 'sub_early'")
            already = expected()
            main_sql("UPDATE billing_subscriptions SET period_ends_at = date_trunc('month', now()) + interval '1 month' - interval '1 second' WHERE id = 'sub_early'")
            check(expected() == already + 900, f"the price of the subscription, not the one of now, got {expected()} after {already}")
            main_sql("UPDATE billing_subscriptions SET price_cents = NULL, currency = NULL WHERE id = 'sub_early'")
            check(expected() == already + 1200, "one nobody asked about yet counts with the newest price of its plan, also of a stopped one")
            main_sql("UPDATE billing_subscriptions SET price_id = NULL, checked_at = NULL WHERE id = 'sub_early'")
            wait_for(lambda: kept("sub_early", "price_id || ' ' || price_cents") == "pri_indie_month 900", "a subscription from before is asked about once")

            # Moved to a price no plan has: it is paid for, so the plan stays, and its end is heard
            change("sub_early", status="past_due", items=[{"price": {"id": "pri_somewhere", "unit_price": {"amount": "700", "currency_code": "USD"}}}])
            check(has(early[0]) == "indie" and kept("sub_early") == "past_due indie pri_somewhere 700 USD" and billing(early[0])[1]["subscription"]["cents"] == 700, f"the plan stays, got {kept('sub_early')}")
            wait_for(lambda: told("pays the price pri_somewhere") == 1, "the admin hears of it")
            change("sub_early", status="active")
            change("sub_early", status="canceled", current_billing_period=None)
            check(has(early[0]) == "solo" and kept("sub_early", "status") == "canceled", "and the end of it is taken")
            stranger = buyer("stranger", "studio")
            pay("sub_stranger", stranger[1], "pri_nobody_knows")
            wait_for(lambda: told("pri_nobody_knows is known to no plan") == 1, "a new one on such a price is told too")
            check(has(stranger[0]) == "solo" and told("pays the price pri_somewhere") == 1, "it gives nothing, and what was told once isn't told again")

            # Nothing is sold any more: whoever pays is still heard, can cancel and change the card
            payer = buyer("payer", "studio")
            pay("sub_payer", payer[1], payer[2])
            payments = lambda body: error_of(call("POST", "/api/admin/payments", body, cookie=admin, extra=page.head))
            for plan in ("studio", "live"):
                check(page.sell_for(plan, None, None)[0] == 200, f"{plan} has no price")
            check(page.plan("indie")["prices"]["sandbox"]["month"] and json.loads(call("GET", "/api/billing/offers")[2]) == {"enabled": False}, "a stopped plan with a price sells nothing")
            status, state = billing(payer[0])
            check(state["enabled"] and state["intervals"] == {} and state["subscription"]["planName"] == "Studio" and state["subscription"]["cents"] == 4900, f"payments run, got {state}")
            check(billing(payer[0], "/portal", {})[0] == 200 and billing(payer[0], "/cancel", {})[1]["subscription"]["cancelAt"], "the page of the card and a cancel work")
            change("sub_payer", status="canceled", current_billing_period=None)
            check(has(payer[0]) == "solo", "and the webhook")
            check(payments({"enabled": False}) == (200, None) and payments({"enabled": True}) == (409, "payments_not_configured"), "with nothing to sell they can't be turned on")
            check(payments({"environment": "production"}) == (200, None) and payments({"environment": "sandbox"}) == (409, "payments_not_configured"), "nor moved there")
            check(page.sell_for("studio", "pri_studio_month:pri_studio_month_again", None)[0] == 200 and payments({"environment": "sandbox"}) == (200, None) and payments({"enabled": True}) == (200, None), "one price is enough")
            main_sql("UPDATE plans SET stopped_at = now() WHERE id = 'studio'")
            look_again(page)
            check(payments({"enabled": True}) == (409, "payments_not_configured"), "as long as its plan is sold")
    finally:
        hook("")


def test_plan_import(admin, path):
    # The prices of the env file go into the database once, whatever a server had until then
    book = lambda environment="sandbox": json.loads(main_sql("SELECT prices FROM site_settings")).get(environment)
    sold = lambda environment="sandbox": {(entry["plan"], entry["interval"]): (entry["id"], entry["again"]) for entry in book(environment)["sell"]}
    keep = lambda prices: main_sql(f"UPDATE site_settings SET prices = '{json.dumps(prices)}'")
    entry = lambda plan, interval, code, again="": {"plan": plan, "interval": interval, "id": code, "again": again}
    first = {("studio", "month"): ("pri_studio_month", "pri_studio_month_again"), ("studio", "year"): ("pri_studio_year", ""), ("live", "month"): ("pri_live_month", ""), ("live", "year"): ("pri_live_year", "")}

    with own_plans(admin, path) as page:
        try:
            # Never picked anything
            keep({})
            restart_main()
            check(sold() == first and book()["imported"] is True and sold("production")[("live", "month")] == ("pri_live_month_live", ""), f"both lists are taken, got {book()}")
            wait_for(lambda: all("cents" in item for name in ("sandbox", "production") for item in book(name)["sell"]), "and Paddle tells what each costs, also where payments don't run")
            check(page.plan("studio")["prices"]["production"]["year"] == {"id": "pri_studio_year_live", "again": "", "cents": 49000, "currency": "USD", "trial": None}, "the page shows them")

            # Picked prices once and went back to the file: the list is taken, what was sold in between stays known
            keep({"sandbox": {"sell": [], "old": [{**entry("studio", "month", "pri_studio_month_new"), "replacedAt": 5}, entry("studio", "month", "pri_studio_month", "pri_studio_month_again")]}})
            restart_main()
            check(sold() == first and [item["id"] for item in book()["old"]] == ["pri_studio_month_new"] and book()["old"][0]["replacedAt"] == 5, f"with what was old, got {book()}")

            # Has prices of its own: they stay, also when the file says something else
            keep({"sandbox": {"sell": [entry("studio", "month", "pri_studio_month_new")], "old": []}})
            restart_main()
            check(sold() == {("studio", "month"): ("pri_studio_month_new", "")} and book()["imported"] is True, f"the choice of the admin stays, got {book()}")

            # Took them all away: they don't come back at the next start
            check(page.sell_for("studio", None, None)[0] == 200, "nothing is sold")
            restart_main()
            check(book()["sell"] == [] and [item["id"] for item in book()["old"]] == ["pri_studio_month_new"], f"the file has no word any more, got {book()}")

            # What can't be sold is left out, and the server starts whatever stands there. A plan somebody made is a plan, one that is gone isn't
            new_plan("indie", name="Indie", price_cents=900)
            new_plan("gone", name="Gone", price_cents=900, stopped_at="2026-12-01T00:00:00Z", deleted_at="2026-12-02T00:00:00Z")
            keep({"sandbox": {"sell": [], "old": [entry("live", "month", "pri_belongs_to_live")]}})
            line = ["studio:month:pri_studio_month", "nonsense", "studio:week:pri_a", "ghost:month:pri_b", "solo:month:pri_c", "gone:month:pri_d", "live:month:pri_studio_month", "studio:month:pri_e", "live:year:price", "live:year:pri_f:pri_f",
                    "live:year:pri_g:pri_h:pri_i", "studio:year:pri_belongs_to_live", " indie:month:pri_indie_month:pri_indie_month_again ", "", "live:year:pri_live_year"]
            restart_main(ANSEKAI_PADDLE_PRICES=",".join(line))
            check(sold() == {("studio", "month"): ("pri_studio_month", ""), ("indie", "month"): ("pri_indie_month", "pri_indie_month_again"), ("live", "year"): ("pri_live_year", "")}, f"the three good ones, got {book()}")

            # Without limits for everybody the plans have their prices all the same
            keep({})
            main_sql("UPDATE site_settings SET unlimited = true")
            restart_main()
            check(sold() == first, f"taken as well, got {book()}")

            # Nothing in the file is nothing to take, a list that is written there later still is
            keep({})
            restart_main(ANSEKAI_PADDLE_PRICES="", ANSEKAI_PADDLE_PRODUCTION_PRICES="")
            check(json.loads(main_sql("SELECT prices FROM site_settings")) == {} and json.loads(call("GET", "/api/billing/offers")[2]) == {"enabled": False}, "no prices, no payments")
        finally:
            main_sql("UPDATE site_settings SET unlimited = false")
            restart_main()


def test_plan_gate():
    # With the second step on: each critical change of a plan waits for its code, and its mail says what it does, down to the last code
    with admin_gate.gated_server() as admin:
        before = len(code_mails(admin.address, "admin_done"))
        admin.unlock()
        wait_for(lambda: all(price["cents"] for plan in admin.get("plans")[1]["plans"][1:] for prices in plan["prices"].values() for price in prices.values()), "the prices of the env file have their amounts")
        state = lambda: admin.get("plans")[1]["revision"]
        words = lambda route, body: admin.post("plans/" + route, {"revision": state(), **body})
        typed = lambda month, year=None: {"month": month and {"id": month, "again": ""}, "year": year and {"id": year, "again": ""}}
        new = {"plan": typed_plan(name='Indie "+"'), "prices": {"sandbox": {"month": {"id": "pri_indie_month", "again": "pri_indie_month_again"}, "year": None}, "production": typed("pri_indie_month_live", "pri_indie_year_live")}}
        status, asked = words("create", new)
        limits = "Games 3, Cloud saves 10 GB, Largest file 1 GB, Cache in memory 10 MB, Cache on disk 200 MB, Loops 3, Ticks of loops 15, Code time of loops 100 ms, Rooms 20, Ticks of rooms 16, Code time of rooms 1000 ms, Regions of rooms 2, Plugin runs a month 5,000,000, Use included $5, Mail accounts 2, Mails a day 300"
        check(status == 403 and asked["words"] == ["Make the plan \"Indie '+'\" for $9 a month", 'Its short name is "indie", that stays', "It is sold right away", limits,
                                                   'A month, in the sandbox of Paddle: pri_indie_month "Indie · pri_indie_month", $9, 1 week free, without the trial pri_indie_month_again',
                                                   'A month, for real money: pri_indie_month_live "Indie · pri_indie_month_live", $9, 1 week free',
                                                   'A year, for real money: pri_indie_year_live "Live · pri_indie_year_live", $90'], f"all of it stands there, got {status} {asked}")
        check([plan["id"] for plan in admin.get("plans")[1]["plans"]] == SEEDS, "and nothing was made")

        # What Paddle or this server refuses is known before a code is used up
        bad = {**new, "revision": state(), "prices": {"production": typed("pri_indie_dearer_live")}}
        check(admin.post("confirm", {"path": "/api/admin/plans/create", "body": bad, **admin.proof()}) == (409, {"error": "price_differs", "price": "pri_indie_dearer_live", "listed": 900, "paddle": 1200}), "no mail for what can't be")
        check(admin.post("confirm", {"path": "/api/admin/plans/create", "body": {**new, "revision": "old"}, **admin.proof()}) == (409, {"error": "plans_changed"}), "nor for an older state")

        # The state moves while the mail is on its way: the right code doesn't do what nobody looked at
        body = {**new, "revision": state()}
        asked, code, mail = admin.ask("plans/create", body)
        check(mail["subject"] == "Ansekai admin: make the plan \"Indie '+'\" for $9 a month" and "pri_indie_year_live" in mail_text(mail), f"the mail says it, got {mail['subject']}")
        check(admin.post("plans/change", {"id": "live", "name": "Live", "note": {"en": "Large", "tr": "Büyük"}, "featured": False})[0] == 200, "another tab changes words, that needs no code")
        check(admin.post("plans/create", body, confirm=f"{asked['ticket']}.{code}") == (409, {"error": "plans_changed"}), "so it isn't made")
        check(admin.do("plans/create", {**new, "revision": state()})[0] == 200 and admin.get("plans")[1]["plans"][1]["prices"]["production"]["month"]["cents"] == 900, "looked at again it is")

        # A code of Paddle: before and after, and a code for one never opens another
        change = lambda month: {"id": "indie", "prices": {"sandbox": typed(month)}}
        status, asked = words("save", change("pri_indie_dearer"))
        check(status == 403 and asked["words"] == ["Change the prices of the plan \"Indie '+'\" in the sandbox of Paddle", "A month, until now: pri_indie_month, $9, 1 week free, without the trial pri_indie_month_again",
                                                   'A month, from now on: pri_indie_dearer "Live · pri_indie_dearer", $12', "Whoever pays the price until now keeps it", "The plan says $9 a month, Paddle takes $12 for this price"], f"both prices, got {status} {asked}")
        status, asked = words("save", {"id": "studio", "prices": {"production": typed(None, "pri_studio_year_live")}})
        check(asked["words"] == ['Change the prices of the plan "Studio" for real money', "A month, until now: pri_studio_month_live, $49, 14 days free", "A month, from now on: no price, nobody can buy it", "Whoever pays the price until now keeps it"], f"one that goes, got {asked}")
        body = {"revision": state(), **change("pri_indie_dearer")}
        asked, code, _ = admin.ask("plans/save", body)
        check(admin.post("plans/save", {**body, **change("pri_indie_other")}, confirm=f"{asked['ticket']}.{code}") == (409, {"error": "confirm_changed"}), "another code than the one in the mail")
        check(admin.post("plans/save", body, confirm=f"{asked['ticket']}.{code}")[0] == 200, "the right one")

        # Limits, stopping, selling and the end
        status, asked = words("save", {"id": "indie", "limits": typed_plan(limits={"loops": 5, "games": None})["limits"], "cents": 900})
        check(asked["words"] == ["Change the limits of the plan \"Indie '+'\"", "Games: 3 until now, no limit from now on", "Loops: 3 until now, 5 from now on"], f"what changes, got {asked}")

        # The price of the plan, a limit and the codes of both environments in one save: one confirmation, and its mail names every one of them
        whole = {"id": "indie", "cents": 1200, "budgets": {"loopMs": 150, "roomMs": 1000}, "prices": {"sandbox": typed("pri_indie_other"), "production": typed("pri_indie_dearer_live")}, "revision": state()}
        asked, code, mail = admin.ask("plans/save", whole)
        check(asked["words"] == ["Change the plan \"Indie '+'\" and what it is sold for", "Price a month: $9 until now, $12 from now on", "Code time of loops: 100 ms until now, 150 ms from now on",
                                 "A month, in the sandbox of Paddle, until now: pri_indie_dearer, $12", 'A month, in the sandbox of Paddle, from now on: pri_indie_other "Live · pri_indie_other", $9',
                                 "A month, for real money, until now: pri_indie_month_live, $9, 1 week free", 'A month, for real money, from now on: pri_indie_dearer_live "Live · pri_indie_dearer_live", $12',
                                 "A year, for real money, until now: pri_indie_year_live, $90", "A year, for real money, from now on: no price, nobody can buy it",
                                 "Whoever pays the price until now keeps it", "The plan says $12 a month, Paddle takes $9 for this price"], f"everything that changes, got {asked['words']}")
        check(all(line in mail_text(mail) for line in asked["words"][1:4]), f"also in the mail, got {mail_text(mail)}")
        status, page = admin.post("plans/save", whole, confirm=f"{asked['ticket']}.{code}")
        check(status == 200 and page["plans"][1]["cents"] == 1200 and page["plans"][1]["prices"]["production"]["month"]["id"] == "pri_indie_dearer_live", f"done with one code, got {status} {page}")
        check(admin.post("plans/stop", {"id": "indie"})[0] == 200 and admin.post("plans/trial", {"id": "indie", "on": False})[0] == 200, "stopping and the trial need no code")
        status, asked = words("sell", {"id": "indie"})
        check(asked["words"] == ["Sell the plan \"Indie '+'\" for $12 a month", "A month, in the sandbox of Paddle: pri_indie_other, $9"], f"for what it is sold, got {asked}")
        check(error_word(words("delete", {"id": "indie"})) == (409, "plan_sold_lately"), "too early to delete it")
        node_sql("UPDATE plans SET stopped_at = now() - interval '2 days' WHERE id = 'indie'")
        words("delete", {"id": "indie"})
        site_of = {"public": True, "landing": False, "signIn": True, "signUp": True, "language": "tr"}
        check(admin.post("settings", site_of)[0] == 200, "the site speaks Turkish")
        status, asked = words("delete", {"id": "indie"})
        check(asked["words"][:2] == ["\"Indie '+'\" planını kalıcı olarak sil", 'Geri getirilemez ve "indie" kısa kodunu başka hiçbir plan alamaz'] and "Aylık, gerçek parayla: pri_indie_dearer_live, 12 $" in asked["words"], f"for good, got {asked}")
        check(admin.do("plans/delete", {"id": "indie", "revision": state()})[0] == 200 and [plan["id"] for plan in admin.get("plans")[1]["plans"]] == SEEDS, "deleted")
        subjects = lambda: [mail["subject"] for mail in code_mails(admin.address, "admin_done")]
        wait_for(lambda: "Admin tarafında yapıldı: \"Indie '+'\" planını kalıcı olarak sil" in subjects(), f"every admin hears of it, got {subjects()}")
        check(len(subjects()) == before + 4 and not code_mails(admin.address, "payments_changed"), f"in one mail for each change, got {subjects()}")


def test_plan_store(admin, path):
    # Making, changing, stopping and deleting plans, on the database of this run while its server works: the program of the unit tests does it
    tool = os.path.join(os.path.dirname(os.path.abspath(sys.argv[1])), "tests", "plan_store_test")

    if not os.path.exists(tool):
        print("skipped the plan store: tests/plan_store_test isn't built")
        return

    done = subprocess.run([tool, f"postgresql://postgres@localhost:5432/{DATABASE}"], capture_output=True, text=True, timeout=120)
    check(done.returncode == 0, f"the plans are kept as they should, got {done.returncode} {done.stderr[-600:]}")
    check(main_sql("SELECT string_agg(id, ' ' ORDER BY price_cents) FROM plans") == "solo studio live", "and it left nothing behind")


def test_plans(admin, path):
    head = {"X-Ansekai-Admin": path}
    state = lambda: json.loads(call("GET", "/api/admin/state", cookie=admin, extra=head)[2])
    gift = lambda user, plan, cookie=admin: call("POST", "/api/admin/users/gift", {"userId": user, "plan": plan, "months": 1}, cookie=cookie, extra=head)

    # The plans of a new server, as every page reads them
    solo, studio, live = site()["plans"]
    check([solo["id"], studio["id"], live["id"]] == SEEDS and solo["note"] == {"en": "For your first game", "tr": "İlk oyunun için"} and studio["note"] == {"en": "", "tr": ""}, f"by price, got {site()['plans']}")
    check(solo == {"id": "solo", "name": "Solo", "note": solo["note"], "cents": 0, "featured": False, "sold": True,
                   "limits": {"games": 1, "storageBytes": 10**9, "loops": 1, "tickRate": 5, "runs": 10**6, "maxFileBytes": 5 * 10**7, "cacheMemoryBytes": 10**6, "cacheDiskBytes": 5 * 10**7, "rooms": 5,
                              "roomTickRate": 8, "roomRegions": 1, "includedCents": 200, "mailAccounts": 1, "mailsADay": 0}}, f"with every limit, got {solo}")
    check(live["limits"]["games"] is None and live["limits"]["mailAccounts"] is None and live["cents"] == 29900 and studio["featured"] and not live["featured"], f"null is no limit, got {live}")
    check(state()["plans"] == site()["plans"], "the admin has the same")

    # One that is sold and one that isn't, the server reads them when it starts
    before = [new_account("plans.before@example.com"), new_account("plans.gifted@example.com")]
    check(give_plan(before[0], "live") == 200, "a customer of Live")
    new_plan("indie", name="Indie+", price_cents=900, games=3, storage_bytes=10 * 10**9, loops=3, loop_ticks=15, room_ticks=16, rooms=20, cache_disk_bytes=2 * 10**8, runs=5 * 10**6, included_cents=200,
             mail_accounts=2, mails_a_day=300, note_en="Small teams", note_tr="Küçük ekipler")
    new_plan("partner", name="Partner", price_cents=4000, loops=50, stopped_at="2026-12-01T00:00:00Z")

    try:
        restart_main()
        plans = {plan["id"]: plan for plan in state()["plans"]}
        check([plan["id"] for plan in site()["plans"]] == ["solo", "indie", "studio", "live"] and list(plans) == ["solo", "indie", "partner", "studio", "live"], f"the site has what is sold, the admin all of them, got {list(plans)}")
        check(plans["indie"]["name"] == "Indie+" and plans["indie"]["note"]["tr"] == "Küçük ekipler" and plans["indie"]["limits"]["loops"] == 3 and plans["indie"]["sold"] and not plans["partner"]["sold"], "as they were made")
        check(account(before[0])["plan"] == "live" and own_plan(account(before[0])) == {"id": "live", "name": "Live", "cents": 29900, "dearer": False}, "who has the best plan is offered none")

        # An account without a plan can't help itself to one, not to one that isn't sold and not to a dearer one
        owner = new_account("plans.owner@example.com")
        me = account(owner)
        check(own_plan(me) == {"id": "solo", "name": "Solo", "cents": 0, "dearer": True} and me["planInfo"]["limits"] == site()["plans"][0]["limits"], f"its own plan, got {me['planInfo']}")
        check(move(owner, "partner") == (400, "invalid_plan") and move(owner, "indie") == (402, "payment_required") and move(owner, "nothing") == (400, "invalid_plan") and move(owner, "unlimited") == (400, "invalid_plan"), "no plan for free")
        check(move(before[0], "partner") == (400, "invalid_plan"), "neither can who has a dearer one")

        # The admin gives it, and its limits hold everywhere
        status, _, text = gift(me["id"], "indie")
        check(status == 200 and json.loads(text)["user"]["plan"] == "indie", f"the admin gives the new plan, got {status} {text}")
        told = mail_to("plans.owner@example.com", "plan_changed")
        check(told and "Indie+" in mail_text(told), "the mail calls it by its name")
        me = account(owner)
        check(me["plan"] == "indie" and own_plan(me) == {"id": "indie", "name": "Indie+", "cents": 900, "dearer": True} and me["gameLimit"] == 3, f"the panel knows it, got {me['planInfo']} {me['gameLimit']}")
        games = [make(owner, f"Indie {index}") for index in range(4)]
        check([status for status, _ in games] == [201, 201, 201, 403], f"three games, got {games}")
        game = games[0][1]
        check(plan_of(owner, game) == (3, 15, 16, 20), f"loops, ticks and rooms, got {plan_of(owner, game)}")
        check(start_loops(owner, game, 4, rate=15) == [200, 200, 200, 403], "three loops at once")
        check(call("POST", "/api/game/loops/create", {"gameId": game, "name": "fast", "tickRate": 16, "source": ""}, cookie=owner)[0] == 400, "no faster than the plan")
        usage = json.loads(call("GET", f"/api/game/usage?id={game}", cookie=owner)[2])
        check(usage["storage"]["accountLimit"] == 10 * 10**9 and usage["storage"]["plan"] == "indie" and usage["bill"]["planDollars"] == 9 and usage["plugins"]["includedRuns"] == 5 * 10**6, f"its cloud saves and its price, got {usage['storage']} {usage['bill']}")
        cache = json.loads(call("GET", f"/api/game/cache?id={game}", cookie=owner)[2])
        check(cache["diskLimit"] == 2 * 10**8 and call("POST", "/api/game/cache/settings", {"gameId": game, "maxDisk": 2 * 10**8 + 1}, cookie=owner)[0] == 400, f"and its cache, got {cache}")

        # A gift of the plan that isn't sold, below the one the account has and above it
        partner = account(before[1])["id"]
        check(gift(partner, "partner")[0] == 200 and account(before[1])["plan"] == "partner" and gift(partner, "indie")[0] == 409 and gift(partner, "studio")[0] == 200 and account(before[1])["plan"] == "studio", "the dearest one counts")
        check(gift(partner, "partner")[0] == 200 and account(before[1])["plan"] == "studio", "one that runs gets longer behind it")
        check(move(before[1], "partner") == (400, "invalid_plan") and move(before[1], "indie") == (200, None) and account(before[1])["plan"] == "indie", "down to one that is sold")

        # Asking for one: only for what is sold, and the admin may give another one
        check(call("POST", "/api/admin/payments", {"requests": True}, cookie=admin, extra=head)[0] == 200, "the form is open")
        asker = new_account("plans.asker@example.com")
        ask = lambda plan: call("POST", "/api/plan-requests", {"kind": "individual", "name": "Ada", "plan": plan, "purpose": "A game"}, cookie=asker)
        decide = lambda request, **more: call("POST", "/api/admin/plan-requests/decide", {"id": request, "decision": "approve", "months": 1, **more}, cookie=admin, extra=head)
        check(error_of(ask("partner")) == (400, "invalid_plan") and error_of(ask("nothing")) == (400, "invalid_plan"), "nobody asks for what isn't sold")
        status, _, text = ask("indie")
        check(status == 201, f"one that is sold, got {status} {text}")
        request = json.loads(text)["request"]["id"]
        reader = main_sql("SELECT email FROM users WHERE is_admin AND email IS NOT NULL LIMIT 1")  # The setup asks for none, a run of this test alone has nobody who reads mails
        wait_for(lambda: not reader or any("Indie+" in mail_text(mail) for mail in code_mails(reader, "plan_requested")), "the admin reads its name")
        check(error_of(decide(request, plan="nothing")) == (400, "invalid_gift") and decide(request, plan="partner")[0] == 200 and account(asker)["planInfo"]["name"] == "Partner", "the admin gives the other one")
        check("partner" not in [plan["id"] for plan in site()["plans"]] and account(asker)["planInfo"]["limits"] == next(plan for plan in state()["plans"] if plan["id"] == "partner")["limits"], "its limits come with the account, no list has them for a plan nobody can buy")
        check(call("POST", "/api/admin/payments", {"requests": False}, cookie=admin, extra=head)[0] == 200, "closed again")

        # Two addresses of its own: with three from a larger plan the page marks the last one, and no mail leaves from it
        writer = Panel("plans.mails@example.com", "studio")
        for name in ("a", "b", "c"):
            writer.save(address=f"{name}@indie.example.com")
        main_sql(f"UPDATE game_mail_accounts SET tested_at = now(), password = 'x' WHERE game_id = '{writer.game}'")
        check(give_plan(writer.cookie, "indie") == 200 and writer.page()["most"] == 2 and [item["overPlan"] for item in writer.page()["accounts"]] == [False, False, True], "two addresses")
        check(writer.post("save", form("d@indie.example.com"))[1]["error"] == "too_many_accounts", "no more")
        main_sql(f"INSERT INTO game_mails (game_id, account_id, type, priority, token, expires_at) SELECT game_id, id, 'custom', 1, 'plans', now() + interval '1 day' FROM game_mail_accounts WHERE game_id = '{writer.game}'")
        taken = lambda: main_sql(f"SELECT string_agg(left(address, 1), '' ORDER BY address) FROM game_mail_accounts WHERE game_id = '{writer.game}' AND last_stage = 'password'")
        wait_for(lambda: taken() == "ab", f"the sender takes the two, got {taken()}")
        time.sleep(2)
        check(taken() == "ab" and give_plan(writer.cookie, "studio") == 200, "and not the third")
        wait_for(lambda: taken() == "abc", "Studio has room for it")
        main_sql("DELETE FROM game_mails WHERE token = 'plans'")

        # A plan that is in no table: the limits of Solo, and nothing that runs is stopped for it
        check(give_plan(owner, "ghost") == 200 and account(owner)["plan"] == "solo" and plan_of(owner, game) == SOLO, "an unknown plan is no reason to fall over")
        running = f"SELECT count(*) FROM loops WHERE game_id = '{game}' AND running"
        check(main_sql(running) == "3" and move(owner, "solo") == (409, "too_many_games") and give_plan(owner, "indie") == 200 and plan_of(owner, game) == (3, 15, 16, 20), "it is there again once that is repaired")

        # Without limits every account has the unlimited plan, and the table stays what it is
        settings = {"public": True, "landing": True, "signIn": True, "signUp": True, "language": "en"}
        check(call("POST", "/api/admin/settings", {**settings, "unlimited": True}, cookie=admin, extra=head)[0] == 200, "everyone unlimited")
        me = account(owner)
        check(me["plan"] == "unlimited" and own_plan(me) == {"id": "unlimited", "name": "Unlimited", "cents": 0, "dearer": False} and me["gameLimit"] is None and plan_of(owner, game) == (100, 60, 128, 10000), f"no limit, got {me['planInfo']}")
        check([plan["id"] for plan in state()["plans"]] == ["solo", "indie", "partner", "studio", "live"] and state()["plans"][1] == plans["indie"] and gift(partner, "live")[0] == 200, "the admin still sees and gives the plans")
        check(call("POST", "/api/admin/settings", {**settings, "unlimited": False}, cookie=admin, extra=head)[0] == 200 and plan_of(owner, game) == (3, 15, 16, 20) and account(before[1])["plan"] == "live", "and they are back")
    finally:
        forget_plans()
        restart_main()

    check([plan["id"] for plan in site()["plans"]] == SEEDS, "the three are left")


def open_there(cookie, name):
    """A game on the server in Europe, which the main may have heard of only a moment ago."""
    ending = time.time() + 30

    while (made := make(cookie, name, region="Europe"))[0] in (400, 503) and time.time() < ending:
        time.sleep(0.5)

    return made


def test_plans_nodes(admin, path):
    # A server of the network hears a plan with the account that has it, before anything of the account is kept
    head = {"X-Ansekai-Admin": path}
    settings = {"public": True, "landing": True, "signIn": True, "signUp": True, "language": "en"}
    new_plan("indie", name="Indie+", price_cents=900, games=3, storage_bytes=10 * 10**9, loops=3, loop_ticks=15, room_ticks=16, rooms=20, mails_a_day=300)
    new_plan("far", name="Far", price_cents=1900, loops=4, loop_ticks=10, room_ticks=64, rooms=7, stopped_at="2026-12-01T00:00:00Z")
    restart_main()
    node, url = start_node(0)
    code = forget_member(admin, path, url)
    status, _, text = call("POST", "/api/setup", {"role": "node", "code": code, "name": url, "language": "en", "region": "Europe"}, base=url)
    check(status == 201, f"a node joins, got {status} {text}")

    try:
        owner = new_account("plans.far@example.com")
        user = account(owner)["id"]
        check(give_plan(owner, "indie") == 200 and node_sql("SELECT count(*) FROM plans") == "3", "the node has the three every server has")
        status, game = open_there(owner, "Far Indie")
        check(status == 201 and node_sql(f"SELECT plan FROM users WHERE id = '{user}'") == "indie", f"a game there, with the plan of its owner, got {status} {game}")
        numbers = "SELECT price_cents || ' ' || games || ' ' || loops || ' ' || loop_ticks || ' ' || loop_budget_ms || ' ' || storage_bytes || ' ' || rooms || ' ' || mails_a_day FROM plans WHERE id = "
        check(node_sql(numbers + "'indie'") == main_sql(numbers + "'indie'") == "900 3 3 15 200 10000000000 20 300", f"the same numbers on both, got {node_sql(numbers + chr(39) + 'indie' + chr(39))}")
        check(plan_of(owner, game) == (3, 15, 16, 20) and start_loops(owner, game, 4, rate=15) == [200, 200, 200, 403], "its limits hold there")
        delivered = lambda of: main_sql(f"SELECT d.revision = u.account_revision FROM users u JOIN account_deliveries d ON d.user_id = u.id WHERE u.id = '{of}' AND d.home = '{url}'")
        wait_for(lambda: delivered(user) == "t", "the node says that it took the plan, so nobody sends it again")

        # Another plan reaches it with the account, and one it had before is still there
        gift = lambda plan: call("POST", "/api/admin/users/gift", {"userId": user, "plan": plan, "months": 1}, cookie=admin, extra=head)[0]
        check(gift("far") == 200 and plan_of(owner, game) == (4, 10, 64, 7) and node_sql("SELECT string_agg(id, ' ' ORDER BY price_cents) FROM plans") == "solo indie far studio live", f"a dearer one, got {plan_of(owner, game)}")
        check(node_sql(f"SELECT max(tick_rate) FROM loops WHERE game_id = '{game}'") == "10", "its loops tick as fast as that plan lets them")

        # A plan that is in no table is a mistake on the main: the node refuses it and goes on with what it has. The job that delivers accounts looks every ten seconds
        check(give_plan(owner, "ghost") == 200, "a plan nobody knows")
        time.sleep(11)
        check(node_sql(f"SELECT plan FROM users WHERE id = '{user}'") == "far" and node_sql(f"SELECT count(*) FROM loops WHERE game_id = '{game}' AND running") == "3" and delivered(user) != "t", "nothing stops there")
        check(give_plan(owner, "far") == 200, "repaired")

        # Without limits nobody has any there either: the node only hears it from the main
        check(call("POST", "/api/admin/settings", {**settings, "unlimited": True}, cookie=admin, extra=head)[0] == 200, "everyone unlimited")
        wait_for(lambda: node_sql(f"SELECT plan FROM users WHERE id = '{user}'") == "unlimited", "the node hears it", 30)
        check(plan_of(owner, game) == (100, 60, 128, 10000), f"no limit there, got {plan_of(owner, game)}")
        free = new_account("plans.free@example.com")
        opened = [open_there(free, f"Free {index}") for index in range(2)]
        check([status for status, _ in opened] == [201, 201] and start_loops(free, opened[0][1], 3, rate=60) == [200] * 3, f"games of a new account open there, more than Solo has, got {opened}")
        wait_for(lambda: delivered(user) == "t", "and it is delivered")
        check(call("POST", "/api/admin/settings", {**settings, "unlimited": False}, cookie=admin, extra=head)[0] == 200, "limits again")
        wait_for(lambda: node_sql(f"SELECT plan FROM users WHERE id = '{user}'") == "far" and plan_of(owner, game) == (4, 10, 64, 7), "the plan is back there", 30)
        wait_for(lambda: node_sql(f"SELECT count(*) FROM loops WHERE game_id = '{opened[0][1]}' AND running") == "1", "a loop of Solo is left of three", 30)

        # What the node takes, with a ticket like the main signs it. A plan it can't hold or doesn't know changes nothing of the account
        key = Ed25519PrivateKey.from_private_bytes(bytes.fromhex(main_sql("SELECT ticket_private FROM site_settings"))[:32])

        def tell(**changes):
            text = f"t3.user.{user}.-.{hashlib.sha256(url.encode()).hexdigest()[:16]}.{int(time.time()) + 60}"
            body = {"id": user, "email": "plans.far@example.com", "displayName": "Far", "plan": "live", "planId": "team", "planLimits": team, "status": "active", **changes}
            body = {name: value for name, value in body.items() if value is not None}
            status, _, answer = call("POST", "/api/network/users", body, extra={"X-Ansekai-Ticket": f"{text}.{key.sign(text.encode()).hex()}"}, base=url)
            return status, json.loads(answer or "{}"), node_sql(f"SELECT plan FROM users WHERE id = '{user}'")

        limits = {**site()["plans"][-1]["limits"], "loops": 6}
        team = {"id": "team", "name": "Team", "cents": 2900, "limits": limits, "budgets": {"loopMs": 300, "roomMs": 1000}}
        check(tell(planLimits=None) == (409, {"error": "unknown_plan"}, "far"), "a plan without its limits isn't known")
        wrong = [{**team, "limits": {**limits, "loops": 51}}, {**team, "budgets": {}}, {**team, "cents": 0}, {**team, "id": "other"}, "team"]
        check([tell(planLimits=plan)[::2] for plan in wrong] == [(409, "far")] * 5 and node_sql("SELECT count(*) FROM plans WHERE id = 'team'") == "0", "nor one with numbers it can't hold, or another plan")
        check(tell() == (200, {"jamGames": True, "mail": True, "plans": True}, "team") and plan_of(owner, game)[0] == 6, "one that is right is kept with the account")
        check(tell(planId=None, planLimits=None) == (200, {"jamGames": True, "mail": True, "plans": True}, "live"), "a main of an older build says one of the three")

        # A node that starts again has the plans in its own database
        main_sql(f"UPDATE users SET account_revision = account_revision + 1 WHERE id = '{user}'")
        wait_for(lambda: node_sql(f"SELECT plan FROM users WHERE id = '{user}'") == "far", "the main has the last word", 30)
    finally:
        stop_node(node)
        call("POST", "/api/admin/settings", {**settings, "unlimited": False}, cookie=admin, extra=head)
        main_sql(f"UPDATE games SET deleted_at = now(), home_stopped = true WHERE home = '{url}' AND deleted_at IS NULL")
        call("POST", "/api/admin/network/remove", {"name": url, "forget": True}, cookie=admin, extra=head)
        forget_plans()
        restart_main()


def test_plans_older_node(admin, path):
    # A server of a release before the table of plans, which knows three and refuses every other: E2E_OLDER_NODE is its binary
    binary = os.environ.get("E2E_OLDER_NODE")

    if not binary:
        print("skipped plans on a node of an older release: no E2E_OLDER_NODE")
        return
    if os.path.exists(f"{os.environ['E2E_OLDER_NODE_DIR']}/migrations/211_plans.sql"):
        print("skipped plans on a node of an older release: the one of E2E_OLDER_NODE knows them")
        return

    head = {"X-Ansekai-Admin": path}
    settings = {"public": True, "landing": True, "signIn": True, "signUp": True, "language": "en"}
    new_plan("indie", name="Indie+", price_cents=900, games=3, loops=3, loop_ticks=15)
    restart_main()
    before = os.environ.get("E2E_NODE_BINARY")
    os.environ["E2E_NODE_BINARY"] = binary

    try:
        node, url = start_node(0)
    finally:
        os.environ.pop("E2E_NODE_BINARY") if before is None else os.environ.update(E2E_NODE_BINARY=before)

    try:
        code = forget_member(admin, path, url)
        status, _, text = call("POST", "/api/setup", {"role": "node", "code": code, "name": url, "language": "en", "region": "Europe"}, base=url)
        check(status == 201, f"an older node joins, got {status} {text}")
        there = lambda user: node_sql(f"SELECT plan FROM users WHERE id = '{user}'")
        delivered = lambda user: main_sql(f"SELECT count(*) FROM users u JOIN account_deliveries d ON d.user_id = u.id WHERE u.id = '{user}' AND d.home = '{url}' AND d.revision = u.account_revision")
        owner, plain = new_account("plans.older@example.com"), new_account("plans.plain@example.com")
        user, other = account(owner)["id"], account(plain)["id"]
        check(give_plan(owner, "indie") == 200 and give_plan(plain, "studio") == 200, "a plan of the admin and one of the build")

        # It gets the largest plan it knows: too much for a while, and nothing is stopped or dropped there
        status, game = open_there(owner, "Older Indie")
        check(status == 201 and there(user) == "live" and start_loops(owner, game, 4) == [200] * 4, f"a game opens on it, got {status} {game} {there(user)}")
        check(open_there(plain, "Older Studio")[0] == 201 and there(other) == "studio", "a plan it knows is that plan")
        wait_for(lambda: delivered(other) == "1", "which counts as taken")
        check(delivered(user) == "0", "the other one goes there again until the node is updated")

        # Until now no game opened on a node of a server without limits
        check(call("POST", "/api/admin/settings", {**settings, "unlimited": True}, cookie=admin, extra=head)[0] == 200, "everyone unlimited")
        free = new_account("plans.older.free@example.com")
        check([open_there(free, f"Older Free {index}")[0] for index in range(2)] == [201, 201] and there(account(free)["id"]) == "live", "games open there")
    finally:
        stop_node(node)
        call("POST", "/api/admin/settings", {**settings, "unlimited": False}, cookie=admin, extra=head)
        main_sql(f"UPDATE games SET deleted_at = now(), home_stopped = true WHERE home = '{url}' AND deleted_at IS NULL")
        call("POST", "/api/admin/network/remove", {"name": url, "forget": True}, cookie=admin, extra=head)
        forget_plans()
        restart_main()
