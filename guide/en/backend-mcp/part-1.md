# backend-mcp — part 1: the MCP server at /mcp

## What this part is

Ansekai is a backend for multiplayer games (accounts, saves, realtime data, rooms, files). This module adds a small server inside the Ansekai backend that speaks MCP, the Model Context Protocol. MCP is the way an AI assistant (Claude Code, Cursor and similar) talks to outside tools. The assistant sends a JSON-RPC message ("JSON-RPC" = a JSON object with `jsonrpc`, `id`, `method`, `params`) and gets a JSON answer back.

The server lives at one URL: `/mcp`. It is "Streamable HTTP without streams": each call is one HTTP POST with one request and one answer. No long-lived stream, no session. A second server at `/mcp/docs` holds the public docs for everybody, without a token and with only two tools.

The key idea: a tool is not new logic. Nearly every tool just calls a route of the panel API (the HTTP API the Ansekai web panel uses, `/api/game/...`) inside the same process, using the same OAuth token. So the assistant can never do more than the scopes and the games that the user allowed when they connected it. Scopes are named permissions such as `games:read` or `code:write`. Kumi = the server-side scripting of Ansekai: Luau plugins, loops and room templates (a plugin is server code that answers client calls, a loop runs every tick, a room template describes a game room).

Two files: `mcp.hpp` (one function, `add_routes`) and `mcp.cpp` (everything else). Only `backend/src/main.cpp` uses it, with `ansekai::mcp::add_routes(server.router());`.

## How it works from start to finish

```
Assistant --POST /mcp (Bearer token, JSON-RPC)--> handle()
   handle(): bearer_access(token)  -- none? -> 401 + WWW-Authenticate (unauthorized)
             parse JSON           -- bad?  -> 400 -32700 / -32600
             no "id"              -> 202 (notification)
             method:
               initialize  -> protocol version, capabilities, instructions
               ping        -> {}
               tools/list  -> only the tools whose scope the token has
               tools/call  -> find tool, check scope, tool->run(...)
                                  |
                                  v
                       call(): route_scope + scope check,
                       build an inner Request, router->handle(inner)
                       (the normal panel route, same Authorization header)
                                  |
                                  v
                       Response -> clipped to 60 KB -> {content:[text], isError}
```

`POST /mcp/docs` goes to `handle_docs()` instead: no token, a limit for each address, a small body, then the same protocol over the two tools of the docs.

Example: the assistant calls `list_code` with `{"gameId":"abc","kind":"plugin"}`. The tool picks the `plugin` row of `kKinds`, and calls `GET /api/game/plugins?id=abc` through the router with the same token. The panel route checks the token again. The text it returns goes back to the assistant.

Errors from tools are not HTTP errors. They come back as a normal 200 answer with `"isError": true` and a text message, so the assistant can read it and react. Protocol errors (unknown tool, unknown method) are JSON-RPC errors, also with HTTP 200.

## Files

### `backend/include/ansekai/mcp/mcp.hpp` — the public header

It includes only `ansekai/http/router.hpp` and declares one function in namespace `ansekai::mcp`.

#### `void add_routes(http::Router &router)`
Registers the four routes of `/mcp` and the four of `/mcp/docs`. It also stores a pointer to the router, because tools later call panel routes through it. Called once from `main.cpp` at startup. The router must outlive the program's request handling (the pointer is kept forever).

### `backend/src/mcp/mcp.cpp` — the whole server

Uses `ansekai::db` (database), `ansekai::limits`, `ansekai::logs`, `ansekai::oauth`, `ansekai::site` (the settings and the search over the docs) and nlohmann `json` (aliased `json`). Everything except `add_routes` lives in an anonymous namespace (private to the file).

#### Top-level constants (outside the anonymous namespace)

