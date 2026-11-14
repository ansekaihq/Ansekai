-- Documents of the docs site, the admin side writes them and the docs site shows the published ones
CREATE TABLE docs (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    slug TEXT NOT NULL UNIQUE CHECK (slug ~ '^[a-z0-9]+(-[a-z0-9]+)*$'),
    title TEXT NOT NULL,
    section TEXT NOT NULL DEFAULT '',
    position INTEGER NOT NULL DEFAULT 0, -- Sections follow their first document, documents follow this
    body TEXT NOT NULL DEFAULT '',        -- Markdown
    published BOOLEAN NOT NULL DEFAULT false,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX docs_order ON docs (position);

-- A first set to start from, every one of them can be changed or deleted
INSERT INTO docs (slug, title, section, position, body, published) VALUES ('introduction', 'Introduction', 'Start', 10, $doc$# Introduction

Anteiku is the backend of a multiplayer game: accounts, saves, a realtime database, files, a cache, server code in Luau and rooms that players join. You run it yourself, on one server or on many, and manage every game from the panel.

## What a game gets

| Module | What it does |
| --- | --- |
| Authentication | Email and password, guests who can keep their progress later, tokens your servers can check |
| Player Data | What each player keeps, with rules for what a client may change |
| Realtime Database | Values the whole game shares, clients hear every change |
| Files | Uploads in folders, public links and signed ones |
| Cache | Fast values in memory or on disk that may go away |
| Plugins | Luau functions that clients call, hooks and timers |
| Loops | Luau that keeps running at a tick rate |
| Rooms | Matches, lobbies and worlds that players join, in the regions you pick |

## How a client talks to it

Every module answers over HTTP, a WebSocket, TCP or UDP. The panel picks the connection of each module, the SDK follows it by itself. Keys of TCP and UDP travel inside TLS, the packets are sealed with the encryption you choose.

## Where to go next

- [Getting started](getting-started) sets up a game and makes the first call.
- [Web SDK](web-sdk) lists every call of the SDK.
- [Rooms](rooms) covers templates, matching and regions.
$doc$, true);
INSERT INTO docs (slug, title, section, position, body, published) VALUES ('getting-started', 'Getting started', 'Start', 20, $doc$# Getting started

## 1. Create a game

Sign in to the panel and press **New game**. Pick the region closest to your players, the game stays there for good.

## 2. Turn on a way to sign in

Open **Authentication** and add **Guest**, so players can start without an email. Add **Email and password** as well if players should keep an account.

## 3. Install the SDK

```sh
npm install @anteiku/web
```

## 4. Make the first call

The game key is on the **SDK** page of the game.

```ts
import { createClient } from "@anteiku/web";

const anteiku = createClient({ url: "https://your-server.example", gameKey: "..." });

await anteiku.auth.guest();
await anteiku.data.set("level", 3);

const level = await anteiku.data.get("level");
```

The value shows up in **Player Data** in the panel right away.

## Next

- Keep values that players must not change as **Server** keys and change them from a [plugin](web-sdk).
- Put players together in [rooms](rooms).
$doc$, true);
INSERT INTO docs (slug, title, section, position, body, published) VALUES ('web-sdk', 'Web SDK', 'SDK', 30, $doc$# @anteiku/web

Anteiku SDK for browser games and Node. It has no dependencies.

```ts
import { createClient, AnteikuError } from "@anteiku/web";

const anteiku = createClient({
  url: "https://your-server",
  gameKey: "key from the SDK page of the panel",
});

anteiku.auth.onChange((player) => {
  console.log(player ? `Signed in as ${player.email}` : "Signed out");
});

try {
  await anteiku.auth.register("player@example.com", "a good password");
} catch (error) {
  if (error instanceof AnteikuError && error.code === "email_taken") {
    await anteiku.auth.login("player@example.com", "a good password");
  }
}
```

The Auth module of the game must have the email and password method on.

`url` is the address of your site. When the game lives on another server of the network, the client asks once where, remembers it on the device and talks to that server from then on.

## Connections

Every module answers on every connection. A client starts on HTTP, and when the server says that a module wants WebSocket, TCP or UDP the next calls move there by themselves. `anteiku.protocol` is the connection in use, `anteiku.preferredProtocol` is the one the module asked for.

| Runs on | HTTP | TCP | UDP |
| --- | --- | --- | --- |
| Browser | Yes | No | No |
| Node | Yes | Yes | Yes |

A browser can't open TCP or UDP sockets, so it stays on HTTP or moves to WebSocket. `realtime.subscribe` always keeps a connection open, it uses the one the module wants and WebSocket if that one is HTTP or out of reach. It reconnects by itself and only asks for what it missed. Node needs an `https` url, keys only leave over TLS. A game with AES-GCM-SIV or ML-KEM stays on HTTP in Node too, for now. A failed move never breaks a call, the client keeps the connection it has. In Node, call `anteiku.close()` when you are done. A plugin with its own settings in the panel gets its own connection the same way, the first call of its function tells the client where it goes.

## Auth

| Call | Does |
| --- | --- |
| `auth.register(email, password)` | Creates a player and signs them in |
| `auth.login(email, password)` | Signs a player in |
| `auth.guest()` | Starts a player without an account, the game must have guests on in the panel. The player has `guest: true` and no email |
| `auth.upgrade(email, password)` | Gives the guest of this device an email and a password, it keeps its id, its saves and its session. Needs email and password on too |
| `auth.logout()` | Signs out, the device forgets the player even if the server can't be reached |
| `auth.me()` | Asks the server who is signed in, it throws `token_expired` when the session is over |
| `auth.expiresAt` | When the session ends, `null` if it never ends |
| `auth.currentPlayer` | The player of this device, without asking the server |
| `auth.onChange(listener)` | Calls the listener now and on every change, the result stops it |
| `data.get(key)` | Reads a key, `null` if it isn't there. `{ playerId }` reads a public key of another player |
| `data.list()` | Reads every key of the player. `{ playerId }` reads the public keys of another player |
| `data.set(key, value)` | Saves any JSON value. `{ version }` refuses the write if the key changed, `version: 0` only creates |
| `data.delete(key)` | Deletes a key, it takes `{ version }` too |
| `data.increment(key, by)` | Adds to a number in one step, two devices can't lose each other's change |
| `realtime.get(path)` | Reads a value that the whole game shares, `null` if it isn't there |
| `realtime.list(path)` | Reads the values at and under a path, `{ after, limit }` gives the next page |
| `realtime.subscribe(path, listener)` | Calls the listener with what is there now and with every change at and under the path, the result stops it |
| `realtime.set(path, value)` | Saves a value on a `shared` path, it takes `{ version }` like `data.set` |
| `realtime.delete(path)` | Deletes a value on a `shared` path |
| `plugins.call(name, params)` | Runs a function of a plugin on the server, `anteiku.fail("code")` arrives as an error with that code |

## Storage

Every file gets an id when it is uploaded, and every other call reaches it by that id. The id never changes, `replace` puts new bytes under it and `move` puts the file in another folder. Folders only help people find files, a folder exists while a file is inside it. Keep it in Player Data or the Realtime Database to find the file again.

```ts
const file = await anteiku.storage.upload(blob, { name: "avatar.png", access: "public" });

await anteiku.data.set("avatar", file.id);

const bytes = await anteiku.storage.download(file.id);
image.src = anteiku.storage.publicUrl(file.id);
```

| Call | Does |
| --- | --- |
| `storage.upload(body, { name, access, folder, contentType })` | Saves a `Blob`, `ArrayBuffer`, typed array or string as a new file of the player and gives it with its `id`, `folder` is a path like `levels/forest` |
| `storage.replace(id, body)` | Puts new bytes under the same id, `{ name }` renames it too |
| `storage.download(id)` | Reads the bytes as a `Uint8Array`, `{ range: { offset, length } }` reads a part |
| `storage.text(id)` | Reads a file as text |
| `storage.info(id)` | Reads the name, size, type and access of a file, `null` if it isn't there |
| `storage.list()` | The files of the player from the newest in every folder. `{ folder }` opens one folder and gives the folders right under it too, `""` is the root. `{ playerId }` shows what another player shares, `{ after, limit }` gives the next page |
| `storage.update(id, { name, access, folder })` | Renames a file, changes who reads it or moves it |
| `storage.move(id, folder)` | Moves a file to another folder, the id stays |
| `storage.delete(id)` | Deletes a file |
| `storage.url(id, { expiresIn })` | A link that works without a key for `expiresIn` seconds, one hour by default and a week at most |
| `storage.publicUrl(id)` | The link of a `public` file, it never expires |

Access is `private` for only its player, `players` for every signed in player and `public` for anyone with the game key. The bytes always move over HTTP, the other calls follow the connection of the module. Uploads and downloads have no timeout, pass `{ signal }` to stop one.

## Cache

Fast values that don't have to last, a restart of the server empties the cache. Every key picks a tier: `memory`, the default, is the fastest and small, `disk` keeps more and counts against the cloud saves.

```ts
await anteiku.cache.set("lobby", { players: 3 }, { ttl: 60 });
await anteiku.cache.set("level", bigLevel, { tier: "disk", ttl: 3600 });

const lobby = await anteiku.cache.get("lobby");
const leader = await anteiku.cache.get("leader", { shared: true });
```

| Call | Does |
| --- | --- |
| `cache.get(key)` | Reads a key of the player, `null` if it isn't there or ran out. `{ shared: true }` reads a key of the whole game, only server code writes those |
| `cache.set(key, value, { tier, ttl })` | Keeps a value, `ttl` is in seconds, 30 days at most, without it the key stays until the cache needs the room |
| `cache.setIfAbsent(key, value, options)` | Keeps a value only if the key isn't there, `false` when someone was first |
| `cache.delete(key)` | Deletes a key, `false` if it wasn't there |
| `cache.increment(key, by, options)` | Adds to a number in one step, a missing key starts from zero, the options only count for a new key |

A full cache throws `cache_full`. Plugins and loops reach it as `anteiku.cache` with the same calls, `{ player = id }` in the options or a player id as the last argument of `get` and `delete` names a key of a player.

## Rooms

A room runs the Luau of a template on the server for a match, a lobby or a world, players join it and talk to its code. Matching puts waiting players into rooms, server code opens rooms with `anteiku.rooms.create` and sends players to them:

```ts
const info = await anteiku.rooms.match("duel");
const room = await anteiku.rooms.join(info.id);

room.on("message", (message) => draw(message));
room.on("closed", ({ reason, result }) => showResult(reason, result));

await room.send({ kind: "move", x: 3, y: 4 });
```

| Call | Does |
| --- | --- |
| `rooms.match(template, { region })` | Waits in line in the closest region of the game, or the one given, and gives the room matching opened |
| `rooms.cancel()` | Leaves the line |
| `rooms.create(template, { region, data })` | Opens a room when the template lets players do so |
| `rooms.list({ template, region })` | Open rooms the player can join |
| `rooms.regions()`, `rooms.nearestRegion()` | The regions rooms of the game open in, and the one whose server answers this device the fastest |
| `rooms.current()` | The newest open room that code, matching or the player sent the player to, `null` if there is none |
| `rooms.onAssigned(listener)` | Calls the listener when code sends the player to a room, the result stops it |
| `rooms.join(id)` | Joins an open room and opens its connection, the room hears `join` |
| `room.send(message)` | Sends anything JSON can hold, the room hears it in `anteiku.on("message")` |
| `room.on(name, listener)` | `message`, `closed` (with its reason and result), `kicked` and `lost` |
| `room.leave()` | Leaves the room, the room hears `leave` |

A room can run on a server of another region than the game, `rooms.join` connects there by itself.

The template picks the connection like the settings of a module: WebSocket, TCP or UDP with its delivery, encryption and key exchange. Node takes TCP or UDP when the template asks for it, a browser always joins with a WebSocket. `room.protocol` tells which one a room uses.

## Errors

Everything throws `AnteikuError` with `code`, `status`, `retryAfter` in seconds and a `message` for people.

## Example

`examples/basic-site` is a small site with sign in, sign up and sign out, `npm run example` starts it.

## Tests

`npm test` runs without a server. `ANTEIKU_URL` and `ANTEIKU_KEY` add a run against a real one. `test/move.mjs` follows the connection setting of a real game.
$doc$, true);
INSERT INTO docs (slug, title, section, position, body, published) VALUES ('rooms', 'Rooms', 'Server code', 40, $doc$# Rooms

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

anteiku.on("join", function(ctx, player)
  scores[player] = 0
  anteiku.room.broadcast({ joined = player, map = anteiku.room.data.map })
end)

anteiku.on("message", function(ctx, player, message)
  if message.kind == "score" then
    scores[player] += 1
    anteiku.room.send(player, { score = scores[player] })
  end

  if scores[player] >= 10 then
    anteiku.room.close({ winner = player })
  end
end)

anteiku.tick(function(ctx, seconds)
end)
```

| Call | Does |
| --- | --- |
| `anteiku.room.id`, `anteiku.room.data` | The id of the room and what it was opened with |
| `anteiku.room.players()` | The players in the room now |
| `anteiku.room.send(player, message)` | Sends a table to one player |
| `anteiku.room.broadcast(message)` | Sends a table to every player |
| `anteiku.room.kick(player)` | Sends a player out, it can join again |
| `anteiku.room.close(result)` | Ends the room after this step, `stop` runs and the result is kept |

`ctx.room` is the id of the room, `ctx.tick` and `ctx.rate` are like in a loop. A room reaches Player Data, the Realtime Database, the Cache and Storage like any other code.

## Opening rooms

Plugins, loops and rooms open rooms and send players to them:

```lua
anteiku.rpc("play", function(ctx)
  local room = anteiku.rooms.create("arena", { players = { ctx.player }, lifetime = 600, data = { map = "docks" } })

  return { room = room }
end)
```

| Call | Does |
| --- | --- |
| `anteiku.rooms.create(template, options)` | Opens a room and gives its id. Options: `players` (only they can join), `lifetime` in seconds, `data`, `region` (one the game picked, the first one without it) |
| `anteiku.rooms.add(room, player)` | Sends one more player to an open room |
| `anteiku.rooms.close(room, result)` | Ends an open room |
| `anteiku.rooms.list()` | The open rooms of the game |

A room opened without players lets every player of the game in. The panel opens rooms from a template too and closes them by hand. A template with "Players can open rooms" lets the SDK open them with `rooms.create(template, { region })`, others find them with `rooms.list`.

## Regions

The Settings page of a game picks the regions its rooms open in. Solo picks 1, Studio 3, Live 10. Without a pick rooms stay in the region of the game. A room in a region that isn't picked is refused, from the panel, from Luau, by matching and by players alike.

A room in another region runs on a server of that region, the one with the fewest rooms of the game. The game and its record stay on its home:

- The code of the room reaches Player Data, the Realtime Database, the Cache and Storage of the game through the home. Each of these calls commits on its own there, a step of a room on another server is not one transaction.
- The server of the room tells the home every second about its players, its use and its logs, the bill counts it on the home.
- A room whose server stays quiet for 30 seconds is closed on the home.
- Members sign these calls with the key of the network.

## Matching

```ts
const info = await anteiku.rooms.match("duel"); // Waits in the closest region of the game
const room = await anteiku.rooms.join(info.id);
```

Players wait in a line for each template and region on the home of the game. A room opens for them when the line has as many players as the template says, or with whoever waits when the first of them waited long enough. The SDK times a ping to a server of each region of the game and waits in the fastest, `{ region }` picks one. A game that wants its own matching still writes it in Luau with `anteiku.rooms.create` and `anteiku.rooms.add`.

## Ending

A room ends when its code calls `anteiku.room.close`, when it stayed empty for the seconds of its template, when its lifetime is up, from the panel, or with `anteiku.rooms.close`. Its players hear `room.closed` with the reason and the result, the record keeps both.

## Clients

A player joins with a ticket that `rooms.join` gives, it lives a minute and works once. A room on another server gives the ticket there, the answer has its address in `url`. With a WebSocket the ticket goes to `/api/socket?ticket=`. For TCP and UDP the client gets a session key for the ticket over TLS from `/api/rooms/link`, then talks the Self protocol like the modules do. Messages are `hello` first, then `message` with `data`, and `leave`.

## Billing

A room is paid like a loop: the memory it holds by the minute, the CPU time of its code and its ticks. Events of players cost CPU time and are not counted as ticks.
$doc$, true);
INSERT INTO docs (slug, title, section, position, body, published) VALUES ('physics', 'Physics', 'Server code', 50, $doc$# Physics

Loops and plugins have [Jolt Physics](https://github.com/jrouwe/JoltPhysics) as `anteiku.physics`. A loop keeps a world at its top and steps it in the tick, so the world lives as long as the loop. A plugin can simulate a few seconds inside one run and answer with the result.

```lua
local world = anteiku.physics.world({ maxBodies = 256 })

local ground = world:addBox({ size = vector.create(50, 1, 50), position = vector.create(0, -0.5, 0), motion = "static" })
local ball = world:addSphere({ radius = 0.5, position = vector.create(0, 5, 0), restitution = 0.4 })
local goal = world:addBox({ size = vector.create(4, 2, 1), position = vector.create(0, 1, 20), motion = "static", sensor = true })

anteiku.tick(function(ctx, seconds)
  world:step(seconds)

  for _, pair in world:contacts() do
    if pair.a == goal or pair.b == goal then
      anteiku.realtime.set("match/goal", true)
    end
  end

  anteiku.realtime.set("match/ball", { x = ball:position().x, y = ball:position().y, z = ball:position().z })
end)
```

Vectors are the vectors of Luau (`vector.create(x, y, z)`). A table with `x`, `y` and `z`, or with three numbers, works too. Answers are always vectors. Rotations are angles in radians around x, y and z.

## World

| Call | Does |
| --- | --- |
| `anteiku.physics.world({ gravity, maxBodies })` | A new world, gravity is `(0, -9.81, 0)` and room is for 1024 bodies by default, 4096 at most |
| `world:addBox({ size, ... })` | A box, `size` is the whole box, 1 meter on every side by default |
| `world:addSphere({ radius, ... })` | A sphere, half a meter by default |
| `world:addCapsule({ radius, height, ... })` | A capsule standing up, `height` is its straight part |
| `world:step(seconds)` | Moves time on, a long step is cut into collision steps of 1/60 second, 4 at most, and to 0.25 seconds |
| `world:raycast(from, to)` | The first body on the line: `{ body, point, normal, fraction }`, nil when nothing is there |
| `world:contacts()` | The pairs `{ a, b }` that started touching in the last step, a sensor too |
| `world:body(id)` | The body with this id, nil when it was removed |
| `world:bodyCount()` | How many bodies the world has |

Every shape takes these options too: `position`, `rotation`, `motion` (`"dynamic"` falls and gets pushed, `"static"` never moves, `"kinematic"` only moves where the code sends it), `mass` in kilograms, `friction` (0.2), `restitution` (0 to 1, how much it bounces), `sensor` (it notices contacts and stops nothing) and `velocity`.

## Body

| Call | Does |
| --- | --- |
| `body:id()` | A number that finds the body again with `world:body(id)`, keep it in your own tables |
| `body:position()`, `body:rotation()` | Where it is and how it is turned |
| `body:velocity()`, `body:spin()` | How fast it moves and turns |
| `body:active()` | False while it sleeps, a body that stops moving sleeps until something touches it |
| `body:setPosition(v)`, `body:setRotation(v)` | Puts it somewhere at once |
| `body:setVelocity(v)`, `body:setSpin(v)` | Sets how fast it moves or turns |
| `body:addForce(v)` | Pushes it during the next step |
| `body:addImpulse(v)` | Kicks it at once |
| `body:moveTo(position, seconds)` | A kinematic body gets there in the next step and pushes what is in the way |
| `body:remove()` | Takes it out of the world, its id stops working |
| `body:valid()` | False once it was removed |

Two handles of the same body are equal with `==`, even when they came from different calls.

## 2D

Box2D 3.1 is there as `anteiku.physics2d` for platformers, top down games and anything flat. It works like the 3D world, with these differences:

```lua
local world = anteiku.physics2d.world({ gravity = vector.create(0, -9.81, 0) })

world:addBox({ size = { 40, 1 }, position = { 0, -0.5 }, motion = "static" })
local hero = world:addCapsule({ radius = 0.4, length = 1, position = { 0, 3 }, fixedRotation = true })

anteiku.tick(function(ctx, seconds)
  world:step(seconds)
end)
```

| 3D | 2D |
| --- | --- |
| `addBox({ size })` with three sides | `addBox({ size })` with a width and a height |
| `addSphere({ radius })` | `addCircle({ radius })` |
| `addCapsule({ radius, height })` | `addCapsule({ radius, length })`, standing up |
| `rotation` and `body:rotation()` as three angles | `angle` and `body:angle()` as one angle in radians, `body:setAngle(angle)` |
| `body:spin()` is a vector | `body:spin()` is a number, radians in a second |

Vectors are the same vectors of Luau with z left out, or tables with `x` and `y` or two numbers. Bodies take `fixedRotation`, so a character never falls over, and `bullet` for fast things that must not pass through thin walls. Everything else is the same: `motion`, `mass`, `friction` (0.6 here), `restitution`, `sensor`, `velocity`, `step`, `raycast`, `contacts`, `body(id)`, `bodyCount`, `moveTo`, `remove`. A step runs 4 sub-steps.

## Limits

- A machine has 4 worlds at most, 2D and 3D together. A world has room for 4096 bodies at most.
- Box2D keeps the 2D worlds of the whole server in one table of 1024, a server that is full says `this server has no room for another 2D world now`.
- The memory of Jolt counts against the memory of the loop (16 MB) or the plugin (8 MB), together with the memory of Luau. A world that would pass it stops with `physics ran out of memory`. The usage page shows it as the memory of loops, it is billed like the rest of it.
- The time of a step counts as code time, against the tick budget and the loop budget of the plan, like any other code.
- Sizes and places are between -10000 and 10000 meters.
- Mistakes are errors the code can catch with `pcall`: an unknown motion, a size of zero, a full world, a removed body.

## How it runs

Jolt 5.3 and Box2D 3.1 are built into the server, both hand their memory to the same counter. Every world runs on the thread of its loop with a job system of one thread, so a step never takes cores from other games. Jolt asks the server for memory through a hook that remembers which loop asked, so the memory of a world is counted for its loop and freed with it.

It is built with SSE4.2 and nothing newer, so the server runs on any x86-64 machine of the last decade, and in cross platform deterministic mode: the same steps give the same result on every server.

Bodies sink up to two centimeters into each other, that is how Jolt keeps stacks steady. A ball of radius 0.5 rests at about 0.48.
$doc$, true);
INSERT INTO docs (slug, title, section, position, body, published) VALUES ('cluster', 'Running on many servers', 'Self hosting', 60, $doc$# Running Anteiku on many servers

One Anteiku server can run everything. When one machine is not enough, servers join into a **network**. This page is the plan for that network and the reasons behind each choice.

## The rules in one place

- **Every game lives on exactly one server.** Its players, saves, realtime values, files, plugins and loops are on that server only. Copying a live game to many servers would be slow, expensive and never quite in sync.
- **Nobody votes.** Every fact has one owner and only the owner announces it. A server says "I hold games X and Y", nobody else speaks for it, so there is nothing to agree on.
- **There is no center for players.** A client never has to ask one special server where its game is. Every server knows the whole map.
- **The website has a home, the network does not.** The site and the panel run on the main server, but the network keeps going when the main server is gone.

## Roles

| Role | Address | Runs | How many |
| --- | --- | --- | --- |
| Main | `example.com` | Site, landing page, panel, admin, developer accounts, the list of games. It also holds games like any node. | 1 active |
| Standby main | none until it takes over | Follows the main, takes over its address when the main is gone | 0 or 1 |
| Node | `n1.example.com`, `n2.example.com`, ... | Games only. Every page answers 404, only the API of games and of the network is open. | Any |

A single server is simply a main with no other members, which is how every install starts.

## Joining

1. The first server is set up as a **main**. The setup creates the network: an id and a secret **network key**.
2. The admin side shows the key. It can be rotated, servers that already joined keep working.
3. A new server is set up as a **node**: in the setup page, or with `.env` for automation:

```
ANTEIKU_NETWORK_KEY=anteiku-net:<id>:<secret>
ANTEIKU_NETWORK_SEEDS=example.com,n1.example.com
ANTEIKU_NODE_NAME=n3.example.com
```

4. The node calls one of the seeds and shows the key. A seed that is a node passes the join on to the main, **only the main admits**. The main signs a **certificate** for the new member (its name, role, region and the time) with the key only it has, gives it a secret to prove who it is later, and answers with the list of members. The node keeps only members whose certificate is right.

Members talk over HTTPS: the join carries the keys of the network. A name or a seed with `http://` is refused unless `ANTEIKU_INSECURE_NETWORK=true`, which is only for a machine of a developer.


A node joins **once in its life**. After a restart it tries the members it remembers, one that answers is enough, and it learns everything that changed while it was down. Seeds are only the first door, they don't have to stay alive. A node that was off for so long that every address it knows is gone falls back to the seeds of `.env`.

**A member is named by its own subdomain for good** (`eu-1.example.com`). A new IP or a new machine only changes where the name points in DNS, nothing of the network notices. An IP, plain HTTP or a name without a dot is refused unless `ANTEIKU_INSECURE_NETWORK=true`, which is only for a machine of a developer. One `*.example.com` certificate covers every node.

## Knowing each other: gossip

Every second each server pings one random member over UDP and gets an answer. When there is no answer it asks a few others to try, so one bad link doesn't mark a server dead. News rides on these small packets:

- `n4 joined`, `n2 is suspect`, `n2 is gone`
- `n1 holds games X, Y, Z, version 7`

Each announcement carries a version from its owner, a newer one replaces an older one. The traffic per server stays the same whatever the size of the network, and news reaches everyone in a few seconds. This is the SWIM design that Consul and Cassandra use, built on the UDP of Kagune.

How it runs now:

- A member that misses its ping and the pings of the helpers is **suspect**. After 5 seconds without an answer it is **dead**. A member that hears it is suspect or dead answers with a higher version, a restart always starts with a higher one.
- Members are pinged in a shuffled round, so each one is checked within one round of the list. Every fifth ping goes to a dead member, a member that comes back is noticed.
- Every 30 seconds a member trades the whole list with another one, news that a lost packet dropped comes back this way. A restarted member trades it with every member it remembers.
- Every packet is signed with the **gossip key** of the network and carries its time, a packet from outside or an old copy is dropped. The gossip key comes with the join, rotating the key that admits members doesn't touch it.
- The address of a member comes from its packets, DNS is only asked for a member nobody heard from yet.
- The UDP port of gossip (`ANTEIKU_GOSSIP_PORT`, 4004) must be open between members.

## Regions

Every server has a **region**, a name like `Europe` or `Türkiye`. The setup asks for it, a node that joins from `.env` takes `ANTEIKU_REGION`. A region can have many servers.

A new game picks a region in the panel. The main gives it to the healthy server of that region with the fewest games and writes that server as its **home**. The game never moves: its region and its home stay for life, there is no route that changes them. A game made without a region opens in the region of the main.

The main writes a game for another server as **pending** and lets the account go before it calls the home, so a slow home never holds the next game of the account. When the home takes it the game is ready. A home that doesn't answer leaves it pending: the main tries again every 10 seconds, and after 2 minutes it drops the game and tells the home to drop it too, in case the home wrote it and only the answer was lost.

## Finding the home of a game

The client of a player looks in two places, none of them central:

1. **The device** remembers the home it found.
2. **The address it was given**, usually the main, answers `GET /api/network/home` with the address of the home. Every member answers it for its own games.

A game client that reaches the main for a game of another server gets `421` with the address of the home and goes there, a link to a file is redirected. A remembered home that stops answering is forgotten and asked about again.

The first plan had a hint of the home inside the game key and a map of every game on every member. Both can come later, the main is enough while games don't move.

## When a node goes down

Nothing moves on its own. The panel shows *"This node has a problem, we are working on it"* for the games of that node, the main knows from gossip that the node is gone and doesn't try to reach it. The games come back when the node does.

A standby for game nodes can come later without changing this design.

## When the main goes down

The standby main watches the main. Two servers alone can't tell a dead server from a broken link between them, so the other members act as **witnesses**: they only say what they see, the standby decides.

1. The standby stops hearing the main and asks the members. When more than half of them can't reach it for 30 seconds, the main is gone.
2. A main that can't see more than half of the members stops writing and keeps the panel read only. It knows it may be on the wrong side of a broken link.
3. The standby promotes its database, announces *"active main, epoch 5"* and points the DNS record of the domain to itself through the API of the DNS provider (Cloudflare first). The record has a short TTL.
4. The old main comes back, hears the newer epoch and becomes the standby.

Games don't notice any of this, they never depended on the main.

## Where data lives

| Main database | Node database |
| --- | --- |
| Developer accounts, sessions, Google identities, holds | Players, player sessions, token keys |
| Plans and billing | Player Data, Realtime Database, Cache (memory and its own Kakuhou folder, gone after a restart) |
| Games: id, name, owner, key, region, home node, deleted | Files of Storage (Kakuhou), plugins, loops |
| Site settings, landing page, network members | Module settings, usage counters, a copy of the account without its password |

In short: the main knows **account → games** and **game → home**, the home keeps **everything of the game**. The main has a row for every game, also for games on other servers, but only to know its owner, key, region and home; what the game does lives on its home.

| ScyllaDB, shared by every server |
| --- |
| Usage of every account on every server, the months of the bill, logs of plugins and loops |

The main database is copied to the standby by **PostgreSQL streaming replication**, synchronous with a fallback to asynchronous when the standby is down. Panel data changes rarely, so a synchronous copy costs little and a takeover loses nothing. Developers stay signed in after a takeover because sessions are copied too.

## Cache

The cache lives on the home of the game, like everything else of it, and nothing of it survives a restart. Keep what matters in Player Data. The game picks one of two tiers for every key:

- **Memory** is the fastest. Every plan keeps a part of the memory of the server for the account (Solo 1 MB, Studio 32 MB, Live 256 MB) and `ANTEIKU_CACHE_MEMORY` is what all caches of the server share, 256 MB by default. An account above its part borrows what is free; when the server needs it back, the oldest borrowed keys of any account go first. A key inside the part of its plan is never taken. When the parts of every account together are more than the server has, a write can be refused with `cache_full`.
- **Disk** keeps more, through Kakuhou on io_uring in its own folder (`ANTEIKU_CACHE_PATH`, `backend/cache` by default), emptied at every start. It is part of the cloud saves: Solo 50 MB, Studio 500 MB, Live 5 GB at most, and never more than the saves have free. When Player Data or the Realtime Database need the room, the oldest disk keys of the account make it. Inside what the plan allows, every game can set a smaller limit of its own on the Cache page (`POST /api/game/cache/settings` with `maxDisk` in bytes, null for the whole plan): a full game drops its own oldest keys on disk, and a smaller limit drops them at once. Every write gets a new object, so a late delete can't hit a newer value.

There is no mmap: a page that isn't in memory stops the thread until the disk answers, and the loops of the server must not wait. A key can have an end (`ttl`, 30 days at most). A key belongs to its player, or to the whole game; only server code writes keys of the whole game and players only read them. A deleted game loses its cache at once.

## The panel and games on other nodes

The panel always opens on the main. When it needs data of a game, the main checks that the developer owns the game, finds its home and forwards the request with a short **service ticket**: *user U on game G of member M, until time T*. The node checks it and never looks for developers itself, it keeps a copy of the account without its password so the checks of every module work as they do on the main. A new plan is sent to the nodes that hold games of the account.

Files are the one thing the main can't carry, an upload or a download is a stream. The file browser of the panel asks the main for a ticket of 5 minutes for that one game and talks to the home itself with it.

Calls of the main to a member wait 3 seconds for a connection and 15 for an answer. At most 16 wait on one member at once, the next ones get *busy* at once. After 3 calls in a row without an answer the main leaves the member alone for 10 seconds. So a slow member slows down only the pages of its own games. Connections stay open between calls.

When the home is down the panel shows *"This node has a problem, we are working on it"* in the list of games and on the pages of the game.

## Usage, limits and money

Usage of the whole network lives in **ScyllaDB**, every server is a client of the same cluster and every region a datacenter of it with 3 copies.

- **One limit for everything kept.** The cloud saves of a plan (Solo 1 GB, Studio 50 GB, Live 500 GB) hold Player Data, the Realtime Database, files and the cache on disk together, files have no room of their own. Only the size of one file has its own limit (50 MB, 1 GB, 5 GB). Saves come before the cache: when a save or a file needs room, the oldest disk keys of the cache go.
- **No limits for anyone.** Anteiku is open source, a server of its own owner needs no prices. The setup and the Site tab of the admin side have a switch that gives every account the unlimited plan: no game limit, no wall for saves, the most loops and ticks, no plans to buy and no bill in the panel. The main decides it and sends `unlimited` as the plan of every account to the homes, a node never decides it by itself. Turned off, every account is back on the plan it had.
- **Buying a plan.** A plan that costs more never changes with a click: the panel opens a payment page and `POST /api/plan` answers `402 payment_required`. The payment page lives only in the frontend until a payment provider is connected, nothing typed in it leaves the browser. A cheaper plan changes at once when the games fit. The admin gives any plan from the Users tab without paying.
- **What use costs.** Above the plan an account pays for what its games do:
  - Loops: memory held over time ($0.00005 for a MB held a minute), the time the CPU really ran ($0.00002 for a CPU second) and ticks ($0.05 for a million).
  - Plugins: runs above what the plan includes ($0.20 for a million), CPU the same as loops, and memory: the most a run held, for as long as it ran, at the price of loop memory.
  - Realtime traffic ($0.10 a GB read, $0.20 a GB written) and file downloads ($0.08 a GB).
  - CPU is measured with the clock of the thread, so waiting for the database or the disk costs nothing. Every server writes the CPU, ticks and plugin memory of its accounts to `monthly_compute` in ScyllaDB, next to `monthly_usage`.
- **One row for each server.** For an account with games on it, a server writes `account, node, storage bytes, file bytes` every 2 seconds when they changed and every minute anyway. Only that server writes the row, so rows never fight, and it writes the whole number, so a write that comes twice changes nothing. The numbers come from the counters PostgreSQL keeps next to the data.
- **Everyone reads everything.** A server reads the rows of the accounts with games on it every 2 seconds. The total of an account is the sum of its rows. A server that goes down leaves its row, which is right: its data is still on its disk. No server is special, the main can go down and the limits stay.
- **The limit is soft.** A write checks *what is here now + what the others had at the last read ≤ plan*. Writes on many servers at once can pass the plan by what they write before they see each other, a couple of seconds of writing. A value of Player Data is at most 12 KB and requests are rate limited, so this is small next to a plan, and the bill counts what is really kept.
- **A server cut off from ScyllaDB** stops trusting numbers older than 15 seconds. Then it only uses an even part of what was left at its last read, as if every server of the account were still filling it, so a cut off server can't fill the plan alone.
- **Months for the bill** are rows of `(account, month), node` in the same way, written every 30 seconds for this month and the last one, so a server that was away tells its month when it is back.
- **Logs of plugins and loops** live in ScyllaDB too, one partition for a day of a game, and go away by themselves after 30 days.

A server without `ANTEIKU_SCYLLA_HOSTS` keeps usage and logs for itself, which is all a single server needs.

The first version had the main ask every node over HTTP and hand out shares of each plan. It is gone: it made the main special and needed care to never hand out too much.

## Deleting a game

A developer deletes a game by typing its name again. It stops at once: its clients get `game_stopped` and its loops stop, on its home too. A home that is down hears it when it is back, the main tries again every 10 seconds.

Its players, saves, realtime values, files, plugins and loops stay for **60 days** and then go, every server deletes them for its own games. The record of the game and its usage of every month stay for good, so a deleted game stays on the bills. The name of a deleted game is free again.

## Holding an account

The admin can **suspend** or **ban** an account for 1, 7 or 30 days or for good, and lift it. Nothing of the account is deleted.

- Suspended: the account signs in and looks at its panel, every change is refused with `account_suspended`.
- Banned: the account can't sign in and is signed out everywhere.
- Both stop every game of the account, on every server: the hold travels with the copy of the account to the homes of its games, the clients of the games get `game_stopped` and the loops stop. A hold whose time passed counts as none everywhere at once. Loops don't start by themselves after a hold, the developer starts them again.
- **Clients that are already connected are cut too**, on a hold and on a deletion: every message on their WebSocket, TCP or UDP connection is refused at once, their sessions of TCP and UDP go and their WebSockets close within two seconds. They come back and are refused like anyone else.
- **A home that is down hears it later.** Every change of an account that its homes must know, a hold or a new plan, raises the revision of the account. The main remembers which revision every home took and gives the others the account as it is now every 10 seconds, so a home that was down stops the games of a held account as soon as it is back.

The admin can't be held. The users page shows every account with its plan, games and deleted games.

## Observing

The observation page of the admin side shows what the main sees, every few seconds: its build and uptime, games that are active, opening, deleted or stopped by a hold, accounts that are held, whether ScyllaDB answers and when usage was last shared, and for every member its health, its games and the calls of the main to it: how many, how many failed, how long they take and whether the main leaves it alone now.

## Backups (waiting)

The standby of the main and backups of the nodes wait: they will be done on the server side by replicating every database. The plan of step 5 below stays as it is until then.

## Rooms (later)

Match rooms will run close to the players in any region and keep nothing:

- **Signed tickets.** The home node signs who the player is and what they bring into the match, the room checks the signature without a database.
- **One write at the end.** The room sends the result of the match back to the home node.
- **Relays.** A relay subscribes to the Realtime Database of the home node like a client and spreads changes in its region. It is a cache, the home stays the owner.

## Security

- Members talk over HTTPS, the network key admits new members and only the main admits them. The key can be rotated from the admin side.
- Tickets and certificates are signed with an **Ed25519 key that only the main has**, members get its public half when they join. A member that is taken over can't sign either.
- **Gossip takes no member without a certificate of the main**, and no new role or region of a member without a new one. Knowing the key of gossip isn't enough to slip a server into the network and have games placed on it.
- **One member can't take another down.** News that a member is suspect or dead counts only when two members said it within 30 seconds, or when this server saw it itself.
- **Replays don't count.** Packets carry their time and are dropped after 60 seconds, a packet that comes twice is dropped at once.
- **The admin can take a member out.** Its name is never admitted again, everyone else gets a new key of gossip at once, and a member that was away asks the main for it with the secret of its join. The member that is out never gets it. Its games stay on it and can't be reached.
- Gossip packets are signed but not encrypted, someone on the path can see the map of the network: names, regions and ports.

## Versions

Servers are never updated at the same moment, for a while a network runs two builds. What servers **send each other** has a format with a number: gossip packets, calls between servers, tickets and certificates. What each server keeps for itself, its PostgreSQL, changes with migrations and is no concern of the others.

- Every build reads a range of formats (`kOldest` to `kNewest` in `network/protocol.hpp`) and tells it in gossip together with its version, the network page shows both.
- A server **sends in the newest format that every member reads**. A gossip packet carries its format in its first byte, signed with the rest, a call between servers in `X-Anteiku-Protocol`.
- A packet in a format a build doesn't read is left alone, a call gets `426 protocol_unsupported`. A node that shares no format with the main can't join, it learns why.

A change of a format takes **two releases**:

1. The first reads the old and the new format and still sends the old one. Updating servers one by one breaks nothing.
2. When every member runs it, the network moves to the new format by itself. The network page tells which members hold it back.
3. A later release stops reading the old format.

Update the nodes first and the main last: the main is the one that starts sending a new ticket or certificate.

ScyllaDB is shared, two builds read and write the same tables. A change there follows the same rule: add a column that both read, stop using the old one, drop it only when no server uses it.

## Order of work

1. **Roles in the setup.** Main creates the network, a node joins with the key, nodes close the site. *(done)*
2. **Gossip over UDP, health of members, the network page of the admin side.** *(done)*
3. **Games placed on nodes by region, the main forwards the panel to them, the SDK finds homes.** *(done)*
4. **Usage and logs in ScyllaDB, every server writes its own row, soft limits.** *(done)*
5. Standby main and backups of nodes, done on the server side by replicating every database. *(waiting)*
6. Rooms and relays.
$doc$, true);
