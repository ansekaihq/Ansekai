# backend-games: module index

## What this module is

Ansekai is a backend for game developers. Tsunagi is its io_uring network engine. Kura is its object store (files). Kumi is its visual/Luau scripting.

A **game** is one project of a developer inside Ansekai. The developer who owns it is the **owner** (a row in the `users` table). This module (`backend-games`, code in `backend/src/games/` and `backend/include/ansekai/games/`) is the "game record" part of the backend. It does four things:

1. Creates, lists, locks, soft-deletes and purges games, and applies the **game limit** of the owner's plan.
2. Stores the settings of each game **module** (auth, data, realtime, plugins, storage, cache, content). A module here is one feature area of a game with its own connection settings (mode, delivery, encryption, key exchange, limits).
3. Exposes this as HTTP routes: `/api/games`, `/api/game/...` and `/api/plan`.
4. Gives small helpers to other modules: the `ANSEKAI_GAME_STOPPED` SQL macro, `plugin_key`, `find_game` (the "does this owner own this game" check).

## Where it sits

```
Panel (browser, the owner)
      | HTTP JSON
      v
 games/routes.cpp  ---->  games/modules.cpp  ---->  PostgreSQL (games, game_modules, ...)
      |                        |
      |                        +--> players:: (token and guest settings)
      +--> games/games.cpp ----+--> auth::plan_or_free, usage::account_totals
      +--> games/limit.cpp ----+--> loops::stop_game, players::follow_hold
      +--> homes:: (network/homes: place, open_remote, stop_remote, push_user)
      +--> billing::, mail::, cache::drop_game, limits::parse_policy
```

Who calls it: the web panel (through the routes), `main.cpp` (`add_routes`), and many modules that use `find_game` as an ownership check (data, storage, realtime, cache, plugins, loops, rooms, worlds, content, metrics, billing, usage, deploy keys), plus `players`, `loops` and `site` (the `ANSEKAI_GAME_STOPPED` macro), `network/homes.cpp` (`purge_game`), `billing.cpp` and `site.cpp` (`enforce_game_limit`).

Words: **main** is the central server with the account database. A **node** is any server of the fleet. The **home** of a game is the one node that runs it, chosen once by region. A **plan** is an account's pricing level. **Locked** means the game is over the plan's game limit.

## Files

| File | What it holds | Where in the part |
|---|---|---|
| `include/ansekai/games/games.hpp` | `Game`, `CreateGame`, `ChangePlan`, `ANSEKAI_GAME_STOPPED`, life-cycle declarations | [part-1](part-1.md#files) |
| `include/ansekai/games/modules.hpp` | `ModuleConfig`, `GameDetail`, module setting declarations | [part-1](part-1.md#files) |
| `include/ansekai/games/routes.hpp` | `add_routes`, `module_json` | [part-1](part-1.md#files) |
| `src/games/games.cpp` | `list_games`, `create_game`, `change_plan`, `apply_game_limit`, `purge_game`, `refuse_stopped` | [part-1](part-1.md#files) |
| `src/games/limit.cpp` | `enforce_game_limit`, `stop_locked_games` | [part-1](part-1.md#files) |
| `src/games/modules.cpp` | allowed values, `find_game`, `set_module`, token/guest/Google/SDK setters, `plugin_key` | [part-1](part-1.md#files) |
| `src/games/routes.cpp` | every `/api/game*` and `/api/plan` handler | [part-1](part-1.md#files) |

Other sections of the part: [How it works](part-1.md#how-it-works-from-start-to-finish), [Settings and limits](part-1.md#settings-constants-and-limits), [Things that bite](part-1.md#things-that-bite), [How to change it](part-1.md#how-to-change-it). The deep design is in [ARCHITECTURE.md](../../../backend/src/games/ARCHITECTURE.md).

## Key concepts

- **Game limit**: a plan allows N games. Extra games are *locked* (stopped, settings frozen), not deleted. The owner can pick which stay open (`keep_open`).
- **Account row lock**: `SELECT ... FOR UPDATE` on the user row so two requests cannot take the last place.
- **Home and pending**: a game on another node is `pending` until that node has also written it, then `ready`.
- **Soft delete and purge**: delete sets `deleted_at`; after 60 days `purge_game` removes the data. The record and usage stay for bills.
- **Ownership rule**: every setter takes `owner_id`; someone else's game and a missing game look the same.
- **Validate in the route, store in the setter**: setters trust the route; some build SQL arrays without escaping.

## Reading order for a newcomer

1. The intro and "How it works" in [part-1](part-1.md#how-it-works-from-start-to-finish).
2. `games.hpp`, then `games.cpp` and `limit.cpp` (the life cycle).
3. `modules.cpp` (allowed values and ownership).
4. `routes.cpp`, starting with `create` and `change_module`.
5. [Things that bite](part-1.md#things-that-bite), then [ARCHITECTURE.md](../../../backend/src/games/ARCHITECTURE.md).

Turkish version: [../../tr/backend-games/README.md](../../tr/backend-games/README.md).
