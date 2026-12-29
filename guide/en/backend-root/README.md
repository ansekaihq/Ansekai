# backend-root: build files and the server entry point

## What this module is

Ansekai is a game backend. It is one C++ server program that gives games accounts, data, rooms, plugins, files and more. This module is the "front door" of that program. It holds three things:

- `backend/CMakeLists.txt`: the recipe that compiles and links everything.
- `backend/cmake/luau-saturate.cmake` and `backend/cmake/luau-time.cmake`: two small patch scripts for the Luau library.
- `backend/cmake/box2d-pairs.cmake`, `backend/cmake/box2d-hits.cmake`: two for Box2D, and `backend/cmake/jolt-trees.cmake` for Jolt.
- `backend/src/main.cpp`: the `main()` function. It has no game logic. It reads settings, opens the database, registers every HTTP route, starts every background thread, then waits. It also decides how the server stops.

Note: the plan lists `include/ansekai/version.hpp`, but that file does not exist. The version comes from CMake as the macro `ANSEKAI_VERSION`.

## Words you need

- **Tsunagi**: the io_uring network engine Ansekai sits on (sibling folder `Tsunagi`).
- **Kura**: the object store (sibling folder `Kura`) that holds the files of the Storage module.
- **main** (a server role): the boss server of a network. It signs releases and owns the main database. A **node** is any other server of the network.
- **home**: the server where a game lives. Other servers reach that game through its home.
- **room**: a live match of players. **plugin**: a Luau script (a small safe scripting language) a developer uploads. **loop**: code that runs again and again on the server.
- **module**: one feature folder under `src/` (auth, rooms, storage...).
- **link**: the TCP/UDP server game clients connect to. A **Self packet** is a packet of that transport (not detailed here).
- **Kumi**, **world**, **sync**: features owned by other modules; `main.cpp` only calls them.

## Where it sits

```
 systemd (ansekai-backend.service, WatchdogSec=60)
        |  runs build/ansekai, sends SIGTERM to stop
        v
   main()  --- calls --->  every module under src/ (auth, db, http, rooms, network, ...)
        ^
        |  built by
   CMakeLists.txt --- builds ---> ansekai_core (all src/*.cpp except main.cpp)
                                  + tsunagi + kura + Luau + Jolt + Box2D + system libs
   tests/  link ansekai_core (they have their own main)
```

Nothing in the project calls into `main.cpp`. It is only started by systemd (or by hand, or by the `e2e` test).

## File to content to link

| File | What it holds | Where to read |
|---|---|---|
| `backend/CMakeLists.txt` | project, version, options, dependencies, targets `ansekai_core` and `ansekai` | [part-1](part-1.md#backendcmakeliststxt--the-build-recipe) |
| `backend/cmake/luau-saturate.cmake` | patch that makes Luau double to int casts safe | [part-1](part-1.md#backendcmakeluau-saturatecmake--a-patch-for-luau) |
| `backend/cmake/luau-time.cmake` | patch that makes long loops of the Luau library ask for the time | [part-1](part-1.md#backendcmakeluau-timecmake--the-library-keeps-the-time-too) |
| `backend/cmake/box2d-pairs.cmake` | patch that ends the search for pairs of a 2D world once it has them | [part-1](part-1.md#backendcmakebox2d-pairscmake--a-world-that-has-its-pairs) |
| `backend/cmake/box2d-hits.cmake` | patch that ends the look of a fast 2D body with the time of the step | [part-1](part-1.md#backendcmakebox2d-hitscmake--a-fast-body-stops-looking) |
| `backend/cmake/jolt-trees.cmake` | patch that keeps the trees of Jolt inside their arrays | [part-1](part-1.md#backendcmakejolt-treescmake--trees-that-stay-shallow) |
| `backend/src/main.cpp` | startup order, routes, threads, ticker, stop sequence | [part-1](part-1.md#backendsrcmaincpp--the-program-start-and-stop) |
| `main()` | the whole life of the process | [part-1](part-1.md#int-mainint-argc-char-argv) |
| constants and limits | `kTickPeriod`, `kLastWriteTries`, `kRoomsStopFor`, versions | [part-1](part-1.md#settings-constants-and-limits) |
| traps | what bites when you change it | [part-1](part-1.md#things-that-bite) |
| recipes | bump version, add module, add job | [part-1](part-1.md#how-to-change-it) |

Architecture of the module: [../../../backend/ARCHITECTURE.md](../../../backend/ARCHITECTURE.md).

## Key concepts

- `ansekai_core` is a static library of all sources except `main.cpp`. Tests link it.
- Signals are blocked first thing in `main()`. One dedicated signal thread waits for SIGTERM/SIGINT.
- The watchdog thread starts before database work, so slow migrations are not seen as a hang.
- What the last run left (leases, rooms that ended with it) is read before the first port opens.
- After the first port is open an error ends the process at once, the background threads are never joined.
- A 5 second ticker flushes numbers and logs to the database and sweeps old data. Files and cache have threads of their own.
- Stop = no new mails of games, rooms stop, ticker joined, last write with retries, remote data flush, the mails on their way written down, no mail left on its way to Amazon, then `std::_Exit` (no destructors).
- Dependencies are downloaded with pinned SHA256 hashes. Jolt is built deterministic and SSE4.2 only.

## Reading order for a newcomer

1. This README.
2. "How it works from start to finish" in [part-1](part-1.md#how-it-works-from-start-to-finish).
3. `CMakeLists.txt` section of part-1, then open the file next to it.
4. `main()` section of part-1 with `src/main.cpp` open.
5. "Things that bite" and "How to change it".
6. [ARCHITECTURE.md](../../../backend/ARCHITECTURE.md) for threads, stop and failure behavior.
