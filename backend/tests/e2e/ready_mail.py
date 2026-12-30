"""Addresses of ours for the mails of games: who may have one, what may go out in a day, and what happens when Amazon, a stranger or a developer does something wrong."""
import json
import threading
import time

from amazon import DOMAIN, amazon, happened, mails_to, text_of as words_of
from game_mail import SENDS, Panel, Writer, form, open_link, reset, server
from harness import call, check, create_game, forget_member, give_plan, mail_text, mail_to, main_sql, new_account, node_sql, start_node, stop_node
from members import wait_for


class Desk:
    """The page Mail of the admin."""

    def __init__(self, admin, path):
        self.admin, self.head = admin, {"X-Ansekai-Admin": path}

    def show(self):
        return json.loads(call("GET", "/api/admin/mail", cookie=self.admin, extra=self.head)[2])

    def post(self, route, **body):
        status, _, text = call("POST", f"/api/admin/mail/{route}", body, cookie=self.admin, extra=self.head)
        return status, json.loads(text) if text else {}

    def open(self):
        """The switch is on, with a check behind it. The tests after the first one find it so."""
        view = self.show()
        if not view["on"]:
            if not view["checkedAt"]:
                check(self.post("check")[0] == 200, "a check begins")
                wait_for(lambda: self.show()["checkedAt"], f"both mails of a check come back, got {self.show()}", 20)
            check(self.post("switch", on=True)[0] == 200, "it is on")
        calm()
        return self


def calm():
    """Amazon as it should be."""
    amazon.update(answer=None, slow=0, most=50000, rate=100, sent=0, standing="HEALTHY", queue=True, off=set())
    main_sql("UPDATE game_mail_accounts SET rest_until = NULL, texts_rest_until = NULL WHERE kind = 'ready'")


class Ours(Writer):
    """A game with an address of ours, whose code writes to its players."""

    def __init__(self, email, name, plan="studio", **more):
        self.panel = Panel(email, plan if plan != "solo" else None)
        self.owner = main_sql(f"SELECT id FROM users WHERE email = '{email}'")
        self.key = {"X-Ansekai-Key": json.loads(call("GET", f"/api/game?id={self.panel.game}", cookie=self.panel.cookie)[2])["game"]["apiKey"]}
        check(call("POST", "/api/game/auth-method", {"gameId": self.panel.game, "method": "email_password", "enabled": True}, cookie=self.panel.cookie)[0] == 200, "players sign in with an email")
        plugin = json.loads(self.panel_call("plugins/create", {"name": "mails", "source": SENDS})[1])["id"]
        check(self.panel_call("plugins/publish", {"pluginId": plugin})[0] == 200, "code that sends mails")
        status, body = self.take(name, **more)
        check(status == 200, f"an address of ours, got {status} {body}")
        self.address = f"{name}@{DOMAIN}"
        self.account = next(item for item in body["accounts"] if item["kind"] == "ready")

    def take(self, name, **more):
        return self.panel.post("ready", {"name": name, "senderName": "Moonfall", "replyTo": "", **more})

    def ready(self):
        status, _, text = call("GET", f"/api/mail/ready?game={self.panel.game}", cookie=self.panel.cookie)
        check(status == 200, f"what the settings show, got {status} {text}")
        return json.loads(text)

    def test_to(self, to, seconds=15, **more):
        """Press the button and wait: the state and why."""
        status, body = self.panel.post("test", {"accountId": self.account["id"], "language": "en", "to": to, **more})
        if status != 201:
            return status, body.get("error")
        ending = time.time() + seconds
        while time.time() < ending:
            state = json.loads(call("GET", f"/api/game/mail/test?id={self.panel.game}&test={body['test']}", cookie=self.panel.cookie)[2])
            if state["state"] != "waiting":
                return state["state"], state["stage"]
            time.sleep(0.05)
        return "waiting", ""

    def filled(self, count, kind="text", proven=True, bounced=0, complained=0, state="sent", to="'k' || n", ago="1 hour"):
        """As if so many mails went out before."""
        main_sql(f"INSERT INTO ready_mails (owner_id, game_id, token, kind, proven, to_key, state, sending_at, created_at, bounced_at, complained_at) SELECT '{self.owner}', '{self.panel.game}', "
                 f"md5(random()::text || n), '{kind}', {str(proven).lower()}, {to}, '{state}', now() - interval '{ago}', now() - interval '{ago}', CASE WHEN n <= {bounced} THEN now() END, "
                 f"CASE WHEN n <= {complained} THEN now() END FROM generate_series(1, {count}) n")

    def proven(self, email, ours=True):
        """A player who proved the address with a mail of ours, or over the server of the developer."""
        token, player = super().proven(email)
        if ours:
            main_sql(f"UPDATE players SET email_sure_at = now() WHERE id = '{player}'")
        return token, player

    def forget(self):
        main_sql(f"DELETE FROM ready_mails WHERE owner_id = '{self.owner}'")
        main_sql(f"UPDATE game_mail_accounts SET rest_until = NULL, texts_rest_until = NULL WHERE game_id = '{self.panel.game}'")

    def last(self, column="state || ' ' || COALESCE(stage, '')"):
        return main_sql(f"SELECT {column} FROM game_mails WHERE game_id = '{self.panel.game}' ORDER BY id DESC LIMIT 1")

    def used(self):
        return int(main_sql(f"SELECT COALESCE(sum(mails), 0) FROM mail_usage WHERE game_id = '{self.panel.game}'"))


def arrived(address, count=1, kind=None, seconds=15):
    wait_for(lambda: len(mails_to(address, kind)) >= count, f"{count} mails to {address}, got {[(mail['to'], mail['tags']) for mail in amazon['mails'][-5:]]} and {amazon['wrong'][-3:]}", seconds)
    return mails_to(address, kind)[-1]


