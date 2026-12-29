"""Game jams this server helps: who may join, what it gives and when it ends."""
import http.server
import json
import re
import threading
import time
import urllib.error
import urllib.request

from harness import *  # noqa: F401,F403
from members import wait_for

ITCH_PORT = PORT + 46

# An itch.io of the tests, with the page of one jam
itch = {"down": False, "blocked": False, "asked": []}
JAM_PAGE = """<html><head><title>Winter &amp; Friends Jam - itch.io</title></head><script>new I.ViewJam('#view_jam_1', {"end_date":"%s","id":%d,"voting_end_date":"%s","start_date":"2026-01-01 00:00:00"})</script></html>"""


class FakeItch(http.server.BaseHTTPRequestHandler):
    def answer(self, status, body, kind="application/json"):
        body = body.encode() if isinstance(body, str) else json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        itch["asked"].append(self.path)

        if itch["down"]:
            return self.answer(503, "")

        # Its pages keep some servers off
        if itch["blocked"]:
            return self.answer(403, "<html><title>Just a moment...</title></html>", "text/html")

        if self.path == "/jam/winter-jam":
            days = lambda count: time.strftime("%Y-%m-%d 22:59:59", time.gmtime(time.time() + count * 86400))
            return self.answer(200, JAM_PAGE % (days(60), 77, days(90)), "text/html")

        self.answer(404, "<html><title>404</title></html>", "text/html")

    def log_message(self, *args):
        pass


def start_itch():
    server = http.server.ThreadingHTTPServer(("127.0.0.1", ITCH_PORT), FakeItch)
    threading.Thread(target=server.serve_forever, daemon=True).start()


def ends_in(days):
    return time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(time.time() + days * 86400))


class Desk:
    """What the admin does."""

    def __init__(self, admin, path):
        self.admin, self.head = admin, {"X-Ansekai-Admin": path}

    def post(self, route, body, **more):
        status, _, text = call("POST", f"/api/admin/jams/{route}", body, **{"cookie": self.admin, "extra": self.head, **more})
        return status, json.loads(text) if text else {}

    def save(self, **change):
        body = {"slug": "winter", "name": "Winter Jam", "page": "https://itch.io/jam/winter-jam", "limits": {"loops": 5, "loopTicks": 0, "roomTicks": 32, "rooms": 0}, "seats": 10, "endsAt": ends_in(90), "open": True}
        return self.post("save", {**body, **change})

    def jams(self):
        return json.loads(call("GET", "/api/admin/jams", cookie=self.admin, extra=self.head)[2])

    def members(self, jam):
        return json.loads(call("GET", f"/api/admin/jams/members?id={jam}", cookie=self.admin, extra=self.head)[2])["members"]

    def gift(self, jam, **what):
        """A gift to everybody unless it says something else. Its id, or why there is none."""
        status, body = self.post("gift", {"id": jam, "audience": "all", **what})
        return status, body.get("error") or body["gift"]["id"]

    def gifts(self, jam):
        return {gift["id"]: gift for gift in json.loads(call("GET", f"/api/admin/jams/gifts?id={jam}", cookie=self.admin, extra=self.head)[2])["gifts"]}

    def handed_out(self, jam, gift):
        """How many got a gift, were skipped and failed, once it is with everybody it is for."""
        wait_for(lambda: self.gifts(jam)[gift]["doneAt"] is not None, "the gift is handed out", 40)
        done = self.gifts(jam)[gift]
        return done["given"], done["skipped"], done["failed"]


def join(cookie, slug="winter", code=None):
    status, _, text = call("POST", "/api/jams/join", {"slug": slug, **({"code": code} if code is not None else {})}, cookie=cookie)
    body = json.loads(text)
    return status, body.get("error") or "in"


def mine(cookie):
    return json.loads(call("GET", "/api/jams", cookie=cookie)[2])


def plan_of(cookie, game):
    """The limits of a game as its pages say them: loops at once, ticks of a loop, ticks of a room, rooms."""
    loops = json.loads(call("GET", f"/api/game/loops?id={game}", cookie=cookie)[2])["plan"]
    rooms = json.loads(call("GET", f"/api/game/rooms?id={game}", cookie=cookie)[2])["plan"]
    return loops["maxLoops"], loops["maxTickRate"], rooms["maxTickRate"], rooms["maxRooms"]


SOLO = (1, 5, 8, 5)


def account(cookie):
    return json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]


def make(cookie, name, jam=None, **more):
    """A new game, for a jam when one is named. Its id, or why there is none."""
    status, _, text = call("POST", "/api/games", {"name": name, "jam": jam, **more}, cookie=cookie)
    body = json.loads(text)
    return status, body.get("error") or body["game"]["id"]


def pick(cookie, game, slug):
    """Which jam a game is for, None is the plan."""
    status, _, text = call("POST", "/api/jams/game", {"gameId": game, "slug": slug}, cookie=cookie)
    return status, json.loads(text)


def games_of(cookie):
    """The games by their id, with the name of their jam and whether they are locked."""
    return {game["id"]: (game["jam"], game["locked"]) for game in json.loads(call("GET", "/api/games", cookie=cookie)[2])["games"]}


def start_loops(cookie, game, count, rate=5):
    started = []
    for index in range(count):
        status, _, text = call("POST", "/api/game/loops/create", {"gameId": game, "name": f"loop{index}", "tickRate": rate, "source": "ansekai.tick(function(ctx) end)"}, cookie=cookie)
        check(status == 201, f"a loop, got {status} {text}")
        loop = json.loads(text)["id"]
        call("POST", "/api/game/loops/publish", {"gameId": game, "loopId": loop}, cookie=cookie)
        started.append(call("POST", "/api/game/loops/start", {"gameId": game, "loopId": loop}, cookie=cookie)[0])
    return started


def look_of_a_jam(desk, jam):
    """Its logo and the picture behind it: only the admin sets them, everybody sees them."""
    def put(body, kind="image/png", **more):
        request = urllib.request.Request(f"{BASE}/api/admin/jams/logo?id={more.get('id', jam['id'])}", data=body, method="POST", headers={**PANEL, **desk.head, "Cookie": more.get("cookie", desk.admin), "Content-Type": kind})
        try:
            with urllib.request.urlopen(request, timeout=10) as answer:
                return answer.status, json.loads(answer.read())["jam"]["logo"]
        except urllib.error.HTTPError as error:
            return error.code, json.loads(error.read())["error"]

    public = lambda: json.loads(call("GET", "/api/jam?slug=winter")[2])
    picture = b"\x89PNG\r\n\x1a\n" + bytes(range(256)) * 1500
    check(public()["logo"] is None and call("GET", "/api/jam/logo?slug=winter")[0] == 404, "no logo at first")
    check(put(picture, cookie=new_account("jam.painter@example.com"))[0] == 404 and put(picture, kind="application/x-www-form-urlencoded") == (415, "invalid_logo"), "only the admin sets one, and no form of another site")
    refused = [put(b"<svg onload=alert(1)>", kind="image/svg+xml"), put(picture + bytes(32 * 1024)), put(picture, id="0" * 8)]
    check(refused == [(400, "invalid_logo"), (413, "logo_too_large"), (404, "unknown_jam")], f"a small PNG, JPEG or WebP of a jam there is, got {refused}")
    status, logo = put(picture)
    check(status == 200 and logo == public()["logo"] and logo.startswith("/api/jam/logo?slug=winter&v="), f"then it has one, got {status} {logo}")
    with urllib.request.urlopen(BASE + logo, timeout=10) as answer:
        check(answer.read() == picture and answer.headers["Content-Type"] == "image/png" and answer.headers["X-Content-Type-Options"] == "nosniff" and "sandbox" in answer.headers["Content-Security-Policy"], "the same bytes, and nothing but a picture")
    check(put(picture + b"2")[1] != logo and put(b"") == (200, None) and public()["logo"] is None and call("GET", logo)[0] == 404, "a new one has a new address, and it goes away again")
    check(desk.save(id=jam["id"], scene="moon-base", shown=True)[0] == 200 and public()["scene"] == "moon-base" and desk.save(id=jam["id"], scene="../x") == (400, {"error": "invalid_scene"}), "the picture behind it")


