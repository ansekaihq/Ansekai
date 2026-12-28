-- Plans and billing: the page Costs
UPDATE docs SET body = replace(body, $old$The estimate counts every game on every server and leaves the plan itself out.
$old$,
$new$The estimate counts every game on every server and leaves the plan itself out.

## Costs

**Costs** in the menu shows where the money goes: a column for each day of the month, what each service cost and what each game cost. Press a service to take it out of the chart or put it back, press a game to see what it used, with the amount and the price of everything. The tab **Costs** in the settings of a game shows the same for that game alone.

| Service | What counts |
| --- | --- |
| Rooms, Loops | Ticks, the CPU time of your code and the memory it held |
| Plugins | Runs above the plan, CPU time and memory |
| Realtime Database | What players were sent and what was written, also by the Cache and Content |
| File downloads | What players downloaded |

You can look back twelve months. A day begins at midnight UTC. Use from before days were counted stands in the month and has no column, and its rooms and loops are one number. The runs of a plan pay for the first runs of the month, whichever game made them: the day they are used up, each game pays its share of what is above. When a region doesn't answer, the page says which one, and what its games cost is missing until it is back.

The page only shows. What is charged is counted by month like before.
$new$) WHERE slug = 'plans-and-billing';
