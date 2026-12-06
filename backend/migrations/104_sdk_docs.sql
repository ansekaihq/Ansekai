-- The SDKs get an area of their own: an overview, the Godot SDK and the Unity SDK next to the Web and native ones
-- The Unity page stays hidden until the package is released, the page of the SDKs and the others say nothing of it until then
UPDATE docs SET section = 'SDKs' WHERE section = 'SDK';
UPDATE docs SET position = 430 WHERE slug = 'errors';

INSERT INTO docs (slug, title, section, position, body, published) VALUES ('sdks', 'SDKs', 'SDKs', 400, $doc$# SDKs

An SDK is the way a game talks to Ansekai. Every one of them speaks the same protocol to the same server and has the same modules: accounts, saves, the Realtime Database, files, the cache, plugins and rooms. They differ in the language they are written for and in the connections their platform can open.

| SDK | Language | Runs on | Connections | Install |
| --- | --- | --- | --- | --- |
| [Web](web-sdk) | TypeScript and JavaScript | Browsers and Node | HTTP, WebSocket and WebTransport in a browser; Node adds TCP and UDP | `npm install @ansekai/web` |
| [Godot](godot-sdk) | GDScript and C# | Godot 4.5 and newer on Windows, macOS, Linux, Android and iOS | Every connection | The addon from the releases of Ansekai-Godot |
| [Native](native-sdk) | C and C++ | Windows, macOS, Linux, Android and iOS | Every connection | One header and a library per platform |

## Which one

- A game that runs in a browser: the Web SDK.
- A game made in Godot: the Godot SDK, it wraps the native SDK so nothing else has to be installed.
- Unreal, or an engine of your own: the native SDK, it is one C header that anything can call.
- A server of your own that calls Ansekai, a bot or a tool: the Web SDK in Node.

## What they have in common

- **The game key.** The **SDK** page of the game shows it. It names the game and is not a secret, the rules of each module decide what a client may do with it.
- **The same codes.** A call that fails ends with a code like `not_signed_in` or `version_conflict`, the same in every SDK. See [Errors](errors).
- **The connection follows the module.** A client starts on HTTP and moves by itself to the connection a module asks for, if its platform can open it.
- **The session stays on the device.** A player signs in once, the SDK keeps the session and sends its token with every call.

## The switches of the SDK page

Each SDK has a switch on the **SDK** page of a game. An SDK that names itself in its calls, like Godot, is refused with `sdk_off` while its switch is off.

This is not a wall. The name is something the client says about itself, and the game key is what lets a client in, so a client that says nothing else gets through. Use the switches to keep a build you did not ship from answering by mistake, and the rules of each module and the game key for what must stay closed.

The **Web SDK** switch is a different kind of switch: it keeps HTTP open in every module, because the Web SDK starts there. Turn it off and a module set to **Only this connection** refuses HTTP too.
$doc$, true);
INSERT INTO docs (slug, title, section, position, body, published) VALUES ('godot-sdk', 'Godot SDK', 'SDKs', 412, $doc$# Godot SDK

A GDExtension for Godot 4.5 and newer. The native SDK is built into it, so a game ships one library for each platform and needs nothing else. Every call returns a request to `await`, rooms and the Realtime Database talk in signals, and a `Vector3` goes to the server and comes back as one.

```gdscript
@onready var ansekai: AnsekaiClient = $Ansekai

func _ready():
	ansekai.url = "https://ansekai.dev"
	ansekai.game_key = "key from the SDK page of the panel"

	var result = await ansekai.guest().done

	if not result.ok:
		print(result.error)   # like "method_disabled" or "network_error"
		return

	await ansekai.request("data.set", {"key": "spot", "value": Vector3(1, 2, 3)}).done
	var spot = (await ansekai.request("data.get", {"key": "spot"}).done).body.entry.value   # a Vector3
```

Turn on **Godot** on the SDK page of the game, it is on for every game until its owner turns it off.

## Install

Search for Ansekai in the **AssetLib** tab of the Godot editor and install it, or download `ansekai-godot-<version>.zip` from the [releases](https://github.com/ansekaihq/Ansekai-Godot/releases) and copy its `addons/ansekai` into your project. Turn the plugin on in **Project > Project Settings > Plugins** if Godot asks.

It has the libraries of Windows, macOS, Linux (x86_64 and arm64), Android and iOS. A web export can't load it yet: a game that runs in the browser uses the [Web SDK](web-sdk).

On macOS a downloaded library may be held back as unsigned the first time, run `xattr -dr com.apple.quarantine addons/ansekai` in the project once.

## The node

Add an **AnsekaiClient** node to a scene, or to a scene that is an autoload so every scene reaches it. Its settings are `url`, `game_key`, `storage_path`, `timeout_ms`, `threads` (calls that can wait on the network at once, 3), `ca_pem` and `insecure_tls`, they count until the first call makes the client. `AnsekaiClient.version()` is the version of the native SDK inside.

The node runs the callbacks of the SDK in its `_process`, so every signal and every `await` comes on the main thread and a scene can be touched from them. The session stays in `user://ansekai.json` and comes back on the next run.

## Calls

A result is a Dictionary: `ok`, `error` (empty when it worked), `status`, `retry_after` and `body`, the answer of the server as the docs of each module show it, like `{"entry": {"key", "value", ...}}` for `data.get`. Whole numbers come back as ints, a `{"$v": [x, y, z]}` of the server as a `Vector3`.

| Method | Does |
| --- | --- |
| `guest()`, `login(email, password)`, `register(email, password)`, `upgrade(email, password)`, `logout()`, `me()` | Auth, the signal `session_changed(reason, player, error)` tells every change, like a session the server ended |
| `player()` | The signed in player without asking the server, `null` when nobody is |
| `request(method, params)` | Any method of a module: `data.get`, `realtime.set`, `plugins.call`, `cache.increment`, `storage.list` and every other one |
| `subscribe(path)` | An `AnsekaiSubscription`, its signal `changed(path, value, deleted, revision)` gives what is there and every change, `stop()` ends it |
| `find_match(template, region = "")` | Waits in line, the body is the room matching opened, join it by its `id` |
| `join(room_id, binary = true)` | An `AnsekaiRoom` |
| `listen_assigned()` | The signal `assigned(room)` when code of the game sends this player to a room |
| `upload(bytes, options)`, `upload_file(path, options)` | A file of the player, options are `name`, `access`, `folder`, `contentType`, or `id` to replace one |
| `download(file_id, offset = 0, length = 0)`, `download_file(file_id, path)` | The bytes as a `PackedByteArray`, or straight to a path like `user://save.bin`. A broken download to a path goes on where it stopped |
| `transfer_progress(request)` | `running`, `done` and `total` of an upload or a download |
| `cancel(request)` | Stops a call, it ends with `aborted` |

## Rooms

```gdscript
var matched = await ansekai.find_match("duel").done
var room := ansekai.join(matched.body.id)

room.joined.connect(func(info, players): print("in the room"))
room.state_changed.connect(func(change): print(change.set))
room.message.connect(func(data): print(data))
room.closed.connect(func(reason, result): print(reason))

func _physics_process(delta):
	room.input({"kind": "move", "at": position})
```

| Member | Does |
| --- | --- |
| `send(message)` | A message the code of the room hears in `ansekai.on("message")`, `await` its `done` to know it was taken |
| `input(message)` | The same without waiting, for every frame |
| `state()` | Everything the code wrote with `ansekai.room.state` |
| `time()`, `render_time(delay = 0.1)`, `ping()` | The clock of the room, the moment others are drawn at, the round trip in seconds |
| `protocol()` | `websocket`, `webtransport`, `tcp` or `udp` |
| `leave()` | Leaves the room |
| Signals | `joined`, `message`, `state_changed`, `closed`, `kicked`, `lost`, `failed` |

Others move smoothly on a timeline drawn at the render time of the room, and a shot sent with that time is checked by the room against the same moment:

```gdscript
var enemy := AnsekaiTimeline.create(4)   # x, y, z and a turn

func on_state(change):
	var them = change.set.get("players/" + enemy_id)
	if them:
		enemy.push(change.time, [them.at.x, them.at.y, them.at.z, them.yaw])

func _process(delta):
	var now := enemy.sample(room.render_time(), 1 << 3)   # the fourth number is an angle
	if not now.is_empty():
		enemy_node.position = Vector3(now[0], now[1], now[2])
		enemy_node.rotation.y = now[3]
```

See [Lag compensation](lag-compensation) for what the room does with the time of a shot.

## The demo

The repository has a small game for many players called Cube Party: every player is a cube in one arena, the room drops glowing gems and the first cube on one gets the point. Its `main.gd` shows signing in as a guest, finding an arena with `rooms.list` or opening one with `rooms.create`, the state of the room on timelines and moves with `input` twenty times a second. Its room template is in `cubes.luau` and `cubes.kumi.json`, paste the Luau into a template called `cubes` in **Rooms** and publish it.

Errors are the [same codes](errors) as everywhere, in `result.error`.
$doc$, true);
INSERT INTO docs (slug, title, section, position, body, published) VALUES ('unity-sdk', 'Unity SDK', 'SDKs', 414, $doc$# Unity SDK

A package for Unity 2021.3 and newer. It wraps the native SDK, so a game talks to the server over the fastest connection its platform has, and a WebGL build runs the Web SDK behind a bridge. The C# you write is the same on both. Turn on **Unity** on the SDK page of the game, and **Unity WebGL** if it ships a WebGL build.

```csharp
using ansekai;
using UnityEngine;

public class Game : MonoBehaviour
{
    [SerializeField] AnsekaiBehaviour ansekai_;

    void Start()
    {
        var client = ansekai_.client;

        client.auth.guest(signed_in =>
        {
            if (!signed_in.ok)
            {
                Debug.Log(signed_in.error);   // like "method_disabled" or "network_error"
                return;
            }

            client.data.set("level", JsonValue.of(3), saved => Debug.Log("version " + saved.value.version));
        });
    }
}
```

## WebGL: what to know

A browser can't load a native library, so a WebGL build runs the [Web SDK](web-sdk) inside the page. The calls are the same, these are the differences.

| Difference | What it means |
| --- | --- |
| **Its own switch** | A WebGL build names itself `unity-webgl` in every HTTP call and has its own switch on the SDK page. Turning **Unity** off does not stop it, and turning **Unity WebGL** off does not stop the other platforms. |
| **Not a wall** | The name goes in a header of HTTP calls only, a WebSocket carries none. Like every switch it keeps a build that was not shipped from answering, the game key and the rules of the modules are what keep clients out. |
| **No disk** | `upload_file` and `download_file` end with `unsupported_on_webgl`. Upload and download bytes instead: `upload(bytes, ...)`, `download(id, ...)`. |
| **Progress of downloads** | A download is read in pieces of a megabyte and `storage.progress` counts the pieces. An upload is one request in a browser: its total is known and its count stays 0 until it ends. |
| **Connections** | Rooms and modules use what a browser has: HTTP, a WebSocket, and WebTransport where the browser has it. Never TCP and UDP. |
| **The session** | It stays in `localStorage` of the page, `storage_path` is ignored. |
| **HTTP stays open** | A WebGL build starts every client on HTTP like the Web SDK, so turning **Unity WebGL** on keeps HTTP open in every module. |
| **Size** | The bridge adds about 56 KB to the build, the Web SDK is inside it. |

Everything else, including rooms with vectors and timelines, works the same.

## Install

In **Window > Package Manager** press **+**, choose **Add package from git URL** and enter

```
https://github.com/ansekaihq/Ansekai-Unity.git#upm/v1.0.0
```

The tag has the native libraries of every platform inside: Windows x86_64, macOS (Intel and Apple silicon), Linux x86_64, Android arm64 and iOS arm64, and the bridge for WebGL. Unity picks the right one for the platform you build. iOS links its library into the app, so nothing is loaded there. The `main` branch has no libraries, install a tag.

## The component

Put **AnsekaiBehaviour** on an object, or on one that stays between scenes, and fill in the `url` and the game key from the SDK page. It makes the client on first use and calls `poll` every frame in `Update`, so every callback comes on the main thread and a scene can be touched from it. The session stays in `ansekai.json` under `Application.persistentDataPath`.

Without the component, make a client yourself and call `client.poll()` once a frame:

```csharp
var client = new AnsekaiClient(new AnsekaiOptions { url = "https://ansekai.dev", game_key = "..." });

void Update() { client.poll(); }
void OnDestroy() { client.Dispose(); }
```

`AnsekaiOptions` has `url`, `game_key`, `storage_path`, `timeout_ms`, `threads`, `ca_pem` and `insecure_tls` (only for a server on your own machine).

## Calls

Calls never block. Each one returns the id of the call, the work happens on threads of the SDK, and the callback runs in `poll`. A call that can't start returns 0 and its callback runs with `cannot_start` in the next poll.

### Await

Every call that takes a callback has a twin that returns a `Task`, named with `_async`:

```csharp
async void Start()
{
    var client = ansekai_.client;
    var guest = await client.auth.guest_async();

    if (!guest.ok)
    {
        Debug.Log(guest.error);
        return;
    }

    var saved = await client.data.set_async("level", JsonValue.of(3));
    Debug.Log("version " + saved.value.version);
}
```

The Task completes in `poll`, on the main thread, so what comes after an `await` can touch a scene. A failed call is a result, not an exception: read `ok` and `error`. Pass a `CancellationToken` to stop a call while it runs, its result says `aborted`, and a token that is cancelled before the call throws `OperationCanceledException`. Never block on a Task with `Wait` or `Result` on the main thread: `poll` has to run for it to complete.

Every module call ends with a `Reply<T>`:

| Member | What it is |
| --- | --- |
| `ok`, `error` | Whether it worked, and the code if it did not, like `version_conflict` |
| `value` | What the answer holds, read into its own type |
| `not_found` | The key, the path or the file that was asked for isn't there |
| `result` | The raw result: `status`, `retry_after`, `body` as JSON, `protocol` |

Values are `JsonValue`, a small JSON type: `JsonValue.parse(text)`, `JsonValue.of(3)`, `JsonValue.make_object().set("a", 1)`, `value["a"][0].as_string()`. A path that isn't there gives a null value and never throws.

### Auth

```csharp
client.auth.register(email, password, done);   // login, guest, upgrade, logout and me work the same
client.auth.on_session += change => { if (change.reason == SessionReason.SessionEnded) show_login(); };
var player = client.auth.player;               // without asking the server, null when nobody is
```

`done` gets an `AuthResult` with `ok`, `error` and `player` (`id`, `email`, `is_guest`). A guest that calls `upgrade` keeps its id and everything it saved. `on_session` tells every change: `SignedIn`, `SignedOut`, `SessionEnded` (the server ended it, `change.error` says why) and `Upgraded`.

### Data, Cache and Plugins

```csharp
client.data.set("hero", hero_json, done, version: 2);   // refused with version_conflict if the key changed
client.data.get("hero", done);                           // not_found when it isn't there
client.data.increment("coins", 5, done);

client.cache.set("lobby", JsonValue.of("open"), done, new CacheOptions { tier = "memory", ttl = 60 });
client.cache.set_if_absent("lock", JsonValue.of(1), done);   // key_exists when someone was first

client.plugins.call("buySword", JsonValue.make_object().set("id", 7), done);   // value is what the plugin returned
```

### Realtime Database

```csharp
ulong id = client.realtime.subscribe("config/version", change => Debug.Log(change.value));
client.realtime.set("rooms/1", JsonValue.of(true), done);
client.realtime.unsubscribe(id);
```

A subscription hears what is there and every change after it. The client connects again by itself and catches up on what it missed.

### Files

```csharp
client.storage.upload(bytes, new UploadOptions { name = "save.bin", folder = "saves" }, done);   // done: Reply<StoredFile>
client.storage.download(file_id, done);                          // done: Reply<byte[]>, offset and length read a part
client.storage.upload_file(path, null, done);                    // a file of the disk, a piece at a time
client.storage.download_file(file_id, path, done);               // to a path, a broken one goes on where it stopped

var progress = client.storage.progress(request);                 // running, done, total, fraction
client.storage.cancel(request);                                  // the callback runs with "aborted"
```

`replace(id, bytes, ...)` puts new bytes under the same id. `list`, `info`, `update`, `move`, `delete` and `url` work on the files of the player.

### Rooms

```csharp
client.rooms.match("duel", matched =>
{
    var room = client.rooms.join(matched.value.id, change =>
    {
        if (change.type == RoomEventType.State) { /* room.state has it already */ }
        if (change.type == RoomEventType.Message) { Debug.Log(change.data); }
    });

    room.send(JsonValue.make_object().set("hit", 10).set("at", JsonValue.of(new Vec3(4, 5, 6))), sent => { });
    room.input(JsonValue.make_object().set("move", 1));   // every frame, waits for nothing
});
```

A vector is `JsonValue.of(new Vec3(x, y, z))` and goes to the server as a vector, the code of the room sees one. `Vec3` turns into a `Vector3` with `to_unity()` and back with `to_vec3()`. `try_vec3` reads one out of the state or a message.

| Member of `Room` | Does |
| --- | --- |
| `send(message, done)`, `input(message)` | A message with an answer, and one without |
| `state` | Everything the code wrote with `ansekai.room.state` |
| `time`, `render_time(delay)`, `ping` | The clock of the room, the moment others are drawn at, the round trip in seconds |
| `protocol` | `websocket`, `webtransport`, `tcp` or `udp` |
| `leave()` | Leaves the room |
| `on_event` | Joined, Message, State, Closed, Kicked, Lost and Failed |

`rooms.on_assigned(listener)` hears when code of the game sends the player to a room, `rooms.create`, `list`, `current` and `regions` find and open rooms, and `rooms.cancel_match()` leaves the line.

Others move smoothly on a `Timeline`, drawn at the render time of the room:

```csharp
var enemy = new Timeline(4);                                  // x, y, z and a turn
enemy.push(change.data["time"].as_number(), new[] { x, y, z, yaw });   // from every state change
var now = new double[4];
if (enemy.sample(room.render_time(), now, angles: 1u << 3)) { /* the fourth number is an angle */ }
```

See [Lag compensation](lag-compensation) for what the room does with the time of a shot.

## Errors

The codes are the [same as everywhere](errors). The SDK makes a few of its own, with status 0: `network_error`, `timeout`, `cannot_start`, `aborted`, and in a WebGL build `unsupported_on_webgl`.

## Sample

**Cube Party** is a small game for many players: every player is a cube in one arena, the room drops glowing gems and the first cube on one gets the point. In **Package Manager** open Ansekai, expand **Samples** and import it. It makes everything at runtime, put `CubeParty.cs` on an empty object, fill in the game key and press play. Its README has the room template to create in the panel.
$doc$, false);

UPDATE docs SET body = replace(replace(body,
    '- [Web SDK](web-sdk) lists every call of the SDK.',
    '- [SDKs](sdks) tells which SDK a game uses.
- [Web SDK](web-sdk) lists every call of the SDK.'),
    '- [Native SDK](native-sdk) is the SDK for C, C++ and engines.',
    '- [Godot SDK](godot-sdk) is the plugin for Godot 4.5 and newer.
- [Native SDK](native-sdk) is the SDK for C, C++ and engines.')
WHERE slug = 'introduction';

UPDATE docs SET body = replace(body,
    'npm install @ansekai/web
```
',
    'npm install @ansekai/web
```

A game made in Godot or in C++ installs the SDK of its engine instead, see [SDKs](sdks).
')
WHERE slug = 'getting-started';

UPDATE docs SET body = replace(body,
    'Unity through P/Invoke, Unreal as a plugin, Godot as a GDExtension, or an engine of your own.',
    'Unreal as a plugin, or an engine of your own. Godot has an SDK of its own on top of it, [Godot](godot-sdk).')
WHERE slug = 'native-sdk';

UPDATE docs SET body = replace(body,
    '| `timeout`, `network_error` | The server didn''t answer, the SDK tells these apart |',
    '| `timeout`, `network_error` | The server didn''t answer, the SDK tells these apart |
| `sdk_off` | The owner of the game turned this SDK off on the SDK page |') || $doc$

## In the other SDKs

The Godot, Unity and native SDKs don't throw. A call ends with a result whose `error` is the same code, empty or null when it worked, and whose `status` and `retry_after` mean what they mean here. The SDK makes a few codes of its own with status 0: `network_error`, `timeout`, `aborted` for a call that was cancelled, `cannot_start` for one that could not leave (its parameters were not a JSON object), and `unsupported_on_webgl` for a file call that a WebGL build of Unity can't do.

A call refused with `sdk_off` comes from an SDK that the owner of the game turned off on the SDK page, see [SDKs](sdks).$doc$
WHERE slug = 'errors';
