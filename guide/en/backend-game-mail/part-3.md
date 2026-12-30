# backend-game-mail, part 3: addresses of ours, over Amazon SES

## What this part is

[Part 2](part-2.md) explained how a game sends through the mail account of its developer. A game can also have an address of ours, like `moonfall@ansekai.games`. The developer types a name and that is all: no server, no password, no DNS. These mails go out over Amazon SES, and each one costs a little, like other use.

All of these addresses share one domain and one account at Amazon. When the players of one game call its mails spam, the mails of every other game end up in the spam folder too. So most of this part is about who may send and how much, and only a little about sending.

1. **Ready** (`ready.hpp`, `ready.cpp`): what the home of a game knows about its address, and how it hands a mail to the main.
2. **Post** (`post.hpp`, `post.cpp`): the main's side. It knows the names and the limits, hands the mails of all games to Amazon and hears what became of them.
3. **Post routes** (`post_routes.cpp`): the routes of the panel, of the admin and of the other servers.
4. **Testers** (`testers.hpp`, `testers.cpp`): the people a developer sends tests to.
5. **Small page** (`small_page.hpp`, `small_page.cpp`): the pages behind the links in mails.
6. **Amazon** (`ses.hpp`, `ses.cpp`): the calls to Amazon.

Words you need:
- **Address of ours**: a name below our domain. In the code and in the database it is called `ready`. The mail account of a developer is an **own account**, `own`.
- **Home** and **main**: the server a game lives on, and the server with the panel. They can be the same one.
- **Text, code, test**: the three kinds of mails. A text is a mail that server code sends, a code is one with a code for a player, a test comes from the button in the panel.
- **Proven**: the player typed a code from this mailbox before. An address nobody proved may belong to anybody. For an address of ours only a code counts that came from one, or a sign in with Google. A code over an own account goes through a mail server of the developer, so it proves the address to the developer and not to us.
- **Tenant**: how Amazon tells apart those who send through one account. Each developer is one. There are two more: `strangers` sends the codes to addresses nobody proved, for all games, and `checks` sends the mails of a check.
- **Bounce**: the mail came back. **Complaint**: somebody pressed "spam".
- **Token**: random letters that belong to one mail and stay the same in every try.

## How it works from start to finish

```
home of the game                          main                                   Amazon
game_mails
  look_for_ready, take_ready
  the mail in its parts
  hand_over  -------------------------->  post::send
    on the main: a function call            which game, which home, whose name
    on a node: /api/network/mail/send       take: every limit, then a row "sending"
                                            ses::send  ------------------------> SES
  settle_ready  <-----------------------    judged                                |
    sent, refused, later, unsure                                                  v
                                          listen  <---------------------------- queue
                                            hear: bounces and complaints
                                          run: looks, checks, counts, holds back
```

1. A mail stands in `game_mails` on the home of the game, like every mail of [part 2](part-2.md). The sender takes one of an address of ours, writes its subject, its text and its HTML, and draws its pictures.
2. `hand_over` gives it to the main. The home says what is in the mail and who gets it. It doesn't say which address the mail comes from: the main knows that by itself.
3. The main looks at the game, its developer and the receiver, goes through the limits and writes a row into `ready_mails`.
4. The main writes the bytes of the mail and hands it to Amazon.
5. The answer goes back to the home, which writes it into its queue. A mail that was sent is counted for the bill there.
6. Amazon puts later news about a mail into a queue. The main listens to it, writes bounces and complaints down and holds back who does harm.

### Who talks to Amazon

