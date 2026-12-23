"""The second step of the admin and the limits of the site for one address"""

import base64
import hashlib
import hmac
import itertools
import json
import os
import re
import socket
import struct
import threading
import time
import urllib.error
import urllib.request
from concurrent.futures import ThreadPoolExecutor

from clients import Socket
from harness import *  # noqa: F401,F403


def totp(secret, step=None):
    key = base64.b32decode(secret + "=" * (-len(secret) % 8))
    digest = hmac.new(key, struct.pack(">Q", int(time.time()) // 30 if step is None else step), hashlib.sha1).digest()
    offset = digest[-1] & 15
    return f"{(struct.unpack('>I', digest[offset:offset + 4])[0] & 0x7FFFFFFF) % 1000000:06}"


def test_secrets_locked():
    # The database holds the secrets of the network and the ticket key only locked, a copy of it alone tells nothing
    for column in ("network_secret", "gossip_key", "ticket_private", "member_private"):
        value = sql_count(f"SELECT {column} FROM site_settings")
        check(value.startswith("enc1:") and len(value) > 40, f"{column} is locked in the database, got {value[:12]}")

    for value in sql_count("SELECT secret FROM network_members WHERE secret <> ''").split():
        check(value.startswith("enc1:"), "the secrets the main keeps for its nodes are locked")

    # And the server still reads them: a node can join with the key and a ticket still checks, the network tests prove both


def test_second_factor(admin, path):
    head = {"X-Ansekai-Admin": path}
    root = {"email": "root", "password": "a good password"}

    def admin_call(route, body=None):
        status, headers, text = call("POST" if body is not None else "GET", f"/api/admin/second-factor{route}", body, cookie=admin, extra=head)
        return status, json.loads(text) if text else {}

    check(admin_call("")[1] == {"enabled": False, "recoveryLeft": 0}, "off at first")


    # Another session of the admin, the one that turns it on closes it
    other = session_cookie(call("POST", "/api/auth/login", root)[1])

    # A stolen session alone can't turn it on with an app of its own: the password comes again
    check(admin_call("/start", {})[1].get("error") == "password_required", "turning it on asks for the password")
    check(admin_call("/start", {"password": "not the password"})[1].get("error") == "wrong_password", "and a wrong one turns nothing on")

    status, started = admin_call("/start", {"password": root["password"]})
    secret = started["secret"]
    check(status == 200 and len(secret) == 32 and started["uri"].startswith("otpauth://totp/") and f"secret={secret}" in started["uri"], f"a secret and its link, got {started}")
    check(admin_call("/confirm", {"code": "000000" if totp(secret) != "000000" else "111111"})[0] == 401, "a wrong first code turns nothing on")
    check(call("POST", "/api/auth/login", root)[0] == 200 and "secondFactor" not in json.loads(call("POST", "/api/auth/login", root)[2]), "nothing changes before the first code")

    status, confirmed = admin_call("/confirm", {"code": totp(secret)})
    codes = confirmed.get("recoveryCodes", [])
    check(status == 200 and confirmed["enabled"] and len(codes) == 10 and confirmed["recoveryLeft"] == 10, f"the first right code turns it on, got {confirmed}")
    check(sql_count("SELECT totp_secret FROM users WHERE username = 'root'").startswith("enc1:"), "the secret of the app is locked in the database")
    check(admin_call("")[0] == 200, "this session stays")
    check(call("GET", "/api/auth/me", cookie=other)[0] == 401, "every other session of the admin closes")
    check(admin_call("/start", {})[0] == 409, "a second secret can't replace the first one")

    # The password alone opens nothing now
    status, headers, text = call("POST", "/api/auth/login", root)
    ticket = json.loads(text).get("secondFactor", {}).get("ticket", "")
    check(status == 200 and ticket and session_cookie(headers) is None, f"the password gives a ticket, no session, got {text}")
    check(call("POST", "/api/auth/login/second", {"ticket": ticket, "code": totp(secret)})[0] == 401, "a code of the app works once")

    status, headers, text = call("POST", "/api/auth/login/second", {"ticket": ticket, "code": codes[0].upper()})
    signed = session_cookie(headers)
    check(status == 200 and signed and call("GET", "/api/auth/me", cookie=signed)[0] == 200, f"a recovery code finishes the sign in, got {status} {text}")
    check(re.fullmatch("([0-9a-f]{4}-){3}[0-9a-f]{4}", codes[0]) is not None, f"recovery codes have sixteen letters, got {codes[0]}")
    device = next(value.split(";")[0] for value in headers.get_all("Set-Cookie") if value.startswith("ansekai_device="))
    check(call("POST", "/api/auth/login/second", {"ticket": ticket, "code": codes[1]})[0] == 410, "a used ticket is gone")

    ticket = json.loads(call("POST", "/api/auth/login", root)[2])["secondFactor"]["ticket"]
    check(call("POST", "/api/auth/login/second", {"ticket": ticket, "code": codes[0]})[0] == 401, "a recovery code works once")

    for _ in range(4):
        call("POST", "/api/auth/login/second", {"ticket": ticket, "code": "123456"})

    check(call("POST", "/api/auth/login/second", {"ticket": ticket, "code": codes[1]})[0] == 410, "a ticket takes five tries")
    check(admin_call("")[1]["recoveryLeft"] == 9, "nine recovery codes are left")
    main_sql("UPDATE users SET second_factor_fails = 0")

    status, renewed = admin_call("/recovery", {"code": codes[1]})
    check(status == 200 and len(renewed["recoveryCodes"]) == 10 and codes[2] not in renewed["recoveryCodes"], "new recovery codes take a code")
    ticket = json.loads(call("POST", "/api/auth/login", root)[2])["secondFactor"]["ticket"]
    check(call("POST", "/api/auth/login/second", {"ticket": ticket, "code": codes[2]})[0] == 401, "and the old ones stop working")

    # Whoever has the password and types wrong codes waits after ten, also when they come at once; the browser of the admin has tries of its own
    main_sql("UPDATE users SET second_factor_fails = 0")
    tickets = [json.loads(call("POST", "/api/auth/login", root)[2])["secondFactor"]["ticket"] for _ in range(4)]

    with ThreadPoolExecutor(20) as pool:
        guesses = list(pool.map(lambda index: call("POST", "/api/auth/login/second", {"ticket": tickets[index % 4], "code": "123456"})[0], range(20)))

    check(guesses.count(401) == 10 and guesses.count(429) == 10, f"twenty guesses at once get ten tries, got {sorted(guesses)}")
    ticket = json.loads(call("POST", "/api/auth/login", root)[2])["secondFactor"]["ticket"]
    check(call("POST", "/api/auth/login/second", {"ticket": ticket, "code": renewed["recoveryCodes"][1]})[0] == 429, "a stranger waits even with a right code")
    status, headers, text = call("POST", "/api/auth/login/second", {"ticket": ticket, "code": renewed["recoveryCodes"][1]}, extra={"Cookie": device})
    check(status == 200 and session_cookie(headers), f"the browser of the admin doesn't, got {status} {text}")
    main_sql("UPDATE users SET second_factor_fails = 0")

    # Off again for the tests after this one, turning it off takes a code too
    check(admin_call("/disable", {"code": "999999" if totp(secret) != "999999" else "888888"})[0] == 401, "a wrong code turns nothing off")
    status, off = admin_call("/disable", {"code": renewed["recoveryCodes"][0]})
    check(status == 200 and off == {"enabled": False, "recoveryLeft": 0}, f"a right one does, got {off}")
    check(call("POST", "/api/auth/login", root)[0] == 200 and session_cookie(call("POST", "/api/auth/login", root)[1]), "the password alone signs in again")


def test_account_steps():
    # A new password of an account with an authenticator app still asks for its code, the inbox alone doesn't sign in
    email = "steps@example.com"
    owner = new_account(email)
    secret = "JBSWY3DPEHPK3PXPJBSWY3DPEHPK3PXP"
    main_sql(f"UPDATE users SET totp_secret = '{secret}' WHERE email = '{email}'")
    before = len(code_mails(email, "reset_code"))
    ticket = json.loads(call("POST", "/api/auth/forgot", {"email": email})[2])["code"]["ticket"]
    status, headers, text = call("POST", "/api/auth/reset", {"ticket": ticket, "code": new_code(email, "reset_code", before), "password": "a newer password"})
    second = json.loads(text).get("secondFactor", {}).get("ticket", "")
    check(status == 200 and second and session_cookie(headers) is None, f"a reset gives the ticket of the second step, no session, got {status} {text}")
    status, headers, _ = call("POST", "/api/auth/login/second", {"ticket": second, "code": totp(secret)})
    owner = session_cookie(headers)
    check(status == 200 and owner, "the code of the app finishes it")

    # A new email takes the password, a session alone can't move the account to another inbox
    check(call("POST", "/api/account/email", {"email": "steps.new@example.com"}, cookie=owner)[2] == '{"error":"password_required"}', "no password, no code")
    check(call("POST", "/api/account/email", {"email": "steps.new@example.com", "password": "a good password"}, cookie=owner)[2] == '{"error":"wrong_password"}',
          "nor with a wrong one")
    before = len(code_mails("steps.new@example.com", "email_code"))
    status, _, text = call("POST", "/api/account/email", {"email": "steps.new@example.com", "password": "a newer password"}, cookie=owner)
    check(status == 202, f"the right password sends the code, got {status} {text}")
    code = new_code("steps.new@example.com", "email_code", before)
    check(call("POST", "/api/account/email/code", {"ticket": json.loads(text)["code"]["ticket"], "code": code}, cookie=owner)[0] == 200, "the code moves the email")
    told = mail_to(email, "email_changed")
    check(told is not None and "steps.new@example.com" in mail_text(told), "the old address hears where the account went")


def test_email_move_ends_sessions():
    # A stolen session must not outlive a move of the account to another inbox, like it doesn't outlive a new password
    email = "move.sessions@example.com"
    kept = new_account(email)
    status, headers, _ = sign_in({"email": email, "password": "a good password"})
    stolen = session_cookie(headers)
    check(status == 200 and stolen and call("GET", "/api/auth/me", cookie=stolen)[0] == 200, "a second session")

    before = len(code_mails("move.sessions.new@example.com", "email_code"))
    status, _, text = call("POST", "/api/account/email", {"email": "move.sessions.new@example.com", "password": "a good password"}, cookie=kept)
    code = new_code("move.sessions.new@example.com", "email_code", before)
    check(call("POST", "/api/account/email/code", {"ticket": json.loads(text)["code"]["ticket"], "code": code}, cookie=kept)[0] == 200, "the email moves")
    check(call("GET", "/api/auth/me", cookie=stolen)[0] == 401, "the other session ended with the move")
    check(call("GET", "/api/auth/me", cookie=kept)[0] == 200, "the one that moved it goes on")


def test_hash_fairness(_admin, _path):
    # A flood of player sign ins through the public key of one game takes the hashes of the players of that game, not those of the admin or of other games
    owner = new_account("hashes@example.com")
    give_plan(owner, "studio")
    games = []

    for name in ("Flooded", "Quiet"):
        game_id = json.loads(create_game(owner, name)[2])["game"]["id"]
        check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, f"{name} takes passwords")
        games.append({"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]})

    check(call("POST", "/api/players/register", {"email": "quiet@example.com", "password": "a good password"}, extra=games[1])[0] == 201, "a player of the quiet game")

    flooding = threading.Event()
    statuses = []

    def flood():
        while not flooding.is_set():
            # The flood waits behind itself, some of its own requests time out; not through call, a timeout there takes the stacks of the server
            body = json.dumps({"email": "nobody@example.com", "password": "not the password"}).encode()
            request = urllib.request.Request(BASE + "/api/players/login", data=body, method="POST", headers={**PANEL, **games[0], "Content-Type": "application/json"})

            try:
                statuses.append(urllib.request.urlopen(request, timeout=5).status)
            except urllib.error.HTTPError as error:
                statuses.append(error.code)
            except (TimeoutError, urllib.error.URLError):
                statuses.append("timeout")

    workers = [threading.Thread(target=flood) for _ in range(96)]

    for worker in workers:
        worker.start()

    try:
        time.sleep(2)
        # Each sign in timed alone: under the flood of the old server every one waited about 3.5 seconds for a thread
        def timed(method, path, body, extra=None):
            started = time.time()
            status = call(method, path, body, extra=extra)[0]
            return status, time.time() - started

        admin_runs = [timed("POST", "/api/auth/login", {"email": "root", "password": "a good password"}) for _ in range(5)]
        quiet_runs = [timed("POST", "/api/players/login", {"email": "quiet@example.com", "password": "a good password"}, games[1]) for _ in range(5)]
        admin = [status for status, _ in admin_runs]
        quiet = [status for status, _ in quiet_runs]
        slowest = max(seconds for _, seconds in admin_runs + quiet_runs)
        print(f"sign ins under the flood took {[round(seconds, 2) for _, seconds in admin_runs + quiet_runs]}")
    finally:
        flooding.set()

        for worker in workers:
            worker.join()

    check(admin == [200] * 5 and slowest < 2.5, f"the admin signs in meanwhile, got {admin}, the slowest in {slowest:.1f} s")
    check(quiet == [200] * 5, f"and the players of another game, got {quiet}")
    check(503 in statuses, f"the flooded game waits for its own hashes, got {sorted(set(map(str, statuses)))}")


def test_local_needs_secret(_admin, _path):
    # A connection of this machine is only the panel with the secret of the frontend: next start or an nginx that passes headers on would make every visitor
    # of the internet look like this machine, with the setup, a site that isn't public and no limits
    def local(headers):
        status, _, text = call("GET", "/api/site", extra=headers)
        return status == 200 and json.loads(text).get("local") is True

    check(local({}), "the panel of this machine is local")
    check(not local({"X-Ansekai-Frontend": "not the secret"}), "a wrong secret isn't")
    check(not local({"X-Ansekai-Frontend": "", "X-Ansekai-Client": "127.0.0.1"}), "a visitor that names this machine without the secret isn't")
    check(not local({"X-Ansekai-Frontend": "", "X-Ansekai-Client": ""}), "nor a connection of this machine that names no one")


def test_protocol_limits(_admin, _path):
    # A flood of handshakes or bytes on the protocols costs the server only so much, and a socket that says nothing closes
    import asyncio
    import ssl

    from aioquic.asyncio import connect
    from aioquic.asyncio.protocol import QuicConnectionProtocol
    from aioquic.h3.connection import H3_ALPN
    from aioquic.quic.configuration import QuicConfiguration
    from aioquic.quic.events import ConnectionTerminated

    class Client(QuicConnectionProtocol):
        def __init__(self, *args, **kwargs):
            super().__init__(*args, **kwargs)
            self.closed = asyncio.get_event_loop().create_future()

        def quic_event_received(self, event):
            if isinstance(event, ConnectionTerminated) and not self.closed.done():
                self.closed.set_result(True)

    async def handshakes():
        # Many handshakes of one address at once: the ones above the share of an address prove it with a Retry first, and still connect
        configuration = QuicConfiguration(is_client=True, alpn_protocols=H3_ALPN, verify_mode=ssl.CERT_NONE)
        retried = []

        async def one():
            async with connect("127.0.0.1", TLS_PORT, configuration=configuration, create_protocol=Client, wait_connected=True) as client:
                retried.append(client._quic._retry_count)

        await asyncio.wait_for(asyncio.gather(*(one() for _ in range(40))), 30)
        return retried

    async def stranger(first, pieces, end=False):
        # The port of members takes calls of members alone: who sends one stands at its start with a signature of a secret only this connection has
        configuration = QuicConfiguration(is_client=True, alpn_protocols=["ansekai-peer/2"], verify_mode=ssl.CERT_NONE)

        async with connect("127.0.0.1", PEER_PORT, configuration=configuration, create_protocol=Client) as client:
            stream = client._quic.get_next_available_stream_id()
            client._quic.send_stream_data(stream, first, end_stream=end)
            client.transmit()

            for _ in range(pieces):
                if client.closed.done():
                    break

                client._quic.send_stream_data(stream, b"x" * 16384)
                client.transmit()
                await asyncio.sleep(0.02)

            try:
                await asyncio.wait_for(client.closed, 5)
                return True
            except asyncio.TimeoutError:
                return False

    async def old_member():
        # Members of before signed calls over QUIC find no protocol they know there and take HTTP
        configuration = QuicConfiguration(is_client=True, alpn_protocols=["ansekai-peer"], verify_mode=ssl.CERT_NONE)

        try:
            async with connect("127.0.0.1", PEER_PORT, configuration=configuration, create_protocol=Client):
                return False
        except ConnectionError:
            return True

    async def crowd():
        # An address has so many connections, a client that proved itself with a Retry too
        configuration = QuicConfiguration(is_client=True, alpn_protocols=H3_ALPN, verify_mode=ssl.CERT_NONE)
        opened = []

        async def one():
            try:
                async with asyncio.timeout(6):
                    async with connect("127.0.0.1", TLS_PORT, configuration=configuration, create_protocol=Client, wait_connected=True) as client:
                        opened.append(client)
                        await asyncio.sleep(4)
            except (TimeoutError, ConnectionError):
                pass

        await asyncio.gather(*(one() for _ in range(300)))
        return len(opened)

    # A socket of the link and a file socket that never say anything wait meanwhile
    link = socket.create_connection(("127.0.0.1", TCP_PORT))
    files = socket.create_connection(("127.0.0.1", PORT))
    files.sendall(b"GET /api/socket/file HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                  b"Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n")
    opened = time.time()

    retried = asyncio.run(handshakes())
    check(len(retried) == 40 and any(count > 0 for count in retried), f"every handshake connects, the ones above the share of the address after a Retry, got {retried}")
    name = MAIN_NAME.encode()
    hello = bytes([len(name)]) + name + b"0" * 128
    check(asyncio.run(stranger(bytes([255]) + b"x" * 200, 20)), "a stranger that says no name closes long before its bytes fill anything")
    check(asyncio.run(stranger(hello, 0, end=True)), "a name with a signature that isn't of it closes")
    check(asyncio.run(stranger(b"\x05short", 0, end=True)), "a call that ends before its start does too")
    check(asyncio.run(old_member()), "a member from before gets no connection")
    check(asyncio.run(crowd()) == 256, "256 connections of one address and no more")

    # A head that comes a byte at a time is still read
    slow = socket.create_connection(("127.0.0.1", PORT), timeout=10)
    head = (b"GET /api/hello HTTP/1.1\r\nX-Ansekai-Frontend: " + FRONTEND_SECRET.encode() + b"\r\nX-Ansekai-Client: 127.0.0.1\r\nX-Filler: " + b"a" * 2000 +
            b"\r\nConnection: close\r\n\r\n")

    for index in range(0, len(head), 97):
        slow.sendall(head[index:index + 97])

    answer = slow.recv(4096)
    slow.close()
    check(answer.startswith(b"HTTP/1.1 200"), f"a head in many pieces is answered, got {answer[:40]}")

    def closed_by_server(connection):
        connection.settimeout(max(1.0, 50 - (time.time() - opened)))

        try:
            while True:
                data = connection.recv(4096)

                if not data:
                    return True
        except (TimeoutError, socket.timeout):
            return False
        except ConnectionResetError:
            return True

    upgraded = files.recv(4096)
    check(upgraded.startswith(b"HTTP/1.1 101"), f"the file socket opens, got {upgraded[:40]}")
    check(closed_by_server(link), "a connection of the link that brings no packet of a session closes")
    check(closed_by_server(files), "a file socket that never sends its head closes")


def test_site_limits():
    # The panel names its visitor, every visitor has its own minute
    stranger = {"X-Ansekai-Client": "203.0.113.7"}
    other = {"X-Ansekai-Client": "203.0.113.8"}
    wrong = {"email": "nobody@ansekai.test", "password": "not the password"}

    # Every try on another account, one account has a smaller limit of its own
    statuses = [call("POST", "/api/auth/login", {**wrong, "email": f"nobody{index}@ansekai.test"}, extra=stranger)[0] for index in range(31)]
    # The minute slides, so the limit lands a request or two early
    check(all(status != 429 for status in statuses[:25]) and statuses[30] == 429, f"about thirty sign ins a minute from one address, got {statuses}")

    status, headers, text = call("POST", "/api/auth/login", wrong, extra=stranger)
    check(status == 429 and int(headers.get("Retry-After", "0")) > 60, "then it waits minutes")
    check(call("POST", "/api/auth/login", wrong, extra=other)[0] != 429, "another address doesn't")
    check(call("POST", "/api/auth/login", wrong)[0] != 429, "nor the panel on this machine")
    check(call("GET", "/api/site", extra=stranger)[0] == 200, "the rest of the site has a limit of its own")

    # The frontend asks /api/site before every page, a refusal would show a closed site: it never counts, however often a page is opened
    refresher = {"X-Ansekai-Client": "203.0.113.9"}
    check(all(call("GET", "/api/site", extra=refresher)[0] == 200 for _ in range(3500)), "the site answers a visitor that opens pages again and again")


def test_account_limits():
    # Many addresses on one account: ten tries from one, fifty from all, then the account waits; an account that doesn't exist counts the same
    wrong = {"email": "nobody-limited@ansekai.test", "password": "not the password"}
    first = {"X-Ansekai-Client": "198.51.100.1"}
    statuses = [call("POST", "/api/auth/login", wrong, extra=first)[0] for _ in range(11)]
    check(all(status == 401 for status in statuses[:10]) and statuses[10] == 429, f"ten tries from one address, got {statuses}")

    status, headers, text = call("POST", "/api/auth/login", wrong, extra=first)
    check(json.loads(text)["error"] == "too_many_logins" and int(headers.get("Retry-After", "0")) > 600, "then a quarter of an hour")
    check(call("POST", "/api/auth/login", {**wrong, "email": "other-limited@ansekai.test"}, extra=first)[0] == 401, "another account goes on")

    # After fifty wrong ones from everywhere each address only has three, one that never tried still has those
    others = [call("POST", "/api/auth/login", wrong, extra={"X-Ansekai-Client": f"198.51.100.{2 + index // 10}"})[0] for index in range(40)]
    check(429 not in others, f"fifty from all addresses, got {others}")
    fresh = [call("POST", "/api/auth/login", wrong, extra={"X-Ansekai-Client": "198.51.100.77"})[0] for _ in range(4)]
    check(fresh == [401, 401, 401, 429], f"then three from each, got {fresh}")

    # This machine counts too, whoever has a shell on it isn't the admin
    machine = [call("POST", "/api/auth/login", {**wrong, "email": "nobody-local@ansekai.test"})[0] for _ in range(11)]
    check(machine[:10] == [401] * 10 and machine[10] == 429, f"ten tries from this machine, got {machine}")

    # A right password doesn't count, the owner signs in as often as it likes
    email = "often@ansekai.test"
    new_account(email)
    main_sql(f"DELETE FROM email_codes WHERE email = '{email}'")
    home = {"X-Ansekai-Client": "198.51.100.88"}
    often = [call("POST", "/api/auth/login", {"email": email, "password": "a good password"}, extra=home)[0] for _ in range(15)]
    check(often == [202] * 15, f"fifteen right ones, got {often}")


def test_player_guesses():
    # A game without limits of its own still counts wrong passwords of its players, over HTTP and over a socket alike; right ones never count
    owner = new_account("guess.owner@example.com")
    game_id = json.loads(create_game(owner, "Guess Game")[2])["game"]["id"]
    key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"]}
    check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "players sign in with a password")
    player = {"email": "hero@example.com", "password": "a good password"}
    wrong = {**player, "password": "not the password"}

    def login(body, address):
        status, headers, text = call("POST", "/api/players/login", body, extra={**key, "X-Ansekai-Client": address})
        return status, headers, json.loads(text)

    check(call("POST", "/api/players/register", player, extra=key)[0] == 201, "a player")
    check([login(player, "198.51.101.1")[0] for _ in range(15)] == [200] * 15, "right passwords are free")
    tries = [login(wrong, "198.51.101.1") for _ in range(11)]
    check([status for status, _, _ in tries] == [401] * 10 + [429] and tries[10][2]["error"] == "rate_limited" and int(tries[10][1]["Retry-After"]) > 600,
          f"ten wrong ones from one address, got {[status for status, _, _ in tries]}")
    check(login(player, "198.51.101.2")[0] == 200, "another address goes on")

    # Many players tried from one address: a list of leaked passwords
    spray = [login({**wrong, "email": f"player{index}@example.com"}, "198.51.101.3")[0] for index in range(51)]
    check(spray[:50] == [401] * 50 and spray[50] == 429, f"fifty wrong ones of an address in a game, got {spray}")
    check(login(player, "198.51.101.4")[0] == 200, "the others sign in")


def test_foreign_origin():
    # SameSite lets a page under the same domain send the session, a game on a node or a stored file: the browser names that page in Origin
    owner = new_account("origin@ansekai.test")
    body = {"displayName": "Renamed"}

    check(call("POST", "/api/account/name", body, cookie=owner, extra={"Origin": "https://sg-1.public.test"})[0] == 403, "another origin with the session is refused")
    check(call("POST", "/api/account/name", body, cookie=owner, extra={"Origin": "null"})[0] == 403, "and a sandboxed page")
    check(call("POST", "/api/account/name", body, cookie=owner, extra={"Origin": PUBLIC})[0] == 200, "the panel itself goes on")
    check(call("POST", "/api/account/name", body, cookie=owner)[0] == 200, "and a program that names no page")
    check(call("POST", "/api/auth/login", {"email": "nobody@ansekai.test", "password": "x" * 8}, extra={"Origin": "https://elsewhere.test"})[0] == 401,
          "without a session another origin is no matter")


def test_slow_clients():
    # Sockets that send nothing, or a request a byte at a time, close; they would hold the server for free
    import socket

    def opened():
        connection = socket.create_connection(("127.0.0.1", PORT))
        connection.settimeout(50)
        return connection

    silent = opened()
    partial = opened()
    partial.sendall(b"GET /api/site HTTP/1.1\r\nHost: x\r\n")
    started = time.time()

    for connection, what in ((silent, "a socket that sends nothing"), (partial, "a request that never ends")):
        try:
            closed = connection.recv(1) == b""
        except (ConnectionResetError, socket.timeout):
            closed = True

        check(closed and time.time() - started < 50, f"{what} closes")
        connection.close()

    check(call("GET", "/api/site")[0] == 200, "real requests go on")



def test_slow_body():
    # A head is small on every route, and the head of a body that comes in pieces is parsed once: each piece parsing it again kept a worker busy
    import socket

    def opened():
        connection = socket.create_connection(("127.0.0.1", PORT))
        connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        connection.settimeout(20)
        return connection

    # A route of code takes a big body, not a big head
    big = opened()
    big.sendall(b"POST /mcp HTTP/1.1\r\nHost: x\r\nX-Fill: " + b"x" * 20000 + b"\r\nContent-Length: 2\r\n\r\nhi")
    answer = big.recv(100)
    check(answer.startswith(b"HTTP/1.1 431"), f"a head of 20 KB is refused on a route of code too, got {answer[:40]}")
    big.close()

    # A head near its limit and a body of 600 KB, twenty bytes at a time: the head is read once, the body still arrives whole
    size = 600000
    slow = opened()
    slow.sendall(("POST /api/game/plugins/save HTTP/1.1\r\nHost: x\r\nContent-Type: application/json\r\nX-Fill: " + "x" * 15000 + f"\r\nContent-Length: {size}\r\n\r\n").encode())

    for offset in range(0, size, 20):
        slow.send(b"x" * 20)

        if offset % 2000 == 0:
            time.sleep(0.001)

    answer = slow.recv(100)
    check(answer.startswith(b"HTTP/1.1 4") and not answer.startswith(b"HTTP/1.1 431"), f"the whole body arrives and gets an answer, got {answer[:40]}")
    slow.close()


def test_unread_answers():
    # Requests one after another with no answer read: the answers would fill the memory of the writes every connection shares, this connection goes instead
    import socket

    flood = socket.create_connection(("127.0.0.1", PORT), timeout=10)
    head = "".join(f"{name}: {value}\r\n" for name, value in PANEL.items())
    # A few megabytes of answers: far below the shared memory, far above what one connection may leave unread
    flood.sendall(f"GET /api/site HTTP/1.1\r\nHost: x\r\n{head}\r\n".encode() * 3000)
    check(call("GET", "/api/hello")[0] == 200, "the others are answered")

    # It goes as soon as its answers pass what one connection may leave unread, not when a timer finds it later: many at once filled the shared memory first
    closed = False
    ending = time.time() + 6

    try:
        while time.time() < ending:
            if flood.recv(1 << 20) == b"":
                closed = True
                break
    except (ConnectionResetError, OSError):
        closed = True

    flood.close()
    check(closed, "the connection that reads no answers is closed at once")


def test_slow_readers():
    # Hundreds of clients that read nothing hold their answers in the memory every connection of a thread shares: the ones that hold the most go,
    # someone who asks for a page meanwhile always gets it
    head = "".join(f"{name}: {value}\r\n" for name, value in PANEL.items())
    asked = f"GET /api/site HTTP/1.1\r\nHost: x\r\n{head}\r\n".encode() * 900
    crowd = []

    def flood(_):
        slow = socket.socket()
        slow.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
        slow.settimeout(5)
        slow.connect(("127.0.0.1", PORT))
        crowd.append(slow)

        try:
            slow.sendall(asked)
        except OSError:
            pass

    answers = []

    with ThreadPoolExecutor(64) as pool:
        flooding = [pool.submit(flood, index) for index in range(400)]

        while not all(one.done() for one in flooding):
            answers.append(call("GET", "/api/hello")[0])

    for _ in range(50):
        answers.append(call("GET", "/api/hello")[0])

    check(answers.count(200) == len(answers) and len(answers) > 50, f"every page came meanwhile, got {len(answers) - answers.count(200)} refusals of {len(answers)}")

    for slow in crowd:
        slow.close()


def test_slow_downloads():
    # Someone on a bad line gets the whole answer however long its end takes
    owner = new_account("slow.reader@example.com")
    game_id = json.loads(create_game(owner, "Slow Reader")[2])["game"]["id"]
    content = os.urandom(3000000)
    request = urllib.request.Request(f"http://127.0.0.1:{PORT}/api/storage/upload?gameId={game_id}&name=slow.bin", data=content, method="POST",
                                     headers={**PANEL, "Cookie": owner, "Content-Type": "application/octet-stream"})

    with urllib.request.urlopen(request, timeout=20) as reply:
        status, text = reply.status, reply.read().decode()

    check(status in (200, 201), f"a file to read slowly, got {status} {text}")
    file = json.loads(text)["file"]["id"]

    def open_download():
        slow = socket.socket()
        slow.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 16384)
        slow.settimeout(20)
        slow.connect(("127.0.0.1", PORT))
        head = "".join(f"{name}: {value}\r\n" for name, value in PANEL.items())
        slow.sendall(f"GET /api/storage/file?id={file} HTTP/1.1\r\nHost: x\r\n{head}Cookie: {owner}\r\nConnection: close\r\n\r\n".encode())
        return slow

    slow = open_download()
    got = b""
    started = time.time()

    # Faster at first, then the last megabyte in thirty five seconds: longer than the server waits for bytes that nobody takes
    while True:
        piece = slow.recv(16384)

        if not piece:
            break

        got += piece

        if len(got) > 2000000:
            time.sleep(0.55)

    took = time.time() - started
    check(got.partition(b"\r\n\r\n")[2] == content and took > 32, f"a slow reader gets all of it, got {len(got)} bytes in {took:.0f} s")


def test_quiet_sockets():
    # A WebSocket that says nothing is asked with a ping, one that answers stays open and one that doesn't closes; the last bytes of a connection
    # that nobody reads don't hold it for ever either
    node, url = start_node(0, ANSEKAI_SOCKET_QUIET="15")
    port = int(url.rsplit(":", 1)[1])
    owner = new_account("quiet.owner@example.com")
    game_id = json.loads(create_game(owner, "Quiet Game")[2])["game"]["id"]
    key = game_detail(owner, game_id)["apiKey"]
    # The node isn't in a network, the game is written into its database by hand
    user = main_sql(f"SELECT owner_id FROM games WHERE id = '{game_id}'")
    node_sql("UPDATE site_settings SET setup_done = true")
    node_sql(f"INSERT INTO users (id, email, display_name) VALUES ('{user}', 'quiet.owner@example.com', 'Quiet')")
    node_sql(f"INSERT INTO games (id, owner_id, name, api_key) VALUES ('{game_id}', '{user}', 'Quiet Game', '{key}')")
    stop_node(node)
    node, url = start_node_again(node, 0)

    try:
        lively = Socket(key, port=port, module="realtime")
        silent = Socket(key, port=port, module="realtime")
        check(lively.status == 101 and silent.status == 101, f"both open, got {lively.head} {silent.head}")
        lively.socket.settimeout(12)
        ending = time.time() + 27
        pings = 0

        while time.time() < ending:
            opcode, payload = lively.read_frame()

            if opcode == 9:
                pings += 1
                lively.socket.sendall(lively.frame(10, payload))

        check(pings >= 3, f"a socket that says nothing is asked again and again, got {pings} pings")
        check(lively.call("realtime.get", {"path": "nothing"})["status"] in (200, 404), "the one that answered is still open")
        silent.socket.settimeout(5)
        closed = False

        try:
            while not closed:
                closed = silent.socket.recv(4096) == b""
        except ConnectionResetError:
            closed = True
        except TimeoutError:
            pass

        check(closed, "the one that didn't is closed")
    finally:
        stop_node(node)


def test_code_race():
    # Wrong codes of one ticket sent at once: each takes a try before it is compared, so the ticket answers five of them at most
    email = "code.race@ansekai.test"
    new_account(email)

    before = len(code_mails(email, "reset_code"))
    ticket = json.loads(call("POST", "/api/auth/forgot", {"email": email})[2])["code"]["ticket"]
    code = new_code(email, "reset_code", before)
    guesses = [code[:6] + pair for pair in ("".join(pair) for pair in itertools.product("23456789", repeat=2)) if pair != code[6:]][:40]
    statuses = []
    start = threading.Barrier(len(guesses))

    def guess(wrong):
        start.wait()
        statuses.append(call("POST", "/api/auth/reset", {"ticket": ticket, "code": wrong, "password": "a new good password"})[0])

    runners = [threading.Thread(target=guess, args=(wrong,)) for wrong in guesses]

    for runner in runners:
        runner.start()

    for runner in runners:
        runner.join()

    check(statuses.count(401) <= 5, f"five wrong codes at most, got {statuses.count(401)} of {sorted(statuses)}")
    check(call("POST", "/api/auth/reset", {"ticket": ticket, "code": code, "password": "a new good password"})[0] == 410, "then the right code is too late")



def test_reset_spam():
    # Anyone can ask for a reset of any address: the codes of resets fill only their own count, the code of a sign in still comes
    email = "reset.spam@ansekai.test"
    new_account(email)

    for _ in range(6):
        check(call("POST", "/api/auth/forgot", {"email": email})[0] == 202, "a stranger asks for a reset")

    before = len(code_mails(email, "sign_in_code"))
    status, _, text = call("POST", "/api/auth/login", {"email": email, "password": "a good password"})
    check(status == 202 and "code" in json.loads(text), f"the owner still gets the code of a sign in, got {status} {text}")

    # Its mail is here before the next sign in asks for another, the later one would otherwise take this code
    new_code(email, "sign_in_code", before)
    check(sign_in({"email": email, "password": "a good password"})[0] == 200, "and signs in")


def test_known_device():
    # Fifty wrong passwords from anywhere leave strangers a few tries each, the browser its owner signed in with has all of its own
    email = "known.device@ansekai.test"
    home = {"X-Ansekai-Client": "198.51.100.200"}
    new_account(email)

    status, headers, _ = sign_in({"email": email, "password": "a good password"}, extra=home)
    device = next((value.split(";")[0] for value in headers.get_all("Set-Cookie") or [] if value.startswith("ansekai_device=")), None)
    check(status == 200 and device, f"a sign in leaves the browser a device cookie, got {status} {headers.get_all('Set-Cookie')}")
    check("HttpOnly" in next(value for value in headers.get_all("Set-Cookie") if value.startswith("ansekai_device=")), "that scripts can't read")

    # Five addresses of a stranger, ten wrong passwords each
    wrong = {"email": email, "password": "not the password"}
    attacker = {"X-Ansekai-Client": "203.0.113.200"}
    statuses = [call("POST", "/api/auth/login", wrong, extra={"X-Ansekai-Client": f"203.0.113.{200 + index // 10}"})[0] for index in range(50)]
    check(statuses[-1] in (401, 429), f"the stranger tries fifty times, got {statuses}")
    check(call("POST", "/api/auth/login", {"email": email, "password": "a good password"}, extra=home)[0] == 202, "the owner gets in from an address of its own")
    few = [call("POST", "/api/auth/login", wrong, extra={"X-Ansekai-Client": "203.0.113.240"})[0] for _ in range(4)]
    check(few[3] == 429, f"a new address of the stranger has three tries, got {few}")

    status, _, text = call("POST", "/api/auth/login", {"email": email, "password": "a good password"}, extra={**home, "Cookie": device})
    check(status == 202, f"the browser of the owner signs in, got {status} {text}")
    check(call("POST", "/api/auth/login", wrong, extra={**attacker, "Cookie": device})[0] in (401, 429), "the cookie doesn't open the password")

    # The cookie is of one account, another account is no matter
    other = "other.device@ansekai.test"
    new_account(other)

    for index in range(50):
        call("POST", "/api/auth/login", {"email": other, "password": "not the password"}, extra={"X-Ansekai-Client": f"203.0.114.{index // 10}"})

    tries = [call("POST", "/api/auth/login", {"email": other, "password": "not the password"}, extra={**home, "Cookie": device})[0] for _ in range(4)]
    check(tries[3] == 429, f"the cookie of another account doesn't help, got {tries}")

    # A new password ends the devices too, like the sessions
    before = len(code_mails(email, "reset_code"))
    ticket = json.loads(call("POST", "/api/auth/forgot", {"email": email})[2])["code"]["ticket"]
    check(call("POST", "/api/auth/reset", {"ticket": ticket, "code": new_code(email, "reset_code", before), "password": "a new good password"})[0] == 200, "the password is reset")
    check(call("POST", "/api/auth/login", {"email": email, "password": "a new good password"}, extra={**home, "Cookie": device})[0] == 202, "the owner signs in")
    tries = [call("POST", "/api/auth/login", {"email": email, "password": "not the password"}, extra={**attacker, "X-Ansekai-Client": "203.0.113.250", "Cookie": device})[0] for _ in range(4)]
    check(tries[3] == 429, f"and the old cookie counts like a stranger, got {tries}")
