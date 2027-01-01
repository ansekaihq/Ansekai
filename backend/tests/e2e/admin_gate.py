"""The gate of the admin side: opening it with everything, and the code each critical action waits for"""

import json
import os
import re
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager

from harness import *  # noqa: F401,F403
from security import totp

PASSWORD = "a good password"
DISABLE = "second-factor/disable"
TABLE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "src", "site", "critical.cpp")
NOBODY = "00000000-0000-4000-8000-000000000000"


class Admin:
    """An admin of a server that asks for everything, with one session. It goes through the steps like the panel does"""

    def __init__(self, base, path, name, address, cookie, secret=None, codes=None):
        self.base, self.path, self.name, self.address, self.cookie, self.secret, self.codes = base, path, name, address, cookie, secret, codes or []

    def post(self, route, body=None, confirm=None, extra=None, full="/api/admin/"):
        head = {"X-Ansekai-Admin": self.path, **({"X-Ansekai-Confirm": confirm} if confirm else {}), **(extra or {})}
        status, headers, text = call("POST", full + route, body, cookie=self.cookie, extra=head, base=self.base)
        return status, json.loads(text) if text else {}

    def get(self, route):
        status, _, text = call("GET", "/api/admin/" + route, cookie=self.cookie, extra={"X-Ansekai-Admin": self.path}, base=self.base)
        return status, json.loads(text) if text else {}

    def state(self):
        status, body = self.get("state")
        check(status == 200, f"the state is told, got {status} {body}")
        return body

    def app(self):
        # A code of the app works once and the next one is half a minute away, the tests don't wait for it
        node_sql(f"UPDATE users SET totp_last_step = 0 WHERE username = '{self.name}'")
        return totp(self.secret)

    def proof(self):
        return {"password": PASSWORD, "second": self.app()}

    def mailed(self, before, kind="admin_code"):
        ending = time.time() + 10

        while time.time() < ending:
            found = code_mails(self.address, kind)

            if len(found) > before:
                return found[-1]

            time.sleep(0.1)

        check(False, f"a mail {kind} for {self.address}")

    def unlock(self, body=None):
        """Give everything the state asks for"""
        before = len(code_mails(self.address, "admin_code"))
        status, asked = self.post("unlock", self.proof() if body is None else body)
        check(status == 200 and "ticket" in asked, f"a ticket and a mail, got {status} {asked}")
        status, opened = self.post("unlock/code", {"ticket": asked["ticket"], "code": code_in(self.mailed(before))})
        check(status == 200 and opened == {"unlocked": True}, f"the admin side opens, got {status} {opened}")

    def ask(self, route, body=None):
        """The ticket of a critical action and the code of its mail"""
        forget_mails()
        before = len(code_mails(self.address, "admin_code"))
        status, asked = self.post("confirm", {"path": "/api/admin/" + route, "body": body, **self.proof()})
        check(status == 200, f"a ticket for {route}, got {status} {asked}")
        mail = self.mailed(before)
        return asked, code_in(mail), mail

    def do(self, route, body=None):
        asked, code, _ = self.ask(route, body)
        return self.post(route, body, confirm=f"{asked['ticket']}.{code}")

    def sign_in(self, code=None):
        """Another session of the same admin, with its password and its app"""
        status, _, text = call("POST", "/api/auth/login", {"email": self.name, "password": PASSWORD}, base=self.base)
        ticket = json.loads(text)["secondFactor"]["ticket"]
        status, headers, text = call("POST", "/api/auth/login/second", {"ticket": ticket, "code": code or self.app()}, base=self.base)
        check(status == 200, f"{self.name} signs in with both steps, got {status} {text}")
        return Admin(self.base, self.path, self.name, self.address, session_cookie(headers), self.secret, self.codes)


def code_in(mail):
    return re.search(r"^(?:Code|Kod): ([2-9A-HJ-NP-Z]{4} [2-9A-HJ-NP-Z]{4})$", mail_text(mail), re.MULTILINE).group(1).replace(" ", "")


def forget_mails():
    # An admin gets five codes in ten minutes, the tests ask for more than a person
    node_sql("DELETE FROM admin_confirms")


