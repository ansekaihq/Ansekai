# Ansekai for Godot

A GDExtension for Godot 4.5 and newer. The native SDK is built into it, so a game ships one library for each platform and needs nothing else. Every call returns an `AnsekaiRequest` to `await`, rooms and the Realtime Database talk in signals, and a `Vector3` goes to the server and comes back as one.

```gdscript
@onready var ansekai: AnsekaiClient = $Ansekai

func _ready():
	ansekai.url = "https://play.example.com"
	ansekai.game_key = "key from the SDK page of the panel"

	var result = await ansekai.guest().done

	if not result.ok:
		print(result.error)   # like "method_disabled" or "network_error"
		return

	await ansekai.request("data.set", {"key": "spot", "value": Vector3(1, 2, 3)}).done
	var spot = (await ansekai.request("data.get", {"key": "spot"}).done).body.entry.value   # a Vector3
```

Add an **AnsekaiClient** node to a scene, or to a scene that is an autoload so every scene reaches it. Its settings are `url`, `game_key`, `storage_path`, `timeout_ms`, `threads` (calls that can wait on the network at once, 3), `ca_pem` and `insecure_tls`, they count until the first call makes the client. `AnsekaiClient.version()` is the version of the native SDK inside. It runs the callbacks of the SDK in its `_process`, so every signal and every `await` comes on the main thread. The session stays in `user://ansekai.json` and comes back on the next run.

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

## The demo: Cube Party

`demo` is a small game for many players: every player is a cube in one arena, the room drops glowing gems and the first cube on one gets the point. Others move smoothly on a timeline, names float over the cubes, a board shows who leads.

| File | What it shows |
| --- | --- |
| `main.gd` | Signing in as a guest, finding an arena with room with `rooms.list` or opening one with `rooms.create`, `join`, the state of the room on timelines, moves with `input` twenty times a second, picks as messages |
| `cubes.kumi.json`, `cubes.luau` | The room template drawn in Kumi: moves checked against the speed of a cube, gems the room places, the first cube on a gem gets it, and the gems of a player in Player Data |

1. In the panel, turn on **Guest** in **Auth** of the game.
2. In **Rooms**, create a template called `cubes`, paste `cubes.luau` and switch the editor to **Kumi**, it draws the graph. Set the tick rate to 16, turn on **Players can open rooms** and **Close when it stays empty**, then publish it.
3. Optionally add `gems` as a **Server** key in **Player Data**, so only the room counts gems.
4. Build the plugin, open `demo` in Godot, select the Main node and put the game key of your game in it, then run. Open it twice, or on two machines, and both cubes are in the same arena.

WASD moves, Space jumps, a click turns the mouse into the camera and Esc frees it.

Two windows on one machine share `user://`, so they would be the same guest. A window started with `--profile=2` keeps its session in a file of its own and is another player. In Godot, **Debug → Customize Run Instances**: turn on **Enable Multiple Instances**, set 2, and give the second one the launch arguments `-- --profile=2`.

## Build

The plugin is built with CMake, godot-cpp and the native SDK come by themselves. On a Mac with Xcode:

```sh
brew install cmake ninja
./build-macos.sh
```

That puts `libansekai.macos.template_debug.universal.dylib` and the release one in `demo/addons/ansekai/bin`. On Linux:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

A game copies `demo/addons/ansekai` into its own project. The library exports only the entry Godot calls, the Mbed TLS inside never meets the one of Godot.

`demo/test/e2e.gd` runs the plugin against a real server without a screen, the end to end tests of the backend run it when `ANSEKAI_E2E_GODOT` names a Godot.
