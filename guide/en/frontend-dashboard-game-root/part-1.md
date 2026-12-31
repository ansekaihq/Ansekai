# frontend-dashboard-game-root — part 1: the shared pieces of a game's dashboard pages

## What this part is

Ansekai is a game backend: game developers create a "game" in a web panel (the dashboard) and then switch on features for it. Each feature is a "module" (Player Data, Realtime Database, Storage, Cache, Plugins, Loops, Rooms, Mail and so on). A "plugin" is a Luau script that runs on the server when a client calls it. A "loop" is a Luau script that runs many times a second (a "tick"). A "room" is a short-lived match that players join. "Kumi" is the visual scripting tool: you draw nodes and wires, and Kumi writes the Luau code for you. "Luau" is the Lua dialect used for all server scripts. "Main" is the main server and a "node" is a game server in a region; the panel talks to the Next.js server of the frontend, whose `/api/...` routes pass the calls on.

This part is the top level of the folder `frontend/src/app/dashboard/games/[gameId]`. It does not hold a single module's page (those live in sub-folders such as `data`, `realtime`, `plugins`, `loops`, `rooms`, `mail`, `stats`, `settings`). It holds what all of them share: the page frame (layout, side menu, home page), the usage and bill panel, the activity charts, the "settings gear" dialog that every module has, the access-rule and JSON-value editors used by the data modules, and the whole script editor (a text editor with Luau completions and the Kumi node editor, with a switch between them).

Everything here is a React component in Next.js (App Router). Files marked `"use client"` run in the browser. Files without it (`layout.tsx`, `page.tsx`) run on the server. The browser components never talk to the game servers directly. They call routes under `/api/game/...` or `/api/games/...` of the same site and show a small status. The route handlers themselves are outside this chunk.

## How it works from start to finish

```
URL /dashboard/games/<gameId>/...
  layout.tsx
    |- Menu -> GameMenu (side menu, built from lib/modules)
    |- Content
         |- getGame(gameId): is game.locked ?
         |    no  -> children
         |    yes -> notice + KeepOpen + DeleteGame, children inside a disabled <fieldset>
         |- page.tsx (Home) -> UsagePanel (polls /api/game/usage every 2 s)
         |- stats/page.tsx   -> ActivityPanel (polls /api/game/metrics every 60 s)
         |- <module>/page.tsx -> ModuleSettings (gear dialog)
                                    |- ExclusiveSwitch -> POST /api/game/module
                                    |- ModuleLimitsEditor -> POST /api/game/limits
                                    |- extra tab (for example AccessRules)
         |- data / realtime browsers -> ValueEditor -> POST <endpoint>/set | /delete
         |- plugin / loop / room editors -> ScriptArea
                                              |- CodeArea (CodeMirror + completions.ts)
                                              |- KumiArea (React Flow canvas, lib/kumi/*)
```

Saving a module setting: the click updates the screen at once, a promise chain sends the saves one after the other, a failure rolls the screen back, and the page behind the dialog is refreshed only when the dialog closes.

Editing a script: `ScriptArea` keeps the latest code and graph in a ref. When Kumi is on, every graph change is compiled by `compile` and the Luau text is sent up. When the person turns Kumi off, the Luau Kumi wrote stays as plain code.

## Files

### `access-rules.tsx` — editor for "default access plus rules per name"

A form with a default access level (radio buttons), a list of rules (a name and an access level each) and a save button. It is generic over the access type, so the same component serves two modules: the Player Data module (rules per key) and the Realtime Database module (rules per path). Used by `data/data-settings.tsx` and `realtime/realtime-settings.tsx`.

#### `type AccessOption<Access>`
One choice: `id` (the value sent to the server), `label` (short name) and `text` (one-line explanation).

#### `type AccessRulesProps<Access extends string>`
The props. `gameId`; `endpoint` (the API route to POST to); `field` (`"keys"` or `"paths"`, the name of the rules object in the request body); `options` (the access choices); `fallback` (the saved default access); `rules` (the saved map name -> access); `newRule` (the access a freshly added rule starts with); `placeholder` (hint in the name box); `hint`, `title`, `save` (texts); `onSaved` (called after a good save, so the parent can mark the dialog as changed).

#### `const maxRules = 200`
The most rules the form lets you add. The "+ Add rule" button disappears at 200. (Whether the server enforces its own limit is not visible here.)

#### `function AccessRules(...)`
Renders the form. State: `fallback` (default access), `rules` (list of `{name, access}` built from the saved map), `pending`, and `status` (`"saved"`, `"invalid"`, `"failed"` or null). The initial state is read once; changing props later does not reset it.
- Inner `change(index, part)`: replaces one rule with a patched copy and clears the status message.
- Inner `save()`: POSTs JSON `{ gameId, defaultAccess, [field]: { name: access, ... } }` to `endpoint`. Names are `trim()`med; the list is turned into an object, so two rules with the same name collapse into one (the later wins). On a good answer it sets `status = "saved"` and calls `onSaved()`. HTTP 400 shows "invalid" (the text says names use letters, digits and `_ - . :` only); any other failure or a network error shows "failed". `pending` disables the button during the call.
- Removing a rule filters it out of the list; the delete button has `aria-label="Remove rule"`.
Edge cases: an empty name is sent as an empty key and the server will most likely answer 400 (unclear: the server check is outside this chunk). Nothing is saved until the button is pressed.

