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
              routes.cpp   (Upload, Download, Hinted, caller_of, readable, parse_range)
                    |
                    v
              storage.cpp  (validation, SQL, reservations, links, sweep, Kura helpers)
               |        |          |
               v        v          v
          PostgreSQL   Kura     usage / players / auth (plans, token secret, saves_fit, meter)

 main.cpp ticker --> storage::sweep      main.cpp start --> storage::open, add_routes
```

- `storage.cpp` has no HTTP. It knows the database, Kura, disk space and signatures.
- `routes.cpp` has the HTTP side and the rules of who may do what. It calls `storage.cpp`.
- `routes.cpp` also depends on `players` (game access, sessions), `site::gate`, `games` (find a game), `auth` (panel user), `usage` (metering, CPU scope).

## 2. Main data flows

### Upload (HTTP, or a tunnel head)

```
 client --POST /api/storage/upload--> open_upload
     caller_of -> folder, type, player, stopped game (panel)?, replace?, name, access, size vs plan
     reserve  (disk + account room)             refuse: 507 disk_full / 403 storage_full
     begin_file: id + object, INSERT storage_trash (due in 1 day)
     -> Upload exchange
 body pieces --> Upload::write --> Kura ObjectWriter       (loop thread)
 end         --> Upload::finish --> writer finish --> thread pool --> commit
 commit (thread pool, one transaction, commit_file):
     [lock player row, count files]  -> INSERT or UPDATE storage_files
     -> account space check (usage::saves_fit) -> files of the game -> DELETE trash row -> COMMIT
 ok   : 200 (replace) or 201 (new) with {file}, meter upload bytes
 fail : trash row due now, 403 storage_full / too_many_files, 404 file_not_found
```

### Download

```
 GET /api/storage/file?id=... (&signature, &expires)  or tunnel head
 open_download: find file
     signature present: valid? -> still load game access + check_gate ; invalid -> 403 link_expired
     else: caller_of (key/cookie), file in game, readable
     If-None-Match == etag -> 304 ; Range -> parse_range (416 if bad)
 Download::finish -> Kura reader -> headers (200 or 206)
 Download::read   -> 256 KiB pieces -> socket, each piece metered (clients only)
```

### JSON calls

```
 POST /api/storage/info|list|url|update|delete -> http_call -> players::request_access + check_gate
   -> client_call(access, "storage.xxx", params, token) -> named() adds X-Ansekai-Files
 plugins: server_call (no player rules, sees every file of its game)
```

### Sweep

```
 ticker (every few seconds) -> sweep(db):
   SELECT up to 200 due trash rows -> Kura remove -> DELETE row
   every 120th call -> Kura compact (segments under 50% live bytes)
