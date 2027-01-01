# 4. Map of repositories and folders

Everything below was listed from the real folders (`ls`) and the `.git` folders and `origin` addresses of each. Paths are from the project root, `GameBackend/`.

## First: how many repositories are there?

The project is **several git repositories**, some of them inside others. A "repository" (repo) is one folder with its own history of changes (a `.git` folder inside).

```
GameBackend/
|-- Ansekai/            repo  github.com/ansekaihq/Ansekai        the server, panel, deploy, CLI, docs plans
|   |-- SDKs/
|   |   |-- native/     repo  github.com/ansekaihq/Ansekai-Native   C++ SDK with a C API
|   |   |-- web/        repo  github.com/ansekaihq/Ansekai-Web      browser and Node SDK
|   |   |-- godot/      repo  github.com/ansekaihq/Ansekai-Godot    Godot plugin
|   |   |-- unity/      repo  github.com/ansekaihq/Ansekai-Unity     Unity package
|   |   `-- cli/        (a folder of the Ansekai repo, NOT its own repo)
|-- Tsunagi/            repo  github.com/ansekaihq/Tsunagi         the network and file engine
|-- Kura/               repo  github.com/ansekaihq/Kura            the object store
|-- Docs/               repo  github.com/ansekaihq/Ansekai-Docs    the docs website
|-- Sasayaki/           repo  (its origin is git@github.com:wyrexdev/Sasayaki.git)   the AI model
|-- Inkpop/             repo  (has a .git folder, no origin address set)   the example game
`-- build/              a build folder (see below), not source
```

A nested repo (like `SDKs/native`) is a separate project that happens to sit inside the folder of another. The Ansekai README says: "The SDKs have repositories of their own... The end to end tests play them from `SDKs/native`, `SDKs/web` and `SDKs/godot` when they are cloned there."

`Tsunagi` and `Kura` "must be next to this repository, or `TSUNAGI_DIR` and `KURA_DIR` must point to them" (README of Ansekai).

## Where to find the detailed guides

Two kinds of guide files exist for every module:

- `ARCHITECTURE.md` (and `ARCHITECTURE.tr.md`): beside the code. How the parts talk, data flows, threads, failure, security, how to change it.
- `guide/en/<module>/README.md` and `part-N.md` (and the same under `guide/tr`): what the module is in plain words and a note on every file and function.

## Repo 1: Ansekai (`Ansekai/`)

| Folder | What lives there |
| --- | --- |
| `README.md`, `CHANGELOG.md`, `CONTRIBUTING.md`, `CLA.md`, `SECURITY.md`, `LICENSE` | The front page, the list of changes per version, rules for contributors, the license papers |
| `backend/` | The C++ server (see the table below) |
| `frontend/` | The panel, the site and the setup, in Next.js (see below) |
| `deploy/` | Scripts that install and update servers. [ARCHITECTURE](../../../deploy/ARCHITECTURE.md), [guide](../deploy/README.md), [how to run](../../../deploy/README.md) |
| `SDKs/` | The SDKs (own repos) and the CLI |
| `docs/` | Plans in Markdown: [cluster.md](../../../docs/cluster.md), [physics.md](../../../docs/physics.md), [rooms.md](../../../docs/rooms.md), [worlds.md](../../../docs/worlds.md). [guide](../docs-folder/README.md) |
| `guide/` | This guide: `en/` and `tr/` |
| `.github/` | Robots that check the code on GitHub: workflows and `scripts/backend-ci.sh` ([guide](../docs-folder/README.md)) |

### `backend/` top level ([guide](../backend-root/README.md), [ARCHITECTURE](../../../backend/ARCHITECTURE.md))

