"""Faults: the databases go away or stop answering while the server runs, through the proxies between them

The server must answer at once that it can't, keep its threads alive, tell systemd it lives, and work again by itself when they are back.
"""

import json
import os
import signal
import socket
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request

import alerts
from harness import *  # noqa: F401,F403
from latency import Network, wait

DATABASE_TIMEOUT = 3  # Seconds a query may take here before the server gives up on it


def environment():
    return {"ANSEKAI_DATABASE_TIMEOUT": str(DATABASE_TIMEOUT)}


def timed(method, path, body=None, cookie=None, extra=None, seconds=60):
    # Like call, but a request that hangs is an answer too: None after the seconds
    data = json.dumps(body).encode() if body is not None else (b"" if method == "POST" else None)
    headers = {**PANEL, "Content-Type": "application/json", **({"Cookie": cookie} if cookie else {}), **(extra or {})}
    request = urllib.request.Request(BASE + path, data=data, method=method, headers=headers)
    started = time.monotonic()

    try:
        response = urllib.request.urlopen(request, timeout=seconds)
    except urllib.error.HTTPError as error:
        response = error
    except (TimeoutError, OSError):
        return None, {}, time.monotonic() - started

    text = response.read().decode()

    try:
        body = json.loads(text) if text else {}
    except ValueError:
        body = {}

    return response.status if hasattr(response, "status") else response.code, body, time.monotonic() - started


def alive():
    try:
        os.kill(server_process["pid"], 0)
        return True
    except OSError:
        return False


def back(cookie, seconds=15):
    # The first calls after the database comes back may still meet a connection that broke, then it works
    ending = time.monotonic() + seconds

    while time.monotonic() < ending:
        if timed("GET", "/api/games", cookie=cookie, seconds=10)[0] == 200:
            return True

        time.sleep(0.2)

    return False


def alerts_to_discord(admin, path):
    # The admins hear problems on the Discord of the tests, a run of this suite alone sets it too
    status, _, text = call("POST", "/api/admin/alerts", {"discordWebhook": f"http://127.0.0.1:{alerts.ALERTS_PORT}/discord"}, cookie=admin,
                           extra={"X-Ansekai-Admin": path})
    check(status == 200, f"alerts go to Discord, got {status} {text}")
    alerts.received.clear()


def player_game(email, name):
    # A game whose players sign up with email and password
    owner = new_account(email)
    status, _, text = create_game(owner, name)
    game_id = json.loads(text)["game"]["id"]
    status, _, text = call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)
    check(status == 200, f"email sign ups on, got {status} {text}")

    return owner, {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}


def test_database_outage(admin, path):
    alerts_to_discord(admin, path)
    owner, key = player_game("faults.owner@example.com", "Faults")
    database = proxies["database"]

    # PostgreSQL goes away: what needs it fails at once and says why, the rest of the server lives on
    database.set("down")

    try:
        status, body, took = timed("GET", "/api/games", cookie=owner)
        check(status == 503 and body.get("error") == "database_unavailable" and took < 2,
              f"a call that needs the database is told at once that it is away, got {status} {body} in {took:.1f} s")

        status, body, took = timed("POST", "/api/players/register", {"email": "away@example.com", "password": "a good password"}, extra=key)
        check(status == 503 and took < 2, f"a player too, got {status} {body} in {took:.1f} s")

        status, body, took = timed("GET", "/api/health")
        check(status == 503 and "database" in body.get("failing", []) and took < 2, f"health names the database, got {status} {body} in {took:.1f} s")

        # The loops of the server run their minutes against it meanwhile, the admins hear of it from the settings it keeps in memory
        check(alerts.waited("discord", "Problem: PostgreSQL doesn't answer", seconds=20) is not None,
              f"the admins hear that PostgreSQL is away, got {[message['text'] for message in alerts.received]}")
        check(alive(), "the server lives through a database that went away")
    finally:
        database.set("up")

    check(back(owner), "the server works again by itself once the database is back")
    check(alerts.waited("discord", "Resolved: PostgreSQL doesn't answer", seconds=20) is not None, "and that it is back")
    status, _, text = call("POST", "/api/players/register", {"email": "back@example.com", "password": "a good password"}, extra=key)
    check(status in (200, 201), f"a player registers again, got {status} {text}")

    # PostgreSQL stops answering: a call gives up after the timeout instead of holding a worker for ever
    database.set("hang")

    try:
        status, body, took = timed("GET", "/api/games", cookie=owner)
        check(status == 503 and body.get("error") == "database_unavailable" and took < DATABASE_TIMEOUT + 3,
              f"a call to a database that hangs gives up, got {status} {body} in {took:.1f} s")

        # Every worker waits on it at once, systemd still hears in time that the server lives and why it is unwell
        answers = []
        callers = [threading.Thread(target=lambda: answers.append(timed("GET", "/api/games", cookie=owner)[0])) for _ in range(24)]

        for caller in callers:
            caller.start()

        time.sleep(0.3)
        status, body, took = timed("GET", "/api/health")
        check(status == 503 and "database" in body.get("failing", []) and took < 10,
              f"health answers while every worker waits on the database, got {status} {body} in {took:.1f} s")

        for caller in callers:
            caller.join()

        check(answers.count(503) == len(callers), f"each of them is told, got {sorted(set(map(str, answers)))}")
        check(alive(), "the server lives through a database that hangs")
    finally:
        database.set("up")

    check(back(owner), "and works again once it answers")
    status, _, text = call("POST", "/api/players/register", {"email": "after-hang@example.com", "password": "a good password"}, extra=key)
    check(status in (200, 201), f"a player registers after the hang, got {status} {text}")


