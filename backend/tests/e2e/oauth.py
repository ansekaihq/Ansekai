"""OAuth for programs that act for an account, and the MCP server of AI assistants on top of it."""
import base64
import hashlib
import json
import secrets
import threading
import time
import urllib.error
import urllib.parse
import urllib.request

from harness import *  # noqa: F401,F403

REDIRECT = "http://127.0.0.1:9999/callback"


def form(path, fields, extra=None):
    # The token endpoint takes a form like RFC 6749 says, programs send it that way
    request = urllib.request.Request(BASE + path, data=urllib.parse.urlencode(fields).encode(), method="POST",
                                     headers={**PANEL, "Content-Type": "application/x-www-form-urlencoded", **(extra or {})})

    try:
        response = opener.open(request, timeout=5)
    except urllib.error.HTTPError as error:
        response = error

    text = response.read().decode()

    return response.code if hasattr(response, "code") else response.status, json.loads(text) if text else {}


def challenge_of(verifier):
    return base64.urlsafe_b64encode(hashlib.sha256(verifier.encode()).digest()).decode().rstrip("=")


def register(redirects=None, **fields):
    status, _, text = call("POST", "/oauth/register", {"client_name": "Test assistant", "redirect_uris": [REDIRECT] if redirects is None else redirects, **fields})

    return status, json.loads(text)


def authorize(client, scopes, verifier, state="a state", redirect=REDIRECT, **extra):
    query = {"response_type": "code", "client_id": client, "redirect_uri": redirect, "state": state, "code_challenge": challenge_of(verifier),
             "code_challenge_method": "S256", "scope": " ".join(scopes), "resource": PUBLIC + "/mcp", **extra}
    status, headers, _ = call("GET", "/oauth/authorize?" + urllib.parse.urlencode(query))

    return status, headers.get("Location", "")


def location_values(location):
    return dict(urllib.parse.parse_qsl(urllib.parse.urlparse(location).query))


def consent(owner, client, scopes, games="all", verifier=None):
    """The whole way of a program to its tokens: authorize, the user allows it on the consent page, the code becomes tokens."""
    verifier = verifier or secrets.token_urlsafe(48)
    status, location = authorize(client, scopes, verifier)
    check(status == 302 and location.startswith(PUBLIC + "/connect?request="), f"authorize sends the user to the consent page, got {status} {location}")
    request = location_values(location)["request"]
    status, _, text = call("POST", "/api/oauth/approve", {"request": request, "scopes": scopes, "games": games}, cookie=owner)
    check(status == 200, f"the user allows it, got {status} {text}")
    back = location_values(json.loads(text)["redirect"])
    check(back.get("state") == "a state" and back.get("iss") == PUBLIC and back.get("code"), f"back to the program with code, state and issuer, got {back}")
    status, tokens = form("/oauth/token", {"grant_type": "authorization_code", "code": back["code"], "redirect_uri": REDIRECT, "client_id": client, "code_verifier": verifier})
    check(status == 200 and tokens["token_type"] == "Bearer" and tokens["access_token"].startswith("ansekai_at_") and tokens["refresh_token"].startswith("ansekai_rt_"),
          f"the code becomes a pair of tokens, got {status} {tokens}")

    return tokens, back["code"], verifier


def with_token(token, method, path, body=None):
    status, _, text = call(method, path, body, extra={"Authorization": f"Bearer {token}"})

    return status, text


