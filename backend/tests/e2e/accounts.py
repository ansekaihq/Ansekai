"""Accounts of the panel: sign up and in, mails, Google, and requests that try to break in."""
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


def test_mails():
    # Mails to an account: the sign up, every sign in, games and changes of how players sign in
    address = "mail.owner@example.com"
    status, headers, _ = sign_up({"email": address, "password": "a good password", "displayName": "Mira"})
    owner = session_cookie(headers)
    check(status == 201, "an account for mails")
    welcome = mail_to(address, "welcome")
    check(welcome is not None and welcome["subject"] == "Welcome to Ansekai", f"a welcome mail, got {welcome and welcome['subject']}")
    message = welcome["message"]
    check(message["From"] == "Ansekai <no-reply@ansekai.test>" and message["Reply-To"] == "support@ansekai.test", "it comes from the address of the config")
    check("Hi Mira," in mail_text(welcome) and "Open the panel" in mail_text(welcome) and "Open the panel" in message.get_body(preferencelist=("html",)).get_content(), "text and HTML")
    pictures = [part for part in message.walk() if part["Content-ID"]]
    html = message.get_body(preferencelist=("html",)).get_content()
    check({part["Content-ID"] for part in pictures} == {"<logo@ansekai>"} and "cid:logo@ansekai" in html and "/mail/" not in html,
          "the pictures travel inside the mail")

    # The frontend tells the address of its visitor, this machine before the setup
    sign_in({"email": address, "password": "a good password"}, extra={"X-Ansekai-Client": "127.0.0.9"})
    signed = mail_to(address, "signed_in")
    check(signed is not None and "127.0.0.9" in mail_text(signed), f"a sign in is told with the address the frontend saw, got {signed and mail_text(signed)}")
    check(call("POST", "/api/auth/login", {"email": address, "password": "wrong password"})[0] == 401, "a wrong password")

    game_id = json.loads(create_game(owner, "Mail Game")[2])["game"]["id"]
    created = mail_to(address, "game_created")
    check(created is not None and created["subject"] == "Mail Game is ready", "a new game is told")
    call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "guest", "enabled": True}, cookie=owner)
    changed = mail_to(address, "security_changed")
    check(changed is not None and "Guest was turned on" in mail_text(changed), f"a change of sign in is told, got {changed and mail_text(changed)}")
    call("POST", "/api/game/tokens", {"gameId": game_id, "type": "jwt_hs256", "days": 7}, cookie=owner)
    ending = time.time() + 10

    while time.time() < ending and not any(mail["kind"] == "security_changed" and "7 days" in mail_text(mail) for mail in list(mails)):
        time.sleep(0.2)

    check(any(mail["kind"] == "security_changed" and "7 days" in mail_text(mail) for mail in list(mails)), "so is a change of tokens")
    call("POST", "/api/game/delete", {"gameId": game_id, "name": "Mail Game"}, cookie=owner)
    deleted = mail_to(address, "game_deleted")
    check(deleted is not None and "Gone for good on" in mail_text(deleted), "a deleted game is told with the day it goes")


