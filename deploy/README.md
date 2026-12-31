# Running Ansekai on a server

One server runs everything: the server, the site with the panel, Ansekai Docs if you want it, PostgreSQL, and Caddy in front with a certificate from Let's Encrypt.

## What it needs

- **Debian 13** or **Ubuntu 26.04**, x86-64 or arm64, Linux 6.0 or newer. Older ones have no OpenSSL 3.5, which QUIC needs.
- 4 cores and 8 GB of memory for the build, 2 GB of it stays in use after.
- SSH as root.
- A domain whose A record (and AAAA if the server has IPv6) points to the server, before the first run. Another one for the docs if you want them, like `docs.example.com`.
- A mail server. Signing in and signing up take a code by mail, without one only the log of the server shows the codes.

## First run

From the folder that has Ansekai, Tsunagi, Kura and Docs side by side:

```sh
Ansekai/deploy/push.sh root@203.0.113.10 --domain play.example.com --email you@example.com --docs docs.example.com --region Europe
```

`push.sh` copies the code over SSH, without builds, secrets and files of players, and runs `install.sh` on the server. The first run takes a while, it builds three libraries, the server and the panel. Leave out `--docs` for no docs, add `--no-firewall` to keep the firewall as it is.

Caddy needs ports 80 and 443. When nginx, Apache or another program holds them, `install.sh` stops before it builds anything and says what holds them and how to free them. `--take-ports` stops nginx, Apache or lighttpd there for you, only do that when they serve nothing else.

Then put the mail server in `/etc/ansekai/ansekai.env` on the server and restart:

```sh
systemctl restart ansekai-backend
```

## The setup

Until the setup is done the site only answers the server itself. Open a tunnel from your computer:

```sh
ssh -L 3000:127.0.0.1:3000 root@203.0.113.10
```

Open `http://localhost:3000/setup`. The page asks for the setup code: `install.sh` makes one for a new server and shows it at its end, with every run until the setup is done. It is `ANSEKAI_SETUP_TOKEN` in `/etc/ansekai/ansekai.env`, which only root and the server read. Pick **Main**, say whether new games open on this server, and keep the address of the admin side it shows at the end. The answer about new games changes any time on the Network page. For a closed demo turn on **Pre-registration** in **Site** afterwards, then every new account waits for you.

## Ports

| Option | Default | |
| --- | --- | --- |
| `--panel-port` | 3000 | The site and the panel, only Caddy reaches it |
| `--docs-port` | 3001 | Ansekai Docs, only Caddy reaches it |
| `--docs-api-port` | 3002 | Caddy gives the docs their pages from the server here, on this machine only |
| `--server-port` | 4000 | The server, Caddy sends `/api` to it |
| `--tls-port` | 4443 | Game clients: HTTPS on TCP and WebTransport on UDP, open to everyone |
| `--tcp-port` | 4001 | Game clients on TCP |
| `--udp-port` | 4002 | Game clients on UDP |

Servers of a network also talk to each other: gossip on `4004/udp` and the calls of members on `4006` over TCP and UDP. They stay closed to everyone else. Every server opens those ports to the other servers by itself: it writes their addresses to `/var/lib/ansekai/members` every minute, and `ansekai-firewall`, a timer of root, opens the ports to them and closes them to a server that left. A server that joins is let in everywhere within a minute. The addresses are the ones the name of a server leads to, and for a day the ones it answered from while its name leads somewhere else, so a page that stands in front of the main for an hour closes nothing. `--members` adds addresses by hand, split by commas, on top of those. A firewall of the provider, like a security group of AWS, needs the same ports for the same addresses, and 80, 443 and the game ports for everyone.

A port another program holds stops the run before it builds anything, with the option that moves it. The firewall follows the game ports and closes the old ones when they move.

## Updates

`install.sh` remembers its options in `/etc/ansekai/install.conf`, a run without options takes them. From your computer the same `push.sh` command again, on the server `install.sh` alone. It copies what changed, builds again, brings the database to the new build while the old server still runs, and restarts. An option given again replaces the remembered one, `--no-docs` takes the docs away. `/etc/ansekai/ansekai.env` keeps what you wrote in it, only the address of the site and the ports follow the options.

## Releases for many servers

With more than one server the main builds once and the others only install. The main builds in a Debian 13 container, so one release runs on Debian 13 and Ubuntu 26.04, x86-64 or arm64 like the main. A release is the server, its libraries, the panel and the docs as standalone builds, about 60 MB; it is signed and every server checks it before it installs it.

Two keys sign releases:

| Key | Where | Signs |
| --- | --- | --- |
| Root key | Your computer only, with a password and a copy away from it | The list of the release keys servers trust |
| Release key | The main, `/etc/ansekai/release.key` | Every release |

Every server keeps the public root key in `/etc/ansekai/root.pub`. It checks the list with it, the release with a key of the list, and the package with the hash of the release. A list and a release each have a sequence that only goes up: a server takes nothing older than what it saw, so an old release can't be brought back even with a good signature.

### The first time

On your computer, from the folder that has Ansekai (macOS needs `brew install openssl@3`):

```sh
Ansekai/deploy/release-keys.sh init
scp ~/.ansekai/release-keys/root.pub root@<main>:/etc/ansekai/root.pub
```

On the main, from the clone, the first release stops after it made the release key and tells what to do with it:

```sh
sudo Ansekai/deploy/install.sh --release
```

Sign that key on your computer and give the list to the main, then run the release again:

```sh
scp root@<main>:/etc/ansekai/release.pub .
Ansekai/deploy/release-keys.sh sign release.pub
scp release-keys.json release-keys.json.sig root@<main>:
ssh root@<main> ansekai-release keys release-keys.json release-keys.json.sig
```

### A new release

On the main, after `git pull` in the clone:

```sh
sudo Ansekai/deploy/install.sh --release
```