### `activity-panel.tsx` — graphs of what players did

Used by `stats/page.tsx`. Shows five number tiles and seven charts for a chosen range, refreshed every minute.

#### `const kRanges`
`["24h", "7d", "30d"]`, the range buttons.

#### `const rangeName`
Maps a range to the heading text ("The last day", "The last week", "The last month").

#### `function ActivityPanel({ gameId })`
State: `range` (default `"24h"`), `series` (the last answer) and `failed`. An effect fetches `/api/game/metrics?id=<gameId>&range=<range>` with `cache: "no-store"` at once and then every 60 000 ms. A flag `active` stops late answers from a cleaned-up effect from changing state. A bad answer sets `failed` (shows "The graphs couldn't load, they try again in a minute."); the old data stays.
Helpers inside: `sum(key)` adds a field over all points, `peak(key)` takes the maximum, `last` is the newest point. `per` is "an hour" when the resolution is 3600 s or more, else "a minute" (the comment says one point a minute for two days and one an hour for three months).
The tiles: Live players (newest `connections`, peak), Calls (sum of `calls`, error percent, with two decimals when errors are under 0.1 percent of calls), Rooms (newest `rooms` and `roomPlayers`), Data traffic (`read` + `written` in bytes, room traffic `roomSent` + `roomReceived`), Plugin runs (`runs`, `lateTicks`). Before the first answer a tile shows an en dash.
The charts use `MetricChart` from `@/components/metric-chart`: Calls (calls, errors, refused by limits), Live players, Rooms, Data traffic, Room traffic, Late ticks, Plugin runs. `chart(title, lines, format)` is a small helper that fills in common props (`span` in ms from `series.span`, default 86 400 s; `resolution` in ms, default 60 s; language `"en"`).
Edge cases: the language is fixed to English here. A division by zero is avoided because the error percent is shown only when `calls > 0`.

### `code-area.tsx` — the CodeMirror text editor for Luau

CodeMirror 6 is a browser code editor library. This file builds one editor with line numbers, history (undo), bracket closing, Lua colors, autocomplete from `completions.ts`, and Ctrl/Cmd+S to save. Used only by `script-area.tsx`.

#### `type CodeAreaProps`
`start` (only the first text; after that the editor owns the text), `kind` (`"plugin" | "loop" | "room"`, decides what completions are offered), `onChange(text)` and `onSave()`.

#### `const theme`
A dark editor theme built with `EditorView.theme`: transparent background, light text, monospace font, selection, bracket-match, autocomplete popup and snippet-field colors. The hard-coded colors are purple/grey tones that match the dark editor box.

#### `const colors`
A `HighlightStyle` for Lua tokens: comments grey italic, keywords purple, strings green, numbers/booleans/nil orange, function names blue, operators light grey.

#### `function CodeArea(...)`
Renders an empty `div` (`styles.ideCode`, `data-lenis-prevent` so the smooth-scroll library does not steal the wheel) and builds the editor in an effect. `handlers` is a ref that always points at the newest `onChange`/`onSave`, so the editor does not need to be rebuilt when the parent re-renders. The editor is rebuilt only when `start` or `kind` change; the cleanup calls `view.destroy()`. Extensions: line numbers, history, drawn selection, indent on input, bracket matching, close brackets, `autocompletion({ override: [luauCompletions(kind)], icons: false, defaultKeymap: false })`, indent unit of two spaces, active line, `StreamLanguage.define(lua)` (Luau is close enough to Lua for coloring), tab size 2. Keymap order: Mod-s (calls `onSave`, returns true so the browser does not save the page), completion keys, close-brackets keys, Tab accepts a completion, default keys, history keys, `indentWithTab`. An update listener calls `onChange(doc text)` only when the document changed.
Trap: because `start` is a dependency, if a parent passed a new `start` on each keystroke, the editor would be rebuilt and lose focus. `ScriptArea` passes `mode.code`, which only changes on a mode switch, so this is safe.

### `completions.ts` — what the editor suggests while you type

A plain module (no React). It lists, by hand, everything that really exists in the server's Luau sandbox, so the editor never suggests something that would fail. The header comment says: only what really exists in the sandbox is listed. If the sandbox gains a function, it must be added here too (unclear: there is no automatic check between this file and the sandbox).

#### `function call(label, template, detail, info)`
Makes a snippet completion of type function. `template` uses CodeMirror snippet fields like `${player}`; `detail` is the short signature; `info` is the help text.

