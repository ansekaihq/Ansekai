"""The log of changes of a main and what comes back out of it, and the label of the link an account came with."""
import json
import os
import pathlib
import random
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse

import faults
from harness import *  # noqa: F401,F403

COPY = f"{DATABASE}_office"  # Databases of these tests, they are gone when a test ends
UNLOGGED = "('overage_use', 'billing_servers', 'billing_spans')"  # Only what goes from these stands in the log, they have no shadow


def environment():
    # The whole run is written into the log and compared with it all the time: a test that changes an account changes it too
    return {"ANSEKAI_LOG_MINUTE": "2", "ANSEKAI_LOG_COMPARE_EVERY": "5", "ANSEKAI_LOG_MEGABYTES": "256", "ANSEKAI_LOG_SPARE_MEGABYTES": "0"}


def soon(condition, words, seconds=20):
    ending = time.monotonic() + seconds

    while not condition():
        check(time.monotonic() < ending, words() if callable(words) else words)
        time.sleep(0.1)


def moment(database=DATABASE):
    return sql(database, "SELECT to_char(clock_timestamp() AT TIME ZONE 'UTC', 'YYYY-MM-DD HH24:MI:SS.US')")


def settled(database=DATABASE):
    """Every line has its number and every table its shadow."""
    waiting = f"SELECT (SELECT count(*) FROM office.log_fresh) + (SELECT count(*) FROM office.log_armed WHERE copied <> mark AND name NOT IN {UNLOGGED}) + (SELECT count(*) FROM office.log_word WHERE until < now()) + (NOT EXISTS (SELECT FROM office.log_armed))::int"
    soon(lambda: sql(database, waiting) == "0", lambda: f"the log of {database} is up, got {sql(database, waiting)}: {sql(database, 'SELECT until, why FROM office.log_word')}", 40)


def shell(*words, answer="", database=DATABASE):
    # The program as root runs it on the server. Its database is the one of the run, without the proxy of the fault tests
    return subprocess.run([sys.argv[1], *words], input=answer, capture_output=True, text=True, timeout=120,
                          env={**os.environ, "DATABASE_URL": f"postgresql://postgres@localhost:5432/{database}", "PGOPTIONS": "-c jit=off"})


def undo(*words, answer="", database=DATABASE):
    done = shell("--undo", *words, answer=answer, database=database)
    return done.returncode, done.stdout + done.stderr


def account_id(email):
    return main_sql(f"SELECT id FROM users WHERE email = '{email}'")


def test_came_from(admin, path):
    head = {"X-Ansekai-Admin": path}
    listed = lambda search="": json.loads(call("GET", f"/api/admin/users?{urllib.parse.urlencode({'search': search})}", cookie=admin, extra=head)[2])
    label = lambda email: next(user["from"] for user in listed(email)["users"] if user["email"] == email)

    # With a password: the label goes along with the first step and stays with the account
    for email, came in (("from.one@example.com", "dev-forum"), ("from.two@example.com", "dev-forum"), ("from.three@example.com", "news-2026"), ("from.none@example.com", None)):
        status, headers, _ = sign_up({"email": email, "password": "a good password", **({"from": came} if came else {})})
        check(status == 201, "a sign up")
        check(label(email) == (came or ""), f"the admin sees where {email} came from, got {label(email)}")
        check("dev-forum" not in call("GET", "/api/auth/me", cookie=session_cookie(headers))[2] and "from" not in json.loads(call("GET", "/api/auth/me", cookie=session_cookie(headers))[2])["user"],
              "the account itself doesn't")

    counts = {link["from"]: link["accounts"] for link in listed()["cameFrom"]}
    check(counts["dev-forum"] == 2 and counts["news-2026"] == 1, f"and how many each link brought, got {counts}")
    check({user["email"] for user in listed("dev-forum")["users"]} == {"from.one@example.com", "from.two@example.com"}, "a label lists its accounts")
    check(call("GET", "/api/admin/users", cookie=admin)[0] == 404 and call("GET", "/api/admin/users", extra=head)[0] == 404, "nobody else reads them")

    # Whatever isn't a label is no error and is kept nowhere
    for number, rubbish in enumerate(["<script>alert(1)</script>", "a" * 33, "News", "a b", "a\nb", "a\u0000", "ş", "'; DROP TABLE users; --", {"a": 1}, ["news"], 7, None, ""]):
        email = f"from.rubbish{number}@example.com"
        check(call("POST", "/api/auth/register", {"email": email, "password": "a good password", "acceptTerms": True, "from": rubbish})[0] == 202, f"{rubbish!r} is no error")
        check(main_sql(f"SELECT count(*), count(came_from) FROM email_codes WHERE email = '{email}'") == "1|0", f"no label is made of {rubbish!r}")

    check(main_sql("SELECT count(*) FROM users WHERE came_from !~ '^[a-z0-9-]{1,32}$'") == "0", "the table has nothing else")
    refused = subprocess.run(["psql", *ADMIN, DATABASE, "-c", "UPDATE users SET came_from = '<b>' WHERE email = 'from.one@example.com'"], capture_output=True, text=True)
    check(refused.returncode != 0 and "check constraint" in refused.stderr, "and wouldn't take it")

    # An email that is taken tells nobody a label, neither does it change the account
    call("POST", "/api/auth/register", {"email": "from.one@example.com", "password": "a good password", "acceptTerms": True, "from": "thief"})
    check(label("from.one@example.com") == "dev-forum" and main_sql("SELECT count(*) FROM email_codes WHERE came_from = 'thief'") == "0", "a second sign up changes nothing")

    # Over Google: no cookie keeps the label, and Google can't read it
    google_claims.clear()
    google_claims.update(iss="https://accounts.google.com", aud=CLIENT_ID, exp=int(time.time()) + 600, sub="from-1", email="from.google@example.com", email_verified=True, name="From Google")
    status, headers, _ = call("GET", "/api/auth/google?from=dev-forum")
    state = urllib.parse.parse_qs(urllib.parse.urlsplit(headers["Location"]).query)["state"][0]
    cookies = "\n".join(headers.get_all("Set-Cookie"))
    check(status == 302 and "." in state and "dev-forum" not in urllib.parse.unquote(headers["Location"]) and "dev-forum" not in cookies and state.split(".")[1] not in cookies,
          f"the label is locked in what Google gives back, got {headers['Location']} and {cookies}")
    jar = "; ".join(cookie.split(";")[0] for cookie in headers.get_all("Set-Cookie"))
    callback = lambda state, jar=jar: call("GET", f"/api/auth/google/callback?{urllib.parse.urlencode({'code': 'good', 'state': state})}", cookie=jar)

    # Made up, bent, or with another state in front of it
    for wrong in ("." + state.split(".")[1], "x" + state, state.split(".")[1]):
        check("error=google_failed" in callback(wrong)[1]["Location"], "a state that isn't the one of this browser opens nothing")

    google_claims.update(sub="from-2", email="from.bent@example.com")
    check("/dashboard" in callback(state[:-2] + ("00" if state[-2:] != "00" else "11"))[1]["Location"] and label("from.bent@example.com") == "", "a label that was changed on the way is none, the sign up goes on")
    google_claims.update(sub="from-1", email="from.google@example.com")
    check("/dashboard" in callback(state)[1]["Location"] and label("from.google@example.com") == "dev-forum", f"a sign up with Google has its label, got {label('from.google@example.com')}")
    call("GET", "/api/auth/google?from=another")
    callback(state)
    check(label("from.google@example.com") == "dev-forum", "a later sign in changes nothing")
    status, headers, _ = call("GET", "/api/auth/google?from=%3Cb%3E")
    check(status == 302 and "." not in urllib.parse.parse_qs(urllib.parse.urlsplit(headers["Location"]).query)["state"][0], "rubbish doesn't go to Google")

    # Who waits for the admin keeps it until then, and the first link counts
    site = json.loads(call("GET", "/api/site")[2])
    settings = lambda on: call("POST", "/api/admin/settings", {**{key: site[key] for key in ("public", "landing", "signIn", "signUp", "language")}, "preRegistration": on}, cookie=admin, extra=head)[0]
    check(settings(True) == 200, "sign ups wait")

    try:
        for came in ("waitlist", "later"):
            check(sign_up({"email": "from.waits@example.com", "password": "a good password", "from": came})[0] == 202, "a request")

        google_claims.update(sub="from-3", email="from.google.waits@example.com")
        status, headers, _ = call("GET", "/api/auth/google?from=waitlist")
        state = urllib.parse.parse_qs(urllib.parse.urlsplit(headers["Location"]).query)["state"][0]
        check("pre_registration_pending" in callback(state, "; ".join(cookie.split(";")[0] for cookie in headers.get_all("Set-Cookie")))[1]["Location"], "one over Google")

        for request in json.loads(call("GET", "/api/admin/pre-registrations?status=pending", cookie=admin, extra=head)[2])["requests"]:
            call("POST", "/api/admin/pre-registrations/decide", {"id": request["id"], "decision": "approve"}, cookie=admin, extra=head)
    finally:
        settings(False)

    check(label("from.waits@example.com") == "waitlist" and label("from.google.waits@example.com") == "waitlist", "who was let in has the label of the first link")


