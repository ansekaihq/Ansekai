# auth: architecture

This file explains how the `auth` module is built and why. For every function, read the part files in [`guide/en/backend-auth`](../../../guide/en/backend-auth/README.md). A Turkish copy is in [`ARCHITECTURE.tr.md`](ARCHITECTURE.tr.md).

Words first. **Ansekai** is a self-hosted game backend. **Tsunagi** is the io_uring network engine under it. **Main** is the central server with the account database and the panel. A **node** is another server that runs games for the main. A **home** is the server where one game lives. The **panel** is the web site where a developer manages games. An **account** is a developer (type `User`); a **player** is an end user of a game and is handled in the `players` module, not here.

The module answers "who is asking, and what may they do?". Headers are in `backend/include/ansekai/auth/`, code in `backend/src/auth/`.

## 1. The parts and how they talk

```
                     +-------------------+
   HTTP request ---> |  routes.cpp       |  account routes, limiter, request_user, refuse_held
                     +----+---+---+---+--+
                          |   |   |   |
      +-------------------+   |   |   +--------------------+
      v                       v   v                        v
 second_factor.cpp       codes.cpp  google.cpp        deploy_keys.cpp
 (TOTP, recovery)        (mail codes)(Google OAuth)    (keys for tools, deploy_user)
      |                       |   |                        |
      +-----------+-----------+   |                        |
                  v               |                        |
             accounts.cpp  <------+------------------------+
             (users, sessions, normalize_email)
                  |
                  v
             crypto.cpp  (random_token, sha256_hex, encrypt_text, decrypt_text, Argon2id, hash slots, Ed25519, X25519, HMAC)

 plans.cpp: the table of plans in memory; read by billing, games, cache, loops, homes, game_mail, site and routes.cpp (user_json)
 plan_store.cpp: changes that table in the database; what one server tells another about a plan
```

| Part | Job | Depends on |
|---|---|---|
| `crypto.cpp` | all primitives; Argon2id behind a slot pool | OpenSSL 3 |
| `accounts.cpp` | `User`, create and find users, sessions, Google identity link | `Database`, `crypto` |
| `codes.cpp` | one-time e-mail codes with tickets | `Database`, `crypto`, `mail` |
| `google.cpp` | consent URL, code to profile | libcurl, OpenSSL |
| `second_factor.cpp` | admin TOTP and recovery codes, second-step tickets | `Database`, `crypto`, `limits` (tries of the admin), `site` (admin, alerts, secrets) |
| `deploy_keys.cpp` | key CRUD, allow-list, `deploy_user` | `Database`, `games`, `network::homes`, `mail` |
| `plans.cpp` | the plans in memory, their JSON and the ranges of their limits, global unlimited flag | `Database` |
| `plan_store.cpp` | make, change, stop and delete plans, who has one, plans for other servers | `Database`, `plans`, `game_mail` (clean lines of text) |
| `routes.cpp` | HTTP handlers, limiter, `request_user`, `refuse_held` | all of the above, `site`, `jams`, `oauth`, `limits`, `network::homes` |

Rule: the lower parts (`crypto`, `accounts`, `plans`) know nothing about HTTP. Only `routes.cpp`, `second_factor.cpp` and `deploy_keys.cpp` talk HTTP.

## 2. Main data flows

### 2.1 Sign up (two steps, the account is made only after the code)

```
browser                 routes.cpp                     codes.cpp / accounts.cpp        Postgres / mail
POST /api/auth/register
   |--------------> register_user
   |                 checks: switches, JSON, email, password 8..128, name, terms
   |                 too_many_sign_ups: 30 an hour per address --> 429 too_many_codes
   |                 hash_password (ALWAYS, even if email is taken)
   |                 email taken?  --yes--> send_taken --> row with random code hash + "account exists" mail
   |                              --no---> send_code(kSignUp, {email,name,hash}) --> email_codes row + code mail
   |<-- 202 {code:{ticket,email}}   (same answer both ways)
POST /api/auth/register/code
   |--------------> register_code
   |                 check_code: +1 attempt, compare, DELETE ... RETURNING  --> CodeTicket
   |                 create_user_hashed --> users row   (unique violation = 409 email_taken)
   |                 signed_in: create_session (hash only) + login_devices row
   |<-- 201 {user} + Set-Cookie ansekai_session + ansekai_device
```