def test_ready_mail_check(admin, path):
    # Nothing goes out before a bounce and a complaint found their way back, and nobody but the admin sees or changes anything
    desk = Desk(admin, path)
    amazon.update(simulate=False)
    early = Panel("ready.early@example.com", "studio")
    check(json.loads(call("GET", f"/api/mail/ready?game={early.game}", cookie=early.cookie)[2]) == {"open": False} and early.post("ready", {"name": "early"}) == (400, {"error": "ready_off"}), "a developer sees nothing of it yet")
    view = desk.show()
    check(view["configured"] and not view["on"] and view["checkedAt"] is None and view["domain"] == DOMAIN, f"set up and off, got {view}")
    check(desk.post("switch", on=True) == (409, {"error": "check_first"}), "it needs a check first")
    for who in ({}, {"cookie": early.cookie}, {"cookie": admin}, {"cookie": early.cookie, "extra": desk.head}):
        check(call("GET", "/api/admin/mail", **who)[0] == 404 and call("POST", "/api/admin/mail/switch", {"on": True}, **who)[0] == 404, f"only the admin, {who}")

    # A queue that says nothing leaves it off
    check(desk.post("check")[0] == 200, "a check begins")
    wait_for(lambda: len(mails_to("complaint@simulator.amazonses.com")) == 1, f"both mails go out, got {amazon['wrong']} {amazon['calls'][-6:]}")
    check(len(mails_to("bounce@simulator.amazonses.com")) == 1 and amazon["mails"][-1]["from"] == f"check@{DOMAIN}" and {"strangers", "checks"} <= set(amazon["tenants"]), "to the two addresses that always come back")
    time.sleep(1)
    check(desk.show()["checkedAt"] is None and desk.post("switch", on=True)[0] == 409, "nothing came back, so it stays off")
    happened(mails_to("bounce@simulator.amazonses.com")[-1], "Bounce")
    wait_for(lambda: desk.show()["check"]["bounce"], "one of them comes back")
    check(desk.show()["checkedAt"] is None, "a bounce alone isn't enough")

    # An account that Amazon looks at, a domain that lost its keys
    amazon.update(simulate=True, domain="PENDING")
    wait_for(lambda: desk.show()["trouble"], "the admin sees what is wrong with the domain")
    check("DKIM" in desk.show()["trouble"], f"in words, got {desk.show()['trouble']}")
    amazon.update(domain="SUCCESS")
    wait_for(lambda: not desk.show()["trouble"], "and when it is well again")
    desk.open()
    check(desk.show()["account"]["day"] == 50000 and not amazon["wrong"], f"every call was signed right, got {amazon['wrong']}")

    # Other settings than the ones that were checked count for nothing
    main_sql("UPDATE site_settings SET ready_mail_checked_for = 'another domain'")
    wait_for(lambda: json.loads(call("GET", f"/api/mail/ready?game={early.game}", cookie=early.cookie)[2]) == {"open": False}, "a check of other settings opens nothing")
    main_sql("UPDATE site_settings SET ready_mail_checked_at = NULL, ready_mail = false")
    desk.open()


def test_ready_mail_names(admin, path):
    # The name before the @: one for a game, nobody else's, and for life once a mail went out
    Desk(admin, path).open()
    one = Ours("ready.names@example.com", "moonfall")
    other = Panel("ready.names.other@example.com", "studio")
    account = one.panel.account(one.address)
    check(account["main"] and account["tested"] and account["kind"] == "ready" and one.panel.page()["ready"] is True, f"it works at once and sends the codes, got {account}")
    told = mail_to(one.panel.email, "security_changed")
    check(told is not None, "the owner hears of it like of every other address")

    for name in ("", "ab", "x" * 33, "a b", "-moon", "moon-", "moon--fall", "a.b", "ümit", "moon@x"):
        check(other.post("ready", {"name": name})[1]["error"] == "invalid_name", f"{name!r} is no name")
    for name in ("support", "my-support", "supp0rt", "billing-team", "ansekai", "anseka1", "team-ansekai", "paypal", "paypa1-moon", "discord", "no-reply", "n0reply", "customersupport", "accountsecurity", "helpcenter"):
        check(other.post("ready", {"name": name})[1]["error"] == "name_reserved", f"{name} could be somebody else")
    check(other.post("ready", {"name": "moonfall"}) == (409, {"error": "name_taken"}), "taken")
    for sender in ("Support", "Ansekai Billing", "PayPal", "Anseka1", "Аnsekai", "Ansékai Support", "ＰａｙＰａｌ"):
        check(other.post("ready", {"name": "steampunk", "senderName": sender})[1]["error"] == "sender_name_closed", f"{sender} says it is somebody else")
    check(other.post("ready", {"name": "steampunk", "senderName": "Steampunk Support"})[0] == 200, "a name that says whose support it is")

    # Until the first mail it may change, and the old one is free at once
    check(one.take("moon-rise")[0] == 200 and other.post("ready", {"name": "moonfall", "senderName": ""})[0] == 200, "another name, and somebody else takes the old one")
    check(one.panel.post("ready", {"name": "steampunk"})[0] == 200, "names go round before anybody got a mail")
    one.address = f"steampunk@{DOMAIN}"
    token, _ = one.register("names.player@example.com")
    check(one.ask("verify", {}, token)[0] == 200 and arrived("names.player@example.com")["from"] == one.address, "a code goes out")
    check(one.ready()["used"] and one.take("moon-rise")[0] == 200 and one.panel.page()["accounts"][0]["address"] == one.address, "from here on the game keeps its name, whatever it asks for")

    # Taken out and back it is the same. An own account can't stand below our domain
    check(one.panel.post("delete", {"accountId": one.panel.account(one.address)["id"]})[0] == 200 and one.panel.page()["accounts"] == [], "taken out")
    check(one.take("anything")[0] == 200 and one.panel.page()["accounts"][0]["address"] == one.address, "and back it is the same address")
    for address in (f"billing@{DOMAIN}", f"a@mail.{DOMAIN}", f"moonfall@{DOMAIN.upper()}"):
        check(one.panel.post("save", form(address))[1]["error"] == "address_of_site", f"{address} is no own account")
    check(one.panel.post("save", form("x@studio.example.com", accountId=one.panel.page()["accounts"][0]["id"]))[1]["error"] == "account_not_found", "and ours turns into none")

    # The name of a deleted game rests, only its developer gets it before
    check(call("POST", "/api/game/delete", {"gameId": one.panel.game, "name": "Mail Game"}, cookie=one.panel.cookie)[0] == 200, "the game goes")
    check(other.post("ready", {"name": "steampunk"})[1] is not None and Panel("ready.names.third@example.com", "studio").post("ready", {"name": "steampunk"}) == (409, {"error": "name_taken"}), "its name rests")
    one.panel.game = json.loads(create_game(one.panel.cookie, "Mail Game")[2])["game"]["id"]
    check(one.panel.post("ready", {"name": "steampunk"})[0] == 200, "and comes back to its developer")

    # The admin takes a name away, nobody gets it again
    desk = Desk(admin, path)
    check(desk.post("name", name="steampunk")[0] == 200 and one.panel.post("ready", {"name": "steampunk"}) == (409, {"error": "name_taken"}) and desk.post("name", name="nobody-has-it") == (404, {"error": "name_not_found"}), "closed for good")


