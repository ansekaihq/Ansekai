-- What a room checks the synced objects of players with: [{"prefab", "shape": {"kind", "radius", "height", "size"}, "center", "maxSpeed", "step", "skin"}]
-- It came from the client that made the object before, now the template says it for each prefab
ALTER TABLE room_templates ADD COLUMN sync_objects JSONB NOT NULL DEFAULT '[]';

UPDATE docs SET body = replace(replace(replace(replace(replace(replace(replace(replace(body,
$old$| Max Speed | Meters a second at most, 0 checks no speed |
| Step | Stairs as high as this are no wall, 0.3 |
| Skin | Touching a wall this close is no hit, 0.08 |
$old$, ''),
$old$The shape the server checks with comes from a `CharacterController`, a `CapsuleCollider`, a `SphereCollider` or a `BoxCollider` of the object. A correction$old$,
$new$The shape and the speed the server checks with are set in the template of the room, see [What the template says](#what-the-template-says). A correction$new$),
$old$The shape comes from the first `CollisionShape3D` of the body: a capsule, a cylinder, a sphere or a box. `corrected`$old$,
$new$A copy of another player's body is made only from a scene of **Project Settings › Ansekai › Sync › Scenes**, or one registered with `AnsekaiSync.register(scene)` before joining. `corrected`$new$),
$old$## What the room checks
$old$, $new$## What the template says

A client only names the prefab of its object. What the server checks it with is in the **Synced objects** card of the template of the room, one entry for each prefab: the name Unity uses, the path of the scene in Godot like `res://hero.tscn`, or the `prefab` of the call.

| Setting | |
| --- | --- |
| Shape | A capsule, a sphere or a box, with its size. The height of a capsule is its straight part |
| Center | Of the shape, from the place of the object: `0, 0.9, 0` for a character whose place is at its feet |
| Max speed | Meters a second, falling included |
| Step | Stairs as high as this are no wall, 0.3 |
| Skin | Touching a wall this close is no hit, 0.08 |

Once the card has an entry it needs one for every prefab, `unknown_prefab` is the answer for the others. Of a template without entries the server knows neither the shapes nor where their places are on them, so it only checks the speed, 10 m/s, and no walls. The log of the room names each prefab without an entry. New rooms take a change, open ones keep what they opened with.

## What the room checks
$new$),
$old$1. **Time**: a move may claim at most the time since the last accepted one, plus a margin for the ping of the player. A client can't save up time to jump with.
2. **Speed**: with a max speed, the distance must fit in it, ten percent more and 25 cm. Three times that and a meter is a **teleport**, less is **speed**.$old$,
$new$1. **Time**: the moves of an object together may claim the time that really went by and a quarter of a second for the jitter of the network, once and not with every move. After a pause of the network at most two seconds count.
2. **Speed**: the distance must fit in that time at the max speed, ten percent more and 25 cm. Three times that and a meter is a **teleport**, less is **speed**.$new$),
$old$A player with no object of its own gets every object, and so does the list a client asks for after a lost spawn.$old$,
$new$A player whose object went, like after a death, sees what is around the place it went from, and one that never had an object sees nothing. The code of the room lets someone who only watches see everything with `ansekai.room.spectate(player, true)`.$new$),
$old$A player has at most 8 synced objects and a room 256, the objects of the world count toward them.$old$,
$new$A player has at most 8 synced objects and a room 256, the objects of the world count toward them. A player makes 16 objects at once and then 2 a second, `too_many_spawns` is the answer above it. Near another object of the player, or near the place its last one went from, the way there counts like a move: it takes time and no wall may be in it. Anywhere else is free for the first 8, then once in 5 seconds like after a death, `too_soon` is the answer before.$new$),
$old$| A late or lost move looks like a jump | The margin comes from the measured ping, a lost packet only makes the next move longer and its time says so |$old$,
$new$| A late or lost move looks like a jump | A lost packet only makes the next move longer and its time says so, and a quarter of a second is there for moves that come in a bunch |$new$),
updated_at = now()
WHERE slug = 'sync';

UPDATE docs SET body = replace(body, $old$| `ansekai.room.kick(player)` | Sends a player out, it can join again |$old$,
$new$| `ansekai.room.kick(player)` | Sends a player out, it can join again a few seconds later |
| `ansekai.room.spectate(player, on)` | Lets a player see every synced object of a room with an interest radius, `false` takes it back |$new$), updated_at = now()
WHERE body LIKE '%ansekai.room.kick(player)%';

UPDATE docs SET body = replace(body, $old$and the suspicion that kicks a player, see [Synced objects](/sync) |$old$, $new$and the suspicion that kicks a player, see [Synced objects](/sync) |
| Synced objects | The shape and the speed the server checks each prefab with |$new$), updated_at = now()
WHERE slug = 'rooms';

UPDATE docs SET body = replace(replace(body,
$old$const hero = await room.syncSpawn({ prefab: "Hero", shape: { center: new Vector3(0, 0.9, 0) }, maxSpeed: 6 });$old$,
$new$const hero = await room.syncSpawn({ prefab: "Hero" }); // Its shape and its speed are set in the template of the room$new$),
$old$Makes an object: `prefab`, `data` up to 1 KB, a `shape` (a capsule, sphere or box with its `center`), `maxSpeed`, `step`, `skin`, `position` and `rotation`. Gives its id |$old$,
$new$Makes an object: `prefab`, `data` up to 1 KB, `position` and `rotation`. Gives its id. The template of the room says its shape and its speed, `shape`, `maxSpeed`, `step` and `skin` only count on servers up to Ansekai 1.18 |$new$), updated_at = now()
WHERE slug = 'web-sdk';

UPDATE docs SET body = replace(replace(body,
$old$options.center[1] = 0.9f;  /* A capsule of 1.8 m on its feet */
options.max_speed = 6;
$old$, ''),
$old$In a room with a world the server checks every move against the level, see [Synced objects](/sync).$old$,
$new$In a room with a world the server checks every move against the level, with the shape and the speed the template of the room says for the prefab, see [Synced objects](/sync).$new$), updated_at = now()
WHERE slug = 'native-sdk';

UPDATE docs SET body = replace(body, $old$and the server checks its moves against the world of the room, see [Synced objects](/sync).$old$,
$new$and the server checks its moves against the world of the room, with the shape and the speed the template says for its prefab, see [Synced objects](/sync). **Cube Party** needs one for `Cube`: a box of 1 by 1 by 1 m with the center 0, 0.5, 0 that goes 11 m/s.$new$), updated_at = now()
WHERE slug = 'unity-sdk';

UPDATE docs SET body = replace(replace(body, $old$and the server checks its moves against the world of the room, see [Synced objects](/sync).$old$,
$new$and the server checks its moves against the world of the room, with the shape and the speed the template says for its scene, see [Synced objects](/sync). Copies of other players are only made from the scenes the game lists in **Project Settings › Ansekai › Sync › Scenes**.$new$),
$old$Paste the Luau into a template called `cubes` in **Rooms** and publish it.$old$,
$new$Paste the Luau into a template called `cubes` in **Rooms**, add `res://cube.tscn` to its **Synced objects**, a box of 1 by 1 by 1 m with the center 0, 0.5, 0 that goes 11 m/s, and publish it.$new$), updated_at = now()
WHERE slug = 'godot-sdk';

UPDATE docs SET body = replace(body, $old$| `room_not_found`, `room_full`, `not_invited` | Joining a room didn't work |$old$,
$new$| `room_not_found`, `room_full`, `not_invited`, `kicked` | Joining a room didn't work, a kicked player joins again after 3 seconds |
| `line_full` | Too many players wait for a match, ask again in a while |
| `too_many_spawns`, `too_soon` | A player made too many synced objects at once, or one far from its last place too soon |
| `unknown_prefab` | The **Synced objects** of the template name other prefabs and not this one |$new$), updated_at = now()
WHERE slug = 'errors';