def test_oauth():
    owner = new_account("oauth.owner@example.com")
    stranger = new_account("oauth.stranger@example.com")
    check(give_plan(owner, "live") == 200 and give_plan(stranger, "live") == 200, "plans for games")
    first = json.loads(create_game(owner, "OAuth First")[2])["game"]["id"]
    second = json.loads(create_game(owner, "OAuth Second")[2])["game"]["id"]
    foreign = json.loads(create_game(stranger, "Not Theirs")[2])["game"]["id"]

    # Programs find everything from the metadata
    status, _, text = call("GET", "/.well-known/oauth-authorization-server")
    meta = json.loads(text)
    check(status == 200 and meta["issuer"] == PUBLIC and meta["token_endpoint"] == PUBLIC + "/oauth/token" and meta["code_challenge_methods_supported"] == ["S256"],
          f"authorization server metadata, got {status} {text}")
    status, _, text = call("GET", "/.well-known/oauth-protected-resource/mcp")
    check(status == 200 and json.loads(text)["resource"] == PUBLIC + "/mcp" and json.loads(text)["authorization_servers"] == [PUBLIC], "resource metadata of /mcp")

    # Registration takes only safe ways back
    for bad in (["javascript:alert(1)"], ["http://evil.example/callback"], ["https://a.example/#x"], []):
        check(register(bad)[0] == 400, f"a redirect like {bad} is refused")
    check(register(["cursor://anysphere.cursor-retrieval/oauth/callback"])[0] == 201, "the scheme of an app is a way back")
    for hidden in ("https://ansekai.dev@evil.example/cb", "http://localhost:80@evil.example/cb"):
        check(register([hidden])[0] == 400, f"a name before an @ hides the host of {hidden}")
    for odd in ("https://a.example/cb javascript:alert(1)", "https://a.example/{cb}", 'https://a.example/"cb"', "https://a.example\\@evil.example/", "https://a.example/\ncb"):
        check(register([odd])[0] == 400, f"an address has no letters like in {odd!r}")
    check(register(logo_uri="http://a.example/logo.png")[0] == 400, "a logo comes over https")
    status, logo_client = register(logo_uri="https://a.example/logo.png")
    check(status == 201 and logo_client["logo_uri"] == "https://a.example/logo.png", "and is kept")
    status, client = register()
    check(status == 201 and client["client_id"].startswith("ansekai_client_") and "client_secret" not in client, f"a public client, got {status} {client}")
    client = client["client_id"]

    # Errors before a safe way back stay on the consent page, later ones go back to the program
    verifier = secrets.token_urlsafe(48)
    status, location = authorize("ansekai_client_nobody", ["games:read"], verifier)
    check(status == 302 and location.endswith("/connect?error=unknown_client"), f"an unknown client, got {location}")
    status, location = authorize(client, ["games:read"], verifier, redirect="http://127.0.0.1:9999/other")
    check(status == 302 and location.endswith("/connect?error=unknown_redirect"), f"an address the client didn't register, got {location}")
    # A wrong request stays here too: a client anyone registered would make the server a redirect to its address
    status, location = authorize(client, ["games:read"], verifier, code_challenge_method="plain")
    check(status == 302 and location.endswith("/connect?error=invalid_request"), f"PKCE is not optional, got {location}")
    status, location = authorize(client, ["everything:please"], verifier)
    check(location.endswith("/connect?error=invalid_scope"), f"an unknown scope, got {location}")
    status, location = authorize(client, ["games:read"], verifier, resource="https://other.example/mcp")
    check(location.endswith("/connect?error=invalid_target"), f"a token for another server, got {location}")

    # A comma is a letter of an address, not the end of one: the piece after it was never registered
    comma = "https://a.example/cb?a=1,javascript:alert(1)//"
    status, listed = register([comma])
    check(status == 201 and listed["redirect_uris"] == [comma], f"an address with a comma is one address, got {status} {listed}")
    status, location = authorize(listed["client_id"], ["games:read"], verifier, redirect="javascript:alert(1)//")
    check(status == 302 and location.endswith("/connect?error=unknown_redirect"), f"its second half is no way back, got {location}")
    status, location = authorize(listed["client_id"], ["games:read"], verifier, redirect=comma)
    request = location_values(location)["request"]
    status, _, text = call("POST", "/api/oauth/deny", {"request": request}, cookie=owner)
    check(status == 200 and json.loads(text)["redirect"].startswith(comma + "&"), f"the whole address is, got {text}")

    # What an older build stored is checked again at every step
    sql(DATABASE, f"UPDATE oauth_clients SET redirect_uris = ARRAY['https://a.example/cb', 'javascript:alert(1)//'] WHERE id = '{listed['client_id']}'")
    status, location = authorize(listed["client_id"], ["games:read"], verifier, redirect="javascript:alert(1)//")
    check(location.endswith("/connect?error=unknown_redirect"), f"a stored script is no way back, got {location}")
    status, location = authorize(listed["client_id"], ["games:read"], verifier, redirect="https://a.example/cb")
    request = location_values(location)["request"]
    sql(DATABASE, f"UPDATE oauth_requests SET redirect_uri = 'javascript:alert(1)//' WHERE id = '{request}'")
    for way in ("approve", "deny"):
        body = {"request": request, "scopes": ["games:read"], "games": "all"}
        check(call("POST", f"/api/oauth/{way}", body, cookie=owner)[0] == 404, f"a waiting request with one can't be answered with {way}")

    # Only a signed in person decides on the consent page, the user may give less but never more
    status, location = authorize(client, ["games:read", "code:read"], verifier)
    request = location_values(location)["request"]
    check(call("GET", f"/api/oauth/request?id={request}")[0] == 401, "the consent page needs a session")
    status, _, text = call("GET", f"/api/oauth/request?id={request}", cookie=owner)
    detail = json.loads(text)
    check(status == 200 and detail["client"]["name"] == "Test assistant" and detail["scopes"] == ["games:read", "code:read"] and len(detail["games"]) == 2,
          f"the consent page shows the program, its scopes and the games, got {text}")
    check(call("POST", "/api/oauth/approve", {"request": request, "scopes": ["code:write"], "games": "all"}, cookie=owner)[0] == 400, "a scope it didn't ask for")
    check(call("POST", "/api/oauth/approve", {"request": request, "scopes": ["games:read"], "games": [foreign]}, cookie=owner)[0] == 400, "a game of someone else")
    status, _, text = call("POST", "/api/oauth/deny", {"request": request}, cookie=owner)
    check(status == 200 and location_values(json.loads(text)["redirect"]).get("error") == "access_denied", "deny goes back with access_denied")
    check(call("POST", "/api/oauth/approve", {"request": request, "scopes": ["games:read"], "games": "all"}, cookie=owner)[0] == 404, "a denied request is gone")

    # The whole way, then what the token reaches
    scopes = ["games:read", "code:read", "code:write"]
    tokens, code, verifier = consent(owner, client, scopes)
    access = tokens["access_token"]
    status, text = with_token(access, "GET", "/api/games")
    check(status == 200 and {game["id"] for game in json.loads(text)["games"]} == {first, second}, f"the token lists the games, got {status} {text}")
    check(with_token(access, "GET", f"/api/game?id={first}")[0] == 200, "and reads one")
    source = "ansekai.rpc('hello', function(ctx) return 'hi' end)"
    status, text = with_token(access, "POST", "/api/game/plugins/create", {"gameId": first, "name": "hello", "source": source})
    check(status == 201, f"code:write makes a plugin, got {status} {text}")
    plugin = json.loads(text)["plugin"]["id"] if "plugin" in json.loads(text) else json.loads(text)["id"]
    status, text = with_token(access, "POST", "/api/game/plugins/publish", {"gameId": first, "pluginId": plugin})
    check(status in (401, 404), f"but can't publish without code:publish, got {status} {text}")
    check(with_token(access, "POST", "/api/game/delete", {"gameId": first, "name": "OAuth First"})[0] in (401, 404), "a game is never deleted by a token")
    check(with_token(access, "GET", "/api/auth/me")[0] == 401, "the account itself is not for a token")
    check(with_token(access, "GET", f"/api/game?id={foreign}")[0] in (401, 404), "a game of someone else stays theirs")
    check(with_token(access, "GET", "/api/oauth/apps")[0] == 401 and with_token(access, "POST", "/api/oauth/approve", {"request": request})[0] == 401,
          "a token can't allow programs or list them")
    check(with_token("ansekai_at_" + "0" * 64, "GET", "/api/games")[0] == 401, "a made up token")

    # A code used again was stolen: it fails and what the first use gave ends
    status, answer = form("/oauth/token", {"grant_type": "authorization_code", "code": code, "redirect_uri": REDIRECT, "client_id": client, "code_verifier": verifier})
    check(status == 400 and answer["error"] == "invalid_grant", f"a code works once, got {status} {answer}")
    check(with_token(access, "GET", "/api/games")[0] == 401, "and the tokens it gave end")

    # PKCE and the way back must match
    verifier = secrets.token_urlsafe(48)
    status, location = authorize(client, scopes, verifier)
    request = location_values(location)["request"]
    code = location_values(json.loads(call("POST", "/api/oauth/approve", {"request": request, "scopes": scopes, "games": "all"}, cookie=owner)[2])["redirect"])["code"]
    check(form("/oauth/token", {"grant_type": "authorization_code", "code": code, "redirect_uri": REDIRECT, "client_id": client, "code_verifier": secrets.token_urlsafe(48)})[0] == 400,
          "a wrong verifier")

    # Refresh gives a new pair and ends the old one, a refresh token used twice ends the whole line
    tokens, _, _ = consent(owner, client, scopes)
    status, fresh = form("/oauth/token", {"grant_type": "refresh_token", "refresh_token": tokens["refresh_token"], "client_id": client})
    check(status == 200 and fresh["access_token"] != tokens["access_token"] and fresh["scope"] == " ".join(scopes), f"refresh, got {status} {fresh}")
    check(with_token(tokens["access_token"], "GET", "/api/games")[0] == 401 and with_token(fresh["access_token"], "GET", "/api/games")[0] == 200, "the old access ends, the new one works")
    status, answer = form("/oauth/token", {"grant_type": "refresh_token", "refresh_token": tokens["refresh_token"], "client_id": client})
    check(status == 400 and with_token(fresh["access_token"], "GET", "/api/games")[0] == 401, "an old refresh token ends every token of its line")
    _, other = register()
    tokens, _, _ = consent(owner, client, scopes)
    check(form("/oauth/token", {"grant_type": "refresh_token", "refresh_token": tokens["refresh_token"], "client_id": other["client_id"]})[0] == 400,
          "a refresh token belongs to its own client")

    # Some games: the others don't exist for the token
    tokens, _, _ = consent(owner, client, ["games:read"], games=[first])
    access = tokens["access_token"]
    check(with_token(access, "GET", f"/api/game?id={first}")[0] == 200 and with_token(access, "GET", f"/api/game?id={second}")[0] in (401, 404),
          "a grant of one game reaches only that one")
    check(with_token(access, "GET", "/api/games")[0] == 401, "and never lists the others")

    # Revocation and the account page
    tokens, _, _ = consent(owner, client, ["games:read"])
    status, _ = form("/oauth/revoke", {"token": tokens["refresh_token"], "client_id": client})
    check(status == 200 and with_token(tokens["access_token"], "GET", "/api/games")[0] == 401, "revoking the refresh token ends its access token")
    tokens, _, _ = consent(owner, client, ["games:read", "metrics:read"])
    status, _, text = call("GET", "/api/oauth/apps", cookie=owner)
    apps = json.loads(text)["apps"]
    check(status == 200 and any(app["client"] == client and app["scopes"] == ["games:read", "metrics:read"] and app["games"] is None for app in apps),
          f"the account page lists the program with what it may do, got {text}")
    check(call("POST", "/api/oauth/apps/revoke", {"client": client}, cookie=stranger)[0] == 404, "someone else can't take it back")
    check(call("POST", "/api/oauth/apps/revoke", {"client": client}, cookie=owner)[0] == 200, "the owner takes it back")
    check(with_token(tokens["access_token"], "GET", "/api/games")[0] == 401, "and every token of it ends")

    # A confidential client proves itself with its secret
    status, secret_client = register(token_endpoint_auth_method="client_secret_post")
    check(status == 201 and secret_client["client_secret"].startswith("ansekai_cs_"), f"a confidential client gets a secret once, got {secret_client}")
    verifier = secrets.token_urlsafe(48)
    status, location = authorize(secret_client["client_id"], ["games:read"], verifier)
    request = location_values(location)["request"]
    code = location_values(json.loads(call("POST", "/api/oauth/approve", {"request": request, "scopes": ["games:read"], "games": "all"}, cookie=owner)[2])["redirect"])["code"]
    fields = {"grant_type": "authorization_code", "code": code, "redirect_uri": REDIRECT, "client_id": secret_client["client_id"], "code_verifier": verifier}
    check(form("/oauth/token", fields)[0] == 401, "without its secret it is no one")
    basic = base64.b64encode(f"{secret_client['client_id']}:{secret_client['client_secret']}".encode()).decode()
    check(form("/oauth/token", fields, extra={"Authorization": f"Basic {basic}"})[0] == 200, "with its secret in Basic it gets tokens")