#### Member lists (`const ...Members`)
Each is a list of completions shown after a dot:
- `dataMembers` (`ansekai.data`): get, list, set (optional version; version 0 only creates), delete, increment.
- `realtimeMembers` (`ansekai.realtime`): get, list, set, delete (paths, shared by the whole game).
- `storageMembers` (`ansekai.storage`): info, list, read (1 MB at most), url (signed link, an hour by default, a week at most), setAccess, delete.
- `cacheMembers` (`ansekai.cache`): get, set (options player, tier memory or disk, ttl, onlyIfAbsent), delete, increment.
- `physicsMembers` (`ansekai.physics`): `world` for Jolt Physics (3D), with the long help text naming the world and body methods, `maxBodies` default 1024, 4096 at most.
- `physics2dMembers` (`ansekai.physics2d`): `world` for Box2D (2D).
- `roomsMembers` (`ansekai.rooms`): create, add, close, list.
- `mailMembers` (`ansekai.mail`): send (a player and options: template, params, language, from and key; true, or false and why).
- `roomMembers` (`ansekai.room`): id, data, players, send, broadcast, kick, close, and `sync` as a namespace.
- `syncMembers` (`ansekai.room.sync`): position, objects (the synced objects, "sync" being the physics/object synchronisation feature).
- `pluginMembers`: rpc, on, every (a timer, 60 seconds at most).
- `sharedMembers`: fail, log, and the namespaces data, realtime, storage, cache, physics, physics2d, rooms, mail.
- `loopMembers`: tick, start, stop.
- `roomEvents`: `on` (join, leave, or message with a third argument) and `room`.
- `pluginContext`, `loopContext`, `roomContext`: fields of the `ctx` argument (player, plugin; tick, rate, loop; tick, rate, room).
- `eventMembers`: `event.player`.

#### `export const libraries`
Map from a Lua library name (string, table, math, os, bit32, coroutine, utf8) to the function names the sandbox has. Exported (nothing outside the file imports it today, grep found no other user).

#### `export const globals`
The global functions offered (assert, error, pairs, pcall, print, tostring, typeof and so on). Also exported, also only used here.

#### `const keywords`
Luau keywords, including `continue`.

#### `const hooks`
Three hook names for `ansekai.on("...")` in plugins: `player.registered`, `player.signed_in` and `player.verified` (after a player proved the email with a code).

#### `const codeBlocks`, `pluginBlocks`, `loopBlocks`, `roomBlocks`
Snippet templates for typing a whole block: if, for, function, local function (shared); rpc, hook, job (plugins); tick, start, stop (loops); join, message, leave plus the loop blocks (rooms).

#### `function topLevel(blocks)`
Builds the list offered when you type a plain word: the blocks, the code blocks, the word `ansekai` (boosted by 10), library names, globals and the keywords that are not already a block label.

#### `const shared`
Map from a dotted prefix (for example `"ansekai.data"` or `"string"`) to the members to offer after it. Includes every library from `libraries`.

#### `const kinds`
Per kind (`plugin`, `loop`, `room`): `top` (the top-level list) and `members` (shared map plus what that kind adds: `ansekai`, `ctx`, `event`, `ansekai.room`, `ansekai.room.sync`). This is where a plugin, a loop and a room are told apart.

#### `function namesIn(text, skip)`
Finds names the file itself defined before the cursor (`skip` is the cursor offset): `local x`, `local function f`, `function f`, `for k, v`, and function parameters. A regex scan, not a real parser, so it can offer a name that is out of scope or miss exotic forms. Names are boosted by 5 and typed as variables.

#### `function luauCompletions(kind)`
Returns the completion function that CodeMirror calls on every keystroke. Order of decisions: (1) inside a comment, no completion; (2) if the text before the cursor on this line matches `ansekai.on("<partial>`, offer the hook names, but not in rooms (rooms use join/leave/message); (3) inside any other string, nothing; (4) take the word before the cursor with the pattern "a letter or `_`, then letters, digits, dots, and an optional last dot"; if there is no such word (for example on an empty spot) it returns nothing, even after Ctrl+Space; (5) if it has a dot, look up everything before the last dot in `members` and offer those, or nothing if unknown; (6) a check "empty word and not asked explicitly" exists in the code, but the pattern needs at least one character, so it can never be true (dead code); (7) otherwise offer local names plus the top-level list. Used by `code-area.tsx`.
Edge case: only dotted chains that are literally in the map work. A variable that holds a world (`local w = ansekai.physics.world()`) gets no member completion.

### `delete-game.tsx` — the "Delete this game" box

#### `const errors`
Maps server error codes `name_mismatch` and `game_not_found` to messages.

#### `function DeleteGame({ gameId, name })`
A "danger zone" section and a `<dialog>`. Pressing "Delete game" clears the typed text and the error, then opens the dialog with `showModal`. The person must type the exact game name; the submit button stays disabled until `typed === name`. Submitting POSTs `{ gameId, name: typed }` to `/api/game/delete`. On success it goes to `/dashboard` (`router.push`) and refreshes. On failure it shows the mapped message or "Couldn't delete the game. Try again."; a network error shows "Can't reach the server. Check your connection."
The visible text states the effect: players cannot sign in, loops stop at once, players, saves and files are deleted after 60 days, and usage stays on the bill. That 60 days is a text in this file; the real delay is in the server (unclear: not checked here).
Called from `layout.tsx` (only when the game is locked) and from `settings/page.tsx`.

### `exclusive-switch.tsx` — "Only this connection" lock for a module

Every module chooses a connection mode (http, websocket, webtransport, tcp, udp). If "Only this connection" is on, every other connection type is refused. Turning it on at once would break the next call of every online player, so the switch can also wait (1 to 30 days).

