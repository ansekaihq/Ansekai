# Changelog

## 1.27.0

- Backups: `deploy/restore.sh node <name> admin@<new machine>` and `deploy/restore.sh main root@<new machine>` bring a server that is gone back out of its newest copy, on an empty machine with Debian 13 or Ubuntu 26.04. They look at the machine and its ports first, ask the other servers whether the old one still runs, show the settings that come along, and say what to change at your DNS. A run that was cut goes on with the same command. A main needs the root key of the releases on your computer, nothing else makes another machine the main. Keep the old machine switched off and don't delete it at once: `deploy/README.md` says how to see what only it has.
- Backups: `restore.sh node ... --sign-out` is for a node somebody was in. It comes back without its keys, and joins again with a code of your main. What the other one took along opens nothing from then on, and its games are still its own.
- Network: **Add a server** makes a code for a server that is in the network already, when you press that it joins again. Its old keys end with that press.
- Network: `deploy/restore.sh move <name> admin@<new machine>` takes a node that lives to another machine, at any provider. The new machine is prepared while the server runs, then its rooms end and it stands still for a minute or two. `--back` takes it back at any time, `--done` empties the old machine. When something goes wrong before it left, it runs on where it was. Your computer has to stay on until the end, and the new machine needs an address that stays. Update every server before the first move.
- Network: a server never runs on two machines. The old machine of one that moved or came back stops by itself, within a minute.
- Network: a main that comes back out of a copy gets a number, signed with your root key, and every other server keeps it. The machine from before stays closed when it wakes up again, or when it was only cut off: it charges nobody, mails nobody and gives no order. A server that never had a copy put back, or stands alone, notices nothing.
- Network: a main asks the other servers once a minute and before each charge whether it still is the main. While too few of them answer the site goes on, but no card is charged, mails from before its start wait and no release goes out. The admins hear it after ten minutes.
- Network: two machines with a copy of one disk, like a snapshot that was started beside the running main, both stop charging and the admins hear it.
- Network: games and accounts that were made on other servers since the copy come back by themselves. What two servers claim is given to nobody, and a hold, a lower limit or a given plan the copy doesn't know waits for the admin. An account that was closed before the copy was made stays closed. The new card After the restore on the Network page shows all of it.
- Network: a node that comes back out of a copy tells the main, hears every account again, and the page names the games it lost.
- Billing: nobody pays a week twice after a restore. The main asks Paddle for every event and every charge since the copy, writes them down and only then charges again. The same happens when an older backup is put back by hand on the same machine. A subscription, a top-up or a refund of that time comes back too, with the account it belongs to, or with the new one when the person signed up again meanwhile.
- Billing: a plan counts from the moment it was bought, also when Paddle could tell it only hours or days later. Use of a month in which it was paid is free then, as it should be.
- Billing: a charge of use carries its number and its month to Paddle. One that never got an answer before a restore isn't sent again by itself, the Network page has it.
- Billing: the API key of Paddle needs one more permission, to read events. The admins get an alert when it is missing, and hear within an hour that it is there.
- Backups: a locked copy is kept for four weeks on the other servers and on your computer, no longer for eight, also the ones that are there from before. Each keeps the newest three however old they are.
- Backups: `restore.sh keys` writes the list of your servers beside the second backup key, so that key opens the copies on a new computer. Run it once more with `--second <the folder of that key>`, or copy `servers` and `backup.pub` from `~/.ansekai/backup` there.
- Backups: `restore.sh try` opens the copies on your own computer when no server is left, and `restore.sh list` shows them and the release each copy is of.
- Backups: Ctrl+C ends `restore.sh` at once wherever it is, and an opened copy goes with it.
- Backups: the files of players are in the locked copies on other servers now. Each is locked once and travels once, in packs that tell a server that keeps them neither how many files there are nor what is in them. A deleted file can't be opened any more once the last copy from before is gone. There are 5 GB or a tenth of the disk for the files of one server, `ANSEKAI_COPY_FILES_MB` changes that, and the admins hear when something didn't fit or didn't come. One account that writes everything anew each day can't fill that room for the others. The `restore.sh` of 1.26.0 doesn't open these copies, use the one of this release.
- Backups: `restore.sh try` opens some of the files of players as well, and `restore.sh list` says when some are missing.
- Database: the main keeps what changes in accounts, plans, payments and settings for seven days, and `ansekai --undo` puts back what a wrong `DELETE` or `UPDATE` took: row by row, while the server goes on, without touching what changed since. It runs on the main as root, shows first what it would do and asks. Who changed something else in the same minute is always on the screen. Payments ask for the name of their table. What let somebody in before, a game its owner deleted and a charge that was never paid don't come back. `deploy/README.md` says how.
- Database: this log takes 1 GB of the disk at most, `ANSEKAI_LOG_MEGABYTES` changes that and 0 keeps none. It turns itself off with less than 2 GB left (`ANSEKAI_LOG_SPARE_MEGABYTES`), and the admins hear of it. Every night it is compared with the tables, a difference is an alert.
- New commands on a server: `ansekai --undo` and `ansekai --forget`, which takes an account that you deleted for its owner out of the log at once, `ansekai --office`, which says which main a server knows, and `ansekai --gap`, which lists what only the old machine of a main has and takes over the accounts, games and lower limits you name.
- `ansekai-release` on a main that came back out of a copy, or on the machine it took the place of, goes back to no release from before 1.27.0, which would charge without asking the other servers. On a machine whose server runs on another one now it starts no older release at all.
- Admin: put `?from=` and a short name behind any address of the site, like `/?from=news`, and the Users page shows which link each account came with and how many each link brought. It takes 1 to 32 letters a to z, digits and minus, also over Google and with pre-registration. Only the admin sees it, and nothing is kept in the browser for it.
- Privacy policy: it says what the name in such a link is for, that changes of an account stay in a log for up to 7 days, and that backups hold what was deleted for up to four more weeks. A text of your own from the page Legal isn't touched, put a sentence like that into it when your servers keep copies for each other.
- Storage: a second program can't open the store of a server that runs any more.

## 1.26.0

- Network: a network needs no ScyllaDB anymore for one bill and one plan over all its servers. Every server tells the main what accounts use there, and the main tells the servers that have a game of the same account. Until now every server without ScyllaDB gave each account the whole plan, and only what was used on the main was charged. With `ANSEKAI_SCYLLA_HOSTS` nothing changes.
- Billing: what accounts used on the other servers before this update is never charged. Each server counts from its first whole round after its own update, the Network page says since when, and a server that isn't updated yet charges and holds back nothing.
- Cloud saves: the space of a plan is one for all servers. An account that keeps more than that loses nothing, but can't save what takes more space. The home page of its games says so in one sentence, and the Network page of the admin lists these accounts and where their saves lie.
- Network: the use of one account on one server may grow by 20 dollars an hour, `ANSEKAI_USAGE_DOLLARS_AN_HOUR` changes that. More than that waits on the Network page and is charged to nobody until the admin lets it through or throws it away. The admins hear of it, and of a server that tells use of accounts that have no game there. Use from before a server counted, or from while payments were off, stays free also when it waited.
- Alerts: when the use on a server isn't counted, the alert names the server and its release and says what is missing: the update of that server, and no ScyllaDB. It comes also while payments are off, and in a network with ScyllaDB when a server stops telling it what accounts use.
- Billing: the regions a game on another server picked for its rooms count on the bill, and a main that gets another name keeps the use of its months. Going back to the release before charges nothing twice and gives nothing twice, on the main use `ansekai-release rollback` for that.
- Backups: every server can keep locked copies of two others now, so a machine that is gone for good no longer takes everything along. Each night a server locks its database, its settings and its certificates for a key only you have, and two other servers fetch it. They can keep it, not open it, and nobody can delete or read a copy on another server. Set it up once on your computer: `deploy/restore.sh keys --second <a USB stick> root@<main> admin@<node> ...`. Until you do, nothing changes and nothing leaves a server. The files of players are not in these copies.
- Backups: a server that is gone for good is left out with `restore.sh keys --gone <server>`, its copies stay in the list and still open. After a new server joined it is enough to name that one.
- Backups: `deploy/restore.sh list` shows which copies are where and how old, with the number `try --copy` takes, and `deploy/restore.sh try` opens one on your computer, starts PostgreSQL on it without a network and counts what is in it. Run it every week or two.
- Backups: an address of your choice, like a check of Healthchecks.io, hears of each new copy and tells you when none came for a day, also when the server itself is gone. `deploy/README.md` says how.
- Backups: a server that is broken into can't push good copies out. They leave by their age alone, 14 nights and 8 weeks, and never fill the disk of the server that keeps them.
- Alerts: the admins hear when the locked copy of a server fails, and when copies of another server stop coming, aren't signed as they should be or reach their limit.
- The nightly backup of a server runs at the same minute every night, between 4:00 and 4:30.
- `uninstall.sh --purge` asks apart before it deletes the locked copies of other servers.
- Docs: `deploy/README.md` names the right service to restart after the settings of Paddle changed, `ansekai-backend`.
- Network: the admin picks which servers take new games, in the setup of a server and with a switch for each server on the Network page. A server that takes none goes on with the games that live there, and it still runs rooms of other games. The page says before it switches where new games go then: to the other servers of the region, or nowhere when it was the last one.
- Panel and API: a game can only be made in a region with a server that takes new games. `POST /api/games` answers `409 region_closed` with the regions that are open, and `409 new_games_closed` when no server takes any. A call without a region goes to the region of the main while that one is open, and to the region of the oldest open server otherwise, `default` in `GET /api/regions` names it.
- Network: a server that moves to another address is found again within 90 seconds by every other server, without a restart. Until now a server could keep the address of a page that stood in front of the main for a while. An address from the name server is only tried beside the one that answers, and a server is where it answers, signed.
- Network: the firewall of a server keeps the address of another one open for a day after it answered there, also while its name leads somewhere else.
- Payments: links in the mails of Paddle open on the new page `/pay`, where somebody pays without signing in. Set `https://your.domain/pay` as the default payment link in Paddle, under Checkout settings, in the sandbox and in production. The Setup page of the admin side shows the address.
- Security: only `/pay` opens a payment that stands in an address, and it says first for whose account it is. The other pages of the panel open the one the account asked for and nothing else.

## 1.25.1

- Fixed: the first mail of a developer from an address from Ansekai could wait forever, a test stood at "Sending the test...". When Amazon didn't finish making the tenant of that developer in one go, the server never went on with it. It finishes it with the next mail now, and the log says when Amazon sends nothing for a tenant.
- Fixed: `deploy/ses.sh` stopped in the middle in an account that had none of it yet. Running it again goes on where it was.

## 1.25.0

