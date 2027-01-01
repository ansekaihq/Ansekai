# backend-office: module index

## What this module is

A network of Ansekai has one main: the server with the accounts, the payments and the admin side. When its machine is gone for good, the main comes back out of a copy on another machine. The `office` module makes that safe, and it keeps a log of what changes on the main. It answers four questions:

- **Which machine is the main now?** The one named in the paper with the highest number, signed with the root key of the owner.
- **May this main take money, send what waited and give orders?** Only while the other servers say that they know no newer one.
- **What happened between the copy and the end of the old machine?** Paddle and the other servers know, so the main asks them before it charges anybody.
- **What was in this row before somebody changed it by mistake?** Whatever changes in accounts, plans, payments and settings stands in the log for seven days. `ansekai --undo` puts rows back one by one, and everything that happened since stays.

Words used here:
- **number**: the number of the office. 1 in a network whose main never came back out of a copy, higher each time.
- **paper**: a short text with the number, the network, the name of the main and a public key, and a signature over it.
- **gap**: the time between the copy and the end of the old machine.
- **held**: charges wait until everything is compared.
- **line**: one change of one row in the log. `i` it came, `u` it changed, `d` it went.
- **batch**: the lines of about a second, with a number.
- **chain**: a hash over the batch before and the lines of this one. The same number and chain mean the same history.
- **shadow**: what a table must look like after all lines, as hashes. Every night the table is compared with it.
- **word**: until when the triggers may write.
- **step**: a transaction of PostgreSQL. What went in one step went together.

## Where it sits

The main and its papers:

```
deploy/restore.sh, deploy/paper.sh   (computer of the owner)
        |  /etc/ansekai/restoring: restore.json, paper.json, paper.json.sig, paper.key
        v
ansekai --after-restore  ->  restore.cpp  ->  the database is ready for its first start
        |
main.cpp: papers::start  ->  asks the other servers  ->  closed? then nothing but 503
        |
round::run (once a minute)  ->  papers::look_around, then the parts that wait
        |                          |
        v                          v
billing/catch_up.cpp (Paddle)    POST /api/network/office/holds (nodes)
```

The log of changes:

```
 auth, billing, jams, site, psql by hand ...
        |  INSERT, UPDATE, DELETE
        v
 a table of the main  -- trigger in the same transaction -->  office.log_fresh
                                                                   |  every second, office/log.cpp
                                                                   v
                              office.log_lines, office.log_batches, office.log_shadow
                                                                   |
 root on the server:  ansekai --undo, ansekai --forget  <----------+
```

No route leads to the log. The admin side can't take anything back.

Who calls it: `main.cpp`, `network/homes.cpp`, `network/network.cpp`, `network/rollouts.cpp`, `billing/billing.cpp`, `billing/catch_up.cpp`, `game_mail/post.cpp`, `site/notify.cpp`, `site/critical.cpp`, and `db/migrations.cpp` after each file (`follow_migration`). What it calls: `auth/crypto`, `network`, `billing`, `site`, `db`.

## Files

| File | What it holds | Where to read |
|---|---|---|
| `backend/src/office/rules.cpp` | every rule without database and network | [part-1](part-1.md#rulescpp-the-rules) |
| `backend/src/office/papers.cpp` | the papers, the question and its answer, the keys of orders, the file beside the database | [part-1](part-1.md#paperscpp-who-is-the-main) |
| `backend/src/office/round.cpp` | what a main catches up on, the routes of the Network page | [part-1](part-1.md#roundcpp-catching-up) |
| `backend/src/office/restore.cpp` | `ansekai --after-restore` and `ansekai --gap` | [part-1](part-1.md#restorecpp-the-command-line) |
| `backend/src/billing/catch_up.cpp` | the events and charges of Paddle since the copy | [part-1](part-1.md#billingcatch_upcpp-the-money) |
| `deploy/paper.sh` | makes and signs a paper | [part-1](part-1.md#deploypapersh) |
| `backend/src/office/tables.cpp` | the list of every table and the SQL of the triggers | [part-2](part-2.md#tablescpp--the-list) |
| `backend/src/office/keeper.cpp` | the steps of the log | [part-2](part-2.md#keepercpp--the-steps) |
| `backend/src/office/log.cpp` | the thread, `head()`, when it turns itself off | [part-2](part-2.md#logcpp--the-thread) |
| `backend/src/office/undo.cpp` | `ansekai --undo` and `ansekai --forget` | [part-2](part-2.md#undocpp--the-commands) |

## Reading order for a newcomer

1. This file.
2. [ARCHITECTURE](../../../backend/src/office/ARCHITECTURE.md): the flows, what is stored, what happens when something is away.
3. `backend/tests/office_test.cpp`: each rule with small numbers.
4. `tables.cpp`: the comments between the groups say why a table is in the log or not. A new table needs a line there.
5. `test_undo` and `test_undo_harm` in `backend/tests/e2e/office_log.py`: every sentence of a check is a promise of this module.
6. [part-1](part-1.md) and [part-2](part-2.md) when you need a function.
