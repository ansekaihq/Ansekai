#!/usr/bin/env python3
"""Runs the real server against a test database and a fake Google.

Usage: e2e.py path/to/anteiku

Usage of the network lives in ScyllaDB, the tests use the container of a developer:
    docker run -d --name anteiku-scylla-dev -p 127.0.0.1:9142:9042 scylladb/scylla:2025.1 --smp 1 --memory 1G --overprovisioned 1 --developer-mode 1
"""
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

PORT = 4100
GOOGLE_PORT = 4101
TLS_PORT = 4102
TCP_PORT = 4103
UDP_PORT = 4104
GOSSIP_PORT = 4105
SMTP_PORT = 4106  # A mail server of the tests, it keeps every mail it gets
PEER_PORT = 4107  # Members call each other here over TCP and QUIC
SCYLLA_PORT = int(os.environ.get("E2E_SCYLLA_PORT", "9142"))
SCYLLA_CONTAINER = os.environ.get("E2E_SCYLLA_CONTAINER", "anteiku-scylla-dev")  # Usage of the network lives in this ScyllaDB
SCYLLA_KEYSPACE = "anteiku_test"
WITH_SCYLLA = not os.environ.get("E2E_NO_SCYLLA")  # Without it a server keeps logs and usage for itself, the network tests need it
BASE = f"http://127.0.0.1:{PORT}"
SECURE_BASE = f"https://127.0.0.1:{TLS_PORT}"
PUBLIC = "http://public.test"
MAIN_NAME = BASE  # The others reach the main of the tests here, a member is known by the address it is reached at
DATABASE = "anteiku_test"
ADMIN = ["-h", "localhost", "-U", "postgres"]
CLIENT_ID = "test-client"

google_claims = {}


def jwt(claims):
    payload = base64.urlsafe_b64encode(json.dumps(claims).encode()).rstrip(b"=").decode()
    return f"e30.{payload}.signature"


mails = []
mails_lock = threading.Lock()


class FakeSmtp(socketserver.StreamRequestHandler):
    """Speaks just enough SMTP for curl and keeps what arrives."""

    def reply(self, line):
        self.wfile.write(line.encode() + b"\r\n")

    def handle(self):
        self.reply("220 tests")
        recipients = []

        while True:
            line = self.rfile.readline()

            if not line:
                return

            command = line.decode(errors="replace").strip()
            verb = command.split(" ")[0].upper()

            if verb in ("EHLO", "HELO"):
                self.wfile.write(b"250-tests\r\n250 8BITMIME\r\n")
            elif verb == "RCPT":
                recipients.append(command.split("<", 1)[1].rstrip(">"))
                self.reply("250 OK")
            elif verb == "DATA":
                self.reply("354 go on")
                data = b""

                while not data.endswith(b"\r\n.\r\n"):
                    data += self.rfile.readline()

                message = email.message_from_bytes(data[:-5], policy=email.policy.default)

                with mails_lock:
                    mails.append({"to": recipients[:], "kind": message["X-Anteiku-Mail"], "subject": str(message["Subject"]), "message": message})

                recipients.clear()
                self.reply("250 kept")
            elif verb == "QUIT":
                self.reply("221 bye")
                return
            else:
                self.reply("250 OK")


def mail_to(address, kind, seconds=10):
    # The outbox is read every few seconds, a mail takes a moment
    ending = time.time() + seconds

    while time.time() < ending:
        with mails_lock:
            found = [mail for mail in mails if address in mail["to"] and mail["kind"] == kind]

        if found:
            return found[-1]

        time.sleep(0.2)

    return None


def mail_text(mail):
    return mail["message"].get_body(preferencelist=("plain",)).get_content()


class FakeGoogle(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        form = urllib.parse.parse_qs(self.rfile.read(int(self.headers["Content-Length"])).decode())

        if form.get("code") != ["good"] or form.get("client_secret") != ["test-secret"]:
            self.send_response(400)
            self.end_headers()
            return

        body = json.dumps({"id_token": jwt(google_claims)}).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


opener = urllib.request.build_opener(NoRedirect)
tls_context = ssl.create_default_context()
tls_context.check_hostname = False
tls_context.verify_mode = ssl.CERT_NONE


def call(method, path, body=None, cookie=None, content_type="application/json", extra=None, base=BASE):
    data = json.dumps(body).encode() if body is not None else (b"" if method == "POST" else None)
    headers = {}

    if data is not None and content_type:
        headers["Content-Type"] = content_type

    if cookie:
        headers["Cookie"] = cookie

    headers.update(extra or {})

    request = urllib.request.Request(base + path, data=data, method=method, headers=headers)
    active = urllib.request.build_opener(NoRedirect, urllib.request.HTTPSHandler(context=tls_context)) if base == SECURE_BASE else opener

    try:
        response = active.open(request, timeout=5)
    except urllib.error.HTTPError as error:
        response = error

    text = response.read().decode()

    return response.status if hasattr(response, "status") else response.code, response.headers, text


def session_cookie(headers):
    for value in headers.get_all("Set-Cookie") or []:
        match = re.match(r"(anteiku_session=[0-9a-f]+);", value)

        if match:
            return match.group(1)


def check(condition, name):
    if not condition:
        print(f"FAILED: {name}")
        sys.exit(1)


def wait_for_server(port=PORT):
    for _ in range(100):
        try:
            socket.create_connection(("127.0.0.1", port), timeout=0.2).close()
            return
        except OSError:
            time.sleep(0.05)

    check(False, "server starts")


def test_mails():
    # Mails to an account: the sign up, every sign in, games and changes of how players sign in
    address = "mail.owner@example.com"
    status, headers, _ = call("POST", "/api/auth/register", {"email": address, "password": "a good password", "displayName": "Mira"})
    owner = session_cookie(headers)
    check(status == 201, "an account for mails")
    welcome = mail_to(address, "welcome")
    check(welcome is not None and welcome["subject"] == "Welcome to Anteiku", f"a welcome mail, got {welcome and welcome['subject']}")
    message = welcome["message"]
    check(message["From"] == "Anteiku <no-reply@anteiku.test>" and message["Reply-To"] == "support@anteiku.test", "it comes from the address of the config")
    check("Hi Mira," in mail_text(welcome) and "Open the panel" in mail_text(welcome) and "Open the panel" in message.get_body(preferencelist=("html",)).get_content(), "text and HTML")
    pictures = [part for part in message.walk() if part["Content-ID"]]
    html = message.get_body(preferencelist=("html",)).get_content()
    check({part["Content-ID"] for part in pictures} == {"<logo@anteiku>"} and "cid:logo@anteiku" in html and "/mail/" not in html,
          "the pictures travel inside the mail")

    # The frontend tells the address of its visitor, this machine before the setup
    call("POST", "/api/auth/login", {"email": address, "password": "a good password"}, extra={"X-Anteiku-Client": "127.0.0.9"})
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

    status, headers, text = call("POST", "/api/auth/register", {"email": "Player@Example.com", "password": password, "displayName": "Player"})
    check(status == 201, "register")
    check(json.loads(text)["user"]["email"] == email, "email is normalized")
    check("HttpOnly" in headers["Set-Cookie"] and "SameSite=Lax" in headers["Set-Cookie"], "cookie flags")
    cookie = session_cookie(headers)

    check(call("GET", "/api/auth/me", cookie=cookie)[0] == 200, "session works")
    check(call("GET", "/api/auth/me")[0] == 401, "no cookie")
    check(call("GET", "/api/auth/me", cookie="anteiku_session=" + "0" * 64)[0] == 401, "unknown token")

    status, _, text = call("POST", "/api/auth/register", {"email": email, "password": password})
    check(status == 409 and "email_taken" in text, "email is unique")

    check(call("POST", "/api/auth/register", {"email": "bad", "password": password})[0] == 400, "bad email")
    check(call("POST", "/api/auth/register", {"email": "b@example.com", "password": "short"})[0] == 400, "short password")
    check(call("POST", "/api/auth/register", {"email": "c@example.com", "password": "x" * 129})[0] == 400, "long password")
    check(call("POST", "/api/auth/login", {"email": email}, content_type="text/plain")[0] == 400, "forms of other sites")

    wrong = call("POST", "/api/auth/login", {"email": email, "password": "wrong password"})
    missing = call("POST", "/api/auth/login", {"email": "nobody@example.com", "password": password})
    check(wrong[0] == 401 and missing[0] == 401 and wrong[2] == missing[2], "login errors look the same")

    status, headers, _ = call("POST", "/api/auth/login", {"email": email, "password": password})
    check(status == 200, "login")
    second = session_cookie(headers)
    check(second != cookie, "every login has its own session")

    status, headers, _ = call("POST", "/api/auth/logout", cookie=second)
    check(status == 200 and "Max-Age=0" in headers["Set-Cookie"], "logout")
    check(call("GET", "/api/auth/me", cookie=second)[0] == 401, "session is closed")
    check(call("GET", "/api/auth/me", cookie=cookie)[0] == 200, "other session stays")


def new_account(email):
    status, headers, text = call("POST", "/api/auth/register", {"email": email, "password": "a good password"})
    check(status == 201, f"register for games, got {status} {text}")

    return session_cookie(headers)


def give_plan(cookie, plan):
    # Payments live on a page of the frontend, a test gives the plan the way the admin of the server does
    user = json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]["id"]
    subprocess.run(["psql", *ADMIN, DATABASE, "-c", f"UPDATE users SET plan = '{plan}', account_revision = account_revision + 1 WHERE id = '{user}'"],
                   check=True, capture_output=True)
    return 200


def create_game(cookie, name):
    return call("POST", "/api/games", {"name": name}, cookie=cookie)


def test_games():
    cookie = new_account("game.owner@example.com")

    check(call("GET", "/api/games")[0] == 401, "games need a session")
    check(call("POST", "/api/games", {"name": "x"})[0] == 401, "creating needs a session")
    check(call("POST", "/api/plan", {"plan": "live"})[0] == 401, "plans need a session")

    me = json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]
    check(me["plan"] == "solo" and me["gameLimit"] == 1, "accounts start on solo")
    check(json.loads(call("GET", "/api/games", cookie=cookie)[2])["games"] == [], "no games at first")

    check(create_game(cookie, "   ")[0] == 400, "empty name")
    check(create_game(cookie, "x" * 61)[0] == 400, "long name")
    check(create_game(cookie, "bad\nname")[0] == 400, "control characters")
    check(call("POST", "/api/games", {"name": "x"}, cookie=cookie, content_type="text/plain")[0] == 400, "forms of other sites")

    status, _, text = create_game(cookie, "  Ashen Pact  ")
    check(status == 201 and json.loads(text)["game"]["name"] == "Ashen Pact", "create a game")

    status, _, text = create_game(cookie, "Second")
    check(status == 403 and "game_limit" in text, "solo limit")

    check(call("POST", "/api/plan", {"plan": "gold"}, cookie=cookie)[0] == 400, "unknown plan")
    check(call("POST", "/api/plan", {"plan": "studio"}, cookie=cookie, content_type="text/plain")[0] == 400, "plan from other sites")
    status, _, text = call("POST", "/api/plan", {"plan": "studio"}, cookie=cookie)
    check(status == 402 and json.loads(text)["error"] == "payment_required", "a plan that costs more is paid for first")
    check(json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]["plan"] == "solo", "nothing changes before the payment")
    check(give_plan(cookie, "studio") == 200, "upgrade")
    me = json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]
    check(me["plan"] == "studio" and me["gameLimit"] == 5, "plan is saved")

    status, _, text = create_game(cookie, "ashen pact")
    check(status == 409 and "name_taken" in text, "names ignore case")
    check(create_game(cookie, "Second")[0] == 201, "room after the upgrade")

    games = json.loads(call("GET", "/api/games", cookie=cookie)[2])["games"]
    check([game["name"] for game in games] == ["Second", "Ashen Pact"], "newest game first")
    check(games[0]["createdAt"].endswith("Z"), "dates are in UTC")

    status, _, text = call("POST", "/api/plan", {"plan": "solo"}, cookie=cookie)
    check(status == 409 and "too_many_games" in text, "downgrade keeps the games")
    check(json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]["plan"] == "studio", "refused downgrade changes nothing")

    other = new_account("game.other@example.com")
    check(json.loads(call("GET", "/api/games", cookie=other)[2])["games"] == [], "games are private")
    check(create_game(other, "Ashen Pact")[0] == 201, "two accounts can use one name")

    check(give_plan(cookie, "live") == 200, "live plan")
    me = json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]
    check(me["gameLimit"] is None, "live has no limit")

    text = "'; DROP TABLE games; --"
    check(create_game(cookie, text)[0] == 201, "injection is only a name")
    check(len(json.loads(call("GET", "/api/games", cookie=cookie)[2])["games"]) == 3, "table survives")


def test_game_limit_race():
    cookie = new_account("game.racer@example.com")
    results = []

    def attempt(index):
        results.append(create_game(cookie, f"Game {index}")[0])

    threads = [threading.Thread(target=attempt, args=(index,)) for index in range(8)]

    for thread in threads:
        thread.start()

    for thread in threads:
        thread.join()

    check(results.count(201) == 1 and results.count(403) == 7, "the last place goes to one request")
    check(len(json.loads(call("GET", "/api/games", cookie=cookie)[2])["games"]) == 1, "limit holds under load")


def game_detail(cookie, game_id):
    return json.loads(call("GET", f"/api/game?id={game_id}", cookie=cookie)[2])["game"]


def test_modules():
    owner = new_account("module.owner@example.com")
    stranger = new_account("module.stranger@example.com")
    game_id = json.loads(create_game(owner, "Module Game")[2])["game"]["id"]
    method = {"gameId": game_id, "method": "email_password", "enabled": True}
    delivery = {"gameId": game_id, "module": "auth", "mode": "http", "delivery": "reliable_unordered", "encryption": "chacha20_poly1305", "keyExchange": "tls"}

    check(call("GET", f"/api/game?id={game_id}")[0] == 401, "game needs a session")
    check(call("GET", f"/api/game?id={game_id}", cookie=stranger)[0] == 404, "game of someone else")
    check(call("GET", "/api/game?id=not-a-uuid", cookie=owner)[0] == 404, "bad game id")

    game = game_detail(owner, game_id)
    check(game["modules"]["auth"]["delivery"] == "reliable", "modules start reliable")
    check(game["modules"]["auth"]["mode"] == "http", "modules start on http")
    check(game["modules"]["auth"]["encryption"] == "chacha20_poly1305", "encryption is on by default")
    check(game["authMethods"]["emailPassword"] is False, "methods start off")
    check(len(game["apiKey"]) == 32, "games get a key")

    check(call("POST", "/api/game/module", delivery, cookie=stranger)[0] == 404, "delivery of someone else")
    check(call("POST", "/api/game/auth-method", method, cookie=stranger)[0] == 404, "method of someone else")
    check(call("POST", "/api/game/module", delivery)[0] == 401, "delivery needs a session")
    check(call("POST", "/api/game/module", delivery, cookie=owner, content_type="text/plain")[0] == 400, "delivery from other sites")
    check(call("POST", "/api/game/module", {**delivery, "delivery": "smoke"}, cookie=owner)[0] == 400, "unknown delivery")
    check(call("POST", "/api/game/module", {**delivery, "delivery": "unreliable"}, cookie=owner)[0] == 400, "auth can't be lost")
    check(call("POST", "/api/game/module", {**delivery, "delivery": "sequenced"}, cookie=owner)[0] == 400, "auth can't be dropped")
    check(call("POST", "/api/game/module", {**delivery, "module": "magic"}, cookie=owner)[0] == 400, "unknown module")
    check(call("POST", "/api/game/module", {**delivery, "mode": "pigeon"}, cookie=owner)[0] == 400, "unknown mode")
    check(call("POST", "/api/game/module", {**delivery, "encryption": "none"}, cookie=owner)[0] == 400, "auth stays encrypted")
    check(call("POST", "/api/game/module", {**delivery, "keyExchange": "ml_kem_9000"}, cookie=owner)[0] == 400, "unknown key exchange")
    check(call("POST", "/api/game/auth-method", {**method, "method": "pigeon"}, cookie=owner)[0] == 400, "unknown method")
    check(call("POST", "/api/game/auth-method", {**method, "enabled": "yes"}, cookie=owner)[0] == 400, "enabled is a boolean")

    check(call("POST", "/api/game/module", delivery, cookie=owner)[0] == 200, "set delivery")
    check(game_detail(owner, game_id)["modules"]["auth"]["delivery"] == "reliable_unordered", "delivery is saved")
    check(call("POST", "/api/game/module", {**delivery, "delivery": "reliable"}, cookie=owner)[0] == 200, "set delivery again")
    check(game_detail(owner, game_id)["modules"]["auth"]["delivery"] == "reliable", "delivery is updated")

    return owner, game_id


def test_players(owner, game_id):
    key = {"X-Anteiku-Key": game_detail(owner, game_id)["apiKey"]}
    account = {"email": "Hero@Example.com", "password": "a good password"}

    def player(path, body, extra=key):
        return call("POST", f"/api/players/{path}", body, extra=extra)

    check(player("register", account)[0] == 403, "method is off")
    check(player("login", account)[0] == 403, "login is off too")

    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "turn method on")

    check(player("register", account, {})[0] == 401, "no key")
    check(player("register", account, {"X-Anteiku-Key": "wrong"})[0] == 401, "wrong key")
    check(call("POST", "/api/players/register", account, content_type="text/plain", extra=key)[0] == 400, "player forms of other sites")
    check(player("register", {**account, "email": "bad"})[0] == 400, "bad player email")
    check(player("register", {**account, "password": "short"})[0] == 400, "short player password")

    status, _, text = player("register", account)
    body = json.loads(text)
    check(status == 201 and body["player"]["email"] == "hero@example.com", "register a player")
    check("password" not in text, "hash stays on the server")
    token = {**key, "Authorization": "Bearer " + body["token"]}

    check(call("GET", "/api/players/me", extra=token)[0] == 200, "player session works")
    check(call("GET", "/api/players/me", extra=key)[0] == 401, "player needs a token")
    check(call("GET", "/api/players/me", cookie=owner, extra=key)[0] == 401, "panel cookie is no token")

    status, _, text = player("register", account)
    check(status == 409 and "email_taken" in text, "player email is unique in a game")

    wrong = player("login", {**account, "password": "wrong password"})
    missing = player("login", {"email": "ghost@example.com", "password": "a good password"})
    check(wrong[0] == 401 and missing[0] == 401 and wrong[2] == missing[2], "player login errors look the same")

    status, _, text = player("login", account)
    check(status == 200, "player login")
    second = {**key, "Authorization": "Bearer " + json.loads(text)["token"]}

    check(give_plan(owner, "live") == 200, "room for a second game")
    other_id = json.loads(create_game(owner, "Other Game")[2])["game"]["id"]
    other_key = {"X-Anteiku-Key": game_detail(owner, other_id)["apiKey"]}
    check(call("GET", "/api/players/me", extra={**other_key, "Authorization": second["Authorization"]})[0] == 401, "token works in one game")

    call("POST", "/api/game/auth-method", {"gameId": other_id, "method": "email_password", "enabled": True}, cookie=owner)
    check(call("POST", "/api/players/login", account, extra=other_key)[0] == 401, "accounts are per game")
    check(call("POST", "/api/players/register", account, extra=other_key)[0] == 201, "one email can join two games")

    check(call("POST", "/api/players/logout", extra=second)[0] == 200, "player logout")
    check(call("GET", "/api/players/me", extra=second)[0] == 401, "player session is closed")
    check(call("GET", "/api/players/me", extra=token)[0] == 200, "other player session stays")

    call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": False}, cookie=owner)
    check(player("login", account)[0] == 403, "turning off stops logins")


def aead_for(encryption, key):
    if encryption == "chacha20_poly1305":
        return ChaCha20Poly1305(key)

    if encryption == "aes_256_gcm":
        return AESGCM(key)

    if encryption == "aes_128_gcm":
        return AESGCM(key[:16])

    if encryption == "aes_256_gcm_siv":
        return AESGCMSIV(key)

    if encryption == "aes_128_gcm_siv":
        return AESGCMSIV(key[:16])

    return Aria(key)


class Aria:
    """The test client has no ARIA, so it asks libcrypto directly."""

    library = ctypes.CDLL("libcrypto.so.3")

    def __init__(self, key):
        self.key = key
        self.library.EVP_CIPHER_fetch.restype = ctypes.c_void_p
        self.library.EVP_CIPHER_fetch.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p]
        self.library.EVP_CIPHER_CTX_new.restype = ctypes.c_void_p
        self.library.EVP_EncryptInit_ex.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p]
        self.library.EVP_DecryptInit_ex.argtypes = self.library.EVP_EncryptInit_ex.argtypes
        update = [ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(ctypes.c_int), ctypes.c_char_p, ctypes.c_int]
        self.library.EVP_EncryptUpdate.argtypes = update
        self.library.EVP_DecryptUpdate.argtypes = update
        final = [ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(ctypes.c_int)]
        self.library.EVP_EncryptFinal_ex.argtypes = final
        self.library.EVP_DecryptFinal_ex.argtypes = final
        self.library.EVP_CIPHER_CTX_ctrl.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_void_p]
        self.library.EVP_CIPHER_CTX_free.argtypes = [ctypes.c_void_p]
        self.cipher = self.library.EVP_CIPHER_fetch(None, b"ARIA-256-GCM", None)

    def encrypt(self, nonce, data, aad):
        context = self.library.EVP_CIPHER_CTX_new()
        size = ctypes.c_int()
        out = ctypes.create_string_buffer(len(data))
        tag = ctypes.create_string_buffer(16)
        self.library.EVP_EncryptInit_ex(context, self.cipher, None, self.key, nonce)
        self.library.EVP_EncryptUpdate(context, None, ctypes.byref(size), aad, len(aad))
        self.library.EVP_EncryptUpdate(context, out, ctypes.byref(size), data, len(data))
        self.library.EVP_EncryptFinal_ex(context, tag, ctypes.byref(size))
        self.library.EVP_CIPHER_CTX_ctrl(context, 0x10, 16, tag)
        self.library.EVP_CIPHER_CTX_free(context)

        return out.raw + tag.raw

    def decrypt(self, nonce, sealed, aad):
        context = self.library.EVP_CIPHER_CTX_new()
        size = ctypes.c_int()
        out = ctypes.create_string_buffer(len(sealed))
        self.library.EVP_DecryptInit_ex(context, self.cipher, None, self.key, nonce)
        self.library.EVP_CIPHER_CTX_ctrl(context, 0x11, 16, ctypes.create_string_buffer(sealed[-16:], 16))
        self.library.EVP_DecryptUpdate(context, None, ctypes.byref(size), aad, len(aad))
        self.library.EVP_DecryptUpdate(context, out, ctypes.byref(size), sealed[:-16], len(sealed) - 16)
        written = size.value
        status = self.library.EVP_DecryptFinal_ex(context, out, ctypes.byref(size))
        self.library.EVP_CIPHER_CTX_free(context)
        check(status == 1, "aria tag")

        return out.raw[:written]


class Link:
    """A game client of the Self protocol, it talks like an SDK would."""

    def __init__(self, session):
        self.id = bytes.fromhex(session["sessionId"])
        self.key = bytes.fromhex(session["key"])
        self.aead = aead_for(session["encryption"], self.key)
        self.counter = 0
        self.message = 0
        self.pushes = []

    def seal(self, kind, message_id, text, counter=None):
        self.counter = self.counter + 1 if counter is None else counter
        header = bytes([1]) + self.id + struct.pack(">Q", self.counter)
        nonce = b"\x00" * 4 + struct.pack(">Q", self.counter)

        return header + self.aead.encrypt(nonce, bytes([kind]) + struct.pack(">I", message_id) + text.encode(), header)

    def unseal(self, packet):
        header = packet[:25]
        message = self.aead.decrypt(b"\x01" + b"\x00" * 3 + header[17:25], packet[25:], header)
        check(message[0] in (2, 3), "server sends a response or a push")

        if message[0] == 3:
            check(message[1:5] == b"\x00" * 4, "a push has no id")
            self.pushes.append(json.loads(message[5:]))

            return 0, None

        return struct.unpack(">I", message[1:5])[0], json.loads(message[5:])

    def request(self, method, params=None, token=None):
        self.message += 1

        return self.message, json.dumps({"method": method, "params": params or {}, "token": token})


class UdpLink(Link):
    def __init__(self, session):
        super().__init__(session)
        self.socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.socket.connect(("127.0.0.1", UDP_PORT))
        self.socket.settimeout(0.25)

    def send(self, packet):
        self.socket.send(packet)

    def receive(self):
        return self.unseal(self.socket.recv(2048))

    def call(self, method, params=None, token=None):
        message_id, text = self.request(method, params, token)

        for _ in range(40):
            self.send(self.seal(1, message_id, text))

            try:
                answer_id, answer = self.receive()
            except TimeoutError:
                continue

            if answer_id == message_id:
                return answer

        check(False, "udp answers")

    def wait_push(self):
        for _ in range(40):
            if self.pushes:
                return self.pushes.pop(0)

            try:
                self.receive()
            except TimeoutError:
                continue

        check(False, "udp push arrives")


class TcpLink(Link):
    def __init__(self, session):
        super().__init__(session)
        self.socket = socket.create_connection(("127.0.0.1", TCP_PORT), timeout=5)

    def send(self, packet):
        self.socket.sendall(struct.pack(">I", len(packet)) + packet)

    def read(self, size):
        data = b""

        while len(data) < size:
            chunk = self.socket.recv(size - len(data))

            if not chunk:
                return b""

            data += chunk

        return data

    def receive(self):
        return self.unseal(self.read(struct.unpack(">I", self.read(4))[0]))

    def call(self, method, params=None, token=None):
        message_id, text = self.request(method, params, token)
        self.send(self.seal(1, message_id, text))

        while True:
            answer_id, answer = self.receive()

            if answer_id == message_id:
                return answer

    def wait_push(self):
        while not self.pushes:
            self.receive()

        return self.pushes.pop(0)