def test_accounts():
    email = "player@example.com"
    password = "a good password"

    status, headers, text = sign_up({"email": "Player@Example.com", "password": password, "displayName": "Player"})
    check(status == 201, "register")
    check(json.loads(text)["user"]["email"] == email, "email is normalized")
    check("HttpOnly" in headers["Set-Cookie"] and "SameSite=Lax" in headers["Set-Cookie"], "cookie flags")
    cookie = session_cookie(headers)

    check(call("GET", "/api/auth/me", cookie=cookie)[0] == 200, "session works")
    check(call("GET", "/api/auth/me")[0] == 401, "no cookie")
    check(call("GET", "/api/auth/me", cookie="ansekai_session=" + "0" * 64)[0] == 401, "unknown token")

    # A taken email answers like a free one, the sign up must not tell which addresses have accounts
    status, _, text = call("POST", "/api/auth/register", {"email": email, "password": password, "acceptTerms": True})
    check(status == 202 and "code" in json.loads(text), f"email is unique and the answer tells nothing, got {status} {text}")
    check(mail_to(email, "account_exists") is not None, "the owner reads that the email has an account")
    # Nor does its time: the hash of the password runs on both ways, a taken address answered at once
    def timed(address):
        started = time.time()
        call("POST", "/api/auth/register", {"email": address, "password": password, "acceptTerms": True})
        return time.time() - started

    free = min(timed(f"timing.{index}@example.com") for index in range(2))
    taken = min(timed(email) for _ in range(2))  # Five codes of one purpose in 15 minutes, the test takes one more later
    check(taken > free * 0.5, f"a taken email takes as long as a free one, {taken * 1000:.0f} ms against {free * 1000:.0f} ms")
    status, _, text = call("POST", "/api/auth/register", {"email": "terms@example.com", "password": password})
    check(status == 400 and json.loads(text)["error"] == "terms_required", "no account without the terms accepted")
    check(call("POST", "/api/auth/register", {"email": "terms@example.com", "password": password, "acceptTerms": "yes"})[0] == 400, "only a ticked box counts")

    check(call("POST", "/api/auth/register", {"email": "bad", "password": password})[0] == 400, "bad email")
    check(call("POST", "/api/auth/register", {"email": "b@example.com", "password": "short"})[0] == 400, "short password")
    check(call("POST", "/api/auth/register", {"email": "c@example.com", "password": "x" * 129})[0] == 400, "long password")
    check(call("POST", "/api/auth/login", {"email": email}, content_type="text/plain")[0] == 400, "forms of other sites")

    wrong = call("POST", "/api/auth/login", {"email": email, "password": "wrong password"})
    missing = call("POST", "/api/auth/login", {"email": "nobody@example.com", "password": password})
    check(wrong[0] == 401 and missing[0] == 401 and wrong[2] == missing[2], "login errors look the same")

    status, headers, _ = sign_in({"email": email, "password": password})
    check(status == 200, "login")
    second = session_cookie(headers)
    check(second != cookie, "every login has its own session")

    status, headers, _ = call("POST", "/api/auth/logout", cookie=second)
    check(status == 200 and "Max-Age=0" in headers["Set-Cookie"], "logout")
    check(call("GET", "/api/auth/me", cookie=second)[0] == 401, "session is closed")
    check(call("GET", "/api/auth/me", cookie=cookie)[0] == 200, "other session stays")


