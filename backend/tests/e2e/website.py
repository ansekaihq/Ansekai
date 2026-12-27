"""The site: setup, the admin side, the docs and pre-registration."""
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


def test_setup():
    # The server is set up first, like a real one before any developer or game reaches it: until then it answers only this machine
    remote = {"X-Ansekai-Client": "203.0.113.7"}  # What the frontend says when a visitor came from the internet

    def site(extra=None):
        status, _, text = call("GET", "/api/site", extra=extra)
        return status, json.loads(text) if text else {}

    status, body = site()
    check(status == 200 and body["setup"] is False and body["local"] is True, "a new server waits for its setup")
    check(site(remote)[1] == {"setup": False, "local": False, "public": False}, "the internet only learns that the site is closed")
    check(call("POST", "/api/players/register", {"email": "a@b.co", "password": "a good password"}, extra={**remote, "X-Ansekai-Key": "x"})[0] == 404, "not even the API of games")
    check(site({"X-Ansekai-Client": "127.0.0.1"})[1]["local"] is True, "this machine through the frontend")
    check(site({"X-Ansekai-Frontend": "", "X-Ansekai-Client": ""})[1] == {"setup": False, "local": False, "public": False},
          "a connection of this machine without the secret of the frontend is a stranger")

    def setup(body, extra=None):
        status, headers, text = call("POST", "/api/setup", body, extra=extra)
        return status, headers, json.loads(text) if text else {}

    check(body["setupToken"] is True, "the page knows that the setup asks for the code of install.sh")
    good = {"token": SETUP_TOKEN, "username": "root", "password": "a good password", "email": "Root@Ansekai.test", "language": "en", "public": True, "landing": False}
    check(setup(good, remote)[0] == 404, "the setup only works from this machine")
    check(setup({**good, "token": ""})[2].get("error") == "wrong_setup_token" and setup({**good, "token": "a guess"})[0] == 403, "and only for who installed it")
    check(setup({"role": "node", "code": "x", "name": "x", "language": "en"})[0] == 403, "a node asks for the code too")
    check(setup({**good, "username": "a b"})[2].get("error") == "invalid_username", "a bad username")
    check(setup({**good, "password": "short"})[2].get("error") == "invalid_password", "a short password")
    check(setup({**good, "email": "nobody"})[2].get("error") == "invalid_email", "the admin needs an email")
    check(setup({**good, "language": "de"})[0] == 400, "an unknown language")
    check(setup({**good, "unlimited": "yes"})[0] == 400, "unlimited is a boolean")

    codes_before = len(code_mails("root@ansekai.test", "email_code"))
    status, headers, body = setup(good)
    admin = session_cookie(headers)
    path = body["user"]["adminPath"]
    check(status == 201 and body["user"]["isAdmin"] is True and re.fullmatch(r"[0-9a-f]{16}", path) and admin, "the setup makes the admin and signs it in")
    check(setup({**good, "username": "again"})[0] == 404, "the setup happens once")

    # The email of the admin is only kept once the code sent to it comes back
    ticket = body["code"]["ticket"]
    check(body["code"]["email"] == "root@ansekai.test", "the setup sends a code to the email of the admin")
    code = new_code("root@ansekai.test", "email_code", codes_before)
    me = lambda cookie=admin: json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]
    check(me()["email"] in ("", None), "the email waits for its code")

    # Payments only move between the sandbox and production for an admin whose email hears of it
    def payments(environment=None):
        status, _, text = call("POST" if environment else "GET", "/api/admin/payments", {"environment": environment} if environment else None, cookie=admin,
                               extra={"X-Ansekai-Admin": path})
        return status, json.loads(text) if text else {}

    check(payments("production")[1].get("error") == "admin_email_required", "an admin without an email can't move payments")

    def email_code(body, cookie=admin):
        status, _, text = call("POST", "/api/account/email/code", body, cookie=cookie)
        return status, json.loads(text) if text else {}

    wrong = "000000" if code != "000000" else "111111"
    check(email_code({"ticket": ticket, "code": wrong})[1].get("error") == "wrong_code", "a wrong code keeps nothing")
    status, answer = email_code({"ticket": ticket, "code": code})
    check(status == 200 and answer["email"] == "root@ansekai.test" and me()["email"] == "root@ansekai.test", f"the right code keeps the email, got {status} {answer}")
    check(email_code({"ticket": ticket, "code": code})[1].get("error") == "code_expired", "a code works once")

    return admin, path