def test_ready_mail_testers(admin, path):
    # On Solo it only sends tests, and only to people who said yes to them
    Desk(admin, path).open()
    solo = Ours("ready.solo@example.com", "solo-moon", "solo")
    friend = "tester.friend@example.com"
    check(solo.ready()["day"] == 0 and not solo.account["main"] and solo.panel.post("main", {"accountId": solo.account["id"]}) == (409, {"error": "only_tests"}), f"no codes on this plan, got {solo.account}")
    check(solo.ask("forgot", {"email": "solo.player@example.com"})[0] == 503, "and a player hears it at once")
    solo.template()
    token, _ = solo.proven("solo.player@example.com")
    check(solo.send(token, template="gift", params={"player": "Mia", "code": "X"})[1] == "mail_off" and solo.send(token, template="gift", params={"player": "Mia", "code": "X"}, **{"from": solo.address})[1] == "mail_off", "nor mails of code")
    check("only sends tests" in solo.logs(), f"the logs say why, got {solo.logs()[-300:]}")

    before = len(amazon["mails"])
    check(solo.test_to(solo.panel.email) == ("sent", "sent"), "a test to the own address, which was proven when the account was made")
    check(solo.test_to(friend) == ("failed", "no_tester") and len(amazon["mails"]) == before + 1, "and to no stranger")

    def testers(route="", who=None, **body):
        status, _, text = call("POST", f"/api/mail/testers{route}", body, cookie=(who or solo.panel).cookie)
        return status, json.loads(text).get("error") or {item["address"]: item["state"] for item in json.loads(text)["testers"]}

    check(testers(address="nobody")[1] == "invalid_address" and testers(address=solo.panel.email)[1] == "own_address" and testers(address=friend) == (201, {solo.panel.email: "confirmed", friend: "invited"}), "an invitation")
    invited = mail_to(friend, "tester_invited")
    text = mail_text(invited)
    check("r***@example.com" in text and solo.panel.email not in text and "Moonfall" not in text and "nothing comes without your yes" in text, f"in our words, without a text of the developer, got {text}")
    link = next(line for line in text.splitlines() if "/api/mail/tester?t=" in line).split()[-1]
    status, page, headers = open_link(link)
    check(status == 200 and "Do you want" in page and "sandbox" not in page and "script-src" not in headers["Content-Security-Policy"] and headers["Cache-Control"] == "no-store", f"a page that asks, got {status}")
    check(solo.test_to(friend) == ("failed", "no_tester"), "opening it is no yes")
    check(open_link(link[:-4] + "0000")[0] == 404 and open_link(link.split("?")[0] + "?t=")[0] == 404, "a changed link is none")
    check("You get test mails" in open_link(link, {"wish": "yes"})[1] and solo.test_to(friend) == ("sent", "sent"), "the button is")
    mail = arrived(friend)
    check(mail["from"] == solo.address and mail["tenant"] == f"u-{solo.owner}" and mail["message"]["List-Unsubscribe"] is None, f"from the address, the button of a mail app only comes over https, got {mail}")

    # Five a day for a tester, a hundred for a developer, and an address is invited once a day by all together
    check([solo.test_to(friend)[0] for _ in range(4)] == ["sent"] * 4 and solo.test_to(friend) == ("failed", "tester_full"), "five a day")
    check(next(item for item in solo.ready()["testers"] if item["address"] == friend)["left"] == 0, "the page says so")
    solo.filled(93, "test")
    check(solo.test_to(solo.panel.email)[0] == "sent" and solo.test_to(solo.panel.email) == ("failed", "tests_full"), f"a hundred of the developer, got {solo.ready()['tests']}")
    solo.forget()
    second = Panel("ready.solo.second@example.com")
    check(testers(who=second, address="tester.shared@example.com")[0] == 201 and testers(address="tester.shared@example.com") == (409, "invited_today") and
          testers(address="tester.shared+2@example.com") == (409, "invited_today"), "one invitation a day, whoever sends it and whatever stands behind a plus")
    codes = [testers(address=f"tester.many{index}@example.com") for index in range(11)]
    check([status for status, _ in codes].count(201) == 9 and codes[-1][1] in ("too_many_testers", "too_many_invites"), f"ten people at most, got {codes[-3:]}")

    # Stopping frees the place. Never again holds for every developer
    check(open_link(link, body=b"List-Unsubscribe=One-Click")[0] == 200 and friend not in {item["address"] for item in solo.ready()["testers"]} and solo.test_to(friend) == ("failed", "no_tester"), "one press of a mail app ends it")
    main_sql(f"UPDATE mail_testers SET invited_at = now() - interval '2 days' WHERE address = '{friend}'")
    main_sql(f"DELETE FROM mail_testers WHERE owner_id = '{solo.owner}' AND address LIKE 'tester.many%'")
    check(testers(address=friend)[0] == 201 and "no more invitations" in open_link(link, {"wish": "never"})[1], "asked again, and never again")
    check(testers(who=second, address=friend) == (409, "tester_refuses"), "by nobody")

    # Answers go to the own address or to a tester, never to a stranger
    check(solo.take("solo-moon", replyTo="stranger@example.com") == (400, {"error": "reply_to_unknown"}) and solo.take("solo-moon", replyTo=solo.panel.email)[0] == 200, "where answers go")
    check(solo.test_to(solo.panel.email)[0] == "sent" and solo.panel.email in str(mails_to(solo.panel.email)[-1]["message"]["Reply-To"]), "it stands in the mail")

    # An own account beside it sends the codes meanwhile
    reset()
    own = solo.panel.save(address="codes@solo.example.com")
    check(solo.panel.test(own)[0] == "sent" and solo.ask("forgot", {"email": "solo.player@example.com"})[0] == 200 and server.wait(2), "an own account beside it")
    check(give_plan(solo.panel.cookie, "studio") == 200 and solo.panel.post("main", {"accountId": solo.account["id"]})[0] == 200 and give_plan(solo.panel.cookie, "solo") == 200, "ours was the main one, and the plan ended")
    main_sql(f"DELETE FROM player_codes WHERE game_id = '{solo.panel.game}'")
    check(solo.ask("forgot", {"email": "solo.player@example.com"})[0] == 200 and server.wait(3), "the codes go out over the own one, no player waits for nothing")


