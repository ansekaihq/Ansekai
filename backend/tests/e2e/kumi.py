"""Kumi: graphs drawn in the panel, saved with the Luau the panel makes from them, run like any other code."""
import json
import os
import subprocess

from harness import *  # noqa: F401,F403

COMPILER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "kumi.mjs")


def kumi(graph, kind):
    done = subprocess.run(["node", COMPILER], input=json.dumps({"graph": graph, "kind": kind}), capture_output=True, text=True, timeout=60)
    check(done.returncode == 0, f"the compiler of the panel runs: {done.stderr}")
    return json.loads(done.stdout)


def node(id, type, x=0, y=0, values=None, **more):
    return {"id": id, "type": type, "x": x, "y": y, "values": {**(values or {}), **more}}


def wire(source, out, target, pin):
    return {"id": f"{source}.{out}-{target}.{pin}", "from": source, "out": out, "to": target, "in": pin}


# A public call that sums 1 to n with a variable, and refuses a big n
SUM = {
    "version": 1,
    "nodes": [
        node("call", "rpc", name="sum", public=True),
        node("n", "getField", key="n"),
        node("big", "greater", b=100),
        node("check", "branch"),
        node("refuse", "fail", code="too_big"),
        node("count", "forRange", first=1),
        node("total", "getVariable", variable="v"),
        node("plus", "add"),
        node("keep", "setVariable", variable="v"),
        node("answer", "return"),
    ],
    "edges": [
        wire("call", "next", "check", "run"),
        wire("call", "params", "n", "table"),
        wire("n", "value", "big", "a"),
        wire("big", "result", "check", "condition"),
        wire("check", "true", "refuse", "run"),
        wire("check", "false", "count", "run"),
        wire("n", "value", "count", "last"),
        wire("count", "body", "keep", "run"),
        wire("total", "value", "plus", "a"),
        wire("count", "index", "plus", "b"),
        wire("plus", "result", "keep", "value"),
        wire("count", "done", "answer", "run"),
        wire("total", "value", "answer", "value"),
    ],
    "variables": [{"id": "v", "name": "total", "type": "number", "initial": 0}],
}

# A ball dropped on a box for two seconds of Jolt Physics, the call answers how high it rests
FALL = {
    "version": 1,
    "nodes": [
        node("call", "rpc", name="fall", public=True),
        node("world", "physics.world"),
        node("groundSize", "vector", values={"x": 20, "y": 1, "z": 20}),
        node("groundAt", "vector", values={"x": 0, "y": -0.5, "z": 0}),
        node("ground", "physics.addBox", motion="static"),
        node("ballAt", "vector", values={"x": 0, "y": 5, "z": 0}),
        node("ball", "physics.addSphere", radius=0.5),
        node("count", "forRange", first=1, last=120),
        node("step", "physics.step", seconds=1 / 60),
        node("at", "physics.position"),
        node("height", "vectorY"),
        node("answer", "return"),
    ],
    "edges": [
        wire("call", "next", "world", "run"),
        wire("world", "next", "ground", "run"),
        wire("ground", "next", "ball", "run"),
        wire("ball", "next", "count", "run"),
        wire("count", "body", "step", "run"),
        wire("count", "done", "answer", "run"),
        wire("world", "world", "ground", "world"),
        wire("world", "world", "ball", "world"),
        wire("world", "world", "step", "world"),
        wire("groundSize", "value", "ground", "size"),
        wire("groundAt", "value", "ground", "position"),
        wire("ballAt", "value", "ball", "position"),
        wire("ball", "body", "at", "body"),
        wire("at", "value", "height", "vector"),
        wire("height", "value", "answer", "value"),
    ],
    "variables": [],
}

# A loop that counts its ticks into the realtime database
TICKS = {
    "version": 1,
    "nodes": [node("tick", "tick"), node("count", "realtime.set", path="ticks")],
    "edges": [wire("tick", "next", "count", "run"), wire("tick", "count", "count", "value")],
    "variables": [],
}

# A room that greets whoever joins
GREET = {
    "version": 1,
    "nodes": [node("join", "room.join"), node("hello", "room.send", message="hello"), node("tick", "tick", y=200)],
    "edges": [wire("join", "next", "hello", "run"), wire("join", "player", "hello", "player")],
    "variables": [],
}