#### `type ExclusiveSwitchProps`
`gameId`, `module`, `config` (a `ModuleConfig`), `webSdk` (the Web SDK keeps HTTP open), `onSaved(change)`.

#### `const units`
Hours (3600 s) and days (86 400 s).

#### `const maxSeconds`
30 days in seconds, the longest wait.

#### `function fullDate(date)`
Formats an ISO date as "medium date, short time" in en-US.

#### `function ExclusiveSwitch(...)`
State: `choosing` (the picker is open), `amount` (default 1), `unit` (default hours), `pending`, `failed`. Derived: `name` (label of the current mode), `waiting` (not exclusive yet, but `exclusiveFrom` is set, so a start is scheduled), `seconds` and `tooLong` (true unless 0 < seconds <= 30 days).
- Inner `send(on, delay = 0)`: POSTs to `/api/game/module` the whole module config (gameId, module, mode, delivery, encryption, keyExchange, sdkAccess) plus `exclusive: on` and `exclusiveIn: delay` when turning on. On success it calls `onSaved` with `exclusive: on && delay === 0` and `exclusiveFrom` (now + delay as ISO date, or null when turning off), then closes the picker. On failure `failed` is set.
- The explanatory text changes with the state. Off: a client that arrives another way still gets an answer and is told to move. On: only the mode answers; if the mode is not HTTP and the Web SDK is on, HTTP stays open too; for TCP/UDP the browser modes stay open; for the `storage` module HTTP stays open for signed links and file bytes take the Files tab road. Waiting: shows the start date.
- The switch button: if the lock is on or waiting, a click turns it off (`send(false)`); otherwise it toggles the picker. "Turn on now" sends delay 0; "Turn on later" sends the chosen seconds.
- While a start is waiting (and the picker is closed) a second "Turn on now" button shows, so the wait can be skipped. If the picker is open and `tooLong` is true, the text "Wait 30 days at most." shows. The waiting text uses `timeAgo` (imported helper, outside this chunk) next to `fullDate`.
- A fixed note explains that there is no fallback, that the online player fails one call and the Ansekai SDKs retry by themselves, while a custom client must read the protocol from the answer.
Edge case: `amount` can be NaN if the box is cleared (`valueAsNumber`); then `seconds` is NaN and `tooLong` is true, so the button stays disabled. Used by `module-settings.tsx`.

### `game-menu.tsx` — the side menu of a game

#### `function GameMenu({ gameId })`
Renders `SideMenu` with a back link to "All games" and groups: Home (exact match) and SDK; one group per entry of `moduleGroups` listing the `gameModules` of that group (path, icon = module id, label); and a last group with Stats and Settings. To add a module to the menu, add it to `lib/modules`, not here.

### `keep-open.tsx` — pick the game that stays open

#### `function KeepOpen({ gameId, label, failed })`
A button that POSTs `{ gameId }` to `/api/games/keep`. When a plan allows fewer games than the account has, extra games are "locked". The owner picks one to stay open and another game of the account is stopped instead. On success it calls `router.refresh()`; on failure it shows the `failed` text with `role="alert"`. `label` and `failed` come translated from the dictionary. Used by `layout.tsx`.

### `kumi-area.tsx` — the Kumi visual node editor

Kumi turns a drawn graph into Luau. This file is the editor UI on top of React Flow (`@xyflow/react`). The graph data types, node definitions, compiler, importer and layout are in `@/lib/kumi/*` (outside this chunk). Used by `script-area.tsx`.

#### `type KumiAreaProps`
`start` (first graph only), `kind`, `error` (a Luau error text from the server; its line number points at a node), `onChange(graph, compiled)`, `onSave`.

#### `type NodeData`, `type KumiNode`
The data of a canvas node: `{ type, values }`; `KumiNode` is a React Flow node of type `"kumi"`.

#### `type Shared` and `SharedContext`
What every node view needs: `variables`, `connected` (set of `node:pin` for inputs that a wire reaches), `linked` (every pin with a wire, drawn filled), `problems` (messages per node id), `broken` (the node of the last server error), `setValue`, and `mail` (null, or the templates and the connected addresses of the game). Given by context so that dragging one node does not rebuild the others.

#### `type Mail`
`{ addresses, templates }`: the connected addresses and, for each template, its name, the names of its parameters joined with commas and its languages. For the Send mail nodes. The type `Listed` and `languageName` come from `mail/templates`, the type `Account` from `settings/mail-accounts`.

#### `export const categoryColors`
Color per node category (Events, Flow, Variables, Values, Math, Logic, Text, Tables, Physics, Physics 2D, Player Data, Realtime, Files, Cache, Rooms, Mail, This room, Server). Exported, but no other file uses it (grep).

#### `const pinColors`
Color per pin type: exec, any, number, string, boolean, table, vector, world, body, world2d, body2d.

#### `const categories`, `const variableTypes`, `const starters`, `let counter`, `newId(prefix)`
`categories` is the unique list of node categories from `nodeDefs`. `variableTypes` is the allowed variable types. `starters` names the first node of each kind (`rpc`, `tick`, `room.join`), the same table as in `script-area.tsx`. `newId` makes ids like `n<time36><counter36>`, unique within a session.

