# Worlds and sync

A **world** is the still collision of a level: the floor, the walls, the terrain and the props nothing moves. A room template can name a world, its rooms then open with it in a Jolt world of their own. Objects with an **AnsekaiSync** component move in that world the same way on every client, and the server checks every move a player makes against it.

It comes in three parts, each of them used before the next one starts:

| Part | Holds |
| --- | --- |
| 1 | Worlds from Unity, a preview in the panel, a world on a template, objects a player moves with the check of their moves |
| 2 | Objects the server moves, an object a player pushes, doors and lifts in the check, Godot |
| 3 | An editor of worlds in the panel, the reports of cheats, what each player is sent (interest), the Web SDK |

## A world

A world has a name, where it came from and its versions. One that came from Unity or Godot is **locked**: the panel shows it and never changes it, a new export is a new version. One made in the panel is edited there.

A template names a world, and publishing the template keeps the version the world has then. A new version of the world reaches rooms only with the next publish, so a room never changes its level while it runs and a rollback of the template brings its world back too. The panel says when a template is behind its world.

A world in a template can't be deleted. A version that a version of a template names stays while that version of the template stays.

### The file

One file holds a version, so one hash names it and a server that runs a room of another one fetches it by that hash and keeps it.

```
"AWLD" | format: u32 = 1 | size of the JSON: u32 | the JSON | zeros up to 4 bytes | the data
```

Every number is little endian. The JSON lists the bodies, the data holds what is too big for JSON as `float32` and `uint32`, a part of it is named by its offset in bytes from the start of the data and its count:

```json
{
  "bodies": [
    { "name": "Floor", "position": [0, 0, 0], "rotation": [0, 0, 0, 1], "friction": 0.6, "restitution": 0,
      "shape": { "type": "box", "halfExtents": [50, 0.5, 50] } },
    { "name": "Rock", "position": [3, 0, 7], "rotation": [0, 0, 0, 1],
      "shape": { "type": "mesh", "vertices": { "offset": 0, "count": 1200 }, "indices": { "offset": 14400, "count": 3600 } } }
  ],
  "source": { "engine": "unity", "version": "6000.0.32f1", "scene": "Arena" }
}
```

| Shape | Fields |
| --- | --- |
| `box` | `halfExtents` |
| `sphere` | `radius` |
| `capsule` | `radius`, `halfHeight`, along y |
| `cylinder` | `radius`, `halfHeight`, along y |
| `convex` | `points`: xyz of `float32`, the hull of them |
| `mesh` | `vertices`: xyz of `float32`, `indices`: three `uint32` for each triangle |
| `heightfield` | `samples`: `size` × `size` heights of `float32`, a row for each z and in it a sample for each x, `size` from 4, `scale` of a step in x, y and z; the body sits at its corner |

The axes are those of Jolt and Godot: y up, right handed, meters. The exporter of Unity turns its left handed axes: z changes its sign, so do x and y of a rotation, and a triangle is wound the other way. A scale is baked into the shape before it is written, the server never scales.

The server checks every file before it keeps it: the sizes, every number finite, every offset and index inside the data, every shape inside its limits, and what all bodies name together inside the ones below. Bodies may name the same part of the data, each still counts. A file that fails is refused with the reason, nothing of it stays.

### Limits

| | |
| --- | --- |
| A file | 32 MB |
| Bodies | 16384 |
| Triangles of all meshes | 2 million |
| Vertices of all meshes | 6 million |
| Points of all convex shapes | 1 million |
| Samples of all heightfields | 16.8 million, four of the largest |
| Points of a convex | 256 |
| A heightfield | 2049 × 2049 samples |
| Worlds of a game | 20 |
| Kept versions of a world | 30, and those that a version of a template names |
| Bytes of all worlds of a game | 512 MB |
| Memory of the shapes of a version, and of the worlds of all open rooms of a game on one server | 256 MB |
| Uploads of a game | one at a time, 120 in an hour |

### Routes