- Admin: the admin side opens with the password, a code of the authenticator app and a code by mail, and stays open for eight hours or until it is locked. Right after a sign in with the password and the app only the mail is missing. Critical actions, like removing a server, holding an account, giving a plan, switching payments or turning sign ups off, ask for all three again: the mail names the action, its code opens this one and nothing else, and every admin hears of it afterwards. An action whose answer got lost on the way isn't done twice, the panel says that it was sent before. When somebody else moved a switch of the settings after the mail went out, it is asked anew. When mails don't arrive, `ansekai --admin-code` on the server prints a code. An admin that moves its email gives a code of the app too, and one without an email finds the field for it on every page. `ANSEKAI_ADMIN_SECOND_STEP=false`, for a server at home, turns all of it off.
- Mail: a game gets an address from Ansekai, like `yourgame@ansekai.games`, and writes to its players without a mail account of its own. 1,000 mails cost $0.20 on every plan, taken as they go out, and the page Costs shows them. Studio sends 1,000 mails a day and Live 10,000 with all games together, a quarter of it is kept for codes, and whoever needs more asks with a form. On Solo the address sends tests. Own mail accounts work as before, also beside it.
- Mail: tests from this address go to the developer and to up to ten people who said yes to them, each picks for themselves and can stop with one press.
- Mail: the server looks at what comes back. A mailbox that doesn't exist rests, a player who calls a mail spam gets no more mails of code, and a developer whose mails do harm is held back before the others feel it.
- Admin: the new page Mail turns these addresses on after a check, shows how many mails went out, what came back and who sends, and answers who needs more. `deploy/ses.sh` sets up Amazon SES for it, with a key that can do nothing else. Without it everything stays as it was.
- `ansekai.mail.send` answers `over_limit` when the use of a month reached the limit of its owner, only for an address from Ansekai. The logs say why a mail doesn't go out from there.
- Game jams: the admin gives the people of a jam a gift, a plan for 1 to 24 months or balance. It goes to everybody, to those with a game in the jam or to one person, at once or when the jam ends. The server hands it out by itself, once for each person and with a mail that says what it is and until when. The page of the jam lists its gifts, with how many got each one, and one that hasn't begun can be cancelled.
- Game jams: who makes an account with the link of a jam, by email or with Google, is in the jam right away and doesn't have to press Join. With pre-registration on, the link makes an account for each free place of the jam, never more, also when many sign up at the same moment.
- Plans stand in the database and no longer in the build, each with its name, notes, price and limits. Servers of the network hear a plan with the first account that has it. An account can take only a plan that is sold, the admin can give every one. Before a server goes back to a release below 1.25.0, no account may have another plan than Solo, Studio and Live, `deploy/README.md` says how to look.
- Admin: the new page Plans makes, changes, sells, stops and deletes plans, and types the price codes of Paddle (`pri_...`) for each of them, for the sandbox and for real money. A new plan, its limits, its codes, selling and deleting it are critical actions. One save asks for the codes once however much changed, and the price of a plan moves together with its code. When another admin changed something in between, nothing is saved: the page reads the plans again and keeps what was typed. The limits and the price of a plan change only until somebody had it, none gives less use or fewer plugin runs than Solo, a stopped plan stays with whoever has it, and one can be deleted when nobody has it any more. A code belongs to its plan for good, and for real money its month costs what the plan says. Payments begin with the first code for the environment that runs, also while its plan isn't on sale, and the question before the save says so.
- Site: the cards of the plans, the checkout, `llms.txt` and the data for search engines are written from the limits of the plans the server sells, so a new plan stands there at once. What an admin wrote on a card stays, the name and the price always come from the plan. The terms no longer name the use a plan includes, it stands with each plan.
- Panel: the page of the plans also lists rooms and regions, and a plan that isn't sold any more goes on showing what it gives.
- Admin: the Setup page has a new layout for wide and narrow screens, and a card that couldn't be loaded says so. The prices and the free trials moved from there to the page Plans.
- Payments: the price codes left the env file. The first start takes the `ANSEKAI_PADDLE_*_PRICES` lines into the database and never reads them again. Only a release below 1.25.0 still needs them, so keep them until you are sure you won't go back. A bad line is named in the log and no longer keeps the server from starting. `sell` and `trials` left `POST /api/admin/payments`, and `GET /api/admin/payments/prices` is gone.
- Payments: a subscription shows what it really pays, also after its plan got another price, and the expected revenue counts with that. One that was moved in Paddle to a price no plan has keeps its plan, its end is heard, and the admin gets an alert.
- Payments: with nothing left to sell the renewals, cancels and the page of the card go on. Until now the webhook was closed with the last price.
- Balance the admin gave stands in the history of the Balance page. On the page about revenue it stands apart and is no part of what was added, spent or held.
- Payments: a paid plan that an admin gave uses the balance of the account for what goes above it, like Solo does. Until now the games of such an account stopped at the credit of the plan although balance was left. The best plan of a month gives its credit and its plugin runs until the month ends, also after a gift or a subscription ended, and from there on the balance pays.
- Fixed: when the admin turned the free trial of a plan off, trials that were running ended too: the next time Paddle sent word of such a subscription it was charged at once, before its trial was over. Who has a trial keeps it to its last day now, only one that begins afterwards is ended.
- Fixed: while signing in was closed nobody could set a new password for a forgotten one, an admin neither. An admin gets the code by mail now, and every address gets the same answer.
- Fixed: the Plans page said that use above a plan is charged once a month. It is charged every week once it is more than a dollar, like the terms say.
- Fixed: with a free trial the summary of the payment page said "then per month" and left out the price.
- Fixed: on a server that gives everyone the unlimited plan no game opened on the other servers of its network, and the ones there kept their old limits.
- Fixed: a list inside a dialog opened behind it, like the regions in the dialog that opens a room.
- Fixed: an account that was deleted right while the server compared the use of all accounts with their limits ended that round for the others too.
- AI assistants: the docs have an address of their own, `/mcp/docs`, that needs no account and no key. Add it to Claude Code, Cursor or any other assistant that speaks MCP and ask, it searches the docs and reads the page that answers. It has these two tools and reaches nothing else of the server, takes 60 calls a minute from one address, and is closed where the docs are closed. The account page shows the address with a button to copy it.
- AI assistants: the search over the docs answers with sections and no longer with whole pages, at `/mcp` too. It takes questions in whole sentences, "rooms" finds "room", the beginning of a word is enough, and names like `ansekai.mail.send` or `AnsekaiClient` are found whole and by their parts. Each result has its heading, the text around the best place and, when the site says where its docs are, the address of the section.
- AI assistants: `read_doc` takes a heading and gives only that section.

## 1.24.1

- Game jams: the code of the jam is the only way in, also for a jam on itch.io. Nobody signs in with itch.io any more, and there is no application to set up there. The link with the code may stand on the page of the jam, so its host has to mail nobody, and the mail for the host that the admin copies says so.
- A jam is saved without asking itch.io. Only **Look up** reads its page there.

## 1.24.0

- Panel: the new page Costs shows what each game and each service cost, day by day, for any of the last twelve months, with an estimate for the month that runs. A game shows what it used, with the amount and the price of everything. The settings of a game have the same as a tab.
- Rooms and loops are counted apart from now on, and games in every region stand on the same page. A region that doesn't answer is named.
- Game jams: the admin adds jams on the new page Game Jams, and whoever takes part in one gets one more game until it is over, on top of any plan, and that game has the limits of the jam. The owner picks which game is for which jam, while making it or later in its settings. The plan and all other games stay as they are. Participants prove their itch.io account by signing in there, and join with the code of the host or with a game they sent to the jam. A jam elsewhere works with its code alone, and so does one on itch.io when itch.io keeps the server off its pages. With pre-registration on, the link of a jam makes an account at once. The admin picks which jams stand on the landing, six at most, each as a strip that opens with its picture, its logo and what it gives, and every jam has a page of its own that stands in the sitemap while it is on the landing. While a jam runs, the page Plan shows it under its own name below the plans. After it the game counts for the plan again, and nothing is deleted.
- An account that is deleted right while the server works on it no longer makes the server restart. A game key with letters no key has answers 401.
- Site: the chart of an invented launch night is gone from the landing. What is left there is measured: the ping to each region and the last 90 days.

## 1.23.0

- Mail: QR codes in templates. One holds a link or a code, also from a parameter, so each player gets one of their own. With shapes for its squares and corners, colors and a logo in the middle.
- Mail: fonts for the whole mail and for each part, from the ones phones and computers have.
- Mail: a picture can come from a URL, and code can give the address with a parameter of the new kind "Address of a picture". It only takes pictures from the domain of its sample.
- Mail: a picture can have a height. The server cuts it to that shape, so no mail app presses it together.
- Panel: Deploy keys, Player Data and Users say what comes there while they are empty, and offer the next step.
- Panel: the settings of a mail address say that a key that can only send is better than the password of a mailbox.

## 1.22.0

- Mail: a template has its texts in up to 20 languages with one design for all of them. Code picks one with `language` in `ansekai.mail.send`, in Kumi it is an input of Send mail. The template says what happens with a language it doesn't have: it goes out in its first one, or not at all with `no_language` and a warning in the logs, which can be turned off.
- Mail: a new editor for templates. Parts are dragged to their place, also beside each other, texts are typed right in the mail, and each part has its components: color, size, box, link and place. With layers, steps back, keys for everything and a color picker of our own.
- Mail: the mails with codes are designed in the same editor and stand among the templates. Their words stay, and none of them can be left out or be too pale to read.
- Mail: addresses are connected in the settings of a game, which have tabs now. The Mail page says so when none is connected, and when one stopped.
- Fixed: the preview of a mail with a picture over about 65 KB said that the mail is too long. The mails themselves went out.

## 1.21.0

- Mail: a game connects its own mail account on the new Mail page of the panel and writes to its players from its own address. A game has one address on Solo, five on Studio and up to 100 on Live. A test shows at once whether the account works, and which step of the way refused when it doesn't.
- Mail: templates are made in the panel with blocks, a color, pictures and parameters, with a preview for the computer and the phone, and nobody writes HTML for it. Code sends one with `ansekai.mail.send`, in Kumi it is the block Send mail. The answer says why a mail didn't go out, and a key keeps a mail from going out twice.
- Mail: below every mail of a template a player can turn off mails of that kind or everything from that address, and turn them on again. Only players who proved their email get such mails.
- Accounts: players set a forgotten password anew, prove their email and change it with codes by mail, once the game has an address. The SDKs have five calls for it: native 1.5.0, web 1.4.0, Godot 1.6.0 and Unity 1.5.0. Code hears `player.verified`. The list of players shows whose email is proven, and the panel can change an email.
- Site: the landing opens with a video behind its headline. Three winter scenes come with the site, each visit shows the next one, and the admin picks which are shown, in order or by chance, and adds videos of its own with a picture for the first moment, a color for the headline and a look at how it stands on a phone. Who asked for less motion or saves data gets the picture alone.
- Site: 19 new pages for people who search for a game backend: one for Godot, Unity and web games each, comparisons with Photon, Nakama, PlayFab, Colyseus, Epic Online Services, Firebase and Supabase, and Unity Gaming Services, and nine guides with code. Each has pictures and colors of its own. A comparison says near its top when the other one is the better choice, and each page lists its sources. They are in the foot of the landing, in the sitemap of ansekai.dev with their pictures and in `llms.txt`.
- Site: the title is "Ansekai • Multiplayer game backend for Godot, Unity & Web", with a description that says open source, hosted or on your own server. A site whose admin wrote words of its own there keeps them.
- Site: every picture has a text for people who don't see it and for search engines, in the language of the site, and a soft placeholder until it is loaded.
- Site: the landing promises only what a game gets. Matchmaking by skill, guilds, a ledger, roles and an export of everything are gone from its words, an admin who wrote words of its own there keeps them.
- Site: the foot of the landing and of the new pages has its links in columns.
- Site: the new pages are built once and a cache in front may keep them for a minute, the characters and the logo stay in the browser for a week, and a visitor who closed the cookie notice no longer asks the server for its language with every page.
- Fixed: a player who comes into a room right beside a ball or another body of its world can push it. Until now that body stood still on the screen of this player for as long as the player stayed.
- Fixed: a link to a section of the landing from another page, like the prices, ends at that section and no longer at the top.
- The share image, `llms.txt` and the sitemaps stay in a cache for a minute and no longer for up to an hour, so an edit of the admin shows there as fast as a closed site disappears.
- Fixed: `/favicon.ico`, a wrong path below `/models` or `/characters` and a guess like `/guess/plan-requests` get the usual 404. Until now they got an empty page of the admin side with its title, and the first ones even while the site wasn't public. Nothing of the admin side was in it.
- The panel and the docs always get the real host name from Caddy, the sitemap, `robots.txt` and the share links are written with it. Run `install.sh` again to get it.