def test_site(admin, path):
    remote = {"X-Ansekai-Client": "203.0.113.7"}  # What the frontend says when a visitor came from the internet

    def site(extra=None):
        status, _, text = call("GET", "/api/site", extra=extra)
        return status, json.loads(text) if text else {}

    # The setup left the site public for the tests between, from here it is private like the setup of a server that isn't open yet
    status, _, text = call("POST", "/api/admin/settings", {"public": False, "landing": False, "signIn": True, "signUp": True, "language": "tr"}, cookie=admin,
                           extra={"X-Ansekai-Admin": path})
    check(status == 200, f"the site closes, got {status} {text}")
    me = lambda cookie=admin: json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]

    def payments(environment=None):
        status, _, text = call("POST" if environment else "GET", "/api/admin/payments", {"environment": environment} if environment else None, cookie=admin,
                               extra={"X-Ansekai-Admin": path})
        return status, json.loads(text) if text else {}

    def email_code(body, cookie=admin):
        status, _, text = call("POST", "/api/account/email/code", body, cookie=cookie)
        return status, json.loads(text) if text else {}

    # A new email later goes the same way, an email of another account can't be taken: the answer looks like a free one, its owner reads why
    other = new_account("someone.else@example.com")
    status, _, text = call("POST", "/api/account/email", {"email": "someone.else@example.com", "password": "a good password"}, cookie=admin)
    check(status == 202 and "code" in json.loads(text), f"an email of another account answers like a free one, got {status} {text}")
    check(mail_to("someone.else@example.com", "account_exists") is not None and not code_mails("someone.else@example.com", "email_code"),
          "its owner learns that it has an account, no code goes there")
    taken_ticket = json.loads(text)["code"]["ticket"]
    check(email_code({"ticket": taken_ticket, "code": "000000"})[1].get("error") == "wrong_code", "and no code moves the account there")
    check(call("POST", "/api/account/email", {"email": "x"}, cookie=admin)[0] == 400, "and something that isn't an email")
    check(call("POST", "/api/account/email", {"email": "new@ansekai.test"})[0] == 401, "only for an account that is signed in")
    before = len(code_mails("new@ansekai.test", "email_code"))
    status, _, text = call("POST", "/api/account/email", {"email": "new@ansekai.test", "password": "a good password"}, cookie=admin)
    ticket = json.loads(text)["code"]["ticket"]
    code = new_code("new@ansekai.test", "email_code", before)
    check(email_code({"ticket": ticket, "code": code}, cookie=other)[1].get("error") == "code_expired", "another account can't use the code of this one")
    status, _, text = call("POST", "/api/account/email", {"email": "new@ansekai.test", "password": "a good password"}, cookie=admin)
    ticket = json.loads(text)["code"]["ticket"]
    code = new_code("new@ansekai.test", "email_code", before + 1)
    check(email_code({"ticket": ticket, "code": code})[0] == 200 and me()["email"] == "new@ansekai.test", "the admin moves to a new email")

    status, body = payments()
    check(status == 200 and body == {"environment": "sandbox", "enabled": True, "note": "", "requests": False, "sandbox": True, "production": True, "adminEmail": True,
                                  "trials": {"studio": {"on": True, "trial": {"interval": "day", "frequency": 14}}, "live": {"on": True, "trial": None}}}, f"the admin sees where payments run, got {body}")
    check(payments("moon")[0] == 400 and call("GET", "/api/admin/payments", cookie=admin)[0] == 404, "a known environment, on the admin side only")

    # A subscription of the sandbox gives no plan in production, back in the sandbox it does again
    buyer = sql_count("SELECT u.id FROM users u JOIN billing_subscriptions s ON s.user_id = u.id WHERE s.status = 'active' AND u.plan = 'studio' LIMIT 1")
    mails_before = len(code_mails("new@ansekai.test", "payments_changed"))
    status, body = payments("production")
    check(status == 200 and body["environment"] == "production", f"payments move to production, got {status} {body}")
    check(mail_to("new@ansekai.test", "payments_changed") is not None and len(code_mails("new@ansekai.test", "payments_changed")) == mails_before + 1, "and the admin is told")

    if buyer:
        check(sql_count(f"SELECT plan FROM users WHERE id = '{buyer}'") == "solo", "a subscription of the sandbox gives nothing in production")

    check(payments("sandbox")[1]["environment"] == "sandbox", "and back to the sandbox")

    if buyer:
        check(sql_count(f"SELECT plan FROM users WHERE id = '{buyer}'") == "studio", "where the subscription gives its plan again")

    # Off, nothing is sold in either environment, on again it sells where it ran
    def turn(enabled):
        status, _, text = call("POST", "/api/admin/payments", {"enabled": enabled}, cookie=admin, extra={"X-Ansekai-Admin": path})
        return status, json.loads(text) if text else {}

    check(turn("yes")[0] == 400, "on or off is a boolean")
    status, body = turn(False)
    check(status == 200 and body["enabled"] is False and body["environment"] == "sandbox", f"payments turn off, got {status} {body}")

    def write(note):
        return call("POST", "/api/admin/payments", {"note": note}, cookie=admin, extra={"X-Ansekai-Admin": path})[0]

    check(write(5) == 400 and write("x" * 501) == 400, "the note of the checkout is a short text")
    check(write("Write to sales@ansekai.test for {plan}.") == 200 and payments()[1]["note"] == "Write to sales@ansekai.test for {plan}.", "the admin writes the note")
    check(json.loads(call("GET", "/api/billing", cookie=admin)[2]) == {"enabled": False, "note": "Write to sales@ansekai.test for {plan}."}, "and the checkout gets it")
    write("")

    # With the form open an account asks for a plan, the admin gives it as a gift or turns it away
    asker = new_account("asker@ansekai.test")
    ask = lambda body, cookie=asker: call("POST", "/api/plan-requests", body, cookie=cookie)
    decide = lambda body, cookie=admin: call("POST", "/api/admin/plan-requests/decide", body, cookie=cookie, extra={"X-Ansekai-Admin": path})
    listed = lambda status="pending": json.loads(call("GET", f"/api/admin/plan-requests?status={status}", cookie=admin, extra={"X-Ansekai-Admin": path})[2])
    wanted = {"kind": "company", "name": " Ada Lovelace ", "company": "Engine Works", "plan": "studio", "purpose": "A co-op game in early access", "message": ""}

    check(json.loads(call("GET", "/api/plan-requests", cookie=asker)[2]) == {"open": False, "request": None}, "the form starts closed")
    check(ask(wanted)[0] == 403 and call("GET", "/api/plan-requests")[0] == 401, "closed, nothing is asked, and only an account asks")
    check(call("POST", "/api/admin/payments", {"requests": True}, cookie=admin, extra={"X-Ansekai-Admin": path})[0] == 200 and payments()[1]["requests"] is True, "the admin opens the form")
    check(ask({**wanted, "kind": "team"})[0] == 400 and ask({**wanted, "company": ""})[0] == 400 and ask({**wanted, "plan": "solo"})[0] == 400 and ask({**wanted, "plan": "unlimited"})[0] == 400
          and ask({**wanted, "purpose": " "})[0] == 400, "a kind, a company for a company, a paid plan and a purpose")
    status, _, text = ask(wanted)
    check(status == 201 and json.loads(text)["request"]["name"] == "Ada Lovelace" and json.loads(text)["request"]["status"] == "pending", f"the account asks, got {status} {text}")
    status, _, text = ask({**wanted, "kind": "individual", "plan": "live"})
    check(status == 200 and json.loads(text)["request"]["company"] == "" and json.loads(text)["request"]["plan"] == "live", "asking again while it waits changes it")
    requests = listed()["requests"]
    check(len(requests) == 1 and requests[0]["email"] == "asker@ansekai.test" and requests[0]["currentPlan"] == "solo", "the admin sees one request with its account")
    told = time.time() + 10

    while not code_mails("new@ansekai.test", "plan_requested") and time.time() < told:
        time.sleep(0.2)

    check(len(code_mails("new@ansekai.test", "plan_requested")) == 1, "the admin hears of a new request once")
    check(call("GET", "/api/admin/plan-requests", cookie=asker)[0] == 404 and decide({"id": requests[0]["id"], "decision": "approve", "months": 1}, cookie=asker)[0] == 404, "only the admin decides")
    check(decide({"id": requests[0]["id"], "decision": "approve", "months": 0})[0] == 400, "a gift of some months")
    check(decide({"id": requests[0]["id"], "decision": "approve", "plan": "studio", "months": 2})[0] == 200
          and json.loads(call("GET", "/api/auth/me", cookie=asker)[2])["user"]["plan"] == "studio", "approving gives the plan the admin picked")
    status, _, text = ask(wanted)
    check(status == 400 and json.loads(text)["error"] == "invalid_plan", f"a plan the account has or one below it can't be asked for, got {status} {text}")
    check(decide({"id": requests[0]["id"], "decision": "reject"})[0] == 409 and listed("approved")["requests"][0]["plan"] == "studio", "a decided request stays decided")
    status, _, text = ask({**wanted, "plan": "live"})
    check(status == 201 and decide({"id": json.loads(text)["request"]["id"], "decision": "reject"})[0] == 200, "a new request after it, turned away")
    told = time.time() + 10

    while not code_mails("asker@ansekai.test", "plan_request_rejected") and time.time() < told:
        time.sleep(0.2)

    check(code_mails("asker@ansekai.test", "plan_request_rejected"), "and the account hears of it")
    call("POST", "/api/admin/payments", {"requests": False}, cookie=admin, extra={"X-Ansekai-Admin": path})
    told = time.time() + 10
    turned_off = lambda: any(mail["subject"] in ("Ödemeler kapatıldı", "Payments are off") for mail in code_mails("new@ansekai.test", "payments_changed"))

    while not turned_off() and time.time() < told:
        time.sleep(0.2)

    check(turned_off(), "and the admin is told")
    check(json.loads(call("GET", "/api/billing/offers")[2]) == {"enabled": False}, "off, the pricing sells nothing")
    check(payments("production")[1]["environment"] == "production" and json.loads(call("GET", "/api/billing/offers")[2]) == {"enabled": False},
          "in production neither")
    payments("sandbox")
    status, body = turn(True)
    check(status == 200 and body["enabled"] is True and json.loads(call("GET", "/api/billing/offers")[2])["enabled"] is True, f"and on again, got {status} {body}")

    status, body = site()
    check(body["setup"] is True and body["language"] == "tr" and body["public"] is False and body["landing"] is False, "the choices of the setup")

    # A private site keeps its panel on this machine and its games open
    check(call("GET", "/api/games", extra=remote)[0] == 404, "the panel is hidden from the internet")
    check(call("POST", "/api/auth/login", {"email": "root", "password": "a good password"}, extra=remote)[0] == 404, "so is its sign in")
    check(call("POST", "/api/players/login", {"email": "a@b.co", "password": "a good password"}, extra={**remote, "X-Ansekai-Key": "nothing"})[0] == 401, "games still reach their API")
    check(site(remote)[1] == {"setup": True, "local": False, "public": False}, "a private site tells a stranger nothing more")

    # The admin side is a missing page unless everything is right
    def state(cookie=admin, header=path, extra=None):
        return call("GET", "/api/admin/state", cookie=cookie, extra={**({"X-Ansekai-Admin": header} if header else {}), **(extra or {})})[0]

    user = new_account("site.user@example.com")
    check(state() == 200, "the admin opens its side")
    check(state(header=None) == 404, "without the path it is missing")
    check(state(header="0" * 16) == 404, "a wrong path is missing")
    check(state(cookie=None) == 404, "without a session it is missing")
    check(state(cookie=user) == 404, "another account sees it missing")
    check(state(extra=remote) == 404, "and the internet can't reach a private panel")

    def settings(**values):
        body = {"public": False, "landing": False, "signIn": True, "signUp": True, "language": "tr", **values}
        return call("POST", "/api/admin/settings", body, cookie=admin, extra={"X-Ansekai-Admin": path})[0]

    check(call("POST", "/api/admin/settings", {"public": True}, cookie=user, extra={"X-Ansekai-Admin": path})[0] == 404, "only the admin changes settings")
    check(settings(language="xx") == 400, "a bad setting")

    # Open source: the owner of a server can lift every limit for everyone, plans and the bill go away
    me = lambda: json.loads(call("GET", "/api/auth/me", cookie=user)[2])["user"]
    check(me()["plan"] == "solo" and site()[1]["unlimited"] is False, "plans work as usual first")
    check(settings(unlimited="yes") == 400, "unlimited is a boolean")
    check(settings(unlimited=True) == 200, "everyone unlimited")
    check(site()[1]["unlimited"] is True and me()["plan"] == "unlimited" and me()["gameLimit"] is None, "every account has no limit")
    status, _, text = call("POST", "/api/plan", {"plan": "studio"}, cookie=user)
    check(status == 403 and json.loads(text)["error"] == "plans_off", "there is no plan to change")
    check(all(create_game(user, f"Free {index}")[0] == 201 for index in range(3)), "more games than a free plan has")
    check(call("POST", "/api/admin/users/gift", {"userId": me()["id"], "plan": "unlimited", "months": 1}, cookie=admin, extra={"X-Ansekai-Admin": path})[0] == 400,
          "nobody gets the unlimited plan for good")
    check(settings() == 200 and me()["plan"] == "unlimited", "a setting left out stays as it is")
    check(settings(unlimited=False) == 200 and me()["plan"] == "solo", "plans again")
    check(me()["lockedGames"] == 2, "the games above the free plan are locked when the limits come back")
    gift = lambda body, cookie=admin: call("POST", "/api/admin/users/gift", {"userId": me()["id"], **body}, cookie=cookie, extra={"X-Ansekai-Admin": path})
    check(gift({"plan": "live"})[0] == 400 and gift({"plan": "live", "months": 0})[0] == 400 and gift({"plan": "live", "months": 121})[0] == 400, "a gift needs its months")
    check(call("POST", "/api/admin/users/plan", {"userId": me()["id"], "plan": "live"}, cookie=admin, extra={"X-Ansekai-Admin": path})[0] == 404, "no plan is set by hand anymore")
    status, _, text = gift({"plan": "live", "months": 2})
    user_row = json.loads(text)["user"]
    check(status == 200 and user_row["plan"] == "live" and me()["plan"] == "live" and user_row["gift"]["plan"] == "live", "the admin gives a plan for some months")
    check(gift({"plan": "studio", "months": 1})[0] == 409, "a plan the account has or is above gives nothing")
    check(gift({"plan": "live", "months": 12})[0] == 200, "a gift of the plan that runs goes on after it")
    check(gift({"plan": "live", "months": 1}, cookie=user)[0] == 404, "only the admin gives plans")
    check(call("POST", "/api/plan", {"plan": "solo"}, cookie=user)[0] == 409, "a cheaper plan changes by itself, when the games fit")
    cancel = lambda cookie=admin: call("POST", "/api/admin/users/cancel-plan", {"userId": me()["id"]}, cookie=cookie, extra={"X-Ansekai-Admin": path})
    games_before = len(json.loads(call("GET", "/api/games", cookie=user)[2])["games"])
    check(cancel(user)[0] == 404, "only the admin cancels a plan")
    status, _, text = cancel()
    check(status == 200 and json.loads(text)["user"]["plan"] == "solo" and me()["plan"] == "solo", "the admin ends a plan before its time")
    check(me()["lockedGames"] == games_before - 1, "every game above the free plan is locked, the oldest stays")
    check(cancel()[0] == 409, "a free account has no plan to end")
    locked = [game for game in json.loads(call("GET", "/api/games", cookie=user)[2])["games"] if game["locked"]]
    check(len(locked) == games_before - 1 and call("POST", "/api/game/loops/create", {"gameId": locked[0]["id"], "name": "x"}, cookie=user)[0] == 423, "a locked game changes nothing")
    check(call("POST", "/api/game/delete", {"gameId": locked[1]["id"], "name": locked[1]["name"]}, cookie=user)[0] == 200, "a locked game can still be deleted")
    check(call("POST", "/api/games/keep", {"gameId": locked[0]["id"]}, cookie=user)[0] == 200, "the owner picks the game that stays open")
    now_locked = [game["id"] for game in json.loads(call("GET", "/api/games", cookie=user)[2])["games"] if game["locked"]]
    check(len(now_locked) == games_before - 2 and locked[0]["id"] not in now_locked, "the picked game is open and another one is locked instead")
    check(call("POST", "/api/games/keep", {"gameId": locked[0]["id"]}, cookie=user)[0] == 404, "an open game needs no pick")
    check(settings(signIn=False, signUp=False) == 200, "close signing in and new accounts")
    status, _, text = call("POST", "/api/auth/login", {"email": "site.user@example.com", "password": "a good password"})
    check(status == 403 and json.loads(text)["error"] == "login_disabled", "nobody else signs in")
    check(call("POST", "/api/auth/login", {"email": "root", "password": "a good password"})[0] == 200, "the admin always can, with its name")
    check(json.loads(call("POST", "/api/auth/register", {"email": "new@example.com", "password": "a good password"})[2])["error"] == "signup_disabled", "no new accounts")
    check(settings(public=True, landing=True) == 200, "open the site")
    check(call("GET", "/api/games", extra=remote)[0] == 401, "the internet reaches the panel now")

    content = {"tr": {"hero": {"visible": True, "title": "Merhaba"}, "faq": {"visible": False}}}
    check(call("POST", "/api/admin/content", {"content": content}, cookie=admin, extra={"X-Ansekai-Admin": path})[0] == 200, "save the landing page")
    check(site()[1]["content"] == content, "the site hands out the content")
    check(call("POST", "/api/admin/content", {"content": {"x": "y" * 130000}}, cookie=admin, extra={"X-Ansekai-Admin": path})[0] in (413, 431), "content has a size")
    check(json.loads(call("GET", "/api/auth/me", cookie=user)[2])["user"].get("adminPath") is None, "only the admin learns the path")

    # Everything the setup asked can change later, but the admin account
    def change_setup(cookie=admin, **values):
        body = {"language": "tr", "public": True, "landing": True, "region": "Default", "name": MAIN_NAME, **values}
        status, _, text = call("POST", "/api/admin/setup", body, cookie=cookie, extra={"X-Ansekai-Admin": path})
        return status, json.loads(text) if text else {}

    def admin_view():
        return json.loads(call("GET", "/api/admin/state", cookie=admin, extra={"X-Ansekai-Admin": path})[2])

    view = admin_view()
    check(view["region"] == "Default" and view["nodeName"] == MAIN_NAME and view["nameLocked"] is False, "the admin sees the region and the name of the server")
    check(change_setup(cookie=user)[0] == 404, "only the admin changes the setup")
    check(change_setup(region="<b>")[1].get("error") == "invalid_region", "a region is a plain name")
    check(change_setup(name="bad name")[1].get("error") == "invalid_name", "so is the name")

    games_here = main_sql(f"SELECT count(*) FROM games WHERE home = '{MAIN_NAME}'")
    check(change_setup(region="Türkiye", language="en", public=False, landing=False)[0] == 200, "a new region and the other choices")
    check(site()[1]["language"] == "en" and site()[1]["public"] is False and site()[1]["landing"] is False, "the site follows them")
    check(admin_view()["region"] == "Türkiye" and main_sql(f"SELECT count(*) FROM games WHERE home = '{MAIN_NAME}' AND region = 'Türkiye'") == games_here,
          "the games of the server take the new name of its region")

    check(change_setup(name="http://renamed.test")[0] == 200 and admin_view()["nodeName"] == "http://renamed.test", "a server alone renames itself")
    check(main_sql("SELECT count(*) FROM games WHERE home = 'http://renamed.test'") == games_here, "its games follow the name")
    check(change_setup()[0] == 200 and admin_view()["nodeName"] == MAIN_NAME and admin_view()["region"] == "Default", "and everything goes back")

    return admin, path


