"""Tokens, guests and what the panel does with players, and Player Data."""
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


def b64url(text):
    return base64.urlsafe_b64decode(text + "=" * (-len(text) % 4))


def test_tokens():
    owner = new_account("token.owner@example.com")
    stranger = new_account("token.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for token tests")
    game_id = json.loads(create_game(owner, "Token Game")[2])["game"]["id"]
    other_id = json.loads(create_game(owner, "Other Token Game")[2])["game"]["id"]
    detail = game_detail(owner, game_id)
    key = {"X-Ansekai-Key": detail["apiKey"]}
    other_key = {"X-Ansekai-Key": game_detail(owner, other_id)["apiKey"]}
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
        check(claims["sub"] == session["player"]["id"] and claims["aud"] == game_id and claims["iss"] == "ansekai", f"{type} claims")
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
    key = {"X-Ansekai-Key": game_key}

    def method(name, enabled):
        check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": name, "enabled": enabled}, cookie=owner)[0] == 200, f"{name} {enabled}")

    def player(path, body=None, who=key, verb="POST"):
        status, _, text = call(verb, f"/api/players/{path}", body if verb == "POST" else None, extra=who)
        return status, json.loads(text) if text else {}

    status, body = player("guest", {})
    check(status == 403 and body["error"] == "method_disabled", "guests are off by default")
    check(game_detail(owner, game_id)["authMethods"] == {"emailPassword": False, "guest": False, "guestDays": 0, "google": False, "googleClients": []},
          "the panel sees every method, guests stay for good")

    method("guest", True)
    check(game_detail(owner, game_id)["authMethods"]["guest"] is True, "guests on")
    status, body = player("guest", {})
    check(status == 201 and body["player"]["guest"] is True and body["player"]["email"] is None and body["token"], f"a guest gets a player and a token, got {status} {body}")
    guest_id = body["player"]["id"]
    guest = {**key, "Authorization": f"Bearer {body['token']}"}
    check(player("me", who=guest, verb="GET")[1]["player"] == {"id": guest_id, "email": None, "guest": True, "verified": False}, "a guest knows who it is")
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
    check(status == 200 and body["player"] == {"id": guest_id, "email": "hero@example.com", "guest": False, "verified": False}, f"the guest is an account now, got {status} {body}")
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

    # The key of a client is no secret: one address learns whether emails have an account in the game only so often, signing in goes on
    for tries in range(101):
        status, body = player("register", {"email": "hero@example.com", "password": "a good password"})

        if status != 409:
            break

    check(status == 429 and body["error"] == "rate_limited" and body["retryAfter"] > 0 and tries < 100, f"a list of emails isn't checked, got {status} {body} after {tries}")
    check(player("upgrade", {"email": "new@example.com", "password": "a good password"}, {**key, "Authorization": f"Bearer {other['token']}"})[0] == 429,
          "upgrades count the same")
    check(player("login", {"email": "hero@example.com", "password": "a good password"})[0] == 200, "the players sign in all the same")


