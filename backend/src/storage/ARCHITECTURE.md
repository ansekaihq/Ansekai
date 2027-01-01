# storage: architecture

This file explains how the `storage` module is built and why. For every function, read [`guide/en/backend-storage/part-1.md`](../../../guide/en/backend-storage/part-1.md). The module index is [`README.md`](../../../guide/en/backend-storage/README.md). A Turkish copy of this file is [`ARCHITECTURE.tr.md`](ARCHITECTURE.tr.md).

Words first. **Ansekai** is a self-hosted game backend. **Tsunagi** is the io_uring network and file engine under it. **Kura** is the object store built on Tsunagi. **Main** is the central server. A **node** is another server that hosts games. A **home** is the node a game lives on. A **plugin** is a Luau script that runs on the server for a game. A **module** is one feature of a game with its own settings. The **panel** is the web site where a developer manages games. A **plan** is the subscription of the account that owns the game.

The module keeps the files of a game: rows in PostgreSQL, bytes in Kura. Headers are in `backend/include/ansekai/storage/`, code in `backend/src/storage/`.

## 1. The parts and how they talk

```
 clients (HTTP json)   players/routes.cpp (WS, WT)    plugins/vm.cpp     panel
        |                        |                          |               |
        v                        v                          v               v
  http_call --------> client_call (rules of a player)   server_call     panel_* handlers
  upload / file ----> open_upload / open_download  <---- open_tunnel (fake HTTP head)
        |                        |
        +-----------+------------+
                    v
              routes.cpp   (Upload, Download, Hinted, caller_of, readable)
                    |
                    v
              storage.cpp  (validation, SQL, reservations, links, sweep, Kura helpers)
               |        |          |
               v        v          v
          PostgreSQL   Kura     usage / players / auth (plans, token secret, saves_fit, meter)

 main.cpp, a thread of its own --> storage::run      main.cpp start --> storage::open, add_routes

 ansekai-backup (root) --127.0.0.1 with a token--> objects.cpp (list, bytes) --> Kura
 ansekai --objects, ansekai --put-objects --------> objects.cpp, without a server
```

- `storage.cpp` has no HTTP. It knows the database, Kura, disk space and signatures.
- `routes.cpp` has the HTTP side and the rules of who may do what. It calls `storage.cpp`.
- `objects.cpp` gives every file of the store to root of this machine and takes them back. It knows Kura and nothing of games.
- `routes.cpp` also depends on `players` (game access, sessions), `site::gate`, `games` (find a game), `auth` (panel user), `usage` (metering, CPU scope).

## 2. Main data flows

### Upload (HTTP, or a tunnel head)

```
 client --POST /api/storage/upload--> open_upload
     caller_of -> folder, type, player, stopped game (panel)?, replace?, name, access, size vs plan
     reserve  (disk + account room)             refuse: 507 disk_full / 403 storage_full
     begin_file: id + object, INSERT storage_trash (due in 1 day)
     -> Upload exchange
 body pieces --> Upload::write --> counts the bytes and the time --> Kura ObjectWriter   (loop thread)
 end         --> Upload::finish --> writer finish --> thread pool --> commit
 commit (thread pool, one transaction, commit_file):
     data::line_up (numbers of the game, player row), count files -> INSERT or UPDATE storage_files
     -> account space check (usage::saves_fit) -> files of the game -> DELETE trash row -> COMMIT
 ok   : 200 (replace) or 201 (new) with {file}, meter upload bytes
 fail : refuse_file, trash row due at once, 403 storage_full / too_many_files, 404 file_not_found
 busy : no thread for the commit (503), or the database is away (503 database_unavailable): refuse_later, the next sweep does it
```

A body that brings more than the size its head named ends with 413 `file_too_large`, one that takes more than 12 hours (`kMaxUploadTime`) with 408 `upload_too_slow`. So does one that brought less than 16 KB for every second after its first five minutes (`kSlowestUpload`, `kUploadGrace`): the store can't take back the space of what was deleted around the bytes of an upload before it ends.

### Download

