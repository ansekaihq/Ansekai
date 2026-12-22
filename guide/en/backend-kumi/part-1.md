# backend-kumi — part 1: graph.hpp and graph.cpp (the saved Kumi graph)

## What this part is
Ansekai is the game backend. Kumi is its visual scripting: in the admin panel a developer draws server code as boxes (nodes) joined by lines. That drawing is called a graph. The panel turns the graph into Luau (the small scripting language the server runs). The server never runs the graph. It only runs the Luau text.

This module is tiny. It only does two jobs. First, it reads the optional `graph` field out of a request body and checks it. Second, it turns the stored graph text back into JSON when the panel asks for a row. The server keeps the graph "next to" the code so the panel can open the drawing again later. The server never looks inside the graph.

Terms used here: a plugin is a Luau script a game owner uploads. A loop is Luau code that runs on a timer (tick). A room is a live match with its own code (room template). Each of these has a `graph` column in its table. The panel is the admin web UI.

## How it works from start to finish
```
panel save/create request (JSON body, may have "graph")
        |
        v
route handler (plugins, loops, rooms) -> kumi::read_graph(body)
        |                                   |
        | valid == false -> 400 "invalid_graph"
        | valid == true  -> SQL uses graph.text, graph.present
        v
database column "graph" (jsonb)

panel opens a row -> route reads the column -> kumi::graph_json(text) -> JSON for the panel
```
Create: the handler calls `read_graph`, rejects with 400 `invalid_graph` if `valid` is false, then inserts `graph.text` as `$n::jsonb`. A missing or null graph gives an empty `text`, which is SQL NULL.

Save (update): the handler passes `graph.present` and `graph.text`. The SQL is `graph = CASE WHEN $3 THEN $4::jsonb ELSE graph END` (the parameter numbers differ per table: room templates use `$14` and `$15`; the `present` flag is sent as the text "true" or "false"). So when the request had no `graph` key, the old graph stays. When it had `"graph": null`, the column becomes NULL (the code is plain Luau again). When it had an object, the column gets the new object.

Read: the SELECT asks for `graph::text` (so the column arrives as text), then the handler calls `graph_json(row column)` and puts the result under the key `graph` (`plugin`, `loop` or `item` in the code). When a new version is published, the route also copies the current graph into the versions table (`plugin_versions`, `loop_versions`, `room_template_versions`) with `(SELECT graph FROM ...)`. The version list only reports whether a graph exists (`graph IS NOT NULL`). This copying is done by the routes, not by this module.

## Files

### `Ansekai/backend/include/ansekai/kumi/graph.hpp` — declarations for the graph helpers
The header includes `ansekai/db/database.hpp` (for `db::Value`, which is `std::optional<std::string>`: a nullable text), `nlohmann/json.hpp` and `<string>`. Everything is in namespace `ansekai::kumi`. Callers: `src/plugins/routes.cpp`, `src/loops/loops.cpp`, `src/rooms/routes.cpp` (each includes this header). `src/mcp/mcp.cpp` mentions the graph only in tool text and does not call these functions (unclear: how it reads the graph, not part of this module).

#### `kMaxGraphSize`
`inline constexpr std::size_t` equal to 512 * 1024 bytes (512 KiB). The largest accepted graph, measured on the compact JSON text made by `dump()`. Used only inside `read_graph`. Why: a drawing can be big, but the limit keeps the database row and the request from growing without bound.

#### `struct GraphField`
The answer of `read_graph`. Three fields.
- `bool present = false`: true if the request body had a `graph` key at all (even null). False means "leave the stored graph alone".
- `bool valid = true`: false if the graph is wrong (not an object, or too big). The caller must then answer 400.
- `db::Value text`: the graph as compact JSON text. Empty (`std::nullopt`) for "no graph" or null. Passed straight as a SQL parameter, where an empty optional becomes NULL.

Tiny example: body `{"source":"..."}` gives present=false, valid=true, text empty. Body `{"graph":null}` gives present=true, valid=true, text empty. Body `{"graph":{"nodes":[]}}` gives present=true, valid=true, text `{"nodes":[]}`. Body `{"graph":[1]}` gives present=true, valid=false.

#### `read_graph(const nlohmann::json &body)`
Declared here, defined in `graph.cpp`. Returns a `GraphField`. See the cpp entry.

#### `graph_json(const db::Value &text)`
Declared here, defined in `graph.cpp`. Returns `nlohmann::json`. See the cpp entry.

