# backend-limits: module index

## What this module is

Ansekai is a game backend: game developers turn on "modules" (one feature each, like players, rooms or storage) for their game. The `limits` module is the small gate in front of those modules. It answers one question for every request: "may this client come in right now?"

It does three things:
- It checks the client's IP address against an allow list and a block list.
- It counts requests and says "too many" when a client is too fast (a rate limiter).
- It counts wrong passwords and codes of accounts (`Guesses`), for the panel, the players of a game and the second step of the admin.

Everything lives in memory. Nothing is written to the database or disk, and counters are lost on restart. It is safe to call from many threads.

Words used here:
- **Ansekai**: the whole game backend product.
- **module**: one feature of a game that the owner turns on.
- **policy**: the rules of one module (rate rules plus allow/block networks), saved as JSON.
- **Verdict**: the answer of a check: status 0 means go on; 403 or 429 means refuse.

## Where it sits

```
game owner saves limits (games/routes.cpp -> games/modules.cpp: set_module_limits)
        |  parse_policy must accept it, else 400 invalid_limits
        v
 database: game_modules.limits (JSON text)
        |
 players/routes.cpp  (reads it through players/players.cpp / games/modules.cpp)
        |  parse_policy, then Limiter::check
 auth/routes.cpp     (sign ups: fixed policy; wrong passwords: Guesses)
 auth/second_factor.cpp, players/routes.cpp  (wrong codes and passwords: Guesses)
 site/site.cpp       (site-wide limit, fixed policy)
 mcp/mcp.cpp         (calls of an address to /mcp/docs, fixed policy)
        v
 limits::Limiter  ->  address_allowed, counted_source, check_rule
```

Who calls it: `players/routes.cpp`, `auth/routes.cpp`, `auth/second_factor.cpp`, `site/site.cpp`, `mcp/mcp.cpp`, `worlds/routes.cpp`, `billing/billing.cpp`, `games/routes.cpp`; `core/places.cpp`, `http/server.cpp`, `link/` and `webtransport/server.cpp` only ask `source_of`. What it calls: only the C library (`inet_pton`, `inet_ntop`) and nlohmann json. It calls no other Ansekai module.

## Files

| File | What it holds | Where to read |
|---|---|---|
| `backend/include/ansekai/limits/limits.hpp` | `Clock`, `Scope`, `Rule`, `Policy`, `Verdict`, public functions, `Limiter`, `Guesses`, `source_of`, `line_of` | [part-1](part-1.md#ansekaibackendincludeansekailimitslimitshpp--public-types-and-function-declarations) |
| `backend/src/limits/limits.cpp` | constants, IP and network parsing, `parse_policy`, `address_allowed`, the counters (`check_rule`, `make_room`), `Limiter::check`, `Limiter::give_back`, `Guesses`, `source_of`, `line_of` | [part-1](part-1.md#ansekaibackendsrclimitslimitscpp--the-implementation) |
| `backend/tests/limits_test.cpp` | 10 test functions | [ARCHITECTURE](../../../backend/src/limits/ARCHITECTURE.md#how-it-is-tested) |

Other anchors in part-1: [constants and limits table](part-1.md#settings-constants-and-limits), [things that bite](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it).

## Key concepts

- **Rule**: "more than `max_requests` in `window_seconds` blocks for `block_seconds`".
- **Scope**: `SameIp` counts each address alone; `AnyIp` counts all addresses together.
- **Sliding window**: two time buckets; the old bucket counts less as time passes.
- **Block**: after a limit is hit, the key stays refused for `block_seconds`.
- **IPv6 /64**: a `SameIp` rule counts all addresses of one /64 together, and so does `source_of` for connections, sessions and lanes.
- **Guesses**: wrong tries of an account. A try is taken before the check, a right one is given back. An address waits after its own wrong tries; once the account got many from everywhere, each address has only a few.
- **Line**: what one customer of a provider may have, a /48 of IPv6 (`line_of`).
- **Shards**: 16 separate tables, each with its own lock.
- **Allow/block lists**: block wins; an empty allow list allows everyone.

## Reading order for a newcomer

1. This file.
2. [part-1](part-1.md): "What this part is" and "How it works from start to finish".
3. [ARCHITECTURE](../../../backend/src/limits/ARCHITECTURE.md) for state, locks and failure.
4. `limits_test.cpp`: the tests show real examples.
5. The function entries in part-1 when you need detail.