## 1.20.1

- Fixed: a room goes on over UDP and TCP when a move, an input or an answer to a ping gets lost. Until now nothing the player sent after it arrived any more, for as long as the connection lasted.
- Fixed: a call over UDP or TCP that finds the server busy no longer stops everything behind it on its connection, it keeps its place. More than 32 calls at once on one connection are fine.
- Fixed: a player who leaves a room and joins it again at once stays in it when the leave of the old connection arrives late.
- Rooms: over UDP and TCP moves don't wait for a call that runs, like over WebTransport. An input that comes after a newer one is left out.
- Regions: a server that was in doubt for a moment doesn't count as down for the rest of the second, and not after a restart of the main either.

## 1.20.0

- Security: a 3D world or an uploaded level can't end the server any more, however its bodies lie. An ordinary level is built like before.
- Security: when the server itself ends twice in a day while code of a game runs, the code of that game rests on this server for a day, and longer when it happens again, whatever the game changes. No other game with the same code pays for it, and an account whose games did it three times rests with all of them. Its loops wait and start by themselves after that. The network page of the admin shows what rests on each server and lets it run again.
- Physics: a step of a 2D world ends with the time of the code too when thousands of bodies move fast, and walls, floors and platforms hold bodies and bullets also in a world that has no more pairs to give.
- Storage: 10,000 files, or one for every 16 KB of the plan, count for all games of an account on a server together, also for deleted ones until they are gone. Of the deleted files of an account 50,000 wait at most.
- Realtime Database: a write of a client and code that writes data of a player and then the database don't wait for each other any more.
- Accounts: guests nobody saw for long go in small steps, the game goes on beside it, and one game that fails holds up no other.
- Logs: an error of a UDP port that stays is told once in ten seconds, like it was meant.
- Panel: the account page brings somebody whose session is over to the sign in instead of an error, and the menu of an admin and the operations page fit a phone.
- Cache: a big plan with a few keys takes nothing from the memory of the other accounts on its server any more. The parts of the plans get smaller only when the accounts really use more of them than `ANSEKAI_CACHE_MEMORY`.
- Docs: the SDK page of a game and the Unity page of the docs install the package of 1.4.2.
- Site: a section for Worlds near the top of the landing, a race track beside the shapes a room checks it with. A car that cuts through the pit is taken back. The admin edits its words like the others, in both languages.
- Billing: the use of a server counts once when it goes back to 1.18.0 and comes again, and when it joins again under its name after the admin forgot it. What 1.19.0 counted twice for a server that is on 1.18.0 now or joined again is taken back at the first look, with a line in the log. A server that only tells less than before may be back from a backup, that one is left alone. Charges that were made already stay as they are. Payments that run while a network comes from 1.18.0 keep the oldest open month, and the limits hold where the bill says also after a server joined again or left.
- Rooms: a write of a room on another server is done when it is saved. When somebody holds its row it comes again for up to 30 seconds with the writes behind it, and calls and data that don't have to see any of these go on. A call that does is answered in the time it always had, the write is given up for it after 7 seconds. What is wrong for good is told in the logs once. Servers of 1.18.0 and 1.19.0 beside a new one are served like before.
- Rooms: games whose trips take long have places of their own, one game no longer holds up the trips and the starts of the others or makes their server count as silent. A room with a big world that takes more than a minute to start closes that server only for its own game.
- Rooms: a main that goes back to 1.18.0 takes shorter calls, the servers beside it send the writes of their rooms in smaller parts and lose none.
- Rooms: code that closes many rooms or adds many players on a server that doesn't answer no longer waits for each of them.
- Rooms: `ansekai.cache.increment` of a room on another server counts once when a call beside it fails.
- Rooms: the use of a room is billed once when the answer to its server gets lost, and what a server that stops used last arrives after a home that started at the same moment.
- Rooms: a player who joins the moment its match appears gets in. The room starts a little after its record is saved, joining and adding a player wait for that instead of saying `room_not_found`. Code that opens many rooms on another server has three of them started at a time, a player of the last one waits for it, and when many do most hear `busy`, which the SDKs ask again for.
- Player Data: an increment or a write with a version that another server took and didn't answer ends with `connection_lost` and doesn't run a second time.
- Database: after PostgreSQL started again, or ended a connection, the others are served at once. Until now each thread that noticed made the whole server answer 503 for a second.
- Database: a failure that may pass is 503 `database_unavailable` everywhere, also while PostgreSQL starts again or has no connection left.
- Deploy: a server goes back only to a release that answered on it. One that was put in place by an install that was cut off never counts, and when the release before doesn't answer any more an older one that did comes back. `ansekai-release rollback` stays on the release you have when the one before doesn't answer. A cut on the way back, too, ends at a release that answers.
- Deploy: while PostgreSQL doesn't take the login of the server, the disk with the files of the players is away or no release here answers, nothing counts against a release. The new one stays on trial, and its check goes on by itself every minute.
- Deploy: `ship.sh` beside a rollout that asks the same server restarts it once and not twice.
- Deploy: a release whose server can't start with the unit it brought goes back with the units of the release before.
- Deploy: Node.js is unpacked beside the one that runs, in `/opt/ansekai/nodes`, and takes its place in one step with the release that was built for it. A power cut or a full disk leaves the panel and the docs on the one they have.
- Deploy: packages that `apt` was stopped in the middle of are finished by the next start or the next install, nobody has to call `dpkg --configure -a` by hand.
- Deploy: an update brings its own `ansekai-release` before anything of the server changes, so a cut on the way from 1.18 ends like any other: the next start checks the release, goes back when it has to and does the rest.
- Deploy: links that lead nowhere and files that come and go in `/var/lib/ansekai` stop no install and no backup. What is no folder under `storage`, `cache` or `update`, and leads to none, is kept under another name, and the end of the install says so.
- Deploy: when the disk with the files of the players is away, one that `/etc/fstab`, a mount unit or the settings name, an install ends before it changes anything and says which disk, and the server doesn't start on the empty folder under it.
- Deploy: a release this server refuses, like an older one, leaves nothing here, neither its tools nor its options. `announce` gives the nodes only what answered on the main, whatever was installed since.
- Deploy: a certificate is copied to the game ports only together with its own key.

## 1.19.0

