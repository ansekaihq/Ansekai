# Architecture of the game_mail module

A game writes to its players: codes for a forgotten password or a new address, and mails that server code sends. It writes through mail accounts that its developer connects, or from an address of ours that goes over Amazon SES. A beginner guide is in [guide/en/backend-game-mail/README.md](../../../guide/en/backend-game-mail/README.md), every function is explained in [part 1](../../../guide/en/backend-game-mail/part-1.md) (what needs no database), [part 2](../../../guide/en/backend-game-mail/part-2.md) (accounts, templates, queue, routes) and [part 3](../../../guide/en/backend-game-mail/part-3.md) (addresses of ours). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Words: an **account** is one mail address of a developer with its server and login, also called an **own account** (`own`). An **address of ours** (`ready`) is a name below our domain, like `moonfall@ansekai.games`, without a server and a login. The **owner** is the developer, signed in at the panel. A **player** is a user of the game. A **template** is a mail put together from parts in the panel, with one design and its texts in one or more languages. A **code** is eight letters that prove a mailbox. **Home** is the server a game lives on, **main** is the server with the panel. The mails of the site itself (sign in codes, notices) belong to another module, [mail](../mail/ARCHITECTURE.md). The two share no queue, no account and no thread.

## 1. The parts

| Part | Files | Job |
|---|---|---|
| Forms | `forms.hpp`, `forms.cpp` | One strict form for addresses, hosts, lines, texts, names and headers |
| Guard | `guard.hpp`, `guard.cpp` | Which address a socket may open to, and the test server of `ANSEKAI_MAIL_TEST` |
| Connection | `smtp.hpp`, `smtp.cpp` | One talk with one mail server over libcurl, `Watch` ends sockets whose time is over |
| Letter | `letter.hpp`, `letter.cpp` | Writes the bytes of a mail, the words of the mails with codes and of a test |
| Template | `template.hpp`, `template.cpp` | Reads and checks a template and the design of a mail with a code, picks the language of a mail |
| Page | `page.cpp` | Writes the HTML and the text of a mail, with the lines below it, and knows the fonts |
| Filling | `filling.hpp`, `filling.cpp` | Puts values into texts, addresses and QR codes, compares colors |
| Picture | `picture.cpp` | Cleans a PNG |
| Pixels | `pixels.hpp`, `pixels.cpp` | Reads and writes the points of a PNG with zlib, cuts a picture and makes it smaller |
| QR code | `qr.hpp`, `qr.cpp`, `qr_picture.cpp` | Turns a text into a QR code and draws it, with a logo in its middle |
| Drawing | `drawing.cpp` | Makes the pictures one mail carries, and keeps what the next mail needs again |
| Templates | `templates.hpp`, `templates.cpp` | Templates, versions, pictures and the designs of the mails with codes in the database |
| Accounts | `accounts.hpp`, `accounts.cpp` | The mail accounts of a game and their locked passwords |
| Order | `order.hpp`, `order.cpp` | `ansekai.mail.send` of server code: every check, then a row in the queue |
| Choices | `choices.hpp`, `choices.cpp` | The page below every mail where a player turns mails off |
| Small page | `small_page.hpp`, `small_page.cpp` | The look and the headers of the pages behind links in mails |
| Sender | `sender.hpp`, `sender.cpp` | The thread that takes mails from the queue and writes down how they went |
| Routes | `routes.hpp`, `routes.cpp` | The Mail page of a game in the panel, the tab Mail in its settings, and the notice to the owner |
| Ready | `ready.hpp`, `ready.cpp` | What the home of a game knows of an address of ours: allowed names, the mails of a day, which account sends, and the way of a mail to the main |
| Post | `post.hpp`, `post.cpp` | The main's side of these addresses: names, limits, the answer to every mail, what came back, and what holds mails back |
| Post routes | `post_routes.cpp` | Its routes for developers, for the admin and for the other servers |
| Testers | `testers.hpp`, `testers.cpp` | The people a developer sends tests to, their invitation and its page |
| Amazon | `ses.hpp`, `ses.cpp` | The calls to Amazon SES and its queue, and what the answers mean |

Headers are in `backend/include/ansekai/game_mail/`, sources in `backend/src/game_mail/`.

```
panel (owner) --HTTP--> routes.cpp --> accounts.cpp, templates.cpp --+
game client --> players/routes.cpp --> players/codes.cpp --add_code--+--> PostgreSQL
server code --> plugins/vm.cpp (ansekai.mail.send) --> order.cpp ----+      game_mails
                                                                              |
                         sender.cpp: one thread with the database  <----------+
                              |  jobs                 ^  outcomes
                              v                       |
                         48 fast, 16 slow, 8 test threads (smtp.cpp, no database)
                              |
                              v
                         mail server of the developer

player --> link below a mail --> choices.cpp --> mail_refusals
```

