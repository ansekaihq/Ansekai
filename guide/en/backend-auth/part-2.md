# backend-auth — part 2: HTTP routes and the admin second step

## What this part is

Ansekai is the backend platform: game developers sign up, make games, and use services (rooms, storage, plugins and so on) through a web panel. This part is the code that answers the HTTP requests about the account itself: sign up, sign in, sign out, forgot password, change email, change name, profile picture, Google sign in, and the "second step" (an authenticator app code) for the admin.

Some words you need:
- **main** = the one server that has the database of accounts and the panel. A **node** is another server that runs games for the main; a node has no sessions of its own. **home** = the place (server) where a game lives; the main forwards some panel requests to the home of a game.
- **session** = a random token in a cookie (`ansekai_session`). The database keeps only its SHA-256 hash.
- **ticket** = a random token given to the browser while a step is half finished (for example "I sent you a code by email, come back with the code"). The database keeps only the hash.
- **second step / second factor** = after the password, a 6-digit code from an authenticator app (TOTP, the same as Google Authenticator) or a one-time recovery code.
- **Tsunagi** (the io_uring network engine) runs the HTTP server; handlers here are plain functions that take a `Request` and return a `Response`.

The two files are `src/auth/routes.cpp` (all account routes, plus a few helpers other modules use) and `src/auth/second_factor.cpp` (TOTP for the admin). Their headers are `include/ansekai/auth/routes.hpp` and `include/ansekai/auth/second_factor.hpp`.

## How it works from start to finish

Sign up with email (every sign in step that uses email works the same way):

```
browser                        main (routes.cpp)                         database / mail
POST /api/auth/register ---->  register_user: check body, hash password
                               send_code(kSignUp, waiting data) --------> code row + email
        <---- 202 {code:{ticket,email}}
POST /api/auth/register/code ->register_code: check_code(ticket, code)
                               create_user_hashed, mail "welcome"
        <---- 201 + Set-Cookie session + device cookie  (signed_in)
```

Sign in:

```
POST /api/auth/login  -> take a try -> verify_login(email,password) -> right: give it back
   admin (or account without email):  second factor needed? -> 200 {secondFactor:{ticket}}
                                                       else -> signed_in (200)
   normal user: send_code(kSignIn) -> 202 {code:{ticket,email}}
POST /api/auth/login/code -> check_code -> tell_sign_in mail -> signed_in
POST /api/auth/login/second -> (second_factor.cpp) ticket + TOTP/recovery code -> signed_in
```

Every normal user signs in with password AND a code mailed to them. The admin signs in with name and password only (so a broken mail server cannot lock the admin out), optionally plus an authenticator code.

Every other protected route in the whole backend calls `request_user(request)` to learn who is asking. On the main it reads the session cookie; with no cookie it tries an OAuth token, then a deploy key. On a node it reads a signed ticket from the main (`homes::read_ticket`).

`main.cpp` registers everything: `auth::add_routes`, then later `auth::second_factor::add_routes`. It also installs `refuse_held` in the "forward" hook of the router. Uploads of worlds and files of the panel ask `games::refuse_stopped`.

## Files

### `src/auth/routes.cpp` — account routes, session helpers, request_user

The file starts with usings, constants, then an anonymous namespace with private helpers and handlers, then the public functions from `routes.hpp`. All handlers use the thread's database connection (`db::thread_connection()`), so they must be registered as `RouteMode::Blocking` (they may wait for the database). Almost every error is a short code string through `error_response(status, "code")`; the panel translates the codes.

#### Constants (top of file)
- `kSessionCookie` `"ansekai_session"`: the session cookie name.
- `kStateCookie` `"ansekai_oauth_state"`: holds the random `state` of a Google sign in.
- `kJamCookie` `"ansekai_jam"`: the game jam somebody came for on the way over Google, as `<name>.<code>`.
- `kDeviceCookie` `"ansekai_device"`: the "known browser" cookie.
- `kSessionSeconds` 30 days: session cookie lifetime.
- `kDeviceDays` 180: how long a known browser is remembered.
- `kDevicesKept` 10: how many browsers one account remembers.
- `kStateSeconds` 10 minutes: life of the Google state cookie and of the jam cookie.
- `kMinPasswordSize` 8, `kMaxPasswordSize` 128, `kMaxNameSize` 80, `kMaxAvatarSize` 256 KiB, `kStateSize` 32 (random bytes for the state).
- `kLoginWindow` 15 minutes, `kLoginsFromOne` 10, `kLoginsFromAll` 50, `kLoginsFew` 3: wrong passwords of one account (see `guesses`).
- `kSignUps` 30 and `kSignUpsOfLine` 100: sign ups of one address and of one whole line of IPv6 in an hour (see `too_many_sign_ups`).

