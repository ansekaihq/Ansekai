"""Alerts of the servers: /api/health, the channels of the admin side and the problems that reach them

A Discord and a Telegram of the tests answer on ALERTS_PORT and keep every message they get.
"""

import http.server
import json
import os
import tempfile
import threading
import time

from harness import *  # noqa: F401,F403

ALERTS_PORT = PORT + 9
NODE_PROXY_PORT = PORT + 48  # The database of a node of the tests, it breaks here
TOKEN = "123456789:AAtestTOKENtestTOKENtestTOKENtest123"
OS_UPDATES = os.path.join(tempfile.mkdtemp(), "os-updates.json")  # What ansekai-os-check would count on the main
received = []
updates = []  # What chats send the bot, the server reads them with getUpdates


class Receiver(http.server.BaseHTTPRequestHandler):
    def log_message(self, *arguments):
        pass

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers.get("Content-Length", "0"))) or b"{}")

        # The bot answers like Telegram: its name, and the messages that wait once each
        if self.path.endswith("/getMe") or self.path.endswith("/getUpdates"):
            result = {"username": "ansekai_test_bot"} if self.path.endswith("/getMe") else [update for update in updates if update["update_id"] >= body.get("offset", 0)]
            answer = json.dumps({"ok": True, "result": result}).encode()
            self.send_response(200)
            self.send_header("Content-Length", str(len(answer)))
            self.end_headers()
            self.wfile.write(answer)
            return

        channel = "discord" if self.path.startswith("/discord") else "telegram" if self.path.startswith(f"/telegram/bot{TOKEN}/") else "other"
        received.append({"channel": channel, "text": body.get("content") or body.get("text") or "", "chat": body.get("chat_id")})
        self.send_response(204 if channel == "discord" else 200)
        self.send_header("Content-Length", "2")
        self.end_headers()
        self.wfile.write(b"{}")


def start_receiver():
    server = http.server.ThreadingHTTPServer(("127.0.0.1", ALERTS_PORT), Receiver)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


def environment():
    return {"ANSEKAI_TELEGRAM_API": f"http://127.0.0.1:{ALERTS_PORT}/telegram", "ANSEKAI_ALERTS_EVERY": "2", "ANSEKAI_OS_UPDATES": OS_UPDATES}


def waited(channel, words, seconds=30):
    ending = time.time() + seconds

    while time.time() < ending:
        for message in received:
            if message["channel"] == channel and words in message["text"]:
                return message

        time.sleep(0.2)

    return None


