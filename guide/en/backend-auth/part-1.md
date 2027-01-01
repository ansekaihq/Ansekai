# backend-auth — part 1: accounts, codes, crypto, deploy keys, Google, plans

## What this part is

Words first. **Ansekai** is a game backend you can host yourself: it stores accounts, saves, rooms, scripts and so on for games. **Tsunagi** is the io_uring network engine under it. **Main** is the central Ansekai server (it owns the database of accounts). A **node** is an extra server that joins the network and serves players near them. A **home** is the node (or the main) where one game lives. A **plugin** is a Luau script a game owner uploads that runs on the server. A **loop** is a plugin-like script that runs on a timer. A **room** is a live match. A **world** is a saved scene exported from Unity or Godot. A **panel** is the web admin site where a developer manages their games. A **player** is an end user of a game (different from an *account*, which is a developer who uses the panel).

This part is the first half of the `auth` module. It holds the "small bricks" of authentication: the `User` record and the database functions for accounts and sessions (`accounts`), the e-mail one-time codes (`codes`), all the cryptography helpers (`crypto`: random tokens, SHA-256, HMAC, Argon2id password hashing, Ed25519 signing, X25519 key exchange), deploy keys for tools like the CLI (`deploy_keys`), Google sign-in (`google`), and the plan table (`plans`).

The headers `routes.hpp` and `second_factor.hpp` also live in this chunk. Their `.cpp` files are in part 2 of this module. Here I only describe what the headers declare, and I mark what I could not see.

## How it works from start to finish

A sign up with a password (the callers are in `routes.cpp`, part 2):

```
browser                         server (auth)                          database / mail
  | POST sign up (email,name,pw)   |
  |------------------------------->| normalize_email
  |                                | hash_password (Argon2id, takes a slot)
  |                                | send_code(kSignUp, ticket{email,name,hash})  -> email_codes row + mail
  |<-------------------------------| ticket (random hex, only its SHA-256 is stored)
  | POST code + ticket             |
  |------------------------------->| check_code -> counts a try, compares hash, DELETEs row
  |                                | create_user_hashed -> users row
  |                                | create_session -> sessions row (token hash only)
  |<-------------------------------| cookie holds the raw token
  | later requests (cookie)        |
  |------------------------------->| session_user(token) -> User
```

Key idea: the browser holds a **ticket**, the inbox holds the **code**. Only both together finish a step. Secrets (session tokens, tickets, deploy keys) are never stored raw. Only their SHA-256 is stored.

A tool using a deploy key:

```
CLI --Authorization: Bearer ansekai_dk_...--> router
     deploy_user(request): is this method+path in kRoutes? which scope? 
       find key by sha256, check game, check scope, check owner not banned
       -> returns the game OWNER as a User (the request then runs as the owner)
```

## Files

### `include/ansekai/auth/accounts.hpp` — account and session API

Declares `User`, `GoogleLogin` and the functions implemented in `accounts.cpp`.

#### `struct User`
The account record that is passed around everywhere. Fields: `id` (uuid text), `email`, `display_name`, `plan` (plan id like `solo`), `username` (only the admin has one), `is_admin`, `hold` (empty, `suspended` or `banned`; a hold whose time passed reads as empty), `hold_until` (ISO 8601 UTC, empty while held means held for good). Copied by value.

#### `enum class GoogleLogin`
Result of `google_user`: `Done`, or `EmailTaken` (the e-mail already belongs to a password account; joining them would let that password into this account, so it is refused).

#### Function declarations
`normalize_email`, `clean_label`, `create_user`, `create_user_hashed`, `find_user`, `verify_login`, `create_admin`, `google_user`, `create_session`, `admin_session`, `open_admin`, `lock_admin`, `close_access`, `right_password`, `session_user`, `delete_session`. Each is explained under `accounts.cpp` below.

### `include/ansekai/auth/codes.hpp` — e-mail code API

#### `namespace codes` constants
`kSignIn = "sign_in"`, `kSignUp = "sign_up"`, `kReset = "reset"`, `kEmail = "email"` (a new e-mail of a signed-in account). They are the *purpose* of a code. A code of one purpose never opens another.

#### `struct CodeTicket`
What waits for a code: `email`, `user_id` (empty for a sign up, because the account does not exist yet), `display_name`, `password_hash` (a sign up keeps the name and the already-hashed password here until the code arrives, so the raw password is never stored), `access_epoch` (the number of the account when the code was asked for, see `close_access`).

#### `enum class CodeCheck`
`Done`, `Wrong` (the ticket may try again), `Gone` (unknown, expired, used, or tried too often).

#### `struct CodeResult`
`check` (default `Gone`) and `ticket` (filled only when `Done`).

#### Declarations
`send_code`, `send_taken`, `send_nothing`, `check_code`: see `codes.cpp`. All that send return a ticket, also when no mail goes out.

### `include/ansekai/auth/crypto.hpp` — crypto API

Declares `random_token`, `sha256_hex`, `hmac_sha256_hex`, `same_text`, `hash_password`, `verify_password`, `waste_password_check`, `SigningKeys`, `signing_keys`, `sign`, `verify_signature`, `exchange_keys`, `exchange_secret`, `encrypt_text`, `decrypt_text`. All binary values travel as lower-case hex text.

