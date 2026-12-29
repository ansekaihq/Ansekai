# jams: architecture

Detailed per-symbol docs: [guide/en/backend-jams/part-1.md](../../../guide/en/backend-jams/part-1.md). Index: [README](../../../guide/en/backend-jams/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## What it is

Game jams this server helps. The admin makes a jam on the main, a participant joins it in the panel, and gets a place for one more game until the jam is over. The game in that place has the limits of the jam. The plan of the account and all its other games stay as they are, and nothing is sold.

## Parts

- `jams.cpp`: a plan with what the jam of a game adds (`lifted`, `plan_of`), the places (`opened_by`, `enter`, `place_of`, `put`), codes, `settle` (writes what every game gets), `run` (on the main: ends jams, mails before the end, hands out gifts; on a node: `end_here`).
- `gifts.cpp`: what the admin gives the people of a jam, a plan for some months or balance: its routes, and `work`, which hands it out.
- `itch.cpp`: reads the page of a jam on itch.io, so the admin doesn't type its name and end.
- `routes.cpp`: the routes of the public page, of accounts and of the admin, and what the panel hears about an account (`standing_of`) and a game (`choice_of`).

Outside: `loops` and `rooms` ask `plan_of` or `lifted` in place of the bare plan, `games/games.cpp` leaves the games of jams out of the game limit and makes a game right into a place, `network/homes.cpp` takes `games.extra_limits` to the nodes and adds the jams to the settings of a game that lives on one, `auth/routes.cpp` puts whoever signs up with the code into the jam at once (`opened_by`, `enter`), `billing` gives the plans and the balance (`give_plan`, `give_balance`).

## Data flow

```
join (the code of the jam), or a sign up with the link: the account and its place in one transaction
   -> enter: jam_members, a free place, one for each jam the account is in
POST /api/games {jam}, or POST /api/jams/game {gameId, slug} -> jam_members.game_id
   -> settle(user): games.extra_limits = the limits of that jam + the second it ends
        -> account_revision + 1 -> enforce_game_limit, loops::apply_plan, homes::push_user -> the same column on the nodes
rooms and loops -> plan_of(game) -> lifted(plan, extra_limits): the higher one of each limit, none after the end
run(): every minute, and right after a change of the admin -> settle(every game whose limits differ) -> mails 30, 7 or 1 days before the end -> gifts::work
       on a node: end_here(games whose jam is over) -> loops::apply_plan -> no extra limits
POST /api/admin/jams/gift -> jam_gifts, nothing else in the request
gifts::work: 50 people of each gift that is due, then the limits have their turn again
   -> billing::give_plan / give_balance with the source jam:<gift>:<account>, once for each
   -> jam_gift_people (what became of it) and the mail jam_gift, one transaction
   -> done_at once nobody is left
```

## State

- PostgreSQL: `users.jams_unsettled`, `jams`, `jam_members` with the game in each place, `jam_gifts`, `jam_gift_people`, `games.extra_limits`. A node only has `games.extra_limits`.

## Threads and locks

- `run` has a thread of its own on every server and only works on the main.
- An account joins with the row of the jam held, two who want the last seat come one after the other. A sign up with the code holds it from the look at the places until the account and its place are both written.
- Gifts go out on the thread of `run`, never in a request. A gift can be cancelled until `begun_at` is set, one statement decides which of the two comes first.
- Which game is in a place changes with the row of the account held, the same one the game limit takes. Two requests can't fill one place twice or leave the plan with a game too many. `jam_members_game` keeps a game in one place at most.

## Failure and recovery

- `settle` compares and writes only what differs, so it can run at any time and again. It goes from account to account, and one that fails doesn't keep the others from their limits. The limits and the locks of the game limit are one transaction, and it sets `users.jams_unsettled`: the mark goes after loops, clients and other servers followed, so a stop in between is no loss. A node that was away gets the account with the next delivery. A node says that it took the limits, one of an older version doesn't and gets the account again until it is updated.
- A node whose main is away ends the limits by itself: the end stands beside them. New loops and rooms have the plan at once, loops that run hear it within a minute.
- After the end the game counts for the plan again. Without room there it is locked like any game above the limit: the ones the owner picked and the oldest stay open, nothing is deleted.
- A gift is given once, also when the server stops in the middle. `plan_gifts.source` and `balance_entries.source` name gift and account and are unique: the next round asks billing again, hears that it is there, and writes the rest. The mail waits in the database in the same transaction as the outcome.
- One person whose gift fails keeps nobody else back. It is tried five times, a minute apart, then it stands in the list as failed and the gift is done.
- A gift of balance waits while payments are off: a balance belongs to the environment that runs.
- itch.io keeps some servers off its pages with a 403, mostly those in data centers. The admin then types the jam by hand and leaves its address in. Saving a jam and joining one never ask itch.io, so neither waits for it.

## Security boundaries

- The code of a jam is only in answers for the admin. It is compared in constant time, and an account has ten tries a minute.
- Only the name of a jam out of an address goes to itch.io, never an address the admin typed. Redirects aren't followed and answers have a size.
- After a sign in only the path of a jam with a clean name and code is followed.
- With pre-registration on, the code of a jam makes an account as long as the jam has a free place, and the account takes that place at once. So the places are the most accounts it makes, also when many come at the same moment.
- A gift is checked field by field: a plan above Solo and 1 to 24 months, or 1 to 1000 dollars. The same gift twice within a minute is refused, an answer that got lost makes nobody give it twice. Banned accounts and people taken out of the jam get nothing.
- The logo is a PNG, JPEG or WebP up to 400 KB, told by its bytes. It is sent with `nosniff` and a policy that lets nothing in it run.
- Of a scene only its name is kept, letters, digits and dashes. The pictures are files of the web app.
- The admin routes answer 404 to everybody else.

## Tests

`backend/tests/e2e/jams.py` with an itch.io of its own: `test_jams`, `test_jam_places`, `test_jam_sign_up`, `test_jam_gifts`, `test_jam_nodes`.

## How to add or change

- **Another limit:** a column in a new migration, `settle`, `lifted`, `limits_of` and the checks of `save` in `routes.cpp`, and `JamLimits` in `frontend/src/lib/jams.ts`. The code that enforces it has to ask `plan_of`.
- **Another kind of gift:** a column in `jam_gifts`, the check of `add` and a branch of `give` in `gifts.cpp`, a function that gives it once for a source, the mail `jam_gift`, and `jam-give.tsx` and `jam-gifts.tsx` in the admin.