class Socket:
    """A WebSocket client, it masks its frames like a browser."""

    def __init__(self, key, port=None, wrap=False, module=None, ticket=None):
        self.socket = socket.create_connection(("127.0.0.1", port or PORT), timeout=5)

        if wrap:
            context = ssl.create_default_context()
            context.check_hostname = False
            context.verify_mode = ssl.CERT_NONE
            self.socket = context.wrap_socket(self.socket)

        self.next_id = 0
        self.events = []
        self.buffer = b""
        self.client_key = base64.b64encode(os.urandom(16)).decode()
        target = f"/api/socket?ticket={ticket}" if ticket else f"/api/socket?key={key}" + (f"&module={module}" if module else "")
        self.socket.sendall((f"GET {target} HTTP/1.1\r\nHost: game\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                             f"Sec-WebSocket-Key: {self.client_key}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())

        while b"\r\n\r\n" not in self.buffer:
            chunk = self.socket.recv(4096)

            if not chunk:
                break

            self.buffer += chunk

        head, _, self.buffer = self.buffer.partition(b"\r\n\r\n")
        self.status = int(head.split(b" ")[1]) if head else 0
        self.head = head.decode()

    def frame(self, opcode, payload, last=True, masked=True):
        size = len(payload)
        first = bytes([(0x80 if last else 0) | opcode])
        mask_bit = 0x80 if masked else 0

        if size < 126:
            length = bytes([mask_bit | size])
        elif size < 65536:
            length = bytes([mask_bit | 126]) + struct.pack(">H", size)
        else:
            length = bytes([mask_bit | 127]) + struct.pack(">Q", size)

        if not masked:
            return first + length + payload

        mask = os.urandom(4)

        return first + length + mask + bytes(byte ^ mask[index % 4] for index, byte in enumerate(payload))

    def read(self, size):
        while len(self.buffer) < size:
            chunk = self.socket.recv(65536)

            if not chunk:
                raise ConnectionError("socket closed")

            self.buffer += chunk

        data, self.buffer = self.buffer[:size], self.buffer[size:]

        return data

    def read_frame(self):
        first, second = self.read(2)
        size = second & 0x7f

        if size == 126:
            size = struct.unpack(">H", self.read(2))[0]
        elif size == 127:
            size = struct.unpack(">Q", self.read(8))[0]

        return first & 0x0f, self.read(size)

    def read_text(self):
        while True:
            opcode, payload = self.read_frame()

            if opcode == 1:
                return json.loads(payload)

            check(opcode in (9, 10), f"unexpected frame {opcode}")

    def call(self, method, params=None, token=None):
        self.next_id += 1
        self.socket.sendall(self.frame(1, json.dumps({"id": self.next_id, "method": method, "params": params or {}, "token": token}).encode()))

        while True:
            message = self.read_text()

            if "event" in message:
                self.events.append(message)
            elif message["id"] == self.next_id:
                return message["reply"]

    def wait_event(self):
        return self.events.pop(0) if self.events else self.read_text()

    def quiet(self, seconds=0.2):
        self.socket.settimeout(seconds)

        try:
            return self.read_frame()[0] is None
        except TimeoutError:
            return True
        finally:
            self.socket.settimeout(5)

    def closed(self):
        try:
            while True:
                if self.read_frame()[0] == 8:
                    return True
        except (ConnectionError, TimeoutError):
            return True


def open_link(key, body=None):
    status, _, text = call("POST", "/api/link/session", body or {}, extra=key, base=SECURE_BASE)
    check(status == 201, f"open a link, got {status} {text}")

    return json.loads(text)


class CliKem:
    """ML-KEM-512 isn't in the test client, the openssl tool holds the private key."""

    def __init__(self, folder, algorithm, public_size):
        self.key = f"{folder}/{algorithm}.pem"
        self.folder = folder
        subprocess.run(["openssl", "genpkey", "-algorithm", algorithm, "-out", self.key], check=True, stderr=subprocess.DEVNULL)
        der = subprocess.run(["openssl", "pkey", "-in", self.key, "-pubout", "-outform", "DER"], check=True, capture_output=True).stdout
        self.public = der[-public_size:]

    def decapsulate(self, ciphertext):
        with open(f"{self.folder}/wrapped", "wb") as file:
            file.write(ciphertext)

        subprocess.run(["openssl", "pkeyutl", "-decap", "-inkey", self.key, "-in", f"{self.folder}/wrapped", "-out", f"{self.folder}/secret"],
                       check=True, stderr=subprocess.DEVNULL)

        with open(f"{self.folder}/secret", "rb") as file:
            return file.read()


def kem_link(key, private, public):
    session = open_link(key, {"publicKey": public.hex()})
    secret = private(bytes.fromhex(session["ciphertext"]))
    derived = HKDF(algorithm=SHA256(), length=32, salt=bytes.fromhex(session["key"]), info=b"anteiku link key").derive(secret)

    return {**session, "key": derived.hex()}


def set_auth(owner, game_id, **settings):
    body = {"gameId": game_id, "module": "auth", "mode": "http", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls", **settings}
    check(call("POST", "/api/game/module", body, cookie=owner)[0] == 200, "save auth settings")


def test_tls():
    check(call("GET", "/api/hello", base=SECURE_BASE)[0] == 200, "https works")

    status, headers, _ = call("POST", "/api/auth/register", {"email": "tls@example.com", "password": "a good password"}, base=SECURE_BASE)
    check(status == 201, "blocking route over https")
    cookie = session_cookie(headers)
    check(call("GET", "/api/auth/me", cookie=cookie, base=SECURE_BASE)[0] == 200, "session over https")

    hybrid = subprocess.run(["openssl", "s_client", "-connect", f"127.0.0.1:{TLS_PORT}", "-tls1_3", "-groups", "X25519MLKEM768"],
                            input=b"", capture_output=True, timeout=5)
    check(b"X25519MLKEM768" in hybrid.stdout + hybrid.stderr, "tls agrees on the hybrid group")

    plain = socket.create_connection(("127.0.0.1", TLS_PORT), timeout=2)
    plain.sendall(b"GET /api/hello HTTP/1.1\r\nHost: x\r\n\r\n")

    try:
        data = plain.recv(4096)
    except (ConnectionError, TimeoutError):
        data = b""

    check(b"Hello" not in data, "tls port refuses plain text")


def test_links():
    owner = new_account("link.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for link tests")
    game_id = json.loads(create_game(owner, "Link Game")[2])["game"]["id"]
    key = {"X-Anteiku-Key": game_detail(owner, game_id)["apiKey"]}
    account = {"email": "linker@example.com", "password": "a good password"}

    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for link tests")

    check(call("POST", "/api/link/session", {}, extra=key, base=SECURE_BASE)[0] == 201, "every game can open a link")

    set_auth(owner, game_id, mode="udp")

    status, _, text = call("POST", "/api/link/session", {}, extra=key)
    check(status == 403 and "tls_required" in text, "keys never leave without tls")
    check(call("POST", "/api/link/session", {}, base=SECURE_BASE)[0] == 401, "link needs a key")

    status, headers, _ = call("POST", "/api/players/login", {"email": "ghost@example.com", "password": "a good password"}, extra=key)
    check(status == 401 and headers["X-Anteiku-Protocol"] == "udp", "http still answers and names the road of the module")

    # UDP
    session = open_link(key)
    check(session["udpPort"] == UDP_PORT and session["tcpPort"] == TCP_PORT and session["encryption"] == "chacha20_poly1305", "session names the ports")
    link = UdpLink(session)

    answer = link.call("auth.register", account)
    check(answer["status"] == 201 and answer["body"]["player"]["email"] == account["email"], "register over udp")
    check("protocol" not in answer, "the right road adds nothing")
    token = answer["body"]["token"]

    answer = link.call("auth.me", token=token)
    check(answer["status"] == 200, "session over udp")

    answer = link.call("auth.login", {**account, "password": "wrong password"})
    check(answer["status"] == 401, "wrong password over udp")

    check(link.call("auth.magic")["status"] == 404, "unknown method over udp")

    # The answer of this message gets lost, the client sends it again
    message_id, text = link.request("auth.register", {"email": "once@example.com", "password": "a good password"})
    link.send(link.seal(1, message_id, text))
    link.socket.settimeout(5)
    first = link.receive()[1]
    link.send(link.seal(1, message_id, text))
    second = link.receive()[1]
    link.socket.settimeout(0.25)
    check(first["status"] == 201 and second == first, "a repeated message runs once")

    # Message 12 comes before message 11, the order of a reliable module holds
    later_id, later = link.request("auth.me", token=token)
    last_id = later_id + 1
    link.message = last_id
    link.send(link.seal(1, last_id, json.dumps({"method": "auth.me", "token": "nothing"})))
    link.send(link.seal(1, later_id, later))
    link.socket.settimeout(5)
    order = [link.receive()[0], link.receive()[0]]
    link.socket.settimeout(0.25)
    check(order == [later_id, last_id], "reliable keeps the order")

    # Someone records a packet and sends it again
    message_id, text = link.request("auth.me", token=token)
    packet = link.seal(1, message_id, text)
    link.send(packet)
    link.socket.settimeout(5)
    link.receive()
    link.socket.settimeout(0.3)
    link.send(packet)

    try:
        link.receive()
        check(False, "a replayed packet gets no answer")
    except TimeoutError:
        pass

    # A changed byte and a made up session stay silent
    message_id, text = link.request("auth.me", token=token)
    packet = bytearray(link.seal(1, message_id, text))
    packet[-1] ^= 1
    link.send(bytes(packet))

    stranger = Link({"sessionId": "00" * 16, "key": "00" * 32, "encryption": "chacha20_poly1305"})
    link.send(stranger.seal(1, 1, "{}"))

    try:
        link.receive()
        check(False, "forged packets get no answer")
    except TimeoutError:
        pass

    link.message -= 1
    check(link.call("auth.me", token=token)["status"] == 200, "link survives bad packets")

    # Another cipher
    set_auth(owner, game_id, mode="udp", encryption="aes_256_gcm", delivery="reliable_unordered")
    session = open_link(key)
    check(session["encryption"] == "aes_256_gcm", "aes session")
    aes = UdpLink(session)
    check(aes.call("auth.login", account)["status"] == 200, "login with aes")

    wrong = UdpLink({**session, "encryption": "chacha20_poly1305"})
    wrong.socket.settimeout(0.3)
    message_id, text = wrong.request("auth.login", account)
    wrong.send(wrong.seal(1, message_id, text))

    try:
        wrong.receive()
        check(False, "wrong cipher gets no answer")
    except TimeoutError:
        pass

    # Every cipher over UDP
    for encryption in ["chacha20_poly1305", "aes_256_gcm", "aes_128_gcm", "aes_256_gcm_siv", "aes_128_gcm_siv", "aria_256_gcm"]:
        set_auth(owner, game_id, mode="udp", encryption=encryption, delivery="reliable_unordered")
        check(UdpLink(open_link(key)).call("auth.login", account)["status"] == 200, f"login with {encryption}")

    # Every Kyber level, with a key that only the client can open
    folder = tempfile.TemporaryDirectory()
    small = CliKem(folder.name, "ML-KEM-512", 800)
    medium = MLKEM768PrivateKey.generate()
    large = MLKEM1024PrivateKey.generate()
    levels = [("ml_kem_512", small.decapsulate, small.public, 768),
              ("ml_kem_768", medium.decapsulate, medium.public_key().public_bytes_raw(), 1088),
              ("ml_kem_1024", large.decapsulate, large.public_key().public_bytes_raw(), 1568)]

    for name, private, public, size in levels:
        set_auth(owner, game_id, mode="udp", keyExchange=name, delivery="reliable_unordered")

        check(call("POST", "/api/link/session", {}, extra=key, base=SECURE_BASE)[0] == 400, "kyber needs a public key")
        check(call("POST", "/api/link/session", {"publicKey": "zz"}, extra=key, base=SECURE_BASE)[0] == 400, "public key is hex")
        check(call("POST", "/api/link/session", {"publicKey": "ab" * 10}, extra=key, base=SECURE_BASE)[0] == 400, "public key has a size")

        session = kem_link(key, private, public)
        check(session["keyExchange"] == name and len(session["ciphertext"]) == size * 2, f"{name} ciphertext")
        check(UdpLink(session).call("auth.login", account)["status"] == 200, f"login with {name}")

        # The key that came over TLS alone isn't enough, this is the point of Kyber here
        raw = open_link(key, {"publicKey": public.hex()})
        tls_only = UdpLink(raw)
        tls_only.socket.settimeout(0.3)
        message_id, text = tls_only.request("auth.login", account)
        tls_only.send(tls_only.seal(1, message_id, text))

        try:
            tls_only.receive()
            check(False, "tls key alone opens nothing")
        except TimeoutError:
            pass

    set_auth(owner, game_id, mode="tcp", keyExchange="ml_kem_1024", encryption="aes_256_gcm_siv")
    check(TcpLink(kem_link(key, large.decapsulate, large.public_key().public_bytes_raw())).call("auth.login", account)["status"] == 200, "kyber over tcp")

    # TCP
    set_auth(owner, game_id, mode="tcp")
    session = open_link(key)
    stream = TcpLink(session)

    answer = stream.call("auth.login", account)
    check(answer["status"] == 200, "login over tcp")
    answer = stream.call("auth.me", token=answer["body"]["token"])
    check(answer["status"] == 200, "session over tcp")

    # Half a frame, then the rest
    message_id, text = stream.request("auth.me", token="nothing")
    framed = stream.seal(1, message_id, text)
    framed = struct.pack(">I", len(framed)) + framed
    stream.socket.sendall(framed[:10])
    time.sleep(0.05)
    stream.socket.sendall(framed[10:])
    check(stream.receive()[1]["status"] == 401, "frames can arrive in pieces")

    flood = socket.create_connection(("127.0.0.1", TCP_PORT), timeout=2)
    flood.sendall(struct.pack(">I", 1 << 30))
    check(flood.recv(16) == b"", "huge frame closes the connection")

    # A session opened in one mode can't cross to another
    crossed = UdpLink(session)
    crossed.counter = stream.counter
    crossed.message = stream.message
    answer = crossed.call("auth.me", token="nothing")
    check(answer["status"] == 401 and answer["protocol"] == "tcp", "udp answers a tcp module and names its road")

    # Back to http, the link still works and points home
    set_auth(owner, game_id)
    status, headers, _ = call("POST", "/api/players/login", account, extra=key)
    check(status == 200 and "X-Anteiku-Protocol" not in headers, "http is the road again")
    stream.counter = crossed.counter
    stream.message = crossed.message
    check(stream.call("auth.login", account)["protocol"] == "http", "tcp names http as the road")


def set_limits(owner, game_id, **limits):
    body = {"gameId": game_id, "module": "auth", "limits": {"rules": [], "allow": [], "block": [], **limits}}
    status, _, text = call("POST", "/api/game/limits", body, cookie=owner)
    check(status == 200, f"save limits, got {status} {text}")


def rule(scope, window, requests, block):
    return {"scope": scope, "windowSeconds": window, "maxRequests": requests, "blockSeconds": block}


def udp_from(source, session):
    link = UdpLink(session)
    link.socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    link.socket.bind((source, 0))
    link.socket.connect(("127.0.0.1", UDP_PORT))
    link.socket.settimeout(0.25)

    return link


def test_limits():
    owner = new_account("limit.owner@example.com")
    stranger = new_account("limit.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for limit tests")
    game_id = json.loads(create_game(owner, "Limit Game")[2])["game"]["id"]
    key = {"X-Anteiku-Key": game_detail(owner, game_id)["apiKey"]}
    account = {"email": "limited@example.com", "password": "a good password"}

    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for limit tests")
    check(call("POST", "/api/players/register", account, extra=key)[0] == 201, "player for limit tests")

    def post_limits(limits, cookie=owner):
        return call("POST", "/api/game/limits", {"gameId": game_id, "module": "auth", "limits": limits}, cookie=cookie)[0]

    check(game_detail(owner, game_id)["modules"]["auth"]["limits"] == {"rules": [], "allow": [], "block": []}, "no limits at first")
    check(post_limits({"rules": []}, stranger) == 404, "limits of someone else")
    check(call("POST", "/api/game/limits", {"gameId": game_id, "module": "auth", "limits": {}})[0] == 401, "limits need a session")
    check(post_limits({"rules": [rule("moon", 1, 1, 1)]}) == 400, "unknown scope")
    check(post_limits({"rules": [rule("ip", 0, 1, 1)]}) == 400, "empty window")
    check(post_limits({"allow": ["999.0.0.1"]}) == 400, "bad address")
    check(post_limits({"rules": [rule("ip", 60, 1, 1)] * 11}) == 400, "too many rules")
    check(post_limits("nothing") == 400, "limits are an object")

    # N requests in a window block for a while, on every route
    set_limits(owner, game_id, rules=[rule("ip", 60, 3, 2)])
    check(game_detail(owner, game_id)["modules"]["auth"]["limits"]["rules"][0]["maxRequests"] == 3, "rules are saved")

    statuses = [call("POST", "/api/players/login", {**account, "password": "wrong password"}, extra=key)[0] for _ in range(3)]
    check(statuses == [401, 401, 401], "requests under the limit pass")

    status, headers, text = call("POST", "/api/players/login", account, extra=key)
    check(status == 429 and "rate_limited" in text and headers["Retry-After"] == "2", "the limit stops a good password too")
    check(call("GET", "/api/players/me", extra=key)[0] == 429, "the block covers the module")

    other_key = {"X-Anteiku-Key": json.loads(call("GET", f"/api/game?id={json.loads(create_game(owner, 'Other Limit Game')[2])['game']['id']}", cookie=owner)[2])["game"]["apiKey"]}
    check(call("GET", "/api/players/me", extra=other_key)[0] == 401, "another game doesn't feel it")
    check(call("GET", "/api/auth/me", cookie=owner)[0] == 200, "the panel doesn't feel it")

    time.sleep(2.2)
    set_limits(owner, game_id)
    check(call("POST", "/api/players/login", account, extra=key)[0] == 200, "no rules, no limit")

    # Only some addresses reach the module
    set_limits(owner, game_id, allow=["10.0.0.0/8"])
    status, _, text = call("POST", "/api/players/login", account, extra=key)
    check(status == 403 and "ip_blocked" in text, "allow list stops others")
    check(call("GET", "/api/game?id=" + game_id, cookie=owner)[0] == 200, "the panel still reaches a closed module")

    set_limits(owner, game_id, allow=["127.0.0.1", "2001:db8::/32"])
    check(call("POST", "/api/players/login", account, extra=key)[0] == 200, "allow list lets the address in")

    set_limits(owner, game_id, allow=["127.0.0.0/8"], block=["127.0.0.1"])
    check(call("POST", "/api/players/login", account, extra=key)[0] == 403, "block list wins")

    # The same rules on UDP, two client addresses show the scopes
    set_limits(owner, game_id)
    set_auth(owner, game_id, mode="udp", delivery="reliable_unordered")
    session = open_link(key)
    first = udp_from("127.0.0.2", session)
    check(first.call("auth.login", account)["status"] == 200, "udp before limits")

    set_limits(owner, game_id, rules=[rule("ip", 60, 2, 0)])
    check(first.call("auth.login", account)["status"] == 200, "first request of an address")
    check(first.call("auth.login", account)["status"] == 200, "second request of an address")
    answer = first.call("auth.login", account)
    check(answer["status"] == 429 and answer["body"]["error"] == "rate_limited" and answer["body"]["retryAfter"] > 0, "udp is limited")

    second = udp_from("127.0.0.3", session)
    second.counter = first.counter
    second.message = first.message
    check(second.call("auth.login", account)["status"] == 200, "same ip rule counts addresses apart")

    set_limits(owner, game_id, rules=[rule("any", 60, 1, 0)])
    check(second.call("auth.login", account)["status"] == 200, "shared count starts")
    first.counter = second.counter
    first.message = second.message
    check(first.call("auth.login", account)["status"] == 429, "any ip rule counts all addresses")

    set_limits(owner, game_id, block=["127.0.0.2"])
    first.counter = max(first.counter, second.counter)
    first.message = max(first.message, second.message)
    check(first.call("auth.login", account)["status"] == 403, "udp address is blocked")

    # Keys don't leave for a blocked address, TCP follows too
    set_limits(owner, game_id, allow=["10.0.0.0/8"])
    check(call("POST", "/api/link/session", {}, extra=key, base=SECURE_BASE)[0] == 403, "blocked address gets no key")

    set_limits(owner, game_id)
    set_auth(owner, game_id, mode="tcp")
    stream = TcpLink(open_link(key))
    set_limits(owner, game_id, allow=["10.0.0.0/8"])
    check(stream.call("auth.login", account)["status"] == 403, "tcp address is blocked")

    set_limits(owner, game_id)
    set_auth(owner, game_id)


def test_cors():
    status, headers, _ = call("OPTIONS", "/api/players/login")
    check(status == 204, "preflight answers")
    check(headers["Access-Control-Allow-Origin"] == "*", "preflight allows browser games")
    check("X-Anteiku-Key" in headers["Access-Control-Allow-Headers"], "preflight allows the key")
    check("Authorization" in headers["Access-Control-Allow-Headers"], "preflight allows the token")
    check("X-Anteiku-Protocol" in headers["Access-Control-Expose-Headers"], "browser games can read the road")

    status, headers, _ = call("POST", "/api/players/login", {})
    check(status == 401 and headers["Access-Control-Allow-Origin"] == "*", "errors reach browser games too")

    check(call("GET", "/api/players/me", extra={"X-Anteiku-Key": "wrong"})[1]["Access-Control-Allow-Origin"] == "*", "get has cors")
    check("Access-Control-Allow-Origin" not in call("GET", "/api/auth/me")[1], "the panel stays closed to other sites")


def b64url(text):
    return base64.urlsafe_b64decode(text + "=" * (-len(text) % 4))


def test_tokens():
    owner = new_account("token.owner@example.com")
    stranger = new_account("token.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for token tests")
    game_id = json.loads(create_game(owner, "Token Game")[2])["game"]["id"]
    other_id = json.loads(create_game(owner, "Other Token Game")[2])["game"]["id"]
    detail = game_detail(owner, game_id)
    key = {"X-Anteiku-Key": detail["apiKey"]}
    other_key = {"X-Anteiku-Key": game_detail(owner, other_id)["apiKey"]}
    account = {"email": "tokens@example.com", "password": "a good password"}
    settings = detail["modules"]["auth"]["token"]

    check(settings["type"] == "opaque" and settings["days"] == 30, "tokens start opaque for 30 days")
    check(len(settings["publicKey"]) == 64, "games get a public key")
    check("secret" not in json.dumps(detail).lower() and "private" not in json.dumps(detail).lower(), "secrets stay on the server")

    for game in (game_id, other_id):
        check(call("POST", "/api/game/auth-method", {"gameId": game, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for token tests")

    def set_tokens(type, days, cookie=owner):
        return call("POST", "/api/game/tokens", {"gameId": game_id, "type": type, "days": days}, cookie=cookie)[0]

    check(set_tokens("jwt_hs256", 7, stranger) == 404, "tokens of someone else")
    check(set_tokens("smoke", 7) == 400, "unknown token type")
    check(set_tokens("opaque", -1) == 400, "life can't be negative")
    check(set_tokens("opaque", 3651) == 400, "life has an end")
    check(set_tokens("opaque", "7") == 400, "life is a number")

    status, _, text = call("POST", "/api/players/register", account, extra=key)
    check(status == 201, "player for token tests")
    opaque = json.loads(text)
    check("." not in opaque["token"], "opaque token has no parts")
    days = (datetime.fromisoformat(opaque["expiresAt"].replace("Z", "+00:00")) - datetime.now(timezone.utc)).days
    check(days in (29, 30), "default life")

    def login():
        status, _, text = call("POST", "/api/players/login", account, extra=key)
        check(status == 200, f"token login, got {status} {text}")

        return json.loads(text)

    def me(token, extra=key):
        return call("GET", "/api/players/me", extra={**extra, "Authorization": f"Bearer {token}"})

    def expire(token):
        run = subprocess.run(["psql", *ADMIN, DATABASE, "-c", f"UPDATE player_sessions SET expires_at = now() - interval '1 second' WHERE token_hash = '{hashlib.sha256(token.encode()).hexdigest()}'"],
                             check=True, capture_output=True, text=True)
        check("UPDATE 1" in run.stdout, "session found to expire")

    public_key = bytes.fromhex(settings["publicKey"])

    def verify_hs(token):
        header, payload, signature = token.split(".")
        check(json.loads(b64url(header)) == {"alg": "HS256", "typ": "JWT"}, "hs256 header")

        return json.loads(b64url(payload))

    def verify_eddsa(token):
        header, payload, signature = token.split(".")
        check(json.loads(b64url(header))["alg"] == "EdDSA", "eddsa header")
        Ed25519PublicKey.from_public_bytes(public_key).verify(b64url(signature), f"{header}.{payload}".encode())

        return json.loads(b64url(payload))

    def verify_paseto(token):
        check(token.startswith("v4.public."), "paseto header")
        data = b64url(token[len("v4.public."):])
        message, signature = data[:-64], data[-64:]
        parts = [b"v4.public.", message, b"", b""]
        pre_auth = struct.pack("<Q", len(parts)) + b"".join(struct.pack("<Q", len(part)) + part for part in parts)
        Ed25519PublicKey.from_public_bytes(public_key).verify(signature, pre_auth)

        return json.loads(message)

    for type, verify in (("jwt_hs256", verify_hs), ("jwt_eddsa", verify_eddsa), ("paseto_v4_public", verify_paseto)):
        check(set_tokens(type, 7) == 200, f"choose {type}")

        session = login()
        claims = verify(session["token"])
        check(claims["sub"] == session["player"]["id"] and claims["aud"] == game_id and claims["iss"] == "anteiku", f"{type} claims")
        check(me(session["token"])[0] == 200, f"{type} works")
        check(me(session["token"], other_key)[0] == 401, f"{type} stays in its game")

        forged = session["token"][:-3] + ("AAA" if session["token"][-3:] != "AAA" else "BBB")
        status, _, text = me(forged)
        check(status == 401 and "not_signed_in" in text, f"{type} forged")

        check(call("POST", "/api/players/logout", extra={**key, "Authorization": f"Bearer {session['token']}"})[0] == 200, f"{type} logout")
        status, _, text = me(session["token"])
        check(status == 401 and "not_signed_in" in text, f"{type} logout really ends it")

        session = login()
        expire(session["token"])
        status, _, text = me(session["token"])
        check(status == 401 and "token_expired" in text, f"{type} expired")

    check(json.loads(call("GET", f"/api/game?id={game_id}", cookie=owner)[2])["game"]["modules"]["auth"]["token"]["days"] == 7, "settings are saved")

    # Old tokens survive a change of the setting
    check(set_tokens("jwt_eddsa", 7) == 200, "back to eddsa")
    kept = login()
    check(set_tokens("opaque", 2) == 200, "back to opaque")
    check(me(kept["token"])[0] == 200, "tokens of the old setting keep working")

    short = login()
    check((datetime.fromisoformat(short["expiresAt"].replace("Z", "+00:00")) - datetime.now(timezone.utc)).days in (1, 2), "new life applies")
    expire(short["token"])
    status, _, text = me(short["token"])
    check(status == 401 and "token_expired" in text, "opaque expired")

    status, _, text = me("0" * 64)
    check(status == 401 and "not_signed_in" in text, "unknown token isn't expired")

    # Zero days never end, but they can still be taken back
    for type, verify in (("opaque", None), ("jwt_hs256", verify_hs), ("jwt_eddsa", verify_eddsa), ("paseto_v4_public", verify_paseto)):
        check(set_tokens(type, 0) == 200, f"endless {type}")
        check(json.loads(call("GET", f"/api/game?id={game_id}", cookie=owner)[2])["game"]["modules"]["auth"]["token"]["days"] == 0, "zero is saved")

        session = login()
        check(session["expiresAt"] is None, f"endless {type} has no end")

        if verify:
            check("exp" not in verify(session["token"]), f"endless {type} has no exp")

        check(me(session["token"])[0] == 200, f"endless {type} works")
        check(call("POST", "/api/players/logout", extra={**key, "Authorization": f"Bearer {session['token']}"})[0] == 200, f"endless {type} logout")
        check(me(session["token"])[0] == 401, f"endless {type} ends on logout")

        session = login()
        check(call("POST", "/api/game/player/reset-sessions", {"gameId": game_id, "playerId": session["player"]["id"]}, cookie=owner)[0] == 200, f"endless {type} reset")
        check(me(session["token"])[0] == 401, f"endless {type} ends on reset")

    alive = login()
    players = json.loads(call("GET", f"/api/game/players?id={game_id}", cookie=owner)[2])
    check(players["players"][0]["activeSessions"] >= 1 and players["stats"]["signedIn"] >= 1, "endless sessions count as active")
    check(me(alive["token"])[0] == 200, "endless session lives")


def test_guests():
    owner = new_account("guest.owner@example.com")
    game_id = json.loads(create_game(owner, "Guest Game")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    key = {"X-Anteiku-Key": game_key}

    def method(name, enabled):
        check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": name, "enabled": enabled}, cookie=owner)[0] == 200, f"{name} {enabled}")

    def player(path, body=None, who=key, verb="POST"):
        status, _, text = call(verb, f"/api/players/{path}", body if verb == "POST" else None, extra=who)
        return status, json.loads(text) if text else {}

    status, body = player("guest", {})
    check(status == 403 and body["error"] == "method_disabled", "guests are off by default")
    check(game_detail(owner, game_id)["authMethods"] == {"emailPassword": False, "guest": False}, "the panel sees both methods")

    method("guest", True)
    check(game_detail(owner, game_id)["authMethods"]["guest"] is True, "guests on")
    status, body = player("guest", {})
    check(status == 201 and body["player"]["guest"] is True and body["player"]["email"] is None and body["token"], f"a guest gets a player and a token, got {status} {body}")
    guest_id = body["player"]["id"]
    guest = {**key, "Authorization": f"Bearer {body['token']}"}
    check(player("me", who=guest, verb="GET")[1]["player"] == {"id": guest_id, "email": None, "guest": True}, "a guest knows who it is")
    check(player("guest", {})[1]["player"]["id"] != guest_id, "every guest is a new player")

    status, _, _ = call("POST", "/api/data/set", {"key": "level", "value": 7}, extra=guest)
    check(status == 200, "a guest saves like any player")

    # A guest becomes an account and keeps its id and its saves
    status, body = player("upgrade", {"email": "Hero@Example.com", "password": "a good password"}, guest)
    check(status == 403 and body["error"] == "method_disabled", "an account needs email and password on")
    method("email_password", True)
    check(player("upgrade", {"email": "", "password": "a good password"}, guest)[1]["error"] == "invalid_email", "an upgrade needs an email")
    check(player("upgrade", {"email": "hero@example.com", "password": "short"}, guest)[1]["error"] == "invalid_password", "and a good password")
    check(player("upgrade", {"email": "hero@example.com", "password": "a good password"}, key)[0] == 401, "an upgrade needs the token of the guest")
    status, body = player("upgrade", {"email": "Hero@Example.com", "password": "a good password"}, guest)
    check(status == 200 and body["player"] == {"id": guest_id, "email": "hero@example.com", "guest": False}, f"the guest is an account now, got {status} {body}")
    check(player("me", who=guest, verb="GET")[1]["player"]["guest"] is False, "its session goes on")
    check(player("upgrade", {"email": "other@example.com", "password": "a good password"}, guest)[1]["error"] == "not_a_guest", "an account upgrades once")
    status, body = player("login", {"email": "hero@example.com", "password": "a good password"})
    check(status == 200 and body["player"]["id"] == guest_id, "it signs in with its email")
    signed = {**key, "Authorization": f"Bearer {body['token']}"}
    check(json.loads(call("POST", "/api/data/get", {"key": "level"}, extra=signed)[2])["entry"]["value"] == 7, "and finds what it saved as a guest")

    other = player("guest", {})[1]
    status, body = player("upgrade", {"email": "hero@example.com", "password": "a good password"}, {**key, "Authorization": f"Bearer {other['token']}"})
    check(status == 409 and body["error"] == "email_taken", "an email is once in a game")

    # The panel lists guests without an email
    listing = json.loads(call("GET", f"/api/game/players?id={game_id}", cookie=owner)[2])
    guests = [row for row in listing["players"] if row["guest"]]
    check(listing["total"] == 3 and len(guests) == 2 and all(row["email"] is None for row in guests), f"the panel shows guests, got {listing}")
    status, _, _ = call("POST", "/api/game/player/reset-password", {"gameId": game_id, "playerId": other["player"]["id"], "password": "a new password"}, cookie=owner)
    check(status == 404, "a guest has no password to reset")

    # Every connection has it
    socket_client = Socket(game_key, module="auth")
    reply = socket_client.call("auth.guest", {})
    check(reply["status"] == 201 and reply["body"]["player"]["guest"] is True, f"a guest over a WebSocket, got {reply}")
    socket_client.socket.close()

    method("guest", False)
    check(player("guest", {})[0] == 403, "guests off again")
    check(player("me", who=signed, verb="GET")[0] == 200, "players that came as guests stay")


def test_player_list():
    owner = new_account("list.owner@example.com")
    stranger = new_account("list.stranger@example.com")
    game_id = json.loads(create_game(owner, "List Game")[2])["game"]["id"]
    key = {"X-Anteiku-Key": game_detail(owner, game_id)["apiKey"]}
    path = f"/api/game/players?id={game_id}"
    password = "a good password"

    def listing(query="", cookie=owner):
        status, _, text = call("GET", path + query, cookie=cookie)
        check(status == 200, f"list players, got {status} {text}")

        return json.loads(text)

    check(call("GET", path)[0] == 401, "list needs a session")
    check(call("GET", path, cookie=stranger)[0] == 404, "list of someone else")
    check(call("GET", "/api/game/players?id=nothing", cookie=owner)[0] == 404, "list of a bad id")
    check(call("GET", path + "&page=0", cookie=owner)[0] == 400, "page starts at one")
    check(call("GET", path + "&page=abc", cookie=owner)[0] == 400, "page is a number")
    check(call("GET", path + "&search=" + "x" * 255, cookie=owner)[0] == 400, "search has a limit")
    check(listing() == {"players": [], "total": 0, "page": 1, "perPage": 25, "stats": {"players": 0, "signedIn": 0, "newThisWeek": 0}}, "no players at first")

    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for list tests")

    names = ["alpha", "beta_one", "betaxone", "100%real"] + [f"filler{index:02}" for index in range(24)]

    for name in names:
        check(call("POST", "/api/players/register", {"email": f"{name}@example.com", "password": password}, extra=key)[0] == 201, f"register {name}")

    first = listing()
    check(first["total"] == 28 and len(first["players"]) == 25, "first page")
    check(first["players"][0]["email"] == "filler23@example.com", "newest first")
    check(first["stats"] == {"players": 28, "signedIn": 28, "newThisWeek": 28}, "stats of the game")
    check(listing("&search=alpha")["stats"]["players"] == 28, "a search doesn't change the stats")
    check(len(listing("&page=2")["players"]) == 3, "second page")
    check(listing("&page=3")["players"] == [], "past the end")

    row = listing("&search=ALPHA")["players"][0]
    check(sorted(row) == ["activeSessions", "createdAt", "email", "guest", "id", "lastSignInAt"], "a row has only these fields")
    check(row["activeSessions"] == 1 and row["lastSignInAt"].endswith("Z"), "register counts as a sign in")

    check(listing("&search=beta_")["total"] == 1, "underscore is a letter in a search")
    check(listing("&search=100%25")["total"] == 1, "percent is a letter in a search")
    check(listing("&search=%25")["total"] == 1, "a lone percent matches only itself")
    check(listing("&search=" + urllib.parse.quote("' OR 1=1 --"))["total"] == 0, "injection is only a search")

    account = {"email": "alpha@example.com", "password": password}
    token = json.loads(call("POST", "/api/players/login", account, extra=key)[2])["token"]
    check(listing("&search=alpha")["players"][0]["activeSessions"] == 2, "second session counts")
    call("POST", "/api/players/logout", extra={**key, "Authorization": f"Bearer {token}"})
    check(listing("&search=alpha")["players"][0]["activeSessions"] == 1, "signing out leaves the count")

    subprocess.run(["psql", *ADMIN, DATABASE, "-c", "UPDATE player_sessions SET expires_at = now() - interval '1 second' FROM players p WHERE player_id = p.id AND p.email = 'alpha@example.com'"], check=True, capture_output=True)
    check(listing("&search=alpha")["players"][0]["activeSessions"] == 0, "expired sessions don't count")
    check(listing()["stats"]["signedIn"] == 27, "an expired player isn't signed in")

    other = new_account("list.other@example.com")
    other_game = json.loads(create_game(other, "Other List")[2])["game"]["id"]
    check(json.loads(call("GET", f"/api/game/players?id={other_game}", cookie=other)[2])["total"] == 0, "lists stay in their game")


def test_player_actions():
    owner = new_account("action.owner@example.com")
    stranger = new_account("action.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for action tests")
    game_id = json.loads(create_game(owner, "Action Game")[2])["game"]["id"]
    other_id = json.loads(create_game(owner, "Other Action")[2])["game"]["id"]
    key = {"X-Anteiku-Key": game_detail(owner, game_id)["apiKey"]}
    password = "a good password"
    account = {"email": "acted@example.com", "password": password}

    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for action tests")

    first = json.loads(call("POST", "/api/players/register", account, extra=key)[2])
    second = json.loads(call("POST", "/api/players/login", account, extra=key)[2])
    player_id = first["player"]["id"]
    target = {"gameId": game_id, "playerId": player_id}

    def alive(session):
        return call("GET", "/api/players/me", extra={**key, "Authorization": f"Bearer {session['token']}"})[0] == 200

    for path in ("delete", "reset-sessions", "reset-password"):
        body = {**target, "password": "another good password"}
        check(call("POST", f"/api/game/player/{path}", body)[0] == 401, f"{path} needs a session")
        check(call("POST", f"/api/game/player/{path}", body, cookie=stranger)[0] == 404, f"{path} of someone else")
        check(call("POST", f"/api/game/player/{path}", {**body, "gameId": other_id}, cookie=owner)[0] == 404, f"{path} through another game")
        check(call("POST", f"/api/game/player/{path}", {**body, "playerId": "nothing"}, cookie=owner)[0] == 404, f"{path} of a bad id")
        check(call("POST", f"/api/game/player/{path}", body, cookie=owner, content_type="text/plain")[0] == 400, f"{path} from other sites")

    check(alive(first) and alive(second), "refused actions change nothing")

    check(call("POST", "/api/game/player/reset-sessions", target, cookie=owner)[0] == 200, "reset sessions")
    check(not alive(first) and not alive(second), "every session is closed")
    check(call("POST", "/api/players/login", account, extra=key)[0] == 200, "the password still works")

    session = json.loads(call("POST", "/api/players/login", account, extra=key)[2])
    check(call("POST", "/api/game/player/reset-password", {**target, "password": "short"}, cookie=owner)[0] == 400, "short new password")
    check(call("POST", "/api/game/player/reset-password", {**target, "password": "x" * 129}, cookie=owner)[0] == 400, "long new password")
    check(call("POST", "/api/game/player/reset-password", {**target, "password": "a new good password"}, cookie=owner)[0] == 200, "reset password")
    check(not alive(session), "a new password closes the sessions")
    check(call("POST", "/api/players/login", account, extra=key)[0] == 401, "the old password is gone")
    fresh = json.loads(call("POST", "/api/players/login", {**account, "password": "a new good password"}, extra=key)[2])
    check(alive(fresh), "the new password works")

    check(call("POST", "/api/game/player/delete", target, cookie=owner)[0] == 200, "delete")
    check(not alive(fresh), "a deleted player has no session")
    check(call("POST", "/api/game/player/delete", target, cookie=owner)[0] == 404, "delete twice")
    check(json.loads(call("GET", f"/api/game/players?id={game_id}", cookie=owner)[2])["total"] == 0, "the list is empty")
    check(call("POST", "/api/players/register", account, extra=key)[0] == 201, "the email is free again")


def test_sdk_access():
    owner = new_account("sdk.owner@example.com")
    game_id = json.loads(create_game(owner, "Sdk Game")[2])["game"]["id"]
    key = {"X-Anteiku-Key": game_detail(owner, game_id)["apiKey"]}
    account = {"email": "client@example.com", "password": "a good password"}

    check(game_detail(owner, game_id)["modules"]["auth"]["sdkAccess"] is True, "modules start open to the sdk")
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for sdk tests")

    session = json.loads(call("POST", "/api/players/register", account, extra=key)[2])
    token = {**key, "Authorization": f"Bearer {session['token']}"}

    check(call("POST", "/api/game/module", {"gameId": game_id, "module": "auth", "mode": "http", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls", "sdkAccess": "no"}, cookie=owner)[0] == 400, "sdk access is a boolean")

    set_auth(owner, game_id, sdkAccess=False)
    check(game_detail(owner, game_id)["modules"]["auth"]["sdkAccess"] is False, "sdk access is saved")

    for path, body in (("/api/players/login", account), ("/api/players/register", {**account, "email": "new@example.com"})):
        status, _, text = call("POST", path, body, extra=key)
        check(status == 403 and "sdk_disabled" in text, f"{path} is closed")

    status, _, text = call("GET", "/api/players/me", extra=token)
    check(status == 403 and "sdk_disabled" in text, "me is closed")
    check(call("POST", "/api/link/session", {}, extra=key, base=SECURE_BASE)[0] == 403, "no keys for a closed module")
    check(json.loads(call("GET", f"/api/game/players?id={game_id}", cookie=owner)[2])["total"] == 1, "the panel still reaches the module")

    set_auth(owner, game_id, mode="udp", sdkAccess=True)
    link = UdpLink(open_link(key))
    set_auth(owner, game_id, mode="udp", sdkAccess=False)
    answer = link.call("auth.login", account)
    check(answer["status"] == 403 and answer["body"]["error"] == "sdk_disabled", "udp is closed too")

    set_auth(owner, game_id)
    check(call("GET", "/api/players/me", extra=token)[0] == 200, "sessions survive a closed module")


def test_player_data():
    owner = new_account("data.owner@example.com")
    stranger = new_account("data.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for data tests")
    game_id = json.loads(create_game(owner, "Data Game")[2])["game"]["id"]
    other_game = json.loads(create_game(owner, "Other Data")[2])["game"]["id"]
    key = {"X-Anteiku-Key": game_detail(owner, game_id)["apiKey"]}
    other_key = {"X-Anteiku-Key": game_detail(owner, other_game)["apiKey"]}
    settings = game_detail(owner, game_id)["modules"]["data"]
    check(settings["sdkAccess"] is True and settings["settings"] == {}, "data starts open and private")

    for game in (game_id, other_game):
        check(call("POST", "/api/game/auth-method", {"gameId": game, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for data tests")

    def player(name, game_key=key):
        session = json.loads(call("POST", "/api/players/register", {"email": f"{name}@example.com", "password": "a good password"}, extra=game_key)[2])
        return {**game_key, "Authorization": f"Bearer {session['token']}"}, session["player"]["id"]

    alice, alice_id = player("alice")
    bob, bob_id = player("bob")

    def data(path, body, who):
        status, _, text = call("POST", f"/api/data/{path}", body, extra=who)
        return status, json.loads(text) if text else {}

    check(data("get", {"key": "x"}, key)[0] == 401, "data needs a token")
    check(data("get", {"key": "bad key!"}, alice)[0] == 400, "bad key name")
    check(data("get", {"key": "nothing"}, alice)[0] == 404, "missing key")
    check(call("POST", "/api/data/set", {"key": "a", "value": 1}, extra=alice, content_type="text/plain")[0] == 400, "data from other sites")

    status, body = data("set", {"key": "inventory", "value": {"sword": 1, "items": [1, 2]}}, alice)
    check(status == 200 and body["entry"]["version"] == 1 and body["entry"]["access"] == "private", "first write")
    check(data("get", {"key": "inventory"}, alice)[1]["entry"]["value"] == {"sword": 1, "items": [1, 2]}, "read it back")

    for value in ("text", 7, 1.5, True, None, [1]):
        check(data("set", {"key": "any", "value": value}, alice)[1]["entry"]["value"] == value, f"value {value!r}")

    check(data("set", {"key": "missing"}, alice)[0] == 400, "a write needs a value")
    check(data("set", {"key": "zero", "value": "a\x00b"}, alice)[0] == 400, "a zero character can't be stored")
    check(data("set", {"key": "zero", "value": {"a\x00": 1}}, alice)[0] == 400, "not in a name either")
    deep = 1

    for _ in range(40):
        deep = [deep]

    check(data("set", {"key": "deep", "value": deep}, alice)[0] == 400, "values have a depth")
    check(data("set", {"key": "large", "value": "x" * 12288}, alice)[0] == 413, "values have a size")

    # Two devices with the same version, the second one must not win silently
    version = data("get", {"key": "inventory"}, alice)[1]["entry"]["version"]
    check(data("set", {"key": "inventory", "value": {"sword": 2}, "version": version}, alice)[0] == 200, "write with the right version")
    status, body = data("set", {"key": "inventory", "value": {"sword": 9}, "version": version}, alice)
    check(status == 409 and body["error"] == "version_conflict", "old version is refused")
    check(data("get", {"key": "inventory"}, alice)[1]["entry"]["value"] == {"sword": 2}, "the newer value stays")
    check(data("set", {"key": "once", "value": 1, "version": 0}, alice)[0] == 200, "version zero creates")
    check(data("set", {"key": "once", "value": 2, "version": 0}, alice)[0] == 409, "version zero doesn't overwrite")
    check(data("set", {"key": "once", "value": 2, "version": -1}, alice)[0] == 400, "negative version")

    check(data("increment", {"key": "gold", "by": 10}, alice)[1]["entry"]["value"] == 10, "increment creates")
    check(data("increment", {"key": "gold", "by": 2.5}, alice)[1]["entry"]["value"] == 12.5, "increment adds")
    check(data("increment", {"key": "gold", "by": "1"}, alice)[0] == 400, "amount is a number")
    check(data("increment", {"key": "inventory", "by": 1}, alice)[1]["error"] == "not_a_number", "only numbers increment")

    results = []
    threads = [threading.Thread(target=lambda: results.append(data("increment", {"key": "race", "by": 1}, alice)[0])) for _ in range(20)]

    for thread in threads:
        thread.start()

    for thread in threads:
        thread.join()

    check(results.count(200) == 20 and data("get", {"key": "race"}, alice)[1]["entry"]["value"] == 20, "no increment is lost")

    # Other players
    check(data("get", {"key": "inventory", "playerId": alice_id}, bob)[0] == 404, "private stays hidden")
    check(data("list", {"playerId": alice_id}, bob)[1]["entries"] == [], "private stays out of the list")
    check(data("set", {"key": "gold", "value": 0, "playerId": alice_id}, bob)[0] == 403, "no writing for others")
    check(data("get", {"key": "gold", "playerId": "nothing"}, bob)[0] == 400, "bad player id")

    def rules(default, keys, cookie=owner):
        return call("POST", "/api/game/data/rules", {"gameId": game_id, "defaultAccess": default, "keys": keys}, cookie=cookie)[0]

    check(rules("private", {}, stranger) == 404, "rules of someone else")
    check(rules("smoke", {}) == 400, "unknown default")
    check(rules("private", {"a b": "public"}) == 400, "rule with a bad key")
    check(rules("private", {"gold": "moon"}) == 400, "rule with a bad access")

    check(rules("private", {"gold": "server", "inventory": "public"}) == 200, "save rules")
    check(game_detail(owner, game_id)["modules"]["data"]["settings"]["keys"]["gold"] == "server", "rules are saved")
    check(data("get", {"key": "inventory", "playerId": alice_id}, bob)[1]["entry"]["access"] == "public", "public can be read")
    check(data("set", {"key": "inventory", "value": 1, "playerId": alice_id}, bob)[0] == 403, "public isn't writable by others")
    check([entry["key"] for entry in data("list", {"playerId": alice_id}, bob)[1]["entries"]] == ["inventory"], "the list shows only public keys")

    check(data("get", {"key": "gold"}, alice)[1]["entry"]["access"] == "server", "server keys can be read")

    for path, body in (("set", {"key": "gold", "value": 999999}), ("increment", {"key": "gold", "by": 1000}), ("delete", {"key": "gold"})):
        status, answer = data(path, body, alice)
        check(status == 403 and answer["error"] == "read_only_key", f"{path} can't touch a server key")

    check(rules("public", {"gold": "server"}) == 200, "public by default")
    check(data("get", {"key": "once", "playerId": alice_id}, bob)[0] == 200, "the default applies")
    check(rules("private", {}) == 200, "back to private")

    # The panel isn't bound by the rules
    target = {"gameId": game_id, "playerId": alice_id}
    check(rules("private", {"gold": "server"}) == 200, "server rule for the panel")
    check(call("POST", "/api/game/data/set", {**target, "key": "gold", "value": 500}, cookie=stranger)[0] == 404, "panel write of someone else")
    check(call("POST", "/api/game/data/set", {**target, "key": "gold", "value": 500}, cookie=owner)[0] == 200, "the panel writes a server key")
    check(data("get", {"key": "gold"}, alice)[1]["entry"]["value"] == 500, "the player sees it")
    entries = json.loads(call("GET", f"/api/game/data?id={game_id}&playerId={alice_id}", cookie=owner)[2])["entries"]
    check("gold" in [entry["key"] for entry in entries], "the panel lists keys")
    check(call("GET", f"/api/game/data?id={game_id}&playerId={alice_id}", cookie=stranger)[0] == 404, "panel list of someone else")
    check(call("GET", f"/api/game/data?id={other_game}&playerId={alice_id}", cookie=owner)[0] == 404, "player of another game")
    check(call("POST", "/api/game/data/delete", {**target, "key": "any"}, cookie=owner)[0] == 200, "the panel deletes")
    check(data("get", {"key": "any"}, alice)[0] == 404, "the key is gone")

    # Two games don't meet
    carol, _ = player("carol", other_key)
    check(data("get", {"key": "x", "playerId": alice_id}, carol)[0] == 404, "another game finds nothing")
    check(call("POST", "/api/data/get", {"key": "once"}, extra={**other_key, "Authorization": alice["Authorization"]})[0] == 401, "a token stays in its game")

    # Limits and switches work here too, apart from auth
    check(data("delete", {"key": "once", "version": 99}, alice)[0] == 409, "delete with an old version")
    check(data("delete", {"key": "once"}, alice)[0] == 200, "delete")
    check(data("delete", {"key": "once"}, alice)[0] == 404, "delete twice")

    for index in range(101):
        last = data("set", {"key": f"filler{index}", "value": index}, bob)

    check(last[0] == 403 and last[1]["error"] == "too_many_keys", "keys have a limit")
    check(data("set", {"key": "filler0", "value": "new"}, bob)[0] == 200, "a full player can still change a key")

    module = {"gameId": game_id, "module": "data", "mode": "http", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"}
    check(call("POST", "/api/game/module", {**module, "sdkAccess": False}, cookie=owner)[0] == 200, "close data")
    status, answer = data("get", {"key": "gold"}, alice)
    check(status == 403 and answer["error"] == "sdk_disabled", "closed data refuses clients")
    check(call("GET", "/api/players/me", extra=alice)[0] == 200, "auth stays open")
    check(call("POST", "/api/game/data/set", {**target, "key": "closed", "value": 1}, cookie=owner)[0] == 200, "the panel still writes")
    check(call("POST", "/api/game/module", module, cookie=owner)[0] == 200, "open data")

    check(call("POST", "/api/game/limits", {"gameId": game_id, "module": "data", "limits": {"rules": [{"scope": "ip", "windowSeconds": 60, "maxRequests": 1, "blockSeconds": 1}]}}, cookie=owner)[0] == 200, "limit data")
    check(data("get", {"key": "gold"}, alice)[0] == 200, "under the data limit")
    check(data("get", {"key": "gold"}, alice)[0] == 429, "over the data limit")
    check(call("GET", "/api/players/me", extra=alice)[0] == 200, "auth has its own limit")
    time.sleep(1.2)
    check(call("POST", "/api/game/limits", {"gameId": game_id, "module": "data", "limits": {"rules": []}}, cookie=owner)[0] == 200, "clear the data limit")

    # The same calls over UDP, the connection of data doesn't move auth
    check(call("POST", "/api/game/module", {**module, "mode": "udp", "delivery": "reliable_unordered"}, cookie=owner)[0] == 200, "data on udp")
    status, headers, _ = call("POST", "/api/data/get", {"key": "gold"}, extra=alice)
    check(status == 200 and headers["X-Anteiku-Protocol"] == "udp", "http names the road of data")
    check("X-Anteiku-Protocol" not in call("GET", "/api/players/me", extra=alice)[1], "auth keeps its own road")

    session = open_link(key, {"module": "data"})
    token = alice["Authorization"].split(" ")[1]
    link = UdpLink(session)
    answer = link.call("data.increment", {"key": "udp", "by": 3}, token)
    check(answer["status"] == 200 and answer["body"]["entry"]["value"] == 3 and "protocol" not in answer, "data over udp")
    check(link.call("data.get", {"key": "udp"}, "wrong")["status"] == 401, "udp needs a good token")
    check(call("POST", "/api/game/module", module, cookie=owner)[0] == 200, "data back on http")


def test_realtime():
    owner = new_account("live.owner@example.com")
    stranger = new_account("live.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for live tests")
    game_id = json.loads(create_game(owner, "Live Game")[2])["game"]["id"]
    other_game = json.loads(create_game(owner, "Other Live")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    other_key = game_detail(owner, other_game)["apiKey"]
    key = {"X-Anteiku-Key": game_key}
    check(game_detail(owner, game_id)["modules"]["realtime"]["settings"] == {}, "realtime has its settings")

    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for live tests")
    session = json.loads(call("POST", "/api/players/register", {"email": "live@example.com", "password": "a good password"}, extra=key)[2])
    token = session["token"]
    player = {**key, "Authorization": f"Bearer {token}"}

    def live(path, body, who=key):
        status, _, text = call("POST", f"/api/realtime/{path}", body, extra=who)
        return status, json.loads(text) if text else {}

    def panel(path, body, cookie=owner):
        return call("POST", f"/api/game/realtime/{path}", {"gameId": game_id, **body}, cookie=cookie)

    def rules(default, paths):
        return panel("rules", {"defaultAccess": default, "paths": paths})[0]

    # The paths and the values
    check(live("get", {"path": "config/version"})[0] == 404, "nothing yet")
    check(live("get", {"path": "/bad"})[0] == 400, "a path can't start with a slash")
    check(live("get", {"path": "a//b"})[0] == 400, "a path has no empty part")
    check(live("get", {"path": "a b"})[0] == 400, "a path has no spaces")
    check(live("get", {"path": "x" * 257})[0] == 400, "a path has a size")
    check(live("get", {"path": "/".join("x" * 17)})[0] == 400, "a path has a depth")
    check(call("POST", "/api/realtime/get", {"path": "a"}, extra={"X-Anteiku-Key": "wrong"})[0] == 401, "a wrong key")
    check(call("POST", "/api/game/realtime/set", {"gameId": game_id, "path": "a", "value": 1}, cookie=stranger)[0] == 404, "the game of someone else")

    check(panel("set", {"path": "config/version", "value": "1.0.0"})[0] == 200, "the panel writes")
    status, body = live("get", {"path": "config/version"})
    check(status == 200 and body["node"]["value"] == "1.0.0" and body["node"]["access"] == "public", "anyone with the key reads")
    first = body["node"]["version"]

    check(panel("set", {"path": "config/version", "value": "2", "version": 999})[0] == 409, "an old version")
    check(panel("set", {"path": "config/version", "value": "2", "version": 0})[0] == 409, "version zero doesn't overwrite")
    check(panel("set", {"path": "large", "value": "x" * 4097})[0] == 413, "values have a size")
    check(panel("set", {"path": "zero", "value": "a\x00"})[0] == 400, "a zero character can't be stored")
    check(panel("set", {"path": "bad path", "value": 1})[0] == 400, "the panel checks paths too")

    for path, value in (("events/summer/active", True), ("events/summer/bonus", 2), ("events/winter", False), ("events-old", 1), ("eventsnew", 1), ("events.old", 1)):
        check(panel("set", {"path": path, "value": value})[0] == 200, f"write {path}")

    status, body = live("list", {"path": "events"})
    check([entry["path"] for entry in body["entries"]] == ["events/summer/active", "events/summer/bonus", "events/winter"], "a prefix is exact")
    status, body = live("list", {"path": "events", "limit": 2})
    check(len(body["entries"]) == 2 and body["next"] == "events/summer/bonus", "a page says where it stopped")
    status, body = live("list", {"path": "events", "limit": 2, "after": body["next"]})
    check([entry["path"] for entry in body["entries"]] == ["events/winter"] and body["next"] is None, "the next page")

    children = json.loads(call("GET", f"/api/game/realtime?id={game_id}", cookie=owner)[2])["children"]
    check([child["name"] for child in children] == ["config", "events", "events-old", "events.old", "eventsnew"], "the first level of the panel")
    check(children[1]["paths"] == 3 and children[1]["node"] is None and children[2]["node"]["value"] == 1, "folders and values")
    children = json.loads(call("GET", f"/api/game/realtime?id={game_id}&path=events/summer", cookie=owner)[2])["children"]
    check([child["path"] for child in children] == ["events/summer/active", "events/summer/bonus"], "a deeper level")
    check(call("GET", f"/api/game/realtime?id={game_id}", cookie=stranger)[0] == 404, "the panel of someone else")
    check(panel("set", {"path": "events", "value": "both"})[0] == 200, "a path with a value and more paths")
    check(json.loads(call("GET", f"/api/game/realtime?id={game_id}&path=events", cookie=owner)[2])["node"]["value"] == "both", "the panel finds its value")
    check(panel("delete", {"path": "events"})[0] == 200, "the paths under it stay")
    check(live("get", {"path": "events/summer/active"})[0] == 200, "a delete takes only one path")

    for index in range(205):
        check(panel("set", {"path": f"folder/deep/{index}", "value": index})[0] == 200, "fill a folder")

    check(panel("set", {"path": "folder", "value": "own"})[0] == 200, "a folder with a value")
    check(panel("set", {"path": "folder-kept", "value": 1})[0] == 200, "a neighbor of the folder")
    check(json.loads(panel("delete-tree", {"path": "folder"})[2])["more"] is True, "a big folder goes in parts")
    check(json.loads(panel("delete-tree", {"path": "folder"})[2])["more"] is False, "until nothing is left")
    check(live("list", {"path": "folder"})[1]["entries"] == [] and live("get", {"path": "folder-kept"})[0] == 200, "only the folder is gone")
    check(panel("delete", {"path": "folder-kept"})[0] == 200, "clean the neighbor")
    check(panel("delete-tree", {"path": "x"}, stranger)[0] == 404, "the folder of someone else")

    # Rules
    check(live("set", {"path": "config/version", "value": "x"}, player)[1]["error"] == "read_only_path", "clients don't write public paths")
    check(panel("rules", {"defaultAccess": "moon", "paths": {}})[0] == 400, "unknown default")
    check(panel("rules", {"defaultAccess": "public", "paths": {"a b": "public"}})[0] == 400, "rule with a bad path")
    check(rules("public", {"events": "players", "events/winter": "server", "rooms": "shared"}) == 200, "save rules")

    check(live("get", {"path": "events/summer/bonus"})[1]["error"] == "not_signed_in", "players only")
    check(live("get", {"path": "events/summer/bonus"}, player)[0] == 200, "a rule reaches everything under it")
    check(live("get", {"path": "events/winter"}, player)[0] == 404, "the closest rule wins and server paths hide")
    check(live("list", {"path": "events"})[1]["entries"] == [], "lists follow the rules")
    check([entry["path"] for entry in live("list", {"path": "events"}, player)[1]["entries"]] == ["events/summer/active", "events/summer/bonus"], "players see theirs")
    check(live("set", {"path": "rooms/1", "value": 1})[1]["error"] == "not_signed_in", "shared needs a player")
    check(live("set", {"path": "rooms/1", "value": {"open": True}}, player)[0] == 200, "players write shared paths")
    check(live("delete", {"path": "rooms/1", "version": 1}, player)[0] == 409, "delete with an old version")
    check(live("delete", {"path": "rooms/1"}, player)[0] == 200, "players delete shared paths")
    check(live("delete", {"path": "rooms/1"}, player)[0] == 404, "delete twice")
    check(live("delete", {"path": "config/version"}, player)[0] == 403, "public paths stay")

    # The first connection: a WebSocket hears exactly what it listens to
    check(Socket("wrong").status == 401, "a socket needs a key")
    check(Socket(game_key, module="moon").status == 400, "a socket needs a module")
    socket_one = Socket(game_key)
    check(socket_one.status == 101 and base64.b64encode(hashlib.sha1((socket_one.client_key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode() in socket_one.head, "the upgrade")

    answer = socket_one.call("realtime.get", {"path": "config/version"})
    check(answer["status"] == 200 and answer["body"]["node"]["value"] == "1.0.0" and answer["protocol"] == "http", "calls go through a socket, it hears the road of the module")
    answer = socket_one.call("realtime.subscribe", {"path": "config"})
    check(answer["status"] == 200 and answer["body"]["entries"][0]["value"] == "1.0.0" and answer["body"]["revision"] >= first, "subscribe gives what is there now")
    check(socket_one.call("realtime.subscribe", {"path": "bad path"})["status"] == 400, "subscribe checks the path")

    check(panel("set", {"path": "config/version", "value": "1.1.0"})[0] == 200, "write a listened path")
    event = socket_one.wait_event()
    check(event["event"] == "realtime" and event["path"] == "config/version" and event["value"] == "1.1.0" and event["deleted"] is False, "the change arrives")
    revision = event["revision"]

    check(panel("set", {"path": "configs", "value": 1})[0] == 200, "write a neighbor")
    check(panel("set", {"path": "config/maintenance", "value": False})[0] == 200, "write a child")
    event = socket_one.wait_event()
    check(event["path"] == "config/maintenance", "a neighbor stays silent, a child arrives")

    check(panel("delete", {"path": "config/maintenance"})[0] == 200, "delete a listened path")
    event = socket_one.wait_event()
    check(event["deleted"] is True and event["value"] is None, "a delete arrives")

    check(socket_one.call("realtime.unsubscribe", {"path": "config"})["status"] == 200, "stop listening")
    check(panel("set", {"path": "config/version", "value": "1.2.0"})[0] == 200, "write after unsubscribe")
    check(socket_one.quiet(), "nothing after unsubscribe")

    # A subscribed parent and child still give one event
    socket_one.call("realtime.subscribe", {"path": "config"})
    socket_one.call("realtime.subscribe", {"path": "config/version"})
    socket_one.call("realtime.subscribe", {"path": ""})
    check(panel("set", {"path": "config/version", "value": "1.3.0"})[0] == 200, "write under two listens")
    check(socket_one.wait_event()["value"] == "1.3.0" and socket_one.quiet(), "one change is one event")

    for index in range(29):
        check(socket_one.call("realtime.subscribe", {"path": f"many/{index}"})["status"] == 200, "many listens")

    check(socket_one.call("realtime.subscribe", {"path": "one/more"})["body"]["error"] == "too_many_subscriptions", "listens have a limit")

    # Rules reach the changes
    guest = Socket(game_key)
    member = Socket(game_key)
    guest.call("realtime.subscribe", {"path": "events"})
    answer = member.call("realtime.subscribe", {"path": "events"}, token)
    check(len(answer["body"]["entries"]) == 2, "a player reads what the rules allow")
    check(guest.call("realtime.subscribe", {"path": "events"})["body"]["entries"] == [], "a guest reads nothing here")
    check(panel("set", {"path": "events/summer/bonus", "value": 3})[0] == 200, "write for players")
    check(member.wait_event()["value"] == 3, "a player hears it")
    check(guest.quiet(), "a guest doesn't")
    check(panel("set", {"path": "events/winter", "value": True})[0] == 200, "write a server path")
    check(member.quiet(), "nobody hears a server path")
    check(member.call("realtime.ping", {}, "wrong")["status"] == 200, "a ping with a bad token")
    check(panel("set", {"path": "events/summer/bonus", "value": 4})[0] == 200, "write after the token went bad")
    check(member.quiet(), "a bad token stops the player events")

    # A client that comes back only asks for what it missed
    status, body = live("sync", {"since": revision})
    check(status == 200 and body["reset"] is False and body["changes"][0]["path"] == "configs", "sync gives the missed changes")
    check(all(change["path"] not in ("events/summer/bonus", "events/winter") for change in body["changes"]), "sync follows the rules")
    check(live("sync", {"since": body["revision"]})[1]["changes"] == [], "nothing is missing")
    check(live("sync", {"since": body["revision"] + 5})[1]["reset"] is True, "a client from the future reads again")
    check(live("sync", {"since": -1})[0] == 400, "a bad revision")

    for index in range(205):
        panel("set", {"path": f"flood/{index % 3}", "value": index})

    check(live("sync", {"since": revision})[1]["reset"] is True, "too much missed means read again")

    # Another game hears nothing
    other = Socket(other_key)
    other.call("realtime.subscribe", {"path": "config"})
    check(panel("set", {"path": "config/version", "value": "1.4.0"})[0] == 200, "write in one game")
    check(other.quiet(), "games don't meet")

    # The rules of the protocol
    for bad in (other.frame(1, b"{}", masked=False), other.frame(2, b"x"), other.frame(0, b"x"), other.frame(1, b"x" * 17000), other.frame(3, b"x")):
        broken = Socket(game_key)
        broken.socket.sendall(bad)
        check(broken.closed(), "a frame that breaks the rules ends the connection")

    calm = Socket(game_key)
    calm.socket.sendall(calm.frame(9, b"hi"))
    check(calm.read_frame() == (10, b"hi"), "a ping gets a pong")
    text = json.dumps({"id": 1, "method": "realtime.ping"}).encode()
    calm.socket.sendall(calm.frame(1, text[:5], last=False) + calm.frame(9, b"") + calm.frame(0, text[5:]))
    check(calm.read_frame()[0] == 10 and calm.read_text()["reply"]["status"] == 200, "a message can come in frames, a ping can come between them")
    calm.socket.sendall(calm.frame(1, b"not json"))
    check(calm.read_text()["reply"]["status"] == 400, "a bad message only gets an error")
    calm.socket.sendall(b"".join(calm.frame(1, json.dumps({"id": index, "method": "realtime.ping"}).encode()) for index in range(5)))
    check([calm.read_text()["id"] for _ in range(5)] == [0, 1, 2, 3, 4], "answers keep the order")
    big = "x" * 3000
    check(panel("set", {"path": "big", "value": big})[0] == 200, "a big value")
    check(calm.call("realtime.get", {"path": "big"})["body"]["node"]["value"] == big, "a long frame")
    calm.socket.sendall(calm.frame(8, b""))
    check(calm.read_frame()[0] == 8 and calm.closed(), "a close gets a close")

    # Every module answers on a socket, through TLS too
    safe = Socket(game_key, TLS_PORT, True, "auth")
    check(safe.status == 101, "a socket through TLS")
    check(safe.call("auth.me", {}, token)["body"]["player"]["email"] == "live@example.com", "auth on a socket")
    check(safe.call("data.set", {"key": "a", "value": 1}, token)["status"] == 200, "data on a socket")
    safe.call("realtime.subscribe", {"path": "config"})
    check(panel("set", {"path": "config/version", "value": "1.5.0"})[0] == 200, "write for TLS")
    check(safe.wait_event()["value"] == "1.5.0", "a change through TLS")

    module = {"gameId": game_id, "module": "realtime", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"}
    check(call("POST", "/api/game/module", {**module, "mode": "websocket"}, cookie=owner)[0] == 200, "realtime wants a socket")
    check(call("POST", "/api/realtime/get", {"path": "config/version"}, extra=key)[1]["X-Anteiku-Protocol"] == "websocket", "http names the socket")
    check("protocol" not in safe.call("realtime.get", {"path": "config/version"}), "a socket is the right road now")

    # A client that lost its access stops hearing
    check(call("POST", "/api/game/module", {**module, "mode": "websocket", "sdkAccess": False}, cookie=owner)[0] == 200, "close realtime")
    check(panel("set", {"path": "config/version", "value": "1.6.0"})[0] == 200, "write while closed")
    check(safe.quiet(), "a closed module stays quiet")
    check(safe.call("realtime.ping")["body"]["error"] == "sdk_disabled", "a closed module refuses")
    check(call("POST", "/api/game/module", {**module, "mode": "websocket"}, cookie=owner)[0] == 200, "open realtime")
    check(panel("set", {"path": "config/version", "value": "1.7.0"})[0] == 200, "write after opening")
    check(safe.quiet(), "the refusal ended the listening")
    check(Socket(game_key).status == 101, "a new socket can come")

    check(call("POST", "/api/game/module", {**module, "mode": "websocket", "sdkAccess": False}, cookie=owner)[0] == 200, "close it again")
    check(Socket(game_key).status == 403, "a closed module refuses sockets")
    check(call("POST", "/api/game/module", {**module, "mode": "websocket"}, cookie=owner)[0] == 200, "open it again")

    # The same over TCP and UDP
    for mode, opener, delivery in (("tcp", TcpLink, "reliable"), ("udp", UdpLink, "reliable_unordered")):
        check(call("POST", "/api/game/module", {**module, "mode": mode, "delivery": delivery}, cookie=owner)[0] == 200, f"realtime on {mode}")
        link = opener(open_link(key, {"module": "realtime"}))
        answer = link.call("realtime.subscribe", {"path": "config"})
        check(answer["status"] == 200 and "protocol" not in answer, f"subscribe over {mode}")
        check(panel("set", {"path": "config/version", "value": mode})[0] == 200, f"write for {mode}")
        event = link.wait_push()
        check(event["path"] == "config/version" and event["value"] == mode, f"a change over {mode}")
        check(link.call("realtime.ping")["body"]["revision"] == event["revision"], f"ping over {mode}")

    check(call("POST", "/api/game/module", {**module, "mode": "http"}, cookie=owner)[0] == 200, "realtime back on http")

    # A connection that leaves takes its listens with it
    gone = Socket(game_key)
    gone.call("realtime.subscribe", {"path": "config"})
    gone.socket.close()
    time.sleep(0.1)
    check(panel("set", {"path": "config/version", "value": "after"})[0] == 200, "a write after a client left")

    # Limits work here apart from the other modules
    check(call("POST", "/api/game/limits", {"gameId": game_id, "module": "realtime", "limits": {"rules": [{"scope": "ip", "windowSeconds": 60, "maxRequests": 1, "blockSeconds": 1}]}}, cookie=owner)[0] == 200, "limit realtime")
    check(live("get", {"path": "config/version"})[0] == 200, "under the limit")
    check(live("get", {"path": "config/version"})[0] == 429, "over the limit")
    check(call("GET", "/api/players/me", extra=player)[0] == 200, "auth has its own limit")
    time.sleep(1.2)
    check(call("POST", "/api/game/limits", {"gameId": game_id, "module": "realtime", "limits": {"rules": []}}, cookie=owner)[0] == 200, "clear the limit")


def test_usage():
    owner = new_account("usage.owner@example.com")
    stranger = new_account("usage.stranger@example.com")
    check(give_plan(owner, "studio") == 200, "plan for usage tests")
    first = json.loads(create_game(owner, "Usage One")[2])["game"]["id"]
    second = json.loads(create_game(owner, "Usage Two")[2])["game"]["id"]
    key = {"X-Anteiku-Key": game_detail(owner, first)["apiKey"]}

    def usage(game=first, cookie=owner):
        return json.loads(call("GET", f"/api/game/usage?id={game}", cookie=cookie)[2])

    def sql(text):
        return subprocess.run(["psql", *ADMIN, DATABASE, "-Atc", text], check=True, capture_output=True, text=True).stdout.strip()

    def panel(path, body, game=first):
        return call("POST", f"/api/game/realtime/{path}", {"gameId": game, **body}, cookie=owner)

    check(call("GET", f"/api/game/usage?id={first}", cookie=stranger)[0] == 404, "usage of someone else")
    check(call("GET", f"/api/game/usage?id={first}")[0] == 401, "usage needs an account")
    start = usage()
    check(start["storage"] == {"playerData": 0, "realtime": 0, "files": 0, "cache": 0, "accountUsed": 0, "accountLimit": 50000000000, "plan": "studio"}, "a new game is empty")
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

    listeners = [Socket(key["X-Anteiku-Key"]) for _ in range(3)]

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


def test_plugins():
    owner = new_account("plugin.owner@example.com")
    stranger = new_account("plugin.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for plugin tests")
    game_id = json.loads(create_game(owner, "Plugin Game")[2])["game"]["id"]
    other_game = json.loads(create_game(owner, "Plugin Other")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    other_key = {"X-Anteiku-Key": game_detail(owner, other_game)["apiKey"]}
    key = {"X-Anteiku-Key": game_key}

    for game in (game_id, other_game):
        check(call("POST", "/api/game/auth-method", {"gameId": game, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for plugin tests")

    def player(email, game_key_header=key):
        session = json.loads(call("POST", "/api/players/register", {"email": email, "password": "a good password"}, extra=game_key_header)[2])
        return {**game_key_header, "Authorization": f"Bearer {session['token']}"}, session["player"]["id"]

    alice, alice_id = player("plug.alice@example.com")
    bob, bob_id = player("plug.bob@example.com")
    carol, carol_id = player("plug.carol@example.com", other_key)

    def panel(path, body, cookie=owner):
        status, _, text = call("POST", f"/api/game/plugins/{path}", {"gameId": game_id, **body}, cookie=cookie)
        return status, json.loads(text) if text else {}

    def create(name, source):
        status, body = panel("create", {"name": name, "source": source})
        check(status == 201, f"create {name}, got {status} {body}")
        return body["id"]

    def publish(plugin, source=None):
        if source is not None:
            check(panel("save", {"pluginId": plugin, "source": source})[0] == 200, "save a draft")

        return panel("publish", {"pluginId": plugin})

    def install(name, source):
        plugin = create(name, source)
        status, body = publish(plugin)
        check(status == 200, f"publish {name}, got {status} {body}")
        return plugin

    def rpc(name, params=None, who=alice):
        status, _, text = call("POST", "/api/plugins/call", {"name": name, "params": params or {}}, extra=who)
        return status, json.loads(text) if text else {}

    def data(path, body, who=alice):
        return json.loads(call("POST", f"/api/data/{path}", body, extra=who)[2])

    def logs():
        return json.loads(call("GET", f"/api/game/plugins?id={game_id}", cookie=owner)[2])["logs"]

    # Writing and publishing
    check(panel("create", {"name": "first"}, stranger)[0] == 404, "the game of someone else")
    check(panel("create", {"name": "bad name"})[0] == 400, "a bad name")
    check(panel("create", {"name": "big", "source": "x" * 70000})[0] == 413, "a big plugin")
    plugin = create("first", "")
    check(panel("create", {"name": "first"})[0] == 409, "a name is once")
    check(panel("publish", {"pluginId": plugin}, stranger)[0] == 404, "the plugin of someone else")
    check(call("GET", f"/api/game/plugin?id={other_game}&pluginId={plugin}", cookie=owner)[0] == 404, "a plugin stays in its game")

    status, body = publish(plugin, "local x = \n\n)")
    check(status == 400 and body["error"] == "code_error" and ":3:" in body["message"], "a syntax error says its line")
    status, body = publish(plugin, "error('boom')")
    check(status == 400 and "boom" in body["message"], "an error at the top stops the publish")
    status, body = publish(plugin, "anteiku.data.get('x', 'y')")
    check(status == 400 and "inside a handler" in body["message"], "the top can't touch data")
    status, body = publish(plugin, "anteiku.on('moon', function() end)")
    check(status == 400 and "no hook" in body["message"], "an unknown hook")
    status, body = publish(plugin, "anteiku.every('fast', 5, function() end)")
    check(status == 400, "a job can't run that often")
    status, body = publish(plugin, "anteiku.rpc('a', function() end)\nanteiku.rpc('a', function() end)")
    check(status == 400 and "twice" in body["message"], "a name twice")
    status, body = publish(plugin, "while true do end")
    check(status == 400 and "time" in body["message"], "an endless top can't be published")
    check(rpc("hello")[0] == 404, "a draft isn't live")

    long_comment = "-- " + "x" * 30000 + "\n"
    status, body = publish(plugin, long_comment + """
anteiku.rpc("hello", function(ctx, params)
  anteiku.log("hello from", ctx.player)
  return { who = ctx.player, plugin = ctx.plugin, twice = params.n * 2, list = { 1, 2, 3 }, nothing = nil }
end)

anteiku.rpc("open", function(ctx)
  return { player = ctx.player ~= nil }
end, { public = true })

anteiku.rpc("broken", function()
  local nothing = nil
  return nothing.field
end)

anteiku.rpc("no", function()
  anteiku.fail("not_enough_gold")
end)
""")
    check(status == 200 and body["liveVersion"] == 1 and len(body["handlers"]) == 4, "a plugin bigger than a normal request")
    check(call("POST", "/api/game/limits", {"gameId": game_id, "module": "auth", "x": "y" * 20000}, cookie=owner)[0] != 200, "other routes keep the small limit")

    status, body = rpc("hello", {"n": 21})
    check(status == 200 and body["result"] == {"who": alice_id, "plugin": "first", "twice": 42, "list": [1, 2, 3]}, f"an rpc, got {body}")
    check(rpc("hello", {"n": 1}, key)[1]["error"] == "not_signed_in", "an rpc needs a player")
    check(rpc("open", who=key)[1]["result"] == {"player": False}, "a public rpc works without one")
    check(rpc("open")[1]["result"] == {"player": True}, "and it knows a player")
    check(rpc("nothing")[1]["error"] == "rpc_not_found", "an unknown rpc")
    check(call("POST", "/api/plugins/call", {"name": "open"}, extra=other_key)[0] == 404, "an rpc stays in its game")
    status, body = rpc("no")
    check(status == 422 and body["error"] == "not_enough_gold", "a fail code reaches the client")
    status, body = rpc("broken")
    check(status == 500 and body == {"error": "plugin_error"}, "a crash shows nothing to the client")
    check(any(line["failed"] and "first:" in line["message"] for line in logs()), "the owner sees the crash with its line")
    check(any("hello from" in line["message"] for line in logs()), "the owner sees the logs")

    # The fence
    fence = install("fence", """
local escapes = {
  os_exit = function() return os.exit end,
  os_execute = function() return os.execute end,
  os_getenv = function() return os.getenv end,
  io = function() return io end,
  debug = function() return debug end,
  load = function() return load end,
  loadstring = function() return loadstring end,
  dofile = function() return dofile end,
  require = function() return require end,
  package = function() return package end,
}

anteiku.rpc("escape", function()
  local found = {}
  for name, read in escapes do
    if read() ~= nil then table.insert(found, name) end
  end
  return found
end)

anteiku.rpc("locked", function()
  local tries = {
    function() string.rep = nil end,
    function() anteiku.data = nil end,
    function() anteiku.data.get = nil end,
    function() math.pi = 3 end,
    function() setmetatable(string, {}) end,
    function() getmetatable("").__index = {} end,
  }
  local broke = 0
  for _, try in tries do
    if pcall(try) then broke += 1 end
  end
  return broke
end)

count = 0
local kept = {}

anteiku.rpc("memory", function()
  count += 1
  table.insert(kept, 1)
  return { count, #kept }
end)
""")
    check(rpc("escape")[1]["result"] == [], "nothing reaches outside")
    check(rpc("locked")[1]["result"] == 0, "the libraries are locked")
    rpc("memory")
    check(rpc("memory")[1]["result"] == [1, 1], "nothing stays between runs")

    # Code that wants to hurt the server
    bombs = {
        "loop": ("plugin_timeout", "while true do end"),
        "catcher": ("plugin_timeout", "while true do pcall(function() while true do end end) end"),
        "wrapped": ("plugin_timeout", "coroutine.wrap(function() while true do end end)()"),
        "pattern": ("plugin_timeout", "return string.match(string.rep('a', 5000), string.rep('a-', 12) .. 'b')"),
        "gsub": ("plugin_timeout", "return string.gsub(string.rep('a', 5000), string.rep('.-', 12) .. 'x', '')"),
        "sort": ("plugin_timeout", "local t = {} for i = 1, 100000 do t[i] = i end while true do table.sort(t, function(a, b) return a > b end) end"),
        "growth": ("plugin_out_of_memory", "local t = {} while true do table.insert(t, string.rep('x', 1000) .. #t) end"),
        "rep": ("plugin_out_of_memory", "return string.rep('x', 1000000000)"),
        "create": ("plugin_error", "return table.create(1000000000, 0)"),
        "buffer": ("plugin_out_of_memory", "return buffer.create(1000000000)"),
        "recursion": ("plugin_error", "local function f() return 1 + f() end return f()"),
        "result": ("plugin_error", "return string.rep('x', 100000)"),
        "self": ("plugin_error", "local t = {} t.t = t return t"),
        "function": ("plugin_error", "return print"),
        "yield": ("plugin_error", "coroutine.yield(1) return 2"),
        "calls": ("plugin_error", "for i = 1, 1000 do anteiku.realtime.get('x') end"),
    }

    install("bombs", "\n".join(f'anteiku.rpc("bomb_{name}", function() {code} end)' for name, (_, code) in bombs.items()))

    for name, (expected, _) in bombs.items():
        started = time.time()
        status, body = rpc(f"bomb_{name}")
        spent = time.time() - started
        check(status == 500 and body["error"] == expected, f"bomb {name} gave {status} {body}")
        check(spent < 2, f"bomb {name} took {spent} seconds")

    threads = [threading.Thread(target=lambda: rpc("bomb_loop")) for _ in range(16)]

    for thread in threads:
        thread.start()

    check(call("GET", "/api/hello")[0] == 200, "the server answers during an attack")

    for thread in threads:
        thread.join()

    # One run is one transaction
    bank = install("bank", """
anteiku.rpc("give", function(ctx, params)
  anteiku.data.set(ctx.player, "gold", params.gold)
  return anteiku.data.get(ctx.player, "gold")
end)

anteiku.rpc("buy", function(ctx)
  local gold = anteiku.data.get(ctx.player, "gold") or 0
  if gold < 100 then anteiku.fail("not_enough_gold") end
  anteiku.data.set(ctx.player, "gold", gold - 100)
  anteiku.data.set(ctx.player, "sword", true)
  return gold - 100
end)

anteiku.rpc("buy_then_crash", function(ctx)
  anteiku.data.set(ctx.player, "gold", 1)
  anteiku.realtime.set("shop/news", "sold")
  error("late crash")
end)

anteiku.rpc("buy_then_fail", function(ctx)
  anteiku.data.increment(ctx.player, "gold", -50)
  anteiku.fail("changed_my_mind")
end)

anteiku.rpc("hide_fail", function(ctx)
  anteiku.data.set(ctx.player, "gold", 2)
  pcall(function() anteiku.fail("hidden") end)
  return "fine"
end)

anteiku.rpc("hide_timeout", function(ctx)
  anteiku.data.set(ctx.player, "gold", 3)
  pcall(function() while true do end end)
  return "fine"
end)

anteiku.rpc("news", function(ctx, params)
  anteiku.realtime.set("shop/news", params.text)
  return anteiku.realtime.get("shop/news")
end)

anteiku.rpc("steal", function(ctx, params)
  return anteiku.data.get(params.player, "secret")
end)

anteiku.rpc("write_stolen", function(ctx, params)
  anteiku.data.set(params.player, "gold", 1)
end)

anteiku.rpc("check_error", function(ctx, params)
  local good, message = pcall(function() anteiku.data.get(params.player, "x") end)
  return { good, tostring(message) }
end)

anteiku.rpc("types", function(ctx, params)
  anteiku.data.set(ctx.player, "shape", { a = 1, b = { 1, 2 }, c = "x", d = true, e = 1.5 })
  return anteiku.data.list(ctx.player).shape
end)

anteiku.rpc("save_function", function(ctx)
  anteiku.data.set(ctx.player, "bad", print)
end)
""")

    check(rpc("give", {"gold": 150})[1]["result"] == 150, "a write")
    check(rpc("buy")[1]["result"] == 50, "a purchase")
    check(data("get", {"key": "gold"})["entry"]["value"] == 50 and data("get", {"key": "sword"})["entry"]["value"] is True, "both writes stay")
    check(rpc("buy")[1]["error"] == "not_enough_gold", "no money")
    check(data("get", {"key": "gold"})["entry"]["value"] == 50, "nothing changed")

    listener = Socket(game_key)
    listener.call("realtime.subscribe", {"path": "shop"})

    check(rpc("buy_then_crash")[0] == 500, "a crash")
    check(data("get", {"key": "gold"})["entry"]["value"] == 50, "a crash undoes the writes")
    check(call("POST", "/api/realtime/get", {"path": "shop/news"}, extra=key)[0] == 404, "and the realtime writes")
    check(listener.quiet(), "nobody heard a change that was undone")

    check(rpc("buy_then_fail")[1]["error"] == "changed_my_mind", "a fail")
    check(data("get", {"key": "gold"})["entry"]["value"] == 50, "a fail undoes the writes")
    check(rpc("hide_fail")[1]["error"] == "hidden", "pcall can't hide a fail")
    check(data("get", {"key": "gold"})["entry"]["value"] == 50, "a hidden fail undoes the writes")
    check(rpc("hide_timeout")[1]["error"] == "plugin_timeout", "pcall can't hide a timeout")
    check(data("get", {"key": "gold"})["entry"]["value"] == 50, "a hidden timeout undoes the writes")

    check(rpc("news", {"text": "open"})[1]["result"] == "open", "a plugin reads its own write")
    check(listener.wait_event()["value"] == "open", "a kept change reaches listeners")

    # The rules are for clients, the walls between games stay
    check(call("POST", "/api/game/data/rules", {"gameId": game_id, "defaultAccess": "private", "keys": {"gold": "server"}}, cookie=owner)[0] == 200, "gold is for the server")
    check(call("POST", "/api/data/set", {"key": "gold", "value": 999999}, extra=alice)[0] == 403, "a client can't cheat")
    check(rpc("give", {"gold": 70})[1]["result"] == 70, "a plugin writes a server key")

    data("set", {"key": "secret", "value": "bob"}, bob)
    check(rpc("steal", {"player": bob_id})[1]["result"] == "bob", "a plugin reads players of its game")
    data("set", {"key": "secret", "value": "carol"}, carol)
    check(rpc("steal", {"player": carol_id})[0] == 500, "a player of another game can't be read")
    check(rpc("write_stolen", {"player": carol_id})[0] == 500, "or written")
    check(rpc("steal", {"player": "' OR 1=1 --"})[0] == 500, "a bad id is only a bad id")
    check(rpc("check_error", {"player": carol_id})[1]["result"][1].endswith("no such player in this game"), "a plugin can catch that")
    check(json.loads(call("POST", "/api/data/list", {}, extra=carol)[2])["entries"][0]["value"] == "carol", "the other game is untouched")
    check(rpc("types")[1]["result"] == {"a": 1, "b": [1, 2], "c": "x", "d": True, "e": 1.5}, "json goes both ways")
    check(rpc("save_function")[0] == 500, "a function can't be saved")

    subprocess.run(["psql", *ADMIN, DATABASE, "-c", "UPDATE users SET storage_bytes = 500000000000 WHERE email = 'plugin.owner@example.com'"], check=True, capture_output=True)
    check(rpc("give", {"gold": 123456789})[0] == 500, "a plugin hits the wall of the plan too")
    subprocess.run(["psql", *ADMIN, DATABASE, "-c", "UPDATE users SET storage_bytes = 100 WHERE email = 'plugin.owner@example.com'"], check=True, capture_output=True)

    # A test in the panel changes nothing
    source = 'anteiku.rpc("dry", function(ctx) anteiku.data.set(ctx.player, "dry", 1) anteiku.log("in the test") return 7 end)'
    status, body = panel("test", {"pluginId": bank, "source": source, "name": "dry", "playerId": alice_id})
    check(status == 200 and body["outcome"] == "done" and body["value"] == 7 and body["logs"] == ["in the test"], f"a test shows the result, got {body}")
    check(call("POST", "/api/data/get", {"key": "dry"}, extra=alice)[0] == 404, "a test undoes its writes")
    check(rpc("dry")[0] == 404, "a test publishes nothing")
    check(panel("test", {"pluginId": bank, "source": "x x", "name": "dry"})[0] == 400, "a test shows syntax errors")
    check(panel("test", {"pluginId": bank, "source": source, "name": "dry"})[1]["outcome"] == "crashed", "a player is only there if one is picked")
    check(panel("test", {"pluginId": bank, "source": source, "name": "dry", "playerId": carol_id})[0] == 404, "a test can't use another game")

    # Versions
    versions = install("versions", 'anteiku.rpc("version", function() return 1 end)')
    check(publish(versions, 'anteiku.rpc("version", function() return 2 end)')[1]["liveVersion"] == 2, "a second version")
    check(rpc("version")[1]["result"] == 2, "the new code runs at once")
    check(panel("rollback", {"pluginId": versions, "version": 9})[0] == 404, "an unknown version")
    check(panel("rollback", {"pluginId": versions, "version": 1})[1]["liveVersion"] == 1, "go back")
    check(rpc("version")[1]["result"] == 1, "the old code runs")
    detail = json.loads(call("GET", f"/api/game/plugin?id={game_id}&pluginId={versions}", cookie=owner)[2])["plugin"]
    check("return 2" in detail["source"] and [item["version"] for item in detail["versions"]] == [2, 1] and detail["liveVersion"] == 1, "the draft stays, the versions are listed")

    taken = create("taken", 'anteiku.rpc("version", function() end)')
    check(publish(taken)[1]["error"] == "rpc_taken", "an rpc name belongs to one plugin")
    check(rpc("version")[1]["result"] == 1, "a refused publish changes nothing")

    check(panel("enable", {"pluginId": versions, "enabled": False})[0] == 200, "turn off")
    check(rpc("version")[1]["error"] == "rpc_not_found", "an off plugin doesn't answer")
    check(panel("enable", {"pluginId": versions, "enabled": True})[0] == 200, "turn on")
    check(rpc("version")[0] == 200, "an on plugin answers")
    check(panel("delete", {"pluginId": versions})[0] == 200, "delete")
    check(rpc("version")[0] == 404, "a deleted plugin is gone")

    # Hooks and jobs
    install("events", """
anteiku.on("player.registered", function(ctx, event)
  anteiku.data.set(event.player, "starter", 500)
end)

anteiku.on("player.signed_in", function(ctx)
  anteiku.data.increment(ctx.player, "visits", 1)
end)

anteiku.every("tick", 60, function()
  anteiku.realtime.set("clock/ticks", (anteiku.realtime.get("clock/ticks") or 0) + 1)
end)
""")
    dave, _ = player("plug.dave@example.com")
    time.sleep(0.5)
    check(data("get", {"key": "starter"}, dave)["entry"]["value"] == 500, "a hook runs after a sign up")
    call("POST", "/api/players/login", {"email": "plug.dave@example.com", "password": "a good password"}, extra=key)
    time.sleep(0.5)
    check(data("get", {"key": "visits"}, dave)["entry"]["value"] == 1, "a hook runs after a sign in")

    subprocess.run(["psql", *ADMIN, DATABASE, "-c", "UPDATE plugin_handlers SET next_run = now() - interval '1 second' WHERE kind = 'job'"], check=True, capture_output=True)
    time.sleep(5.5)
    check(json.loads(call("POST", "/api/realtime/get", {"path": "clock/ticks"}, extra=key)[2])["node"]["value"] == 1, "a job runs when its time comes")
    time.sleep(5.5)
    check(json.loads(call("POST", "/api/realtime/get", {"path": "clock/ticks"}, extra=key)[2])["node"]["value"] == 1, "and it runs once")

    # Every connection and the settings of the module
    module = {"gameId": game_id, "module": "plugins", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"}
    token = alice["Authorization"].split(" ")[1]
    socket_client = Socket(game_key, module="plugins")
    check(socket_client.call("plugins.call", {"name": "hello", "params": {"n": 2}}, token)["body"]["result"]["twice"] == 4, "an rpc on a socket")
    link = TcpLink(open_link(key, {"module": "plugins"}))
    check(link.call("plugins.call", {"name": "hello", "params": {"n": 3}}, token)["body"]["result"]["twice"] == 6, "an rpc over tcp")
    link = UdpLink(open_link(key, {"module": "plugins"}))
    check(link.call("plugins.call", {"name": "no"}, token)["body"]["error"] == "not_enough_gold", "an rpc over udp")

    check(call("POST", "/api/game/module", {**module, "mode": "http", "sdkAccess": False}, cookie=owner)[0] == 200, "close plugins")
    check(rpc("open", who=key)[1]["error"] == "sdk_disabled", "a closed module refuses")
    check(call("POST", "/api/game/module", {**module, "mode": "http"}, cookie=owner)[0] == 200, "open plugins")

    time.sleep(5.2)
    usage = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["plugins"]
    check(usage["runs"] > 40 and usage["errors"] > 10 and usage["micros"] > 0, f"runs are counted, got {usage}")
    check(usage["includedRuns"] == 100000000 and usage["paidRuns"] == 0 and usage["runDollars"] == 0, "runs inside the plan cost nothing")
    check(usage["cpuSeconds"] > 0 and usage["megabyteMinutes"] > 0 and abs(usage["dollars"] - usage["runDollars"] - usage["cpuDollars"] - usage["memoryDollars"]) < 1e-12,
          f"a plugin pays for its CPU and its memory, got {usage}")

    subprocess.run(["psql", *ADMIN, DATABASE, "-c", f"UPDATE plugin_usage SET runs = runs + 105000000 WHERE game_id = '{game_id}'"], check=True, capture_output=True)
    usage = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["plugins"]
    check(usage["paidRuns"] > 5000000 and abs(usage["runDollars"] - usage["paidRuns"] / 1000000 * usage["dollarsPerMillion"]) < 1e-9, f"only the runs above the plan cost, got {usage}")
    check(rpc("open", who=key)[0] == 200, "going over never stops a game")


def test_loops():
    owner = new_account("loop.owner@example.com")
    stranger = new_account("loop.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for loop tests")
    game_id = json.loads(create_game(owner, "Loop Game")[2])["game"]["id"]
    key = {"X-Anteiku-Key": game_detail(owner, game_id)["apiKey"]}

    def panel(path, body, cookie=owner):
        status, _, text = call("POST", f"/api/game/loops/{path}", {"gameId": game_id, **body}, cookie=cookie)
        return status, json.loads(text) if text else {}

    def make(name, source, rate=10):
        status, body = panel("create", {"name": name, "tickRate": rate})
        check(status == 201, f"create {name}, got {status} {body}")
        loop = body["id"]
        check(panel("save", {"loopId": loop, "source": source})[0] == 200, "save a loop")
        status, body = panel("publish", {"loopId": loop})
        check(status == 200, f"publish {name}, got {status} {body}")
        return loop

    def read(path):
        status, _, text = call("POST", "/api/realtime/get", {"path": path}, extra=key)
        return json.loads(text)["node"]["value"] if status == 200 else None

    def detail(loop):
        return json.loads(call("GET", f"/api/game/loop?id={game_id}&loopId={loop}", cookie=owner)[2])["loop"]

    def logs():
        return json.loads(call("GET", f"/api/game/loops?id={game_id}", cookie=owner)[2])["logs"]

    def wait_for(condition, what, seconds=5):
        ending = time.time() + seconds

        while time.time() < ending:
            if condition():
                return

            time.sleep(0.05)

        check(False, what)

    # Writing them
    check(panel("create", {"name": "x"}, stranger)[0] == 404, "the game of someone else")
    check(panel("create", {"name": "bad name"})[0] == 400, "a bad name")
    check(panel("create", {"name": "fast", "tickRate": 61})[0] == 400, "a rate has a limit")
    check(panel("create", {"name": "slow", "tickRate": 0})[0] == 400, "a rate is at least one")
    check(panel("create", {"name": "large", "source": "x" * 70000})[0] == 413, "a big loop")
    filled = panel("create", {"name": "filled", "source": "anteiku.tick(function() end)"})[1]["id"]
    check(detail(filled)["source"] == "anteiku.tick(function() end)" and panel("publish", {"loopId": filled})[0] == 200, "a loop can start with code")

    def live():
        return json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["live"]

    # The panel sees the last second of the loops
    check(panel("rate", {"loopId": filled, "tickRate": 10})[0] == 200 and panel("start", {"loopId": filled})[0] == 200, "run a loop for the game page")
    wait_for(lambda: live()["loops"] == 1 and 5 <= live()["ticksPerSecond"] <= 12 and live()["loopMemory"] > 0, f"the game page sees the loop, got {live()}", 4)
    check(panel("stop", {"loopId": filled})[0] == 200, "stop it again")
    wait_for(lambda: live() == {**live(), "loops": 0, "ticksPerSecond": 0, "loopMemory": 0}, "a stopped loop leaves nothing", 4)
    empty = panel("create", {"name": "empty"})[1]["id"]
    check(panel("create", {"name": "empty"})[0] == 409, "a name is once")
    check(panel("start", {"loopId": empty})[1]["error"] == "not_published", "a draft can't run")
    check(panel("publish", {"loopId": empty})[1]["error"] == "code_error", "a loop needs a tick")
    panel("save", {"loopId": empty, "source": "anteiku.rpc('x', function() end)"})
    check("only has start" in panel("publish", {"loopId": empty})[1]["message"], "a loop has no rpc")
    panel("save", {"loopId": empty, "source": "anteiku.tick(function() end)\nanteiku.tick(function() end)"})
    check("twice" in panel("publish", {"loopId": empty})[1]["message"], "one tick")
    panel("save", {"loopId": empty, "source": "anteiku.data.get('a', 'b')\nanteiku.tick(function() end)"})
    check("inside a handler" in panel("publish", {"loopId": empty})[1]["message"], "the top can't touch data")
    check(panel("delete", {"loopId": empty})[0] == 200, "delete a loop")

    plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "not_a_loop", "source": "anteiku.tick(function() end)"}, cookie=owner)[2])["id"]
    status, _, text = call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)
    check(status == 400 and "only a loop" in json.loads(text)["message"], "a plugin has no tick")

    # It keeps running and it keeps its memory
    counter = make("counter", """
local count = 0
local kept = {}

anteiku.start(function(ctx)
  anteiku.realtime.set("loop/started", (anteiku.realtime.get("loop/started") or 0) + 1)
end)

anteiku.tick(function(ctx, seconds)
  count += 1
  table.insert(kept, seconds)
  anteiku.realtime.set("loop/count", count)
  anteiku.realtime.set("loop/rate", ctx.rate)
  anteiku.realtime.set("loop/name", ctx.loop)
end)

anteiku.stop(function()
  anteiku.realtime.set("loop/stopped", count)
end)
""", 20)
    check(detail(counter)["running"] is False and detail(counter)["stats"] is None, "publishing doesn't start it")
    time.sleep(0.2)
    check(read("loop/count") is None, "a stopped loop does nothing")

    check(panel("start", {"loopId": counter})[0] == 200, "start")
    time.sleep(2.05)
    count = read("loop/count")
    check(32 <= count <= 44, f"20 ticks in a second, got {count} in two")
    check(read("loop/started") == 1, "start runs once")
    check(read("loop/rate") == 20 and read("loop/name") == "counter", "ctx says what it is")

    listener = Socket(key["X-Anteiku-Key"])
    listener.call("realtime.subscribe", {"path": "loop/count"})
    check(listener.wait_event()["value"] > count, "clients hear a loop")
    listener.socket.close()

    stats = detail(counter)["stats"]
    check(stats["ticks"] >= count and stats["errors"] == 0 and stats["memory"] > 0, f"stats, got {stats}")

    check(panel("rate", {"loopId": counter, "tickRate": 60})[0] == 200, "a faster rate while running")
    before = read("loop/count")
    time.sleep(1)
    gained = read("loop/count") - before
    check(40 <= gained <= 66, f"a new rate works at once, got {gained}")
    check(read("loop/rate") == 60, "ctx hears the new rate")
    check(panel("rate", {"loopId": counter, "tickRate": 61})[0] == 400, "a rate has a limit")
    check(panel("rate", {"loopId": counter, "tickRate": 20})[0] == 200, "slow down again")

    # A new version takes over at once, the old one says goodbye
    panel("save", {"loopId": counter, "source": 'anteiku.tick(function() anteiku.realtime.set("loop/version", 2) end)'})
    check(panel("publish", {"loopId": counter})[1]["liveVersion"] == 2, "publish while running")
    wait_for(lambda: read("loop/version") == 2, "the new code runs")
    wait_for(lambda: read("loop/stopped") is not None, "the old code ran its stop")
    check(panel("rollback", {"loopId": counter, "version": 1})[0] == 200, "go back while running")
    wait_for(lambda: read("loop/started") == 2, "the old code runs again")

    check(panel("stop", {"loopId": counter})[0] == 200, "stop")
    time.sleep(0.2)
    stopped = read("loop/count")
    time.sleep(0.3)
    check(read("loop/count") == stopped and detail(counter)["running"] is False, "a stopped loop stays stopped")

    # A tick is a transaction
    undone = make("undone", """
anteiku.tick(function(ctx)
  anteiku.realtime.set("undone/value", 1)
  error("after the write")
end)
""", 20)
    panel("start", {"loopId": undone})
    wait_for(lambda: detail(undone)["running"] is False, "five crashes in a row stop a loop")
    check("after the write" in detail(undone)["lastError"], "the owner sees why")
    check(read("undone/value") is None, "a crashed tick undoes its writes")

    failing = make("failing", """
local tries = 0

anteiku.tick(function()
  tries += 1
  anteiku.realtime.set("failing/tries", tries)
  anteiku.fail("not_now")
end)
""", 20)
    panel("start", {"loopId": failing})
    time.sleep(1)
    check(detail(failing)["running"] is True and read("failing/tries") is None, "a fail undoes the tick and the loop goes on")
    panel("stop", {"loopId": failing})

    # Code that wants to hurt
    bombs = {
        "spin": ("anteiku.tick(function() while true do end end)", "ran out of time"),
        "hide": ("anteiku.tick(function() while true do pcall(function() while true do end end) end end)", "ran out of time"),
        "grow": ("local kept = {}\nanteiku.tick(function() while true do table.insert(kept, string.rep('x', 100000) .. #kept) end end)", "memory"),
        "pattern": ("anteiku.tick(function() return string.match(string.rep('a', 5000), string.rep('a-', 12) .. 'b') end)", "ran out of time"),
    }

    for name, (source, reason) in bombs.items():
        loop = make(f"bomb_{name}", source, 60)
        panel("start", {"loopId": loop})
        wait_for(lambda: detail(loop)["running"] is False, f"bomb {name} is stopped")
        check(reason in detail(loop)["lastError"], f"bomb {name} says why, got {detail(loop)['lastError']}")
        check(call("GET", "/api/hello")[0] == 200, "the server is fine")

    # Many at once don't stop the API
    spinners = []

    for index in range(4):
        loop = make(f"spin{index}", "anteiku.tick(function() local x = 0 for i = 1, 100000000 do x += i end end)", 60)
        panel("start", {"loopId": loop})
        spinners.append(loop)

    started = time.time()
    check(call("GET", "/api/hello")[0] == 200 and call("POST", "/api/realtime/get", {"path": "x"}, extra=key)[0] == 404, "the API answers next to busy loops")
    check(time.time() - started < 1, "and it answers fast")

    for loop in spinners:
        panel("stop", {"loopId": loop})

    # Too many log lines stay in check
    noisy = make("noisy", 'anteiku.tick(function(ctx) anteiku.log("tick", ctx.tick) end)', 60)
    panel("start", {"loopId": noisy})
    time.sleep(1.2)
    panel("stop", {"loopId": noisy})
    time.sleep(5.2)
    lines = [line for line in logs() if line["loop"] == "noisy" and line["message"].startswith("tick")]
    check(0 < len(lines) <= 45, f"a second of logs has a limit, got {len(lines)}")
    check(any(line["message"] == "stopped" and line["loop"] == "noisy" for line in logs()), "the logs say what happened")

    # Plans
    small = new_account("loop.small@example.com")
    check(call("POST", "/api/plan", {"plan": "solo"}, cookie=small)[0] == 200, "a small plan")
    small_game = json.loads(create_game(small, "Small")[2])["game"]["id"]

    def small_panel(path, body):
        status, _, text = call("POST", f"/api/game/loops/{path}", {"gameId": small_game, **body}, cookie=small)
        return status, json.loads(text) if text else {}

    def small_loop(name, source, rate):
        loop = small_panel("create", {"name": name, "tickRate": rate})[1]["id"]
        small_panel("save", {"loopId": loop, "source": source})
        check(small_panel("publish", {"loopId": loop})[0] == 200, "publish on a small plan")
        return loop

    check(small_panel("create", {"name": "x", "tickRate": 6})[0] == 400, "a plan limits the rate")
    burner = small_loop("burner", "anteiku.tick(function() local start = os.clock() while os.clock() - start < 0.03 do end end)", 5)
    other = small_loop("other", "anteiku.tick(function() end)", 1)
    check(small_panel("rate", {"loopId": burner, "tickRate": 6})[0] == 403, "a plan limits a change too")
    check(small_panel("start", {"loopId": burner})[0] == 200, "start on a small plan")
    check(small_panel("start", {"loopId": other})[1]["error"] == "too_many_running", "a plan limits running loops")
    time.sleep(2.2)
    stats = json.loads(call("GET", f"/api/game/loop?id={small_game}&loopId={burner}", cookie=small)[2])["loop"]["stats"]
    check(stats["skipped"] > 0 and stats["ticks"] <= 6, f"a game can't burn more than its share, got {stats}")
    small_panel("stop", {"loopId": burner})

    busy = make("downgrade", "anteiku.tick(function() end)", 60)
    second = make("downgrade2", "anteiku.tick(function() end)", 10)
    panel("start", {"loopId": busy})
    panel("start", {"loopId": second})
    time.sleep(0.2)
    subprocess.run(["psql", *ADMIN, DATABASE, "-c", f"DELETE FROM games WHERE owner_id = (SELECT id FROM users WHERE email = 'loop.owner@example.com') AND id <> '{game_id}'"], check=True, capture_output=True)
    check(call("POST", "/api/plan", {"plan": "solo"}, cookie=owner)[0] == 200, "a smaller plan")
    check(detail(busy)["tickRate"] == 5 and detail(busy)["running"] is True, "the rate comes down")
    check(detail(second)["running"] is False and detail(second)["stats"] is None, "extra loops stop")
    panel("stop", {"loopId": busy})

    # A test run undoes everything
    source = 'anteiku.start(function() anteiku.log("up") end)\nanteiku.tick(function() anteiku.realtime.set("dry/run", 1) anteiku.log("tick") end)'
    status, body = panel("test", {"loopId": busy, "source": source})
    check(status == 200 and body["outcome"] == "done" and body["logs"] == ["up", "tick"], f"a test shows the logs, got {body}")
    check(read("dry/run") is None, "a test undoes its writes")
    check(panel("test", {"loopId": busy, "source": "x x"})[0] == 400, "a test shows syntax errors")
    check(panel("test", {"loopId": busy, "source": "anteiku.tick(function() while true do end end)"})[1]["outcome"] == "timeout", "a test is limited too")

    time.sleep(5.2)
    usage = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["loops"]
    check(usage["ticks"] > 50 and usage["errors"] > 0 and usage["micros"] > 0, f"ticks are counted, got {usage}")

    # Memory over time is what a loop costs
    start = usage["megabyteMinutes"]
    check(start > 0 and abs(usage["memoryDollars"] - start * usage["dollarsPerMegabyteMinute"]) < 1e-12, f"memory is counted, got {usage}")
    check(usage["ticks"] > 0 and usage["tickDollars"] > 0 and usage["cpuSeconds"] > 0 and usage["cpuDollars"] > 0, f"a loop pays for its ticks and its CPU, got {usage}")
    check(abs(usage["dollars"] - usage["memoryDollars"] - usage["cpuDollars"] - usage["tickDollars"]) < 1e-12, "the loop costs are memory, CPU and ticks")
    idle = make("idle", "local kept = table.create(100000, 1)\nanteiku.tick(function() return #kept end)", 1)
    panel("start", {"loopId": idle})
    time.sleep(6)
    memory = detail(idle)["stats"]["memory"]
    check(memory > 1000000, f"a loop shows what it holds, got {memory}")
    panel("stop", {"loopId": idle})
    time.sleep(0.4)
    after = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["loops"]["megabyteMinutes"]
    expected = memory / 1000000 * 6 / 60
    check(0.8 * expected < after - start < 1.3 * expected, f"a loop that does nothing still pays for its memory, expected {expected}, got {after - start}")
    time.sleep(5.5)
    later = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["loops"]["megabyteMinutes"]
    check(abs(later - after) < 1e-9, f"a stopped loop pays nothing and nothing is counted twice, got {after} and {later}")


class WireVector:
    def __init__(self, x, y, z):
        self.values = (x, y, z)


def wire_varint(number):
    out = bytearray()

    while number >= 0x80:
        out.append(number & 0x7f | 0x80)
        number >>= 7

    out.append(number)
    return bytes(out)


def wire_text(text):
    data = text.encode()
    return wire_varint(len(data)) + data


# A value in the binary format of rooms, like the SDK writes it
def wire_value(value):
    if value is None:
        return b"\x00"
    if value is True or value is False:
        return b"\x02" if value else b"\x01"
    if isinstance(value, int):
        return b"\x03" + wire_varint((value << 1) ^ (value >> 63) if value < 0 else value << 1)
    if isinstance(value, float):
        return b"\x04" + struct.pack("<d", value)
    if isinstance(value, str):
        return b"\x05" + wire_text(value)
    if isinstance(value, WireVector):
        return b"\x08" + struct.pack("<fff", *value.values)
    if isinstance(value, list):
        return b"\x06" + wire_varint(len(value)) + b"".join(wire_value(item) for item in value)
    return b"\x07" + wire_varint(len(value)) + b"".join(wire_text(key) + wire_value(item) for key, item in value.items())


def wire_read_varint(data, index):
    number, shift = 0, 0

    while True:
        part = data[index]
        index += 1
        number |= (part & 0x7f) << shift
        shift += 7

        if part < 0x80:
            return number, index


def wire_read_text(data, index):
    size, index = wire_read_varint(data, index)
    return data[index:index + size].decode(), index + size


def wire_read(data, index):
    tag = data[index]
    index += 1

    if tag <= 2:
        return [None, False, True][tag], index
    if tag == 3:
        raw, index = wire_read_varint(data, index)
        return (raw >> 1) ^ -(raw & 1), index
    if tag == 4:
        return struct.unpack("<d", data[index:index + 8])[0], index + 8
    if tag == 5:
        return wire_read_text(data, index)
    if tag == 8:
        x, y, z = struct.unpack("<fff", data[index:index + 12])
        return {"x": x, "y": y, "z": z}, index + 12

    count, index = wire_read_varint(data, index)

    if tag == 6:
        items = []

        for _ in range(count):
            item, index = wire_read(data, index)
            items.append(item)

        return items, index

    items = {}

    for _ in range(count):
        key, index = wire_read_text(data, index)
        items[key], index = wire_read(data, index)

    return items, index


def test_rooms():
    owner = new_account("room.owner@example.com")
    small = new_account("room.small@example.com")
    check(give_plan(owner, "live") == 200, "plan for room tests")
    game_id = json.loads(create_game(owner, "Room Game")[2])["game"]["id"]
    key = {"X-Anteiku-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for room tests")

    def player(email):
        session = json.loads(call("POST", "/api/players/register", {"email": email, "password": "a good password"}, extra=key)[2])
        return {**key, "Authorization": f"Bearer {session['token']}"}, session["player"]["id"]

    alice, alice_id = player("room.alice@example.com")
    bob, bob_id = player("room.bob@example.com")
    carol, carol_id = player("room.carol@example.com")

    def panel(path, body, cookie=owner, game=game_id):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game, **body}, cookie=cookie)
        return status, json.loads(text) if text else {}

    def make(name, source, **settings):
        status, body = panel("templates/create", {"name": name, "source": source, **settings})
        check(status == 201, f"create {name}, got {status} {body}")
        status, published = panel("templates/publish", {"templateId": body["id"]})
        check(status == 200, f"publish {name}, got {status} {published}")
        return body["id"]

    def listing():
        return json.loads(call("GET", f"/api/game/rooms?id={game_id}", cookie=owner)[2])

    def read(path):
        status, _, text = call("POST", "/api/realtime/get", {"path": path}, extra=key)
        return json.loads(text)["node"]["value"] if status == 200 else None

    def wait_for(condition, what, seconds=5):
        ending = time.time() + seconds

        while time.time() < ending:
            if condition():
                return

            time.sleep(0.05)

        check(False, what)

    def join(who, room):
        status, _, text = call("POST", "/api/rooms/join", {"room": room}, extra=who)
        return status, json.loads(text)

    def enter(who, room):
        status, body = join(who, room)
        check(status == 200 and body["ticket"], f"join a room, got {status} {body}")
        sock = Socket(None, ticket=body["ticket"])
        check(sock.status == 101, "the socket of a room opens")
        return sock

    def say(sock, kind, data=None):
        sock.next_id += 1
        sock.socket.sendall(sock.frame(1, json.dumps({"id": sock.next_id, "type": kind, "data": data}).encode()))

        while True:
            message = sock.read_text()

            if "event" in message:
                sock.events.append(message)
            elif message["id"] == sock.next_id:
                return message["reply"]

    def event(sock, name):
        ending = time.time() + 5

        while time.time() < ending:
            message = sock.wait_event()

            if message["event"] == name:
                return message

        check(False, f"no {name}")

    # Templates
    check(panel("templates/create", {"name": "x"}, cookie=small)[0] == 404, "the game of someone else")
    check(panel("templates/create", {"name": "bad name"})[0] == 400, "a bad name")
    check(panel("templates/create", {"name": "odd", "tickRate": 10})[0] == 400, "a rate is a power of two")
    check(panel("templates/create", {"name": "huge", "maxPlayers": 1001})[0] == 400, "players have a limit")
    check(panel("templates/create", {"name": "short", "lifetime": 5})[0] == 400, "a room lives at least ten seconds")
    draft = panel("templates/create", {"name": "draft"})[1]["id"]
    check(panel("templates/create", {"name": "draft"})[0] == 409, "a name is once")
    check(panel("open", {"template": "draft"})[1]["error"] == "template_not_published", "a draft can't open")
    check(panel("open", {"template": "nothing"})[0] == 404, "a missing template")
    check(panel("templates/save", {"templateId": draft, "source": "anteiku.on('jump', function() end)"})[0] == 200, "save a template")
    check("join, leave and message" in panel("templates/publish", {"templateId": draft})[1]["message"], "a room hears only its players")
    panel("templates/save", {"templateId": draft, "source": "anteiku.on('join', function() end)\nanteiku.on('join', function() end)"})
    check("twice" in panel("templates/publish", {"templateId": draft})[1]["message"], "one join")
    panel("templates/save", {"templateId": draft, "source": "anteiku.on('join', function() end)", "tickRate": 64, "emptyClose": 30})
    check(panel("templates/publish", {"templateId": draft})[0] == 200, "a room needs no tick")
    detail = json.loads(call("GET", f"/api/game/room-template?id={game_id}&templateId={draft}", cookie=owner)[2])["template"]
    check(detail["tickRate"] == 64 and detail["emptyClose"] == 30 and detail["liveVersion"] == 1 and len(detail["versions"]) == 1, f"the numbers are saved, got {detail}")
    check(panel("templates/delete", {"templateId": draft})[0] == 200, "delete a template")

    # A plan has its rate
    check(give_plan(small, "solo") == 200, "a small plan")
    small_game = json.loads(create_game(small, "Small Rooms")[2])["game"]["id"]
    check(panel("templates/create", {"name": "fast", "tickRate": 16}, cookie=small, game=small_game)[1]["error"] == "tick_rate_over_plan", "solo ticks at most 8")
    check(panel("templates/create", {"name": "fast", "tickRate": 8}, cookie=small, game=small_game)[0] == 201, "solo ticks at 8")

    # A room runs code with its players
    arena = make("arena", """
local scores = {}

anteiku.start(function(ctx)
  anteiku.realtime.set("room/opened", { id = anteiku.room.id, mode = anteiku.room.data.mode })
end)

anteiku.tick(function(ctx, seconds)
  anteiku.realtime.set("room/ticks", ctx.tick)
end)

anteiku.on("join", function(ctx, player)
  scores[player] = 0
  anteiku.room.broadcast({ joined = player, count = #anteiku.room.players() })
end)

anteiku.on("message", function(ctx, player, message)
  if message.kind == "score" then
    scores[player] = scores[player] + message.points
    anteiku.room.send(player, { score = scores[player] })
  elseif message.kind == "kick" then
    anteiku.room.kick(message.player)
  elseif message.kind == "end" then
    anteiku.room.close({ winner = player, score = scores[player] })
  end
end)

anteiku.on("leave", function(ctx, player)
  anteiku.realtime.set("room/left", player)
end)

anteiku.stop(function(ctx)
  anteiku.realtime.set("room/stopped", true)
end)
""", tickRate=32, maxPlayers=2)

    status, body = panel("open", {"template": "arena", "data": {"mode": "duel"}})
    check(status == 201, f"open a room from the panel, got {status} {body}")
    room = body["id"]
    wait_for(lambda: (read("room/opened") or {}).get("id") == room, "the room starts")
    check(read("room/opened")["mode"] == "duel", "the room reads its data")
    wait_for(lambda: (read("room/ticks") or 0) >= 16, "the room ticks", 3)
    opened = listing()
    check([item["id"] for item in opened["open"]] == [room] and opened["open"][0]["tickRate"] == 32 and opened["open"][0]["region"] is not None, f"the panel sees it, got {opened['open']}")
    check(opened["plan"] == {"maxTickRate": 128, "maxRooms": 1000} and opened["tickRates"] == [1, 2, 4, 8, 16, 32, 64, 128], "the plan and the rates")

    check(join(alice, "00000000-0000-0000-0000-000000000000")[0] == 404, "a room that isn't there")
    check(call("POST", "/api/rooms/join", {"room": room}, extra=key)[0] == 401, "joining needs a player")
    check(Socket(None, ticket="nothing").status == 401, "a socket needs a ticket")
    first = enter(alice, room)
    check(say(first, "message", {"kind": "score"})["status"] == 409, "hello comes first")
    check(say(first, "hello")["body"]["players"] == [alice_id], "alice is in")
    check(event(first, "room.message")["data"] == {"joined": alice_id, "count": 1}, "the room greets her")
    status, body = join(alice, room)
    check(Socket(None, ticket=body["ticket"]).status == 101 and Socket(None, ticket=body["ticket"]).status == 401, "a ticket is used once")
    second = enter(bob, room)
    say(second, "hello")
    check(event(first, "room.message")["data"] == {"joined": bob_id, "count": 2}, "everyone hears a join")
    check(join(carol, room)[1]["error"] == "room_full", "the room has a limit")
    check(say(first, "message", {"kind": "score", "points": 5})["status"] == 202, "send to the room")
    check(event(first, "room.message")["data"] == {"score": 5}, "the room answers one player")
    check(say(first, "message", "x" * 13000)["status"] == 400, "messages have a size")

    current = json.loads(call("POST", "/api/rooms/current", {}, extra=alice)[2])
    check(current["room"] is None, "a room from the panel isn't sent to anyone")

    say(first, "message", {"kind": "kick", "player": bob_id})
    event(second, "room.kicked")
    check(second.closed(), "a kicked player is out")
    wait_for(lambda: read("room/left") == bob_id, "the room hears the kick")

    say(first, "message", {"kind": "score", "points": 2})
    event(first, "room.message")
    say(first, "message", {"kind": "end"})
    closed = event(first, "room.closed")
    check(closed["reason"] == "code" and closed["result"] == {"winner": alice_id, "score": 7}, f"code ends a room with a result, got {closed}")
    check(first.closed(), "the sockets of an ended room close")
    wait_for(lambda: read("room/stopped") is True, "the room stops")
    wait_for(lambda: listing()["open"] == [], "the room is gone")
    check(listing()["recent"][0]["closeReason"] == "code", "the record says why")

    # Code opens rooms for players, they find them
    lobby = make("lobby", "anteiku.on('join', function() end)", tickRate=1, emptyClose=1, lifetime=600)
    plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "matcher", "source": """
anteiku.rpc("match", function(ctx, params)
  local room = anteiku.rooms.create("lobby", { players = { ctx.player }, lifetime = 30, data = { level = 3 } })
  anteiku.rooms.add(room, params.friend)
  return { room = room, open = #anteiku.rooms.list() }
end)

anteiku.rpc("bad", function(ctx)
  local ok, problem = pcall(anteiku.rooms.create, "nothing")
  return { ok = ok, problem = tostring(problem) }
end)
"""}, cookie=owner)[2])["id"]
    check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)[0] == 200, "publish the matcher")
    status, _, text = call("POST", "/api/plugins/call", {"name": "match", "params": {"friend": bob_id}}, extra=alice)
    check(status == 200, f"a plugin opens a room, got {status} {text}")
    matched = json.loads(text)["result"]["room"]
    current = json.loads(call("POST", "/api/rooms/current", {}, extra=bob)[2])["room"]
    check(current["id"] == matched and current["template"] == "lobby" and 25 <= current["closesIn"] <= 30, f"the friend finds the room, got {current}")
    check(json.loads(call("POST", "/api/rooms/current", {}, extra=alice)[2])["room"]["id"] == matched, "the player finds it too")
    check(join(carol, matched)[1]["error"] == "not_invited", "a room for some players")
    status, _, text = call("POST", "/api/plugins/call", {"name": "bad", "params": {}}, extra=alice)
    check("template_not_found" in text, f"code hears what went wrong, got {status} {text}")

    # Rooms end when they are empty, by the panel and by time
    lone = enter(bob, matched)
    say(lone, "hello")
    say(lone, "leave")
    wait_for(lambda: matched not in [item["id"] for item in listing()["open"]], "an empty room ends", 4)
    check(next(item for item in listing()["recent"] if item["id"] == matched)["closeReason"] == "empty", "it was empty")

    timed = panel("open", {"template": "arena", "lifetime": 10})[1]["id"]
    check(panel("open", {"template": "lobby", "lifetime": 5})[1]["error"] == "invalid_lifetime", "a lifetime has a floor")
    other = panel("open", {"template": "arena"})[1]["id"]
    watcher = enter(alice, other)
    say(watcher, "hello")
    check(panel("close", {"roomId": other})[0] == 200, "the panel ends a room")
    check(event(watcher, "room.closed")["reason"] == "panel", "the players hear it")
    check(panel("close", {"roomId": other}, cookie=small)[0] == 404, "only the owner")
    wait_for(lambda: timed not in [item["id"] for item in listing()["open"]], "a room ends on time", 13)
    check(next(item for item in listing()["recent"] if item["id"] == timed)["closeReason"] == "lifetime", "its time was up")

    # A template says how its players connect, like the settings of a module
    relay = """
anteiku.on("message", function(ctx, player, message)
  anteiku.room.send(player, { echo = message })
  if message == "end" then anteiku.room.close({ over = true }) end
end)
"""
    check(panel("templates/create", {"name": "moon", "connection": {"mode": "carrier"}})[1]["error"] == "invalid_mode", "a connection mode is known")
    check(panel("templates/create", {"name": "moon", "connection": {"mode": "udp", "encryption": "rot13"}})[1]["error"] == "invalid_encryption", "an encryption is known")
    tcp_template = make("over_tcp", relay, connection={"mode": "tcp"})
    make("over_udp", relay, connection={"mode": "udp", "delivery": "unreliable", "encryption": "aes_256_gcm"})
    saved = json.loads(call("GET", f"/api/game/room-template?id={game_id}&templateId={tcp_template}", cookie=owner)[2])["template"]["connection"]
    check(saved == {"mode": "tcp", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"}, f"the connection is saved, got {saved}")

    for template, link_class in (("over_tcp", TcpLink), ("over_udp", UdpLink)):
        room = panel("open", {"template": template})[1]["id"]
        status, body = join(carol, room)
        check(body["room"]["connection"]["mode"] == template[5:], "the join says how to connect")
        check(call("POST", "/api/rooms/link", {"ticket": body["ticket"]}, extra=key)[0] == 403, "a key of a room needs TLS too")
        status, _, text = call("POST", "/api/rooms/link", {"ticket": body["ticket"]}, extra=key, base=SECURE_BASE)
        check(status == 201, f"a ticket opens a link, got {status} {text}")
        session = json.loads(text)
        check(session["mode"] == template[5:] and session["encryption"] == ("aes_256_gcm" if template == "over_udp" else "chacha20_poly1305"), "the template picks the cipher")
        check(call("POST", "/api/rooms/link", {"ticket": body["ticket"]}, extra=key, base=SECURE_BASE)[0] == 401, "a link ticket is used once")
        link = link_class(session)
        check(link.call("message", {"data": 1})["status"] == 409, f"{template}: hello comes first")
        check(link.call("hello")["body"]["players"] == [carol_id], f"{template}: hello")
        check(link.call("message", {"data": {"x": 2}})["status"] == 202, f"{template}: send")
        check(link.wait_push() == {"event": "room.message", "data": {"echo": {"x": 2}}}, f"{template}: the room answers over the link")
        link.call("message", {"data": "end"})
        pushes = [link.wait_push(), link.wait_push()]
        check({"event": "room.closed", "reason": "code", "result": {"over": True}} in pushes, f"{template}: the end comes over the link, got {pushes}")

        # A browser has no TCP or UDP, the same room takes its WebSocket
        other_room = panel("open", {"template": template})[1]["id"]
        browser = enter(alice, other_room)
        check(say(browser, "hello")["status"] == 200, f"{template}: a browser joins with a WebSocket")
        panel("close", {"roomId": other_room})

    plain = panel("open", {"template": "arena"})[1]["id"]
    status, body = join(carol, plain)
    check(call("POST", "/api/rooms/link", {"ticket": body["ticket"]}, extra=key, base=SECURE_BASE)[1] and json.loads(call("POST", "/api/rooms/link", {"ticket": join(carol, plain)[1]["ticket"]}, extra=key, base=SECURE_BASE)[2])["error"] == "room_wants_websocket", "a WebSocket room has no link")
    panel("close", {"roomId": plain})

    # Matching puts waiting players together, the template says how many and how long they wait
    make("duel", "anteiku.on('join', function() end)", tickRate=1, matchSize=2, matchWait=1)

    def client(path, body, who):
        status, _, text = call("POST", f"/api/rooms/{path}", body, extra=who)
        return status, json.loads(text) if text else {}

    check(client("match", {"template": "nothing"}, alice)[0] == 404, "matching needs a template")
    check(client("match", {"template": "duel", "region": "Mars"}, alice)[1]["error"] == "region_not_allowed", "only the regions of the game")
    status, body = client("match", {"template": "duel"}, alice)
    check(status == 200 and body["waiting"] is True and body["region"] == client("regions", {}, alice)[1]["default"], f"a player waits, got {status} {body}")
    check(client("current", {}, alice)[1]["waiting"] is True, "it knows it waits")
    check(client("cancel", {}, alice)[1]["was"] is True and client("current", {}, alice)[1]["waiting"] is False, "it can stop waiting")
    client("match", {"template": "duel"}, alice)
    client("match", {"template": "duel"}, bob)
    wait_for(lambda: (client("current", {}, alice)[1]["room"] or {}).get("template") == "duel", "two players get a room")
    duel = client("current", {}, alice)[1]["room"]
    check(client("current", {}, bob)[1]["room"]["id"] == duel["id"] and duel["url"] == "", "the same room for both, on this server")
    check(join(carol, duel["id"])[1]["error"] == "not_invited", "a matched room is for its players")
    client("match", {"template": "duel"}, carol)
    wait_for(lambda: (client("current", {}, carol)[1]["room"] or {}).get("template") == "duel", "a lone player gets a room when the wait is over", 4)
    check(client("current", {}, carol)[1]["room"]["id"] != duel["id"], "a room of its own")

    # A template can let players open rooms, they list the ones they can join
    check(client("create", {"template": "duel"}, alice)[1]["error"] == "players_cant_open", "players open rooms only when the template says so")
    duel_template = next(item for item in listing()["templates"] if item["name"] == "duel")
    check(panel("templates/save", {"templateId": duel_template["id"], "playersOpen": True})[0] == 200, "let players open rooms")
    check(client("create", {"template": "duel", "region": "Mars"}, alice)[1]["error"] == "region_not_allowed", "a player opens rooms in the regions of the game")
    status, body = client("create", {"template": "duel", "data": {"map": "docks"}}, alice)
    check(status == 201 and body["room"]["template"] == "duel", f"a player opens a room, got {status} {body}")
    opened = body["room"]["id"]
    check(opened in [room["id"] for room in client("list", {"template": "duel"}, bob)[1]["rooms"]], "others find it")
    check(duel["id"] not in [room["id"] for room in client("list", {"template": "duel"}, carol)[1]["rooms"]], "a room for others isn't listed")
    check(client("list", {"region": "Mars"}, bob)[1]["rooms"] == [], "rooms of a region")

    # The regions of the game, one server here
    regions = json.loads(call("GET", f"/api/game/rooms/regions?id={game_id}", cookie=owner)[2])
    check(regions["selected"] == [] and regions["active"] == [regions["home"]] and regions["max"] == 10, f"rooms stay in the region of the game, got {regions}")
    check(panel("regions", {"regions": ["Mars"]})[1]["error"] == "unknown_region", "a region of the network")
    check(panel("regions", {"regions": [regions["home"]]})[1]["active"] == [regions["home"]], "pick a region")
    check(panel("open", {"template": "duel", "region": "Mars"})[1]["error"] == "region_not_allowed", "the panel opens rooms in them too")

    # A fast room has a thread of its own and the last second of hit shapes, a shot looks back to where the target was
    make("range", """
local start = 0
local ticks = 0
local counted = 0
local speed = 20

local function x_at(at)
  return (at - start) * speed
end

anteiku.start(function(ctx)
  start = anteiku.room.time()
end)

anteiku.tick(function(ctx, seconds)
  ticks += 1
  local x = x_at(anteiku.room.time())
  anteiku.history.record("target", {
    body = { capsule = { vector.create(x, 0, 10), vector.create(x, 1.2, 10) }, radius = 0.4 },
    head = { sphere = vector.create(x, 1.7, 10), radius = 0.25 },
  })
  anteiku.history.record("wall", { side = { box = vector.create(0, 0, 40), size = vector.create(400, 10, 1) } })
end)

anteiku.on("message", function(ctx, player, message)
  if message.kind == "count" then
    counted = ticks
    anteiku.room.send(player, { counted = true })
  elseif message.kind == "rate" then
    anteiku.room.send(player, { ticks = ticks - counted })
  elseif message.kind == "shoot" then
    local now = anteiku.room.time()
    local at = now - message.back
    local aim = vector.create(x_at(at), message.height, 10)
    local options = message.player and { player = player } or nil
    local hit = anteiku.history.raycast(at, vector.create(aim.x, aim.y, 0), vector.create(0, 0, 1), 100, options)
    local past = anteiku.history.at(at, "target")
    anteiku.room.send(player, {
      hit = hit and hit.id, part = hit and hit.part, distance = hit and hit.distance, rewound = hit and (now - hit.at),
      pastX = past and past.body.capsule[1].x, aimX = aim.x,
      near = #anteiku.history.overlap(at, aim, 0.1, { ignore = "wall" }),
      kept = anteiku.history.newest() - anteiku.history.oldest(),
      ping = anteiku.room.ping(player),
    })
  end
end)
""", tickRate=128)

    status, body = panel("open", {"template": "range"})
    check(status == 201, f"open a fast room, got {status} {body}")
    fast_room = body["id"]
    shooter = enter(alice, fast_room)
    check(say(shooter, "hello")["status"] == 200, "the shooter is in")

    def ask(message):
        say(shooter, "message", message)
        return event(shooter, "room.message")["data"]

    # The room pings, an answer gives the player a ping in the room
    ping = event(shooter, "room.ping")
    check(isinstance(ping["time"], float) and abs(ping["time"] - time.time()) < 5 and ping["rtt"] is None, f"a ping carries the clock of the room, got {ping}")
    check(say(shooter, "pong", {"time": ping["time"] + 1})["status"] == 200, "a pong for a ping that wasn't sent is ignored")
    check(say(shooter, "pong", {"time": ping["time"]})["status"] == 200, "answer the ping")
    second = event(shooter, "room.ping")
    check(second["rtt"] is not None and 0 <= second["rtt"] < 1, f"the next ping knows the ping, got {second}")

    check(ask({"kind": "count"})["counted"], "start counting ticks")
    time.sleep(1)
    rate = ask({"kind": "rate"})["ticks"]
    check(110 <= rate <= 140, f"a room of 128 Hz keeps its rate on its own thread, got {rate} ticks in a second")

    shot = ask({"kind": "shoot", "back": 0.3, "height": 0.6})
    check(shot["hit"] == "target" and shot["part"] == "body" and abs(shot["distance"] - 9.6) < 0.05, f"a shot hits where the target was 0.3 seconds ago, got {shot}")
    check(abs(shot["pastX"] - shot["aimX"]) < 0.3 and shot["near"] == 1 and shot["kept"] >= 0.9, f"the history knows where it was, got {shot}")
    check(ask({"kind": "shoot", "back": 0.3, "height": 1.7})["part"] == "head", "the head is a part of its own")
    check(ask({"kind": "shoot", "back": 0.3, "height": 3})["hit"] == "wall", "above the target the wall is hit")
    check(ask({"kind": "shoot", "back": 0, "height": 0.6})["hit"] == "target", "a shot of now hits now")
    held = ask({"kind": "shoot", "back": 0.9, "height": 0.6, "player": True})
    check(held["hit"] == "wall" and held["rewound"] < 0.4 and held["ping"] is not None, f"a player can't look back further than its ping allows, got {held}")
    shooter.socket.close()
    check(panel("close", {"roomId": fast_room})[0] == 200, "the fast room ends and its thread with it")

    # The state of a room goes to its players, each one gets only what changed, in JSON or in the binary format
    make("board", """
anteiku.on("join", function(ctx, player)
  anteiku.room.state.set("players/" .. player, { hp = 100, at = vector.create(1, 2, 3) })
end)

anteiku.on("message", function(ctx, player, message)
  local key = "players/" .. player
  if message.kind == "hit" then
    local me = anteiku.room.state.get(key)
    me.hp -= message.damage
    anteiku.room.state.set(key, me)
  elseif message.kind == "echo" then
    anteiku.room.send(player, { got = message.value, keys = anteiku.room.state.keys("players/"), at = anteiku.room.state.get(key).at.y })
  end
end)

anteiku.tick(function(ctx, seconds)
  anteiku.room.state.set("round", 1)
end)
""", tickRate=16)

    status, body = panel("open", {"template": "board"})
    check(status == 201, f"open a room with state, got {status} {body}")
    board = body["id"]
    viewer = enter(alice, board)
    check(say(viewer, "hello")["status"] == 200, "a player of JSON is in")
    first = event(viewer, "room.state")
    check(first["full"] and first["set"][f"players/{alice_id}"] == {"hp": 100, "at": {"x": 1, "y": 2, "z": 3}} and first["set"]["round"] == 1, f"the whole state comes first, got {first}")
    say(viewer, "message", {"kind": "hit", "damage": 30})
    change = event(viewer, "room.state")
    check(not change["full"] and change["set"] == {f"players/{alice_id}": {"hp": 70, "at": {"x": 1, "y": 2, "z": 3}}} and change["seq"] > first["seq"], f"then only what changed, got {change}")

    binary = enter(bob, board)
    calls = iter(range(1, 1000))

    def packet(kind, *parts):
        return bytes([kind]) + b"".join(parts)

    def call_binary(kind, data=None):
        number = next(calls)
        binary.socket.sendall(binary.frame(2, packet(0x81, wire_varint(number), wire_text(kind), wire_value(data))))

        while True:
            opcode, payload = binary.read_frame()

            if opcode == 2 and payload[0] == 0x91:
                index, (got, status, reply) = 1, (None, None, None)
                got, index = wire_read_varint(payload, index)
                status, index = wire_read_varint(payload, index)
                reply, index = wire_read(payload, index)

                if got == number:
                    return status, reply
            elif opcode == 2:
                binary.events.append(payload)

    def next_binary(kind):
        ending = time.time() + 5

        while time.time() < ending:
            payload = binary.events.pop(0) if binary.events else binary.read_frame()[1]

            if payload and payload[0] == kind:
                return payload

        check(False, f"no binary packet {kind:#x}")

    names = {}

    def read_state(payload):
        index = 1
        seq, index = wire_read_varint(payload, index)
        full = payload[index]
        index += 9
        count, index = wire_read_varint(payload, index)
        defined = []

        for _ in range(count):
            number, index = wire_read_varint(payload, index)
            name, index = wire_read_text(payload, index)
            names[number] = name
            defined.append(name)

        count, index = wire_read_varint(payload, index)
        changes = {}

        for _ in range(count):
            number, index = wire_read_varint(payload, index)
            changes[names[number]], index = wire_read(payload, index)

        count, index = wire_read_varint(payload, index)
        check(index + count <= len(payload), "a state packet is whole")
        return seq, full, defined, changes

    status, reply = call_binary("hello")
    check(status == 200 and sorted(reply["players"]) == sorted([alice_id, bob_id]), f"a binary player says hello, got {status} {reply}")
    seq, full, defined, changes = read_state(next_binary(0x93))
    check(full == 1 and changes[f"players/{bob_id}"] == {"hp": 100, "at": {"x": 1, "y": 2, "z": 3}} and changes[f"players/{alice_id}"]["hp"] == 70 and changes["round"] == 1,
          f"the binary player gets the whole state with names, got {changes}")
    binary.socket.sendall(binary.frame(2, packet(0x82, wire_value({"kind": "hit", "damage": 5}))))
    seq, full, defined, changes = read_state(next_binary(0x93))
    check(full == 0 and defined == [] and changes == {f"players/{bob_id}": {"hp": 95, "at": {"x": 1, "y": 2, "z": 3}}}, f"an input without a reply, then only the change by number, got {defined} {changes}")
    binary.socket.sendall(binary.frame(2, packet(0x83, wire_varint(seq))))

    call_binary("message", {"kind": "echo", "value": WireVector(4, 5, 6)})
    echoed = next_binary(0x92)
    name, index = wire_read_text(echoed, 1)
    data, _ = wire_read(echoed, index)
    check(name == "room.message" and data["got"] == {"x": 4, "y": 5, "z": 6} and data["at"] == 2 and sorted(data["keys"]) == sorted([f"players/{alice_id}", f"players/{bob_id}"]),
          f"a vector travels both ways, got {name} {data}")

    ping = next_binary(0x94)
    sent = struct.unpack("<d", ping[1:9])[0]
    check(abs(sent - time.time()) < 5, "a binary ping has the clock of the room")
    binary.socket.sendall(binary.frame(2, packet(0x84, struct.pack("<d", sent))))
    rtt = struct.unpack("<d", next_binary(0x94)[9:17])[0]
    check(0 <= rtt < 1, f"a binary pong gives a ping, got {rtt}")
    viewer.socket.close()
    binary.socket.close()

    # The Web SDK in the same room, it needs Node and a built SDK
    script = os.path.join(os.path.dirname(os.path.abspath(__file__)), "sdk_room.mjs")
    built = os.path.join(os.path.dirname(script), "..", "..", "SDKs", "web", "dist", "index.js")

    if shutil.which("node") and os.path.exists(built):
        board_source = json.loads(call("GET", f"/api/game/room-template?id={game_id}&templateId={next(item['id'] for item in listing()['templates'] if item['name'] == 'board')}", cookie=owner)[2])["template"]["source"]
        make("board_tcp", board_source, tickRate=16, connection={"mode": "tcp"})
        over_tcp = panel("open", {"template": "board_tcp"})[1]["id"]

        # The keys of TCP come over TLS, the certificate of the test is made for this run only
        for room_id, base, format in ((board, BASE, "binary"), (board, BASE, "json"), (over_tcp, SECURE_BASE, "binary")):
            run = subprocess.run(["node", script, base, key["X-Anteiku-Key"], "room.carol@example.com", room_id, format], capture_output=True, text=True, timeout=30,
                                 env={**os.environ, "NODE_TLS_REJECT_UNAUTHORIZED": "0"})
            check(run.returncode == 0, f"the SDK plays in {format}, got {run.stderr[-500:]}")
            seen = json.loads(run.stdout.strip().splitlines()[-1])
            check(seen["protocol"] == ("tcp" if room_id == over_tcp else "websocket"), f"the SDK takes the connection of the template, got {seen['protocol']}")
            check(seen["format"] == format and seen["first"]["hp"] == 100 and seen["first"]["at"] == {"x": 1, "y": 2, "z": 3} and seen["hit"]["hp"] == 90, f"the SDK keeps the state in {format}, got {seen}")
            check(seen["echo"]["got"] == {"x": 7, "y": 8, "z": 9} and seen["round"] == 1 and 0 <= seen["ping"] < 1 and abs(seen["clock"]) < 1, f"the SDK talks to the room in {format}, got {seen}")

        check(panel("close", {"roomId": over_tcp})[0] == 200, "close the room over TCP")
    else:
        print("skipped the SDK in a room: no node or no SDKs/web/dist")

    check(panel("close", {"roomId": board})[0] == 200, "close the room with state")

    check(any(line["template"] == "arena" for line in listing()["logs"]), "rooms keep logs")
    usage = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])
    check(usage is not None, "usage still reads")


def test_webtransport():
    try:
        import asyncio
        from aioquic.asyncio import connect
        from aioquic.asyncio.protocol import QuicConnectionProtocol
        from aioquic.h3.connection import H3_ALPN, H3Connection
        from aioquic.h3.events import DatagramReceived, HeadersReceived, WebTransportStreamDataReceived
        from aioquic.quic.configuration import QuicConfiguration
        from aioquic.quic.events import ConnectionTerminated
    except ImportError:
        print("skipped WebTransport: no aioquic")
        return

    owner = new_account("wt.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for WebTransport")
    game_id = json.loads(create_game(owner, "Browser Rooms")[2])["game"]["id"]
    key = {"X-Anteiku-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for WebTransport")
    session = json.loads(call("POST", "/api/players/register", {"email": "wt.player@example.com", "password": "a good password"}, extra=key)[2])
    player = {**key, "Authorization": f"Bearer {session['token']}"}
    player_id = session["player"]["id"]

    def panel(path, body):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    status, created = panel("templates/create", {"name": "browser", "tickRate": 16, "connection": {"mode": "webtransport"}, "source": """
anteiku.on("join", function(ctx, player)
  anteiku.room.state.set("players/" .. player, { hp = 100 })
end)

anteiku.on("message", function(ctx, player, message)
  local me = anteiku.room.state.get("players/" .. player)
  me.hp -= message.damage
  anteiku.room.state.set("players/" .. player, me)
end)
"""})
    check(status == 201, f"a template of WebTransport, got {status} {created}")
    check(panel("templates/publish", {"templateId": created["id"]})[0] == 200, "publish it")
    room = panel("open", {"template": "browser"})[1]["id"]

    def join():
        status, _, text = call("POST", "/api/rooms/join", {"room": room}, extra=player)
        check(status == 200, f"join for WebTransport, got {status} {text}")
        return json.loads(text)

    entry = join()
    check(entry["room"]["connection"]["mode"] == "webtransport" and entry["webtransport"]["port"] == TLS_PORT, f"the join tells where WebTransport is, got {entry}")
    check(re.fullmatch(r"[0-9a-f]{64}", entry["webtransport"]["certificateHash"] or ""), "a certificate a browser can pin gives its hash")

    class Client(QuicConnectionProtocol):
        def __init__(self, *args, **kwargs):
            super().__init__(*args, **kwargs)
            self.h3 = H3Connection(self._quic, enable_webtransport=True)
            self.status = asyncio.get_event_loop().create_future()
            self.stream_bytes = b""
            self.datagrams = asyncio.Queue()
            self.packets = asyncio.Queue()
            self.closed = asyncio.get_event_loop().create_future()

        def quic_event_received(self, event):
            if isinstance(event, ConnectionTerminated) and not self.closed.done():
                self.closed.set_result(True)

            for item in self.h3.handle_event(event):
                if isinstance(item, HeadersReceived) and not self.status.done():
                    self.status.set_result(dict(item.headers).get(b":status"))
                elif isinstance(item, WebTransportStreamDataReceived):
                    self.stream_bytes += item.data

                    while True:
                        try:
                            size, index = wire_quic_varint(self.stream_bytes, 0)
                        except IndexError:
                            break

                        if len(self.stream_bytes) < index + size:
                            break

                        self.packets.put_nowait(self.stream_bytes[index:index + size])
                        self.stream_bytes = self.stream_bytes[index + size:]
                elif isinstance(item, DatagramReceived):
                    self.datagrams.put_nowait(item.data)

        def open_session(self, ticket):
            self.session = self._quic.get_next_available_stream_id()
            self.h3.send_headers(self.session, [(b":method", b"CONNECT"), (b":protocol", b"webtransport"), (b":scheme", b"https"),
                                                (b":authority", f"127.0.0.1:{TLS_PORT}".encode()), (b":path", f"/api/rooms/webtransport?ticket={ticket}".encode())])
            self.transmit()

        def send_stream(self, packet):
            if not hasattr(self, "stream"):
                self.stream = self.h3.create_webtransport_stream(self.session)

            self._quic.send_stream_data(self.stream, wire_quic_varint_bytes(len(packet)) + packet)
            self.transmit()

        def send_datagram(self, packet):
            self.h3.send_datagram(self.session, packet)
            self.transmit()

    async def play():
        configuration = QuicConfiguration(is_client=True, alpn_protocols=H3_ALPN, verify_mode=ssl.CERT_NONE, max_datagram_frame_size=65536)

        async with connect("127.0.0.1", TLS_PORT, configuration=configuration, create_protocol=Client) as stranger:
            stranger.open_session("nothing")
            check(await asyncio.wait_for(stranger.status, 5) == b"401", "a session needs a ticket")

        async with connect("127.0.0.1", TLS_PORT, configuration=configuration, create_protocol=Client) as client:
            client.open_session(entry["ticket"])
            check(await asyncio.wait_for(client.status, 5) == b"200", "a session opens with the ticket of the join")

            client.send_stream(bytes([0x81]) + wire_varint(1) + wire_text("hello") + wire_value(None))
            reply = await asyncio.wait_for(client.packets.get(), 5)
            number, index = wire_read_varint(reply, 1)
            status, index = wire_read_varint(reply, index)
            body, _ = wire_read(reply, index)
            check(reply[0] == 0x91 and number == 1 and status == 200 and body["players"] == [player_id], f"hello goes on the stream, got {reply[:40]}")

            async def next_datagram(kind):
                while True:
                    packet = await asyncio.wait_for(client.datagrams.get(), 5)

                    if packet[0] == kind:
                        return packet

            def read_state(packet):
                index = 1
                seq, index = wire_read_varint(packet, index)
                full = packet[index]
                index += 9
                count, index = wire_read_varint(packet, index)
                names = {}

                for _ in range(count):
                    number, index = wire_read_varint(packet, index)
                    names[number], index = wire_read_text(packet, index)

                count, index = wire_read_varint(packet, index)
                changes = {}

                for _ in range(count):
                    number, index = wire_read_varint(packet, index)
                    changes[names.get(number, number)], index = wire_read(packet, index)

                return seq, full, names, changes

            seq, full, names, changes = read_state(await next_datagram(0x93))
            check(full == 1 and changes == {f"players/{player_id}": {"hp": 100}}, f"the state comes as a datagram, got {changes}")

            # Without an ack the next state still names the key, a datagram may have been lost
            client.send_datagram(bytes([0x82]) + wire_value({"damage": 10}))
            seq, full, names, changes = read_state(await next_datagram(0x93))
            check(changes == {f"players/{player_id}": {"hp": 90}} and names, f"an input as a datagram, the change comes with its key again, got {names} {changes}")

            client.send_datagram(bytes([0x83]) + wire_varint(seq))
            await asyncio.sleep(0.3)
            client.send_datagram(bytes([0x82]) + wire_value({"damage": 5}))
            seq, full, names, changes = read_state(await next_datagram(0x93))
            check(not names and list(changes.values()) == [{"hp": 85}], f"after the ack only the number of the key, got {names} {changes}")

            ping = await next_datagram(0x94)
            client.send_datagram(bytes([0x84]) + ping[1:9])
            rtt = struct.unpack("<d", (await next_datagram(0x94))[9:17])[0]
            check(0 <= rtt < 1, f"a ping over datagrams, got {rtt}")

            check(panel("close", {"roomId": room})[0] == 200, "close the room of the session")
            ending = await asyncio.wait_for(client.packets.get(), 5)
            name, index = wire_read_text(ending, 1)
            check(ending[0] == 0x92 and name == "room.closed", f"the player hears the end on the stream, got {ending[:30]}")
            await asyncio.wait_for(client.closed, 5)

        # The modules take WebTransport too: the key in the address and the same JSON calls as on the WebSocket
        def module_session(client, key_value):
            client.session = client._quic.get_next_available_stream_id()
            client.h3.send_headers(client.session, [(b":method", b"CONNECT"), (b":protocol", b"webtransport"), (b":scheme", b"https"),
                                                    (b":authority", f"127.0.0.1:{TLS_PORT}".encode()),
                                                    (b":path", f"/api/webtransport?key={key_value}&module=realtime".encode())])
            client.transmit()

        async with connect("127.0.0.1", TLS_PORT, configuration=configuration, create_protocol=Client) as stranger:
            module_session(stranger, "wrong")
            check(await asyncio.wait_for(stranger.status, 5) == b"401", "the modules need the key of the game")

        async with connect("127.0.0.1", TLS_PORT, configuration=configuration, create_protocol=Client) as client:
            module_session(client, key["X-Anteiku-Key"])
            check(await asyncio.wait_for(client.status, 5) == b"200", "a session for the modules")

            for number in (1, 2):
                client.send_stream(json.dumps({"id": number, "method": "realtime.get", "params": {"path": "nothing/here"}}).encode())

            answers = [json.loads(await asyncio.wait_for(client.packets.get(), 5)) for _ in range(2)]
            check([answer["id"] for answer in answers] == [1, 2] and all(answer["reply"]["body"].get("error") == "path_not_found" for answer in answers),
                  f"calls of the modules go one after another and come back in order, got {answers}")
            check("protocol" not in answers[0]["reply"], f"WebTransport is the connection the module asked for, got {answers[0]}")

    check(call("POST", "/api/game/module", {"gameId": game_id, "module": "realtime", "mode": "webtransport", "delivery": "reliable", "encryption": "chacha20_poly1305",
                                            "keyExchange": "tls"}, cookie=owner)[0] == 200, "a module asks for WebTransport")
    asyncio.run(play())

    # A real browser with the Web SDK, it needs Chromium in ANTEIKU_E2E_CHROMIUM and playwright-core in NODE_PATH
    chrome = os.environ.get("ANTEIKU_E2E_CHROMIUM")
    script = os.path.join(os.path.dirname(os.path.abspath(__file__)), "webtransport_browser.cjs")

    if not chrome or not shutil.which("node"):
        print("skipped WebTransport in a browser: no ANTEIKU_E2E_CHROMIUM")
        return

    browser_room = panel("open", {"template": "browser"})[1]["id"]
    run = subprocess.run(["node", script, chrome, BASE, key["X-Anteiku-Key"], "wt.player@example.com", browser_room], capture_output=True, text=True, timeout=60)
    check(run.returncode == 0, f"the browser joins over WebTransport, got {run.stderr[-800:]}")
    seen = json.loads(run.stdout.strip().splitlines()[-1])
    check(seen["protocol"] == "webtransport" and seen["first"] == {"hp": 100} and seen["hit"] == {"hp": 90}, f"the browser keeps the state over WebTransport, got {seen}")
    check(0 <= seen["ping"] < 1 and abs(seen["clock"]) < 1, f"the browser knows the clock of the room, got {seen}")
    check(seen["modules"] == "webtransport" and seen["node"] is None, f"the modules of the browser move to WebTransport, got {seen}")
    check(panel("close", {"roomId": browser_room})[0] == 200, "close the room of the browser")


def wire_quic_varint(data, index):
    size = 1 << (data[index] >> 6)
    value = data[index] & 0x3f

    for offset in range(1, size):
        value = value << 8 | data[index + offset]

    return value, index + size


def wire_quic_varint_bytes(value):
    if value < 0x40:
        return bytes([value])
    if value < 0x4000:
        return bytes([0x40 | value >> 8, value & 0xff])

    return (0x80000000 | value).to_bytes(4, "big")


def test_physics():
    owner = new_account("physics.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for physics tests")
    game_id = json.loads(create_game(owner, "Physics Game")[2])["game"]["id"]
    key = {"X-Anteiku-Key": game_detail(owner, game_id)["apiKey"]}

    def install(kind, name, source, extra=None):
        status, _, text = call("POST", f"/api/game/{kind}/create", {"gameId": game_id, "name": name, "source": source, **(extra or {})}, cookie=owner)
        check(status == 201, f"create {name}, got {status} {text}")
        item = json.loads(text)["id"]
        field = "pluginId" if kind == "plugins" else "loopId"
        status, _, text = call("POST", f"/api/game/{kind}/publish", {"gameId": game_id, field: item}, cookie=owner)
        check(status == 200, f"publish {name}, got {status} {text}")
        return item

    def rpc(name):
        status, _, text = call("POST", "/api/plugins/call", {"name": name, "params": {}}, extra=key)
        return status, json.loads(text) if text else {}

    # A plugin simulates a few seconds at once and answers
    install("plugins", "drop", """
local function round(n) return math.floor(n * 100 + 0.5) / 100 end

anteiku.rpc("drop", function()
  local world = anteiku.physics.world({ maxBodies = 16 })
  local ground = world:addBox({ size = vector.create(20, 1, 20), position = vector.create(0, -0.5, 0), motion = "static" })
  local ball = world:addSphere({ radius = 0.5, position = { x = 0, y = 5, z = 0 }, mass = 2 })
  local gate = world:addBox({ size = { 4, 0.2, 4 }, position = { 0, 2, 0 }, motion = "static", sensor = true })
  local touched = {}

  for _ = 1, 120 do
    world:step(1 / 60)

    for _, pair in world:contacts() do
      local other = if pair.a == ball then pair.b else pair.a
      touched[if other == ground then "ground" elseif other == gate then "gate" else "other"] = true
    end
  end

  local hit = world:raycast(vector.create(0, 10, 3), vector.create(0, -10, 3))
  local found = world:body(ball:id())

  ball:remove()

  return {
    resting = round(hit.point.y),
    normal = round(hit.normal.y),
    hitGround = hit.body == ground,
    touched = touched,
    count = world:bodyCount(),
    removed = not ball:valid(),
    same = found == ball,
    name = tostring(ground):sub(1, 5),
  }
end, { public = true })

anteiku.rpc("fall", function()
  local world = anteiku.physics.world()
  local ground = world:addBox({ size = vector.create(20, 1, 20), position = vector.create(0, -0.5, 0), motion = "static" })
  local ball = world:addSphere({ radius = 0.5, position = vector.create(0, 5, 0) })

  for _ = 1, 180 do
    world:step(1 / 60)
  end

  return { y = math.floor(ball:position().y * 100 + 0.5) / 100, moving = ball:active() }
end, { public = true })

anteiku.rpc("mistakes", function()
  local world = anteiku.physics.world({ maxBodies = 1 })
  local results = {}
  local function try(name, f) local ok, message = pcall(f) results[name] = if ok then "ok" else tostring(message) end

  try("motion", function() world:addBox({ motion = "flying" }) end)
  try("size", function() world:addBox({ size = vector.create(0, 1, 1) }) end)
  try("far", function() world:addSphere({ position = vector.create(1e9, 0, 0) }) end)
  local only = world:addSphere({ radius = 1 })
  try("full", function() world:addSphere({ radius = 1 }) end)
  only:remove()
  try("removed", function() return only:position() end)
  try("move", function() world:addSphere({ radius = 1 }):moveTo(vector.create(1, 0, 0), 0.1) end)
  try("metatable", function() return getmetatable(world) end)
  try("change", function() world.step = nil end)
  try("worlds", function() for _ = 1, 4 do anteiku.physics.world() end end)
  return results
end, { public = true })
""")

    status, body = rpc("fall")
    # Jolt lets bodies sink a little into each other, two centimeters at most
    check(status == 200 and 0.46 <= body["result"]["y"] <= 0.51 and body["result"]["moving"] is False, f"a ball falls and sleeps on the ground, got {status} {body}")
    status, body = rpc("drop")
    result = body.get("result", {})
    check(status == 200 and result.get("resting") == 0 and result.get("normal") == 1 and result.get("hitGround") is True, f"a ray finds the ground, got {status} {body}")
    check(result.get("touched") == {"ground": True, "gate": True}, f"contacts say what touched, a sensor too, got {result.get('touched')}")
    check(result.get("count") == 2 and result.get("removed") is True and result.get("same") is True and result.get("name") == "body ", f"bodies by id, equal and removed, got {result}")

    status, body = rpc("mistakes")
    mistakes = body.get("result", {})
    check(status == 200, f"mistakes are errors the code can catch, got {status} {body}")
    check("motion is" in mistakes.get("motion", ""), f"an unknown motion, got {mistakes}")
    check("size must be" in mistakes.get("size", "") and "position must be" in mistakes.get("far", ""), f"sizes and places have limits, got {mistakes}")
    check("world is full" in mistakes.get("full", "") and "was removed" in mistakes.get("removed", ""), f"a full world and a removed body, got {mistakes}")
    check("only a kinematic" in mistakes.get("move", "") and mistakes.get("metatable") == "ok", f"moveTo needs a kinematic body, got {mistakes}")
    check("attempt to index World" in mistakes.get("change", "") and "at most 4 worlds" in mistakes.get("worlds", ""), f"the code can't change the world or make too many, got {mistakes}")

    # Box2D for 2D games, the same shape of API
    install("plugins", "flat", """
local function round(n) return math.floor(n * 100 + 0.5) / 100 end

anteiku.rpc("flat", function()
  local world = anteiku.physics2d.world({ maxBodies = 16 })
  local ground = world:addBox({ size = vector.create(20, 1, 0), position = vector.create(0, -0.5, 0), motion = "static" })
  local ball = world:addCircle({ radius = 0.5, position = { x = 0, y = 5 }, mass = 2 })
  local gate = world:addBox({ size = { 4, 0.2 }, position = { 0, 2 }, motion = "static", sensor = true })
  local touched = {}

  for _ = 1, 240 do
    world:step(1 / 60)

    for _, pair in world:contacts() do
      local other = if pair.a == ball then pair.b else pair.a
      touched[if other == ground then "ground" elseif other == gate then "gate" else "other"] = true
    end
  end

  local hit = world:raycast(vector.create(3, 10, 0), vector.create(3, -10, 0))
  local found = world:body(ball:id())
  local y = round(ball:position().y)
  local resting = not ball:active()

  ball:remove()

  return { y = y, resting = resting, top = round(hit.point.y), normal = round(hit.normal.y), hitGround = hit.body == ground, touched = touched,
           same = found == ball, removed = not ball:valid(), count = world:bodyCount(), gone = world:body(12345) == nil, name = tostring(ground):sub(1, 7) }
end, { public = true })

anteiku.rpc("flatMistakes", function()
  local world = anteiku.physics2d.world({ maxBodies = 1 })
  local results = {}
  local function try(name, f) local ok, message = pcall(f) results[name] = if ok then "ok" else tostring(message) end

  try("motion", function() world:addBox({ motion = "flying" }) end)
  try("size", function() world:addBox({ size = { 0, 1 } }) end)
  local only = world:addCircle({ radius = 1, motion = "kinematic" })
  try("full", function() world:addCircle({ radius = 1 }) end)
  try("move", function() only:moveTo(vector.create(1, 0, 0), 0.1) end)
  only:remove()
  try("removed", function() return only:position() end)
  try("worlds", function() anteiku.physics.world() for _ = 1, 3 do anteiku.physics2d.world() end end)
  return results
end, { public = true })
""")
    status, body = rpc("flat")
    flat = body.get("result", {})
    check(status == 200 and 0.48 <= flat.get("y", 0) <= 0.51 and flat.get("resting") is True, f"a 2D ball falls and sleeps on the ground, got {status} {body}")
    check(flat.get("top") == 0 and flat.get("normal") == 1 and flat.get("hitGround") is True, f"a 2D ray finds the ground, got {flat}")
    check(flat.get("touched") == {"ground": True, "gate": True}, f"2D contacts and a 2D sensor, got {flat}")
    check(flat.get("same") is True and flat.get("removed") is True and flat.get("count") == 2 and flat.get("gone") is True and flat.get("name") == "body2d ", f"2D bodies by id, got {flat}")

    status, body = rpc("flatMistakes")
    mistakes = body.get("result", {})
    check(status == 200 and "motion is" in mistakes.get("motion", "") and "size must be" in mistakes.get("size", ""), f"2D mistakes are errors, got {status} {body}")
    check("world is full" in mistakes.get("full", "") and mistakes.get("move") == "ok" and "was removed" in mistakes.get("removed", ""), f"a full 2D world, a kinematic move, a removed body, got {mistakes}")
    check("at most 4 worlds" in mistakes.get("worlds", ""), f"2D and 3D worlds share the limit, got {mistakes}")

    # A loop keeps its world between ticks, and its memory counts
    loop = install("loops", "falling", """
local world = anteiku.physics.world()
world:addBox({ size = vector.create(20, 1, 20), position = vector.create(0, -0.5, 0), motion = "static" })
local ball = world:addSphere({ radius = 0.5, position = vector.create(0, 5, 0) })

anteiku.tick(function(ctx, seconds)
  world:step(seconds)
  anteiku.realtime.set("physics/y", math.floor(ball:position().y * 100 + 0.5) / 100)
end)
""", {"tickRate": 30})
    check(call("POST", "/api/game/loops/start", {"gameId": game_id, "loopId": loop}, cookie=owner)[0] == 200, "start the physics loop")

    def height():
        status, _, text = call("POST", "/api/realtime/get", {"path": "physics/y"}, extra=key)
        return json.loads(text)["node"]["value"] if status == 200 else None

    seen = []

    for _ in range(80):
        seen.append(height())

        if seen[-1] is not None and seen[-1] < 0.52:
            break

        time.sleep(0.1)

    falling = [value for value in seen if value is not None]
    check(falling and 0.46 <= falling[-1] < 0.52 and any(value > 1 for value in falling), f"the ball falls in the loop and lands, got {falling}")
    usage = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])
    check(usage["live"]["loopMemory"] > 100_000, f"the world counts as memory of the loop, got {usage['live']}")

    # A loop that keeps running is billed until the end of the month
    bill = usage["bill"]
    held = usage["live"]["loopMemory"] / 1_000_000
    check(bill["estimate"]["loops"] >= held * 60 * 0.00005 and bill["estimatedDollars"] >= bill["estimate"]["loops"] * 0.99, f"the estimate counts the running loop, got {bill}")
    check(usage["live"]["cpuPercent"] > 0, f"the CPU of the game counts its loop, got {usage['live']}")
    check(call("POST", "/api/game/loops/stop", {"gameId": game_id, "loopId": loop}, cookie=owner)[0] == 200, "stop the physics loop")

    # Every kind of work counts for the CPU of the game, a plugin that clients call too
    def cpu():
        return json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["live"]["cpuPercent"]

    time.sleep(2.2)
    check(cpu() == 0, "a quiet game uses no CPU")

    for _ in range(6):
        rpc("fall")

    check(cpu() > 0, "a plugin that a client calls counts for the CPU of its game")


def test_exclusive_connections():
    owner = new_account("only.owner@example.com")
    stranger = new_account("only.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for connection tests")
    game_id = json.loads(create_game(owner, "Only Game")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    key = {"X-Anteiku-Key": game_key}
    check(game_detail(owner, game_id)["sdks"] == ["web"] and game_detail(owner, game_id)["modules"]["data"]["exclusive"] is False, "a game starts with the Web SDK and open connections")

    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for connection tests")
    session = json.loads(call("POST", "/api/players/register", {"email": "only@example.com", "password": "a good password"}, extra=key)[2])
    token = session["token"]
    player = {**key, "Authorization": f"Bearer {token}"}

    def module(name, mode, exclusive, delivery="reliable"):
        body = {"gameId": game_id, "module": name, "mode": mode, "delivery": delivery, "encryption": "chacha20_poly1305", "keyExchange": "tls", "exclusive": exclusive}
        return call("POST", "/api/game/module", body, cookie=owner)[0]

    def sdks(chosen, cookie=owner):
        return call("POST", "/api/game/sdks", {"gameId": game_id, "sdks": chosen}, cookie=cookie)[0]

    check(sdks(["unity"]) == 400 and sdks(["web", 3]) == 400 and sdks("web") == 400, "only known SDKs")
    check(sdks([], stranger) == 404, "the SDKs of someone else")
    check(call("POST", "/api/game/module", {"gameId": game_id, "module": "data", "mode": "udp", "delivery": "reliable_unordered", "encryption": "chacha20_poly1305", "keyExchange": "tls", "exclusive": "yes"}, cookie=owner)[0] == 400, "exclusive is a switch")

    # Without the switch every connection answers
    check(module("data", "udp", False, "reliable_unordered") == 200, "data wants udp")
    check(call("POST", "/api/data/get", {"key": "x"}, extra=player)[0] == 404, "http still answers")
    tcp = TcpLink(open_link(key, {"module": "data"}))
    check(tcp.call("data.get", {"key": "x"}, token)["status"] == 404, "tcp still answers")

    # With the Web SDK, HTTP stays open next to the chosen one
    check(module("data", "udp", True, "reliable_unordered") == 200, "only udp")
    check(game_detail(owner, game_id)["modules"]["data"]["exclusive"] is True, "the switch is saved")
    check(call("POST", "/api/data/get", {"key": "x"}, extra=player)[0] == 404, "the Web SDK keeps http open")
    answer = tcp.call("data.get", {"key": "x"}, token)
    check(answer["status"] == 403 and answer["body"] == {"error": "wrong_connection", "protocol": "udp"} and answer["protocol"] == "udp", "tcp is refused and told where to go")
    socket_client = Socket(game_key, module="data")
    check(socket_client.status == 101, "a socket opens, every message is checked on its own")
    check(socket_client.call("data.get", {"key": "x"}, token)["body"]["error"] == "wrong_connection", "a socket is refused")
    check(socket_client.call("auth.me", {}, token)["status"] == 200, "other modules keep their own rules")
    udp = UdpLink(open_link(key, {"module": "data"}))
    check(udp.call("data.get", {"key": "x"}, token)["status"] == 404, "udp answers")

    # Without the Web SDK nothing else is left
    check(sdks([]) == 200 and game_detail(owner, game_id)["sdks"] == [], "turn the Web SDK off")
    status, headers, text = call("POST", "/api/data/get", {"key": "x"}, extra=player)
    check(status == 403 and json.loads(text)["error"] == "wrong_connection" and headers["X-Anteiku-Protocol"] == "udp", "http is refused too")
    check(call("GET", "/api/players/me", extra=player)[0] == 200, "a module without the switch keeps http")
    check(UdpLink(open_link(key, {"module": "data"})).call("data.get", {"key": "x"}, token)["status"] == 404, "keys still come over https and udp answers")
    check(call("POST", "/api/game/data/set", {"gameId": game_id, "playerId": session["player"]["id"], "key": "x", "value": 1}, cookie=owner)[0] == 200, "the panel isn't a client")

    check(module("auth", "tcp", True) == 200, "only tcp for auth")
    check(call("POST", "/api/players/login", {"email": "only@example.com", "password": "a good password"}, extra=key)[0] == 403, "even a sign in is refused on http")
    login = TcpLink(open_link(key, {"module": "auth"})).call("auth.login", {"email": "only@example.com", "password": "a good password"})
    check(login["status"] == 200, "a sign in works on tcp")
    check(module("auth", "http", False) == 200, "auth back to normal")

    # Later instead of now, the clients that are online have time to move
    check(module("auth", "tcp", True) == 200 and sdks(["web"]) == 200, "set up for a delay")
    body = {"gameId": game_id, "module": "data", "mode": "udp", "delivery": "reliable_unordered", "encryption": "chacha20_poly1305", "keyExchange": "tls"}
    check(call("POST", "/api/game/module", {**body, "exclusive": True, "exclusiveIn": 30 * 24 * 3600 + 1}, cookie=owner)[0] == 400, "a delay has a limit")
    check(call("POST", "/api/game/module", {**body, "exclusive": True, "exclusiveIn": -5}, cookie=owner)[0] == 400, "a delay isn't negative")
    check(call("POST", "/api/game/module", {**body, "exclusive": True, "exclusiveIn": 2}, cookie=owner)[0] == 200, "only udp in two seconds")
    settings = game_detail(owner, game_id)["modules"]["data"]
    check(settings["exclusive"] is False and settings["exclusiveFrom"] is not None, "it waits and says when")
    check(call("POST", "/api/game/module", body, cookie=owner)[0] == 200, "another change keeps the wait")
    check(game_detail(owner, game_id)["modules"]["data"]["exclusiveFrom"] == settings["exclusiveFrom"], "the time stays")
    late = TcpLink(open_link(key, {"module": "data"}))
    answer = late.call("data.get", {"key": "x"}, token)
    check(answer["status"] == 200 and answer["protocol"] == "udp", "before the time tcp answers and is told where to go")
    time.sleep(2.2)
    check(game_detail(owner, game_id)["modules"]["data"]["exclusive"] is True, "after the time it is on")
    check(late.call("data.get", {"key": "x"}, token)["body"]["error"] == "wrong_connection", "and tcp is refused")
    check(call("POST", "/api/game/module", {**body, "exclusive": False}, cookie=owner)[0] == 200, "turn it off")
    check(game_detail(owner, game_id)["modules"]["data"]["exclusiveFrom"] is None, "off forgets the time")
    check(module("auth", "http", False) == 200, "auth back to normal")

    # The switch on http itself shuts the others
    check(module("data", "http", True) == 200, "only http")
    check(call("POST", "/api/data/get", {"key": "x"}, extra=player)[0] == 200, "http answers")
    check(TcpLink(open_link(key, {"module": "data"})).call("data.get", {"key": "x"}, token)["body"]["error"] == "wrong_connection", "tcp is refused")

    check(sdks(["web"]) == 200 and module("data", "http", False) == 200, "back to normal")


def test_sql_injection():
    text = "' OR 1=1; DROP TABLE users; --"

    check(call("POST", "/api/auth/login", {"email": f"{text}@example.com", "password": "x" * 8})[0] == 401, "injection")
    check(call("GET", "/api/auth/me")[0] == 401, "tables are still there")


def google_callback(state, code="good", cookie=None):
    query = urllib.parse.urlencode({"state": state, "code": code})

    return call("GET", f"/api/auth/google/callback?{query}", cookie=cookie if cookie is not None else f"anteiku_oauth_state={state}")


def test_google():
    status, headers, _ = call("GET", "/api/auth/google")
    location = headers["Location"]
    check(status == 302 and location.startswith("https://accounts.google.com/"), "google redirect")
    check(f"redirect_uri={urllib.parse.quote(PUBLIC, safe='')}" in location, "redirect uri")

    state = re.search(r"state=([0-9a-f]+)", location).group(1)
    check(f"anteiku_oauth_state={state}" in headers["Set-Cookie"], "state cookie")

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

    status, headers, _ = google_callback(state, cookie="anteiku_oauth_state=other")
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
    call("POST", "/api/auth/register", {"email": "owner@example.com", "password": "a good password"})
    google_claims.update(sub="g-2", email="owner@example.com")
    status, headers, _ = google_callback(state)
    check("error=email_taken" in headers["Location"] and not session_cookie(headers), "email taken")


def test_order():
    login = json.dumps({"email": "player@example.com", "password": "a good password"}).encode()
    blocking = b"POST /api/auth/login HTTP/1.1\r\nContent-Type: application/json\r\nContent-Length: " + str(len(login)).encode() + b"\r\n\r\n" + login
    inline = b"GET /api/hello HTTP/1.1\r\n\r\n"
    closing = b"GET /api/hello HTTP/1.1\r\nConnection: close\r\n\r\n"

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
    check(b"user" in bodies[0] and b"Hello" in bodies[1] and b"user" in bodies[2] and b"Hello" in bodies[3], "responses keep the order")


def test_storage():
    owner = new_account("storage.owner@example.com")
    stranger = new_account("storage.stranger@example.com")
    game_id = json.loads(create_game(owner, "Storage Game")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    key = {"X-Anteiku-Key": game_key}
    check(game_detail(owner, game_id)["modules"]["storage"]["settings"] == {}, "storage starts with the defaults")
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for storage tests")

    def sql(text):
        return subprocess.run(["psql", *ADMIN, DATABASE, "-Atc", text], check=True, capture_output=True, text=True).stdout.strip()

    def player(email):
        session = json.loads(call("POST", "/api/players/register", {"email": email, "password": "a good password"}, extra=key)[2])
        return {**key, "Authorization": f"Bearer {session['token']}"}, session["player"]["id"]

    alice, alice_id = player("files.alice@example.com")
    bob, bob_id = player("files.bob@example.com")

    def raw(method, path, body=b"", headers=None, connection=None):
        own = connection is None
        connection = connection or http.client.HTTPConnection("127.0.0.1", PORT, timeout=10)
        connection.request(method, path, body=body, headers=headers or {})
        response = connection.getresponse()
        data = response.read()

        if own:
            connection.close()

        return response.status, response.headers, data

    def upload(data, name="file.bin", who=alice, access=None, file_id=None, content_type="application/octet-stream", extra=""):
        query = {"name": name, **({"access": access} if access else {}), **({"id": file_id} if file_id else {})}
        status, _, text = raw("POST", "/api/storage/upload?" + urllib.parse.urlencode(query) + extra, data, {**who, "Content-Type": content_type})
        return status, json.loads(text) if text else {}

    def files(path, body, who=alice):
        status, _, text = call("POST", f"/api/storage/{path}", body, extra=who)
        return status, json.loads(text) if text else {}

    def download(file_id, who=alice, headers=None, query=""):
        return raw("GET", f"/api/storage/file?id={file_id}{query}", headers={**who, **(headers or {})})

    # Uploads and downloads stream, this one is far bigger than any other request can be
    big = os.urandom(5 * 1000 * 1000 + 17)
    status, body = upload(big, "level.pak")
    check(status == 201, f"upload a big file, got {status} {body}")
    file = body["file"]
    check(file["size"] == len(big) and file["etag"] == hashlib.sha256(big).hexdigest() and file["access"] == "private" and file["ownerId"] == alice_id, "the file as it was sent")
    status, headers, data = download(file["id"])
    check(status == 200 and data == big and headers["Content-Length"] == str(len(big)) and headers["ETag"] == f"\"{file['etag']}\"", "download it back")
    check(headers["Content-Disposition"].startswith('inline; filename="level.pak"'), "the name goes along")

    status, headers, data = download(file["id"], headers={"Range": "bytes=100-199"})
    check(status == 206 and data == big[100:200] and headers["Content-Range"] == f"bytes 100-199/{len(big)}", "a range")
    check(download(file["id"], headers={"Range": "bytes=-10"})[2] == big[-10:], "the last bytes")
    check(download(file["id"], headers={"Range": f"bytes={len(big)}-"})[0] == 416, "a range after the end")
    check(download(file["id"], headers={"If-None-Match": f"\"{file['etag']}\""})[0] == 304, "an unchanged file")

    # One connection carries an upload, a download and a call after each other
    connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=10)
    first = raw("POST", "/api/storage/upload?name=a.txt", b"hello", {**alice, "Content-Type": "text/plain"}, connection)
    second = raw("GET", f"/api/storage/file?id={json.loads(first[2])['file']['id']}", b"", alice, connection)
    third = raw("POST", "/api/storage/info", json.dumps({"id": file["id"]}).encode(), {**alice, "Content-Type": "application/json"}, connection)
    connection.close()
    check(first[0] == 201 and second[2] == b"hello" and second[1]["Content-Type"] == "text/plain" and third[0] == 200, "keep alive after streams")
    small = json.loads(first[2])["file"]

    check(upload(b"", "empty.bin")[1]["file"]["size"] == 0, "an empty file")
    check(upload(b"x", content_type="text plain")[0] == 400, "a broken content type")
    check(upload(b"x", "")[0] == 400, "a file needs a name")
    check(upload(b"x", "a\nb")[0] == 400, "no control characters in names")
    check(upload(b"x", access="everyone")[0] == 400, "unknown access")
    check(upload(b"x", who=key)[0] == 401, "an upload needs a player")
    check(upload(b"x", who={"X-Anteiku-Key": "wrong"})[0] == 401, "a wrong key")

    # Bigger than the plan without sending the bytes, the server refuses at the head
    connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=10)
    connection.putrequest("POST", "/api/storage/upload?name=huge.bin")
    for name, value in {**alice, "Content-Type": "application/octet-stream", "Content-Length": str(60 * 1000 * 1000)}.items():
        connection.putheader(name, value)
    connection.endheaders()
    response = connection.getresponse()
    check(response.status == 413 and json.loads(response.read())["error"] == "file_too_large", "bigger than the plan allows")
    connection.close()

    # Who reads what
    check(download(file["id"], who=bob)[0] == 404, "a private file of someone else")
    check(download(file["id"], who=key)[0] == 404, "a private file without a player")
    check(files("info", {"id": file["id"]}, bob)[0] == 404, "its info is hidden too")
    check(files("update", {"id": file["id"], "access": "players"}, bob)[0] == 404, "nobody else changes it")
    check(files("update", {"id": file["id"], "access": "players"})[1]["file"]["access"] == "players", "the owner shares it")
    check(download(small["id"], who=bob)[0] == 404, "other files stay private")
    check(download(file["id"], who=bob)[2] == big, "players read a shared file")
    check(download(file["id"], who=key)[0] == 404, "but not without signing in")
    check(files("delete", {"id": file["id"]}, bob)[0] == 403, "only the owner deletes")
    check(files("update", {"id": file["id"], "access": "public", "name": "public.pak"})[0] == 200, "make it public")
    status, headers, data = download(file["id"], who={}, query=f"&key={game_key}")
    check(status == 200 and data == big and headers["Cache-Control"].startswith("public"), "a public file with the key in the address")
    check(download(file["id"], who={})[0] == 401, "but some key is needed")

    status, body = files("url", {"id": small["id"], "expiresIn": 60})
    check(status == 200 and body["url"].startswith("/api/storage/file?id="), "a signed link")
    check(raw("GET", body["url"])[2] == b"hello", "a signed link works without a key")
    check(raw("GET", body["url"][:-4] + "0000")[0] == 403, "a changed signature")
    check(raw("GET", re.sub(r"expires=\d+", "expires=1", body["url"]))[0] == 403, "an old link")
    check(files("url", {"id": small["id"]}, bob)[0] == 404, "no links to files that can't be read")
    check(files("url", {"id": small["id"], "expiresIn": 999999999})[0] == 400, "a link lives a week at most")

    # The id stays when the bytes change, the old bytes go to the trash
    old_object = sql(f"SELECT object FROM storage_files WHERE id = '{small['id']}'")
    status, body = upload(b"hello again", file_id=small["id"], name="")
    check(status == 200 and body["file"]["id"] == small["id"] and body["file"]["size"] == 11 and body["file"]["name"] == "a.txt", "replace keeps the id and the name")
    check(download(small["id"])[2] == b"hello again", "the new bytes")
    check(sql(f"SELECT count(*) FROM storage_trash WHERE object = '{old_object}'") == "1", "the old bytes wait for the sweep")
    check(upload(b"x", file_id=small["id"], who=bob)[0] == 404, "nobody else replaces it")

    listing = files("list", {})[1]
    check([entry["name"] for entry in listing["files"]] == ["empty.bin", "a.txt", "public.pak"] and listing["next"] is None, "the files of a player from the newest")
    check([entry["name"] for entry in files("list", {"playerId": alice_id}, bob)[1]["files"]] == ["public.pak"], "others see what is shared")
    check(files("list", {"limit": 1})[1]["next"] is not None, "pages")
    check(files("list", {}, key)[0] == 401, "a list needs a player")

    # Settings of the module
    def settings(cookie=owner, **values):
        body = {"gameId": game_id, "playerUploads": True, "maxFileSize": 10000000, "defaultAccess": "private", "maxFilesPerPlayer": 100, **values}
        return call("POST", "/api/game/storage/settings", body, cookie=cookie)[0]

    check(settings(stranger) == 404, "settings of someone else")
    check(settings(defaultAccess="nobody") == 400, "a bad setting")
    check(settings(maxFilesPerPlayer=4, maxFileSize=1000, defaultAccess="players") == 200, "change the settings")
    status, body = upload(b"y" * 10, "fourth.txt")
    check(status == 201 and body["file"]["access"] == "players", "the default access")
    check(upload(b"y", "fifth.txt")[1].get("error") == "too_many_files", "files of a player have a limit")
    check(upload(b"y" * 2000, "big.txt", who=bob)[1].get("error") == "file_too_large", "the setting of the size")
    check(settings(playerUploads=False) == 200 and upload(b"z", "no.txt", who=bob)[1].get("error") == "uploads_disabled", "uploads can be closed")
    check(settings() == 200, "settings back")

    # The panel
    panel_list = json.loads(call("GET", f"/api/game/storage?id={game_id}", cookie=owner)[2])
    check(panel_list["count"] == 4 and panel_list["bytes"] == len(big) + 11 + 10, "the panel sees every file")
    check(call("GET", f"/api/game/storage?id={game_id}", cookie=stranger)[0] == 404, "the files of someone else")
    status, _, data = raw("GET", f"/api/storage/file?id={small['id']}", headers={"Cookie": owner})
    check(status == 200 and data == b"hello again", "the panel downloads a private file")
    check(raw("GET", f"/api/storage/file?id={small['id']}", headers={"Cookie": stranger})[0] == 404, "but not someone else")
    status, _, text = raw("POST", f"/api/storage/upload?gameId={game_id}&name=banner.png&access=public", b"\x89PNG", {"Cookie": owner, "Content-Type": "image/png"})
    banner = json.loads(text)["file"]
    check(status == 201 and banner["ownerId"] is None, "the panel uploads a file of the game")
    check(call("POST", "/api/game/storage/update", {"gameId": game_id, "fileId": banner["id"], "name": "logo.png"}, cookie=owner)[0] == 200, "the panel renames")
    check(json.loads(call("POST", "/api/game/storage/url", {"gameId": game_id, "fileId": small["id"]}, cookie=owner)[2])["url"].startswith("/api/storage/file"), "the panel signs links")

    # Plugins reach the files of their game
    plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "files", "source": f"""
anteiku.rpc("look", function(ctx, params)
    local file = anteiku.storage.info(params.id)
    local text = anteiku.storage.read(params.id)
    local missing = anteiku.storage.info("00000000-0000-0000-0000-000000000000")
    anteiku.storage.setAccess(params.id, "public")
    return {{ name = file.name, text = text, missing = missing == nil, count = #anteiku.storage.list(ctx.player).files }}
end)
"""}, cookie=owner)[2])["id"]
    check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)[0] == 200, "publish the file plugin")
    status, _, text = call("POST", "/api/plugins/call", {"name": "look", "params": {"id": small["id"]}}, extra=alice)
    check(status == 200 and json.loads(text)["result"] == {"name": "a.txt", "text": "hello again", "missing": True, "count": 4}, f"a plugin reads files, got {status} {text}")
    check(files("info", {"id": small["id"]})[1]["file"]["access"] == "public", "a plugin changes the access")

    # Deleting, the bytes leave with the sweep
    check(files("delete", {"id": small["id"]})[0] == 200, "delete a file")
    check(files("info", {"id": small["id"]})[0] == 404 and download(small["id"])[0] == 404, "it is gone")
    check(call("POST", "/api/game/storage/delete", {"gameId": game_id, "fileId": banner["id"]}, cookie=owner)[0] == 200, "the panel deletes")

    for _ in range(100):
        if sql("SELECT count(*) FROM storage_trash WHERE due_at <= now()") == "0":
            break
        time.sleep(0.1)

    check(sql("SELECT count(*) FROM storage_trash WHERE due_at <= now()") == "0", "the sweep empties the trash")

    # Room and money
    usage = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["files"]
    check(usage["gameBytes"] == len(big) + 10 + 0 and usage["downloadBytes"] >= 3 * len(big), f"the usage of files, got {usage}")
    saves = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["storage"]
    check(saves["files"] == usage["gameBytes"] and saves["accountUsed"] >= usage["gameBytes"] and saves["accountLimit"] == 1000000000, f"files are part of the cloud saves, got {saves}")

    # Player Data and files fill the same cloud saves
    kept = sql("SELECT storage_bytes FROM users WHERE email = 'storage.owner@example.com'")
    sql("UPDATE users SET storage_bytes = 1000000000 - 5 - file_bytes WHERE email = 'storage.owner@example.com'")
    status, body = upload(b"x" * 100, "full.bin")
    check(status == 403 and body["error"] == "storage_full", f"saves leave no room for a file, got {status} {body}")
    sql(f"UPDATE users SET storage_bytes = {kept} WHERE email = 'storage.owner@example.com'")
    check(usage["dollars"] > 0 and usage["dollarsPerGb"] == 0.08, "downloads cost money")

    # Folders, a file keeps its id when it moves
    check(upload(b"x", "bad.txt", extra="&folder=a/../b")[0] == 400, "no steps up in folders")
    check(upload(b"x", "bad.txt", extra="&folder=" + "/".join(["f"] * 17))[0] == 400, "folders have a depth")
    status, body = upload(b"lvl", "one.dat", who=bob, extra="&folder=/levels/forest/")
    check(status == 201 and body["file"]["folder"] == "levels/forest", "an upload into a folder, slashes at the ends go away")
    forest = body["file"]
    upload(b"lvl2", "two.dat", who=bob, extra="&folder=levels")
    upload(b"root", "three.dat", who=bob)
    listing = files("list", {"folder": ""}, bob)[1]
    check([entry["name"] for entry in listing["files"]] == ["three.dat"] and listing["folders"] == [{"name": "levels", "path": "levels", "files": 2, "bytes": 7}], "the root shows its files and folders")
    listing = files("list", {"folder": "levels"}, bob)[1]
    check([entry["name"] for entry in listing["files"]] == ["two.dat"] and [folder["path"] for folder in listing["folders"]] == ["levels/forest"], "one folder down")
    check(len(files("list", {}, bob)[1]["files"]) == 3, "without a folder every folder counts")
    check(files("list", {"folder": "a/../b"}, bob)[0] == 400, "a bad folder in a list")
    moved = files("update", {"id": forest["id"], "folder": "maps"}, bob)[1]["file"]
    check(moved["id"] == forest["id"] and moved["folder"] == "maps" and download(forest["id"], who=bob)[2] == b"lvl", "a moved file keeps its id and bytes")

    def folder(path, body):
        status, _, text = call("POST", f"/api/game/storage/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    check(folder("folder", {"path": "art/empty"})[0] == 201, "the panel makes an empty folder")
    check(folder("folder", {"path": "../x"})[0] == 400, "not a bad one")
    check(call("POST", "/api/game/storage/folder", {"gameId": game_id, "path": "x"}, cookie=stranger)[0] == 404, "not in a game of someone else")
    root = json.loads(call("GET", f"/api/game/storage?id={game_id}&folder=", cookie=owner)[2])
    check([entry["path"] for entry in root["folders"]] == ["art", "levels", "maps"], f"the panel sees every folder, got {root['folders']}")
    check(files("list", {"folder": ""}, bob)[1]["folders"][0]["path"] == "levels" and len(files("list", {"folder": ""}, bob)[1]["folders"]) == 2, "a player doesn't see empty folders of the panel")
    check(folder("folder/move", {"from": "levels", "to": "levels/inner"})[0] == 400, "a folder can't move into itself")
    check(folder("folder/move", {"from": "levels", "to": "worlds"})[0] == 200, "move a folder")
    check(json.loads(call("GET", f"/api/game/storage?id={game_id}&folder=worlds", cookie=owner)[2])["files"][0]["name"] == "two.dat", "its files went along")
    check(folder("folder/move", {"from": "art", "to": "pictures"})[0] == 200, "an empty folder moves too")
    status, body = folder("folder/delete", {"path": "worlds"})
    check(status == 200 and body["files"] == 1, "delete a folder with its files")
    root = json.loads(call("GET", f"/api/game/storage?id={game_id}&folder=", cookie=owner)[2])
    check([entry["path"] for entry in root["folders"]] == ["maps", "pictures"], "what is left")

    # Deleting a player takes the files along
    check(call("POST", "/api/game/player/delete", {"gameId": game_id, "playerId": alice_id}, cookie=owner)[0] == 200, "delete the player")
    check(sql(f"SELECT count(*) FROM storage_files WHERE owner_id = '{alice_id}'") == "0" and sql(f"SELECT file_bytes FROM users u JOIN games g ON g.owner_id = u.id WHERE g.id = '{game_id}'") == sql(f"SELECT COALESCE(sum(size), 0) FROM storage_files WHERE game_id = '{game_id}'"), "the files and their room go with the player")


def test_cache():
    owner = new_account("cache.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for cache tests")
    game_id = json.loads(create_game(owner, "Cache Game")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    key = {"X-Anteiku-Key": game_key}
    check(game_detail(owner, game_id)["modules"]["cache"]["sdkAccess"] is True, "the cache is a module")
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for cache tests")

    def player(email, game_key_header=key):
        session = json.loads(call("POST", "/api/players/register", {"email": email, "password": "a good password"}, extra=game_key_header)[2])
        return {**game_key_header, "Authorization": f"Bearer {session['token']}"}, session["player"]["id"], session["token"]

    alice, alice_id, alice_token = player("cache.alice@example.com")
    bob, _, _ = player("cache.bob@example.com")

    def cache(path, body, who=alice):
        status, _, text = call("POST", f"/api/cache/{path}", body, extra=who)
        return status, json.loads(text) if text else {}

    def usage(cookie=owner, game=game_id):
        return json.loads(call("GET", f"/api/game/cache?id={game}", cookie=cookie)[2])

    check(cache("get", {"key": "x"}, key)[0] == 401, "the cache needs a token")
    check(cache("get", {"key": "bad key!"})[0] == 400, "bad key name")
    check(cache("get", {"key": "nothing"})[1].get("error") == "key_not_found", "a missing key")

    status, body = cache("set", {"key": "room", "value": {"players": [1, 2]}})
    check(status == 200 and body["entry"]["tier"] == "memory" and body["entry"]["expiresAt"] is None, "memory is the default tier")
    check(cache("get", {"key": "room"})[1]["entry"]["value"] == {"players": [1, 2]}, "read it back")
    check(cache("get", {"key": "room"}, bob)[0] == 404, "a key of a player is only his")
    check(cache("set", {"key": "room", "value": 1, "tier": "moon"})[0] == 400, "an unknown tier")
    check(cache("set", {"key": "room", "value": 1, "ttl": 40 * 24 * 3600})[0] == 400, "an end too far away")
    check(cache("set", {"key": "room", "value": 1, "ttl": "5"})[0] == 400, "an end is whole seconds")
    check(cache("set", {"key": "big", "value": "x" * 12288})[0] == 413, "values have a size")
    check(cache("set", {"key": "none"})[0] == 400, "a write needs a value")

    status, body = cache("set", {"key": "room", "value": 2, "onlyIfAbsent": True})
    check(status == 409 and body["error"] == "key_exists", "only a new key")
    check(cache("get", {"key": "room"})[1]["entry"]["value"] == {"players": [1, 2]}, "the old value stays")
    check(cache("set", {"key": "lock", "value": 1, "onlyIfAbsent": True})[0] == 200, "a new key goes in")

    status, body = cache("set", {"key": "short", "value": "soon gone", "ttl": 1})
    check(status == 200 and body["entry"]["expiresAt"].endswith("Z"), "a key with an end")
    time.sleep(1.2)
    check(cache("get", {"key": "short"})[0] == 404, "the key ran out")

    check(cache("increment", {"key": "hits"})[1]["entry"]["value"] == 1, "increment starts from zero")
    check(cache("increment", {"key": "hits", "by": 2.5})[1]["entry"]["value"] == 3.5, "increment adds")
    check(cache("increment", {"key": "hits", "by": "1"})[0] == 400, "the amount is a number")
    check(cache("increment", {"key": "room"})[1]["error"] == "not_a_number", "only numbers increment")

    # The disk keeps more for longer, the game picks it for each key
    status, body = cache("set", {"key": "level", "value": {"map": "x" * 5000}, "tier": "disk", "ttl": 3600})
    check(status == 200 and body["entry"]["tier"] == "disk", "a key on disk")
    check(cache("get", {"key": "level"})[1]["entry"]["value"] == {"map": "x" * 5000}, "read it from disk")
    check(cache("increment", {"key": "level"})[1]["error"] == "not_a_number", "a disk value is checked too")
    check(cache("increment", {"key": "visits", "tier": "disk"})[1]["entry"]["tier"] == "disk", "a counter on disk")
    check(cache("increment", {"key": "visits"})[1]["entry"] == {"key": "visits", "value": 2, "tier": "disk", "expiresAt": None}, "it stays on disk")

    numbers = usage()
    check(numbers["disk"] > 5000 and numbers["memory"] > 0 and numbers["keys"] == 5, f"the panel sees the cache, got {numbers}")
    storage = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["storage"]
    check(storage["cache"] == numbers["disk"] and storage["accountUsed"] >= numbers["disk"], "the disk counts against the cloud saves")

    check(cache("set", {"key": "level", "value": 1})[1]["entry"]["tier"] == "memory", "a key moves to memory")
    check(usage()["disk"] < numbers["disk"], "and leaves the disk")

    for disk in (False, True):
        results = []
        name = "race-disk" if disk else "race"
        body = {"key": name, **({"tier": "disk"} if disk else {})}
        threads = [threading.Thread(target=lambda: results.append(cache("increment", body)[0])) for _ in range(20)]

        for thread in threads:
            thread.start()

        for thread in threads:
            thread.join()

        check(results.count(200) == 20 and cache("get", {"key": name})[1]["entry"]["value"] == 20, f"no increment is lost, disk {disk}")

    # The game takes less of the disk than its plan allows, a smaller limit drops its oldest keys at once
    def disk_limit(value):
        status, _, text = call("POST", "/api/game/cache/settings", {"gameId": game_id, "maxDisk": value}, cookie=owner)
        return status, json.loads(text) if text else {}

    check(disk_limit(-1)[1].get("error") == "invalid_limit" and disk_limit(10 ** 12)[1].get("error") == "invalid_limit", "a limit stays inside the plan")
    check(usage()["ownDiskLimit"] is False and usage()["gameDiskLimit"] == usage()["diskLimit"], "the plan is the limit at first")
    check(disk_limit(12000)[0] == 200 and usage()["gameDiskLimit"] == 12000, "a limit of the game")
    check(usage()["disk"] <= 12000, f"a smaller limit drops what doesn't fit, got {usage()['disk']}")

    for name in ("map1", "map2", "map3"):
        check(cache("set", {"key": name, "value": "x" * 5000, "tier": "disk"})[0] == 200, f"a key on a small disk {name}")

    check(cache("get", {"key": "map1"})[0] == 404 and cache("get", {"key": "map3"})[0] == 200 and usage()["disk"] <= 12000, "the oldest key of the game makes room")
    check(disk_limit(0)[0] == 200 and usage()["disk"] == 0, "a limit of zero empties the disk of the game")
    check(cache("set", {"key": "map4", "value": 1, "tier": "disk"})[1].get("error") == "cache_full", "and nothing goes there")
    check(cache("set", {"key": "map4", "value": 1})[0] == 200, "memory still works")
    check(disk_limit(None)[0] == 200 and usage()["ownDiskLimit"] is False, "no limit of its own gives the plan back")

    check(cache("delete", {"key": "room"})[0] == 200 and cache("get", {"key": "room"})[0] == 404, "delete a key")
    check(cache("delete", {"key": "room"})[0] == 404, "a key goes once")

    # Every connection reaches it
    socket_client = Socket(game_key, module="cache")
    reply = socket_client.call("cache.set", {"key": "live", "value": 5}, alice_token)
    check(reply["status"] == 200 and cache("get", {"key": "live"})[1]["entry"]["value"] == 5, "the cache over a WebSocket")
    socket_client.socket.close()

    # Keys of the whole game belong to server code, clients only read them
    check(cache("get", {"key": "top", "shared": True})[0] == 404, "no game key yet")
    check(cache("set", {"key": "top", "value": 1, "shared": True})[1]["error"] == "read_only_key", "a client can't write a game key")
    plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "cacher", "source": """
anteiku.rpc("cache", function(ctx, params)
  local fresh = anteiku.cache.set("top", { leader = ctx.player }, { ttl = 60, onlyIfAbsent = true })
  local again = anteiku.cache.set("top", { leader = "nobody" }, { onlyIfAbsent = true })
  local count = anteiku.cache.increment("plays", 1, { player = ctx.player, tier = "disk" })
  anteiku.cache.set("note", "from the server", { player = ctx.player })
  return { fresh = fresh, again = again, count = count, top = anteiku.cache.get("top"), note = anteiku.cache.get("note", ctx.player),
           gone = anteiku.cache.delete("nothing"), missing = anteiku.cache.get("nothing") }
end)
"""}, cookie=owner)[2])["id"]
    check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)[0] == 200, "publish the cache plugin")
    status, _, text = call("POST", "/api/plugins/call", {"name": "cache", "params": {}}, extra=alice)
    answer = json.loads(text)
    check(status == 200 and answer["result"] == {"fresh": True, "again": False, "count": 1, "top": {"leader": alice_id}, "note": "from the server", "gone": False},
          f"plugins use the cache, got {status} {answer}")
    check(cache("get", {"key": "top", "shared": True})[1]["entry"]["value"] == {"leader": alice_id}, "a client reads a game key")
    check(cache("get", {"key": "plays"})[1]["entry"]["tier"] == "disk", "a plugin picks the tier")

    check(call("POST", "/api/game/cache/clear", {"gameId": game_id}, cookie=new_account("cache.stranger@example.com"))[0] == 404, "the cache of someone else")
    check(call("POST", "/api/game/cache/clear", {"gameId": game_id}, cookie=owner)[0] == 200, "clear the cache")
    check(usage() == {**usage(), "memory": 0, "disk": 0, "keys": 0} and cache("get", {"key": "live"})[0] == 404, "the cache is empty")

    # The memory of the tests is 3 MB, a small plan keeps 1 MB of it and borrows the rest while it is free
    def filler(email):
        cookie = new_account(email)
        game = json.loads(create_game(cookie, email.split("@")[0])[2])["game"]["id"]
        header = {"X-Anteiku-Key": game_detail(cookie, game)["apiKey"]}
        check(call("POST", "/api/game/auth-method", {"gameId": game, "method": "email_password", "enabled": True}, cookie=cookie)[0] == 200, "method for the filler")
        return cookie, game, player(f"p.{email}", header)[0]

    lender, lender_game, lender_player = filler("cache.lender@example.com")
    keeper, keeper_game, keeper_player = filler("cache.keeper@example.com")
    value = "v" * 10000

    for index in range(250):
        check(cache("set", {"key": f"k{index}", "value": value}, lender_player)[0] == 200, f"borrowed memory {index}")

    check(usage(lender, lender_game)["memory"] > 2_000_000, "a small plan borrows free memory")

    for index in range(60):
        check(cache("set", {"key": f"k{index}", "value": value}, keeper_player)[0] == 200, f"own memory {index}")

    check(cache("get", {"key": "k0"}, lender_player)[0] == 404 and cache("get", {"key": "k249"}, lender_player)[0] == 200, "borrowed keys go first, the oldest of them")
    check(all(cache("get", {"key": f"k{index}"}, keeper_player)[0] == 200 for index in range(60)), "the part of a plan stays")

    for index in range(60, 400):
        check(cache("set", {"key": f"k{index}", "value": value}, keeper_player)[0] == 200, f"borrow back {index}")

    lent = usage(lender, lender_game)["memory"]
    check(900_000 < lent <= 1_000_000, f"what a plan keeps is never taken, got {lent}")
    check(cache("get", {"key": "k60"}, keeper_player)[0] == 404, "a borrower drops its own oldest keys at the end")

    status, _, text = call("POST", "/api/game/delete", {"gameId": keeper_game, "name": "cache.keeper"}, cookie=keeper)
    check(status == 200, f"delete the keeper, got {status} {text}")

    for index in range(250, 400):
        check(cache("set", {"key": f"k{index}", "value": value}, lender_player)[0] == 200, f"memory after the delete {index}")

    check(usage(lender, lender_game)["memory"] > 2_000_000, "a deleted game gave its memory back")


def test_plugin_settings():
    owner = new_account("plugin.settings@example.com")
    stranger = new_account("plugin.settings.stranger@example.com")
    game_id = json.loads(create_game(owner, "Plugin Settings")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    key = {"X-Anteiku-Key": game_key}

    def install(name, rpc):
        plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": name, "source": f'anteiku.rpc("{rpc}", function() return "{rpc}" end, {{ public = true }})'}, cookie=owner)[2])["id"]
        check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)[0] == 200, f"publish {name}")
        return plugin

    first = install("first", "a")
    second = install("second", "b")

    def rpc(name):
        status, headers, text = call("POST", "/api/plugins/call", {"name": name}, extra=key)
        return status, headers, json.loads(text) if text else {}

    def module(name, cookie=owner, **settings):
        body = {"gameId": game_id, "module": name, "mode": "http", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls", "sdkAccess": True, **settings}
        return call("POST", "/api/game/module", body, cookie=cookie)[0]

    def own(plugin, value, cookie=owner):
        status, _, text = call("POST", "/api/game/plugins/settings", {"gameId": game_id, "pluginId": plugin, "own": value}, cookie=cookie)
        return status, json.loads(text) if text else {}

    def detail(plugin):
        return json.loads(call("GET", f"/api/game/plugin?id={game_id}&pluginId={plugin}", cookie=owner)[2])["plugin"]

    check(rpc("a")[0] == 200 and rpc("a")[1]["X-Anteiku-Lane"] is None, "a plugin follows the module at first")
    check(detail(first)["ownSettings"] is False, "no own settings yet")
    check(module(f"plugin:{first}") == 400, "no settings for a plugin that follows the module")
    check(module("plugins", sdkAccess=False) == 200 and rpc("a")[2]["error"] == "sdk_disabled", "the module closes every plugin")

    status, body = own(first, True)
    check(status == 200 and body["settings"]["sdkAccess"] is False, "own settings start as a copy of the module")
    check(own(first, True, stranger)[0] == 404, "not for someone else")
    check(detail(first)["ownSettings"] is True, "the plugin has its own settings")
    check(module(f"plugin:{first}") == 200, "open only this plugin")
    status, headers, body = rpc("a")
    check(status == 200 and body["result"] == "a" and headers["X-Anteiku-Lane"] == f"plugin:{first}", "its calls pass and name their road")
    check(rpc("b")[2]["error"] == "sdk_disabled", "the other plugin still follows the module")
    check(module(f"plugin:{first}", cookie=stranger) == 404, "not for someone else either")
    check(module(f"plugin:{second}") == 400, "the other plugin has no own settings")
    check(module("plugin:nothing") == 400, "a bad plugin key")

    # Its own rate limit and connection
    limits = {"gameId": game_id, "module": f"plugin:{first}", "limits": {"rules": [rule("ip", 60, 1, 0)], "allow": [], "block": []}}
    check(call("POST", "/api/game/limits", limits, cookie=owner)[0] == 200, "a limit of one plugin")
    check(rpc("a")[0] == 200 and rpc("a")[0] == 429, "the limit of the plugin counts")
    check(module("plugins") == 200 and rpc("b")[0] == 200, "the module has its own count")
    check(module(f"plugin:{first}", mode="websocket") == 200, "this plugin wants a WebSocket")
    check(rpc("b")[1]["X-Anteiku-Protocol"] is None, "the others stay on HTTP")

    limits["limits"]["rules"] = []
    check(call("POST", "/api/game/limits", limits, cookie=owner)[0] == 200, "no limit again")

    socket = Socket(game_key, module=f"plugin:{first}")
    check(socket.status == 101, "a WebSocket for one plugin")
    reply = socket.call("plugins.call", {"name": "b"})
    check(reply["status"] == 200 and "lane" not in reply, "a plugin of the module on that socket")
    reply = socket.call("plugins.call", {"name": "a"})
    check(reply["status"] == 200 and reply["lane"] == f"plugin:{first}", "and the plugin itself, with its road")
    socket.socket.close()

    # Back to the module
    check(own(first, False)[0] == 200 and detail(first)["ownSettings"] is False, "own settings off")
    status, headers, body = rpc("a")
    check(status == 200 and headers["X-Anteiku-Lane"] is None, "it follows the module again")
    check(sql_count(f"SELECT count(*) FROM game_modules WHERE module = 'plugin:{first}'") == "0", "its settings are gone")
    check(own(first, True)[0] == 200 and call("POST", "/api/game/plugins/delete", {"gameId": game_id, "pluginId": first}, cookie=owner)[0] == 200, "delete a plugin with own settings")
    check(sql_count(f"SELECT count(*) FROM game_modules WHERE module = 'plugin:{first}'") == "0", "its settings go with it")


def sql_count(text):
    return subprocess.run(["psql", *ADMIN, DATABASE, "-Atc", text], check=True, capture_output=True, text=True).stdout.strip()


def test_site():
    remote = {"X-Anteiku-Client": "203.0.113.7"}  # What the frontend says when a visitor came from the internet

    def site(extra=None):
        status, _, text = call("GET", "/api/site", extra=extra)
        return status, json.loads(text) if text else {}

    status, body = site()
    check(status == 200 and body["setup"] is False and body["local"] is True, "a new server waits for its setup")
    check(site(remote)[1] == {"setup": False, "local": False, "public": False}, "the internet only learns that the site is closed")
    check(call("POST", "/api/players/register", {"email": "a@b.co", "password": "a good password"}, extra={**remote, "X-Anteiku-Key": "x"})[0] == 404, "not even the API of games")
    check(site({"X-Anteiku-Client": "127.0.0.1"})[1]["local"] is True, "this machine through the frontend")

    def setup(body, extra=None):
        status, headers, text = call("POST", "/api/setup", body, extra=extra)
        return status, headers, json.loads(text) if text else {}

    good = {"username": "root", "password": "a good password", "language": "tr", "public": False, "landing": False}
    check(setup(good, remote)[0] == 404, "the setup only works from this machine")
    check(setup({**good, "username": "a b"})[2].get("error") == "invalid_username", "a bad username")
    check(setup({**good, "password": "short"})[2].get("error") == "invalid_password", "a short password")
    check(setup({**good, "language": "de"})[0] == 400, "an unknown language")
    check(setup({**good, "unlimited": "yes"})[0] == 400, "unlimited is a boolean")

    status, headers, body = setup(good)
    admin = session_cookie(headers)
    path = body["user"]["adminPath"]
    check(status == 201 and body["user"]["isAdmin"] is True and re.fullmatch(r"[0-9a-f]{16}", path) and admin, "the setup makes the admin and signs it in")
    check(setup({**good, "username": "again"})[0] == 404, "the setup happens once")

    status, body = site()
    check(body["setup"] is True and body["language"] == "tr" and body["public"] is False and body["landing"] is False, "the choices of the setup")

    # A private site keeps its panel on this machine and its games open
    check(call("GET", "/api/games", extra=remote)[0] == 404, "the panel is hidden from the internet")
    check(call("POST", "/api/auth/login", {"email": "root", "password": "a good password"}, extra=remote)[0] == 404, "so is its sign in")
    check(call("POST", "/api/players/login", {"email": "a@b.co", "password": "a good password"}, extra={**remote, "X-Anteiku-Key": "nothing"})[0] == 401, "games still reach their API")
    check(site(remote)[1] == {"setup": True, "local": False, "public": False}, "a private site tells a stranger nothing more")

    # The admin side is a missing page unless everything is right
    def state(cookie=admin, header=path, extra=None):
        return call("GET", "/api/admin/state", cookie=cookie, extra={**({"X-Anteiku-Admin": header} if header else {}), **(extra or {})})[0]

    user = new_account("site.user@example.com")
    check(state() == 200, "the admin opens its side")
    check(state(header=None) == 404, "without the path it is missing")
    check(state(header="0" * 16) == 404, "a wrong path is missing")
    check(state(cookie=None) == 404, "without a session it is missing")
    check(state(cookie=user) == 404, "another account sees it missing")
    check(state(extra=remote) == 404, "and the internet can't reach a private panel")

    def settings(**values):
        body = {"public": False, "landing": False, "signIn": True, "signUp": True, "language": "tr", **values}
        return call("POST", "/api/admin/settings", body, cookie=admin, extra={"X-Anteiku-Admin": path})[0]

    check(call("POST", "/api/admin/settings", {"public": True}, cookie=user, extra={"X-Anteiku-Admin": path})[0] == 404, "only the admin changes settings")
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
    check(call("POST", "/api/admin/users/plan", {"userId": me()["id"], "plan": "unlimited"}, cookie=admin, extra={"X-Anteiku-Admin": path})[0] == 400,
          "nobody gets the unlimited plan for good")
    check(settings() == 200 and me()["plan"] == "unlimited", "a setting left out stays as it is")
    check(settings(unlimited=False) == 200 and me()["plan"] == "solo", "plans again")
    status, _, text = call("POST", "/api/admin/users/plan", {"userId": me()["id"], "plan": "live"}, cookie=admin, extra={"X-Anteiku-Admin": path})
    check(status == 200 and json.loads(text)["user"]["plan"] == "live" and me()["plan"] == "live", "the admin gives a plan without paying")
    check(call("POST", "/api/admin/users/plan", {"userId": me()["id"], "plan": "live"}, cookie=user, extra={"X-Anteiku-Admin": path})[0] == 404, "only the admin gives plans")
    check(call("POST", "/api/plan", {"plan": "solo"}, cookie=user)[0] == 409, "a cheaper plan changes by itself, when the games fit")
    check(settings(signIn=False, signUp=False) == 200, "close signing in and new accounts")
    status, _, text = call("POST", "/api/auth/login", {"email": "site.user@example.com", "password": "a good password"})
    check(status == 403 and json.loads(text)["error"] == "login_disabled", "nobody else signs in")
    check(call("POST", "/api/auth/login", {"email": "root", "password": "a good password"})[0] == 200, "the admin always can, with its name")
    check(json.loads(call("POST", "/api/auth/register", {"email": "new@example.com", "password": "a good password"})[2])["error"] == "signup_disabled", "no new accounts")
    check(settings(public=True, landing=True) == 200, "open the site")
    check(call("GET", "/api/games", extra=remote)[0] == 401, "the internet reaches the panel now")

    content = {"tr": {"hero": {"visible": True, "title": "Merhaba"}, "faq": {"visible": False}}}
    check(call("POST", "/api/admin/content", {"content": content}, cookie=admin, extra={"X-Anteiku-Admin": path})[0] == 200, "save the landing page")
    check(site()[1]["content"] == content, "the site hands out the content")
    check(call("POST", "/api/admin/content", {"content": {"x": "y" * 130000}}, cookie=admin, extra={"X-Anteiku-Admin": path})[0] in (413, 431), "content has a size")
    check(json.loads(call("GET", "/api/auth/me", cookie=user)[2])["user"].get("adminPath") is None, "only the admin learns the path")

    # Everything the setup asked can change later, but the admin account
    def change_setup(cookie=admin, **values):
        body = {"language": "tr", "public": True, "landing": True, "region": "Default", "name": MAIN_NAME, **values}
        status, _, text = call("POST", "/api/admin/setup", body, cookie=cookie, extra={"X-Anteiku-Admin": path})
        return status, json.loads(text) if text else {}

    def admin_view():
        return json.loads(call("GET", "/api/admin/state", cookie=admin, extra={"X-Anteiku-Admin": path})[2])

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


NODE_DATABASES = ["anteiku_test_node1", "anteiku_test_node2"]
server_environment = {}


def start_node(index, **values):
    # Another server on its own ports and database, the main of the tests is the seed
    port = PORT + 10 * (index + 1)
    files = tempfile.TemporaryDirectory()
    subprocess.run(["dropdb", *ADMIN, "--if-exists", NODE_DATABASES[index]], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["createdb", *ADMIN, NODE_DATABASES[index]], check=True)

    environment = {**server_environment,
                   "DATABASE_URL": f"postgresql://postgres@localhost:5432/{NODE_DATABASES[index]}",
                   "ANTEIKU_PORT": str(port),
                   "ANTEIKU_TLS_CERT": "",
                   "ANTEIKU_TCP_PORT": str(port + 3),
                   "ANTEIKU_UDP_PORT": str(port + 4),
                   "ANTEIKU_GOSSIP_PORT": str(port + 5),
                   "ANTEIKU_PEER_PORT": str(port + 6),
                   "ANTEIKU_STORAGE_PATH": files.name,
                   "ANTEIKU_CACHE_PATH": f"{files.name}/cache",
                   **values}
    process = subprocess.Popen([sys.argv[1]], env=environment)
    process.files = files
    process.environment = environment
    wait_for_node(port)

    return process, f"http://127.0.0.1:{port}"


def wait_for_node(port):
    # A port that takes connections isn't enough, the server must answer
    for _ in range(100):
        try:
            if call("GET", "/api/site", base=f"http://127.0.0.1:{port}")[0] == 200:
                return
        except OSError:
            pass

        time.sleep(0.05)

    check(False, "the node starts")


def stop_node(process):
    process.terminate()
    process.wait()


def test_docs(admin, path):
    head = {"X-Anteiku-Admin": path}

    def change(action, body, cookie=admin, extra=head):
        status, _, text = call("POST", f"/api/admin/docs/{action}", body, cookie=cookie, extra=extra)
        return status, json.loads(text) if text else {}

    def admin_list():
        return json.loads(call("GET", "/api/admin/docs", cookie=admin, extra=head)[2])["docs"]

    def public_list():
        return json.loads(call("GET", "/api/docs")[2])["docs"]

    # The first set comes with the server and is public
    slugs = [doc["slug"] for doc in public_list()]
    check(slugs[:3] == ["introduction", "getting-started", "how-it-works"] and {"rooms", "player-data", "errors"} <= set(slugs), f"the first docs, got {slugs}")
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


def test_pre_registration(admin, path):
    head = {"X-Anteiku-Admin": path}

    def site():
        return json.loads(call("GET", "/api/site")[2])

    def settings(**values):
        now = site()
        body = {key: now[key] for key in ("public", "landing", "signIn", "signUp", "language")}
        return call("POST", "/api/admin/settings", {**body, **values}, cookie=admin, extra=head)[0]

    def register(email, password="a good password", name="Waiting One"):
        status, headers, text = call("POST", "/api/auth/register", {"email": email, "password": password, "displayName": name})
        return status, json.loads(text) if text else {}, headers

    def login(email, password="a good password"):
        status, _, text = call("POST", "/api/auth/login", {"email": email, "password": password})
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
    check(register("site.user@example.com")[1].get("error") == "email_taken", "an account that is there")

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
    check(call("POST", "/api/admin/users/plan", {"userId": user_id, "plan": "studio"}, cookie=admin, extra=head)[0] == 200, "give a plan")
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

def test_network(admin, path):
    def network(extra=None):
        status, _, text = call("GET", "/api/admin/network", cookie=admin, extra={"X-Anteiku-Admin": path, **(extra or {})})
        return status, json.loads(text) if status == 200 else {}

    status, body = network()
    key = body["key"]
    check(status == 200 and re.fullmatch(r"anteiku-net:[0-9a-f]{12}:[0-9a-f]{48}", key), "the setup made a network")
    check([(member["name"], member["role"], member["status"]) for member in body["members"]] == [(MAIN_NAME, "main", "alive")], "the main is its first member")
    check(network({"X-Anteiku-Admin": "0" * 16})[0] == 404, "the network page is part of the admin side")

    def join(body, base=BASE):
        status, _, text = call("POST", "/api/network/join", body, extra={"X-Anteiku-Client": "203.0.113.7"}, base=base)
        return status, json.loads(text) if text else {}

    check(join({"key": key[:-1] + ("0" if key[-1] != "0" else "1"), "name": "n9.example.com"})[0] == 403, "a wrong key is refused")
    check(join({"key": "nothing", "name": "n9.example.com"})[0] == 403, "so is something that isn't a key")
    check(join({"key": key, "name": "bad name"})[0] == 400, "a name is a domain or an address")
    check(join({"key": key, "name": MAIN_NAME})[0] == 409, "nobody joins under the name of the main")

    # Servers that share no format are told so instead of joining and never understanding each other
    status, body = join({"key": key, "name": "n7.example.com", "protocol": {"software": "9.0.0", "oldest": 5, "newest": 6}})
    check(status == 426 and body["error"] == "protocol_unsupported" and body["protocol"]["newest"] == 1, "a node of a far newer build can't join")
    status, _, text = call("POST", "/api/network/join", {"key": key, "name": "n7.example.com"}, extra={"X-Anteiku-Protocol": "9"})
    check(status == 426 and json.loads(text)["error"] == "protocol_unsupported", "a call in a format this build doesn't read is refused")
    status, body = network()
    check(body["format"] == 1 and body["newestFormat"] == 1 and body["members"][0]["software"] == "0.1.0" and body["members"][0]["protocol"] == [1, 1],
          "the network page shows the build and the formats of every member")

    # The join carries the keys of the network, a server outside a machine of a developer refuses plain HTTP
    strict, strict_url = start_node(1, ANTEIKU_INSECURE_NETWORK="false")

    try:
        status, _, text = call("POST", "/api/setup", {"role": "node", "key": key, "seed": BASE, "name": "n1.example.com", "language": "en", "region": "Europe"}, base=strict_url)
        check(status == 400 and json.loads(text)["error"] == "insecure_seed", "a seed over plain HTTP is refused")
        status, _, text = call("POST", "/api/setup", {"role": "node", "key": key, "seed": "example.com", "name": "10.0.0.5:4000", "language": "en", "region": "Europe"},
                               base=strict_url)
        check(status == 400 and json.loads(text)["error"] == "insecure_name", "a member is named by its subdomain, not by an IP")
    finally:
        stop_node(strict)

    node, node_url = start_node(0)

    try:
        def setup(body, extra=None):
            status, _, text = call("POST", "/api/setup", body, extra=extra, base=node_url)
            return status, json.loads(text) if text else {}

        good = {"role": "node", "key": key, "seed": BASE, "name": node_url, "language": "en", "region": "Europe"}
        check(setup(good, {"X-Anteiku-Client": "203.0.113.7"})[0] == 404, "a node is set up from its own machine too")
        check(setup({**good, "key": "anteiku-net:x:y"})[1].get("error") == "invalid_key", "a key that can't be one")
        check(setup({**good, "seed": "http://127.0.0.1:1"})[1].get("error") == "seed_unreachable", "a seed that doesn't answer")
        check(setup({**good, "region": "<b>"})[1].get("error") == "invalid_region", "a region is a plain name")
        check(setup({**good, "key": key.replace(key[-6:], "000000")})[1].get("error") == "wrong_key", "the seed refuses a wrong key")

        status, body = setup(good)
        check(status == 201 and [member["name"] for member in body["members"]] == [MAIN_NAME, node_url], "the node joins and learns the members")
        check(setup(good)[0] == 404, "a node joins once")

        # A node only runs games and the network, even this machine finds no panel or site on it
        _, _, text = call("GET", "/api/site", base=node_url)
        check(json.loads(text) == {"setup": True, "local": True, "public": False, "role": "node"}, "the node tells the frontend that it has no site")
        check(call("GET", "/api/games", base=node_url)[0] == 404, "no panel on a node")
        check(call("POST", "/api/auth/login", {"email": "root", "password": "a good password"}, base=node_url)[0] == 404, "no signing in on a node")
        check(call("POST", "/api/players/login", {"email": "a@b.co", "password": "a good password"}, extra={"X-Anteiku-Key": "nothing"}, base=node_url)[0] == 401, "games reach a node")

        check([member["name"] for member in network()[1]["members"]] == [MAIN_NAME, node_url], "the main knows the node")

        status, _, text = call("POST", "/api/admin/setup", {"language": "tr", "public": True, "landing": True, "region": "Default", "name": "http://other.test"},
                               cookie=admin, extra={"X-Anteiku-Admin": path})
        check(status == 409 and json.loads(text)["error"] == "name_locked", "the name of a server stays once others know it")

        homes = test_homes(admin, node_url)
        test_room_network(node_url)
        test_peer_transports(admin, path, node_url, homes["remote"])
        test_quotas(admin, node_url, homes)
        test_delete_games(admin, node_url)
        node = test_holds(admin, path, node, node_url)

        # The node remembers what it is after a restart
        stop_node(node)

        # A game made while its home doesn't answer waits, and opens when the home is back
        status, _, text = call("POST", "/api/games", {"name": "Late Game", "region": "Europe"}, cookie=admin)
        late = json.loads(text)["game"]
        check(status == 202 and late["pending"] is True, "a game whose home didn't answer is pending")
        check(json.loads(call("GET", f"/api/game?id={late['id']}", cookie=admin)[2])["error"] == "game_pending", "its pages wait")

        node, _ = start_node_again(node, 0)
        deadline = time.time() + 20

        def late_pending():
            return next(game for game in json.loads(call("GET", "/api/games", cookie=admin)[2])["games"] if game["id"] == late["id"])["pending"]

        while time.time() < deadline and late_pending():
            time.sleep(0.25)

        check(not late_pending(), "the main opens it when the home is back")
        check(call("GET", f"/api/game?id={late['id']}", cookie=admin)[0] == 200, "and its pages open")
        _, _, text = call("GET", "/api/site", base=node_url)
        check(json.loads(text)["role"] == "node", "a node stays a node")

        # A second node joins from .env through the first one, any member can admit
        second, second_url = start_node(1, ANTEIKU_NETWORK_KEY=key, ANTEIKU_NETWORK_SEEDS=f"http://127.0.0.1:1, {node_url}", ANTEIKU_NODE_NAME="http://127.0.0.1:4120", ANTEIKU_REGION="Europe")

        try:
            _, _, text = call("GET", "/api/site", base=second_url)
            check(json.loads(text).get("role") == "node", "a node joins from .env")

            # The main hears of it only with gossip, which comes in the next step
            status, _, text = call("POST", "/api/network/join", {"key": key, "name": second_url}, base=node_url)
            check(status == 200 and sorted(member["name"] for member in json.loads(text)["members"]) == sorted([MAIN_NAME, node_url, second_url]), "the first node keeps it")

            # Gossip carries it to the main, which never saw it join
            def statuses():
                return {member["name"]: member["status"] for member in network()[1]["members"]}

            def wait_until(condition, seconds, name):
                deadline = time.time() + seconds

                while time.time() < deadline:
                    if condition():
                        return

                    time.sleep(0.25)

                check(False, name)

            wait_until(lambda: statuses().get(second_url) == "alive", 10, "the main hears of a node that joined through another one")
            check(statuses() == {MAIN_NAME: "alive", node_url: "alive", second_url: "alive"}, "every member is healthy")
            wait_until(lambda: next(member for member in network()[1]["members"] if member["name"] == second_url)["lastSeen"] > 0, 10, "then pings it itself")

            # A node that stops answering is suspect, then dead, the others don't vote, they only stop hearing it
            stop_node(second)
            wait_until(lambda: statuses()[second_url] == "dead", 25, "a node that stopped is dead")
            check(statuses()[node_url] == "alive", "the others stay healthy")

            # It comes back with a higher incarnation and everyone takes it
            second, _ = start_node_again(second, 1)
            wait_until(lambda: statuses()[second_url] == "alive", 15, "a node that came back is alive")

            test_gossip_attacks(network, node_url)

            # The admin takes the second node out: its name is never admitted again and the rest get a new key of gossip
            old_key = main_sql("SELECT gossip_key FROM site_settings")
            status, _, text = call("POST", "/api/admin/network/remove", {"name": second_url}, cookie=admin, extra={"X-Anteiku-Admin": path})
            check(status == 200 and json.loads(text) == {"removed": second_url, "games": 0}, "the admin takes a node out")
            new_key = main_sql("SELECT gossip_key FROM site_settings")
            check(new_key != old_key and second_url not in statuses(), "the main has a new key and forgets the node")
            check(node_sql("SELECT gossip_key FROM site_settings") == new_key, "the main hands the new key to the others at once")
            check(json.loads(call("POST", "/api/network/join", {"key": key, "name": second_url}, extra={"X-Anteiku-Client": "203.0.113.7"})[2])["error"] == "name_removed",
                  "a node that was taken out can't come back by joining")

            def ask_key(name, secret):
                now = int(time.time())
                network_id = main_sql("SELECT network_id FROM site_settings")
                proof = hmac.new(secret.encode(), f"{network_id}\n{name}\n{now}".encode(), hashlib.sha256).hexdigest()
                status, _, text = call("POST", "/api/network/key", {"name": name, "time": now, "proof": proof})
                return status, json.loads(text)

            second_secret = subprocess.run(["psql", *ADMIN, "-d", NODE_DATABASES[1], "-tAc", "SELECT member_secret FROM site_settings"], check=True,
                                           capture_output=True, text=True).stdout.strip()
            check(ask_key(second_url, second_secret)[1].get("error") == "removed", "and it can't get the new key either")
            status, body = ask_key(node_url, node_sql("SELECT member_secret FROM site_settings"))
            check(status == 200 and body["gossipKey"] == new_key and second_url in body["removed"], "a node that was away asks for the key with its secret")
            check(ask_key(node_url, "0" * 64)[1].get("error") == "wrong_proof", "a wrong secret gets nothing")

            # Gossip goes on with the new key
            seen = next(member for member in network()[1]["members"] if member["name"] == node_url)["lastSeen"]
            wait_until(lambda: next(member for member in network()[1]["members"] if member["name"] == node_url)["lastSeen"] > seen, 10, "gossip goes on with the new key")
        finally:
            stop_node(second)

        # A new key keeps the members but an old key admits nobody
        status, _, text = call("POST", "/api/admin/network/rotate", cookie=admin, extra={"X-Anteiku-Admin": path})
        new_key = json.loads(text)["key"]
        check(status == 200 and new_key != key and new_key.split(":")[1] == key.split(":")[1], "the key rotates and the network stays")
        check(join({"key": key, "name": "n9.example.com"})[0] == 403, "the old key is refused")
        check(join({"key": new_key, "name": "n9.example.com"})[0] == 200, "the new key admits")
        check(join({"key": new_key, "name": "n9.example.com"})[0] == 200, "a node that comes back under its name is the same node")

        # The home of a game goes down, its pages wait and nothing moves
        stop_node(node)
        game_id = homes["remote"]

        def remote_down():
            listed = json.loads(call("GET", "/api/games", cookie=admin)[2])["games"]
            return next(game for game in listed if game["id"] == game_id)["down"]

        deadline = time.time() + 25

        while time.time() < deadline and not remote_down():
            time.sleep(0.25)

        check(remote_down(), "the panel sees that the home of the game is down")
        status, _, text = call("GET", f"/api/game?id={game_id}", cookie=admin)
        check(status == 503 and json.loads(text)["error"] == "node_down", "its pages say so")
        check(call("GET", f"/api/game?id={homes['local']}", cookie=admin)[0] == 200, "games of other servers go on")
    finally:
        stop_node(node)

        for database in NODE_DATABASES:
            subprocess.run(["dropdb", *ADMIN, "--if-exists", "--force", database], stdout=subprocess.DEVNULL)


def test_peer_transports(admin, path, node_url, remote_game):
    # Members call each other over TCP unless the main picks QUIC or HTTP, the routes don't see a difference
    def network():
        return json.loads(call("GET", "/api/admin/network", cookie=admin, extra={"X-Anteiku-Admin": path})[2])

    def pick(transport):
        status, _, text = call("POST", "/api/admin/network/transport", {"transport": transport}, cookie=admin, extra={"X-Anteiku-Admin": path})
        return status, json.loads(text)

    body = network()
    node = next(member for member in body["members"] if member["name"] == node_url)
    check(body["transport"] == "tcp" and node["peerPort"] == int(node_url.rsplit(":", 1)[1]) + 6, f"members call each other over TCP and gossip tells the port, got {body['transport']} {node}")
    check(pick("pigeon")[1].get("error") == "invalid_transport", "a transport the network knows")

    for transport in ("tcp", "quic", "http"):
        check(pick(transport) == (200, {"transport": transport}), f"pick {transport}")
        before = network()["transports"][transport]

        for _ in range(3):
            check(game_detail(admin, remote_game)["id"] == remote_game, f"the panel reaches a game on the node over {transport}")

        after = network()["transports"][transport]
        check(after["calls"] >= before["calls"] + 3 and after["fellBack"] == before["fellBack"], f"the calls went over {transport}, got {before} then {after}")

    check(pick("tcp")[0] == 200, "back to TCP")


def test_room_network(node_url):
    # A game of the main opens rooms on a server of another region, its code still reaches the data of the game
    owner = new_account("rooms.net@example.com")
    check(give_plan(owner, "live") == 200, "plan for rooms on the network")
    game_id = json.loads(create_game(owner, "Net Rooms")[2])["game"]["id"]
    key = {"X-Anteiku-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for rooms on the network")
    node_port = int(node_url.rsplit(":", 1)[1])

    def player(email):
        session = json.loads(call("POST", "/api/players/register", {"email": email, "password": "a good password"}, extra=key)[2])
        return {**key, "Authorization": f"Bearer {session['token']}"}, session["player"]["id"]

    alice, alice_id = player("net.alice@example.com")
    bob, bob_id = player("net.bob@example.com")

    def panel(path, body, cookie=owner):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game_id, **body}, cookie=cookie)
        return status, json.loads(text) if text else {}

    def client(path, body, who):
        status, _, text = call("POST", f"/api/rooms/{path}", body, extra=who)
        return status, json.loads(text) if text else {}

    def listing():
        return json.loads(call("GET", f"/api/game/rooms?id={game_id}", cookie=owner)[2])

    def read(path):
        status, _, text = call("POST", "/api/realtime/get", {"path": path}, extra=key)
        return json.loads(text)["node"]["value"] if status == 200 else None

    def wait_for(condition, what, seconds=6):
        ending = time.time() + seconds

        while time.time() < ending:
            if condition():
                return

            time.sleep(0.1)

        check(False, what)

    def say(sock, kind, data=None):
        sock.next_id += 1
        sock.socket.sendall(sock.frame(1, json.dumps({"id": sock.next_id, "type": kind, "data": data}).encode()))

        while True:
            message = sock.read_text()

            if "event" in message:
                sock.events.append(message)
            elif message["id"] == sock.next_id:
                return message["reply"]

    def event(sock, name):
        ending = time.time() + 6

        while time.time() < ending:
            message = sock.wait_event()

            if message["event"] == name:
                return message

        check(False, f"no {name}")

    status, _, text = call("POST", "/api/game/rooms/templates/create", {"gameId": game_id, "name": "far", "matchSize": 2, "matchWait": 30, "playersOpen": True, "source": """
anteiku.start(function(ctx)
  anteiku.realtime.set("net/started", { id = anteiku.room.id, map = anteiku.room.data.map })
end)

anteiku.on("join", function(ctx, player)
  local visits = anteiku.data.increment(player, "visits", 1)
  anteiku.room.broadcast({ joined = player, visits = visits })
end)

anteiku.on("message", function(ctx, player, message)
  local ok = pcall(anteiku.data.get, player, "bad key!")
  anteiku.cache.set("last", message)
  anteiku.room.send(player, { echo = message, badKeyFailed = not ok, cached = anteiku.cache.get("last") })
end)
"""}, cookie=owner)
    template = json.loads(text)["id"]
    check(status == 201 and panel("templates/publish", {"templateId": template})[0] == 200, "a template for the network")

    # The game picks its regions, the plan says how many
    regions = json.loads(call("GET", f"/api/game/rooms/regions?id={game_id}", cookie=owner)[2])
    check(regions["active"] == ["Default"] and {item["name"]: item["probe"] for item in regions["available"]} == {"Default": "", "Europe": node_url}, f"the regions of the network, got {regions}")
    check(panel("open", {"template": "far", "region": "Europe"})[1]["error"] == "region_not_allowed", "a region the game didn't pick")
    check(client("match", {"template": "far", "region": "Europe"}, alice)[1]["error"] == "region_not_allowed", "players can't go there either")
    check(panel("regions", {"regions": ["Default", "Europe"]})[1]["active"] == ["Default", "Europe"], "the game picks two regions")
    small = new_account("rooms.small@example.com")
    check(give_plan(small, "solo") == 200, "a small plan")
    small_game = json.loads(create_game(small, "Small Net")[2])["game"]["id"]
    status, _, text = call("POST", "/api/game/rooms/regions", {"gameId": small_game, "regions": ["Default", "Europe"]}, cookie=small)
    check(status == 403 and json.loads(text)["error"] == "too_many_regions", "solo picks one region")
    regions = json.loads(call("GET", "/api/rooms/regions", {}, extra=alice)[2]) if False else client("regions", {}, alice)[1]
    check(regions == {"regions": [{"name": "Default", "probe": ""}, {"name": "Europe", "probe": node_url}], "default": "Default"}, f"the SDK learns where to ping, got {regions}")

    # A room in Europe runs on the node, the record stays on the main
    status, body = panel("open", {"template": "far", "region": "Europe", "data": {"map": "docks"}})
    check(status == 201, f"a room in another region, got {status} {body}")
    room = body["id"]
    wait_for(lambda: (read("net/started") or {}).get("id") == room, "the code of the room writes to the data of the game")
    check(read("net/started")["map"] == "docks", "with the data it was opened with")
    opened = listing()["open"]
    check([(item["id"], item["region"], item["node"]) for item in opened] == [(room, "Europe", node_url)], f"the panel sees where it runs, got {opened}")

    status, body = client("join", {"room": room}, alice)
    check(status == 200 and body["url"] == node_url and body["room"]["region"] == "Europe", f"the join sends the player to the node, got {status} {body}")
    check(Socket(None, ticket=body["ticket"]).status == 401, "the ticket is for the node")
    status, body = client("join", {"room": room}, alice)
    sock = Socket(None, port=node_port, ticket=body["ticket"])
    check(sock.status == 101, "the node takes the socket")
    check(say(sock, "hello")["body"]["players"] == [alice_id], "hello on the node")
    check(event(sock, "room.message")["data"] == {"joined": alice_id, "visits": 1}, "the room counts with the data of the game")
    status, _, text = call("POST", "/api/data/get", {"key": "visits"}, extra=alice)
    check(json.loads(text)["entry"]["value"] == 1, "the write is on the home")
    say(sock, "message", {"hi": 1})
    check(event(sock, "room.message")["data"] == {"echo": {"hi": 1}, "badKeyFailed": True, "cached": {"hi": 1}}, "errors and answers come back from the home")
    wait_for(lambda: listing()["open"][0]["players"] == 1, "the node tells the home its players")
    wait_for(lambda: any(line["template"] == "far" and line["message"] == "opened" for line in listing()["logs"]), "and its logs")

    # Closing goes to the node, the players hear it there
    check(panel("close", {"roomId": room})[0] == 200, "the panel closes a room on the node")
    check(event(sock, "room.closed")["reason"] == "panel", "the player hears it")
    wait_for(lambda: listing()["open"] == [] and listing()["recent"][0]["closeReason"] == "panel", "the record ends")

    # Matching in a region opens the room there
    client("match", {"template": "far", "region": "Europe"}, alice)
    client("match", {"template": "far", "region": "Europe"}, bob)
    wait_for(lambda: (client("current", {}, alice)[1]["room"] or {}).get("region") == "Europe", "matched players get a room in their region")
    matched = client("current", {}, alice)[1]["room"]
    check(matched["url"] == node_url and client("current", {}, bob)[1]["room"]["id"] == matched["id"], "both are sent to the node")
    status, body = client("join", {"room": matched["id"]}, bob)
    check(status == 200, "a matched player joins on the node")

    # A player opens a room in a region, others find it there
    status, body = client("create", {"template": "far", "region": "Europe"}, alice)
    check(status == 201 and body["room"]["url"] == node_url, "a player opens a room on the node")
    check(body["room"]["id"] in [item["id"] for item in client("list", {"region": "Europe"}, bob)[1]["rooms"]], "others find it")

    # Code opens rooms in other regions too
    plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "net_matcher", "source": """
anteiku.rpc("far_room", function(ctx)
  return { room = anteiku.rooms.create("far", { region = "Europe", players = { ctx.player } }) }
end)
"""}, cookie=owner)[2])["id"]
    check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)[0] == 200, "a plugin that opens rooms")
    status, _, text = call("POST", "/api/plugins/call", {"name": "far_room", "params": {}}, extra=alice)
    check(status == 200 and next(item for item in listing()["open"] if item["id"] == json.loads(text)["result"]["room"])["node"] == node_url, f"a plugin opens a room on the node, got {text}")

    for item in listing()["open"]:
        panel("close", {"roomId": item["id"]})

    wait_for(lambda: listing()["open"] == [], "every room closes")


