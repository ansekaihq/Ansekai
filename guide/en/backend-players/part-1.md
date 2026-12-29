# backend-players — part 1: players, tokens, Google sign-in, stopped games and the client routes

## What this part is

Ansekai is a backend for games. A game owner makes a "game" in the panel and gets an API key. The game's clients (the programs on the players' machines) use that key to talk to the server. This module is the first door they all pass through. It does six jobs:

1. **Players.** It stores the players of a game (email plus password, Google account, or guest) and opens "sessions" for them (a session is a signed-in state, shown to the client as a token).
2. **Tokens.** It makes and checks signed tokens (JWT with HS256, JWT with EdDSA, PASETO v4 public, or a plain random "opaque" token).
3. **Google sign-in.** It checks a Google ID token with Google's public keys. It never asks Google about the player.
4. **Stopped games.** It remembers which games are cut off (deleted, locked, or their account is held) and kicks their connected clients.
5. **Client routes and the gate.** It adds the HTTP routes `/api/players/*` and `/api/link/*`, and it holds the "gate" (`refused`) that every module (data, realtime, storage, cache, plugins, rooms) asks before it does anything costly. It also routes the messages that arrive over the link server (TCP/UDP), WebSocket and WebTransport.
6. **Codes.** A player who forgot the password, wants to prove the address or moves to another one gets a code by mail. This part makes the ticket and the code, the module [game_mail](../backend-game-mail/README.md) sends the mail.

Words you need:
- **Ansekai**: this whole backend.
- **Tsunagi**: the io_uring network engine the server is built on.
- **Kura**: the object store (files).
- **main / node**: the main server holds the panel and the database; a node is another server that runs game traffic.
- **module**: one feature of a game with its own settings: `auth`, `data`, `realtime`, `storage`, `cache`, `plugins`, `rooms`. Each has a "mode" (how the client talks to it: `http`, `tcp`, `udp`, `websocket`, `webtransport`).
- **link**: the TCP/UDP side of the server (a fast binary road). A client asks for a "link session" over HTTPS, gets a session id and a key, and then talks over TCP or UDP.
- **plugin**: Luau code the game owner uploads. It runs on the server. **Kumi** is the visual/Luau scripting.
- **room**: a small match with several players. **home**: a node's place in the network.
- **Self packet**: a sealed packet type of the link; it is not used inside this part.

## How it works from start to finish

A client request, for example `POST /api/players/login`:

```
client --HTTP--> add_client_route wrapper (cpu scope + CORS)
                    -> http_call
                        -> parse JSON body, check Content-Type
                        -> access_of(): header X-Ansekai-Key -> find_access() (one SQL query)
                        -> refused(): the gate (stopped? sdk off? over limit? wrong connection? rate limit)
                        -> the handler (login / register_player / guest / google / upgrade / forgot / reset / verify / change_email / confirm)
                              -> players.cpp functions (SQL)
                              -> signed_in() -> create_session() -> token
                        -> with_protocol(): add X-Ansekai-Protocol headers
```

The same handlers are reached by the link server and by sockets:

```
TCP/UDP/WebSocket/WebTransport message {"method":"auth.login","params":{...},"token":"..."}
   -> link_call(game_id, transport, ip, channel, message)
        -> clients_stopped(game_id)? answer 403 game_stopped
        -> find_access_by_id()  (the game is already known from the session)
        -> refused()  (same gate)
        -> data.* / realtime.* / plugins.* / storage.* / cache.* / rooms.* go to their module
        -> auth.* go to the handlers in this file
   -> {"status":..,"body":..} as text
```

Opening a link session:

```
POST /api/link/session (HTTPS only) -> open_link -> own_road -> refused -> link_session
   -> optional ML-KEM key exchange -> sessions.create -> answer {sessionId, key, ports...}
```

A forgotten password:

```
POST /api/players/forgot {email}            -> {ticket}, the same for an address nobody has
   -> code_checks -> codes::ask -> row in player_codes + row in game_mails
the mail with the code arrives, the player types it into the game
POST /api/players/reset {ticket, code, password}
   -> codes::reset -> new password, every session closed, the address is proven
```

The stop list: when a game is deleted, locked or its account is held, `stop_clients` puts the game in a memory map and removes its link sessions. Later `link_call`, the WebSocket loop and WebTransport ask `clients_stopped` and close.

## Files

### `backend/include/ansekai/players/google.hpp` — public face of the Google token check

A small header. It includes only what it needs. It declares the struct and two functions that are defined in `google.cpp`.

#### `struct GoogleAccount`
What a valid Google token tells us: `id` (the "subject", which stays the same when the email changes), `email`, `expires` (Unix seconds, when the token runs out) and `authority` (true when Google runs the mailbox itself; for others it only knows that somebody had it once). Used by `google_player`, `upgrade_guest_google` and the route `google`.

#### `set_google_keys_url(std::string url)`
Sets where Google's public keys are read from. Tests point it at a fake server. Called once by `add_routes` with `config.google_keys_url`.

#### `verify_google_token(token, client_ids)`
Checks an ID token. Returns the account or an empty optional. Details are in `google.cpp`.

### `backend/include/ansekai/players/players.hpp` — types and functions for players, sessions and the game access record

The central header. Everything here is implemented in `players.cpp`.

#### `struct Player`
`id`, `game_id`, `email` (empty for a guest), `guest` (true when the email column is NULL), `verified` (the player proved the address) and `access_epoch` (a session only opens while this is still the number of the account). Built by the private helper `player_from`.

#### `struct GameAccess`
"What a game key says about its game", for one module. It is loaded by `find_access` / `find_access_by_id` with one SQL query and then passed around every request. Fields:
- `game_id`; `email_password` (is email+password sign-in on); `mode`, `delivery`, `encryption`, `key_exchange`: the module's settings (defaults when the module has no row: `http`, `reliable`, `chacha20_poly1305`, `tls`).
- `limits` (JSON text) and `settings` (JSON text, module-specific).
- `sdk_access` (the module lets SDK calls in), `module` (the module name that was asked for).
- `exclusive` (other connections are refused), `web_sdk` (game ships the Web SDK, so HTTP must stay open), `stopped` (deleted or account held), `guest`, `google`, `google_clients` (the OAuth client ids whose tokens count).
- `browser_modes` (what a browser may use when the module is on TCP/UDP; default `webtransport`, `websocket`), `sdks` (SDKs the owner turned on), `client_sdk` (the SDK the caller names in the `X-Ansekai-SDK` header, lowercase, empty for a browser).

#### `struct TokenSettings`
How a game makes tokens: `type`, `days` (0 = never ends), `keys` (a `TokenKeys`), `guest_days` (guests not seen this long are deleted; 0 keeps them).

#### `struct NewSession`
`token` (the client keeps it) and `expires_at` (ISO 8601 UTC text, empty optional when it never ends).

#### `struct PlayerRow`, `struct PlayerPage`
One line and one page for the panel's player list. The row has `id`, `email` (empty for a guest), `google` (true when the player has a Google id), `created_at`, `last_sign_in_at` (empty if never signed in) `active_sessions` (count of sessions not yet expired) and `verified` (proved the email). The row has no password info. The page has `total` (matches of the search), and `all_players`, `signed_in`, `new_this_week` (numbers for the whole game, not changed by the search).

