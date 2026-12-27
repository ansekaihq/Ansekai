# frontend-dashboard-game-plugins — part 1: the Plugins pages of a game in the dashboard

## What this part is

Ansekai is a game backend. A game developer owns a "game" in the Ansekai dashboard (the website panel, written with Next.js and React). A "plugin" is a piece of Luau code (Luau is a small, safe scripting language) that runs on the Ansekai server, not on the player's device. The game calls it, so players cannot change it or cheat around it. Plugins can offer three kinds of handlers: an `rpc` (shown in the UI as "call": a function the game calls by name), a `hook` (shown as "event": runs when something happens, like `player.registered`, `player.signed_in` or `player.verified`) and a `job` (shown as "timer": runs every N seconds).

This part is the front end of that feature, in the folder `Ansekai/frontend/src/app/dashboard/games/[gameId]/plugins`. There are two screens. The list screen (`/dashboard/games/<gameId>/plugins`) shows all plugins of the game as cards, a few numbers (live plugins, runs, errors, average run time), a log console, and a "New plugin" dialog. The editor screen (`/dashboard/games/<gameId>/plugins/<pluginId>`) has a code editor, a "Try it" test box, a list of what the plugin offers, its own connection settings, a version history, and turn-off/delete buttons.

None of these files talks to a database. They only call HTTP routes under `/api/game/...` with `fetch`. Where those routes live is not in this folder (there is no `app/api` folder in the frontend `src`; `next.config.ts` has a rewrite that forwards `/api/:path*` to `${backendUrl}/api/:path*`, so the backend answers them; which backend code handles each route is not checked here). The names of the routes used are listed under "Settings, constants and limits".

## How it works from start to finish

```
/dashboard/games/G/plugins            (page.tsx, server component)
   getGame(G)  -> not found? redirect /dashboard
   |-- PluginSettings  (client) -> ModuleSettings module="plugins"   (settings of the whole Plugins module)
   '-- PluginList      (client)
         every 10 s: GET /api/game/plugins?id=G   (plugins + logs)
                     GET /api/game/usage?id=G     (runs/errors/micros)
         "New plugin" -> POST /api/game/plugins/create -> router.push(.../plugins/<newId>)

/dashboard/games/G/plugins/P          (plugins/[pluginId]/page.tsx)
   PluginEditor key=P
     GET /api/game/plugin?id=G&pluginId=P   (the plugin with source, graph, versions, settings)
     GET /api/game/players?id=G             (for the test player picker)
     Save draft  -> POST /api/game/plugins/save
     Publish     -> save, then POST /api/game/plugins/publish, then reload
     Go back     -> POST /api/game/plugins/rollback {version}
     Turn on/off -> POST /api/game/plugins/enable
     Delete      -> POST /api/game/plugins/delete -> back to the list
     Run (test)  -> POST /api/game/plugins/test
     OwnSettings -> POST /api/game/plugins/settings  (+ ModuleSettings module="plugin:P")
```

Draft versus live: the text in the editor is a "draft". "Save draft" stores it. "Publish" makes a numbered version and clients start running it. A plugin with `liveVersion === null` was never published and is called "Draft". One that is published but turned off is "Off". One that is published and enabled is "Live vN".

## Files

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/plugins/page.tsx` — server page of the list

A Next.js server component. It sets the browser title to "Plugins · Ansekai", loads the game on the server, and draws the title row, a one-line subtitle and the list.

#### `metadata`
Exported constant. Sets `title: "Plugins · Ansekai"`. Next.js reads it by itself.

#### `Plugins({ params })` (private async component)
Awaits `params` (in this Next.js version params is a Promise) to get `gameId`, then calls `getGame(gameId)` from `@/lib/auth`. If there is no game (not yours, or deleted) it calls `redirect("/dashboard")`. Otherwise it renders: a `titleRow` with the `<h1>` "Plugins" and `PluginSettings` (given `game.id`, `game.modules.plugins` and `webSdk`, true when `game.sdks` includes `"web"`), the subtitle "Luau code that runs on your server, players can't change it or cheat around it.", and `PluginList`. Called only by `PluginsPage`.

#### `PluginsPage({ params })` (default export)
The route component. It wraps `Plugins` in `<Suspense fallback={null}>` because `Plugins` waits for data; while waiting nothing is drawn. The type `PageProps<"/dashboard/games/[gameId]/plugins">` is a global helper type Next.js generates from the route.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/plugins/plugin-settings.tsx` — thin client wrapper around the module settings