```
 GET /api/storage/file?id=... (&signature, &expires)  or tunnel head
 open_download: find file
     signature present: valid? -> still load game access + check_gate ; invalid -> 403 link_expired
     else: caller_of (key/cookie), file in game, readable
     If-None-Match == etag -> 304 ; Range -> http::parse_range (416 if bad)
 Download::finish -> Kura reader -> headers (200 or 206)
 Download::read   -> 256 KiB pieces -> socket, each piece metered (clients only)
```

### JSON calls

```
 POST /api/storage/info|list|url|update|delete -> http_call -> players::request_access + check_gate
   -> client_call(access, "storage.xxx", params, token) -> named() adds X-Ansekai-Files
 plugins: server_call (no player rules, sees every file of its game)
```

### Sweep and comparison

```
 storage::run, every 5 seconds on a thread of its own:
   sweep:  three seconds at most
           refused uploads that waited in memory -> refuse_file; rows without a size get it from the store
           trash rows that were due ANSEKAI_KEEP_DELETED ago (two days), oldest first, 200 at once
           take_out, one transaction each: lock the row -> does a row still name the bytes? -> Kura remove -> DELETE row
           every 12th sweep  -> keep_to_share: at most 2 GB and 10,000 deleted files wait for one game, the oldest go first
           every 120th sweep -> Kura compact (segments under 50% live bytes)
           disk short of space -> the biggest go before their time until enough is free, then compact at once
   Look:   once per ANSEKAI_FILE_CHECK (a day), first 10 minutes after the start, 1000 names per step
           objects of the store no row names -> trash; rows whose bytes are missing -> log and alert
```

### Files for a locked copy

```
 ansekai-copies pack: writes 256 random bits into /run/ansekai-copy.token (root:ansekai 640), takes the file away at its end
   GET /objects?bucket=files|site&after=<key>  -> 1000 at most: key, size, type, sha256, account (whose game the key names)
   GET /objects/bytes?bucket=&key=             -> the bytes as they are
 on a new machine, without a server:  ansekai-copies unpack ... | ansekai --put-objects
   a line of JSON (bucket, key, type, size, sha256), its bytes, the next line
```

The routes answer 404 to everyone else: without the file of the token, with another token, over TLS or from another address. They aren't below `/api`, so Caddy never leads here. `ansekai --objects` opens the store and serves these two alone, for the last copy of a server that was stopped to be moved. `--put-objects` skips what is there with the same hash, and leaves out a file whose bytes aren't the ones its line names.

- Deleted bytes wait two days so that a backup of the database from the night before still finds them.
- `take_out` asks the database before it removes anything (`kNamed`): bytes that a file or a version of a world names stay, whatever the trash says.
- "Short of space" is a tenth of the disk above the space uploads leave free.

## 3. State and where it lives

| State | Where | Notes |
|---|---|---|
| File rows | PostgreSQL `storage_files` | the truth about what exists (migration `020_storage.sql`) |
| Empty folders | PostgreSQL `storage_folders` | migration `021_storage_folders.sql`; non-empty folders are just the `folder` column |
| Dead or pending bytes | PostgreSQL `storage_trash` (`object`, `due_at`, `bytes`, `game`) | triggers add old objects with their size on delete or object change, `game` comes from the name; `-infinity` means nobody ever saw them, they don't wait |
| Space counters | `users.file_bytes`, `game_storage.file_bytes` | kept by the triggers `storage_files_added`, `storage_files_changed` and `storage_files_removed`, once for each statement |
| Monthly traffic | `storage_usage` table and the `usage` meter | download bytes cost money |
| File bytes | Kura bucket `files`, key `<gameId>/<fileId>/<random>` | on disk under `config.storage_path` |
| Opened store and path | process globals `opened_store`, `opened_path` | set once by `open`, which locks the folder (`flock`) until the process ends: two programs on one store would write over each other |
| Token for the files of the store | `/run/ansekai-copy.token` (`ANSEKAI_COPY_TOKEN`) | written by root for each run, read anew for each request |
| Reserved bytes | process memory: `reserved_total`, `reserved_of` (by account) | lost on restart, which is fine: reservations only live while an upload runs |
| Refused uploads | process memory: `refused` | a restart leaves them to their row in the trash, due after a day |
| Sweep counter | a `static int` in `sweep` | decides when to compact |
| Place of a comparison | a `Look` in `run` | lost on restart, the next one starts from the beginning |