#### `enum class SessionState`
`Active`, `Missing` (never existed or signed out), `Expired`.

#### `enum class Upgrade`
`Done`, `EmailTaken`, `NotGuest` (player already has an email). Result of the guest upgrade functions. `set_email` uses it too, there `NotGuest` means that there is no player with an email of this id.

#### Function declarations
`find_access`, `game_of_key`, `find_access_by_id`, `create_player`, `create_guest`, `upgrade_guest`, `google_player`, `upgrade_guest_google`, `verify_player`, `token_settings`, `set_token_settings`, `set_guest_days`, `count_idle_guests`, `delete_idle_guests`, `list_players`, `delete_player`, `reset_sessions`, `player_by_email`, `has_password`, `set_email`, `reset_password`, `create_session`, `close_access`, `session_player`, `delete_session`, `sure_of`. Each is described under `players.cpp`.

### `backend/include/ansekai/players/codes.hpp`: types and functions of the codes

Everything is in the namespace `ansekai::players::codes`.

#### `kReset`, `kVerify`, `kChange`
The purposes: a new password, to prove the address, to move to another one.

#### `struct Wish`
What a ticket is asked for: `purpose`, `game_id`, `player` (empty when nobody has the address), `address` (where the code goes) and `locale`.

#### `enum class Answer`
`Done`, `Wrong` (another try is left, or none and the next one says expired), `Expired` (no such ticket, too old, used, out of tries, or the account changed since), `Taken` (another player has the new address meanwhile).

#### `struct Done`, `struct Confirmed`
The answer of `reset` with the id of the player, and the one of `confirm` with the player as it is now. `verified` is true when the player proved an address for the first time.

#### Declarations
`code_of`, `again`, `ask`, `reset`, `confirm`. Defined in `codes.cpp`.

### `backend/include/ansekai/players/routes.hpp` — what other modules may call

Declares the shared door. Other modules (data, realtime, storage, cache, plugins, rooms, network) call these instead of re-doing key checks. The config and the session table must live as long as the router.

#### Declarations
`add_routes`, `link_session`, `add_client_route`, `client_cors`, `add_client_preflight`, `request_access`, `request_token`, `check_gate`, `name_protocol`, `link_call`, `socket_accept`, `socket_message`. See `routes.cpp` for each.

### `backend/include/ansekai/players/stopped.hpp` — the stop list

Declares `watch_sessions`, `stop_clients`, `resume_clients`, `clients_stopped`, `follow_hold`. It forward-declares `link::SessionTable` so it does not have to include the whole link header. Defined in `stopped.cpp`.

### `backend/include/ansekai/players/tokens.hpp` — token types and functions

#### `struct TokenKeys`
Raw bytes (not hex). `secret` signs HS256. `private_key` and `public_key` (Ed25519, 32 bytes each) sign EdDSA and PASETO.

#### `struct TokenClaims`
`game_id`, `player_id`, `session_id`, `issued_at` (Unix seconds), `expires_at` (0 = never). Note `issued_at` and `expires_at` have no default value, so always set them.

#### `enum class TokenCheck`
`Valid`, `Invalid` (not made by this game), `Expired` (made by this game, time is over).

#### Declarations
`make_token_keys`, `known_token_type`, `issue_token`, `signed_token`, `check_token`.

### `backend/src/players/google.cpp` — verify a Google ID token without calling Google per player

The server downloads Google's public RSA keys, keeps them in memory, and checks the signature of each token itself. The keys rotate every few days, so an unknown key id triggers a refetch (but not more than once a minute).

#### Constants
- `kTimeoutSeconds` = 10: curl timeout for the key fetch.
- `kDefaultKeyLife` = 3600 s: how long keys live when Google gives no `max-age`.
- `kRefetchGap` = 60 s: the smallest time between two fetches.
- `kRs256Header` = "RS256": the only accepted algorithm.

#### Private state
`Keys` (map key-id to `EVP_PKEY`, plus `expires` and `fetched` times, steady clock), `keys_mutex` (guards `keys` and `keys_url`), `fetch_mutex` (one fetch at a time; others wait on it, not on the keys lock), global `keys`, `keys_url`.

#### `bytes(text)`
Casts a string_view to `const unsigned char*` for OpenSSL.

#### `decode(text)`
Base64url decode. Returns empty optional if the text has `+`, `/` or `=` (the URL form must not have them) or its length mod 4 is 1. Adds the padding back, calls `EVP_DecodeBlock`, trims padding. Used on token parts and on the key `n` and `e`. (The same code exists in `tokens.cpp`; they are separate copies.)

#### `collect(...)`
curl write callback. Appends received bytes to a std::string. Used for both body and headers.

#### `key_life(headers)`
Reads `max-age=` from the response headers (lowercased). If missing, not a number, or <= 0, gives `kDefaultKeyLife`.

#### `rsa_key(modulus, exponent)`
Builds an RSA public key from raw big-endian bytes with the OpenSSL 3 param API. Returns null on any failure. The result is a `shared_ptr<EVP_PKEY>` with `EVP_PKEY_free` as deleter.

#### `fetch_keys(url)`
Downloads the key document with curl (timeout, no signals), requires status 200 and a JSON object with a `keys` array. For every entry with `kty` = RSA and a non-empty `kid`, decodes `n` and `e` and builds the key. Returns a new `Keys` or empty on failure (it prints an error line to stderr on network failure). Blocking network call; it must not be called with `keys_mutex` held (and it is not).

#### `cached_key(id, stale, may_refetch)`
Under `keys_mutex`: sets `stale` (now >= expires) and `may_refetch` (now >= fetched + gap), returns the key or null.

#### `google_key(id)`
The lookup with refetch logic. Fast path: key found and not stale. Otherwise it takes `fetch_mutex`, looks again (another thread may have fetched meanwhile), returns if found-and-fresh or if nothing is stale and the gap has not passed. Otherwise it fetches. On success the cache is replaced. On failure the old keys stay, `fetched` is set to now and `expires` is pushed to at least now + gap, so a Google outage does not turn every login into a fetch. Returns the key or null.

#### `rs256_verify(key, data, signature)`
`EVP_DigestVerify` with SHA-256. True only on success.

#### `set_google_keys_url(url)`
Public. Under `keys_mutex` stores the URL and clears the cache (`keys = {}`), so the next token fetches again. Called by `add_routes`.

#### `verify_google_token(token, client_ids)`
Public. Steps, in order, each failing step returns empty:
1. The list of client ids must be non-empty (a game with Google on but no client ids can never verify), and the token must have exactly two dots.
2. Decode header, payload, signature.
3. Header must be a JSON object with `alg` == "RS256" and a non-empty `kid`. (So `none` and weaker algorithms are refused.)
4. Get the key with `google_key` and verify the signature over `header.payload`.
5. Parse claims. `iss` must be `https://accounts.google.com` or `accounts.google.com`. `aud` must be a string in `client_ids`. `exp` must be an integer in the future.
6. `email_verified` must be boolean true, `sub` and `email` non-empty strings. (Google serves other domains whose email may be unverified.)
7. `authority` is true for an address of `gmail.com`, and for one whose domain is in the claim `hd`: Google runs the mail of that company. An account of Google may carry an address at another provider that was checked once and long ago.
Returns `GoogleAccount{sub, email, exp, authority}`. Callers: `google_account` in `routes.cpp`. Note: there is no check of `nbf` or `iat`.

