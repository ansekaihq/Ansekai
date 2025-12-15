# The client protocol

What every SDK speaks to an Anteiku server. The Web SDK and the native SDK follow this page, a change to the protocol changes this page first.

Version 1. This page covers HTTP, the connection every SDK starts on, and the WebSocket. WebTransport, the TCP and UDP Self packets and the binary format of rooms are written down here as the native SDK reaches them, until then the Web SDK is their reference (`SDKs/web/src/websocket.ts`, `link.ts`, `webtransport.ts` and `wire.ts`).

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

## TLS

The server address is `https` in production. Keys for TCP and UDP only leave over TLS. A server on the machine of a developer can use `http`, or `https` with a certificate the SDK is told to trust.