#### `function toFlow(graph)` and `function fromFlow(nodes, edges, variables)`
Convert between the saved `Graph` (nodes with x, y, values; edges with from/out/to/in; version 1) and React Flow nodes/edges. `fromFlow` rounds positions to whole numbers and uses `""` for a missing handle.

#### `function outputType(nodes, id, pin)` and `function inputType(...)`
Look up the type of an output or input pin of a node by asking `pinsOf` (which computes pins from the node's values, because some nodes change pins with their fields). Return null if the node or pin is missing.

#### `function styled(edge, nodes, known?)`
Gives an edge its look: color of the carried type, thicker (2.6) and a little more opaque for exec wires.

#### `function pinLook(type, linked)`
Returns the class (capsule for exec, ring for data; filled when linked) and the `--pin` CSS variable.

#### `function LanguageInput({ node, template, value })`
The input Language of a Send mail node while no wire reaches it: a dropdown with the languages of the picked template, and "The first one" (no value) on top. A language the node has and the template doesn't have any more stays in the list.

#### `function FieldInput({ node, field, value })`
Renders one field in a node's header area: a checkbox for boolean, a dropdown for select (the field named `variable` lists the graph's variables, the field named `hook` lists hooks, otherwise `field.options`), or a text/number input. An empty number box becomes null.
The fields `template` and `from` of Send mail are dropdowns over `shared.mail`: the names of the templates, and the connected addresses with "The one for codes" (an empty value) first. A name the node has and the game doesn't have any more stays in the list, so it can be read. Picking a template also sets the hidden field `params` to its parameters, and the node gets their inputs.

#### `function InlineValue({ node, pin, value })`
For an input pin with no wire: a checkbox for boolean, an input for number, string or any; nothing for other types (table, vector...).

#### `const KumiNodeView`
The node component (memoized). Shows "Unknown node" if the type has no definition. A node with a `symbol` (operators like +) is drawn compact: inputs, the symbol, one output. Other nodes show a header (dot, title; get/set variable nodes show the variable name), fields (for get/set variable only the `variable` field, never a field that is `hidden`), inputs on the left, outputs on the right, and the first problem as a footer. A Send mail node shows `LanguageInput` at its input Language. It also says in the footer when its template is gone from the Mail page or its address isn't connected any more, and when its template has other parameters now it shows a button that takes them. A node with problems or the server error is drawn with the wrong style. Pure nodes get an extra class.

#### `const nodeTypes`
`{ kumi: KumiNodeView }` for React Flow.

#### `function Palette({ kind, onAdd })`
The left list of nodes: a search box and categories. It shows only defs whose `kinds` include this kind and whose title, category or info contain the search. A click adds the node in the middle; dragging sets `application/kumi` data for `Canvas.drop`.

#### `type Dropped` and `function matchingPin(def, side, type)`
`Dropped` remembers where a wire was let go on empty canvas (menu position, flow position, the node and pin it came from, side, type). `matchingPin` finds which pin of a candidate node can take that wire (using `fits`), preferring a pin of exactly the same type.

#### `function DropMenu({ dropped, kind, onChoose, onClose })`
The popup with nodes that fit a loose wire (events are excluded). Has a search box, arrow keys and Enter to pick, Escape to close, scroll-into-view for the active item, and a capture-phase `pointerdown` listener that closes it on an outside click.

#### `function Variables({ variables, onChange })`
The graph's variables panel: name, type, start value (a checkbox for boolean; a box that is disabled for types other than number, string and any), remove, and "Add a variable" (name `valueN`, type number, initial 0). Changing a type resets the start value (false for boolean, null otherwise).

#### `function Canvas(props)`
The main editor. State: nodes, edges, variables, `showCode`, `dropped`. `first` is computed from `start` once. `graph` (from state) and `compiled` (`compile(graph, kind)`) are memoized. An effect sends `onChange(graph, compiled)` only when the JSON of the graph differs from the last one (so opening does not count as a change). `broken` is found with `nodeOfError`.
- `setValue`: updates one value of one node.
- `mail`: once the graph has a `mail.send` node an effect asks `GET /api/game/mail` and `GET /api/game/mail/templates` (the game id comes from `useParams`) and keeps the addresses and the templates with their parameters and languages. A graph without such a node asks nothing. When an answer fails the nodes keep what they have.
- `shared`: builds the context (problems by node, connected/linked pin sets).
- `add(def, at?)`: adds a node at the canvas centre or a given point; get/set variable nodes get the first variable; the new node is selected.
- `connect(connection, known?)`: adds a wire; an input accepts only one wire and an exec output goes to one node, so older wires on the same pin are removed.
- `valid`: a wire is allowed only between different nodes and when `fits(from, to)`.
- `connectEnd`: when a wire is dropped on empty canvas, opens the `DropMenu` near the end, kept inside the canvas.
- `chooseDropped`: adds the chosen node (to the right for an output wire, 250 px to the left for an input wire) and wires it.
- `arrange` ("Tidy"): runs `tidy` with the measured node sizes (fallback 230 by 120) and fits the view. Disabled under 2 nodes.
- `drop`, `keys` (Ctrl/Cmd+S saves), `focus(node)` (center and select the node of a problem).
- `problems`: compile problems plus the server error if it is not already among them.
The side panel has Variables, Problems (click to focus the node) and a Show/Hide Luau preview of `compiled.source`. An empty canvas shows a button to add the starter event.
Settings in the React Flow element: light color mode, delete with Backspace or Delete, min zoom 0.2, fitView at most 1x, attribution hidden.

