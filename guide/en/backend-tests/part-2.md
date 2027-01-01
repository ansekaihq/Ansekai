# backend-tests — part 2: e2e tests for links, content, faults, fuzz, games, Kumi, and the harness

## What this part is

Ansekai is a game backend: a C++ server that gives game developers accounts, player login, data storage, rooms, plugins and more. Tsunagi is its io_uring network engine. "main" is the first server process; a "node" is another server that joins main, and "home" is the node a game lives on. These files are the **end-to-end (e2e) tests** written in Python. They start the real server binary, talk to it over the real network (HTTP, HTTPS, TCP, UDP, WebSocket) and check the answers. They live in `Ansekai/backend/tests/e2e/`.

This part covers thirteen files: the shared base (`harness.py`), tests of the player link and limits (`connections.py`), content (`content.py`), games and players (`games.py`), Kumi graphs (`kumi.py`, `kumi.mjs`), failure tests (`faults.py`, `faultproxy.py`), a random-request attacker (`fuzz.py`) and the mails of games (`game_mail.py`, `mailserver.py`, and for addresses of ours `ready_mail.py`, `amazon.py`). Words used below: a **link** is a direct encrypted TCP or UDP channel between a game client and the server, opened over HTTPS first; a **module** is one feature of a game (auth, data, content...) that has its own settings (mode, delivery, encryption, key exchange, limits); a **plugin** is Luau code that runs on the server; **Kumi** is the visual scripting that draws a graph and compiles it to Luau; a **room** is a live match on the server; a **loop** is a plugin that runs on a timer; **Kura** is the object store (files).

Every test function here returns nothing. On a bad result it calls `check(False, name)` which prints `FAILED in <test>: <name>` and exits the whole run with status 1. So one failing check stops everything.

## How it works from start to finish

The runner is `__main__.py` (another file, not in this part). It builds a list of `Step(module, function)` entries and runs them in order. The order matters because later tests reuse state of earlier ones. Callers found by grep:

```
__main__.py
  start fake Google (FakeGoogle), fake SMTP (FakeSmtp), fake Amazon (FakeAmazon)
  proxies["database"] = FaultProxy(4117 -> 5432 PostgreSQL)
  proxies["scylla"]   = FaultProxy(4118 -> ScyllaDB)
  server binary runs, talks to the DB through those proxies
  Step games.test_games, test_game_limit_race, test_modules, test_players
  Step connections.test_tls, test_links, test_link_new_address, test_limits
  Step games.test_sdk_access
  Step connections.test_exclusive_connections
  Step content.test_content, test_content_module, test_content_storage
  Step game_mail.test_game_mail_*   (beside content, test_game_mail_nodes with the network tests)
  Step ready_mail.test_ready_mail_* (after them, test_ready_mail_nodes with the network tests)
  Step kumi.test_kumi
  Step faults.test_database_outage, test_slow_statement, test_refused_upload, test_scylla_outage, test_silent_player, test_main_restart_keeps_regions,
       test_start_waits_for_database, test_migrations_wait, test_file_limit
  Step fuzz.test_network_fuzz   (only when named: "... fuzz")
  Step faults.test_disk_full, then faults.test_main_crash  (last: main becomes another process)
```

Typical shape of one test: make an account (`new_account`), give it a plan (`give_plan`), create a game (`create_game`), read its API key (`game_detail(...)["apiKey"]`), then call the server with the key in header `X-Ansekai-Key` and compare statuses.

## Files

### `Ansekai/backend/tests/e2e/harness.py` — shared base for every e2e file

This is the toolbox. Other test files do `from harness import *`. It holds the port numbers, two fake outside servers (Google and SMTP mail), the HTTP caller `call`, account and game helpers, SQL helpers, and the functions that start extra nodes. It starts nothing by itself. The top of the file only has imports (base64, hashlib, ssl, subprocess, `cryptography` ciphers and so on).

#### Ports and constants

- `SLOT` (env `E2E_SLOT`, default 0) and `SUFFIX` (empty, or `_1`, `_2` ...): runs side by side each take a slot of their own. `PORT` is `4100 + 100 * SLOT` and every other port of the suites is counted from it, the databases, the keyspace and the key file end with the suffix. The numbers in this guide are those of slot 0.
- `PORT` 4100 main HTTP. `GOOGLE_PORT` 4101 fake Google. `TLS_PORT` 4102 HTTPS. `TCP_PORT` 4103 and `UDP_PORT` 4104 link ports. `GOSSIP_PORT` 4105 member gossip. `SMTP_PORT` 4106 fake mail server. `PEER_PORT` 4107 member-to-member calls (TCP and QUIC). `PADDLE_PORT` 4108 fake Paddle (payments never reach the real one). `DATABASE_PROXY_PORT` 4117 and `SCYLLA_PROXY_PORT` 4118: the server reaches PostgreSQL and ScyllaDB through proxies so fault tests can break them.
- `proxies`: dict filled by the runner with `"database"` and `"scylla"` `FaultProxy` objects.
- `SCYLLA_PORT` (env `E2E_SCYLLA_PORT`, default 9142), `SCYLLA_CONTAINER` (env `E2E_SCYLLA_CONTAINER`, default `ansekai-scylla-dev`), `SCYLLA_KEYSPACE` = `ansekai_test` plus `SUFFIX`, `WITH_SCYLLA` (false when env `E2E_NO_SCYLLA` is set). Env `E2E_SCYLLA_LOGIN` (`user:password`) is for a cluster that asks for a login: `cql` uses it and `test_scylla_login` runs.
- `BASE` = `http://127.0.0.1:4100`, `SECURE_BASE` = `https://127.0.0.1:4102`, `PUBLIC` = `http://public.test`.
- `FRONTEND_SECRET` and `PANEL`: headers `X-Ansekai-Frontend` and `X-Ansekai-Client: 127.0.0.1`. The server only trusts the visitor address when the frontend secret is right, so every call sends them by default (a test speaks "as the panel of this machine").
- `SETUP_TOKEN`: the setup code of the main, what `install.sh` would print. `SECRET_KEY`: the key file the secrets of `site_settings` are locked with (`ansekai-e2e-secret.key` in the temp folder, with `SUFFIX`).
- `MAIN_NAME` = `BASE`: members are known by the address they are reached at. `DATABASE` = `ansekai_test` plus `SUFFIX`. `ADMIN` = psql args for user postgres on localhost. `CLIENT_ID` = `test-client`. `google_claims`: dict a test fills with the claims the fake Google puts in an ID token.
- `NODE_DATABASES`: three database names, `ansekai_test_node1..3` (`SUFFIX` before `_node`), one per test node.
- `server_environment`: dict of environment variables the main was started with (the runner fills it); reused to restart main or to start nodes.
- `nodes`: list of node processes started by tests, so they can be stopped if a test fails.
- `running`: `{"test": ""}`, the name of the test running now. `check` prints it.
- `server_process`: dict with `pid` and `process` of main; the soak, `alive()` and `restart_main` read it.
- `GOOGLE_KID`, `google_keys`, `google_key_fetches`: the fake Google key id, its RSA keys by name, and the times the keys were fetched.
- `mails`, `mails_lock`, `heartbeats`: list of mails the fake SMTP kept, its lock, and the list of heartbeat paths the fake server received.
- `tls_context`: an SSL context with verification off (the test certificate is self-made).
- `opener`: urllib opener that never follows redirects.

