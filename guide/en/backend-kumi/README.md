# backend-kumi: module index

## What this module is
Ansekai is a game backend (servers, rooms, scripts and a web admin panel for game developers). Kumi is its visual scripting: in the admin panel (the "panel") a developer draws server code as boxes (nodes) joined by lines. The drawing is called a graph. The panel turns the graph into Luau, the small scripting language the server runs. The server never runs the graph, it only runs the Luau text.

This module is very small. It only does two things:
1. `read_graph`: reads the optional `graph` field from a request body and checks it (must be a JSON object, at most 512 KiB).
2. `graph_json`: turns the stored graph text of a database row back into JSON for the panel.

The server keeps the graph next to the code only so the panel can open the drawing again. It never looks inside the graph.

Words used here: a plugin is a Luau script a game owner uploads; a loop is Luau code that runs on a timer; a room template is the code of a live match (a room). Each of these has a `graph` column.

## Where it sits
```
panel (browser)  --JSON body with "graph"-->  routes in plugins, loops, rooms
                                                 |  calls
                                                 v
                                          kumi::read_graph / kumi::graph_json
                                                 |
                      routes run the SQL (graph column, jsonb) on the database
```
- Who calls it: `backend/src/plugins/routes.cpp`, `backend/src/loops/loops.cpp`, `backend/src/rooms/routes.cpp`.
- What it calls: only `nlohmann::json` and the `db::Value` type (a nullable text) from `ansekai/db/database.hpp`. It does not touch the database, network or files itself.

## Files
| File | What it holds | Where in the guide |
|---|---|---|
| `backend/include/ansekai/kumi/graph.hpp` | `kMaxGraphSize`, `struct GraphField`, declarations of `read_graph` and `graph_json` | [part-1](part-1.md#ansekaibackendincludeansekaikumigraphhpp--declarations-for-the-graph-helpers) |
| `backend/src/kumi/graph.cpp` | bodies of `read_graph` and `graph_json` | [part-1](part-1.md#ansekaibackendsrckumigraphcpp--the-two-function-bodies) |

Symbols: [`kMaxGraphSize`](part-1.md#kmaxgraphsize), [`GraphField`](part-1.md#struct-graphfield), [`read_graph`](part-1.md#ansekaikumiread_graphconst-json-body), [`graph_json`](part-1.md#ansekaikumigraph_jsonconst-dbvalue-text).

The architecture of the module is in [`backend/src/kumi/ARCHITECTURE.md`](../../../backend/src/kumi/ARCHITECTURE.md).

## Key concepts
- Graph: the drawing, stored as JSON in a `graph` column (jsonb) of plugins, loops and room templates (and their version tables).
- `present` vs `text`: a request without `graph` means "keep the old graph"; `"graph": null` means "clear it"; an object means "replace it".
- `valid`: false when the graph is not an object or is bigger than `kMaxGraphSize`. Callers then answer 400 `invalid_graph`.
- The server does not check that graph and Luau match. The panel sends both.

## Reading order
1. This file.
2. [part-1](part-1.md), the section "How it works from start to finish".
3. The two file entries in part-1.
4. "Things that bite" and "How to change it" in part-1.
5. [ARCHITECTURE.md](../../../backend/src/kumi/ARCHITECTURE.md).
