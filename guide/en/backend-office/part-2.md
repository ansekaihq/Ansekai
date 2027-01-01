# backend-office — part 2: the log of changes

## How it works from start to finish

1. A main starts. `log::run` looks around: is there room on the disk, does this server keep a log? `keeper::arm` gives each table of the list its triggers, one table after the other, and waits for none of them longer than a moment.
2. `keeper::begin` lets the triggers write. `keeper::copy_one` makes the shadow of one table after the other.
3. Somebody changes an account. The trigger writes a line in the same transaction: both are saved or none is.
4. Once a second `keeper::number` takes the lines that are saved, gives them a batch and plays them on the shadow.
5. Once a minute the triggers get ten more minutes, old lines go, and it looks for trouble.
6. At three at night `keeper::compare` reads each table and compares it with its shadow.

## Files

### `tables.cpp` — the list

One line for each table of the database, also for those that aren't in the log. `struct Table`:

| Field | Means |
| --- | --- |
| `belongs` | `Main`, `Both` (some columns are each server's own), `Game`, `Server` |
| `kept` | `Rows` every change, `Gone` only rows that go, `No` |
| `back` | What `--undo` may do: `Rows`, `Changes` (a row that is gone needs a backup), `Money` (only rows that are gone, after the name of the table was typed), `No` |
| `key` | The columns that name a row. They need not be unique, a table without a key names all of its columns |
| `apart` | Columns that never go in: pictures, counters, what is this server's own |
| `marked` | Columns of which only a hash goes in, like `password_hash` |
| `fixed` | Columns `--undo` leaves as they are in a row that is there |

The order is one in which rows can come back: an account before its games.

#### `row_of(table, columns, alias)`, `key_of(table, alias)`
SQL for a row as the log writes it. Moments are turned to UTC, marked columns to their hash. The triggers, the shadows and `--undo` all use it, so the same row is the same text for each of them.

#### `trigger_sql(table, columns)`
The function and the triggers of a table. Everything in the function stands inside `BEGIN ... EXCEPTION WHEN OTHERS`: a mistake in here moves `office.log_lost` and never stops the change. A table with columns `apart` has a trigger for each row with `UPDATE OF <columns>`: PostgreSQL doesn't call it when only another column changes, and that is what a save of a player does to `users`. The others have one for each statement.

### `keeper.cpp` — the steps

#### `arm(database)`
Compares the SQL of each table with the one its triggers were made from (`log_armed.mark`) and makes them again when it differs, when one is missing or when somebody switched one off. Gives back the names of tables that were busy.

#### `follow_migration(database)`, `step_aside(database)`
Called by `run_migrations`. The first one makes the triggers again for tables that got other columns, in the transaction of the file. The second one takes away the triggers that name columns, only for a file that PostgreSQL refused because of them.

#### `lengthen(database, look)`, `begin(database, look)`, `end(database, why)`, `clear(database)`
The word. `lengthen` gives false when the time ran out before: somebody may have changed something without a line. Then `begin` starts over, writes `away_since` into the log and has every shadow made again. `end` stops the triggers. `clear` empties the tables afterwards, and gives false while somebody reads them, like the backup of the night: then the next look does it.

#### `number(database)`
Gives waiting lines a batch. Empty while another server on the same database does it. It runs in a `REPEATABLE READ` transaction: what it sees at the start is what it takes.

#### `copy_one(database)`, `compare(database, table)`
Both number the lines first, so table and shadow are of one moment. `compare` gives back how many rows differ and puts the shadow right.

#### `sweep(database, most)`
Lines older than seven days go. With more than half of `most` in lines, first those of rows with over 1000 lines go down to the newest 100, then the oldest batches.

#### `missed(database)`
Tables with rows that weren't what the lines said, found by `number` or by `compare`, since the last time. Each one is told to the admins.

#### `lost(database)`
How far `office.log_lost` moved since the time of the triggers was lengthened last. It writes that place into `office.log_batches`, `away_since` with the number of lines that are missing, so `--undo` can name it later.

### `log.cpp` — the thread

`class Log` holds what one server knows of its log: is it on, when does it look next, how often lines were lost. `step()` runs once a second. The lines come before everything else: when they can't be taken away, the word isn't lengthened, and the triggers stop by themselves. `turn_off` tells the admins once, the reason stands in `log_word.why`. After a lost line every table is compared, and `tell_of_lost` tells the admins of the line itself when none of them differs.

`head(database)` gives number, batch and chain of the last batch, empty while the log is off.

### `undo.cpp` — the commands

`undo(database, words)` takes the words after `--undo`: a table, two moments, `--key`. `print_reach` says from when the log knows something, when it was off or lost lines, and that it is off now. `plan_of` collects what would happen, `print` puts the rows together that the same transactions changed in the same columns and shows the first 50 of each group, `agreed` waits for the yes, `put_back` and `change_back` do it, each row in a transaction of its own. `refusal` says as SQL why a row stays away. `change_back` takes the rows of `plan_history` from that time along when a plan goes back. `print_others` names the tables behind it in the list that lost rows in the same steps.

`shown(text)` cleans text of the database for a terminal. Use it for everything that comes out of a row.

`forget(database, words)` takes the id of an account that is deleted already.

## Settings, constants and limits

| Name | Value | Meaning |
| --- | --- | --- |
| `ANSEKAI_LOG_MEGABYTES` | 1024 | What the log takes at most. 0 keeps none and takes the triggers away |
| `ANSEKAI_LOG_SPARE_MEGABYTES` | 2048 | What stays free on the disk. To begin it also wants room for all of the log |
| `ANSEKAI_LOG_MINUTE` | 60 | Seconds between two looks, only the tests change it |
| `ANSEKAI_LOG_COMPARE_EVERY` | 0 | Seconds between two compares, 0 is once a night, only the tests change it |
| `kKeepDays` | 7 | How long a line stays |
| `kLooksOfWord` | 10 | Looks the triggers go on without the server |
| `kLooksOff` | 60 | Looks until it tries again after it turned itself off, twice as many each time |
| `kLostLooks` | 3 | Looks one after the other with a lost line, then it turns itself off |
| `kBusyRow`, `kBusyKeep` | 1000, 100 | Lines of one row before they go first, and how many of them stay |

## Things that bite

- Somebody who works with `session_replication_role = replica` writes past the log. The compare finds it, but what was there before is lost.
- The time of a line is when its statement ran, the order is `id`. Between two transactions on the same row the ids are in the right order, because the second one waited for the first.
- Two rows with the same key are fine for the shadow, it counts them.
- `office.log_fresh` is written by everybody. Never lock it, never add an index to it without a reason.
- A connection with a transaction from before the log began keeps the shadow of its tables away until it ends.

## How to change it

See [ARCHITECTURE](../../../backend/src/office/ARCHITECTURE.md#how-to-change-it): a new table, a new column, other SQL in the trigger.
