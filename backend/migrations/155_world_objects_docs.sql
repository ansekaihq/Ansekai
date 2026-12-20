-- Objects of the world that move: the worlds page tells how they are exported and moved by the code, the page of synced objects how a touch hands
-- one to a player and how a door is a wall, the native page names its event

UPDATE docs SET body = replace(body, $old$## In the panel
$old$, $new$## Objects that move

A ball every player kicks, a crate, a door or a lift is placed in the scene like the rest of the level and moves in every room the same way. Give it **AnsekaiSync** with the authority **Server**: Export Scene sends it with the world as an object that moves, with a key the editor gives it, the same in every build. In Unity a Rigidbody that isn't kinematic makes it dynamic, it falls and gets pushed; in Godot a `RigidBody3D` that isn't frozen. Anything else is kinematic and only the code of the room moves it, like a door. Its shape is its first collider: a box, sphere, capsule, cylinder or convex shape, a mesh or a terrain can't move.

The room moves them with Jolt every tick and every client draws them, see [Synced objects](/sync). The panel draws them in the color of the brand. A world has at most 256, they count toward the synced objects of a room.

## In the panel
$new$)
WHERE slug = 'worlds';

UPDATE docs SET body = replace(body, $old$A shape is `{ shape = "sphere", radius }`, `{ shape = "capsule", radius, height }` standing up with `height` its straight part, or `{ shape = "box", size, rotation }`.
$old$, $new$A shape is `{ shape = "sphere", radius }`, `{ shape = "capsule", radius, height }` standing up with `height` its straight part, or `{ shape = "box", size, rotation }`. A ray and a cast meet the objects that move too.

`world:object(key)` gives an object that moves by its key, `nil` when the world has none of that key:

```lua
ansekai.on("message", function(ctx, player, message)
  if message.kind == "open" then
    ansekai.room.world:object("gate"):moveTo(vector.create(0, 4, 12), 1.5)
  end
end)
```

| Call | Does |
| --- | --- |
| `object:position()`, `object:rotation()`, `object:velocity()` | Where it is, how it is turned in radians around x, y and z, and how fast it goes |
| `object:setPosition(v)`, `object:setRotation(v)`, `object:setVelocity(v)` | Puts it somewhere at once, sets its speed |
| `object:addImpulse(v)` | Kicks a dynamic one |
| `object:moveTo(position, seconds, rotation)` | A kinematic one gets there in that time and pushes what is in the way, the rotation is kept when none is given |
| `object:owner()` | The player that holds it now, `nil` while the server moves it |
| `object:key()` | Its key |
$new$)
WHERE slug = 'worlds';

UPDATE docs SET body = replace(body, $old$    { "name": "Rock", "position": [3, 0, 7], "rotation": [0, 0, 0, 1],
      "shape": { "type": "mesh", "vertices": { "offset": 0, "count": 1200 }, "indices": { "offset": 14400, "count": 3600 } } }
  ],
  "source": { "engine": "godot", "version": "4.5", "scene": "arena.tscn" }
}
```$old$, $new$    { "name": "Rock", "position": [3, 0, 7], "rotation": [0, 0, 0, 1],
      "shape": { "type": "mesh", "vertices": { "offset": 0, "count": 1200 }, "indices": { "offset": 14400, "count": 3600 } } }
  ],
  "objects": [
    { "key": "ball", "name": "Ball", "position": [0, 3, 0], "rotation": [0, 0, 0, 1], "motion": "dynamic", "mass": 1.5,
      "shape": { "type": "sphere", "radius": 0.5 } }
  ],
  "source": { "engine": "godot", "version": "4.5", "scene": "arena.tscn" }
}
```

`objects` are the objects that move, each a body with a `key` of 1 to 64 letters, digits, `-` and `_`, a `motion` of `dynamic` or `kinematic` and a `mass` in kilograms.$new$)
WHERE slug = 'worlds';

UPDATE docs SET body = replace(body, $old$## As calls
$old$, $new$## Objects of the server

An object placed in the scene that every client shares, like a ball or a door, has the authority **Server**. It is part of the [world](/worlds), so every client has it in its scene already and the room finds it by its key: the room moves it with Jolt and every client draws it from the snapshots.

A player whose object touches a dynamic one holds it for a while, so a ball doesn't react late to the player that runs into it. Its client moves it with the physics of the engine at once, and the server checks those moves with the shape of the ball, walls and speed included. A second after the last touch, or when another player takes it while it is slow, the server moves it again from where it was accepted, with its speed. `is_held` in Unity and `is_held()` in Godot say when this player holds it, the code of the room asks `object:owner()`.

The objects of players are bodies in the same world, so a player that walks into a crate pushes it on the server too.

## As calls
$new$)
WHERE slug = 'sync';

UPDATE docs SET body = replace(body, $old$The room event `SyncSpawned` (`sync_spawned` in Godot) brings an object of another player with its prefab and data, `SyncDespawned` says it is gone, and `SyncCorrected` puts one of yours where the room says.$old$,
  $new$The room event `SyncSpawned` (`sync_spawned` in Godot) brings an object of another player with its prefab and data, or one of the server with its `key`, `SyncDespawned` says it is gone, and `SyncCorrected` puts one of yours where the room says. `SyncAuthority` says who holds an object of the server: this player, then move it with `sync_move` until the next one, or another one or `null` for the server, then draw it again.$new$)
WHERE slug = 'sync';

UPDATE docs SET body = replace(body, $old$3. **Path**: the shape of the object is cast from the accepted place to the new one with Jolt. Touching a wall, slopes and stairs as high as the step never count. A hit on the way is **wall**.$old$,
  $new$3. **Path**: the shape of the object is cast from the accepted place to the new one with Jolt. Touching a wall, slopes and stairs as high as the step never count. A hit on the way is **wall**. A kinematic object of the world, like a door, is a wall once it stood still for the round trip of the player and 200 ms more: the player saw it a little in the past. A ball, a crate and the objects of other players never are.$new$)
WHERE slug = 'sync';

UPDATE docs SET body = replace(body, $old$## Limits

A player has at most 8 synced objects and a room 256. An object placed in the level, that every client shares and the server moves, comes next: give the component to what a player makes.$old$,
  $new$## Limits

A player has at most 8 synced objects and a room 256, the objects of the world count toward them. An object of the world held by a player goes 30 m/s at most.$new$)
WHERE slug = 'sync';

UPDATE docs SET body = replace(body, $old$`ANSEKAI_ROOM_SYNC_SPAWNED` brings an object of another player, `ANSEKAI_ROOM_SYNC_DESPAWNED` says it is gone and `ANSEKAI_ROOM_SYNC_CORRECTED` puts one of yours where the room says.$old$,
  $new$`ANSEKAI_ROOM_SYNC_SPAWNED` brings an object of another player, or one of the world with its `key`, `ANSEKAI_ROOM_SYNC_DESPAWNED` says it is gone and `ANSEKAI_ROOM_SYNC_CORRECTED` puts one of yours where the room says. `ANSEKAI_ROOM_SYNC_AUTHORITY` says who holds an object of the world: this player after a touch, then move it with `ansekai_sync_move` at the epoch of the event, or the server again.$new$)
WHERE slug = 'native-sdk';