def test_codes():
    # Every sign in, every sign up and a new password wait for a code that went to the email
    email = "codes@example.com"
    password = "a good password"

    def first(path, body, kind):
        before = len(code_mails(email, kind))
        status, headers, text = call("POST", path, body)
        check(status == 202 and "Set-Cookie" not in headers, f"{path} waits for a code, got {status} {text}")
        return json.loads(text)["code"]["ticket"], new_code(email, kind, before)

    # Nothing is made before the code, a wrong one is told, the right one opens the account once
    ticket, code = first("/api/auth/register", {"email": email, "password": password, "displayName": "Kai", "acceptTerms": True}, "sign_up_code")
    check(sql_count(f"SELECT count(*) FROM users WHERE email = '{email}'") == "0", "no account before the code")
    check(sql_count("SELECT count(*) FROM email_codes WHERE code_hash LIKE '%" + code + "%'") == "0", "the code itself isn't kept")
    wrong = "22222222" if code != "22222222" else "33333333"
    check(re.fullmatch("[2-9A-HJ-NP-Z]{8}", code) is not None, f"eight letters without the ones that look alike, got {code}")
    check(call("POST", "/api/auth/register/code", {"ticket": ticket, "code": wrong})[2] == '{"error":"wrong_code"}', "a wrong code")
    check(call("POST", "/api/auth/login/code", {"ticket": ticket, "code": code})[0] == 410, "a sign up code doesn't sign in")
    status, headers, text = call("POST", "/api/auth/register/code", {"ticket": ticket, "code": code[:4].lower() + "-" + code[4:]})
    check(status == 201 and json.loads(text)["user"]["displayName"] == "Kai" and session_cookie(headers), f"the code opens the account, got {status} {text}")
    check(call("POST", "/api/auth/register/code", {"ticket": ticket, "code": code})[0] == 410, "a code works once")
    check(mail_to(email, "welcome") is not None, "and the welcome comes after it")
    check(sql_count(f"SELECT count(*) FROM terms_acceptances a JOIN users u ON u.id = a.user_id WHERE u.email = '{email}' AND a.kind = 'sign_up' AND a.version <> ''") == "1",
          "the acceptance of the terms is kept with its version")
    before = len(code_mails(email, "sign_up_code"))
    taken = json.loads(call("POST", "/api/auth/register", {"email": email, "password": password, "acceptTerms": True})[2])["code"]["ticket"]
    check(len(code_mails(email, "sign_up_code")) == before, "a taken email gets no code")
    check(call("POST", "/api/auth/register/code", {"ticket": taken, "code": "000000"})[0] == 401, "and its ticket opens nothing")

    # A sign in: the right password only sends the code, five wrong codes end the ticket
    check(call("POST", "/api/auth/login", {"email": email, "password": "wrong password"})[0] == 401, "a wrong password sends nothing")
    ticket, code = first("/api/auth/login", {"email": email, "password": password}, "sign_in_code")
    check(code_mails(email, "sign_in_code")[-1]["subject"] == "Your sign in code", "the mail of a sign in code")
    check(all(call("POST", "/api/auth/login/code", {"ticket": ticket, "code": wrong})[0] == 401 for _ in range(5)), "five wrong codes")
    check(call("POST", "/api/auth/login/code", {"ticket": ticket, "code": code})[0] == 410, "then even the right one is gone")
    check(call("POST", "/api/auth/login/code", {"ticket": "nothing", "code": code})[0] == 410, "a made up ticket")
    ticket, code = first("/api/auth/login", {"email": email, "password": password}, "sign_in_code")
    status, headers, _ = call("POST", "/api/auth/login/code", {"ticket": ticket, "code": code})
    first_session = session_cookie(headers)
    check(status == 200 and call("GET", "/api/auth/me", cookie=first_session)[0] == 200, "the code signs in")
    main_sql(f"UPDATE email_codes SET expires_at = now() WHERE email = '{email}'")

    # A new password: an unknown email gets the same answer, the code changes the password and closes every session
    status, _, text = call("POST", "/api/auth/forgot", {"email": "nobody.here@example.com"})
    check(status == 202 and len(json.loads(text)["code"]["ticket"]) == 64, "an unknown email can't be told apart")
    ticket, code = first("/api/auth/forgot", {"email": email}, "reset_code")
    check(call("POST", "/api/auth/reset", {"ticket": ticket, "code": code, "password": "short"})[0] == 400, "a short password keeps the code")
    status, headers, _ = call("POST", "/api/auth/reset", {"ticket": ticket, "code": code, "password": "a new password"})
    check(status == 200 and session_cookie(headers), "the code sets the new password and signs in")
    check(call("GET", "/api/auth/me", cookie=first_session)[0] == 401, "the old sessions are closed")
    check(mail_to(email, "password_changed") is not None, "the change is told")
    check(call("POST", "/api/auth/login", {"email": email, "password": password})[0] == 401, "the old password is gone")
    check(sign_in({"email": email, "password": "a new password"})[0] == 200, "the new one signs in")

    # An inbox doesn't fill up, five mails in a while and no more. A stranger who asks for them doesn't close the way of the owner: the next ticket takes
    # the code of the newest mail, and it works once
    main_sql(f"DELETE FROM email_codes WHERE email = '{email}'")
    before = len(code_mails(email, "reset_code"))
    tickets = [json.loads(call("POST", "/api/auth/forgot", {"email": email})[2])["code"]["ticket"] for _ in range(8)]
    code = new_code(email, "reset_code", before + 4)
    time.sleep(1)
    check(len(code_mails(email, "reset_code")) == before + 5, f"five mails for eight tickets, got {len(code_mails(email, 'reset_code')) - before}")
    check(call("POST", "/api/auth/reset", {"ticket": tickets[7], "code": wrong, "password": "a newer password"})[0] == 401, "a ticket without a mail isn't open")
    status, headers, _ = call("POST", "/api/auth/reset", {"ticket": tickets[7], "code": code, "password": "a newer password"})
    check(status == 200 and session_cookie(headers), f"the last ticket takes the code of the newest mail, got {status}")
    check(call("POST", "/api/auth/reset", {"ticket": tickets[6], "code": code, "password": "a stolen password"})[0] == 410, "the code opens nothing after that, and neither do the other tickets")
    check(call("POST", "/api/auth/login/code", {"ticket": tickets[5], "code": code})[0] == 410, "and never another step")
    main_sql(f"DELETE FROM email_codes WHERE email = '{email}'")

    # Codes go out before everything else that waits, and one that ran out not at all
    main_sql("INSERT INTO mail_outbox (to_address, template, values, next_at) SELECT 'flood' || n || '@example.com', 'welcome', '{\"name\":\"Flood\"}', now() FROM generate_series(1, 300) n")
    main_sql("INSERT INTO mail_outbox (to_address, template, values, priority, expires_at) VALUES ('late@example.com', 'sign_in_code', '{\"code\":\"AAAA AAAA\",\"minutes\":10}', 0, now() - interval '1 second')")
    ticket, code = first("/api/auth/login", {"email": email, "password": "a newer password"}, "sign_in_code")
    waiting = int(main_sql("SELECT count(*) FROM mail_outbox WHERE sent_at IS NULL AND to_address LIKE 'flood%'"))
    check(waiting > 0, "the code passes the mails that waited longer")
    check(code_mails("late@example.com", "sign_in_code") == [], "a code that ran out stays here")
    main_sql("DELETE FROM mail_outbox WHERE to_address LIKE 'flood%' OR to_address = 'late@example.com'")