def test_jams(admin, path):
    desk = Desk(admin, path)
    itch.update(down=False, blocked=False, asked=[])

    # The admin makes one: itch.io says what it is, everything is checked
    check(call("GET", "/api/admin/jams", cookie=admin)[0] == 404 and desk.post("save", {}, extra={})[0] == 404 and desk.post("save", {}, cookie=new_account("jam.nobody@example.com"))[0] == 404, "only the admin")
    status, found = desk.post("look", {"page": "https://itch.io/jam/winter-jam?x=1#top"})
    check(status == 200 and found["name"] == "Winter & Friends Jam" and found["slug"] == "winter-jam" and found["endsAt"][:10] == ends_in(90)[:10], f"the page of a jam says what it is, got {found}")
    for page in ("https://itch.io/jam/none", "https://evil.example/jam/winter-jam", "itch.io/jam/../../x", "https://itch.io/jam/", ""):
        check(desk.post("look", {"page": page}) == (400, {"error": "not_a_jam_page"}), f"{page} is no jam")
    check(not any(".." in asked or "x=1" in asked for asked in itch["asked"]), f"only the name of a jam goes to itch.io, got {itch['asked']}")
    wrong = [("invalid_slug", {"slug": "Winter Jam"}), ("invalid_slug", {"slug": "-x"}), ("invalid_name", {"name": " "}), ("invalid_page", {"page": "javascript:alert(1)"}), ("invalid_page", {"page": "https://x.example/\"><b>"}),
             ("not_a_jam_page", {"page": "https://itch.io/profile/x"}), ("invalid_limits", {"limits": {"loops": 21, "loopTicks": 0, "roomTicks": 0, "rooms": 0}}),
             ("invalid_limits", {"limits": {"loops": 1, "loopTicks": 0, "roomTicks": 33, "rooms": 0}}), ("invalid_limits", {"limits": {"loops": -1, "loopTicks": 0, "roomTicks": 0, "rooms": 0}}), ("invalid_limits", {"limits": "x"}),
             ("invalid_seats", {"seats": 0}), ("invalid_seats", {"seats": "9"}), ("invalid_end", {"endsAt": ends_in(-1)}),
             ("invalid_end", {"endsAt": ends_in(1200)}), ("invalid_end", {"endsAt": "2027-02-31T00:00:00Z"}), ("invalid_end", {"endsAt": "infinity"}), ("invalid_end", {"endsAt": "tomorrow"})]
    for error, change in wrong:
        check(desk.save(**change) == (400, {"error": error}), f"{change} is {error}, got {desk.save(**change)}")
    status, body = desk.save()
    jam = body["jam"]
    check(status == 201 and jam["itch"] is True and jam["members"] == 0 and jam["open"] and not jam["over"] and re.fullmatch(r"([A-HJKMNP-Z2-9]{4}-){2}[A-HJKMNP-Z2-9]{4}", jam["code"]), f"a jam, got {jam}")
    check(jam["link"] == f"{PUBLIC}/jam/winter?code={jam['code']}" and desk.save() == (409, {"error": "slug_taken"}), "with its link, which no other has")

    # Anyone with the link reads what it gives, not its code
    status, _, text = call("GET", "/api/jam?slug=winter")
    public = json.loads(text)
    check(status == 200 and public["state"] == "open" and public["limits"]["roomTicks"] == 32 and public["free"]["roomTicks"] == 8 and public["members"] == 0 and jam["code"] not in text and "seats" not in public and "let_in" not in text, f"the public page, got {text}")
    shown = lambda: [(item["name"], item["about"]) for item in json.loads(call("GET", "/api/jams/shown")[2])["jams"]]
    check(shown() == [] and desk.save(id=jam["id"], shown=True, about="Make a game about snow.")[0] == 200 and shown() == [("Winter Jam", "Make a game about snow.")] and jam["code"] not in call("GET", "/api/jams/shown")[2], "the landing names it once the admin says so")
    check(desk.save(id=jam["id"], about="x" * 1300) == (400, {"error": "invalid_about"}) and desk.save(id=jam["id"], about="a\nb") == (400, {"error": "invalid_about"}), "a line about it")
    look_of_a_jam(desk, jam)
    check(call("GET", "/api/jam?slug=other")[0] == 404 and call("GET", "/api/jam?slug=%27")[0] == 404 and call("GET", "/api/jams")[0] == 401, "no other jam, and the list needs an account")

    # The code is the only way in
    anna, ben, cem, dora = (new_account(f"jam.{name}@example.com") for name in ("anna", "ben", "cem", "dora"))
    own = json.loads(create_game(anna, "Anna's Game")[2])["game"]["id"]
    check(plan_of(anna, own) == SOLO and join(anna) == (403, "wrong_code") and join(anna, code="ABCD-EFGH-JKMN") == (403, "wrong_code") and make(anna, "Too Early", "winter") == (404, "unknown_jam") and account(anna)["gameLimit"] == 1, "without it nothing opens")
    check(join(anna, code=jam["code"].lower().replace("-", " ")) == (200, "in") and join(anna) == (200, "in"), "the code, however it is typed, and once more")
    joined = lambda: json.loads(call("GET", "/api/jam?slug=winter")[2])["members"]
    text = call("GET", "/api/jam?slug=winter")[2]
    check(joined() == 1 and "anna" not in text.lower() and "@" not in text, f"everybody sees how many joined and not who, got {text}")
    check("members" not in json.loads(call("GET", "/api/jams/shown")[2])["jams"][0] and "members" not in mine(anna)["jams"][0], "only its own page says it")

    # It gives a place for one game more. The plan and its games stay what they are, only the game in the place has the limits of the jam
    lifted = {"loops": 5, "loopTicks": 5, "roomTicks": 32, "rooms": 5}
    me = account(anna)
    check(me["plan"] == "solo" and me["gameLimit"] == 2 and [(place["slug"], place["name"], place["limits"], place["scene"], place["endsAt"][:10]) for place in me["jamPlaces"]] == [("winter", "Winter Jam", lifted, "moon-base", ends_in(90)[:10])],
          f"a place for one game more, got {me}")
    check(plan_of(anna, own) == SOLO and mine(anna)["jams"][0]["joined"]["game"] is None and mine(anna)["gameLimit"] == 1, "her own game has what Solo gives")
    check(make(anna, "One Too Many") == (403, "game_limit"), "the plan has no more room than before")
    status, game = make(anna, "Snow", "winter")
    check(status == 201 and plan_of(anna, game) == (5, 5, 32, 5) and plan_of(anna, own) == SOLO, f"five loops and rooms with 32 ticks in the game of the jam, the rest like before, got {plan_of(anna, game)}")
    check(games_of(anna) == {own: (None, False), game: ("Winter Jam", False)} and mine(anna)["jams"][0]["joined"]["game"] == {"id": game, "name": "Snow", "locked": False}, f"both are open, got {games_of(anna)}")
    check(make(anna, "Snow Two", "winter") == (409, "jam_place_taken") and make(anna, "Snow Three") == (403, "game_limit") and make(anna, "Snow", "summer") == (404, "unknown_jam"), "and there is no third")
    custom = lambda: account(anna)["custom"]
    check([(jam_of["slug"], jam_of["name"], jam_of["limits"], jam_of["game"]) for jam_of in custom()["jams"]] == [("winter", "Winter Jam", lifted, {"id": game, "name": "Snow"})] and custom()["endsAt"][:10] == ends_in(90)[:10]
          and custom()["plan"] == {"loops": 1, "loopTicks": 5, "roomTicks": 8, "rooms": 5} and account(anna)["jamPlaces"] == [], f"what she has is no plan of the list any more, got {custom()}")
    check(join(ben, code=jam["code"]) == (200, "in"), "another one")

    def rate(owner, of):
        body = {"gameId": of, "name": "fast", "tickRate": 32, "matchSize": 2, "matchWait": 30, "source": "ansekai.tick(function(ctx) end)"}
        status, _, text = call("POST", "/api/game/rooms/templates/create", body, cookie=owner)
        return status, json.loads(text)

    check(rate(anna, own)[0] != 201, "a room of the other game doesn't run that fast")
    template = rate(anna, game)[1]["id"]
    saved = json.loads(call("GET", f"/api/game/room-template?id={game}&templateId={template}", cookie=anna)[2])["template"]
    check(saved["tickRate"] == 32, f"a template keeps its 32 ticks, got {saved['tickRate']}")
    started = start_loops(anna, game, 6)
    check(started == [200] * 5 + [started[5]] and started[5] != 200, f"five loops at once and no sixth, got {started}")

    # Places, closed, a new code
    count = desk.jams()["jams"][0]["members"]
    check(desk.save(id=jam["id"], seats=count)[0] == 200 and join(cem, code=jam["code"]) == (409, "jam_full") and json.loads(call("GET", "/api/jam?slug=winter")[2])["state"] == "full", "no place left")
    check(desk.save(id=jam["id"], open=False)[0] == 200 and join(cem, code=jam["code"]) == (409, "jam_closed") and [item["slug"] for item in mine(anna)["jams"]] == ["winter"] and mine(cem)["jams"] == [], "closed, who is in stays")
    fresh = desk.post("code", {"id": jam["id"]})[1]["jam"]["code"]
    check(desk.save(id=jam["id"])[0] == 200 and fresh != jam["code"] and join(cem, code=jam["code"]) == (403, "wrong_code") and join(cem, code=fresh) == (200, "in"), "the old code stops")

    # Taken out and let in again
    in_it = {member["email"]: member for member in desk.members(jam["id"])}
    everybody = joined()
    check(in_it["jam.anna@example.com"]["game"] == "Snow" and in_it["jam.cem@example.com"]["game"] is None, f"the admin sees who is in, got {in_it}")
    anna_id = in_it["jam.anna@example.com"]["userId"]
    check(desk.post("member", {"id": jam["id"], "userId": anna_id, "removed": True})[0] == 200 and plan_of(anna, game) == SOLO and custom() is None and join(anna, code=fresh) == (409, "removed"), "taken out, she can't come back by herself")
    check(everybody == 3 and joined() == 2, f"and she isn't counted, got {everybody} and {joined()}")
    running = lambda: main_sql(f"SELECT count(*) FROM loops WHERE game_id = '{game}' AND running")
    check(games_of(anna) == {own: (None, False), game: (None, True)} and running() == "0" and account(anna)["gameLimit"] == 1, f"the plan has no room for the game of the jam, so it stops and waits, got {games_of(anna)} {running()}")
    check(desk.post("member", {"id": jam["id"], "userId": anna_id, "removed": False})[0] == 200 and plan_of(anna, game) == (5, 5, 32, 5) and games_of(anna)[game] == ("Winter Jam", False), "let in again, it is open again")
    check(desk.post("delete", {"id": jam["id"]}) == (409, {"error": "has_members"}), "a jam with people in it stays")

    # A change of the jam reaches the games in it, a better plan keeps what it has
    check(desk.save(id=jam["id"], limits={"loops": 2, "loopTicks": 10, "roomTicks": 16, "rooms": 9})[0] == 200, "other limits")
    wait_for(lambda: plan_of(anna, game) == (2, 10, 16, 9), "reach who is in")
    give_plan(anna, "studio")
    check(plan_of(anna, game) == (5, 20, 32, 100) and account(anna)["gameLimit"] == 6 and custom()["jams"][0]["limits"]["loops"] == 5, "Studio has higher limits, the place is still one more")
    give_plan(anna, "live")
    check(custom() is None and account(anna)["gameLimit"] is None and account(anna)["jamPlaces"] == [], "Live has more of everything")
    give_plan(anna, "solo")

    # Before the end a mail, after it the plan
    main_sql(f"UPDATE jam_members SET joined_at = now() - interval '80 days' WHERE jam_id = '{jam['id']}'")
    check(desk.save(id=jam["id"], endsAt=ends_in(6))[0] == 200, "the end comes nearer")
    wait_for(lambda: mail_to("jam.anna@example.com", "jam_ending") is not None, "she hears of it")
    time.sleep(2)
    told = len(code_mails("jam.anna@example.com", "jam_ending"))
    check(told == 1, f"once, got {told}")
    text = mail_text(mail_to("jam.anna@example.com", "jam_ending"))
    check("Snow counts as a game of your plan" in text and "Nothing is deleted" in text and "Snow" not in mail_text(mail_to("jam.cem@example.com", "jam_ending")), f"it says what becomes of her game, got {text}")
    start_loops(anna, own, 1)

    # A short jam has no seven days: who came before the last one hears of it a day before, and who heard already doesn't hear it twice
    short = desk.save(slug="short", name="Short Jam", page="", endsAt=ends_in(0.9))[1]["jam"]
    late = new_account("jam.short@example.com")
    check(join(late, "short", short["code"]) == (200, "in") and join(anna, "short", short["code"]) == (200, "in"), "two in a weekend jam")
    main_sql(f"UPDATE jam_members SET joined_at = now() - interval '1 day' WHERE jam_id = '{short['id']}' AND user_id = (SELECT id FROM users WHERE email = 'jam.short@example.com')")
    main_sql(f"UPDATE jam_members SET told = 7, joined_at = now() - interval '20 days' WHERE jam_id = '{short['id']}' AND user_id = (SELECT id FROM users WHERE email = 'jam.anna@example.com')")
    desk.save(id=short["id"], slug="short", name="Short Jam", page="", endsAt=short["endsAt"])
    wait_for(lambda: mail_to("jam.short@example.com", "jam_ending") is not None, "she hears of the end of a short one")
    check(len(code_mails("jam.anna@example.com", "jam_ending")) == 1, "and nobody twice")
    check(desk.post("member", {"id": short["id"], "userId": next(item["userId"] for item in desk.members(short["id"]) if item["email"] == "jam.anna@example.com"), "removed": True})[0] == 200, "out of that one")

    # A server that stopped after the limits were written goes on with what follows them
    main_sql("UPDATE users SET jams_unsettled = true WHERE email = 'jam.short@example.com'")
    desk.save(id=short["id"], slug="short", name="Short Jam", page="", endsAt=short["endsAt"])
    wait_for(lambda: main_sql("SELECT count(*) FROM users WHERE jams_unsettled") == "0", "nothing is left half done")
    check(desk.post("member", {"id": short["id"], "userId": next(item["userId"] for item in desk.members(short["id"]) if item["email"] == "jam.short@example.com"), "removed": True})[0] == 200 and desk.post("delete", {"id": short["id"]})[0] == 200, "and the short one goes")
    main_sql(f"UPDATE jams SET ends_at = now() + interval '1 second' WHERE id = '{jam['id']}'")
    desk.save(id=jam["id"], endsAt=ends_in(0.00004))
    wait_for(lambda: plan_of(anna, game) == SOLO, "when it is over the plan is all there is")
    # The main looks once a minute, and at once after a change of the admin
    ended = desk.jams()["jams"][0]["endsAt"]
    check(desk.save(id=jam["id"], endsAt=ended)[0] == 200, f"a jam that is over keeps its end, {ended}")
    wait_for(lambda: games_of(anna) == {own: (None, False), game: (None, True)}, "the older game stays open")
    check(plan_of(anna, game) == SOLO and account(anna)["gameLimit"] == 1 and custom() is None and running() == "0" and main_sql(f"SELECT count(*) FROM loops WHERE game_id = '{own}' AND running") == "1", "her own game goes on")
    check(call("POST", "/api/games/keep", {"gameId": game}, cookie=anna)[0] == 200 and games_of(anna) == {own: (None, True), game: (None, False)}, "she picks which one stays open")
    check(pick(anna, own, "winter") == (404, {"error": "unknown_jam"}), "a jam that is over has no place")
    check(joined() == 3, f"how many joined stands there after the end, got {joined()}")
    check(join(dora, code=fresh)[1] == "jam_over", f"nobody joins one that is over, got {join(dora, code=fresh)}")
    check(mine(anna)["jams"][0]["state"] == "over" and mine(dora)["jams"] == [], f"it stands there as over for who was in it, got {mine(anna)['jams']} {mine(dora)['jams']}")

    # A jam needs no page and no limits of its own
    status, body = desk.save(slug="local-jam", name="Local Jam", page="", limits={"loops": 0, "loopTicks": 0, "roomTicks": 0, "rooms": 0})
    local = body["jam"]
    check(status == 201 and local["itch"] is False and join(dora, "local-jam") == (403, "wrong_code") and join(dora, "local-jam", local["code"]) == (200, "in"), "only the code counts there")
    dora_id = desk.members(local["id"])[0]["userId"]
    check(desk.post("member", {"id": local["id"], "userId": dora_id, "removed": True})[0] == 200 and desk.post("delete", {"id": local["id"]})[0] == 200 and [item["slug"] for item in desk.jams()["jams"]] == ["winter"], "an empty jam goes")

    # Only looking a jam up needs itch.io: one that is down or keeps this server off its pages holds back neither the admin nor who joins
    autumn = {"slug": "autumn", "name": "Autumn Jam", "page": "https://itch.io/jam/winter-jam"}
    itch["down"] = True
    check(desk.post("look", {"page": autumn["page"]}) == (503, {"error": "itch_unreachable"}), "itch.io is down")
    itch.update(down=False, blocked=True, asked=[])
    check(desk.post("look", {"page": autumn["page"]}) == (409, {"error": "itch_blocked"}), "it can't be looked up")
    itch["asked"].clear()
    status, body = desk.save(**autumn)
    check(status == 201 and body["jam"]["itch"] is True and body["jam"]["page"] == autumn["page"], f"typed by hand it is there with its page, got {status} {body}")
    check(join(dora, "autumn", body["jam"]["code"]) == (200, "in") and itch["asked"] == [], f"and people join, without a word to itch.io, got {itch['asked']}")
    itch["blocked"] = False
    main_sql("UPDATE jams SET itch_jam_id = 77 WHERE slug = 'autumn'")
    number = lambda: main_sql("SELECT COALESCE(itch_jam_id::text, 'none') FROM jams WHERE slug = 'autumn'")
    check(desk.save(id=body["jam"]["id"], **{**autumn, "about": "New words."})[0] == 200 and number() == "77" and desk.save(id=body["jam"]["id"], **{**autumn, "page": ""})[0] == 200 and number() == "none", "what an older version knows about the page goes with the page")

    eve = new_account("jam.eve@example.com")
    check([join(eve, "winter", "x")[1] for _ in range(11)][-1] == "too_many_requests", "nobody guesses a code")