A mail of an address of ours leaves the same queue another way:

```
home of the game                          main                                    Amazon
sender.cpp --> ready.cpp hand_over -----> post.cpp send --> ses.cpp ------------> SES
  6 threads on the main,                    ^  |                                   |
  2 on a node                               |  v                                   v
  a function call on the main,              |  ready_names, ready_mails,         topic and queue
  /api/network/mail/send from a node        |  ready_blocked, mail_testers         |
                                            +-- run, listen <----------------------+
```

Outside of the module: `players/codes.cpp` makes tickets and codes and calls `code_account`, `add_code` and `wake`. `plugins/vm.cpp` offers `ansekai.mail.send`. `rooms/network.cpp` runs the call for a room on another server. `network/homes.cpp` calls `tell_owner` for a game on another server. `forget_logins` is called for a deleted game, in `games/routes.cpp` and on a node in `network/homes.cpp`, and `games/games.cpp` deletes the rows later. `site/secrets.cpp` locks the passwords and makes the keys. `main.cpp` adds the routes and runs the sender. For addresses of ours it also runs `post::run`, `network/homes.cpp` tells the nodes what the main decided about a developer, `billing/billing.cpp` calls `try_again` after a new plan, `games/routes.cpp` calls `release_name` for a deleted game, `site/aws.cpp` signs the calls to Amazon, and `usage/` counts the mails that went out.

## 2. Main data flows

### 2.1 An account

```
POST /api/game/mail/save
  caller_of: the signed in owner in person, no deploy key and no program  (401 / 404)
  60 changes in an hour
  save_account
    forms: address, name, host, port 465 / 587 / 2525, login, mails a day
    a key file is there, the address isn't below a name of the network
    line of the game (db::line_up) -> address free, plan has a place
    another host, port or name needs the password again
    password locked together with id, host, port and name
  tell_owner: a mail of the site to the owner
  200 + all accounts, never a password
```

A new account and one whose server, login or address changed has no `tested_at`. It sends only tests until one of them arrives.

An address of ours is saved with `POST /api/game/mail/ready`: a name, who the mail is from, and where answers go. The home asks the main for the name (`take_name`) and writes a row of the kind `ready` beside the own accounts. It takes no place of the plan and needs no test.

The first account of a game is its main one. An address of ours that was made on Solo isn't, it does the work of the main one once the plan has more (`sending_account`). When an own account is connected then, `save_account` makes the address of ours the main one first: the new account has no test yet, and the codes would stop until it has one.

### 2.2 A code of a player

```
POST /api/players/forgot, verify or email   (players/routes.cpp)
  codes::ask: code_account (main, tested, within the plan, not resting for longer than 10 minutes, one of ours 9), else 503 mail_off
              a main address of ours that is off, has no name, only sends tests or rests for more than a minute gives the job to an own account that can
  one transaction: row in player_codes + add_code: row in game_mails, priority 0
  wake
sender: reads the ticket again, makes the code from its hash, writes the mail in the design of the game
```

The code is in no table and in no log. It is made from the hash of the ticket with a key of this server, once when the mail is written and once when the player types it. The words of the mail are of this server (`code_words`), the design names each of them by its role and says how it looks (`code_look`).

### 2.3 A mail of server code

```
ansekai.mail.send(player, { from, template, language, params, key })
  order.cpp place(), inside of the transaction of the run
    key, sender, account tested and within the plan, template, language, values, size
    player: is there, has an email, proved it, didn't say no
            for an address of ours the proof came with a mail of ours or from Google (players.email_sure_at)
    the same key went out -> true, already_sent
    ten a day of one player, 1000 or 10000 waiting mails of one customer
    from an address of ours: not stopped, the plan sends more than tests, the use of the month is below its limit
    INSERT into game_mails with the version of the template, the language and the values
  the run commits -> the mail waits;  it fails or was a test -> nothing is there
```

A refusal is `false` and a word for the code, and a line for the logs of the game. Neither has the address of the player.

The language is the one that was asked for, or one close to it: `tr` for `tr-TR`, `pt-BR` for `pt` (`pick_language`). When the template has neither, it goes out in the first language, or the call gives `no_language` and the logs a warning. The developer picks this for each template, and may turn the warning off.

### 2.4 The sender