Rules: a file exists only if its `storage_files` row exists. A key in Kura without a row is garbage, and a trash row will remove it; one that has no trash row either gets it from the daily comparison.

## 4. Threads and locks

- Network loop: HTTP exchanges, `Upload::write`, `Upload::finish`, `Download::read`, Kura calls of uploads and downloads.
- Thread pool (`context_.blocking`): `Upload::commit` (lane `files:<game>` in the group `game:<game>`) and all database work of the panel routes (`RouteMode::Blocking`). They use the thread's own database connection (`db::thread_connection()`).
- `storage::run` has a thread of its own, started by `main.cpp`. A compaction may take long, nothing else waits for it.
- `read_bytes`, `put_object`, `get_object` and the sweep use the thread's own loop (`thread_loop()`) and block with `wait_for`. They must not run on the network loop. `object_size` calls Kura `head` directly.
- `reserved_mutex` guards the reservation counters. It is held while `has_room` asks the filesystem, so keep that short.
- `Reservation` is held by `shared_ptr` inside `Upload`; the destructor gives the room back under the mutex.
- Database locks: `commit_file`, `delete_file` and `delete_folder` call `data::line_up` first (the numbers of the game, then the player row), so two uploads of one player cannot both take the last place. Keep the order: numbers of the game, player row, then files. `make_folder` waits in line under the game (`db::line_up`) before it counts.
- `take_out` holds the lock of one trash row until its bytes are gone. An upload that brings the same bytes again (a world) writes its trash row first, so it waits for that lock and stores the bytes after it.
- `Transaction` rolls back when it leaves scope without `commit()`. Early returns of `commit_file` rely on this.

## 5. How it fails and recovers

| Failure | What happens |
|---|---|
| Server dies mid-upload | the `storage_trash` row (due in 1 day) lets the sweep delete the bytes later |
| Kura write fails | `write_failure`: 413 `file_too_large`, 507 `disk_full` or 500 `storage_failed`; the reservation is released |
| Commit refused or throws | `refuse_file`: the trash row is due at once (best effort), error answer 403/404; a commit that did make the file keeps its bytes |
| The trash row is gone at the commit | `NotFound`: the sweep has the bytes already, no file may point to them |
| Thread pool busy at finish | `busy_response`; `refuse_later`, the next sweep gives the bytes up |
| Database away at the commit | 503 `database_unavailable`; `refuse_later`, the bytes go once it is back |
| Kura remove fails (not `NotFound`) | `sweep` prints and stops; the row stays; next tick retries |
| Kura says `NotFound` on remove | counted as removed |
| Compaction `Busy` | ignored |
| Kura found a broken place in its log at the open | a log line and an alert; the store goes on with what it read and compacts nothing until the next start |
| A backup of the database or of the files is put back | the comparison sends bytes no row names to the trash, they leave six days later (three times `ANSEKAI_KEEP_DELETED`), and tells the admins about files without their bytes |
| Disk cannot be asked | `has_room` says yes; the write then tells the truth |
| Store cannot open at start, or another program has it open | `open` throws `std::runtime_error`, the server does not start |
| Replace while a download runs | the Kura reader keeps its bytes; the old object goes to trash |
| Delete of a file | row goes; a trigger puts the object in trash due now; the sweep removes the bytes two days later, sooner when the disk is short of space |

## 6. Security boundaries

Trusted: the database, Kura, the config, the game secret. Not trusted: every HTTP field, header, query value, JSON key, the tunnel head, the size in it, and file names.

What is checked:

- Game identity: the `X-Ansekai-Key` (or `key`) via `players::find_access`/`request_access`; stopped games, limits and address rules via `check_gate`. A signed link also passes `check_gate`.
- Player identity: the token via `session_of` (`not_signed_in`, `token_expired`).
- Panel identity: `auth::request_user` and `games::find_game` for that user; a node checks the ticket of the main; a wrong home gets 421 `wrong_home`. Nothing new goes into a locked game or one of a held account, from the panel either (`games::refuse_stopped`).
- Ownership: `readable` (a private file of another player looks like a missing file), `not_your_file` for update and delete, replace only of own file for clients.
- Input: `is_uuid` before any SQL `::uuid` cast, `valid_name`, `clean_folder`, `valid_content_type`, `known_access`, settings ranges.
- Header safety: names and content types cannot hold control characters or quotes; the tunnel refuses CR and LF in `key`, `token`, `contentType` and percent-encodes the rest.
- Response safety: `shown_inline` allows only types that cannot run script; `Content-Security-Policy: sandbox`, `X-Content-Type-Options: nosniff`, `Referrer-Policy: no-referrer`.
- Links: HMAC-SHA256 of `id.expires.etag.access` with the game's token secret, compared in constant time (`CRYPTO_memcmp`), at most 7 days.
- Private files in lists: `shared_only` filters in SQL before paging, so cursors leak nothing.
- Object names are never sent to clients, only to root of this machine (`objects.cpp`).

