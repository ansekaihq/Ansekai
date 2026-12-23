# 7. How to read the code without AI

This is a reading path for a person with a text editor and patience. The project keeps a **guide per module** and an **`ARCHITECTURE.md` per module** exactly for this.

## The method, before the path

1. **Read the words, then the picture, then the code.** Every `ARCHITECTURE.md` starts with a "Words first" paragraph and an ASCII picture of the parts. Read those two before you open any `.cpp`.
2. **Read the headers before the sources.** In C++ a header file (`.hpp`) lists what a piece offers: names, types, function signatures. The `.cpp` has the work. The headers of the server are in `backend/include/ansekai/<module>/`, the sources in `backend/src/<module>/`. A header is the table of contents.
3. **Follow one flow, not one file.** Pick a request (file 3 of this guide) and follow it through the functions, the way the `Main data flows` section of each `ARCHITECTURE.md` does.
4. **Use the tests as examples.** A test shows how a function is meant to be called and what it must return. `backend/tests/tokens_test.cpp` and `thread_pool_test.cpp` are small and clear.
5. **Search with `grep`.** To find where a function is used: `grep -rn "function_name" backend/src backend/include`. The `ARCHITECTURE.md` files also name callers ("Callers (checked by grep)" in the plugins one).
6. **Ask what each module does NOT know.** The architecture files state who knows whom. For example `sync.cpp` has no knowledge of the rest of rooms; Tsunagi does not know what a room is. This is how the code stays readable.
7. **Read the `part-N.md` guide while you read the code.** Each `guide/en/<module>/part-N.md` has an entry for each file and function. Keep it open next to the source.
8. **Do not read top to bottom.** `rooms.cpp` and `vm.cpp` are big files. Read the architecture file, then only the function you follow.

## C++ you need for these files, in five lines

- `namespace ansekai::rooms { ... }` groups names. `ansekai::rooms::open` is the function `open` of the rooms group.
- `std::unique_ptr` and `std::shared_ptr` are "smart" owners of an object: the object is freed when the last owner goes away. `std::weak_ptr` looks without owning.
- `std::jthread` is a thread that joins itself when destroyed and understands a `std::stop_token` (a "please stop" flag).
- `std::expected<T, E>` is a result that holds either a value or an error (Kura returns it: "A result is a `std::expected` whose error is a `kura::Error`").
- `std::string_view` is a read-only window onto text that someone else owns, with no copy.

The project's own writing rules are in `Tsunagi/me/STYLE.MD` and `Kura/me/STYLE.MD`. They explain the look of the code (names, braces, comments).

## The path

Each stage lists what to read, why, and about how long it takes. Do them in order. You can stop after any stage and still have something whole.

### Stage 0: the front door (about 1 hour)

1. [01](01-what-is-ansekai.md), [02](02-big-picture.md), [03](03-a-request-from-start-to-finish.md) of this guide.
2. `Ansekai/README.md` (the whole file, it is short).
3. `Ansekai/backend/ARCHITECTURE.md`: the start order, the stop order, the thread list.
4. `Ansekai/backend/src/main.cpp`. It "only wires", so reading it shows you every module's entry point in order. You do not need to understand each call, only notice the order and names.

### Stage 1: the smallest files (about 2 hours)

Small, clear, few dependencies. Read in this order.

| File | What you learn |
| --- | --- |
| `backend/src/kumi/graph.cpp` | A whole module in one screen: validate a JSON graph and read it back |
| `backend/src/core/disk.cpp` | The smallest file there is |
| `backend/src/http/response.cpp` | How an HTTP answer is written as bytes |
| `backend/src/core/thread_pool.cpp` | A pool of worker threads with a queue per "lane". Read it with `tests/thread_pool_test.cpp` |
| `backend/src/core/watchdog.cpp` | How the server tells systemd "I am alive" |
| `backend/src/http/router.cpp` | Routes, the gate, the forward function |
| `backend/src/core/config.cpp` | How environment variables become settings |
| `backend/src/http/request.cpp` | How raw bytes become a request: "pure: bytes in, values out" |

Then read the guides [backend-core](../backend-core/README.md), [backend-http](../backend-http/README.md) and [backend-kumi](../backend-kumi/README.md) with them.

### Stage 2: the engine underneath (about 3 hours)

Open Tsunagi. It is small and everything is explained in its `ARCHITECTURE.md`.

