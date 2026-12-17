"""Content: texts in many languages and remote config that the panel publishes and games read at start."""

import json
import time

from harness import *  # noqa: F401,F403


def test_content():
    owner = new_account("content.owner@example.com")
    stranger = new_account("content.stranger@example.com")
    game_id = json.loads(create_game(owner, "Content Game")[2])["game"]["id"]
    key = game_detail(owner, game_id)["apiKey"]

    def save(body, cookie=owner):
        status, _, text = call("POST", "/api/game/content/save", {"gameId": game_id, **body}, cookie=cookie)
        return status, json.loads(text) if text else {}

    def post(route, body, cookie=owner):
        status, _, text = call("POST", f"/api/game/content/{route}", {"gameId": game_id, **body}, cookie=cookie)
        return status, json.loads(text) if text else {}

    def fetch(language="", etag=None, game_key=key):
        extra = {"X-Ansekai-Key": game_key}

        if etag:
            extra["If-None-Match"] = f'"{etag}"'

        status, headers, text = call("GET", f"/api/content?language={language}", extra=extra)
        return status, (headers.get("ETag") or "").strip('"'), json.loads(text) if text else {}

    # Nothing published yet: the panel sees an empty draft in English, a game gets 404
    status, _, text = call("GET", f"/api/game/content?id={game_id}", cookie=owner)
    draft = json.loads(text)
    check(status == 200 and draft["languages"] == ["en"] and draft["defaultLanguage"] == "en" and draft["liveVersion"] == 0, "empty draft")
    check(call("GET", f"/api/game/content?id={game_id}", cookie=stranger)[0] == 404, "draft of someone else")
    check(call("GET", f"/api/game/content?id={game_id}")[0] == 401, "draft needs a session")
    check(fetch("en")[0] == 404, "nothing published")
    check(fetch("en", game_key="0" * 32)[0] == 401, "content needs the game key")
    check(post("publish", {})[0] == 409, "an empty draft can't be published")

    # The draft refuses what a game couldn't read, and nothing of a refused save stays
    check(save({"texts": {"bad key!": {"en": "x"}}})[0] == 400, "bad text key")
    check(save({"texts": {"menu.play": {"EN": "x"}}})[0] == 400, "bad language")
    check(save({"texts": {"menu.play": {"en": 5}}})[0] == 400, "text must be text")
    check(save({"texts": {"menu.play": {"en": "x" * 5000}}})[0] == 413, "text too long")
    check(save({"config": {"shop.price": {"type": "int", "value": 1.5}}})[0] == 400, "int must be whole")
    check(save({"config": {"shop.price": {"type": "money", "value": 1}}})[0] == 400, "unknown type")
    check(save({"languages": ["en", "en"]})[0] == 400, "a language twice")
    check(save({"languages": []})[0] == 400, "no languages")
    check(save({"languages": ["en", "tr"], "defaultLanguage": "de"})[0] == 400, "default outside the list")
    check(save({"texts": {"menu.play": {"en": "Play"}}}, cookie=stranger)[0] == 404, "save on someone else")
    check(save({"texts": {"ok": {"en": "fine"}, "bad key!": {"en": "x"}}})[0] == 400 and draft_texts(owner, game_id) == {}, "a refused save keeps nothing")

    status, draft = save({
        "languages": ["en", "tr", "pt-BR"],
        "texts": {"menu.play": {"en": "Play", "tr": "Oyna", "pt-BR": "Jogar"}, "menu.quit": {"en": "Quit", "tr": "Çık"}, "shop.buy": {"en": "Buy {price}"}},
        "config": {"event.winter": {"type": "bool", "value": True}, "shop.gems": {"type": "int", "value": 120}, "match.seconds": {"type": "float", "value": 90.5},
                   "shop.offer": {"type": "json", "value": {"items": [1, 2]}}},
    })
    check(status == 200 and draft["changed"] and len(draft["texts"]) == 3 and len(draft["config"]) == 4, f"save the draft, got {status} {draft}")
    check(fetch("en")[0] == 404, "a draft isn't live")

    status, draft = post("publish", {})
    check(status == 200 and draft["liveVersion"] == 1 and not draft["changed"] and draft["versions"][0]["texts"] == 3, f"publish, got {status} {draft}")

    # The language of the client, its base, any of its base and then the default one
    status, etag, body = fetch("tr")
    check(status == 200 and body["language"] == "tr" and body["texts"]["menu.play"] == "Oyna" and body["version"] == 1, f"turkish, got {status} {body}")
    check(body["texts"]["shop.buy"] == "Buy {price}", "a missing text shows the default language")
    check(body["config"] == {"event.winter": True, "shop.gems": 120, "match.seconds": 90.5, "shop.offer": {"items": [1, 2]}}, "config comes with the texts")
    check(len(etag) == 32, "an etag comes with it")
    check(fetch("tr-TR")[2]["language"] == "tr", "tr-TR gets tr")
    check(fetch("tr_TR")[2]["language"] == "tr", "tr_TR of a device gets tr")
    check(fetch("pt")[2]["language"] == "pt-BR", "pt gets pt-BR")
    check(fetch("ja")[2]["language"] == "en", "an unknown language gets the default")
    check(fetch("")[2]["language"] == "en", "no language gets the default")

    # A game that has the version gets 304 and no body
    status, again, _ = fetch("tr", etag)
    check(status == 304 and again == etag, f"same version is 304, got {status}")
    check(fetch("tr", "W/" + etag)[0] == 200, "a weak tag of another form downloads again")
    check(fetch("en", etag)[0] == 200, "another language has another etag")

    # Deleting a language of a text and a whole key, then a second version
    status, draft = save({"texts": {"menu.quit": {"tr": None}, "shop.buy": None}, "config": {"shop.gems": {"type": "int", "value": 150}, "shop.offer": None}})
    check(status == 200 and draft_texts(owner, game_id)["menu.quit"] == {"en": "Quit"} and "shop.buy" not in draft_texts(owner, game_id), "delete a language and a key")
    check(fetch("tr", etag)[0] == 304, "the live version stays until a publish")
    check(post("publish", {})[1]["liveVersion"] == 2, "second version")

    status, new_etag, body = fetch("tr", etag)
    check(status == 200 and new_etag != etag and body["texts"]["menu.quit"] == "Quit" and body["config"]["shop.gems"] == 150 and "shop.offer" not in body["config"],
          f"a new version downloads, got {status} {body}")

    # A rollback makes the first version live again, the draft keeps the newest edits
    check(post("rollback", {"version": 7})[0] == 404, "unknown version")
    check(post("rollback", {"version": "1"})[0] == 400, "version is a number")
    status, draft = post("rollback", {"version": 1})
    check(status == 200 and draft["liveVersion"] == 1 and draft["changed"], "roll back")
    status, rolled, body = fetch("tr", new_etag)
    check(status == 200 and rolled == etag and body["version"] == 1, "the old version is live again")

    # The live version stays, another one goes, and its number is never given again
    check(post("versions/delete", {"version": 1})[0] == 409, "the live version can't be deleted")
    check(post("versions/delete", {"version": 9})[0] == 404, "an unknown version can't be deleted")
    check(post("versions/delete", {"version": 2}, cookie=stranger)[0] == 404, "a version of someone else")
    status, draft = post("versions/delete", {"version": 2})
    check(status == 200 and [item["version"] for item in draft["versions"]] == [1], f"delete a version, got {status} {draft}")
    status, draft = post("publish", {})
    check(status == 200 and draft["liveVersion"] == 3, f"a deleted number isn't used again, got {draft.get('liveVersion')}")

    # The default language follows the list when it leaves it
    status, draft = save({"languages": ["tr", "en"], "defaultLanguage": "tr"})
    check(status == 200 and draft["defaultLanguage"] == "tr", "change the default")
    status, draft = save({"languages": ["en"]})
    check(status == 200 and draft["defaultLanguage"] == "en", "a default that left the list moves to the first one")