| Folder or file | What it is |
| --- | --- |
| `CMakeLists.txt`, `cmake/` | The build recipe. Builds `ansekai_core` and the executable `ansekai`. `cmake/luau-saturate.cmake` and `cmake/luau-time.cmake` patch Luau after download, `cmake/box2d-pairs.cmake` and `cmake/box2d-hits.cmake` Box2D, `cmake/jolt-trees.cmake` Jolt |
| `src/` and `include/ansekai/` | The source (`.cpp`) and the headers (`.hpp`), one folder per module |
| `migrations/` | The numbered SQL files that create and change PostgreSQL tables (227 files at the time of writing, the last is `227_log_docs.sql`). [guide](../backend-migrations/README.md) |
| `cql/` | Four CQL files for ScyllaDB: `001_usage`, `002_logs`, `003_compute`, `004_signed` |
| `tests/` | Unit tests, the end to end tests in Python, and fuzzers. [guide](../backend-tests/README.md) |
| `certs/`, `mail/`, `storage/`, `cache/` | Local development files: test certificates, mail logo, and the default folders where Kura keeps files and the disk cache |
| `build/`, `build-asan/`, `build-tsan/`, `build-fuzz/` | Build outputs on a developer machine (not source). `asan`, `tsan` are builds with checking tools, see file 6 |

### `backend/src/` modules

Each row: the module, what it does in one line, then its guide and architecture file.

