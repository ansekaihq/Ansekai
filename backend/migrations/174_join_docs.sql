-- How a server joins now, the login of ScyllaDB and what a signed row is
UPDATE docs SET body = replace(replace(replace(replace(replace(replace(replace(replace(replace(replace(replace(replace(body,
$old$1. The first server is set up as a **main**. The setup creates the network: an id and a secret **network key**.
2. The admin side shows the key. It can be rotated, servers that already joined keep working.
3. A new server is set up as a **node**: in the setup page, or with `.env` for automation:

```
ANSEKAI_NETWORK_KEY=ansekai-net:<id>:<secret>
ANSEKAI_NETWORK_SEEDS=example.com,n1.example.com
ANSEKAI_NODE_NAME=n3.example.com
```
$old$, $new$1. The first server is set up as a **main**, the setup creates the network.
2. For every new server the admin makes a **join code** on the Network page: **Add a server**. It lets one server in, once and within an hour, and can be made for one address only. It names the network, the main and the key the main signs with. A code that isn't needed is taken back there.
3. The new server is set up as a **node**: paste the code into its setup page, or put it into `.env` for automation:

```
ANSEKAI_NETWORK_KEY=ansekai-join:<id>:<secret>:<key of the main>:<address of the main>
ANSEKAI_NODE_NAME=n3.example.com
```
$new$),
$old$4. The node calls one of the seeds and shows the key. A seed that is a node passes the join on to the main, **only the main admits**. The node makes a key pair of its own first.$old$,
$new$4. The node calls the main and shows the code, **only the main admits**. It takes no answer that isn't signed with the key in the code, whoever gives it. The node makes a key pair of its own first. The admin hears of every server that joins.$new$),
$old$A name or a seed with `http://` is refused$old$, $new$A name or a main with `http://` is refused$new$),
$old$ Seeds are only the first door, they don't have to stay alive. A node that was off for so long that every address it knows is gone falls back to the seeds of `.env`.$old$, $new$$new$),
$old$A name that is taken joins again only with the secret of its member, the network key alone takes nobody's place.$old$,
$new$The name of a member is its own, a fresh server gets it only after the admin forgot the old one, whose key opens nothing from then on.$new$),
$old$- The gossip key comes with the join, rotating the key that admits members doesn't touch it.$old$,
$new$- The gossip key comes with the join, it changes whenever the admin takes a member out.$new$),
$old$A server without `ANSEKAI_SCYLLA_HOSTS` keeps usage and logs for itself, which is all a single server needs.$old$,
$new$Each server signs the rows it writes with its member key, and the others count only rows of members that are signed right: whoever reaches ScyllaDB can write there, but not in the name of a server.

A cluster with a login takes its user and password from the **ScyllaDB login** on the Network page of the main: the main keeps the password locked and hands it to every node, nobody types it on each server. `ANSEKAI_SCYLLA_USER` and `ANSEKAI_SCYLLA_PASSWORD` in `.env` do the same for one server, the page wins. `ANSEKAI_SCYLLA_CA`, the certificate that signed the one of the cluster, turns on TLS; use a CA made for this cluster. Use both when the port of ScyllaDB is open to more than the servers. The user needs the right to make the keyspace and its tables. When a new login isn't taken the servers go on with the one before, and the page says why.

The Network page says for every server whether it reaches **PostgreSQL** and **ScyllaDB** now.

A server without `ANSEKAI_SCYLLA_HOSTS` keeps usage and logs for itself, which is all a single server needs.$new$),
$old$- Members talk over HTTPS, the network key admits new members and only the main admits them. The key can be rotated from the admin side, the nodes get the new one at once, they ask for releases with it.$old$,
$new$- Members talk over HTTPS. **A new member needs a code the admin made for it**, it works once and for an hour, and only the main admits. The key every member holds only opens the releases, it lets nobody join.
- **A call between members is for one of them and good once.** Its signature covers the receiver and a number that is never used again, so the one that got it can't send it on to another member.$new$),
$old$everyone else gets a new key of gossip and a new network key at once$old$, $new$everyone else gets a new key of gossip and a new key for releases at once$new$),
$old$Its games stay on it and can't be reached.$old$, $new$Its games stay on it and can't be reached. When somebody was in that server, change the password of ScyllaDB too: it had it.$new$),
$old$The release after the whole network runs 2 stops reading 1.$old$, $new$The release after the whole network runs 2 stops reading 1.
- Format 3 looks the same on the wire. A member that speaks it signs the receiver of its calls and its rows in ScyllaDB, and the others don't take them without that anymore.$new$),
$old$1. **Roles in the setup.** Main creates the network, a node joins with the key, nodes close the site. *(done)*$old$,
$new$1. **Roles in the setup.** Main creates the network, a node joins with a code, nodes close the site. *(done)*$new$), updated_at = now()
WHERE slug = 'cluster';

UPDATE docs SET body = replace(replace(replace(body,
$old$| `ANSEKAI_NETWORK_KEY` | | Joins a network at start as a game node |
| `ANSEKAI_NETWORK_SEEDS` | | Members to join through, split by commas |
$old$, $new$| `ANSEKAI_NETWORK_KEY` | | A join code from the Network page of the main, joins its network at the first start as a game node |
$new$),
$old$| `ANSEKAI_SCYLLA_DATACENTER` | | The local data center of the driver |$old$,
$new$| `ANSEKAI_SCYLLA_DATACENTER` | | The local data center of the driver |
| `ANSEKAI_SCYLLA_USER`, `ANSEKAI_SCYLLA_PASSWORD` | | The login of the cluster, the one typed on the Network page of the main counts before it |
| `ANSEKAI_SCYLLA_CA` | | The certificate that signed the one of the cluster as a PEM file, it turns on TLS |$new$),
$old$| `ANSEKAI_NODE_NAME` | | How the others reach this server, a domain or a whole address |$old$,
$new$| `ANSEKAI_NODE_NAME` | | How the others reach this server, like `n3.example.com` |$new$), updated_at = now()
WHERE slug = 'configuration';

UPDATE docs SET body = replace(body, $old$- **Game node** joins a network with its key, see$old$, $new$- **Game node** joins a network with a code from the Network page of its main, see$new$), updated_at = now()
WHERE slug = 'installing';