| Route | Does |
| --- | --- |
| `GET /api/game/worlds?id=` | The worlds of a game, the bytes they take and the limits |
| `GET /api/game/world?id=&worldId=` | A world and its versions |
| `GET /api/game/world/file?id=&worldId=&version=` | The file of a version, the panel draws it |
| `POST /api/game/worlds/create`, `/rename`, `/delete` | A world of the panel, empty; a new name; a world and its versions |
| `POST /api/worlds/ticket` | On the main: where the home of the game is and a ticket that opens only the upload of a world of that game for ten minutes |
| `POST /api/worlds/upload?name=&engine=` | On the home, with the ticket in `X-Ansekai-Ticket` and the file as the body: a new locked world, or a new version of the one with that name |

`id` is the game, like on every route of the panel. A file of 32 MB is bigger than a call between servers carries, so the panel and the exporters reach the home of the game directly with a ticket and the main only says where it is. An export never writes over a world made in the panel.

A deploy key reaches them like the code of a game: `read` the worlds and a world, `write` the ticket of an upload, `delete` the delete. The exporters of the engines keep the key in the settings of the user on the machine, never in a file of the project, so it never reaches a build or a repository.

## In a room

A server turns a version into Jolt shapes once and keeps them while a room uses them: the primitives in one static compound, each mesh and heightfield a body of its own. Jolt shapes don't change once made and count their references, so every room of the server shares them and none pays for them out of its 16 MB. A room makes its own `PhysicsSystem` with those static bodies and the bodies of its synced objects.

A room on another server gets the hash of the world with its spec. It fetches the file from the home of the game in pieces of 8 MB with signed calls and keeps only the shapes, in memory; the home gives a piece only to a member that runs an open room of that game with that world.

The code of the room reaches the world too, `ansekai.room.world` has `raycast` and `castShape`.

## Sync

An object with **AnsekaiSync** in a Unity scene or a Godot scene is the same object in every client of the room. Only the objects the developer gives it to are synced, nothing else costs a byte.

Each one has an **authority**:

| Authority | Who moves it |
| --- | --- |
| Player | The client of its owner moves it at once, like it would without a network. The server checks every move and takes back what can't be |
| Server | The server moves it in its Jolt world with real physics and sends it to everyone, no client decides where it is (part 2) |

An object placed in the scene has an id the editor gives it, the same in every build, so every client finds it. An object made while the game runs, like the character of a player, comes from a prefab the SDK knows: the client that makes it tells the room, the room gives it an id and the other clients make the same prefab.

### On the wire

Positions don't go through `room.state`: that is JSON made for game data, with its 10000 keys. Sync is in the binary format of rooms only, a client of JSON gets `sync_needs_binary`.

| What | Way | Holds |
| --- | --- | --- |
| call `sync.spawn` | client → room, reliable | `prefab`, `data` (JSON up to 1 KB), `position`, `rotation`; the reply is `{ object }`. SDKs still send a `shape`, `maxSpeed`, `step` and `skin` for servers up to 1.18, here they count for nothing |
| call `sync.despawn` | client → room, reliable | `{ object }` of its own |
| `0x85` move | client → room, like an input | varint object, varint epoch, varint seq, f64 time of the room, then position, rotation (x, y, z, w) and velocity as `f32` |
| event `sync.spawned` | room → everyone, reliable | `object`, `owner`, `prefab`, `data`, `position`, `rotation`; a player that says hello gets every object it sees |
| event `sync.despawned` | room → those who had it, reliable | `{ object }`, also when its owner left or was kicked |
| `0x95` snapshot | room → everyone, like the state | f64 time, byte full, varint total of a full one, varint count, then for each object varint object and ten `f32`: position, rotation, velocity |
| call `sync.list` | client → room, reliable | Every object the player sees as `objects`, for a client that saw one it was never told of |
| event `sync.correction` | room → owner, reliable | `object`, `epoch`, `seq` it answers, `position`, `rotation`, `velocity` |

A snapshot has the objects that moved since the last one and never those of the player it goes to; once a second it has all of them, so one lost in a datagram doesn't stay lost. A snapshot fits a datagram, more objects go in more packets. A player has at most 8 objects, a room 256.

