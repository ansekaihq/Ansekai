# backend-limits — part 1: rate limiter and IP allow/block lists

## What this part is

Ansekai is a game backend. Game developers turn on "modules" for their game (a module is one feature of a game, like players, rooms or storage). Each module can have a "policy": how many requests a client may make, and which IP addresses may use it. This part is the code that reads such a policy and enforces it. It has two files: the header `limits.hpp` and `limits.cpp`. Both are in the namespace `ansekai::limits`.

There are five jobs:
1. Parse a policy from JSON and check every number (`parse_policy`).
2. Check if an IP address is inside a network such as `10.0.0.0/8` (`network_contains`, `valid_network`).
3. Decide if an address may reach a module at all (`address_allowed`).
4. Count requests and say "go on" or "too many" (`Limiter::check`).
5. Count wrong passwords and codes of accounts (`Guesses`).

The Limiter lives in memory only. Nothing is written to the database or to disk. It is safe to call from many threads. The result of a check is a `Verdict`: status 0 means go on, otherwise an HTTP status (403 or 429), a short error code and a retry-after time in seconds.

## How it works from start to finish

```
game owner saves limits JSON (games/routes.cpp)
        |  parse_policy(json) must succeed, else 400 invalid_limits
        v
   stored as text in the module row of the database
        |
player request (players/routes.cpp)
        |  parse_policy(json::parse(access.limits))
        v
 Limiter::check(owner, policy, ip)
   1. address_allowed?  no -> 403 ip_blocked
   2. source = counted_source(ip)   (IPv6 -> its /64)
   3. for each rule:
        key = owner|source-or-*|window|max|block
        check_rule(key, rule)  -> locks one of 16 shards
   4. return the verdict with the longest retry_after
```

Inside `check_rule` the counter uses a sliding window made of two fixed time buckets (the current one and the previous one). The count is `previous * (1 - how far we are into the current bucket) + current`. If that count plus this request goes over `max_requests`, the request is refused. If the rule has `block_seconds > 0`, the key is also blocked for that long.

Other callers use the same class with hard-coded policies: the sign-up limit in `auth/routes.cpp` (`too_many_sign_ups`), the site-wide limit in `site/site.cpp` (`limited`), the calls of an address to `/mcp/docs` in `mcp/mcp.cpp` (`handle_docs`), and in `players/routes.cpp` the email-check limit and the wrong passwords of one address in a game. Each of them keeps its own static `Limiter`.

Wrong passwords go through `Guesses`: the panel (`auth/routes.cpp`), the second step of the admin (`auth/second_factor.cpp`) and the players (`players/routes.cpp`) each keep a static one.

## Files

### `Ansekai/backend/include/ansekai/limits/limits.hpp` — public types and function declarations

The header includes only what it needs. It forward-declares nlohmann json (`json_fwd.hpp`) so users of the header do not pull the whole JSON library.

#### `using Clock = std::chrono::steady_clock`
The clock used everywhere in this module. A steady clock never goes backwards, so changes of the system date cannot break counters. Callers can pass their own `now` (the tests do this to fake time).

#### `enum class Scope { SameIp, AnyIp }`
Whom a rule counts. `SameIp`: every address has its own count. `AnyIp`: all addresses share one count. In JSON these are written `"ip"` and `"any"`.

#### `struct Rule`
Fields: `scope`, `window_seconds`, `max_requests`, `block_seconds`. Meaning: more than `max_requests` in `window_seconds` blocks for `block_seconds`. If `block_seconds` is zero, the client is only refused until the count drops (no extra block). Used by `parse_policy` (fills it) and `Limiter::check` (reads it). Other modules also build `Rule` objects by hand with brace initialization, in this field order.

#### `struct Policy`
Fields: `rules` (list of Rule), `allow` (list of network strings), `block` (list of network strings). An empty `allow` means every address is allowed. A default `Policy{}` means "no rules, everyone allowed", so it never limits anything. `players/routes.cpp` uses this default when the stored JSON is not valid.

#### `struct Verdict`
Fields: `status` (int, 0 = request can go on), `code` (a `const char*` such as `"rate_limited"` or `"ip_blocked"`, default empty string), `retry_after` (seconds, default 0). The `code` points to string literals, so it never dangles.

#### `std::optional<Policy> parse_policy(const nlohmann::json &value)`
Declared here, defined in `limits.cpp`. Returns an empty optional if anything is out of range.