`install.sh --release` builds, signs and installs the release on the main first. The nodes get to see it once the server and the panel answered on it there; a release that doesn't answer goes back on the main and goes nowhere else. Then the main takes it to the nodes by itself, a rollout: the node with the fewest games first, the canary, and once it ran the release for 30 minutes the rest five at a time. The network page of the admin shows every node of the rollout, pauses it, changes both numbers, tries a failed node again or skips one. A node that doesn't answer after its update, or answers and dies again, goes back to the release before by itself, and the rollout stops there until the admin decides. The others also wait while the first node is down or back on an older release when its time is over. A newer release replaces a rollout that still goes on, a node that waits for its rooms takes the newest once they ended.

The main asks a node with a call, the node writes `/var/lib/ansekai/update/take.json`, and `ansekai-release-take.path` runs `ansekai-release take` as root: the server itself can't install anything. Its log is `/var/lib/ansekai-release/take.log`.

A node on a build from before rollouts (before 1.2.0) has no route for it and fails with "a build from before rollouts": take the release there once with ship.sh, from the main, one server first and then the rest five at a time:

```sh
sudo Ansekai/deploy/ship.sh root@203.0.113.20 root@203.0.113.21 ...
```

A server lets its rooms end before it installs, so no player is cut off. It takes no new rooms and tells the network: matching sends players to another server of the region, or to the next region the game picked, never to one it didn't pick. Its empty rooms close after ten minutes, the rest by a deadline of 24 hours, and each runs its `stop`. The network page of the admin shows how many rooms are left and ends them in an hour or now. Then the release installs and the server takes rooms again, also when the install failed.

The migrations of a release run before anything switches to it, while the server before it still answers. They wait for a table in use without holding anybody back, half an hour at most, and never beside the nightly backup; one that fails ends the install and nothing has changed. When a table stays busy for longer, stop the server first (`systemctl stop ansekai-backend`) and install again. The server before keeps running on the changed database, so a migration only adds.

Until the server and the panel answered on the new release for ten seconds it is on trial. An install that stops in between, at Caddy for example, puts the release before back. When the machine goes down in the middle, its next start checks the release and goes back if it has to, installs once more what wasn't done yet, and an update the main asked for goes on. Packages that `apt` was in the middle of are finished by that start, or by the next install.

A server goes back only to a release that answered on it, and to an older one of those when the one before doesn't answer any more. `ansekai-release rollback` stays on the release you have when the one before doesn't answer. A release it goes back to is on trial as well: when the power goes on the way back, the next start goes on with it.

PostgreSQL or the disk with the files of the players may be away in the middle of all that. No release answers then, so none counts as bad: the one on trial stays, and `ansekai-release-confirm` checks it again every minute until the machine is whole. The same when each release here had its turn once and none answered. `ansekai-release confirm` by hand gives each of them another turn.

An install goes on when its terminal goes, like with a lost SSH: the log is `/var/lib/ansekai-release/install.log`, for `ansekai-release update` and `rollback` `update.log` and `rollback.log` beside it. Ctrl+C stops it and puts the release before back.

What you switched off stays off: a masked unit, and a file of `/etc` that is a link to `/dev/null`. PostgreSQL and the packages of the system get their updates after the rooms ended, and nothing restarts them or the server before.

The wait for the rooms ends at its deadline whatever the server does, and earlier when the server stopped or keeps dying: its rooms are gone then.

`install.sh --release` waits for the rooms of the main the same way, and `ship.sh` shows the servers that wait every five minutes. The install runs on the server as the unit `ansekai-ship`, a lost SSH doesn't stop it; its log is `/var/lib/ansekai-release/ship.log`. A fix that can't wait installs at once with `--now` on both; the rooms still run `stop` as the server stops, for a few seconds at most. Before a reboot of the machine, `ansekai-release drain` empties a server by hand and the next start takes rooms again.

