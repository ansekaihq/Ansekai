-- The rest of the docs: every module, server code, connections, the panel and self hosting
-- A page that is there already stays as the admin wrote it, the first set only moves into the new order
UPDATE docs SET section = 'Start', position = 10 WHERE slug = 'introduction' AND section IN ('Start', 'SDK', 'Server code', 'Self hosting');
UPDATE docs SET section = 'Start', position = 20 WHERE slug = 'getting-started' AND section IN ('Start', 'SDK', 'Server code', 'Self hosting');
UPDATE docs SET section = 'SDK', position = 410 WHERE slug = 'web-sdk' AND section IN ('Start', 'SDK', 'Server code', 'Self hosting');
UPDATE docs SET section = 'Server code', position = 240 WHERE slug = 'rooms' AND section IN ('Start', 'SDK', 'Server code', 'Self hosting');
UPDATE docs SET section = 'Server code', position = 250 WHERE slug = 'physics' AND section IN ('Start', 'SDK', 'Server code', 'Self hosting');
UPDATE docs SET section = 'Self hosting', position = 630 WHERE slug = 'cluster' AND section IN ('Start', 'SDK', 'Server code', 'Self hosting');

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('how-it-works', 'How Anteiku works', 'Start', 30, $doc$# How Anteiku works

## Games and keys

Everything in Anteiku belongs to a **game**. A game has its own players, saves, files, code and rooms, nothing reaches another game. Every game has a **game key**, it is on the **SDK** page of the panel. The key only says which game a client means, it is not a secret: it ships inside the game. What a client may do comes from the player that is signed in and from the rules of each module.

## Modules

A game is made of modules, each one is a page in the panel:

| Module | Keeps or runs | Read more |
| --- | --- | --- |
| Authentication | Players, sessions and tokens | [Authentication](authentication) |
| Player Data | Values of each player | [Player Data](player-data) |
| Realtime Database | Values the whole game shares, live | [Realtime Database](realtime-database) |
| Files | Uploads in folders | [Files](files) |
| Cache | Fast values that may go away | [Cache](cache) |
| Plugins | Luau that clients call, hooks and timers | [Plugins](plugins) |
| Loops | Luau at a tick rate | [Loops](loops) |
| Rooms | Matches and worlds that players join | [Rooms](rooms) |

Every module has its own settings: the connection it wants, its rate limits and who may reach it from a client. The panel and server code always reach everything.

## Client and server

A client is your game, built with an SDK. It signs a player in and calls modules for that player. Anything a client must not decide, like gold, prices or who won, belongs on the server:

- **Rules** say what a client may read and write, key by key and path by path.
- **Plugins** are functions in Luau that clients call, they run on the server with the rules of the server.
- **Loops** and **rooms** keep running on the server and own their state.

```ts
// The client asks, the plugin decides
const { gold } = await anteiku.plugins.call("buy", { item: "torch" });
```

```luau
anteiku.rpc("buy", function(ctx, params)
  local gold = anteiku.data.get(ctx.player, "gold") or 0

  if gold < 10 then
    anteiku.fail("not_enough_gold")
  end

  anteiku.data.set(ctx.player, "gold", gold - 10)

  return { gold = gold - 10 }
end)
```

## Servers and regions

One server can run everything. A bigger install is a **network** of servers in **regions**. A game lives on one server of the region it picked for good, the SDK finds that server by itself. Rooms can run in more regions than their game, see [Rooms](rooms) and [Running on many servers](cluster).

## Cloud saves

Player Data, the Realtime Database, files and the cache on disk share one limit for the whole account, the **cloud saves** of its plan. See [Plans and billing](plans-and-billing).
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('authentication', 'Authentication', 'Modules', 110, $doc$# Authentication

Players sign in to a game, not to Anteiku. Every game has its own players.

## Ways to sign in

Open **Authentication** in the panel and add the ways players may use:

| Method | What the player does |
| --- | --- |
| Email and password | Signs up with an email and a password of 8 to 128 characters |
| Guest | Starts at once without an account. With email and password on, a guest can add them later and keep everything |

A game without any method on can't sign anyone in. Turning a method off keeps the accounts, they just can't use it until it is back.

```ts
await anteiku.auth.register("player@example.com", "a good password");
await anteiku.auth.login("player@example.com", "a good password");

// A guest keeps its id when it adds an email later
await anteiku.auth.guest();
await anteiku.auth.upgrade("player@example.com", "a good password");
```

`auth.onChange` hears every sign in and sign out, `auth.currentPlayer` is the player of this device without asking the server. The SDK keeps the session on the device, `localStorage` in a browser.

## Tokens

A signed in player gets a token, the SDK sends it with every call. The **Tokens** tab of the settings of Authentication picks its type and how long it lasts:

| Type | When to use it |
| --- | --- |
| Opaque | Random text only this server can read. The safe default |
| JWT (HS256) | Holds the player inside, signed with a secret of this server |
| JWT (EdDSA) | Your own game servers check it with the public key shown in the panel |
| PASETO v4 | Like JWT (EdDSA) with a stricter format |

A token lasts 0 to 3650 days, 0 means it never ends. A change counts for new sign ins, tokens that are already out keep their type and their end. An ended token answers `token_expired`, the player signs in again.

## Players in the panel

The **Users** tab lists the players of the game. From a row you can:

- **Reset password**: gives a new password that is shown once, every session of the player ends.
- **Reset sessions**: signs the player out on every device.
- **Delete**: the player and its sessions are gone for good.

## Hooks

A plugin can run when a player signs up or signs in, see [Plugins](plugins).

```luau
anteiku.on("player.registered", function(ctx, event)
  anteiku.data.set(event.player, "gold", 20)
end)
```
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('player-data', 'Player Data', 'Modules', 120, $doc$# Player Data

What each player keeps: a profile, settings, progress, an inventory. A value is anything JSON can hold, up to 12 KB, and a player keeps up to 100 keys.

## Reading and writing

```ts
await anteiku.data.set("level", 3);
const level = await anteiku.data.get("level"); // { key, value, version } or null

await anteiku.data.increment("coins", 5);
const everything = await anteiku.data.list();
await anteiku.data.delete("level");
```

```luau
-- Server code names the player, the rules don't stop it
anteiku.data.set(ctx.player, "level", 3)
local level = anteiku.data.get(ctx.player, "level")

anteiku.data.increment(ctx.player, "coins", 5)
local everything = anteiku.data.list(ctx.player)
anteiku.data.delete(ctx.player, "level")
```

`increment` adds in one step, two devices can't lose each other's change.

## Versions

Every key has a version that goes up with each write. A write with `{ version }` is refused with `version_conflict` when the key changed since it was read, `version: 0` only creates a key that isn't there.

```ts
const save = await anteiku.data.get("hero");

await anteiku.data.set("hero", { ...save.value, level: 4 }, { version: save.version });
```

## Rules

The **Keys** tab of the settings of Player Data says who reaches a key from a game client:

| Access | A client of the player | Other players |
| --- | --- | --- |
| Private | Reads and writes | Nothing |
| Public | Reads and writes | Read it with `{ playerId }` |
| Server | Only reads | Nothing |

A key without a rule follows the default, which is **Private** unless you change it. Keep anything players could cheat on, like gold, ranks or items, as **Server** keys and change them from a [plugin](plugins). A client that tries gets `read_only_key`.

```ts
// A public key of another player
const hero = await anteiku.data.get("hero", { playerId: "..." });
```

## In the panel

The **Player Data** page lists every player with its keys. You can read, change and delete values there, a change counts at once.
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('realtime-database', 'Realtime Database', 'Modules', 130, $doc$# Realtime Database

Values that the whole game shares and hears live: the version of the game, events, a leaderboard, a lobby. Values live at paths like `config/version` or `lobby/rooms/7`.

## Reading and listening

```ts
const version = await anteiku.realtime.get("config/version");
const page = await anteiku.realtime.list("events", { limit: 50 });

const stop = anteiku.realtime.subscribe("config", (change) => {
  console.log(change.path, change.value);
});
```

`subscribe` gives what is there now and then every change at and under the path. It keeps a connection open, WebSocket when the module is on HTTP, and asks only for what it missed after a reconnect. One connection listens to 32 paths at most.

## Writing

Only the panel and server code write, unless a path is **Shared**. A client writes a shared path with up to 4 KB, server code has the limits of the server.

```ts
await anteiku.realtime.set("lobby/players/mira", { ready: true });
await anteiku.realtime.delete("lobby/players/mira");
```

```luau
anteiku.realtime.set("events/double-gold", true)
local events = anteiku.realtime.list("events")
anteiku.realtime.delete("events/double-gold")
```

Listening clients hear a write of server code when its run ends well, a run that fails sends nothing.

## Rules

The **Paths** tab of the settings says who reaches a path from a game client. A rule covers everything under its path, the closest rule wins:

| Access | Who reads | Who writes |
| --- | --- | --- |
| Public | Anyone with the game key, even before signing in | Panel and server code |
| Players | Signed in players | Panel and server code |
| Shared | Signed in players | Signed in players too |
| Server | Nobody from a client | Panel and server code |

Paths without a rule are **Public** unless you change the default. A client that writes where it may not gets `read_only_path`.

## Limits

| What | Limit |
| --- | --- |
| A path | 256 characters, 16 levels deep |
| Paths of a game | 10,000 |
| A value from a client | 4 KB |
| A page of `list` | 200 values |
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('files', 'Files', 'Modules', 140, $doc$# Files

Uploads of players and files of the game: avatars, levels, replays. Every file gets an **id** when it is uploaded and keeps it for life, every other call reaches it by that id.

## Uploading and reading

```ts
const file = await anteiku.storage.upload(blob, { name: "avatar.png", access: "public", folder: "avatars" });

await anteiku.data.set("avatar", file.id);

const bytes = await anteiku.storage.download(file.id);
image.src = anteiku.storage.publicUrl(file.id);
```

`replace` puts new bytes under the same id, `move` puts the file in another folder. Keep the id in Player Data or the Realtime Database to find the file again. Folders only help people find files, a folder exists while a file is inside it.

## Access

| Access | Who reads it |
| --- | --- |
| Private | Only the player who uploaded it |
| Players | Every signed in player of the game |
| Public | Anyone with the game key, it can sit in an image tag |

`storage.url(id, { expiresIn })` gives a link that works without a key, for an hour by default and a week at most.

## From server code

```luau
local file = anteiku.storage.info(id)
local text = anteiku.storage.read(id) -- 1 MB at most, as a string
local link = anteiku.storage.url(id, 600)

anteiku.storage.setAccess(id, "public")
anteiku.storage.delete(id)
```

## Settings

The settings of Files say what players can do from a game client. The panel and plugins reach every file whatever these say.

| Setting | Default |
| --- | --- |
| Players upload their own files | On, off means only the panel and plugins add files |
| Largest file | 10 MB, from 0.001 to 5,000 MB. The plan has the last word |
| Files of a player | 100, up to 10,000 |
| Access of a new file | Private |

Uploads that are off answer `uploads_disabled`, a file over the size `file_too_large`.

## Cost

Keeping files counts against the cloud saves of the plan. What leaves the server costs $0.08 a GB.
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('cache', 'Cache', 'Modules', 150, $doc$# Cache

Fast values that don't have to last: a lobby, a cooldown, a counter, a level that is expensive to build. A restart of the server empties the cache, keep what matters in [Player Data](player-data).

## Tiers

Every key picks a tier:

| Tier | What it is |
| --- | --- |
| Memory | The default. The fastest, the plan keeps a part of the memory of the server for the account and lends more while there is room |
| Disk | Larger and a little slower, it counts against the cloud saves |

```ts
await anteiku.cache.set("lobby", { players: 3 }, { ttl: 60 });
await anteiku.cache.set("level", bigLevel, { tier: "disk", ttl: 3600 });

const lobby = await anteiku.cache.get("lobby");
const placed = await anteiku.cache.setIfAbsent("lock", true, { ttl: 10 });
await anteiku.cache.increment("visits", 1);
```

```luau
anteiku.cache.set("lobby", { players = 3 }, { ttl = 60 })
anteiku.cache.set("leader", { name = "Mira" }) -- A key of the whole game

local lobby = anteiku.cache.get("lobby")
anteiku.cache.increment("visits", 1)
```

A value is up to 12 KB, `ttl` is in seconds and 30 days at most. A full cache drops the oldest keys first, then answers `cache_full`.

## Keys of a player and of the game

A key from a client belongs to its player. A key of the whole game has no player, server code writes it and clients only read it with `{ shared: true }`.

```ts
const leader = await anteiku.cache.get("leader", { shared: true });
```

Server code names a player with `{ player = id }` in the options, or as the last argument of `get` and `delete`.

## Disk limit of a game

The plan gives the account a part of its cloud saves for the cache on disk. The **Cache** page of a game can keep that game to less of it, a smaller limit drops its oldest keys at once.
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('luau', 'Luau on the server', 'Server code', 210, $doc$# Luau on the server

Plugins, loops and rooms are written in [Luau](https://luau.org), the typed Lua of Roblox. The code runs in a sandbox on the server: it reaches the data of its own game and nothing else, no files, no network, no other game.

## What the code has

| Name | What it is |
| --- | --- |
| `anteiku.data` | [Player Data](player-data) of any player of the game |
| `anteiku.realtime` | The [Realtime Database](realtime-database) |
| `anteiku.storage` | [Files](files) of the game |
| `anteiku.cache` | The [Cache](cache) |
| `anteiku.rooms` | Opens [rooms](rooms) and sends players to them |
| `anteiku.physics`, `anteiku.physics2d` | [Physics](physics) worlds |
| `anteiku.log(...)` | A line in the logs of the panel |
| `anteiku.fail(code)` | Stops the run and undoes its writes, the client gets the code as an error |

The standard libraries of Luau are there too: `string`, `table`, `math`, `os.time`, `bit32`, `utf8` and `coroutine`. The editor of the panel completes every name and shows what it does.

## One run is one transaction

Every write of a run of a plugin, or of a step of a loop or a room, goes to the database together. When the code crashes or calls `anteiku.fail`, none of them stays and listening clients hear nothing.

```luau
anteiku.rpc("trade", function(ctx, params)
  anteiku.data.increment(ctx.player, "gold", -params.price)
  anteiku.data.increment(params.seller, "gold", params.price)

  if (anteiku.data.get(ctx.player, "gold") or 0) < 0 then
    anteiku.fail("not_enough_gold") -- Both writes are undone
  end
end)
```

A room that runs on another server than its game is the one exception: each data call commits on its own there. See [Rooms](rooms).

## Failing on purpose

`anteiku.fail("code")` is an answer, not a bug. The code is small letters, digits and `_`, 64 characters at most. The SDK throws it as an `AnteikuError` with that `code`.

```ts
try {
  await anteiku.plugins.call("buy", { item: "sword" });
} catch (error) {
  if (error.code === "not_enough_gold") showShop();
}
```

## Limits

| | Plugin run | Step of a loop or a room |
| --- | --- | --- |
| Memory | 8 MB | 16 MB, it stays between steps |
| Code time | 100 ms | Half the time between two ticks, 50 ms at most |
| Whole run with waits | 5 s | 1 s |
| Data calls | 100 | 50 |

A run over a limit ends with an error in the logs, its writes are undone. A loop or a room that fails five times in a row stops.

## Logs

`anteiku.log` and every error show on the page of the plugin, the loop or the room. Logs are a help, not data: they are kept for a while and lines that come too fast are dropped.
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('plugins', 'Plugins', 'Server code', 220, $doc$# Plugins

A plugin is Luau that runs when something asks for it: a client calls a function, a player signs up, a timer fires. A run starts fresh every time, nothing stays between runs except what it writes.

## Functions that clients call

```luau
anteiku.rpc("dig", function(ctx, params)
  local pickaxes = anteiku.data.get(ctx.player, "pickaxe") or 0

  return { gold = anteiku.data.increment(ctx.player, "gold", 1 + pickaxes) }
end)
```

```ts
const { gold } = await anteiku.plugins.call("dig");
```

`ctx.player` is the id of the player who called. A function with `{ public = true }` can be called without a player, `ctx.player` is `nil` then. The answer is anything JSON can hold, up to 64 KB. A name belongs to one plugin of the game, two plugins can't offer the same function.

## Hooks

```luau
anteiku.on("player.registered", function(ctx, event)
  anteiku.data.set(event.player, "gold", 20)
end)
```

| Hook | When |
| --- | --- |
| `player.registered` | After a player signs up |
| `player.signed_in` | After a player signs in |

## Timers

```luau
anteiku.every("boss", 60 * 60, function()
  anteiku.realtime.set("events/boss", { name = "Ember Wyrm" })
end)
```

A timer runs every 60 seconds at the most often, and every 30 days at the least.

## Writing and publishing

The editor of a plugin saves drafts, **Publish** makes the code live at once. The last 30 versions are kept, **Go back** makes an old one live again. A game has up to 50 plugins, a plugin is up to 64 KB of code.

**Try it** in the panel runs the text in the editor on the real data of the game, shows the answer and the logs, then undoes every change.

## Own connection

A plugin can keep connection settings of its own, separate from the Plugins module, for example UDP for one fast function. The SDK follows them by itself. See [Connections](connections).

## Cost

Every plan includes runs each month, more cost $0.20 a million. A run also pays for its memory, $0.00005 for a MB held a minute, and its CPU time, $0.00002 a second. Waiting for the database is free.
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('loops', 'Loops', 'Server code', 230, $doc$# Loops

A loop is Luau that keeps running at a tick rate, for a world, a boss or anything that moves by itself. Unlike a plugin, its variables stay between ticks.

```luau
local ticks = 0

anteiku.start(function(ctx)
  anteiku.log("started at", ctx.rate, "ticks a second")
end)

anteiku.tick(function(ctx, seconds)
  ticks += 1

  if ticks % 60 == 0 then
    anteiku.realtime.set("world/time", os.time())
  end
end)

anteiku.stop(function(ctx)
  anteiku.realtime.set("world/open", false)
end)
```

| Function | When it runs |
| --- | --- |
| `anteiku.tick(fn)` | Every tick, `seconds` is the time since the last one. A loop needs it |
| `anteiku.start(fn)` | Once when the loop starts |
| `anteiku.stop(fn)` | Once when it is stopped, a crash skips it |

`ctx.tick` counts the ticks before this one, `ctx.rate` is the tick rate and `ctx.loop` the name of the loop. Every step is one transaction, see [Luau on the server](luau).

## Running

A published loop starts and stops from the panel. Publishing a running loop moves it to the new code at once, its old variables go with the old code. A server that falls behind skips ticks instead of catching up.

## Plans

| Plan | Loops at once | Ticks a second | Code time of all loops in a second |
| --- | --- | --- | --- |
| Solo | 1 | 5 | 50 ms |
| Studio | 5 | 20 | 200 ms |
| Live | 20 | 60 | 1,000 ms |

A game has up to 50 loops, the plan says how many run at once.

## Cost

A loop pays for the memory it holds while it runs, $0.00005 for a MB a minute, even when it does nothing. On top come its CPU time, $0.00002 a second, and its ticks, $0.05 a million.

For matches and worlds with players, a [room](rooms) is often the better fit: it hears its players and ends by itself.
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('connections', 'Connections', 'Connections and security', 310, $doc$# Connections

Every module answers on every connection. The settings of a module say which one it wants, and the SDK moves there by itself.

| Connection | Good for |
| --- | --- |
| HTTP | Simple requests, nothing to keep open |
| WebSocket | A live connection that works in browsers too |
| TCP | A live connection that keeps the order |
| UDP | The lowest delay, for fast moving games |

A client starts on HTTP. When an answer says that the module wants another connection, the next calls move there. A browser can't open TCP or UDP, it stays on HTTP or moves to WebSocket. A failed move never breaks a call, the client keeps the connection it has.

## Delivery on UDP

| Delivery | What happens to a lost message |
| --- | --- |
| Reliable | Always arrives, in the order it was sent |
| Reliable unordered | Always arrives, the order can change |
| Sequenced | Only the newest counts, old ones are dropped |
| Unreliable | The fastest, a message can be lost |

## Security

HTTP and WebSocket are protected by TLS. TCP and UDP get a session key over TLS from `/api/link/session`, then every packet is sealed with the encryption the module picks:

| Encryption | |
| --- | --- |
| ChaCha20-Poly1305 | The default, fast on every device |
| AES-256-GCM, AES-128-GCM | Fast on chips with AES support |
| AES-256-GCM-SIV, AES-128-GCM-SIV | Stay safe if a nonce ever repeats |
| ARIA-256-GCM | The Korean standard, for local rules |

The key can also come from a quantum safe **key exchange**, ML-KEM-512, 768 or 1024. The client sends its public key, the server answers with a ciphertext and only the client can open it.

## Only this connection

A module can refuse every other connection. Turning it on can wait a few hours or days, so players who are online with an older build aren't cut off at once. While it is off, a client that comes another way still gets an answer and is told where to go. A game that ships the Web SDK keeps HTTP open next to it.

## Rooms

A room template picks its connection the same way, a browser always joins a room with a WebSocket. See [Rooms](rooms).
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('limits-and-access', 'Rate limits and access', 'Connections and security', 320, $doc$# Rate limits and access

Every module has a **Rate limit** and an **Access** tab in its settings.

## Rate limits

A rule counts requests and stops a client that sends too much:

| Field | Meaning |
| --- | --- |
| Who is counted | The same IP, or all IPs together |
| Window | The seconds the count covers |
| Requests | How many fit in the window |
| Block | Seconds the client is refused after it goes over, 0 only refuses until the count drops |

A new rule starts as 100 requests in 60 seconds from the same IP, blocked for 300 seconds. A refused call answers `rate_limited` with status 429 and `retryAfter`, the seconds until it may try again.

## Access

An allow list and a block list of addresses, one address or range on each line, like `203.0.113.7` or `10.0.0.0/8`. With an allow list only those addresses reach the module, a blocked address never does.

## SDK access

The **SDK access** switch on the Connection tab closes a module to game clients completely. The panel and server code still reach it, so a module can be server only.

## Rules of data

Who reads and writes which key or path is set per module, see [Player Data](player-data), [Realtime Database](realtime-database) and [Files](files).
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('errors', 'Errors', 'SDK', 420, $doc$# Errors

Every failed call throws an `AnteikuError`:

| Field | What it is |
| --- | --- |
| `code` | A short name like `version_conflict`, compare against it |
| `status` | The HTTP status of the answer |
| `retryAfter` | Seconds to wait before trying again, 0 when it doesn't matter |
| `message` | A sentence for people |

```ts
try {
  await anteiku.data.set("hero", hero, { version });
} catch (error) {
  if (error instanceof AnteikuError && error.code === "version_conflict") {
    reloadHero();
  }
}
```

## Codes you will meet

| Code | Means |
| --- | --- |
| `invalid_key` | The game key is wrong |
| `not_signed_in` | The call needs a player |
| `token_expired` | The session ended, sign in again |
| `invalid_credentials` | Wrong email or password |
| `email_taken` | That email has an account |
| `method_disabled` | The game doesn't allow this way of signing in |
| `sdk_disabled` | The module is closed to game clients |
| `wrong_connection` | The module only takes another connection now |
| `game_stopped` | The game was deleted or its account is held |
| `read_only_key`, `read_only_path` | A rule doesn't let the client write there |
| `version_conflict` | The value changed since it was read |
| `not_a_number` | `increment` on a value that isn't a number |
| `value_too_large` | The value is over its size |
| `too_many_keys` | The player has 100 keys already |
| `key_not_found` | The key isn't there |
| `uploads_disabled` | Players can't upload in this game |
| `file_too_large` | The file is over the largest size |
| `storage_full` | The cloud saves of the plan are full |
| `cache_full` | The cache has no room left |
| `plugin_error` | The plugin crashed, the reason is in its logs |
| `plugin_timeout`, `plugin_out_of_memory` | The run went over a limit |
| `rpc_not_found` | No published plugin offers that function |
| `room_not_found`, `room_full`, `not_invited` | Joining a room didn't work |
| `region_not_allowed` | The game didn't pick that region for rooms |
| `rate_limited` | Too many calls, wait `retryAfter` seconds |
| `timeout`, `network_error` | The server didn't answer, the SDK tells these apart |

A code that a plugin passes to `anteiku.fail` arrives the same way, with status 422.
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('plans-and-billing', 'Plans and billing', 'Panel', 510, $doc$# Plans and billing

An account has one plan, every game of it shares what the plan gives.

| | Solo | Studio | Live |
| --- | --- | --- | --- |
| A month | $0 | $49 | $299 |
| Games | 1 | 5 | No limit |
| Cloud saves | 1 GB | 50 GB | 500 GB |
| Largest file | 50 MB | 1 GB | 5 GB |
| Cache in memory | 1 MB | 32 MB | 256 MB |
| Cache on disk | 50 MB | 500 MB | 5 GB |
| Plugin runs in a month | 1 million | 10 million | 100 million |
| Loops at once, ticks a second | 1 at 5 | 5 at 20 | 20 at 60 |
| Room tick rate | 8 | 32 | 128 |
| Rooms open at once | 5 | 100 | 1,000 |
| Room regions | 1 | 3 | 10 |

**Cloud saves** are Player Data, the Realtime Database, files and the cache on disk of every game together.

## Use on top of the plan

| What | Price |
| --- | --- |
| Memory of loops, rooms and plugin runs | $0.00005 for a MB held a minute |
| CPU time of server code | $0.00002 a second, waiting for the database is free |
| Ticks of loops and rooms | $0.05 a million |
| Plugin runs above the plan | $0.20 a million |
| Realtime traffic | $0.10 a GB read, $0.20 a GB written |
| File downloads | $0.08 a GB |

Going over a number never stops a game, it only adds to the bill. Limits that protect the server, like the size of a file or the number of rooms, do refuse.

## The bill

The **Home** page of a game shows the CPU, the memory and the ticks of right now, and the bill of the month: what the whole account spent so far, and an estimate if the month goes on like this. The estimate counts every game on every server and leaves the plan itself out.

## A server of your own

Anteiku is open source. The admin of a server can give every account the unlimited plan on the **Site** page of the admin side, then the plans page and payments disappear. The admin can also give a plan to one account from the **Users** page of the admin side.
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('admin-side', 'The admin side', 'Panel', 520, $doc$# The admin side

The admin side manages the server itself. Its address is secret: the setup shows it once, anyone who isn't the signed in admin gets a 404 there.

| Page | What it does |
| --- | --- |
| Site | Whether signing in and signing up to the panel are open, and the unlimited plan for everyone |
| Setup | What the setup asked: the language, who may open the site, the landing page, the name and the region of this server |
| Landing page | Every text of the landing page in every language, and which sections show |
| Docs | The pages of Takatsuki, the docs site, see [Writing docs](writing-docs) |
| Network | The members of the network, their health and the key of the network, see [Running on many servers](cluster) |
| Users | Every account with its games. Hold an account for a while or for good, give it a plan |
| Observe | What this server and the network are doing now: health, calls between servers, counts |

## Private and public

A **private** site answers only the machine it runs on, everyone else gets a 404, but games still reach their API. A **public** site is open to everyone. The docs of a private site stay private too.

## Holding an account

A hold stops every game of the account at once: its clients are cut, its loops and rooms stop. Nothing of the account is deleted, lifting the hold brings everything back.
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('writing-docs', 'Writing docs', 'Panel', 530, $doc$# Writing docs

Takatsuki shows the pages written under **Docs** on the admin side. A published page shows up here within a few seconds, a draft stays on the admin side.

## A page

| Field | Meaning |
| --- | --- |
| Title | The name of the page, in the menu and on top of it |
| Address | The end of its link, small letters, digits and single dashes, like `getting-started` |
| Section | Pages with the same section are listed together, sections follow their first page |
| Published | Shown on Takatsuki or kept as a draft |

The arrows next to a page in the list move it up and down. A page opens in a full screen editor with a live preview, **Ctrl S** saves and **Escape** goes back.

## Markdown

Pages are Markdown with tables, lists, links and code. Raw HTML is shown as text. A first `# Heading` with the title of the page is left out, the page shows its title already. Second and third level headings make the **On this page** list.

Link to another page by its address: `[Rooms](rooms)`.

## The same code in many languages

Code blocks right after each other, each with another language, become one block with tabs. Picking a language picks it in every block of every page.

````md
```ts
await anteiku.data.set("level", 3);
```

```luau
anteiku.data.set(ctx.player, "level", 3)
```
````

Which shows like this:

```ts
await anteiku.data.set("level", 3);
```

```luau
anteiku.data.set(ctx.player, "level", 3)
```

Put a line of text between two blocks to keep them apart.
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('installing', 'Installing', 'Self hosting', 610, $doc$# Installing

Anteiku is a server in C++ and a panel in Next.js. The server needs PostgreSQL, ScyllaDB is only needed for a network of servers.

## What you need

- A C++23 compiler, CMake and Ninja
- PostgreSQL
- Node.js 20 or newer for the panel
- [Kagune](https://github.com/wyrexdev/Kagune) and Kakuhou next to the Anteiku folder

## Build and run

```sh
createdb -h localhost -U postgres anteiku
cp backend/.env.example backend/.env

cmake -S backend -B backend/build -G Ninja -DCMAKE_CXX_COMPILER=clang++
cmake --build backend/build
./backend/build/anteiku
```

The server applies its migrations when it starts and listens on `127.0.0.1:4000`.

```sh
cd frontend
npm install
npm run dev
```

The panel opens on `http://localhost:3000`. The browser only talks to the panel, `/api` goes on to the server. Start the panel with `npm run dev` or `npm start`, they tell the server the real address of every visitor.

## First start

Until the setup is done, the site answers only the machine it runs on. Open `http://localhost:3000` there:

- **Main** starts a new network. It asks for the admin account and the region, and shows the address of the admin side at the end. Keep it.
- **Game node** joins a network with its key, see [Running on many servers](cluster).

## The docs site

Takatsuki, this site, is a separate Next.js app:

```sh
cd Takatsuki
cp .env.example .env
npm install
npm run dev
```

It opens on port 3001 and reads its pages from the server.

## Behind a proxy

Behind nginx or another proxy on the same machine, set `ANTEIKU_TRUST_PROXY=true` for the panel and Takatsuki, then the address the proxy adds to `X-Forwarded-For` counts. Set `ANTEIKU_SECURE_COOKIES=true` behind HTTPS.
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('configuration', 'Configuration', 'Self hosting', 620, $doc$# Configuration

The server reads `backend/.env`, real variables of the process win over the file.

## Server

| Variable | Default | Meaning |
| --- | --- | --- |
| `DATABASE_URL` | | PostgreSQL, like `postgresql://postgres@localhost:5432/anteiku` |
| `ANTEIKU_ADDRESS` | `127.0.0.1` | Where the server listens |
| `ANTEIKU_PORT` | `4000` | Its port |
| `ANTEIKU_PUBLIC_URL` | `http://localhost:3000` | The address of the panel |
| `ANTEIKU_SECURE_COOKIES` | `false` | Must be `true` behind HTTPS |
| `ANTEIKU_LOGIN` | `true` | `false` closes signing in and signing up to the panel |

## Game clients over TCP and UDP

| Variable | Default | Meaning |
| --- | --- | --- |
| `ANTEIKU_TLS_CERT`, `ANTEIKU_TLS_KEY` | | The certificate of the TLS port, the port stays closed without one |
| `ANTEIKU_TLS_PORT` | `4443` | HTTPS for game clients, it hands out the keys of TCP and UDP |
| `ANTEIKU_LINK_ADDRESS` | `127.0.0.1` | Where TCP and UDP listen |
| `ANTEIKU_TCP_PORT` | `4001` | |
| `ANTEIKU_UDP_PORT` | `4002` | |
| `ANTEIKU_INSECURE_LINK` | `false` | Hands out keys without TLS, only on your own machine |

## Files and cache

| Variable | Default | Meaning |
| --- | --- | --- |
| `ANTEIKU_STORAGE_PATH` | `backend/storage` | Where files are kept |
| `ANTEIKU_CACHE_PATH` | `backend/cache` | The cache on disk, emptied at every start |
| `ANTEIKU_CACHE_MEMORY` | `256` | Megabytes of memory that the caches of every game share |

## Network

| Variable | Default | Meaning |
| --- | --- | --- |
| `ANTEIKU_NETWORK_KEY` | | Joins a network at start as a game node |
| `ANTEIKU_NETWORK_SEEDS` | | Members to join through, split by commas |
| `ANTEIKU_NODE_NAME` | | How the others reach this server, a domain or a whole address |
| `ANTEIKU_REGION` | | Where this server is, like `Europe` |
| `ANTEIKU_GOSSIP_PORT` | `4004` | UDP port of the health checks between members, open it between the machines |
| `ANTEIKU_INSECURE_NETWORK` | `false` | Lets members talk over plain HTTP, only on your own machine |

## ScyllaDB

Usage and logs of a network live in ScyllaDB, one server can go without it.

| Variable | Default | Meaning |
| --- | --- | --- |
| `ANTEIKU_SCYLLA_HOSTS` | | Hosts split by commas, empty keeps usage and logs on this server |
| `ANTEIKU_SCYLLA_PORT` | `9042` | |
| `ANTEIKU_SCYLLA_KEYSPACE` | `anteiku` | |
| `ANTEIKU_SCYLLA_REPLICATION` | `1` | Copies of every row |
| `ANTEIKU_SCYLLA_DATACENTER` | | The local data center of the driver |

## Google sign in for the panel

`GOOGLE_CLIENT_ID` and `GOOGLE_CLIENT_SECRET` turn on signing in to the panel with Google. The redirect address is `ANTEIKU_PUBLIC_URL` with `/api/auth/google/callback`.

## The panel and Takatsuki

| Variable | Meaning |
| --- | --- |
| `ANTEIKU_BACKEND_URL` | Where the server is, `http://127.0.0.1:4000` by default |
| `ANTEIKU_TRUST_PROXY` | `true` behind a proxy on the same machine |
| `NEXT_PUBLIC_TAKATSUKI_URL` | The address of Takatsuki for the links of the admin side |
| `ANTEIKU_SITE_URL` | For Takatsuki, the address of the site it links back to |
$doc$, true) ON CONFLICT (slug) DO NOTHING;

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('examples', 'Examples', 'Examples', 710, $doc$# Examples

Two games come with the Web SDK, in `SDKs/web/examples`. Neither needs a build tool.

## Ember Mine

A small game that uses every module: sign in, guests, saves with versions, a shared lobby, a plugin with a shop, files and links. Its README lists what to add to a game first.

```sh
cd SDKs/web
npm install
npm run example
```

It opens on port 5173.

## Driftwood Isles

A small online open world in Three.js: everyone near you shares the same isles, walks around, picks up shells and crystals and talks. It runs on a [room](rooms) template, the room checks every pick and keeps the bag of a player in Player Data.

```sh
cd SDKs/web
npm run isles
```

It opens on port 5174. Its README says how to set up the game: the guest method, three Server keys, the `isles` template with players allowed to open rooms, and the regions of the game.
$doc$, true) ON CONFLICT (slug) DO NOTHING;