```

## 3. State and where it lives

| State | Where | Notes |
|---|---|---|
| File rows | PostgreSQL `storage_files` | the truth about what exists (migration `020_storage.sql`) |
| Empty folders | PostgreSQL `storage_folders` | migration `021_storage_folders.sql`; non-empty folders are just the `folder` column |
| Dead or pending bytes | PostgreSQL `storage_trash` (`object`, `due_at`) | a trigger adds old objects on delete or object change |
| Space counters | `users.file_bytes`, `game_storage.file_bytes` | kept by the trigger `count_storage_files` |
| Monthly traffic | `storage_usage` table and the `usage` meter | download bytes cost money |
| File bytes | Kura bucket `files`, key `<gameId>/<fileId>/<random>` | on disk under `config.storage_path` |
| Opened store and path | process globals `opened_store`, `opened_path` | set once by `open` |
| Reserved bytes | process memory: `reserved_total`, `reserved_of` (by account) | lost on restart, which is fine: reservations only live while an upload runs |
| Sweep counter | a `static int` in `sweep` | decides when to compact |

Rules: a file exists only if its `storage_files` row exists. A key in Kura without a row is garbage, and a trash row will remove it.

## 4. Threads and locks

- Network loop: HTTP exchanges, `Upload::write`, `Upload::finish`, `Download::read`, Kura calls of uploads and downloads.
- Thread pool (`context_.blocking`): `Upload::commit` (lane `files:<game>` in the group `game:<game>`) and all database work of the panel routes (`RouteMode::Blocking`). They use the thread's own database connection (`db::thread_connection()`).
- `read_bytes`, `put_object`, `get_object`, `sweep` use the thread's own loop (`thread_loop()`) and block with `wait_for`. They must not run on the network loop. `object_size` calls Kura `head` directly.
- `reserved_mutex` guards the reservation counters. It is held while `has_room` asks the filesystem, so keep that short.
- `Reservation` is held by `shared_ptr` inside `Upload`; the destructor gives the room back under the mutex.
- Database locks: `commit_file` does `SELECT ... FROM players ... FOR UPDATE` first, so two uploads of one player cannot both take the last place. Keep the order: player row, then files. `make_folder` waits in line under the game (`db::line_up`) before it counts.
- `Transaction` rolls back when it leaves scope without `commit()`. Early returns of `commit_file` rely on this.

## 5. How it fails and recovers

| Failure | What happens |
|---|---|
| Server dies mid-upload | the `storage_trash` row (due in 1 day) lets `sweep` delete the bytes later |
| Kura write fails | `write_failure`: 413 `file_too_large`, 507 `disk_full` or 500 `storage_failed`; the reservation is released |
| Commit refused or throws | new object's trash row set due now (best effort), error answer 403/404 |
| Thread pool busy at finish | `busy_response`; the trash row cleans up later |
| Kura remove fails (not `NotFound`) | `sweep` prints and stops; the row stays; next tick retries |
| Kura says `NotFound` on remove | counted as removed |
| Compaction `Busy` | ignored |
| Disk cannot be asked | `has_room` says yes; the write then tells the truth |
| Store cannot open at start | `open` throws `std::runtime_error`, the server does not start |
| Replace while a download runs | the Kura reader keeps its bytes; the old object goes to trash |
| Delete of a file | row goes; a trigger puts the object in trash due now; `sweep` removes the bytes |

## 6. Security boundaries

Trusted: the database, Kura, the config, the game secret. Not trusted: every HTTP field, header, query value, JSON key, the tunnel head, and file names.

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
- Object names are never sent to clients.

## 7. Performance limits

- Download reads in 256 KiB pieces (`kReadPiece`); upload size is bounded by `min(maxFileSize, plan max)`.
- Lists: page size 50 default, 100 max, keyset paging on `(created_at, id)` with indexes `storage_files_game` and `storage_files_owner`.
- `list_folders` scans all file paths of a game or player (a CTE over files and folders). (unclear: how it behaves on a game with a very large number of files; there is no test of that in the files read.)
- `move_folder` and `delete_folder` are one transaction over every file under the path.
- `read_bytes` at most 1 MiB; `get_object` limited by the caller's `max_size`.
- Sweep removes at most 200 objects per call; compaction every 120th sweep.
- Disk keeps free `min(512 MiB, disk/20)`.
- Per-player file count default 100, max setting 10000. A game has 10000 files, or one per 16 KB of the cloud saves of its plan when that is more, and 10000 empty folders: Kura keeps the name of every object in memory.

## 8. How it is tested

- [`backend/tests/e2e/storage.py`](../../tests/e2e/storage.py): `test_storage` (settings defaults, upload, replace, access, folders, links, limits) and `test_file_tunnels` (upload and download over the non-HTTP transports). This file also has `test_cache`, which is not about storage files.
- Unit tests for `valid_name`, `clean_folder`, `parse_range` or `shown_inline`: (unclear: none found in `backend/tests/*.cpp`).
- The e2e run needs the live server, PostgreSQL and `psql` (the test writes SQL directly).

## 9. How to add or change

1. **New JSON call (e.g. `storage.copy`).** In `routes.cpp`: add the method to the check and handler in `client_call`, add a branch in `server_call`, register the route in `add_routes`. Put SQL in `storage.cpp` and declare it in `storage.hpp`. Add an e2e check and a CHANGELOG line.
2. **New file field.** New migration (never edit `020`/`021`). Update `File`, `ANSEKAI_FILE_COLUMNS` and `file_from` (same order), the `INSERT` and `UPDATE` in `commit_file`/`update_file`, `file_json`, and parse it in `open_upload` and `update_json`.
3. **New setting.** Field in `Settings`, range-checked read in `parse_settings`, check and save in `change_settings`, use it where needed. The panel and SDKs read the JSON key.
4. **New access level.** Change `known_access`, `readable`, the `access <> 'private'` filters in `list_files` and `list_folders`, the table check in a new migration, and think about the signature (access is signed).
5. **New inline type.** Add to the `kShown` array in `shown_inline` (fix its size). Only types that cannot run script.
6. **New tunnel field.** Add the key in the `open_tunnel` loop that copies query fields; read it with `request.query_value` in `open_upload`.
7. **Any new path that writes bytes.** Insert a `storage_trash` row first, remove it on commit, mark it due now on failure.
