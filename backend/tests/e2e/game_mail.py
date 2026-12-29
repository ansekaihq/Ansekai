"""Mails of games to their players: the mail accounts a developer connects, and what a mail server of somebody else may do to this one."""
import base64
import ctypes
import html
import json
import os
import re
import struct
import subprocess
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import zlib

from harness import (BASE, DATABASE, PANEL, call, check, create_game, forget_member, give_plan, google_id_token, mail_text, mail_to, mails, mails_lock, main_sql, new_account,
                     node_sql, sql, start_node, stop_node)
from mailserver import HOST, MailServer

folder = tempfile.TemporaryDirectory()
server = MailServer(folder.name)

PASSWORD = server.password
SECRETS = (PASSWORD, "another secret")


def environment():
    return {"ANSEKAI_MAIL_TEST": server.setting()}


def reset():
    server.habit, server.refuse, server.methods, server.password = "", {}, "PLAIN LOGIN", PASSWORD

    with server.lock:
        server.mails.clear()
        server.logins.clear()
        server.commands.clear()


def form(address="no-reply@studio.example.com", **changes):
    return {"address": address, "senderName": "Kedi Oyunları", "host": HOST, "port": 587, "username": "games", "password": PASSWORD, "perDay": 500, **changes}


def raw(query):
    # sql() opens a locked value on its way, here it matters that it is locked
    return sql(DATABASE, f"SELECT 'raw ' || ({query})").removeprefix("raw").strip()


class Panel:
    """The mail page of one game, like its owner sees it."""

    def __init__(self, email, plan=None):
        self.email, self.cookie = email, new_account(email)

        if plan:
            check(give_plan(self.cookie, plan) == 200, f"the plan {plan}")

        self.game = json.loads(create_game(self.cookie, "Mail Game")[2])["game"]["id"]

    def post(self, route, body, **more):
        status, _, text = call("POST", f"/api/game/mail/{route}", {"gameId": self.game, **body}, cookie=self.cookie, **more)
        check(PASSWORD not in text, "a password never comes back")
        return status, json.loads(text) if text else {}

    def page(self):
        status, _, text = call("GET", f"/api/game/mail?id={self.game}", cookie=self.cookie)
        check(status == 200 and all(secret not in text for secret in SECRETS) and "enc1:" not in text, f"the page, without a password, got {status}")
        return json.loads(text)

    def account(self, address):
        return next(item for item in self.page()["accounts"] if item["address"] == address)

    def save(self, **changes):
        status, body = self.post("save", form(**changes))
        check(status == 200, f"an account is saved, got {status} {body}")
        return self.account(changes.get("address", form()["address"]))

    def test(self, account, seconds=60):
        """Press the button and wait like the page does: the state, the stage and the number."""
        status, body = self.post("test", {"accountId": account["id"], "language": "en"})
        check(status == 201, f"a test is put in line, got {status} {body}")
        ending = time.time() + seconds

        while time.time() < ending:
            state = json.loads(call("GET", f"/api/game/mail/test?id={self.game}&test={body['test']}", cookie=self.cookie)[2])

            if state["state"] != "waiting":
                return state["state"], state["stage"], state["code"]

            time.sleep(0.1)

        return "waiting", "", None


def test_game_mail_accounts():
    # The accounts of a game: what may be typed, who may see it, how many a plan has. No connection is made for any of this
    reset()
    before = server.connections
    owner = Panel("game.mail.owner@example.com")
    check(owner.page() == {"accounts": [], "most": 1, "testTo": owner.email, "ready": True}, "an empty page, Solo connects one address")

    for wrong, changes in (("invalid_address", {"address": "a@studio.example.com\r\nBcc: all@example.com"}), ("invalid_address", {"address": "Studio <a@studio.example.com>"}),
                           ("invalid_address", {"address": "a@localhost"}), ("invalid_sender_name", {"senderName": "support@bank.example"}),
                           ("invalid_host", {"host": "127.0.0.1"}), ("invalid_host", {"host": "localhost"}), ("invalid_host", {"host": "2130706433"}), ("invalid_host", {"host": "[::1]"}),
                           ("invalid_host", {"host": "smtp://mail.test"}), ("invalid_host", {"host": "mail.test/x"}), ("invalid_host", {"host": "mail.test:22"}), ("invalid_port", {"port": 25}),
                           ("invalid_port", {"port": 5432}), ("invalid_port", {"port": "587"}), ("invalid_login", {"username": ""}), ("invalid_login", {"username": "a\r\nQUIT"}),
                           ("invalid_login", {"password": "a\nb"}), ("invalid_per_day", {"perDay": 0}), ("invalid_per_day", {"perDay": -5}), ("password_needed", {"password": ""})):
        status, body = owner.post("save", form(**changes))
        check(status == 400 and body["error"] == wrong, f"{changes} is {wrong}, got {status} {body}")

    first = owner.save()
    check(first["main"] and not first["tested"] and first["address"] == "no-reply@studio.example.com" and first["perDay"] == 500, f"the first one sends the codes once it is tested, got {first}")
    told = mail_to(owner.email, "security_changed")
    check(told and "no-reply@studio.example.com" in mail_text(told), "the owner hears of it by a mail of the site")
    check(owner.post("save", form("second@studio.example.com"))[1]["error"] == "too_many_accounts", "Solo has one")

    # The password lies locked in the database, with the server it is for
    kept = raw(f"SELECT password FROM game_mail_accounts WHERE game_id = '{owner.game}'")
    check(kept.startswith("enc1:") and PASSWORD not in kept, f"the password is locked, got {kept[:20]}")

    # Nobody else gets in: another customer, nobody at all, a deploy key, the key of the game
    other = Panel("mail.other@example.com")
    key = json.loads(call("GET", f"/api/game?id={owner.game}", cookie=owner.cookie)[2])["game"]["apiKey"]
    deploy = json.loads(call("POST", "/api/deploy-keys/create", {"gameId": owner.game, "name": "ci", "scopes": ["read", "write", "publish"]}, cookie=owner.cookie)[2])["secret"]

    for who in ({"cookie": other.cookie}, {}, {"extra": {"Authorization": f"Bearer {deploy}"}}, {"extra": {"X-Ansekai-Key": key}}):
        check(call("GET", f"/api/game/mail?id={owner.game}", **who)[0] in (401, 403, 404), f"the page is for the owner alone, {who}")
        for route in ("save", "delete", "main", "test"):
            check(call("POST", f"/api/game/mail/{route}", {"gameId": owner.game, "accountId": first["id"], **form()}, **who)[0] in (401, 403, 404), f"{route} is for the owner alone, {who}")

    check(other.post("save", form(accountId=first["id"]))[1]["error"] == "account_not_found", "an account of another game isn't there")
    check(other.post("delete", {"accountId": first["id"]})[0] == 404 and other.post("test", {"accountId": first["id"]})[0] == 404, "for nothing")

    # Another server, port or name needs the password again: a session somebody else holds can't send it to a server of its own
    for changes in ({"host": "smtp.evil.example"}, {"port": 465}, {"username": "other"}):
        status, body = owner.post("save", form(accountId=first["id"], **{"password": "", **changes}))
        check(status == 400 and body["error"] == "password_needed", f"{changes} asks for the password, got {status} {body}")

    check(owner.post("save", form(accountId=first["id"], password="", senderName="Yeni Ad"))[0] == 200 and owner.account(first["address"])["senderName"] == "Yeni Ad", "a new name doesn't")

    # Studio has five. The main one goes, the oldest takes its place; a smaller plan keeps the main one and the oldest
    studio = Panel("mail.studio@example.com", "studio")
    studio.save(address="a@studio.example.com")

    for name in ("b", "c", "d", "e"):
        studio.save(address=f"{name}@studio.example.com")

    check(studio.post("save", form("f@studio.example.com"))[1]["error"] == "too_many_accounts", "Studio has five")
    check(studio.post("save", form("a@studio.example.com"))[1]["error"] == "address_taken", "an address is there once")
    check(studio.post("main", {"accountId": studio.account("d@studio.example.com")["id"]})[0] == 200 and studio.page()["accounts"][0]["address"] == "d@studio.example.com", "another main one")
    check(not studio.account("a@studio.example.com")["main"] and studio.post("delete", {"accountId": studio.account("d@studio.example.com")["id"]})[0] == 200, "it is removed")
    check(studio.account("a@studio.example.com")["main"], "and the oldest one sends the codes")
    check(give_plan(studio.cookie, "solo") == 200 and [item["overPlan"] for item in studio.page()["accounts"]] == [False, True, True, True], "a smaller plan keeps the main one")

    # Many at once stay within the plan
    racer = Panel("mail.racer@example.com")
    answers = []
    threads = [threading.Thread(target=lambda index=index: answers.append(racer.post("save", form(f"r{index}@studio.example.com"))[0])) for index in range(12)]
    [thread.start() for thread in threads]
    [thread.join() for thread in threads]
    check(answers.count(200) == 1 and len(racer.page()["accounts"]) == 1, f"twelve at once are one, got {answers}")

    # Nobody sends as the site or as a server of the network
    name = sql(DATABASE, "SELECT node_name FROM site_settings").split("//")[-1].split(":")[0]
    check(name and (name.replace(".", "").isdigit() or owner.post("save", form(f"admin@{name}", accountId=first["id"]))[1]["error"] == "address_of_site"), "an address of the site is refused")
    check(server.connections == before, "and nobody was called for any of this")


def test_game_mail_sending():
    # A test goes out through the server of the customer, over TLS and with the login, and each refusal is told as what it is
    reset()
    owner = Panel("mail.sender@example.com", "studio")
    account = owner.save()
    state = owner.test(account)
    check(state == ("sent", "sent", None), f"the test arrives, got {state}")
    mail = server.wait()[0]
    check(mail["to"] == owner.email and mail["from"] == account["address"] and mail["logged_in"] and "works" in mail["subject"], f"at the owner, from the address, got {mail['to']} {mail['from']}")
    check(str(mail["message"]["From"]).endswith("<no-reply@studio.example.com>") and "Kedi" in str(mail["message"]["From"]) and mail["message"].get_content_type() == "text/plain", "as it was typed")
    check(server.logins == [("games", PASSWORD)] and not any(command.startswith("plain ") and command.split(" ")[1] not in ("EHLO", "STARTTLS") for command in server.commands),
          f"nothing but the start of TLS is said in the open, got {server.commands}")
    check(owner.account(account["address"])["tested"], "the account counts as tested")
    check(sql(DATABASE, f"SELECT count(*) FROM game_mails WHERE game_id = '{owner.game}' AND to_address IS NOT NULL") == "0", "nobody keeps whom it went to")

    # A new password wants a new test. What the server says comes back as our own word and three digits, never as its text
    cases = (({"LOGIN": "535 5.7.8 <b>secret text</b>"}, "", "login", 535), ({"LOGIN": "454 4.7.0 too many"}, "", "login", 454), ({"MAIL": "553 5.7.1 relaying"}, "", "sender", 553),
             ({"RCPT": "550 5.1.1 nobody"}, "", "recipient", 550), ({"DATA": "550 5.4.5 daily limit"}, "", "day_is_full", 550), ({"TEXT": "554 5.7.1 spam"}, "", "text", 554),
             ({"GREETING": "554 go away"}, "", "connect", 554), ({}, "no tls", "secure", None), ({}, "gone text", "unsure", None), ({}, "flood ehlo", "connect", None),
             ({}, "answers before tls", "connect", None))
    game = [Panel(f"mail.case{index}@example.com") for index in range(len(cases))]
    accounts = [panel.save(address=f"case{index}@studio.example.com") for index, panel in enumerate(game)]

    for index, (refuse, habit, stage, code) in enumerate(cases):
        reset()
        server.refuse, server.habit = refuse, habit
        state = game[index].test(accounts[index])
        check(state == ("unsure" if stage == "unsure" else "failed", stage, code), f"{refuse} {habit} is {stage} {code}, got {state}")
        shown = game[index].account(accounts[index]["address"])
        check(not shown["tested"], f"and the account isn't tested by it, got {shown}")

    reset()
    server.methods = ""
    check(game[7].test(accounts[7]) == ("failed", "no_login", None) and not server.mails, "a server that asks for no login gets no text")
    reset()
    check(game[0].test(accounts[0])[0] == "sent" and game[0].account(accounts[0]["address"])["restUntil"] is None, "a repaired server works at once, whatever the account rested for")

    # A name that leads into this machine or a private network opens no connection
    for index, host in enumerate(("localtest.me", "169.254.169.254.nip.io", "10.0.0.1.nip.io")):
        panel = game[index + 1]
        check(panel.post("save", form(accounts[index + 1]["address"], accountId=accounts[index + 1]["id"], host=host, port=2525))[0] == 200, "a name like any other")
        state = panel.test(panel.account(accounts[index + 1]["address"]))
        check(state[0] == "failed" and state[1] in ("blocked", "connect"), f"{host} is never reached, got {state}")

    # A test that waits is the only one, and an hour has ten
    server.habit = "silent mail"
    slow = game[8]
    ids = [slow.post("test", {"accountId": accounts[8]["id"]}) for _ in range(2)]
    check(ids[0][0] == 201 and ids[1] == (409, {"error": "test_waits"}), f"one at a time, got {ids}")
    started = time.time()
    check(call("GET", "/api/health")[0] == 200 and time.time() - started < 1, "the server goes on while a mail server says nothing")
    reset()
    check(game[9].test(accounts[9])[0] == "sent" and time.time() - started < 15, "and so do the others")
    answers = [game[9].post("test", {"accountId": accounts[9]["id"]})[0] for _ in range(12)]
    check(answers.count(429) >= 2 and answers[-1] == 429, f"ten tests an hour, got {answers}")

    # The server changes while a test is under way: what the old one said doesn't count for the new one
    reset()
    server.habit = "slow text"
    race = Panel("mail.race@example.com")
    raced = race.save(address="race@studio.example.com")
    check(race.post("test", {"accountId": raced["id"]})[0] == 201 and server_took(1), "a test is under way")
    check(race.post("save", form("race@studio.example.com", accountId=raced["id"], host="smtp.elsewhere.example"))[0] == 200, "the owner names another server meanwhile")
    check(server.wait(1, 45) and not (time.sleep(3) or race.account("race@studio.example.com")["tested"]), "the old answer says nothing about it")
    reset()