def test_jam_places(admin, path):
    """Several jams at once: each has a place of its own, and the owner picks for every game which one it is for."""
    desk = Desk(admin, path)
    made = {}
    for slug, limits in (("small", {"loops": 5, "loopTicks": 0, "roomTicks": 32, "rooms": 0}), ("big", {"loops": 10, "loopTicks": 20, "roomTicks": 64, "rooms": 0}), ("plain", {"loops": 0, "loopTicks": 0, "roomTicks": 0, "rooms": 0})):
        status, body = desk.save(slug=slug, name=f"The {slug.title()} Jam", page="", limits=limits, seats=50)
        check(status == 201, f"the jam {slug}, got {status} {body}")
        made[slug] = body["jam"]

    def come(email, *slugs):
        cookie = new_account(email)
        for slug in slugs:
            check(join(cookie, slug, made[slug]["code"]) == (200, "in"), f"{email} is in {slug}")
        return cookie

    small, big = (5, 5, 32, 5), (10, 20, 64, 5)
    detail = lambda cookie, game: game_detail(cookie, game)
    free = lambda cookie: [place["slug"] for place in account(cookie)["jamPlaces"]]

    # A game that was there before the jams goes into one, and the plan has room again
    fay = new_account("places.fay@example.com")
    old = make(fay, "Old Game")[1]
    check(pick(fay, old, "small") == (404, {"error": "unknown_jam"}) and detail(fay, old)["jam"] is None and detail(fay, old)["jams"] == [] and detail(fay, old)["planFull"] is True, "nobody is in a jam by asking for it")
    for slug in made:
        check(join(fay, slug, made[slug]["code"]) == (200, "in"), f"she is in {slug}")
    check(account(fay)["gameLimit"] == 4 and free(fay) == ["small", "big", "plain"] and [place["limits"]["loops"] for place in account(fay)["jamPlaces"]] == [5, 10, 1], f"three places with limits of their own, got {account(fay)['jamPlaces']}")
    check(pick(fay, old, "small") == (200, {"jam": "small"}) and plan_of(fay, old) == small, f"it has the limits of the one it is in and not the best of all, got {plan_of(fay, old)}")
    seen = detail(fay, old)
    check(seen["jam"] == "small" and [(jam["slug"], jam["game"]) for jam in seen["jams"]] == [("small", {"id": old, "name": "Old Game"}), ("big", None), ("plain", None)] and seen["planLimits"]["loops"] == 1 and seen["planFull"] is False,
          f"its settings say so, got {seen['jam']} {seen['jams']}")
    status, new = make(fay, "New Game")
    check(status == 201 and plan_of(fay, new) == SOLO and make(fay, "Another") == (403, "game_limit"), "the place in the plan is free for another one")

    # From one jam straight into another: more at once, and less at once
    check(pick(fay, old, "big") == (200, {"jam": "big"}) and plan_of(fay, old) == big and free(fay) == ["small", "plain"], "the limits of the other one")
    check(start_loops(fay, old, 8, 20) == [200] * 8, "eight loops fit there")
    check(pick(fay, old, "small") == (200, {"jam": "small"}) and main_sql(f"SELECT count(*), max(tick_rate) FROM loops WHERE game_id = '{old}' AND running") == "5|5", "back in the small one three of them stop and the others slow down")

    # The plan is full, so nothing goes back to it and nothing changes
    check(pick(fay, old, None) == (409, {"error": "game_limit", "game": None}) and plan_of(fay, old) == small, "no room in the plan")
    status, third = make(fay, "Third Game", "big")
    check(status == 201 and plan_of(fay, third) == big, "a third game in the big one")
    check(pick(fay, old, "big") == (409, {"error": "game_limit", "game": {"id": third, "name": "Third Game"}}), "the game in that place would have to go back, and it is named")
    check(games_of(fay) == {old: ("The Small Jam", False), new: (None, False), third: ("The Big Jam", False)} and plan_of(fay, third) == big and plan_of(fay, old) == small, f"everything is where it was, got {games_of(fay)}")
    check(pick(fay, new, "big") == (200, {"jam": "big"}) and games_of(fay) == {old: ("The Small Jam", False), new: ("The Big Jam", False), third: (None, False)} and plan_of(fay, new) == big and plan_of(fay, third) == SOLO,
          "a game of the plan changes places with it")
    check(pick(fay, new, "big") == (200, {"jam": "big"}), "where it is already nothing happens")

    # A jam without limits of its own still has its place. Deleting a game frees it
    fay2 = come("places.fay2@example.com", "plain")
    alone, extra = make(fay2, "Alone")[1], make(fay2, "Extra", "plain")
    check(extra[0] == 201 and plan_of(fay2, extra[1]) == SOLO and games_of(fay2) == {alone: (None, False), extra[1]: ("The Plain Jam", False)}, "one game more with what the plan gives")
    check(call("POST", "/api/game/delete", {"gameId": extra[1], "name": "Extra"}, cookie=fay2)[0] == 200 and free(fay2) == ["plain"] and make(fay2, "Extra Again", "plain")[0] == 201, "a deleted game leaves its place")
    check(call("POST", "/api/game/delete", {"gameId": alone, "name": "Alone"}, cookie=fay2)[0] == 200 and pick(fay2, alone, "plain") == (404, {"error": "game_not_found"}), "and a deleted one goes nowhere")

    # Over the limit of the plan already: a locked game goes into a place and opens
    gus = new_account("places.gus@example.com")
    give_plan(gus, "studio")
    first, second, last = (make(gus, name)[1] for name in ("First", "Second", "Last"))
    give_plan(gus, "solo")
    main_sql(f"UPDATE games SET locked_at = now() WHERE id IN ('{second}', '{last}')")
    check(join(gus, "small", made["small"]["code"]) == (200, "in") and detail(gus, second)["planFull"] is True, "three games on Solo")
    check(pick(gus, second, "small") == (200, {"jam": "small"}) and games_of(gus) == {first: (None, False), second: ("The Small Jam", False), last: (None, True)} and plan_of(gus, second) == small, f"it is open, got {games_of(gus)}")
    check(pick(gus, last, "small") == (200, {"jam": "small"}) and games_of(gus) == {first: (None, False), second: (None, True), last: ("The Small Jam", False)}, "changing places adds none to the plan")
    check(pick(gus, last, None) == (409, {"error": "game_limit", "game": None}), "going back would")

    # Who may ask
    check(call("POST", "/api/jams/game", {"gameId": old, "slug": "big"})[0] == 401 and pick(gus, old, "small") == (404, {"error": "game_not_found"}) and call("POST", "/api/jams/game", {"gameId": last}, cookie=gus)[0] == 400
          and call("POST", "/api/jams/game", {"gameId": last, "slug": 5}, cookie=gus)[0] == 400 and pick(gus, last, "big") == (404, {"error": "unknown_jam"}), "only its owner, and only into a jam the account is in")
    main_sql("UPDATE users SET status = 'suspended' WHERE email = 'places.gus@example.com'")
    check(pick(gus, second, "small")[0] == 403 and make(gus, "Held", "small")[0] == 403, "not a held account")
    main_sql("UPDATE users SET status = 'active' WHERE email = 'places.gus@example.com'")  # The tests after this one count who is held

    # Many at once: a place takes one game, and the plan never more than it has room for
    def at_once(*jobs):
        results = [None] * len(jobs)

        def run(index):
            results[index] = jobs[index]()

        threads = [threading.Thread(target=run, args=(index,)) for index in range(len(jobs))]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        return results

    hal = come("places.hal@example.com", "small")
    results = at_once(*[lambda index=index: make(hal, f"Race {index}", "small") for index in range(8)])
    check(sorted(status for status, _ in results) == [201] + [409] * 7 and len(games_of(hal)) == 1, f"one of eight takes the place, got {results}")

    # The last place of a jam: one of two gets it, and the same account twice at once is in both times
    status, body = desk.save(slug="narrow", name="The Narrow Jam", page="", seats=1)
    last, slow = new_account("places.last@example.com"), new_account("places.slow@example.com")
    results = at_once(*[lambda: join(last, "narrow", body["jam"]["code"]) for _ in range(6)])
    check(results == [(200, "in")] * 6 and join(slow, "narrow", body["jam"]["code"]) == (409, "jam_full"), f"in, however often it asks, got {results}")

    ida = come("places.ida@example.com", "small", "big")
    here, there = make(ida, "Here", "small")[1], make(ida, "There", "big")[1]
    results = at_once(lambda: pick(ida, here, None), lambda: pick(ida, there, None))
    check(sorted(status for status, _ in results) == [200, 409] and sorted(jam or "" for jam, _ in games_of(ida).values()) in (["", "The Big Jam"], ["", "The Small Jam"]), f"one place in the plan, got {results} {games_of(ida)}")
    results = at_once(lambda: pick(ida, here, "small"), lambda: pick(ida, there, "small"), lambda: pick(ida, here, "big"), lambda: pick(ida, there, "big"))
    limits = {"The Small Jam": small, "The Big Jam": big, None: SOLO}
    now = games_of(ida)
    check(all(status in (200, 409) for status, _ in results) and len([jam for jam, _ in now.values() if jam is None]) <= 1 and not any(locked for _, locked in now.values()) and all(plan_of(ida, game) == limits[jam] for game, (jam, _) in now.items()),
          f"each game has the limits of the place it ended up in, got {results} {now}")

    # The admin takes somebody out of one jam, the other one goes on
    jay = come("places.jay@example.com", "small", "big")
    one, two = make(jay, "One", "small")[1], make(jay, "Two", "big")[1]
    jay_id = next(member["userId"] for member in desk.members(made["small"]["id"]) if member["email"] == "places.jay@example.com")
    check(desk.post("member", {"id": made["small"]["id"], "userId": jay_id, "removed": True})[0] == 200 and games_of(jay) == {one: (None, False), two: ("The Big Jam", False)} and plan_of(jay, one) == SOLO and plan_of(jay, two) == big,
          "her game goes back to the plan, which has room for it")
    check(pick(jay, one, "small") == (404, {"error": "unknown_jam"}), "and not into that place again")