def test_oauth_ends():
    """What a program holds ends with the password of the account, also while it is being made, and a copied refresh token is found out however old it is."""
    owner = new_account("oauth.ends@example.com")
    _, client = register()
    client = client["client_id"]

    def refresh(token):
        return form("/oauth/token", {"grant_type": "refresh_token", "refresh_token": token, "client_id": client})

    def new_password(email, password):
        before = len(code_mails(email, "reset_code"))
        ticket = json.loads(call("POST", "/api/auth/forgot", {"email": email})[2])["code"]["ticket"]
        status, headers, text = call("POST", "/api/auth/reset", {"ticket": ticket, "code": new_code(email, "reset_code", before), "password": password})
        check(status == 200, f"a new password, got {status} {text}")
        return session_cookie(headers)

    # A code that nobody traded yet
    verifier = secrets.token_urlsafe(48)
    status, location = authorize(client, ["games:read"], verifier)
    request = location_values(location)["request"]
    code = location_values(json.loads(call("POST", "/api/oauth/approve", {"request": request, "scopes": ["games:read"], "games": "all"}, cookie=owner)[2])["redirect"])["code"]
    owner = new_password("oauth.ends@example.com", "a second password")
    status, answer = form("/oauth/token", {"grant_type": "authorization_code", "code": code, "redirect_uri": REDIRECT, "client_id": client, "code_verifier": verifier})
    check(status == 400 and answer["error"] == "invalid_grant", f"a code from before a new password gives nothing, got {status} {answer}")

    # A refresh that is on its way while everything ends: its last statement waits for the program, the end comes meanwhile and takes the new pair too
    def refreshed_during(what):
        tokens, _, _ = consent(owner, client, ["games:read"])
        answers = {}
        held = threading.Thread(target=main_sql, args=(f"BEGIN; SELECT 1 FROM oauth_clients WHERE id = '{client}' FOR UPDATE; SELECT pg_sleep(2); COMMIT",))
        asked = threading.Thread(target=lambda: answers.update(refresh=refresh(tokens["refresh_token"])))
        ends = threading.Thread(target=lambda: answers.update(ends=what(tokens)))
        held.start()
        time.sleep(0.6)
        asked.start()
        time.sleep(0.6)
        ends.start()

        for thread in (held, asked, ends):
            thread.join()

        status, fresh = answers["refresh"]

        if status == 200:
            check(with_token(fresh["access_token"], "GET", "/api/games")[0] == 401 and refresh(fresh["refresh_token"])[0] == 400, "the pair that was made meanwhile ends too")

        return answers["ends"]

    owner = refreshed_during(lambda tokens: new_password("oauth.ends@example.com", "a third password"))
    refreshed_during(lambda tokens: form("/oauth/revoke", {"token": tokens["access_token"], "client_id": client}))
    refreshed_during(lambda tokens: call("POST", "/api/oauth/apps/revoke", {"client": client}, cookie=owner))

    # A refresh token copied weeks ago: its record is long gone, the token still tells whose it was
    tokens, _, _ = consent(owner, client, ["games:read"])
    copied = tokens["refresh_token"]
    status, second = refresh(copied)
    check(status == 200, "a refresh")
    main_sql("UPDATE oauth_tokens SET rotated_at = now() - interval '9 days' WHERE rotated_at IS NOT NULL")
    status, third = refresh(second["refresh_token"])
    check(status == 200 and main_sql(f"SELECT count(*) FROM oauth_tokens WHERE refresh_hash = '{hashlib.sha256(copied.encode()).hexdigest()}'") == "0", "old records go")
    check(refresh("ansekai_rt_" + "0" * 96)[0] == 400 and with_token(third["access_token"], "GET", "/api/games")[0] == 200, "a made up token ends nothing")
    check(refresh(copied)[0] == 400 and with_token(third["access_token"], "GET", "/api/games")[0] == 401, "the copied one gives nothing and ends its line")

    # One from before tokens named their line keeps its record until it runs out
    tokens, _, _ = consent(owner, client, ["games:read"])
    older = "ansekai_rt_" + secrets.token_hex(32)
    main_sql(f"UPDATE oauth_tokens SET refresh_hash = '{hashlib.sha256(older.encode()).hexdigest()}', names_family = false "
             f"WHERE refresh_hash = '{hashlib.sha256(tokens['refresh_token'].encode()).hexdigest()}'")
    status, second = refresh(older)
    check(status == 200, f"an older token still works, got {status} {second}")
    main_sql("UPDATE oauth_tokens SET rotated_at = now() - interval '9 days' WHERE rotated_at IS NOT NULL")
    status, third = refresh(second["refresh_token"])
    check(status == 200 and refresh(older)[0] == 400 and with_token(third["access_token"], "GET", "/api/games")[0] == 401, "and is found out after nine days")