def test_ready_mail_sending(admin, path):
    # Codes and mails of code from an address of ours: what stands in them, what they cost, and that each goes out once
    desk = Desk(admin, path).open()
    game = Ours("ready.sender@example.com", "sender-moon")
    game.template()
    token, _ = game.register("ready.stranger@example.com")
    check(game.ask("verify", {}, token)[0] == 200, "a player asks for a code")
    code = arrived("ready.stranger@example.com", kind="code")
    subject, sender = str(code["message"]["Subject"]), str(code["message"]["From"])
    check(code["tenant"] == "strangers" and "Mail Game" not in subject and "Moonfall" not in sender and "Mail Game" in words_of(code), f"nobody proved the address: no words of the developer on the outside, got {subject} {sender}")
    token, player = game.proven("ready.player@example.com")
    check(game.ask("forgot", {"email": "ready.player@example.com"})[0] == 200, "a player who proved it")
    code = arrived("ready.player@example.com", kind="code")
    check(code["tenant"] == f"u-{game.owner}" and "Mail Game" in str(code["message"]["Subject"]) and "Moonfall" in str(code["message"]["From"]), f"gets the whole design, got {code['message']['Subject']}")

    check(game.send(token, template="gift", params={"player": "Mia", "code": "ABCD"}, key="gift-1") == (True, None), "a mail of code")
    mail = arrived("ready.player@example.com", kind="text")
    check("ABCD" in words_of(mail) and "/api/mail/choices?t=" in words_of(mail) and mail["tags"]["game"] == game.panel.game, "with the choices below it")
    check(game.send(token, template="gift", params={"player": "Mia", "code": "ABCD"}, key="gift-1") == (True, "already_sent"), "once for a key")
    wait_for(lambda: game.used() == 3, f"three mails on the bill, got {game.used()}", 20)
    services = json.loads(call("GET", "/api/costs", cookie=game.panel.cookie)[2])["games"][0]["services"]
    check(services["mails"]["count"] == 3 and abs(services["mails"]["dollars"] - 0.0006) < 1e-9, f"at 20 cents a thousand, got {services}")
    shown = game.ready()
    check(shown["sent"] == 3 and shown["sentHere"] == 3 and shown["day"] == 1000 and shown["textsDay"] == 750, f"the page counts them, got {shown}")
    check(main_sql(f"SELECT count(*) FROM ready_mails WHERE to_key LIKE '%@%' OR why LIKE '%@%'") == "0", "no address is kept on the main")

    main_sql("DELETE FROM ready_blocked")  # The tests before this one left some

    # The mailbox isn't there: nobody writes to it for two weeks. A server that only didn't like this mail says something else
    happened(mail, "Bounce", bounceSubType="General", bouncedRecipients=[{"emailAddress": "ready.player@example.com", "status": "5.7.1"}])
    wait_for(lambda: main_sql(f"SELECT count(*) FROM ready_mails WHERE owner_id = '{game.owner}' AND bounced_at IS NOT NULL") == "1", "a bounce is written down")
    check(main_sql("SELECT string_agg(reason, ' ') FROM ready_blocked") == "returned", "the mailbox stays open for everybody else")
    game.send(token, template="gift", params={"player": "Mia", "code": "2"})
    wait_for(lambda: game.last() == "failed returned", f"this developer waits some days, got {game.last()}")
    main_sql(f"DELETE FROM player_codes WHERE game_id = '{game.panel.game}'")
    check(game.ask("forgot", {"email": "ready.player@example.com"})[0] == 200 and arrived("ready.player@example.com", 2, "code"), "but codes go")
    main_sql("DELETE FROM ready_blocked")
    check(game.send(token, template="gift", params={"player": "Mia", "code": "2"}) == (True, None) and arrived("ready.player@example.com", 2, "text"), "and later all of them")
    happened(mails_to("ready.player@example.com", "text")[-1], "Bounce", bounceSubType="NoEmail")
    wait_for(lambda: main_sql("SELECT count(*) FROM ready_blocked WHERE reason = 'bounced'") == "1", "it is gone")
    game.send(token, template="gift", params={"player": "Mia", "code": "3"})
    wait_for(lambda: game.last() == "failed bounced", f"nothing more goes there, got {game.last()}")
    odd, _ = game.register("ready.player+nobody@example.com")
    main_sql("DELETE FROM ready_blocked")
    check(game.ask("verify", {}, odd)[0] == 200, "somebody types an address with a plus that isn't there")
    happened(arrived("ready.player+nobody@example.com", kind="code"), "Bounce")
    wait_for(lambda: main_sql("SELECT string_agg(reason, ' ') FROM ready_blocked") == "returned", "the mailbox before the plus is closed for nobody")
    main_sql("INSERT INTO ready_blocked (to_key, reason, until) SELECT to_key, 'bounced', now() + interval '1 day' FROM ready_mails WHERE owner_id = '" + game.owner + "' AND kind = 'text' LIMIT 1")
    check(desk.post("mailbox", address="ready.player+x@example.com")[0] == 200 and desk.post("mailbox", address="nobody@example.com") == (409, {"error": "address_not_blocked"}), "the admin opens it again")

    # Somebody calls a mail spam: no more mails of code from this developer, the codes they ask for still come
    angry, _ = game.proven("ready.angry@example.com")
    game.send(angry, template="gift", params={"player": "Al", "code": "4"})
    happened(arrived("ready.angry@example.com", kind="text"), "Complaint")
    wait_for(lambda: main_sql("SELECT count(*) FROM ready_blocked WHERE reason = 'complained'") == "1", "a complaint")
    game.send(angry, template="gift", params={"player": "Al", "code": "5"})
    wait_for(lambda: game.last() == "failed complained", f"no more, got {game.last()}")
    check(game.ask("forgot", {"email": "ready.angry@example.com"})[0] == 200 and arrived("ready.angry@example.com", kind="code"), "but the code")
    check(len({mail["message"]["Message-ID"] for mail in amazon["mails"]}) == len(amazon["mails"]) and not amazon["wrong"], "nothing went out twice")