def test_docs(admin, path):
    head = {"X-Ansekai-Admin": path}

    def change(action, body, cookie=admin, extra=head):
        status, _, text = call("POST", f"/api/admin/docs/{action}", body, cookie=cookie, extra=extra)
        return status, json.loads(text) if text else {}

    def admin_list():
        return json.loads(call("GET", "/api/admin/docs", cookie=admin, extra=head)[2])["docs"]

    def public_list():
        return json.loads(call("GET", "/api/docs")[2])["docs"]

    # The first set comes with the server and is public
    slugs = [doc["slug"] for doc in public_list()]
    check(slugs[:4] == ["introduction", "getting-started", "ai-assistants", "how-it-works"] and {"rooms", "player-data", "errors"} <= set(slugs), f"the first docs, got {slugs}")
    check(not {"admin-side", "writing-docs", "installing", "configuration", "cluster"} & set(slugs), "pages for whoever runs the server are drafts")
    check({"admin-side", "configuration"} <= {doc["slug"] for doc in admin_list()}, "the admin still has them")
    status, _, text = call("GET", "/api/docs/page?slug=rooms")
    check(status == 200 and json.loads(text)["doc"]["body"].startswith("# Rooms") and json.loads(text)["doc"]["section"] == "Server code", "a public page")
    check(call("GET", "/api/docs/page?slug=nothing")[0] == 404, "a page that isn't there")

    # Only the admin writes them
    stranger = new_account("docs.stranger@example.com")
    check(change("create", {"slug": "x", "title": "X"}, cookie=stranger)[0] == 404, "the admin side is hidden from others")
    check(change("create", {"slug": "x", "title": "X"}, extra={})[0] == 404, "and needs its path")
    check(call("GET", "/api/admin/docs", cookie=admin)[0] == 404, "the list too")
    check(change("create", {"slug": "Bad Slug", "title": "X"})[1]["error"] == "invalid_slug", "a slug is small letters, digits and dashes")
    check(change("create", {"slug": "a--b", "title": "X"})[1]["error"] == "invalid_slug", "single dashes")
    check(change("create", {"slug": "fine", "title": ""})[1]["error"] == "invalid_title", "a title")
    check(change("create", {"slug": "rooms", "title": "Again"})[1]["error"] == "slug_taken", "a slug is once")

    status, body = change("create", {"slug": "matchmaking", "title": "Matchmaking", "section": "Start"})
    check(status == 201, f"create a doc, got {status} {body}")
    created = body["id"]
    order = [doc["slug"] for doc in admin_list()]
    check(order.index("matchmaking") == order.index("how-it-works") + 1, f"a new doc goes to the end of its section, got {order}")
    check("matchmaking" not in [doc["slug"] for doc in public_list()], "a new doc is a draft")

    detail = json.loads(call("GET", f"/api/admin/doc?id={created}", cookie=admin, extra=head)[2])["doc"]
    check(detail["body"] == "# Matchmaking\n\n" and detail["published"] is False, "it starts with its title")
    save = {"id": created, "slug": "matching", "title": "Matching", "section": "Start", "body": "# Matching\n\nPlayers wait in line.", "published": True}
    check(change("save", save)[0] == 200, "save and publish")
    check(change("save", {**save, "slug": "rooms"})[1]["error"] == "slug_taken", "a saved slug is once too")
    check(change("save", {**save, "body": "x" * 125000})[0] == 413, "a body has a size")
    check(json.loads(call("GET", "/api/docs/page?slug=matching")[2])["doc"]["body"].endswith("Players wait in line."), "the docs site sees it")
    check(change("save", {**save, "body": "x" * 100000})[0] == 200, "a long page fits")

    check(change("move", {"id": created, "direction": "up"})[0] == 200, "move it up")
    order = [doc["slug"] for doc in admin_list()]
    check(order.index("matching") == order.index("how-it-works") - 1, f"it went up one place, got {order}")
    check(change("move", {"id": created, "direction": "sideways"})[0] == 400, "up or down")
    check(change("delete", {"id": created})[0] == 200 and "matching" not in [doc["slug"] for doc in admin_list()], "delete it")
    check(change("delete", {"id": created})[0] == 404, "once")

    # The address of the docs, the landing links there when it is filled in
    def site():
        return json.loads(call("GET", "/api/site")[2])

    def settings(**values):
        now = site()
        body = {key: now[key] for key in ("public", "landing", "signIn", "signUp", "language")}
        return call("POST", "/api/admin/settings", {**body, **values}, cookie=admin, extra=head)[0]

    check(site()["docsUrl"] == "", "the docs have no address at first")
    check(settings(docsUrl="javascript:alert(1)") == 400 and settings(docsUrl="https://docs.example.com/a b") == 400 and settings(docsUrl=5) == 400,
          "the docs are a page on the web")
    check(settings(docsUrl="https://x.example.com/" + "a" * 300) == 400, "an address of the docs has a length")
    check(settings(docsUrl="https://docs.example.com") == 200 and site()["docsUrl"] == "https://docs.example.com", "the admin gives the address of the docs")
    check(settings() == 200 and site()["docsUrl"] == "https://docs.example.com", "a setting left out keeps the address")
    check(settings(docsUrl="") == 200 and site()["docsUrl"] == "", "an empty address hides the link")


