# ARCHITECTURE: backend/tests

This file explains how the test folder of the Ansekai backend is built, how its parts talk, and how to change it. Per-function detail lives in the part files of the guide, see the [module index](../../guide/en/backend-tests/README.md). Turkish version: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Short words first. **Ansekai** is the game backend (the server program `ansekai`). **Tsunagi** is its io_uring network engine. **Kura** is the object store. **Kumi** is the visual scripting that becomes Luau. **main** is the first server of a fleet, a **node** is another server that joins it, **home** is the server a game lives on. A **module** is a switchable feature of a game, a **link** is a direct encrypted TCP/UDP connection of a game client (it speaks the **Self packet** format), a **room** is a live match, a **world** is an uploaded physics scene, **sync** is the opt-in object synchronisation.

## 1. The parts and how they talk

```
CTest ---------------------------+       .github/scripts/backend-ci.sh
  |                              |         (modes e2e | tsan | asan | fuzz)
  v                              v                    |
23 unit programs           e2e runner  <--------------+
(http_test, auth_test,     e2e/__main__.py            |
 limits_test, tokens_test,   |                        v
 realtime_test, rooms_test,  |                  fuzz/*_fuzz.cpp (libFuzzer)
 billing_test, link_test,    |                  fuzz/machine.hpp, check.hpp
 shares_test, cache_test,    |
 members_test, code_test,    |
 crashes_test,               |
 game_mail_test,             |
 mail_pictures_test,         |
 docs_search_test,           |
 critical_test, prices_test, |
 plans_test,                 |
 plan_store_test,            |
 office_test,                |
 office_log_test,            |
 thread_pool_test)           |
   |                         +--> harness.py   shared base: ports, call(), check(), SQL, nodes, fake Google, fake SMTP
   v                         +--> clients.py   Link/TcpLink/UdpLink (sealed), Socket (WebSocket), CliKem
 ansekai_core                +--> wire.py      binary room format, QUIC varints
 (the server library)        +--> faultproxy.py  FaultProxy (up | down | hang)
                             +--> mailserver.py  a mail server of a customer with bad habits
                             +--> amazon.py    an Amazon SES of the tests, with its queue
                             +--> 39 suite files  accounts, billing, connections, rooms, sync, network, ...
                             +--> *.mjs        Node scripts that play the Web SDK
                                  (kumi.mjs, load_room.mjs, sdk_cubes, sdk_files, sdk_fps, sdk_room, sdk_sync)
```