def test_ready_mail_proof(admin, path):
    # The server a code goes over can read it. So a proof over the mail account of a developer is worth nothing to an address of ours
    Desk(admin, path).open()
    reset()
    game = Ours("ready.proof@example.com", "proof-moon")
    game.template()
    own = game.panel.save(address="own@proof.example.com")
    check(game.panel.test(own)[0] == "sent" and game.panel.post("main", {"accountId": own["id"]})[0] == 200, "codes go over the server of the developer")
    token, _ = game.proven("proof.stranger@example.com", ours=False)
    gift = {"template": "gift", "params": {"player": "Mia", "code": "X"}}
    check(game.send(token, **gift) == (True, None) and game.send(token, **{**gift, "from": game.address}) == (False, "not_verified"), "a mail over that server goes, one of ours doesn't")
    check("needs a code that came from it" in game.logs(), f"the logs say why, got {game.logs()[-300:]}")

    # The code of that server is no proof either when the ticket is one of ours
    main_sql(f"UPDATE game_mail_accounts SET rest_until = NULL WHERE game_id = '{game.panel.game}'")
    check(game.panel.post("main", {"accountId": game.account["id"]})[0] == 200, "ours is the main one")
    status, body = game.ask("verify", {}, token)
    check(status == 200, f"the player may prove it once more, got {status} {body}")
    code = arrived("proof.stranger@example.com", kind="code")
    check(code["tenant"] == "strangers" and "Mail Game" not in str(code["message"]["Subject"]), "that code is one to a stranger, without words of the developer")
    typed = next(line for line in words_of(code).splitlines() if len(line) == 9 and line[4] == " " and line.isupper())
    check(game.ask("confirm", {"ticket": body["ticket"], "code": typed}, token)[0] == 200, "it is the right one")
    check(game.send(token, **{**gift, "from": game.address}) == (True, None) and arrived("proof.stranger@example.com", kind="text"), "and now mails go there")
    check(game.ask("verify", {}, token)[0] == 409, "proven for good")


def test_ready_mail_moves(admin, path):
    # The address follows the plan and the switch, a game with an address of its own beside it goes on
    desk = Desk(admin, path).open()
    reset()
    solo = Ours("ready.moves@example.com", "moves-moon", "solo")
    check(not solo.panel.account(solo.address)["main"] and solo.ask("forgot", {"email": "moves.player@example.com"})[0] == 503, "Solo sends no codes")
    check(give_plan(solo.panel.cookie, "studio") == 200 and solo.panel.account(solo.address)["main"], "with a better plan it does so by itself")
    token, _ = solo.register("moves.player@example.com")
    check(solo.ask("verify", {}, token)[0] == 200 and arrived("moves.player@example.com"), "and a code comes")

    own = solo.panel.save(address="own@moves.example.com")
    check(solo.panel.account(solo.address)["main"] and not solo.panel.account("own@moves.example.com")["main"], "a new account of its own doesn't take the codes away from ours")

    # Off: whoever has an address of its own that was tested goes on with it, everybody else hears that no code comes
    check(desk.post("switch", on=False)[0] == 200, "the admin turns it off")
    main_sql(f"DELETE FROM player_codes WHERE game_id = '{solo.panel.game}'")
    wait_for(lambda: solo.ask("verify", {}, token)[0] == 503, "no ticket for a code that nobody sends")
    check(solo.panel.test(own)[0] == "sent" and solo.ask("verify", {}, token)[0] == 200 and server.wait(2), "the own one takes over")
    check(desk.post("switch", on=True)[0] == 200, "and on again")

    # The name goes while an own address stands beside it: the code that finds out still arrives
    second = Ours("ready.moves.second@example.com", "moves-second")
    beside = second.panel.save(address="own@second.example.com")
    check(second.panel.test(beside)[0] == "sent", "one of its own beside it")
    waits, _ = second.register("moves.waits@example.com")
    before = len(server.mails)
    amazon.update(answer=(429, "TooManyRequestsException", "Maximum sending rate exceeded."))
    line, _ = second.register("moves.line@example.com")
    check(second.ask("verify", {}, waits)[0] == 200 and second.ask("verify", {}, line)[0] == 200, "two codes that Amazon doesn't take yet")
    time.sleep(0.5)
    check(desk.post("switch", on=False)[0] == 200 and server.wait(before + 2), "off, and both codes that waited come over the own one")
    calm()
    check(desk.post("switch", on=True)[0] == 200, "on again")
    late, _ = second.register("moves.late@example.com")
    before = len(server.mails)
    check(desk.post("name", name="moves-second")[0] == 200 and second.ask("verify", {}, late)[0] == 200 and server.wait(before + 1), "the code comes over the own one")
    check(main_sql(f"SELECT bool_or(ours) FROM player_codes WHERE game_id = '{second.panel.game}'") == "f", "and proves nothing to ours")

    # The admin takes the name away: the first code finds out, from then on players hear it at once, or the own address does the work
    check(solo.panel.post("delete", {"accountId": solo.panel.account("own@moves.example.com")["id"]})[0] == 200 and desk.post("name", name="moves-moon")[0] == 200, "the name goes")
    main_sql(f"DELETE FROM player_codes WHERE game_id = '{solo.panel.game}'")
    solo.ask("verify", {}, token)
    wait_for(lambda: solo.ask("forgot", {"email": "moves.player@example.com"})[0] == 503, "players hear that no code comes")
    own = solo.panel.save(address="own@moves.example.com")
    main_sql(f"DELETE FROM player_codes WHERE game_id = '{solo.panel.game}'")
    check(solo.panel.test(own)[0] == "sent" and solo.ask("forgot", {"email": "moves.player@example.com"})[0] == 200 and server.wait(4), "an own one goes on")
    check(solo.take("moves-again")[0] == 200 and solo.panel.account(f"moves-again@{DOMAIN}")["restUntil"] is None, "and another name works at once")

    # A suspended developer writes to nobody new
    main_sql(f"UPDATE users SET status = 'suspended' WHERE id = '{solo.owner}'")
    status, _, text = call("POST", "/api/mail/testers", {"address": "moves.new@example.com"}, cookie=solo.panel.cookie)
    asked = call("POST", "/api/mail/limit", {"wanted": 5000, "purpose": "more"}, cookie=solo.panel.cookie)[0]
    check((status, asked) == (403, 403) and mail_to("moves.new@example.com", "tester_invited", 1) is None, f"no invitation and no request, got {status} {text} {asked}")
    main_sql(f"UPDATE users SET status = 'active' WHERE id = '{solo.owner}'")