def test_google_players():
    owner = new_account("google.owner@example.com")
    game_id = json.loads(create_game(owner, "Google Game")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    key = {"X-Ansekai-Key": game_key}
    client = "1234-abcd.apps.googleusercontent.com"

    def method(name, enabled):
        check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": name, "enabled": enabled}, cookie=owner)[0] == 200, f"{name} {enabled}")

    def clients(ids):
        return call("POST", "/api/game/google-clients", {"gameId": game_id, "clientIds": ids}, cookie=owner)[0]

    def player(path, body=None, who=key, verb="POST"):
        status, _, text = call(verb, f"/api/players/{path}", body if verb == "POST" else None, extra=who)
        return status, json.loads(text) if text else {}

    numbers = iter(range(1, 1000))

    def claims(**changes):
        # Google makes no token twice, two of the same second would be one here
        base = {"iss": "https://accounts.google.com", "aud": client, "jti": str(next(numbers)), "sub": "google-1", "email": "Ada@Example.com", "email_verified": True,
                "iat": int(time.time()), "exp": int(time.time()) + 3600}
        return {**base, **changes}

    def google(token, who=key):
        return player("google", {"idToken": token}, who)

    good = google_id_token(claims())
    status, body = google(good)
    check(status == 403 and body["error"] == "method_disabled", "Google is off by default")

    method("google", True)
    check(google(good)[1].get("error") == "invalid_google_token", "a game without clients takes no token")

    check(clients(["not a client"]) == 400, "a client id must look like one of Google")
    check(clients([client + "'}"]) == 400, "nothing else goes into the array")
    check(clients([f"{index}-x.apps.googleusercontent.com" for index in range(11)]) == 400, "ten clients at most")
    check(clients([client, client]) == 200, "the clients are saved")
    check(game_detail(owner, game_id)["authMethods"]["googleClients"] == [client], "once each")

    status, body = google(good)
    check(status == 201 and body["player"]["email"] == "ada@example.com" and body["player"]["guest"] is False and body["token"], f"a new Google player, got {status} {body}")
    ada = body["player"]["id"]
    status, body = google(google_id_token(claims(email="ada.new@example.com")))
    check(status == 200 and body["player"]["id"] == ada, "the subject finds the player again, even with another email")
    check(player("me", who={**key, "Authorization": f"Bearer {body['token']}"}, verb="GET")[1]["player"]["id"] == ada, "its token works")

    # A token signs in once: the client that lost the answer may send it again for a moment, a copy that turns up later is refused
    check(google(good)[0] == 200, "the same token again at once")
    main_sql("UPDATE google_tokens_used SET used_at = now() - interval '3 minutes'")
    check(google(good)[1].get("error") == "invalid_google_token", "a used token later")

    # Tokens that must not pass
    other = google_key("other")
    bad = {
        "for another client": google_id_token(claims(aud="9999-zzzz.apps.googleusercontent.com")),
        "old": google_id_token(claims(exp=int(time.time()) - 10)),
        "from another issuer": google_id_token(claims(iss="https://evil.example.com")),
        "with an unverified email": google_id_token(claims(email_verified=False)),
        "without an email": google_id_token({name: value for name, value in claims().items() if name != "email"}),
        "signed by another key": google_id_token(claims(), signer=other),
        "with an unknown key": google_id_token(claims(), kid="unknown", signer=other),
        "that names HS256": google_id_token(claims(), alg="HS256"),
        "with a changed payload": good.split(".")[0] + "." + b64url_encode(json.dumps(claims(sub="google-2")).encode()) + "." + good.split(".")[2],
        "that is not a JWT": "nonsense",
    }

    for name, token in bad.items():
        status, body = google(token)
        check(status == 401 and body["error"] == "invalid_google_token", f"a token {name} is refused, got {status} {body}")

    fetches = len(google_key_fetches)
    google(google_id_token(claims(), kid="unknown-2", signer=other))
    check(len(google_key_fetches) == fetches, "an unknown key doesn't fetch again within a minute")

    # A player who registered the email gets the Google account. Nobody proved the email of the registration: someone could have registered the address
    # of another person first, so whoever had the password is signed out and the password stops working; the owner of the address goes on with Google
    method("email_password", True)
    status, body = player("register", {"email": "grace@example.com", "password": "a good password"})
    grace, early = body["player"]["id"], body["token"]
    status, body = google(google_id_token(claims(sub="google-grace", email="Grace@example.com")))
    check(status == 200 and body["player"]["id"] == grace, f"Google signs in the player of its email, got {status} {body}")
    check(player("me", who={**key, "Authorization": f"Bearer {early}"}, verb="GET")[0] == 401, "the session of the registration is closed")
    check(player("login", {"email": "grace@example.com", "password": "a good password"})[0] == 401, "and its password no longer signs in")
    check(google(google_id_token(claims(sub="google-grace", email="Grace@example.com")))[1]["player"]["id"] == grace, "Google still does")
    status, body = google(google_id_token(claims(sub="google-other", email="grace@example.com")))
    check(status == 409 and body["error"] == "email_taken", "another Google account with the same email is refused")
    status, body = player("login", {"email": "ada@example.com", "password": "a good password"})
    check(status == 401 and body["error"] == "invalid_credentials", "a Google player has no password")

    # A guest keeps its id when it adds Google
    method("guest", True)
    guest = player("guest", {})[1]
    guest_key = {**key, "Authorization": f"Bearer {guest['token']}"}
    status, body = player("upgrade", {"idToken": google_id_token(claims())}, guest_key)
    check(status == 409 and body["error"] == "google_taken", f"an account of another player can't be added, got {status} {body}")
    status, body = player("upgrade", {"idToken": google_id_token(claims(sub="google-guest", email="guest@example.com"))}, guest_key)
    check(status == 200 and body["player"] == {"id": guest["player"]["id"], "email": "guest@example.com", "guest": False, "verified": False}, f"the guest has Google now, got {status} {body}")
    status, body = google(google_id_token(claims(sub="google-guest", email="guest@example.com")))
    check(status == 200 and body["player"]["id"] == guest["player"]["id"], "and signs in with it")
    check(player("upgrade", {"idToken": "nonsense"}, guest_key)[1]["error"] == "invalid_google_token", "a wrong token is refused")

    listing = json.loads(call("GET", f"/api/game/players?id={game_id}", cookie=owner)[2])
    marked = sorted(row["email"] for row in listing["players"] if row["google"])
    check(marked == ["ada@example.com", "grace@example.com", "guest@example.com"], f"the panel marks Google players, got {marked}")

    socket_client = Socket(game_key, module="auth")
    reply = socket_client.call("auth.google", {"idToken": google_id_token(claims())})
    check(reply["status"] == 200 and reply["body"]["player"]["id"] == ada, f"Google over a WebSocket, got {reply}")
    socket_client.socket.close()

    method("google", False)
    check(google(good)[0] == 403, "Google off again")


def test_guest_cleanup():
    owner = new_account("cleanup.owner@example.com")
    stranger = new_account("cleanup.stranger@example.com")
    game_id = json.loads(create_game(owner, "Cleanup Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}

    for name in ["guest", "email_password"]:
        check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": name, "enabled": True}, cookie=owner)[0] == 200, f"{name} on")

    def new_guest():
        body = json.loads(call("POST", "/api/players/guest", {}, extra=key)[2])
        token = {**key, "Authorization": f"Bearer {body['token']}"}
        check(call("POST", "/api/data/set", {"key": "level", "value": 3}, extra=token)[0] == 200, "a guest saves")
        return body["player"]["id"], token

    def players_left():
        return {row["id"] for row in json.loads(call("GET", f"/api/game/players?id={game_id}", cookie=owner)[2])["players"]}

    def age(player_id, days):
        main_sql(f"UPDATE players SET created_at = now() - interval '{days} days', last_seen_at = now() - interval '{days} days', "
                 f"last_sign_in_at = now() - interval '{days} days' WHERE id = '{player_id}'")

    def idle(days, cookie=owner):
        status, _, text = call("GET", f"/api/game/idle-guests?id={game_id}&days={days}", cookie=cookie)
        return status, json.loads(text) if text else {}

    def cleanup(days, cookie=owner):
        return call("POST", "/api/game/guest-cleanup", {"gameId": game_id, "days": days}, cookie=cookie)[0]

    gone, _ = new_guest()
    seen, seen_token = new_guest()
    fresh, _ = new_guest()
    account = json.loads(call("POST", "/api/players/register", {"email": "kept@example.com", "password": "a good password"}, extra=key)[2])["player"]["id"]

    for player_id in [gone, seen, account]:
        age(player_id, 100)

    # A guest that plays is seen again, a session that never ends doesn't sign in again
    check(call("GET", "/api/players/me", extra=seen_token)[0] == 200, "the old guest plays")
    check(main_sql(f"SELECT last_seen_at > now() - interval '1 minute' FROM players WHERE id = '{seen}'") == "t", "a call marks the guest seen")

    # Only guests nobody saw count, an account with an email never goes
    check(idle(90) == (200, {"guests": 1}), f"one guest would go, got {idle(90)}")
    check(idle(120) == (200, {"guests": 0}), "none after more days")
    check(idle(0)[0] == 400 and idle(29)[0] == 400 and idle(3651)[0] == 400 and idle("x")[0] == 400, "days are 30 to 3650")
    check(idle(90, stranger)[0] == 404, "the count of another account's game")
    check(cleanup(29) == 400 and cleanup(3651) == 400, "a cleanup takes 30 to 3650 days")
    check(cleanup(90, stranger) == 404, "a cleanup of another account's game")

    # Nothing goes while it is off, a sweep runs at every tick of five seconds
    time.sleep(6)
    check(players_left() == {gone, seen, fresh, account}, "guests stay while the cleanup is off")

    # A locked game keeps its guests and their days start again when it comes back, a locked game takes no settings so the days go in by hand
    check(cleanup(3650) == 200 and game_detail(owner, game_id)["authMethods"]["guestDays"] == 3650, "the cleanup is on")
    main_sql(f"UPDATE games SET locked_at = now() WHERE id = '{game_id}'")
    main_sql(f"UPDATE game_tokens SET guest_days = 90 WHERE game_id = '{game_id}'")
    time.sleep(6)
    main_sql(f"UPDATE games SET locked_at = NULL WHERE id = '{game_id}'")
    check(gone in players_left(), "a locked game keeps its guests")
    check(idle(90) == (200, {"guests": 0}), "and their days count from the lock")

    # Once the lock is far behind the idle guest goes with its saves, the others stay
    main_sql(f"UPDATE game_tokens SET guests_from = now() - interval '100 days' WHERE game_id = '{game_id}'")

    for _ in range(40):
        if gone not in players_left():
            break

        time.sleep(0.25)

    check(players_left() == {seen, fresh, account}, f"only the idle guest went, left {players_left()}")
    check(main_sql(f"SELECT count(*) FROM player_data WHERE player_id = '{gone}'") == "0", "its saves went with it")

    check(cleanup(0) == 200 and game_detail(owner, game_id)["authMethods"]["guestDays"] == 0, "the cleanup is off again")
    age(fresh, 100)
    time.sleep(6)
    check(fresh in players_left(), "nothing goes once it is off")

    # Many go in steps, and a game whose guests can't go holds up no other: its rows refuse to be deleted here
    check(give_plan(owner, "live") == 200, "plan for a second game")
    stuck_id = json.loads(create_game(owner, "Stuck Game")[2])["game"]["id"]
    check(call("POST", "/api/game/auth-method", {"gameId": stuck_id, "method": "guest", "enabled": True}, cookie=owner)[0] == 200, "guests of the other game")
    main_sql(f"CREATE FUNCTION stay() RETURNS trigger AS $$ BEGIN IF OLD.game_id = '{stuck_id}' THEN RAISE EXCEPTION 'this one stays'; END IF; RETURN OLD; END $$ LANGUAGE plpgsql")
    main_sql("CREATE TRIGGER stay BEFORE DELETE ON players FOR EACH ROW EXECUTE FUNCTION stay()")

    for one, count in [(stuck_id, 3), (game_id, 140)]:
        main_sql(f"INSERT INTO players (game_id, created_at, last_seen_at, last_sign_in_at) SELECT '{one}', now() - interval '100 days', now() - interval '100 days', "
                 f"now() - interval '100 days' FROM generate_series(1, {count})")
        check(call("POST", "/api/game/guest-cleanup", {"gameId": one, "days": 90}, cookie=owner)[0] == 200, "the cleanup is on")
        main_sql(f"UPDATE game_tokens SET guests_from = now() - interval '200 days' WHERE game_id = '{one}'")

    idle_left = lambda one: int(main_sql(f"SELECT count(*) FROM players WHERE game_id = '{one}' AND email IS NULL AND last_seen_at < now() - interval '99 days'"))
    ending = time.time() + 40

    while idle_left(game_id) and time.time() < ending:
        time.sleep(0.5)

    check(idle_left(game_id) == 0, f"all idle guests go, {idle_left(game_id)} are left")
    time.sleep(6)  # At least one more sweep tries the others
    check(idle_left(stuck_id) == 3, "the ones that can't go are still there")
    main_sql("DROP TRIGGER stay ON players; DROP FUNCTION stay()")

    while idle_left(stuck_id) and time.time() < ending + 20:
        time.sleep(0.5)

    check(idle_left(stuck_id) == 0, "and go once they can")


def test_player_goes_while_it_writes():
    """Deleting players and writing their data take the same rows, whoever comes first the other one gets a plain answer."""
    owner = new_account("leaving.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for the race")
    game_id = json.loads(create_game(owner, "Race Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "guest", "enabled": True}, cookie=owner)[0] == 200, "guests")
    answers = []

    def play(number):
        for _ in range(8):
            made = json.loads(call("POST", "/api/players/guest", {}, extra=key)[2])
            who = {**key, "Authorization": f"Bearer {made['token']}"}
            gone = threading.Event()

            def write():
                turn = 0

                while not gone.is_set():
                    turn += 1
                    answers.append(call("POST", "/api/data/set", {"key": f"k{turn % 5}", "value": turn}, extra=who)[0])

            writers = [threading.Thread(target=write) for _ in range(2)]

            for writer in writers:
                writer.start()

            time.sleep(0.05)
            answers.append(call("POST", "/api/game/player/delete", {"gameId": game_id, "playerId": made["player"]["id"]}, cookie=owner)[0])
            gone.set()

            for writer in writers:
                writer.join()

    players = [threading.Thread(target=play, args=(number,)) for number in range(4)]

    for player in players:
        player.start()

    for player in players:
        player.join()

    check(set(answers) <= {200, 401, 404} and len(answers) > 100, f"no write and no delete fails for the other, got { {status: answers.count(status) for status in set(answers)} }")
    check(main_sql(f"SELECT count(*) FROM players WHERE game_id = '{game_id}'") == "0", "every player went")
    check(main_sql(f"SELECT data_bytes FROM game_storage WHERE game_id = '{game_id}'") == "0", "and the bytes of the game are back at zero")


def test_player_list():
    owner = new_account("list.owner@example.com")
    stranger = new_account("list.stranger@example.com")
    game_id = json.loads(create_game(owner, "List Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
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
    check(sorted(row) == ["activeSessions", "createdAt", "email", "google", "guest", "id", "lastSignInAt", "verified"], "a row has only these fields")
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
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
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


def test_player_data():
    owner = new_account("data.owner@example.com")
    stranger = new_account("data.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for data tests")
    game_id = json.loads(create_game(owner, "Data Game")[2])["game"]["id"]
    other_game = json.loads(create_game(owner, "Other Data")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    other_key = {"X-Ansekai-Key": game_detail(owner, other_game)["apiKey"]}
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

    # A sum past the biggest number isn't kept, a key that holds one from before doesn't close the data of the player
    check(data("increment", {"key": "huge", "by": 1.7e308}, alice)[0] == 200, "a huge number")
    check(data("increment", {"key": "huge", "by": 1.7e308}, alice)[1].get("error") == "not_a_number", "a sum no number holds")
    check(data("increment", {"key": "huge", "by": -1.7e308}, alice)[1]["entry"]["value"] == 0, "the number before stayed")
    sql(DATABASE, f"UPDATE player_data SET value = to_jsonb(1.7e308::numeric * 2) WHERE key = 'huge' AND player_id = '{alice_id}'")
    check(data("get", {"key": "huge"}, alice)[1]["entry"]["value"] is None and data("list", {}, alice)[0] == 200, "a number nobody can read comes back as null")
    check(data("increment", {"key": "huge", "by": 1}, alice)[1].get("error") == "not_a_number" and data("delete", {"key": "huge"}, alice)[0] == 200, "it doesn't grow, it can go")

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
    check(status == 200 and headers["X-Ansekai-Protocol"] == "udp", "http names the road of data")
    check("X-Ansekai-Protocol" not in call("GET", "/api/players/me", extra=alice)[1], "auth keeps its own road")

    session = open_link(key, {"module": "data"})
    token = alice["Authorization"].split(" ")[1]
    link = UdpLink(session)
    answer = link.call("data.increment", {"key": "udp", "by": 3}, token)
    check(answer["status"] == 200 and answer["body"]["entry"]["value"] == 3 and "protocol" not in answer, "data over udp")
    check(link.call("data.get", {"key": "udp"}, "wrong")["status"] == 401, "udp needs a good token")
    check(call("POST", "/api/game/module", module, cookie=owner)[0] == 200, "data back on http")