- Connections: one address has 256 connections at once on the ports of TLS, WebTransport and TCP, `ANSEKAI_ADDRESS_LIMIT` changes it. A WebSocket that says nothing gets a ping after 30 seconds and closes after 90 without an answer (`ANSEKAI_SOCKET_QUIET`), a client that reads nothing for 2 minutes, an upload that sends nothing for a minute and a connection whose last bytes nobody takes for 30 seconds close too.
- Connections: when the clients of a thread read too slowly, the ones that hold the most go before the memory they share is full, and no longer the one that happened to write. A connection over TLS gives the memory of a big answer back.
- Performance: slow requests of one game or one address have half of the threads at most, on HTTP, WebSocket, WebTransport and the link, and each address of a game stands in line by itself. A request counts to a game only with a key that was checked, anyone else counts by address.
- WebTransport: calls of a room no longer hold up the connections of other players while the room is in its step, and a connection with a lot to send at once can't stop the server any more.
- Link: the UDP port goes on after an error, the log tells one error in ten seconds.
- Link: messages that come before their turn wait in 64 KB for 10 seconds, a game has a tenth of the table of sessions and an address 512 of them, a session that never sends a packet goes after 30 seconds.
- Network: what a node answers the panel goes on as JSON or as the bytes of a file, whatever the node calls it, and nothing in it runs in the browser. Anything else is `node_failed`.
- Network: a call to another server has one time for connecting, writing and the answer, 15 seconds in all. A server that hangs or stops reading holds up only the calls to itself, and an answer is 32 MB at most. A change that may have arrived is not sent a second time, the panel says that the server doesn't answer.
- Network: a server the admin took out hears nothing more of the main: no accounts, no requests of the panel, no players. Its connections close, and its games show as down.
- Network: a name server that is slow or doesn't answer no longer holds up calls to other servers, and it no longer closes the ports of a server. An address that changes stays open for ten more minutes, and `ansekai-firewall` takes one address in two spellings for one.
- Network: a server whose clock was ahead and went back is seen alive after its next start. News of a new or a dead server reaches the others within seconds again, and a server asks for a name it doesn't know. Its question and the answer with the certificate fit in one frame of the network.
- Network: a call over QUIC keeps its request until the other side has all of it, and a connection whose streams are used up is followed by a new one.
- Network: a call over QUIC starts with the name and a signature of its member, a port that anyone reaches keeps nothing for a stranger. Servers from before this get HTTP from each other in place of QUIC until both are updated.
- HTTP: a control character inside a line of a request is refused, and none leaves in a header.
- Plugins: a plugin has at most 256 rpcs. A statement of a run that waits a second for a row another run holds, or takes 3 seconds, ends the run and the log says why. Hooks and jobs of a game wait in lines of their own, so its jobs don't push out its sign ins, and a game has 2 of the 8 threads they run on.
- Loops: all loops of a game wait for the database at most ten times the code time of the plan in a second, and hold 2 of the 4 threads of loops.
- Rooms: all rooms of a game share a time on the threads of a server, 500 ms a second with Solo, 2,000 with Studio and 4,000 with Live. Rooms that take more tick late and the log says so. A step that waits too long for the database is lost and logged, it no longer counts toward the failures that end a room or stop a loop. A key of the state has to be UTF-8, another one is an error of the code and no longer ends the room.
- Rooms: a plugin or a loop that opens rooms in other regions waits two seconds at most for all of them together. A room that didn't start closes at once and doesn't count for the plan, and a server that didn't answer is not asked for the next ones for ten seconds.
- Deploy: a new server shows a setup code at the end of `install.sh` and `ship.sh --new`, the setup page asks for it.
- Deploy: the backups are in `/var/backups/ansekai`, which only root reads. The ones in `/var/lib/ansekai/backups` go after their 14 days, a job that copies them needs the new folder. The README tells how a backup goes back.
- Deploy: `release.sh` takes a member only by an address, leaves out an answer whose signatures don't hold and asks the next member when a package isn't the right one.
- Deploy: what root runs belongs to root, also what came from a clone, a package or the archive of Node.js. Root waits for no file of the server, and a server can't put off its own update.
- Deploy: the docs run as a user of their own without the secret of the frontend, Caddy gives them their pages on `127.0.0.1:3002`, `--docs-api-port` moves it.
- Deploy: with `--cloudflare` its addresses are free of the limits on 80 and 443 only. The Caddyfile is replaced once Caddy takes the new one. `uninstall.sh --purge` takes every user, script and folder along.
- Deploy: `ansekai.env` has `ANSEKAI_SCYLLA_USER`, `ANSEKAI_SCYLLA_PASSWORD` and `ANSEKAI_SCYLLA_CA`.
- Releases: the nodes get a release only once it answered on the main itself, and a server gives another one only what passed its health check there. `install.sh --release` that fails or waits for its rooms shows nothing to the network, and `announce` takes only a release that answered on the main.
- Releases: a server says it runs what it runs, also after it went back to the release before, and a node counts as done in a rollout only when it says its health check passed. The rest waits while no node that took the release runs it. **Try again** installs the same release once more.
- Releases: a node that starts goes on with the release it has and then takes the one of the network like in a rollout: only one whose canary ran it long enough, with its units and scripts, after its rooms ended, and it goes back by itself. A renewed certificate restarts the server without looking for a release.
- Releases: a node counts as done in a rollout only with the units and scripts of the release. An `ansekai-release` up to 1.18 takes only the files when it starts, so the main gives it a release only in the minutes after the rollout asked; a node that has only the files stops the rollout with a message, `ship.sh` brings the rest.
- Releases: the wait for the rooms ends at its deadline whatever the server does, and at once when the server stops or keeps dying, so the release that mends it gets in.
- Deploy: an install goes on when its terminal goes, the log is `/var/lib/ansekai-release/install.log`. One that is stopped in its health check puts the release before back, and what a power cut left undone is finished by the next start.
- Deploy: every file `install.sh` writes, `ansekai.env` with the mail server and the keys of Paddle too, is the old one or the new one after a cut, and so are a list of release keys and its signature. A half list from before is replaced by the next one.
- Deploy: the locks of an install, a backup and a build are root's alone in `/var/lib/ansekai-release/locks`. The docs a release keeps from the one before are copied with the rights of their own user.
- Deploy: a server systemd no longer starts comes back with the release before, and a moment without an answer of systemd ends no wait for the rooms.
- Deploy: a server held with `/etc/ansekai/hold-release` refuses `ship.sh` and `install.sh` before anything changes. A masked unit and a file that is a link to `/dev/null` stay switched off.
- Deploy: the packages of the system get their updates only after the rooms ended, on Ubuntu too, where needrestart restarted PostgreSQL and the server.
- Deploy: a server that built its own code stays as it is when the migrations of its first package fail. The docs keep working through an install that stops at Caddy.
- Releases: a node that went back and gets that release under a new number with `announce` isn't installed again.
- Deploy: `install.sh` waits for the locks of apt, and a download or an SSH of `ship.sh` that went silent ends.
- Deploy: `release-keys.sh` works with OpenSSL 3 and newer, and signs a list before it replaces the last one.
- Releases: the migrations of a release run before the switch, while the server before still answers. They hold nobody back while they wait for a table, and a release whose migrations fail changes nothing. `ansekai --migrate` does the same by hand.
- Releases: an install that stops half way, a power cut included, ends on a release that answers. An update the main asked for goes on after a restart of the machine, and two updates at once wait for each other without cutting rooms.
- Releases: health means that the server and the panel answer for ten seconds from one process, a server that keeps dying is no longer taken for a good one.
- Releases: a node that has the release of an `announce` already only takes its new number, a rollback of the network no longer stops at it.
- Alerts: a backup of the database that failed, one whose result can't be read, or none for two nights, is told, in whatever language PostgreSQL says why. A node whose PostgreSQL is away tells the main, an alert no channel took goes again after a minute, and one that goes wrong takes no other along.
- Deploy: a backup looks for room before it writes, takes the ones older than 14 days away first and always leaves the newest three.
- Deploy: the limits of `ansekai-guard` count an IPv6 /64 as one address, with ten times the limit for the /48 around it.
- Deploy: `push.sh` stops at a server that installs releases before it copies a file.
- CLI: `url` in `ansekai.json` is enough only for a site you named once with `--url` or `ANSEKAI_URL`, for another one it asks. A link in the repository that leads out or nowhere is refused.
- Accounts: a new password, a new email and a second step that is turned on end everything that opened the account before at one moment, also a sign in, a code or a token that is on its way. A code that went to an address the account left opens nothing. The mail about a new password says how many deploy keys go on.
- Accounts: turning the second step on also signs the programs of that admin out, they connect again.
- OAuth: a refresh token names its line, so a copy that comes back ends it however old it is. Revoking and taking a program back end a pair that is made at the same time too.
- Payments: use only has a price while payments run, however late a server tells it. What accounts used while they were off is never owed, on the balance or on a card, holds no game back and is in no mail, and everybody starts with the whole credit of the plan. What was owed before payments stopped is owed again when they go on.
- Payments: turning them on or off is quick with any number of accounts. Use counts once every account was measured, a few seconds later; while ScyllaDB doesn't answer nothing is charged or held back, and the admins hear of that and of a server that doesn't tell its use.
- Payments: a month of Solo is paid from the balance only, never by the card of a plan taken later.
- Payments: use in the sandbox of Paddle and in production counts apart.
- Payments: the prices of Paddle are read by a thread of their own, a Paddle that hangs holds up nobody. The site shows its own prices until they are there.
- Payments: a gift, an end and a change of a subscription at the same moment all count, whichever comes last. A refund that comes before its payment, or with it, is taken off the balance.
- Payments: the first subscription of an account keeps its trial when another one comes, and a trial that was canceled is never charged.
- Payments: an account that has two subscriptions sees both on the Plans page and the admins hear of it. A cancel ends both, taking it back keeps the one the page shows.
- Payments: a Paddle that hangs holds three requests at most, the next one gets `paddle_busy` and tries again.
- MCP: answers and pieces of pages end after a whole letter, a search with letters outside of ASCII no longer fails.
- Panel: the packages it is built with are up to date, `npm audit` finds nothing.
- CI and builds: Node.js, Godot, the actions, the images, the Python of the tests and the keys of the apt repositories are named by their hashes.
- Kumi: a control character before a digit in a text stays a character of its own in the code Kumi writes.
- Network: a new server joins with a code the admin makes under **Add a server** on the Network page. It works once and for an hour, may be for one address only, and carries the address and the key of the main, so a server that joins trusts nobody else. The key of the network no longer lets anyone join, it only opens the releases, and the page doesn't show it anymore. `ANSEKAI_NETWORK_KEY` takes a join code now and `ANSEKAI_NETWORK_SEEDS` is gone; servers that joined already notice nothing. The admin hears of every server that joins.
- Network: the Network page says for every server whether it reaches PostgreSQL and ScyllaDB.
- ScyllaDB: a cluster with a login works. Its user and password go into **ScyllaDB login** on the Network page, the main keeps the password locked and hands it to every node; `ANSEKAI_SCYLLA_USER` and `ANSEKAI_SCYLLA_PASSWORD` do it for one server. `ANSEKAI_SCYLLA_CA` turns on TLS.
- ScyllaDB: every server signs the use it writes with its member key, and bills and limits count only rows of members that are signed right, never below zero.
- Network: **Make new keys** on the Network page changes the key of gossip and the one for releases on every server, for when somebody was in one of them.
- Network: a call between members names its receiver and is good once. The secret of a member alone gets no keys from the main anymore, the question is signed too. A member the admin forgot is forgotten on every server, with its key.
- Network: an alert of a node says which node it is from, and a node has 20 open problems and 20 notices in an hour. A node that answers nonsense no longer stops a rollout for the others.
- Rooms: a deploy key or the token of a program gets the cheat reports of a game on another server without the emails of its players too.
- Network: the ten seconds a beat of a room may be late count once for a room and not with every beat, and a room is in a beat once.
- ScyllaDB: while it stays silent a request waits for it once and not for every question, and nobody asks for two seconds.
- Billing: what was used above a plan stays owed when the overage limit goes down before the weekly charge. A lower limit holds what comes after it.
- Billing: a charge that was refused twice, one without a subscription and a chargeback stop the use above the plan until they are paid. The account page says what is open, **Try again** charges it once more; a payment taken back through the bank waits for the bank. On the last day of a canceled subscription nothing above the plan is used anymore, its last charge was made already.
- Billing: a new subscription counts only with the proof its checkout got from this server and a price that is sold, or was until a day ago. Any other gives nobody a plan and the admin hears of it. A second trial whose payment is refused ends at once.
- Billing: a charge goes to Paddle from one place at a time, a cancel and the weekly run can't both send it. An account opens 20 checkouts and customer pages in an hour.
- Billing: a game that was made and deleted within a week frees no region for the rooms of a Solo account.
- Synced objects: the template of a room says the shape, the center, the speed, the step and the skin of each prefab, in the new **Synced objects** card. What a client sends about them no longer counts. Once the card has an entry players can't make a prefab without one (`unknown_prefab`); of a template without entries only the speed is checked, 10 m/s, and no walls. The log of the room names what is missing. **Games with synced objects have to fill the card in.**
- Synced objects: the moves of an object together may claim the time that really went by and a quarter of a second, not every move by itself. An object of the world that a player holds goes on at 33 m/s at most when it lets go, and another player takes it by how fast it really goes.
- Synced objects: a player makes 16 objects at once and then 2 a second (`too_many_spawns`), and one far from its others and its last place only once in 5 seconds after the first 8 (`too_soon`). Objects that come and go between two steps are told to nobody, and a player only hears that an object is gone when it had it on its screen.
- Synced objects: in a room with an interest radius a player without an object sees nothing, or what is around its last one. `ansekai.room.spectate(player, on)` lets one see everything.
- Rooms: a kicked player's objects go with it, what it held is free again, and it can join again 3 seconds later like the docs say. The place of a player counts when it says hello too (`room_full`), and a player has one ticket for a room at a time.
- Rooms: a player that floods its room fills its own part of the messages, the moves and the pongs of the others still come through. A join and a leave that follow each other before the room steps are told once.
- Rooms: one game has 1,000 lines of the logs and the cheat reports of rooms between two writes, the lines of cheats count for the 20 a second of a room.
- Matching: rooms open on threads of their own, a game that opens many or waits for a server no longer holds up the matches of others and the beats of rooms. 5,000 players wait in one line and 10,000 in a game, above it `rooms.match` gets `line_full`.
- Performance: a call with the id of a player or an account finds it by the index of the ids. Compiled code of plugins, loops and rooms shares 128 MB, the code nobody ran for the longest goes first.
- Worlds: what the bodies of a file name together has a limit, 6 million vertices, 16.8 million samples of heightfields and 1 million points of convex shapes, also when many bodies name the same data. The shapes of a version take 256 MB at most, and so do the worlds of all open rooms of a game on one server. A version kept from before that is over one of these no longer opens a room, export a smaller one. A game uploads one file at a time and 120 in an hour, an upload keeps the room on the disk like a file does.
- Projects: 50 plugins, loops and templates, 20 deploy keys, the open rooms and the running loops of a plan hold when many requests come at once too.
- Storage: a game has 10,000 files, or one for every 16 KB of the cloud saves of its plan when that is more, and 10,000 empty folders; above it an upload gets `too_many_files`.
- Games: nothing new goes into a locked game or one of a held account, a world and a file of the panel included. A purged game takes its content and its deploy keys along, content of games purged before this no longer counts in the cloud saves.
- Cache: reading a key on disk that ran out no longer holds up the cache of everyone, and a server with a big cache on disk starts at once.
- Security: a program that registers with OAuth keeps each of its addresses whole, one with a comma was stored as two. An address has only the letters an address may have, and it is checked again when a sign in starts, on the consent page and when the user answers. The panel leaves only for an address that isn't a script.
- Security: the codes in mails have 8 letters and digits in place of 6 digits. A code belongs to its email: once an address got 5 mails while a code lives, a new ticket takes the code of the newest one, so a stranger who asks for resets no longer closes the way of the owner.
- Security: wrong passwords of a developer account no longer lock its owner out. After 50 wrong ones from everywhere each address has 3 tries, an address of the owner included, and right passwords don't count. This machine counts too.
- Security: players have the same protection in every game, without limits of its own too: 10 wrong passwords for one player and 50 for a game from one address in 15 minutes, then `rate_limited`. Many players behind one address sign in as before.
- Security: the ID token of a Google player signs in once, the same client may send it again for 2 minutes.
- Security: wrong codes of the second step are counted before they are compared, and those of someone who only has the password no longer keep the admin waiting in a browser it used before. Recovery codes have 16 letters, using one tells the admins. A server whose secrets of nodes or admins are locked with another key doesn't start.
- Security: `POST /api/setup` asks for the setup code that `install.sh` prints, when `ANSEKAI_SETUP_TOKEN` is set.
- Mail: codes go out before everything else, 4 mails at a time, and a code that ran out isn't sent any more. An address signs up 30 times an hour at most. The mail about a plan request names the account, its words stay on the admin page.
- CI: the end to end tests no longer fail now and then on a busy machine. The files of a deleted world or game are seen on their way to the trash, the sweep could take them before the test looked; a player that plays on gets 5 seconds for its 20 ticks. Under the sanitizers a time a server must keep is 3 times longer (`E2E_SLOWER`), and the server of `test_file_limit` runs without the vptr check of UBSan, which needs a descriptor to look at an object and reported every type as wrong without one. ThreadSanitizer leaves libcrypto alone like the Cassandra driver: OpenSSL 3 reads its shared tables without a lock, two TLS starts on two threads looked like a race.
- Storage: the bytes of a deleted or replaced file stay on the disk for two days, also those of a deleted player or game, so a backup of the database from the night before still finds them. They go earlier when the disk gets short, and 2 GB or 10,000 of them wait for one game at most. When the disk is short the biggest go first. `ANSEKAI_KEEP_DELETED` changes the two days, in seconds.
- Storage: once a day a server compares its files with its database, `ANSEKAI_FILE_CHECK` changes how often, in seconds. Bytes no row names go after six days, files without their bytes are an alert to the admins: a backup that was put back shows what doesn't fit.
- Storage: an upload brings the bytes it named and no more, and ends within 12 hours. After its first five minutes it has to bring 16 KB a second, a slower one gets `upload_too_slow`. The bytes of one that was refused go at once, and one whose database is away at its end gets a 503.
- Storage: deleted files, the cleanup of the store and the cache have threads of their own. Timers of plugins and the counting of usage no longer wait for them.
- Storage: an alert says when the log of the file store is broken, like after a power cut, also when only its last changes are missing. The server goes on with everything it could read.
- Worlds: a world that is uploaded again just when its old file leaves the disk keeps its bytes, and an upload brings them again when they are missing.
- Cache: a smaller limit for a game, clearing it and making room for the saves of an account no longer hold up the cache of everyone. Out of the keys on disk of a game the ones nobody used for the longest go first.
- Cache: a deleted player takes its keys along, also those without an end.
- Cache: a key counts with all it takes in memory, about 0.4 KB besides its name and its value, and a key on disk counts there too with its name and about 0.6 KB. A cache of many small keys holds fewer of them than before.
- Cache: a player has 1000 keys in a game, a new one above that takes the place of its oldest.
- Cache: when the plans of all accounts give more memory than `ANSEKAI_CACHE_MEMORY`, every part is smaller by as much, whoever came first, and the admins get an alert.
- Cache: an account whose plan got smaller drops what is too much at once.
- Plugins, loops and rooms: `string.find`, patterns, `string.split` and `table.sort` end with the time of the code too, however long their texts are, and so does an answer or a value of the state with many tables.
- Plugins, loops and rooms: when the server itself ends while code runs it remembers which code that was. Code it ended with twice in a day doesn't run again until it changes or the server gets a new version, its log says so. The admins get an alert with the game each time.
- Plugins, loops and rooms: code that filled its memory leaves none of it behind. An error is told up to 2000 bytes and is never empty, and what isn't text in an error or a log line becomes a sign for it.
- Loops: a loop somebody starts just when its game is stopped doesn't run.
- Loops: a version that breaks while it says goodbye no longer marks the one after it as stopped.
- Physics: a step ends with the time of the code, also with thousands of bodies in one place. Bodies can come and go without a step in between, and a world holds exactly `maxBodies`. A 2D world with thousands of bodies in one place steps much faster, once it has all pairs it may have it looks for no more.
- Rooms: a step of the world of a room has 200 ms, a world that takes longer five times in a row ends its room.
- Rooms: a removed key of the state leaves the screen of every player, also of one on UDP that got the key a moment before. The room remembers 10,000 removals and 1 MB of them, a player that missed more gets the whole state.
- Rooms: the name of a part in `ansekai.history` is a text of 1 to 128 characters.
- Performance: deleting many players, files, nodes or texts at once counts what they took once and not for each of them, 18,000 rows take 0.03 seconds in place of 13. A deleted game goes in small steps that hold nobody back.
- Database: a statement that takes too long ends by itself with `database_unavailable`, everyone else goes on and no server counts as down for it.
- Player Data: a write for a player who was just deleted gets `player_not_found`, for server code too.
- Player Data: a sum that no number can hold is refused with `not_a_number` and the number from before stays. A value like that from before comes back as null and no longer closes the data of its player.
- Player Data: the data of a player is lent once to the server of its room, in whatever letters the code writes the id, and what is no id is no player there too.
- Player Data: code that writes several players in one run, like a gift from one to another, goes through at once also when one of them plays on another server or saves at the same moment. It waited three seconds and failed.
- API: an id is written in small letters, one with capitals is refused.
- API: JSON goes 64 lists and objects deep at most, a deeper body gets `invalid_request`. The `id` of a call to `/mcp` is a text, a number or null.
- HTTP: the answer to a `HEAD` has no body.
- Database: when the connection breaks in the middle of a run or a request nothing of it is kept, whatever the code catches, and the next one starts on a new connection.
- Rooms: when the home of a game is away for a while, like for a restart, its rooms on other servers go on. What they wrote waits there and arrives when the home is back, and the home gives them 30 seconds to be heard before it closes one. Writes a home refuses wait for a minute too, then they are given up and the admins hear of it.
- Rooms: a server that is slow or gone holds up only its own games. The word of the rooms to other servers, their writes and the changes for their copies go on beside it.
- Rooms: a server that starts again counts its changes on, the first ones are no longer taken for old ones. When code of the home writes the data of a player who plays elsewhere, neither writes over the other; a change that comes too late is named in the log of the room and is an alert.
- Rooms: a server closes only rooms of its own games on another one. No room starts while a server stops, a player who waits for a match stays in line, and the last changes have 30 seconds to leave.
- Rooms: a call of a room that waits for the home of its game takes no thread there, and has its answer or an error after ten seconds. A game that writes without a pause no longer holds up the calls of other games on that server, nor its own.
- Rooms: what a game keeps on another server than its home has a limit in memory and not only in number: 32 MB for the writes and calls that wait, 32 MB for the copies of what it read and 128 MB for the data of its players. A write above it gets an error, a player above it is reached over the network.
- Rooms: a room that a plugin, a loop or another room opens starts once their run is saved. It finds what the run wrote before, and there is none when the run fails. A server that can't start it is told in the logs of the game, `ansekai.rooms.create` gave its id already.
- Rooms: a room without a `tick` on another server goes on with a handler that waited for the home as soon as the answer is there, it waited for the next event of a player.
- Rooms: a write of a room reaches the home once and in its order, also when the answer of a trip gets lost, a trip comes late or the server of the room starts again.
- Rooms: a server of 1.18 loses no write of its rooms beside a main of this version. When the main has no room for them they come again.
- Rooms: `ansekai.data.get` and `list` in a room on another server no longer give an old value after code of the home used the data of the player.
- Network: a server that didn't answer once is called over TCP or QUIC again after ten seconds, also when calls to it never stop. They stayed on HTTP until then.
- Network: a call to another server whose answer got lost isn't sent a second time, unless doing it twice changes nothing. A sum was added twice and a room opened twice then.
- Player Data: many players in rooms on other servers no longer slow down the writes of every game when their servers say that they still hold them.
- Network: a server that was taken out loses its connections over QUIC too, within two seconds.
- Network: the name of a server the admin forgot stays free, also when the main wrote down in that moment that it was gone. A fresh server under the name could get `name_taken`.
- Network and WebTransport: an error of a UDP port is in the log and the port goes on receiving.
- Network: a server whose clock was more than a week ahead once is seen alive again, the others show it the number it signed then.
- WebTransport: a player that closes its session and keeps the connection leaves its room at once.
- WebTransport: a session may open 64 streams at once and no longer 64 in its whole life, a game that loads its files one by one gets all of them. A connection that closed frees what it held at once, and a handshake ends after 15 seconds.
- Start: a server reads what its last run left before its first port opens. An error at the end of the start ends the process, systemd starts it again at once.