def wrong_app(admin):
    return next(code for code in ("000000", "111111", "222222", "333333") if code not in {totp(admin.secret, int(time.time()) // 30 + step) for step in (-1, 0, 1, 2)})


@contextmanager
def gated_server(email=True):
    """A main of its own that asks for the second step, the shared one of the tests doesn't. Its admin has set the step up and its side is still closed"""
    url = f"http://127.0.0.1:{PORT + 10}"
    process, base = start_node(0, ANSEKAI_ADMIN_SECOND_STEP="true", ANSEKAI_NODE_NAME=url, ANSEKAI_REGION="Europe")

    try:
        before = len(code_mails("boss@ansekai.test", "email_code"))
        status, headers, text = call("POST", "/api/setup", {"username": "boss", "password": PASSWORD, "email": "boss@ansekai.test", "language": "en", "public": True, "landing": False}, base=base)
        check(status == 201, f"the server is set up, got {status} {text}")
        body = json.loads(text)
        admin = Admin(base, body["user"]["adminPath"], "boss", "boss@ansekai.test", session_cookie(headers))

        check(admin.state()["secondStep"] is False and admin.get("network")[0] == 404, "an admin without a second step only sets it up")
        check(admin.post("unlock", {"password": PASSWORD, "second": "123456"})[0] == 404 and admin.post("network/renew")[0] == 404, "and has nothing to open")

        if email:
            code = new_code("boss@ansekai.test", "email_code", before)
            check(call("POST", "/api/account/email/code", {"ticket": body["code"]["ticket"], "code": code}, cookie=admin.cookie, base=base)[0] == 200, "the email of the admin")

        status, started = admin.post("second-factor/start", {"password": PASSWORD})
        check(status == 200, f"a secret for the app, got {status} {started}")
        admin.secret = started["secret"]
        status, confirmed = admin.post("second-factor/confirm", {"code": totp(admin.secret)})
        check(status == 200 and len(confirmed["recoveryCodes"]) == 10, f"the second step is on, got {status} {confirmed}")
        admin.codes = confirmed["recoveryCodes"]

        yield admin
    finally:
        stop_node(process)


def second_admin(admin):
    """Another admin of the same server, with an app and an email of its own"""
    secret = "JBSWY3DPEHPK3PXPJBSWY3DPEHPK3PXP"
    node_sql(f"INSERT INTO users (username, email, display_name, password_hash, is_admin, plan, totp_secret) SELECT 'deputy', 'deputy@ansekai.test', 'deputy', password_hash, true, 'live', '{secret}' FROM users WHERE username = 'boss'")
    return Admin(admin.base, admin.path, "deputy", "deputy@ansekai.test", None, secret).sign_in()


def test_admin_unlock():
    with gated_server() as admin:
        # Closed, the side tells what it takes and nothing else
        everything = {"locked": True, "needs": ["password", "second", "mail"], "email": "b•••@ansekai.test", "language": "en", "adminPath": admin.path}
        check(admin.state() == everything, f"a session that proved nothing yet gives all three, got {admin.state()}")
        closed = [admin.get(route)[0] for route in ("network", "users", "payments", "alerts", "docs", "second-factor", "mail", "jams", "observe")]
        check(set(closed) == {404}, f"nothing of the admin side answers, got {closed}")
        check(admin.post("docs/create", {"slug": "a", "title": "A", "section": ""})[0] == 404 and admin.post("network/renew")[0] == 404, "neither plain nor critical changes")
        check(admin.post("confirm", {"path": "/api/admin/network/renew", **admin.proof()})[0] == 404, "nor the question for a code")

        # Each one missing or wrong. A wrong password uses no code of the app up, and a recovery code isn't one of the app
        good = admin.app()
        for name, body, error in (("nothing", {}, "wrong_password"), ("no password", {"second": good}, "wrong_password"), ("no code", {"password": PASSWORD}, "wrong_code"),
                                  ("a wrong password", {"password": "not the password", "second": good}, "wrong_password"),
                                  ("a wrong code", {"password": PASSWORD, "second": wrong_app(admin)}, "wrong_code"),
                                  ("a recovery code", {"password": PASSWORD, "second": admin.codes[0]}, "wrong_code")):
            status, body = admin.post("unlock", body)
            check(status == 401 and body == {"error": error}, f"{name} opens nothing, got {status} {body}")

        check(node_sql("SELECT count(*) FROM recovery_codes WHERE used_at IS NOT NULL") == "0", "the recovery code is still there")
        check(not code_mails(admin.address, "admin_code"), "and no mail went out")
        status, asked = admin.post("unlock", {"password": PASSWORD, "second": good})
        check(status == 200 and set(asked) == {"ticket", "email", "minutes"} and asked["email"] == "b•••@ansekai.test" and asked["minutes"] == 10, f"the right ones send the mail, got {status} {asked}")
        check(admin.post("unlock", {"password": PASSWORD, "second": good})[1] == {"error": "wrong_code"}, "a code of the app works once")
        mail = admin.mailed(0)
        text = mail_text(mail)
        check(mail["subject"] == "Ansekai admin: open the admin side for 8 hours", f"the subject says what it opens, got {mail['subject']}")
        check("Account: boss (boss@ansekai.test)" in text and "Address: 127.0.0.1" in text and re.search(r"When: \d{4}-\d\d-\d\d \d\d:\d\d UTC", text) and "Not you?" in text, f"and the mail who, where and when, got {text}")
        check(text.index("Open the admin side") < text.index("Account:") < text.index("Address:") < text.index("When:") < text.index("Code:") < text.index("Not you?"), "in this order")

        code = code_in(mail)
        check(admin.state() == everything, "still closed until the code comes")
        check(admin.post("unlock/code", {"ticket": asked["ticket"], "code": "AAAA AAAA"}) == (401, {"error": "wrong_code"}), "a wrong code")
        check(admin.post("unlock/code", {"ticket": "0" * 64, "code": code}) == (410, {"error": "code_expired"}), "a ticket nobody has")
        check(admin.post("unlock/code", {"ticket": asked["ticket"], "code": code[:4].lower() + " " + code[4:]}) == (200, {"unlocked": True}), "the right one, however it is typed")
        check(admin.post("unlock/code", {"ticket": asked["ticket"], "code": code}) == (410, {"error": "code_expired"}), "works once")
        state = admin.state()
        check(state["locked"] is False and state["secondStep"] is True and state["adminPath"] == admin.path and admin.get("network")[0] == 200 and admin.get("second-factor")[0] == 200, f"the admin side is open, got {state}")
        left = float(node_sql("SELECT extract(epoch FROM admin_until - now()) / 3600 FROM sessions WHERE admin_until IS NOT NULL"))
        check(7.9 < left <= 8, f"for eight hours, got {left}")

        # Another session has its own door. Right after a sign in with both steps only the mail is missing
        other = admin.sign_in()
        check(other.state()["needs"] == ["mail"] and other.get("network")[0] == 404, f"a new session is closed, only the mail is missing, got {other.state()}")
        forget_mails()
        before = len(code_mails(admin.address, "admin_code"))
        status, theirs = admin.post("unlock", admin.proof())
        code = code_in(admin.mailed(before))
        check(other.post("unlock/code", {"ticket": theirs["ticket"], "code": code}) == (410, {"error": "code_expired"}), "the ticket of one session opens no other one")
        other.unlock({})
        check(other.get("network")[0] == 200, "with the code of its own mail it is open")

        # Locking ends it for this session alone, and all three are asked again
        check(other.post("lock") == (200, {}) and other.get("network")[0] == 404 and other.state()["needs"] == ["password", "second", "mail"], "locked again")
        check(admin.get("network")[0] == 200, "the first session goes on")

        # Ten minutes after the sign in the password and the app count as given no longer
        late = admin.sign_in()
        node_sql("UPDATE sessions SET admin_ready_at = admin_ready_at - interval '11 minutes' WHERE admin_ready_at IS NOT NULL")
        check(late.state()["needs"] == ["password", "second", "mail"] and late.post("unlock", {})[1] == {"error": "wrong_password"}, "ten minutes later all three are missing")
        forget_mails()
        late.unlock()

        # Eight hours over
        node_sql("UPDATE sessions SET admin_until = now() - interval '1 second' WHERE admin_until IS NOT NULL")
        check(admin.state()["locked"] is True and admin.get("network")[0] == 404 and late.get("network")[0] == 404, "after eight hours it is closed")
        forget_mails()
        admin.unlock()

        # A sign in over Google never counts as the password
        node_sql("INSERT INTO identities (provider, provider_user_id, user_id) SELECT 'google', 'boss-g', id FROM users WHERE username = 'boss'")
        google_claims.clear()
        google_claims.update(iss="https://accounts.google.com", aud=CLIENT_ID, exp=int(time.time()) + 600, sub="boss-g", email="boss@ansekai.test", email_verified=True, name="Boss")
        _, headers, _ = call("GET", "/api/auth/google", base=admin.base)
        state = re.search(r"state=([0-9a-f]+)", headers["Location"]).group(1)
        _, headers, _ = call("GET", f"/api/auth/google/callback?code=good&state={state}", cookie=f"ansekai_oauth_state={state}", base=admin.base)
        ticket = re.search(r"second=([0-9a-f]+)", headers["Location"]).group(1)
        status, headers, _ = call("POST", "/api/auth/login/second", {"ticket": ticket, "code": admin.app()}, base=admin.base)
        google = Admin(admin.base, admin.path, "boss", admin.address, session_cookie(headers), admin.secret)
        check(status == 200 and google.state()["needs"] == ["password", "second", "mail"], f"Google and the app, the password is missing, got {google.state()}")

        # A new email ends what the old inbox could open, in the session that moved the account too
        check(admin.post("email", {"email": "chief@ansekai.test", "password": PASSWORD}, full="/api/account/") == (401, {"error": "wrong_code"}), "another email takes the code of the app")
        check(admin.post("email", {"email": "chief@ansekai.test", "password": PASSWORD, "second": admin.codes[0]}, full="/api/account/") == (401, {"error": "wrong_code"}), "no recovery code")
        check(admin.post("email", {"email": "chief@ansekai.test", "second": admin.app()}, full="/api/account/")[1] == {"error": "password_required"}, "and still the password")
        forget_mails()
        before = len(code_mails(admin.address, "admin_code"))
        old = admin.post("unlock", admin.proof())[1]["ticket"]
        old_code = code_in(admin.mailed(before))
        before = len(code_mails("chief@ansekai.test", "email_code"))
        status, moving = admin.post("email", {"email": "chief@ansekai.test", **admin.proof()}, full="/api/account/")
        check(status == 202, f"with both the code goes to the new address, got {status} {moving}")
        check(admin.post("email/code", {"ticket": moving["code"]["ticket"], "code": new_code("chief@ansekai.test", "email_code", before)}, full="/api/account/")[0] == 200, "the email moves")
        admin.address = "chief@ansekai.test"
        check(admin.state() == {**everything, "email": "c•••@ansekai.test"}, f"the session that moved it is closed, got {admin.state()}")
        check(admin.post("unlock/code", {"ticket": old, "code": old_code}) == (410, {"error": "code_expired"}), "the code in the old inbox opens nothing")
        forget_mails()
        admin.unlock()

        # A new password ends every session and every ticket
        before = len(code_mails(admin.address, "admin_code"))
        old = admin.post("unlock", admin.proof())[1]["ticket"]
        old_code = code_in(admin.mailed(before))
        before = len(code_mails(admin.address, "reset_code"))
        ticket = json.loads(call("POST", "/api/auth/forgot", {"email": admin.address}, base=admin.base)[2])["code"]["ticket"]
        status, _, text = call("POST", "/api/auth/reset", {"ticket": ticket, "code": new_code(admin.address, "reset_code", before), "password": PASSWORD}, base=admin.base)
        check(admin.get("state")[0] == 404 and admin.post("unlock/code", {"ticket": old, "code": old_code})[0] == 404, "a new password ends the session that waited")
        status, headers, _ = call("POST", "/api/auth/login/second", {"ticket": json.loads(text)["secondFactor"]["ticket"], "code": admin.app()}, base=admin.base)
        fresh = Admin(admin.base, admin.path, "boss", admin.address, session_cookie(headers), admin.secret, admin.codes)
        check(fresh.post("unlock/code", {"ticket": old, "code": old_code}) == (410, {"error": "code_expired"}), "and its ticket")
        check(fresh.state()["needs"] == ["password", "second", "mail"], "a new password over the inbox isn't a sign in with the password")

        # Signing out takes the open admin side with it
        forget_mails()
        fresh.unlock()
        call("POST", "/api/auth/logout", {}, cookie=fresh.cookie, base=admin.base)
        check(fresh.get("state")[0] == 404 and node_sql("SELECT count(*) FROM sessions WHERE admin_until > now()") == "0", "signing out ends it")

        # The routes that hash a password or send a mail have the small limit of an address
        stranger = {"X-Ansekai-Client": "203.0.113.50"}
        statuses = [fresh.post(("unlock", "confirm")[index % 2], {}, extra=stranger)[0] for index in range(31)]
        check(all(status == 404 for status in statuses[:25]) and statuses[30] == 429, f"thirty a minute from one address, got {statuses}")


def test_admin_confirm():
    with gated_server() as admin:
        admin.unlock()
        doc = node_sql("SELECT id FROM docs ORDER BY position LIMIT 1")
        title = node_sql(f"SELECT title FROM docs WHERE id = '{doc}'")
        there = lambda which=doc: node_sql(f"SELECT count(*) FROM docs WHERE id = '{which}'") == "1"
        body = {"id": doc}
        words = [f'Delete the page "{title}" of the docs']

        # A plain action goes through with the open side alone
        check(admin.post("docs/create", {"slug": "gate", "title": "Gate", "section": ""})[0] == 201, "a plain action asks for nothing")
        gate = node_sql("SELECT id FROM docs WHERE slug = 'gate'")

        check(admin.post("docs/delete", body) == (403, {"error": "confirm_required", "words": words}) and there(), f"a critical one says what it would do and doesn't run, got {admin.post('docs/delete', body)}")
        check(admin.post("docs/delete", {"id": NOBODY}) == (404, {"error": "doc_not_found"}), "what isn't there needs no code")

        # Asking for the code takes both of the others
        path = "/api/admin/docs/delete"
        good = admin.app()
        for name, given, error in (("no password", {"second": good}, "wrong_password"), ("no code", {"password": PASSWORD}, "wrong_code"), ("a wrong password", {"password": "nope nope", "second": good}, "wrong_password"),
                                   ("a wrong code", {"password": PASSWORD, "second": wrong_app(admin)}, "wrong_code"), ("a recovery code", {"password": PASSWORD, "second": admin.codes[0]}, "wrong_code")):
            status, answer = admin.post("confirm", {"path": path, "body": body, **given})
            check(status == 401 and answer == {"error": error}, f"{name} gets no mail, got {status} {answer}")

        for asked, answer in (({"path": "/api/admin/docs/create", "body": {}}, (400, {"error": "not_critical"})), ({"path": "/api/admin/nothing"}, (400, {"error": "not_critical"})),
                              ({"path": path, "body": {"id": NOBODY}}, (404, {"error": "doc_not_found"})), ({"path": path, "body": []}, (400, {"error": "invalid_request"})),
                              ({"path": "/api/admin/plans/stop", "body": {}}, (400, {"error": "not_critical"}))):
            got = admin.post("confirm", {**asked, "password": PASSWORD, "second": good})
            check(got == answer, f"{asked} gets {answer}, got {got}")

        check(node_sql("SELECT count(*) FROM admin_confirms WHERE kind = 'action'") == "0", "none of them left a ticket")

        before = len(code_mails(admin.address, "admin_code"))
        status, asked = admin.post("confirm", {"path": path, "body": body, "password": PASSWORD, "second": good})
        check(status == 200 and set(asked) == {"ticket", "words", "email", "minutes"} and asked["words"] == words, f"nothing of that used the code of the app up, got {status} {asked}")
        mail = admin.mailed(before)
        code = code_in(mail)
        check(mail["subject"] == f'Ansekai admin: delete the page "{title}" of the docs' and words[0] in mail_text(mail), f"the mail says the same, got {mail['subject']}")

        ticket = asked["ticket"]
        check(admin.post("docs/delete", body, confirm=f"{ticket}.AAAAAAAA") == (401, {"error": "wrong_code"}) and there(), "a wrong code")
        check(admin.post("docs/delete", body, confirm=ticket)[0] == 401 and admin.post("docs/delete", body, confirm=f".{code}")[0] == 410, "half of it is nothing")
        check(admin.post("docs/delete", {"id": gate}, confirm=f"{ticket}.{code}") == (409, {"error": "confirm_changed"}) and there(gate), "the right code for another page")
        check(admin.post("docs/delete?x=1", body, confirm=f"{ticket}.{code}") == (409, {"error": "confirm_changed"}), "or for a request with something more in it")
        check(admin.post("docs/delete", body, confirm=f"{ticket}.BBBBBBBB")[0] == 401, "the fifth try")
        check(admin.post("docs/delete", body, confirm=f"{ticket}.{code}") == (410, {"error": "code_expired"}) and there(), "the sixth finds no ticket, with the right code too")

        # The code of another change, and a ticket that ran out
        first, first_code, _ = admin.ask("docs/delete", body)
        before = len(code_mails(admin.address, "admin_code"))
        second = admin.post("confirm", {"path": path, "body": {"id": gate}, **admin.proof()})[1]
        second_code = code_in(admin.mailed(before))
        check(admin.post("docs/delete", body, confirm=f"{first['ticket']}.{second_code}") == (401, {"error": "wrong_code"}), "a code belongs to its ticket")
        check(admin.post("network/renew", confirm=f"{first['ticket']}.{first_code}")[1] == {"error": "confirm_changed"}, "and to its action")
        node_sql("UPDATE admin_confirms SET expires_at = now() - interval '1 second'")
        check(admin.post("docs/delete", body, confirm=f"{first['ticket']}.{first_code}") == (410, {"error": "code_expired"}) and there(), "after ten minutes it is gone")

        # An open ticket is no way in for another session, for another admin, or without the session
        first, first_code, _ = admin.ask("docs/delete", body)
        other = admin.sign_in()
        check(other.post("docs/delete", body, confirm=f"{first['ticket']}.{first_code}")[0] == 404, "a closed session gets nothing for it")
        node_sql("DELETE FROM admin_confirms WHERE kind = 'unlock'")
        other.unlock({})
        check(other.post("docs/delete", body, confirm=f"{first['ticket']}.{first_code}") == (410, {"error": "code_expired"}), "another session of the same admin neither")
        deputy = second_admin(admin)
        deputy.unlock({})
        check(deputy.post("docs/delete", body, confirm=f"{first['ticket']}.{first_code}") == (410, {"error": "code_expired"}) and there(), "nor another admin")

        # The same request eight times at once: it happens once
        done = len(code_mails(admin.address, "admin_done"))
        first, first_code, _ = admin.ask("docs/delete", {"id": gate})

        with ThreadPoolExecutor(8) as pool:
            at_once = list(pool.map(lambda _: admin.post("docs/delete", {"id": gate}, confirm=f"{first['ticket']}.{first_code}")[0], range(8)))

        check(at_once.count(200) == 1 and all(status in (200, 409, 410) for status in at_once) and not there(gate), f"one of eight goes through, got {at_once}")

        # Whose answer got lost learns that it ran, and only the same request of the same session does
        again = f"{first['ticket']}.{first_code}"
        check(admin.post("docs/delete", {"id": gate}, confirm=again) == (409, {"error": "confirm_done"}), "the same request once more")
        check(admin.post("docs/delete", body, confirm=again) == (410, {"error": "code_expired"}) and deputy.post("docs/delete", {"id": gate}, confirm=again) == (410, {"error": "code_expired"}) and there(), "another one doesn't")

        # Every admin hears of what was done, with the words and without a code
        told = admin.mailed(done, "admin_done")
        check(told["subject"] == 'Done on the admin side: delete the page "Gate" of the docs' and "Code:" not in mail_text(told) and "Account: boss" in mail_text(told), f"it is told, got {told['subject']}")
        check("Account: boss" in mail_text(deputy.mailed(0, "admin_done")), "to the other admin too")

        # What the action itself refuses isn't told as done
        done = len(code_mails(admin.address, "admin_done"))
        status, answer = admin.do("legal", {"name": "Somebody", "email": "not an email"})
        check(status == 400 and answer == {"error": "invalid_legal"}, f"the action answers for itself, got {status} {answer}")
        time.sleep(4)
        check(len(code_mails(admin.address, "admin_done")) == done, "nobody hears of what didn't happen")

        # A switch somebody else moved after the mail isn't turned back without a word
        site = {"public": True, "landing": False, "signIn": True, "signUp": True, "language": "en"}
        moved = {**site, "signUp": not json.loads(call("GET", "/api/site", base=admin.base)[2])["signUp"]}
        check(admin.do("settings", moved)[0] == 200, "a switch is moved")
        first, first_code, _ = admin.ask("settings", {**moved, "unlimited": True})
        check(len(first["words"]) == 1, f"one more is to be moved, got {first['words']}")
        back = {**moved, "signUp": not moved["signUp"]}
        before = len(code_mails(deputy.address, "admin_code"))
        second = deputy.post("confirm", {"path": "/api/admin/settings", "body": back, **deputy.proof()})[1]
        check(deputy.post("settings", back, confirm=f"{second['ticket']}.{code_in(deputy.mailed(before))}")[0] == 200, "the other admin moves the first one meanwhile")
        check(admin.post("settings", {**moved, "unlimited": True}, confirm=f"{first['ticket']}.{first_code}") == (409, {"error": "confirm_changed"}), "it is asked anew")
        check(json.loads(call("GET", "/api/site", base=admin.base)[2])["signUp"] is not moved["signUp"], "and what the other one did stands")

        # A new password in between
        first, first_code, _ = admin.ask("docs/delete", body)
        node_sql("UPDATE users SET access_epoch = access_epoch + 1 WHERE username = 'boss'")
        check(admin.post("docs/delete", body, confirm=f"{first['ticket']}.{first_code}") == (410, {"error": "code_expired"}) and there(), "a ticket from before a new password opens nothing")

        # Five mails in ten minutes for both kinds together, and the sixth uses no code of the app up
        forget_mails()
        check(all(admin.post("confirm", {"path": path, "body": body, **admin.proof()})[0] == 200 for _ in range(4)) and admin.post("unlock", admin.proof())[0] == 200, "five codes")
        good = admin.app()
        status, headers, text = call("POST", "/api/admin/confirm", {"path": path, "body": body, "password": PASSWORD, "second": good}, cookie=admin.cookie, extra={"X-Ansekai-Admin": admin.path}, base=admin.base)
        answer = json.loads(text)
        check(status == 429 and answer["error"] == "too_many_mails" and 500 < answer["retryAfter"] <= 600 and headers["Retry-After"] == str(answer["retryAfter"]), f"the sixth waits, got {status} {answer}")
        check(admin.post("unlock", {"password": PASSWORD, "second": good})[1]["error"] == "too_many_mails", "for the door too")
        node_sql("UPDATE admin_confirms SET created_at = created_at - interval '11 minutes' WHERE ticket_hash = (SELECT ticket_hash FROM admin_confirms ORDER BY created_at LIMIT 1)")
        check(admin.post("confirm", {"path": path, "body": body, "password": PASSWORD, "second": good})[0] == 200, "when the oldest is ten minutes old there is room again")

        with ThreadPoolExecutor(10) as pool:
            forget_mails()
            ready = admin.sign_in()
            at_once = list(pool.map(lambda _: ready.post("unlock", {})[0], range(10)))

        check(sorted(at_once) == [200] * 5 + [429] * 5, f"ten at once get five mails, got {at_once}")


def test_admin_guesses():
    with gated_server() as admin:
        admin.unlock()
        deputy = second_admin(admin)
        ask = {"path": "/api/admin/network/renew"}

        # Wrong ones count together, also at once and over both doors: ten in a quarter of an hour, then a right one waits too
        with ThreadPoolExecutor(12) as pool:
            guesses = list(pool.map(lambda index: admin.post(("confirm", "unlock")[index % 2], {**ask, "password": f"guess {index}", "second": "123456"}), range(14)))

        # A machine with few cores can't hash all of them at once: who hears busy had no try, and what is left of the ten goes one after the other
        while [status for status, _ in guesses].count(401) < 10 and len(guesses) < 60:
            guesses.append(admin.post("confirm", {**ask, "password": "another guess", "second": "123456"}))

        guesses.append(admin.post("confirm", {**ask, "password": "one too many", "second": "123456"}))
        statuses = [status for status, _ in guesses]
        check(statuses.count(401) == 10 and statuses[-1] == 429 and set(statuses) <= {401, 429, 503}, f"however many come at once, ten tries, got {statuses}")
        waits = [body for status, body in guesses if status == 429]
        check(all(body["error"] == "too_many_tries" and 800 < body["retryAfter"] <= 900 for body in waits), f"and learn how long they wait, got {waits}")
        check(admin.post("confirm", {**ask, **admin.proof()})[0] == 429 and admin.post("email", {"email": "x@ansekai.test", **admin.proof()}, full="/api/account/")[0] == 429, "the right ones wait too")

        # Every admin hears of it, straight and not over the alerts somebody could have turned off
        alarms = lambda address: [mail for mail in code_mails(address, "alert") if "Wrong passwords or codes on the admin side for boss" in mail["subject"]]
        ending = time.time() + 10

        while time.time() < ending and not (alarms(admin.address) and alarms(deputy.address)):
            time.sleep(0.2)

        # Once, or once more when the tenth of them was wrong and one before it was given back
        check(1 <= len(alarms(admin.address)) <= 3 and 1 <= len(alarms(deputy.address)) <= 3, f"both hear of it, got {alarms(admin.address)} {alarms(deputy.address)}")

        # It never closes the sign in, and the other admin goes on
        admin.sign_in()
        deputy.unlock({})
        before = len(code_mails(deputy.address, "admin_code"))
        check(deputy.post("confirm", {**ask, **deputy.proof()})[0] == 200 and deputy.mailed(before), "the other admin isn't held up")
        node_sql("UPDATE users SET admin_fails_since = now() - interval '16 minutes'")
        check(admin.post("confirm", {**ask, **admin.proof()})[0] == 200, "after a quarter of an hour it goes on")

        # With signing in closed a new password is still what ends a session somebody took, for an admin alone
        node_sql("INSERT INTO users (username, email, display_name, plan) VALUES (NULL, 'member@ansekai.test', 'Member', 'solo')")
        status, answer = deputy.do("settings", {"public": True, "landing": False, "signIn": False, "signUp": False, "language": "en"})
        check(status == 200, f"signing in is closed, got {status} {answer}")
        before = len(code_mails(deputy.address, "reset_code"))
        forgotten = [call("POST", "/api/auth/forgot", {"email": email}, base=admin.base) for email in (deputy.address, "member@ansekai.test", "nobody@ansekai.test")]
        check([status for status, _, _ in forgotten] == [forgotten[0][0]] * 3 and all(set(json.loads(text)["code"]) == set(json.loads(forgotten[0][2])["code"]) for _, _, text in forgotten),
              f"every address gets the same answer, got {forgotten}")
        ticket = json.loads(forgotten[0][2])["code"]["ticket"]
        code = new_code(deputy.address, "reset_code", before)
        check(code_mails("member@ansekai.test", "reset_code") == [], "and only the admin a mail")
        tries = [[json.loads(call("POST", "/api/auth/reset", {"ticket": json.loads(text)["code"]["ticket"], "code": "AAAA AAAA", "password": PASSWORD}, base=admin.base)[2])["error"] for _ in range(6)] for _, _, text in forgotten[1:]]
        wrong = json.loads(call("POST", "/api/auth/reset", {"ticket": ticket, "code": "AAAA AAAA", "password": PASSWORD}, base=admin.base)[2])["error"]
        check(tries == [[wrong] * 5 + ["code_expired"]] * 2, f"a wrong code gets the same everywhere, got {wrong} {tries}")
        check(call("POST", "/api/auth/reset", {"ticket": ticket, "code": code, "password": PASSWORD}, base=admin.base)[0] in (200, 202) and deputy.get("state")[0] in (401, 404), "the old session is over")

        # Right ones don't count, however many
        for _ in range(11):
            forget_mails()
            check(admin.post("confirm", {**ask, **admin.proof()})[0] == 200, "right ones never count")


def test_admin_lost_things():
    # Without an email: the password and the app open the side, and everything critical waits until there is one
    with gated_server(email=False) as admin:
        state = admin.state()
        check(state["needs"] == ["password", "second"] and state["email"] is None, f"there is no inbox to ask, got {state}")
        check(admin.post("unlock", {"password": PASSWORD})[1] == {"error": "wrong_code"} and admin.post("unlock", {"second": admin.app()})[1] == {"error": "wrong_password"}, "both of the others")
        check(admin.post("unlock", admin.proof()) == (200, {"unlocked": True}) and admin.state()["locked"] is False, "are enough")
        check(admin.post("network/renew") == (409, {"error": "admin_email_required"}), "a critical action needs the email first")
        check(admin.post("confirm", {"path": "/api/admin/network/renew", **admin.proof()}) == (409, {"error": "admin_email_required"}), "so does its code")
        check(admin.post("docs/create", {"slug": "early", "title": "Early", "section": ""})[0] == 201, "a plain one doesn't")
        check(admin.sign_in().state()["locked"] is False, "a sign in with both gave everything there is")

        before = len(code_mails(admin.address, "email_code"))
        status, moving = admin.post("email", {"email": admin.address, **admin.proof()}, full="/api/account/")
        check(admin.post("email/code", {"ticket": moving["code"]["ticket"], "code": new_code(admin.address, "email_code", before)}, full="/api/account/")[0] == 200, "the email comes")
        check(admin.state()["needs"] == ["password", "second", "mail"], "and from then on its codes")
        admin.unlock()

        # When mails don't arrive, whoever runs the server reads a code there: a new one for the newest ticket, with its words
        run = lambda: subprocess.run([sys.argv[1], "--admin-code"], env={**os.environ, "DATABASE_URL": f"postgresql://postgres@localhost:5432/{NODE_DATABASES[0]}"}, capture_output=True, text=True)
        forget_mails()
        nothing = run()
        check(nothing.returncode == 1 and "nothing on the admin side waits" in nothing.stderr, f"nothing waits, got {nothing}")
        _, unused, _ = admin.ask("docs/delete", {"id": node_sql("SELECT id FROM docs WHERE slug = 'early'")})
        before = len(code_mails(admin.address, "admin_code"))
        asked = admin.post("confirm", {"path": "/api/admin/network/renew", **admin.proof()})[1]
        mailed = code_in(admin.mailed(before))
        printed = run()
        code = re.search(r"^code: ([2-9A-HJ-NP-Z]{4}) ([2-9A-HJ-NP-Z]{4})$", printed.stdout, re.MULTILINE)
        check(printed.returncode == 0 and code and "Make new keys for every server of the network" in printed.stdout and "asked by boss@ansekai.test" in printed.stdout and "early" not in printed.stdout.lower(),
              f"the command prints a code and what it is for, got {printed}")
        check(admin.post("network/renew", confirm=f"{asked['ticket']}.{mailed}") == (401, {"error": "wrong_code"}), "the code of the mail stopped working")
        check(admin.post("network/renew", confirm=f"{asked['ticket']}.{code.group(1)}{code.group(2)}")[0] == 200, "the printed one works")
        check(unused != mailed, "each ticket has a code of its own")

        # Who lost the phone signs in with a recovery code, opens the side with the mail alone, and turns the second step off with another one
        lost = admin.sign_in(admin.codes[0])
        check(lost.state()["needs"] == ["mail"], f"a recovery code stands for the app at the sign in, got {lost.state()}")
        forget_mails()
        lost.unlock({})
        check(lost.post("confirm", {"path": "/api/admin/second-factor/recovery", "password": PASSWORD, "second": admin.codes[1]}) == (401, {"error": "wrong_code"}), "new recovery codes take the app")
        check(lost.post(DISABLE, {"code": admin.codes[1]})[1]["error"] == "confirm_required", "a code in the body alone turns nothing off")
        before = len(code_mails(admin.address, "admin_code"))
        status, asked = lost.post("confirm", {"path": "/api/admin/" + DISABLE, "password": PASSWORD, "second": admin.codes[1].upper()})
        check(status == 200 and asked["words"][0] == "Turn off the second step of the admin boss", f"turning it off takes a recovery code, got {status} {asked}")
        check(node_sql("SELECT count(*) FROM recovery_codes WHERE used_at IS NOT NULL") == "2", "it is used up")
        status, off = lost.post(DISABLE, confirm=f"{asked['ticket']}.{code_in(lost.mailed(before))}")
        check(status == 200 and off == {"enabled": False, "recoveryLeft": 0}, f"the second step is off, got {status} {off}")
        check(lost.state()["secondStep"] is False and lost.get("network")[0] == 404, "and the side closed until there is a new one")
        started = lost.post("second-factor/start", {"password": PASSWORD})[1]
        check(lost.post("second-factor/confirm", {"code": totp(started["secret"])})[0] == 200 and lost.state()["locked"] is True, "the new one opens nothing by itself")


def walk_bodies(admin):
    """A body for each critical route of the table, what its words name, and one that is plain for those that aren't always critical"""
    one = lambda query: node_sql(query)
    name = "sg-1.ansekai.test"
    one(f"INSERT INTO network_members (name, role, region) VALUES ('{name}', 'node', 'Asia')")
    one("INSERT INTO rollouts (sequence, version, state) VALUES (7, '9.9.9', 'paused')")
    one(f"INSERT INTO rollout_members (sequence, name, position) VALUES (7, '{name}', 1)")
    one("INSERT INTO users (email, display_name, plan) VALUES ('dev@example.com', 'Dev', 'studio')")
    user = one("SELECT id FROM users WHERE email = 'dev@example.com'")
    game = one(f"INSERT INTO games (owner_id, name, api_key) VALUES ('{user}', 'Moon', 'walk-key') RETURNING id").splitlines()[0]
    asked = one(f"INSERT INTO plan_requests (user_id, kind, name, plan, purpose) VALUES ('{user}', 'individual', 'Dev', 'live', 'x') RETURNING id").splitlines()[0]
    jam = one("INSERT INTO jams (slug, name, code, seats, ends_at) VALUES ('snow', 'Snow', 'x', 10, now() + interval '9 days') RETURNING id").splitlines()[0]
    one(f"INSERT INTO ready_names (name, game_id, owner_id) VALUES ('moonfall', '{game}', '{user}')")
    month = one("SELECT to_char(now() AT TIME ZONE 'UTC', 'YYYY-MM')")
    one(f"INSERT INTO usage_apart (account, kind, server, body, signature, told_at, dollars, since, heard) VALUES ('{user}', '{month}', '{name}', '{{\"runs\": 1, \"at\": 1}}', 'x', 1, 512.4, 1, 0)")
    doc = one("SELECT id FROM docs ORDER BY position LIMIT 1")
    page = one(f"SELECT title FROM docs WHERE id = '{doc}'")
    site = {"public": True, "landing": False, "signIn": True, "signUp": True, "language": "en"}
    one("INSERT INTO plans SELECT (jsonb_populate_record(p, '{\"id\": \"comet\", \"name\": \"Comet\", \"price_cents\": 900, \"featured\": false, \"stopped_at\": \"2026-01-01T00:00:00Z\"}')).* FROM plans p WHERE id = 'studio'")
    admin.post("plans/sell", {"id": "comet"})  # On no state at all: that isn't done, and the server reads its plans again
    plans = admin.get("plans")[1]
    comet = {"id": "comet", "revision": plans["revision"]}
    studio = next(plan for plan in plans["plans"] if plan["id"] == "studio")

    return {
        "network/remove": ({"name": name}, name, None),
        "network/update": ({"name": name, "deadline": 0}, name, None),
        "network/invite": ({"name": "va-1.ansekai.test"}, "va-1.ansekai.test", None),
        "network/renew": (None, "", None),
        "network/lift": ({"member": name, "game": game}, "Moon", None),
        "network/scylla": ({"user": "reader", "password": "a secret word"}, "reader", None),
        "network/transport": ({"transport": "quic"}, "QUIC", None),
        "network/usage/decide": ({"server": name, "account": user, "kind": month, "dollars": 512.4, "through": True}, "$512.40", None),
        "network/games": ({"name": name, "takes": False}, name, None),
        "network/rollout": ({"action": "skip", "name": name}, "9.9.9", None),
        "network/office": ({"action": "theirs", "id": user}, "dev@example.com", {"action": "again"}),
        "setup": ({"language": "en", "public": True, "landing": True, "region": "Mars", "name": "x"}, "Mars", None),
        "users/hold": ({"userId": user, "status": "banned", "reason": "Because"}, "dev@example.com", None),
        "users/gift": ({"userId": user, "plan": "live", "months": 3}, "dev@example.com", None),
        "users/cancel-plan": ({"userId": user}, "dev@example.com", None),
        "plan-requests/decide": ({"id": asked, "decision": "approve", "months": 2}, "dev@example.com", {"id": asked, "decision": "reject"}),
        "payments": ({"enabled": False}, "", {"note": "Back soon"}),
        "plans/create": ({"revision": plans["revision"], "plan": {**studio, "id": "meteor", "name": "Meteor", "sold": False}}, "Meteor", None),
        "plans/save": ({**comet, "limits": {**studio["limits"], "loops": 9}, "cents": 900, "prices": {"sandbox": {"month": None, "year": None}}}, "Comet", None),
        "plans/sell": (comet, "Comet", None),
        "plans/delete": (comet, "Comet", None),
        "mail/switch": ({"on": True}, "", None),
        "mail/decide": ({"userId": user, "decision": "approve", "granted": 3000}, "3000", {"userId": user, "decision": "reject"}),
        "mail/limit": ({"userId": user, "perDay": 4000}, "4000", None),
        "mail/stop": ({"userId": user, "stopped": True}, "dev@example.com", None),
        "mail/name": ({"name": "moonfall"}, "moonfall", None),
        "jams/save": ({"name": "Rain", "slug": "rain", "seats": 5, "endsAt": "2030-01-01T00:00:00Z"}, "Rain", None),
        "jams/delete": ({"id": jam}, "Snow", None),
        "jams/gift": ({"id": jam, "audience": "all", "cents": 500}, "$5.00", None),
        "settings": ({**site, "signUp": False}, "", {**site, "docsUrl": "https://docs.example.com"}),
        "legal": ({"name": "Sun Oy"}, "Sun Oy", None),
        "alerts": ({"email": False, "telegramToken": "123456:" + "a" * 35}, "Telegram", None),
        "docs/delete": ({"id": doc}, page, None),
        "second-factor/disable": (None, "boss", None),
        "second-factor/recovery": ({}, "boss", None),
    }


def test_admin_table():
    table = re.findall(r'\{"/api/admin/([a-z/-]+)", Kind::(\w+)(.*)\}', open(TABLE).read())
    critical = {route: kind for route, kind, _ in table if kind != "Plain"}
    check(len(table) > 60 and "network/remove" in critical and "docs/save" not in critical, f"the table is read, got {table}")

    with gated_server() as admin:
        admin.unlock()
        bodies = walk_bodies(admin)
        check(set(bodies) == set(critical), f"every critical route has a body here, {set(bodies) ^ set(critical)} differ")
        before = {what: node_sql(what) for what in ("SELECT count(*) FROM network_members", "SELECT status FROM users WHERE email = 'dev@example.com'", "SELECT count(*) FROM jams", "SELECT count(*) FROM docs",
                                                    "SELECT count(*) FROM jam_gifts", "SELECT count(*) FROM usage_apart", "SELECT string_agg(p::text, ' ' ORDER BY id) FROM plans p", "SELECT site_settings::text FROM site_settings", "SELECT totp_secret IS NULL FROM users WHERE username = 'boss'")}
        english = {}

        for route, (body, thing, _) in bodies.items():
            status, answer = admin.post(route, body)
            check(status == 403 and answer["error"] == "confirm_required" and set(answer) == {"error", "words"}, f"{route} waits for its code, got {status} {answer}")
            check(all(isinstance(line, str) and line and "\n" not in line for line in answer["words"]) and thing in " ".join(answer["words"]), f"{route} names {thing}, got {answer['words']}")
            check(not re.search(r"[0-9a-f]{8}-[0-9a-f]{4}-", " ".join(answer["words"])) and "a secret word" not in str(answer) and "a" * 35 not in str(answer), f"{route} shows no ids and no secrets, got {answer['words']}")
            check(admin.post(route, body, confirm="0" * 64 + ".AAAAAAAA") == (410, {"error": "code_expired"}), f"{route} takes no ticket nobody has")
            check(admin.post(route, "a text")[0] == 400, f"{route} takes only an object")
            english[route] = answer["words"]

        after = {what: node_sql(what) for what in before}
        check(before == after, f"and nothing changed, got {[(what, before[what][:300], after[what][:300]) for what in before if before[what] != after[what]]}")

        # What isn't always critical goes through when nothing critical is in it
        for route, (_, _, plain) in bodies.items():
            if plain is not None:
                if route == "mail/decide":
                    node_sql("INSERT INTO mail_limit_requests (user_id, wanted, purpose) SELECT id, 5000, 'x' FROM users WHERE email = 'dev@example.com'")

                status, answer = admin.post(route, plain)
                check(status == 200, f"{route} without anything critical goes through, got {status} {answer}")

        # The words follow the language of the site, with the same things in them
        node_sql("UPDATE plan_requests SET status = 'pending'")
        site = bodies["settings"][2]
        check(admin.post("settings", {**site, "language": "tr"})[0] == 200, "the language alone is plain")

        for route, (body, thing, _) in bodies.items():
            answer = admin.post(route, body)[1]
            check(answer.get("words") and answer["words"][0] != english[route][0] and thing in " ".join(answer["words"]), f"{route} speaks Turkish, got {answer}")

        # A time as people read it, and a limit that is empty is the one of the plan and not none
        jam = lambda limits: admin.post("jams/save", {"name": "Rain", "endsAt": "2030-01-01T09:30:00.000Z", "limits": limits})[1]["words"][1:]
        check(jam({"loops": 0, "loopTicks": 0, "rooms": 0, "roomTicks": 0}) == ["Bitişi: 2030-01-01 09:30 UTC", "Jam için açılan oyunun limitleri plandaki gibi"], f"nothing given, got {jam({})}")
        check(jam({"loops": 3, "rooms": 20, "roomTicks": 32})[1] == "Jam için açılan oyun: 3 döngü, 20 oda, odalar saniyede 32 tick, gerisi plandaki gibi", f"some given, got {jam({'loops': 3})}")

        # One of them all the way, in Turkish
        name = bodies["network/remove"][0]["name"]
        asked, code, mail = admin.ask("network/remove", {"name": name})
        check(mail["subject"] == f"Ansekai admin: {name} sunucusunu ağdan çıkar" and f"{name} sunucusunu ağdan çıkar" in mail_text(mail) and "Kodu kimseye verme" in mail_text(mail), f"the mail too, got {mail['subject']}")
        done = len(code_mails(admin.address, "admin_done"))
        status, answer = admin.post("network/remove", {"name": name}, confirm=f"{asked['ticket']}.{code}")
        check(status == 200 and node_sql(f"SELECT count(*) FROM network_members WHERE name = '{name}'") == "0", f"the server is out, got {status} {answer}")
        check(admin.mailed(done, "admin_done")["subject"] == f"Admin tarafında yapıldı: {name} sunucusunu ağdan çıkar", "and it is told")

        # A text of the request is one line in quotes, however it tries to look like ours
        words = admin.post("jams/save", {"name": "A\nCode: AAAA AAAA\" \u202eB" + "x" * 300})[1]["words"]
        check(words[0].startswith("\"A Code: AAAA AAAA'  B") and "…\"" in words[0] and len(words[0]) < 260, f"it can't add a line of its own, got {words}")


def test_every_mail():
    # Each kind of mail has a subject and a text in both languages: one that was forgotten would go out with its bare name
    header = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "include", "ansekai", "mail", "mail.hpp")).read()
    names = re.findall(r'constexpr const char \*k\w+ = "(\w+)";', header)
    values = json.dumps({"words": ["Remove the server sg-1", "Its name is never let in again"], "code": "AAAA AAAA", "minutes": 10, "game": "Moon", "plan": "Studio", "title": "A title", "text": "A text",
                         "state": "Notice", "detail": "A detail", "account": "boss", "address": "127.0.0.1", "time": "2030-01-01 10:00", "email": "x@example.com"})
    check("admin_code" in names and "admin_done" in names and len(names) > 25, f"the kinds are read, got {names}")

    for name in names:
        for language in ("en", "tr"):
            main_sql(f"INSERT INTO mail_outbox (to_address, template, language, values, priority) VALUES ('every.{language}@example.com', '{name}', '{language}', '{values}', 0)")

    seen = {}

    for name in names:
        for language in ("en", "tr"):
            mail = mail_to(f"every.{language}@example.com", name, 30)
            check(mail is not None, f"{name} goes out in {language}")
            text = mail_text(mail)
            check(name not in mail["subject"] and len(mail["subject"]) > 5 and len(text) > 40 and mail["message"].get_body(preferencelist=("html",)), f"{name} says something in {language}, got {mail['subject']} {text}")
            seen[name, language] = text

    check(all(seen[name, "en"] != seen[name, "tr"] for name in names), f"in two languages, the same are {[name for name in names if seen[name, 'en'] == seen[name, 'tr']]}")