### `backend/src/players/stopped.cpp` — which games are cut off

Keeps an in-memory map `stopped`: game id to "until when" (empty optional = for good), guarded by `mutex`. Because it is memory only, it is empty after a restart; `follow_hold` rebuilds it for an account when something changes (see Things that bite). Also keeps an atomic pointer `sessions` to the link `SessionTable`.

#### `watch_sessions(table)`
Stores the pointer to the table. Called once from `add_routes`. (The rooms module has its own function with the same name in a different namespace.)

#### `stop_clients(game_id, until)`
Puts the game in the map (overwrites an older entry), then calls `table->remove_game(game_id)` so TCP/UDP sessions of that game vanish. The remove happens outside the lock. Callers: `games/routes.cpp` (game deleted), `network/homes.cpp`, and `follow_hold`.

#### `resume_clients(game_id)`
Erases the game from the map. Only `follow_hold` calls it.

#### `clients_stopped(game_id)`
True if the game is in the map. If its time is over, it erases it and returns false (lazy cleanup). Called by `link_call`, `main.cpp` (WebSocket loop) and `webtransport/server.cpp` (session loop).

#### `follow_hold(database, owner_id)`
Called after an account's hold changes. One SQL query lists every non-deleted game of the owner with: stopped now? (account `status` not `active` and `status_until` empty or in the future), the end time in epoch seconds (0 when none), and whether the game is locked (`locked_at`). For each game: locked means stopped for good (`stop_clients(id)`); not held means `resume_clients`; held means stopped until the time (or for good if time is 0). Callers: `network/homes.cpp`, `games/limit.cpp`, `site/users.cpp`.

### `backend/src/players/tokens.cpp` — make and check the signed tokens

Implements the four token types listed in `kTypes`: `opaque`, `jwt_hs256`, `jwt_eddsa`, `paseto_v4_public`. An opaque token is not made here (it is random text, made in `players.cpp`).

#### Constants
`kSecretSize` 32, `kEdKeySize` 32, `kEdSignatureSize` 64, `kIssuer` "ansekai", `kPasetoHeader` "v4.public.", `kTypes`, `kHs256Header` and `kEdDsaHeader` (the exact JSON text of the JWT headers). Headers are compared as whole text, so a token cannot choose its own algorithm (the classic "alg: none" trap).

#### `bytes`, `encode`, `decode`
`encode` is base64url without padding. `decode` is its strict inverse (same logic as in `google.cpp`).

#### `hmac(key, data)`
HMAC-SHA256, returns raw bytes.

#### `ed_sign(private_key, data)`
Ed25519 sign. Throws `std::runtime_error("token signing failed")` on failure.

#### `ed_verify(public_key, data, signature)`
Ed25519 verify. False on any failure.

#### `put_length(out, value)`
Appends a 64-bit little-endian number. Used by `pre_auth`.

#### `pre_auth(parts)`
The PASETO "pre-authentication encoding": count of parts, then for each part its length and bytes. Signing this (and not the plain concatenation) makes sure bytes cannot slide from one part into the next.

#### `iso_time(seconds)` / `read_iso_time(text)`
Make and read `YYYY-MM-DDTHH:MM:SS+00:00` (PASETO uses text times). The reader uses `sscanf` and `timegm`; it only accepts `+00:00` and returns empty otherwise.

#### `read_claims(claims, game_id, now, expires)`
Common last check: claims must be an object, `iss` must be "ansekai", `aud` must equal the game id, and if `exp` exists it must have been readable. Then expired if `exp <= now`. A token without `exp` never ends (the signature already proves the game made it).

#### `check_jwt(token, keys, game_id, now)`
Needs exactly three parts. The header text must equal the encoded HS256 header (then HMAC compared with `CRYPTO_memcmp`, constant time) or the encoded EdDSA header (then `ed_verify`). Any other header is Invalid. Then parses the payload, reads integer `exp`, calls `read_claims`.

#### `check_paseto(token, keys, game_id, now)`
Decodes after the `v4.public.` prefix; needs more than 64 bytes; the last 64 bytes are the signature, the rest is the JSON message. Verifies over `pre_auth({header, message, "", ""})` (footer and implicit assertion empty). Then reads `exp` as a text time and calls `read_claims`.

#### `make_token_keys()`
Makes a random 32-byte secret (`RAND_bytes`) and an Ed25519 pair. Throws `runtime_error` on failure. Caller: `token_settings` the first time a game needs keys.

#### `known_token_type(type)`
True if the text is in `kTypes`. Used by the panel route that sets the type.

#### `issue_token(type, keys, claims)`
Payload: `iss`, `sub` (player), `aud` (game), `jti` (session id), `iat`, and `exp` only if `expires_at != 0`. PASETO: times become ISO text, message plus signature is base64url-encoded after `v4.public.`. JWT: `header.payload.signature` with HS256 (when type is `jwt_hs256`) or EdDSA (any other type string, so only call it with a known type). Do not call it for `opaque`.

#### `signed_token(token)`
Just "contains a dot". Opaque tokens are made by `random_token` in `auth/crypto`, which gives hex text (random bytes as hex), so it never has a dot.

#### `check_token(token, keys, game_id, now)`
If the token starts with `v4.public.` goes to `check_paseto`, else to `check_jwt`. Note: the check works for any type, so tokens made before a type change stay valid.

### `backend/src/players/players.cpp` — the players database layer

All functions take a `Database&` (a connection). Most are one SQL statement. Tables used: `players`, `player_sessions`, `game_tokens`, `games`, `users`, `game_auth_methods`, `game_modules`.

#### Macros and constants
- `ANSEKAI_ISO_TIME(column)`: SQL text to format a timestamp as `YYYY-MM-DDTHH:MM:SSZ` in UTC.
- `kTokenSize` 32, `kSessionIdSize` 16: sizes passed to `random_token`.
- `kSecondsInDay`, `kExpiredLife` "30 days": expired sessions of a player are deleted when it is older than this at the next sign-in.
- `kGuestBatch` 25: guests deleted per statement. With full saves each takes a while, and every write of their game waits for the statement. `kGuestTime` 3 s: a sweep ends after this and goes on with the next tick.
- `ANSEKAI_IDLE_GUEST(days)`: SQL condition: no email and the latest of `last_seen_at`, `created_at` and the game's `guests_from` is older than `days`.
- `kMaxCheckedKeys` 10000: keys `game_of_key` can know at once.
- `kAccessQuery`: the big select that builds a `GameAccess`. It joins games, owner user, three auth-method rows (`email_password`, `guest`, `google`) and the module row for `$2`; `{}` is replaced with the WHERE. It uses `ANSEKAI_GAME_STOPPED("g","u")` from `games/games.hpp` for `stopped`. (The doubled braces are for `std::format`.)

