# Worlds and sync

A **world** is the still collision of a level: the floor, the walls, the terrain and the props nothing moves. A room template can name a world, its rooms then open with it in a Jolt world of their own. Objects with an **AnsekaiSync** component move in that world the same way on every client, and the server checks every move a player makes against it.

It comes in three parts, each of them used before the next one starts:

| Part | Holds |
| --- | --- |
| 1 | Worlds from Unity, a preview in the panel, a world on a template, objects a player moves with the check of their moves |
| 2 | Objects the server moves, an object a player pushes, doors and lifts in the check, Godot |
| 3 | An editor of worlds in the panel, the reports of cheats, what each player is sent (interest), maybe the Web SDK |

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

The server checks every file before it keeps it: the sizes, every number finite, every offset and index inside the data, every shape inside its limits. A file that fails is refused with the reason, nothing of it stays.

### Limits

| | |
| --- | --- |
| A file | 32 MB |
| Bodies | 16384 |
| Triangles of all meshes | 2 million |
| Points of a convex | 256 |
| A heightfield | 2049 × 2049 samples |
| Worlds of a game | 20 |
| Kept versions of a world | 30, and those that a version of a template names |
| Bytes of all worlds of a game | 512 MB |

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

Positions don't go through `room.state`: that is JSON made for game data, with its 10000 keys. Sync has packets of its own in the binary protocol, on the unreliable road of the room where it has one (datagrams of WebTransport, UDP) and in order on the others:

| Packet | Way | Holds |
| --- | --- | --- |
| spawn, despawn | both, reliable | An object, its prefab, its shape for the check, its owner |
| move | client → room | The object, a sequence, the time of the room, position, rotation, velocity |
| snapshot | room → clients | The time of the room and the objects that changed since what the client acknowledged |
| correction | room → owner, reliable | The object, the sequence it answers and where the object is |

A position is three `float32`, a rotation the smallest three of its quaternion in 16 bits each. A snapshot carries what changed only, so a still object costs nothing after its first.

### Checking a move

The server keeps for every object of a player the last state it accepted. A move goes through, in this order:

1. **Time**: the time the move carries must fall between the time of the room less the round trip and a bit, and a little ahead. Outside of it the server takes its own time instead and counts it.
2. **Speed**: the distance must fit in the speed the object may have for the time since the last move, plus a margin from the jitter of its ping. A move far past it is a teleport.
3. **Path**: Jolt casts the shape of the object from the accepted position to the new one against the world. The shape is cast a little smaller than it is, by the skin of a character controller, and lifted by its step height, so stairs, slopes and touching a wall never count.
4. **Inside**: at the new position the same shape must not sit deeper in the world than the margin.

A move that passes becomes the accepted state and goes to the others. One that fails doesn't: the owner gets a correction with the last accepted state, and its client puts the object there.

The speed, the skin and the step height come with the object when it spawns, read from its character controller or set on the component. An object without a speed has no speed check, only the path and inside.

### Lag

| Risk | What answers it |
| --- | --- |
| The owner waits for the server | It doesn't, a player object moves at once on its own client, the check runs behind it |
| A late or lost move looks like a jump | The time and the margin come from the measured ping and its jitter, a lost packet only makes the next move longer and its time says so |
| A correction comes a round trip late | The client puts the object at the corrected state and drops the moves it sent after the one the correction answers, they were made from a place that was refused |
| Others jitter | Others are drawn at the render time of the room, 100 ms behind, with the timeline of the SDK, like today |
| A slow client floods the room | Moves are kept to the tick rate, more than one move of an object in a tick keeps the newest |
| A player pushes an object of the server and it reacts late | Part 2: the client of that player predicts the object while they touch, or gets its authority for that time, and the server checks it like a player object |
| Physics of Unity and Jolt differ | Only a player object is moved by the engine of the client, and it is only checked against walls, not simulated again. Objects of the server are only moved by Jolt, the client draws them |

### Cheats

Every failed check adds to a **suspicion** of the player, more for a move further past the limit, and the suspicion fades with time. It is shown from 0 to 1. It is a measure of how far and how often the moves of a player broke the rules, not a proven chance that they cheat.

| Where it goes | |
| --- | --- |
| The code of the room | `ansekai.on("cheat", function(ctx, player, report) end)`, with the object, what failed, by how much and the suspicion |
| The logs of the room | A line for each report, at most one a second for each player |
| The template | An optional suspicion that kicks the player, off by default |

What the check finds: walking through walls, standing inside them, speed and teleports. It doesn't find aim, seeing through walls while every position goes to everyone, flying where the developer didn't give a fall speed, or values the client keeps like health. Part 3 sends each player only what is near it.