- `kMaxResultSize` = 60 * 1024 bytes. Longest answer text sent to the assistant. More only fills its context.
- `kMaxQuerySize` = 500 bytes. Longest `search_docs` query, a question of a few sentences.
- `kMaxSections` = 8. Most sections in an answer of `search_docs`.
- `kMaxDocsBody` = 16 * 1024 bytes. Largest body at `/mcp/docs`.
- `kDocsCalls` = 60 calls in 60 seconds from one address (`Scope::SameIp`, no block time) at `/mcp/docs`.
- `kProtocols` = `"2025-11-25"`, `"2025-06-18"`, `"2025-03-26"`, `"2024-11-05"`. MCP versions the server accepts. The first is the newest and is the fallback.
- `kInstructions` = a text sent in `initialize`. It tells the assistant: start with `list_games`, read docs with `search_docs`/`read_doc` before client code, server code is Kumi, use `save_code`, `test_code`, and `publish_code` only when the user wants it live, and tools that change a live game ask the user first.
- `kDocsInstructions` = the same for `/mcp/docs`: what Ansekai is, that nothing here reaches a game or an account, search first, name the address of the page that was used, and say so when the docs don't have the answer.

#### `const Router *router`
Pointer set by `add_routes`. Used only by `call`. Null before `add_routes` (not reachable then, since the routes do not exist yet).

#### `struct Result { std::string text; bool error }`
What a tool returns: the text and whether it is an error. Becomes the MCP `content` and `isError`.

#### `struct Tool`
One tool. Fields: `name`, `title`, `description` (all `string_view` to literals), `scope` (empty means any token), `read_only` and `destructive` (hints for the assistant, shown as MCP annotations), `schema` (JSON Schema of the arguments), and `run` (a function taking the original `Request`, the `Access` and the arguments JSON, returning a `Result`).

#### `struct Kind` and `kKinds`
Describes the three kinds of server code and their API routes: `name`, `list` (list route), `detail` (read route), `id` (name of the id field), `base` (prefix of POST routes; `/create`, `/save`, `/test`, `/publish`, `/delete` are appended).

| name | list | detail | id field | base |
|---|---|---|---|---|
| plugin | /api/game/plugins | /api/game/plugin | pluginId | /api/game/plugins |
| loop | /api/game/loops | /api/game/loop | loopId | /api/game/loops |
| room | /api/game/rooms | /api/game/room-template | templateId | /api/game/rooms/templates |

#### `std::string text_arg(const json &args, const char *name)`
Reads a string argument. Returns the empty string if missing or not a string. So "missing" and "wrong type" look the same to the tools. Used by almost every tool.

#### `std::string escaped(std::string_view text)`
Percent-encodes text for a query string. Keeps letters, digits, `-`, `_`, `.`, `~`; every other byte becomes `%XX` (uppercase hex). Needed because the query is put together by hand. Example: `"a b"` becomes `a%20b`.

#### `Result clipped(std::string text, bool error = false)`
Cuts text longer than `kMaxResultSize` and appends `"\n... (cut, the answer was longer)"`, so the assistant knows it was cut. The cut falls after a whole letter (`core::start_of`), it may still split JSON. Used for nearly every return.

#### `std::string written(const json &value, int indent = 2)`
An answer as JSON text. A letter that is no UTF-8 becomes a replacement mark, it doesn't end the answer. The tools and `answer` write with it.

#### `Result call(const Request &original, std::string_view method, std::string path, std::string query = "", const json &body = nullptr)`
The heart of the module. Calls a panel route in process.

1. Asks `oauth::route_scope(method, path)` which scope the route needs. No scope (the route is not one tokens may use) gives `"Not allowed: ... is not a route an assistant can use."`. Then `oauth::bearer_access(original)` must contain that scope, else `"Not allowed: this needs the X scope..."` so the assistant can tell the user what to allow.
2. Builds an inner `Request`: method, path, query, body (the JSON dumped, empty if null), headers `Authorization` (copied from the original) and `Content-Type: application/json`, and copies `peer` and `secure`.
3. Runs `router->handle(inner)`.
4. 401 or 403 becomes a "Not allowed ... connect again" error. Other status 400 and up becomes `"Error <status>: <body>"` with `error = true`. Else the body is the result.

Side effects: whatever the panel route does (database writes, etc.). It blocks the calling thread (the `/mcp` POST route is registered `RouteMode::Blocking`). Edge: the route's own checks still run, so a game outside the token's games answers 403/404-like errors.

#### `const Kind *kind_of(const json &args)`
Finds the `Kind` named by the `kind` argument. Returns a pointer into `kKinds`, or null when unknown or missing.

