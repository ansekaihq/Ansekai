"""The second step of the admin and the limits of the site for one address"""

import base64
import hashlib
import hmac
import json
import struct
import time

from harness import *  # noqa: F401,F403


def totp(secret, step=None):
    key = base64.b32decode(secret + "=" * (-len(secret) % 8))
    digest = hmac.new(key, struct.pack(">Q", int(time.time()) // 30 if step is None else step), hashlib.sha1).digest()
    offset = digest[-1] & 15
    return f"{(struct.unpack('>I', digest[offset:offset + 4])[0] & 0x7FFFFFFF) % 1000000:06}"


def test_second_factor(admin, path):
    head = {"X-Ansekai-Admin": path}
    root = {"email": "root", "password": "a good password"}

    def admin_call(route, body=None):
        status, headers, text = call("POST" if body is not None else "GET", f"/api/admin/second-factor{route}", body, cookie=admin, extra=head)
        return status, json.loads(text) if text else {}

    check(admin_call("")[1] == {"enabled": False, "recoveryLeft": 0}, "off at first")
    check(call("GET", "/api/admin/second-factor", cookie=admin)[0] == 404, "only on the admin side")

    # Another session of the admin, the one that turns it on closes it
    other = session_cookie(call("POST", "/api/auth/login", root)[1])

    status, started = admin_call("/start", {})
    secret = started["secret"]
    check(status == 200 and len(secret) == 32 and started["uri"].startswith("otpauth://totp/") and f"secret={secret}" in started["uri"], f"a secret and its link, got {started}")
    check(admin_call("/confirm", {"code": "000000" if totp(secret) != "000000" else "111111"})[0] == 401, "a wrong first code turns nothing on")
    check(call("POST", "/api/auth/login", root)[0] == 200 and "secondFactor" not in json.loads(call("POST", "/api/auth/login", root)[2]), "nothing changes before the first code")

    status, confirmed = admin_call("/confirm", {"code": totp(secret)})
    codes = confirmed.get("recoveryCodes", [])
    check(status == 200 and confirmed["enabled"] and len(codes) == 10 and confirmed["recoveryLeft"] == 10, f"the first right code turns it on, got {confirmed}")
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
    check(call("POST", "/api/auth/login/second", {"ticket": ticket, "code": codes[1]})[0] == 410, "a used ticket is gone")

    ticket = json.loads(call("POST", "/api/auth/login", root)[2])["secondFactor"]["ticket"]
    check(call("POST", "/api/auth/login/second", {"ticket": ticket, "code": codes[0]})[0] == 401, "a recovery code works once")

    for _ in range(4):
        call("POST", "/api/auth/login/second", {"ticket": ticket, "code": "123456"})

    check(call("POST", "/api/auth/login/second", {"ticket": ticket, "code": codes[1]})[0] == 410, "a ticket takes five tries")
    check(admin_call("")[1]["recoveryLeft"] == 9, "nine recovery codes are left")

    status, renewed = admin_call("/recovery", {"code": codes[1]})
    check(status == 200 and len(renewed["recoveryCodes"]) == 10 and codes[2] not in renewed["recoveryCodes"], "new recovery codes take a code")
    ticket = json.loads(call("POST", "/api/auth/login", root)[2])["secondFactor"]["ticket"]
    check(call("POST", "/api/auth/login/second", {"ticket": ticket, "code": codes[2]})[0] == 401, "and the old ones stop working")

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

    # Twelve of the fifty are spent, each address stays under its ten
    others = [call("POST", "/api/auth/login", wrong, extra={"X-Ansekai-Client": f"198.51.100.{2 + index // 10}"})[0] for index in range(40)]
    check(429 not in others[:35] and others[-1] == 429, f"fifty from all addresses, got {others}")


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
