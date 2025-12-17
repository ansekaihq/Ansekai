-- Rooms have a state their players see and talk in a binary format, the rooms page and the page of the Web SDK say how
UPDATE docs SET body = replace(body, $old$| `anteiku.history` | The last second of hit shapes, see [Lag compensation](/lag-compensation) |$old$, $new$| `anteiku.history` | The last second of hit shapes, see [Lag compensation](/lag-compensation) |
| `anteiku.room.state.set(key, value)` | Writes a value of the state that every player sees, `nil` removes it |
| `anteiku.room.state.get(key)`, `.delete(key)`, `.keys(prefix)` | Reads, removes and lists the keys of the state |

## State of the room

The state is a map of keys to values that the code writes and every player of the room sees. After each step the room sends every player only what changed since the state it has: a player that joins gets the whole state, after that only the keys that changed.

```lua
anteiku.on("join", function(ctx, player)
  anteiku.room.state.set("players/" .. player, { hp = 100, at = vector.create(0, 0, 0) })
end)

anteiku.tick(function(ctx, seconds)
  for id, body in bodies do
    anteiku.room.state.set("players/" .. id, { hp = body.hp, at = body.position })
  end
end)
```

A value is nil, a boolean, a number, text, a vector or a table of them. Writing the same value again sends nothing. A key is 200 characters at most, a value 16 KB, and the state holds 10000 keys and 2 MB.

## The binary format

The SDK talks to rooms in a binary format unless JSON is asked for. It is smaller than JSON: whole numbers are varints, a vector is twelve bytes, and a key of the state travels as text only the first time, after that as a small number. Messages can carry vectors in it, the code gets them as tables with `x`, `y` and `z`. Players of JSON and of the binary format can be in the same room.$new$),
    updated_at = now()
WHERE slug = 'rooms';

UPDATE docs SET body = replace(body, $old$| `rooms.join(id)` | Joins an open room and opens its connection, the room hears `join` |
| `room.send(message)` | Sends anything JSON can hold, the room hears it in `anteiku.on("message")` |
| `room.on(name, listener)` | `message`, `closed` (with its reason and result), `kicked` and `lost` |$old$, $new$| `rooms.join(id, { format })` | Joins an open room and opens its connection, the room hears `join`. The format is `binary` unless `json` is given |
| `room.send(message)` | Sends anything JSON can hold and a `Vector3`, the room hears it in `anteiku.on("message")` and the promise waits for the room to take it |
| `room.input(message)` | The same without waiting, for the inputs of every frame |
| `room.state` | A `Map` of what the code wrote with `anteiku.room.state`, it changes by itself |
| `room.on(name, listener)` | `message`, `state` (what changed: `set`, `removed`, `full` and `time`), `closed` (with its reason and result), `kicked` and `lost` |
| `room.serverTime()`, `room.renderTime()`, `room.ping` | The clock of the room, the moment others are drawn at, and the ping in seconds, see [Lag compensation](/lag-compensation) |$new$),
    updated_at = now()
WHERE slug = 'web-sdk';