def mcp(token, method, params=None, id=1):
    body = {"jsonrpc": "2.0", "method": method, **({"id": id} if id is not None else {}), **({"params": params} if params is not None else {})}
    status, headers, text = call("POST", "/mcp", body, extra={"Authorization": f"Bearer {token}"} if token else None)

    return status, headers, json.loads(text) if text else None


def tool(token, name, arguments):
    status, _, answer = mcp(token, "tools/call", {"name": name, "arguments": arguments})
    check(status == 200 and "result" in answer, f"{name} answers, got {status} {answer}")
    result = answer["result"]

    return result["isError"], result["content"][0]["text"]


def test_mcp():
    owner = new_account("mcp.owner@example.com")
    check(give_plan(owner, "live") == 200, "plan for games")
    game = json.loads(create_game(owner, "MCP Game")[2])["game"]["id"]
    _, client = register()
    client = client["client_id"]

    # Without a token the assistant learns where to sign in
    status, headers, _ = mcp(None, "initialize", {"protocolVersion": "2025-06-18"})
    check(status == 401 and 'resource_metadata="' + PUBLIC + '/.well-known/oauth-protected-resource/mcp"' in headers.get("WWW-Authenticate", ""),
          f"401 points to the resource metadata, got {status} {headers.get('WWW-Authenticate')}")
    status, headers, _ = mcp("ansekai_at_" + "0" * 64, "ping")
    check(status == 401 and 'error="invalid_token"' in headers.get("WWW-Authenticate", ""), "a token that ended says so")
    check(call("GET", "/mcp")[0] == 405, "there is no stream to open")

    tokens, _, _ = consent(owner, client, ["games:read", "code:read", "code:write", "logs:read"])
    token = tokens["access_token"]

    status, _, answer = mcp(token, "initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test", "version": "1"}})
    result = answer["result"]
    check(status == 200 and result["protocolVersion"] == "2025-06-18" and result["serverInfo"]["name"] == "ansekai" and "tools" in result["capabilities"],
          f"initialize, got {answer}")
    check(mcp(token, "initialize", {"protocolVersion": "1999-01-01"})[2]["result"]["protocolVersion"] == "2025-11-25", "an unknown version gets the newest")
    check(mcp(token, "notifications/initialized", id=None)[0] == 202, "a notification needs no answer")
    check(mcp(token, "ping")[2]["result"] == {}, "ping")

    # The id comes back in the answer: a text, a number or null, and nothing in a request goes deeper than a value may
    check(mcp(token, "ping", id="a")[2]["id"] == "a", "an id is a text or a number")
    check(all(mcp(token, "ping", id=wrong)[0] == 400 for wrong in ([1], {"a": 1}, True)), "nothing else is an id")

    for text in ('{"jsonrpc":"2.0","method":"ping","id":' + "[" * 200000 + "]" * 200000 + "}", '{"jsonrpc":"2.0","method":"tools/call","id":1,"params":' + '{"a":' * 60000 + "1" + "}" * 60000 + "}"):
        status = raw_call("POST", "/mcp", text.encode(), {"Authorization": f"Bearer {token}", "Content-Type": "application/json"})[0]
        check(status == 400, f"a message as deep as a well, got {status}")

    # The panel takes big bodies for graphs of Kumi, texts and rooms
    deep = "[" * 100000 + "]" * 100000

    for path, body in (("/api/game/plugins/create", f'{{"gameId":"{game}","name":"deep","source":"","graph":{{"a":{deep}}}}}'),
                       ("/api/game/loops/create", f'{{"gameId":"{game}","name":"deep","source":"","graph":{{"a":{deep}}}}}'),
                       ("/api/game/rooms/create", f'{{"gameId":"{game}","name":"deep","source":"","graph":{{"a":{deep}}}}}'),
                       ("/api/game/rooms/open", f'{{"gameId":"{game}","template":"deep","data":{deep}}}'),
                       ("/api/game/content/save", f'{{"gameId":"{game}","config":{{"deep":{{"type":"json","value":{deep}}}}}}}')):
        status = raw_call("POST", path, body.encode(), {"Cookie": owner, "Content-Type": "application/json"})[0]
        check(400 <= status < 500, f"{path} takes nothing that deep, got {status}")

    check(mcp(token, "ping")[2]["result"] == {}, "the server is still there")

    # Only the tools of the allowed scopes
    names = {item["name"] for item in mcp(token, "tools/list")[2]["result"]["tools"]}
    check({"list_games", "read_code", "save_code", "test_code", "read_logs", "search_docs"} <= names and "publish_code" not in names and "read_data" not in names,
          f"tools follow the scopes, got {sorted(names)}")
    check(mcp(token, "tools/call", {"name": "publish_code", "arguments": {}})[2]["error"]["code"] == -32602, "a tool outside the scopes doesn't exist")

    # The flow of an assistant: find the game, write a plugin, try it, read the logs
    error, text = tool(token, "list_games", {})
    check(not error and game in text, f"list_games, got {text}")
    error, text = tool(token, "create_code", {"gameId": game, "kind": "plugin", "name": "greet", "source": "ansekai.rpc('hello', function(ctx) print('called') return 'hi' end)"})
    check(not error, f"create_code, got {text}")
    created = json.loads(text)
    plugin = created["plugin"]["id"] if "plugin" in created else created["id"]
    error, text = tool(token, "test_code", {"gameId": game, "kind": "plugin", "id": plugin, "source": "ansekai.rpc('hello', function(ctx) return 'tested' end)", "handler": "hello"})
    check(not error and json.loads(text).get("value") == "tested", f"test_code runs it once, got {text}")
    error, text = tool(token, "save_code", {"gameId": game, "kind": "plugin", "id": plugin, "source": "ansekai.rpc('hello', function(ctx) return 'v2' end)"})
    check(not error, f"save_code, got {text}")
    error, text = tool(token, "read_code", {"gameId": game, "kind": "plugin", "id": plugin})
    check(not error and "v2" in text, f"read_code reads what was saved, got {text[:300]}")
    error, text = tool(token, "read_logs", {"gameId": game, "kind": "plugin"})
    check(not error and "lines" in json.loads(text), f"read_logs, got {text[:300]}")
    error, text = tool(token, "search_docs", {"query": "claude mcp add"})
    check(not error and any(result["slug"] == "ai-assistants" for result in json.loads(text)["results"]), f"search_docs finds the page of assistants, got {text[:300]}")

    # Letters of more than a byte: a piece and a long page are cut between two of them, wherever the cut falls
    for shift in range(3):
        words = "x" * shift + "şığ" * 400 + " zzletters " + "€" * 600
        main_sql(f"INSERT INTO docs (slug, title, section, body, published) VALUES ('letters-{shift}', 'Harfler', 'Test', '{words}', true)")

    long_page = "a" + "€" * 60000
    main_sql(f"INSERT INTO docs (slug, title, section, body, published) SELECT 'letters-long', 'Long', 'Test', 'a' || repeat('€', {len(long_page) - 1}), true")
    error, text = tool(token, "search_docs", {"query": "zzletters"})
    pieces = [result["piece"] for result in json.loads(text)["results"]]
    check(not error and len(pieces) == 3 and all("zzletters" in piece and "\ufffd" not in piece for piece in pieces), f"pieces of whole letters, got {text[:200]}")
    error, text = tool(token, "read_doc", {"slug": "letters-long"})
    check(not error and text.endswith("(cut, the answer was longer)") and "\ufffd" not in text, f"a long page is cut after a whole letter, got {text[-80:]}")
    main_sql("DELETE FROM docs WHERE slug LIKE 'letters-%'")
    check(mcp(token, "initialize", {"protocolVersion": 5})[0] == 200, "a version that is no text is an unknown one")
    error, text = tool(token, "read_doc", {"slug": "ai-assistants"})
    check(not error and "/mcp" in text, f"read_doc reads it, got {text[:200]}")
    error, text = tool(token, "call_api", {"method": "GET", "path": "/api/game/realtime", "query": {"id": game}})
    check(error and "Not allowed" in text, f"call_api outside the scopes is not allowed, got {text}")
    error, text = tool(token, "call_api", {"method": "GET", "path": "/api/admin/users"})
    check(error, "call_api never leaves /api/game")
    error, text = tool(token, "save_code", {"gameId": game, "kind": "plugin"})
    check(error and "Missing" in text, "a missing argument is told")

    # JSON-RPC itself
    status, _, text = call("POST", "/mcp", None, extra={"Authorization": f"Bearer {token}", "Content-Type": "application/json"})
    check(status == 400, "an empty body is a parse error")
    check(mcp(token, "resources/list")[2]["error"]["code"] == -32601, "an unknown method")

    # What an assistant needs to set a game up: the routes it can call, sign in methods, the settings of a room
    error, text = tool(token, "list_api_routes", {})
    routes = json.loads(text)["routes"]
    check(not error and any(route["path"] == "/api/game/plugins/save" and route["allowed"] for route in routes)
          and any(route["path"] == "/api/game/module" and not route["allowed"] for route in routes), "list_api_routes tells what call_api reaches")
    error, text = tool(token, "search_docs", {"query": "pricing overview rooms"})
    check(not error and json.loads(text)["results"], f"a search of a few words finds pages with any of them, got {text[:200]}")
    error, text = tool(token, "search_docs", {"query": "zzqx"})
    check(not error and json.loads(text)["results"] == [] and json.loads(text)["all"], "nothing found lists every page")
    tokens, _, _ = consent(owner, client, ["games:read", "games:write", "code:read", "code:write"])
    setter = tokens["access_token"]
    error, text = tool(setter, "set_sign_in_methods", {"gameId": game, "guest": True})
    check(not error and game_detail(owner, game)["authMethods"]["guest"] is True, f"set_sign_in_methods turns guests on, got {text}")
    error, text = tool(setter, "create_code", {"gameId": game, "kind": "room", "name": "lobby", "source": "ansekai.tick(function() end)",
                                               "settings": {"tickRate": 32, "playersOpen": True}})
    check(not error, f"a room template with its settings, got {text}")
    room = json.loads(text)["id"]
    error, text = tool(setter, "read_code", {"gameId": game, "kind": "room", "id": room})
    template = json.loads(text)["template"]
    check(not error and template["tickRate"] == 32 and template["playersOpen"] is True, f"the settings are kept, got {text[:300]}")
    error, text = tool(setter, "save_code", {"gameId": game, "kind": "room", "id": room, "source": "ansekai.tick(function() end)", "settings": {"tickRate": 16}})
    error, text = tool(setter, "read_code", {"gameId": game, "kind": "room", "id": room})
    check(json.loads(text)["template"]["tickRate"] == 16 and json.loads(text)["template"]["playersOpen"] is True, "a save changes only the settings it names")

    # Content: an assistant translates the texts and publishes them when the user says so
    tokens, _, _ = consent(owner, client, ["games:read", "data:read", "data:write"])
    writer = tokens["access_token"]
    error, text = tool(writer, "save_content", {"gameId": game, "languages": ["en", "tr"], "texts": {"menu.play": {"en": "Play", "tr": "Oyna"}},
                                                "config": {"shop.gems": {"type": "int", "value": 120}}})
    check(not error and json.loads(text)["changed"], f"save_content, got {text[:300]}")
    error, text = tool(writer, "read_content", {"gameId": game})
    check(not error and json.loads(text)["texts"][0]["values"]["tr"] == "Oyna", f"read_content, got {text[:300]}")
    error, text = tool(writer, "publish_content", {"gameId": game})
    check(not error and json.loads(text)["liveVersion"] == 1, f"publish_content, got {text[:300]}")
    key = game_detail(owner, game)["apiKey"]
    status, _, text = call("GET", "/api/content?language=tr", extra={"X-Ansekai-Key": key})
    check(status == 200 and json.loads(text)["texts"]["menu.play"] == "Oyna", "the game gets what the assistant published")
    error, text = tool(writer, "publish_content", {"gameId": game, "version": 9})
    check(error, "an unknown version can't be made live")

    # A grant of one game: the assistant sees only that one
    other = json.loads(create_game(owner, "MCP Other")[2])["game"]["id"]
    tokens, _, _ = consent(owner, client, ["games:read", "logs:read"], games=[game])
    error, text = tool(tokens["access_token"], "list_games", {})
    check(not error and game in text and other not in text, f"list_games shows only the games of the grant, got {text}")
    error, text = tool(tokens["access_token"], "read_logs", {"gameId": other, "kind": "plugin"})
    check(error, "and no logs of the others")