def test_status(admin, path):
    head = {"X-Ansekai-Admin": path}

    def status():
        return json.loads(call("GET", "/api/site/status")[2])

    def save(body, cookie=admin):
        status_code, _, text = call("POST", "/api/admin/incidents/save", body, cookie=cookie, extra=head)
        return status_code, json.loads(text) if text else {}

    def change(action, incident_id):
        return call("POST", f"/api/admin/incidents/{action}", {"id": incident_id}, cookie=admin, extra=head)[0]

    def wait_for(condition, what, seconds=6):
        ending = time.time() + seconds

        while time.time() < ending:
            if condition():
                return

            time.sleep(0.2)

        check(False, what)

    # A minute of the tests is a second, the main counts its region every one
    first = status()
    check(len(first["days"]) == 90 and first["operational"] is True, f"ninety days and all is well, got {first['operational']}")
    wait_for(lambda: status()["days"][-1]["checked"] >= 2, "today is counted every minute")
    today = status()
    check(today["days"][-1]["down"] == 0 and today["uptime"] == 1, f"a region that answers is up, got {today['days'][-1]} {today['uptime']}")

    # A time the main didn't run counts as down for its region, like after a crash or a long stop
    main_sql("UPDATE site_settings SET status_checked_at = now() - interval '10 seconds'")

    def stopped():
        return next((item for item in status()["incidents"] if item["cause"] == "stopped"), None)

    wait_for(lambda: stopped() is not None, "a gap in the checks is an outage of its own")
    gap = status()
    check(stopped()["endedAt"] is not None and gap["days"][-1]["down"] >= 8 and gap["uptime"] < 1 and gap["operational"] is True,
          f"the gap is counted as down and is over, got {gap['days'][-1]} {gap['uptime']}")

    # The admin writes incidents: an outage, maintenance or a notice
    check(save({"kind": "outage"}, cookie=None)[0] == 404, "only the admin writes incidents")
    check(save({"kind": "flood", "title": "x", "startedAt": "2026-01-01T00:00:00Z"})[1].get("error") == "invalid_kind", "a kind it knows")
    check(save({"kind": "outage", "startedAt": "2026-01-01T00:00:00Z"})[1].get("error") == "title_and_start", "a new incident has a title")
    check(save({"kind": "outage", "title": "x", "startedAt": "yesterday at noon"})[1].get("error") == "invalid_time", "a time it can read")
    check(save({"kind": "notice", "title": "x" * 121, "startedAt": "2026-01-01T00:00:00Z"})[1].get("error") == "too_long", "a title has a length")

    started = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    status_code, body = save({"kind": "outage", "title": "Rooms don't open", "body": "We are on it.", "region": "Default", "startedAt": started})
    check(status_code == 201, f"open an outage by hand, got {status_code} {body}")
    outage = body["id"]
    check(status()["operational"] is False and status()["incidents"][0]["title"] == "Rooms don't open", "an open outage shows on the landing")
    check(save({"id": outage, "kind": "outage", "title": "Rooms didn't open", "body": "Fixed.", "startedAt": started})[0] == 200, "change its words")
    check(change("close", outage) == 200 and status()["operational"] is True, "close it, all is well again")
    closed = next(item for item in status()["incidents"] if item["id"] == outage)
    check(closed["title"] == "Rooms didn't open" and closed["endedAt"] is not None and status()["outages"] >= 1, f"it stays in the ninety days, got {closed}")

    status_code, body = save({"kind": "maintenance", "title": "New database", "startedAt": "2099-01-01T00:00:00Z", "endedAt": "2099-01-01T01:00:00Z"})
    check(status_code == 201 and status()["operational"] is True, "planned maintenance leaves the network operational")
    check(change("delete", body["id"]) == 200 and change("delete", body["id"]) == 404, "delete an incident once")
    listed = json.loads(call("GET", "/api/admin/incidents", cookie=admin, extra=head)[2])["incidents"]
    check(any(item["id"] == outage for item in listed), "the admin lists the incidents")

    # A hidden incident is the admin's only: the status doesn't show it nor counts it, shown again it is back
    status_code, body = save({"kind": "outage", "title": "A blip", "startedAt": started, "hidden": True})
    blip = body["id"]
    check(status_code == 201 and status()["operational"] is True and all(item["id"] != blip for item in status()["incidents"]), "a hidden outage stays off the status")
    listed = json.loads(call("GET", "/api/admin/incidents", cookie=admin, extra=head)[2])["incidents"]
    check(next(item for item in listed if item["id"] == blip)["hidden"] is True, "the admin sees it as hidden")
    check(save({"id": blip, "kind": "outage", "title": "A blip", "startedAt": started, "hidden": False})[0] == 200 and status()["operational"] is False, "shown it counts again")
    check(change("delete", blip) == 200, "and it goes")

    # Minutes counted down that no incident explains: the admin sees the day and writes one, or clears them
    main_sql("INSERT INTO status_days (region, day, checked, down) VALUES ('Moon', (now() AT TIME ZONE 'UTC')::date - 3, 1440, 4)")
    answer = json.loads(call("GET", "/api/admin/incidents", cookie=admin, extra=head)[2])
    check({"region": "Moon", "day": main_sql("SELECT to_char((now() AT TIME ZONE 'UTC')::date - 3, 'YYYY-MM-DD')"), "minutes": 4} in answer["unexplained"],
          f"the admin sees the day nobody explained, got {answer['unexplained']}")
    clear = lambda body, cookie=admin: call("POST", "/api/admin/incidents/clear-day", body, cookie=cookie, extra=head)[0]
    moon = next(item for item in answer["unexplained"] if item["region"] == "Moon")
    check(clear({"region": "Moon", "day": moon["day"]}, cookie=None) == 404 and clear({"region": "Moon", "day": "someday!!!"}) == 400, "only the admin, a real day")
    check(clear({"region": "Moon", "day": moon["day"]}) == 200 and clear({"region": "Moon", "day": moon["day"]}) == 404, "the minutes are cleared once")
    check(main_sql(f"SELECT down FROM status_days WHERE region = 'Moon' AND day = '{moon['day']}'") == "0", "and the day counts as up")

    # The heartbeat goes to an outside service every minute, only the admin sees its address
    heartbeat = f"http://127.0.0.1:{GOOGLE_PORT}/heartbeat?token=secret"
    now = json.loads(call("GET", "/api/site")[2])
    settings = {key: now[key] for key in ("public", "landing", "signIn", "signUp", "language")}
    check(call("POST", "/api/admin/settings", {**settings, "heartbeatUrl": "ftp://x"}, cookie=admin, extra=head)[0] == 400, "a heartbeat on the web")
    check(call("POST", "/api/admin/settings", {**settings, "heartbeatUrl": heartbeat}, cookie=admin, extra=head)[0] == 200, "set the heartbeat")
    check("heartbeatUrl" not in json.loads(call("GET", "/api/site")[2]), "a visitor doesn't see the heartbeat")
    check(json.loads(call("GET", "/api/admin/state", cookie=admin, extra=head)[2])["heartbeatUrl"] == heartbeat, "the admin sees it")
    wait_for(lambda: any("token=secret" in beat for beat in heartbeats), "the main beats the heartbeat")
    check(call("POST", "/api/admin/settings", {**settings, "heartbeatUrl": ""}, cookie=admin, extra=head)[0] == 200, "stop the heartbeat")


