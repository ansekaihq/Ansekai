"""Game jams this server helps: who may join, what it gives and when it ends."""
import base64
import hashlib
import http.server
import json
import re
import threading
import time
import urllib.error
import urllib.parse
import urllib.request

from harness import *  # noqa: F401,F403
from members import wait_for

ITCH_PORT = PORT + 46

# An itch.io of the tests: its people by the code of a sign in, a jam with its page and its list of games
itch = {"people": {}, "games": [], "down": False, "asked": [], "challenges": {}}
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

        # Its pages keep some servers off, the part for programs doesn't
        if itch.get("blocked") and self.path.startswith("/jam/"):
            return self.answer(403, "<html><title>Just a moment...</title></html>", "text/html")

        if self.path in ("/jam/winter-jam", "/jam/summer-jam"):
            days = lambda count: time.strftime("%Y-%m-%d 22:59:59", time.gmtime(time.time() + count * 86400))
            return self.answer(200, JAM_PAGE % (days(60), 77 if "winter" in self.path else 78, days(90)), "text/html")

        if self.path in ("/jam/77/entries.json", "/jam/78/entries.json"):
            return self.answer(200, {"generated_on": 1, "jam_games": itch["games"]})

        if self.path == "/profile":
            person = itch["people"].get(self.headers.get("Authorization", "").removeprefix("Bearer token-"))
            return self.answer(200, {"user": person}) if person else self.answer(401, {"errors": ["invalid key"]})

        self.answer(404, "<html><title>404</title></html>", "text/html")

    def do_POST(self):
        form = {key: value[0] for key, value in urllib.parse.parse_qs(self.rfile.read(int(self.headers["Content-Length"])).decode()).items()}
        challenge = base64.urlsafe_b64encode(hashlib.sha256(form.get("code_verifier", "").encode()).digest()).decode().rstrip("=")
        good = self.path == "/oauth/token" and form.get("grant_type") == "authorization_code" and form.get("client_id") == "itchclient1" and form.get("redirect_uri") == PUBLIC + "/api/itch/callback"

        # The code only opens for the verifier whose hash went to the page before
        if not good or form.get("code") not in itch["people"] or challenge not in itch["challenges"]:
            return self.answer(400, {"error": "invalid_grant"})

        del itch["challenges"][challenge]
        self.answer(200, {"access_token": "token-" + form["code"], "token_type": "bearer", "scope": "profile:me"})

    def log_message(self, *args):
        pass


def start_itch():
    server = http.server.ThreadingHTTPServer(("127.0.0.1", ITCH_PORT), FakeItch)
    threading.Thread(target=server.serve_forever, daemon=True).start()


def person(number, name):
    itch["people"][name] = {"id": number, "username": name, "url": f"https://{name}.itch.io", "display_name": name.title()}


def game_of(number, name, *others):
    itch["games"].append({"id": number, "game": {"id": number, "title": "A game", "user": {"id": number, "name": name, "url": f"https://{name}.itch.io"}},
                          **({"contributors": [{"name": other, "url": f"https://{other}.itch.io"} for other in others]} if others else {})})


def go_to_itch(cookie, jam=""):
    """The way out: the cookie the browser keeps and the state itch.io gives back."""
    status, headers, _ = call("GET", f"/api/itch/start?jam={jam}", cookie=cookie)
    query = {key: value[0] for key, value in urllib.parse.parse_qs(urllib.parse.urlparse(headers["Location"]).query).items()}
    itch["challenges"][query.get("code_challenge")] = True
    return headers["Location"], (headers["Set-Cookie"] or "").split(";")[0], query


def link_itch(cookie, name, jam="", **change):
    """The whole way over itch.io and back, the address it ends on."""
    _, kept, query = go_to_itch(cookie, jam)
    values = {"state": query["state"], "code": name, "kept": kept, "as": cookie, **change}
    status, headers, _ = call("GET", f"/api/itch/callback?state={values['state']}&code={values['code']}", cookie=f"{values['as']}; {values['kept']}")
    check(status == 302, f"it goes back to the panel, got {status}")
    return headers["Location"].removeprefix(PUBLIC)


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