#### `checked_mutex`, `checked_keys` (private)
Keys that opened a game on this server lately, each with the id of its game, behind a `std::shared_mutex`.

#### `ANSEKAI_PLAYER`, `player_from(row)` (private)
The columns of a `Player` as SQL, and a row of them to a `Player`; a NULL email means guest.

#### `to_hex`, `from_hex` (private)
Binary keys are stored as hex text in `game_tokens`. `from_hex` uses `std::stoi`, so bad hex would throw (only our own data is read).

#### `access_from(rows, module)` (private)
Empty rows give empty. Otherwise it calls `usage::cpu::charge(game_id)` ("work that learns its game from a key is counted for that game from now on"), fills the struct, and splits the comma lists `browser_modes`, `sdks`, `google_clients` with `views::split`. Edge: an empty list becomes one empty string element (splitting empty text gives nothing in C++ ranges, so (unclear: whether an empty list yields zero or one element; check `std::views::split` on an empty string if it matters)).

#### `find_access(database, api_key, module)`
Access by key (`g.api_key = $1`). Returns empty when no game has this key. A key with a letter outside of ASCII is none, the database isn't asked about it. After the query it remembers the key with its game in `checked_keys`, or forgets it when it opened nothing; above `kMaxCheckedKeys` another key leaves for it. Callers: `access_of`, `socket_accept`.

#### `game_of_key(api_key)`
The game of a key `find_access` checked here lately, empty for any other. It reads only memory under a shared lock, so a network thread may call it. The HTTP server sorts its jobs with it (`Sockets::game_of`); it opens nothing, every request still goes through `find_access`.

#### `find_access_by_id(database, game_id, module)`
Same by game id. Used when a session already knows the game: `link_call`, plugins, storage, rooms, loops.

#### `create_player(database, game_id, email, password)`
INSERT with the hashed password (`hash_password(password, game_id)`). A unique violation (email already used in this game) returns empty; other errors are rethrown.

#### `create_guest(database, game_id)`
Inserts a player with only a game id. Returns it.

#### `upgrade_guest(...)`
`UPDATE players SET email, password_hash WHERE id AND game_id AND email IS NULL`. No row updated means `NotGuest`. A unique violation means `EmailTaken`. `player` is set on `Done`. The id stays, so saves and files stay.

#### `google_player(database, game_id, account, created)`
Sign in or register with Google. Loops at most twice (to survive a race between two first sign-ins):
1. Find by `google_id`. Found: return it. When Google is the authority for the address and it still is the one of the player, it counts as proven and as sure from now on. So a player from before `email_sure_at` was there gets it with the next sign in.
2. In a transaction, "claim" a player that has the same email and no Google id: set `google_id` and set `password_hash = NULL`, and close every way into the account (`close_access`). A player that proved the address with a code is only claimed by the authority for it. Reason (from the code comment): Google checked the email, a registration did not, so someone could have registered another person's address first.
3. Otherwise INSERT a new player (`created = true`). On a unique violation (a race, or the email is held by a player with another Google account) it tries once more; after two rounds it returns empty.
Empty is turned into `409 email_taken` by the route.

#### `upgrade_guest_google(...)`
Like `upgrade_guest` but sets email and `google_id`, and the address counts as proven and as sure when Google is the authority for it. A unique violation returns `EmailTaken` (the route names it `google_taken`).

#### `sure_of(database, player_id)`
Did a mail from an address of ours or Google prove the address (`email_sure_at`)? `verified` says that somebody did, also a code over the mail account of the developer. That account is a server of the developer, so its word is enough for mails over the same account. An address of ours is shared by all games, so mails of code from there ask for this. Callers: `google_player` here, `again` and `ask` in `codes.cpp`. `game_mail` reads the column itself.

#### `verify_player(database, game_id, email, password)`
Selects by email, with the `access_epoch` of the account beside the hash. If no row, or the row has no password (a Google player, also one whose address the developer changed), it runs `waste_password_check` so the time is the same and nobody can learn which emails exist, and returns empty. Otherwise `verify_password`; false returns empty.

#### `token_settings(database, game_id)`
Reads `game_tokens`. If there is no row it makes keys, INSERTs with `ON CONFLICT DO NOTHING` (two first calls can race), and reads again. Returns type, days, keys (decoded from hex) and guest days. A side effect: reading may write. Callers: `create_session`, `session_player`, panel code, storage (it uses `keys.secret` to sign file links), realtime (secret for tickets).

#### `set_guest_days`, `set_token_settings`
Both call `token_settings` first (to make sure the row exists), then UPDATE. They do no checking of the values; the owner and range checks are in `games/modules.cpp` and `games/routes.cpp`.

#### `count_idle_guests(database, game_id, days)`
Count of guests that a cleanup with these days would delete (the panel preview). It calls `token_settings` first, so it can create the keys row of the game as a side effect.

#### `delete_rows(database, game_id, condition, value)` (private)
Deletes the players of a game that a condition names, in one transaction. It stands in line for the numbers of the game first (`data::line_up`), like every write of player data, and runs again when it met another transaction in the opposite order (`db::again_on_deadlock`). The keys of the cache know no rows, so `cache::drop_player` forgets them for each: one without an end would stay for good. The links below the mails a player got (`mail_links`) know its email and go in the same statement. Gives the rows that went.

#### `delete_idle_guests(database)`
Run by a tick (`main.cpp`, step "guests"). First, for games with cleanup on that are stopped now, sets `guests_from = now()`, so their guests' days start again when they return. Then it goes through the games with an idle guest in a random order and deletes `kGuestBatch` of them at a time with `delete_rows`. A game that fails is told in the log and holds up no other, a database that is away ends the sweep. Related rows go via the database (sessions, saves, files, seats in rooms by cascade/triggers; the code comment says triggers give the bytes back to the plan). Returns false when `kGuestTime` was over before the guests were, `main.cpp` then calls it again with the next tick.

#### `account_of(database, game_id)`
The account a game belongs to, empty when this server has no such game.

