"""Many players in rooms: how the tick rate, the gaps between ticks and the ping hold up as rooms fill. Runs only when named: tests/e2e build/ansekai load

LOAD_TICK sets the tick rate (32), LOAD_INPUT_HZ how often each player moves (10), LOAD_SECONDS the measure of each stage (15),
LOAD_STAGES the stages as rooms x players (1x250,1x500,1x1000,4x500). The players run on this machine too, a measure is never better than the machine.
"""
import json
import os
import shutil
import subprocess
import time

from harness import *  # noqa: F401,F403
from clients import *  # noqa: F401,F403

TICK = int(os.environ.get("LOAD_TICK", "32"))
INPUT_HZ = os.environ.get("LOAD_INPUT_HZ", "10")
SECONDS = os.environ.get("LOAD_SECONDS", "15")
STAGES = [tuple(int(part) for part in stage.split("x")) for stage in os.environ.get("LOAD_STAGES", "1x250,1x500,1x1000,4x500").split(",")]
# The server and the bots on halves of the cores of their own, as if on two machines: bots that take a core of the server would make it look slower
CORES = os.cpu_count() or 2
SERVER_CORES = f"0-{CORES // 2 - 1}"
BOT_CORES = f"{CORES // 2}-{CORES - 1}"
PIN = os.environ.get("LOAD_PIN", "1") == "1" and CORES >= 4 and shutil.which("taskset") is not None
PER_PROCESS = int(os.environ.get("LOAD_PER_PROCESS", "100"))  # Players of one Node process, more and the bots would be what can't keep up

ROOM = """
local count = 0

ansekai.on("join", function(ctx, player)
  ansekai.room.state.set("p/" .. player, { x = 0, y = 0 })
end)

ansekai.on("message", function(ctx, player, message)
  if message.kind == "move" then
    ansekai.room.state.set("p/" .. player, { x = message.x, y = message.y })
  end
end)

ansekai.tick(function(ctx, seconds)
  count += 1
  ansekai.room.state.set("tick", count)
end)
"""


def server_pid():
    return subprocess.run(["pgrep", "-n", "-f", "build/ansekai"], capture_output=True, text=True).stdout.strip()


def process_cpu(pid):
    # User and system seconds of a process, nothing when it is gone
    try:
        with open(f"/proc/{pid}/stat") as stat:
            fields = stat.read().rsplit(")", 1)[1].split()
    except OSError:
        return 0

    return (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK")


def server_cpu_seconds():
    # The newest backend of this run, its user and system time
    pid = server_pid()

    with open(f"/proc/{pid}/stat") as stat:
        fields = stat.read().rsplit(")", 1)[1].split()

    return (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK"), int(fields[17])


def test_room_load():
    owner = new_account("load.owner@example.com")
    check(give_plan(owner, "live") == 200, "the biggest plan")
    game_id = json.loads(create_game(owner, "Load Game")[2])["game"]["id"]
    key = game_detail(owner, game_id)["apiKey"]
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "guest", "enabled": True}, cookie=owner)[0] == 200, "guests on")

    # Every player comes from this one address, the limits of an address would stop them
    for module in ("auth",):
        status, _, text = call("POST", "/api/game/limits", {"gameId": game_id, "module": module, "limits": {"rules": [], "allow": [], "block": []}}, cookie=owner)
        check(status == 200, f"no limits for {module}, got {status} {text}")

    status, _, text = call("POST", "/api/game/rooms/templates/create", {"gameId": game_id, "name": "arena", "source": ROOM, "tickRate": TICK, "maxPlayers": 1000}, cookie=owner)
    check(status == 201, f"the template, got {status} {text}")
    template = json.loads(text)["id"]
    check(call("POST", "/api/game/rooms/templates/publish", {"gameId": game_id, "templateId": template}, cookie=owner)[0] == 200, "published")

    script = os.path.join(os.path.dirname(os.path.abspath(__file__)), "load_room.mjs")
    rows = []

    if PIN:
        subprocess.run(["taskset", "-a", "-pc", SERVER_CORES, server_pid()], check=True, capture_output=True)
        print(json.dumps({"server cores": SERVER_CORES, "bot cores": BOT_CORES}), flush=True)

    for rooms, players in STAGES:
        opened = []

        for _ in range(rooms):
            status, _, text = call("POST", "/api/game/rooms/open", {"gameId": game_id, "template": "arena"}, cookie=owner)
            check(status == 201, f"a room, got {status} {text}")
            opened.append(json.loads(text)["id"])

        # The players of a room are split over a few processes so the bots keep up with the room
        processes = []

        for room in opened:
            for start in range(0, players, PER_PROCESS):
                pin = ["taskset", "-c", BOT_CORES] if PIN else []
                processes.append(subprocess.Popen([*pin, "node", script, BASE, key, room, str(min(PER_PROCESS, players - start)), SECONDS, INPUT_HZ],
                                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True))

        cpu_before, threads = server_cpu_seconds()
        bots_before = sum(process_cpu(process.pid) for process in processes)
        began = time.time()
        results = []
        bots_cpu = 0

        # The time of the bots is read while they measure, a process that ended has no /proc left
        time.sleep(float(SECONDS) * 0.8)
        bots_cpu = sum(process_cpu(process.pid) for process in processes) - bots_before
        bots_window = time.time() - began

        for process in processes:
            out, err = process.communicate(timeout=600)
            line = out.strip().splitlines()[-1] if out.strip() else ""
            check(line.startswith("{"), f"the bots measured, got {err[-400:]}")
            results.append(json.loads(line))

        cpu_after, threads = server_cpu_seconds()
        cores = (cpu_after - cpu_before) / (time.time() - began)
        errors = {}

        for result in results:
            for code, times in result["errors"].items():
                errors[code] = errors.get(code, 0) + times

        rows.append({
            "stage": f"{rooms} x {players}",
            "joined": sum(result["joined"] for result in results),
            "lost": sum(result["lost"] for result in results),
            "ticks/s p50": min(result["ticksPerSecond"]["p50"] or 0 for result in results),
            "ticks/s p5": min(result["ticksPerSecond"]["p5"] or 0 for result in results),
            "gap p95": max(result["gapMs"]["p95"] or 0 for result in results),
            "gap p99": max(result["gapMs"]["p99"] or 0 for result in results),
            "gap max": max(result["gapMs"]["max"] or 0 for result in results),
            "ping p50": max(result["pingMs"]["p50"] or 0 for result in results),
            "ping p95": max(result["pingMs"]["p95"] or 0 for result in results),
            "join s": max(result["joinSeconds"] for result in results),
            "server cores": round(cores, 2),
            "bot cores": round(bots_cpu / bots_window, 2),
            "threads": threads,
            "errors": errors,
            "closes": [result.get("closes", {}) for result in results],
            "lost at": [result.get("lostAt", []) for result in results],
            "protocols": [result.get("protocols", {}) for result in results],
        })
        print(json.dumps(rows[-1]), flush=True)

        for room in opened:
            call("POST", "/api/game/rooms/close", {"gameId": game_id, "roomId": room}, cookie=owner)

        time.sleep(3)

    # What the rooms told about themselves: ticks that were late or ran out of time
    status, _, text = call("GET", f"/api/game/rooms?id={game_id}", cookie=owner)
    logs = [line.get("message", "") for line in json.loads(text).get("logs", [])] if status == 200 else []
    print(json.dumps({"tick rate": TICK, "inputs a second": INPUT_HZ, "room logs": logs[:12]}), flush=True)
    check(all(row["joined"] > 0 for row in rows), "players got in at every stage")