def test_alerts(admin, path):
    head = {"X-Ansekai-Admin": path}

    def settings(body):
        status, _, text = call("POST", "/api/admin/alerts", body, cookie=admin, extra=head)
        return status, json.loads(text) if text else {}

    # The services that watch from outside ask this
    status, _, text = call("GET", "/api/health")
    check(status == 200 and json.loads(text) == {"status": "ok"}, f"a healthy server says so, got {status} {text}")

    check(call("GET", "/api/admin/alerts", cookie=admin)[0] == 404, "the alerts are on the admin side only")
    check(settings({"telegramToken": "not a token"})[1].get("error") == "invalid_telegram_token", "a token of a bot or nothing")
    check(settings({"discordWebhook": "https://example.com/hook"})[1].get("error") == "invalid_discord_webhook", "a webhook of Discord or nothing")

    status, body = settings({"email": True, "telegramToken": TOKEN, "telegramChat": "-100123", "discordWebhook": f"http://127.0.0.1:{ALERTS_PORT}/discord"})
    check(status == 200 and body["telegram"] and body["discord"] and body["telegramChat"] == "-100123", f"the channels are set, got {status} {body}")
    check(TOKEN not in json.dumps(body), "the token never comes back")

    # A test reaches every channel
    status, _, text = call("POST", "/api/admin/alerts/test", {}, cookie=admin, extra=head)
    sent = json.loads(text)["sent"]
    check(status == 200 and sent.get("telegram") and sent.get("discord"), f"the test reaches Telegram and Discord, got {text}")
    telegram = waited("telegram", "Test")
    check(telegram is not None and telegram["chat"] == "-100123" and waited("discord", "Test") is not None, "both got it")
    check(mail_to("new@ansekai.test", "alert", seconds=15) is not None, "and the admin by email")

    # Security updates of the system go in with releases, one that waits a week is a problem until a release installs it
    def counted(security, days):
        with open(OS_UPDATES + ".part", "w") as file:
            json.dump({"security": security, "since": int(time.time()) - days * 86400 if security else 0}, file)
        os.replace(OS_UPDATES + ".part", OS_UPDATES)

    counted(3, 6)
    time.sleep(5)
    check(not any("security updates wait" in message["text"] for message in received), "updates that wait less than a week are fine")
    counted(3, 8)
    check(waited("discord", "Problem: 3 security updates wait on") is not None, f"a week is told, got {[message['text'] for message in received]}")
    counted(0, 0)
    check(waited("discord", "Resolved: 3 security updates wait on") is not None, "and the release that installed them")
    # A count nobody can read isn't a good one
    open(OS_UPDATES, "w").write("half of")
    check(waited("discord", "can't be counted") is not None, f"a file that isn't a count is told, got {[message['text'] for message in received]}")
    counted(0, 0)

    # A backup that failed, one that stopped coming, and the good one after them; ansekai-backup writes how it ended
    def backed_up(**result):
        os.makedirs(server_environment["ANSEKAI_RELEASE_STATE"], exist_ok=True)
        path_ = f"{server_environment['ANSEKAI_RELEASE_STATE']}/backup.json"
        json.dump(result, open(path_ + ".part", "w"))
        os.replace(path_ + ".part", path_)

    now = int(time.time())
    # The text ends in the middle of a letter once it is cut, the message has to go out all the same
    backed_up(at=now, ok=False, good=now - 3 * 86400, message="x" * 299 + "ğ")
    failed = waited("discord", "Problem: The backup of the database failed on")
    check(failed is not None and "3 days old" in failed["text"], f"a backup that failed is told with the age of the last good one, got {failed}")
    backed_up(at=now, ok=True, good=now, message="")
    check(waited("discord", "Resolved: The backup of the database failed on") is not None, "and the good one after it")
    backed_up(at=now - 4 * 86400, ok=True, good=now - 4 * 86400, message="")
    check(waited("discord", "has no new backup") is not None, "backups that stopped coming are told as well")
    backed_up(at=now, ok=True, good=now, message="")
    check(waited("discord", "Resolved: The database of") is not None, "a new one ends that")
    time.sleep(5)
    # Half a letter in the text made a file no server reads, and the failure stayed untold
    with open(f"{server_environment['ANSEKAI_RELEASE_STATE']}/backup.json", "w") as file:
        file.write('{"at": 1, "ok": false, "good": 1, "message": "half a letter \\udcc4"}')
    check(waited("discord", "How the last backup of the database on") is not None, "a result nobody can read is told")

    # The backup is good and its locked copy failed: that is another problem than a backup that failed
    now = int(time.time())
    backed_up(at=now, ok=True, good=now, message="", copy="it can't be locked (no space left)")
    failed = waited("discord", "Problem: The locked copy of")
    check(failed is not None and "no space left" in failed["text"], f"a copy that failed is told with its reason, got {failed}")
    check(waited("discord", "Resolved: How the last backup of the database on") is not None, "while the backup itself is good")
    backed_up(at=now, ok=True, good=now, message="", copy="")
    check(waited("discord", "Resolved: The locked copy of") is not None, "and the good one after it")
    os.remove(f"{server_environment['ANSEKAI_RELEASE_STATE']}/backup.json")

    # The copies of other servers this one keeps, ansekai-copies writes how they stand
    def kept(servers, at=None):
        path_ = f"{server_environment['ANSEKAI_RELEASE_STATE']}/copies.json"
        json.dump({"at": int(time.time()) if at is None else at, "servers": servers}, open(path_ + ".part", "w"))
        os.replace(path_ + ".part", path_)

    good = {"server": "good.example", "newest": now, "problem": ""}
    kept([good] + [{"server": f"far-{index}.example", "newest": 0, "problem": "none came yet" + "ğ" * 300} for index in range(5)])
    told = waited("discord", "Problem: The copies of far-0.example, far-1.example, far-2.example and 2 more on")
    check(told is not None and "none came yet" in told["text"] and "good.example" not in told["text"], f"copies that need a look are told by the names of their servers, got {told}")
    kept([good])
    check(waited("discord", "Resolved: The copies of far-0.example") is not None, "good ones end that")
    kept([good], now - 7 * 3600)
    check(waited("discord", "doesn't look for new copies of other servers") is not None, "a server that stopped asking is told")
    kept([good])
    check(waited("discord", f"Resolved: {main_sql('SELECT node_name FROM site_settings')} doesn't look for new copies") is not None, "and one that asks again")
    kept([good, "no server", {"problem": 5}, {"problem": "without a name"}])
    check(waited("discord", "Problem: The copies of  on") is not None, "whatever stands in the file, the server goes on")
    kept([good])
    check(waited("discord", "Resolved: The copies of  on") is not None, "and it is over with a good one")
    open(f"{server_environment['ANSEKAI_RELEASE_STATE']}/copies.json", "w").write("half of")
    check(waited("discord", "How the copies that") is not None, "one nobody can read is told")
    os.remove(f"{server_environment['ANSEKAI_RELEASE_STATE']}/copies.json")
    check(waited("discord", "Resolved: How the copies that") is not None, "a server that keeps none has nothing to tell")

    # A node that stops is down until it comes back, the admins hear both
    node, node_url = start_node(0)
    code = forget_member(admin, path, node_url)

    try:
        check(call("POST", "/api/setup", {"role": "node", "code": code, "name": node_url, "language": "en", "region": "Europe"}, base=node_url)[0] == 201,
              "a node joins")

        # A node of the tests before had this name and is down, gossip pings a dead member only every few rounds: the stop below must come
        # after the main saw it back and the alerts closed that problem, a stop before would only go on with the same problem
        def node_alive():
            members = json.loads(call("GET", "/api/admin/network", cookie=admin, extra=head)[2])["members"]
            return any(member["name"] == node_url and member["status"] == "alive" for member in members)

        ending = time.time() + 30

        while time.time() < ending and not node_alive():
            time.sleep(0.25)

        check(node_alive(), "the main sees the node alive")
        time.sleep(5)  # Two rounds of the alerts, ANSEKAI_ALERTS_EVERY is 2 here

        # The node of the tests before may still be told as back, only what comes from here counts
        received.clear()
        stop_node(node)
        down = waited("discord", f"Problem: The server {node_url} is down", seconds=40)
        check(down is not None and down["text"].startswith("Problem"), f"a node that stops is told, got {[message['text'] for message in received]}")
        check(waited("telegram", f"Problem: The server {node_url} is down") is not None, "on Telegram too")

        # A node killed without a shutdown says so when it starts again, through the main
        node, _ = start_node_again(node, 0)
        check(waited("discord", f"Resolved: The server {node_url} is down", seconds=40) is not None, "the node that came back is told too")
        node.kill()
        node.wait()
        node, _ = start_node_again(node, 0)
        check(waited("discord", "started again after it stopped without a shutdown", seconds=40) is not None, "a crash is told when the node starts again")
    finally:
        stop_node(node)


