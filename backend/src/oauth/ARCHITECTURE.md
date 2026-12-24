# OAuth module: architecture

Detailed per-symbol notes: [part-1.md](../../../guide/en/backend-oauth/part-1.md). Index: [README.md](../../../guide/en/backend-oauth/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## Purpose

An OAuth 2.1 authorization server built into **main** (the central Ansekai server). Programs (first the MCP server at `/mcp`) get tokens that act as the account owner, limited by scopes and games, on a fixed allow-list of panel routes. Code: `oauth.cpp` and `include/ansekai/oauth/oauth.hpp`.

## Parts and how they talk

```
 program (client)                         browser (owner)
     |                                        |
     | metadata, register, authorize,         | /connect page (frontend)
     | token, revoke   (public, CORS *)       | request_detail, approve, deny,
     v                                        | apps, forget_app (cookie only)
 +-------------------------------------------------------------+
 | oauth.cpp                                                   |
 |  helpers (form, base64, PKCE, redirect rules, lists)        |
 |  endpoints  <->  PostgreSQL (db::thread_connection)         |
 |  kRoutes allow-list + bearer_access / oauth_user            |
 +-------------------------------------------------------------+
     ^ add_routes (main.cpp)   ^ oauth_user (auth/routes.cpp), end_all (auth/accounts.cpp)
     ^ route_scope, bearer_access, reaches_game, token_routes, issuer (mcp/mcp.cpp)
```

It uses `auth::sha256_hex`, `random_token`, `same_text`, `find_user`, `request_user`; `network::homes::request_game`; `site::settings()->role`.

## Main data flows

Authorization code flow:

```
register_client -> good_redirect of each address -> oauth_clients(id, redirect_uris, secret_hash?)
authorize       -> oauth_requests (10 min)  -> 302 /connect?request=ID
approve (cookie)-> TX: upsert oauth_grants, insert oauth_codes(hash, 60 s),
                       delete request, delete old codes -> {redirect: ...?code&state&iss}
token (code)    -> TX: SELECT ... FOR UPDATE code row; check used/expired/redirect/PKCE/resource
                       mark used, issue -> oauth_tokens(hashes, family)
```

Token use:

```
request + "Authorization: Bearer ansekai_at_..."
  auth::request_user (no cookie) -> oauth_user
     route in kRoutes? -> bearer_access (hash lookup, not expired, user not banned,
     is_admin=false) -> scope in access.scopes? -> if games limited:
     path != /api/games and request_game in access.games -> User
```

Refresh: `token` with `refresh_token`: hold the account, lock row `FOR UPDATE`, if already rotated, or if the token only names a family of this client, then delete the whole family and answer `invalid_grant`, else mark rotated, cut its access life, `issue` a new pair in the same family.

## State and where it lives

- **PostgreSQL** (migrations `095_oauth.sql`, `097_oauth_logos.sql`, `178_access_ends_at_once.sql`): `oauth_clients`, `oauth_requests`, `oauth_grants`, `oauth_codes`, `oauth_tokens`. Foreign keys use `ON DELETE CASCADE`, so deleting a user, client or grant removes the rest. Only SHA-256 hashes of codes, tokens and client secrets are stored.
- **Memory**: only `public_url` (set once in `add_routes`), and the constant tables `kScopes`, `kRoutes`.
- **Files**: none.
- Cleanup happens inside requests: old unused clients (30 days) at `register_client`; expired requests at `authorize`; codes expired over a day at `approve`; rotated tokens over a day at refresh.

## Threads and locks

Handlers run in `RouteMode::Blocking`, so they may block on the database. Each thread uses its own connection (`db::thread_connection`). No mutex in this file. Races are handled by the database: whatever makes or ends tokens holds the row of the account first (`hold_account`), then `SELECT ... FOR UPDATE OF` on the code or token row inside a `db::Transaction`, so two requests with the same code or refresh token cannot both succeed. `public_url` is written once before serving and only read after. (unclear: whether `bearer_access` is also called from non-blocking threads; MCP calls it, see `mcp/mcp.cpp`.)

## Failure and recovery

- A plain failure in `token` returns without `commit`; the `db::Transaction` destructor rolls back.
- Reuse of a code or refresh token commits the family delete first, then returns an error (otherwise the delete would roll back).
- A database exception propagates to the router (unclear: exact mapping to an HTTP answer; it is outside this module).
- Authorization errors go to `/connect?error=...` and never to the program, so the server is never an open redirect.
- Expired rows are harmless; they fail the `expires_at` checks and are cleaned later.

## Security boundaries

- Trusts: the signed-in cookie user for approving (`panel_user` refuses any `Authorization` header, so a token can never approve).
- Checks: PKCE S256 only (challenge exactly 43 chars, verifier 43-128 chars from the allowed set), exact redirect match, `good_redirect` rules (https, loopback, app scheme; only letters an address may have; no `@` in host; no `javascript` and similar) at registration, when a sign in starts and each time the waiting request is loaded, resource must be `public_url` or `public_url/mcp`, scopes must be known and a subset of the offered ones, games must be owned and not deleted.
- Lists (addresses, scopes, games) go to and from Postgres as JSON, an address with a comma stays one address.
- Client secrets compared with `same_text` on hashes. Codes single use; reuse kills the family.
- Tokens never admin (`is_admin = false`), banned users refused, nodes refuse tokens.
- Allow-list: game delete, game secrets, account and admin routes are not in `kRoutes`.
- A limited-games grant cannot call `/api/games` and needs a valid game id.
- `end_all` runs when the password or the e-mail of the account changes and when its second step is turned on. It takes waiting codes too.
- A refresh token names its family, so one that comes back is found out as long as its line lives.
- CORS `*` on token, register, revoke and metadata answers, which use no cookies.

## Performance limits

One to a few SQL statements per call. `bearer_access` runs on every token request: one join plus `find_user`, and a `last_used_at` write at most once a minute. `oauth_user` and `route_scope` scan 70 routes linearly. `apps` runs one query per limited game. Indexes: `oauth_requests_expiry`, `oauth_codes_expiry`, `oauth_tokens_family`, `oauth_tokens_grant`, `oauth_tokens_expiry`, plus unique hashes. Limits: 10 redirects per client, name 100, URIs 500, state 500.

## Tests

- `backend/tests/e2e/oauth.py`: `test_oauth` (full flow, via helpers `register`, `authorize`, `consent`, `with_token`), `test_oauth_ends` (what ends with a password, also in the middle of a refresh, and old refresh tokens) and `test_mcp` (MCP with a token). Registered in `backend/tests/e2e/__main__.py`.
- See `backend/tests/ARCHITECTURE.md`. No unit tests for this module (unclear: none found by search).

## How to add / change

1. **New panel route for tokens**: add `{"METHOD","/api/...","scope"}` to `kRoutes` and raise the `std::array<Route, 70>` size. A per-game route must carry a game id readable by `homes::request_game`. MCP sees it through `token_routes`.
2. **New scope**: append to `kScopes` (raise 12), use it in `kRoutes`, update the consent page in `frontend/src/app/connect/`.
3. **Lifetimes**: edit `kAccessSeconds`, `kRefreshDays`, `kCodeSeconds`, `kRequestMinutes`.
4. **Redirect or resource rules**: `good_redirect`, `read_resource`.
5. **New column**: add a new numbered migration (never edit old ones), then update the SELECT/INSERT. Rows are read by position, so keep column order.
6. After any change run the e2e step `test_oauth`.
