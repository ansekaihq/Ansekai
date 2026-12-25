# Rooms

A room is a running copy of the Luau of a **room template**: a match, a lobby or a world that players join. A room isn't tied to a server in the panel, it has an id, a template, a region and its players. Every room of the game shows on the Rooms page with its region, its server, its players and the time it has left.

## Templates

A template holds:

| Setting | Means |
| --- | --- |
| Code | Luau with `join`, `leave` and `message` handlers, and `start`, `tick` and `stop` like a loop |
| Tick rate | 1, 2, 4, 8, 16, 32, 64 or 128 ticks a second. Solo goes up to 8, Studio to 32, Live to 128 |
| Players at most | 1 to 1000 |
| Lifetime | 10 seconds to a day, an hour when nothing is said. A room can be opened with another one |
| Close when empty | Off, or the seconds a room may stay without players |
| Connection | WebSocket, TCP or UDP, with delivery, encryption and key exchange like the settings of a module |
| Matching | How many players a match puts together, and how long the first of them waits at most |
| Players can open rooms | Lets `rooms.create` of the SDK open rooms of this template |

Publishing keeps a version, new rooms take the live version and open rooms finish with the code they started with.

## Code of a room

```lua
local scores = {}

ansekai.on("join", function(ctx, player)
  scores[player] = 0
  ansekai.room.broadcast({ joined = player, map = ansekai.room.data.map })
end)

ansekai.on("message", function(ctx, player, message)
  if message.kind == "score" then
    scores[player] += 1
    ansekai.room.send(player, { score = scores[player] })
  end

  if scores[player] >= 10 then
    ansekai.room.close({ winner = player })
  end
end)

ansekai.tick(function(ctx, seconds)
end)
```

| Call | Does |
| --- | --- |
| `ansekai.room.id`, `ansekai.room.data` | The id of the room and what it was opened with |
| `ansekai.room.players()` | The players in the room now |
| `ansekai.room.send(player, message)` | Sends a table to one player |
| `ansekai.room.broadcast(message)` | Sends a table to every player |
| `ansekai.room.kick(player)` | Sends a player out with its synced objects, it can join again after 3 seconds |
| `ansekai.room.spectate(player, on)` | Lets a player see every synced object of a room with an interest radius, `false` takes it back. Gives whether the player is there |
| `ansekai.room.close(result)` | Ends the room after this step, `stop` runs and the result is kept |

`ctx.room` is the id of the room, `ctx.tick` and `ctx.rate` are like in a loop. A room reaches Player Data, the Realtime Database, the Cache and Storage like any other code.

## Opening rooms

Plugins, loops and rooms open rooms and send players to them:

```lua
ansekai.rpc("play", function(ctx)
  local room = ansekai.rooms.create("arena", { players = { ctx.player }, lifetime = 600, data = { map = "docks" } })

  return { room = room }
end)
```

| Call | Does |
| --- | --- |
| `ansekai.rooms.create(template, options)` | Opens a room and gives its id. Options: `players` (only they can join), `lifetime` in seconds, `data`, `region` (one the game picked, the first one without it) |
| `ansekai.rooms.add(room, player)` | Sends one more player to an open room |
| `ansekai.rooms.close(room, result)` | Ends an open room |
| `ansekai.rooms.list()` | The open rooms of the game |

A room that code opens starts once its run is saved: it finds what the run wrote before, and there is no room when the run fails. `add` and `close` work on it at once. When its server can't start it, the logs of the rooms say so.

A room opened without players lets every player of the game in. The panel opens rooms from a template too and closes them by hand. A template with "Players can open rooms" lets the SDK open them with `rooms.create(template, { region })`, others find them with `rooms.list`.

## Regions

The Settings page of a game picks the regions its rooms open in. Solo picks 1, Studio 3, Live 10. Without a pick rooms stay in the region of the game. A room in a region that isn't picked is refused, from the panel, from Luau, by matching and by players alike.

A room in another region runs on a server of that region, the one with the fewest rooms of the game. The game and its record stay on its home:

- The code of the room reaches Player Data, the Realtime Database, the Cache and Storage of the game through the home. Each of these calls commits on its own there, a step of a room on another server is not one transaction.
- The server of the room tells the home every second about its players, its use and its logs, the bill counts it on the home.
- A room whose server stays quiet for 30 seconds is closed on the home. A home that was away itself listens for 30 seconds first.
- When the home is away for a while, like for a restart, the rooms go on. What they write waits on their server and reaches the home when it is back. The data of a player that somebody else needed meanwhile keeps the newer value. A call that waits for the home has its answer or an error after ten seconds, and a write gets an error when 32 MB of a game wait there.
- Members sign these calls with the key of the network.

## Matching

```ts
const info = await ansekai.rooms.match("duel"); // Waits in the closest region of the game
const room = await ansekai.rooms.join(info.id);
```

Players wait in a line for each template and region on the home of the game. A room opens for them when the line has as many players as the template says, or with whoever waits when the first of them waited long enough. The SDK times a ping to a server of each region of the game and waits in the fastest, `{ region }` picks one. A game that wants its own matching still writes it in Luau with `ansekai.rooms.create` and `ansekai.rooms.add`.

## Ending

A room ends when its code calls `ansekai.room.close`, when it stayed empty for the seconds of its template, when its lifetime is up, from the panel, or with `ansekai.rooms.close`. It ends with an error when its code breaks five times in a row, or when its world takes more than 200 ms to move five times in a row. Its players hear `room.closed` with the reason and the result, the record keeps both.

When the server itself ends while the code of a room, a loop or a plugin runs, it remembers whose code that was. When it ends twice in a day with code of the same game, the code of that game rests on this server for a day, and longer when it happens again; the log of the game says so. A new version of the server starts over.

## Clients

A player joins with a ticket that `rooms.join` gives, it lives a minute and works once. A room on another server gives the ticket there, the answer has its address in `url`. With a WebSocket the ticket goes to `/api/socket?ticket=`. For TCP and UDP the client gets a session key for the ticket over TLS from `/api/rooms/link`, then talks the Self protocol like the modules do. Messages are `hello` first, then `message` with `data`, and `leave`.

## Billing

A room is paid like a loop: the memory it holds by the minute, the CPU time of its code and its ticks. Events of players cost CPU time and are not counted as ticks.
