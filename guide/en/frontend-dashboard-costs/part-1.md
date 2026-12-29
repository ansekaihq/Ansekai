# frontend-dashboard-costs — part 1: the page Costs

## How it works from start to finish

```
GET /dashboard/costs                         GET /dashboard/games/<id>/settings?tab=costs
   AllCosts (server): getCurrentUser + getCosts     GameCosts (server): getCosts
        |  no user: /login, plan unlimited: /dashboard      |
        +-------------------> CostsView <-------------------+  (with only=<id>)
                                 |
   pick a month -> fetch /api/costs?month=2026-11 -> the new answer takes the place of the old one
   pick a game, switch a service -> no request, the answer has every game, day and service
```

## Files

### `Ansekai/frontend/src/app/dashboard/costs/page.tsx`

`AllCosts` asks for the user and the costs at the same time. A server that lifted every limit has nothing to show and sends the reader to `/dashboard`, the menu doesn't have the link there either. Without an answer it says that the costs can't be shown right now. `CostsPage` shows "Adding up your games…" when it takes longer than half a second, which only a server far away does.

### `Ansekai/frontend/src/lib/costs.ts`

- `Costs`, `CostsGame`, `Services`: the answer of `GET /api/costs`. `days` of a game holds the day and then the dollars in the order of `dated`.
- `services`: id, name and color of each service. `dated` is the first six, the ones that have days. `mails` are the mails from an address of Ansekai, a server of an older version sends none. Their order is the order of the server.
- `costOf`, `sumOf`: the dollars of a service of a game, and a sum.
- `usd`: `$1,234.50`, and `< $0.01` for what is not nothing but less than a cent.
- `monthName`, `monthOnly`: "December 2026" and "December", in UTC.
- `factsOf(services, id)`: what a card shows of a service, as `what`, `dollars`, `used` and `price`. The prices are written out here: change them together with `usage.hpp`.

### `Ansekai/frontend/src/components/costs/costs-view.tsx`

`CostsView({ initial, only })` holds everything that is picked: the answer (`costs`), the game (`picked`), the services that are off (`off`) and whether all games are shown (`more`). With `only` it stands in the settings of a game: no title, no picker of games, no way back.

- `look(month)` asks for another month. Only the last question counts (`asked`). When it fails, what is there stays and a line says why.
- `toggle(service)` switches a service in the chart, the sum and the list. One always stays on.
- `change(next)` shows a game or all games. The badge of the row is copied, the copy lies over the page and flies to the badge of the heading, or back to its row. The place it flies to is measured while `data-calm` holds every animation, so it is where the badge will really stand. The real ones are hidden until it lands. Pressing again on the way ends the flight at once. Who asked the system for less motion sees the change without any.
- `GameUse` are the cards of a game, the dearest first.
- `place` is the line below a name: the region, that it doesn't answer, or that the game is deleted.

The estimate of a game or of some services is its part of the estimate of the whole, by its part of the sum.

### `Ansekai/frontend/src/components/costs/costs-plot.tsx`

`CostsPlot` gets a row of dollars for each day and moves to it: columns grow or shrink for 520 ms, each 9 ms after the one before, and the sum counts along. `shown` remembers where the last movement stopped, so a new one starts from there. The axis never ends below the highest column on the way. A column is rounded at its top only, with a gap between services. Pointing at a day or tapping it shows what each service cost.

### `Ansekai/frontend/src/components/costs/costs-picker.tsx`

`CostsPicker` is a button with a list below it. With `find` the list has a search, where Enter takes the first one. The arrow keys move, Escape and a press outside close it.

### Icons and styles

`costs-icon.tsx` has the icon of each service and of the buttons. `costs.module.css` asks for the width of its own place and not of the screen (`@container`), because beside the menu of a game there is less room.

## Things that bite

- `[data-badge]`, `[data-row]` and `h2` are how `change` finds what flies. A badge without them doesn't.
- The font of a badge must be the same everywhere, otherwise it jumps when the copy goes.
- Nothing above the list may change its height while the sum counts, the flight would end beside its place.
- The colors were checked for people who see some of them alike. A new service needs one that was checked with the others.

## How to change it

- **New service:** `services` and `Services` in `lib/costs.ts` (inside `dated` when the server sends days of it), `factsOf`, an icon; on the server `services_json` and `days` in `costs.cpp`.
- **New price:** `factsOf`, next to the constant in `usage.hpp`.
- **More months:** `kMonths` in `costs.cpp`.