#### `struct SigningKeys`
Two strings, `private_key` and `public_key`, hex. Used for both Ed25519 (signing) and X25519 (key exchange) pairs, even though the name says "signing".

### `include/ansekai/auth/deploy_keys.hpp` — deploy key API

Declares `deploy_user(request)` and `add_deploy_key_routes(router)`. The comment explains the four scopes: `read` lists and reads plugins, room templates, loops and worlds; `write` makes and saves them and uploads a world; `publish` puts a version live or back; `delete` deletes them.

### `include/ansekai/auth/google.hpp` — Google API

#### `struct GoogleProfile`
`id` (Google's `sub`), `email`, `name`.
Also declares `google_login_url` and `google_profile`.

### `include/ansekai/auth/plans.hpp` — plan table API

#### `struct Plan`
One row of the table `plans` in memory. First what it is: `id` (small letters, digits and dashes, for good), `name` (what people read), `note_en` and `note_tr` (a few words below the price), `cents` (monthly price, 0 only for solo; usage above it comes on top), `featured` (the one the site puts forward), `stopped` and `deleted` (seconds since 1970, empty while that didn't happen).

Then the limits: `game_limit` (optional, empty = no limit); `storage_bytes` (cloud saves of all games of the account: Player Data, Realtime Database, files and disk cache); `max_loops` (loops running at once in one game); `max_tick_rate` (ticks per second); `loop_budget_ms` (code time of all loops of a game in one second); `included_runs` (plugin runs per month that cost nothing; going over never stops a game); `max_file_size` (one file; a game may ask for less); `cache_memory` (in-memory cache this server always keeps for the account; more is lent while there is room); `cache_disk` (disk cache, counts against cloud saves); `max_room_tick_rate` (rooms tick at 1, 2, 4 ... up to this); `max_rooms` (rooms of one game open at once); `room_budget_ms` (time of shared threads that all rooms of a game take in one second); `max_room_regions` (regions a game picks for rooms); `included_cents` (usage per month the plan pays for; above it only what the developer allows in overage limits); `mail_accounts` (own mail accounts one game connects; empty = no limit of the plan, `game_mail` stops at 100); `mail_day` (mails a day from addresses of ours, for all games of the account together; 0 sends only tests. The admin can approve more for one account, see `mail_day()` in [backend-game-mail](../backend-game-mail/README.md)).

#### `kSolo`, `kUnlimited`
The free plan every account starts with, and the string `"unlimited"`. A server of its own owner can give everyone the unlimited plan (Ansekai is open source). It is part of the build and no row of the table.

The functions are below, at [`src/auth/plans.cpp`](#srcauthplanscpp--the-plan-table).

### `include/ansekai/auth/plan_store.hpp` — changes of the plan table

Making, changing, stopping and deleting plans, and what one server tells another about a plan. See [`src/auth/plan_store.cpp`](#srcauthplan_storecpp--changes-of-the-plan-table).

### `include/ansekai/auth/routes.hpp` — session routes API (implementation in part 2)

Declares: `is_json(request)` (true when the content type is JSON; a form of another site cannot send that type without a browser pre-check, which is a CSRF defence); `request_user(request)` (user of the session cookie; runs a query so it needs a Blocking route); `refuse_held(request)` (a suspended account may look but not change; empty result means go on); `signed_in(config, user, status, proven = false)` (answer with the user and start a session in the cookie); `check_password(request, user_id, typed)` (a step that changes how an account signs in asks for the password again; empty means right, or the account has no password; guesses count like sign-ins); `known_device(request, name)` (has this browser signed in to the account before, asked by its email, the name of an admin or its id; only paths under `/api/auth` get the cookie); `add_routes(router, config)` (adds `/api/auth` routes; config must outlive the router). Used by `deploy_keys.cpp` (`request_user`, `is_json`) and others. (unclear: exact behaviors, the code is in `routes.cpp`, part 2.)

### `include/ansekai/auth/second_factor.hpp` — admin second step API (implementation in part 2)

Namespace `ansekai::auth::second_factor`. `required(db, user_id)`: does the account sign in with a second step. `ticket_for(db, user, with_password = false)`: after the first step was right, a ticket the browser holds until the second step, and whether that step was the password. `ask(db, admin, password, code, codes)` and `ask_app(db, admin, code)`: an admin that is signed in proves itself again, empty means right. `add_routes(router, config)`: `/api/auth/login/second` and the admin settings. The comment says it is a TOTP code (RFC 6238) or one of ten recovery codes, and needs no mail server, so a broken mail server cannot lock out whoever fixes it.

### `src/auth/accounts.cpp` — accounts and sessions in Postgres

All functions take a `Database &` (a connection, one per thread). Rows come back as arrays of optional strings; `*row[i]` is the text.

#### Constants and macro
- `kMaxEmailSize = 254`: longest accepted e-mail.
- `kTokenSize = 32`: bytes of a session token (64 hex chars).
- `kSessionLifetime = "30 days"`: a Postgres interval.
- `ANSEKAI_HOLD(prefix)`: a macro that expands to two SQL columns: the `status` if it is not `active` and not expired (else `''`), and `status_until` as an ISO UTC string (else `''`). `prefix` is `""` or a table alias like `"u."`. It makes the `hold` and `hold_until` fields of `User`.

#### `user_from(row)` (private)
Builds a `User` from a row with 8 columns in a fixed order (id, email, display_name, plan, username, is_admin, hold, hold_until). `is_admin` is true when the text is `"t"` (Postgres boolean). Every query here must select columns in that order.

#### `normalize_email(email)`
Lowercases and sanity-checks an e-mail. Returns empty if: empty, longer than 254, no `@`, `@` first, no `.` after the `@`, ends with `.`, or contains whitespace/control chars. Else the lowercase copy. It is not a full e-mail validator on purpose. Callers: `routes.cpp`, `players/routes.cpp`, `site/site.cpp`. Example: `" A@b.com"` fails (space), `"A@B.com"` gives `"a@b.com"`.

#### `clean_label(label)`
The short name in the link somebody came with (`?from=news`). Gives it back when it has at most 32 characters and only letters a to z, digits and minus, else an empty text. Anybody can type one, so whatever else it was is no error and is kept nowhere. Callers: `register_user`, `google_start`, `create_user_hashed`, `google_user`, `pre_registrations.cpp`.

#### `create_user(...)`
Hashes the password (`hash_password` with no game, so it takes a panel slot) and calls `create_user_hashed`. No caller exists anywhere in the code (checked by grep), so it is unused today; sign-ups go through `create_user_hashed`.

#### `create_user_hashed(...)`
INSERT into `users` returning the new row. A unique violation (e-mail taken) returns `nullopt`; other database errors are rethrown. Caller: `routes.cpp` after a sign-up code is accepted.

#### `verify_login(database, name, password)`
Looks up by `email = name OR username = name`. If no row or the row has no password hash (a Google-only account), it runs `waste_password_check` so the time does not reveal whether the account exists, then returns empty. If the password is wrong, empty. Else the `User`. Note the e-mail is not normalized here, the caller must do it. Caller: `routes.cpp`. Slow on purpose (Argon2id).

#### `find_user(database, user_id)`
SELECT by id, through `db::id`, so a text that is no id is nobody. Returns empty if none. Callers: `routes.cpp`, `second_factor.cpp`, `oauth.cpp`, `deploy_keys.cpp`.

#### `create_admin(database, username, password)`
Inserts the admin: `display_name` = username, `is_admin` true, plan `live`. Returns empty on a taken username. The returned `User` has an empty e-mail and hold. Caller: `site/site.cpp` (the setup wizard).

#### `google_user(database, google_id, email, display_name, user)`
Finds the user linked in table `identities` (provider `google`). If found, fills `user`, returns `Done`. If not, it opens a `db::Transaction` (a part of the outer one when the caller has one open), inserts a `users` row with no password and an `identities` row, and commits. Any `DatabaseError` undoes it; a unique violation returns `EmailTaken`; other errors rethrow. Output goes through the `user` reference. Callers: `routes.cpp`, `site/pre_registrations.cpp`. Edge: a hold on the account is kept in `user.hold`, the caller decides.

#### `right_password(database, user_id, password)`
Is it the password of the account, false for one without a password.

#### `admin_session(database, token)`, `open_admin(database, token)`, `lock_admin(database, token)`
Where a session stands on the admin side: `open` until `sessions.admin_until`, `ready` for 10 minutes after a sign in with the password and the second step (`admin_ready_at`). `open_admin` opens it for `kAdminHours` (8), `lock_admin` takes both away.

#### `create_session(database, user, proven = false)` -> `optional<string>`
Proven sets `admin_ready_at` of an admin, and opens the admin side of one without an email: there is no inbox to ask.

Makes a random token, stores only `sha256_hex(token)` with expiry `now() + 30 days`, returns the raw token (it goes to the cookie only). The row is only made while `users.access_epoch` is still the one of the given `user`, in one statement that holds the row of the account (`FOR SHARE`). Checking a password takes a tenth of a second, and a new password can come in that time: then nothing is made and the result is empty. The players module has a function of the same name for players.

#### `close_access(database, user_id, keep = {})`
Ends everything that opens an account: raises `users.access_epoch`, deletes its sessions (but the one whose token is `keep`), its waiting e-mail codes, its second step tickets, and through `oauth::end_all` the tokens and codes of programs. `reset_password`, `change_email_code` and `admin_confirm` call it inside the transaction that changes the account. The number is what makes it whole: a session, a code or a ticket that is written a moment later still carries the old number and opens nothing. The row of the account is held first, everything else after it, so two of these never wait for each other.

#### `session_user(database, token)`
Joins `sessions` and `users` by token hash and not expired. Returns empty when no row or when the account is `banned` (banned means signed out everywhere). A suspended account still gets a `User`. Caller: `routes.cpp` (`request_user`, only when the request has a session cookie).

#### `delete_session(database, token)`
DELETE by hash. Sign-out.

### `src/auth/codes.cpp` — one-time e-mail codes

Table `email_codes`: `ticket_hash`, `purpose`, `email`, `user_id`, `display_name`, `password_hash`, `code_hash`, `mailed` (did this row send a mail), `expires_at`, `attempts`, `created_at`, `access_epoch`.

#### Constants
`kTicketSize = 32` bytes; `kLifeMinutes = 10`; `kMaxTries = 5` (wrong codes before the ticket dies); `kMaxCodes = 5` (mails of one purpose an e-mail gets while a code lives); `kMaxTickets = 1000` (tickets without a mail one e-mail has at once for one purpose); `kLetters` (32 capital letters and digits, without the ones that look alike: no `0`, `1`, `I`, `O`); `kCodeLetters = 8`.

#### `new_code()`, `shown_code(code)`
Eight letters: takes 5 random bytes (40 bits) and picks one letter of `kLetters` for every 5 bits, so every code is equally likely.

#### `code_hash(purpose, email, code)` (private)
`sha256(purpose + ":" + email + ":" + code)`. Binds the code to its e-mail and its purpose, so the same letters for another e-mail or another step hash differently.

#### `letters_of(code)`
Turns letters into capitals and keeps only those of `kLetters`, so `"K7QM 4TXP"`, small letters and a space or a dash in between all work.

#### `room_for_mail(database, purpose, email)` (private)
First deletes the rows that ran out (cleanup on every call), then the oldest rows without a mail of this e-mail and purpose beyond the newest `kMaxTickets`. Then it counts the live rows that sent a mail (`mailed`). True if fewer than 5. Each purpose counts alone, so asking for resets of an address doesn't use up its sign-in mails.

#### `template_of(purpose)` (private)
Maps a purpose to a mail template: `kSignUp` to `kSignUpCode`, `kEmail` to `kEmailCode`, `kReset` to `kResetCode`, anything else to `kSignInCode`.

#### `send_code(database, purpose, ticket)`
Always returns a ticket token (the hex the browser holds). Asks `room_for_mail` and inserts a row (only hashes: ticket hash and code hash; `user_id` through `NULLIF(...,'')::uuid`) that expires in 10 minutes. With room, `mailed` is true: if `mail::enabled()` is false it prints the code to `std::cerr` (the server owner reads it in the log), then calls `mail::send` with the template and `name`, `code` (as `"K7QM 4TXP"`) and `minutes`. Without room, `mailed` is false, the row holds no code and nothing goes out: the ticket opens with the code of the newest mail in the inbox (see `check_code`). So nobody who asks again and again closes the way of the owner, and the inbox doesn't fill up. Callers: `routes.cpp` (5 places), `site/site.cpp`. Side effects: database writes, e-mail.

#### `send_taken(database, purpose, email)`
For when someone signs up with an e-mail that already has an account. To not reveal that, the caller answers exactly as if a code was sent. This inserts a row that counts toward the mails of the e-mail but whose code hash is random (no code opens it) and, when `room_for_mail` allows it, mails the `kAccountExists` template telling the owner. Always returns a ticket token.

#### `check_code(database, purpose, ticket, code)`
Empty ticket returns `Gone` (default). Then one UPDATE adds 1 to `attempts` where ticket hash and purpose match, not expired and `attempts < 5`, returning the e-mail. A ticket of an account also needs the `access_epoch` the account has now: after a new password or e-mail the older ones are `Gone`, also one that went to an address the account left. Doing the count in the same statement means parallel guesses each use up a try. No row: `Gone`. Then it hashes `letters_of(code)` with the purpose and that e-mail and compares it in constant time (`same_text`) with the code of every live row of the e-mail and purpose that sent a mail, without stopping at the first match: any code that waits in the inbox for this step is right, whichever of the mails the person opened. No match gives `Wrong`. A match DELETEs the row of the ticket with `RETURNING` its data, and empties the `code_hash` of the row that held the code, so it opens no other ticket either. If the delete returned nothing (a parallel request won) it is `Gone`; else `Done` with the ticket. So a code works exactly once. Note: `loops.cpp` has an unrelated private `check_code` function; do not mix them up.

#### `send_nothing(database, purpose, email)`
For an e-mail that must not learn whether it has an account, or that it can't have a code now. Does the work of `send_code` without a mail: `room_for_mail`, and a row with an empty `code_hash` and `mailed = false`. Returns a ticket no code opens. A wrong code gets `Wrong` five times and then `Gone`, like with a real one.

### `src/auth/crypto.cpp` — OpenSSL helpers

Uses OpenSSL 3 (EVP, KDF, RAND).

#### Constants
`kMemoryKib = 64*1024` (Argon2 memory 64 MiB), `kIterations = 3`, `kLanes = 1`, `kSaltSize = 16`, `kHashSize = 32`, `kHashWait = 1 s` (how long a hash waits for a slot before answering busy). In the anonymous namespace: `kEdKeySize = 32`, `kEdSignatureSize = 64`.

#### `to_hex(data, size)` (private)
Bytes to lower-case hex.

#### `from_hex(text)` returning optional string (private)
Hex to bytes in a `std::string`. Odd length or a bad digit gives `nullopt`. Note `std::from_chars` with base 16 does accept only hex digits (no sign or `0x`), but the two-char window check ensures exactly 2 chars were used.

#### `from_hex(text, bytes)` (private overload)
Same into a `vector<unsigned char>`, returns bool.

#### `hash_slots()` (private)
`clamp(hardware_concurrency / 2, 1, 4)`. How many Argon2 hashes may run at once. Why: each takes 64 MiB and a core, so a flood of sign-ins must not starve the server.

#### `class PlayerSlots` (private)
A fair slot pool for player hashes shared by games. Members: mutex, condition variable, `held_` (slots per game), `waiting_` (games waiting), `used_`, `slots_`, `share_ = max(1, slots/2)`.
- `take(game)`: waits up to `kHashWait` until `used_ < slots_` and (the game holds fewer than `share_` or no other game waits). Returns true and counts the slot when got; always wakes others. A game can take everything while nobody else waits, but when another game waits it is capped to half.
- `give(game)`: releases and wakes waiters.
- `held`, `others_wait`: private helpers.

#### `class HashSlot` (private, RAII)
Constructor takes a slot: empty `game` uses the **panel** semaphore (`max(1, hash_slots/2)` slots), a non-empty game uses `PlayerSlots`. If none in one second it throws `ansekai::http::Busy("no room for a password hash")` (the HTTP layer turns that into a busy answer). The destructor gives it back. Copy is deleted. `panel()` and `players()` are function-local statics.

#### `argon2(password, salt, memory, iterations, lanes, size, game)` (private)
Takes a `HashSlot` first, then runs OpenSSL `ARGON2ID` KDF with 1 thread. Throws `std::runtime_error("argon2 failed")` on failure. Returns the raw hash.

#### `random_token(bytes)`
`RAND_bytes` then hex (length is `2*bytes`). Throws `runtime_error` if no randomness. The workhorse for session tokens, tickets, secrets. Many callers (oauth, network, peers, mail, leases, link...).

#### `sha256_hex(text)`
SHA-256 as 64 hex chars. Throws on failure.

#### `hmac_sha256_hex(key, text)`
HMAC-SHA256 via `EVP_Q_mac`. Network members sign calls with it (callers: `peers.cpp`, `rooms/network.cpp`, `worlds/routes.cpp`, `billing/paddle.cpp`, `operations.cpp`).

#### `same_text(first, second)`
True if equal length and `CRYPTO_memcmp` equal. Constant time in content. Length difference returns early (length is not secret here).

#### `hash_password(password, game)`
Random salt, Argon2id, returns `argon2id$<memKiB>$<iter>$<lanes>$<saltHex>$<hashHex>`. The parameters are stored so they can be raised later without breaking old hashes. `game` selects the slot pool (see above). May throw `http::Busy`.

#### `verify_password(password, hash, game)`
Parses the five `$` parts; wrong shape or non-hex returns false. Reads `memory`, `iterations`, `lanes` from the hash with `std::stoul` (could throw on garbage numbers; (unclear: callers rely on stored hashes only)). Computes and compares with `CRYPTO_memcmp`. May throw `http::Busy`.

#### `waste_password_check(password, game)`
Uses a static placeholder hash (computed once, on first call, with a panel slot) and verifies against it, to cost the same time as a real check. Used so a login for a missing account takes as long as one for an existing one. Callers: `verify_login` and `players/players.cpp` (with the game id).

#### `signing_keys()`
New Ed25519 pair, hex of 32-byte raw keys. Throws on failure. Caller: `network.cpp` (a member's identity).

#### `sign(private_key, data)`
Ed25519 signature as 128 hex chars. Throws `runtime_error("signing failed")` if the key is bad.

#### `verify_signature(public_key, data, signature)`
False on bad hex, wrong sizes (32 / 64) or a bad signature. Never throws for bad input.

#### `exchange_keys()`
New X25519 pair, hex. Used for one connection between members and then dropped (peers.cpp).

#### `exchange_secret(private_key, public_key)`
Derives the shared 32-byte secret as hex. Returns `""` if either key is not valid 32-byte hex, or OpenSSL refuses (all-zero or small-group public key). Both sides get the same secret.

#### `encrypt_text(key, text)`
Locks a text with AES-256-GCM. `key` is 64 hex letters (32 bytes), else it throws. The nonce is 12 random bytes; the answer is hex text with the nonce first, then the locked bytes and the tag. The same text gives a different answer each time. Used by `site/secrets.cpp` for the secrets of `site_settings`, `network_members.secret` and the admin authenticator secrets.

#### `decrypt_text(key, locked)`
Opens what `encrypt_text` made and returns `std::optional<std::string>`. Nothing comes back when the key is wrong, the text was changed, the text is too short or it is not hex (the tag is checked).

### `src/auth/deploy_keys.cpp` — keys for tools

A deploy key looks like `ansekai_dk_` plus 48 hex chars. Table `deploy_keys`: `id`, `game_id`, `name`, `prefix`, `key_hash`, `scopes` (text array), `created_at`, `last_used_at`. Only the hash is stored.

#### Constants
`kPrefix = "ansekai_dk_"`, `kSecretBytes = 24`, `kShownSize = prefix + 6` (the start the panel shows), `kMaxNameSize = 60`, `kMaxKeys = 20` (per game), `kScopes = {read, write, publish, delete}`.

#### `struct Route` and `kRoutes` (private)
The allow-list of 26 requests a key may make: method, path, scope. read: GET `/api/game/plugins`, `/plugin`, `/loops`, `/loop`, `/rooms`, `/rooms/cheats`, `/room-template`, `/worlds`, `/world`. write: POST plugins/create, plugins/save, loops/create, loops/save, rooms/templates/create, rooms/templates/save, and `/api/worlds/ticket`. publish: publish and rollback of plugins, loops, room templates. delete: plugins, loops, room templates, worlds. Everything else (billing, settings...) needs a signed-in owner. This is the security boundary: a new route is not reachable by keys until it is added here.

#### `text_field(body, name)`
String field of a JSON object or `""`.

#### `bearer(request)`
Reads `Authorization: Bearer <key>`; returns the key only when it starts with `ansekai_dk_`, else `""`. (So OAuth or other bearer tokens are ignored here.)

#### `scopes_of(text)`
Parses a Postgres array text like `{read,write}` into a vector. Splits on commas, no quote handling (scopes are fixed words).

#### `read_scopes(body)`
Takes `scopes` from JSON: must be an array of known strings; unknown or non-string gives `nullopt`; none gives `nullopt`. Returns them in the fixed order of `kScopes`, without duplicates.

#### `array_text(scopes)`
Back to `{a,b}` text.

#### `key_json(row)` and `ANSEKAI_KEY_COLUMNS`
JSON of a key: `id`, `name`, `prefix`, `scopes`, `createdAt`, `lastUsedAt` (null if never). The macro lists the SELECT columns in that order, times as UTC ISO.

#### `owned_game(request, game_id, owner)` (private)
Requires a signed-in user (`request_user`, so a deploy key itself cannot manage keys), a uuid game id, and `games::find_game` for that user. Sets `owner`. Returns the id or empty.

#### `tell(database, owner, game, action, name, scopes)`
Reads the game name and sends the owner a `kSecurityChanged` mail (change `deploy_key`, action `created`/`scopes`/`deleted`).

#### `list_keys(request)`
GET `/api/deploy-keys?gameId=`. 404 `game_not_found` if not owned. Returns `{keys:[...]}` ordered by creation.

#### `create_key(request)`
POST body `{gameId, name, scopes}`. 400 `invalid_request` (not JSON), 404 `game_not_found`, 400 `invalid_name` (empty or over 60), 400 `invalid_scopes`, 403 `too_many_keys` (20). Counts and INSERTs the hash of the new secret in one transaction after `db::line_up("deploy_keys:" + game)`, so the limit holds when many requests come at once. Mails the owner, returns 201 `{key, secret}`. This is the only time the secret leaves the server.

#### `change_scopes(request)`
POST `{gameId, keyId, scopes}`. 400 `invalid_request` (not JSON), 404 `key_not_found` (also returned when the game is not the caller's, or `keyId` is not a uuid), 400 `invalid_scopes`. UPDATE scoped by key and game id, mails the owner, returns `{key}`.

#### `delete_key(request)`
POST `{gameId, keyId}`. 400 `invalid_request` for a non-JSON body; 404 `key_not_found` if the game is not the caller's, `keyId` is not a uuid or no row matched. DELETE ... RETURNING; mails; returns `{}`.

#### `whoami(request)`
GET `/api/deploy/whoami`. For a tool to check its key: returns `{gameId, game, key, scopes}` (`game` is the game name, `key` is the name given to the key) for a key of a non-deleted game, else 401 `invalid_deploy_key`.

#### `deploy_user(request)`
Returns nothing on a node (keys live on the main). Finds the bearer, the matching `kRoutes` entry (method and path), and the game from `network::homes::request_game(request)` (must be uuid). Looks up the key by hash and game for a non-deleted game; checks the scope is in the key; loads the owner with `find_user` and refuses a banned owner. Updates `last_used_at` at most once a minute. Returns the owner as `User`, so the rest of the route sees the owner. Caller: `request_user` in `routes.cpp`: it tries the session cookie first; with no cookie it tries OAuth (`oauth_user`), then `deploy_user`.

#### `add_deploy_key_routes(router)`
Registers five Blocking routes: GET `/api/deploy-keys`, POST `/api/deploy-keys/create`, `/scopes`, `/delete`, GET `/api/deploy/whoami`. Called from `main.cpp`.

### `src/auth/google.cpp` — Google OAuth sign-in

Uses libcurl and OpenSSL base64 decode.

#### Constants
`kAuthorizeUrl = "https://accounts.google.com/o/oauth2/v2/auth"`, `kTimeoutSeconds = 10`.

#### `escape(text)` (private)
URL-escape via `curl_easy_escape`.

#### `redirect_uri(config)` (private)
`config.public_url + "/api/auth/google/callback"`.

#### `collect(...)` (private)
curl write callback appending to a string.

#### `post_form(url, form)` (private)
POSTs a form with a 10 second timeout, no signals. Returns the body only for HTTP 200; else logs to `cerr` and returns `nullopt`. Blocking network call, so only call it on a blocking route.

#### `jwt_claims(token)` (private)
Takes the middle part of a JWT, converts base64url to base64, adds padding, decodes with `EVP_DecodeBlock`, subtracts the padding count, parses JSON without exceptions. `nullopt` on shape errors. Does not check the signature.

#### `google_login_url(config, state)`
Builds the Google consent URL with client id, redirect uri, `response_type=code`, scope `openid email profile`, the `state` (anti-CSRF value the caller keeps), and `prompt=select_account`.

#### `google_profile(config, code)`
Trades the code at `config.google_token_url` for an `id_token`. Checks `iss` is Google, `aud` equals our client id, `exp` is in the future, `email_verified` true, and `sub` and `email` not empty. Returns the profile or empty.

### `src/auth/plans.cpp` — the plan table

The plans live in the table `plans` (migration `211_plans.sql`). This file keeps a copy of all rows in memory, the deleted ones too, by price and then by id. A look takes a `shared_ptr` under a short lock, a change puts another list in its place.

#### `plans_of_the_build()`
The plans in memory until the database was read, the same three the migration writes. Unit tests work with them.
- `solo`: 1 game, 1 GB storage, 1 loop, tick 5, loop budget 50 ms, 1M runs, 50 MB file, 1 MB cache memory, 50 MB cache disk, $0, room tick 8, 5 rooms, 500 ms room budget, 1 region, 200 cents included, 1 mail account a game, no mails from an address of ours but tests.
- `studio`: 5 games, 50 GB, 5 loops, tick 20, 200 ms, 10M runs, 1 GB file, 32 MB cache memory, 500 MB cache disk, $49, room tick 32, 100 rooms, 2000 ms room budget, 3 regions, 2000 cents, 5 mail accounts, 1000 mails a day from addresses of ours.
- `live`: unlimited games, 500 GB, 20 loops, tick 60, 1000 ms, 100M runs, 5 GB file, 256 MB cache memory, 5 GB cache disk, $299, room tick 128, 1000 rooms, 4000 ms room budget, 10 regions, 7500 cents, no limit of mail accounts, 10000 mails a day from addresses of ours.

#### `unlimited_plan()`
Huge numbers that only avoid overflow: no game limit, storage 10^6 GB, 100 loops, tick 60, 1000 ms loop budget, 10^6 million runs, 50 GB file, 256 MB cache memory, 1000 GB cache disk, $0, room tick 128, 10000 rooms, 4000 ms room budget, 100 regions, 0 cents, no limit of mail accounts, 10000 mails a day from addresses of ours (a real number: they all go over one account at Amazon).

#### `find_plan(id)`
The limits an account has with this plan. While everyone is unlimited, and for the id `"unlimited"`, that is the unlimited plan (a node hears `unlimited` as the plan of the account). Else the row, also one of a deleted plan, or `nullopt` for an unknown id.

#### `plan_or_free(id)`
The same for a place that needs limits in any case. An id nobody knows gives the limits of solo and one line in the log, never undefined behavior.

#### `plan_row(id)`, `all_plans()`, `living_plans()`, `sold_plans()`
The table as it is, also while everyone is unlimited: for prices, names and what the admin does. All rows, those that aren't deleted, and those an account can take by itself (solo is always one).

#### `plan_label(id)`
The name in mails and on invoices. An unknown id stays as it is, no name is made out of an id.

#### `plan_rank(id)`
Price, then id, to tell which of two plans is the better one. An id that is no row is below every plan.

#### `choosable_plan(id)`, `sellable_plan(id)`, `paid_plan(id)`, `part_of_the_build(id)`
May the admin give it (every plan that isn't deleted); may an account take it by itself or ask for it (solo and what is sold); does it cost something; is it one of the three every server has.

#### `plan_json(plan)`, `plans_json(plans)`, `budgets_json(plan)`
A plan as every page and every server reads it: `{id, name, note: {en, tr}, cents, featured, sold, limits: {...}}`, null for no limit. The budgets `{loopMs, roomMs}` go apart, only the admin and other servers read them.

#### `check_limits(limits, budgets, plan)`
Reads that JSON into a plan and gives the name of the first field that is missing or out of its range, empty when all are fine. The one place that knows what a plan may give: it checks what the admin types and what a server hears from the main. The credit and the plugin runs are never below those of solo, files and the cache on disk are never larger than the cloud saves. The table has the same ranges as CHECKs, only the credit and the runs begin at 0 there.

#### `read_plans(database, hold)`, `load_plans(database)`, `set_plans(plans)`
`read_plans` gives the table as it stands in the database. With `hold` its rows stay held until the transaction of the caller ends: nobody changes a plan or gives one meanwhile. `load_plans` puts it into memory: at the start right after the migrations, and after each change. One at a time, so a look from before a change never replaces the one from after it. `set_plans` does the last part, tests without a database call it.

#### `set_everyone_unlimited(bool)` / `everyone_unlimited()`
Set and read the flag. The setter is called from `site/site.cpp` when settings load/change.

### `src/auth/plan_store.cpp` — changes of the plan table

Each change is a transaction of its own that waits in line (`db::line_up` "plans"), holds the row of its plan, and reads the plans into memory again. Inside the transaction of a caller it leaves the last step to the caller: `load_plans` after the commit, or memory would show what may be undone. Each gives nothing when it is done, or a `Refusal` with the status, the word and what belongs to it.

#### `create(database, plan)`
A new plan. `invalid_id`, `id_taken` (also the id of a deleted plan), `invalid_name`, `name_taken` (in any case, among living ones), `invalid_note`, `invalid_cents` (1 to 10,000 dollars), `invalid_limits` with `field`, `too_many_plans` (8).

#### `change(database, id, name, note_en, note_tr, featured)`
The words and the mark of the site, always possible. The name of solo is fixed. Putting one forward takes the mark from the one that had it.

#### `change_limits(database, plan)`
Limits and price, only while nobody ever had the plan (`ever_used`), else 409 `plan_used`: the bill reads them for months that are over, and a lower number stops loops nobody starts again.

#### `stop`, `sell`, `remove`
A stopped plan is sold to nobody, who has it keeps it, and the admin can still give it. Only a stopped plan is deleted: 409 `plan_in_use` with everything of `use_of`, or `plan_sold_lately` with the time from which on it can go, 24 hours after its last sale when it had a price of Paddle. The row stays for the bills and its id is never used again.

#### `use_of(database, id, environment)`, `ever_used(database, id)`
Who has a plan or will: accounts with up to five names, subscriptions that aren't canceled (production always, the sandbox only while it runs), gifts that run or begin, gifts of jams that wait, open requests. The second one looks at the whole past.

#### `hold(database, id)`
Takes the row `FOR SHARE`. Whoever gives a plan does it first in its transaction (`give_plan`, `change_plan`, a request, a gift for a jam, a subscription that comes in), so a delete at the same moment sees what they gave, or they find no plan any more.

#### `definition(id)`, `learn(database, told)`
What the main sends along with an account whose plan isn't one of the build, and what a node keeps of it. Numbers out of their range are refused, the plans of the build stay what they are, and the same definition again writes nothing.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMaxEmailSize` | 254 | longest e-mail |
| `kTokenSize` (accounts) | 32 bytes | session token size |
| `kSessionLifetime` | 30 days | session expiry |
| `kTicketSize` (codes) | 32 bytes | ticket token |
| `kLifeMinutes` | 10 | code lifetime |
| `kMaxTries` | 5 | wrong codes per ticket |
| `kCodeLetters` | 8 | letters of a code, from the 32 of `kLetters` |
| `kMaxCodes` | 5 | mails per e-mail and purpose while a code lives |
| `kMaxTickets` | 1000 | tickets without a mail per e-mail and purpose |
| expired rows | at once | `email_codes` that ran out are deleted on each send |
| `kMemoryKib`, `kIterations`, `kLanes` | 65536, 3, 1 | Argon2id parameters |
| `kSaltSize`, `kHashSize` | 16, 32 | bytes |
| `kHashWait` | 1 s | wait for a hash slot before `Busy` |
| `hash_slots()` | clamp(cores/2, 1, 4) | parallel hashes |
| panel slots | max(1, hash_slots/2) | for panel and admin |
| per-game share | max(1, slots/2) | cap when another game waits |
| `kPrefix` | `ansekai_dk_` | deploy key prefix |
| `kSecretBytes` | 24 | secret bytes (48 hex) |
| `kMaxNameSize`, `kMaxKeys` | 60, 20 | key name and keys per game |
| `kScopes` | read, write, publish, delete | deploy key scopes |
| Google `kTimeoutSeconds` | 10 | curl timeout |

## Things that bite

- Never store raw secrets. Sessions, tickets, codes and deploy keys are stored only as SHA-256.
- Every `User` query must select the 8 columns in the order `user_from` expects.
- `check_code` takes the try before comparing. Do not move the count after the compare.
- A code is used by DELETE...RETURNING. Keep it that way so two requests cannot both succeed. The row that held the code loses its hash in the same call.
- A code belongs to its e-mail and purpose, not to one ticket. A ticket that sent no mail is still a valid ticket.
- Anything that says "no account" for an unknown e-mail must go through `send_nothing`, `send_taken` and `waste_password_check` to keep answers and timing equal.
- `hash_password` and `verify_password` can throw `http::Busy`. Call them on blocking routes and let the HTTP layer answer.
- Pass the game id for player passwords, and nothing for panel/admin, or you use the wrong pool.
- `verify_login` expects a normalized e-mail (lowercase); it does not normalize.
- Argon2 parameters are stored in each hash; changing the constants does not break old hashes but old hashes keep old strength.
- `deploy_user` only works for exactly listed method+path. A new route must be added to `kRoutes` to be key-callable, with the right scope. A key never manages keys (`owned_game` uses a cookie session).
- Deploy keys do not work on nodes.
- Google profile: unverified e-mails are refused; an e-mail that already has a password account returns `EmailTaken`.
- When mail is off, codes are printed in the log (`std::cerr`).
- `find_plan` returns unlimited for everything when the flag is set, even unknown ids. For a price, a name or a list ask `plan_row` and its neighbours.

## How to change it

1. **Add a new code purpose** (for example "delete account"): add `inline constexpr const char *kX` in `codes.hpp` namespace `codes`; add a mail template in the mail module (outside this chunk); add a branch in `template_of` in `codes.cpp`; call `send_code` and `check_code` with it in `routes.cpp`.
2. **Let deploy keys call a new route**: add `{"METHOD", "/path", "scope"}` to `kRoutes` in `deploy_keys.cpp` and raise the array size in `std::array<Route, 26>`. Make sure the route finds its game through `network::homes::request_game`.
3. **Add a new deploy key scope**: add it to `kScopes` (and bump the array size) in `deploy_keys.cpp`, use it in `kRoutes`, and update the panel UI (outside this chunk).
4. **Add a limit to the plans**: a new migration with a column that has a default for the rows there are, a field in `struct Plan`, in both plan functions at the top of `plans.cpp`, in `plan_json` or `budgets_json`, in `check_limits` with its range, in `load_plans` and in `write()` of `plan_store.cpp`. A plan itself needs no code, the admin makes it.
5. **Make password hashing stronger**: change `kMemoryKib`/`kIterations` in `crypto.cpp`. Old hashes still verify.
