# usage: architecture

Detailed per-symbol docs: [guide/en/backend-usage/part-1.md](../../../guide/en/backend-usage/part-1.md). Index: [README](../../../guide/en/backend-usage/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## What it is

The module that counts how much each game uses, prices it in dollars, and enforces spending and cloud-save limits. Words: "main" is the central server (billing, mail); a "node" is another server; "home" is the server a game lives on; a "plugin" is a Luau script run on demand; a "loop" is a Luau script that ticks on a timer; a "room" is a live play session.

## Parts

Sources: `backend/src/usage/{cpu,spend,accounts,shared,costs,usage}.cpp`, headers in `backend/include/ansekai/usage/{cpu,spend,shared,costs,usage}.hpp`.

- `cpu.cpp`: `cpu::Scope`, one-second windows per game.
- `usage.cpp`: `Meter` (in-memory counters and flush), price math (`costs_of`), `month_spend`, `fits_plan`, route `GET /api/game/usage`.
- `spend.cpp`: `parse_rules`, `check_limits`, blocked and stopped sets, `over_limit`, `standing_of`, `rules_of`, `region_multiplier`, overage mail (`tell_once`).
- `accounts.cpp`: ScyllaDB sharing (`tell`, `learn`, `tell_months`), `account_limit`, `saves_fit`, `account_totals`, and the `share` thread loop.
- `shared.cpp`: the rows servers write for each other, each signed with the member key of its server (`tell`, `heard`, `from_before`).
- `costs.cpp`: the page Costs. What each game used on each day (`add_day`, `use_of`), its price by service (`services_json`), whose runs are above the plan of that month (`paid_runs`), route `GET /api/costs`, and `GET /api/network/costs` that the main asks the other servers. The bill reads none of it.

How they talk: other modules call `meter().add_*` -> `Meter`. `share` calls `check_limits` -> `month_spend` (reads PostgreSQL, `Meter::pending`, `remote_month` from ScyllaDB). `fits_plan` -> `saves_fit` -> `account_limit` (uses `elsewhere` from `learn`).

## Data flows

```
callers (players, plugins, loops, rooms, storage, realtime, cache, content, game_mail)
   | meter().add_read/add_write/add_run/add_tick/add_ticks/add_files/add_mail/add_loop_memory
   v
Meter.games_ (memory)  <--- hold_flush() readers: month_spend, game_usage
   | flush(db), main.cpp "usage" tick and at shutdown
   v
PostgreSQL realtime_usage / plugin_usage / loop_usage / storage_usage / mail_usage  (game, month)
           usage_days  (game, day; in the same transaction, rooms apart from loops)
```

```
GET /api/costs?month=2026-12  (main, the owner)
   use_of(): months + days + pending of the games here, under hold_flush()
   ask_homes(): one call to each node with games of the account, all at once, ticket t3 "costs"
        -> GET /api/network/costs on the node -> use_of() there -> numbers, no prices
   paid_runs(): runs above the plan, over all games, day by day
   services_json(): dollars -> games, days, services, regions that didn't answer
```

```
share() thread, every 2 s (kSharePeriod)
  ScyllaDB connected and node named?
    tell()        -> signed_usage "saves"   (whole bytes, rewrite all every 60 s)
    learn()       -> elsewhere{others, here, servers, fetched}
    tell_months() -> signed_usage of the month (every 30 s), then a row "told" that says until when everything was told
    unsigned copies in account_usage, monthly_usage, monthly_compute for members from before format 3
  every spend_every s:
    check_limits(db)
       owners with enforced rules -> month_spend -> overage
       overage shared by game weight -> blocked / stopped sets
       newly stopped -> loops::stop_game ; newly blocked/reached -> tell_once (mail, main only)
```

```
write that grows data -> fits_plan(old,new) -> saves_fit -> account_limit
        (fresh: plan - others; stale > 15 s: here + left / servers)
        -> cache::make_room if saves push the cache out
```

## State

- Memory: `Meter::games_` (guarded by `mutex_`), `blocked` and `stopped` sets in `spend.cpp` (shared mutex), `elsewhere` and `shared_at` (atomic) in `accounts.cpp`, the CPU `windows` map and a `thread_local` `Running` in `cpu.cpp`.
- PostgreSQL: `realtime_usage`, `plugin_usage`, `loop_usage`, `storage_usage`, `mail_usage`, `usage_days` (kept for 13 months), `overage_notices`, `users.spend_rules`, `users.storage_bytes`, `file_bytes`.
- ScyllaDB: `signed_usage`; `account_usage`, `monthly_usage` and `monthly_compute` for members from before it.
- Memory of `shared.cpp`: keys of the members (10 s), checked signatures and the latest row of each server (at most 200000 each).
- Files: none.
- Memory state is rebuilt after a restart: the blocked set at the next `check_limits`, `elsewhere` at the next `learn`.

## Threads and locks

- `share` runs on its own `std::jthread` with `db::thread_connection()` (started in `main.cpp`).
- `Meter::flush_mutex_` is always taken before `mutex_`. Never the reverse.
- `hold_flush()` is held while `month_spend` and `game_usage` read the database and `pending()` together, so no count is seen twice or not at all.
- `blocked`/`stopped`: shared lock on reads (`over_limit` on every client request), unique lock when replaced. `loops::stop_game` and mail are called outside the lock.
- `cpu.cpp` has one mutex for the windows map. The scope state is thread-local.
- `Meter::add_*` is thread safe.

## Failure and recovery

- `Meter::flush` failure: remaining games (the failing one included) go back into the live map and the exception is rethrown. Usage is not dropped.
- A deleted game inserts nothing in `flush` (insert selects from `games`), so it does not block others.
- ScyllaDB down: `tell` retries (it records `written` only on success), `learn` returns false, `shared_at` stops moving. After 15 s (`kStaleAfter`) `account_limit` gives each server an even part of what is left. `tell_months` ignores failed inserts and repeats every 30 s.
- Exceptions in the `share` loop are printed and the loop goes on. `check_limits` runs even without a network. An account that is deleted while it looks at it is left out, the round goes on with the others.
- `parse_rules` never throws; bad JSON gives rules that are not enforced.
- The sets are rebuilt on every check, so a game is unblocked when the check no longer lists it. Stopped loops are not restarted by the system.
- A server that doesn't answer `GET /api/costs`: its region stands in `silent`, its games come with nothing, the others are complete.
- A server of an older version knows no mails: the row of a day it sends for the page Costs has 12 numbers and not 13, and its mails count as none. The unsigned tables for members from before format 3 have no mails either.
- Use from before `usage_days` existed is in the months only: `undatedDollars` of a game, and `mixed` for loops and rooms nobody can tell apart any more.

## Security boundaries

- `game_usage` needs a signed-in user (`auth::request_user`) and checks the id is a UUID and the game is that user's (`games::find_game`). Else 401 `not_signed_in` or 404 `game_not_found`.
- `show_costs` needs a signed-in user and only reads games of that account, 60 times a minute. `member_costs` answers a member ticket of purpose `costs` only, for the account in it. What another server says counts only for games that live on it, and every number is bounded (`use_from`).
- Spend rules come from the main through `users.spend_rules`; they are parsed defensively (types checked, `multiplier` at least 1, `hard` at least `account`). The credit and the free runs (`runs`) of the month are in them: the best plan of the month counts, and a server knows only the plan of now.
- Overage mail is sent only by the main and once per account/game/month (`overage_notices`).
- Data from ScyllaDB counts only when a member of the network wrote it: each row is signed with the key of its server over the network, the account, the month, the server and the numbers. Nothing below zero counts, an older row in the place of a newer one says nothing, and neither does one more than 5 minutes from the future. The months of a server that is out stay on the bill, what it kept doesn't count anymore. Unsigned rows count only for members whose format is under 3, in the place of the signed row the same server wrote last and never on top of it: both say everything it counted.
- A server that joins again under its name after the admin forgot it has a fresh database and counts from nothing. `shared::Row` says whether a row is of a membership that is over and when the one of now began, and once the new one told something the old row says nothing. What the old one used stays with billing (`overage_use`). An unsigned row goes by its own time: one of the two tables may still have it from the server that had the name before. Until gossip told the build of a server (`known_builds`) nobody knows which of its rows count, `Told::sure` says so.
- Sign in and Player Data stay open when a game is over its limit (`players/routes.cpp` skips `auth` and `data`).

## Performance limits

- Counting is in memory; only a flush writes to PostgreSQL (one transaction per game). `mail_usage` is only written for a game that sent something, few do.
- `over_limit` is a shared lock plus a set lookup, on every client request.
- `learn` reads accounts 100 at a time (`kAccountsPerQuery`).
- `check_limits` runs per enforced owner, each calling `month_spend` (several queries). Frequency: `config.spend_check_seconds` (env `ANSEKAI_SPEND_CHECK_EVERY`, default 30, minimum 1).
- Cloud-save limit is soft across servers: writes inside one share period can pass it.
- `cpu::percent` can be above 100 (threads add up).

## Tests

- `backend/tests/e2e/billing.py` (sets `ANSEKAI_SPEND_CHECK_EVERY`, fills `plugin_usage`, checks the overage limit and the weekly charge).
- `backend/tests/e2e/network.py` (`test_quotas`: rows of nobody and of a server that was taken out count for nothing, those of a member do).
- `backend/tests/e2e/usage.py` (`test_costs`: days, services, the runs of the plan, deleted games, a loop beside a room; `test_costs_nodes`: games on another server, one that is away, tickets).
- `backend/tests/e2e/security.py` and `backend/tests/e2e/__main__.py` touch it.
- No unit test file for this module was found (unclear: none outside `tests/e2e`).

## How to add or change

- **What a mail costs:** only one over an address of ours (`kDollarsPerThousandMails`). The home of the game counts it, once the main said that it went out and that is written down. Codes of a game above its overage limit still go out, and they don't count.
- **New priced resource** (`add_mail` is the newest one and shows every place): price constant; field in `Traffic`, `Month` (and `operator+`), `Costs`; `costs_of`; a `Meter::add_x` and the put-back block and upsert in `flush`; a new migration (never edit old ones); update the `ANSEKAI_MONTH_*` macros and `month_from` together; `remote_month` and `tell_months` if nodes must share it; JSON of `game_usage`; the days (`numbers_of`, `parts_of`, `services_json` in `costs.cpp`, the same order as `ANSEKAI_DAY_COLUMNS`).
- **Change a price:** edit the constant in `usage.hpp` and the words of the same price in `factsOf` of `frontend/src/lib/costs.ts`. The Home page of a game reads `prices` from its route and follows.
- **Change overage sharing or limits:** `check_limits` in `spend.cpp`. New rule fields: `parse_rules` and `SpendRules`.
- **Count CPU for new work:** `ansekai::usage::cpu::Scope cpu(game_id);` at the start (or no game, then `charge(game_id)`).
- **Count an event from another module:** call `ansekai::usage::meter().add_*`.
- **Add a changelog line** under Unreleased in `CHANGELOG.md`.
