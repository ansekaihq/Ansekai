#!/usr/bin/env python3
"""Runs the real server against a test database and a fake Google.

Usage: e2e.py path/to/anteiku
"""
import base64
import http.server
import json
import os
import re
import socket
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request

PORT = 4100
GOOGLE_PORT = 4101
BASE = f"http://127.0.0.1:{PORT}"
PUBLIC = "http://public.test"
DATABASE = "anteiku_test"
ADMIN = ["-h", "localhost", "-U", "postgres"]
CLIENT_ID = "test-client"

google_claims = {}


def jwt(claims):
    payload = base64.urlsafe_b64encode(json.dumps(claims).encode()).rstrip(b"=").decode()
    return f"e30.{payload}.signature"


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


def call(method, path, body=None, cookie=None, content_type="application/json"):
    data = json.dumps(body).encode() if body is not None else (b"" if method == "POST" else None)
    headers = {}

    if data is not None and content_type:
        headers["Content-Type"] = content_type

    if cookie:
        headers["Cookie"] = cookie

    request = urllib.request.Request(BASE + path, data=data, method=method, headers=headers)

    try:
        response = opener.open(request, timeout=5)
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


def wait_for_server():
    for _ in range(100):
        try:
            socket.create_connection(("127.0.0.1", PORT), timeout=0.2).close()
            return
        except OSError:
            time.sleep(0.05)

    check(False, "server starts")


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


def create_game(cookie, name, genre="RPG"):
    return call("POST", "/api/games", {"name": name, "genre": genre}, cookie=cookie)


def test_games():
    cookie = new_account("game.owner@example.com")

    check(call("GET", "/api/games")[0] == 401, "games need a session")
    check(call("POST", "/api/games", {"name": "x", "genre": "RPG"})[0] == 401, "creating needs a session")
    check(call("POST", "/api/plan", {"plan": "live"})[0] == 401, "plans need a session")

    me = json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]
    check(me["plan"] == "solo" and me["gameLimit"] == 1, "accounts start on solo")
    check(json.loads(call("GET", "/api/games", cookie=cookie)[2])["games"] == [], "no games at first")

    check(create_game(cookie, "   ")[0] == 400, "empty name")
    check(create_game(cookie, "x" * 61)[0] == 400, "long name")
    check(create_game(cookie, "bad\nname")[0] == 400, "control characters")
    check(create_game(cookie, "Fine", "Knitting")[0] == 400, "unknown genre")
    check(call("POST", "/api/games", {"name": "x", "genre": "RPG"}, cookie=cookie, content_type="text/plain")[0] == 400, "forms of other sites")

    status, _, text = create_game(cookie, "  Ashen Pact  ")
    check(status == 201 and json.loads(text)["game"]["name"] == "Ashen Pact", "create a game")

    status, _, text = create_game(cookie, "Second")
    check(status == 403 and "game_limit" in text, "solo limit")

    check(call("POST", "/api/plan", {"plan": "gold"}, cookie=cookie)[0] == 400, "unknown plan")
    check(call("POST", "/api/plan", {"plan": "studio"}, cookie=cookie, content_type="text/plain")[0] == 400, "plan from other sites")
    check(call("POST", "/api/plan", {"plan": "studio"}, cookie=cookie)[0] == 200, "upgrade")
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

    check(call("POST", "/api/plan", {"plan": "live"}, cookie=cookie)[0] == 200, "live plan")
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


def main():
    subprocess.run(["dropdb", *ADMIN, "--if-exists", DATABASE], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["createdb", *ADMIN, DATABASE], check=True)

    google = http.server.ThreadingHTTPServer(("127.0.0.1", GOOGLE_PORT), FakeGoogle)
    threading.Thread(target=google.serve_forever, daemon=True).start()

    environment = {
        **os.environ,
        "DATABASE_URL": f"postgresql://postgres@localhost:5432/{DATABASE}",
        "ANTEIKU_PORT": str(PORT),
        "ANTEIKU_PUBLIC_URL": PUBLIC,
        "GOOGLE_CLIENT_ID": CLIENT_ID,
        "GOOGLE_CLIENT_SECRET": "test-secret",
        "GOOGLE_TOKEN_URL": f"http://127.0.0.1:{GOOGLE_PORT}/token",
    }

    server = subprocess.Popen([sys.argv[1]], env=environment)

    try:
        wait_for_server()
        test_accounts()
        test_sql_injection()
        test_google()
        test_order()
        test_games()
        test_game_limit_race()
        print("ok")
    finally:
        server.terminate()
        server.wait()
        google.shutdown()
        time.sleep(0.2)
        subprocess.run(["dropdb", *ADMIN, "--if-exists", "--force", DATABASE], stdout=subprocess.DEVNULL)


if __name__ == "__main__":
    main()