A client component (`"use client"`). Its own comment explains why it exists: a server component cannot pass functions to a client component, so the Plugins module goes through this small client file.

#### `PluginSettings({ gameId, config, webSdk })`
Returns `<ModuleSettings gameId module="plugins" config webSdk />` from `../module-settings`. `ModuleSettings` is the gear button that opens the settings of a module (connection mode, delivery, encryption, key exchange, SDK access, rate limits, access lists). `config` is a `ModuleConfig` (type from `@/lib/auth`). `webSdk` tells it whether the game uses the web SDK (it affects browser options). No state, no side effects. Called by `page.tsx`.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/plugins/plugin-list.tsx` — the list, stats, logs and "New plugin" dialog

A client component. It keeps all data in React state and refreshes it by polling.

#### Types `Plugin`, `Log`, `Runs`
`Plugin`: `id`, `name`, `enabled`, `liveVersion` (number or null), `updatedAt` (ISO text), `ownSettings` (true when the plugin has its own connection settings), `handlers` (list of `{kind, name}`). `Log`: `plugin` (name), `failed`, `message`, `at`. `Runs`: `runs`, `errors`, `micros` (total run time in microseconds, so average = micros / runs).

#### `refreshMs` = 10000
How often the data reloads, in milliseconds.

#### `kinds`
Maps handler kind to a friendly word: `rpc` to "call", `hook` to "event", `job` to "timer". An unknown kind would show nothing (undefined).

#### `stateOf(plugin)`
Pure helper. Returns `{label, tone}`: "Draft" (plain tag) when `liveVersion` is null; otherwise "Live vN" (green "public" tag) when enabled, or "Off" (the "server" tag style) when disabled. Used for each card.

#### `PluginList({ gameId })`
The component. State: `plugins` (null = still loading), `logs`, `runs`, `onlyErrors` (log filter), `failed` (load error), `name` (new plugin name), `pending`, `problem` (dialog error text). A ref `modal` points to the `<dialog>`.

Derived values: `shownLogs` (all logs, or only failed ones), `live` (count of plugins that have a live version and are enabled), `average` (milliseconds per run, 0 when there are no runs).

Effect on `gameId`: creates an `AbortController`, defines `load`, which fetches `/api/game/plugins?id=<gameId>` and `/api/game/usage?id=<gameId>` at the same time with `Promise.all`. If either is not ok it throws. On success it stores `plugins`, `logs`, and `usage.plugins` (the `plugins` part of the usage answer) and clears `failed`. On an error that is not `AbortError` it sets `failed` (an earlier good list stays on screen). It runs `load` at once and then every `refreshMs` with `setInterval`. Cleanup clears the timer and aborts running requests, so leaving the page or changing game does not leave stray requests.

`start()`: clears `problem` and opens the dialog with `showModal()`. Used by both "+ New plugin" buttons.

`create(event)`: the form submit handler. Stops the normal submit, sets `pending`, POSTs `/api/game/plugins/create` with `{gameId, name: name.trim(), source: pluginStarter(name.trim())}`. `pluginStarter` (from `@/lib/starter-code`) returns a small Luau example that registers an `ansekai.rpc` with that name, logs the caller and returns `{ ok = true }`. On success (response ok and an `id`) it closes the dialog first (the comment says an open modal would keep blocking the next page), clears the name, clears pending and does `router.push` to the new plugin's editor. On failure it maps the error code to a message: `name_taken` ("A plugin has this name already."), `invalid_name` ("Names use letters, digits and _ - . : only."), `too_many_plugins` ("A game can have 50 plugins."), anything else a general message. A network error gives the general message. The 50 limit and name rule are written in the texts; the real checks are on the server (not in this file).

Render, in order: a four-box stats row (Live plugins as `live / total`, Runs this month, Errors, Average run in ms with 2 decimals; "–" for runs and errors while usage is not loaded, but the average shows "0.00 ms" in that case; numbers formatted with `toLocaleString("en-US")`); an error line when `failed`; an "No plugins yet" card with a "+ New plugin" button when the list is empty; a grid of plugin cards when there are plugins. Each card is a `Link` to the editor (`data-iris="off"` turns off the site's pointer effect on it) with a colored letter mark (`toneOf(name)` from `@/lib/format` gives a color from the name), the name, an "Own settings" tag when `ownSettings`, the state tag, up to 5 handler chips (`kind word` + name), a "+N" chip for the rest, "Not published yet" when there are no handlers, and "Updated <timeAgo>". The last grid item is a "+ New plugin" card button. Then the Logs console with All/Errors toggle buttons (`aria-pressed`), an empty message ("No errors, nice." or "Errors and ansekai.log lines show up here." - `ansekai.log` is the Luau function plugins use to log), or a list of lines (time, plugin name, message; failed lines get the failed style; `key` is the index because lines have no id). Finally the `<dialog>` with a name input (maxLength 64, required), the problem text, Cancel and Create buttons.

Edge cases: the logs are only refreshed with the list, so they are up to 10 s old. Handler chip keys are `kind+name`; two handlers with the same kind and name would collide. The `Plugin`/`Log` objects come from the server unchecked (a type cast only).

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/plugins/[pluginId]/page.tsx` — server page of the editor