Only the main. It alone has the key, and it alone knows how much all games together sent today. A node has no key and asks the main for every mail. The settings are six lines that begin with `ANSEKAI_SES_`, described in [deploy/README.md](../../../deploy/README.md#addresses-for-games). Without them, and until the admin turns the switch on, developers see nothing of all this.

### What each side keeps

| Where | What |
|---|---|
| Home of the game | The address beside the own accounts, with the name it shows and the address for answers. The queue. How many mails a game sent in a month. A copy of what the main decided about the developer: the approved number of mails a day and what is stopped |
| Main | The names, a row for each mail of the last 30 days, blocked mailboxes, testers, questions for more mails, and the switch with its check |

The home has no list of what other games sent, so it never decides about a limit. The main keeps no address of a player: in `ready_mails` stands a key that the same mailbox gives again, and no text of a mail stays there.

### The four answers

| Answer | What it means | What the home does |
|---|---|---|
| `sent` | Amazon took it | Done. It counts for the bill |
| `refused` | It never goes out, the word says why | The mail is `failed` with this word |
| `later` | Not now. The answer says in how many seconds, and what has to wait: this mail, the texts of the address, or all its mails | The mail waits and loses no try. The address rests when more than this mail has to wait. A test that would wait longer than a minute ends with the word, somebody stands at the page |
| `unsure` | Amazon had the whole mail and never said yes | A code goes once more after 20 seconds, somebody waits for it. Any other mail is done, and so is a code the second time |

When a home never hears an answer, it asks again after 20 seconds with the same token. The main finds the row and gives the answer it has. When the end of that mail isn't known, a code goes out once more, because the same code twice does no harm. Anything else is `unsure`. Both sides count for themselves, so a code goes out twice at most. On the main only a try whose end nobody knows counts (`tries`), one that was put off costs nothing.

A code doesn't wait for something that may take days. When the answer is `off` or `no_address` and the game has an own account that can send, the code moves there, and all other codes in line with it.

The words behind an answer:

| Word | Answer | Why |
|---|---|---|
| `written` | refused | The mail isn't in its form |
| `no_address` | refused | The game lives on another server, or the receiver has no valid address |
| `no_address` | later | The game has no name, the admin may have closed it. The mails of the address wait for a new one, codes go over an own account when there is one |
| `not_verified` | refused | A text to an address the player didn't prove |
| `no_tester` | refused | A test to somebody who didn't agree |
| `bounced`, `complained` | refused | The mailbox isn't there, or its owner called a mail of this developer spam |
| `returned` | refused | The mailbox sent a mail of this developer back in the last three days. Codes go on |
| `too_many` | refused | The mailbox got ten codes in a day and nobody proved it. From then on it gets one an hour |
| `text` | refused | Amazon refused the mail itself |
| `mail_too_large` | refused | More than 600 KB on the way from a node |
| `off`, `starting`, `stopping` | later | The switch is off or the main has no settings for Amazon, the main has just started and knows too little yet, or it is about to stop |
| `game_stopped`, `stopped`, `plan` | later | The game is stopped, the mails of the developer are, or the plan only sends tests |
| `day_full`, `tests_full`, `tester_full` | later | The day of the developer, its tests, or the tests of one tester are used up |
| `total_full` | later | All games together used too much of what Amazon takes from us in a day |
| `held` | later | A brake holds these mails |
| `unchecked` | later | Nobody knows whether bounces find their way back |
| `our_trouble` | later | Something is wrong with our account or our domain |
| `tenant`, `looking` | later | The tenant is being made, or the main looks at how it stands |
| `pace`, `slow`, `sending` | later | Too many in this second, the call was too old, or this mail is on its way right now |
| `amazon_away`, `main_away` | later | Amazon or the main doesn't answer |
| `no_answer` | unsure | Amazon never said yes |

### The ladder of a day

A day is always the last 24 hours. The number of a developer counts for all games together, wherever they live: 0 on Solo, 1,000 on Studio, 10,000 on Live and on a server without limits. The admin can approve more for one developer.

The last mails of a day are for those who need them most. Whoever forgot a password waits for that code right now, news can wait until tomorrow.

| Used of the day of a developer | What stops |
|---|---|
| 75 percent | Texts |
| 90 percent | Codes to addresses nobody proved |
| 100 percent | Codes to proven addresses |

Amazon also has a number for our whole account. There the same idea holds once more:

| Used of our day at Amazon | What stops |
|---|---|
| 50 percent | Texts of developers who sent 1,000 mails or more in this day, small ones go on |
| 80 percent | All texts and tests |
| 90 percent | Codes to addresses nobody proved |
| 98 percent | Everything |

### Tests and testers

Tests don't count into the day. A developer has 100 of them a day. They go to the own address of the developer, which was proven when the account was made, and to testers.

A tester is somebody who agreed. The developer types an address, we send an invitation in our own words, and only the button on the page behind its link is a yes. A developer has at most ten testers and ten invitations a day, and an address gets one invitation a day, whoever sends it. A tester gets at most five tests a day from one developer. Every test to a tester carries a link that stops them, mail apps show it as their "unsubscribe" button. "Never again" on the page keeps every developer from inviting this address.

On Solo an address of ours only sends tests. The codes of the players then go out over an own account, when the game has one.

### The check of every day

Bounces and complaints come back over a topic and a queue at Amazon. When that way is broken, nobody notices it: mails go out and nothing seems wrong. So the main sends two mails to addresses that Amazon made for this. One always comes back as a bounce, the other as a complaint. They have a tenant of their own, `checks`: when Amazon stops another one, the check still says whether the way back works. The check is good once both found their way into `ready_mails` and our account and domain are fine.

- The admin can turn the switch on only after a good check. It belongs to the settings of that moment: another key, domain or queue needs a new one.
- The check repeats after 24 hours, and then every hour until it is good.
- 26 hours after the last good one, or when the queue didn't answer for an hour, texts and tests wait. Codes go on. Each of the two is an alert for the admin, it ends by itself.

### The brakes

| Who is held back | When | What waits | How it ends |
|---|---|---|---|
| One developer | 10 codes to addresses nobody proved came back in a day, and a tenth of all of them | These codes of this developer | By itself |
| One developer | 3 people called texts spam in a week, and one in a thousand of all who got one. Or 10 mailboxes came back, and one in twenty | All texts, `texts` | The admin lets them go |
| One developer | Amazon stopped the tenant, or the admin pressed the button | All mails, `all` | When Amazon lets the tenant go, or the admin |
| Everybody | 20 mailboxes sent a mail back in a day, and 3 in a hundred of all that got one. Of one developer 9 count at most, tests don't count | Codes to addresses nobody proved | By itself, or when the admin looked at them |
| Everybody | The same with 5 in a hundred | Texts and tests too | The same |
| Everybody | Amazon stopped the tenant `strangers` | Codes to addresses nobody proved | When Amazon lets it go |

A developer whose mails are stopped gets a mail that says why, and the admin an alert. Codes to unproven addresses never stop a whole developer: whoever types wrong addresses into a game is a stranger, and its players did nothing. For the same reason one game alone never holds back everybody: from 10 on its own brake holds it, so no more than 9 count for the others.

## Files

### `ready.hpp` and `ready.cpp`: what the home of a game knows

#### `struct Standing`, `kStandingColumns`, `standing_from(row, first)`
What decides how much a developer sends: `plan`, `approved` (a number the admin gave, 0 is none), `approved_on` (the plan it was given on) and `stopped` (`texts`, `all` or empty). `kStandingColumns` are its columns in SQL with the users as `u`, `standing_from` reads them in this order.

#### Constants
`kSharePlayers` 75 percent of a day for texts, `kMaxSenderName` 60, `kMaxBody` 600 KB for a mail on its way between servers, `kPatience` 8 s, longer than the main waits for Amazon. `kPlace` (`ready`) and `kPerDay` stand in the columns where an own account has its server, its login and its day.

#### `mail_day(standing)`, `texts_a_day(day)`
Mails a day of a developer: the number of the plan or the approved one, whichever is higher, and 0 when everything is stopped. An approved number counts as long as the plan costs at least as much as the one it was given on. It comes back when the developer goes back to that plan. `texts_a_day` is the part for texts.

#### `as_read`, `plain_letter`, `with_one_stroke`, `struct Read`, `read_as`, `holds`, `famous` (private)
They read a name like a person does: small letters, signs that look alike as the same letter, and an `i` like an `l`. `plain_letter` does that for letters of other alphabets and Latin ones with a mark (its list `kTwins`), for vowels like `é` or `ü`, and for the wide letters of East Asian fonts. Digits and signs like `0`, `1` or `$` are read as the letter they stand for too. `Read` has the words and all letters together. The lists are `kRoles` (words like `support` or `billing`, also a few Turkish ones), `kLongRoles` (roles that people also write without a dash), `kBrands` (they count as a whole word) and `kFamous` (they count wherever they stand).

#### `closed_name(text)`, `closed_sender(text)`
Would people take a name for somebody else? For the part before the `@` one word like `support` is enough, and a long one also counts at the beginning or the end of the letters. The name a mail shows may have such a word beside another one: "Moonfall Support" says whose support it is, "Support" alone doesn't.

#### `below_ours(address)`, `valid_ready_name(name)`
Is an address below our domain? Nobody connects such an own account. The main asks it also for games on nodes, only it knows the domain. A name has 3 to 32 small letters, digits and single dashes, and a dash neither begins nor ends it.

#### `struct Sending`, `sending_account(database, game_id)`
The account that sends when nobody names one: the main one of the game. An address of ours that can't send gives the job to an own account that works: when these addresses are turned off, when its name is gone, when its plan only sends tests, or when it rests for more than a minute. So a player gets a code also after a plan ended. When there is no own account, an address that rests for less than nine minutes still takes the code, it arrives in time. One that has to wait ten minutes, like when our day at Amazon is used up, doesn't: the player hears at once that no code comes. The other way round nothing helps out: an own account that rests is the business of its developer, and it takes codes as long as it rests for less than ten minutes. An address that was made on a plan without mails isn't the main one. It does the work of it once the plan has more, as long as the game has no main one. Only the main knows the switch. Another server goes by what it was told last, `off` or `no_address` in `last_stage` while the address rests for it. Callers: `order.cpp`, `routes.cpp`, `save_account`, `settle_ready` and `code_account`.

#### `struct ReadyForm`, `save_ready(database, game_id, form)`
Takes a name for the game and saves the address on the home. An empty text is done. The words are `invalid_sender_name`, `sender_name_closed`, `invalid_reply_to`, `main_away`, `game_not_found`, and those of `take_name`.
1. The name it shows and the address for answers are checked here.
2. The main is asked for the name (`take_name`), on a node over `/api/network/mail/name`. Asked again it says the same, so whatever got lost is made up for by pressing once more.
3. In the line of the game the row is written, one for each game. Saving ends a rest. It is tested at once, everybody's mails go this way. It is the main account when the game has none and the plan sends more than tests.

#### `try_again(database, user_id)`
Ends the rest of all addresses of a developer and asks about the waiting mails now. Called when a limit, a stop or the plan changed (`announce` in `billing.cpp`), on the main and on every node with a game of the developer. A larger plan may have room for what waits.

#### `struct Handed`, `handed_json(handed)`, `hand_over(main, mail)`, `main_of(database)`
`Handed` is the answer: `result`, `why`, `seconds` and `what` (`mail`, `texts` or `all`). `hand_over` calls `post::send` on the main itself, and `/api/network/mail/send` from a node. It trusts no answer blindly: only the four results count, the seconds stay below a day, anything else is `later` with `main_away`. It never throws for a main that is away. `main_of` gives the name of the main, empty on the main itself.

### `post.hpp` and `post.cpp`: the main's side

#### Constants
| Name | Value | Meaning |
|---|---|---|
| `kPatience` | 5 s, 1 s | Longest statement and longest wait for a row |
| `kTooLate` | 2 s | A call that waited longer isn't sent, its server gives up soon |
| `kMembersAtOnce`, `kMemberTextsAtOnce` | 3, 2 | Calls of other servers at once, and how many of them for texts and tests |
| `kTestsADay`, `kTestsATester` | 100, 5 | Tests of a developer, tests to one tester |
| `kUnprovenShare` | 90 | Percent of the day where codes to unproven addresses stop |
| `kUnprovenAMinute`, `kUnprovenAMailbox` | 30, 10 | These codes of a developer in a minute, and to one mailbox in a day over all games. After that one an hour |
| `kStillSending` | 15 s | Nobody works on a mail for longer |
| `kAwayInARow` | 3 | Mails without an answer until nobody asks Amazon for 30 seconds |
| `kDayOfSmall` | 1000 | Below it a developer is a small one |
| `kTextsHalf`, `kTextsEnd`, `kUnprovenEnd`, `kCodesEnd` | 0.5, 0.8, 0.9, 0.98 | The ladder of our day at Amazon |
| `kPace` | 0.9 | Of the mails a second that Amazon takes |
| `kStopBounces`, `kStopBouncesShare` | 10, 50 | Bounces that stop the texts of a developer, the share is in thousandths |
| `kStopComplaints`, `kStopComplaintsShare` | 3, 1 | The same for complaints |
| `kBrakeBounces`, `kBrakeUnproven`, `kBrakeTexts` | 20, 3, 5 | The brake for everybody, the shares are percent |
| `kBlockedDays`, `kReturnedDays` | 14, 3 | Days a mailbox gets nothing: one that isn't there, and one that sent a mail back for another reason |
| `kKeptDays`, `kRestDays` | 30, 90 | Days: a row of a mail, the name of a deleted game |
| `kStrangers`, `kChecks` | `strangers`, `checks` | The two tenants that are no developer |
| `kVerdict` | 2 min | How long a look at a tenant or at our account counts, when a mail was refused |
| `kStale`, `kDeaf` | 26 h, 1 h | Without a good check, without an answer of the queue |
| `kMaxPicture` | 100 | Letters in the name of a picture |

#### `struct Verdict`, `struct Desk` (private)
`Desk` is everything the main knows without the database, behind one mutex: the switch, how our account stands and when it said so, the brakes, the room in this second, what is on its way, and what the thread of `run` has to do. A restart forgets it and looks again. `Verdict` is how a tenant stood at the last look.

#### `later`, `refused`, `text_in`, `tenant_of`, `reason`, `from_base64` (private)
Small helpers: the two answers, a field that never throws, the name of a tenant (`u-` and the id of the developer), the first line of an error, and the bytes of a picture.

#### `class Door` (private)
Counts the mails that are inside, and lets nobody in once the server stops. The end of the server waits until those inside are written down. The threads between servers also carry the calls of rooms. So mails of other servers may take only three of them, and texts and tests two.

#### `struct Wish`, `wish_from(body, member)` (private)
The mail that a call describes. It reads only the fields it knows and checks each one. Without a valid game, token or kind there is no wish. The link to the choices has to lead to the server that called, any other one is left out.

#### `ask_for_look(tenant)`, `ask_for_tenant(tenant)` (private)
Put a tenant on the list to look at or to make. One that couldn't be made is tried again after a minute.

#### `held_back(wish, texts_of_owner)` (private)
What holds back mails of everybody: our account isn't known yet or has trouble, the check is too old, a brake is on, or too much of our day at Amazon is used. Texts and tests also wait when nobody could look at our account for an hour.

#### `no_room(wish)` (private)
The last question before a mail goes. Is Amazon there, and is there room in this second? A yes takes the room. The last third of each second is for codes. After three mails without an answer nobody asks for 30 seconds, then one mail finds out whether Amazon is back.

#### `struct Owner`, `struct Taken`, `take(database, wish, owner, to_key, came)` (private)
Goes through the limits and writes the row, in one transaction. All mails of one developer stand in one line (`db::line_up`), whichever server they come from. Only so the limits hold and one token goes out once. In this order:
1. The token: a mail that was sent or refused gives its old answer, one on its way says `sending`.
2. The mailbox: blocked for everybody, or for this developer.
3. The day of the developer, or its tests.
4. `held_back`.
5. For a code to an unproven address: 30 in a minute, the codes this mailbox got from all games, and the brake of this developer.
6. A call that is older than two seconds goes back.
7. `no_room`.

Then the row is `sending`, and the name of the game counts as used from here on.

#### `write(database, id, tries, handed, message_id)` (private)
Writes down how a try went, only for this try. A mail that Amazon surely didn't take loses its `sending_at`, so it doesn't count into the day. It loses no try either: `take` raises `tries` only for a mail that was `sending` or `unsure` before, so a code that was put off ten times still goes once more when it has to.

#### `judged(answer, wish, tenant, looked)` (private)
What the answer of Amazon means for this mail and for the others. A second that is full empties the room, a day that is full holds everything for five minutes, an unknown tenant is made and looked at. A refusal is harder: Amazon says the same for a bad mail and for a tenant it stopped. So the first refusal says `looking`, `run` looks at the tenant, and the next try knows more. How it stood before that refusal proves nothing, Amazon stops a tenant between two mails. The same holds for our own account and the domain: when the last look at them is older than two minutes, `look_now` asks for one at once and the mail waits a few seconds more. Only when all of them are fine now, the mail itself is `refused` with `text`.

#### `read_switch(database)` (private)
Is the switch on, and does the last good check belong to the settings of now?

#### `look_at_account()` (private)
Our numbers at Amazon and the state of our domain, every five minutes. One question without an answer changes nothing, the next one comes ten seconds later. After three in a row all mails wait: with a key that Amazon doesn't take every mail would be refused, and nobody would know why. It raises an alert for the admin when mails wait because of us, when Amazon reviews the account, and when half of the day is used.

#### `look_at_tenant(database, name)` (private)
Did Amazon stop a developer or let one go? It calls `stop` with `all` and `amazon`, or takes that back.

#### `make_tenant(database, name)` (private)
Makes a tenant in three calls, with a pause between them: the tenant, then our domain and the configuration set for it. False when one of them failed.

#### `begin_check(database)`, `settle_check(database)` (private)
Make the tenant `checks` and send the two mails of a check. Look whether both of the last one came back.

#### `count_bounces(database)` (private)
Counts what came back, every 30 seconds: of everybody in the last day, and of each developer in the last week. Each mailbox counts once, whoever presses "spam" ten times is one person. Tests never count.
- **Of everybody.** Mailboxes of texts and codes are counted for each developer, and no more than 9 that sent a mail back count for one (`kStopBounces` less one). From 10 on the brake of that developer holds, so this one is for trouble in many games at once. It sets `hold_unproven` and `hold_texts` and raises the alert.
- **Of a developer.** Only texts count: what a stranger makes come back is nobody's fault. What came before a stop was lifted doesn't count again.

#### `hear(database, event)`, `listen(stop)` (private)
`listen` waits at the queue of Amazon on a thread of its own. `hear` writes an event down before it leaves the queue, it comes again otherwise. A mailbox that isn't there is blocked for everybody for 14 days, it may be made again. Any other bounce only says that the server over there didn't like this mail: texts and tests of this developer don't go to it for three days, codes do. An address with a `+word` says nothing about the mailbox behind it, so its bounce never blocks that one for everybody. Whoever called a mail spam gets no more texts from this developer, the codes still come.

#### `ask_one(database, looked)` (private)
One thing that asks Amazon, if there is one to do: the look at our account every five minutes or when `look_now` asks for it, then a tenant to make, one to look at, or a check. Amazon takes one such call a second, so `run` does one in each round. After the five minute look it also asks about every developer whom Amazon stopped: nobody tells us when that ends.

#### `save_unsaved(database)`, `clean(database)` (private)
Mails that went out while the database was away are written down later. Once an hour rows older than 30 days go, blocks that ended, invitations nobody answered, and names that rested for 90 days.

#### `configure(config)`, `open()`
Read the settings. Is the switch on, with a check that belongs to it?

#### `send(mail, member)`
Hands one mail to Amazon and says what became of it. `member` is the server that calls, empty for this one. What the home says about the developer counts for nothing, the main reads it from its own database.
1. The mail is in its form, there is a place at the door, and the switch is on. A main that didn't read the switch since its start says `starting`. One without the settings for Amazon says `off` like a switch that is off, nothing will change that by itself.
2. The game lives on the server that calls and has a name. It isn't stopped, and neither are the mails of its developer.
3. A text goes to a proven address, a test to the developer or a tester.
4. The main writes the address it comes from. The name it shows and the answers are looked at again. A code to an unproven address shows no words of the developer outside of the mail.
5. The headers for the button "unsubscribe" of mail apps go in, when their link is https.
6. `take`, `ses::send`, `judged` and `write`.

#### `take_name(wish, member)`
Takes the name before the `@` for a game: `address` comes back, or `error`. The words are `ready_off`, `game_not_found`, `reply_to_unknown`, `invalid_name`, `name_reserved` and `name_taken`. A game has one name. It may change until the first mail to a player goes out, after that the game gets this one back whatever it asks for: players said no to this address or know it. A tenant for the developer is made at the same time.

#### `release_name(database, game_id)`
A game was deleted. Its name is free when nobody ever got a mail from it. Else it rests for 90 days, and only its developer gets it before that.

#### `stop(database, user_id, level, why)`
Holds back the mails of a developer (`texts` or `all`), or lets them go with an empty level. The other servers with games of the developer hear it at once, the developer gets a mail, and the admin an alert when it wasn't the admin.

#### `overview(database, user_id, email, game_id)`, `admin_view(database)`
What the settings of a game show, and the page **Mail** of the admin side: the switch, the check, our account at Amazon and what came back in a week. While the switch is off, `overview` only says `{"open": false}`. `checking` in `admin_view` is true until both mails of a check came back. What holds back everybody has a field each: `holdUnproven` and `holdTexts` for our own brakes, `strangersOff` when Amazon stopped the tenant `strangers`, `trouble` for our account and `deaf` for the queue.

#### `count_from_now(database)`, `check()`, `turn(database, on)`
The admin looked at the bounces, so older ones count no more and everybody goes on. The admin wants a check, `run` does it. The switch goes on only after a good check with these settings, off always works.

#### `close_door()`, `wait_until_quiet()`, `run(stop)`
`close_door` lets no new mail in when the server stops, `wait_until_quiet` waits up to six seconds for those inside. `run` is the thread of all this. It starts `listen` and then goes round every 1.1 seconds. It tells the admin when the check didn't come back for 26 hours and when the queue didn't answer for an hour, and takes that back when it is over. On a node and without settings it ends at once.

### `post_routes.cpp`: the routes for it

#### Constants
`kMostWanted` 10,000,000 mails a day, `kMaxPurpose` 1,000 letters, `kPageSize` 50 developers.

#### `text_in`, `number_in` (private)
Fields that never throw. A number is 1 to `kMostWanted`, or 0.

#### `member_send`, `member_name` (private)
A mail or a name of another server. The call has to be signed by a member of the network, and only the main answers.

#### `ready`, `ask` (private)
What the settings of a game show, and the question for more mails a day. Both are asked at the main, because the day counts for all games of the developer. A question needs a number above the own one (`invalid_wanted`) and a purpose of at most 1,000 letters (`invalid_purpose`). Asking again replaces the question that waits, and tells the admins only once. A suspended account can't ask.

#### `requests_json`, `senders_json`, `admin_page`, `admin_show`, `admin_change` (private)
The page of the admin: open questions, and developers with an address, 50 on a page, those who sent the most today first. `promised` adds up what all of them may send in a day: `mail_day` of each, so the plan or the approved number, and 0 for one whose mails are all stopped. `admin_change` is the way of every change: who asks, the change, then the page as it is now.

#### `set_limit`, `decide`, `change_limit`, `change_stop`, `close_name`, `open_mailbox` (private)
What the admin changes. A number can't be higher than what Amazon takes from us (`above_our_own`) and has to be above the one of the plan (`not_above_the_plan`). A stop that came from Amazon can only end there (`stopped_by_amazon`). A name that is closed is taken from its game, and nobody gets it again. `open_mailbox` lets mails go to a blocked mailbox again (`address_not_blocked` when it wasn't). It leaves an `invites` in place: whoever said never again to invitations is the only one who can take that back.

