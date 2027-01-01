# backend-storage — part 1: the file storage (database rows, Kura bytes, upload/download routes)

## What this part is

Ansekai is a backend for games. A game developer makes a "game" in the panel, and the players of that game talk to the Ansekai server. **Storage** is the module that keeps **files** for a game: avatars, screenshots, level files, anything a player or the developer uploads. Each file has a name, a content type (like `image/png`), a size, an owner (a player, or nobody when the panel or server code made it), an access level, and an optional folder.

A file is two things at once. The **row** (who, what name, what size, what access) lives in the PostgreSQL tables `storage_files`, `storage_folders` and `storage_trash`. The **bytes** live in **Kura** (Kura = the Ansekai object store, built on **Tsunagi**, the io_uring network and file engine). All games share one Kura bucket called `files`. The Kura key of a file is `<gameId>/<fileId>/<random>` (the random part is 16 hex characters), called the file's `object`. The object name is never shown to anyone. The file id (a UUID) is what finds a file, for the whole life of the file.

The part has four files. `storage.hpp` and `storage.cpp` hold the logic with no HTTP: opening the store, disk-space reservations, validation of names and folders, database queries, signed links, the sweep that deletes dead bytes, and the daily comparison of the store with the database. `routes.hpp` and `routes.cpp` hold the HTTP side: the JSON calls (`info`, `list`, `url`, `update`, `delete`), the streamed upload and download, the panel routes, and the "tunnel" that lets the same upload and download work over a WebSocket or a WebTransport stream.

Words used below: **main** = the central Ansekai server. **node** = one server of the fleet that hosts games. **home** = the node a game lives on; a game's files live on its home. **plugin** = a Luau script that runs on the server for a game (it uses `server_call`). **module** = one feature of a game (storage is one module, with its own settings). **plan** = the subscription of the account that owns the game; it limits file size and total space. **account** = the user that owns games. **cloud saves** = the account-wide space budget shared by Player Data, Realtime Database, cache on disk and files. **world** = a physics scene file (worlds also keep their bytes through `put_object`). **Exchange** = the HTTP layer's object for a streamed body (it has `write`, `finish`, `read`).

## How it works from start to finish

```
startup (main.cpp)      storage::open(path)        -> opens Kura store, makes bucket "files"
                        storage::add_routes(router)
                        open_tunnel handed to the WebSocket and WebTransport servers
main.cpp (own thread)   storage::run(...)          -> removes dead bytes, compacts now and then, compares store and database

UPLOAD  (HTTP POST /api/storage/upload, or a tunnel head {"method":"upload"})
  open_tunnel (tunnel only): build a fake HTTP head, run site::gate
  open_upload
     caller_of      : who is this? game key (+ player token) or panel cookie
     checks         : folder, content type, name, access, size vs plan
     reserve        : hold disk + account room for the bytes
     begin_file     : pick id + object name, insert storage_trash row (due in 1 day)
     -> Upload exchange
  Upload::write  (each piece) -> counts bytes and time -> Kura writer
  Upload::finish -> Kura writer finishes -> thread pool -> commit_file
     commit_file (one transaction): count limit, INSERT/UPDATE storage_files,
                  storage-full check, DELETE the trash row, COMMIT
     fail -> refuse_file: trash row due at once, the next sweep drops the bytes

DOWNLOAD (HTTP GET /api/storage/file, or a tunnel head {"method":"download"})
  open_download: find file, signed link OR key/cookie, readable?, gate, ETag, Range
  Download::finish -> headers ; Download::read -> pieces of 256 KiB, metered

JSON CALLS (POST /api/storage/info|list|url|update|delete)
  http_call -> client_call(access, "storage.xxx", params, token)
  (WebSocket etc. call client_call directly; plugins call server_call)

SWEEP: rows of storage_trash that were due two days ago -> does a row still name the bytes? -> Kura remove -> delete the row
LOOK:  once a day, the names in the store against the rows of the database, both ways
```

The key idea: **bytes first, row second**. The bytes are written to Kura, and only when they are safely on disk does `commit_file` make the file visible. Before writing, a `storage_trash` row says "if nothing claims these bytes in a day, delete them". The commit removes that row. A deleted or replaced file also leaves its object in the trash, where it waits two days: a backup of the database from before still names it.

## Files

### `include/ansekai/storage/storage.hpp` — public interface of the storage logic

Declares constants, the data types (`Settings`, `File`, `FilePage`, `Folder`, `NewFile`, `Commit`, `Reservation`) and every function of `storage.cpp`. Headers include only what they need; Kura is forward declared.

#### `kBucket`
The name of the one Kura bucket: `"files"`. Every game shares it. A key starts with the game id. Used everywhere bytes are read, written or removed.

#### `kMaxNameSize`, `kMaxFolderSize`, `kMaxFolderPart`, `kMaxFolderDepth`
Limits of names and folder paths: name up to 255 bytes, folder path up to 512 bytes, one folder part up to 100 bytes, at most 16 levels. Used by `valid_name` and `clean_folder`.

#### `kMaxReadSize`
1 MiB. The most `read_bytes` will read into memory at once (for server code such as plugins).

#### `kMaxUrlSeconds`, `kDefaultUrlSeconds`
Longest life of a signed link (7 days) and the default (1 hour). Used by `sign_url` and by `url_json` in routes.cpp.

#### `struct Settings`
What a game's storage module allows. Fields: `player_uploads` (true: players may upload; false: only the panel), `max_file_size` (default 10,000,000 bytes), `default_access` (`"private"`), `max_files_per_player` (100), `file_road` (`"auto"`: where the bytes travel). The plan has the last word on size (see `max_file_size`). Built by `parse_settings`.

#### `struct File`
One file row: `id`, `game_id`, `owner_id` (empty for a file of the panel or server code), `name`, `content_type`, `size`, `etag`, `access` (`private`, `players` or `public`), `folder` (like `avatars/2026`, empty means the root), `object` (Kura key, never shown), `created_at`, `updated_at` (UTC ISO strings).