def test_slow_statement(admin, path):
    owner = new_account("faults.slow@example.com")
    game_id = json.loads(create_game(owner, "Slow")[2])["game"]["id"]

    # Somebody holds a table for longer than a statement may take: the call that needs it is told, nobody else notices
    holder = subprocess.Popen(["psql", *ADMIN, "-d", DATABASE, "-c", f"BEGIN; LOCK TABLE loops IN ACCESS EXCLUSIVE MODE; SELECT pg_sleep({DATABASE_TIMEOUT + 3})"],
                              stdout=subprocess.DEVNULL)
    time.sleep(0.5)
    held = []
    caller = threading.Thread(target=lambda: held.append(timed("GET", f"/api/game/loops?id={game_id}", cookie=owner)))
    caller.start()
    others = []

    while holder.poll() is None:
        others.append(timed("GET", "/api/games", cookie=owner)[0])
        time.sleep(0.05)

    caller.join()
    status, body, took = held[0]
    check(status == 503 and body.get("error") == "database_unavailable" and took < DATABASE_TIMEOUT + 1, f"a statement that waits too long ends, got {status} {body} in {took:.1f} s")
    check(len(others) > 20 and set(others) == {200}, f"the others go on, got {sorted(set(map(str, others)))} in {len(others)} calls")
    check(timed("GET", f"/api/game/loops?id={game_id}", cookie=owner)[0] == 200, "and so does that call afterwards")



def test_ended_connections(admin, path):
    # PostgreSQL starts again and ends every connection. A thread that did nothing meanwhile finds out with its next work: it opens a new one, and nobody hears of it
    owner = new_account("faults.ended@example.com")

    for _ in range(3):
        threads = [threading.Thread(target=timed, args=("GET", "/api/games"), kwargs={"cookie": owner}) for _ in range(16)]

        for one in threads:
            one.start()

        for one in threads:
            one.join()

        # Without a pause: a request may be on its way over a connection that ends under it. That one hears it, the ones after it don't
        main_sql(f"SELECT count(pg_terminate_backend(pid)) FROM pg_stat_activity WHERE datname = '{DATABASE}' AND pid <> pg_backend_pid() AND state = 'idle'")
        answers = [timed("GET", "/api/games", cookie=owner)[0] for _ in range(30)]
        check(answers.count(200) >= 24 and set(answers[-10:]) == {200}, f"nobody waits for the others, got {answers}")
        time.sleep(1)