#### `add_routes(router)`
| Route | Who | What it does |
|---|---|---|
| `POST /api/network/mail/send`, `/name` | A server of the network | Hand a mail over, take a name |
| `GET /api/mail/ready` | The owner of the game | The name, the day, the tests, the testers, what is stopped |
| `POST /api/mail/limit` | A signed in developer | Ask for more mails a day |
| `GET /api/admin/mail` | The admin | The page Mail |
| `POST /api/admin/mail/check`, `/switch` | The admin | Begin a check, turn it on or off |
| `POST /api/admin/mail/decide`, `/limit`, `/stop` | The admin | Answer a question, set the number of a developer, stop the mails or let them go |
| `POST /api/admin/mail/name`, `/mailbox`, `/counts` | The admin | Close a name, open a mailbox, let older bounces of everybody count no more |
| `POST /api/mail/testers`, `/testers/remove` | A signed in developer | Invite a tester, take one out |
| `GET` and `POST /api/mail/tester` | Whoever has the link | The page of an invitation and its buttons |

The last two lines are added by `testers::add_routes`. Saving an address isn't here: `POST /api/game/mail/ready` goes to the home of the game, see [routes.cpp in part 2](part-2.md#routeshpp-and-routescpp-the-mail-page-in-the-panel).

### `testers.hpp` and `testers.cpp`: the people who get tests