def test_ready_mail_limits(admin, path):
    # A day: three quarters for mails of code, the rest for codes, and the last part of that for players with a proven address
    desk = Desk(admin, path).open()
    game = Ours("ready.limits@example.com", "limit-moon")
    game.template()
    token, _ = game.proven("limits.player@example.com")
    gift = {"template": "gift", "params": {"player": "Mia", "code": "X"}}
    game.filled(749)
    check(game.send(token, **gift)[0] and arrived("limits.player@example.com", 1, "text"), "the last one of three quarters")
    game.send(token, **gift)
    wait_for(lambda: game.panel.account(game.address)["textsRestUntil"], "the next one waits, with its time on the page")
    check(game.last("state") == "waiting" and game.last("attempts") == "0" and game.ready()["sent"] == 750, f"and loses no try, got {game.last()}")
    fresh, _ = game.register("limits.fresh@example.com")
    check(game.ask("verify", {}, fresh)[0] == 200 and arrived("limits.fresh@example.com"), "codes go on, also to new addresses")
    game.filled(149, "code", False)
    late, _ = game.register("limits.late@example.com")
    check(game.ask("verify", {}, late)[0] == 200, "ninety percent are gone")
    time.sleep(1.5)
    check(not mails_to("limits.late@example.com") and game.ask("forgot", {"email": "limits.player@example.com"})[0] == 200 and arrived("limits.player@example.com", kind="code"), "a stranger waits, a player with a proven address doesn't")
    game.filled(99, "code")
    before = len(mails_to("limits.player@example.com"))
    main_sql(f"DELETE FROM player_codes WHERE game_id = '{game.panel.game}'")
    game.ask("forgot", {"email": "limits.player@example.com"})
    time.sleep(1.5)
    check(len(mails_to("limits.player@example.com")) == before and game.ready()["sent"] == 1000, f"a full day is full, got {game.ready()['sent']}")

    # Code hears when more wait than can go out in their three days
    game.forget()
    main_sql(f"UPDATE game_mails SET state = 'failed' WHERE game_id = '{game.panel.game}' AND state = 'waiting'")
    main_sql(f"INSERT INTO game_mails (game_id, account_id, type, priority, token, next_at, expires_at) SELECT '{game.panel.game}', '{game.account['id']}', 'custom', 1, md5(n::text), now() + interval '1 hour', now() + interval '1 day' "
             "FROM generate_series(1, 2250) n")
    check(game.send(token, **gift) == (False, "queue_full"), "three days are full")
    wait_for(lambda: "750 mails of code a day and 2250 wait" in game.logs(), f"the logs say the numbers, got {game.logs()[-300:]}")
    main_sql(f"DELETE FROM game_mails WHERE game_id = '{game.panel.game}' AND state = 'waiting'")

    # More on request. The number belongs to the plan it was given on
    def ask(**body):
        status, _, text = call("POST", "/api/mail/limit", body, cookie=game.panel.cookie)
        return status, json.loads(text)

    check(ask(wanted=500, purpose="x")[1]["error"] == "invalid_wanted" and ask(wanted=5000, purpose=" ")[1]["error"] == "invalid_purpose", "more than now, and what for")
    check(ask(wanted=5000, purpose="A season starts")[0] == 201 and ask(wanted=4000, purpose="A season starts soon")[0] == 201 and mail_to("admin@example.com", "mail_limit_requested", 1) is not False, "asked")
    waiting = next(item for item in desk.show()["requests"] if item["userId"] == game.owner)
    check(waiting["wanted"] == 4000 and waiting["purpose"] == "A season starts soon" and game.ready()["request"]["status"] == "pending", f"the last question counts, got {waiting}")
    check(desk.post("decide", userId=game.owner, decision="approve", granted=60000) == (409, {"error": "above_our_own"}) and desk.post("decide", userId=game.owner, decision="approve", granted=1000) == (409, {"error": "not_above_the_plan"}) and
          desk.post("decide", userId=game.owner, decision="approve", granted=3000)[0] == 200, "the admin gives a number")
    check(game.ready()["day"] == 3000 and game.ready()["request"] == {"wanted": 4000, "status": "approved", "granted": 3000} and "3000 mails a day" in mail_text(mail_to(game.panel.email, "mail_limit_decided")), "and the developer hears")
    give_plan(game.panel.cookie, "live")
    check(game.ready()["day"] == 10000, "a better plan has more")
    give_plan(game.panel.cookie, "solo")
    check(game.ready()["day"] == 0, "a smaller one ends it")
    give_plan(game.panel.cookie, "studio")
    check(game.ready()["day"] == 3000 and desk.post("limit", userId=game.owner, perDay=None)[0] == 200 and game.ready()["day"] == 1000, "the admin takes it back")

    # Our own total: from half of it on only small senders go on, at the end codes alone
    game.filled(200)
    amazon.update(sent=26000)
    wait_for(lambda: desk.show()["account"]["sent"] >= 26000, "Amazon tells how much is used")
    check(game.send(token, **gift)[0] and arrived("limits.player@example.com", 2, "text"), "a small one goes on")
    amazon.update(sent=41000)
    wait_for(lambda: desk.show()["account"]["sent"] >= 41000, "four fifths")
    count = len(mails_to("limits.player@example.com", "text"))
    game.send(token, **gift)
    wait_for(lambda: game.ready()["full"], "the page says that it is us")
    time.sleep(1)
    check(len(mails_to("limits.player@example.com", "text")) == count, "mails of code wait")
    main_sql(f"DELETE FROM player_codes WHERE game_id = '{game.panel.game}'")
    codes = len(mails_to("limits.player@example.com", "code"))
    check(game.ask("forgot", {"email": "limits.player@example.com"})[0] == 200 and arrived("limits.player@example.com", codes + 1, "code"), "codes go")
    calm()


