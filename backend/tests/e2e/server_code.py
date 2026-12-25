"""Luau on the server: plugins, loops, physics and the settings of plugins."""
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


def test_plugins():
    owner = new_account("plugin.owner@example.com")
    stranger = new_account("plugin.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for plugin tests")
    game_id = json.loads(create_game(owner, "Plugin Game")[2])["game"]["id"]
    other_game = json.loads(create_game(owner, "Plugin Other")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    other_key = {"X-Ansekai-Key": game_detail(owner, other_game)["apiKey"]}
    key = {"X-Ansekai-Key": game_key}

    for game in (game_id, other_game):
        check(call("POST", "/api/game/auth-method", {"gameId": game, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for plugin tests")

    def player(email, game_key_header=key):
        session = json.loads(call("POST", "/api/players/register", {"email": email, "password": "a good password"}, extra=game_key_header)[2])
        return {**game_key_header, "Authorization": f"Bearer {session['token']}"}, session["player"]["id"]

    alice, alice_id = player("plug.alice@example.com")
    bob, bob_id = player("plug.bob@example.com")
    carol, carol_id = player("plug.carol@example.com", other_key)

    def panel(path, body, cookie=owner):
        status, _, text = call("POST", f"/api/game/plugins/{path}", {"gameId": game_id, **body}, cookie=cookie)
        return status, json.loads(text) if text else {}

    def create(name, source):
        status, body = panel("create", {"name": name, "source": source})
        check(status == 201, f"create {name}, got {status} {body}")
        return body["id"]

    def publish(plugin, source=None):
        if source is not None:
            check(panel("save", {"pluginId": plugin, "source": source})[0] == 200, "save a draft")

        return panel("publish", {"pluginId": plugin})

    def install(name, source):
        plugin = create(name, source)
        status, body = publish(plugin)
        check(status == 200, f"publish {name}, got {status} {body}")
        return plugin

    def rpc(name, params=None, who=alice):
        status, _, text = call("POST", "/api/plugins/call", {"name": name, "params": params or {}}, extra=who)
        return status, json.loads(text) if text else {}

    def data(path, body, who=alice):
        return json.loads(call("POST", f"/api/data/{path}", body, extra=who)[2])

    def logs():
        return json.loads(call("GET", f"/api/game/plugins?id={game_id}", cookie=owner)[2])["logs"]

    # Writing and publishing
    check(panel("create", {"name": "first"}, stranger)[0] == 404, "the game of someone else")
    check(panel("create", {"name": "bad name"})[0] == 400, "a bad name")
    check(panel("create", {"name": "big", "source": "x" * 70000})[0] == 413, "a big plugin")
    plugin = create("first", "")
    check(panel("create", {"name": "first"})[0] == 409, "a name is once")
    check(panel("publish", {"pluginId": plugin}, stranger)[0] == 404, "the plugin of someone else")
    check(call("GET", f"/api/game/plugin?id={other_game}&pluginId={plugin}", cookie=owner)[0] == 404, "a plugin stays in its game")

    status, body = publish(plugin, "local x = \n\n)")
    check(status == 400 and body["error"] == "code_error" and ":3:" in body["message"], "a syntax error says its line")
    status, body = publish(plugin, "error('boom')")
    check(status == 400 and "boom" in body["message"], "an error at the top stops the publish")
    status, body = publish(plugin, "ansekai.data.get('x', 'y')")
    check(status == 400 and "inside a handler" in body["message"], "the top can't touch data")
    status, body = publish(plugin, "ansekai.on('moon', function() end)")
    check(status == 400 and "no hook" in body["message"], "an unknown hook")
    status, body = publish(plugin, "ansekai.every('fast', 5, function() end)")
    check(status == 400, "a job can't run that often")
    status, body = publish(plugin, "ansekai.rpc('a', function() end)\nansekai.rpc('a', function() end)")
    check(status == 400 and "twice" in body["message"], "a name twice")
    status, body = publish(plugin, "while true do end")
    check(status == 400 and "time" in body["message"], "an endless top can't be published")
    check(rpc("hello")[0] == 404, "a draft isn't live")

    long_comment = "-- " + "x" * 30000 + "\n"
    status, body = publish(plugin, long_comment + """
ansekai.rpc("hello", function(ctx, params)
  ansekai.log("hello from", ctx.player)
  return { who = ctx.player, plugin = ctx.plugin, twice = params.n * 2, list = { 1, 2, 3 }, nothing = nil }
end)

ansekai.rpc("open", function(ctx)
  return { player = ctx.player ~= nil }
end, { public = true })

ansekai.rpc("broken", function()
  local nothing = nil
  return nothing.field
end)

ansekai.rpc("no", function()
  ansekai.fail("not_enough_gold")
end)
""")
    check(status == 200 and body["liveVersion"] == 1 and len(body["handlers"]) == 4, "a plugin bigger than a normal request")
    check(call("POST", "/api/game/limits", {"gameId": game_id, "module": "auth", "x": "y" * 20000}, cookie=owner)[0] != 200, "other routes keep the small limit")

    status, body = rpc("hello", {"n": 21})
    check(status == 200 and body["result"] == {"who": alice_id, "plugin": "first", "twice": 42, "list": [1, 2, 3]}, f"an rpc, got {body}")
    check(rpc("hello", {"n": 1}, key)[1]["error"] == "not_signed_in", "an rpc needs a player")
    check(rpc("open", who=key)[1]["result"] == {"player": False}, "a public rpc works without one")
    check(rpc("open")[1]["result"] == {"player": True}, "and it knows a player")
    check(rpc("nothing")[1]["error"] == "rpc_not_found", "an unknown rpc")
    check(call("POST", "/api/plugins/call", {"name": "open"}, extra=other_key)[0] == 404, "an rpc stays in its game")
    status, body = rpc("no")
    check(status == 422 and body["error"] == "not_enough_gold", "a fail code reaches the client")
    status, body = rpc("broken")
    check(status == 500 and body == {"error": "plugin_error"}, "a crash shows nothing to the client")
    check(any(line["failed"] and "first:" in line["message"] for line in logs()), "the owner sees the crash with its line")
    check(any("hello from" in line["message"] for line in logs()), "the owner sees the logs")

    # A server without ScyllaDB keeps lines 30 days too, a game that stopped printing doesn't keep its old ones for ever
    for table, column in (("plugin_logs", "plugin"), ("loop_logs", "loop_name"), ("room_logs", "template_name"), ("cheat_logs", "template_name")):
        sql(DATABASE, f"INSERT INTO {table} (game_id, {column}, message, created_at) VALUES ('{game_id}', 'old', 'a month ago', now() - interval '31 days'), "
                      f"('{game_id}', 'old', 'last week', now() - interval '7 days')")

    old_lines = "SELECT count(*) FROM (SELECT message FROM plugin_logs UNION ALL SELECT message FROM loop_logs UNION ALL SELECT message FROM room_logs " \
                "UNION ALL SELECT message FROM cheat_logs) lines WHERE message = '{}'"
    ending = time.time() + 10

    while time.time() < ending and sql(DATABASE, old_lines.format("a month ago")) != "0":
        time.sleep(0.3)

    check(sql(DATABASE, old_lines.format("a month ago")) == "0" and sql(DATABASE, old_lines.format("last week")) == "4", "lines older than 30 days go, newer ones stay")

    # The fence
    fence = install("fence", """
local escapes = {
  os_exit = function() return os.exit end,
  os_execute = function() return os.execute end,
  os_getenv = function() return os.getenv end,
  io = function() return io end,
  debug = function() return debug end,
  load = function() return load end,
  loadstring = function() return loadstring end,
  dofile = function() return dofile end,
  require = function() return require end,
  package = function() return package end,
}

ansekai.rpc("escape", function()
  local found = {}
  for name, read in escapes do
    if read() ~= nil then table.insert(found, name) end
  end
  return found
end)

ansekai.rpc("locked", function()
  local tries = {
    function() string.rep = nil end,
    function() ansekai.data = nil end,
    function() ansekai.data.get = nil end,
    function() math.pi = 3 end,
    function() setmetatable(string, {}) end,
    function() getmetatable("").__index = {} end,
  }
  local broke = 0
  for _, try in tries do
    if pcall(try) then broke += 1 end
  end
  return broke
end)

count = 0
local kept = {}

ansekai.rpc("memory", function()
  count += 1
  table.insert(kept, 1)
  return { count, #kept }
end)
""")
    check(rpc("escape")[1]["result"] == [], "nothing reaches outside")
    check(rpc("locked")[1]["result"] == 0, "the libraries are locked")
    rpc("memory")
    check(rpc("memory")[1]["result"] == [1, 1], "nothing stays between runs")

    # Code that wants to hurt the server
    bombs = {
        "loop": ("plugin_timeout", "while true do end"),
        "catcher": ("plugin_timeout", "while true do pcall(function() while true do end end) end"),
        "wrapped": ("plugin_timeout", "coroutine.wrap(function() while true do end end)()"),
        "pattern": ("plugin_timeout", "return string.match(string.rep('a', 5000), string.rep('a-', 12) .. 'b')"),
        "gsub": ("plugin_timeout", "return string.gsub(string.rep('a', 5000), string.rep('.-', 12) .. 'x', '')"),
        "sort": ("plugin_timeout", "local t = {} for i = 1, 100000 do t[i] = i end while true do table.sort(t, function(a, b) return a > b end) end"),
        "growth": ("plugin_out_of_memory", "local t = {} while true do table.insert(t, string.rep('x', 1000) .. #t) end"),
        "rep": ("plugin_out_of_memory", "return string.rep('x', 1000000000)"),
        "create": ("plugin_error", "return table.create(1000000000, 0)"),
        "buffer": ("plugin_out_of_memory", "return buffer.create(1000000000)"),
        "recursion": ("plugin_error", "local function f() return 1 + f() end return f()"),
        "result": ("plugin_error", "return string.rep('x', 100000)"),
        "self": ("plugin_error", "local t = {} t.t = t return t"),
        "function": ("plugin_error", "return print"),
        "yield": ("plugin_error", "coroutine.yield(1) return 2"),
        "calls": ("plugin_error", "for i = 1, 1000 do ansekai.realtime.get('x') end"),
        "doubling": ("plugin_error", "local t = {} for i = 1, 30 do t = {t, t} end return t"),
        "doubling_set": ("plugin_error", "local t = {} for i = 1, 30 do t = {t, t} end ansekai.realtime.set('bomb', t)"),
        "same_text": ("plugin_error", "local s = string.rep('x', 100000) local t = {} for i = 1, 200 do t[i] = s end ansekai.realtime.set('bomb', t)"),
    }

    install("bombs", "\n".join(f'ansekai.rpc("bomb_{name}", function() {code} end)' for name, (_, code) in bombs.items()))

    for name, (expected, _) in bombs.items():
        started = time.time()
        status, body = rpc(f"bomb_{name}")
        spent = time.time() - started
        check(status == 500 and body["error"] == expected, f"bomb {name} gave {status} {body}")
        check(spent < 2, f"bomb {name} took {spent} seconds")

    threads = [threading.Thread(target=lambda: rpc("bomb_loop")) for _ in range(16)]

    for thread in threads:
        thread.start()

    check(call("GET", "/api/hello")[0] == 200, "the server answers during an attack")

    for thread in threads:
        thread.join()

    # Bytes that aren't text in a line become the sign for them, a line that is too long ends behind a whole letter, and the lines after them are kept
    install("bytes", 'ansekai.rpc("bytes", function() print("bad \\xff byte", "zero \\0 here") ansekai.log("cut! " .. string.rep("ş", 300)) return 1 end)')
    check(rpc("bytes")[0] == 200, "a line of any bytes")
    check(any(line["message"] == "bad \ufffd byte zero \ufffd here" for line in logs()), f"bytes that aren't text become the sign, got {logs()[:3]}")
    check(any(line["message"].startswith("cut! ") and line["message"].endswith("ş") for line in logs()), "no letter is cut in half")
    check(rpc("hello", {"n": 1})[0] == 200 and any("hello from" in line["message"] for line in logs()[:3]), "the lines after them are kept")

    # One run is one transaction
    bank = install("bank", """
ansekai.rpc("give", function(ctx, params)
  ansekai.data.set(ctx.player, "gold", params.gold)
  return ansekai.data.get(ctx.player, "gold")
end)

ansekai.rpc("buy", function(ctx)
  local gold = ansekai.data.get(ctx.player, "gold") or 0
  if gold < 100 then ansekai.fail("not_enough_gold") end
  ansekai.data.set(ctx.player, "gold", gold - 100)
  ansekai.data.set(ctx.player, "sword", true)
  return gold - 100
end)

ansekai.rpc("buy_then_crash", function(ctx)
  ansekai.data.set(ctx.player, "gold", 1)
  ansekai.realtime.set("shop/news", "sold")
  error("late crash")
end)

ansekai.rpc("buy_then_fail", function(ctx)
  ansekai.data.increment(ctx.player, "gold", -50)
  ansekai.fail("changed_my_mind")
end)

ansekai.rpc("hide_fail", function(ctx)
  ansekai.data.set(ctx.player, "gold", 2)
  pcall(function() ansekai.fail("hidden") end)
  return "fine"
end)

ansekai.rpc("hide_timeout", function(ctx)
  ansekai.data.set(ctx.player, "gold", 3)
  pcall(function() while true do end end)
  return "fine"
end)

ansekai.rpc("news", function(ctx, params)
  ansekai.realtime.set("shop/news", params.text)
  return ansekai.realtime.get("shop/news")
end)

ansekai.rpc("steal", function(ctx, params)
  return ansekai.data.get(params.player, "secret")
end)

ansekai.rpc("write_stolen", function(ctx, params)
  ansekai.data.set(params.player, "gold", 1)
end)

ansekai.rpc("check_error", function(ctx, params)
  local good, message = pcall(function() ansekai.data.get(params.player, "x") end)
  return { good, tostring(message) }
end)

ansekai.rpc("types", function(ctx, params)
  ansekai.data.set(ctx.player, "shape", { a = 1, b = { 1, 2 }, c = "x", d = true, e = 1.5 })
  return ansekai.data.list(ctx.player).shape
end)

ansekai.rpc("save_function", function(ctx)
  ansekai.data.set(ctx.player, "bad", print)
end)
""")

    check(rpc("give", {"gold": 150})[1]["result"] == 150, "a write")
    check(rpc("buy")[1]["result"] == 50, "a purchase")
    check(data("get", {"key": "gold"})["entry"]["value"] == 50 and data("get", {"key": "sword"})["entry"]["value"] is True, "both writes stay")
    check(rpc("buy")[1]["error"] == "not_enough_gold", "no money")
    check(data("get", {"key": "gold"})["entry"]["value"] == 50, "nothing changed")

    listener = Socket(game_key)
    listener.call("realtime.subscribe", {"path": "shop"})

    check(rpc("buy_then_crash")[0] == 500, "a crash")
    check(data("get", {"key": "gold"})["entry"]["value"] == 50, "a crash undoes the writes")
    check(call("POST", "/api/realtime/get", {"path": "shop/news"}, extra=key)[0] == 404, "and the realtime writes")
    check(listener.quiet(), "nobody heard a change that was undone")

    check(rpc("buy_then_fail")[1]["error"] == "changed_my_mind", "a fail")
    check(data("get", {"key": "gold"})["entry"]["value"] == 50, "a fail undoes the writes")
    check(rpc("hide_fail")[1]["error"] == "hidden", "pcall can't hide a fail")
    check(data("get", {"key": "gold"})["entry"]["value"] == 50, "a hidden fail undoes the writes")
    check(rpc("hide_timeout")[1]["error"] == "plugin_timeout", "pcall can't hide a timeout")
    check(data("get", {"key": "gold"})["entry"]["value"] == 50, "a hidden timeout undoes the writes")

    check(rpc("news", {"text": "open"})[1]["result"] == "open", "a plugin reads its own write")
    check(listener.wait_event()["value"] == "open", "a kept change reaches listeners")

    # The rules are for clients, the walls between games stay
    check(call("POST", "/api/game/data/rules", {"gameId": game_id, "defaultAccess": "private", "keys": {"gold": "server"}}, cookie=owner)[0] == 200, "gold is for the server")
    check(call("POST", "/api/data/set", {"key": "gold", "value": 999999}, extra=alice)[0] == 403, "a client can't cheat")
    check(rpc("give", {"gold": 70})[1]["result"] == 70, "a plugin writes a server key")

    data("set", {"key": "secret", "value": "bob"}, bob)
    check(rpc("steal", {"player": bob_id})[1]["result"] == "bob", "a plugin reads players of its game")
    data("set", {"key": "secret", "value": "carol"}, carol)
    check(rpc("steal", {"player": carol_id})[0] == 500, "a player of another game can't be read")
    check(rpc("write_stolen", {"player": carol_id})[0] == 500, "or written")
    check(rpc("steal", {"player": "' OR 1=1 --"})[0] == 500, "a bad id is only a bad id")
    check(rpc("check_error", {"player": carol_id})[1]["result"][1].endswith("no such player in this game"), "a plugin can catch that")
    check(json.loads(call("POST", "/api/data/list", {}, extra=carol)[2])["entries"][0]["value"] == "carol", "the other game is untouched")
    check(rpc("types")[1]["result"] == {"a": 1, "b": [1, 2], "c": "x", "d": True, "e": 1.5}, "json goes both ways")
    check(rpc("save_function")[0] == 500, "a function can't be saved")

    subprocess.run(["psql", *ADMIN, DATABASE, "-c", "UPDATE users SET storage_bytes = 500000000000 WHERE email = 'plugin.owner@example.com'"], check=True, capture_output=True)
    check(rpc("give", {"gold": 123456789})[0] == 500, "a plugin hits the wall of the plan too")
    subprocess.run(["psql", *ADMIN, DATABASE, "-c", "UPDATE users SET storage_bytes = 100 WHERE email = 'plugin.owner@example.com'"], check=True, capture_output=True)

    # A test in the panel changes nothing
    source = 'ansekai.rpc("dry", function(ctx) ansekai.data.set(ctx.player, "dry", 1) ansekai.log("in the test") return 7 end)'
    status, body = panel("test", {"pluginId": bank, "source": source, "name": "dry", "playerId": alice_id})
    check(status == 200 and body["outcome"] == "done" and body["value"] == 7 and body["logs"] == ["in the test"], f"a test shows the result, got {body}")
    check(call("POST", "/api/data/get", {"key": "dry"}, extra=alice)[0] == 404, "a test undoes its writes")
    check(rpc("dry")[0] == 404, "a test publishes nothing")
    check(panel("test", {"pluginId": bank, "source": "x x", "name": "dry"})[0] == 400, "a test shows syntax errors")
    check(panel("test", {"pluginId": bank, "source": source, "name": "dry"})[1]["outcome"] == "crashed", "a player is only there if one is picked")
    check(panel("test", {"pluginId": bank, "source": source, "name": "dry", "playerId": carol_id})[0] == 404, "a test can't use another game")

    # Versions
    versions = install("versions", 'ansekai.rpc("version", function() return 1 end)')
    check(publish(versions, 'ansekai.rpc("version", function() return 2 end)')[1]["liveVersion"] == 2, "a second version")
    check(rpc("version")[1]["result"] == 2, "the new code runs at once")
    check(panel("rollback", {"pluginId": versions, "version": 9})[0] == 404, "an unknown version")
    check(panel("rollback", {"pluginId": versions, "version": 1})[1]["liveVersion"] == 1, "go back")
    check(rpc("version")[1]["result"] == 1, "the old code runs")
    detail = json.loads(call("GET", f"/api/game/plugin?id={game_id}&pluginId={versions}", cookie=owner)[2])["plugin"]
    check("return 2" in detail["source"] and [item["version"] for item in detail["versions"]] == [2, 1] and detail["liveVersion"] == 1, "the draft stays, the versions are listed")

    taken = create("taken", 'ansekai.rpc("version", function() end)')
    check(publish(taken)[1]["error"] == "rpc_taken", "an rpc name belongs to one plugin")
    check(rpc("version")[1]["result"] == 1, "a refused publish changes nothing")

    check(panel("enable", {"pluginId": versions, "enabled": False})[0] == 200, "turn off")
    check(rpc("version")[1]["error"] == "rpc_not_found", "an off plugin doesn't answer")
    check(panel("enable", {"pluginId": versions, "enabled": True})[0] == 200, "turn on")
    check(rpc("version")[0] == 200, "an on plugin answers")
    check(panel("delete", {"pluginId": versions})[0] == 200, "delete")
    check(rpc("version")[0] == 404, "a deleted plugin is gone")

    # Hooks and jobs
    install("events", """
ansekai.on("player.registered", function(ctx, event)
  ansekai.data.set(event.player, "starter", 500)
end)

ansekai.on("player.signed_in", function(ctx)
  ansekai.data.increment(ctx.player, "visits", 1)
end)

ansekai.every("tick", 60, function()
  ansekai.realtime.set("clock/ticks", (ansekai.realtime.get("clock/ticks") or 0) + 1)
end)
""")
    dave, _ = player("plug.dave@example.com")
    time.sleep(0.5)
    check(data("get", {"key": "starter"}, dave)["entry"]["value"] == 500, "a hook runs after a sign up")
    call("POST", "/api/players/login", {"email": "plug.dave@example.com", "password": "a good password"}, extra=key)
    time.sleep(0.5)
    check(data("get", {"key": "visits"}, dave)["entry"]["value"] == 1, "a hook runs after a sign in")

    subprocess.run(["psql", *ADMIN, DATABASE, "-c", "UPDATE plugin_handlers SET next_run = now() - interval '1 second' WHERE kind = 'job'"], check=True, capture_output=True)
    time.sleep(5.5)
    check(json.loads(call("POST", "/api/realtime/get", {"path": "clock/ticks"}, extra=key)[2])["node"]["value"] == 1, "a job runs when its time comes")
    time.sleep(5.5)
    check(json.loads(call("POST", "/api/realtime/get", {"path": "clock/ticks"}, extra=key)[2])["node"]["value"] == 1, "and it runs once")

    # Every connection and the settings of the module
    module = {"gameId": game_id, "module": "plugins", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"}
    token = alice["Authorization"].split(" ")[1]
    socket_client = Socket(game_key, module="plugins")
    check(socket_client.call("plugins.call", {"name": "hello", "params": {"n": 2}}, token)["body"]["result"]["twice"] == 4, "an rpc on a socket")
    link = TcpLink(open_link(key, {"module": "plugins"}))
    check(link.call("plugins.call", {"name": "hello", "params": {"n": 3}}, token)["body"]["result"]["twice"] == 6, "an rpc over tcp")
    link = UdpLink(open_link(key, {"module": "plugins"}))
    check(link.call("plugins.call", {"name": "no"}, token)["body"]["error"] == "not_enough_gold", "an rpc over udp")

    check(call("POST", "/api/game/module", {**module, "mode": "http", "sdkAccess": False}, cookie=owner)[0] == 200, "close plugins")
    check(rpc("open", who=key)[1]["error"] == "sdk_disabled", "a closed module refuses")
    check(call("POST", "/api/game/module", {**module, "mode": "http"}, cookie=owner)[0] == 200, "open plugins")

    time.sleep(5.2)
    usage = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["plugins"]
    check(usage["runs"] > 40 and usage["errors"] > 10 and usage["micros"] > 0, f"runs are counted, got {usage}")
    check(usage["includedRuns"] == 100000000 and usage["paidRuns"] == 0 and usage["runDollars"] == 0, "runs inside the plan cost nothing")
    check(usage["cpuSeconds"] > 0 and usage["megabyteMinutes"] > 0 and abs(usage["dollars"] - usage["runDollars"] - usage["cpuDollars"] - usage["memoryDollars"]) < 1e-12,
          f"a plugin pays for its CPU and its memory, got {usage}")

    subprocess.run(["psql", *ADMIN, DATABASE, "-c", f"UPDATE plugin_usage SET runs = runs + 105000000 WHERE game_id = '{game_id}'"], check=True, capture_output=True)
    usage = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["plugins"]
    check(usage["paidRuns"] > 5000000 and abs(usage["runDollars"] - usage["paidRuns"] / 1000000 * usage["dollarsPerMillion"]) < 1e-9, f"only the runs above the plan cost, got {usage}")
    check(rpc("open", who=key)[0] == 200, "going over never stops a game")


def test_loops():
    owner = new_account("loop.owner@example.com")
    stranger = new_account("loop.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for loop tests")
    game_id = json.loads(create_game(owner, "Loop Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}

    def panel(path, body, cookie=owner):
        status, _, text = call("POST", f"/api/game/loops/{path}", {"gameId": game_id, **body}, cookie=cookie)
        return status, json.loads(text) if text else {}

    def make(name, source, rate=10):
        status, body = panel("create", {"name": name, "tickRate": rate})
        check(status == 201, f"create {name}, got {status} {body}")
        loop = body["id"]
        check(panel("save", {"loopId": loop, "source": source})[0] == 200, "save a loop")
        status, body = panel("publish", {"loopId": loop})
        check(status == 200, f"publish {name}, got {status} {body}")
        return loop

    def read(path):
        status, _, text = call("POST", "/api/realtime/get", {"path": path}, extra=key)
        return json.loads(text)["node"]["value"] if status == 200 else None

    def detail(loop):
        return json.loads(call("GET", f"/api/game/loop?id={game_id}&loopId={loop}", cookie=owner)[2])["loop"]

    def logs():
        return json.loads(call("GET", f"/api/game/loops?id={game_id}", cookie=owner)[2])["logs"]

    def wait_for(condition, what, seconds=5):
        ending = time.time() + seconds

        while time.time() < ending:
            if condition():
                return

            time.sleep(0.05)

        check(False, what)

    # Writing them
    check(panel("create", {"name": "x"}, stranger)[0] == 404, "the game of someone else")
    check(panel("create", {"name": "bad name"})[0] == 400, "a bad name")
    check(panel("create", {"name": "fast", "tickRate": 61})[0] == 400, "a rate has a limit")
    check(panel("create", {"name": "slow", "tickRate": 0})[0] == 400, "a rate is at least one")
    check(panel("create", {"name": "large", "source": "x" * 70000})[0] == 413, "a big loop")
    filled = panel("create", {"name": "filled", "source": "ansekai.tick(function() end)"})[1]["id"]
    check(detail(filled)["source"] == "ansekai.tick(function() end)" and panel("publish", {"loopId": filled})[0] == 200, "a loop can start with code")

    def live():
        return json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["live"]

    # The panel sees the last second of the loops
    check(panel("rate", {"loopId": filled, "tickRate": 10})[0] == 200 and panel("start", {"loopId": filled})[0] == 200, "run a loop for the game page")
    wait_for(lambda: live()["loops"] == 1 and 5 <= live()["ticksPerSecond"] <= 12 and live()["loopMemory"] > 0, f"the game page sees the loop, got {live()}", 4)
    check(panel("stop", {"loopId": filled})[0] == 200, "stop it again")
    wait_for(lambda: live() == {**live(), "loops": 0, "ticksPerSecond": 0, "loopMemory": 0}, "a stopped loop leaves nothing", 4)
    empty = panel("create", {"name": "empty"})[1]["id"]
    check(panel("create", {"name": "empty"})[0] == 409, "a name is once")
    check(panel("start", {"loopId": empty})[1]["error"] == "not_published", "a draft can't run")
    check(panel("publish", {"loopId": empty})[1]["error"] == "code_error", "a loop needs a tick")
    panel("save", {"loopId": empty, "source": "ansekai.rpc('x', function() end)"})
    check("only has start" in panel("publish", {"loopId": empty})[1]["message"], "a loop has no rpc")
    panel("save", {"loopId": empty, "source": "ansekai.tick(function() end)\nansekai.tick(function() end)"})
    check("twice" in panel("publish", {"loopId": empty})[1]["message"], "one tick")
    panel("save", {"loopId": empty, "source": "ansekai.data.get('a', 'b')\nansekai.tick(function() end)"})
    check("inside a handler" in panel("publish", {"loopId": empty})[1]["message"], "the top can't touch data")
    check(panel("delete", {"loopId": empty})[0] == 200, "delete a loop")

    plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "not_a_loop", "source": "ansekai.tick(function() end)"}, cookie=owner)[2])["id"]
    status, _, text = call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)
    check(status == 400 and "only a loop" in json.loads(text)["message"], "a plugin has no tick")

    # It keeps running and it keeps its memory
    counter = make("counter", """
local count = 0
local kept = {}

ansekai.start(function(ctx)
  ansekai.realtime.set("loop/started", (ansekai.realtime.get("loop/started") or 0) + 1)
end)

ansekai.tick(function(ctx, seconds)
  count += 1
  table.insert(kept, seconds)
  ansekai.realtime.set("loop/count", count)
  ansekai.realtime.set("loop/rate", ctx.rate)
  ansekai.realtime.set("loop/name", ctx.loop)
end)

ansekai.stop(function()
  ansekai.realtime.set("loop/stopped", count)
end)
""", 20)
    check(detail(counter)["running"] is False and detail(counter)["stats"] is None, "publishing doesn't start it")
    time.sleep(0.2)
    check(read("loop/count") is None, "a stopped loop does nothing")

    # One loop has one name, a second spelling of it would run it a second time
    check(panel("start", {"loopId": counter.upper()})[0] == 404, "an id in capitals is no id")
    check(panel("start", {"loopId": counter})[0] == 200, "start")
    time.sleep(2.05)
    count = read("loop/count")
    check(32 <= count <= 44, f"20 ticks in a second, got {count} in two")
    check(read("loop/started") == 1, "start runs once")
    check(read("loop/rate") == 20 and read("loop/name") == "counter", "ctx says what it is")

    listener = Socket(key["X-Ansekai-Key"])
    listener.call("realtime.subscribe", {"path": "loop/count"})
    check(listener.wait_event()["value"] > count, "clients hear a loop")
    listener.socket.close()

    stats = detail(counter)["stats"]
    check(stats["ticks"] >= count and stats["errors"] == 0 and stats["memory"] > 0, f"stats, got {stats}")

    check(panel("rate", {"loopId": counter, "tickRate": 60})[0] == 200, "a faster rate while running")
    before = read("loop/count")
    time.sleep(1)
    gained = read("loop/count") - before
    check(40 <= gained <= 66, f"a new rate works at once, got {gained}")
    check(read("loop/rate") == 60, "ctx hears the new rate")
    check(panel("rate", {"loopId": counter, "tickRate": 61})[0] == 400, "a rate has a limit")
    check(panel("rate", {"loopId": counter, "tickRate": 20})[0] == 200, "slow down again")

    # A new version takes over at once, the old one says goodbye
    panel("save", {"loopId": counter, "source": 'ansekai.tick(function() ansekai.realtime.set("loop/version", 2) end)'})
    check(panel("publish", {"loopId": counter})[1]["liveVersion"] == 2, "publish while running")
    wait_for(lambda: read("loop/version") == 2, "the new code runs")
    wait_for(lambda: read("loop/stopped") is not None, "the old code ran its stop")
    check(panel("rollback", {"loopId": counter, "version": 1})[0] == 200, "go back while running")
    wait_for(lambda: read("loop/started") == 2, "the old code runs again")

    # The old code breaks while it says goodbye: that is its own end and not the one of the version that runs now
    broken = make("broken-goodbye", """
local held = {}
ansekai.tick(function() ansekai.realtime.set("loop/broken", 1) end)
ansekai.stop(function() while true do held[#held + 1] = buffer.create(1000000) end end)
""", 20)
    check(panel("start", {"loopId": broken})[0] == 200, "start the one that breaks")
    wait_for(lambda: read("loop/broken") == 1, "it runs")
    panel("save", {"loopId": broken, "source": 'ansekai.tick(function() ansekai.realtime.set("loop/broken", 2) end)'})
    check(panel("publish", {"loopId": broken})[0] == 200, "publish over it")
    wait_for(lambda: read("loop/broken") == 2, "the new code runs")
    wait_for(lambda: any("stopped: " in line["message"] and line["loop"] == "broken-goodbye" for line in logs()), "the old one broke")
    check(detail(broken)["running"] is True and detail(broken)["lastError"] is None, f"the loop still counts as running, got {detail(broken)}")
    check(panel("delete", {"loopId": broken})[0] == 200, "delete it")

    check(panel("stop", {"loopId": counter})[0] == 200, "stop")
    time.sleep(0.2)
    stopped = read("loop/count")
    time.sleep(0.3)
    check(read("loop/count") == stopped and detail(counter)["running"] is False, "a stopped loop stays stopped")

    # A tick is a transaction
    undone = make("undone", """
ansekai.tick(function(ctx)
  ansekai.realtime.set("undone/value", 1)
  error("after the write")
end)
""", 20)
    panel("start", {"loopId": undone})
    wait_for(lambda: detail(undone)["running"] is False, "five crashes in a row stop a loop")
    check("after the write" in detail(undone)["lastError"], "the owner sees why")
    check(read("undone/value") is None, "a crashed tick undoes its writes")

    failing = make("failing", """
local tries = 0

ansekai.tick(function()
  tries += 1
  ansekai.realtime.set("failing/tries", tries)
  ansekai.fail("not_now")
end)
""", 20)
    panel("start", {"loopId": failing})
    time.sleep(1)
    check(detail(failing)["running"] is True and read("failing/tries") is None, "a fail undoes the tick and the loop goes on")
    panel("stop", {"loopId": failing})

    # Code that wants to hurt
    bombs = {
        "spin": ("ansekai.tick(function() while true do end end)", "ran out of time"),
        "hide": ("ansekai.tick(function() while true do pcall(function() while true do end end) end end)", "ran out of time"),
        "grow": ("local kept = {}\nansekai.tick(function() while true do table.insert(kept, string.rep('x', 100000) .. #kept) end end)", "memory"),
        "pattern": ("ansekai.tick(function() return string.match(string.rep('a', 5000), string.rep('a-', 12) .. 'b') end)", "ran out of time"),
    }

    for name, (source, reason) in bombs.items():
        loop = make(f"bomb_{name}", source, 60)
        panel("start", {"loopId": loop})
        wait_for(lambda: detail(loop)["running"] is False, f"bomb {name} is stopped")
        check(reason in detail(loop)["lastError"], f"bomb {name} says why, got {detail(loop)['lastError']}")
        check(call("GET", "/api/hello")[0] == 200, "the server is fine")

    # Many at once don't stop the API
    spinners = []

    for index in range(4):
        loop = make(f"spin{index}", "ansekai.tick(function() local x = 0 for i = 1, 100000000 do x += i end end)", 60)
        panel("start", {"loopId": loop})
        spinners.append(loop)

    started = time.time()
    check(call("GET", "/api/hello")[0] == 200 and call("POST", "/api/realtime/get", {"path": "x"}, extra=key)[0] == 404, "the API answers next to busy loops")
    check(time.time() - started < 1, "and it answers fast")

    for loop in spinners:
        panel("stop", {"loopId": loop})

    # Too many log lines stay in check
    noisy = make("noisy", 'ansekai.tick(function(ctx) ansekai.log("tick", ctx.tick) end)', 60)
    panel("start", {"loopId": noisy})
    time.sleep(1.2)
    panel("stop", {"loopId": noisy})
    time.sleep(5.2)
    lines = [line for line in logs() if line["loop"] == "noisy" and line["message"].startswith("tick")]
    check(0 < len(lines) <= 45, f"a second of logs has a limit, got {len(lines)}")
    check(any(line["message"] == "stopped" and line["loop"] == "noisy" for line in logs()), "the logs say what happened")

    # A line the database would refuse came back on every flush and held up the lines and the usage after it
    garbled = make("garbled", 'ansekai.tick(function(ctx) print("bad \\xff", ctx.tick) end)', 10)
    panel("start", {"loopId": garbled})
    time.sleep(0.5)
    panel("stop", {"loopId": garbled})
    time.sleep(5.2)
    check(any(line["loop"] == "garbled" and line["message"].startswith("bad \ufffd") for line in logs()), "bytes that aren't text become the sign")
    check(any(line["loop"] == "garbled" and line["message"] == "stopped" for line in logs()), "and the lines after them are kept")

    # Plans
    small = new_account("loop.small@example.com")
    check(call("POST", "/api/plan", {"plan": "solo"}, cookie=small)[0] == 200, "a small plan")
    small_game = json.loads(create_game(small, "Small")[2])["game"]["id"]

    def small_panel(path, body):
        status, _, text = call("POST", f"/api/game/loops/{path}", {"gameId": small_game, **body}, cookie=small)
        return status, json.loads(text) if text else {}

    def small_loop(name, source, rate):
        loop = small_panel("create", {"name": name, "tickRate": rate})[1]["id"]
        small_panel("save", {"loopId": loop, "source": source})
        check(small_panel("publish", {"loopId": loop})[0] == 200, "publish on a small plan")
        return loop

    check(small_panel("create", {"name": "x", "tickRate": 6})[0] == 400, "a plan limits the rate")
    burner = small_loop("burner", "ansekai.tick(function() local start = os.clock() while os.clock() - start < 0.03 do end end)", 5)
    other = small_loop("other", "ansekai.tick(function() end)", 1)
    check(small_panel("rate", {"loopId": burner, "tickRate": 6})[0] == 403, "a plan limits a change too")
    check(small_panel("start", {"loopId": burner})[0] == 200, "start on a small plan")
    check(small_panel("start", {"loopId": other})[1]["error"] == "too_many_running", "a plan limits running loops")
    time.sleep(2.2)
    stats = json.loads(call("GET", f"/api/game/loop?id={small_game}&loopId={burner}", cookie=small)[2])["loop"]["stats"]
    check(stats["skipped"] > 0 and stats["ticks"] <= 6, f"a game can't burn more than its share, got {stats}")
    small_panel("stop", {"loopId": burner})

    busy = make("downgrade", "ansekai.tick(function() end)", 60)
    second = make("downgrade2", "ansekai.tick(function() end)", 10)
    panel("start", {"loopId": busy})
    panel("start", {"loopId": second})
    time.sleep(0.2)
    subprocess.run(["psql", *ADMIN, DATABASE, "-c", f"DELETE FROM games WHERE owner_id = (SELECT id FROM users WHERE email = 'loop.owner@example.com') AND id <> '{game_id}'"], check=True, capture_output=True)
    check(call("POST", "/api/plan", {"plan": "solo"}, cookie=owner)[0] == 200, "a smaller plan")
    check(detail(busy)["tickRate"] == 5 and detail(busy)["running"] is True, "the rate comes down")
    check(detail(second)["running"] is False and detail(second)["stats"] is None, "extra loops stop")
    panel("stop", {"loopId": busy})

    # A test run undoes everything
    source = 'ansekai.start(function() ansekai.log("up") end)\nansekai.tick(function() ansekai.realtime.set("dry/run", 1) ansekai.log("tick") end)'
    status, body = panel("test", {"loopId": busy, "source": source})
    check(status == 200 and body["outcome"] == "done" and body["logs"] == ["up", "tick"], f"a test shows the logs, got {body}")
    check(read("dry/run") is None, "a test undoes its writes")
    check(panel("test", {"loopId": busy, "source": "x x"})[0] == 400, "a test shows syntax errors")
    check(panel("test", {"loopId": busy, "source": "ansekai.tick(function() while true do end end)"})[1]["outcome"] == "timeout", "a test is limited too")

    time.sleep(5.2)
    usage = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["loops"]
    check(usage["ticks"] > 50 and usage["errors"] > 0 and usage["micros"] > 0, f"ticks are counted, got {usage}")

    # Memory over time is what a loop costs
    start = usage["megabyteMinutes"]
    check(start > 0 and abs(usage["memoryDollars"] - start * usage["dollarsPerMegabyteMinute"]) < 1e-12, f"memory is counted, got {usage}")
    check(usage["ticks"] > 0 and usage["tickDollars"] > 0 and usage["cpuSeconds"] > 0 and usage["cpuDollars"] > 0, f"a loop pays for its ticks and its CPU, got {usage}")
    check(abs(usage["dollars"] - usage["memoryDollars"] - usage["cpuDollars"] - usage["tickDollars"]) < 1e-12, "the loop costs are memory, CPU and ticks")
    idle = make("idle", "local kept = table.create(100000, 1)\nansekai.tick(function() return #kept end)", 1)
    panel("start", {"loopId": idle})
    time.sleep(6)
    memory = detail(idle)["stats"]["memory"]
    check(memory > 1000000, f"a loop shows what it holds, got {memory}")
    panel("stop", {"loopId": idle})
    time.sleep(0.4)
    after = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["loops"]["megabyteMinutes"]
    expected = memory / 1000000 * 6 / 60
    check(0.8 * expected < after - start < 1.3 * expected, f"a loop that does nothing still pays for its memory, expected {expected}, got {after - start}")
    time.sleep(5.5)
    later = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["loops"]["megabyteMinutes"]
    check(abs(later - after) < 1e-9, f"a stopped loop pays nothing and nothing is counted twice, got {after} and {later}")


def test_physics():
    owner = new_account("physics.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for physics tests")
    game_id = json.loads(create_game(owner, "Physics Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}

    def install(kind, name, source, extra=None):
        status, _, text = call("POST", f"/api/game/{kind}/create", {"gameId": game_id, "name": name, "source": source, **(extra or {})}, cookie=owner)
        check(status == 201, f"create {name}, got {status} {text}")
        item = json.loads(text)["id"]
        field = "pluginId" if kind == "plugins" else "loopId"
        status, _, text = call("POST", f"/api/game/{kind}/publish", {"gameId": game_id, field: item}, cookie=owner)
        check(status == 200, f"publish {name}, got {status} {text}")
        return item

    def rpc(name):
        status, _, text = call("POST", "/api/plugins/call", {"name": name, "params": {}}, extra=key)
        return status, json.loads(text) if text else {}

    # A plugin simulates a few seconds at once and answers
    install("plugins", "drop", """
local function round(n) return math.floor(n * 100 + 0.5) / 100 end

ansekai.rpc("drop", function()
  local world = ansekai.physics.world({ maxBodies = 16 })
  local ground = world:addBox({ size = vector.create(20, 1, 20), position = vector.create(0, -0.5, 0), motion = "static" })
  local ball = world:addSphere({ radius = 0.5, position = { x = 0, y = 5, z = 0 }, mass = 2 })
  local gate = world:addBox({ size = { 4, 0.2, 4 }, position = { 0, 2, 0 }, motion = "static", sensor = true })
  local touched = {}

  for _ = 1, 120 do
    world:step(1 / 60)

    for _, pair in world:contacts() do
      local other = if pair.a == ball then pair.b else pair.a
      touched[if other == ground then "ground" elseif other == gate then "gate" else "other"] = true
    end
  end

  local hit = world:raycast(vector.create(0, 10, 3), vector.create(0, -10, 3))
  local found = world:body(ball:id())

  ball:remove()

  return {
    resting = round(hit.point.y),
    normal = round(hit.normal.y),
    hitGround = hit.body == ground,
    touched = touched,
    count = world:bodyCount(),
    removed = not ball:valid(),
    same = found == ball,
    name = tostring(ground):sub(1, 5),
  }
end, { public = true })

ansekai.rpc("fall", function()
  local world = ansekai.physics.world()
  local ground = world:addBox({ size = vector.create(20, 1, 20), position = vector.create(0, -0.5, 0), motion = "static" })
  local ball = world:addSphere({ radius = 0.5, position = vector.create(0, 5, 0) })

  for _ = 1, 180 do
    world:step(1 / 60)
  end

  return { y = math.floor(ball:position().y * 100 + 0.5) / 100, moving = ball:active() }
end, { public = true })

ansekai.rpc("mistakes", function()
  local world = ansekai.physics.world({ maxBodies = 1 })
  local results = {}
  local function try(name, f) local ok, message = pcall(f) results[name] = if ok then "ok" else tostring(message) end

  try("motion", function() world:addBox({ motion = "flying" }) end)
  try("size", function() world:addBox({ size = vector.create(0, 1, 1) }) end)
  try("far", function() world:addSphere({ position = vector.create(1e9, 0, 0) }) end)
  local only = world:addSphere({ radius = 1 })
  try("full", function() world:addSphere({ radius = 1 }) end)
  only:remove()
  try("removed", function() return only:position() end)
  try("move", function() world:addSphere({ radius = 1 }):moveTo(vector.create(1, 0, 0), 0.1) end)
  try("metatable", function() return getmetatable(world) end)
  try("change", function() world.step = nil end)
  try("worlds", function() for _ = 1, 4 do ansekai.physics.world() end end)
  return results
end, { public = true })
""")

    status, body = rpc("fall")
    # Jolt lets bodies sink a little into each other, two centimeters at most
    check(status == 200 and 0.46 <= body["result"]["y"] <= 0.51 and body["result"]["moving"] is False, f"a ball falls and sleeps on the ground, got {status} {body}")
    status, body = rpc("drop")
    result = body.get("result", {})
    check(status == 200 and result.get("resting") == 0 and result.get("normal") == 1 and result.get("hitGround") is True, f"a ray finds the ground, got {status} {body}")
    check(result.get("touched") == {"ground": True, "gate": True}, f"contacts say what touched, a sensor too, got {result.get('touched')}")
    check(result.get("count") == 2 and result.get("removed") is True and result.get("same") is True and result.get("name") == "body ", f"bodies by id, equal and removed, got {result}")

    status, body = rpc("mistakes")
    mistakes = body.get("result", {})
    check(status == 200, f"mistakes are errors the code can catch, got {status} {body}")
    check("motion is" in mistakes.get("motion", ""), f"an unknown motion, got {mistakes}")
    check("size must be" in mistakes.get("size", "") and "position must be" in mistakes.get("far", ""), f"sizes and places have limits, got {mistakes}")
    check("world is full" in mistakes.get("full", "") and "was removed" in mistakes.get("removed", ""), f"a full world and a removed body, got {mistakes}")
    check("only a kinematic" in mistakes.get("move", "") and mistakes.get("metatable") == "ok", f"moveTo needs a kinematic body, got {mistakes}")
    check("attempt to index World" in mistakes.get("change", "") and "at most 4 worlds" in mistakes.get("worlds", ""), f"the code can't change the world or make too many, got {mistakes}")

    # Box2D for 2D games, the same shape of API
    install("plugins", "flat", """
local function round(n) return math.floor(n * 100 + 0.5) / 100 end

ansekai.rpc("flat", function()
  local world = ansekai.physics2d.world({ maxBodies = 16 })
  local ground = world:addBox({ size = vector.create(20, 1, 0), position = vector.create(0, -0.5, 0), motion = "static" })
  local ball = world:addCircle({ radius = 0.5, position = { x = 0, y = 5 }, mass = 2 })
  local gate = world:addBox({ size = { 4, 0.2 }, position = { 0, 2 }, motion = "static", sensor = true })
  local touched = {}

  for _ = 1, 240 do
    world:step(1 / 60)

    for _, pair in world:contacts() do
      local other = if pair.a == ball then pair.b else pair.a
      touched[if other == ground then "ground" elseif other == gate then "gate" else "other"] = true
    end
  end

  local hit = world:raycast(vector.create(3, 10, 0), vector.create(3, -10, 0))
  local found = world:body(ball:id())
  local y = round(ball:position().y)
  local resting = not ball:active()

  ball:remove()

  return { y = y, resting = resting, top = round(hit.point.y), normal = round(hit.normal.y), hitGround = hit.body == ground, touched = touched,
           same = found == ball, removed = not ball:valid(), count = world:bodyCount(), gone = world:body(12345) == nil, name = tostring(ground):sub(1, 7) }
end, { public = true })

ansekai.rpc("flatMistakes", function()
  local world = ansekai.physics2d.world({ maxBodies = 1 })
  local results = {}
  local function try(name, f) local ok, message = pcall(f) results[name] = if ok then "ok" else tostring(message) end

  try("motion", function() world:addBox({ motion = "flying" }) end)
  try("size", function() world:addBox({ size = { 0, 1 } }) end)
  local only = world:addCircle({ radius = 1, motion = "kinematic" })
  try("full", function() world:addCircle({ radius = 1 }) end)
  try("move", function() only:moveTo(vector.create(1, 0, 0), 0.1) end)
  only:remove()
  try("removed", function() return only:position() end)
  try("worlds", function() ansekai.physics.world() for _ = 1, 3 do ansekai.physics2d.world() end end)
  return results
end, { public = true })
""")
    status, body = rpc("flat")
    flat = body.get("result", {})
    check(status == 200 and 0.48 <= flat.get("y", 0) <= 0.51 and flat.get("resting") is True, f"a 2D ball falls and sleeps on the ground, got {status} {body}")
    check(flat.get("top") == 0 and flat.get("normal") == 1 and flat.get("hitGround") is True, f"a 2D ray finds the ground, got {flat}")
    check(flat.get("touched") == {"ground": True, "gate": True}, f"2D contacts and a 2D sensor, got {flat}")
    check(flat.get("same") is True and flat.get("removed") is True and flat.get("count") == 2 and flat.get("gone") is True and flat.get("name") == "body2d ", f"2D bodies by id, got {flat}")

    status, body = rpc("flatMistakes")
    mistakes = body.get("result", {})
    check(status == 200 and "motion is" in mistakes.get("motion", "") and "size must be" in mistakes.get("size", ""), f"2D mistakes are errors, got {status} {body}")
    check("world is full" in mistakes.get("full", "") and mistakes.get("move") == "ok" and "was removed" in mistakes.get("removed", ""), f"a full 2D world, a kinematic move, a removed body, got {mistakes}")
    check("at most 4 worlds" in mistakes.get("worlds", ""), f"2D and 3D worlds share the limit, got {mistakes}")

    # Thousands of circles on one spot would make millions of contacts in one step that nothing can stop, a world keeps twice its bodies
    install("plugins", "pile", """
ansekai.rpc("pile", function(ctx, params)
  local world = ansekai.physics2d.world({ maxBodies = params.n })
  for _ = 1, params.n do world:addCircle({ radius = 1, position = { x = 0, y = 0 } }) end
  world:step(1 / 60)
  return #world:contacts()
end, { public = true })
""")

    def pile(count):
        started = time.time()
        status, _, text = call("POST", "/api/plugins/call", {"name": "pile", "params": {"n": count}}, extra=key)
        return status, json.loads(text), time.time() - started

    status, body, _ = pile(100)
    check(status == 200 and 0 < body["result"] <= 200, f"a hundred circles on one spot touch in two hundred pairs at most, got {status} {body}")
    status, body, spent = pile(4000)
    check(spent < SLOWER and (status == 200 or body["error"] in ("plugin_timeout", "plugin_out_of_memory")), f"four thousand stop at once, took {spent} seconds, got {status} {body}")

    # A loop keeps its world between ticks, and its memory counts
    loop = install("loops", "falling", """
local world = ansekai.physics.world()
world:addBox({ size = vector.create(20, 1, 20), position = vector.create(0, -0.5, 0), motion = "static" })
local ball = world:addSphere({ radius = 0.5, position = vector.create(0, 5, 0) })

ansekai.tick(function(ctx, seconds)
  world:step(seconds)
  ansekai.realtime.set("physics/y", math.floor(ball:position().y * 100 + 0.5) / 100)
end)
""", {"tickRate": 30})
    check(call("POST", "/api/game/loops/start", {"gameId": game_id, "loopId": loop}, cookie=owner)[0] == 200, "start the physics loop")

    def height():
        status, _, text = call("POST", "/api/realtime/get", {"path": "physics/y"}, extra=key)
        return json.loads(text)["node"]["value"] if status == 200 else None

    seen = []

    for _ in range(80):
        seen.append(height())

        if seen[-1] is not None and seen[-1] < 0.52:
            break

        time.sleep(0.1)

    # On a busy machine a longer tick sinks the ball a little into the ground the moment it lands, through it would be far below
    falling = [value for value in seen if value is not None]
    check(falling and 0.4 <= falling[-1] < 0.52 and any(value > 1 for value in falling), f"the ball falls in the loop and lands, got {falling}")
    usage = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])
    check(usage["live"]["loopMemory"] > 100_000, f"the world counts as memory of the loop, got {usage['live']}")

    # A loop that keeps running is billed until the end of the month
    bill = usage["bill"]
    held = usage["live"]["loopMemory"] / 1_000_000
    check(bill["estimate"]["loops"] >= held * 60 * 0.00005 and bill["estimatedDollars"] >= bill["estimate"]["loops"] * 0.99, f"the estimate counts the running loop, got {bill}")
    check(usage["live"]["cpuPercent"] > 0, f"the CPU of the game counts its loop, got {usage['live']}")
    check(call("POST", "/api/game/loops/stop", {"gameId": game_id, "loopId": loop}, cookie=owner)[0] == 200, "stop the physics loop")

    # Every kind of work counts for the CPU of the game, a plugin that clients call too
    def cpu():
        return json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["live"]["cpuPercent"]

    time.sleep(2.2)
    check(cpu() == 0, "a quiet game uses no CPU")

    for _ in range(6):
        rpc("fall")

    check(cpu() > 0, "a plugin that a client calls counts for the CPU of its game")

    # A shape moved through a wall hits it on the way, one beside it hits nothing, one that starts inside says how deep
    install("plugins", "casts", """
local function round(n) return math.floor(n * 100 + 0.5) / 100 end

ansekai.rpc("casts", function()
  local world = ansekai.physics.world({ maxBodies = 8 })
  local wall = world:addBox({ size = vector.create(1, 4, 10), position = vector.create(5, 2, 0), motion = "static" })
  local player = { shape = "capsule", radius = 0.4, height = 1 }
  local through = world:castShape(player, vector.create(0, 1, 0), vector.create(10, 1, 0))
  local beside = world:castShape(player, vector.create(0, 1, 8), vector.create(10, 1, 8))
  local inside = world:castShape({ shape = "sphere", radius = 0.5 }, vector.create(5, 1, 0), vector.create(5, 1, 1))
  -- A box 3 long in z beside the wall reaches it, turned to lie along x it passes
  local straight = world:castShape({ shape = "box", size = { 0.2, 0.2, 3 } }, vector.create(0, 1, 6), vector.create(10, 1, 6))
  local turned = world:castShape({ shape = "box", size = { 0.2, 0.2, 3 }, rotation = vector.create(0, math.pi / 2, 0) }, vector.create(0, 1, 6), vector.create(10, 1, 6))
  local ok, problem = pcall(function() return world:castShape({ shape = "teapot" }, vector.create(0, 0, 0), vector.create(1, 0, 0)) end)
  return {
    through = { fraction = round(through.fraction), x = round(through.point.x), normal = round(through.normal.x), wall = through.body == wall },
    beside = beside == nil,
    inside = { fraction = inside.fraction, deep = inside.depth > 0 },
    turned = turned == nil,
    straight = straight ~= nil,
    problem = tostring(problem),
  }
end, { public = true })
""")
    status, body = rpc("casts")
    casts = body.get("result", {})
    # The capsule of radius 0.4 reaches the face at x 4.5 when its center is at 4.1, 41% of the way
    check(status == 200 and casts.get("through") == {"fraction": 0.41, "x": 4.5, "normal": -1, "wall": True}, f"a cast through a wall hits its near face, got {status} {body}")
    check(casts.get("beside") is True and casts.get("straight") is True and casts.get("turned") is True,
          f"a cast beside it hits nothing, a long box reaches the wall and turned along its way it passes, got {casts}")
    check(casts.get("inside") == {"fraction": 0, "deep": True}, f"a cast that starts inside says so, got {casts}")
    check("box" in casts.get("problem", ""), f"an unknown shape is an error, got {casts}")



def test_hostile_arguments():
    # Code of any game, a free one too, hands the server arguments that run code of their own or grow without end: the server stays up
    owner = new_account("hostile.owner@example.com")
    game_id = json.loads(create_game(owner, "Hostile Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}

    def install(name, source):
        status, _, text = call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": name, "source": source}, cookie=owner)
        check(status == 201, f"create {name}, got {status} {text}")
        status, _, text = call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": json.loads(text)["id"]}, cookie=owner)
        check(status == 200, f"publish {name}, got {status} {text}")

    def rpc(name, timeout=5):
        started = time.time()
        status, _, text = call("POST", "/api/plugins/call", {"name": name, "params": {}}, extra=key)
        return status, json.loads(text) if text else {}, time.time() - started

    # A vector whose __index removes the body it is read for: the body was checked before, Box2D and Jolt would write into a freed one
    install("hooks", """
local function sneaky(remove)
  return setmetatable({}, { __index = function() remove() return 1 end })
end

ansekai.rpc("hooks", function()
  local results = {}

  local flat = ansekai.physics2d.world({ maxBodies = 4 })
  local circle = flat:addCircle({ radius = 1 })
  local function try(name, body, f)
    local ok, message = pcall(f)
    results[name] = { ok = ok, message = tostring(message), valid = body:valid() }
  end

  try("position2d", circle, function() circle:setPosition(sneaky(function() circle:remove() end)) end)
  try("velocity2d", circle, function() circle:setVelocity(sneaky(function() circle:remove() end)) end)
  local mover = flat:addCircle({ radius = 1, motion = "kinematic" })
  try("move2d", mover, function() mover:moveTo(sneaky(function() mover:remove() end), 0.1) end)
  try("options2d", circle, function() flat:addCircle(setmetatable({}, { __index = function() circle:remove() return 1 end })) end)

  local world = ansekai.physics.world({ maxBodies = 4 })
  local ball = world:addSphere({ radius = 1 })

  try("position3d", ball, function() ball:setPosition(sneaky(function() ball:remove() end)) end)
  try("velocity3d", ball, function() ball:setVelocity(sneaky(function() ball:remove() end)) end)

  flat:step(1 / 60)
  world:step(1 / 60)

  return results
end, { public = true })
""")

    status, body, _ = rpc("hooks")
    results = body.get("result", {})
    check(status == 200 and len(results) == 6, f"every hostile vector got an answer and the server is up, got {status} {body}")

    for name, result in results.items():
        if name == "options2d":
            # Options are read without __index, the fields it would give don't exist and the code in it never runs
            check(result["valid"] is True, f"options run no code of their table, got {result}")
        else:
            check(result["ok"] is False and "must be" in result["message"] and result["valid"] is True, f"{name}: the vector is refused before any code of it runs, got {result}")

    # print with thousands of copies of one big text: Luau holds it once, the line of the log would copy it every time
    install("loud", """
ansekai.rpc("loud", function()
  local text = string.rep("x", 6000000)

  for _ = 1, 20 do
    print(table.unpack(table.create(300, text)))
  end

  return true
end, { public = true })
""")

    # Sensors on one spot with every other body: Box2D finds their overlaps outside the limit of pairs, a sensor for each body would be millions
    install("sensors", """
ansekai.rpc("sensors", function()
  local world = ansekai.physics2d.world({ maxBodies = 4096 })
  local made = 0
  local last
  local ok, message = pcall(function()
    for _ = 1, 2048 do last = world:addCircle({ radius = 1, position = { 0, 0 }, sensor = true }) made += 1 end
  end)
  last:remove()
  local again, why = pcall(function() world:addCircle({ radius = 1, position = { 0, 0 }, sensor = true }) end)
  for _ = 1, 2048 - made do world:addCircle({ radius = 1, position = { 0, 0 } }) end
  for _ = 1, 3 do world:step(1 / 60) end
  return { made = made, refused = tostring(message), again = again, why = tostring(why) }
end, { public = true })
""")

    status, body, spent = rpc("sensors")
    sensors = body.get("result", {})
    check(status == 200 and sensors.get("made") == 16 and "at most 16 sensors" in sensors.get("refused", ""), f"a world of 4096 bodies takes 16 sensors, got {status} {body}")
    check(sensors.get("again") is True, f"a removed sensor gives its place back, got {sensors}")
    check(spent < 1, f"and its steps stay short, took {spent:.1f} seconds")

    # Thousands of jobs would each take a place in the queue of runs every minute, the hooks of the sign ins of other games fell out of it
    many = "\n".join(f'ansekai.every("job{index}", 60, function() end)' for index in range(70))
    status, _, text = call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "many", "source": many}, cookie=owner)
    created = json.loads(text)
    status, _, text = call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": created.get("id")}, cookie=owner)
    check(status == 400 and "at most 64 jobs" in text, f"a plugin has at most 64 jobs, got {status} {text}")

    # Numbers with no integer or a time that is zero as a float: NaN cast to an integer is undefined, a body moved in no time is infinitely fast
    install("numbers", """
ansekai.rpc("numbers", function()
  local results = {}
  local function try(name, f)
    local ok, message = pcall(f)
    results[name] = ok and "ok" or tostring(message)
  end

  local flat = ansekai.physics2d.world({ maxBodies = 4 })
  local mover = flat:addCircle({ radius = 1, motion = "kinematic" })
  try("move2d", function() mover:moveTo(vector.create(1, 0, 0), 1e-300) end)
  local world = ansekai.physics.world({ maxBodies = 4 })
  local box = world:addBox({ size = vector.create(1, 1, 1), motion = "kinematic" })
  try("move3d", function() box:moveTo(vector.create(1, 0, 0), 1e-300) end)
  try("version", function() ansekai.realtime.set("numbers", 1, 0 / 0) end)
  try("huge", function() ansekai.realtime.set("numbers", 1, 1e300) end)
  try("expires", function() ansekai.storage.url("00000000-0000-0000-0000-000000000000", 0 / 0) end)
  return results
end, { public = true })
""")

    status, body, _ = rpc("numbers")
    numbers = body.get("result", {})
    check(status == 200 and "between 1/240 and 3600" in numbers.get("move2d", "") and "between 1/240 and 3600" in numbers.get("move3d", ""),
          f"moveTo takes no time that is zero as a float, got {status} {body}")
    check("a version is a whole number" in numbers.get("version", "") and "a version is a whole number" in numbers.get("huge", ""),
          f"a version is checked before it becomes an integer, got {numbers}")
    check("expiresIn is between" in numbers.get("expires", ""), f"so is the time of a link, got {numbers}")

    status, body, spent = rpc("loud")
    check(status == 200 and body.get("result") is True and spent < 2, f"a print stops at the size of a line, got {status} {body} in {spent:.1f} seconds")
    check(rpc("hooks")[0] == 200, "and the server goes on")

    check_waits(owner)


def check_waits(owner):
    """A run that waits for a row someone else holds ends soon and says why, and the threads of the server stay free for the others."""
    game_id = json.loads(call("GET", "/api/games", cookie=owner)[2])["games"][0]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    source = """
ansekai.rpc("waits.add", function(ctx, params)
  local fine, problem = pcall(ansekai.data.increment, params.player, "coins", 1)
  return { fine = fine, problem = problem }
end, { public = true })
ansekai.rpc("waits.nobody", function()
  local fine, problem = pcall(ansekai.data.get, "nobody", "coins")
  return { fine = fine, problem = problem }
end, { public = true })
"""
    status, _, text = call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "waits", "source": source}, cookie=owner)
    check(status == 201, f"create waits, got {status} {text}")
    check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": json.loads(text)["id"]}, cookie=owner)[0] == 200, "publish waits")
    player = main_sql(f"INSERT INTO players (game_id) VALUES ('{game_id}') RETURNING id").split("\n")[0]

    def add():
        started = time.time()
        status, _, text = call("POST", "/api/plugins/call", {"name": "waits.add", "params": {"player": player}}, extra=key)
        return status, text, time.time() - started

    check(add()[0] == 200, "a run that finds the row free")
    status, _, text = call("POST", "/api/plugins/call", {"name": "waits.nobody"}, extra=key)
    check(status == 200 and "no such player" in text, f"a text that is no id is no player, got {status} {text}")

    holder = subprocess.Popen(["psql", *ADMIN, "-d", DATABASE, "-c", f"BEGIN; SELECT 1 FROM players WHERE id = '{player}' FOR UPDATE; UPDATE player_data SET key = key WHERE player_id = '{player}'; "
                                                                     "SELECT pg_sleep(4); COMMIT;"], stdout=subprocess.DEVNULL)
    time.sleep(0.7)
    status, text, took = add()
    check(status == 500 and took < 2.5, f"a run that waits for a row ends after a second and a pcall doesn't hide it, got {status} {text} in {took:.1f} s")
    holder.wait()
    check(add()[0] == 200, "the next one finds the database as good as before")
    logs = json.loads(call("GET", f"/api/game/plugins?id={game_id}", cookie=owner)[2])["logs"]
    check(any("took too long" in line["message"] for line in logs), f"the log says why, got {logs[:3]}")


def test_lost_transaction():
    """The connection to the database breaks in the middle of a run: nothing of the run stays, whatever its code catches, and the server goes on."""
    owner = new_account("lost.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for lost transactions")
    game_id = json.loads(create_game(owner, "Lost Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "players")
    session = json.loads(call("POST", "/api/players/register", {"email": "lost@example.com", "password": "a good password"}, extra=key)[2])
    who, player = {**key, "Authorization": f"Bearer {session['token']}"}, session["player"]["id"]
    plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "lost", "source": """
ansekai.rpc("quick", function(ctx) ansekai.data.increment(ctx.player, "quick", 1) return true end)
ansekai.rpc("slow", function(ctx)
  ansekai.data.set(ctx.player, "before", 1)
  local failed = 0
  for round = 1, 40 do
    local good = pcall(ansekai.data.increment, ctx.player, "turns", 1)
    failed += good and 0 or 1
  end
  pcall(ansekai.data.set, ctx.player, "after", 1)
  return failed
end)
"""}, cookie=owner)[2])["id"]
    check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)[0] == 200, "publish the code")
    check(call("POST", "/api/plugins/call", {"name": "slow"}, extra=who)[0] == 200, "it works while the database does")
    sql(DATABASE, f"DELETE FROM player_data WHERE player_id = '{player}'")
    answers = []

    # Runs wait at the row of the player while somebody holds it, their connections end there
    for _ in range(4):
        holder = subprocess.Popen(["psql", *ADMIN, "-d", DATABASE, "-c", f"BEGIN; SELECT 1 FROM players WHERE id = '{player}' FOR UPDATE; SELECT pg_sleep(1); ROLLBACK"],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(0.3)
        callers = [threading.Thread(target=lambda: answers.append(call("POST", "/api/plugins/call", {"name": "slow"}, extra=who)[0])) for _ in range(4)]

        for caller in callers:
            caller.start()

        time.sleep(0.4)
        sql(DATABASE, f"SELECT count(pg_terminate_backend(pid)) FROM pg_stat_activity WHERE datname = '{DATABASE}' AND state <> 'idle' AND pid <> pg_backend_pid() AND query NOT LIKE '%pg_sleep%'")

        for caller in callers:
            caller.join()

        holder.wait()
        time.sleep(1.2)

    check(any(status != 200 for status in answers), f"runs lost their connection, got {answers}")
    ended = answers.count(200)
    ending = time.time() + 10

    while call("POST", "/api/plugins/call", {"name": "quick"}, extra=who)[0] != 200 and time.time() < ending:
        time.sleep(0.2)

    # Every run left all of its work or none, the next ones on the same connections brought nothing of it along
    for _ in range(12):
        check(call("POST", "/api/plugins/call", {"name": "quick"}, extra=who)[0] == 200, "runs after it work")

    turns = sql(DATABASE, f"SELECT coalesce((SELECT value::text FROM player_data WHERE player_id = '{player}' AND key = 'turns'), '0')")
    check(int(turns) == 40 * ended, f"{ended} runs were kept with 40 turns each, got {turns}")
    marks = sql(DATABASE, f"SELECT count(*) FROM player_data WHERE player_id = '{player}' AND key IN ('before', 'after')")
    check(int(marks) == (2 if ended else 0), f"and nothing of the others, got {marks} keys")


def test_plugin_settings():
    owner = new_account("plugin.settings@example.com")
    stranger = new_account("plugin.settings.stranger@example.com")
    game_id = json.loads(create_game(owner, "Plugin Settings")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    key = {"X-Ansekai-Key": game_key}

    def install(name, rpc):
        plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": name, "source": f'ansekai.rpc("{rpc}", function() return "{rpc}" end, {{ public = true }})'}, cookie=owner)[2])["id"]
        check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)[0] == 200, f"publish {name}")
        return plugin

    first = install("first", "a")
    second = install("second", "b")

    def rpc(name):
        status, headers, text = call("POST", "/api/plugins/call", {"name": name}, extra=key)
        return status, headers, json.loads(text) if text else {}

    def module(name, cookie=owner, **settings):
        body = {"gameId": game_id, "module": name, "mode": "http", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls", "sdkAccess": True, **settings}
        return call("POST", "/api/game/module", body, cookie=cookie)[0]

    def own(plugin, value, cookie=owner):
        status, _, text = call("POST", "/api/game/plugins/settings", {"gameId": game_id, "pluginId": plugin, "own": value}, cookie=cookie)
        return status, json.loads(text) if text else {}

    def detail(plugin):
        return json.loads(call("GET", f"/api/game/plugin?id={game_id}&pluginId={plugin}", cookie=owner)[2])["plugin"]

    check(rpc("a")[0] == 200 and rpc("a")[1]["X-Ansekai-Lane"] is None, "a plugin follows the module at first")
    check(detail(first)["ownSettings"] is False, "no own settings yet")
    check(module(f"plugin:{first}") == 400, "no settings for a plugin that follows the module")
    check(module("plugins", sdkAccess=False) == 200 and rpc("a")[2]["error"] == "sdk_disabled", "the module closes every plugin")

    status, body = own(first, True)
    check(status == 200 and body["settings"]["sdkAccess"] is False, "own settings start as a copy of the module")
    check(own(first, True, stranger)[0] == 404, "not for someone else")
    check(detail(first)["ownSettings"] is True, "the plugin has its own settings")
    check(module(f"plugin:{first}") == 200, "open only this plugin")
    status, headers, body = rpc("a")
    check(status == 200 and body["result"] == "a" and headers["X-Ansekai-Lane"] == f"plugin:{first}", "its calls pass and name their road")
    check(rpc("b")[2]["error"] == "sdk_disabled", "the other plugin still follows the module")
    check(module(f"plugin:{first}", cookie=stranger) == 404, "not for someone else either")
    check(module(f"plugin:{second}") == 400, "the other plugin has no own settings")
    check(module("plugin:nothing") == 400, "a bad plugin key")

    # Its own rate limit and connection
    limits = {"gameId": game_id, "module": f"plugin:{first}", "limits": {"rules": [rule("ip", 60, 1, 0)], "allow": [], "block": []}}
    check(call("POST", "/api/game/limits", limits, cookie=owner)[0] == 200, "a limit of one plugin")
    check(rpc("a")[0] == 200 and rpc("a")[0] == 429, "the limit of the plugin counts")
    check(module("plugins") == 200 and rpc("b")[0] == 200, "the module has its own count")
    check(module(f"plugin:{first}", mode="websocket") == 200, "this plugin wants a WebSocket")
    check(rpc("b")[1]["X-Ansekai-Protocol"] is None, "the others stay on HTTP")

    limits["limits"]["rules"] = []
    check(call("POST", "/api/game/limits", limits, cookie=owner)[0] == 200, "no limit again")

    socket = Socket(game_key, module=f"plugin:{first}")
    check(socket.status == 101, "a WebSocket for one plugin")
    reply = socket.call("plugins.call", {"name": "b"})
    check(reply["status"] == 200 and "lane" not in reply, "a plugin of the module on that socket")
    reply = socket.call("plugins.call", {"name": "a"})
    check(reply["status"] == 200 and reply["lane"] == f"plugin:{first}", "and the plugin itself, with its road")
    socket.socket.close()

    # Back to the module
    check(own(first, False)[0] == 200 and detail(first)["ownSettings"] is False, "own settings off")
    status, headers, body = rpc("a")
    check(status == 200 and headers["X-Ansekai-Lane"] is None, "it follows the module again")
    check(sql_count(f"SELECT count(*) FROM game_modules WHERE module = 'plugin:{first}'") == "0", "its settings are gone")
    check(own(first, True)[0] == 200 and call("POST", "/api/game/plugins/delete", {"gameId": game_id, "pluginId": first}, cookie=owner)[0] == 200, "delete a plugin with own settings")
    check(sql_count(f"SELECT count(*) FROM game_modules WHERE module = 'plugin:{first}'") == "0", "its settings go with it")


def test_deploy_keys():
    # A key of a game for tools like the CLI: only the code of its own game, only what its scopes allow, managed by the signed in owner
    owner = new_account("deploy.owner@example.com")
    stranger = new_account("deploy.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for deploy keys")
    game_id = json.loads(create_game(owner, "Deploy Game")[2])["game"]["id"]
    other_game = json.loads(create_game(owner, "Deploy Other")[2])["game"]["id"]

    def make(scopes, name="ci", cookie=owner, game=game_id):
        status, _, text = call("POST", "/api/deploy-keys/create", {"gameId": game, "name": name, "scopes": scopes}, cookie=cookie)
        return status, json.loads(text) if text else {}

    def with_key(secret, method, path, body=None):
        status, _, text = call(method, path, body, extra={"Authorization": f"Bearer {secret}"})
        return status, json.loads(text) if text else {}

    check(make([])[0] == 400 and make(["read", "everything"])[0] == 400, "scopes are a list of known ones")
    check(make(["read"], name="")[0] == 400, "a key has a name")
    check(make(["read"], cookie=stranger)[0] == 404, "only the owner makes keys")
    status, made = make(["write", "read"])
    secret = made.get("secret", "")
    check(status == 201 and secret.startswith("ansekai_dk_") and made["key"]["scopes"] == ["read", "write"] and secret.startswith(made["key"]["prefix"]),
          f"a key is shown once with its scopes in order, got {status} {made}")
    check(main_sql(f"SELECT count(*) FROM deploy_keys WHERE key_hash = '{secret}'") == "0", "only its hash is kept")
    told = mail_to("deploy.owner@example.com", "security_changed")
    check(told is not None and "A new deploy key was made" in mail_text(told) and "read, write" in mail_text(told), "the owner hears about a new key")

    check(with_key(secret, "GET", "/api/deploy/whoami") == (200, {"gameId": game_id, "game": "Deploy Game", "key": "ci", "scopes": ["read", "write"]}), "a tool checks its key")
    check(with_key("ansekai_dk_" + "0" * 48, "GET", "/api/deploy/whoami")[0] == 401 and call("GET", "/api/deploy/whoami")[0] == 401, "a wrong key or none")

    # What the scopes allow
    source = "ansekai.rpc('hello', function(ctx) return 'hi' end)"
    status, plugin = with_key(secret, "POST", "/api/game/plugins/create", {"gameId": game_id, "name": "hello", "source": source})
    check(status == 201, f"write makes a plugin, got {status} {plugin}")
    check(with_key(secret, "POST", "/api/game/plugins/save", {"gameId": game_id, "pluginId": plugin["id"], "source": source + " -- v2"})[0] == 200, "and saves it")
    status, listed = with_key(secret, "GET", f"/api/game/plugins?id={game_id}")
    check(status == 200 and [item["name"] for item in listed["plugins"]] == ["hello"], "read lists them")
    status, detail = with_key(secret, "GET", f"/api/game/plugin?id={game_id}&pluginId={plugin['id']}")
    check(status == 200 and detail["plugin"]["source"].endswith("-- v2"), "and reads the code")
    check(with_key(secret, "POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin["id"]})[0] == 404, "publish needs its scope")
    check(with_key(secret, "POST", "/api/game/plugins/delete", {"gameId": game_id, "pluginId": plugin["id"]})[0] == 404, "so does delete")

    # Nothing else of the account or the game
    check(with_key(secret, "GET", f"/api/game/plugins?id={other_game}")[0] == 404, "another game of the same owner stays closed")
    # The key was checked for the game of the query and the handler took the one of the body: a request names one game or none
    status, sneaked = with_key(secret, "POST", f"/api/game/plugins/create?id={game_id}", {"gameId": other_game, "name": "sneak", "source": source})
    check(status == 400 and sneaked.get("error") == "game_mismatch", f"a key can't name another game in the body, got {status} {sneaked}")
    check(with_key(secret, "POST", f"/api/game/plugins/create?gameId={game_id}", {"gameId": other_game, "name": "sneak", "source": source})[0] == 400, "nor with gameId in the query")
    check(with_key(secret, "POST", f"/api/game/plugins/create?id={game_id}", {"gameId": 7, "name": "sneak", "source": source})[0] == 400, "nor a game that isn't text")
    check(main_sql(f"SELECT count(*) FROM plugins WHERE game_id = '{other_game}'") == "0", "nothing was made in the other game")
    check(call("POST", f"/api/game/plugins/create?id={game_id}", {"gameId": other_game, "name": "sneak", "source": source}, cookie=owner)[0] == 400,
          "the panel names one game too")
    check(with_key(secret, "GET", f"/api/game?id={game_id}")[0] == 401, "the rest of the game stays closed")
    check(with_key(secret, "GET", "/api/games")[0] == 401 and with_key(secret, "GET", "/api/auth/me")[0] == 401, "and so does the account")
    check(with_key(secret, "POST", "/api/game/delete", {"gameId": game_id, "name": "Deploy Game"})[0] in (401, 404), "a key can't delete the game")
    check(with_key(secret, "GET", f"/api/deploy-keys?gameId={game_id}")[0] == 404, "a key can't see the keys")
    status, _ = with_key(secret, "POST", "/api/deploy-keys/create", {"gameId": game_id, "name": "more", "scopes": ["delete"]})
    check(status == 404, "nor make itself a stronger one")

    # The owner gives more and takes it back
    key_id = made["key"]["id"]
    status, _, text = call("POST", "/api/deploy-keys/scopes", {"gameId": game_id, "keyId": key_id, "scopes": ["read", "write", "publish"]}, cookie=owner)
    check(status == 200 and json.loads(text)["key"]["scopes"] == ["read", "write", "publish"], "the owner changes the scopes")
    check(call("POST", "/api/deploy-keys/scopes", {"gameId": game_id, "keyId": key_id, "scopes": ["read"]}, cookie=stranger)[0] == 404, "nobody else")
    status, published = with_key(secret, "POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin["id"]})
    check(status == 200, f"publish works with its scope, got {status} {published}")
    status, _, text = call("GET", f"/api/deploy-keys?gameId={game_id}", cookie=owner)
    keys = json.loads(text)["keys"]
    check(status == 200 and len(keys) == 1 and keys[0]["lastUsedAt"] is not None and "secret" not in keys[0], "the panel lists keys with their last use, never the key")

    check(call("POST", "/api/deploy-keys/delete", {"gameId": game_id, "keyId": key_id}, cookie=owner)[0] == 200, "the owner deletes a key")
    check(with_key(secret, "GET", "/api/deploy/whoami")[0] == 401 and with_key(secret, "GET", f"/api/game/plugins?id={game_id}")[0] == 404, "a deleted key works no more")


def test_cli():
    # The CLI against this server: a repository with a plugin, a room template and a loop, pushed and published with a deploy key
    owner = new_account("cli.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for the cli")
    game_id = json.loads(create_game(owner, "CLI Game")[2])["game"]["id"]
    status, _, text = call("POST", "/api/deploy-keys/create", {"gameId": game_id, "name": "ci", "scopes": ["read", "write", "publish"]}, cookie=owner)
    check(status == 201, f"a key for the cli, got {status} {text}")
    secret = json.loads(text)["secret"]
    cli = os.path.join(os.path.dirname(__file__), "..", "..", "..", "SDKs", "cli", "bin", "ansekai.mjs")
    repository = tempfile.mkdtemp(prefix="ansekai-cli-")

    def write(name, text):
        os.makedirs(os.path.dirname(os.path.join(repository, name)), exist_ok=True)

        with open(os.path.join(repository, name), "w") as file:
            file.write(text)

    def run(*args, key=secret):
        done = subprocess.run(["node", cli, *args], cwd=repository, capture_output=True, text=True, timeout=60, env={**os.environ, "ANSEKAI_DEPLOY_KEY": key})
        return done.returncode, done.stdout, done.stderr

    try:
        write("ansekai.json", json.dumps({
            "url": BASE,
            "game": game_id,
            "plugins": {"hello": "server/hello.luau"},
            "rooms": {"lobby": {"file": "server/lobby.luau", "tickRate": 16, "maxPlayers": 8}},
            "loops": {"clock": {"file": "server/clock.luau", "tickRate": 2}},
        }))
        write("server/hello.luau", "ansekai.rpc('hello', function(ctx) return 'hi' end)\n")
        write("server/lobby.luau", "ansekai.tick(function(ctx, seconds) end)\n")
        write("server/clock.luau", "ansekai.tick(function() end)\n")

        code, out, err = run("whoami")
        check(code == 0 and "CLI Game" in out and "read, write, publish" in out, f"the cli knows its game, got {code} {out} {err}")

        code, out, err = run("push")
        check(code == 0 and out == "made plugin hello\nmade room template lobby\nmade loop clock\n", f"push makes what is new, got {code} {out} {err}")
        rooms = json.loads(call("GET", f"/api/game/rooms?id={game_id}", cookie=owner)[2])["templates"]
        check(rooms[0]["tickRate"] == 16 and rooms[0]["maxPlayers"] == 8 and rooms[0]["liveVersion"] is None, "with the settings of ansekai.json, nothing live yet")

        code, out, err = run("push", "--publish")
        check(code == 0 and out.count("published") == 3, f"publish puts all three live, got {code} {out} {err}")
        check(run("push", "--publish")[1] == "Everything is saved and live.\n", "and again does nothing")

        code, out, _ = run("status")
        check(code == 0 and out == "plugin hello: live\nroom template lobby: live\nloop clock: live\n", f"status sees them live, got {out}")

        # A change by hand on the panel shows in status and pull brings it, a change here is kept
        plugin = json.loads(call("GET", f"/api/game/plugins?id={game_id}", cookie=owner)[2])["plugins"][0]["id"]
        call("POST", "/api/game/plugins/save", {"gameId": game_id, "pluginId": plugin, "source": "ansekai.rpc('hello', function(ctx) return 'hey' end)\n"}, cookie=owner)
        check("plugin hello: changed here" in run("status")[1], "status sees the panel changed it")
        code, out, _ = run("pull")
        check(code == 1, "pull keeps the file that differs")
        check(run("pull", "--force", "hello")[0] == 0 and "'hey'" in open(os.path.join(repository, "server/hello.luau")).read(), "pull --force brings the code of the panel")

        # Bad Luau is told with its line and keeps the live version
        write("server/hello.luau", "ansekai.rpc('hello', function(ctx) return end end)\n")
        code, _, err = run("push", "--publish", "hello")
        check(code == 1 and "plugin hello:" in err and ":1:" in err, f"bad code is told with its line, got {code} {err}")
        check(json.loads(call("GET", f"/api/game/plugin?id={game_id}&pluginId={plugin}", cookie=owner)[2])["plugin"]["liveVersion"] == 1, "the live version stays")

        check("isn't one of" in run("status", key="ansekai_dk_" + "0" * 48)[2], "a wrong key is told")
    finally:
        shutil.rmtree(repository, ignore_errors=True)


def test_code_rests(admin, path):
    """The server ended twice while code of a game ran: that code rests, its loop comes back by itself when the rest is over or when the admin lifts it."""
    import faults

    owner = new_account("rest.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for two games")
    record = server_environment["ANSEKAI_STORAGE_PATH"] + ".crashes"
    account = json.loads(call("GET", "/api/auth/me", cookie=owner)[2])["user"]["id"]
    games = {}

    for name in ("Rest Game", "Calm Game"):
        game_id = json.loads(create_game(owner, name)[2])["game"]["id"]

        def panel(path, body):
            status, _, text = call("POST", f"/api/game/{path}", {"gameId": game_id, **body}, cookie=owner)
            check(status in (200, 201), f"{path} of {name}, got {status} {text}")
            return json.loads(text)

        loop = panel("loops/create", {"name": "world", "tickRate": 10})["id"]
        panel("loops/save", {"loopId": loop, "source": "ansekai.tick(function() end)"})
        panel("loops/publish", {"loopId": loop})
        panel("loops/start", {"loopId": loop})
        games[name] = (game_id, loop, game_detail(owner, game_id)["apiKey"])

    def loop_of(name):
        game_id, loop, _ = games[name]
        return json.loads(call("GET", f"/api/game/loop?id={game_id}&loopId={loop}", cookie=owner)[2])["loop"]

    def ticks(name):
        return (loop_of(name)["stats"] or {}).get("ticks", 0)

    def wait_for(condition, what, seconds):
        ending = time.time() + seconds

        while not condition():
            check(time.time() < ending, what)
            time.sleep(0.2)

    def rests():
        members = json.loads(call("GET", "/api/admin/network/databases", cookie=admin, extra={"X-Ansekai-Admin": path})[2])["members"]
        return members[MAIN_NAME]["rests"]

    def start_with(deaths):
        with open(record) as kept:
            build = kept.readline()

        # The server reads it at its start, the times are of deaths that many seconds ago
        server_process["process"].terminate()
        server_process["process"].wait()

        with open(record, "w") as kept:
            kept.write(build + "".join(f"{game} {account} {int(time.time()) - ago:012d}\n" for game, ago in deaths) + "--\n")

        faults.restart_main()

    wait_for(lambda: ticks("Rest Game") > 3 and ticks("Calm Game") > 3, "both loops run", 10)
    check(rests() == [], "nothing rests")

    # A rest that is over in some seconds: the loop waits for it, the one of the other game runs all the time
    day = 24 * 60 * 60
    rest_id = games["Rest Game"][0]
    start_with([(rest_id, day - 9), (rest_id, day - 9)])
    wait_for(lambda: ticks("Calm Game") > 3, "the loop of the other game runs", 10)
    waiting = loop_of("Rest Game")
    check(waiting["running"] is True and "rests here" in (waiting["lastError"] or "") and ticks("Rest Game") == 0, f"the loop waits and says why, got {waiting}")
    wait_for(lambda: ticks("Rest Game") > 3, "the loop runs again when the rest is over", 40)
    check(loop_of("Rest Game")["lastError"] is None, "and says nothing any more")

    # Three deaths of the account: all of its games rest, until the admin says that they aren't to blame
    start_with([(rest_id, 300), (rest_id, 200), (games["Calm Game"][0], 100)])
    kinds = {(rest["game"], rest["account"], rest["name"]) for rest in rests()}
    check(kinds == {(rest_id, "", "Rest Game"), ("", account, "rest.owner@example.com")}, f"the admin sees what rests, got {kinds}")
    time.sleep(1)
    check(ticks("Rest Game") == 0 and ticks("Calm Game") == 0, "no code of the account runs")
    status, _, text = call("POST", "/api/game/loops/publish", {"gameId": games["Calm Game"][0], "loopId": games["Calm Game"][1]}, cookie=owner)
    check(status == 400 and "rests here" in text, f"the owner hears why, got {status} {text}")

    # Not even the compiler looks at it, code with a mistake gets the same answer
    calm, loop, _ = games["Calm Game"]
    check(call("POST", "/api/game/loops/save", {"gameId": calm, "loopId": loop, "source": "this is no code"}, cookie=owner)[0] == 200, "a draft with a mistake")
    status, _, text = call("POST", "/api/game/loops/publish", {"gameId": calm, "loopId": loop}, cookie=owner)
    check(status == 400 and "rests here" in text, f"it isn't compiled, got {status} {text}")

    def lift(body, cookie=admin):
        return call("POST", "/api/admin/network/lift", {"member": MAIN_NAME, **body}, cookie=cookie, extra={"X-Ansekai-Admin": path})[0]

    check(lift({"account": account}, owner) == 404 and lift({"account": rest_id}) == 404 and lift({}) == 404, "only an admin lifts, and only what rests")
    check(lift({"member": "nowhere.example.com", "account": account}) == 404 and call("POST", "/api/network/lift", {"account": account})[0] == 404, "on a server there is")
    check(lift({"account": account}) == 200 and rests() == [], "the admin lifts it")
    wait_for(lambda: ticks("Rest Game") > 3 and ticks("Calm Game") > 3, "all loops run again", 25)

    # The next start knows of nothing, the deaths are forgotten
    faults.restart_main()
    wait_for(lambda: ticks("Rest Game") > 3 and ticks("Calm Game") > 3, "they run after the next start too", 15)
    check(rests() == [], "nothing rests any more")