def test_access_ends():
    """A new password and a new email end everything that opened the account before, also what was still on its way."""
    password = "a good password"

    def session_of(headers):
        return session_cookie(headers)

    def first(path, body, kind, address, cookie=None):
        before = len(code_mails(address, kind))
        status, _, text = call("POST", path, body, cookie=cookie)
        check(status == 202, f"{path} waits for a code, got {status} {text}")
        return json.loads(text)["code"]["ticket"], new_code(address, kind, before)

    # A sign in and a move that wait for their codes, then a new password: neither code opens anything
    address = "ends.reset@example.com"
    owner = new_account(address)
    waiting, waiting_code = first("/api/auth/login", {"email": address, "password": password}, "sign_in_code", address)
    moving, moving_code = first("/api/account/email", {"email": "ends.moved@example.com", "password": password}, "email_code", "ends.moved@example.com", owner)
    ticket, code = first("/api/auth/forgot", {"email": address}, "reset_code", address)
    status, headers, _ = call("POST", "/api/auth/reset", {"ticket": ticket, "code": code, "password": "a new password"})
    fresh = session_of(headers)
    check(status == 200 and fresh, "a new password")
    check(call("POST", "/api/auth/login/code", {"ticket": waiting, "code": waiting_code})[0] == 410, "a sign in with the old password doesn't end after the new one")
    check(call("POST", "/api/account/email/code", {"ticket": moving, "code": moving_code}, cookie=fresh)[0] == 410, "nor does a move that was asked for before it")
    changed = mail_to(address, "password_changed")
    check("deploy" not in mail_text(changed).lower(), "an account without keys hears nothing of keys")

    # The code went to the old address, then the account moved: whoever reads that inbox now sets no password
    ticket, code = first("/api/auth/forgot", {"email": address}, "reset_code", address)
    moving, moving_code = first("/api/account/email", {"email": "ends.moved@example.com", "password": "a new password"}, "email_code", "ends.moved@example.com", fresh)
    check(call("POST", "/api/account/email/code", {"ticket": moving, "code": moving_code}, cookie=fresh)[0] == 200, "the account moves")
    check(call("GET", "/api/auth/me", cookie=fresh)[0] == 200, "the session that moved it stays")
    check(call("POST", "/api/auth/reset", {"ticket": ticket, "code": code, "password": "a stolen password"})[0] == 410, "a code of the old address is over")
    check(sign_in({"email": "ends.moved@example.com", "password": "a new password"})[0] == 200, "the password is the one of the owner")

    # The access ends while a sign in is on its last step: it holds the account, then finds that it changed
    user = main_sql("SELECT id FROM users WHERE email = 'ends.moved@example.com'")
    ticket, code = first("/api/auth/login", {"email": "ends.moved@example.com", "password": "a new password"}, "sign_in_code", "ends.moved@example.com")
    before = main_sql(f"SELECT count(*) FROM sessions WHERE user_id = '{user}'")
    held = threading.Thread(target=main_sql, args=(f"BEGIN; UPDATE users SET access_epoch = access_epoch + 1 WHERE id = '{user}'; SELECT pg_sleep(1.5); COMMIT",))
    held.start()
    time.sleep(0.5)
    status, headers, text = call("POST", "/api/auth/login/code", {"ticket": ticket, "code": code})
    held.join()
    check(status == 410 and not session_of(headers) and main_sql(f"SELECT count(*) FROM sessions WHERE user_id = '{user}'") == before,
          f"no session is made with a password that ended meanwhile, got {status} {text}")

    # The keys of its games go on, the mail says how many
    address = "ends.keys@example.com"
    owner = new_account(address)
    game = json.loads(create_game(owner, "Ends Keys")[2])["game"]["id"]
    status, _, text = call("POST", "/api/deploy-keys/create", {"gameId": game, "name": "CI", "scopes": ["read"]}, cookie=owner)
    secret = json.loads(text)["secret"]
    ticket, code = first("/api/auth/forgot", {"email": address}, "reset_code", address)
    check(call("POST", "/api/auth/reset", {"ticket": ticket, "code": code, "password": "a new password"})[0] == 200, "a new password for the owner of a key")
    check(call("GET", "/api/deploy/whoami", extra={"Authorization": f"Bearer {secret}"})[0] == 200, "a tool goes on with its key")
    check("Deploy keys of your games that still work: 1" in mail_text(mail_to(address, "password_changed")), "and the owner hears of it")


