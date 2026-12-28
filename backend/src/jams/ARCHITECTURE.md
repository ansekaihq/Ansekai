# jams: architecture

Detailed per-symbol docs: [guide/en/backend-jams/part-1.md](../../../guide/en/backend-jams/part-1.md). Index: [README](../../../guide/en/backend-jams/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## What it is

Game jams this server helps. The admin makes a jam on the main, a participant joins it in the panel, and gets a place for one more game until the jam is over. The game in that place has the limits of the jam. The plan of the account and all its other games stay as they are, and nothing is sold.

## Parts

- `jams.cpp`: a plan with what the jam of a game adds (`lifted`, `plan_of`), the places (`place_of`, `put`), codes, `settle` (writes what every game gets), `run` (on the main: ends jams, mails before the end; on a node: `end_here`).
- `itch.cpp`: everything that is asked of itch.io: the page of a jam, its list of submitted games, the sign in.
- `routes.cpp`: the routes of the public page, of accounts and of the admin, and what the panel hears about an account (`standing_of`) and a game (`choice_of`).

Outside: `loops` and `rooms` ask `plan_of` or `lifted` in place of the bare plan, `games/games.cpp` leaves the games of jams out of the game limit and makes a game right into a place, `network/homes.cpp` takes `games.extra_limits` to the nodes and adds the jams to the settings of a game that lives on one, `auth/routes.cpp` asks `lets_in` while pre-registration is on.

## Data flow

```
join (code, or a game in the list of itch.io)
   -> jam_members: a free place, one for each jam the account is in
POST /api/games {jam}, or POST /api/jams/game {gameId, slug} -> jam_members.game_id
   -> settle(user): games.extra_limits = the limits of that jam + the second it ends
        -> account_revision + 1 -> enforce_game_limit, loops::apply_plan, homes::push_user -> the same column on the nodes
rooms and loops -> plan_of(game) -> lifted(plan, extra_limits): the higher one of each limit, none after the end
run(): every minute, and right after a change of the admin -> settle(every game whose limits differ) -> mails 30, 7 or 1 days before the end
       on a node: end_here(games whose jam is over) -> loops::apply_plan -> no extra limits
```

```
GET /api/itch/start -> cookie (state, verifier, account, jam) -> itch.io -> GET /api/itch/callback
   -> the code and the verifier for a token -> who it is -> itch_accounts. The token isn't kept
```

## State

- PostgreSQL: `users.jams_unsettled`, `jams`, `jam_members` with the game in each place, `itch_accounts`, `games.extra_limits`, `site_settings.itch_client_id`. A node only has `games.extra_limits`.
- Memory: the lists of submitted games, for two minutes, and an hour longer while itch.io doesn't answer.

## Threads and locks

- `run` has a thread of its own on every server and only works on the main.
- One request reads a list of itch.io, without holding the mutex. Others who ask meanwhile get the list from before, or hear that it can't be told right now: nobody waits for itch.io on a thread of the requests. After a request that failed nobody asks again for 30 seconds.
- An account joins with the row of the jam held, two who want the last seat come one after the other.
- Which game is in a place changes with the row of the account held, the same one the game limit takes. Two requests can't fill one place twice or leave the plan with a game too many. `jam_members_game` keeps a game in one place at most.

## Failure and recovery

- `settle` compares and writes only what differs, so it can run at any time and again. It goes from account to account, and one that fails doesn't keep the others from their limits. The limits and the locks of the game limit are one transaction, and it sets `users.jams_unsettled`: the mark goes after loops, clients and other servers followed, so a stop in between is no loss. A node that was away gets the account with the next delivery. A node says that it took the limits, one of an older version doesn't and gets the account again until it is updated.
- A node whose main is away ends the limits by itself: the end stands beside them. New loops and rooms have the plan at once, loops that run hear it within a minute.
- After the end the game counts for the plan again. Without room there it is locked like any game above the limit: the ones the owner picked and the oldest stay open, nothing is deleted.
- itch.io keeps some servers off its pages with a 403, mostly those in data centers. The part for programs, where people sign in, stays open. The admin then types the jam by hand and leaves its address in: `itch_jam_id` is 0, people still sign in there, and only the code lets them in (`byGame` is false). The next save that can read the page finds the number.
- itch.io that doesn't answer: a code still works, joining without one says so, and no jam of itch.io can be added.

## Security boundaries

- The code of a jam is only in answers for the admin. It is compared in constant time, and an account has ten tries a minute.
- The sign in with itch.io uses PKCE and a state, only the browser and the account that started it finish it. It asks for `profile:me` alone.
- One itch.io account belongs to one account here and joins a jam once, also when it is linked to another account later.
- Only the name of a jam out of an address goes to itch.io, never an address the admin typed. Redirects aren't followed and answers have a size.
- After a sign in only the path of a jam with a clean name and code is followed.
- With pre-registration on, the code of a jam that still has a place makes an account at once. `jams.let_in` counts them, at most as many as the jam has places. A new code starts over, the admin sees when the link is used up.
- The logo is a PNG, JPEG or WebP up to 400 KB, told by its bytes. It is sent with `nosniff` and a policy that lets nothing in it run.
- Of a scene only its name is kept, letters, digits and dashes. The pictures are files of the web app.
- The admin routes answer 404 to everybody else.

## Tests

`backend/tests/e2e/jams.py` with an itch.io of its own: `test_jams`, `test_jam_places`, `test_jam_sign_up`, `test_jam_nodes`.

## How to add or change

- **Another limit:** a column in a new migration, `settle`, `lifted`, `limits_of` and the checks of `save` in `routes.cpp`, and `JamLimits` in `frontend/src/lib/jams.ts`. The code that enforces it has to ask `plan_of`.
- **Another site with jams:** a file beside `itch.cpp`, and a way in `join`.
