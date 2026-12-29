# backend-players: module index

## What this module is

Ansekai is a backend for games. A game owner makes a "game" in the panel and gets an API key. The game's clients use that key to talk to the server. This module (`backend/src/players` and `backend/include/ansekai/players`) is the first door they pass through.

It does six things:
1. Stores the **players** of a game (email and password, Google, or guest) and opens **sessions** for them.
2. Makes and checks signed **tokens** (JWT HS256, JWT EdDSA, PASETO v4 public, or opaque random).
3. Checks **Google ID tokens** with Google's public keys.
4. Remembers **stopped games** (deleted, locked, account held) and kicks their clients.
5. Holds the **client routes** (`/api/players/*`, `/api/link/*`) and the **gate** (`refused`) that every module asks first.
6. Sends **codes** to mailboxes: for a forgotten password, to prove an address and to move to another one. The mails go out through [game_mail](../backend-game-mail/README.md).

Project words: **Tsunagi** is the io_uring network engine. **Kura** is the object store. **main** is the server with the panel and database; a **node** runs game traffic. A **module** is a game feature (`auth`, `data`, `realtime`, `storage`, `cache`, `plugins`, `rooms`). The **link** is the TCP/UDP road. A **room** is a small match. A **plugin** is Luau code of the game owner; **Kumi** is the visual/Luau scripting.

## Where it sits

- Called by: game clients (HTTP), the link server, WebSocket and WebTransport code (`main.cpp`, `webtransport/server.cpp`), and the panel routes in `games/`, `site/`, `network/`.
- Calls: the database, `auth/crypto` (password hash, random token), `game_mail` (puts a mail with a code in line), `site/secrets` (the key of the codes), `limits` (rate limit), `usage` (CPU charge, over-limit), `metrics`, and the modules `data`, `realtime`, `plugins`, `storage`, `cache`, `rooms` when it routes link messages.
- Other modules call it to find the game of a key (`request_access`, `find_access_by_id`) and to pass the gate (`check_gate`).

## Files

| File | What it holds | Part and anchor |
|---|---|---|
| `include/ansekai/players/google.hpp` | `GoogleAccount`, `set_google_keys_url`, `verify_google_token` | [part-1](part-1.md#backendincludeansekaiplayersgooglehpp--public-face-of-the-google-token-check) |
| `include/ansekai/players/players.hpp` | `Player`, `GameAccess`, `TokenSettings`, session and list types, player functions | [part-1](part-1.md#backendincludeansekaiplayersplayershpp--types-and-functions-for-players-sessions-and-the-game-access-record) |
| `include/ansekai/players/codes.hpp` | `Wish`, `Answer`, `Done`, `Confirmed`, the functions of the codes | [part-1](part-1.md#backendincludeansekaiplayerscodeshpp-types-and-functions-of-the-codes) |
| `include/ansekai/players/routes.hpp` | the shared door for other modules | [part-1](part-1.md#backendincludeansekaiplayersrouteshpp--what-other-modules-may-call) |
| `include/ansekai/players/stopped.hpp` | the stop list API | [part-1](part-1.md#backendincludeansekaiplayersstoppedhpp--the-stop-list) |
| `include/ansekai/players/tokens.hpp` | `TokenKeys`, `TokenClaims`, `TokenCheck`, token functions | [part-1](part-1.md#backendincludeansekaiplayerstokenshpp--token-types-and-functions) |
| `src/players/google.cpp` | key cache, RS256 check, `verify_google_token` | [part-1](part-1.md#backendsrcplayersgooglecpp--verify-a-google-id-token-without-calling-google-per-player) |
| `src/players/stopped.cpp` | stopped map, `stop_clients`, `follow_hold` | [part-1](part-1.md#backendsrcplayersstoppedcpp--which-games-are-cut-off) |
| `src/players/tokens.cpp` | sign and check the four token types | [part-1](part-1.md#backendsrcplayerstokenscpp--make-and-check-the-signed-tokens) |
| `src/players/players.cpp` | SQL for players, sessions, token settings, guest cleanup, `kAccessQuery` | [part-1](part-1.md#backendsrcplayersplayerscpp--the-players-database-layer) |
| `src/players/codes.cpp` | tickets, codes, how many mails, a new password, another address | [part-1](part-1.md#backendsrcplayerscodescpp-tickets-and-codes) |
| `src/players/routes.cpp` | handlers, the gate `refused`, `link_call`, WebSocket helpers | [part-1](part-1.md#backendsrcplayersroutescpp--client-routes-the-gate-and-the-message-router) |

Architecture of the module: [backend/src/players/ARCHITECTURE.md](../../../backend/src/players/ARCHITECTURE.md). Turkish: [../../tr/backend-players/README.md](../../tr/backend-players/README.md).

## Key concepts

- **GameAccess**: what an API key says about its game for one module. Loaded by one SQL query, passed through every request.
- **Wrong passwords**: every game counts them per player and per address (`check_password`), with limits of its own or without. A right password is free.
- **The gate (`refused`)**: one function that decides if a client may use a module now. Order: stopped, sdk off, overage, wrong connection, rate limit.
- **Session token**: only its SHA-256 hash is stored. A signed token also needs a row.
- **Token types**: `opaque`, `jwt_hs256`, `jwt_eddsa`, `paseto_v4_public`. Old tokens stay valid after a type change.
- **Guest**: a player with no email. Can be upgraded to email or Google without losing its id. Idle guests can be deleted by days.
- **Google claim**: Google sign-in takes over a password-registered player with the same email and clears its password. An address the player proved is only taken by the authority for it.
- **Ticket and code**: the client gets a ticket at once, the code comes to the mailbox, and only both together do something. The code is in no table.
- **Verified**: the player proved the email, with a code or through Google. Server code may only write to such players.
- **Sure**: a mail from an address of ours or Google proved it (`players.email_sure_at`, `sure_of`). A code over the mail account of a developer proves the address to the developer alone. Mails of code from an address of ours only go to players whose address is sure.
- **`access_epoch`**: a number of the account that goes up when its old ways in close (`close_access`). What began before opens nothing.
- **Stop list**: memory map of games whose clients are cut.
- **link_call**: the router for messages from TCP, UDP, WebSocket, WebTransport.

## Reading order for a newcomer

1. "What this part is" and "How it works from start to finish" in [part-1](part-1.md#what-this-part-is).
2. `players.hpp` (types), then `GameAccess`.
3. `routes.cpp`: `refused`, `http_call`, `check_password`, `login`, then `link_call`.
4. `players.cpp`: `create_session`, `close_access`, `session_player`, `google_player`. Then `codes.cpp`: `ask`, `reset`, `confirm`.
5. `tokens.cpp`, then `google.cpp`.
6. `stopped.cpp`.
7. "Things that bite" and "How to change it" at the end of part-1.
