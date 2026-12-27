# frontend-kumi — part 2: the node catalog (`nodes.ts`)

## What this part is

Ansekai is a backend for games. Game owners write small server programs in Luau (a small, safe scripting language). These programs come in three kinds: a **plugin** (code that runs when a client calls it, a player hook happens, or a timer fires), a **loop** (code that runs on every tick, a tick being one step of a repeating clock), and a **room** (code that runs one live match: players join, send messages, leave). **Kumi** is the visual way to write these: instead of typing Luau you drag boxes (nodes) onto a canvas and wire them together. The editor then turns the graph into Luau.

This part is one file, `Ansekai/frontend/src/lib/kumi/nodes.ts`. It is the **catalog** of every node the editor can offer. It does not draw anything and does not compile anything by itself. For each node type it says: its name, its category, which kinds (plugin, loop, room) may use it, what pins (inputs and outputs) it has, what settings (fields) it has, and a small function that returns the Luau text it turns into. The comment at the top of the file says the catalog holds only what really exists in the sandbox (the restricted place where Luau runs), like the completions of the code editor.

Other files read the catalog: `compile.ts` (graph to Luau), `import.ts` (Luau back to a graph), `layout.ts` (auto-arranging nodes), `compile.test.ts` (tests), and `import.test.ts` and `layout.test.ts` (more tests), the dashboard component `app/dashboard/games/[gameId]/kumi-area.tsx` (the editor UI) and `app/dashboard/games/[gameId]/script-area.tsx` (uses `defaultValues` and `nodeDef`). The types `KumiKind`, `PinType` and `Value` come from `./graph.ts`.

## How it works from start to finish

```
nodes.ts builds small helpers (event, statement, api, pure, binary, library, method, reading, adder)
   |
   v
each helper returns a NodeDef (a plain object with functions inside)
   |
   v
lists: events, flow, variables, values, math, logic, texts, tables, physics, services (with Send mail), room
   |
   v
nodeDefs = all lists joined (room category forced to kind "room")
nodeDef  = Map from type string to NodeDef
   |
   +--> kumi-area.tsx: shows the palette (filter by kinds, search by title/category/info),
   |                   draws pins from def.inputs(values) / def.outputs(values), shows def.fields
   +--> compile.ts:   uses def.shape to pick how to emit code, calls def.expression / def.call / def.event
   +--> import.ts:    runs every pure/statement def with fake inputs to learn what Luau text it makes,
   |                  then matches real Luau code against those templates
   +--> layout.ts:    uses def.symbol and def.shape for sizing and ordering
```

The four **shapes** decide how a node behaves:

- `event`: the entry point of a program ("On start", "On call"). It opens a Luau function. It has no inputs, and its first output is an exec pin (the "run next" arrow).
- `statement`: a step that does something (calls the API). It has a `run` exec input and a `next` exec output. Its `call` function gives the Luau text. Its first value output holds what the call returns.
- `pure`: a value with no side effect, like Add or Number. It has no exec pins. Its `expression` function gives an expression that is pasted inside other code.
- `flow`: control nodes like Branch and For each. They have no `call` or `expression`; the compiler (`compile.ts`) writes their Luau itself.

A tiny example. "Add" with A wired to `x` and B wired to `5` becomes `(x + 5)`. If B is not wired, the text is `(x + nil)`: a missing input is turned into `nil`.

## Files

### `Ansekai/frontend/src/lib/kumi/nodes.ts` — the catalog of all Kumi nodes

One file, no classes. It exports some types, two helper functions, the `hooks` list, `nodeDefs`, `nodeDef` and `defaultValues`. The rest are private helpers and private lists in source order.

#### `Pin` (type, exported)
One connection point on a node. `id` is the name used in edges, `label` is shown on screen (an empty label means no text), `type` is a `PinType` (`exec`, `any`, `number`, `string`, `boolean`, `table`, `vector`, `world`, `body`, `world2d`, `body2d`). `optional` means: if nothing is wired, the call gets `nil` or leaves the argument out. Used by compile, import and the editor.

#### `Field` (type, exported)
A setting shown on the node itself (not a wire). `id`, `label`, `type` (`text`, `number`, `boolean` or `select`), `options` (only for `select`), `default` (a `Value`: string, number, boolean or null) and `hidden`: a field that another one sets and nobody types, the editor doesn't show it. Example: the "On call" event has a `name` text field with default `myCall`.

