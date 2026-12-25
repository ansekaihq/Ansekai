# backend-data — part 1: player data store, leases and HTTP routes

## What this part is

Ansekai is a game backend. One thing every game needs is a place to keep small bits of data for each player: a score, an inventory, settings. This part is that place. It is called "player data" or "cloud saves". Each piece of data is a **key** (a short name like `coins`) with a **value** (any JSON) that belongs to one player of one game. Every value has a **version number** that goes up on each write. The version lets a client say "write this only if nobody wrote since I read".

The part has three layers. `data.cpp` talks to PostgreSQL (the table `player_data`) and holds the rules for keys, values and access. `routes.cpp` is the HTTP face: routes for game clients (`/api/data/...`) and for the panel (`/api/game/data...`, where the game owner edits data). `leases.cpp` handles a special case: when a player is in a **room** (a live match) that runs on a different server (a **node**) than the game's **home** (the main server that owns the database), that node can borrow ("lease") the player's data, work on it in memory, and send changes back. The home must take the data back before it touches the data itself.

Words used here: **home** = the server whose database holds the data. **node / member** = another server in the fleet that runs rooms. **lease** = a time-limited loan of one player's data to a member. **room** = a live match. **module** = a feature switch of a game; "data" is one module and its settings hold the access rules. **panel** = the web admin where the game owner is signed in. **plan** = the subscription size, which caps how much a user can save.

## How it works from start to finish

Normal client write (no lease involved):

```
game client --POST /api/data/set--> http_call (routes.cpp)
   -> request_access (API key) -> check_gate -> client_call
   -> session_player (player token) -> run_call
   -> rules (parse_rules) + key/value checks
   -> set_entry (data.cpp)
        -> leases::forward   (nobody holds it: nullopt)
        -> leases::before_access(write=true)
        -> Transaction: take_place, saved_size, INSERT/UPDATE
        -> usage::fits_plan  (else StorageFull, rollback)
        -> commit, rooms::watch::data_changed
   <- JSON {"entry": {...}}
```

With a lease:

```
room on node B wants the data
  node B --> network.cpp --> leases::grant   (home lends: token + all entries)
  node B renews every few seconds --> leases::renew
  node B sends its changes in order --> leases::write_changes -> set_entry/delete_entry
home code wants to read/write that player:
  read alone      -> before_access does nothing (takes what the home has)
  write / in tx   -> before_access calls node B "/api/network/data/take",
                     node B sends its last changes, the lease is sealed
  single write    -> forward() sends the write to node B, which answers as the home would
```

Panel flow: the signed-in owner calls `/api/game/data*`; the code checks the user owns the game and the player belongs to the game, then calls the same `set_entry` / `delete_entry` / `list_entries`, ignoring access rules (rules are for clients only).

## Files

### `backend/include/ansekai/data/data.hpp` — public API of the data store

The header for `data.cpp`. Everything is in namespace `ansekai::data`. It includes the database header and `json_fwd` only (policy: headers include only what they need).

#### `kMaxValueSize`
`12 * 1024` bytes. Largest JSON text of one value. The comment says a request is 16 KB and this leaves room for the rest of the request. Used by the routes, plugins (`plugins/vm.cpp`), rooms (`rooms/rooms.cpp`, `rooms/routes.cpp`, `rooms/remote_data.cpp`) as a general "small JSON" limit.

#### `kMaxKeysPerPlayer`
`100`. A player may have at most 100 keys in one game. Checked inside `take_place` in `data.cpp`.

#### `enum class Access`
Who can reach a key from a game client. `Private` = only its own player. `Public` = every player may read, only the owner player writes. `Server` = its own player reads, no client writes (only the panel and server-side code like plugins write). The panel and server code ignore it.

#### `struct Rules`
The access rules of a game. Fields: `default_access` (starts `Private`) and `keys` (a map key name to `Access` for exceptions). Method `access_of(key)` returns the key's special rule or the default.

#### `Rules::access_of`
Defined in `data.cpp`. Looks the key up in the map; if missing returns `default_access`. Pure, no side effects. Called by `routes.cpp` in `run_call`, `panel_list`, `panel_set`.

#### `struct Entry`
One stored value: `key`, `value` (JSON as text), `version` (int64, starts 0 in the struct but real rows start at 1 from the table default), `updated_at` (UTC text like `2026-12-21T10:00:00Z`).