def test_pre_registration(admin, path):
    head = {"X-Ansekai-Admin": path}

    def site():
        return json.loads(call("GET", "/api/site")[2])

    def settings(**values):
        now = site()
        body = {key: now[key] for key in ("public", "landing", "signIn", "signUp", "language")}
        return call("POST", "/api/admin/settings", {**body, **values}, cookie=admin, extra=head)[0]

    def register(email, password="a good password", name="Waiting One"):
        status, headers, text = sign_up({"email": email, "password": password, "displayName": name})
        return status, json.loads(text) if text else {}, headers

    def login(email, password="a good password"):
        status, _, text = sign_in({"email": email, "password": password})
        return status, json.loads(text) if text else {}

    def requests(status="pending"):
        status_code, _, text = call("GET", f"/api/admin/pre-registrations?status={status}", cookie=admin, extra=head)
        return json.loads(text) if status_code == 200 else None

    def decide(request_id, decision, cookie=admin, extra=head):
        status, _, text = call("POST", "/api/admin/pre-registrations/decide", {"id": request_id, "decision": decision}, cookie=cookie, extra=extra)
        return status, json.loads(text) if text else {}

    check(site()["preRegistration"] is False and settings(signIn=True, signUp=True) == 200, "pre-registration starts off")
    check(settings(preRegistration="yes") == 400, "pre-registration is a boolean")
    check(settings(preRegistration=True) == 200 and site()["preRegistration"] is True, "turn pre-registration on")
    check(settings() == 200 and site()["preRegistration"] is True, "a setting left out stays")

    # A sign up only leaves a request, nobody is signed in
    status, body, headers = register("wait.one@example.com")
    check(status == 202 and body["preRegistration"] == {"email": "wait.one@example.com", "status": "pending"} and "Set-Cookie" not in headers, f"a sign up waits, got {status} {body}")
    check(register("wait.one@example.com", name="Again")[0] == 202, "asking again only waits")
    check(mail_to("wait.one@example.com", "pre_registered") is not None, "a pre-registration is told")
    check(register("bad", )[0] == 400 and register("short@example.com", password="x")[0] == 400, "the form is checked like a sign up")
    check(login("wait.one@example.com") == (403, {"error": "pre_registration_pending"}), "the one who asked learns that it waits")
    check(login("wait.one@example.com", "wrong password")[1]["error"] == "invalid_credentials", "a wrong password learns nothing")
    status, _, text = call("POST", "/api/auth/register", {"email": "site.user@example.com", "password": "a good password", "acceptTerms": True})
    check(status == 202 and "code" in json.loads(text), "an account that is there answers like a free address")

    # Only the admin sees and decides
    check(call("GET", "/api/admin/pre-registrations", cookie=admin)[0] == 404, "the list needs the path of the admin side")
    listed = requests()
    check(listed["counts"]["pending"] == 1 and [(item["email"], item["displayName"], item["method"]) for item in listed["requests"]] == [("wait.one@example.com", "Again", "email")],
          f"the admin sees the request, got {listed}")
    first = listed["requests"][0]["id"]
    register("wait.two@example.com", name="Waiting Two")
    second = next(item["id"] for item in requests()["requests"] if item["email"] == "wait.two@example.com")
    check(decide(first, "maybe")[0] == 400 and decide("00000000-0000-0000-0000-000000000000", "approve")[0] == 404, "a decision is approve or reject")
    check(decide(first, "approve", extra={})[0] == 404, "only the admin decides")

    # Letting in makes the account with the password of the form
    check(decide(first, "approve")[0] == 200, "approve")
    check(mail_to("wait.one@example.com", "pre_approved") is not None, "approval is told")
    status, body = login("wait.one@example.com")
    check(status == 200 and body["user"]["displayName"] == "Again", f"the account opens with its own password, got {status} {body}")
    check(requests("approved")["requests"][0]["email"] == "wait.one@example.com" and requests()["counts"]["approved"] == 1, "it moves to approved")
    check(decide(first, "reject")[1].get("error") == "already_approved", "an account that is in stays in")

    # Turning away keeps the request so it can't ask again, the admin can still change its mind
    check(decide(second, "reject")[0] == 200, "reject")
    check(mail_to("wait.two@example.com", "pre_rejected") is not None, "a rejection is told")
    check(login("wait.two@example.com") == (403, {"error": "pre_registration_rejected"}), "the one turned away learns it")
    check(register("wait.two@example.com")[1].get("error") == "pre_registration_rejected", "and can't ask again")
    check(decide(second, "approve")[0] == 200 and login("wait.two@example.com")[0] == 200, "the admin changes its mind")

    # The admin gives a plan and holds an account, the owner hears both
    user_id = login("wait.one@example.com")[1]["user"]["id"]
    check(call("POST", "/api/admin/users/gift", {"userId": user_id, "plan": "studio", "months": 1}, cookie=admin, extra=head)[0] == 200, "give a plan")
    check(mail_to("wait.one@example.com", "plan_changed") is not None, "a new plan is told")
    check(call("POST", "/api/admin/users/hold", {"userId": user_id, "status": "suspended", "days": 3, "reason": "checking"}, cookie=admin, extra=head)[0] == 200, "hold it")
    held = mail_to("wait.one@example.com", "account_held")
    check(held is not None and "checking" in mail_text(held), "a hold is told with its reason")
    check(call("POST", "/api/admin/users/hold", {"userId": user_id, "status": "active", "days": None, "reason": ""}, cookie=admin, extra=head)[0] == 200, "lift it")
    check(mail_to("wait.one@example.com", "account_released") is not None, "and so is the end of it")

    # Off again, sign ups make accounts at once
    check(settings(preRegistration=False) == 200, "turn pre-registration off")
    status, _, headers = register("open.again@example.com")
    check(status == 201 and "Set-Cookie" in headers, "a sign up makes an account again")