def test_cors():
    status, headers, _ = call("OPTIONS", "/api/players/login")
    check(status == 204, "preflight answers")
    check(headers["Access-Control-Allow-Origin"] == "*", "preflight allows browser games")
    check("X-Ansekai-Key" in headers["Access-Control-Allow-Headers"], "preflight allows the key")
    check("Authorization" in headers["Access-Control-Allow-Headers"], "preflight allows the token")
    check("X-Ansekai-Protocol" in headers["Access-Control-Expose-Headers"], "browser games can read the road")

    status, headers, _ = call("POST", "/api/players/login", {})
    check(status == 401 and headers["Access-Control-Allow-Origin"] == "*", "errors reach browser games too")

    check(call("GET", "/api/players/me", extra={"X-Ansekai-Key": "wrong"})[1]["Access-Control-Allow-Origin"] == "*", "get has cors")
    check("Access-Control-Allow-Origin" not in call("GET", "/api/auth/me")[1], "the panel stays closed to other sites")


def test_sql_injection():
    text = "' OR 1=1; DROP TABLE users; --"

    check(call("POST", "/api/auth/login", {"email": f"{text}@example.com", "password": "x" * 8})[0] == 401, "injection")
    check(call("GET", "/api/auth/me")[0] == 401, "tables are still there")


def google_callback(state, code="good", cookie=None):
    query = urllib.parse.urlencode({"state": state, "code": code})

    return call("GET", f"/api/auth/google/callback?{query}", cookie=cookie if cookie is not None else f"ansekai_oauth_state={state}")