def test_database_alert(admin, path):
    # A node whose database is away tells the main of just that: it knows the name of the main from before, and nothing is lost on the way
    from faultproxy import FaultProxy

    call("POST", "/api/admin/alerts", {"email": True, "discordWebhook": f"http://127.0.0.1:{ALERTS_PORT}/discord"}, cookie=admin, extra={"X-Ansekai-Admin": path})
    proxy = FaultProxy(NODE_PROXY_PORT, 5432)
    node, node_url = start_node(0, DATABASE_URL=f"postgresql://postgres@127.0.0.1:{NODE_PROXY_PORT}/{NODE_DATABASES[0]}")

    try:
        code = forget_member(admin, path, node_url)
        check(call("POST", "/api/setup", {"role": "node", "code": code, "name": node_url, "language": "en", "region": "Europe"}, base=node_url)[0] == 201, "a node joins")
        time.sleep(8)  # Its alerts look at the network once while the database is there

        # Hanging is the harder one: every statement waits for its timeout
        for mode in ("down", "hang"):
            received.clear()
            proxy.set("down")
            proxy.set(mode)
            check(waited("discord", f"PostgreSQL doesn't answer {node_url}", seconds=60) is not None,
                  f"a database that is away ({mode}) is told, got {[message['text'] for message in received]}")
            proxy.set("down")
            proxy.set("up")
            check(waited("discord", f"Resolved: {node_url} says: PostgreSQL doesn't answer", seconds=60) is not None, "and that it is back")
    finally:
        stop_node(node)
        proxy.close()