| Module | What it does | Guide | Architecture |
| --- | --- | --- | --- |
| `main.cpp` | Starts everything, owns the threads and the stop order | [backend-root](../backend-root/README.md) | [file](../../../backend/ARCHITECTURE.md) |
| `core` | The base layer: config from environment, a thread pool, a watchdog, disk helpers, the reader of JSON, the check of ids | [backend-core](../backend-core/README.md) | [file](../../../backend/src/core/ARCHITECTURE.md) |
| `http` | The HTTP/1.1 and WebSocket server on top of Tsunagi, the router and the gate | [backend-http](../backend-http/README.md) | [file](../../../backend/src/http/ARCHITECTURE.md) |
| `tls` | TLS (the encryption of HTTPS) for the server | [backend-tls](../backend-tls/README.md) | [file](../../../backend/src/tls/ARCHITECTURE.md) |
| `webtransport` | The QUIC and HTTP/3 server, for browsers and for calls between servers | [backend-webtransport](../backend-webtransport/README.md) | [file](../../../backend/src/webtransport/ARCHITECTURE.md) |
| `link` | The Self protocol over TCP and UDP: sessions, sealed packets | [backend-link](../backend-link/README.md) | [file](../../../backend/src/link/ARCHITECTURE.md) |
| `wire` | The compact binary format rooms use with clients | [backend-wire](../backend-wire/README.md) | [file](../../../backend/src/wire/ARCHITECTURE.md) |
| `db` | The only code that talks to PostgreSQL | [backend-db](../backend-db/README.md) | [file](../../../backend/src/db/ARCHITECTURE.md) |
| `scylla` | The ScyllaDB side: usage and logs shared by all servers | [backend-scylla](../backend-scylla/README.md) | [file](../../../backend/src/scylla/ARCHITECTURE.md) |
| `auth` | "Who is asking?" for panel accounts: sign-up, sign-in, sessions | [backend-auth](../backend-auth/README.md) | [file](../../../backend/src/auth/ARCHITECTURE.md) |
| `oauth` | General OAuth 2.1 so programs can act for an owner. The MCP server is its first client | [backend-oauth](../backend-oauth/README.md) | [file](../../../backend/src/oauth/ARCHITECTURE.md) |
| `mcp` | The remote MCP endpoint at `/mcp` for AI assistants, and `/mcp/docs` for the docs without an account | [backend-mcp](../backend-mcp/README.md) | [file](../../../backend/src/mcp/ARCHITECTURE.md) |
| `players` | Players of a game: register, login, guest, Google, tokens, codes by mail, the gate for game calls | [backend-players](../backend-players/README.md) | [file](../../../backend/src/players/ARCHITECTURE.md) |
| `games` | Games of a developer: create, modules, plan limits, purge | [backend-games](../backend-games/README.md) | [file](../../../backend/src/games/ARCHITECTURE.md) |
| `limits` | The small gate: "may this client come in right now?" (rate limits and rules) | [backend-limits](../backend-limits/README.md) | [file](../../../backend/src/limits/ARCHITECTURE.md) |
| `data` | Player Data, the cloud saves | [backend-data](../backend-data/README.md) | [file](../../../backend/src/data/ARCHITECTURE.md) |
| `realtime` | The Realtime Database and live push of changes | [backend-realtime](../backend-realtime/README.md) | [file](../../../backend/src/realtime/ARCHITECTURE.md) |
| `storage` | Files of a game: rows in PostgreSQL, bytes in Kura | [backend-storage](../backend-storage/README.md) | [file](../../../backend/src/storage/ARCHITECTURE.md) |
| `cache` | The hybrid cache, memory plus a disk tier | [backend-cache](../backend-cache/README.md) | [file](../../../backend/src/cache/ARCHITECTURE.md) |
| `content` | Texts in many languages and remote config | [backend-content](../backend-content/README.md) | [file](../../../backend/src/content/ARCHITECTURE.md) |
| `plugins` | The Luau machine: plugins, hooks, jobs, physics, replica, history | [backend-plugins](../backend-plugins/README.md) | [file](../../../backend/src/plugins/ARCHITECTURE.md) |
| `loops` | Luau scripts that tick on a timer and stay alive | [backend-loops](../backend-loops/README.md) | [file](../../../backend/src/loops/ARCHITECTURE.md) |
| `rooms` | Live matches, matching, rooms on other servers, sync | [backend-rooms](../backend-rooms/README.md) | [file](../../../backend/src/rooms/ARCHITECTURE.md) |
| `worlds` | Level files (`AWLD`) for physics checks and sync | [backend-worlds](../backend-worlds/README.md) | [file](../../../backend/src/worlds/ARCHITECTURE.md) |
| `jams` | Game jams this server helps: one more game with higher limits for their participants | [backend-jams](../backend-jams/README.md) | [file](../../../backend/src/jams/ARCHITECTURE.md) |
| `kumi` | Checks and reads back the visual scripting graphs; the panel makes Luau from them | [backend-kumi](../backend-kumi/README.md) | [file](../../../backend/src/kumi/ARCHITECTURE.md) |
| `network` | Many servers: join, gossip, homes, signed member calls, releases | [backend-network](../backend-network/README.md) | [file](../../../backend/src/network/ARCHITECTURE.md) |
| `office` | Which machine is the main, one that comes back out of a copy, and the log of changes to take back a mistake | [backend-office](../backend-office/README.md) | [file](../../../backend/src/office/ARCHITECTURE.md) |
| `site` | Site settings, setup, admin side data, alerts | [backend-site](../backend-site/README.md) | [file](../../../backend/src/site/ARCHITECTURE.md) |
| `billing` | Payments, plans, keeping accounts on the right plan | [backend-billing](../backend-billing/README.md) | [file](../../../backend/src/billing/ARCHITECTURE.md) |
| `usage` | Counting what each game uses and pricing it | [backend-usage](../backend-usage/README.md) | [file](../../../backend/src/usage/ARCHITECTURE.md) |
| `logs` | The lines plugins, loops and rooms print, for the developer to read | [backend-logs](../backend-logs/README.md) | [file](../../../backend/src/logs/ARCHITECTURE.md) |
| `metrics` | Numbers about the server for the admin charts | [backend-metrics](../backend-metrics/README.md) | [file](../../../backend/src/metrics/ARCHITECTURE.md) |
| `mail` | Sends the emails of the platform | [backend-mail](../backend-mail/README.md) | [file](../../../backend/src/mail/ARCHITECTURE.md) |
| `game_mail` | The mails of games to their players, through the mail accounts of the developers or from an address of ours over Amazon SES | [backend-game-mail](../backend-game-mail/README.md) | [file](../../../backend/src/game_mail/ARCHITECTURE.md) |
| `migrations` (folder `backend/migrations`) | The SQL history of the tables | [backend-migrations](../backend-migrations/README.md) | [file](../../../backend/migrations/ARCHITECTURE.md) |
| `tests` (folder `backend/tests`) | Unit, end to end and fuzz tests | [backend-tests](../backend-tests/README.md) | [file](../../../backend/tests/ARCHITECTURE.md) |

### `frontend/` ([ARCHITECTURE](../../../frontend/ARCHITECTURE.md), [guide](../frontend-root/README.md))

