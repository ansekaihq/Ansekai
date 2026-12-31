# backend-usage: module index

## What this module is

Ansekai is a game backend. Developers put their games on it and players play them. (Tsunagi is the io_uring network engine under it. Kura is the object store. Kumi is the visual/Luau scripting.) Every game uses resources: database reads and writes, plugin runs (a plugin is a Luau script that runs on the server), loops (a loop is a script that runs again and again on a timer), rooms (live play sessions), files, cache, and mails from an address of ours.

The `usage` module counts that use, turns it into dollars, and enforces limits. It has four jobs:

1. **Meter.** Count what each game used, in memory, and write the counts to PostgreSQL every few seconds.
2. **Spend rules and limits.** Compare the month's use with the spending rules the main server sends. A game over its limit is "blocked". Its loops and rooms can be stopped.
3. **Cloud save limits across servers.** Servers tell each other, through ScyllaDB or over the main, how many bytes an account keeps, so each one knows how much room is left in the plan.
4. **CPU accounting.** Measure real thread CPU time per game and give a CPU percent.

It also has two HTTP routes for the panel: `GET /api/game/usage` gives the usage, bill and a month-end estimate of one game, `GET /api/costs` what every game of an account cost, by day and by service.

## Where it sits

Vocabulary: "main" is the central server (billing, mail). A "node" is an extra server. "Home" is the server a game lives on.

- **Called by:** `players`, `plugins`, `loops`, `rooms`, `storage`, `realtime`, `cache`, `content`, `data`, `game_mail` (to count use, ask `over_limit`, or ask `fits_plan`); `billing` (`month_spend`, `standing_of`, `rules_of`, `region_multiplier`); `games` and `site/observe.cpp`; `main.cpp` (starts the sharing thread, flushes the meter, adds the route).
- **Calls:** `db` (PostgreSQL), `scylla` (the replicated database), `network` (member keys, gossip), `cache` (disk bytes), `loops` (`stop_game`, live loop state), `mail` (overage mail), `metrics`, `auth`, `games`.

## File map

| File | What it holds | Where in the part |
|---|---|---|
| `include/ansekai/usage/cpu.hpp` | `cpu::Scope`, `thread_micros`, `charge`, `percent` | [cpu.hpp](part-1.md#ansekaibackendincludeansekaiusagecpuhpp--header-of-the-cpu-time-counter) |
| `include/ansekai/usage/spend.hpp` | `SpendRules`, `Standing`, `over_limit`, `check_limits` | [spend.hpp](part-1.md#ansekaibackendincludeansekaiusagespendhpp--header-of-spending-rules-and-limits) |
| `include/ansekai/usage/usage.hpp` | prices, `Traffic`, `Meter`, `MonthSpend`, `fits_plan`, `AccountBytes`, `share`, `add_routes` | [usage.hpp](part-1.md#ansekaibackendincludeansekaiusageusagehpp--header-of-the-meter-prices-cloud-save-limits-and-route) |
| `src/usage/cpu.cpp` | one-second CPU windows per game | [cpu.cpp](part-1.md#ansekaibackendsrcusagecpucpp--implementation-of-the-cpu-time-counter) |
| `src/usage/spend.cpp` | rules parser, `check_limits`, blocked/stopped sets, overage mail | [spend.cpp](part-1.md#ansekaibackendsrcusagespendcpp--rules-parser-standing-and-limit-checker) |
| `src/usage/accounts.cpp` | sharing of saves and monthly totals between servers, who is over its plan, the `share` thread | [accounts.cpp](part-1.md#ansekaibackendsrcusageaccountscpp--cloud-save-sharing-between-servers) |
| `src/usage/shared.cpp`, `include/ansekai/usage/shared.hpp` | signed rows between servers: `tell`, `heard`, `from_before` | [shared.cpp](part-1.md#ansekaibackendsrcusagesharedcpp-and-sharedhpp--signed-rows-between-servers) |
| `src/usage/member_store.cpp`, `include/ansekai/usage/member_store.hpp` | the same rows over the main in a network without ScyllaDB, `POST /api/network/usage`, what waits for the admin | [member_store.cpp](part-1.md#ansekaibackendsrcusagemember_storecpp-and-member_storehpp--the-rows-over-the-main) |
| `src/usage/brake.cpp`, `include/ansekai/usage/brake.hpp` | how much use a server may tell | [brake.cpp](part-1.md#ansekaibackendsrcusagebrakecpp-and-brakehpp--how-much-use-a-server-may-tell) |
| `src/usage/costs.cpp`, `include/ansekai/usage/costs.hpp` | the page Costs: days, services, `paid_runs`, `GET /api/costs` | [costs.cpp](part-1.md#ansekaibackendsrcusagecostscpp-and-costshpp--the-page-costs) |
| `src/usage/usage.cpp` | `Meter`, bill math, `month_spend`, `fits_plan`, the usage route | [usage.cpp](part-1.md#ansekaibackendsrcusageusagecpp--meter-bill-math-and-the-usage-route) |

Other sections of the part: [how it works](part-1.md#how-it-works-from-start-to-finish), [settings and constants](part-1.md#settings-constants-and-limits), [things that bite](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it). The design of the whole module is in [ARCHITECTURE.md](../../../backend/src/usage/ARCHITECTURE.md).

## Key concepts

- **Meter:** in-memory per-game counters, flushed to PostgreSQL.
- **Month spend:** local rows + unflushed counts + the signed totals of other nodes, priced in dollars.
- **Credit / account limit / game limit / hard limit:** the plan pays the credit. Above it, overage is limited per account and per game. The hard limit also stops running loops and rooms.
- **Blocked set / stopped set:** games over their limit, and games whose loops and rooms were stopped.
- **Soft cloud-save limit:** servers see each other's numbers only every few seconds, so the limit can be passed a little.
- **cpu::Scope:** RAII object that counts thread CPU time for a game.

## Reading order for a newcomer

1. "What this module is" above.
2. The part's [how it works](part-1.md#how-it-works-from-start-to-finish) diagram.
3. [usage.hpp](part-1.md#ansekaibackendincludeansekaiusageusagehpp--header-of-the-meter-prices-cloud-save-limits-and-route) then [usage.cpp](part-1.md#ansekaibackendsrcusageusagecpp--meter-bill-math-and-the-usage-route).
4. [spend.cpp](part-1.md#ansekaibackendsrcusagespendcpp--rules-parser-standing-and-limit-checker).
5. [accounts.cpp](part-1.md#ansekaibackendsrcusageaccountscpp--cloud-save-sharing-between-servers).
6. [cpu.cpp](part-1.md#ansekaibackendsrcusagecpucpp--implementation-of-the-cpu-time-counter).
7. [Things that bite](part-1.md#things-that-bite), then [ARCHITECTURE.md](../../../backend/src/usage/ARCHITECTURE.md).
