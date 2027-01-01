# backend-network — part 2: network.cpp, peers.cpp, protocol.cpp

## What this part is

Ansekai is a game backend. One Ansekai install is a **server**. Many servers can work together as one **network**. Inside a network there are two roles. The **main** is the one server that owns the network: it made the network, it holds the signing key, and it is the only one that signs "member cards". A **node** is any other server that joined the main's network. Every server is called a **member**. Each member has a **name** (a domain like `eu-1.example.com`) and a **region** (a label like `Europe`). A **home** is the member where a game lives; a **room** is one live game session; a **Self packet**, **plugin**, **loop** and **world** are other parts of Ansekai that are not covered here. Tsunagi is the io_uring network engine that Ansekai is built on; Kura is the object store (neither is the topic here, only Tsunagi's event loop is used in `peers.cpp`).

This part has three files. `network.cpp` is the "membership" code: how a new server joins a network, how the main signs a certificate (a signed member card) for each member, how keys are made new, how a member is removed, which databases every server reaches, and the admin routes under `/api/network` and `/api/admin/network`. `protocol.cpp` is tiny: it holds the "format number" (protocol version) that servers use to talk to each other when they run different builds. `peers.cpp` is the fast road between members: instead of a new HTTPS request for every call, it keeps one TCP connection (sealed with encryption) or one QUIC connection open to each member, and sends many calls over it. If that road does not work, the caller falls back to plain HTTP.

The matching headers are `network.hpp`, `peers.hpp` and `protocol.hpp` in `backend/include/ansekai/network/`. The other files of the module (`gossip`, `homes`, `updating`, `releases`, `rollouts`, `quic_client`) are described in other parts; they are only named here when these files use them.

## How it works from start to finish

Joining a network, step by step:

```
admin (Network page)                                     main
--------------------                                     ----
"Add a server" ---POST /api/admin/network/invite-------> admin_invite(): keeps the hash of a secret, answers the join code once

new server (node)
-----------------
setup_node / start: parse_invite() reads the code (network, secret, key of the main, address of the main)
  join_main ------POST /api/network/join---------------> join()
                                                           checks code, name, region, format
                                                           certify() signs a card, the code is used up
            <--------------------------------------------- certificate, gossipKey, ticketKey, memberSecret, networkSecret, scylla, members
  the answer has to be signed with the key in the code
  store_join: save everything, set setup_done
  gossip and peers now run
every minute: refresh_key ---POST /api/network/key-----> key_for_member() (memberSecret and a signature of the member key)
```

1. The main is created by the setup page. `create()` makes the network id, the network secret, the gossip key, the main's ticket signing pair and the main's own member pair, then signs its own certificate.
2. The admin makes a **join code** for a new node (text `ansekai-join:<id>:<secret>:<key of the main>:<address of the main>`), good once and for an hour. The node gets the code and its own name. `setup_node()` (from the setup page) or `start()` (from `.env` values) calls `join_main()`, which posts to the main's `/api/network/join`.
3. Only the main admits. `join()` checks the name, the region, the protocol format, whether the name is taken, uses the code up and stores the member row in one transaction, signs a certificate, tells `gossip::admit` and tells the admin. The answer carries everything the new node needs.
4. The node checks the answer very carefully (`join_main`, `store_join`): it trusts only the key that came in the code. It saves it in `site_settings` and `network_members`.
5. After that, every minute the node's maintenance loop (in `homes.cpp`) calls `refresh_key()` (asks the main for the newest gossip key, removed and forgotten members, the login of ScyllaDB, certificate and transport) and `write_members()` (writes the member addresses to a file for the firewall).
6. When members talk to each other, `homes::call_member` (in `homes.cpp`) and `rooms/network.cpp` call `peers::call()`. It uses the network's transport (`http`, `tcp` or `quic`). On TCP, the two members do a signed hello, make a shared key, and then send sealed frames. If anything fails, `call()` returns empty and the caller uses HTTP.

The format number: every server publishes the range of formats it can read (`kOldest` to `kNewest`). `protocol::sending()` is the newest format that every living member can read. Right now this build reads 2 and 3, so the network speaks 3 once every member is on it.

## Files

### `backend/include/ansekai/network/protocol.hpp` and `backend/src/network/protocol.cpp` — the format number of server-to-server messages

Servers on different builds must still understand each other. Everything they send (gossip packets, calls, tickets, certificates) has a format number. A change takes two releases: release one reads the new format but still sends the old; release two sends the new once everyone reads it; a later release stops reading the old. This file keeps that rule in code.

#### `namespace ansekai::network::protocol`
Everything below lives here.

#### `kOldest` (constant, value 2)
The oldest format this build still reads. In format 2 every member signs gossip, its calls and the hello of its connections with its own key. The key of gossip alone opens nothing any more. Used by `readable`, `overlaps`, `sending`, `protocol_json` in `network.cpp`, gossip, and `site.cpp`.

#### `kNewest` (constant, value 3)
The newest format this build reads and can send. Format 3 looks the same on the wire: a signed call names its receiver and is good once (`rooms/network.cpp`), and a member signs what it writes to ScyllaDB (`usage/shared.cpp`). Used by `overlaps`, `sending` and `admin_network`.

#### `kHeader` (constant, `"X-Ansekai-Protocol"`)
The HTTP header name that carries the format number of a call. `post_json` in `network.cpp` and `homes.cpp` add it; `site.cpp` reads it; `of()` parses it.

#### `readable(int format)` (constexpr)
Returns true if `kOldest <= format <= kNewest`. Callers: `join`, `shares_format`, `peers.cpp` (is the old hello still allowed: `readable(1)`), `rooms/network.cpp`, `gossip.cpp`, `site.cpp`. Today `readable(1)` is false, so every old-style path (hello with only the gossip key, member without a key) is closed.

#### `overlaps(int oldest, int newest)` (constexpr)
True if the range `[oldest, newest]` shares at least one format with this build. Used by `shares_format` in `network.cpp`.

#### `sending()` — in `protocol.cpp`
Returns the format to send in. It starts at `kNewest`, then looks at the gossip health of every member that is not `"dead"` and lowers it to the smallest `newest` among them (a member that reports 0 counts as format 1). It never goes below `kOldest`. So one old member holds everyone back until it updates. Side effect: it copies the gossip health map (a lock inside gossip). Callers: `post_json`, `homes.cpp`, `admin_network`, `observe.cpp`.

#### `of(const http::Request &request)` — in `protocol.cpp`
Reads the `X-Ansekai-Protocol` header of a request. No header means the call is from before formats had numbers, so it returns 1. If the header is not a number it returns 0 (which is never readable). Uses `std::from_chars`. Caller: `site.cpp` (it refuses a network call whose format is not readable).

#### `software()` — in `protocol.cpp`
Returns the build text of this server: `ANSEKAI_VERSION` (a compile-time macro), and `" · release <n>"` after it on a server from a release. The number is read again every 10 seconds (`kReadEvery`), under a mutex: the main may give the release that runs here a new number without an install (`renumber` in `release.sh`), and gossip then tells the new one. It returns a copy, any thread may call it.

#### `read_release(const std::string &state_path)` — in `protocol.cpp`
Remembers where the release of this program is and reads its number the first time. `folder_of_release` takes the path of the process itself (`/proc/self/exe`): in `<release>/src/Ansekai/backend/build/ansekai` the folder of the release is five steps up, and it counts when it holds a file `version`. The link `current` isn't asked, it may point at another release by now. `running_release` then takes the `sequence` of `manifest.json` in that folder; when an older `release.sh` unpacked it there is none, and `<state_path>/manifest.json` counts as long as it names the same version. So a server that went back to the release before says that one, whatever was installed last. A server built from source has neither and keeps the plain version. Called once from `main.cpp` with `config.release_state_path`.

#### `release_of(std::string_view software)` — in `protocol.cpp`
The number behind `kReleaseMark` (`" · release "`) in what a server says of its build, -1 for one built from source or not heard of yet. Used by `rollouts.cpp` and `releases.cpp`.

