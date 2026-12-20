-- Worlds and synced objects get pages of their own next to physics, and the pages of physics, rooms and the SDKs point to them

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('worlds', 'Worlds', 'Server code', 252, $doc$# Worlds

A world is the still collision of a level: its floors, walls, ramps, rocks and terrain, kept on the server. A room template names a world and every room of it opens with it. The code of the room casts rays and shapes against it, and the server checks every move of a synced object against it, see [Synced objects](/sync).

A world comes from the editor of your game. One menu in Unity or Godot sends the colliders of a scene, the panel shows them and keeps every version.

## Export from Unity

1. In the panel, open **Settings › Deploy keys** of the game and make a key that writes.
2. In Unity, choose **Ansekai › Export Scene...**.
3. Fill in the server, the id of the game, the key and the name of the world, then press **Export**.

Every enabled collider of the open scenes goes in when it isn't a trigger and has no Rigidbody: boxes, spheres, capsules, mesh colliders and terrains. A convex mesh of up to 256 points goes in as its hull, a bigger one as its triangles. The scale of an object is baked into its shape, and the left handed axes of Unity are turned to those of the server. An object with **AnsekaiIgnore** is left out with everything under it, and so is one with **AnsekaiSync**, it moves.

The key stays in the preferences of your machine, never in a file of the project.

## Export from Godot

1. Turn the plugin on in **Project › Project Settings › Plugins**.
2. Open the level and choose **Project › Tools › Ansekai: Export Scene...**.
3. Fill in the server, the id of the game, a deploy key that writes and the name of the world, then press **Export**.

Every `CollisionShape3D` of a `StaticBody3D` in the edited scene goes in: boxes, spheres, capsules, cylinders, convex and concave shapes and heightmaps. A node in the group `ansekai_ignore` is left out with everything under it, and so is a body with an **AnsekaiSync** node. The key stays in the metadata of the editor under `.godot`, which isn't part of the project.

## In the panel

The **Worlds** tab of the game lists its worlds with their bodies, triangles and size. A world from Unity or Godot is **locked**: the panel shows it in 3D as the lines of its shapes and never changes it. An export with the same name is the next version of the world, the last 30 versions stay, and any version can be shown.

A world can't be deleted while a template opens its rooms with it.

## On a template

The **World** card of a room template picks its world. Publishing the template keeps the version the world has then, so a new export reaches rooms only with the next publish and a rollback of the template brings its world back too. The card says when a template is behind its world.

A room that opens on another server fetches the world from the home of the game once and keeps it while rooms use it.

## In the code of a room

A room with a world has it as `ansekai.room.world`, `nil` when its template has none.

```lua
ansekai.on("message", function(ctx, player, message)
  if message.kind == "shoot" then
    -- Did the shot hit a wall before it reached its target?
    local wall = ansekai.room.world:raycast(message.from, message.at)

    if wall then
      ansekai.room.send(player, { blocked = wall.point })
    end
  end
end)
```

| Call | Does |
| --- | --- |
| `world:raycast(from, to)` | The first point of the level on the line: `{ point, normal, fraction }`, `nil` when the way is clear |
| `world:castShape(shape, from, to)` | Moves a shape from one place to another and gives the first hit: `{ point, normal, fraction, depth }`. A shape that starts inside something hits it at fraction 0, `depth` says how far it is in |

A shape is `{ shape = "sphere", radius }`, `{ shape = "capsule", radius, height }` standing up with `height` its straight part, or `{ shape = "box", size, rotation }`.

## Your own exporter

An engine of your own can export too. The file is one binary: `AWLD`, the format `1`, the size of a JSON, the JSON, zeros up to 4 bytes, then the data, every number little endian. The JSON lists the bodies:

```json
{
  "bodies": [
    { "name": "Floor", "position": [0, -0.5, 0], "rotation": [0, 0, 0, 1], "shape": { "type": "box", "halfExtents": [50, 0.5, 50] } },
    { "name": "Rock", "position": [3, 0, 7], "rotation": [0, 0, 0, 1],
      "shape": { "type": "mesh", "vertices": { "offset": 0, "count": 1200 }, "indices": { "offset": 14400, "count": 3600 } } }
  ],
  "source": { "engine": "godot", "version": "4.5", "scene": "arena.tscn" }
}
```

| Shape | Fields |
| --- | --- |
| `box` | `halfExtents` |
| `sphere` | `radius` |
| `capsule`, `cylinder` | `radius` and `halfHeight`, standing along y |
| `convex` | `points`: x, y and z of each point as `float32` in the data |
| `mesh` | `vertices` as `float32` and `indices` as `uint32`, three for each triangle |
| `heightfield` | `size` × `size` heights in `samples`, a row for each z with a height for each x, `scale` of a step; the body sits at its corner |

The axes are y up, right handed, in meters. A body may have `friction` and `restitution`. Then send it:

1. `POST /api/worlds/ticket` with `{ "gameId" }` and the header `Authorization: Bearer <deploy key>` answers `{ url, ticket, maxSize }`.
2. `POST <url>/api/worlds/upload?name=<world>&engine=godot` with the header `X-Ansekai-Ticket: <ticket>` and the file as the body. An empty `url` is the same server. `engine` is `unity` or `godot`.

The server checks every file before it keeps it, a file it can't use is refused with `invalid_world` and a message that says why.

## Limits

| | |
| --- | --- |
| A file | 32 MB |
| Bodies | 16384 |
| Triangles of all meshes | 2 million |
| Points of a convex | 256 |
| A heightfield | 2049 × 2049 samples |
| Worlds of a game | 20 |
| Versions kept | 30, and those a version of a template names |
| Bytes of all worlds of a game | 512 MB |

A world and its shapes are built once on each server and shared by every room that opens with it, so they don't count toward the memory of a room.$doc$, true);

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('sync', 'Synced objects', 'Server code', 254, $doc$# Synced objects

A synced object is the same in every client of a room: the character of a player, a thrown crate, a car. Put **AnsekaiSync** on it in Unity or Godot and it syncs with no code. Its client moves it at once like it would without a network, the room sends it to the others, and they draw it smoothly a little behind the room.

In a room whose template has a [world](/worlds), the server checks every move against the level. A move through a wall, a place inside one, too much speed or a jump is taken back: the object is put where the server last accepted it, and the code of the room hears how suspicious the player is.

## In Unity

Put **AnsekaiSync** on a prefab a player makes while the game runs, and put the prefab in **Synced Prefabs** of **AnsekaiBehaviour** or in a `Resources` folder. Once the client of **AnsekaiBehaviour** joined a room, the component tells the room about the object and sends where it is every frame. Other clients make the prefab of the same name.

| Field | |
| --- | --- |
| Prefab | What other clients make, the name of the object when it is empty |
| Max Speed | Meters a second at most, 0 checks no speed |
| Step | Stairs as high as this are no wall, 0.3 |
| Skin | Touching a wall this close is no hit, 0.08 |
| Delay | Seconds behind the room the copies of others are drawn, 0.1 |
| Only Mine | Components turned off on the copies of others, like the script that reads the keys, a camera or an audio listener |

The shape the server checks with comes from a `CharacterController`, a `CapsuleCollider`, a `SphereCollider` or a `BoxCollider` of the object. A correction moves a `CharacterController` and a `Rigidbody` their own way, `on_corrected` says when it happened, and `data` is JSON up to 1 KB the copies get, set before the object reaches the room.

## In Godot

Put an **AnsekaiSync** node under the body of a scene a player makes while the game runs. It has the same settings as in Unity: `prefab` is the scene other clients make, the scene the body is the root of when it is empty, and `only_mine` lists the nodes turned off on the copies. The shape comes from the first `CollisionShape3D` of the body: a capsule, a cylinder, a sphere or a box. `corrected` is emitted when the room put the body back, and `client` picks an `AnsekaiClient` when the game has more than one.

The autoload `AnsekaiSyncRooms`, which the plugin adds, makes the copies of others, also in a client that has no synced body of its own. A copy is made only from a scene of the game with an **AnsekaiSync** in it.

## As calls

The same works with calls, for a game that moves its objects itself. Places are on the axes of the server, y up and right handed; Unity turns its own with `to_server_axes`.

| | Make | Move every frame | Draw another | Take away |
| --- | --- | --- | --- | --- |
| Unity | `room.sync_spawn(options, done)` | `room.sync_move(object, position, rotation, velocity)` | `room.sync_sample(object, room.render_time(), out pose)` | `room.sync_despawn(object)` |
| Godot | `room.sync_spawn(options)` | `room.sync_move(object, position, rotation, velocity)` | `room.sync_sample(object, room.render_time())` | `room.sync_despawn(object)` |
| C | `ansekai_sync_spawn` | `ansekai_sync_move` | `ansekai_sync_sample` | `ansekai_sync_despawn` |

The room event `SyncSpawned` (`sync_spawned` in Godot) brings an object of another player with its prefab and data, `SyncDespawned` says it is gone, and `SyncCorrected` puts one of yours where the room says. Send the place every frame, even while the object stands still: over UDP a correction that got lost comes again only while moves come.

Synced objects need the binary format of rooms, the default of every SDK. The Web SDK and WebGL builds of Unity don't have them yet.

## What the room checks

The server keeps the last state it accepted for each object and checks the moves of the object at the next tick of the room:

1. **Time**: a move may claim at most the time since the last accepted one, plus a margin for the ping of the player. A client can't save up time to jump with.
2. **Speed**: with a max speed, the distance must fit in it, ten percent more and 25 cm. Three times that and a meter is a **teleport**, less is **speed**.
3. **Path**: the shape of the object is cast from the accepted place to the new one with Jolt. Touching a wall, slopes and stairs as high as the step never count. A hit on the way is **wall**.
4. **Inside**: at the new place the shape must not sit deeper in the level than its skin, or it is **inside**.

A move that passes goes to the others. One that fails doesn't: its owner gets a correction with the last accepted state, and the moves it sent after the refused one are dropped.

## Cheats

Every failed check adds to the suspicion of the player: a teleport 0.5, a wall 0.35, inside 0.25 and speed 0.05 to 0.2 by how far past it went. It fades with time, about half of it is gone in 20 seconds, and it shows as a number from 0 to 1. It measures how far and how often the moves of a player broke the rules, not a proven chance that it cheats.

```lua
ansekai.on("cheat", function(ctx, player, report)
  -- report.kind is "wall", "inside", "speed" or "teleport", report.by is in meters
  if report.suspicion > 0.8 then
    ansekai.room.send(player, { warning = "moves the server can't follow" })
  end
end)
```

The logs of the room keep a line for each report, at most one a second for each player. The **World** card of a template can kick a player whose suspicion reaches a level, like `ansekai.room.kick`. Nobody is kicked without it.

## Lag

| Risk | What answers it |
| --- | --- |
| The owner waits for the server | It doesn't, its object moves at once on its own client and the check runs behind it |
| A late or lost move looks like a jump | The margin comes from the measured ping, a lost packet only makes the next move longer and its time says so |
| A correction comes a round trip late | The client puts the object where the room says and the moves made before it are dropped |
| Others jitter | They are drawn at the render time of the room, 100 ms behind, between the snapshots around it |
| A packet gets lost over UDP | Once a second a snapshot has every object, a client that sees one it was never told of asks for the list, and an object whose despawn got lost goes with the next full snapshot |

## What it doesn't find

Aim, seeing through walls while every position goes to everyone, flying where the game has no fall speed, and values the client keeps like health. Keep those in the code of the room.

## Limits

A player has at most 8 synced objects and a room 256. An object placed in the level, that every client shares and the server moves, comes next: give the component to what a player makes.$doc$, true);

UPDATE docs SET body = replace(body, $old$| `world:raycast(from, to)` | The first body on the line: `{ body, point, normal, fraction }`, nil when nothing is there |$old$,
  $new$| `world:raycast(from, to)` | The first body on the line: `{ body, point, normal, fraction }`, nil when nothing is there |
| `world:castShape(shape, from, to)` | Moves a shape from one place to another and gives the first body it hits: `{ body, point, normal, fraction, depth }`. A shape is `{ shape = "sphere", radius }`, `{ shape = "capsule", radius, height }` or `{ shape = "box", size, rotation }`; one that starts inside something hits it at fraction 0 and `depth` says how far it is in |$new$)
WHERE slug = 'physics';

UPDATE docs SET body = replace(body, $old$| Players can open rooms | Lets `rooms.create` of the SDK open rooms of this template |$old$,
  $new$| Players can open rooms | Lets `rooms.create` of the SDK open rooms of this template |
| World | The level its rooms open with, see [Worlds](/worlds), and the suspicion that kicks a player, see [Synced objects](/sync) |$new$)
WHERE slug = 'rooms';

UPDATE docs SET body = replace(body, $old$| Code | Luau with `join`, `leave` and `message` handlers, and `start`, `tick` and `stop` like a loop |$old$,
  $new$| Code | Luau with `join`, `leave`, `message` and `cheat` handlers, and `start`, `tick` and `stop` like a loop |$new$)
WHERE slug = 'rooms';

UPDATE docs SET body = replace(body, $old$| `ansekai.history` | The last second of hit shapes, see [Lag compensation](/lag-compensation) |$old$,
  $new$| `ansekai.history` | The last second of hit shapes, see [Lag compensation](/lag-compensation) |
| `ansekai.room.world` | The level of the template, with `raycast` and `castShape`, see [Worlds](/worlds) |$new$)
WHERE slug = 'rooms';

UPDATE docs SET body = replace(body, E'\n## Errors\n', $new$
## Worlds and synced objects

**Ansekai › Export Scene...** sends the still colliders of the open scenes to Worlds of the game with a deploy key that writes, see [Worlds](/worlds). **AnsekaiSync** makes an object a player makes the same in every client of the room with no code, and the server checks its moves against the world of the room, see [Synced objects](/sync).

## Errors
$new$)
WHERE slug = 'unity-sdk';

UPDATE docs SET body = replace(body, E'\n## The demo\n', $new$
## Worlds and synced bodies

With the plugin on, **Project › Tools › Ansekai: Export Scene...** sends the still collision of the edited scene to Worlds of the game with a deploy key that writes, see [Worlds](/worlds). An **AnsekaiSync** node makes the body over it the same in every client of the room with no code, and the server checks its moves against the world of the room, see [Synced objects](/sync).

## The demo
$new$)
WHERE slug = 'godot-sdk';

UPDATE docs SET body = replace(body, E'\n## Build\n', $new$
## Synced objects

```c
ansekai_sync_options options;

ansekai_sync_options_init(&options);
options.prefab = "Hero";
options.center[1] = 0.9f;  /* A capsule of 1.8 m on its feet */
options.max_speed = 6;
ansekai_sync_spawn(client, room, &options, spawned, NULL);

/* Every frame, its body of the answer was {"object": number} */
ansekai_sync_move(client, room, hero, position, rotation, velocity);
ansekai_sync_sample(client, room, other, ansekai_room_render_time(client, room, 0.1), position, rotation, NULL);
```

`ANSEKAI_ROOM_SYNC_SPAWNED` brings an object of another player, `ANSEKAI_ROOM_SYNC_DESPAWNED` says it is gone and `ANSEKAI_ROOM_SYNC_CORRECTED` puts one of yours where the room says. In a room with a world the server checks every move against the level, see [Synced objects](/sync). They need the binary format of rooms.

## Build
$new$)
WHERE slug = 'native-sdk';
