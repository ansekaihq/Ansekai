# Architecture: dashboard game plugins (front end)

Turkish version: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md). Details per function: [guide part-1](../../../../../../../guide/en/frontend-dashboard-game-plugins/part-1.md). Index: [README](../../../../../../../guide/en/frontend-dashboard-game-plugins/README.md).

## What it is

The two dashboard screens where a game developer manages plugins (Luau code that runs on the Ansekai server; Ansekai = the game backend; a "game" = one project in the panel). Next.js server pages load the game; React client components talk to the backend with `fetch`.

## Parts and how they talk

```
page.tsx (server)  -- getGame --> redirect /dashboard if none
   |-- PluginSettings (client) --> ModuleSettings module="plugins"
   '-- PluginList (client)      --> /api/game/plugins, /api/game/usage, create
[pluginId]/page.tsx (server) --> PluginEditor key=pluginId (client)
        |-- ScriptArea (../../script-area): text editor or Kumi graph
        |-- OwnSettings --> ModuleSettings module="plugin:<id>"
        '-- ConfirmDialog (delete)
```

Server components only pass data (ids, config, a boolean). `PluginSettings` exists because a server component cannot pass functions to a client one.

## Main data flows

List:
```
mount -> load() every 10 s -> Promise.all(GET plugins, GET usage)
      -> setPlugins/setLogs/setRuns   (error: keep old data, show "failed")
New plugin -> POST plugins/create {gameId,name,source=pluginStarter(name)}
      -> close dialog -> router.push(editor)
```

Editor:
```
mount -> GET plugin (+ GET players) -> text ref, graph ref, state
edit  -> ScriptArea.onChange -> refs updated, setChanged(true)
Save  -> POST save {source, graph}
Publish -> save (result ignored) -> POST publish -> GET plugin (text kept)
Rollback/enable/delete -> POST -> reload or back to list
Run   -> POST test {source from editor, name, playerId, params} -> result box
```

## State and where it lives

- Memory only: React state and refs (`text`, `drawn`). Refs avoid a render per keystroke.
- Database/files: none here. The backend stores plugins, versions, logs and usage (not checked in this module).
- Browser storage: none used here.

## Threads and locks

Browser single thread, no locks. Concurrency is only async: a polling interval with an `AbortController` (cleanup aborts requests), and `pending` disables buttons while one action runs. List polling and editor actions are not coordinated.

## How it fails and recovers

- List load failure: sets `failed`, keeps the last good list; the next tick retries.
- Editor load failure: `router.replace` to the list.
- Network error in an action: `act` shows "Can't reach the server. Check your connection."
- Refused save, toggle, delete: no text shown (known gap).
- `code_error` on publish or test: shows the server's message.
- Publish continues even if its save failed.

## Security boundaries

- The browser trusts the server's JSON (type casts only, no validation).
- Name rules, the 50-plugin cap, code limits and access checks are on the server; the texts here only report them. The list page checks game ownership with `getGame`; the editor page does not and relies on the plugin request failing (unclear: the exact backend check was not read here).
- Plugin code runs on the server, never in the browser. The server undoes everything a test run changed, a mail its code sends stays unsent with it.
- Requests are same-origin `/api/...` through the Next.js rewrite.

## Performance limits

Polling every 10 s (`refreshMs`); at most 5 handler chips per card; name input `maxLength` 64; logs may be 10 s old; 50 plugins per game (server).

## Tests

No test file in this folder or elsewhere in `frontend` covers it (grep found none). Backend tests that mention these routes: `backend/tests/e2e/server_code.py`, `backend/tests/e2e/kumi.py`, `backend/tests/e2e/security.py`, `backend/tests/http_test.cpp`, `SDKs/cli/test/cli.test.mjs` (unclear: which cover which route).

## How to add / change

1. New create error message: extend the `setProblem` chain in `create` (`plugin-list.tsx`) and add the code on the server.
2. New handler kind: add it to `kinds` in both `plugin-list.tsx` and `plugin-editor.tsx`.
3. New editor action: write a function using `act(async () => post("name", {...}))`, add a button in the last side card, add the backend route.
4. New test outcome: add it to `outcomes` in `plugin-editor.tsx`.
5. Refresh speed: change `refreshMs`.
6. Keep `key={pluginId}` on `PluginEditor` and `key={JSON.stringify(settings)}` on `ModuleSettings` in `OwnSettings`.
7. Every feature needs a CHANGELOG.md line under Unreleased.
