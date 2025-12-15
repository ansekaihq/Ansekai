# The client protocol

What every SDK speaks to an Anteiku server. The Web SDK and the native SDK follow this page, a change to the protocol changes this page first.

Version 1. This page covers HTTP, the connection every SDK starts on, the WebSocket and rooms over it. WebTransport and the TCP and UDP Self packets are written down here as the native SDK reaches them, until then the Web SDK is their reference (`SDKs/web/src/link.ts` and `webtransport.ts`).

## A call

A call is a method of a module, like `data.set`, with a JSON object of parameters. Over HTTP every method has a path:

| Method | Verb | Path |
| --- | --- | --- |
| `auth.register` | POST | `/api/players/register` |
| `auth.login` | POST | `/api/players/login` |
| `auth.guest` | POST | `/api/players/guest` |
| `auth.upgrade` | POST | `/api/players/upgrade` |
| `auth.logout` | POST | `/api/players/logout` |
| `auth.me` | GET | `/api/players/me` |
| `data.get`, `data.list`, `data.set`, `data.delete`, `data.increment` | POST | `/api/data/<action>` |
| `realtime.get`, `realtime.list`, `realtime.set`, `realtime.delete`, `realtime.sync` | POST | `/api/realtime/<action>` |
| `plugins.call` | POST | `/api/plugins/call` |
| `storage.info`, `storage.list`, `storage.url`, `storage.update`, `storage.delete` | POST | `/api/storage/<action>` |
| `cache.get`, `cache.set`, `cache.delete`, `cache.increment` | POST | `/api/cache/<action>` |
| `rooms.current`, `rooms.match`, `rooms.cancel`, `rooms.create`, `rooms.list`, `rooms.regions`, `rooms.join` | POST | `/api/rooms/<action>` |

A POST carries the parameters as its body with `Content-Type: application/json`, an empty object when there are none. A GET has no body.

Every request carries:

| Header | Value |
| --- | --- |
| `X-Anteiku-Key` | The game key from the SDK page of the panel. It names the game, it is not a secret |
| `Authorization` | `Bearer <token>` once a player is signed in |

## The answer

A status below 400 is a success and its body is the answer, JSON. A status of 400 or more has a body like:

```json
{ "error": "rate_limited", "retryAfter": 3 }
```

`error` is a code the game can act on, like `not_signed_in`, `token_expired`, `key_not_found`, `email_taken`, `sdk_disabled` or `rate_limited`. `retryAfter` comes with `rate_limited`, in seconds. A body without `error` is `server_error`.

Errors that never reached the server are made by the SDK, with status 0: `network_error`, `timeout`, `certificate_error`, `tls_error` and `unknown_method`.

Two headers can come with any answer:

| Header | Meaning |
| --- | --- |
| `X-Anteiku-Protocol` | The connection the module wants: `http`, `websocket`, `webtransport`, `tcp` or `udp`. The next calls of that module move there when the SDK can reach it, a call that can't move still works where it is |
| `X-Anteiku-Lane` | The call has a road of its own, like a plugin with its own settings. Its next calls take that road and its protocol |

## The session

`register`, `login` and `guest` answer `{ "token", "player", "expiresAt" }`. `player` is `{ "id", "email", "guest" }`, `email` is null for a guest, `expiresAt` is null for a session that never ends. The SDK keeps the session on the device and sends the token with every call.

`upgrade` answers `{ "player" }`, the guest keeps its id and its token. `me` answers `{ "player" }`.

A call that gets `not_signed_in` or `token_expired` ends the session on the device. `logout` ends it on the device first and tells the server after, so signing out works without a network. `me` with nobody signed in answers `{ "player": null }` without asking the server.

## The home of a game

A network has many servers and every game lives on one of them for life. The SDK is given one address, the one the game shipped with, and finds the home of the game once:

```
GET /api/network/home
X-Anteiku-Key: <game key>

{ "home": "https://n1.example.com" }
```

The SDK remembers the home on the device and sends every call there. An older server without networks doesn't answer this, the calls then stay on the given address.

A server that doesn't hold the game answers `421` with `{ "home": "<address>" }`, the SDK moves there and sends the same call once more. A remembered home that can't be reached may be a stale note: the SDK forgets it, asks the given address again and tries the call once more.

## WebSocket

A module that asks for `websocket` gets its own socket, and the Realtime Database always hears changes on one. The SDK opens it at the home of the game:

```
GET /api/socket?key=<game key>&module=<module or lane>
Upgrade: websocket
Sec-WebSocket-Version: 13
```

The key goes in the address because a browser can't add headers to a WebSocket. `module` is the road the socket carries, like `realtime`, `data` or a lane the server named. A refusal is an ordinary answer, like `401` with `{ "error": "invalid_key" }`. The socket is `wss` when the server is `https`.

Every message is one JSON text. A call:

```json
{ "id": 7, "method": "data.set", "params": { "key": "level", "value": 3 }, "token": "<token>" }
```

`token` is left out when nobody is signed in. Its reply carries the same `id`, with what HTTP would answer inside it:

```json
{ "id": 7, "reply": { "status": 200, "body": { "entry": { } }, "protocol": "http", "lane": "plugin:<id of the plugin>" } }
```

`protocol` and `lane` mean what their headers mean over HTTP. The server runs the messages of one socket one at a time, in order, so a client can send several calls without waiting.

A message with `event` is a change the server sends by itself:

```json
{ "event": "realtime", "path": "rooms/1", "value": { "open": true }, "deleted": false, "revision": 42 }
```