#### `list_players(database, game_id, search, offset, limit)`
Escapes `%`, `_` and `\` in the search so they are plain text, uses `ILIKE`. Guests match as an empty email (so an empty search finds them). Gets the total, the three game-wide numbers, and the page ordered newest first, with whether each player proved the email. A session counts as active when `expires_at` is NULL or in the future. Caller: `games/routes.cpp` (the panel route). The MCP tool `list_players` does not call it directly: it calls the HTTP route `/api/game/players`.

#### `delete_player`, `reset_sessions`
Delete with game check through `delete_rows` (returns whether a row went). `reset_sessions` checks in a transaction that the player exists in this game, then calls `close_access`.

#### `close_access(database, player_id, keep_token)`
Closes every way into an account that is open now: `access_epoch` goes up, the sessions go but the one of `keep_token`, and the tickets of its codes end. Tickets are closed and not deleted, because the mails of a day are counted from them. The number goes up first: a sign in on its way holds the row for reading, so its session is there to be deleted or it finds the new number and opens none. Call it inside of the transaction that changes what the account opens with. Callers: `google_player`, `reset_sessions`, `set_email`, `reset_password`, and `reset` and `confirm` in `codes.cpp`.

#### `player_by_email(database, game_id, email)`, `has_password(database, player_id)`
The player with an address, nothing about a password is checked. And whether a player has a password: one of Google may have none.

#### `set_email(database, game_id, player_id, email)`
Puts a player on another address, for one that lost the mailbox or typed it wrong. The panel calls it (`games/routes.cpp`). Nobody proved the new address, so `email_verified_at` and `email_sure_at` go, the Google account is taken off, and `close_access` ends every session. An account that only had Google gets an empty password that opens nothing, a new one comes with a code to the new address or from the developer. `NotGuest` when the game has no such player with an email, `EmailTaken` when somebody has the address.

#### `reset_password(database, game_id, player_id, password)`
Hashes first (slow, outside the transaction), then in a transaction updates only players that have an email (a guest's password would be useless) and calls `close_access`. False when no such player.

#### `create_session(database, player)`
Reads the game's token settings. Computes `expires` (0 for never). Token: random for `opaque`, else `issue_token` with a random session id. Deletes this player's sessions that expired more than 30 days ago ("so a late client hears expired and not unknown"). Inserts the SHA-256 hash of the token (the raw token is never stored), but only while `access_epoch` is still the one of `player`. The row of the player is read `FOR SHARE` in the same statement, so a change of the account waits until the session is there to be closed. Updates `last_sign_in_at` and `last_seen_at`. Returns the token and the expiry text, or nothing when the account closed since the player was read, like by a new password.

#### `session_player(database, game_id, token, player)`
Empty token gives `Missing`. If the token has a dot, `check_token` runs first with no query: Invalid gives `Missing`, Expired gives `Expired`. Then the token hash is looked up in `player_sessions` joined with `players` for this game id (so a token only works for its own game). No row: `Missing`. Expired row: `Expired`. Otherwise fills `player`, and if `last_seen_at` is older than one day it updates it (once a day is enough for cleanup counted in days, and keeps a write off most calls). Returns `Active`.

#### `delete_session(database, game_id, token)`
Deletes the session of this token hash for this game. Logout.

### `backend/src/players/codes.cpp`: tickets and codes

A ticket is what the game client holds, the code comes to the mailbox. Only both together do something. The mail itself is written and sent by [game_mail](../backend-game-mail/part-2.md#senderhpp-and-sendercpp-the-thread-that-sends).

#### Constants
- `kLetters`: 32 letters and digits, without the ones that look alike (no 0, 1, I, O).
- `kCodeLetters` 8, `kTicketBytes` 32.
- `kMaxTries` 5: tries of one ticket.
- `kLife` 60 minutes: a ticket and its code from when it was asked for, the same for every address, with a mail or without one. The mail says 30, the rest is for its way.
- `kMailsAtOnce` 3: mails of one purpose to one player in ten minutes. `kMailsADay` 10: then one an hour.
- `kMaxTickets` 1000: tickets without a mail of one address and purpose, the oldest go first.

#### `letters_of(code)` (private)
What a player typed as the letters of a code. Small letters, spaces and dashes are fine. At most 64 signs are looked at.

#### `room_for(database, wish)` (private)
May this player get another mail of this kind now. It counts the tickets with a mail of the last day. To an address nobody proved, and to a new address, all mails of the game count together, whatever they are for and whoever asked. When these ten are used up, one an hour is left for a new password, so no stranger uses up what the owner of the mailbox needs to get in.

#### `take_try(database, game_id, ticket, purposes)` (private)
Takes one try of a ticket before anything is compared, in one `UPDATE`. Guesses sent at once each take one, the sixth finds none left. The ticket has to be of this game and purpose, in time, and with the `access_epoch` the account has now.

#### `enum class Match`, `right_code(database, player_id, purpose, address, what, to, typed)` (private)
Is the code right? Any code of a mail that is still good counts, whichever of them the player opened. It compares all of them in constant time (`auth::same_text`). The answer is a `Match`: `None`, `Right`, or `Ours` when the ticket of this code has `ours`, so the mail came from an address of ours and went through no server of the developer. Only `Ours` sets `email_sure_at`.

#### `code_of(purpose, ticket_hash, address)`
The eight letters. They are 40 bits of an HMAC-SHA256 over the purpose, the hash of the ticket and the address, with a key of its own from the key file of the server (`secrets::derived("player codes")`). So the code is in no table, and the same mail sent twice says the same. Empty without a key file. `game_mail/sender.cpp` calls it when the mail is written.

#### `again(database, player)`
May a player who proved the address prove it once more? Yes when the codes of the game go out from an address of ours now (`code_account`) and the proof there is isn't sure (`sure_of`). It is for a game that sent over its own mail account before and has an address of ours now: its players keep their accounts and type one more code. Caller: the route `verify`.

#### `ask(database, wish)`
Makes a ticket. Empty when the game has no mail account that can send. In one transaction and one player at a time: tickets without a mail above `kMaxTickets` go, `room_for` decides about a mail, the row goes into `player_codes`, and `game_mail::add_code` puts the mail in line. An address without a player, one that is none for a mail, and one that had enough mails get a ticket too, only without a mail. All of them live the same `kLife`. A ticket without a mail opens with the code of a mail that is in the inbox already. A change from a proven address puts a second mail in line, to the address the account leaves.

The row says in `ours` whether the mail goes out from an address of ours. When the mail moves to an own account of the game later, `settle_ready` in `game_mail/sender.cpp` takes that back. `add_code` also hears whether the address is proven, that decides which part of the day the mail may use and how it looks. For an address of ours only a sure address counts as proven there.

#### `reset(database, game_id, ticket, code, password)`
A new password with a code. The hash is made only for a right code and outside of any transaction, it takes its time. Then in one transaction the ticket ends, the password is set and `close_access` closes the rest. Whoever read the mail has the address, so it is proven, and sure when the code came from an address of ours. A Google account that was linked before anybody proved it is taken off.

#### `confirm(database, player, token, ticket, code, current_code)`
Proves the address, or moves the account to the new one. The ticket has to be of this player. A move from a proven address wants the code of both mailboxes. An address that was proven after the change was asked for wasn't asked, so that change goes nowhere. After a move only the session that did it stays. `Taken` when somebody has the address meanwhile.

A right code from an address of ours sets `email_sure_at` too. One over an own account leaves a sure address sure, but after a move the new address isn't: nobody proved that one to us. `verified` in the answer stays false for a player who proved the address before, so `player.verified` fires once.

### `backend/src/players/routes.cpp` — client routes, the gate and the message router

Constants: `kBearer` "Bearer ", `kMinPasswordSize` 8, `kMaxPasswordSize` 128, `kMaxGoogleTokenSize` 4096, `kGoogleAgainSeconds` 120 (a client that lost the answer may send its Google token again this long), `kGuessWindow` 15 minutes with `kGuessesFromOne` 10, `kGuessesFromAll` 50 and `kGuessesFew` 3 (wrong passwords of one player: from one address, from everywhere, and what each address has after that), `kGuessesOfAddress` (a `limits::Rule`: 50 wrong passwords of one address in a game in `kGuessWindow`, whoever they are of), `kEmailChecks` (a rate rule `limits::Rule`: scope same IP, window 3600 s, 100 requests, `block_seconds` 0), `kCodesOfLine` (the same with 300, for a whole line of IPv6 that asks for codes).

Everything in the anonymous namespace is private; the exported functions are at the bottom.

#### `to_hex`, `from_hex` (private)
Hex helpers for the link answer. This `from_hex` uses `from_chars`, rejects odd length and bad characters, and returns empty.

#### `algorithm_of(key_exchange)`
`ml_kem_512` / `ml_kem_768` to the name; anything else gives `ML-KEM-1024`.

#### `player_json(player)`
`{"id","email" (null for guest),"guest","verified"}`.

#### `text_field(body, name)`
String field or empty (never throws on wrong type).

#### `sdk_of(request)`
Takes `X-Ansekai-SDK` (like `godot/1.0.1`), keeps the part before `/`, lowercases it.

#### `access_of(request, module)`
Reads `X-Ansekai-Key`, calls `find_access` on the thread's connection, and sets `client_sdk`. Empty header gives empty.

#### `own_road(access, module)`
For a plugin-only connection (module name is a plugin key): if the game has no own settings for that plugin module, the access of the general `plugins` module is used instead. Otherwise unchanged.

#### `bearer_token(request)`
Text after `Bearer ` in `Authorization`, or empty.

#### `signed_in(player, status)`
Creates a session and answers `{player, token, expiresAt}` with the given status (201 new, 200 old). 401 `invalid_credentials` when the account closed while the sign in was on its way.

#### `email_checks(access, ip)`
A rate limit per game and IP for routes that tell whether an email exists (register and upgrade) or send a code (through `code_checks`): 100 answers per hour per address. Returns status 0 when allowed; else an error with `retryAfter` and a `Retry-After` header. Has a function-static `Limiter`.

#### `register_player(access, body, ip)`
Needs `email_password` on (else 403 `method_disabled`). Normalizes email; empty gives 400 `invalid_email`; password length 8-128 else 400 `invalid_password`; then the email limit; `create_player`; empty gives 409 `email_taken`; fires plugin event `player.registered`; answers 201.

#### `wait_for(seconds)`
The 429 `rate_limited` answer with `retryAfter` and a `Retry-After` header. Callers: `check_password`, `code_checks`.

#### `check_password(access, email, password, ip, refusal)`
Every place that takes a password comes here: `login` and `change_email`. A password over 128 gives 401 `invalid_credentials` at once (a long password would only make the hash slow). Then two counters of wrong passwords, in every game, with limits of its own or without: a static `Limiter` for the address in this game (`kGuessesOfAddress`), and a static `limits::Guesses` for the player (`game id|email`). Either one full answers with `wait_for`, before the password hash runs. `verify_player`; wrong gives 401 `invalid_credentials` (same text for wrong email and wrong password). A right one gives both tries back, so many players behind one address sign in as they like. Returns the player, or nothing with the answer in `refusal`.

#### `login(access, body, ip)`
403 `method_disabled` if emails are off. `check_password`, then it fires `player.signed_in` and answers 200 through `signed_in`.

#### `locale_of(body)`, `player_of(access, token, refusal)`, `code_fields(body, ticket, code)`, `wrong_code(answer)`
`tr` or `en` for a mail. The player of a token, or 401 `not_signed_in` / `token_expired`. The ticket and the code of a body, longer ones than this server makes aren't looked at. An `Answer` as 409 `email_taken`, 400 `wrong_code` or 400 `code_expired`.

#### `code_checks(access, ip)`
How often one address asks for codes: `email_checks`, and 300 an hour for its whole line of IPv6 (`limits::line_of`).

#### `forgot(access, body, ip)`
403 `method_disabled`, 400 `invalid_email`, the limits, then `codes::ask` for a new password. Whether the address has a player shows nowhere: every address gets a ticket. 503 `mail_off` when the game has no mail account that can send.

#### `reset(access, body)`
A new password with a ticket and a code. The length of the password is checked first, so a short one costs no try. Fires `player.verified` when the address is proven for the first time. Answers `{}` and opens no session: whoever has the new password signs in with it.

#### `verify(access, body, token, ip)`
The signed in player asks for a code to its own address. 409 `no_email` for a guest, 409 `already_verified`, 400 `invalid_email` for an address no mail can go to. A player who is verified gets a ticket all the same while `codes::again` says that another proof is worth something.

#### `change_email(access, body, token, ip)`
Asks for a code to a new address. A session alone isn't enough, it may be a lost phone: the password is checked with `check_password` before anything about the new address is said. An account without a password has to prove its address first (409 `verify_first`). 409 `email_taken` when somebody has the new one. Answers `{ticket, currentCode}`: `currentCode` is true when the address the account leaves has to agree with a code of its own.

#### `confirm(access, body, token)`
The code of `verify` or `change_email`, with `currentCode` for the second one. Answers `{player}` and fires `player.verified` the first time.

#### `google_account(access, body)`
Reads `idToken` (empty or over 4096 chars gives empty), verifies with the game's client ids, and normalizes the email. Then the token is used up: its hash (with the game id) goes into `google_tokens_used` until the token runs out, and rows that ran out are deleted. A token signs in once; the same token again is accepted for `kGoogleAgainSeconds` after its first use, for a client that lost the answer, and gives empty after that. Callers: `google`, `upgrade`.

#### `google(access, body)`
403 if Google is off; 401 `invalid_google_token`; `google_player`; empty gives 409 `email_taken`; fires `player.registered` when new else `player.signed_in`; 201 or 200.

#### `guest(access, body)`
403 if guests are off. Creates a guest, fires `player.registered`, 201.

#### `upgrade(access, body, token, ip)`
For a signed-in guest. The body has `idToken` for Google, or email and password. Checks the method is on, checks the session (401 `not_signed_in` / `token_expired`), then does the Google path (errors: 401 `invalid_google_token`, 409 `google_taken`, 409 `not_a_guest`) or the email path (same checks as register, the email limit, 409 `email_taken` / `not_a_guest`). On success answers `{player}` with no new token (the session continues).

#### `me(access, token)`
`player_of`, answers `{player}`.

#### `logout(access, token)`
`delete_session`, answers `{}`. Never errors for a bad token.

#### `with_cors(response)`
Adds `Access-Control-Allow-Origin: *` and an exposed-headers list. Game keys are public and browser games run on other addresses, so any origin is allowed.

#### `preflight(request)`
Answers `OPTIONS` with 204, allowed methods `GET, POST, OPTIONS`, a list of allowed headers (including `X-Ansekai-Key`, `X-Ansekai-SDK`, `X-Ansekai-Ticket`, `Range`), max-age 86400.

#### `over_link(access)`
True when the module mode is `tcp` or `udp`.

#### `browser_list(access)`
Comma text of the browser modes.

#### `with_protocol(response, access)`
If the module mode is not `http`, adds `X-Ansekai-Protocol: <mode>`. If over a link also adds `X-Ansekai-Browser`. This tells a client where the module wants it.

#### `wrong_connection(access, transport)`
True when the module is `exclusive`, the transport is non-empty and differs from the module mode, with two exceptions: HTTP is allowed when the game ships the Web SDK, and a browser transport that is in `browser_modes` is allowed while the module is on TCP/UDP.

#### `refused(access, ip, transport)` — the gate
Checks in this order and returns the first error (status 0 = allowed):
1. `access.stopped` gives 403 `game_stopped`.
2. `!sdk_access` gives 403 `sdk_disabled`.
3. If the client SDK is an engine SDK (`games::engine_sdk`) that the owner turned off, 403 `sdk_off` with the name. (The header is a name, not proof; the key still lets in.)
4. Module other than `auth` and `data` while `usage::over_limit(game)`: 403 `overage_limit`. (Sign-in and saves keep working; the plan pays for them.)
5. `wrong_connection` gives 403 `wrong_connection` with the module's protocol (and the browser list for links).
6. The game's rate limit: parses `limits` JSON into a policy, checks per game+module and IP, records `metrics::game_call`. A deny gives its status and code, with `retryAfter` and `Retry-After` when known.
Public wrapper: `check_gate`. "This comes before anything costly" (like the password hash).

#### `http_call(request, run)`
The common HTTP path for JSON routes: parse JSON (must be an object and `Content-Type` JSON, else 400 `invalid_request`), find access (401 `invalid_key`), the gate, run the handler, count `game_error` on status 500 or more, add protocol headers.

#### `http_token_call(request, run)`
Same without a body; hands the handler the bearer token. Used by `logout` and `me`.

#### `open_link(config, sessions, request)`
`POST /api/link/session`. Reads `module` from the body (default `auth`). The module must be a known module or plugin key and must not be HTTP-only (else 400 `invalid_module`). Access via `own_road`, the gate with an empty transport (skips the connection check), then `link_session`.

#### `link_session(config, sessions, request, access, session_game)` (public)
Refuses (403 `tls_required`) if the request is not secure, unless `config.insecure_link` is on (keys must not travel in the clear). If the module's `key_exchange` is not `tls`, the body must carry `publicKey` in hex; it runs `link::encapsulate` (ML-KEM) and on failure answers 400 `invalid_public_key` naming the expected `keyExchange`. Creates a link session (`sessions.create` with the address of the request and the game of `access`, which a session of a room counts for too; a null result, when the table or the share of the game or the address is full, gives `busy_response`). Marks a session of a room as `once`, its moves are sent once. Adds the caller's IP (without `::ffff:`) to `proven_ips`. Answers 201 with `sessionId`, `key`, `encryption`, `keyExchange`, `mode`, `tcpPort`, `udpPort`, and (with ML-KEM) `ciphertext`; the session key is then replaced by `derive_key(secret, key)`. `session_game` may be a room key (called from `rooms.cpp` with a socket key).

#### `add_client_route(router, method, path, handler)`
Registers a Blocking route wrapped in a `usage::cpu::Scope` (time before the game is known still counts) and `with_cors`, plus an `OPTIONS` preflight. Used by data, realtime, storage, plugins, network and rooms.

#### `client_cors(response)`, `add_client_preflight(router, path)`
Public wrappers for streaming routes that answer on their own.

#### `request_access(request, module)`, `request_token(request)`
Public wrappers of `access_of` and `bearer_token`.

#### `check_gate`, `name_protocol`
Public wrappers of `refused` and `with_protocol`.

#### `add_routes(router, config, sessions)`
Calls `watch_sessions` and `set_google_keys_url`, then adds: `POST /api/players/register`, `login`, `guest`, `google`, `upgrade`, `logout`, `GET /api/players/me`, `POST /api/players/forgot`, `reset`, `verify`, `email`, `confirm`, `POST /api/link/session`, and `GET /api/link/webtransport` (answers `{"webtransport": info}`, null when the server has none). That last route has no key, no CORS wrapper and no gate.

#### `link_call(game_id, transport, ip, channel, message)`
The router for messages that come from the link server, WebSocket and WebTransport. Opens a CPU scope for the game. The private lambda `reply` builds `{"status","body"}` and adds `protocol`, `browser`, `lane`, `files` only when set (keeps packets small). Order: stopped game gives 403; parse (400 `invalid_request`); `method` like `module.name`; find access by id (module `plugins` for rooms, own module for data, realtime, plugins, storage, cache, else `auth`; 401 `invalid_key` if the game is gone); for plugins `call_access` and `lane_of`; if the module mode differs from the transport the answer names the right protocol; the gate (for `realtime` with a 403 it clears the channel so a client that lost its access stops hearing); then dispatch to `data`, `realtime`, `plugins`, `storage` (adds the file road), `cache`, `rooms` `client_call`, or the `auth.*` methods (`register`, `login`, `guest`, `google`, `upgrade`, `me`, `forgot`, `reset`, `verify`, `email`, `confirm`, `logout`); anything else gives 404 `unknown_method`. Any exception is caught: logged to stderr and 500 `server_error`. Note `json::parse(response.body)` in `reply` throws on a non-JSON body. Every `reply` call except the first (stopped game) and the catch itself is inside the `try`, so such a throw becomes 500 `server_error`. Callers: `main.cpp` (the link server's message handler) and `socket_message`.

#### `socket_accept(request, game_id)`
Decides a WebSocket upgrade. Browsers cannot add headers, so `module` and `key` come from the query string. The module defaults to `realtime`. Same module checks, `own_road`, SDK name, the gate (empty transport). On success sets `game_id` and returns status 0. Callers: `main.cpp` (when no `ticket` query) and WebTransport.

#### `socket_message(game_id, ip, channel, message, transport)`
Wraps `link_call`: the answer is `{"id": <the id of the message>, "reply": <link_call answer>}` so the client can match answers. Default transport `websocket`; WebTransport passes `webtransport`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMinPasswordSize` / `kMaxPasswordSize` | 8 / 128 | Password length range (max is also checked at login) |
| `kMaxCheckedKeys` | 10000 | Keys `game_of_key` knows at once |
| `kMaxGoogleTokenSize` | 4096 | Longest accepted Google ID token text |
| `kGoogleAgainSeconds` | 120 | How long a used Google token may be sent again |
| `kGuessWindow`, `kGuessesFromOne`, `kGuessesFromAll`, `kGuessesFew` | 15 min, 10, 50, 3 | Wrong passwords of one player from one address, from everywhere, and from each address after that |
| `kGuessesOfAddress` | per IP and game, 15 min, 50 | Wrong passwords of one address in a game |
| `kEmailChecks` | per IP, 3600 s, 100 | Answers about emails (register, upgrade, codes) an address may get per hour |
| `kCodesOfLine` | per line of IPv6, 3600 s, 300 | Codes a whole line may ask for |
| `kCodeLetters`, `kMaxTries` | 8, 5 | Letters of a code, tries of a ticket |
| `kLife` | 60 min | Life of a ticket and of its code, the same for all |
| `kMailsAtOnce`, `kMailsADay` | 3 in 10 min, 10 | Mails with codes, then one an hour |
| `kBearer` | `Bearer ` | Authorization prefix |
| `kTokenSize` / `kSessionIdSize` | 32 / 16 | Sizes for random opaque token and JWT `jti` |
| `kExpiredLife` | 30 days | Expired sessions stay this long before cleanup at next sign-in |
| `kGuestBatch`, `kGuestTime` | 25, 3 s | Guests deleted per statement, and how long one sweep takes at most |
| `kSecretSize`, `kEdKeySize`, `kEdSignatureSize` | 32, 32, 64 | Key and signature sizes |
| `kIssuer` | `ansekai` | `iss` of every token |
| `kTypes` | opaque, jwt_hs256, jwt_eddsa, paseto_v4_public | Token types |
| `kTimeoutSeconds` (google) | 10 | Key fetch timeout |
| `kDefaultKeyLife` / `kRefetchGap` | 3600 s / 60 s | Google key cache life and refetch gap |
| `config.google_keys_url` | from config | Where Google's keys are read |
| `config.insecure_link` | from config | Allows `/api/link/session` over plain HTTP |
| `config.tcp_port`, `config.udp_port` | from config | Ports told to the client |
| Headers | `X-Ansekai-Key`, `X-Ansekai-SDK`, `X-Ansekai-Protocol`, `X-Ansekai-Browser`, `X-Ansekai-Lane`, `X-Ansekai-Files`, `X-Ansekai-Ticket` | Client headers and answers |
| Error codes | `invalid_key`, `invalid_request`, `method_disabled`, `invalid_email`, `invalid_password`, `email_taken`, `google_taken`, `not_a_guest`, `invalid_credentials`, `invalid_google_token`, `not_signed_in`, `token_expired`, `mail_off`, `wrong_code`, `code_expired`, `no_email`, `already_verified`, `verify_first`, `rate_limited`, `game_stopped`, `sdk_disabled`, `sdk_off`, `overage_limit`, `wrong_connection`, `tls_required`, `invalid_public_key`, `invalid_module`, `unknown_method`, `server_error` | What clients see |
| Plugin events fired | `player.registered`, `player.signed_in`, `player.verified` | Sent to the game's plugins |