#### `bool network_contains(std::string_view network, std::string_view ip)`
Is the address inside the network. The network can be CIDR (`10.0.0.0/8`, `2001:db8::/32`) or one address.

#### `bool valid_network(std::string_view network)`
Is the text a valid network.

#### `bool address_allowed(const Policy &policy, std::string_view ip)`
Is the address allowed to reach a module (block list first, then allow list).

#### `class Limiter`
Counts requests of all games. Safe for all threads. Public: constructor `Limiter()`, `check(...)` and `give_back(...)`. Private: struct `Counter`, struct `Shard`, the methods `check_rule` and `shard_of`, the string `seed_` and an array of 16 `Shard`s.

- `Counter` holds: `bucket` (which time bucket number the counter is in), `current` (requests in this bucket), `previous` (requests in the last bucket), `blocked_until` (time until which the key is blocked), `last_seen` (last time it was touched, used for cleaning).
- `Shard` holds one mutex and one `unordered_map<string, Counter>`. Sharding means 16 locks instead of one, so threads rarely wait for each other.
- `seed_` is random for each limiter, so nobody can pick keys that all land in one shard.

`Limiter` has a mutex inside, so it cannot be copied or moved. That is why callers keep it as a `static` local or a member.

#### `class Guesses`
Wrong passwords of accounts. Constructor `Guesses(window_seconds, from_one, from_all, few)`, methods `take` and `give_back`. Private: one `Limiter` and three `Policy` objects, `one_`, `all_` and `few_`. A try is taken before the password is checked, so tries sent at once each count, and a right one is given back. One address waits after its own wrong tries. Once an account got many from everywhere, every address has only a few: guessing from many addresses gets slow, and the owner still has the tries of its own address, nobody can lock it out.

#### `struct Guesses::Try`
What `take` returns and `give_back` needs: `wait` (seconds this address waits before its next try, 0 when it may try now) and `few` (the try came out of the few an address has once the account got many wrong ones).

#### `std::string source_of(std::string_view ip)`
Whom a count of one address belongs to: an IPv4 address is itself, an IPv6 line has a whole /64. Other modules count with it what isn't a rule of a policy: connections, sessions and lanes.

#### `std::string line_of(std::string_view ip)`
The line an address belongs to, wider than what one count covers: a provider gives an IPv6 customer up to a /48, that is 65536 networks of a /64 that each count alone.

### `Ansekai/backend/src/limits/limits.cpp` — the implementation

The file starts with `using` lines and constants. Then an anonymous namespace with private helpers, then the public functions, then another anonymous namespace with `counter_key` and `make_room`, then the methods of `Limiter` and `Guesses` and `line_of`.

#### Constants (file level)
- `kMaxRules` = 10: most rules in one policy.
- `kMaxNetworks` = 100: most entries in `allow` and also in `block`.
- `kMaxWindow` = 7 days in seconds.
- `kMaxBlock` = 30 days in seconds.
- `kMaxRequests` = 1,000,000.
- `kMaxCounters` = 200,000: most counters in one shard. Stops an attacker with many addresses from filling memory.
- `kMadeRoom` = `kMaxCounters / 8`: how many counters a full shard throws away at once.
- `kCounterLife` = 1 hour: a counter not seen for an hour may be removed when the shard is full.

#### `struct Address` (private)
Holds `family` (`AF_INET` or `AF_INET6`) and 16 `bytes`. IPv4 uses the first 4 bytes.

#### `parse_address(std::string_view text)` (private)
Turns text into an `Address` with `inet_pton`. Tries IPv4 first, then IPv6. Returns `nullopt` if neither works. Special case: an IPv6 address of the form `::ffff:a.b.c.d` (an IPv4 client on a dual-stack socket) is turned into a plain IPv4 address by moving the last 4 bytes to the front and setting family to `AF_INET`. This way `1.2.3.0/24` matches `::ffff:1.2.3.9`. It copies the text into a `std::string` because `inet_pton` needs a null-terminated string. Called by `counted_source`, `parse_network`, `network_contains`.

#### `counted_source(std::string_view ip)` (private)
Gives the text that a counter belongs to. Not a valid IP: returns the text unchanged. IPv4: the normal text. IPv6: the last 8 bytes are zeroed and `/64` is added. Why: one home line usually gets a whole /64, so a bot could change its address on every try and never be counted. Example: `2001:db8:1:2:aaaa::5` becomes `2001:db8:1:2::/64`. Called by `Limiter::check`, `Limiter::give_back` and `source_of`.