#### Constants
`kMostTesters` 10, `kInvitesADay` 10 of a developer, `kInviteDays` 7 for a yes, `kTestsATester` 5, `kMaxToken` 1200, `kPurpose` (`mail testers`, for the key of the links), `kChanges` 30 a minute of a developer, `kPresses` 30 a minute for one address.

#### `link_for(owner_id, address)`, `struct Invited`, `invited_by(token)` (private)
The link of an invitation holds the developer and the address, locked with the key `mail testers` of this server. So nobody makes a link for somebody else, and the link stands in no table. `invited_by` opens it.

#### `half_hidden(address)` (private)
An address like `j***@example.com`: it says who it is to somebody who knows the person, and nothing to others.

#### `struct Caller`, `caller_of`, `show`, `invite`, `add`, `remove` (private)
The routes of the developer. Only the signed in developer, no key and no program. `invite` gives a word when it doesn't work: `invalid_address`, `own_address`, `mail_off`, `tester_known`, `tester_refuses`, `too_many_testers`, `invited_today`, `too_many_invites`. The one invitation a day counts for the mailbox, a `+word` makes no other one of it. A suspended account can't invite. The invitation is a mail of the site, not one of the game, and no word in it is of the developer.

#### `unknown`, `page`, `open_page`, `press` (private)
The page behind the link says how it stands and what can be done: agree, stop, or never again. Opening it changes nothing, mail servers open links too. `press` is the button, or the one of a mail app. "Never again" ends the tests of all developers and blocks new invitations.

