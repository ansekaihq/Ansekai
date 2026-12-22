# Architecture: dashboard game loops (browser side)

Turkish version: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md). Function by function details: [guide/en/frontend-dashboard-game-loops](../../../../../../../guide/en/frontend-dashboard-game-loops/part-1.md). Index: [README](../../../../../../../guide/en/frontend-dashboard-game-loops/README.md).

## What it is

Two screens of the Ansekai game dashboard (Next.js App Router, React). A **loop** is Luau code the server runs again and again at a **tick rate**. These pages list, create, edit, publish, start, stop, test and delete loops. They hold no loop logic: they call `/api/game/...` and show what the backend (**main**, the central C++ server built on **Tsunagi**, the io_uring network engine) answers. **Kumi** is the visual scripting; its graph compiles to Luau inside `ScriptArea`.

## Parts and how they talk

```
 page.tsx (server)  ----props gameId---->  loop-list.tsx (client)  --uses--> loop-state.tsx
   getGame() / redirect                       LoopList                          types, LoopState,
                                              |  router.push(editor)             monthlyCost, megabytes
                                              v                                       ^
 [loopId]/page.tsx (server) --gameId,loopId--> [loopId]/loop-editor.tsx (client) -----+
   Suspense, key={loopId}                       LoopEditor
                                                 |-- ScriptArea (../../script-area.tsx)
                                                 |-- ConfirmDialog, timeAgo (@/lib)
 both client files --fetch--> /api/game/* --(next.config.ts rewrite)--> backend loops.cpp
```

| Part | Kind | Job |
|---|---|---|
| `page.tsx` | server | checks game access with `getGame`, shows title, renders `LoopList` |
| `loop-list.tsx` | client | polls the list, start/stop, logs, create dialog |
| `loop-state.tsx` | shared (no `"use client"`, no hooks) | types and pure display helpers |
| `[loopId]/page.tsx` | server | reads params, renders `LoopEditor` in `Suspense` |
| `[loopId]/loop-editor.tsx` | client | edit, save, publish, test, rate, start, stop, rollback, delete |

There are no CSS files here. Styles come from `../game.module.css` (classes such as `loopState`, `loopOn`, `loopFailed`, `loopStats`, `lightConsole`, `codeError`).

## Main data flows

First load of the editor and the 2 second poll:

```
mount --0 ms--> load()  GET /api/game/loop?id=&loopId=
   not OK --> router.replace(list), return null
   OK     --> set loop, plan, price
              (first time only) text.current, drawn.current (readGraph), drawing, startGraph, start
   then setInterval(load, 2000)   // poll never touches text, drawn, start
```

Publish:

```
click Publish -> act() sets pending
   save()    POST loops/save    {source, graph}   (result ignored)
   POST loops/publish
     OK   -> notice ("Published..." / "...the running loop moved to this code.")
     fail -> code_error text or generic text
   load()  -> refresh numbers, versions
```

List start/stop and create:

```
Start/Stop card -> POST loops/start|stop -> load()   (failure -> mapped problem text)
New loop form   -> POST loops/create {name, tickRate, source: loopStarter}
                     OK + id -> close dialog, clear name, router.push(editor)
                     fail    -> problems[code]
```

Test: `POST loops/test` with the editor text only (no graph, no save). The backend runs one start and one tick and undoes every change.

## State and where it lives

- **Browser memory only.** React state (`loop`, `plan`, `price`, `loops`, `logs`, `notice`, `problem`, `pending`, `changed`, `asking`, `result`, `drawing`, `start`, `startGraph`, form fields). Two refs, `text` and `drawn`, hold the live editor text and graph so typing does not re-render the page.
- **Database and files: none here.** Loops, versions, logs and plan live on the backend. Nothing is stored in `localStorage`.
- Unsaved edits (`changed`) are lost if the tab closes (no warning code in these files).

## Threads and locks

The browser runs this code on one thread, so there are no locks. Concurrency is only between async requests:

- Polling timers (`setTimeout` 0 ms then `setInterval` 2000 ms) and an `AbortController` per effect. Cleanup clears timers and aborts the fetch.
- A poll can finish after an action. Each action calls `load()` at the end, so the newest answer wins. (unclear: there is no sequence check, a slow older poll could land later.)
- `pending` disables buttons while an action runs, which stops double clicks. The list `switchLoop` and the delete flow do not set `pending`.

## How it fails and recovers

- List load fails: `failed` shows "Couldn't load the loops. Try again."; the next poll retries. `AbortError` is ignored.
- Editor load not OK (deleted, no access): redirect to the list.
- Action network error in `act()`: "Can't reach the server. Check your connection." Then buttons come back.
- `switchLoop` and `remove` have no try/catch for network errors, and `remove` shows nothing when delete is refused.
- Backend error codes map to texts in `problems` (list copy: seven codes; editor copy: three codes). Unknown code: "Couldn't do that. Try again." `code_error` carries the compile/check text of the script.
- Polling stops by itself when the component unmounts.

## Security boundaries

- Trusts the backend for everything: authorization, plan limits, name rules, loop count (50 per game), running limits. The pages only pass `gameId` and `loopId` from the URL.
- The list page checks access on the server with `getGame` and redirects. The editor page does not; it relies on the backend refusing `/api/game/loop`.
- Cookies/session are sent by the browser to the same origin `/api/...` (rewrite). No tokens are handled here.
- Server text (`code_error`, logs, `lastError`) is rendered as React text (escaped), not as HTML.
- The name input has `maxLength` 64 and the rate input `min`/`max`; these are comfort checks, the backend checks again.

## Performance limits

- One GET every 2 seconds per open screen, one more per action. The list returns all loops and logs each time (no paging in this module).
- Log lines use the array index as key.
- Memory price estimate `monthlyCost` uses decimal MB (1e6) and a 30 day month (`minutesInMonth` = 43200).

## How it is tested

- No frontend unit or UI test files exist for this folder (none found).
- The backend routes these pages call are exercised by the e2e suite in `Ansekai/backend/tests/e2e`: `server_code.py` (create, save, publish, start, stop, detail, logs, plan limits, physics loop), `kumi.py` (a Kumi loop publishes), `soak.py` (start a loop), `billing.py` and `website.py` (locked games get 423 on `loops/create`).

## How to add or change

1. **New tick rate button:** add the number to `rates` in `[loopId]/loop-editor.tsx`. It is disabled above `plan.maxTickRate`. The backend must accept it.
2. **New backend error text:** add `code: "text"` to `problems` in `loop-list.tsx` and/or `[loopId]/loop-editor.tsx` (the two tables are separate).
3. **New editor action (for example Duplicate):** add the backend route first, then a button in the "Run" card calling `send("duplicate", {}, "Duplicated.")`. `send` handles pending, errors and reload.
4. **New stat on cards:** add the field to `LoopStats` in `loop-state.tsx`, then a `<div><dt>..</dt><dd>..</dd></div>` in the stats list of both `loop-list.tsx` and `loop-editor.tsx`.
5. **Change the cost estimate:** `monthlyCost` and `minutesInMonth` in `loop-state.tsx`. The price comes from the backend (`dollarsPerMegabyteMinute`).
6. **New field in the loop JSON:** extend `LoopSummary` (or `Loop` in the editor), then render it. Keep `loop-state.tsx` free of hooks.
7. **Do not** move the first-load code (`text`, `drawn`, `start`) into `load`, or the poll will wipe the user's typing.
8. **Add a screen:** add a folder with `page.tsx`, add the module to `lib/modules.ts` if it needs a menu entry.