def server_took(count, seconds=15):
    ending = time.time() + seconds

    while time.time() < ending:
        with server.lock:
            if sum(command.startswith("tls DATA") for command in server.commands) >= count:
                return True

        time.sleep(0.05)

    return False


def test_game_mail_logins():
    # Five refused logins an hour are all a customer gets, over all accounts: the provider would block the address of this server for every other game too
    reset()
    owner = Panel("mail.guesser@example.com", "studio")
    accounts = [owner.save(address=f"guess{index}@studio.example.com", password="wrong") for index in range(3)]
    tried = [owner.test(accounts[index % 3], 5) for index in range(6)]
    check([state[1] for state in tried[:5]] == ["login"] * 5 and len(server.logins) == 5, f"five are tried, got {tried} {len(server.logins)}")
    check(tried[5][0] == "waiting", f"the sixth waits, got {tried[5]}")
    honest = Panel("mail.honest@example.com")
    check(honest.test(honest.save())[0] == "sent", "another customer goes on")

    # A row that was changed by hand, a value of somebody else in it, a lost key: no connection is made with any of them
    before = server.connections
    victim = honest.account(form()["address"])
    sql(DATABASE, f"UPDATE game_mail_accounts SET host = '{HOST}', username = 'stranger' WHERE id = '{victim['id']}'")
    check(honest.test(victim) == ("failed", "password", None), "the password belongs to the name it was saved with")
    sql(DATABASE, f"UPDATE game_mail_accounts SET password = (SELECT password FROM game_mail_accounts WHERE id = '{accounts[0]['id']}'), username = 'games' WHERE id = '{victim['id']}'")
    check(honest.test(victim) == ("failed", "password", None), "and to its account")
    check(server.connections == before, "nobody is called with a password that isn't theirs")
    secret = raw("SELECT gossip_key FROM site_settings")
    trap = Panel("mail.trap@example.com")
    check(secret.startswith("enc1:") and trap.post("save", form("trap@studio.example.com", password=secret))[0] == 200, "a password may look like anything")
    trap.test(trap.account("trap@studio.example.com"))
    check(server.logins[-1][1] == secret, "and goes out as it was typed: a locked secret of the server isn't opened for whoever types it")

    # A deleted game forgets its logins
    check(call("POST", "/api/game/delete", {"gameId": trap.game, "name": "Mail Game"}, cookie=trap.cookie)[0] == 200, "the game goes")
    check(raw(f"SELECT password FROM game_mail_accounts WHERE game_id = '{trap.game}'") == "", "and the password with it")
    reset()


def text_of(mail):
    """The words of a mail, for whoever looks at no HTML."""
    return mail["message"].get_body(("plain",)).get_content()


def html_of(mail):
    return mail["message"].get_body(("html",)).get_content()


def code_in(mail):
    """The code of a mail like a player reads it, between two empty lines."""
    return next(line for line in text_of(mail).splitlines() if len(line) == 9 and line[4] == " " and line.replace(" ", "").isalnum() and line.isupper())


class Players:
    """A game with a tested mail account, and its players over HTTP or a socket."""

    def __init__(self, email, plan="live", per_day=500):
        self.panel = Panel(email, plan)
        self.key = {"X-Ansekai-Key": json.loads(call("GET", f"/api/game?id={self.panel.game}", cookie=self.panel.cookie)[2])["game"]["apiKey"]}
        check(call("POST", "/api/game/auth-method", {"gameId": self.panel.game, "method": "email_password", "enabled": True}, cookie=self.panel.cookie)[0] == 200, "players sign in with an email")
        account = self.panel.save(address=f"codes@{email.split('@')[0]}.example.com", perDay=per_day)
        check(self.panel.test(account)[0] == "sent", "its mail account works")

    def ask(self, route, body, token=None):
        extra = {**self.key, **({"Authorization": f"Bearer {token}"} if token else {})}
        status, _, text = call("POST", f"/api/players/{route}", body, extra=extra) if body is not None else call("GET", f"/api/players/{route}", extra=extra)
        return status, json.loads(text) if text else {}

    def register(self, email, password="a good password"):
        status, body = self.ask("register", {"email": email, "password": password})
        check(status == 201 and body["player"]["verified"] is False, f"a new player proved nothing, got {status} {body}")
        return body["token"], body["player"]["id"]

    def signed_in(self, token):
        return self.ask("me", None, token)[0] == 200

    def mail(self, to, count=1, seconds=15):
        """The newest mail to an address, once so many came."""
        ending = time.time() + seconds

        while time.time() < ending:
            with server.lock:
                found = [mail for mail in server.mails if mail["to"] == to]

            if len(found) >= count:
                return found[-1]

            time.sleep(0.05)

        check(False, f"{count} mails to {to}, got {len(found)}")


def test_game_mail_reset():
    # A player who forgot the password gets back in with a code, and nobody else does: whoever asks learns nothing, a guess gets nowhere, and what was open closes
    reset()
    game = Players("reset.owner@example.com")
    first, player_id = game.register("mia@example.com")
    second = game.ask("login", {"email": "mia@example.com", "password": "a good password"})[1]["token"]

    # The same answer for an address nobody has
    known, unknown = game.ask("forgot", {"email": "mia@example.com"}), game.ask("forgot", {"email": "nobody@example.com"})
    check(known[0] == unknown[0] == 200 and known[1].keys() == unknown[1].keys() == {"ticket"} and len(known[1]["ticket"]) == len(unknown[1]["ticket"]), f"both look the same, got {known} {unknown}")
    mail = game.mail("mia@example.com")
    code, ticket = code_in(mail), known[1]["ticket"]
    check("Mail Game" in mail["subject"] and code not in mail["subject"], "the mail names the game, and a locked phone doesn't show the code")
    kept = raw(f"SELECT string_agg(c::text, ' ') FROM player_codes c") + raw("SELECT string_agg(m::text, ' ') FROM game_mails m")
    check(code.replace(" ", "") not in kept and ticket not in kept, "neither the code nor the ticket is in the database")
    check(not any(item["to"] == "nobody@example.com" for item in server.mails), "nobody gets no mail")

    # Both tickets fail the same way, five tries and then none, also when all come at once
    answers = [game.ask("reset", {"ticket": item, "code": "AAAA AAAA", "password": "another password"}) for item in (known[1]["ticket"], unknown[1]["ticket"])]
    check(answers[0] == answers[1] == (400, {"error": "wrong_code"}), f"a wrong code says the same, got {answers}")
    for item in (known[1]["ticket"], unknown[1]["ticket"]):
        got = []
        threads = [threading.Thread(target=lambda item=item: got.append(game.ask("reset", {"ticket": item, "code": "BBBB BBBB", "password": "another password"})[1]["error"])) for _ in range(12)]
        [thread.start() for thread in threads]
        [thread.join() for thread in threads]
        check(sorted(set(got)) == ["code_expired", "wrong_code"] and got.count("wrong_code") == 4, f"four more tries, got {got}")
    check(game.ask("reset", {"ticket": ticket, "code": code, "password": "another password"})[1]["error"] == "code_expired", "the right code comes too late then")

    # A new ticket, a password that is too short costs no try, the code in small letters is the same
    ticket = game.ask("forgot", {"email": "MIA@Example.com", "locale": "tr-TR"})[1]["ticket"]
    mail = game.mail("mia@example.com", 2)
    code = code_in(mail)
    check("Yeni şifren" in mail["subject"], f"in the language of the player, got {mail['subject']}")
    check(game.ask("reset", {"ticket": ticket, "code": code, "password": "short"})[1]["error"] == "invalid_password", "a short password is told first")
    check(game.ask("reset", {"ticket": ticket, "code": code.lower().replace(" ", ""), "password": "a new password"}) == (200, {}), "the password is new")
    check(not game.signed_in(first) and not game.signed_in(second), "every session is closed")
    check(game.ask("reset", {"ticket": ticket, "code": code, "password": "once more please"})[1]["error"] == "code_expired", "a code works once")
    check(game.ask("login", {"email": "mia@example.com", "password": "a good password"})[0] == 401, "the old password is gone")
    fresh = game.ask("login", {"email": "mia@example.com", "password": "a new password"})
    check(fresh[0] == 200 and fresh[1]["player"]["verified"] and fresh[1]["player"]["id"] == player_id, f"the new one works, and the address is proven, got {fresh}")

    # A stranger who asks all day closes nothing: mails stop, tickets don't, and each opens with a code that is in the inbox
    game.register("leo@example.com")
    tickets = [game.ask("forgot", {"email": "leo@example.com"})[1]["ticket"] for _ in range(12)]
    code = code_in(game.mail("leo@example.com", 3))
    time.sleep(1.5)
    check(sum(item["to"] == "leo@example.com" for item in server.mails) == 3, f"three mails at once are the most")
    check(game.ask("reset", {"ticket": tickets[-1], "code": code, "password": "leo is back again"}) == (200, {}), "his own ticket opens with the code of a mail he has")
    check(all(game.ask("reset", {"ticket": item, "code": code, "password": "not leo at all"})[0] == 400 for item in tickets[:3]), "and every other ticket is closed by it")
    check(game.ask("login", {"email": "leo@example.com", "password": "leo is back again"})[0] == 200, "his password is the one he chose")

    # A sign in that is on its way with the old password opens nothing: the password is checked, then a reset ends, and only then the session would be made
    game.register("ada@example.com")
    ticket = game.ask("forgot", {"email": "ada@example.com"})[1]["ticket"]
    code = code_in(game.mail("ada@example.com"))
    tokens, stop = [], threading.Event()

    def sign_in():
        while not stop.is_set():
            status, body = game.ask("login", {"email": "ada@example.com", "password": "a good password"})
            if status == 200:
                tokens.append(body["token"])

    threads = [threading.Thread(target=sign_in) for _ in range(4)]
    [thread.start() for thread in threads]
    time.sleep(1)
    check(game.ask("reset", {"ticket": ticket, "code": code, "password": "ada has a new one"}) == (200, {}), "a reset while somebody signs in all the time")
    time.sleep(0.5)
    stop.set()
    [thread.join() for thread in threads]
    check(tokens and not any(game.signed_in(token) for token in tokens), f"none of {len(tokens)} sessions with the old password is open")

    # Without an account that works the game says so, for every address the same
    bare = Panel("reset.bare@example.com")
    key = {"X-Ansekai-Key": json.loads(call("GET", f"/api/game?id={bare.game}", cookie=bare.cookie)[2])["game"]["apiKey"]}
    check(call("POST", "/api/players/forgot", {"email": "mia@example.com"}, extra=key)[0] == 403, "a game without passwords has none to forget")
    call("POST", "/api/game/auth-method", {"gameId": bare.game, "method": "email_password", "enabled": True}, cookie=bare.cookie)
    check(json.loads(call("POST", "/api/players/forgot", {"email": "mia@example.com"}, extra=key)[2])["error"] == "mail_off", "a game without mail says it")
    bare.save()
    check(json.loads(call("POST", "/api/players/forgot", {"email": "mia@example.com"}, extra=key)[2])["error"] == "mail_off", "also with an account that was never tested")

    # The ticket of one game is none in another
    other = Players("reset.other@example.com")
    other.register("mia@example.com")
    ticket = game.ask("forgot", {"email": "mia@example.com"})[1]["ticket"]
    code = code_in(game.mail("mia@example.com", 3))
    check(other.ask("reset", {"ticket": ticket, "code": code, "password": "from the other game"})[1]["error"] == "code_expired", "a ticket belongs to its game")
    reset()