def test_homes(admin, node_url):
    check(give_plan(admin, "live") == 200, "room for games")

    status, _, text = call("GET", "/api/regions", cookie=admin)
    body = json.loads(text)
    check(status == 200 and body["default"] == "Default" and {region["name"]: region["servers"] for region in body["regions"]} == {"Default": 1, "Europe": 1},
          "every region of the network")
    check(call("GET", "/api/regions")[0] == 401, "regions are for the panel")
    # Gossip hears a member that just joined within a second or two, the regions follow it
    deadline = time.time() + 10

    while time.time() < deadline and {region["name"]: region["probe"] for region in body["regions"]} != {"Default": "", "Europe": node_url}:
        time.sleep(0.25)
        body = json.loads(call("GET", "/api/regions", cookie=admin)[2])

    check({region["name"]: region["probe"] for region in body["regions"]} == {"Default": "", "Europe": node_url}, "each region has a server to ping")
    status, headers, text = call("GET", "/api/network/ping", base=node_url, extra={"Origin": "http://other.test"})
    check(status == 200 and headers["Access-Control-Allow-Origin"] and headers["Cache-Control"] == "no-store", "a browser can time a server of another region")

    def create(name, region=None):
        status, _, text = call("POST", "/api/games", {"name": name, **({"region": region} if region else {})}, cookie=admin)
        return status, json.loads(text)

    check(create("Far", "Mars")[1].get("error") == "unknown_region", "a region that has no server")
    status, body = create("Home Game")
    local = body["game"]["id"]
    check(status == 201 and body["game"]["region"] == "Default", "a game without a region stays in the region of the main")

    status, body = create("Euro Game", "Europe")
    remote = body["game"]["id"]
    check(status == 201 and body["game"]["region"] == "Europe" and body["game"]["down"] is False, "a game opens in the region it picked")

    # The panel stays on the main, the main carries it to the home
    status, _, text = call("GET", f"/api/game?id={remote}", cookie=admin)
    detail = json.loads(text)["game"]
    check(status == 200 and detail["region"] == "Europe" and detail["name"] == "Euro Game", "the main forwards the page of the game")
    check(call("POST", "/api/game/auth-method", {"gameId": remote, "method": "email_password", "enabled": True}, cookie=admin)[0] == 200, "and its changes")
    check(json.loads(call("GET", f"/api/game?id={remote}", cookie=admin)[2])["game"]["authMethods"]["emailPassword"] is True, "the home keeps them")
    check(call("GET", f"/api/game?id={remote}", cookie=new_account("other.owner@example.com"))[0] == 404, "another account can't reach it")

    # Players go to the home, the main tells a client that comes to it where that is
    key = {"X-Anteiku-Key": detail["apiKey"]}
    account = {"email": "far@example.com", "password": "a good password"}
    status, _, text = call("POST", "/api/players/register", account, extra=key)
    check(status == 421 and json.loads(text) == {"error": "wrong_home", "home": node_url}, "the main sends a player to the home")
    check(call("POST", "/api/players/register", account, extra=key, base=node_url)[0] == 201, "the home takes the player")
    check(json.loads(call("GET", "/api/network/home", extra=key)[2]) == {"home": node_url, "region": "Europe"}, "the main tells the SDK the home")
    check(json.loads(call("GET", "/api/network/home", extra=key, base=node_url)[2])["home"] == node_url, "so does the home")
    local_key = {"X-Anteiku-Key": json.loads(call("GET", f"/api/game?id={local}", cookie=admin)[2])["game"]["apiKey"]}
    check(json.loads(call("GET", "/api/network/home", extra=local_key)[2])["home"] == "", "a game of the main stays where the SDK asked")
    check(call("GET", "/api/network/home", extra={"X-Anteiku-Key": "nothing"})[0] == 404, "an unknown key")
    status, headers, _ = call("GET", f"/api/storage/file?id=x&key={detail['apiKey']}")
    check(status in (302, 303, 307) and headers["Location"] == f"{node_url}/api/storage/file?id=x&key={detail['apiKey']}", "a link to a file goes to the home")

    # The file browser talks to the home itself with a short ticket
    status, _, text = call("POST", "/api/game/ticket", {"gameId": remote}, cookie=admin)
    ticket = json.loads(text)
    check(status == 200 and ticket["url"] == node_url and ticket["ticket"].startswith("t2."), "a ticket for the home")
    check(json.loads(call("POST", "/api/game/ticket", {"gameId": local}, cookie=admin)[2]) == {"url": "", "ticket": ""}, "no ticket for a game of the main")
    query = urllib.parse.urlencode({"id": remote, "ticket": ticket["ticket"]})
    check(call("GET", f"/api/game/storage?{query}", base=node_url)[0] == 200, "the home takes the ticket")
    check(call("GET", f"/api/game/storage?id={remote}", base=node_url)[0] == 404, "and nothing without one")
    check(call("POST", f"/api/storage/upload?gameId={remote}&name=a.txt", None, cookie=admin, content_type="text/plain")[0] == 421, "the main keeps no file of it")
    status, _, text = call("POST", f"/api/storage/upload?{urllib.parse.urlencode({'gameId': remote, 'name': 'a.txt', 'ticket': ticket['ticket']})}", None,
                           content_type="text/plain", base=node_url)
    check(status == 201 and json.loads(text)["file"]["name"] == "a.txt", "the panel uploads to the home with its ticket")
    forged = ticket["ticket"][:-1] + ("0" if ticket["ticket"][-1] != "0" else "1")
    check(call("GET", f"/api/game/storage?{urllib.parse.urlencode({'id': remote, 'ticket': forged})}", base=node_url)[0] == 404, "nor with a forged one")

    # A ticket opens one game, another game of the same account on the same server stays closed
    status, body = create("Euro Two", "Europe")
    other = body["game"]["id"]
    check(status == 201, "a second game in the region")
    check(call("GET", f"/api/game/storage?{urllib.parse.urlencode({'id': other, 'ticket': ticket['ticket']})}", base=node_url)[0] == 404, "a ticket opens only its game")
    check(call("POST", f"/api/storage/upload?{urllib.parse.urlencode({'gameId': other, 'name': 'b.txt', 'ticket': ticket['ticket']})}", None,
               content_type="text/plain", base=node_url)[0] == 404, "its files too")

    return {"local": local, "remote": remote}