def test_ready_mail_trouble(admin, path):
    # Amazon says no, says nothing, or answers after it took the mail
    desk = Desk(admin, path).open()
    game = Ours("ready.trouble@example.com", "trouble-moon")
    game.template()
    token, _ = game.proven("trouble.player@example.com")
    second, _ = game.proven("trouble.second@example.com")  # A player gets ten mails of code a day
    gift = lambda number: game.send(token if number < 8 else second, template="gift", params={"player": "Mia", "code": f"n{number}"})
    got = lambda number: [mail for mail in mails_to("trouble.player@example.com" if number < 8 else "trouble.second@example.com", "text") if f"n{number}\n" in words_of(mail) + "\n"]

    states = lambda: (main_sql(f"SELECT string_agg(state || ' ' || COALESCE(stage, '') || ' ' || attempts || ' ' || round(extract(epoch FROM next_at - now())), ', ' ORDER BY id) FROM game_mails WHERE game_id = '{game.panel.game}' AND state = 'waiting'"),
                      main_sql(f"SELECT rest_until - now(), texts_rest_until - now(), last_stage FROM game_mail_accounts WHERE id = '{game.account['id']}'"))

    # It took the mail and had trouble after that: a mail of code never goes again, a code once more
    amazon.update(after=(500, "InternalFailure", "try later"))
    gift(1)
    wait_for(lambda: game.last() == "unsure no_answer", f"nobody knows, got {game.last()}")
    check(len(got(1)) == 1, "one mail")
    calm()
    check(game.ask("forgot", {"email": "trouble.player@example.com"})[0] == 200 and arrived("trouble.player@example.com", 2, "code"), "a code goes once more")
    wait_for(lambda: game.last() == "unsure no_answer", f"and then no more, got {game.last()}")
    check(len({words_of(mail) for mail in mails_to("trouble.player@example.com", "code")}) == 1, "both say the same")
    main_sql(f"DELETE FROM player_codes WHERE game_id = '{game.panel.game}'")
    amazon.update(after=None)
    calm()
    gift(2)
    wait_for(lambda: got(2), "the next one goes")

    # A mail that Amazon refuses is refused for good, but only when our account and the tenant are fine
    amazon.update(answer=(400, "MessageRejected", "Email address is not verified."), domain="PENDING")
    wait_for(lambda: desk.show()["trouble"], "our own domain has trouble")
    gift(3)
    time.sleep(1.5)
    check(game.last("state") == "waiting", f"no mail is lost for that, got {game.last()}")
    amazon.update(domain="SUCCESS")
    wait_for(lambda: not desk.show()["trouble"], "it is well again")
    calm()
    main_sql(f"UPDATE game_mails SET next_at = now() WHERE game_id = '{game.panel.game}' AND state = 'waiting'")
    wait_for(lambda: got(3), "and the mail goes")
    amazon.update(answer=(400, "MessageRejected", "The content is bad."))
    gift(4)
    wait_for(lambda: game.last() == "failed text", f"this one is really refused, got {game.last()}", 20)
    calm()

    # Too many in a second, and a day that is full over there
    amazon.update(answer=(429, "TooManyRequestsException", "Maximum sending rate exceeded."))
    gift(5)
    time.sleep(1)
    check(game.last("state") == "waiting" and game.last("attempts") == "0", "it waits")
    calm()
    wait_for(lambda: got(5), "and goes", 20)

    # The tenant is gone: it is made again. The first try stops halfway, the next one finds a tenant that is there already and finishes it
    amazon["tenants"].clear()
    amazon.update(halfway=1)
    gift(6)
    wait_for(lambda: got(6), f"made again, got {game.last()} {amazon['tenants']}", 25)
    check(amazon["halfway"] == 0 and len(amazon["tenants"][f"u-{game.owner}"]["resources"]) == 2, "with everything that belongs to it")

    # Amazon stops the developer. Everybody else goes on, and it is over once Amazon says so
    other = Ours("ready.trouble.other@example.com", "calm-moon")
    amazon.update(off={f"u-{game.owner}"})
    gift(7)
    wait_for(lambda: game.ready()["stopped"] == "all", f"stopped, got {game.last()}", 20)
    check(game.ready()["stoppedWhy"] == "amazon" and "Amazon" in mail_text(mail_to(game.panel.email, "ready_mail_stopped")) and game.ask("forgot", {"email": "trouble.player@example.com"})[0] == 503, "the developer hears, and players hear at once that no code comes")
    check(desk.post("stop", userId=game.owner, stopped=False) == (409, {"error": "stopped_by_amazon"}), "the admin can't lift that here")
    free, _ = other.proven("calm.player@example.com")
    check(other.ask("forgot", {"email": "calm.player@example.com"})[0] == 200 and arrived("calm.player@example.com"), "another developer goes on")
    amazon.update(off=set())
    wait_for(lambda: game.ready()["stopped"] is None, "and it goes again by itself", 20)

    # Nobody answers: after three nobody tries for a moment, and then one finds out
    amazon.update(slow=7)
    for number in (8, 9, 10):
        gift(number)
    wait_for(lambda: main_sql(f"SELECT count(*) FROM game_mails WHERE game_id = '{game.panel.game}' AND state = 'unsure'") >= "3", f"each may have arrived, got {states()}", 25)
    began = time.time()
    check(call("GET", "/api/health")[0] == 200 and time.time() - began < 1, "the server goes on")
    calm()
    gift(11)
    ending = time.time() + 20
    while time.time() < ending and not got(11):
        time.sleep(0.2)
    check(got(11), f"it is back, got {states()}")


def test_ready_mail_stops(admin, path):
    # Too many mails come back or are called spam: the developer is held back, everybody is when it gets worse, and strangers can't do it to somebody
    desk = Desk(admin, path).open()
    main_sql("UPDATE site_settings SET ready_mail_counts_from = NULL")
    main_sql("DELETE FROM ready_mails WHERE bounced_at IS NOT NULL AND kind <> 'check'")
    game = Ours("ready.stops@example.com", "stops-moon")
    game.template()
    token, _ = game.proven("stops.player@example.com")
    gift = {"template": "gift", "params": {"player": "Mia", "code": "X"}}
    game.filled(300, complained=2)
    time.sleep(1.2)
    check(game.ready()["stopped"] is None, "two complaints say nothing yet")
    game.filled(5, complained=5, to="'same'")
    wait_for(lambda: game.ready()["stopped"] == "texts" and game.ready()["stoppedWhy"] == "complaints", f"three people do, each counts once, got {game.ready()['stopped']}")
    check("spam" in mail_text(mail_to(game.panel.email, "ready_mail_stopped")) and game.send(token, **gift) == (False, "mail_off") and "stopped" in game.logs(), "the developer hears, and the code")
    check(game.ask("forgot", {"email": "stops.player@example.com"})[0] == 200 and arrived("stops.player@example.com", kind="code"), "codes go on")
    check(desk.post("stop", userId=game.owner, stopped=False)[0] == 200 and game.ready()["stopped"] is None, "the admin lets them go")
    time.sleep(1.2)
    check(game.ready()["stopped"] is None, "what came before doesn't count again")
    check(desk.post("stop", userId=game.owner, stopped=True)[0] == 200 and game.ready()["stopped"] == "all" and game.ask("forgot", {"email": "stops.player@example.com"})[0] == 503, "or stops everything")
    desk.post("stop", userId=game.owner, stopped=False)

    # A stranger types addresses that don't exist into a game: only codes to new addresses wait, and nobody is stopped
    game.forget()
    game.filled(40, "code", False, bounced=12)
    fresh, _ = game.register("stops.fresh@example.com")
    check(game.ask("verify", {}, fresh)[0] == 200, "somebody new asks")
    time.sleep(1.5)
    main_sql(f"DELETE FROM player_codes WHERE game_id = '{game.panel.game}' AND address = 'stops.player@example.com'")
    codes = len(mails_to("stops.player@example.com", "code"))
    check(not mails_to("stops.fresh@example.com") and game.ready()["stopped"] is None and game.ask("forgot", {"email": "stops.player@example.com"})[0] == 200 and arrived("stops.player@example.com", codes + 1, "code"), "a player with a proven address gets the code")

    # The same over many games at once, where no single one stands out
    others = [Ours(f"ready.many{index}@example.com", f"many-moon-{index}") for index in range(3)]
    game.forget()
    others[0].filled(100, "test", bounced=100)
    time.sleep(1)
    check(not desk.show()["holdUnproven"] and not desk.show()["holdTexts"], "tests that come back hold back nobody else")
    main_sql("DELETE FROM ready_mails WHERE kind <> 'check'")
    others[0].filled(100, "code", False, bounced=40)
    time.sleep(1)
    check(not desk.show()["holdUnproven"] and not desk.show()["holdTexts"], "nor do made up addresses in one game")
    others[0].forget()
    for one in others:
        one.filled(200, "code", False, bounced=8, to="'m' || random()::text")
    wait_for(lambda: desk.show()["holdUnproven"], f"together it is too much, got {desk.show()}")
    check(not desk.show()["holdTexts"] and others[0].ready()["stopped"] is None, "nobody is stopped for it")
    check(desk.post("counts")[0] == 200, "the admin looked at them")
    wait_for(lambda: not desk.show()["holdUnproven"], "older ones don't count any more")

    # One mailbox gets no more codes over many games than over one
    main_sql("INSERT INTO ready_mails (owner_id, game_id, token, kind, proven, to_key, state, sending_at) SELECT owner_id, id, md5(random()::text || n), 'code', false, "
             f"(SELECT to_key FROM ready_mails WHERE kind = 'code' AND NOT proven AND game_id = '{others[0].panel.game}' LIMIT 1), 'sent', now() - interval '2 minutes' FROM games, generate_series(1, 11) n WHERE id = '{others[1].panel.game}'")
    for one in [game, *others]:
        one.forget()