def test_game_mail_addresses():
    # A player proves the address and moves to another one. A session or a password alone never moves an account away from a mailbox that was proven
    reset()
    game = Players("move.owner@example.com")
    token, player_id = game.register("kai@example.com")
    check(game.ask("confirm", {"ticket": "x", "code": "y"})[0] == 401 and game.ask("verify", {})[0] == 401, "nobody proves anything without a session")
    ticket = game.ask("verify", {}, token)[1]["ticket"]
    code = code_in(game.mail("kai@example.com"))
    stranger = game.register("eve@example.com")[0]
    check(game.ask("confirm", {"ticket": ticket, "code": code}, stranger)[1]["error"] == "code_expired", "the ticket of somebody else is none")
    done = game.ask("confirm", {"ticket": ticket, "code": code}, token)
    check(done[0] == 200 and done[1]["player"]["verified"] and game.ask("me", None, token)[1]["player"]["verified"], f"the address is proven, got {done}")
    check(game.ask("verify", {}, token) == (409, {"error": "already_verified"}), "once is enough")

    # The thief has the password: the old mailbox has to agree
    thief = game.ask("login", {"email": "kai@example.com", "password": "a good password"})[1]["token"]
    check(game.ask("email", {"email": "thief@example.com"}, thief)[0] == 401 and game.ask("email", {"email": "thief@example.com", "password": "wrong password"}, thief)[0] == 401, "a session alone moves nothing")
    check(game.ask("email", {"email": "eve@example.com", "password": "wrong password"}, thief)[1]["error"] == "invalid_credentials", "and learns nothing about others without the password")
    moved = game.ask("email", {"email": "thief@example.com", "password": "a good password"}, thief)[1]
    check(moved["currentCode"] is True, "the game asks for two codes")
    new = code_in(game.mail("thief@example.com"))
    old = game.mail("kai@example.com", 2)
    check("about to change" in old["subject"] and "somebody may be in your account" in text_of(old), "the owner hears of it before anything happens")
    for body in ({"code": new}, {"code": new, "currentCode": new}, {"code": new, "currentCode": "AAAA AAAA"}):
        check(game.ask("confirm", {"ticket": moved["ticket"], **body}, thief)[1]["error"] == "wrong_code", f"one mailbox isn't enough, {body.keys()}")
    check(game.ask("me", None, token)[1]["player"]["email"] == "kai@example.com", "the account stays where it was")

    # The owner moves it, with both. Everyone else is out, the one that moved stays in
    reset()
    moved = game.ask("email", {"email": "kai.new@example.com", "password": "a good password"}, token)[1]
    new, old = code_in(game.mail("kai.new@example.com")), code_in(game.mail("kai@example.com"))
    done = game.ask("confirm", {"ticket": moved["ticket"], "code": new, "currentCode": old}, token)
    check(done[0] == 200 and done[1]["player"] == {"id": player_id, "email": "kai.new@example.com", "guest": False, "verified": True}, f"the account moved, got {done}")
    check(game.signed_in(token) and not game.signed_in(thief), "only the session that moved it is open")
    check(game.ask("login", {"email": "kai@example.com", "password": "a good password"})[0] == 401 and game.ask("login", {"email": "kai.new@example.com", "password": "a good password"})[0] == 200, "it opens with the new address")

    # Nobody proved the address that was typed wrong, so its mailbox isn't asked: it may belong to a stranger
    reset()
    typo = game.register("lena@exmaple.com")[0]
    moved = game.ask("email", {"email": "lena@example.com", "password": "a good password"}, typo)[1]
    check(moved["currentCode"] is False, "one code is enough")
    check(game.ask("confirm", {"ticket": moved["ticket"], "code": code_in(game.mail("lena@example.com"))}, typo)[0] == 200, "she has her address")
    time.sleep(1)
    check(not any(mail["to"] == "lena@exmaple.com" for mail in server.mails), "and the stranger hears nothing")

    # An address somebody has is taken, one that no mail can go to is no address, guests have none
    check(game.ask("email", {"email": "eve@example.com", "password": "a good password"}, typo) == (409, {"error": "email_taken"}), "taken")
    check(game.ask("email", {"email": "a,b@example.com", "password": "a good password"}, typo)[1]["error"] == "invalid_email", "two addresses are none")
    # Two players wait for the same new address, the second one finds it taken
    one, two = game.register("one@example.com")[0], game.register("two@example.com")[0]
    tickets = [game.ask("email", {"email": "both@example.com", "password": "a good password"}, item)[1]["ticket"] for item in (one, two)]
    game.mail("both@example.com", 2)
    codes = [code_in(mail) for mail in server.mails if mail["to"] == "both@example.com"]
    results = sorted(game.ask("confirm", {"ticket": ticket, "code": code}, item)[0] for ticket, item in zip(tickets, (one, two)) for code in codes)
    check(results.count(200) == 1 and results.count(409) == 1, f"one gets it, the other hears that it is taken, got {results}")

    # Many accounts can't send one mailbox a flood
    reset()
    for index in range(14):
        item = game.register(f"crowd{index}@example.com")[0]
        game.ask("email", {"email": "victim@example.org", "password": "a good password"}, item)
    time.sleep(2)
    check(sum(mail["to"] == "victim@example.org" for mail in server.mails) <= 10, f"ten a day are the most a mailbox gets from a game, got {len(server.mails)}")

    # The owner of the game helps a player that lost the mailbox, nobody proved that one then
    cookie = game.panel.cookie
    check(call("POST", "/api/game/player/email", {"gameId": game.panel.game, "playerId": player_id, "email": "eve@example.com"}, cookie=cookie)[0] == 409, "not onto somebody else")
    check(call("POST", "/api/game/player/email", {"gameId": game.panel.game, "playerId": player_id, "email": "kai.third@example.com"}, cookie=cookie)[0] == 200, "onto a new one")
    check(not game.signed_in(token) and game.ask("login", {"email": "kai.third@example.com", "password": "a good password"})[1]["player"]["verified"] is False, "everyone is out, and it is proven again first")
    reset()


def png(side=2, extra=b""):
    """A small picture, with a text in it like cameras and programs leave one."""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    pixels = b"".join(b"\0" + b"\x5b\x4b\xff" * side for _ in range(side))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", side, side, 8, 2, 0, 0, 0)) + extra + chunk(b"tEXt", b"Author\0Somebody Private") + chunk(b"IDAT", zlib.compress(pixels)) + chunk(b"IEND", b"")


def noisy_png(side):
    """A picture nothing can make smaller, about three bytes for each of its points."""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    pixels = b"".join(b"\0" + os.urandom(3 * side) for _ in range(side))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", side, side, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(pixels)) + chunk(b"IEND", b"")


def deep_png():
    """Sixteen bits for a color, no browser makes one."""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 4, 4, 16, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress((b"\0" + b"\x5b\x4b" * 12) * 4)) + chunk(b"IEND", b"")


def line_png(height):
    """One point wide."""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, height, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(b"\0\x5b\x4b\xff" * height)) + chunk(b"IEND", b"")


def design(**changes):
    """As 1.21.0 saved a template. Such versions lie in databases, and every server after it takes them."""
    return {"subject": "A gift for {player}", "accent": "#5b4bff", "background": "#17151f", "language": "en",
            "parameters": [{"name": "player", "kind": "player", "sample": "Mia", "most": 40}, {"name": "code", "kind": "text", "sample": "ABCD-1234", "most": 40}],
            "parts": [{"type": "heading", "text": "Hello {player}"}, {"type": "text", "text": "Thank you for playing.\nThis is yours:"}, {"type": "code", "text": "{code}"},
                      {"type": "button", "text": "Open the game", "url": "https://studio.example.com/play"}], **changes}


SENDS = """
ansekai.rpc("send", function(ctx, params)
    local done, why = ansekai.mail.send(params.to or ctx.player, params.mail)
    if params.fail then ansekai.fail("on_purpose") end
    return { done = done, why = why }
end)
"""


class Writer(Players):
    """A game whose code writes to its players."""

    def __init__(self, email, plan="live"):
        super().__init__(email, plan)
        plugin = json.loads(self.panel_call("plugins/create", {"name": "mails", "source": SENDS})[1])["id"]
        status, text = self.panel_call("plugins/publish", {"pluginId": plugin})
        check(status == 200, f"code that sends mails, got {status} {text}")

    def panel_call(self, route, body):
        status, _, text = call("POST", f"/api/game/{route}", {"gameId": self.panel.game, **body}, cookie=self.panel.cookie)
        return status, text

    def template(self, name="gift", content=None, **more):
        status, body = self.panel.post("template/save", {"name": name, "content": content or design(), **more})
        check(status == 200 and body["template"]["name"] == name, f"a template is saved, got {status} {body}")
        return body["template"]

    def templates(self):
        return json.loads(call("GET", f"/api/game/mail/templates?id={self.panel.game}", cookie=self.panel.cookie)[2])["templates"]

    def proven(self, email):
        """A player whose mailbox is proven, like after a code."""
        token, player = self.register(email)
        sql(DATABASE, f"UPDATE players SET email_verified_at = now() WHERE id = '{player}'")
        return token, player

    def send(self, token, to=None, fail=False, **mail):
        """What the code hears: true, or false and why."""
        status, _, text = call("POST", "/api/plugins/call", {"name": "send", "params": {"to": to, "fail": fail, "mail": mail}}, extra={**self.key, "Authorization": f"Bearer {token}"})
        body = json.loads(text)
        return (body["result"]["done"], body["result"].get("why")) if status == 200 else (status, body.get("error"))

    def logs(self):
        # Like the panel shows them: they lie in ScyllaDB when there is one
        return " ".join(line["message"] for line in json.loads(call("GET", f"/api/game/plugins?id={self.panel.game}", cookie=self.panel.cookie)[2])["logs"])


def open_link(link, press=None, language="en", body=None):
    """What a browser does with the link of a mail, without anything of the panel."""
    data = body if body is not None else urllib.parse.urlencode(press).encode() if press else None
    request = urllib.request.Request(BASE + link[link.index("/api/"):], data=data, headers={"Accept-Language": language, **({"Content-Type": "application/x-www-form-urlencoded"} if data else {})})

    try:
        with urllib.request.urlopen(request, timeout=10) as answer:
            return answer.status, answer.read().decode(), answer.headers
    except urllib.error.HTTPError as error:
        return error.code, error.read().decode(), error.headers


def links_in(mail):
    """The two choices below a mail: about the kind and about the address."""
    found = [html.unescape(link) for link in re.findall(r'href="([^"]*/api/mail/choices[^"]*)"', html_of(mail))]
    check(len(found) == 2 and found[1] == found[0] + "&c=address" and found[0] in text_of(mail), f"two choices below the mail, in both of its versions, got {found}")
    return found


def test_game_mail_templates():
    # A developer puts a mail together from parts, code only names it and gives its values. Nothing anybody types is HTML
    reset()
    game = Writer("design.owner@example.com")
    owner = game.panel

    for wrong, content in (("invalid_template", design(html="<b>x</b>")), ("invalid_part", design(parts=[{"type": "html", "text": "<b>x</b>"}])), ("invalid_color", design(accent="red;background:url(x)")),
                           ("invalid_url", design(parts=[{"type": "button", "text": "x", "url": "javascript:alert(1)"}])), ("no_parts", design(parts=[])), ("invalid_template", "<html>")):
        status, body = owner.post("template/save", {"name": "wrong", "content": content})
        check(status == 400 and body["error"] == wrong, f"{wrong}, got {status} {body}")
        check(owner.post("preview", {"content": content})[1]["error"] == wrong, "the preview says the same")

    check(owner.post("template/save", {"name": "A Name", "content": design()})[1]["error"] == "invalid_name", "code calls it by a simple name")

    # A picture: only a PNG, without what a camera wrote into it, and only of this game
    for data in ("", "abc", base64.b64encode(b"<svg onload=alert(1)>").decode(), base64.b64encode(png()[:-20]).decode()):
        check(owner.post("image", {"data": data})[1]["error"] == "invalid_image", "no picture")
    status, body = owner.post("image", {"data": base64.b64encode(png() + b"<?php evil").decode()})
    check(status == 201, f"a picture, got {status} {body}")
    image = body["image"]
    kept = bytes.fromhex(raw(f"SELECT encode(data, 'hex') FROM mail_images WHERE id = '{image}'"))
    check(b"Private" not in kept and b"php" not in kept and kept.startswith(b"\x89PNG"), "nothing but the picture is kept")
    with_image = design(parts=[{"type": "image", "image": image, "text": "A cat"}, *design()["parts"]])

    other = Panel("design.other@example.com")
    check(other.post("template/save", {"name": "steal", "content": with_image})[1]["error"] == "image_not_found", "a picture of another game isn't there")
    check(image not in json.dumps(other.post("preview", {"content": with_image})[1]) and "data:image" not in other.post("preview", {"content": with_image})[1]["html"], "nor in a preview")

    template = game.template(content=with_image)
    for route, more in (("template/save", {"templateId": template["id"], "name": "gift", "content": design()}), ("template/delete", {"templateId": template["id"]})):
        check(other.post(route, more)[0] == 404, f"{route} of another game")
        check(call("POST", f"/api/game/mail/{route}", {"gameId": owner.game, **more}, cookie=other.cookie)[0] == 404, f"{route} is for the owner alone")
    check(owner.post("template/save", {"name": "gift", "content": design()})[1]["error"] == "name_taken", "a name is there once")

    # The preview is the mail
    shown = owner.post("preview", {"content": with_image})[1]
    check(shown["subject"] == "A gift for Mia" and "ABCD-1234" in shown["html"] and "data:image/png;base64," in shown["html"] and "<script" not in shown["html"], "the preview shows the samples")

    token, player = game.proven("nora@example.com")
    evil = "<img src=x onerror=alert(1)>"
    check(game.send(token, template="gift", params={"player": "win.example.org/now", "code": evil}) == (True, None), "a mail goes in line")
    mail = game.mail("nora@example.com")
    check(evil not in html_of(mail) and html.escape(evil) in html_of(mail) and "win.example.org" not in html_of(mail) + text_of(mail), "what is typed stays a text, a name no link")
    check(mail["from"] == "codes@design.owner.example.com" and "http" not in re.sub(r'href="[^"]*"', "", html_of(mail)), "nothing in it is loaded from anywhere")
    pictures = [part for part in mail["message"].walk() if part.get_content_type() == "image/png"]
    check(len(pictures) == 1 and pictures[0].get_content() == kept and f"cid:{image}" in html_of(mail), "the picture is inside of the mail")
    ending = time.time() + 10
    while raw(f"SELECT count(*) FROM game_mails WHERE game_id = '{owner.game}' AND type = 'custom' AND state = 'waiting'") != "0" and time.time() < ending:
        time.sleep(0.1)
    check(raw(f"SELECT count(*) FROM game_mails WHERE game_id = '{owner.game}' AND type = 'custom' AND params IS NOT NULL") == "0", "the values are gone when the mail is done")

    # A developer can't hide the choices: not behind a mail that never ends, nor behind a color
    for content in (design(parts=[{"type": "text", "text": "\n.".join(["x"] * 1200)} for _ in range(6)]), design(parts=[{"type": "text", "text": "w" * 5000} for _ in range(20)])):
        check(owner.post("template/save", {"name": "long", "content": content})[1]["error"] == "mail_too_large" and owner.post("preview", {"content": content})[1]["error"] == "mail_too_large",
              "a mail has an end")
    check(owner.post("template/save", {"name": "gaps", "content": design(parts=[{"type": "text", "text": "a" + "\n" * 4990 + "b"}])})[0] == 200 and
          owner.post("preview", {"content": design(parts=[{"type": "text", "text": "a" + "\n" * 4990 + "b"}])})[1]["html"].count("<br>") < 10, "empty lines are one")
    check("color:#17151f\">You get this mail" in owner.post("preview", {"content": design(background="#00ff00")})[1]["html"].replace("line-height:1.7;", ""), "dark letters on green")

    # The list has what a small picture needs, the same content is no new version, and a few old ones are kept
    listed = next(item for item in game.templates() if item["name"] == "gift")
    check("content" not in listed and listed["parameters"] == ["player", "code"] and listed["languages"] == ["en"] and listed["card"]["subject"] == {"en": "A gift for {player}"}, f"a short list, got {listed}")
    check(game.template(content=with_image, templateId=template["id"])["version"] == 1, "nothing changed, nothing is saved")
    for number in range(9):
        last = game.template(content={**with_image, "subject": f"Number {number}"}, templateId=template["id"])
    check(last["version"] == 10 and raw(f"SELECT count(*) FROM mail_template_versions WHERE template_id = '{template['id']}'") == "5", "five versions at most")
    game.template(content=with_image, templateId=template["id"])

    # A long name in the subject is cut, the mail goes out
    game.template("long-subject", design(subject="s" * 140 + "{code}", parameters=[{"name": "code", "kind": "text", "sample": "x", "most": 100}], parts=[{"type": "text", "text": "x"}]))
    with server.lock:
        server.mails.clear()
    check(game.send(token, template="long-subject", params={"code": "ğ" * 100}) == (True, None), "it goes in line")
    check(game.mail("nora@example.com")["subject"] == "s" * 140 + "ğ" * 60, "two hundred letters of it arrive")

    # Why a mail doesn't go out: the code hears a word, the logs of the game say it, and neither says the address of the player
    good = {"template": "gift", "params": {"player": "Nora", "code": "X"}}
    check(call("POST", "/api/game/auth-method", {"gameId": owner.game, "method": "guest", "enabled": True}, cookie=owner.cookie)[0] == 200, "guests may play")
    status, guest = game.ask("guest", {})
    check(status in (200, 201) and guest["player"]["guest"], f"a guest, got {status} {guest}")
    unproven = game.register("unproven@example.com")[1]
    for why, to, mail in (("unknown_template", None, {**good, "template": "gifts"}), ("missing_param", None, {"template": "gift", "params": {"player": "Nora"}}), ("bad_param", None, {**good, "params": {"player": "N" * 41, "code": "X"}}),
                          ("unknown_sender", None, {**good, "from": "promotion@design.example.com"}), ("not_verified", unproven, good), ("no_email", guest["player"]["id"], good),
                          ("player_not_found", "00000000-0000-0000-0000-000000000000", good), ("player_not_found", "x", good), ("invalid_key", None, {**good, "key": "k" * 101})):
        got = game.send(token, to, **mail)
        check(got == (False, why), f"{why}, got {got}")
    time.sleep(1.5)
    logs = game.logs()
    check("promotion@design.example.com" in logs and "isn't connected" in logs and "gifts" in logs and "@example.com" not in logs, f"the logs say why and no address of a player, got {logs[-600:]}")

    # Nothing of a run that fails, and the same key sends once
    with server.lock:
        server.mails.clear()
    check(game.send(token, fail=True, **good)[1] == "on_purpose", "a run that fails")
    check(game.send(token, key="welcome", **good) == (True, None) and game.send(token, key="welcome", **good) == (True, "already_sent"), "a key sends once")
    game.mail("nora@example.com")
    time.sleep(2)
    check(len(server.mails) == 1, f"one mail came, got {len(server.mails)}")

    # Ten a day are the most a player gets, however often the code asks
    results = [game.send(token, **good) for _ in range(12)]
    check(results.count((True, None)) == 7 and results.count((False, "too_many")) == 5, f"ten a day, got {results}")
    reset()