def node_sql(text):
    return subprocess.run(["psql", *ADMIN, "-d", NODE_DATABASES[0], "-tAc", text], check=True, capture_output=True, text=True).stdout.strip()


def main_sql(text):
    return subprocess.run(["psql", *ADMIN, "-d", DATABASE, "-tAc", text], check=True, capture_output=True, text=True).stdout.strip()


def cql(statement):
    command = ["docker", "exec", SCYLLA_CONTAINER, "cqlsh", "-e", statement]
    return subprocess.run(command, check=True, capture_output=True, text=True).stdout


def scylla_rows(statement):
    # cqlsh prints a table, the rows are the lines between the dashes and the count
    lines = cql(statement).splitlines()
    start = next(index for index, line in enumerate(lines) if line.startswith("-"))
    return [[part.strip() for part in line.split("|")] for line in lines[start + 1:] if line.strip() and not line.startswith("(")]


def test_quotas(admin, node_url, homes):
    remote, local = homes["remote"], homes["local"]
    user = json.loads(call("GET", "/api/auth/me", cookie=admin)[2])["user"]["id"]
    limit = 500 * 1000 * 1000 * 1000  # Cloud saves of the live plan
    key = {"X-Anteiku-Key": json.loads(call("GET", f"/api/game?id={remote}", cookie=admin)[2])["game"]["apiKey"]}
    token = json.loads(call("POST", "/api/players/login", {"email": "far@example.com", "password": "a good password"}, extra=key, base=node_url)[2])["token"]
    player = {**key, "Authorization": f"Bearer {token}"}

    def write(value):
        return call("POST", "/api/data/set", {"key": "save", "value": value}, extra=player, base=node_url)

    def wait_until(condition, name, seconds=25):
        deadline = time.time() + seconds

        while time.time() < deadline:
            if condition():
                return

            time.sleep(0.25)

        check(False, name)

    def usage_rows():
        return {row[0]: int(row[1]) for row in scylla_rows(f"SELECT node, storage_bytes FROM {SCYLLA_KEYSPACE}.account_usage WHERE account = {user}")}

    def account_used(game):
        return json.loads(call("GET", f"/api/game/usage?id={game}", cookie=admin)[2])["storage"]["accountUsed"]

    check(write("x" * 5000)[0] == 200, "a save on the home of the game")
    node_used = int(node_sql(f"SELECT storage_bytes FROM users WHERE id = '{user}'"))
    main_used = int(main_sql(f"SELECT storage_bytes FROM users WHERE id = '{user}'"))

    # Every server writes the row of the account for itself, ScyllaDB gives it to everyone
    wait_until(lambda: usage_rows().get(node_url) == node_used, "the home writes its row")
    check(usage_rows().get(MAIN_NAME) == main_used, "the main writes its own row")
    wait_until(lambda: account_used(local) == node_used + main_used, "a server counts what the account keeps on the others")
    check(account_used(remote) == node_used + main_used, "so does the home")

    # A row of another server counts against the plan, the limit is soft and seen within seconds
    left = 4000  # A value of Player Data is at most 12 KB, the numbers stay below it
    elsewhere = limit - node_used - main_used - left
    cql(f"INSERT INTO {SCYLLA_KEYSPACE}.account_usage (account, node, storage_bytes, file_bytes, updated_at) VALUES ({user}, 'http://elsewhere.test', {elsewhere}, 0, toTimestamp(now()))")
    wait_until(lambda: account_used(remote) == limit - left, "the home hears of the third server")
    status, _, text = write("x" * (left + node_used + 1000))  # The new save takes the place of the old one
    check(status == 403 and json.loads(text)["error"] == "storage_full", "a write over the plan of the account is refused")
    check(write("x" * 8000)[0] == 200, "what is left of the plan can be used")
    check(write("x" * 5000)[0] == 200, "and given back")

    # Cut off from ScyllaDB a server only uses an even part of what was left, three servers have rows, so a third of it
    cql("SELECT now() FROM system.local")
    subprocess.run(["docker", "pause", SCYLLA_CONTAINER], check=True, capture_output=True)

    try:
        time.sleep(17)
        status, _, text = write("x" * 8000)
        check(status == 403 and json.loads(text)["error"] == "storage_full", "a cut off server keeps to its part")
        check(write("x" * 6000)[0] == 200, "and writes inside it")
    finally:
        subprocess.run(["docker", "unpause", SCYLLA_CONTAINER], check=True, capture_output=True)

    wait_until(lambda: write("x" * 8000)[0] == 200, "with ScyllaDB back the whole plan counts again", 40)
    cql(f"DELETE FROM {SCYLLA_KEYSPACE}.account_usage WHERE account = {user} AND node = 'http://elsewhere.test'")

    # The months of the bill come from every server
    status, _, text = call("POST", "/api/storage/upload?name=month.txt", "a few bytes for the bill", content_type="text/plain", extra=player, base=node_url)
    check(status == 201, "a player uploads on the home")
    month = time.strftime("%Y-%m", time.gmtime())
    wait_until(lambda: any(int(row[1]) > 0 for row in scylla_rows(f"SELECT node, upload_bytes FROM {SCYLLA_KEYSPACE}.monthly_usage WHERE account = {user} AND month = '{month}'")),
               "the home writes its month for the bill", 45)
    check(call("GET", "/api/network/usage", base=node_url)[0] == 404, "the main doesn't collect usage over HTTP anymore")


