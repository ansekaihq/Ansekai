"""Hours of steady, mixed traffic against the real server while its memory, descriptors, threads and database connections are watched.

Runs only when named: python3 tests/e2e build/ansekai soak. SOAK_SECONDS sets how long (3600), SOAK_RATE the requests a second (120),
SOAK_OUT where the samples go as CSV. After the warm up every number has to stay flat, a server that grows for hours runs out one day.
"""
import csv
import http.client
import json
import os
import random
import statistics
import subprocess
import tempfile
import threading
import time
import urllib.parse
from collections import Counter
from pathlib import Path

from clients import Socket
from harness import *  # noqa: F401,F403

WORKERS = 16
SAMPLE_EVERY = 5

# What players do all day, with how often they do it
PLUGIN = """
ansekai.rpc("work", function(ctx, params)
  local total = 0
  for i = 1, 500 do total += i end
  return { total = total, echo = params.n }
end, { public = true })
"""

LOOP = """
local count = 0

ansekai.tick(function(ctx, seconds)
  count += 1
  ansekai.realtime.set("soak/ticks", count)
end)
"""

ROOM = """
ansekai.on("message", function(ctx, player, message)
  ansekai.room.send(player, { echo = message })
end)
"""


class Soak:
    def __init__(self, out):
        self.out = out
        self.random = random.Random(1)
        self.lock = threading.Lock()
        self.done = 0
        self.failures = {}  # What answered 5xx or broke, with how often
        self.answers = Counter()  # Every answer by what asked, a path that only ever gets refused tests nothing
        self.stopped = None
        self.setup()

    def setup(self):
        self.owner = new_account("soak.owner@example.com")
        give_plan(self.owner, "studio")
        self.game = json.loads(create_game(self.owner, "Soak")[2])["game"]["id"]
        self.key = {"X-Ansekai-Key": game_detail(self.owner, self.game)["apiKey"]}
        call("POST", "/api/game/auth-method", {"gameId": self.game, "method": "guest", "enabled": True}, cookie=self.owner)
        check(call("POST", "/api/game/realtime/rules", {"gameId": self.game, "defaultAccess": "public", "paths": {"soak": "shared"}}, cookie=self.owner)[0] == 200,
              "players write the realtime paths of the soak")

        def install(kind, name, source, extra=None):
            status, _, text = call("POST", f"/api/game/{kind}/create", {"gameId": self.game, "name": name, "source": source, **(extra or {})}, cookie=self.owner)
            check(status == 201, f"create {name}, got {status} {text}")
            item = json.loads(text)["id"]
            field = {"plugins": "pluginId", "loops": "loopId", "rooms/templates": "templateId"}[kind]
            check(call("POST", f"/api/game/{kind}/publish", {"gameId": self.game, field: item}, cookie=self.owner)[0] == 200, f"publish {name}")
            return item

        install("plugins", "work", PLUGIN)
        loop = install("loops", "ticker", LOOP, {"tickRate": 20})
        check(call("POST", "/api/game/loops/start", {"gameId": self.game, "loopId": loop}, cookie=self.owner)[0] == 200, "start the loop")
        install("rooms/templates", "soak", ROOM, {"tickRate": 16, "maxPlayers": 64, "emptyClose": 3600})
        self.room = self.open_room()

    def open_room(self):
        status, _, text = call("POST", "/api/game/rooms/open", {"gameId": self.game, "template": "soak"}, cookie=self.owner)
        return json.loads(text).get("id", "") if status == 201 else ""

    def guest(self):
        status, _, text = call("POST", "/api/players/guest", {}, extra=self.key)
        return {**self.key, "Authorization": f"Bearer {json.loads(text)['token']}"} if status == 201 else None

    def count(self, name, status):
        with self.lock:
            self.done += 1
            self.answers[(name, status)] += 1

            if status >= 500:
                self.failures[f"{name} {status}"] = self.failures.get(f"{name} {status}", 0) + 1

    # One thing a player does, picked by weight
    def act(self, player, rng):
        pick = rng.random()

        if pick < 0.2:
            key = f"k{rng.randint(0, 50)}"
            self.count("data/set", call("POST", "/api/data/set", {"key": key, "value": {"n": rng.randint(0, 10 ** 6), "text": "x" * rng.randint(0, 500)}}, extra=player)[0])
            self.count("data/get", call("POST", "/api/data/get", {"key": key}, extra=player)[0])
        elif pick < 0.35:
            path = f"soak/p{rng.randint(0, 200)}"
            self.count("realtime/set", call("POST", "/api/realtime/set", {"path": path, "value": rng.randint(0, 1000)}, extra=player)[0])
            self.count("realtime/get", call("POST", "/api/realtime/get", {"path": path}, extra=player)[0])
        elif pick < 0.55:
            self.count("plugins/call", call("POST", "/api/plugins/call", {"name": "work", "params": {"n": rng.randint(0, 100)}}, extra=player)[0])
        elif pick < 0.65:
            self.count("cache", call("POST", "/api/cache/set", {"key": f"c{rng.randint(0, 50)}", "value": {"v": rng.random()}}, extra=player)[0])
        elif pick < 0.72:
            # Files come and go, the trash sweep takes them later
            status, _, text = raw_upload(player, os.urandom(rng.randint(1, 64 * 1024)))
            self.count("storage/upload", status)

            if status in (200, 201):
                file_id = json.loads(text)["file"]["id"]
                self.count("storage/file", raw_get(player, f"/api/storage/file?id={file_id}")[0])
                self.count("storage/delete", call("POST", "/api/storage/delete", {"id": file_id}, extra=player)[0])
        elif pick < 0.82:
            self.room_visit(player, rng)
        elif pick < 0.9:
            # A module socket that opens, calls and goes, like a client that comes and leaves
            sock = Socket(self.key["X-Ansekai-Key"], module="auth")

            try:
                self.count("socket", 200 if sock.status == 101 else sock.status)

                if sock.status == 101:
                    self.count("socket call", sock.call("auth.guest", {})["status"])
            finally:
                sock.socket.close()
        elif pick < 0.95:
            self.count("panel", call("GET", f"/api/game?id={self.game}", cookie=self.owner)[0])
        else:
            self.count("me", call("GET", "/api/players/me", extra=player)[0])

    def room_visit(self, player, rng):
        status, _, text = call("POST", "/api/rooms/join", {"room": self.room}, extra=player)
        self.count("rooms/join", status)

        if status in (404, 410):
            with self.lock:
                self.room = self.open_room()
            return

        if status != 200:
            return

        sock = Socket(None, ticket=json.loads(text)["ticket"])

        try:
            if sock.status != 101:
                self.count("room socket", sock.status)
                return

            sock.socket.settimeout(5)
            sock.socket.sendall(sock.frame(1, json.dumps({"id": 1, "type": "hello"}).encode()))

            for index in range(rng.randint(1, 20)):
                sock.socket.sendall(sock.frame(1, json.dumps({"id": index + 2, "type": "message", "data": {"n": index}}).encode()))
                time.sleep(0.02)
        finally:
            sock.socket.close()

    def worker(self, until, rate):
        rng = random.Random(self.random.random())
        player = None
        pause = WORKERS / rate

        while time.time() < until and self.stopped is None:
            started = time.time()

            try:
                # A player plays a while, then a new one comes
                if player is None or rng.random() < 0.01:
                    player = self.guest()

                if player:
                    self.act(player, rng)
            except (OSError, ConnectionError, KeyError, ValueError) as error:
                with self.lock:
                    name = f"error {type(error).__name__}"
                    self.failures[name] = self.failures.get(name, 0) + 1

            time.sleep(max(0.0, pause - (time.time() - started)))

    # What the server holds right now, read from /proc
    def sample(self, pid):
        status = Path(f"/proc/{pid}/status").read_text()
        fields = dict(line.split(":", 1) for line in status.splitlines() if ":" in line)
        stat = Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()

        return {
            "rss_mb": int(fields["VmRSS"].split()[0]) / 1024,
            "fds": len(os.listdir(f"/proc/{pid}/fd")),
            "threads": int(fields["Threads"]),
            "cpu_seconds": (int(stat[11]) + int(stat[12])) / os.sysconf("SC_CLK_TCK"),
        }

    def database_connections(self):
        result = subprocess.run(["psql", *ADMIN, DATABASE, "-Atc", f"SELECT count(*) FROM pg_stat_activity WHERE datname = '{DATABASE}'"], capture_output=True, text=True)
        return int(result.stdout.strip() or 0)

    def watch(self, until, pid, samples):
        started = time.time()

        with open(self.out / "samples.csv", "w", newline="") as file:
            writer = csv.DictWriter(file, ["seconds", "rss_mb", "fds", "threads", "cpu_seconds", "database", "requests"])
            writer.writeheader()

            while time.time() < until and self.stopped is None:
                try:
                    row = {"seconds": round(time.time() - started), **self.sample(pid), "database": self.database_connections(), "requests": self.done}
                except FileNotFoundError:
                    self.stopped = f"the server went away after {self.done} requests"
                    return

                samples.append(row)
                writer.writerow(row)
                file.flush()

                if call("GET", "/api/hello")[0] != 200:
                    self.stopped = "the server stopped answering"
                    return

                time.sleep(SAMPLE_EVERY)

    def run(self, seconds, rate, pid):
        until = time.time() + seconds
        samples = []
        threads = [threading.Thread(target=self.worker, args=(until, rate), daemon=True) for _ in range(WORKERS)]
        watcher = threading.Thread(target=self.watch, args=(until, pid, samples), daemon=True)

        for thread in threads + [watcher]:
            thread.start()

        for thread in threads + [watcher]:
            thread.join()

        return samples


