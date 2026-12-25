"""TLS, the TCP and UDP links, limits of a module and modules that take only their own connection."""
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


def test_tls():
    check(call("GET", "/api/hello", base=SECURE_BASE)[0] == 200, "https works")

    status, headers, _ = sign_up({"email": "tls@example.com", "password": "a good password"}, base=SECURE_BASE)
    check(status == 201, "blocking route over https")
    cookie = session_cookie(headers)
    check(call("GET", "/api/auth/me", cookie=cookie, base=SECURE_BASE)[0] == 200, "session over https")

    hybrid = subprocess.run(["openssl", "s_client", "-connect", f"127.0.0.1:{TLS_PORT}", "-tls1_3", "-groups", "X25519MLKEM768"],
                            input=b"", capture_output=True, timeout=5)
    check(b"X25519MLKEM768" in hybrid.stdout + hybrid.stderr, "tls agrees on the hybrid group")

    plain = socket.create_connection(("127.0.0.1", TLS_PORT), timeout=2)
    plain.sendall(b"GET /api/hello HTTP/1.1\r\nHost: x\r\n\r\n")

    try:
        data = plain.recv(4096)
    except (ConnectionError, TimeoutError):
        data = b""

    check(b"Hello" not in data, "tls port refuses plain text")


def test_links():
    owner = new_account("link.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for link tests")
    game_id = json.loads(create_game(owner, "Link Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    account = {"email": "linker@example.com", "password": "a good password"}

    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for link tests")

    check(call("POST", "/api/link/session", {}, extra=key, base=SECURE_BASE)[0] == 201, "every game can open a link")

    set_auth(owner, game_id, mode="udp")

    status, _, text = call("POST", "/api/link/session", {}, extra=key)
    check(status == 403 and "tls_required" in text, "keys never leave without tls")
    check(call("POST", "/api/link/session", {}, base=SECURE_BASE)[0] == 401, "link needs a key")

    status, headers, _ = call("POST", "/api/players/login", {"email": "ghost@example.com", "password": "a good password"}, extra=key)
    check(status == 401 and headers["X-Ansekai-Protocol"] == "udp", "http still answers and names the road of the module")

    # UDP
    session = open_link(key)
    check(session["udpPort"] == UDP_PORT and session["tcpPort"] == TCP_PORT and session["encryption"] == "chacha20_poly1305", "session names the ports")
    link = UdpLink(session)

    answer = link.call("auth.register", account)
    check(answer["status"] == 201 and answer["body"]["player"]["email"] == account["email"], "register over udp")
    check("protocol" not in answer, "the right road adds nothing")
    token = answer["body"]["token"]

    answer = link.call("auth.me", token=token)
    check(answer["status"] == 200, "session over udp")

    answer = link.call("auth.login", {**account, "password": "wrong password"})
    check(answer["status"] == 401, "wrong password over udp")

    check(link.call("auth.magic")["status"] == 404, "unknown method over udp")

    # The answer of this message gets lost, the client sends it again
    message_id, text = link.request("auth.register", {"email": "once@example.com", "password": "a good password"})
    link.send(link.seal(1, message_id, text))
    link.socket.settimeout(5)
    first = link.receive()[1]
    link.send(link.seal(1, message_id, text))
    second = link.receive()[1]
    link.socket.settimeout(0.25)
    check(first["status"] == 201 and second == first, "a repeated message runs once")

    # Message 12 comes before message 11, the order of a reliable module holds
    later_id, later = link.request("auth.me", token=token)
    last_id = later_id + 1
    link.message = last_id
    link.send(link.seal(1, last_id, json.dumps({"method": "auth.me", "token": "nothing"})))
    link.send(link.seal(1, later_id, later))
    link.socket.settimeout(5)
    order = [link.receive()[0], link.receive()[0]]
    link.socket.settimeout(0.25)
    check(order == [later_id, last_id], "reliable keeps the order")

    # Someone records a packet and sends it again
    message_id, text = link.request("auth.me", token=token)
    packet = link.seal(1, message_id, text)
    link.send(packet)
    link.socket.settimeout(5)
    link.receive()
    link.socket.settimeout(0.3)
    link.send(packet)

    try:
        link.receive()
        check(False, "a replayed packet gets no answer")
    except TimeoutError:
        pass

    # A changed byte and a made up session stay silent
    message_id, text = link.request("auth.me", token=token)
    packet = bytearray(link.seal(1, message_id, text))
    packet[-1] ^= 1
    link.send(bytes(packet))

    stranger = Link({"sessionId": "00" * 16, "key": "00" * 32, "encryption": "chacha20_poly1305"})
    link.send(stranger.seal(1, 1, "{}"))

    try:
        link.receive()
        check(False, "forged packets get no answer")
    except TimeoutError:
        pass

    link.message -= 1
    check(link.call("auth.me", token=token)["status"] == 200, "link survives bad packets")

    # Another cipher
    set_auth(owner, game_id, mode="udp", encryption="aes_256_gcm", delivery="reliable_unordered")
    session = open_link(key)
    check(session["encryption"] == "aes_256_gcm", "aes session")
    aes = UdpLink(session)
    check(aes.call("auth.login", account)["status"] == 200, "login with aes")

    wrong = UdpLink({**session, "encryption": "chacha20_poly1305"})
    wrong.socket.settimeout(0.3)
    message_id, text = wrong.request("auth.login", account)
    wrong.send(wrong.seal(1, message_id, text))

    try:
        wrong.receive()
        check(False, "wrong cipher gets no answer")
    except TimeoutError:
        pass

    # Every cipher over UDP
    for encryption in ["chacha20_poly1305", "aes_256_gcm", "aes_128_gcm", "aes_256_gcm_siv", "aes_128_gcm_siv", "aria_256_gcm"]:
        set_auth(owner, game_id, mode="udp", encryption=encryption, delivery="reliable_unordered")
        check(UdpLink(open_link(key)).call("auth.login", account)["status"] == 200, f"login with {encryption}")

    # Every Kyber level, with a key that only the client can open
    folder = tempfile.TemporaryDirectory()
    small = CliKem(folder.name, "ML-KEM-512", 800)
    medium = MLKEM768PrivateKey.generate()
    large = MLKEM1024PrivateKey.generate()
    levels = [("ml_kem_512", small.decapsulate, small.public, 768),
              ("ml_kem_768", medium.decapsulate, medium.public_key().public_bytes_raw(), 1088),
              ("ml_kem_1024", large.decapsulate, large.public_key().public_bytes_raw(), 1568)]

    for name, private, public, size in levels:
        set_auth(owner, game_id, mode="udp", keyExchange=name, delivery="reliable_unordered")

        status, _, text = call("POST", "/api/link/session", {}, extra=key, base=SECURE_BASE)
        check(status == 400 and json.loads(text) == {"error": "invalid_public_key", "keyExchange": name}, f"kyber needs a public key and says which, got {text}")
        check(call("POST", "/api/link/session", {"publicKey": "zz"}, extra=key, base=SECURE_BASE)[0] == 400, "public key is hex")
        check(call("POST", "/api/link/session", {"publicKey": "ab" * 10}, extra=key, base=SECURE_BASE)[0] == 400, "public key has a size")

        session = kem_link(key, private, public)
        check(session["keyExchange"] == name and len(session["ciphertext"]) == size * 2, f"{name} ciphertext")
        check(UdpLink(session).call("auth.login", account)["status"] == 200, f"login with {name}")

        # The key that came over TLS alone isn't enough, this is the point of Kyber here
        raw = open_link(key, {"publicKey": public.hex()})
        tls_only = UdpLink(raw)
        tls_only.socket.settimeout(0.3)
        message_id, text = tls_only.request("auth.login", account)
        tls_only.send(tls_only.seal(1, message_id, text))

        try:
            tls_only.receive()
            check(False, "tls key alone opens nothing")
        except TimeoutError:
            pass

    set_auth(owner, game_id, mode="tcp", keyExchange="ml_kem_1024", encryption="aes_256_gcm_siv")
    check(TcpLink(kem_link(key, large.decapsulate, large.public_key().public_bytes_raw())).call("auth.login", account)["status"] == 200, "kyber over tcp")

    # TCP
    set_auth(owner, game_id, mode="tcp")
    session = open_link(key)
    stream = TcpLink(session)

    answer = stream.call("auth.login", account)
    check(answer["status"] == 200, "login over tcp")
    answer = stream.call("auth.me", token=answer["body"]["token"])
    check(answer["status"] == 200, "session over tcp")

    # Half a frame, then the rest
    message_id, text = stream.request("auth.me", token="nothing")
    framed = stream.seal(1, message_id, text)
    framed = struct.pack(">I", len(framed)) + framed
    stream.socket.sendall(framed[:10])
    time.sleep(0.05)
    stream.socket.sendall(framed[10:])
    check(stream.receive()[1]["status"] == 401, "frames can arrive in pieces")

    flood = socket.create_connection(("127.0.0.1", TCP_PORT), timeout=2)
    flood.sendall(struct.pack(">I", 1 << 30))
    check(flood.recv(16) == b"", "huge frame closes the connection")

    # A session opened in one mode can't cross to another
    crossed = UdpLink(session)
    crossed.counter = stream.counter
    crossed.message = stream.message
    answer = crossed.call("auth.me", token="nothing")
    check(answer["status"] == 401 and answer["protocol"] == "tcp", "udp answers a tcp module and names its road")

    # Back to http, the link still works and points home
    set_auth(owner, game_id)
    status, headers, _ = call("POST", "/api/players/login", account, extra=key)
    check(status == 200 and "X-Ansekai-Protocol" not in headers, "http is the road again")
    stream.counter = crossed.counter
    stream.message = crossed.message
    check(stream.call("auth.login", account)["protocol"] == "http", "tcp names http as the road")


def test_link_new_address():
    # A player writes the address of someone else in a packet of its own session: that address gets three times what the packet was,
    # and a probe. Only when the probe comes back from it is it the player's new network and gets everything
    owner = new_account("link.address@example.com")
    check(give_plan(owner, "live") == 200, "plan for the new address")
    game_id = json.loads(create_game(owner, "Link Address")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for the new address")
    set_auth(owner, game_id, mode="udp")

    home = UdpLink(open_link(key))
    token = home.call("auth.register", {"email": "mover@example.com", "password": "a good password"})["body"]["token"]
    check(home.call("data.set", {"key": "big", "value": "x" * 1200}, token)["status"] == 200, "a big value is saved from the address that asked for the session")
    check(len(json.dumps(home.call("data.get", {"key": "big"}, token))) > 1200, "and read back in full there")

    away = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    away.bind(("127.0.0.2", 0))
    away.connect(("127.0.0.1", UDP_PORT))
    away.settimeout(0.5)

    def opened(packet):
        header = packet[:25]
        message = home.aead.decrypt(b"\x01" + b"\x00" * 3 + header[17:25], packet[25:], header)

        return message[0], message[5:]

    def everything():
        packets = []

        try:
            while True:
                packets.append(away.recv(4096))
        except (TimeoutError, socket.timeout):
            return packets

    message_id, text = home.request("data.get", {"key": "big"}, token)
    packet = home.seal(1, message_id, text)
    away.send(packet)
    packets = everything()
    total = sum(len(each) for each in packets)
    check(total <= 3 * len(packet), f"the new address gets three times what it sent at most, got {total} for {len(packet)}")

    probes = [body for kind, body in map(opened, packets) if kind == 4]
    check(len(probes) == 1 and len(probes[0]) == 16, f"and a probe, got {[opened(each)[0] for each in packets]}")

    # The player is really there: the probe goes back from that address, then the same request gets its answer
    home.counter += 1
    header = bytes([1]) + home.id + struct.pack(">Q", home.counter)
    away.send(header + home.aead.encrypt(b"\x00" * 4 + struct.pack(">Q", home.counter), bytes([5]) + struct.pack(">I", 0) + probes[0], header))
    time.sleep(0.2)
    away.send(home.seal(1, message_id, text))
    answers = [body for kind, body in map(opened, everything()) if kind == 2]
    check(answers and json.loads(answers[-1])["body"]["entry"]["value"] == "x" * 1200, "after the probe the new address gets the whole answer")

    # The address that asked for the session never needed a probe, and gets everything again
    check(len(json.dumps(home.call("data.get", {"key": "big"}, token))) > 1200, "the first address is still proven")


def test_limits():
    owner = new_account("limit.owner@example.com")
    stranger = new_account("limit.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for limit tests")
    game_id = json.loads(create_game(owner, "Limit Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    account = {"email": "limited@example.com", "password": "a good password"}

    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for limit tests")
    check(call("POST", "/api/players/register", account, extra=key)[0] == 201, "player for limit tests")

    def post_limits(limits, cookie=owner):
        return call("POST", "/api/game/limits", {"gameId": game_id, "module": "auth", "limits": limits}, cookie=cookie)[0]

    check(game_detail(owner, game_id)["modules"]["auth"]["limits"] == {"rules": [], "allow": [], "block": []}, "no limits at first")
    check(post_limits({"rules": []}, stranger) == 404, "limits of someone else")
    check(call("POST", "/api/game/limits", {"gameId": game_id, "module": "auth", "limits": {}})[0] == 401, "limits need a session")
    check(post_limits({"rules": [rule("moon", 1, 1, 1)]}) == 400, "unknown scope")
    check(post_limits({"rules": [rule("ip", 0, 1, 1)]}) == 400, "empty window")
    check(post_limits({"allow": ["999.0.0.1"]}) == 400, "bad address")
    check(post_limits({"rules": [rule("ip", 60, 1, 1)] * 11}) == 400, "too many rules")
    check(post_limits("nothing") == 400, "limits are an object")

    # N requests in a window block for a while, on every route
    set_limits(owner, game_id, rules=[rule("ip", 60, 3, 2)])
    check(game_detail(owner, game_id)["modules"]["auth"]["limits"]["rules"][0]["maxRequests"] == 3, "rules are saved")

    statuses = [call("POST", "/api/players/login", {**account, "password": "wrong password"}, extra=key)[0] for _ in range(3)]
    check(statuses == [401, 401, 401], "requests under the limit pass")

    status, headers, text = call("POST", "/api/players/login", account, extra=key)
    check(status == 429 and "rate_limited" in text and headers["Retry-After"] == "2", "the limit stops a good password too")
    check(call("GET", "/api/players/me", extra=key)[0] == 429, "the block covers the module")

    other_key = {"X-Ansekai-Key": json.loads(call("GET", f"/api/game?id={json.loads(create_game(owner, 'Other Limit Game')[2])['game']['id']}", cookie=owner)[2])["game"]["apiKey"]}
    check(call("GET", "/api/players/me", extra=other_key)[0] == 401, "another game doesn't feel it")
    check(call("GET", "/api/auth/me", cookie=owner)[0] == 200, "the panel doesn't feel it")

    time.sleep(2.2)
    set_limits(owner, game_id)
    check(call("POST", "/api/players/login", account, extra=key)[0] == 200, "no rules, no limit")

    # Only some addresses reach the module
    set_limits(owner, game_id, allow=["10.0.0.0/8"])
    status, _, text = call("POST", "/api/players/login", account, extra=key)
    check(status == 403 and "ip_blocked" in text, "allow list stops others")
    check(call("GET", "/api/game?id=" + game_id, cookie=owner)[0] == 200, "the panel still reaches a closed module")

    set_limits(owner, game_id, allow=["127.0.0.1", "2001:db8::/32"])
    check(call("POST", "/api/players/login", account, extra=key)[0] == 200, "allow list lets the address in")

    set_limits(owner, game_id, allow=["127.0.0.0/8"], block=["127.0.0.1"])
    check(call("POST", "/api/players/login", account, extra=key)[0] == 403, "block list wins")

    # Behind a proxy on this machine every player comes from here, the address the proxy names counts
    # Before the setup only this machine is let in, so the named players are other addresses of it
    behind = {**key, "X-Ansekai-Client": "127.0.0.5"}
    other = {**key, "X-Ansekai-Client": "127.0.0.6"}
    set_limits(owner, game_id, allow=["127.0.0.5"])
    check(call("POST", "/api/players/login", account, extra=behind)[0] == 200, "the proxy names an allowed player")
    check(call("POST", "/api/players/login", account, extra=other)[0] == 403, "and one that isn't")
    set_limits(owner, game_id, rules=[rule("ip", 60, 2, 2)])
    check([call("POST", "/api/players/login", account, extra=behind)[0] for _ in range(3)] == [200, 200, 429], "a player behind the proxy has its own limit")
    check(call("POST", "/api/players/login", account, extra=other)[0] == 200, "the next one isn't stopped by it")

    # The same rules on UDP, two client addresses show the scopes
    set_limits(owner, game_id)
    set_auth(owner, game_id, mode="udp", delivery="reliable_unordered")
    session = open_link(key)
    first = udp_from("127.0.0.2", session)
    check(first.call("auth.login", account)["status"] == 200, "udp before limits")

    set_limits(owner, game_id, rules=[rule("ip", 60, 2, 0)])
    check(first.call("auth.login", account)["status"] == 200, "first request of an address")
    check(first.call("auth.login", account)["status"] == 200, "second request of an address")
    answer = first.call("auth.login", account)
    check(answer["status"] == 429 and answer["body"]["error"] == "rate_limited" and answer["body"]["retryAfter"] > 0, "udp is limited")

    # What is no object is answered before anything is counted: SDKs ask with it whether a new connection carries anything
    asking = udp_from("127.0.0.4", session)
    asking.counter = first.counter
    asking.message = first.message
    check([asking.ask()["status"] for _ in range(4)] == [400] * 4, "a message that is no object is a bad request")
    check([asking.call("auth.login", account)["status"] for _ in range(3)] == [200, 200, 429], "and takes nothing from the calls")

    second = udp_from("127.0.0.3", session)
    second.counter = asking.counter
    second.message = asking.message
    check(second.call("auth.login", account)["status"] == 200, "same ip rule counts addresses apart")

    set_limits(owner, game_id, rules=[rule("any", 60, 1, 0)])
    check(second.call("auth.login", account)["status"] == 200, "shared count starts")
    first.counter = second.counter
    first.message = second.message
    check(first.call("auth.login", account)["status"] == 429, "any ip rule counts all addresses")

    set_limits(owner, game_id, block=["127.0.0.2"])
    first.counter = max(first.counter, second.counter)
    first.message = max(first.message, second.message)
    check(first.call("auth.login", account)["status"] == 403, "udp address is blocked")

    # Keys don't leave for a blocked address, TCP follows too
    set_limits(owner, game_id, allow=["10.0.0.0/8"])
    check(call("POST", "/api/link/session", {}, extra=key, base=SECURE_BASE)[0] == 403, "blocked address gets no key")

    set_limits(owner, game_id)
    set_auth(owner, game_id, mode="tcp")
    stream = TcpLink(open_link(key))
    set_limits(owner, game_id, allow=["10.0.0.0/8"])
    check(stream.call("auth.login", account)["status"] == 403, "tcp address is blocked")

    set_limits(owner, game_id)
    set_auth(owner, game_id)


def test_exclusive_connections():
    owner = new_account("only.owner@example.com")
    stranger = new_account("only.stranger@example.com")
    check(give_plan(owner, "live") == 200, "plan for connection tests")
    game_id = json.loads(create_game(owner, "Only Game")[2])["game"]["id"]
    game_key = game_detail(owner, game_id)["apiKey"]
    key = {"X-Ansekai-Key": game_key}
    check(game_detail(owner, game_id)["sdks"] == ["web", "godot", "unity", "unity-webgl"] and game_detail(owner, game_id)["modules"]["data"]["exclusive"] is False,
          "a game starts with the Web SDK, Godot, Unity and open connections")

    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "method for connection tests")
    session = json.loads(call("POST", "/api/players/register", {"email": "only@example.com", "password": "a good password"}, extra=key)[2])
    token = session["token"]
    player = {**key, "Authorization": f"Bearer {token}"}

    def module(name, mode, exclusive, delivery="reliable"):
        body = {"gameId": game_id, "module": name, "mode": mode, "delivery": delivery, "encryption": "chacha20_poly1305", "keyExchange": "tls", "exclusive": exclusive}
        return call("POST", "/api/game/module", body, cookie=owner)[0]

    def sdks(chosen, cookie=owner):
        return call("POST", "/api/game/sdks", {"gameId": game_id, "sdks": chosen}, cookie=cookie)[0]

    check(sdks(["unreal"]) == 400 and sdks(["web", 3]) == 400 and sdks("web") == 400, "only known SDKs")
    check(sdks([], stranger) == 404, "the SDKs of someone else")

    # The Godot plugin names itself in every call: while the owner has it off it is refused and told why, the others go on
    def as_sdk(name):
        return call("POST", "/api/data/get", {"key": "x"}, extra={**player, "X-Ansekai-SDK": name})

    check(as_sdk("godot/1.0.1")[0] == 404, "Godot answers while it is on")
    check(sdks(["web"]) == 200, "turn Godot off")
    status, _, text = as_sdk("godot/1.0.1")
    check(status == 403 and json.loads(text) == {"error": "sdk_off", "sdk": "godot"}, f"a call of the Godot plugin is refused, got {status} {text}")
    check(as_sdk("Godot")[0] == 403, "whatever the case of its name")
    check(as_sdk("native/1.0.0")[0] == 404 and call("POST", "/api/data/get", {"key": "x"}, extra=player)[0] == 404, "the native SDK and a browser go on")
    check(json.loads(call("POST", "/api/players/register", {"email": "godot.off@example.com", "password": "a good password"}, extra={**key, "X-Ansekai-SDK": "godot/1.0.1"})[2])["error"] == "sdk_off",
          "nor can it sign a player up")
    check(sdks(["web", "godot"]) == 200 and as_sdk("godot/1.0.1")[0] == 404, "and on again it answers")

    # The package for Unity and its WebGL builds name themselves the same way, each has its own switch
    check(sdks(["web", "godot", "unity", "unity-webgl"]) == 200 and as_sdk("unity/0.1.0")[0] == 404 and as_sdk("unity-webgl/1.0.2")[0] == 404, "Unity and its WebGL builds answer while they are on")
    check(sdks(["web", "godot"]) == 200, "turn both off")
    status, _, text = as_sdk("unity/0.1.0")
    check(status == 403 and json.loads(text) == {"error": "sdk_off", "sdk": "unity"}, f"a call of the Unity package is refused while it is off, got {status} {text}")
    status, _, text = as_sdk("unity-webgl/1.0.2")
    check(status == 403 and json.loads(text) == {"error": "sdk_off", "sdk": "unity-webgl"}, f"and one of a WebGL build, got {status} {text}")
    check(sdks(["web", "godot", "unity-webgl"]) == 200 and as_sdk("unity/0.1.0")[0] == 403 and as_sdk("unity-webgl/1.0.2")[0] == 404, "each switch is its own")
    check(sdks(["web", "godot", "unity", "unity-webgl"]) == 200, "back to the SDKs a game starts with")
    check(call("POST", "/api/game/module", {"gameId": game_id, "module": "data", "mode": "udp", "delivery": "reliable_unordered", "encryption": "chacha20_poly1305", "keyExchange": "tls", "exclusive": "yes"}, cookie=owner)[0] == 400, "exclusive is a switch")

    # Without the switch every connection answers
    check(module("data", "udp", False, "reliable_unordered") == 200, "data wants udp")
    check(call("POST", "/api/data/get", {"key": "x"}, extra=player)[0] == 404, "http still answers")
    tcp = TcpLink(open_link(key, {"module": "data"}))
    check(tcp.call("data.get", {"key": "x"}, token)["status"] == 404, "tcp still answers")

    # With the Web SDK, HTTP stays open next to the chosen one
    check(module("data", "udp", True, "reliable_unordered") == 200, "only udp")
    check(game_detail(owner, game_id)["modules"]["data"]["exclusive"] is True, "the switch is saved")
    check(call("POST", "/api/data/get", {"key": "x"}, extra=player)[0] == 404, "the Web SDK keeps http open")
    answer = tcp.call("data.get", {"key": "x"}, token)
    check(answer["status"] == 403 and answer["body"] == {"error": "wrong_connection", "protocol": "udp", "browser": ["webtransport", "websocket"]} and answer["protocol"] == "udp",
          "tcp is refused and told where to go, and what a browser takes")
    status, headers, _ = call("POST", "/api/data/get", {"key": "x"}, extra=player)
    check(headers.get("X-Ansekai-Browser") == "webtransport,websocket", f"http names what a browser takes for udp, got {headers.get('X-Ansekai-Browser')}")

    # What a browser takes for TCP or UDP stays open, both by default
    check(game_detail(owner, game_id)["modules"]["data"]["browser"] == ["webtransport", "websocket"], "a module starts with both for browsers")
    socket_client = Socket(game_key, module="data")
    check(socket_client.status == 101, "a socket opens, every message is checked on its own")
    answer = socket_client.call("data.get", {"key": "x"}, token)
    check(answer["status"] == 404 and answer["browser"] == ["webtransport", "websocket"], f"a browser on the websocket is let in and still hears the wish, got {answer}")

    def browsers(chosen):
        body = {"gameId": game_id, "module": "data", "mode": "udp", "delivery": "reliable_unordered", "encryption": "chacha20_poly1305", "keyExchange": "tls", "browser": chosen}
        return call("POST", "/api/game/module", body, cookie=owner)[0]

    check(browsers([]) == 400 and browsers(["tcp"]) == 400 and browsers(["websocket", "websocket"]) == 400 and browsers("websocket") == 400 and browsers([1]) == 400, "only one or both of the two")
    check(browsers(["websocket", "webtransport"]) == 200 and game_detail(owner, game_id)["modules"]["data"]["browser"] == ["webtransport", "websocket"], "webtransport always goes first")
    check(browsers(["webtransport"]) == 200 and game_detail(owner, game_id)["modules"]["data"]["exclusive"] is True, "only webtransport, the switch stays")
    check(socket_client.call("data.get", {"key": "x"}, token)["body"]["error"] == "wrong_connection", "a socket is refused once browsers don't take it")
    check(module("data", "udp", True, "reliable_unordered") == 200 and game_detail(owner, game_id)["modules"]["data"]["browser"] == ["webtransport"], "a change without the list keeps it")
    check(socket_client.call("auth.me", {}, token)["status"] == 200, "other modules keep their own rules")
    check(browsers(["websocket"]) == 200, "browsers take the websocket")
    check(socket_client.call("data.get", {"key": "x"}, token)["status"] == 404, "and the socket answers again")
    check(browsers(["webtransport", "websocket"]) == 200, "back to both")
    udp = UdpLink(open_link(key, {"module": "data"}))
    check(udp.call("data.get", {"key": "x"}, token)["status"] == 404, "udp answers")

    # Without the Web SDK nothing else is left
    check(sdks([]) == 200 and game_detail(owner, game_id)["sdks"] == [], "turn the Web SDK off")
    status, headers, text = call("POST", "/api/data/get", {"key": "x"}, extra=player)
    check(status == 403 and json.loads(text)["error"] == "wrong_connection" and headers["X-Ansekai-Protocol"] == "udp", "http is refused too")
    check(call("GET", "/api/players/me", extra=player)[0] == 200, "a module without the switch keeps http")
    check(UdpLink(open_link(key, {"module": "data"})).call("data.get", {"key": "x"}, token)["status"] == 404, "keys still come over https and udp answers")
    check(call("POST", "/api/game/data/set", {"gameId": game_id, "playerId": session["player"]["id"], "key": "x", "value": 1}, cookie=owner)[0] == 200, "the panel isn't a client")

    check(module("auth", "tcp", True) == 200, "only tcp for auth")
    check(call("POST", "/api/players/login", {"email": "only@example.com", "password": "a good password"}, extra=key)[0] == 403, "even a sign in is refused on http")
    login = TcpLink(open_link(key, {"module": "auth"})).call("auth.login", {"email": "only@example.com", "password": "a good password"})
    check(login["status"] == 200, "a sign in works on tcp")
    check(module("auth", "http", False) == 200, "auth back to normal")

    # Later instead of now, the clients that are online have time to move
    check(module("auth", "tcp", True) == 200 and sdks(["web"]) == 200, "set up for a delay")
    body = {"gameId": game_id, "module": "data", "mode": "udp", "delivery": "reliable_unordered", "encryption": "chacha20_poly1305", "keyExchange": "tls"}
    check(call("POST", "/api/game/module", {**body, "exclusive": True, "exclusiveIn": 30 * 24 * 3600 + 1}, cookie=owner)[0] == 400, "a delay has a limit")
    check(call("POST", "/api/game/module", {**body, "exclusive": True, "exclusiveIn": -5}, cookie=owner)[0] == 400, "a delay isn't negative")
    check(call("POST", "/api/game/module", {**body, "exclusive": True, "exclusiveIn": 2}, cookie=owner)[0] == 200, "only udp in two seconds")
    settings = game_detail(owner, game_id)["modules"]["data"]
    check(settings["exclusive"] is False and settings["exclusiveFrom"] is not None, "it waits and says when")
    check(call("POST", "/api/game/module", body, cookie=owner)[0] == 200, "another change keeps the wait")
    check(game_detail(owner, game_id)["modules"]["data"]["exclusiveFrom"] == settings["exclusiveFrom"], "the time stays")
    late = TcpLink(open_link(key, {"module": "data"}))
    answer = late.call("data.get", {"key": "x"}, token)
    check(answer["status"] == 200 and answer["protocol"] == "udp", "before the time tcp answers and is told where to go")
    time.sleep(2.2)
    check(game_detail(owner, game_id)["modules"]["data"]["exclusive"] is True, "after the time it is on")
    check(late.call("data.get", {"key": "x"}, token)["body"]["error"] == "wrong_connection", "and tcp is refused")
    check(call("POST", "/api/game/module", {**body, "exclusive": False}, cookie=owner)[0] == 200, "turn it off")
    check(game_detail(owner, game_id)["modules"]["data"]["exclusiveFrom"] is None, "off forgets the time")
    check(module("auth", "http", False) == 200, "auth back to normal")

    # The switch on http itself shuts the others
    check(module("data", "http", True) == 200, "only http")
    check(call("POST", "/api/data/get", {"key": "x"}, extra=player)[0] == 200, "http answers")
    check(TcpLink(open_link(key, {"module": "data"})).call("data.get", {"key": "x"}, token)["body"]["error"] == "wrong_connection", "tcp is refused")

    check(sdks(["web"]) == 200 and module("data", "http", False) == 200, "back to normal")