def test_ready_mail_nodes(admin, path):
    # A game on another server: its mails go over the main, which asks nobody else who it is and what it may
    desk = Desk(admin, path).open()
    node, url = start_node(0, ANSEKAI_SES_KEY_ID="", ANSEKAI_SES_SECRET="")
    code = forget_member(admin, path, url)
    status, _, text = call("POST", "/api/setup", {"role": "node", "code": code, "name": url, "language": "en", "region": "Europe"}, base=url)
    check(status == 201, f"a node joins, got {status} {text}")

    try:
        email = "ready.far@example.com"
        cookie = new_account(email)
        check(give_plan(cookie, "studio") == 200, "a plan")
        owner = main_sql(f"SELECT id FROM users WHERE email = '{email}'")
        ending = time.time() + 30
        while time.time() < ending:
            status, _, text = call("POST", "/api/games", {"name": "Far Moon", "region": "Europe"}, cookie=cookie)
            if status == 201:
                break
            time.sleep(0.5)
        check(status == 201, f"a game there, got {status} {text}")
        game = json.loads(text)["game"]["id"]
        key = {"X-Ansekai-Key": json.loads(call("GET", f"/api/game?id={game}", cookie=cookie)[2])["game"]["apiKey"]}

        def panel(route, body):
            status, _, text = call("POST", f"/api/game/{route}", {"gameId": game, **body}, cookie=cookie)
            return status, json.loads(text) if text else {}

        status, body = panel("mail/ready", {"name": "far-moon", "senderName": "Far Moon"})
        check(status == 200 and body["accounts"][0]["address"] == f"far-moon@{DOMAIN}" and node_sql(f"SELECT kind || is_main FROM game_mail_accounts WHERE game_id = '{game}'") == "readytrue", f"the name is on the main and the address there, got {status} {body}")
        check(panel("mail/save", form(f"thief@{DOMAIN}")) == (400, {"error": "address_of_site"}), "nobody stands below our domain there either")
        check(panel("auth-method", {"method": "email_password", "enabled": True})[0] == 200, "players")
        status, _, text = call("POST", "/api/players/register", {"email": "far.player@example.com", "password": "a good password"}, extra=key, base=url)
        token = json.loads(text)["token"]
        check(call("POST", "/api/players/verify", {}, extra={**key, "Authorization": f"Bearer {token}"}, base=url)[0] == 200, "a code")
        mail = arrived("far.player@example.com", seconds=20)
        check(mail["from"] == f"far-moon@{DOMAIN}" and mail["tags"]["game"] == game, "it comes over the main")
        wait_for(lambda: node_sql(f"SELECT COALESCE(sum(mails), 0) FROM mail_usage WHERE game_id = '{game}'") == "1", "and is counted at home", 20)
        shown = json.loads(call("GET", f"/api/mail/ready?game={game}", cookie=cookie)[2])
        check(shown["sent"] == 1 and shown["name"] == "far-moon", f"the page of the developer knows it, got {shown}")

        # Nobody outside of the network hands a mail over, and what a stop or a number changes reaches the node
        check(call("POST", "/api/network/mail/send", {"game": game, "token": "x", "kind": "code"})[0] == 404 and call("POST", "/api/network/mail/name", {"game": game, "name": "x"})[0] == 404, "only servers of the network")
        check(desk.post("limit", userId=owner, perDay=2500)[0] == 200 and node_sql(f"SELECT mail_day_limit || mail_day_plan FROM users WHERE id = '{owner}'") == "2500studio", "a number")
        check(desk.post("stop", userId=owner, stopped=True)[0] == 200 and node_sql(f"SELECT mail_stopped FROM users WHERE id = '{owner}'") == "all", "a stop")
        check(call("POST", "/api/players/forgot", {"email": "far.player@example.com"}, extra=key, base=url)[0] == 503, "a player there hears that no code comes")
        check(desk.post("stop", userId=owner, stopped=False)[0] == 200 and call("POST", "/api/players/forgot", {"email": "far.player@example.com"}, extra=key, base=url)[0] == 200, "and goes on")
        check(arrived("far.player@example.com", 2, seconds=20), "with the code")
    finally:
        stop_node(node)
        main_sql(f"UPDATE games SET deleted_at = now(), home_stopped = true WHERE home = '{url}' AND deleted_at IS NULL")
        call("POST", "/api/admin/network/remove", {"name": url, "forget": True}, cookie=admin, extra={"X-Ansekai-Admin": path})