def test_google():
    status, headers, _ = call("GET", "/api/auth/google")
    location = headers["Location"]
    check(status == 302 and location.startswith("https://accounts.google.com/"), "google redirect")
    check(f"redirect_uri={urllib.parse.quote(PUBLIC, safe='')}" in location, "redirect uri")

    state = re.search(r"state=([0-9a-f]+)", location).group(1)
    check(f"ansekai_oauth_state={state}" in headers["Set-Cookie"], "state cookie")

    now = int(time.time())
    google_claims.clear()
    google_claims.update(iss="https://accounts.google.com", aud=CLIENT_ID, exp=now + 600, sub="g-1", email="G@Example.com", email_verified=True, name="Google User")

    status, headers, _ = google_callback(state)
    check(status == 302 and headers["Location"] == PUBLIC + "/dashboard", "google login")
    cookie = session_cookie(headers)
    status, _, text = call("GET", "/api/auth/me", cookie=cookie)
    check(status == 200 and json.loads(text)["user"]["displayName"] == "Google User", "google session")

    status, headers, _ = google_callback(state)
    check(session_cookie(headers) and call("GET", "/api/auth/me", cookie=session_cookie(headers))[2] == text, "second login finds the account")

    def refused(name, **change):
        google_claims.update(change)
        status, headers, _ = google_callback(state)
        check(status == 302 and "error=google_failed" in headers["Location"] and not session_cookie(headers), name)

    status, headers, _ = google_callback(state, cookie="ansekai_oauth_state=other")
    check("error=google_failed" in headers["Location"], "stolen state")
    status, headers, _ = google_callback(state, code="bad")
    check("error=google_failed" in headers["Location"], "bad code")

    good = dict(google_claims)
    refused("other audience", aud="someone-else")
    google_claims.update(good)
    refused("expired token", exp=now - 10)
    google_claims.update(good)
    refused("unverified email", email_verified=False)
    google_claims.update(good)
    refused("other issuer", iss="https://evil.example.com")
    google_claims.update(good)

    # A Google account must not join a password account that nobody proved to own
    sign_up({"email": "owner@example.com", "password": "a good password"})
    google_claims.update(sub="g-2", email="owner@example.com")
    status, headers, _ = google_callback(state)
    check("error=email_taken" in headers["Location"] and not session_cookie(headers), "email taken")

    # An account of Google has no password to give for a new email: a code sent to the address it has stands for it, a session alone can't move it
    before_new, before_old = len(code_mails("g.new@example.com", "email_code")), len(code_mails("g@example.com", "email_code"))
    status, _, text = call("POST", "/api/account/email", {"email": "g.new@example.com"}, cookie=cookie)
    sent = json.loads(text)
    check(status == 202 and sent.get("current", {}).get("email") == "g@example.com", f"a code goes to the address it has too, got {status} {text}")
    new_one, old_one = new_code("g.new@example.com", "email_code", before_new), new_code("g@example.com", "email_code", before_old)
    status, _, text = call("POST", "/api/account/email/code", {"ticket": sent["code"]["ticket"], "code": new_one}, cookie=cookie)
    check(status == 400 and json.loads(text)["error"] == "current_code_required", f"the code of the new address alone keeps nothing, got {status} {text}")
    status, _, text = call("POST", "/api/account/email/code", {"ticket": sent["code"]["ticket"], "code": new_one, "currentTicket": sent["current"]["ticket"], "currentCode": old_one},
                           cookie=cookie)
    check(status == 200 and json.loads(text)["email"] == "g.new@example.com", f"both codes move it, got {status} {text}")