def test_watchdog():
    # systemd gives a socket and a time, the server tells it while it answers its own /api/health
    import socket
    import tempfile

    folder = tempfile.TemporaryDirectory()
    path = f"{folder.name}/notify"
    listener = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    listener.bind(path)
    listener.settimeout(10)
    node, _ = start_node(0, NOTIFY_SOCKET=path, WATCHDOG_USEC="3000000")

    try:
        heard = []

        for _ in range(2):
            heard.append(listener.recv(100))

        check(heard == [b"WATCHDOG=1", b"WATCHDOG=1"], f"systemd hears the server again and again, got {heard}")
    except socket.timeout:
        check(False, "systemd hears the server")
    finally:
        stop_node(node)
        listener.close()
        folder.cleanup()


def test_telegram(admin, path):
    head = {"X-Ansekai-Admin": path}
    developer = new_account("telegram.developer@example.com")

    # The bot rests while no other server says that this one is the main. The nodes of the tests before are off, so the admin takes them out like in a real network
    for name in main_sql("SELECT name FROM network_members WHERE role = 'node'").split():
        forget_member(admin, path, name)

    call("POST", "/api/admin/alerts", {"telegramToken": TOKEN, "telegramChat": "-100123"}, cookie=admin, extra=head)

    def account(path_, body=None):
        status, _, text = call("POST" if body is not None else "GET", "/api/account" + path_, body, cookie=developer)
        return status, json.loads(text) if text else {}

    check(account("/telegram")[1] == {"available": True, "linked": False, "username": "", "linkedAt": None}, f"the bot is there and nothing is linked, got {account('/telegram')[1]}")
    status, link = account("/telegram/link", {})
    check(status == 200 and link["url"].startswith("https://t.me/ansekai_test_bot?start="), f"a link opens the bot with a code, got {status} {link}")
    code = link["url"].split("start=")[1]

    # A wrong code links nothing, the right one links the chat that sent it
    updates.append({"update_id": 1, "message": {"chat": {"id": 555}, "from": {"username": "dev"}, "text": "/start wrong"}})
    check(waited("telegram", "old or was used") is not None, "a wrong code is answered")
    updates.append({"update_id": 2, "message": {"chat": {"id": 555}, "from": {"username": "dev"}, "text": f"/start {code}"}})
    check(waited("telegram", "Linked.") is not None, "the bot says it linked")
    check(account("/telegram")[1]["linked"] and account("/telegram")[1]["username"] == "dev", "the Account page shows the chat")
    updates.append({"update_id": 3, "message": {"chat": {"id": 556}, "text": f"/start {code}"}})
    check(waited("telegram", "old or was used", 5) is not None and main_sql("SELECT chat_id FROM user_telegram") == "555", "a code links once")

    # What to hear of: the defaults, then a change; numbers out of their range are refused
    status, body = account("/notifications")
    check(body["notifications"]["balance_low"] == {"email": True, "telegram": True, "cents": 500}, f"the defaults, got {body}")
    wanted = body["notifications"]
    wanted["topup"]["telegram"] = False
    wanted["spend_fast"]["curve"] = [0, 500, 400, 800, 1000]
    check(account("/notifications", {"notifications": wanted})[1].get("error") == "invalid_curve", "a curve never goes down")
    wanted["spend_fast"]["curve"] = [0, 250, 500, 750, 1000]
    saved = account("/notifications", {"notifications": wanted})[1]["notifications"]
    check(saved["topup"]["telegram"] is False and saved["spend_fast"]["curve"] == [0, 250, 500, 750, 1000], f"the change is saved, got {saved}")
    status, _, text = call("GET", "/api/billing/spend", cookie=developer)
    check(status == 200 and json.loads(text)["curve"] == [0, 250, 500, 750, 1000] and json.loads(text)["drawn"], f"the panel gets the curve with the month, got {text}")

    # Unlinked from the panel, the chat hears of it
    check(account("/telegram/unlink", {})[0] == 200 and not account("/telegram")[1]["linked"], "the Account page unlinks")
    check(waited("telegram", "Unlinked from the Account page") is not None, "and the chat is told")