def test_refused_upload(admin, path):
    owner = new_account("faults.upload@example.com")
    game_id = json.loads(create_game(owner, "Refused")[2])["game"]["id"]
    waiting = f"SELECT count(*) FROM storage_trash WHERE object LIKE '{game_id}/%'"

    # The database goes away between the bytes of an upload and its file: nobody has the bytes, they don't wait a day
    with socket.create_connection(("127.0.0.1", PORT), timeout=20) as upload:
        upload.sendall(f"POST /api/storage/upload?gameId={game_id}&name=lost.bin HTTP/1.1\r\nHost: x\r\nCookie: {owner}\r\nContent-Type: application/octet-stream\r\n"
                       f"Content-Length: 100000\r\n{''.join(f'{name}: {value}' + chr(13) + chr(10) for name, value in PANEL.items())}\r\n".encode() + b"x" * 50000)
        ending = time.monotonic() + 10

        while sql(DATABASE, waiting) != "1" and time.monotonic() < ending:
            time.sleep(0.05)

        check(sql(DATABASE, waiting) == "1", "the upload began")
        proxies["database"].set("down")

        try:
            upload.sendall(b"x" * 50000)
            answer = upload.recv(4096).decode()
        finally:
            proxies["database"].set("up")

    check(" 201 " not in answer.split("\r\n")[0], f"an upload without its database makes no file, got {answer[:80]}")
    check(back(owner), "the database is back")
    ending = time.monotonic() + 30

    while sql(DATABASE, waiting) != "0" and time.monotonic() < ending:
        time.sleep(0.5)

    check(sql(DATABASE, waiting) == "0", "its bytes go with the next sweeps")


def test_scylla_outage(admin, path):
    if not WITH_SCYLLA:
        print("skipped the faults of ScyllaDB: no ScyllaDB")
        return

    alerts_to_discord(admin, path)
    owner, key = player_game("faults.scylla@example.com", "Scylla faults")
    scylla = proxies["scylla"]

    # Usage and logs live in ScyllaDB, players never wait for it
    for mode in ("down", "hang"):
        scylla.set(mode)

        try:
            for index in range(5):
                status, body, took = timed("POST", "/api/players/register", {"email": f"scylla-{mode}{index}@example.com", "password": "a good password"},
                                           extra=key, seconds=30)
                check(status in (200, 201) and took < 2, f"a player registers while ScyllaDB is {mode}, got {status} {body} in {took:.1f} s")

            check(alerts.waited("discord", "Problem: ScyllaDB doesn't answer", seconds=30) is not None,
                  f"the admins hear that ScyllaDB is {mode}, got {[message['text'] for message in alerts.received]}")
            status, body, took = timed("GET", "/api/health")
            check(status == 503 and "scylla" in body.get("failing", []) and took < 2, f"health names ScyllaDB, got {status} {body} in {took:.1f} s")
            check(alive(), f"the server lives through a ScyllaDB that is {mode}")
            status, _, took = timed("GET", "/api/games", cookie=owner)
            check(status == 200 and took < 2, f"the panel too, got {status} in {took:.1f} s")
        finally:
            scylla.set("up")

        check(alerts.waited("discord", "Resolved: ScyllaDB doesn't answer", seconds=30) is not None, f"and that it is back after it was {mode}")
        wait(lambda: timed("GET", "/api/health")[0] == 200, "health is fine again", seconds=20)
        alerts.received.clear()

    check(back(owner), "the server works on once ScyllaDB is back")


def test_main_crash(admin, path):
    # The main dies in the middle of a room: it starts again, closes what it ran, tells the admins and the players play on in a new room
    alerts_to_discord(admin, path)
    network = Network(admin, path, "crash.main@example.com", [])
    room = network.open("Default")
    player, who = network.player("crash.player@example.com")
    sock = network.join(room, who)
    wait(lambda: (network.steps(who) or 0) > 50, "the room counts the steps of the player")

    os.kill(server_process["pid"], signal.SIGKILL)
    server_process["process"].wait()
    before = float(main_sql(f"SELECT coalesce((SELECT value::text FROM player_data WHERE player_id = '{player}' AND key = 'steps'), '0')"))
    sock.socket.close()

    restarted = subprocess.Popen([sys.argv[1]], env=server_environment)
    server_process["pid"] = restarted.pid
    server_process["process"] = restarted
    wait_for_server()

    check(alerts.waited("discord", "started again after it stopped without a shutdown", seconds=30) is not None,
          f"the admins hear that the main crashed, got {[message['text'] for message in alerts.received]}")
    check(main_sql(f"SELECT open FROM rooms WHERE id = '{room}'") == "f", "the room of the dead process is closed")
    status, _, text = call("POST", "/api/rooms/join", {"room": room}, extra=who)
    check(status == 404 and json.loads(text)["error"] == "room_not_found", f"and nobody joins it, got {status} {text}")
    check(network.steps(who) == before, f"the saves are what the database had, {before}")

    # The player goes on in a new room from what was saved
    sock = network.join(network.open("Default"), who)
    wait(lambda: (network.steps(who) or 0) > before + 20, "a new room counts on from the saves")
    sock.socket.close()