| Folder or file | What it is | Guide |
| --- | --- | --- |
| `server.mjs` | A Node server that hosts Next.js and stamps every request with the real address of the visitor and the secret `ANSEKAI_FRONTEND_SECRET`, so the backend can believe the address | [frontend-root](../frontend-root/README.md) |
| `src/proxy.ts` | The gate before pages: not set up gives 404 (or the setup page for this machine), a node gives 404 | [frontend-root](../frontend-root/README.md) |
| `next.config.ts`, `package.json` | Next.js settings; scripts `dev`, `build`, `start`, `lint`, `test` | [frontend-root](../frontend-root/README.md) |
| `src/app/` | One folder per URL. `page.tsx` draws a page. Top: landing, `login`, `setup`, `connect` (OAuth consent), `engines`, `compare` and `guides` (the pages a search leads to), `privacy`, `terms`, `refunds`, `llms.txt`, `share-image`, `sitemap.xml`, `sitemaps` | [frontend-app-root](../frontend-app-root/README.md), [login](../frontend-app-login/README.md), [setup](../frontend-app-setup/README.md), [small ones](../frontend-app-small/README.md) |
| `src/app/[admin]/` | The admin side: network, alerts, operations, docs editor, landing editor, users, incidents, plan requests, pre-registrations and more | [frontend-app-admin](../frontend-app-admin/README.md) |
| `src/app/dashboard/` | The panel: games list, plans, balance, costs, account | [root](../frontend-dashboard-root/README.md), [account](../frontend-dashboard-account/README.md), [balance](../frontend-dashboard-balance/README.md), [costs](../frontend-dashboard-costs/README.md), [game jams](../frontend-jams/README.md), [plans](../frontend-dashboard-plans/README.md) |
| `src/app/dashboard/games/[gameId]/` | One page per feature of a game | [game root](../frontend-dashboard-game-root/README.md), [auth](../frontend-dashboard-game-auth/README.md), [cache](../frontend-dashboard-game-cache/README.md), [content](../frontend-dashboard-game-content/README.md), [data](../frontend-dashboard-game-data/README.md), [down](../frontend-dashboard-game-down/README.md), [loops](../frontend-dashboard-game-loops/README.md), [mail](../frontend-dashboard-game-mail/README.md), [plugins](../frontend-dashboard-game-plugins/README.md), [realtime](../frontend-dashboard-game-realtime/README.md), [rooms](../frontend-dashboard-game-rooms/README.md), [sdk](../frontend-dashboard-game-sdk/README.md), [settings](../frontend-dashboard-game-settings/README.md), [stats](../frontend-dashboard-game-stats/README.md), [storage](../frontend-dashboard-game-storage/README.md), [worlds](../frontend-dashboard-game-worlds/README.md) |
| `src/components/` | Reusable pieces: `site` (landing widgets), `notifications`, `billing`, `legal`, `motion`, `pages` (the template of the engine pages, comparisons and guides), `ui`, `world`... | [site](../frontend-components-site/README.md), [notifications](../frontend-components-notifications/README.md), [small ones](../frontend-components-small/README.md) |
| `src/lib/` | Helpers: auth, billing, i18n, site data, the content of the engine pages, comparisons and guides (`pages/`) and more | [frontend-lib](../frontend-lib/README.md) |
| `src/lib/kumi/` | The engine of Kumi: plain TypeScript that turns graphs into Luau. Has its own tests (`npm test`) | [frontend-kumi](../frontend-kumi/README.md) |
| `public/` | Static files: logo, 3D models, characters, landing media (`landing/`), the pictures of the engine pages, comparisons and guides (`worlds/`) |  |

### `deploy/` ([guide](../deploy/README.md))

| File or folder | What it is |
| --- | --- |
| `install.sh`, `uninstall.sh` | Set a server up (or take it down), run on the server |
| `push.sh` | Run on your computer: copies the code over SSH and runs `install.sh` |
| `release.sh`, `release-keys.sh`, `ship.sh` | Build, sign and ship releases for a network; keys that sign them |
| `ses.sh` | Makes what the addresses for games need in an AWS account, run in AWS CloudShell |
| `Caddyfile.template`, `Caddyfile.docs.template`, `ansekai.env.template` | Templates written onto the server |
| `systemd/` | Services and timers (backend, panel, docs, firewall, certs, backup, OS check, release check...) |
| `restore.sh` | The backup keys and the locked copies, bringing a server back and moving one, on the owner's computer |
| `scripts/` | `backup.sh`, `copies.py`, `restore-here.sh`, `firewall.sh`, `os-check.sh`, `sync-certs.sh` |
| `guard/` | A firewall template and kernel settings |
| `errors/` | Static error pages |
| `watch/` | A Cloudflare Worker that checks servers from outside and warns you |
| `test/` | `run.sh`, a real test of the install on Debian 13 in Docker |

