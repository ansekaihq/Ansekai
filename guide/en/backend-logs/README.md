# backend-logs: the log keeper

## What this module is

**Ansekai** is a game backend: a server that game studios use for accounts, rooms, scripts and data. Game developers write **plugins** (Luau scripts that run on a hook or a timer), **loops** (scripts that run again and again) and **rooms** (live matches made from a room **template**). When that code prints a line or crashes, someone must be able to read it. `backend-logs` is the small module that stores those lines per game and gives the newest ones back to the admin panel and the MCP tool.

It has one header (`logs.hpp`) and one source file (`logs.cpp`), with three public functions: `write`, `recent`, `sweep`, and one struct, `Line`. A fourth source, `cheat`, stores anti-cheat reports (one JSON text per line).

## Where it sits

```
 callers that WRITE                      callers that READ
 src/loops/loops.cpp        --\        /-- src/loops/loops.cpp   (panel)
 src/plugins/routes.cpp     ---+      +--- src/plugins/routes.cpp
 src/rooms/network.cpp      ---+      +--- src/rooms/routes.cpp ("room", "cheat")
 src/rooms/rooms.cpp        --/  |    |    src/mcp/mcp.cpp  (remote MCP)
                                v    |
                         ansekai::logs (write / recent / sweep) <-- src/main.cpp tick: sweep
                                |
              +-----------------+------------------+
              v                                    v
   ansekai::scylla (ScyllaDB, if enabled)    db::Database (PostgreSQL, 4 tables)
```

It calls only two things: `ansekai::scylla` (optional replicated database, table `game_logs`) and `db::Database` (the PostgreSQL wrapper).

## Files

| File | What it holds | Where to read |
|---|---|---|
| `backend/include/ansekai/logs/logs.hpp` | `Line`, `write`, `recent`, `sweep` | [part-1](part-1.md#backendincludeansekailogslogshpp--the-public-interface) |
| `backend/src/logs/logs.cpp` | constants, both storage paths | [part-1](part-1.md#backendsrclogslogscpp--the-implementation) |
| constants and limits | `kKeptLines` 500, `kShownLines` 100, `kDaysBack` 30 | [part-1](part-1.md#settings-constants-and-limits) |
| pitfalls | non-atomic trim, ScyllaDB gaps | [part-1](part-1.md#things-that-bite) |
| recipes | add a source, change retention | [part-1](part-1.md#how-to-change-it) |

Architecture of the module: [ARCHITECTURE.md](../../../backend/src/logs/ARCHITECTURE.md).

## Key concepts

- **Source**: `plugin`, `loop`, `room` or `cheat`. Picks the PostgreSQL table and is a column in ScyllaDB.
- **Two storage back ends**: ScyllaDB (30 day TTL) or PostgreSQL (newest 500 per game per source, plus a 30 day sweep).
- **`readable`** (in `core/text.cpp`): replaces invalid UTF-8 bytes and zero bytes with the replacement sign so no line is ever refused by the database.
- **Newest first, at most 100 lines** in `recent`.
- Logs are "a help, not data": on ScyllaDB failure lines are dropped and `write` returns false.

## Reading order

1. This README.
2. [part-1](part-1.md): the header first, then `logs.cpp` top to bottom.
3. [ARCHITECTURE.md](../../../backend/src/logs/ARCHITECTURE.md) for flows, locks and recipes.
