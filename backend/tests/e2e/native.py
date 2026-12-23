"""The native SDK: its C API runs a whole session, rooms and a subscription that outlives a cut against the server."""
import json
import os
import re
import shutil
import socket
import subprocess
import tempfile
import time

import worlds
from harness import *  # noqa: F401,F403

# Built with: cmake -S SDKs/native -B SDKs/native/build -G Ninja && ninja -C SDKs/native/build
BUILT = os.environ.get("ANSEKAI_E2E_NATIVE", os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../SDKs/native/build"))

# What the templates of the SDK tests say about the objects their players make, the server checks them with it
SYNC_OBJECTS = [{"prefab": "Hero", "center": [0, 0.9, 0], "maxSpeed": 8}, {"prefab": "res://test/hero.tscn", "center": [0, 0.9, 0], "maxSpeed": 6},
                {"prefab": "Crate", "shape": {"kind": "box", "size": [1, 1, 1]}, "center": [0, 0.5, 0]},
                {"prefab": "res://cube.tscn", "shape": {"kind": "box", "size": [1, 1, 1]}, "center": [0, 0.5, 0], "maxSpeed": 11}]

PICKED_PORT = str(PORT + 60)  # An openssl s_server that shows which groups a client asks for


def program(name):
    path = os.path.join(BUILT, f"ansekai_{name}")

    if not os.path.exists(path):
        print(f"skipped the native SDK: ansekai_{name} isn't built")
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

    content = {"gameId": game_id, "languages": ["en", "tr"], "texts": {"menu.play": {"en": "Play", "tr": "Oyna"}}}
    check(call("POST", "/api/game/content/save", content, cookie=owner)[0] == 200 and call("POST", "/api/game/content/publish", {"gameId": game_id}, cookie=owner)[0] == 200,
          "content for the native sdk")

    certificate = server_environment["ANSEKAI_TLS_CERT"]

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
ansekai.on("join", function(ctx, player)
  ansekai.room.state.set("players/" .. player, { hp = 100, at = vector.create(1, 2, 3) })
end)

ansekai.on("message", function(ctx, player, message)
  if message.hit then
    local key = "players/" .. player
    local me = ansekai.room.state.get(key)
    me.hp -= message.hit
    ansekai.room.state.set(key, me)
  end

  if message.at then
    ansekai.room.send(player, { echo = message.at })
  end

  if message.done then
    ansekai.room.close({ over = true })
  end
end)
"""

    # One player is a match at once and players may open this one, the other waits for two, the rest ask for TCP, UDP and WebTransport, one with ML-KEM
    templates = (
        ("native_duel", 1, 0, {"mode": "websocket"}),
        ("native_pair", 2, 600, {"mode": "websocket"}),
        ("native_duel_tcp", 1, 0, {"mode": "tcp"}),
        ("native_duel_udp", 1, 0, {"mode": "udp"}),
        ("native_duel_kem", 1, 0, {"mode": "udp", "encryption": "aes_256_gcm_siv", "keyExchange": "ml_kem_768"}),
        ("native_duel_wt", 1, 0, {"mode": "webtransport"}),
    )

    for name, size, wait, connection in templates:
        status, created = panel("templates/create", {"name": name, "source": source, "tickRate": 16, "matchSize": size, "matchWait": wait, "connection": connection})
        check(status == 201, f"template {name}, got {status} {created}")
        check(panel("templates/publish", {"templateId": created["id"]})[0] == 200, f"publish {name}")
        check(panel("templates/save", {"templateId": created["id"], "playersOpen": True})[0] == 200, f"players open {name}")

    certificate = server_environment["ANSEKAI_TLS_CERT"]
    secure = f"https://localhost:{TLS_PORT}"

    # TCP and UDP take their keys over TLS, the same rooms over plain HTTP stay on the WebSocket
    for url, email, extra, name in (
        (BASE, "native.room.http@example.com", (), "rooms over a websocket"),
        (secure, "native.room.tls@example.com", (certificate,), "rooms over a websocket with tls"),
        (secure, "native.room.tcp@example.com", (certificate, "tcp", "native_duel_tcp"), "rooms over tcp"),
        (secure, "native.room.udp@example.com", (certificate, "udp", "native_duel_udp"), "rooms over udp"),
        (secure, "native.room.kem@example.com", (certificate, "udp", "native_duel_kem"), "rooms over udp with ml-kem and aes-gcm-siv"),
        (secure, "native.room.wt@example.com", (certificate, "webtransport", "native_duel_wt"), "rooms over webtransport"),
        (BASE, "native.room.plain@example.com", ("-", "websocket", "native_duel_udp"), "a udp room without tls falls back to the websocket"),
    ):
        done = subprocess.run([rooms, url, game_key, email, "a good password", *extra], capture_output=True, text=True, timeout=180)
        output = (done.stdout + done.stderr).strip()
        check(done.returncode == 0 and output.endswith("ok"), f"{name}: {output or f'exit {done.returncode}'}")


def test_native_sync():
    """Synced objects through the C API: a hero walks to a wall and through it, another player draws it from the snapshots."""
    sync = program("sync")

    if not sync:
        return

    owner = new_account("native.sync@example.com")
    check(give_plan(owner, "live") == 200, "plan for native sync")
    game_id, game_key = native_game(owner, "Native Sync")
    world = worlds.upload_world(owner, game_id, worlds.arena(5), "Arena")["world"]
    certificate = server_environment["ANSEKAI_TLS_CERT"]
    secure = f"https://localhost:{TLS_PORT}"

    def panel(path, body):
        status, _, text = call("POST", f"/api/game/rooms/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    # Moves go as inputs: a frame on a WebSocket, a datagram of WebTransport, a sealed packet of UDP
    for mode, url, extra in (("websocket", BASE, ()), ("webtransport", secure, (certificate, "webtransport")), ("udp", secure, (certificate, "udp"))):
        status, made = panel("templates/create", {"name": f"sync_{mode}", "tickRate": 32, "connection": {"mode": mode}})
        check(status == 201, f"a template over {mode}, got {status} {made}")
        check(panel("templates/save", {"templateId": made["id"], "worldId": world["id"], "syncObjects": [{"prefab": "Hero", "center": [0, 0.9, 0], "maxSpeed": 8}]})[0] == 200 and panel("templates/publish", {"templateId": made["id"]})[0] == 200,
              f"its world, {mode}")
        room = panel("open", {"template": f"sync_{mode}"})[1]["id"]
        done = subprocess.run([sync, url, game_key, room, f"native.sync.a.{mode}@example.com", f"native.sync.b.{mode}@example.com", "a good password",
                               *(extra or ("-", mode))], capture_output=True, text=True, timeout=120)
        output = (done.stdout + done.stderr).strip()
        check(done.returncode == 0 and output.endswith("ok"), f"synced objects over {mode}: {output or f'exit {done.returncode}'}")

    # UDP that loses a quarter of what the client receives: a spawn, a correction and a despawn may each get lost, and come again another way
    faults = os.path.join(BUILT, "libansekai_netfault.so")

    if os.path.exists(faults):
        room = panel("open", {"template": "sync_udp"})[1]["id"]
        lossy = {**os.environ, "LD_PRELOAD": faults, "ANSEKAI_TEST_UDP_LOSS": "0.25"}
        done = subprocess.run([sync, secure, game_key, room, "native.sync.a.lossy@example.com", "native.sync.b.lossy@example.com", "a good password", certificate, "udp"],
                              capture_output=True, text=True, timeout=180, env=lossy)
        output = (done.stdout + done.stderr).strip()
        check(done.returncode == 0 and output.endswith("ok"), f"synced objects over udp that loses a quarter: {output or f'exit {done.returncode}'}")


def test_native_links():
    links = program("links")

    if not links:
        return

    owner = new_account("native.links@example.com")
    game_id, game_key = native_game(owner, "Native Links")
    check(call("POST", "/api/game/realtime/rules", {"gameId": game_id, "defaultAccess": "public", "paths": {"rooms": "shared"}}, cookie=owner)[0] == 200, "shared rooms")

    def modules(mode, encryption, exchange="tls"):
        for module in ("data", "realtime"):
            body = {"gameId": game_id, "module": module, "mode": mode, "delivery": "reliable", "encryption": encryption, "keyExchange": exchange}
            check(call("POST", "/api/game/module", body, cookie=owner)[0] == 200, f"{module} on {mode} with {encryption}")

    ciphers = ("chacha20_poly1305", "aes_256_gcm", "aes_128_gcm", "aria_256_gcm", "aes_256_gcm_siv", "aes_128_gcm_siv")

    # Every cipher of the server over both links with keys of TLS, then every level of ML-KEM, then WebTransport whose TLS is the one of QUIC
    runs = [(mode, encryption, "tls", mode) for encryption in ciphers for mode in ("tcp", "udp")]
    runs += [("udp", "chacha20_poly1305", "ml_kem_512", "udp"), ("tcp", "aes_256_gcm_siv", "ml_kem_768", "tcp"), ("udp", "aria_256_gcm", "ml_kem_1024", "udp")]
    runs += [("webtransport", "chacha20_poly1305", "tls", "webtransport")]

    for index, (mode, encryption, exchange, expected) in enumerate(runs):
        modules(mode, encryption, exchange)
        done = subprocess.run([links, f"https://localhost:{TLS_PORT}", game_key, f"native.link{index}@example.com", "a good password", server_environment["ANSEKAI_TLS_CERT"], expected],
                              capture_output=True, text=True, timeout=120)
        output = (done.stdout + done.stderr).strip()
        check(done.returncode == 0 and output.endswith("ok"), f"modules over {mode} with {encryption}: {output}")

    # UDP can't open without TLS, the module only takes UDP and what it names for browsers: the client takes that and is let in
    for module in ("data", "realtime"):
        body = {"gameId": game_id, "module": module, "mode": "udp", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls", "exclusive": True, "browser": ["websocket"]}
        check(call("POST", "/api/game/module", body, cookie=owner)[0] == 200, f"{module} only on udp with the websocket for browsers")

    done = subprocess.run([links, BASE, game_key, "native.link.fallback@example.com", "a good password", "-", "websocket"], capture_output=True, text=True, timeout=120)
    output = (done.stdout + done.stderr).strip()
    check(done.returncode == 0 and output.endswith("ok"), f"a udp module that can't open takes what it names for browsers: {output}")


def test_native_faults():
    """A network that fails in ways a test can't wait for: a name that never resolves and ports that refuse, made by a library of the tests."""
    faults = os.path.join(BUILT, "libansekai_netfault.so")
    dns = program("dns")
    links = program("links")

    if not dns or not links or not os.path.exists(faults):
        print("skipped the faults of the native SDK: they need its Linux build")
        return

    # A lookup that hangs ends with a timeout of the call, it never holds a thread of the client
    done = subprocess.run([dns, f"http://server.slow:{PORT}", "any key"], capture_output=True, text=True, timeout=60, env={**os.environ, "LD_PRELOAD": faults})
    output = (done.stdout + done.stderr).strip()
    check(done.returncode == 0 and output.endswith("ok"), f"a name that never resolves times out: {output}")

    owner = new_account("native.faults@example.com")
    game_id, game_key = native_game(owner, "Native Faults")
    check(call("POST", "/api/game/realtime/rules", {"gameId": game_id, "defaultAccess": "public", "paths": {"rooms": "shared"}}, cookie=owner)[0] == 200, "shared rooms")
    blocked = {**os.environ, "LD_PRELOAD": faults, "ANSEKAI_TEST_BLOCKED_PORTS": f"{TCP_PORT},{UDP_PORT}"}

    # The network refuses TCP and UDP Self, the client takes the browser modes of the module in their order
    for index, (browser, expected) in enumerate(((["webtransport", "websocket"], "webtransport"), (["websocket"], "websocket"))):
        for module in ("data", "realtime"):
            body = {"gameId": game_id, "module": module, "mode": "udp", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls", "exclusive": True, "browser": browser}
            check(call("POST", "/api/game/module", body, cookie=owner)[0] == 200, f"{module} only on udp, {browser} for browsers")

        done = subprocess.run([links, f"https://localhost:{TLS_PORT}", game_key, f"native.fault{index}@example.com", "a good password", server_environment["ANSEKAI_TLS_CERT"], expected],
                              capture_output=True, text=True, timeout=120, env=blocked)
        output = (done.stdout + done.stderr).strip()
        check(done.returncode == 0 and output.endswith("ok"), f"udp is refused and {browser} stand in, {expected} first: {output}")

    # The UDP packets come from another address than the call that made the session, like a phone that left its Wi-Fi:
    # the server sends little there until the SDK sends its probe back, then everything goes on
    for module in ("data", "realtime"):
        body = {"gameId": game_id, "module": module, "mode": "udp", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"}
        check(call("POST", "/api/game/module", body, cookie=owner)[0] == 200, f"{module} on udp for a new address")

    moved = {**os.environ, "LD_PRELOAD": faults, "ANSEKAI_TEST_UDP_FROM": "127.0.0.2"}
    done = subprocess.run([links, f"https://localhost:{TLS_PORT}", game_key, "native.moved@example.com", "a good password", server_environment["ANSEKAI_TLS_CERT"], "udp"],
                          capture_output=True, text=True, timeout=120, env=moved)
    output = (done.stdout + done.stderr).strip()
    check(done.returncode == 0 and output.endswith("ok"), f"udp from a new address proves it with the probe: {output}")


def test_native_tls():
    """The TLS of the SDK offers X25519MLKEM768 first, takes X25519 where a server lacks it and TLS 1.2 where a server is old."""
    tool = os.path.join(BUILT, "ansekai_tls_group")

    if not os.path.exists(tool):
        print("skipped the TLS of the native SDK: ansekai_tls_group isn't built")
        return

    certificate = server_environment["ANSEKAI_TLS_CERT"]
    key = server_environment["ANSEKAI_TLS_KEY"]

    def group(*args):
        done = subprocess.run([tool, *args], capture_output=True, text=True, timeout=30)
        return (done.stdout + done.stderr).strip()

    # Servers of openssl that take only some groups or only an old version, the second connection is the one TLS 1.2 opens again
    for options, expected in ((["-tls1_3", "-groups", "X25519MLKEM768"], "X25519MLKEM768"), (["-tls1_3", "-groups", "X25519"], "x25519"), (["-tls1_2"], "TLS 1.2")):
        server = subprocess.Popen(["openssl", "s_server", "-quiet", "-naccept", "2", "-accept", PICKED_PORT, "-cert", certificate, "-key", key, *options],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

        try:
            time.sleep(0.6)
            got = group("tls", "localhost", PICKED_PORT, certificate)
            check(got == expected, f"a server with {' '.join(options)} agrees on {expected}, got {got}")
        finally:
            server.kill()
            server.wait()

    check(group("tls", "localhost", str(TLS_PORT), "-").startswith("FAILED certificate_error"), "a certificate nobody vouches for is still refused")

    # insecure_tls is for a server on this machine: the same server by an address of the network is checked, on TLS 1.3 and on TLS 1.2
    # The address this machine reaches the network from, a socket of UDP sends nothing to find it
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
            probe.connect(("192.0.2.1", 9))
            outside = probe.getsockname()[0]
    except OSError:
        outside = None

    outside = None if not outside or outside.startswith("127.") else outside

    for options, expected in ((["-tls1_3"], "X25519MLKEM768"), (["-tls1_2"], "TLS 1.2")):
        server = subprocess.Popen(["openssl", "s_server", "-quiet", "-naccept", "6", "-accept", PICKED_PORT, "-cert", certificate, "-key", key, *options],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

        try:
            time.sleep(0.6)
            got = group("tls", "127.0.0.1", PICKED_PORT, "insecure")
            check(got == expected, f"insecure takes a server on this machine with {' '.join(options)}, got {got}")

            if outside:
                got = group("tls", outside, PICKED_PORT, "insecure")
                check(got.startswith("FAILED certificate_error"), f"insecure doesn't reach {outside} with {' '.join(options)}, got {got}")
        finally:
            server.kill()
            server.wait()

    # A second connection comes back with the ticket of the first, without the certificate and still with the hybrid, a server without tickets gets a whole handshake
    for options, expected in ((["-tls1_3", "-groups", "X25519MLKEM768"], "X25519MLKEM768 resumed"), (["-tls1_3", "-groups", "X25519MLKEM768", "-num_tickets", "0"], "X25519MLKEM768 full")):
        server = subprocess.Popen(["openssl", "s_server", "-quiet", "-naccept", "2", "-accept", PICKED_PORT, "-cert", certificate, "-key", key, *options],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

        try:
            time.sleep(0.6)
            got = group("tls", "localhost", PICKED_PORT, certificate, "twice")
            check(got == expected, f"a server with {' '.join(options)} gives {expected}, got {got}")
        finally:
            server.kill()
            server.wait()

    # The server of Ansekai takes the hybrid on HTTPS and on the QUIC of WebTransport
    owner = new_account("native.tls@example.org")
    game_id, game_key = native_game(owner, "Native TLS")
    check(group("tls", "localhost", str(TLS_PORT), certificate) == "X25519MLKEM768", "HTTPS of the server agrees on X25519MLKEM768")
    got = group("tls", "localhost", str(TLS_PORT), certificate, "twice")
    check(got == "X25519MLKEM768 resumed", f"HTTPS of the server takes the client back with its ticket, got {got}")
    got = group("quic", "localhost", str(TLS_PORT), certificate, f"/api/webtransport?key={game_key}&module=data")
    check(got == "X25519MLKEM768", f"WebTransport of the server agrees on X25519MLKEM768, got {got}")
    got = group("quic", "localhost", str(TLS_PORT), certificate, f"/api/webtransport?key={game_key}&module=data", "twice")
    check(got == "X25519MLKEM768 resumed", f"WebTransport of the server takes the client back with its ticket, got {got}")


def test_native_files():
    """Files of storage through the C API: bytes go over HTTP even when storage takes only a WebSocket and the game ships no Web SDK."""
    files = program("files")

    if not files:
        return

    owner = new_account("native.files@example.org")
    game_id, game_key = native_game(owner, "Native Files")
    certificate = server_environment["ANSEKAI_TLS_CERT"]

    check(call("POST", "/api/game/sdks", {"gameId": game_id, "sdks": ["native"]}, cookie=owner)[0] == 200, "the game ships only the native sdk")
    check(call("POST", "/api/game/sdks", {"gameId": game_id, "sdks": ["unreal"]}, cookie=owner)[0] == 400, "an sdk that doesn't exist yet can't be turned on")
    check(game_detail(owner, game_id)["sdks"] == ["native"], "the sdks of the game")

    settings = {"gameId": game_id, "playerUploads": True, "maxFileSize": 10000000, "defaultAccess": "private", "maxFilesPerPlayer": 100}
    check(call("POST", "/api/game/storage/settings", settings, cookie=owner)[0] == 200, "players upload")
    module = {"gameId": game_id, "module": "storage", "mode": "websocket", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls", "exclusive": True}
    check(call("POST", "/api/game/module", module, cookie=owner)[0] == 200, "storage takes only a websocket")

    # Without the Web SDK an only connection refuses the other calls of storage over HTTP
    status, _, body = call("POST", "/api/storage/list", {}, extra={"X-Ansekai-Key": game_key})
    check(status == 403 and json.loads(body).get("error") == "wrong_connection", f"storage.list over http is refused: {status} {body}")

    secure = f"https://localhost:{TLS_PORT}"
    check(give_plan(owner, "live") == 200, "plan for WebTransport")

    # Over HTTP, then on a WebSocket of their own, then on streams of WebTransport, storage asks for each in turn
    # The panel can send files on another road than the calls: WebTransport then takes a session of its own for files
    for mode, road, url, email, ca in (("http", None, BASE, "native.files.http@example.com", "-"), ("http", None, secure, "native.files.tls@example.com", certificate),
                                       ("websocket", None, BASE, "native.files.ws@example.com", "-"), ("websocket", None, secure, "native.files.wss@example.com", certificate),
                                       ("webtransport", None, secure, "native.files.wt@example.com", certificate), ("http", "webtransport", secure, "native.files.own@example.com", certificate),
                                       ("http", "websocket", BASE, "native.files.road@example.com", "-"), ("websocket", "http", BASE, "native.files.back@example.com", "-")):
        module["mode"] = mode
        check(call("POST", "/api/game/module", module, cookie=owner)[0] == 200, f"storage takes {mode}")
        check(call("POST", "/api/game/storage/settings", {**settings, **({"fileRoad": road} if road else {})}, cookie=owner)[0] == 200, f"files on {road or 'auto'}")

        with tempfile.TemporaryDirectory() as folder:
            done = subprocess.run([files, url, game_key, email, "a good password", ca, folder, mode], capture_output=True, text=True, timeout=180)
            output = (done.stdout + done.stderr).strip()

        check(done.returncode == 0 and output.endswith("ok"), f"files over {mode} at {url.split(':')[0]}: {output}")

    # The docs have a page for the native SDK, the introduction points at it
    status, _, text = call("GET", "/api/docs/page?slug=native-sdk")
    check(status == 200 and "ansekai_upload_file" in text and "X25519MLKEM768" in text, f"the docs explain the native sdk, got {status}")
    check("(native-sdk)" in call("GET", "/api/docs/page?slug=introduction")[2], "the introduction points at the native sdk")
    check("ansekai_timeline_sample" in text and "ansekai_on_assigned" in text and "path.part.etag" in call("GET", "/api/docs/page?slug=native-sdk")[2], "the docs name the timeline, assigned rooms and downloads that go on")


def test_native_timeline():
    """The timeline of the C API blends snapshots of a room, angles the short way."""
    timeline = program("timeline")

    if not timeline:
        return

    done = subprocess.run([timeline], capture_output=True, text=True, timeout=30)
    check(done.returncode == 0 and done.stdout.strip() == "ok", f"the timeline, got {(done.stdout + done.stderr).strip()}")


def test_godot():
    """The plugin for Godot in a real Godot without a screen: a guest, data with a Vector3, realtime, files, a cancel, a room with its state, an exported world and synced bodies."""
    godot = os.environ.get("ANSEKAI_E2E_GODOT")
    demo = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "SDKs", "godot", "demo")

    if not godot or not os.path.exists(godot) or not os.listdir(os.path.join(demo, "addons", "ansekai", "bin")):
        # CI builds both, a missing one there is a failure and not a skip
        check(not os.environ.get("ANSEKAI_E2E_REQUIRE_GODOT"), "Godot and its plugin are there")
        print("skipped Godot: ANSEKAI_E2E_GODOT names no Godot or the plugin isn't built")
        return

    owner = new_account("godot.owner@example.com")
    game_id, game_key = native_game(owner, "Godot Game")
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "guest", "enabled": True}, cookie=owner)[0] == 200, "guests for Godot")
    check(call("POST", "/api/game/realtime/rules", {"gameId": game_id, "defaultAccess": "public", "paths": {"godot": "shared"}}, cookie=owner)[0] == 200, "realtime for Godot")
    check(call("POST", "/api/game/storage/settings", {"gameId": game_id, "playerUploads": True, "maxFileSize": 10000000, "defaultAccess": "private", "maxFilesPerPlayer": 100},
               cookie=owner)[0] == 200, "files for Godot")

    source = """
ansekai.on("join", function(ctx, player)
  ansekai.room.state.set("players/" .. player, { at = vector.create(1, 2, 3) })
end)

ansekai.on("message", function(ctx, player, message)
end)
"""
    status, _, text = call("POST", "/api/game/rooms/templates/create", {"gameId": game_id, "name": "godot_room", "source": source, "matchSize": 1}, cookie=owner)
    check(status == 201, f"a room for Godot, got {status} {text}")
    check(call("POST", "/api/game/rooms/templates/publish", {"gameId": game_id, "templateId": json.loads(text)["id"]}, cookie=owner)[0] == 200, "publish it")

    content = {"gameId": game_id, "languages": ["en", "tr"], "texts": {"menu.play": {"en": "Play", "tr": "Oyna"}, "shop.buy": {"en": "Buy for {price}", "tr": "{price} altına al"}},
               "config": {"shop.gems": {"type": "int", "value": 120}, "match.seconds": {"type": "float", "value": 90.0}}}
    check(call("POST", "/api/game/content/save", content, cookie=owner)[0] == 200 and call("POST", "/api/game/content/publish", {"gameId": game_id}, cookie=owner)[0] == 200,
          "content for Godot")

    # A world whose wall has its near face at x 4.5 for synced bodies, and a deploy key the exporter of the editor writes worlds with
    check(give_plan(owner, "live") == 200, "room for the worlds of Godot")
    world = worlds.upload_world(owner, game_id, worlds.arena(5), "Godot Wall")["world"]
    status, _, text = call("POST", "/api/game/rooms/templates/create", {"gameId": game_id, "name": "godot_sync", "source": source, "tickRate": 32}, cookie=owner)
    check(status == 201, f"template godot_sync, got {status} {text}")
    sync_template = json.loads(text)["id"]
    check(call("POST", "/api/game/rooms/templates/save", {"gameId": game_id, "templateId": sync_template, "worldId": world["id"], "playersOpen": True, "syncObjects": SYNC_OBJECTS}, cookie=owner)[0] == 200 and
          call("POST", "/api/game/rooms/templates/publish", {"gameId": game_id, "templateId": sync_template}, cookie=owner)[0] == 200, "godot_sync with its world")
    ball_world = worlds.upload_world(owner, game_id, worlds.world_file_with_objects(
        [{"name": "Floor", "position": [0, -0.5, 0], "shape": {"type": "box", "halfExtents": [30, 0.5, 30]}}],
        [{"key": "ball", "position": [0, 0.5, 0], "motion": "dynamic", "shape": {"type": "sphere", "radius": 0.5}}]), "Godot Ball")["world"]
    status, _, text = call("POST", "/api/game/rooms/templates/create", {"gameId": game_id, "name": "godot_objects", "source": source, "tickRate": 32}, cookie=owner)
    check(status == 201, f"template godot_objects, got {status} {text}")
    objects_template = json.loads(text)["id"]
    check(call("POST", "/api/game/rooms/templates/save", {"gameId": game_id, "templateId": objects_template, "worldId": ball_world["id"], "playersOpen": True, "syncObjects": SYNC_OBJECTS}, cookie=owner)[0] == 200 and
          call("POST", "/api/game/rooms/templates/publish", {"gameId": game_id, "templateId": objects_template}, cookie=owner)[0] == 200, "godot_objects with its ball")
    status, _, text = call("POST", "/api/deploy-keys/create", {"gameId": game_id, "name": "godot export", "scopes": ["read", "write"]}, cookie=owner)
    check(status in (200, 201), f"a deploy key for the exporter of Godot, got {status} {text}")

    # The first run imports the project, that is when Godot finds the plugin
    subprocess.run([godot, "--headless", "--path", demo, "--import"], capture_output=True, text=True, timeout=300)
    done = subprocess.run([godot, "--headless", "--path", demo, "--script", "res://test/e2e.gd", "--", BASE, game_key, "godot_room", game_id, json.loads(text)["secret"], "godot_sync",
                           "godot_objects"],
                          capture_output=True, text=True, timeout=240)
    output = (done.stdout + done.stderr).strip()

    check(done.returncode == 0 and "\nok" in "\n" + done.stdout and "SCRIPT ERROR" not in output, f"Godot plays, got {output[-2000:]}")

    # Cube Party, the demo: its arena exported from main.tscn as the world of its template, then played by a guest
    with open(os.path.join(demo, "cubes.luau")) as code, open(os.path.join(demo, "cubes.kumi.json")) as graph:
        body = {"gameId": game_id, "name": "cubes", "source": code.read(), "graph": json.load(graph), "tickRate": 16, "maxPlayers": 16, "emptyClose": 60, "playersOpen": True}

    status, _, made = call("POST", "/api/game/rooms/templates/create", body, cookie=owner)
    check(status == 201, f"the cubes template, got {status} {made}")

    def party(*args):
        try:
            run = subprocess.run([godot, "--headless", "--path", demo, "--script", "res://test/party.gd", "--", *args], capture_output=True, text=True, timeout=120)
        except subprocess.TimeoutExpired as late:
            check(False, f"Cube Party {args[0]} ended in time, got {((late.stdout or b'').decode() + (late.stderr or b'').decode())[-2000:]}")

        output = (run.stdout + run.stderr).strip()
        check(run.returncode == 0 and "\nok" in "\n" + run.stdout and "SCRIPT ERROR" not in output, f"Cube Party {args[0]}, got {output[-2000:]}")
        return run.stdout

    arena = re.search(r"world ([0-9a-f-]{36})", party("export", BASE, game_id, json.loads(text)["secret"])).group(1)
    check(call("POST", "/api/game/rooms/templates/save", {"gameId": game_id, "templateId": json.loads(made)["id"], "worldId": arena, "syncObjects": SYNC_OBJECTS}, cookie=owner)[0] == 200 and
          call("POST", "/api/game/rooms/templates/publish", {"gameId": game_id, "templateId": json.loads(made)["id"]}, cookie=owner)[0] == 200, "cubes with the arena")
    party("play", BASE, game_key)


def test_unity():
    """The core of the Unity package, built with dotnet outside the editor, against the real native SDK and this server."""
    dotnet = os.environ.get("ANSEKAI_E2E_DOTNET") or shutil.which("dotnet")
    project = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "SDKs", "unity", "Tests~", "Core.Tests")
    library = os.path.join(BUILT, "libansekai.so")

    if not dotnet or not os.path.exists(project) or not os.path.exists(library):
        # CI builds both, a missing one there is a failure and not a skip
        check(not os.environ.get("ANSEKAI_E2E_REQUIRE_UNITY"), "dotnet, the Unity package and the native library are there")
        print("skipped Unity: no dotnet, no package or libansekai isn't built")
        return

    owner = new_account("unity.owner@example.com")
    check(give_plan(owner, "live") == 200, "room for the games and their rooms")
    game_id, game_key = native_game(owner, "Unity Game")
    check(call("POST", "/api/game/sdks", {"gameId": game_id, "sdks": ["web", "unity", "unity-webgl"]}, cookie=owner)[0] == 200, "Unity and its WebGL builds on for its game")
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "guest", "enabled": True}, cookie=owner)[0] == 200, "guests for Unity")
    check(call("POST", "/api/game/realtime/rules", {"gameId": game_id, "defaultAccess": "public", "paths": {"unity": "shared"}}, cookie=owner)[0] == 200, "shared paths for Unity")
    plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "unity_sum",
                                                                  "source": "ansekai.rpc('unity_sum', function(ctx, params) return { total = params.a + params.b } end, { public = true })"}, cookie=owner)[2])["id"]
    check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)[0] == 200, "a plugin for Unity")
    check(call("POST", "/api/game/storage/settings", {"gameId": game_id, "playerUploads": True, "maxFileSize": 100000000, "defaultAccess": "private", "maxFilesPerPlayer": 100},
               cookie=owner)[0] == 200, "files for Unity")
    content = {"gameId": game_id, "languages": ["en", "tr"], "texts": {"menu.play": {"en": "Play", "tr": "Oyna"}, "shop.buy": {"en": "Buy for {price}", "tr": "{price} altına al"}},
               "config": {"shop.gems": {"type": "int", "value": 120}, "match.seconds": {"type": "float", "value": 90.5}, "event.winter": {"type": "bool", "value": True}}}
    check(call("POST", "/api/game/content/save", content, cookie=owner)[0] == 200 and call("POST", "/api/game/content/publish", {"gameId": game_id}, cookie=owner)[0] == 200,
          "content for Unity")

    # One player is a match at once, the other template waits for two, players may open both
    room_source = """
ansekai.on("join", function(ctx, player)
  ansekai.room.state.set("players/" .. player, { hp = 100, at = vector.create(1, 2, 3) })
end)

ansekai.on("message", function(ctx, player, message)
  if message.hit then
    local key = "players/" .. player
    local me = ansekai.room.state.get(key)
    me.hp -= message.hit
    ansekai.room.state.set(key, me)
  end

  if message.at then
    ansekai.room.send(player, { echo = message.at })
  end

  if message.done then
    ansekai.room.close({ over = true })
  end
end)
"""

    # The rest ask for the other connections a room can have, TCP and UDP and WebTransport take their keys over TLS
    for template, size, wait, connection in (("unity_duel", 1, 0, {"mode": "websocket"}), ("unity_pair", 2, 600, {"mode": "websocket"}),
                                             ("unity_duel_tcp", 1, 0, {"mode": "tcp"}), ("unity_duel_udp", 1, 0, {"mode": "udp"}),
                                             ("unity_duel_kem", 1, 0, {"mode": "udp", "encryption": "aes_256_gcm_siv", "keyExchange": "ml_kem_768"}),
                                             ("unity_duel_wt", 1, 0, {"mode": "webtransport"})):
        status, _, text = call("POST", "/api/game/rooms/templates/create", {"gameId": game_id, "name": template, "source": room_source, "tickRate": 16, "matchSize": size, "matchWait": wait,
                                                                         "connection": connection}, cookie=owner)
        check(status == 201, f"template {template}, got {status} {text}")
        template_id = json.loads(text)["id"]
        check(call("POST", "/api/game/rooms/templates/publish", {"gameId": game_id, "templateId": template_id}, cookie=owner)[0] == 200, f"publish {template}")
        check(call("POST", "/api/game/rooms/templates/save", {"gameId": game_id, "templateId": template_id, "playersOpen": True}, cookie=owner)[0] == 200, f"players open {template}")

    # Synced objects in a room with a world whose wall has its near face at x 4.5, and a deploy key the exporter of the editor writes worlds with
    world = worlds.upload_world(owner, game_id, worlds.arena(5), "Unity Wall")["world"]
    status, _, text = call("POST", "/api/game/rooms/templates/create", {"gameId": game_id, "name": "unity_sync", "source": room_source, "tickRate": 32}, cookie=owner)
    check(status == 201, f"template unity_sync, got {status} {text}")
    sync_template = json.loads(text)["id"]
    check(call("POST", "/api/game/rooms/templates/save", {"gameId": game_id, "templateId": sync_template, "worldId": world["id"], "playersOpen": True, "syncObjects": SYNC_OBJECTS}, cookie=owner)[0] == 200 and
          call("POST", "/api/game/rooms/templates/publish", {"gameId": game_id, "templateId": sync_template}, cookie=owner)[0] == 200, "unity_sync with its world")
    # A world with a ball of the server on its floor, a touch hands it to the player
    ball_world = worlds.upload_world(owner, game_id, worlds.world_file_with_objects(
        [{"name": "Floor", "position": [0, -0.5, 0], "shape": {"type": "box", "halfExtents": [30, 0.5, 30]}}],
        [{"key": "ball", "position": [0, 0.5, 0], "motion": "dynamic", "shape": {"type": "sphere", "radius": 0.5}}]), "Unity Ball")["world"]
    status, _, text = call("POST", "/api/game/rooms/templates/create", {"gameId": game_id, "name": "unity_objects", "source": room_source, "tickRate": 32}, cookie=owner)
    check(status == 201, f"template unity_objects, got {status} {text}")
    objects_template = json.loads(text)["id"]
    check(call("POST", "/api/game/rooms/templates/save", {"gameId": game_id, "templateId": objects_template, "worldId": ball_world["id"], "playersOpen": True, "syncObjects": SYNC_OBJECTS}, cookie=owner)[0] == 200 and
          call("POST", "/api/game/rooms/templates/publish", {"gameId": game_id, "templateId": objects_template}, cookie=owner)[0] == 200, "unity_objects with its ball")
    status, _, text = call("POST", "/api/deploy-keys/create", {"gameId": game_id, "name": "unity export", "scopes": ["read", "write"]}, cookie=owner)
    check(status in (200, 201), f"a deploy key for the exporter, got {status} {text}")
    deploy_key = json.loads(text)["secret"]

    # A game that has Unity off refuses the client by the name it says in every call
    off_id, off_key = native_game(owner, "Unity Off Game")
    check(call("POST", "/api/game/sdks", {"gameId": off_id, "sdks": ["web"]}, cookie=owner)[0] == 200, "Unity off for its game")

    # A game with every SDK off refuses both roads, one with only the WebGL builds on refuses the native Unity road and lets the browser one in
    none_id, none_key = native_game(owner, "Unity None Game")
    check(call("POST", "/api/game/sdks", {"gameId": none_id, "sdks": []}, cookie=owner)[0] == 200, "every SDK off for its game")
    webgl_id, webgl_key = native_game(owner, "Unity WebGL Only Game")
    check(call("POST", "/api/game/sdks", {"gameId": webgl_id, "sdks": ["unity-webgl"]}, cookie=owner)[0] == 200, "only WebGL builds on for its game")

    environment = {**os.environ, "ANSEKAI_KEY_NONE": none_key, "ANSEKAI_KEY_ONLY_WEBGL": webgl_key, "ANSEKAI_LIB": os.path.abspath(library), "ANSEKAI_URL": BASE, "ANSEKAI_KEY": game_key, "ANSEKAI_KEY_OFF": off_key,
                   "ANSEKAI_SYNC_TEMPLATE": "unity_sync", "ANSEKAI_SYNC_OBJECTS_TEMPLATE": "unity_objects", "ANSEKAI_GAME_ID": game_id, "ANSEKAI_DEPLOY_KEY": deploy_key,
                   "ANSEKAI_TLS_URL": f"https://localhost:{TLS_PORT}", "ANSEKAI_TLS_CA": server_environment["ANSEKAI_TLS_CERT"], "DOTNET_NOLOGO": "1", "DOTNET_CLI_TELEMETRY_OPTOUT": "1"}
    done = subprocess.run([dotnet, "test", project], capture_output=True, text=True, timeout=600, env=environment)
    output = (done.stdout + done.stderr).strip()

    check(done.returncode == 0 and "Failed:     0" in output and "Skipped:     0" in output, f"the Unity core passes, got {output[-2000:]}")


def test_native_siv():
    siv = program("siv")

    if not siv:
        return

    from cryptography.hazmat.primitives.ciphers.aead import AESGCMSIV

    # The first vector of RFC 8452, then fresh random ones of every length around the block size with both key sizes
    lines = ["01" + "00" * 15 + " 03" + "00" * 11 + " - - dc20e2d83f25705bb49e439eca56de25"]
    hex_of = lambda data: data.hex() if data else "-"

    for size in (16, 32):
        for length in list(range(70)) + [255, 1000, 1400]:
            key, nonce, text, aad = os.urandom(size), os.urandom(12), os.urandom(length), os.urandom(length % 37)
            lines.append(f"{hex_of(key)} {hex_of(nonce)} {hex_of(aad)} {hex_of(text)} {AESGCMSIV(key).encrypt(nonce, text, aad).hex()}")

    done = subprocess.run([siv], input="\n".join(lines) + "\n", capture_output=True, text=True, timeout=60)
    output = (done.stdout + done.stderr).strip()
    check(done.returncode == 0 and output.endswith("ok"), f"AES-GCM-SIV agrees with another implementation: {output}")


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
                    cookie=admin, extra={"X-Ansekai-Admin": path})[0]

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