#### `Category` (type, exported)
The group name used in the palette: Events, Flow, Variables, Values, Math, Logic, Text, Tables, Physics, Physics 2D, Player Data, Realtime, Files, Cache, Rooms, Mail, This room, Server. Note "Log" is in "Server" and "Random", "Now" are in "Math".

#### `Args` (type, exported)
What a node's code function receives. `in` maps an input pin id to the Luau expression that reaches it (or `undefined` when nothing is wired). `values` holds the field values of the node.

#### `EventCode` (type, exported)
How an event node writes its function. `head(values)` opens the function, `tail(values)` closes it, `outputs` maps an output pin id to the Luau text that reads it inside the function (for example `player` is `ctx.player`), and `key(values)` returns a string; two events with the same key cannot both exist in one graph (so a second "On start" is rejected). The check lives in the compiler, not here.

#### `NodeDef` (type, exported)
The full description of a node type: `type` (unique string id), `title`, `category`, `info` (help text, also searched), `kinds` (which of plugin/loop/room can use it), `shape`, `inputs(values)` and `outputs(values)` (functions, because some nodes change their pins from their fields), optional `fields`, optional `symbol` (a two-input operator drawn as a small node with the symbol between A above and B below), and one of `expression`, `call` or `event` depending on the shape.

#### `all` (constant, private)
`["plugin", "loop", "room"]`. The default `kinds` for most nodes.

#### `hooks` (constant, exported)
`["player.registered", "player.signed_in", "player.verified"]`. The hook names a plugin can listen to. `player.verified` runs once a player proved the email with a code. Used by the "On hook" select field, and also imported by `import.ts` and `kumi-area.tsx`.

#### `exec(id = "next", label = "")` (function, private)
Makes an exec pin. Default id is `next`. Statements use `exec("run")` for the input.

#### `pin(id, label, type, optional = false)` (function, private)
Makes a normal pin.

#### `fixed(pins)` (function, private)
Returns a function that always returns the same pins. Used for `inputs`/`outputs` when the pins never change.

#### `argumentList(values)` (function, exported)
Joins call arguments with commas. A missing argument in the middle becomes `nil`; missing arguments at the end are dropped. Example: `["a", undefined, "c"]` gives `a, nil, c`; `["a", undefined]` gives `a`. Used by `api`, `library`, `method`, `adder`. Why: Luau functions treat a trailing nil and a missing argument the same, so dropping them keeps code short.

