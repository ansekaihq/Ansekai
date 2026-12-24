# backend-cache: module index

## What it is, in plain words

Ansekai is a backend for games. A game developer makes a "game" in the Ansekai panel, and the players of that game talk to the Ansekai server. Some words used here:

- **main**: the central Ansekai server. **node**: one server of the fleet. **home**: the place where a game runs. This cache is per process, so every node has its own.
- **Tsunagi**: the io_uring network engine Ansekai is built on. **Kura**: the object store built on Tsunagi.
- **plugin**: a Luau script that runs on the server in a sandbox. **room**: a group of players playing together.

The `backend-cache` module is a small **key/value cache**. A game client or a plugin saves a JSON value under a name, may give it a time to live (TTL), and reads it back later. It is meant for counters, short-lived tokens, leaderboard snapshots.

It is **hybrid**: each key lives on one tier chosen by the game.

- `Memory`: fast and small. The plan of the account guarantees a part of the node memory.
- `Disk`: larger and slower. Stored in a Kura store. Its bytes count against the account's cloud saves.

The cache never survives a restart. It is a cache, not a database.

## Where it sits

```
players / SDKs --HTTP or socket--> players/routes.cpp --\
                                                         +--> cache::client_call --> cache::get/set/increment/remove
HTTP POST /api/cache/*  --------> cache/routes.cpp -----/                                |
Luau plugins (plugins/vm.cpp) ------------------------------------------------------------+
panel (/api/game/cache*) --> cache/routes.cpp                                             v
main.cpp thread --> cache::run                                                Kura store (disk) + memory tables
usage/accounts.cpp --> disk_bytes, make_room       rooms::watch <-- cache_changed
network/homes.cpp, games/routes.cpp --> drop_game        players/players.cpp --> drop_player
```

It calls: Kura (through `core/disk.hpp`), `rooms/watch.hpp` (`cache_changed`), `players/*` (identify the player), `usage/*` (metering, plan limits), `games/*` (module settings), the database (to find the account and plan).

## Files

| File | What it holds | Where |
|---|---|---|
| `backend/include/ansekai/cache/cache.hpp` | limits, `Tier`, `Key`, `Entry`, `Owner`, `Write`, `Result`, `Usage`, store function declarations | [part-1](part-1.md#backendincludeansekaicachecachehpp--public-api-of-the-store) |
| `backend/include/ansekai/cache/routes.hpp` | `add_routes`, `owner_of`, `expiry_json`, `client_call` | [part-1](part-1.md#backendincludeansekaicacherouteshpp--public-api-of-the-routes) |
| `backend/src/cache/cache.cpp` | the store: tables, eviction, read and write paths, `open`, `run` | [part-1](part-1.md#backendsrccachecachecpp--the-store) |
| `backend/src/cache/routes.cpp` | client and panel HTTP routes, limit lookup | [part-1](part-1.md#backendsrccacheroutescpp--http-routes-and-limit-lookup) |

Everything is in one part file: [part-1.md](part-1.md). Anchors follow the headings there. For the module design see [ARCHITECTURE.md](../../../backend/src/cache/ARCHITECTURE.md).

## Key concepts

- **Tier**: `Memory` or `Disk`, per key.
- **Owner**: the account a write counts for, with the plan limits.
- **Stripes**: 64 mutexes by key hash so writes to the same key run one at a time.
- **Eviction**: when full, old keys are dropped. Memory: the oldest key of the accounts above their part, on either tier, then the own oldest of the account that writes. Disk: the oldest of the account (or game). A player has 1000 keys in a game.
- **Shared key**: player empty, game-wide. Clients read it, only server code writes it.
- **Sweep**: a thread of its own (`run`) removes expired keys, deletes the objects of keys that went and compacts the disk store now and then.
- **Orders**: every account, game and player has a list of its keys from the one used last. The oldest key of one of them is at the end of its list, whatever the others keep.

## Reading order for a newcomer

1. The top of [part-1.md](part-1.md) (what it is, the flow, the data structures).
2. `cache.hpp` section: the types and limits.
3. `routes.cpp` section: how a call gets in and which errors come out.
4. `cache.cpp` section: `store_value`, `oldest_lent`, `set`, `increment`, `take_out`, `run`.
5. "Things that bite" and "How to change it" at the end of the part.
6. [ARCHITECTURE.md](../../../backend/src/cache/ARCHITECTURE.md) for locks, failures and tests.
