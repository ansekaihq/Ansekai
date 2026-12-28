"""Games and their modules, and the players of a game."""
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
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    account = {"email": "Hero@Example.com", "password": "a good password"}

    def player(path, body, extra=key):
        return call("POST", f"/api/players/{path}", body, extra=extra)

    check(player("register", account)[0] == 403, "method is off")
    check(player("login", account)[0] == 403, "login is off too")

    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "turn method on")

    check(player("register", account, {})[0] == 401, "no key")
    check(player("register", account, {"X-Ansekai-Key": "wrong"})[0] == 401, "wrong key")
    check(player("register", account, {"X-Ansekai-Key": "wr\xf6ng"})[0] == 401 and call("GET", "/api/content", extra={"X-Ansekai-Key": "wr\xf6ng"})[0] == 401, "a key with a letter no key has is a wrong one too")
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
    other_key = {"X-Ansekai-Key": game_detail(owner, other_id)["apiKey"]}
    check(call("GET", "/api/players/me", extra={**other_key, "Authorization": second["Authorization"]})[0] == 401, "token works in one game")

    call("POST", "/api/game/auth-method", {"gameId": other_id, "method": "email_password", "enabled": True}, cookie=owner)
    check(call("POST", "/api/players/login", account, extra=other_key)[0] == 401, "accounts are per game")
    check(call("POST", "/api/players/register", account, extra=other_key)[0] == 201, "one email can join two games")

    check(call("POST", "/api/players/logout", extra=second)[0] == 200, "player logout")
    check(call("GET", "/api/players/me", extra=second)[0] == 401, "player session is closed")
    check(call("GET", "/api/players/me", extra=token)[0] == 200, "other player session stays")

    call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": False}, cookie=owner)
    check(player("login", account)[0] == 403, "turning off stops logins")


def test_sdk_access():
    owner = new_account("sdk.owner@example.com")
    game_id = json.loads(create_game(owner, "Sdk Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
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
