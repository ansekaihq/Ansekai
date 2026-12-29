# backend-game-mail, part 2: accounts, stored templates, the queue, the choices and the routes

## What this part is

[Part 1](part-1.md) explained how a mail is written and handed to a mail server. This part explains everything around it that is kept in the database:

1. **Accounts** (`accounts.hpp`, `accounts.cpp`): the mail addresses a developer connects, with a locked password.
2. **Templates** (`templates.hpp`, `templates.cpp`): the mails a developer puts together, their versions and pictures, and how the mails with codes look.
3. **Order** (`order.hpp`, `order.cpp`): what happens when server code calls `ansekai.mail.send`.
4. **Choices** (`choices.hpp`, `choices.cpp`): the page below every mail where a player turns mails off.
5. **Sender** (`sender.hpp`, `sender.cpp`): the thread that sends what waits.
6. **Routes** (`routes.hpp`, `routes.cpp`): the Mail page of a game in the panel, and the tab **Mail** in its settings, where the addresses are connected.

A game can also have an address of ours, like `moonfall@ansekai.games`, whose mails go over Amazon SES. It uses the same templates, the same queue and the same choices. What is different for it stands here where it matters, the rest is in [part 3](part-3.md).

Words you need:
- **Queue**: the table `game_mails`. A mail is a row, and the row says how far it came.
- **Main account**: the address the codes of players go out with, and every mail that names no address.
- **Own account** and **address of ours**: the mail account of a developer (`own` in the database), and a name below our domain (`ready`). An address of ours has no server, no login and no test.
- **Tested**: a test arrived since the server, the login or the address of the account changed. Players get nothing before.
- **Rest**: an account that sends nothing for some minutes.
- **Lane**: the fast, the slow or the test threads.
- **Home**: the server a game lives on. All of these tables are there.

## How it works from start to finish

```
owner:   connect an account -> send a test -> it is tested
player:  "forgot my password" -> ticket + row in game_mails (priority 0)
code:    ansekai.mail.send    -> checks    + row in game_mails (priority 1)

sender, each round:
   results of the threads -> rows
   accounts with a test that waits
   accounts with mails that wait: tested, not resting, within the plan, not busy,
                                  first those with codes, then whoever waited longest
   take a few mails of one account, write them, give them to a thread
   addresses of ours with mails that wait: one mail at a time, to the main (part 3)
```

## Files

### `accounts.hpp` and `accounts.cpp`: the mail accounts of a game

#### `struct Account`, `struct AccountForm`
What the panel shows of an account, and what the owner typed. `Account` has no field for the password. `AccountForm` has one: empty keeps the password that is there. `ready` says that it is an address of ours, `reply_to` where its answers go, and `texts_rest_until` until when its mails of code wait.

#### Constants
`kMostAccounts` 100 for a plan without a limit, `kMaxLogin` 256, `kMaxSenderName` 60, `kMaxPerDay` 10000000, `kPorts` 465, 587 and 2525.

#### `locked_text(id, host, port, username, password)` (private)
The text that is locked for an account: the words `game mail`, the id, the host, the port, the name and the password in lines. Because the server is in it, a row that was changed can't take the password to another server. Because the text starts with words of this server, a password that looks like a locked secret of somebody else is a password and nothing else.

#### `valid_login(text)` (private)
A name or a password: 1 to 256 bytes of UTF-8 without control characters.

#### `small_letters`, `host_of`, `text` (private)
Small ASCII letters, the host of an address like `https://name:port`, and an empty text for NULL.

#### `of_the_site(database, address)` (private)
Is the domain the name of this server or of a member of the network, or below one of them? Nobody sends as the site.

#### `one_at_a_time(database, game_id)` (private)
`db::line_up` with `game mail <game>`. Whoever counts accounts or moves the main one waits here for the others.

#### `most_accounts(plan)`
How many accounts the plan has for one game: 1, 5, or 100 when the plan names no limit. A plan nobody knows has none.

#### `accounts(database, game_id)`
All accounts, the main one first and then the oldest. That is also the order in which a smaller plan keeps them: `over_plan` is true for the ones behind the limit. An address of ours takes no place of the plan and is never behind it. `sent_today` counts the mails of the last 24 hours that didn't fail, `waiting` the ones in line.

