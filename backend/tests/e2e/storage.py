"""Files and the cache."""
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


def test_storage():
    owner = new_account("storage.owner@example.com")
    stranger = new_account("storage.stranger@example.com")
    game_id = json.loads(create_game(owner, "Storage Game")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    key = {"X-Ansekai-Key": game_key}
    check(game_detail(owner, game_id)["modules"]["storage"]["settings"] == {}, "storage starts with the defaults")
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for storage tests")

    def sql(text):
        return subprocess.run(["psql", *ADMIN, DATABASE, "-Atc", text], check=True, capture_output=True, text=True).stdout.strip()

    def player(email):
        session = json.loads(call("POST", "/api/players/register", {"email": email, "password": "a good password"}, extra=key)[2])
        return {**key, "Authorization": f"Bearer {session['token']}"}, session["player"]["id"]

    alice, alice_id = player("files.alice@example.com")
    bob, bob_id = player("files.bob@example.com")

    def raw(method, path, body=b"", headers=None, connection=None):
        own = connection is None
        connection = connection or http.client.HTTPConnection("127.0.0.1", PORT, timeout=10)
        connection.request(method, path, body=body, headers={**PANEL, **(headers or {})})
        response = connection.getresponse()
        data = response.read()

        if own:
            connection.close()

        return response.status, response.headers, data

    def upload(data, name="file.bin", who=alice, access=None, file_id=None, content_type="application/octet-stream", extra=""):
        query = {"name": name, **({"access": access} if access else {}), **({"id": file_id} if file_id else {})}
        status, _, text = raw("POST", "/api/storage/upload?" + urllib.parse.urlencode(query) + extra, data, {**who, "Content-Type": content_type})
        return status, json.loads(text) if text else {}

    def files(path, body, who=alice):
        status, _, text = call("POST", f"/api/storage/{path}", body, extra=who)
        return status, json.loads(text) if text else {}

    def download(file_id, who=alice, headers=None, query=""):
        return raw("GET", f"/api/storage/file?id={file_id}{query}", headers={**who, **(headers or {})})

    # Uploads and downloads stream, this one is far bigger than any other request can be
    big = os.urandom(5 * 1000 * 1000 + 17)
    status, body = upload(big, "level.pak")
    check(status == 201, f"upload a big file, got {status} {body}")
    file = body["file"]
    check(file["size"] == len(big) and file["etag"] == hashlib.sha256(big).hexdigest() and file["access"] == "private" and file["ownerId"] == alice_id, "the file as it was sent")
    status, headers, data = download(file["id"])
    check(status == 200 and data == big and headers["Content-Length"] == str(len(big)) and headers["ETag"] == f"\"{file['etag']}\"", "download it back")
    check(headers["Content-Disposition"].startswith('attachment; filename="level.pak"'), "the name goes along")
    check(headers["Content-Security-Policy"] == "sandbox", "a file never runs a script on the site")

    # The uploader picks the type: a page or an SVG only downloads, a picture opens in the tab
    for name, content_type, shown in [("page.html", "text/html", False), ("logo.svg", "image/svg+xml", False), ("face.png", "image/png", True), ("notes.txt", "Text/Plain; charset=utf-8", True)]:
        status, body = upload(b"<script>alert(1)</script>", name, content_type=content_type)
        check(status == 201, f"upload {name}, got {status} {body}")
        headers = download(body["file"]["id"])[1]
        check(headers["Content-Disposition"].startswith("inline;" if shown else "attachment;") and headers["Content-Security-Policy"] == "sandbox", f"{name} is {'shown' if shown else 'downloaded'}")
        check(files("delete", {"id": body["file"]["id"]})[0] == 200, f"{name} goes away")

    status, headers, data = download(file["id"], headers={"Range": "bytes=100-199"})
    check(status == 206 and data == big[100:200] and headers["Content-Range"] == f"bytes 100-199/{len(big)}", "a range")
    check(download(file["id"], headers={"Range": "bytes=-10"})[2] == big[-10:], "the last bytes")
    check(download(file["id"], headers={"Range": f"bytes={len(big)}-"})[0] == 416, "a range after the end")
    check(download(file["id"], headers={"If-None-Match": f"\"{file['etag']}\""})[0] == 304, "an unchanged file")

    # One connection carries an upload, a download and a call after each other
    connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=10)
    first = raw("POST", "/api/storage/upload?name=a.txt", b"hello", {**alice, "Content-Type": "text/plain"}, connection)
    second = raw("GET", f"/api/storage/file?id={json.loads(first[2])['file']['id']}", b"", alice, connection)
    third = raw("POST", "/api/storage/info", json.dumps({"id": file["id"]}).encode(), {**alice, "Content-Type": "application/json"}, connection)
    connection.close()
    check(first[0] == 201 and second[2] == b"hello" and second[1]["Content-Type"] == "text/plain" and third[0] == 200, "keep alive after streams")
    small = json.loads(first[2])["file"]

    check(upload(b"", "empty.bin")[1]["file"]["size"] == 0, "an empty file")
    check(upload(b"x", content_type="text plain")[0] == 400, "a broken content type")
    check(upload(b"x", "")[0] == 400, "a file needs a name")
    check(upload(b"x", "a\nb")[0] == 400, "no control characters in names")
    check(upload(b"x", access="everyone")[0] == 400, "unknown access")
    check(upload(b"x", who=key)[0] == 401, "an upload needs a player")
    check(upload(b"x", who={"X-Ansekai-Key": "wrong"})[0] == 401, "a wrong key")

    # Bigger than the plan without sending the bytes, the server refuses at the head
    connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=10)
    connection.putrequest("POST", "/api/storage/upload?name=huge.bin")
    for name, value in {**PANEL, **alice, "Content-Type": "application/octet-stream", "Content-Length": str(60 * 1000 * 1000)}.items():
        connection.putheader(name, value)
    connection.endheaders()
    response = connection.getresponse()
    answer = response.read()
    check(response.status == 413 and json.loads(answer)["error"] == "file_too_large", f"bigger than the plan allows, got {response.status} {answer[:200]}")
    connection.close()

    # Who reads what
    check(download(file["id"], who=bob)[0] == 404, "a private file of someone else")
    check(download(file["id"], who=key)[0] == 404, "a private file without a player")
    check(files("info", {"id": file["id"]}, bob)[0] == 404, "its info is hidden too")
    check(files("update", {"id": file["id"], "access": "players"}, bob)[0] == 404, "nobody else changes it")
    check(files("update", {"id": file["id"], "access": "players"})[1]["file"]["access"] == "players", "the owner shares it")
    check(download(small["id"], who=bob)[0] == 404, "other files stay private")
    check(download(file["id"], who=bob)[2] == big, "players read a shared file")
    check(download(file["id"], who=key)[0] == 404, "but not without signing in")
    check(files("delete", {"id": file["id"]}, bob)[0] == 403, "only the owner deletes")
    check(files("update", {"id": file["id"], "access": "public", "name": "public.pak"})[0] == 200, "make it public")
    status, headers, data = download(file["id"], who={}, query=f"&key={game_key}")
    check(status == 200 and data == big and headers["Cache-Control"].startswith("public"), "a public file with the key in the address")
    check(download(file["id"], who={})[0] == 401, "but some key is needed")

    status, body = files("url", {"id": small["id"], "expiresIn": 60})
    check(status == 200 and body["url"].startswith("/api/storage/file?id="), "a signed link")
    check(raw("GET", body["url"])[2] == b"hello", "a signed link works without a key")

    # A link goes through the same gate as the game: an address the game blocks for its files gets nothing through a link either
    def storage_limits(**limits):
        body = {"gameId": game_id, "module": "storage", "limits": {"rules": [], "allow": [], "block": [], **limits}}
        check(call("POST", "/api/game/limits", body, cookie=owner)[0] == 200, "limits of the files")

    storage_limits(block=["127.0.0.1"])
    status, _, data = raw("GET", body["url"])
    storage_limits()
    check(status == 403, f"a blocked address can't use a signed link, got {status} {data[:60]}")
    check(raw("GET", body["url"])[2] == b"hello", "and it works again once the address isn't blocked")

    # A link is of the file as it was: when its access or its bytes change, the links made before stop working
    check(files("update", {"id": small["id"], "access": "players"})[0] == 200, "the access of the file changes")
    check(raw("GET", body["url"])[0] == 403, "a link made before the access changed stops working")
    check(files("update", {"id": small["id"], "access": "private"})[0] == 200, "and back")
    status, body = files("url", {"id": small["id"], "expiresIn": 60})
    check(raw("GET", body["url"])[2] == b"hello", "a new link works")
    check(raw("GET", body["url"][:-4] + "0000")[0] == 403, "a changed signature")
    check(raw("GET", re.sub(r"expires=\d+", "expires=1", body["url"]))[0] == 403, "an old link")
    check(files("url", {"id": small["id"]}, bob)[0] == 404, "no links to files that can't be read")
    check(files("url", {"id": small["id"], "expiresIn": 999999999})[0] == 400, "a link lives a week at most")

    # Uploads on their way hold their room: two that each fit alone don't both start when they don't fit together
    room = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["storage"]
    owner_id = json.loads(call("GET", "/api/auth/me", cookie=owner)[2])["user"]["id"]
    filler = room["accountLimit"] - room["accountUsed"] - 1500
    sql(f"UPDATE users SET storage_bytes = storage_bytes + {filler} WHERE id = '{owner_id}'")

    try:
        held = socket.create_connection(("127.0.0.1", PORT), timeout=10)
        head = "".join(f"{name}: {value}\r\n" for name, value in {**PANEL, **alice, "Content-Type": "application/octet-stream", "Content-Length": "1000"}.items())
        held.sendall(f"POST /api/storage/upload?name=held.bin HTTP/1.1\r\nHost: x\r\n{head}\r\n".encode() + b"x" * 10)
        time.sleep(0.5)
        status, body = upload(b"y" * 1000, name="second.bin")
        check(status == 403 and body.get("error") == "storage_full", f"the second upload doesn't fit next to the first one on its way, got {status} {body}")
        held.close()
        time.sleep(0.5)
        status, body = upload(b"y" * 1000, name="second.bin")
        check(status == 201, "once the first one is gone its room is free again")
        check(files("delete", {"id": body["file"]["id"]})[0] == 200, "and the file of this check goes")
    finally:
        sql(f"UPDATE users SET storage_bytes = storage_bytes - {filler} WHERE id = '{owner_id}'")

    # The id stays when the bytes change, the old bytes go to the trash
    old_object = sql(f"SELECT object FROM storage_files WHERE id = '{small['id']}'")
    link = files("url", {"id": small["id"], "expiresIn": 60})[1]["url"]
    status, body = upload(b"hello again", file_id=small["id"], name="")
    check(status == 200 and body["file"]["id"] == small["id"] and body["file"]["size"] == 11 and body["file"]["name"] == "a.txt", "replace keeps the id and the name")
    check(raw("GET", link)[0] == 403, "a link to the old bytes stops working")
    check(download(small["id"])[2] == b"hello again", "the new bytes")
    check(sql(f"SELECT count(*) FROM storage_trash WHERE object = '{old_object}'") == "1", "the old bytes wait for the sweep")
    check(upload(b"x", file_id=small["id"], who=bob)[0] == 404, "nobody else replaces it")

    listing = files("list", {})[1]
    check([entry["name"] for entry in listing["files"]] == ["empty.bin", "a.txt", "public.pak"] and listing["next"] is None, "the files of a player from the newest")
    check([entry["name"] for entry in files("list", {"playerId": alice_id}, bob)[1]["files"]] == ["public.pak"], "others see what is shared")
    check(files("list", {"limit": 1})[1]["next"] is not None, "pages")
    check(files("list", {}, key)[0] == 401, "a list needs a player")

    # Settings of the module
    def settings(cookie=owner, **values):
        body = {"gameId": game_id, "playerUploads": True, "maxFileSize": 10000000, "defaultAccess": "private", "maxFilesPerPlayer": 100, **values}
        return call("POST", "/api/game/storage/settings", body, cookie=cookie)[0]

    check(settings(stranger) == 404, "settings of someone else")
    check(settings(defaultAccess="nobody") == 400, "a bad setting")
    check(settings(maxFilesPerPlayer=4, maxFileSize=1000, defaultAccess="players") == 200, "change the settings")
    status, body = upload(b"y" * 10, "fourth.txt")
    check(status == 201 and body["file"]["access"] == "players", "the default access")
    check(upload(b"y", "fifth.txt")[1].get("error") == "too_many_files", "files of a player have a limit")
    check(upload(b"y" * 2000, "big.txt", who=bob)[1].get("error") == "file_too_large", "the setting of the size")
    check(settings(playerUploads=False) == 200 and upload(b"z", "no.txt", who=bob)[1].get("error") == "uploads_disabled", "uploads can be closed")
    check(settings() == 200, "settings back")

    # The panel
    panel_list = json.loads(call("GET", f"/api/game/storage?id={game_id}", cookie=owner)[2])
    check(panel_list["count"] == 4 and panel_list["bytes"] == len(big) + 11 + 10, "the panel sees every file")
    check(call("GET", f"/api/game/storage?id={game_id}", cookie=stranger)[0] == 404, "the files of someone else")
    status, _, data = raw("GET", f"/api/storage/file?id={small['id']}", headers={"Cookie": owner})
    check(status == 200 and data == b"hello again", "the panel downloads a private file")
    check(raw("GET", f"/api/storage/file?id={small['id']}", headers={"Cookie": stranger})[0] == 404, "but not someone else")
    status, _, text = raw("POST", f"/api/storage/upload?gameId={game_id}&name=banner.png&access=public", b"\x89PNG", {"Cookie": owner, "Content-Type": "image/png"})
    banner = json.loads(text)["file"]
    check(status == 201 and banner["ownerId"] is None, "the panel uploads a file of the game")
    check(call("POST", "/api/game/storage/update", {"gameId": game_id, "fileId": banner["id"], "name": "logo.png"}, cookie=owner)[0] == 200, "the panel renames")
    check(json.loads(call("POST", "/api/game/storage/url", {"gameId": game_id, "fileId": small["id"]}, cookie=owner)[2])["url"].startswith("/api/storage/file"), "the panel signs links")

    # Plugins reach the files of their game
    plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "files", "source": f"""
ansekai.rpc("look", function(ctx, params)
    local file = ansekai.storage.info(params.id)
    local text = ansekai.storage.read(params.id)
    local missing = ansekai.storage.info("00000000-0000-0000-0000-000000000000")
    ansekai.storage.setAccess(params.id, "public")
    return {{ name = file.name, text = text, missing = missing == nil, count = #ansekai.storage.list(ctx.player).files }}
end)
"""}, cookie=owner)[2])["id"]
    check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)[0] == 200, "publish the file plugin")
    status, _, text = call("POST", "/api/plugins/call", {"name": "look", "params": {"id": small["id"]}}, extra=alice)
    check(status == 200 and json.loads(text)["result"] == {"name": "a.txt", "text": "hello again", "missing": True, "count": 4}, f"a plugin reads files, got {status} {text}")
    check(files("info", {"id": small["id"]})[1]["file"]["access"] == "public", "a plugin changes the access")

    # Deleting, the bytes leave with the sweep
    check(files("delete", {"id": small["id"]})[0] == 200, "delete a file")
    check(files("info", {"id": small["id"]})[0] == 404 and download(small["id"])[0] == 404, "it is gone")
    check(call("POST", "/api/game/storage/delete", {"gameId": game_id, "fileId": banner["id"]}, cookie=owner)[0] == 200, "the panel deletes")

    for _ in range(100):
        if sql("SELECT count(*) FROM storage_trash WHERE due_at <= now()") == "0":
            break
        time.sleep(0.1)

    check(sql("SELECT count(*) FROM storage_trash WHERE due_at <= now()") == "0", "the sweep empties the trash")

    # Room and money
    usage = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["files"]
    check(usage["gameBytes"] == len(big) + 10 + 0 and usage["downloadBytes"] >= 3 * len(big), f"the usage of files, got {usage}")
    saves = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["storage"]
    check(saves["files"] == usage["gameBytes"] and saves["accountUsed"] >= usage["gameBytes"] and saves["accountLimit"] == 1000000000, f"files are part of the cloud saves, got {saves}")

    # Player Data and files fill the same cloud saves
    kept = sql("SELECT storage_bytes FROM users WHERE email = 'storage.owner@example.com'")
    sql("UPDATE users SET storage_bytes = 1000000000 - 5 - file_bytes WHERE email = 'storage.owner@example.com'")
    status, body = upload(b"x" * 100, "full.bin")
    check(status == 403 and body["error"] == "storage_full", f"saves leave no room for a file, got {status} {body}")
    sql(f"UPDATE users SET storage_bytes = {kept} WHERE email = 'storage.owner@example.com'")
    check(usage["dollars"] > 0 and usage["dollarsPerGb"] == 0.08, "downloads cost money")

    # Folders, a file keeps its id when it moves
    check(upload(b"x", "bad.txt", extra="&folder=a/../b")[0] == 400, "no steps up in folders")
    check(upload(b"x", "bad.txt", extra="&folder=" + "/".join(["f"] * 17))[0] == 400, "folders have a depth")
    status, body = upload(b"lvl", "one.dat", who=bob, extra="&folder=/levels/forest/")
    check(status == 201 and body["file"]["folder"] == "levels/forest", "an upload into a folder, slashes at the ends go away")
    forest = body["file"]
    upload(b"lvl2", "two.dat", who=bob, extra="&folder=levels")
    upload(b"root", "three.dat", who=bob)
    listing = files("list", {"folder": ""}, bob)[1]
    check([entry["name"] for entry in listing["files"]] == ["three.dat"] and listing["folders"] == [{"name": "levels", "path": "levels", "files": 2, "bytes": 7}], "the root shows its files and folders")
    listing = files("list", {"folder": "levels"}, bob)[1]
    check([entry["name"] for entry in listing["files"]] == ["two.dat"] and [folder["path"] for folder in listing["folders"]] == ["levels/forest"], "one folder down")
    check(len(files("list", {}, bob)[1]["files"]) == 3, "without a folder every folder counts")
    # The private files of another player tell nothing: no folder, no count, no size, no cursor that is the id of one
    listing = files("list", {"playerId": bob_id, "folder": ""}, alice)[1]
    check(listing["files"] == [] and listing["folders"] == [], f"another player sees no private folder of bob, got {listing}")
    check(files("list", {"playerId": bob_id, "limit": 1}, alice)[1]["next"] is None, "nor the id of a private file as the next page")
    check(files("list", {"folder": "a/../b"}, bob)[0] == 400, "a bad folder in a list")
    moved = files("update", {"id": forest["id"], "folder": "maps"}, bob)[1]["file"]
    check(moved["id"] == forest["id"] and moved["folder"] == "maps" and download(forest["id"], who=bob)[2] == b"lvl", "a moved file keeps its id and bytes")

    def folder(path, body):
        status, _, text = call("POST", f"/api/game/storage/{path}", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    check(folder("folder", {"path": "art/empty"})[0] == 201, "the panel makes an empty folder")
    check(folder("folder", {"path": "../x"})[0] == 400, "not a bad one")
    check(call("POST", "/api/game/storage/folder", {"gameId": game_id, "path": "x"}, cookie=stranger)[0] == 404, "not in a game of someone else")
    root = json.loads(call("GET", f"/api/game/storage?id={game_id}&folder=", cookie=owner)[2])
    check([entry["path"] for entry in root["folders"]] == ["art", "levels", "maps"], f"the panel sees every folder, got {root['folders']}")
    check(files("list", {"folder": ""}, bob)[1]["folders"][0]["path"] == "levels" and len(files("list", {"folder": ""}, bob)[1]["folders"]) == 2, "a player doesn't see empty folders of the panel")
    check(folder("folder/move", {"from": "levels", "to": "levels/inner"})[0] == 400, "a folder can't move into itself")
    check(folder("folder/move", {"from": "levels", "to": "worlds"})[0] == 200, "move a folder")
    check(json.loads(call("GET", f"/api/game/storage?id={game_id}&folder=worlds", cookie=owner)[2])["files"][0]["name"] == "two.dat", "its files went along")
    check(folder("folder/move", {"from": "art", "to": "pictures"})[0] == 200, "an empty folder moves too")
    status, body = folder("folder/delete", {"path": "worlds"})
    check(status == 200 and body["files"] == 1, "delete a folder with its files")
    root = json.loads(call("GET", f"/api/game/storage?id={game_id}&folder=", cookie=owner)[2])
    check([entry["path"] for entry in root["folders"]] == ["maps", "pictures"], "what is left")

    # Deleting a player takes the files along
    check(call("POST", "/api/game/player/delete", {"gameId": game_id, "playerId": alice_id}, cookie=owner)[0] == 200, "delete the player")
    check(sql(f"SELECT count(*) FROM storage_files WHERE owner_id = '{alice_id}'") == "0" and sql(f"SELECT file_bytes FROM users u JOIN games g ON g.owner_id = u.id WHERE g.id = '{game_id}'") == sql(f"SELECT COALESCE(sum(size), 0) FROM storage_files WHERE game_id = '{game_id}'"), "the files and their room go with the player")

    # An empty file is a file too: an account has 10000 of them, and one more for every 16 KB of the cloud saves of its plan. Those of a game it deleted count
    # until they are gone, or it would fill one game after the other
    counted = f"SELECT (SELECT files FROM game_storage WHERE game_id = '{game_id}') || ' ' || (SELECT count(*) FROM storage_files WHERE game_id = '{game_id}')"
    check(len(set(sql(counted).split())) == 1, f"the counter of the files is right after all of this, got {sql(counted)}")
    gone = sql(f"INSERT INTO games (owner_id, name, api_key, deleted_at) SELECT owner_id, 'Gone Game', 'gone-' || gen_random_uuid(), now() FROM games WHERE id = '{game_id}' RETURNING id").split()[0]
    sql(f"INSERT INTO storage_files (id, game_id, name, content_type, size, etag, access, object) SELECT gen_random_uuid(), '{gone}', 'n' || n, 'text/plain', 0, '', 'private', 'none/' || gen_random_uuid() "
        "FROM generate_series(1, 62000) n")
    check(sql(f"SELECT files FROM game_storage WHERE game_id = '{gone}'") == "62000", "empty files are counted")
    status, body = upload(b"", who=bob)
    check(status == 403 and body["error"] == "too_many_files", f"an account full of empty files takes no other one, got {status} {body}")
    sql(f"SET session_replication_role = replica; DELETE FROM storage_files WHERE game_id = '{gone}'; UPDATE game_storage SET files = 0 WHERE game_id = '{gone}'")
    check(upload(b"", who=bob)[0] == 201, "then it does again")
    sql(f"INSERT INTO storage_folders (game_id, path) SELECT '{game_id}', 'folder' || n FROM generate_series(1, 10000) n")
    status, _, text = call("POST", "/api/game/storage/folder", {"gameId": game_id, "path": "one more"}, cookie=owner)
    check(status == 403 and json.loads(text)["error"] == "too_many_folders", f"and 10000 empty folders, got {status} {text}")
    sql(f"DELETE FROM storage_folders WHERE game_id = '{game_id}'")


def test_file_tunnels():
    """The bytes of files on a WebSocket of their own and on a stream of WebTransport, with the same checks as over HTTP."""
    owner = new_account("tunnel.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for WebTransport")
    game_id = json.loads(create_game(owner, "File Tunnels")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for tunnels")
    settings = {"gameId": game_id, "playerUploads": True, "maxFileSize": 8000000, "defaultAccess": "private", "maxFilesPerPlayer": 100}
    check(call("POST", "/api/game/storage/settings", settings, cookie=owner)[0] == 200, "players upload")
    token = json.loads(call("POST", "/api/players/register", {"email": "tunnel.player@example.com", "password": "a good password"}, extra={"X-Ansekai-Key": game_key})[2])["token"]
    data = os.urandom(3 * 1024 * 1024 + 5)

    class FileSocket(Socket):
        """A WebSocket of its own for one file."""

        def __init__(self, port=None, wrap=False):
            self.socket = socket.create_connection(("127.0.0.1", port or PORT), timeout=10)

            if wrap:
                context = ssl.create_default_context()
                context.check_hostname = False
                context.verify_mode = ssl.CERT_NONE
                self.socket = context.wrap_socket(self.socket)

            self.buffer = b""
            self.socket.sendall((f"GET /api/socket/file HTTP/1.1\r\nHost: game\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                                 f"Sec-WebSocket-Key: {base64.b64encode(os.urandom(16)).decode()}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())

            while b"\r\n\r\n" not in self.buffer:
                self.buffer += self.socket.recv(4096)

            head, _, self.buffer = self.buffer.partition(b"\r\n\r\n")
            self.status = int(head.split(b" ")[1])

        def move(self, head, body=b""):
            self.socket.sendall(self.frame(1, json.dumps(head).encode()))

            for start in range(0, len(body), 16384):
                self.socket.sendall(self.frame(2, body[start:start + 16384]))

            answer = self.read_text()
            received = b""

            while len(received) < answer.get("length", 0):
                opcode, payload = self.read_frame()
                check(opcode == 2, f"the bytes come in binary messages, got {opcode}")
                received += payload

            return answer, received

    def over_socket(head, body=b"", wrap=False):
        connection = FileSocket(TLS_PORT if wrap else None, wrap)
        check(connection.status == 101, f"a file socket opens, got {connection.status}")
        return connection.move(head, body)

    upload = {"method": "upload", "key": game_key, "token": token, "size": len(data), "name": "level.bin", "folder": "levels", "contentType": "application/octet-stream"}
    answer, _ = over_socket(upload, data)
    check(answer["status"] == 201 and answer["body"]["file"]["size"] == len(data) and answer["body"]["file"]["folder"] == "levels", f"an upload on a websocket, got {answer}")
    file_id = answer["body"]["file"]["id"]

    # A client that sends every byte at once, before the head was even checked, waits like an upload over HTTP and isn't dropped
    rush = os.urandom(4 * 1024 * 1024)
    connection = FileSocket()
    frames = connection.frame(1, json.dumps({**upload, "size": len(rush), "name": "rush.bin"}).encode())
    frames += b"".join(connection.frame(2, rush[start:start + 16384]) for start in range(0, len(rush), 16384))
    connection.socket.sendall(frames)
    answer = connection.read_text()
    check(answer["status"] == 201 and answer["body"]["file"]["size"] == len(rush), f"every byte at once, got {answer}")

    # Far more than the server holds for a connection, faster than the disk: the reading stops and TCP slows the client down, nothing is dropped
    check(call("POST", "/api/game/storage/settings", {**settings, "maxFileSize": 200000000}, cookie=owner)[0] == 200, "room for a big file")
    flood = os.urandom(1024 * 1024) * 64
    connection = FileSocket()
    head = connection.frame(1, json.dumps({**upload, "size": len(flood), "name": "flood.bin"}).encode())
    connection.socket.sendall(head + b"".join(connection.frame(2, flood[start:start + 16384]) for start in range(0, len(flood), 16384)))
    answer = connection.read_text()
    check(answer["status"] == 201 and answer["body"]["file"]["size"] == len(flood), f"a flood of 64 MB, got {answer}")
    check(call("POST", "/api/game/storage/settings", settings, cookie=owner)[0] == 200, "the size back")

    answer, received = over_socket({"method": "download", "key": game_key, "token": token, "id": file_id}, wrap=True)
    check(answer["status"] == 200 and received == data and answer["headers"]["Content-Type"] == "application/octet-stream", "a download on a websocket over tls")
    answer, received = over_socket({"method": "download", "key": game_key, "token": token, "id": file_id, "offset": 10, "length": 5})
    check(answer["status"] == 206 and received == data[10:15] and answer["headers"]["Content-Range"].startswith("bytes 10-14/"), f"a part, got {answer}")

    answer, _ = over_socket({**upload, "token": ""}, b"x" * 10)
    check(answer["status"] == 401 and answer["body"]["error"] == "not_signed_in", f"an upload needs a player, got {answer}")
    answer, _ = over_socket({**upload, "size": 9000000}, b"")
    check(answer["status"] == 413 and answer["body"]["error"] == "file_too_large", f"the size is checked before the bytes, got {answer}")

    # A size no disk has is too large too, whatever a signed number would make of it, and it holds no room of others
    for size in (2 ** 64 - 1, 2 ** 63, 2 ** 63 - 1, 2 ** 48 + 1, 2 ** 48):
        answer, _ = over_socket({**upload, "size": size}, b"x" * 1000)
        check(answer["status"] == 413 and answer["body"]["error"] == "file_too_large", f"a size of {size}, got {answer}")
        connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=10)
        connection.putrequest("POST", "/api/storage/upload?name=huge.bin")
        connection.putheader("X-Ansekai-Key", game_key)
        connection.putheader("Authorization", f"Bearer {token}")
        connection.putheader("Content-Length", str(size))
        connection.endheaders()
        status = connection.getresponse().status
        connection.close()
        check(status in (413, 431), f"a body of {size} bytes over HTTP, got {status}")

    check(over_socket({**upload, "size": 2 ** 64}, b"")[0]["status"] == 400 and over_socket({**upload, "size": -1}, b"")[0]["status"] == 400, "a size is a whole number")
    answer, _ = over_socket({**upload, "name": "fits.bin", "size": 3}, b"abc")
    check(answer["status"] == 201, f"a file that fits still goes in, got {answer}")
    answer, _ = over_socket({"method": "download", "key": game_key, "token": token, "id": "00000000-0000-0000-0000-000000000000"})
    check(answer["status"] == 404 and answer["body"]["error"] == "file_not_found", "a file that isn't there")
    check(over_socket({"method": "delete", "key": game_key})[0]["body"]["error"] == "unknown_method", "only uploads and downloads")

    # A head that breaks a line can't add a header, more bytes than the head said close the socket
    check(over_socket({**upload, "contentType": "text/plain\r\nX-Evil: 1", "size": 1}, b"x")[0]["status"] == 400, "a head can't add headers")
    connection = FileSocket()
    connection.socket.sendall(connection.frame(1, json.dumps({**upload, "size": 4}).encode()) + connection.frame(2, b"too many bytes"))
    connection.socket.settimeout(5)

    try:
        while connection.read_frame()[0] != 8:
            pass

        closed = True
    except (ConnectionError, OSError):
        closed = True

    check(closed, "more bytes than the head said close the socket")

    # Where the bytes go: auto follows the connection of storage, TCP takes WebSockets and UDP WebTransport, the panel can name any road
    def files_road(mode, road=None):
        module = {"gameId": game_id, "module": "storage", "mode": mode, "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"}
        check(call("POST", "/api/game/module", module, cookie=owner)[0] == 200, f"storage on {mode}")
        check(call("POST", "/api/game/storage/settings", {**settings, **({"fileRoad": road} if road else {})}, cookie=owner)[0] == 200, f"files on {road or 'auto'}")
        _, headers, _ = call("POST", "/api/storage/list", {}, extra={"X-Ansekai-Key": game_key, "Authorization": f"Bearer {token}"})
        reply = FileSocketCall(game_key, token)
        return headers.get("X-Ansekai-Files"), reply

    def FileSocketCall(key, player):
        connection = Socket(key, module="storage")
        answer = connection.call("storage.list", {}, player)
        connection.socket.close()
        return answer.get("files")

    for mode, road, expected in (("http", None, "http"), ("websocket", None, "websocket"), ("webtransport", None, "webtransport"), ("websocket", "http", "http"),
                                 ("http", "webtransport", "webtransport")):
        got = files_road(mode, road)
        check(got == (expected, expected), f"storage on {mode} with {road or 'auto'} sends files on {expected}, got {got}")

    check(call("POST", "/api/game/storage/settings", {**settings, "fileRoad": "udp"}, cookie=owner)[0] == 400, "files can't take a road that doesn't stream")

    # Storage streams, so it takes no TCP or UDP, every other module still does
    for mode in ("tcp", "udp"):
        module = {"gameId": game_id, "module": "storage", "mode": mode, "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"}
        check(call("POST", "/api/game/module", module, cookie=owner)[0] == 400, f"storage refuses {mode}")
        check(call("POST", "/api/game/module", {**module, "module": "data"}, cookie=owner)[0] == 200, f"data still takes {mode}")

    # The Web SDK follows storage to the WebSocket, its bytes go there too
    script = os.path.join(os.path.dirname(os.path.abspath(__file__)), "sdk_files.mjs")
    built = os.path.join(os.path.dirname(script), "..", "..", "..", "SDKs", "web", "dist", "index.js")
    if shutil.which("node") and os.path.exists(built):
        # Storage on a WebSocket, then storage on HTTP with its files sent to WebSockets by the panel: the calls stay where they are, the bytes move
        for mode, road, email in (("websocket", None, "tunnel.sdk@example.com"), ("http", "websocket", "tunnel.sdk.road@example.com")):
            files_road(mode, road)
            run = subprocess.run(["node", script, BASE, game_key, email, mode], capture_output=True, text=True, timeout=120)
            check(run.returncode == 0 and run.stdout.strip().endswith("ok"), f"the Web SDK moves files on the WebSocket with storage on {mode}, got {(run.stdout + run.stderr)[-1500:]}")

        files_road("websocket")
    else:
        print("skipped files of the Web SDK: no node or no SDKs/web/dist")

    check("a WebSocket of its own" in call("GET", "/api/docs/page?slug=web-sdk")[2] and "a stream of its own" in call("GET", "/api/docs/page?slug=native-sdk")[2],
          "the docs say where the bytes go")

    # The same over a stream of WebTransport in a session of the modules, each file on a stream of its own beside the calls
    try:
        import asyncio
        from aioquic.asyncio import connect
        from aioquic.asyncio.protocol import QuicConnectionProtocol
        from aioquic.h3.connection import H3_ALPN, H3Connection
        from aioquic.h3.events import HeadersReceived, WebTransportStreamDataReceived
        from aioquic.quic.configuration import QuicConfiguration
    except ImportError:
        print("skipped files over WebTransport: no aioquic")
        return

    class Client(QuicConnectionProtocol):
        def __init__(self, *args, **kwargs):
            super().__init__(*args, **kwargs)
            self.h3 = H3Connection(self._quic, enable_webtransport=True)
            self.status = asyncio.get_event_loop().create_future()
            self.streams = {}
            self.ended = {}

        def quic_event_received(self, event):
            for item in self.h3.handle_event(event):
                if isinstance(item, HeadersReceived) and not self.status.done():
                    self.status.set_result(dict(item.headers).get(b":status"))
                elif isinstance(item, WebTransportStreamDataReceived):
                    self.streams[item.stream_id] = self.streams.get(item.stream_id, b"") + item.data

                    if item.stream_ended and item.stream_id in self.ended and not self.ended[item.stream_id].done():
                        self.ended[item.stream_id].set_result(True)

        async def move(self, head, body=b""):
            stream = self.h3.create_webtransport_stream(self.session)
            text = json.dumps(head).encode()

            self.ended[stream] = asyncio.get_event_loop().create_future()
            self._quic.send_stream_data(stream, b"\x00" + wire_quic_varint_bytes(len(text)) + text)
            self.transmit()

            for start in range(0, len(body), 65536):
                self._quic.send_stream_data(stream, body[start:start + 65536])
                self.transmit()
                await asyncio.sleep(0)

            self._quic.send_stream_data(stream, b"", end_stream=True)
            self.transmit()
            await asyncio.wait_for(self.ended[stream], 30)

            got = self.streams.get(stream, b"")
            size, index = wire_quic_varint(got, 0)
            return json.loads(got[index:index + size]), got[index + size:]

    async def play():
        configuration = QuicConfiguration(is_client=True, alpn_protocols=H3_ALPN, verify_mode=ssl.CERT_NONE, max_datagram_frame_size=65536)

        async with connect("127.0.0.1", TLS_PORT, configuration=configuration, create_protocol=Client) as client:
            client.session = client._quic.get_next_available_stream_id()
            client.h3.send_headers(client.session, [(b":method", b"CONNECT"), (b":protocol", b"webtransport"), (b":scheme", b"https"),
                                                    (b":authority", f"127.0.0.1:{TLS_PORT}".encode()), (b":path", f"/api/webtransport?key={game_key}&module=storage".encode())])
            client.transmit()
            check(await asyncio.wait_for(client.status, 5) == b"200", "a session of the modules")

            # Streams that end before a byte of them came, like a page that gives up at once: each is given back, and the server goes on
            for _ in range(80):
                stream = client._quic.get_next_available_stream_id()
                client._quic._get_or_create_stream_for_send(stream)
                client._quic.reset_stream(stream, 0)
                client.transmit()
                await asyncio.sleep(0.005)

            answer, _ = await client.move({**upload, "name": "quic.bin"}, data)
            check(answer["status"] == 201 and answer["body"]["file"]["size"] == len(data), f"an upload on a stream, got {answer}")
            answer, received = await client.move({"method": "download", "key": game_key, "token": token, "id": answer["body"]["file"]["id"]})
            first = next((index for index in range(len(data)) if index >= len(received) or received[index] != data[index]), -1)
            check(answer["status"] == 200 and answer["length"] == len(data) and received == data, f"a download on a stream, got {answer} and {len(received)} bytes, first difference at {first}")
            answer, received = await client.move({"method": "download", "key": game_key, "token": token, "id": file_id, "offset": 3, "length": 4})
            check(answer["status"] == 206 and received == data[3:7], "a part on a stream")
            answer, _ = await client.move({**upload, "size": 9000000}, b"y" * 70000)
            check(answer["status"] == 413, f"a file too big on a stream, its bytes are thrown away, got {answer}")
            answer, _ = await client.move({**upload, "name": "after.bin", "size": 3}, b"abc")
            check(answer["status"] == 201, "the session goes on after a refusal")

            # Uploads that are given up in the middle leave their streams too
            for _ in range(70):
                stream = client.h3.create_webtransport_stream(client.session)
                head = json.dumps({**upload, "name": "given-up.bin"}).encode()
                client._quic.send_stream_data(stream, b"\x00" + wire_quic_varint_bytes(len(head)) + head + b"z" * 500)
                client.transmit()
                await asyncio.sleep(0.02)
                client._quic.reset_stream(stream, 0)
                client.transmit()

            answer, _ = await client.move({**upload, "size": 2 ** 64 - 1}, b"abc")
            check(answer["status"] == 413, f"a size no disk has on a stream, got {answer}")

            # The limit is of streams at once: a game that loads its files one by one gets every one of them
            for number in range(150):
                answer, received = await client.move({"method": "download", "key": game_key, "token": token, "id": file_id, "offset": number, "length": 1})
                check(answer["status"] == 206 and received == data[number:number + 1], f"file {number} of one session, got {answer}")

    asyncio.run(play())


def test_file_check():
    """The store and the database are compared: bytes no row names go, bytes a row needs stay whatever the trash says."""
    owner = new_account("check.owner@example.com")
    game_id = json.loads(create_game(owner, "File Check")[2])["game"]["id"]

    def upload(name):
        status, _, text = raw_call("POST", f"/api/storage/upload?gameId={game_id}&name={name}", name.encode(), {"Cookie": owner, "Content-Type": "text/plain"})
        check(status == 201, f"upload {name}, got {status} {text}")
        return json.loads(text)["file"]["id"]

    def read(file_id):
        return raw_call("GET", f"/api/storage/file?id={file_id}", headers={"Cookie": owner})[::2]

    kept, orphan = upload("kept.txt"), upload("orphan.txt")
    kept_object, object_of = (sql(DATABASE, f"SELECT object FROM storage_files WHERE id = '{file_id}'") for file_id in (kept, orphan))

    # The trash names bytes a file still needs, like after an answer of the database that got lost
    sql(DATABASE, f"INSERT INTO storage_trash (object) VALUES ('{kept_object}')")

    # A backup put back: the row of a file is gone and nothing told the trash. Its row comes back afterwards to see whether the bytes are still there
    row = sql(DATABASE, f"SELECT row_to_json(f) FROM storage_files f WHERE id = '{orphan}'")
    sql(DATABASE, f"SET session_replication_role = replica; DELETE FROM storage_files WHERE id = '{orphan}'")
    ending = time.time() + 60

    def gone():
        sql(DATABASE, f"SET session_replication_role = replica; INSERT INTO storage_files SELECT * FROM json_populate_record(null::storage_files, '{row}')")
        status, _ = read(orphan)
        sql(DATABASE, f"SET session_replication_role = replica; DELETE FROM storage_files WHERE id = '{orphan}'")
        return status == 404

    while time.time() < ending and not gone():
        time.sleep(1)

    check(gone(), "bytes that no row names leave the store")
    check(sql(DATABASE, f"SELECT count(*) FROM storage_trash WHERE object IN ('{kept_object}', '{object_of}')") == "0", "and the trash is empty again")
    check(read(kept) == (200, b"kept.txt"), "a file keeps its bytes when the trash names them")


def test_cache():
    owner = new_account("cache.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for cache tests")
    game_id = json.loads(create_game(owner, "Cache Game")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    key = {"X-Ansekai-Key": game_key}
    check(game_detail(owner, game_id)["modules"]["cache"]["sdkAccess"] is True, "the cache is a module")
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for cache tests")

    def player(email, game_key_header=key):
        session = json.loads(call("POST", "/api/players/register", {"email": email, "password": "a good password"}, extra=game_key_header)[2])
        return {**game_key_header, "Authorization": f"Bearer {session['token']}"}, session["player"]["id"], session["token"]

    alice, alice_id, alice_token = player("cache.alice@example.com")
    bob, _, _ = player("cache.bob@example.com")

    def cache(path, body, who=alice):
        status, _, text = call("POST", f"/api/cache/{path}", body, extra=who)
        return status, json.loads(text) if text else {}

    def usage(cookie=owner, game=game_id):
        return json.loads(call("GET", f"/api/game/cache?id={game}", cookie=cookie)[2])

    check(cache("get", {"key": "x"}, key)[0] == 401, "the cache needs a token")
    check(cache("get", {"key": "bad key!"})[0] == 400, "bad key name")
    check(cache("get", {"key": "nothing"})[1].get("error") == "key_not_found", "a missing key")

    status, body = cache("set", {"key": "room", "value": {"players": [1, 2]}})
    check(status == 200 and body["entry"]["tier"] == "memory" and body["entry"]["expiresAt"] is None, "memory is the default tier")
    check(cache("get", {"key": "room"})[1]["entry"]["value"] == {"players": [1, 2]}, "read it back")
    check(cache("get", {"key": "room"}, bob)[0] == 404, "a key of a player is only his")
    check(cache("set", {"key": "room", "value": 1, "tier": "moon"})[0] == 400, "an unknown tier")
    check(cache("set", {"key": "room", "value": 1, "ttl": 40 * 24 * 3600})[0] == 400, "an end too far away")
    check(cache("set", {"key": "room", "value": 1, "ttl": "5"})[0] == 400, "an end is whole seconds")
    check(cache("set", {"key": "big", "value": "x" * 12288})[0] == 413, "values have a size")
    check(cache("set", {"key": "none"})[0] == 400, "a write needs a value")

    status, body = cache("set", {"key": "room", "value": 2, "onlyIfAbsent": True})
    check(status == 409 and body["error"] == "key_exists", "only a new key")
    check(cache("get", {"key": "room"})[1]["entry"]["value"] == {"players": [1, 2]}, "the old value stays")
    check(cache("set", {"key": "lock", "value": 1, "onlyIfAbsent": True})[0] == 200, "a new key goes in")

    status, body = cache("set", {"key": "short", "value": "soon gone", "ttl": 1})
    check(status == 200 and body["entry"]["expiresAt"].endswith("Z"), "a key with an end")
    time.sleep(1.2)
    check(cache("get", {"key": "short"})[0] == 404, "the key ran out")

    check(cache("increment", {"key": "hits"})[1]["entry"]["value"] == 1, "increment starts from zero")
    check(cache("increment", {"key": "hits", "by": 2.5})[1]["entry"]["value"] == 3.5, "increment adds")
    check(cache("increment", {"key": "hits", "by": "1"})[0] == 400, "the amount is a number")
    check(cache("increment", {"key": "room"})[1]["error"] == "not_a_number", "only numbers increment")

    # The disk keeps more for longer, the game picks it for each key
    status, body = cache("set", {"key": "level", "value": {"map": "x" * 5000}, "tier": "disk", "ttl": 3600})
    check(status == 200 and body["entry"]["tier"] == "disk", "a key on disk")
    check(cache("get", {"key": "level"})[1]["entry"]["value"] == {"map": "x" * 5000}, "read it from disk")
    check(cache("increment", {"key": "level"})[1]["error"] == "not_a_number", "a disk value is checked too")
    check(cache("increment", {"key": "visits", "tier": "disk"})[1]["entry"]["tier"] == "disk", "a counter on disk")
    check(cache("increment", {"key": "visits"})[1]["entry"] == {"key": "visits", "value": 2, "tier": "disk", "expiresAt": None}, "it stays on disk")

    numbers = usage()
    check(numbers["disk"] > 5000 and numbers["memory"] > 0 and numbers["keys"] == 5, f"the panel sees the cache, got {numbers}")
    storage = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])["storage"]
    check(storage["cache"] == numbers["disk"] and storage["accountUsed"] >= numbers["disk"], "the disk counts against the cloud saves")

    check(cache("set", {"key": "level", "value": 1})[1]["entry"]["tier"] == "memory", "a key moves to memory")
    check(usage()["disk"] < numbers["disk"], "and leaves the disk")

    for disk in (False, True):
        results = []
        name = "race-disk" if disk else "race"
        body = {"key": name, **({"tier": "disk"} if disk else {})}
        threads = [threading.Thread(target=lambda: results.append(cache("increment", body)[0])) for _ in range(20)]

        for thread in threads:
            thread.start()

        for thread in threads:
            thread.join()

        check(results.count(200) == 20 and cache("get", {"key": name})[1]["entry"]["value"] == 20, f"no increment is lost, disk {disk}")

    # The game takes less of the disk than its plan allows, a smaller limit drops its oldest keys at once
    def disk_limit(value):
        status, _, text = call("POST", "/api/game/cache/settings", {"gameId": game_id, "maxDisk": value}, cookie=owner)
        return status, json.loads(text) if text else {}

    check(disk_limit(-1)[1].get("error") == "invalid_limit" and disk_limit(10 ** 12)[1].get("error") == "invalid_limit", "a limit stays inside the plan")
    check(usage()["ownDiskLimit"] is False and usage()["gameDiskLimit"] == usage()["diskLimit"], "the plan is the limit at first")
    check(disk_limit(12000)[0] == 200 and usage()["gameDiskLimit"] == 12000, "a limit of the game")
    check(usage()["disk"] <= 12000, f"a smaller limit drops what doesn't fit, got {usage()['disk']}")

    for name in ("map1", "map2", "map3"):
        check(cache("set", {"key": name, "value": "x" * 5000, "tier": "disk"})[0] == 200, f"a key on a small disk {name}")

    check(cache("get", {"key": "map1"})[0] == 404 and cache("get", {"key": "map3"})[0] == 200 and usage()["disk"] <= 12000, "the oldest key of the game makes room")
    check(disk_limit(0)[0] == 200 and usage()["disk"] == 0, "a limit of zero empties the disk of the game")
    check(cache("set", {"key": "map4", "value": 1, "tier": "disk"})[1].get("error") == "cache_full", "and nothing goes there")
    check(cache("set", {"key": "map4", "value": 1})[0] == 200, "memory still works")
    check(disk_limit(None)[0] == 200 and usage()["ownDiskLimit"] is False, "no limit of its own gives the plan back")

    check(cache("delete", {"key": "room"})[0] == 200 and cache("get", {"key": "room"})[0] == 404, "delete a key")
    check(cache("delete", {"key": "room"})[0] == 404, "a key goes once")

    # Every connection reaches it
    socket_client = Socket(game_key, module="cache")
    reply = socket_client.call("cache.set", {"key": "live", "value": 5}, alice_token)
    check(reply["status"] == 200 and cache("get", {"key": "live"})[1]["entry"]["value"] == 5, "the cache over a WebSocket")
    socket_client.socket.close()

    # Keys of the whole game belong to server code, clients only read them
    check(cache("get", {"key": "top", "shared": True})[0] == 404, "no game key yet")
    check(cache("set", {"key": "top", "value": 1, "shared": True})[1]["error"] == "read_only_key", "a client can't write a game key")
    plugin = json.loads(call("POST", "/api/game/plugins/create", {"gameId": game_id, "name": "cacher", "source": """
ansekai.rpc("cache", function(ctx, params)
  local fresh = ansekai.cache.set("top", { leader = ctx.player }, { ttl = 60, onlyIfAbsent = true })
  local again = ansekai.cache.set("top", { leader = "nobody" }, { onlyIfAbsent = true })
  local count = ansekai.cache.increment("plays", 1, { player = ctx.player, tier = "disk" })
  ansekai.cache.set("note", "from the server", { player = ctx.player })
  return { fresh = fresh, again = again, count = count, top = ansekai.cache.get("top"), note = ansekai.cache.get("note", ctx.player),
           gone = ansekai.cache.delete("nothing"), missing = ansekai.cache.get("nothing") }
end)
"""}, cookie=owner)[2])["id"]
    check(call("POST", "/api/game/plugins/publish", {"gameId": game_id, "pluginId": plugin}, cookie=owner)[0] == 200, "publish the cache plugin")
    status, _, text = call("POST", "/api/plugins/call", {"name": "cache", "params": {}}, extra=alice)
    answer = json.loads(text)
    check(status == 200 and answer["result"] == {"fresh": True, "again": False, "count": 1, "top": {"leader": alice_id}, "note": "from the server", "gone": False},
          f"plugins use the cache, got {status} {answer}")
    check(cache("get", {"key": "top", "shared": True})[1]["entry"]["value"] == {"leader": alice_id}, "a client reads a game key")
    check(cache("get", {"key": "plays"})[1]["entry"]["tier"] == "disk", "a plugin picks the tier")

    check(call("POST", "/api/game/cache/clear", {"gameId": game_id}, cookie=new_account("cache.stranger@example.com"))[0] == 404, "the cache of someone else")
    check(call("POST", "/api/game/cache/clear", {"gameId": game_id}, cookie=owner)[0] == 200, "clear the cache")
    check(usage() == {**usage(), "memory": 0, "disk": 0, "keys": 0} and cache("get", {"key": "live"})[0] == 404, "the cache is empty")

    # The memory of the tests is 3 MB, a small plan keeps 1 MB of it and borrows the rest while it is free
    def filler(email):
        cookie = new_account(email)
        game = json.loads(create_game(cookie, email.split("@")[0])[2])["game"]["id"]
        header = {"X-Ansekai-Key": game_detail(cookie, game)["apiKey"]}
        check(call("POST", "/api/game/auth-method", {"gameId": game, "method": "email_password", "enabled": True}, cookie=cookie)[0] == 200, "method for the filler")
        return cookie, game, player(f"p.{email}", header)[0]

    lender, lender_game, lender_player = filler("cache.lender@example.com")
    keeper, keeper_game, keeper_player = filler("cache.keeper@example.com")
    value = "v" * 10000

    for index in range(250):
        check(cache("set", {"key": f"k{index}", "value": value}, lender_player)[0] == 200, f"borrowed memory {index}")

    check(usage(lender, lender_game)["memory"] > 2_000_000, "a small plan borrows free memory")

    for index in range(60):
        check(cache("set", {"key": f"k{index}", "value": value}, keeper_player)[0] == 200, f"own memory {index}")

    check(cache("get", {"key": "k0"}, lender_player)[0] == 404 and cache("get", {"key": "k249"}, lender_player)[0] == 200, "borrowed keys go first, the oldest of them")
    check(all(cache("get", {"key": f"k{index}"}, keeper_player)[0] == 200 for index in range(60)), "the part of a plan stays")

    for index in range(60, 400):
        check(cache("set", {"key": f"k{index}", "value": value}, keeper_player)[0] == 200, f"borrow back {index}")

    lent = usage(lender, lender_game)["memory"]
    check(900_000 < lent <= 1_000_000, f"what a plan keeps is never taken, got {lent}")
    check(cache("get", {"key": "k60"}, keeper_player)[0] == 404, "a borrower drops its own oldest keys at the end")

    status, _, text = call("POST", "/api/game/delete", {"gameId": keeper_game, "name": "cache.keeper"}, cookie=keeper)
    check(status == 200, f"delete the keeper, got {status} {text}")

    for index in range(250, 400):
        check(cache("set", {"key": f"k{index}", "value": value}, lender_player)[0] == 200, f"memory after the delete {index}")

    check(usage(lender, lender_game)["memory"] > 2_000_000, "a deleted game gave its memory back")
