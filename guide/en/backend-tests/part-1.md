# backend-tests — part 1: CMake wiring, the C++ unit tests of accounts, plans, prices and billing, the e2e runner, accounts, alerts, billing and the link clients

## What this part is

Ansekai is the game backend (the server program, called `ansekai`). Tsunagi is its io_uring network engine, Kura is its object store, Kumi is its visual/Luau scripting. "main" is the first server of a fleet, a "node" is any other server that joins the main, a "module" is a switchable feature of a game (for example the `auth` module), a "link" is a game client connection that speaks the "Self protocol" (the sealed packet format Ansekai uses over TCP and UDP). This part of the guide covers eleven files of the test folder `Ansekai/backend/tests`:

- `CMakeLists.txt`: tells CMake which tests exist.
- `auth_test.cpp`, `plans_test.cpp`, `billing_test.cpp` and `prices_test.cpp`: small C++ unit tests (no server, no database), and `plan_store_test.cpp`, which works on the database of the e2e run.
- `e2e/__main__.py`: the runner of the end-to-end ("e2e") suite. It starts the real server and runs the Python tests in order.
- `e2e/accounts.py`, `e2e/alerts.py`, `e2e/billing.py`: e2e suites for panel accounts, health and alerts, and money.
- `e2e/clients.py`: small test clients (sealed TCP/UDP links, a WebSocket client, an ML-KEM helper). They are not tests, they are tools that other suites use.

A "unit test" checks one function. An "e2e test" starts the real `ansekai` binary against a real PostgreSQL database (and a ScyllaDB container for network usage) plus fake outside services (fake Google, fake mail server, fake Paddle, fake Telegram/Discord) and talks to it over HTTP like a real client would. If a check fails, the test process prints `FAILED in <test>: <name>` and exits with code 1.

## How it works from start to finish

```
ctest
 |- http_test, auth_test, critical_test, limits_test, tokens_test, realtime_test,
 |  rooms_test, billing_test, prices_test, plans_test, plan_store_test, office_log_test, thread_pool_test, link_test, shares_test, cache_test,
 |  members_test, code_test, game_mail_test, mail_pictures_test, docs_search_test, crashes_test   (each is one C++ executable, plain main())
 '- e2e  =  python3 tests/e2e <path to ansekai binary> [names...]
        |
        v
   __main__.main()
     1. pick(names)  -> the steps from PLAN to run (plus steps they need)
     2. drop + create the PostgreSQL test database, drop the ScyllaDB keyspace
     3. start fakes: Google, Paddle, alerts receiver (Discord/Telegram), operations fakes, SMTP
     4. start FaultProxy for PostgreSQL and ScyllaDB (the fault tests break them later)
     5. build one big environment dict (ports, secrets, temp dirs), start the real server
     6. wait_for_server(), then run(steps): each step is one test_xxx function, timed
     7. finally: stop nodes, terminate the server, shut fakes down, drop the database
```

Every e2e test function talks to the server through helpers in `harness.py` (not in this part, but used everywhere): `call(method, path, body, cookie=, extra=, base=)` returns `(status, headers, text)`; `check(condition, name)` aborts the run on failure; `new_account(email)` signs up and returns the session cookie; `create_game`, `main_sql` (run SQL on the main database through `psql`), `mail_to` (wait for a mail in the fake SMTP server), `sql_count`, `start_node`, `stop_node`, and so on. `call` always sends the "panel headers" (`PANEL`: `X-Ansekai-Frontend` secret and `X-Ansekai-Client: 127.0.0.1`), because the server only accepts panel requests from the frontend that knows that secret, and it uses the visitor address from `X-Ansekai-Client` for its per-address limits.

## Files

### `Ansekai/backend/tests/CMakeLists.txt` — registers the unit tests and the e2e test with CTest

One small file. It defines a CMake function and uses it for each unit test, then adds the e2e test.

#### `ansekai_add_test(name source)` (CMake function)
Makes an executable from `source`, links it with `ansekai_core` (the library that holds the server code), compiles it with `-Wall -Wextra`, and registers it with `add_test` so `ctest` runs it. Called for: `http_test`, `auth_test`, `critical_test`, `limits_test`, `tokens_test`, `realtime_test`, `rooms_test`, `billing_test`, `prices_test`, `plans_test`, `plan_store_test`, `thread_pool_test`, `link_test`, `shares_test`, `cache_test`, `members_test`, `code_test`, `game_mail_test`, `mail_pictures_test`, `docs_search_test`, and `crashes_test` when the build has no sanitizer. `auth_test`, `billing_test`, `prices_test`, `plans_test` and `plan_store_test` are in this part.

#### The `e2e` test registration
Finds the Python 3 interpreter (`find_package(Python3 ... REQUIRED)`; configure fails without it) and registers a test called `e2e` that runs `python3 <tests dir>/e2e $<TARGET_FILE:ansekai>`. Python runs a folder by running its `__main__.py`, which is why the folder path alone works. The generator expression passes the built `ansekai` binary path as the first argument. Timeout is 900 seconds (`TIMEOUT 900`). A comment says it needs a local PostgreSQL that trusts the `postgres` user (no password).

### `Ansekai/backend/tests/auth_test.cpp` — unit tests for passwords, tokens, emails, cookies and the env file

A plain C++ program, no test framework. It has its own macro, and a `main` that calls each test function in order and prints `ok`. It uses `ansekai::auth::hash_password`, `verify_password`, `normalize_email`, `random_token`, `sha256_hex`, `ansekai::http::Request` (its `cookie` and `query_value` methods) and `ansekai::core::load_env_file`.

#### `ANSEKAI_CHECK(condition)` (macro)
If the condition is false it prints `file:line: check failed: <text>` to stderr and calls `std::abort()`. It exists because `assert` is removed in release builds; this one always works. The `do { ... } while (false)` wrapper makes it behave like one statement. Same macro is copied in `billing_test.cpp`.

#### `passwords_verify()`
Proves that `hash_password("correct horse")` gives a string starting with `argon2id$` (the hash format is `argon2id$` followed by parameters, salt and hash), that the plain password does not appear inside the hash, that the right password verifies, and that a one-letter-different password and the empty password do not.

#### `same_password_gets_a_new_salt()`
Hashing the same password twice must give two different strings. That proves a random salt is used each time (so two users with the same password do not have the same stored hash).

#### `broken_hashes_do_not_verify()`
`verify_password` must return false, not crash, for garbage stored hashes: an empty string, another algorithm name (`bcrypt$...`), too few fields (`argon2id$1`), and a right-looking string whose salt/hash are not valid hex (`zz`).

#### `tokens_are_unique_hex()`
`random_token(32)` returns 32 random bytes as hex, so 64 characters; two calls differ. It also checks `sha256_hex("abc")` against the well-known SHA-256 test vector (`ba7816bf...15ad`), so the hash function is the real SHA-256.

#### `emails_are_normalized()`
`normalize_email` lowercases a good address (`Admin@Example.COM` becomes `admin@example.com`) and returns an empty string for bad ones: empty, no `@`, nothing before `@`, no dot in the domain (`a@b`), a dot at the end (`a@b.`), a space inside, and a carriage return/newline inside (that last one matters: it stops mail header injection).

#### `cookies_and_queries_are_read()`
Builds a `Request` by hand: a `Cookie` header `theme=dark; ansekai_session=abc; other=1` and a query string `code=4%2F0A%20b&state=xyz&empty=`. Proves `cookie("ansekai_session")` is `abc`, a missing cookie is empty, `query_value("code")` is URL-decoded to `4/0A b`, and a missing query key is empty.

#### `env_file_is_read()`
Writes a temporary file `ansekai_env_test` with a comment, a plain `KEY=value`, a padded and quoted `KEY = "two words"`, a line with no `=` ("broken line"), and a key that is also set in the process. Calls `load_env_file`. Proves: values are read, quotes and spaces are stripped, broken lines are skipped, and a variable already in the process environment is not overwritten (`ANSEKAI_TEST_C` stays `from process`, so a real environment beats the `.env` file). Side effects: it creates and removes a file in the current directory and sets environment variables.

#### `secrets_lock_and_open()`
Tests `ansekai::auth::encrypt_text` and `decrypt_text`, the AES-256-GCM part under the locking of the secrets in the database. With a random 64-letter key: the locked text of `ticket private key` does not contain the word `ticket`; opening it gives the text back; locking the same text again gives a different answer (a fresh nonce); another key opens nothing; a locked text with one letter changed opens nothing (the tag fails); a short text (`abcd`) opens nothing; an empty text locks and opens as empty. No database and no server, so it does not test `site::secrets` itself (that is `test_secrets_locked` in the e2e suite).

#### `main()`
Calls the eight tests in order and prints `ok`. Any failure aborts the process, so ctest sees a crash.

### `Ansekai/backend/tests/plans_test.cpp` and `plan_store_test.cpp` — tests of the plans

`plans_test` needs no database: the three plans of the build, ids nobody knows, names, the order of plans, stopped and deleted ones (with `set_plans`), the least and the most of every limit and one step further, and that everyone unlimited changes the limits and not the table.

`plan_store_test` takes the address of a database that has every migration, without one it says so and ends well. `test_plan_store` of `e2e/plans.py` runs it on the database of the run. Every change with every word it refuses with, everything that keeps a plan from being deleted, a delete while somebody gives the plan and the other way round, six new plans at once with room for one, a change inside a transaction that is undone, and what a server takes from another one.

### `Ansekai/backend/tests/billing_test.cpp` — unit tests for the money rules of billing

Tests the pure arithmetic in `ansekai/billing/money.hpp` (no database, no Paddle). Paddle is the payment provider. "Credit" is the usage in cents that a plan includes. "Overage" is use above that credit, charged to the subscriber later. Same `ANSEKAI_CHECK` macro as above. Functions under test: `owed_for_month`, `plan_of_month`, `month_range`, `pay_oldest_first`, `charge_outcome` and the enum `Outcome`.