def test_jam_sign_up(admin, path):
    """Who makes an account with the link of a jam is in it at once, with pre-registration on and off."""
    desk = Desk(admin, path)
    settings = {"language": "en", "public": True, "landing": True, "signIn": True, "signUp": True}
    doors = lambda **change: desk.save(**{"slug": "doors", "name": "Doors Jam", "page": "", **change})
    status, body = doors(seats=3)
    check(status == 201, f"a jam, got {status} {body}")
    jam, code = body["jam"]["id"], body["jam"]["code"]
    link = {"jam": "doors", "jamCode": code}

    def first_step(email):
        """The ticket of a sign up and the code from its mail."""
        before = len(code_mails(email, "sign_up_code"))
        status, _, text = call("POST", "/api/auth/register", {"email": email, "password": "a good password", "acceptTerms": True})
        return {"ticket": json.loads(text)["code"]["ticket"], "code": new_code(email, "sign_up_code", before)}

    def register(email, **more):
        status, headers, _ = call("POST", "/api/auth/register/code", {**first_step(email), **more})
        return status, session_cookie(headers)

    def google(person, slug=None, jam_code=code):
        """A sign in with Google that came from the page of a jam. Where it ends and the session."""
        google_claims.clear()
        google_claims.update(iss="https://accounts.google.com", aud=CLIENT_ID, exp=int(time.time()) + 600, sub=f"g-{person}", email=f"{person}@example.com", email_verified=True, name="Google Jammer")
        status, headers, _ = call("GET", f"/api/auth/google?jam={slug}&jamCode={jam_code}" if slug else "/api/auth/google")
        kept = "; ".join(line.split(";")[0] for line in headers.get_all("Set-Cookie"))
        state = re.search(r"state=([0-9a-f]+)", headers["Location"]).group(1)
        status, headers, _ = call("GET", f"/api/auth/google/callback?state={state}&code=good", cookie=kept)
        return headers["Location"], session_cookie(headers)

    def in_it(cookie, slug="doors"):
        """Has the account a place in the jam, without having pressed Join."""
        return next((item["joined"] is not None for item in mine(cookie)["jams"] if item["slug"] == slug), False)

    members = lambda: json.loads(call("GET", "/api/jam?slug=doors")[2])["members"]
    check(call("POST", "/api/admin/settings", {**settings, "preRegistration": True}, cookie=admin, extra=desk.head)[0] == 200, "accounts wait for the admin")

    try:
        check(register("doors.wait@example.com")[0] == 202 and register("doors.wrong@example.com", jam="doors", jamCode="AAAA-AAAA-AAAA")[0] == 202 and register("doors.other@example.com", jam="none", jamCode=code)[0] == 202, "without the right code they wait")
        status, cookie = register("doors.in@example.com", **link)
        check(status == 201 and in_it(cookie) and members() == 1 and [place["slug"] for place in account(cookie)["jamPlaces"]] == ["doors"], f"with it the account is there and in the jam, got {status} {members()}")
        check(join(cookie, "doors", code) == (200, "in") and members() == 1, "Join has nothing to add")
        status, cookie = register("doors.wait@example.com", **link)
        waiting = json.loads(call("GET", "/api/admin/pre-registrations?status=pending", cookie=admin, extra=desk.head)[2])["requests"]
        check(status == 201 and in_it(cookie) and "doors.wait@example.com" not in [item["email"] for item in waiting], "one that waited comes in too, and waits no more")
        turned = next(item["id"] for item in waiting if item["email"] == "doors.wrong@example.com")
        call("POST", "/api/admin/pre-registrations/decide", {"id": turned, "decision": "reject"}, cookie=admin, extra=desk.head)
        check(register("doors.wrong@example.com", **link)[0] == 403 and members() == 2, "who was turned away stays out")

        # Google the same way, back on the page of the jam
        check("pre_registration_pending" in google("doors.google")[0], "without the jam it waits")
        where, cookie = google("doors.google", "doors")
        check(where == f"{PUBLIC}/jam/doors?code={code}" and in_it(cookie) and members() == 3, f"with it the account is there and in the jam, got {where} {members()}")
        status, headers, _ = call("GET", "/api/auth/google")
        state = re.search(r"state=([0-9a-f]+)", headers["Location"]).group(1)
        status, headers, _ = call("GET", f"/api/auth/google/callback?state={state}&code=good", cookie=f"ansekai_oauth_state={state}; ansekai_jam=https://evil.example.{code}")
        check(headers["Location"] == PUBLIC + "/dashboard", "a jam that looks like none leads nowhere else")

        # Three places are three accounts. Another place, or one that somebody left, is one more, and a new code is none
        check(register("doors.late@example.com", **link)[0] == 202 and "pre_registration_pending" in google("doors.full", "doors")[0] and members() == 3, "the code makes as many accounts as there are places")
        check(doors(id=jam, seats=4)[0] == 200 and register("doors.late@example.com", **link)[0] == 201 and members() == 4, "with another place it makes one more")
        link["jamCode"] = desk.post("code", {"id": jam})[1]["jam"]["code"]
        check("letIn" not in desk.jams()["jams"][0] and register("doors.last@example.com", jam="doors", jamCode=code)[0] == 202 and register("doors.last@example.com", **link)[0] == 202, "a new code ends the old one and opens no place")
        gone = next(member["userId"] for member in desk.members(jam) if member["email"] == "doors.late@example.com")
        check(desk.post("member", {"id": jam, "userId": gone, "removed": True})[0] == 200 and register("doors.last@example.com", **link)[0] == 201 and members() == 4, "somebody else has the place of one that was taken out")

        # Eight at the same moment and three places: three accounts, each with its place, and the others wait
        check(doors(id=jam, seats=7)[0] == 200, "three more places")
        crowd = [f"doors.crowd{number}@example.com" for number in range(8)]
        steps = [first_step(email) for email in crowd]
        results = [None] * len(crowd)

        def finish(index):
            results[index] = call("POST", "/api/auth/register/code", {**steps[index], **link})[0]

        threads = [threading.Thread(target=finish, args=(index,)) for index in range(len(crowd))]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        made = main_sql(f"SELECT count(*) || ' ' || count(m.user_id) FROM users u LEFT JOIN jam_members m ON m.user_id = u.id AND m.jam_id = '{jam}' WHERE u.email LIKE 'doors.crowd%'")
        check(sorted(results) == [201] * 3 + [202] * 5 and made == "3 3" and members() == 7, f"as many accounts as places, and none without one, got {results} {made} {members()}")
    finally:
        check(call("POST", "/api/admin/settings", {**settings, "preRegistration": False}, cookie=admin, extra=desk.head)[0] == 200, "everybody again")

    # Without pre-registration everybody gets an account, and the link gives its place with it as long as there is one
    status, cookie = register("doors.none@example.com", **link)
    check(status == 201 and not in_it(cookie) and members() == 7, "a full jam keeps nobody from an account")
    check(doors(id=jam, seats=20)[0] == 200 and join(cookie, "doors", link["jamCode"]) == (200, "in"), "and later there is room")
    status, cookie = register("doors.off@example.com", **link)
    check(status == 201 and in_it(cookie) and members() == 9, f"in at once, got {status} {members()}")
    check(not in_it(register("doors.old@example.com", jam="doors", jamCode=code)[1]) and not in_it(register("doors.plain@example.com")[1]) and members() == 9, "not with an old code, and not without one")
    where, cookie = google("doors.off.google", "doors", link["jamCode"])
    check(where == f"{PUBLIC}/jam/doors?code={link['jamCode']}" and in_it(cookie) and members() == 10, f"with Google too, got {where} {members()}")

    # Who has an account already comes to the page of the jam and presses Join
    other = desk.save(slug="windows", name="Windows Jam", page="")[1]["jam"]["code"]
    where, cookie = google("doors.off.google", "windows", other)
    check(where == f"{PUBLIC}/jam/windows?code={other}" and not in_it(cookie, "windows") and join(cookie, "windows", other) == (200, "in"), f"an account that was there before joins by itself, got {where}")


