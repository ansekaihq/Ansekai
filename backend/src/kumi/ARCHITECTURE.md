# Kumi module: architecture

Kumi is the visual scripting of Ansekai. The panel (admin web UI) draws server code as nodes, which is a "graph", and turns it into Luau. The server only runs the Luau. This module (`backend/src/kumi/graph.cpp`, header `backend/include/ansekai/kumi/graph.hpp`) only validates the graph in requests and reads it back from rows. Detailed entries: [guide/en/backend-kumi/part-1.md](../../../guide/en/backend-kumi/part-1.md).

## Parts and how they talk
```
 panel --JSON--> route handler (plugins / loops / rooms)
                    |-- read_graph(body) --> GraphField {present, valid, text}
                    |-- SQL with text/present --> database (graph jsonb)
                    |-- SELECT graph::text --> graph_json(text) --> JSON --> panel
```
Parts: `kMaxGraphSize` (limit), `GraphField` (result), `read_graph` (check input), `graph_json` (convert output). Callers are `src/plugins/routes.cpp`, `src/loops/loops.cpp`, `src/rooms/routes.cpp`. Nothing else calls it. (`src/mcp/mcp.cpp` mentions the graph in tool text but does not call these functions; how it reads it is unclear.)

## Main data flows
Create: `read_graph(body)` -> if `!valid` answer 400 `invalid_graph` -> insert `text` as `$n::jsonb` (empty text = SQL NULL).

Save: `read_graph(body)` -> if `!valid` 400 -> SQL `graph = CASE WHEN <present> THEN <text>::jsonb ELSE graph END`.
```
 body has no "graph"   -> present=false -> column unchanged
 "graph": null         -> present=true, text empty -> column NULL (plain Luau)
 "graph": {...}        -> present=true, text=dump -> column replaced
 "graph": [..] / big   -> valid=false -> 400
```
Read: `SELECT graph::text` -> `graph_json` -> `"graph"` in the answer (null when NULL).
Publish version: the routes (not this module) copy the graph into `plugin_versions`, `loop_versions`, `room_template_versions`.

## State and where it lives
This module has no state: no globals, no caches, no files. The graph lives only in the database column `graph` (jsonb) of the plugin, loop and room template tables and their version tables.

## Threads and locks
None. Both functions are pure, so any thread may call them at the same time.

## Failure and recovery
- Wrong graph: `valid=false`, the caller returns 400 `invalid_graph`, nothing is saved.
- Broken stored text: `graph_json` parses with exceptions off, so it returns a discarded JSON value, not a crash (unclear: how callers dump that value; it should not happen because `read_graph` stores `dump()` output and jsonb re-serializes it).
- Nothing to recover: no state.

## Security boundaries
- Trusts: nothing inside the graph. It is never executed and never read.
- Checks: it is a JSON object, and its compact dump is at most `kMaxGraphSize` (512 KiB).
- Not checked here: the body is not guarded against a non-object (`find` then acts as "no graph"); the request body size limit belongs to the HTTP layer (unclear: exact value); callers must check the user may edit the row.

## Performance limits
The graph is already parsed and in memory when the size is checked (the check is on `dump()`). Cost is linear in graph size, 512 KiB at most. Do not select the graph when only the code is needed (the MCP read tool leaves it out unless `withGraph` is true).

## Tests
No test file in the repo mentions `read_graph`, `graph_json` or `invalid_graph` (checked by grep). The module is covered only by the routes that use it, if at all (unclear).

## How to add / change
1. Change the limit: edit `kMaxGraphSize`; check the HTTP body limit is not smaller.
2. Deeper checks (for example a `version` key): add them in `read_graph` and fold into `field.valid`; all callers pick it up.
3. Graph for a new kind of code: add a `graph jsonb` column in a NEW migration (never edit an old one), call `read_graph` in create and save, return 400 `invalid_graph`, use `$n::jsonb` on insert and the `CASE WHEN` pattern on update, and `graph_json` on read.
4. Make a bad stored graph a hard error: make the parse in `graph_json` throw and have callers catch it.
