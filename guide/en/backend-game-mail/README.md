# backend-game-mail: the mails of games to their players

## What this module is

Ansekai is a game backend platform. A game wants to write to its players: a code for a forgotten password, a code for a new address, a gift, news. These mails don't go out through the mail server of the site. A developer connects own mail accounts to the game, and this module sends through them. Or the game takes an address of ours, like `moonfall@ansekai.games`, and its mails go over Amazon SES.

It does five things:

- **Accounts.** One, five or a hundred addresses for a game, depending on the plan. The password is locked and never shown again.
- **Addresses of ours.** One name for a game below our domain, without a server or a password. How much goes out in a day depends on the plan, and what does harm to the others is held back.
- **Codes.** A player who forgot the password, proves an address or moves to another one gets a code. The words of these mails are of the server, a game designs how they look.
- **Mails of server code.** `ansekai.mail.send` sends a template that the developer put together from parts in the panel, in the language the code picks.
- **Choices.** Below every such mail a player can turn off this kind of mail or everything from this address.

The one idea to remember: **one thread has the database, other threads talk to mail servers.** A mail is a row in the table `game_mails`. The sender takes a few rows, writes the mails and gives them to a thread that knows nothing but one mail server. So a mail server that says nothing for a minute holds back only its own mails.

An address of ours uses the same queue and the same letters. But its mails go one by one to the main, and **only the main talks to Amazon**: it has the key, and it knows what all games together sent.

Don't mix it up with [backend-mail](../backend-mail/README.md), the mails of the site to developers. Both have their own table, thread and login.

## Where it sits in the system

```
panel (owner)     -> routes.cpp  -> accounts, templates, looks of the codes
game client       -> players/codes.cpp -> add_code   -+
Luau, Kumi        -> plugins/vm.cpp -> order.cpp     -+-> game_mails -> sender.cpp -> mail server of the developer
                                                                         |
                                             address of ours             +--> ready.cpp -> post.cpp on the main -> ses.cpp -> Amazon SES
player in a mail  -> choices.cpp -> mail_refusals
tester in a mail  -> testers.cpp -> mail_testers
```

- **Who calls it.** `src/main.cpp` (`configure`, `run`, the routes, and the same of `post`), `src/players/codes.cpp` (`code_account`, `add_code`, `wake`), `src/players/routes.cpp` (`strict_address`), `src/plugins/vm.cpp` (`place`, `log_line`), `src/rooms/remote_data.cpp` (`log_line`), `src/network/homes.cpp` (`tell_owner`, `forget_logins`, `below_ours`, `try_again`), `src/games/routes.cpp` (`forget_logins`, `release_name`), `src/billing/billing.cpp` (`try_again` after a new plan).
- **What it calls.** `db::Database`, `db::Transaction` and `db::line_up`, `site::secrets` (locks the password, makes keys), `site::settings`, `auth::find_plan`, `players::codes::code_of`, `content::valid_language`, `core::ThreadPool`, `core::crashes`, `limits::Limiter`, `mail::send_to_user` (the notice to the owner), `rooms::network::call` (a node asks the main), `network::homes::push_user`, `site::aws` (signs the calls to Amazon), `site::alerts`, `usage::over_limit` and `usage::meter`, libcurl and zlib.
- **On which server.** Everything of own accounts is on the home of the game. Of an address of ours the home has the queue, and the main the names, the limits and the way to Amazon. For a game on a node the main passes the requests of the panel on, and it sends the notice to the owner. A room on another server asks the home.

## Files