#### `Result missing(std::string_view what)`
Returns an error Result `"Missing or wrong argument: <what>"`. Used by all tools for validation.

#### `bool owns(const Access &access, const std::string &game)`
True when the text is an id as the database writes it (`db::id(game) == game`, the rest of the tool goes on with the text), the token reaches the game (`oauth::reaches_game`) and the game row exists with `owner_id` equal to the token's user and `deleted_at IS NULL`. It runs SQL on the thread's database connection (`db::thread_connection()`), parameters passed as `$1`, `$2`. Used by `read_logs`, which reads the database itself instead of calling a route.

#### `json object_schema(json properties, std::vector<std::string> required)`
Builds a JSON Schema object: `type: object`, the properties, `required`, and `additionalProperties: false`.

#### `kGameId`, `kKind`, `kCodeId`
Reusable schema pieces: the game id string (from `list_games`), the kind enum `plugin|loop|room`, and the code id string (from `list_code`).

#### `kSettings`
Schema of the optional `settings` object of `create_code` and `save_code`: integers `tickRate`, `maxPlayers`, `emptyClose`, `lifetime`, `matchSize`, `matchWait`, and boolean `playersOpen`. The description says: room template tickRate is 1, 2, 4, 8, 16, 32, 64 or 128; loop tickRate is 1 to 60 and only at creation; `emptyClose`, `lifetime` and `matchWait` are in seconds; `playersOpen` lets clients open rooms with `rooms.create`. This file does not check values; "the routes check every value".

#### `json with_settings(const json &args, json body)`
If `args.settings` is an object, copies each key into `body` (overwriting same keys). Returns the body. So settings are sent flat in the POST body.

#### `std::string address_of(slug, anchor)` and `json with_address(value, slug, anchor)`
The public address of a page: `docs_url` of the settings without its last `/`, then `/slug` and `#anchor`. Empty when the admin gave no address of the docs. `with_address` adds it to an answer as `url`, or leaves it out.

