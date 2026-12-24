# ARCHITECTURE: backend/src/mcp

Detailed explanation of each symbol: [guide/en/backend-mcp/part-1.md](../../../guide/en/backend-mcp/part-1.md). Module index: [guide/en/backend-mcp/README.md](../../../guide/en/backend-mcp/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Short words first. **Ansekai** is the game backend (the server program `ansekai`). **Tsunagi** is its io_uring network engine. **Kura** is the object store. **Kumi** is the server scripting (Luau plugins, loops, room templates). A **plugin** answers client calls, a **loop** runs every tick, a **room** is a live match made from a template. **main** is the main server, a **node** is an extra server of a game's region. **MCP** is the Model Context Protocol that AI assistants speak. The **panel** is the web admin of a game owner, and the **panel API** is its HTTP API under `/api/...`. A **scope** is a named permission of an OAuth token, like `code:write`.

## 1. The parts and how they talk

One source file, no class, no thread of its own.

```
backend/include/ansekai/mcp/mcp.hpp   add_routes(Router&)           (public)
backend/src/mcp/mcp.cpp
  constants      kMaxResultSize 60 KB, kMaxQuerySize 200, kProtocols, kInstructions
  global         router (const Router*)                              (set once)
  types          Result, Tool, Kind + kKinds[plugin, loop, room]
  helpers        text_arg, escaped, clipped, kind_of, missing, owns,
                 object_schema, with_settings, kGameId/kKind/kCodeId/kSettings
  call()         in-process call of a panel route
  make_tools()   22 Tool entries  --> tools() (static, built once)
  protocol       handle, unauthorized, answer, rpc_error, rpc_result,
                 tool_json, allowed, preflight, no_stream
```

Who talks to it: an AI assistant over HTTP (through Caddy or the Next.js rewrite to the backend). `backend/src/main.cpp` calls `ansekai::mcp::add_routes(server.router())`.

What it talks to:

- `ansekai::oauth`: `bearer_access` (token to `Access`), `route_scope` (which scope a route needs), `reaches_game`, `token_routes`, `issuer`.
- `ansekai::http::Router`: `handle(inner)` runs a panel route without the network.
- `ansekai::db`: `thread_connection().query(...)` for `search_docs`, `list_games`, `owns`.
- `ansekai::logs::recent` for `read_logs`.
- Build macro `ANSEKAI_VERSION` for `serverInfo.version`.

## 2. Main data flows

### A request

```
Assistant
  | POST /mcp  Authorization: Bearer T   {"jsonrpc":"2.0","id":1,"method":...}
  v
handle()
  bearer_access(T) --none--> 401 + WWW-Authenticate (unauthorized)
  parse JSON ------bad----> 400 {-32700}
  not object / no method --> 400 {-32600}
  no "id" ----------------> 202 empty (notification)
  switch method
    initialize  -> version in kProtocols? else newest; capabilities; instructions
    ping        -> {}
    tools/list  -> tools() filtered by allowed(tool, access)
    tools/call  -> find tool; missing or not allowed -> -32602 "Unknown tool"
                   tool->run(request, access, args) -> Result
                   -> {content:[{type:text,text}], isError}
    other       -> -32601
```

### A tool that wraps a panel route (example `save_code`)

```
run(): kind_of, text_arg checks  --bad--> missing(...) (isError)
  call(request, "POST", kind->base + "/save", "", with_settings(args, body))
     path not under /api/docs:
        route_scope(method, path) --none--> "Not allowed: ... not a route an assistant can use"
        bearer_access(request).scopes lacks it --> "Not allowed: this needs the X scope"
     build inner Request (Authorization + Content-Type only, peer, secure copied)
     router->handle(inner)    <-- the panel route checks the token and the game AGAIN
     401/403 -> "Not allowed ..." (isError)
     >= 400  -> "Error <status>: <body>" (isError)
     else    -> clipped(body)
```

### A tool that reads the database itself (`search_docs`, `list_games`, `read_logs`)

```
run(): validate args
  list_games / read_logs: oauth::reaches_game + owner_id check (SQL)
  search_docs: SELECT all published docs, score in memory (+5 title, +2 body per word)
  clipped(json.dump(2))
```

## 3. State and where it lives

- Memory: the global `router` pointer (set once in `add_routes`), and the function-local static list in `tools()`. Both are read-only after start.
- No session. `initialize` does not create one, `Mcp-Session-Id` is only allowed in CORS headers, never issued.
- Database (read only by this module): `docs` (published pages), `games` (owner, deleted flag, created time), and game logs through `logs::recent`. Tokens and grants live in the oauth module's tables.
- Files: none. Everything that changes (code, content, games) is changed by the panel routes the tools call.

## 4. Threads and locks

- `POST /mcp` is registered with `RouteMode::Blocking`, so it runs on the thread pool, not on the network thread. A slow panel route blocks that worker.
- The module has no mutex. `tools()` uses a function-local static, which C++ initializes once and thread-safely. `Tool` objects are only read afterwards.
- `db::thread_connection()` gives each worker thread its own connection, so no sharing.
- `OPTIONS`, `GET` and `DELETE` routes use the default mode and do no work.
- The inner `router->handle(inner)` runs on the same thread inside the same call (no new thread, no hop). (unclear: whether a panel route that itself needs the thread pool could starve it when many `/mcp` calls run at once; the code here does not guard against it.)

## 5. How it fails and recovers

| Failure | Result |
|---|---|
| No token, bad token, expired token | HTTP 401 with `WWW-Authenticate: Bearer resource_metadata=...` and `error="invalid_token"` if a header was sent |
| Body is not JSON | HTTP 400, JSON-RPC `-32700` |
| JSON is not a request object (an array batch too), or its `id` is a list or an object | HTTP 400, `-32600` |
| Notification (no `id`) | HTTP 202, empty body, even for an unknown method |
| Unknown or hidden tool | HTTP 200, `-32602` |
| Unknown method | HTTP 200, `-32601` |
| Bad tool argument | HTTP 200, `isError: true`, "Missing or wrong argument: ..." |
| Scope missing in `call` | `isError` with the scope name, so the assistant can tell the user |
| Panel route answers 401/403 | `isError`, "Not allowed ... connect again" |
| Panel route answers 400 or more | `isError`, `Error <status>: <body>` |
| Answer longer than 60 KB | cut at 60 KB bytes plus a note (may break JSON or a UTF-8 character) |

There is no state to repair, so recovery is "the assistant asks again". `set_sign_in_methods` can do half its work: if `emailPassword` succeeded and `guest` fails, the first change stays. (unclear: what happens when a database exception is thrown inside a tool; there is no try/catch in `mcp.cpp`, the outer HTTP layer decides.)

## 6. Security boundaries

What it trusts:
- `oauth::bearer_access` to decide who the token is, its scopes and its games.
- `oauth::route_scope` for which routes tokens may reach at all.
- The panel routes to check every value and the game ownership again.

What it checks itself:
- The token before parsing anything (a bad token never sees parse errors).
- The scope before listing a tool and before calling it. A tool without the scope is hidden and looks unknown.
- In `call`: the route scope, and that the token has it. `/api/docs` routes skip this because the docs are public.
- In `call_api`: method is GET or POST and the path is `/api/games`, `/api/game` or under `/api/game/`.
- Direct database tools: `list_games` filters with `reaches_game`; `read_logs` uses `owns` (reach plus owner plus not deleted). `search_docs` reads only published docs and needs no game.
- Input shape: `text_arg` returns empty for a wrong type, empty string means missing. `search_docs` query is at most 200 bytes and 8 words. Query values are percent-encoded by `escaped`.

What it does not do: it forwards only the `Authorization` header, never cookies. CORS allows any origin (`*`), which is safe because access depends on the bearer token and not on cookies. `readOnlyHint` and `destructiveHint` are hints for the assistant, they enforce nothing. `kInstructions` tells the assistant to ask the user before changing a live game, but that is advice, not a lock.

## 7. Performance limits

- Answer size: `kMaxResultSize` = 61440 bytes.
- Request size: `/mcp` is in `kLargeRequestPaths`, so a POST body can be up to `kMaxLargeRequestSize` = 640 KB (header limit is normal: a head of 20 KB is refused with 431).
- `search_docs` loads every published page body for each search and lowercases it. Cost grows with the size of the docs. It scores at most 8 words and returns at most 8 pages with a 400-byte piece.
- `list_games` reads all games of the owner and calls `reaches_game` for each.
- `tools/list` rebuilds the JSON of tools each call from the static list (no cache).
- CORS preflight is cached by the client for 86400 s.

## 8. How it is tested

- `backend/tests/e2e/oauth.py`, function `test_mcp` (and helpers `mcp` and `tool`): 401 and `WWW-Authenticate`, invalid token, 405 on `GET /mcp`, `initialize` with known and unknown versions, 202 for notifications, `ping`, tool list follows scopes, hidden tool gives `-32602`, docs search and `read_doc`, the plugin flow (`create_code`, test, logs), content save and publish, rollback to an unknown version, a one-game grant that shows only that game, `resources/list` gives `-32601`. `test_oauth` in the same file checks the `/mcp` resource metadata.
- `backend/tests/e2e/security.py`: a POST `/mcp` with a 20 KB head is refused with 431.
- No C++ unit test for `mcp.cpp` (unclear: none found by grep). See [backend/tests/ARCHITECTURE.md](../../tests/ARCHITECTURE.md) for how e2e runs.

## 9. How to add or change

1. **A tool that wraps a panel route.** Make sure the route is a token route in `oauth` (`route_scope` and `token_routes`) with the right scope. In `make_tools()` add `tools.push_back({name, title, description, scope, read_only, destructive, object_schema(...), lambda})`. In the lambda: `text_arg`, validate with `missing(...)`, `return call(request, "GET" or "POST", path, query, body)`. Use `escaped` for every query value. Add a check to `test_mcp`.
2. **A tool that reads the database.** Take the `Access` parameter, check `owns(access, game)` or `reaches_game`, query with `$1` parameters through `ansekai::db::thread_connection()`, return `clipped(json.dump(2))`.
3. **A new kind of server code.** Add a row to `kKinds` and change `std::array<Kind, 3>` to 4. Add the name to the `enum` in `kKind`. Make sure the routes `list`, `detail`, `base/create|save|test|publish|delete` exist. Look at `test_code`, which rejects `room` and has a plugin-only branch.
4. **A new MCP version.** Put the string at the front of `kProtocols` (the first is the fallback), and check answers still fit.
5. **Change the answer size.** Change `kMaxResultSize`.
6. **A new scope.** Scopes are defined in the oauth module; add the scope there, then use it in the tool. Edit the docs page of AI assistants (migration `096_ai_assistants_docs.sql` is append-only: never edit it, write a new migration).
7. **Never** let a new tool skip `call`'s scope check for a path outside `/api/docs`.