| File | What it holds | Where in the guide |
|---|---|---|
| `forms.hpp`, `forms.cpp` | Strict addresses, hosts, lines, names, headers | [part 1](part-1.md#formshpp-and-formscpp-one-strict-form-for-every-text) |
| `guard.hpp`, `guard.cpp` | Where a socket may open to, the test server | [part 1](part-1.md#guardhpp-and-guardcpp-where-a-connection-may-go) |
| `smtp.hpp`, `smtp.cpp` | `Watch`, `Connection`, `Outcome` | [part 1](part-1.md#smtphpp-and-smtpcpp-the-talk-with-one-mail-server) |
| `letter.hpp`, `letter.cpp` | The bytes of a mail, the words of codes and tests | [part 1](part-1.md#letterhpp-and-lettercpp-the-bytes-of-a-mail) |
| `template.hpp`, `template.cpp` | Reads and checks a template, picks the language of a mail | [part 1](part-1.md#templatehpp-and-templatecpp-parts-become-a-mail) |
| `page.cpp` | Writes the HTML and the text of a mail, knows the fonts | [part 1](part-1.md#pagecpp-the-html-and-the-text-of-a-mail) |
| `filling.hpp`, `filling.cpp` | Values in texts, addresses and QR codes, colors | [part 1](part-1.md#fillinghpp-and-fillingcpp-values-in-a-text-and-colors) |
| `picture.cpp` | Cleans a PNG | [part 1](part-1.md#picturecpp-a-clean-png) |
| `pixels.hpp`, `pixels.cpp` | Reads and writes the points of a PNG, cuts a picture and makes it smaller | [part 1](part-1.md#pixelshpp-and-pixelscpp-the-points-of-a-picture) |
| `qr.hpp`, `qr.cpp` | Turns a text into the squares of a QR code | [part 1](part-1.md#qrhpp-and-qrcpp-a-text-becomes-a-qr-code) |
| `qr_picture.cpp` | Draws a QR code with its shapes, its colors and a logo | [part 1](part-1.md#qr_picturecpp-a-qr-code-is-drawn) |
| `drawing.cpp` | Makes the pictures one mail carries, keeps what the next mail needs again | [part 1](part-1.md#drawingcpp-the-pictures-of-one-mail) |
| `accounts.hpp`, `accounts.cpp` | The mail accounts of a game | [part 2](part-2.md#accountshpp-and-accountscpp-the-mail-accounts-of-a-game) |
| `templates.hpp`, `templates.cpp` | Stored templates, versions, pictures, the looks of the codes | [part 2](part-2.md#templateshpp-and-templatescpp-templates-and-pictures-in-the-database) |
| `order.hpp`, `order.cpp` | `ansekai.mail.send` | [part 2](part-2.md#orderhpp-and-ordercpp-a-mail-of-server-code) |
| `choices.hpp`, `choices.cpp` | The page where a player turns mails off | [part 2](part-2.md#choiceshpp-and-choicescpp-what-a-player-turns-off) |
| `sender.hpp`, `sender.cpp` | The queue and the thread that sends | [part 2](part-2.md#senderhpp-and-sendercpp-the-thread-that-sends) |
| `routes.hpp`, `routes.cpp` | The Mail page of the panel, and Mail in the settings of a game | [part 2](part-2.md#routeshpp-and-routescpp-the-mail-page-in-the-panel) |
| `ready.hpp`, `ready.cpp` | An address of ours on the home of a game, and the way of its mails to the main | [part 3](part-3.md#readyhpp-and-readycpp-what-the-home-of-a-game-knows) |
| `post.hpp`, `post.cpp` | The main's side: names, limits, answers, what came back | [part 3](part-3.md#posthpp-and-postcpp-the-mains-side) |
| `post_routes.cpp` | Its routes for developers, the admin and other servers | [part 3](part-3.md#post_routescpp-the-routes-for-it) |
| `testers.hpp`, `testers.cpp` | Who gets tests, and the page of an invitation | [part 3](part-3.md#testershpp-and-testerscpp-the-people-who-get-tests) |
| `small_page.hpp`, `small_page.cpp` | The small pages behind links in mails | [part 3](part-3.md#small_pagehpp-and-small_pagecpp-the-pages-behind-links-in-mails) |
| `ses.hpp`, `ses.cpp` | The calls to Amazon SES and its queue | [part 3](part-3.md#seshpp-and-sescpp-the-calls-to-amazon) |

Headers are in `backend/include/ansekai/game_mail/`, sources in `backend/src/game_mail/`. Migrations: `188_game_mail.sql` to `194_mail_accounts_apart.sql`, `197_mail_languages.sql` and `206_ready_mail.sql`. Tests: `backend/tests/game_mail_test.cpp`, `backend/tests/mail_pictures_test.cpp`, the fuzzer `backend/tests/fuzz/picture_fuzz.cpp`, `backend/tests/e2e/game_mail.py` with `mailserver.py`, and `backend/tests/e2e/ready_mail.py` with `amazon.py`. The tickets and codes themselves are in the players module, see [codes.cpp](../backend-players/part-1.md#backendsrcplayerscodescpp-tickets-and-codes).

Architecture: [backend/src/game_mail/ARCHITECTURE.md](../../../backend/src/game_mail/ARCHITECTURE.md). Turkish: [../../tr/backend-game-mail/README.md](../../tr/backend-game-mail/README.md).

## Key concepts

- **Own account and address of ours.** The first is a mail account of the developer (`own`), the second a name below our domain (`ready`). "Account" alone means an own one.
- **Tested.** An own account sends nothing to players before a test arrived. A new server, login or address needs a new test.
- **Main account.** Codes go out with it, and every mail of code that names no address.
- **The day.** For an own account the owner says how many mails the provider takes in a day. Mails of code stop at 80 percent, codes to addresses nobody proved at 90, the rest is for players with a proven address.
- **Lanes.** Fast, slow and test threads. A new account starts in the slow lane.
- **Rest.** An account that can't send waits 5 minutes, then longer each time. Its mails lose no try.
- **Unsure.** The mail server has the whole text and never answered. Only a code goes out again.
- **Key.** Code gives a mail a key, and the same key sends nothing twice to the same player for a month.
- **Languages.** A template has one design and its texts in up to 20 languages. Code asks for one, and the template says what happens when it lacks it: the mail goes out in the first language, or not at all with `no_language`.
- **Rows.** The parts of a mail stand in rows, up to three beside each other. Each part has its looks: font, color, size, corners, space, width, height.
- **Fonts.** A fixed list of names, for the whole mail and for a part. Mail apps load no fonts, so the list has the ones phones and computers come with.
- **QR codes.** The server draws each one as a PNG, because a mail runs nothing. It holds a link or a code. With a parameter in it each player gets one of their own.
- **Two places for a picture.** One travels in the mail and is there at once. The other lies at an `https` address, and the mail app loads it.
- **Roles.** A design of a mail with a code says where each word of the server stands and how it looks, and never what it says.
- **Strict forms.** Every text is checked when it is saved and when it is sent.
- **Three digits.** Of the answer of a mail server only its number is kept and shown.
- **Four answers.** The main says `sent`, `refused`, `later` or `unsure` to a mail of an address of ours. `later` costs the mail nothing, and after `unsure` a code goes once more.
- **Ladder.** The day of an address of ours counts for all games of a developer. Mails of code stop at 75 percent, codes to addresses nobody proved at 90, the rest is for players with a proven address.
- **Proven.** A player who typed a code proved the address. A code over an own account goes through a mail server of the developer, so for an address of ours only a code from one of ours or Google counts.
- **Testers.** Tests of an address of ours only go to the developer and to people who agreed to them.
- **Brakes.** When too many mails come back or are called spam, the mails of one developer wait, or a part of the mails of everybody.

## Reading order for a newcomer

1. This page, then "How it works from start to finish" in [part 1](part-1.md#how-it-works-from-start-to-finish), [part 2](part-2.md#how-it-works-from-start-to-finish) and [part 3](part-3.md#how-it-works-from-start-to-finish).
2. `order.cpp`: the shortest way to see all rules for a mail.
3. `sender.cpp`: `run`, `look_for_mails`, `take`, `send_all`, `settle`.
4. `smtp.cpp`: `send_once`, `hear`, `give`.
5. `forms.cpp`, `template.cpp`, `drawing.cpp`, `page.cpp` and `letter.cpp`: how a mail is written.
6. `choices.cpp` and `routes.cpp`.
7. For addresses of ours: `ready.cpp`, then `send`, `take` and `judged` in `post.cpp`, then `run` there.
8. [ARCHITECTURE.md](../../../backend/src/game_mail/ARCHITECTURE.md) for failures, security and limits, then `backend/tests/e2e/game_mail.py` and `ready_mail.py`.