#### `struct Network` (private)
An `Address` plus a `prefix` length in bits.

#### `parse_network(std::string_view text)` (private)
Splits at `/`. The left side must be a valid address. No slash means a single address (prefix 32 or 128). The right side is read with `from_chars`; it must be non-empty, fully numeric, and between 0 and 32 (IPv4) or 128 (IPv6). Otherwise `nullopt`. Note: an IPv4-mapped IPv6 network such as `::ffff:1.2.3.0/120` is turned into IPv4 by `parse_address`, but the prefix is then checked against 32 (unclear: whether that is intended for mapped networks with a long prefix; such a prefix above 32 is simply rejected).

#### `same_prefix(const Address &first, const Address &second, int prefix)` (private)
Compares the first `prefix` bits. Compares whole bytes with `memcmp`, then the leftover bits with a mask. Prefix 0 matches everything. It does not check the families; the caller does.

#### `read_number(const json &rule, const char *name, int low, int high, int &out)` (private)
Reads one integer field from a rule object. Fails (returns false) if the field is missing, not an integer (a float like `5.5` fails), or outside `low..high`. On success writes into `out`.

#### `read_networks(const json &value, const char *name, std::vector<std::string> &out)` (private)
Reads the `allow` or `block` list. Missing field is fine (true). Present but not an array, or longer than `kMaxNetworks`, fails. Every item must be a string and pass `valid_network`. Valid items are appended to `out`.

#### `seconds_until(Clock::time_point now, Clock::time_point moment)` (private)
Seconds from `now` to `moment`, rounded up to a whole number. Used for the retry time of an active block.

#### `parse_policy(const json &value)` (public)
Input must be a JSON object, else `nullopt`. Optional `rules`: must be an array of at most 10 objects. Each rule needs:
- `scope`: the string `"ip"` or `"any"`.
- `windowSeconds`: integer 1 to `kMaxWindow`.
- `maxRequests`: integer 1 to `kMaxRequests`.
- `blockSeconds`: integer 0 to `kMaxBlock`.
Then optional `allow` and `block` network arrays. Any problem returns `nullopt` (the caller sends 400 `invalid_limits`). An empty object `{}` is a valid policy that limits nothing. Unknown extra fields are ignored. Callers: `games/routes.cpp` (when the owner saves limits, only validates) and `players/routes.cpp` (every request, parses the stored text).

Tiny example:
```json
{"rules":[{"scope":"ip","windowSeconds":60,"maxRequests":30,"blockSeconds":300}],
 "allow":["10.0.0.0/8"], "block":["10.1.2.3"]}
```
One address may send 30 requests per minute; the 31st blocks it for 5 minutes. Only 10.x.x.x may come, except 10.1.2.3.

#### `valid_network(std::string_view network)` (public)
True if `parse_network` succeeds. Used by `read_networks`.

#### `network_contains(std::string_view network, std::string_view ip)` (public)
Parses both. True only if both parse, they have the same family, and `same_prefix` is true. An IPv4 network never matches an IPv6 address (except mapped ones, which became IPv4). Garbage input gives false. Note that a bad network in `block` therefore blocks nobody; but `parse_policy` rejects bad networks, so this cannot be saved.

#### `address_allowed(const Policy &policy, std::string_view ip)` (public)
Block list wins: any match in `block` returns false. Then, if `allow` is empty, true; otherwise true only if some `allow` entry matches. Side effect: none. Edge case: with a non-empty `allow` list, an unparsable IP is not allowed; with an empty `allow` list and no block match, even an unparsable IP passes.

#### `counter_key(std::string_view owner, const Rule &rule, std::string_view source)` (private)
The key a counter lives under: `owner|source-or-*|window|max|block`, `*` for an `AnyIp` rule. `Limiter::check` and `Limiter::give_back` build it the same way.

#### `make_room(Counters &counters, Clock::time_point now)` (private template)
Called when a shard is still full after removing old counters. It builds a list of (is-blocked, last_seen) for every counter, uses `nth_element` to find the `kMadeRoom` smallest entries, and erases them. Ordering: not-blocked sorts before blocked (false < true), then oldest `last_seen` first. So the not-blocked and oldest go first, and a block goes last. Why: a flood of new addresses must not wipe the count of someone who is guessing and is currently blocked. Cost: O(n) on a full shard while holding the shard lock.