```
run(), every second or when somebody calls wake():
  write_down      results of the threads into the rows
  give_back       mails that were taken when the database went away
  look_for_mails  tests first, then accounts with mails that wait, longest unserved first
     take         counts of the day and the minute, password opened, rows UPDATE ... FOR UPDATE SKIP LOCKED
                  everything about the player is read now, the mail is written
     submit       a job for the fast, the slow or the test threads
  look_for_ready  addresses of ours: one mail each, to a thread that hands it to the main; only codes while they are turned off
```

### 2.5 A template from the editor to the mail

```
POST /api/game/mail/template/save              POST /api/game/mail/codes/save
  read_template: every field, text and look      read_code_design: every word once and readable
  save_template: pictures, name, places          save_code_look: pictures, words close together
        |                                              |
        v                                              v
  mail_template_versions, a new version          mail_code_designs, one row for each kind
        |                                              |
        +-- drawn (drawing.cpp): the pictures of both -+
        |                                              |
        v                                              v
  write_template (page.cpp)                      write_code (page.cpp)
```

The preview, a test and the mail itself come from the same three functions.

Pictures come into a mail in three ways:

- **In the mail.** It travels as a PNG and the HTML names it with `cid:`. When the part has a height, the server cuts the middle of it to that shape. The preview gets it whole, a browser cuts it by itself.
- **From an address.** The `url` of the part, with parameters behind the host, or one parameter of the kind `picture` that is the whole address. The mail app loads it when the player opens the mail, and cuts it when the part has a height.
- **A QR code.** The server draws it as a PNG with its shapes, its colors and a logo. It holds a link or a code. One with a parameter in it is drawn for each player.

What is the same in the mails of all players, a cut picture, a small logo or a QR code without a parameter, is made once and kept in memory.

A template in the database is checked again whenever it is read. Two forms lie there: rows with languages, and the list of parts with one language that 1.21.0 saved. `read_template` takes both.

### 2.6 The page of the choices

```
GET  /api/mail/choices?t=...   shows two choices, changes nothing
POST /api/mail/choices?t=...   what = template | address, wish = stop | allow
                               or List-Unsubscribe=One-Click of a mail app: stop the address
  t opened with a key of this server -> key of a row in mail_links -> the player with that mailbox today
```

### 2.7 A mail from an address of ours

Only the main talks to Amazon. It has the key, and it alone knows what all games together sent. The home writes the mail and hands it over in its parts. The main decides the rest: which address it comes from, whose it is and whether it goes at all. A mail of server code is called a text here.

```
take_ready (home)      one row of game_mails, the mail in its parts, its pictures drawn
hand_over (home)       post::send on the main itself, POST /api/network/mail/send from a node
post::send (main)
  its form, a place at the door, the switch of the admin
  the game lives on the server that calls and has a name, nothing of it is stopped
  a text goes to a proven address, a test to the developer or a tester
  take, one transaction in the line of the developer:
    the token: an old mail gives its old answer
    the mailbox isn't blocked
    the day of the developer, the brakes, our day at Amazon, the room in this second
    row in ready_mails: "sending"
  ses::send
  judged: what the answer means for this mail and for the others
settle_ready (home)    the answer into game_mails, one that was sent counts for the bill
```

There are four answers. `sent` and `refused` end the mail. `later` puts it back with its try, says for how many seconds, and whether only this mail waits, the texts of the address or all its mails. `unsure` means that Amazon had the whole mail and never said yes. A text or a test is done then, a code goes once more after 20 seconds (`kOnceMore`): somebody waits for it, and the same one twice does no harm.

A home that hears nothing asks again with the same token, and the main says what it knows. When it doesn't know the end of that mail, a code goes out once more and anything else is `unsure`. The main counts a try only when its end is unknown (`tries`), a mail that was put off loses nothing.

A code whose answer is `off` or `no_address` moves to an own account of the game, when one can send, and takes the other codes in line for that address along (`settle_ready`). They prove an address to the developer alone then, so `player_codes.ours` becomes false.

### 2.8 The ladder of a day

A day is the last 24 hours and counts for all games of a developer: 0 on Solo, 1,000 on Studio, 10,000 on Live, or a number the admin approved. 0 sends only tests. The last part is kept for those who wait for a code right now.

| Used | Of the day of a developer | Of our day at Amazon |
|---|---|---|
| 50% | | Texts of developers with 1,000 mails or more in this day stop |
| 75% | Texts stop | |
| 80% | | All texts and tests stop |
| 90% | Codes to unproven addresses stop | Codes to unproven addresses stop |
| 98% | | Everything stops |
| 100% | Codes stop | |