A node that was off starts on the release it has and takes the one of its network right after: its rooms end first, then `install.sh` of the release brings its files, units and scripts together, with a restart and a health check, and the node goes back when it doesn't answer. It asks the main which release is the one, and members when the main doesn't answer, then downloads the package from one of them. It only gets a release whose first node ran it long enough: one that is still tried, paused or stopped by a failure waits for the rollout. The next start leaves a release alone that didn't answer. A renewed certificate restarts the server without looking for a release. The signatures decide what is installed, so it doesn't matter which member gave it: an answer or a package they don't hold for is left out and the next member is asked. A network that doesn't answer at all leaves the release that is there. The log is `/var/lib/ansekai-release/start.log`. `ansekai-release update` does the same by hand with the newest release (`--now` doesn't wait for the rooms).

The install from 1.18 or older brings the new `ansekai-release` before anything of the server changes, on the main once the release is built, so what is said of a cut above holds for that step too. A node of 1.18 whose machine goes down while its rooms still end doesn't know that the main asked, and the rollout waits for it for up to 30 hours: `ship.sh root@<node>` brings the release at once, and the rollout goes on when the node runs it. Don't run `ship.sh` to a node of 1.18 that the rollout asks already, let the rollout do it or pause it first: both would make its rooms end.

Nodes on 1.18 or older have an `ansekai-release` that took only the files of a release when it started, without the units, the firewall and the backup that belong to it. The main gives those nothing at a start, they get their release from the rollout or from `ship.sh`. Only in the first five minutes after the main asked a node it can't tell that node from another one, so restart no other node of 1.18 right then. A node that has only the files stops the rollout with a message: `ship.sh root@<node>` brings the rest.

Caddy of Debian and Ubuntu is too old for the keys of browsers that a quantum computer can't open later, X25519MLKEM768 came in Caddy 2.10. `install.sh --release --update-caddy` on the main removes it and installs the newest from the repository of Caddy, which keeps it up to date from then on through the updates of the system. Every release the main signs after that carries it, so each node switches the same way when it installs the next one, by a rollout or by `ship.sh`. `--update-caddy` without `--release` does it on one server alone.

A new server is set up from the release, nothing is built on it:

```sh
sudo Ansekai/deploy/ship.sh --new root@203.0.113.30 -- --domain node.example.com --email you@example.com --region Asia --members ...
```

It ends with the setup code of the new server. To let it join your network, make a one-time code for it on the Network page of the admin side of the main, open the setup page of the new server through a tunnel like above, pick **Node** and give it both, the setup code and the one of the main (`ansekai-join:...`). A code lets in one server, once.

Once it joined, run `restore.sh keys root@203.0.113.30` on your computer, the others of your list stay: until then no other server keeps its [copies](#copies-on-other-servers).

A server that installs releases can't build in place anymore, `push.sh` and a plain `install.sh` stop with a message.

`deploy/test/run.sh` tries all of this on two Debian 13 containers with systemd and a user with sudo, or on Ubuntu 26.04 with `BASE=ubuntu:26.04`, with stand-ins for the server, the panel and the docs. Run it after a change to anything in this folder.

### Going back

A release below 1.25.0 takes the price codes from the lines of the env file that end with `_PRICES`, put them back first if they are gone. And no account may have a plan the admin made: those releases know Solo, Studio and Live and nothing else. The main has the list. End the plan of each of these accounts on the page Users first, and give one of the three in its place:

```sh
runuser -u postgres -- psql ansekai -c "SELECT COALESCE(email, username), plan FROM users WHERE plan NOT IN ('solo', 'studio', 'live')"
```

On one server, `ansekai-release rollback` goes back to the release before, one step and not two. The next start doesn't take the release it left; it comes again when the admin tries the node again on the network page, or with `ansekai-release update`. For every server, go back on the main and give that release a new sequence, it goes out in a rollout like a new one. A node that never left it only takes the new number, nothing restarts there. Press Pause on the network page before that: the rollout of the release the main left goes on to the nodes that still wait until `announce` is done:

```sh
ansekai-release rollback                 # on the main, when it runs the bad one
ansekai-release announce                 # the release before, or name one: ansekai-release announce 20261208-101500
```

`announce` takes only a release that answered on the main. The main keeps the release it runs, the one before and one more. `touch /etc/ansekai/hold-release` keeps a server on its release while you look into it: a start takes no other, and `ship.sh` and `install.sh` stop with a message before they change anything until you delete the file.

### When the release key leaks

The main was broken into, or its release key was copied. The root key is enough to take it back:

1. Clean the main or set up a new one, then make a new release key there: `mv /etc/ansekai/release.key /etc/ansekai/release.key.old` and run `install.sh --release`, which makes one and stops.
2. On your computer stop the old key and let the new one sign: `release-keys.sh sign release.pub --revoke <id of the old key>`. `release-keys.sh show` lists the ids.
3. Give the list to the main with `ansekai-release keys`, run `install.sh --release` and ship it to every server.
4. Make new shared keys on the Network page of the admin side (**Make new keys**), the old ones were on the main too, and change the password of ScyllaDB.
5. Look at what ran on the servers while the key was out: `/var/lib/ansekai-release/manifest.json` names the release each one installed.

From step 3 a server takes nothing the old key signed and no list older than the new one. If the root key leaks or is lost, every server needs a new `root.pub` by hand, keep it and its password safe.

## Payments

Plans are sold through Paddle, which takes the cards, handles the taxes and sends the invoices. Without its settings payments stay off and the admin gives plans by hand. Paddle has two separate accounts: the sandbox, to try with test cards, and production, to sell. Do the steps below on each, both stay in the env file and the admin side switches between them.

1. **Products and prices.** In Paddle, Catalog > Products: a product for each plan that is sold, like Studio and Live, each with a monthly and a yearly recurring price in USD. The site shows what the plan costs a month, $49 and $299 for these two, and the monthly price in Paddle has to be the same; ten months for a year is a good price. A price with a free trial wants a second price without it on the same product: the trial is for a first subscription, an account that had one gets the other price, and a trial that comes anyway is ended by the webhook and charged at once (the API key needs to write subscriptions for it). One more product, named Usage, without a price: the use above a plan is charged under it with a price made for each month.
2. **Keys.** Developer Tools > Authentication: an API key with the permissions to read and write customers, transactions, subscriptions, notifications and customer portal sessions and to read prices and products, and a client side token for the checkout in the browser.
3. **Webhook.** Developer Tools > Notifications: a destination at `https://your.domain/api/billing/paddle` with every `subscription.*` event, `transaction.completed`, `adjustment.created` and `adjustment.updated`. The last three tie refunds and chargebacks of use to its charges. Its secret key, the long one that starts with `pdl_ntfset_`, goes in the settings; the id of the destination is shorter and doesn't work.
4. **Domain and default payment link.** Checkout settings: approve the domain of the site, Paddle only opens its checkout on approved domains. On the same page set `https://your.domain/pay` as the **default payment link**, the Setup page of the admin side shows it to copy. Paddle puts the number of a payment behind it (`?_ptxn=txn_...`) in its mails, like for a renewal that failed or an invoice you wrote there, and whoever opens it pays without signing in. The page says for which account the payment is, with only the first letter of its email, opens payments of the environment that runs and none while payments are off.
5. **Settings.** In `/etc/ansekai/ansekai.env`, then `systemctl restart ansekai-backend`. Write each value alone on its line, a comment after it would become part of it:

```sh
ANSEKAI_PADDLE_SANDBOX_API_KEY=pdl_sdbx_apikey_...
ANSEKAI_PADDLE_SANDBOX_WEBHOOK_SECRET=pdl_ntfset_...
ANSEKAI_PADDLE_SANDBOX_CLIENT_TOKEN=test_...
ANSEKAI_PADDLE_SANDBOX_USAGE_PRODUCT=pro_...
ANSEKAI_PADDLE_PRODUCTION_API_KEY=pdl_live_apikey_...
ANSEKAI_PADDLE_PRODUCTION_WEBHOOK_SECRET=pdl_ntfset_...
ANSEKAI_PADDLE_PRODUCTION_CLIENT_TOKEN=live_...
ANSEKAI_PADDLE_PRODUCTION_USAGE_PRODUCT=pro_...
```

`install.sh` writes this file only on the first run, a server installed before keeps its own: add the lines by hand. The settings without `SANDBOX_` or `PRODUCTION_` still work, as the ones of `ANSEKAI_PADDLE_ENVIRONMENT`.

6. **Prices of the plans.** On the page Plans of the admin side each plan has its codes, `pri_...` for a month and a year, for the sandbox and for real money, and beside each the one without its trial. The server asks Paddle about a code before it keeps it: it is active, renews every month or year, is in USD, and for real money the month costs what the plan says. A code belongs to its plan and interval for good, for another plan make another price in Paddle. A code that is replaced isn't sold any more, but the subscriptions on it keep their plan and what they pay, and a checkout that stood open still ends well for a day. The first code for the environment that runs starts payments, also while its plan isn't on sale: from then on use above the plans has a price. New codes, a new plan, selling and deleting one ask for the password, the app and a code by mail.

Until 1.25.0 the codes stood in the env file, in lines that end with `_PRICES`. The first start of a newer server takes them into the database, says so in the log, and never reads them again. A release below 1.25.0 still needs them, so let the lines go once you are sure you won't go back. A line it can't use, like one of a plan that doesn't exist, is left out and named in the log.

7. **Switch.** The Setup page of the admin side shows which environment runs and moves payments to the other, once a plan that is sold has a price there. It is a critical action like the ones of the plans, and every admin gets a mail after it. A subscription only gives its plan while its own environment runs, one bought with a test card never gives a plan in production.

A subscription moves the account to its plan as soon as Paddle tells the webhook. A running subscription keeps its plan, a cancel waits for the end of the period that was paid for, a payment that fails keeps the plan while Paddle tries again and a subscription that Paddle cancels moves the account to Solo. Every plan includes some use a month, $2, $20 and $75 for Solo, Studio and Live; above it only what the developer allows in the overage limits of the account and of each game, nothing by default. The main charges that use every week once it passes a dollar, and before a cancel. Every server stops what costs in a game that reached its limit, sign in and Player Data go on.

A refund of a plan in Paddle doesn't end its subscription: cancel the subscription in Paddle too, the webhook moves the account to Solo. A refund or a chargeback of use above a plan shows on that charge in the panel and is never charged again.

The main doesn't rely on the webhook alone. Every hour it sends again the notifications Paddle gave up on, a few times each, and asks Paddle itself about a subscription whose period ended a day ago without news.

## Servers in other regions

Rooms of a game can run on servers in other regions, see the Rooms page of the docs. Every server writes a line to its log once a minute while there is something to tell:

```sh
journalctl -u ansekai-backend | grep -E "rooms of games on other servers|data of players lent"
```

- `rooms of games on other servers` on the server of the rooms: writes and calls that wait for the home, players whose data it holds, copies, trips home in the minute, the failed ones and the slowest. Waiting writes that only grow, or failed trips, mean the home doesn't keep up or can't be reached.
- `data of players lent` on the home: data lent to rooms elsewhere, taken back, taken back without an answer and writes sent to the rooms. Taken back without an answer means a server died or stopped answering, the last changes of its rooms were lost.

The home waits two seconds at most for a server that holds the data of a player. Stop a server with `systemctl stop`: it sends its last changes and gives the data back. A server that dies loses the changes of its last few milliseconds.

## Alerts

The main tells the admins when something goes wrong, on the Setup page of the admin side: by email, in a Telegram chat through a bot of yours and in a Discord channel through a webhook. **Send a test** shows which of them got it. A problem comes when it starts, again every half hour while it holds and once when it is over:

- a server gossip calls dead, PostgreSQL or ScyllaDB that doesn't answer, a disk over 85 %
- a server whose use of accounts doesn't reach the main, one that tells more than it should, and one that tells use of accounts it has no game of
- many errors or slow requests in half a minute
- rooms that can't reach the servers of their games, data of players taken back without an answer
- a backup of the database that failed, none for two nights, or a result nobody can read
- a locked copy that couldn't be made, and copies of another server that stopped coming, aren't signed as they should be or reached their limit
- a start after a crash, a charge of use that failed for good, a chargeback, Paddle's notifications refused or never arriving

A node tells the main, also that its own PostgreSQL is away, and the main tells the admins. A message no channel took goes again a minute later. A server that is down can't say so itself: [ansekai-watch](watch/README.md), a Worker on Cloudflare, asks `https://your.domain/api/health` of every server each minute and tells you on its own channels; a service like UptimeRobot does it too. A server that hangs is restarted by systemd, which kills it when it stops answering its own `/api/health` for a minute. `/api/health` answers 200 with `{"status":"ok"}`, or 503 with what fails: `database`, `scylla` or `disk` over 95 %.

## Addresses for games

A game can write to its players from an address of yours, like `moonfall@your-games.domain`, without a mail account of its own. The mails go over Amazon SES. Use a domain for nothing else than this: what players think of these mails must not fall back on the mails of your site.

1. In the SES console of a region ask for production access. Until Amazon says yes, mails only go to addresses you proved.
2. Open AWS CloudShell in the account and run the script with the domain and the region: `bash ses.sh your-games.domain eu-central-1`. It is [deploy/ses.sh](ses.sh), upload it or paste it there. It makes the domain in SES, a configuration set, a topic and a queue that tell what became of each mail, and a user whose key can send from this domain and read that queue, nothing else. It is safe to run again.
3. Put the DNS records it prints at your domain. They are done once DKIM and the sender domain say `SUCCESS`.
4. Put the six `ANSEKAI_SES_` lines into `/etc/ansekai/ansekai.env` of the **main** server and restart it. Nodes don't need them, their mails go over the main.
5. Open **Mail** on the admin side and press **Check now**. Two mails go to addresses of Amazon that always come back, one as a bounce and one as a complaint. When both found their way back, turn the switch on. The check repeats every day.
6. After some weeks without trouble, set DMARC of the domain to `p=reject`, so nobody else can write in its name.

Studio sends up to 1,000 mails a day and Live up to 10,000, all games of an account together, and a quarter of that is kept for codes. Solo sends tests to people who said yes to them. Whoever needs more asks with a form, and you decide on the same page. Each mail counts as use, 1,000 cost $0.20. The page shows what came back and what was called spam. The server slows down by itself long before Amazon looks at the account, and stops single developers whose mails do harm.

## Operations

The **Operations** page of the admin side keeps what runs outside the code in one place:

- **Stores:** add the page of each SDK on npm, the Godot Asset Library, the Godot Asset Store and the Unity Asset Store with its repository on GitHub. Every six hours the main compares what each store shows with the latest release on GitHub; a store behind for a day is an alert on your channels until it catches up, and every page of the admin side warns of it. Unity has no API for it, so you type the version its page shows after a review.
- **AWS costs:** make an IAM user with only this policy and put its key in `ANSEKAI_AWS_ACCESS_KEY_ID` and `ANSEKAI_AWS_SECRET_ACCESS_KEY`. Cost Explorer is asked once a day (a cent each time) for the cost of every service of the account by region, this month and the last. Cost Explorer fills its data up to a day after it is turned on for the first time, the page shows little until then.

  ```json
  {"Version": "2012-10-17", "Statement": [{"Effect": "Allow", "Action": "ce:GetCostAndUsage", "Resource": "*"}]}
  ```

- **Servers:** every server you pay for, from any provider: where it comes from, its address, its monthly price, when it renews and the address of its panel. A server on EC2 gets its AWS region and shows the cost of that region this month.

## Graphs

The **Observe** page of the admin side draws what each server did: requests and errors, response time, live connections, rooms, the bytes of their players and late ticks, CPU, memory, the database and the disk. A point every minute stays for two days, a point every hour for three months; every server keeps its own and the main asks them. The owner of a game sees its calls, players, rooms and traffic on the Home page of the game, rooms that run on other servers included: their beats bring their numbers to the home of the game.

The same numbers go to Prometheus at `/metrics` with a token: put a long random `ANSEKAI_METRICS_TOKEN` in `/etc/ansekai/ansekai.env` and restart. On the server itself:

```yaml
scrape_configs:
  - job_name: ansekai
    authorization:
      credentials: "the token"
    static_configs:
      - targets: ["127.0.0.1:4000"]
```

From another machine, scrape the game port with it:

```yaml
scrape_configs:
  - job_name: ansekai
    scheme: https
    authorization:
      credentials: "the token"
    static_configs:
      - targets: ["play.example.com:4443"]
```

Without the token `/metrics` answers only the panel of the server itself. A request of this machine counts as one only with `ANSEKAI_FRONTEND_SECRET`, the secret install.sh made for Caddy and the panel: an address alone never does, so a proxy that passes the headers of its visitors on can't open the setup or a site that isn't public to the internet.

## Floods and Cloudflare

Every server gets limits for one address, so a single machine can't take it down. With `--cloudflare` the addresses of Cloudflare are free of them on 80 and 443, where they carry every visitor of the site; on the game ports they are addresses like any other:

- The kernel answers a SYN flood with cookies and follows two million connections (`/etc/sysctl.d/90-ansekai.conf`).
- `ansekai-guard` (nftables, `/etc/ansekai/guard.nft`) drops more than 50 new connections a second from one address, more than 1024 open at once, and more than 5000 UDP packets a second. Of IPv6 a /64, what a home or a phone gets, counts as one address, and the /48 around it has ten times each limit. A room at 128 ticks sends about 130 a second per player, a whole office behind one address stays far below it. `nft list table inet ansekai_guard` shows the counters of what was dropped.
- The server closes a connection that holds part of a request for 30 seconds or nothing for 5 minutes, and lets one address make 600 requests a minute to the site and the panel, 20 of them sign ins, sign ups or codes. Games follow the limits their developers set.

A flood from many machines at once fills the line of the server before any of this sees it. Cloudflare's free plan stops those in front of the site, the panel and the API:

1. Add the domain to Cloudflare. Leave the record of the site **DNS only** (grey) for now and add a second name for the game ports, like `play.example.com`, **DNS only** too, both pointing to the server.
2. On the server: `install.sh --cloudflare --game-domain play.example.com`. Caddy then takes the address of the visitor from Cloudflare and only from Cloudflare, 443 only lets Cloudflare in, and the game ports get the certificate of `play.example.com`.
3. In Cloudflare set **SSL/TLS** to **Full (strict)**, then turn the record of the site to **Proxied** (orange).
4. Game clients use `https://play.example.com:4443` as the address of the server: Cloudflare doesn't carry 4443, UDP or WebTransport. The limits above protect those ports.

Members of a network call each other by the name of each server, so the main is named after `play.example.com` too. A server alone renames itself in **Setup**; with nodes, set it before they join. `install.sh --no-cloudflare` takes all of it back.

## The second step of the admin

The admin side asks every admin for an authenticator app before it shows anything else: after the password the admin types a code of the app. Setting it up shows ten recovery codes once, each signs in once without the phone.

The admin side itself opens with the password, a code of the app and a code by mail, and stays open for eight hours or until **Lock**. Right after a sign in with the password and the app only the code by mail is missing. What does harm in the wrong hands, like taking a server out of the network, turning payments on or deleting a page of the docs, asks for all three once more, and its mail says what the code is for. After it is done every admin gets a mail.

When mails don't arrive, the server prints a code. Ask for one on the admin side first, then, on the main server as root:

```sh
/opt/ansekai/src/Ansekai/backend/build/ansekai --admin-code
```

It shows what the code is for and who asked, makes a new code for it and prints it. The code of the mail stops working with that.

Who lost the phone signs in with a recovery code, opens the admin side with the code by mail within ten minutes, and turns the second step off there with another recovery code. With the phone and the codes both gone, or for an admin that never gave an email, on the server:

```sh
runuser -u postgres -- psql ansekai -c "UPDATE users SET totp_secret = NULL, totp_pending = NULL WHERE is_admin; DELETE FROM recovery_codes;"
```

Ten wrong codes after a right password in a quarter of an hour stop the sign in of that admin for the rest of it, and the alerts tell you: someone has the password. Ten wrong passwords or codes on the admin side itself hold back only what asks for them there, and every admin gets a mail.

## Taking it off

```sh
/opt/ansekai/src/Ansekai/deploy/uninstall.sh
```

It stops and removes the services, stops Caddy when its file is the one `install.sh` wrote, closes the game ports of the firewall and deletes `/opt/ansekai`. The database, `/var/lib/ansekai`, `/var/backups/ansekai` and `/etc/ansekai` stay, `install.sh` sets everything up again on them. `--purge` deletes those too, after you type the domain. Locked copies of **other** servers in `/var/backups/ansekai-copies` stay even then: it names the servers they are of and deletes them only when you type `copies`, with `--yes` it leaves them. Packages of the distribution stay, and so do 80 and 443 in the firewall for another web server.

## What is where

| | |
| --- | --- |
| `/opt/ansekai/src` | The code, built in place |
| `/opt/ansekai/deps` | ngtcp2, nghttp3 and the ScyllaDB driver, built from source |
| `/opt/ansekai/node` | Node.js for the panel and the docs, it leads to a folder of its version in `/opt/ansekai/nodes`. A release turns it to the one it was built for |
| `/etc/ansekai/ansekai.env` | Settings of the server, written once |
| `/etc/ansekai/panel.env`, `docs.env` | Addresses of the panel and the docs, written on every run |
| `/var/lib/ansekai/storage` | Files of the Storage module. For a disk of their own mount it at this path, with a line in `/etc/fstab`; the folder on it belongs to the user `ansekai`. A folder at another path, by a link or by `ANSEKAI_STORAGE_PATH`, also needs `ReadWritePaths=<path>` under `[Service]` in `systemctl edit ansekai-backend`: the server writes nowhere else. While the disk is away nothing is installed and the server doesn't start on the empty folder. Once it is mounted again run `systemctl start ansekai-backend`, a server that went down without its disk doesn't come back by itself |
| `/opt/ansekai/age` | The program that locks the copies for other servers |
| `/var/backups/ansekai` | The database every night at 4, the last 14 days. Only root reads and writes here |
| `/var/backups/ansekai-out` | The last three locked copies of this server, for the ones that keep them. The server reads them, only root writes. Empty without a backup key |
| `/var/backups/ansekai-copies` | Locked copies of other servers, a folder for each. Only root reads and writes here |
| `/etc/ansekai/backup.pub` | The public halves of your backup keys, `restore.sh keys` puts them here. Without this file no copy leaves the server |
| `/etc/ansekai/backup-sign.key` | The key this server signs its copies with, made once by `install.sh` |
| `/etc/ansekai/copy-takes` | Whose copies this server keeps, written by `restore.sh keys` |
| `/var/lib/ansekai-release` | What `release.sh` knows of this server: the release it runs, tries and went back from, whose units and scripts are here, the logs of an update, and how the last backup ended |

## Services

| Service | |
| --- | --- |
| `ansekai-backend` | The server on `127.0.0.1:4000`, game clients on 4443 (HTTPS and WebTransport), 4001/tcp and 4002/udp |
| `ansekai-panel` | The site and the panel on `127.0.0.1:3000` |
| `ansekai-docs` | Ansekai Docs on `127.0.0.1:3001` |
| `caddy` | 80 and 443. `/api`, `/oauth`, `/mcp`, `/mcp/docs` and the OAuth metadata go to the server, the rest to the panel. With docs also `127.0.0.1:3002`, where the docs read their pages |
| `ansekai-certs.timer` | Gives the certificate of Caddy to the game ports, every hour. The server restarts only when it changed |
| `ansekai-backup.timer` | The nightly copy of the database, at a minute of its own between 4:00 and 4:30, and with a backup key the locked copy for other servers |
| `ansekai-copies.timer` | Asks the servers in `copy-takes` for a new locked copy, every hour |
| `ansekai-guard` | The limits for one address, an nftables table of its own beside the firewall |
| `apt-daily-upgrade.timer` | Off: updates of the system go in with a release, after the rooms ended, instead of restarting PostgreSQL and the server under the games |
| `ansekai-release-check` | Before the server starts: clears what an update left and starts one of the next two for after the start |
| `ansekai-release-confirm` | Checks a release whose install went with its machine, and goes back when it doesn't answer |
| `ansekai-release-take` | Takes a release on a node, when the rollout of the main asks (`ansekai-release-take.path`) and after a start |
| `ansekai-os-check.timer` | Counts the security updates that wait, every six hours; one that waits a week is an alert to the admins, a release installs it |

Logs: `journalctl -u ansekai-backend -f`.

## Backups

A backup starts only with room for it: the size of the last one and a quarter more, plus 1 GB that stays free. The ones older than 14 days go before the new one is written, the newest three always stay. The admins get an alert when a backup fails, and when no good one came for two nights.

These backups stay on the same machine, for the day somebody deletes the wrong thing. For the day the machine is gone let other servers keep [copies](#copies-on-other-servers) of the database and the settings, or copy `/var/backups/ansekai` to another machine yourself. The files of players in `/var/lib/ansekai/storage` are in neither, copy that folder too: a disk that dies takes it along. Bytes of a deleted or replaced file stay on the server for two days (`ANSEKAI_KEEP_DELETED`, seconds), so a copy of the files made within two days after a backup has every file the backup names.

A copy of the files is good when nothing writes to them meanwhile. A snapshot of the disk is, by the provider or by LVM or ZFS. Without one copy them twice: once while the server runs, which takes long, and once while it is stopped, which takes seconds:

```sh
rsync -a --delete /var/lib/ansekai/storage/ you@backup:ansekai/storage/
systemctl stop ansekai-backend
rsync -a --delete /var/lib/ansekai/storage/ you@backup:ansekai/storage/
systemctl start ansekai-backend
```

Older versions kept the backups in `/var/lib/ansekai/backups`: what is left there goes after its 14 days, and a copy job you set up needs the new folder.

Put a backup back as the user of the server and not as `postgres`, so nothing in it runs with more rights than the server has:

```sh
systemctl stop ansekai-backend
cd /
runuser -u postgres -- dropdb ansekai
runuser -u postgres -- createdb -O ansekai ansekai
export PGPASSWORD=$(sed -n 's|^DATABASE_URL=postgresql://ansekai:\([^@]*\)@.*|\1|p' /etc/ansekai/ansekai.env)
pg_restore -h 127.0.0.1 -U ansekai -d ansekai --no-owner --exit-on-error /var/backups/ansekai/ansekai-2026-12-20.dump
systemctl start ansekai-backend
```

The files go back the same way, into `/var/lib/ansekai/storage` while the server is stopped, they belong to the user `ansekai`. The server compares files and database ten minutes after its start and once a day: files whose bytes are missing are an alert to the admins, and bytes no row names go after six days. When the wrong backup was put back there is time to put the right one there.

The secrets in the backup open only with the `/etc/ansekai/secret.key` they were locked with. Don't keep that file beside a plain backup, a backup that leaks with its key gives both. In a locked copy they lie together, because only your backup key opens it.

## Copies on other servers

With two servers or more each one can keep copies of the others. Every night, after its backup, a server packs its database, `secret.key`, `ansekai.env`, its other settings and its certificates into one file, locks it for a key that only you have, and signs it. Two other servers fetch it. They can't open it, and no server can delete or read what another one keeps. The key that signs releases is never in a copy, and neither are the files of players.

Without a backup key nothing of this happens and nothing leaves a server.

### Setting it up

On your computer, Linux or macOS, with every server on a release that has this. A USB stick or another folder away from the first one takes the second key:

```sh
Ansekai/deploy/restore.sh keys --second /media/stick root@play.example.com admin@eu-1.example.com admin@asia-1.example.com
```

It needs SSH as root, or as a user with sudo, `python3` and OpenSSL 3. It makes two backup keys, each with a password of its own, and either of them opens every copy. Then it tells each server whose copies it keeps, lets every server make its first one and shows where they are. When one of them is missing it says so and doesn't end with Done. **Write both passwords down, apart from the keys.** When both keys are lost every copy is worth nothing, and nobody can help with that.

Name all of your servers, the main first. The copy of each goes to the first two of them that aren't it, so the first three should have room on their disks and stand at different providers. Run it again:

- after a new server joined. Name only that one, `restore.sh keys admin@us-1.example.com`: the others stay in the list and are asked as well.
- when a server got another name or was set up again, without any name. A server that signs with another key than before is believed only after you typed its name: when you didn't set it up again, somebody else is in it. The key of before counts for the copies from before that moment and for no newer one.
- when a server is gone for good, `restore.sh keys --gone asia-1.example.com`. It isn't asked anymore, another server keeps from now on what it kept of others, and the copies of it that are there stay in the list and open like before. Only its line in `~/.ansekai/backup/servers` knows the key that proves them, so leave that one there as long as you need them.
- with all of them in another order, when other servers should keep the copies.

With a single server there is nobody else to keep its copies. `restore.sh try` brings the newest one to your computer then, run it often.

### An alarm from outside

A server can't tell you that it is gone, and one that was broken into may say that all is well. So the alarm is silence: make a check for each copy at a service like [Healthchecks.io](https://healthchecks.io), with a period of 1 day and a grace of 2 hours. `restore.sh keys` wrote a line for each copy into `~/.ansekai/backup/alarms`, put the address of its check at the end of the line and run `restore.sh keys` once more. The server that keeps a copy calls the address when a new one came, and with `/fail` behind it when something is wrong. The service hears nothing but the call. Give the checks names that say nothing to others, like "s1 by s4".

The admins hear of the same problems through the [alerts](#alerts).

### Opening one

A copy that nobody ever opened is no backup. Every week or two:

```sh
Ansekai/deploy/restore.sh try
```

It fetches the newest copy of the main and of one node, another one each time, asks for the password of the backup key, opens the copy in memory, starts PostgreSQL on it without a network, counts the accounts, games and players, and shows what it counted the last time. Then everything open is gone again. The locked files stay in `~/.ansekai/backup/copies`, the last eight of each server: your computer is the one place no server reaches. It uses Docker or Podman where there is one, else PostgreSQL of the same version or newer. `--key /media/stick/second.key.age` opens with the second key. macOS has no folder in memory, and a big database may not fit into one: `--folder` names a folder instead, on a disk that is encrypted.

`restore.sh list` shows which copies are where, how old they are, and what machine each server ran on. The number in front of a copy is what `restore.sh try <server> --copy <number>` takes. A server that doesn't answer within two minutes, or says something that can't be read, is named and keeps you from nothing: the copies of the others are listed and open.

### What is kept, and how much

A server keeps the newest three, the first one of each of the last 14 days and the first one of each of the last 8 weeks. Copies leave by their age and by nothing else, so a server that sends rubbish can't push the good ones out. For the copies of one server there are 2 GB or a tenth of the disk, whichever is less. Above that the old ones stay and the new ones share two places, and you hear of it. A line `limit <MB>` in `/etc/ansekai/copy-takes` on the server that keeps them gives more room. No copy is taken when less than 3 GB or a tenth of the disk would stay free, or when it is bigger than a quarter of the limit.

A server is asked on 443, and on 4443 when that doesn't answer, like behind [Cloudflare](#floods-and-cloudflare), or when something else answers there, like with `--game-domain`.

A copy isn't taken either when its signature doesn't hold, when it is older than the last one or from the future, when it is locked for other keys than yours, or when its file isn't exactly the one that was signed. `ansekai-copies status` on a server shows what it keeps and what is wrong.

A server that goes back to a release from before this makes no new copies, and the alarm rings after a day. The ones there are stay.

Copies of a server that isn't in your list any more, or that got another name, stay where they are until you delete their folder in `/var/backups/ansekai-copies` yourself.

### When a server is gone

Rooms that ran, logs, the files of players and what happened since the last night are lost with it. The rest comes back by hand:

1. Make sure the old machine is off and stays off, at its provider.
2. `restore.sh list` says what machine it was. Get one with the same system.
3. `restore.sh try <name of the server> --keep` opens the newest copy and leaves its files in memory, in a folder it names: `ansekai.dump`, `certificates.tar`, and `etc` with the settings. `--copy <number>` takes an older one, like from before a break in, the numbers stand in `restore.sh list`.
4. Look through `etc/install.conf` and `etc/ansekai.env` before you use them: when somebody else was on the old server, what stands there is theirs. Put `secret.key`, `ansekai.env` and `backup-sign.key` into `/etc/ansekai` of the new machine as root. For a main that takes payments take the lines with `ANSEKAI_PADDLE_` out of that `ansekai.env` first, before any server starts with them, see step 6. For a main also put `root.pub`, `release-keys.json`, `release-keys.json.sig` and `release.sequence` there: the nodes take no release with a lower number than the last one they saw. When a release went out after the copy was made, write the number of `/var/lib/ansekai-release/release` on a node into `release.sequence`. Then set it up with `push.sh` or `ship.sh --new` and the options that stand in `install.conf`.
   The key that signs releases is in no copy. Before the first release of a new main make another one there and sign the list with your root key, like when a [release key leaks](#when-the-release-key-leaks). `certificates.tar` goes into the folder of Caddy, so the site answers over HTTPS the moment its name leads there: `tar -xf certificates.tar -C /var/lib/caddy/.local/share/caddy && chown -R caddy:caddy /var/lib/caddy/.local/share/caddy`, then `systemctl restart caddy`. Without it Caddy gets new ones once the name leads there.
5. Stop the server and put `ansekai.dump` back like any [backup](#backups), without the last line there: the server starts in step 7. In the copy of a main every server that was taken out after it was made is a member again, with the keys it knows. Take each of them out before the start, in the same shell:

   ```sh
   psql -h 127.0.0.1 -U ansekai -d ansekai -c "WITH gone AS (DELETE FROM network_members WHERE name IN ('asia-1.example.com') AND role = 'node' RETURNING name, member_key)
     INSERT INTO network_removed (name, member_key) SELECT name, member_key FROM gone ON CONFLICT DO NOTHING"
   ```

6. A main that takes payments starts without the lines with `ANSEKAI_PADDLE_`. Its database knows nothing of what Paddle did since the copy was made and would charge that once more: compare the two first, put the lines back after that and restart the server.
7. Let the name of the server lead to the new machine, start the server, and run `restore.sh keys` again, with its address when that is another one now. After a main press **Make new keys** on its Network page at once: the ones in the copy are old, and a server that was taken out since knows them. Then look through that page: a server that joined after the copy was made comes back into the list by itself and takes no new games until you turn its switch on.
8. Delete the opened folder: every password and every key of that server lies in it.

## Usage in a network

The servers of a network tell the main what accounts use on them, so one plan and one bill count for all of them. Nothing has to be installed or set for it. The Network page says since when each server counts, what waits because a server told more than it should, and who keeps more than the plan has. `ANSEKAI_USAGE_DOLLARS_AN_HOUR` in `/etc/ansekai/ansekai.env` of the main is how fast the use of one account on one server may grow before the admin is asked, 20 without the line.

Update the main first. What is used on a server is charged from its first whole round after its own update, until then it is free, and after 20 minutes an alert names each server that still runs an older release, also while payments are off. A server that goes back to the release before charges nothing twice. Go back on the main with `ansekai-release rollback`: it hands what accounts used there to the older release. An older release that is installed over this one in another way takes that for free use, and accounts have more room than their plan until the month ends.

## ScyllaDB with a password

A network can keep usage and logs in a ScyllaDB of its own instead, `ANSEKAI_SCYLLA_HOSTS` in `/etc/ansekai/ansekai.env` of every server names it. When it asks for a user and a password, set them in the admin side, or as `ANSEKAI_SCYLLA_USER` and `ANSEKAI_SCYLLA_PASSWORD` next to the hosts; the ones of the admin side win. `ANSEKAI_SCYLLA_CA` is the path of a CA file and turns on TLS, the user `ansekai` must be able to read it. A server installed before has no such lines in its file, add them by hand and restart.

## Ports

The firewall lets in SSH, 80/tcp, 443/tcp and udp, 4443/tcp and udp, 4001/tcp and 4002/udp. A firewall of the provider in front of the server needs the same. With `--cloudflare` 443/tcp only lets in the addresses of Cloudflare and 443/udp is closed.