#### `function KumiArea(props)`
Wraps `Canvas` in `ReactFlowProvider` (needed for `useReactFlow`). The exported entry point.

### `layout.tsx` — frame of every page under a game

#### `function GameLayout({ children, params })`
Server component. Renders the shell: a menu (inside `Suspense` with an empty `aside` fallback) and a content area (inside `Suspense` with no fallback). Suspense is needed because `params` is a promise in this Next.js version.

#### `async function Menu({ params })`
Awaits `params` and renders `GameMenu`.

#### `async function Content({ params, children })`
Loads the site settings (`getSite`) and the game (`getGame`) in parallel. If the game is not locked (or missing) it returns the children unchanged. If locked (over the plan's game limit), it shows a top notice (text `gameLocked`, a `KeepOpen` button, and the `DeleteGame` box) and puts the children inside a `<fieldset disabled>`, so every button and field in the pages is off. The notice is outside the fieldset so its button still works. Texts come from `dictionaries[site.language].dashboard`.

### `module-limits.tsx` — rate limit and IP access lists

#### `type ModuleLimitsEditorProps`
`gameId`, `module`, `limits` (`ModuleLimits`: `rules`, `allow`, `block`), `view` (`"rate"`, `"access"` or null; which panel is visible), `onSaved`.

#### `const maxRules = 10` and `const defaultRule`
At most 10 rate rules. A new rule is `{ scope: "ip", windowSeconds: 60, maxRequests: 100, blockSeconds: 300 }`.

#### `function toLines(networks)` and `function fromLines(text)`
Join addresses with newlines for the textarea; split on newlines or commas, trim, and drop empties.

#### `function ModuleLimitsEditor(...)`
Both tabs stay mounted (hidden with the `hidden` attribute) and share one Save button, so switching tabs never loses typed input. The rate panel edits rules: who is counted ("Same IP" or "All IPs together"), requests, window seconds, block seconds (0 means only refuse until the count drops). The access panel has two textareas: "Only these can connect" (allow) and "Never these" (block), one address or range (like `10.0.0.0/8`) per line. Save POSTs `{ gameId, module, limits: { rules, allow, block } }` to `/api/game/limits`; 400 shows "Check the numbers and the addresses."
Trap: the initial state is read from `limits` once. `defaultRule` is one shared object; it is copied on edit by `change`, which is safe because edits build new objects. A cleared number box gives NaN, which JSON turns into null (the server will probably answer 400; unclear).

### `module-settings.tsx` — the gear button and settings dialog of a module

#### `type ModuleSettingsProps`
`gameId`, `module`, `config`, `webSdk`, optional `extra` (`{ label, panel(onSaved) }`, a tab only this module has).

#### `const tabs` and `type Tab`
Tabs: Connection, Security, Rate limit, Access; plus `"extra"`.

#### `function ModuleSettings(...)`
Renders a gear button and a `<dialog>`. Info from `gameModules`: allowed `deliveries`, `streams` (stream modules hide TCP and UDP), `httpOnly` (module always answers over HTTPS with an etag cache, so no connection choice is shown). Derived: `overTls` (http, websocket, webtransport) and `overLink` (tcp, udp). `browser` defaults to both `webtransport` and `websocket`.
- `toggleBrowser(mode)`: for TCP/UDP modules, which browser fallbacks stay on; at least one must stay (a click that would turn off the last one is ignored, and its box is disabled).
- `save(change)`: updates the screen at once, then chains a POST to `/api/game/module` (mode, delivery, encryption, keyExchange, sdkAccess, browser) behind the previous one using the `saving` promise ref, so the last click wins. On failure it rolls back to `saved.current` and shows "Couldn't save that. Try again." On success it sets `changed`.
- `closed()`: on dialog close, if something changed, calls `router.refresh()` so the page behind catches up only then.
- `clickBackdrop`: a click whose target is the dialog itself (the backdrop) closes it.
Connection tab: SDK access switch, the mode choices, `ExclusiveSwitch`, the Browsers choices (open only for TCP/UDP), and Delivery (open only for UDP; unavailable ones are disabled). Security tab: for TLS modes a text saying how it is protected (WebTransport uses QUIC TLS with the HTTPS port certificate; HTTP/WebSocket use TLS on the HTTPS port with a quantum safe key when the client supports it); for TCP/UDP the Encryption and Key exchange choices ("New sessions use these settings"). The reveal sections are always rendered and opened with CSS classes. Rate limit and Access tabs come from `ModuleLimitsEditor`. Used by the settings of auth, cache, content, data, realtime, storage and plugins.
Trap: `ModuleLimitsEditor` reads `config.limits` (the prop), not `selected`, so limits are not reset by other saves. `ExclusiveSwitch` results are merged into both `selected` and `saved.current`.

### `page.tsx` — the home page of a game

#### `export const metadata`
Title "Game · Ansekai".

#### `async function Home({ params })`
Loads the game and the user; if the game is missing, redirects to `/dashboard`. Shows the name, the region, and `UsagePanel` with the name of the plan (`ownPlan(user).name`).

#### `export default function GameHomePage`
Wraps `Home` in `Suspense` (params is a promise).

### `script-area.tsx` — the Code / Kumi switch around a script

#### `type ScriptAreaProps`
`start` (first code), `graph` (non-null means Kumi writes the code), `kind`, `error`, `onChange(source, graph)`, `onSave`.

#### `const starters` and `const leaveMs`
First event node per kind (`rpc`, `tick`, `room.join`), and 180 ms for the fade-out.

#### `function firstGraph(kind)`
A graph with one node `start` of the starter type at 0,0 with default values. It uses a non-null assertion on `nodeDef.get(...)`, so the starter names must exist in `lib/kumi/nodes`.

#### `function ScriptArea(...)`
State: `mode` (`{graph, code}`), `asking` (`"empty"`, `"code"` or null; which confirm dialog), `refused` (why Kumi could not draw), `leaving`. Refs: `latest` (newest code and graph, so a switch uses what was just typed) and `timer`.
- `changed(code, next)`: stores in `latest` and tells the parent.
- `swap(next)`: fades the old view out for 180 ms (instant if the user prefers reduced motion), then sets the mode and calls `changed` with the compiled source (if graph) or code.
- `toKumi()`: empty code starts a new graph; otherwise `importCode(code, kind)` tries to draw it; on failure it stores the error and asks "Kumi can't draw this code" with the option to start an empty graph (the editor code is replaced on save).
- `startEmpty()`, `toCode()`: toCode keeps the Luau Kumi wrote and drops the graph (after a confirm).
Renders a tab pair (Code, Kumi) with a sliding pill, then `KumiArea` or `CodeArea` with a `key` so React rebuilds on switch, then the two `ConfirmDialog`s. Used by the plugin, loop and room editors.
Trap: the timer is cleared on unmount, but `swap` called twice quickly clears the first timer, so only the last swap applies.

### `usage-panel.tsx` — the home of a game: now, bill, cloud saves

#### `type Usage`
The answer of `/api/game/usage`: `storage` (bytes per kind: playerData, realtime, content, files, cache, accountUsed, accountLimit, plan), `live` (loops, loopMemory, cacheMemory, cacheMemoryLimit, ticksPerSecond, cpuPercent where 100 is one core, budgetPercent), `bill` (planDollars, gameDollars, spentDollars, estimatedDollars, an `estimate` of traffic/plugins/loops/downloads/mails, monthEnd), `prices`, `realtime`, `plugins`, `loops`.

#### `const refreshMs = 2000`, `const warnAt = 80`
Refresh interval, and the percentage where "Almost full" shows.

#### `function dollars(value)`, `percent(value)`, `monthName(month)`, `dayName(day)`, `count(value)`
Formatters: `$0.00` for 0, "< $0.01" for tiny values; "< 0.1%" for tiny, one decimal under 10, floored integer otherwise (so a plan with room never reads 100%); month and day names in en-US UTC; thousands separators.

#### `function UsagePanel({ gameId, plan })`
Fetches `/api/game/usage?id=` at once and every 2 seconds with an `AbortController`; abort errors are ignored; failures set `failed`. Until the first answer it renders nothing (or an error text). Then:
- "Now" stats: CPU now with a bar (the bar is the loop budget percent, capped at 100), Memory now (loops plus cache), Tick rate now.
- Bill card (hidden on an `unlimited` plan): current plan, spent so far, estimate by month end, parts (Realtime traffic, Plugins, Loops, File downloads, Mails) and an explanation of the prices. It states "Billing isn't connected yet".
- Cloud saves card: a stacked meter of Player Data, Realtime Database, Content, Files, Cache on disk and Other games (the rest of the account), with "Left". Warning at 80 percent and "Full, new saves are refused" at 100. Above it a sentence says by how much all games on all servers together are over the plan, that nothing is deleted, and that nothing that takes more room is saved. On an unlimited plan the scale is the used amount and it says "No limit".
Edge cases: `accountLimit` zero would make `full` infinity; `plan` is the name to show, without one the id in `storage.plan` stands there. Used by `page.tsx`.

### `value-editor.tsx` — modal to create, edit or delete one JSON value

Used by `data/data-browser.tsx` and `realtime/realtime-browser.tsx`.

#### `type Editing`
Either an existing entry `{ name, value, version }` or `{ start }` (only a start means a new one, `start` is the first text of the name box).

#### `type ValueEditorProps`
`endpoint` (base route), `target` (an object merged into every body, says whose value this is), `field` (`"key"` or `"path"`), `placeholder`, `editing`, `onClose`, `onChanged`.

#### `type Problem` and `const problems`
`json`, `name`, `conflict`, `full`, `failed` with their messages.

#### `function ValueEditor(...)`
A `<dialog>` opened with `showModal` in an effect on mount. The text area shows pretty JSON of the value. Inner `send(path, body)` POSTs `{...target, ...body}` to `${endpoint}/${path}`; success calls `onChanged` and closes. Errors map: body error `storage_full` -> full, 409 -> conflict, 400 -> name, else failed. Inner `save()` parses the text (invalid JSON shows the json problem and sends nothing) and calls `send("set", { [field]: name.trim(), value, version })`; `version` is the one read (0 for a new value, which means "only create"), so the panel never silently writes over a save the game did. Existing entries show only a heading and the version (the name cannot be changed); they also have Delete, which asks through `ConfirmDialog` ("a deleted value can't come back") and then calls `send("delete", ...)`. Cancel closes the dialog; `onClose` fires from the native close event.
Trap: the dialog's state is initialised once, so a parent must remount it (or change its key) to edit another entry.

## Settings, constants and limits

| Name | Value | Meaning |
| --- | --- | --- |
| `maxRules` (access-rules) | 200 | Most name rules in an access form |
| `maxRules` (module-limits) | 10 | Most rate-limit rules per module |
| `defaultRule` | ip, 60 s window, 100 requests, block 300 s | A new rate rule |
| `maxSeconds` (exclusive-switch) | 30 days | Longest wait before the lock turns on |
| `units` | hours 3600, days 86400 | Wait units |
| `refreshMs` (usage-panel) | 2000 | Usage polling |
| `warnAt` | 80 | Percent where "Almost full" shows |
| activity polling | 60 000 ms | Metrics polling |
| `kRanges` | 24h, 7d, 30d | Chart ranges |
| `leaveMs` | 180 | Fade time of the Code/Kumi switch |
| `starters` | plugin rpc, loop tick, room room.join | First Kumi node per kind |
| editor tab size | 2 | CodeMirror indent |
| name box `maxLength` | 256 | Rule and value names |
| delete delay text | 60 days | Shown in DeleteGame (server value unclear) |
| Kumi `minZoom` | 0.2 | Lowest canvas zoom |
| API routes called | /api/game/module, limits, usage, metrics, delete, mail, mail/templates, /api/games/keep | Server side outside this chunk |

## Things that bite

- `layout.tsx` locks a game with `<fieldset disabled>`. Any new control placed inside a game page is disabled for a locked game by this. Anything that must still work (like `KeepOpen`) has to sit outside it.
- Several components read their props only for the first state (`AccessRules`, `ModuleLimitsEditor`, `ValueEditor`, `ScriptArea`, `KumiArea`, `CodeArea`). Changing props later does not update them; remount with a `key`.
- `ModuleSettings.save` chains requests. Do not await new fetches outside the chain or the "last click wins" rule breaks.
- `ExclusiveSwitch.send` re-sends the whole module config; if you add a new field to a module's config you must add it there and in `ModuleSettings.save`, or the other call will reset it.
- `completions.ts` is a hand-written copy of the sandbox. A function added to the Luau sandbox but not here is simply not suggested; a function listed here but not in the sandbox is suggested and fails at run time.
- A Send mail node keeps the names of the parameters its template had when it was picked. A parameter that was added or renamed later only gets into the node with the button on it, until then the mail is refused with `missing_param`.
- A Send mail node also keeps its language when the template loses it. The mail goes out in the first language then, or not at all with `no_language`, as the template says.
- `starters` exists twice (`script-area.tsx` and `kumi-area.tsx`) with the same values; keep both in step.
- Browser mode toggles: at least one of WebTransport and WebSocket must stay on.
- Names in rules and values use letters, digits and `_ - . :` only; the server answers 400 otherwise.
- `ValueEditor` writes with the version it read; a 409 means the game changed it, and the person must reopen.
- Number inputs use `valueAsNumber`, so an empty box gives NaN.
- The files `game.module.css` and `kumi.module.css` (same folder, not in this chunk) style these components: `game.module.css` covers the shell, menu content, cards, modal, toggles, rules, meter and charts; `kumi.module.css` covers the Kumi canvas, palette, nodes, pins and panel, and `.refresh`, the button on a node whose template changed.

## How to change it

1. Add a new Luau function to the editor suggestions: add a `call(...)` entry to the right member list in `completions.ts` (for example `storageMembers`); if it is a new namespace, add it to `sharedMembers`, add a key to `shared`, and (for a room-only one) to `kinds.room.members`.
2. Add a new tab to a module's settings: pass `extra={{ label, panel }}` to `ModuleSettings` in that module's settings file; the panel receives an `onSaved` callback to call after it saves.
3. Add a new access-rule form for a module: render `AccessRules` with its `endpoint`, `field`, `options` and texts, and pass an `onSaved` that marks the dialog changed.
4. Add a chart: add a `chart(title, lines, format)` call in `ActivityPanel`; the field key must exist in the points returned by `/api/game/metrics`.
5. Add an item to the game side menu: add the module in `lib/modules` (`gameModules` with a `group`, `path`, `id` and `label`); `GameMenu` builds itself. For a fixed item, add it to the first or last group in `game-menu.tsx`.