#### `luauString(text)` (function, exported)
Turns a JS string into a quoted Luau string literal. It escapes `"` and `\`, writes `\n`, `\r`, `\t`, and writes other control characters (code below 32, and 127) as a decimal escape of three digits like `\007`, so a digit that follows it stays a character of its own. Everything else, including non-ASCII, is kept as is. Called by the field-based nodes here and by `compile.ts` (imported from here).

#### `text(values, id)` (function, private)
Reads a field as a string; a missing or null value becomes an empty string.

#### `event(type, title, kinds, info, outputs, code, fields = [])` (function, private)
Builds an event node. Category is always "Events", shape `event`, no inputs, outputs are an exec `next` pin followed by the given pins.

#### `statement(type, title, category, kinds, info, inputs, outputs, call, fields = [])` (function, private)
Builds a statement node: inputs are `run` exec plus the given inputs; outputs are exec `next` plus the given outputs. The `call` function returns the Luau text of the step. The first value output takes what the call returns.

#### `api(type, title, category, kinds, info, path, inputs, outputs)` (function, private)
A statement that calls a server API function. The inputs, in order, are the arguments. Text produced: `path(arg1, arg2, ...)` through `argumentList`. Example: `data.get` gives `ansekai.data.get(player, key)`.

#### `pure(type, title, category, info, inputs, output, expression, fields = [])` (function, private)
Builds a pure node (always `kinds` = all, one output pin).

#### `binary(type, title, category, operator, symbol, info, input, output)` (function, private)
A pure node with inputs `a` and `b` and output `result`. Text: `(a operator b)` with `nil` for missing inputs. It also sets `symbol` so the editor draws it as a small operator node. Example: Add gives `(1 + 2)`.

#### `library(type, title, category, info, fn, inputs, output)` (function, private)
A pure node that calls a Luau library function: `fn(args)`. Example: Floor gives `math.floor(x)`.

#### `phases(kinds)` (function, private)
Returns the three lifecycle events for the given kinds:
- `start` "On start": `ansekai.start(function(ctx)` ... `end)`. Runs once at start.
- `tick` "On tick": `ansekai.tick(function(ctx, seconds)`. Outputs `seconds` (the step time) and `count` (read as `ctx.tick`). Info says variables keep their values between ticks.
- `stop` "On stop": `ansekai.stop(function(ctx)`. Runs once on stop; the info says a crash skips it.
Each has a fixed key (`start`, `tick`, `stop`), so a graph can hold one of each. Used once, with `["loop", "room"]`.

#### `roomEvent(name, title, info, outputs, parameters)` (function, private)
Builds a room-only event named `room.<name>`. Head is `ansekai.on("<name>", function(<parameters>)`. Output pin ids are also the parameter names (the `outputs` map is built from the pin ids). Key is the name.

#### `events` (constant list, private)
The event nodes in order:
- `rpc` "On call" (plugin only): `ansekai.rpc("<name>", function(ctx, params)`. Outputs `player` (`ctx.player`) and `params`. Fields: `name` (default `myCall`) and `public` ("Without a player", default false). With `public` on, the tail is `end, { public = true })`. Its answer is what Return gives. Key `rpc:<name>`.
- `hook` "On hook" (plugin only): `ansekai.on("<hook>", function(ctx, event)`. Output `player` is `event.player`. Field `hook` is a select over `hooks`. Key `hook:<hook>`.
- `job` "Every few seconds" (plugin only): `ansekai.every("<name>", <seconds>, function()`. Seconds is `Math.max(1, Number(seconds) || 60)`, so at least 1 and 60 when empty or not a number. The info text says "every 60 seconds at most" (unclear: the code does not cap the number at 60; the wording may describe the server limit). Fields `name` (default `myTimer`) and `seconds` (default 60). Key `job:<name>`.
- the three phase events for loop and room.
- `room.join` "On join" (`ctx, player`), `room.leave` "On leave" (also when the connection drops), `room.message` "On message" (`ctx, player, message`, `message` is type `any`).

#### `flow` (constant list, private)
Control and utility nodes:
- `branch` "Branch": input `condition`, exec outputs `true` and `false`.
- `sequence` "Sequence": runs its outputs one after another. Field `count` (default 2); outputs are `then0`... with the count clamped to 2 to 8 (`Math.min(8, Math.max(2, Number(count) || 2))`).
- `forEach` "For each": input `table`; outputs `body` exec, `key`, `value`, `done` exec.
- `forRange` "For range": inputs `first`, `last`, optional `step`; outputs `body`, `index`, `done`.
- `return` "Return": optional `value`; no outputs. In a call the value is the client's answer.
- `fail` "Fail" (statement, category Flow): `ansekai.fail(code)`, default `"failed"` when no code is wired. Info: stops the run, undoes writes, reports the code (small letters, digits and `_`).
- `log` "Log" (statement, category Server): `ansekai.log(value)`; nil if unwired.
For these flow nodes the compiler writes the Luau (they have no `call`).

#### `variables` (constant list, private)
- `getVariable` "Get" (pure, no expression here; the compiler reads the variable): field `variable` (a select with no options here; the editor fills it from the graph's variables), output `value` (any).
- `setVariable` "Set" (shape flow): input `value`, outputs `next` and `value`. In a loop or a room the variable stays between ticks.

#### `values` (constant list, private)
- `number`: `String(Number(value) || 0)`.
- `text`: `luauString(value)`.
- `boolean`: `true` or `false`.
- `nil` "Nothing": `nil`.
- `vector` "Make vector": `vector.create(x, y, z)`.
- `vectorX`, `vectorY`, `vectorZ`: `<vector>.x` etc.; an unwired vector falls back to `vector.zero`.
Note: the list is named `values`, and inside these callbacks the param is renamed `{ values: v }` to avoid shadowing.

#### `math` (constant list, private)
Binary: `add` (+), `subtract` (−), `multiply` (×), `divide` (÷), `modulo` (`%`, shown "mod"), `power` (`^`). Library: `min`, `max`, `clamp`, `floor`, `ceil`, `round`, `abs`, `sqrt` (all `math.*`). Statements: `random` "Random" gives `math.random(min, max)` with defaults 1 and 100 for unwired inputs, one value output; `time` "Now" gives `os.time()` (seconds since 1970).

#### `logic` (constant list, private)
Binary: `equal` (`==`), `notEqual` (`~=`), `less`, `lessEqual`, `greater`, `greaterEqual` (number inputs, boolean output); `and`, `or` (any in, any out; they work like Luau `and`/`or`, so they can give a value, not only true or false). Pure: `not`, `isNil` (`(v == nil)`), `orDefault` ("Or default": `(if v == nil then d else v)`, Luau's if-expression).

#### `texts` (constant list, private)
`join` ("Join": `(tostring(a) .. tostring(b))`, unwired inputs become empty text), `toText` (`tostring`), `toNumber` (`tonumber`, nil when it is not a number), `length` (`string.len`, bytes not characters), `upper`, `lower`.

#### `keysOf(values)` (function, private)
Reads the `keys` field of a Make table node: splits on commas, trims, keeps only names that match `^[A-Za-z_]\w*$` (valid Luau names) and drops duplicates. Example: `"name, score, name, 9x"` gives `["name", "score"]`.

#### `tables` (constant list, private)
- `makeTable` "Make table": inputs are made from `keysOf` (all optional, type any), output `value`. Field `keys` default `name, score`. Text: `{ name = a, score = b }` with `nil` for unwired. Because the pins depend on a field, changing the field changes the pins.
- `emptyTable`: `{}`.
- `getField`: `(table)[key]`.
- `setField` (statement): `rawset(table, key, value)`.
- `count`: `rawlen(table)`, for lists.
- `insert` "Add to list" (statement): `table.insert(list, value)`.
Unwired table defaults to `{}`.

#### `missing` (constant, private)
`table.freeze({})`. Used where a world or body is not wired. The comment says the node already reports it, but the code still has to be valid Luau, so a harmless frozen table is used.

#### `method(type, title, category, info, self, name, inputs, outputs)` (function, private)
A statement that calls a method on a world or a body: `<self>:name(args)`. The self pin comes first among the inputs. Unwired self uses `missing`.

#### `reading(type, title, category, info, self, name, output)` (function, private)
A pure node that calls a no-argument method: `<self>:name()`. The comment says it reads the body when the node that needs it runs, so the value is always "now".

#### `motion` and `sensor` (constants, private)
Two shared fields for new bodies. `motion` is a select (`dynamic`, `static`, `kinematic`, default `dynamic`). `sensor` is a boolean "Sensor, only reports touches", default false.

#### `bodyOptions(args, keys)` (function, private)
Builds the options table for a new body: every wired input among `keys` as `key = expression`, then `motion = "<motion>"` (falls back to `dynamic` if empty), then `sensor = true` if on. Example: `{ size = s, motion = "dynamic" }`.

#### `adder(type, title, category, info, self, body, name, inputs)` (function, private)
A statement that adds a body to a world: `<world>:name(<options table>)`. Outputs the new body. Has the `motion` and `sensor` fields. Note: inputs go into the options table by name, not by position.

#### `physicsNodes(dimensions)` (function, private)
Builds the whole physics node set for 3D (`2` is false: prefix `physics`, category "Physics", pin types `world`/`body`, Jolt Physics) or 2D (prefix `physics2d`, category "Physics 2D", types `world2d`/`body2d`, Box2D). Node types are `<prefix>.<name>`. It makes:
- `world` "Make world" / "Make 2D world": `ansekai.<prefix>.world({ gravity = ..., maxBodies = ... })`, only wired inputs included (a wired value that is an empty string is left out). Keep it in a variable and step it each tick.
- `addBox` (size vector), `addCircle` (2D) or `addSphere` (3D) (radius), `addCapsule` (radius plus `length` in 2D or `height` in 3D). All take optional `position` and `mass`.
- `step(seconds)`, `raycast(from, to)` giving a `hit` table, `contacts` giving `pairs`, `body(id)` (find by id), `bodyCount`.
- readings: `position`, `velocity`, `id`, `valid`, `active`.
- turn nodes differ: 2D has `angle`, `spin` (numbers) and `setAngle`, `setSpin`; 3D has `rotation`, `spin` (vectors) and `setRotation`, `setSpin`.
- `setPosition`, `setVelocity`, `addForce` ("Push"), `addImpulse` ("Kick"), `moveTo(position, seconds)` for kinematic bodies, `remove`.
All use kinds `all`. A world lives in a variable so ticks of a loop or room share it; the call of a plugin makes its own world.

#### `physics` (constant list, private)
`physicsNodes(3)`, `physicsNodes(2)`, then three pure nodes in the "Physics" category: `hit.body` (`(hit and hit.body)`), `hit.point`, `hit.normal`. The `and` guards against a nil hit.

#### `player`, `key`, `path`, `file`, `result` (private helpers)
Shared pins: `player` (string), `key` (string), `path` (string), `file` (string, id `id`, label File). `result(type = "any", label = "Result")` returns a one-pin output list with id `result`. Note: the module-level `key` is a pin; it is not the `key` function of `EventCode`. `player` and `key` are also reused inside `services` and `room`.

#### `mailParams(values)` (function, exported)
The parameters of the template a Send mail node has. Reads the hidden `params` field, splits it on commas and keeps only names that match `^[a-z][a-z0-9_]{0,39}$`. Each one becomes an input of the node. Also used by `import.ts`.

#### `reserved` (constant, private)
The words of Luau. A parameter with such a name, like `end`, is written as `["end"] = ...` in the code, every other one as `name = ...`.

#### `mail` (constant, private)
The "Send mail" node, type `mail.send`, category Mail, all kinds, shape `statement`. It is written by hand because its pins come from the template:
- fields: `template` (a select), `from` (a select, empty is the address that sends the codes) and the hidden `params` with the names of the parameters. The editor fills both lists with the templates and the connected addresses of the game.
- inputs: `run`, `player`, one input `param_<name>` of type any per parameter, the optional `language` "Language" (one of the template, its first one when none is picked) and the optional `key` "Only once". Outputs: `next` and `result` "Sent" (boolean).
- code: `ansekai.mail.send(player, { from = "...", template = "...", language = ..., params = { ... }, key = ... })`. `from` and `language` are left out when they are empty, `params` when the template has none and `key` when it has no value. An unwired player or parameter becomes `""`.
The node holds no text of a mail: it names a template, and the values of its parameters come from the wires.

#### `services` (constant list, private)
API nodes (all kinds):
- Player Data: `data.get`, `data.list`, `data.set` (optional `version`; with a version it fails if the key changed, version 0 only creates), `data.delete`, `data.increment` (optional `amount`).
- Realtime (data shared by the whole game): `realtime.get`, `realtime.list` (optional path), `realtime.set` (clients hear it when the run ends well), `realtime.delete`.
- Files: `storage.info`, `storage.list` (optional player), `storage.read` (1 MB at most), `storage.url` (link for an hour or given seconds), `storage.delete`.
- Cache: `cache.get`, `cache.set` (written by hand: `ansekai.cache.set(key, value)` plus `, { ttl = n }` only if a ttl is wired; unwired key becomes `""`), `cache.delete`, `cache.increment`.
- Rooms: `rooms.create` (template, optional options, gives a room id), `rooms.add` (false when the room is not open), `rooms.close`, `rooms.list`.
- Mail: `mail.send`, the `mail` node from above.
Each calls `ansekai.<group>.<name>`. Exact return meaning is in each `info` string.

#### `room` (constant list, private)
Nodes only for rooms:
- pure: `room.id` (`ansekai.room.id`), `room.data` (`ansekai.room.data`).
- API: `room.players`, `room.send`, `room.broadcast`, `room.kick`, `room.close`, `room.time`, `room.ping`, `room.sync.position`, `room.sync.objects` (the synced objects, see the physics sync feature; (unclear: sync is defined outside this file)), `room.state.get/set/delete` (the state every player sees; only changes are sent), `history.record`, `history.forget`, `history.raycast`, `history.raycast2d` (anti-cheat: shapes are recorded per tick and a ray is cast at the time the player saw).

#### `nodeDefs` (constant, exported)
All lists joined in this order: events, flow, variables, values, math, logic, texts, tables, physics, services, room. A final `map` forces every node in category "This room" to `kinds: ["room"]` even if a helper said `all` (for example the pure `room.id` was built with `all`). The palette order follows this order.

#### `nodeDef` (constant, exported)
A `Map` from `type` to `NodeDef`, built from `nodeDefs`. The fast lookup used by compile, import, layout and the UI. A duplicate `type` would silently overwrite an earlier one in the map.

#### `defaultValues(def)` (function, exported)
Returns an object of `field id -> default` for a node, so a new node works untouched. Callers: `compile.ts` (merged under saved values), `import.ts`, `kumi-area.tsx` when it adds a node, and `script-area.tsx`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `all` | plugin, loop, room | default kinds |
| `hooks` | `player.registered`, `player.signed_in`, `player.verified` | hooks a plugin can listen to |
| name of a mail parameter | `^[a-z][a-z0-9_]{0,39}$` | `mailParams` drops every other name |
| sequence outputs | 2 to 8 | clamp of the `count` field |
| job seconds | at least 1, 60 if empty | `Math.max(1, Number(seconds) \|\| 60)` |
| `missing` | `table.freeze({})` | stand-in for an unwired world or body |
| `motion` options | dynamic, static, kinematic | body motion type |
| `rpc` default name | `myCall` | |
| `job` default name / seconds | `myTimer` / 60 | |
| `makeTable` default keys | `name, score` | |
| `random` defaults | 1 and 100 | when min/max unwired |
| `fail` default code | `"failed"` | when unwired |
| storage read limit | 1 MB (info text only) | documented in the node help, not enforced here |

## Things that bite

- `type` strings are stored in saved graphs and matched by `import.ts`. Renaming or removing one breaks old graphs.
- An unwired input becomes the Luau word `nil` (or a stated default). Node code functions must never assume an input exists.
- Nodes inside the "This room" category are forced to room-only in the last step of `nodeDefs`; do not rely on the `kinds` you pass for those.
- `import.ts` runs every `pure` and `statement` node, except a few it handles by hand like `mail.send`, with fake inputs and defaults to build templates, then matches Luau text. So your `expression`/`call` output must be parseable Luau and shaped consistently, or import will not recognise it.
- `shape: "flow"` nodes have no code function here; if you add one, `compile.ts` must learn to write it.
- `event.key` decides uniqueness: two events with the same key conflict. Include the distinguishing field (as `rpc:<name>` does).
- `inputs(values)` / `outputs(values)` are functions of the field values; pins can appear and disappear (Sequence, Make table, Send mail when another template is picked). Edges that point to a vanished pin become invalid.
- `luauString` writes control characters as decimal escapes, always three digits (see its entry).
- Info texts are shown to users and also searched; keep them honest. The job text says "60 seconds at most" but the code does not cap it.
- Keep the node list in step with the real sandbox API. A node for a function that does not exist compiles but fails at run time.

## How to change it

1. **Add a new API call node** (for example `ansekai.data.exists`): add one `api("data.exists", "Exists", "Player Data", all, "info text", "ansekai.data.exists", [player, key], result("boolean", "Result"))` line to the `services` list in `nodes.ts`. The inputs in order are the arguments. Add a test in `compile.test.ts`. Add a CHANGELOG line.
2. **Add a math or text helper**: use `library(type, title, category, info, "math.sign", [pin("value","Value","number")], pin("result","","number"))` in `math` or `texts`. For an operator use `binary(...)` with a symbol.
3. **Add a new event**: add `event(...)` to `events` with `head`, `tail`, `outputs` and a unique `key`. For a room event use `roomEvent(name, title, info, outputs, parameters)`. Then check `import.ts` (`eventShapes`) so imported Luau maps back to it.
4. **Add a hook**: add the name to the exported `hooks` array; the "On hook" select and the importer pick it up.
5. **Add a new category**: add the string to the `Category` type here, then add its color in `kumi-area.tsx` (`categoryColors`) and put the list into the `nodeDefs` spread in the order you want.
6. **Add a physics node**: add a `method(...)` or `reading(...)` line inside `physicsNodes`, with the Luau method name on the world or body. It then exists for both 3D and 2D (put it in the `turn` branches if it differs by dimension).
