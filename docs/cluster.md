# Running Ansekai on many servers

One Ansekai server can run everything. When one machine is not enough, servers join into a **network**. This page is the plan for that network and the reasons behind each choice.

## The rules in one place

- **Every game lives on exactly one server.** Its players, saves, realtime values, files, plugins and loops are on that server only. Copying a live game to many servers would be slow, expensive and never quite in sync.
- **Nobody votes.** Every fact has one owner and only the owner announces it. A server says "I hold games X and Y", nobody else speaks for it, so there is nothing to agree on.
- **There is no center for players.** A client never has to ask one special server where its game is. Every server knows the whole map.
- **The website has a home, the network does not.** The site and the panel run on the main server, but the network keeps going when the main server is gone.

## Roles

| Role | Address | Runs | How many |
| --- | --- | --- | --- |
| Main | `example.com` | Site, landing page, panel, admin, developer accounts, the list of games. It also holds games like any node. | 1 active |
| Standby main | none until it takes over | Follows the main, takes over its address when the main is gone | 0 or 1 |
| Node | `n1.example.com`, `n2.example.com`, ... | Games only. Every page answers 404, only the API of games and of the network is open. | Any |

A single server is simply a main with no other members, which is how every install starts.

## Joining

1. The first server is set up as a **main**, the setup creates the network.
2. For every new server the admin makes a **join code** on the Network page: **Add a server**. It lets one server in, once and within an hour, and can be made for one address only. It names the network, the main and the key the main signs with. A code that isn't needed is taken back there.
3. The new server is set up as a **node**: paste the code into its setup page, or put it into `.env` for automation:

```
ANSEKAI_NETWORK_KEY=ansekai-join:<id>:<secret>:<key of the main>:<address of the main>
ANSEKAI_NODE_NAME=n3.example.com
```

4. The node calls the main and shows the code, **only the main admits**. It takes no answer that isn't signed with the key in the code, whoever gives it. The node makes a key pair of its own first. The admin hears of every server that joins. The main signs a **certificate** for it (its name, role, region, the time and the public half of that pair) with the key only it has, gives it a secret to prove who it is later, and answers with the list of members. The node keeps only members whose certificate is right.

Members talk over HTTPS: the join carries the keys of the network. A name or a main with `http://` is refused unless `ANSEKAI_INSECURE_NETWORK=true`, which is only for a machine of a developer.


A node joins **once in its life**. After a restart it tries the members it remembers, one that answers is enough, and it learns everything that changed while it was down.

**A member is named by its own subdomain for good** (`eu-1.example.com`). A new IP or a new machine only changes where the name points in DNS, nothing of the network notices. An IP, plain HTTP or a name without a dot is refused unless `ANSEKAI_INSECURE_NETWORK=true`, which is only for a machine of a developer. One `*.example.com` certificate covers every node.

## Knowing each other: gossip

Every second each server pings one random member over UDP and gets an answer. When there is no answer it asks a few others to try, so one bad link doesn't mark a server dead. News rides on these small packets:

- `n4 joined`, `n2 is suspect`, `n2 is gone`
- `n1 holds games X, Y, Z, version 7`

Each announcement carries a version from its owner, a newer one replaces an older one. The traffic per server stays the same whatever the size of the network, and news reaches everyone in a few seconds. This is the SWIM design that Consul and Cassandra use, built on the UDP of Tsunagi.

How it runs now:

- A member that misses its ping and the pings of the helpers is **suspect**. After 5 seconds without an answer it is **dead**. A member that hears it is suspect or dead answers with a higher version, a restart always starts with a higher one.
- Members are pinged in a shuffled round, so each one is checked within one round of the list. Every fifth ping goes to a dead member, a member that comes back is noticed.
- Every 30 seconds a member trades the whole list with another one, news that a lost packet dropped comes back this way. A restarted member trades it with every member it remembers.
- Every packet carries its time and two signatures: the **gossip key** of the network keeps out anyone outside it, and the **key of the member** that sent it tells which member that is, the others check it with the certificate of the sender. A packet from outside, one a member signed for another or an old copy is dropped.
- Only a member itself signs that it is alive, the others pass its signed word on. No member can keep a dead one alive, and nobody can say a member is down at an incarnation it never had to push it out of reach.
- The gossip key comes with the join, it changes whenever the admin takes a member out.
- A member is where it **answers a ping, signed**. An address from DNS, or one a packet came from, is only tried beside the one in use. The one its name leads to goes first, then the one in use, and any other takes over only when neither answers.
- A member this server heard nothing from for 30 seconds is looked up in DNS every 20 seconds and tried there, and where it answered in the last day. So a member that moves is found again within 90 seconds, whatever DNS said in between.
- The UDP port of gossip (`ANSEKAI_GOSSIP_PORT`, 4004) must be open between members.

