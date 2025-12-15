"""The native SDK: its C API runs a whole session, rooms and a subscription that outlives a cut against the server."""
import json
import os
import subprocess
import tempfile
import time

from harness import *  # noqa: F401,F403

# Built with: cmake -S SDKs/native -B SDKs/native/build -G Ninja && ninja -C SDKs/native/build
BUILT = os.environ.get("ANTEIKU_E2E_NATIVE", os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../SDKs/native/build"))


def program(name):
    path = os.path.join(BUILT, f"anteiku_{name}")

    if not os.path.exists(path):
        print(f"skipped the native SDK: anteiku_{name} isn't built")
        return None

    return path


def native_game(owner, name):
    game_id = json.loads(create_game(owner, name)[2])["game"]["id"]
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for the native sdk")
    return game_id, game_detail(owner, game_id)["apiKey"]


def test_native_sdk():
    smoke = program("smoke")

    if not smoke:
        return

    owner = new_account("native.owner@example.com")
    game_id, game_key = native_game(owner, "Native Game")

    # Players write shared paths, data asks for a WebSocket so the client moves it there
    check(call("POST", "/api/game/realtime/rules", {"gameId": game_id, "defaultAccess": "public", "paths": {"rooms": "shared"}}, cookie=owner)[0] == 200, "shared rooms")
    module = {"gameId": game_id, "module": "data", "mode": "websocket", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"}
    check(call("POST", "/api/game/module", module, cookie=owner)[0] == 200, "data on a socket")

    certificate = server_environment["ANTEIKU_TLS_CERT"]

    def run(url, email, *extra):
        with tempfile.TemporaryDirectory() as folder:
            done = subprocess.run([smoke, url, game_key, email, "a good password", os.path.join(folder, "session.json"), *extra], capture_output=True, text=True, timeout=120)

        return done.returncode, (done.stdout + done.stderr).strip()

    # Plain HTTP, then TLS checked against the certificate of the test server, a whole session each time
    for url, email, extra, name in (
        (BASE, "native.http@example.com", (), "a whole session over http"),
        (f"https://localhost:{TLS_PORT}", "native.tls@example.com", (certificate,), "a whole session over tls with a trusted certificate"),
        (f"https://localhost:{TLS_PORT}", "native.insecure@example.com", ("-", "1"), "a server of the developer without a check"),
        (f"https://localhost:{TLS_PORT}", "native.untrusted@example.com", ("-", "0", "untrusted"), "a certificate nobody vouches for is refused"),
    ):
        code, output = run(url, email, *extra)
        check(code == 0 and output.endswith("ok"), f"{name}: {output}")


def test_native_rooms():
    rooms = program("rooms")

    if not rooms:
        return

    owner = new_account("native.rooms@example.com")
    check(give_plan(owner, "live") == 200, "plan for native rooms")
    game_id, game_key = native_game(owner, "Native Rooms")

    def panel(path, body):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    source = """
anteiku.on("join", function(ctx, player)
  anteiku.room.state.set("players/" .. player, { hp = 100, at = vector.create(1, 2, 3) })
end)

anteiku.on("message", function(ctx, player, message)
  if message.hit then
    local key = "players/" .. player
    local me = anteiku.room.state.get(key)
    me.hp -= message.hit
    anteiku.room.state.set(key, me)
  end

  if message.at then
    anteiku.room.send(player, { echo = message.at })
  end

  if message.done then
    anteiku.room.close({ over = true })
  end
end)
"""

    # One player is a match at once and players may open this one, the other waits for two, the last two ask for TCP and UDP
    for name, size, wait, mode in (("native_duel", 1, 0, "websocket"), ("native_pair", 2, 600, "websocket"), ("native_duel_tcp", 1, 0, "tcp"), ("native_duel_udp", 1, 0, "udp")):
        status, created = panel("templates/create", {"name": name, "source": source, "tickRate": 16, "matchSize": size, "matchWait": wait, "connection": {"mode": mode}})
        check(status == 201, f"template {name}, got {status} {created}")
        check(panel("templates/publish", {"templateId": created["id"]})[0] == 200, f"publish {name}")
        check(panel("templates/save", {"templateId": created["id"], "playersOpen": True})[0] == 200, f"players open {name}")

    certificate = server_environment["ANTEIKU_TLS_CERT"]
    secure = f"https://localhost:{TLS_PORT}"

    # TCP and UDP take their keys over TLS, the same rooms over plain HTTP stay on the WebSocket
    for url, email, extra, name in (
        (BASE, "native.room.http@example.com", (), "rooms over a websocket"),
        (secure, "native.room.tls@example.com", (certificate,), "rooms over a websocket with tls"),
        (secure, "native.room.tcp@example.com", (certificate, "tcp", "native_duel_tcp"), "rooms over tcp"),
        (secure, "native.room.udp@example.com", (certificate, "udp", "native_duel_udp"), "rooms over udp"),
        (BASE, "native.room.plain@example.com", ("-", "websocket", "native_duel_udp"), "a udp room without tls falls back to the websocket"),
    ):
        done = subprocess.run([rooms, url, game_key, email, "a good password", *extra], capture_output=True, text=True, timeout=180)
        output = (done.stdout + done.stderr).strip()
        check(done.returncode == 0 and output.endswith("ok"), f"{name}: {output}")


def test_native_links():
    links = program("links")

    if not links:
        return

    owner = new_account("native.links@example.com")
    game_id, game_key = native_game(owner, "Native Links")
    check(call("POST", "/api/game/realtime/rules", {"gameId": game_id, "defaultAccess": "public", "paths": {"rooms": "shared"}}, cookie=owner)[0] == 200, "shared rooms")

    def modules(mode, encryption):
        for module in ("data", "realtime"):
            body = {"gameId": game_id, "module": module, "mode": mode, "delivery": "reliable", "encryption": encryption, "keyExchange": "tls"}
            check(call("POST", "/api/game/module", body, cookie=owner)[0] == 200, f"{module} on {mode} with {encryption}")

    # Every cipher Mbed TLS has over both links, and one this client can't speak yet falls back to the WebSocket
    for index, (mode, encryption, expected) in enumerate((
        ("tcp", "chacha20_poly1305", "tcp"),
        ("udp", "aes_256_gcm", "udp"),
        ("udp", "aria_256_gcm", "udp"),
        ("tcp", "aes_128_gcm", "tcp"),
        ("udp", "aes_256_gcm_siv", "websocket"),
    )):
        modules(mode, encryption)
        done = subprocess.run([links, f"https://localhost:{TLS_PORT}", game_key, f"native.link{index}@example.com", "a good password", server_environment["ANTEIKU_TLS_CERT"], expected],
                              capture_output=True, text=True, timeout=120)
        output = (done.stdout + done.stderr).strip()
        check(done.returncode == 0 and output.endswith("ok"), f"modules over {mode} with {encryption}: {output}")


def test_native_reconnect(admin, path):
    live = program("live")

    if not live:
        return

    owner = new_account("native.cut@example.com")
    game_id, game_key = native_game(owner, "Native Cut")
    user_id = json.loads(call("GET", "/api/auth/me", cookie=owner)[2])["user"]["id"]

    def write(value):
        return call("POST", "/api/game/realtime/set", {"gameId": game_id, "path": "news/today", "value": value}, cookie=owner)[0]

    def hold(status):
        return call("POST", "/api/admin/users/hold", {"userId": user_id, "status": status, "days": 1 if status != "active" else None, "reason": "a test of the cut"},
                    cookie=admin, extra={"X-Anteiku-Admin": path})[0]

    check(write("before") == 200, "a value to hear")

    client = subprocess.Popen([live, BASE, game_key, "native.cut.player@example.com", "a good password", "news"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)

    try:
        check(client.stdout.readline().strip() == "ready", "the client hears the path")

        # A hold cuts every socket of the game within a few seconds, the client then knocks until it is lifted
        check(hold("suspended") == 200, "hold the owner")
        time.sleep(7)
        check(hold("active") == 200, "lift the hold")

        deadline = time.time() + 10

        while write("after") != 200 and time.time() < deadline:
            time.sleep(0.5)

        output = client.communicate(timeout=90)[0].strip()
        check(client.returncode == 0 and output.endswith("ok"), f"the subscription comes back by itself: {output}")
    finally:
        if client.poll() is None:
            client.kill()
