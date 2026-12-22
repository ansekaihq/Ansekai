# backend-mcp: module index

Detailed explanation of each symbol: [part-1.md](part-1.md). Architecture of the module: [ARCHITECTURE.md](../../../backend/src/mcp/ARCHITECTURE.md). Turkish: [README.md](../../tr/backend-mcp/README.md).

## What this module is

**Ansekai** is a backend for multiplayer games: accounts, saves, realtime data, rooms, files. This module is a small server inside the Ansekai backend that speaks **MCP**, the Model Context Protocol. MCP is the way an AI assistant (Claude Code, Cursor, VS Code and similar) talks to outside tools. The assistant sends one JSON-RPC message (a JSON object with `jsonrpc`, `id`, `method`, `params`) and gets one JSON answer.

It lives at one URL, `/mcp`. Each call is one HTTP POST with one request and one answer. There is no stream and no session.

The main idea: a tool is not new logic. Almost every tool calls a route of the **panel API** (the HTTP API under `/api/game/...` that the Ansekai web panel uses) inside the same process, with the same OAuth token. So the assistant can never do more than the scopes and games the user allowed when they connected it. A **scope** is a named permission like `games:read` or `code:write`. **Kumi** is the server-side scripting of Ansekai (Luau plugins, loops and room templates). A **plugin** is server code that answers client calls, a **loop** is code that runs every tick, a **room template** describes a game room.

The module is one file, `backend/src/mcp/mcp.cpp` (900 lines), with a one-function header `backend/include/ansekai/mcp/mcp.hpp`.

## Where it sits

```
AI assistant (Claude Code, Cursor, ...)
      |  POST /mcp  (Authorization: Bearer <OAuth token>)
      v
Caddy / Next.js rewrite  --->  ansekai server (backend)
                                  |
                                  v
                          mcp::handle   (this module)
                            |      |       \
                            |      |        +--> db (docs, games, logs rows)
                            |      +-----------> oauth (token, scopes, games)
                            v
                   Router::handle(inner Request)  --> the normal panel routes
```

- Who calls it: an AI assistant over HTTP. `backend/src/main.cpp` registers it with `ansekai::mcp::add_routes(server.router())`. In front of the backend, `deploy/Caddyfile.template` and `frontend/next.config.ts` send `/mcp` to the backend.
- What it calls: `ansekai::oauth` (`bearer_access`, `route_scope`, `reaches_game`, `token_routes`, `issuer`), `ansekai::db::thread_connection()` (SQL), `ansekai::logs::recent`, and the panel routes through `Router::handle`.
- The HTTP layer lets `/mcp` take a body up to 640 KB (`kLargeRequestPaths` in `backend/include/ansekai/http/request.hpp`) because code comes in the body.

## Files

| File | What it holds | Where to read |
|---|---|---|
| `backend/include/ansekai/mcp/mcp.hpp` | `add_routes`, the only public function | [part-1](part-1.md#backendincludeansekaimcpmcphpp--the-public-header) |
| `backend/src/mcp/mcp.cpp`: constants | `kMaxResultSize`, `kMaxQuerySize`, `kProtocols`, `kInstructions` | [part-1](part-1.md#top-level-constants-outside-the-anonymous-namespace) |
| `mcp.cpp`: types | `Result`, `Tool`, `Kind`, `kKinds`, the `router` pointer | [Result](part-1.md#struct-result--stdstring-text-bool-error-), [Tool](part-1.md#struct-tool), [Kind](part-1.md#struct-kind-and-kkinds) |
| `mcp.cpp`: helpers | `text_arg`, `escaped`, `clipped`, `kind_of`, `missing`, `owns`, `object_schema`, `with_settings` | [text_arg](part-1.md#stdstring-text_argconst-json-args-const-char-name), [escaped](part-1.md#stdstring-escapedstdstring_view-text), [clipped](part-1.md#result-clippedstdstring-text-bool-error--false), [owns](part-1.md#bool-ownsconst-access-access-const-stdstring-game) |
| `mcp.cpp`: `call` | calls a panel route in process, checks the scope | [call](part-1.md#result-callconst-request-original-stdstring_view-method-stdstring-path-stdstring-query---const-json-body--nullptr) |
| `mcp.cpp`: schemas | `kGameId`, `kKind`, `kCodeId`, `kSettings` | [schemas](part-1.md#kgameid-kkind-kcodeid), [kSettings](part-1.md#ksettings) |
| `mcp.cpp`: `make_tools` | the 22 tools, one by one | [make_tools](part-1.md#stdvectortool-make_tools) |
| `mcp.cpp`: protocol | `tools`, `allowed`, `answer`, `rpc_error`, `rpc_result`, `unauthorized`, `tool_json`, `handle`, `preflight`, `no_stream` | [handle](part-1.md#response-handleconst-request-request), [unauthorized](part-1.md#response-unauthorizedconst-request-request), [preflight](part-1.md#response-preflightconst-request-) |
| `mcp.cpp`: `add_routes` | registers the four `/mcp` routes | [add_routes](part-1.md#void-ansekaimcpadd_routesrouter-routes-definition) |
| constants and limits | table of every number | [part-1](part-1.md#settings-constants-and-limits) |
| pitfalls | security rules, `clipped` cuts, global pointer | [part-1](part-1.md#things-that-bite) |
| recipes | add a tool, a kind, a protocol version | [part-1](part-1.md#how-to-change-it) |

## Key concepts

- **MCP over Streamable HTTP, without streams**: `POST /mcp` only. `GET` and `DELETE` answer 405, `OPTIONS` answers the CORS preflight.
- **Tool**: a named action with a JSON Schema for its arguments, a required scope, and `read_only` / `destructive` hints.
- **Scope filter**: `tools/list` shows only the tools whose scope the token has. A tool without the scope answers "Unknown tool" on purpose.
- **`call`**: runs a panel route in process with the same `Authorization` header. The route checks the token again, so there are two checks.
- **`Kind`**: plugin, loop or room. One table (`kKinds`) maps each kind to its panel routes.
- **Tool error vs protocol error**: a failed tool is HTTP 200 with `isError: true` and a text. An unknown tool or method is a JSON-RPC error, also HTTP 200. A missing or bad token is HTTP 401.
- **`clipped`**: answers are cut at 60 KB with a note.
- **Direct database tools**: `search_docs`, `list_games`, `read_logs` read SQL themselves and must check access themselves.
- **`call_api`**: the escape hatch for panel routes that have no dedicated tool.

## Reading order for a newcomer

1. This README.
2. [part-1](part-1.md): "What this part is" and "How it works from start to finish", then `call`, then `handle`, then `make_tools` tool by tool.
3. [ARCHITECTURE.md](../../../backend/src/mcp/ARCHITECTURE.md) for flows, trust boundaries, tests and recipes.
4. The `oauth` module guide ([backend-oauth](../backend-oauth/part-1.md)) to see how tokens, scopes and `route_scope` work.
