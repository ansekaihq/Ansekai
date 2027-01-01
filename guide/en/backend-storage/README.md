# backend-storage: module index

Read this page first. It tells you what the `storage` module is, who uses it, and where to look in the part file. The deep detail (every function) is in [`part-1.md`](part-1.md). The design view (flows, locks, failure, tests) is in [`ARCHITECTURE.md`](../../../backend/src/storage/ARCHITECTURE.md).

## What this module is, in plain words

**Ansekai** is a game backend you can host yourself. A game developer makes a "game" in the web panel. The players of that game talk to the Ansekai server. **Tsunagi** is the io_uring network and file engine under Ansekai. **Kura** is the Ansekai object store, built on Tsunagi.

The `storage` module keeps **files** for a game: avatars, screenshots, level files, anything a player or the developer uploads. Think of it as a small "Dropbox inside the game".

A file is two things:

- The **row**: who owns it, its name, size, content type, access level and folder. It lives in PostgreSQL (`storage_files`, `storage_folders`, `storage_trash`).
- The **bytes**: the content. They live in one Kura bucket called `files`. The Kura key (`object`) is `<gameId>/<fileId>/<random>` and is never shown to anyone.

The file **id** (a UUID) finds the file for its whole life, even if you replace its bytes.

Access levels: `private` (owner and the panel), `players` (any signed-in player of the game), `public` (anyone).

Words used here: **main** = the central Ansekai server. **node** = one server of the fleet that hosts games. **home** = the node a game lives on (its files live there too). **plugin** = a Luau script that runs on the server for a game. **module** = one feature of a game with its own settings (storage is one). **plan** = the subscription of the account that owns the game; it limits file size and total space. **Kumi** = the visual/Luau scripting system.

## Where it sits in the system

```
 game client (SDK) --HTTP / WebSocket / WebTransport--> players/routes.cpp ---+
 game client (SDK) --HTTP upload/download-------------> storage routes       |
 panel (browser)   --HTTP /api/game/storage...--------> storage routes       |
 plugin (Luau)     --server_call / read_bytes--------> plugins/vm.cpp        |
                                                                              v
                                   storage::client_call / server_call / open_tunnel
                                                       |
                       +---------------+---------------+------------------+
                       v               v                                  v
                  PostgreSQL        Kura (Tsunagi)                  usage / players / games / auth
```

Who calls it (checked in the code):

- `main.cpp` calls `storage::open`, `storage::add_routes`, hands `storage::open_tunnel` to the WebSocket and WebTransport servers, and runs `storage::run` on a thread of its own.
- `players/routes.cpp` calls `storage::client_call` and `storage::file_road` for the non-HTTP connections.
- `plugins/vm.cpp` calls `storage::server_call`, `find_file`, `read_bytes` and uses `kMaxReadSize`, `kDefaultUrlSeconds`, `kMaxUrlSeconds`.
- `worlds/routes.cpp`, `worlds/shapes.cpp` and `rooms/network.cpp` use `put_object`, `get_object`, `object_size`.
- `games/games.cpp` also refers to the storage tables.

What it calls: the database layer, Kura, `players` (game access, sessions, token secret), `auth` (plans, random tokens), `usage` (account space check, metering), `site::gate`, `games` (panel game lookup).

## File -> what it holds -> link

| File | What it holds | Link |
|---|---|---|
| `include/ansekai/storage/storage.hpp` | constants, `Settings`, `File`, `FilePage`, `Folder`, `NewFile`, `Commit`, declarations | [part-1](part-1.md#includeansekaistoragestoragehpp--public-interface-of-the-storage-logic) |
| `include/ansekai/storage/routes.hpp` | `add_routes`, `open_tunnel`, `file_road`, `client_call`, `server_call` | [part-1](part-1.md#includeansekaistoragerouteshpp--public-interface-of-the-http-side) |
| `src/storage/storage.cpp` | open the store, disk reservations, validation, SQL queries, signed links, sweep, comparison with the database | [part-1](part-1.md#srcstoragestoragecpp--the-logic-store-reservations-validation-queries-links-sweep) |
| `src/storage/routes.cpp` | JSON calls, streamed upload and download, panel routes, tunnel | [part-1](part-1.md#srcstorageroutescpp--the-http-side) |
| `include/ansekai/storage/objects.hpp`, `src/storage/objects.cpp` | every file of the store for the locked copies of root, and back | [part-1](part-1.md#srcstorageobjectscpp--every-file-for-the-locked-copies) |
| constants and limits table | every number in one place | [part-1](part-1.md#settings-constants-and-limits) |
| gotchas | what to be careful about | [part-1](part-1.md#things-that-bite) |
| recipes | how to add a call, field, setting | [part-1](part-1.md#how-to-change-it) |

Useful single entries: [`commit_file`](part-1.md#commit_filedatabase-file-size-etag-settings-result), [`begin_file`](part-1.md#begin_filedatabase-file), [`reserve`](part-1.md#reservebytes-account-account_used-account_limit-refusal), [`run`](part-1.md#runstop-keep_deleted-check_every), [`list_files`](part-1.md#list_filesdatabase-game_id-owner_id-folder-after-limit-shared_only), [`signature_valid`](part-1.md#signature_validdatabase-file-expires-signature), [`open_tunnel`](part-1.md#storageopen_tunnelhead-peer-secure-context-body_size), [`client_call`](part-1.md#storageclient_callaccess-method-params-token), [`server_call`](part-1.md#storageserver_callaccess-method-params).

## Key concepts

- **Bytes first, row second.** Bytes go to Kura. Only when they are safe does `commit_file` make the file visible. Before writing, a `storage_trash` row says "delete these bytes in a day if nobody claims them".
- **Trash and sweep.** Deleted or replaced objects and abandoned uploads sit in `storage_trash`. A thread of its own removes them every few seconds: bytes of a deleted file two days after the delete (`ANSEKAI_KEEP_DELETED`), sooner when the disk gets short of space, and never while a row still names them.
- **Comparison.** Once a day (`ANSEKAI_FILE_CHECK`) the store is compared with the database. Bytes no row names go to the trash, files without their bytes are told to the admins. A backup that was put back is what makes them differ.
- **Reservation.** Before an upload starts, the module holds disk room and account room for it, so many uploads cannot fill the disk together.
- **Signed link.** `sign_url` makes a link that reads a file without headers (for an `img` tag). It is signed with the game's secret and includes the etag and access, so new bytes or a new access kill old links.
- **Folders are text.** A folder is just a text column of the file; `storage_folders` only keeps empty folders.
- **Tunnel.** `open_tunnel` lets the same upload and download work over WebSocket or WebTransport by building a fake HTTP head, so one set of checks serves every transport.
- **Settings.** Per game: `playerUploads`, `maxFileSize`, `defaultAccess`, `maxFilesPerPlayer`, `fileRoad`. The plan can cap the size further.

## Reading order for a newcomer

1. This page, then "What this part is" and "How it works from start to finish" at the top of [`part-1.md`](part-1.md).
2. The data types in `storage.hpp` (`File`, `NewFile`, `Commit`).
3. `begin_file`, `commit_file`, `refuse_file`, `run` (the life of a file).
4. `open_upload`, `Upload`, `open_download`, `Download` in `routes.cpp`.
5. `client_call` and `server_call` (who may do what).
6. "Things that bite" and "How to change it".
7. [`ARCHITECTURE.md`](../../../backend/src/storage/ARCHITECTURE.md) for the big picture and tests.

Turkish version: [`../../tr/backend-storage/README.md`](../../tr/backend-storage/README.md).