def test_jam_gifts(admin, path):
    """What the admin gives the people of a jam: to each of them once, whatever happens in between, with one mail about it."""
    desk = Desk(admin, path)
    save = lambda **change: desk.save(**{"slug": "gifts", "name": "Gift Jam", "page": "", "seats": 50, "endsAt": ends_in(30), **change})
    status, body = save()
    check(status == 201, f"a jam, got {status} {body}")
    jam, code = body["jam"]["id"], body["jam"]["code"]
    email = lambda name: f"gifts.{name}@example.com"
    people = {name: new_account(email(name)) for name in ("ann", "ben", "cem", "dan", "eve", "fay")}
    ids = {name: account(cookie)["id"] for name, cookie in people.items()}

    def hold(name, status):
        return call("POST", "/api/admin/users/hold", {"userId": ids[name], "status": status}, cookie=admin, extra=desk.head)[0]

    def mails_about(name):
        """Every mail about a plan or a gift, sent or in line."""
        return main_sql(f"SELECT COALESCE(string_agg(template, ',' ORDER BY id), '') FROM mail_outbox WHERE to_address = '{email(name)}' AND template IN ('jam_gift', 'plan_changed')")

    # Ann has a game in the jam, Cem a better plan already, Dan is banned, Eve was taken out and Fay never came
    for name in ("ann", "ben", "cem", "dan", "eve"):
        check(join(people[name], "gifts", code) == (200, "in"), f"{name} is in")
    check(make(people["ann"], "Gift Game", "gifts")[0] == 201, "a game in the jam")
    give_plan(people["cem"], "live")
    check(hold("dan", "banned") == 200 and desk.post("member", {"id": jam, "userId": ids["eve"], "removed": True})[0] == 200, "one is banned, one is out")
    plans = lambda: [account(people[name])["plan"] for name in ("ann", "ben", "cem", "eve")]

    # Only the admin, and every field is looked at
    month = {"plan": "studio", "months": 1}
    check(call("GET", f"/api/admin/jams/gifts?id={jam}", cookie=admin)[0] == 404 and desk.post("gift", {"id": jam, "audience": "all", **month}, extra={})[0] == 404
          and desk.post("gift", {"id": jam, "audience": "all", **month}, cookie=people["ann"])[0] == 404 and desk.post("gift/cancel", {}, cookie=people["ann"])[0] == 404, "only the admin")
    one = {"audience": "one", **month}
    wrong = [(400, "invalid_gift", {}), (400, "invalid_gift", {**month, "cents": 500}), (400, "invalid_gift", {"plan": "solo", "months": 1}), (400, "invalid_gift", {"plan": "unlimited", "months": 1}), (400, "invalid_gift", {"plan": "gold", "months": 1}),
             (400, "invalid_gift", {"plan": "studio"}), (400, "invalid_gift", {"plan": "studio", "months": 0}), (400, "invalid_gift", {"plan": "studio", "months": 25}), (400, "invalid_gift", {"plan": "studio", "months": "3"}), (400, "invalid_gift", {"plan": "studio", "months": 1.5}),
             (400, "invalid_amount", {"cents": 99}), (400, "invalid_amount", {"cents": 100001}), (400, "invalid_amount", {"cents": "500"}), (400, "invalid_amount", {"cents": -500}),
             (400, "invalid_audience", {**month, "audience": "nobody"}), (400, "invalid_audience", one), (400, "invalid_audience", {**month, "userId": ids["ann"]}), (400, "invalid_audience", {**one, "userId": ids["ann"], "atEnd": True}),
             (400, "invalid_request", {**month, "atEnd": "yes"}), (404, "unknown_member", {**one, "userId": ids["fay"]}), (404, "unknown_member", {**one, "userId": ids["eve"]}), (404, "unknown_member", {**one, "userId": "x"})]
    for status, error, what in wrong:
        got = desk.gift(jam, **what)
        check(got == (status, error), f"{what} is {error}, got {got}")
    check(desk.gift(ids["ann"], **month) == (404, "unknown_jam") and desk.gifts(jam) == {} and plans() == ["solo", "solo", "live", "solo"], "nothing of that gave anything")

    # Everybody: a plan that isn't above the one somebody has is no gift, and a banned account gets none
    status, first = desk.gift(jam, **month)
    check(status == 201 and desk.handed_out(jam, first) == (2, 2, 0) and plans() == ["studio", "studio", "live", "solo"], f"two get it, got {status} {desk.gifts(jam)} {plans()}")
    until = main_sql(f"SELECT to_char(ends_at AT TIME ZONE 'UTC', 'YYYY-MM-DD') FROM plan_gifts WHERE user_id = '{ids['ben']}'")
    mail = mail_to(email("ben"), "jam_gift")
    check(mail is not None and mail["subject"] == "A gift for Gift Jam" and "1 month of Studio" in mail_text(mail) and until in mail_text(mail), f"the mail says what and until when, got {mail and mail_text(mail)}")
    check([mails_about(name) for name in people] == ["jam_gift", "jam_gift", "", "", "", ""], f"one mail each and none to the others, got {[mails_about(name) for name in people]}")
    check(desk.gift(jam, **month) == (409, "same_gift") and len(desk.gifts(jam)) == 1, "the same once more at the same moment is a button that was pressed twice")

    # Only who has a game in the jam, then one person: a gift of the plan that runs goes on after it
    check(desk.handed_out(jam, desk.gift(jam, plan="live", months=1, audience="game")[1]) == (1, 0, 0) and plans() == ["live", "studio", "live", "solo"], f"only Ann made something, got {plans()}")
    alone = desk.gift(jam, plan="studio", months=3, audience="one", userId=ids["ben"])[1]
    check(desk.handed_out(jam, alone) == (1, 0, 0) and desk.gifts(jam)[alone]["person"]["email"] == email("ben") and desk.gifts(jam)[first]["person"] is None, "one person")
    check(main_sql(f"SELECT count(*) || ' ' || (max(ends_at) = min(starts_at) + interval '1 month' + interval '3 months') FROM plan_gifts WHERE user_id = '{ids['ben']}'") == "2 true", "three months more")

    # At the end of the jam: until then it waits, also when the end moves, and it can be cancelled
    later = desk.gift(jam, plan="live", months=2, atEnd=True)[1]
    dropped = desk.gift(jam, plan="live", months=5, atEnd=True)[1]
    status, body = desk.post("gift/cancel", {"giftId": dropped})
    check(status == 200 and body["gift"]["cancelledAt"] and desk.post("gift/cancel", {"giftId": first}) == (409, {"error": "gift_begun"}) and desk.post("gift/cancel", {"giftId": ids["ann"]}) == (404, {"error": "unknown_gift"}), f"one that hasn't begun is taken back, got {status} {body}")
    check(save(id=jam, endsAt=ends_in(40))[0] == 200, "the end moves")
    time.sleep(2)
    check(desk.gifts(jam)[later]["begunAt"] is None and plans() == ["live", "studio", "live", "solo"], "it waits for the new one")

    # Balance is spent like any other. Nobody paid it, so it is no revenue, isn't held for anybody and stands apart from the top-ups
    money = lambda: json.loads(call("GET", "/api/admin/revenue", cookie=admin, extra=desk.head)[2])
    before = money()
    gil = new_account(email("gil"))
    gil_id = account(gil)["id"]
    gil_game = make(gil, "Gil's Game")[1]
    balance = lambda: json.loads(call("GET", "/api/billing", cookie=gil)[2])["balance"]
    check(join(gil, "gifts", code) == (200, "in"), "one more in the jam")
    small = desk.gift(jam, cents=300, audience="one", userId=gil_id)[1]
    check(desk.handed_out(jam, small) == (1, 0, 0) and balance()["cents"] == 300 and [gift["cents"] for gift in balance()["gifts"]] == [300] and balance()["topups"] == [], f"three dollars, got {balance()}")
    mail = mail_to(email("gil"), "jam_gift")
    check(mail is not None and "$3.00" in mail_text(mail) and "Gift Jam" in mail_text(mail), "with a mail")
    time.sleep(5)
    check(main_sql(f"SELECT count(*) FROM notices_told WHERE user_id = '{gil_id}'") == "0", "a small gift isn't a balance that ran low")
    check(desk.handed_out(jam, desk.gift(jam, cents=1200)[1]) == (4, 1, 0) and balance()["cents"] == 1500, f"twelve more for everybody but who is banned, got {balance()}")
    main_sql(f"INSERT INTO plugin_usage (game_id, month, runs) VALUES ('{gil_game}', date_trunc('month', now() AT TIME ZONE 'UTC')::date, 31000000)")
    wait_for(lambda: balance()["cents"] == 1100, f"four dollars above the credit are taken from it, got {balance()}", 30)
    check(main_sql(f"SELECT sum(cents) || ' ' || count(topup_id) FROM balance_entries WHERE kind = 'use' AND user_id = '{gil_id}'") == "-400 0", "and from no top-up")
    after = money()
    given = after["balance"].pop("giftCents") - before["balance"].pop("giftCents")
    check(given == 300 + 4 * 1200 and after["balance"] == before["balance"] and after["total"] == before["total"], f"the revenue is what it was, got {before} {after}")

    # As if the server had stopped right after it gave something: it writes down the rest, and nobody gets anything twice
    sources = lambda: main_sql("SELECT (SELECT count(*) FROM plan_gifts WHERE source LIKE 'jam:%') || ' ' || (SELECT count(*) FROM balance_entries WHERE source LIKE 'jam:%')")
    once = sources()
    main_sql(f"DELETE FROM jam_gift_people WHERE gift_id IN ('{first}', '{small}')")
    main_sql(f"UPDATE jam_gifts SET done_at = NULL WHERE id IN ('{first}', '{small}')")
    check(save(id=jam, endsAt=ends_in(40))[0] == 200, "it looks again")
    check(desk.handed_out(jam, first) == (2, 2, 0) and desk.handed_out(jam, small) == (1, 0, 0) and sources() == once and balance()["cents"] == 1100, f"a second run gives nothing, got {once} and {sources()}, {balance()}")

    # One that fails keeps nobody else back, and is tried again
    main_sql("CREATE FUNCTION refuse_gift() RETURNS trigger AS $$ BEGIN RAISE EXCEPTION 'not now'; END $$ LANGUAGE plpgsql")
    main_sql(f"CREATE TRIGGER refuse_gift BEFORE INSERT ON plan_gifts FOR EACH ROW WHEN (NEW.user_id = '{ids['ann']}') EXECUTE FUNCTION refuse_gift()")
    try:
        hard = desk.gift(jam, plan="live", months=3)[1]
        wait_for(lambda: desk.gifts(jam)[hard]["given"] == 2 and main_sql(f"SELECT count(*) FROM jam_gift_people WHERE gift_id = '{hard}' AND outcome = 'failed'") == "1", "the others get it")
        check(desk.gifts(jam)[hard]["doneAt"] is None and desk.gifts(jam)[hard]["skipped"] == 2, f"and it isn't done, got {desk.gifts(jam)[hard]}")
    finally:
        main_sql("DROP TRIGGER refuse_gift ON plan_gifts")
        main_sql("DROP FUNCTION refuse_gift()")
    main_sql(f"UPDATE jam_gift_people SET at = now() - interval '2 minutes' WHERE gift_id = '{hard}' AND outcome = 'failed'")
    check(save(id=jam, endsAt=ends_in(40))[0] == 200 and desk.handed_out(jam, hard) == (3, 2, 0), "a little later she has it too")

    # The jam ends and what waited for it goes out, to those who are in it then
    main_sql(f"UPDATE jams SET ends_at = date_trunc('second', now()) - interval '1 second' WHERE id = '{jam}'")
    ended = next(item["endsAt"] for item in desk.jams()["jams"] if item["id"] == jam)
    check(save(id=jam, endsAt=ended)[0] == 200 and desk.handed_out(jam, later) == (3, 2, 0), f"three get it at the end, got {desk.gifts(jam)[later]}")
    check(main_sql(f"SELECT count(*) FROM plan_gifts WHERE source LIKE 'jam:{dropped}:%' OR user_id IN ('{ids['cem']}', '{ids['dan']}', '{ids['eve']}', '{ids['fay']}')") == "0" and desk.gifts(jam)[dropped]["begunAt"] is None, "the cancelled one gave nothing, and nobody got what wasn't for them")
    check(desk.gift(jam, plan="live", months=6, atEnd=True) == (409, "jam_over") and desk.gift(jam, plan="live", months=6, audience="one", userId=ids["ann"])[0] == 201, "after the end there is only now")
    check(hold("dan", "active") == 200, "Dan is back")  # The tests after this one count who is held

    # More people than one page
    crowd = desk.save(slug="crowd", name="Crowd Jam", page="", seats=500)[1]["jam"]["id"]
    main_sql("INSERT INTO users (email, display_name) SELECT 'gifts.crowd' || n || '@example.com', 'Crowd' FROM generate_series(1, 120) n")
    main_sql(f"INSERT INTO jam_members (jam_id, user_id, way) SELECT '{crowd}', id, 'code' FROM users WHERE email LIKE 'gifts.crowd%@example.com'")
    big = desk.gift(crowd, **month)[1]
    check(desk.handed_out(crowd, big) == (120, 0, 0), f"every one of them, got {desk.gifts(crowd)[big]}")
    check(main_sql(f"SELECT count(*) || ' ' || count(DISTINCT user_id) FROM plan_gifts WHERE source LIKE 'jam:{big}:%'") == "120 120", "once")
    main_sql("DELETE FROM users WHERE email LIKE 'gifts.crowd%@example.com'")
    check(desk.post("delete", {"id": crowd})[0] == 200, "clean up")


