# backend-jams — part 1

## Limits and places

#### `lifted(plan, extra)`
A plan with `games.extra_limits` on top: `loops`, `loopTicks`, `roomTicks` and `rooms`, each the higher one of the two. After `until` (seconds since 1970) or with anything it can't read, the plan alone.

#### `plan_of(database, game_id)`
What a game may do: the plan of its account, with the jam it is in. The routes of loops and rooms ask it, `rooms.cpp` calls `lifted` with the row it has anyway.

#### `ANSEKAI_GAME_OF_A_JAM(game)` in `games/games.hpp`
The one piece of SQL that says whether a game is in the place of a running jam. The game limit leaves such a game out of its count and never locks it.

#### `place_of(database, user_id, slug)`
The place of an account in a jam: the jam, and the game in it. Empty when the account isn't in the jam, was taken out or the jam is over. A deleted game leaves the place free. It holds the row of the member, so the admin can't take the account out in between. Only for a transaction that holds the row of the account.

#### `put(database, user_id, jam_id, game_id)`
Takes the game out of the place it is in and puts it into this one. Without a jam it goes back to the plan. It only writes `jam_members`, `settle` gives the limits.

#### `write_limits(database, game_id)`
Writes `extra_limits` of one game from the place it is in. `create_game` calls it, so a new game has its limits from the start, on its node too.

#### `settle(database, user_id = "")`
Writes the limits of the games of one account or of everybody, only where they differ, with the row of the account held, together with `games::apply_game_limit` (a game that left its place counts for the plan again). It raises `account_revision` and sets `users.jams_unsettled`. After the transaction: `games::stop_locked_games`, `loops::apply_plan` and its nodes, and only then the mark goes. An account that still has it is taken again in the next round. `until` is written also for a jam that raises no limit, so its end is seen like any other.

#### `settle_soon()`, `run(stop)`
The thread of the main settles everybody each minute and right after a change of the admin. It also mails before the end: 30 days for who was in the jam for more than 45, 7 for more than two weeks, and 1 for everybody else but those who came on the last day. On a node it calls `end_here(database)`: loops of games whose jam is over go back to the plan, also while the main is away. The mail names the game and says what becomes of it. A change of the end lets the mails go again.

#### `standing_of(database, user_id, plan)`
What the panel hears with the account: how many places it has, those without a game (`jamPlaces`), and `custom`, what stands on the page Plan in place of the plan while a jam runs. The limits in both are what a game there has. A plan without a game limit and with higher limits than the jam gets nothing from it, then `custom` is null.

#### `choice_of(database, user_id, plan, game_id)`
For the settings of a game: `jam`, `jams` to pick from, `planLimits` and `planFull`. `GET /api/game` has it for whoever is signed in to the panel, a program doesn't get it. The main adds it to the answer of a node, which knows no jams.

## Codes

`new_code` makes twelve signs out of 31 that nobody mixes up, `written` puts a dash after every fourth, `same_code` takes small letters, dashes and spaces as somebody types them and compares in constant time. `valid_slug` is the name in the link: small letters, digits and dashes. `path_of` makes `/jam/<name>?code=<code>` and is empty for anything unclean, so nothing else can be followed after a sign in. `lets_in` says whether a code opens the door while pre-registration is on: the jam is open, not over and has a place, and it let fewer people in this way than it has places. `came_in` counts one more after the account was made.

## itch.io

#### `slug_of(page)`, `look(slug)`
The name out of an address of a jam, and what its page says: title and the end of the voting, or of the jam without one. The page starts a script with these facts, there is no API for them. A 403 is `Problem::Blocked`, the route answers 409 `itch_blocked` and the admin types the jam by hand.

## Routes

| Route | Who | What |
|---|---|---|
| `GET /api/jam?slug=` | everybody, 1200 a minute per address | what a jam gives, whether it takes people, its logo and scene, and `members`: how many joined through this server, a number and never who |
| `GET /api/jam/logo?slug=` | everybody, the same count | the bytes of the logo |
| `GET /api/jams/shown` | everybody, the same count | the jams of the landing, six at most, those that take people first |
| `GET /api/jams` | an account | the jams it can join or is in with the game in its place, the limits and the game limit of its plan |
| `POST /api/jams/join` | an account, 10 a minute | `{slug, code}`, answers `joined` with the place, which is still free |
| `POST /api/jams/game` | an account, 10 a minute | `{gameId, slug}`: this game is for this jam. `slug` null puts it back to the plan |
| `POST /api/games` | an account | with `jam` the new game goes into the place of that jam |
| `GET /api/admin/jams`, `POST .../look`, `save`, `logo`, `code`, `delete` | the admin | the jams, their logos and codes |
| `GET /api/admin/jams/members`, `POST .../member` | the admin | who is in, taking out and letting in again |

`POST /api/admin/jams/logo?id=` takes the bytes of a picture, not JSON. An empty body takes the logo away. It stands in `kLargeRequestPaths`, else everything above 16 KB would be refused before it gets here.

`POST /api/jams/game` moves a game from the plan or straight from the place of another jam. A game that was in the place goes back to the plan. When that, or `slug` null, would leave the plan with one game more than it has room for, nothing changes and the answer is 409 `game_limit` with `game`, the one that would have to go back (null when it is the game itself). An account that is above its limit already may still change places, that adds none.

Errors of `POST /api/jams/game`: 400 `invalid_request`, 401 `not_signed_in`, 403 `account_suspended`, 404 `game_not_found`, 404 `unknown_jam` (not in it, or it is over), 409 `game_limit`, 429 `too_many_requests`. Of `POST /api/games` with `jam`: 404 `unknown_jam`, 409 `jam_place_taken`.

Errors of `join`: `unknown_jam`, `jam_closed`, `jam_over`, `jam_full`, `removed`, `wrong_code`, `account_suspended`, `too_many_requests`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| loops, loop ticks, room ticks, rooms | 20, 60, 128, 1000 | the most a jam can give. All 0 is a jam that only gives the extra game |
| places | 1 to 10000 | for each jam |
| `kMaxAbout`, `kMaxLogo` | 300 letters, 400 KB | the line about a jam and its logo |
| `ITCH_URL` | itch.io | the tests have one of their own |

## Things that bite

- A limit only counts where the code asks `plan_of` or `lifted`. `find_plan` alone knows nothing of jams.
- Whoever counts the games of an account against its plan has to use `games::plan_game_count` or `ANSEKAI_GAME_OF_A_JAM`.
- After the end of a jam the main locks what has no room in the plan with its next round, up to a minute later. The limits end at once.
- A room keeps the speed it opened with, also after the end of a jam. The next one has the speed of the plan.
- `itch_accounts`, `jams.itch_jam_id`, `site_settings.itch_client_id` and the itch.io columns of `jam_members` are from 1.24.0, where people signed in with itch.io. Nothing reads them any more, they stay for a way back to that version. `itch_jam_id` goes when the page of the jam changes. `way` is `code` for everybody who joins now, older rows may have `game`.
- An older node doesn't know `jamGames`: add jams once every server runs this version.