## 7. Performance limits

- Download reads in 256 KiB pieces (`kReadPiece`); upload size is bounded by `min(maxFileSize, plan max)`.
- Lists: page size 50 default, 100 max, keyset paging on `(created_at, id)` with indexes `storage_files_game` and `storage_files_owner`.
- `list_folders` scans all file paths of a game or player (a CTE over files and folders). (unclear: how it behaves on a game with a very large number of files; there is no test of that in the files read.)
- `move_folder` and `delete_folder` are one transaction over every file under the path.
- `read_bytes` at most 1 MiB; `get_object` limited by the caller's `max_size`.
- A sweep works for three seconds at most, a step of the comparison looks at 1000 names; compaction every 120th sweep.
- Disk keeps free `min(512 MiB, disk/20)`.
- Per-player file count default 100, max setting 10000. An account has 10000 files in all of its games on this server, deleted ones that aren't purged yet included, or one per 16 KB of the cloud saves of its plan when that is more, and a game 10000 empty folders: Kura keeps the name of every object in memory.

## 8. How it is tested

- [`backend/tests/e2e/storage.py`](../../tests/e2e/storage.py): `test_storage` (settings defaults, upload, replace, access, folders, links, limits) and `test_file_tunnels` (upload and download over the non-HTTP transports, sizes no disk has, many files in one session) and `test_file_check` (bytes no row names go, bytes a row names stay). `faults.py` has `test_refused_upload`: the database goes away between the bytes and the file. The tests run with `ANSEKAI_KEEP_DELETED=0` and `ANSEKAI_FILE_CHECK=5`. This file also has `test_cache`, which is not about storage files.
- [`backend/tests/e2e/way_back.py`](../../tests/e2e/way_back.py): `test_files_in_copies`, the routes for root with every wrong way to ask, and the way of every file into a pack and back into an empty store.
- Unit tests for `valid_name`, `clean_folder` or `shown_inline`: (unclear: none found in `backend/tests/*.cpp`).
- The e2e run needs the live server, PostgreSQL and `psql` (the test writes SQL directly).

## 9. How to add or change

1. **New JSON call (e.g. `storage.copy`).** In `routes.cpp`: add the method to the check and handler in `client_call`, add a branch in `server_call`, register the route in `add_routes`. Put SQL in `storage.cpp` and declare it in `storage.hpp`. Add an e2e check and a CHANGELOG line.
2. **New file field.** New migration (never edit `020`/`021`). Update `File`, `ANSEKAI_FILE_COLUMNS` and `file_from` (same order), the `INSERT` and `UPDATE` in `commit_file`/`update_file`, `file_json`, and parse it in `open_upload` and `update_json`.
3. **New setting.** Field in `Settings`, range-checked read in `parse_settings`, check and save in `change_settings`, use it where needed. The panel and SDKs read the JSON key.
4. **New access level.** Change `known_access`, `readable`, the `access <> 'private'` filters in `list_files` and `list_folders`, the table check in a new migration, and think about the signature (access is signed).
5. **New inline type.** Add to the `kShown` array in `shown_inline` (fix its size). Only types that cannot run script.
6. **New tunnel field.** Add the key in the `open_tunnel` loop that copies query fields; read it with `request.query_value` in `open_upload`.
7. **Any new path that writes bytes.** Insert a `storage_trash` row first, remove it on commit, give it up with a due time of `-infinity` on failure, with `refuse_later` where the database can't be asked. When the name of the object can come again, write the trash row before you look whether the bytes are there. A name of a new shape has to be known to `kNamed`, or its bytes are never deleted.
