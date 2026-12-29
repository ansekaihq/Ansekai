# backend-jams: module index

## What this module is

Ansekai is a game backend. This module lets its owner help **game jams**: whoever takes part in one gets a place for one more game until it is over, and the game in it has the limits of the jam, for example five loops and rooms with 32 ticks a second on the free plan. The plan itself doesn't change. The admin adds and changes jams in the panel, nothing is written into the code for one jam.

Words: "main" is the server with the accounts, a "node" runs games in another region. A "loop" is a script on a timer, a "room" a live play session. itch.io is the site where many jams take place.

## Files

| File | What it holds | Where |
|---|---|---|
| `include/ansekai/jams/jams.hpp`, `src/jams/jams.cpp` | places, limits on top of a plan, `settle`, the thread of the main | [jams](part-1.md#limits-and-places) |
| `include/ansekai/jams/codes.hpp` | the code of a jam and its name in a link | [codes](part-1.md#codes) |
| `include/ansekai/jams/gifts.hpp`, `src/jams/gifts.cpp` | gifts for the people of a jam: a plan or balance, and how they go out | [gifts](part-1.md#gifts) |
| `include/ansekai/jams/itch.hpp`, `src/jams/itch.cpp` | what itch.io is asked | [itch](part-1.md#itchio) |
| `src/jams/routes.cpp` | the routes | [routes](part-1.md#routes) |

Design: [ARCHITECTURE.md](../../../backend/src/jams/ARCHITECTURE.md). Tables: `202_jams.sql` and `207_jam_gifts.sql` in [backend-migrations](../backend-migrations/README.md).

## Key concepts

- **Place**: every running jam an account is in gives it one, for one game. Which game is up to its owner, when making it or later in its settings. That game doesn't count against the plan.
- **Extra limits**: `games.extra_limits`, what the jam of a game adds, with the second it ends. Rooms and loops take the higher one of the plan and this. Limits of several jams are never put together.
- **Settle**: compare what every game should have with what it has, and write only the difference.
- **Way in**: the code of the jam. It is in the link the host puts on the page of the jam, and the places say how many come in at most. Who makes a new account with it is in the jam at once, who has one presses Join.
- **Gift**: a plan for some months or balance for the people of a jam. The request writes it down, the thread hands it out, and a source for each gift and account makes sure that nobody gets it twice.