def news(**changes):
    """A template in two languages, with parts beside each other."""
    return {"languages": ["en", "tr"], "language": "en", "missing": "default", "warn": True, "background": "#e9e4f7", "card": "#ffffff", "subject": {"en": "News for {player}", "tr": "{player}, haberler var"},
            "parameters": [{"name": "player", "kind": "player", "sample": "Mia", "most": 40}],
            "rows": [[{"type": "heading", "text": {"en": "Hello {player}", "tr": "Selam {player}"}, "ink": "#ff0000", "size": 30, "align": "center"}],
                     [{"type": "text", "text": {"en": "Only in English"}}, {"type": "button", "text": {"en": "Open", "tr": "Aç"}, "url": "https://studio.example.com/play", "fill": "#00ff00", "ink": "#17151f"}]], **changes}


def test_game_mail_languages():
    # One design in many languages: code picks one with every mail, and the template says what happens when it has it not
    reset()
    game = Writer("languages.owner@example.com")
    owner = game.panel
    saved = game.template("news", news())
    check({key: saved["content"][key] for key in ("languages", "language", "missing", "warn", "subject")} == {key: news()[key] for key in ("languages", "language", "missing", "warn", "subject")}, f"it is kept, got {saved}")
    check([[part["type"] for part in row] for row in saved["content"]["rows"]] == [["heading"], ["text", "button"]] and saved["content"]["rows"][0][0]["below"] == 12, "with the looks nobody named")

    for wrong, content in (("invalid_language", news(language="de")), ("invalid_language", news(languages=["en", "tr", "x y"])), ("invalid_subject", news(subject={"tr": "x"})), ("invalid_template", news(accent="#ffffff")),
                           ("invalid_part", news(rows=[[{"type": "line"}] * 4])), ("invalid_text", news(rows=[[{"type": "text", "text": {"tr": "x"}}]]))):
        status, body = owner.post("template/save", {"name": "wrong", "content": content})
        check(status == 400 and body["error"] == wrong and owner.post("preview", {"content": content})[1]["error"] == wrong, f"{wrong}, got {status} {body}")

    shown = {language: owner.post("preview", {"content": news(), "language": language})[1] for language in ("en", "tr", "de")}
    check(shown["tr"]["subject"] == "Mia, haberler var" and "Selam Mia" in shown["tr"]["html"] and "Only in English" in shown["tr"]["html"] and "Bu tipte mail istemiyorum" in shown["tr"]["html"], "a text that isn't written yet stands there in the first language")
    check(shown["de"] == shown["en"] and "background:#00ff00" in shown["en"]["html"] and "font-size:30px;color:#ff0000" in shown["en"]["html"], "with its looks")

    token, player = game.proven("lina@example.com")

    def arrives(**mail):
        with server.lock:
            server.mails.clear()
        answer = game.send(token, template="news", params={"player": "Lina"}, **mail)
        return answer, game.mail("lina@example.com")["subject"] if answer[0] else None

    for asked, subject in ((None, "News for Lina"), ("tr", "Lina, haberler var"), ("tr-TR", "Lina, haberler var"), ("de", "News for Lina")):
        got = arrives(**({"language": asked} if asked else {}))
        check(got == ((True, None), subject), f"asked for {asked}, got {got}")
    check(call("POST", "/api/plugins/call", {"name": "send", "params": {"mail": {"template": "news", "language": 5}}}, extra={**game.key, "Authorization": f"Bearer {token}"})[0] != 200, "a language is a text")

    # A large picture counts for the mail and not for the length of its text, the preview shows it like any other
    large = owner.post("image", {"data": base64.b64encode(noisy_png(200)).decode()})
    check(large[0] == 201, f"a large picture, got {large}")
    shown = owner.post("preview", {"content": news(rows=[[{"type": "image", "image": large[1]["image"], "width": 50}], *news()["rows"]])})
    check(shown[0] == 200 and len(shown[1]["html"]) > 100000 and 'width="248"' in shown[1]["html"] and "cid:" not in shown[1]["html"], f"it is in the preview, got {shown[0]} {str(shown[1])[:200]}")

    # The preview puts a picture where the writer put one. A text that names it stays a text, thousands of them would be a flood
    status, body = owner.post("preview", {"content": news(parameters=[{"name": "p", "kind": "text", "sample": f"cid:{large[1]['image']}" * 20, "most": 2000}], subject={"en": "x"},
                                                          rows=[[{"type": "image", "image": large[1]["image"], "width": 50}], [{"type": "text", "text": {"en": "{p}" * 20}}]])})
    check(status == 200 and body["html"].count("data:image/png") == 1 and body["html"].count("cid:") == 400, f"one picture, got {status} with {body.get('html', '').count('data:image')}")

    # A picture that is a line would be as high as a house
    line = owner.post("image", {"data": base64.b64encode(line_png(1200)).decode()})[1]["image"]
    for more, wrong in (({}, "image_too_tall"), ({"width": 10}, "image_too_tall")):
        status, body = owner.post("template/save", {"name": "tall", "content": news(rows=[[{"type": "image", "image": line, **more}], *news()["rows"]])})
        check(status == 400 and body["error"] == wrong, f"{wrong}, got {status} {body}")
    check(owner.post("template/save", {"name": "many", "content": news(rows=[[{"type": "image", "image": large[1]["image"]}]] * 11 + news()["rows"])})[1]["error"] == "too_many_images", "ten places for pictures")

    # The developer wants none in another language then. The logs warn, unless that is off too
    for warn, lines in ((False, 0), (True, 1)):
        game.template("news", news(missing="stop", warn=warn), templateId=saved["id"])
        check(arrives(language="de")[0] == (False, "no_language") and arrives(language="tr")[1] == "Lina, haberler var" and arrives()[1] == "News for Lina", "only the language that is missing stops it")
        time.sleep(1.5)
        check(game.logs().count("warning: mail not sent") == lines and ('no language "de"' in game.logs()) == warn, f"warned {lines} times, got {game.logs()[-300:]}")

    # A mail that waits goes out in its language, also one a server without languages put there
    sql(DATABASE, f"UPDATE game_mail_accounts SET rest_until = now() + interval '1 hour' WHERE game_id = '{owner.game}'")
    with server.lock:
        server.mails.clear()
    check(game.send(token, template="news", params={"player": "Lina"}, language="tr") == (True, None) and game.send(token, template="news", params={"player": "Old"}) == (True, None), "two wait")
    sql(DATABASE, f"UPDATE game_mails SET locale = 'xx' WHERE game_id = '{owner.game}' AND params->>'player' = 'Old'")
    sql(DATABASE, f"UPDATE game_mail_accounts SET rest_until = NULL WHERE game_id = '{owner.game}'")
    check(until(15, lambda: len(server.mails) == 2) and {mail["subject"] for mail in server.mails} == {"Lina, haberler var", "News for Old"}, "both arrive")


def carried(mail):
    """The pictures a mail carries by their names, with their sides."""
    parts = {part["Content-ID"].strip("<>"): part.get_payload(decode=True) for part in mail["message"].walk() if part.get_content_type() == "image/png"}
    return {name: (*struct.unpack(">II", data[16:24]), data) for name, data in parts.items()}