def draft_texts(owner, game_id):
    draft = json.loads(call("GET", f"/api/game/content?id={game_id}", cookie=owner)[2])
    return {item["key"]: item["values"] for item in draft["texts"]}


def test_content_module():
    """Content is a module like the others: the same defaults, rate limits, address lists and SDK access, and only HTTP."""
    owner = new_account("content.module@example.com")
    game_id = json.loads(create_game(owner, "Content Module Game")[2])["game"]["id"]
    game = game_detail(owner, game_id)
    key = {"X-Ansekai-Key": game["apiKey"]}
    module = {"gameId": game_id, "module": "content", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls"}

    def limits(**values):
        body = {"gameId": game_id, "module": "content", "limits": {"rules": [], "allow": [], "block": [], **values}}
        check(call("POST", "/api/game/limits", body, cookie=owner)[0] == 200, f"limits of content {values}")

    def fetch():
        status, _, text = call("GET", "/api/content?language=en", extra=key)
        return status, json.loads(text) if text else {}

    settings = game["modules"]["content"]
    check(settings["mode"] == "http" and settings["sdkAccess"] is True and settings["limits"] == {"rules": [], "allow": [], "block": []}, f"the defaults of every module, got {settings}")

    check(call("POST", "/api/game/content/save", {"gameId": game_id, "texts": {"menu.play": {"en": "Play"}}}, cookie=owner)[0] == 200, "a text")
    check(call("POST", "/api/game/content/publish", {"gameId": game_id}, cookie=owner)[0] == 200, "published")
    check(fetch()[0] == 200, "open by default")

    # HTTP only: no other connection is saved and no socket or link opens for it
    for mode in ("websocket", "webtransport", "tcp", "udp"):
        check(call("POST", "/api/game/module", {**module, "mode": mode}, cookie=owner)[0] == 400, f"content refuses {mode}")
    check(call("POST", "/api/game/module", {**module, "mode": "http"}, cookie=owner)[0] == 200, "content keeps http")
    check(call("POST", "/api/link/session", {"module": "content"}, extra=key)[0] == 400, "no link for content")

    # A rule of the module stops a flood
    limits(rules=[{"scope": "ip", "windowSeconds": 60, "maxRequests": 3, "blockSeconds": 2}])
    check([fetch()[0] for _ in range(3)] == [200, 200, 200], "under the limit")
    status, body = fetch()
    check(status == 429 and body.get("error") == "rate_limited", f"over the limit, got {status} {body}")
    time.sleep(2.2)
    limits()
    check(fetch()[0] == 200, "no rules, no limit")

    # Address lists
    limits(block=["127.0.0.1"])
    status, body = fetch()
    check(status == 403 and body.get("error") == "ip_blocked", f"a blocked address, got {status} {body}")
    limits(allow=["10.0.0.0/8"])
    check(fetch()[1].get("error") == "ip_blocked", "an allow list stops others")
    limits()

    # SDK access off: only the panel reads it
    check(call("POST", "/api/game/module", {**module, "mode": "http", "sdkAccess": False}, cookie=owner)[0] == 200, "close content")
    check(fetch()[1].get("error") == "sdk_disabled", "a closed module refuses")
    check(call("GET", f"/api/game/content?id={game_id}", cookie=owner)[0] == 200, "the panel still reaches it")
    check(call("POST", "/api/game/module", {**module, "mode": "http", "sdkAccess": True}, cookie=owner)[0] == 200, "open content")
    check(fetch()[0] == 200, "open again")



def test_content_storage():
    # Content counts in the cloud saves like Player Data: the draft and the bundles of each kept version, and the plan stops them
    owner = new_account("content.storage@example.com")
    game_id = json.loads(create_game(owner, "Content Storage")[2])["game"]["id"]
    user_id = json.loads(call("GET", "/api/auth/me", cookie=owner)[2])["user"]["id"]

    def kept():
        return int(main_sql(f"SELECT COALESCE((SELECT content_bytes FROM game_storage WHERE game_id = '{game_id}'), 0)")), int(main_sql(f"SELECT storage_bytes FROM users WHERE id = '{user_id}'"))

    def save(body):
        status, _, text = call("POST", "/api/game/content/save", {"gameId": game_id, **body}, cookie=owner)
        return status, json.loads(text) if text else {}

    text_value = "x" * 3000
    check(save({"texts": {"menu.play": {"en": text_value}}})[0] == 200, "a text is saved")
    content, account = kept()
    check(content >= 3000 and account >= content, f"the draft counts for the game and the account, got {content} {account}")

    check(call("POST", "/api/game/content/publish", {"gameId": game_id}, cookie=owner)[0] == 200, "it is published")
    published, _ = kept()
    check(published >= content + 3000, f"the bundle of the version counts too, got {published}")

    check(save({"texts": {"menu.play": None}})[0] == 200, "the text goes")
    after, _ = kept()
    check(after <= published - 3000, f"its bytes go with it, got {after}")

    usage = json.loads(call("GET", f"/api/game/usage?id={game_id}", cookie=owner)[2])
    check(usage["storage"]["content"] == after, f"the panel shows it, got {usage['storage']}")

    # An account at the end of its cloud saves: a draft that grows is refused, one that shrinks isn't
    check(save({"texts": {"menu.keep": {"en": text_value}}})[0] == 200, "a text waits for the next version")
    _, real = kept()
    main_sql(f"UPDATE users SET storage_bytes = 1000 * 1000 * 1000 WHERE id = '{user_id}'")

    try:
        status, body = save({"texts": {"menu.more": {"en": text_value}}})
        check(status == 403 and body.get("error") == "storage_full", f"a draft past the plan is refused, got {status} {body}")
        check(main_sql(f"SELECT count(*) FROM content_texts WHERE game_id = '{game_id}' AND key = 'menu.more'") == "0", "and nothing of it stays")
        check(save({"texts": {"menu.small": {"en": "a"}}})[0] == 403, "even a small one")
        status = call("POST", "/api/game/content/publish", {"gameId": game_id}, cookie=owner)[0]
        check(status == 403, f"a new version past the plan is refused too, got {status}")
        check(main_sql(f"SELECT live_version FROM content_settings WHERE game_id = '{game_id}'") == "1", "and the live version stays")
    finally:
        main_sql(f"UPDATE users SET storage_bytes = {real} WHERE id = '{user_id}'")
