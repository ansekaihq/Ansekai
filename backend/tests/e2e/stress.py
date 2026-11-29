import http.client
import json
import threading
import time

from harness import *  # noqa: F401,F403

THREADS = 64
SECONDS = 30
STUCK = 3.0  # A request that takes longer than this is reported


def test_http_stress():
    # Many clients on kept connections, each request must get its answer: one that hangs is what the e2e runs hit now and then
    owner = new_account("stress@example.com")
    game_id = json.loads(create_game(owner, "Stress")[2])["game"]["id"]
    key = game_detail(owner, game_id)["apiKey"]
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "players for the stress")
    tokens = []

    for index in range(THREADS):
        body = json.loads(call("POST", "/api/players/register", {"email": f"stress{index}@example.com", "password": "a good password"}, extra={"X-Ansekai-Key": key})[2])
        tokens.append(body["token"])

    stuck = []
    counts = [0] * THREADS
    lock = threading.Lock()
    ending = time.time() + SECONDS

    def client(index):
        # Half of the clients open a connection for every request and close it, like the tests do with urllib
        fresh = index % 2 == 1
        connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=10)
        headers = {"X-Ansekai-Key": key, "Authorization": f"Bearer {tokens[index]}", "Content-Type": "application/json", **({"Connection": "close"} if fresh else {})}
        step = 0

        while time.time() < ending:
            step += 1
            path, body = [("/api/data/set", {"key": f"k{step % 5}", "value": step}), ("/api/data/get", {"key": f"k{step % 5}"}), ("/api/players/me", None)][step % 3]
            started = time.time()

            try:
                connection.request("POST" if body is not None else "GET", path, json.dumps(body) if body is not None else None, headers)
                connection.getresponse().read()
            except Exception as error:
                with lock:
                    stuck.append((path, round(time.time() - started, 2), type(error).__name__, "fresh" if fresh else "kept", step))

                connection.close()
                connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=10)
                continue

            if fresh:
                connection.close()
                connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=10)

            if time.time() - started > STUCK:
                with lock:
                    stuck.append((path, round(time.time() - started, 2), "slow"))

            counts[index] += 1

    threads = [threading.Thread(target=client, args=(index,)) for index in range(THREADS)]

    for thread in threads:
        thread.start()

    for thread in threads:
        thread.join()

    print(f"stress: {sum(counts)} requests in {SECONDS} s, {len(stuck)} stuck: {stuck[:10]}")
    check(not stuck, f"every request got its answer, these didn't: {stuck[:10]}")
