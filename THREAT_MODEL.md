# Ansekai threat model

Turkish version: [THREAT_MODEL.tr.md](THREAT_MODEL.tr.md). Report a security problem privately, see [SECURITY.md](SECURITY.md).

This file says what Ansekai protects, who can attack it, what the code does against it. It is written from the code in `backend/src`, `deploy/` and the guides in `guide/en/`, not from plans. If a mitigation is not named here with a file, it is not claimed.

Method: STRIDE per area. S = spoofing, T = tampering, R = repudiation, I = information disclosure, D = denial of service, E = elevation of privilege.

Words: **main** is the one server that owns the network (panel, master database, ticket signing key). A **node** is any other server. Both are **members**. A **home** is the member where a game lives for life. A **room** is a live match. A **plugin** is a Luau script of a game owner. A **link** is a direct encrypted game connection (the Self packet). A **world** is an uploaded physics scene.

Contents:
1. Trust boundaries and assets
2. The main server
3. Node servers (roles, signed node calls, gossip)
4. The admin panel
5. Player-facing surface and the route table
6. Luau and Kumi plugin sandbox
7. Rooms, sync and worlds anti-cheat
8. Storage, Kura and cache
9. Billing and Paddle
10. OAuth and MCP
11. Deploy, release signing and the root key
12. Mails of games

---

## 1. Trust boundaries and assets

### Actors

| Actor | Trusted with | Not trusted with |
|---|---|---|
| Root key holder (the owner, off server) | what every server will install | n/a |
| Main server process | the master database, the ticket signing key, the network key | n/a |
| Admin (`is_admin`) | site settings, users, plans, payments, network, while its session holds the admin side open | game data of owners beyond the panel; a critical action on the word of a session alone |
| Game owner (signed-in panel user) | own games, code, settings | other owners' games (answered as 404) |
| Node server | games placed on it, a copy of the owners' accounts | the main's secrets, other nodes' games |
| Game client / player | own session, own data, public routes of the game key | everything else; every body, header and token is hostile |
| Luau code of an owner | what the sandbox API gives | the OS, other games, the database outside the API |
| Anyone on the internet | public routes | all else |

### Trust boundaries

```
 internet ---> Caddy / panel (user ansekai-web), docs (user ansekai-docs) ---> ansekai server (user ansekai)
   players:  HTTPS, WebSocket, WebTransport, Self packets (TCP/UDP)
   members:  gossip (UDP), peer TCP, QUIC (ansekai-peer/2), HTTPS with tickets
   root:     release.sh / ansekai-release (root) <-- files in /var/lib/ansekai --> server
   owner's computer: root.key (never on a server)
```

1. Internet to server: every request is hostile until a route-level check passes.
2. Frontend to server: `X-Ansekai-Frontend` secret decides if a loopback request really came through the panel or Caddy (`backend/src/http`, `site::is_local`).
3. Server to root: the server user writes `take.json` and `status.json`; root code treats every file in `/var/lib/ansekai` as untrusted (`deploy/ARCHITECTURE.md` section 6).
4. Member to member: signed tickets, signed gossip, signed peer hello. A member is not trusted because of its address.
5. Plugin to host: Luau sandbox with limits (section 6).
6. Home to room server: a remote room server is trusted only as far as the home clamps it (section 7).

### Assets

| Asset | Where | Why it matters |
|---|---|---|
| Root key (`root.key`, passphrase) | owner's computer only | signs the list of release keys and the paper that says which machine is the main; whoever holds it can get code onto every server |
| Release key | main, `/etc/ansekai/release.key` | signs manifests |
| Backup keys (two, each with a passphrase) | the owner's computer and a second place, never on a server | open every locked copy of every server; when both are lost no copy opens |
| Key of the paper | database `office.papers.private_key` and `/var/lib/ansekai/office.json` of the main, locked with AES-256-GCM; `paper.key` on the way there | gives orders to every node after the main came back out of a copy |
| Ticket private key, network secret, gossip key, member secrets | database `site_settings`, `network_members.secret` (main), locked with AES-256-GCM | forge member calls, sign members, read releases |
| Password of ScyllaDB | database `site_settings.scylla_password`, locked with AES-256-GCM, on every server; or the env file | read and write the shared usage and logs |
| Admin authenticator secrets | database `users.totp_secret`, `users.totp_pending`, locked with AES-256-GCM | pass the admin second step |
| Email of an admin | an inbox outside of the server, its address in `users.email` | gets the codes that open the admin side and confirm critical actions; without the password and the app no code goes there |
| Open admin side of a session | database `sessions.admin_until`, 8 hours at most | look at everything and change what is plain |
| Tickets of the admin side | database `admin_confirms`: SHA-256 of ticket, code and request, and the words, 10 minutes | open the admin side or let one critical action through |
| Secret key file | `/etc/ansekai/secret.key` (`secret_key_path`), made by `install.sh`, `root:ansekai` 640 | opens the locked secrets in the database, and the codes of players and the links below their mails are made with keys from it; never keep it beside a plain backup of the database, a backup that leaks with its key gives both; in a locked copy they lie together |
| Key that signs the copies of a server | `/etc/ansekai/backup-sign.key`, root 600, on each server | copies in the name of that server; it opens none |
| Locked copies of servers | `/var/backups/ansekai-out` of the server itself, `/var/backups/ansekai-copies` of two others, the owner's computer | with a backup key everything of a server but the release key, its files of players too; without one their size and time |
| Index of the locked files of players | `/var/backups/ansekai/files.index.gz` of the server itself, root 600, and inside each locked copy | the names of the files and the key of each; with it and the packs every file opens |
| Token for the files of the store | `/run/ansekai-copy.token`, `root:ansekai` 640, only while `ansekai-backup` runs | read every file of every game on this server, on this machine alone |
| An open copy on its way to a new machine | the memory of the owner's computer, then `/etc/ansekai/restoring` of the new machine, root 700, until its server starts | everything of that server |
| Network key (`ansekai-net:...`) | `site_settings` of every member | download releases and locked copies; it lets nobody join and opens no copy |
| Join code (`ansekai-join:...`) | shown to the admin once, the database has its SHA-256 (`network_invites`) | lets one server in, once and within an hour |
| Master database (PostgreSQL) | main | accounts, games, players, billing state |
| Log of changes | database of the main, schema `office`, seven days | what accounts, plans, payments and settings were before a change: old emails and names, password hashes of accounts that were deleted |
| Game API key | public by design | picks a game; proves nothing |
| Game token secret | per game, database | signs player tokens, storage links, realtime cursors |
| Player passwords and sessions | database (Argon2id hashes, SHA-256 of tokens) | account takeover |
| Logins of the mail accounts of games | database `game_mail_accounts.password` on the home of the game, locked with AES-256-GCM together with the server they are for | sending mails as the developer |
| Key of Amazon SES | env file of the main (`ANSEKAI_SES_*`), an IAM user that may only send from the domain of the games and read one queue (`deploy/ses.sh`) | sending mails from the addresses of games |
| Paddle API key and webhook secret | env file | payments |
| Plans and price codes | database `plans` and `site_settings.prices` of the main, a node has the plans of its accounts | what an account may use, what a subscriber pays |
| Telegram token | `site_settings.alerts` (`site/ARCHITECTURE.md`) | alert channel |
| Player files and cloud saves | Kura (`config.storage_path`) and PostgreSQL | player privacy |
| Availability of rooms and links | all servers | the product |

---

## 2. The main server

The main is the most valuable target: it holds the account database, signs tickets and members and gives out the shared keys.

| STRIDE | Threat | Mitigation |
|---|---|---|
| S | Request forged as coming from the panel or "local" (setup, `/metrics`) | `http::from_frontend` needs loopback and a constant-time secret match, `backend/src/http`; `site::is_local`, `backend/src/site/site.cpp` |
| S | Stolen browser session | cookies store only the SHA-256 of the token; `SameSite`; password asked again for sensitive steps; password or e-mail change ends other sessions, waiting codes and what programs hold, at one moment for all (`close_access`) (`backend/src/auth/ARCHITECTURE.md`) |
| T | Cross-site form posts | every POST needs a JSON content type; foreign `Origin` with a session cookie on a changing method gives 403 (`site::gate`) |
| R | Who did what | admin and game events go to logs and alerts (`backend/src/logs`, `site/alerts.cpp`); a critical action of the admin side goes to every admin by mail as well (`site/critical.cpp`) |
| I | Account enumeration | same answer for taken and free e-mail, for a forgotten password also while signing in is closed and only an admin gets a code; fake Argon2 check for missing accounts (`waste_password_check`) |
| I | Secrets in the database | the network secret, gossip key, ticket and member private keys, member secret, the password of ScyllaDB and the alert tokens in `site_settings`, the node secrets the main keeps in `network_members.secret` and the admin authenticator secrets (`users.totp_secret`, `users.totp_pending`) are locked with AES-256-GCM under a key in a file (`site/secrets.cpp`, `secret_key_path`), so a copy of the database alone shows none; a plain value from before the lock is locked at the next start, and a server whose key can't open the secrets of the site, of a node or of an admin doesn't start (`seal_stored`); responses show booleans for secrets; settings for the public never carry them (`site/ARCHITECTURE.md`) |
| D | Login brute force | codes of 8 letters (40 random bits), 5 tries per ticket; wrong passwords of an account: 10 per address in 15 min, after 50 from everywhere 3 per address, the server's own machine counts too (`limits::Guesses`); second step 5 tries per ticket, 10 wrong codes per 15 min; every try is taken before it is compared (`auth/ARCHITECTURE.md`) |
| D | Lock an owner out with wrong tries | right passwords don't count and every address has tries of its own; a browser that signed in before counts apart (`known_device`), for the password and for the second step; an e-mail that got 5 mails while a code lives gets tickets that open with the newest code (`auth/codes.cpp`) |
| D | Flood of sign ups and mails | 30 sign ups an hour per address, 100 per line of IPv6; codes of accounts go out before everything else, 4 mails side by side (`mail/mail.cpp`) |
| D | Request flood on site routes | per-IP `site_limit` 3000/min and stricter `auth_limit` 30/min on `kAuthPaths` (`site/site.cpp` `limited`); nft guard per address on every server (`deploy/guard/guard.nft.template`) |
| D | A line break or another control character in a head | refused in a request line and in header lines (`plain_line` in `http/request.cpp`), turned into a space in the headers of an answer (`response_head`) |
| D | Argon2 CPU/memory exhaustion | 64 MiB, 3 iterations, slot pool `clamp(cores/2,1,4)`, fair share between games, 1 s wait for a slot (`auth/crypto.cpp`) |
| E | A banned or held user keeps access | `session_user` returns nothing for banned; `refuse_held` blocks changes of held accounts, `games::refuse_stopped` uploads into their games and into locked ones |
| D | Many requests at once to pass a limit | counting and adding is one transaction in a line of the game (`db::line_up`): loops, plugins, templates, deploy keys, folders; a room gets its id only with a place (`take_place` in `rooms/rooms.cpp`) |
| E | SQL injection | all SQL uses parameters; the one string glue (`secret_column` in `auth/second_factor.cpp`) must stay a constant |
| S | Words of a stranger in a mail of the site | the name in a greeting has only letters of an alphabet, digits, space, `-`, `'`, `_` and 32 bytes (`greeting_name`); the mail about a plan request names the account only (`site/plan_requests.cpp`) |
| E | Google sign-in forged | panel login uses the claims of the id token received directly from Google over TLS (`auth/ARCHITECTURE.md`) |
| T | Rubbish or markup in the label of a link (`?from=`) | 1 to 32 letters a to z, digits and minus, else it is none (`auth::clean_label`), and the table refuses anything else (`CHECK` in migration 223) |
| I | The label of a link tells where somebody came from | only the admin side has it (`GET /api/admin/users`); no cookie and nothing in the browser keeps it; on the way over Google it is locked with AES-256-GCM behind the `state` |

### The log of changes

The main writes every change of its accounts, plans, payments and settings into the schema `office` and keeps it for seven days (`backend/src/office`). `ansekai --undo` puts rows back out of it.

- **Who can take something back**: root on the main, in a shell. No route and no page leads to it, so nobody who got into the admin side can. The program shows first what it would do and does nothing without a yes. Of many rows only the ones that went or changed in one transaction are counted, and whatever happened apart from it is always on the screen: a plan somebody bought, a limit somebody lowered or a ban in the same minute isn't taken back unseen.
- **What never comes back**: whatever lets somebody in or was taken back on purpose. Sessions, codes, tokens, deploy keys and permissions of programs aren't in the log. The password, the second step and the mark of an admin of an account that is there stay as they are. An account that comes back is no admin, and nothing that was open before opens it (`access_epoch`). A server that was taken out of the network stays out.
- **What a person deleted**: a game its owner deleted doesn't come back. An account that went alone stays away until root names it, and `ansekai --forget` takes everything about it out of the log.
- **Payments**: only rows that are gone, only after the name of their table was typed. A charge that never went through stays away, else the card would pay for it twice. Nothing gives a payment an older state.
- **Who can read it**: whoever reads the database of the main, who has the accounts themselves then. Secrets stand in a line as a hash only, the hash of a password is kept for an account that was deleted. No backup and no locked copy has a line of the log.