#### `is_older(software, than)` — in `protocol.cpp`
Whether a build is of an older version than another one, by the numbers in front of the first space of both. One that says nothing, or something that is no version, isn't. The alerts about use that isn't counted and a node whose main went back use it.

#### anonymous `release_folder`, `release_state`, `software_text`, `read_at`
The folder of the release, the state folder of `release.sh`, the text `software()` returns and when it was read, all under `mutex`.

### `backend/include/ansekai/network/network.hpp` — the public face of network.cpp

Declares the functions listed under `network.cpp` below. Includes only config, database, router and json, as the project's include rule asks.

### `backend/src/network/network.cpp` — membership, certificates, keys and admin routes

This file does five jobs. (1) Join: the admin makes a code and a new server enters the network with it. (2) Certificates: the main signs a card for each member saying "this name, this role, this region, this public key". (3) Key life: the gossip key, the network secret, the removed and the forgotten members are pushed and pulled. (4) Databases: which ones every server reaches, and the login of ScyllaDB. (5) HTTP routes for the join protocol and for the admin network page.

All the routes use `RouteMode::Blocking`, which means the router runs them on a worker thread, so they may use the database and the network freely.

At the top, the file defines private constants and an anonymous namespace of helpers. The public functions are defined after it, and a second anonymous namespace (`members_file`, `addresses_of`) sits in the middle.

#### Constants (top of file)
- `kKeyPrefix` = `"ansekai-net:"`: the start of a network key. A key is `ansekai-net:<id>:<secret>`. Members show it when they ask for a release, it lets nobody join.
- `kInvitePrefix` = `"ansekai-join:"`: the start of a join code.
- `kInviteBytes` = 32: the secret of a code has 32 random bytes, 64 hex letters.
- `kInviteLife` = `"1 hour"`: how long a code is good.
- `kMaxInvites` = 20: codes that may wait for their server at the same time.
- `kMaxLogin` = 200: letters of the user or the password of ScyllaDB.
- `kIdBytes` = 6: the id has 6 random bytes, so 12 hex letters.
- `kSecretBytes` = 24: the secret has 24 bytes, 48 hex letters.
- `kGossipKeyBytes` = 32: the gossip key has 32 bytes, 64 hex letters.
- `kMaxRegion` = 40: longest region text.
- `kTicketKeySize` = 64: an Ed25519 public key as hex has 64 letters.
- `kMemberSecretBytes` = 32: the per-member secret is 32 bytes, 64 hex letters.
- `kCertificatePrefix` = `"ansekai-member"`: the first line of every signed certificate text, so a signature made for something else can't be reused as a certificate.
- `kMaxProofAge` = 60 seconds: how old a "proof" (HMAC with time) may be.
- `kDefaultRegion` = `"Default"`.
- `kMaxName` = 253: the longest domain name.
- `kTimeoutSeconds` = 10: the curl timeout of `post_json`.
- `kLookupTimeout` = 3 seconds: the time `write_members` gives the name server for all members together.
- `kKeepAddress` = 10 minutes: an address a name no longer points to stays open this long, some names give their addresses in turns.
- `kKeepAnswered` = 24 hours: how long an address a member answered from stays when its name leads somewhere else.
- `kMaxAnswered` = 4, `kMaxAddresses` = 8: addresses of one member that are remembered, and those of its name in the file. `ansekai-firewall` ignores a file that is too long, so nobody may fill it.

#### `struct Key { id, secret }` (private)
A parsed network key. Returned by `parse_key`.

#### `forgotten`, `is_forgotten(key)`, `load_forgotten(database)` (private)
The public keys of members the admin forgot, in memory under a mutex. `load_forgotten` reads them from `network_forgotten` at start and after every change. `certified` looks every certificate up here, so the old card of a name that is free again opens nothing. `usage/shared.cpp` reads the same table for the months such a member signed.

#### `struct Invite { network, secret, ticket_key, main }` (private)
A parsed join code: the network id, the secret that is good once, the public key the main signs with and the address of the main. The key comes from the admin and not from the server that answers, so it is the root of all trust of the new member.

#### `hex(text, size)` (private)
True if `text` has exactly `size` characters and they are all `0-9a-f` (lower case only). Used to check ids, secrets and public keys.

#### `parse_key(text)` (private)
Takes `ansekai-net:<12 hex>:<48 hex>` and returns a `Key`, or empty if the prefix, the colon, or the hex shapes are wrong. Caller: `is_network_key`.

#### `invite_text(invite)` (private)
Builds the text of a join code from its four parts. Used by `admin_invite`, the only place that ever has the whole code.

#### `same(left, right)` (private)
Compares two strings in constant time (`CRYPTO_memcmp`) after checking equal length. Use it, not `==`, for any secret, so timing can't leak it.

#### `text_field(body, name)` (private)
Reads a string field from a JSON object, or `""` if missing or not a string. Used everywhere to read request bodies safely.

#### `protocol_json()` (private)
Returns `{"software", "oldest", "newest"}` of this build. It is put into join requests and answers so both sides can compare formats.

#### `shares_format(body)` (private)
Reads `body["protocol"]` (`oldest`, `newest`). If the other side says nothing, it is treated as `1..1` (from before numbers) and the test becomes `readable(1)`. Otherwise it calls `protocol::overlaps`. Used in `join` and `join_main`.

#### `no_shared_format()` (private)
Builds the HTTP 426 answer `{"error":"protocol_unsupported","protocol":{...}}`.

#### `valid_name(name)` (private)
An address of a server and nothing more: an optional `http://` or `https://`, a host, and an optional port of 1 to 5 digits. The host starts with a letter or digit and has only letters, digits, `.` and `-`; an IPv6 address stands in brackets. At most 253 characters after the scheme. A user before the host or a path behind the port makes it invalid, because scripts of the servers build addresses from it. It does not say whether the name is secure; that is `allowed_address`.

#### `parse_invite(text)` (private)
Reads `ansekai-join:<12 hex>:<64 hex>:<64 hex>:<address>` into an `Invite`, or nothing when a part has the wrong shape or the address is no `valid_name`. Callers: `start`, `setup_node`.

#### `trim_name(name)` (private)
Removes trailing slashes and white space, then leading spaces and tabs. Returns `""` for an all-blank string. Also used by `clean_region`.

#### `own_name(config)` (private)
The name of this server when it makes a network: `config.node_name`, or `config.public_url` if empty; trimmed; a leading `https://` is removed. Used by `create`.

#### `members_json(database)` (private)
Reads `network_members` ordered by role, join time, name, and returns a JSON array with name, role, `joinedAt` (UTC ISO text), `gossipPort`, `region`, and the parsed `certificate`. Used in `join` (answer) and `admin_network`.

#### `port_field(body, name)` (private)
Reads an unsigned integer that is at most 65535 as `uint16_t`, else 0. Used for `gossipPort`.

#### `post_json(url, body)` (private)
Posts JSON with libcurl and returns `{status, body}`; status `0` means nothing answered (a curl error). It sets `Content-Type`, the protocol header (`protocol::sending()`), a 10-second timeout and `CURLOPT_NOSIGNAL` (needed in threads). The body goes through `http::collect`, an answer above 32 MiB counts as none. It blocks the calling thread. It does NOT check TLS settings itself: it uses curl's defaults, so HTTPS is checked normally. Callers: `join_main`, `refresh_key`.

#### `join_main(invite, name, region, gossip_port, own)` (private)
Returns `std::expected<json, Response>`. Posts the join request to the main the code names: network id, secret of the code, name, region, gossip port, protocol range, and this server's new member public key. It accepts the answer only if ALL of these hold: status 200; the answer's `network` is the one of the code; there is a members array; the gossip key has 64 hex letters; the ticket key equals the key in the code; the certificate is `certified(...)` by that key for this name, role `node` and this region; the certificate's member key equals our own public key; and the member secret has 64 letters. An answer signed with another key is from somebody else, whatever address it came from. A good answer whose format doesn't overlap gives 426 `protocol_unsupported`.
A refusal of the main (400, 403, 409, 426) is passed on with its `error`, like `wrong_join_code` or `name_taken`. Anything else (network down, 5xx, an answer that isn't the main's) gives 502 `main_unreachable`. Each of them prints a line to `std::cerr`.