#### `ANSEKAI_CHECK(condition)` (macro)
Same as in `auth_test.cpp`.

#### `owed_months()`
Arguments of `owed_for_month` are used cents, included (credit) cents, limit cents, already charged cents. Proves: use inside the credit owes 0; use above it owes the difference (2500 vs 2000 owes 500); never more than the limit (9000 vs credit 2000 with limit 1000 owes 1000); what was already charged is subtracted (500 - 300 = 200); a charge bigger than what is owed gives 0, never a negative; and a limit of 0 (not set) means nothing above the plan is owed.

#### `plans_of_months()`
`plan_of_month(plans the account had in the month, plan now)` picks the plan whose credit counts. Proves: a month that began on `live` and moved to `solo` keeps `live`; `solo` then `studio` gives `studio`; one plan in the list wins over "now"; `unlimited` beats `solo`; an empty history gives the plan of now; and a name that is not a real plan (`nonsense`) is ignored so the plan of now is used. (Rule: the plan with the most credit wins.)

#### `plans_with_the_same_credit()`
Puts three more plans into memory with `set_plans`. Proves: a paid plan with the credit of Solo isn't billed as Solo, of two with the same credit the one with more runs counts and then the dearer one, always whatever order they come in, and a deleted plan still counts.

#### `ranges()`
`month_range("2026-12")` gives the pair `("2026-12-01T00:00:00Z", "2027-01-01T00:00:00Z")`: December rolls over into the next year. February 2026 gives March 1st as the end. The pair is start inclusive, end exclusive, as UTC timestamps that PostgreSQL reads.

#### `balances()`
`pay_oldest_first(owed map, balance)` spends a prepaid balance on the oldest month first. With owed {2026-12: 500, 2026-10: 300, 2026-11: 400} and balance 500, it pays all 300 of October and 200 of November, nothing for December. A balance of 5000 pays everything; 0 pays nothing (empty map); negative (-200) pays nothing. The returned map holds only what was paid per month.

#### `moves()`, `moves_from_the_release_before()`, `moves_with_another_moment()`, `names()`, `old_copies()`, `rollbacks()`, `first_days()`
The rules of `ansekai/billing/steps.hpp` over `Bill`, the rows of one account in one month with the servers of a small network. `round(...)` is what the main does when each server says how much it counted, `round_before(...)` what 1.25 does with the same rows. A main with 100 runs and a node with 30 are 130 on the bill, whatever happens then: the node becomes the main and the main comes back, with the rows a release before wrote, with a moment of joining that lost its fractions; the main gets another name, also one that a server had before it; a server comes out of an old copy and says less; the main goes back to the release before and comes again, several times. What a server told until its first whole round is seen and free.

#### `brakes()`
`usage::brake::look`: a day and an hour of the rate at once for an account that did little, no more than the rate however often a row comes, all of it for a server that was away, nothing for a month that is long over, and numbers nobody can count to are refused.

#### `outcomes()`
`charge_outcome(http status)` returns `Outcome::Charged` for 200 and 201, `Outcome::Unknown` for 0 (no answer), 408 (time out) and 502 (Paddle failure) because Paddle may already have charged and it has no idempotency keys, so the charge is not sent again blindly; and `Outcome::Refused` for 400 and 429, where Paddle answered and charged nothing, so asking again is safe.

#### `main()`
Runs the five tests, prints `billing tests passed`, returns 0.

### `Ansekai/backend/tests/prices_test.cpp` — unit tests of the prices of the plans

The book of an environment is read and written, also one of a release before the amounts and one with odd entries. A price of Paddle is read, whatever is missing in it. `replace` remembers what was sold, `owner_of` finds whose a code is, `still_sold` counts a day from the stop of a plan and from the change of a price. `read_list` takes the good lines of an env file and names every other.

### `Ansekai/backend/tests/e2e/__main__.py` — the e2e runner: plan, name picking, environment, server start and stop

The entry point of the e2e suite (`python3 tests/e2e path/to/ansekai [suite or test ...]`). The module docstring explains usage: without names every test runs in order, except named-only steps (the fuzzer and the soak) which run only when named, for example `fuzz` or `soak`. A name is a suite name such as `rooms` or a test name such as `test_webtransport` (or `webtransport`); the tests it needs run before it. `E2E_ONLY=test_x` works like a name. The docstring also gives the docker command for the ScyllaDB container (`ansekai-scylla-dev`, host port 9142), says the native SDK test runs when `SDKs/native/build/ansekai_smoke` is built, and that WebTransport needs `aioquic` (skipped without it) and a real browser runs with `ANSEKAI_E2E_CHROMIUM` and `playwright-core` in `NODE_PATH`. It imports every suite module (accounts, oauth, security, alerts, operations, metrics, billing, connections, content, faults, fuzz, game_mail, games, jams, kumi, latency, load, members, native, network, players, ready_mail, realtime, rooms, server_code, soak, storage, sync, worlds, stress, usage, website), `FaultProxy`, and many constants and helpers from `harness`.

#### `class Step`
One test of the run. Constructor `Step(suite, test, gives=None, needs=None, named=False)`:
- `suite` is the module (its `__name__` is stored as `self.suite`), `test` is the function (`self.test`, `self.name`).
- `gives` is a label: the return value of this test is saved under that label for later steps.
- `needs` is a label: the saved value is passed to this test as arguments (`step.test(*results[step.needs])`, so the value must be a tuple/list). Example: `test_setup` gives `"admin"`, a pair of (admin cookie, hidden admin path); tests with `needs="admin"` receive `(admin, path)`.
- `named` is true for steps that run only when asked by name (the fuzzer, the soak, the room load, remote latency, the HTTP stress test), because they take minutes.

#### `PLAN` (list of `Step`)
The order of a whole run. The order matters: it starts with `website.test_setup` (the setup wizard, which creates the admin account and gives `"admin"`), then accounts, games, connections, players, native SDK tests, usage, billing, server code (plugins, loops, physics), rooms, storage, content, mails of games (`game_mail` and `ready_mail`, their tests with a node run beside the network tests), kumi, website, more billing, metrics, network (nodes, releases, rollouts), alerts, operations, security, worlds, sync, more security, faults, the named-only heavy tests, remote tests (shutdown, crash, hang, move), disk full, and finally `faults.test_main_crash` ("Last, the main of the run is another process after it"). Comments in the source explain two orderings: the network tests go last because their setup changes what every request sees, and `metrics.test_metrics` goes before the network tests because they leave members that new games could be placed on. In this part, the steps of `accounts`, `billing` and `alerts` are listed in `PLAN`.

#### `groups.py`
The tests of `PLAN` in groups that work on their own (`GROUPS`), and which groups a job at GitHub plays (`PARTS`). `main` asks `groups.missing` first of all: a test in no group, a name that isn't in the plan and a group no job plays end every run at once, so a new test can't be forgotten. `python3 tests/e2e --part 2/3` prints the groups of a part for `backend-ci.sh`, and fails when the workflow counts other parts than this file.

#### `pick(names)`
Returns the steps to run, in the order of `PLAN`.
- No names: every step that is not `named`.
- With names: for each name it first looks for a suite with that name (`site` is an alias for `website`); a suite wins over a test with the same name (`players` is a suite and `test_players` a test). If none, it looks for a test whose name equals the given name or the given name with `test_` added. If nothing is found it prints the list of suite names and exits with code 2.
- `group:<name>`: the tests of a group of `groups.py`, with the ones every group has (`ALWAYS`).
- Then it adds the steps that provide what the wanted steps need (`gives` equal to a `needs`). So running `alerts` also runs `website.test_setup` first.
Called by `main`.

#### `run(steps)`
Runs the steps one after another. Sets `running["test"]` to the step name (used by `check` for the `FAILED in <test>` message and by the stack dump on timeouts), times the step with `time.monotonic()`, passes the saved result if the step `needs` something, saves the result if it `gives` something, and prints one line per test with its seconds. At the end prints `ok, N tests in S s`. Any failed `check` ends the whole process with exit 1, so there is no "continue after failure".

