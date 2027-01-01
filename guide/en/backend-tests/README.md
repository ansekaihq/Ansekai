# backend-tests: the tests of the Ansekai backend

## What this module is

`Ansekai/backend/tests` is the test folder of the backend. The backend is the server program called `ansekai` (the game backend: accounts, games, rooms, files, billing and more). This folder holds three kinds of tests. Each kind answers a different question.

1. **Unit tests** (C++, 21 programs next to `CMakeLists.txt`). A unit test calls one function or class and checks the result. There is no server, no database, no network. Example: `passwords_verify()` in `auth_test.cpp` hashes a password and checks that the right password verifies and a wrong one does not.
2. **End-to-end tests, "e2e"** (Python, in `e2e/`). The runner `e2e/__main__.py` starts the real `ansekai` binary against a real PostgreSQL database (and a ScyllaDB container for network usage), starts fake outside services (fake Google, fake Paddle, fake itch.io, fake mail server, fake Amazon SES, fake Discord/Telegram, fake GitHub/stores/AWS), and then talks to the server over HTTP, WebSocket, TCP, UDP and QUIC like a real client. Small Node scripts (`*.mjs`) play the Web SDK. If one check fails, the run prints `FAILED in <test>: <name>` and exits with code 1.
3. **Fuzzers** (C++ with libFuzzer, in `fuzz/`). A fuzzer feeds random bytes to a parser, to the reader of pictures or to the Luau sandbox and checks that nothing crashes, leaks or breaks a rule. They build only with clang and `ANSEKAI_FUZZ=ON`.

Plus small suppression files (`lsan.supp`, `tsan.supp`, `ubsan.supp`) that tell the sanitizers which known third-party findings to ignore, and `ubsan-no-descriptors.supp` for the one server of `test_file_limit` that runs out of descriptors on purpose.

Words used in this module (short, so you do not have to look around):

- **Ansekai**: the game backend (the server program `ansekai`, source in `Ansekai/backend`).
- **Tsunagi**: the io_uring network engine that Ansekai is built on.
- **Kura**: the object store (files) behind the storage module.
- **Kumi**: the visual scripting that the panel compiles into Luau (a small scripting language the server runs in a sandbox).
- **main** and **node**: main is the first server of a fleet; a node is another server that joins the main. **home** is the server where a game lives.
- **room**: a live match between players. **plugin**: Luau code of a game that runs on the server. **loop**: Luau code that runs on a timer.
- **module**: a switchable feature of a game (auth, data, content, storage, rooms, ...). **link**: a direct encrypted TCP or UDP connection of a game client; **Self packet**: the sealed packet format used on a link.
- **world**: a physics scene uploaded from the panel. **sync**: opt-in synchronisation of objects (AnsekaiSync).
- **panel**: the website where developers manage their games. **Paddle**: the payment provider (the tests use a fake one).

## Where it sits in the system

Nothing in the product calls this folder. It only calls the product.

```
developer / CI                       (who calls the tests)
  |  ctest                           -> 23 unit programs + the "e2e" test
  |  python3 tests/e2e <binary>      -> the e2e runner (CI does this one directly)
  |  .github/scripts/backend-ci.sh   -> modes e2e, tsan, asan, fuzz
  v
backend/tests
  |-- unit tests ---- link with ansekai_core (the library of the server code), call its functions
  |-- e2e runner ---- starts the real `ansekai` binary and nodes, then talks to them
  |      |-- fakes: Google, Paddle, itch.io, SMTP, Amazon SES, Discord/Telegram receiver, operations fakes
  |      |-- FaultProxy in front of PostgreSQL and ScyllaDB (can cut them)
  |      |-- real PostgreSQL (psql, createdb, dropdb) and ScyllaDB (cqlsh in docker)
  |      '-- helpers: ansekai_smoke (native SDK build), node scripts (Web SDK), aioquic (WebTransport)
  '-- fuzzers ------ link with ansekai_core and libFuzzer
```

What it calls: the `ansekai` binary and `ansekai_core`; the Web SDK (`SDKs/web`), the native SDK C programs, and the Godot and Unity checks that `native.py` runs; local tools (`psql`, `createdb`, `dropdb`, `openssl`, `docker exec ... cqlsh`, `tc`, `prlimit`, `gdb`).

## Files and where they are explained

Each row links to the part file that explains every function of that file. The parts are in this folder.

