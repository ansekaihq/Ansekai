# ARCHITECTURE: games

Full per-symbol detail: [part-1](../../../guide/en/backend-games/part-1.md). Index: [README](../../../guide/en/backend-games/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Terms: Ansekai = the game backend. Tsunagi = its io_uring network engine. Kura = object store. **main** = central server with the account database. **node** = any fleet server. **home** = the node that runs a game for life. **module** = one feature area of a game (auth, data, realtime, plugins, storage, cache, content). **locked** = game over the plan's limit.

## 1. Parts and how they talk

```
 routes.cpp  (HTTP handlers, validation, mail, JSON)
    |-- modules.cpp (allowed values, ownership, settings setters, find_game)
    |-- games.cpp   (list/create/change_plan/apply_game_limit/purge)
    +-- limit.cpp   (enforce_game_limit = apply_game_limit + cut local clients)
```

- `routes.cpp` validates input and calls setters. It also calls outside: `homes::place/hold/open_remote/stop_remote/push_user`, `billing::subscribed/refresh_limits`, `loops::apply_plan/stop_game`, `players::stop_clients`, `players::set_email`, `cache::drop_game`, `game_mail::forget_logins`, `game_mail::post::release_name`, `limits::parse_policy`, `mail`.
- `modules.cpp` forwards token and guest settings to `players::`.
- `games.cpp` uses `auth::plan_or_free`, `auth::plan_store::hold` and `usage::account_totals`.
- `limit.cpp` uses `loops::stop_game` and `players::follow_hold`.

## 2. Main data flows

Create a game:

```
POST /api/games -> create()
  clean_name, homes::place
  Transaction (outer)
     create_game (inner = SAVEPOINT): lock user row, count (or the free place of a jam), INSERT
     homes::hold: does the picked server still take new games? If not, homes::place again
     UPDATE games SET home, region, state
  commit  (row lock freed)
  remote home? homes::open_remote -> ok: state ready (201)
                                  -> fail: stays pending (202), main retries
  mail game created
```

Plan change:

```
POST /api/plan -> set_plan()
  sellable_plan, plans on, not subscribed, not dearer
  change_plan: hold the plan, lock user, games <= limit, usage <= storage, UPDATE plan + account_revision+1
  loops::apply_plan, billing::refresh_limits, homes::push_user, mail
```

Game limit:

```
apply_game_limit: lock user, order games (preferred_at DESC NULLS LAST, created_at, id),
   first N open, rest locked_at=now(); if changed: account_revision+1
   a game in the place of a running game jam isn't counted and stays open (ANSEKAI_GAME_OF_A_JAM)
enforce_game_limit: if changed -> loops::stop_game for locked, players::follow_hold
```

Delete: soft delete (`deleted_at`), stop local or remote, empty the passwords of its mail accounts (`game_mail::forget_logins`), give up its address of ours (`game_mail::post::release_name`, always on the main), `enforce_game_limit`, 60 days later `purge_game` (called from `network/homes.cpp`).

## 3. State and where it lives

- No in-memory state in this module. Everything is in PostgreSQL: `games` (`deleted_at`, `locked_at`, `preferred_at`, `purged_at`, `home`, `region`, `state`, `sdks`), `game_modules`, `game_auth_methods`, `users` (`plan`, `account_revision`), plus tables owned by other modules that `purge_game` deletes (38 tables in `kTables`).
- No files written here. File rows are deleted; bytes go to the Storage trash and the sweep removes them from Kura.
- `account_revision` is how other nodes notice a change (they learn via `homes::push_user` and revision checks; exact transport is (unclear: outside this module)).

## 4. Threads and locks

- All routes are `RouteMode::Blocking`: they run off the network loop and use `db::thread_connection()`, one database connection per worker thread.
- The only lock is the row lock `FOR UPDATE` on the user in `locked_game_count`, held until the outer transaction ends. It serializes create, plan change and limit apply per account.
- `Transaction` nests: outermost sends `BEGIN`, inner ones use `SAVEPOINT`.
- `enforce_game_limit` runs after the transaction commits, so loops and clients are not stopped under the lock.

## 5. Failure and recovery

- Not committed transaction: the `Transaction` destructor rolls back.
- Remote home does not answer on create: game stays `pending`; main retries for a while and drops it if the home never comes.
- Two requests for the last place: the second waits on the lock, then gets `LimitReached`.
- Same name twice: unique violation becomes `NameTaken` (409).
- A purge goes in steps of 1000 rows, each a transaction of its own. One that stops half way goes on from there with the next round, `purged_at` is set once nothing is left.
- Bad stored JSON in a module: `module_json` uses a throwing parse (unclear: caught by the router or not).

## 6. Security boundaries

- Trusted: the signed-in user from `auth::request_user`.
- Checked: ownership (`owns_game`, or `WHERE owner_id`), uuid shape (`is_uuid`), names (`clean_name`), allowed lists (modes, encryptions, key exchanges, SDKs, deliveries), limits policy (`limits::parse_policy`), Google client id shape, password length, number ranges.
- Someone else's game and a missing game give the same 404.
- `refuse_stopped`: nothing new goes into a locked game (423) or one of a held account (403 with `until`), on the roads that don't pass the forward hook too (uploads of worlds, files of the panel).
- Not escaped: `array_of` and `set_google_clients` build `{a,b}` literals by hand; route checks must stay.
- `std::format` in `purge_game` uses only constant table names.
- Paddle subscription and dearer plans cannot be changed through `/api/plan`.

## 7. Performance limits

- `find_game` runs about 9 queries; avoid it in hot paths.
- Page size 25, page at most 1,000,000, search at most 254 chars.
- Name at most 60, token days at most 3650, Google clients at most 10.
- `purge_game` works on 38 tables in steps, ten seconds in one round; a huge game goes over many rounds and holds up nobody meanwhile.
- `account_totals` in `change_plan` runs under the row lock.

## 8. Tests

- `backend/tests/e2e/games.py`: `test_games`, `test_game_limit_race`, `test_modules`, `test_players`, `test_sdk_access`.
- Other e2e files that touch the routes: `accounts.py`, `billing.py`, `players.py`, `content.py`, `realtime.py`, `usage.py`, `faults.py`, `fuzz.py`.
- `backend/tests/http_test.cpp`, `limits_test.cpp`, `billing_test.cpp` (unit tests that touch nearby code; (unclear: which cover `games` directly)).

## 9. How to add or change

1. **New module**: add to `kModules`, add a `ModuleConfig` to `GameDetail`, fill it in `find_game`, add it to `detail` in `routes.cpp`, check `allowed_mode`.
2. **New SDK**: `kSdks` (and `kEngineSdks` for engine plugins).
3. **New encryption/key exchange**: the list only gates saving; transport support must exist first.
4. **New per-game table**: add to `kTables` in `purge_game`, children first.
5. **New route**: handler in `routes.cpp` (JSON check, `request_user`, validate), setter in `modules.cpp` starting with `owns_game`, register in `add_routes`. Mind the panel matches error code strings.
6. **Column change**: add a new migration; never edit a written one.
7. **Change which games lock**: the `ORDER BY` in `apply_game_limit`.