#### `enum class Write`
Result of a write: `Done`, `VersionConflict` (someone wrote after the client read, or version 0 was asked but the key exists), `TooManyKeys`, `NotANumber` (increment on a non-number), `StorageFull` (the plan's cloud saves are full), `NoPlayer` (the game has no such player, or it was deleted a moment ago).

#### Function declarations
`valid_key`, `storable`, `known_access`, `parse_rules`, `get_entry`, `list_entries`, `set_entry`, `delete_entry`, `increment_entry`. Explained one by one under `data.cpp`.

### `backend/include/ansekai/data/leases.hpp` — public API of the leases

Namespace `ansekai::data::leases`. The top comment explains the idea: while a player plays in a room on another server than its game's home, that server holds the player's data, reads and writes it in memory with increments and versions, and sends changes home in order. The home asks for it back before it touches the data itself. Functions: `before_access`, `forward`, `grant`, `renew`, `write_changes`, `set_caller`, `load`, `forget_stale`, `report`. Details under `leases.cpp`.

### `backend/include/ansekai/data/routes.hpp` — public API of the HTTP routes

Namespace `ansekai::data`. Declares `add_routes(http::Router &)` and `client_call(...)`. Includes the router and players headers because the signature uses `http::Response` and `players::GameAccess`.

### `backend/src/data/data.cpp` — database operations for player data

Contains the SQL. Local constants `kMaxKeySize` (128) and `kMaxValueDepth` (32), and the macro `ANSEKAI_ENTRY_COLUMNS`. Helpers live in an anonymous namespace.

#### `ANSEKAI_ENTRY_COLUMNS` (macro)
A string of the columns every query returns, in a fixed order: `key`, `value::text`, `version`, and `updated_at` formatted as UTC ISO text (`YYYY-MM-DDTHH24:MI:SSZ`). It is glued into queries by string concatenation (`"SELECT " ANSEKAI_ENTRY_COLUMNS " FROM ..."`). `entry_from` depends on this exact order.

#### `entry_from(row)` (private)
Turns one database row into an `Entry`. Takes the four columns by index and converts the version with `std::stoll`. It dereferences the optional values without checking, so a NULL would crash; the columns are NOT NULL by design (unclear: the table definition was not read here beyond the migration name `012_player_data.sql`).

#### `access_from(name)` (private)
Text to `Access`: `"public"` gives Public, `"server"` gives Server, anything else gives Private. So an unknown word is safe: it falls back to private.

#### `line_up(database, game, player)`
Stands in line for the data of a player inside a transaction: it locks the row of the game in `game_storage` and then the row of the player, both in one trip to the database. False when the game has no such player; an empty id stands in line for the numbers of the game alone, like the delete of a file. The numbers of the game come first because the trigger of `player_data` moves them with every write; their row is there from the first moment of a game (migration 177). Every writer keeps this order (writes, `before_access`, `write_change`, uploads, deletes of files and players), so two transactions of a game never wait for each other: code that gives coins to one player while that player saves simply has its turn before or after it.

#### `take_place(database, game, player, key)` (private)
Answers "may this key be written?". First it calls `line_up`, a player that isn't there anymore gives `NoPlayer`. This makes two requests for the same player run one after another, so they can't both take the last free place. Then it counts all keys and the keys equal to this one. `Done` means there is room: the key already exists (an overwrite takes no new place) or the count is under `kMaxKeysPerPlayer`. Else `TooManyKeys`. Must run inside a transaction (otherwise the lock ends at once). Called by `set_entry` and `increment_entry`.

#### `saved_size(...)` (private)
Gives the stored size of one key: `octet_length(key) + octet_length(value::text)`, or 0 if the key is missing. The comment says it counts "in the same way as the trigger" (the database trigger `count_player_data` in migration 014 keeps storage usage). Used as the "old size" for the plan check.

#### `size_of(entry)` (private)
Size of an `Entry` as key length plus value text length. The "new size" for the plan check.

#### `forwarded_write(forwarded, key, entry)` (private)
Converts the answer of a member (who held the data) into a `Write`. If `answer.error` is set: `"version_conflict"` gives VersionConflict, `"not_a_number"` gives NotANumber, any other error gives TooManyKeys (a catch-all; a storage-full error from the member would also show as TooManyKeys, unclear if members can send it). On success it fills `entry` with the key, the `value` and `version` read from the top level of the member's reply (not from its `answer` field; version defaults to 1 if missing) and the current time (floored to seconds, formatted `%FT%TZ`). The `updated_at` here is made by the home's clock, not the database's. Called by `set_entry` and `increment_entry`.

#### `Rules::access_of`
See the header. Implementation is a map lookup.

#### `valid_key(key)`
Is this a good key name? Not empty, at most 128 bytes, and each character is a letter, digit, `_`, `-`, `.` or `:`. Used by routes, plugins, loops, cache, rooms (they reuse it for their own names too). Example: `coins` good, `my key` bad, `a/b` bad.

#### `storable(value, depth)`
Can PostgreSQL keep this JSON? Two reasons it might not: PostgreSQL `jsonb` refuses the zero character `\0` in strings and keys, and a very deep value costs stack when processed. So it returns false for depth above 32, for any string or object key containing `\0`, recursively. Called before every write path (routes, plugins, rooms, cache, realtime). Example: `{"a":[[[...]]]}` nested 40 deep is false.

#### `known_access(name)`
True only for `"private"`, `"public"`, `"server"`. Used by `change_rules` (routes.cpp) to reject bad rule names.

#### `parse_rules(settings)`
Reads the module settings text (JSON) into `Rules`. If it does not parse or is not an object, returns the default rules (everything private). Reads `defaultAccess` (a string; note `value.value("defaultAccess","private")` would throw if it were not a string; unclear whether that can happen since `change_rules` always writes a string, but a hand-edited setting could break it) and `keys` (object of name to access string; non-string entries are skipped). Called per request by `run_call` and by the panel functions.

#### `get_entry(...)`
Reads one key. First `leases::before_access(..., false)` (a read alone does nothing special unless in a transaction). Then SELECT. Returns `nullopt` when missing. Called by `run_call` (data.get) and the Luau plugin VM.

#### `list_entries(...)`
Reads all keys of a player, ordered by key. Same `before_access(false)`. Used by routes, the plugin VM, and `leases::grant` (to send the whole data to a member).

#### `set_entry(...)`
Writes a value. Parameters: game, player, key, value (JSON text), optional version, and an out parameter `entry`. Steps:
1. Build the argument list `[player, key, value, (version)]` and ask `leases::forward` with name `"set"`. If a member holds the data, it answers and `forwarded_write` converts it. Note `json::parse(value)` is called here, so `value` must be valid JSON text.
2. Otherwise `before_access(true)` takes the data back from a member if there is a lease.
3. Open a `Transaction`; `take_place`, its answer when it isn't `Done`.
4. Read the old size, then one of three SQL forms: no version = upsert (insert or update, version + 1); version 0 = insert only, do nothing on conflict ("the key must not exist"); version N = update only where `version = N`.
5. No row returned = `VersionConflict`.
6. `usage::fits_plan(database, game, old_size, new_size)`; false = `StorageFull`. The transaction is not committed so it rolls back (the `Transaction` destructor in `db/database.cpp` issues ROLLBACK when `commit` was not called).
7. Commit, then `rooms::watch::data_changed(...)` so watchers (rooms/clients subscribed) learn about it.
Returns the `Write` result. Side effects: database write, a notification. Callers: routes, plugin VM, `leases::write_changes`.

#### `delete_entry(...)`
Deletes a key, with an optional version check. Returns true if a row was deleted. Forwarding: sends `"delete"` with `[player, key, version-or-null]`; the answer is read as `answer.values["1"]` being true (the member's reply shape; unclear what produces `values`). Otherwise `before_access(true)` then one `DELETE ... RETURNING key` with `($4::bigint IS NULL OR version = $4::bigint)`. On success it calls `data_changed(..., nullopt)`. False means "not there or the version is old", the caller can't tell which. No plan-size check (deleting only frees space), and no explicit transaction (a single statement).

#### `increment_entry(...)`
Adds a number to a stored number in one SQL statement, so two clients can't lose each other's change. `amount` is JSON text of a number. Forward name `"increment"`. Same flow as `set_entry`: `before_access(true)`, Transaction, `take_place`, old size. The SQL inserts `to_jsonb(amount)` for a new key, or on conflict sets value to old number + amount, but only when the old value is a number and the sum is one a double can hold (`ANSEKAI_MAX_NUMBER`, 1.7976931348623157e308): PostgreSQL would keep a bigger one, but nothing that reads JSON takes it back. Otherwise no row comes back and the result is `NotANumber`. Then plan check, commit, notify. Edge: a missing key is created with the amount as its value.

### `backend/src/data/leases.cpp` — lending a player's data to another server

Keeps in-memory tables guarded by one `std::mutex`, mirrored in the table `data_leases` (migration `084_data_leases.sql`) so leases survive a restart (`load`).

Constants in the file: `kLeaseLife` 30 s, `kStaleLife` 1 h, `kSealedFor` 120 s, `kHomeKeeps` 1 s, `kMemberWait` 2 s, `kChangesWait` 5 s, `kChangeRetry` 5 ms, `kManyKeys` 1000, `kHeardFor` 2 min, `kTokensAtOnce` 1000, `kShownKey` 100.

#### `class Written` (private)
The number of the last change written for each key of a lease. `of` gives it, `knows` says whether a change was written before (one without a number counts as that), `write` notes a new one and returns the one before, `newest` is the highest of all keys. It is per key because a member puts the newer change of a key into the place of the one that waits, so the numbers of different keys don't come in order. Above `kManyKeys` keys it forgets those nobody asked about for `kHeardFor`: code that makes new keys and deletes them for hours would gather one for each, and no trip is on its way that long.

#### `struct Lease` (private)
One loan: `game`, `player`, `node` (the member), `token` (a random secret identifying the loan), `expires` (steady clock time), `written` (see `Written`: a late older change is dropped), and `start`: which run of the member has it, empty for a member of 1.18 and for a lease read from the database.

#### Globals (private)
`mutex`; `active` (map "game|player" to Lease, both ids in small letters, so one player is one entry however the id was written); `by_token` (token to that key); `sealed` (tokens taken back, each with a time until which it is remembered with its game, player and node, what the home had written of it, and the mark of every key of the player at the end of the lease: a change that comes a second time is known, one to a key the home left alone is still written, any other one is reported as lost); `loaded_at` (the start: leases taken back before it aren't known); `kept` (players the home took back lately: they are not lent again for `kHomeKeeps`). Atomic counters `granted`, `taken_back`, `taken_without_answer`, `forwarded`, `changes_written`, `changes_lost` for the report. Thread-locals `writing_changes` and `caller`.

#### `key_of(game, player)` (private)
Builds `game + "|" + player`, the key of the maps.

#### `seal(lease, marks)` (private)
Ends a lease in the memory. The caller must hold the mutex, and deletes the row from `data_leases` after it let the mutex go. Marks the player as `kept` for 1 s, moves the token with its `written` numbers and the marks to `sealed` for 120 s, removes it from `by_token` and erases it from `active`. Old entries of `kept` and `sealed` are cleaned on the way, once a second at most. Every write of every game waits for this mutex, so nothing under it asks the database.

#### `list_of(tokens)` (private)
Tokens as an array of PostgreSQL. They are letters and digits, so nothing needs quotes.

#### `end_leases(database, tokens, still)` (private)
Ends many leases, a thousand at a time: reads the marks of all their keys in one query, then under the mutex seals those for which `still` is true, then deletes their rows in one statement. `still` looks again whether the lease is what the caller took it for, it may have changed since. Callers: `forward`, `renew`, `forget_stale`.

#### `marks_of(database, game, player)` (private)
The mark of every key of the player: its version and the time of its last write.

#### `class WritingChanges` (private)
A small RAII guard that sets the thread-local `writing_changes` to true and restores the old value in the destructor. While true, `before_access` and `forward` do nothing. It is used when the lease code itself writes or reads rows (so it doesn't try to take back its own lease). Copy is deleted.

#### `before_access(database, game, player, write)`
Called by the home before it reads or writes a player's data. Skips if `writing_changes`. It only acts if `write` is true or we are inside a transaction (a plain read just takes what the home has, because the member sends changes every few ms and a call would block a thread for a whole trip). Under the lock it finds the lease: none means return, and so does one whose node equals the thread's `caller` (the request came from that very member). Otherwise, with no lock held, it asks the member at `/api/network/data/take` with `release: true`. A lease that ran out is asked for too: its member couldn't renew while this server or the network was away and went on with its rooms. With `inline: true` the member puts the changes it didn't send yet into its answer; one of a build before that sends them on a trip of its own and answers after the home wrote them. Then it stands in line for the player (in a transaction of its own when the caller has none) and calls `take_over`, which writes these changes and ends the lease. No answer: print a warning to `std::cerr` and count `taken_without_answer` (last changes may be lost); answer: count `taken_back`. The lease is sealed only when the token still matches and only after the player is locked: the row of the lease stays locked until the transaction ends, and a `grant` that got the player first would wait for it while it holds the mutex. Callers: `get_entry`, `list_entries`, `set_entry`, `delete_entry`, `increment_entry`, and `grant`.

#### `ask(node, path, body)` (private)
A call to a member that waits at most `kMemberWait`. A member that gossip knows as dead isn't asked at all, so a dead server doesn't cost two seconds for each of its players. A slow one is asked every time: it may still hold changes, and it can be slow just because the run that asks holds rows its changes wait for.

#### `forward(database, game, player, name, arguments)`
Sends one single write of the home to the member that holds the data. Returns nullopt (home must do it itself) when `writing_changes`, when in a transaction (it may read and write more, so the data is taken back instead), when no lease, an expired lease, or the holder is the caller. Else calls `/api/network/data/apply` with the name (`set`, `delete`, `increment`) and arguments, waiting 2 s. If the member did not answer at all (`error().status == 0`) it logs, counts, ends the lease (`end_leases`), and returns nullopt, so the home writes (the member's un-sent changes are lost). Unless the member may have had the call (`may_have_run`) and the write isn't the same twice, an increment or one with a version: that throws `http::AnswerLost`, a client gets `connection_lost`. If there is another error or the reply has no `"answer"`, returns nullopt and the lease stays. On success counts `forwarded` and returns the whole answer. Edge: when a non-network error happens the home then writes via `before_access`, which will take the lease back.

#### `grant(database, game, player, member, start)`
Lends the player's data to a member (the member asks over the network layer). Returns JSON `{token, entries, space}` or nullopt. Steps:
1. Reject if the player id is not 36 chars or the player is not in that game.
2. Under the lock: if the home took it back less than 1 s ago (`kept`), return nullopt (member must use the network for now). Find out if another member holds a lease, also one that ran out.
3. If another member holds it, call `before_access(..., true)` first, outside any transaction (the other member writes on another thread).
4. Open a `Transaction` and lock only the player row, it writes no player data (`FOR UPDATE`): this waits for home code that is mid-transaction.
5. If this same member already has a lease that still holds, given to the same `start`: extend it (memory + `UPDATE data_leases`), return token, all entries (read under a `WritingChanges` guard) and `seq`, the newest change number written under it (changes wait for the row of the player, so the two belong together). No `space` field in this case. A member that started again gets a new lease: changes of the run before it may still be on their way, and their higher numbers would make the first changes of now look old. A lease that ran out isn't given again either.
6. If another member took it while we waited, return nullopt.
7. Make a new token with `auth::random_token(16)`. Compute `space`: the owner's account limit minus the total used (`usage::account_limit`, `account_totals(...).total()`), at least 0; it is a guess because other servers write at the same time. Read all entries.
8. `INSERT ... ON CONFLICT (game_id, player_id) DO UPDATE` into `data_leases`. Then, under the lock, move an older lease of the player with its numbers and the marks of the keys (`marks_of`, read under the lock of the row) to `sealed`, so a late change of it still counts on a key nobody wrote since, and store the new one. Then commit, without the lock: the row of the player is locked until then, so the next one that wants the data finds the lease. A commit that fails takes the lease out of the memory again. Count `granted`.
Called by `rooms/network.cpp`. Note the new lease's `written` map is empty.

#### `renew(database, member, keep, release)`
The member calls this regularly. `release` is a list of tokens it gives up: those of its own leases end (`end_leases`). `keep` is a list of tokens it still uses: those of its own leases live 30 s longer and come back in the answer. One that ran out while a server or the network was away goes on too, unless somebody else needed the data meanwhile. The member treats the others as gone. Each token counts once however often it is named, what is no text is skipped, and the lookups take the mutex a thousand at a time. The rows get their new time in one statement without the mutex; a row that somebody holds is left out (`SKIP LOCKED`), its lease is about to end, and the time in the table is only read after a restart. Called by `rooms/network.cpp`.

#### `struct Change`, `enum class Outcome`, `version_of`, `written_of` (private)
`Change` is one change on its way into the database: `token`, `key`, `number`, `value` (empty deletes the key), `game` and `player`. `Outcome` says how a try went: `Written`, `Known` (written before), `Waits` (somebody else holds the player or the numbers of the game), `Closed` (the home took the data back), `Missing` (the player is gone), `Full`, `TooManyKeys`. `mark_of` reads the mark of a key now, empty without the key. `written_of` finds the numbers of a lease (`Written`), wherever it is by now; the caller holds the mutex. `fits` says whether a change has a good key and a value the game could keep: rooms check that themselves, a server that sends something else gets nowhere with it.

`read_change` turns the JSON of a member into a `Change`, empty when it is no object. `apply` writes the value or deletes the key under a `WritingChanges` guard, for whoever holds the rows.

#### `take_over(database, lease_key, token, changes)` (private)
The end of a lease in the transaction of the caller, who stands in line for the player. It reads the marks of the keys, writes the changes that came with the answer of the member (those with a higher number than the last one written), and seals the lease with the marks from before. The same changes come once more with the next trip of the member. What `after_commit` does decides how they are taken then: once the transaction is saved their numbers and the new marks are noted and they are `Known`; when it was undone nothing was noted, the keys still have their old marks, and they are written like any late change. A change that doesn't fit the plan is left to the trip, its room hears of it there.

#### `write_change(database, change, in_line)` (private)
Tries one change in a transaction of its own. It needs the row of the player and the row of the game in `game_storage`, the numbers every write of player data moves, and it never waits for one of them while it holds the other: a run of the home may hold the numbers and be about to take this very player, both would wait for each other. When it can't have both it holds nothing and gives `Waits`. The next tries come with `in_line`, the time that is left: they stand in line for the numbers of the game first, holding nothing, because every write of the game does and one that only looks whether they are free would never get them in a busy game.

With both rows it looks at the lease again. A number that was written already is `Known`. A lease that was taken back gives `Closed`, unless the home left this key alone (its mark is still the one from the end of the lease) and nobody has a new lease of the player: then the change is still the newest value and is written, and its mark takes the place of the old one for the next late change. An exception takes the number back, so the next try or the next trip brings the change again.

#### `write_changes(database, member, game, changes, gone, failed, wait = 5 s)`
Applies changes a member made under its leases. Each change is an object `{token, key, seq, op, value}`; fields of another type count as missing, and one that doesn't fit (`fits`) goes to the failed list with the start of its key. For each: under the mutex find the lease by token, among the open ones and the ones taken back lately. The token of one that was taken back goes into `gone`. A token nobody knows adds the change to the failed list as "the lease is gone". A lease of another member or of another game than this trip's (`game_id`) opens nothing. Otherwise it tries `write_change` under a `WritingChanges` guard until the change is through, from the second try on in line and with 5 ms (`kChangeRetry`) between two of them; a deadlock and a row that took too long are just another try. All changes of a trip together wait `wait` (5 s, half a second when the trip before this one waited already), after that it throws `http::Busy`: the member gets a 503 and brings the whole trip again, what is written already is known then. Every other failure that may pass (`passes()`) ends the trip for the same reason. A change that comes `Closed` is added as "the game took the data of the player back before this change came". A write that is refused (storage full, too many keys, the player is gone) adds an item to `failed`; other exceptions add their `what()`; each is noted as written, so it is told once (`never`, `first_time`). The failed list is filled also when this throws, it goes to the logs; the member gets `gone` and drops its copies of those players. Called by `rooms/network.cpp`.

#### `set_caller(member)`
Stores, for this thread, which member sent the request being handled (empty string for none). `network.cpp` sets it before handling and clears it after. This is how `before_access`/`forward` know that a call from the lease holder itself must not call back to that member.

#### `load(database)`
At start, before the first port opens: deletes the rows of `data_leases` that ran out more than an hour ago, reads the others and rebuilds `active` and `by_token` with the remaining seconds. One that ran out while this server was away is loaded too: its member went on with its rooms and brings their changes now. Called from `main.cpp`. `written` starts empty; a member goes on counting its numbers, so nothing it sends looks old.

#### `forget_stale(database)`
Ends (`end_leases`) the leases nobody renewed for an hour (`kStaleLife`) after they ran out. Called once a minute from `rooms/remote_data.cpp`.

#### `report()`
Returns one log line about the leases since the last report, and resets the counters (`exchange(0)`). If any lease was taken without an answer, it also sends an alert via `site::alerts::tell`, and another one when changes came too late to be written (`changes_lost`). Returns an empty string when nothing happened and no lease is active. Called from `rooms/remote_data.cpp` in a periodic loop.

### `backend/src/data/routes.cpp` — HTTP routes of player data

Constant `kMaxRules = 200`.

#### `access_name(access)` (private)
`Access` to the text `"public"`, `"server"` or `"private"`.

#### `text_field(body, name)` (private)
Gets a string field of a JSON object, or `""` if missing or not a string.

#### `entry_json(entry, access)` (private)
Entry to JSON: `key`, `value` (parsed), `version`, `updatedAt`, `access` (text).

#### `read_version(params, version)` (private)
Reads the optional `version` field. Missing or null: fine, version stays empty (no check). Must be a non-negative integer else returns false. Note version 0 is valid and means "the key must not exist".

#### `write_answer(result, entry, access)` (private)
Makes the HTTP answer for a `Write`: VersionConflict gives 409 `version_conflict`, TooManyKeys 403 `too_many_keys`, NotANumber 409 `not_a_number`, StorageFull 403 `storage_full`, NoPlayer 404 `player_not_found`, Done gives body `{"entry": {...}}`.

#### `run_call(access, player, method, params)` (private)
The core of a client call, after the player is signed in. Loads the rules from `access.settings`. A `playerId` param can name another player (must be a UUID, else 400 `invalid_player`); `own` is true if it equals the caller.
- `data.list`: lists the owner's entries; others see only Public keys, the player sees all of its own. Returns `{"entries": [...]}`.
- Then the key must pass `valid_key` (else 400 `invalid_key_name`).
- `data.get`: returns the entry if own or Public; a private key of someone else gives the same 404 `key_not_found` as a missing key (it hides existence).
- Anything else needs `own` (else 403 `not_your_data`) and a non-Server key (else 403 `read_only_key`), and a valid version (400 `invalid_version`).
- `data.set`: needs `value` that is `storable` (400 `invalid_value`), dump size at most `kMaxValueSize` (413 `value_too_large`), then `set_entry`.
- `data.delete`: `delete_entry`; failure gives 409 `version_conflict` if a version was sent, else 404 `key_not_found`. Success body `{}`.
- `data.increment`: param `by` must be a number (400 `invalid_amount`), then `increment_entry`.
- Anything else: 404 `unknown_method`.
Note: the value is not checked against the 100 key count here; that is inside `set_entry`.

#### `http_call(request, method)` (private)
Entry for a client HTTP route. Parses the JSON body, requires a JSON content type (`auth::is_json`) and an object (else 400 `invalid_request`). `players::request_access(request, "data")` checks the game API key and that the `data` module is on (else 401 `invalid_key`). `check_gate` can stop the request (for example a gate/limit; unclear exactly). Then `client_call`. Answers go through `players::name_protocol`, which labels the response (unclear what it adds).

#### `panel_call(request, run)` (private)
Common code for panel writes. Requires a JSON object body, a signed-in user (401 `not_signed_in`), a `gameId` the user owns (`games::find_game`, else 404 `game_not_found`), and a `playerId` that exists in that game (404 `player_not_found`). Then calls `run(game, player, rules, body)` with the rules parsed from the game's data settings.

#### `panel_list(request)` (private)
GET `/api/game/data?id=<game>&playerId=<player>`. Same checks as `panel_call` but from query values. Returns every entry with its access (no filtering).

#### `panel_set(request)` (private)
Panel write. Validates key (400 `invalid_key_name`), value and version together (`storable`, `read_version`; any failure gives 400 `invalid_value`, there is no `invalid_version` here) and size (413 `value_too_large`), then `set_entry` with the optional version. Ignores access rules (a Server key may be written).

#### `panel_delete(request)` (private)
Panel delete: `delete_entry` with no version; false gives 404 `key_not_found`. The key name is not checked with `valid_key` here (an odd name just finds nothing).

#### `change_rules(request)` (private)
POST `/api/game/data/rules`. Needs a signed-in user, `defaultAccess` a known access, `keys` an object of at most 200 entries, each key name valid and each access known (else 400 `invalid_rules`). It stores `{defaultAccess, keys}` as the settings of module `"data"` via `games::set_module_settings`; if the game id is not a UUID or the call fails, 404 `game_not_found`. Replaces the whole rule set.

#### `ansekai::data::client_call(access, method, params, token)`
Public. Looks up the player from the token with `players::session_player`: Missing gives 401 `not_signed_in`, Expired 401 `token_expired`, Active continues to `run_call`. Also called from `players/routes.cpp` (line with `reply(client_call(...))`), so the same calls work through the other connection types, not only HTTP ("every connection ends here").

#### `ansekai::data::add_routes(router)`
Registers the routes, called from `main.cpp`. Client routes (POST, through `players::add_client_route`): `/api/data/get`, `/api/data/list`, `/api/data/set`, `/api/data/delete`, `/api/data/increment`, each bound to its method name. Panel routes (`RouteMode::Blocking`, meaning they may block a thread on the database): GET `/api/game/data`, POST `/api/game/data/set`, `/api/game/data/delete`, `/api/game/data/rules`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMaxValueSize` | 12 KB | largest JSON value text of one key (also reused by other modules as a small-JSON limit) |
| `kMaxKeysPerPlayer` | 100 | keys per player per game |
| `kMaxKeySize` (data.cpp) | 128 | longest key name |
| `kMaxValueDepth` (data.cpp) | 32 | deepest nesting of a stored value |
| `kMaxRules` (routes.cpp) | 200 | most per-key rules in one rules update |
| `kLeaseLife` | 30 s | a lease lives this long after the last renew |
| `kStaleLife` | 1 h | a lease that ran out still takes changes until somebody else needs the data, for this long at most |
| `kSealedFor` | 120 s | a lease that was taken back is remembered this long |
| `kHomeKeeps` | 1 s | after the home took data back, it is not lent again this soon |
| `kMemberWait` | 2 s | most time a home request waits for a member |
| `kChangeRetry` | 5 ms | the pause between two tries of a change whose rows are taken |
| module settings JSON | `{"defaultAccess": ..., "keys": {...}}` | access rules stored in the `data` module of the game |
| error codes | see `write_answer` and `run_call` | 400/401/403/404/409/413 names |

## Things that bite

- `line_up` has to run inside a `Transaction`, its locks end with it. The order is always the numbers of the game (`game_storage`) and then the player; a new writer of player data calls it before anything else. `grant` locks only the player and waits for no other row meanwhile. `write_change` stands in line for the numbers holding nothing and takes the player only when its row is free.
- `before_access` must never be called with the lease mutex held: it makes a network call and the member writes on another thread. The code unlocks first. `seal` is the opposite: it must be called with the mutex held. Never ask the database under the mutex, one slow row would hold up the player data of every game. `line_up` comes before `seal`, never after it.
- `WritingChanges` must wrap any write done for a lease, or the code would ask the member to give the data back in the middle of writing its changes.
- `set_entry`/`increment_entry` do `json::parse(value)`/`json::parse(amount)` for the forward arguments; bad JSON text throws. The route code always passes dumped JSON.
- A `StorageFull` or other failure returns without `commit`, so the write rolls back. Keep it so.
- `delete_entry` returning false does not say if the key was missing or the version was old.
- Private keys of another player answer 404, not 403, on purpose; keep it so for `data.get`.
- Server access stops clients from writing, but server-side code (plugins, panel) still writes.
- Lost changes: if a member does not answer, the home takes the data back without its last changes. A change that comes after the home needed the data is left out too. `report()` alerts for both, and the log of the room names the keys.
- The ids of a game and a player go through `db::id` before they become a key of `active`. Code that adds a function here does the same.
- `parse_rules` reads settings every call (no cache), so a rules change applies on the next request.
- `forwarded_write` maps any unknown member error to `TooManyKeys`.
- Never edit an old migration (`012_player_data.sql`, `014_storage_usage.sql`, `084_data_leases.sql`); add a new numbered one.

## How to change it

1. **Add a new client operation (for example `data.append`)**: add the SQL function in `data.cpp` and declare it in `data.hpp` (copy `increment_entry`: forward, `before_access(true)`, Transaction, `take_place`, `fits_plan`, commit, `watch::data_changed`). Add the method branch in `run_call` in `routes.cpp` and a line in `add_routes`. If a member may hold the data, add the same name to the member side of `/api/network/data/apply` (the route is in `rooms/network.cpp` and calls `rooms::remote_data::apply`) and handle it in `forwarded_write` / the return.
2. **Add a new access level**: add a value to `Access` in `data.hpp`, handle it in `access_from`, `known_access`, `access_name`, then decide read/write behavior in `run_call`. The panel and the site UI (Data rules) must learn the new word.
3. **Change a limit**: edit `kMaxValueSize` or `kMaxKeysPerPlayer` in `data.hpp`, `kMaxKeySize`/`kMaxValueDepth` in `data.cpp`, or `kMaxRules` in `routes.cpp`. `kMaxValueSize` must stay below the request size (16 KB) and other modules use it too.
4. **Change lease timings**: edit the constants at the top of `leases.cpp`. Make sure the member renews more often than `kLeaseLife` (the member side lives in `rooms/remote_data.cpp`).
5. **Add a new panel route**: write a function in the anonymous namespace of `routes.cpp` (use `panel_call` for body-based calls) and register it with `router.add(..., RouteMode::Blocking)` in `add_routes`. Add a line to `CHANGELOG.md` under Unreleased.
