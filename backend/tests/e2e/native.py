"""The native SDK: its C API runs a whole session against the server over HTTP and over TLS."""
import json
import os
import subprocess
import tempfile

from harness import *  # noqa: F401,F403

# Built with: cmake -S SDKs/native -B SDKs/native/build -G Ninja && ninja -C SDKs/native/build
SMOKE = os.environ.get("ANTEIKU_E2E_NATIVE", os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../SDKs/native/build/anteiku_smoke"))


def test_native_sdk():
    if not os.path.exists(SMOKE):
        print("skipped the native SDK: anteiku_smoke isn't built")
        return

    owner = new_account("native.owner@example.com")
    game_id = json.loads(create_game(owner, "Native Game")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for the native sdk")

    # Players write shared paths, data asks for a WebSocket so the client moves it there
    check(call("POST", "/api/game/realtime/rules", {"gameId": game_id, "defaultAccess": "public", "paths": {"rooms": "shared"}}, cookie=owner)[0] == 200, "shared rooms")
    module = {"gameId": game_id, "module": "data", "mode": "websocket", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"}
    check(call("POST", "/api/game/module", module, cookie=owner)[0] == 200, "data on a socket")

    certificate = server_environment["ANTEIKU_TLS_CERT"]

    def smoke(url, email, *extra):
        with tempfile.TemporaryDirectory() as folder:
            run = subprocess.run([SMOKE, url, game_key, email, "a good password", os.path.join(folder, "session.json"), *extra], capture_output=True, text=True, timeout=120)

        return run.returncode, (run.stdout + run.stderr).strip()

    # Plain HTTP, then TLS checked against the certificate of the test server, a whole session each time
    for url, email, extra, name in (
        (BASE, "native.http@example.com", (), "a whole session over http"),
        (f"https://localhost:{TLS_PORT}", "native.tls@example.com", (certificate,), "a whole session over tls with a trusted certificate"),
        (f"https://localhost:{TLS_PORT}", "native.insecure@example.com", ("-", "1"), "a server of the developer without a check"),
        (f"https://localhost:{TLS_PORT}", "native.untrusted@example.com", ("-", "0", "untrusted"), "a certificate nobody vouches for is refused"),
    ):
        code, output = smoke(url, email, *extra)
        check(code == 0 and output.endswith("ok"), f"{name}: {output}")