#### `take_scylla(database, answer)` (private)
Saves the login of ScyllaDB from an answer or a push of the main in `site_settings`, the password locked with `site::secrets::seal`. An answer without a `scylla` object changes nothing. Callers: `store_join`, `node_rekey`, `refresh_key`.

#### `store_join(database, invite, name, region, language, answer, own)` (private)
Saves a successful join in one transaction. It updates the single `site_settings` row `WHERE setup_done = false`: sets `setup_done`, role `node`, language, network id and secret, node name, gossip key, region, ticket public key, certificate, member secret and the member key pair. If no row was updated (setup already done) it returns false and the transaction is rolled back by the destructor. Then it inserts every member of the answer into `network_members`, but ONLY if the name is valid, the role is `main` or `node`, and the member's certificate is signed by the main's ticket key. A row of the list that isn't signed adds nobody. It also keeps the network secret and the login of ScyllaDB (`take_scylla`). Commits, then `site::load` refreshes the cached settings and `scylla::login_changed` connects with the login. Callers: `start`, `setup_node`.

#### forward declarations `push_keys`, `proof_of`, `now_seconds` (private)
Declared early because functions above their definition use them; defined later in the same namespace.

#### `scylla_json(settings)` (private)
The login of ScyllaDB as `{user, password}`, for a member that may have it: in the answers of `join` and `key_for_member` and in `push_keys`.

#### `member_key_text(text)` (private)
True if the text is a 64-letter hex string, the shape of an Ed25519 public key. Also used by `certified`.

