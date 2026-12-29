# backend-auth: module index

Read this page first. It tells you what the `auth` module is, who uses it, and which part file to open for which question. The deep detail (every function) is in the two part files. The design view (flows, locks, failure, tests) is in [`ARCHITECTURE.md`](../../../backend/src/auth/ARCHITECTURE.md).

## What this module is, in plain words

**Ansekai** is a game backend that you can host yourself. Game developers sign up on a web **panel**, make games, and use services such as rooms, storage and plugins. **Tsunagi** is the io_uring network engine under Ansekai. **Main** is the central Ansekai server: it owns the database of accounts and the panel. A **node** is an extra server that joins the network and runs games near players. A **home** is the server where one game lives.

The `auth` module answers one question: **who is asking?** It also holds everything that is needed to answer it:

- the `User` record (an *account*: a developer who uses the panel, not an end player of a game);
- sign up, sign in, sign out, forgot password, change e-mail, change name, profile picture;
- one-time codes sent by e-mail (the "code step" of sign in and sign up);
- Google sign in;
- a second step (authenticator app code) for the admin;
- **deploy keys**: secret keys that let tools such as the CLI act as the owner of one game, only for a short list of requests;
- all cryptography helpers (random tokens, SHA-256, HMAC, Argon2id password hashing, Ed25519 signatures, X25519 key exchange). Other modules use them too;
- the **plan table** (`solo`, `studio`, `live`, and the special `unlimited`): the limits of each plan.

Code lives in two folders:

- `backend/include/ansekai/auth/*.hpp`: the public headers.
- `backend/src/auth/*.cpp`: the implementation (8 files).

## Where it sits in the system

```
 browser / panel ---cookie---+
 CLI (deploy key) --Bearer---+--> request_user(request) --> User   --> billing, games, storage,
 OAuth client (MCP) --token--+     (routes.cpp)                       rooms, worlds, plugins ...
 node: signed ticket from main --+

 auth calls:  Postgres (db)      mail (codes, alerts)      site (settings, local check, terms)
              limits (login rate limit)   network::homes (tickets, game of request)
              oauth (end tokens)   games (find_game)   billing tables (read only)   libcurl (Google)
```

Who calls it:

- Almost every other backend module calls `request_user` to learn who is asking, and `find_plan` to learn the limits.
- `main.cpp` registers the routes (`add_routes`, `add_deploy_key_routes`, `second_factor::add_routes`).
- Crypto helpers (`random_token`, `sha256_hex`, `hmac_sha256_hex`, signing, key exchange) are used by oauth, network, peers, mail, worlds, billing and others.
- `site/site.cpp` calls `create_admin` (the setup wizard) and `set_everyone_unlimited`.
- `players` use `normalize_email`, `hash_password`, `waste_password_check` for game players (not accounts).

## File to content to link