def test_numbers(admin, path):
    head = {"X-Ansekai-Admin": path}

    def numbers():
        return json.loads(call("GET", "/api/site/numbers")[2])

    def wait_for(condition, what, seconds=6):
        ending = time.time() + seconds

        while time.time() < ending:
            if condition():
                return

            time.sleep(0.2)

        check(False, what)

    # The main counts the network every minute, a second in the tests
    wait_for(lambda: numbers()["online"] is not None, "the main counts the numbers")
    first = numbers()
    games = int(sql_count("SELECT count(*) FROM games WHERE deleted_at IS NULL AND state = 'ready'"))
    check(first["games"] == games and isinstance(first["matches"], int) and 0 < first["uptime"] <= 1, f"the strip has real numbers, got {first}")

    # A client that connects is online, it leaves when it goes
    game_id = json.loads(create_game(admin, "Counted Game")[2])["game"]["id"]
    client = Socket(game_detail(admin, game_id)["apiKey"])
    check(client.status == 101, "a client connects")
    wait_for(lambda: numbers()["online"] >= first["online"] + 1, "a live client is online")
    client.socket.close()
    wait_for(lambda: numbers()["online"] == first["online"], "a client that left isn't")

    # A room that opened is a match of the day
    main_sql(f"INSERT INTO rooms (game_id, template_name, version, node, region, tick_rate, closes_at, open) "
             f"VALUES ('{game_id}', 'duel', 1, 'here', 'Default', 20, now(), false)")
    wait_for(lambda: numbers()["matches"] == first["matches"] + 1, "an opened room counts as a match")
    main_sql(f"UPDATE rooms SET created_at = now() - interval '25 hours' WHERE game_id = '{game_id}'")
    wait_for(lambda: numbers()["matches"] == first["matches"], "only the last day counts")

    # The admin picks games for the landing by name, only the admin sees the list
    status, _, text = call("GET", "/api/admin/games", cookie=admin, extra=head)
    check(status == 200 and any(game["id"] == game_id and game["name"] == "Counted Game" for game in json.loads(text)["games"]), "the admin sees the games")
    check(call("GET", "/api/admin/games", cookie=admin)[0] == 404, "only on the admin path")
    check(call("GET", "/api/network/numbers")[0] == 404, "the main asks members, nobody asks the main")
    check(call("POST", "/api/game/delete", {"gameId": game_id, "name": "Counted Game"}, cookie=admin)[0] == 200, "clean up")


