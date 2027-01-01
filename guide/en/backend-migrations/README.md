# backend-migrations: module index

## What this module is

Ansekai is the game backend of this project (accounts, games, modules, rooms, billing, a docs site). It keeps its data in two databases:

- **PostgreSQL** holds almost everything.
- **ScyllaDB** (a Cassandra-compatible database) holds usage numbers and logs that many servers write.

This module is not C++ logic. It is the list of SQL and CQL files that build and change the shape of those databases, plus two tiny runners that apply them at server start:

- `ansekai::db::run_migrations` in `backend/src/db/migrations.cpp` (PostgreSQL, folder `backend/migrations`).
- `apply_schema` in `backend/src/scylla/scylla.cpp` (ScyllaDB, folder `backend/cql`).

A **migration** is one numbered `.sql` file, for example `128_content.sql`. It runs once per database, in the order of the file names. About a third of them do not change the schema at all. They edit pages of the docs site, because the docs live in the table `docs`.

Words used in this module: a **main** is the one server that owns the network of servers; a **node** is a server that joined a main; a **home** is the server that holds a game for its whole life; a **module** (of a game) is a feature like Player Data or Files; a **room** is a short server-side match; a **plugin** and a **loop** are Luau code run by the server; **Kumi** is the visual editor that makes Luau; **Kura** is the object store; **Tsunagi** is the io_uring network engine.

## Where it sits in the system

```
main.cpp (start)
   |-- ansekai::db::run_migrations(thread_connection(), ".../migrations")   -> PostgreSQL
   |-- ansekai::scylla::start(config, ".../cql")  -> background thread -> apply_schema -> ScyllaDB
   v
every other module (auth, billing, rooms, storage, content, worlds, network ...)
   reads and writes the tables these files made
```

- Who calls it: only `backend/src/main.cpp`, once at start. `deploy/release.sh` copies the `migrations`, `cql` and `mail` folders into a release package.
- What it calls: `Database::query` and `Database::execute` (PostgreSQL) and the Cassandra driver (Scylla).
- Who depends on it: all modules. A column that code uses must exist in some migration.

## File to part table

All paths are relative to this folder. Every migration has one short entry in a part file under the heading "Files".