#### `join(request, config)` (private route handler, `POST /api/network/join`)
Admits a new node that shows a join code. Steps:
1. If the server has no finished setup or no network: 404.
2. On a **node**: 404 `not_the_main`. A code goes straight to the main, a node on the way could keep it for itself.
3. The body must be JSON (`auth::is_json`) and an object, else 400 `invalid_request`.
4. `invite` must have the shape of a secret of a code and `network` must be this network, else 403 `wrong_join_code`. The network key opens nothing here. Then the code is looked up by its hash: one that isn't there, was used, is over or is for another name gives the same 403. Only who has a good code hears the answers below, like which names are taken.
5. Name must be valid (400 `invalid_name`) and allowed (`allowed_address`, else 400 `insecure_name`).
6. Format check `shares_format` else 426.
7. Region: empty means `Default`, else `clean_region`; invalid gives 400 `invalid_region`.
8. A name in `network_removed` gives 409 `name_removed`.
9. `memberKey` must be 64 hex letters, else 400 `invalid_member_key`: every member signs with a key of its own. `takesGames`, whether new games open on the server, is a yes or no (else 400 `invalid_request`); a server from before that question takes them.
10. A name that is in `network_members` already gives 409 `name_taken`. The name of a member is its own; a server that comes back fresh is let in after the admin forgot the old one. One without a secret there was never let in: gossip brought it, like a server that joined after the copy this main came back out of, and it may join.
11. It signs a certificate (`certify` with the main's `ticket_private`) and makes a new random member secret.
12. In one transaction: the code is used up (an UPDATE on `network_invites` by its hash that finds only one that is unused, not over and for this name, else 403 `wrong_join_code`), and the member is inserted (409 `name_taken` when another one was faster). Two servers with one code wait for each other here, and a join that fails leaves the code good. The member secret is stored locked (`site::secrets::seal`), `signs_keys` is true from the start.
13. `gossip::admit(...)` tells gossip about the member now, and the admin gets the notice "A server joined the network" with its name and region.
14. The answer: network id, gossip key, ticket public key, the certificate, the member secret, the network secret, the login of ScyllaDB, `takesGames` as it was kept, the protocol range and the member list.
The answer is secret material; it goes only to a server that showed a code, over HTTPS (see `allowed_address`).

#### `transports_json()` (private)
For http, tcp and quic, returns `{calls, fellBack, averageUs}` from `peers::counts`. Used by `admin_network`.

#### `admin_network(request)` (private route handler, `GET /api/admin/network`)
Admin only (`site::admin_of`, else 404 `not_found`, to hide the page). Builds the network page data: every member with status, lastSeen, software, protocol range, peer port, update info (deadline and rooms), `signs` (whether its certificate has a member key), `takesGames` and `games`, how many live there. The status comes from gossip health; this server marks itself `alive` and fills in its own software, protocol range and update state. A member gossip has not heard of is `"unknown"`. It removes `gossipPort` and `certificate` from each entry before sending. The top level has the network id, `invites` (the join codes that are still good: the first 16 letters of the hash as `id`, the name they are for and when they end; a code itself is only shown once), this server's name and region, the `format` being sent, the `newestFormat`, the current `transport` setting and the `transports` counters.

#### `admin_invite(request)` (private route handler, `POST /api/admin/network/invite`)
Admin only, on the main (409 `not_the_main`). Body `{name}`, empty for any server. A name must be valid (400 `invalid_name`), not taken out (409 `name_removed`) and not taken (409 `name_taken`). Codes that ended more than 7 days ago are deleted, and with `kMaxInvites` codes open it answers 409 `too_many_codes`. Makes a random secret, keeps only its SHA-256 in `network_invites` with the name and the end in an hour, and answers 201 `{code, name, expiresAt}`. The code can't be read again.

With `again: true` the name may be the one of a node that is in the network: one somebody was in, that came back out of a copy without its keys (`restore.sh node --sign-out`). Its member key goes into `network_forgotten`, its secret is emptied and both shared keys are made new (`forget_key`, `new_keys`, `after_out`; the row of the member first and the settings after it, so a wait for that row holds nobody else up), so whoever has the old ones is out before the code is used. Its row and its games stay, and when it joins `takes_games` stays false where the admin had set that.

#### `admin_uninvite(request)` (private route handler, `POST /api/admin/network/uninvite`)
Admin only. Body `{id}`, the id from `invites`. Deletes the unused code with it, so it opens nothing anymore. 404 `code_not_found` for one that isn't there or was used.

#### `databases_here()` (private)
What this server says of itself: `{postgres, scylla, scyllaProblem, rests}`. PostgreSQL is asked with `SELECT 1`, ScyllaDB with `scylla::probe()`; `scylla` is null when no cluster is configured. `scyllaProblem` is what the cluster said last (`scylla::problem`). `rests` comes from `rests_here`.

#### `rests_here()`, `rests_of(state)`, `name_rests(database, rests)` (private)
The games and accounts whose code rests on this server (`core::crashes::rests`), `kMostRests` at most, as `{game, account, until}`. `rests_of` takes only what has this shape from the answer of a node. `name_rests` adds the name of the game or the email of the account.

#### `node_databases(request)` (private route handler, `GET /api/network/databases`)
The main asks a node for its databases. Same ticket rule as `node_rekey`, else 404. Answers `databases_here()`.

#### `admin_databases(request)` (private route handler, `GET /api/admin/network/databases`)
Admin only. Asks every node at the same time (`std::async` with `homes::call_member` and a 60-second ticket) and looks at its own databases. Answers `{members, scylla}`: `members` maps each name to its state, null for a node that didn't answer or runs a build without this route, and only fields of the right kind are taken from a node, the text of a problem is cut to 200 bytes at a whole letter. `scylla` says whether a cluster is configured here, the user typed on the page and whether a password is kept, never the password.

#### `lift_here(body)`, `admin_lift(request)`, `node_lift(request)` (private, `POST /api/admin/network/lift`, `POST /api/network/lift`)
The admin found that a game or an account isn't to blame for the end of a server. Body `{member, game, account}`, one of the last two. For this server it calls `core::crashes::lift`, for another one it sends the body on with a member ticket for `lift`. 404 `rest_not_found` when it doesn't rest there, `member_not_found` for a name nobody has.

#### `admin_scylla(request)` (private route handler, `POST /api/admin/network/scylla`)
Admin only. Body `{user, password}`, each at most `kMaxLogin` letters; a password without a user is 400 `invalid_login`. An empty user takes the login away, a user without a password keeps the password there. Saves it with the password locked, reloads the settings, calls `scylla::login_changed` and hands it to the nodes with `push_keys`.

#### `admin_transport(request)` (private route handler, `POST /api/admin/network/transport`)
Admin only. Body `{"transport": "http|tcp|quic"}` must be JSON and a valid name, else 400 `invalid_transport`. Writes `peer_transport` to `site_settings` and reloads the settings (which calls `peers::set_transport`). Nodes learn it the next time they run `refresh_key`. Note: it does not check that this server is the main (unclear: a node's admin could set it, but the next `refresh_key` would overwrite it with the main's value).

#### `admin_games(request)` (private route handler, `POST /api/admin/network/games`)
Admin only, on the main (409 `not_the_main`), critical. Body `{name, takes}`: a server of the network (404 `member_not_found`) and a yes or no. Writes `network_members.takes_games`, which only `homes::place` reads. The update waits for a game that is written to this server at that moment (`homes::hold`), after the answer none comes. Gossip never touches the column.

#### `admin_setup(request)` (private route handler, `POST /api/admin/setup`)
Admin only. Changes what the setup page asked, except the admin account: `language` (`en` or `tr`), `public` (bool), `landing` (bool), `region` and `name`. All checks come before any write (400 `invalid_request`, `invalid_region`, `invalid_name`). Inside one transaction: if the name changed and there is any other member in `network_members`, it returns 409 `name_locked` (a name can only be changed while alone); otherwise `billing::counted::rename` takes the use of the open months to the new name, so none of it looks new, and it renames the row and moves games that had this home (or `''`) to the new name. Then it updates `site_settings`, the member's region, and the region of the games homed here. After commit and `site::load`, it calls `certify_members` because a new name or region needs a new certificate. Returns `{}`.

#### `keys_text(network, name, time)` (private)
What a member signs with its own key when it asks the main for the keys: `"network-keys\n<network>\n<name>\n<time>"`. Used by `key_for_member` and `refresh_key`.

#### `proof_of(secret, network, name, time)` (private)
HMAC-SHA256 of `"<network>\n<name>\n<time>"` with the member secret as key, as lower-case hex. This is the "proof" a member sends to say "I am that member": only the main and the member know the secret. Used by `key_for_member` and `refresh_key`.

#### `now_seconds()` (private)
Unix time in seconds. (`peers.cpp` has its own copy.)

#### `forgotten_keys(database)` (private)
JSON array of `{name, key}` of the members the admin forgot, oldest first. It goes to the nodes with the keys.

#### `removed_names(database)` (private)
JSON array of all names in `network_removed`, oldest removal first.

#### `take_out(database, name)` (private)
Moves a member from `network_members` to `network_removed`. The public key of its certificate is kept there: what it signed its use with stays on the bill for the months it was here (`usage/shared.cpp`). Callers: `take_key`, `admin_remove`.

#### `take_key(database, gossip_key, network_secret, removed, forgotten)` (private)
A node saves new keys from the main in one transaction: the gossip key (locked with `site::secrets::seal`); the network secret (only if it has exactly 48 letters, because an old main sent none); for each removed name `take_out` and `gossip::forget`; and each forgotten key goes into `network_forgotten`, with the member row of that name deleted only when it still has this key: a new server under the name has another one. Then commit, `load_forgotten` and `site::load`, and only then the forgotten names leave gossip and lose their connections: before their keys count as forgotten the news of another server would bring them back. Callers: `node_rekey` and `refresh_key`. The node keeps the network secret because it uses it to ask for releases.

#### `node_rekey(request)` (private route handler, `POST /api/network/rekey`)
The main pushes new keys to a node. Accepts only if this server is a node and the request has a valid ticket (`homes::read_ticket`) with `user == "-"` and `game == "-"` (the "member to member" ticket). Otherwise 404. Body needs a 64-letter `gossipKey` and a `removed` array, else 400; `networkSecret` is optional (an old main sends none; `take_key` ignores it unless it has 48 letters), and so are `forgotten` and `scylla`. Calls `take_scylla`, `take_key` and `scylla::login_changed`. Returns `{}`.

#### `node_update(request)` (private route handler, `POST /api/network/update`)
The main moves the update deadline of this node. Same ticket rule as `node_rekey`. Body needs integer `deadline`. Calls `updating::set_deadline`; if no update is active it returns 409 `not_updating`.

#### `key_for_member(request)` (private route handler, `POST /api/network/key`)
A node asks the main for the keys. Main only (404 otherwise). Body: `name`, `time`, `proof`, `signature` (the member key over `keys_text`), optional `memberKey` and `keySignature`. Steps: a removed name gets 403 `removed`; the member row must exist with a non-empty secret, the time must be within 60 seconds, and the proof must match (the stored secret is opened with `site::secrets::open` before `proof_of`), else 403 `wrong_proof`. The secret alone isn't enough: a member that signed this question once (`signs_keys` in `network_members`, true for every new one) always has to, else 403 `wrong_proof`. If the member sends a new `memberKey` different from the stored one: when a key is already stored it must be signed by it (403 `key_signature` otherwise); then the main signs a new certificate and stores the key and certificate. (This is how a member from before member keys upgrades.) The answer: `gossipKey`, `networkSecret`, `removed`, `forgotten`, `scylla`, `peerTransport` and the `certificate`. A new `peerTransport` reaches nodes through this answer.

#### `push_keys(database)` (private)
The main calls every node (`role = 'node'`) at `/api/network/rekey` with the gossip key, network secret, removed and forgotten members and the login of ScyllaDB, using `homes::call_member` and a 60-second member ticket. A node that does not answer only gets a log line; it will fetch the keys itself within a minute through `refresh_key`. Blocks while calling every node one by one.

#### `admin_update(request)` (private route handler, `POST /api/admin/network/update`)
Admin only. (Note: the two comment lines above it start with "The admin takes a member out", which belongs to `admin_remove`; the comment is misplaced.) Body: `name` and integer `deadline`. If the name is this server, it calls `updating::set_deadline` directly (409 `not_updating` if no update). If the name is not in `network_members`: 404 `member_not_found`. Otherwise it calls that member's `/api/network/update`: no answer gives 502 `member_unreachable`; status 200 gives `{}`; 409 is passed on as `not_updating`; any other status gives 502 `member_failed`.

#### `admin_remove(request)` (private route handler, `POST /api/admin/network/remove`)
Admin only. Takes a member out. `name` must be non-empty and not this server (400 `invalid_name`); the member must exist (404 `member_not_found`). Option `forget: true` leaves the name free again (for a server whose disk was lost and returns fresh). With `forget`, if the member still holds non-deleted games the call fails with 409 `member_has_games` and a `games` count. In one transaction: without `forget`, `take_out` (the name is never admitted again); with it, the key of the member goes into `network_forgotten` and the row is deleted (the name is free, the old key opens nothing); and replace BOTH `gossip_key` and `network_secret` with new random ones (the removed member knew both). After commit: `load_forgotten`, reload settings and `homes::load_members` (from here on nothing is sent to it and nobody is sent there); `gossip::drop(name)` for forget, `gossip::forget(name)` otherwise; `peers::drop(name)` lets the connections to it go; `push_keys`. Returns the removed name and how many games it homed (`games` count includes deleted games, because that query has no `deleted_at` filter).

#### `admin_renew(request)` (private route handler, `POST /api/admin/network/renew`)
Admin only, on the main (409 `not_the_main`). Makes the keys every member shares new: the key of gossip and the network secret releases are asked with. For after somebody was in a server. `site::load`, then `push_keys`; a node that is away asks for them itself. Existing members stay. Returns `{}`.

#### `url_of(name)` — public
If the name contains `://` it is used as is, else `https://` is put in front. Used all over: calls to members, redirects, QUIC client (to decide if the certificate is checked).

#### second anonymous namespace: `members_file`, `addresses_seen`, `host_of(name)`, `lines_of(text)`
`members_file` is the path set by `configure`. `addresses_seen` keeps for every member the addresses it was seen at and when; only the maintenance loop uses it. `host_of` takes the host out of a member name (scheme, path, port and the brackets of IPv6 go). `lines_of` gives the lines of a text without the empty ones and the comments.

#### `configure(config)` — public
Remembers `config.members_path`. Called from `main.cpp` at start.

#### `plain_ip(ip)`, `trim_answered(answered, now)`, `answered_text(answered, gossip_key)`, `answered_from(text, gossip_key, now)` — public
Where a member answered a ping, signed, as `network_members.addresses` keeps it: `{"key": <16 letters of the hash of the gossip key>, "at": {<ip>: <seconds>}}`. `trim_answered` drops what is older than a day or from the future and keeps the newest four. `answered_from` gives nothing when the mark is of another key: the key changes with every server that is taken out, so nothing that one could have made up counts afterwards. What isn't an IP is left out, these become lines of a file for root.

#### `answering_elsewhere(answered, found)` — public
The addresses that stay open although the name leads somewhere else now, like while a page stands in front of the main. None while the last answer came from where the name leads (gossip writes down only the place the member is at): any other address is one it left, or one somebody passes its packets through.

#### `open_addresses(seen, found, listed, now)` — public
The addresses of one member that stay in the file. `found` is what the name server gave: nothing when it didn't answer, an empty list when the name has no address. Addresses that were found are written into `seen` with the time; the ones not seen for `kKeepAddress` go, and all but the newest `kMaxAddresses`. Without an answer everything in `seen` stays: a member doesn't leave because a name server is down. When nothing was ever seen and there is no answer either (this process just started), all addresses of the file from before (`listed`) stay, one of them may be this member's. Tested in `tests/members_test.cpp`.

#### `write_members(database)` — public
Writes a file with one IP address per line (after one first comment line that starts with `#` and says who writes the file and who reads it), the addresses of every OTHER member, for the root-run `ansekai-firewall` to open gossip and member ports to. Does nothing if no path is set or no network exists. All names are asked at once with `sockets::lookup` and share `kLookupTimeout`; `open_addresses` and `answering_elsewhere` decide which addresses of a member stay. The file from before only helps out for a member nothing else is known of. If the new text equals the file, it does nothing (the file time stays). Otherwise it writes `<path>.part` and `rename`s it over the file, so root never reads half of a file. Called every minute by the maintenance loop in `homes.cpp`. A write failure is ignored silently.

#### `clean_region(text)` — public
Trims, then accepts only 1..40 characters made of ASCII letters/digits, space, `-_.()`, and any byte above 127 (UTF-8 letters like `ü`). Returns `""` if invalid. Note: it does not check that the UTF-8 is well formed.

#### `certify(private_key, name, role, region, key = "", before = null)` — public
Makes the certificate JSON text. Signed text is `ansekai-member\n<name>\n<role>\n<region>\n<issued>`. Fields: name, role, region, issued (Unix seconds), signature. If a member `key` is given it also adds `key` and `keySignature` (signature over the same text plus `\n<key>`). The second signature ties the key to the member; builds from before member keys only check the first. `before` is the certificate the member had: the new one is at least a second later than that, also when the clock of the main went back meanwhile, because members only take a certificate that was signed later than the one they know. Callers: `create`, `join`, `key_for_member`, `certify_members`.

#### `certificate_key(certificate)` — public
The `key` string of a certificate JSON object, or `""`. It does not verify anything; use it only after `certified`.

#### `certified(certificate, name, role, region, public_key)` — public
Checks that a certificate is a real card of the main for exactly this name, role and region: all fields match and have the right type (it may come from any member, a wrong type makes it no certificate and never an error), `issued` is an integer, the public key is not empty, the signature verifies (`auth::verify_signature`). If a `key` is present, it must be 64 hex letters and its `keySignature` must verify too; a key nobody signed makes the whole certificate invalid (not "a certificate without a key"), and so does the key of a member the admin forgot (`is_forgotten`). Callers: `join_main`, `store_join`, `certify_members`, `refresh_key`, `gossip.cpp`.

#### `member_key(name)` — public
The member public key as this server knows it. First from gossip health (fast, no database); if gossip does not know the name (not started, or unknown), from the certificate in `network_members`. Returns `""` if none, which means "this member still speaks as before member keys".

#### `known_member(name)` — public
True if gossip health contains the name or `network_members` has it. Used by `rooms/network.cpp` before trusting a call.

#### `allowed_address(name, config)` — public
True if `config.insecure_network` (the developer's `ANSEKAI_INSECURE_NETWORK=true`). Otherwise the name must have no `://`, not start with `[`, and its host (before `:`) must have at least two labels (dot-separated), each 1..63 characters of letters/digits/hyphen, not starting or ending with `-`, and at least one label must contain a letter (so a bare IP like `1.2.3.4` is refused). A port after the name is fine. Why: members are known by their own subdomain for good; an IP can change hands.

#### `certify_members(database)` — public
On the main: loops over all rows of `network_members`; if the stored certificate is not valid for the row's name, role and region (with the main's ticket public key) or its key differs from the row's `member_key`, it signs a new one and saves it. If the row is this server, also updates `site_settings.certificate`. Then `site::load`. Called after `admin_setup` and from `start` (so a network from before certificates gets them).

#### `refresh_key(database)` — public
On a node (skips if it is not a node or has no member secret, or no main in `network_members`): posts name, time, proof, its member public key and a signature of it over `keys_text` to the main's `/api/network/key`. A 403 `removed` prints "the main took this server out of the network" and stops. Any other failure returns silently (the main may be down; try again next minute). On success: it filters the removed names and the forgotten keys to those it does not already have; if the gossip key, the network secret or one of the lists changed, it calls `take_key`. If the login of ScyllaDB changed, it saves it (`take_scylla`), reloads the settings and calls `scylla::login_changed`. If the main sent a new certificate that is `certified` for this node (using the region inside the certificate, because a renamed region may not be known to the main yet) and carries this node's own key, it saves the certificate in `site_settings` and in `network_members`. Finally it copies a changed `peerTransport`. Caller: the maintenance loop in `homes.cpp`.

#### `start(database, config)` — public
Run at startup after settings load. It reads the forgotten keys first (`load_forgotten`).
- A main that is set up but has no network (from before networks): makes one in a transaction with `create`.
- If a network exists (any role): repairs and fills missing things — a gossip key if empty; on the main, the ticket signing pair if empty; the member key pair if empty; on the main, its own `member_key` row; region if empty (from `.env` or `Default`); this member's gossip port, status `alive` and region; games with no home get this server as home; and on the main, `certify_members`. Returns.
- If setup is not done and `.env` has a join code (`config.network_key`): reads the code and checks the name (prints a hint and returns on failure: "it waits for its setup"), checks `allowed_address` for the name and the main, joins with `join_main` and, on success, `store_join` and prints `joined network <id> as <name>`. A server that cannot join still starts; the setup page can try again.
Caller: `main.cpp`.

#### `create(database, config, region, takes_games)` — public
Makes a main's network. Must run inside the setup transaction. Picks the name (`own_name`), cleans the region (empty gives `config.region`, then `Default`), makes two Ed25519 pairs (ticket pair, own member pair) and updates `site_settings` `WHERE network_id = ''`: random id, secret, gossip key, region and keys. Signs its own certificate with role `main`, stores it, inserts/updates its row in `network_members` and moves games with an empty home to this server and region. `takes_games` is the answer of the setup. Callers: `start` (old mains) and `site.cpp` (setup of a new main).

#### `setup_node(body, config)` — public
The setup page's "join a network" path. Validates the `code` (400 `invalid_code`), the name (`invalid_name`), that the name and the main are secure (`insecure_name`) and the region (`invalid_region`); makes a member pair; calls `join_main` (returns its error response as is); `store_join` with the request's `language`; if nothing was updated (setup already done) returns 404. On success returns 201 with network id, name, members and `takesGames`: true although the setup said no means that the main is from before that question and opens new games here all the same, the page says so. Caller: `site.cpp`.

#### `is_network_key(text)` — public
True if the text parses as a key, this server has a network id, and the key matches this network's id and secret in constant time. Used by `releases.cpp` to guard release downloads, the only thing the network key opens.

#### `add_routes(router, config)` — public
Registers the eighteen routes (all `Blocking`): `POST /api/network/join`, `POST /api/network/key`, `POST /api/network/rekey`, `POST /api/network/update`, `GET /api/network/databases`, `POST /api/network/lift`, `POST /api/admin/network/lift`, `POST /api/admin/network/remove`, `POST /api/admin/network/update`, `GET /api/admin/network`, `POST /api/admin/network/invite`, `POST /api/admin/network/uninvite`, `POST /api/admin/network/renew`, `GET /api/admin/network/databases`, `POST /api/admin/network/scylla`, `POST /api/admin/network/transport`, `POST /api/admin/network/games`, `POST /api/admin/setup`. The `join` lambda captures `config` by reference, so the config must outlive the router. Caller: `main.cpp`.

### `backend/include/ansekai/network/peers.hpp` — the public face of peers.cpp

Declares `Transport`, `Answer`, `Headers`, `Missed`, `Counts` and the functions below. `Missed` says why a call has no answer: `Unsent` (the member never had all of it, HTTP takes it) or `Unanswered` (it may have run there, so only a call that may run twice goes over HTTP too).

### `backend/src/network/peers.cpp` — the fast road between members

Idea: keep one connection open per member and send many calls through it side by side, instead of making a new HTTPS request each time. A call is exactly the HTTP request it would have been, with its signature and ticket, so the routes can't tell the difference. When anything goes wrong, `call()` says whether the member may have had the call, and the caller makes the normal HTTP call when it is safe.

There are three transports: `Http` (not handled here: `call()` returns empty at once), `Tcp` (one TCP connection, sealed with ChaCha20-Poly1305), and `Quic` (one QUIC connection, each call on its own stream; the client is in `quic_client.cpp`, the server side is in `webtransport/server.cpp`).

TCP wire format. Hello from the caller: magic (`AKP2`), 1 byte name length, name, 8 bytes of time, 16-letter nonce, 64-letter X25519 public key (hex), 128-letter signature (hex). Welcome from the answerer: magic, nonce, 64-letter public key, 128-letter signature. Then frames: 4 bytes size (big-endian), then a sealed block holding a 4-byte call id and the request (or answer) bytes. The send and receive keys are made from the gossip key plus both nonces plus the X25519 shared secret, so someone who only has the gossip key can't read it, and a member can't pretend to be another member. The old format (`AKP1`: only an HMAC of the gossip key) is still in the code but is refused when `readable(1)` is false (today).

On QUIC, TLS seals the bytes and every call starts with a hello of its own: 1 byte name length, name, 128-letter signature (hex). The signature is over the network, the name and a secret that only the two ends of this TLS connection can export, so it works on no other connection.

#### Constants
- `kMagic` = `"AKP1"`: old hello (gossip key only).
- `kSignedMagic` = `"AKP2"`: signed hello with key exchange.
- `kNonceSize` = 16, `kMacSize` = 32 (so the hex MAC is 64 letters), `kExchangeSize` = 64, `kSignatureSize` = 128.
- `kMaxFrame` = 32 MiB: biggest frame (a call may carry panel files).
- `kHandshakeLife` = 60 seconds: how far the hello's time may differ from now.
- `kConnectTimeout` = 3 seconds: connect and hello timeout.
- `kRestAfterFailure` = 10 seconds: a member that failed is skipped (HTTP used) for this long.
- `kServerThreads` = 8, `kServerQueue` = 4096: the pool that runs incoming calls. `kThreadsOfMember` = 6: threads one member has at once, and a quarter of the queue is for one member.
- `kHelloLife` = 5 seconds: a connection that has not said hello is closed.
- `kMaxStrangers` = 256: most connections that have not yet finished the hello; more are dropped at accept.
- `kMaxOfMember` = 16: connections one member has at once, a normal one has one or two.
- `kMaxUnread` = 64 MiB: answers a member doesn't read, past them its connection closes.

#### `current_transport` (private atomic)
The transport of the network, starts as `Tcp`. `site::load` sets it from `peer_transport` in settings.

#### `struct Counter` and `counters` (private)
Atomic `calls`, `fell_back` and `micros` for each transport (array of 3, index = enum value).

#### `put_u32`, `take_u32`, `put_text`, `take_text` (private)
The tiny binary helpers. `put_u32` appends 4 bytes big-endian. `take_u32` reads 4 bytes and moves the position; it returns false if fewer than 4 remain. `put_text` writes a 4-byte length plus the bytes. `take_text` reads it back and refuses a length bigger than what is left. Example: `put_text(out, "GET")` appends `00 00 00 03 'G' 'E' 'T'`.

#### `direction_key(gossip_key, label, nonces)` (private)
HMAC-SHA256 with the gossip key over `label + nonces`, then turns the hex into 32 raw bytes. Different labels (`peer-request`, `peer-answer`) give different keys for each direction, so one direction's traffic can't be replayed in the other.

#### `nonce_of(counter)` (private)
Builds a cipher nonce (size `link::kNonceSize`) of zeros with the counter in the last 8 bytes. Each direction counts frames from 0, so a nonce is never reused and a frame dropped or reordered breaks decryption.

#### `now_seconds()` (private)
Unix time in seconds.

#### `hello_mac`, `welcome_mac` (private)
HMACs of the old (format 1) hello and welcome, over the gossip key. Used only by the old path.

#### `signed_hello`, `signed_welcome` (private)
Build the exact text each side signs. The hello text has the network id, the caller's name, time, nonce and its exchange key. The welcome text has the network id, the answerer's name, both nonces and both exchange keys, so nobody in the middle can swap a key.

#### `known_key(member)` (private)
The member's public signing key from gossip health only (never the database, because the event loop must not wait for the database). `""` if unknown.

#### `peer_address(member, transport)` (private)
Where to send: the host from the member's name (scheme, path and port stripped; `[ipv6]` handled) and the peer port that gossip heard. Empty if gossip does not know the member, its port is 0, or its status is `dead`. Empty for QUIC too when the member speaks a format below `kNamedFormat` (3): it doesn't know the hello a QUIC call begins with and gets HTTP.

#### `encode_request(method, target, headers, body, content_type)` — namespace `peers`, not in the header
Packs a request: method, target (path with query), content type, header count, each header, body.

#### `encode_answer(response)`
Packs status (4 bytes), content type, body.

#### `decode_answer(data)`
The reverse; returns empty if the bytes are short or broken.

#### `struct Taken`, `take_request(data, peer, taken)`, `run_request(router, request)`
`take_request` decodes the bytes of a call into a `Taken`, which owns the texts its `request` points to. False for a bad shape or more than 64 headers. It adds `Content-Type` and `Content-Length` headers, splits the target at `?`, sets `request.secure = true` (it came sealed or over QUIC) and `request.peer` to the caller's IP. `run_request` runs it through the router like the HTTP server would. If the route is a `Stream` route it returns 501 `peer_unsupported` (the caller then uses HTTP). Otherwise `router.handle`. It runs on a pool thread for TCP, so routes may use the database. Used by `answer_request`.

#### Sockets
Every wait on a socket of this file is in `sockets.cpp`, with a time it ends at.

#### `class TcpLink` (private)
The client side of one TCP connection to one member. Many threads can call it at once; one reader thread reads the answers.
- Constructor takes member name, host and port. The destructor closes, joins the reader thread and only then closes the descriptor: a thread that still writes holds the link, and the number of a closed socket may belong to another one.
- `open(until)`: needs a gossip key. Connecting and the whole hello have until then, 3 seconds at most, one byte at a time doesn't make it longer. It "signs" (uses format AKP2) only if this server has a member private key, knows the other member's key from gossip, and its own certificate carries its own public key. Without that it refuses unless `readable(1)` (false today), meaning the call goes to HTTP. The name length is written in one byte, so a node name longer than 255 characters makes `open()` fail. It sends the hello, reads the welcome of fixed length, checks the magic, then verifies the other side's signature over `signed_welcome` with the other member's key; failures close the link. It then derives `send_key_` and `receive_key_`, marks the link open and starts the reader thread. Returns true on success.
- `alive()`: reads the atomic `open_` flag without a lock.
- `call(request, until)`: takes `writing_` (a timed mutex: the ones behind a slow writer wait only as long as their own call may take), gives the call an id and stores its promise in `waiting_` under `mutex_`, seals `id + request` with ChaCha20-Poly1305 and the next send counter, and writes the frame with `sockets::write_all`. A frame that didn't go out whole ends the link and the call is `Unsent`. Then it waits for the answer until the same time; without one the call is `Unanswered`.
- `close()`: takes `mutex_` and calls `fail_locked`.
- `fail_locked()` (private): marks closed, `shutdown`s the socket (which wakes the reader and a writer), and ends every waiting call.
- `read_answers()` (private, reader thread): loops reading frames. A size over 32 MiB, a read error, a failed decryption or a bad id ends the loop. For a known id it sets the promise with the decoded answer. After the loop it closes the link.
- Two locks, always in this order: `writing_` for the counter and the bytes that go out, `mutex_` for who waits. Nobody holds `mutex_` while the network is slow, so answers come in while a write hangs.

#### `struct Links` and `links()` (private)
One global object with a mutex and three maps: TCP links, QUIC clients, and "resting until" times per member.

#### `tcp_link(member, host, port, until)` (private)
Under the lock: if the member is resting, return null; if a live link exists, return it; else make a new `TcpLink` and put it in the map. Outside the lock it lets the old link go and calls `open(until)` (slow operations that must not hold the lock). If open fails, the member rests for 10 seconds and this link leaves the map. Two threads may open at once; both work, and the later one stays in the map.

#### `signed_quic(network, name, secret)` (private)
The text a member signs over QUIC: `peer-quic`, the network id, its name and the SHA-256 of the secret of the connection.

#### `quic_hello(secret)` (private)
Makes the start of the calls of this server: the size of its name, the name and `sign(member_private, signed_quic(...))`. Empty when it has no member key, no name or one above 255 bytes; the client then gives up and the calls go over HTTP. It is the `Hello` of every `quic::Client`.

#### `quic_link(member, host, port)` (private)
Same idea for QUIC, but it only creates the `quic::Client` object (it connects on its own). The client checks the certificate only if the member's URL starts with `https://`.

#### `let_go(member, rests)` (private)
Takes the TCP and QUIC links of a member out of the map, and marks it as resting for 10 seconds when `rests` is true. The links end after the lock is free: a client that ends waits for its thread, and the calls to other members don't wait along.

#### `struct Incoming` (private)
One accepted TCP connection on the server side: the stream, the peer IP, the name of the `member` once it said hello and the `key` it signed with, the unparsed bytes `pending`, when it opened, whether the hello is done, the two keys and two counters.

#### `struct TcpServer` (private)
Holds the event loop, the router, a thread pool (8 threads, queue 4096, at most 1024 waiting jobs and 6 threads for one member) and a map of connections by id. Only the loop thread touches `connections`.

#### `send_frame(server, id, plain)` (private)
Seals and writes one frame to a connection (on the loop thread). If the connection is gone it returns. If a buffer can't be allocated, or more than `kMaxUnread` bytes wait for a member that doesn't read, it erases the connection.

#### `take_hello(server, id, connection)` (private)
Parses the hello bytes collected so far. It waits for more bytes if incomplete (returns true). A false return means "close this connection". Rules: the signed magic is required unless `readable(1)`; a gossip key must exist; the time must be within 60 seconds; for the signed hello the caller's key must be known from gossip and its signature over `signed_hello` must verify and a key exchange must work. It answers with a signed welcome and derives the keys (note the directions are swapped on the server). For the old hello it requires that the member has no key (a member with a key may not use the weak hello) and a correct MAC. A member that has `kMaxOfMember` connections already gets no other one. On success it removes the hello bytes from `pending`, keeps the name in `member` and the key in `key`, sets `ready` and writes the welcome. The `id` parameter is unused.

#### `take_frames(server, id, connection)` (private)
Reads as many complete frames as `pending` holds. Too large a size returns false. Each frame is decrypted with the next receive counter; a failure to decrypt or a missing id returns false (close). The request then goes to the thread pool, in the lane of its member; the worker builds the answer with `answer_request` and posts the sealed answer back to the loop thread with `loop.post`. If the pool is full, it sends `busy_response` at once and returns false if the connection vanished.

#### `answer_request(router, request, peer)` — public
`take_request`, `run_request`, then `encode_answer`; bytes that are no request give 400 `bad_request`. Empty when the response is `unheard`: the caller sends nothing then. An answer that doesn't fit `kMaxFrame` with the 64 bytes that go along (the number of the call and the tag) becomes 507 `answer_too_large`: the other side takes no more, a bigger frame would end the connection and every call on it. Called by `take_frames` and by the QUIC server in `webtransport/server.cpp`.

#### `busy_answer(router, request, peer)` — public
The encoded `busy_response` for a call the full pool doesn't take. Empty when `router.unheard` says that its member had better hear nothing.

#### `serve_quic(address, port, certificate, key, router)` — public
Starts a `webtransport::Server` with `rooms = false`, `peers = &router` and a `member` check, and runs it on the calling thread (blocks forever). `member` looks the key of the name up in gossip (`known_key`) and verifies the signature over `signed_quic`; it returns that key, a name without a known key or a wrong signature gets an empty text. `member_keys` gives the key every member has now, with it the server closes the connections of members that were taken out or changed their key. Called from a thread in `main.cpp`.

#### `name_of(transport)` / `transport_from(name)` — public
Convert between the enum and `"http"`, `"tcp"`, `"quic"`. `transport_from` returns empty for anything else; it is used to validate admin input and answers of the main.

#### `transport()` / `set_transport(transport)` — public
Read and write the atomic current transport.

#### `counts(transport)` — public
Returns calls, fell-back calls and average microseconds (`micros / calls`, or 0 if no calls). Note: `micros` is only added for calls that succeeded, but it is divided by all calls, so failed calls pull the average down.

#### `drop(member)` — public
Lets the links to a member go without a rest. `network.cpp` calls it when a member was taken out or forgotten.

#### `call(member, method, target, headers, body, content_type, timeout = 15 s)` — public
Returns `std::expected<Answer, Missed>`. If the transport is `Http` it counts a call and returns `Unsent`. Otherwise: look up the address (none: count a fall back, `Unsent`); encode the request; get a TCP link (or QUIC client) and send. The timeout is one time for everything: finding the member, connecting, waiting for the link, writing and the answer. An answer that is 501 with `peer_unsupported` in the body is a fall back and `Unsent`; without an answer it counts a fall back, lets the links go and the member rests. A call that finds the member resting doesn't make the rest longer, so a busy member comes back to the transport after ten seconds. On success it adds the elapsed time. Callers: `homes::call_member` (`homes.cpp`) and `rooms/network.cpp`.

#### `serve_tcp(address, port, router)` — public
Runs a Tsunagi event loop (1024 entries, 1024 buffers of 16 KiB) on the calling thread (blocks). It listens, and for each accepted connection: refuses it if 256 or more connections have not said hello; makes an `Incoming` with the peer IP; on received bytes appends them to `pending` (closing on EOF, error, or more than 32 MiB + 8), then runs `take_hello` or `take_frames`. Each accepted socket gets `sockets::watch`. A one-second timer closes connections that did not complete the hello in 5 seconds, and the ones of a member that gossip no longer knows or that signs with another key now. Prints `members call on tcp <address>:<port>`. Caller: `main.cpp` in a thread, only when `config.peer_port` is not 0 (the same rule for `serve_quic`; 0 leaves members on HTTP only).

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `protocol::kOldest` / `kNewest` | 2 / 3 | range of server-to-server formats this build reads |
| `protocol::kHeader` | `X-Ansekai-Protocol` | header carrying a call's format |
| `kKeyPrefix` | `ansekai-net:` | start of a network key |
| `kInvitePrefix` / `kInviteBytes` | `ansekai-join:` / 32 | start of a join code / random bytes of its secret |
| `kInviteLife` / `kMaxInvites` | 1 hour / 20 | how long a code is good / codes open at once |
| `kMaxLogin` | 200 | letters of the user or password of ScyllaDB |
| `kIdBytes` / `kSecretBytes` / `kGossipKeyBytes` / `kMemberSecretBytes` | 6 / 24 / 32 / 32 | random bytes of id, secret, gossip key, member secret (hex is twice that) |
| `kTicketKeySize` | 64 | hex letters of an Ed25519 public key |
| `kMaxRegion` / `kMaxName` | 40 / 253 | longest region / name |
| `kMaxProofAge` | 60 s | how old the question for the keys may be |
| `kTimeoutSeconds` | 10 | curl timeout of `post_json` |
| `kCertificatePrefix` | `ansekai-member` | first line of the signed certificate text |
| `kDefaultRegion` | `Default` | region when none is given |
| `kMagic` / `kSignedMagic` | `AKP1` / `AKP2` | old / signed TCP hello |
| `kMaxFrame` | 32 MiB | biggest TCP frame |
| `kHandshakeLife` | 60 s | allowed clock difference in a hello |
| `kConnectTimeout` | 3 s | connect and hello wait |
| `kRestAfterFailure` | 10 s | a failed member gets HTTP for this long |
| `kServerThreads` / `kServerQueue` | 8 / 4096 | pool for incoming TCP calls |
| `kThreadsOfMember` | 6 | threads one member has at once, with a quarter of the queue |
| `kHelloLife` | 5 s | hello deadline |
| `kMaxStrangers` | 256 | connections without hello |
| `kMaxOfMember` / `kMaxUnread` | 16 / 64 MiB | connections of one member / answers it may leave unread |
| `kLookupTimeout` / `kKeepAddress` | 3 s / 10 min | name server time of `write_members` / how long an old address stays open |
| `kKeepAnswered` | 24 h | an address it answered from stays open |
| `kMaxAnswered` / `kMaxAddresses` | 4 / 8 | of one member, remembered / of its name in the file |
| default call timeout of `peers::call` | 15 s | when the caller gives none |
| Config fields used | `members_path`, `node_name`, `public_url`, `region`, `network_key`, `gossip_port`, `insecure_network`, `release_state_path`, `peer_port`, `gossip_address`, `tls_certificate`, `tls_key` | see the config module |
| Settings columns used | `setup_done`, `role`, `network_id`, `network_secret`, `node_name`, `gossip_key`, `region`, `ticket_private`, `ticket_public`, `certificate`, `member_secret`, `member_private`, `member_public`, `peer_transport`, `scylla_user`, `scylla_password`, `language`, `public`, `landing` | in `site_settings` | (`network_secret`, `gossip_key`, `ticket_private`, `member_secret`, `member_private` and `scylla_password` are written with `site::secrets::seal` in `network.cpp` and opened by `site::load`; the `secret` of `network_members` is sealed the same way on the main; see the site guide.)
| Tables used | `network_members`, `network_removed`, `network_forgotten`, `network_invites`, `games` | |

## Things that bite

- The comment above `admin_update` about taking a member out is a leftover from `admin_remove`; do not trust it.
- Never use `==` to compare secrets; use `same` (network.cpp) or `auth::same_text` (peers.cpp).
- `join` answers only on the main, a node says 404 `not_the_main`.
- Using up a code and inserting the member are one transaction in `join`. Keep them together: a join that fails must leave the code good, and one code must never make two members.
- The key in the code is the root of trust of a new member. Nothing of the answer counts before `join_main` compared the ticket key with it.
- `store_join` and `take_key` use a `Transaction` object; if you return before `commit()`, it rolls back. `site::load(database)` must be called after changing `site_settings`, or the cached settings stay old (and `peers::set_transport` is not updated).
- `read_release` runs once at the start: before it `software()` gives the version without a release.
- `sending()` copies the whole gossip health map every time; do not call it in a tight loop.
- Anything the Tsunagi loop does (`take_hello`, `take_frames`, `send_frame`) must never touch the database; that is why `known_key` reads gossip only. Routes run on the pool thread, which may use the database.
- In `TcpLink::call`, the frame is sealed and written under `writing_`, which also guards the counter. Sealing and writing must stay together, or frames get the wrong nonce and the link dies. Take `writing_` before `mutex_`, and never write while holding `mutex_`.
- The hello's key rules are asymmetric: a member that has a key MUST use the signed hello; the old hello is refused for it. Today the old hello is refused for everyone since `readable(1)` is false.
- `call()` with `Transport::Http` always returns `Unsent`; the HTTP part is in the caller.
- A call that is `Unanswered` may have run on the other side. Send it again only when that does no harm.
- A streaming route over TCP/QUIC returns 501 `peer_unsupported`; callers must fall back to HTTP.
- `admin_remove` and `admin_renew` make both the gossip key and the network secret new; a node that is offline learns them later through `refresh_key`, and releases are asked with the new network key from then on.
- `take_scylla` only writes the row. Call `site::load` and `scylla::login_changed` after it, or the server goes on with the old login.
- `allowed_address` refuses IP addresses unless `insecure_network` is true; a test setup on `127.0.0.1` needs `ANSEKAI_INSECURE_NETWORK=true`.
- `write_members` asks the name server for every member at once and waits 3 seconds at most. It runs in the maintenance loop, not on a request path.
- `members_json` uses `std::stoi` on `gossip_port`; the column is an integer so this is safe.

## How to change it

1. **Add a new member-to-member route** (for example `/api/network/ping`): write a handler in the anonymous namespace of `network.cpp`. Copy the ticket check from `node_rekey` (`homes::read_ticket`, `user == "-"`, `game == "-"`) so only members can call it. Register it in `add_routes` with `RouteMode::Blocking`. Call it from another member with `homes::call_member(...)`, which uses `peers::call` and falls back to HTTP by itself.
2. **Add a new admin action**: handler in `network.cpp` that starts with `if (!site::admin_of(request)) return error_response(404, "not_found");`, then register `POST /api/admin/network/<action>` in `add_routes`. If it changes keys, finish with `site::load(database)` and `push_keys(database)`.
3. **Add a new transport**: add a value to `Transport` in `peers.hpp`, extend `name_of`, `transport_from` and the loop in `transports_json` (network.cpp), grow the `counters` array in `peers.cpp`, and add a branch in `peers::call`. Update the admin page's choice list and the validation in `admin_transport`.
4. **Change the protocol format** (two-release rule): in release one, raise `kNewest` only (this build reads the new format, `sending()` still gives the old one while any member reports a lower `newest`). In release two, raise `kOldest` only when you want to stop reading the old format. Guard old code paths with `protocol::readable(old_number)`, as `take_hello` does. Gossip (`gossip.cpp`) and `site.cpp` also check formats.
5. **Add a field to the certificate**: change `certify` and `certified` together, keep the old signed text unchanged (older builds verify the first signature), and sign the new field with a new second-level signature as `keySignature` does. Then update `certify_members` so old cards are re-signed.