| File | What it holds | Part |
|---|---|---|
| `CMakeLists.txt` | registers the unit tests and the e2e test with CTest | [part 1](part-1.md#ansekaibackendtestscmakeliststxt--registers-the-unit-tests-and-the-e2e-test-with-ctest) |
| `auth_test.cpp` | unit tests for passwords, tokens, emails, cookies and the env file | [part 1](part-1.md#ansekaibackendtestsauth_testcpp--unit-tests-for-passwords-tokens-emails-cookies-and-the-env-file) |
| `plans_test.cpp` | unit tests for the plans in memory: order, names, ranges of the limits | [part 1](part-1.md#ansekaibackendtestsplans_testcpp-and-plan_store_testcpp--tests-of-the-plans) |
| `plan_store_test.cpp` | the changes of the plan table on a real database, `e2e/plans.py` runs it | [part 1](part-1.md#ansekaibackendtestsplans_testcpp-and-plan_store_testcpp--tests-of-the-plans) |
| `office_log_test.cpp` | the log of changes step by step on a database of its own, with writers, cuts and stops, `e2e/office_log.py` runs it | [part 7](part-7.md#ansekaibackendtestse2eoffice_logpy--the-log-of-changes-and-the-label-of-a-link) |
| `billing_test.cpp` | unit tests for the money rules of billing | [part 1](part-1.md#ansekaibackendtestsbilling_testcpp--unit-tests-for-the-money-rules-of-billing) |
| `office_test.cpp` | unit tests for which machine is the main and which payment is which charge | [backend-office](../backend-office/README.md) |
| `prices_test.cpp` | unit tests for the prices of the plans: the book, whose a code is, the list of the env file | [part 1](part-1.md#ansekaibackendtestsprices_testcpp--unit-tests-of-the-prices-of-the-plans) |
| `e2e/__main__.py` | the e2e runner: plan, name picking, environment, server start and stop | [part 1](part-1.md#ansekaibackendtestse2e__main__py--the-e2e-runner-plan-name-picking-environment-server-start-and-stop) |
| `e2e/groups.py` | which tests run together at GitHub, and the check that none was forgotten | [part 1](part-1.md#groupspy) |
| `e2e/accounts.py` | e2e tests of panel accounts: sign up, mails, codes, CORS, SQL injection, Google, ordering, profile | [part 1](part-1.md#ansekaibackendtestse2eaccountspy--e2e-tests-of-panel-accounts-sign-up-mails-codes-cors-sql-injection-google-ordering-profile) |
| `e2e/alerts.py` | e2e tests of /api/health, alert channels (Discord, Telegram, email), the node watchdog and Telegram linking | [part 1](part-1.md#ansekaibackendtestse2ealertspy--e2e-tests-of-apihealth-alert-channels-discord-telegram-email-the-node-watchdog-and-telegram-linking) |
| `e2e/billing.py` | e2e tests of plans paid through a fake Paddle: checkout, webhook, cancel, overage charges, balance, trials, prices | [part 1](part-1.md#ansekaibackendtestse2ebillingpy--e2e-tests-of-plans-paid-through-a-fake-paddle-checkout-webhook-cancel-overage-charges-balance-trials-prices) |
| `e2e/clients.py` | test clients: sealed TCP and UDP links, WebSocket client, ML-KEM helper, limit helpers | [part 1](part-1.md#ansekaibackendtestse2eclientspy--test-clients-sealed-tcp-and-udp-links-websocket-client-ml-kem-helper-limit-helpers) |
| `e2e/harness.py` | shared base for every e2e file | [part 2](part-2.md#ansekaibackendtestse2eharnesspy--shared-base-for-every-e2e-file) |
| `e2e/connections.py` | TLS, TCP/UDP links, limits, exclusive connections | [part 2](part-2.md#ansekaibackendtestse2econnectionspy--tls-tcpudp-links-limits-exclusive-connections) |
| `e2e/content.py` | localization texts and remote config | [part 2](part-2.md#ansekaibackendtestse2econtentpy--localization-texts-and-remote-config) |
| `e2e/faultproxy.py` | a TCP proxy that can break a line | [part 2](part-2.md#ansekaibackendtestse2efaultproxypy--a-tcp-proxy-that-can-break-a-line) |
| `e2e/faults.py` | the databases, disk, descriptors and processes fail while the server runs | [part 2](part-2.md#ansekaibackendtestse2efaultspy--the-databases-disk-descriptors-and-processes-fail-while-the-server-runs) |
| `e2e/fuzz.py` | random hostile requests | [part 2](part-2.md#ansekaibackendtestse2efuzzpy--random-hostile-requests) |
| `e2e/game_mail.py` | mail accounts of games, codes of players, templates, QR codes and pictures, choices and the queue | [part 2](part-2.md#ansekaibackendtestse2egame_mailpy-mails-of-games-to-their-players) |
| `e2e/mailserver.py` | a mail server of a customer with every bad habit one may have | [part 2](part-2.md#ansekaibackendtestse2emailserverpy-a-mail-server-with-bad-habits) |
| `e2e/ready_mail.py` | addresses of ours for the mails of games: the check, names, testers, limits, trouble with Amazon, nodes | [part 2](part-2.md#ansekaibackendtestse2eready_mailpy-mails-from-addresses-of-ours) |
| `e2e/amazon.py` | an Amazon SES of the tests, with tenants and the queue | [part 2](part-2.md#ansekaibackendtestse2eamazonpy-an-amazon-ses-of-the-tests) |
| `e2e/games.py` | games, modules, players, SDK access | [part 2](part-2.md#ansekaibackendtestse2egamespy--games-modules-players-sdk-access) |
| `e2e/jams.py` | game jams: codes, places, limits and their end, sign up with a code, gifts, nodes | [part 7](part-7.md#ansekaibackendtestse2ejamspy--game-jams) |
| `e2e/plans.py` | plans of the admin: the page Plans, codes of Paddle, checkouts, the import, their limits on the main and on nodes, everyone unlimited | [part 7](part-7.md#ansekaibackendtestse2eplanspy--plans-of-the-admin) |
| `e2e/kumi.mjs` | Node bridge to the panel's Kumi compiler | [part 2](part-2.md#ansekaibackendtestse2ekumimjs--node-bridge-to-the-panels-kumi-compiler) |
| `e2e/office_log.py` | the log of changes: undo, what must not come back, an older release, a full disk, a backup; and where an account came from | [part 7](part-7.md#ansekaibackendtestse2eoffice_logpy--the-log-of-changes-and-the-label-of-a-link) |
| `e2e/kumi.py` | Kumi graphs saved, published and run | [part 2](part-2.md#ansekaibackendtestse2ekumipy--kumi-graphs-saved-published-and-run) |
| `e2e/latency.py` | rooms on far nodes with a slow network, and node failures | [part 3](part-3.md#ansekaibackendtestse2elatencypy--rooms-on-far-nodes-with-a-slow-network-and-node-failures) |
| `e2e/load.py` | room load test driver | [part 3](part-3.md#ansekaibackendtestse2eloadpy--room-load-test-driver) |
| `e2e/load_room.mjs` | one bot process for `load.py` | [part 3](part-3.md#ansekaibackendtestse2eload_roommjs--one-bot-process-for-loadpy) |
| `e2e/members.py` | a member the test plays: wrong answers, no reading, wrong gossip, taken out | [part 4](part-4.md#ansekaibackendtestse2ememberspy--a-member-that-is-broken-or-in-wrong-hands) |
| `e2e/metrics.py` | graphs and Prometheus `/metrics` | [part 3](part-3.md#ansekaibackendtestse2emetricspy--graphs-and-prometheus-metrics) |
| `e2e/native.py` | native SDK, Godot and Unity end-to-end tests | [part 3](part-3.md#ansekaibackendtestse2enativepy--native-sdk-godot-and-unity-end-to-end-tests) |
| `e2e/network.py` | members, gossip, rooms across servers, quotas, holds, releases, rollouts | [part 4](part-4.md#ansekaibackendtestse2enetworkpy--members-gossip-rooms-across-servers-quotas-holds-releases-rollouts) |
| `e2e/way_back.py` | the files of players in the locked copies, and two machines that are one server | [part 4](part-4.md#ansekaibackendtestse2eway_backpy--what-a-server-needs-to-come-back-on-another-machine) |
| `e2e/new_games.py` | which servers take new games, and a game that is made while one is switched off | [part 4](part-4.md#ansekaibackendtestse2enew_gamespy--which-servers-take-new-games) |
| `e2e/office.py` | a main that comes back out of a copy, and the old one that wakes up | [part 4](part-4.md#ansekaibackendtestse2eofficepy--a-main-that-comes-back-out-of-a-copy) |
| `e2e/oauth.py` | OAuth 2.1 and the MCP server | [part 4](part-4.md#ansekaibackendtestse2eoauthpy--oauth-21-and-the-mcp-server) |
| `e2e/operations.py` | the admin Operations page with a fake outside world | [part 4](part-4.md#ansekaibackendtestse2eoperationspy--the-admin-operations-page-with-a-fake-outside-world) |
| `e2e/players.py` | tokens, guests, Google, guest cleanup, player list and actions, Player Data | [part 4](part-4.md#ansekaibackendtestse2eplayerspy--tokens-guests-google-guest-cleanup-player-list-and-actions-player-data) |
| `e2e/realtime.py` | the Realtime Database and the changes it pushes | [part 5](part-5.md#ansekaibackendtestse2erealtimepy--the-realtime-database-and-the-changes-it-pushes) |
| `e2e/rooms.py` | rooms, templates, matching, lag compensation, state formats, WebTransport | [part 5](part-5.md#ansekaibackendtestse2eroomspy--rooms-templates-matching-lag-compensation-state-formats-webtransport) |
| `e2e/sdk_cubes.mjs` | two Web SDK players play Cube Party | [part 5](part-5.md#ansekaibackendtestse2esdk_cubesmjs--two-web-sdk-players-play-cube-party) |
| `e2e/sdk_files.mjs` | Web SDK file transfer on the storage road | [part 5](part-5.md#ansekaibackendtestse2esdk_filesmjs--web-sdk-file-transfer-on-the-storage-road) |
| `e2e/sdk_fps.mjs` | two players play the FPS example | [part 5](part-5.md#ansekaibackendtestse2esdk_fpsmjs--two-players-play-the-fps-example) |
| `e2e/sdk_room.mjs` | the Web SDK inside a room, prints what it saw | [part 5](part-5.md#ansekaibackendtestse2esdk_roommjs--the-web-sdk-inside-a-room-prints-what-it-saw) |
| `e2e/sdk_sync.mjs` | synced objects of the Web SDK | [part 5](part-5.md#ansekaibackendtestse2esdk_syncmjs--synced-objects-of-the-web-sdk) |
| `e2e/admin_gate.py` | the gate of the admin side: opening it, the codes of critical actions, the table, every kind of mail | [part 5](part-5.md#ansekaibackendtestse2eadmin_gatepy--the-gate-of-the-admin-side) |
| `e2e/security.py` | second factor, rate limits and slow-client defences | [part 5](part-5.md#ansekaibackendtestse2esecuritypy--second-factor-rate-limits-and-slow-client-defences) |
| `e2e/server_code.py` | tests for plugins, loops, physics, hostile code, plugin settings, deploy keys and the CLI | [part 6](part-6.md#ansekaibackendtestse2eserver_codepy--tests-for-plugins-loops-physics-hostile-code-plugin-settings-deploy-keys-and-the-cli) |
| `e2e/storage.py` | tests for files (storage module) and cache | [part 6](part-6.md#ansekaibackendtestse2estoragepy--tests-for-files-storage-module-and-cache) |
| `e2e/soak.py` | hours of steady mixed traffic with leak watching | [part 6](part-6.md#ansekaibackendtestse2esoakpy--hours-of-steady-mixed-traffic-with-leak-watching) |
| `e2e/stress.py` | 64 clients on kept connections, no request may hang | [part 6](part-6.md#ansekaibackendtestse2estresspy--64-clients-on-kept-connections-no-request-may-hang) |
| `e2e/sync.py` | tests of synced objects (moves, cheating, server-owned objects, interest, SDK) | [part 7](part-7.md#ansekaibackendtestse2esyncpy--tests-of-synced-objects-moves-cheating-server-owned-objects-interest-sdk) |
| `e2e/usage.py` | usage numbers and the storage wall | [part 7](part-7.md#ansekaibackendtestse2eusagepy--usage-numbers-and-the-storage-wall) |
| `e2e/shares.py` | use over many servers without ScyllaDB | [part 7](part-7.md#ansekaibackendtestse2esharespy--use-over-many-servers-without-scylladb) |
| `e2e/website.py` | the site: setup, admin side, scenes of the landing, docs, status, pre-registration, numbers | [part 7](part-7.md#ansekaibackendtestse2ewebsitepy--the-site-setup-admin-side-docs-status-pre-registration-numbers) |
| `e2e/wire.py` | the binary format of rooms, and QUIC varints, as a client writes them | [part 7](part-7.md#ansekaibackendtestse2ewirepy--the-binary-format-of-rooms-and-quic-varints-as-a-client-writes-them) |
| `e2e/worlds.py` | world files, uploads, versions, and rooms with worlds | [part 7](part-7.md#ansekaibackendtestse2eworldspy--world-files-uploads-versions-and-rooms-with-worlds) |
| `fuzz/CMakeLists.txt` | how the fuzzers are built | [part 7](part-7.md#ansekaibackendtestsfuzzcmakeliststxt--how-the-fuzzers-are-built) |
| `fuzz/check.hpp` | the `FUZZ_CHECK` macro | [part 7](part-7.md#ansekaibackendtestsfuzzcheckhpp--the-fuzz_check-macro) |
| `fuzz/http_request_fuzz.cpp` | fuzzes the HTTP request parser | [part 7](part-7.md#ansekaibackendtestsfuzzhttp_request_fuzzcpp--fuzzes-the-http-request-parser) |
| `fuzz/luau_fuzz.cpp` | fuzzes the Luau sandbox with any code | [part 7](part-7.md#ansekaibackendtestsfuzzluau_fuzzcpp--fuzzes-the-luau-sandbox-with-any-code) |
| `fuzz/machine.hpp` | shared loop runner of the code fuzzers | [part 7](part-7.md#ansekaibackendtestsfuzzmachinehpp--shared-loop-runner-of-the-code-fuzzers) |
| `fuzz/physics_fuzz.cpp` | fuzzes the physics API of game code | [part 7](part-7.md#ansekaibackendtestsfuzzphysics_fuzzcpp--fuzzes-the-physics-api-of-game-code) |
| `fuzz/picture_fuzz.cpp` | fuzzes the pictures of mails | [part 7](part-7.md#ansekaibackendtestsfuzzpicture_fuzzcpp--fuzzes-the-pictures-of-mails) |
| `fuzz/websocket_fuzz.cpp` | fuzzes the WebSocket frame reader | [part 7](part-7.md#ansekaibackendtestsfuzzwebsocket_fuzzcpp--fuzzes-the-websocket-frame-reader) |
| `fuzz/wire_fuzz.cpp` | fuzzes the room binary format reader and writer | [part 7](part-7.md#ansekaibackendtestsfuzzwire_fuzzcpp--fuzzes-the-room-binary-format-reader-and-writer) |
| `fuzz/world_fuzz.cpp` | fuzzes the world file reader | [part 7](part-7.md#ansekaibackendtestsfuzzworld_fuzzcpp--fuzzes-the-world-file-reader) |
| `fuzz/seeds/luau/*.luau` | starter scripts for `luau_fuzz` | [part 7](part-7.md#ansekaibackendtestsfuzzseedsluauluau--starter-scripts-for-luau_fuzz) |
| `cache_test.cpp` | what goes when the cache gets smaller | [part 8](part-8.md#ansekaibackendtestscache_testcpp--what-goes-when-the-cache-gets-smaller) |
| `code_test.cpp` | code, bodies and steps that end in time | [part 8](part-8.md#ansekaibackendtestscode_testcpp--code-bodies-and-steps-that-end-in-time) |
| `crashes_test.cpp` | code the server died with | [part 8](part-8.md#ansekaibackendtestscrashes_testcpp--code-the-server-died-with) |
| `critical_test.cpp` | unit tests for the table of critical admin actions: a route nobody decided about, and texts of a request in quotes | [`site`, how it is tested](../../../backend/src/site/ARCHITECTURE.md) |
| `docs_search_test.cpp` | the search over the docs | [part 8](part-8.md#ansekaibackendtestsdocs_search_testcpp-the-search-over-the-docs) |
| `game_mail_test.cpp` | what may go into a mail of a game and where a connection may go | [part 8](part-8.md#ansekaibackendtestsgame_mail_testcpp-what-may-go-into-a-mail-and-where-it-may-go) |
| `http_test.cpp` | HTTP parser, router and response head | [part 8](part-8.md#ansekaibackendtestshttp_testcpp--http-parser-router-and-response-head) |
| `limits_test.cpp` | rate limiter and IP rules | [part 8](part-8.md#ansekaibackendtestslimits_testcpp--rate-limiter-and-ip-rules) |
| `link_test.cpp` | sessions of TCP and UDP and their limits | [part 8](part-8.md#ansekaibackendtestslink_testcpp--sessions-of-tcp-and-udp-and-their-limits) |
| `mail_pictures_test.cpp` | QR codes, cut pictures, fonts and pictures from an address | [part 8](part-8.md#ansekaibackendtestsmail_pictures_testcpp-qr-codes-and-pictures-of-mails) |
| `members_test.cpp` | waits between members that end in time, certificates, headers, open addresses | [part 8](part-8.md#ansekaibackendtestsmembers_testcpp--calls-between-members-that-end-in-time) |
| `realtime_test.cpp` | realtime paths, access rules, WebSocket frames, Hub | [part 8](part-8.md#ansekaibackendtestsrealtime_testcpp--realtime-paths-access-rules-websocket-frames-hub) |
| `rooms_test.cpp` | wire format, room state replica, hit-check history | [part 8](part-8.md#ansekaibackendtestsrooms_testcpp--wire-format-room-state-replica-hit-check-history) |
| `shares_test.cpp` | time of a game on the threads, the cache of compiled code, ids | [part 8](part-8.md#ansekaibackendtestsshares_testcpp--what-a-game-takes-of-the-server) |
| `thread_pool_test.cpp` | fair thread pool with lanes | [part 8](part-8.md#ansekaibackendteststhread_pool_testcpp--fair-thread-pool-with-lanes) |
| `tokens_test.cpp` | player tokens (JWT and PASETO) | [part 8](part-8.md#ansekaibackendteststokens_testcpp--player-tokens-jwt-and-paseto) |
| `lsan.supp`, `tsan.supp`, `ubsan.supp`, `ubsan-no-descriptors.supp` | Sanitizer suppression lists (leak, thread, undefined behaviour), read by `backend-ci.sh`; the last one only by `test_file_limit` | (no part file: tiny, see the files; they are summarised in [ARCHITECTURE](../../../backend/tests/ARCHITECTURE.md)) |

For a list of every test function with one line about what it proves, see the end of [ARCHITECTURE.md](../../../backend/tests/ARCHITECTURE.md#test-catalog).

## Key concepts

- **One failed check stops the whole e2e run.** `check(condition, name)` in `e2e/harness.py` prints `FAILED in <test>: <name>` and calls `sys.exit(1)`. A test is a list of claims; the first false claim ends everything. Details: [part 2, harness](part-2.md#ansekaibackendtestse2eharnesspy--shared-base-for-every-e2e-file).
- **The plan has an order.** `PLAN` in `e2e/__main__.py` is a list of `Step(suite, test, gives, needs, named)`. Order matters because later tests reuse state of earlier ones. `named=True` steps (fuzz, soak, load, latency, stress) run only when you name them. See [part 1, the runner](part-1.md#ansekaibackendtestse2e__main__py--the-e2e-runner-plan-name-picking-environment-server-start-and-stop).
- **Two identities.** The *owner* (a panel session cookie, talks to `/api/game/...`) and the *player* (the game key in header `X-Ansekai-Key` plus a bearer token, talks to `/api/realtime/...`, `/api/rooms/...`).
- **Fakes, not real services.** Google, Paddle, SMTP, Amazon SES, Discord/Telegram, GitHub/npm/stores/AWS are small fake servers inside the tests. Nothing reaches the real outside world.
- **Fault injection.** The server reaches PostgreSQL and ScyllaDB through `FaultProxy` (modes `up`, `down`, `hang`), so tests can break the databases without stopping them. See [part 2, faultproxy](part-2.md#ansekaibackendtestse2efaultproxypy--a-tcp-proxy-that-can-break-a-line).
- **Sanitizers and fuzzers.** The same e2e run is repeated under ThreadSanitizer and AddressSanitizer + UndefinedBehaviorSanitizer by CI. Fuzzers run nightly.

## Reading order for a newcomer

1. This file, then [ARCHITECTURE.md](../../../backend/tests/ARCHITECTURE.md) (the big picture).
2. [Part 8](part-8.md): the small C++ unit tests (`cache_test`, `code_test`, `crashes_test`, `docs_search_test`, `game_mail_test`, `http_test`, `limits_test`, `link_test`, `mail_pictures_test`, `members_test`, `realtime_test`, `rooms_test`, `shares_test`, `thread_pool_test`, `tokens_test`). They need no setup and are the easiest to read.
3. [Part 1](part-1.md): CMake wiring, `auth_test`, `billing_test`, then the e2e runner, accounts, alerts, billing and the test clients.
4. [Part 2](part-2.md): `harness.py` (the toolbox every e2e file uses), connections, content, fault tests, mails of games, games, Kumi.
5. [Part 4](part-4.md), [part 5](part-5.md), [part 6](part-6.md), [part 3](part-3.md), [part 7](part-7.md): the rest of the e2e suites (network, OAuth/MCP, players, realtime, rooms, security, plugins, storage, soak, stress, native SDKs, latency, load, sync, website, worlds). Read the ones for the area you work on.
6. [Part 7](part-7.md), the last section: the fuzzers.