### `Ansekai/backend/src/kumi/graph.cpp` — the two function bodies
Uses `using json = nlohmann::json;` at file level. No database, no network, no files, no locks, no threads. Both functions are pure (they only read their inputs and build a result), so they are safe to call from any thread.

#### `ansekai::kumi::read_graph(const json &body)`
What it does: looks for the key `graph` in the request body.
Steps, in order:
1. Make a default `GraphField` (present false, valid true, text empty).
2. `body.find("graph")`. If missing, return the default. This means "keep what is stored".
3. Set `present = true`.
4. If the value is JSON null, return now. text stays empty, so the column is cleared (on a save) or left NULL (on a create).
5. Otherwise `dump()` the value to compact text. Set `valid` to true only if the value `is_object()` and the text is at most `kMaxGraphSize` bytes. Move the text into `field.text`.
Note: `text` is set even when `valid` is false, but callers must not use it then; they return 400 `invalid_graph`.
Parameters: the whole request body as parsed JSON. Return: the `GraphField`.
Callers (all check `valid`, then use `present` and `text`):
- `src/plugins/routes.cpp`: create plugin and save plugin (`read_graph(body)`, `read_graph(call.body)`).
- `src/loops/loops.cpp`: create loop and save loop.
- `src/rooms/routes.cpp`: two places, create and save of a room template (both with `call.body`).
Edge cases: a body that is not a JSON object is not guarded here (`find` on a non-object returns `end()`, so it acts as "no graph"). The size is checked after `dump()`, so the whole value is already parsed and in memory when the check happens; the body size limit must be enforced earlier by the HTTP layer (unclear: exact body limit, not in this module). Arrays, strings and numbers are rejected as invalid. The contents of the object are never checked.

#### `ansekai::kumi::graph_json(const db::Value &text)`
What it does: turns the stored text of a row into JSON for the panel.
- If `text` has a value: `json::parse(*text, nullptr, false)`. The third argument `false` means "do not throw on bad JSON". A broken text gives a "discarded" JSON value instead of an exception.
- If `text` is empty (NULL in the database): returns `json(nullptr)`, so the panel sees `"graph": null` and treats the code as plain Luau.
Callers: plugin read in `src/plugins/routes.cpp`, loop read in `src/loops/loops.cpp`, room template read in `src/rooms/routes.cpp`. Each passes the graph column of the first result row.
Edge case: because parse errors are not thrown, a corrupt stored graph returns a discarded value (unclear: how that value is turned into text when the caller dumps it; nlohmann dumps a discarded value as the text `<discarded>`). Since `read_graph` only stores output of `dump()` and Postgres jsonb re-serializes it, this should not happen in practice.

## Settings, constants and limits
| Name | Value | Meaning |
|---|---|---|
| `kMaxGraphSize` | 512 * 1024 bytes | Largest graph (compact JSON text) accepted on create or save |
| error `invalid_graph` | HTTP 400 | Sent by the callers when `valid` is false (not an object, or over the limit) |

## Things that bite
- `present` and `text` are two different things. Left out = keep the old graph; `null` = clear it. Callers must pass `present` to SQL (the `CASE WHEN $3` trick), or a save without a graph would wipe it.
- Always check `valid` before using `text`.
- The graph must be a JSON object. An array or string is rejected.
- The server does not check that the graph matches the Luau source. They can drift apart; the panel is in charge of sending both together.
- The size limit counts the compact dump, not the original request bytes (spaces in the request do not count).
- The graph column is `jsonb`, so Postgres may reorder keys and drop duplicate keys. The panel must not depend on key order.
- Do not read the graph when you only need the code: the graph is large. (The MCP read tool leaves it out unless `withGraph` is true.)

## How to change it
1. To change the size limit: edit `kMaxGraphSize` in `include/ansekai/kumi/graph.hpp`. No caller needs a change. Check that the request body limit in the HTTP layer is not smaller.
2. To check the graph deeper (for example a `version` key): add the check inside `read_graph` in `src/kumi/graph.cpp` and fold it into `field.valid`. All callers pick it up with no change.
3. To give a new kind of code (a new table with a graph column) a graph: add a `graph jsonb` column by a new migration (never edit an old one), call `ansekai::kumi::read_graph(body)` in its create and save routes, return 400 `invalid_graph` when not valid, use `$n::jsonb` on insert and the `CASE WHEN` pattern on update, and use `graph_json(row[column])` when reading.
4. To make a bad stored graph a hard error: change the `json::parse(*text, nullptr, false)` call in `graph_json` so it throws, and make the callers catch it.
