-- The native SDK draws others smoothly, hears rooms code sends a player to, stops any call and goes on with a broken download, its page says how
UPDATE docs SET body = replace(body, $old$`ansekai_upload_file` and `ansekai_download_file` move a file a piece at a time, a file of any size never sits whole in memory. A download goes to `path.part` and takes its name only when every byte came, a broken one leaves nothing. `ansekai_upload` saves bytes of memory, `ansekai_download` reads a file or a part of it into memory with an offset and a length. Options of an upload are JSON: `name`, `access` (private, players or public), `folder` and `contentType`, or `id` to put new bytes under a file that keeps its id. `ansekai_cancel_transfer` stops one, it ends with `aborted`.$old$, $new$`ansekai_upload_file` and `ansekai_download_file` move a file a piece at a time, a file of any size never sits whole in memory. A download goes to `path.part` and takes its name only when every byte came. One the network broke or the game stopped keeps `path.part` with the etag of the file in `path.part.etag`, and the next download of that file to that path goes on where it stopped, a file that changed meanwhile starts again. `ansekai_upload` saves bytes of memory, `ansekai_download` reads a file or a part of it into memory with an offset and a length. Options of an upload are JSON: `name`, `access` (private, players or public), `folder` and `contentType`, or `id` to put new bytes under a file that keeps its id. `ansekai_cancel` stops one, it ends with `aborted`.$new$), updated_at = now() WHERE slug = 'native-sdk';

UPDATE docs SET body = replace(body, $old$`ansekai_destroy` drops calls that are still waiting. A call already on the network finishes first, it waits at most `timeout_ms`.$old$, $new$`ansekai_destroy` drops calls that are still waiting. A call already on the network finishes first, it waits at most `timeout_ms`.

### Drawing others smoothly

```c
ansekai_timeline *enemy = ansekai_timeline_create(4, 1.0); /* x, y, z and the turn */

/* In ANSEKAI_ROOM_STATE, with the "time" of the change */
double at[4] = {x, y, z, yaw};
ansekai_timeline_push(enemy, time, at);

/* Every frame */
double now[4];
double moment = ansekai_room_render_time(client, room, 0);

if (ansekai_timeline_sample(enemy, moment, 1u << 3, now)) {
    /* draw the enemy at now[0], now[1], now[2] turned by now[3], the bit says the fourth number is an angle */
}

/* A shot goes with the same moment, the room checks it against what the player saw */
```

`ansekai_room_render_time` is the clock of the room a tenth of a second back, or the delay it gets. A timeline keeps a second of snapshots of numbers and blends the two around a moment, an angle turns the short way around. It belongs to the thread that uses it.

### Sent to a room

```c
static void assigned(void *user, const char *room)
{
    /* room is the JSON of the room code sent this player to, join it with its "id" */
}

ansekai_on_assigned(client, assigned, NULL);
```

Code of the game can put a player in a room, like a plugin that calls `ansekai.rooms.create` with the player in it or matching that found a room. The client asks every 2 seconds through `ansekai_poll` while a listener is set.

### Stopping a call

Every call returns an id, `ansekai_cancel` stops it and its callback runs with `aborted`. A call that still waits in line never goes out. One already on the network may have run on the server, only its answer is dropped. An upload, a download and a wait in line stop for real.$new$), updated_at = now() WHERE slug = 'native-sdk';