## Things that bite

- **The stop list is memory only.** After a restart it is empty. It is rebuilt only when `follow_hold` runs for an account. (unclear: whether startup calls `follow_hold` for every owner; no caller at startup was found in the files grepped.) `stop_clients` for a deleted game in `games/routes.cpp` is never undone (`resume_clients` is only called inside `follow_hold`).
- **`refused` order matters.** The stopped check is first and the rate limit last, so a stopped game never spends rate budget. The password hash must stay behind the gate, and in `check_password` behind the counters of wrong passwords.
- **`overage_limit` skips `auth` and `data`** on purpose. Do not add costly work to these modules without thinking about it.
- **Same message for wrong email and wrong password.** Keep it so, and keep `waste_password_check` for missing emails and Google players, or timing leaks which emails exist.
- **A Google token signs in once.** A client asks Google for a new one at every sign-in; tests that sign in twice need two tokens.
- **Google claim step.** A password registration is cancelled (hash set NULL, sessions deleted) when the real owner signs in with Google. That is on purpose. An address that was proven with a code is only taken by the authority for it.
- **`forgot` says the same to everybody.** Don't add an answer, a delay or a log line that tells whether an address has a player.
- **`verified` isn't `sure`.** Whoever sends something from an address of ours asks `sure_of`, everybody else `verified`. The game client only hears `verified`.
- **Old players aren't sure.** Migration 206 fills nothing in: nobody can tell any more which way an old code went. A sign in with Google or one more code brings it.
- **An empty password hash opens nothing.** `set_email` leaves an empty text for an account that only had Google. Check `password_hash <> ''`, not only NULL.
- **Whatever changes how an account opens calls `close_access`** in its transaction. A new session needs the `access_epoch` that was read with the check, so pass the same `Player` on.
- **Tokens stay valid after a type change.** `check_token` accepts any type. Never remove keys from `game_tokens`, or old tokens fail.
- **Tokens are stored hashed.** Only `sha256_hex(token)` is in `player_sessions`. A signed token must also have a row, so logout and reset really close it.
- **Two copies of base64url** (`google.cpp`, `tokens.cpp`). Fix a bug in both.
- **Keys are bytes in memory, hex in the database.** Mixing them up breaks signing.
- **`from_hex` in `players.cpp` throws** on bad hex (`std::stoi`); the one in `routes.cpp` returns empty.
- **`TokenClaims` fields have no defaults.** Forgetting `expires_at` gives garbage and an unwanted expiry.
- **Thread connection.** All code uses `db::thread_connection()`; routes are `Blocking`, so they run on worker threads where this is valid. Do not use it from the event loop.
- **Google fetch blocks a worker** for up to 10 s, with `fetch_mutex` held, so other Google logins wait for it.
- **`link_session` mutates `session->key` after creating it.** It is safe only because the id leaves with the answer; do not publish the session id earlier.
- **`add_routes` order:** `watch_sessions` must run before any game can be stopped, otherwise TCP/UDP sessions are not removed.
- **Migrations are append-only** in this project: if you need a new column for players, add a new migration number, do not edit an old one.