#### `save_account(database, game_id, form)`
Saves an own account. An address of ours is saved by `save_ready` ([part 3](part-3.md#readyhpp-and-readycpp-what-the-home-of-a-game-knows)). An empty text is done, any other is the word for what is wrong: `invalid_address`, `invalid_sender_name`, `invalid_host`, `invalid_port`, `invalid_login`, `invalid_per_day`, `no_key_file`, `address_of_site`, `account_not_found`, `address_taken`, `game_not_found`, `too_many_accounts`, `password_needed`.
1. The forms are checked before anything else. Without a key file nothing is saved, the password would lie in the database as it is. `address_of_site` also stands for an address below the domain of ours.
2. In the line of the game: the address is free, and a new account has a place in the plan. The first one is the main one. When an address of ours does the work of the main one without being it, it becomes the main one first and keeps the work: a new account has no test yet, so the codes would stop until it has one.
3. A change of the host, the port or the name asks for the password again. A session somebody else holds could point the account at an own server otherwise.
4. A change of the server, the login or the address takes `tested_at` away, ends a rest and puts the account into the slow lane. Every save sets `updated_at`: an answer from the time before it neither makes the account tested nor lets it rest.

#### `delete_account(database, game_id, id)`
The row goes first, so nobody puts a mail in line for it after that. Mails that wait become `failed` with the stage `account`. One that is on its way becomes `unsure`: it keeps its key, and `finish` writes down later what became of it. When it was the main one, the oldest account that was tested takes its place.

#### `make_main(database, game_id, id)`
Makes an account the main one, one statement for each step because an index allows only one main account. An address of ours that only sends tests can't be it (`only_tests`), the codes of the players would go nowhere.

#### `forget_logins(database, game_id)`
Empties the passwords of a deleted game. Callers: `games/routes.cpp`, `network/homes.cpp`.

#### `login_of(account_id, host, port, username, sealed)`
Opens the password. It gives nothing when the value isn't locked, when it was locked for another account, server or name, or when the password is empty.

### `templates.hpp` and `templates.cpp`: templates and pictures in the database

#### Types
`Stored` (`id`, `name`, `version`, `content`) and `Listed` (what the list of the panel shows, with `updated_at` and `opted_out`: how many players want none of it). The `content` of a `Listed` is empty when this server can't read what lies there, a newer version may have saved it.

#### Constants
`kMostTemplates` 50, `kMostImages` 100, `kKeptNames` 20, `kKeptVersions` 5, `kMaxImageBytes` 200000, `kMaxImagesOfMail` 300000 bytes together, `kHighestPicture` 1000 points as it is drawn, `kFarthestApart` 700 points of pictures and spaces in a mail with a code. `kCodeKinds` are the mails with codes a developer can design: `reset`, `verify` and `change`.

#### `hex_of`, `bytes_of`, `valid_name` (private)
Bytes as hex and back, for a `BYTEA`. A template is called with small letters, digits and `-`, 40 at most, and doesn't start with `-`.

#### `content_of(text)` (private)
Reads a stored template with `read_template`, so it is checked again on its way out. One that isn't right any more is no template.

#### `remember_name(database, game_id, id, name)` (private)
Keeps the last 20 names of a template. A template that is made with an old name again is the same thing for who said no to it. When another template that is still there had this name, the name is taken from it: from then on they are two things.

#### `pictures_of(database, game_id, content, codes, wrong)` (private)
The pictures of a mail as an array for SQL, when all of them fit. They are of this game (`image_not_found`), the logo of a QR code and a picture with a height are ones `read_png` takes (`invalid_logo`, `invalid_shape`), none is drawn higher than 1000 points (`image_too_tall`), and together they are small enough (`images_too_large`). They are made here once with the samples, like for a player: what comes out counts, its bytes and its sides. In a mail with a code the pictures and spaces take at most 700 points (`words_too_far`): a player who never asked for it has to see the line that says so.

#### `templates(database, game_id)`
The list. The number of players who said no is read once for all, by the id, by the name and by the names a template had.

#### `template_by_id`, `template_by_name`, `template_version`
One template for the panel, the one code names, and the version a mail was written with.

#### `save_template(database, game_id, id, name, content)`
An empty id makes a new one. The name has to be right (`invalid_name`). It is written once in each of its languages with its samples, one that is too large with them can't be sent at all (`mail_too_large`). Then in the line of the game: its pictures fit (`pictures_of`), the name is free (`name_taken`), there are at most 50 (`too_many_templates`), and an id that is given is one of this game (`template_not_found`). The same content makes no new version. A new version is a new row and no version ever changes, so a mail that waits says what the template said when the code ordered it. Versions older than the last five go, but for those a mail waits with.

#### `delete_template(database, game_id, id)`
Mails that wait for it find nothing to say and aren't sent. The names stay, so what players said no to stays.

#### `add_image(database, game_id, data, wrong)`, `images(database, game_id, ids)`
Keeps a picture after `clean_png` and gives its id. The words are `image_too_large`, `invalid_image` and `too_many_images`. `images` gives the bytes, only those of this game.

#### `code_look(database, game_id, kind)`, `save_code_look(database, game_id, kinds, design)`
How the mails with codes of a kind look. The mail to the address an account leaves (`move`) has the design of `change`. A design is checked again on its way out. When there is none, it is the one of `code_design` with the color and the logo of `mail_looks`, where 1.21.0 kept them, or with `#5b4bff` and no logo. `save_code_look` saves one design for one kind or for several at once, after `pictures_of`.

#### `clean_templates(database)`
Versions nobody reads any more go after an hour. A picture goes when no template and no design of a mail with a code shows it, also not as a logo, but not on its first day: its template may not be saved yet. 200 of each at once.

### `order.hpp` and `order.cpp`: a mail of server code

#### `struct Order`, `struct Placed`
What the code wants: `player`, `from` (empty is the main account), `template_name`, `language` (empty is the first one of the template), `params`, `key`. What became of it: `done`, `word`, `detail`, `quiet` (the developer wants no line about it in the logs) and `reason` (a sentence for the logs, when the word alone doesn't say what to do). Neither says the address of the player.

#### Constants
`kPlayerADay` 10, `kWaitingSolo` 1000 and `kWaiting` 10000 of one customer with all games, `kMaxKey` 100 letters, `kLife` and `kLifeDays` 3 days.

#### `refuse(word, detail)` (private)
A refusal. What the code typed goes through `clean_line` before it stands in the logs.

#### `place(database, game_id, order)`
Puts a mail in line, inside of the transaction of the code. So a run that fails, or that only is a test, sends nothing. In this order:

| Check | Word |
|---|---|
| The key is at most 100 letters and clean | `invalid_key` |
| The sender is an address, and connected to the game | `unknown_sender` |
| There is an account, it is tested, has its password and is within the plan. An address of ours isn't stopped and its plan sends more than tests | `mail_off` |
| The use of the month didn't reach the limit of the developer, only for an address of ours | `over_limit` |
| The template is there | `unknown_template` |
| The template has the language or one close to it, or goes out in its first one | `no_language` |
| Every parameter is there and fits | `missing_param`, `bad_param` |
| The mail with these values has an end | `mail_too_large` |
| The player is one of this game | `player_not_found` |
| The player has an email a mail can go to | `no_email` |
| The player proved it. For an address of ours with a code that came from one, or with Google ([part 3](part-3.md#what-this-part-is) says why) | `not_verified` |
| The player didn't say no to this kind or this address | `opted_out` |
| No mail with this key went out or waits | `already_sent`, and that is `true` |
| Fewer than ten mails of code in a day | `too_many` |
| Fewer than 1000 or 10000 mails of the customer wait. For addresses of ours as many as three days can send, 10000 at most | `queue_full` |

Without a sender it is the main account, or the own one that helps out while an address of ours can't send (`sending_account`). The mails of own accounts and those of addresses of ours are counted apart.

Then it holds the row of the account until the end of the transaction and writes the row with the version of the template, the language and the values. The row of the player is only read, so two runs that write to one player don't wait for each other.

#### `log_line(placed)`
The line for the logs of the game, like `mail not sent: there is no template "gifts" (unknown_template)`. Empty for a mail that is in line and for `opted_out`: a player who wants no mails is no mistake of the code. The line for `no_language` starts with `warning: `, and it is empty when the template says that nothing is written about it.

### `choices.hpp` and `choices.cpp`: what a player turns off

Below every mail of a template stand two links to one page: no more of this kind, and no more from this address. The home of the game serves the page.

#### `struct Choice`
What one mail is about: `game`, `player`, `email`, `template_id`, `template_name` and `address` of the sender.

#### Constants
`kKeyBytes` 32, `kMaxToken` 400, `kSample` for the link of a test, `kPresses` 30 a minute for one link. `kSaidNo` is the SQL for every row that says no: by the address, by the name of the template, by its id, or by the id of one that had the name before.

#### `link_with(key)`, `key_in(token)` (private)
A link has the key of a row in `mail_links`, locked with the key `mail choices` of this server (`secrets::derived`). `key_in` opens it. A link somebody made up ends here, before anything asks the database. The address is the one of the site on a main, and the name of the server on a node.

#### `choice_of(database, key)` (private)
What a link is about now. The player is the one who has that mailbox in the game today. When nobody has it, the page says so and changes nothing. So who has an old mailbox of a player can't touch the mails of the new one.

#### `unknown`, `row`, `sample` (private)
What stands on the page: a link that doesn't work, one choice with its button, and the page of a test. The state of a choice is in words too. The page around it comes from `small_page.cpp` ([part 3](part-3.md#small_pagehpp-and-small_pagecpp-the-pages-behind-links-in-mails)): a small HTML without a script, with a policy that lets nothing run and nothing load, and `no-store`.

#### `show`, `open_page`, `press` (private)
`show` writes the page with the state of both choices. `open_page` is the GET and changes nothing: mail servers open every link to look for viruses. `press` is the POST. `what` is `template` or `address`, `wish` is `stop` or `allow`. A body with `List-Unsubscribe=One-Click` comes from the button of a mail app and stops the address. An `allow` takes back the no to this template and leaves the no to another one that is still there and had this name once.

#### `choice_link(database, choice)`
One row for a kind of mail to a mailbox, so the link of an old mail works as long as the newest one. It throws without a key file.

#### `sample_link()`, `set_site(public_url)`
The link of a test, its page only says what it is. The address of the site, set by `configure`.

#### `refused(database, player_id, template_id, template_name, address)`
Did the player say no to such a mail. Asked when a mail is ordered and again when it goes out.

#### `add_choice_routes(router)`
`GET` and `POST /api/mail/choices`. They need no login, and `site::gate` lets them through on a node and on a site that isn't open.

### `sender.hpp` and `sender.cpp`: the thread that sends

One thread has the database. It takes mails, gives them to threads that only talk to mail servers, and writes down how they went. So a slow mail server holds no connection of the database, and no mail is sent while a transaction is open.

#### Constants
| Name | Value | Meaning |
|---|---|---|
| `kFastThreads`, `kSlowThreads`, `kTestThreads` | 48, 16, 8 | The three lanes |
| `kReadyThreads`, `kReadyThreadsOfNode` | 6, 2 | Threads for mails of addresses of ours, on the main and on a node. Mails of code and tests get 4 and 1 of them, the others are for codes |
| `kOfGame`, `kOfOwner` | 2, 6 | Accounts of a game and of a customer that send at once |
| `kBatch` | 5 | Mails over one connection, a slow account sends one |
| `kCandidates` | 200 | Accounts looked at in a round |
| `kLeaseMinutes`, `kReadyLeaseMinutes` | 15, 1 | A mail that was taken is free again after this. The main knows every mail it had, so one of an address of ours can come soon |
| `kTestPatience` | 60 s | A test of an address of ours that would wait longer ends |
| `kOnceMore` | 20 s | Until a code goes once more that Amazon had and never confirmed |
| `kMaxTries`, `kMaxTextTries` | 8, 3 | Tries of a mail, and of one whose text was refused for good |
| `kTextsInRow`, `kTextsRestMinutes` | 3, 30 | Refused texts in a row let what code sends rest |
| `kMaxRests` | 4 | Rests of 5, 10, 20, 40 and then 60 minutes |
| `kRefusedLogins` | 5 | Of one customer in an hour |
| `kSlow` | 5 s | From here on an account is slow, for an hour |
| `kRound`, `kNothing`, `kReadyNothing` | 1 s, 10 s, 3 s | The pause between rounds, and until an account with nothing to send is asked again, an own one and one of ours |
| `kLastMails` | 8 s | For the mails on their way when the server stops |
| `kCleanEvery`, `kCleanAtOnce`, `kCleanRounds` | 1 min, 1000, 60 | The cleaning |
| `kPatience` | 5 s, 1 s | Longest statement and longest wait for a row |
| `kSharePlayers`, `kShareUnproven` | 80, 90 | Percent of the day of an own account |
| `kSoloPace`, `kPace` | 10, 60 | Mails of code in a minute, of a Solo customer and of a game of the others |

#### `struct Item`, `struct Job` (private)
A mail on its way with its `outcome`, and an account with a few of its mails. `saved` in a job is when the account was saved last: an answer counts for the account only as long as that is still so.

#### `struct ReadyJob` (private)
One mail of an address of ours on its way to the main. It stays in its parts, the main writes the bytes. `handed` is what the main said.

#### `of_account(outcome)`, `reason(error)`, `name_of(outcome)` (private)
Is it the account that can't send now, whichever mail it is: the stages up to the sender, and a full day. The first line of an error, the lines below it show a row of the database. The word for the column `stage`.

#### `send_all(job, watch, stopping, test)` (private)
Runs on a thread of a lane. It makes the pictures of a mail that needs drawing (`Item::draw`), beside the other jobs and never on the one thread that works for all games. It sends the mails of a job over one `Connection` and stops when the server stops, when the account can't send, or when an account of the fast lane turned out to be slow. `crashes::Running` writes down for whose game the thread works.

#### `class Paces` (private)
How many mails of code went out in the last minute, in memory. A restart gives a minute away.

#### `struct Sender` (private)
What the thread knows: the `Watch`, the finished jobs, the accounts that send now with the counts of games, owners and lanes, the mails to give back, the refused logins and the pools. For addresses of ours it has the finished mails, how many are on their way, and how many of them are no codes.

#### `login_locked(sender, owner, now)` (private)
Did this customer have five refused logins in the last hour? More would get the address of this server blocked at the provider, for every other game too.

#### `rest`, `finish`, `again`, `array_of`, `never_left` (private)
`rest` lets the account rest, each time twice as long. `finish` ends a mail and forgets the address, the ticket and the values. `again` sets the next try. `array_of` writes a list of ids for SQL. `never_left` frees the keys of mails whose account was removed and that surely didn't go out.

#### `settle(sender, database, job)` (private)
Writes down how a job went, in one transaction. It takes the row of the account first and doesn't wait for it. Then for each mail:
- This server itself failed at it: again after five minutes, a test ends.
- Not tried, or stopped by the account: it goes back and loses no try.
- Sent: done. The rest of the account ends, and a test makes it tested. An account that was slow stays slow for an hour.
- A test that failed: done, the owner stands at the page.
- Unsure: a code goes out once more after a minute, any other mail is done.
- Refused: done when it is for good, else again after 1, 2, 4 up to 60 minutes. A refused text counts at its first try, and the third in a row lets what code sends rest.

#### `struct NotSent` (private)
A mail that isn't sent after all: `template` is gone, `no_address`, `opted_out`, or `late` for a ticket that was used.

#### `template_letter(...)` (private)
Writes the mail of a template. Everything about the player is read now: the address, whether it is proven (for an address of ours by `email_sure_at`), and what the player said no to while the mail waited. The pictures of a job are read once. The HTML gets only their names, what they are made of goes into a `Drawing`. The language is the one of the row, or the first one of the template when it isn't there. The headers `List-Unsubscribe` and `List-Unsubscribe-Post` go in when the link is https.

#### `code_mail(...)`, `kind_of(params)` (private)
`code_mail` writes a mail with a code in the design of the game. The designs and the pictures of a job are read once. A code from an address of ours to a mailbox nobody proved goes without the pictures of the design. `kind_of` says which of these mails a test shows, `{"codes": "reset"}` in the `params` of its row.

#### `letter_of(...)` (private)
Writes the mail of one row, whichever kind it is: a template, a code or a test. `take` and `take_ready` both use it, so a mail looks the same from an own account and from an address of ours.

#### `drop_mail(database, id, stage)` (private)
Ends a mail that isn't sent, with its stage.

#### `take(sender, database, row, tests_only, now)` (private)
The mails that may go out for one account now.
1. The mails of the day are counted, and how much of it is left for whom: code stops at 80 percent, codes to addresses nobody proved at 90, codes to proven ones have the rest.
2. The password is opened. Without one no connection is made, and the account rests an hour.
3. The rows are taken with `FOR UPDATE SKIP LOCKED` and count as tried from here on. So a mail that ends the server runs out of tries too.
4. Each mail is written. A code is made from its ticket now, and the ticket is read again, so one that was used meanwhile sends nothing. A mail that can't be written is dropped alone, with its number in the log and not whom it was for.
5. The job goes to its lane. When the database went away in between, the mails go back in the next round.

#### `places_of_plans()` (private)
How many accounts of a game each plan lets send, as SQL: a `CASE` over all plans of the table, the deleted ones too, and the unlimited one. The ids stand in the text, the database takes none with other signs than small letters, digits and dashes.

#### `look_for_mails(sender, database, tests_only)` (private)
Accounts with mails that wait. What can't send now is left out by the query, so accounts that stand still never hide the others. Codes come before mails of code, then whoever was served longest ago. For tests the search starts from the mails: also an account that rests or isn't tested sends one.

#### `give_back`, `give_up`, `write_down` (private)
`give_back` returns mails that were taken when the database went away. `write_down` settles the finished jobs: a job whose rows somebody holds is kept for the next round, and a result the database never takes goes to `give_up`, which sets what may have arrived to `unsure`.

#### `look_for_ready(sender, database)`, `take_ready(...)` (private)
The same for addresses of ours. A round takes one mail of each address: codes and tests first, then mails of code. Mails of code wait while the address rests for them, when the developer reached the limit of the month, and above 60 a minute of a game. Nobody counts a day here, the main does. While the switch of the admin is off the main takes only codes: one that waits hears `off` and goes over an own account of the game then (`settle_ready`). Mails of code stay in line, they have three days.

#### `base64`, `hand_one(job)` (private)
Runs on a thread for these mails. It draws the pictures and calls `hand_over` ([part 3](part-3.md#readyhpp-and-readycpp-what-the-home-of-a-game-knows)). On a node it needs no database, on the main `post::send` uses the connection of this thread.

#### `settle_ready(database, job)`, `write_ready(sender, database)` (private)
Write down what the main said. `later` puts the mail back with its try, and lets the address rest for its texts or for all when the main says so. Any other answer ends the mail, `refused` with the word of the main as its stage. Two things are only for codes, because a player waits for them:
- After the first `unsure` a code goes once more, 20 seconds later (`kOnceMore`). The same code twice does no harm. The second one ends it.
- When the addresses are turned off (`off`) or the name is gone (`no_address`), the code moves to an own account of the game that can send, together with the other codes that wait for this address. `player_codes.ours` becomes false with it: from there on the code goes over a server of the developer.

A mail that was sent is counted for the bill (`usage::meter`), once and only after it is written down. Above the limit of the developer it isn't counted, only codes go out then.

#### `clean(database)` (private)
Tickets after a day, mails nobody wants any more (`late`), done mails after 7 days and with a key after 30, links two years after the last mail, and `clean_templates`.

#### `configure(config)`
Reads the test server and the address of the site. It says in the log when a test server is set.

#### `add_test(database, game_id, account_id, to, language, template_id, codes)`
Puts a test in line, to the owner, or to a tester with an address of ours. With a template it shows that one with its samples in the language, or in its first one when it doesn't have it. With `codes`, a kind like `reset`, it shows this mail with the code `ABCD EFGH`, which nobody has. Nothing when one of this account waits. A test lives 2 minutes, one that was taken at least 4 more.

#### `code_account(database, game_id)`
The account for codes as a `Sending`, from `sending_account`: the main one, tested, with a password, within the plan, and not resting for longer than 10 minutes, one of ours 9. When the main one is an address of ours that can't send, or that rests for more than a minute, an own account that can does it. Nothing when there is none, `players/codes.cpp` answers `mail_off` then.

#### `add_code(database, account_id, game_id, player_id, type, ticket_hash, locale, proven, minutes)`
Puts the mail with a code in line, in the transaction of its ticket. The code itself isn't in the row. The mail may take half of the life of the ticket.

#### `test_state(database, game_id, id)`
What became of a test, for the page that waits for it.

#### `wake()`, `run(stop)`
`wake` lets the sender look now. `run` is the thread: results, mails to give back, tests, the others, addresses of ours, and a pause of a second. It starts a thread for the clock of the sockets and one for the cleaning. When the server stops, the mails on their way have 8 seconds, then their sockets end. What didn't start waits in its rows.

### `routes.hpp` and `routes.cpp`: the mail page in the panel

#### `caller_of(request, game_id, refusal)` (private)
Who asks and for which game. Only the signed in owner: with an `Authorization` header it is a deploy key or a program and gets 401. On a node the ticket of the main has to say that it was a person. A game of somebody else is 404.

#### `too_often(rule, what, caller, refusal)` (private)
A limit of one owner: `kSaves` 60 an hour, `kTests` 10 an hour, `kReadyTests` 100 an hour for an address of ours, `kDesigns` 240 a minute, `kLooks` 120 a minute, `kPictures` 600 a minute, `kDrawings` 60 previews with a QR code a minute, `kTemplates` 120 in 10 minutes. 429 with `retryAfter`.

#### `text_field`, `number_field`, `accounts_json`, `templates_json`, `code_words_json`, `template_answer`, `base64_of` (private)
Fields that never throw, and the answers. `most` is how many own accounts the plan has, `testTo` where a test goes. Each account has its `kind`, and `ready` says that this server knows addresses of ours. When no account is the main one, `main` is true for the one that does its work. `templates_json` is what the Mail page shows: `templates` with their languages, their parameters and a `card` for a small picture, `codes` with the design and the words of each mail with a code, `feet` with the lines below a mail in every language that has its own, `fonts` with the names of the fonts, and `reach`, how many players have a proven address that this game can write to. The panel offers fonts, QR codes, and addresses and heights of pictures only when `fonts` is there: while a network gets an update, the home of a game may be older than the panel.

#### `show`, `change`, `save`, `save_one_of_ours`, `delete_one`, `main_one` (private)
The accounts. `save` is for an own one, `save_one_of_ours` for an address of ours with `save_ready`. `change` is the way of all four changes: read the body, know the caller, change, tell the owner, show how it is now.

#### `test`, `test_result` (private)
A test is put in line and the request answers 201 at once. A request that waited for the mail server of a stranger would hold a thread of this server. The page asks for the state. A test may name a template and a language, or in `codes` a kind of the mails with codes. For an address of ours it may also name in `to` who gets it. The main sends it only to the developer and to testers. At the limit of the month the answer is 402 with `over_limit`.

#### `show_templates`, `show_template`, `designer_of`, `keep_template`, `drop_template`, `keep_codes` (private)
The templates and the editor. `keep_codes` saves the design of the mails with codes, for the `kinds` the body names.

#### `keep_image`, `show_image` (private)
A picture comes as base64 in JSON and gets an id. `show_image` gives it to the editor as `image/png` with `nosniff` and a policy that lets nothing run. Its id names it for good, so a browser keeps it for a day.

#### `names_of(pictures)`, `shown(written, pictures)`, `preview` (private)
`preview` writes the mail with the same code that sends it, in the language the body asks for, or a mail with a code when it has `codes`. `drawn` makes its pictures with the samples as values and leaves them whole, the browser cuts them. A preview has no parts beside its HTML, so `shown` puts the pictures into it as `data:` once the mail is written: they don't count for how long it may be. It puts one only where `Writer` made an `<img>`, a text that names a picture stays a text. A picture from an address stays an address.

#### `tell_owner(request, user_id, game_id, status)`
A mail of the site to the owner after a change of the accounts, whatever server the game is on. The main calls it, from `change` for its own games and from `homes::forward` for the others. When a node gives no answer, that counts like a yes. Three in ten minutes for each kind of change. Only a save names an address in it, and only one that passes `strict_address`.

#### `add_routes(router)`
| Route | What it does |
|---|---|
| `GET /api/game/mail` | Accounts, limit of the plan, where a test goes |
| `POST /api/game/mail/save`, `/delete`, `/main` | Change an account |
| `POST /api/game/mail/ready` | Take an address of ours, or change its name and where answers go |
| `POST /api/game/mail/test`, `GET` | Send a test, ask what became of it |
| `GET /api/game/mail/templates`, `/template` | The list with the mails with codes, one template with its content |
| `POST /api/game/mail/template/save`, `/template/delete` | Change a template |
| `POST /api/game/mail/codes/save` | The design of the mails with codes, for one kind or several |
| `POST /api/game/mail/image`, `GET` | Keep a picture, show one |
| `POST /api/game/mail/preview` | A mail as a player gets it |

All of them are `Blocking`. A POST below `/api/game/mail` may have 640 KB (`kLargeRequestPaths` in `http/request.hpp`).

## Tables

| Table | One row is |
|---|---|
| `game_mail_accounts` | An account, an own one or an address of ours |
| `game_mails` | A mail that waits or what became of one |
| `mail_templates`, `mail_template_versions`, `mail_template_names` | A template, a version of it, a name it had |
| `mail_images` | A picture |
| `mail_code_designs` | The design of one kind of the mails with codes of a game |
| `mail_looks` | The color and the logo 1.21.0 kept for the codes of a game, they count until a kind has its design |
| `mail_refusals`, `mail_links` | A no of a player, a link below a mail |

They are described in [backend-migrations, part 2](../backend-migrations/part-2.md). The tables only for addresses of ours are in [part 3](part-3.md#tables).

## Things that bite

- **A mail is taken before it is written.** Its try counts from then on. Give it back when it didn't leave.
- **An account that is removed leaves its mails.** `game_mails.account_id` has no foreign key, a mail keeps the id of an account that is gone.
- **`updated_at` is a guard.** `rest` and the yes of a mail only change the account when it wasn't saved since. Every save sets it, so don't touch it elsewhere.
- **Don't lock the player.** `place` runs in the transaction of server code, and that code may hold rows of players itself.
- **The order of the locks is account, then mails.** `settle` and `delete_account` both keep it.
- **`mail_off` for a room** also comes from a home of an older version that knows no mails (`rooms/remote_data.cpp`). One of 1.21.0 knows mails but no languages: a call with `language` hears `no_language` from there.
- **Migrations are append-only.** A change of these tables gets the next number.

## How to change it

**A new mail with a code.**
1. Add the purpose in `players/codes.hpp` and the way it is asked for in `players/routes.cpp`.
2. Add the type to the CHECK of `game_mails.type` with a new migration.
3. Add its words to `code_words`, and the address it goes to in `take`.
4. When it gets a design of its own, add it to `kCodeKinds` and to the CHECK of `mail_code_designs.kind`. Else name the kind it looks like in `code_look`, like `change` for `move`.

**A new reason to refuse a mail of code.** Add it to `place` before the INSERT and its sentence to `log_line`. The code of games sees the word, so add it to the docs.

**Another number of accounts for a plan.** `mail_accounts` of the plan, the admin gives it when a plan is made. `places_of_plans` reads it at each round.

**A new route of the page.** Use `caller_of` or `designer_of` and a rule. When it changes where mails go, add its path to `tell_owner`.