Client frames are masked as the WebSocket standard wants, the server answers a ping with a pong.

### Hearing the Realtime Database

Three methods only exist on a connection that stays open:

| Method | Params | Answer |
| --- | --- | --- |
| `realtime.subscribe` | `{ path }` | The first page of what is there, `{ entries, next, revision }`, and from then on every change at and under the path |
| `realtime.unsubscribe` | `{ path }` | `{}` |
| `realtime.ping` | `{}` | `{ revision }`, the newest change the client may hear |

An entry is `{ path, value, version, updatedAt, access }`. `next` is where `realtime.list` with `{ path, after: next }` continues, null on the last page. The empty path hears the whole game.

A change can come twice, the SDK drops one whose `revision` isn't newer than the last it saw for that path. A pushed change can also be lost, so the SDK pings every 20 seconds: when the revision isn't the one it knows it calls `realtime.sync` with `{ since }` and gets `{ revision, reset, changes }`. `reset` means too much was missed, the SDK subscribes to every path again. After a sign in or a sign out it does the same, what a client may hear depends on who it is. A socket that breaks is opened again after a second, then waits twice as long each time up to 30 seconds, with a random part so a server that comes back isn't hit by every client at once.

## Rooms

A room runs Luau on a server for a match, a lobby or a world. Its calls need a signed in player and always go over HTTP, the room itself is reached on a socket of its own.

| Call | Body | Answer |
| --- | --- | --- |
| `rooms.match` | `{ template, region? }` | `{ waiting, region }`, the player waits in line in that region |
| `rooms.current` | `{}` | `{ room, waiting }`, the newest open room code, matching or the player itself sent the player to, null when none |
| `rooms.cancel` | `{}` | `{ waiting, was }`, the player leaves the line, `was` says if it was in one |
| `rooms.create` | `{ template, region?, data? }` | `{ room }`, only for a template that lets players open rooms |
| `rooms.list` | `{ template?, region? }` | `{ rooms }` |
| `rooms.regions` | `{}` | `{ regions: [{ name, probe }], default }`, a probe is a server to ping, empty is the home of the game, null can't be pinged |
| `rooms.join` | `{ room }` | `{ ticket, url, room, webtransport }` |

A room is `{ id, template, region, tickRate, players, maxPlayers, closesIn, url, connection }`. Waiting in line is asking `rooms.current` every second until a new room comes, a line that forgot the player (`waiting` false) takes `rooms.match` again. Without a region the SDK pings the probes of `rooms.regions` and picks the fastest, `GET /api/network/ping` once to open the connection and the best of three after.

### The socket of a room

`rooms.join` gives a ticket that is good for a short while. The socket opens with it, at `url` when the room runs on another server and at the home of the game when `url` is empty:

```
GET /api/socket?ticket=<ticket>
```

The first message is `hello`, the room then hears join and answers `{ room, players }`. A room speaks JSON in text frames or its binary format in binary frames, the client picks one by the frames it sends.

In JSON a call is `{ id, type, data }` and its reply is `{ id, reply: { status, body } }`, events are texts with an `event`:

| Event | Fields |
| --- | --- |
| `room.message` | `data`, what the code sent with send or broadcast |
| `room.state` | `set`, `removed`, `full`, `time`: what anteiku.room.state changed, a full one replaces everything |
| `room.ping` | `time`, `rtt`: the clock of the room in seconds since 1970 and the last round trip, null at first |
| `room.closed` | `reason`, `result` |
| `room.kicked` | |

The types a client sends are `hello`, `message` (answers 202 when the room took it), `pong` with `{ time }` of the ping it answers, and `leave`. A client answers every ping at once, the room measures the round trip by it. The clock of the room is `time + rtt / 2` at the moment the ping came, the SDK moves its estimate a fifth of the way with every ping so one late packet doesn't make it jump.

### The binary format

A binary frame is one packet, its first byte says what it is:

| Byte | Packet | Then |
| --- | --- | --- |
| `0x81` | call | varint id, text type, value data |
| `0x82` | input | value: a message nobody waits for, for every frame |
| `0x83` | ack | varint seq, only where state may get lost |
| `0x84` | pong | f64 time |
| `0x91` | reply | varint id, varint status, value body |
| `0x92` | event | text name, value data |
| `0x93` | state | varint seq, byte full, f64 time, the new names, the set values, the removed names |
| `0x94` | ping | f64 time, f64 rtt (NaN when unknown) |

A value starts with a tag: 0 nil, 1 false, 2 true, 3 int, 4 float, 5 text, 6 list, 7 map, 8 vector. An int is a zigzag varint (`n * 2` for zero and up, `-n * 2 - 1` below), a float is an f64, a text and a list start with their length as a varint, a map with its count and then text keys with their values, a vector is three f32. Numbers are little endian. Nothing goes deeper than 32 levels. JSON has no vector, the SDKs write one as `{ "$v": [x, y, z] }`.

A state packet names a key once: its new names are a count and then `varint id, text name`, its set values a count and then `varint id, value`, its removed names a count of ids. A full state forgets every name before it. A state with a seq that isn't newer than the last one is old and dropped. A message the code sends goes through JSON on the server, a vector inside it arrives as `{ x, y, z }`, only the state keeps vectors.

## TLS

The server address is `https` in production. Keys for TCP and UDP only leave over TLS. A server on the machine of a developer can use `http`, or `https` with a certificate the SDK is told to trust.
