# Architecture: dashboard/costs

Folders: `frontend/src/app/dashboard/costs` (the page) and `frontend/src/components/costs` (the screen, also in the settings of a game). Detailed notes: [part-1.md](../../../../../guide/en/frontend-dashboard-costs/part-1.md). Index: [README](../../../../../guide/en/frontend-dashboard-costs/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## Parts and how they talk

```
page.tsx (server) ----------+
settings/page.tsx (server) -+--> getCosts() --> GET /api/costs
                            v
                        CostsView (browser) --> CostsPicker (games, months)
                            |               --> CostsPlot   (sum, columns, one frame at a time)
                            +-- fetch /api/costs?month= when another month is picked
lib/costs.ts: types, services with colors, texts
```

## State and where it lives

- The answer of the server is the only data: every game, day and service of one month. Picking a game or a service asks nothing.
- React state in the browser: the answer, the picked game, the services that are off, the open list. Nothing is written to the address or to storage.
- The movement of the chart lives inside `CostsPlot`, so the list and the cards don't draw again with each frame.

## Failure and recovery

- No answer on the first load: a line instead of the screen. No answer for another month: the old month stays and a line says why.
- A region that doesn't answer: named above the chart, with **Try again**.
- Use without a day: a line below the chart.
- Payments off: a card says that nothing is charged, in the place of what is left of the plan.

## Security boundaries

The server decides whose games these are. The page shows numbers and names as text and sends nothing but the month.

## Performance limits

One request for each month that is opened, at most 60 a minute. The chart has at most 31 columns of 5 pieces. With more than six games the list shows six and a button for the rest.

## Tests

The server side is in `backend/tests/e2e/usage.py` (`test_costs`, `test_costs_nodes`). There is no test of the page itself in this repository.

## How to add or change

See the end of [part-1.md](../../../../../guide/en/frontend-dashboard-costs/part-1.md).
