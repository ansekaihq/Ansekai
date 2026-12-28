# frontend-jams: module index

## What this module is

Ansekai is a game backend, its web panel is a Next.js app in `Ansekai/frontend`. This module is everything a person sees of the **game jams** this server helps: the section on the landing, the page of a jam, the page **Game jams** in the panel, the jams below the plans on the page Plan, and the page **Game Jams** of the admin.

A game jam is an event where people make a game in a limited time. Whoever takes part in one of these gets one more game until it is over, and that game has higher limits than the plan. The server side is [backend-jams](../backend-jams/README.md).

## Files

| File | What it holds | Where |
|---|---|---|
| `src/components/jams/strips.tsx`, `.module.css` | places beside each other as strips that open, for the landing and the page Plan | [strips](part-1.md#strips) |
| `src/components/site/jam-cards.tsx`, `.module.css` | the section of the landing | [landing](part-1.md#the-strips-on-the-landing) |
| `src/app/jam/[slug]/page.tsx`, `jam.module.css` | the page of one jam, for everybody | [page](part-1.md#the-page-of-a-jam) |
| `src/lib/jam-scenes.ts`, `public/jams/` | the twenty pictures and their colors | [pictures](part-1.md#pictures) |
| `src/app/dashboard/jams/page.tsx`, `src/components/jams/*` | the page Game Jams of the panel | [panel](part-1.md#game-jams-in-the-panel) |
| `src/components/jams/jam-choice.tsx`, `src/app/dashboard/games/[gameId]/settings/game-jam.tsx` | which jam a game is for: in the window for a new game and in the settings of a game | [choice](part-1.md#which-jam-a-game-is-for) |
| `src/app/dashboard/plans/plan-jams.tsx` | the jams of an account, below the plans | [Plan](part-1.md#the-jams-on-the-page-plan) |
| `src/app/[admin]/jams.tsx`, `jam-*.tsx`, `jam-tools.ts`, `copy-button.tsx` | the page of the admin | [admin](part-1.md#the-page-of-the-admin) |
| `src/lib/jams.ts` | types, shapes of names and codes, texts | [jams.ts](part-1.md#libjamsts) |

Design: [ARCHITECTURE.md](../../../frontend/src/app/dashboard/jams/ARCHITECTURE.md).

## Key concepts

- **Strip**: a jam on the landing. One is open and wide, the others are narrow and show the name and the first thing they give.
- **Scene**: the picture of a jam with three colors: `sky` until it is loaded, `deep` for text, `middle` for the part a narrow place shows.
- **Shown**: a switch of the admin. Only those jams stand on the landing, six at most.
- **Place**: what a jam gives, room for one game beside those of the plan. Only the game in it has the limits of the jam. Who is in three jams has three places.
- **Current plan**: while a jam runs, the page Plan names it under its own name below the plans, and that one says "Current plan". The answer of the server calls all of it `custom`.
- **Stage**: the jam that stands large on the page Game Jams, the others wait below it as pictures.
- **Code**: opens a jam. It is in the link the host puts on the page of the jam. Here only the field of whoever came with that link shows it, and the page of the admin.
