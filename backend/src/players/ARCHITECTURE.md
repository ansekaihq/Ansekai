# ARCHITECTURE: players (game players, tokens, the gate)

Words first. **Ansekai** is the game backend. **Tsunagi** is the io_uring network engine it is built on. A **game** is one customer game; its owner gets an API key. A **player** is a user of a game (email plus password, Google, or guest). A **session** is a signed-in state; the client holds its **token**. A **module** is one feature of a game (`auth`, `data`, `realtime`, `storage`, `cache`, `plugins`, `rooms`) with a **mode** (`http`, `tcp`, `udp`, `websocket`, `webtransport`). The **link** is the TCP/UDP side (see [../link/ARCHITECTURE.md](../link/ARCHITECTURE.md)). A **node** is a server that runs game traffic; **main** holds the panel and the main database. Detailed per-function notes: [guide/en/backend-players/part-1.md](../../../guide/en/backend-players/part-1.md). Index: [guide/en/backend-players/README.md](../../../guide/en/backend-players/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## 1. The parts and how they talk

```
 game client (HTTP, key in X-Ansekai-Key)         link server / WebSocket / WebTransport
        |                                                   |
        v                                                   v
  add_client_route wrapper (CPU scope + CORS)         link_call / socket_message
        |                                                   |
        v                                                   v
   http_call -> access_of -> find_access          find_access_by_id (game known from session)
        \                                                  /
         '------------>  refused()  (the gate)  <---------'
                              |
          .-------------------+--------------------.
          v                                        v
   auth handlers (routes.cpp)              other modules: data, realtime,
   register/login/guest/google/            plugins, storage, cache, rooms
   upgrade/me/logout                       (they call check_gate / request_access)
   forgot/reset/verify/email/confirm
          |                   codes.cpp: tickets and codes ----> game_mail (the queue of mails)
          v
   players.cpp (SQL)  <---- tokens.cpp (sign/check)   google.cpp (verify ID token)
          |
          v
      database                       stopped.cpp: map of stopped games + link SessionTable
```

- `tokens.cpp`: pure functions on bytes (no state, no database). Knows four token types.
- `google.cpp`: verifies a Google ID token. Only state is a key cache with two mutexes. One blocking network call (curl).
- `players.cpp`: every function takes a `Database&` and runs SQL. No state of its own.
- `codes.cpp`: tickets and codes that show who has a mailbox. It uses `game_mail` to put the mail in line and `players.cpp` to close an account.
- `stopped.cpp`: a memory map of stopped games and a pointer to the link `SessionTable`.
- `routes.cpp`: HTTP routes, the gate `refused`, and the message router `link_call`. It is the only file that knows many other modules.

## 2. Main data flows

### 2.1 Login over HTTP

```
POST /api/players/login  {email, password}
  -> wrapper: usage::cpu::Scope, CORS
  -> http_call: JSON object + Content-Type? (else 400 invalid_request)
  -> access_of: header X-Ansekai-Key -> find_access (1 SQL)   (none -> 401 invalid_key)
  -> refused(): stopped / sdk_access / sdk_off / overage / wrong_connection / rate limit
  -> login(): password > 128? 401 -> wrong passwords of the address and of the player: full? 429 rate_limited
             -> verify_player (hash check, waste_password_check if no row) -> right: the tries are given back
  -> signed_in -> create_session: token_settings, issue_token or random, INSERT sha256(token)
  -> plugin event player.signed_in
  -> with_protocol: X-Ansekai-Protocol headers
  <- 200 {player, token, expiresAt}
```

### 2.2 Checking a token (session_player)

```
token
  has a dot? -> check_token (no query): Invalid -> Missing, Expired -> Expired
  SELECT player_sessions JOIN players WHERE token hash AND game_id   (the game check)
  no row -> Missing ; expired row -> Expired ; else Active
  last_seen_at older than 1 day -> UPDATE (once a day)
```

### 2.3 Google sign-in

```
idToken -> verify_google_token
   split 3 parts -> header must be alg RS256 + kid -> google_key(kid) -> RS256 verify
   -> iss, aud in client_ids, exp, email_verified, sub, email
-> google_tokens_used: first use, or again within 2 minutes (else 401 invalid_google_token)
-> google_player (max 2 rounds): by google_id | claim same-email player (clear password, close_access) | INSERT
   a player that proved the address is claimed only when Google is the authority for it
   the authority also makes the address sure (email_sure_at), at every sign in while it isn't
-> signed_in
```

### 2.4 Message over the link

```
{"method":"data.get","params":..,"token":..} -> link_call
  clients_stopped? 403 -> parse -> find_access_by_id -> refused -> dispatch to the module
  auth.* handled here; unknown -> 404 unknown_method; exception -> 500 server_error
```

### 2.5 Stopping a game

```
game deleted / locked / account held
  -> stop_clients(game_id, until)  : map[game_id] = until ; SessionTable::remove_game (outside lock)
  -> later: link_call, WebSocket loop, WebTransport loop ask clients_stopped -> close
follow_hold(owner): one SQL for all games of the owner -> stop_clients or resume_clients
```

### 2.6 A code to a mailbox

```
forgot | verify | email
  -> gate, limits per address and per line of IPv6
  -> codes::ask: game_mail::code_account (none -> 503 mail_off)
       one transaction, one player at a time (advisory lock)
         room for a mail? 3 in 10 minutes, 10 a day, then one an hour
         INSERT player_codes (hash of the ticket, never the code; ours: the mail goes out from an address of ours)
         game_mail::add_code: the mail waits in game_mails
  <- 200 {ticket}, the same for an address nobody has
     verify of a proven address: 409 already_verified, or a ticket when codes::again says so
reset | confirm {ticket, code}
  -> take_try: one of 5 tries, before anything is compared
  -> right_code: the code of any mail of this player that still counts: None, Right or Ours
  -> reset: new password, address proven, close_access
     confirm: address proven, or the account moves and close_access(keep this session)
     Ours: the address is sure too
  -> plugin event player.verified the first time
```

There are two proofs of an address. `email_verified_at` says that the player typed a code from it, whichever way the code went. `email_sure_at` says that the code came from an address of ours, or that Google runs the mailbox. The difference is who carried it: the mail account of a developer is a server of the developer, so a code over it is a proof for the developer. All games share the addresses of ours, so mails of code from there only go to a sure address (`game_mail/order.cpp`).

Players from before migration 206 have no `email_sure_at`, nobody can tell which way their codes went. They become sure with the next sign in with Google, or with one more code: `verify` gives a proven player another ticket as long as the codes of the game go out from an address of ours and the address isn't sure (`codes::again`).

Closing an account is one place, `close_access`: `access_epoch` goes up, the sessions go, the tickets end. `create_session` opens a session only while `access_epoch` is still the number that was read with the password. So a sign in that is on its way while the password changes opens nothing.

## 3. State and where it lives

| State | Where | Notes |
|---|---|---|
| players, player_sessions, player_codes, game_tokens, google_tokens_used, games, users, game_auth_methods, game_modules | database | session token and ticket stored only as SHA-256 hash; a code isn't stored; keys as hex text |
| stopped games map | memory (`stopped.cpp`) | lost on restart; rebuilt only by `follow_hold` (unclear: whether startup calls it for every owner) |
| keys that were checked lately, with their game | memory (`players.cpp`) | at most 10000, `find_access` fills it and forgets keys that open nothing; `game_of_key` reads it |
| pointer to link `SessionTable` | memory, atomic | set once by `add_routes` |
| Google key cache | memory (`google.cpp`) | per process, replaced on refetch |
| email rate limiter | memory, function-static `Limiter` in `email_checks` and `code_checks` | per game and IP, codes also per line of IPv6 |
| wrong passwords | memory, function-static `Guesses` and `Limiter` in `check_password` | per player and per game and IP, lost on restart |
| files | none | |

## 4. Threads and locks

- HTTP routes are `Blocking` routes: they run on worker threads. All SQL uses `db::thread_connection()`, one connection per thread. Do not use it on the event loop.
- `link_call` runs on the link server thread pool (and on WebSocket/WebTransport handlers); same rule.
- `players.cpp`: `checked_mutex` (shared) guards the map of keys that were checked lately; it is taken after the query, never while one runs.
- `stopped.cpp`: one mutex guards the map; `remove_game` is called outside it. The session table pointer is atomic.
- `google.cpp`: `keys_mutex` guards the cache and URL. `fetch_mutex` lets one thread fetch; others wait on it, then look again. `fetch_keys` (curl, up to 10 s) is never called with `keys_mutex` held. Lock order: `fetch_mutex` then `keys_mutex`.
- Two first calls of `token_settings` can race: `INSERT ... ON CONFLICT DO NOTHING` then read again.
- Two first Google sign-ins can race: the unique violation causes one more round in `google_player`.
- `codes::ask` holds an advisory lock of the game, the purpose and the player until its transaction ends: requests that come together count each other.
- `create_session` reads the row of the player `FOR SHARE`, `close_access` updates it first. So a session is either there to be deleted or isn't opened.
- The hash of a new password is made outside of any transaction. Two requests with one ticket can't both set it: the one that ends the ticket goes on.

## 5. How it fails and recovers

- Database error: exceptions propagate. In `link_call` every exception becomes 500 `server_error` (logged to stderr). In HTTP, `http_call` counts `game_error` for status 500 or more.
- Google down: old keys stay; `fetched` and `expires` are pushed so each login does not refetch (at most once a minute). With no keys at all, tokens fail verification (401).
- Bad token: never throws; becomes `Invalid`/`Missing`/`Expired`.
- Restart: stop list is empty (see above); sessions in the database survive; link sessions are in memory in the link module and are gone.
- Token type change: old tokens stay valid (`check_token` accepts any type); keys are never removed.
- No mail account that can send: `forgot`, `verify` and `email` answer 503 `mail_off`, for every address the same.
- A code that waits for an address of ours moves to an own account of the game when ours is off or lost its name. Its ticket isn't `ours` any more, so it proves the address and doesn't make it sure.
- An account that changed between the ticket and the code: the ticket has the old `access_epoch` and answers `code_expired`.

## 6. Security boundaries

Trusted: the database content, the config, the API key header (it is public, it only picks the game). Not trusted: every request body, every token, the `X-Ansekai-SDK` header (a name, not proof), the Google token until verified.

Checked:
- Tokens: exact JWT header text (no `alg: none`), HMAC compared with `CRYPTO_memcmp`, Ed25519 verify, PASETO pre-auth encoding, `iss` = `ansekai`, `aud` = game id, `exp`. A signed token must also have a session row, and the row join includes the game id.
- Passwords: length 8 to 128; hash via `hash_password(password, game_id)`; same error for wrong email and wrong password; `waste_password_check` keeps timing equal.
- Wrong passwords, in every game: 10 for one player from one address in 15 minutes, after 50 from everywhere 3 from each address, and 50 for a game from one address. Only wrong ones count.
- Emails: rate limit of 100 per hour per game and IP on register, upgrade and the routes that send a code, those also 300 per line of IPv6.
- Codes: eight letters, 40 bits, made from the hash of the ticket with a key from the key file of the server (`secrets::derived`). The database has neither the code nor the ticket. Five tries for a ticket, each taken before the code is compared, and compared in constant time. An address without a player gets a ticket too, and `forgot` answers the same for it.
- Mails with codes: 3 of one kind in 10 minutes and 10 a day for a player. To an address nobody proved, all mails of the game count together. Above that one an hour is left for a new password, so nobody closes the way of a player by asking again and again.
- Whose proof counts: a code over the mail account of the developer never makes an address sure, neither does a Google account that isn't the authority for the address. An address the developer sets in the panel is neither proven nor sure.
- Another address: the password is asked for with the counts of the login. A proven address has to agree with a code of its own, and hears of the change by that mail. An account without a password proves its address first.
- Google: only RS256 with a `kid`; issuer, audience list, expiry, `email_verified`; token size at most 4096. A token signs in once per game (the same one again only for 2 minutes). A Google sign-in claims a password-registered player with the same email and kills its password and sessions. A player that proved the address is claimed only when Google runs that mailbox: `gmail.com`, or the domain in the claim `hd`.
- Gate order: stopped, sdk off, engine SDK off, overage (not `auth`/`data`), wrong connection, rate limit. The expensive hash comes after the gate.
- Link keys travel only over TLS unless `config.insecure_link`.
- CORS is open to any origin on purpose (keys are public).

## 7. Performance limits

- `find_access` is one SQL query per HTTP request. The link also does one `find_access_by_id` per message.
- A signed token costs one SQL lookup (hash); only a bad signature skips it.
- `game_of_key` is a lookup in memory under a shared lock, the network thread may call it.
- Google key fetch blocks one worker up to 10 s with `fetch_mutex` held; other Google logins wait.
- `delete_idle_guests` deletes 25 of one game per statement and stops after 3 seconds, the next tick goes on. One game that fails holds up no other.
- `session_player` writes `last_seen_at` at most once a day per player.
- Rate limit per game, module and IP comes from the game's `limits` JSON.

## 8. How it is tested

- `backend/tests/tokens_test.cpp`: `every_type_expires_on_time`, `zero_never_ends`, `other_games_and_changed_tokens_fail`, `a_forged_old_token_is_invalid`, `no_algorithm_tricks` (all four signed types).
- `backend/tests/auth_test.cpp`: password side (`hash_password`, in the auth module).
- `backend/tests/e2e/players.py`: `test_tokens`, `test_guests`, `test_google_players` (fake key server through `google_keys_url`), `test_guest_cleanup`, `test_player_list`, `test_player_actions`, `test_player_data`.
- `backend/tests/e2e/game_mail.py`: `test_game_mail_reset`, `test_game_mail_addresses`, `test_game_mail_takeover`, `test_game_mail_sdks` (codes with real mails).
- `backend/tests/e2e/ready_mail.py`: `test_ready_mail_proof` (a proof over an own account, and one more code that makes the address sure), `test_ready_mail_moves` (a code that moves to an own account).
- `backend/tests/e2e/security.py`: `test_player_guesses` (wrong passwords per player and per address), and a flood of logins through one game key must not slow other games.
- Other e2e files use the routes (`games.py`, `clients.py`, `realtime.py`, `rooms.py`, `storage.py`, `connections.py`).

## 9. How to add / change

- **New sign-in method.** New migration for the method row and a column; read it in `kAccessQuery`; add a field in `GameAccess` and fill it in `access_from`; new verifier file (like `google.cpp`) and add it to the build; storage functions next to `google_player`; handler plus `POST /api/players/<name>` in `add_routes` and an `auth.<name>` branch in `link_call`; CHANGELOG line.
- **New token type.** Add it to `kTypes`; add a branch in `issue_token` and `check_token` (exact header compare, constant-time compare, `read_claims`); keep old types readable.
- **New gate rule.** Edit `refused`; cheap checks before the rate limit; add the error code to the SDKs.
- **New client route in a module.** Use `add_client_route`; in the handler call `request_access`, `check_gate`, `name_protocol`, `request_token`. For the link add a branch in `link_call`.
- **Stop a game for a new reason.** Call `stop_clients`; for account-wide reasons extend the SQL in `follow_hold`.
- **Something new that opens or closes an account.** Change it in a transaction and call `close_access` inside of it, with the token of the session that may stay.
- **Something new that proves an address.** Set `email_verified_at`, and `email_sure_at` only when no server of the developer was on the way. What changes the address decides both anew.
- **A new purpose of a code.** A constant in `codes.hpp`, the CHECK of `player_codes.purpose` in a new migration, a handler with `code_checks` and `codes::ask`, and its words in `game_mail::code_words`.
- Migrations are append-only: new column means a new migration number.