#### `set_site(public_url)`
The address of the site, the links lead there.

#### `key_of(address)`
What stands for a mailbox where no address is kept: an HMAC with a key of this server. A `+word` before the `@` makes no difference, it is the same mailbox.

#### `may_get(database, owner_id, owner_email, address)`, `leave_link(...)`
Is this the developer or a tester who agreed? The same question is asked for the address of the answers. `leave_link` is the link to stop the tests, empty for the developer.

#### `list_json(...)`, `add_routes(router)`
The own address first, then the testers with their state (`confirmed`, `invited` or `late`) and how many tests each one can still get today.

### `small_page.hpp` and `small_page.cpp`: the pages behind links in mails

#### `small_page(status, tr, title, inside)`
A small HTML without a script, with a policy that lets nothing run and nothing load, and `no-store`. Whoever opens it is no user of ours, so nothing on it leads anywhere. The page of the choices ([part 2](part-2.md#choiceshpp-and-choicescpp-what-a-player-turns-off)) and the one of the testers use it.

#### `small_form(token, title, text, wish, label, quiet)`
One question with its button. The caller gives clean texts.

#### `wants_turkish(request)`
The page speaks Turkish or English like the browser.

### `ses.hpp` and `ses.cpp`: the calls to Amazon

Every function is one call to Amazon or a few, and says what came back. What that means for a mail or a developer is decided in `post.cpp`.

#### Constants
`kConnectSeconds` 2, `kSeconds` 5 for a call, `kMakeSeconds` 20 for each step of making a tenant, `kPollSeconds` 20 for the queue, `kEventsAtOnce` 10, `kMaxAnswer` 4 MB, `kMaxWords` 300 letters of an error.

#### `struct Settings`, `struct Fetched`, `end_early`, `ask(method, call, seconds, stop)` (private)
One HTTPS call over libcurl, signed by `site/aws.cpp`. `Fetched` also says whether the other side may have read the whole call: that is the difference between `Away` and `Unsure`. A server that stops ends the wait at the queue at once.

#### `mail_call`, `queue_call`, `text_in`, `struct Trouble`, `trouble_in`, `says`, `base64`, `arn_of` (private)
The calls to SES and to the queue (SQS), a field that never throws, the name and the words of an error, and the full name of a thing in the account of a tenant. SES names an error only in the header `x-amzn-ErrorType`, SQS in the body.

#### `enum class Result`, `struct Answer`
What became of a mail that was handed over. The private `meaning(fetched)` finds it from the name of the error first, then from its words.

| Result | When |
|---|---|
| `Sent` | It took the mail |
| `Busy` | Too many in this second |
| `Crowded` | Too many of ours wait there for other mail servers |
| `Full` | Our day is used up |
| `Tenant` | It doesn't know the tenant, or not with everything it needs |
| `Refused` | It took nothing, the reason isn't clear from its answer |
| `Away` | Nobody answered and nobody has the mail |
| `Unsure` | It had the whole mail and never said yes, or its own servers had trouble |

#### `no_mailbox(bounce)` (private)
Does a bounce say that there is no such mailbox? Other bounces are about the mail or the server.

#### `configure`, `configured`, `faked`, `domain`, `region`, `fingerprint`
The settings, whether all of them are there, and whether the tests answer for Amazon (`ANSEKAI_SES_URL`). `fingerprint` is the settings as one text without the secret: a check with other settings says nothing about these.

#### `struct Mail`, `send(mail)`
Hands one mail over with its tenant, the configuration set and three tags: the game, the kind and the id of the row in `ready_mails`. The id comes back with every event.

#### `make_tenant(tenant, step, arn)`, `struct Tenant`, `tenant(name, words)`
One of the three steps of making a tenant, one that is there already went well too. And how a tenant stands: `ENABLED`, `REINSTATED` or `DISABLED`.

#### `struct Account`, `account(words)`, `domain_trouble()`
How our account stands: mails a day and a second, what was sent, whether it may send and what Amazon says about it. `domain_trouble` says in words what is missing at the domain. An empty text is nothing, no text at all means that Amazon didn't answer.

#### `struct Event`, `events(ok, stop)`, `done(event)`
Waits up to 20 seconds for news about mails. Only a bounce for good and a complaint count, everything else is `Other`. `done` takes an event out of the queue.

## Tables

All of them come from `206_ready_mail.sql`.

| Table or column | Where | One row is |
|---|---|---|
| `game_mail_accounts.kind`, `reply_to` | Home | An own account or an address of ours, and where answers go |
| `mail_usage`, `usage_days.mails` | Home | Mails of a game in a month, and in a day |
| `players.email_sure_at`, `player_codes.ours` | Home | When a mail of ours or Google proved the address of a player, and whether a code went out from an address of ours. The migration fills in nothing for the players there were, see [codes.cpp](../backend-players/part-1.md#backendsrcplayerscodescpp-tickets-and-codes) |
| `users.mail_day_limit`, `mail_day_plan`, `mail_stopped` | Main, a copy on the homes | The approved number, the plan it was given on, what is stopped |
| `users.mail_stopped_why`, `mail_stopped_at`, `mail_lifted_at`, `mail_tenant_at` | Main | Why and since when, when it was lifted, and since when Amazon knows the developer |
| `ready_names` | Main | A name with its game. One that is closed stays for good |
| `ready_mails` | Main | A mail of the last 30 days, without its address and its text |
| `ready_blocked` | Main | A mailbox that gets nothing. `bounced` counts for everybody, `returned` and `complained` for one developer, `invites` for invitations |
| `mail_testers` | Main | A tester, invited or confirmed |
| `mail_limit_requests` | Main | The last question of a developer for more mails |
| `site_settings.ready_mail` and four more | Main | The switch, the last good check and its settings, the tenant `strangers`, since when bounces count |

## Things that bite

- **The token is the mail.** Every try of a mail has the same one. A new token for another try would send the mail twice.
- **The limits count `sending_at`.** It is there for `sending`, `sent` and `unsure`. Empty it only when Amazon surely didn't take the mail.
- **Proven isn't always proven.** `email_verified_at` is enough for an own account, an address of ours asks for `email_sure_at`. Use `players::sure_of`.
- **The kinds have two names.** A mail of server code is `custom` in `game_mails` and `text` in `ready_mails`.
- **Never ask Amazon or the database under `desk.mutex`.** Every mail needs it.
- **Only `run` asks for more than mails.** Amazon takes one call a second for accounts, tenants and domains.
- **New settings close the switch.** Also another key: nothing goes out until a check with it was good.
- **Two shares have the same name.** `kSharePlayers` is 75 in `ready.cpp` and 80 in `sender.cpp`, where it is for own accounts. `kTestsATester` stands in `post.cpp` and `testers.cpp`, change both.
- **The home may be older or newer than the main.** An answer it doesn't know is `later`. A node that doesn't say it took the numbers of the mails gets the account again.
- **Taking an address out keeps its name.** The row on the home goes, the name on the main stays with the game.

## How to change it

**Another number of mails for a plan.** `mail_day` of the plan, the admin gives it when a plan is made. The numbers of Studio and Live stand in the docs too.

**A new reason to hold a mail back.** Return `later` or `refused` with a new word in `send` or `take`, and add its sentence to `mail/words.ts` of the panel. When it holds back everybody, put it into `held_back` and show it in `admin_view`.

**Another limit or brake.** The constants at the top of `post.cpp`, `testers.cpp` and `ready.cpp`. `test_ready_mail_limits` and `test_ready_mail_stops` know the numbers.

**More names nobody may have.** The lists in `ready.cpp`. The unit test `names_are_nobody_else` says which names have to stay free.

**Another provider than Amazon.** `ses.cpp` is the only file that knows Amazon. Keep its functions and what `Result` means.

**How it is tested.** `backend/tests/e2e/ready_mail.py` has ten tests with a real server and an Amazon of the tests (`amazon.py`) that checks every signature. `backend/tests/game_mail_test.cpp` tests the names, the day, the headers and the signature.