def join(cookie, slug="winter", code=None):
    status, _, text = call("POST", "/api/jams/join", {"slug": slug, **({"code": code} if code is not None else {})}, cookie=cookie)
    body = json.loads(text)
    return status, body.get("error") or body["joined"]["way"]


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
    itch.update(people={}, games=[], down=False, asked=[], challenges={})

    # The admin makes one: itch.io says what it is, everything is checked
    check(call("GET", "/api/admin/jams", cookie=admin)[0] == 404 and desk.post("save", {}, extra={})[0] == 404 and desk.post("save", {}, cookie=new_account("jam.nobody@example.com"))[0] == 404, "only the admin")
    status, found = desk.post("look", {"page": "https://itch.io/jam/winter-jam?x=1#top"})
    check(status == 200 and found["name"] == "Winter & Friends Jam" and found["slug"] == "winter-jam" and found["endsAt"][:10] == ends_in(90)[:10], f"the page of a jam says what it is, got {found}")
    for page in ("https://itch.io/jam/none", "https://evil.example/jam/winter-jam", "itch.io/jam/../../x", "https://itch.io/jam/", ""):
        check(desk.post("look", {"page": page}) == (400, {"error": "not_a_jam_page"}), f"{page} is no jam")
    check(not any(".." in asked or "x=1" in asked for asked in itch["asked"]), f"only the name of a jam goes to itch.io, got {itch['asked']}")
    wrong = [("invalid_slug", {"slug": "Winter Jam"}), ("invalid_slug", {"slug": "-x"}), ("invalid_name", {"name": " "}), ("invalid_page", {"page": "javascript:alert(1)"}), ("invalid_page", {"page": "https://x.example/\"><b>"}),
             ("not_a_jam_page", {"page": "https://itch.io/jam/none"}), ("not_a_jam_page", {"page": "https://itch.io/profile/x"}), ("invalid_limits", {"limits": {"loops": 21, "loopTicks": 0, "roomTicks": 0, "rooms": 0}}),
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

    # Without an application on itch.io nobody signs in there
    anna = new_account("jam.anna@example.com")
    own = json.loads(create_game(anna, "Anna's Game")[2])["game"]["id"]
    check(plan_of(anna, own) == SOLO and mine(anna)["itch"]["ready"] is False and join(anna, code=jam["code"]) == (409, "itch_needed"), "a jam on itch.io needs an account there")
    check(call("GET", "/api/itch/start?jam=winter", cookie=anna)[1]["Location"] == f"{PUBLIC}/dashboard/jams?jam=winter&itch=not_ready", "which isn't set up yet")
    check(desk.post("itch", {"clientId": "a b"}) == (400, {"error": "invalid_client_id"}) and desk.post("itch", {"clientId": "itchclient1"})[0] == 200 and desk.jams()["itchCallback"] == PUBLIC + "/api/itch/callback", "the admin sets it up")

    # The way over itch.io: only the browser and the account that started it finish it, with a code that is right
    for number, name in ((1, "anna"), (2, "ben"), (3, "cem"), (4, "dora")):
        person(number, name)
    location, kept, query = go_to_itch(anna, "winter")
    check(location.startswith(f"http://127.0.0.1:{ITCH_PORT}/user/oauth?") and query["scope"] == "profile:me" and query["code_challenge_method"] == "S256" and query["client_id"] == "itchclient1", f"the page of itch.io, got {location}")
    ben = new_account("jam.ben@example.com")
    failed = "/dashboard/jams?jam=winter&itch=failed"
    check(link_itch(anna, "anna", "winter", state="0" * 64) == failed and link_itch(anna, "anna", "winter", kept="ansekai_itch=x") == "/dashboard/jams?itch=failed" and link_itch(anna, "nobody", "winter") == failed, "another state, no cookie and a wrong code fail")
    check(link_itch(anna, "anna", "winter", **{"as": ben}) == failed and mine(ben)["itch"]["username"] is None and mine(anna)["itch"]["username"] is None, "somebody else doesn't finish it")
    check(link_itch(anna, "anna", "winter") == "/dashboard/jams?jam=winter&itch=done" and mine(anna)["itch"] == {"ready": True, "username": "anna", "url": "https://anna.itch.io"}, "and then it is linked")
    check(link_itch(ben, "anna") == "/dashboard/jams?itch=taken", "one itch.io account belongs to one account here")

    # The two ways in: a game in the list of the jam, or the code
    game_of(9, "studio", "ben")
    game_of(4, "dora")
    check(join(anna) == (403, "no_game") and join(anna, code="ABCD-EFGH-JKMN") == (403, "wrong_code") and make(anna, "Too Early", "winter") == (404, "unknown_jam") and account(anna)["gameLimit"] == 1, "neither of them opens nothing")
    check(join(anna, code=jam["code"].lower().replace("-", " ")) == (200, "code") and join(anna) == (200, "code"), "the code, however it is typed, and once more")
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
    check(link_itch(ben, "ben") == "/dashboard/jams?itch=done", "another one")
    asked = len(itch["asked"])
    check(join(ben) == (200, "game") and len(itch["asked"]) == asked, "a game he made with others is in the list, which isn't read for everybody")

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

    # One itch.io account joins once, whichever account it is linked to
    cem, dora = new_account("jam.cem@example.com"), new_account("jam.dora@example.com")
    check(call("POST", "/api/itch/unlink", {}, cookie=anna)[0] == 409, "an account in a jam stays linked")
    main_sql("DELETE FROM itch_accounts WHERE username = 'anna'")
    check(link_itch(cem, "anna") == "/dashboard/jams?itch=done" and join(cem, code=jam["code"]) == (409, "itch_used"), "it can't come in again")
    check(call("POST", "/api/itch/unlink", {}, cookie=cem)[0] == 200 and mine(cem)["itch"]["username"] is None and link_itch(cem, "cem") == "/dashboard/jams?itch=done", "who isn't in a jam may take another one")

    # Places, closed, a new code
    count = desk.jams()["jams"][0]["members"]
    check(desk.save(id=jam["id"], seats=count)[0] == 200 and join(cem, code=jam["code"]) == (409, "jam_full") and json.loads(call("GET", "/api/jam?slug=winter")[2])["state"] == "full", "no place left")
    check(desk.save(id=jam["id"], open=False)[0] == 200 and join(cem, code=jam["code"]) == (409, "jam_closed") and [item["slug"] for item in mine(anna)["jams"]] == ["winter"] and mine(cem)["jams"] == [], "closed, who is in stays")
    fresh = desk.post("code", {"id": jam["id"]})[1]["jam"]["code"]
    check(desk.save(id=jam["id"])[0] == 200 and fresh != jam["code"] and join(cem, code=jam["code"]) == (403, "wrong_code") and join(cem, code=fresh) == (200, "code"), "the old code stops")

    # Taken out and let in again
    in_it = {member["email"]: member for member in desk.members(jam["id"])}
    everybody = joined()
    check(in_it["jam.anna@example.com"]["itch"] == {"username": "anna", "url": "https://anna.itch.io"} and in_it["jam.anna@example.com"]["way"] == "code" and in_it["jam.anna@example.com"]["game"] == "Snow" and in_it["jam.cem@example.com"]["game"] is None, f"the admin sees who is in, got {in_it}")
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
    check(join(late, "short", short["code"]) == (200, "code") and join(anna, "short", short["code"]) == (200, "code"), "two in a weekend jam")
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

    # A jam elsewhere needs no itch.io. itch.io that is down holds nobody back who has a code
    status, body = desk.save(slug="local-jam", name="Local Jam", page="", limits={"loops": 0, "loopTicks": 0, "roomTicks": 0, "rooms": 0})
    local = body["jam"]
    check(status == 201 and local["itch"] is False and join(dora, "local-jam") == (403, "wrong_code") and join(dora, "local-jam", local["code"]) == (200, "code"), "only the code counts there")
    summer = desk.save(slug="summer", name="Summer Jam", page="https://itch.io/jam/summer-jam")[1]["jam"]
    check(link_itch(dora, "dora") == "/dashboard/jams?itch=done", "her account there")
    itch["down"] = True
    check(join(dora, "summer") == (503, "itch_unreachable") and join(dora, "summer", summer["code"]) == (200, "code"), "a code works while itch.io is down")
    check(desk.post("look", {"page": "https://itch.io/jam/winter-jam"}) == (503, {"error": "itch_unreachable"}) and desk.save(slug="third", page="https://itch.io/jam/winter-jam") == (503, {"error": "itch_unreachable"}), "itch.io is down")
    itch["down"] = False
    dora_id = desk.members(local["id"])[0]["userId"]
    check(desk.post("member", {"id": local["id"], "userId": dora_id, "removed": True})[0] == 200 and desk.post("delete", {"id": local["id"]})[0] == 200 and [item["slug"] for item in desk.jams()["jams"]] == ["summer", "winter"], "an empty jam goes")

    # itch.io keeps this server off its pages: the admin types what the page would say, and only the code lets people in who signed in there
    itch["blocked"] = True
    autumn = {"slug": "autumn", "name": "Autumn Jam", "page": "https://itch.io/jam/winter-jam"}
    check(desk.post("look", {"page": autumn["page"]}) == (409, {"error": "itch_blocked"}), "it can't be looked up")
    status, body = desk.save(**autumn)
    check(status == 201 and body["jam"]["itch"] is True and body["jam"]["byGame"] is False and body["jam"]["page"] == autumn["page"], f"and is there with its page, got {status} {body}")
    finn, hand = new_account("jam.finn@example.com"), body["jam"]
    person(5, "finn")
    game_of(5, "finn")
    check(join(finn, "autumn", hand["code"]) == (409, "itch_needed") and link_itch(finn, "finn") == "/dashboard/jams?itch=done", "they still show who they are there")
    check(join(finn, "autumn") == (403, "wrong_code") and join(finn, "autumn", hand["code"]) == (200, "code"), "and only the code lets them in")
    check(desk.save(id=hand["id"], **{**autumn, "about": "By hand."})[1]["jam"]["byGame"] is False, "a change of its words keeps it")
    itch["blocked"] = False
    check(desk.save(id=hand["id"], **autumn)[1]["jam"]["byGame"] is True, "once the page can be read a game counts too")

    # A few tries a minute, then it waits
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
            check(join(cookie, slug, made[slug]["code"]) == (200, "code"), f"{email} is in {slug}")
        return cookie

    small, big = (5, 5, 32, 5), (10, 20, 64, 5)
    detail = lambda cookie, game: game_detail(cookie, game)
    free = lambda cookie: [place["slug"] for place in account(cookie)["jamPlaces"]]

    # A game that was there before the jams goes into one, and the plan has room again
    fay = new_account("places.fay@example.com")
    old = make(fay, "Old Game")[1]
    check(pick(fay, old, "small") == (404, {"error": "unknown_jam"}) and detail(fay, old)["jam"] is None and detail(fay, old)["jams"] == [] and detail(fay, old)["planFull"] is True, "nobody is in a jam by asking for it")
    for slug in made:
        check(join(fay, slug, made[slug]["code"]) == (200, "code"), f"she is in {slug}")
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
    check(join(gus, "small", made["small"]["code"]) == (200, "code") and detail(gus, second)["planFull"] is True, "three games on Solo")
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
    # With pre-registration on the code of a jam makes an account at once, nothing else does
    desk = Desk(admin, path)
    settings = {"language": "en", "public": True, "landing": True, "signIn": True, "signUp": True}
    status, body = desk.save(slug="doors", name="Doors Jam", page="", seats=3)
    check(status == 201, f"a jam, got {status} {body}")
    code = body["jam"]["code"]

    def register(email, **more):
        before = len(code_mails(email, "sign_up_code"))
        status, _, text = call("POST", "/api/auth/register", {"email": email, "password": "a good password", "acceptTerms": True})
        ticket = json.loads(text)["code"]["ticket"]
        status, headers, text = call("POST", "/api/auth/register/code", {"ticket": ticket, "code": new_code(email, "sign_up_code", before), **more})
        return status, session_cookie(headers)

    check(call("POST", "/api/admin/settings", {**settings, "preRegistration": True}, cookie=admin, extra=desk.head)[0] == 200, "accounts wait for the admin")

    try:
        check(register("doors.wait@example.com")[0] == 202 and register("doors.wrong@example.com", jam="doors", jamCode="AAAA-AAAA-AAAA")[0] == 202 and register("doors.other@example.com", jam="none", jamCode=code)[0] == 202, "without the right code they wait")
        status, cookie = register("doors.in@example.com", jam="doors", jamCode=code)
        check(status == 201 and join(cookie, "doors", code) == (200, "code"), f"with it the account is there, got {status}")
        status, cookie = register("doors.wait@example.com", jam="doors", jamCode=code)
        waiting = json.loads(call("GET", "/api/admin/pre-registrations?status=pending", cookie=admin, extra=desk.head)[2])["requests"]
        check(status == 201 and "doors.wait@example.com" not in [item["email"] for item in waiting], "one that waited comes in too, and waits no more")
        turned = next(item["id"] for item in waiting if item["email"] == "doors.wrong@example.com")
        call("POST", "/api/admin/pre-registrations/decide", {"id": turned, "decision": "reject"}, cookie=admin, extra=desk.head)
        check(register("doors.wrong@example.com", jam="doors", jamCode=code)[0] == 403, "who was turned away stays out")

        # Google the same way, back on the page of the jam
        google_claims.clear()
        google_claims.update(iss="https://accounts.google.com", aud=CLIENT_ID, exp=int(time.time()) + 600, sub="g-jam", email="doors.google@example.com", email_verified=True, name="Google Jammer")
        status, headers, _ = call("GET", f"/api/auth/google?jam=doors&jamCode={code}")
        state = re.search(r"state=([0-9a-f]+)", headers["Location"]).group(1)
        kept = "; ".join(line.split(";")[0] for line in headers.get_all("Set-Cookie"))
        status, headers, _ = call("GET", f"/api/auth/google/callback?state={state}&code=good", cookie=f"ansekai_oauth_state={state}")
        check("pre_registration_pending" in headers["Location"], "without the jam it waits")
        status, headers, _ = call("GET", f"/api/auth/google/callback?state={state}&code=good", cookie=kept)
        check(headers["Location"] == f"{PUBLIC}/jam/doors?code={code}" and session_cookie(headers), f"with it the account is there, got {headers['Location']}")
        status, headers, _ = call("GET", f"/api/auth/google/callback?state={state}&code=good", cookie=f"ansekai_oauth_state={state}; ansekai_jam=https://evil.example.{code}")
        check(headers["Location"] == PUBLIC + "/dashboard", "a jam that looks like none leads nowhere else")

        # Three places make three accounts, whether they joined or not
        check(main_sql("SELECT let_in FROM jams WHERE slug = 'doors'") == "3" and register("doors.late@example.com", jam="doors", jamCode=code)[0] == 202, "the code makes as many accounts as there are places")
        check(desk.save(id=body["jam"]["id"], slug="doors", name="Doors Jam", page="", seats=4)[0] == 200 and register("doors.late@example.com", jam="doors", jamCode=code)[0] == 201, "with another place it makes one more")
        made = next(item for item in desk.jams()["jams"] if item["slug"] == "doors")
        check(made["letIn"] == 4 and "letIn" not in call("GET", "/api/jam?slug=doors")[2] and register("doors.last@example.com", jam="doors", jamCode=code)[0] == 202, f"the admin sees that it is used up, got {made}")
        fresh = desk.post("code", {"id": made["id"]})[1]["jam"]
        check(fresh["letIn"] == 0 and fresh["code"] != code and register("doors.last@example.com", jam="doors", jamCode=fresh["code"])[0] == 201, "a new code starts over")
    finally:
        check(call("POST", "/api/admin/settings", {**settings, "preRegistration": False}, cookie=admin, extra=desk.head)[0] == 200, "everybody again")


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
        check(join(owner, "far-jam", jam["code"]) == (200, "code") and join(owner, "far-wide", wide["code"]) == (200, "code") and plan_of(owner, game) == SOLO, "she joins, and the game she has stays as it is")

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
        # From here on the main has nothing to say to it, as if it was away
        wait_for(lambda: main_sql("SELECT count(*) FROM users WHERE jams_unsettled") == "0" and delivered() == "t", "the main is through with the account")
        node_sql("UPDATE games SET extra_limits = extra_limits || jsonb_build_object('until', extract(epoch FROM now())::bigint - 1) WHERE extra_limits <> '{}'")
        check(plan_of(owner, snow) == SOLO, "a node ends it by itself when the main is away")
        wait_for(lambda: runs() == "1" and known(snow) == "none", "and stops the loops above the plan in its next round", 70)
    finally:
        stop_node(node)
        main_sql(f"UPDATE games SET deleted_at = now(), home_stopped = true WHERE home = '{url}' AND deleted_at IS NULL")
        call("POST", "/api/admin/network/remove", {"name": url, "forget": True}, cookie=admin, extra={"X-Ansekai-Admin": path})
