# backend-oauth — part 1: OAuth 2.1 server (oauth.hpp, oauth.cpp)

## What this part is

Ansekai is a game backend (a service that gives games accounts, data, rooms, plugins and so on). Its web panel lets a signed-in owner manage games. Sometimes a *program* wants to act for that owner: first of all the AI assistants that talk to the MCP server (MCP = a protocol AI assistants use to call tools; it lives at `/mcp`). This module is the OAuth 2.1 server that lets such a program ask the owner for permission, and then gives it a limited token.

OAuth in one breath: the program (the "client") registers itself, sends the user to a consent page, the user clicks Allow, the program receives a short-lived "code" and trades it for an access token plus a refresh token. PKCE (a proof made from a random secret called the verifier; only its SHA-256 hash, the challenge, travels first) makes sure only the program that started the flow can finish it. The token only reaches panel routes whose "scope" the user allowed, and only the games the user chose.

Two files make the module: `oauth.hpp` (the small public API used by other modules) and `oauth.cpp` (all logic, endpoints, the route/scope table, and database access). Everything runs on the **main** server (the central Ansekai server; a **node** is an extra regional server). A node never accepts OAuth tokens itself.

## How it works from start to finish

```
program                         Ansekai main                         user (panel, signed in)
  |  GET /.well-known/...  ---->  metadata (where the endpoints are)
  |  POST /oauth/register  ---->  register_client -> oauth_clients row, client_id
  |  open browser /oauth/authorize?client_id&redirect_uri&code_challenge...
  |                              authorize -> oauth_requests row, redirect to /connect?request=ID
  |                                                         /connect page calls:
  |                              request_detail <---- GET /api/oauth/request?id=ID
  |                              approve  <---- POST /api/oauth/approve {request,scopes,games}
  |                                 -> oauth_grants (upsert) + oauth_codes row
  |  <--- browser redirect to program's redirect_uri?code=...&state=...&iss=...
  |  POST /oauth/token (code + code_verifier) -> token -> issue -> oauth_tokens row
  |  <--- access_token (1 h) + refresh_token (30 d)
  |  call panel API with "Authorization: Bearer ansekai_at_..."
  |        auth::request_user -> oauth_user -> route table + scope + game check
  |  POST /oauth/token (refresh_token) -> rotate, new pair
  |  POST /oauth/revoke  -> delete the token family
```

Other modules call in:
- `main.cpp` calls `add_routes` once at start.
- `auth/routes.cpp` (`request_user`) calls `oauth_user` when a request has no session cookie. `auth::close_access` in `auth/accounts.cpp` calls `end_all` when a password or an e-mail changes.
- `mcp/mcp.cpp` calls `route_scope`, `bearer_access`, `reaches_game`, `token_routes` and `issuer`.

The data lives in five tables made by migrations `095_oauth.sql` and `097_oauth_logos.sql` (the latter adds `logo_uri` to `oauth_clients`): `oauth_clients`, `oauth_requests`, `oauth_grants`, `oauth_codes`, `oauth_tokens`. (Their exact columns I read only through the queries below.) Tokens and codes are never stored in clear: only their SHA-256 hex hash is stored.

## Files

### `Ansekai/backend/include/ansekai/oauth/oauth.hpp` — public API of the OAuth module

A header in namespace `ansekai::oauth`. It includes accounts, config and router headers. Only what other modules need is declared here.

