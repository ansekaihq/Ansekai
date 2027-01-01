# office: architecture

Detailed per-symbol docs: [part 1](../../../guide/en/backend-office/part-1.md) for the main and its papers, [part 2](../../../guide/en/backend-office/part-2.md) for the log of changes. Index: [README](../../../guide/en/backend-office/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Two things about the main live here. First: which machine it is, and how one comes back out of a copy. Then [the log of changes](#the-log-of-changes): what changed on it, and taking a mistake back. They share the schema `office` and one number, and neither needs the other to work.

## What it is

The module that knows which machine is the main of a network, and that brings a main back out of a copy without harm. Words: the "main" is the server with the accounts and the payments; a "node" is another server; the "number" of the office goes up each time a main comes back out of a copy, 1 when none ever did; a "paper" says "from number 3 on the main is the machine with this key", signed with the root key of the owner; the "gap" is the time between the copy and the end of the old machine.

## Parts

Sources: `backend/src/office/{rules,papers,round,restore}.cpp`, headers in `backend/include/ansekai/office/`, and `backend/src/billing/catch_up.cpp` for everything about money.

- `rules.cpp`: every rule without database, network and clock. `read_paper`, `newer`, `heard_twice` (two machines with one disk), `says_yes`, `may_send`, `may_charge`, `compare_games`.
- `papers.cpp`: the papers of this server, the question to the other members (`start`, `look_around`, `may_charge`), the answer to it (`POST /api/network/office/state`), the keys orders are signed with (`signing_key`, `order_key`), the file beside the database (`keep_money`, `older_database`).
- `round.cpp`: what a main catches up on. `begin` before a port opens, `run` once a minute, the parts `events`, `charges`, `games`, `server`, `back`, the routes of the Network page.
- `restore.cpp`: `ansekai --after-restore` and `ansekai --gap`.
- `deploy/paper.sh`: makes a paper on the computer of the owner.

How they talk: `main.cpp` calls `papers::start` before the migrations and serves nothing but a 503 when `papers::closed()` says why. `network/homes.cpp` asks `papers` for the keys of its tickets and `round::may_tell` before a node hears of an account. `billing.cpp` asks `catch_up::held` and `papers::may_charge` before it takes money.

## Data flows

```
a main starts, or asks once a minute, or is about to charge
   question(): network, name, number, this start and the ones before it, its paper; signed for one receiver
        -> POST /api/network/office/state of every other member, over HTTPS and all at once, 6 s at most
   the member: take_shown() the paper  -> root key? this network and main? higher?  -> office.papers
               from_main() the signature -> heard_twice()
        <- the highest number with its paper, "proven", "twice"; with the key of the network also who is out, who is in, when the main was heard
   a higher paper comes back  -> step_down(): the process ends like on SIGTERM, its next start stays closed
   one yes                    -> may_send(): mails of before the start, Amazon, releases, Telegram
   more than half say yes     -> may_charge()
```

```
ansekai --after-restore     (server stopped, /etc/ansekai/restoring has restore.json, paper.json, paper.json.sig, paper.key)
   migrations, then one transaction:
   the paper and its key -> office.papers      no root key on this server: the number alone goes up by 2
   servers that were taken out since -> network_removed, before the new keys of gossip and of the network
   renew_numbers(): every sequence + 1,000,000; mails that waited are dropped
   charges_held, the parts of the round, status_checked_at
   of a node only: came_back, and with signOut no session and no key of the network is left, it waits for a code of the main (setup_done = false)
```

```
round::run, once a minute until every part is done
   events    GET /events of Paddle since four days before the copy, oldest first -> billing::take_event, each once
             a customer nobody knows -> GET /customers/{id} -> the account comes back without a password, or the one that has its email by now gets the customer
             until that list was read POST /api/billing/paddle answers 503: Paddle comes again, and nothing is taken that belongs to nobody yet
   charges   GET /transactions?origin=subscription_charge -> catch_up::write_down: a charge of here, or a new row with the months of its lines
   server    push the new keys, POST /api/network/office/holds on the node: its games and their owners, in full pages and within a minute
             a hold, a lower limit or a given plan that isn't here -> office.apart, the admin chooses
             then account_deliveries is emptied for that node: it hears every account anew
   games     once every node answered -> compare_games: made since comes back, deleted since is deleted, older than the copy and not in it stays away
   nothing waits, nothing unclear -> charges go out again
```

## State

- PostgreSQL, schema `office`: `papers`, `here` (one row), `told` (which members know the paper), `parts`, `apart`. None of it is for another server. `overage_charges.office` is the number a charge was sent under.
- Memory: the highest paper and the own one, the members that know it, the starts of the main as a node heard them (gone after a restart), when a member said yes last.
- Files: `/var/lib/ansekai/office.json` (`ANSEKAI_OFFICE_FILE`): how often something of money happened, and the own paper with its key, locked with `secret.key`. `/etc/ansekai/root.pub` (`ANSEKAI_ROOT_KEY`) is read each time a paper comes. `/etc/ansekai/restoring`: what `--after-restore` reads. While it is there no server starts, `network/life.cpp` looks for it first of all.

## Threads and locks

- `round::run` has a thread of its own. The question asks every member on a thread of its own and waits for all of them. What one server holds may take a minute, and the others are asked again right after it: who answers slowly keeps the main from no answer of anybody else, and so from no release.
- One mutex in `papers.cpp` guards the papers, it is never held during a call or a query but at the start. `may_charge` is called by the billing thread and by requests of the panel.
- `after` works in one transaction and refuses while anybody else is connected to the database.

## Failure and recovery

- Nobody answers: the site opens and goes on, codes and new mails go out. Nothing is charged, mails of before the start wait, no release is given out, no queue of Amazon is read. After ten questions the admins hear it.
- A member of a release before 1.27.0 answers 404: that is a yes. It can't tell two mains apart and obeys both, the Network page names it.
- A member that takes no paper, because it has no `root.pub` or another one: no yes, the page names it as well.
- Two machines with copies of one disk: both ask, and each member sees two starts that don't follow one another. Neither charges, the admins hear it. It ends three questions after one of them is off.
- An older database is put under the main by hand: the file beside it knows more of money, so the main holds its charges, asks Paddle and the nodes, and goes on under the same number.
- `--after-restore` is cut or fails: nothing of it is kept. A second run after a good one says so and does nothing.
- A node goes back to the machine it had moved away from (`restore-here.sh`, `stay`): `came_back` is the moment it left there. The main does the same for it as after a copy.
- The round is cut: each part is done as a whole or again, what was written once isn't written twice (ids of events, transactions and games).
- Paddle is away or refuses a list: the part waits with the words of Paddle, charges stay held.

## Security boundaries

- Only the root key makes a main, and it is on no server. Who shows a paper doesn't matter. The keys of the tickets, of gossip and of a member make none, and a paper of another network, for another main or with a lower number is nothing.
- After a restore the main signs its orders with the key in its paper. A node that knows the paper takes no others, also not the ticket of a browser, so whoever has an older copy of the main gives no order there. The answer with the keys of gossip has to carry a proof of the same key.
- Only servers this main let in count for its yes, and only they get the keys of the network: such a one has a secret in `network_members`. A name gossip brings has none, like a server that joined after the copy. It is told of the paper and named on the page, and joins again with a code of the admin: whoever has an older copy could sign such a name.
- No member can close the main by what it says, it needs a paper for that. A member that lies can keep back its yes.
- The answer to a stranger has the number and the paper alone, 30 questions a minute for each address.
- What a node says it holds counts for its own games only. An id or a key that two of them claim, or that is somebody else's here, is given to nobody. 1000 games of a node come back by themselves, texts are cut and cleaned, an account that comes back has no password and no plan.
- The list of `--gap` may come from a machine in wrong hands: nothing of it reaches the terminal but plain letters, and only accounts, games and lower limits of the named lines are taken, never a password or the right of an admin. Accounts that are missing in it are named and never deleted.
- Whoever was root in a node is that node for the others with its keys. A new code for its name (`again` in `POST /api/admin/network/invite`) makes the main forget them, and the shared keys with them, before the node joins again.

## How to change it safely

- A new rule goes into `rules.cpp` with a test in `backend/tests/office_test.cpp`.
- Whatever takes money asks `catch_up::held()` and `papers::may_charge()` right before it does. Whatever sends something that waited, or orders a node, asks `may_send()`.
- The text that is signed (`question_text`, the paper, `office-word`) is a format between releases: a change needs a new prefix.
- A new part of the round has to be safe to run again, and stands in the check of `office.parts` and in the words of the page.

## How it is tested

- `backend/tests/office_test.cpp`: every rule, and which payment is which charge.
- `backend/tests/e2e/office.py`: papers of every wrong kind, a main that dies and comes back with a gap in which people paid, signed up and were held, the old machine that wakes up, a main that hears nobody or half of the network, two machines with one disk, a database put back by hand, a host without a root key, events that Paddle tells late or again while the main waits for them, somebody who signs up again after buying, a node out of a copy, one whose keys somebody took along, one that answers slowly on purpose, and a real node of an older release beside it when `E2E_OLDER_NODE` names one.

## The log of changes

A main keeps every change of its accounts, plans, payments and settings for seven days, with what was there before. A wrong `DELETE` or `UPDATE` is taken back out of it row by row with `ansekai --undo`. Only a main has a log, a node has not even the triggers.

### Parts

| File | Job |
| --- | --- |
| `tables.cpp` | The list of every table of the database: whose it is, what of it goes into the log, what may come back. It also writes the trigger of a table as SQL |
| `keeper.cpp` | The steps: triggers on, lines get a number, a shadow is made, a table is compared, old lines go. Each is a transaction of its own |
| `log.cpp` | The thread that runs the steps, turns the log off before it does harm and tells the admins. `head()` says where the log is |
| `undo.cpp` | `ansekai --undo` and `ansekai --forget` |
| `migrations/222_office_log.sql` | The tables of the log, schema `office` |

A batch carries the number of the office, and a paper names the last batch before it (`log::head`). Tables of the log begin with `log_`, a backup leaves the rows of all of them out.

### Main flow

```
INSERT / UPDATE / DELETE / TRUNCATE on a table of the list
  -> trigger office_log_* in the same transaction: may it write (office.log_word)? -> a line in office.log_fresh
  -> any error in there: office.log_lost moves on, the change itself goes through

every second, one process, one REPEATABLE READ transaction (keeper::number)
  office.log_fresh -> office.log_lines with a batch, office.log_batches with the chain
                   -> played on office.log_shadow
every minute (Log::look_around)
  room on the disk? -> triggers there and for the columns of now? -> old lines out -> too large? -> was a line lost? -> the triggers get ten more minutes
once a night, three o'clock by the clock of the database
  every table against its shadow, a difference is put right and told to the admins
```

### What stands where

| Table | |
| --- | --- |
| `log_word` | Until when the triggers may write, and why the log is off |
| `log_fresh` | Lines without a number, written by whoever changes something |
| `log_lines` | Lines with their batch: table, `i`, `u` or `d`, key, `was`, `now`, the transaction (`step`) and a hash |
| `log_batches` | One row for about a second: number of the office, time, bytes and the chain, a hash over the batch before and the lines of this one. `away_since` says that the log wasn't on before it, or with `lines` in it that so many couldn't be written since then |
| `log_shadow` | For each row a hash of its key, how often it is there and a sum over its columns. No values, about 100 bytes |
| `log_armed` | For which columns the triggers of a table were made, whether its shadow is there, when it was compared and how many rows weren't what the lines said |
| `log_lost` | A sequence, it moves when a trigger couldn't write |

A nightly backup leaves the rows of all of them out (`deploy/scripts/backup.sh`). A database out of a backup has the triggers and no word, so nothing is written until its server begins a new log.

### Rules that can't be left out

- **Lines get their number after they are saved.** A transaction with a smaller id may be saved later, whoever asks for "everything above the last one I saw" loses it. So one process takes what is there (`pg_try_advisory_xact_lock(7262342)`), two servers on one database don't both do it.
- **Number and table from one moment.** A shadow is made and compared in the transaction that first numbers all lines it can see. What is saved afterwards is in later lines and in no shadow yet.
- **Nobody from before the log.** Before a shadow is made the table is locked for a moment (20 ms at most): whoever wrote into it without a line is done then.
- **The sum has no order.** A shadow is an XOR over hashes of the columns. A change takes the old value out and puts the new one in, a row that goes has to leave nothing. If it doesn't, something is missing in the log: the table is read again and the admins hear of it.
- **Same row, same text.** Moments are written in UTC by the trigger, whatever the connection is set to.
- **A table gets other columns:** `run_migrations` calls `follow_migration()` after each file, in its transaction, and the triggers are made again. By hand the next look does it. The shadow is made again too.

### How it stays out of the way

- A save of a player changes `users.storage_bytes`. The trigger of `users` names the columns it looks at (`UPDATE OF`), so it isn't called. `games`, `jams`, `network_members` and `site_settings` are the same, all other tables have a trigger for each statement.
- The trigger waits 200 ms at most for a table of the log that somebody holds.
- It writes ten minutes longer than the server lengthened its time. An older release that comes back, or a server that is off, lets it run out, and nothing piles up.
- Turned off: the disk has less than `ANSEKAI_LOG_SPARE_MEGABYTES` left, the log takes more than `ANSEKAI_LOG_MEGABYTES`, or lines were lost at three looks one after the other. Too little room empties the tables with `TRUNCATE`, which gives the disk its room back at once. It tries again after an hour, then after two, after four, 32 at most.
- A lost line stands in `log_batches` with its time, every table is compared right after it, and when none differs the admins hear of the line itself: `overage_use`, `billing_servers` and `billing_spans` have no shadow.
- Lines take at most half of that size. When there are more, first the lines of rows with over 1000 of them go, then the oldest: who changes one row all day loses only what is of that row.
- Measured on a disk that costs nothing: a sign up takes 0.15 ms longer, a change of an account 0.1 to 0.2 ms, a save of a player nothing. 20,000 accounts in one `UPDATE` take 1.5 s in place of 0.35 s.

### What is never in it

- Tables that let somebody in or hold what somebody took back: sessions, codes, tickets, recovery codes, tokens and permissions of programs, deploy keys. Mails on their way.
- Values of `marked` columns, like a password hash. A line has only their hash. Of a row that goes they are kept in `kept`, for its way back.
- Pictures, and everything inside a game.

### Taking back

`undo()` reads the lines of a table between two moments and shows what it would do. Rows are put together by the transactions that changed them, column by column (`Change::way`), and of each such group the first 50 are on the screen: a mistake is one transaction over many rows, and a plan somebody bought in that minute is a group of its own, so it isn't taken back unseen. It says when the log was off, is off or lost lines in that time. After a yes each row is a transaction of its own: nobody waits for thousands of them, and one that is cut in the middle is run again and goes on with the rest.

- A row that is gone comes back as it was when it went, when nothing else happened to it since. An account comes back without the mark of an admin and with a higher `access_epoch`.
- A column goes back when it still is what the last line in that time made of it. `UPDATE` asks for that once more, so a change between the look and the yes wins. A plan takes the rows of `plan_history` from that time along, use counts against the best plan of its month.
- Never: an account that went alone (unless `--key` names it), a game with `deleted_at`, a charge that wasn't paid, a gift that was still handed out, columns in `fixed` and `marked`.
- Tables with `Back::Money` ask for their own name and only bring rows back.
- The batches it reads are checked against their chain first.
- Text of the database goes through `shown()`: no control character reaches the terminal of root.

`forget()` deletes the lines of an account, those of everything that hung on it, and those with its email.

### How to change it

- **A new table:** a line in `tables.cpp`, else `office_log_test` fails. Say whose it is, and when it is the main's: what goes in, and what may come back.
- **A new column** goes in by itself. One that holds a secret belongs into `marked` or `apart`, the test looks at names like `token` or `hash`.
- **A migration needs to do nothing.** PostgreSQL refuses to drop a column that a trigger names, or to give it another type. `run_migrations` runs such a file once more with `step_aside()` in front of it, and the triggers are made again behind it. Who does that by hand in `psql` drops `office_log_update` on that table first, the next look makes it again.
- **Other SQL in the trigger:** change `trigger_sql()`. The mark of the table changes with it, and each server makes the triggers again at its next look.

### Tests

- `tests/office_log_test.cpp` on a database of its own: the list, each step, each accident above, and a random part with eight writers, cut connections and stops. In the end the lines alone have to give the tables, and every shadow has to fit. `E2E_LOG_SECONDS` makes it longer.
- `tests/e2e/office_log.py`: undo and forget on the living main, what must not come back, a server that is killed, an older release that comes back (`E2E_OLDER_NODE`), no room, a backup, a node. The whole run of the tests is written into the log of its main and compared every five seconds, `test_log_of_the_run` looks at the end.