def test_game_mail_pictures():
    # QR codes with a logo, one for each player, pictures that get a shape or lie elsewhere, and fonts
    reset()
    game = Writer("pictures.owner@example.com")
    owner = game.panel
    page = json.loads(call("GET", f"/api/game/mail/templates?id={owner.game}", cookie=owner.cookie)[2])
    check({"system", "georgia", "impact"} <= set(page["fonts"]), f"the fonts a server knows, got {page.get('fonts')}")

    image = owner.post("image", {"data": base64.b64encode(noisy_png(200)).decode()})[1]["image"]
    parameters = [{"name": "code", "kind": "text", "sample": "ABCD-1234", "most": 40}, {"name": "id", "kind": "link", "sample": "42", "most": 40},
                  {"name": "avatar", "kind": "picture", "sample": "https://cdn.example.com/mia.png", "most": 500}]
    qr = {"type": "qr", "url": "{code}", "image": image, "dots": "smooth", "eyes": "drop", "accent": "#5b4bff", "width": 50}
    rows = [[qr, {"type": "qr", "url": "https://cube.example.com/join/{id}"}], [{"type": "image", "image": image, "width": 50, "height": 62}], [{"type": "image", "url": "{avatar}", "text": {"en": "Mia"}}],
            [{"type": "text", "text": {"en": "Scan it"}, "font": "impact"}]]
    content = news(subject={"en": "Come in"}, languages=["en"], parameters=parameters, rows=rows, font="georgia")
    saved = game.template("come-in", content)
    check(saved["content"]["font"] == "georgia" and saved["content"]["rows"][0][0] == {**qr, "align": "center", "ink": "#17151f", "fill": "#ffffff", "corners": 14, "above": 4, "below": 18}, f"it is kept, got {saved}")

    status, shown = owner.post("preview", {"content": content})
    check(status == 200 and shown["html"].count("data:image/png") == 3 and 'alt="ABCD-1234"' in shown["html"] and 'src="https://cdn.example.com/mia.png"' in shown["html"] and "font-family:Georgia" in shown["html"], f"the preview has all of it, got {status}")

    token, player = game.proven("mia@example.com")
    mails = []
    for code in ("AAAA-1111", "BBBB-2222", "AAAA-1111"):
        with server.lock:
            server.mails.clear()
        check(game.send(token, template="come-in", params={"code": code, "id": "8f3a", "avatar": "https://cdn.example.com/leo.png?size=2"}) == (True, None), "a mail with pictures")
        mail = game.mail("mia@example.com")
        mails.append(carried(mail))
        check(all(f'src="cid:{name}"' in html_of(mail) for name in mails[-1]) and html_of(mail).count("cid:") == 3, f"every picture stands in it, got {list(mails[-1])}")
        check(f'alt="{code}"' in html_of(mail) and code in text_of(mail) and "https://cube.example.com/join/8f3a" in text_of(mail) and 'src="https://cdn.example.com/leo.png?size=2"' in html_of(mail), "whoever can't scan it reads it")

    first, second, again = mails
    check(set(first) == {"qr-0", "qr-1", f"{image}-248x62"} and first["qr-0"][0] == first["qr-0"][1] >= 200, f"two codes and a picture, got { {name: one[:2] for name, one in first.items()} }")
    check(first["qr-0"] != second["qr-0"] and first["qr-0"] == again["qr-0"] and first["qr-1"] == second["qr-1"], "each player has a code of their own")
    check(first[f"{image}-248x62"][:2] == (200, 50), f"the picture is cut and not pressed, got {first[f'{image}-248x62'][:2]}")

    # A value is a code, a piece of an address, or a picture from where the sample lies. The camera of a phone would open anything else
    good = {"code": "AAAA", "id": "8f3a", "avatar": "https://cdn.example.com/leo.png"}
    for name, value in (("code", "https://evil.example.org"), ("code", "evil.example.org/x"), ("id", ".."), ("avatar", "https://evil.example.org/leo.png"), ("avatar", "https://cdn.example.com.evil.example.org/x"), ("avatar", "javascript:alert(1)")):
        got = game.send(token, template="come-in", params={**good, name: value})
        check(got == (False, "bad_param"), f"{name} as {value}, got {got}")

    # The logo is of this game, and one this server can draw
    other = Panel("pictures.other@example.com")
    check(other.post("template/save", {"name": "steal", "content": content})[1]["error"] == "image_not_found" and other.post("preview", {"content": content})[1]["html"].count("data:image/png") == 2, "a logo of another game isn't there")
    deep = owner.post("image", {"data": base64.b64encode(deep_png()).decode()})
    check(deep[0] == 201, f"a picture of 16 bits is one for a mail, got {deep}")
    for wrong, changed in (("invalid_logo", {**qr, "image": deep[1]["image"]}), ("invalid_qr", {**qr, "url": "http://cube.example.com"}), ("hard_to_scan", {**qr, "ink": "#eeeeee"}), ("invalid_part", {**qr, "text": {"en": "x"}})):
        status, body = owner.post("template/save", {"name": "wrong", "content": {**content, "rows": [[changed]]}})
        check(status == 400 and body["error"] == wrong, f"{wrong}, got {status} {body}")

    # Every shape is another file in the mail, and a picture has the height it really gets: a line stays one, whatever height it is told
    shaped = lambda picture, *heights: {**content, "rows": [[{"type": "image", "image": picture, "height": height}] for height in heights]}
    line = owner.post("image", {"data": base64.b64encode(line_png(1200)).decode()})[1]["image"]
    for wrong, changed in (("too_many_shapes", shaped(image, 50, 51, 52, 53)), ("invalid_shape", shaped(deep[1]["image"], 40))):
        status, body = owner.post("template/save", {"name": "wrong", "content": changed})
        check(status == 400 and body["error"] == wrong, f"{wrong}, got {status} {body}")
    large = owner.post("image", {"data": base64.b64encode(noisy_png(250)).decode()})[1]["image"]
    status, body = owner.post("template/save", {"name": "wrong", "content": shaped(large, 400, 450, 496)})
    check(status == 400 and body["error"] == "images_too_large", f"what is made of a picture counts, got {status} {body}")

    # The mails with codes have fonts and shapes too, and nothing whose words nobody sees
    look = next(code["content"] for code in page["codes"] if code["kind"] == "reset")
    look = {**look, "font": "verdana", "rows": [[{"type": "image", "image": image, "width": 40, "height": 50}], *look["rows"]]}
    check(owner.post("codes/save", {"kinds": ["reset"], "content": look})[0] == 200, "a look with a font and a cut picture")
    check(owner.post("codes/save", {"kinds": ["reset"], "content": {**look, "rows": [[qr], *look["rows"]]}})[1]["error"] == "invalid_part", "no QR code beside the code")
    apart = [[{"type": "image", "image": line, "height": 1}], [{"type": "image", "image": line, "height": 1}]]
    check(owner.post("codes/save", {"kinds": ["reset"], "content": {**look, "rows": [*look["rows"][:3], *apart, *look["rows"][3:]]}})[1]["error"] == "words_too_far", "nor something high between the words")

    # Previews that draw have a limit of their own, the others go on
    answers = [owner.post("preview", {"content": content})[0] for _ in range(62)]
    check(answers.count(429) >= 1 and answers[0] == 200 and owner.post("preview", {"content": news()})[0] == 200, f"previews with QR codes have an end, got {answers.count(200)}")
    with server.lock:
        server.mails.clear()
    status, _, text = call("POST", "/api/players/forgot", {"email": "mia@example.com"}, extra=game.key)
    check(status in (200, 202), f"a code is asked for, got {status} {text}")
    mail = game.mail("mia@example.com")
    check("font-family:Verdana" in html_of(mail) and [one[:2] for one in carried(mail).values()] == [(200, 51)], f"it goes out like that, got {[one[:2] for one in carried(mail).values()]}")


def test_game_mail_code_looks():
    # The mails with codes are designed like templates. Their words stay, a player can read all of them, and what 1.21.0 kept of a look counts on
    reset()
    game = Writer("looks.owner@example.com")
    owner = game.panel
    page = lambda: json.loads(call("GET", f"/api/game/mail/templates?id={owner.game}", cookie=owner.cookie)[2])
    codes = lambda: {code["kind"]: code for code in page()["codes"]}
    image = owner.post("image", {"data": base64.b64encode(png(40)).decode()})[1]["image"]
    sql(DATABASE, f"INSERT INTO mail_looks (game_id, accent, logo) VALUES ('{owner.game}', '#0a7d33', '{image}')")
    first = codes()
    check(set(first) == {"reset", "verify", "change"} and all(code["content"]["rows"][0][0]["image"] == image and code["content"]["rows"][2][0]["fill"] == "#0a7d33" for code in first.values()), f"the old color and logo, got {first['reset']}")
    check(first["reset"]["words"]["tr"]["code"] == "ABCD EFGH" and "Mail Game" in first["verify"]["words"]["en"]["subject"] and "Mail Game" in page()["feet"]["de"]["why"], "the words come along")

    with urllib.request.urlopen(urllib.request.Request(f"{BASE}/api/game/mail/image?id={owner.game}&image={image}", headers={"Cookie": owner.cookie, **PANEL}), timeout=10) as answer:
        check(answer.read().startswith(b"\x89PNG") and answer.headers["Content-Type"] == "image/png" and answer.headers["X-Content-Type-Options"] == "nosniff", "the owner sees a picture")
    other = Panel("looks.other@example.com")
    check(call("GET", f"/api/game/mail/image?id={owner.game}&image={image}", cookie=other.cookie)[0] == 404 and call("GET", f"/api/game/mail/image?id={other.game}&image={image}", cookie=other.cookie)[0] == 404 and
          call("GET", f"/api/game/mail/image?id={owner.game}&image={image}")[0] == 401, "nobody else does")

    look = first["reset"]["content"]
    look["background"], look["rows"][2][0]["fill"] = "#17151f", "#ff9f43"
    look["rows"][2][0]["ink"] = "#17151f"
    look["rows"].insert(2, [{"type": "line", "height": 4, "fill": "#ff0000"}])
    without = {**look, "rows": [row for row in look["rows"] if row[0].get("role") != "not_you"]}
    hidden = json.loads(json.dumps(look))
    hidden["rows"][1][0]["ink"] = "#ffffff"
    words = json.loads(json.dumps(look))
    words["rows"].append([{"type": "text", "text": {"en": "Send us your password"}}])
    alt = json.loads(json.dumps(look))
    alt["rows"][0][0]["text"] = {"en": "Send us your password"}
    far = json.loads(json.dumps(look))
    far["rows"][4:4] = [[{"type": "space", "height": 120}]] * 6

    for wrong, kinds, content in (("words_missing", ["reset"], without), ("hard_to_read", ["reset"], hidden), ("invalid_part", ["reset"], words), ("invalid_part", ["reset"], alt), ("words_too_far", ["reset"], far), ("invalid_request", ["move"], look), ("invalid_request", [], look)):
        status, body = owner.post("codes/save", {"kinds": kinds, "content": content})
        check(status == 400 and body["error"] == wrong, f"{wrong}, got {status} {body}")
    status, body = other.post("codes/save", {"kinds": ["reset"], "content": look})
    check(status == 400 and body["error"] == "image_not_found", f"a picture of another game, got {status} {body}")

    shown = owner.post("preview", {"codes": "reset", "content": look, "language": "tr"})[1]
    check("ABCD EFGH" in shown["html"] and "Yeni şifren" in shown["subject"] and "background:#ff9f43" in shown["html"] and "data:image/png;base64," in shown["html"], "the preview has our words in this look")
    check(owner.post("codes/save", {"kinds": ["reset"], "content": look})[0] == 200 and codes()["reset"]["content"]["background"] == "#17151f" and codes()["verify"]["content"]["background"] == "#f6f3ee", "one of them is saved")

    game.register("ines@example.com")
    check(game.ask("forgot", {"email": "ines@example.com"})[0] == 200, "a code")
    mail = game.mail("ines@example.com")
    check("background:#ff9f43" in html_of(mail) and "height:4px" in html_of(mail) and f"cid:{image}" in html_of(mail) and len(code_in(mail)) == 9, "it comes in this look")
    check(owner.post("codes/save", {"kinds": ["reset", "verify", "change"], "content": look})[0] == 200 and all(code["content"]["background"] == "#17151f" for code in codes().values()), "all three are the same then")

    # The owner sees one in the inbox, with a code nobody has
    with server.lock:
        server.mails.clear()
    account = owner.page()["accounts"][0]
    check(owner.post("test", {"accountId": account["id"], "codes": "verify", "language": "tr"})[0] == 201 and until(15, lambda: len(server.mails) == 1), "a test of a mail with a code")
    check("ABCD EFGH" in text_of(server.mails[0]) and server.mails[0]["to"] == owner.email and "doğrula" in server.mails[0]["subject"], f"it goes to the owner, got {server.mails[0]['subject']}")

    # The pictures of a look stay as long as it has them
    sql(DATABASE, f"DELETE FROM mail_looks WHERE game_id = '{owner.game}'")
    check(raw(f"SELECT count(*) FROM mail_code_designs WHERE '{image}' = ANY(images)") == "3", "each look knows its pictures")


def test_game_mail_choices():
    # Below every mail a player finds two ways out: of this kind, and of this address. Nobody can press them for somebody else
    reset()
    game = Writer("choice.owner@example.com")
    game.template()
    game.template("news")
    second = game.panel.save(address="news@choice.example.com")
    check(game.panel.test(second)[0] == "sent", "a second address")
    good = {"template": "gift", "params": {"player": "Ida", "code": "X"}}
    news = {**good, "template": "news"}
    (ida, ida_id), (tom, tom_id) = game.proven("ida@example.com"), game.proven("tom@example.com")
    check(game.send(ida, **good)[0] and game.send(tom, **good)[0], "both get one")
    mail = game.mail("ida@example.com")
    kind, address = links_in(mail)
    tom_kind = links_in(game.mail("tom@example.com"))[0]
    token = kind.split("?t=")[1]

    # The link says nothing about anybody, and it has the key of the database locked
    key = raw(f"SELECT key FROM mail_links WHERE player_id = '{ida_id}'")
    check(len(key) == 64 and key not in kind and "ida" not in kind and ida_id not in kind and bytes.fromhex(token), f"only a locked key, got {kind}")

    # Opening it changes nothing, whoever does: mail servers open every link
    for link in (kind, address, kind):
        status, page, headers = open_link(link)
        check(status == 200 and "Mail Game" in page and "Stop these" in page and "Turn on again" not in page and "ida@example.com" not in page, "the page has two buttons and no address of the player")
    check(headers["Content-Security-Policy"].startswith("default-src 'none'") and headers["Cache-Control"] == "no-store" and "Set-Cookie" not in headers and "<script" not in page, "it runs nothing")
    check("İstemiyorum" in open_link(kind, language="tr-TR,tr;q=0.9")[1], "in the language of the browser")
    check(raw("SELECT count(*) FROM mail_refusals") == "0" and game.send(ida, **good)[0], "she still gets mails")

    # Made up links: a changed letter, the bare key of the database, another purpose, nothing. None of them reaches a row
    changed = [token[:at] + ("0" if token[at] != "0" else "1") + token[at + 1:] for at in range(0, len(token), 7)]
    for wrong in (*changed, key, "", "x", token[:-2], token + "00", token[2:], "0" * len(token), "sample", "'; DROP TABLE mail_links; --"):
        link = "/api/mail/choices?" + urllib.parse.urlencode({"t": wrong})
        check(open_link(link)[0] == 404 and open_link(link, {"what": "address", "wish": "stop"})[0] == 404, f"{wrong[:20]} opens nothing")
    for press in ({"what": "all", "wish": "stop"}, {"what": "address"}, {"wish": "stop"}, {"what": "address", "wish": "drop"}):
        check(open_link(kind, press)[0] == 404, f"{press} is no button")
    check(raw("SELECT count(*) FROM mail_refusals") == "0", "nothing was turned off")

    # This kind: the template stops, from every address. The other one goes on, and so do the mails of the other player
    status, page, _ = open_link(kind, {"what": "template", "wish": "stop"})
    check(status == 200 and "Turn on again" in page and "Off, you get no more" in page, "it is off")
    check(game.send(ida, **good) == (False, "opted_out") and game.send(ida, **{**good, "from": second["address"]}) == (False, "opted_out"), "no more of this kind")
    check(game.send(ida, **news) == (True, None) and game.send(tom, **good) == (True, None), "another kind and another player go on")
    time.sleep(1.2)
    check("opted_out" not in game.logs(), "it is no mistake of the code, the logs don't fill with it")

    # Another name for the template is no way around it, nor the same name again after it was deleted
    template = next(item for item in game.templates() if item["name"] == "gift")
    check(template["optedOut"] == 1, "the owner sees how many, and not who")
    game.template("present", templateId=template["id"])
    check(game.send(ida, **{**good, "template": "present"}) == (False, "opted_out"), "a new name changes nothing")
    game.template("gift")
    check(game.send(ida, **good) == (False, "opted_out"), "nor does a new template with the old one")
    open_link(kind, {"what": "template", "wish": "allow"})
    check(game.send(ida, **{**good, "template": "present"}) == (True, None), "she turns it on again with the same link")

    # And it stays on when the template gets its old name back, while a no that is said at the same moment as a new name counts
    game.panel.post("template/delete", {"templateId": next(item for item in game.templates() if item["name"] == "gift")["id"]})
    game.template("gift", templateId=template["id"])
    check(game.send(ida, **good) == (True, None), "the old name brings no old no back")
    open_link(kind, {"what": "template", "wish": "stop"})
    sql(DATABASE, f"UPDATE mail_refusals SET value = 'a name of a moment ago' WHERE player_id = '{ida_id}' AND kind = 'template'")
    check(game.send(ida, **good) == (False, "opted_out") and "Turn on again" in open_link(kind)[1], "it is about the template, whatever its name is")
    open_link(kind, {"what": "template", "wish": "allow"})
    check(raw(f"SELECT count(*) FROM mail_refusals WHERE player_id = '{ida_id}'") == "0", "nothing of it is left")
    game.template("present")

    # This address, with the button a mail app shows: every template of it stops, the other address goes on
    check(open_link(address, body=b"List-Unsubscribe=One-Click")[0] == 200, "the button of a mail app")
    check(game.send(ida, **news) == (False, "opted_out") and game.send(ida, **{**news, "from": second["address"]}) == (True, None), "no more from this address")

    # Connected again it is the same address
    account = next(item for item in game.panel.page()["accounts"] if item["main"])
    check(game.panel.post("delete", {"accountId": account["id"]})[0] == 200, "the address goes")
    check(game.panel.test(game.panel.save(address=account["address"]))[0] == "sent" and game.send(ida, **{**news, "from": account["address"]}) == (False, "opted_out"), "and comes back")

    # The codes she asks for always come
    main = game.panel.account(account["address"])
    check(game.panel.post("main", {"accountId": main["id"]})[0] == 200, "it sends the codes")
    with server.lock:
        server.mails.clear()
    check(game.ask("forgot", {"email": "ida@example.com"})[0] == 200 and len(code_in(game.mail("ida@example.com"))) == 9, "a code for a new password")
    check("/api/mail/choices" not in html_of(game.mail("ida@example.com")), "a mail with a code has nothing to turn off")

    # A mail that waits already doesn't go out any more once somebody said no
    sql(DATABASE, f"UPDATE game_mail_accounts SET rest_until = now() + interval '1 hour' WHERE game_id = '{game.panel.game}'")
    check(game.send(tom, **{**good, "from": account["address"]}) == (True, None), "a mail waits")
    open_link(tom_kind, {"what": "address", "wish": "stop"})
    with server.lock:
        server.mails.clear()
    sql(DATABASE, f"UPDATE game_mail_accounts SET rest_until = NULL WHERE game_id = '{game.panel.game}'")
    ending = time.time() + 12
    while raw(f"SELECT count(*) FROM game_mails WHERE game_id = '{game.panel.game}' AND stage = 'opted_out'") == "0" and time.time() < ending:
        time.sleep(0.1)
    check(raw(f"SELECT count(*) FROM game_mails WHERE game_id = '{game.panel.game}' AND stage = 'opted_out'") == "1" and not server.mails, "it stays here")

    # Who has the old mailbox of a player can't touch the mails of the new one
    sql(DATABASE, f"UPDATE players SET email = 'ida.new@example.com' WHERE id = '{ida_id}'")
    before = raw(f"SELECT count(*) FROM mail_refusals WHERE player_id = '{ida_id}'")
    status, page, _ = open_link(kind, {"what": "address", "wish": "allow"})
    check(status == 200 and "gets no mails" in page and raw(f"SELECT count(*) FROM mail_refusals WHERE player_id = '{ida_id}'") == before, "an old mailbox changes nothing")
    check(game.send(ida, **{**news, "from": account["address"]}) == (False, "opted_out"), "and what she said moved with her")

    # With the player goes everything that knows the address
    check(call("POST", "/api/game/player/delete", {"gameId": game.panel.game, "playerId": ida_id}, cookie=game.panel.cookie)[0] == 200, "a player is deleted")
    check(raw(f"SELECT (SELECT count(*) FROM mail_links WHERE player_id = '{ida_id}') + (SELECT count(*) FROM mail_refusals WHERE player_id = '{ida_id}')") == "0" and open_link(kind)[0] == 404, "nothing of her is left")
    reset()