def test_order():
    login = json.dumps({"email": "player@example.com", "password": "a good password"}).encode()
    # The panel of this machine, like every request of the tests: a stranger would meet the limits of sign ins
    panel = b"".join(f"{name}: {value}\r\n".encode() for name, value in PANEL.items())
    blocking = b"POST /api/auth/login HTTP/1.1\r\n" + panel + b"Content-Type: application/json\r\nContent-Length: " + str(len(login)).encode() + b"\r\n\r\n" + login
    inline = b"GET /api/hello HTTP/1.1\r\n" + panel + b"\r\n"
    closing = b"GET /api/hello HTTP/1.1\r\n" + panel + b"Connection: close\r\n\r\n"

    client = socket.create_connection(("127.0.0.1", PORT), timeout=5)
    client.sendall(blocking + inline + blocking + closing)

    data = b""
    while True:
        part = client.recv(65536)
        if not part:
            break
        data += part

    bodies = re.findall(rb"\r\n\r\n(\{.*?\}\}?)(?=HTTP|$)", data)
    check(len(bodies) == 4, "four responses")
    check(b"ticket" in bodies[0] and b"Hello" in bodies[1] and b"ticket" in bodies[2] and b"Hello" in bodies[3], f"responses keep the order, got {bodies}")


def test_profile():
    # The name and the picture of an account, each only for itself
    owner = new_account("profile@example.com")
    stranger = new_account("profile.stranger@example.com")

    def name(value, cookie=owner):
        status, _, text = call("POST", "/api/account/name", {"displayName": value}, cookie=cookie)
        return status, json.loads(text) if text else {}

    check(name("")[1].get("error") == "invalid_name" and name("x" * 81)[1].get("error") == "invalid_name", "a name has something in it and isn't too long")
    status, body = name("  Ayşe Kaya  ")
    check(status == 200 and body["user"]["displayName"] == "Ayşe Kaya", f"a name is saved without its spaces, got {status} {body}")
    check(json.loads(call("GET", "/api/auth/me", cookie=owner)[2])["user"]["displayName"] == "Ayşe Kaya", "and stays")
    check(call("POST", "/api/account/name", {"displayName": "x"})[0] == 401, "a name needs an account")

    def raw(method, path, data=None, kind=None, cookie=owner):
        # Bytes both ways, call reads text
        request = urllib.request.Request(BASE + path, data=data, method=method, headers={**PANEL, "Cookie": cookie, **({"Content-Type": kind} if kind else {})})

        try:
            response = urllib.request.urlopen(request, timeout=5)
        except urllib.error.HTTPError as error:
            response = error

        return response.status if hasattr(response, "status") else response.code, response.headers, response.read()

    def upload(data, kind="image/png", cookie=owner):
        status, _, text = raw("POST", "/api/account/avatar", data, kind, cookie)
        return status, json.loads(text) if text else {}

    png = b"\x89PNG\r\n\x1a\n" + bytes(range(256)) * 4
    check(json.loads(call("GET", "/api/auth/me", cookie=owner)[2])["user"]["avatar"] is None, "an account starts without a picture")
    check(upload(b"<svg onload=alert(1)>", "image/svg+xml")[1].get("error") == "invalid_avatar", "only PNG, JPEG and WebP, an SVG could run code")
    check(upload(png, "text/plain")[0] == 415, "a type a form could send is refused")
    big = upload(b"\x89PNG\r\n\x1a\n" + b"x" * (256 * 1024))
    check(big[0] == 413, f"a picture has a size, got {big}")

    status, body = upload(png)
    address = body.get("user", {}).get("avatar") or ""
    check(status == 200 and address.startswith("/api/account/avatar?v="), f"a picture is saved and has an address, got {status} {body}")

    status, headers, data = raw("GET", address)
    check(status == 200 and data == png and headers.get("Content-Type") == "image/png" and "immutable" in headers.get("Cache-Control", ""),
          f"it comes back whole as a PNG the browser keeps, got {status} {len(data)} of {len(png)} bytes {dict(headers)}")
    check(raw("GET", "/api/account/avatar", cookie=stranger)[0] == 404, "another account has none of its own and sees nothing")

    check(call("POST", "/api/account/avatar/remove", {}, cookie=owner)[0] == 200, "a picture can go")
    check(json.loads(call("GET", "/api/auth/me", cookie=owner)[2])["user"]["avatar"] is None, "and is gone")