Tests don't count into the day, a developer has 100 of them and a tester gets five. They only go to the developer and to testers: people who got an invitation and pressed the button on its page (`testers.cpp`).

### 2.9 The check and the brakes

```
post::run (main), every second:
  read_switch     is it on, does the last good check belong to these settings
  ask_one         one question to Amazon: our account every 5 minutes or when a refusal asks for it (look_now), else a tenant or a check
  every 30 s      settle_check, count_bounces
  every 24 h      a check: one mail that always bounces, one that is always called spam; every hour while none is good
  alerts          no good check for 26 hours, a queue that is silent for an hour
listen, a thread of its own:
  the queue of Amazon --> hear: bounced_at, complained_at, ready_blocked
```

The admin can turn the switch on only after a check whose two mails both came back. After 26 hours without a good one, texts and tests wait and codes go on: nobody would hear of bounces.

| Brake | When | What waits |
|---|---|---|
| Of a developer | 10 codes to unproven addresses came back in a day, a tenth of them | These codes of this developer |
| Of a developer | 3 people and one in a thousand called texts spam in a week, or 10 mailboxes and one in twenty came back | Its texts, until the admin lets them go |
| Of a developer | Amazon stopped the tenant, or the admin did | All its mails |
| Of everybody | 20 mailboxes and 3% of a day sent a mail back, 9 of each developer at most and without tests | Codes to unproven addresses |
| Of everybody | The same with 5% | Texts and tests too |

A developer counts for no more than 9 because 10 are the brake of that one alone. So somebody who types made up addresses into one game never holds back the others.

Every developer is a tenant of its own at Amazon. So Amazon can stop one and the others go on. Codes to unproven addresses go over one more tenant, `strangers`: whoever types wrong addresses into a game does no harm to its developer. The mails of a check have the tenant `checks`.

## 3. State and where it lives

| State | Where | Life |
|---|---|---|
| Accounts and addresses of ours | `game_mail_accounts` (`kind` is `own` or `ready`) | Until the owner removes them. A deleted game loses the passwords at once |
| Queue and history | `game_mails` | A done mail 7 days, one with a key 30 days. Its address, its values and its ticket go when it is done |
| Templates | `mail_templates`, `mail_template_versions`, `mail_template_names` | Five versions at a save, after an hour only the newest and those a mail waits with. 20 names of a template |
| Pictures | `mail_images` | As long as a template or a design of the codes shows them, and always their first day |
| Designs of the mails with codes | `mail_code_designs` | One row for each kind of a game: `reset`, `verify`, `change`. A kind without a row has the color and the logo of `mail_looks`, where 1.21.0 kept them |
| What players said no to | `mail_refusals` | With the player |
| Links | `mail_links` | Two years after the last mail with it, or with the player |
| Tickets of codes | `player_codes` (module players) | A day, the mails of a day are counted from them |
| Minutes, refused logins, accounts with nothing to send | memory (`Sender`) | Until the server stops |
| Test server, address of the site | memory, set by `configure` | Until the server stops |
| Mails over addresses of ours, for the bill | `mail_usage`, `usage_days.mails` | With the game |
| What a developer may send, what is stopped | `users.mail_day_limit`, `mail_day_plan`, `mail_stopped` | On the main, a copy on the homes. `mail_stopped_why`, `mail_stopped_at`, `mail_lifted_at` and `mail_tenant_at` only on the main |
| Names | `ready_names` on the main | With the game. After it 90 days, or not at all when nobody got a mail from it. One the admin closed stays |
| Mails handed to Amazon | `ready_mails` on the main | 30 days, with a key in place of the address and without the text |
| Mailboxes that get nothing | `ready_blocked` on the main | One that isn't there 14 days for everybody. One that sent a mail back for another reason 3 days for the texts and tests of that developer. A complaint and a "never again" have no end. The admin can open a mailbox again, but a "never again" to invitations stays |
| Who carried the proof of an address | `players.email_sure_at`, `player_codes.ours` (module players) | With the player, and with the ticket |
| Testers | `mail_testers` on the main | Until they or the developer stop it, an invitation without an answer 8 days |
| Questions for more mails | `mail_limit_requests` on the main | One for each developer, the last one |
| The switch and its check | `site_settings.ready_mail` and four columns beside it, on the main | Always |
| Our account at Amazon, brakes, room in this second | memory of the main (`Desk` in `post.cpp`) | Until the server stops, then it looks again |
| Cut pictures, small logos, QR codes that are the same for all | memory (`Kept` in `drawing.cpp`) | 16 MB together, what was used longest ago goes first. Until the server stops |