def test_hero(admin, path):
    # The scenes behind the headline of the landing: the admin adds videos, a visitor gets only what is shown, and nothing else gets in through there
    head = {"X-Ansekai-Admin": path}
    stranger = new_account("hero.stranger@example.com")
    remote = {"X-Ansekai-Client": "203.0.113.9"}
    video = b"\x00\x00\x00\x18ftypisom\x00\x00\x02\x00isommp42" + bytes(range(256)) * 1200
    picture = b"RIFF\x10\x00\x00\x00WEBPVP8 " + b"\x07" * 5000

    def upload(kind, body, cookie=admin, extra=head):
        return raw_call("POST", f"/api/admin/hero/upload?kind={kind}", body, cookie, extra)

    def raw_call(method, url, body=None, cookie=None, extra=None):
        request = urllib.request.Request(BASE + url, data=body, method=method, headers={**PANEL, **(extra or {}), **({"Cookie": cookie} if cookie else {}), "Content-Type": "application/octet-stream"})
        try:
            with urllib.request.urlopen(request, timeout=20) as answer:
                return answer.status, answer.read(), answer.headers
        except urllib.error.HTTPError as error:
            return error.code, error.read(), error.headers

    def save(scenes, order="turn", cookie=admin, extra=head):
        status, _, text = call("POST", "/api/admin/hero", {"order": order, "scenes": scenes}, cookie=cookie, extra=extra)
        return status, json.loads(text) if text else {}

    def shown(extra=None):
        return json.loads(call("GET", "/api/site", extra=extra)[2]).get("hero")

    check(shown() == {}, f"nothing was changed yet, got {shown()}")

    # Only the admin: not another account, not without the path, and not from a page of another site
    for cookie, extra, what in ((stranger, head, "another account"), (admin, {}, "no path"), (None, head, "nobody")):
        check(upload("video", video, cookie, extra)[0] == 404 and save([], cookie=cookie, extra=extra)[0] == 404 and call("GET", "/api/admin/hero", cookie=cookie, extra=extra)[0] == 404, f"{what} finds nothing there")
    check(upload("video", video, admin, {**head, "Origin": "https://evil.example.com"})[0] == 403, "another site can't send with the session of the admin")

    # What isn't a video or a picture stays out, whatever it calls itself
    for body in (b"<html><script>alert(1)</script></html>", b"<svg xmlns='http://www.w3.org/2000/svg' onload='alert(1)'/>", b"\x7fELF" + b"\x00" * 100, b"\x00\x00\x00\x18ftypheic" + b"\x00" * 100, b"\x1a\x45\xdf\xa3" + b"matroska" * 20, b"x"):
        for kind in ("video", "picture"):
            status, text, _ = upload(kind, body)
            check(status == 400 and json.loads(text)["error"] == f"invalid_{kind}", f"{body[:12]} is no {kind}, got {status} {text}")
    check(upload("picture", video)[0] == 400 and upload("video", picture)[0] == 400 and upload("script", video)[0] == 400 and upload("video", b"")[0] == 400, "each only as what it is")
    check(upload("picture", picture + b"\x00" * (2 * 1024 * 1024))[0] == 413 and upload("video", video + b"\x00" * (16 * 1024 * 1024))[0] == 413, "too large ones are refused")
    check(sql_count("SELECT count(*) FROM hero_files") == "0", "and none of these left anything")

    files = [json.loads(upload(kind, body)[1])["id"] for kind, body in (("video", video), ("picture", picture), ("video", video), ("picture", picture))]
    scene = {"id": files[1], "shown": True, "words": "dark", "sky": "#a0b1c2", "focus": 30, "alt": {"en": "A quiet lake", "tr": ""}, "wide": files[0], "wideStill": files[1]}
    link = f"/api/site/hero?id={files[0]}"
    check(raw_call("GET", link)[0] == 404, "a file is nobody's before it is saved in a scene")

    # Every field is checked, the page puts them into its rules and its script
    bad = [{"id": "../fjord"}, {"id": "Fjord"}, {"words": "red"}, {"sky": "red;}</style><script>"}, {"sky": "#A0B1C2"}, {"focus": 101}, {"focus": "30"}, {"focus": -1}, {"alt": "text"}, {"alt": {"en": "x" * 301}}, {"alt": {}},
           {"wide": files[1]}, {"wideStill": files[0]}, {"wide": None}, {"wide": "x' OR 1=1"}, {"wide": "00000000-0000-0000-0000-000000000001"}, {"tall": files[2]}, {"tallStill": files[3]}, {"shown": "yes"}]
    for change in bad:
        status, body = save([{"id": "fjord", "shown": True}, {**scene, **change}])
        check(status == 400, f"{change} is refused, got {status} {body}")
    check(save([scene, scene])[0] == 400 and save([{"id": "fjord", "shown": False}])[1]["error"] == "nothing_shown" and save([scene], order="maybe")[0] == 400, "no scene twice, one is shown, a known order")
    check(save([{"id": "a" * (index + 1), "shown": True} for index in range(20)] + [scene])[1]["error"] == "too_many_scenes", "twenty at most")
    check(shown() == {}, "none of that was kept")

    # Saved: a visitor gets the shown ones in their order, the hidden ones only the admin
    status, body = save([scene, {"id": "cave", "shown": False, "extra": "<script>"}, {"id": "fjord", "shown": True, "wide": files[2]}], order="random")
    check(status == 200, f"saved, got {status} {body}")
    check(shown() == {"order": "random", "scenes": [scene, {"id": "fjord", "shown": True}]}, f"only what is known and shown, got {shown()}")
    everything = json.loads(call("GET", "/api/admin/hero", cookie=admin, extra=head)[2])["hero"]
    check([one["id"] for one in everything["scenes"]] == [files[1], "cave", "fjord"], f"the admin has them all, got {everything}")

    # The whole file, a part of it like Safari asks for it, the end, and nothing beyond
    status, body, headers = raw_call("GET", link)
    check(status == 200 and body == video and headers["Content-Type"] == "video/mp4" and headers["Accept-Ranges"] == "bytes" and "immutable" in headers["Cache-Control"], f"the video, got {status} {dict(headers)}")
    check(headers["X-Content-Type-Options"] == "nosniff" and "sandbox" in headers["Content-Security-Policy"], "a browser opens it as nothing else")
    status, body, headers = raw_call("GET", link, extra={"Range": "bytes=0-1"})
    check(status == 206 and body == video[:2] and headers["Content-Range"] == f"bytes 0-1/{len(video)}", f"the first two bytes, got {status} {dict(headers)}")
    check(raw_call("GET", link, extra={"Range": "bytes=1000-300999"})[1] == video[1000:301000] and raw_call("GET", link, extra={"Range": "bytes=-10"})[1] == video[-10:], "any part of it")
    check(raw_call("GET", link, extra={"Range": f"bytes={len(video)}-"})[0] == 416 and raw_call("GET", link, extra={"If-None-Match": headers["ETag"]})[0] == 304, "not beyond its end, and not twice")
    for id in ("", "x", files[2], "../" + files[0], files[0].upper()):
        check(raw_call("GET", "/api/site/hero?" + urllib.parse.urlencode({"id": id}))[0] == 404, f"no other id gives anything, not {id!r}")

    # A site that isn't open shows a stranger neither the scenes nor their files
    settings = {"landing": True, "signIn": True, "signUp": True, "language": "en"}
    was = json.loads(call("GET", "/api/site")[2])["public"]
    call("POST", "/api/admin/settings", {**settings, "public": False}, cookie=admin, extra=head)
    check(shown(remote) is None and raw_call("GET", link, extra=remote)[0] in (403, 404), "closed for a stranger")
    call("POST", "/api/admin/settings", {**settings, "public": True}, cookie=admin, extra=head)
    check(shown(remote)["order"] == "random" and raw_call("GET", link, extra=remote)[0] == 200, "open for everybody")
    call("POST", "/api/admin/settings", {**settings, "public": was}, cookie=admin, extra=head)

    # What no scene has any more goes, a file that was only just brought stays for the next save
    check(save([{**scene, "wide": files[2]}, {"id": "fjord", "shown": True}])[0] == 200, "another video for the scene")
    check(raw_call("GET", link)[0] == 404 and sql_count(f"SELECT count(*) FROM hero_files WHERE id = '{files[0]}'") == "0", "the old one is deleted")
    check(sql_count("SELECT count(*) FROM hero_files") == "3", "the one that waits stays")
    sql(DATABASE, f"UPDATE hero_files SET created_at = now() - interval '2 days' WHERE id = '{files[3]}'")
    check(save([{"id": "valley", "shown": True}])[0] == 200 and sql_count("SELECT count(*) FROM hero_files") == "0", "and with the scene all of its files")
    check(shown() == {"order": "turn", "scenes": [{"id": "valley", "shown": True}]}, "the list is what was saved last")
    sql(DATABASE, "UPDATE site_settings SET hero = '{}'")