def test_main_restart_keeps_regions(admin, path):
    # An update restarts the main: its other servers didn't go anywhere, no outage of their region may open while gossip hears them again
    network = Network(admin, path, "restart.regions@example.com", ["Europe"])

    try:
        network.open("Europe")

        # The status saw it up a few times, what it saw while the server joined doesn't count here
        up = "SELECT COALESCE(sum(checked - down), 0) FROM status_days WHERE region = 'Europe'"
        before, ending = int(main_sql(up)), time.monotonic() + 15

        while int(main_sql(up)) < before + 3:
            check(time.monotonic() < ending, "the status sees the region up")
            time.sleep(0.2)

        # The main last heard that its server was in doubt, that was cleared up while it was away
        main_sql("UPDATE network_members SET status = 'suspect' WHERE region = 'Europe'")
        since = main_sql("SELECT now()")
        restart_main()

        # A minute of the status is a second in the tests, a few of them pass
        time.sleep(4)
        opened = main_sql(f"SELECT count(*) FROM incidents WHERE cause = 'region_down' AND region = 'Europe' AND started_at > '{since}'")
        check(opened == "0", f"a restart of the main opens no outage of a region whose server is up, got {opened}")
        check(network.open("Europe"), "rooms open there at once")
    finally:
        network.stop()


SILENT_PROXY_PORT = PORT + 29  # One player reaches the main through here and goes silent


def test_silent_player(admin, path):
    # A player whose line dies without a word, like a phone that lost its signal: the room lets the seat go and the others play on
    from clients import Socket
    from faultproxy import FaultProxy

    network = Network(admin, path, "silent@example.com", [])
    room = network.open("Default")
    silent, silent_who = network.player("silent.player@example.com")
    other, other_who = network.player("other.player@example.com")
    proxy = FaultProxy(SILENT_PROXY_PORT, PORT)

    try:
        joined = json.loads(call("POST", "/api/rooms/join", {"room": room}, extra=silent_who)[2])
        sock = Socket(None, port=SILENT_PROXY_PORT, ticket=joined["ticket"])
        sock.next_id += 1
        sock.socket.sendall(sock.frame(1, json.dumps({"id": sock.next_id, "type": "hello"}).encode()))

        while "reply" not in sock.read_text():
            pass

        # Like the SDKs, it answers the pings of the room, which is how the room knows that its line lives
        def answer_pings():
            while True:
                try:
                    message = sock.read_text()
                except (OSError, ValueError, AssertionError):
                    return

                if message.get("event") == "room.ping":
                    sock.next_id += 1
                    sock.socket.sendall(sock.frame(1, json.dumps({"id": sock.next_id, "type": "pong", "data": {"time": message["time"]}}).encode()))

        threading.Thread(target=answer_pings, daemon=True).start()
        other_sock = network.join(room, other_who)
        wait(lambda: main_sql(f"SELECT players FROM rooms WHERE id = '{room}'") == "2", "both players are in the room")
        wait(lambda: network.counted(room, silent) > 50, "the room counts the player behind the proxy")

        proxy.set("hang")
        started = time.monotonic()
        wait(lambda: main_sql(f"SELECT players FROM rooms WHERE id = '{room}'") == "1", "the room lets the silent player go", seconds=20)
        print(f"    the seat of the silent player was free after {time.monotonic() - started:.1f} s")

        before = network.counted(room, other)
        wait(lambda: network.counted(room, other) > before + 20, "the other player played on meanwhile", seconds=5)

        # The player comes back on a line that works and plays on in the same room
        back = network.join(room, silent_who)
        wait(lambda: main_sql(f"SELECT players FROM rooms WHERE id = '{room}'") == "2", "the player is back in the room")
        back.socket.close()
        other_sock.socket.close()
    finally:
        proxy.close()