## 1.18.0

- Status: a restart of the main, like an update with `install.sh --release`, opened an outage of every region of its other servers. Its first check ran before gossip had read its members; a region gossip hasn't heard of yet is unknown now, not down.
- Login: the step of the authenticator code says where the code comes from, shows how many seconds the code on the phone has left, takes it in six boxes and goes on by itself after the sixth digit. A recovery code has its own switch on the card.

## 1.17.0

- Security: register and upgrade told anyone with the public key of a game whether an email had an account in it, as often as they asked. One address gets that answer 100 times an hour in a game now, then `rate_limited`; signing in isn't counted.
- Network: a server that still holds games can't be forgotten, a fresh install under its name would hold them with none of their data. The admin deletes them first, or removes the server so its name stays taken.
- Sync: a ball glued to the feet on the floor goes back to the server. A body only pushes, so a held object that keeps coming toward the body of its holder is taken back and that player rests a second; pushing it along goes on as before.
- Privacy: a server without ScyllaDB drops log lines and cheat reports older than 30 days too, a game that stopped printing kept its old ones for ever.
- Landing: the stories section had made-up quotes. It is empty and off by default, and it shows only rows with a quote and a name.
- Docs: Errors tells the limit on `email_taken`, Synced objects tells that a ball glued to the feet goes back.
- Security: the secrets of `site_settings` (the network secret, the ticket and member keys, the Telegram token and the Discord webhook) are locked in the database with AES-256-GCM, under a key in `/etc/ansekai/secret.key`. `install.sh` makes the file, a server that has none makes it at its start. What was plain is locked at the next start. Back the file up apart from the database, a copy of the database on another server needs it. A server whose database is locked with another key doesn't start, it would make new keys over the ones it can't read. `release.sh` opens the network secret with the same file, `install.sh` adds `python3-cryptography` for it.
- Security: an admin without a second step sees only its setup on the first visit, no other route of the admin side opens until the authenticator app is on. `ANSEKAI_ADMIN_SECOND_STEP=false` turns it off.
- Security: the gossip key, the secrets the main keeps for its nodes and the authenticator secrets of admins are locked with the same key too, what was plain is locked at the next start. Keep `secret.key` apart from the backups of the database: a backup that leaks with its key gives both.
- CI: a link of the markdown that leads nowhere fails the Docs workflow.

## 1.16.1

- Security: the reader of world files found fields of a shape with `[]` on a JSON that can't change, a file without the `type` of a shape or the `offset` and `count` of a part read past the end of a map, and a free account could crash the server with one save from the panel. It finds them now. `tests/fuzz/world_fuzz` reads any file a panel could save, the nightly fuzzing runs it.
- Sync: the code of a room wins over a player that holds an object of the world: `setPosition`, `setRotation`, `setVelocity` or `addImpulse` take it back from the player first, a ball put back in the middle after a goal stays there.
- Sync: a held ball falls. One higher than a ball thrown at the last touch would be, with nothing under it, is taken back as `float`, and one a player holds up in the air with nothing under it goes back to the server after 2 seconds, that player can't take it for a second. On the floor a player dribbles as long as it likes.
- Sync: `sync.authority` goes to the players that see the object and to the one that let it go, not past the interest of a template.
- Sync: a door that moved is a wall after the lowest round trip a player had in the room, 300 ms at most, and 200 ms more; a ping made high on purpose buys no time through a door that just closed.
- Privacy: a deploy key that reads gets the cheat reports with the ids of the players, only a person in the panel sees their emails.
- Privacy: a deleted game takes its worlds, their files and its cheat reports along when it is purged after 60 days.
- Docs: Synced objects and Worlds tell the rules of holding, `float`, and that the code wins over a holder.