## How to change it

**Add a new sign-in method (for example Apple).**
1. Add a method row in `game_auth_methods` (new migration) and read it in `kAccessQuery` (`players.cpp`), then add a bool and any lists to `GameAccess` in `players.hpp` and fill them in `access_from`.
2. Add a verifier like `google.cpp` (a new file in `src/players`, a header, and add the file to the build list).
3. Add storage functions next to `google_player` / `upgrade_guest_google` (new column in a new migration).
4. Add a handler in `routes.cpp` like `google`, register `POST /api/players/<name>` in `add_routes` and an `auth.<name>` branch in `link_call`.
5. Add a CHANGELOG line and update the panel and SDKs (other repos).

**Add a new purpose of a code.**
1. Add a constant in `codes.hpp` and the purpose to the CHECK of `player_codes` in a new migration.
2. Add a handler in `routes.cpp` with `code_checks` and `codes::ask`, its route and its `auth.<name>` branch in `link_call`.
3. Add what the code does in `codes.cpp`: `take_try` first, then `right_code`, then one transaction that ends the ticket.
4. Add the mail, see [game_mail](../backend-game-mail/part-2.md#how-to-change-it).

**Add a new token type.**
1. Add its name to `kTypes` in `tokens.cpp`.
2. Add the signing branch in `issue_token` and a check branch in `check_token` (follow `check_jwt`: exact header compare, constant-time compare, then `read_claims`).
3. `known_token_type` then lets the panel route accept it. Keep old types readable.

**Add a new gate rule (a new reason to refuse a client).**
Edit `refused` in `routes.cpp`. Put cheap checks before the rate limit. Add a field to `GameAccess` and the SQL in `kAccessQuery` if the rule needs data, and add the error code to the SDKs.

**Add a new client route for a module.**
Call `ansekai::players::add_client_route(router, "POST", path, handler)` from the module's own `add_routes`. In the handler use `request_access(request, "<module>")`, then `check_gate` and `name_protocol`, and `request_token` for the player token. For the link, add a `<module>_call` flag and branch in `link_call` and pass the module name to `find_access_by_id`.

**Stop or resume a game for a new reason.**
Call `stop_clients(game_id, until)` when the reason starts. For an account-wide reason, extend the SQL in `follow_hold` so one place decides stop or resume.