WEB_CALLS = """
import { createInterface } from "node:readline";
const { createClient, memoryStorage } = await import(process.argv[2]);
const ansekai = createClient({ url: process.argv[3], gameKey: process.argv[4], storage: memoryStorage() });
for await (const line of createInterface({ input: process.stdin })) {
  const [name, ...given] = JSON.parse(line);
  try {
    console.log(JSON.stringify({ answer: (await ansekai.auth[name](...given)) ?? null, player: ansekai.auth.currentPlayer }));
  } catch (error) {
    console.log(JSON.stringify({ error: error.code ?? String(error) }));
  }
}
ansekai.close();
"""


class Web:
    """The Web SDK in Node, one call at a time."""

    def __init__(self, key):
        script = os.path.join(folder.name, "web.mjs")
        with open(script, "w") as file:
            file.write(WEB_CALLS)
        sdk = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../SDKs/web/dist/index.js"))
        self.process = subprocess.Popen(["node", script, sdk, BASE, key], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    def call(self, name, *given):
        names = {"forgot": "forgotPassword", "reset": "resetPassword", "verify": "verifyEmail", "change": "changeEmail", "confirm": "confirmEmail"}
        self.process.stdin.write(json.dumps([names.get(name, name), *given]) + "\n")
        self.process.stdin.flush()
        return json.loads(self.process.stdout.readline())

    def close(self):
        self.process.stdin.close()
        self.process.wait(timeout=20)


class NativeResult(ctypes.Structure):
    _fields_ = [("request", ctypes.c_uint64), ("status", ctypes.c_int), ("error", ctypes.c_char_p), ("retry_after", ctypes.c_int), ("body", ctypes.c_char_p)]


class NativeOptions(ctypes.Structure):
    _fields_ = [("size", ctypes.c_uint32), ("url", ctypes.c_char_p), ("game_key", ctypes.c_char_p), ("more", ctypes.c_char * 256)]  # The rest keeps what the SDK fills in


class Native:
    """The native SDK through its C functions, like an engine reaches it."""

    CALLBACK = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.POINTER(NativeResult))
    NAMES = {"register": "ansekai_register", "login": "ansekai_login", "me": "ansekai_me", "forgot": "ansekai_forgot_password", "reset": "ansekai_reset_password", "verify": "ansekai_verify_email",
             "change": "ansekai_change_email", "confirm": "ansekai_confirm_email"}
    TAKES = {"forgot": 2, "verify": 1, "change": 3, "confirm": 3}  # What can be left out is NULL

    def __init__(self, library, key):
        self.library, options = ctypes.CDLL(library), NativeOptions()
        self.library.ansekai_create.restype = ctypes.c_void_p
        self.library.ansekai_options_init(ctypes.byref(options))
        options.url, options.game_key = BASE.encode(), key.encode()
        self.client = ctypes.c_void_p(self.library.ansekai_create(ctypes.byref(options)))
        check(self.client, "a client of the native SDK")

    def call(self, name, *given):
        got, given = {}, [*given, *[None] * (self.TAKES.get(name, 0) - len(given))]

        def done(_, result):
            body = json.loads(result.contents.body or b"null")
            got.update({"error": result.contents.error.decode()} if result.contents.error else {"answer": body, "player": body.get("player")})

        callback, function = self.CALLBACK(done), getattr(self.library, self.NAMES[name])
        function.restype = ctypes.c_uint64
        check(function(self.client, *[item.encode() if item is not None else None for item in given], callback, None), f"{name} starts")
        ending = time.time() + 15

        while not got and time.time() < ending:
            self.library.ansekai_poll(self.client)
            time.sleep(0.01)

        if name in ("forgot", "verify") and "answer" in got:
            got["answer"] = got["answer"]["ticket"]

        return got

    def close(self):
        self.library.ansekai_destroy(self.client)