- **Unit tests** are plain `main()` programs. They link with `ansekai_core` (see `ansekai_add_test` in `CMakeLists.txt`) and use `ANSEKAI_CHECK`, a macro that prints `file:line: check failed: <text>` and calls `std::abort()` (the same macro is written again at the top of `billing_test.cpp`; each file has its own copy). Reading: [part 1](../../guide/en/backend-tests/part-1.md#ansekaibackendtestscmakeliststxt--registers-the-unit-tests-and-the-e2e-test-with-ctest).
- **The e2e runner** owns the whole life of a run: it picks steps, prepares databases, starts fakes and the server, runs the steps, and cleans up. Reading: [part 1](../../guide/en/backend-tests/part-1.md#ansekaibackendtestse2e__main__py--the-e2e-runner-plan-name-picking-environment-server-start-and-stop).
- **`harness.py`** is the toolbox. Every suite does `from harness import *`. It defines the ports, a hundred per slot (`E2E_SLOT`, 0 by default; the numbers are those of slot 0: `PORT` 4100 main HTTP, `GOOGLE_PORT` 4101, `TLS_PORT` 4102, `TCP_PORT` 4103, `UDP_PORT` 4104, `GOSSIP_PORT` 4105, `SMTP_PORT` 4106, `PEER_PORT` 4107, `PADDLE_PORT` 4108, `DATABASE_PROXY_PORT` 4117, `SCYLLA_PROXY_PORT` 4118), the HTTP caller `call`, `check`, the account helpers (`new_account`, `give_plan`, `create_game`, `game_detail`), the SQL helpers (`sql`, `main_sql`, `node_sql`, `cql`, `scylla_rows`) and the node starters (`start_node`, `stop_node`, `start_node_again`, `forget_member`). Reading: [part 2](../../guide/en/backend-tests/part-2.md#ansekaibackendtestse2eharnesspy--shared-base-for-every-e2e-file).
- **`clients.py`** holds the test clients. They are tools, not tests. Reading: [part 1](../../guide/en/backend-tests/part-1.md#ansekaibackendtestse2eclientspy--test-clients-sealed-tcp-and-udp-links-websocket-client-ml-kem-helper-limit-helpers).
- **Suites** are the files with `test_*` functions. Their order and dependencies are in `PLAN`.
- **Groups** are the tests that work on their own on a new server, in `e2e/groups.py`. CI plays them in three jobs (`PARTS`).
- **Node scripts** (`*.mjs`) are started by a suite as child processes (for example `sdk_room.mjs` by `rooms.py`, `sdk_sync.mjs` by `sync.py`, `sdk_files.mjs` by `storage.py`, `load_room.mjs` by `load.py`, `kumi.mjs` by `kumi.py`). The Python test checks what they print or their exit code.
- **Fuzzers** are separate programs built only with clang and `-DANSEKAI_FUZZ=ON` (`fuzz/CMakeLists.txt`, function `ansekai_add_fuzzer`). They share `FUZZ_CHECK` (`check.hpp`) and, for the code fuzzers, `fuzz::run_loop` (`machine.hpp`). Reading: [part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestsfuzzcmakeliststxt--how-the-fuzzers-are-built).

## 2. Main data flows

### 2.1 One e2e run

```
python3 tests/e2e <ansekai binary> [names...]
   |
   v
pick(names)         names: a suite ("rooms"), a test ("test_webtransport" or "webtransport"); no names = all steps that are not named=True;
   |                the steps that provide what the wanted steps "need" are added first (needs "admin" -> website.test_setup)
   v
main(): dropdb/createdb (PostgreSQL), drop ScyllaDB keyspace ansekai_test (names end in _1, _2 ... for E2E_SLOT)
   |    start threads: FakeGoogle, FakePaddle, alerts Receiver, operations fake, fake itch.io, FakeAmazon, FakeSmtp
   |    FaultProxy 4117 -> PostgreSQL 5432, FaultProxy 4118 -> ScyllaDB
   |    build environment (DATABASE_URL through the proxy, ports, secrets, temp dirs, self-made TLS certificate)
   |    Popen([binary], env=environment); server_environment = copy of it
   v
wait_for_server() -> run(steps): each step = one test_xxx(); running["test"] = name; time it; print one line
   |
   v
finally: stop_nodes(); terminate main (the one in server_process, it may have been restarted); stop fakes; dropdb --force; drop keyspace
```

### 2.2 One typical e2e test

```
test_xxx()
  new_account("a@example.com")        -> POST /api/auth/register, mail code from the fake SMTP, POST .../code -> session cookie
  give_plan(cookie, "live")           -> UPDATE users SET plan=..., account_revision = account_revision + 1   (direct SQL, because payments live on the frontend)
  create_game(cookie, "name")         -> POST /api/games
  game_detail(cookie, id)["apiKey"]   -> the game key
  call(method, path, body, cookie=..., extra={"X-Ansekai-Key": key})  -> (status, headers, text)
  check(condition, "what it proves")  -> on false: "FAILED in <test>: <name>", exit 1
```

`call` always adds the "panel headers" (`X-Ansekai-Frontend` secret and `X-Ansekai-Client: 127.0.0.1`), because the server trusts the visitor address only when the frontend secret is right. `extra` may override them. Timeout is 5 s; a timeout calls `dump_stacks` (gdb stack dump of main) and raises.

### 2.3 A fault test

```
test -> proxies["database"].set("down")  -> FaultProxy closes every open pair, refuses new ones
     -> call(...) -> server answers an error (not a hang, not a crash)    [timed() wraps a hang as an answer]
     -> proxies["database"].set("up")    -> back(cookie) polls /api/games until 200
```

### 2.4 Fuzzing

```
libFuzzer bytes -> LLVMFuzzerTestOneInput(data, size)
   http_request_fuzz -> parse_request + the helpers routes use; websocket_fuzz -> read_frame loop; wire_fuzz -> wire::Reader skip/json;
   world_fuzz -> worlds::parse; picture_fuzz -> clean_png, read_png, write_png and a QR code; luau_fuzz / physics_fuzz -> fuzz::run_loop(source, ticks, seconds) in the real sandbox
   a broken rule -> FUZZ_CHECK -> std::abort() -> libFuzzer saves the input to findings/
```

## 3. State and where it lives

| State | Where | Lifetime |
|---|---|---|
| Test PostgreSQL database `ansekai_test` (+ `ansekai_test_node1..3` for nodes) | PostgreSQL on localhost, user `postgres` | dropped and created at the start, `dropdb --force` at the end |
| ScyllaDB keyspace `ansekai_test` | ScyllaDB container `ansekai-scylla-dev` (env `E2E_SCYLLA_CONTAINER`, port `E2E_SCYLLA_PORT` default 9142) | dropped at start and end; off with `E2E_NO_SCYLLA` |
| `running["test"]`, `server_process`, `server_environment`, `nodes`, `proxies`, `mails`, `heartbeats`, `google_claims`, `google_keys` | module-level dicts and lists in `harness.py` (memory of the Python process) | one run |
| Fake service state (fake Paddle subscriptions, alert `received` messages, kept mails, the mails, tenants and queue of the fake Amazon) | memory of the fake servers (daemon threads) | one run |
| Temp directories (releases, certificate, files, cache, members file, per-node folders) | Python `tempfile` directories kept alive by local variables in `main` | removed when `main` returns |
| Stack dumps | `ansekai-stacks-<pid>.txt` in `E2E_STACKS` or the temp dir | kept after the run |
| Fuzz corpus and findings | `corpus/...` folders and `findings/` (CI) | corpus grows night by night in CI cache |
| Python `__pycache__` | `e2e/__pycache__` | build artefact, not source |

Switches of the runner (environment): `E2E_ONLY` (one test), `E2E_SLOT` (a number for each of several runs side by side, with ports, databases, keyspace and key file of its own), `E2E_NO_SCYLLA`, `E2E_SCYLLA_PORT`, `E2E_SCYLLA_CONTAINER`, `E2E_SCYLLA_LOGIN`, `E2E_STACKS`, `E2E_SLOWER` (a time a server must keep grows by it, 3 under the sanitizers), `ANSEKAI_E2E_CHROMIUM` (a real browser for WebTransport, needs playwright-core in `NODE_PATH`). Optional pieces skip themselves: WebTransport without `aioquic`, native SDK tests without `SDKs/native/build/ansekai_smoke`, the ScyllaDB tests without ScyllaDB.

## 4. Threads and locks

- **The test code is single-threaded.** `run(steps)` runs steps one after another in the main thread of the Python process.
- **Fakes run in daemon threads** (`ThreadingHTTPServer` or `ThreadingTCPServer` with `allow_reuse_address`). Shared lists are guarded: `mails` by `mails_lock` (the fake SMTP appends, tests poll with `mail_to`). The alerts `Receiver` and the fake Paddle keep their lists for the test to poll (`waited`, `wait_until`).
- **`FaultProxy`** has one accept thread and one `pump` thread per connection pair, all under a `lock` that guards `mode` and `connections`. `set("down")` closes both sides of every pair under that lock.
- **Child processes**: the main server, nodes (`start_node`), Node.js scripts, `psql`, `openssl`, `docker exec`. Nodes are tracked in `nodes` so `stop_nodes` can end them in `finally`.
- **Unit tests with threads**: `realtime_test::test_hub_threads` (four threads, 2000 rounds each, on the `Hub`), `thread_pool_test` (`lanes_take_turns`, `lane_limit`, `group_limits`, `lane_threads` use `std::promise`/`std::future` gates), `limits_test::a_flood_keeps_blocks` (a large flood on the `Limiter`). These are what ThreadSanitizer and AddressSanitizer watch.
- **Sanitizer builds** (`tsan`, `asan` modes of `backend-ci.sh`) run the same e2e plan. TSan ignores the Cassandra driver, libuv and libcrypto, whose tables OpenSSL 3 reads without a lock (`tsan.supp`). `backend-ci.sh` sets `E2E_SLOWER=3` for them.

## 5. How it fails and recovers

- **Failure of a check**: exit code 1 at once, message `FAILED in <test>: <name>`. There is no "continue after a failure". The `finally` in `main` still stops nodes and the server and drops the databases.
- **A hung server**: `call` raises after 5 s and `dump_stacks` runs `gdb -p <pid> -batch ... thread apply all bt` once per run, writing the stacks of all threads to a file.
- **Database outages** are simulated, not real (`FaultProxy`). `faults.py` covers PostgreSQL down, ScyllaDB down, a silent player behind a hanging proxy, a node that starts before its database, a descriptor limit (`prlimit`), a full disk (a small disk in a user namespace) and a killed main (`SIGKILL`, then `restart_main`). `test_main_crash` and `test_disk_full` run last in the plan because main becomes another process.
- **Server timeouts in tests**: `faults.environment()` sets `ANSEKAI_DATABASE_TIMEOUT` to 3 seconds so a hang answers fast.
- **Sanitizers**: a sanitizer finding is written to `findings/` and fails the CI job even if the tests passed (`halt_on_error=0` for TSan/UBSan keeps the run going to collect everything).
- **Fuzzers**: libFuzzer saves the input that broke a rule or hit `-timeout=10` or `-rss_limit_mb=4096` into `findings/`; slow units are deleted by the script.

## 6. Security boundaries

The tests are the place where the boundaries of the product are checked, not a boundary themselves. What the tests trust and what they check:

- **Trusted by the tests**: the local machine, PostgreSQL user `postgres` without a password (`ADMIN` args), a self-made one-day TLS certificate (`tls_context` has verification off), `ANSEKAI_INSECURE_NETWORK=true` (every test server speaks plain HTTP between members), the fake frontend secret `test-frontend-secret`.
- **Checked by the tests** (examples; the full list is in the catalog below): password hashing and salts (`auth_test`), token forgery and `alg:none` tricks (`tokens_test`), SQL injection (`accounts.test_sql_injection`), CORS, email-code brute force and spam limits (`test_codes`, `security.py`), replay, forgery and amplification on UDP links (`connections.test_links`, `test_link_new_address`), per-module rate limits and IP allow/block lists (`limits_test`, `connections.test_limits`), second factor, slow and silent clients, connections of one address and strangers on the port of members (`security.py`), what a session of the link may keep (`link_test`), the time and the code of one game on a shared server (`shares_test`, `rooms.test_room_fairness`), runs that wait for each other (`server_code.check_waits`), webhook signatures and money attacks (`billing.test_payment_attacks`), hostile Luau code and hostile arguments (`server_code.py`, `luau_fuzz`, `physics_fuzz`), forged peer and gossip calls (`network.py`), names and limits of the addresses of ours (`ready_mail.py`, `game_mail_test`), cheating in synced objects (`sync.py`), hostile world files (`world_fuzz`, `worlds.py`), hostile pictures of mails (`picture_fuzz`, `mail_pictures_test`), hostile HTTP and WebSocket bytes (`http_request_fuzz`, `websocket_fuzz`, `e2e/fuzz.py`).
- **Test-only shortcuts that are not product behavior**: `give_plan` writes the plan straight into PostgreSQL; fake Google accepts only `code=good` and `client_secret=test-secret`; `FakeSmtp` keeps every mail; `calm()` in `ready_mail.py` ends the rests of addresses with SQL.

## 7. Performance limits

- CTest runs the `e2e` test with `TIMEOUT 900` seconds (set in `CMakeLists.txt`).
- `named=True` steps are long or heavy and run only on request: `fuzz` (`test_network_fuzz`), `soak` (hours of mixed traffic with leak watching), `load` (`test_room_load`, bots in `load_room.mjs` join in batches of 40), `latency` (`test_remote_latency`, uses `tc netem` on loopback ports), `stress` (`test_http_stress`, 64 clients on kept connections).
- CI (`backend.yml`): the e2e job (timeout 120 minutes) runs on a push to `main` that touches `backend/**` or `frontend/**` and on the nightly cron `23 2 * * *`; the fuzz job (timeout 90 minutes) runs on the nightly cron and by hand; the sanitizer jobs (TSan and ASan+UBSan, timeout 180 minutes each) run on the weekly cron `41 3 * * 0` and by hand.
- Fuzzers run `FUZZ_SECONDS` (default 300) each with `-timeout=10 -rss_limit_mb=4096 -max_len=2048`.
- Cache memory is set to 3 MB (`ANSEKAI_CACHE_MEMORY=3`) and status and guest sweeps to 1 minute (`ANSEKAI_STATUS_MINUTE=1`, `ANSEKAI_GUEST_SWEEP=1`) so tests can fill and see things fast. Bytes of deleted files go with the next sweep (`ANSEKAI_KEEP_DELETED=0`) and the files are compared with the database every 5 seconds (`ANSEKAI_FILE_CHECK=5`).

## 8. How the tests themselves are tested

(unclear: there are no tests of the tests.) What protects them: the runner fails loudly on the first false check; `named=True` keeps heavy tests out of the default run; the CI jobs run the whole plan on a clean Debian 13 container every night; the sanitizer jobs add race and memory checks on top of the same plan. Test files by kind:

- C++ unit tests: `auth_test.cpp`, `billing_test.cpp`, `cache_test.cpp`, `code_test.cpp`, `critical_test.cpp`, `crashes_test.cpp` (not with a sanitizer), `docs_search_test.cpp`, `game_mail_test.cpp`, `http_test.cpp`, `limits_test.cpp`, `link_test.cpp`, `mail_pictures_test.cpp`, `members_test.cpp`, `office_log_test.cpp` (needs a database, `e2e/office_log.py` runs it), `office_test.cpp`, `plan_store_test.cpp` (needs a database, `e2e/plans.py` runs it), `plans_test.cpp`, `prices_test.cpp`, `realtime_test.cpp`, `rooms_test.cpp`, `shares_test.cpp`, `thread_pool_test.cpp`, `tokens_test.cpp`.
- Python e2e: `accounts`, `admin_gate`, `alerts`, `billing`, `connections`, `content`, `faults`, `fuzz`, `game_mail`, `games`, `jams`, `kumi`, `latency`, `load`, `members`, `metrics`, `native`, `network`, `new_games`, `oauth`, `office`, `office_log`, `operations`, `plans`, `players`, `ready_mail`, `realtime`, `rooms`, `security`, `server_code`, `shares`, `soak`, `storage`, `stress`, `sync`, `usage`, `way_back`, `website`, `worlds` (all `.py` in `e2e/`).
- Node scripts: `kumi.mjs`, `load_room.mjs`, `sdk_cubes.mjs`, `sdk_files.mjs`, `sdk_fps.mjs`, `sdk_room.mjs`, `sdk_sync.mjs`.
- Fuzzers: `http_request_fuzz`, `websocket_fuzz`, `wire_fuzz`, `physics_fuzz`, `luau_fuzz`, `world_fuzz`, `picture_fuzz`, with seeds in `fuzz/seeds/` and dictionaries `luau.dict` and `world.dict`.

## 9. How to add or change things

**Add a C++ unit test.** (1) Put a `static void my_check()` in the right `*_test.cpp` (or a new file) and call it from `main()`. (2) Use `ANSEKAI_CHECK(...)`. (3) For a new file add `ansekai_add_test(my_test my_test.cpp)` to `CMakeLists.txt`. (4) Build and run `ctest -R my_test`. Remember: no server, no database; link only against `ansekai_core`.

**Add an e2e test to an existing suite.** (1) Write `def test_my_thing():` in the suite file. Use `new_account`, `give_plan`, `create_game`, `game_detail`, `call`, `check("...")`. Give every `check` a name that says what it proves, because that name is printed on failure. (2) Register it in `PLAN` in `e2e/__main__.py` as `Step(suite, suite.test_my_thing)`. Add `needs="admin"` if it needs the admin cookie and hidden path (`test_setup` gives them). Put it before the network tests (the network setup changes what every request sees). (3) Heavy or slow? Add `named=True`. (4) Put it into a group of `e2e/groups.py`, beside the tests it builds on: GitHub plays the groups in jobs beside each other, and every run stops at once when a test is in none. (5) Run only it: `python3 tests/e2e build/ansekai my_thing`, then its group: `python3 tests/e2e build/ansekai group:money`.

**Add a new suite file.** Create `e2e/my_suite.py` with `from harness import *` (and `clients`/`wire` if needed), `import my_suite` in `__main__.py`, add `Step`s. If it needs a fake outside service, copy the pattern of `alerts.py` (`start_receiver`, `environment`) or `billing.py` (`start_paddle`, `environment`): the fake starts a daemon `ThreadingHTTPServer`, `environment()` returns extra server env pointing to it, and `main()` merges it.

**Add a fault.** Use `proxies["database"]` or `proxies["scylla"]` and call `.set("down" | "hang" | "up")`; wrap calls that may hang in `timed(...)`; always set the mode back to `up` and use `back(cookie)` to wait for recovery. Put it before `test_disk_full` and `test_main_crash`.

**Add a node test.** `start_node(index, **env)` returns `(process, url)`; always `stop_node(process)` (or rely on `stop_nodes()` in `finally`). Use `forget_member` when a node name must be reused.

**Add a Node script.** Place `sdk_x.mjs` next to the others, run it from the Python test with `subprocess`, print JSON, and check the output in Python.

**Add a fuzzer.** Create `fuzz/my_fuzz.cpp` with `LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)`, include `check.hpp` and use `FUZZ_CHECK`; add `ansekai_add_fuzzer(my_fuzz)` in `fuzz/CMakeLists.txt`; add its name to the `cmake --build ... --target` list and to the `for fuzzer` loop in `backend-ci.sh` (fuzz mode). Add seeds under `fuzz/seeds/` and a `.dict` if the input has keywords.

**Add a suppression.** Only for third-party code, with a comment saying why: `lsan.supp` (`leak:`), `tsan.supp` (`called_from_lib:`), `ubsan.supp` (`float-cast-overflow:` etc.). The one exception is `ubsan-no-descriptors.supp`, only for the server of `test_file_limit`: with every descriptor in use UBSan can't check a type and reports every one as wrong.

**Change a port or a constant.** Ports live in `harness.py`; the runner and `start_node` read them. Change them in one place and grep the other suites for literal numbers (for example `latency.py` uses `tc netem` on the ports of nodes). A port of a suite is written as `PORT + n`, so that `E2E_SLOT` moves it too.

## 10. Open points

- CI doesn't run the C++ unit tests by themselves: `backend-ci.sh` builds the server with `office_log_test` and `plan_store_test`, which the end to end tests run, and has no `ctest` call. Run the others before a push.
- (unclear: which of the star-imported names in each suite file are unused; the part files note this for `accounts.py`.)

## Test catalog

One line per test function: what it proves. Order follows the files. A longer description of each is in the linked part. (This is the short form; each line is the opening of the explanation in the part file.)

### `auth_test.cpp`

- `passwords_verify`: Proves that `hash_password("correct horse")` gives a string starting with `argon2id$` (the hash format is `argon2id$` followed by parameters, salt and hash), that the plain password does not appear inside the hash, that the right password verifies, and that a one-letter-different password and the ...
- `same_password_gets_a_new_salt`: Hashing the same password twice must give two different strings. That proves a random salt is used each time (so two users with the same password do not have the same stored hash).
- `broken_hashes_do_not_verify`: `verify_password` must return false, not crash, for garbage stored hashes: an empty string, another algorithm name (`bcrypt$...`), too few fields (`argon2id$1`), and a right-looking string whose salt/hash are not valid hex (`zz`).
- `tokens_are_unique_hex`: `random_token(32)` returns 32 random bytes as hex, so 64 characters; two calls differ.
- `emails_are_normalized`: `normalize_email` lowercases a good address (`Admin@Example.COM` becomes `admin@example.com`) and returns an empty string for bad ones: empty, no `@`, nothing before `@`, no dot in the domain (`a@b`), a dot at the end (`a@b.`), a space inside, and a carriage return/newline inside (that last one ...
- `cookies_and_queries_are_read`: Builds a `Request` by hand: a `Cookie` header `theme=dark; ansekai_session=abc; other=1` and a query string `code=4%2F0A%20b&state=xyz&empty=`.
- `env_file_is_read`: Writes a temporary file `ansekai_env_test` with a comment, a plain `KEY=value`, a padded and quoted `KEY = "two words"`, a line with no `=` ("broken line"), and a key that is also set in the process.

[part 1](../../guide/en/backend-tests/part-1.md#ansekaibackendtestsauth_testcpp--unit-tests-for-passwords-tokens-emails-cookies-and-the-env-file)

### `billing_test.cpp`

- `owed_months`: Arguments of `owed_for_month` are used cents, included (credit) cents, limit cents, already charged cents.
- `plans_of_months`: `plan_of_month(plans the account had in the month, plan now)` picks the plan whose credit counts.
- `plans_with_the_same_credit`: of two with the same credit the one with more runs counts, then the dearer one, whatever order they come in, and a deleted plan still counts.
- `ranges`: `month_range("2026-12")` gives the pair `("2026-12-01T00:00:00Z", "2027-01-01T00:00:00Z")`: December rolls over into the next year.
- `balances`: `pay_oldest_first(owed map, balance)` spends a prepaid balance on the oldest month first.
- `moves`, `moves_from_the_release_before`, `moves_with_another_moment`, `names`, `old_copies`, `rollbacks`, `first_days`: `billing::steps` over the rows of a small network (`Bill`, whose `round_before` counts like 1.25). Whatever happens to the servers, a month is on the bill once, and what was free stays free.
- `brakes`: `usage::brake::look`, how much use a server may tell of an account in a time.
- `outcomes`: `charge_outcome(http status)` returns `Outcome::Charged` for 200 and 201, `Outcome::Unknown` for 0 (no answer), 408 (time out) and 502 (Paddle failure) because Paddle may already have charged and it has no idempotency keys, so the charge is not sent again blindly; and `Outcome::Refused` for 400 and ...

[part 1](../../guide/en/backend-tests/part-1.md#ansekaibackendtestsbilling_testcpp--unit-tests-for-the-money-rules-of-billing)

### `e2e/accounts.py`

- `test_mails`: Proves the account mails. Signs up `mail.owner@example.com` (the `sign_up` helper completes the email-code step) and checks: a `welcome` mail with subject `Welcome to Ansekai`, sent From `Ansekai <no-reply@ansekai.test>` with Reply-To `support@ansekai.test` (the config addresses), both a text part ...
- `test_accounts`: The basic account rules. Registers `Player@Example.com` and checks 201, email normalized to lower case, cookie has `HttpOnly` and `SameSite=Lax`, `/api/auth/me` works with the cookie (200), fails without (401) and with a fake token (401).
- `test_codes`: The email code step. Inner helper `first(path, body, kind)`: counts mails of that kind, posts, expects 202 and no `Set-Cookie`, returns the ticket and the new code from the mail.
- `test_access_ends`: A new password and a new e-mail end everything that opened the account before: codes that wait, a sign in on its way, other sessions. A deploy key goes on.
- `test_cors`: CORS means browser rules for calls from other sites. Game player endpoints must be open to browser games, the panel endpoints must not.
- `test_sql_injection`: Sends a login with an email containing `' OR 1=1; DROP TABLE users; --` and expects 401 (not 200, not a crash), and `/api/auth/me` still answers 401 (so the server and tables are still alive).
- `test_google`: Sign-in with Google, using the fake Google server of the harness (`google_claims` is the dict of claims that fake server puts in its id token; `CLIENT_ID` is the test client id).
- `test_order`: HTTP pipelining: one TCP connection sends four requests at once (a login POST, a `GET /api/hello`, another login POST, and a `GET /api/hello` with `Connection: close`) with the panel headers.
- `test_profile`: Name and avatar of an account, each only for its own owner. Uses two accounts (`owner`, `stranger`).

[part 1](../../guide/en/backend-tests/part-1.md#ansekaibackendtestse2eaccountspy--e2e-tests-of-panel-accounts-sign-up-mails-codes-cors-sql-injection-google-ordering-profile)

### `e2e/alerts.py`

- `test_alerts`: Takes the admin cookie and the hidden admin path (`path`) from `website.test_setup`; admin requests need header `X-Ansekai-Admin: <path>`.
- `test_database_alert`: A node whose PostgreSQL goes away or hangs tells the main so, the admins hear it and hear when it is over.
- `test_watchdog`: systemd gives a Unix datagram socket (`NOTIFY_SOCKET`) and a time (`WATCHDOG_USEC`) to a service; the service must send `WATCHDOG=1` to it regularly, otherwise systemd restarts it.
- `test_telegram`: Linking a developer's Telegram to their account. Creates account `telegram.developer@example.com`, sets the bot token and chat through the admin API.

[part 1](../../guide/en/backend-tests/part-1.md#ansekaibackendtestse2ealertspy--e2e-tests-of-apihealth-alert-channels-discord-telegram-email-the-node-watchdog-and-telegram-linking)

### `e2e/billing.py`

- `test_billing`: The big one. Uses `billing(path, body, cookie)` (an inner helper for `/api/billing...`).
- `test_plan_ends`: What happens when a paid plan ends (needs admin). Inner helpers: `me`, `subscribe(email, sub_id)` (makes an account, checkout, subscription, and 3 games), `locked_ids`.
- `test_balance`: Prepaid balance ("top-up"). Defaults: `cents` 0, `stopRegionsCents` 200, `stopGameCents` 50, `amounts` `[1000, 2500, 5000]`.
- `test_solo_balance`: A free `solo` account that tops up. Stops: `regionsCents` below 100 or `gameCents` below 50 gives `invalid_amount`; regions below game gives `regions_below_game`; (300, 100) is saved.
- `test_gifted_balance`: A plan that was given has no card behind it: use above it comes from the balance, like on Solo, and its credit counts until the end of the month it ends in.
- `test_balance_after_subscription`: A subscription ends within the month: the balance pays from there on, the credit of the month stays, and a gift on top changes nothing about who pays.
- `test_revenue`: The admin revenue page. `GET /api/admin/revenue` without the admin header is 404; with it, environment `sandbox`.
- `test_payment_attacks`: Hostile requests on money. Inner `billing(cookie, route, body, extra, content_type)`.
- `test_billing_fixes`: Regression tests for fixed money bugs. Inner helpers: `billing(cookie, ...)`, `subscribe(cookie, sub_id, plan, status, price)`, `runs(game, count, months_back)` (SQL insert/add to `plugin_usage` for this or an earlier month), `charges(user_id)` (count of `overage_charges` whose `transaction_id` ...
- `test_overage_escapes`: What was used above the plan is paid, and only a checkout of this server gives a plan: a limit that goes down, a card that refuses, `/retry`, a payment the bank took back, the last day, checkouts from elsewhere, the limit of calls.
- `test_payment_orders`: Events and clicks in any order: a refund before its payment, the end of a subscription and a gift at the same moment, two subscriptions of one account, a trial that is canceled.
- `test_payments_switched`: Payments go off and on, three times in a moment too: use from while they were off has no price, what was owed before is owed exactly once, and no balance is given meanwhile.
- `test_paddle_hangs`: A Paddle that takes calls and says nothing: prices answer without it, three top-ups wait, the others hear `paddle_busy`, and everybody else is served.
- `test_payments_on_servers`: Payments stop and start while the main or a node can't reach ScyllaDB: the game never answers 403, use from between has no price, and `waiting` names a server until it told its part. Needs ScyllaDB.
- `test_use_of_members`: A server that goes back to an older build, forward again, and joins again under its name: every run counts once. Needs ScyllaDB.
- `test_use_of_two_rows`: Two servers of one name after each other: the row about loops is of the first one and counts once, the runs of the plan are free on both together. Needs ScyllaDB.
- `test_use_that_waits_with_scylla`: A ScyllaDB came while use of a server waited for the admin: it is on no bill and in no limit there either, and a server that stops telling is missed. Needs ScyllaDB.
- `test_use_counted_twice`: What 1.19.0 counted twice goes once the build of its server is known, a server that only tells less than before keeps what was counted. Needs ScyllaDB.
- `test_payment_links`: What the page of a payment link of Paddle learns: whose it is without the name, nothing of other sellers and environments, and strangers who try links cost neither Paddle nor those who buy, nor keep anybody from a single link.
- `test_payments_of_many`: 1500 accounts: a switch of payments answers within seconds, nobody waits while they are measured, and they may be deleted in the middle of it.
- `test_trials`: The admin turns the trial of a plan off and on: the prices, a checkout and a trial that begins anyway follow, one that runs already stays.
- `test_prices`: Another code for Studio and back again: what the site shows, what a checkout sells, and a subscription that keeps its price.

[part 1](../../guide/en/backend-tests/part-1.md#ansekaibackendtestse2ebillingpy--e2e-tests-of-plans-paid-through-a-fake-paddle-checkout-webhook-cancel-overage-charges-balance-trials-prices)

### `e2e/connections.py`

- `test_tls`: Proves HTTPS works on `TLS_PORT`, a blocking route (sign up) and a session work over HTTPS, `openssl s_client -groups X25519MLKEM768` agrees on the hybrid post-quantum group, and plain text HTTP sent to the TLS port gets no "Hello".
- `test_links`: The big link test. Proves in order: Every game can open a link over HTTPS (201); over plain HTTP with a UDP module the answer is 403 `tls_required` ("keys never leave without TLS"); no key gives 401.
- `test_link_new_address`: Proves the anti-amplification rule for UDP. If a packet of a real session arrives from a new address, that address gets at most 3 times the bytes of the packet and one probe (kind 4, 16 bytes).
- `test_limits`: Per-module limits. Proves validation (unknown scope, empty window, bad address, more than 10 rules, non-object give 400; stranger gets 404; no session gets 401); a rule `N requests per window` blocks with 429 `rate_limited` and `Retry-After`; the block covers the module on all routes, not other ...
- `test_exclusive_connections`: Proves SDK switches and the `exclusive` switch. Covers: new game has SDKs `web, godot, unity, unity-webgl`; only known SDK names are accepted; the header `X-Ansekai-SDK` of a turned-off SDK gets 403 `sdk_off` (any case of the name; native SDK and browsers go on); each of Unity and Unity WebGL has ...

[part 2](../../guide/en/backend-tests/part-2.md#ansekaibackendtestse2econnectionspy--tls-tcpudp-links-limits-exclusive-connections)

### `e2e/content.py`

- `test_content`: Inner helpers: `save(body, cookie)` posts `/api/game/content/save`; `post(route, body, cookie)` posts other content routes; `fetch(language, etag, game_key)` reads the public route with the game key and `If-None-Match`.
- `test_content_module`: Proves content is "a module like the others": defaults (mode http, sdkAccess true, empty limits); only HTTP is allowed (websocket, webtransport, tcp, udp give 400, and `/api/link/session` for it gives 400); a rule stops a flood with 429; block and allow lists give 403 `ip_blocked`; with `sdkAccess` ...
- `test_content_storage`: Proves content counts against cloud saves storage. The draft and each kept version bundle count in `game_storage.content_bytes` and `users.storage_bytes`; deleting a text frees its bytes; the usage route shows `storage.content`; when the account is full (set by SQL to 1 GB) a growing draft gets 403 ...

[part 2](../../guide/en/backend-tests/part-2.md#ansekaibackendtestse2econtentpy--localization-texts-and-remote-config)

### `e2e/faults.py`

- `test_database_outage`: PostgreSQL goes `down`: the panel and a player sign up get 503 `database_unavailable` in under 2 s; `/api/health` gives 503 listing `database` in `failing`; admins hear "Problem: PostgreSQL doesn't answer" on Discord; the server lives.
- `test_slow_statement`: A statement that waits too long for a table ends with 503 `database_unavailable`, everyone else goes on meanwhile.
- `test_ended_connections`: PostgreSQL ends the idle connections, the next requests are served as if nothing happened.
- `test_refused_upload`: The database goes away at the end of an upload: no file, and its bytes go with the next sweeps.
- `test_scylla_outage`: Skipped (prints a line) without ScyllaDB. For `down` and `hang`: players still register in under 2 s (they never wait for usage and logs), admins hear the problem, health lists `scylla`, panel still works, then "Resolved" arrives.
- `test_main_crash`: SIGKILL main during a room, restart it with `server_environment`; admins hear "started again after it stopped without a shutdown"; the room of the dead process is closed in SQL (`rooms.open = f`) and joining it gives 404 `room_not_found`; saves equal what the database had; the player joins a new ...
- `test_silent_player`: A player behind a `FaultProxy` that goes `hang` (like a phone losing signal). The player answers `room.ping` with `pong` in a thread; after hang the room frees the seat within 20 s (players goes 2 to 1), the other player plays on (20 more ticks within 5 s), the silent one can join again.
- `test_main_restart_keeps_regions`: The main starts again while it remembers a server of a region as `suspect`: no incident opens for the region, and a room opens there at once.
- `test_start_waits_for_database`: Starts a node whose database proxy is `down`: after 3 s it is still alive (it waits); when `up` it starts.
- `test_migrations_wait`: `ansekai --migrate` on a database of its own: a file waits for its table and holds up nobody else, gives up in time, and runs once when two start at the same moment.
- `test_file_limit`: Starts node 1, lowers its descriptor limit with `prlimit` to current+40, opens up to 300 connections, then proves the server stays alive, uses under 1 s CPU in 3 s (does not spin), and answers `/api/site` again after the flood closes. Its node runs without the vptr check of UBSan (`ubsan-no-descriptors.supp`), which needs a descriptor for its pipe.
- `test_disk_full`: Needs user namespaces: skipped when `unshare -Urm ... mount tmpfs` fails. Restarts main on a 4 MB tmpfs for storage and cache, uploads 512 KiB then 64 KiB files until refused.

[part 2](../../guide/en/backend-tests/part-2.md#ansekaibackendtestse2efaultspy--the-databases-disk-descriptors-and-processes-fail-while-the-server-runs)

### `e2e/fuzz.py`

- `test_network_fuzz`: Creates the output folder, runs the fuzzer, prints counts and statuses, then checks the server never stopped answering and no route answered 500.

[part 2](../../guide/en/backend-tests/part-2.md#ansekaibackendtestse2efuzzpy--random-hostile-requests)

### `e2e/game_mail.py`

- `test_game_mail_accounts`: What may be typed for a mail account, who may see it and how many a plan has. The password is locked in the database, another server asks for it again, and no connection is made for any of this.
- `test_game_mail_sending`: A test goes out over TLS and with the login, and each refusal is told as what it is. A name that leads into this machine opens no connection, and a server that says nothing holds nobody else back.
- `test_game_mail_logins`: Five refused logins of a customer in an hour. A changed row or a lost key opens no password, a deleted game forgets its logins.
- `test_game_mail_reset`: A forgotten password with a code: the same answer for every address, five tries, a code works once, every session closes.
- `test_game_mail_addresses`: A player proves the address and moves to another one, a proven mailbox has to agree.
- `test_game_mail_templates`: Templates, pictures, the preview and `ansekai.mail.send` with each reason why a mail doesn't go out.
- `test_game_mail_languages`: One design in many languages, the language code asks for, and what happens when a template lacks it.
- `test_game_mail_code_looks`: The mails with codes in a design of the game: the words stay and can be read, and the picture of another game is none.
- `test_game_mail_pictures`: QR codes with a logo and one for each player, cut pictures, pictures from an address and fonts, and no value that leads elsewhere.
- `test_game_mail_choices`: The page below a mail: opening it changes nothing, made up links open nothing, a no holds for a new name and a new address.
- `test_game_mail_sdks`: The same calls through the Web SDK in Node and the native SDK through its C functions.
- `test_game_mail_takeover`: An account somebody else had goes back to its owner, and nobody walks around the ten mails a day of a mailbox.
- `test_game_mail_nodes`: A game on another server sends its own mails, its owner hears of changes over the main, and a room elsewhere asks the home.
- `test_game_mail_unlimited`: A server without limits has a hundred addresses and no pace of Solo.
- `test_game_mail_stop`: The main stops in the middle of its mails and each arrives once.
- `test_game_mail_lanes`: What one customer has, does or suffers keeps nobody else's mails back.
- `test_game_mail_removed`: An address is taken out while its mails are on their way.
- `test_game_mail_names`: Two templates that are both there are two things, whatever they were called before.

[part 2](../../guide/en/backend-tests/part-2.md#ansekaibackendtestse2egame_mailpy-mails-of-games-to-their-players)

### `e2e/games.py`

- `test_games`: Proves: games routes need a session; accounts start on `solo` with game limit 1; name validation (empty, over 60 chars, control chars, non-JSON content type all 400); create trims the name; solo limit gives 403 `game_limit`; unknown plan 400; plan change from another site type 400; a paid plan ...
- `test_game_limit_race`: Eight threads create a game at once on a solo account: exactly one gets 201 and seven get 403, and only one game exists.
- `test_modules`: Proves game detail and module settings: auth needed; someone else's game 404; bad id 404; defaults (reliable, http, chacha20_poly1305, methods off, 32-char key); stranger can't change; invalid deliveries (`smoke`; `unreliable` and `sequenced` are refused for auth because auth can't be lost or ...
- `test_players`: Proves: method off gives 403; key required (none or wrong gives 401); non-JSON 400; bad email or short password 400; register lowercases the email and never returns the hash; `/api/players/me` needs a player token (panel cookie is no token); duplicate email 409 `email_taken`; wrong password and ...
- `test_sdk_access`: Proves `sdkAccess` on a module: default true; must be a boolean; when false, login, register, `me` give 403 `sdk_disabled`, no link keys, but the panel still reads players; the same on UDP; sessions survive a closed module.

[part 2](../../guide/en/backend-tests/part-2.md#ansekaibackendtestse2egamespy--games-modules-players-sdk-access)

### `e2e/kumi.mjs`

- Node script (no test function; the whole script is one check, started by a Python suite): Node bridge to the panel's Kumi compiler. [part 2](../../guide/en/backend-tests/part-2.md#ansekaibackendtestse2ekumimjs--node-bridge-to-the-panels-kumi-compiler)

### `e2e/jams.py`

- `test_jams`: Proves the game jams: the admin makes them, the code as the only way in, the one game more they give, and their end.
- `test_jam_places`: Several jams at once, the owner picks which game is for which one, and the plan never holds a game too many.
- `test_jam_sign_up`: Who signs up with the code of a jam is in it at once, with pre-registration on and off, and never more accounts than places.
- `test_jam_gifts`: Plans and balance for the people of a jam, once each whatever happens in between, and no revenue.
- `test_jam_nodes`: The limits reach a game on another server and end there.

[part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestse2ejamspy--game-jams)

### `e2e/office_log.py`

- `test_came_from`: Where an account came from: the label of a link with a password, over Google and with pre-registration, and that nobody writes anything else into it or reads it.
- `test_log_steps`: Runs `office_log_test`: the list of the tables, every step of the log of changes, every accident, then writers, cuts and stops beside each other.
- `test_undo`: A wrong `DELETE` and a wrong `UPDATE` on the living main are taken back row by row, and nothing else is touched.
- `test_undo_shown`: A wrong `UPDATE` of 130 accounts, with a plan, a limit and a ban of the same minute among them: those are on the screen, also a plan somebody bought while a mistake changed the plans. A plan for everybody that is taken back leaves the history of plans as well.
- `test_undo_harm`: What must not come back, and who must not bring anything back.
- `test_slow_log`: A step of the log takes longer than any request may: nobody else notices.
- `test_log_server`: The server around the log: a backup, a kill, a migration, an older release, a line that can't be written and isn't compared, no room, no log, a node.
- `test_log_of_the_run`: Everything the run did stands in the log of its main, and nothing was missing at any time.

[part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestse2eoffice_logpy--the-log-of-changes-and-the-label-of-a-link)

### `e2e/plans.py`

- `test_plan_store`: Every change of the plan table with every word it refuses with, and changes at the same moment.
- `test_plan_page`: Every route of the page Plans, each word it refuses with, a change on an older state, six at once.
- `test_plan_prices`: Codes of Paddle: which are taken, whose they are, which are asked, and an environment without keys.
- `test_plan_checkouts`: Who stands in a checkout or pays already while plans are stopped and prices change, also when nothing is sold any more.
- `test_plan_import`: The prices of the env file go into the database once, whatever a server had until then.
- `test_plan_gate`: With the second step on: the words of each critical change, and a state that moves while the mail is on its way.
- `test_plans`: The limits of a plan the admin made hold on the main, and an account gets no plan for free.
- `test_plans_nodes`: They hold on a server of the network too, and so does everyone unlimited.
- `test_plans_older_node`: A node of an older release gets the largest plan it knows and loses nothing.

[part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestse2eplanspy--plans-of-the-admin)

### `e2e/kumi.py`

- `test_kumi`: Inner helpers `panel`, `detail`, `rpc`. Proves: the docs have a `kumi` page and the `luau` page points at it; `SUM` compiles without problems; a plugin created from a graph keeps graph and source as saved; publish makes handler `sum`; the version has `kumi: True`; `sum(4)` returns 10 and `sum(500)` ...

[part 2](../../guide/en/backend-tests/part-2.md#ansekaibackendtestse2ekumipy--kumi-graphs-saved-published-and-run)

### `e2e/latency.py`

- `test_remote_latency`: Proves: a room on a node with a slow link to its home keeps its tick rate, no tick waits for a round trip, a change on the home reaches the node copy by push within a second, and no player step is lost or counted twice.
- `test_remote_shutdown`: Proves: a node that stops cleanly sends its last changes and gives its leased player data back to the home before it exits.
- `test_remote_crash`: Proves: when a node dies (SIGKILL) while holding player data, a write on the home does not wait long (under 4 s), takes the data back, stores the write, and the player can continue in a room on the home.
- `test_remote_hang`: Proves: a node that stops answering (SIGSTOP, like a broken network) cannot overwrite the home's newer write when it wakes up.
- `test_remote_move`: Proves: a player who plays in Europe, then in Asia, loses no steps; data moves node to node through the home.
- `test_home_away`: Proves: the home of a game dies and stays away for longer than a lease lives; its room on a node plays on, stays open, and everything it counted arrives when the home is back.
- `test_node_comes_back`: Proves: a node that died and is back at once holds the same lease, and its first changes count like any others; one player is one player in whatever letters the code writes its id.
- `test_remote_gift`: Proves: code of the home that writes one player and then another one who plays on a node goes through each time, and neither the gift nor a step of the room is lost.
- `test_remote_open`: Proves: a room that code opens inside of its transaction, here or on a node, starts once that is saved, finds what the code wrote before, takes the players the code adds and stays open; there is none when the code fails or closes it again; one that ends at once or can't start has a closed record and a line in the logs.
- `test_remote_flood`: Proves: while a room writes to the cache as fast as it can, a room of another game on the same node and one of the same game get the answers of the home; while the home is quiet the memory of the node grows by less than 150 MB, and the rooms go on after it.
- `test_blocked_call`: Proves: a call that can't wait in the background ends after ten seconds while the home is quiet.
- `test_older_node`: Runs with `E2E_OLDER_NODE`, a real server of an older release. Proves: no write of its rooms is lost beside the main of now, over TCP, QUIC and HTTP.

[part 3](../../guide/en/backend-tests/part-3.md#ansekaibackendtestse2elatencypy--rooms-on-far-nodes-with-a-slow-network-and-node-failures)

### `e2e/load.py`

- `test_room_load`: Proves: players can join at each stage (the only hard check is `joined > 0` for every row); the rest is a report.

[part 3](../../guide/en/backend-tests/part-3.md#ansekaibackendtestse2eloadpy--room-load-test-driver)

### `e2e/load_room.mjs`

- Node script (no test function; the whole script is one check, started by a Python suite): one bot process for `load.py`. [part 3](../../guide/en/backend-tests/part-3.md#ansekaibackendtestse2eload_roommjs--one-bot-process-for-loadpy)

### `e2e/metrics.py`

- `test_metrics`: Proves, in order: 1. `GET /metrics` from this machine returns 200 with a `text/plain` content type, and contains the series names `ansekai_requests_total{class="5xx"}`, `ansekai_request_duration_seconds_bucket{le="+Inf"}`, `ansekai_db_queries_total`, `process_resident_memory_bytes`, ...

[part 3](../../guide/en/backend-tests/part-3.md#ansekaibackendtestse2emetricspy--graphs-and-prometheus-metrics)

### `e2e/native.py`

- `test_native_sdk`: Proves: the whole client session (register, data, etc., done inside `ansekai_smoke`) works over plain HTTP, over TLS with the test certificate, over TLS with "insecure" (developer server, no check) and that an untrusted certificate is refused.
- `test_native_rooms`: Proves: rooms work through the C API on every connection mode, with ML-KEM variant, and a UDP room over plain HTTP falls back to the websocket.
- `test_native_sync`: Proves: synced objects through the C API: a hero walks to a wall and through it, another player draws it from snapshots, on websocket, webtransport and udp, and over UDP with 25% packet loss.
- `test_native_links`: Proves: the data and realtime modules work through every cipher and key exchange combination the server offers, and a UDP-only module falls back to the browser mode.
- `test_native_faults`: Proves: network failures made by a test library (`libansekai_netfault.so`, loaded with `LD_PRELOAD`) are handled.
- `test_native_tls`: Proves: the SDK's TLS offers X25519MLKEM768 first (a post-quantum hybrid key exchange), uses X25519 where the server lacks it and TLS 1.2 on an old server; a non-trusted certificate is refused; `insecure` mode works only for a server on this machine; session tickets resume; the Ansekai server ...
- `test_native_files`: Proves: files (storage) bytes go over HTTP even when the storage module allows only a WebSocket and the game ships no Web SDK; various roads work; docs mention the native SDK.
- `test_native_timeline`: Proves: the C API's timeline blends room snapshots and rotates angles the short way.
- `test_godot`: Proves: the Godot plugin in a real headless Godot works end to end. Skips (prints a message) if env `ANSEKAI_E2E_GODOT` is unset, not existing, or the plugin `bin` folder in `SDKs/godot/demo/addons/ansekai/bin` is empty; fails instead if `ANSEKAI_E2E_REQUIRE_GODOT` is set.
- `test_unity`: Proves: the Unity package core (built with `dotnet` outside the editor) passes against the real native library and this server.
- `test_native_siv`: Proves: the AES-GCM-SIV code in the SDK agrees with another implementation (the Python `cryptography` library's `AESGCMSIV`).
- `test_native_reconnect`: Proves: a client's realtime subscription survives the server cutting every socket of the game.

[part 3](../../guide/en/backend-tests/part-3.md#ansekaibackendtestse2enativepy--native-sdk-godot-and-unity-end-to-end-tests)

### `e2e/members.py`

- `test_broken_member`: The test plays a member itself (`Member`): it joined with a code, has its own key, answers over HTTP, speaks gossip and takes links. Proves what the main makes of it: pages, scripts and redirects of a node never reach the browser, an endless answer is cut off, calls to a member that stops reading end in time and aren't sent twice, fields of another type in gossip end nothing, news comes with certificates and unknown names are asked for, the main goes on above a higher number about itself, one member has 16 connections, and a member that was taken out gets no call, no ticket, no player and no connection.
- `test_member_trips`: The test plays the server of a room and sends its trips. Proves: a server that takes a call and goes away isn't sent it again, a write counts once however often it comes, a trip that comes late or from before a start does nothing, two trips at once run in order, a lease named 15,000 times is renewed once, and a change without a good key or value stops nothing.
- `test_older_member`: The test plays a server of 1.18. Proves: the home never tells it that it is busy, its writes arrive after a hold and after an outage of the database.
- `test_silent_region`: Code opens rooms in a region whose server never answers. Proves: the code waits a moment for all of them together, the server isn't asked for each, no record stays open.
- `test_failing_writes`: Proves that a write of a room is done when it is saved: a held row, a write that is always too slow, a database that is away or ends its connections.
- `test_calls_beside`, `test_writes_in_parts`: Prove on both sides that a held row stops one write and not the rest of its game, and that an older server has nothing done twice.
- `test_busy_row`: Proves that writes for a row many want get their turn.
- `test_silent_server`: Proves that closing rooms and adding players on a server that says nothing holds up nobody.
- `test_close_and_write`: Proves that code which ends a room and writes doesn't wait for the writes of that room.
- `test_many_starts`: Proves that many rooms start side by side elsewhere, and that a game that goes doesn't wait for them.
- `test_lost_answers`: Proves that a counting write and the use of a room count once when an answer gets lost, and that a silent server holds up nobody who needs its players.
- `test_slow_games`, `test_slow_worlds`: Prove that the trips and the starts of a slow game leave the others alone.
- `test_home_starts_again`: Proves that a trip and a beat that come again after a start of the home count once.
- `test_join_while_it_starts`: Proves that a player waits for the start of a room elsewhere, and a guess for nothing.
- `test_home_takes_less`: Proves that the writes of rooms arrive at a home that takes less in one call.
- `test_member_quic`: Proves: a member has its answer over QUIC and keeps its connection, and loses it within seconds when the admin takes it out. Skipped without `aioquic`.
- `test_far_clock`: Proves: a main whose clock was a month ahead once still answers for itself, with the number it remembers and with one it only signed, and not with one somebody made up.
- `test_forgotten_member`: Proves: a member the admin forgets in the moment the main writes down that it went quiet stays forgotten, and a fresh server joins under its name.
- `test_member_addresses`: Proves: only a signed answer to a ping of the main moves a member and keeps an address open in the firewall. Packets that are sent again or passed on don't, and a member that is taken out leaves none of its addresses open.

[part 4](../../guide/en/backend-tests/part-4.md#ansekaibackendtestse2ememberspy--a-member-that-is-broken-or-in-wrong-hands)

### `e2e/network.py`

- `test_network`: The big story test. `admin` is the admin cookie, `path` is the hidden admin path (sent in the header `X-Ansekai-Admin`).
- `test_main_moves`: Proves: the name of the main leads somewhere else for a while and the main comes back at a third address, every member has it again within 90 seconds without a restart, and whoever listened at the other address got nothing. Needs `unshare`, or root in a container.
- `test_updates`: Proves the "update drain" works. A node that is asked to take a new release opens no new rooms, lets running rooms end, and installs when they are gone.
- `test_peer_transports`: Proves members can call each other over TCP, QUIC or HTTP and the routes do not care. 150 calls go over QUIC, more than one connection opens streams at first.
- `test_peer_strangers`: Proves the peer port is safe against strangers. Opens 300 plain TCP connections without a hello; no more than 256 may stay open (`held <= 256`); a connection that sends HTTP garbage is closed at once; members still reach each other; all silent connections are closed after a few seconds.
- `test_room_network`: The longest test: a game of the main runs rooms on a node of another region. Helpers: `player`, `panel`, `client`, `listing`, `read`, `wait_for`, `say` (send one WebSocket message and wait for its reply, buffering events), `event` (wait for a named event), `outside`, `steps`, `graphs`, `flag`, ...
- `test_homes`: Returns `{"local": id, "remote": id}`. Gives the admin plan `live`.
- `test_quotas`: Proves the cloud-save quota counts across servers. Each server writes its own signed row in the ScyllaDB table `signed_usage`; rows nobody signed count for nothing.
- `test_scylla_login`: The login of ScyllaDB against a cluster that asks for one, only with `E2E_SCYLLA_LOGIN`: a wrong password is told, the right one connects without a restart, a wrong one typed later leaves the connection as it is.
- `test_databases`: The network page says which databases every server reaches, and the login of ScyllaDB typed there reaches every node.
- `test_member_keys`: Proves each member has its own signing key and a broken-into member cannot speak for another.
- `test_gossip_attacks`: Proves gossip cannot be forged even with the shared key. Made-up members (`http://evil.test`, a forged certificate with a fake signature) are ignored; one member cannot call another dead (stays `alive`); two invented names are not two accusers (node stays `alive` over 2 seconds of polling); a ping ...
- `test_delete_games`: Proves deleting a game. Helpers `create` (makes a game and turns email/password on), `wait_until`, `delete`.
- `test_holds`: Proves admin holds (suspend, ban) on accounts. Returns the node (it may restart).
- `test_releases`: Proves the release download routes for nodes. `/api/network/release` needs the network key in `X-Ansekai-Network-Key` (403 without or with wrong, 404 when no release).
- `test_copies`: Proves the routes of the locked copies, and runs the real `deploy/scripts/copies.py` against them. Only with the network key, the admin's session isn't enough. The newest first and byte for byte, what isn't a whole copy left out, no name that reaches another file, nothing that deletes, and an address that takes too many gets 429.
- `test_rollouts`: Proves the automatic rollout of a signed release across nodes. Helpers `rollout`, `change`, `wait_for`, `sign(sequence)` (writes a fake `latest.json`), `member`, `answer` (writes `take-state.json` as if the root update unit answered).

[part 4](../../guide/en/backend-tests/part-4.md#ansekaibackendtestse2enetworkpy--members-gossip-rooms-across-servers-quotas-holds-releases-rollouts)

### `e2e/new_games.py`

- `test_new_games`: Which servers take new games: the answer of the setup, the switch and who may turn it, a region and a network without an open server, for the panel, jams, programs and assistants, a game that is made in the moment its server is switched off, and a server the network brings back by itself.

[part 4](../../guide/en/backend-tests/part-4.md#ansekaibackendtestse2enew_gamespy--which-servers-take-new-games)

### `e2e/office.py`

A network of its own with a root key, a main and nodes on databases the tests copy, drop and put back.

- `test_office_papers`: who may say that another machine is the main. Papers with every other key, of another network or main, changed or older ones count for nothing; the right one closes the main, also after a start, and a node takes orders only with the key in it.
- `test_office_restore`: a main dies and comes back out of a copy that is older. A wrong or missing paper changes nothing, a second run neither. Paddle is away first and nothing is charged; then no week is paid twice, and the customers, games, holds and deletes since the copy are known again. An account that was closed before the copy stays closed, although a node and Paddle still know it. The old machine stays closed, and its list brings back one named account and no password, a lower limit, and names balance and an account that was closed since.
- `test_office_late_events`: a payment from hours before the copy that Paddle could tell only after it, webhooks that come again while the main waits for the list, and somebody who bought, was lost and signed up again: nothing is lost and nothing counts twice. A key that may read no events is told, and that it may a round later.
- `test_office_own_name`: every other server is gone too, so nobody could tell the old machine. It hears the paper at its own name, which leads to the new one, and ends.
- `test_office_cut_off`: a main that hears nobody, or half of its network, charges nobody; two machines with one disk neither; and one that was only cut off ends once a node knows the new main.
- `test_office_alone`: one server without a root key. A database put back by hand is noticed, and no week is paid twice. On another machine it becomes a later life of the server, and the machine of before stops.
- `test_office_late_server`: a server that joined after the copy is named and gets no key by itself; with a code it joins again and its games come back.
- `test_office_node`: a node out of a copy, and with `E2E_OLDER_NODE` a real one of an older release beside a main that comes back.
- `test_office_signed_out`: somebody took the keys of a node along. They are good until the admin makes a code for its name once more, and worth nothing from then on. The node joins with that code and has its games.
- `test_office_slow_node`: somebody in the place of a node says that it came back and tells its games one by one, or slowly in full pages. The main asks everybody in time all the same.

[part 4](../../guide/en/backend-tests/part-4.md#ansekaibackendtestse2eofficepy--a-main-that-comes-back-out-of-a-copy)

### `e2e/way_back.py`

- `test_files_in_copies`: The files of players on their way into a locked copy and back into an empty store, with the real `deploy/scripts/copies.py` and the real program: nobody but root reads them, a pack tells nothing about them, a deleted one loses its key, another server takes only what was signed and as much as has room, an account that writes everything anew each night fills the room for nobody else, an index can't name more than its packs have, and a wrong file or line keeps the others not away.
- `test_two_of_one_server`: Two machines that are one server. The later life goes on and the other one stops, nobody without the key of the server can stop it, and nothing starts where root says that the server isn't there.

[part 4](../../guide/en/backend-tests/part-4.md#ansekaibackendtestse2eway_backpy--what-a-server-needs-to-come-back-on-another-machine)

### `e2e/oauth.py`

- `test_oauth`: Claims, in order: Metadata: `/.well-known/oauth-authorization-server` has `issuer`, `token_endpoint`, `code_challenge_methods_supported == ["S256"]`; `/.well-known/oauth-protected-resource/mcp` names resource `PUBLIC/mcp`.
- `test_oauth_ends`: A code or a token pair on its way is dead after a new password, a revoke or taking the program back, and a refresh token that comes back ends its line.
- `test_mcp`: Claims: without a token `/mcp` gives 401 and `WWW-Authenticate` points to the resource metadata; a dead token gives `error="invalid_token"`; `GET /mcp` gives 405.
- `test_docs_mcp`: `/mcp/docs` answers without a sign in with two tools and nothing else, whatever token comes along; the limit of an address and of an IPv6 line, the size of a body; real questions find the right page; a page that changed; one heading of a page; a private site has no docs for a stranger.

[part 4](../../guide/en/backend-tests/part-4.md#ansekaibackendtestse2eoauthpy--oauth-21-and-the-mcp-server)

### `e2e/operations.py`

- `test_operations`: Claims: the page is admin only (404 without the admin path). The AWS costs came once at start (`configured`, no `problem`); the request had no filter and grouped by REGION; this month total 2.0 with both regions.

[part 4](../../guide/en/backend-tests/part-4.md#ansekaibackendtestse2eoperationspy--the-admin-operations-page-with-a-fake-outside-world)

### `e2e/players.py`

- `test_tokens`: Proves the three token types and the life setting. Settings start `opaque`, `days` 30, public key length 64 hex, and the panel detail never contains "secret" or "private".
- `test_guests`: Proves guest accounts. Guests are off by default (403 `method_disabled`); the panel sees `authMethods` with `emailPassword`, `guest`, `guestDays`, `google`, `googleClients`.
- `test_google_players`: Proves Google sign in. The test makes its own fake Google ID tokens with `google_id_token(claims, kid, signer, alg)` and keys from `google_key`; the server fetches Google keys from a fake (`google_key_fetches` counts fetches).
- `test_guest_cleanup`: Proves the idle-guest sweep. Helpers `new_guest`, `players_left`, `age(player_id, days)` (rewrites `created_at`, `last_seen_at`, `last_sign_in_at` in the database), `idle(days)` (`GET /api/game/idle-guests`), `cleanup(days)` (`POST /api/game/guest-cleanup`).
- `test_player_list`: Proves `GET /api/game/players`. Needs a session (401), own game only (404), bad id 404, `page=0` and `page=abc` give 400, search over 254 characters gives 400.
- `test_player_actions`: Proves the panel actions `delete`, `reset-sessions`, `reset-password` under `/api/game/player/`.
- `test_player_data`: Proves Player Data (`/api/data/get|set|increment|list|delete`), the per-player key-value saves.
- `test_player_goes_while_it_writes`: Players that are deleted while they write: every answer is a plain one and the bytes of the game are back at zero.

[part 4](../../guide/en/backend-tests/part-4.md#ansekaibackendtestse2eplayerspy--tokens-guests-google-guest-cleanup-player-list-and-actions-player-data)

### `e2e/ready_mail.py`

- `test_ready_mail_check`: Nothing goes out from an address of ours before a bounce and a complaint found their way back, and only the admin sees the page.
- `test_ready_mail_names`: The name before the @: one for a game, nobody else's, and for life once a mail went out.
- `test_ready_mail_testers`: On Solo it only sends tests, and only to people who said yes to them.
- `test_ready_mail_sending`: Codes and mails of code: what stands in them, what they cost, and that each goes out once.
- `test_ready_mail_proof`: A mailbox proven over the server of a developer isn't proven for an address of ours, that takes a code that came from us.
- `test_ready_mail_moves`: The address follows the plan, the switch and the name. An own account beside it takes over, also for a code that waits already, and a new one takes the codes away from nobody.
- `test_ready_mail_limits`: Three quarters of a day are for mails of code, the rest for codes. More on request, and what holds when all games together sent a lot.
- `test_ready_mail_trouble`: Amazon says no, says nothing, or answers after it took the mail: no mail is lost and no mail of code goes twice.
- `test_ready_mail_stops`: Too many mails that come back or are called spam hold a developer back, a stranger can't do that to somebody. One game alone never holds back everybody, many together do.
- `test_ready_mail_nodes`: The mails of a game on another server go over the main, a stop and a number of the admin reach the node.

[part 2](../../guide/en/backend-tests/part-2.md#ansekaibackendtestse2eready_mailpy-mails-from-addresses-of-ours)

### `e2e/realtime.py`

- `test_realtime`: Proves the whole Realtime module, in one long scenario. Called from `__main__.py` as `Step(realtime, realtime.test_realtime)`.
- `test_realtime_and_data`: Proves that clients who write the Realtime Database and code that writes data of a player and then the database never wait for each other: every write works and PostgreSQL counts no deadlock.

[part 5](../../guide/en/backend-tests/part-5.md#ansekaibackendtestse2erealtimepy--the-realtime-database-and-the-changes-it-pushes)

### `e2e/rooms.py`

- `test_rooms`: The biggest test in this part. Called by `Step(rooms, rooms.test_rooms)`.
- `test_room_fairness`: Proves that one game flooding its rooms, or with rooms that take all of its time, does not stop the rooms of another game.
- `test_limit_races`: Proves that the limits of rooms, templates, plugins, loops and deploy keys hold when many requests come at once.
- `test_join_at_once`: Proves that a player who joins the moment its match is saved gets in.
- `test_lost_messages`: Proves that a move, an input or a call that gets lost over UDP or TCP stops nothing behind it, that calls and inputs keep their order and run once, and that no call is forgotten when the threads are full.
- `test_fps_example`: Loads the FPS example from `SDKs/web/examples/fps` (`arena.luau`, `arena.kumi.json`, `profile.luau`, `profile.kumi.json`), publishes the arena as a room template (tick 32, max 12 players, `playersOpen`) and the profile as a plugin, sets Player Data rules (`kills`, `deaths`, `wins` are `server` ...
- `test_cubes_example`: Same idea for Cube Party, the Godot demo room (`SDKs/godot/demo/cubes.luau` and `cubes.kumi.json`): a template with tick 16, max 16, `emptyClose` 60, `playersOpen`.
- `test_webtransport`: Tests rooms and modules over WebTransport (QUIC/HTTP3 in a browser) using the `aioquic` Python library; skipped if it is not installed.

[part 5](../../guide/en/backend-tests/part-5.md#ansekaibackendtestse2eroomspy--rooms-templates-matching-lag-compensation-state-formats-webtransport)

### `e2e/sdk_cubes.mjs`

- Node script (no test function; the whole script is one check, started by a Python suite): two Web SDK players play Cube Party. [part 5](../../guide/en/backend-tests/part-5.md#ansekaibackendtestse2esdk_cubesmjs--two-web-sdk-players-play-cube-party)

### `e2e/sdk_files.mjs`

- Node script (no test function; the whole script is one check, started by a Python suite): Web SDK file transfer on the storage road. [part 5](../../guide/en/backend-tests/part-5.md#ansekaibackendtestse2esdk_filesmjs--web-sdk-file-transfer-on-the-storage-road)

### `e2e/sdk_fps.mjs`

- Node script (no test function; the whole script is one check, started by a Python suite): two players play the FPS example. [part 5](../../guide/en/backend-tests/part-5.md#ansekaibackendtestse2esdk_fpsmjs--two-players-play-the-fps-example)

### `e2e/sdk_room.mjs`

- Node script (no test function; the whole script is one check, started by a Python suite): the Web SDK inside a room, prints what it saw. [part 5](../../guide/en/backend-tests/part-5.md#ansekaibackendtestse2esdk_roommjs--the-web-sdk-inside-a-room-prints-what-it-saw)

### `e2e/sdk_sync.mjs`

- Node script (no test function; the whole script is one check, started by a Python suite): synced objects of the Web SDK. [part 5](../../guide/en/backend-tests/part-5.md#ansekaibackendtestse2esdk_syncmjs--synced-objects-of-the-web-sdk)

### `e2e/admin_gate.py`

Each test has a server of its own that asks for everything, the shared one runs without the second step. [part 5](../../guide/en/backend-tests/part-5.md#ansekaibackendtestse2eadmin_gatepy--the-gate-of-the-admin-side)

- `test_admin_unlock`: opening the admin side with all three, each one missing or wrong, how long it stays open and what ends it.
- `test_admin_confirm`: a critical action and every way its code doesn't work, twice at once and once more after it ran, a switch that moved meanwhile, too many tries and too many mails.
- `test_admin_guesses`: ten wrong passwords or codes, who hears of them, the sign in that stays open, and a forgotten password while signing in is closed.
- `test_admin_lost_things`: no email, no mails (`ansekai --admin-code`), no phone.
- `test_admin_table`: every critical route of the table in `critical.cpp` waits for its code and names its thing in both languages.
- `test_every_mail`: every kind of mail has a subject and a text in both languages.

### `e2e/security.py`

- `test_secrets_locked`: The database holds the secrets of the network only locked, those of the main and those of its nodes.
- `test_second_factor`: Proves the admin's second step (TOTP plus recovery codes), and that `users.totp_secret` is stored locked (`enc1:`). Inner `admin_call(route, body)` calls `/api/admin/second-factor<route>` with the `X-Ansekai-Admin: <path>` header.
- `test_account_steps`: For a normal account with an authenticator secret (set directly with `main_sql` on `users.totp_secret`): a password reset through `/api/auth/forgot` and `/api/auth/reset` returns a second-factor ticket and no session; the TOTP code finishes it.
- `test_email_move_ends_sessions`: A second session of the account must stop working (401) after the email moves, while the session that did the move continues.
- `test_hash_fairness`: Password hashing is expensive, so there is a pool for it. 96 threads flood `/api/players/login` with the key of a game `Flooded`.
- `test_local_needs_secret`: The "local" flag of `/api/site` is true only for a connection with the right frontend secret.
- `test_protocol_limits`: 40 handshakes of one address all connect, some after a Retry; exactly 256 of 300 connections stay; a stranger with a wrong start of a call and a member of an older protocol get nothing on the port of members; silent sockets close.
- `test_site_limits`: The panel names its visitor with `X-Ansekai-Client`. From one address, about thirty sign-in tries a minute are allowed (the 31st is 429; the first 25 are not); then `Retry-After` is above 60.
- `test_account_limits`: Ten wrong passwords from one address for one account are 401, the eleventh is 429 with `too_many_logins` and `Retry-After` over 600.
- `test_player_guesses`: A game without limits of its own counts the wrong passwords of its players: ten for one player and fifty for the game from one address, right ones are free.
- `test_foreign_origin`: A cookie request carrying `Origin: https://sg-1.public.test` or `Origin: null` to `/api/account/name` gives 403.
- `test_slow_clients`: A silent socket and a half-written request to `PORT` are closed by the server (checked with a 50 s timeout); a normal request still works.
- `test_slow_body`: A head of 20 KB on `/mcp` gets 431. A head near its limit (15000 filler) followed by a 600,000 byte body sent 20 bytes at a time still arrives whole and gets a 4xx answer that is not 431 (the plugins save route).
- `test_unread_answers`: 3000 pipelined `GET /api/site` requests are sent with no answer read. Other clients must still get `/api/hello` 200, and the flooding connection must be closed by the server within 6 s (when its unread answers pass the per-connection limit).
- `test_slow_readers`: 400 clients ask for many pages and read nothing. `/api/hello` must answer 200 all the while: the ones that hold the most go.
- `test_slow_downloads`: A file of 3 MB, read slowly to its end it comes whole, a client that takes nothing of it is let go.
- `test_quiet_sockets`: A node with `ANSEKAI_SOCKET_QUIET=15`. A WebSocket that answers its pings stays open, one that doesn't is closed.
- `test_code_race`: 40 wrong reset codes of one ticket are sent at the same moment (a `threading.Barrier`).
- `test_reset_spam`: Six reset requests for one address are 202 each; the owner still gets a `sign_in_code` on login (202) and can sign in.
- `test_known_device`: A sign in sets an `ansekai_device` cookie with `HttpOnly`. After fifty wrong passwords from five addresses a new address has three tries, the owner still gets in from its own, and the browser with the cookie has all of its tries.

[part 5](../../guide/en/backend-tests/part-5.md#ansekaibackendtestse2esecuritypy--second-factor-rate-limits-and-slow-client-defences)

### `e2e/server_code.py`

- `test_plugins`: The biggest test. Called by `PLAN` as `Step(server_code, server_code.test_plugins)` after the billing tests.
- `test_loops`: Proves loops: Luau scripts with `ansekai.start`, `ansekai.tick(ctx, seconds)` and `ansekai.stop`, started by the owner and run by the server at a tick rate (1 to 60 per second, limited by plan).
- `test_physics`: Proves the physics API inside Luau: `ansekai.physics.world` (Jolt, 3D) and `ansekai.physics2d.world` (Box2D, 2D).
- `test_hostile_arguments`: Proves that a game, even on a free plan, cannot crash the server by passing nasty arguments to host functions.
- `check_waits`: Called by `test_hostile_arguments`. A run that waits for a row someone else holds ends after a second, the log says why, and the next run is fine.
- `test_lost_transaction`: Proves that a connection to the database that breaks in the middle of a run leaves nothing of the run, whatever its code catches, and that the server goes on.
- `test_code_rests`: Proves that code of a game the server ended with twice rests, that its loop waits, says why and comes back by itself, that an account with three deaths rests with all of its games, and that only the admin sees and lifts a rest.
- `test_plugin_settings`: Proves per-plugin module settings: a plugin normally follows the settings of the `plugins` module, but can get its own settings under module key `plugin:<pluginId>`.
- `test_deploy_keys`: Proves deploy keys: secret keys (prefix `ansekai_dk_`) a game owner makes for tools such as the CLI or CI, tied to one game, with scopes `read`, `write`, `publish`, `delete`.
- `test_cli`: Proves the command line tool `SDKs/cli/bin/ansekai.mjs` (run with `node`) against this server.

[part 6](../../guide/en/backend-tests/part-6.md#ansekaibackendtestse2eserver_codepy--tests-for-plugins-loops-physics-hostile-code-plugin-settings-deploy-keys-and-the-cli)

### `e2e/storage.py`

- `test_storage`: Proves the files module over HTTP and the panel. Called by `PLAN` after `test_exclusive_connections`.
- `test_file_tunnels`: Proves that file bytes can travel on a WebSocket of their own (`/api/socket/file`) and on a WebTransport stream, with the same checks as HTTP. Sizes no disk has are refused on each way, and one session moves more files than it may have streams at once.
- `test_file_check`: Proves the comparison of the store with the database: bytes no row names go, bytes a row needs stay whatever the trash says.
- `test_cache`: Proves the cache module: a key/value store per player (and per game with `shared`), with a memory tier and a disk tier.

[part 6](../../guide/en/backend-tests/part-6.md#ansekaibackendtestse2estoragepy--tests-for-files-storage-module-and-cache)

### `e2e/soak.py`

- `test_soak`: The test (named only). It reads the environment, builds `Soak`, runs for `seconds` at `rate` using `server_process["pid"]` (from `harness`; the pid of the running server), prints the totals, the failures sorted by count, and the status counts per action.

[part 6](../../guide/en/backend-tests/part-6.md#ansekaibackendtestse2esoakpy--hours-of-steady-mixed-traffic-with-leak-watching)

### `e2e/stress.py`

- `test_http_stress`: Named-only test. Makes an owner and a game, enables `email_password`, registers 64 players (`stress0..63@example.com`) and keeps their tokens.

[part 6](../../guide/en/backend-tests/part-6.md#ansekaibackendtestse2estresspy--64-clients-on-kept-connections-no-request-may-hang)

### `e2e/sync.py`

- `test_sync`: Proves the main sync path with players Alice, Bob and Carol: Only player authority is accepted at first (`invalid_authority` for `"server"`); the shape and the speed come from the template, not from the client.
- `test_world_objects`: Proves server-owned objects: A mesh object is refused at upload ("can't move"); two objects with one key are refused ("key a is the key of another object").
- `test_interest`: Proves interest radius (`interestRadius`): a template that only sends what is near a player.
- `test_sync_cheats`: What a changed client can't do: go faster with many small moves, travel by making its hero again, fill the room with events, take a full place, hold a ball after it was kicked.
- `test_sync_places`: Where a player may make an object: hops within one step stop at a wall, a runner throws as it likes, and a template without prefabs only checks the speed.
- `test_sync_beside`: A player that comes in right beside a ball hears first that the ball is there, by its key, and then that it holds it.
- `test_sync_calls`: Proves the room code can read synced objects: `ansekai.room.sync.objects(player)`, `.objects()` (all), `.position(player)` (returns nil for nobody or a player with nothing), `first.prefab`, `first.owner`, `first.rotation.y` (read in radians; a quarter turn gives pi/2).
- `test_web_sync`: Runs the Web SDK in Node through `e2e/sdk_sync.mjs`. Skipped (prints a line) if `node` or the built `SDKs/web/dist/index.js` is missing.

[part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestse2esyncpy--tests-of-synced-objects-moves-cheating-server-owned-objects-interest-sdk)

### `e2e/usage.py`

- `test_usage`: Proves the accounting of what games use: Usage of a game needs the owner (404 for a stranger, 401 for no account).
- `test_costs`: Proves the page Costs: days and services add up to the month and to the bill, the runs of the plan of that month, deleted games, a loop and a room apart.
- `test_costs_nodes`: Games on another server stand on the same page, and one that is away is named. Needs the admin and starts a node.

[part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestse2eusagepy--usage-numbers-and-the-storage-wall)

### `e2e/shares.py`

What accounts use on the servers of a network without ScyllaDB. When the run has one, `without_scylla` starts the main without it for each of these. `Teller` is a member the test plays, with its key.

- `test_use_over_main`: Three servers. One bill and one space of a plan for all of them, limits that hold on every server for what was used on the others, regions of rooms, also of a deleted game, a start of the main and of a node, also while the main is away, a server that leaves.
- `test_use_that_waited`: A server that tells nothing is missed also without payments. What waits from while they were off, or from the sandbox, is free when it is let through, use of now is charged.
- `test_first_day`: A member of an older release tells nothing, the alert names it and what is missing. After its update what it used until then is free, what comes later has a price.
- `test_made_up_use`: A member in wrong hands: accounts without a game there, rows of others, from the future, old ones, too much of it, a flood, regions that don't exist. What the admin decides about what waits. Until when it told everything goes neither back nor ahead, what it takes back makes no room, and one that comes under its name starts from nothing.
- `test_main_out_of_a_copy`: A server that was taken out after the copy of a main was made is a member again in it. Written down as taken out before the first start it stays out.
- `test_back_to_before`: The SQL of `release.sh` that hands the use of the main to a release that knows it under no name, and the way forward again.
- `test_new_name`: The main gets another name and back, from rows the release before left. Nothing counts twice.

[part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestse2esharespy--use-over-many-servers-without-scylladb)

### `e2e/website.py`

- `test_setup`: Proves the first-run setup: A fresh server answers `/api/site` with `setup: false, local: true` locally; a remote visitor only learns `{"setup": false, "local": false, "public": false}`; even game API is 404 for strangers; a local connection without the frontend secret counts as a stranger.
- `test_site`: The biggest website test. Proves: Settings: the site closes (`public: False`), and later opens.
- `test_docs`: Proves the docs system: The first public docs set (introduction, getting-started, ai-assistants, how-it-works, plus rooms, player-data, errors); pages for server runners (admin-side, writing-docs, installing, configuration, cluster) are drafts that only the admin lists.
- `test_status`: Proves the status page and incidents: `/api/site/status` shows 90 days and `operational`.
- `test_pre_registration`: Proves the waiting list for sign ups: Off by default; setting must be boolean; a left-out setting stays.
- `test_numbers`: Proves the landing numbers strip (`/api/site/numbers`): the main counts every minute (a second in tests); `games` equals the count of ready non-deleted games, `matches` is an int, `uptime` is in (0,1]; a connected client raises `online` and leaving lowers it; a room inserted into `rooms` counts as ...
- `test_hero`: Proves the scenes behind the headline of the landing: only the admin uploads and saves, only real videos and pictures get in, every field is checked, a visitor gets only what is shown, parts of a file with `Range`, and files no scene has go.

[part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestse2ewebsitepy--the-site-setup-admin-side-docs-status-pre-registration-numbers)

### `e2e/worlds.py`

- `test_worlds`: Proves the world storage and upload: Empty list at start; limit `worlds` is 20; only the owner sees them.
- `test_room_worlds`: Proves templates and worlds together: A template whose room code reads `ansekai.room.world` (nil without a world; with one, raycast down gives floor 0, a capsule cast to the wall gives x 4.5, a free path gives nil) and closes the room with the result.

[part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestse2eworldspy--world-files-uploads-versions-and-rooms-with-worlds)

### `fuzz/http_request_fuzz.cpp`

- `LLVMFuzzerTestOneInput`: Copies the input into a `std::string` of exactly its size (so a read past the end is caught).

[part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestsfuzzhttp_request_fuzzcpp--fuzzes-the-http-request-parser)

### `fuzz/luau_fuzz.cpp`

- `LLVMFuzzerTestOneInput`: Ignores inputs over 4096 bytes. Treats the bytes as Luau code and runs it through `fuzz::run_loop` twice-in-one: once at the top level and once inside `ansekai.tick(function(ctx, seconds) ... end)`, for 3 ticks of 1/60 s.

[part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestsfuzzluau_fuzzcpp--fuzzes-the-luau-sandbox-with-any-code)

### `fuzz/physics_fuzz.cpp`

- `LLVMFuzzerTestOneInput`: Generates up to 64 calls, each wrapped in `try(function() ... end)` (a `pcall`, so an error is just the API's answer and the next call goes on).

[part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestsfuzzphysics_fuzzcpp--fuzzes-the-physics-api-of-game-code)

### `fuzz/picture_fuzz.cpp`

- `LLVMFuzzerTestOneInput`: Any bytes as a PNG, as its chunks or as its lines, picked by the first byte. A picture that is taken has exactly the points its sides say, reads back the same after it is written, and can be cut and drawn into a QR code.

[part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestsfuzzpicture_fuzzcpp--fuzzes-the-pictures-of-mails)

### `fuzz/websocket_fuzz.cpp`

- `LLVMFuzzerTestOneInput`: Copies the input; loops calling `ansekai::http::read_frame` until it is not `FrameStatus::Done`.

[part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestsfuzzwebsocket_fuzzcpp--fuzzes-the-websocket-frame-reader)

### `fuzz/wire_fuzz.cpp`

- `LLVMFuzzerTestOneInput`: Runs `wire::Reader::skip` and `wire::Reader::json` on the same bytes. Promises: if reading works then skipping works; both end at the same offset and the skipped view equals the first bytes.

[part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestsfuzzwire_fuzzcpp--fuzzes-the-room-binary-format-reader-and-writer)

### `fuzz/world_fuzz.cpp`

- `LLVMFuzzerTestOneInput`: Calls `ansekai::worlds::parse` on a JSON with fixed data, a JSON with its own data or a whole file, picked by the first byte. A refusal must carry a non-empty message, an accepted world stays in the totals and in memory.

[part 7](../../guide/en/backend-tests/part-7.md#ansekaibackendtestsfuzzworld_fuzzcpp--fuzzes-the-world-file-reader)

### `cache_test.cpp`

- `shrinks_one_game`: Proves a smaller limit takes the keys of that game nobody used for the longest and none of another game, and that `make_room` frees the oldest keys of the account.
- `drops_games_and_players`: Proves `drop_player` takes the keys of one player and `drop_game` those of one game, in memory and on disk, and nothing else.
- `keeps_the_part_of_an_account`: Proves that with a full memory an account keeps the part of its plan and the oldest keys of all the others go.
- `keys_on_disk_take_memory`: A key on disk counts in memory with everything but its value.
- `a_player_has_its_own_limit`: A player has 1000 keys, a new one takes the place of its oldest and of nobody else's.
- `shrinks_an_account`: A smaller disk leaves the newest keys, `shrink_account` with 0 none.
- `shares_what_there_is`: When the plans give more memory than there is, every part is smaller by as much, whoever came first.

[part 8](../../guide/en/backend-tests/part-8.md#ansekaibackendtestscache_testcpp--what-goes-when-the-cache-gets-smaller)

### `code_test.cpp`

- `the_library_keeps_the_time`: Functions of the Luau library end with the time of the code.
- `the_library_finds_the_same`: They still find, split and sort the same.
- `bodies_come_and_go`: Tens of thousands of bodies join and leave a world without a step, its limit is `maxBodies` and a search finds every body.
- `trees_stay_shallow`: The trees of Jolt stay inside its arrays, however the bodies and the parts of a level lie.
- `fast_bodies_end_in_time_and_hit`: 2D bullets end with the time of the code. When the pairs are used up a bullet still stops at a wall and a pile still lies on its floor.
- `pairs_fit_into_the_memory`: Four full 2D worlds of bodies on walls stay near the memory of the machine.
- `a_step_ends_in_time`: A step of a world of code ends with the time of the code, one of a room after `kMaxStepTime`, and `late()` says so. A 2D world that has its pairs looks for no more.
- `a_full_machine_goes_too`: Code that filled its memory tells its error and leaves nothing behind. An error is never empty and always UTF-8.
- `a_value_keeps_the_time`: Turning a value of the code into JSON ends with the time of the code.

[part 8](../../guide/en/backend-tests/part-8.md#ansekaibackendtestscode_testcpp--code-bodies-and-steps-that-end-in-time)

### `office_test.cpp`

The rules of `office/rules` and which payment is which charge (`billing/catch_up`): what is no paper, two machines with one disk, that two halves of a network never both charge, games two servers claim, the month in the words of a line.

### `crashes_test.cpp`

- `a_game_it_died_with_twice_rests`: The code of a game rests after two deaths in a day, until another build. A death is told once, another game runs.
- `a_rest_ends_and_gets_longer`: A rest takes a day, then two, then four at most, and a clock that was ahead makes nobody rest for years.
- `an_account_rests_with_all_of_its_games`: Three deaths by games of one account let all of its games rest.
- `a_signal_from_outside_ends_it_too`: A signal somebody sent ends the server and is written for nobody.
- `a_death_without_code_blames_nobody`: A death while no code runs blames nobody.
- `a_full_stack_is_written_too`: The code is written down also when the stack is full.
- `an_admin_lifts_a_rest`: One game or account runs again, now and after the next start, the others go on resting.
- `code_that_rests_says_why`: `LoopMachine` and `inspect` refuse such code with a plain text, the same code of another game runs.

[part 8](../../guide/en/backend-tests/part-8.md#ansekaibackendtestscrashes_testcpp--code-the-server-died-with)

### `game_mail_test.cpp`

- `addresses_are_strict`: One form for every address, nothing in it ends a header or starts a second address.
- `hosts_are_names`: A mail server is a name, never a number of an address.
- `texts_are_clean`: Hidden letters go, flags and joiners stay, letters count and not bytes, a name with an address in it is no name.
- `headers_stay_one`: Whatever gets in, one header comes out.
- `only_public_addresses`: Both ends of the special ranges of IPv4 and their neighbours.
- `the_test_server_is_one_name`: `ANSEKAI_MAIL_TEST` leads one name to one address of this machine, every other setting throws.
- `templates_take_only_what_they_know`: Each wrong field gives its word, and a saved template reads back the same.
- `templates_speak_languages`: A text that is missing stands there in the first language, and which language a mail gets for the one that was asked for.
- `parts_look_as_they_are_told`: Each look comes into the HTML, Arabic begins on the right, and each look out of its limits gives its word.
- `codes_keep_their_words`: A design has every word of a mail with a code once, readable, and no other text.
- `nothing_typed_is_html`: Tags and quotes in values stay text, a value isn't read for names again.
- `links_stay_with_the_developer`: Where a button may lead, and that a name of a player is nothing to click.
- `mails_have_an_end`: The size of a mail and of its values, and what a link refuses.
- `pictures_are_only_pictures`: A PNG with any byte changed or cut is none, nothing behind its end stays.
- `only_known_headers_go_out`: A letter takes three headers from outside, each as one line, and refuses every other one.
- `names_are_nobody_else`: No address and no sender name looks like us, like a role or like a brand, also with a 0 for an o.
- `a_day_has_its_number`: What a developer may send in a day: the number of the plan, one the admin approved, none after a stop.
- `amazon_knows_the_signature`: The signature of a call to Amazon is the one of AWS's own example, and the one another program makes for a call like ours.

[part 8](../../guide/en/backend-tests/part-8.md#ansekaibackendtestsgame_mail_testcpp-what-may-go-into-a-mail-and-where-it-may-go)

### `docs_search_test.cpp`

- `pages_in_parts`: Where a page is split, which lines are no headings, and the anchors of the docs site.
- `one_heading`: A heading brings what stands below it, by its words or its anchor.
- `questions`: Words, whole sentences, the beginning of a word and names of code lead to the right section, words that say nothing to none.
- `many_parts`: One page has at most three places in an answer, and the answer has a size.
- `pieces`: The piece is around the word, at most 600 bytes, with whole letters at both ends.

[part 8](../../guide/en/backend-tests/part-8.md#ansekaibackendtestsdocs_search_testcpp-the-search-over-the-docs)

### `mail_pictures_test.cpp`

- `pictures_come_back`: What `write_png` writes reads back the same.
- `broken_pictures_are_none`: Files with right sums and wrong content, `read_png` takes none.
- `pictures_get_a_shape`: The middle of a picture, and a picture in a box that keeps its shape.
- `codes_are_right`: A QR code square by square as another library makes it, and texts of every length.
- `codes_can_be_seen`: Every shape, with a logo and without, is dark where a camera looks for it.
- `mails_carry_them`: The pictures of a mail by their names, and values that lead elsewhere are `bad_param`.
- `only_what_a_camera_can_read`: Each wrong field of a QR code, a font, a height and an address gives its word.

[part 8](../../guide/en/backend-tests/part-8.md#ansekaibackendtestsmail_pictures_testcpp-qr-codes-and-pictures-of-mails)

### `http_test.cpp`

- `parses_a_whole_request`: Proves a complete GET request parses to `ParseStatus::Done` and `consumed` equals the full length.
- `reads_the_body`: A POST with `Content-Length: 5` followed by `helloGET`. Proves the body is exactly `hello` and `consumed` is the total minus the 3 extra bytes (`GET`).
- `waits_for_more_bytes`: Proves a cut request line (`GET / HT`) and a body that is shorter than its `Content-Length` give `Incomplete`, not an error.
- `refuses_bad_requests`: Proves these are `Invalid`: no HTTP version (`NOT HTTP`), a path that does not start with `/`, a header line without a colon, a non-number `Content-Length`.
- `refuses_big_requests`: Proves size limits. Data longer than `ansekai::http::kMaxRequestSize` (16 KiB) with no end of head gives `TooLarge`.
- `reads_connection_close`: Proves `Connection: Close` (capital C, any case) makes `keep_alive()` false.
- `router_finds_handlers_and_errors`: Builds a `Router` with `/ok` (returns body `fine`) and `/bad` (throws `std::runtime_error`).
- `writes_the_head`: Proves `response_head(response, true)` for a default response with body `abc` starts with `HTTP/1.1 200 OK`, has `Content-Length: 3`, has `Connection: keep-alive`, and ends with a blank line (`\r\n\r\n`).
- `refuses_a_huge_body`: Proves a `Content-Length` above `kMaxBodySize` gives `TooLarge` and a size of 0, whatever a signed number would make of it.
- `reads_json_of_a_depth`: Proves `core::parse_json` takes 64 levels and discards 65, counts no brackets inside a text, and that `core::stored_json` gives null for what can't be read.
- `answers_a_head_without_a_body`: Proves the answer to a `HEAD` has no body, for a path that is there and one that isn't.

[part 8](../../guide/en/backend-tests/part-8.md#ansekaibackendtestshttp_testcpp--http-parser-router-and-response-head)

### `limits_test.cpp`

- `networks_match`: Proves `network_contains` for IPv4 (`/8`, `/25`, exact address with no prefix, `/0` matches everything), IPv6 (`/32`), IPv4-mapped IPv6 (`::ffff:1.2.3.9` matches an IPv4 network), and negatives: an IPv6 address never matches an IPv4 network, and garbage text (`not an ip`) is false and does not ...
- `bad_policies_are_refused`: Local lambda `rule(scope, window, max, block)` builds a JSON policy with one rule.
- `block_time_is_kept`: Policy: same-IP scope, window 10 s, max 3, block 60 s. Three requests at second 100 pass (`status == 0`).
- `scopes_count_differently`: Proves `Scope::SameIp` counts per address (two IPs each get their own count) and `Scope::AnyIp` counts all addresses together (the second IP is refused after the first used the only slot).
- `games_do_not_share_counts`: The first argument of `check` is a game key. Proves two games with the same IP and same policy have separate counts.
- `the_window_slides`: Policy: 10 s window, max 4. Four requests at 109.0 pass.
- `lists_win_over_rules`: With an allow list `10.0.0.0/8`, an address inside passes and one outside gets 403 with code `ip_blocked`.
- `a_flood_keeps_blocks`: The big memory-safety test. The limiter keeps tables of IPs; millions of new addresses would fill memory, so it throws old entries away, oldest-unseen first.
- `guesses_count_the_wrong_ones`: `Guesses` counts only wrong tries: ten from one address, then three from each once the account got fifty, and what the owner gives back doesn't free the tries of strangers.
- `lines_are_wide`: `line_of` joins the addresses of one /48.

[part 8](../../guide/en/backend-tests/part-8.md#ansekaibackendtestslimits_testcpp--rate-limiter-and-ip-rules)

### `link_test.cpp`

- `messages_wait_for_their_turn`: Messages of a module that come before their turn wait, 64 KB of them, come out in order, and go when their client says nothing for 10 seconds.
- `a_lost_move_holds_up_nothing`: In a room a call waits 350 ms for a missing message, inputs and pongs don't, and one that comes late runs once.
- `gaps_stay_small`: Gaps, skipped ids and what waits stay few, whatever a client sends.
- `one_lost_input`: Of a thousand inputs only the lost one is missing.
- `a_bad_network`: Hundreds of messages over a network that loses, delays and repeats them each run exactly once.
- `answers_are_kept`: The last 64 answers and 128 KB stay, the newest one always does, also when its id is the smallest, and a session that is gone keeps nothing.
- `the_table_is_shared`: 512 sessions of one address (an IPv6 /64 is one), 20000 of one game, and `remove_game` gives both back.

[part 8](../../guide/en/backend-tests/part-8.md#ansekaibackendtestslink_testcpp--sessions-of-tcp-and-udp-and-their-limits)

### `realtime_test.cpp`

- `test_paths`: Proves `valid_path`: accepts `config/version` and `a.b:c-d_e/1` (letters, digits, `. : - _ /`).
- `test_rules`: Parses JSON rules with a `defaultAccess` and a `paths` map. Proves `access_of(path)`: unlisted path gets the default (`Players`); a rule applies to its path and everything below it (`a` rules `a/z`, and `a/b` rules `a/b/c`, the longest match wins so `a/b` is `Server` even though `a` is `Public`); a ...
- `test_frames`: Proves the WebSocket code: `socket_accept_key` returns the right answer for the example in RFC 6455 (`dGhlIHNhbXBsZSBub25jZQ==` gives `s3pPLMBiTxaQ9kYGzzhZRbK+xOo=`).
- `test_hub`: Single-thread Hub test. `hub.channel(game, callback)` returns a channel; the callback gets the text and a bool.
- `test_hub_threads`: Four threads each make 2000 rounds of: create a channel, subscribe to `a`, publish to `a/b`.

[part 8](../../guide/en/backend-tests/part-8.md#ansekaibackendtestsrealtime_testcpp--realtime-paths-access-rules-websocket-frames-hub)

### `rooms_test.cpp`

- `values_round_trip`: Proves the binary format: A JSON object with text (`Ömer`), ints, a float, an array with a negative and a big number, a bool and null round-trips through `Writer` and `to_json` exactly, and the bytes are shorter than `value.dump()`.
- `reliable_players_get_only_changes`: Room with a reliable viewer (TCP-like). `replica.set(key, bytes)` stages changes; `flush()` commits them; `delta(viewer, time, binary)` makes the packet for that viewer.
- `unreliable_players_resend_until_acked`: Viewer with `reliable = false` (UDP-like, packets may be lost). The first packet is "lost".
- `removals_have_a_size`: What is remembered of removed keys stays small, a player that missed too much gets the whole state.
- `a_removal_reaches_a_player_before_its_ack`: A removal is told also for a key the player didn't ack yet.
- `history_looks_back`: `History(4)` keeps 4 frames (the argument is the frame count; the test shows the oldest kept is 1.25 after frames 0 to 2.25 at 0.25 s).

[part 8](../../guide/en/backend-tests/part-8.md#ansekaibackendtestsrooms_testcpp--wire-format-room-state-replica-hit-check-history)

### `members_test.cpp`

- `writes_end_in_time`, `slow_readers_end_too`, `writes_break_and_arrive`, `reads_end_in_time`, `connects`: The functions of `network/sockets.hpp` end when their time is over, also when the other side takes or gives a byte now and then, notice a side that leaves, and carry everything when nothing goes wrong.
- `answers_have_a_limit`: `http::collect` takes no byte past its limit.
- `headers_stay_one_line`: A line break in the type of a body or in a header starts no other header.
- `members_rest`: Three calls without an answer let a member rest, others go on.
- `older_builds`: `protocol::is_older` by the numbers of two versions, what isn't one is never older.
- `certificates`: A field of a wrong type makes no certificate, and a new certificate is later than the one before it.
- `addresses_stay`: The addresses of a member stay open while the name server doesn't answer, and ten minutes after a change.

[part 8](../../guide/en/backend-tests/part-8.md#ansekaibackendtestsmembers_testcpp--calls-between-members-that-end-in-time)

### `shares_test.cpp`

- `a_second_of_threads`: Who took its second of an `Allowance` waits until it is paid back, three seconds at most; the others don't, and a step that had no turn for long still gets one.
- `code_by_its_bytes`: The `CodeCache` lets go the code that waited longest; code that runs stays with who runs it.
- `compiled_once`: `plugins::compiled` asks for the source once; code that doesn't compile is `nullptr`.
- `names_of_a_plugin`: 256 rpcs are fine, one more can't be published; a version published with more before still runs.
- `ids`: `db::id` writes an id in small letters and turns a text that is none into the one no row has.

[part 8](../../guide/en/backend-tests/part-8.md#ansekaibackendtestsshares_testcpp--what-a-game-takes-of-the-server)

### `thread_pool_test.cpp`

- `lanes_take_turns`: Pool with 1 thread and a queue of 16. The only thread is held busy by a first `flood` job that waits on a gate (a `shared_future`), after signalling that it started.
- `lane_limit`: Pool `(1, 8, 2)`: 1 thread, queue 8, at most 2 waiting jobs per lane. With the thread held, `flood` can queue 2 jobs and the third `submit` returns false; `quiet` still fits, and jobs without a lane until the queue is full.
- `group_limits`: Pool of 4 threads, a group may run 2 jobs and queue 8. Ten lanes of one group fill both, another group still runs at once.
- `lane_threads`: Pool of 4 threads, a lane may run 2 jobs. Another lane of the same group still runs beside a flood of six.

[part 8](../../guide/en/backend-tests/part-8.md#ansekaibackendteststhread_pool_testcpp--fair-thread-pool-with-lanes)

### `tokens_test.cpp`

- `every_type_expires_on_time`: For each token type: valid at time 1999, `Expired` at exactly 2000 and at 9999. So expiry time itself is already expired.
- `zero_never_ends`: Claims with expiry 0: valid even at time 4,000,000,000 for each type. Checking for a different game id gives `Invalid`.
- `other_games_and_changed_tokens_fail`: For each type: wrong game id gives `Invalid`; keys from another `make_token_keys()` give `Invalid`; changing any single character at every 7th position never gives `Valid`.
- `a_forged_old_token_is_invalid`: A token signed by other keys with time 9999 (past expiry) must be `Invalid`, not `Expired`.
- `no_algorithm_tricks`: Takes an EdDSA token and swaps its header for `{"alg":"none","typ":"JWT"}` (base64): `Invalid`.

[part 8](../../guide/en/backend-tests/part-8.md#ansekaibackendteststokens_testcpp--player-tokens-jwt-and-paseto)