1. `Tsunagi/README.md`: the echo server example at the top.
2. `Tsunagi/examples/hello_http/main.cpp`: a whole HTTP server.
3. `Tsunagi/src/ARCHITECTURE.md`: the words **SQE**, **CQE**, **Loop**, **Operation**, the three flows (start, accept and receive, stopping).
4. `Tsunagi/include/tsunagi/core/loop.hpp`, then `Tsunagi/src/core/loop.cpp`.
5. `Tsunagi/src/core/buffer.cpp` and `timer.cpp`.
6. Then the guide: [tsunagi-core](https://github.com/ansekaihq/Tsunagi/blob/main/guide/en/tsunagi-core/README.md).

Then Kura: `Kura/README.md`, `Kura/include/kura/store.hpp` (the whole public API) and `Kura/src/ARCHITECTURE.md`. `Kura/src/engine.cpp` is big. Do not read it whole: read the architecture file, then only the part you want. Guide: [kura-core](https://github.com/ansekaihq/Kura/blob/master/guide/en/kura-core/README.md).

### Stage 3: one full feature, small (about 3 hours)

Pick **player tokens and sign-in**, because file 3 follows it.

1. [backend-players README](../backend-players/README.md) and `backend/src/players/ARCHITECTURE.md` (sections 1, 2.1, 2.2).
2. `backend/src/players/tokens.cpp` with its test `backend/tests/tokens_test.cpp`.
3. `backend/src/players/routes.cpp`. Read only `login` and the gate `refused`. Search for them with `grep -n "refused\|login" backend/src/players/routes.cpp`.
4. `backend/src/limits/limits.cpp`, the gate's rules. Guide: [backend-limits](../backend-limits/README.md).

### Stage 4: data and live values (about 3 hours)

- `backend/src/data/data.cpp`
- `backend/src/data/routes.cpp`
- `backend/src/realtime/` (`hub.cpp`, `realtime.cpp`, `routes.cpp`)
- Guides: [backend-data](../backend-data/README.md), [backend-realtime](../backend-realtime/README.md)

Skip `data/leases.cpp` until you have read about remote rooms.

### Stage 5: the wire and the link (about 4 hours)

- `backend/src/link/ARCHITECTURE.md`: the picture, flows 2.1 to 2.4
- `backend/src/link/cipher.cpp`
- `backend/src/link/kem.cpp`
- `backend/src/link/sessions.cpp`
- `backend/src/link/server.cpp`
- `backend/src/wire/wire.cpp`
- `SDKs/native/PROTOCOL.md`: read the "TCP and UDP Self" section next to `cipher.cpp`

### Stage 6: running developer code (about 5 hours)

1. Read `Inkpop/server/sketch.luau` and `lobby.luau` first: it is a real game written in Luau, with comments. See how `ansekai.on("join", ...)`, `message` and `ansekai.room.broadcast` look from the developer's side.
2. Then `backend/src/plugins/ARCHITECTURE.md` (the picture and flows 2.1 to 2.3). The reference of what Luau code may call is in the module guide [backend-plugins](../backend-plugins/README.md).
3. `backend/src/plugins/vm.cpp`: read the architecture file first, then look for where `ansekai.data` and others are opened.
4. `backend/src/rooms/matching.cpp`: a small, self contained piece (a line of waiting players).
5. `backend/src/rooms/ARCHITECTURE.md`, then the host in `rooms.cpp` only along "Open a room and play".
6. `docs/rooms.md`, `docs/physics.md`, `docs/worlds.md`.

### Stage 7: many servers (about 4 hours)

1. `docs/cluster.md` (the full plan, also what it says about when the main goes down).
2. `backend/src/network/ARCHITECTURE.md`, then `gossip.cpp`, `homes.cpp`, `peers.cpp`, `protocol.cpp`.
3. The rooms side: `rooms/network.cpp`, `remote_data.cpp`, `watch.cpp`.

### Stage 8: the SDKs (about 3 hours)

The smallest complete SDK is the web one.

1. `SDKs/native/PROTOCOL.md`: the contract.
2. `SDKs/web/src/index.ts`, `errors.ts`, `data.ts`, `http.ts`, `client.ts`. Then `auth.ts`, `realtime.ts`, `rooms.ts`.
3. `SDKs/native/src/ARCHITECTURE.md`, then `include/ansekai/ansekai.h` (the C API), then `src/client.cpp`.
4. Godot: `SDKs/godot/README.md`, then `SDKs/godot/demo/` (a small working game). Unity: `SDKs/unity/README.md`, then `Runtime/Core`.

### Stage 9: the panel (about 3 hours)

1. `frontend/ARCHITECTURE.md`, `server.mjs`, `src/proxy.ts`.
2. In Next.js each folder under `src/app` is a URL. Open `src/app/dashboard/page.tsx`, then one feature, for example `dashboard/games/[gameId]` for data.
3. The Kumi engine in `frontend/src/lib/kumi`: `graph.ts`, `layout.ts`, `compile.ts` and its tests `compile.test.ts`. Run the tests with `npm test`. Guide: [frontend-kumi](../frontend-kumi/README.md).

### Stage 10: how it ships and how it is tested (about 2 hours)

1. `deploy/README.md`, `deploy/ARCHITECTURE.md`, `deploy/install.sh`.
2. `backend/tests/ARCHITECTURE.md` and `backend/tests/e2e/harness.py` (the toolbox every suite uses), then one suite such as `rooms.py`.
3. `.github/scripts/backend-ci.sh`.

## When you get lost

| Situation | What to do |
| --- | --- |
| A word you do not know | [05-glossary.md](05-glossary.md) |
| A file you do not know | [04-repos-and-folders-map.md](04-repos-and-folders-map.md), "Which folder do I open when..." |
| A function you do not know | The matching `guide/en/<module>/part-N.md`: each file and function has an entry |
| "Why is it done this way?" | The `Failure`, `Security boundaries` and `How to add or change` sections of the module's `ARCHITECTURE.md`. Plans like `docs/cluster.md` give the reasons behind choices |
| A statement marked "unclear" in an `ARCHITECTURE.md` | The authors marked what they could not verify. Check it in the code, and fix the document |
| The CHANGELOG | `Ansekai/CHANGELOG.md` lists changes per version |

## A rule when you change something

The project keeps its own rules in files: `CONTRIBUTING.md` and `CLA.md` in the Ansekai repo, and `me/STYLE.MD` and `me/COMMIT.MD` in Tsunagi and Kura. Read them before you change code. And one rule of the database: **never add to a migration that was already written**, add the next number (the dev server may have run it).