Over UDP a push of the room is sent once and may get lost, so no event is the only way to learn something. A full snapshot says how many objects there are in all its parts: a client that got every part drops the objects the room doesn't have, their despawn got lost. A client that sees an object it was never told of asks `sync.list`. And moves of an older epoch that keep coming half a second after a correction, or two round trips of the player, bring the same correction again, a client keeps sending its place every frame even when it stands still. The end to end tests run a client over UDP that loses a quarter of what it receives.

### What the template says

A client only names the prefab of its object. What the room checks it with is in the template of the room, `room_templates.sync_objects`, one entry for each prefab:

```json
{ "prefab": "Hero", "shape": { "kind": "capsule", "radius": 0.4, "height": 1 }, "center": [0, 0.9, 0], "maxSpeed": 6, "step": 0.3, "skin": 0.08 }
```

| Field | Means |
| --- | --- |
| `prefab` | The name the SDK sends: the prefab in Unity, the path of the scene in Godot, `prefab` of the call. Up to 128 characters, each once |
| `shape` | `kind` capsule, sphere or box, with `radius`, `height` of the straight part of a capsule, `size` of a box, up to 20 m |
| `center` | Of the shape, from the place of the object. A character whose place is at its feet has it at half its height |
| `maxSpeed` | Meters a second, 0.1 to 1000. There is no object without a speed |
| `step`, `skin` | Stairs as high as the step are no wall, a wall as close as the skin is no hit. Up to 2 and 0.5 m |

It is written in the **Synced objects** card of the template, up to 64 entries, and a room takes it when it opens, without a publish; a room on another server gets it with its spec. A field that isn't there is the one of a capsule of 0.4 by 1 m around the place of the object that goes 10 m/s.

Once the template has an entry it needs one for every prefab, `unknown_prefab` is the answer for the others: a made up name is no way around the rules. Of a template without entries the room knows neither the shapes nor where the places of the objects are on them, so it only checks the speed, 10 m/s, and no walls. The log of the room names each prefab without an entry once.

### Making an object

A player makes 16 objects at once and then 2 a second, above it the answer is `too_many_spawns`. Near another object of the player, within 5 m, or near the place where its last one went, the way there counts like a move. The new object goes on with what is left of the time of the one it came from, a quarter of a second at most, while the one beside it keeps its own: a runner throws as it likes, and hops from one new object to the next go no faster than a walk. At the next tick the ways from up to four such places are cast against the world like the way of a move, one free way is enough. With a wall in all of them the new object stands at the nearest one and its owner gets a correction. An object whose own way wasn't checked yet is no such place. Anywhere else is free for the first 8 and then once in 5 seconds, `too_soon` is the answer before, and a way that takes too long or has a wall in it takes one of these while there is one: taking an object away and making it again somewhere else is no way to travel. An object that comes and goes between two ticks is told to nobody.

### Checking a move

The server keeps for every object of a player the last state it accepted, and checks the moves of the object at the next tick of the room, at most 8 of them in one tick. A move goes through, in this order:

1. **Epoch and order**: a move of an older epoch was made before the client took the last correction, from a place that was refused, and is dropped without a word. So is one whose seq isn't newer.
2. **Time**: the clock of an object runs from the moment it was made, or a player got hold of it. It has two accounts of seconds, the time its client says went by (`time` of the moves) and the time the server saw go by between their arrivals. Each move adds to both and takes what its way needs from both. The first keeps at most 250 ms, the second 2 s: the jitter of the network is there once and not with every move, so many small moves go no further than one long one, and the moves that come together after a pause of the network have the time of the pause. The time a client says may go back, it learns the clock of the room with the first ping.
3. **Speed**: the way must fit in that time at the `maxSpeed` of the prefab, ten percent more. 25 cm more are lent and paid back by the next moves. More than three times what was allowed and a meter is a **teleport**, less is **speed**. An object of the world that a player holds goes 30 m/s.
4. **Path**, when the template names its prefabs: Jolt casts the shape of the object from the accepted place to the new one against the world. The shape of the prefab is cast smaller by its `skin` and, for a capsule or a box, lifted by its `step`, so touching a wall, a slope and stairs never count. A hit on the way is **wall**.
5. **Inside**: at the new place the same shape must not sit deeper in the world than its skin, or it is **inside**.