| STRIDE | Threat | Mitigation |
|---|---|---|
| T | A line is changed in the database so that root puts it back | the hash of each line and the chain over the batches are checked first (`whole` in `office/undo.cpp`). Whoever can write there as the server can change the accounts themselves |
| T | Somebody changes a row past the log | every night each table is compared with its shadow, a difference goes to the admins |
| T | A name of an account writes to the terminal of root | control characters and marks that turn text around are taken out of everything that is shown (`shown`) |
| D | The log stops a change | an error in a trigger never reaches the change, and it waits 200 ms at most for a table of the log |
| D | The log fills the disk | 1 GB at most, off with less than 2 GB free, and the triggers stop by themselves ten minutes after nobody takes the lines away any more |
| D | Somebody changes one thing all day to push the traces of another out | the lines of a row with more than 1000 of them go first; the admins hear when the log reaches back less than two days |

---

## 3. Node servers

### Roles

- **Main**: panel, admin, account database, ticket signing, releases.
- **Node**: hosts games (a game's **home** is fixed for life), has a copy of the owner's account, no site. A node answers 404 for anything that is not a game route, a network route, a ticketed panel call or `/api/site` (`site::gate`).
- **Home**: the member where a game's data and plugins run. The main forwards panel calls for a remote game with a 60 s ticket (`network/homes.cpp`) and passes the answer on as JSON or the bytes of a file, with `nosniff` and a policy that lets nothing run, without headers of the node. A client that reaches the wrong member gets 421 `wrong_home`.

### Signed node calls

- Panel ticket `t2.<user>.<game>.<memberhash>.<expiry>.<signature>`, with `.p` before the signature when a deploy key or the token of a program asked, and in the ticket for files that stands in addresses, so the node gives it less than a person; member ticket `t3.<purpose>.<user>.<game>.<memberhash>.<expiry>.<signature>`. Signature by the main's ticket key, checked with `ticket_public` on the node. A `t2` never opens a `t3` route; a deploy key never gets a panel ticket; `read_member_ticket(request, purpose)` demands the exact purpose (`network/homes.cpp`).
- Only `/api/storage/file` may take a ticket in its address (`kFileRoute`).
- Calls between members (rooms, data lease, world pieces) go through `rooms::network::caller`: member name, gossip key, time within 60 s, not our own name, then the Ed25519 member signature when the member has a key (no fall back to the shared HMAC). The signature covers the receiver, a number used once, the time, the path and the body: a call is good for one member and once, so the one that got it can't send it on. A member of format 3 can't leave them out; only members without a key use the HMAC compare (`rooms/ARCHITECTURE.md` section 6). A wrong caller gets 404. A member writes the data of a player only under an open lease it was given, and a home reaches only rooms that run for it, in the answer to a beat too (`homed_by`).
- Transport between members: TCP link (signed hello, X25519, per-direction ChaCha20-Poly1305 keys, counters as nonces, 60 s hello window, hello within 5 s, at most 256 connections without hello and 16 of one member, frames up to 32 MiB), or QUIC with ALPN `ansekai-peer/2` (every call starts with the name of its member and an Ed25519 signature over the network, the name and a secret exported from this TLS connection; 64 KiB and 5 s at most before that, and a member that was taken out loses the connection), or HTTPS with `X-Ansekai-Ticket` (`network/peers.cpp`).
- Join: only on the main, with a code the admin made: once, within an hour, for one address if the admin wants. Using the code up and making the member is one transaction. The code carries the public key of the main, and the new server takes no answer that isn't signed with it. A name that is taken or removed is refused whatever the code (`network_removed`); the key of a forgotten member opens nothing (`network_forgotten`). The admin hears of every server that joins.
- Keys: a member asks for the shared keys with an HMAC proof of its secret and a signature of its key over network, name and time (60 s); a new member key must be signed by the old one. `admin_remove` and `admin_renew` make the shared keys new, the nodes have them at once.
- Use of accounts: every server tells the others what accounts use on it, over ScyllaDB or, in a network without one, over the main (`POST /api/network/usage`, `usage/member_store.cpp`). Over the main only a member with its own key gets an answer, one call at a time and 240 a minute, 500 rows in each. The main keeps a row only for an account that has a game on that server, by its own list of games. The use of one account on one server may grow by 20 dollars an hour (`usage/brake.cpp`), an account may keep 1 TB there: what is above waits, is charged to nobody and told to nobody until the admin decided, which is a critical action. How much may come at once goes by until when the server told everything, a moment of now that never goes back. A server that tells less than before gives nobody room: the limits go on with the largest numbers, like the bill. The admins hear of that, and of a server that tells use of accounts it has no game of. A server hears only of accounts with a game on it and checks the signatures itself; what it has to believe the main are the largest numbers of a server that tells less now, and the rules of the accounts come from the main as well.
- ScyllaDB: login and TLS (`ANSEKAI_SCYLLA_CA`). Each server signs its rows about use with its member key over network, account, month, server and numbers; the bill and the limits count only rows of members that are signed right, nothing below zero, no older row in the place of a newer one and none from the future (`usage/shared.cpp`). A server that joins again under its name counts from nothing, a row with the key it had before says nothing once the new one told something.
- Names must be real domain names (`allowed_address`); `insecure_network` relaxes this for developer machines only.

### Gossip

SWIM-like UDP: each message has a MAC (current or old gossip key), a replay memory, a 60 s time skew limit and, in format 2, a signature by the member key. Certificates are needed for unknown members or changed role/region; a member's own build info is accepted only from itself; "down" claims need two accusers in 30 s; an "alive" relayed by another needs the member's own stamp. Fields of another type count as missing and a packet that can't be read ends nothing. A server keeps the number it says it is alive with over a restart, whatever its clock did (`network/ARCHITECTURE.md` section 6).

Where a member is follows from its answers alone: an address from DNS, and one a signed packet came from, is only asked beside the one in use, each with a number of its own, and only an answer from exactly that address, signed, under that number counts. The address the name leads to goes first, then the one in use; another one takes over when neither answers (`try_address` and `settle` in `network/gossip.cpp`). The list for the firewall (`write_members`) has the addresses the names lead to and, for a day, those a member answered from while its name leads elsewhere: 4 of these for a member, 8 addresses of its name, only plain IPs, none from the future. They carry a mark of the gossip key, so a server that is taken out leaves nothing open.

| STRIDE | Threat | Mitigation |
|---|---|---|
| S | Fake node joins | join code good once and for an hour, only the main admits, notice to the admin (`network/network.cpp`) |
| S | A server that plays the main to a new one | the code carries the main's public key, certificate and ticket key have to match it (`join_main`) |
| S | Made up use in the name of a server | rows signed by their server (`usage/shared.cpp`) |
| T | A member that makes up use of accounts, floods the main with it or sends old rows again | only accounts with a game there, a rate in dollars and the admin above it (`usage/brake.cpp`), one call at a time, an older row never takes the place of a newer one, and what was seen once isn't charged again (`billing/steps.cpp`). Use that waited is charged only when it had a price as it came (`counted::had_price`) |
| T | A member call sent on or sent again | receiver and a number used once in the signature (`rooms/network.cpp`); a call that may have run goes again only when it does nothing the second time, the writes of a trip have numbers that are saved with them and run once, also when the home started again; a counting write whose answer got lost isn't run by anybody else |
| D | One slow game takes the trips and the starts to a server from the others | games whose trips take long have places of their own, 3 to one home; one start of a game on a server at a time, starts with a world apart from the others; what one game waits for says nothing about the server to the rest |
| S | Fake gossip | MAC + replay + signature + certificate |
| S | A packet of a member is sent again from another address, or its packets are passed on, to become its address or to get into the firewall | the address has to answer a ping of its own and the member stays where it answers itself (`network/gossip.cpp`); at most 8 addresses are asked in a second, whatever comes in |
| S | The name of a member leads to somebody else for a while | he is only asked and has no key to answer with; the member stays where it answered |
| E | A server that was taken out stays in the firewall under the name of another one | addresses count only under the gossip key they answered with, and the key changes with every server that goes |
| S | Fake member call | signed tickets, Ed25519 caller signature; over TCP a signed hello, over QUIC a signature at the start of the call that works on one connection only (`network/peers.cpp`, `take_hello` in `webtransport/server.cpp`) |
| D | A stranger on the port of members | TCP: hello within 5 s, 256 connections without one; QUIC: the signature within 5 s and 64 KiB, 256 connections per address, Retry; both: calls of one member have a part of the queue and of the threads; over QUIC a member that sends faster than its calls run waits |
| T | Altered node call | signature covers the ticket text; peer frames are AEAD |
| R | A member denies an action | signatures name the member |
| I | Node learns main secrets | a node only holds what `store_join` gives it: certificate, ticket public key, member secret, gossip key, network key for releases, login of ScyllaDB, member list |
| D | Dead or lying member | circuit breaker per member, max 16 calls in flight, "rest" 10 s after no answer (`homes.cpp`); `down` needs 2 accusers |
| D | A member that hangs, reads nothing or never stops sending | one time for connecting, writing and the answer of a call, a write ends after 5 s without progress; answers of 32 MiB at most on every transport (`network/sockets.cpp`, `http/collect.cpp`) |
| E | A node answers the panel with a page or a script | only JSON, the bytes of a file and a PNG go on, `nosniff`, `sandbox`, no headers and no redirects of the node (`passed_on` in `network/homes.cpp`) |
| I | A server the admin took out | from then on no call, no ticket and no client goes to it, and its connections close (`network/homes.cpp`, `network/peers.cpp`) |
| D | Slow or stuck join | pending game creations are retried every 10 s and dropped after 2 minutes (`sweep_pending`) |
| E | Stolen member secret | the secret alone gets no keys, the question is signed with the member key too; `admin_remove` and `admin_renew` make the shared keys new |
| D | Alerts of one node bury the others | 20 open problems, 20 new ones and 20 notices in an hour per node, the title says which node speaks (`site/alerts.cpp`) |
| D | A node goes quiet with its trouble | events wait in memory until the main took them, the name of the main is kept for when the database of the node is away (`site/alerts.cpp`) |
| D | A node answers nonsense during a rollout | fields of the wrong kind count as missing, one node stops nothing for the others (`network/rollouts.cpp`) |
| E | A room server lies to its home | beats clamped by time since last beat, ten seconds for late ones once for the life of a room, a room once in a beat and its use once however often it is told, logs capped, `home_batch` only from members with an open room of that game, modules in `kModules`, reads in `kReadCalls`, one trip of a member and game at a time, changes of player data only with a good key and value |

### Which machine is the main

A main that comes back out of a copy has the same database, name and keys as the machine it replaces, and as whoever has a copy that was opened. A number tells them apart (`backend/src/office/`): a higher one needs a paper signed by the root key, and that key is on no server. Every member keeps the highest paper and takes tickets only with the key in it. A main asks the others before it opens a port, once a minute and right before each charge.

| STRIDE | Threat | Mitigation |
|---|---|---|
| S | An old copy, a node or a member key is used to play the main | only the root key signs a paper, with the network, the name of the main and a new key in it; a paper of another network, for another name or with a lower number is nothing (`office/papers.cpp`) |
| S | Orders with the ticket key out of an old copy, after a restore | a member that knows the paper checks tickets with its key, also those of a browser; the answer with the keys of gossip carries a proof of it |
| S | An old machine wakes up, or was only cut off | it asks before it opens anything and once a minute; a higher paper closes it, then it answers 503 and has no job, no mail, no charge and no order |
| T | A database that is older is put under the main and paid weeks are charged again | a file beside the database counts what happened with money; charges wait until Paddle told every event and every charge since (`billing/catch_up.cpp`) |
| T | Two machines run on copies of one disk | every start names the ones before it, a member that hears two that don't follow one another says so to both: neither charges |
| T | A node claims games of others, or makes up accounts and holds, while a main catches up | it speaks for its own games only, an id or a key that two claim is nobody's, 1000 games at most; an account that comes back has no password and no plan, a hold or a lower limit waits for the admin |
| E | A made up server that is signed with the ticket key of an old copy gets into the network while the main comes back | a name only gossip knows gets no keys and has no voice; it joins with a code of the admin (`network/network.cpp`) |
| T | An event of Paddle from long before the copy comes after it, or comes again while nobody knows its account yet | events are asked for from four days before the copy; until that list was read the webhook answers 503 and nothing is taken (`billing/catch_up.cpp`) |
| R | A charge without an answer from before the restore | it is never sent again by itself, the admin sees it on the Network page |
| I | Asking who the main is | a stranger learns the number and the paper, who was taken out is for the key of the network |
| D | A member that lies to close the main or to hold back its charges | words close nothing, only a paper does; a lie counts as a missing yes, more than half are needed, and the admins hear it |
| D | A member that says it came back out of a copy and then tells its games slowly or without an end, to keep the main from giving out releases | full pages only and a minute for all of them, the other members are asked again in between (`office/round.cpp`) |
| D | A stranger sends made up papers | 30 questions a minute for each address, 16 KB, the shape is read before a signature is checked |
| E | The list of what only the old machine has comes from somebody else | plain letters on the terminal, only accounts and games of the named lines, never a password or an admin (`office/restore.cpp`) |

Other facts: Member routes answer 404, never 403, to hide themselves.  `POST /api/network/release/take` is guarded by `from_main(request)`.

---

## 4. The admin panel

Pieces: the hidden path, the admin header, TOTP, the unlock, the code of critical actions, the setup wizard, local-only gates.

- **Setup wizard** (`POST /api/setup`, `site/site.cpp`): only on a request that is `is_local` (loopback and frontend secret) and only while `setup_done = false`. With `ANSEKAI_SETUP_TOKEN` set, which `install.sh` makes for a new server, it also needs that code (constant-time compare): an account on the machine isn't enough. The write is `UPDATE ... WHERE setup_done = false RETURNING id`, so only one setup wins. The setup creates the admin path (`random_token(kAdminPathBytes)`).
- **Hidden admin path**: the panel sends `X-Ansekai-Admin: <path>`; `admin_of` compares it in constant time with the stored path, then requires a signed-in user with `is_admin`; otherwise the route answers 404 `not_found` (`site::admin_of`). All `/api/admin/*` routes go through it.
- **TOTP**: every admin must set up an authenticator app and recovery codes (an admin without it gets nothing from `admin_of`, only the setup routes use `admin_before_second_step`; `auth/second_factor.cpp`, routes `/api/admin/second-factor/*`). When enabled, login returns a second-step ticket; 5 tries per ticket, 10 wrong codes per 15 min, taken before the code is compared, those of the admin's own browsers apart from those of others; a TOTP step is single use (`UPDATE ... WHERE totp_last_step < $2`); recovery codes have 16 letters (64 random bits), are single use (`used_at IS NULL`), and using one tells the admins. Enabling asks the password again (`check_password`), disabling and new recovery codes are critical actions.
- **Unlock** (`site/critical.cpp`): a session that signed in sees nothing of the admin side but what to give for it. The password, a code of the app (never a recovery code) and a code mailed to the admin open it for 8 hours (`sessions.admin_until`). A sign in with the password and the app counts for both for 10 minutes, one over Google or after a new password doesn't. A sign out, a lock, a new password and a new email end it.
- **Critical actions**: one table names every POST route of the admin side and whether it is critical; the server doesn't start with a route that isn't in it. A critical request runs only with a ticket and its code (`X-Ansekai-Confirm`). For a ticket the admin gives the password and a code of the app again, then a code goes out by mail with the words of the action, read from the database. The code opens this one request: the ticket holds a SHA-256 over the method, the path, the body, the account and the session. It lives 10 minutes, takes 5 tries, each counted before anything is compared, works once and ends with a new password or email. Every admin gets a mail after the action. Critical are the network (servers in and out, keys, transport, rollouts, the login of ScyllaDB), holds and plans of accounts, plans and their prices, payments, who may sign in or sign up, the seller, where alerts go, the mails of games and their numbers, game jams and gifts, deleting a page of the docs, and the second step itself. What stays plain are texts, pictures, incidents, looking and tests.
- **`ansekai --admin-code`** prints a new code for the newest open ticket. It needs the settings file of the server, who reads that can change the database as well.
- **The inbox is asked at the admin side, not at the sign in** (`auth/routes.cpp`, `site/critical.cpp`): signing in takes the password and the app, opening the admin side the code by mail as well. A mail server that fails doesn't keep out the person who fixes it: without one the code stands in the log of the server, and `--admin-code` prints one on the machine. An admin that never gave an email opens the side with the password and the app, no critical action goes through until there is one, and giving one takes the password and a code of the app.
- **Private site and nodes**: 404 for anything not allowed (`site::gate`).
- **`/metrics`** needs `is_local` or a bearer token from the env file (`metrics/metrics.cpp` `may_scrape`).

| STRIDE | Threat | Mitigation |
|---|---|---|
| S | Guess the admin path | 64 random bits; constant-time compare; 404 on mismatch; plus sign-in and `is_admin` |
| S | Stolen admin password | Argon2id, wrong passwords counted, TOTP second step required for every admin; ten wrong codes or a used recovery code tell the admins; the admin side also takes a code from the inbox |
| S | Stolen admin session | it opens the admin side only with the password, the app and the inbox; an open one can look and change what is plain, every critical action asks for all three again; wrong ones count apart from the sign in, 10 in 15 minutes, the tenth goes to every admin by mail |
| T | Get a harmless code and use it for something else | the code belongs to its ticket and the ticket to one exact request; the subject and the text of the mail say what it does, texts of the request stand in it in quotes, on one line and at most 200 letters |
| T | Something changes between the question and its code | the ticket holds the request as it was asked, another body gets `confirm_changed`, and so does a save of the settings or the setup when somebody else moved one of their switches since the mail; a change of plans also names the state it was decided on (`revision`), else `plans_changed` and nothing is done |
| T | A critical action runs twice because its first answer got lost | a ticket works once; the same request of the same session sent again hears that it was sent before (`confirm_done`), any other `code_expired` |
| E | A new route of the admin side nobody decided about | the server compares its table with its routes at the start and ends with the name of the route (`critical::check_routes`) |
| R | An admin denies an action | every admin gets a mail with the words, the account, the address and the time, the log has the same |
| T | Cross-site request to admin | JSON content type required; `Origin` check; cookies `SameSite` |
| E | Second admin created | `create_admin` is reached only through setup |
| E | Setup by another user of the machine | the setup code of `install.sh` (`wrong_setup_token` without it), in a file only root and the server read |
| E | Local-only setup hit from outside | `is_local` needs loopback and the frontend secret; a proxy that passes headers cannot fake it (comment in `site::is_local`) |
| I | Settings leak | secrets never in public settings JSON; `good_webhook` blocks server-side requests to other hosts; `web_address`, `github_repo`, `version_api` limit outgoing URLs (https, known hosts) |
| D | Many admin calls | same per-IP limit as the site |
| E | Reaching the admin side | the hidden path, the login, a second step every admin sets up, and the unlock with a code by mail |
| D | Fill the inbox of an admin | five codes in ten minutes over the unlock and the critical actions together; the password and the app come before the mail |

---

## 5. Player-facing surface

### Identity model

- The **game API key** (`X-Ansekai-Key` or `key`) is public by design (CORS is open on purpose). It only picks the game (`players::request_access`).
- A **player token** proves the player. Token types are checked exactly (no `alg: none`, HMAC with `CRYPTO_memcmp`, Ed25519, PASETO pre-auth encoding); `iss` = `ansekai`, `aud` = game id, `exp`. A signed token also needs a session row, and the row join includes the game id (`players/ARCHITECTURE.md`).
- **Tickets**: a room ticket is one use, 60 s, in the memory of the server that made it (`rooms/ARCHITECTURE.md`). A storage link is an HMAC-SHA256 of `id.expires.etag.access` with the game's token secret, at most 7 days. A world upload ticket is `world.<user>.<game>.<until>.<hmac>` or a member ticket with purpose `world_upload`.
- **Links** (Self packet over TCP/UDP): session key = HKDF(KEM secret, salt = TLS key); only over TLS unless `config.insecure_link`; AEAD tag checked before the replay window; no reply on failure; UDP amplification bounded by the 3x rule and probes; 200000 sessions, 20000 per game, 512 per address, one without a packet goes after 30 s; what a session keeps for later is limited in bytes, for one and for all (`link/ARCHITECTURE.md`).
- **WebTransport**: TLS 1.3, ALPN `h3`, address-bound Retry tokens, 256 connections per address, packets of a connection only from the address it was opened from, `kMaxSessions`; room tickets by `rooms::socket_accept`, module keys by `players::socket_accept` (`webtransport/ARCHITECTURE.md`).

### The gate

Every client route calls `request_access` then `check_gate` (`players/routes.cpp` `refused`), in this order: game stopped (403 `game_stopped`), SDK off (403 `sdk_disabled`), engine SDK off (403 `sdk_off`), overage limit except for `auth` and `data` (403 `overage_limit`), wrong connection mode (403 `wrong_connection`), then the per-game-and-module IP policy from `limits` (`backend/src/limits`).

`src/limits` details: allow and block lists (CIDR, up to 100 per list), up to 10 rules, windows up to 7 days, block time up to 30 days, up to 1,000,000 requests; scopes per IP or global; IPv6 counted per /64; allow/block lists win over rules; counters in 16 shards each with 200,000 counters at most, old ones dropped first, blocked keys survive a flood; a random seed stops aiming keys at one shard (`limits/ARCHITECTURE.md`). Counters are kept in memory. Rules are set per game and module by the game owner in the panel. A separate fixed limit of 100 e-mail answers per hour per game and IP protects register, upgrade and the routes that send codes (`players/routes.cpp` `kEmailChecks`), those also 300 per line of IPv6 (`kCodesOfLine`). Wrong passwords of players are counted in every game, with rules of its owner or without: 10 per player and address in 15 min, after 50 from everywhere 3 per address, and 50 per game and address (`check_password`). Work is also bounded by the pools: each address of a game has a lane with 64 queued jobs on HTTP and the link, and all lanes of a game share a quarter of the queue and half of the threads (`http/ARCHITECTURE.md`, `link/ARCHITECTURE.md`).

### Route table

Legend: **Key** = valid `X-Ansekai-Key`. **Token** = valid player session (`session_player`). **Gate** = `check_gate` as above including the module's `limits` policy. "Panel" = signed-in owner of the game (`panel_game` or `games::find_game`; non-owners get 404 `game_not_found`).

#### Player routes (`players::add_client_route`: CPU scope, open CORS)

| Route | Who may call | Auth check | Limit |
|---|---|---|---|
| `POST /api/players/register` | anyone with the game key | Key, Gate; body JSON | Gate; 100 e-mail answers/h per game+IP; Argon2 slot pool |
| `POST /api/players/login` | same | Key, Gate; password 8-128; fake hash on unknown e-mail | Gate; wrong passwords per player and per address; Argon2 pool |
| `POST /api/players/guest` | same | Key, Gate | Gate; idle guests cleaned by owner setting |
| `POST /api/players/google` | same | Key, Gate; RS256 with `kid`, issuer, audience, expiry, `email_verified`, token at most 4096, a token signs in once (again for 2 min) | Gate |
| `POST /api/players/upgrade` | signed-in guest | Key, Gate, bearer token | Gate; 100 e-mail answers/h |
| `POST /api/players/forgot` | anyone with the game key | Key, Gate; the same ticket for every address | Gate; 100 e-mail answers/h; mails per player and per address (section 12) |
| `POST /api/players/reset` | holder of a ticket and its code | Key, Gate; 5 tries per ticket; password 8-128 | Gate; Argon2 pool only after a right code |
| `POST /api/players/verify`, `email`, `confirm` | the player | Key, Gate, Token; `email` asks for the password and, when the address is proven, for its code too | Gate; 100 e-mail answers/h; wrong passwords as for login |
| `POST /api/players/logout`, `GET /api/players/me` | the player | Key, Token | Gate (token calls) |
| `POST /api/link/session` | anyone with the key (TLS) | Key, Gate; `tls_required` unless insecure_link | 200000 sessions, 20000 per game, 512 per address |
| `GET /api/link/webtransport` | anyone | none (public connection info) | site limit not applied to game paths |
| `GET /api/network/ping` | anyone | none | none beyond guard |
| `GET /api/network/home` | anyone with the key | Key lookup only | none beyond guard |
| `POST /api/data/get,list,set,delete,increment` | player | Key (module `data`), Token, per-key Access rules, key/value checks (`valid_key`, `storable`) | Gate; value limits |
| `POST /api/cache/get,set,delete,increment` | player | Key (`cache`), Token; shared keys read-only (403 `read_only_key`) | Gate; 12 KB value, TTL at most 30 days |
| `POST /api/realtime/get,list,set,delete,sync` | player | Key (`realtime`), Token; `Server` paths look absent (404); writes need `Shared`; sealed cursors | Gate; size 4096; plan storage (403 `storage_full`) |
| `POST /api/plugins/call` | player, or anyone for a public rpc | Key (`plugins`), `call_access`, Token for non-public rpc, then Gate | Gate; sandbox limits (section 6) |
| `POST /api/storage/info,list,url,update,delete` | player | Key (`storage`), Token (`session_of`), ownership via `readable` / `not_your_file` | Gate; plan limits |
| `POST /api/storage/upload` (stream) | player | Key, Token, Gate, `valid_content_type`, size vs plan | plan space, disk reservation, a size of at most 2^48, no more bytes than it named, 12 hours, 1 day trash row |
| `GET /api/storage/file` (stream) | signed link holder, or key plus token, or panel | HMAC link (constant time, at most 7 days) then Gate; otherwise `readable` | Gate also for links |
| `GET /api/content` | anyone with the key | Key (`content`), Gate | Gate |
| `POST /api/rooms/join,current,match,cancel,create,list,regions` | player | Key (`rooms`), Token (`session_player`), Gate; `tls_required` where set | matching 120 s wait; room limits (section 7) |
| `POST /api/rooms/link` | holder of a room ticket | one-use 60 s ticket, TLS | ticket life |
| Link and WebTransport messages | session holder | AEAD session / ticket, then `players::link_call` / `socket_message` apply the same Gate | link: per session 256 waiting (64 KB, 10 s), 320 stored answers (128 KB); WebTransport: 256 calls and 4 MiB per session |

#### Panel route families (signed-in owner; admin routes also need the hidden path)

| Route family | Who may call | Auth check | Limit |
|---|---|---|---|
| `/api/auth/*`, `/api/account/*` | anyone (sign-up, login, reset) / signed-in user | code and password checks, `is_json`; Google state cookie; an admin that moves its email also gives a code of the app | `auth_limit` 30/min per IP; mails per e-mail, wrong passwords per account, sign ups per address |
| `/api/games`, `/api/game`, `/api/game/*` (modules, limits, sdks, tokens, players, plugins, loops, rooms, worlds, data, cache, storage, content, usage, metrics) | game owner | `request_user` + ownership; `refuse_held`; locked game 423; non-owner 404 | `site_limit` 3000/min per IP |
| `/api/deploy-keys*` | owner (cookie session only) | a key can never manage keys | site limit |
| `/api/game/mail*` | owner in person | sign-in and ownership, no deploy key and no program; on a node a ticket of a person | per owner: 60 changes and 10 tests an hour, 240 designs, 60 previews with a QR code, 120 looks and 600 pictures a minute, 120 saved templates in 10 minutes |
| `GET /api/mail/ready`, `POST /api/mail/limit`, `/api/mail/testers*` | signed-in user, about the own account | `request_user`, no program; the game has to be of this account | 10 testers, 10 invitations a day, one a day for an address over all accounts |
| `/api/deploy/whoami` and 26 `kRoutes` | deploy key | key hash, scope read/write/publish/delete, game id; refused on a node and for banned owners (`auth/deploy_keys.cpp`) | per route scope |
| `/api/billing*` | owner | sign-in, payments on, terms, ranges, game ownership | per account and hour: 10 top-ups, 20 checkouts, 20 customer pages, 3 tries again of a refused charge |
| `GET /api/costs` | signed-in user | `request_user`; only games of the account; a month from its own list; a node is asked with a member ticket and only speaks for games that live on it | 60 a minute per account |
| `GET /api/jam`, `/api/jam/logo`, `/api/jams/shown` | anyone | none; say what a jam gives and whether it takes people, never its code; the page of a jam says how many joined, a number and never who; a logo goes out as a picture alone (`nosniff`, a policy that runs nothing) | 1200 a minute per address, one count for the three |
| `GET /api/jams`, `POST /api/jams/join`, `POST /api/jams/game` | signed-in user | `request_user`; a held account can't join or move a game; only own games go into the places of own jams, with the row of the account held, and the plan never gets a game more than it has room for; the code is the only way in and compared in constant time, its link may be public, so the seats say how many come in; they are taken with the row held, and an account made with the code takes its seat in the same transaction, also while pre-registration is on | joining and moving a game: 10 a minute each per account |
| `/api/admin/jams*` | admin | `admin_of` (404 to others); addresses of itch.io are reduced to the name of a jam before anything is fetched; a logo is at most 400 KB and told by its bytes; a gift is a paid plan for at most 24 months or at most $1000 a person, goes only to people who are in the jam and aren't banned, once each, and the same one twice within a minute is refused | looking up: 20 a minute |
| `/api/admin/mail*` | admin | `admin_of` (404 to others); the switch opens only after a check of the same settings came back; a number for a developer is never above what Amazon takes | site limit |
| `GET /api/billing/link` | anyone with a payment link of Paddle | payments on; only an id of the right form; only a transaction of this site in the environment that runs, one a browser made for no customer of ours is refused; answers the state, the public token of the checkout and the account with the first letter of its email | 10 a minute per address, 30 for all strangers together and then one for each line up to 30 more, a count of its own for an account with a subscription, 2 wait for Paddle at once |
| `/api/billing/paddle` | Paddle only | HMAC-SHA256 over `ts:rawbody`, constant-time, 300 s window | none besides the signature |
| `GET /api/admin/state`, `POST /api/admin/unlock`, `/unlock/code`, `/lock` | admin whose session didn't open the admin side | `admin_before_unlock` (hidden path + login + `is_admin` + TOTP) else 404; the state says only what to give, the email with its first letter alone | `auth_limit` for the unlock; 10 wrong in 15 min for an admin, 5 tries for a ticket, 5 mails in 10 min |
| `POST /api/admin/confirm` | admin with the side open | `admin_of`; password and app, for a path of the table that is critical and a body whose words can be made | as for the unlock |
| `/api/admin/plans*` | admin | `admin_of`; making, saving, selling and deleting are critical and carry `revision`; every limit has a range (`auth::check_limits`, and a CHECK in the table); Paddle is asked about each new code | 8 plans at most; 3 requests wait for Paddle at once |
| `/api/admin/*`, `/api/setup` | admin / local setup | `admin_of` (hidden path + login + `is_admin` + TOTP + unlocked session) else 404, critical ones also a confirmed ticket; setup: `is_local`, once, setup code | site limit |
| `/api/plan-requests` | owner | sign-in; takes only a plan that is sold and dearer than the own one; the admin routes of it as above, approving is critical | site limit |
| `/api/oauth/*`, `/oauth/*`, `/mcp` | see section 10 | | |
| `/mcp/docs` | anyone, where the site is public | none, an `Authorization` header is not read | 60 calls a minute from one address (IPv6 per /64), a body of 16 KB, a question of 500 bytes |
| `/api/game/ticket`, `/api/regions` | owner / signed-in user | sign-in and ownership; the regions are those with a server that takes new games | site limit |
| `POST /api/admin/network/games` | admin, on the main only | `admin_of`, critical; a server of the network and a yes or no. The words of the code say where new games go then | site limit |
| `/metrics` | local panel or scraper | `is_local` or bearer token | none |
| `/api/health`, `/api/site*`, `/api/docs*` | anyone | none | `/api/site` exempt from the site limit |
| `GET, POST /api/mail/choices` | holder of the link below a mail, also on a node | key of the link, locked by the server | 30 presses a minute for one link |
| `GET, POST /api/mail/tester` | holder of the link in an invitation or a test | key of the link, made by the server; opening it changes nothing | 30 presses a minute for one link |

#### Member routes (404 to everyone else)

| Route | Who may call | Auth check |
|---|---|---|
| `POST /api/network/join` | a new member, on the main only (a node answers 404) | join code (its hash, unused, under an hour, for this name), name, region, format, member key, not taken, not removed; whether it takes new games is a yes or no, the admin changes it later |
| `POST /api/network/mail/send`, `/api/network/mail/name` | a member, on the main only | member ticket; only for a game that lives on this member. The main reads the owner, the plan, the address and every limit from its own database |
| `POST /api/network/key`, `/rekey` | a member | HMAC proof with member secret and a signature of the member key; new key signed by the old; `/rekey` needs a ticket |
| `POST /api/network/update` | main to node | ticket |
| `GET /api/network/release`, `/release/package` | members | `X-Ansekai-Network-Key`; strict package name regex |
| `POST /api/network/release/take`, `GET .../take` | the main only | `from_main`, ticket ("-","-") |
| `POST /api/network/games`, `/games/drop`, `/games/stop`, `/users` | main to node | member ticket `t3` of purpose `create`/`drop`/`stop`/`user`; role must be `node`; every number of a plan that comes with an account has a range (`auth::check_limits`) |
| `GET /api/network/costs` | main to node | member ticket `t3` of purpose `costs`; answers for the account in the ticket only |
| `POST /api/network/rooms/batch,start,beat,home,join,add,close,changed` | members | `rooms::network::caller` (signature for this receiver, once), room ownership checks |
| `POST /api/network/data/take,apply` | members | `caller`; token for the game, change order, expiry |
| `POST /api/network/worlds/piece` | members | `caller`; the member must have a room of that world |
| `GET /api/network/numbers`, `/databases` | main | ticket (user and game `-`), role must be `node` |
| `GET /api/network/metrics` | main | (`metrics/metrics.cpp` `member_metrics`) |
| `POST /api/network/alert` | nodes | `rooms::network::caller`; 20 open problems, 20 new ones and 20 notices in an hour |

| STRIDE | Threat | Mitigation |
|---|---|---|
| S | Forged player token | exact header text, constant-time HMAC, signature checks, session row bound to game |
| S | API key abuse | key is public; real power needs a token; gate order does the cheap checks first |
| S | Guessing the passwords of players, or a list of leaked ones from one address | wrong passwords counted per player and per address in every game (`limits::Guesses`) |
| S | A Google token copied from a log or a device | a token signs in once per game (`google_tokens_used`), again only for 2 minutes |
| T | Replay of Self packets | counter nonce with direction byte, 64-bit replay window after the tag |
| R | Player denies an action | plugin and room logs (owner only) |
| I | Existence of other players' data | private data and files answer 404 |
| I | Which e-mails have a player, asked with a forgotten password | the same ticket and the same answers for every address (`players/codes.cpp`) |
| I | Uploaded file runs script in the browser | `shown_inline` only safe types; `Content-Security-Policy: sandbox`, `nosniff` |
| D | Flood of register/login | Argon2 pool with fair share, Gate, e-mail limit, wrong passwords refused before the hash, guard nft |
| D | Many sessions | a game has 20000 of 200000, an address 512; one that never sends a packet goes after 30 s (`link/sessions.cpp`) |
| D | Many connections of one address | 256 at once on each port (`ANSEKAI_ADDRESS_LIMIT`), an IPv6 /64 counts as one address, and for all of them 80% of the descriptors, half for HTTP and half for the link (`core/places.cpp`) |
| D | JSON that goes very deep | at most 64 lists and objects inside each other, counted before the text becomes a value (`core/json.cpp`); the `id` of a call to `/mcp` is a text, a number or null |
| D | Half a QUIC handshake, or a closed connection that still gets packets | a handshake is through within 15 s; a connection the client closed goes at once with all it holds (`webtransport/server.cpp`) |
| D | Garbage on link ports | dropped silently; TCP frame over 16 KiB closes; silent connections closed after 30 s |
| D | Clients that send slowly or nothing | a request whole within 30 s, an upload never silent for 60 s, with at least 16 KB a second after five minutes; a WebSocket that says nothing gets a ping after 30 s and closes after 90 s without an answer (`ANSEKAI_SOCKET_QUIET`); TCP keep-alive (`http/server.cpp`) |
| D | Clients that ask and read nothing | 2 minutes without a byte read closes, 30 s when the answer was the last one; the downloads of a thread share 8 MB of what may wait (`limit_writes`), and the clients of a thread that hold the most go above 32 MB (`make_room` in `http/server.cpp`), over QUIC above 512 MB of all (`let_heaviest_go` in `webtransport/server.cpp`) |
| D | Slow requests of one address or one game | each address stands in line by itself with 64 waiting requests; the requests, the calls on its sockets and those of its rooms share a quarter of the queue and half of the threads of a game, one that names no checked key counts by its address (`lane_of`, `core/thread_pool.cpp`) |
| E | Player calls an owner route | owner routes need a cookie user; keys and tokens do not map to them |
| E | Join with a rate-limit key collision | `owner` passed to `Limiter` |

---

## 6. Luau and Kumi plugin sandbox

Owners' code (plugins, loops, room templates) is the main code-execution risk. Kumi graphs are only data: the graph is never executed or read by the server; only the generated Luau runs (`kumi/ARCHITECTURE.md`, graph at most 512 KiB).

### What the sandbox does

- Luau (not native): `lua_newstate` with a custom allocator per run (`plugins/vm.cpp`), `luaL_sandbox`, `luaL_sandboxthread`, `debug` removed, the `ansekai` API tables set read-only by hand, an `interrupt` hook for time. Bytecode is trusted only if it came from `compile`; foreign bytes must never be loaded.
- Fresh sandbox per run (rpc, hook, job): the machine is closed at the end of the scope (`Machine`). Loops and rooms keep a machine alive between steps (`LoopMachine`), so they keep state by design, with 16 MiB instead of 8.
- One transaction per run: `execute` opens a `Transaction`; only an outcome `Done` commits. `Failed`, `TimedOut`, `OutOfMemory`, `Crashed` and dry runs roll back, and held realtime changes are dropped with them (`plugins/ARCHITECTURE.md`). The top of the code has no database access.
- Panel save and test: logged-in owner, UUID, owns the game, plugin belongs to the game.

### Limits (`plugins/vm.cpp`, `plugins/ARCHITECTURE.md`)

| Limit | Value |
|---|---|
| Memory | 8 MiB per run, 16 MiB per loop machine (Luau and physics together) |
| Code time | 100 ms (server-call waiting time added back); wall clock 5 s; loop step 1 s, a `leave` or a `stop` 5 s. Functions of the Luau library with long loops of their own look at the clock too (`cmake/luau-time.cmake`), and so does every table that is turned into JSON or into the state of a room |
| Database | one statement 3 s in a run, 1 s in a step; 1 s for a row that another run holds; 4 s in a `leave` or a `stop`, 4.5 s for the writes of a remote room (`run_limits`, `step_limits`, `write_limits`) |
| Server API calls | 100 per run, 50 per loop step |
| Logs | 20 lines, 500 bytes each |
| Result / table depth | 64 KiB / 32 |
| Source size | 64 KiB; 50 plugins per game; 256 rpcs and 64 jobs per plugin; job interval 60 s to 30 days |
| Room sends | 1000 messages and 4 MiB per step |
| Pool of hooks and jobs | 8 threads, queue 8192; of one game 2 threads, 256 waiting hooks and 256 waiting jobs |
| Compiled code | 128 MB for every game together, what wasn't used for the longest time goes first (`plugins::compiled`) |
| Physics | 4 worlds per machine, 4096 bodies per world, step cut at 0.25 s, 1024 contacts per step; a step ends with the time of the code, one of a room after 200 ms (`plugins/physics_step.hpp`); a 2D world that has its pairs looks for no more in that step, and a fast body stops looking with the time of the step (`cmake/box2d-pairs.cmake`, `cmake/box2d-hits.cmake`); the trees of bodies, levels and meshes stay inside the arrays of Jolt (`cmake/jolt-trees.cmake`) |
| Failing job | not retried before its next turn (`next_run` moved first) |

Errors to clients: `Failed` 422 with the plugin's code, `TimedOut` 500 `plugin_timeout`, `OutOfMemory` 500 `plugin_out_of_memory`, others 500 `plugin_error` without detail; details go to the owner's logs only, 2000 bytes of them. Player ids are checked against the database (`player_argument`); a text that is no id finds nobody (`db::id`). Physics options must be finite and in range; raw reads (`lua_rawgetfield`) so metatables cannot run code.

### Tests

`backend/tests/fuzz/luau_fuzz.cpp` (hostile Luau through the sandbox), `backend/tests/fuzz/physics_fuzz.cpp`, `backend/tests/code_test.cpp` (library, bodies and steps end in time), `backend/tests/crashes_test.cpp`.

| STRIDE | Threat | Mitigation |
|---|---|---|
| S | Code acts as another player | `player_argument` checks id and game; caller's `GameAccess` is already checked |
| T | Code corrupts other games | one game id per run; Transaction rolls back on failure |
| T | Metatable tricks, global changes | read-only API, raw reads, sandboxed globals |
| I | Reads outside its game | database access only through the API |
| I | Code learns the address of a player or writes to anybody | `ansekai.mail.send` names a player, only to an address that player proved, never after a no (section 12) |
| D | Infinite loop or memory bomb | interrupt hook, also inside the functions of the library, and allocator limit; a full machine is closed like any other |
| D | Code the server dies with | written down at the death (`core/crashes.cpp`): the code of a game it died with twice in a day rests on that server for a day and longer every time, whatever the game changes, and an account with three deaths rests with all of its games; no other game pays for it, its loops come back by themselves, and the admins hear of each death once and can lift a rest |
| D | Queue flood by one game | 256 waiting hooks and 256 waiting jobs of a game, in lanes of their own; dropped when full or over the usage limit |
| D | Runs that wait for each other hold the threads of everyone | a wait for a row ends after a second and undoes the run, a run whose time is up starts no other call, 2 of 8 background threads for one game |
| D | Steps of one game that take the threads of loops or rooms | the time a game holds the threads in a second is limited, waits included (`core::Allowance`): ten times the code time of its plan for loops, `room_budget_ms` for rooms; 2 of 4 threads of loops and 4 of 8 of rooms; a loop or room without a turn for a second goes before the busy ones of its game |
| D | Many published versions fill the memory | one cache for the code of plugins, loops and rooms that counts bytes |
| D | Many tiny jobs | 64 per plugin, 60 s minimum |
| D | A plugin that registers names without end | 256 rpcs, counted while the top of the code runs before it is published |
| E | Escape to the host | Luau VM, no `os.execute`/io in the API, `debug` removed |
| E | Foreign bytecode | only `compile` output is loaded |

---

## 7. Rooms, sync and worlds anti-cheat

### What rooms trust

- **Home vs room server**: rooms may run on a member other than the home. Members trust each other only through signatures (section 3). The home clamps beat numbers by time since the last beat times a limit, with ten seconds for late beats once for the life of a room; logs at most 1000 lines of 2000 characters; `home_beat` only updates rooms that are open and on that member; `home_batch` accepts only members with an open room of the game (or closed in the last 10 minutes), modules in `kModules`, reads in `kReadCalls`. A room server that sends no beat for 30 s is closed (`rooms/ARCHITECTURE.md`).
- **Tickets** are one use, 60 s, one for a player and a room; the place of a player counts again at hello (`room_full`). **A kicked player** is out with its objects at once and may join again after 3 s (`kKickedFor`), its old sockets are closed by then.
- **Template code** is compiled and dry-run in a `Draft` room before it goes live; Luau runs in the plugin sandbox with time budgets (`kEventBudget`, `kStartBudget`, `kMaxTickBudget`).
- **Limits**: 1000 players per room, 10000 remote rooms per server (5000 per home), 1024 messages and 8 MB waiting, of which one player has its share (1024 / players, 16 at least), 512 moves and inputs of a player before a step, 256 events per tick, 20 ms of events per step, `kMaxStrikes` = 5 crashes in a row end the room (a step that waited for the database is none), and so do 5 steps of its world above 200 ms, the state is 10,000 keys and 2 MB with 1 MB of removals remembered, the rooms of a game share 500, 2000 or 4000 ms of thread time a second on a server by the plan (`budget_ms`), a key of the state is UTF-8 of 200 bytes at most, matching gives up after 2 minutes, 5,000 players wait in a line and 10,000 in a game. A room on another server than its home: the waiting writes and calls of its game take 32 MB there, its copies 32 MB, the players it holds 128 MB, a call waits 10 s for the home and no thread waits with it.

### Sync and anti-cheat (`rooms/sync.cpp`, `worlds/room_world.cpp`, Jolt)

Two kinds of synced objects: **player objects** (owned and moved by a player) and **server objects** (from the world, moved by physics, or held by a player who touched them).

**Who decides about shape and speed**: the owner of the game, in the template of the room (`sync_objects`, the **Synced objects** card), one entry for each prefab. A client only names the prefab of its object; a shape, a speed, a step or a skin it sends counts for nothing. Once the card has an entry, a prefab without one is refused (`unknown_prefab`), so a made up name is no way around the rules. A template without entries checks the speed, 10 m/s. The log of the room names what is missing.

Every accepted state has an **epoch** and **seq**. `Sync::check` returns a `Report` or nothing:

1. **Time** (`check_speed`): each object has two accounts of seconds, what its client says went by and what the server saw go by, and a move takes from both. The jitter of the network (`kTimeAhead` 0.25 s) is given once and not with every move, so many small moves go no further than one long one; after a pause of the network at most `kTimeSaved` 2 s count.
2. **Speed**: the way must fit in that time at the max speed of the prefab, ten percent more, and 0.25 m that the next moves pay back; beyond that is `speed`, beyond 3x plus 1 m is `teleport`. Held server objects use `kHeldSpeed` 30 m/s.
3. **Wall**: a Jolt shape cast (`RoomWorld::cast`, `CastShape` box, sphere, capsule; for held objects `cast_object`) along the path; a hit before the end (fraction between 0 and 1) is `wall`.
4. **Inside**: a cast at the end point; depth over the skin is `inside`.
5. **Float** (held objects): the object may not stay higher than a ball thrown at the last touch would, unless something is under it.
6. Doors that did not move for `min(rtt, kWallRtt) + kSettled` count as walls; a door that just moved does not (the client view is a round trip behind).

**Making objects** (`Sync::spawn`): 16 at once and then 2 a second. Near another object of the player, or near where its last one went, the way there counts like a move: the new object has what is left of the time of the one it came from, and with a wall in every way it stands where it came from (`arrive`). A place whose own way wasn't checked yet is no start for another. Anywhere else is free for the first 8 and then once in 5 s. One that comes and goes between two steps is told to nobody.

On a broken rule the **epoch goes up**, the server sends a **correction** with the last good place (this is the rollback), and moves of the old epoch are ignored until the client confirms the new epoch. Each report adds to a **suspicion score** per player that decays with `kFadeSeconds` 30 s; a template may set `kick_suspicion` (0 to 1) so a player with more is kicked (they can rejoin). Reports are logged and stored for the owner's cheat report (`/api/game/rooms/cheats`), where e-mails are shown only to a person, not to a deploy key.

**Holding rules** (`give`, `take_back`, `reclaim`): a free server object is `give`n to the first player touching it within `kTouchMargin` 0.1 m; a holder is checked with the same rules as any player. The server `take_back`s it when: the holder did not touch for `kHoldSeconds` 1 s; nothing is under it for `kAirMost` 2 s (the holder rests `kHoldRest`); the object was pulled toward the holder's body more than `kPullMost` 1 m (a ball glued to the feet); or the holder left. Another toucher may get it only if the holder has not touched for `kTakeAfter` 0.25 s and the object is slower than `kTakeBelow` 2 m/s, by what it says or by how far it really went. The speed an object goes on with when it is let go is at most 33 m/s, whatever the client said. `give` and `take_back` both bump the epoch and reset seq, so the client must follow the authority message. `reclaim` is called when the room's Luau code moves a world object: any holder lets go at once ("the code wins").

Input caps: 8 objects per player, 256 per room, 8 moves per object per step, snapshot 1000 bytes, `kMaxData` 1024 bytes of data, `kMaxCoordinate` 100000, shape size at most 20, prefab name 128, 64 prefabs of a template.

### Worlds

Uploaded scene files (`AWLD`): the exporter is not trusted. Upload needs a ticket (HMAC, expiry, purpose) from a signed-in owner or a deploy key with `write`; the whole file is parsed and built again; every number must be finite and in range; limits 32 MB per file, 16384 bodies, 256 objects, and for what all bodies name together, also when they share data, 2,000,000 triangles, 6,000,000 vertices, 1,000,000 hull points and 16.8 million samples; 20 worlds and 512 MB per game, 4 uploads at once per server and one of a game, 120 of a game in an hour; 256 MB shape memory per version and for the open rooms of a game on a server, 4 GB or a quarter of the machine for every game together, 2 builds at once (`worlds/file.cpp`, `worlds/shapes.cpp`). A stored file is addressed by sha256 and re-checked by `shared`. The `storage_trash` row exists before `put_object` so a crash cannot leave a permanent orphan. A member serves a world piece only if it has a room of that world.

| STRIDE | Threat | Mitigation |
|---|---|---|
| S | Move another player's object | moves apply to owned or held objects; owner is the session player |
| T | Speed, teleport, fly, noclip | checks 1-5 above, correction and epoch |
| T | Speed hack with fake clock | a move needs the time its client claims and the time that really went by, over all moves of the object |
| T | A client that names its own shape or speed | both come from the template of the room, and it names every prefab players can make |
| T | Travel by taking an object away and making it again | the way there takes the time of a move and no wall may be in it, anywhere else is rare: `too_soon` and `too_many_spawns` |
| T | Glue a ball to the feet or throw it into a wall | pull limit, air limit, `inside` and `float` checks, hold time limits |
| R | Cheater denies | cheat reports with kind, meters, suspicion, kicked flag in the panel, kept whatever the code of the room logs |
| I | Hidden objects leak | `set_interest` radius sends only nearby objects; a player that never had one gets none, unless the code of the room lets it watch (`spectate`) |
| D | Many objects or moves | caps listed above; step cut at 0.25 s |
| D | A player that floods its room | its own share of the messages and of the moves; a join and a leave nobody heard cancel out |
| D | A game that fills the logs or the lines of matching | 1,000 waiting lines of a game, lines about cheats count for the 20 a second of a room; `line_full`; rooms of a match open on threads of their own, 2 of 16 for one game |
| D | Huge world upload, or a small file that names the same data thousands of times | size limits, totals counted before the data is read, the bytes reserved, parse/build before store, 4 uploads at once and one of a game, 120 an hour |
| D | Rooms that fill the memory with worlds | 256 MB of shapes per game and a total per server, versions no room holds go first (`worlds/shapes.cpp` `keep`) |
| E | Room Luau writes world objects while a player holds it | `reclaim` makes the code win |
| E | `Sync::suspicion` unused | the kick rule uses `Report.suspicion` |

Anti-cheat covers synced objects. Game logic in plugins and room templates is the owner's code. Wall and inside checks use a world file; a room without a world gets the time and speed checks.

---

## 8. Storage, Kura and cache

### Storage (`storage/`, files in Kura, rows in PostgreSQL)

- A file exists only if its `storage_files` row exists; a Kura key without a row is garbage swept later (`storage_trash`: an upload that never ended after 3 days, a deleted file after 2 days so a backup of the database still finds it, both sooner when the disk is short of space, the biggest first; compaction about every 10 minutes). The sweep asks the database first and never takes bytes a row still names. Once a day the store is compared with the database.
- Identity: game key plus token for players; `auth::request_user` plus `games::find_game` for the panel; a node checks the main's ticket; wrong home gives 421.
- Authorization: private files of another player look like missing files (`readable`); `not_your_file` for update/delete; only own files can be replaced by clients; private files are filtered in SQL before paging so cursors leak nothing.
- Input: `is_uuid` before any `::uuid` cast; `valid_name`, `clean_folder`, `valid_content_type`; header safety (no control characters or quotes; CR and LF refused in the tunnel).
- Response safety: `shown_inline` allows only types that cannot run script; `Content-Security-Policy: sandbox`; `nosniff`; `no-referrer`. Object names in Kura are never sent to clients.
- Signed links: HMAC-SHA256 of `id.expires.etag.access`, constant-time compare, at most 7 days. A link proves which file, not the game: stopped game, overage limit, address and rate rules still apply to links.
- Space: disk reservation (507 `disk_full`), account space (`usage::saves_fit`, 403 `storage_full`), file counts.

### Cache (`cache/`)

- Hybrid cache; keys `data::valid_key`, values `data::storable`, 12 KB values, TTL at most 30 days, `by` must be finite. Identity comes from the game key plus the token; shared (game-wide) keys can be read by clients but written only by server code (403 `read_only_key`).
- Key ids join game, player and name with a zero character, which cannot appear in them. Each key counts with what it really takes in memory: `kEntryOverhead` 440 bytes besides its name and value, a key on disk `kIndexOverhead` 580 besides its name. The memory guarantee keeps one account from evicting another that is inside its part, and when the plans give more than the server has every part is smaller by as much; a player has 1000 keys (`kMaxPlayerKeys`); cloud saves come before the cache on disk.
- The disk tier is in Kura bucket `cache` and `open` deletes every object at start.

| STRIDE | Threat | Mitigation |
|---|---|---|
| S | Use another player's file or key | token plus ownership checks; cache keys include player |
| T | Overwrite files | `not_your_file`; replace only of own file |
| I | Private file via cursor or id guess | `shared_only` in SQL; 404 instead of 403; ids are UUIDs |
| I | Script in a download | CSP sandbox, nosniff, inline types allow-list |
| D | Disk fill | reservations, plan limits, per-file size limits, an upload counts the bytes it brings, trash sweep; of the deleted files of one game 2 GB wait at most, and 10,000 of them, and 50,000 of an account, and none when the disk is short of space; the bytes of a refused upload go at once |
| D | Many tiny or empty files and folders | 10,000 files in all games of an account on a server together, deleted games that aren't gone yet included, or one for every 16 KB of the plan, and 10,000 empty folders of a game (`storage/storage.cpp`) |
| D | Cache eviction attack | memory guarantee per account, shared in proportion when there is less than the plans give; lending rules; keys count with all they take; 1000 keys of a player |
| D | Kura lock contention | no lock held while Kura works |
| E | Escape the Kura key space | keys are `<gameId>/<fileId>/<random>`; names never come from clients |

Kura itself is a separate repo (`../Kura`); this file does not cover its internals.

---

## 9. Billing and Paddle

Pieces: checkout, subscription state, top-ups, spend limits and stops, webhooks, admin switch (`backend/src/billing/billing.cpp`).

- **Webhooks** (`POST /api/billing/paddle`): `signed_by_paddle` checks HMAC-SHA256 over `ts:rawbody`, constant-time compare, 300 s window both ways. Events of the other environment answer `{ignored}`. After 5 refusals in a row billing asks Paddle and may alert the admin. A known subscription that is moved to a price no plan has keeps its plan and the admin gets an alert. A new subscription gives a plan only when its customer was made here, its custom data carries the proof of the checkout (an HMAC over the account and the customer, compared in constant time) and its price is on sale; any other is left and the admin gets an alert. JSON fields are read with `text` and `amount_of`, which never throw on odd shapes.
- **Browser input**: sign-in, payments on, JSON, ranges (`kMinTopup`, `kMaxTopup`, `kMaxLimitCents`, stop floors), terms accepted, game ownership; 10 top-up attempts (`kTopupsPerHour`), 20 checkouts and 20 customer pages (`kCallsPerHour`) and 3 tries again of a refused charge (`kRetriesPerHour`) per hour per account, counted before Paddle is asked.
- **Payment links** (`/pay`, `GET /api/billing/link`, `billing/payment_link.cpp`): the mails of Paddle lead there and nobody signs in. The page says whose account the payment is for before a card is typed, by the customer the server made and never by the data that travels with a transaction. It can't stand in a frame. No page of the panel lets Paddle.js open the transaction an address names (`lib/paddle.ts`), so a link with the payment of somebody else puts nothing over the checkout of an account.
- **Secrets**: the Paddle API key and webhook secret are never logged; every admin hears of a change of payments, plans and prices after it. Card data never reaches Ansekai.
- **Admin**: payments, plans, prices, revenue and the payments switch are admin routes (404 for anyone else). Making, pricing, selling and deleting a plan and moving payments are critical (part 4). The body names the state the admin decided on (`revision`), it is compared again with every plan and price held (`billing/plan_routes.cpp`): a confirmed change never lands on something nobody looked at, and of two at once one is done. A price code belongs for good to the plan and interval it was first saved for, so nobody who pays is moved to another plan by a code. A code is only letters, digits and underscores before it becomes a part of an address at Paddle.
- **Spend control**: plan limits, overage and stops (`usage::over_limit`) stop costly work while sign-in and saves continue (`players/routes.cpp` gate). Use above the plan needs an active subscription. It stops after two refusals of a charge until Paddle says it is paid, after a chargeback until the bank gives the payment back, and on the last day of a subscription, when the last charge is made. What was used under a higher limit stays owed after the limit goes down (`overage_floors`). Use only has a price while payments run (`billing/counted.cpp`), however late a server tells it, and a card never pays a month of Solo. What a server told until its first whole round reached the main has none either. Every server stands under its own name in the bill, and a release before that reads a row beside it, so neither another name nor going back charges a month twice.

| STRIDE | Threat | Mitigation |
|---|---|---|
| S | Forged webhook | HMAC, time window, environment check |
| T | Replay of old webhook | 300 s window |
| R | Dispute of a charge | Paddle is the merchant of record; spend rows kept |
| I | Card or token leakage | no card data, no secret logging |
| D | Webhook flood | the signature check is cheap and runs first |
| T | Paying twice after the main came back out of a copy | nothing is charged before every event, charge and transaction since the copy is written down; each charge carries its number and month (`custom_data`), and one the machine before still sent is written down as paid when Paddle tells it |
| S | Subscription with a made up customer or account | proof of the checkout, customer made here, price on sale; no plan otherwise |
| R | Use above the plan that isn't paid | stops after two refusals or a chargeback, floors for lowered limits, one trial per account |
| D | One account uses up the calls to Paddle | limits per account and hour, before Paddle is asked |
| S | A link that makes somebody pay for the account of another one | the page names the account with the first letter of its email, or says that it belongs to none; the customer of the payment can't be changed there |
| D | Strangers open payment links all the time | few per address and for all together, an answer is kept for 30 s, and they have 2 places of their own, never one of those who buy |
| I | Trying ids of transactions | 26 random letters, few tries, and an answer without a name or an amount |
| S | A checkout opened by hand with a price that isn't sold any more | a new subscription begins only on a price that is sold, or a day after it was replaced or its plan was stopped (`prices::still_sold`) |
| D | Taking the last price away to stop cancels and renewals | they go on while the keys are there and any price was ever sold (`prices::runs`) |
| D | Paddle hangs | the public prices are read by one thread of their own, no request waits for them; 3 requests at once wait for a purchase, a cancel or a code of the admin, the next gets 503 `paddle_busy` |
| E | Free plan escalation | admin gifts and plan changes are admin routes; `POST /api/plan` is an owner route and takes only solo or a plan that is sold, never a dearer one. Only solo costs nothing, the table and the server both check it |
| T | A wrong price code sells a plan for another amount | Paddle is asked before a code is kept: active, in dollars, renewing like its place, and in production the month costs what the plan says (`price_differs`); the mail of the change has the code, the name in Paddle and the amount |
| T | The limits or the price of a plan people have change under them | refused once anybody had the plan (`plan_used`); another number needs another plan |
| D | A plan goes while somebody has it or pays for it | only a stopped plan can be deleted, when no account, subscription, gift or request has it, and a day after its last sale; whoever gives a plan holds its row, so a delete waits (`auth/plan_store.cpp`) |
| E | Payments switched on by mistake | a critical action, its mail says what it does, and every admin hears of it |

---

## 10. OAuth and MCP

A general OAuth 2.1 server (`backend/src/oauth`) and a remote MCP endpoint `/mcp` (`backend/src/mcp`) as its first client.

- **Approval**: only a signed-in cookie user can approve (`panel_user` refuses any `Authorization` header, so a token can never approve). The consent page is `/connect`.
- **Authorization code**: PKCE S256 only (challenge 43 chars, verifier 43-128), exact redirect match, `good_redirect` rules (https, loopback, app scheme; only letters an address may have; no `@` in host; no `javascript` and similar) at registration, when a sign in starts and each time the waiting request is loaded, resource must be `public_url` or `public_url/mcp`, scopes known and a subset of the offered ones, games owned and not deleted. Codes are single use; reuse kills the token family.
- **Tokens**: access 1 hour (`kAccessSeconds`), refresh 30 days (`kRefreshDays`); stored as SHA-256; never admin (`is_admin = false`); banned users refused; nodes refuse tokens; `end_all` when the password or the e-mail changes, waiting codes included. A refresh token names its family, so an old one that comes back ends its line however old it is. Unused dynamic clients are removed after 30 days.
- **Route allow-list**: `kRoutes` (70 routes) maps a route to a scope (`games:read/write`, `code:read/write/publish/delete`, `data:read/write`, 12 scopes in `kScopes`). Deleting a game, game secrets, the account and everything of the admin are not in it. A limited-games grant cannot call `/api/games`.
- **MCP** (`mcp/mcp.cpp`): checks the token before parsing; scope before listing or calling a tool (a tool without scope looks unknown); `call_api` accepts only GET or POST on `/api/games`, `/api/game` or `/api/game/*`; direct database tools filter with `reaches_game` / `owns`; forwards only the `Authorization` header, never cookies.
- **Docs over MCP** (`/mcp/docs`): the same protocol for everybody, without a token. It has a list of tools of its own with only `search_docs` and `read_doc`; both read the published pages from an index in memory (`site/docs_search.cpp`), call no route and get an empty `Access`. A draft is never in the index. The gate of the site closes it where it closes `GET /api/docs`: a private site, a node, a server that isn't set up. It doesn't tell the version of the server.
- CORS `*` on token, register, revoke and metadata answers (no cookies there), on `/mcp` and on `/mcp/docs`.

| STRIDE | Threat | Mitigation |
|---|---|---|
| S | Malicious client pretends to be another app | consent screen shows the client; exact redirect match; PKCE |
| T | A redirect address that isn't one | addresses are stored and read whole, as JSON; checked again at every step (`good_redirect`); the panel leaves only for a scheme that takes the browser out of the page (`leavesThePage`), its pages carry `base-uri 'self'` and `object-src 'none'` |
| S | Stolen refresh token | reuse of a code or a refresh token kills the family; revoke endpoints; `end_all` on password and e-mail change |
| T | Prompt injection through MCP data (logs, docs, game content) makes an assistant change a live game | scope limits what a token can do; `kInstructions` tells the assistant to ask the user |
| I | Token reaches other games | games checked on every call; limited grants |
| D | Many MCP calls | normal site limit; `/mcp/docs` has 60 calls a minute from one address on top of it, counted before the message is read |
| D | A question that takes long | at most 500 bytes and 32 words of it, an index in memory, one thread makes a new one while the others wait |
| E | A caller of `/mcp/docs` reaches a tool of an account | another list of tools, not a filter over the one of `/mcp`; unknown names answer `-32602` whatever token comes along |
| E | Token becomes admin | `is_admin = false`; admin routes need the hidden path header which tokens do not carry |

---

## 11. Deploy, release signing and the root key

From `deploy/ARCHITECTURE.md` and the scripts.

### Chain of trust

`root.pub` (put on the server once by the owner) -> signed key list `release-keys.json(.sig)`, which leads to one numbered file with its signature beside it, (signature, sequence not lower than seen) -> release key in the list (not revoked) -> manifest signature -> package sha256, `arch` equals `uname -m`, `glibc` not newer. Keys are Ed25519; the root key is made by `release-keys.sh init` with an AES-256 encrypted private key, and the script says it must stay on the owner's computer and never on a server. Sequences never go down; a rollback to another server is a new manifest with a higher sequence for the old package (`release.sh announce`).

### Install and update

- `install.sh` (also `push.sh`, `ship.sh`) is run as root by the owner; each step is repeatable. First checks: root, ports, OS, kernel 6.0+, OpenSSL 3.5+.
- Nodes pull: `find_release` asks the main, then up to 8 members, and keeps the highest sequence. The name of a member must be an address (`url_of`), an answer counts only when its signatures hold (`holds`), **before any field of it is used**, and a package only with the hash of the manifest, else the next member is asked. Then it verifies, drains rooms, installs, checks health and rolls back on failure. A node that starts by itself gets only a release whose canary ran it long enough (`want=approved`, `network/releases.cpp`), and takes it after the start the same way, with its units and scripts. An `ansekai-release` that doesn't say what it wants gets one only in the minutes after the rollout asked a node. The server never installs anything itself: it writes `take.json`; a path unit runs `ansekai-release take` as root.
- Root code treats what the server writes as input, its folders and its database: `put` and `server_file` (`O_NOFOLLOW`, `O_NONBLOCK`, plain files only), `.part` files with rename, queries as the role of the server with a limit of time and size, URLs after `--`. `deploy/test/run.sh` attacks this with links, FIFOs and names of members.
- The locks of root are in a folder only root opens, and a program that runs as another user gets none of them open: no service can hold an install, a backup or a way back away. The wait for the rooms ends two minutes after its deadline whatever the server does, and a folder of the server that can't be written is gone on without.
- Root reads what belongs to the pages with the rights of their user, a link there leads to no file of root.
- Every file of root is written new, synced and renamed over its name, so a cut leaves the old one or the new one.
- What root runs is root's: packages are packed and unpacked with owner 0, `ship.sh` copies into a private `mktemp` folder, a build on a server starts without the `.next` of the pages.
- Downloads are checked against hashes and key fingerprints kept in the repository.
- Names and numbers: `release_name` regex, no `..`; `count` accepts only whole numbers from 0 up to 2^53; `seen` accepts 1 to 18 digits; JSON shape of a member's answer is checked before anything is written.
- Secrets never go in command-line arguments; network key to members goes through a header file by process substitution.
- Services: `ansekai-backend` runs as `ansekai` with `ProtectSystem=strict`, writes only `/var/lib/ansekai`; the panel runs as `ansekai-web`, the docs as `ansekai-docs`, both with `InaccessiblePaths` for `/etc/ansekai` and `/var/lib/*`; the docs have no secret of the frontend, Caddy adds it to `GET /api/docs` and `/api/docs/page` on `127.0.0.1:3002`; Caddy admin API on a unix socket; nft guard per-address limits, for IPv6 per /64 with a higher one per /48, and SYN cookies (`deploy/guard/`); ufw with SSH first; with Cloudflare, 443 only from its ranges; `firewall.sh` accepts only IPs from the member list (more than 256 lines is ignored).
- `hold-release` flag stops updates on a server by hand.
- A release counts as installed only after its health check: until then it is on trial, the main gives it to nobody, and a stop at any step ends in the release before or in the check at the next start, which also finishes the units and scripts. A lost terminal stops nothing. What a server says it runs comes from the folder of its program.
- The migrations of a release run as the user of the server before the switch, the password of the database stays in the environment.
- The Cloudflare Worker (`deploy/watch/worker.js`) is an out-of-band uptime alert.
- `deploy/test/run.sh` runs 53 steps in two Debian 13 containers, and at its end `way-back.sh` brings a node and a main back and moves a living node, including locked copies that are forged, cut or old and a server that floods them, forged package, lying member, lying `status.json`, old-state tricks, the symlink swapper, locks and folders of other users, cuts of an install and updates from 1.18.0.

| STRIDE | Threat | Mitigation |
|---|---|---|
| S | Fake release from a member | chain above; signature checked before use; test "lying member" |
| T | Package changed in transit | manifest signature, sha256, arch/glibc check |
| T | Server user swaps files for root | `O_NOFOLLOW`, `O_NONBLOCK`, plain files only, `.part` plus rename, limits of time and size, strict names |
| R | Who shipped a release | signed manifests, sequences |
| I | Root key leak | key off server, passphrase |
| D | Bad release takes the fleet down | first the main itself, then a canary, then waves; health check of ten steady seconds everywhere, also after a start; a node is done only when it says it passed; the waves wait while no node that took it runs it; `rollback`; downgrade only through a new higher sequence; `ship.sh` stops later waves on a failure |
| D | Drain never ends | deadline + 2 min whatever the server does, or no status after 30 s, a stale status, or a server that keeps dying: install goes on |
| D | A service holds a lock of root | locks in a folder of root alone, closed for programs of other users |
| E | Compromised release key | key list can revoke (`--revoke`) |
| E | Compromised main signs a bad release | the main holds the release key, not the root key |

Backups: `deploy/scripts/backup.sh` makes nightly dumps in `/var/backups/ansekai`, a folder only root reads (700), kept 14 days, the newest three always. One that fails, a result that can't be read, or none for two nights, is an alert. They are restored as the role `ansekai`.

### Locked copies on other servers

With the backup keys of the owner in `/etc/ansekai/backup.pub`, `backup.sh` locks the dump, `secret.key`, the settings and the certificates into one file each night and signs what is said of it. The files of players lie beside it in locked packs. Two other servers fetch it with `ansekai-copies`, the owner sets it up and opens copies with `deploy/restore.sh`. Without that file nothing leaves a server. Not trusted here: the server that keeps a copy, the server a copy comes from, and the line between them.

- **Who can open one**: only the owner. The keys are made on the owner's computer and are never on a server, nor open on a disk. The lock is X25519 with ML-KEM-768, weaker keys are refused, so a copy taken today isn't opened by a quantum computer later. The release key is in no copy.
- **Who can take one**: whoever has the network key (`network/copies.cpp`), 30 files an hour and 600 packs a day for one address, 2000 packs a day for all together. It learns sizes, times and what machine it was.
- **Files of players**: each is locked under an AES-256 key of its own, which stands only in the index, and the index is in the locked copy. Many lie in one pack of 32 MB, the last pack is filled up to a whole megabyte: who keeps packs sees neither names nor how many files there are nor how big one is. The hash of the list of packs is part of what is signed, and a pack is named after its hash. A deleted file has no key in any later copy, and no copy is older than four weeks. One account brings in no more than it has and a tenth of the room in that time (`may_write`), so deleting and writing anew each day pushes nobody else out.
- **Who reads the store for that**: only root of the server itself. The routes (`storage/objects.cpp`) answer this machine without TLS and only with a token of 256 bits, which is new for each run and gone after it. They stand outside of `/api`, so Caddy leads nobody there.
- **Who can put one there**: a taker believes the sign keys root got from the owner. The signature comes first, then the name, a number that only goes up and isn't ahead of the clock, the size, the keys it is locked for and the hash of the file.
- **Who can take one away**: nobody from outside, there is no such route. Copies leave by their age, counted with numbers nobody can set back. Above the limit new copies share two places and the old ones stay, so a server that was broken into can fill those two with rubbish and no more. The disk keeps 3 GB or a tenth of it free, whichever is more. A list of packs is no longer than there is room for what it names, so the lists of all copies fit into memory.
- **The server program** (user `ansekai`) reads the copies of its own server and nothing else: not the ones of others, not the sign key, not the addresses that ring. The unit of the taker runs without capabilities and writes two folders.
- **Silence is the alarm**: the taker calls an address outside when a new copy came, so neither a server that is gone nor one that lies can keep the owner from hearing. Nothing about the servers goes with the call.
- **The owner's computer** takes nothing from a server on its word: labels are checked with the keys it knows, only known files come out of a copy, the dump runs as a user without rights and without a network, SSH goes without an agent, and a server with a new sign key is believed only after its name was typed. The key of before then proves only copies from before that, and a copy from the future isn't used. Each call has a time and a size, and the addresses that are asked come from the owner's own list, so one server that was broken into keeps the owner from no copy of another one. Nothing a server answers or writes into its errors reaches the terminal but plain letters. The index of files in a copy is read in lines with a size for each.
- **The owner's computer is gone**: the second key, on a stick in another place, has the list of servers with their sign keys beside it. Neither is secret, and without the password the key opens nothing.

### A server on another machine

`deploy/restore.sh` brings a server back out of a copy (`main`, `node`) and moves one that lives (`move`). Not trusted here: the server the copy is from, because somebody may have been root there, the servers that keep it, what they say about each other, and the line. The new machine is trusted as far as the owner trusts its provider.

- **Never two of one server.** They would take the saves of players from each other. A move closes the old machine before anything of the server starts elsewhere: a folder of root keeps every unit, every install and the program itself from starting there, also after a restart. For a server that is gone every other server is asked whether it hears the old one, and the owner has to say that it is off. That is looked at again right before the new one starts, a run that was cut may go on days later. What waits for the rooms of a server that moves is stopped before anything else when the move is taken back. Should it start all the same: a server asks its own name once a minute and at its start who is there (`network/life.cpp`), and a later life of it, signed with the key both have, makes it stop. `ansekai-release` takes that for what it is and goes back to no older release, which would not ask. Nobody without that key can stop a server this way, not even with a name server that lies. A main that comes back has new keys, so its answer carries [its paper](#which-machine-is-the-main) instead, which only the root key signs: the old one stops also when no other server is left to tell it.
- **One lying server** can't keep the owner from bringing a server back: a single one that says it hears the old one is named and can be left out, more of them with `--throw-out`. A number it says counts only inside of bounds, and the tool names it: the number of a main with a paper the root key signed, a release at most 5000 above the one that is proven, a moment not after now. Each of them without an end would keep the main from ever starting. Who was taken out of the network is asked back when it is a server the owner knows.
- **Only the owner makes a main**: it needs the root key. A copy, however it was opened, has no key that makes another machine the main or signs a release.
- **What comes out of the copy** runs nowhere. The settings are read as text on the owner's computer, only known names with possible values are written into new files, and the ones that lead somewhere are shown. A name that leads to another server of the owner is left out, and a move shows what changed between the first copy and the last one. The index of files gives no more bytes than its packs have. The password of the database and the secret of the frontend are new. Of the certificates only the plain files for the names of this server are taken. The dump goes in as the role `ansekai`, the index and the files are data. `root.pub` and the backup keys come from the owner's computer.
- **Which release runs**: the newest one a living server has, proven by the root key, for this kind of processor, and not older than what the server ran. In a move it is the one of the old machine, but which release keys were stopped comes from every server: whoever is in the old one wouldn't say it. The number of it is written down before it is installed, so an older one is refused from the first moment.
- **After a break in** `--sign-out` ends every session of an account, and neither the certificate nor the key that signs copies goes along. A node gives up its keys of the network too: whoever has them is that node for all others. It waits for a code, and the press that makes one lets the main forget the old keys and makes new shared ones, before the node is back (`again` in `POST /api/admin/network/invite`, with the confirmation of the admin). Its games stay its own, and whether it takes new ones stays as the admin set it. What the thief read out of the database stays known: `secret.key` has to stay, and passwords in the settings have to be changed where they are from. Players stay signed in, their tokens stand in the database only as hashes and a guest has nothing else.
- **What stays behind**: the open copy is in the memory of the owner's computer and in one folder of the new machine, and goes from both before the server starts. The old machine keeps everything until `move --done` deletes it there, or the owner deletes the machine with its snapshots.

| STRIDE | Threat | Mitigation |
|---|---|---|
| S | An old machine, or a thief with an old copy, plays the server | the later life or the number of the main wins, and the name leads to the new machine |
| S | A server gives an old or false release to the new machine | root key, the highest number of all servers, not older than the copy |
| T | Commands in `install.conf`, names like `LD_PRELOAD` in `ansekai.env`, links in the folder of Caddy | read as text, known names only, plain files only |
| T | A step meets the wrong machine or another run | each run has a number of its own, the folder on the machine names it |
| R | Who took a server off its machine | `/etc/ansekai/moved` says when and where to |
| I | The secrets of a server stay on a machine it left | `move --done`, and it says to delete the machine and its snapshots |
| D | A cut in the middle leaves no server running | what can't be finished on the old machine is undone there, and it doesn't stop for good while nobody looks on; everything else goes on with the same command |
| D | A server answers with numbers, names or an index that nothing can follow | bounds for each, its name is told, the rest goes on without it |
| E | The copy gets rights on the new machine | the dump as the role of the server, the first start as its user |

| STRIDE | Threat to a copy | Mitigation |
|---|---|---|
| S | A copy in the name of another server | a sign key for each server, given by the owner; the name is in the signed text |
| T | A copy is cut, changed or replaced by an old one | hash and size in the signed text, a number that only goes up, a name on the disk only after the last byte |
| T | A server that was broken into pushes the good copies out | copies leave by age alone, the limit stops and never deletes |
| R | A server signs different copies for different ones | `restore.sh list` compares them |
| I | A server that keeps copies is broken into | they are locked, the key isn't there; packs of one size tell nothing about the files |
| I | A program on the server reads the files of all games over the routes of root | a token only root and the server can read, only while the backup runs, never over TLS or Caddy |
| I | The network key goes to another address | HTTPS with a checked certificate, no redirect is followed |
| D | A server sends rubbish, drips its bytes or has no end | a limit for each server and copy, a time for each, room is checked before, one server keeps no other one waiting |
| D | A member downloads copies around the clock | limits for one address and for all, in the hour and at once |
| E | What is in a copy runs on the owner's computer | known files only, restored as a user without rights, in a container without a network where there is one |

## 12. Mails of games

A developer connects own mail accounts to a game or takes an address below a domain of the site, and codes for players and mails of server code go out from there (`backend/src/game_mail/ARCHITECTURE.md`). Everything but the talk with Amazon is on the home of the game. Not trusted here: the mail server of a developer and its name, what a developer typed, server code, the names and addresses of players, and whoever has a mail or its link.

### The login of a mail account

- The password is locked with AES-256-GCM under the key file of the server, in one text with the id of the account, the host, the port and the user name (`locked_text` in `game_mail/accounts.cpp`). It opens only for exactly these (`login_of`), so a changed row takes it nowhere else. Without a key file no account is saved.
- No route gives it back. Another host, port or user name asks for it again, so a session alone can't point an account at another server.
- Only the owner in person reaches the page: no deploy key, no token of a program, and on a node only a ticket of the main that says so (`caller_of` in `game_mail/routes.cpp`).
- The owner gets a mail of the site for each kind of change of the accounts, also for a game on another server (`tell_owner`).
- A deleted game loses the passwords at once (`forget_logins`).

### The way to a mail server

- The address of every socket is looked at when it opens (`open_socket` in `game_mail/smtp.cpp`, `may_connect` in `game_mail/guard.cpp`): only IPv4 of the public internet, only one address for one mail, no proxy. What a name leads to before or after counts for nothing.
- TLS 1.2 or newer with a certificate of that name before the login. What was said before the TLS is forgotten. Only PLAIN and LOGIN inside of it, and a server that asks for no login gets no text.
- A talk has 30 seconds, the answer to a text 120, all answers to one mail 64 KiB, and a clock of its own ends the socket after that (`Watch`). Threads that talk never hold the database, and slow servers have 16 threads apart from the 48 of the others.
- A customer has five refused logins in an hour. Of an answer only three digits are kept and shown.
- `ANSEKAI_MAIL_TEST` leads one name below `.test` to one address of loopback, any other setting ends the start of the server.

### What goes into a mail

- Every address, line and name passes one strict form when it is saved and again when the mail is written (`game_mail/forms.cpp`, `write_letter`): one address, no line break, no control characters, no marks that turn a text around, no address in the name of a sender. Every body is base64.
- A developer puts known parts together and never writes HTML. The server checks every field (`game_mail/template.cpp`) and writes the HTML (`game_mail/page.cpp`). Every text goes through `html_text` in each of its languages, and a field that isn't known refuses the template. What a part looks like is a color of six digits, a number with limits or one of a few fixed words like the name of a font, nothing else reaches a style. A button leads to `https` and a host of the developer, a parameter can only stand behind the host. A value a player typed gets marks that keep it from turning into a link.
- A picture from an address lies at `https` on a host the developer named in the design. A value of server code can be the whole address only as a parameter of the kind `picture`, and only on the host of its sample (`picture_from` in `game_mail/template.cpp`). The mail app loads such a picture, this server never does.
- A QR code holds a link to a host of the developer, or a code of letters, digits, spaces, `-` and `_`. It is looked at once more with the values in it (`filled_qr` in `game_mail/filling.cpp`), because the camera of a phone opens whatever looks like an address. A value a player typed never gets in, and what the code holds stands in the alt of its picture and in the text version of the mail.
- Pictures that travel in the mail are PNG that were taken apart and hold only what is needed to see them. When the server cuts one or draws a logo it looks at the sides first, 1200 points at most, and unpacks to exactly the bytes they ask for or not at all (`read_png` in `game_mail/pixels.cpp`). The panel shows them to the owner alone, as `image/png` with `nosniff` and a policy that runs nothing.
- An address below the name of a server of the network is no sender (`of_the_site`).
- Mails with codes have the words of the server, in English or Turkish, a game designs how they look. A design takes no text of the developer, no parameter, no QR code and no picture from an address. Each word stands in it exactly once and has enough contrast to the color behind it, and pictures and spaces can't push the words far apart (`read_code_design` in `game_mail/template.cpp`, `pictures_of` in `game_mail/templates.cpp`).

### Codes of players

- A client gets a ticket, the code comes to the mailbox, and only both together do something (`players/codes.cpp`). The database has the SHA-256 of the ticket and no code: the eight letters (40 bits) are made from it with a key from the key file, when the mail is written and when they are checked.
- Five tries for a ticket, each taken before anything is compared, in constant time. An address nobody has gets a ticket too, and the question answers the same for it.
- Three mails of one kind in ten minutes and ten a day for a player. To an address nobody proved all mails of the game count together. Above that one an hour is left for a new password, and a ticket without a mail opens with the code of a mail that is in the inbox, so nobody closes the way of a player by asking. One address asks 100 times an hour in a game, a line of IPv6 300 times.
- A new password closes every session and every waiting code (`close_access`). A session opens only while the account still has the number that was read with the password (`access_epoch`), so a sign in on its way opens nothing.
- Another address needs the password, and the code of the old mailbox when that one was proven. A Google account takes a proven address only when Google runs that mailbox.

### Mails of server code and the choices of players

- `ansekai.mail.send` names a player and never an address, and neither the code nor the logs hear one. The mail goes only to an address the player proved, and never to a player who said no. A run that fails or is a test sends nothing.
- Below every such mail stand two links: no more of this kind, no more from this address. A link has a random key of 256 bits, locked with a key of the server (`link_with` in `game_mail/choices.cpp`): a made up one ends before the database is asked, and a copy of the table opens nothing.
- Opening a link changes nothing, only its button does. The page has no address of the player, runs no script and loads nothing. It speaks of the mailbox the mail went to: an old mailbox changes nothing for the new one.

### Addresses of ours

All games share one domain here, so one of them must not be able to spoil it for the others or to look like somebody else.

- Only the main talks to Amazon (`game_mail/post.cpp`). Another server hands a mail over with the ticket of a member, and only for a game that lives there. Address, owner, plan, limits and testers come from the database of the main, what the other server says about them counts for nothing.
- A name has 3 to 32 letters, digits and single hyphens. Names of the site, of roles like support and of known brands are closed, also with digits in place of letters (`closed_name` in `game_mail/ready.cpp`). A sender name that says only a role or names the site or a brand is refused. A name that sent once stays with its game, and rests for 90 days when the game is gone.
- Mails of code go only to players who proved the address with a mail of ours or with Google (`players.email_sure_at`). A proof over the mail account of a developer counts for that developer alone, because the server of that account can read its codes. A code to any other address carries no picture, no sender name and no words of the developer in its subject, and leaves apart from all others.
- Tests go only to the owner and to people who said yes on a page of the server. The invitation comes from the mail server of the site in its own words, and whoever says never again hears from nobody again.
- Answers go only to the owner or to a tester. Only three headers can be added to a mail, each in one form.
- An account has a number for each day. Mails of code get three quarters of it, codes to addresses nobody proved stop at 90 percent, so strangers never use up what players with a proven address need. The same steps hold for everything the site may send in a day.
- Each mail is written down before it leaves, once for a game and a token. Nobody hears "sent" twice for one, and a mail of code whose answer got lost never goes again.
- What came back is known by the mail it belongs to, over a queue only Amazon writes to. A mailbox that isn't there rests, and one that called a mail spam gets no more mails of code. A developer whose mails do harm is held back alone. For the brake of everybody each mailbox counts once, tests don't count, and no developer counts for more than what holds back that one alone. A mailbox behind an address with a plus is never closed for what became of that address.
- The page of the admin opens the switch only after a bounce and a complaint found their way back with the same settings, and looks again every day. Without news from the queue mails of code wait.
- The database of the main keeps no address of a player for this, only a key made from it with a key of the server.

| STRIDE | Threat | Mitigation |
|---|---|---|
| S | A stolen session of an owner sends the codes of players elsewhere | another server needs the password again or a new login, an account sends nothing before a test, the owner gets a mail |
| S | A mail in the name of the site or of somebody else | sender only from connected accounts, no names of the network, no address in the name of a sender |
| S | An address of ours that looks like support or a brand | closed names, checks of the sender name, a name can be taken away for good |
| S | The design of a game makes a mail with a code say something else | the words are of the server, all of them stand there and can be read, no text of the developer |
| S | A code is guessed | 40 bits, five tries for a ticket, limits per player, address and line |
| T | A line break or HTML in a value | strict forms twice, base64, `html_text` |
| T | A value leads a button elsewhere | only parameters of the kind link, behind the host, as `%XX`, no `..` |
| T | A value leads a QR code or a picture elsewhere | a code holds letters and digits or a link to the host of the design, an address of a picture has the host of its sample, both checked with the values in them |
| R | An owner denies a change | the mail of the site about it |
| I | The logins of a copy of the database | locked under a key file that isn't in it |
| I | Which addresses have a player | the same answer, the same ticket and the same limits for all |
| I | Server code or logs learn addresses | they get a word and never an address, a done mail forgets its values and its ticket |
| D | A mail server that says nothing or never stops | time and size limits, a clock that ends the socket, lanes |
| D | A small picture that unpacks to a huge one | 1200 points on each side, exactly the bytes these ask for, a fuzzer on the reader |
| D | One game keeps the sender busy with its pictures | three sizes and three QR codes for a mail, what comes out of them counts when a template is saved, drawing in the threads that send and never in the one that works for all games |
| D | One customer fills the queue | 2 accounts of a game and 6 of a customer at once, 1000 or 10000 waiting mails, a pace of each minute, whoever waited longest is next |
| D | A mailbox is flooded | ten mails with codes a day to an address nobody proved, ten mails of code a day to a player |
| D | Strangers use up the day of an account | codes to addresses nobody proved stop at 90 percent, mails of code at 80 |
| D | One developer spoils the shared domain for all | tests only to people who agreed, mails of code only to proven addresses, a day for each account, bounces and complaints hold back whoever causes them |
| D | Amazon is slow or away | calls end after a fixed time, few at once, a pause for all after several failures, codes have places of their own |
| E | A name that leads into the network of the hoster | the address of every socket is checked when it opens |

---

This document was written from the state of the code on 2026-12-22, sections 4, 9 and 12 on 2026-12-28. Update it when a trust boundary, a route or a limit changes.

## Reporting

Report a security problem privately, see [SECURITY.md](SECURITY.md).
