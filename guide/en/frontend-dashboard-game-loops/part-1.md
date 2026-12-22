# frontend-dashboard-game-loops — part 1: the Loops pages of the game dashboard

## What this part is

Ansekai is a game backend. A **game** in Ansekai is one project of a developer. A **loop** is a piece of Luau code (Luau is a small scripting language) that the server runs again and again at a fixed speed, called the **tick rate** (ticks per second). A loop has a `tick` function. It is used for worlds, bosses, and anything that moves by itself. Loops run on the backend (the C++ program, called **main** when it is the central server). This part is only the **browser side**: the pages in the dashboard where the developer lists, creates, edits, publishes, starts, stops, tests and deletes loops.

The folder is `Ansekai/frontend/src/app/dashboard/games/[gameId]/loops`. It is a Next.js (React) app using the App Router: a folder name in square brackets, like `[gameId]`, is a URL variable. So the two screens are:

- `/dashboard/games/<gameId>/loops` : the list of loops plus a log console.
- `/dashboard/games/<gameId>/loops/<loopId>` : the editor for one loop.

None of these files contain backend logic. They call HTTP routes under `/api/game/...`. In `next.config.ts` a rewrite sends every `/api/:path*` request to the backend, so there are no Next.js API route files for loops. The real handlers are in `Ansekai/backend/src/loops/loops.cpp` (it builds the JSON with `loops`, `logs`, `plan` and `dollarsPerMegabyteMinute`).

## How it works from start to finish

```
/loops (page.tsx, server)
   getGame(gameId) -> redirect to /dashboard if missing
   <LoopList>  (client)
      GET /api/game/loops?id=<gameId>   every 2 s
      POST /api/game/loops/start|stop   per card
      POST /api/game/loops/create       from the "New loop" dialog -> go to editor

/loops/<loopId> (page.tsx, server)
   <LoopEditor key=loopId> (client)
      GET  /api/game/loop?id=&loopId=   first load, then every 2 s (numbers only)
      POST /api/game/loops/save | publish | rate | start | stop | rollback | delete
      POST /api/game/loops/test         (runs the editor text once, nothing saved)
      <ScriptArea kind="loop">          the code / Kumi editor
```

Life of a loop: the developer creates it (draft with starter code), edits it, saves drafts, **publishes** (this makes a numbered version, "live version"), then **starts** it. A running loop can be moved to a new code by publishing again. Old versions can be made live again with "Go back" (rollback). **Kumi** is the visual scripting of Ansekai; it draws a graph that is compiled into Luau. The editor keeps both the text and the drawn graph.

Polling: both screens ask the server every 2 seconds (`refreshMs`) so that the numbers of a running loop (ticks, memory...) move without reloading.

## Files

### `[loopId]/page.tsx` — server page of the editor route

A small server component. It sets the browser title to "Loop · Ansekai" and renders the editor inside `Suspense` (a React wrapper that shows a fallback while waiting; here the fallback is nothing).

#### `metadata`
Next.js reads this export to set the page title: `Loop · Ansekai`.

#### `Editor({ params })` (private async function)
`params` is a Promise in the new Next.js; it is awaited to get `gameId` and `loopId`. It returns `<LoopEditor key={loopId} .../>`. The `key` makes React throw away and rebuild the editor if the loop id changes, so no old text leaks into another loop. Called only by `LoopPage`.

#### `LoopPage` (default export)
The page itself. Typed with the generated `PageProps<"/dashboard/games/[gameId]/loops/[loopId]">`. It only passes `params` to `Editor` under `Suspense`. Note: this page does not call `getGame`; if the loop or game is not allowed, the editor's own load fails and sends the user back to the list (see `load` below).

### `[loopId]/loop-editor.tsx` — the editor for one loop (client component)

`"use client"` means this runs in the browser. It shows the code editor on the left and a side column ("Run", "Try it", "Versions", delete) on the right. It uses CSS classes from `../../game.module.css`.

#### type `Loop`
A `LoopSummary` plus `source` (the Luau text), `graph` (the saved Kumi graph, type unknown until `readGraph` checks it) and `versions` (list of `{version, createdAt}`).

#### type `TestResult`
The answer of the test route: `outcome`, `message`, `logs` (array of strings), `micros` (time used) and `memory` (bytes).