#### `jwt(claims)`
Builds a fake unsigned token `e30.<payload>.signature`. Used by `FakeGoogle.do_POST` as the old-style token answer.

#### `b64url_encode(data)`
Base64url without padding. Used by the Google helpers.

#### `google_key(name=GOOGLE_KID)`
Makes (once, then caches in `google_keys`) a 2048-bit RSA key for the fake Google. Imports lazily because key generation is slow.

#### `google_id_token(claims, kid, signer, alg)`
Signs a real RS256 JWT with the key of `kid` (or `signer`). Tests pass other keys or `alg="HS256"` to prove the server rejects bad tokens. Caller: `players.py`.

#### `google_certs()`
Returns the JSON key set (JWKS) of the fake Google as bytes (`n` and `e` of the public key). Served by `FakeGoogle` at `/certs`.

#### `class FakeSmtp(socketserver.StreamRequestHandler)`
A tiny SMTP server. `reply(line)` writes a line. `handle()` answers EHLO/HELO, RCPT, DATA, QUIT and says "250 OK" to anything else. On DATA it reads until `\r\n.\r\n`, parses the message and appends `{to, kind, subject, message}` to `mails` under `mails_lock`. `kind` comes from header `X-Ansekai-Mail`. Started by `__main__.py` on `SMTP_PORT`.

#### `mail_to(address, kind, seconds=10)`
Polls `mails` every 0.2 s up to `seconds` for a mail to `address` of `kind`; returns the newest or `None`. The server sends mail from an outbox every few seconds, so polling is needed.

#### `mail_text(mail)`
Returns the plain text body of a kept mail.

#### `class FakeGoogle(http.server.BaseHTTPRequestHandler)`
Fake Google. `do_GET`: paths starting `/heartbeat` are recorded in `heartbeats`; `/certs` records the time in `google_key_fetches` and answers the key set with `Cache-Control: max-age=3600`; anything else 200 empty. `do_POST`: the OAuth code exchange; only `code=good` and `client_secret=test-secret` work, else 400; answers an `id_token` from `jwt(google_claims)`. `log_message` is silenced.

#### `class NoRedirect`
`redirect_request` returns `None`, so redirects are seen as answers, not followed.

#### `raw_call(method, path, body, headers)`
A request with a body as it is, for bytes and for what no JSON writer makes, like a text with thousands of open brackets. Goes to `PORT` with the headers of the panel and returns status, headers and the raw body.

#### `call(method, path, body, cookie, content_type, extra, base)`
The main HTTP helper. Returns `(status, headers, text)`. JSON-encodes `body` (empty bytes for POST with no body). Adds `Content-Type`, the `Cookie` if given, then `PANEL` headers, then `extra` (so `extra` can override `PANEL`). Uses the HTTPS opener when `base == SECURE_BASE`. Timeout 5 s. An `HTTPError` is returned as a normal answer. A timeout, `RemoteDisconnected`, reset or `URLError` calls `dump_stacks` and re-raises. Used by nearly every test.

#### `session_cookie(headers)`
Finds `ansekai_session=<hex>` in the `Set-Cookie` headers and returns `name=value`.

#### `dump_stacks(what)`
When a request got no answer: once per run, if `gdb` exists and main's pid is known, it runs `gdb -p <pid> -batch ... thread apply all bt` and writes all thread stacks to `ansekai-stacks-<pid>.txt` (folder `E2E_STACKS` or the temp dir). Reason: a hung server dies with the run, so this is the only chance to see where it waits. Sets `server_process["dumped"]`.

#### `check(condition, name)`
The assertion. If false: prints `FAILED in <running test>: <name>` and `sys.exit(1)`.

#### `wait_for_server(port=PORT)`
Asks `/api/hello` up to 1200 times (0.05 s apart) until any answer comes; fails the run with "server starts" if none does. A connection alone doesn't count: the port of a server that just ended takes one for a few milliseconds more.

#### `code_mails(address, kind)`
Returns all kept mails for an address and kind.

#### `new_code(address, kind, before, seconds=10)`
Waits until there are more than `before` mails of that kind, then pulls the code (two groups of four letters like `K7QM 4TXP`) from the newest one, without the space. Old codes do not count. Fails if none arrives.

#### `with_code(path, body, kind, extra, base)`
Models the two-step flow of the panel: step one mails a code and returns 202 with a `code.ticket`; step two posts `{ticket, code}` to `path + "/code"`. If the first answer is not 202 with a code, it returns that answer as is.

