-- Synced objects reach the Web SDK and WebGL builds of Unity, a template can send each player only what is near it, and the panel lists the
-- cheat reports: the page of synced objects tells all three, the page of the Web SDK gets its calls

UPDATE docs SET body = replace(body, $old$| C | `ansekai_sync_spawn` | `ansekai_sync_move` | `ansekai_sync_sample` | `ansekai_sync_despawn` |
$old$, $new$| C | `ansekai_sync_spawn` | `ansekai_sync_move` | `ansekai_sync_sample` | `ansekai_sync_despawn` |
| Web | `room.syncSpawn(options)` | `room.syncMove(object, position, rotation, velocity)` | `room.syncSample(object, room.renderTime())` | `room.syncDespawn(object)` |
$new$)
WHERE slug = 'sync';

UPDATE docs SET body = replace(body, $old$Synced objects need the binary format of rooms, the default of every SDK. The Web SDK and WebGL builds of Unity don't have them yet.$old$,
  $new$In the Web SDK the events are `syncSpawned`, `syncDespawned`, `syncCorrected` and `syncAuthority`. A WebGL build of Unity has synced objects through the Web SDK, **AnsekaiSync** included.

Synced objects need the binary format of rooms, the default of every SDK.$new$)
WHERE slug = 'sync';

UPDATE docs SET body = replace(body, $old$The logs of the room keep a line for each report, at most one a second for each player.$old$,
  $new$The logs of the room keep a line for each report, at most one a second for each player, a kick always. The **Cheats** card of the **Rooms** tab lists the players with reports, the most suspicious first; a player opens its reports with their kind, how far past the rule the move went, the template and the room. A deploy key that reads gets them from `GET /api/game/rooms/cheats?id=<game id>`.$new$)
WHERE slug = 'sync';

UPDATE docs SET body = replace(body, $old$## What it doesn't find
$old$, $new$## Interest

In a big room a player doesn't need every object. Turn on **Interest** in the World card of a template and give it a radius in meters: a player gets only the objects within it of one of its own, the objects of the world included. One that goes further comes as `SyncDespawned` once it is a tenth past the radius, so an object on the edge doesn't come and go, and it comes back as `SyncSpawned` with its place when it is near again. A player with no object of its own gets every object, and so does the list a client asks for after a lost spawn.

It saves bandwidth and keeps far players out of the snapshots, so a client sees less of what it shouldn't, but it is no wall check: someone behind a wall within the radius still comes.

## What it doesn't find
$new$)
WHERE slug = 'sync';

UPDATE docs SET body = replace(body, $old$A room can run on a server of another region than the game, `rooms.join` connects there by itself.
$old$, $new$A room can run on a server of another region than the game, `rooms.join` connects there by itself.

### Synced objects

An object this player moves, like its character, is the same in every client of the room. In a room whose template has a [world](/worlds) the server checks every move against it and takes back a way through a wall, a place inside one, too much speed or a jump, see [Synced objects](/sync). Places are y up, right handed and in meters.

```ts
const hero = await room.syncSpawn({ prefab: "Hero", shape: { center: new Vector3(0, 0.9, 0) }, maxSpeed: 6 });

room.on("syncCorrected", (correction) => player.position.copy(correction.position)); // The room put it back
room.on("syncSpawned", (object) => scene.add(make(object.prefab, object.object))); // An object of another player or of the world

// Every frame, even when it stands still
room.syncMove(hero, new Vector3(x, y, z), [0, 0, 0, 1]);

const other = room.syncSample(object); // Where it was at renderTime(), between two snapshots
```

| Call | Does |
| --- | --- |
| `room.syncSpawn(options)` | Makes an object: `prefab`, `data` up to 1 KB, a `shape` (a capsule, sphere or box with its `center`), `maxSpeed`, `step`, `skin`, `position` and `rotation`. Gives its id |
| `room.syncMove(object, position, rotation, velocity)` | Where it is now, every frame without waiting; `false` for an object that isn't this player's |
| `room.syncSample(object, time)` | Where an object of another player or of the world was at that time, `renderTime()` when none is given; `null` before its first snapshot |
| `room.syncDespawn(object)` | Takes it away |

The events are `syncSpawned` (with `owner`, `prefab`, `data`, `authority` and the `key` of an object of the world), `syncDespawned`, `syncCorrected` and `syncAuthority`: after a touch this player holds an object of the world and moves it with `syncMove` until the next `syncAuthority` gives it back. Synced objects need the binary format, the default of `rooms.join`.
$new$)
WHERE slug = 'web-sdk';