## Regions

Every server has a **region**, a name like `Europe` or `Türkiye`. The setup asks for it, a node that joins from `.env` takes `ANSEKAI_REGION`. A region can have many servers.

A new game picks a region in the panel. The main gives it to the healthy server of that region with the fewest games and writes that server as its **home**. The game never moves: its region and its home stay for life, there is no route that changes them. A game made without a region opens in the region of the main.

**Which servers take new games** is up to the admin: the setup of a server asks for it, and the Network page has a switch for each one. The main alone reads it, when it picks the home of a new game.

- The games that live on a server that takes no new ones go on for good, with their players, files, code and rooms. Rooms of games from other servers still open there, they go by region.
- The other servers of the region get its new games. When it was the last one, the region leaves the list for new games and `POST /api/games` answers `409 region_closed` with the regions that are open.
- With the region of the main closed, a game without a region opens in the region of the server that is open and in the network the longest.
- When no server takes new games, nobody can create one: `409 new_games_closed`, from the panel, the API, an AI assistant and in a game jam alike.
- Once the switch answered, no game opens there anymore, also none that was being made at that moment.
- A server the network brings back into the list by itself, after an older copy of the database was put back, takes none until the admin turns its switch on: the answer of its setup isn't known anymore.

The main writes a game for another server as **pending** and lets the account go before it calls the home, so a slow home never holds the next game of the account. When the home takes it the game is ready. A home that doesn't answer leaves it pending: the main tries again every 10 seconds, and after 2 minutes it drops the game and tells the home to drop it too, in case the home wrote it and only the answer was lost.

## Finding the home of a game

The client of a player looks in two places, none of them central:

1. **The device** remembers the home it found.
2. **The address it was given**, usually the main, answers `GET /api/network/home` with the address of the home. Every member answers it for its own games.

A game client that reaches the main for a game of another server gets `421` with the address of the home and goes there, a link to a file is redirected. A remembered home that stops answering is forgotten and asked about again.

The first plan had a hint of the home inside the game key and a map of every game on every member. Both can come later, the main is enough while games don't move.

## When a node goes down

Nothing moves on its own. The panel shows *"This node has a problem, we are working on it"* for the games of that node, the main knows from gossip that the node is gone and doesn't try to reach it. The games come back when the node does.

A standby for game nodes can come later without changing this design.

## Which machine is the main