def gossip_packet(message, packet_format=1):
    # Signed as a member signs it: the byte of the format, then the key of gossip over the format and the body with its time
    network_id = main_sql("SELECT network_id FROM site_settings")
    gossip_key = main_sql("SELECT gossip_key FROM site_settings")
    body = json.dumps({**message, "ts": int(time.time() * 1000)}).encode()
    head = bytes([packet_format])
    return head + hmac.new(gossip_key.encode(), network_id.encode() + head + body, hashlib.sha256).digest()[:16] + body


def test_gossip_attacks(network, node_url):
    def members():
        return {member["name"]: member["status"] for member in network()[1]["members"]}

    sender = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sender.settimeout(1)

    try:
        # Even with the key of gossip nobody can make up a member, the main has to sign it
        fake = {"n": "http://evil.test", "r": "node", "g": "Europe", "p": 9999, "s": "alive", "i": 1}
        forged = {**fake, "n": "http://forged.test", "c": {"name": "http://forged.test", "role": "node", "region": "Europe", "issued": 1, "signature": "00" * 64}}
        sender.sendto(gossip_packet({"t": "sync", "f": "http://evil.test", "x": [fake, forged]}), ("127.0.0.1", GOSSIP_PORT))

        # One member alone can't take another down
        sender.sendto(gossip_packet({"t": "sync", "f": "http://evil.test", "x": [{"n": node_url, "r": "node", "g": "Europe", "p": 0, "s": "dead", "i": 2 ** 62}]}),
                      ("127.0.0.1", GOSSIP_PORT))
        time.sleep(3)
        known = members()
        check("http://evil.test" not in known and "http://forged.test" not in known, "a member without a certificate of the main is ignored")
        check(known[node_url] == "alive", "one member can't call another dead")

    finally:
        sender.close()

    # The same packet twice is a replay, the first ping gets an answer and the copy doesn't, a fresh socket hears only these
    pinger = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    pinger.settimeout(1)

    try:
        ping = gossip_packet({"t": "ping", "q": 7, "f": "http://evil.test"})
        pinger.sendto(ping, ("127.0.0.1", GOSSIP_PORT))
        answer = pinger.recvfrom(2048)[0]
        check(answer[0] == 1 and json.loads(answer[17:])["t"] == "ack", "a signed ping gets an answer in the first format")
        pinger.sendto(ping, ("127.0.0.1", GOSSIP_PORT))

        try:
            pinger.recvfrom(2048)
            check(False, "a replayed packet is ignored")
        except socket.timeout:
            pass

        # A format this build doesn't read is left alone, the member that sent it has to fall back to one both read
        pinger.sendto(gossip_packet({"t": "ping", "q": 8, "f": "http://evil.test"}, packet_format=9), ("127.0.0.1", GOSSIP_PORT))

        try:
            pinger.recvfrom(2048)
            check(False, "a packet in an unknown format is ignored")
        except socket.timeout:
            pass
    finally:
        pinger.close()