A move that passes becomes the accepted state and goes to the others. One that fails doesn't: the object takes the next epoch, its owner gets a correction with the last accepted state, and the moves still on their way are dropped as old.

### Lag

| Risk | What answers it |
| --- | --- |
| The owner waits for the server | It doesn't, a player object moves at once on its own client, the check runs behind it |
| A late or lost move looks like a jump | A lost packet only makes the next move longer and its time says so, 250 ms are there for moves that come in a bunch, and up to 2 s after a pause |
| A correction comes a round trip late | The client puts the object at the corrected state and drops the moves it sent after the one the correction answers, they were made from a place that was refused |
| Others jitter | Others are drawn at the render time of the room, 100 ms behind, with the timeline of the SDK, like today |
| A slow client floods the room | Moves are kept to the tick rate, more than one move of an object in a tick keeps the newest |
| A player pushes an object of the server and it reacts late | Part 2: the client of that player predicts the object while they touch, or gets its authority for that time, and the server checks it like a player object |
| Physics of Unity and Jolt differ | Only a player object is moved by the engine of the client, and it is only checked against walls, not simulated again. Objects of the server are only moved by Jolt, the client draws them |

### Cheats

Every failed check adds to a **suspicion** of the player: a teleport 0.5, a wall 0.35, inside 0.25, speed 0.05 to 0.2 by how far past it went. The sum fades with time, about half of it is gone in 20 seconds, and it shows as `1 - e^-sum`, from 0 to 1. It is a measure of how far and how often the moves of a player broke the rules, not a proven chance that they cheat.

| Where it goes | |
| --- | --- |
| The code of the room | `ansekai.on("cheat", function(ctx, player, report) end)`, `report` has `object`, `kind`, `by` in meters and `suspicion` |
| The logs of the room | A line for each report, at most one a second for each player, they count for the 20 lines a second of the room. The reports of the panel don't |
| The template | `kickSuspicion`, between 0 and 1: a player that reaches it is kicked like with `room.kick`, nobody is kicked without it. A kicked player's objects go with it, what it held is free again, and it may join again after 3 seconds |

What the check finds: walking through walls, standing inside them, speed and teleports. It doesn't find aim, seeing through walls while every position goes to everyone, flying where the developer didn't give a fall speed, or values the client keeps like health. Part 3 sends each player only what is near it.

## Part 2: objects of the server

Part 1 syncs what a player moves. Part 2 adds what the level moves: a ball every player kicks, a crate on a lift, a door the code of the room opens. These are placed in the scene, the same in every client, and no client decides where they are.

### In the file

A world names its moving objects next to its still bodies, under `objects`. Each one is an object with **AnsekaiSync** set to the authority **Server** in the scene:

```json
{ "key": "5f1c2a9e", "name": "Ball", "position": [0, 3, 0], "rotation": [0, 0, 0, 1], "motion": "dynamic",
  "mass": 1.5, "friction": 0.4, "restitution": 0.6, "shape": { "type": "sphere", "radius": 0.5 } }
```

| Field | Means |
| --- | --- |
| `key` | The id the editor gave the object, the same in every build; a client finds its object by it |
| `motion` | `dynamic` falls and gets pushed, `kinematic` moves only where the code of the room sends it, like a door or a lift |
| `shape` | `box`, `sphere`, `capsule`, `cylinder` or `convex`; a mesh or a heightfield can't move |
| `mass`, `friction`, `restitution` | Of a dynamic one |

A world has at most 256 of them, they count toward the 256 objects of a room.

### In a room

The room makes them as bodies of its own Jolt system when it opens and steps that system every tick. A step has 200 ms, far more than a level needs: a world that takes longer five times in a row ends the room. The objects of players are kinematic bodies in the same system, moved to every place the room accepted, so a player that walks into a ball pushes it on the server. A snapshot carries the objects of the server like the others; a client that joins hears of each with `sync.spawned` and its `key`.

The code of the room reaches them by key, `ansekai.room.world:object("Door")`:

| Call | Does |
| --- | --- |
| `object:position()`, `rotation()`, `velocity()` | Where it is now |
| `object:setPosition(v)`, `setRotation(v)`, `setVelocity(v)` | Puts it somewhere, sets its speed |
| `object:addImpulse(v)` | Kicks a dynamic one |
| `object:moveTo(position, seconds, rotation)` | Moves a kinematic one there in that time, it pushes what is in the way |
| `object:owner()` | The player that holds it now, `nil` while the server does |

### A player that pushes

A ball drawn 100 ms behind the room reacts late to the player that runs into it. So a player that touches an object of the server gets it for that time: the room sends `sync.authority` with the owner and a new epoch, the client of that player moves it with its own physics and sends its moves, and the room checks them like the moves of any object of a player, walls and speed included. A second after the last touch, or when another player takes it while it is slow, it goes back to the server, which goes on from the last state it accepted, with its velocity, 33 m/s at most. How slow it is comes from how far it really went, not only from the velocity its client says.

| Event | Holds |
| --- | --- |
| `sync.authority` | `object`, `owner` (`null` for the server), `epoch`, `position`, `rotation`, `velocity` |

### Holding after 1.16.0

The code of the room wins: a call that moves an object a player holds takes it back first. A held ball falls: between touches it may be no higher than a ball thrown at the last touch with its speed up then, 10 m/s at most, and 0.3 m more, a half round trip and 100 ms after the touch, unless something still is right under it (`float`). A ball held up in the air with nothing still under it goes back to the server after 2 s and its holder rests a second, so a ball glued to a body falls; on the floor a player holds it as long as it touches it.

### Doors and lifts in the check

A move is cast against the kinematic objects of the world too, like doors and lifts. A player sees a door a little in the past, so a door that moved in the last round trip of that player and 200 ms more is not a wall to it yet: a move through it goes without a report. A closed door that stood still all that time is a wall like any other. The round trip is the lowest the player had in the room, 300 ms at most, a ping made high later buys no time. A ball, a crate and the bodies of other players are never walls.

### Steps

1. The file, the room system with dynamic and kinematic bodies, snapshots of them and the Luau calls.
2. Touch: the handoff of authority and the check against moving bodies.
3. The native SDK: `ANSEKAI_ROOM_SYNC_AUTHORITY`, an object it may move after a handoff.
4. The panel draws the objects of a world in their own color.
5. Unity: Export Scene writes the objects of the server, AnsekaiSync gets its authority and its key.
6. Godot: the same.
7. The docs.

## Part 3: the panel, interest and the Web SDK

### Cheat reports

Every report of a room is a line of the logs with the source `cheat`: `{room, player, object, kind, by, suspicion, kicked}`. It goes to ScyllaDB with the other logs of the game, or to `cheat_logs` without it, and is kept 30 days. A room on another server keeps its reports with its beat under `cheats` and the main server writes them, a kick always and the others at most once a second for each player. One game has 1,000 of them between two writes. `GET /api/game/rooms/cheats?id=` gives the reports and the emails of the players, the **Cheats** card of the Rooms page groups them by player with the most suspicious first.

### Interest

A template may have `interest_radius` in meters. A player then gets only the objects within it of one of its own: a snapshot leaves the others out, an object that comes near is spawned for that player with its place even when it didn't move, and one that goes further than a tenth past the radius is despawned. `Sync` keeps what each player saw, so an object on the edge doesn't come and go. A player whose objects went, like after a death, sees what is around the place of the last one, and one that never had an object sees nothing: the code of the room lets someone who only watches see everything with `ansekai.room.spectate(player, true)`. `sync.list` gives a player what it would see.

### The Web SDK

`room.syncSpawn`, `syncMove`, `syncSample` and `syncDespawn` speak the same packets as the native SDK: `0x85` for a move, `0x95` for a snapshot. A move is sent as it is over the WebSocket, TCP or UDP of Node, or as a datagram over WebTransport. A Unity WebGL build gets synced objects through the bridge to the Web SDK.

### The editor of the panel

A world made in the panel is edited there. The editor writes a file of primitives, boxes, spheres, capsules and cylinders, still or with a motion and a key, and `POST /api/game/worlds/save` keeps it as the next version with the same checks as an upload. A world from an export is never saved over, and an export never writes over a world of the panel.