Migrations: `188_game_mail.sql`, `189_player_codes.sql`, `190_mail_templates.sql`, `191_mail_refusals.sql`, `192_mail_template_images.sql`, `193_mail_queue.sql`, `194_mail_accounts_apart.sql`, `197_mail_languages.sql`, `206_ready_mail.sql`. All rows are on the home of the game, apart from those that stand on the main above.

A row of `game_mails` has one of four states: `waiting`, `sent`, `unsure` (the server has the whole text and never answered) and `failed`. `stage` says how far it came: `connect`, `secure`, `certificate`, `blocked`, `login`, `no_login`, `sender`, `recipient`, `data`, `text`, `day_is_full`, `unsure`, `sent` from the talk, and `sending`, `account`, `password`, `template`, `no_address`, `opted_out`, `late`, `written` from this server. A mail of an address of ours has the word of the main there, like `tester_full`, `no_tester` or `bounced`, they are all in [part 3](../../../guide/en/backend-game-mail/part-3.md#the-four-answers) of the guide. `code` has the three digits of the server and nothing else of its answer.

## 4. Threads and locks

- One thread (`game_mail::run`, started in `main.cpp`) does everything with the database. The threads that send never touch it, so a slow mail server holds no connection of the database and no transaction is open while a mail is sent.
- 48 threads for accounts that answer fast, 16 for new accounts and those that took 5 seconds or more, 8 for tests. A slow server only meets other slow ones.
- `Sender::done_mutex` guards the list of finished jobs. The global `mutex` guards the test server and the flag of `wake`. `Watch` has a mutex of its own for its 256 places.
- QR codes are drawn and pictures are cut in the thread that sends the mail, or in the one of a request for a preview. The one thread that takes mails for all games only hands on what they are made of. `Kept` in `drawing.cpp` has a mutex around its map, it is free while a picture is made.
- A clock thread calls `Watch::look` every second. A cleaning thread runs `clean` once a minute with its own connection.
- The transactions of the sender wait at most 1 second for a row and 5 seconds for a statement (`kPatience`). `settle` takes the row of the account first with `NOWAIT`: a job whose account somebody holds is written down in the next round, the others don't wait for it.
- Changes of accounts and templates of one game stand in one line (`db::line_up` with `game mail <game>`), so counts and the main account are right.
- `place` never locks the row of the player. It holds the row of the account with `FOR KEY SHARE`, so an address that is taken out either has the mail or refuses it.
- A mail is taken with `FOR UPDATE SKIP LOCKED` and is free again after 15 minutes (`kLeaseMinutes`), one of an address of ours after one minute.
- A mail inside of `post::send` counts in `Desk::inside`. A main that stops lets no new one in and waits until those are written down.
- Mails of addresses of ours have 6 threads of their own on the main and 2 on a node. Texts and tests get 4 and 1 of them, the others are for codes. On the main at most 3 calls of other servers are inside at once, their threads also carry the calls of rooms.
- `post::run` is one thread on the main. It alone asks Amazon for accounts, tenants and the domain, one call in a second. It starts `listen`, a thread that waits at the queue.
- `Desk` has one mutex. Nobody asks Amazon or the database while holding it.
- All mails of one developer stand in one line on the main (`db::line_up` with `ready mail <developer>`), from whichever server they come. Only so the limits hold and one token goes out once. The line ends before Amazon is asked.

## 5. How it fails and recovers

| What happens | What the server does |
|---|---|
| The mail server is away, refuses the login or the sender, or the day is full | The account rests 5, 10, 20, 40 and then 60 minutes. Its mails lose no try |
| One mail is refused for now | Again after 1, 2, 4, 8 up to 60 minutes, 8 tries |
| One mail is refused for good | `failed`. A refused text gets 3 tries |
| Three different mails in a row with a refused text | What code sends rests 30 minutes, codes of players go on |
| No answer after the whole text | `unsure`. A code goes out once more after a minute, any other mail never |
| Five refused logins of one customer in an hour | Its accounts whose last trouble was the login, and its tests, wait |
| The database is away | The results stay in memory and are written down later |
| A result the database never takes | The mails that may have arrived become `unsure` and never go out again |
| A mail waits in a language its template doesn't have | It goes out in the first language of the template |
| A picture with a height can't be taken apart here, like one with sixteen bits for a color | It goes out as it is, the mail app cuts it |
| The logo of a QR code isn't there | The code goes out without it, it can be read the same |
| An account is removed | Mails that wait fail, one on its way is `unsure` and keeps its key until its result is known |
| The main is away | Mails of addresses of ours wait 20 seconds and lose no try. The main knows the mail by its token when it is asked again |
| Amazon doesn't answer | After three mails nobody asks for 30 seconds, then one mail finds out whether it is back |
| Amazon had the whole mail and never said yes | A code goes once more after 20 seconds. Anything else is `unsure` and isn't sent again |
| Amazon refuses a mail | The main looks at the tenant and at our account first, both looks have to be of the last two minutes. Only when both are fine it is the mail, and `failed` with `text` |
| Amazon stops a developer | All its mails wait and the developer hears it. The main looks every five minutes and lets them go when Amazon does |
| Our account or our domain has trouble, or Amazon doesn't tell three times in a row how they stand | All mails over Amazon wait, and the admin gets an alert |
| The admin closes the name of a game, or turns the addresses off | Its texts wait for a new name or for the switch, three days at most. A code that hears it from the main and every new mail go over an own account when the game has one |
| Nobody hears what came back | Texts and tests wait, codes go on. A queue that is silent for an hour and a check that didn't come back for 26 hours are alerts |
| The database of the main is away after a mail went out | The main keeps it in memory and writes it down later |
| The plan of a game ends whose codes went out from an address of ours | An own account of the game sends them, else players hear `mail_off` |
| The key file is another one | No password opens, the account rests an hour with the stage `password` and no connection is made |
| The server stops | It takes no new mails, those on their way have 8 seconds, those inside of `post::send` 6 more, what didn't start waits in its rows. After that `main.cpp` writes the meter once more, so the last mails are on the bill too |
| The server dies | Mails it had taken are free again after 15 minutes. A game it died with twice rests (`core/crashes.cpp`) |

## 6. Security boundaries

- **Who may change something.** Only the owner in person: `caller_of` refuses every request with an `Authorization` header, and on a node a ticket that wasn't given for a signed in person. Another account hears 404. Each kind of change is told to the owner with a mail of the site, at most three times in ten minutes.
- **The password.** It is locked with AES-256-GCM under the key file of the server, together with the id of the account, the host, the port and the user name (`locked_text`). `login_of` opens it only for exactly these. It is in no answer of any route.
- **Where a socket goes.** The address of every socket is looked at when it opens (`open_socket`, `may_connect`): only IPv4 of the public internet, one address for one mail. What the name said before counts for nothing.
- **What a mail server may do.** TLS 1.2 or newer with a certificate of that name is needed before the login, answers from before the TLS are forgotten, only PLAIN and LOGIN are spoken, and a server that asks for no login gets no text. A talk has 30 seconds, the answer to the text 120, all answers to one mail 64 KiB. Its words are never shown or kept, only three digits.
- **What goes into a mail.** Every address, line and name passes `forms.cpp` when it is saved and again in `write_letter`. Every body is base64. HTML is written in `page.cpp` only and every text goes through `html_text`. A look is a color of six digits, a number with limits or one of a few fixed words like the name of a font, nothing else reaches a style. A value of the kind `player` gets marks that keep it from turning into a link.
- **Where a picture comes from.** It is a PNG inside of the mail, or it lies at an `https` address on a host the developer named. A value can be a whole address only as a parameter of the kind `picture`, and only on the host of its sample (`picture_from`).
- **What a QR code holds.** The camera of a phone opens whatever looks like an address. So a code holds a link to a host of the developer with values of the kind `link` behind it, or a text of letters, digits, spaces, `-` and `_`. It is looked at again with the values in it (`filled_qr`). What a player typed never gets in, and what a code holds stands in the alt of its picture and in the text version of the mail.
- **Pictures the server takes apart.** `read_png` looks at the sides first, 1200 points at most, and unpacks to exactly the bytes they ask for or not at all.
- **The words of the mails with codes.** They are of the server and in no table. A design takes no text of the developer, no parameter, no QR code and no picture from an address. It has each of the five words exactly once, with enough contrast to the color behind it (`kReadable`), and pictures and spaces can't push them far apart (`kFarthestApart`).
- **Pictures in the panel.** `GET /api/game/mail/image` gives a picture only to the owner in person. It is a PNG this server put together, sent with `nosniff` and a policy that runs nothing.
- **What server code learns.** Never an address. Mails of code only go to an address the player proved, and never to one who said no.
- **The links below a mail.** They have a random key of 256 bits, locked with a key of this server. Opening one changes nothing. It speaks of the mailbox the mail went to.
- **Who hands mails to the main.** Only a server of the network, with a signed call, and only for games that live on it. What it says about the developer or the address of the sender counts for nothing. The main reads both from its own database.
- **What an address of ours says.** A name that looks like us, like a role or like a brand is refused, also with letters of other alphabets, letters with a mark or digits that look alike (`closed_name`, `closed_sender`). The game that sent a mail with a name keeps it for life. No own account can stand below our domain.
- **What proves an address.** An own account is a mail server of the developer. So a code that went over it proves the address to the developer and not to us. Mails with words of a developer go out from an address of ours only when a code from one of ours or Google proved it. A player who proved it the other way may do it once more (`players/codes.cpp`, `again`).
- **What a stranger gets.** A code to an address nobody proved shows neither the name of the game in its subject nor a sender name or a picture of the developer. One mailbox gets ten of them a day over all games, then one an hour.
- **Who gets tests.** The developer, and people who agreed on a page behind a link that only this server can make. The invitation has no word of the developer. Answers go to the same people and to nobody else.
- **What the main keeps about players.** No address and no text of a mail, only an HMAC that the same mailbox gives again.
- **The key for Amazon.** It is only on the main, in the settings of the server. It can send from this one domain and read this one queue ([deploy/ses.sh](../../../deploy/ses.sh)). Nodes have none.
- **Logs.** The log lines of this module name the game or the number of a mail, never an address of a player. `reason` cuts the text of a database error before the part that shows a row.

The whole picture with the other modules is in the [threat model](../../../THREAT_MODEL.md).

## 7. Limits

| Limit | Value | Where |
|---|---|---|
| Own accounts of a game | 1 Solo, 5 Studio, 100 Live and a server without limits, other plans as the admin made them | `mail_accounts` of the plan (`auth/plans.hpp`), `kMostAccounts` |
| Ports | 465, 587, 2525 | `kPorts` |
| Accounts that send at once | 2 of a game, 6 of a customer | `kOfGame`, `kOfOwner` |
| Mails over one connection | 5, a slow account 1 | `kBatch` |
| Mails of code in a minute | 10 of a Solo customer with all games, 60 of a game of the others | `kSoloPace`, `kPace` |
| Mails of code to one player | 10 a day | `kPlayerADay` |
| Mails that wait | 1000 of a Solo customer, 10000 of the others. For addresses of ours the texts of three days, 10000 at most | `kWaitingSolo`, `kWaiting`, `kLifeDays` |
| Share of the day of an account | code stops at 80%, codes to unproven addresses at 90% | `kSharePlayers`, `kShareUnproven` |
| Life of a mail of code | 3 days | `kLife` |
| Templates, pictures of a game | 50, 100 | `kMostTemplates`, `kMostImages` |
| Parts, parts beside each other, parameters of a template | 30, 3, 20 | `kMaxParts`, `kMaxBeside`, `kMaxParameters` |
| Languages, texts in one language, in all of them | 20, 64 KB, 160 KB | `kMaxLanguages`, `kMaxTexts`, `kMaxAllTexts` |
| Pictures of a template with the logos of its QR codes, places pictures stand in | 3, 10 | `kMaxImages`, `kMaxPictures` |
| QR codes of a template, what one holds | 3, 200 bytes | `kMaxQrs`, `kMaxQrText` |
| A picture | 200 KB, 1200 points on each side, 1000 points high in the mail | `kMaxImageBytes`, `kMaxPictureSide`, `kHighestPicture` |
| The pictures of a template together, as they are stored and as the mail carries them | 300 KB | `kMaxImagesOfMail` |
| The height a part gives a picture | 600 points | `kinds()` in `template.cpp` |
| Contrast of a QR code to what is behind it | 3 at least, and darker | `kScannable` |
| Pictures kept in memory | 16 MB | `kMaxKept` |
| Pictures and spaces of a mail with a code | 700 points together | `kFarthestApart` |
| A mail | 95 KB of HTML, 400 lines | `kMaxMail`, `kMaxLines` |
| Addresses of ours of a game | 1 | `game_mail_accounts_ready` in the migration |
| Mails a day over addresses of ours | 0 Solo, 1000 Studio, 10000 Live and a server without limits, other plans as the admin made them, or an approved number | `mail_day` of the plan (`auth/plans.hpp`) |
| Tests over them | 100 a day of a developer, 5 to one tester | `kTestsADay`, `kTestsATester` |
| Testers, invitations | 10, 10 a day. One a day to one address | `kMostTesters`, `kInvitesADay` |
| Codes to unproven addresses | 30 a minute of a developer, 10 a day to one mailbox | `kUnprovenAMinute`, `kUnprovenAMailbox` |
| Until a code goes once more after `unsure` | 20 seconds, once | `kOnceMore` in `sender.cpp` |
| Mailboxes of one developer that count for the brake of everybody | 9 | `kStopBounces` less one |
| Pace at Amazon | 90% of what it takes in a second, the last third for codes | `kPace` in `post.cpp` |
| A mail on its way to the main | 600 KB, 8 seconds | `kMaxBody`, `kPatience` in `ready.cpp` |
| Panel, of one owner | 60 changes and 10 tests an hour, 100 tests with an address of ours, 240 designs, 60 previews with a QR code, 120 looks and 600 pictures a minute, 120 saved templates in 10 minutes | `routes.cpp` |
| Buttons of one link | 30 a minute | `kPresses` |

## 8. How it is tested

- `backend/tests/game_mail_test.cpp`: the forms, the guard with both ends of the special ranges and their neighbours, the setting of the test server, templates of both forms with every wrong field, languages, looks, the words of the mails with codes, links, the size of a mail, pictures with every byte changed, the headers a mail may have, the names of addresses of ours, the mails of a day and the signature for Amazon.
- `backend/tests/mail_pictures_test.cpp`: PNG written and read back, broken ones, cut and small ones, a QR code against the one of another library, each shape as a camera sees it, the pictures a mail carries, values that try to lead elsewhere, and each wrong field of a QR code, a font and a picture from an address.
- `backend/tests/fuzz/picture_fuzz.cpp`: any bytes as a picture, taken apart, written again, cut and drawn into a QR code.
- `backend/tests/e2e/game_mail.py`: eighteen tests with a real server, a mail server with bad habits (`mailserver.py`), the Web SDK and the native SDK. They cover accounts, sending, refused logins, codes, moving an address, templates, languages, the designs of the mails with codes, QR codes and pictures, choices, a taken over account, a node, a server without limits, lanes, a stop, a removed account and names of templates.
- `backend/tests/e2e/ready_mail.py`: ten tests of addresses of ours with an Amazon of the tests (`amazon.py`) that checks every signature. They cover the check and the switch, names, testers, sending, who proved an address, a change of the plan and of the switch, the limits, trouble at Amazon, the brakes, and a game on a node.
- See [backend/tests/ARCHITECTURE.md](../../tests/ARCHITECTURE.md).

## 9. How to add or change

1. **A new part of a template.** Add it to `Part::Type`, to `kinds()` in `template.cpp` with its letters, looks and first values, and a case to `Writer::cell` in `page.cpp` for the HTML and the text. Every text goes through `html_text`. Add it to the unit test and to the editor of the panel, which draws the mail with the same numbers.
2. **A new mail with a code.** Add the purpose in `players/codes.hpp`, its words in `code_words`, the type in the CHECK of `game_mails.type` with a new migration, and a case where `take` picks the address. `code_look` says which design it has, a design of its own needs a kind in `kCodeKinds` and in the CHECK of `mail_code_designs.kind`.
3. **A new reason to refuse a mail of code.** Return it with `refuse` in `place` before the row is written, add its sentence in `log_line`, and put the word into the docs of the SDKs.
4. **Another limit.** The constants are at the top of `sender.cpp`, `order.cpp`, `templates.cpp`, `template.cpp`, `page.cpp`, `filling.cpp`, `picture.cpp`, `pixels.cpp`, `qr_picture.cpp`, `drawing.cpp` and `routes.cpp`, and in `qr.hpp`. The number of accounts and the mails a day of a plan are part of the plan the admin made (`auth/plans.hpp`), the limits of addresses of ours in `post.cpp`, `testers.cpp` and `ready.cpp`.
5. **A new route of the mail page.** Use `caller_of` or `designer_of`, a rule with `too_often`, and `RouteMode::Blocking`. When it changes where mails go, add its path to `tell_owner`.
6. **A new language for the lines below a mail.** A line in `kFoot` in `page.cpp`, and its name in `right_to_left` when it begins on the right.
7. **A new column.** A new migration with the next number. A new table with a `game_id` also goes into `kTables` in `games/games.cpp`.
8. **A new font or a new shape of a QR code.** A font is a line in `fonts()` in `page.cpp` and one in `mail/fonts.ts` of the panel. A shape is a name in `kQrDots` or `kQrEyes`, its drawing in `qr_picture.cpp`, and the same in `mail/qr-picture.tsx`. The unit test goes through all shapes.
9. **A new reason to hold back a mail of an address of ours.** Return `later` or `refused` with a new word in `send` or `take` of `post.cpp`, and add its sentence to `mail/words.ts` of the panel. One that holds back everybody belongs into `held_back` and `admin_view`.