def fresh_database(name, *source):
    subprocess.run(["dropdb", *ADMIN, "--if-exists", "--force", name], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    subprocess.run(["createdb", *ADMIN, "-E", "UTF8", "-T", "template0", name], check=True)


def test_log_steps():
    """The steps of the log one by one on a database of their own, with every accident that came to mind, and then writers, cuts and stops beside each other."""
    tool = os.path.join(os.path.dirname(os.path.abspath(sys.argv[1])), "tests", "office_log_test")

    if not os.path.exists(tool):
        print("skipped the steps of the log: tests/office_log_test isn't built")
        return

    fresh_database(COPY)

    try:
        made = shell("--migrate", database=COPY)
        check(made.returncode == 0, f"the migrations run, got {made.stderr[-400:]}")
        seed = os.environ.get("E2E_LOG_SEED") or str(random.randrange(1000000))
        done = subprocess.run([tool, f"postgresql://postgres@localhost:5432/{COPY}", os.environ.get("E2E_LOG_SECONDS", "10"), seed], capture_output=True, text=True, timeout=7200)
        words = [line for line in (done.stdout + done.stderr).splitlines() if line and not line.startswith("WARNING")]
        check(done.returncode == 0, f"the log holds, seed {seed}, got {done.returncode} {words[-4:]}")
    finally:
        subprocess.run(["dropdb", *ADMIN, "--if-exists", "--force", COPY], stdout=subprocess.DEVNULL)


def test_undo(admin, path):
    """A wrong DELETE and a wrong UPDATE on the living main, taken back row by row."""
    settled()
    emails = [f"undo.{name}@example.com" for name in ("ada", "ben", "cem")]
    cookies = {email: new_account(email) for email in emails}
    ids = {email: account_id(email) for email in emails}
    give_plan(cookies[emails[0]], "studio")
    game = json.loads(create_game(cookies[emails[0]], "Undone")[2])["game"]["id"]
    main_sql(f"INSERT INTO balance_entries (user_id, environment, kind, cents, source) VALUES ('{ids[emails[0]]}', 'sandbox', 'gift', 1500, 'undo test')")
    main_sql(f"INSERT INTO identities (provider, provider_user_id, user_id) VALUES ('google', 'undo-ada', '{ids[emails[0]]}')")
    main_sql(f"UPDATE users SET is_admin = true, totp_secret = NULL, access_epoch = 4 WHERE id = '{ids[emails[1]]}'")
    before = moment()
    time.sleep(0.01)

    # The mistake, and good changes after it
    main_sql("DELETE FROM users WHERE email LIKE 'undo.%'")
    late = new_account("undo.late@example.com")
    main_sql("UPDATE users SET display_name = 'Late' WHERE email = 'undo.late@example.com'")
    accounts = lambda: main_sql("SELECT string_agg(email, ' ' ORDER BY email) FROM users WHERE email LIKE 'undo.%'")
    check(call("GET", "/api/auth/me", cookie=cookies[emails[0]])[0] == 401, "the accounts are gone")

    # What happened is found without knowing when
    code, text = undo("users")
    check(code == 0 and "3 went, 0 changed, 0 came" in text, f"the steps of the table are listed, got {text}")

    # Shown first. Anything but a yes changes nothing, neither does nobody at the keyboard
    for answer in ("", "no\n", "y\n", "YES\n", "users\n"):
        code, text = undo("users", before, answer=answer)
        check(code == 1 and "Comes back, 3 rows" in text and "Nothing was changed" in text and accounts() == "undo.late@example.com", f"{answer!r} is no yes, got {code} {text}")

    check("undo.ada@example.com" in text and "studio" in text and "a good password" not in text and "scrypt" not in text and "password_hash" not in text, f"each row is there to read, without its password, got {text}")
    check("1 row came in that time and stay" in text, f"who came since stays, got {text}")

    code, text = undo("users", before, answer="yes\n")
    check(code == 0 and "3 rows are as before" in text, f"a yes brings them back, got {code} {text}")
    check(accounts() == " ".join(sorted([*emails, "undo.late@example.com"])), f"all are there, got {accounts()}")
    check(main_sql("SELECT display_name FROM users WHERE email = 'undo.late@example.com'") == "Late", "and nothing else was touched")
    check({email: account_id(email) for email in emails} == ids, "they are the same accounts")

    # The other tables of the same mistake are named in an order that works, payments among them
    named = re.findall(r"ansekai --undo (\w+) ", text)
    check({"identities", "games", "balance_entries", "plan_history"} <= set(named) and "users" not in named and "sessions" not in named, f"what went with them is named, got {named}")
    check("Only the backup of the night has it" in text, "the inside of a game isn't promised")

    # They sign in with their passwords, but nothing that was open before is open again, and nobody is an admin by it
    check(call("GET", "/api/auth/me", cookie=cookies[emails[0]])[0] == 401, "a session from before stays closed")
    status, headers, _ = sign_in({"email": emails[0], "password": "a good password"})
    check(status == 200, "the password still opens the account")
    check(main_sql(f"SELECT is_admin, access_epoch FROM users WHERE id = '{ids[emails[1]]}'") == "f|5", "the admin mark doesn't come back, and what was made for the account before opens nothing")

    code, text = undo("identities", before, answer="yes\n")
    check(code == 0 and main_sql(f"SELECT user_id FROM identities WHERE provider_user_id = 'undo-ada'") == ids[emails[0]], f"its Google account too, got {text}")
    code, text = undo("games", before, answer="yes\n")
    check(code == 0 and [one["id"] for one in json.loads(call("GET", "/api/games", cookie=session_cookie(headers))[2])["games"]] == [game], f"its game is there, got {text}")

    # Payments only after the name of their table, a yes isn't enough
    code, text = undo("balance_entries", before, answer="yes\n")
    check(code == 1 and "Type balance_entries to do it" in text and main_sql("SELECT count(*) FROM balance_entries WHERE source = 'undo test'") == "0", f"a yes moves no money, got {text}")
    check(undo("balance_entries", before, answer="balance_entries\n")[0] == 0 and main_sql("SELECT cents FROM balance_entries WHERE source = 'undo test'") == "1500", "its name does")

    # Twice does nothing
    code, text = undo("users", before, answer="yes\n")
    check(code == 0 and "There is nothing to take back" in text and "3 rows went and are there again" in text, f"a second time there is nothing left, got {text}")

    # A wrong UPDATE without its WHERE. A good change of the same row afterwards stays, and so does another one of the same column
    settled()
    before = moment()
    everybody = main_sql("SELECT md5(string_agg(id || plan || display_name, '' ORDER BY id)) FROM users WHERE email NOT LIKE 'undo.%'")
    main_sql("UPDATE users SET plan = 'live', account_revision = account_revision + 1")
    after = moment()
    main_sql(f"UPDATE users SET display_name = 'Ada since' WHERE id = '{ids[emails[0]]}'")
    main_sql(f"UPDATE users SET plan = 'studio' WHERE id = '{ids[emails[2]]}'")
    revision = int(main_sql(f"SELECT account_revision FROM users WHERE id = '{ids[emails[0]]}'"))
    code, text = undo("users", before, after, answer="yes\n")
    check(code == 0 and re.search(r"Changes back, \d+ rows", text) and "plan changed again since" in text, f"the plans go back, got {code} {text[-1500:]}")
    check(main_sql("SELECT string_agg(plan, ' ' ORDER BY email) FROM users WHERE email LIKE 'undo.%'") == "studio solo studio solo", f"to what each one was, got {main_sql('SELECT email, plan FROM users ORDER BY email')}")
    check(main_sql("SELECT md5(string_agg(id || plan || display_name, '' ORDER BY id)) FROM users WHERE email NOT LIKE 'undo.%'") == everybody, "for everybody")
    check(main_sql(f"SELECT display_name FROM users WHERE id = '{ids[emails[0]]}'") == "Ada since", "what was changed since stays")
    check(int(main_sql(f"SELECT account_revision FROM users WHERE id = '{ids[emails[0]]}'")) == revision + 1, "and the servers of their games hear of it")

    # Named by its email, which stands in no line of a change, with all changes of that row and of no other
    settled()
    before = moment()
    main_sql(f"UPDATE users SET plan = 'live' WHERE email IN ('{emails[0]}', '{emails[1]}')")
    main_sql(f"UPDATE users SET plan = 'solo' WHERE email = '{emails[0]}'")
    code, text = undo("users", before, "--key", emails[0], answer="yes\n")
    check(code == 0 and "Changes back, 1 row\n" in text and main_sql("SELECT string_agg(plan, ' ' ORDER BY email) FROM users WHERE email LIKE 'undo.%'") == "studio live studio solo", f"one row alone goes back, got {text}")

    # A page of the docs, with everything that can be in a text
    main_sql("INSERT INTO docs (slug, title, section, position, body, published) VALUES ('undo-page', 'Undo', 'Test', 900, E'# \"Quotes\" \\\\ $1 {} \\u011f\\n''; --\\t', true)")
    whole = main_sql("SELECT md5(d::text) FROM docs d WHERE slug = 'undo-page'")
    settled()
    before = moment()
    main_sql("DELETE FROM docs WHERE slug = 'undo-page'")
    check(undo("docs", before, answer="yes\n")[0] == 0 and main_sql("SELECT md5(d::text) FROM docs d WHERE slug = 'undo-page'") == whole, "a page is byte for byte what it was")
    before = moment()
    main_sql("UPDATE docs SET body = 'gone', updated_at = now() WHERE slug = 'undo-page'")
    check(undo("docs", before, answer="yes\n")[0] == 0 and main_sql("SELECT md5(d::text) FROM docs d WHERE slug = 'undo-page'") == whole, "also after a change")
    main_sql("DELETE FROM docs WHERE slug = 'undo-page'")


def test_undo_shown(admin, path):
    """A wrong UPDATE of everybody, and among them a few who did something in the same minute: nobody takes that back without having seen it. What the mistake left in the
    history of plans goes with it."""
    settled()
    main_sql("INSERT INTO users (email, display_name) SELECT 'shown.' || lpad(i::text, 3, '0') || '@example.com', 'Person ' || i FROM generate_series(1, 130) i")
    settled()
    before = moment()
    main_sql("UPDATE users SET display_name = 'Oops' WHERE email LIKE 'shown.%'")
    main_sql("UPDATE users SET plan = 'studio' WHERE email = 'shown.111@example.com'")
    main_sql("UPDATE users SET overage_limit_cents = 700 WHERE email = 'shown.122@example.com'")
    main_sql("UPDATE users SET status = 'banned', status_reason = 'cheats' WHERE email = 'shown.130@example.com'")
    code, text = undo("users", before)
    rows = {email: account_id(f"shown.{email}@example.com") for email in ("111", "122", "130")}
    check(code == 1 and "Changes back, 130 rows" in text and all(one in text for one in rows.values()) and "plan: " in text and "overage_limit_cents: " in text and "status: " in text,
          f"who bought a plan, set a limit or was banned in that time is on the screen, got {text[-2500:]}")
    check(re.search(r"and \d+ more that changed together with [^\n]+: display_name\n", text), f"the others are counted with what changes, got {text[-400:]}")

    # Every plan for nothing, for two seconds. The database wrote it down for everybody, and use counts against the best plan of its month
    settled()
    before = moment()
    main_sql("UPDATE users SET plan = 'live' WHERE email LIKE 'shown.%'")
    check(main_sql(f"SELECT count(*) FROM plan_history WHERE plan = 'live' AND since >= '{before}+00'") == "130", "the history of plans has the mistake")

    # Somebody buys a plan in those two seconds: the same column as in the mistake, and the last row of all
    buyer = main_sql("SELECT id FROM users WHERE email LIKE 'shown.%' ORDER BY id::text DESC LIMIT 1")
    main_sql(f"UPDATE users SET plan = 'studio' WHERE id = '{buyer}'")
    code, text = undo("users", before)
    check(code == 1 and "Changes back, 130 rows" in text and re.search(buyer + r'"}\n(      [^\n]+\n)*?      plan: "studio" becomes', text) and "and 79 more that changed together" in text,
          f"who changed what the mistake changed is on the screen too, got {text[-1500:]}")
    main_sql(f"UPDATE users SET plan = 'live' WHERE id = '{buyer}'")
    code, text = undo("users", before, answer="yes\n")
    check(code == 0 and "130 rows are as before" in text, f"the plans go back, got {text[-300:]}")
    check(main_sql(f"SELECT count(*) FROM plan_history WHERE plan = 'live' AND since >= '{before}+00'") == "0", "and nobody had it in this month")
    check(main_sql("SELECT count(DISTINCT user_id) FROM plan_history h JOIN users u ON u.id = h.user_id WHERE u.email LIKE 'shown.%'") == "130", "everybody has the plan of before in it")
    main_sql("DELETE FROM users WHERE email LIKE 'shown.%'")

    # And of rows that went, the one somebody else took away in that time
    main_sql("INSERT INTO docs (slug, title, section, position, body, published) SELECT 'shown-' || i, 'Shown', 'Test', 900, 'x', false FROM generate_series(1, 60) i")
    settled()
    before = moment()
    main_sql("DELETE FROM docs WHERE slug LIKE 'shown-%' AND slug <> 'shown-60'")
    page = main_sql("DELETE FROM docs WHERE slug = 'shown-60' RETURNING id").split("\n")[0]
    code, text = undo("docs", before)
    check(code == 1 and "Comes back, 60 rows" in text and page in text and "and 9 more that went together with" in text, f"a page somebody else deleted is on the screen, got {text[-1500:]}")


def test_undo_harm(admin, path):
    """What must not come back, and who must not bring anything back."""
    settled()
    head = {"X-Ansekai-Admin": path}

    # No way leads here from the panel, whoever got into the admin side
    for method, route in (("GET", "/api/admin/undo"), ("POST", "/api/admin/undo"), ("GET", "/api/admin/office"), ("GET", "/api/admin/log"), ("POST", "/api/admin/forget")):
        check(call(method, route, {} if method == "POST" else None, cookie=admin, extra=head)[0] == 404, f"{route} is no route")

    # What lets somebody in, what somebody took back, mails on their way and servers that were taken out
    for table in ("sessions", "login_devices", "email_codes", "recovery_codes", "oauth_grants", "oauth_tokens", "deploy_keys", "mail_outbox", "ready_mails", "network_members", "network_invites", "players", "player_data", "nothing",
                  "users; DROP TABLE users", "office.log_lines", "pg_authid"):
        code, text = undo(table, "2026-01-01 00:00:00", answer="yes\nyes\n")
        check(code == 2 and "can't be taken back" in text, f"{table} can't be taken back, got {code} {text}")

    for words in ((), ("--help",), ("users", "a", "b", "c")):
        check(undo(*words)[0] == 2, f"{words} is no order")

    for wrong in ("yesterday-ish", "'; DELETE FROM users; --", ""):
        check(undo("users", wrong, answer="yes\n")[0] == 2, f"{wrong!r} is no moment")

    # An account its owner closed: it went alone, so it stays away. Somebody who knows better has to name it
    closed = new_account("harm.closed@example.com")
    closed_id = account_id("harm.closed@example.com")
    main_sql(f"INSERT INTO identities (provider, provider_user_id, user_id) VALUES ('google', 'harm-closed', '{closed_id}')")
    before = moment()
    main_sql(f"DELETE FROM users WHERE id = '{closed_id}'")
    settled()
    code, text = undo("users", before, answer="yes\n")
    check(code == 0 and "it went alone" in text and "There is nothing to take back" in text, f"it isn't brought back with the others, got {text}")
    check("Comes back, 1 row" in undo("users", before, "--key", closed_id)[1] and "Comes back, 1 row" in undo("users", before, "--key", "harm.closed@example.com")[1], "only by its name")

    # The admin makes the log forget it, then nothing is left anywhere in it
    held = f"SELECT count(*) FROM (SELECT concat(key, was, now, kept) AS line FROM office.log_lines UNION ALL SELECT concat(key, was, now, kept) FROM office.log_fresh) l WHERE line LIKE '%{closed_id}%' OR line LIKE '%harm.closed%'"
    check(int(main_sql(held)) >= 3, "the log has lines of it")
    check(shell("--forget", account_id("undo.late@example.com")).returncode == 1, "an account that is there isn't forgotten")
    check(shell("--forget").returncode == 2 and shell("--forget", "harm.closed@example.com").returncode == 2 and shell("--forget", "%").returncode == 2, "it takes one id")
    done = shell("--forget", closed_id)
    check(done.returncode == 0 and "The log forgot" in done.stdout and main_sql(held) == "0", f"the log forgets it, got {done.stdout} {done.stderr} {main_sql(held)}")
    check("nothing to take back" in undo("users", before, "--key", closed_id, answer="yes\n")[1] and account_id("harm.closed@example.com") == "", "and nobody brings it back")
    check("knows nothing" in shell("--forget", closed_id).stdout, "twice is fine")

    # A password that was changed because somebody had it, an admin who isn't one any more
    owner = new_account("harm.owner@example.com")
    owner_id = account_id("harm.owner@example.com")
    main_sql(f"UPDATE users SET is_admin = true WHERE id = '{owner_id}'")
    settled()
    before = moment()
    main_sql(f"UPDATE users SET password_hash = 'new', is_admin = false, access_epoch = access_epoch + 1, display_name = 'Owner' WHERE id = '{owner_id}'")
    code, text = undo("users", before, answer="yes\n")
    check(code == 0 and "access_epoch, is_admin, password_hash never goes back this way" in text, f"they are named and left, got {text}")
    check(main_sql(f"SELECT password_hash, is_admin, access_epoch, display_name FROM users WHERE id = '{owner_id}'") == "new|f|1|harm.owner", "only the name goes back")

    # A game its owner deleted
    game = json.loads(create_game(owner, "Harm")[2])
    game = main_sql(f"INSERT INTO games (owner_id, name, api_key, home) VALUES ('{owner_id}', 'Deleted by me', 'harm-key', '{MAIN_NAME}') RETURNING id").split()[0]
    before = moment()
    main_sql(f"UPDATE games SET deleted_at = now(), name = 'x' WHERE id = '{game}'")
    code, text = undo("games", before, "--key", game, answer="yes\n")
    check("There is nothing to take back" in text and "its owner deleted it" in text, f"a deleted game stays deleted, got {text}")
    main_sql(f"DELETE FROM games WHERE id = '{game}'")
    code, text = undo("games", before, "--key", game, answer="yes\n")
    check("There is nothing to take back" in text and "its owner deleted it" in text and main_sql(f"SELECT count(*) FROM games WHERE id = '{game}'") == "0", f"also when it is thrown away, got {text}")

    # Charges: one that never went through would be charged beside the new one the server makes. An older state of one that is there is only shown
    charge = lambda status, months: main_sql(f"INSERT INTO overage_charges (user_id, environment, months, cents, reason, status) VALUES ('{owner_id}', 'sandbox', '{months}', 500, 'week', '{status}') RETURNING id").split()[0]
    paid, unpaid, unsure = charge("charged", '{"2026-01": 500}'), charge("failed", '{"2026-02": 500}'), charge("unsure", '{"2026-03": 500}')
    main_sql(f"UPDATE overage_charges SET attempts = 99, updated_at = now() + interval '1 day' WHERE user_id = '{owner_id}'")  # Payments of the run leave them alone
    settled()
    before = moment()
    main_sql(f"DELETE FROM overage_charges WHERE user_id = '{owner_id}'")
    code, text = undo("overage_charges", before, answer="overage_charges\n")
    check(main_sql(f"SELECT string_agg(id::text, ' ') FROM overage_charges WHERE user_id = '{owner_id}'") == paid, f"only the one that was paid comes back, got {text}")
    check("the server charges what is open by itself" in text and "look for it at Paddle" in text, f"the others say why, got {text}")
    before = moment()
    main_sql(f"UPDATE overage_charges SET status = 'uncollectible' WHERE id = {paid}")
    code, text = undo("overage_charges", before, answer="overage_charges\nyes\n")
    check("charged" in text and "only shown" in text and "Type" not in text and main_sql(f"SELECT status FROM overage_charges WHERE id = {paid}") == "uncollectible", f"no payment gets an older state, got {text}")
    main_sql(f"DELETE FROM overage_charges WHERE user_id = '{owner_id}'")

    # Somebody changes the row between the look and the yes
    settled()
    before = moment()
    main_sql(f"UPDATE users SET display_name = 'First' WHERE id = '{owner_id}'")
    asking = subprocess.Popen([sys.argv[1], "--undo", "users", before, "--key", owner_id], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                              env={**os.environ, "DATABASE_URL": f"postgresql://postgres@localhost:5432/{DATABASE}", "PGOPTIONS": "-c jit=off"})
    read = ""

    while "Type yes" not in read and (letter := asking.stdout.read(1)):
        read += letter

    main_sql(f"UPDATE users SET display_name = 'Second' WHERE id = '{owner_id}'")
    rest = asking.communicate("yes\n", timeout=30)[0]
    check(asking.returncode == 1 and "it changed since you looked" in rest and main_sql(f"SELECT display_name FROM users WHERE id = '{owner_id}'") == "Second", f"the newer one stays, got {rest}")

    # A name that draws on the screen of root, or turns its text around
    evil = "\\033]0;owned\\007\\033[2J\\u202Egnp.exe\\u009b31m\\r"
    main_sql(f"UPDATE users SET display_name = E'{evil}' WHERE id = '{owner_id}'")
    before = moment()
    main_sql(f"UPDATE users SET display_name = 'calm' WHERE id = '{owner_id}'")
    text = undo("users", before, "--key", owner_id)[1]
    check("gnp.exe" in text and not re.search("[\x00-\x09\x0b-\x1f\x7f-\x9f\u202a-\u202e]", text), f"nothing of it reaches a terminal, got {text!r}")

    # Somebody else has the place of a row that is gone
    main_sql("INSERT INTO users (email, display_name) SELECT 'harm.place' || i || '@example.com', 'Before' FROM generate_series(1, 3) i")
    settled()
    before = moment()
    main_sql("DELETE FROM users WHERE email LIKE 'harm.place%'")
    main_sql("INSERT INTO users (email, display_name) VALUES ('harm.place1@example.com', 'New owner')")
    code, text = undo("users", before, answer="yes\n")
    check(code == 1 and "another row has its place now" in text and "2 rows are as before" in text, f"its place is taken, got {text}")
    check(main_sql("SELECT string_agg(display_name, ' ' ORDER BY email) FROM users WHERE email LIKE 'harm.place%'") == "New owner Before Before", "the new one keeps its email")

    # A row whose account is gone waits for the account
    main_sql(f"INSERT INTO identities (provider, provider_user_id, user_id) SELECT 'google', email, id FROM users WHERE email IN ('harm.place2@example.com', 'harm.place3@example.com')")
    settled()
    before = moment()
    main_sql("DELETE FROM users WHERE email LIKE 'harm.place%'")
    code, text = undo("identities", before, answer="yes\n")
    check(code == 1 and "take that back first" in text, f"an identity without its account says so, got {text}")

    # Lines somebody changed in the database: root doesn't put back what they say
    settled()
    main_sql("UPDATE office.log_lines SET was = was || '{\"plan\": \"live\", \"is_admin\": true}' WHERE name = 'users' AND op = 'd' AND was ->> 'email' = 'harm.place2@example.com'")
    code, text = undo("users", before, answer="yes\n")
    check(code == 1 and "doesn't fit together" in text and main_sql("SELECT count(*) FROM users WHERE email LIKE 'harm.place%'") == "0", f"nothing comes out of it, got {text}")
    main_sql("DELETE FROM office.log_lines WHERE name = 'users' AND was ->> 'email' LIKE 'harm.place%'")


def test_slow_log(admin, path):
    """The log takes much longer for a step than a request may take for a query: nobody else notices, and no change waits for it."""
    settled()
    account = new_account("slow.log@example.com")
    slow = faults.DATABASE_TIMEOUT + 3
    main_sql(f"CREATE FUNCTION office.test_slow() RETURNS trigger LANGUAGE plpgsql AS $$ BEGIN PERFORM pg_sleep({slow}); RETURN NEW; END $$")
    main_sql("CREATE TRIGGER test_slow BEFORE INSERT ON office.log_batches FOR EACH ROW EXECUTE FUNCTION office.test_slow()")

    try:
        ending = time.monotonic() + slow + 3
        answers, longest = [], 0

        while time.monotonic() < ending:
            began = time.monotonic()
            answers.append(call("POST", "/api/account/name", {"displayName": f"Slow {len(answers)}"}, cookie=account)[0])
            longest = max(longest, time.monotonic() - began)
            time.sleep(0.05)

        check(set(answers) == {200}, f"every change goes through meanwhile, got {sorted(set(answers))} in {len(answers)}")
        check(longest < 2, f"and none waits for the log, the longest took {longest:.1f} s")
        check(main_sql("SELECT until > clock_timestamp() FROM office.log_word") == "t", "the log is still on")
    finally:
        main_sql("DROP TRIGGER test_slow ON office.log_batches")
        main_sql("DROP FUNCTION office.test_slow()")

    settled()


def writes(database, stop, counts):
    """Accounts that come, change and go as long as the test wants, each in a transaction of its own."""
    number = 0

    while not stop.is_set():
        number += 1
        name = f"cut{number}"
        done = subprocess.run(["psql", *ADMIN, "-d", database, "-qtAc", f"INSERT INTO users (email, display_name) VALUES ('{name}@cut.example', '{name}'); UPDATE users SET plan = 'live' WHERE email = '{name}@cut.example'; "
                               f"DELETE FROM users WHERE email = 'cut{number - 5}@cut.example'"], capture_output=True)
        counts.append(done.returncode)


def test_log_server(admin, path):
    """The server around the log: killed in the middle, an older release that comes back, no room on the disk, a backup, and a server that is no main."""
    settled()

    # A copy of the main as its nightly backup has it. The log stays behind: nothing of what somebody deleted or changed leaves the server with it
    secret = new_account("log.leaves@example.com")
    main_sql("UPDATE users SET email = 'log.moved@example.com' WHERE email = 'log.leaves@example.com'")
    settled()
    check(main_sql("SELECT count(*) > 0 FROM office.log_lines WHERE concat(was, now) LIKE '%log.leaves@example.com%'") == "t", "the log knows the email from before")
    script = (pathlib.Path(__file__).parents[3] / "deploy/scripts/backup.sh").read_text()
    left_out = re.findall(r"--exclude-table-data='?([\w.*]+)'?", script)
    dump = subprocess.run(["pg_dump", *ADMIN, "-d", DATABASE, *(f"--exclude-table-data={name}" for name in left_out)], check=True, capture_output=True, text=True).stdout
    check("log.moved@example.com" in dump and "COPY office.log_lines" not in dump and "COPY office.log_fresh" not in dump and "COPY office.log_word" not in dump, f"the backup has no line of the log, it leaves out {left_out}")
    lines = main_sql("SELECT count(*) FROM office.log_lines")

    environment = {}
    fresh_database(COPY)

    try:
        subprocess.run(["psql", *ADMIN, "-d", COPY, "-q", "-v", "ON_ERROR_STOP=1"], input=dump, text=True, check=True, stdout=subprocess.DEVNULL)
        check(sql(COPY, "SELECT count(*) FROM office.log_word") == "0" and int(sql(COPY, "SELECT count(*) FROM pg_trigger WHERE tgname LIKE 'office_log%'")) > 100, "the triggers are in it, and nothing tells them to write")
        sql(COPY, "UPDATE users SET display_name = 'Before the start' WHERE email = 'log.moved@example.com'")
        check(sql(COPY, "SELECT count(*) FROM office.log_fresh") == "0", "a database out of a backup writes no lines before its server is there")
        sql(COPY, "DELETE FROM games; DELETE FROM network_members; DELETE FROM mail_outbox")

        # Its server begins a log of its own
        process, _ = start_node_on(COPY, 0)
        settled(COPY)
        check(sql(COPY, "SELECT count(*) FROM office.log_batches WHERE away_since IS NOT NULL") == "0" and "The log reaches back to" not in undo("users", moment(COPY), database=COPY)[1], "a new one from the start")

        # A later release takes a column away that the triggers name, and gives another one a new type. On a new database that always works, here they are there
        with tempfile.TemporaryDirectory() as folder:
            shutil.copytree(pathlib.Path(__file__).parents[2] / "migrations", folder, dirs_exist_ok=True)

            for name, text in (("997_probe.sql", "ALTER TABLE users ADD COLUMN log_probe TEXT NOT NULL DEFAULT 'a'; ALTER TABLE docs ADD COLUMN log_probe INT"),
                               ("998_probe.sql", "ALTER TABLE users ALTER COLUMN log_probe TYPE VARCHAR(10)"),
                               ("999_probe.sql", "UPDATE users SET log_probe = 'b'; ALTER TABLE users DROP COLUMN log_probe; ALTER TABLE docs DROP COLUMN log_probe")):
                (pathlib.Path(folder) / name).write_text(text)

            armed = "SELECT string_agg(tgrelid::regclass || tgname, ' ' ORDER BY tgrelid::regclass::text, tgname) FROM pg_trigger WHERE tgname LIKE 'office_log%'"
            triggers, since = sql(COPY, armed), moment(COPY)
            done = shell("--migrate", folder, database=COPY)
            check(done.returncode == 0 and done.stdout.count("migration applied") == 3, f"the log is in no migration's way, got {done.stdout} {done.stderr}")
            check(sql(COPY, armed) == triggers, "and its triggers are all there again")
            sql(COPY, "UPDATE users SET display_name = 'After it' WHERE email = 'log.moved@example.com'")
            settled(COPY)
            check("After it" in undo("users", since, "--key", "After it", database=COPY)[1], "what changes right after it is in the log")

            # A row that went before a column was there comes back with the default of it
            sql(COPY, "INSERT INTO users (email, display_name, password_hash) VALUES ('older.row@example.com', 'Older row', 'its hash')")
            settled(COPY)
            since = moment(COPY)
            sql(COPY, "DELETE FROM users WHERE email = 'older.row@example.com'")
            settled(COPY)
            sql(COPY, "ALTER TABLE users ADD COLUMN log_probe TEXT NOT NULL DEFAULT 'a'")
            code, text = undo("users", since, "--key", "older.row@example.com", answer="yes\n", database=COPY)
            check(code == 0 and sql(COPY, "SELECT log_probe || password_hash FROM users WHERE email = 'older.row@example.com'") == "aits hash", f"an older row fits the table of now, got {text}")

            # Taken away by hand, the server finds out at its next look and makes the triggers again
            sql(COPY, "DROP TRIGGER office_log_update ON users; ALTER TABLE users DROP COLUMN log_probe")
            made = "SELECT count(*) FROM pg_proc p, pg_trigger t WHERE p.proname = 'log_of_users' AND p.prosrc NOT LIKE '%log_probe%' AND t.tgname = 'office_log_update' AND t.tgrelid = 'users'::regclass"
            soon(lambda: sql(COPY, made) == "1", "the triggers fit the table again")
            settled(COPY)

        # Killed again and again while accounts come and go
        stop, counts = threading.Event(), []
        writer = threading.Thread(target=writes, args=(COPY, stop, counts), daemon=True)
        writer.start()

        for _ in range(4):
            time.sleep(random.random() * 2)
            process.send_signal(signal.SIGKILL)
            process.wait()
            process, _ = start_node_again(process, 0)

        settled(COPY)
        stop.set()
        writer.join()
        check(len(counts) > 20 and not any(counts), f"every write went through, got {len(counts)}")
        settled(COPY)
        check(sql(COPY, "SELECT count(*) FROM office.log_batches WHERE away_since IS NOT NULL") == "0", "the log was never away, the triggers go on while a server starts again")
        since = moment(COPY)
        compared = f"SELECT count(*) FROM office.log_armed WHERE name NOT IN {UNLOGGED} AND compared_at < '{since}+00'"
        soon(lambda: sql(COPY, compared) == "0", "every table was compared")
        came = "SELECT count(*) FILTER (WHERE op = 'i') - count(*) FILTER (WHERE op = 'd') FROM office.log_lines WHERE name = 'users' AND op <> 'u' AND COALESCE(now, was) ->> 'email' LIKE '%@cut.example'"
        check(sql(COPY, came) == sql(COPY, "SELECT count(*) FROM users WHERE email LIKE '%@cut.example'"), "a line for everybody who came and went, none too many")

        # An older release comes back and knows nothing of the log
        older = os.environ.get("E2E_OLDER_NODE")

        if older:
            process.terminate()
            process.wait()
            old = subprocess.Popen([older], env=process.environment, cwd=os.environ["E2E_OLDER_NODE_DIR"])
            old.files = process.files
            nodes.append(old)
            wait_for_node(PORT + 10)
        else:
            print("skipped the older release over the log: no E2E_OLDER_NODE")
            process.terminate()
            process.wait()

        soon(lambda: sql(COPY, "SELECT until < clock_timestamp() FROM office.log_word") == "t", "the time of the triggers runs out", 40)
        waiting = sql(COPY, "SELECT count(*) FROM office.log_fresh")

        for number in range(20):
            sql(COPY, f"INSERT INTO users (email, display_name) VALUES ('older{number}@cut.example', 'Older')")

        check(sql(COPY, "SELECT count(*) FROM office.log_fresh") == waiting, "from there on no line is written, nobody would ever take it away")

        if older:
            base = f"http://127.0.0.1:{PORT + 10}"
            check(call("GET", "/api/site", base=base)[0] == 200 and sign_up({"email": "older.new@example.com", "password": "a good password"}, base=base)[0] == 201, "the older release signs people up")
            old.terminate()
            old.wait()

        # And the new one again: it says that it was away, and goes on with what is there now
        process, _ = start_node_again(process, 0)
        settled(COPY)
        check(sql(COPY, "SELECT count(*) FROM office.log_batches WHERE away_since IS NOT NULL") == "1", "the log says where it was away")
        text = undo("users", since, database=COPY)[1]
        check("The log wasn't on from" in text, f"and whoever takes something back reads it, got {text[:600]}")
        sql(COPY, "DELETE FROM users WHERE email LIKE '%@cut.example'")
        settled(COPY)
        since = moment(COPY)
        soon(lambda: sql(COPY, compared.replace(compared.split("'")[-2], f"{since}+00")) == "0", "every table was compared again")
        check(sql(COPY, "SELECT count(*) FROM office.log_shadow WHERE n <= 0") == "0", "and nothing is missing")

        # A line that can't be written, of a table that is never compared: the admins hear it all the same, and whoever looks for it reads that something is missing
        someone = sql(COPY, "SELECT id FROM users LIMIT 1")
        sql(COPY, f"INSERT INTO overage_use (user_id, month, server, seen, seen_at) VALUES ('{someone}', '2020-01', 'lost', '{{}}', 1)")
        settled(COPY)
        since = moment(COPY)
        sql(COPY, "ALTER TABLE office.log_fresh ADD CONSTRAINT lost CHECK (name <> 'overage_use') NOT VALID")
        sql(COPY, "DELETE FROM overage_use WHERE server = 'lost'")
        sql(COPY, "ALTER TABLE office.log_fresh DROP CONSTRAINT lost")
        soon(lambda: sql(COPY, "SELECT count(*) FROM mail_outbox WHERE template = 'alert' AND values::text LIKE '%lost a line%'") != "0", "a lost line of use is told", 40)
        text = undo("overage_use", since, database=COPY)[1]
        check("The log lost lines between" in text and "There is nothing to take back" in text, f"and the command says that not everything is in it, got {text}")
        check("The log lost lines" not in undo("overage_use", moment(COPY), database=COPY)[1], "for that time alone")

        # No room on the disk: it gives back what it has, tells the admins once and stands in nobody's way
        process.terminate()
        process.wait()
        environment = {**process.environment, "ANSEKAI_LOG_SPARE_MEGABYTES": "900000000"}
        process.environment = environment
        process, _ = start_node_again(process, 0)
        base = f"http://127.0.0.1:{PORT + 10}"
        soon(lambda: "MB left" in sql(COPY, "SELECT why FROM office.log_word"), "it turns itself off")
        soon(lambda: sql(COPY, "SELECT (SELECT count(*) FROM office.log_lines) + (SELECT count(*) FROM office.log_shadow)") == "0", "and empties its tables")
        check(sign_up({"email": "no.room@example.com", "password": "a good password"}, base=base)[0] == 201 and sql(COPY, "SELECT count(*) FROM office.log_fresh") == "0", "a sign up goes on without it")
        sql(COPY, "DELETE FROM users WHERE email = 'no.room@example.com'")
        code, text = undo("users", since, database=COPY)
        check(code == 0 and "The log isn't on since" in text and "MB left" in text, f"a look at a log that is off is no error, and it doesn't say that nothing happened, got {text}")

        # A host that wants none
        process.terminate()
        process.wait()
        process.environment = {**environment, "ANSEKAI_LOG_MEGABYTES": "0"}
        process, _ = start_node_again(process, 0)
        soon(lambda: sql(COPY, "SELECT count(*) FROM pg_trigger WHERE tgname LIKE 'office_log%'") == "0", "ANSEKAI_LOG_MEGABYTES=0 takes the triggers away")

        # One that is no main has no log, whatever it had before
        process.terminate()
        process.wait()
        process.environment = {key: value for key, value in environment.items() if key != "ANSEKAI_LOG_SPARE_MEGABYTES"} | {"ANSEKAI_LOG_SPARE_MEGABYTES": "0"}
        process, _ = start_node_again(process, 0)
        settled(COPY)
        process.terminate()
        process.wait()
        sql(COPY, "UPDATE site_settings SET role = 'node'")
        process, _ = start_node_again(process, 0)
        soon(lambda: sql(COPY, "SELECT (SELECT count(*) FROM pg_trigger WHERE tgname LIKE 'office_log%') + (SELECT count(*) FROM office.log_lines) + (SELECT count(*) FROM office.log_shadow)") == "0",
             "a node keeps no log and no line of one")
        check(undo("users", moment(COPY), database=COPY)[0] == 1 and "only the main server has one" in undo("users", moment(COPY), database=COPY)[1], "and there is nothing to take back on it")
        process.terminate()
        process.wait()
    finally:
        stop_nodes()
        subprocess.run(["dropdb", *ADMIN, "--if-exists", "--force", COPY], stdout=subprocess.DEVNULL)

    check(int(main_sql("SELECT count(*) FROM office.log_lines")) >= int(lines), "the log of the main itself went on all the time")


def test_log_of_the_run():
    """Everything the tests before this did went through the log of the main, and the tables were compared with it every few seconds."""
    settled()
    since = moment()
    soon(lambda: main_sql(f"SELECT count(*) FROM office.log_armed WHERE name NOT IN {UNLOGGED} AND compared_at < '{since}+00'") == "0", "every table was compared at the end", 40)
    told = main_sql("SELECT string_agg(values::text, ' | ') FROM mail_outbox WHERE template = 'alert' AND values::text LIKE '%log of changes%'")
    check(not told and main_sql("SELECT sum(missed) FROM office.log_armed") == "0", f"nothing was missing at any time, got {told}")
    check(main_sql("SELECT lost = (SELECT last_value + is_called::int FROM office.log_lost) FROM office.log_word") == "t", "and no line was lost")