def test_delete_games(admin, node_url):
    def create(name, region=None):
        status, _, text = call("POST", "/api/games", {"name": name, **({"region": region} if region else {})}, cookie=admin)
        game = json.loads(text)["game"]
        detail = json.loads(call("GET", f"/api/game?id={game['id']}", cookie=admin)[2])["game"]
        call("POST", "/api/game/auth-method", {"gameId": game["id"], "method": "email_password", "enabled": True}, cookie=admin)
        return game["id"], {"X-Anteiku-Key": detail["apiKey"]}

    def wait_until(condition, name, seconds=25):
        deadline = time.time() + seconds

        while time.time() < deadline:
            if condition():
                return

            time.sleep(0.25)

        check(False, name)

    far, far_key = create("Doomed Far", "Europe")
    here, here_key = create("Doomed Here")
    account = {"email": "doomed@example.com", "password": "a good password"}
    check(call("POST", "/api/players/register", account, extra=far_key, base=node_url)[0] == 201, "a player of a game that will be deleted")
    check(call("POST", "/api/players/register", account, extra=here_key)[0] == 201, "and of one on the main")

    def delete(game, name):
        status, _, text = call("POST", "/api/game/delete", {"gameId": game, "name": name}, cookie=admin)
        return status, json.loads(text)

    check(delete(far, "Wrong Name")[1].get("error") == "name_mismatch", "a game is deleted only with its name typed again")
    check(delete(far, "Doomed Far")[1].get("error") is None, "delete a game on another server")
    status, body = delete(here, "Doomed Here")
    check(status == 200 and body["purgeAt"] > body["deletedAt"], "delete a game on the main, what it kept goes in 60 days")

    # Every client stops at once, on the home too, and the panel forgets the game
    status, _, text = call("POST", "/api/players/login", account, extra=far_key, base=node_url)
    check(status == 403 and json.loads(text)["error"] == "game_stopped", "the home refuses the clients of a deleted game")
    check(json.loads(call("POST", "/api/players/login", account, extra=here_key)[2])["error"] == "game_stopped", "so does the main")
    check(call("GET", f"/api/game?id={far}", cookie=admin)[0] == 404, "a deleted game has no panel")
    listed = [game["id"] for game in json.loads(call("GET", "/api/games", cookie=admin)[2])["games"]]
    check(far not in listed and here not in listed, "nor a place in the list")
    check(delete(far, "Doomed Far")[0] == 404, "a game is deleted once")
    again, _ = create("Doomed Here")
    check(again != here, "the name of a deleted game is free again")

    # After 60 days its players, saves and files go, the record of the game and its usage stay for the bills
    node_sql(f"UPDATE games SET deleted_at = now() - interval '61 days' WHERE id = '{far}'")
    main_sql(f"UPDATE games SET deleted_at = now() - interval '61 days' WHERE id = '{here}'")
    wait_until(lambda: node_sql(f"SELECT purged_at IS NOT NULL FROM games WHERE id = '{far}'") == "t", "the home purges a deleted game after 60 days")
    wait_until(lambda: main_sql(f"SELECT purged_at IS NOT NULL FROM games WHERE id = '{here}'") == "t", "so does the main")
    check(node_sql(f"SELECT count(*) FROM players WHERE game_id = '{far}'") == "0", "its players are gone")
    check(node_sql(f"SELECT count(*) FROM games WHERE id = '{far}'") == "1" and main_sql(f"SELECT name FROM games WHERE id = '{far}'") == "Doomed Far",
          "the record of the game stays")


