# backend-usage — part 1: usage metering, spending limits, cloud-save limits and CPU accounting

## What this part is

Ansekai is a game backend. Developers put their games on it, and players play those games. Every game uses some resources: database reads and writes, plugin runs (a plugin is a Luau script that runs on the server), loops (a loop is a script that runs again and again on a timer, a "tick"), rooms (live play sessions), files, cache, and mails from an address of ours (`name@ansekai.games`, see [backend-game-mail](../backend-game-mail/README.md)). The `usage` module counts all of that, turns it into dollars, and enforces limits.

It does four jobs.

1. **Meter.** A `Meter` counts what each game used, in memory, and writes the counts to PostgreSQL every few seconds. Counting in memory is cheap. A database write on every request would be too slow.
2. **Spend rules and limits.** The main server (the "main" is the central Ansekai server that owns billing and mail; a "node" is an extra server in the network; "home" is the server a game lives on) tells every server the spending rules of each account. This module compares the month's use with those rules. A game over its limit is put in a "blocked" set. Its loops and rooms can be stopped.
3. **Cloud save limits across servers.** Each plan has a number of bytes the account may keep ("cloud saves"). An account can have games on several servers, so the servers tell each other how much they keep, using ScyllaDB (a replicated database shared by the network) or, in a network without it, over the main. This lets a server know how much room is left.
4. **CPU accounting.** `cpu.hpp`/`cpu.cpp` measure the real CPU time a thread uses for a game, and give a "CPU percent" for each game.