#### `struct FilePage`
A page of a list: `files` and `next`, the id to pass as `after` for the next page (empty at the end).

#### `struct Folder`
A folder directly under the open one: `name`, `path`, and `files` and `bytes` counted at any depth inside it.

#### `struct NewFile`
What an upload asks to become: `id`, `game_id`, `owner_id`, `name`, `content_type`, `access`, `folder`, `object`, and `replace` (true when the id already exists and only its bytes change).

#### `enum class Commit`
Result of `commit_file`: `Done`, `NotFound` (replace of a file that is gone, or an unexpected error), `StorageFull` (the plan's space is full), `TooManyFiles` (the player is at its file limit, or the game at the one of its plan).

#### Declared functions
`open`, `store`, `disk_full`, `has_room`, `Reservation` plus `reserve`, `known_access`, `valid_name`, `clean_folder`, `valid_content_type`, `parse_settings`, `known_file_road`, `file_road`, `max_file_size`, `find_file`, `list_files`, `list_folders`, `make_folder`, `move_folder`, `delete_folder`, `begin_file`, `commit_file`, `refuse_file`, `refuse_later`, `update_file`, `delete_file`, `sign_url`, `signature_valid`, `read_bytes`, `put_object`, `get_object`, `object_size`, `run`, `file_json`, `folder_json`. Each is explained under `storage.cpp` below.

### `include/ansekai/storage/routes.hpp` — public interface of the HTTP side

Includes the router, the stream types and `players.hpp`.

#### `add_routes(http::Router &router)`
Registers all `/api/storage/...` routes (game clients) and `/api/game/storage...` routes (panel). Called once from `main.cpp`.

#### `open_tunnel(head, peer, secure, context, body_size)`
Opens an upload or download from a JSON head instead of an HTTP head. The head is JSON: `{"method":"upload","key","token","size","name","access","folder","id","contentType"}` or `{"method":"download","key","token","id","offset","length"}`. It runs on the thread pool. `body_size` is set to the number of bytes of an upload. A returned `Response` (the error side of the `std::expected`) means "no". Called through function pointers handed to the WebSocket and WebTransport servers in `main.cpp`.

#### `file_road(const players::GameAccess &)`
Where the bytes of files of a game client go, from the module settings and the connection mode.

#### `client_call(access, method, params, token)`
Runs one JSON call of a game client. A public file answers without a player.

#### `server_call(access, method, params)`
Runs one JSON call of a plugin (called from `plugins/vm.cpp`; `client_call` is also called from `players/routes.cpp` for the non-HTTP connections). It stands on the side of the server, so it reaches every file of its game.

### `src/storage/storage.cpp` — the logic: store, reservations, validation, queries, links, sweep

#### Constants of the file
- `kMinFileSize` = 1000: smallest `maxFileSize` setting that `parse_settings` accepts.
- `kMaxFilesPerPlayer` = 10000: biggest `maxFilesPerPlayer` setting it accepts.
- `kMinFiles` = 10000: files an account may have on every plan, in all of its games on this server together.
- `kBytesForFile` = 16 KB: and one more for this much of the cloud saves of the plan, when that gives more. The store keeps the name of every file in memory.
- `kMaxFoldersInGame` = 10000: empty folders of a game that the panel made.
- `kSweepBatch` = 200: rows asked for at once. `kSweepFor` = 3 seconds: a sweep goes on with batch after batch for this long, more than a client can throw away between two sweeps.
- `kSweepPeriod` = 5 seconds: the time between two sweeps.
- `kCompactEvery` = 120: compaction every 120th sweep, about every 10 minutes. `kCompactInNeed` = 6: every 6th one while the disk is short of space.
- `kShareEvery` = 12: every 12th sweep, once a minute, `keep_to_share` runs. `kMostWaitingOfGame` = 2 GB and `kMostFilesWaiting` = 10000: bytes and number of the deleted files that wait for one game. `kMostFilesOfAccount` = 50000: how many wait for all games of an account together, deleted ones too.
- `kMostRefused` = 100000: refused uploads that wait in memory for the next sweep.
- `kLookPage` = 1000: objects or rows that one step of the comparison looks at, a step runs with a sweep.
- `kFirstLook` = 10 minutes: the first comparison comes this long after the start, or after `ANSEKAI_FILE_CHECK` when that is shorter.
- `kShortShare` = 10: a tenth of the disk above the reserve is where deleted bytes stop waiting.
- `kCompactBelow` = 0.5: a Kura segment with less than half live bytes is rewritten.
- `kMaxContentTypeSize` = 127.
- `kMaxReserve` = 512 MiB, `kReserveShare` = 20: the space uploads leave free (the smaller of 512 MiB and a twentieth of the disk), because the Kura log and a compaction need it.
- Macro `ANSEKAI_FILE_COLUMNS`: the list of columns every file query selects, in the order `file_from` expects. `owner_id` becomes empty text when NULL, and the two timestamps are formatted as UTC `YYYY-MM-DDTHH:MM:SSZ`.

#### Private state: `opened_store`, `opened_path`
The Kura store and its path, set by `open`. Global to the process.

#### `file_from(const Row &)` (private)
Turns a database row (12 columns in the order of `ANSEKAI_FILE_COLUMNS`) into a `File`. Uses `std::stoll` for size. It dereferences every column, so a NULL column would be a bug (the macro removes NULL from `owner_id`).

#### `signature_of(database, file, expires)` (private)
HMAC-SHA256 hex of `id.expires.etag.access`, keyed by the game's token secret (`players::token_settings(...).keys.secret`). Because the etag and the access are inside, **new bytes or a changed access kill every link made before**. Called by `sign_url` and `signature_valid`.

#### `unix_now()` (private)
Current time in seconds since the epoch.

#### `open(path)`
Opens the Kura store on a private Tsunagi loop (64 entries), waiting for the async result with `wait_for`. If the bucket `files` is missing it creates it. Throws `std::runtime_error` if the store or bucket fails. Runs before the server starts (`main.cpp`, path from `config.storage_path` or `<source>/storage`). Stores the store and path in the globals. When Kura found changes it couldn't read (`unread_records`: whole records behind a broken place of its log, or some that are missing at the end of one), it writes a log line and tells the admins: the store goes on with what it could read, keeps the rest in a `.log.broken` file and compacts nothing until the next start.

#### `disk_full()`
True when `has_room(0)` is false, meaning the disk is under its reserve. `write_failure` in routes.cpp uses it to decide between "storage_failed" and "disk_full".

#### Reservation state: `reserved_mutex`, `reserved_total`, `reserved_of`
A mutex, the total of reserved bytes, and a map account id to reserved bytes. They count uploads on their way.

#### `Reservation::~Reservation()`
Gives the reserved room back, under the mutex: subtracts `bytes` from the total (never below zero) and from the account entry, erasing the entry at zero. The `Upload` exchange holds the reservation by `shared_ptr`, so the room is freed when the upload object dies, however it ends.

#### `reserve(bytes, account, account_used, account_limit, refusal)`
Holds room for an upload. Under the mutex it checks two things. First `has_room(reserved_total + bytes)`: if not, `refusal = "disk_full"`. Then the bytes against what is left of the account, `account_limit - account_used`: if they don't fit, `refusal = "storage_full"`. Both are written so that no sum runs over, whatever size the caller names. Both return `nullptr`. Otherwise it adds to the totals and returns a `Reservation`. Why it exists: uploads that each fit alone could fill the disk together. `account` is any name that shares a limit: `open_upload` uses the account, `worlds::keep_upload` the worlds of a game.

#### `has_room(bytes)`
Asks `std::filesystem::space` for the store's path. The reserve is `min(512 MiB, capacity/20)`. It returns true if `available >= reserve` and `available - reserve >= bytes`. If the disk cannot be asked (error), it returns true: "the write tells".

#### `store()`
Returns the open Kura store. Dereferences `opened_store` with no check, so it must only be called after `open`.

#### `known_access(access)`
True for `private`, `players`, `public`.

#### `valid_name(name)`
A name must be 1 to 255 bytes with no control characters (below 0x20), no 0x7f, no `"` and no backslash. It goes into headers and the panel, so these characters could break them. The name is only shown; the id finds the file.

#### `clean_folder(folder)`
Strips slashes at both ends, then checks: total size at most 512; every part non-empty, at most 100 bytes, not `.` or `..`, no leading or trailing space, no control characters or backslash; depth at most 16. Returns the cleaned path, or `nullopt` when it cannot be used. Empty input gives an empty string (the root), which is valid. Example: `"/avatars/2026/"` becomes `"avatars/2026"`; `"a/../b"` gives `nullopt`.

#### `valid_content_type(type)`
Needs a slash that is not first or last, size at most 127, and only letters, digits and `/ + - . ; = _` and space. It goes back out as a header, so only header-safe letters are allowed.

#### `parse_settings(text)`
Parses the module's settings JSON with no throw. A non-object gives defaults. Keys: `playerUploads` (bool), `maxFileSize` (integer, at least 1000), `defaultAccess` (a known access), `fileRoad` (a known road), `maxFilesPerPlayer` (integer 1 to 10000). Bad values fall back to the defaults.

#### `known_file_road(road)`
True for `auto`, `http`, `websocket`, `webtransport`.

#### `file_road(settings, mode)`
If the setting is not `auto`, the setting; otherwise the connection mode string of the module (`mode`).

#### `max_file_size(database, game_id, settings)`
Looks up the plan of the game's owner and returns the smaller of the setting and `max_file_size` of the plan (`auth::plan_or_free`). Returns 0 when the game is not found.

#### `find_file(database, id)`
`SELECT` one row of `storage_files` by id. Empty means no such file. Note: it does not check the game; callers compare `game_id`.

#### `list_files(database, game_id, owner_id, folder, after, limit, shared_only)`
Lists files newest first (`created_at DESC, id DESC`) with keyset paging: `after` is the id of the last file of the previous page, and the query uses `(created_at, id) < (that file's)`. It asks for `limit + 1` rows; the extra row only decides whether `next` is set (`next` is the id of the last file in the page). Filters: `owner_id` (optional), `folder` (optional; exactly that folder, not its children), `shared_only` (leaves out `private` files in SQL, before paging, so the page and cursor tell nothing about private files of others).

#### `list_folders(database, game_id, owner_id, folder, shared_only)`
Gives the folders right under `folder`, with count and total bytes of everything at any depth inside. It builds a CTE `paths` of the folder column of files plus the rows of `storage_folders` (empty folders; only when no owner is asked, because empty folders belong to nobody). Then it cuts the first path part after the prefix with `split_part`, groups and sorts by lowercased name. Example: files in `a/b` and `a/c/d` listed under `a` give folders `a/b` and `a/c`.

#### `make_folder(database, game_id, path)`
Inserts into `storage_folders`, ignoring duplicates. It counts and inserts in one transaction after `db::line_up("folders:" + game)`, so two at once can't both take the last place; false means that the game has `kMaxFoldersInGame` already (the route answers 403 `too_many_folders`). Parent folders show up by themselves because `list_folders` cuts paths.

#### `move_folder(database, game_id, from, to)`
Returns false if `from` or `to` is empty, they are equal, or `to` is inside `from`. In one transaction it rewrites `folder` of all files at or under `from`, copies the empty-folder rows to the new prefix, and deletes the old rows. Returns true. Prefix rewrite uses `substr(folder, length(from)+1)`.

#### `delete_folder(database, game_id, path)`
Empty path gives 0. In one transaction it stands in line for the numbers of the game (`data::line_up`), deletes every file row at or under the path (`DELETE ... RETURNING`, counted by a CTE) and the empty-folder rows. Returns how many files went. The bytes are not deleted here; see Things that bite.

#### `begin_file(database, file)`
Picks an id when empty (`gen_random_uuid()`), builds `object = game_id/id/<random>`, where `<random>` is `auth::random_token(8)` (8 random bytes as 16 hex characters), and inserts a `storage_trash` row due in one day. Returns the completed `NewFile`. Why: if the server dies mid-upload, the sweep cleans the bytes later.

#### `commit_file(database, file, size, etag, settings, result)`
Makes the upload visible in one transaction.
1. Stand in line (`data::line_up`): the numbers of the game, then the player when there is one, so two uploads cannot both take the last place. If there is an owner and this is not a replace, count the player's files and return `TooManyFiles` at the limit.
2. A replace does `UPDATE storage_files` (name only changes when non-empty, new content type, size, etag, object) restricted to the id and game, and to the owner when there is one. A new file does `INSERT`. No row returned gives `NotFound`.
3. Asks the account's used space (`storage_bytes + file_bytes`); the database trigger already counted this row. If `usage::saves_fit` says no, returns `StorageFull`.
4. For a new file: counts the files of the account, an empty one is a file too (`game_storage.files`, migration 185). The ones of a deleted game count until it is purged, or a new game in its place would have room again. More than `kMinFiles` or `storage_bytes of the plan / kBytesForFile`, whichever is more, gives `TooManyFiles`. The trigger holds the row of the account by now, so uploads at once count each other.
5. Deletes the trash row for the new object and commits. Returns `Done`.
A trash row that isn't there anymore means that the sweep took the bytes, so the file is refused with `NotFound`: it would point to nothing.
Early returns leave the `Transaction` to roll back when it goes out of scope (it is not committed). The caller then gives the new bytes up with `refuse_file`.

#### `refuse_later(file)`
The same as `refuse_file` for a thread that can't wait for the database, or while the database is away. It keeps the file in memory, the next sweep gives it up. Past `kMostRefused` the bytes wait a day for their row in the trash.

#### `refuse_file(database, file)`
Gives up the bytes of an upload that became no file. One statement writes the trash row with the due time `-infinity`, so the next sweep takes it: nobody ever saw these bytes, they don't wait like the ones of a deleted file. It writes the row again when it is gone, and it does nothing when a `storage_files` row names the object: a commit whose answer got lost did make the file. Called by `Upload::commit`.

#### `update_file(database, game_id, id, name, access, folder, result)`
`UPDATE` with `COALESCE`: only given fields change; `updated_at = now()`. Returns false when no row. Changing access changes the link signature (access is signed).

#### `delete_file(database, game_id, id)`
Deletes the row. Returns whether a row went. The bytes stay two days (`ANSEKAI_KEEP_DELETED`), less when the disk gets short of space. It stands in line for the numbers of the game first (`data::line_up`), like everything that changes files. Database triggers put the object into `storage_trash` (`storage_files_removed` and `storage_files_changed` in `177_count_by_statement.sql` insert the old object with its size and `due_at = now()` on a DELETE, or on an UPDATE that changes the object; they also move the account's `file_bytes` counters, once for each statement).

#### `sign_url(database, file, seconds)`
Clamps seconds to 1..7 days and returns `/api/storage/file?id=...&expires=...&signature=...`. Anyone with the link can read the file until it expires.

#### `signature_valid(database, file, expires, signature)`
Parses `expires` strictly (digits only), rejects past times, recomputes the signature, and compares with `CRYPTO_memcmp` (constant time).

#### `read_bytes(file)`
For server code. Refuses files bigger than 1 MiB. Uses the thread's own loop (`thread_loop()`), gets a reader from Kura and fills a string in a loop. Returns empty on any failure or a short read. Called by `plugins/vm.cpp`.

#### `put_object(object, bytes)`
Writes bytes into the bucket under a name of the caller's choice (not a file of the module, for example a world file). Prints to stderr on failure; returns whether it worked. A `storage_trash` row with that name removes them later, unless a version of a world names them by then. Called by `worlds/routes.cpp`.

#### `get_object(object, max_size, range)`
Reads such bytes, or a byte range `(offset, length)`. Empty when missing, when `remaining()` is above `max_size`, or when the disk fails. Called by `worlds/shapes.cpp`, `worlds/routes.cpp`, `rooms/network.cpp`.

#### `object_size(object)`
Size by Kura `head`, empty when missing. Called by `rooms/network.cpp`, `worlds/routes.cpp` and the comparison.

#### `kUuid` and `kNamed` (private)
A piece of SQL that answers whether a row of the database names the object `o`. It knows the two shapes of names the server makes: `<game>/<file>/<random>` is looked up in `storage_files`, `worlds/<game>/<hash>` in `world_versions`, both by an index. The whole name has to be the one the row stands for, a name whose ids are written in capitals is nobody's. Any other shape counts as named, so nothing the server doesn't know is touched.

#### `missing_space()` (private)
The bytes the disk of the files is short of: less than a tenth of the disk (`kShortShare`) above the space uploads leave free. Zero while there is enough, or when the disk can't be asked.

#### `enum class Taken` and `take_out(database, loop, object, keep)` (private)
Takes one object out of the trash in one transaction. It locks the row if it is still due (`FOR UPDATE SKIP LOCKED`; a row somebody else holds is left for later and gives `Held`), asks `kNamed`, removes the bytes from Kura when no row names them, deletes the trash row and commits: `Gone`. `NotFound` of Kura counts as removed. The row stays locked until the bytes are gone, so an upload that brings the same bytes again waits and stores them after it. Another error of Kura is printed and gives `Failed`, the row stays for the next try.

#### `take_all(database, loop, query, values, keep, until, enough)` (private)
Takes what a query finds out of the trash, a batch of `kSweepBatch` after the other. It stops when a batch is not full or nothing of it went, at a problem of the store, at the time `until`, or once `enough` bytes went. Gives the bytes that went.

#### `refuse_waiting(database)` (private)
Gives up the uploads that `refuse_later` kept. An error of the database puts the one it tried back and ends the sweep.

#### `learn_sizes(database)` (private)
Trash rows without a size get it from the store, `kLookPage` in one sweep: rows from before the sizes, and those of a world.

#### `keep_to_share(database, loop, until)` (private)
Keeps what waits of the deleted files of one game under `kMostWaitingOfGame` bytes and `kMostFilesWaiting` files, and of an account under `kMostFilesOfAccount`. They are outside of its plan. One query adds the sizes up by game from the newest and gives the rows past a limit, so the oldest go.

#### `sweep(database, keep_deleted)` (private)
One round, `kSweepFor` at most. `refuse_waiting` and `learn_sizes` first. Then the trash rows whose `due_at` was at least `keep_deleted` ago, the oldest first. While the disk is short of space (`missing_space`) the biggest rows go before their time, until as many bytes went as are missing, and the store is compacted at once. Every `kShareEvery`th round it calls `keep_to_share`. Every `kCompactEvery`th round (`kCompactInNeed` when short of space) it compacts the store (`kCompactBelow` = 0.5); a `Busy` result is ignored, other errors are printed.

#### `class Look` (private)
One comparison of the store with the database, a page of `kLookPage` at a time. A backup of one of them that was put back is from another moment than the other, this finds what doesn't fit.
- `step(database, keep_deleted)`: does the next page, true when everything was looked at. First the objects of the store, then the rows of `storage_files`, then the versions of worlds.
- `objects(...)`: lists a page of names and puts those no row names into the trash, due after twice `keep_deleted`. With the wait of the sweep that is three times as long as for a deleted file, time to notice that the wrong backup was put back. A name with other letters than the server uses is left alone.
- `rows(...)`: asks Kura for the size of every object a page of rows names. One that is missing is counted when a row still names it.
- `tell()`: writes the numbers to the log. Files without their bytes also become an alert, once for the same loss.

#### `run(stop, keep_deleted, check_every)`
The loop of the thread that looks after the files, started by `main.cpp` with `ANSEKAI_KEEP_DELETED` and `ANSEKAI_FILE_CHECK`. Every 5 seconds it does one `sweep` and, while a comparison runs, one step of it. The first comparison starts 10 minutes after the start, the next ones `check_every` after the last one ended. An exception is printed and the next round goes on; it ends a comparison that runs, half of one says nothing, and the next one starts 10 minutes later at the latest. The loop ends with the stop token.

#### `file_json(file)` and `folder_json(folder)`
JSON as the SDK sees it. File keys: `id`, `name`, `contentType`, `size`, `etag`, `access`, `folder`, `ownerId` (null when no owner), `createdAt`, `updatedAt`. Folder keys: `name`, `path`, `files`, `bytes`. The Kura object name is never included.

### `src/storage/routes.cpp` — the HTTP side

#### File constants
`kReadPiece` = 256 KiB (bytes per read to the socket), `kDefaultPageSize` = 50, `kMaxPageSize` = 100, `kMaxSettingFileSize` = 5,000,000,000 (biggest `maxFileSize` the panel will save).

#### `write_failure(error)` (private)
Maps a Kura write error to a response: `TooLarge` gives 413 `file_too_large`; else `NoSpace` of Kura, or `disk_full()`, gives 507 `disk_full`; else 500 `storage_failed`.

#### `named(response, access)` (private)
Adds header `X-Ansekai-Files` (where this game wants file bytes to go, from `file_road(access)`) and runs `players::name_protocol`. Every answer to a game client goes through it.

#### `text_field(body, name)` and `optional_text(body, name)` (private)
Read a string field of a JSON object: the first gives an empty string when missing or not a string; the second gives `nullopt`.

#### `page_size(body)` (private)
Reads `limit`, clamped to 1..100; default 50 when missing or not an integer.

#### `readable(file, player)` (private)
True when the file is `public`, or there is a player and the file is `players` or owned by that player. A private file of someone else looks the same as a file that is not there.

#### `session_of(game_id, token, player)` (private)
Empty token: no player, no error. Otherwise `players::session_player` gives `Missing` (401 `not_signed_in`), `Expired` (401 `token_expired`) or `Active` (fills `player`). Returns a response only on failure.

#### `page_json(page, shown, folders)` (private)
Builds `{files, folders, next}`; each file passes through the `shown` filter (used to hide files the caller cannot read).

#### `folder_param(params, folder)` (private)
No `folder` key or null: returns true and leaves `folder` empty (meaning "every folder"). A string is cleaned by `clean_folder`; a non-string or invalid path returns false. An empty string means the root.

#### `url_json(file, params)` (private)
Reads `expiresIn` (seconds, default one hour); outside 1..7 days gives 400 `invalid_expiry`. Returns `{url}` from `sign_url`.

#### `update_json(game_id, file, params)` (private)
Reads optional `name`, `access`, `folder`; validates each (400 `invalid_folder`, `invalid_file_name`, `invalid_access`); calls `update_file`; 404 `file_not_found` if gone; returns `{file}`. Shared by clients, plugins and the panel.

#### `file_of(game_id, params)` (private)
Reads `id`, checks it is a UUID, finds the file and returns it only if it belongs to the game. Authorization (who may do what) is decided before by the caller.

#### `http_call(request, method)` (private)
Handler of the five JSON routes. Needs a JSON body that is an object (400 `invalid_request`). `players::request_access(request, "storage")` finds the game by key (401 `invalid_key`), then `check_gate` (stopped game, limits, addresses). Calls `client_call` and wraps with `named`.

#### `url_encode(text)` (private)
Percent-encodes everything except letters, digits and `-._~`. Used to build the fake query in `open_tunnel`.

#### `shown_inline(content_type)` (private)
Decides inline versus attachment. Strips parameters after `;`, trims, lowercases. Inline only for `audio/*`, `video/*`, and a fixed list (png, jpeg, gif, webp, avif, bmp, x-icon, vnd.microsoft.icon, text/plain, application/json). HTML and SVG are never inline, because opened on the site they would run script with the opener's session.

#### `disposition(name, content_type)` (private)
Builds `Content-Disposition`: `inline` or `attachment`, an ASCII `filename` (non-ASCII bytes become `_`) and RFC 5987 `filename*=UTF-8''...`.

#### `class Upload : Exchange` (private)
Takes the body of an upload into Kura. Members: context, `NewFile`, `Settings`, `metered_`, a Kura `ObjectWriter`, `holding_` (bytes kept alive until Kura's callback), `failure_`, the `Reservation`, `size_` (what its head said it brings), `received_` and `started_`.
- `write(bytes, done)`: opens `cpu::Scope` for the game (CPU accounting); if already failed or the writer cannot start, `done(false)`. It counts what arrives: more than `size_` ends with 413 `file_too_large`, a piece that comes later than `time_for` allows with 408 `upload_too_slow`. Otherwise keeps the bytes and writes; on error stores a `write_failure` response.
- `finish(answer)`: if failed, answers with the stored failure. Else finishes the writer; on success it submits `commit` to the thread pool in the lane `files:<game>` of the group `game:<game>`, so finished uploads take of the share of their game, and posts the answer back on the loop; the job holds an `http::Returning`. If the pool is busy it answers `busy_response` and gives the bytes to `refuse_later`.
- `time_for(bytes)` (private): the time an upload may have taken when so many bytes came, `kUploadGrace` and a second for every `kSlowestUpload` bytes, `kMaxUploadTime` at most.
- `start()` (private): lazily creates the Kura writer with the content type; stores a failure if it cannot.
- `commit(size, etag)` (private, thread pool): calls `commit_file` in try/catch. On `Done`: if metered, `usage::meter().add_files(game, 0, size)`; answers 200 for a replace or 201 for a new file with `{file}`. Otherwise it gives the bytes up with `refuse_file`, or with `refuse_later` when the database doesn't take that, and answers 503 `database_unavailable` when the database was away or too slow, 403 `storage_full`, 403 `too_many_files`, or 404 `file_not_found`.

#### `class Download : Exchange` (private)
Reads a file out of Kura in pieces. A Kura reader keeps its bytes even if the file is replaced meanwhile.
- `finish(answer)`: opens a Kura reader (with the range if any); 404 `file_not_found` when Kura says NotFound, else 500 `storage_failed`. Builds the response: status 206 with a range else 200, the content type, length, and headers `ETag`, `Accept-Ranges: bytes`, `Cache-Control` (public one hour for public files, private max-age 0 else), `Content-Disposition`, `X-Content-Type-Options: nosniff`, `Content-Security-Policy: sandbox`, `Referrer-Policy: no-referrer`, and `Content-Range` for ranges.
- `read(piece)`: reads up to 256 KiB; end or error sends an empty piece; when metered it adds the byte count to the game's file traffic (`add_files(game, bytes, 0)`).

#### `struct Caller` (private)
Who sends an upload or download: `game_id`, `settings`, `player` (signed-in player of a client), `panel` (true for the panel), `metered` (only game clients cost money), `access` (of a client).

#### `class Hinted : Exchange` and `hinted(exchange, access)` (private)
A wrapper that forwards to an inner exchange and runs the final response through `named`, so uploads and downloads also carry the `X-Ansekai-Files` header. `hinted` wraps only when there is an access (a game client); the panel is not wrapped.

#### `caller_of(request, panel_game)` (private)
Decides who calls. If there is an `X-Ansekai-Key` header or a `key` query value: `players::find_access` (401 `invalid_key`), `check_gate` with an empty mode (HTTP stays open for the bytes whatever the module wants), parse settings, and the session of the token (a player, optional). Else the panel: `auth::request_user` (401), on a node the ticket of the main must name this game (404 `game_not_found`), `games::find_game` (404), and if the game's home is another server the main answers 421 `wrong_home` with the home URL. Panel callers have `panel = true`, `metered = false`.

#### `open_upload(request, body_size, context)` (private)
The long gate before an upload, in order: caller; folder; content type default `application/octet-stream`; a client needs a player (401) and `player_uploads` (403 `uploads_disabled`); the panel is refused for a stopped game (`games::refuse_stopped`: 423 `game_locked`, 403 `account_suspended`) and may name a `playerId` (must exist in the game, else 404 `player_not_found`); content type valid; `id` query means replace (the file must be in this game, and a client must own it, else 404; the owner stays the old owner, and a client keeps itself); default access from settings; name valid unless a replace without a name; access known; `body_size` at most `max_file_size`; then the reservation (disk full gives 507, else 403 `storage_full`) using the account's used space minus the old size on a replace. At last `begin_file` and the `Upload`. All refusals go through `players::client_cors`.

#### `open_download(request, size, context)` (private)
Finds the file by `id` (404). If a `signature` is given and valid, the link is enough (an img tag cannot send headers); then it still loads the game access and runs `check_gate`, because a link must not skip a stopped game, overage limit or the address rules (404 when the game access is gone). A signature that is present but invalid gives 403 `link_expired`. With no signature: `caller_of`, the file must belong to the game and be `readable` for a client (panel sees all). Then `If-None-Match` equal to the etag gives 304. Then `parse_range` (416 with `Content-Range: bytes */size` when invalid). Returns a `Download`.

#### `panel_game(request, game_id)` (private)
Panel user plus a UUID game id, then `games::find_game` for that user.

#### `panel_list(request)` (private)
`GET /api/game/storage?id=&playerId=&after=&folder=`. Validates, lists a page (50), folders only on the first page, and adds the whole game's `count` and `bytes`. Returns `{files, folders, folder, next, count, bytes}`.

#### `panel_change(request, run)` (private)
Common frame of panel calls on one file: JSON body, game by `gameId`, file by `fileId`, then runs the lambda.

#### `folder_call(request, run)` (private)
Common frame of panel folder calls: JSON body, game by `gameId`, then runs the lambda with the game id and body.

#### `change_settings(request)` (private)
`POST /api/game/storage/settings`. Needs `playerUploads` (bool), `maxFileSize` (1000 to 5,000,000,000), `maxFilesPerPlayer` (1 to 10000), `defaultAccess`, optional `fileRoad` (default `auto`); else 400 `invalid_settings`. Saves with `games::set_module_settings(..., "storage", ...)`; 404 when the game is not the user's.

#### `storage::client_call(access, method, params, token)`
`storage.list`: needs a signed-in player (401). `playerId` lists another player; then `shared_only` is true (private files and their folders hidden). Default owner is the caller. Returns files and, on the first page with a folder given, folders. Other methods (`info`, `url`, `update`, `delete`): `id` must be a UUID (400 `invalid_file`); the file must exist in the game and be `readable` (else 404). `info` and `url` stop there. `update` and `delete` need the player to be the owner (403 `not_your_file`). Unknown method gives 404 `unknown_method`.

#### `storage::server_call(access, method, params)`
Like `client_call` with no player rules: `storage.list` can filter by any `playerId`, shows everything (private too); the other methods find the file in the game and run `info`, `url`, `update` or `delete`.

#### `storage::open_tunnel(head, peer, secure, context, body_size)`
Parses the JSON head (400 `bad_request`). Header injection guard: `key`, `token`, `contentType` must not contain CR or LF. For `upload`: `size` is required (unsigned number, else 400 `invalid_size`; above `http::kMaxBodySize` 413 `file_too_large`); copies `name` (always), `access`, `folder`, `id` (when not empty) into a query string; sets `body_size`; builds a fake `POST /api/storage/upload` head with `Content-Length` and `Content-Type`. For `download`: query `id`; `GET /api/storage/file`; `offset` and `length` become a `Range` header. Unknown method gives 400 `unknown_method`. Adds `Host: tunnel`, `X-Ansekai-Key` and `Authorization: Bearer`. It parses it with `http::parse_head`, sets `peer` and `secure`, runs `site::gate` (so the same gate applies), then calls `open_upload` or `open_download`. This way one set of checks serves every transport.

#### `storage::add_routes(router)`
Registers:
- `POST /api/storage/info`, `/list`, `/url`, `/update`, `/delete` via `players::add_client_route` calling `http_call`.
- `POST /api/storage/upload` and `GET /api/storage/file` as stream routes, plus CORS preflight for both.
- Panel (all `RouteMode::Blocking`): `GET /api/game/storage`, `POST /api/game/storage/settings`, `/update`, `/delete`, `/folder` (make; 201 `{path}`; the path must not be empty), `/folder/move` (answers `{path}` of the target; 400 `invalid_folder` on a bad path or a move into itself), `/folder/delete` (returns `{files}` count), `/url`.

#### `storage::file_road(access)`
`file_road(parse_settings(access.settings), access.mode)`.

### `src/storage/objects.cpp` — every file for the locked copies

`ansekai-backup` runs as root and can't open the store, because only one program may have it open. So the server gives it the bytes.

- `of_root(request, path)`: is it the run of root. The request comes from this machine, not over TLS, and has the token as a bearer that stands in `config.copy_token_path` right now. The file is read for each request, it is there only while the backup runs. Compared in constant time.
- `list(request, token, alone)`: `GET /objects?bucket=&after=`, 1000 files in the order of their keys with size, type and SHA-256, and with `account`, the owner of the game in the key (`name_accounts`): `ansekai-copies` lets no account fill the room of all. `ansekai --objects` has no database and leaves it out. The buckets are `files` and `site`, a bucket this server never made is empty.
- `Download`: `GET /objects/bytes?bucket=&key=`, the bytes in pieces of 256 KB.
- `add_routes(router, config)`: both. The gate of the site lets the two paths through on every role, whoever isn't root gets 404.
- `serve(config)`: `ansekai --objects`, a server on 127.0.0.1 with these two routes and nothing else, without a database.
- `put(config)`: `ansekai --put-objects`. Reads a line (`said_in`), looks whether the store has that file with that hash, and else writes it (`put_one`): the hash is counted on the way and the file only shows when it fits. A file that doesn't fit, or whose name the store refuses, is counted as `wrong` and the next one comes. A line that isn't one, or an end in the middle, ends it with 1. The last line on stdout says how many were written, there before, and wrong.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kBucket` | `files` | the one Kura bucket |
| `kMaxNameSize` | 255 | longest file name |
| `kMaxFolderSize` | 512 | longest folder path |
| `kMaxFolderPart` | 100 | longest folder part |
| `kMaxFolderDepth` | 16 | deepest folder |
| `kMaxReadSize` | 1 MiB | most `read_bytes` reads |
| `kMaxUrlSeconds` | 604800 (7 days) | longest signed link |
| `kDefaultUrlSeconds` | 3600 | default signed link |
| `kMinFileSize` | 1000 | smallest `maxFileSize` setting |
| `kMaxFilesPerPlayer` | 10000 | biggest `maxFilesPerPlayer` setting |
| `kMinFiles`, `kBytesForFile` | 10000, 16 KB | files of an account in all of its games on this server: 10000, or one per 16 KB of the plan when that is more |
| `kMaxFoldersInGame` | 10000 | empty folders of a game |
| `kSweepBatch` / `kSweepPeriod` / `kSweepFor` | 200 / 5 s / 3 s | trash rows asked for at once, time between sweeps, time of one |
| `kCompactEvery` / `kCompactInNeed` | 120 / 6 | sweeps between compactions, and while the disk is short of space |
| `kShareEvery` | 12 | sweeps between two looks at the share of each game |
| `kMostWaitingOfGame` / `kMostFilesWaiting` | 2 GB / 10000 | bytes and number of its deleted files that wait |
| `kMostRefused` | 100000 | refused uploads that wait in memory for a sweep |
| `kShortShare` | 10 | short of space: less than a tenth of the disk above the reserve is free |
| `kLookPage` / `kFirstLook` | 1000 / 10 min | names per step of the comparison, its first start |
| `kMaxUploadTime` | 12 h | longest upload |
| `kUploadGrace` / `kSlowestUpload` | 5 min / 16 KB a second | after the first an upload brought at least the second for every second it took |
| `ANSEKAI_KEEP_DELETED` | 172800 s | how long the bytes of a deleted file stay |
| `ANSEKAI_FILE_CHECK` | 86400 s | how often store and database are compared |
| `kCompactBelow` | 0.5 | segment rewritten below this live share |
| `kMaxContentTypeSize` | 127 | longest content type |
| `kMaxReserve` / `kReserveShare` | 512 MiB / 20 | free space kept: min(512 MiB, disk/20) |
| `kReadPiece` | 256 KiB | download read size |
| `kDefaultPageSize` / `kMaxPageSize` | 50 / 100 | list page sizes |
| `kMaxSettingFileSize` | 5,000,000,000 | biggest `maxFileSize` the panel saves |
| `Settings.player_uploads` | true | players may upload |
| `Settings.max_file_size` | 10,000,000 | per-file limit (also capped by plan) |
| `Settings.default_access` | `private` | access of a file with none given |
| `Settings.max_files_per_player` | 100 | per-player file count |
| `Settings.file_road` | `auto` | `auto`, `http`, `websocket`, `webtransport` |
| trash delay (in `begin_file`) | 1 day | when abandoned bytes are swept |

Access levels: `private` (owner and the panel), `players` (any signed-in player of the game), `public` (anyone).

## Things that bite

- **Bytes first, row second.** `commit_file` is the only place a file becomes visible. If you add a path that writes bytes, you must also add a `storage_trash` row first and remove it on commit.
- **Failed commits must give the object up.** `Upload` calls `refuse_file` or `refuse_later` on every way that ends without a file. Without it, the bytes would wait for a day and then two more.
- **A new shape of object names needs `kNamed`.** A name it doesn't know counts as named, the sweep would drop the trash row and keep the bytes for good.
- **Never call `store()` before `open`.** It dereferences a null pointer. `store()` doesn't check.
- **Reservation lifetime.** The room is returned in the destructor of `Reservation`, held by the `Upload`. If you copy the bytes count elsewhere, do not double release.
- **Locks.** `reserved_mutex` is held during `has_room` (a filesystem call); keep it short. `commit_file`, `delete_file` and `delete_folder` stand in line first (`data::line_up`: the numbers of the game, then the player row); keep that order, then files, to avoid deadlocks. The transaction is not committed on early returns, it relies on rollback in the destructor.
- **Threads.** The `Upload::commit` and all database work run on the thread pool with `db::thread_connection()`; Kura calls run on the loop. `read_bytes`, `put_object`, `get_object` and the sweep use `thread_loop()` and block on `wait_for`, so they must not run on the network loop.
- **Links carry the etag and access.** Replacing bytes or changing access invalidates old links on purpose.
- **A signed link still passes the gate.** It does not skip stopped games, limits or address rules.
- **Metering.** Only game clients are metered (`metered`); the panel is free. Download bytes are added per piece; upload bytes on commit.
- **UUID check before SQL.** Every id from a client goes through `core::is_uuid`, which knows ids only in small letters. Skip it and a bad id throws in a `::uuid` cast.
- **Replace keeps the owner.** A client can only replace its own file; the panel can replace any file of the game.
- **Folders are just text.** A file's folder is a column; `storage_folders` only holds empty folders. Moving a folder rewrites prefixes with `substr`.
- **Inline types are a security list.** Adding HTML or SVG to `shown_inline` would let uploaded script run on the site origin. `Content-Security-Policy: sandbox` is a second guard.
- **Tunnel newline guard.** `open_tunnel` builds raw header text from JSON. The CR/LF check on `key`, `token`, `contentType` stops header injection; other values go through `url_encode`.
- **Migration names.** The tables come from `020_storage.sql` and `021_storage_folders.sql`; migrations are append-only, never edit them.

## How to change it

1. **Add a new JSON call (e.g. `storage.copy`).** In `routes.cpp`, add the method name to the check in `client_call` and handle it (after the ownership checks), then add a branch in `server_call`; register the route with `add("/api/storage/copy", "storage.copy")` in `add_routes`. If the logic needs SQL, add a function to `storage.hpp` and `storage.cpp`. Write the CHANGELOG line.
2. **Add a new file field (e.g. a description).** Add a column in a NEW migration (never edit `020`), add it to `File`, to `ANSEKAI_FILE_COLUMNS` and to `file_from` (same order), to the `INSERT` and `UPDATE` in `commit_file` and `update_file`, to `file_json`, and parse it in `open_upload` and `update_json`.
3. **Add a new setting.** Add the field to `Settings`, read it in `parse_settings` with a range check, check and save it in `change_settings`, and use it where needed. Panel UI and SDKs read the JSON key.
4. **Add a new access level.** Change `known_access`, `readable`, the SQL in `list_files` and `list_folders` (the `access <> 'private'` filters), and think about the signature (access is signed).
5. **Allow a new inline type.** Add it to the `kShown` array in `shown_inline` (and change the array size). Only types that cannot run script.
6. **Add a new transport field to the tunnel.** Add the key in the `open_tunnel` loop that copies query fields; make sure `open_upload` reads it with `request.query_value`.