#### `Limiter::Limiter()`
Fills `seed_` with 16 random bytes (4 times a `std::random_device` value). Used as a salt in shard selection.

#### `Limiter::shard_of(const std::string &key)` (private)
The shard a key lives in: hash of `seed_ + key` modulo 16.

#### `Limiter::check_rule(const std::string &key, const Rule &rule, Clock::time_point now)` (private)
Counts one request against one rule for one key. Steps:
1. Pick the shard with `shard_of`. Lock its mutex.
2. If the shard holds `kMaxCounters` or more: erase counters not seen for more than `kCounterLife`; if still full, call `make_room`. A quiet server never cleans.
3. Find or create the counter, set `last_seen = now`. (Creating happens even for a request that is then refused.)
4. If `blocked_until > now`: return 429 `rate_limited` with the remaining seconds.
5. Compute the bucket number `floor(seconds_since_clock_start / window)` and how far we are in it (`into_bucket`, 0 to 1). If the bucket changed: `previous` becomes the old `current` only if the new bucket is exactly the next one, otherwise 0; `current` becomes 0.
6. `seen = previous * (1 - into_bucket) + current`. If `seen + 1 > max_requests`: if `block_seconds > 0`, set `blocked_until` and return 429 with `retry_after = block_seconds`; otherwise return 429 with retry_after equal to the time left in the bucket, at least 1.
7. Otherwise `current += 1` and return the empty Verdict (status 0).
Refused requests are not counted. Note: the bucket is based on `now.time_since_epoch()` of the steady clock (time since boot on Linux), so bucket edges are the same for every key.

#### `Limiter::check(std::string_view owner, const Policy &policy, std::string_view ip, Clock::time_point now)`
The public entry. `owner` says which module of which game (for example `gameId|module`, `gameId|email`, `signup`, `site` or `site:auth`). Steps: if `address_allowed` is false, return `{403, "ip_blocked", 0}` without counting. Otherwise compute `counted_source(ip)`. For every rule build the key with `counter_key` and call `check_rule`. Every rule is always checked and counted, even if an earlier one refused. The verdict returned is the refused one with the largest `retry_after` (a later one wins only if strictly larger). No rules means status 0. The default `now` is `Clock::now()`.
Because the key includes window, max and block, changing a rule in the policy starts a fresh counter; old counters die by the cleanup.
Callers: `players/routes.cpp` (module gate, the email check, and `login` for the wrong passwords of an address), `auth/routes.cpp` (`too_many_sign_ups`), `site/site.cpp` (`limited`), `mcp/mcp.cpp` (`handle_docs`), `worlds/routes.cpp` (`keep_upload`), `billing/billing.cpp` (`may_call`), `Guesses::take`.

#### `Limiter::give_back(std::string_view owner, const Policy &policy, std::string_view ip, Clock::time_point now)`
Takes back a request that `check` counted and that turned out not to count: for every rule it finds the counter under its shard lock and lowers `current` by one. A request that was counted in the bucket before this one stays, it runs out by itself. A block isn't lifted. Callers: `Guesses::give_back`, `players/routes.cpp` (`login`).

#### `Guesses::Guesses(int window_seconds, int from_one, int from_all, int few)`
Fills the three policies: `one_` is `from_one` tries per address and a wait of one window after that, `all_` is `from_all` tries of all addresses together without a block, `few_` is `few` tries per address and again a wait of one window.

#### `Guesses::take(std::string_view account, std::string_view ip, Clock::time_point now)`
Takes a try. First `one_`: refused means `wait` is its `retry_after`. Then `all_`: while the account has room, the try is free to go. Without room the address uses `few_`, and `few` is true. The three count under `one|account`, `all|account` and `few|account`. Callers: `too_many_logins` in `auth/routes.cpp`, `take_try` in `auth/second_factor.cpp`, `login` in `players/routes.cpp`.

#### `Guesses::give_back(std::string_view account, std::string_view ip, const Try &taken, Clock::time_point now)`
The password was right. The try comes back in `one_`, and in `few_` or `all_`, whichever it came out of: the wrong ones of strangers stay counted when the owner signs in.

#### `source_of(std::string_view ip)` (public)
`counted_source` for the rest of the backend. Callers: `core::Places::take` (`core/places.cpp`), `lane_of` in `http/server.cpp` and `webtransport/server.cpp`, `run_message` in `link/server.cpp` and `SessionTable::create` in `link/sessions.cpp`.