#### `metadata`
Title "Plugin · Ansekai".

#### `Editor({ params })` (private)
Awaits `params` for `gameId` and `pluginId` and returns `<PluginEditor key={pluginId} .../>`. The `key` makes React throw away all editor state when you move from one plugin to another.

#### `PluginPage({ params })` (default export)
Wraps `Editor` in `Suspense` with a null fallback. Note: unlike the list page it does no `getGame` check here; the editor itself leaves for the list when the plugin request fails.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/plugins/[pluginId]/plugin-editor.tsx` — the whole editor screen

Client component. Layout: left, a console-style card with a top bar and the code area (`ScriptArea` from `../../script-area`, which holds either a text editor or the Kumi visual graph editor); right, a side column.

#### Types `Handler`, `Plugin`, `Player`, `TestResult`
`Handler`: `kind`, `name`, `public` (clients may call it without being a "server only" function), `everySeconds` (for jobs). `Plugin`: `name`, `enabled`, `liveVersion`, `source` (Luau text), `graph` (Kumi graph, null for code written by hand; Kumi is Ansekai's visual scripting that compiles to Luau), `handlers`, `versions` (`{version, createdAt}`), `ownSettings`, `settings` (its own, or the Plugins module's), `webSdk`. `Player`: `id`, `email`. `TestResult`: `outcome`, `value`, `code`, `error`, `logs`, `micros`.

#### `outcomes`
Text for test outcomes: done "Finished", failed "Stopped with ansekai.fail", crashed "Crashed", timeout "Ran out of time", memory "Ran out of memory". An unknown outcome would print nothing.

#### `kinds`
Same map as in the list: rpc "call", hook "event", job "timer".

#### `every(seconds)`
Text for a timer: whole hours give "every N h"; otherwise "every M min" with minutes rounded. A job of 30 seconds would show "every 1 min" (rounding), and 20 seconds "every 0 min". (Whether the server allows such values is not in this file.)

#### `nameOfError(error)`
Returns "Another plugin of this game has an rpc with the same name." for `rpc_taken`, else "Couldn't do that. Try again."

#### `PluginEditor({ gameId, pluginId })`
State: `plugin` (null until loaded), `start` (the source the editor started with; null until loaded), `notice` (green status text), `problem` (red error text, also passed into `ScriptArea` as `error`), `pending` (a request is running; disables buttons), `changed` (unsaved edits), `asking` (delete confirm open), test inputs `rpcName`, `playerId`, `params` (default `"{}"`), `result`, `players`. Refs/state for the editor content: `text` (ref, current source text), `drawn` (ref, current Kumi graph), `startGraph`, `drawing` (true when the plugin is drawn as a graph; makes the console light-colored).

Why refs for `text` and `drawn`: the editor changes on every keystroke; refs avoid re-rendering the whole screen for each one. `setChanged(true)` is what triggers a render.

Inner functions in source order:

- `post(path, body)` (useCallback on `gameId`, `pluginId`): POSTs JSON to `/api/game/plugins/<path>` with `{gameId, pluginId, ...body}`. Returns `{response, answer}` where `answer` is the parsed JSON or null (parse failure is swallowed). Used by save, publish, rollback, toggle, remove.
- `load()` (useCallback): GETs `/api/game/plugin?id&pluginId`. Not ok: `router.replace` to the list, returns null. Ok: sets `plugin` and returns it. It does NOT reset the editor text, so a reload after publish keeps your draft in the editor.
- First `useEffect`: the first load with an `AbortController`. Not ok: goes back to the list. Ok: puts `source` into `text.current`, reads the graph with `readGraph` (from `@/lib/kumi/graph`; it returns a `Graph` or null for bad/missing data), sets `drawing`, `startGraph`, `plugin`, `start`. Second fetch loads `/api/game/players?id` and maps each to `{...player, email: playerName(player)}` so the picker shows a readable name. Errors are ignored. Cleanup aborts both.
- `save()` (useCallback): `post("save", {source: text.current, graph: drawn.current})`; on ok clears `changed`; returns whether it worked.
- `act(work)`: the wrapper used by all buttons. Sets `pending`, clears `problem` and `notice`, runs `work`, and on a thrown error shows "Can't reach the server. Check your connection."; then clears `pending`. Note: it is a plain function (recreated each render), yet `saveNow` lists only `save` as dependency; this works because `act` only uses setters.
- `saveNow()` (useCallback): runs save inside `act`; shows "Saved." on success (nothing on failure, and no error text either). Also passed to `ScriptArea` as `onSave` (the editor shortcut for saving).
- `publish()`: inside `act`, first `save()` (the result is not checked, publish goes on even if the save failed), then `post("publish")`. Ok: notice "Published, clients run this code now." and `load()`. Not ok: if the error is `code_error` shows the server's `message` (a Luau compile error text), else `nameOfError`.
- `rollback(version)`: POST `rollback` with the version. Ok: notice "Version N is live again, your draft stayed in the editor." and reload; errors as in publish. Rollback does not touch the text in the editor.
- `toggle()`: POST `enable` with `enabled: !plugin?.enabled`; on ok reloads. A failure shows nothing.
- `remove()`: closes the confirm, POST `delete`; on ok `router.push` to the list. A failure shows nothing.
- `test()`: parses `params` as JSON (invalid: problem "The params aren't valid JSON." and stops). POSTs `/api/game/plugins/test` with `{gameId, pluginId, source: text.current, name: rpcName.trim(), playerId: playerId.trim(), params}` (`params` here is the parsed JSON value, not the text). Note it sends the editor text, so you can test without saving or publishing. The "Try it" text says it runs on real data and then undoes every change (the undo is done by the server; not checked here). Ok: stores the result. `code_error`: shows the message. `player_not_found`: "This game has no player with that id." Else `nameOfError`.

Before the data arrives (`!plugin || start === null`) it returns null. After that: `rpcs` (handlers of kind rpc, used to suggest names in a `<datalist>`) and `on` (live and enabled).

Render, left: a bar with a back link ("Plugins"), a dot (live style when `on`), the file name `<name>.luau`, a status `<small role="status">` showing the notice or "Not saved yet", a state tag, "Save draft" and "Publish" buttons. Then `ScriptArea` with `start`, `graph={startGraph}`, `kind="plugin"`, `error={problem}`, and `onChange(value, graph)` which stores both into the refs, updates `drawing` and sets `changed`. Below it the `codeError` line repeats `problem`.

Right column (`aside`, `data-lenis-prevent` stops the site's smooth-scroll library from taking the wheel): "Try it" card (Function input with suggestions, a Player `Select` with "No player" plus the players, Params as JSON, a Run button disabled while pending or with an empty function name, and the result box showing outcome text, optional `: code`, time in ms, "test run, nothing was saved", the returned value as JSON when `done`, the `error` text and the `logs`); "What it offers" card (each handler name with small text: timer text for jobs, otherwise `public ` prefix plus the kind word; "Publish to see what clients can call." when empty); `OwnSettings`; "Versions" card (each version with age; the live one is tagged "Live", the others get a "Go back" button; "Every publish is kept here." when empty); a last card with "Turn off"/"Turn on" (only when there is a live version) and "Delete", which opens a `ConfirmDialog` saying the rpcs, hooks and timers stop at once and the code and all versions are gone for good.

Callers: only `[pluginId]/page.tsx`.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/plugins/[pluginId]/own-settings.tsx` — "Own settings" card

