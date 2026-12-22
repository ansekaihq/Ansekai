# frontend-dashboard-game-loops

Turkish version: [../../tr/frontend-dashboard-game-loops/README.md](../../tr/frontend-dashboard-game-loops/README.md)

## What this module is

**Ansekai** is a game backend: a developer makes a **game** (one project) and Ansekai runs the server side for it. The backend is a C++ program built on **Tsunagi**, the io_uring network engine. The central server is called **main**. Other servers that run game work are called **nodes**.

A **loop** is a piece of **Luau** code (Luau is a small scripting language). The server runs its `tick` function again and again at a fixed speed, the **tick rate** (ticks per second). Loops are for worlds, bosses and anything that moves by itself. The code can also be drawn as a graph in **Kumi**, the visual scripting of Ansekai. The graph is compiled into Luau.

This module is only the **browser side** of loops. It is two screens of the game dashboard (a Next.js / React app, App Router):

- `/dashboard/games/<gameId>/loops`: the list of loops, plus a log console and a "New loop" dialog.
- `/dashboard/games/<gameId>/loops/<loopId>`: the editor of one loop (code, publish, start, stop, test, versions, delete).

Code folder: [frontend/src/app/dashboard/games/[gameId]/loops](../../../frontend/src/app/dashboard/games/%5BgameId%5D/loops/)

There is no backend logic here. The pages call HTTP routes under `/api/game/...`. A rewrite in `next.config.ts` forwards `/api/:path*` to the backend, so there are no Next.js API files for loops. The real work is in `Ansekai/backend/src/loops/loops.cpp` (see [backend-loops](../backend-loops/README.md)).

## Where it sits

```
Browser (developer)
   |  opens /dashboard/games/<gameId>/loops[/<loopId>]
   v
This module (Next.js pages)
   |-- calls  getGame()            (@/lib/auth, server side, list page only)
   |-- uses   ScriptArea           (../script-area.tsx, code / Kumi editor)
   |-- uses   loopStarter          (@/lib/starter-code)
   |-- uses   timeAgo, toneOf      (@/lib/format), ConfirmDialog
   |-- uses   game.module.css      (../game.module.css)
   |-- fetch  /api/game/loops, /api/game/loop, /api/game/loops/<action>
   v
Backend (main): loops.cpp  ->  runs the Luau loops
```

Who calls this module: the Next.js router, when the user opens one of the two URLs. The game menu (`lib/modules.ts`, entry `loops`, path `/loops`) links to the list.

## Files

| File | What it holds | Where to read |
|---|---|---|
| `page.tsx` | Server page of the list: title, `getGame` check, renders `LoopList` | [part-1](part-1.md#pagetsx--server-page-of-the-list-route) |
| `loop-list.tsx` | `LoopList`: cards, start/stop, logs, "New loop" dialog, 2 s polling | [part-1](part-1.md#loop-listtsx--list-of-loops-logs-and-the-new-loop-dialog-client-component) |
| `loop-state.tsx` | Types `LoopStats`, `LoopSummary`, `LoopPlan`; `LoopState` badge; `monthlyCost`; `megabytes` | [part-1](part-1.md#loop-statetsx--shared-types-and-small-helpers) |
| `[loopId]/page.tsx` | Server page of the editor route, renders `LoopEditor` | [part-1](part-1.md#loopidpagetsx--server-page-of-the-editor-route) |
| `[loopId]/loop-editor.tsx` | `LoopEditor`: save, publish, test, rate, start, stop, rollback, delete | [part-1](part-1.md#loopidloop-editortsx--the-editor-for-one-loop-client-component) |

Other anchors in part 1: [constants and limits](part-1.md#settings-constants-and-limits), [things that bite](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it). The architecture view is in [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/loops/ARCHITECTURE.md).

## Key concepts

- **Draft and live version.** Saving keeps a draft. **Publish** makes a numbered version, the "live version". Only a published loop can start.
- **Start / stop.** The server runs the live version at the chosen tick rate. Publishing again while running moves the running loop to the new code.
- **Rollback ("Go back").** Makes an old version live again.
- **Plan limits.** `maxLoops`, `maxTickRate`, `budgetMs` (code time shared by all loops each second). They come from the backend.
- **Cost.** A loop is billed by the memory it holds while running. `monthlyCost` turns bytes into a dollar estimate for a 30 day month.
- **Polling.** Both screens ask the server every 2 seconds (`refreshMs`) so the numbers move without reload.
- **Test run.** "Run one tick" runs one start and one tick on real data and undoes every change.
- **Error codes.** The backend answers with short codes (`not_published`, ...). The pages map them to texts in a `problems` table. Each file has its own copy.

## Reading order for a newcomer

1. This README.
2. [part-1: What this part is and How it works](part-1.md#what-this-part-is) for the big picture.
3. `loop-state.tsx` (small, shared types and helpers).
4. `page.tsx` then `loop-list.tsx` (the list screen).
5. `[loopId]/page.tsx` then `[loopId]/loop-editor.tsx` (the editor, the biggest file).
6. [Things that bite](part-1.md#things-that-bite) and the recipes in [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/loops/ARCHITECTURE.md).