It also has two HTTP routes. `GET /api/costs` gives the page Costs what every game of an account cost, by day and by service. `GET /api/game/usage` gives the panel (the developer's admin web UI) everything about one game's usage, bill and estimate.

## How it works from start to finish

```
request / loop tick / plugin run / room tick / file transfer / mail from an address of ours
        |  add_read / add_write / add_run / add_tick / add_files / add_mail / add_loop_memory
        v
   Meter (memory, per game)            cpu::Scope  --> windows (per game, 1 second)
        |  flush() every few seconds (main.cpp tick "usage")
        v
 PostgreSQL: realtime_usage, plugin_usage, loop_usage, storage_usage, mail_usage (per game, per month), usage_days (per game, per day)
        |
        |  share() thread, every 2 s:
        |     tell()        -> ScyllaDB signed_usage, kind "saves" (bytes per account per node), signed by this server
        |     learn()       -> reads the signed rows of all nodes into `elsewhere`
        |     tell_months() -> ScyllaDB signed_usage, kind "2026-12" (every 30 s)
        |     (account_usage, monthly_usage, monthly_compute: the same unsigned, for members from before format 3)
        |     without ScyllaDB, every 5 s: the same rows with POST /api/network/usage to the main, which keeps them in usage_told
        |     check_limits() every spend_every seconds
        v
 month_spend() = local rows + meter.pending + signed rows of other nodes
        |
        +--> check_limits(): blocked set, stopped set, loops::stop_game, overage mail
        +--> over_limit(game): asked by player routes and plugin/loop routes
        +--> game_usage route: JSON for the panel
```

Writes that grow stored data call `fits_plan` (and through it `saves_fit` and `account_limit`) to ask "does this still fit the plan?".

## Files

### `Ansekai/backend/include/ansekai/usage/cpu.hpp` — header of the CPU time counter

Declares namespace `ansekai::usage::cpu` with one class and three functions. It includes only `<string>`.

#### `class Scope`
An RAII object (it does its work when created and when destroyed). While it lives, the CPU time used by the current thread is counted for one game. Copying is deleted. Fields: `outer_` (true if this scope is the outermost one on the thread) and `start_` (thread CPU micros at the start).

- Constructor `explicit Scope(const std::string &game = {})`: the game can be empty if the game is learned later with `charge()`. Used in `players/routes.cpp`, `storage/routes.cpp`, `plugins/routes.cpp`, `loops/loops.cpp`, `rooms/rooms.cpp`, `rooms/network.cpp`.
- Destructor `~Scope()`: stops counting and gives the time to the game.
- A scope inside another scope counts nothing, because the outer one already counts that time. An inner scope may still name the game if the outer one has none.

Tiny example: a request handler creates `Scope cpu;` with no game. After it reads the game from the token, it calls `charge(game_id)`. When the handler ends, the destructor adds the CPU time to that game.

#### `long long thread_micros()`
Real CPU time of this thread since it started, in microseconds. Used by the plugin VM (`plugins/vm.cpp`) to measure a run's CPU time as end minus start.

#### `void charge(const std::string &game)`
Names the game of the scope that runs on this thread, for work that learns its game late. Used in `players/players.cpp`.

#### `double percent(const std::string &game)`
CPU time of a game in the last whole second as a percent. 100 means one full core. Many threads together can pass 100. Used by `game_usage` (`cpuPercent`).

### `Ansekai/backend/include/ansekai/usage/spend.hpp` — header of spending rules and limits

Includes `ansekai/db/database.hpp`, `<cstdint>`, `<map>`, `<set>`, `<string>`.

#### `struct SpendRules`
What the main tells every server about an account's spending. Fields:
- `enforced` (default false): off without payments and for the unlimited plan.
- `credit` (cents): the use of the month that nobody pays for: what the plan has, plus `free`. The plan is the best one the account had in this month, the main works that out.
- `free` (cents): what the account used this month while payments were off.
- `waiting` (map server to cents): servers that did not tell yet what they counted before payments ran. They are left out of the month, with these cents in their place.
- `account` (cents): how much above the credit the account allows. 0 means nothing can be charged.
- `games` (map game id to cents): the same per game. A game left out allows nothing.
- `hard` (default -1): cents above the credit where running loops and rooms stop too. Below it the limit only stops new things. -1 means "same as account" (in practice the parser makes it at least `account`).
- `runs` (default -1): how many plugin runs of the month cost nothing. A better plan that ended within the month still counts here, and this server knows only the plan of now. -1 stands for rules of an older main, then the runs of the plan of now count.
- `multiplier` (default 1): what use on regions above the free ones counts for. Above 1 only on the Solo plan.
- `extra_regions`: set of game ids that open rooms in every region. Solo pays for it.

#### `double region_multiplier(int regions)`
Declared here, defined in `spend.cpp`.

#### `SpendRules rules_of(db::Database &, const std::string &user_id)`
Reads the rules of an account.

#### `struct Standing`
Where an account stands this month, in cents: `used`, `credit`, `free` (the part of the credit from while payments were off), `overage`, `reached`.

#### `Standing standing_of(db::Database &, const std::string &user_id)`
Declared here.

#### `bool over_limit(const std::string &game_id)`
Is the game over what its overage limits allow? If yes, everything that costs stops until the month ends or a limit goes up. Sign in and Player Data go on, because the plan pays for them. Of the mails from an address of ours only codes go on.

#### `void check_limits(db::Database &)`
Compares the use of this server's games with their limits and updates the blocked set. The `share` thread calls it.

### `Ansekai/backend/include/ansekai/usage/usage.hpp` — header of the meter, prices, cloud-save limits and route

Includes the database, the HTTP router, and standard headers (`<chrono>`, `<mutex>`, `<stop_token>`, `<unordered_map>` and others).

#### Price constants (inline constexpr double)
- `kDollarsPerMegabyteMinute = 0.00005`: memory of a loop (and of a plugin run, for as long as it runs). Priced high on purpose, because a loop holds memory even when idle and that adds up with the number of games.
- `kDollarsPerCpuSecond = 0.00002`: loops and plugins pay for CPU time that really ran. Waiting for the database is free.
- `kDollarsPerMillionTicks = 0.05`: every step of a loop; faster tick rate costs more.
- `kFileDownloadDollarsPerGb = 0.08`: files cost by what leaves the server. Keeping them is inside the plan.
- `kReadDollarsPerGb = 0.10`, `kWriteDollarsPerGb = 0.20`: the traffic of the Realtime Database, the Cache and Content.
- `kDollarsPerMillionRuns = 0.20`: only runs above what the plan includes.
- `kDollarsPerThousandMails = 0.20`: mails from an address of ours. One over a mail server of the developer costs nothing. The settings of a game show the same number (`post::overview` in `game_mail`).

#### `struct Traffic`
The counts for one game that are not yet in the database. All `int64_t`, default 0: `read`, `write`, `runs`, `errors`, `micros` (time inside plugin code), `cpu_micros` (plugin CPU), `run_byte_seconds` (plugin memory over time), `ticks`, `tick_errors`, `tick_micros`, `tick_cpu_micros`, `loop_byte_seconds`, `file_downloads` (bytes to game clients), `file_uploads`, `mails` (only those from an address of ours).

`room_ticks`, `room_cpu_micros` and `room_byte_seconds` are the part of the three loop counts that rooms used. The bill makes no difference between them, the page Costs does.

#### `class Meter`
Counts in memory. One change can reach many listeners, so each cannot cost a database write. Members: `mutex_` (guards `games_`), `flush_mutex_` (taken before `mutex_`), `games_` (map game id to `Traffic`). Methods are documented in `usage.cpp` below.
- `add_read`, `add_write`, `add_run`, `add_tick`, `add_ticks`, `add_files`, `add_mail`, `add_loop_memory`, `pending`, `flush`, `hold_flush`.

#### `Meter &meter()`
The one meter of this process.

#### `struct MonthSpend`
`total` (dollars: every game on every server, deleted ones too) and `games` (map of this server's games to what each used without the runs the plan includes; used to share the overage by).

#### `struct Use`, `struct Told`, `struct Measured`
`Use` is what was used in numbers (bytes, runs, CPU time, ticks and so on), before it has a price; `+`, `above` (never below zero), `most` and `any` work number by number, `use_json` and `use_from` write and read it with the names the servers tell it by. `Told` is a `Use` and when its server said it. `Measured` is that by account and server, this server under its own name with the moment its membership began; `whole` is false while ScyllaDB doesn't answer. `dollars_of(use)` is what a `Use` costs alone, without a plan.

#### `measure(...)`, `told_until()`, `price_of(...)`
Declared here, billing uses them.

#### `month_spend(...)`
Declared here. Month looks like `2026-11`.

#### `bool fits_plan(db::Database &, const std::string &game_id, int64_t old_bytes, int64_t new_bytes)`
Does a write fit the plan? It runs after the write, inside its transaction. A write that makes things smaller always fits.

#### `struct AccountBytes`
`storage` (Player Data, Realtime Database, and cache on disk), `files` (files of Storage). Method `total()` returns `storage + files`. Cloud saves hold all of it together. Note: members have no default initializer, so always write `{0, 0}`.

#### `int64_t account_limit(db::Database &, const std::string &user_id, std::string_view plan)`
The cloud saves an account may keep on this server: its plan less what it keeps on the other servers. When ScyllaDB or the main stopped answering, only an even part of what was left. The limit is soft: writes on many servers at once can pass it by what they write before they see each other.

#### `bool saves_fit(db::Database &, const std::string &user_id, std::string_view plan, int64_t saves)`
Do the saves of an account fit? Saves are what PostgreSQL counts here: Player Data, Realtime Database and files. Saves come before the cache; the cache's oldest keys on disk make room for them.

#### `AccountBytes account_totals(db::Database &, const std::string &user_id)`
What an account keeps here and on every other server.

#### `struct OverPlan`, `over_plan(db::Database &)`
The accounts that keep more on all servers together than their plan has, the furthest over first, and for the first hundred how much lies on each server. For the Network page of the admin (`billing/use_page.cpp`).

#### `void share(std::stop_token stop, std::chrono::seconds spend_every)`
The loop of the sharing thread. Runs on the current thread until the stop is requested.

#### `int64_t last_shared()`
When a round of sharing last went through, in milliseconds since 1970. 0 when none did yet.

#### `void add_routes(http::Router &)`
Adds the route `/api/game/usage`.

### `Ansekai/backend/src/usage/cpu.cpp` — implementation of the CPU time counter

Keeps one thread-local `Running` record (is a scope active on this thread, and which game) and one global map of one-second `Window`s per game, guarded by a mutex.

#### `constexpr kWindow` (1 second)
The window length.

#### `struct Running` (anonymous namespace)
`active` and `game`. The variable `running` is `thread_local`, so each thread has its own.

#### `struct Window`
`start` (when this second began), `micros` (CPU micros in this second so far), `last` (micros of the second before).

#### `void roll(Window &)`
If a whole second passed since `start`, moves `micros` into `last` and starts a new window. If more than two seconds passed, `last` becomes 0 (a quiet second in between means quiet). Caller must hold `mutex`.

#### `void add(const std::string &game, long long micros)`
Locks `mutex`, finds or creates the window of the game, rolls it, adds the micros.

#### `thread_micros()`
Calls `clock_gettime(CLOCK_THREAD_CPUTIME_ID, ...)`. This counts only time the thread really ran, not time it waited for the database or disk.

#### `Scope::Scope(const std::string &game)`
`outer_` is true when no scope is active on the thread. If this is an inner scope, it only calls `charge(game)` and returns. If outer, it marks the thread active, stores the game, and stores the start time.

#### `Scope::~Scope()`
Inner scopes do nothing. The outer one adds `thread_micros() - start_` to its game (only if a game name is set, so a scope that never learned its game costs nothing) and clears the state.

#### `charge(game)`
Sets the game only if a scope is active and has no game yet. Never overwrites.

#### `percent(game)`
Locks, finds the window (0 if the game is unknown), rolls it, and computes a sliding second: the part of the previous second still inside the window plus this second so far. Divides by 10000 so 1,000,000 micros per second gives 100.

### `Ansekai/backend/src/usage/spend.cpp` — rules parser, standing and limit checker

Anonymous namespace state: `blocked_mutex` (shared mutex), `blocked` (games over their limit; checked on every client request), `stopped` (games past the hard limit; their loops and rooms were stopped).

#### `int64_t cents_of(double dollars)`
Rounds dollars times 100 to whole cents.

#### `SpendRules parse_rules(const std::string &text)`
Parses the JSON text of `users.spend_rules`. Invalid or non-object JSON gives default rules (not enforced). Reads `enforced`, `credit`, `free`, `waiting`, `account`, `hard` (made at least `account`, so a missing `hard` of -1 becomes `account`), `runs`, `multiplier` (at least 1), `extraRegions` (array of strings), `games` (object of integer cents; non-integers are skipped). Never throws on bad JSON.

#### `std::string this_month(Database &)`
Asks PostgreSQL for the current UTC month as `YYYY-MM`.

#### `void tell_once(Database &, user_id, game_id, month)`
Sends the "overage limit" mail once per account, game and month. A node does nothing, so only the main sends mail. It inserts into `overage_notices` with `ON CONFLICT DO NOTHING RETURNING`; if no row came back, the mail was already sent. The game name is looked up (empty for an account-level notice). Sends with `mail::send_to_user` and template `kOverageLimit`.

#### `void check_limits(Database &)`
The core of limit enforcement. The work for one account (steps 3 to 7) is in `compare`, called through `unless_gone`: an account that is deleted at that very moment is left out, and the others still have their turn. Any other error ends the round. Steps:
1. Read this server's name and the month.
2. Select owners that have a game that is not deleted, whose home is empty or this server, and whose `spend_rules` has `enforced: true`.
3. For each owner: parse rules and ask `used_under` what the month comes to: it calls `month_spend` with the free runs and the multiplier of the rules and without the servers that are `waiting`, turns the total to cents, and adds the cents that stand for those servers. Then `overage = max(used - credit, 0)`. No overage means skip.
4. `account_reached = overage >= rules.account`; `account_stopped = overage >= rules.hard`.
5. Sum the per-game weights from `spend.games`. For each live game of the owner on this server, the overage is shared by weight: `share = overage * (game dollars / weights)`. A game that used nothing has no part.
6. A game is blocked if the account is reached, or its share is at least its own limit (0 if not listed). It is stopped if the account is stopped, or share is at least its limit plus `hard - account`.
7. If the account is reached, `tell_once` with an empty game id.
8. Under a unique lock, compute newly blocked (`started`) and newly stopped (`ended`) sets with `set_difference`, then replace the sets.
9. Outside the lock: for each `ended` game call `loops::stop_game(game_id, "the overage limit is reached")`, and for each `started` game send `tell_once` to its owner, through `unless_gone` too.

Edge cases: games that are blocked only get unblocked when a later check no longer lists them (the sets are rebuilt from scratch each time). Stopped loops are not restarted automatically; the developer starts them. Throws on database errors; the caller catches.

#### `double region_multiplier(int regions)`
`min(2.0 + 0.1 * max(regions - 2, 0), 3.0)`. Two regions gives 2, each region after adds a tenth, three at most. Used in `billing/billing.cpp`.

#### `SpendRules rules_of(Database &, user_id)`
Reads `spend_rules` of the user. No row gives default rules. Used by billing and `rooms/rooms.cpp` (checks `extra_regions`).

#### `Standing standing_of(Database &, user_id)`
Reads the rules, asks `used_under` for the current month, fills `used`, `credit` and `free`. `overage` and `reached` are filled only when `enforced`. `reached` needs overage above 0 and at least `account`. Unknown user gives an empty standing. Used by billing.

#### `bool over_limit(const std::string &game_id)`
Shared-locks and returns whether the game is in `blocked`. Called by `players/routes.cpp` (for every module except `auth` and `data`), `plugins/routes.cpp`, `loops/loops.cpp`, and for mails from an address of ours by `game_mail` (`routes.cpp`, `order.cpp`, `sender.cpp`).

### `Ansekai/backend/src/usage/accounts.cpp` — cloud-save sharing between servers

Anonymous namespace state: `mutex`, `elsewhere` (map account to `Elsewhere`), `shared_at` (atomic ms of last good round).

#### Constants
`kSharePeriod` 2 s, `kMainPeriod` 5 s (in place of it without ScyllaDB), `kStaleAfter` 15 s, `kRewritePeriod` 60 s, `kMonthPeriod` 30 s, `kAccountsPerQuery` 100, `kMostBytes` 1e15 (`bytes_of` cuts numbers there).

#### `struct Elsewhere`
`others` (what the account keeps on other servers), `here` (what it kept here when fetched), `servers` (count of servers with a row, this one included, default 1), `fetched` (time).

#### `AccountBytes local_bytes(Database &, user_id)`
Reads `users.storage_bytes` and `file_bytes`; adds `cache::disk_bytes(user_id)` to storage because the disk cache is part of cloud saves. No row gives zeros.

#### `tell(Database &, self, written, everything)`
For every account that owns a game here (home empty or this server), computes current bytes. Unless `everything` is true, it skips accounts whose bytes did not change from `written`. Otherwise it tells the signed row `saves` with `shared::tell` (`storage`, `files`) and inserts the same into `account_usage (account, node, storage_bytes, file_bytes, updated_at)`, which members from before signed rows read, and records it in `written` only if both succeeded (so a failed insert is retried). Returns the current bytes of all those accounts (`here`). The whole number is written every time, never a difference. Without ScyllaDB there is no second table, and `shared::tell` keeps the row for the next round.

#### `has_others(Database &, self)`
Is another server in the network. A server alone tells nobody, and what it knew of others goes (`elsewhere`), so the plan is its limit again.

#### `bool learn(Database &, self, here)`
Reads all distinct `games.owner_id`, a hundred at a time, and asks `shared::heard` for the signed `saves` rows and `account_usage` with an `IN (...)` list. If one of them fails (no rows result), `answered` becomes false and that batch is skipped. For each answered account it counts `servers` and adds up the signed bytes of the other members into `others`. An unsigned row counts only for a member from before signed rows (`shared::from_before`) that wrote it itself, and in the place of the signed one the same member wrote last; its own row only as a server. Results are stored in `elsewhere` under the mutex with `servers` at least 1. Returns whether everything answered.

#### `void tell_months(Database &, self)`
Tells the monthly totals of this server (the two unsigned tables below only exist with ScyllaDB), for the current and the last month (so a server that was away tells its month when it comes back). One PostgreSQL query unions `plugin_usage`, `realtime_usage`, `storage_usage`, `loop_usage` and groups by owner and month (runs, read/write/download/upload bytes, loop byte-seconds); a second does the same for ticks and CPU/memory of loops and plugins. The second query's rows go to `monthly_compute` first, then the first query's rows go to `monthly_usage`. Results are inserted into `monthly_compute` and `monthly_usage` (insert failures are ignored here). A third query adds the `mails` of `mail_usage`; they are in the signed row only, the older tables have no column for them. All numbers of an account and month together then go out as one signed row with `shared::tell`; that row feeds `remote` on other servers, the two tables only the members from before it. When every row went through, one more says until when this server told everything (`kTold` under the id `kEverybody`): an account without a row has used nothing here until then.

#### `int64_t account_limit(Database &, user_id, plan_id)`
Looks up the plan (it dereferences the result without a check, so the plan id must be valid). If nothing is heard about the account, returns the plan's `storage_bytes` (soft). If the numbers are fresh (under 15 s), returns `max(plan - others.total(), 0)`. If stale (cut off from the others), returns what is kept here plus an even share of what is left: `here + left / servers`. Used by `saves_fit`, `data/leases.cpp`, `storage/routes.cpp`, `cache/routes.cpp`.

#### `bool saves_fit(Database &, user_id, plan, saves)`
`over = saves + cache disk bytes - limit`. It fits if `over <= 0`, or if `saves <= limit` and `cache::make_room(user_id, over)` can free enough. So saves can push cache out, but the cache cannot push saves out. Used by `fits_plan` and `storage/storage.cpp`.

#### `AccountBytes account_totals(Database &, user_id)`
Local bytes plus other servers' bytes. If this server does not follow the account (no cache entry), it reads the rows right now, like `learn` does. Used by `games/games.cpp`, `data/leases.cpp`, and the usage route.

#### `int64_t last_shared()`
Returns `shared_at`. Used in `site/observe.cpp` (as `lastShared`).

#### `void share(std::stop_token, std::chrono::seconds spend_every)`
The loop. Each round (every 2 s via a condition variable wait that wakes on stop):
1. If there is a way to the others (`shared::ready`) and the node has a name: `tell` (everything every 60 s), `learn`, set `shared_at` if learned, and `tell_months` every 30 s. Without ScyllaDB `tell_months` comes before `member_store::round`, so its rows go along, and `learn` only runs when the round went through. A server that got another name tells everything again.
2. Any exception is printed and the loop continues.
3. Every `spend_every` seconds, call `check_limits` (this also runs on a server outside a network, using what it counts alone). Exceptions are printed.
Started in `main.cpp` as a `std::jthread` with `config.spend_check_seconds`. It uses `db::thread_connection()`, a database connection for this thread.

### `Ansekai/backend/src/usage/shared.cpp` and `shared.hpp` — signed rows between servers

Namespace `ansekai::usage::shared`. Each server writes its own rows and signs them with its member key: into the ScyllaDB table `signed_usage` (`cql/004_signed.cql`), or through `member_store.cpp` to the main. Everything that reads them doesn't know the difference. The bill and the limits count on what other servers wrote, so each row proves who wrote it: a row that isn't of a member and signed by it says nothing.

#### Constants
`kSaves` = `"saves"` (the kind of what an account keeps; every other kind is a month like `2026-12`), `kKeysFor` 10 s, `kAccountsPerQuery` 100, `kMaxChecked` and `kMaxNewest` 200000, `kSignedFormat` 3, `kClockAhead` 5 minutes.

#### `struct Members` and `members()`
Who may tell something: `keys` has the public key of every member, from its certificate in `network_members`. `gone` has the keys of the members the admin took out (`network_removed.member_key`) or forgot (`network_forgotten`), by name, a name may have had more than one: each counts for the months up to the one its member left in (`Gone::month`), so what was used there stays on the bill and nothing comes after it, and never for `saves`, because nobody reaches what a server keeps that is out. `before` holds the members whose newest format in gossip is under 3. Read again after 10 seconds. A name in `gone` whose key belongs to a member of now is left out: that server has another name now and tells its months under that one.

#### `over_main()`, `shares()`, `ready()`
Does this server share over the main, over anything at all, and can the rows of the others be read now. Over the main they always can: a node goes on with the ones it has.

#### `signed_text(network, account, kind, node, body)` (in `member_store.cpp`)
The text a row is signed over: `usage`, the network, the account, the kind, the server and the body. So a row can't be moved to another account, month or server.

#### `read_row(...)`
The numbers of a row, or nothing when its server is unknown, the signature fits none of its keys, the body is no JSON object with `at`, or `at` is more than 5 minutes ahead (`kClockAhead`): a row from a wrong clock would hide every later one. Checked signatures are remembered (`checked`, by a SHA-256), the same rows come every few seconds. `newest` keeps the latest row of each server for an account and kind: an older one put back in its place gives the numbers of the newer one.

#### `bool tell(account, kind, numbers)`
Adds the time in ms as `at`, signs the body with the member key and writes the row. The whole numbers every time. True without a write on a server that has no name or no member key; false when ScyllaDB didn't answer. Callers: `tell` and `tell_months` in `accounts.cpp`.

#### `heard(accounts, kind, for_bill = false)` -> `optional<map<account, map<server, numbers>>>`
What the other servers told of these accounts, a hundred accounts a query. This server's own rows are skipped. Nothing when ScyllaDB didn't answer. Callers: `learn`, `account_totals`, `remote_month`. Over the main the time of a row is never later than the moment the main had it, and the bill (`for_bill`) also reads servers that the limits don't count yet.

Each is a `Row`: the numbers, whether they are of a membership that is over (`ended`), and when the one of now began (`joined`).

#### `bool from_before(member)`, `bool from_before(member, at)`
Does this member run a build from before signed rows. Only then its rows in the unsigned tables count, in the place of its signed ones. With a moment: did it write a row of that moment itself, and not one that had its name before.

#### `known_builds()`
The members whose build gossip told since this server started. Before that nobody knows whether the unsigned rows of one count, `Told::sure` says so to the one who counts.

#### `number(numbers, name)` and `number(column)`
A number of a signed row or of a text column. Nothing below zero, and 0 for what isn't a number.

### `Ansekai/backend/src/usage/member_store.cpp` and `member_store.hpp` — the rows over the main

Namespace `ansekai::usage::member_store`. The way of the signed rows in a network without ScyllaDB. Two halves share one file: what every server does with its own rows, and what the main does with those of others.

#### Constants
`kRowsPerCall` 500, `kRowsPerAnswer` 1000, `kMaxRowsHeard` 200000, `kMaxBody` 1 KB for the numbers of a row, `kClockAhead` 1 minute, `kReach` 30 s, `kMostSaves` 1 TB, `kCallsPerMinute` 240, `kCallTime` 10 s, `kRoundTime` 20 s, `kHearAll` 10 minutes, `kOldMain` 1 minute, `kLookAfter` 30 s, `kProblemsInDay` 5, `kUntilOld` 1 hour.

#### `configure(dollars_an_hour)`, `used()`
The rate of the brake (`ANSEKAI_USAGE_DOLLARS_AN_HOUR`). `used` is true in a network without ScyllaDB.

#### `tell(account, kind, numbers)`
Keeps the numbers of this server for the next round and signs them once. The same numbers as the last time do nothing. The kind `told` waits behind all other rows (`whole_until`): it says that everything before it is there. Another name or key of this server drops what was signed before.

#### `round(database)` -> `Outcome`
On a node `talk_to(main)`: calls `POST /api/network/usage` until nothing of its own waits and everything of the others was heard, 20 seconds at most. `Silent` when the main didn't answer. After a 404 it is asked again a minute later, and when its version is older too (`protocol::is_older`), what it gave before is dropped and the round is `Alone`: each server gives every account its whole plan. On the main `write_own` puts its own rows into `usage_told`.

#### `keep_heard(...)`, `remember(database)`
What the main gave a node stands in memory and in `usage_told` of that node, only what changed is written. `remember` reads it once after a start, before the limits are looked at: the main may be away then. Whoever reads a row still looks at its signature.

#### What goes and what comes back
`{rows: [[account, kind, body, signature]], last, since, after, regions}` and `{now, rows: [[account, kind, server, body, signature, most?]], after, later, again, regions?}`.
- `most` are the largest numbers the main took of a month, only when the row says less now (`more_than_told`). The limits count those, like the bill: a server that tells less gives nobody room. No server signs them, the main says them, and it writes the rules of the accounts too.
- `since` is the `now` of the answer before, the main reaches 30 seconds further back: a row that was being written then has an earlier time. 0 asks for everything, every 10 minutes and after a start.
- `after` goes on in a list that didn't fit.
- `later` are rows the main can't take now, of a month that didn't begin at its clock or with an older time than the one it has. They are signed anew and come with a later round.
- `last` is until when the main said it has everything. When it knows less it answers `again`, and all rows go once more, once a minute at most.
- `regions` are the `room_regions` of games that live there and changed. With everything the main says which ones it has, so a node that started again finds what changed meanwhile. A deleted game keeps its own, the bill of its last month goes by them.

#### `Turn`
One call of a member at a time and 240 a minute, else 429. So a member never takes more than one thread of the main.

#### `read_row(...)`, `take_rows(...)`
The first looks at shape, signature and time without the database. The second decides about each row, with the member in line (`db::line_up`): an account without a game on that server (`games_on`) has nothing of it, and `tell_strangers` tells the admins once a day. A month goes through `brake::look`, what an account keeps has a size. What is too much goes to `usage_apart` and stays there, also when time went by, until the admin decided or the server takes it back. The row about itself (`told`) has to name a moment of the last hour that isn't before the one of the last time (`is_until`), the brake goes by it. Rows of a server that had the name before go to `usage_left` first (`put_aside`).

#### `rows_for(...)`
The rows of the other servers for accounts with a game on the caller: what they keep and this month. Months of a server only once its use counts (`billing_servers.counts_from`) while payments run, so the rules of the accounts know what of it is free before anybody hears it.

#### `look_after(database)`
On the main every 30 seconds, also with ScyllaDB: rows may still wait from before it was set. Months of servers that left go to `usage_left`, months nobody charges anymore are deleted, what waits of a server that left goes, and the admins hear of what waits, one problem for each server and five times a day at most.

#### `apart(...)`, `decide(...)`
What waits, and what the admin said about it. `Apart::heard` is until when the server had told everything before the first row that waited: `counted::had_price` tells by it whether the use has a price at all. Let through, the rate of that account there doubles for the month. The numbers of a month come into `usage_told` either way: thrown away, `counted::write_off` takes them without a price, and `Thrown` keeps them and the good ones from before. A server that counts on from there goes on from those numbers. One that tells less took them back: the good ones count again, for the brake, the limits and the bill (`Row::at_most`).

### `Ansekai/backend/src/usage/brake.cpp` and `brake.hpp` — how much use a server may tell

#### `look(before, told, times, dollars_an_hour)` -> `Verdict`
What new numbers add in dollars, and whether that fits the time. `Mark` is kept beside the row: the largest numbers so far (`most`), and up to when what was added fills the rate (`used_until`). An hour of the rate may come at once. An account that did little lately has a day of it, and a server that was away the whole time since it was heard. To a month that is over only an hour is added. Less than before adds nothing, and neither does the way back up.

### `Ansekai/backend/src/usage/usage.cpp` — meter, bill math and the usage route

#### Constants
`kGigabyte` and `kBytesInMegabyte` (decimal, 1000-based), `kSecondsInMinute`, `kSecondsInDay`. The prices are in `usage.hpp`, the page Costs uses them too.

#### `struct Month` (anonymous)
What a game or account used in a month, as doubles: `read`, `write`, `downloads`, `runs`, `plugin_cpu_micros`, `plugin_byte_seconds`, `ticks`, `loop_cpu_micros`, `loop_byte_seconds`, `mails`. `operator+` adds fieldwise.

#### `struct Costs`
Dollars: `traffic`, `downloads`, `runs`, `plugin_cpu`, `plugin_memory`, `loop_memory`, `loop_cpu`, `ticks`, `mails`. Methods `plugins()` (runs + cpu + memory), `loops()` (memory + cpu + ticks), `total()`.

#### `struct Running`
What this server's loops do now: `bytes`, `ticks` per second, `micros` of code per second. Used to estimate the rest of the month.

#### `megabyte_minutes(byte_seconds)`
Converts byte-seconds to megabyte-minutes.

#### `Costs costs_of(const Month &, int64_t included_runs)`
The price list in code. Traffic: read per GB times 0.10 plus write per GB times 0.20. Downloads at `kFileDownloadDollarsPerGb`. Runs: only above `included_runs`, per million. Plugin CPU seconds, plugin memory, loop memory, loop CPU seconds, ticks per million and mails per thousand with the constants from the header.

#### Macros `ANSEKAI_MONTH_COLUMNS`, `ANSEKAI_MONTH_JOINS`, `ANSEKAI_CLOSED_MONTH_JOINS`
SQL text pieces. `ANSEKAI_MONTH_COLUMNS` lists ten `COALESCE` columns (read, write, download, runs, plugin cpu, plugin byte-seconds, ticks, loop cpu, loop byte-seconds, mails). `ANSEKAI_MONTH_JOINS` left-joins the five usage tables (`realtime_usage` as t, `plugin_usage` as p, `loop_usage` as l, `storage_usage` as f, `mail_usage` as m) for the running UTC month. `ANSEKAI_CLOSED_MONTH_JOINS` does it for a month given as `$2::date`. The column order must match `month_from`.

#### `Month month_from(const Row &, size_t first, const Traffic &pending)`
Reads ten numbers starting at column `first` and adds the meter's pending counts, so the result includes use not yet flushed.

#### `Month local_month(Database &, account, Running &)`
For every game of the account on this server (deleted ones too, since their use stays on the bill) sums `month_from` with pending, and adds each game's `loops::live` memory, ticks and micros into `running`.

#### `Measured remote(accounts, month_name, for_bill = false)`, `Month remote_month(account, month_name)`
`remote` reads what the other servers told of accounts in a month, by server, with when they told it: the signed rows (`shared::heard`), and `monthly_usage` and `monthly_compute` only while there are members from before signed rows (`shared::any_before`). Empty if this server has no name or ScyllaDB is not connected; `whole` turns false when an answer is missing, over the main nothing is ever missing. `remote_month` adds it up for one account.

#### `paid_servers(database, account, month)`
The servers outside the free regions of an account: this server's own region, each game's first `room_regions` entry and the region of its home are free. A live game counts, and a deleted one when it was deleted in this month or later and had lived for at least 7 days.

#### `Response game_usage(const Request &)`
The handler of `GET /api/game/usage?id=<game id>`.
- 401 `not_signed_in` if `auth::request_user` fails; 404 `game_not_found` if the id is not a UUID or `games::find_game` does not find a game of this user.
- Takes `meter().hold_flush()` while it reads the database row and `pending`, so a flush in between cannot show a count in neither place or both. Then unlocks.
- Computes the game's `Month` and `Costs`, the account bytes, cache usage, live loop state.
- Computes the account bill and a month-end estimate: the remaining time continues at the pace so far (the first day counts as a whole day so a quiet start does not explode). Loops of this server keep their present rate; other servers' loop numbers use the pace.
- Returns JSON with sections `storage`, `live`, `bill`, `prices`, `realtime`, `plugins`, `loops`, `files`, `mails` (`count` and `dollars`). `cpuPercent` comes from `cpu::percent`; `budgetPercent` is loop micros per second over the plan's `loop_budget_ms`.
- Reads the plan with a dereference that assumes the plan id is valid.

#### `Meter::add_read(game_id, bytes)` / `Meter::add_write(game_id, bytes)`
Also tell `metrics::game_bytes`. Then add to the game's counts under `mutex_`. Callers: realtime, cache and content routes.

#### `Meter::add_run(game_id, failed, micros, cpu_micros, byte_seconds)`
Tells `metrics::game_run`, counts one run, one error if failed, and adds time, CPU and memory. Called from `plugins/routes.cpp`.

#### `Meter::add_tick(game_id, failed, micros, cpu_micros, counted = true, room = false)`
Counts a loop step. Passing `counted = false` (rooms do this for non-"tick" phases) adds the time but not a tick.

#### `Meter::add_ticks(game_id, ticks, errors, micros, cpu_micros)`
Adds ticks a room on another server ran for a game of this one. They come together. Called in `rooms/network.cpp`.

#### `Meter::add_files(game_id, downloaded, uploaded)`
Adds file bytes. Called in `storage/routes.cpp`.

#### `Meter::add_mail(game_id)`
Counts one mail that went out from an address of ours, a test too. Called in `game_mail/sender.cpp` on the home of the game, once, after the outcome is written down. A game above its overage limit isn't counted: only its codes still go out then, and those are on us.

#### `Meter::add_loop_memory(game_id, byte_seconds, room = false)`
Adds loop memory over time. Called in `loops/loops.cpp`, `rooms/rooms.cpp`, `rooms/network.cpp`.

With `room` true the same amount also counts as the part of rooms, like in `add_tick`. `add_ticks` is always about rooms.

#### `Traffic Meter::pending(game_id)`
Copy of the unflushed counts (empty if none).

#### `Meter::hold_flush()`
Returns a `unique_lock` on `flush_mutex_`. Hold it while reading the database and `pending()` together.

#### `void Meter::flush(Database &)`
Takes `flush_mutex_`, then moves the whole map out under `mutex_`. For each game it opens a transaction and upserts into `realtime_usage`, `plugin_usage`, `loop_usage` and `storage_usage` (`ON CONFLICT (game_id, month) DO UPDATE` adding the numbers), and into `mail_usage` when the game sent any mails. The insert uses `SELECT ... FROM games WHERE id = $1`, so a deleted game inserts nothing and does not block others. On any exception, the remaining games (the failing one included) are added back into the live map and the exception is rethrown, so money counts are never lost. Called from `main.cpp` (a "usage" tick and at shutdown).

#### `Meter &meter()`
Function-local static `Meter`.

#### `use_by_game(database, account, month)` -> `map<game, Use>`
What each game of an account on this server used in a month, deleted ones too, with the meter's pending counts when the month runs. The caller holds `hold_flush()`. `month_spend` and the page Costs read it.

#### `MonthSpend month_spend(Database &, account, month, included_runs, multiplier = 1, left_out = {})`
Computes the dollars an account used in a month: what this server counted (every game of the account, deleted ones too, with the meter's pending counts for the month that runs, read under `hold_flush()`) and what `remote` says of the others, priced by `price_of`. Servers in `left_out` are not in the total. Fills `spend.games[game]` with `costs_of(game, 0).total()`. Called by `check_limits` and `standing_of`.

#### `price_of(database, account, month, servers, included_runs, multiplier = 1)` -> dollars
The runs of the plan are taken off. With a multiplier above 1 the use of `paid_servers` counts at it.

#### `measure(database, accounts, month)` -> `Measured`
What accounts used on each server, a hundred at a time: `remote`, and this server's part with the moment it was read.

#### `told_until()` -> `optional<map<server, ms>>`
Until when each other server told everything it counted, never later than now. Empty when ScyllaDB didn't answer.

#### `bool fits_plan(Database &, game_id, old_bytes, new_bytes)`
Returns true when the write does not grow. Otherwise reads the owner's `storage_bytes + file_bytes`, plan and id, and returns `saves_fit`. The comment says the trigger of the write holds the row of the account, so the number cannot move. Callers: `data/data.cpp`, `realtime/realtime.cpp`, `content/content.cpp`.

#### `void add_routes(Router &)`
Registers `GET /api/game/usage` with `RouteMode::Blocking` (it runs where blocking database work is allowed). Called in `main.cpp`.

### `Ansekai/backend/src/usage/costs.cpp` and `costs.hpp` — the page Costs

What each game and each service cost in a month, and on which day. It only shows: the bill has the months and reads none of it.

#### `struct Parts`, `struct GameUse`
`Parts` is a `Use` whose loop numbers are of loops alone, with the three numbers of rooms beside it, and three `mixed` ones for loops and rooms from before they were counted apart. `GameUse` is the whole month of a game and its `days`, by the day of the month.

#### `add_day(database, game_id, traffic)`
Adds what waited in the meter to the row of today in `usage_days`. `Meter::flush` calls it in the transaction that writes the months, so both have it or neither. Days are in UTC. A game that is gone gets no row, and one with nothing that costs neither.

#### `use_of(database, account, month)` -> `map<game, GameUse>`
Months, days and what still waits in the meter, all under `hold_flush()`. What waits belongs to today.

#### `use_json(games)`, `use_from(body)`
How servers tell each other. `use_from` takes nothing for granted: ids that are no UUID, days outside of 1 to 31 and lists with fewer than 12 numbers (`kNumbersBefore`) are left out. A day has 13 (`kNumbers`), a server that knows no mails yet sends 12. Numbers are held between 0 and 1e18.

#### `services_json(parts, paid_runs)`
Dollars and amounts of `rooms`, `plugins`, `realtime`, `files`, `mails`, `loops` and `mixed`. A service without any use isn't there.

#### `paid_runs(games, included)`
The plan of that month pays for the first runs over all games. It is the best plan the account had in the month, from `billing::plan_of_month` like on the bill. The day they are used up, each game pays its share of what is above, and after that everything. Day 0 is the use no day is known of, it comes first.

#### `sweep(database)`
Deletes days older than the twelve months before this one, 5000 at a time. The tick of the old logs calls it.

#### `show_costs(request)`: `GET /api/costs?month=2026-12`
Without a month it takes the one that runs. 401 `not_signed_in`, 400 `invalid_month` for a month the account has nothing to pick, 429 above 60 a minute.
- `ask_homes` asks every server that has games of the account, all at once, with a member ticket of purpose `costs`. A server only speaks for games that live on it. The region of one that doesn't answer goes into `silent`.
- `games` has each game with `dollars`, `undatedDollars`, `services` and `days` (the day, then dollars of rooms, plugins, realtime, files, loops and mails). A deleted game is there when it cost something.
- In the month that runs: `today`, `estimatedDollars` (the pace so far, the first day counts as a whole one), `free` while payments are off, else `plan` with the credit and what is used of it, the same numbers as on the page Balance.

#### `member_costs(request)`: `GET /api/network/costs?month=`
The answer of a node: `use_of` for the account of the ticket. Anything else gets 404.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kDollarsPerMegabyteMinute` | 0.00005 | Memory of loops and plugin runs |
| `kDollarsPerCpuSecond` | 0.00002 | Real CPU time of loops and plugins |
| `kDollarsPerMillionTicks` | 0.05 | Loop steps |
| `kFileDownloadDollarsPerGb` | 0.08 | File data leaving the server |
| `kReadDollarsPerGb` | 0.10 | Realtime/cache reads to clients |
| `kWriteDollarsPerGb` | 0.20 | Writes |
| `kDollarsPerMillionRuns` | 0.20 | Plugin runs above the plan's `included_runs` |
| `kDollarsPerThousandMails` | 0.20 | Mails from an address of ours |
| `kNumbers`, `kNumbersBefore` (costs) | 13, 12 | Numbers of a day between servers, now and before mails were counted |
| `kMonths` (costs) | 13 | Months to look at, the one that runs included; older days are deleted |
| `kLooks` (costs) | 60 a minute | `GET /api/costs` for each user |
| `kTicket` (costs) | 60 s | How long the ticket for a node holds |
| `kGigabyte` | 1e9 | Decimal gigabyte |
| `kBytesInMegabyte` | 1e6 | Decimal megabyte |
| `kSharePeriod` | 2 s | How often a server tells and learns |
| `kMainPeriod` | 5 s | The same in a network without ScyllaDB |
| `ANSEKAI_USAGE_DOLLARS_AN_HOUR` | 20 | How fast the use of one account on one server may grow before the admin is asked, without ScyllaDB |
| `kStaleAfter` | 15 s | Older numbers mean ScyllaDB or the main is cut off |
| `kRewritePeriod` | 60 s | Rewrite every account row |
| `kMonthPeriod` | 30 s | Tell monthly totals to ScyllaDB |
| `kAccountsPerQuery` | 100 | Accounts per ScyllaDB read |
| `kKeysFor` | 10 s | The keys of the members are read again after this |
| `kMaxChecked`, `kMaxNewest` | 200000 | Checked signatures and latest rows in memory, cleared when full |
| `kSignedFormat` | 3 | Members of this format sign their rows |
| `kClockAhead` | 5 min | How far ahead of the clock a signed row may be |
| `kWindow` (cpu) | 1 s | CPU percent window |
| `spend_every` | `config.spend_check_seconds` | How often `check_limits` runs. Set in `core/config.cpp` from the env var `ANSEKAI_SPEND_CHECK_EVERY`, default 30, at least 1 |
| `region_multiplier` | 2.0 +0.1 per region after 2, max 3.0 | Cost multiplier of paid regions |

ScyllaDB tables used: `signed_usage`, and `account_usage`, `monthly_usage`, `monthly_compute` for members from before it. PostgreSQL tables: `usage_told`, `usage_apart` and `usage_left` on the main of a network without ScyllaDB (on a node `usage_told` has what the main gave it), `realtime_usage`, `plugin_usage`, `loop_usage`, `storage_usage`, `mail_usage`, `usage_days`, `overage_notices`, `users`, `games`, `game_storage`, `network_members`, `network_removed`, `network_forgotten`.

## Things that bite

- Meter lock order: `flush_mutex_` is taken before `mutex_`. Never take them the other way round.
- Do the database read and `pending()` under `hold_flush()`. Without it a flush in between shows a count twice or not at all (see `game_usage`, `month_spend`).
- `month_spend` holds the flush lock while it reads; do not call something inside that tries to flush.
- `Meter::flush` rethrows after putting counts back; the caller must handle the exception. Usage is never dropped.
- Deleted games stay in every month calculation on purpose.
- `account_limit` and `game_usage` take the limits of `auth::plan_or_free`: a plan id nobody knows counts as solo.
- `AccountBytes` has no default values; use `{0, 0}`.
- `blocked` and `stopped` are rebuilt on each check. Stopped loops are not restarted by the system.
- Only the main sends overage mails (`tell_once` returns early on a node). The mail is once per account/game/month because of `overage_notices`.
- The limit is soft across servers by design: two servers can pass it by up to roughly a share period of writes.
- `cpu::Scope` works only for the outermost scope on a thread; a game name set late with `charge` is ignored if one is already set.
- `percent` can be above 100 because threads add up.
- `tell` writes the whole number, not a difference, so a lost insert heals on the next change or the 60 s rewrite.
- `tell_months` ignores failed inserts and relies on repeating every 30 s.
- A row in `usage_apart` holds back every later row of the same account, month and server. Nothing but the admin, or numbers that add nothing, ends that.
- `usage_told.most` and `used_until` belong to the brake, and the limits count `most` when `body` says less. A query that writes `body` alone leaves them behind.
- The order of `ANSEKAI_DAY_COLUMNS`, `numbers_of` and `parts_of` in `costs.cpp` is one, and it is what servers tell each other. A new number goes to the end, and a server that doesn't send it yet still counts (`kNumbersBefore`).
- The macros' column order and `month_from`'s indexes must stay in sync. In `game_usage` the month columns start at index 10.

## How to change it

- **Add a new priced resource (for example "bytes of X").** Add a price constant (in `usage.hpp` if panels need it). Add a field to `Traffic` and `Month`, to `Month::operator+` and `Costs`, and to `costs_of`. Add an `add_x` method on `Meter` (and add the new field to the "put back" block in `Meter::flush` and to the upsert). A new column needs a new migration (never edit an old one). Update the macros and `month_from` if it is stored in a table, update `remote_month` and `tell_months` if other nodes must see it, and add it to the JSON of `game_usage`.
- **Change a price.** Edit the constant in `usage.hpp`, and the words of the same price in `factsOf` of `frontend/src/lib/costs.ts`. The Home page of a game reads `prices` from `game_usage`, so it follows.
- **Change how the overage is shared or limits behave.** Edit `check_limits` in `spend.cpp` (`share`, `reached`, and the `stopped` condition). Parsing of new rule fields goes in `parse_rules` plus a field in `SpendRules`.
- **Count CPU for new work.** Create `ansekai::usage::cpu::Scope cpu(game_id);` at the start of that work (or without a game, then call `charge(game_id)` when known). Pass `thread_micros()` differences to `Meter::add_run`/`add_tick` if you also bill it.
- **Count a new kind of event from another module.** Call the matching `ansekai::usage::meter().add_*` function; it is thread safe.
