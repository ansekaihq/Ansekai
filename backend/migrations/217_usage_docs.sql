-- One plan and one bill over all servers of a network, without a ScyllaDB

UPDATE docs SET body = replace(body, $old$| ScyllaDB, shared by every server |
| --- |
| Usage of every account on every server, the months of the bill, logs of plugins and loops |
$old$, $new$| ScyllaDB, shared by every server of a network that has one |
| --- |
| Usage of every account on every server, the months of the bill, logs of plugins and loops |

Without it the main keeps the usage the others told it in its own database, and logs stay on the home of the game.
$new$), updated_at = now() WHERE slug = 'cluster';

UPDATE docs SET body = replace(body, $old$Usage of the whole network lives in **ScyllaDB**, every server is a client of the same cluster and every region a datacenter of it with 3 copies.
$old$, $new$Every server knows what an account uses on all of them, so the limits of a plan and the bill are one for the whole network. The servers tell each other in one of two ways. A network starts [without ScyllaDB](#without-scylladb), then they do it over the main. With `ANSEKAI_SCYLLA_HOSTS` on every server the usage of the whole network lives in **ScyllaDB**, every server is a client of the same cluster and every region a datacenter of it with 3 copies.
$new$), updated_at = now() WHERE slug = 'cluster';

UPDATE docs SET body = replace(body, $old$A server without `ANSEKAI_SCYLLA_HOSTS` keeps usage and logs for itself, which is all a single server needs.

The first version had the main ask every node over HTTP and hand out shares of each plan. It is gone: it made the main special and needed care to never hand out too much.
$old$, $new$### Without ScyllaDB

A network works without `ANSEKAI_SCYLLA_HOSTS`, and a single server needs none. Every server gives the main the same signed rows every 5 seconds: what accounts keep when it changed, the months of the bill every 30 seconds. The answer brings the rows of the other servers for the accounts that have a game on it, and it checks their signatures itself. Logs of plugins and loops stay on the home of the game.

- **A server is believed only so far.** A row counts for accounts that have a game on that server. The use of one account on one server may grow by 20 dollars an hour (`ANSEKAI_USAGE_DOLLARS_AN_HOUR` on the main), and one that did little lately has a day of that at once. More waits: it is charged to nobody and told to nobody until the admin lets it through or throws it away on the Network page. Let through it is charged only when use there had a price as it came: what is from before the server counted, or from while payments were off, stays free. An account that is said to keep more than 1 TB on one server waits there too. The admins hear of both, and of a server that tells use of accounts it has no game of.
- **Since when a server counts.** What was used on a server before the main had its first whole round stays free, however long payments run. For a new server that is its first minutes, for one that comes from a release before this it is everything until the update. The Network page says since when each server counts.
- **A server on an older release tells nothing.** What is used there is neither charged nor held back until it is updated. After 20 minutes the admins get an alert that names it and its release.
- **The main is away.** Every server goes on with the last numbers it has, and after 15 seconds with an even part of what was left, like above. One that starts again meanwhile still has them. What was used comes when the main is back.
- **A server that tells less than before**, like after an old copy of it came back, gives nobody room: the limits go on with the largest numbers it told, like the bill.
- **A server that leaves** stays on the bill with the months it was here. What it kept is no part of the plan anymore, nobody reaches it there.

An account that keeps more on all servers together than its plan has loses nothing. It only can't save what takes more space. The home page of its games says so, and the Network page of the admin lists who it is and where it lies.

In the bill every server stands under its own name, the main too.
$new$), updated_at = now() WHERE slug = 'cluster';

UPDATE docs SET body = replace(body, $old$Usage and logs of a network live in ScyllaDB, one server can go without it.
$old$, $new$A network can keep usage and logs in ScyllaDB. Without one its servers tell the main what accounts use on them, and logs stay on the home of the game, see [Running on many servers](cluster#without-scylladb).
$new$), updated_at = now() WHERE slug = 'configuration';

UPDATE docs SET body = replace(body, $old$| `ANSEKAI_SCYLLA_HOSTS` | | Hosts split by commas, empty keeps usage and logs on this server |
$old$, $new$| `ANSEKAI_SCYLLA_HOSTS` | | Hosts split by commas, on every server of the network. Empty keeps logs on this server and shares usage over the main |
$new$), updated_at = now() WHERE slug = 'configuration';

UPDATE docs SET body = replace(body, $old$| `ANSEKAI_SCYLLA_CA` | | The certificate that signed the one of the cluster as a PEM file, it turns on TLS |
$old$, $new$| `ANSEKAI_SCYLLA_CA` | | The certificate that signed the one of the cluster as a PEM file, it turns on TLS |
| `ANSEKAI_USAGE_DOLLARS_AN_HOUR` | `20` | How fast the use of one account on one server may grow in a network without ScyllaDB, more waits for the admin. Only the main reads it |
$new$), updated_at = now() WHERE slug = 'configuration';

UPDATE docs SET body = replace(body, $old$The server needs PostgreSQL, ScyllaDB is only needed for a network of servers.$old$, $new$The server needs PostgreSQL and nothing else, also in a network of servers. A network can use ScyllaDB.$new$), updated_at = now() WHERE slug = 'installing';

UPDATE docs SET body = replace(body, $old$**Cloud saves** are Player Data, the Realtime Database, files and the cache on disk of every game together.
$old$, $new$**Cloud saves** are Player Data, the Realtime Database, files and the cache on disk of every game together, on all servers.

## When the cloud saves are full

Every server in every region counts. When your games keep more than the plan has, nothing is deleted and everything can be read, but nothing that takes more space is saved until they keep less or the plan is larger. The **Home** page of a game says so.
$new$), updated_at = now() WHERE slug = 'plans-and-billing';

UPDATE docs SET body = replace(body, $old$a rollout, the login of ScyllaDB, and letting code run again that was stopped after a crash |
$old$, $new$a rollout, the login of ScyllaDB, letting code run again that was stopped after a crash, and deciding about use that waits |
$new$), updated_at = now() WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$| Network | The members of the network, their health and the key of the network, see [Running on many servers](cluster) |
$old$, $new$| Network | The members of the network, their health, the key of the network and what accounts use on each server, see [Running on many servers](cluster) |
$new$), updated_at = now() WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$
## Plans
$old$, $new$
## Use on the servers

In a network the card **Use of accounts on the servers** on **Network** says for each server since when its use counts and until when it told everything. A server on an older release isn't counted: update it, nothing else is missing.

- **Something waits.** A server told more use of an account than 20 dollars an hour, or that it keeps more than 1 TB there. Look at that game and that server first. **Let it through** charges it like any other use, or leaves it free when it came before the server counted or while payments were off, **Throw it away** makes it free for good. Until you decide it is charged to nobody. When you don't know where it comes from, take the server out: what waits goes with it.
- **Over their plan** lists the accounts that keep more on all servers together than their plan has, and where it lies. Nothing of theirs is deleted, they only can't save what takes more space, and the home page of their games tells them.

## Plans
$new$), updated_at = now() WHERE slug = 'admin-side';