A main whose machine is gone for good comes back out of a [copy](../deploy/README.md#copies-on-other-servers) on another one, under the same name. Then two machines have its database, its keys and its name on a disk, and only one of them is the main. The network tells them apart by a **number**. It is 1 as long as no main ever came back out of a copy, and goes up each time one does.

- A higher number needs a **paper**: the number, the network, the name of the main and a new key, signed with the root key. That key is on the computer of the owner and on no server (`deploy/paper.sh`), so nobody makes himself the main with what lies on one, or with an old copy.
- Every server keeps the paper with the highest number for good. From then on it takes orders of the main only when they are signed with the key in it. Of two papers with one number the later one counts.
- **A main asks**, before it opens a port or changes its database, once a minute, and right before each charge: does anybody know a higher number? One answer with a paper is enough, and it closes: it answers every request with 503, `/api/health` too, and does nothing else until root makes something else of it. So a machine that wakes up a week later charges nobody, mails nobody and gives no order.
- **A main that hears nobody** goes on with the site. It charges no card until more than half of the other servers answered well, and until one did it sends no mail from before its start, reads no queue of Amazon and gives out no release. The admins hear it after ten minutes. A main with no other server has nobody to ask, and nothing changes for it.
- **Two machines with a copy of one disk**, like a snapshot somebody started, both ask under one number. Every start of a main names the ones before it, so the others notice: neither of them charges, and the admins hear it.
- A server on a release before 1.27.0, or one without the public half of the root key in `/etc/ansekai/root.pub`, can't tell them apart and obeys both. The Network page names it.

The question is `POST /api/network/office/state`. Whoever asks learns the number and its paper, they are no secret. Who was taken out and when the main was heard last is for whoever has the key of the network.

### What a main catches up on

Between the copy and the end of the old machine people paid, signed up and made games. The new main charges nobody until it knows what: it asks Paddle for every event and every charge of that time, and the other servers for the games and accounts they hold.

| Since the copy | What happens |
| --- | --- |
| Subscriptions, top-ups, refunds, charges | They come back from Paddle, each once. A charge is written down with its month, so nobody pays it again |
| Accounts that paid, or have a game on another server | They come back without their password, a mail makes a new one. An email that is known here already wins: who paid and signed up again before Paddle was asked has the plan on the new account. One that was closed before the copy was made stays closed, whoever still knows it |
| Games on other servers | They come back once every server said what it holds. A game or a key that two of them claim is given to nobody |
| Games that were deleted, on other servers | They are deleted here as well |
| A hold, a lower limit or a plan somebody was given | The other server says so, and the admin chooses on the Network page. Until then no server hears of that account and nothing of it is charged |
| Servers that joined | The page names them. They get no keys by themselves and don't count when the main asks, until they join again with a new code |
| Accounts that were closed for their owner | They are there again. Only the old machine knows which ones |
| Games and players of the main itself, settings, balance of a game jam, lower limits, accounts without a game or a payment | Only the old machine has them. `ansekai --gap` on it lists what was made since, and the new main takes over the accounts, games and lower limits you name |

Events of Paddle are asked for from four days before the copy: one that couldn't be delivered is tried again for three days, and may have been heard after the copy only. Each counts once by its number. While that list waits, Paddle is told to come again with what it sends, so nothing is taken before the account it belongs to is back.

The card **After the restore** on the Network page shows each part and what only you can decide. A node that comes back out of a copy says so to the main, hears every account again, and the page names the games it lost. So does one that goes back to the machine it had moved away from. A node somebody was in comes back without its keys and joins again with a code, its games stay its own.

## When the main goes down

The standby main watches the main. Two servers alone can't tell a dead server from a broken link between them, so the other members act as **witnesses**: they only say what they see, the standby decides.

1. The standby stops hearing the main and asks the members. When more than half of them can't reach it for 30 seconds, the main is gone.
2. A main that can't see more than half of the members stops writing and keeps the panel read only. It knows it may be on the wrong side of a broken link.
3. The standby promotes its database, announces *"active main, epoch 5"* and points the DNS record of the domain to itself through the API of the DNS provider (Cloudflare first). The record has a short TTL.
4. The old main comes back, hears the newer epoch and becomes the standby.

Games don't notice any of this, they never depended on the main.

## Where data lives

| Main database | Node database |
| --- | --- |
| Developer accounts, sessions, Google identities, holds | Players, player sessions, token keys |
| Plans and billing | Player Data, Realtime Database, Cache (memory and its own Kura folder, gone after a restart) |
| Games: id, name, owner, key, region, home node, deleted | Files of Storage (Kura), plugins, loops |
| Site settings, landing page, network members | Module settings, usage counters, a copy of the account without its password |

The bytes of a deleted or replaced file stay on the disk for two days (`ANSEKAI_KEEP_DELETED`, in seconds), so a backup of the database from the night before still finds them. They go earlier when the disk gets short, and 2 GB of them wait for one game at most. Once a day (`ANSEKAI_FILE_CHECK`, in seconds) a server compares its files with its database: bytes no row names go, and files whose bytes are missing are told to the admin.

In short: the main knows **account → games** and **game → home**, the home keeps **everything of the game**. The main has a row for every game, also for games on other servers, but only to know its owner, key, region and home; what the game does lives on its home.

| ScyllaDB, shared by every server of a network that has one |
| --- |
| Usage of every account on every server, the months of the bill, logs of plugins and loops |

Without it the main keeps the usage the others told it in its own database, and logs stay on the home of the game.

The main database is copied to the standby by **PostgreSQL streaming replication**, synchronous with a fallback to asynchronous when the standby is down. Panel data changes rarely, so a synchronous copy costs little and a takeover loses nothing. Developers stay signed in after a takeover because sessions are copied too.

## Cache

The cache lives on the home of the game, like everything else of it, and nothing of it survives a restart. Keep what matters in Player Data. The game picks one of two tiers for every key:

- **Memory** is the fastest. Every plan keeps a part of the memory of the server for the account (Solo 1 MB, Studio 32 MB, Live 256 MB) and `ANSEKAI_CACHE_MEMORY` is what all caches of the server share, 256 MB by default. An account above its part borrows what is free; when the server needs it back, the oldest borrowed keys of any account go first. A key inside the part of its plan is never taken. Only what an account uses of its part counts: a big plan with a few keys takes nothing from the others. When the accounts use more of their parts than the server has, every part is smaller by as much and the admins hear of it. A key counts with all it takes in memory: about 0.4 KB for itself, and its name and its value. A player has 1000 keys in a game, a new one above that takes the place of its oldest.
- **Disk** keeps more, through Kura on io_uring in its own folder (`ANSEKAI_CACHE_PATH`, `backend/cache` by default), emptied at every start. It is part of the cloud saves: Solo 50 MB, Studio 500 MB, Live 5 GB at most, and never more than the saves have free. When Player Data or the Realtime Database need the room, the oldest disk keys of the account make it. Inside what the plan allows, every game can set a smaller limit of its own on the Cache page (`POST /api/game/cache/settings` with `maxDisk` in bytes, null for the whole plan): a full game drops its own oldest keys on disk, and a smaller limit drops them at once. Every write gets a new object, so a late delete can't hit a newer value. A key on disk is in memory too with its name and about 0.6 KB, so the disk is for values that are bigger than that.

There is no mmap: a page that isn't in memory stops the thread until the disk answers, and the loops of the server must not wait. A key can have an end (`ttl`, 30 days at most). A key belongs to its player, or to the whole game; only server code writes keys of the whole game and players only read them. A deleted game loses its cache at once, and a deleted player the keys that belonged to it.

## The panel and games on other nodes

The panel always opens on the main. When it needs data of a game, the main checks that the developer owns the game, finds its home and forwards the request with a short **service ticket**: *user U on game G of member M, until time T*. The node checks it and never looks for developers itself, it keeps a copy of the account without its password so the checks of every module work as they do on the main. A new plan is sent to the nodes that hold games of the account. When it is a plan the admin made, its limits go along, so the node knows them before it lets the account use them.

Files are the one thing the main can't carry, an upload or a download is a stream. The file browser of the panel asks the main for a ticket of 5 minutes for that one game and talks to the home itself with it. An upload brings at least 16 KB a second after its first five minutes and ends within 12 hours, a slower one gets `upload_too_slow`.

Calls of the main to a member wait 3 seconds for a connection and 15 for an answer. At most 16 wait on one member at once, the next ones get *busy* at once. After 3 calls in a row without an answer the main leaves the member alone for 10 seconds. So a slow member slows down only the pages of its own games. Connections stay open between calls.

When the home is down the panel shows *"This node has a problem, we are working on it"* in the list of games and on the pages of the game.

## Usage, limits and money

Every server knows what an account uses on all of them, so the limits of a plan and the bill are one for the whole network. The servers tell each other in one of two ways. A network starts [without ScyllaDB](#without-scylladb), then they do it over the main. With `ANSEKAI_SCYLLA_HOSTS` on every server the usage of the whole network lives in **ScyllaDB**, every server is a client of the same cluster and every region a datacenter of it with 3 copies.

- **One limit for everything kept.** The cloud saves of a plan (Solo 1 GB, Studio 50 GB, Live 500 GB) hold Player Data, the Realtime Database, files and the cache on disk together, files have no room of their own. Only the size of one file has its own limit (50 MB, 1 GB, 5 GB). Saves come before the cache: when a save or a file needs room, the oldest disk keys of the cache go.
- **No limits for anyone.** Ansekai is open source, a server of its own owner needs no prices. The setup and the Site tab of the admin side have a switch that gives every account the unlimited plan: no game limit, no wall for saves, the most loops and ticks, no plans to buy and no bill in the panel. The main decides it and sends `unlimited` as the plan of every account to the homes, a node never decides it by itself. Turned off, every account is back on the plan it had.
- **Buying a plan.** A plan that costs more never changes with a click: the panel opens a payment page and `POST /api/plan` answers `402 payment_required`. The card is typed into the window of Paddle and never reaches Ansekai. A cheaper plan changes at once when the games fit. The admin gives any plan from the Users tab without paying. Which plans there are and what they cost stands in the database of the main, the admin changes it on the page Plans.
- **What use costs.** Above the plan an account pays for what its games do:
  - Loops: memory held over time ($0.00005 for a MB held a minute), the time the CPU really ran ($0.00002 for a CPU second) and ticks ($0.05 for a million).
  - Plugins: runs above what the plan includes ($0.20 for a million), CPU the same as loops, and memory: the most a run held, for as long as it ran, at the price of loop memory.
  - Realtime traffic ($0.10 a GB read, $0.20 a GB written) and file downloads ($0.08 a GB).
  - CPU is measured with the clock of the thread, so waiting for the database or the disk costs nothing. Every server writes the CPU, ticks and plugin memory of its accounts to `monthly_compute` in ScyllaDB, next to `monthly_usage`.
- **One row for each server.** For an account with games on it, a server writes `account, node, storage bytes, file bytes` every 2 seconds when they changed and every minute anyway. Only that server writes the row, so rows never fight, and it writes the whole number, so a write that comes twice changes nothing. The numbers come from the counters PostgreSQL keeps next to the data.
- **Everyone reads everything.** A server reads the rows of the accounts with games on it every 2 seconds. The total of an account is the sum of its rows. A server that goes down leaves its row, which is right: its data is still on its disk. No server is special, the main can go down and the limits stay.
- **The limit is soft.** A write checks *what is here now + what the others had at the last read ≤ plan*. Writes on many servers at once can pass the plan by what they write before they see each other, a couple of seconds of writing. A value of Player Data is at most 12 KB and requests are rate limited, so this is small next to a plan, and the bill counts what is really kept.
- **A server cut off from ScyllaDB** stops trusting numbers older than 15 seconds. Then it only uses an even part of what was left at its last read, as if every server of the account were still filling it, so a cut off server can't fill the plan alone.
- **Months for the bill** are rows of `(account, month), node` in the same way, written every 30 seconds for this month and the last one, so a server that was away tells its month when it is back.
- **Logs of plugins and loops** live in ScyllaDB too, one partition for a day of a game, and go away by themselves after 30 days.

Each server signs the rows it writes with its member key, and the others count only rows of members that are signed right: whoever reaches ScyllaDB can write there, but not in the name of a server.

A cluster with a login takes its user and password from the **ScyllaDB login** on the Network page of the main: the main keeps the password locked and hands it to every node, nobody types it on each server. `ANSEKAI_SCYLLA_USER` and `ANSEKAI_SCYLLA_PASSWORD` in `.env` do the same for one server, the page wins. `ANSEKAI_SCYLLA_CA`, the certificate that signed the one of the cluster, turns on TLS; use a CA made for this cluster. Use both when the port of ScyllaDB is open to more than the servers. The user needs the right to make the keyspace and its tables. When a new login isn't taken the servers go on with the one before, and the page says why.

The Network page says for every server whether it reaches **PostgreSQL** and **ScyllaDB** now.

### Without ScyllaDB

A network works without `ANSEKAI_SCYLLA_HOSTS`, and a single server needs none. Every server gives the main the same signed rows every 5 seconds: what accounts keep when it changed, the months of the bill every 30 seconds. The answer brings the rows of the other servers for the accounts that have a game on it, and it checks their signatures itself. Logs of plugins and loops stay on the home of the game.

- **A server is believed only so far.** A row counts for accounts that have a game on that server. The use of one account on one server may grow by 20 dollars an hour (`ANSEKAI_USAGE_DOLLARS_AN_HOUR` on the main), and one that did little lately has a day of that at once. More waits: it is charged to nobody and told to nobody until the admin lets it through or throws it away on the Network page. Let through it is charged only when use there had a price as it came: what is from before the server counted, or from while payments were off, stays free. An account that is said to keep more than 1 TB on one server waits there too. The admins hear of both, and of a server that tells use of accounts it has no game of.
- **Since when a server counts.** What was used on a server before the main had its first whole round stays free, however long payments run. For a new server that is its first minutes, for one that comes from a release before this it is everything until the update. The Network page says since when each server counts.
- **A server on an older release tells nothing.** What is used there is neither charged nor held back until it is updated. After 20 minutes the admins get an alert that names it and its release.
- **The main is away.** Every server goes on with the last numbers it has, and after 15 seconds with an even part of what was left, like above. One that starts again meanwhile still has them. What was used comes when the main is back.
- **A server that tells less than before**, like after an old copy of it came back, gives nobody room: the limits go on with the largest numbers it told, like the bill.
- **A server that leaves** stays on the bill with the months it was here. What it kept is no part of the plan anymore, nobody reaches it there.

An account that keeps more on all servers together than its plan has loses nothing. It only can't save what takes more space. The home page of its games says so, and the Network page of the admin lists who it is and where it lies.

In the bill every server stands under its own name, the main too.

## Deleting a game

A developer deletes a game by typing its name again. It stops at once: its clients get `game_stopped` and its loops stop, on its home too. A home that is down hears it when it is back, the main tries again every 10 seconds.

Its players, saves, realtime values, files, plugins and loops stay for **60 days** and then go, every server deletes them for its own games. The record of the game and its usage of every month stay for good, so a deleted game stays on the bills. The name of a deleted game is free again.

## Holding an account

The admin can **suspend** or **ban** an account for 1, 7 or 30 days or for good, and lift it. Nothing of the account is deleted.

- Suspended: the account signs in and looks at its panel, every change is refused with `account_suspended`.
- Banned: the account can't sign in and is signed out everywhere.
- Both stop every game of the account, on every server: the hold travels with the copy of the account to the homes of its games, the clients of the games get `game_stopped` and the loops stop. A hold whose time passed counts as none everywhere at once. Loops don't start by themselves after a hold, the developer starts them again.
- **Clients that are already connected are cut too**, on a hold and on a deletion: every message on their WebSocket, TCP or UDP connection is refused at once, their sessions of TCP and UDP go and their WebSockets close within two seconds. They come back and are refused like anyone else.
- **A home that is down hears it later.** Every change of an account that its homes must know, a hold or a new plan, raises the revision of the account. The main remembers which revision every home took and gives the others the account as it is now every 10 seconds, so a home that was down stops the games of a held account as soon as it is back.

The admin can't be held. The users page shows every account with its plan, games and deleted games.

## Observing

The observation page of the admin side shows what the main sees, every few seconds: its build and uptime, games that are active, opening, deleted or stopped by a hold, accounts that are held, whether ScyllaDB answers and when usage was last shared, and for every member its health, its games and the calls of the main to it: how many, how many failed, how long they take and whether the main leaves it alone now.

## Copies on other servers

With a backup key of the owner each server locks a copy of its database, its settings, its certificates and the files of players every night and signs it. A file is locked once and travels once, in a pack with others. Two other servers fetch it over `GET /api/network/copies`, with the key of the network, and check it with the sign key the owner gave them. They can keep it and not open it, and nobody can delete or read a copy on another server. A copy leaves by its age alone, so a server that was broken into can't push the good ones out. An address outside rings when no new copy comes. Without a backup key nothing leaves a server. How to set it up, open one and bring a server back is in [deploy/README.md](../deploy/README.md#copies-on-other-servers).

A server that is gone costs what happened since its last copy. `deploy/restore.sh node` and `main` bring it back on an empty machine under its own name, and `deploy/restore.sh move` takes a node that lives to another machine: it stands still for a minute or two and loses nothing, see [deploy/README.md](../deploy/README.md#moving-a-server-to-another-machine). The others find it by its name within 90 seconds.

There is never more than one machine of a server. Each time one comes to another machine it gets a later **life**, and once a minute it asks its own name who is there: `GET /api/network/life` answers with the life, signed with the key of the server. A machine that hears a later one than its own stops and stays down. A main that came back has new keys, its answer has its paper and says the same.

A main that others follow live waits: step 5 below stays as it is until then.

## Rooms (later)

Match rooms will run close to the players in any region and keep nothing:

- **Signed tickets.** The home node signs who the player is and what they bring into the match, the room checks the signature without a database.
- **One write at the end.** The room sends the result of the match back to the home node.
- **Relays.** A relay subscribes to the Realtime Database of the home node like a client and spreads changes in its region. It is a cache, the home stays the owner.

## Security

- Members talk over HTTPS. **A new member needs a code the admin made for it**, it works once and for an hour, and only the main admits. The key every member holds only opens the releases, it lets nobody join.
- **A call between members is for one of them and good once.** Its signature covers the receiver and a number that is never used again, so the one that got it can't send it on to another member.
- Tickets and certificates are signed with an **Ed25519 key that only the main has**, members get its public half when they join. A member that is taken over can't sign either.
- **Gossip takes no member without a certificate of the main**, and no new role or region of a member without a new one. Knowing the key of gossip isn't enough to slip a server into the network and have games placed on it.
- **Every member signs with a key of its own.** Gossip, the calls between members and the hello of their connections are signed with it, the key of gossip only keeps strangers out. A member that is broken into speaks only for itself: it can't sign for another member, open a room, let players into one or close it for a game it isn't the home of, or reach the data of a game unless it runs a room of it or did in the last ten minutes. The name of a member is its own, a fresh server gets it only after the admin forgot the old one, whose key opens nothing from then on.
- **One member can't take another down.** News that a member is suspect or dead counts only when two members said it within 30 seconds, or when this server saw it itself.
- **Replays don't count.** Packets carry their time and are dropped after 60 seconds, a packet that comes twice is dropped at once.
- **The admin can take a member out.** Its name is never admitted again, everyone else gets a new key of gossip and a new key for releases at once, and a member that was away asks the main for it with the secret of its join. The member that is out never gets it. Its games stay on it and can't be reached. When somebody was in that server, change the password of ScyllaDB too: it had it.
- **The admin can forget a member** whose disk is gone. It leaves like a member taken out and the others get new keys, but its name stays free, so a fresh install joins under it again. A name that is taken never joins without the secret of its member otherwise.
- **Being signed in as the admin isn't enough for the big changes.** Adding a server, taking one out, new keys, the way members call each other and the login of ScyllaDB ask for the password, a code of the app and a code by mail each time.

## Versions

Servers are never updated at the same moment, for a while a network runs two builds. What servers **send each other** has a format with a number: gossip packets, calls between servers, tickets and certificates. What each server keeps for itself, its PostgreSQL, changes with migrations and is no concern of the others.

- Every build reads a range of formats (`kOldest` to `kNewest` in `network/protocol.hpp`) and tells it in gossip together with its version, the network page shows both.
- A server **sends in the newest format that every member reads**. A gossip packet carries its format in its first byte, signed with the rest, a call between servers in `X-Ansekai-Protocol`.
- Format 2 is the one of member keys. A member speaks it once its certificate carries its key, the main signs that in within a minute of the update. A member from before still speaks 1 and the others take what it signs with the key of gossip until it is updated, a member that has a key is never taken in format 1. The release after the whole network runs 2 stops reading 1.
- Format 3 looks the same on the wire. A member that speaks it signs the receiver of its calls and its rows in ScyllaDB, and the others don't take them without that anymore.
- A packet in a format a build doesn't read is left alone, a call gets `426 protocol_unsupported`. A node that shares no format with the main can't join, it learns why.

A change of a format takes **two releases**:

1. The first reads the old and the new format and still sends the old one. Updating servers one by one breaks nothing.
2. When every member runs it, the network moves to the new format by itself. The network page tells which members hold it back.
3. A later release stops reading the old format.

Update the nodes first and the main last: the main is the one that starts sending a new ticket or certificate.

A release goes out in a **rollout** from the main (`network/rollouts.cpp`). The main signs it, installs it on itself, and once it answers there opens a rollout with every node: the node with the fewest games first, the canary, then the rest a few at a time once the canary ran it for a while (5 and 30 minutes, the admin changes both). The main asks a node with `POST /api/network/release/take`, the node writes a file, and a unit of root takes the newest release of the network once its rooms ended. A node is done when it says that it passed its health check. One that has the release without being asked, from its own start or from `ship.sh`, is done once gossip showed it there for seven and a half minutes. Either way the units and scripts around the server have to be of the release as well, the node says whose they are. A node that starts goes on with the release it has and then takes one whose canary ran it that long, like in a rollout, and never one that was stopped. A node that fails stops the rollout until the admin tries it again or skips it; a newer release replaces the rollout. Two builds run side by side for days this way, which is why migrations only add.

ScyllaDB is shared, two builds read and write the same tables. A change there follows the same rule: add a column that both read, stop using the old one, drop it only when no server uses it.

## Order of work

1. **Roles in the setup.** Main creates the network, a node joins with a code, nodes close the site. *(done)*
2. **Gossip over UDP, health of members, the network page of the admin side.** *(done)*
3. **Games placed on nodes by region, the main forwards the panel to them, the SDK finds homes.** *(done)*
4. **Usage and logs in ScyllaDB, every server writes its own row, soft limits.** *(done)*
5. Locked copies of every server on two others. *(done)* A main that others follow live. *(waiting)*
6. Rooms and relays.