#### `std::vector<Tool> make_docs_tools()`
The two tools of the docs. `/mcp/docs` has only these, `make_tools()` starts with them. Neither has a scope, neither calls a route or looks at the `Access` it gets. Both read `site::docs::current()`, the index of the published pages (see [backend-site](../backend-site/part-1.md#srcsitedocs_searchcpp--the-search-over-the-docs)).

- **`search_docs`** (no scope, read-only). Argument `query`, a question or words (1 to 500 bytes, else `missing`). Answers `{"results": [...]}` with up to 8 sections, the best first: `slug`, `title` and `section` of the page, the `heading` (empty for the start of a page), its `url` and a `piece` of at most 600 bytes around the best place. If nothing matched: `results: []`, a note, and `all` (slug, title, section of every page) so the assistant can choose.
- **`read_doc`** (no scope, read-only). Argument `slug`, optional `heading` of at most 500 bytes. Answers `{"doc": {slug, title, section, url, body}}` with the Markdown of the page, or with `heading` only that section and what stands below it (`site::docs::below`). The heading may be written in any case, or be its anchor. A page that isn't there is an error; for a heading that isn't there the error lists the ones the page has.

#### `std::vector<Tool> make_tools()`
Builds the list of tools of `/mcp` once: the two of the docs, then these, in source order:

- **`list_games`** (`games:read`). SQL: games owned by the token's user, not deleted, ordered by `created_at`; keeps only games `reaches_game` allows. Returns `{"games":[{id,name,created (YYYY-MM-DD UTC)}]}`.
- **`get_game`** (`games:read`). `gameId`. `GET /api/game?id=`. Settings of a game: modules, auth, SDK keys, limits.
- **`create_game`** (`games:write`, not read-only). `name` required, `region` optional. `POST /api/games`. The description says it only works when the user allowed every game.
- **`list_code`** (`code:read`). `gameId`, `kind`. `GET` of the kind's `list` route. Live and saved versions plus newest log lines.
- **`read_code`** (`code:read`). `gameId`, `kind`, `id`, optional `withGraph`. `GET` of the kind's `detail` route with `id=<game>&<idField>=<id>`. Unless `withGraph` is true (or the result is an error, or not a JSON object), every object value in the answer with a non-null `graph` key has that graph replaced by the text "left out, read_code with withGraph true returns it". The graph is the Kumi visual graph drawn in the panel; it is big.
- **`create_code`** (`code:write`). `gameId`, `kind`, `name` required; `source`, `settings` optional. `POST <base>/create` with `gameId`, `name`, `source` plus settings. Saved, not live.
- **`save_code`** (`code:write`). `gameId`, `kind`, `id`, `source` required (empty source still passes the check, only gameId, kind, id are checked). `POST <base>/save` with the kind's id field, `source`, settings. Not live until `publish_code`.
- **`test_code`** (`code:write`). Kind only `plugin` or `loop` (room gives the missing error). Sends `POST <base>/test` with the id, `source`; for a plugin also `name` (= `handler`), `kind` (= `handlerKind`, "rpc by default" per the schema text; the tool sends an empty string when not given and leaves the default to the route), `playerId`, and `params` if an object. A loop runs `start` and one tick. Runs code without making it live.
- **`publish_code`** (`code:publish`, destructive). `POST <base>/publish`. Puts the saved version live for every player.
- **`delete_code`** (`code:delete`, destructive). `POST <base>/delete`. Removes the code with every version; cannot be undone.
- **`set_sign_in_methods`** (`games:write`). `gameId`, optional booleans `emailPassword` and `guest`. For each present boolean, one call to `POST /api/game/auth-method` with method `email_password` or `guest` and `enabled`. Stops at the first error. Returns text like `emailPassword is on. guest is off. `; if neither given, `missing`.
- **`list_api_routes`** (no scope). Loops `oauth::token_routes()` and returns method, path, scope and `allowed` (does the token have that scope). Adds a note: GET takes the game as `id` in the query, POST as `gameId` in the body.
- **`read_logs`** (`logs:read`). `gameId`, `kind`. Needs `owns(...)` or answers "Not allowed: this assistant doesn't reach that game.". Returns `{"lines": logs::recent(connection, kind name, game)}`. Reads the database directly, not through a route.
- **`list_players`** (`players:read`). `gameId`, optional `search` and integer `page` (min 1). `GET /api/game/players?id=&search=&page=`. The tool description says "newest first, 50 a page" (the route decides this, the tool does not check it). Note: the query string is built before the empty `gameId` check, harmless because the check comes before the call.
- **`read_data`** (`data:read`). `gameId`, optional `playerId`. `GET /api/game/data`.
- **`read_content`** (`data:read`). `gameId`. `GET /api/game/content`. Texts in every language and remote config (draft, languages, default language, versions, live version).
- **`save_content`** (`data:write`). `gameId`, and any of `texts`, `config`, `languages`, `defaultLanguage`, copied as they are into the body of `POST /api/game/content/save`. Changes the draft only. Value rules are in the tool description; the route checks them.
- **`publish_content`** (`data:write`, destructive). `gameId`; if `version` is an integer, `POST /api/game/content/rollback` with that version, else `POST /api/game/content/publish`.
- **`get_metrics`** (`metrics:read`). `gameId`, `range` one of `1h`, `24h`, `7d`, `30d`, `90d` (default `24h` when empty; the enum is only in the schema, the route validates). `GET /api/game/metrics`.
- **`call_api`** (no scope here, destructive, not read-only). `method` GET or POST, `path`, optional `query` (object) and `body` (object). The path must be `/api/games`, `/api/game` or start with `/api/game/`, else `missing`. Query values that are not strings are dumped as JSON text. Body is sent only for POST. Real permission is checked in `call` (route scope and token scopes). It is the escape hatch for routes without a dedicated tool.

#### `const std::vector<Tool> &tools()`
Returns a function-local static, built once by `make_tools()` on first use (thread-safe in C++). Same list for everyone.

#### `const std::vector<Tool> &docs_tools()`
The same for `make_docs_tools()`. It is a list of its own and not `tools()` with a filter, so a tool that is added to `make_tools()` never gets to `/mcp/docs` by itself.

#### `bool allowed(const Tool &tool, const Access &access)`
True when the tool has no scope or the token's `scopes` include it. Used in `tools/list` and `tools/call`.

#### `Response answer(int status, const json &body)`
Builds an HTTP response with the JSON body, `Access-Control-Allow-Origin: *` and `Cache-Control: no-store`.

#### `bool known_id(const json &id)`
What JSON-RPC names an id: a text, a number or null. It comes back in the answer as it is, so anything else is an invalid request (HTTP 400, `-32600`, with a null `id`).

#### `json rpc_error(const json &id, int code, std::string_view message)`
JSON-RPC error object. Codes used: -32700 parse error, -32600 invalid request, -32602 unknown tool, -32601 method not found.

#### `json rpc_result(const json &id, json result)`
JSON-RPC success object.

#### `Response unauthorized(const Request &request)`
401 with `WWW-Authenticate: Bearer resource_metadata="<issuer>/.well-known/oauth-protected-resource/mcp"` (RFC 9728: this is how an assistant finds the authorization server and asks the user to sign in). If an `Authorization` header was sent, adds `, error="invalid_token"`. Also exposes that header via CORS. Body `{"error":"unauthorized"}`.

#### `json tool_json(const Tool &tool)`
The MCP description of a tool: name, title, description, `inputSchema`, and `annotations` (title, `readOnlyHint`, `destructiveHint`, `openWorldHint` always false).

#### `struct Desk`
What one of the two addresses is: `info` (the `serverInfo` of its answer), `instructions` and a reference to its list of `tools`.

#### `Response reply(const Request &request, const Desk &desk, const Access &access)`
Answers one message for a desk. Both handlers end here. Details:
- `initialize`: answers with the asked `protocolVersion` if it is in `kProtocols`, else the newest. Capabilities: tools with `listChanged: false`. Plus `serverInfo` and the instructions of the desk.
- `ping`: empty result.
- `tools/list`: only allowed tools.
- `tools/call`: `name` and `arguments` (non-object arguments become `{}`). Unknown or not allowed tool: JSON-RPC error -32602 "Unknown tool: name" (a tool without the scope looks unknown on purpose).
- anything else: -32601.
- Messages without `id` (notifications) get `202` with an empty body, even for an unknown method. Batches (JSON arrays) are rejected as invalid request (the message must be an object), and so is an `id` that is a list or an object.

#### `Response handle(const Request &request)`
The request handler of `POST /mcp`; described in the flow above. Takes the `Access` of the token or answers `unauthorized`, then `reply` with `tools()`. `serverInfo`: name `ansekai`, title `Ansekai`, version from the macro `ANSEKAI_VERSION` (defined by the build). Auth runs before parsing, so a bad token never sees parse errors.

#### `Response handle_docs(const Request &request)`
The request handler of `POST /mcp/docs`. The gate of the site ran before it like before every route: a private site, a node and a server that isn't set up answer 404 here as they do at `GET /api/docs`.
1. Counts the call for its address (`kDocsCalls`, an IPv6 address counts as its /64). Above the limit: 429 with `{"error":"rate_limited","retryAfter":seconds}` and the header `Retry-After`. The panel on this machine (`site::is_local`) isn't counted.
2. Refuses a body over `kMaxDocsBody` with 413 `body_too_large`.
3. `reply` with `docs_tools()` and an empty `Access{}`. The `Authorization` header is never read, so a token opens nothing more and a wrong one closes nothing. `serverInfo` is `ansekai-docs`, `Ansekai Docs`, version `1`: which build runs is told only to an account.

#### `Response preflight(const Request &)`
CORS preflight for `OPTIONS /mcp` and `OPTIONS /mcp/docs`: 204 with allowed methods `POST, OPTIONS`, allowed headers `Content-Type, Authorization, Mcp-Protocol-Version, Mcp-Session-Id`, exposed `WWW-Authenticate`, max age 86400. Allows any origin (`*`); this is safe because access depends on the bearer token, not cookies, and the docs are public.

#### `Response no_stream(const Request &)`
For `GET` and `DELETE` of both addresses: 405 `method_not_allowed` with `Allow: POST, OPTIONS`. There is no stream or session to open or close.

#### `void ansekai::mcp::add_routes(Router &routes)` (definition)
Sets `router = &routes` and registers `POST /mcp` (`RouteMode::Blocking`, because tools do database work and call other routes) and `POST /mcp/docs` (`Blocking` too, the index asks the database whether a page changed), then `OPTIONS`, `GET` and `DELETE` for both.

## Settings, constants and limits

| name | value | meaning |
|---|---|---|
| `kMaxResultSize` | 61440 bytes | answer text cap, then cut with a note |
| `kMaxQuerySize` | 500 bytes | longest docs search query, and the longest heading of `read_doc` |
| `kMaxSections` | 8 | most sections in an answer of `search_docs` |
| `kMaxDocsBody` | 16384 bytes | largest body at `/mcp/docs` |
| `kDocsCalls` | 60 in 60 s, by address | limit of `/mcp/docs` |
| `kProtocols` | 2025-11-25, 2025-06-18, 2025-03-26, 2024-11-05 | accepted MCP versions, first is the default |
| CORS max age | 86400 s | preflight cache |
| default metrics range | `24h` | `get_metrics` |
| JSON-RPC codes | -32700, -32600, -32601, -32602 | parse, invalid request, method not found, unknown tool |
| `ANSEKAI_VERSION` | build macro | reported in `serverInfo.version` |

Scopes used by tools: `games:read`, `games:write`, `code:read`, `code:write`, `code:publish`, `code:delete`, `logs:read`, `players:read`, `data:read`, `data:write`, `metrics:read`. `search_docs`, `read_doc`, `list_api_routes` and `call_api` have no tool scope.

## Things that bite

- Security lives in the panel routes and in `oauth::route_scope`, not in the tools. The tools that read the database directly (`list_games`, `read_logs`) must check access themselves (`reaches_game`, `owns`). A new direct-database tool must do the same.
- Everything in `make_docs_tools()` is open to anybody on the internet. A tool there must not use `call`, `Access` or anything of an account.
- `call` only forwards the `Authorization` header. If the panel route needs other headers or cookies, it will not see them.
- `call_api` has no scope of its own, so it shows to every token. Safety comes from `call`'s route scope check. Never skip that check.
- A tool without the scope is hidden in `tools/list` and answers "Unknown tool" in `tools/call`. The `call` check gives the more helpful "needs the X scope" message only for tools that are visible.
- `escaped` must be used on every value put into a query string by hand.
- `clipped` can cut JSON in the middle; the assistant gets the "(cut ...)" note but not valid JSON.
- `kKinds` `base` for rooms is `/api/game/rooms/templates`, different from `list` (`/api/game/rooms`). Mixing them breaks room tools.
- The route handler is `Blocking`: a slow panel route blocks that worker thread.
- `router` is a raw global pointer; `add_routes` must be called before any request, and only once with a router that stays alive.
- The `readOnlyHint` and `destructiveHint` flags are only hints; they do not enforce anything.
- `list_players` and `read_data` build the query before checking `gameId`; fine now, but keep the check before the call.

## How to change it

1. **Add a new tool that wraps a panel route.** First make sure the route is a token route in `oauth` (`route_scope` and `token_routes`, in the oauth module) with the right scope. Then in `make_tools()` in `backend/src/mcp/mcp.cpp` add a `tools.push_back({name, title, description, scope, read_only, destructive, object_schema(...), lambda})`. In the lambda read arguments with `text_arg`, validate with `missing(...)`, and return `call(request, "GET" or "POST", path, query, body)`. Escape query values with `escaped`.
2. **Add a new tool that reads the database itself.** Same as above, but take the `Access` parameter, check `owns(access, game)` (or `reaches_game`), use `ansekai::db::thread_connection().query(...)` with `$1` parameters, and return `clipped(written(json...))`.
3. **Add a new kind of server code.** Add a row to `kKinds` (and change `std::array<Kind, 3>` to 4), add the name to the `enum` in `kKind`, and make sure the matching panel routes exist (`list`, `detail`, `base/create|save|test|publish|delete`). `test_code` has its own check that rejects `room` and its own `plugin` branch, so look at it too.
4. **Support a new MCP protocol version.** Add the string to the front of `kProtocols` (first is the fallback). Check that the answers still fit that version.
5. **Change the answer size.** Change `kMaxResultSize`. Remember `search_docs` and `read_code` already use `clipped`.
6. **Change how the docs are searched.** That is `backend/src/site/docs_search.cpp`, both addresses use it.
