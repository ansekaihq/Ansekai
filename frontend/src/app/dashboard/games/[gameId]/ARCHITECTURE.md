# Architecture: dashboard game root (shared pieces)

Folder: `Ansekai/frontend/src/app/dashboard/games/[gameId]` (top level only, not the sub-folders). Details per function: [part-1](../../../../../../guide/en/frontend-dashboard-game-root/part-1.md). Index: [README](../../../../../../guide/en/frontend-dashboard-game-root/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Words: **Ansekai** = the game backend product. **main** = the central server that serves the dashboard and the admin API. **module** = a feature area of a game (Player Data, Realtime, Storage, Cache, Plugins, Loops, Rooms, Mail...). **plugin / loop / room** = server Luau scripts (on call / many times a second / per match). **Kumi** = visual scripting that writes Luau. **locked game** = a game over the plan's game limit.

## Parts and how they talk

```
layout.tsx (server)
  |- Menu --> GameMenu (client) <-- gameModules, moduleGroups (lib/modules)
  |- Content --> getSite + getGame
        |- not locked: children
        |- locked: notice + KeepOpen + DeleteGame ; children in <fieldset disabled>
page.tsx (server) --> UsagePanel (client)
stats/page.tsx (sub-folder) --> ActivityPanel (client)
<module>/*-settings.tsx --> ModuleSettings --> ExclusiveSwitch
                                          \--> ModuleLimitsEditor
                                          \--> extra tab (AccessRules, TokenSettings...)
data / realtime browsers --> ValueEditor
plugin / loop / room editors --> ScriptArea --> CodeArea --> completions.ts
                                           \--> KumiArea --> lib/kumi/* (compile, import, layout, nodes)
                                                        \--> /api/game/mail, /mail/templates (only for Send mail nodes)
```

Server components read the game with `getGame` and pass plain props. Client components call `/api/game/...` and `/api/games/keep` of the same site; `rewrites()` in `frontend/next.config.ts` forwards `/api/:path*` to the backend. Routes: `POST /api/game/module`, `/api/game/limits`, `/api/game/delete`, `/api/games/keep` in `backend/src/games/routes.cpp`; `GET /api/game/usage` in `backend/src/usage/usage.cpp`; `GET /api/game/metrics` in `backend/src/metrics/metrics.cpp`; `GET /api/game/mail` and `/api/game/mail/templates` in `backend/src/game_mail/routes.cpp`.

## Main data flows

Save a module setting (`ModuleSettings.save`):
```
click --> setSelected(new) at once
      --> saving = saving.then(POST /api/game/module {gameId, module, mode, delivery, encryption, keyExchange, sdkAccess, browser})
      --> ok: changed = true
      --> not ok: selected = saved.current (rollback), message "Couldn't save that. Try again."
dialog close --> if changed: router.refresh()  (server components re-read getGame)
```

Exclusive lock (`ExclusiveSwitch.send`):
```
click --> POST /api/game/module (whole config + exclusive, exclusiveIn) --> onSaved({exclusive, exclusiveFrom})
```

Edit a value (`ValueEditor`):
```
open --> showModal --> text = pretty JSON
Save --> JSON.parse (bad: "json" problem, nothing sent)
     --> POST <endpoint>/set {...target, key|path, value, version}
         200: onChanged + close ; 409 conflict ; 400 name ; storage_full ; else failed
Delete --> ConfirmDialog --> POST <endpoint>/delete
```

Edit a script (`ScriptArea`):
```
type in CodeArea --> onChange(text) --> latest ref --> parent onChange(source, null)
turn Kumi on: empty code --> firstGraph(kind) ; else importCode(code, kind) (fail: ask, may start empty)
graph change in KumiArea --> compile(graph, kind) --> onChange(graph, compiled) --> parent gets source + graph
turn Kumi off: ConfirmDialog --> keep the Luau Kumi wrote, drop the graph
```

A mail in a graph (`KumiArea`):
```
graph has a mail.send node --> GET /api/game/mail + /api/game/mail/templates --> shared.mail (addresses, templates with their languages and parameters)
pick a template --> values.template and the hidden values.params --> one input per parameter
template changed later --> a button on the node takes the new parameters
```

Polling: `UsagePanel` GET `/api/game/usage?id=` at once and every 2 s with an `AbortController`; `ActivityPanel` GET `/api/game/metrics?id=&range=` at once and every 60 s with `cache: "no-store"`.

Delete / keep open: `DeleteGame` POST `/api/game/delete {gameId, name}` then `router.push("/dashboard")`; `KeepOpen` POST `/api/games/keep {gameId}` then `router.refresh()`.

## State and where it lives

- Real data: the backend database (game, module config, limits, usage, metrics). This folder writes nothing to disk.
- Browser memory: `useState` and refs. `ModuleSettings` keeps `selected` (shown) and `saved` (last good), plus the `saving` promise chain. `ScriptArea` keeps `latest` (newest code and graph). `CodeArea` keeps the CodeMirror view. `KumiArea` keeps nodes, edges and variables in React Flow state, and the addresses and templates of the game while a node sends mail.
- Initial-props-only: `AccessRules`, `ModuleLimitsEditor`, `ValueEditor`, `ScriptArea`, `KumiArea`, `CodeArea` read props once. Remount with a `key` to reset.
- URL: the path picks the page and the menu highlight. No localStorage here (grep found none in the files).

## Threads and locks

Single-threaded browser code. Races are handled by:
- the `saving` promise chain in `ModuleSettings` (last click wins);
- `AbortController` in `UsagePanel`, an `active` flag in `ActivityPanel`;
- `pending` flags that disable buttons during a save;
- the timer in `ScriptArea.swap` (a second swap clears the first).
Two browser tabs saving the same module overwrite each other (whole config is sent each time).

## How it fails and recovers

- Missing game: `page.tsx` redirects to `/dashboard`; `layout.tsx` just shows the children.
- Locked game: `layout.tsx` disables the page; the backend also refuses every `/api/game/*` call except delete with HTTP 423 `game_locked` (`backend/src/auth/routes.cpp`).
- Save failure: a message, state rolled back (`ModuleSettings`), or `failed` status (other editors); click again to retry.
- Polling failure: `UsagePanel` shows an error text and retries in 2 s; `ActivityPanel` keeps old data and retries in 60 s.
- `ValueEditor` 409: the game changed the value; reopen it.
- Kumi cannot draw existing code: a dialog says so; the person may start an empty graph (the old code is replaced when saved).
- The templates of the game don't load in Kumi: the Send mail nodes keep the names they have and say nothing about them.
- Dialog on unmount: `ValueEditor` and others use native `<dialog>`; `onClose` fires from the close event.

## Security boundaries

- Trusts: the backend to authenticate the developer and check the game owner (unclear: not read here). The page itself is only a convenience layer.
- Front end checks are convenience only: name `maxLength` 256, rule limits (200 access rules, 10 rate rules), exclusive wait 0 to 30 days, JSON validity, typing the exact game name before delete. The backend must enforce them (it answers 400, 409, 423).
- `<fieldset disabled>` is not security; the backend lock (423) is.
- No secrets are stored in the browser. `completions.ts` lists only public sandbox names. A Send mail node holds the name of a template, a language and an address of the game, never a password or a text of a mail.

## Performance limits

- Polling: usage 2 s, activity 60 s; both stop when the component unmounts.
- Kumi recompiles the whole graph on every change; `onChange` is skipped when the graph JSON did not change. Big graphs cost CPU in the browser (no number measured).
- `AccessRules` stops at 200 rules, `ModuleLimitsEditor` at 10.
- `completions.ts` runs a regex scan of the whole text on each keystroke (`namesIn`).
- `game.module.css` and `kumi.module.css` are large; both load with the pages that import them.

## Tests

No test file in this folder. The only frontend test script is `node --test src/lib/kumi/*.test.ts` (`compile.test.ts`, `import.test.ts`, `layout.test.ts`), which tests the library `KumiArea` and `ScriptArea` use, not these components. Backend routes are exercised by e2e files in `Ansekai/backend/tests/e2e` such as `games.py`, `usage.py`, `metrics.py`, `realtime.py`, `storage.py`, `content.py`, `kumi.py` (unclear: which cases cover each route was not checked).

## How to add / change

1. New Luau function in suggestions: add a `call(...)` to the right member list in `completions.ts`; a new namespace goes in `sharedMembers` and a key in `shared` (room-only: also `kinds.room.members`). Keep it in step with the real sandbox.
2. New module settings tab: pass `extra={{ label, panel }}` to `ModuleSettings` in that module's settings file; call the `onSaved` the panel receives.
3. New field in a module config: add it to `ModuleSettings.save` and to `ExclusiveSwitch.send`, or the other call resets it; the backend `change_module` must accept it.
4. New access-rule form: render `AccessRules` with `endpoint`, `field`, `options`, texts and an `onSaved`.
5. New chart: add a `chart(title, lines, format)` call in `ActivityPanel`; the key must exist in `/api/game/metrics` points.
6. New side menu item: add the module in `lib/modules` (`gameModules` with `group`, `path`, `id`, `label`); for a fixed item edit `game-menu.tsx`.
7. New Kumi starter node: keep `starters` equal in `script-area.tsx` and `kumi-area.tsx`; the names must exist in `lib/kumi/nodes`.
Keep `Suspense` around async server components. Anything that must work on a locked game goes outside the `<fieldset>`. Add a CHANGELOG.md line under Unreleased for any change.