def test_jam_nodes(admin, path):
    # A game on another server gets the limits of its jam too, and loses them there when that is over
    desk = Desk(admin, path)
    node, url = start_node(0)
    code = forget_member(admin, path, url)
    status, _, text = call("POST", "/api/setup", {"role": "node", "code": code, "name": url, "language": "en", "region": "Europe"}, base=url)
    check(status == 201, f"a node joins, got {status} {text}")

    try:
        owner = new_account("jam.far@example.com")
        ending = time.time() + 30
        while time.time() < ending:
            status, _, text = call("POST", "/api/games", {"name": "Far Jam", "region": "Europe"}, cookie=owner)
            if status == 201:
                break
            time.sleep(0.5)
        check(status == 201, f"a game there, got {status} {text}")
        game = json.loads(text)["game"]["id"]
        jam = desk.save(slug="far-jam", name="Far Jam", page="")[1]["jam"]
        wide = desk.save(slug="far-wide", name="Far And Wide", page="", limits={"loops": 10, "loopTicks": 20, "roomTicks": 64, "rooms": 0})[1]["jam"]
        check(join(owner, "far-jam", jam["code"]) == (200, "in") and join(owner, "far-wide", wide["code"]) == (200, "in") and plan_of(owner, game) == SOLO, "she joins, and the game she has stays as it is")

        # A game made for the jam has its limits there from the first moment
        known = lambda of: node_sql(f"SELECT COALESCE(extra_limits ->> 'loops', 'none') FROM games WHERE id = '{of}'")
        status, snow = make(owner, "Far Snow", "far-jam", region="Europe")
        check(status == 201 and known(snow) == "5" and known(game) == "none" and plan_of(owner, snow) == (5, 5, 32, 5) and plan_of(owner, game) == SOLO, f"her node knows with the game, got {status} {snow}")
        check(start_loops(owner, snow, 6)[:5] == [200] * 5, "five loops run there")
        seen = game_detail(owner, snow)
        check(seen["jam"] == "far-jam" and [(item["slug"], item["game"]) for item in seen["jams"]] == [("far-jam", {"id": snow, "name": "Far Snow"}), ("far-wide", None)] and seen["planFull"] is True and seen["planLimits"]["roomTicks"] == 8,
              f"its settings know the jams, which only the main has, got {seen['jam']} {seen['jams']}")

        delivered = lambda: main_sql(f"SELECT d.revision = u.account_revision FROM users u JOIN account_deliveries d ON d.user_id = u.id WHERE u.email = 'jam.far@example.com' AND d.home = '{url}'")
        wait_for(lambda: delivered() == "t", "her node said that it took the limits, so nobody sends them again")

        # Another jam, and changing places, go there at once
        check(pick(owner, snow, "far-wide") == (200, {"jam": "far-wide"}) and plan_of(owner, snow) == (10, 20, 64, 5) and known(snow) == "10", "into the other jam")
        check(pick(owner, game, "far-wide") == (200, {"jam": "far-wide"}) and plan_of(owner, game) == (10, 20, 64, 5) and plan_of(owner, snow) == SOLO and known(snow) == "none"
              and node_sql(f"SELECT count(*) FROM loops WHERE game_id = '{snow}' AND running") == "1", "the two change places, and the loops above the plan stop")
        check(pick(owner, snow, "far-jam") == (200, {"jam": "far-jam"}), "and both are in a jam")

        # Taken out of one, the plan has room for its game. Out of both, one of them waits
        member = desk.members(jam["id"])[0]["userId"]
        locked = lambda: node_sql(f"SELECT string_agg(name, ',') FROM games WHERE owner_id = '{member}' AND locked_at IS NOT NULL")
        check(desk.post("member", {"id": jam["id"], "userId": member, "removed": True})[0] == 200 and plan_of(owner, snow) == SOLO and locked() == "", "and hears when it ends")
        check(desk.post("member", {"id": wide["id"], "userId": member, "removed": True})[0] == 200 and plan_of(owner, game) == SOLO and locked() == "Far Snow", f"two games on Solo, got {locked()}")
        check(desk.post("member", {"id": jam["id"], "userId": member, "removed": False})[0] == 200 and plan_of(owner, snow) == (5, 5, 32, 5) and locked() == "", "in again")
        runs = lambda: node_sql(f"SELECT count(*) FROM loops WHERE game_id = '{snow}' AND running")
        for loop in node_sql(f"SELECT string_agg(id::text, ',') FROM loops WHERE game_id = '{snow}' AND NOT running").split(","):
            call("POST", "/api/game/loops/start", {"gameId": snow, "loopId": loop}, cookie=owner)
        check(runs() == "5", f"five loops run again, got {runs()}")

        # As if the main was away. It isn't, and may send the account again at any moment for something else, so the end is written until the node saw it
        def over():
            node_sql("UPDATE games SET extra_limits = extra_limits || jsonb_build_object('until', extract(epoch FROM now())::bigint - 1) WHERE extra_limits <> '{}'")
            return runs() == "1"

        wait_for(over, "a node ends it by itself and stops the loops above the plan in its next round", 90)
        wait_for(lambda: over() and plan_of(owner, snow) == SOLO, "with what the plan gives")
    finally:
        stop_node(node)
        main_sql(f"UPDATE games SET deleted_at = now(), home_stopped = true WHERE home = '{url}' AND deleted_at IS NULL")
        call("POST", "/api/admin/network/remove", {"name": url, "forget": True}, cookie=admin, extra={"X-Ansekai-Admin": path})