### `SDKs/cli/` ([guide](../cli/README.md), [ARCHITECTURE](../../../SDKs/cli/ARCHITECTURE.md))

`ansekai` on npm (Node.js 20 or newer, no dependencies). `ansekai init`, `ansekai push`. It reads `ansekai.json` and puts the Luau of plugins, room templates and loops on a game with a **deploy key**. Tests: `npm test`.

## Repo 2: the SDKs

All four speak the one protocol of [SDKs/native/PROTOCOL.md](https://github.com/ansekaihq/Ansekai-Native/blob/main/PROTOCOL.md).

| SDK | Language | What it is | Guide | Architecture |
| --- | --- | --- | --- | --- |
| `SDKs/native` | C++20, C API | The core of the engine SDKs. Windows, macOS, Linux, Android, iOS. Has `include/ansekai/ansekai.h`, `src/`, `examples/`, `tests/`, `third_party/` (Mozilla root certificates) | [native-core](https://github.com/ansekaihq/Ansekai-Native/blob/main/guide/en/native-core/README.md), [native-tests](https://github.com/ansekaihq/Ansekai-Native/blob/main/guide/en/native-tests/README.md) | [src](https://github.com/ansekaihq/Ansekai-Native/blob/main/src/ARCHITECTURE.md), [tests](https://github.com/ansekaihq/Ansekai-Native/blob/main/tests/ARCHITECTURE.md) |
| `SDKs/web` | TypeScript | Browser and Node, no dependencies. `src/`, `test/`, `examples/` (basic-site, open-world, fps) | [web-src](https://github.com/ansekaihq/Ansekai-Web/blob/main/guide/en/web-src/README.md), [web-tests](https://github.com/ansekaihq/Ansekai-Web/blob/main/guide/en/web-tests/README.md) | [src](https://github.com/ansekaihq/Ansekai-Web/blob/main/src/ARCHITECTURE.md) |
| `SDKs/godot` | C++ (GDExtension) | The Godot plugin with the native SDK built in. `src/`, `demo/` | [godot-src](https://github.com/ansekaihq/Ansekai-Godot/blob/main/guide/en/godot-src/README.md), [godot-demo](https://github.com/ansekaihq/Ansekai-Godot/blob/main/guide/en/godot-demo/README.md) | [demo](https://github.com/ansekaihq/Ansekai-Godot/blob/main/demo/ARCHITECTURE.md) |
| `SDKs/unity` | C# | The Unity package (Unity 2021.3 and newer). `Runtime/`, `Editor/`, `Tests~/`, `WebGL~/`. `Runtime/Core` has no reference to `UnityEngine`, so it is tested outside the editor | in `SDKs/unity/Documentation~/guide` (`unity-runtime`, `unity-editor`, `unity-tests-webgl`) | |

## Repo 3: Tsunagi (`Tsunagi/`)

The network and file engine. Linux, C++23, io_uring ([README](https://github.com/ansekaihq/Tsunagi/blob/main/README.md)).

| Folder | What it is |
| --- | --- |
| `include/tsunagi/` | Public headers: `core/` (Loop, Timer, buffers, operations), `net/` (TCP, UDP, addresses), `fs/` (files), and `tsunagi.hpp`, the one include |
| `src/` | The implementation. [ARCHITECTURE](https://github.com/ansekaihq/Tsunagi/blob/main/src/ARCHITECTURE.md) |
| `tests/` | One program per test. [ARCHITECTURE](https://github.com/ansekaihq/Tsunagi/blob/main/tests/ARCHITECTURE.md) |
| `examples/` | `hello_http`, `multithread_http`, `udp_echo`, `udp_sockperf` |
| `guide/` | [tsunagi-core](https://github.com/ansekaihq/Tsunagi/blob/main/guide/en/tsunagi-core/README.md), [tsunagi-tests](https://github.com/ansekaihq/Tsunagi/blob/main/guide/en/tsunagi-tests/README.md) |
| `me/` | `STYLE.MD` and `COMMIT.MD`, the writing style and the commit rules of the author |
| `automation/` | Local helper scripts of the author |
| `build/` | Build output (not source) |

## Repo 4: Kura (`Kura/`)

The object store ([README](https://github.com/ansekaihq/Kura/blob/master/README.md)). `include/kura/` (`store.hpp` is the public face), `src/` (`engine.cpp` is the big one; `io.cpp`, `open.cpp`, `store.cpp`, `checksum.cpp`), `tests/`, `benchmarks/` (`store_bench`), `guide/` ([kura-core](https://github.com/ansekaihq/Kura/blob/master/guide/en/kura-core/README.md), [kura-tests](https://github.com/ansekaihq/Kura/blob/master/guide/en/kura-tests/README.md)), `me/` (style and commit rules), several `build-*` folders. [ARCHITECTURE](https://github.com/ansekaihq/Kura/blob/master/src/ARCHITECTURE.md).

## Repo 5: Docs (`Docs/`)

The documentation website ([README](https://github.com/ansekaihq/Ansekai-Docs/blob/master/README.md)). Next.js on port 3001, no content of its own: it reads pages from `/api/docs` of Ansekai. `src/`, `public/`, `server.mjs`, `guide/` ([docs-site](https://github.com/ansekaihq/Ansekai-Docs/blob/master/guide/en/docs-site/README.md)), [ARCHITECTURE](https://github.com/ansekaihq/Ansekai-Docs/blob/master/src/ARCHITECTURE.md).

## Repo 6: Sasayaki (`Sasayaki/`)

The Luau code completion model ([README](https://github.com/wyrexdev/Sasayaki/blob/main/README.md)). Python scripts at the top: `collect.py`, `tokenizer.py`, `prepare.py`, `train.py`, `evaluate.py`, `sample.py`, `export.py`, `common.py`. Folders: `config/` (model settings), `sources/` (which repositories to collect), `corpus/`, `data/`, `tokenizer/`, `runs/`, `dist/` (made by the scripts), `guide/` ([sasayaki](https://github.com/wyrexdev/Sasayaki/blob/main/guide/en/sasayaki/README.md)), [ARCHITECTURE](https://github.com/wyrexdev/Sasayaki/blob/main/ARCHITECTURE.md). Nothing in the Ansekai code calls it today (a search found no use), so it is a separate project for now.

## Repo 7: Inkpop (`Inkpop/`)

The example game (`Inkpop/README.md`). Godot 4.7 project: `scripts/` (every screen and the look), `addons/ansekai` (the Godot plugin), `server/` (`sketch.luau` the room, `lobby.luau` the plugin), `ansekai.json` (what the CLI pushes), `design/mockup.html`, `fonts/`, `export_presets.cfg`, `guide/` (inkpop (`Inkpop/guide/en/inkpop/README.md`)). ARCHITECTURE of scripts (`Inkpop/scripts/ARCHITECTURE.md`).

## The `GameBackend/build/` folder

A CMake build folder at the root (it has `CMakeCache.txt`, `build.ninja`, `tests/`, `examples/`). It is build output, not source. Ignore it.

## Which folder do I open when...

| I want to see how... | Open |
| --- | --- |
| a request is parsed | `backend/src/http/request.cpp`, then `router.cpp` |
| sign-in of a player works | `backend/src/players/routes.cpp`, `tokens.cpp` |
| a room runs | `backend/src/rooms/rooms.cpp` |
| Luau is run | `backend/src/plugins/vm.cpp` |
| bytes reach the process | `Tsunagi/src/core/loop.cpp` |
| a file is saved | `backend/src/storage`, then `Kura/src/engine.cpp` |
| servers find each other | `backend/src/network`, [docs/cluster.md](../../../docs/cluster.md) |
| a server is installed | `deploy/install.sh` |
| the panel draws a page | `frontend/src/app/dashboard` |
| a game calls the server | `SDKs/native/src/client.cpp` or `SDKs/web/src/client.ts` |