#### `cookie_header(config, name, value, max_age)`
Builds a `Set-Cookie` value: `Path=/; HttpOnly; SameSite=Lax; Max-Age=...`, plus `Secure` when `config.secure_cookies` is on. Max-Age 0 deletes the cookie. Used by `logout`, `google_start`, `google_callback`, `signed_in`.

#### `remember_device(config, user_id)`
Makes a new random token, stores its hash in `login_devices` for the account, deletes devices older than 180 days or beyond the newest 10, and returns a `Set-Cookie` string for the device cookie (`Path=/api/auth`, `HttpOnly`, `SameSite=Strict`, 180 days). Why: the wrong passwords of a browser that already signed in count apart from those of strangers (see `known_device`). Side effect: two database writes. Callers: `signed_in`, `google_callback`.

#### `banned(user)`
Builds the 403 response `{error:"account_banned", until: <date or null>}`. Callers: `login`, `login_code`, `reset_password`.

#### `user_json(user)`
The JSON the panel gets about an account: `id`, `email`, `displayName`, `plan`, `gameLimit` (the places of the plan and one for each running game jam the account is in, null = unlimited), `jamPlaces` (the places of jams without a game yet) and `custom` (what it has while a jam runs, or null), both from `jams::standing_of`, `isAdmin`, `hold` (status and until, or null), `lockedGames` (games locked because of the plan's game limit), `paymentFailed` (a subscription is `past_due`), `lockedByPayment` (the last subscription is past due or ended after being past due), `adminPath` (only for the admin: the hidden admin URL path from site settings) and `avatar` (a URL `/api/account/avatar?v=<ms>` or null; the version number is the time of upload so browsers can cache it forever). `planInfo` is what every page says about the own plan: `{id, name, cents, dearer, limits}`, `dearer` tells whether a plan with a higher price is sold and `limits` are those of `plan_json`, because a plan that is stopped stands in no list any more. It runs several queries. The plan comes from `plan_or_free`, so an id nobody knows shows as solo. Callers: `signed_in`, `change_name`, `change_avatar`, `remove_avatar`, `me`.

#### `text_field(body, name)`
Reads a string field from JSON; missing or not a string gives `""`. Used everywhere so a wrong type never throws.

#### `tell_sign_in(user, request)`
Sends the "signed in" mail (template `kSignedIn`) with name, time (to the minute) and client address, so the owner sees strangers. Callers: `login_code`, `google_callback`.

#### `code_sent(ticket, email)`
Response 202 with `{code:{ticket,email}}`: "the code went to your email". The browser keeps the ticket.

#### `code_failed(check)`
Wrong code gives 401 `wrong_code`; anything else (expired, used up) gives 410 `code_expired`.

#### `too_many_sign_ups(request)`
Counts sign ups in a static `Limiter`: 30 in an hour from one address (a class shares one) and 100 from one line of IPv6 (`limits::line_of`, a /48). Over a limit it answers 429 `too_many_codes` with `retryAfter` and a `Retry-After` header; empty means go on. A request of this machine (`site::is_local`) isn't counted, it is the panel itself. Caller: `register_user`.

#### `register_user(config, request)` — POST /api/auth/register
Step 1 of sign up. Refuses if login is off in config (`login_disabled`) or sign up is off in site settings (`signup_disabled`), body is not JSON object (`invalid_request`), email empty after `normalize_email` (`invalid_email`), password not 8..128 bytes (`invalid_password`), display name longer than 80 (`invalid_name`), or the terms box is not ticked (`terms_required`, via `site::accepted_terms`). With no name, the part of the email before `@` is used. Then `too_many_sign_ups` may refuse with 429 `too_many_codes`. It then checks whether the email is taken and ALWAYS hashes the password (so timing tells nothing). If taken, `send_taken` mails the owner "you already have an account"; if free, `send_code(kSignUp, {email,"",name,hash})` stores the waiting data and mails a code. Both answer 202 the same way, so nobody learns which emails have accounts. No account is created yet. `from` in the body is the label of the link that brought the person here (`clean_label`), it waits in the row of the code and goes to the account. An answer never says it.

#### `register_code(config, request)` — POST /api/auth/register/code
Step 2. Same switches checks, then `check_code(kSignUp, ticket, code)`. If pre-registration is on in site settings, it records the terms acceptance and hands the data to `site::pre_register` (the admin lets accounts in by hand). The code of a game jam is such a yes for everybody who has it: with `jam` and `jamCode` in the body that `jams::opened_by` takes (see [Codes](../backend-jams/part-1.md#codes)), and an email that isn't `site::turned_away`, the account is made at once. Also with pre-registration off, an account made with such a code has its place in the jam at once (`jams::enter`). `opened_by`, the account and its place are one transaction that holds the jam: a jam never makes more accounts than it has places. Without pre-registration a full or closed jam and a wrong code keep nobody from an account, it just isn't in the jam. The account is made with `create_user_hashed`; null means the email was taken meanwhile (409 `email_taken`). On success it records the acceptance (with the detail `jam` for who came in with a code), closes a request that still waited (`site::close_request`), mails the welcome mail, and returns `signed_in(config, user, 201)`.

#### `picture_type(bytes)`
Looks at the first bytes: PNG signature, JPEG `ff d8 ff`, or `RIFF....WEBP`. Returns the mime type or nothing. The claimed Content-Type is not trusted.

#### `trimmed(text)`
Removes spaces at both ends. Used by `change_name`.

#### `hex_of(bytes)` / `bytes_of_hex(text)`
Convert bytes to lowercase hex and back. Why: the database wrapper sends text values, so binary avatars go in as hex and PostgreSQL does `decode($1,'hex')` / `encode(avatar,'hex')`. `bytes_of_hex` assumes valid lowercase hex.

#### `change_name(request)` — POST /api/account/name
Needs a JSON body (400 `invalid_request`, checked first) and a session (401 `not_signed_in`). Trims `displayName`; empty or over 80 gives 400 `invalid_name`. Updates `users.display_name` and returns the new `user`.

#### `change_avatar(request)` — POST /api/account/avatar
Raw image bytes in the body. Needs a session; Content-Type must start with `image/` (415 `invalid_avatar`, a form on another site cannot send that type); size over 256 KiB gives 413 `avatar_too_large`; unknown format gives 400 `invalid_avatar`. Stores bytes, type and `avatar_at = now()`. Note: it returns `user_json(*user)` built from the user object read BEFORE the update, but the avatar URL is read from the database inside `user_json`, so it shows the new one.

#### `remove_avatar(request)` — POST /api/account/avatar/remove
Sets avatar columns to NULL.

#### `avatar(request)` — GET /api/account/avatar
Returns the picture of the signed in account only (404 `not_found` if none). Sets `Cache-Control: private, max-age=31536000, immutable`, `X-Content-Type-Options: nosniff` and `Content-Security-Policy: default-src 'none'` so the file can never run as a page.

#### `too_many_logins` and `right_login` (declarations, then definitions later)
Declared early because `change_email` and its neighbours come before them in the file. See the definitions below.

#### `password_of(database, user_id)`
Returns the `password_hash` of the account, or nothing if there is no row or the hash is NULL. A database value is a `std::optional<std::string>` (`db::Value`), so a NULL column comes out as an empty optional. A Google-only account has a NULL hash, so it counts as "no password". Callers: `change_email`, `change_email_code`, `me`, `check_password`.

#### `change_email(request)` — POST /api/account/email
An admin with a second step also sends `second`, the six digits of its app: `ask_app`, after the password.

Starts an email change. Needs a session. The new email is normalized (empty gives 400 `invalid_email`). If the account has a password, `check_password` must pass (the password proves it is the owner; a stolen session alone is not enough). If it has no password and no email at all (the admin), 409 `password_required`. Then, as in sign up, a taken email answers like a free one (`send_taken` vs `send_code(kEmail, {newEmail, userId})`). An account WITHOUT a password (Google) also gets a second code at its current address, and the answer holds both tickets (`code` and `current`).

#### `change_email_code(request)` — POST /api/account/email/code
Finishes the change. For an account without password and with an email, `currentTicket` and `currentCode` are checked first (so the new code is not wasted); both tickets must belong to this account. If a current ticket or code is missing, 400 `current_code_required`; the current ticket must also carry this account's id and its current email, else 410 `code_expired`. Then the new code is checked and must belong to this account. Then in one transaction: update `users.email` and bump `account_revision` (only while the account is as it was when the code was asked for, else 410), delete all `login_devices`, and `close_access` for everything but the current session. A unique violation gives 409 `email_taken`; other database errors are rethrown. After that: `homes::push_user` (tell the homes about the change) and a mail "email changed" to the OLD address. Returns `{email}`.

#### `lowered(text)`
The text in small letters, so `Ada@x.com` and `ada@x.com` count as one account.

#### `guesses()` and `guesses_of(name, known)`
`guesses()` is the one `limits::Guesses` of the panel: wrong passwords of one account, 10 from one address in 15 minutes and then a wait of 15 minutes; once the account got 50 from everywhere, each address has 3. `guesses_of` is the key an account counts under: `"login:" + name`, or `"device:" + name` for a browser that signed in to the account before, so those two count apart.

#### `too_many_logins(request, name, known, taken)` — the limiter
Takes a try with `Guesses::take` before the password is checked and leaves it in `taken`. Every request counts, one of this machine too. An account that doesn't exist counts the same as one that does, so the wait leaks nothing. Returns an empty optional when allowed, else 429 `too_many_logins` with `retryAfter` and a `Retry-After` header. Callers: `login`, `check_password` (with the key `"password:"+userId`).

#### `right_login(request, name, known, taken)`
The password was right: gives the try back with `Guesses::give_back`, so only wrong passwords count. Callers: `login`, `check_password`.

#### `login(config, request)` — POST /api/auth/login
The `email` field holds an email, or the admin's name (no `@`, so it is not normalized). Password over 128 bytes gives 401 right away (no hashing). Then `known_device` and `too_many_logins`, then `verify_login`. A right password goes through `right_login`. On failure it asks `site::pre_registration_state` so someone who is waiting for approval sees `pre_registration_<state>` (403) instead of "wrong password"; else 401 `invalid_credentials`. A banned account gets `banned()`. If sign in is closed (config or site setting) and the user is not admin, 403 `login_disabled`. For the admin or an account without email: if `second_factor::required`, answer `{secondFactor:{ticket}}` (200), else sign in at once. For others: mail a code (`kSignIn`) and answer 202.

#### `login_code(config, request)` — POST /api/auth/login/code
Checks the mailed code, loads the user (gone gives 410 `code_expired`), checks ban and closed sign in again (they may have changed while the code travelled), sends `tell_sign_in`, and `signed_in`.

#### `forgot(config, request)` — POST /api/auth/forgot
Looks the email up; if an account exists, `send_code(kReset, ...)`. Otherwise it answers with `send_nothing(database, kReset, email)`. While sign in is closed (config or site setting) only the account of an admin counts: a new password ends the sessions of whoever took one, and that has to work on such a server too. Always answers the same, so nobody learns which emails exist or which one is the admin's. An email that got enough mails gets a ticket without another mail, it opens with the code of the newest one.

#### `reset_password(config, request)` — POST /api/auth/reset
Checks password length first (so a bad password never uses up the code), then the code. Then in one transaction: the new password hash (only while the account is as it was when the code was asked for, else 410), delete the devices of the account, `close_access`. The mail "password changed" also says how many deploy keys of its games go on working. Then it reloads the user and applies the same ban / closed checks; if the account has a second step it answers with `{secondFactor:{ticket}}` instead of signing in (the inbox proves the email, not the app). Else `signed_in`.

#### `logout(config, request)` — POST /api/auth/logout
Requires a JSON content type (against cross-site forms). Deletes the session row and clears the cookie.

#### `me(request)` — GET /api/auth/me
401 if not signed in, else `{user: ..., hasPassword}`. The panel uses `hasPassword` to know whether to ask for the password before an email change.

#### `jam_in(request)`
The name and the code out of the cookie `ansekai_jam`, both empty without it. Caller: `google_callback`.

#### `google_start(config, request)` — GET /api/auth/google
Redirects to the Google login URL with a fresh random `state`, and sets the state cookie for 10 minutes. With `jam` and `jamCode` in the query that look like a name and a code (`jams::path_of`) it also sets the cookie `ansekai_jam` for 10 minutes. Without them it clears that cookie, else a sign in without a jam would end on the page of an earlier one. If sign in is closed redirects to `/login?error=login_disabled`; if no Google client id is configured, `google_not_configured`. With a label in `from` it goes along behind the `state`, after a dot and locked with a key of this server (`secrets::derived`): no cookie keeps it, Google can't read it, and one that was changed on the way is none. Not a Blocking route (no database).

#### `google_callback(config, request)` — GET /api/auth/google/callback
Every failure redirects to `/login?error=<code>` and clears the state cookie (lambda `failed`). Steps: sign in open; the part of `state` before the dot equals the state cookie (proves the same browser), the part behind it is the label for a new account; `google_profile` exchanges the `code` for the profile; normalize email, name defaults to the email prefix. Sign up closed and the Google id is new gives `signup_disabled`. Pre-registration on, and Google id and email both new: the jam of the cookie lets it in like in `register_code`, in the same kind of transaction (`site::turned_away` also looks at the Google id here), else `site::pre_register_google` and fail with `pre_registration_pending` or `pre_registration_rejected`. Then `google_user` finds or creates the account (`EmailTaken` gives `email_taken`), and a new one gets its place in the jam of the cookie, with pre-registration on or off. Who had an account already comes to the page of the jam and presses Join. A first time sign in records terms acceptance and closes a request that still waited (`site::close_request`). Banned gives `account_banned`. If a second step is needed it redirects to `/login?second=<ticket>`. Else it creates a session, sends the sign in mail and redirects to `/jam/<name>?code=<code>` when the cookie names a jam (`jams::path_of`), otherwise to `/dashboard`, with four cookies (state and jam cleared, session, device).

#### `ansekai::auth::signed_in(config, user, status, proven = false)` (public)
Creates a session in the database and returns a response with `{user}` and two cookies: session and device. When the password changed since `user` was read there is no session, the answer is 410 `code_expired`. Used by register, login, reset, and the second step.

#### `ansekai::auth::check_password(request, user_id, typed)` (public)
Used when a sensitive step needs the password again. Returns empty if OK or if the account has no password. Empty typed password gives 400 `password_required`; the limiter takes a try (a right password gives it back); too long or wrong gives 401 `wrong_password`. Callers (grep): `change_email` and `second_factor::admin_start`. It is declared in the header so other modules can use it, but none does yet.

#### `ansekai::auth::known_device(request, name)` (public)
Returns true if the device cookie matches a `login_devices` row of the account whose email, username or id equals `name`, and the row is less than 180 days old. False if the cookie or name is empty. Callers: `login`, `second_factor::login_second`. Only the server reads the cookie (it is `HttpOnly`), and only paths under `/api/auth` get it.

#### `ansekai::auth::is_json(request)` (public)
True if `Content-Type` starts with `application/json`. A browser form from another site cannot send this without a CORS preflight, so it works as a CSRF guard. Used by almost every POST handler.

#### `ansekai::auth::request_user(request)` (public)
The one function that says who is asking. On a node (`site::settings()->role == "node"`): reads the signed ticket (`homes::read_ticket`), and if it names a user (not `"-"`) loads that user unless banned; returns a `User` with `is_admin` false and no hold. On the main: with a session cookie, `session_user`; with no cookie, an OAuth token (`oauth::oauth_user`) or a deploy key (`deploy_user`). It runs a query, so only use it in Blocking routes. Called by nearly every module (billing, games, storage, rooms, worlds, and so on).

#### `ansekai::auth::add_routes(router, config)` (public)
Registers: POST `/api/auth/register`, `/register/code`, `/login`, `/login/code`, `/forgot`, `/reset`, `/logout`; GET `/api/auth/me`; POST `/api/account/email`, `/email/code`, `/name`, `/avatar`, `/avatar/remove`; GET `/api/account/avatar`; GET `/api/auth/google`, `/api/auth/google/callback`. The config is captured by reference, so it must outlive the router.

#### `ansekai::auth::refuse_held(request)` (public)
Called for forwarded panel requests. Only non-GET requests to `/api/games`, `/api/plan`, `/api/game` or `/api/game/...` are checked. A `suspended` account gets 403 `account_suspended` (with `until`). Then: for a path under `/api/game/` other than `/api/game/delete`, if the game (from `homes::request_game`, 36 chars) belongs to this user and is locked (over the plan's game limit) and not deleted, 423 `game_locked`. Deleting is allowed so the owner can make room. Empty means "go on".

### `src/auth/second_factor.cpp` — TOTP second step for the admin

Implements RFC 6238 TOTP (6 digits, 30 second step, HMAC-SHA1 through OpenSSL `EVP_Q_mac`) and 10 recovery codes. Only the admin side can turn it on. At the password sign in (`login`) the second step is asked only for the admin or an account without email; `reset_password` and `google_callback` ask it for any account that has `totp_secret`. Database columns used: `users.totp_secret`, `totp_pending`, `totp_last_step`, `second_factor_fails`, `second_factor_fails_since`; tables `second_factor_tickets` and `recovery_codes`. `totp_secret` and `totp_pending` are kept locked with AES-256-GCM (`site::secrets`, values start with `enc1:`).

#### Constants
`kStepSeconds` 30; `kTicketMinutes` 5 (ticket life); `kTicketTries` 5 (tries per ticket); `kMaxFails` 10 and `kFailWindowMinutes` 15 (wrong codes per account before it waits); `kRecoveryCodes` 10; `kRecoveryBytes` 8 (random bytes of a recovery code, 16 letters); `kOldRecoverySize` 10 (letters of the codes older builds gave, they work until they are used or made again); `kSessionCookie` (duplicate of the one in routes.cpp, needed to keep the current session when others are closed); `kBase32` the RFC 4648 alphabet.

#### `enum class Check { Right, Wrong, Locked }`
Result of checking a code.

#### `bytes_of_hex(hex)` (private)
Hex string to bytes with `std::stoi`. Used to turn the random token (hex) into the raw secret.

#### `base32(bytes)` / `from_base32(text)`
Encode to / decode from base32 (no padding). Decode skips characters not in the alphabet. Authenticator apps use base32 secrets.

#### `code_at(key, step)`
HMAC-SHA1 of the 8-byte big endian step counter, dynamic truncation (RFC 4226), six digits zero padded. Throws `std::runtime_error("hmac failed")` if OpenSSL fails.

#### `current_step()`
Unix seconds divided by 30.

#### `cleaned(code)`
Keeps only letters and digits, lowercased, so "123 456", "ABCD-EF12-3456-7890" work.

#### `right_step(secret, code, last_step)`
Tries steps now-1, now, now+1 (clock drift) and accepts only a step greater than `last_step` (so a code works once). Compares with `same_text` (constant time, from `crypto.hpp`). An empty secret (one that couldn't be opened) has no codes. Returns the step or nothing.

#### `enum class Who { Stranger, Admin }`
Who types the code: someone who only showed the password, or the admin in a browser that signed in before (`known_device`) or is signed in now. The two count apart, so whoever has the password can't keep the admin waiting.

#### `admin_guesses()`
A static `limits::Guesses` (10 wrong codes in 15 minutes) for `Who::Admin`, in memory.

#### `take_try(database, user_id, who)`
Takes a try before the code is compared, so codes sent at once each take one. For the admin from `admin_guesses`; for a stranger one SQL update increments `second_factor_fails` inside the 15 minute window or restarts the count at 1, and changes no row once 10 are used. False means no try is left.

#### `right_try(database, user_id, who)`
The code was right: the admin gets the try back, for a stranger `second_factor_fails` goes to 0.

#### `tell_wrong(database, user_id)`
After a wrong code of a stranger: when the count is exactly 10 it sends an admin alert (`site::alerts::tell`), someone knows the password.

#### `tell_recovery(database, user_id)`
After a recovery code was used: an admin alert with the name of the admin and how many codes are left, so an admin who didn't use it knows.

#### `check(database, user_id, typed, who, secret_column = "totp_secret")`
Loads the secret (column name is a trusted constant, "totp_secret" or "totp_pending") and the last step. No secret gives Wrong; no try left (`take_try`) gives Locked, also for a right code. A 6 character code is tried as TOTP: the secret is opened with `site::secrets::open` and given to `right_step`; the last step is moved with a conditional `UPDATE ... WHERE totp_last_step < $2` so two parallel requests with the same code cannot both win. A 16 character code (or one of 10 from an older build) is a recovery code (only for the real secret column, not the pending one): its hash is marked used with `used_at IS NULL` condition and `tell_recovery` tells the admins. Success calls `right_try`. Anything else is Wrong, and `tell_wrong` looks at the count when a stranger typed it.

#### `new_recovery_codes(database, user_id)`
Deletes old codes, makes 10 random 16-char codes (8 random bytes as hex), stores only the SHA-256 hash of each, and returns them as `xxxx-xxxx-xxxx-xxxx` strings (the only time the user sees them).

#### `state_of(database, user_id)`
`{enabled, recoveryLeft}`: whether `totp_secret` is set and how many recovery codes are unused.

#### `code_of(request)`
The `code` string of the body, cut to 40 chars, or empty.

#### `refused(result)`
Locked gives 429 `too_many_tries`, else 401 `wrong_code`.

#### `login_second(config, request)` — POST /api/auth/login/second
Needs JSON and a string `ticket`. One SQL statement increments `attempts` for a live ticket (not expired, under 5 attempts) and returns the user id; no row gives 410 `code_expired`. Then `check`, as `Who::Admin` when `known_device` knows the browser and as `Who::Stranger` when not. On success it deletes that ticket and all expired tickets, reloads the user (missing or banned gives 410), and `signed_in`. Note: a ticket that was used with a wrong code still counts the attempt even before the code is checked.

#### `admin_state(request)` — GET /api/admin/second-factor
`site::admin_before_second_step(request)` gives the admin or the route answers 404 (the admin side is hidden). Returns `state_of`. It is not `admin_of`: an admin without a second step must be able to reach these routes to set one up, because `admin_of` answers 404 for that admin.

#### `admin_start(request)` — POST /api/admin/second-factor/start
404 if not admin; 409 `already_enabled`; 409 `password_required` if the admin has no password; then `check_password` with the typed `password` (a stolen session must not be able to enable it). Makes a 20 byte secret, stores it in `totp_pending` locked with `site::secrets::seal`, and returns the plain secret as `{secret, uri}` where `uri` is an `otpauth://totp/...` link (the label is the username or email, the issuer is "Ansekai" plus the node name when set; the `escape` lambda percent-encodes anything except letters, digits, `-._`).

#### `admin_confirm(request)` — POST /api/admin/second-factor/confirm
Checks a code against `totp_pending`. If right: moves pending to `totp_secret` (in SQL, so it stays locked), ends everything else that opens the account of the admin with `close_access` (other sessions, programs), makes recovery codes and returns the state plus `recoveryCodes`. Sends an alert that it was turned on.

#### `admin_change(request, disable)` — disable and recovery routes
Needs a right code from the active secret. `disable` true: clears the secret and pending, deletes recovery codes, sends an alert, returns the state. False: makes new recovery codes and returns them.

#### `ansekai::auth::second_factor::required(database, user_id)` (public)
True if the account has a `totp_secret`. Called by `login`, `reset_password`, `google_callback`.

#### `ansekai::auth::second_factor::ask(database, admin, password, code, codes)`, `ask_app(database, admin, code)` (public)
The password and the code of the app again, for the admin side (`site/critical.cpp`) and for a new email of an admin. An empty field is 401 without a try. Else one try is taken from `users.admin_fails` before anything is compared: 10 in 15 minutes, then 429 `too_many_tries` with `retryAfter`, and the tenth wrong one goes to every admin by mail (`tell_admins_of_guesses`). 401 `wrong_password` comes before the code is looked at, so it isn't used up; 401 `wrong_code`. A recovery code counts only with `Codes::AppOrRecovery`. Right ones give their try back.

#### `ansekai::auth::second_factor::ticket_for(database, user, with_password = false)` (public)
Creates a random ticket, stores its hash with a 5 minute expiry and the `access_epoch` of the user, returns the plain ticket for the browser. A ticket alone opens nothing; it only allows tries, and none after the password changed.

#### `ansekai::auth::second_factor::add_routes(router, config)` (public)
Registers POST `/api/auth/login/second`, GET `/api/admin/second-factor`, POST `.../start`, `.../confirm`, `.../disable`, `.../recovery`. All Blocking.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kSessionSeconds` | 30 days | session cookie life |
| `kDeviceDays` / `kDevicesKept` | 180 days / 10 | known browsers |
| `kStateSeconds` | 10 min | Google state cookie and jam cookie |
| `kMinPasswordSize` / `kMaxPasswordSize` | 8 / 128 bytes | password length |
| `kMaxNameSize` | 80 | display name length |
| `kMaxAvatarSize` | 256 KiB | avatar upload |
| `kLoginWindow`, `kLoginsFromOne`, `kLoginsFromAll`, `kLoginsFew` | 15 min, 10, 50, 3 | wrong passwords per account name: from one address, from everywhere, and from each address after that |
| `kSignUps`, `kSignUpsOfLine` | 30, 100 per hour | sign ups per address and per line of IPv6 |
| `kStepSeconds` | 30 | TOTP step |
| `kTicketMinutes`, `kTicketTries` | 5, 5 | second step ticket |
| `kMaxFails`, `kFailWindowMinutes` | 10, 15 | wrong second step codes |
| `kRecoveryCodes`, `kRecoveryBytes` | 10, 8 | recovery codes, 16 letters each |
| Config `login_enabled`, `secure_cookies`, `public_url`, `google_client_id` | (from config) | switches and URLs |
| Site settings `sign_in`, `sign_up`, `pre_registration`, `admin_path`, `role`, `node_name` | (from site settings) | runtime switches |

## Things that bite

- Never reveal whether an email has an account: sign up, forgot, change email all answer the same for taken and free addresses, and hash the password either way. Keep that when you edit.
- `request_user` runs a query; use it only in `RouteMode::Blocking` routes.
- Every POST handler must check `is_json` (CSRF guard). `change_avatar` uses the `image/` type check for the same reason.
- A try is taken before the password or the code is checked, and only a right one is given back (`right_login`, `right_try`). A new place that checks a password must do both.
- Reset password and change email delete sessions, devices and OAuth tokens on purpose; keep that.
- Password length is checked before the code is consumed in `reset_password`, so a bad password does not burn the code.
- In `second_factor.cpp` the column name inserted into SQL (`secret_column`) must stay a trusted constant, never user text.
- `kSessionCookie` is defined twice (routes.cpp and second_factor.cpp); change both.
- Ban and "login closed" are checked again after the code step, because they can change meanwhile.
- The routes capture `config` by reference; it must outlive the router.
- `bytes_of_hex` in routes.cpp and in second_factor.cpp are two different private functions with different return types.

## How to change it

1. **Add a new account field route** (for example a locale): add a handler in the anonymous namespace of `routes.cpp` copying `change_name` (is_json, `request_user`, validate with `text_field`, `UPDATE users`), add the field to `user_json` if the panel needs it, then register it in `auth::add_routes`. Add a migration for the column (never edit an old migration).
2. **Change password rules**: edit `kMinPasswordSize` / `kMaxPasswordSize`; they are used by `register_user`, `login` and `reset_password`.
3. **Change the sign in rate limit**: edit `kLoginWindow`, `kLoginsFromOne`, `kLoginsFromAll`, `kLoginsFew`; how they work together is in `limits::Guesses`.
4. **Support another picture type**: add a signature check in `picture_type`; the `avatar` handler returns whatever mime type is stored.
5. **Require the second step for normal users**: in `login`, the branch `user->is_admin || user->email.empty()` is where `second_factor::required` is asked; the admin-only enable routes live in `second_factor.cpp` (`admin_start` and others use `site::admin_of`), so you would also need non-admin enable routes.