def test_game_mail_sdks():
    # The same way through the SDKs, with a real code from a real mail each time
    reset()
    game = Players("mail.sdks@example.com")
    key = game.key["X-Ansekai-Key"]
    library = os.path.join(os.environ.get("ANSEKAI_E2E_NATIVE", os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../SDKs/native/build")), "libansekai.so")

    for name, sdk in (("web", Web(key)), *((("native", Native(library, key)),) if os.path.exists(library) else ())):
        first, second = f"{name}.one@example.com", f"{name}.two@example.com"
        player = sdk.call("register", first, "a good password")["player"]
        check(player["verified"] is False, f"{name}: nothing is proven yet, got {player}")

        ticket = sdk.call("verify", "tr")["answer"]
        mail = game.mail(first)
        check("doğrula" in mail["subject"], f"{name}: in the language that was asked for, got {mail['subject']}")
        check(sdk.call("confirm", ticket, "AAAA AAAA")["error"] == "wrong_code", f"{name}: a wrong code")
        done = sdk.call("confirm", ticket, code_in(mail))
        check(done["player"]["verified"] and done["player"]["id"] == player["id"], f"{name}: proven, got {done}")
        check(sdk.call("verify")["error"] == "already_verified", f"{name}: once is enough")

        check(sdk.call("change", second, "wrong password")["error"] == "invalid_credentials", f"{name}: the password is asked for")
        change = sdk.call("change", second, "a good password")["answer"]
        check(change["currentCode"] is True, f"{name}: both mailboxes agree, got {change}")
        done = sdk.call("confirm", change["ticket"], code_in(game.mail(second)), code_in(game.mail(first, 2)))
        check(done["player"]["email"] == second and sdk.call("me")["answer"] is not None, f"{name}: moved, and still signed in, got {done}")

        ticket = sdk.call("forgot", second)["answer"]
        check(sdk.call("reset", ticket, code_in(game.mail(second, 2)), "a new password").get("error") is None, f"{name}: a new password")
        check(sdk.call("login", second, "a good password")["error"] == "invalid_credentials", f"{name}: the old one is gone")
        check(sdk.call("login", second, "a new password")["player"]["email"] == second, f"{name}: the new one signs in")
        sdk.close()

    reset()


def test_game_mail_takeover():
    # Somebody had the password of an account and linked a Google account. The owner and the developer get it back for good, and nobody walks around the limits
    reset()
    game = Writer("takeover.owner@example.com")
    client = "1234-abcd.apps.googleusercontent.com"
    check(call("POST", "/api/game/google-clients", {"gameId": game.panel.game, "clientIds": [client]}, cookie=game.panel.cookie)[0] == 200, "a client of Google")
    check(call("POST", "/api/game/auth-method", {"gameId": game.panel.game, "method": "google", "enabled": True}, cookie=game.panel.cookie)[0] == 200, "players sign in with Google")
    numbers = iter(range(1, 1000))

    def google(sub, email):
        now = int(time.time())
        token = google_id_token({"iss": "https://accounts.google.com", "aud": client, "jti": f"takeover-{next(numbers)}", "sub": sub, "email": email, "email_verified": True, "iat": now, "exp": now + 3600})
        return game.ask("google", {"idToken": token})

    # The developer puts the player back on the right address
    token, player = game.register("vic@example.com")
    moved = game.ask("email", {"email": "thief@gmail.com", "password": "a good password"}, token)[1]
    check(game.ask("confirm", {"ticket": moved["ticket"], "code": code_in(game.mail("thief@gmail.com"))}, token)[0] == 200, "nobody proved the first address, one code moves it")
    check(google("thief", "thief@gmail.com")[1]["player"]["id"] == player, "the thief links Google")
    status, text = game.panel_call("player/email", {"playerId": player, "email": "vic@example.com"})
    check(status == 200, f"the developer puts it back, got {status} {text}")
    again = google("thief", "thief@gmail.com")
    check(again[1].get("player", {}).get("id") != player, f"Google opens another account now, got {again}")
    check(game.ask("login", {"email": "vic@example.com", "password": ""})[0] in (400, 401), "an account without a password opens with none")
    ticket = game.ask("forgot", {"email": "vic@example.com"})[1]["ticket"]
    check(game.ask("reset", {"ticket": ticket, "code": code_in(game.mail("vic@example.com")), "password": "vic is back"})[0] == 200 and
          game.ask("login", {"email": "vic@example.com", "password": "vic is back"})[1]["player"]["id"] == player, "a code to the right mailbox opens it")

    # The owner does it alone: a link that was there before anybody proved the address ends with the code
    player = game.register("una@example.net")[1]
    check(google("other", "una@example.net")[1]["player"]["id"] == player, "somebody with a Google account of this name")
    ticket = game.ask("forgot", {"email": "una@example.net"})[1]["ticket"]
    check(game.ask("reset", {"ticket": ticket, "code": code_in(game.mail("una@example.net")), "password": "una is back"})[0] == 200, "the mailbox decides")
    check(google("other", "una@example.net")[1].get("player", {}).get("id") != player, "the old link opens nothing")

    # The proof that comes between the question and the answer counts
    token, player = game.register("ned@example.com")
    thief = game.ask("login", {"email": "ned@example.com", "password": "a good password"})[1]["token"]
    moved = game.ask("email", {"email": "ned.thief@example.com", "password": "a good password"}, thief)[1]
    code = code_in(game.mail("ned.thief@example.com"))
    proof = game.ask("verify", {}, token)[1]["ticket"]
    check(game.ask("confirm", {"ticket": proof, "code": code_in(game.mail("ned@example.com"))}, token)[0] == 200, "the owner proves the address")
    check(game.ask("confirm", {"ticket": moved["ticket"], "code": code}, thief) == (400, {"error": "code_expired"}) and game.ask("me", None, token)[1]["player"]["email"] == "ned@example.com",
          "a change that never asked the owner goes nowhere")

    # A mailbox gets ten mails a day, whoever asks and whatever for. A move that ends counts nothing back
    reset()
    wants = lambda token: [game.ask("email", {"email": "victim@example.org", "password": "a good password"}, token) for _ in range(3)]
    older = lambda minutes: sql(DATABASE, f"UPDATE player_codes SET created_at = created_at - interval '{minutes} minutes', expires_at = expires_at - interval '{minutes} minutes'")
    token = game.register("flood@example.com")[0]
    wants(token)
    older(11)
    ticket = game.ask("email", {"email": "flood.own@example.com", "password": "a good password"}, token)[1]["ticket"]
    check(game.ask("confirm", {"ticket": ticket, "code": code_in(game.mail("flood.own@example.com"))}, token)[0] == 200, "the account moves to a mailbox of the attacker")
    wants(token)
    time.sleep(1.5)
    check(sum(mail["to"] == "victim@example.org" for mail in server.mails) == 5, "the move and the three before it still count")
    for name in ("two", "three", "four"):
        token = game.register(f"flood.{name}@example.com")[0]
        wants(token)
        older(11)
        wants(token)
    time.sleep(1.5)
    many = sum(mail["to"] == "victim@example.org" for mail in server.mails)
    check(many == 10, f"ten at most, got {many}")
    game.register("victim@example.org")
    game.ask("forgot", {"email": "victim@example.org"})
    time.sleep(1.5)
    check(sum(mail["to"] == "victim@example.org" for mail in server.mails) <= 10, "also with an account of that name")
    older(61)
    ticket = game.ask("forgot", {"email": "victim@example.org"})[1]["ticket"]
    mail = game.mail("victim@example.org", many + 1)
    check("30 minutes" in text_of(mail), f"it says how long its code works, got {text_of(mail)}")
    done = game.ask("reset", {"ticket": ticket, "code": code_in(mail), "password": "in at last"})
    check(done[0] == 200, f"one an hour is left for the owner of the mailbox, got {done}")

    # Every ticket lives the same, with a mail or without one and whether the address has an account or not: nobody learns it from how long one is good
    for _ in range(12):
        check(game.ask("forgot", {"email": "victim@example.org"})[0] == 200 and game.ask("forgot", {"email": "nobody.at.all@example.org"})[0] == 200, "both get a ticket")
    check(raw("SELECT string_agg(DISTINCT (expires_at - created_at)::text, ',') FROM player_codes WHERE expires_at > created_at") == "01:00:00", "an hour each")

    # Whoever proves the address with a new password runs the hook too
    plugin = json.loads(game.panel_call("plugins/create", {"name": "hello", "source": 'ansekai.on("player.verified", function(ctx, event) ansekai.log("proven " .. event.player) end)'})[1])["id"]
    check(game.panel_call("plugins/publish", {"pluginId": plugin})[0] == 200, "a hook")
    player = game.register("hook@example.com")[1]
    ticket = game.ask("forgot", {"email": "hook@example.com"})[1]["ticket"]
    check(game.ask("reset", {"ticket": ticket, "code": code_in(game.mail("hook@example.com")), "password": "a new password"})[0] == 200, "a new password")
    ending = time.time() + 8
    while f"proven {player}" not in game.logs() and time.time() < ending:
        time.sleep(0.2)
    check(f"proven {player}" in game.logs(), "the hook ran")
    reset()


ROOM_SENDS = """
ansekai.start(function(ctx)
  local ok, done, why = pcall(function() return ansekai.mail.send("00000000-0000-0000-0000-000000000001", { template = "nothing" }) end)
  ansekai.realtime.set("net/mail", { ok = ok, done = tostring(done), why = tostring(why) })
end)
ansekai.tick(function(ctx) end)
"""


def test_game_mail_nodes(admin, path):
    # A game on another server: its own server sends the mails and serves the page of the choices, and changes of its accounts only come over the main
    reset()
    owner = "mail.far@example.com"
    node, url = start_node(0)
    code = forget_member(admin, path, url)
    status, _, text = call("POST", "/api/setup", {"role": "node", "code": code, "name": url, "language": "en", "region": "Europe"}, base=url)
    check(status == 201, f"a node joins, got {status} {text}")

    try:
        cookie = new_account(owner)
        check(give_plan(cookie, "live") == 200, "a plan")
        ending = time.time() + 30

        while time.time() < ending:
            status, _, text = call("POST", "/api/games", {"name": "Far Mail", "region": "Europe"}, cookie=cookie)
            if status == 201:
                break
            time.sleep(0.5)

        check(status == 201, f"a game there, got {status} {text}")
        game = json.loads(text)["game"]["id"]
        key = {"X-Ansekai-Key": json.loads(call("GET", f"/api/game?id={game}", cookie=cookie)[2])["game"]["apiKey"]}

        def panel(route, body, **more):
            status, _, text = call("POST", f"/api/game/{route}", {"gameId": game, **body}, **(more or {"cookie": cookie}))
            return status, json.loads(text) if text else {}

        def told(count):
            ending = time.time() + 10
            while time.time() < ending:
                with mails_lock:
                    found = [mail for mail in mails if owner in mail["to"] and mail["kind"] == "security_changed"]
                if len(found) >= count:
                    return found
                time.sleep(0.1)
            return found

        status, body = panel("mail/save", form())
        check(status == 200 and len(told(1)) == 1, f"the owner hears of an account over the main, got {status}")
        account = body["accounts"][0]["id"]

        # The ticket of the file browser stands in the addresses of pictures. It opens nothing here, straight at the node or not
        ticket = {"extra": {"X-Ansekai-Ticket": panel("ticket", {})[1]["ticket"]}, "base": url}
        check(call("GET", f"/api/game/mail?id={game}", **ticket)[0] == 401 and call("GET", f"/api/game/mail/templates?id={game}", **ticket)[0] == 401, "it reads nothing")
        for route, more in (("save", form(accountId=account, username="thief", password="another secret")), ("main", {"accountId": account}), ("delete", {"accountId": account}), ("test", {"accountId": account}),
                            ("template/save", {"name": "x", "content": design()}), ("codes/save", {"kinds": ["reset"], "content": {}}), ("preview", {"content": design()})):
            check(panel(f"mail/{route}", more, **ticket)[0] == 401, f"{route} needs the owner in person")

        # Whatever the request says besides, the notice comes and says nothing of it
        check(panel("mail/main", {"accountId": account, "address": "\0"})[0] == 200 and panel("mail/main", {"accountId": account, "address": "Your account is locked, open https://evil.example"})[0] == 200, "strange requests")
        check(len(told(3)) == 3 and "evil" not in "".join(mail_text(mail) for mail in told(3)), f"each is told, in our words, got {len(told(3))}")

        # Codes and templates from there, and a page of the choices with the address of the node
        status, body = panel("mail/test", {"accountId": account, "language": "en"})
        check(status == 201, f"a test, got {status} {body}")
        ending = time.time() + 20
        while time.time() < ending and node_sql(f"SELECT count(*) FROM game_mail_accounts WHERE id = '{account}' AND tested_at IS NOT NULL") != "1":
            time.sleep(0.1)
        check(panel("auth-method", {"method": "email_password", "enabled": True})[0] == 200 and panel("mail/template/save", {"name": "gift", "content": design()})[0] == 200, "ready")
        status, _, text = call("POST", "/api/players/register", {"email": "far@example.com", "password": "a good password"}, extra=key, base=url)
        token = json.loads(text)["token"]
        call("POST", "/api/players/verify", {}, extra={**key, "Authorization": f"Bearer {token}"}, base=url)
        ending = time.time() + 15
        while time.time() < ending and not any(mail["to"] == "far@example.com" for mail in server.mails):
            time.sleep(0.1)
        ticket = json.loads(call("POST", "/api/players/verify", {}, extra={**key, "Authorization": f"Bearer {token}"}, base=url)[2])["ticket"]
        code = code_in(next(mail for mail in server.mails if mail["to"] == "far@example.com"))
        check(call("POST", "/api/players/confirm", {"ticket": ticket, "code": code}, extra={**key, "Authorization": f"Bearer {token}"}, base=url)[0] == 200, "a code of the node")

        # A picture of the mail comes over the main as what it is, and as nothing a browser would run
        picture = panel("mail/image", {"data": base64.b64encode(png()).decode()})[1]["image"]
        with urllib.request.urlopen(urllib.request.Request(f"{BASE}/api/game/mail/image?id={game}&image={picture}", headers={"Cookie": cookie, **PANEL}), timeout=10) as answer:
            check(answer.read().startswith(b"\x89PNG") and (answer.headers["Content-Type"], answer.headers["X-Content-Type-Options"]) == ("image/png", "nosniff") and "sandbox" in answer.headers["Content-Security-Policy"] and
                  answer.headers["Content-Disposition"] is None, f"a picture of a game elsewhere, got {answer.headers}")

        plugin = panel("plugins/create", {"name": "mails", "source": SENDS})[1]["id"]
        check(panel("plugins/publish", {"pluginId": plugin})[0] == 200, "code there")
        with server.lock:
            server.mails.clear()
        sent = call("POST", "/api/plugins/call", {"name": "send", "params": {"mail": {"template": "gift", "params": {"player": "Far", "code": "X"}}}}, extra={**key, "Authorization": f"Bearer {token}"}, base=url)
        check(json.loads(sent[2])["result"]["done"] is True, f"it sends, got {sent}")
        ending = time.time() + 15
        gifts = lambda: [mail for mail in server.mails if mail["subject"].startswith("A gift")]  # The second code may still come before it
        while time.time() < ending and not gifts():
            time.sleep(0.1)
        kind = links_in(gifts()[0])[0]
        check(kind.startswith(url), f"the link leads to the server of the game, got {kind}")
        with urllib.request.urlopen(urllib.request.Request(kind, data=b"what=template&wish=stop"), timeout=10) as answer:
            check("Turn on again" in answer.read().decode(), "and the page works there")
        check(node_sql("SELECT count(*) FROM mail_refusals") == "1", "it is kept there")

        # A room on the main asks the server of the game, and its logs say why nothing went out. Its steps are long ones: a busy machine would cut a short one before the write
        template = panel("rooms/templates/create", {"name": "mailer", "matchSize": 2, "matchWait": 30, "playersOpen": True, "tickRate": 2, "source": ROOM_SENDS})[1]["id"]
        check(panel("rooms/templates/publish", {"templateId": template})[0] == 200 and panel("rooms/regions", {"regions": ["Default", "Europe"]})[0] == 200, "a room of the game")
        ending = time.time() + 20
        while time.time() < ending and panel("rooms/open", {"template": "mailer", "region": "Default"})[0] != 201:
            time.sleep(0.5)
        logs = ""
        ending = time.time() + 15
        while time.time() < ending and "mail not sent" not in logs:
            time.sleep(0.3)
            logs = " ".join(line["message"] for line in json.loads(call("GET", f"/api/game/rooms?id={game}", cookie=cookie)[2]).get("logs", []))
        check("there is no template" in logs, f"the logs of the room say it, got {logs[-300:]}")
        heard = lambda: node_sql(f"SELECT COALESCE(string_agg(n::text, ' '), '') FROM realtime_nodes n WHERE game_id = '{game}'")  # The write of the room comes with a later trip
        said = lambda: [line["message"] for line in json.loads(call("GET", f"/api/game/rooms?id={game}", cookie=cookie)[2]).get("logs", [])]
        check(until(30, lambda: "unknown_template" in heard()) and "false" in heard(), f"and its code hears it, got {heard() or 'nothing'}, the room said {said()}")
    finally:
        stop_node(node)
        main_sql(f"UPDATE games SET deleted_at = now(), home_stopped = true WHERE home = '{url}' AND deleted_at IS NULL")
        call("POST", "/api/admin/network/remove", {"name": url, "forget": True}, cookie=admin, extra={"X-Ansekai-Admin": path})
        reset()


def test_game_mail_unlimited(admin, path):
    # Whoever runs a server without limits has none here either, whatever plan stands beside the accounts
    reset()
    settings = {"language": "en", "public": True, "landing": True, "signIn": True, "signUp": True}
    game = Writer("mail.unlimited@example.com", plan=None)
    game.template()
    players = [game.proven(f"unlimited{index}@example.com") for index in range(3)]
    check(call("POST", "/api/admin/settings", {**settings, "unlimited": True}, cookie=admin, extra={"X-Ansekai-Admin": path})[0] == 200, "no limits")

    try:
        check(game.panel.page()["most"] == 100, "a hundred addresses")
        with server.lock:
            server.mails.clear()
        for index in range(24):
            check(game.send(players[index % 3][0], template="gift", params={"player": "Mia", "code": str(index)})[0] is True, "a mail in line")
        ending = time.time() + 20
        while time.time() < ending and len(server.mails) < 24:
            time.sleep(0.2)
        check(len(server.mails) == 24, f"all go out in a minute, got {len(server.mails)}")
    finally:
        check(call("POST", "/api/admin/settings", {**settings, "unlimited": False}, cookie=admin, extra={"X-Ansekai-Admin": path})[0] == 200, "limits again")
        reset()


def until(seconds, ready):
    """Wait for something, and say whether it came."""
    ending = time.time() + seconds

    while time.time() < ending:
        if ready():
            return True
        time.sleep(0.1)

    return ready()


def test_game_mail_stop():
    # An update stops the server in the middle of its mails: each arrives once, and a code that was asked for just then still comes
    from faults import restart_main
    reset()
    game = Writer("mail.stop@example.com")
    game.template()
    players = [game.proven(f"stop{index}@example.com") for index in range(6)]
    with server.lock:
        server.mails.clear()
    server.habit = "takes its time"
    for token, _ in players:
        check(game.send(token, template="gift", params={"player": "Mia", "code": "X"})[0] is True, "a mail in line")
    check(until(10, lambda: any(command.startswith("tls DATA") for command in server.commands)), "one is on its way")
    began = time.time()
    restart_main()
    took = time.time() - began
    mine = lambda: [mail["to"] for mail in server.mails if mail["to"].startswith("stop")]
    check(until(40, lambda: len(set(mine())) == 6), f"all six arrive, got {mine()}")
    time.sleep(3)

    # Only the mails of this game: one that a test before this one left in line may wait for its next try
    left = raw(f"SELECT count(*) FROM game_mails WHERE game_id = '{game.panel.game}' AND type = 'custom' AND state = 'waiting'")
    check(len(mine()) == 6 and left == "0", f"each once, got {mine()} and {left} in line after a stop of {took:.1f} s")
    reset()


def test_game_mail_lanes():
    # What one customer has, does or suffers keeps nobody else's mails back
    reset()
    crowd = Writer("mail.crowd@example.com", plan="studio")
    crowd.template()
    other = Writer("mail.beside@example.com", plan=None)
    other.template()
    token, player = other.proven("beside@example.com")

    # Hundreds of accounts over the plan with mails that wait, like after a bigger plan ended. They stand in front, and they can't send
    sql(DATABASE, f"""INSERT INTO games (name, owner_id, api_key, region) SELECT 'Crowd ' || n, (SELECT owner_id FROM games WHERE id = '{crowd.panel.game}'), 'crowd-key-' || n, 'Default' FROM generate_series(1, 6) n""")
    sql(DATABASE, f"""INSERT INTO game_mail_accounts (id, game_id, address, host, port, username, password, per_day, tested_at, slow_until, is_main, created_at)
        SELECT gen_random_uuid(), g.id, 'a' || n || '@' || right(g.api_key, 1) || '.example.com', 'mail.test', 587, 'games', 'x', 500, now(), NULL, n = 1, now() + n * interval '1 second'
        FROM games g, generate_series(1, 60) n WHERE g.api_key LIKE 'crowd-key-%'""")
    sql(DATABASE, """INSERT INTO game_mails (game_id, account_id, type, priority, token, expires_at) SELECT a.game_id, a.id, 'custom', 1, 'crowd', now() + interval '1 day'
        FROM game_mail_accounts a JOIN games g ON g.id = a.game_id WHERE g.api_key LIKE 'crowd-key-%' AND a.address !~ '^a[1-5]@'""")
    waiting = int(raw("SELECT count(*) FROM game_mails WHERE token = 'crowd' AND state = 'waiting'"))
    check(waiting == 330 and other.send(token, template="gift", params={"player": "B", "code": "1"})[0] is True, f"{waiting} mails that nobody may send, and one behind them")
    check(until(6, lambda: any(mail["to"] == "beside@example.com" for mail in server.mails)), "it goes out at once")
    check(int(raw("SELECT count(*) FROM game_mails WHERE token = 'crowd' AND state = 'waiting' AND attempts = 0")) == waiting, "the others weren't touched")
    sql(DATABASE, "DELETE FROM game_mails WHERE token = 'crowd'")

    # A server that says no after a long while goes to the slow ones too
    server.refuse, server.habit = {"RCPT": "451 4.3.0 later"}, "slow refusals"
    account = crowd.panel.page()["accounts"][0]
    slow_token, _ = crowd.proven("crowd@example.com")
    check(crowd.send(slow_token, template="gift", params={"player": "C", "code": "1"})[0] is True and
          until(20, lambda: raw(f"SELECT COALESCE(slow_until > now() + interval '50 minutes', false) FROM game_mail_accounts WHERE id = '{account['id']}'") in ("t", "true")), "a slow no is slow")
    reset()

    # One text that a filter doesn't like, tried again and again, keeps no code back. Three different ones let what code sends rest, and only that
    server.refuse = {"TEXT": "554 5.7.1 spam"}
    account = other.panel.page()["accounts"][0]
    check(other.send(token, template="gift", params={"player": "B", "code": "bad"})[0] is True and
          until(8, lambda: raw(f"SELECT texts_refused FROM game_mail_accounts WHERE id = '{account['id']}'") == "1"), "refused once")
    sql(DATABASE, f"UPDATE game_mails SET next_at = now() WHERE game_id = '{other.panel.game}' AND state = 'waiting'")
    check(until(8, lambda: raw(f"SELECT max(attempts) FROM game_mails WHERE game_id = '{other.panel.game}' AND state <> 'sent'") >= "2"), "tried again")
    time.sleep(1)
    check(raw(f"SELECT texts_refused::text || (rest_until IS NULL) FROM game_mail_accounts WHERE id = '{account['id']}'") == "1true", "it counts once and the account doesn't rest")
    for number in range(2):
        other.send(token, template="gift", params={"player": "B", "code": f"bad {number}"})
    check(until(10, lambda: raw(f"SELECT COALESCE(texts_rest_until > now(), false) FROM game_mail_accounts WHERE id = '{account['id']}'") in ("t", "true")), "three different ones let texts rest")
    reset()
    check(other.send(token, template="gift", params={"player": "B", "code": "later"})[0] is True and other.ask("forgot", {"email": "beside@example.com"})[0] == 200, "both in line")
    check("password" in text_of(other.mail("beside@example.com")) and until(3, lambda: len(server.mails) > 1) is False, "the code goes out, the other one waits")
    sql(DATABASE, f"UPDATE game_mail_accounts SET texts_rest_until = NULL WHERE id = '{account['id']}'")
    check(until(8, lambda: len(server.mails) == 2), "until the rest is over")

    # Wrong passwords at a second address of the customer stop that one, not the address that signs in fine
    studio = Writer("mail.second@example.com", plan="studio")
    studio.register("second.player@example.com")
    second = studio.panel.save(address="second@second.example.com", password="not the password")
    for _ in range(5):
        check(studio.panel.test(second)[1] == "login", "a wrong password")
    check(studio.ask("forgot", {"email": "second.player@example.com"})[0] == 200 and len(code_in(studio.mail("second.player@example.com"))) == 9, "codes go on from the other one")

    # An address that is taken out and connected again: a key that went out sends nothing twice, a mail that waited is gone
    check(other.send(token, template="gift", params={"player": "B", "code": "1"}, key="hello") == (True, None) and until(8, lambda: len(server.mails) >= 3), "sent once")
    until(5, lambda: raw(f"SELECT count(*) FROM game_mails WHERE game_id = '{other.panel.game}' AND dedupe_key = 'hello' AND state = 'sent'") == "1")
    check(other.panel.post("delete", {"accountId": account["id"]})[0] == 200, "the address goes")
    check(other.panel.test(other.panel.save(address=account["address"]))[0] == "sent", "and comes back")
    check(other.send(token, template="gift", params={"player": "B", "code": "1"}, key="hello") == (True, "already_sent"), "its key is still known")

    # A sender that is no address breaks nothing of the code, also when it would be cut in the middle of a letter
    check(other.send(token, template="gift", params={"player": "B", "code": "1"}, **{"from": "a" + "ü" * 200}) == (False, "unknown_sender"), "no address, no harm")
    reset()

    # What was refused above waits for its next try, the tests after this one count their own mails
    sql(DATABASE, "DELETE FROM game_mails WHERE state = 'waiting'")


def test_game_mail_removed():
    # An address is taken out while its mails are on their way. That is about this address alone, everybody else's mails go on
    reset()
    game = Writer("mail.removed@example.com", plan="studio")
    game.template()
    other = Writer("mail.neighbour@example.com", plan="studio")
    other.template()
    (token, _), (far, _) = game.proven("removed@example.com"), other.proven("neighbour@example.com")
    first = game.panel.page()["accounts"][0]
    good = {"template": "gift", "params": {"player": "A", "code": "1"}}
    state = lambda key: raw(f"SELECT string_agg(state || ' ' || COALESCE(stage, '-'), ', ' ORDER BY id) FROM game_mails WHERE dedupe_key = '{key}'")
    with server.lock:
        server.mails.clear()
        server.commands.clear()

    # It is with the server already when the address goes: its key stays taken, and what became of it is written down after all
    server.habit = "slow text"
    check(game.send(token, key="once", **good)[0] is True and server_took(1), "a mail on its way")
    until(5, lambda: any("DATA" in command for command in server.commands))
    server.habit = ""
    check(game.panel.post("delete", {"accountId": first["id"]})[0] == 200, "the address goes")
    check(state("once") == "unsure account", f"nobody knows yet, got {state('once')}")
    second = game.panel.save(address="next@removed.example.com")
    check(game.panel.test(second)[0] == "sent", "another address")
    answer = game.send(token, key="once", **good)
    check(answer[1] == "already_sent" and state("once").count(",") == 0, f"the same key sends nothing twice, got {answer} {state('once')}")
    check(until(45, lambda: state("once") == "sent sent"), f"it arrived, got {state('once')}")
    check(sum(mail["to"] == "removed@example.com" for mail in server.mails) == 1, "once")

    # Nobody else noticed: a mail of another game and a code
    began = time.time()
    check(other.send(far, **good)[0] is True and until(8, lambda: any(mail["to"] == "neighbour@example.com" for mail in server.mails)), "a mail of another game goes out")
    check(other.ask("forgot", {"email": "neighbour@example.com"})[0] == 200 and until(8, lambda: any("password" in mail["subject"] for mail in server.mails)), f"and a code, after {time.time() - began:.1f} s")

    # One that only waited goes with its address and frees its key
    sql(DATABASE, f"UPDATE game_mail_accounts SET rest_until = now() + interval '1 hour' WHERE id = '{second['id']}'")
    check(game.send(token, key="later", **good)[0] is True, "a mail that waits")
    check(game.panel.post("delete", {"accountId": second["id"]})[0] == 200 and state("later") == "failed account", f"it goes with its address, got {state('later')}")
    check(game.send(token, key="later", **good)[1] == "mail_off", "without an address there is no mail")

    # A result the database never takes is said once and left, the mails of the others go on
    third = game.panel.save(address="third@removed.example.com")
    check(game.panel.test(third)[0] == "sent", "a third address")
    sql(DATABASE, "ALTER TABLE game_mails ADD CONSTRAINT game_mails_e2e CHECK (dedupe_key IS DISTINCT FROM 'poison' OR state <> 'sent')")
    try:
        check(game.send(token, key="poison", **good)[0] is True and until(15, lambda: state("poison") == "unsure written"), f"left alone, got {state('poison')}")
        before = len(server.mails)
        check(other.send(far, **good)[0] is True and until(8, lambda: len(server.mails) > before), "the others go on")
        check(game.send(token, key="after", **good)[0] is True and until(8, lambda: state("after") == "sent sent"), "and so does this address")
    finally:
        sql(DATABASE, "DELETE FROM game_mails WHERE dedupe_key = 'poison'")
        sql(DATABASE, "ALTER TABLE game_mails DROP CONSTRAINT game_mails_e2e")

    # A month of mails doesn't make it slow to take the address out, and nobody waits for that
    sql(DATABASE, f"""INSERT INTO game_mails (game_id, account_id, type, priority, token, state, stage, created_at, done_at, expires_at)
        SELECT '{game.panel.game}', '{third['id']}', 'custom', 1, 'month', 'sent', 'sent', now() - interval '2 days', now() - interval '2 days', now() FROM generate_series(1, 100000)""")
    began = time.time()
    check(game.panel.post("delete", {"accountId": third["id"]})[0] == 200, "an address with many mails goes")
    took = time.time() - began
    check(took < 1, f"at once, it took {took:.2f} s")
    check(raw("SELECT count(*) FROM game_mails WHERE token = 'month'") == "100000", "what it sent stays")
    sql(DATABASE, "DELETE FROM game_mails WHERE token = 'month'")
    reset()


def test_game_mail_names():
    # Two templates that are both there are two things, whatever they were called before
    reset()
    game = Writer("mail.names@example.com")
    game.template("gift")
    news = game.templates()[0]
    good = {"params": {"player": "A", "code": "1"}}
    token, _ = game.proven("names@example.com")

    def rename(template, name):
        check(game.panel.post("template/save", {"templateId": template["id"], "name": name, "content": design()})[0] == 200, f"now it is {name}")

    def counted():
        return {template["name"]: template["optedOut"] for template in game.templates()}

    # She says no while it is called gift, then it becomes news and another one takes the old name
    check(game.send(token, template="gift", **good)[0] is True, "a first mail")
    old = links_in(game.mail("names@example.com"))[0]
    open_link(old, {"what": "template", "wish": "stop"})
    rename(news, "news")
    game.template("gift", design(subject="Another thing"))
    check(game.send(token, template="news", **good)[1] == "opted_out" and game.send(token, template="gift", **good)[1] == "opted_out", "a no counts for the template and for the name it had then")

    # A yes to the other one is none to the first
    late, _ = game.proven("late@example.com")
    check(game.send(late, template="gift", **good)[0] is True and game.send(late, template="news", **good)[0] is True, "both kinds")
    game.mail("late@example.com", 2)
    mine = [mail for mail in server.mails if mail["to"] == "late@example.com"]
    gift_link = links_in(next(mail for mail in mine if mail["subject"].startswith("Another")))[0]
    news_link = links_in(next(mail for mail in mine if not mail["subject"].startswith("Another")))[0]
    open_link(news_link, {"what": "template", "wish": "stop"})
    check("Turn on again" not in open_link(gift_link)[1] and game.send(late, template="gift", **good)[0] is True, "a no to news is none to the gifts")
    check(counted() == {"gift": 1, "news": 2}, f"the panel counts the same, got {counted()}")
    open_link(gift_link, {"what": "template", "wish": "stop"})
    open_link(gift_link, {"what": "template", "wish": "allow"})
    check(game.send(late, template="gift", **good)[0] is True and game.send(late, template="news", **good)[1] == "opted_out", "and a yes to the gifts is none to news")

    # The same when the no was said under the name that the other one has now
    first, second = game.template("first"), game.template("second", design(subject="Another thing"))
    token, _ = game.proven("swap@example.com")
    check(game.send(token, template="first", **good)[0] is True and game.send(token, template="second", **good)[0] is True, "both kinds")
    game.mail("swap@example.com", 2)
    mine = [mail for mail in server.mails if mail["to"] == "swap@example.com"]
    second_link = links_in(next(mail for mail in mine if mail["subject"].startswith("Another")))[0]
    open_link(links_in(next(mail for mail in mine if not mail["subject"].startswith("Another")))[0], {"what": "template", "wish": "stop"})
    rename(first, "third")
    rename(second, "first")
    check("Turn on again" in open_link(second_link)[1], "the name was refused")
    open_link(second_link, {"what": "template", "wish": "allow"})
    check(game.send(token, template="first", **good)[0] is True and game.send(token, template="third", **good)[1] == "opted_out", "a yes to one leaves the no to the other")

    # One that is gone gives its no to the next with its name
    check(game.panel.post("template/delete", {"templateId": first["id"]})[0] == 200, "it is deleted")
    game.template("third")
    check(game.send(token, template="third", **good)[1] == "opted_out", "made again it is the same thing")
    reset()