| File | What it holds | Where to read |
|---|---|---|
| `include/ansekai/auth/accounts.hpp` | `User`, `GoogleLogin`, account and session function declarations | [part 1](part-1.md#includeansekaiauthaccountshpp--account-and-session-api) |
| `include/ansekai/auth/codes.hpp` | code purposes, `CodeTicket`, `CodeCheck`, `CodeResult` | [part 1](part-1.md#includeansekaiauthcodeshpp--e-mail-code-api) |
| `include/ansekai/auth/crypto.hpp` | crypto declarations, `SigningKeys` | [part 1](part-1.md#includeansekaiauthcryptohpp--crypto-api) |
| `include/ansekai/auth/deploy_keys.hpp` | `deploy_user`, `add_deploy_key_routes`, the four scopes | [part 1](part-1.md#includeansekaiauthdeploy_keyshpp--deploy-key-api) |
| `include/ansekai/auth/google.hpp` | `GoogleProfile`, Google functions | [part 1](part-1.md#includeansekaiauthgooglehpp--google-api) |
| `include/ansekai/auth/plans.hpp` | `Plan`, `kSolo`, `kUnlimited`, plan functions | [part 1](part-1.md#includeansekaiauthplanshpp--plan-table-api) |
| `include/ansekai/auth/plan_store.hpp` | `Refusal`, `Use`, changes of the plan table | [part 1](part-1.md#includeansekaiauthplan_storehpp--changes-of-the-plan-table) |
| `include/ansekai/auth/routes.hpp` | `request_user`, `signed_in`, `check_password`, `known_device`, `is_json`, `refuse_held`, `add_routes` | [part 1](part-1.md#includeansekaiauthrouteshpp--session-routes-api-implementation-in-part-2) and [part 2](part-2.md#srcauthroutescpp--account-routes-session-helpers-request_user) |
| `include/ansekai/auth/second_factor.hpp` | `required`, `ticket_for`, `add_routes` of the admin second step | [part 1](part-1.md#includeansekaiauthsecond_factorhpp--admin-second-step-api-implementation-in-part-2) |
| `src/auth/accounts.cpp` | accounts and sessions in Postgres, `normalize_email` | [part 1](part-1.md#srcauthaccountscpp--accounts-and-sessions-in-postgres) |
| `src/auth/codes.cpp` | one-time e-mail codes (send, check, fake ticket) | [part 1](part-1.md#srcauthcodescpp--one-time-e-mail-codes) |
| `src/auth/crypto.cpp` | OpenSSL helpers, Argon2id with hash slots | [part 1](part-1.md#srcauthcryptocpp--openssl-helpers) |
| `src/auth/deploy_keys.cpp` | deploy keys: allow-list `kRoutes`, key routes, `deploy_user` | [part 1](part-1.md#srcauthdeploy_keyscpp--keys-for-tools) |
| `src/auth/google.cpp` | Google OAuth URL and code to profile | [part 1](part-1.md#srcauthgooglecpp--google-oauth-sign-in) |
| `src/auth/plans.cpp` | the plans in memory, `find_plan`, `check_limits`, `load_plans` | [part 1](part-1.md#srcauthplanscpp--the-plan-table) |
| `src/auth/plan_store.cpp` | make, change, stop and delete plans, who has one, plans for other servers | [part 1](part-1.md#srcauthplan_storecpp--changes-of-the-plan-table) |
| `src/auth/routes.cpp` | all account HTTP routes, limiter, `request_user`, `refuse_held` | [part 2](part-2.md#srcauthroutescpp--account-routes-session-helpers-request_user) |
| `src/auth/second_factor.cpp` | TOTP and recovery codes for the admin | [part 2](part-2.md#srcauthsecond_factorcpp--totp-second-step-for-the-admin) |

Other useful anchors: constants and limits table ([part 1](part-1.md#settings-constants-and-limits), [part 2](part-2.md#settings-constants-and-limits)); traps ([part 1](part-1.md#things-that-bite), [part 2](part-2.md#things-that-bite)); change recipes ([part 1](part-1.md#how-to-change-it), [part 2](part-2.md#how-to-change-it)).

## Key concepts

- **Session**: a random token in the cookie `ansekai_session`. The database keeps only its SHA-256 hash. Lifetime 30 days.
- **Ticket**: a random token that the browser holds while a step is half finished ("a code was mailed, come back with it"). Only its hash is stored. A ticket alone opens nothing.
- **Code**: eight letters and digits in the inbox. The code is bound to its email and its purpose (hash of `purpose:email:code`), works once and lives 10 minutes. A ticket takes 5 wrong tries. An email gets at most 5 mails of one purpose while a code lives; a ticket made after that opens with the code of a mail that is already in the inbox.
- **Purpose**: `sign_in`, `sign_up`, `reset`, `email`. A code of one purpose never opens another.
- **Never store raw secrets**: sessions, tickets, codes, deploy keys, recovery codes are stored only as SHA-256.
- **Same answer for taken and free e-mails**: nobody can learn which e-mails have accounts (`send_taken`, `send_nothing`, `waste_password_check`).
- **Second step**: TOTP (RFC 6238) or one of ten recovery codes. It is for the admin; it needs no mail server.
- **Deploy key**: `ansekai_dk_` plus 48 hex chars, with scopes `read`, `write`, `publish`, `delete`. It only works for the listed method and path pairs in `kRoutes`.
- **Hold**: an account can be `suspended` (may look, not change) or `banned` (signed out everywhere).
- **Plan**: a row of limits. `unlimited` exists only for self-hosted servers.
- **Hash slot**: Argon2id uses 64 MiB and a core, so only a few run at once; the rest wait one second and then get `Busy`.

## Reading order for a newcomer

1. This page, then the "How it works from start to finish" section of [part 1](part-1.md#how-it-works-from-start-to-finish) and [part 2](part-2.md#how-it-works-from-start-to-finish).
2. [`ARCHITECTURE.md`](../../../backend/src/auth/ARCHITECTURE.md) for the big picture.
3. `accounts.hpp` and `accounts.cpp` (the `User` record and the session functions).
4. `codes.cpp` (the one-time codes).
5. `routes.cpp`, starting from `register_user`, `register_code`, `login`, `login_code`, then `request_user`.
6. `crypto.cpp` (hashing and slots).
7. `second_factor.cpp`, `deploy_keys.cpp`, `google.cpp`, `plans.cpp`, `plan_store.cpp`.
8. "Things that bite" in both parts before you change anything.