#### `main()`
Does the whole setup, then runs, then cleans up.
1. Needs at least the server binary path (`sys.argv[1]`); otherwise prints the docstring and exits 2. Extra arguments are names; `E2E_ONLY` is added to them.
2. `pick(names)`.
3. Drops (if exists) and creates the PostgreSQL test database with `dropdb` / `createdb` using `ADMIN` args (host localhost, user postgres), always in UTF8 whatever the server of the machine has. If `WITH_SCYLLA`, drops the ScyllaDB keyspace with `cql(...)`.
4. Starts fake services in threads: fake Google (`FakeGoogle` on `GOOGLE_PORT`), the fake Paddle (`billing.start_paddle()`), the alerts receiver (`alerts.start_receiver()`), `operations.start_fake()`, the fake itch.io (`jams.start_itch()`), the fake Amazon (`amazon.start_amazon()`), and the fake SMTP server (`FakeSmtp` on `SMTP_PORT`, daemon threads). It sets `allow_reuse_address` on `socketserver.ThreadingTCPServer` so ports can be reused quickly.
5. Creates two `FaultProxy` objects in `proxies`: one in front of PostgreSQL (port `DATABASE_PROXY_PORT` to 5432) and one in front of ScyllaDB (`SCYLLA_PROXY_PORT` to `SCYLLA_PORT`). The server connects through them so fault tests can cut or hang the databases.
6. Builds `environment`: a copy of `os.environ` plus `DATABASE_URL` (through the proxy), `ANSEKAI_PORT`, `ANSEKAI_PUBLIC_URL`, `ANSEKAI_FRONTEND_SECRET`, `ANSEKAI_SETUP_TOKEN` (the setup of the main asks for it), `ANSEKAI_NODE_NAME` (the main is known by its own URL), the Google client id/secret and token/keys URLs pointing at the fake Google, `ANSEKAI_LOGIN=true` (a developer's `.env` may close signing in), SMTP settings that point to the fake mail server (so tests never use the real one), `ANSEKAI_STATUS_MINUTE=1` and `ANSEKAI_GUEST_SWEEP=1` (speed up counters and idle guest cleanup), and the dicts from `billing.environment()`, `alerts.environment()`, `operations.environment()`, `metrics.environment()`, `faults.environment()` and `game_mail.environment()` (the mail accounts of games lead to the mail server of the tests, `ANSEKAI_MAIL_TEST`), and `amazon.ENVIRONMENT` (the addresses of ours send to the Amazon of the tests). It also sets `ANSEKAI_ADMIN_SECOND_STEP=false` (the admin of the tests signs in with a password alone; `test_second_factor` sets the step up by hand) and `ANSEKAI_SECRET_KEY_FILE` to `SECRET_KEY`, a file in the temp folder, so the secrets of `site_settings` are locked in the tests too.
7. Release settings: a temp directory (`ANSEKAI_RELEASES_PATH`, `ANSEKAI_RELEASE_STATE`, `ANSEKAI_RELEASE_KEYS`, `ANSEKAI_UPDATE_PATH`, `ANSEKAI_COPIES_PATH`, `ANSEKAI_ROLLOUT_CHECK=1`, `ANSEKAI_MEMBERS_FILE`).
8. TLS: runs `openssl req -x509 ... prime256v1 ... -days 1 -subj /CN=localhost` to make a throwaway certificate and key, then sets `ANSEKAI_TLS_CERT`, `ANSEKAI_TLS_KEY`, `ANSEKAI_TLS_PORT`, `ANSEKAI_TCP_PORT`, `ANSEKAI_UDP_PORT`, `ANSEKAI_GOSSIP_PORT`, `ANSEKAI_PEER_PORT`, `ANSEKAI_INSECURE_NETWORK=true` ("Every server of the tests is plain HTTP on this machine"), and the ScyllaDB hosts (empty when `WITH_SCYLLA` is false), port and keyspace.
9. Storage: temp directories for `ANSEKAI_STORAGE_PATH` and `ANSEKAI_CACHE_PATH`, and `ANSEKAI_CACHE_MEMORY=3` (megabytes, small enough for tests to fill).
10. Copies the environment into `server_environment` (so tests that start nodes reuse it), starts the server with `subprocess.Popen([sys.argv[1]], env=environment)`, records `server_process["pid"]` and `server_process["process"]` (a test that kills the main starts another one and stores it there).
11. In a `try`: `wait_for_server()` then `run(steps)`. In `finally`: `stop_nodes()`, terminate and wait for the main (the one in `server_process`, which may differ from the first), shut down the fake Google and Paddle, sleep 0.2 s, `dropdb --force` the database, drop the ScyllaDB keyspace.
Side effects: databases dropped/created, many local ports used (the hundred from 4100 on, or from 4100 + 100 x `E2E_SLOT`, see `harness.py`), temp files, child processes. Edge case: the temp directories (`releases`, `certificate`, `files`, `cache_files`) are kept alive by the local variables until `main` returns.

### `Ansekai/backend/tests/e2e/accounts.py` — e2e tests of panel accounts: sign up, mails, codes, CORS, SQL injection, Google, ordering, profile

Covers the accounts of the panel (the website where developers manage their games). It imports many standard and `cryptography` modules and `from harness import *`, `from clients import *`, `from wire import *` (wire helpers live in `wire.py`). Most of those imports are not used here, they are shared with sibling suites (unclear: which are unused was not checked). Note `test_cors` is listed in `PLAN` between `connections` tests and `players` tests.

#### `test_mails()`
Proves the account mails. Signs up `mail.owner@example.com` (the `sign_up` helper completes the email-code step) and checks: a `welcome` mail with subject `Welcome to Ansekai`, sent From `Ansekai <no-reply@ansekai.test>` with Reply-To `support@ansekai.test` (the config addresses), both a text part ("Hi Mira," and "Open the panel") and an HTML part, and that pictures travel inside the mail (the only `Content-ID` is `<logo@ansekai>`, HTML uses `cid:logo@ansekai`, and has no `/mail/` URL). Then signs in with header `X-Ansekai-Client: 127.0.0.9` and checks the `signed_in` mail mentions that address (the frontend tells the server the visitor address). A wrong password gives 401. Then it creates a game (mail `game_created`, subject `Mail Game is ready`), turns the guest sign-in method on (mail `security_changed` containing "Guest was turned on"), creates a token setting (`jwt_hs256`, 7 days) and waits up to 10 s for a `security_changed` mail containing "7 days", then deletes the game (mail `game_deleted` containing "Gone for good on", the date the game is removed for good).

#### `test_accounts()`
The basic account rules. Registers `Player@Example.com` and checks 201, email normalized to lower case, cookie has `HttpOnly` and `SameSite=Lax`, `/api/auth/me` works with the cookie (200), fails without (401) and with a fake token (401). Registering the same email again must answer 202 with a `code` object (a taken email answers like a free one, so the sign up does not reveal which addresses have accounts) and the owner gets an `account_exists` mail. A timing check: the best of 2 register calls for free emails versus 2 for the taken email; the taken one must take more than half as long (the password hash runs in both ways so time does not leak either). Missing or non-boolean `acceptTerms` gives 400 (`terms_required`; `"yes"` is not accepted, only `true`). Bad email, short password and a password of 129 characters give 400. Login with `Content-Type: text/plain` gives 400 ("forms of other sites"). A wrong password and an unknown email give 401 with the same body. A second login makes a different session; logout answers 200 with `Max-Age=0` and closes that session while the other stays valid. Comment in the source: five codes of one purpose are allowed per 15 minutes, and the test takes one more later.

#### `test_codes()`
The email code step. Inner helper `first(path, body, kind)`: counts mails of that kind, posts, expects 202 and no `Set-Cookie`, returns the ticket and the new code from the mail.
- Sign up: no user row exists before the code (`sql_count`), the code itself is not stored (`email_codes.code_hash` does not contain it), a wrong code answers `{"error":"wrong_code"}`, a sign-up ticket used on the login endpoint gives 410, a code has eight letters without the ones that look alike, the right one works in small letters with a dash in the middle (`k7qm-4txp`) and creates the account (201, display name `Kai`, session cookie), a second use of the same ticket gives 410, the `welcome` mail follows, and the acceptance of the terms is saved with a version in `terms_acceptances` (kind `sign_up`). A taken email gets a ticket but no code mail, and its ticket opens nothing (401).
- Sign in: a wrong password sends nothing (401). The right password sends a code (mail `sign_in_code`, subject `Your sign in code`). Five wrong codes make the ticket die (the right code then gives 410), a made-up ticket gives 410. A new ticket with the right code signs in (200). Then `UPDATE email_codes SET expires_at = now()` expires leftovers.
- Forgot password: an unknown email still gets 202 with a 64-character ticket. A real one gets a `reset_code`; a short new password gives 400 and keeps the code; a good one gives 200 and a new session, and all older sessions are closed (401), a `password_changed` mail is sent, the old password no longer works, the new one does.
- Spam limit: after clearing the table, eight resets of one address give eight tickets and five mails. The last ticket takes the code of the newest mail (a wrong one is 401) and gives a new session; the other tickets are gone after that and the code opens no other step (410). Clears the table again.
- Order of mails: 300 `welcome` rows wait in `mail_outbox`, and a `sign_in_code` still arrives while some of them wait. A code whose `expires_at` has passed is never sent.

#### `test_access_ends()`
A new password and a new e-mail end everything that opened the account before. A sign in and a move of the e-mail that wait for their codes give 410 after a reset, and so does a reset code that went to an address the account left. The session that moved the account stays. One sign in reaches its last step while another connection holds the row of the account and raises `access_epoch`: 410, and no session is made. A deploy key goes on, the mail names how many there are.

#### `test_cors()`
CORS means browser rules for calls from other sites. Game player endpoints must be open to browser games, the panel endpoints must not. Checks `OPTIONS /api/players/login` answers 204 with `Access-Control-Allow-Origin: *`, allowed headers include `X-Ansekai-Key` and `Authorization`, exposed headers include `X-Ansekai-Protocol`. An error response (401 on empty login) still has the allow-origin header. A GET with a wrong key also has it. `GET /api/auth/me` (panel) has no `Access-Control-Allow-Origin` header.

#### `test_sql_injection()`
Sends a login with an email containing `' OR 1=1; DROP TABLE users; --` and expects 401 (not 200, not a crash), and `/api/auth/me` still answers 401 (so the server and tables are still alive).

#### `google_callback(state, code="good", cookie=None)` (helper)
Calls `GET /api/auth/google/callback?state=..&code=..` with the cookie `ansekai_oauth_state=<state>` (or a given cookie). Returns the `call` result. Used only by `test_google`.

#### `test_google()`
Sign-in with Google, using the fake Google server of the harness (`google_claims` is the dict of claims that fake server puts in its id token; `CLIENT_ID` is the test client id). Checks: `/api/auth/google` redirects (302) to `https://accounts.google.com/` with the right `redirect_uri` and a `state` that is also set as the `ansekai_oauth_state` cookie. With good claims the callback redirects to `PUBLIC + /dashboard` with a session and the display name from Google (`Google User`). A second login finds the same account. Inner function `refused(name, **change)` changes claims and expects a redirect with `error=google_failed` and no session. Cases: a state cookie that does not match (stolen state), a bad code, another audience, an expired token, an unverified email, another issuer. After each claim change it restores the good claims. Then a password account `owner@example.com` is created and a Google login with that email (new `sub`) must redirect with `error=email_taken` and no session (a Google account must not join a password account that nobody proved to own). Last part: moving the email of a Google account. It posts `/api/account/email` with a new address and expects 202 with a `current` object (a code is also sent to the address the account has now, because a Google account has no password to prove ownership). The code of the new address alone gives 400 `current_code_required`; both codes (`code` plus `currentTicket` and `currentCode`) give 200 and the new email.

#### `test_order()`
HTTP pipelining: one TCP connection sends four requests at once (a login POST, a `GET /api/hello`, another login POST, and a `GET /api/hello` with `Connection: close`) with the panel headers. The server must answer all four, in the same order (bodies: ticket, Hello, ticket, Hello). The answers are cut apart with a regex on `\r\n\r\n` and the JSON body. This proves a slow request (the login does password hashing) does not let a later fast one jump ahead on the same connection.

#### `test_profile()`
Name and avatar of an account, each only for its own owner. Uses two accounts (`owner`, `stranger`). Inner helpers: `name(value, cookie)` posts `/api/account/name`; `raw(method, path, data, kind, cookie)` makes a byte-level request (because `call` reads text) and returns status, headers, bytes; `upload(data, kind, cookie)` posts `/api/account/avatar`.
- Names: an empty name or one of 81 characters gives error `invalid_name`; `"  Ayşe Kaya  "` is saved trimmed and returned by `/api/auth/me`; no cookie gives 401.
- Avatar: starts as `None`. An SVG (`image/svg+xml`, "could run code") gives `invalid_avatar`; content type `text/plain` gives 415; a file with a PNG header and 256 KiB of `x` gives 413 (too big); a small PNG (PNG signature plus 1024 bytes) is saved and the user avatar becomes an address starting `/api/account/avatar?v=`. Fetching it gives 200, the same bytes, `Content-Type: image/png` and a `Cache-Control` with `immutable`. Another account gets 404 from `/api/account/avatar`. `POST /api/account/avatar/remove` gives 200 and the avatar is `None` again.

### `Ansekai/backend/tests/e2e/alerts.py` — e2e tests of /api/health, alert channels (Discord, Telegram, email), the node watchdog and Telegram linking

Starts a fake Discord and a fake Telegram on one port and keeps every message. "Alerts" are problem and resolved notices the admin side sends about servers (a node down, old security updates). The module docstring says that.

#### Module constants and state
`ALERTS_PORT = PORT + 9`; `TOKEN` is a fake Telegram bot token; `OS_UPDATES` is a temp file path (what `ansekai-os-check` would count on the main: a JSON with `security` count and `since` time); `received` is a list of `{channel, text, chat}` dicts for every message that reached the fake services; `updates` is the list of messages "chats send the bot" that the server reads through `getUpdates`.

#### `class Receiver(http.server.BaseHTTPRequestHandler)`
The fake Discord/Telegram HTTP server. `log_message` is silenced. `do_POST` reads the JSON body. If the path ends with `/getMe` it answers `{"ok":true,"result":{"username":"ansekai_test_bot"}}`; if it ends with `/getUpdates` it answers the updates whose `update_id` is at least the request's `offset` (so each update is delivered once as the server moves its offset). Any other POST is an alert: channel is `discord` if the path starts with `/discord`, `telegram` if it starts with `/telegram/bot<TOKEN>/` (so a wrong token would be `other`), else `other`. It stores text (`content` for Discord, `text` for Telegram) and `chat_id`, and answers 204 for Discord, 200 with `{}` for the others.

#### `start_receiver()`
Starts a `ThreadingHTTPServer` on `127.0.0.1:ALERTS_PORT` in a daemon thread and returns it. Called by `__main__.main()`.

#### `environment()`
Returns extra server environment: `ANSEKAI_TELEGRAM_API` pointing to the fake Telegram, `ANSEKAI_ALERTS_EVERY=2` (alert loop every 2 seconds), `ANSEKAI_OS_UPDATES` the temp file. Merged by `main()`.

#### `waited(channel, words, seconds=30)`
Polls `received` every 0.2 s until a message on that channel contains `words`; returns it or `None` after the timeout. The workhorse of this file.

#### `test_alerts(admin, path)`
Takes the admin cookie and the hidden admin path (`path`) from `website.test_setup`; admin requests need header `X-Ansekai-Admin: <path>`. Inner `settings(body)` posts `/api/admin/alerts`.
- `GET /api/health` answers 200 `{"status":"ok"}`. `GET /api/admin/alerts` without the admin header gives 404 (the admin side is hidden).
- Invalid values: `telegramToken: "not a token"` gives `invalid_telegram_token`; a Discord webhook that is not a Discord one gives `invalid_discord_webhook`.
- Valid set: email on, token, chat `-100123`, and a Discord webhook pointing to the fake. The answer says telegram and discord are set and shows the chat, but the token never appears in the answer.
- `POST /api/admin/alerts/test` sends a test to every channel: both reach the fakes (chat `-100123`) and the admin also gets an `alert` mail at `new@ansekai.test`.
- OS security updates: writes counts through inner `counted(security, days)`. 3 updates waiting 6 days (less than a week) produce no message after 5 s. 8 days produces a Discord "Problem: 3 security updates wait on ..."; writing 0 gives "Resolved: 3 security updates wait on ...".
- Backups: inner `backed_up` writes `backup.json` the way `ansekai-backup` does. A failed one gives "Problem: The backup of the database failed on ..." with the age of the last good one, also when its message ends inside a letter once it is cut; a good one resolves it; one from four days ago gives "has no new backup".
- A node going down: starts a node (`start_node(0)`), takes a join code (`forget_member`), registers it with `/api/setup` (role `node`), waits up to 30 s until the main sees it `alive` (the inner `node_alive` reads `/api/admin/network`), sleeps 5 s (two alert rounds), clears `received`, stops the node, and expects "Problem: The server <node> is down" on Discord (40 s) and on Telegram. Restarting it (`start_node_again`) gives "Resolved: The server ... is down". Killing it (`node.kill()`) and starting again gives "started again after it stopped without a shutdown" (a crash is told by the node itself when it starts again, through the main). The `finally` stops the node. The comment explains why the node must be seen alive first: gossip pings a dead member only every few rounds.

#### `test_database_alert(admin, path)`
A node whose PostgreSQL goes away tells the main so. The node reaches its database through a `FaultProxy` on `NODE_PROXY_PORT`, joins, and has 8 s to see the network once. Then the proxy is `down`, and in a second round `hang` (every statement waits for its timeout): Discord gets "PostgreSQL doesn't answer <node>", and "Resolved" once the proxy is `up`.

#### `test_watchdog()`
systemd gives a Unix datagram socket (`NOTIFY_SOCKET`) and a time (`WATCHDOG_USEC`) to a service; the service must send `WATCHDOG=1` to it regularly, otherwise systemd restarts it. The test makes a temp folder and binds a `AF_UNIX` datagram socket, starts a node with `NOTIFY_SOCKET` and `WATCHDOG_USEC=3000000`, and reads two datagrams; both must be exactly `b"WATCHDOG=1"`. On `socket.timeout` the check fails with "systemd hears the server". The `finally` stops the node and cleans up. The docstring-like comment says the server tells systemd while it answers its own `/api/health` (so a hung server stops notifying).

#### `test_telegram(admin, path)`
Linking a developer's Telegram to their account. Creates account `telegram.developer@example.com`, sets the bot token and chat through the admin API. Inner `account(path_, body)` calls `/api/account<path_>` (POST if a body is given, else GET).
- `GET /api/account/telegram` answers `{"available":true,"linked":false,"username":"","linkedAt":null}`.
- `POST /api/account/telegram/link` gives a `url` starting `https://t.me/ansekai_test_bot?start=`; the part after `start=` is a code.
- The test appends fake updates: `/start wrong` from chat 555 gets the answer containing "old or was used"; `/start <code>` gets "Linked." and the account page shows linked with username `dev`. A second chat (556) using the same code gets "old or was used", and the `user_telegram` table still has chat 555 only (a code links once).
- Notifications: defaults for `balance_low` are `{"email":true,"telegram":true,"cents":500}`. Setting `spend_fast.curve` to `[0,500,400,800,1000]` (goes down) gives `invalid_curve`; `[0,250,500,750,1000]` with `topup.telegram=false` is saved. `GET /api/billing/spend` returns that curve and a `drawn` field ("the panel gets the curve with the month").
- Unlink from the panel gives 200, state not linked, and the chat hears "Unlinked from the Account page".

### `Ansekai/backend/tests/e2e/billing.py` — e2e tests of plans paid through a fake Paddle: checkout, webhook, cancel, overage charges, balance, trials, prices

Paddle is the payment provider (merchant of record). In Ansekai a developer account has a plan (`solo` free, `studio`, `live`, `unlimited`). A paid plan is a Paddle "subscription". A webhook is a signed HTTP call from Paddle to `POST /api/billing/paddle` that tells the server about events. "Overage" is use above the plan credit; the server charges it with a one-time charge on the subscription every "week" (shortened by `ANSEKAI_BILLING_WEEK=3` seconds). "Balance" is prepaid money the developer topped up; it pays overage first. The module docstring says a Paddle of the tests answers on `PADDLE_PORT`, the server never reaches the real one.

#### Module constants and state
- `WEBHOOK_SECRET = "pdl_ntfset_test_secret"`: the secret the server verifies webhooks with.
- `PRICES`: map (plan, interval) to a price id: `pri_studio_month`, `pri_studio_year`, `pri_live_month`, `pri_live_year`.
- `AMOUNTS`: cents Paddle sells those for as strings: 4900, 49000, 29900, 299000. Comment: Studio by the month comes with two free weeks.
- `OTHER_PRICES`: extra prices the admin can type, `plans.py` adds its own: a twin of Studio month without a trial (`pri_studio_month_again`), a cheaper Studio (`pri_studio_month_new`, 3900) and its twin (`pri_studio_month_new_again`), an archived one, and one that does not renew (interval `None`). Tuple shape (amount, interval, status), and as a fourth part fields of the price that aren't the usual ones.
- `USAGE_PRODUCT = "pro_usage"`: the product id charges of use go under.
- `paddle`: the in-memory state of the fake: `customers`, `transactions`, `subscriptions`, `patches`, `charges`, `portals`, `notifications`, `replays`, `calls` (ordered list like `("charge", sub_id)`), `charge_answer` (`"ok"`, `"refused"`, `"lost"` or `"broken"`), `charged` (transactions Paddle "made"), `refusing` (ids of subscriptions whose card refuses to end a trial), `looked_up` (codes the admin side asked about), `no_products` (the key may read prices alone).
- `KEYS`: the two bearer keys the fake accepts (sandbox and production test keys).
- `ids`: an `itertools.count(1)` for making ids.

#### `paddle_price(price)`
Builds the JSON of a Paddle price object for the fake: amount and interval from `OTHER_PRICES` or from `AMOUNTS` (interval `year` if the id contains `year`), a 14-day day trial only for `pri_studio_month` and `pri_studio_month_new`, a billing cycle (none when not renewing), and product name `Studio` or `Live`. A code with `_live` behind it is the one of production, for the same amount. Subscriptions carry the whole price like those of Paddle do.

#### `class PlansPage`
The page Plans of the admin side: `get`, `plan`, `post`, which puts the revision of now into the body unless there is one, and `sell_for(plan, month, year, environment)` for codes like `pri_a` or `pri_a:pri_without_its_trial`.

#### `environment()`
Server environment for payments: sandbox mode, API URL to the fake, API key, webhook secret, client token, `ANSEKAI_PADDLE_PRICES` (a comma list `plan:interval:price`, with a fourth part, the price without a trial, for `pri_studio_month`; the first start takes the list into the database), usage product, a full second set of `ANSEKAI_PADDLE_PRODUCTION_*` values (the admin can switch to production on the admin side), and speed-ups: `ANSEKAI_BILLING_USAGE_EVERY=2`, `ANSEKAI_BILLING_CHECK_EVERY=2`, `ANSEKAI_BILLING_WEEK=3`, `ANSEKAI_SPEND_CHECK_EVERY=1`.

#### `stamp(moment=None)`
Formats a time as an ISO UTC string with microseconds and `Z`, like Paddle does.

#### `carried(customer)`
What the checkout of an account carries: the user id and the proof that the server gives for this customer (HMAC-SHA256 with `WEBHOOK_SECRET` over `checkout:<user>:<customer>`). The account comes from `billing_customers`. Used by `subscription` and by the tests of the checkout.

#### `subscription(sub_id, customer, price, status="active", scheduled=None)`
Builds a Paddle subscription JSON: id, status, customer, times, a 30-day billing period (none when `canceled`), `scheduled_change`, one active item with the price id, and the `custom_data` of `carried(customer)`.

#### `class FakePaddle(http.server.BaseHTTPRequestHandler)`
The fake Paddle API server.
- `log_message`: silenced.
- `answer(status, data)`: sends JSON as `{"data":..,"meta":{..}}` for success or `{"error":..}` for status 400 and above.
- `body()`: reads the JSON request body (`null` if empty).
- `do_GET`: `/customers?email=` finds customers by email; `/subscriptions/<id>` returns a stored one; `/notifications?status=` lists stored notifications with that status; `/transactions?subscription_id=` lists `charged` transactions of one subscription (a charge whose answer was lost is among them); `/prices/<id>` and `/prices?status=`; anything else 404.
- `do_POST`: first checks the `Authorization` is one of `KEYS` and `Paddle-Version` is `1`, else 403. Then: `/customers` (409 if the email exists, else makes `ctm_...`), `/transactions` (makes a `draft` transaction and stores it), `/subscriptions/<id>/cancel` (records the call; `effective_from: immediately` cancels now, otherwise sets a scheduled cancel at period end), `/notifications/<id>/replay` (records, and 0.2 s later sends the same event again to the webhook with the same `event_id` through a `threading.Timer`, answer 202), `/subscriptions/<id>/charge` (records and stores the charge; `refused` answers 400 `subscription_payment_declined`; unless `charge_answer` is `broken` it records a transaction in `charged`; `lost` and `broken` answer 502, otherwise 200), `/subscriptions/<id>/activate` (ends a trial: status becomes `active`, or 400 `subscription_payment_declined` for a subscription in `refusing`), `/customers/<id>/portal-sessions` (returns fake portal urls), else 404.
- `do_PATCH`: changes a subscription (items, scheduled change), records the patch in `paddle["patches"]`.

#### `start_paddle()`
Starts a `ThreadingHTTPServer` for `FakePaddle` on `PADDLE_PORT` in a daemon thread and returns it (so `main` can shut it down).

#### `send_event(event_type, data, event_id=None, secret=WEBHOOK_SECRET, when=None)`
Posts a webhook to `/api/billing/paddle` signed like Paddle: header `Paddle-Signature: ts=<time>;h1=<hex HMAC-SHA256 of "<time>:<raw body>">`. Parameters: `event_id` (generated if omitted, give the same id twice to test duplicates), `secret` (give a wrong one to test refusal), `when` (give an old time to test replay protection). Returns the HTTP status (it catches `HTTPError`).

#### `plan_of(cookie)`
Returns the `plan` field of `/api/auth/me` for that session.

#### `wait_until(condition, what, seconds=15)`
Polls a function every 0.2 s; on timeout calls `check(False, what)` which fails the run. Used because the server does money work in background loops.

#### `test_billing()`
The big one. Uses `billing(path, body, cookie)` (an inner helper for `/api/billing...`).
1. State: `GET /api/billing` shows payments enabled, environment `sandbox`, the client token, intervals per plan, no subscription, and `offers` with price, currency and trial taken from Paddle (Studio month has the 14-day trial, Live year none). Without a cookie it is 401. `GET /api/billing/offers` is public (the landing page uses it) and has no `clientToken`.
2. Checkout: free plan `solo` is refused (400), an interval with no Paddle price (`week`) is refused, missing terms gives `terms_required`. A good one returns a `customerId`, `priceId`, `userId` and a `proof` that matches `carried`; a `terms_acceptances` row (kind `purchase`, detail `studio:month`) is kept; the fake Paddle has a customer with the account email and no draft transaction is left. A second checkout keeps the same customer.
3. Webhook trust: wrong secret gives 401, a signature an hour old gives 401, plan unchanged. A signed `subscription.created` gives the plan `studio`, the event is kept in `billing_events` once; the same `event_id` again still answers 200 (idempotent).
4. Rules of a running subscription: the panel shows it; a second checkout for the same account gives 409; `POST /api/plan` to change plan gives 409 (a plan paid through Paddle does not change around it); `/change` gives 404; buying again for a year gives `already_subscribed`; an older `subscription.updated` (a day old, other price) that comes late is ignored.
5. Cancel and resume: `/cancel` sets `cancelAt` and keeps the plan; a new plan checkout still says `already_subscribed`; `/resume` clears it and the fake got a PATCH with `scheduled_change: None`. `/portal` returns the Paddle portal `url` and `paymentUrl`.
6. Past due keeps the plan (status shows `past_due`); `subscription.canceled` moves the account to `solo` and the subscription becomes `None`. After it any plan can be bought again.
7. Overage: a second account subscribes to Studio, creates a game. Limits: a game limit above the account limit gives `limit_above_account`; setting the account limit to 2500 cents works; the game limit 2500 works and the overage shows `gamesLimit` 2500 and `credit` 2000; lowering the account below its games gives `limit_below_games`; a negative limit gives 400; another owner's game gives 404. Then plugin runs are inserted into `plugin_usage` through SQL: 160 million runs (10 million come with Studio; each million above costs 20 cents; 30 dollars of use, 10 above the 20 dollar credit) and the test waits for exactly one charge of 1000 cents under the usage product, `effective_from: immediately`, with a description starting `Use above the Studio plan in `.
8. Refunds: a `transaction.completed` event ties the transaction id to the charge row. An `adjustment.created` refund in `pending_approval` changes nothing (`refunded_cents` 0); `adjustment.updated` `approved` sets 400; an older `pending_approval` copy later does not undo it; the panel shows `refundedCents` 400.
9. Under a dollar waits: 2 million more runs (40 cents) is not charged within 7 s. Past the limit: 500 million more runs make only the rest up to the 25 dollar limit be charged (15 dollars, 1500 cents), and the panel shows the charge `charged` with `overage.reached` true.
10. Limit reached: signing up players still works, but `/api/cache/set` with a player token gives 403 `overage_limit`, and the developer gets an `overage_limit` mail. Raising both limits to 100000 lets the cache work again (after the loop notices). The weekly look (`overage_weeks.next_at`) is pushed one hour ahead so the cancel below is the one that charges.
11. Cancel charges what is owed first: after 100 million more runs, `/cancel` leads the fake to see `("charge", sub)` then `("cancel", sub)`, and the last `overage_charges` row has reason `cancel` and 10540 cents (762 million runs in all is 150.40 dollars of use, 130.40 above the credit, 25 already charged). An account without overage (`sub_owner`) has no charges.
12. Solo (no subscription): the 2 dollar credit is all a game may use; a limit without a subscription allows nothing (`overage.chargeable` false); after 20 million runs the cache gives 403.
13. Lost news: a subscription whose period ended 2 days ago and that Paddle has canceled is found by the server asking Paddle itself, the plan goes to `solo`. `started_at` and `period_starts_at` are saved.
14. Replay: a failed notification in the fake is replayed by the server and taken once (`paddle["replays"] == ["ntf_lost"]` even after 5 s).

#### `test_plan_ends(admin, path)`
What happens when a paid plan ends (needs admin). Inner helpers: `me`, `subscribe(email, sub_id)` (makes an account, checkout, subscription, and 3 games), `locked_ids`.
- Failed payment then canceled: `past_due` sets `paymentFailed` with no locked games and plan `studio`; `canceled` sets plan `solo`, `lockedGames` 2 (a free plan has room for 1 game, the other 2 get locked), `lockedByPayment` true. A locked game refuses changes with 423 (`/api/game/loops/create`).
- Admin cancels (`/api/admin/users/cancel-plan`): the plan becomes `solo`, the fake got a cancel with `effective_from: immediately` (subscription `canceled`), `lockedGames` 2 and `lockedByPayment` false (the notice must not blame a payment).
- Two subscriptions on one account (account made twice at checkout): the second gives `live`; if Paddle answers the cancel of one with a price the server no longer sells, the answer cannot be kept but the subscription still ends here; the admin cancel reaches both; an older event of the second one that comes late does not restart it.
- Gift: `/api/admin/users/gift` of a month of `live` sets the plan; 3 games fit; then `plan_gifts` is moved into the past with SQL and the billing loop takes the plan back (within 30 s) to `solo` with 2 locked games, not blamed on a payment.

#### `test_balance()`
Prepaid balance ("top-up"). Defaults: `cents` 0, `stopRegionsCents` 200, `stopGameCents` 50, `amounts` `[1000, 2500, 5000]`. A top-up below 500 or above 1,000,000 cents gives `invalid_amount`; without terms gives `terms_required`. A good 2500 top-up returns a `transactionId` (`txn_...`) and `customerId` (`ctm_...`); the transaction in the fake has the usage product, the amount 2500, and the customer; the balance stays 0 until paid. A `transaction.completed` event (sent twice) adds 2500 once; `balance_topups.fee_cents` and `earnings_cents` store 200 and 2300 (what Paddle kept). Refunds: pending takes nothing, approved takes 1000 (balance 1500, `refundedCents` 1000); a `chargeback` of 1500 takes the rest (0); a `chargeback_reverse` gives it back (1500). On a plan: with Studio and limits, 160 million runs (10 dollars above the credit) are paid by the balance (500 left) with no card charge, and the panel shows the charge `fromBalance` true with 1000 cents. 40 million more runs (8 dollars) take the 500 balance first and charge 300 on the card (`unit_price.amount == "300"`). In `balance_entries` the sum of `use` entries is -1500 and none has an empty `topup_id` (each spent cent is tied to the top-up it came from).

#### `test_solo_balance()`
A free `solo` account that tops up. Stops: `regionsCents` below 100 or `gameCents` below 50 gives `invalid_amount`; regions below game gives `regions_below_game`; (300, 100) is saved. `extra-regions` without balance gives `balance_low`. After a 1000 top-up, `users.spend_rules` JSON shows `account` 900 and `hard` 1000 ("Solo may spend its balance less the stop of the game"). Turning `extra-regions` on works, `spend_rules.extraRegions` holds the game and `multiplier` 2, and `/api/game/rooms/regions?id=` reports `extraRegions`. Runs in steps: 31 million runs take 4 dollars above the 2 dollar credit from the balance (600 left) and the game goes on (`overage.reached` false); 15 million more takes 3 dollars (300 left, the stop of the regions), and `extraRegions` becomes empty (nothing new opens there, but `multiplier` stays 2 for what still runs); 11 million more reaches the game stop (`overage.reached` true) and `hard` is above `account` (what is left pays for a smooth stop). The table `notices_told` ends up with the events `balance_low,game_stopped,regions_stopped,spend_fast` (each told once) and four `notice` mails in `mail_outbox` (the default is email on).

#### `test_gifted_balance(admin, path)`
A Solo account tops up 10 dollars, then the admin gives it Studio for a month. The balance goes on above the plan: `users.spend_rules` has `credit` 2000 and `account` 950, and no regions to pay for. 135 million runs cost 5 dollars above the credit, the balance pays them and the game goes on. Then the gift is taken back within the month: its credit and its runs count until the month ends, so nothing stops and nothing is taken twice. Another five million runs take one dollar more.

#### `test_balance_after_subscription(admin, path)`
A Studio subscription with a limit of nothing ends within its month, then the account tops up 10 dollars. The credit of Studio counts until the month ends (`credit` 2000, `multiplier` 1) and the balance is above it (`account` 950). 125 million runs are 3 dollars above the credit, the balance pays them. Then the admin gives a month of Studio, which changes nothing about who pays: `byBalance` is true, the game goes on, and another five million runs take one dollar more.

#### `test_revenue(admin, path)`
The admin revenue page. `GET /api/admin/revenue` without the admin header is 404; with it, environment `sandbox`. It checks sums from earlier tests: use above plans gross 1000 and refunded 400; top-ups gross 3500, fee 200, earnings 2300, refunded 1000; this month holds all 3500; and the held balance: `addedCents` 3500, `refundedCents` 1000, `heldCents` = added - refunded - spent, `accounts` 2. (It depends on what `test_billing` and `test_balance` did before: order dependent.)

#### `test_payment_attacks(admin, path)`
Hostile requests on money. Inner `billing(cookie, route, body, extra, content_type)`.
- No cookie gives 401 on ten billing routes (`""`, `/spend`, `/topup`, `/checkout`, `/cancel`, `/portal`, `/extra-regions`, `/stops`, `/limit`, `/game-limit`).
- A foreign `Origin: https://evil.example` gives 403; a `text/plain` body gives 400.
- Top-up amounts `2500.5`, `"2500"`, `True`, `-1000`, `0`, `2**63-1`, `None`, `[2500]`, `{"cents":2500}` all give 400 `invalid_amount`. Stops with a float, string, negative, `2**62` or `None` give 400.
- Another account's game (even written in upper case) gives 404 on `/extra-regions` and `/game-limit`. The admin routes (`/api/admin/revenue`, `/api/admin/payments` GET/POST) give 404 to a developer even with the right admin path header.
- Webhook forging: a top-up transaction of the victim is only added by a signed event; wrong secret 401, old signature 401, unsigned 401, and the victim balance stays 0.
- A discount: paid 1000 of 5000 (discount 4000) puts only 1000 on the balance.
- Notification settings `5.5`, `1e30`, `-1` for `balance_low.cents` give 400.
- A chargeback after spending: with a 1000 top-up and 4 dollars spent (balance 600), a chargeback of 1000 leaves -400. Then `spend_rules.hard == spend_rules.account` (nothing above the credit) and `extra-regions` gives `balance_low`.
- Rate limit: 30 top-ups in a row must include at least one 429.

#### `test_billing_fixes()`
Regression tests for fixed money bugs. Inner helpers: `billing(cookie, ...)`, `subscribe(cookie, sub_id, plan, status, price)`, `runs(game, count, months_back)` (SQL insert/add to `plugin_usage` for this or an earlier month), `charges(user_id)` (count of `overage_charges` whose `transaction_id` does not start with `balance:`), `me(cookie)` (user id).
- Trial only once: a first Studio checkout has `trial` true and price `pri_studio_month`. After a first trial subscription is canceled, the next checkout uses `pri_studio_month_again` (no trial, `trial` false) and the panel offer shows `trial` None. A subscription opened by hand with the trial price while trialing is activated at once (`("activate", sub)` in the fake calls) and becomes `active`. A second trial whose card refuses the payment is canceled at once and leaves the account on `solo`.
- Race: four cancels at the same moment (threads) charge the overage once (one `overage_charges` row, one `("charge", sub_race)` call).
- Plan of the month: an account on Live last month (via a `plan_history` row) and Studio now, with 200 million runs last month (38 dollars on Studio, 18 above credit; 20 dollars on Live, inside its credit of 75), gets no charge; `plan_history` keeps `studio` as the latest row.
- Lost answers: with `charge_answer = "lost"` the charge row becomes `unsure` and is not sent again (one charge call after 5 s). After the row's `updated_at` is moved 11 minutes back, the server asks Paddle's transactions, finds it, and marks it `charged` with a `txn_` id, still one charge call. Then with `broken` (Paddle failed before charging) the next charge is `unsure`; after the 11 minute move and answer `ok`, the server sends it again and two charges exist in the fake, each once. The `finally` resets `charge_answer` to `ok`.

#### `test_overage_escapes()`
What was used above the plan is paid, and only a checkout of this server gives a plan. Inner helpers: `billing(cookie, path, body)`, `subscribe(cookie, sub_id, plan)`, `me(cookie)`, `runs(game, count)`, `rules(user)` (the `spend_rules` of the account), `wait_a_week(user)` (moves the weekly look an hour ahead).
- A lower limit: an account uses 30 dollars of runs under a high limit, then both limits go to 0 and more runs come. The weekly charge is exactly what was owed when the limit went down.
- A card that refuses (`charge_answer = "refused"`): after one refusal the rules stay as they are; after the second (`updated_at` moved 2 hours back) the account may use nothing above its plan and the panel shows `unpaid`. `/retry` with the same card changes nothing; with a good card `unpaid` is 0 and the limit works again. The `finally` resets `charge_answer`.
- An account with an `uncollectible` charge (`bounced`) gets nothing above its plan. `/retry` with a card that refuses leaves it so, and with a Paddle that says nothing (`broken`) `asking` is true and the rules stay closed. When the server asks Paddle 11 minutes later, the charge goes again and the limit works.
- The bank: an `adjustment.created` with `chargeback` for a paid charge closes the rules at once, `/retry` can't pay it (`unpaid` equals `takenBack`), and a `chargeback_reverse` opens them again.
- The last day: with `cancel_at` 20 hours ahead the rules allow nothing above the plan.
- Checkouts this server didn't open: a subscription with a customer of another account, with an unknown customer, or with the proof of another customer is answered 200 but not kept, and no plan changes. The account whose customer was named can still buy.
- Limit of calls: 25 checkouts in a row give at least five 429.

#### `test_trials(admin, path)`
The page Plans shows the trial of Studio as Paddle has it, Live has none. `/api/admin/plans/trial` takes only paid plans and booleans, a developer gets 404, and `trials` on the route of the payments is refused. Turning Studio's trial off: the landing offer shows no trial, a first checkout gives `trial` false and the price `pri_studio_month_again`, and a trialing subscription that starts anyway gets activated at once. A trial that ran before it was turned off stays one, after another event and after the hourly look at the subscriptions without a price, which asks about a paid one and not about it. `finally` turns it on again; the offer has a trial again.

#### `test_payment_orders(admin, path)`
Events and clicks in any order. A refund before the payment it is of leaves only the rest on the balance. Twelve times the end of a subscription and a gift of the admin at the same moment: the gift counts every time. Sixteen times a payment and its refund at the same moment, for a top-up and for a charge on the card: no refund is lost. Two subscriptions of one account: `GET /api/billing` shows the better one and the other, a cancel ends both, taking it back keeps the one that was shown or the one the request names. A trial that is canceled is never charged, the first subscription keeps its trial, a later trial is activated.

#### `test_payments_switched(admin, path)`
Payments off, on, off and on again, three times in a moment too. An account that used 80 dollars while they were off starts with nothing owed and its whole credit, its top-up stays, and only use after that is paid; the curve of the month and its samples count the same. One that owed ten dollars before the pause owes exactly those after it, and is charged once. The admin ends a plan right after payments came back: what was owed before is charged with it. A month of Solo is never charged to the card of a later plan. While they are off the people of a game jam can't be given balance. Waits for `billing_spans.started_at`.

#### `test_paddle_hangs(admin, path)`
The Paddle of the tests takes calls and says nothing (`paddle["answering"]` cleared, `paddle["holding"]` is the path it holds). Forty requests for the public prices answer within four seconds with what is kept beside the prices, and without prices when nothing is, an account is served meanwhile, and the prices come back with Paddle. Then ten top-ups at once: three wait, seven get 503 `paddle_busy` at once, and everybody else is served.

#### `test_payment_links(admin, path)`
`GET /api/billing/link` as somebody with a link sees it. What isn't an id of a transaction never reaches the Paddle of the tests. A renewal that failed says whose it is with the first letter of the email, to the owner that it is theirs, and asks Paddle once for thirty seconds. Paid and canceled ones say so. A transaction whose custom data names a victim still shows the account of its customer, one a browser made for no customer of ours isn't opened. The sandbox and production don't mix, payments that are off open nothing, the words of Paddle stay in the log. While Paddle hangs two wait, the third hears 503 at once and somebody who is signed in still buys. One address gets ten looks a minute and all strangers together thirty. After that somebody new still opens a single link, up to thirty times more, and an account with a subscription has looks of its own.

#### `test_payments_of_many(admin, path)`
1500 accounts with use: turning payments off and on answers within seconds, the server answers everybody while the accounts are measured, and what they used until then has no price. Then they are deleted at different moments while the server writes the rules of each of them, and it goes on.

#### `test_payments_on_servers(admin, path)`
Needs ScyllaDB. A node with a game of Solo that is asked for all the time and a game of an account with a card; ScyllaDB is cut off for the main (`proxies["scylla"]`) and for the node (a `FaultProxy` of its own). Payments stop and start while the main can't reach it: the admins hear both, the game never answers 403, use from between has no price and the ten dollars from before are owed. The node is cut off over a switch and tells its use later: it is free, and `waiting` names the node until then. The first region of the game changes: free use costs nothing in a region that counts twice. Use after that is paid.

#### `class UseOfMember`, `test_use_of_members(admin, path)`
Needs ScyllaDB. `UseOfMember` is a server the test plays that writes rows of use for one account itself: signed like a build of now (`signs`) or unsigned like 1.18 (`tells`). It goes back to 1.18 and forward twice, tells the oldest open month, is forgotten and joins again under its name with its old rows still there, and goes back and forward again: every run counts once, and the panel and the limits know of the use before it joined again.

#### `test_use_of_two_rows(admin, path)`
Needs ScyllaDB. A server that ran loops is forgotten, the one that joins under its name only serves reads and goes back to 1.18: the row about loops in ScyllaDB is of the one before and counts once. Runs within the plan are free on both together.

#### `test_use_that_waits_with_scylla(admin, path)`
Needs ScyllaDB. A member joins and tells nothing, like a server nobody gave the address of ScyllaDB: the admins hear since when. Then six hundred dollars of it wait in `usage_apart`, and the member tells the same numbers to ScyllaDB: they are on no bill and in no limit, also after the admin threw them away, and what comes on top counts. Then the member says nothing anymore and the admins hear of it.

#### `test_use_counted_twice(admin, path)`
Needs ScyllaDB. The main starts with a row that 1.19.0 counted twice while gossip hears nothing of the server: nothing changes until its build is known, then what came twice is gone. A server on a build of now that tells less than was seen keeps what was counted.

#### `test_prices(admin, path)`
Another code for Studio and back again, with `PlansPage`. The first start took the codes of the env file with what Paddle takes for them. The way of before (`sell` on `/api/admin/payments`) gets 400 and moves nothing. An archived, a non-renewing and an unknown code give `price_not_sold`, a twin with another amount or a trial `price_not_same`. Then a cheaper Studio (3900): the landing shows it at once, a checkout sells `pri_studio_month_new`, the admin gets a mail. A subscription on the old code that goes `past_due` is still accepted, keeps Studio, and its page shows the 4900 it pays. `finally` saves the first code again, which may come back to its own plan.

### `Ansekai/backend/tests/e2e/clients.py` — test clients: sealed TCP and UDP links, WebSocket client, ML-KEM helper, limit helpers

Not tests. Small clients and helpers that other suites (mostly `connections.py`, also `games`, `players`, `realtime`, `server_code`) import with `from clients import *`. They speak the Self protocol the way an SDK does. The Self protocol packet is: `1` (version byte), 16 bytes session id, 8 bytes big-endian counter (the 25-byte header), then the sealed (encrypted) body. The nonce is 4 zero bytes plus the 8-byte counter, and the header is the authenticated data (AAD). The body is a kind byte, a 4-byte message id and a JSON text. Kinds seen: 1 = request, 2 = response, 3 = push (server to client, message id 0), 4 = probe (the server checks a new address), 5 = probe answer.

#### `aead_for(encryption, key)`
Returns the cipher object for the encryption name a session has: `chacha20_poly1305` gives `ChaCha20Poly1305`; `aes_256_gcm` gives `AESGCM`; `aes_128_gcm` gives `AESGCM` with the first 16 bytes of the key; `aes_256_gcm_siv` and `aes_128_gcm_siv` give `AESGCMSIV`; anything else (ARIA) gives `Aria(key)`.

#### `class Aria`
A stand-in for ARIA-256-GCM because the Python `cryptography` package does not have it. It loads `libcrypto.so.3` with `ctypes` (class attribute `library`) and calls OpenSSL EVP functions. Constructor stores the key, sets the `restype` and `argtypes` for each EVP function it uses, and fetches the `ARIA-256-GCM` cipher. Methods:
- `encrypt(nonce, data, aad)`: init, feed the AAD, encrypt, finish, get the 16-byte tag (control code `0x10`), returns ciphertext + tag.
- `decrypt(nonce, sealed, aad)`: sets the tag from the last 16 bytes (control `0x11`), feeds AAD, decrypts, and `check(status == 1, "aria tag")` fails the run if the tag is wrong. Returns the plain bytes.
Side effects: allocates and frees an OpenSSL cipher context per call. Edge case: needs a system `libcrypto.so.3` with ARIA enabled.

#### `class Link`
Base class of a game client of the Self protocol. Constructor takes the session JSON that `/api/link/session` returned (`sessionId`, `key`, `encryption`) and keeps `id`, `key`, `aead`, `counter` (starts at 0), `message` (message id counter) and `pushes` (a list of pushes received).
- `seal(kind, message_id, text, counter=None)`: increases the counter (or uses the given one, to test replays) and builds header + sealed body.
- `unseal(packet)`: decrypts using the nonce `b"\x01" + 3 zero bytes + counter` (note: the first nonce byte is 1 for packets from the server, 0 for packets from the client), checks the kind is 2, 3 or 4. A probe (kind 4) is answered by sending kind 5 with the same body back (like an SDK) and returns `(0, None)`. A push (kind 3) must have message id 0; its JSON is appended to `pushes` and it returns `(0, None)`. A response returns `(message id, JSON)`.
- `request(method, params, token)`: increases `message` and returns `(id, JSON text)` with `method`, `params` and `token`.
Subclasses must define `send`.

#### `class UdpLink(Link)`
A link over UDP. Constructor opens a UDP socket connected to `127.0.0.1:UDP_PORT` with a 0.25 s timeout. `send` sends a datagram. `receive` reads up to 2048 bytes and unseals. `call(method, params, token)` sends the request up to 40 times (UDP can lose packets); each retry calls `seal`, so each retry is a new packet with a new counter and the same message id. It stops when an answer with that message id arrives, otherwise fails with `check(False, "udp answers")`. `wait_push` polls up to 40 times for a push and returns it.

#### `class TcpLink(Link)`
A link over TCP to `127.0.0.1:TCP_PORT` (timeout 5 s). Packets are framed with a 4-byte big-endian length. `send` writes length + packet; `read(size)` reads exactly `size` bytes (returns `b""` if the connection closed); `receive` reads a frame and unseals; `call` sends one request and receives until the answer id matches (pushes in between are stored); `wait_push` receives until a push exists.

#### `class Socket`
A WebSocket client that masks its frames like a browser. Constructor `Socket(key, port=None, wrap=False, module=None, ticket=None)`: connects to `127.0.0.1:port or PORT`, optionally wraps in TLS with verification off (`wrap=True`), then sends an HTTP upgrade to `/api/socket?ticket=<ticket>` or `/api/socket?key=<key>` (plus `&module=<module>`), reads the response head and stores `status` (int) and `head` (text). Methods:
- `frame(opcode, payload, last=True, masked=True)`: builds a WebSocket frame with the right length encoding (7 bit, 16 bit or 64 bit) and a random mask if masked; `masked=False` lets tests send an illegal unmasked frame.
- `read(size)`: reads exactly `size` bytes from a buffer plus the socket; raises `ConnectionError` on close.
- `read_frame()`: returns `(opcode, payload)`.
- `read_text()`: reads frames until a text frame (opcode 1) and parses JSON; other frames must be ping/pong (9, 10), otherwise `check` fails.
- `call(method, params, token)`: sends `{"id", "method", "params", "token"}` and reads until a message with the same `id`; messages with an `event` key are saved in `events`; returns the `reply`.
- `wait_event()`: pops a saved event or reads one.
- `quiet(seconds=0.2)`: true if nothing arrives in that time (note: `read_frame()[0] is None` is never true when a frame arrives, so it returns True only on timeout; on a frame it returns False). Restores the 5 s timeout.
- `closed()`: true if a close frame (opcode 8) arrives or the connection is closed or times out.

#### `open_link(key, body=None)`
Calls `POST /api/link/session` on the secure base (HTTPS `SECURE_BASE`, TLS port) with the game key in the `X-Ansekai-Key` header (`extra=key`, so `key` is a dict of headers) and an optional body; checks 201 and returns the parsed session JSON. It is the first step before creating a `UdpLink` or `TcpLink`.

#### `class CliKem`
ML-KEM (post-quantum key exchange) with a key size the Python library lacks (ML-KEM-512), so the `openssl` command-line tool holds the private key. Constructor `CliKem(folder, algorithm, public_size)`: runs `openssl genpkey -algorithm <algorithm>` into `<folder>/<algorithm>.pem`, then `openssl pkey -pubout -outform DER`, and keeps the last `public_size` bytes as the raw public key. `decapsulate(ciphertext)` writes it to `<folder>/wrapped`, runs `openssl pkeyutl -decap`, and returns the shared secret from `<folder>/secret`. Side effects: files in the folder and child processes.

#### `kem_link(key, private, public)`
Does the quantum-safe link setup: opens a link with `{"publicKey": <hex>}`, calls `private(ciphertext)` to get the shared secret, then derives the real key with HKDF-SHA256 (length 32, salt = the key from the session, info `b"ansekai link key"`) and returns the session dict with `key` replaced by the derived key. `private` is a function such as `CliKem.decapsulate` or a `cryptography` private key's decapsulate.

#### `set_limits(owner, game_id, **limits)`
Saves rate-limit settings of a game's `auth` module through `POST /api/game/limits`: body `{"gameId", "module": "auth", "limits": {"rules": [], "allow": [], "block": [], ...limits}}`; checks 200.

#### `rule(scope, window, requests, block)`
Returns one limit rule dict: `scope`, `windowSeconds`, `maxRequests`, `blockSeconds`.

#### `udp_from(source, session)`
Makes a `UdpLink` and replaces its socket with one bound to a given local source address (`bind((source, 0))`) before connecting to the server. Used to test links that come from another address (the server sends a probe to check a new address).

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| ctest `e2e` timeout | 900 s | Whole e2e suite must finish within 15 minutes |
| `SLOT` | env `E2E_SLOT`, default 0 | Runs side by side each take one: the ports below move up by 100 per slot, and the databases, the keyspace and the key file end in `_1`, `_2` ... |
| `PORT` / `GOOGLE_PORT` / `TLS_PORT` / `TCP_PORT` / `UDP_PORT` | 4100 / 4101 / 4102 / 4103 / 4104 | Server HTTP, fake Google, HTTPS, TCP link, UDP link (from `harness.py`, numbers of slot 0) |
| `GOSSIP_PORT`, `SMTP_PORT`, `PEER_PORT`, `PADDLE_PORT` | 4105, 4106, 4107, 4108 | Node gossip, fake mail server, peer calls, fake Paddle |
| `ALERTS_PORT` | 4109 | Fake Discord/Telegram |
| `AMAZON_PORT` | 4149 | Fake Amazon SES, in `amazon.py` |
| `DATABASE_PROXY_PORT`, `SCYLLA_PROXY_PORT` | 4117, 4118 | Fault proxies in front of PostgreSQL and ScyllaDB |
| `SCYLLA_PORT` | 9142 (env `E2E_SCYLLA_PORT`) | Dev ScyllaDB container port |
| `E2E_NO_SCYLLA` | env | Without ScyllaDB the servers share usage over the main and keep logs themselves; the tests that need one are left out |
| `SLOWER` | env `E2E_SLOWER`, default 1 | A server built with a sanitizer runs a few times slower, a time it must keep grows by this; `backend-ci.sh` sets 3 for TSan and ASan |
| `E2E_ONLY` | env | Pick a test by name |
| `ANSEKAI_STATUS_MINUTE` | 1 | Status counts every second in tests |
| `ANSEKAI_ADMIN_SECOND_STEP` | false | The test admin signs in without a second step |
| `ANSEKAI_SECRET_KEY_FILE` | temp folder file | Key that locks the secrets in the database in the tests |
| `ANSEKAI_GUEST_SWEEP` | 1 | Idle guests removed at every tick |
| `ANSEKAI_KEEP_DELETED` | 0 | Bytes of deleted files go with the next sweep |
| `ANSEKAI_FILE_CHECK` | 5 | The files are compared with the database every 5 seconds |
| `ANSEKAI_CACHE_MEMORY` | 3 (MB) | Small cache so tests can fill it |
| `ANSEKAI_ALERTS_EVERY` | 2 | Alert loop period in seconds |
| `ANSEKAI_BILLING_USAGE_EVERY` / `CHECK_EVERY` / `WEEK` | 2 / 2 / 3 | Billing loop timings shortened for tests |
| `ANSEKAI_SPEND_CHECK_EVERY` | 1 | Spend watcher period |
| `ANSEKAI_ROLLOUT_CHECK` | 1 | Rollout check period |
| `WEBHOOK_SECRET` | `pdl_ntfset_test_secret` | Paddle webhook secret |
| Mails with a code | 5 per purpose while a code lives (10 min) | The next tickets send no mail and take the code of the newest one |
| Wrong codes | 5 | Then the ticket is dead (410) |
| Avatar limit | under 256 KiB (a 256 KiB body gives 413) | Max picture size |
| Display name | 1 to 80 chars | 81 gives `invalid_name` |
| Password | at least 8 (short fails), at most 128 | 129 fails (the exact minimum is unclear: the test uses `short`) |
| Top-up | 500 to 1,000,000 cents | Else `invalid_amount` |
| Default stops | regions 200, game 50 cents | Minimums are 100 and 50 |
| Charge unsure wait | 11 minutes | After that the server asks Paddle about an unsure charge |
| Webhook age | an hour old is refused | Replay protection |

## Things that bite

- Order dependence: `PLAN` order matters. `test_revenue` reads sums made by `test_billing` and `test_balance`. Steps with `needs="admin"` need `website.test_setup` to run first; `pick` adds it automatically, but running only a middle test by name still runs everything it needs, not everything before it.
- A failed `check` calls `sys.exit(1)` at once, so later tests never run and the `finally` in `main` cleans up. Inside tests that start nodes or change shared state, a `try/finally` restores it (see `test_alerts`, `test_billing_fixes`, `test_trials`, `test_prices`).
- Shared state in the fake Paddle (`paddle` dict) lives for the whole run; tests clear lists such as `paddle["calls"]` themselves before asserting on order.
- `Step.needs` unpacks the saved value with `*`, so a `gives` test must return a tuple or list.
- Time based tests use sleeps and `wait_until` on background loops that were shortened with environment variables. If you change a loop's period in the server, change the matching variable in `billing.environment()` or `alerts.environment()`.
- The time-based check in `test_accounts` (a taken email must take more than half as long as a free one) can be flaky on a very busy machine.
- An address gets at most five mails of one purpose while a code lives (10 minutes); `test_codes` clears `email_codes` with SQL so later tests start clean. A test that asks for more codes for the same address gets tickets without a new mail, and `new_code` then waits in vain.
- The panel secret header: `call()` always adds `PANEL`. A test that uses raw sockets or `urllib` directly (`test_order`, `raw` in `test_profile`, `send_event`) must add the `PANEL` headers itself, otherwise the server answers like to a stranger.
- A migration is append-only in this project: never edit a written one. (Rule from the project, relevant to tests that insert rows with SQL: they rely on column names such as `plugin_usage(game_id, month, runs)`, `overage_weeks`, `plan_history`, `plan_gifts`, `billing_subscriptions`; if a column is renamed these tests fail.)
- `Link.unseal` uses nonce byte `1` for server packets; a different value breaks all link tests.
- `UdpLink.call` retries up to 40 times with 0.25 s timeouts, about 10 s worst case.
- The e2e test needs PostgreSQL trusting the `postgres` user at `localhost`, `openssl`, `dropdb`/`createdb`/`psql` on PATH, and (for the network tests) the ScyllaDB container.
- `auth_test.cpp` `env_file_is_read` writes a file into the current directory of the test; it removes it after load.

## How to change it

1. Add a new C++ unit test: create `Ansekai/backend/tests/my_test.cpp` with its own `main()` and the `ANSEKAI_CHECK` macro (copy it), then add `ansekai_add_test(my_test my_test.cpp)` to `CMakeLists.txt`. Run with `ctest -R my_test`.
2. Add a check to an existing unit test: add a function in the anonymous namespace of `auth_test.cpp` or `billing_test.cpp` and call it from `main()` (a function that is not called in `main` never runs).
3. Add a new e2e test: write `def test_xxx(...)` in the right suite file (for example `e2e/billing.py`), then add `Step(billing, billing.test_xxx)` to `PLAN` in `e2e/__main__.py` at the point where its prerequisites are already true. Add `needs="admin"` if it needs the admin cookie and path (the function then takes `(admin, path)`). Add `named=True` if it takes minutes and should run only on request.
4. Add a new e2e suite file: create `e2e/mysuite.py` with `from harness import *`, import it in `__main__.py`, and add its steps to `PLAN`. If it needs server settings, add a function `environment()` returning a dict and merge it in `main()` next to `billing.environment()`.
5. Add a new fake outside service: write a handler class like `Receiver` (alerts) or `FakePaddle` (billing), a `start_...()` function that starts a daemon thread and returns the server, call it in `main()` and shut it down in the `finally`, and pass its URL to the server through `environment()`.
6. Test a new link encryption: add a case to `aead_for` in `clients.py` that returns an object with `encrypt(nonce, data, aad)` and `decrypt(nonce, sealed, aad)`, matching the name the server puts in `session["encryption"]`.