def test_kumi():
    owner = new_account("kumi.owner@example.com")
    game_id = json.loads(create_game(owner, "Kumi")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}

    def panel(path, body):
        status, _, text = call("POST", f"/api/game/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    def detail(plugin):
        return json.loads(call("GET", f"/api/game/plugin?id={game_id}&pluginId={plugin}", cookie=owner)[2])["plugin"]

    def rpc(name, params):
        status, _, text = call("POST", "/api/plugins/call", {"name": name, "params": params}, extra=key)
        return status, json.loads(text) if text else {}

    # The docs have a page for Kumi, and the page of Luau points at it
    status, _, text = call("GET", "/api/docs/page?slug=kumi")
    page = json.loads(text) if status == 200 else {}
    check(status == 200 and "Code → Kumi" in json.dumps(page, ensure_ascii=False), f"the docs explain Kumi, got {status}")
    check("(kumi)" in call("GET", "/api/docs/page?slug=luau")[2], "the page of Luau points at Kumi")

    compiled = kumi(SUM, "plugin")
    check(compiled["problems"] == [], f"the graph has nothing to fix, got {compiled['problems']}")

    status, body = panel("plugins/create", {"name": "sums", "source": compiled["source"], "graph": SUM})
    check(status == 201, f"a plugin starts as a graph, got {status} {body}")
    plugin = body["id"]
    check(detail(plugin)["graph"] == SUM and detail(plugin)["source"] == compiled["source"], "the graph and its code come back as they were saved")

    status, body = panel("plugins/publish", {"pluginId": plugin})
    check(status == 200 and [handler["name"] for handler in body["handlers"]] == ["sum"], f"the code Kumi wrote publishes, got {status} {body}")
    check(detail(plugin)["versions"][0]["kumi"] is True, "the version keeps its graph")
    check(rpc("sum", {"n": 4}) == (200, {"result": 10}), f"the graph runs, got {rpc('sum', {'n': 4})}")
    check(rpc("sum", {"n": 500}) == (422, {"error": "too_big"}), "its branch fails a big number")

    # Saves keep the graph unless they say otherwise, null turns it into code that stays
    check(panel("plugins/save", {"pluginId": plugin, "source": compiled["source"]})[0] == 200 and detail(plugin)["graph"] == SUM, "a save without a graph keeps it")
    check(panel("plugins/save", {"pluginId": plugin, "source": "x", "graph": [1, 2]})[0] == 400, "a graph is an object")
    check(panel("plugins/save", {"pluginId": plugin, "source": "x", "graph": {"nodes": ["y" * 600000]}})[0] == 400, "a graph has a limit")
    check(panel("plugins/save", {"pluginId": plugin, "source": compiled["source"], "graph": None})[0] == 200, "turn it into code")
    plain = detail(plugin)
    check(plain["graph"] is None and plain["source"] == compiled["source"], "the code stays after the graph is gone")

    # Code to Kumi: code written by hand is drawn, saved as a graph and runs the same
    written = """
ansekai.rpc("double", function(ctx, params)
  local n = params.n or 0
  if n > 1000 then
    ansekai.fail("too_big")
  end
  return n * 2
end, { public = true })
"""
    drawn = subprocess.run(["node", COMPILER], input=json.dumps({"code": written, "kind": "plugin"}), capture_output=True, text=True, timeout=60)
    drawn = json.loads(drawn.stdout)
    check("graph" in drawn and drawn["problems"] == [], f"code written by hand is drawn, got {drawn}")
    status, body = panel("plugins/create", {"name": "drawn", "source": drawn["source"], "graph": drawn["graph"]})
    check(status == 201 and panel("plugins/publish", {"pluginId": body["id"]})[0] == 200, f"the drawn code publishes, got {status} {body}")
    check(rpc("double", {"n": 21}) == (200, {"result": 42}) and rpc("double", {"n": 5000}) == (422, {"error": "too_big"}), "the drawn code runs like the written one")
    refused = json.loads(subprocess.run(["node", COMPILER], input=json.dumps({"code": "while true do end", "kind": "plugin"}), capture_output=True, text=True, timeout=60).stdout)
    check(refused.get("line") == 1 and "while" in refused.get("error", ""), f"code Kumi can't draw says where, got {refused}")

    # Physics drawn in Kumi: the ball falls on the box and rests on it
    fall = kumi(FALL, "plugin")
    check(fall["problems"] == [], f"the physics graph has nothing to fix, got {fall['problems']}")
    status, body = panel("plugins/create", {"name": "physics", "source": fall["source"], "graph": FALL})
    check(status == 201 and panel("plugins/publish", {"pluginId": body["id"]})[0] == 200, f"the physics graph publishes, got {status} {body}")
    status, body = rpc("fall", {})
    check(status == 200 and 0.45 <= body["result"] <= 0.52, f"the ball rests on the box, got {status} {body}")

    # A loop and a room drawn in Kumi publish like written ones
    loop = kumi(TICKS, "loop")
    check(loop["problems"] == [], f"the loop has nothing to fix, got {loop['problems']}")
    status, body = panel("loops/create", {"name": "ticks", "tickRate": 1, "source": loop["source"], "graph": TICKS})
    check(status == 201, f"a loop starts as a graph, got {status} {body}")
    check(panel("loops/publish", {"loopId": body["id"]})[0] == 200, "the loop Kumi wrote publishes")
    loop_detail = json.loads(call("GET", f"/api/game/loop?id={game_id}&loopId={body['id']}", cookie=owner)[2])["loop"]
    check(loop_detail["graph"] == TICKS and loop_detail["versions"][0]["kumi"] is True, "a loop keeps its graph")

    room = kumi(GREET, "room")
    check(room["problems"] == [], f"the room has nothing to fix, got {room['problems']}")
    status, body = panel("rooms/templates/create", {"name": "greet", "source": room["source"], "graph": GREET})
    check(status == 201, f"a room starts as a graph, got {status} {body}")
    check(panel("rooms/templates/publish", {"templateId": body["id"]})[0] == 200, "the room Kumi wrote publishes")
    template = json.loads(call("GET", f"/api/game/room-template?id={game_id}&templateId={body['id']}", cookie=owner)[2])["template"]
    check(template["graph"] == GREET, "a template keeps its graph")
    check(panel("rooms/templates/save", {"templateId": body["id"], "graph": None})[0] == 200, "a template turns into code")
