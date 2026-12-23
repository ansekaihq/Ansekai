# backend-worlds — module index

Detail, function by function: [part-1.md](part-1.md). System-level view: [ARCHITECTURE.md](../../../backend/src/worlds/ARCHITECTURE.md) (Turkish: [ARCHITECTURE.tr.md](../../../backend/src/worlds/ARCHITECTURE.tr.md)). Turkish version of this page: [../../tr/backend-worlds/README.md](../../tr/backend-worlds/README.md).

## What this module is, in plain words

**Ansekai** is a game backend written in C++. **Tsunagi** is its io_uring network engine. **Kura** is its object store (where files live). **Kumi** is its visual/Luau scripting. A **game** is one project of a developer. A **room** is one running match of a game. A **home** is the one server that runs a game. **main** is the central server with the account database; a **node** is any server of the fleet. A **plugin** is a Luau script on the server. **Sync** (AnsekaiSync) is the opt-in feature that keeps moving objects in step between players and the server.

A **world** is the still collision of a level (walls, floors, meshes, terrain) plus a short list of objects that move (balls, doors, lifts). It is one binary file starting with `AWLD`. An exporter in Unity or Godot writes it, uploads it, and a room template can name it. Rooms opened with that template get the world inside a Jolt physics system (Jolt is the C++ physics library). The server uses it to check player moves (anti-cheat casts) and to simulate moving objects.

The module does four things:

1. Reads, strictly checks and writes the world file (`file.cpp`).
2. Turns a checked world into Jolt shapes once per server and shares them between rooms, inside a limit of memory for each game and for the server (`shapes.cpp`).
3. Runs one Jolt system per room: rays, shape casts, moving objects, players as bodies (`room_world.cpp`).
4. Serves the HTTP routes of the panel and the exporter upload (`routes.cpp`).

## Where it sits

```
Exporter (Unity/Godot) --> routes.cpp (ticket + upload) --> Kura (storage) + database
Panel browser          --> routes.cpp (list/detail/file/create/save/rename/delete)
rooms/rooms.cpp        --> shapes.cpp shared()  --> file.cpp parse() --> Built
rooms/rooms.cpp        --> RoomWorld (owns one per room)
plugins/physics.cpp    --> RoomWorld (Luau API: raycast, cast, objects)
rooms/sync.cpp         --> RoomWorld (anti-cheat casts, object ownership)
rooms/network.cpp      --> object_name(), kMaxFileSize (remote home serves the file)
main.cpp               --> add_routes()
```

It calls: `storage::get_object` / `put_object` (Kura), the database, `games::find_game`, `network::homes::member_ticket`, and `plugins::physics` (Jolt setup and memory accounting).

## File to part map

| File | What it holds | Where in part-1 |
|---|---|---|
| `include/ansekai/worlds/worlds.hpp` | limits, `ShapeType`, `Body`, `WorldObject`, `World`, `parse`, `write`, `object_name`, `add_routes` | [section](part-1.md#ansekaibackendincludeansekaiworldsworldshpp--public-types-and-limits-of-a-world-file) |
| `include/ansekai/worlds/shapes.hpp` | `Built`, `build`, `shared`, `add_bodies`, `add_objects`, `total_memory` | [section](part-1.md#ansekaibackendincludeansekaiworldsshapeshpp--the-shared-jolt-shapes-of-a-world) |
| `include/ansekai/worlds/room_world.hpp` | `CastShape`, `Hit`, `ObjectState`, `RoomWorld` | [section](part-1.md#ansekaibackendincludeansekaiworldsroom_worldhpp--the-per-room-physics-system) |
| `src/worlds/file.cpp` | strict parser, writer, `Reader` | [section](part-1.md#ansekaibackendsrcworldsfilecpp--read-check-and-write-the-world-file) |
| `src/worlds/shapes.cpp` | shape building, material groups, cache | [section](part-1.md#ansekaibackendsrcworldsshapescpp--build-and-cache-the-jolt-shapes) |
| `src/worlds/room_world.cpp` | `RoomWorld`, layers, glides, players | [section](part-1.md#ansekaibackendsrcworldsroom_worldcpp--the-jolt-system-of-one-room) |
| `src/worlds/routes.cpp` | panel routes, tickets, `keep_upload`, `Upload` | [section](part-1.md#ansekaibackendsrcworldsroutescpp--panel-routes-and-the-exporter-upload) |
| `migrations/150_worlds.sql` | tables `worlds`, `world_versions`, trash trigger | (not in part-1; see ARCHITECTURE section 4) |
| all limits | one table | [limits](part-1.md#settings-constants-and-limits) |
| gotchas | | [things that bite](part-1.md#things-that-bite) |
| recipes | | [how to change it](part-1.md#how-to-change-it) |

## Key concepts

- **World file `AWLD`**: header, JSON, padding, binary floats/indices. Each big array is a **Part** (`offset`, `count`).
- **Version**: each save is a numbered version; its file is named by sha256 hash and stored at `worlds/<game>/<hash>`. Same bytes share one file.
- **Locked world**: a world from an engine (not `panel`) cannot be edited in the panel.
- **Built**: the immutable Jolt shapes of one version, shared by all rooms of a server.
- **Moving object**: has a `key`; Dynamic (physics) or Kinematic (moved by room code).
- **Ticket**: short-lived signed proof (10 minutes) that lets an exporter upload one game's world.
- **Paying**: memory accounting so Jolt allocations are charged to the right owner.

## Reading order for a newcomer

1. This page, then "What this part is" and "How it works" in [part-1.md](part-1.md#what-this-part-is).
2. [ARCHITECTURE.md](../../../backend/src/worlds/ARCHITECTURE.md).
3. `worlds.hpp`, then `file.cpp` (the format).
4. `routes.cpp` (`keep_upload` is the core).
5. `shapes.cpp`, then `room_world.cpp`.
6. [Things that bite](part-1.md#things-that-bite) and the tests `tests/e2e/worlds.py`, `tests/fuzz/world_fuzz.cpp`.