## 1.16.0

- The SDK page of the panel and the Unity page of the docs install the package of 1.4.0.
- Docs: the Godot page tells that Cube Party moves its cubes as synced bodies and counts a gem by where the room accepted the cube.
- Tests: Cube Party walks a synced cube onto a gem in the Web SDK, and the Godot step exports the arena of the demo and plays it, a gem counted and a cube past the wall put back.
- Luau: `ansekai.room.sync.position(player)` and `ansekai.room.sync.objects(player)` read where the synced objects of a room are, as the room last accepted them, so a pickup counted on them passed the wall checks. Kumi has **Synced position** and **Synced objects**, the editor completes both, and the docs of Synced objects tell how.
- Panel: a world made in the panel opens in an editor of worlds. Boxes, spheres, capsules, cylinders and ramps from the bar, moved, turned and sized with a gizmo or typed in, on snap steps; a shape can be still, dynamic or kinematic with its key and mass; undo, redo, duplicate and the keys of an engine; Save keeps the next version and an older one opens again. The docs of Worlds tell how.
- Docs: Synced objects names the calls of the Web SDK and says a WebGL build has them, tells how Interest works and where the Cheats card is; the Web SDK page has a part on synced objects.
- Worlds: `POST /api/game/worlds/save` keeps a file the panel made as the next version of a world of the panel, a locked world of an export ends with `world_locked`. The editor of the panel uses it.
- Tests: the Web SDK in Node walks a hero through a wall, draws it for another player and holds the ball of a world.
- Interest: a template may send each player only the synced objects within `interestRadius` meters of its own, from the World card of the panel. An object that comes that near is made on the screen of the player with `sync.spawned`, one that goes a tenth further is taken away with `sync.despawned`, and `sync.list` gives only what it sees; a player without an object of its own sees them all. Less to send, and no player gets what is behind the walls far from it.
- Cheats, part 3 of docs/worlds.md: every report of a room is kept 30 days like its logs, a room on another server sends its reports home with its beat. The Rooms page of the panel lists the players whose moves broke the rules, the most suspicious first with their worst suspicion and a kick, and a row opens its reports: what it broke, how far, how suspicious and in which room. `GET /api/game/rooms/cheats` gives them to a deploy key that reads too.
- Objects of the world, part 2 of docs/worlds.md: a world may have objects that move under `objects`, each with the `key` its editor gave it, dynamic like a ball or kinematic like a door. A room makes them as bodies of its own Jolt system and steps it, they reach every client in the snapshots and with `sync.spawned` and their key, and the objects of players are kinematic bodies in it that push them. The code of the room reaches one with `ansekai.room.world:object(key)`: `position`, `rotation`, `velocity`, `setPosition`, `setRotation`, `setVelocity`, `addImpulse`, `moveTo` for a door, and `owner`.
- Docs: Worlds tells how objects that move are exported and moved by the code with `world:object(key)`, Synced objects how a touch hands one to a player and when a door is a wall, and the native page names `ANSEKAI_ROOM_SYNC_AUTHORITY`.
- Panel: the 3D view of a world draws its objects that move in the color of the brand and counts them apart from the still bodies.
- Sync: a player whose object touches a ball holds it, everyone hears `sync.authority`, and the moves of its client are checked with the shape of the ball; a second after the last touch the server moves it again from there. A closed door that stood still is a wall to a move, one that moved during the round trip of the player isn't yet; a ball and the bodies of other players never are.

## 1.15.0

- The SDK page of the panel and the Unity page of the docs install the package of 1.3.0.
- Docs: the pages Worlds and Synced objects tell how a level is exported from Unity, Godot or an engine of your own, how a template opens its rooms with it, what `ansekai.room.world` can do, how AnsekaiSync syncs an object with no code, what the room checks and how the code of a room hears a cheat. Physics has `world:castShape`, Rooms the world of a template and the `cheat` handler, and the pages of the Unity, Godot and native SDKs point to both.
- Landing: Physics says that a room checks every move of a synced player against the walls of a level exported from Unity or Godot.

- Panel: a Worlds tab under the server lists the worlds of a game with their bodies, triangles and size, makes an empty one, and shows a version in 3D the way an engine draws collision, as the edges of its shapes; a world from Unity or Godot says it is locked, with the scene and the engine it came from, the templates that open rooms with it and every version. The World card of a template picks its world, says which version its rooms open with until the next publish, and turns on the kick of a player whose suspicion reaches a level.

- Sync, part 1 of docs/worlds.md: in the binary format a player makes objects with `sync.spawn` and moves them with the packet `0x85`, everyone else gets them in snapshots `0x95` and the events `sync.spawned` and `sync.despawned`. In a room with a world the server checks every move with a cast of the shape of the object: a jump, too much speed, a way through a wall or a place inside one is taken back with a `sync.correction` to its owner and a new epoch, so the moves still on their way are dropped. Each report adds to a suspicion of the player that fades with time; the code of the room hears it in `ansekai.on("cheat")`, the log keeps a line a second, and a template with `kickSuspicion` kicks a player that reaches it. Over UDP no event is the only way: a full snapshot says how many objects there are, `sync.list` gives them all, and moves of an older epoch that keep coming bring the correction again.

- Alerts: a server is down only after gossip called it dead at two looks in a row, a minute; a few seconds of lost packets on a long road made a member dead and alive again and sent a mail each time. Gossip writes every change of a member in the log, with the probe that got no answer.

- Worlds on templates: a template names a world of its game, publishing keeps the version the world has then and a new export reaches rooms only with the next publish. A room opens with the shapes of that version in a Jolt system of its own and its code reaches it as `ansekai.room.world` with `raycast` and `castShape`. A room on another server fetches the file from the home of the game in pieces, which gives it only to a member that runs a room with it. A world in use can't be deleted, a version of a template keeps the version of the world it opens with, and a rollback to a version whose world is gone is refused.

- Worlds, part 1 of docs/worlds.md: a game keeps the still collision of its levels as worlds with versions, in one checked file of boxes, spheres, capsules, cylinders, convex hulls, meshes and heightfields. An exporter gets a ticket from `/api/worlds/ticket` that opens only the upload of a world of that game on its home, a deploy key that writes may get one. A world from an engine is locked, one of the panel is edited there; the last version to use a file sends it to the trash of the files.
- Worlds: a server makes the Jolt shapes of a version once and shares them with every room that opens with it, outside of the memory of a room; the primitives of a material are one compound and its meshes one mesh, so a scene of thousands of colliders is a few bodies. An upload builds them once, a file Jolt can't make shapes of is refused there.
- Physics: `world:castShape(shape, from, to)` moves a box, sphere or capsule through a world of Jolt and gives its first hit with the point, the normal, the fraction of the way and how deep a shape that starts inside something is.

## 1.14.5

- Security: a page of the realtime database reads paths in batches of 200 whatever its limit and looks through 2000 at most, past them it gives a sealed cursor that goes on from where it stopped without naming the hidden path; a limit of one made one query of each hidden path, a single call could make a hundred thousand.
- Security: a sign up hashes the password for a taken address too, it answered in milliseconds against the moment the hash takes and its time told that the address has an account.

## 1.14.4

- Security: a plugin has at most 64 jobs, and the jobs and hooks of each game are a lane of their threads that takes at most a quarter of the queue; thousands of jobs of one game pushed the hooks of the sign ins of others out.
- Security: a client that sends requests and reads no answers is closed once its answers pass what one connection may leave unread, the answers filled the memory of the writes every connection shares.
- Security: one game holds at most a quarter of the link sessions of a server, and its link calls are a lane of their threads.
- Security: a WebTransport connection counts the sessions it is still opening for its limit, and the calls that wait on a session hold 4 MB at most.
- Security: an upload holds its room on the disk and in the account from its start, uploads at once that each fit alone filled the disk together.
- Security: a ticket in the address only opens the bytes of a file, it ended up in logs and links and opened every route of the game for five minutes.
- Security: a change of data a member sends counts only with a live lease of the game of its trip; a home opens at most 5000 rooms on another server and all homes 10000; a write that found no memory on a connection between members no longer reads it after it closed; a 2D world takes its slot only once its handle is there, and code inspected for publishing counts its worlds for its game.
- Security: a join under a name with a key is always signed by that key, the secret with the same key gave the seed a new secret of the member and kept the member out at the next key of gossip.
- Security: the end of a room that the home closed already bills only up to its close and keeps the result it closed with; a room closed a day ago billed the whole day.
- Security: the rooms of one game take at most a quarter of the queue of the room threads.
- Security: a signed link is of the file as it was, new bytes or another access end every link made before.
- Security: the second step of the admin raises an alert when it is turned on too, and an admin without a password sets one before turning it on.
- Security: a new email ends the browsers that knew the account, every other session and the tokens of connected apps, like a new password; a stolen session went on after the move.
- release.sh reads the old folder of its state only from plain files and only for a moment, a FIFO held it; the backup deletes only old dumps right in its folder.
- Security: a sign up or a new email with an address that has an account answers like a free one, the owner of the address gets a mail that it has an account in place of a code; the answer told which addresses have accounts. The sign up and the guest upgrade of players still tell it, they have no code to wait for.
- Security: no line break stays in the subject of a mail, the title of an alert a member sent added headers to the mail of the admin; a greeting only names a short plain name, a sentence or a link as a name went out in mails the site signs.
- Security: ship.sh checks the signature of a release with the release.sh of the main before anything of the package runs, the script inside the package checked itself as root.
- Security: the realtime database and the file list of another player only page through what the player may read: the cursor of a page named a hidden path or the id of a private file, and the folders of another player counted its private files with their sizes.
- Security: a room sends at most 1000 messages and 4 MB in one step, a broadcast counts once for each player.
- Security: the docs take the address of the visitor from Caddy like the panel, behind Cloudflare their limits counted the address of Cloudflare.
- Security: the admin API of Caddy is on a socket in its own folder, not on localhost:2019 where any process of the machine could change the sites.
- Security: the bytecode kept for loops and rooms starts again past 4096 and 1024 entries, a version or a source of a remote room stayed in memory for good.
- Security: `moveTo` takes between 1/240 of a second and an hour, `realtime.set` a whole version and `storage.url` an `expiresIn` within a week; a tiny time made a body infinitely fast and NaN or a huge number became an integer in a way C++ leaves undefined.
- Security: OAuth sends a wrong request to its consent page and not back to the program, anyone can register a client and the server led to its address without a click; an address of a client can't hide its host behind a name and an @.
- Security: an HTTP/3 stream reset before its headers ended leaves nothing behind on its connection.
- Security: release.sh reads the network as the role of the server and not as postgres, a view the server put in place of a table would have run as the superuser; the firewall takes no range of members wider than /16 or /48, a file the server writes opened gossip to everyone with 0.0.0.0/0.
- Security: a game that fills its share of the plugin queue writes it in its logs once a minute, its jobs and hooks were dropped without a word.
- Security: the numbers a member reports to the main count between 0 and ten million.
- Security: the rooms a home opens on another server are one lane of its threads whatever games it names.
- CLI: a file of `ansekai.json` stays inside the repository, by its path and by any link on the way; a repository could name `../../.ssh/id_ed25519` for a push to send.

## 1.14.3

- Security: a join under a name that is taken changes the key of that member only with a signature of its old key, like `/api/network/key`, and every join names a key; a seed that saw the secret of a node joined under its name and took its key, or a join without a key took it away for a key of the seed to follow.
- Security: the check of the updates of the system and the backup of the database write their files like release.sh: through the folder and the open file, never through a name the server could have swapped for a link. A backup is root's alone.

