"""What games use and what it costs."""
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


def test_usage():
    owner = new_account("usage.owner@example.com")
    stranger = new_account("usage.stranger@example.com")
    check(give_plan(owner, "studio") == 200, "plan for usage tests")
    first = json.loads(create_game(owner, "Usage One")[2])["game"]["id"]
    second = json.loads(create_game(owner, "Usage Two")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, first)["apiKey"]}

    def usage(game=first, cookie=owner):
        return json.loads(call("GET", f"/api/game/usage?id={game}", cookie=cookie)[2])

    def sql(text):
        return subprocess.run(["psql", *ADMIN, DATABASE, "-Atc", text], check=True, capture_output=True, text=True).stdout.strip()

    def panel(path, body, game=first):
        return call("POST", f"/api/game/realtime/{path}", {"gameId": game, **body}, cookie=owner)

    check(call("GET", f"/api/game/usage?id={first}", cookie=stranger)[0] == 404, "usage of someone else")
    check(call("GET", f"/api/game/usage?id={first}")[0] == 401, "usage needs an account")
    start = usage()
    check(start["storage"] == {"playerData": 0, "realtime": 0, "content": 0, "files": 0, "cache": 0, "accountUsed": 0, "accountLimit": 50000000000, "plan": "studio"}, "a new game is empty")
    check(start["live"] == {"loops": 0, "loopMemory": 0, "cacheMemory": 0, "cacheMemoryLimit": 32000000, "ticksPerSecond": 0, "cpuPercent": 0, "budgetPercent": 0}, f"nothing runs yet, got {start['live']}")
    bill = start["bill"]
    check(bill["planDollars"] == 49 and bill["gameDollars"] == 0 and bill["spentDollars"] == 0 and bill["estimatedDollars"] == 0, f"nothing used, nothing estimated, got {bill}")
    check(start["realtime"]["readBytes"] == 0 and start["realtime"]["readDollarsPerGb"] > 0, "no traffic yet")

    check(call("POST", "/api/game/auth-method", {"gameId": first, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for usage tests")
    session = json.loads(call("POST", "/api/players/register", {"email": "usage@example.com", "password": "a good password"}, extra=key)[2])
    player = {**key, "Authorization": f"Bearer {session['token']}"}

    def data(path, body):
        return call("POST", f"/api/data/{path}", body, extra=player)

    # Sizes: the name and the value as they are saved
    check(data("set", {"key": "gold", "value": 123})[0] == 200, "save a value")
    check(usage()["storage"]["playerData"] == 7, "a key and a number")
    check(data("set", {"key": "gold", "value": 123456})[0] == 200, "a bigger value")
    check(usage()["storage"]["playerData"] == 10, "an update counts the difference")
    check(data("increment", {"key": "gold", "by": 1})[0] == 200, "an increment")
    check(data("delete", {"key": "gold"})[0] == 200, "a delete")
    check(usage()["storage"]["playerData"] == 0, "a delete gives the bytes back")
    check(data("set", {"key": "hero", "value": "abcd"})[0] == 200, "save for the cascade")

    check(panel("set", {"path": "config/v", "value": "1"})[0] == 200, "a realtime value")
    check(panel("set", {"path": "x", "value": 1}, second)[0] == 200, "a value in the other game")
    storage = usage()["storage"]
    check(storage["playerData"] == 10 and storage["realtime"] == 11 and storage["accountUsed"] == 23, "the account adds up all games")
    check(usage(second)["storage"]["realtime"] == 2 and usage(second)["storage"]["accountUsed"] == 23, "the other game sees the same account")

    check(call("POST", "/api/game/player/delete", {"gameId": first, "playerId": session["player"]["id"]}, cookie=owner)[0] == 200, "delete a player")
    check(usage()["storage"]["playerData"] == 0 and usage()["storage"]["accountUsed"] == 13, "a cascade gives the bytes back")

    check(panel("delete", {"path": "x"}, second)[0] == 200, "empty the other game")
    sql(f"DELETE FROM games WHERE id = '{second}'")
    check(usage()["storage"]["accountUsed"] == 11, "a deleted game leaves the account right")

    # The plan is a wall
    session = json.loads(call("POST", "/api/players/register", {"email": "usage2@example.com", "password": "a good password"}, extra=key)[2])
    player = {**key, "Authorization": f"Bearer {session['token']}"}
    check(data("set", {"key": "keep", "value": "abcdefghij"})[0] == 200, "a value before the wall")
    sql("UPDATE users SET storage_bytes = 50000000000 - 5 WHERE email = 'usage.owner@example.com'")

    status, _, text = data("set", {"key": "new", "value": "abcdefghij"})
    check(status == 403 and json.loads(text)["error"] == "storage_full", "a full plan refuses a write")
    check(panel("set", {"path": "config/more", "value": "abcdefghij"})[0] == 403, "the panel hits the same wall")
    check(data("increment", {"key": "count", "by": 1000000})[0] == 403, "an increment hits it too")
    check(usage()["storage"]["accountUsed"] == 49999999995, "a refused write changes nothing")

    fits = data("set", {"key": "ab", "value": 1})
    check(fits[0] == 200, "a write that fits goes through")
    check(data("set", {"key": "keep", "value": "ab"})[0] == 200, "making a value smaller always works")
    sql("UPDATE users SET storage_bytes = 50000000000 + 50 WHERE email = 'usage.owner@example.com'")
    check(data("set", {"key": "keep", "value": "a"})[0] == 200, "over the wall a smaller value still works")
    check(data("delete", {"key": "keep"})[0] == 200, "and a delete too")
    check(data("set", {"key": "ab", "value": 2})[0] == 200, "a value of the same size too")
    check(data("set", {"key": "ab", "value": 22})[0] == 403, "but nothing bigger")

    status, _, text = call("POST", "/api/plan", {"plan": "solo"}, cookie=owner)
    check(status == 409, "a smaller plan needs room")
    sql("UPDATE users SET storage_bytes = 30 WHERE email = 'usage.owner@example.com'")

    # Traffic: what left, what was written
    written = usage()["realtime"]["writeBytes"]
    check(panel("set", {"path": "t", "value": "abc"})[0] == 200, "a write for the meter")
    check(usage()["realtime"]["writeBytes"] == written + 6, "the path and the value are counted")
    check(panel("set", {"path": "t", "value": "toolarge" * 800})[0] == 413, "a refused write")
    check(usage()["realtime"]["writeBytes"] == written + 6, "a refused write costs nothing")

    before = usage()["realtime"]["readBytes"]
    status, _, text = call("POST", "/api/realtime/get", {"path": "t"}, extra=key)
    check(usage()["realtime"]["readBytes"] == before + len(text), "a read counts the bytes that left")
    before += len(text)
    check(call("POST", "/api/realtime/get", {"path": "nothing"}, extra=key)[0] == 404, "a miss")
    check(usage()["realtime"]["readBytes"] == before, "a miss costs nothing")
    json.loads(call("GET", f"/api/game/realtime?id={first}", cookie=owner)[2])
    check(usage()["realtime"]["readBytes"] == before, "the panel reads for free")

    listeners = [Socket(key["X-Ansekai-Key"]) for _ in range(3)]

    for listener in listeners:
        before += len(json.dumps(listener.call("realtime.subscribe", {"path": "t"})["body"], separators=(",", ":")))
        check(listener.call("realtime.ping")["status"] == 200, "a ping")

    check(usage()["realtime"]["readBytes"] == before, "a subscribe counts what it gave, a ping is free")
    check(panel("set", {"path": "t", "value": "def"})[0] == 200, "a write for three listeners")
    size = len(json.dumps(listeners[0].wait_event(), separators=(",", ":")))
    check(usage()["realtime"]["readBytes"] == before + 3 * size, "every listener that hears is a read")

    cost = usage()["realtime"]
    check(abs(cost["readDollars"] - cost["readBytes"] / 1e9 * cost["readDollarsPerGb"]) < 1e-12 and abs(cost["totalDollars"] - cost["readDollars"] - cost["writeDollars"]) < 1e-12, "the bill follows the bytes")

    time.sleep(5.5)
    check(int(sql(f"SELECT read_bytes FROM realtime_usage WHERE game_id = '{first}'")) == cost["readBytes"], "the counts reach the database")
    check(usage()["realtime"]["readBytes"] == cost["readBytes"], "nothing is counted twice")
