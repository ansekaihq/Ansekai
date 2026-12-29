# frontend-dashboard-costs: module index

## What this module is

Ansekai is a game backend, its web panel is a Next.js app in `Ansekai/frontend`. This module is the page **Costs** (`/dashboard/costs`) and the tab **Costs** in the settings of a game. Both show the same screen: how much money a month took, on which day, for which service and for which game.

It only shows. What is charged is on the pages Plan and Balance, see [frontend-dashboard-balance](../frontend-dashboard-balance/README.md).

## Files

| File | What it holds | Where |
|---|---|---|
| `src/app/dashboard/costs/page.tsx` | the page: who may see it, the first answer of the server | [page](part-1.md#ansekaifrontendsrcappdashboardcostspagetsx) |
| `src/components/costs/costs-view.tsx` | the screen: what is picked, the services, the list of games, the cards of one game, the badge that flies | [view](part-1.md#ansekaifrontendsrccomponentscostscosts-viewtsx) |
| `src/components/costs/costs-plot.tsx` | the sum and the columns, and how they move | [plot](part-1.md#ansekaifrontendsrccomponentscostscosts-plottsx) |
| `src/components/costs/costs-picker.tsx` | the button with a list, for games (with a search) and months | [picker](part-1.md#ansekaifrontendsrccomponentscostscosts-pickertsx) |
| `src/components/costs/costs-icon.tsx`, `costs.module.css` | icons and looks | [the rest](part-1.md#icons-and-styles) |
| `src/lib/costs.ts` | types, services, texts | [costs.ts](part-1.md#ansekaifrontendsrclibcoststs) |

The server side is `backend/src/usage/costs.cpp`, see [backend-usage](../backend-usage/README.md). Design: [ARCHITECTURE.md](../../../frontend/src/app/dashboard/costs/ARCHITECTURE.md).

## Key concepts

- **Service**: Rooms, Plugins, Realtime Database (the Cache and Content count here too), File downloads, Loops, Mails (only those from an address of Ansekai, mails over an own account cost nothing here). Each keeps its color everywhere.
- **Loops and rooms**: use from before the two were counted apart. It shows only when there is some.
- **Undated**: use from before days were counted. It is in the sum and has no column, a line below the chart says how much.
- **Silent region**: a server that didn't answer. The page names it and offers to try again.
- **Free**: payments are off on this server, the page says that nothing is charged.