def test_docs_mcp(admin, path):
    # The docs over MCP for everybody: no sign in, two tools, and nothing else of the server behind the address
    visitor = {"X-Ansekai-Client": "198.18.7.1"}

    def docs(method, params=None, id=1, extra=None):
        body = {"jsonrpc": "2.0", "method": method, **({"id": id} if id is not None else {}), **({"params": params} if params is not None else {})}
        status, headers, text = call("POST", "/mcp/docs", body, extra=extra)

        return status, headers, json.loads(text) if text else None

    def ask(name, arguments):
        status, _, answer = docs("tools/call", {"name": name, "arguments": arguments})
        check(status == 200 and "result" in answer, f"{name} answers, got {status} {answer}")

        return answer["result"]["isError"], answer["result"]["content"][0]["text"]

    def search(query):
        error, text = ask("search_docs", {"query": query})
        check(not error, f"search for {query}, got {text[:300]}")

        return json.loads(text)["results"]

    def read(**arguments):
        error, text = ask("read_doc", arguments)
        check(not error, f"read_doc with {arguments}, got {text[:300]}")

        return json.loads(text)["doc"]

    def site():
        return json.loads(call("GET", "/api/site")[2])

    before = {key: site()[key] for key in ("public", "landing", "signIn", "signUp", "language", "docsUrl")}

    def settings(**values):
        status, _, text = call("POST", "/api/admin/settings", {**before, **values}, cookie=admin, extra={"X-Ansekai-Admin": path})
        check(status == 200, f"settings of the site, got {status} {text}")

    settings(public=True, docsUrl="")

    # An assistant connects from anywhere, without a token
    status, headers, answer = docs("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test", "version": "1"}}, extra=visitor)
    check(status == 200 and answer["result"]["protocolVersion"] == "2025-06-18" and answer["result"]["serverInfo"]["name"] == "ansekai-docs", f"initialize without a sign in, got {status} {answer}")
    check("search_docs" in answer["result"]["instructions"] and headers["Access-Control-Allow-Origin"] == "*" and "WWW-Authenticate" not in headers, "with instructions of its own")
    check(answer["result"]["serverInfo"]["version"] == "1", "it doesn't tell which build runs here")
    check(docs("notifications/initialized", id=None, extra=visitor)[0] == 202 and docs("ping", extra=visitor)[2]["result"] == {}, "the rest of the protocol")
    check(call("GET", "/mcp/docs", extra=visitor)[0] == 405 and call("DELETE", "/mcp/docs", extra=visitor)[0] == 405, "there is no stream to open")
    status, headers, _ = call("OPTIONS", "/mcp/docs", extra=visitor)
    check(status == 204 and headers["Access-Control-Allow-Origin"] == "*" and "POST" in headers["Access-Control-Allow-Methods"], "a page of another site may ask too")
    check(call("GET", "/mcp/docs/x", extra=visitor)[0] == 404, "nothing below it")

    # Two tools for everybody, a token of an account opens no more of them and a wrong one closes nothing
    owner = new_account("docs.mcp@example.com")
    _, client = register()
    tokens, _, _ = consent(owner, client["client_id"], ["games:read", "code:read"])

    for authorization in (None, f"Bearer {tokens['access_token']}", "Bearer ansekai_at_" + "0" * 64, "Basic x"):
        extra = {**visitor, **({"Authorization": authorization} if authorization else {})}
        status, _, answer = docs("tools/list", extra=extra)
        check(status == 200 and [item["name"] for item in answer["result"]["tools"]] == ["search_docs", "read_doc"], f"two tools with {authorization}, got {status} {answer}")

        for name in ("list_games", "list_api_routes", "call_api", ""):
            status, _, answer = docs("tools/call", {"name": name, "arguments": {"method": "GET", "path": "/api/games"}}, extra=extra)
            check(status == 200 and answer["error"]["code"] == -32602, f"no tool {name} with {authorization}, got {status} {answer}")

    check(docs("resources/list")[2]["error"]["code"] == -32601, "an unknown method")
    check(mcp(None, "ping")[0] == 401, "the address beside it still asks for a sign in")

    # A question is short: 16 KB of body and not a byte more
    message = b'{"jsonrpc":"2.0","method":"ping","id":1}'
    plain = {"Content-Type": "application/json"}
    check(raw_call("POST", "/mcp/docs", message.ljust(16 * 1024), plain)[0] == 200, "a body of 16 KB")
    check(raw_call("POST", "/mcp/docs", message.ljust(16 * 1024 + 1), plain)[0] == 413, "a larger one is refused")
    check(raw_call("POST", "/mcp/docs", b"no json", plain)[0] == 400 and raw_call("POST", "/mcp/docs", b"[" + message + b"]", plain)[0] == 400, "one message of JSON-RPC")

    # Real questions, the page that answers is among the first three
    for question, wanted in (("how do I save player data", {"player-data"}), ("How can I save the data of my players?", {"player-data"}), ("room tick rate limit", {"rooms", "plans-and-billing"}),
                             ("ansekai.mail.send", {"mail"}), ("deploy keys", {"cli"}), ("why is my room closed", {"rooms"}), ("AnsekaiClient", {"unity-sdk"}),
                             ("sign in with google", {"authentication"}), ("webtransport", {"connections"}), ("forgotten password", {"mail"}), ("connect cursor", {"ai-assistants"})):
        results = search(question)
        slugs = [result["slug"] for result in results]
        pages = list(dict.fromkeys(slugs))
        check(wanted & set(pages[:3]), f"{question} finds {wanted}, got {slugs}")
        check(len(results) <= 8 and all(slugs.count(slug) <= 3 for slug in slugs), f"a few sections and not all of one page, got {slugs}")
        check(all({"slug", "title", "section", "heading", "piece"} == set(result) and len(result["piece"].encode()) <= 600 for result in results), f"what a section has, got {results[:1]}")

    check(search("rooms")[0]["slug"] == "rooms" and search("room")[0]["slug"] == "rooms", "one and many are the same word")
    check("save" in " ".join(result["piece"].lower() for result in search("saving")), "so are the forms of a verb")
    check(any("webtransport" in result["piece"].lower() for result in search("webtransp")), "the beginning of a word finds it")
    check(any("ansekai.mail.send" in result["piece"] for result in search("ansekai.mail.send")), "a name of code is in the piece")
    error, text = ask("search_docs", {"query": "how do I"})
    check(not error and json.loads(text)["results"] == [] and {page["slug"] for page in json.loads(text)["all"]} >= {"rooms", "player-data"}, f"words that say nothing give the list of pages, got {text[:200]}")
    check(ask("search_docs", {"query": ""})[0] and ask("search_docs", {"query": "x" * 501})[0] and ask("search_docs", {"query": 5})[0], "a question has a length")

    # The index follows the docs, whoever writes them
    body = "# Zoo\n\n## Feeding hours\n\nThe zorblax eats at noon.\n\n```sh\n## a comment of the shell\n```\n\n### At night\n\nIt sleeps.\n\n## Tickets\n\nAt the door.\n"
    check(search("zorblax") == [], "a page that isn't there yet")
    main_sql(f"INSERT INTO docs (slug, title, section, body, published) VALUES ('docs-mcp-zoo', 'Zoo', 'Test', '{body}', true)")
    found = search("zorblax")
    check([(result["slug"], result["title"], result["section"], result["heading"]) for result in found] == [("docs-mcp-zoo", "Zoo", "Test", "Feeding hours")]
          and found[0]["piece"].startswith("The zorblax eats at noon."), f"a new page is found at once, got {found}")

    # A heading brings its section, with what stands below it
    check(read(slug="docs-mcp-zoo")["body"] == body, "a whole page")
    part = read(slug="docs-mcp-zoo", heading="feeding HOURS")
    check(part["heading"] == "Feeding hours" and part["body"].startswith("## Feeding hours") and "a comment of the shell" in part["body"] and "It sleeps." in part["body"]
          and "Tickets" not in part["body"], f"a section, got {part}")
    check(read(slug="docs-mcp-zoo", heading="At night")["body"] == "### At night\n\nIt sleeps.\n\n" and read(slug="docs-mcp-zoo", heading="at-night")["heading"] == "At night", "one inside it, by its anchor too")
    error, text = ask("read_doc", {"slug": "docs-mcp-zoo", "heading": "a comment of the shell"})
    check(error and "Feeding hours" in text and "Tickets" in text, f"a heading that isn't there gets the ones that are, got {text}")
    check(ask("read_doc", {"slug": "nothing"})[0] and ask("read_doc", {})[0], "a page that isn't there")
    check("Missing" in ask("read_doc", {"slug": "rooms", "heading": "[" * 501})[1], "a heading has a length")
    check(len(read(slug="rooms", heading="Matching")["body"]) < len(read(slug="rooms")["body"]) / 2, "a section saves most of a long page")

    # The address of a section, once the site says where its docs are
    settings(public=True, docsUrl="https://docs.example.com/")
    check([result["url"] for result in search("zorblax")] == ["https://docs.example.com/docs-mcp-zoo#feeding-hours"], "the address of a section")
    check(read(slug="docs-mcp-zoo")["url"] == "https://docs.example.com/docs-mcp-zoo" and read(slug="docs-mcp-zoo", heading="At night")["url"].endswith("/docs-mcp-zoo#at-night"), "and of what was read")

    # A draft is no page here
    main_sql("UPDATE docs SET body = replace(body, 'zorblax', 'quorblax') WHERE slug = 'docs-mcp-zoo'")
    check(search("zorblax") == [] and len(search("quorblax")) == 1, "a changed page")
    main_sql("UPDATE docs SET published = false WHERE slug = 'docs-mcp-zoo'")
    check(search("quorblax") == [] and ask("read_doc", {"slug": "docs-mcp-zoo"})[0] and ask("read_doc", {"slug": "admin-side"})[0], "a draft is found and read by nobody")
    main_sql("DELETE FROM docs WHERE slug = 'docs-mcp-zoo'")

    # Closed like the docs themselves: a private site answers only this machine
    settings(public=False, docsUrl="")
    check(docs("ping", extra=visitor)[0] == 404 and call("GET", "/api/docs", extra=visitor)[0] == 404 and call("OPTIONS", "/mcp/docs", extra=visitor)[0] == 404, "a private site has no docs for a stranger")
    check(docs("ping")[0] == 200, "this machine still reads them")

    # Sixty calls a minute from one address, an IPv6 line counts as one. The minute slides, so the limit lands a call or two early
    settings(public=True)

    for name, addresses, other in (("an address", ["198.18.7.2"], "198.18.7.3"), ("a line", ["2001:db8:7:1::1", "2001:db8:7:1:ffff::2"], "2001:db8:7:2::1")):
        statuses = [docs("ping", extra={"X-Ansekai-Client": addresses[index % len(addresses)]})[0] for index in range(61)]
        check(all(status == 200 for status in statuses[:55]) and statuses[60] == 429, f"about sixty calls a minute from {name}, got {statuses}")
        status, headers, answer = docs("ping", extra={"X-Ansekai-Client": addresses[0]})
        check(status == 429 and answer["error"] == "rate_limited" and 0 < int(headers["Retry-After"]) <= 60 and headers["Access-Control-Allow-Origin"] == "*", f"then it waits, got {status} {answer}")
        check(docs("ping", extra={"X-Ansekai-Client": other})[0] == 200, "another one doesn't")

    settings()
