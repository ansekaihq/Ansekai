-- Which servers take new games, where a member is, the page where a payment link of Paddle opens, and the locked copies on other servers
UPDATE docs SET body = replace(body, $old$| Network | The members of the network, their health, the key of the network and what accounts use on each server, see [Running on many servers](cluster) |
$old$,
$new$| Network | The members of the network, their health, which of them take new games, the key of the network and what accounts use on each server, see [Running on many servers](cluster) |
$new$), updated_at = now() WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$| Network | Adding a server and taking one out, ending an update early,$old$,
$new$| Network | Adding a server and taking one out, whether it takes new games, ending an update early,$new$), updated_at = now() WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$A game made without a region opens in the region of the main.
$old$,
$new$A game made without a region opens in the region of the main.

**Which servers take new games** is up to the admin: the setup of a server asks for it, and the Network page has a switch for each one.

- The games that live on a server that takes no new ones go on for good, with their players, files, code and rooms. Rooms of games from other servers still open there, they go by region.
- The other servers of the region get its new games. When it was the last one, the region leaves the list for new games and `POST /api/games` answers `409` with `region_closed` and the regions that are open.
- With the region of the main closed, a game without a region opens in the region of the server that is open and in the network the longest.
- When no server takes new games, nobody can create one, the answer is `409` with `new_games_closed`.
$new$), updated_at = now() WHERE slug = 'cluster';

UPDATE docs SET body = replace(body, $old$- The address of a member comes from its packets, DNS is only asked for a member nobody heard from yet.$old$,
$new$- A member is where it answers a ping, signed. An address from DNS, or one a packet came from, is only tried beside the one in use. A member that says nothing for 30 seconds is looked up in DNS every 20 seconds, so one that moves is found again within 90 seconds.$new$), updated_at = now() WHERE slug = 'cluster';

UPDATE docs SET body = replace(body, $old$and the firewall keeps the last address of a member. An address that changes stays open for 10 more minutes.$old$,
$new$and the firewall keeps the last address of a member. An address that changes stays open for 10 more minutes, and for a day when the member answered there and its name leads somewhere else now.$new$), updated_at = now() WHERE slug = 'cluster';

UPDATE docs SET body = replace(body, $old$What the plans cost isn't here: the admin types the codes of the prices on the page **Plans**, see [The admin side](admin-side#codes-of-paddle).
$old$,
$new$What the plans cost isn't here: the admin types the codes of the prices on the page **Plans**, see [The admin side](admin-side#codes-of-paddle).

The mails of Paddle have a link to pay, for a renewal that failed or an invoice you wrote there. It opens on the page `/pay` of your site, and nobody has to sign in for it. Set that address, like `https://play.example.com/pay`, as the **default payment link** in Paddle under Checkout settings, in the sandbox and in production.
$new$), updated_at = now() WHERE slug = 'configuration';

UPDATE docs SET body = replace(body, $old$It asks for the admin account and the region,$old$, $new$It asks for the admin account, the region and whether new games open on this server,$new$), updated_at = now() WHERE slug = 'installing';

UPDATE docs SET body = replace(body, $old$joins a network with a code from the Network page of its main, see [Running on many servers](cluster).
$old$, $new$joins a network with a code from the Network page of its main and asks the same about new games, see [Running on many servers](cluster).
$new$), updated_at = now() WHERE slug = 'installing';

UPDATE docs SET body = replace(body, $old$Its README says how, and how to do the setup through an SSH tunnel.
$old$, $new$Its README says how, and how to do the setup through an SSH tunnel.

With two servers or more each one can keep locked copies of two others, for the day a machine is gone, see [Copies on other servers](cluster#copies-on-other-servers).
$new$), updated_at = now() WHERE slug = 'installing';

UPDATE docs SET body = replace(body, $old$## Backups (waiting)

The standby of the main and backups of the nodes wait: they will be done on the server side by replicating every database. The plan of step 5 below stays as it is until then.
$old$, $new$## Copies on other servers

With a backup key of the owner each server locks a copy of its database, its settings and its certificates every night and signs it. Two other servers fetch it over `GET /api/network/copies` and check it with the sign key the owner gave them. They can keep it and not open it, and nobody can delete or read a copy on another server. A copy leaves by its age alone, so a server that was broken into can't push the good ones out. An address outside rings when no new copy comes. Without a backup key nothing leaves a server.

`deploy/restore.sh` on the computer of the owner makes the keys, shows which copies are where and opens one to try it, the README of the `deploy` folder says how and how to bring a server back.

A server that is gone costs what happened since its last copy, and the files of players on it. A main that others follow live waits: step 5 below stays as it is until then.
$new$), updated_at = now() WHERE slug = 'cluster';

UPDATE docs SET body = replace(body, $old$5. Standby main and backups of nodes, done on the server side by replicating every database. *(waiting)*
$old$, $new$5. Locked copies of every server on two others. *(done)* A main that others follow live. *(waiting)*
$new$), updated_at = now() WHERE slug = 'cluster';