#### constant `refreshMs` = 2000
Polling period in milliseconds.

#### constant `rates` = [1, 5, 10, 20, 30, 60]
The tick-rate buttons. A button is disabled if the rate is above `plan.maxTickRate` (the plan limit; if the plan is not loaded yet, 60 is assumed).

#### constant `outcomes`
Maps the test result words to human text: `done` Finished, `failed` "Stopped with ansekai.fail" (the script called `ansekai.fail` on purpose), `crashed` Crashed, `timeout` Ran out of time, `memory` Ran out of memory.

#### constant `problems`
Maps backend error codes to messages: `not_published` ("Publish this loop first."), `too_many_running` (plan cannot run more loops at once), `tick_rate_over_plan`. Any other code becomes "Couldn't do that. Try again."

#### `LoopEditor({ gameId, loopId })` (exported component)
The whole editor. Called by `Editor` in `[loopId]/page.tsx`.

State it keeps: `loop`, `plan`, `price` (dollars per megabyte-minute), `start` (the initial text; `null` until first load), `notice` (green message), `problem` (red message), `pending` (a request is running, disables buttons), `changed` (unsaved edits), `asking` (delete confirm open), `result` (last test), `startGraph`, `drawing` (true when the current script is a Kumi graph, so the editor card gets the light style `lightConsole`). Two refs: `text` holds the current editor text and `drawn` holds the current graph. They are refs, not state, so typing does not re-render the whole page.

Inner functions:

- **`post(path, body)`** : POSTs JSON to `/api/game/loops/<path>` and always adds `gameId` and `loopId` to the body. Returns `{ response, answer }`. `answer` is the parsed JSON or `null` if the body is not JSON (it never throws on bad JSON; network errors do throw).
- **`load(signal?)`** : GET `/api/game/loop?id=&loopId=`. If the response is not OK (deleted, no access) it does `router.replace` to the list and returns `null`. Otherwise it stores `loop`, `plan`, `price` and returns the loop. It is used for the first load, the 2-second poll and after each action.
- **the `useEffect`** : after a 0 ms timeout does the first `load`; when it succeeds it fills `text`, `drawn` (through `readGraph`, which returns `null` if the saved graph is not valid), `drawing`, `startGraph` and `start`. Then it sets an interval of `refreshMs` calling `load` again. The comment says: the editor keeps its text, only the numbers of the running loop move (the poll does not touch `text`, `start` or `startGraph`). Cleanup clears both timers and aborts the fetch. Errors in polling are ignored.
- **`save()`** : POST `save` with the current `source` and `graph`. Clears `changed` when OK. Returns `response.ok`.
- **`act(work)`** : wrapper for every button. Sets `pending`, clears messages, runs `work`, and on a thrown error shows "Can't reach the server. Check your connection."; then clears `pending`.
- **`saveNow()`** : `act` around `save`; shows "Saved." on success. Also used as the editor's `onSave` (keyboard save).
- **`send(path, body, done)`** : generic action. POST; on OK shows `done`; on failure shows the message from `code_error` (the backend's compile/check error text, e.g. a Luau syntax error) or the mapped `problems` text; then reloads with `load()`. Used for `rate`, `stop`, `start` and `rollback`.
- **`publish()`** : first `save()` (the draft is saved even if its result is not checked), then POST `publish`. The notice differs when the loop is running: "Published, the running loop moved to this code.". On failure shows `code_error` message or the generic text. Reloads after.
- **`test()`** : POST directly to `/api/game/loops/test` with `gameId`, `loopId` and the editor text only (no graph). The side card says it runs one start and one tick on real data and then undoes every change; the result line says "test run, nothing was saved". On success sets `result`, otherwise shows the error.
- **`remove()`** : closes the confirm dialog, POSTs `delete`, and on OK navigates to the list. On failure nothing is shown (unclear: no message is set when delete is refused).

Render: returns `null` until `loop` and `start` exist. Then:
- Top bar: back link "Loops", a title with a green dot when running, `<name>.luau` and a status text (`notice`, or "Not saved yet" if `changed`), buttons "Save draft" and "Publish".
- `ScriptArea` (from `../../script-area`) with `kind="loop"`. Its `onChange` stores text and graph in the refs, updates `drawing` and sets `changed`. `error` shows `problem` inside the editor, and the same text is also printed in a `codeError` paragraph.
- Side "Run" card: `LoopState` badge, rate chips (`aria-pressed` marks the current rate), a stats list when `loop.stats` exists (Ticks, Average in ms, Memory, Skipped = ticks that were dropped, Errors, "In a month" = `monthlyCost`), last error text, Stop or Start button (Start is disabled when there is no live version; a hint "Publish to start it." shows).
- "Try it" card with "Run one tick" and the result (shows message in `pre` for crashed/timeout/memory, and logs).
- "Versions" card: each version with `timeAgo`, a "Live" tag or a "Go back" button.
- Delete card with `ConfirmDialog` ("It stops at once, its code and every version are gone for good.").

### `page.tsx` — server page of the list route

#### `metadata`
Title "Loops · Ansekai".

#### `Loops({ params })` (private async function)
Awaits `gameId`, calls `getGame(gameId)` from `@/lib/auth` (checks that the logged user owns/can see the game). No game: `redirect("/dashboard")`. Otherwise renders the title "Loops", a subtitle and `<LoopList gameId={game.id} />`.

#### `LoopsPage` (default export)
Wraps `Loops` in `Suspense` with an empty fallback.

### `loop-state.tsx` — shared types and small helpers

No `"use client"`, so it works in both server and client components. Imported by the list and the editor.

#### type `LoopStats`
`ticks`, `skipped`, `errors`, `averageMicros` (average time of a tick in microseconds), `memory` (bytes).

#### type `LoopSummary`
`id`, `name`, `tickRate`, `running`, `liveVersion` (number, or `null` when never published), `lastError` (string or null), `updatedAt`, `stats` (null when not running or no stats yet).

#### type `LoopPlan`
`maxLoops`, `maxTickRate`, `budgetMs` (the plan limits).

#### `LoopState({ loop })`
Small badge. If `lastError` is set: red "Stopped by an error". Else "Running" (with the `loopOn` style), "Draft" (no live version) or "Stopped". Pure display, no side effects.

#### constant `minutesInMonth` = 30 * 24 * 60
43200 minutes; a month is taken as 30 days.

#### `monthlyCost(bytes, dollarsPerMegabyteMinute)`
Returns a string like `$1.23`: megabytes (bytes / 1e6, decimal MB) times minutes in a month times the price, two decimals. It is an estimate "if the memory stayed like this for a whole month". Example: 2,000,000 bytes at 0.00001 gives 2 * 43200 * 0.00001 = `$0.86`.

#### `megabytes(bytes)`
Returns `"<x.x> MB"` with one decimal, using 1e6 (not 1048576).

### `loop-list.tsx` — list of loops, logs and the "New loop" dialog (client component)

#### type `Log`
`{ loop, failed, message, at }` : one log line (a start, stop, error or an `ansekai.log` line from the script).

#### constant `refreshMs` = 2000
#### constant `problems`
Error code to text: `name_taken`, `invalid_name` (names use letters, digits and `_ - . :` only), `invalid_tick_rate`, `too_many_loops` ("A game can have 50 loops."), `too_many_running`, `not_published`, `tick_rate_over_plan`.

#### `LoopList({ gameId })` (exported component)
Called by `Loops` in `page.tsx`. State: `loops` (null while loading), `logs`, `plan`, `price`, `onlyErrors`, `failed` (load error), `name`, `rate`, `pending`, `problem` (inside the dialog), `message` (top error after start/stop). `modal` is a ref to the `<dialog>` element. `shownLogs` = all logs, or only `failed` ones.

Inner functions:
- **`load(signal?)`** : GET `/api/game/loops?id=<gameId>`; throws on a non-OK answer; stores loops, logs, plan, price and clears `failed`.
- **the `useEffect`** : reads once at 0 ms and then every `refreshMs`. An `AbortError` is ignored; other errors set `failed` which shows "Couldn't load the loops. Try again.". Cleanup clears timers and aborts.
- **`switchLoop(loop)`** : POSTs `stop` if running, else `start`, with `gameId` and `loopId`. On failure shows the mapped message. Then reloads. (A fetch network error would be an unhandled rejection since there is no try/catch here: the button uses `void`.)
- **`create(event)`** : form submit. Prevents the default, POSTs `/api/game/loops/create` with the trimmed name, `tickRate` and `source: loopStarter` (the starter code from `@/lib/starter-code`). On success with an `id` it closes the dialog first (the comment says an open modal would keep blocking the next page), clears the name and `router.push`es to the new loop's editor. On failure shows a mapped `problem`.

Render: a plan hint paragraph (how many loops at once, max ticks, `budgetMs` = code time shared by all loops each second, ticks above wait, and that a loop is billed by memory held while running, even when idle); an empty card "No loops yet" with a "+ New loop" button; a grid of loop cards (initial-letter mark coloured by `toneOf(name)`, name, `LoopState`, stats list with Ticks/Average/Memory or the last error, tick rate, "about $X a month", and a Start/Stop button only when `liveVersion` is not null) and a "+ New loop" card; a "Logs" console with All / Errors filter buttons (empty texts: "No errors, nice." or "Starts, stops, errors and ansekai.log lines show up here."); the `<dialog>` form with a Name input (max 64 chars) and a number input for ticks a second (min 1, max `plan.maxTickRate` or 60). Log lines use the array index as key.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `refreshMs` (editor and list) | 2000 | Poll period in ms |
| `rates` | 1, 5, 10, 20, 30, 60 | Tick-rate buttons in the editor |
| fallback max tick rate | 60 | Used when the plan is not yet loaded |
| `minutesInMonth` | 43200 | Month = 30 days, for the cost estimate |
| loop name input `maxLength` | 64 | Name length in the form |
| loops per game | 50 | From the `too_many_loops` text (enforced by the backend) |
| `plan.maxLoops`, `maxTickRate`, `budgetMs` | from backend | Plan limits shown in the hint |
| `dollarsPerMegabyteMinute` | from backend | Price per MB per minute, from `ansekai::usage::kDollarsPerMegabyteMinute` |
| API paths | `/api/game/loops`, `/api/game/loop`, `/api/game/loops/{create,save,publish,rate,start,stop,rollback,delete,test}` | Proxied to the backend by `next.config.ts` |

## Things that bite

- Error codes are matched by string. If the backend adds a new code, add it to `problems` in the right file; both files have their own copy and they differ (the list copy has seven codes, the editor copy has only three: `not_published`, `too_many_running`, `tick_rate_over_plan`).
- Polling replaces `loop` every 2 seconds but must never reset `text`, `drawn` or `start`; only the first load does. Do not move that into `load`.
- `publish` saves first and ignores the save result. If saving failed, publish still goes.
- `test` sends only text, not the graph. A Kumi graph is compiled to source by `ScriptArea`, and `text.current` is that compiled source.
- `remove` shows no error if delete fails.
- `LoopEditor` shows nothing (`null`) until the first load succeeds; a failed load redirects to the list.
- `megabytes` uses 1e6 while memory limits elsewhere may use other units (unclear: not checked in this part).
- The `loop-state.tsx` file has no `"use client"`; keep it free of hooks.
- The editor page does not check game access on the server; it relies on the backend refusing the `/api/game/loop` request.

## How to change it

1. **Add a new tick-rate choice**: add the number to `rates` in `[loopId]/loop-editor.tsx`. The backend must allow it (plan limit); the button is disabled above `plan.maxTickRate`.
2. **Add a new backend error message**: add the code and text to `problems` in `loop-list.tsx` and/or `[loopId]/loop-editor.tsx`.
3. **Add a new action button in the editor** (for example "Duplicate"): add a backend route first, then in `loop-editor.tsx` call `send("duplicate", {}, "Duplicated.")` from a button inside the "Run" card; `send` already handles pending, errors and reload.
4. **Add a stat to the cards**: add the field to `LoopStats` in `loop-state.tsx`, then add a `<div><dt>..</dt><dd>..</dd></div>` in the `loopStats` list in both `loop-list.tsx` and `loop-editor.tsx`.
5. **Change the cost estimate**: edit `monthlyCost` / `minutesInMonth` in `loop-state.tsx`; the price itself comes from the backend.
