# backend-data: module index

## What this module is

Ansekai is a game backend: a server program that many games use for their online needs. Every game needs a place to keep small bits of data for each player: a score, an inventory, settings. This module is that place. It is called "player data" or "cloud saves".

One piece of data is a **key** (a short name like `coins`) with a **value** (any JSON) that belongs to one player of one game. Every key has a **version number** that goes up on each write. A client can say "write this only if the version is still 5". If someone wrote in between, the write is refused with a conflict. That is how two devices of one player do not overwrite each other by accident.

Words you need first:

- **home**: the main server of a game. Its PostgreSQL database holds the data.
- **node** (also **member**): another server of the fleet. It runs **rooms**.
- **room**: a live match of a game, running on some server.
- **lease**: a loan of one player's data from the home to a node, for a short time, while that player is in a room on that node. The node works on the data in memory and sends changes home.
- **module**: a feature switch of a game. "data" is one module. Its settings hold the access rules.
- **panel**: the web admin where the game owner is signed in.
- **plan**: the subscription size. It caps how much a user may save.
- **plugin**: server-side game code (Luau) that runs inside Ansekai and may read and write player data.
- **Tsunagi** is the io_uring network engine under Ansekai. **Kura** is the object store. This module does not use them directly.

Source: `backend/include/ansekai/data/` (three headers) and `backend/src/data/` (`data.cpp`, `leases.cpp`, `routes.cpp`).

## Where it sits in the system

```
callers                                   this module                       it calls
-------                                   -----------                       --------
game client (HTTP and other links) ---->  routes.cpp  --client_call-->      players:: (API key, player token, gate)
panel (game owner)                 ---->  routes.cpp  (panel_*)             games:: (owner check, module settings)
Luau plugins, loops, cache, rooms,
realtime (rooms/network.cpp, ...)  ---->  data.cpp (set_entry, get_entry..) db:: (PostgreSQL, Transaction)
                                          leases.cpp                        usage:: (plan size), rooms::watch,
rooms/network.cpp (node asks)      ---->  (grant, renew, write_changes)     rooms::remote_data (call the node),
                                                                            site::alerts, auth::random_token
```

- Who calls it: game clients through `/api/data/*`, the panel through `/api/game/data*`, and server code (plugins, loops, cache, realtime, rooms) through the functions of `data.hpp`. `main.cpp` calls `add_routes` and `leases::load`.
- What it calls: the database layer, the players layer (who is this player), the games layer (does this user own this game), `usage` (does the write fit the plan), `rooms::watch::data_changed` (tell watchers), and, for leases, the network layer to reach a node.

## Files, what they hold, and where to read

| File | What it holds | Read in |
|---|---|---|
| `backend/include/ansekai/data/data.hpp` | limits `kMaxValueSize`, `kMaxKeysPerPlayer`; `Access`, `Rules`, `Entry`, `Write`; declarations of the store functions | [data.hpp](part-1.md#backendincludeansekaidatadatahpp--public-api-of-the-data-store), [kMaxValueSize](part-1.md#kmaxvaluesize), [Access](part-1.md#enum-class-access) |
| `backend/include/ansekai/data/leases.hpp` | declarations of the lease functions and the idea of leases | [leases.hpp](part-1.md#backendincludeansekaidataleaseshpp--public-api-of-the-leases) |
| `backend/include/ansekai/data/routes.hpp` | `add_routes` and `client_call` | [routes.hpp](part-1.md#backendincludeansekaidatarouteshpp--public-api-of-the-http-routes) |
| `backend/src/data/data.cpp` | all SQL: read, list, set, delete, increment; key and value checks; rules parsing | [data.cpp](part-1.md#backendsrcdatadatacpp--database-operations-for-player-data), [set_entry](part-1.md#set_entry), [increment_entry](part-1.md#increment_entry) |
| `backend/src/data/leases.cpp` | lending data to a node: `grant`, `renew`, `write_changes`, `before_access`, `forward`, `load`, `report` | [leases.cpp](part-1.md#backendsrcdataleasescpp--lending-a-players-data-to-another-server), [before_access](part-1.md#before_accessdatabase-game-player-write), [grant](part-1.md#grantdatabase-game-player-member) |
| `backend/src/data/routes.cpp` | HTTP routes for clients and the panel, error codes | [routes.cpp](part-1.md#backendsrcdataroutescpp--http-routes-of-player-data), [run_call](part-1.md#run_callaccess-player-method-params-private), [add_routes](part-1.md#ansekaidataadd_routesrouter) |
| Limits table | all constants | [Settings, constants and limits](part-1.md#settings-constants-and-limits) |
| Traps | things that bite | [Things that bite](part-1.md#things-that-bite) |
| Recipes | how to change it | [How to change it](part-1.md#how-to-change-it) |

Related architecture notes: [ARCHITECTURE.md](../../../backend/src/data/ARCHITECTURE.md).

## Key concepts

1. **Key, value, version.** One row per key in the table `player_data` (primary key game, player, key). Version starts at 1 and goes up by 1 on each write.
2. **Version rules in `set_entry`.** No version = always write. Version 0 = write only if the key does not exist. Version N = write only if the stored version is N.
3. **Access rules** (`Access`): `Private`, `Public`, `Server`. They apply to game clients only. The panel and server code ignore them. A private key of another player answers 404, the same as a missing key.
4. **Limits.** 100 keys per player, value text up to 12 KB, key name up to 128 characters of letters, digits and `_-.:`, nesting depth up to 32, no `\0` characters. Plus the plan size.
5. **Lease.** While a player is in a room on a node, the node holds the data. The home takes it back (`before_access`) before it writes, and can forward single writes (`forward`).
6. **One door for all connection types.** `client_call` is used by HTTP and also by the other link types, so a call behaves the same on all of them.

## Reading order for a newcomer

1. [What this part is](part-1.md#what-this-part-is) and [How it works from start to finish](part-1.md#how-it-works-from-start-to-finish).
2. `data.hpp`: [limits, Access, Rules, Entry, Write](part-1.md#kmaxvaluesize).
3. `data.cpp`: start with [valid_key](part-1.md#valid_keykey), [storable](part-1.md#storablevalue-depth), then [set_entry](part-1.md#set_entry).
4. `routes.cpp`: [run_call](part-1.md#run_callaccess-player-method-params-private), then the panel functions.
5. `leases.cpp` last. It is the hard part: read [before_access](part-1.md#before_accessdatabase-game-player-write), then [grant](part-1.md#grantdatabase-game-player-member), then [write_changes](part-1.md#write_changesdatabase-member-game-changes-gone).
6. [Things that bite](part-1.md#things-that-bite) before you change anything.