## 1.14.2

- Security: the panel and the docs run as a user of their own, `ansekai-web`, that reads neither the settings nor the data of the server, and doesn't see its processes (`ProtectProc=invisible`, `InaccessiblePaths`). A hole in a page read `ansekai.env` and the environment of the server. `panel.env` and `docs.env` are root's alone now, systemd reads them before it starts the pages.
- Network: the oldest format is 2, every server of the network runs 1.13 or newer. The first format of gossip, the hello of the key of gossip alone and member calls signed only with it are gone, every member signs with a key of its own. A call between servers that names no format is judged by its signature, the calls of members and release.sh never named one.
- Security: a signed link of a file goes through the gate of the game like a client: a stopped game, its overage limit and the addresses and rates set for its files hold for it too, a link that went around billed the game past all of them.
- Security: turning on the second step of the admin asks for the password again, a stolen session turned it on with an app of its own and kept the admin out, since a reset of the password asks for the code too. The check is shared with a new email and counts its guesses like sign ins.
- Security: a member that runs rooms of a game of another account bills them only as much as the time since their last beat allows, nothing below zero, and the end of a room once; a beat billed a game 903,333 dollars.
- Security: release.sh takes only a whole number of what the server saw into `(( ))`, where `a[$(command)]` ran as root, and only a release name into paths. The old folder of its state, which belongs to the server and was read again on every run of a server installed from source, gives over only checked values once. A file root writes in a folder of the server gets its mode and owner on the open file, the server could swap it for a link and have root hand it a file of root. The deploy test has a scenario for both.
- Security: the first format of gossip is only taken from a member the server knows, two made up names with the key of gossip were two accusers and took a member down; and no packet speaks for the server itself.
- Security: the key of a member only changes with a signature of its old key, the secret alone went through the seed the member joined with and let that seed give it a key of its own; and a new member only takes a certificate with the key it made.
- Security: the rooms of a server take turns by game, each game is a lane of their four threads, and the messages of one step stop after 20 ms, the rest wait for the next step. A free game with four rooms whose messages took most of their budget held every thread for seconds: a room of another game ticked 0 times in 3 seconds, now 48 of 48.
- Security: a 2D world has 65536 divided by its `maxBodies` sensors, 4 at least: Box2D finds the overlaps of sensors outside the limit of pairs, and a step of 1024 sensors and 1024 bodies on one spot took about 200 ms, growing with the square.

## 1.14.1

- Security: a call between members that names this server itself, or a name the network never had, is refused; the key of gossip that every member holds signed it, so one member could speak for the main and read and write the data of every game with a room there.
- Security: the codes of an address count for each purpose on their own: anyone could ask for a reset of an address every few minutes and the owner got no code to sign in.
- Security: the physics of server code reads vectors and options without `__index`: a table whose `__index` removed the body it was read for made Box2D write into freed memory and stopped the whole server, any game could do it with one call. Options must be a table now, fields a metatable would give aren't seen.
- Security: `print` stops building its line at the size of a line and takes no line past the last one kept; thousands of copies of one big text, held once by Luau, were joined in C++ outside the limits of the code and kept a worker copying for seconds.
- Security: a head is at most 16 KB on every route, only the body of the routes of code grows to 640 KB; a change of 1.14.0 let a head grow to 640 KB, and each piece of a slow body parsed it again. The head of a request whose body comes in pieces is read once now.
- Kura: a segment number the log still names is never given again, a start after compaction took the last segment gave it to a new one and the repair of an old small object wrote over the new bytes. After a failed fsync nothing new counts as kept and no snapshot is taken: Linux says yes to the next fsync for pages it dropped. A log that names a part its broken earlier log never got opens without that object instead of stopping the process, and files in the folders with names the store didn't give are left alone instead of stopping it.
- Security: no secret is an argument of a program any more, `ps` shows those to every user of a server: install.sh gives the password of the database to psql on its input and puts the password and the secret of the frontend into ansekai.env and the Caddyfile with bash, release.sh gives the network key to curl as a file of headers. The Caddyfile is written for root and Caddy from its first byte.
- Security: a UDP link sends freely only to an address that proved to be the client's: the one that asked for the session over TLS, a TCP link, or one that sent a probe back. A packet of the session from another address gets a probe and at most three times what it sent, like QUIC; a player could write the address of someone else in its packets and the server sent the answers there, 1386 bytes for a packet of 171. The native SDK sends the probe back, an older one still works, slower on a new address.
- Security: wrong codes from the inbox sent at once each take a try before they are compared, a ticket answers five of them; 40 sent together got twelve compared.
- Security: fifty wrong passwords of strangers no longer keep the owner of an account out. A browser that signed in to the account keeps an `ansekai_device` cookie (only sign ins read it, ten per account, 180 days, gone with a new password) and has only the limit of its own address; the password and the code are asked the same.
- Security: a limiter whose table is full lets go of the counts seen longest ago and of a block last, it wiped every count and block of the table, so a flood of new addresses freed a guesser. Its keys land in tables by a random seed of each server.

## 1.14.0

- Security: the workflows only read by default and no checkout leaves its token for the steps after it, `npm ci` ran next to the token that reads the sibling repositories. The CLI sends the deploy key only to the site the person named with `--url` or `ANSEKAI_URL`: the url of `ansekai.json` must agree with it, in CI it isn't enough alone since a pull request could change it, and the key goes only over HTTPS, plain HTTP only to localhost.
- Security: Content counts in the cloud saves like Player Data, its draft and the bundles of every kept version, and a save or a publish past the plan answers `storage_full`; the usage of a game shows it. 50 languages of 50 kept versions could keep gigabytes no plan paid for. A game holds at most 256 of the 1024 2D worlds of a server, the rooms of one game could take them all and stop 2D physics for every other.
- Security: a flood of player sign ins through the public key of one game no longer stops the sign ins of the admin, the panel and other games. The panel and the players hash passwords in slots of their own, a game holds at most half of the slots of players while another game waits, and the threads of requests take a job of each game and each address in turn, so a flood waits behind itself. Five sign ins of the admin took 35 seconds under such a flood.
- Security: a request counts as one of this machine, for the setup, a site that isn't public and the limits, only with the secret Caddy, the panel and the docs send. install.sh makes it as `ANSEKAI_FRONTEND_SECRET`. An address alone counted before, so behind next start or a proxy of its own that passes headers on, anyone on the internet could name themselves this machine and take the setup of a new server. A Prometheus on the server itself now sends the metrics token too.
- Security: the protocols hold what a stranger can take. A flood of QUIC handshakes is answered with Retry, so a forged address keeps nothing on the server, and connections have a limit. A call of a member on QUIC grows only to the size a call over TCP has, datagrams and packets that wait for a player are bounded, a refused upload is read for at most two minutes, a file socket or a socket of the TCP link that says nothing closes, and a head that comes a few bytes at a time is no longer searched again from its start for every piece.
- Security: a new password of an account with an authenticator app still asks for its code, the code from the inbox signed in alone. A new email takes the password of the account, and an account of Google confirms it with a code sent to the address it has; the old address hears where the account went. A stolen session or a broken mailbox could take an account, the admin too, for good.
- Security: a player Google signs in with the email of a registration loses the password of the registration and its sessions. A registration never proved its email, so someone could register the address of another person first and stay in the account after its owner came with Google.
- Security: the Markdown of the docs writes the alt text and the address of an image safely, a quote in the alt text added attributes like onerror to the image.
- Billing: a free trial is for a first subscription. The checkout of an account that had one takes the same price without the trial, when ANSEKAI_PADDLE_*_PRICES names it as a fourth part, and the panel shows no trial to it; a subscription that comes in its trial anyway, like a checkout opened by hand with the price that has one, is activated at once and charged. The rule was only in the panel before.
- Billing: the admin turns the free trial of each paid plan on or off on the admin side, the length of the trial comes from its price in Paddle. Off, nobody gets it: the prices show none, the checkout takes the price without it and a trial that starts anyway is charged at once.
- Billing: use above a plan is charged against the plan of its month, the database keeps every plan an account takes. An account that moved from Live to Studio paid for last month as if it had been on Studio.
- Billing: two charges at the same moment, like two cancels or a cancel and the weekly charge, could both charge the same use: the account stays locked until its charge is written. A charge Paddle didn't answer isn't sent again blindly, Paddle has no idempotency keys: the transactions of the subscription show whether it happened, and only one that didn't goes again.
- Billing: a cancel that left no running subscription answered by reading one that wasn't there.
- An account asks only for a plan above the one it has, a Live account could ask for Studio.
- Billing: the admin picks the prices of Paddle each plan is sold for on the admin side, from the active prices of each environment, instead of writing `pri_` ids in the env file and restarting. The server asks Paddle about each one first: it renews every month or year like its place, and the price without the trial costs the same and has none. The admin email hears of each change. A price that is replaced stays known, its subscriptions keep their plan; the env file still sells until the admin picks.

## 1.13.0

- Security: every member of a network signs with a key of its own, the main signs its public half into the certificate of the member. Gossip, the calls between members and the hello of their TCP connections were signed only with the key of gossip, which every member knows, so one member that was broken into could speak for any other: say members are down or keep a dead one alive, mint tickets and close rooms on other servers, and read the data of games. Now a member speaks only for itself, only the home of a game lets players into its rooms on other servers or closes them, and a member reaches the data of a game only while it runs a room of it or did in the last ten minutes. The key of a TCP connection comes from an X25519 exchange both sides sign, with the key of gossip in it. A member without a key, a build from before, still speaks the first format until it is updated, the network page shows which members sign.
- Security: taking a member out turns the network key too, it could join again under another name with the one it knew, and the nodes get a new network key at once, rotated or after a removal, so their releases don't stop. A name that is taken joins again only with the secret of its member, the network key alone took the place of a member. The admin can forget a member whose disk is gone: it leaves like one taken out, but its name stays free for a fresh install.
- Security: a member opened a room on another server for any game by saying it was its home: its own code ran there for that game and reached the data of the game on its real home, or it became the home of the game on that server before the real one. A server now asks the main whose game it is before it opens a room of it, and keeps what it holds for a game apart for each home.
- Security: a 2D world makes no more pairs of shapes that touch than twice its bodies, like 3D does. Thousands of circles on one spot made millions of contacts in one step that nothing could stop.
- Security: server code that turned a table holding the same table many times into JSON or into the state of a room copied it again for each time, so thirty lines could ask the server for 2^30 values before any size was checked. The size is now counted while reading and a value stops at its limit, and the writer of the state checks the room left on the Luau stack at each table.
- Security: a log line with bytes that aren't UTF-8, or one cut at 500 bytes in the middle of a letter, was refused by the database and came back on every flush, and with it the log lines and the usage of every game behind it waited. Such bytes become the sign for them now, and each step of the tick runs on its own so one that fails doesn't stop the others.
- Security: a ticket the panel got for its file browser also opened the calls the main makes on a node, so its owner could write their own plan and status there or drop a game at once. Those calls now take a ticket signed for that call alone.
- Security: a deploy key, an OAuth grant of some games and the lock of a game were checked for the game of the query while the handler worked on the gameId of the body. A request of the panel that names two different games is refused with game_mismatch, every check reads the game the same way.
- Security: the release check of a node used what another member said before checking its signature, as root: a sequence went into bash arithmetic, where text like a[$(command)] runs, and the name of the package into a path. An answer is now checked for its shape first, numbers are read as whole numbers only, and the manifest is signed before its package or sequence names a file. drain reads the files of the server the same way, and ship.sh keeps the script it runs as root and its log in root's folder instead of the server's.

## 1.12.2

