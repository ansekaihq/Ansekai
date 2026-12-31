"""Which servers take new games: the switch of the admin, the last server of a region, no server at all, and a game that is made at that very moment."""
import json
import subprocess
import threading
import time

import oauth
from harness import *  # noqa: F401,F403
from jams import Desk, join, make
from members import Member, wait_for


def test_new_games(admin, path):
    head = {"X-Ansekai-Admin": path}
    give_plan(admin, "live")

    def switch(name, takes, **more):
        status, _, text = call("POST", "/api/admin/network/games", {"name": name, "takes": takes}, **{"cookie": admin, "extra": head, **more})
        return status, json.loads(text)

    def network():
        return {member["name"]: member for member in json.loads(call("GET", "/api/admin/network", cookie=admin, extra=head)[2])["members"]}

    def regions(cookie=admin):
        body = json.loads(call("GET", "/api/regions", cookie=cookie)[2])
        return {region["name"]: region["servers"] for region in body["regions"]}, body["default"], body["open"]

    def create(name, region=None, cookie=admin):
        status, _, text = call("POST", "/api/games", {"name": name, **({"region": region} if region else {})}, cookie=cookie)
        return status, json.loads(text)

    def home(game):
        return main_sql(f"SELECT home FROM games WHERE id = '{game}'")

    # Servers of the tests before this one never come up again, they are out of the way for a while
    before = [name for name in network() if name != MAIN_NAME]
    check(all(switch(name, False)[0] == 200 for name in before), "nobody else takes games")
    member = Member(admin, path, "Faraway", 79, takesGames=False)
    second = stray = None
    member.answer = lambda path: (201, [("Content-Type", "application/json")], b"{}")

    try:
        # Who set the server up said no: it is in the network and nobody can pick its region
        wait_for(lambda: network()[member.name]["status"] == "alive" and network()[member.name]["lastSeen"] > 0, "the main hears the member")
        check(network()[member.name]["takesGames"] is False and network()[MAIN_NAME]["takesGames"] is True, "the page of the network shows what was answered in the setup")
        check(regions() == ({"Default": 1}, "Default", True), f"only regions with a server that takes games, got {regions()}")
        check(create("Too Early", "Faraway") == (409, {"error": "region_closed", "regions": ["Default"]}), "the region is there and closed, with the ones that are open")
        check(create("Nowhere", "Mars") == (400, {"error": "unknown_region"}), "another thing than a region that isn't there")
        status, _, text = call("POST", "/api/network/join", {"protocol": {"oldest": 2, "newest": 3}, "memberKey": "0" * 64, "network": member.network, "invite": join_code(admin, path).split(":")[2],
                                                               "name": "n5.example.com", "takesGames": "no"})
        check(status == 400 and main_sql("SELECT count(*) FROM network_members WHERE name = 'n5.example.com'") == "0", f"the answer is a yes or a no, got {status} {text}")

        # Only the admin with the right path switches, with a server that is there
        stranger = new_account("switch.stranger@example.com")
        check(switch(member.name, True, cookie=stranger)[0] == 404 and switch(member.name, True, extra={})[0] == 404 and switch(member.name, True, cookie=None)[0] == 404, "nobody else")
        check([switch(name, takes)[0] for name, takes in ((member.name, "yes"), (member.name, None), ("", True), (["x"], True))] == [400] * 4, "a name and a yes or no")
        check(switch("http://nobody.test", True) == (404, {"error": "member_not_found"}), "a server that isn't there")
        check(call("POST", "/api/admin/network/games", {"name": member.name, "takes": True}, cookie=admin, extra=head, content_type="text/plain")[0] == 400, "only JSON")
        check(network()[member.name]["takesGames"] is False, "nothing changed")

        # Switched on, a game opens there. Switched off again it goes on, and no news of the network turns the switch
        check(switch(member.name, True) == (200, {"name": member.name, "takesGames": True}), "the admin lets new games in")
        check(regions() == ({"Default": 1, "Faraway": 1}, "Default", True), "the region is offered")
        status, body = create("Far Away", "Faraway")
        far = body["game"]["id"]
        check(status == 201 and home(far) == member.name and network()[member.name]["games"] == 1, f"a game opens there, got {status} {body}")
        check(switch(member.name, False)[0] == 200 and switch(member.name, False)[0] == 200, "off, and off once more")
        member.incarnation += 1
        member.software = "1.19.1"
        time.sleep(2)
        check(network()[member.name]["takesGames"] is False and network()[member.name]["software"] == "1.19.1", "what the server says of itself isn't the switch")
        check([game["pending"] or game["down"] for game in json.loads(call("GET", "/api/games", cookie=admin)[2])["games"] if game["id"] == far] == [False], "the game that lives there goes on")
        status, body = create("Another", "Faraway")
        check(body.get("error") == "region_closed", f"no other one comes, got {status} {body}")

        # With two servers in a region the other one gets all of them, and the region stays in the list
        second = Member(admin, path, "Faraway", 65)
        second.answer = member.answer
        wait_for(lambda: network()[second.name]["status"] == "alive" and network()[second.name]["lastSeen"] > 0, "the main hears the second one")
        made = [create(f"Moved {number}", "Faraway") for number in range(3)]
        check([status for status, _ in made] == [201] * 3 and {home(body["game"]["id"]) for _, body in made} == {second.name}, f"the second one gets them, got {made}")
        check(regions()[0]["Faraway"] == 1 and network()[second.name]["games"] == 3, "one server of the region is open")

        # The main takes none anymore: a game without a region goes to one that is open, and the games of the main go on
        status, body = create("At Home")
        local = body["game"]["id"]
        key = {"X-Ansekai-Key": game_detail(admin, local)["apiKey"]}
        check(status == 201 and home(local) == MAIN_NAME and switch(MAIN_NAME, False)[0] == 200, "a game of the main, then the main is closed")
        check(regions() == ({"Faraway": 1}, "Faraway", True), f"the default is a region that is open, got {regions()}")
        status, body = create("Without A Region")
        check(status == 201 and body["game"]["region"] == "Faraway" and home(body["game"]["id"]) == second.name, f"a call without a region still works and says where the game is, got {status} {body}")
        check(create("At Home Again", "Default") == (409, {"error": "region_closed", "regions": ["Faraway"]}), "the region of the main is closed")
        check(call("POST", "/api/game/auth-method", {"gameId": local, "method": "email_password", "enabled": True}, cookie=admin)[0] == 200, "the game of the main takes changes")
        check(call("POST", "/api/players/register", {"email": "stays@example.com", "password": "a good password"}, extra=key)[0] == 201, "and players")
        listed = {region["name"]: region["open"] for region in json.loads(call("GET", "/api/site/regions")[2])["regions"]}
        check(listed["Default"] == 1 and listed["Faraway"] == 2, f"rooms open on servers that take no new games all the same, got {listed}")

        # No server at all: every way to make a game says so, and nothing is used up by the try
        check(switch(second.name, False)[0] == 200 and regions() == ({}, "", False), f"nobody takes games, got {regions()}")
        check([create("Nobody", region) for region in (None, "Default", "Faraway", "Mars")] == [(409, {"error": "new_games_closed"})] * 4, "whatever region was asked for")
        desk = Desk(admin, path)
        status, body = desk.save(slug="closed", name="Closed Jam", page="", seats=5)
        jam, player = body["jam"], new_account("switch.jam@example.com")
        check(status == 201 and join(player, "closed", jam["code"]) == (200, "in") and make(player, "Jam Game", "closed") == (409, "new_games_closed"), "a jam makes no exception")
        _, client = oauth.register()
        tokens, _, _ = oauth.consent(player, client["client_id"], ["games:read", "games:write"])
        wrong, text = oauth.tool(tokens["access_token"], "create_game", {"name": "From An Assistant"})
        check(wrong and "new_games_closed" in text, f"nor does an assistant, got {text}")
        check(oauth.with_token(tokens["access_token"], "POST", "/api/games", {"name": "From A Program"})[0] == 409, "nor a program")
        check(main_sql("SELECT count(*) FROM games g JOIN users u ON u.id = g.owner_id WHERE u.email = 'switch.jam@example.com'") == "0", "nothing was half made")
        check(switch(MAIN_NAME, True)[0] == 200 and make(player, "Jam Game", "closed")[0] == 201, "the place in the jam is still free once the main takes games again")

        # A game is being made while the admin switches the server off: it waits for its account, and by then the server is closed
        owner = new_account("switch.race@example.com")
        user = json.loads(call("GET", "/api/auth/me", cookie=owner)[2])["user"]["id"]

        def held(statement):
            holder = subprocess.Popen(["psql", *ADMIN, "-d", DATABASE, "-qtA"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
            holder.stdin.write(f"BEGIN;\n{statement};\n\\echo held\n")
            holder.stdin.flush()

            while (line := holder.stdout.readline()) and line.strip() != "held":
                pass

            return holder

        def let_go(holder):
            holder.stdin.write("COMMIT;\n")
            holder.stdin.close()
            holder.wait()

        def meanwhile(work):
            answers = []
            thread = threading.Thread(target=lambda: answers.append(work()))
            thread.start()
            time.sleep(1)
            return thread, answers

        holder = held(f"SELECT 1 FROM users WHERE id = '{user}' FOR UPDATE")
        thread, answers = meanwhile(lambda: create("Just Then", "Default", owner))
        check(not answers and switch(MAIN_NAME, False)[0] == 200, "the game waits, the switch doesn't")
        let_go(holder)
        thread.join()
        check(answers == [(409, {"error": "new_games_closed"})] and main_sql(f"SELECT count(*) FROM games WHERE owner_id = '{user}'") == "0", f"no game opens on a server that was switched off, got {answers}")

        # With another server open in the region it goes there. The main hands a new server its region back
        check(switch(MAIN_NAME, True)[0] == 200 and switch(member.name, True)[0] == 200 and switch(second.name, True)[0] == 200, "all of them take games")
        holder = held(f"SELECT 1 FROM users WHERE id = '{user}' FOR UPDATE")
        thread, answers = meanwhile(lambda: create("Next Door", "Faraway", owner))
        check(switch(member.name, False)[0] == 200, "the one with the fewest games is closed meanwhile")
        let_go(holder)
        thread.join()
        check(answers[0][0] == 201 and home(answers[0][1]["game"]["id"]) == second.name, f"it opens on the other one, got {answers}")

        # And the other way round: the switch waits for the game that is written at that moment, after its answer none comes
        holder = held(f"SELECT 1 FROM network_members WHERE name = '{MAIN_NAME}' FOR SHARE")
        thread, answers = meanwhile(lambda: switch(MAIN_NAME, False))
        check(not answers, "the switch waits for a game that is on its way")
        let_go(holder)
        thread.join()
        check(answers[0][0] == 200, "then it is off")

        # A copy of the database from before a server joined was put back: the network brings its row again, but nobody said that new games go there
        stray = Member(admin, path, "Further", 72)
        wait_for(lambda: network()[stray.name]["status"] == "alive" and network()[stray.name]["lastSeen"] > 0, "the main hears the third one")
        check(network()[stray.name]["takesGames"] is True and "Further" in regions()[0], "it joined and takes games")
        main_sql(f"DELETE FROM network_members WHERE name = '{stray.name}'")
        stray.quiet = True
        wait_for(lambda: network().get(stray.name, {}).get("status") in ("suspect", "dead"), "its row is back")
        stray.quiet = False
        stray.incarnation += 1
        wait_for(lambda: network()[stray.name]["status"] == "alive", "and it is heard again")
        check(network()[stray.name]["takesGames"] is False and "Further" not in regions()[0] and create("Further Away", "Further")[1].get("error") == "region_closed",
              "no game goes to a server the admin didn't answer for")
        check(switch(stray.name, True)[0] == 200 and "Further" in regions()[0], "he says yes, and it takes them")
    finally:
        main_sql("DELETE FROM jams WHERE slug = 'closed'")

        for name in [MAIN_NAME, *before]:
            switch(name, True)

        for one in [one for one in (member, second, stray) if one]:
            one.close()
            main_sql(f"UPDATE games SET deleted_at = now(), home_stopped = true WHERE home = '{one.name}' AND deleted_at IS NULL")
            call("POST", "/api/admin/network/remove", {"name": one.name, "forget": True}, cookie=admin, extra=head)
            main_sql(f"DELETE FROM network_members WHERE name = '{one.name}'")