def cpu_seconds(pid):
    # User and system time of a process, in seconds
    fields = open(f"/proc/{pid}/stat").read().rsplit(")", 1)[1].split()
    return (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK")


START_PROXY_PORT = PORT + 38  # The database of a server that starts before PostgreSQL is back


def test_start_waits_for_database():
    # An update of PostgreSQL restarts the database and the server together: the start waits for the database instead of failing,
    # and a start that gives up ends at once and says why, under the watchdog of systemd too
    import tempfile
    from faultproxy import FaultProxy

    proxy = FaultProxy(START_PROXY_PORT, 5432)
    proxy.set("down")
    process, url = start_node(0, wait=False, DATABASE_URL=f"postgresql://postgres@127.0.0.1:{START_PROXY_PORT}/{NODE_DATABASES[0]}")

    try:
        time.sleep(3)
        check(process.poll() is None, "a server whose database is away waits for it")
        proxy.set("up")
        wait_for_node(int(url.rsplit(":", 1)[1]))
        print("    it started once the database came back")
    finally:
        stop_node(process)

    proxy.set("down")

    with tempfile.TemporaryDirectory() as folder:
        environment = {**process.environment, "ANSEKAI_DATABASE_WAIT": "2", "WATCHDOG_USEC": "60000000", "NOTIFY_SOCKET": f"{folder}/notify"}
        started = time.monotonic()

        try:
            done = subprocess.run([sys.argv[1]], env=environment, capture_output=True, text=True, timeout=60)
        except subprocess.TimeoutExpired:
            check(False, "a start that gives up ends instead of hanging on its watchdog")

        took = time.monotonic() - started
        check(done.returncode != 0 and "startup failed" in done.stderr and took < 20,
              f"a start that gives up ends at once and says why, got {done.returncode} in {took:.1f} s: {done.stderr[-300:]}")


def test_migrations_wait():
    # release.sh brings the database to a release before it takes over, while the server before it serves and the backup may read every table
    import shutil
    import tempfile

    database = NODE_DATABASES[2]
    subprocess.run(["dropdb", *ADMIN, "--if-exists", database], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["createdb", *ADMIN, "-E", "UTF8", "-T", "template0", database], check=True)
    source = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "migrations")
    url = f"postgresql://postgres@localhost:5432/{database}"

    def migrate(folder, seconds=60):
        return subprocess.Popen([sys.argv[1], "--migrate", folder], env={**server_environment, "DATABASE_URL": url, "ANSEKAI_MIGRATE_SECONDS": str(seconds)},
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)

    def session(statement):
        # A session that keeps what it took until it is closed
        process = subprocess.Popen(["psql", *ADMIN, "-d", database, "-qtA"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        process.stdin.write(statement + "\n\\echo held\n")
        process.stdin.flush()

        while process.stdout.readline().strip() != "held":
            check(process.poll() is None, "the session of the test holds its lock")

        return process

    def close(process):
        process.stdin.close()
        process.wait()

    check(subprocess.run([sys.argv[1], "--help"], capture_output=True, timeout=20).returncode == 2, "an option this build doesn't know starts no server")

    with tempfile.TemporaryDirectory() as folder:
        for name in os.listdir(source):
            if name.endswith(".sql"):
                shutil.copy(os.path.join(source, name), folder)

        first = migrate(folder)
        output = first.communicate(timeout=120)[0]
        count = len(os.listdir(folder))
        check(first.returncode == 0 and sql(database, "SELECT count(*) FROM schema_migrations") == str(count), f"an empty database gets every file, got {output[-300:]}")

        # A release with a new file, while something like pg_dump reads the table it changes
        with open(f"{folder}/900_wait.sql", "w") as file:
            file.write("ALTER TABLE users ADD COLUMN waited INTEGER;")

        reader = session("BEGIN; SELECT count(*) FROM users;")
        waiting = migrate(folder)
        time.sleep(2)
        slowest = 0

        # Whoever comes after a migration that waits for its table would wait behind it: it lets them through every few seconds
        for _ in range(6):
            started = time.monotonic()
            sql(database, "SELECT count(*) FROM users")
            slowest = max(slowest, time.monotonic() - started)
            time.sleep(0.5)

        check(slowest < 5 and waiting.poll() is None, f"the others still read the table while it waits, the slowest took {slowest:.1f} s")

        # The server before it starts again in the middle of this: it has nothing to run, so it waits for nobody
        old, _ = start_node_on(database, 2)
        stop_node(old)
        close(reader)
        output = waiting.communicate(timeout=60)[0]
        check(waiting.returncode == 0 and "needs a table somebody else holds" in output, f"it runs once the table is free, got {output[-300:]}")

        # One that never gets its table gives up and changed nothing
        with open(f"{folder}/901_never.sql", "w") as file:
            file.write("CREATE TABLE half (id INTEGER);\nALTER TABLE users ADD COLUMN never INTEGER;")

        reader = session("BEGIN; SELECT count(*) FROM users;")
        gave_up = migrate(folder, 6)
        output = gave_up.communicate(timeout=60)[0]
        check(gave_up.returncode == 1 and sql(database, "SELECT to_regclass('half') IS NULL") == "t", f"one that gives up leaves nothing behind, got {gave_up.returncode} {output[-300:]}")

        # Killed while it waits, PostgreSQL lets go of what it held: the next one isn't kept out
        killed = migrate(folder)
        time.sleep(3)
        killed.kill()
        killed.wait()
        close(reader)
        again = migrate(folder)
        output = again.communicate(timeout=60)[0]
        check(again.returncode == 0 and sql(database, "SELECT count(*) FROM schema_migrations WHERE name = '901_never.sql'") == "1", f"the next one runs it, got {output[-300:]}")

        # Two at once: one runs the files, the other finds them done
        with open(f"{folder}/902_two.sql", "w") as file:
            file.write("SELECT pg_sleep(2);\nCREATE TABLE two (id INTEGER);")

        both = [migrate(folder), migrate(folder)]
        outputs = [process.communicate(timeout=60)[0] for process in both]
        check([process.returncode for process in both] == [0, 0] and sum("applied: 902" in output for output in outputs) == 1, f"two at once run a file once, got {outputs}")

        # A server of the release before opens on a database a newer one changed, also while somebody holds the lock of the migrations
        holder = session("SELECT pg_advisory_lock(7262341);")
        old, _ = start_node_on(database, 2)
        stop_node(old)
        close(holder)

        # A file that is wrong stops the step with its reason, and an empty one isn't taken for done
        with open(f"{folder}/903_wrong.sql", "w") as file:
            file.write("ALTER TABLE nowhere ADD COLUMN x INTEGER;")

        wrong = migrate(folder)
        output = wrong.communicate(timeout=60)[0]
        check(wrong.returncode == 1 and "903_wrong.sql" in output and "nowhere" in output, f"a wrong file is named, got {output[-300:]}")
        open(f"{folder}/903_wrong.sql", "w").close()
        empty = migrate(folder)
        output = empty.communicate(timeout=60)[0]
        check(empty.returncode == 1 and "can't be read" in output, f"an empty file isn't a migration, got {output[-300:]}")


def test_file_limit():
    # A server out of file descriptors, from a flood of connections: it waits instead of spinning and takes connections again once they close
    import socket

    # UBSan needs a descriptor to check the type of an object, this server goes without its vptr check
    suppressions = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ubsan-no-descriptors.supp")
    node, url = start_node(1, UBSAN_OPTIONS=f"{os.environ.get('UBSAN_OPTIONS', '')} suppressions={suppressions}")
    port = int(url.rsplit(":", 1)[1])

    try:
        opened = len(os.listdir(f"/proc/{node.pid}/fd"))
        subprocess.run(["prlimit", f"--pid={node.pid}", f"--nofile={opened + 40}:{opened + 40}"], check=True)

        flood = []

        for _ in range(300):
            try:
                flood.append(socket.create_connection(("127.0.0.1", port), timeout=2))
            except OSError:
                break

        time.sleep(1)
        before = cpu_seconds(node.pid)
        time.sleep(3)
        spent = cpu_seconds(node.pid) - before
        check(node.poll() is None, "the server lives with every descriptor in use")
        check(spent < 1, f"and waits instead of spinning, it used {spent:.2f} s of CPU in 3 s")

        for sock in flood:
            sock.close()

        started = time.monotonic()
        wait(lambda: call("GET", "/api/site", base=url)[0] == 200, "the server takes connections again once the flood is gone", seconds=20)
        print(f"    answered again after {time.monotonic() - started:.1f} s")
    finally:
        stop_node(node)


def restart_main(wrap=None, **values):
    # The main stops and starts again with other values, inside a wrapper like unshare when one is given
    process = server_process["process"]
    process.terminate()
    process.wait()

    environment = {**server_environment, **values}
    command = [*(wrap or []), sys.argv[1]]
    restarted = subprocess.Popen(command, env=environment)
    server_process["pid"] = restarted.pid
    server_process["process"] = restarted
    wait_for_server()

    # The site answers on the loop at once, the calls that run on the workers only once the start is done
    started = time.monotonic()
    wait(lambda: timed("GET", "/api/health", seconds=2)[0] is not None, "the workers of the new main answer", seconds=60)
    print(f"    the workers answered {time.monotonic() - started:.1f} s after the site")


DISK_MEGABYTES = 4


def test_disk_full(admin, path):
    # The disk of the files fills up: an upload that doesn't fit fails cleanly, nothing half written stays, the admins hear of it,
    # and uploads work again once files are deleted. The main runs on a small disk of its own, mounted in a namespace of this user
    import tempfile
    import urllib.parse

    disk = tempfile.mkdtemp(prefix="ansekai-disk-")

    # A container may forbid namespaces or mounts in them, the test needs both
    if subprocess.run(["unshare", "-Urm", "sh", "-c", f'mount -t tmpfs -o size=1m tmpfs "{disk}"'], capture_output=True).returncode != 0:
        print("skipped the full disk: this machine can't mount a disk in a namespace of the user")
        return

    alerts_to_discord(admin, path)
    mount = f'mount -t tmpfs -o size={DISK_MEGABYTES}m tmpfs "{disk}" && mkdir -p "{disk}/files" "{disk}/cache" && exec "$0"'
    restart_main(["unshare", "-Urm", "sh", "-c", mount], ANSEKAI_STORAGE_PATH=f"{disk}/files", ANSEKAI_CACHE_PATH=f"{disk}/cache")

    try:
        owner, key = player_game("disk.owner@example.com", "Full disk")
        check(give_plan(owner, "studio") == 200, "a plan with room for the files")
        session = json.loads(call("POST", "/api/players/register", {"email": "disk.player@example.com", "password": "a good password"}, extra=key)[2])
        who = {**key, "Authorization": f"Bearer {session['token']}"}

        def upload(size, name):
            request = urllib.request.Request(f"{BASE}/api/storage/upload?" + urllib.parse.urlencode({"name": name}), data=os.urandom(size), method="POST",
                                             headers={**who, "Content-Type": "application/octet-stream"})
            started = time.monotonic()

            try:
                response = urllib.request.urlopen(request, timeout=30)
            except urllib.error.HTTPError as error:
                response = error

            text = response.read().decode()
            return response.status if hasattr(response, "status") else response.code, json.loads(text) if text else {}, time.monotonic() - started

        def listed():
            status, _, text = call("POST", "/api/storage/list", {}, extra=who)
            return json.loads(text)["files"] if status == 200 else None

        kept = []
        refused = None

        # Big files first, then small ones to the last room the reserve leaves
        for size in (512 * 1024, 64 * 1024):
            for index in range(200):
                status, body, took = upload(size, f"chunk{size}-{index}.bin")

                if status in (200, 201):
                    kept.append({**body.get("file", body), "size": size})
                    continue

                refused = (status, body, took)
                break

        check(refused is not None, f"the disk fills up at some point, {len(kept)} files went in")
        status, body, took = refused
        print(f"    {len(kept)} files fit, the next got {status} {body} in {took:.1f} s")
        check(status == 507 and body.get("error") == "disk_full" and took < 10, f"an upload that doesn't fit is told so, got {status} {body} in {took:.1f} s")
        check(alive(), "the server lives with a full disk")
        check(len(listed() or []) == len(kept), f"nothing half written is listed, got {len(listed() or [])} for {len(kept)}")
        check(alerts.waited("discord", "Problem: The disk of", seconds=30) is not None, f"the admins hear that the disk fills up, got {[message['text'] for message in alerts.received]}")

        # The store kept room for its log: it still reads, deletes and writes what fits, the rest of the server goes on
        with urllib.request.urlopen(urllib.request.Request(f"{BASE}/api/storage/file?id={kept[0]['id']}", headers=who), timeout=10) as response:
            data = response.read()

        check(len(data) == kept[0]["size"], f"a file that went in still downloads whole, got {len(data)} of {kept[0]['size']} bytes")
        check(call("POST", "/api/storage/delete", {"id": kept[-1]["id"]}, extra=who)[0] == 200, "a file is deleted")
        status, _, _ = timed("GET", "/api/games", cookie=owner)
        check(status == 200, f"the panel works on, got {status}")
    finally:
        restart_main()