If the site setting `pre_registration` is on, `register_code` hands the data to `site::pre_register` and no account is made until the admin lets it in. The code of a game jam is the one way around that: with `jam` and `jamCode` in the body, or in the cookie `ansekai_jam` on the way over Google, the account is made at once when `jams::opened_by` finds a free place and `site::turned_away` says no. With pre-registration on or off, an account made that way is in the jam at once (`jams::enter`). The jam is held from the look at its places until account and place are both written, one transaction, so requests at the same time never make more accounts than there are places. After that `site::close_request` closes a request that still waited, see [the codes of jams](../../../guide/en/backend-jams/part-1.md#codes).

### 2.2 Sign in

```
POST /api/auth/login --> too_many_logins (takes a try) --> verify_login (Argon2id; fake check if no account) --> right_login (gives it back)
   banned           -> 403 account_banned
   admin / no email -> second_factor::required ?  yes: 200 {secondFactor:{ticket}}   no: signed_in
   normal user      -> send_code(kSignIn) -> 202 {code:{ticket,email}}
POST /api/auth/login/code   -> check_code -> re-check ban + closed sign in -> tell_sign_in mail -> signed_in
POST /api/auth/login/second -> ticket attempts +1 -> check (TOTP or recovery) -> delete tickets -> signed_in
```

### 2.3 Who is asking? (`request_user`, the heart of the module)

```
request_user(request)
  role == "node" ?  --yes--> homes::read_ticket (signed by main) -> User (not admin, no hold), banned -> none
  main:
     session cookie present?  yes -> session_user(sha256(token))  (banned -> none)
                              no  -> oauth::oauth_user(request) ?  User
                                     else deploy_user(request)  ?  User = OWNER of the game
```

A deploy key gives the request the identity of the game owner, so the rest of the route does not know a key was used.

### 2.4 Deploy key request

```
Authorization: Bearer ansekai_dk_...  ->  deploy_user
   node? -> none (keys live on main)
   method+path in kRoutes? -> needed scope
   game id from homes::request_game (uuid) -> SELECT key by sha256 + game (game not deleted)
   scope in key.scopes? -> find_user(owner), banned -> none
   UPDATE last_used_at (at most once a minute) -> return owner
```

### 2.5 Reset password and change e-mail (they end other logins on purpose)

```
forgot         : every address gets the same answer, only an account a code, while signing in is closed only an admin
reset_password : password length first -> check_code(kReset) -> new hash + DELETE login_devices + close_access (one transaction)
                 -> "password changed" mail -> (second step ? ticket : signed_in)
change_email_code : (Google-only accounts: current-address code first) -> check_code(kEmail)
                 -> UPDATE users.email, account_revision+1, DELETE login_devices, close_access(keep this session)
                 -> homes::push_user, mail to the OLD address
```

`change_email` asks an admin with a second step for the code of the app too (`second`): the codes of the admin side go to that address.

`close_access` ends the sessions, the codes and tickets on their way and what programs hold, and raises `users.access_epoch`. The session that stays loses the open admin side. A session, a code or a ticket is only good with the number the account has now, so one that is written at the same moment opens nothing.

## 3. State and where it lives

| State | Where | Notes |
|---|---|---|
| Accounts | Postgres `users` (columns include `password_hash`, `totp_secret`, `totp_pending`, `totp_last_step`, `second_factor_fails`, `second_factor_fails_since`, `admin_fails`, `admin_fails_since`, avatar, `account_revision`, `access_epoch`) | Only on main. `totp_secret` and `totp_pending` are locked with `site::secrets` (AES-256-GCM): `admin_start` seals the pending secret, `check` opens it before `right_step`. |
| Google link | Postgres `identities` (provider `google`) | Made in one transaction with the user row. |
| Sessions | Postgres `sessions` (token hash, expiry 30 days, `admin_until`, `admin_ready_at`) | Raw token only in the cookie. The admin side is open for a session until `admin_until`; `admin_ready_at` says when a sign in with the password and the second step made it. `create_session`, `open_admin`, `lock_admin` and `close_access` write them. |
| Known browsers | Postgres `login_devices` (hash, newest 10, max 180 days) | Their wrong passwords and second-step codes count apart from those of strangers. |
| E-mail codes | Postgres `email_codes` (migrations `072_email_codes.sql`, `079_account_email.sql`, `166_codes_and_mail_order.sql`) | Rows that ran out are deleted on every send. `mailed` tells which rows sent a mail and hold a code. |
| Second-step tickets, recovery codes | Postgres `second_factor_tickets`, `recovery_codes` | Hash only. `with_password` of a ticket says that the first step was the password, not Google and not a new password over the inbox. |
| Deploy keys | Postgres `deploy_keys` | Hash only; the secret is shown once. |
| Wrong passwords and sign ups | Memory: a `static limits::Guesses` (`guesses`) and a `static limits::Limiter` (`too_many_sign_ups`) in `routes.cpp`; the second-step tries of the admin in `admin_guesses` of `second_factor.cpp` | Lost on restart. The second-step tries of strangers are in `users`. |
| Hash slots | Memory: function-local statics in `crypto.cpp` (`panel()` semaphore, `players()` `PlayerSlots`) | Per process. |
| Placeholder hash | Memory: a function-local static in `waste_password_check` | Made on first use. |
| "Everyone unlimited" flag | Memory: `std::atomic<bool>` in `plans.cpp` | Set by `site` from settings. |
| Plans (their limits, price, names, whether they are sold) | Postgres `plans` (migration `211_plans.sql`), a copy of all rows in memory in `plans.cpp` | The main has all of them, a node those of the accounts with a game on it. Limits and price stay once somebody had the plan, the bill reads them for months that are over. The unlimited plan is part of the build. |
| Cookies | Browser: `ansekai_session`, `ansekai_oauth_state`, `ansekai_jam` (the jam somebody came for, on the way over Google), `ansekai_device` | All `HttpOnly`, `SameSite`; `Secure` when `secure_cookies`. |

No files are used by the module itself. Which migration made each table other than `email_codes`: (unclear: not traced).

## 4. Threads and locks

- Route handlers are registered as `RouteMode::Blocking`. They run on blocking worker threads of the HTTP layer, not on the Tsunagi I/O threads, and each thread has its own database connection (`db::thread_connection()`). `google_start` is not Blocking because it uses no database.
- `PlayerSlots` (in `crypto.cpp`) has one `std::mutex` and a condition variable. The mutex protects the counters only. The Argon2 work runs outside the lock.
- The panel pool is a `std::counting_semaphore`. A `HashSlot` object holds a slot for the life of one hash (RAII).
- The counters (`limits::Guesses`, `limits::Limiter`) are shared by all threads; every shard of a `Limiter` has its own mutex.
- `unlimited_for_everyone` is an atomic flag; no lock.
- The plans in memory are a `shared_ptr` to a list nobody changes, copied under a short mutex. `load_plans` reads one at a time and only after the commit of a change. Changes wait in line in the database, whoever gives a plan holds its row `FOR SHARE` and a delete takes it `FOR UPDATE`, the row of the plan always before the row of the account.
- Database races are solved in SQL, not with C++ locks: `check_code` counts the attempt in the same UPDATE that selects the row, and uses `DELETE ... RETURNING` so a code works once; `create_session` holds the row of the account and compares `access_epoch` in the statement that makes the session; `take_try` counts a second-step code of a stranger in one UPDATE before it is compared; the TOTP step uses `UPDATE ... WHERE totp_last_step < $2`; a recovery code uses `used_at IS NULL`.
- Blocking calls inside a handler: Argon2id (CPU, 64 MiB), Postgres queries, mail send, the Google token request (libcurl, 10 s timeout).

## 5. How it fails and recovers

- **No hash slot in 1 second**: `hash_password` / `verify_password` throw `http::Busy`; the HTTP layer answers busy. The client retries. A flood of sign-ins cannot starve the server.
- **Database error**: most are not caught and bubble up to the HTTP layer (unclear: exact status). Caught on purpose: unique violations (`create_user_hashed` returns empty; `google_user` returns `EmailTaken`; `change_email_code` gives 409), and `google_user` does `ROLLBACK` on a database error.
- **Mail off**: `send_code` prints the code to `std::cerr`, so the owner can read it in the log. The admin does not need mail to sign in.
- **Mail server broken**: normal users cannot finish sign in (they need a code). The admin signs in with name and password (plus TOTP), on purpose.
- **Google fails**: every failure redirects to `/login?error=<code>` and clears the state cookie.
- **Wrong code or expired ticket**: 401 `wrong_code` (may retry) or 410 `code_expired`.
- **Too many tries**: 429 `too_many_logins` with `Retry-After`; 429 `too_many_codes` for an address that signs up too often; 429 `too_many_tries` for the second step. Ten wrong second-step codes of a stranger in 15 minutes raise an admin alert, and so does every used recovery code.
- **An email got enough mails**: no error. The ticket is a normal one and opens with the code of the newest mail in the inbox.
- **Restart**: sessions, tickets and codes survive (database). The counters of wrong passwords and hash slots reset.
- **Old data**: expired `email_codes` and second-step tickets are deleted during later sends and logins (no background job in this module).

## 6. Security boundaries

What it trusts:
- The database rows it reads. A plan id nobody knows has the limits of solo (`plan_or_free`) and says so once in the log, and nothing that runs is stopped for it.
- On a node: the signed ticket from main (`homes::read_ticket`).
- The Google id token, because it comes directly from Google over TLS (the claims are checked).
- `config` and site settings.

What it checks:
- Cookies: only the SHA-256 is looked up. Constant-time compare (`same_text`, `CRYPTO_memcmp`) for codes, TOTP and passwords.
- CSRF: every POST requires `is_json` (a cross-site form cannot send that type without a pre-check); `change_avatar` requires `image/` for the same reason. Cookies are `SameSite`. The Google flow compares the `state` query with the state cookie.
- Enumeration: sign up, forgot, change e-mail answer the same for taken and free addresses. Password is always hashed. Missing accounts burn a fake Argon2 check (`waste_password_check`).
- Brute force: codes have 8 letters out of 32 (40 random bits), a ticket takes 5 tries and an e-mail gets 5 mails per purpose while a code lives. Wrong passwords per account: 10 from one address in 15 minutes, and after 50 from everywhere each address has 3; right ones don't count, and the machine itself counts too. Second step: 5 tries per ticket, 10 wrong codes per 15 minutes, taken before the code is compared, those of the admin's own browsers apart from those of strangers.
- Sign ups: 30 an hour per address, 100 per line of IPv6.
- Recovery codes have 16 letters (64 random bits), and using one tells the admins.
- Sensitive steps ask for the password again (`check_password`) so a stolen session is not enough.
- Password change and e-mail change end other sessions, known browsers, waiting codes and tickets, and the codes and tokens of programs. Turning the second step on does the same but for known browsers. Deploy keys go on, the mail says how many there are.
- Avatar: magic bytes are checked (`picture_type`), the claimed type is not trusted; the download has `nosniff` and `Content-Security-Policy: default-src 'none'`.
- Deploy keys: only the allow-list `kRoutes`; a key can never manage keys (`owned_game` needs a cookie session); a key does nothing on a node; a banned owner is refused. A new route is not key-callable until it is added to `kRoutes`.
- `second_factor.cpp` builds SQL with a column name (`secret_column`): it must stay a trusted constant.
- `refuse_held`: a suspended account cannot change panel data; a locked game (over the plan's game limit) answers 423 except for delete.
- Banned accounts: `session_user` returns nothing, so they are signed out everywhere.
- Admins must have a second step: `site::admin_of` returns nothing for an admin without TOTP (404 on every admin route), so a new admin signs in, sets TOTP up through `/api/admin/second-factor/*` (these routes use `site::admin_before_second_step`) and only then gets the admin side. `config.admin_second_step` (default true) is switched off only by the tests.
- An admin proves itself again with `second_factor::ask` (password and app) and `ask_app` (app alone, for a new email): one try for both, taken before anything is compared, 10 in 15 minutes in `users.admin_fails`, apart from the tries of the sign in. The tenth goes to every admin straight by mail. A wrong password uses no code of the app up, a recovery code counts only where `Codes::AppOrRecovery` is asked for, to turn the second step off. What needs it is in `site/critical.cpp`.
- With the rule on, the second-factor routes answer an admin that has a second step only while its admin side is open, and turning it off or making new recovery codes went through the guard before.
- `encrypt_text` and `decrypt_text` lock text with AES-256-GCM under a key of 64 hex letters (a fresh nonce each time, in front of the hex answer); a wrong key or a changed text gives nothing back. `site/secrets.cpp` uses them for the secrets of `site_settings`, `network_members.secret` and the admin authenticator secrets (`users.totp_secret`, `users.totp_pending`).

## 7. Performance limits

- Argon2id: 64 MiB memory, 3 iterations, 1 lane per hash, so about 64 MiB and one core each. Parallel hashes: `clamp(cores / 2, 1, 4)`. Panel pool: `max(1, slots / 2)`. Players share fairly: when another game waits, one game holds at most `max(1, slots / 2)`. Wait for a slot: 1 second.
- Every sign-in costs one Argon2 hash plus a few queries; a code step costs an UPDATE and a DELETE.
- `room_for_mail` runs two cleanup DELETEs on every send (cheap, only live rows stay in the table and an e-mail keeps at most 1000 tickets without a mail per purpose).
- `user_json` runs several queries (locked games, subscription state, avatar version). It runs on sign-in and `me`.
- Avatar up to 256 KiB, stored in Postgres as hex text on the way in (so about twice the size on the wire to the database).
- `deploy_user` runs one SELECT per key request (plus one owner load) and one UPDATE per minute.
- Google token request blocks a worker thread up to 10 seconds.

## 8. How it is tested

- `backend/tests/auth_test.cpp` (unit, target `auth_test`): `passwords_verify`, `same_password_gets_a_new_salt`, `broken_hashes_do_not_verify`, `tokens_are_unique_hex`, `emails_are_normalized` (the same file also tests cookies, queries and the env file of other modules). Also `secrets_lock_and_open`: `encrypt_text` hides the text, a fresh nonce each time, `decrypt_text` opens it, and a wrong key, a changed text and a short text open nothing.
- `backend/tests/e2e/accounts.py` (a real server): `test_mails`, `test_accounts`, `test_codes`, `test_cors`, `test_sql_injection`, `test_google`, `test_order`, `test_profile`.
- `backend/tests/e2e/security.py`: `test_second_factor`, `test_account_steps`, `test_email_move_ends_sessions`, `test_hash_fairness`, `test_account_limits`, `test_code_race`, `test_reset_spam`, `test_known_device` (and other protocol tests). `test_secrets_locked` is there too (the secrets of `site_settings` and `network_members` start with `enc1:`), and `test_second_factor` checks that `totp_secret` starts with `enc1:`. The e2e server runs with `ANSEKAI_ADMIN_SECOND_STEP=false`; `test_second_factor` sets the step up by hand.
- `backend/tests/e2e/server_code.py`: `test_deploy_keys`.
- `backend/tests/e2e/oauth.py`: `test_oauth`, `test_mcp` (use `request_user` through OAuth).
- `backend/tests/plans_test.cpp` (unit): the plans of the build, unknown ids, the order of plans, stopped and deleted ones, every range of a limit, everyone unlimited. `backend/tests/plan_store_test.cpp`: every change with every word it refuses with, on the database of the e2e run. `backend/tests/e2e/plans.py`: `test_plan_store`, `test_plans`, `test_plans_nodes`, `test_plans_older_node`.
- No fuzzer in `backend/tests/fuzz` targets this module (checked by the file list).

## 9. How to add or change

1. **New code purpose** (for example "delete account"): add a constant in `codes.hpp` (`namespace codes`); add a mail template in the `mail` module; add a branch in `template_of` in `codes.cpp`; call `send_code` and `check_code` from a route. Check the length of the purpose column in the migrations (unclear: not checked).
2. **Let deploy keys call a new route**: add `{"METHOD", "/path", "scope"}` to `kRoutes` in `deploy_keys.cpp` and bump `std::array<Route, N>`. The route must find its game through `network::homes::request_game`, and must use `request_user`.
3. **New deploy key scope**: add it to `kScopes` (bump the array size), use it in `kRoutes`, update the panel.
4. **New limit of a plan**: a column in a new migration, a field in `struct Plan`, and the functions of `plans.cpp` and `plan_store.cpp` that read, check and write it (`check_limits` holds its range). Plans themselves need no code. An account has a plan by its id, so never use the id as a name: `plan_label` has it, and `solo` is the only id with a meaning of its own.
5. **New account route** (for example a locale): copy `change_name` (check `is_json`, `request_user`, validate with `text_field`, `UPDATE users`), add the field to `user_json` if the panel needs it, register in `add_routes`. Add a NEW migration for the column; never edit an old one.
6. **Stronger password hashing**: change `kMemoryKib` / `kIterations` in `crypto.cpp`. Old hashes still verify, because the parameters are stored in each hash.
7. **Change the sign-in limit**: `kLoginWindow`, `kLoginsFromOne`, `kLoginsFromAll`, `kLoginsFew`; how they work together is in `limits::Guesses`.
8. **Second step for normal users**: the branch `user->is_admin || user->email.empty()` in `login` asks `second_factor::required`; the enable routes in `second_factor.cpp` use `site::admin_before_second_step`, so you also need enable routes for non-admins.
9. **Another picture type**: add a signature check in `picture_type`.

Always: keep answers equal for existing and missing accounts; keep taking a try before comparing (codes, passwords, the second step); keep the one-time `DELETE ... RETURNING`; and add a line to `CHANGELOG.md` under Unreleased.