#### `struct Access`
What a valid access token is allowed to do. Fields:
- `auth::User user` — the account owner who gave the token.
- `std::string grant` — id of the grant row (the user's permission for this client).
- `std::string client` — the client id of the program.
- `std::vector<std::string> scopes` — allowed scopes, e.g. `games:read`.
- `std::optional<std::vector<std::string>> games` — list of allowed game ids. Empty optional (not an empty list) means "every game of the account".

#### `struct TokenRoute`
One route a token can reach: `method`, `path`, `scope` (all `string_view`, pointing to static text). Used by the MCP server to tell an assistant what it can call.

#### `bearer_access(const http::Request&) -> std::optional<Access>`
Declared here, defined in the cpp. Returns the access of the token in the `Authorization` header, or empty if there is none or it ended.

#### `reaches_game(const Access&, std::string_view game) -> bool`
Can this access touch that game.

#### `route_scope(method, path) -> std::optional<std::string_view>`
The scope a panel route needs; empty if no token may ever call that route.

#### `token_routes() -> std::vector<TokenRoute>`
Every route a token can reach.

#### `oauth_user(const http::Request&) -> std::optional<auth::User>`
The token owner if this exact request is allowed by scopes and games.

#### `issuer() -> const std::string&`
The public address of this server (the "issuer" of tokens).

#### `end_all(db::Database&, const std::string &user_id) -> void`
Deletes every token of the account and every code that waits to become one.

#### `add_routes(http::Router&, const core::Config&) -> void`
Registers all OAuth HTTP routes.

### `Ansekai/backend/src/oauth/oauth.cpp` — the whole OAuth server

Includes crypto (`sha256_hex`, `random_token`, `same_text`), auth routes (`request_user`), database, homes (`request_game`), site (`settings()->role`), nlohmann json. Order inside the file: constants at global level, then an anonymous namespace of private helpers and endpoint handlers, then the public functions defined as `ansekai::oauth::...`, then `add_routes`.

#### Constants (global scope)
- `kAccessPrefix = "ansekai_at_"` — every access token starts with this. `bearer_token` uses it to tell an Ansekai OAuth token from other bearer tokens.
- `kRefreshPrefix = "ansekai_rt_"` — prefix of refresh tokens.
- `kClientPrefix = "ansekai_client_"` — prefix of client ids.
- `kSecretPrefix = "ansekai_cs_"` — prefix of client secrets.
- `kSecretBytes = 32` — the number of random bytes passed to `random_token` for secrets, codes, access and refresh tokens. `random_token(n)` (in `auth/crypto.cpp`) draws `n` random bytes with OpenSSL `RAND_bytes`, throws `std::runtime_error` if that fails, and returns them as hex text, so 32 bytes give 64 characters. Client ids use `random_token(16)`.
- `kAccessSeconds = 3600` — access token life, one hour.
- `kRefreshDays = 30` — refresh token life.
- `kCodeSeconds = 60` — authorization code life.
- `kRequestMinutes = 10` — how long a waiting consent request lives.
- `kMaxNameSize = 100`, `kMaxUriSize = 500`, `kMaxRedirects = 10`, `kMaxStateSize = 500` — input size limits.
- `kScopes` — the 12 scopes: `games:read`, `games:write`, `code:read`, `code:write`, `code:publish`, `code:delete`, `data:read`, `data:write`, `players:read`, `players:write`, `metrics:read`, `logs:read`. The consent page explains each. Note: no route in `kRoutes` currently uses `logs:read` (unclear: whether it is reserved for later).

#### `struct Route` (private)
Same three fields as `TokenRoute`. Private copy used by the table.

#### `kRoutes` (private, 70 entries)
The allow-list of panel routes a token can reach, each with the scope it needs. Grouped as in the source:
- `games:read` — GET `/api/games`, `/api/game`, `/api/game/usage`, `/api/game/rooms/regions`.
- `games:write` — POST `/api/games` and the game settings: `module`, `auth-method`, `limits`, `sdks`, `cache/settings`, `storage/settings`, `data/rules`, `realtime/rules`, `rooms/regions`, `plugins/settings`.
- `code:read` — GET plugins, plugin, loops, loop, rooms, room-template.
- `code:write` — POST create/save/test of plugins and loops, create/save of room templates.
- `code:publish` — publish/rollback/enable of plugins; publish/rollback/start/stop/rate of loops; publish/rollback of room templates; rooms open/close.
- `code:delete` — delete of plugins, loops, room templates.
- `data:read` — GET data, realtime, cache, storage, content; POST `/api/game/storage/url` (it only reads, it makes a download address).
- `data:write` — data set/delete, realtime set/delete/delete-tree, cache clear, storage update/delete/folder/folder delete/folder move, content save/publish/rollback/versions delete.
- `players:read` — GET `/api/game/players`.
- `players:write` — player delete, reset-password, reset-sessions.
- `metrics:read` — GET `/api/game/metrics`.

The comment says: deleting a game, game secrets, the account itself and everything of the admin stay for a signed-in owner only. The array size `70` must equal the entry count (a mismatch fails to compile).

#### `public_url` (private global string)
The server's own public address without a trailing slash. Set once in `add_routes`. Read by every handler and by `issuer`.

#### `text_field(json body, name) -> std::string`
Returns the string value of a key in a JSON object, or `""` when the key is missing or not a string.

#### `ANSEKAI_LIST(parameter)` (macro)
A piece of SQL: `ARRAY(SELECT jsonb_array_elements_text($n::jsonb))`, the list of a JSON parameter as an array of Postgres. Used where scopes, addresses and game ids are written.

#### `list_of(db::Value) -> std::vector<std::string>`
Reads a list that came as JSON text; the queries select arrays with `to_jsonb(...)::text`. A NULL list is an empty vector. Lists travel to and from Postgres as JSON, so an item is kept whole whatever letters it has, a comma too.

#### `list_text(items) -> std::string`
The reverse: the items as JSON text, for a parameter that the query reads through `ANSEKAI_LIST`.

#### `joined(items, between) -> std::string`
Joins items with one character. Used for the `scope` answer of the token endpoint (space separated).

#### `read_scopes(asked) -> std::optional<std::vector<std::string>>`
Checks every asked scope is in `kScopes`; returns empty optional if any is unknown. Otherwise returns the scopes in `kScopes` order, with duplicates removed. Example: `["data:read","games:read","games:read"]` gives `["games:read","data:read"]`.

#### `split_spaces(text) -> std::vector<std::string>`
Splits on single spaces, skipping empty parts. Used for the `scope` query value.

#### `hex_digit(char) -> int`
0-15 for a hex letter (any case), -1 otherwise.

#### `form_value(body, name) -> std::string`
Reads one value from an `application/x-www-form-urlencoded` body (`a=1&b=2`). `+` becomes a space, `%XX` is decoded. Returns `""` when missing. A `%` followed by two hex digits is decoded, even at the very end of the value (`%41` gives `A`); a bad or incomplete escape is copied as is. It is also reused in `calling_client` to decode Basic-auth pieces.

#### `escaped(text) -> std::string`
Percent-encodes everything except letters, digits, `- _ . ~`. Used to build redirect URLs.

#### `base64url(bytes) -> std::string`
Base64 with the URL alphabet (`-` and `_`), no padding. Used for the PKCE challenge.

#### `base64_decoded(text) -> std::string`
Decodes standard Base64 (`+` and `/`), silently skipping any other character (including `=` padding). Used for HTTP Basic credentials.

#### `challenge_of(verifier) -> std::string`
PKCE S256: SHA-256 of the verifier, as base64url. It gets the hash as hex from `auth::sha256_hex`, turns the hex into raw bytes, then `base64url`. Example: the same verifier always gives the same 43 characters.

#### `good_verifier(verifier) -> bool`
RFC 7636 rule: length 43 to 128 and only letters, digits, `- . _ ~`.

#### `good_redirect(uri) -> bool`
Decides if a redirect address may be used. It is asked when a program registers, when a sign in starts (`authorize`), and each time a waiting request is loaded for the consent page or the answer of the user. Rules in order:
1. Not empty, at most `kMaxUriSize`, no `#`.
2. Only letters an address may have: no spaces, control letters or anything outside ASCII, and none of `" \ { } < > ^ |` or a backtick.
3. If there is `://`, the part before the first `/` or `?` must not contain `@` (stops `https://ansekai.dev@evil.example/` tricks where the shown host differs from the real host).
4. `https://` plus something: allowed.
5. Loopback `http://localhost`, `127.0.0.1`, `[::1]` followed by `:` or `/`: allowed (a program on the user's machine).
6. Otherwise a custom app scheme (starts with a letter, letters/digits/`+ - .`), except `http`, `javascript`, `data`, `file`, `vbscript`, `blob`, `about`.
Edge case: `https://` alone is rejected (size must exceed 8).

#### `read_resource(resource) -> std::optional<std::string>`
Normalizes the `resource` value (what the token is for). Trailing slashes are removed. Empty means the default `public_url + "/mcp"`. Only `public_url` or `public_url + "/mcp"` are accepted; anything else gives empty optional (the caller answers `invalid_target` / `invalid_grant`).

#### `open_to_programs(Response) -> Response`
Adds `Access-Control-Allow-Origin: *` and `Cache-Control: no-store`. Used on every answer of token, register, revoke and metadata endpoints, because browser-based programs read them and none uses cookies.

#### `preflight(const Request&) -> Response`
Answer to CORS `OPTIONS` requests: status 204 with allowed methods `GET, POST, OPTIONS`, allowed headers (Content-Type, Authorization, Mcp-Protocol-Version, Mcp-Session-Id) and max age 86400.

#### `oauth_error(status, code, description = "") -> Response`
RFC 6749 JSON error: `{"error": code, "error_description": ...}` wrapped by `open_to_programs`.

#### `back_to(redirect, values) -> std::string`
Builds the address that sends the user back to the program: adds `?` or `&`, then each non-empty name/value (value percent-encoded) and finally `iss=<public_url>` (RFC 9207, tells the program which server answered). Used by `approve` (code + state) and `deny` (error + state).

#### `consent_error(code) -> Response`
302 redirect to `public_url/connect?error=<code>`. Used when `authorize` finds a problem; the error is shown on the consent page, never sent to the program (see Things that bite).

#### `body_value(request, body, name) -> std::string`
Reads a field from the JSON body if it parsed to an object, else from the form body. Lets the token endpoint take both formats.

#### `bearer_token(request) -> std::optional<std::string>`
Takes the `Authorization` header; returns the token only if it starts with `Bearer ` and the token starts with `ansekai_at_`. Otherwise empty. So refresh tokens or other kinds of bearer are ignored.

#### `games_json(database, user_id) -> json`
Array of `{id, name}` of the user's games that are not deleted, ordered by creation. Used for the consent page.

#### `server_metadata(request) -> Response`
`GET /.well-known/oauth-authorization-server` (RFC 8414). Lists issuer, authorization, token, registration and revocation endpoints, scopes, only response type `code`, grant types `authorization_code` and `refresh_token`, only PKCE method `S256`, client auth methods `none`, `client_secret_post`, `client_secret_basic`, `authorization_response_iss_parameter_supported: true` and the docs address.

#### `resource_metadata(request) -> Response`
`GET /.well-known/oauth-protected-resource` and `.../mcp` (RFC 9728). If the path ends with `/mcp` the resource is `public_url/mcp`, else `public_url`. Names this server as the only authorization server, lists scopes, bearer method `header`, resource name "Ansekai".

#### `register_client(request) -> Response`
`POST /oauth/register` (RFC 7591, dynamic client registration). Anyone may call it, no login. Steps:
1. Body must be a JSON object, else `invalid_client_metadata`.
2. `redirect_uris`: array of 1 to 10, each a string passing `good_redirect`, else `invalid_redirect_uri`.
3. Read `client_name` (default "Unnamed app"), `client_uri`, `logo_uri`, `token_endpoint_auth_method` (default `none`). Name must be at most 100; the two URIs must be `https://` and at most 500 (the loop checks the name length twice, once per address, which is harmless).
4. Method must be one of the three known ones.
5. If `grant_types` / `response_types` are given they must be lists of only `authorization_code`/`refresh_token` and `code`.
6. Makes a client id (`ansekai_client_` + random) and, for methods other than `none`, a secret (`ansekai_cs_` + random). Only the secret's SHA-256 is stored.
7. Database: first deletes clients older than 30 days that never got a grant (so abandoned registrations do not pile up), then inserts the new client.
8. Answers 201 with the client id, name, redirects, grant and response types, method, issue time, optional URIs, and (once, never again) the `client_secret` with `client_secret_expires_at: 0`.
Runs in Blocking mode (it uses the database).

#### `authorize(request) -> Response`
`GET /oauth/authorize`. Does not log anyone in; it only checks the request and parks it for the consent page. Steps:
1. Load the client by `client_id`; unknown gives `consent_error("unknown_client")`.
2. If no `redirect_uri` is given and the client has exactly one, use it. The redirect must match a registered one exactly and pass `good_redirect`, else `unknown_redirect`: the rules of today count for a program that registered earlier too.
3. Check `response_type == code` (`unsupported_response_type`), `code_challenge_method == S256`, challenge length exactly 43, state at most 500 chars (`invalid_request`), scopes all known (`invalid_scope`), resource valid (`invalid_target`). No scope given means all scopes are offered; the user picks on the consent page.
4. Database: deletes expired `oauth_requests`, inserts a new one (10 minute life) and gets its id.
5. Redirects to `public_url/connect?request=<id>`.
Why errors stay on the consent page: anyone can register a client, so redirecting errors back would turn this server into an open redirect.

#### `pending(database, id) -> std::optional<Row>`
Loads a not-yet-expired consent request joined to its client. Returns empty if `id` is not a uuid, nothing is found or its redirect address doesn't pass `good_redirect`, because the browser of the user goes there in the end, whatever the answer is. Row columns in order: 0 client_id, 1 client name, 2 client uri, 3 redirect_uri, 4 state, 5 challenge, 6 scopes (JSON text), 7 resource, 8 logo uri.

#### `panel_user(request) -> std::optional<User>`
The signed-in person of the panel. Returns empty if the request has any `Authorization` header: a token must never approve things; only a person decides. Otherwise `auth::request_user`.

#### `request_detail(request) -> Response`
`GET /api/oauth/request?id=...`. For the consent page. 401 if not signed in, 404 `request_not_found` if missing. Returns client name/uri/logo, `redirectHost` (the host part of the redirect address, so the user sees where they go), offered scopes, the user's games, `previous` (scopes and games of an earlier grant of this client, or null) and the user's email and name.

#### `approve(request) -> Response`
`POST /api/oauth/approve` with `{request, scopes, games}`. The user's Allow click. Steps and checks:
- 401 not signed in; 400 `invalid_json`; 404 `request_not_found`.
- `scopes` must be an array; each must be a string that the request offered (user may give less, never more); duplicates are dropped; empty is `invalid_scopes`.
- `games` is either the string `"all"` or a non-empty array of uuids that the user owns and are not deleted; anything else is `invalid_games`. `"all"` leaves the games column empty (NULL), meaning every game.
- In one transaction: hold the account and see that its `access_epoch` is still the one of the session (else 401), upsert `oauth_grants` (one grant per user and client; a new approval replaces scopes and games), insert an `oauth_codes` row (hash of a random code, redirect, challenge, resource, 60 second life), delete the request, delete codes expired more than a day ago and tokens whose refresh ran out. Then commit.
- Answers `{redirect: <program address with code, state, iss>}`; the page then moves the browser there.
Note that the code is only stored as a hash; the clear code only goes in the redirect.

#### `deny(request) -> Response`
`POST /api/oauth/deny`. Signed-in user only. Deletes the request and answers a redirect with `error=access_denied` and the state. 404 if the request is missing.

#### `calling_client(request, body) -> std::optional<std::string>`
Finds who calls the token or revoke endpoint. Reads `client_id` and `client_secret` from the body; if the header is `Basic ...` it decodes `id:secret` from there instead (each part form-decoded). Loads the client's `secret_hash`. Unknown client gives empty. If the client has a secret hash, the secret must be present and match (`same_text`, a constant-time compare, on `sha256_hex(secret)`). A public client (no secret, method `none`) passes with only its id. Returns the client id.

#### `hold_account(database, user_id)`
Locks the row of the account (`FOR NO KEY UPDATE`) until the transaction ends. Everything that makes or ends tokens calls it first: `token`, `revoke`, `forget_app`, and `approve` and `auth::close_access` with a statement of their own. Without it a delete would not see a pair another request is just writing. One order for all, the account and then codes, tokens and grants, so none of them wait for each other.

#### `family_of(token) -> std::string`
A refresh token is `ansekai_rt_`, 32 hex letters of its family and 64 of its secret. Gives the family, empty for an older token without one.

#### `owner_of(database, hash, family, client)`
The account behind a token of a program: by the hash, or by the family when the record of the token is gone.

#### `issue(database, grant, family, resource) -> Response`
Creates a new access + refresh pair: inserts an `oauth_tokens` row (hashes, resource, 1 hour and 30 day expiry, `family`), then sets `last_used_at` on the grant and the client, and returns the token JSON (`access_token`, `token_type: Bearer`, `expires_in`, `refresh_token`, `scope` space separated). The `family` is an id that links every token born from one code; revoking or detecting theft deletes the whole family. It must be called inside the caller's transaction.

#### `token(request) -> Response`
`POST /oauth/token`. First `calling_client` (401 `invalid_client`). Then by `grant_type`:
- `authorization_code`: transaction; hold the account, then select the code row with `FOR UPDATE` (a row lock, so two requests with the same code cannot both win), joined to a grant of this same client. Not found: `invalid_grant`. If the code was already used, delete the whole token family it created, commit, and answer `invalid_grant` (a code used twice is treated as stolen). Otherwise it must not be expired, the `redirect_uri` must equal the stored one, the verifier must be good and its challenge must match (`same_text`), and a `resource` if given must equal the stored one. Then mark used, `issue`, commit.
- `refresh_token`: transaction; hold the account, then lock the token row by refresh hash and client. Not found, but it names a family of this client: a token whose record is gone came back, delete the whole family, commit, `invalid_grant`. Not found at all: `invalid_grant`. If it was already rotated, a copy came back: delete the whole family, commit, `invalid_grant`. If expired or the resource differs: `invalid_grant`. Otherwise mark it rotated, cut its access expiry to now, delete the records of rotated tokens of the family older than one day (one from before tokens named their family stays until it runs out), `issue` a new pair with the same family and resource, commit.
- anything else: `unsupported_grant_type`.
Note: returns without commit on plain failures; the `db::Transaction` destructor rolls back (`ROLLBACK`, or `ROLLBACK TO SAVEPOINT` when nested) if `commit` was not called.

#### `revoke(request) -> Response`
`POST /oauth/revoke` (RFC 7009). Authenticates the client, then deletes the whole token family of the given token (access or refresh) if it belongs to a grant of this client. Always answers `{}` with 200 whether or not the token existed.

#### `apps(request) -> Response`
`GET /api/oauth/apps`. For the account page. Signed-in only. Lists the user's grants joined with clients: client id, name, uri, logo, scopes, games (null = all; otherwise `{id,name}` of games that still exist, one query per game), `createdAt`, `lastUsedAt` (UTC ISO strings; last used may be null), newest first.

#### `forget_app(request) -> Response`
`POST /api/oauth/apps/revoke` with `{client}`. Deletes the user's grant for that client (the cascade removes its codes and tokens, because of the foreign keys with `ON DELETE CASCADE` seen in the migration). 404 `app_not_found` if nothing deleted.

#### `ansekai::oauth::bearer_access(request)`
Returns empty on a node (grants live on the main). Takes the bearer token, looks up its hash in `oauth_tokens` joined to the grant where the access has not expired. Loads the user with `auth::find_user`; empty if gone or `hold == "banned"`. Forces `user->is_admin = false` (a program never acts as admin). Updates the grant's `last_used_at` at most once a minute (the select computes whether more than a minute passed). Fills `Access` (games only if the column is not NULL). Caller: mcp.cpp, and `oauth_user`.

#### `ansekai::oauth::reaches_game(access, game)`
True if `access.games` is not set (all games) or contains the id.

#### `ansekai::oauth::token_routes()`
Copies `kRoutes` into a vector of `TokenRoute`. Caller: the MCP tool list.

#### `ansekai::oauth::route_scope(method, path)`
Linear search in `kRoutes` for an exact method and path; returns the scope or empty. Caller: `mcp.cpp` `call`, which checks the scope first so an assistant learns what to ask the user for.

#### `ansekai::oauth::oauth_user(request)`
The gate used for every panel request that comes without a cookie. Steps: route must be in `kRoutes` (exact method and path) and a bearer token must be present; `bearer_access` must succeed; the access must hold the route's scope. If the grant is limited to some games: `/api/games` is refused (a limited grant never lists or creates games) and the game id from `network::homes::request_game(request)` must be a uuid the access reaches. Returns the owner `User` (non-admin).

#### `ansekai::oauth::issuer()`
Returns `public_url`. Caller: mcp.cpp to build the `WWW-Authenticate` challenge.

#### `ansekai::oauth::end_all(database, user_id)`
Deletes `oauth_codes` and `oauth_tokens` of all grants of the user, the grants stay. The caller holds the row of the account (`auth::close_access` raises `access_epoch` first), so a pair that is being made meanwhile is either there already and ends too, or finds its code or refresh token gone.

#### `ansekai::oauth::add_routes(router, config)`
Sets `public_url` from `config.public_url` (trailing slashes removed), then registers:
- OPTIONS (preflight) for the three `.well-known` paths and for `/oauth/register`, `/oauth/token`, `/oauth/revoke`.
- GET `/.well-known/oauth-authorization-server`, `/.well-known/oauth-protected-resource`, `/.well-known/oauth-protected-resource/mcp`.
- POST `/oauth/register`, GET `/oauth/authorize`, POST `/oauth/token`, POST `/oauth/revoke`, all `RouteMode::Blocking` (the handler may block on the database).
- Panel routes (Blocking): GET `/api/oauth/request`, POST `/api/oauth/approve`, POST `/api/oauth/deny`, GET `/api/oauth/apps`, POST `/api/oauth/apps/revoke`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kAccessSeconds` | 3600 | access token life |
| `kRefreshDays` | 30 | refresh token life |
| `kCodeSeconds` | 60 | authorization code life |
| `kRequestMinutes` | 10 | waiting consent request life |
| `kMaxRedirects` | 10 | redirect URIs per client |
| `kMaxNameSize` | 100 | client name length |
| `kMaxUriSize` | 500 | redirect / client / logo address length |
| `kMaxStateSize` | 500 | `state` length |
| `kSecretBytes` | 32 | bytes given to `random_token` (64 hex characters) for secrets, codes, tokens |
| prefixes | `ansekai_at_`, `ansekai_rt_`, `ansekai_client_`, `ansekai_cs_` | access, refresh, client id, client secret |
| unused-client cleanup | 30 days | clients with no grant are deleted at registration time |
| old code cleanup | 1 day after expiry | done in `approve` |
| rotated token cleanup | 1 day | done in refresh; a token that names no family stays until it runs out |
| `last_used_at` update | once per minute | in `bearer_access` |
| PKCE challenge size | 43 chars exactly | S256 of a verifier; verifier 43-128 chars |
| `kScopes` | 12 scopes | see above |
| `kRoutes` | 70 routes | the token allow-list |
| `public_url` | from `config.public_url` | issuer and base of all addresses |

## Things that bite

- **`kRoutes` size is fixed in the type** (`std::array<Route, 70>`). Add or remove a route and you must change the number too.
- **Allow-list, not deny-list.** A panel route not in `kRoutes` can never be reached by a token. That is the safety design: game delete, secrets, account and admin are left out on purpose.
- **Exact match.** `oauth_user` and `route_scope` compare method and path exactly; a route with a path parameter would not match.
- **Limited-game grants** cannot call `/api/games` at all, and every other route needs a game id the request carries (`homes::request_game`). A route that does not carry a game id is refused for them.
- **Never an admin.** `bearer_access` sets `is_admin = false`. Do not remove it.
- **Panel actions refuse any `Authorization` header** (`panel_user`). Approving, denying and listing apps must be done by a cookie session, never by a token.
- **Errors from `authorize` do not go back to the program.** This prevents an open redirect. Only token endpoint errors use `oauth_error`.
- **Codes are single use and stolen-code detection** deletes the token family; the commit before returning the error matters, or the delete would roll back.
- **Refresh rotation:** reuse of an old refresh token kills the whole family. A client that retries a refresh after a network failure may therefore lose its session.
- **Arrays travel as JSON.** Read one with `to_jsonb(...)::text` and `list_of`, write one with `ANSEKAI_LIST` and `list_text`; never build the text of a Postgres array by hand.
- **Nodes** answer no OAuth token: `bearer_access` returns empty when `role == "node"`.
- **A new way to change a password or an e-mail** must call `auth::close_access`, which calls `end_all`.
- **Anything new that makes or ends tokens** must call `hold_account` first and read after it.
- **`logs:read`** is offered in the scope list but no route uses it yet.
- **Migrations are append-only:** never edit `095_oauth.sql`; add a new numbered file (like `097_oauth_logos.sql` did).
- Rows are read by column position (`(*row)[3]`), so changing a SELECT column order breaks the code that reads it.

## How to change it

1. **Let tokens reach a new panel route.** Add a `{"METHOD", "/api/...", "scope"}` line to `kRoutes` in `oauth.cpp` and raise the array size. Pick the lowest scope that fits. If the route works on one game it must carry a game id the way `homes::request_game` reads it. MCP picks the route up through `token_routes()`. Nothing else is needed for `oauth_user`.
2. **Add a new scope.** Append it to `kScopes` (and raise its array size 12), use it in `kRoutes`, and update the consent page text in the site frontend (the consent page explains every scope; its file is outside this module, unclear where). Old grants will not have the scope until the user approves again.
3. **Change token lifetimes.** Edit `kAccessSeconds`, `kRefreshDays`, `kCodeSeconds` or `kRequestMinutes`. They are used in SQL through `std::to_string`, so no schema change is needed.
4. **Allow another redirect style or resource.** Edit `good_redirect` (for addresses) or `read_resource` (for the token audience). Keep the check of letters, the `@` host check and the blocked scheme list.
5. **Add a column to a table.** Write a new migration with the next number in `Ansekai/backend/migrations`, then change the SELECT/INSERT in the right handler, remembering the column position order.