Client component. By default a plugin follows the settings of the Plugins module (connection mode, security, rate limit, access). This card lets you give one plugin its own copy.

#### `OwnSettingsProps`
`gameId`, `pluginId`, `own` (current switch), `settings` (a `ModuleConfig`), `webSdk`.

#### `OwnSettings({ gameId, pluginId, own, settings, webSdk })`
State copies the props at start: `own`, `settings`, `pending`, `failed`. `change(next)` POSTs `/api/game/plugins/settings` with `{gameId, pluginId, own: next}`. Not ok: throws and sets `failed`. Ok: replaces `settings` with `response.settings` (the server sends the settings now in effect; when turned on, they start as a copy of the module's) and sets `own`. The switch is a `role="switch"` button with `aria-checked`, disabled while pending.

When `own` is true it shows a hint ("They started as a copy of the module. Clients move this plugin to its connection by themselves.") and a `ModuleSettings` with `module={"plugin:" + pluginId}`. Its `key={JSON.stringify(settings)}` forces a fresh mount whenever the settings change, so its internal state restarts from the new values (the code comment says this is a fresh start after every switch). When false it shows a hint to turn it on. A failure shows "Couldn't change that. Try again."

Edge case: the optimistic state is not used; the switch moves only after the server answers. Callers: `plugin-editor.tsx`.

## Settings, constants and limits

| Name | Value | Meaning |
| --- | --- | --- |
| `refreshMs` (plugin-list.tsx) | 10000 | The list, logs and usage reload every 10 seconds. |
| Plugin cap | 50 per game | Only appears in the text for `too_many_plugins`; the server enforces it. |
| Name input `maxLength` | 64 | Browser-side limit on the plugin name. |
| Name rule text | letters, digits, `_ - . :` | Message for `invalid_name`; the server enforces it. |
| Handler chips shown | 5 | The rest become a "+N" chip. |
| `kinds` | rpc=call, hook=event, job=timer | Friendly handler words (in both list and editor). |
| `outcomes` | done, failed, crashed, timeout, memory | Test result texts. |
| Default `params` | `"{}"` | Starting test parameters. |
| Module name for the list page | `"plugins"` | Passed to `ModuleSettings`. |
| Module name for one plugin | `"plugin:<pluginId>"` | Passed to `ModuleSettings` in `OwnSettings`. |
| Routes used (GET) | `/api/game/plugins`, `/api/game/usage`, `/api/game/plugin`, `/api/game/players` | Read data. |
| Routes used (POST) | `/api/game/plugins/create`, `save`, `publish`, `rollback`, `enable`, `delete`, `test`, `settings` | Change data. |
| Error codes handled | `name_taken`, `invalid_name`, `too_many_plugins`, `rpc_taken`, `code_error`, `player_not_found` | Mapped to texts. |

## Things that bite

- Publish does not stop when the save before it fails; it publishes whatever the server has. Check the notice.
- Save, toggle and delete show no error text on failure (only the network-failure text from `act`). A refused request looks like nothing happened.
- A test run undoes everything, so `ansekai.mail.send` puts no mail in line there. It still answers: false, a reason and a line in the logs when the mail couldn't go out, for example `unknown_template` or `not_verified`. A template that sends nothing in a language it lacks answers `no_language`, and its settings say whether that gets a line in the logs. To see the mail itself use "Send it to me" in the editor of the template on the [Mail page](../frontend-dashboard-game-mail/README.md).
- Rollback and publish reload the plugin with `load()`, which deliberately does not replace the editor text. The draft in the editor can differ from the live version.
- `text` and `drawn` are refs: changing them alone does not redraw. Always call `setChanged(true)` (done in `onChange`).
- `PluginEditor` must keep `key={pluginId}` in `page.tsx`, or state from the previous plugin leaks into the next one.
- Close the "New plugin" dialog before `router.push`, otherwise the modal stays open over the next page.
- `OwnSettings` needs the `key={JSON.stringify(settings)}` on `ModuleSettings`; without it the inner form keeps stale values after the switch.
- The server components pass only data to client components; do not pass functions (that is why `PluginSettings` exists).
- The `ownSettings` tag and the server-side meaning of "own" live in the backend (unclear: not in this folder).

## How to change it

1. Add a new error message for create: in `plugin-list.tsx`, `create`, extend the `setProblem(...)` chain with the new `body.error` code. Add the same code on the server.
2. Add a new handler kind (for example a new word besides call/event/timer): add it to `kinds` in both `plugin-list.tsx` and `plugin-editor.tsx`, and update the text under "What it offers" if it needs special wording (as jobs use `every`).
3. Add a new action button in the editor (for example "Duplicate"): in `plugin-editor.tsx` add a function that calls `act(async () => { ... post("duplicate", {...}) ... })`, add a button in the last side card, and add the matching `/api/game/plugins/duplicate` route on the server.
4. Add a new test outcome: add its code and text to `outcomes` in `plugin-editor.tsx`.
5. Change the refresh speed of the list: change `refreshMs` in `plugin-list.tsx`.
