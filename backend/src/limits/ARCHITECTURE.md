# limits: architecture

Ansekai is a game backend. Game owners turn on "modules" (features) for a game. This module (`ansekai::limits`) decides if one request may pass a module: IP allow/block lists plus a request rate limiter. Detailed per-function notes: [part-1](../../../guide/en/backend-limits/part-1.md). Index: [README](../../../guide/en/backend-limits/README.md).

## Parts and how they talk

```
 parse_policy --(read_number, read_networks)--> Policy
                                   |
 Limiter::check(owner, policy, ip, now)
     |-- address_allowed --> network_contains --> parse_network, parse_address, same_prefix
     |-- counted_source  --> parse_address
     '-- per rule: check_rule(key, rule, now) --> make_room (only when a shard is full)
 Limiter::give_back(owner, policy, ip, now)   (takes a counted request back)

 Guesses::take(account, ip) --> Limiter::check with one_, then all_, then few_
 Guesses::give_back(account, ip, try) --> Limiter::give_back
```

- Public header: `backend/include/ansekai/limits/limits.hpp` (`Clock`, `Scope`, `Rule`, `Policy`, `Verdict`, `parse_policy`, `valid_network`, `network_contains`, `address_allowed`, `Limiter`, `Guesses`, `source_of`, `line_of`).
- Implementation: `limits.cpp` (private helpers in anonymous namespaces).
- Callers: `players/routes.cpp` (module gate, email check, wrong passwords of players), `auth/routes.cpp` (`too_many_sign_ups`, wrong passwords in `guesses`), `auth/second_factor.cpp` (wrong codes of the admin in `admin_guesses`), `site/site.cpp` (site limit), `mcp/mcp.cpp` (calls of an address to `/mcp/docs`), `worlds/routes.cpp` (uploads of a game in an hour), `billing/billing.cpp` (calls of an account to Paddle in an hour), `games/routes.cpp` (validates with `parse_policy` on save). `games/modules.cpp` (`set_module_limits`) stores the JSON text in `game_modules.limits`; `players/players.cpp` reads it. `core/places.cpp`, `http/server.cpp`, `link/server.cpp`, `link/sessions.cpp` and `webtransport/server.cpp` ask `source_of` for whom a connection, a session or a job counts.

## Main data flows

Saving a policy:
```
owner PUT limits -> parse_policy(json) -> nullopt? -> 400 invalid_limits
                                       -> ok      -> set_module_limits (database)
```

One player request:
```
request(ip) -> parse_policy(stored text) -> Limiter::check
  address_allowed? no -> {403, ip_blocked}   (not counted)
  source = counted_source(ip)  (IPv6 -> /64)
  each rule: key "owner|source-or-*|window|max|block" -> check_rule
       blocked_until in future -> 429
       bucket roll-over, seen = previous*(1-into) + current
       seen+1 > max -> 429 (and set blocked_until if block_seconds>0)
       else current++ -> ok
  result = refused verdict with largest retry_after, or status 0
```

One password try of an account (`Guesses`):
```
take(account, ip)   before the password is checked
  one_ (tries of this address) full?      -> wait
  all_ (tries of every address) has room? -> go on
  few_ (each address, once all_ is full)  -> go on, or wait
password right -> give_back(account, ip, try)   only wrong ones stay counted
```

## State and where it lives

- Memory only: `Limiter::shards_` (16 shards, each a mutex plus `unordered_map<string, Counter>`) and `seed_` (random salt).
- Each caller owns its own `static Limiter` or `static Guesses` (which holds one `Limiter`), so counters of callers never mix.
- Database: only the policy text (`game_modules.limits`), owned by `games`, not by this module.
- Files: none. Everything is lost on restart.

## Threads and locks

- `check_rule` takes one shard mutex (`std::scoped_lock`) for the whole counter update. Shard = hash of `seed_ + key` modulo 16.
- `check` itself holds no lock; it runs rules one by one, so two rules are not atomic together.
- `make_room` and the old-counter sweep run under the shard lock and cost O(n) on that shard.
- `Limiter` is not copyable or movable (it has mutexes).
- Policy parsing and network matching are pure functions, no shared state.

## How it fails and recovers

- Bad policy JSON: `parse_policy` returns `nullopt`; the save route answers 400. `players/routes.cpp` uses an empty `Policy{}` (no limits) when parsing fails.
- Memory attack: a shard holds at most `kMaxCounters`. When full, counters older than `kCounterLife` go; if still full, `make_room` drops `kMadeRoom` entries, unblocked and oldest first, so blocked keys survive a flood.
- Restart: counters reset; no recovery needed.
- Clock: `steady_clock`, so date changes do not matter.
- Garbage IP text: an unparsable IP is counted under its own text; with a non-empty allow list it is refused.

## Security boundaries

- Trusts: the `ip` string from the caller (the caller must pass the real peer address) and the `owner` string.
- Checks: every number in a policy is range-checked (`kMaxRules`, `kMaxNetworks`, `kMaxWindow`, `kMaxBlock`, `kMaxRequests`); networks must parse.
- IPv6 grouped by /64 so a bot cannot dodge counting by changing address; `line_of` gives the /48 of a whole line for limits that need it wider; `seed_` stops an attacker from aiming keys at one shard.

## Performance limits

- Per request: one hash, one short lock per rule; sweeps only when a shard is full.
- Worst case memory: 16 x `kMaxCounters` = 3.2 million counters.
- Rules per policy: at most 10; networks: 100 per list, matched linearly.

## How it is tested

`backend/tests/limits_test.cpp` (registered in `backend/tests/CMakeLists.txt` as `limits_test`). Functions, run from `main`: `networks_match`, `bad_policies_are_refused`, `block_time_is_kept`, `scopes_count_differently`, `games_do_not_share_counts`, `the_window_slides`, `lists_win_over_rules`, `a_flood_keeps_blocks`, `guesses_count_the_wrong_ones`, `lines_are_wide`. Tests pass a fake `now` to control time.

## How to add or change

1. New rule field: add it at the end of `Rule` with a default, read it in `parse_policy` with `read_number`, use it in `check_rule`, add it to the key in `counter_key`. Callers build `Rule` by brace order.
2. Change a limit: edit the `k...` constant in `limits.cpp`; update panel text and docs that quote it.
3. New scope: add to `Scope`, accept the string in `parse_policy`, handle in the key building.
4. Limit a new route: keep a `static ansekai::limits::Limiter`, build a `Policy`, call `check(owner, policy, ip)`, answer with `status`, `code`, `retry_after` when status is not 0.
5. IPv6 grouping: edit `counted_source`.
6. Count wrong tries: keep a `static ansekai::limits::Guesses`, `take` before the check, `give_back` when it was right.
7. Add a test function in `limits_test.cpp` and call it from `main`.