| File or group | What it holds | Where |
| --- | --- | --- |
| `backend/cql/001_usage.cql` to `004_signed.cql` | Scylla tables: per-node usage, game logs, compute use, signed usage | [part-1, Files](part-1.md#files) |
| `001` to `014` | Accounts, games, game modules, transport settings, tokens, Player Data, Realtime Database, storage counters | [part-1, Files](part-1.md#files) |
| `015` to `022` | Plugins, loops, exclusive connections, Files (Storage), plugin settings | [part-1, Files](part-1.md#files) |
| `023` to `036` | Site settings, main/node network, gossip, regions, tickets, certificates, deleted games, guests | [part-1, Files](part-1.md#files) |
| `037` to `041` | Rooms, room logs, room connections, room network, invites | [part-1, Files](part-1.md#files) |
| `042` to `077` (many `*_docs.sql`) | Docs table, pre-registration, mail outbox, WebTransport, status page, rename to Ansekai, Kumi, email codes, deploy keys | [part-1, Files](part-1.md#files) |
| `078` to `101`, `116` to `127` | Billing (Paddle), overage, balance, notifications, revenue, OAuth, second factor, metrics, operations, plan requests | [part-1, Files](part-1.md#files) |
| `102` to `115` | SDK defaults, guest cleanup, rollouts, Google players, docs | [part-1, Files](part-1.md#files) |
| `128` to `134` | Content module (texts, config, versions, bundles) and its docs | [part-2, Files](part-2.md#files) |
| `135` to `138` | Per-member keys, forgetting a member, room home | [part-2, Files](part-2.md#files) |
| `139` to `144` | Plan history, trials, prices, Content storage counting, login devices | [part-2, Files](part-2.md#files) |
| `145` to `149`, `154`, `162` to `164` | Docs and SDK tag updates | [part-2, Files](part-2.md#files) |
| `165`, `166` | Redirect addresses of OAuth programs, codes of an email, order of mails, used Google tokens | [part-2, Files](part-2.md#files) |
| `167` to `170` | What purged games left behind, the limits, the life of connections and the time of a game on the server in the docs | [part-2, Files](part-2.md#files) |
| `171` | The shape and the speed of synced prefabs on a room template | [part-2, Files](part-2.md#files) |
| `172` | What a month used above the plan under a limit that was lowered later | [part-2, Files](part-2.md#files) |
| `173`, `174` | Join codes, forgotten keys, the login of ScyllaDB, the docs of the network | [part-2, Files](part-2.md#files) |
| `175` | The number a server says it is alive with | [Part-2, Files](part-2.md#files) |
| `176` | The pages about deleted files, big sums, rooms whose home is away and calls between servers | [Part-2, Files](part-2.md#files) |
| `177` | Counters by statement, sizes in the trash | [Part-2, Files](part-2.md#files) |
| `178` | One number that ends everything that opens an account | [Part-2, Files](part-2.md#files) |
| `179` | Use while payments are off is free | [Part-2, Files](part-2.md#files) |
| `180`, `181`, `182` | The pages about rooms that code opens or that run elsewhere, about limits, and about the parts of the cache | [Part-2, Files](part-2.md#files) |
| `183` | Of which membership of a server the kept use is | [Part-2, Files](part-2.md#files) |
| `184` | Which writes and which use of rooms elsewhere are done | [Part-2, Files](part-2.md#files) |
| `185` | The files of a game, counted | [Part-2, Files](part-2.md#files) |
| `186` | The pages about code that rests and the files of an account | [Part-2, Files](part-2.md#files) |
| `187` | Which Unity package the docs install | [Part-2, Files](part-2.md#files) |
| `188` to `194` | Mail accounts, mails, codes, templates, choices and links of games | [Part-2, Files](part-2.md#files) |
| `195` | The scenes behind the headline of the landing | [Part-2, Files](part-2.md#files) |
| `196` | The page about Mail, codes and the new calls in the docs | [Part-2, Files](part-2.md#files) |
| `197` | How the mails with codes of a game look | [Part-2, Files](part-2.md#files) |
| `198` | The page about Mail: languages, the editor, the looks of the codes and the addresses in the settings | [Part-2, Files](part-2.md#files) |
| `199` | The page about Mail: QR codes, fonts, and pictures from a URL or with a height | [Part-2, Files](part-2.md#files) |
| `200` | Use by day, rooms apart from loops | [Part-2, Files](part-2.md#files) |
| `201` | The page about plans: the page Costs | [Part-2, Files](part-2.md#files) |
| `202` | Game jams, their members and itch.io accounts | [Part-2, Files](part-2.md#files) |
| `203` | The pages about plans and the admin side: game jams | [Part-2, Files](part-2.md#files) |
| `204` | The admin side: a jam typed by hand when itch.io can't be read | [Part-2, Files](part-2.md#files) |
| `205` | The pages about plans and the admin side: the code is the only way into a jam | [Part-2, Files](part-2.md#files) |
| `206` | Addresses of ours for the mails of games: names, what went out, testers, limits, mails in the use of a game, and who proved the email of a player | [Part-2, Files](part-2.md#files) |
| `207` | Gifts for the people of a game jam, the source of a gift, balance nobody paid for | [Part-2, Files](part-2.md#files) |
| `208` | The page about AI assistants: the docs over MCP without an account | [Part-2, Files](part-2.md#files) |
| `209` | The pages about plans and the admin side: gifts, and who signs up with the link is in | [Part-2, Files](part-2.md#files) |
| `210` | The pages about Mail, plans, the admin side and the settings: addresses from Ansekai | [Part-2, Files](part-2.md#files) |
| `211` | The table of plans, with Solo, Studio and Live in it | [Part-2, Files](part-2.md#files) |
| `212` | The open admin side of a session, tickets of critical actions, wrong tries of an admin | [Part-2, Files](part-2.md#files) |
| `213` | What each subscription pays | [Part-2, Files](part-2.md#files) |
| `214` | The pages about the admin side, plans and the settings: the page Plans, the codes, the prices of Paddle | [Part-2, Files](part-2.md#files) |
| `215` | Free trials that began while the trial of their plan was off | [Part-2, Files](part-2.md#files) |
| `216` | What accounts use on each server in a network without ScyllaDB, what waits for the admin, since when a server counts | [Part-2, Files](part-2.md#files) |
| `217` | The pages about many servers, the settings, plans and the admin side: use over all servers | [Part-2, Files](part-2.md#files) |
| `218` | Which servers take new games, and where a member answers | [Part-2, Files](part-2.md#files) |
| `219` | The pages about many servers, the settings, installing and the admin side: new games, payment links, locked copies | [Part-2, Files](part-2.md#files) |
| `220` | The schema `office`: papers, what a main catches up on after a restore | [Part-2, Files](part-2.md#files) |
| `221` | The number of the office of a charge | [Part-2, Files](part-2.md#files) |
| `222` | The tables of the log of changes, schema `office` | [Part-2, Files](part-2.md#files) |
| `223` | The label of the link an account came with | [Part-2, Files](part-2.md#files) |
| `224` | Which life of a server this is, after it came to another machine | [Part-2, Files](part-2.md#files) |
| `225` | The pages about many servers, installing and the settings: files in the locked copies, coming back, moving | [Part-2, Files](part-2.md#files) |
| `226` | The pages about many servers and the admin side: which machine is the main, after a restore | [Part-2, Files](part-2.md#files) |
| `227` | The pages about the admin side and the settings: taking back a mistake, where accounts come from | [Part-2, Files](part-2.md#files) |
| `146`, `150` to `152`, `156`, `157` | Room end flag, worlds, room worlds, kick suspicion, cheat logs, interest radius | [part-2, Files](part-2.md#files) |
| Constants and limits | Allowed values (tick rates, token days, kick suspicion...) | [part-1](part-1.md#settings-constants-and-limits), [part-2](part-2.md#settings-constants-and-limits) |
| Traps | What breaks when you edit a written migration | [part-1](part-1.md#things-that-bite), [part-2](part-2.md#things-that-bite) |
| Recipes | New table, docs change, Scylla table, widen a CHECK | [part-1](part-1.md#how-to-change-it), [part-2](part-2.md#how-to-change-it) |
| Whole-module design | Flows, locks, failure, tests | [ARCHITECTURE.md](../../../backend/migrations/ARCHITECTURE.md) |

Note: part-1 is titled "001 to 127" and part-2 "128 to 227". The folder `backend/migrations` holds files 001 to 227. Part-1 lists the migrations in groups in some places (for example `096`/`098`, `104` to `107`); look for the number inside a group heading.

## Key concepts

- **One file, one transaction.** A file runs whole or not at all.
- **Applied list.** The table `schema_migrations` (name, applied_at) says which files ran. The runner makes it, no file does.
- **Append-only.** Never edit a migration that was written. The dev server may have run it. Use the next number.
- **Docs are data.** `*_docs.sql` files change rows in `docs` with `replace`; if an admin edited the text, the replace silently does nothing.
- **Triggers keep counters right.** Storage bytes of a game and its owner are kept by triggers (014, 020, 143, 177), not by C++ code.
- **Scylla is different.** No applied list. Every statement says `IF NOT EXISTS` and runs at every start.

## Reading order for a newcomer

1. This file.
2. [ARCHITECTURE.md](../../../backend/migrations/ARCHITECTURE.md): the runner, the lock, failure and recipes.
3. [part-1 "How it works"](part-1.md#how-it-works-from-start-to-finish) and ["Things that bite"](part-1.md#things-that-bite).
4. Part-1 "Files" for `001` to `041` (the core tables: accounts, games, modules, plugins, rooms).
5. Part-2 "Files" for the newest features (Content, worlds, billing fixes).
6. Read the real `backend/src/db/migrations.cpp`; it is short.

Turkish version: [../../tr/backend-migrations/README.md](../../tr/backend-migrations/README.md)