#### `sign_up(body, extra, base)` / `sign_in(body, extra, base)`
Wrappers of `with_code` for `/api/auth/register` (mail kind `sign_up_code`, adds `acceptTerms: True` like the panel's terms box) and `/api/auth/login` (`sign_in_code`).

#### `new_account(email)`
Signs up with password `a good password`, checks 201, returns the session cookie.

#### `give_plan(cookie, plan)`
Payments live on a frontend page, so tests set a plan straight in PostgreSQL: `UPDATE users SET plan=..., account_revision = account_revision + 1` (the revision bump makes the server notice). Always returns 200.

#### `create_game(cookie, name)` / `game_detail(cookie, game_id)`
POST `/api/games`; GET `/api/game?id=` and return the `game` object.

#### `set_auth(owner, game_id, **settings)`
Saves the `auth` module settings (defaults: mode http, delivery reliable, encryption chacha20_poly1305, keyExchange tls, overridden by `settings`) and checks 200.

#### `sql_count(text)`
Runs psql on the main database, returns stripped stdout. Despite the name it returns any single value.

#### `stop_nodes()`
Terminates and waits every process in `nodes`, clears the list.

#### `class Names`
Names that lead where the test says, from one moment to the next: `lead(name, ip)`. glibc reads `/etc/hosts` for every lookup, so the servers get a file of their own in its place: `before` is the command in front of the server (`unshare` with a mount of its own). Root in a container writes the real file, and `close()` puts back what stood there.
#### `start_node(index, wait=True, before=(), **values)`
Starts another server (the "node") on its own ports (`PORT + 10*(index+1)`, plus 3 for TCP, 4 UDP, 5 gossip, 6 peer), drops and recreates its database, uses a temp folder for storage, cache, update and members file, `ANSEKAI_TLS_CERT` and `ANSEKAI_SETUP_TOKEN` empty, `ANSEKAI_UPDATE_EMPTY=2`, plus `values` as env overrides. Uses `sys.argv[1]` as the binary. Attaches `files` and `environment` to the process object. Returns `(process, url)`. With `wait=False` returns while it still starts.

#### `join_code(admin, path, name="")`
Makes a code for one new server with `POST /api/admin/network/invite` (expects 201) and returns its text. It is good once. A `name` makes it good for that address only.

#### `forget_member(admin, path, name)`
Makes a test node name reusable: marks games homed there as deleted and stopped in SQL, calls `/api/admin/network/remove` with `forget: True`, and returns a `join_code` for the new server of that name. Callers: `alerts.py`, `latency.py`.

#### `wait_for_node(port)`
Polls `/api/site` until 200 (an open port is not enough).

#### `stop_node(process)`
Terminate and wait.

#### `sql(database, text)`
psql `-tAc`; raises `RuntimeError` with stderr when psql fails. The answer goes through `unlocked`.

#### `unlocked(value)`
A value that starts with `enc1:` is a secret of `site_settings` the server locked: it is opened with AESGCM under the key file of the tests (`SECRET_KEY`, `ANSEKAI_SECRET_KEY_FILE` of the servers). Tests that play a member or forge a ticket need the plain key. Any other value comes back as it is.

#### `node_sql(text)` / `main_sql(text)`
`sql` on the first node database / on the main database.

#### `cql(statement)`
Runs `cqlsh -e` inside the ScyllaDB docker container, with `-u` and `-p` when `E2E_SCYLLA_LOGIN` is set; returns stdout; raises on failure. In a run without ScyllaDB (`E2E_NO_SCYLLA`) it fails at once and starts no Docker, so no container of anybody is touched.

#### `scylla_rows(statement)`
Parses the cqlsh table: rows between the dashed line and the `(n rows)` line, split on `|`.

#### `start_node_on(database, index)`
A server on a database that is there already, `start_node` makes an empty one. Returns `(process, url)`.

#### `start_node_again(process, index)`
Starts the same command with the same environment and folder again (a restart of a node). Returns `(process, url)`.

### `Ansekai/backend/tests/e2e/connections.py` — TLS, TCP/UDP links, limits, exclusive connections

Imports everything from `harness`, `clients` (UdpLink, TcpLink, Link, Socket, open_link, kem_link, CliKem, set_limits, rule, udp_from) and `wire`. Those helpers are defined in other files of the module (unclear: their inner details are outside this part). Meaning of the words: **mode** of a module is http, websocket, webtransport, tcp or udp; **delivery** is reliable, reliable_unordered, unreliable, sequenced; **keyExchange** is `tls` or Kyber levels (`ml_kem_512/768/1024`, post-quantum); **exclusive** means "only this mode may reach the module".

#### `test_tls()`
Proves HTTPS works on `TLS_PORT`, a blocking route (sign up) and a session work over HTTPS, `openssl s_client -groups X25519MLKEM768` agrees on the hybrid post-quantum group, and plain text HTTP sent to the TLS port gets no "Hello".

#### `test_links()`
The big link test. Proves in order:
- Every game can open a link over HTTPS (201); over plain HTTP with a UDP module the answer is 403 `tls_required` ("keys never leave without TLS"); no key gives 401.
- HTTP still answers a UDP game but names the real road in header `X-Ansekai-Protocol: udp`.
- A UDP session names the ports and cipher; register, `auth.me`, wrong password (401) and an unknown method (404) work over UDP; the right road adds no `protocol` field.
- A repeated message runs once (answer is cached, second answer equals the first).
- With reliable delivery message 12 sent before 11 still answers in order.
- A replayed packet gets no answer; a flipped byte and a made-up session stay silent; the link survives them.
- Another cipher (`aes_256_gcm`) works; a client with the wrong cipher gets nothing.
- Every cipher (chacha20_poly1305, aes_256_gcm, aes_128_gcm, aes_256_gcm_siv, aes_128_gcm_siv, aria_256_gcm) can log in.
- Every Kyber level: session request without public key gets 400 `invalid_public_key` naming the level; non-hex or wrong-size key gets 400; the ciphertext size is right (768, 1088, 1568 bytes); login works; the TLS-only key without the Kyber secret opens nothing. Kyber also works over TCP.
- TCP: login, session, frames in pieces, a 1 GiB frame length closes the connection.
- A session opened for TCP used on UDP gets 401 with `protocol: tcp`.
- Back to HTTP mode the link answers and names `http`.
Why: this is the whole transport security contract (replay, forgery, order, cipher choice).

#### `test_link_new_address()`
Proves the anti-amplification rule for UDP. If a packet of a real session arrives from a new address, that address gets at most 3 times the bytes of the packet and one probe (kind 4, 16 bytes). Only after the probe is echoed back from that address does it get the whole answer. A 1200-byte value is read at the home address in full. Uses `127.0.0.2` as the "away" address. Why: stops attackers from using the server to flood a victim.

#### `test_limits()`
Per-module limits. Proves validation (unknown scope, empty window, bad address, more than 10 rules, non-object give 400; stranger gets 404; no session gets 401); a rule `N requests per window` blocks with 429 `rate_limited` and `Retry-After`; the block covers the module on all routes, not other games and not the panel; an allow list gives 403 `ip_blocked`, block list wins over allow; the panel still reaches a closed module; behind a proxy the header `X-Ansekai-Client` names the player address and each gets its own limit; the same rules work on UDP (`scope ip` counts addresses apart, `any` counts all together) and on TCP; blocked address gets no link key.

#### `test_exclusive_connections()`
Proves SDK switches and the `exclusive` switch. Covers: new game has SDKs `web, godot, unity, unity-webgl`; only known SDK names are accepted; the header `X-Ansekai-SDK` of a turned-off SDK gets 403 `sdk_off` (any case of the name; native SDK and browsers go on); each of Unity and Unity WebGL has its own switch; `exclusive` must be a boolean; without it every connection answers; with it TCP gets 403 `wrong_connection` with the wanted protocol and the browser list; HTTP stays open while the Web SDK is on; `browser` list rules (only `webtransport`/`websocket`, no duplicates, webtransport always first, missing list keeps the old); with the Web SDK off HTTP is refused too; the panel is never refused; a module without the switch keeps HTTP; `exclusiveIn` delay (max 30 days, no negatives) waits then turns on and says `exclusiveFrom`, turning off forgets it; `exclusive` on `http` shuts TCP.

### `Ansekai/backend/tests/e2e/content.py` — localization texts and remote config

"Content" is a module with texts in many languages and remote config values the panel edits as a draft and publishes as numbered versions; games read the live version with `GET /api/content?language=...`.

#### `test_content()`
Inner helpers: `save(body, cookie)` posts `/api/game/content/save`; `post(route, body, cookie)` posts other content routes; `fetch(language, etag, game_key)` reads the public route with the game key and `If-None-Match`. Proves: empty draft is English with `liveVersion` 0, a game gets 404 before any publish, wrong key 401, publishing an empty draft 409; validation (bad key, bad language, non-text, too long gives 413, int must be whole, unknown type, duplicate or empty language list, default outside list); a refused save keeps nothing; save then publish gives version 1; language fallback (exact, `tr-TR`, `tr_TR`, `pt` to `pt-BR`, unknown and empty to default); a missing text falls back to the default language; config comes with the texts; ETag is 32 chars, same tag gives 304, weak tag downloads again, other language another tag; deleting a language or key; the live version stays until publish; rollback (unknown version 404, string version 400); deleting versions (live one 409, unknown 404, someone else 404) and a deleted number is never reused; the default language moves when it leaves the list.

#### `draft_texts(owner, game_id)`
Helper defined between tests: reads the draft and returns `{key: values}`. Called by `test_content`.

#### `test_content_module()`
Proves content is "a module like the others": defaults (mode http, sdkAccess true, empty limits); only HTTP is allowed (websocket, webtransport, tcp, udp give 400, and `/api/link/session` for it gives 400); a rule stops a flood with 429; block and allow lists give 403 `ip_blocked`; with `sdkAccess` false the game gets 403 `sdk_disabled` but the panel still reads.

#### `test_content_storage()`
Proves content counts against cloud saves storage. The draft and each kept version bundle count in `game_storage.content_bytes` and `users.storage_bytes`; deleting a text frees its bytes; the usage route shows `storage.content`; when the account is full (set by SQL to 1 GB) a growing draft gets 403 `storage_full`, nothing stays, even a small one is refused, a new publish is refused, and the live version stays. A `finally` restores the real bytes.

### `Ansekai/backend/tests/e2e/faultproxy.py` — a TCP proxy that can break a line

One small file. The fault tests do not stop the real database; they put this proxy in between and change its mode. Modes: `up` passes bytes, `down` closes every connection and refuses new ones, `hang` keeps connections and accepts new ones but carries nothing (like a database that stopped answering).

#### `class FaultProxy(port, target_port, target_host="127.0.0.1")`
`__init__` sets `target`, `mode = "up"`, a `lock`, a `connections` list, opens a listening socket (reuse address) on `127.0.0.1:port` and starts a daemon thread running `accept`.
- `set(mode)`: under the lock sets the mode; for `down` also closes both sides of every open pair and clears the list ("a database that went away takes its connections with it").
- `accept()`: loop accepting clients; `down` closes at once; `hang` keeps the client socket open and never reads (the server waits for an answer that never comes); otherwise connects to the target (timeout 5 s, then none), sets `TCP_NODELAY` on both sides (PostgreSQL's small messages would be slowed by Nagle), records the pair and starts a `pump` thread. Ends when the listener closes (`OSError`).
- `pump(client, server)`: `select` with 0.1 s timeout; checks the mode each turn (`down` breaks, `hang` sleeps and passes nothing); copies up to 64 KiB from whichever side is readable to the other; any error or empty read ends it; then closes both and removes the pair from the list.
- `close()`: `set("down")` and closes the listener.

#### `close(sock)` (module function)
`shutdown` then `close`, both wrapped to ignore `OSError`.

### `Ansekai/backend/tests/e2e/faults.py` — the databases, disk, descriptors and processes fail while the server runs

The rule being tested: the server must answer at once that it can't, keep its threads alive, tell systemd it lives, and work again by itself. Imports `alerts` (a test module with a fake alert receiver `alerts.received`, `alerts.waited`, `alerts.ALERTS_PORT`), `latency.Network` and `latency.wait`.

#### Constant `DATABASE_TIMEOUT` = 3
Seconds a query may take before the server gives up. Set through env `ANSEKAI_DATABASE_TIMEOUT` by `environment()`.

#### `environment()`
Returns `{"ANSEKAI_DATABASE_TIMEOUT": "3"}`, the env the runner gives main for this suite (called from the runner side, grep shows no caller in this part; unclear if used by `__main__.py` under another name).

#### `timed(method, path, body, cookie, extra, seconds=60)`
Like `call` but a hanging request is also an answer: returns `(status or None, json body, seconds taken)`. A timeout gives `None`.

#### `alive()`
`os.kill(pid, 0)` on main; true if the process exists.

#### `back(cookie, seconds=15)`
Polls `/api/games` until 200 (first calls after recovery may meet a broken pooled connection). Returns true or false.

#### `alerts_to_discord(admin, path)`
Posts `/api/admin/alerts` with the Discord webhook set to the test alert receiver; clears `alerts.received`. Admin routes need header `X-Ansekai-Admin: <hidden path>`.

#### `player_game(email, name)`
Makes an account, a game with email-password sign ups on, returns `(owner cookie, key header)`.

#### `test_database_outage(admin, path)`
PostgreSQL goes `down`: the panel and a player sign up get 503 `database_unavailable` in under 2 s; `/api/health` gives 503 listing `database` in `failing`; admins hear "Problem: PostgreSQL doesn't answer" on Discord; the server lives. After `up`: it works again alone, "Resolved" is sent, players register. Then `hang`: calls give up after the timeout (503 within timeout + 3 s); 24 threads call at once and health still answers under 10 s (so systemd's watchdog hears); all 24 get 503; recovery works.

#### `test_slow_statement(admin, path)`
A `psql` session holds the table of loops for longer than a statement may take. The call that needs it gets 503 `database_unavailable` after `DATABASE_TIMEOUT`, all other calls get 200 meanwhile, and the same call works afterwards.

#### `test_ended_connections(admin, path)`
Every idle connection of the server is ended like by a PostgreSQL that starts again, three times. The thirty requests right after are served: a thread finds the end of its connection before it uses it, and one that is just using it fails alone.

#### `test_refused_upload(admin, path)`
The database goes `down` between the bytes of an upload and its commit: there is no file, and its bytes go with the next sweeps.

#### `test_scylla_outage(admin, path)`
Skipped (prints a line) without ScyllaDB. For `down` and `hang`: players still register in under 2 s (they never wait for usage and logs), admins hear the problem, health lists `scylla`, panel still works, then "Resolved" arrives.

#### `test_main_crash(admin, path)`
SIGKILL main during a room, restart it with `server_environment`; admins hear "started again after it stopped without a shutdown"; the room of the dead process is closed in SQL (`rooms.open = f`) and joining it gives 404 `room_not_found`; saves equal what the database had; the player joins a new room and counts on. Last test because main becomes another process.

#### Constant `SILENT_PROXY_PORT` = `PORT + 29`
The port through which one player reaches main.

#### `test_silent_player(admin, path)`
A player behind a `FaultProxy` that goes `hang` (like a phone losing signal). The player answers `room.ping` with `pong` in a thread; after hang the room frees the seat within 20 s (players goes 2 to 1), the other player plays on (20 more ticks counted within 5 s, a busy machine may count slower), the silent one can join again. The proxy is closed in `finally`.

#### `test_main_restart_keeps_regions(admin, path)`
A node in Europe, a room there, three checks of the status that see the region up, and the main is made to remember that server as `suspect`. Then `restart_main()`. Four seconds later (four status minutes in the tests) no `region_down` incident of Europe was opened after the restart, and a room opens there at once. Before the fix the first status check of the new main ran before gossip had read its members and opened one.

#### `cpu_seconds(pid)`
Reads `/proc/<pid>/stat` user+system ticks and divides by `SC_CLK_TCK`.

#### Constant `START_PROXY_PORT` = `PORT + 38`
Database port of a server that starts before PostgreSQL is back.

#### `test_start_waits_for_database()`
Starts a node whose database proxy is `down`: after 3 s it is still alive (it waits); when `up` it starts. Then with `down` again and `ANSEKAI_DATABASE_WAIT=2`, a fake `NOTIFY_SOCKET` and `WATCHDOG_USEC`, the binary must exit non-zero within 20 s with "startup failed" in stderr (no hang on the watchdog).

#### `test_migrations_wait()`
`ansekai --migrate` on a database of its own with a copy of the migrations folder; an option the program doesn't know ends with 2 and starts no server. An empty database gets every file. A new file that changes `users` while a session reads it (like the backup): others still read the table within seconds, a server starts meanwhile, and the file runs once the session ends. One that never gets its table gives up after `ANSEKAI_MIGRATE_SECONDS` and leaves nothing behind; one that is killed holds nothing; two at once run a file once. A server without anything to run starts while somebody holds the lock of the migrations. A wrong file is named, an empty one isn't taken for done.

#### `test_file_limit()`
Starts node 1, lowers its descriptor limit with `prlimit` to current+40, opens up to 300 connections, then proves the server stays alive, uses under 1 s CPU in 3 s (does not spin), and answers `/api/site` again after the flood closes. Its node runs with `ubsan-no-descriptors.supp`: UBSan opens a pipe to check the type of an object, with every descriptor in use it can't and reports a wrong type for every object it checks the first time, so the vptr check is off for this one server.

#### `restart_main(wrap=None, **values)`
Terminates main, restarts it (optionally inside a wrapper command like `unshare`) with extra env values, updates `server_process`, waits for the port, then waits until `/api/health` answers (workers are ready later than the loop).

#### Constant `DISK_MEGABYTES` = 4
Size of the small test disk.

#### `test_disk_full(admin, path)`
Needs user namespaces: skipped when `unshare -Urm ... mount tmpfs` fails. Restarts main on a 4 MB tmpfs for storage and cache, uploads 512 KiB then 64 KiB files until refused. Proves: refusal is 507 `disk_full` in under 10 s, server lives, nothing half written is listed, admins hear "Problem: The disk of", an already stored file still downloads whole, a delete works, the panel works. `finally` restarts main normally.

### `Ansekai/backend/tests/e2e/fuzz.py` — random hostile requests

Runs only when named (`python3 tests/e2e build/ansekai fuzz`). `FUZZ_SECONDS` sets the time (default 300), `FUZZ_OUT` where findings go, `FUZZ_SEED` makes it repeatable. Goal: the server stays up and no route answers 500.

#### Constants
- `SOURCE`: the `src` folder of the backend. `WORKERS` = 12 threads.
- `PATHS`: every string like `"/api/..."` found in `src/**/*.cpp` (so a new route is fuzzed with no edit). `FIELDS`: every JSON/query field name read by `value("x")`, `contains("x")`, `query_value("x")`, `find("x")` or `["x"]`.
- `TEXTS`: nasty strings (empty, NUL, huge, path traversal, SQL injection, log4shell, CRLF injection, uuids, range headers, numbers like `1e400`). `NUMBERS`: edge integers and floats. `METHODS`, `CONTENT_TYPES`.
- `ROOM`: Luau room source that echoes a message to the sender and broadcasts it.

#### `class Fuzzer(admin, path, out)`
State: seeded `random`, lock, `sent` counter, `statuses` Counter, `errors` (path to first request that answered 500), `stopped` (reason string), `owner_number`. `__init__` calls `fixtures()` and `learn_methods()`.
- `learn_methods()`: for each path asks GET/POST/PUT/DELETE once and keeps methods that did not answer 405 (default GET, POST).
- `fixtures()`: new owner on studio plan, a game, guest sign-in on, a guest player token, a room template `fuzz` (tick rate 8, max 64 players) published, and one room opened. Run again when the fuzzer deleted the account.
- `value(depth)`: a random JSON value: text, number, null/bool, list, extremely deep nest (40, 200 or 2000 levels), or object with random field names.
- `body()`: random object of up to 8 fields, `gameId` added 80% of the time.
- `target(path)`: path with sometimes a suffix (`/..`, `%2e%2e`, `%00`...) and a random query string.
- `headers()`: random Host, client address `10.x.x.x`, cookie (owner, admin with admin path, or junk), game key, Bearer token, Range, sometimes WebSocket upgrade headers.
- `request()`: assembles a whole raw HTTP request (method from learned list 90%, random JSON or random bytes as body, content type, `Content-Length`, `Connection: close`).
- `mutate(data)`: 1-8 byte-level changes (overwrite, insert CRLF/NUL/bad lengths/Transfer-Encoding, delete, repeat chunk, truncate).
- `send(data, port, read)`: open a socket (timeout 1 s), sometimes send in two parts, send, read up to 64 bytes of answer.
- `wire(depth)`: builds a value in the binary room format (tags 0-8: nulls, zigzag varints, doubles with NaN/inf, text, vectors, lists with wrong counts, deep lists, maps).
- `room_message()`: a JSON message (opcode 1), a binary message (opcode 2, kinds 0x81..0xFF) or random bytes with odd opcodes.
- `play_room()`: join the fuzz room, open its socket, send `hello` and up to 30 hostile frames, read once, close.
- `one()`: picks an action: 15% play room; 3% noise on TCP/TLS/peer ports; 2% UDP noise to UDP/gossip/TLS ports; otherwise a request (35% mutated); counts the status; if 500, writes the request bytes to `error-N.bin` in `out` (first per path).
- `worker(until)`: loop `one()` swallowing network errors, counts requests.
- `watch(until)`: every 2 s checks `/api/hello` is 200 (else sets `stopped`) and that the owner still exists (else `fixtures()`).
- `run(seconds)`: starts 12 workers and the watcher, joins them.

#### `quote(text)`
Percent-encodes everything but letters, digits and `-_.~`, using `surrogatepass` so lone surrogates survive.

#### `test_network_fuzz(admin, path)`
Creates the output folder, runs the fuzzer, prints counts and statuses, then checks the server never stopped answering and no route answered 500.

### `Ansekai/backend/tests/e2e/mailserver.py`: a mail server with bad habits

A mail server of a customer for the tests, on this machine under the name `mail.test`. It has TLS and a login.

#### `certificates(folder, name)`
Makes an authority and a certificate for the name, and gives the paths of both files. The server under test trusts this authority for its test host only.

#### `class MailServer`
Listens on a free port of loopback, one thread for each connection. `mails`, `logins`, `commands` and `connections` are what it saw. `refuse` maps a command to an answer, like `{"RCPT": "550 5.1.1 nobody"}`. `habit` is what it does wrong: say nothing (`silent mail`), answer without an end (`flood ehlo`), one letter at a time (`drip ehlo`), go away (`gone text`), offer no TLS (`no tls`), put answers in front of the TLS (`answers before tls`), take its time, or close after a mail or two. `setting()` is the value of `ANSEKAI_MAIL_TEST`, `wait(count)` waits for mails.

#### `class Talk`
One connection: `run` reads commands, `login` checks PLAIN and LOGIN, `text` keeps a mail. Each command is kept with `plain` or `tls` in front, so a test sees what was said in the open.

### `Ansekai/backend/tests/e2e/game_mail.py`: mails of games to their players

The mail accounts a developer connects, and what a mail server of somebody else may do to this one. One `MailServer` is there for the whole file, `reset()` makes it a good server again. `raw(query)` reads a column as it is, because `sql` opens locked values on its way.

#### `class Panel`, `class Players`, `class Writer`
Three helpers, each built on the one before. `Panel` is an owner with a game and its mail page: `save`, `test`, `account`, and every answer is checked for the password. `Players` adds a tested account and players over HTTP: `ask`, `register`, `mail`. `Writer` adds server code that sends mails and a template: `template`, `proven`, `send`, `logs`.

#### `text_of`, `html_of`, `code_in`, `open_link`, `links_in`, `until`, `server_took`
The two versions of a mail, the code in it, what a browser does with a link of a mail, the two links below a mail, and two ways to wait.

#### `png`, `noisy_png`, `deep_png`, `line_png`
Four pictures: a small one with a text in it, one of random points that nothing makes smaller (about three bytes for each point), one with sixteen bits for a color, which no browser makes, and one that is a single point wide.

#### `carried(mail)`
The pictures a mail carries by the names they have in it, each with its width, its height and its bytes.

#### `design(**changes)`, `news(**changes)`
Two templates. `design` is one as 1.21.0 saved it, with one language and a list of parts: such versions lie in databases, and the server takes them. `news` has English and Turkish, looks, and two parts beside each other.

#### `test_game_mail_accounts()`
Proves what may be typed: addresses, names, hosts and ports each with a wrong form. The password never comes back and lies locked in the database. Another customer, nobody, a deploy key and the key of the game get in nowhere. Another server, port or name asks for the password again. Solo has one address and Studio five, also when twelve requests come at once. A smaller plan keeps the main address and the oldest ones. No connection is made for any of it.

#### `test_game_mail_sending()`
Proves a test: it arrives from the address, over TLS, with the login, and nothing but the start of TLS is said in the open. Eleven bad answers each give their own word, and the three digits of the server when it said any. Names that lead into this machine open no connection. One test at a time, ten an hour. An answer that belongs to a server the owner changed meanwhile says nothing about the new one.

#### `test_game_mail_logins()`
Proves that a customer has five refused logins an hour over all accounts and that others go on. A password opens only for its account, server and name. A password that looks like a locked secret goes out as it was typed. A deleted game forgets its logins.

#### `test_game_mail_reset()`
Proves the way back in: the same answer for an address nobody has, neither the code nor the ticket in the database, five tries also when twelve come at once, a short password costs no try. The new password closes every session, also those of sign ins that are on their way with the old one. Twelve questions give three mails, and each ticket opens with a code that is in the inbox. `mail_off` without a tested account.

#### `test_game_mail_addresses()`
Proves `verify`, `email` and `confirm`: the ticket of somebody else is none, a session alone moves nothing, and a proven mailbox has to agree. Only the session that moved the account stays. Two players that want one address: one gets it. A mailbox gets ten mails a day at most, from however many accounts. The panel puts a player on another address.

#### `test_game_mail_templates()`
Proves that a template takes known parts only, a picture is a clean PNG of this game, and the preview is the mail. What is typed stays a text and a name is no link. Then each reason why `ansekai.mail.send` says no, with no address in the logs. A run that fails sends nothing, a key sends once, a player gets ten a day.

#### `test_game_mail_languages()`
Proves that one design speaks many languages. A text that is missing in one stands there in the first language. `language` in `ansekai.mail.send` picks `tr`, also for `tr-TR`. A language the template doesn't have gives the first one, or `no_language` with one warning in the logs, or with none when the developer turned it off. A mail that waits goes out in its language. The preview shows a large picture without counting it for the length of the mail, and a text that names a picture stays a text. A picture that would be too high and an eleventh place for a picture are refused.

#### `test_game_mail_code_looks()`
Proves that the mails with codes are designed like templates and keep their words. The color and the logo 1.21.0 kept count until there is a design. A design without one of the words, with one nobody can read, with a text of the developer, with words far apart or with a picture of another game is refused. A code comes in the saved look, for one kind or for all three. The owner alone sees a picture of the game, and gets a test with a code nobody has.

#### `test_game_mail_pictures()`
Proves what a mail shows beside its words, with two QR codes, a cut picture and one from an address in it. The page of the panel names the fonts, and what is saved comes back with the first values of a QR code. The preview has all of it. Three mails go out: two with the same code carry the same QR code, one with another code another, and a QR code without this parameter is the same in all three. The picture is cut and not pressed together. What a QR code holds stands in the alt and in the text of the mail. Then six values that lead elsewhere are each `bad_param`: an address as a code, `..` in a link, and pictures from other hosts or with another scheme. A logo of another game isn't there. `invalid_logo`, `invalid_qr`, `hard_to_scan` and `invalid_part` each have their case. A mail with a code goes out with its font and a cut picture, and takes no QR code.

#### `test_game_mail_choices()`
Proves the page below a mail. Opening it changes nothing, changed links open nothing, the button of a mail app works. A no holds for a new name, for the same name again and for an address that was connected again. Codes always come. Who has the old mailbox of a player changes nothing, and with the player everything that knows the address goes.

#### `class Web`, `class Native`, `test_game_mail_sdks()`
The same way through the SDKs with a real code each time: the Web SDK in a Node process that reads calls from its input, and the native SDK through its C functions with `ctypes`. The native one runs only when its library is built.

#### `test_game_mail_takeover()`
Proves that a Google account somebody linked opens nothing once the owner or the developer took the account back. A change that never asked the owner goes nowhere when the address is proven meanwhile. Ten mails a day of a mailbox hold over accounts and purposes, and one an hour is left for the owner. The hook `player.verified` runs.

#### `test_game_mail_nodes(admin, path)`
Starts a node with a game. Changes of its accounts come over the main and the owner hears of each. The ticket of the file browser opens nothing of the mail page. Codes, templates and the page of the choices work with the address of the node. A picture of a mail comes over the main as `image/png` and as nothing a browser would run. A room on the main asks the home, and the logs of the room say why a mail didn't go out.

#### `test_game_mail_unlimited(admin, path)`
A server without limits: a hundred addresses, and 24 mails go out within a minute.

#### `test_game_mail_stop()`
The main restarts while a slow mail server takes its mails: six mails arrive, each once.

#### `test_game_mail_lanes()`
330 mails nobody may send stand in front and one behind them goes out at once. A slow no makes an account slow. One refused text counts once, three different ones let what code sends rest while codes go on. Wrong passwords at one address stop that one only. A key counts on over an address that was taken out and connected again.

#### `test_game_mail_removed()`
An address is taken out while its mail is with the server: the mail is `unsure`, its key stays taken, and later it says `sent`. A mail that only waited fails and frees its key. A result the database never takes is left alone. An address with 100,000 mails goes in less than a second.

#### `test_game_mail_names()`
Templates that swap their names: a no counts for the template and for the name it had then, a yes to one leaves the no to the other.

### `Ansekai/backend/tests/e2e/amazon.py`: an Amazon SES of the tests

The mails of [addresses of ours](../backend-game-mail/part-3.md) go over Amazon SES. This file answers in its place, on `AMAZON_PORT` (4149). It is as strict as the real one: it takes no wrong signature, no tenant without the domain and the configuration set, and no sender of another domain.

#### `KEY`, `SECRET`, `REGION`, `DOMAIN`, `SET`, `QUEUE`, `ENVIRONMENT`
Made up settings, the domain is `games.example`. `ENVIRONMENT` has them as the server reads them, with `ANSEKAI_SES_URL`, which leads the calls to this file. The runner gives it to the main.

#### `amazon`, `lock`
Everything it knows, in one dict that tests read and change:

| Field | Meaning |
|---|---|
| `mails` | the mails it took: sender, recipient, tenant, tags and the read message |
| `tenants` | the developers it knows, with what belongs to them |
| `events`, `taken` | what waits in the queue, and what somebody took and didn't delete yet |
| `calls`, `wrong` | every call, and the signatures that didn't fit |
| `answer` | an error the next mails get in place of a yes |
| `after` | an error they get although it took the mail |
| `slow` | seconds until it answers a mail |
| `most`, `rate`, `sent`, `standing` | what the account may send in a day and a second, what it sent, how it stands |
| `domain` | how DKIM of the domain stands |
| `queue` | False: the queue is gone |
| `simulate` | the two addresses of a check come back by themselves |
| `off` | the tenants it stopped |

#### `signed(handler, body)`
Makes the signature of the call again and compares. A text says what is wrong with it, None is right. One that is older than five minutes counts for nothing.

#### `class FakeAmazon`
The HTTP handler. `handle_call` looks at the signature first and hands the call on: `queue` is the queue, which waits as long as it was asked to, `tenant` makes and shows tenants, `mail` takes a mail. The account and the domain are answered right there. `refuse` answers an error in the form of Amazon.

#### `happened(mail, type, **more)`
Something became of a mail: puts a `Bounce` or a `Complaint` into the queue, with the tags of the mail like the real one.

#### `mails_to(address, kind=None)`, `text_of(mail)`, `start_amazon()`
The mails to an address, the plain text of one, and the start of the server in a daemon thread.

### `Ansekai/backend/tests/e2e/ready_mail.py`: mails from addresses of ours

A game can send from `name@` a domain of ours, over the main and Amazon. Here is who may have such an address, what may go out in a day, and what happens when Amazon, a stranger or a developer does something wrong. All tests need the admin. The first one makes the check and turns the switch on.

#### `class Desk`, `calm()`
`Desk` is the page Mail of the admin: `show` reads it, `post` changes something, `open` turns the switch on when it is off. `calm` makes Amazon good again and ends the rest of every address.

#### `class Ours`
A `Writer` of `game_mail.py` whose game has an address of ours. `take` asks for a name, `ready` is what the settings show, `test_to` presses the button and waits. `proven` makes a player whose address was proven with a mail of ours, or with `ours=False` over the server of the developer. `filled` writes rows as if so many mails went out before, `forget` takes them away. `last` is the state of the newest mail, `used` counts the mails on the bill.

#### `arrived(address, count, kind, seconds)`
Waits until Amazon has so many mails to an address and gives the last one.

#### `test_ready_mail_check(admin, path)`
Proves that nothing goes out before a check. A developer sees nothing of the addresses then, and nobody but the admin reads or changes the page. A check that doesn't come back leaves the switch off, a bounce alone too. A domain that lost its keys is told in words. A check of other settings counts for nothing.

#### `test_ready_mail_names(admin, path)`
Proves the rules of the name before the @. Ten forms are none, fifteen names could be somebody else, and so could seven sender names, also with letters of another alphabet that look the same. It may change until the first mail, and the old one is free at once. After that the game keeps it, also when the address is taken out and comes back. No own account stands below our domain. The name of a deleted game rests and only its developer gets it. One the admin took away nobody gets again.

#### `test_ready_mail_testers(admin, path)`
Proves that Solo sends tests and nothing else, and only to people who said yes. An invitation has no text of the developer, and opening its link is no yes, the button is. Five tests a day for a tester, a hundred for a developer, ten testers, one invitation a day for a mailbox, whoever sends it and whatever stands behind a plus. "Never again" holds for every developer. Answers go to the own address or to a tester. An own account beside it sends the codes meanwhile.

#### `test_ready_mail_sending(admin, path)`
Proves what arrives. A code to an address nobody proved has no words of the developer on the outside, and stands for a tenant of its own. A mail of code has the two choices below it and goes once for a key. Three mails are three on the page and $0.0006 on the bill. No address stays on the main. A mailbox that is gone gets nothing more from anybody. One whose server only refused a mail gets no mails of code from this developer for some days, but still the codes. An address with a plus that isn't there says nothing about the mailbox before it. Whoever calls a mail spam gets no more mails of code from this developer, but still the codes.

#### `test_ready_mail_proof(admin, path)`
Proves whose word counts. The server a code goes over can read it, so a proof over the mail account of a developer is worth nothing to an address of ours: `ansekai.mail.send` says `not_verified` and the logs say why, while a mail over the own account goes. The player may prove the address once more, with a code that comes from us and has no words of the developer on the outside. After it the mails go, and a third time is refused.

#### `test_ready_mail_moves(admin, path)`
Proves that the address follows what is around it. On Solo it sends no codes, with Studio it becomes the main one by itself. When the admin turns the addresses off or takes the name away, a player gets a 503 in place of a ticket nobody sends a code for, or the own account beside it does the work. A new own account doesn't take the codes away from the address of ours, it has no test yet. A code that waits already doesn't stay behind either: when the addresses are turned off or the name goes, it comes over the own account, and its ticket isn't `ours` any more. Another name works at once. A suspended developer invites nobody and asks for nothing.

#### `test_ready_mail_limits(admin, path)`
Proves the parts of a day: three quarters for mails of code, then only codes, and the last of those for players who proved their address. What waits loses no try. `queue_full` when more waits than three days can send. The last question for more counts, the admin can't give more than Amazon takes from us or less than the plan has, and the number belongs to the plan. When all games together used half of the total only small senders go on with mails of code, from four fifths on only codes go.

#### `test_ready_mail_trouble(admin, path)`
Proves that no mail is lost and no mail of code goes twice. Only a code nobody confirmed goes once more, with the same words. Amazon answers an error after it took the mail, refuses because our own domain has trouble, refuses the mail itself, says that it is too much for a second, or lost the tenant. It stops one developer: they and their players hear of it, everybody else goes on, and it ends when Amazon lifts it. When it says nothing three times in a row, nobody tries for a moment and the server goes on.

#### `test_ready_mail_stops(admin, path)`
Proves the brakes. Three people who call mails spam stop the mails of code of a developer, and each counts once. Codes go on, the admin lets the rest go again, and what came before doesn't count any more. A stranger who types dead addresses into a game stops nobody: only codes to new addresses wait. Tests that come back hold back nobody else, and neither does one game alone, however many come back there. Trouble in many games at once does: codes to new addresses wait for everybody until the admin looked at it, and no developer is stopped for it.

#### `test_ready_mail_nodes(admin, path)`
Starts a node with a game. The name is on the main and the address at the home, the code goes over the main, and the home counts it. Only servers of the network hand a mail over. A number and a stop of the admin reach the node, and a player there hears at once that no code comes.

### `Ansekai/backend/tests/e2e/games.py` — games, modules, players, SDK access

Same big import block as `connections.py`.

#### `test_games()`
Proves: games routes need a session; accounts start on `solo` with game limit 1; name validation (empty, over 60 chars, control chars, non-JSON content type all 400); create trims the name; solo limit gives 403 `game_limit`; unknown plan 400; plan change from another site type 400; a paid plan without payment gives 402 `payment_required` and changes nothing; `give_plan` to studio gives limit 5; names ignore case (409 `name_taken`); newest game first, dates end in `Z`; downgrade with too many games gives 409 `too_many_games` and changes nothing; games are private per account and two accounts may use a name; live plan has no limit (`None`); an SQL-injection text is just a name.

#### `test_game_limit_race()`
Eight threads create a game at once on a solo account: exactly one gets 201 and seven get 403, and only one game exists. Proves the limit holds under load.

#### `test_modules()`
Proves game detail and module settings: auth needed; someone else's game 404; bad id 404; defaults (reliable, http, chacha20_poly1305, methods off, 32-char key); stranger can't change; invalid deliveries (`smoke`; `unreliable` and `sequenced` are refused for auth because auth can't be lost or dropped), unknown module/mode/key exchange, `encryption: none` refused for auth; saving and updating delivery. **Returns `(owner, game_id)`**, which the runner passes to `test_players` (`Step ... gives="module game"`).

#### `test_players(owner, game_id)`
Proves: method off gives 403; key required (none or wrong gives 401); non-JSON 400; bad email or short password 400; register lowercases the email and never returns the hash; `/api/players/me` needs a player token (panel cookie is no token); duplicate email 409 `email_taken`; wrong password and unknown email look identical; login works; token works in only one game; one email can join two games; logout closes only that session; turning the method off blocks logins.

#### `test_sdk_access()`
Proves `sdkAccess` on a module: default true; must be a boolean; when false, login, register, `me` give 403 `sdk_disabled`, no link keys, but the panel still reads players; the same on UDP; sessions survive a closed module.

### `Ansekai/backend/tests/e2e/kumi.mjs` — Node bridge to the panel's Kumi compiler

A script, not a test. It reads JSON on stdin and prints JSON. With `{graph, kind}` it prints `compile(graph, kind)` = `{source, lines, problems}`. With `{code, kind}` it first runs `importCode` ("Code to Kumi") and prints the graph plus the compile result, or the import error. It imports `compile` from `frontend/src/lib/kumi/compile.ts` and `importCode` from `import.ts`, so the tests save exactly what the panel would. Called by `kumi.py` through `node`.

### `Ansekai/backend/tests/e2e/kumi.py` — Kumi graphs saved, published and run

#### `COMPILER`
Absolute path of `kumi.mjs`.

#### `kumi(graph, kind)`
Runs `node kumi.mjs` (timeout 60 s), checks exit 0, returns the parsed result.

#### `node(id, type, x=0, y=0, values=None, **more)`
Builds one graph node dict. Extra keyword arguments go into `values`.

#### `wire(source, out, target, pin)`
Builds one edge dict with id `source.out-target.pin`.

#### Graph constants
- `SUM`: public rpc `sum` that sums 1 to n with a variable and fails `too_big` when n > 100.
- `FALL`: public rpc `fall`: Jolt Physics world, a static box and a ball dropped for 120 steps of 1/60 s; returns the ball height.
- `TICKS`: a loop node that writes its tick count to realtime path `ticks`.
- `GREET`: a room that sends `hello` to a player who joins.

#### `test_kumi()`
Inner helpers `panel`, `detail`, `rpc`. Proves: the docs have a `kumi` page and the `luau` page points at it; `SUM` compiles without problems; a plugin created from a graph keeps graph and source as saved; publish makes handler `sum`; the version has `kumi: True`; `sum(4)` returns 10 and `sum(500)` gives 422 `too_big`; a save without a graph keeps it, a non-object graph or one over the size limit gives 400, `graph: None` turns it into plain code; Code to Kumi draws hand-written Luau, publishes and runs the same; code it cannot draw (`while true do end`) is refused with line 1; the physics ball rests at height 0.45 to 0.52; a loop and a room template made from graphs publish and keep their graph, and a template can turn into code.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `E2E_SLOT` | 0 | `SLOT` of the harness: every port below moves up by 100 per slot, databases, keyspace and key file get its number |
| `E2E_NODE_BINARY` | | Another build for the nodes that `start_node` starts, to run servers of two versions side by side |
| `E2E_OLDER_NODE`, `E2E_OLDER_NODE_DIR` | | A build of an older release and the backend folder it came from, for `test_older_node`, `test_plans_older_node`, `test_office_node` and `test_log_server` |
| `PORT`..`PEER_PORT` | 4100-4107 | HTTP, fake Google, HTTPS, TCP, UDP, gossip, fake SMTP, peer |
| `PADDLE_PORT` | 4108 | fake Paddle |
| `AMAZON_PORT` | 4149 | fake Amazon SES |
| `DATABASE_PROXY_PORT` / `SCYLLA_PROXY_PORT` | 4117 / 4118 | fault proxies for PostgreSQL and ScyllaDB |
| `SILENT_PROXY_PORT` | 4129 | proxy for the silent player |
| `START_PROXY_PORT` | 4138 | proxy for the start-waits test |
| `DATABASE_TIMEOUT` | 3 s | query timeout during fault tests |
| `DISK_MEGABYTES` | 4 | tmpfs size in the disk test |
| `WORKERS` | 12 | fuzz threads |
| `FUZZ_SECONDS` / `FUZZ_OUT` / `FUZZ_SEED` | 300 / temp dir / time | fuzz env settings |
| `E2E_SCYLLA_PORT`, `E2E_SCYLLA_CONTAINER`, `E2E_SCYLLA_LOGIN`, `E2E_NO_SCYLLA`, `E2E_STACKS` | 9142, ansekai-scylla-dev, unset, unset, temp dir | env settings of the harness |
| `E2E_SLOWER` | 1 (3 in the sanitizer modes of `backend-ci.sh`) | `SLOWER` of the harness: a time a server must keep grows by it, a sanitizer makes the server a few times slower |
| Rate rule | max 10 rules per module | `test_limits` checks 11 rules gives 400 |
| `exclusiveIn` | max 30 days (2592000 s) | longer gives 400 |
| Text length | 5000 chars is too long (413) | content text limit seen in `test_content` |
| Graph size | 600000-char node gives 400 | plugin graph limit seen in `test_kumi` |
| Solo plan | 1 game; studio 5; live no limit | game limits in `test_games` |

## Things that bite

- `check` exits the whole process; there is no "continue after failure". A failing test hides every test after it.
- Order matters: `test_modules` returns values that `test_players` needs; `test_main_crash` must be last because main becomes a new process; `test_disk_full` restarts main.
- `call` raises on timeouts; use `timed` (faults.py) when a hang is an expected answer.
- Admin routes need `X-Ansekai-Admin: <path>`; without the `PANEL` headers the server does not trust the visitor address.
- `give_plan` writes SQL directly and needs `psql`/`createdb`/`dropdb` on the machine with user postgres on localhost.
- Sleeps like `time.sleep(2.2)` match block times of 2 s; changing a rule's `blockSeconds` means changing the sleep.
- Fault tests that set a proxy `down` or `hang` must put `up` back in `finally`, or every later test fails.
- `test_disk_full` skips itself without user namespaces; `test_scylla_outage` skips without ScyllaDB.
- A test of `ready_mail.py` that changes `amazon` calls `calm()` before it goes on, or every later mail meets the same trouble. `calm` leaves `domain`, `simulate` and `after` as they are, put these back by hand.
- The fuzz `PATHS` regex reads the C++ source: a route not written as a plain `"/api/..."` string is not fuzzed.
- In `test_links` the counter and message numbers of `UdpLink` and `TcpLink` are copied by hand between objects (`crossed.counter = stream.counter`) because the server checks replays; forgetting this makes the packet silently dropped.

## How to change it

1. **Add a new e2e test.** Write `def test_x(...)` in the fitting file (games and players in `games.py`, transport in `connections.py`). Use `new_account`, `give_plan`, `create_game`, `check`. Then add `Step(module, module.test_x)` in `__main__.py` at the right place (after things it needs).
2. **Add a new outage test.** In `faults.py` add a function that sets `proxies["database"]` or `proxies["scylla"]` to `down` or `hang` inside `try`, and `up` in `finally`. Use `timed` for requests, `alive()` for the process, `back()` to wait for recovery, and `alerts.waited(...)` for admin messages. Register it in `__main__.py`; put process-killing tests last.
3. **Teach the fuzzer a new input.** Add strings to `TEXTS` or numbers to `NUMBERS` in `fuzz.py`. New routes and field names are found automatically from `src/**/*.cpp`. For a new binary room format, extend `Fuzzer.wire`.
4. **Add a Kumi graph test.** In `kumi.py` add a graph constant with `node(...)` and `wire(...)`, compile with `kumi(graph, kind)` (kind is `plugin`, `loop` or `room`), then use `panel("plugins/create" ...)` and `publish`, and call it with `rpc` inside `test_kumi`.
5. **Add a shared helper or port.** Put it in `harness.py`; every test file gets it through `from harness import *`. Add a new port constant near the others and give a unique number, then make the runner pass it to the server as an env variable.