- The landing editor saves only what differs from the default, it used to save every field, so a default that changed later never reached the site. The description of link previews that stayed old for that reason is the new one now, a description the admin wrote stays.

## 1.12.1

- Content is a module with settings like the others: SDK access, rate limits and lists of addresses, with the same defaults. It only answers over HTTP, its connection can't be changed and no socket or link opens for it, its route had no limit at all before.
- Docs: why Content uses HTTP, its settings and that it is public with the game key, on its page, in Connections, Rate limits and access and in llms.txt.

## 1.12.0

- Content: a version that isn't live can be deleted and its number is never used again; the panel shows the last five versions and folds the rest.
- Content with many languages: each language is a chip with its name and how much of it is translated, the table shows the default language next to the one picked, every language at once on request, a filter for missing texts, and the key stays in sight while it scrolls. Adding a language suggests common ones by name.
- Every checkbox of the site is the round check of the room regions.
- Every select of the site is the one of the panel: opening a room, rate limits, access rules, Only this connection, new files, testing a plugin and the games of the landing. A bool of config is a true or false switch, and an empty list of texts or config says what goes there and gives a first step.
- Docs: Content is in every page that lists the modules, in the pages of the Web, Godot, Unity and native SDKs, `no_content` is in the codes, the Content page tells the panel as it is now, and llms.txt names it.

## 1.11.0

- The description of link previews names every SDK and both ways to run Ansekai, hosted or on your own servers; a description the admin wrote stays.
- Content: a page of a game for texts in every language and remote config. Languages with a default, a table of texts that saves as you leave a cell, CSV import and export, typed config values, publish and any of the last 50 versions live again. Games get the live version in the closest language with `GET /api/content` in one request, 304 when they have it; a text missing in a language holds the default one. MCP tools read_content, save_content and publish_content. A docs page for it.

## 1.10.1

- The notifications drawer looks as it did again, the new row of the Account page took the name of its rows; the row sits a little below its note.

## 1.10.0

- Every minute a region doesn't answer opens an incident: a short one stays hidden from the status page, the admin sees it with a Hidden label, and any incident can be hidden or shown. Days the status counted down that no incident explains show on the Incidents page, the admin writes one for them or clears the minutes.
- Notifications on the Account page are a row of their card with how many are on and Manage, the button was the color of the card and read like a second title.

## 1.9.1

- A top-up puts on the balance only what was paid: a discount in the checkout of Paddle no longer adds the whole amount, and the transaction is asked in USD.
- An account makes at most 10 top-ups an hour, each one is a transaction in Paddle.
- A balance notice at an amount that isn't whole cents is refused, it used to be saved.
- install.sh no longer hangs on a Caddy reload that waits for a certificate: it gives up after two minutes and restarts Caddy. --local-certs takes the certificates of Caddy's own CA, the deploy test uses it and reaches no ACME.
- e2e: payment attacks, no account, a foreign origin, amounts of every kind, games and the admin side of others, forged webhooks, a discount, a chargeback after spending and a flood of top-ups.

## 1.9.0

- New pages for a missing page and for errors: a title, a sentence and cards to go on, Home, Panel and Docs when the site has them, the code only small in the corner; cool light for a missing page, warm for an error, in English and Turkish.
- Caddy shows a page of its own while the panel or the server doesn't answer (502, 503, 504): one static file from /opt/ansekai/errors that install.sh writes, with the docs of the server when it has them. It tries again by itself, waiting longer each time up to a minute, in English and Turkish. /api, OAuth and MCP keep their plain answer.
- Telegram for every account: Link Telegram on the Account page opens the bot of the alerts with a code that lives ten minutes, /stop or Unlink ends it. The main reads the bot by itself, no webhook to set.
- Notifications open in a drawer from the Balance and the Account page, the page stays under it: the email and the Telegram of the account on top, Telegram links from there too, a search, groups that fold with their channels as columns, one line each with a small box for email and for Telegram that turns green while it is on and its setting opening under it. A change saves by itself, a group turns a channel on for all of it. Balance low at an amount, spending past a curve, a top-up paid, more regions stopped and the game stopped. Each comes once until it clears.
- The spending curve is drawn on a chart of the month: smooth lines that never overshoot their points, a fading fill under the curve and under what the month cost so far, a mark for today, round steps on the axis, and points to drag with their amount showing meanwhile. The drawer slides out when it closes as it slid in. Without one it goes to a quarter above the month before, $10 at least. Samples of the month are kept 40 days.
- Revenue on the Operations page of the admin side: every completed payment of Paddle is kept with what it was for and what Paddle kept. Since the start and this month by plans, use above plans and balance, gross, refunded and net, what the month still expects from renewals and use, and the balance added, spent, given back and still held.
- Docs: a Balance and notices page, and a pointer to it on Plans and billing.
- Number fields across the site no longer show the arrows of the browser.
- A balance paid ahead: an account tops it up on its own Balance page through Paddle with any amount from $5 to $10,000, $10, $25 and $50 a click away, and it never expires. Every top-up is kept on its own with the tax, the fee and the earnings Paddle told, a refund or chargeback of one comes off the balance and a chargeback won puts it back. On a plan the weekly charge of use above the plan takes the balance first, the oldest top-up first, and only what is left goes to the card; the panel marks those charges as paid from the balance. Plan credit and the balance show as one: the credit of the plan starts again every month and goes first, what was added never expires and comes after it.
- Solo goes on above its $2 credit from the balance at the same prices, it used to stop there. Every 10 minutes the main takes the use above the credit from the balance.
- A Solo game can open rooms in every region from the balance, a switch in Room regions. Its first region and the region it lives in stay on the plan, use on the servers of the other regions counts 2× with two regions, a tenth more for each region after, 3× at most. Each region gets the rooms of the plan.
- Two stops for Solo on the Balance page, $2 and $0.50 by default: down to the first, regions above the free ones open no new rooms and the game moves to its own; down to the second, the game takes nothing new. Rooms that run end by themselves, paid from what is left, and only stop at zero. The regions keep $1 at least and the game $0.50, regions never stop after the game.
- A game over its limit now takes nothing new and keeps its rooms and loops running up to a hard limit; plans have the two at the same place, so for them nothing changes.
- The self-signed certificate of WebTransport for local use builds with OpenSSL 4 too.
- The Inkpop card of the landing no longer sways its mascot, and its default list of features is gone; the line shows only when the admin writes one.

## 1.8.0

- A Demo games section on the landing: Inkpop, a draw-and-guess game for Android made with Godot on Ansekai, with its APK to download from the files of its game and Google Play coming soon. The admin edits it like every other section.

## 1.7.0

- The firewall of every server opens gossip and the calls of members (`4004/udp`, `4006` over TCP and UDP) to the other servers of the network by itself. The server writes their addresses to `/var/lib/ansekai/members` every minute, `ansekai-firewall` of root follows it and closes the ports to a server that left; `--members` of `install.sh` adds addresses on top. Before, a network installed without `--members` had these ports closed: calls between members waited and went over HTTP, and rooms in other regions could fail.
- The label of the server picker of Stats stays on one line.
- The arrow of Apply for a plan on the checkout points ahead.
- A game whose home is a node takes the calls of its players to rooms and to the cache on that node. Before, the node answered `not_found` to them: players of such a game could sign in and save, but couldn't join a room or use the cache.

## 1.6.1

- The costs on the Operations page are those of the whole AWS account, not only EC2: public IPv4 addresses (VPC), S3, Secrets Manager and the rest count too, so the total matches the bill. Services without a region show as global.

## 1.6.0

- While payments are off, the checkout shows a note the admin writes in the Payments card (`{plan}` is the name of the plan). Empty, it says online purchases are paused and to contact the site.
- A form to apply for a plan instead of paying, as an individual or a company (company name, the plan, what it is for and a note; the email comes from the account and the name comes filled in). The admin opens and closes it in the Payments card, the checkout shows the button only while it is open, with payments on or off. Requests land on a new Plan requests page: approving gives the plan for the months the admin picks, rejecting mails the account. The admins hear of every new request.
- Connected apps on the account page show the mark of each app like the consent page does: its own logo, or the icon of 52 known AI assistants, editors and agents (ChatGPT, Codex, Gemini CLI, Copilot, Cursor, Windsurf, Cline, Roo Code, Kiro, Lovable, Perplexity, Grok and more, from Lobe Icons and Simple Icons), else its first letter.
- The server picker of Stats is the select of the site instead of the browser's own.

## 1.5.0

- An Operations page on the admin side. The stores of the SDKs (npm, the Godot Asset Library, the Godot Asset Store and the Unity Asset Store) are compared with the latest release on GitHub every six hours, a store behind for a day is an alert on the channels of the admin and every admin page warns of it. Unity has no API for it, the admin types its version.
- The cost of EC2 by region, this month and the last, from Cost Explorer once a day with a key that only reads costs (`ANSEKAI_AWS_ACCESS_KEY_ID`, `ANSEKAI_AWS_SECRET_ACCESS_KEY`).
- A list of every server the admin pays for, from any provider: where it comes from, its address, monthly price, renewal date and panel. A server on EC2 shows the cost of its region.

## 1.4.0

- The admin can turn payments off and on in the Payments card, in the sandbox and in production alike. Off, nothing is sold, the pricing shows no prices and Paddle's events aren't taken; the plans people have stay. The admin email is told of it.
- Stored files open in the browser only when they are pictures, audio, video, plain text or JSON, anything else downloads. Every file comes with `Content-Security-Policy: sandbox`: an HTML or SVG file someone uploaded could run its script on the site with the session of whoever opened its link.
- No other site can put the panel in a frame (`X-Frame-Options: DENY`, `frame-ancestors 'none'`): a hidden frame of the consent page of AI assistants could take a click meant for something else. Caddy sends HSTS on the site and the docs, and the panel no longer says it runs on Next.js.
- Limits that count per address count an IPv6 client by its /64: a line of IPv6 has billions of addresses, a new one for each sign in try was never limited.
- The release state of root moved to `/var/lib/ansekai-release`, the log of a take is there too. Root writes its files in `/var/lib/ansekai` by renaming a new file over the old one: the server owns that folder and could have put a link there to take a write of root. A server moves its old state over on its next install.
- One account takes 10 sign in tries from one address and 50 from all in a quarter of an hour, then it waits as long (`too_many_logins`): the limit of one address never stopped a guess at a password from many. An email without an account counts the same.
- At most a few password hashes run at once, a request that finds no room for a second answers `busy`: a flood of sign ins took the memory and every worker of the server.
- A request with the session cookie that a page of another origin sent is refused (`foreign_origin`): SameSite lets a site under the same domain through, like a node.
- A ticket of a node in the address of a request only reads, an upload of the panel sends it in `X-Ansekai-Ticket`. A stored file comes with `Referrer-Policy: no-referrer`, and the panel takes a new ticket before the old one runs out. A node refuses the ticket of a banned account at once.
- A refused webhook of Paddle raises its alert only when Paddle has notifications it tries again: anyone could send five fakes.
- Behind Cloudflare the panel saw the address of Cloudflare as its visitor, Caddy now gives it only the visitor.

## 1.3.0

- Google sign in for players: a game turns on Google in Authentication and adds the OAuth client IDs of its platforms. The client sends the ID token it got from Google to `/api/players/google` or `auth.google`, the server checks it with the public keys of Google. A player who registered the same email gets the Google account, and a guest can add one with `auth.upgrade` and keep its id.
- The Users list marks players who sign in with Google.
- A Google player has no password: signing in with a password answers `invalid_credentials` like a wrong one, before the server could fail on it.
- The security mail of a guest cleanup change says so, before it said that the token settings changed.

Earlier versions are on the releases page of GitHub.