#### `line_of(std::string_view ip)` (public)
IPv4 or a text that isn't an address: unchanged. IPv6: the first 48 bits, the rest is zeroed (`2001:db8:1:2::5` becomes `2001:db8:1::`). Caller: `too_many_sign_ups` in `auth/routes.cpp`.

The tests are in `Ansekai/backend/tests/limits_test.cpp` (outside this chunk).

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMaxRules` | 10 | Rules per policy |
| `kMaxNetworks` | 100 | Entries in `allow`, and in `block` |
| `kMaxWindow` | 604800 (7 days) | Largest `windowSeconds` |
| `kMaxBlock` | 2592000 (30 days) | Largest `blockSeconds` |
| `kMaxRequests` | 1000000 | Largest `maxRequests` |
| `kMaxCounters` | 200000 | Counters per shard (16 shards, so 3.2M total at most) |
| `kMadeRoom` | 25000 | Counters dropped when a shard is full and has no old ones |
| `kCounterLife` | 1 hour | Age after which a counter is dropped when the shard is full |
| shard count | 16 | `std::array<Shard, 16>` in `Limiter` |
| JSON `scope` | `"ip"` / `"any"` | `SameIp` / `AnyIp` |
| JSON `windowSeconds` | 1..604800 | Window length |
| JSON `maxRequests` | 1..1000000 | Allowed requests in the window |
| JSON `blockSeconds` | 0..2592000 | Block length; 0 means refuse only until the count drops |
| Verdict codes | `rate_limited` (429), `ip_blocked` (403) | What clients see |

## Things that bite

- Order of the checks: `address_allowed` runs first, so a blocked address returns 403 and is never counted.
- Every rule is counted for every request, even when another rule already refused. Refused requests are not added to the count, but they extend nothing unless a block is set.
- IPv6 clients are counted by /64 for `SameIp` rules. Two users on the same /64 share a count. IPv4 uses the exact address.
- Allow/block networks match on the exact address (IPv6 is not widened to /64 there).
- Cleaning only happens when a shard is full. Memory grows until then (bounded by `kMaxCounters` per shard).
- The key contains owner text with `|` separators. Players use `gameId|module`, wrong passwords use `one|`, `all|` or `few|` in front of the account.
- `Verdict::code` is a raw `const char*`; only assign string literals to it.
- `make_room` runs under the shard lock and is O(n); this is rare by design.
- `players/routes.cpp` silently uses an empty policy (no limits) if the stored JSON parses as JSON but fails `parse_policy`; validation on save is what protects you. (It calls `json::parse` on the stored text without a visible guard there, so text that is not JSON at all would throw instead; unclear: whether the caller catches it.)
- The retry time is measured on the steady clock, not wall time; the tests pass a fake `now`.
- A place that uses `Guesses` calls `take` before the password is checked and `give_back` with the same `Try` when it was right; without the second call every sign-in counts as a wrong one.
- Each caller owns its own `Limiter`, so counters of different callers never mix, and counters are lost on restart.
- `parse_policy` accepts `{}` and `rules: []`: that means "no limit".

## How to change it

1. Add a new field to a rule (for example a cost per request): add the field to `Rule` in `limits.hpp`, read it in `parse_policy` with `read_number` (with a new `k...` limit constant), use it in `check_rule`, and include it in the key built in `counter_key` so changed values do not reuse old counters. Remember that code building `Rule` by brace initialization (`auth/routes.cpp`, `site/site.cpp`, `mcp/mcp.cpp`, `players/routes.cpp`) depends on field order; add new fields at the end with a default.
2. Change a limit (for example allow 20 rules): change `kMaxRules` (or the matching constant) at the top of `limits.cpp`. Check the panel and docs that quote the number.
3. Add a third kind of scope (for example per game-user): add a value to `Scope`, accept its string in `parse_policy`, and handle it in `counter_key`.
4. Rate-limit a new route: in that route's file keep a `static ansekai::limits::Limiter limiter;`, build a `Policy` (like `site/site.cpp` does) and call `limiter.check(owner, policy, ip)`; on `status != 0` answer with `verdict.status`, `verdict.code` and `retryAfter`.
5. Change how IPv6 is grouped: edit `counted_source` in `limits.cpp` (the `/64` zeroing of the last 8 bytes), or `line_of` for the /48 of a whole line.
6. Count wrong tries of something new: keep a `static ansekai::limits::Guesses`, call `take(account, ip)` before the check, answer 429 with `wait` when it isn't 0, and call `give_back` when the try was right.