def test_holds(admin, path, node, node_url):
    held = new_account("held.owner@example.com")
    check(give_plan(held, "live") == 200, "a plan for the account that will be held")
    status, _, text = call("POST", "/api/games", {"name": "Held Game", "region": "Europe"}, cookie=held)
    game = json.loads(text)["game"]["id"]
    key = {"X-Anteiku-Key": json.loads(call("GET", f"/api/game?id={game}", cookie=held)[2])["game"]["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game, "method": "email_password", "enabled": True}, cookie=held)[0] == 200, "its game takes players")
    account = {"email": "player.of.held@example.com", "password": "a good password"}
    check(call("POST", "/api/players/register", account, extra=key, base=node_url)[0] == 201, "a player on the home of the game")
    user = json.loads(call("GET", "/api/auth/me", cookie=held)[2])["user"]["id"]
    admin_id = json.loads(call("GET", "/api/auth/me", cookie=admin)[2])["user"]["id"]

    listing = json.loads(call("GET", "/api/admin/users", cookie=admin, extra={"X-Anteiku-Admin": path})[2])
    check(listing["stats"]["accounts"] >= 2 and listing["stats"]["games"] >= 1 and listing["stats"]["held"] == 0, f"the admin list counts every account, got {listing['stats']}")

    def hold(target, status, days=None, reason=""):
        status_code, _, text = call("POST", "/api/admin/users/hold", {"userId": target, "status": status, "days": days, "reason": reason}, cookie=admin,
                                    extra={"X-Anteiku-Admin": path})
        return status_code, json.loads(text)

    def player_login():
        status_code, _, text = call("POST", "/api/players/login", account, extra=key, base=node_url)
        return status_code, json.loads(text)

    status, _, text = call("GET", "/api/admin/users?search=held.owner", cookie=admin, extra={"X-Anteiku-Admin": path})
    listed = json.loads(text)
    check(status == 200 and listed["total"] == 1 and listed["users"][0]["games"] == 1 and listed["users"][0]["status"] == "active", "the admin sees the account and its games")
    check(call("GET", "/api/admin/users", cookie=held, extra={"X-Anteiku-Admin": path})[0] == 404, "only the admin sees the accounts")
    check(hold(admin_id, "banned")[1].get("error") == "cannot_hold_admin", "the admin can't hold itself out")

    # A client that is connected when the hold comes loses its connection, not only the next one
    connected = Socket(key["X-Anteiku-Key"], port=int(node_url.rsplit(":", 1)[1]))
    check(connected.status == 101, "a client of the game is connected")

    # Suspended: the games stop everywhere, the panel looks but changes nothing
    status, body = hold(user, "suspended", 7, "unpaid bill")
    check(status == 200 and body["user"]["status"] == "suspended" and body["user"]["statusUntil"] and body["user"]["statusReason"] == "unpaid bill", "suspend for a week")
    check(player_login()[1].get("error") == "game_stopped", "the home stops the games of a suspended account")

    def closed_soon(client, seconds=6):
        client.socket.settimeout(seconds)

        try:
            while True:
                opcode, _ = client.read_frame()

                if opcode == 8:
                    return True
        except (ConnectionError, OSError):
            return True

    check(closed_soon(connected), "the connected client is cut within seconds")
    check(call("GET", f"/api/game?id={game}", cookie=held)[0] == 200, "a suspended account still sees its panel")
    status, _, text = call("POST", "/api/game/auth-method", {"gameId": game, "method": "email_password", "enabled": False}, cookie=held)
    check(status == 403 and json.loads(text)["error"] == "account_suspended", "but changes nothing")
    check(json.loads(call("GET", "/api/auth/me", cookie=held)[2])["user"]["hold"]["status"] == "suspended", "and learns why")

    check(hold(user, "active")[0] == 200 and player_login()[0] == 200, "lifting the hold starts the games again")

    # Banned for good: no sign in, no session, the games stop
    check(hold(user, "banned", None, "cheating")[1]["user"]["statusUntil"] is None, "ban for good")
    check(call("GET", "/api/auth/me", cookie=held)[0] == 401, "a banned account is signed out")
    status, _, text = call("POST", "/api/auth/login", {"email": "held.owner@example.com", "password": "a good password"})
    check(status == 403 and json.loads(text)["error"] == "account_banned", "and can't sign in")
    check(player_login()[1].get("error") == "game_stopped", "its games stop")

    # A hold whose time passed counts as none, everywhere at once
    for run in (main_sql, node_sql):
        run(f"UPDATE users SET status_until = now() - interval '1 minute' WHERE id = '{user}'")

    check(player_login()[0] == 200, "a hold that ran out starts the games again")
    status, headers, _ = call("POST", "/api/auth/login", {"email": "held.owner@example.com", "password": "a good password"})
    check(status == 200, "and lets the account in")
    held = session_cookie(headers)

    # A home that is down when the plan or the hold changes gets them when it is back, the main remembers what it missed
    stop_node(node)
    status, _, _ = call("POST", "/api/admin/users/plan", {"userId": user, "plan": "studio"}, cookie=admin, extra={"X-Anteiku-Admin": path})
    check(status == 200, "a new plan from the admin while the home is down")
    check(hold(user, "suspended", 7)[0] == 200, "and a hold")
    node, _ = start_node_again(node, 0)
    deadline = time.time() + 40

    while time.time() < deadline and player_login()[1].get("error") != "game_stopped":
        time.sleep(0.5)

    check(player_login()[1].get("error") == "game_stopped", "the home that was down stops the game when it is back")
    check(node_sql(f"SELECT plan FROM users WHERE id = '{user}'") == "studio", "and knows the new plan")
    check(hold(user, "active")[0] == 200 and player_login()[0] == 200, "lifting reaches it at once")

    # The observation page shows the network, the games and the accounts as the main sees them
    status, _, text = call("GET", "/api/admin/observe", cookie=admin, extra={"X-Anteiku-Admin": path})
    seen = json.loads(text)
    home = next(member for member in seen["members"] if member["name"] == node_url)
    check(status == 200 and seen["server"]["software"] == "0.1.0" and seen["scylla"]["connected"] is True and seen["scylla"]["lastShared"] > 0,
          "the observation page shows this server and ScyllaDB")
    check(home["status"] == "alive" and home["calls"]["total"] > 0 and home["games"] >= 1, f"and every member with the calls of the main to it, got {home}")
    check(seen["games"]["purged"] >= 1 and seen["accounts"]["total"] >= 3, "and the games and accounts")
    check(call("GET", "/api/admin/observe", cookie=held, extra={"X-Anteiku-Admin": path})[0] == 404, "only for the admin")

    return node


def start_node_again(process, index):
    # The same database and folder, only the process is new
    port = PORT + 10 * (index + 1)
    restarted = subprocess.Popen(process.args, env=process.environment)
    restarted.files = process.files
    restarted.environment = process.environment
    wait_for_node(port)

    return restarted, f"http://127.0.0.1:{port}"


def main():
    subprocess.run(["dropdb", *ADMIN, "--if-exists", DATABASE], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["createdb", *ADMIN, DATABASE], check=True)

    if WITH_SCYLLA:
        cql(f"DROP KEYSPACE IF EXISTS {SCYLLA_KEYSPACE}")

    google = http.server.ThreadingHTTPServer(("127.0.0.1", GOOGLE_PORT), FakeGoogle)
    threading.Thread(target=google.serve_forever, daemon=True).start()
    socketserver.ThreadingTCPServer.allow_reuse_address = True
    smtp = socketserver.ThreadingTCPServer(("127.0.0.1", SMTP_PORT), FakeSmtp)
    smtp.daemon_threads = True
    threading.Thread(target=smtp.serve_forever, daemon=True).start()

    environment = {
        **os.environ,
        "DATABASE_URL": f"postgresql://postgres@localhost:5432/{DATABASE}",
        "ANTEIKU_PORT": str(PORT),
        "ANTEIKU_PUBLIC_URL": PUBLIC,
        "ANTEIKU_NODE_NAME": MAIN_NAME,
        "GOOGLE_CLIENT_ID": CLIENT_ID,
        "GOOGLE_CLIENT_SECRET": "test-secret",
        "GOOGLE_TOKEN_URL": f"http://127.0.0.1:{GOOGLE_PORT}/token",
        "ANTEIKU_LOGIN": "true",  # The .env of a developer can close signing in, the tests need it open
        # Mails go to the server of the tests, never to the real one a developer put in .env
        "ANTEIKU_SMTP_HOST": "127.0.0.1",
        "ANTEIKU_SMTP_PORT": str(SMTP_PORT),
        "ANTEIKU_SMTP_SECURITY": "none",
        "ANTEIKU_SMTP_USERNAME": "",
        "ANTEIKU_SMTP_PASSWORD": "",
        "ANTEIKU_MAIL_FROM": "Anteiku <no-reply@anteiku.test>",
        "ANTEIKU_MAIL_REPLY_TO": "support@anteiku.test",
    }

    certificate = tempfile.TemporaryDirectory()
    subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes", "-days", "1",
                    "-subj", "/CN=localhost", "-keyout", f"{certificate.name}/key.pem", "-out", f"{certificate.name}/cert.pem"],
                   check=True, stderr=subprocess.DEVNULL)

    environment.update({
        "ANTEIKU_TLS_CERT": f"{certificate.name}/cert.pem",
        "ANTEIKU_TLS_KEY": f"{certificate.name}/key.pem",
        "ANTEIKU_TLS_PORT": str(TLS_PORT),
        "ANTEIKU_TCP_PORT": str(TCP_PORT),
        "ANTEIKU_UDP_PORT": str(UDP_PORT),
        "ANTEIKU_GOSSIP_PORT": str(GOSSIP_PORT),
        "ANTEIKU_PEER_PORT": str(PEER_PORT),
        "ANTEIKU_INSECURE_NETWORK": "true",  # Every server of the tests is plain HTTP on this machine
        "ANTEIKU_SCYLLA_HOSTS": "127.0.0.1" if WITH_SCYLLA else "",
        "ANTEIKU_SCYLLA_PORT": str(SCYLLA_PORT),
        "ANTEIKU_SCYLLA_KEYSPACE": SCYLLA_KEYSPACE,
    })

    files = tempfile.TemporaryDirectory()
    environment["ANTEIKU_STORAGE_PATH"] = files.name
    cache_files = tempfile.TemporaryDirectory()
    environment["ANTEIKU_CACHE_PATH"] = cache_files.name
    environment["ANTEIKU_CACHE_MEMORY"] = "3"  # Megabytes, small enough to fill

    server_environment.update(environment)
    server = subprocess.Popen([sys.argv[1]], env=environment)

    try:
        wait_for_server()

        if os.environ.get("E2E_ONLY"):
            if os.environ["E2E_ONLY"] == "test_network":
                test_network(*test_site())  # The network needs the setup of the main first
            elif os.environ["E2E_ONLY"] == "test_docs":
                test_docs(*test_site())
            elif os.environ["E2E_ONLY"] == "test_pre_registration":
                test_pre_registration(*test_site())
            else:
                globals()[os.environ["E2E_ONLY"]]()
            print("ok")
            return

        test_accounts()
        test_mails()
        test_sql_injection()
        test_google()
        test_order()
        test_games()
        test_game_limit_race()
        test_players(*test_modules())
        test_tls()
        test_links()
        test_limits()
        test_cors()
        test_tokens()
        test_player_list()
        test_guests()
        test_player_actions()
        test_sdk_access()
        test_player_data()
        test_realtime()
        test_usage()
        test_plugins()
        test_loops()
        test_physics()
        test_rooms()
        test_webtransport()
        test_exclusive_connections()
        test_storage()
        test_cache()
        test_plugin_settings()
        admin, path = test_site()
        test_docs(admin, path)
        test_pre_registration(admin, path)
        test_network(admin, path)  # Last, the setup changes what every request sees
        print("ok")
    finally:
        server.terminate()
        server.wait()
        google.shutdown()
        time.sleep(0.2)
        subprocess.run(["dropdb", *ADMIN, "--if-exists", "--force", DATABASE], stdout=subprocess.DEVNULL)

        if WITH_SCYLLA:
            cql(f"DROP KEYSPACE IF EXISTS {SCYLLA_KEYSPACE}")


if __name__ == "__main__":
    main()