def raw_upload(who, data):
    connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=10)

    try:
        connection.request("POST", "/api/storage/upload?" + urllib.parse.urlencode({"name": "soak.bin"}), body=data, headers={**who, "Content-Type": "application/octet-stream"})
        response = connection.getresponse()
        return response.status, response.headers, response.read().decode()
    finally:
        connection.close()


def raw_get(who, path):
    connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=10)

    try:
        connection.request("GET", path, headers=who)
        response = connection.getresponse()
        return response.status, response.read()
    finally:
        connection.close()


# The middle of the first third against the middle of the last one, after the warm up, with the growth an hour
def trend(samples, field):
    first = statistics.median(row[field] for row in samples[:len(samples) // 3])
    last = statistics.median(row[field] for row in samples[-(len(samples) // 3):])
    times = [row["seconds"] for row in samples]
    values = [row[field] for row in samples]
    mean_time = statistics.fmean(times)
    mean_value = statistics.fmean(values)
    spread = sum((time - mean_time) ** 2 for time in times) or 1
    slope = sum((time - mean_time) * (value - mean_value) for time, value in zip(times, values)) / spread

    return first, last, slope * 3600


def test_soak():
    out = Path(os.environ.get("SOAK_OUT") or tempfile.mkdtemp(prefix="ansekai-soak-"))
    out.mkdir(parents=True, exist_ok=True)
    seconds = int(os.environ.get("SOAK_SECONDS", "3600"))
    rate = float(os.environ.get("SOAK_RATE", "120"))
    soak = Soak(out)

    print(f"  soaking for {seconds} s at about {rate:.0f} requests a second, samples go to {out}/samples.csv", flush=True)
    samples = soak.run(seconds, rate, server_process["pid"])
    print(f"  {soak.done} requests, {soak.done / max(seconds, 1):.0f} a second", flush=True)

    for name, count in sorted(soak.failures.items(), key=lambda item: -item[1]):
        print(f"    {count} x {name}")

    for name in sorted({name for name, _ in soak.answers}):
        print(f"    {name:<16} " + ", ".join(f"{status} {count}" for (asked, status), count in soak.answers.most_common() if asked == name), flush=True)

    check(soak.stopped is None, soak.stopped)

    # The first minutes fill caches, pools and the pages of the allocator, growth only counts after them
    warm = [row for row in samples if row["seconds"] >= max(300, seconds * 0.2)]
    check(len(warm) >= 12, f"enough samples after the warm up, got {len(warm)}")

    # How much a number may grow from the first third to the last one before it is a leak
    limits = {"rss_mb": lambda first: first * 0.1 + 20, "fds": lambda first: 20, "threads": lambda first: 4, "database": lambda first: 4}
    grew = []

    for field, limit in limits.items():
        first, last, hourly = trend(warm, field)
        print(f"  {field:<9} {first:9.1f} -> {last:9.1f}, {hourly:+.1f} an hour", flush=True)

        if last - first > limit(first):
            grew.append(f"{field} went from {first:.1f} to {last:.1f}")

    check(not grew, "nothing keeps growing: " + ", ".join(grew))
    check(not [name for name in soak.failures if name.split()[-1].isdigit()], "no 5xx answers")
