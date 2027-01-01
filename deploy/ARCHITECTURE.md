# deploy — architecture

This file explains how `Ansekai/deploy` is built: the parts, how they talk, where state lives, how it fails and how to change it. Per-function detail is in [part-1](../guide/en/deploy/part-1.md). The module index is [README](../guide/en/deploy/README.md). How a human runs it is in [README.md](README.md).

Words: **Ansekai** is the game backend (C++ server plus Next.js site and panel). **Tsunagi** is the io_uring network engine under it, **Kura** the object store, **Docs** the docs site. **main** is the first server of a network (builds and signs releases), a **node** is any other server. A **room** is a running game session. A **manifest** is a signed JSON that names a release package.

## 1. The parts

| Part | Files | Runs where | Job |
| --- | --- | --- | --- |
| Installer | `push.sh`, `install.sh`, `uninstall.sh` | owner's computer (push), server (rest) | Put the system on a server, remove it |
| Release tool | `release.sh` | main and nodes | Build, sign, verify, apply, drain, rollback, fetch |
| Key tool | `release-keys.sh` | owner's computer only | Root key, signed list of release keys |
| Paper tool | `paper.sh` | owner's computer only | The paper of a main that comes back out of a copy, signed with the root key ([office](../backend/src/office/ARCHITECTURE.md)) |
| Copy tool | `restore.sh`, `age.sha256` | owner's computer only | The two backup keys, who keeps whose locked copies, opening one to prove it, bringing a server back out of one, moving one that lives |
| Its half on a server | `scripts/restore-here.sh` | a new machine, and the old one of a server that moves | Brought there by `restore.sh` and called by it alone: fills an empty machine, takes a server off one |
| Roll-out | `ship.sh` | main | Push a release to other servers |
| Timers | `scripts/backup.sh`, `copies.py`, `firewall.sh`, `os-check.sh`, `sync-certs.sh` | every server | Backup with its locked copy, copies of other servers, member ports, update counter, certificate copy |
| Migrations | `scripts/migrate.sh` | every server | The database for a release before anything switches to it |
| Units | `systemd/*` | every server | Services, timers, path |
| Templates | `Caddyfile.template`, `Caddyfile.docs.template`, `ansekai.env.template`, `errors/502.html`, `guard/guard.nft.template`, `guard/sysctl.conf` | filled in by `install.sh` | Config files |
| Test | `test/run.sh`, `test/way-back.sh`, `test/stub/*` | a developer machine with docker | End-to-end test |
| Watcher | `watch/worker.js`, `worker.test.mjs`, `wrangler.toml` | Cloudflare | Alerts when a server is down |
| Mails of games | `ses.sh` | AWS CloudShell, once | Makes what the addresses for games need in Amazon SES, and a key for the main that can do nothing else |

Units (all copied by `install.sh` into `/etc/systemd/system`):

| Unit | What it does |
| --- | --- |
| `ansekai-backend.service` | The server, user `ansekai`, `Restart=always` but not after 78 (it lives on another machine now), `WatchdogSec=60`, `LimitNOFILE=1048576`, `ProtectSystem=strict`, writes only `/var/lib/ansekai`. Loads `ansekai.env` and (optional) `tls.env`. |
| `ansekai-panel.service`, `ansekai-docs.service` | Next.js sites as the users `ansekai-web` and `ansekai-docs`; `InaccessiblePaths` hides `/etc/ansekai`, `/var/lib/ansekai`, `/var/lib/ansekai-release`. |
| `ansekai-guard.service` | Loads `/etc/ansekai/guard.nft` (table `inet ansekai_guard`) before the network and the server; deletes the table on stop. |
| `ansekai-release-check.service` | Runs `ansekai-release update --boot` before backend/panel/docs: it clears what the time before left and starts one of the two units below, nothing is put in place. `PartOf` the backend; failure is ignored (`-`), 2 min timeout. |
| `ansekai-release-confirm.service` | `ansekai-release confirm --started` after backend/panel/docs: the health check of a release a start found unchecked, then the look of the unit below. `ansekai-release-check` starts it, and a check that ended because the machine lacked its disk or its database (`later`); it tries again every minute then. |
| `ansekai-release-take.path` / `.service` | The path unit waits for `/var/lib/ansekai/update/take.json`; the service runs `ansekai-release take` with no timeout. `ansekai-release-check` starts the service as well: without a `take.json` it looks for the release the main approved. |
| `ansekai-certs.timer` / `.service` | `ansekai-sync-certs` 5 min after boot, then hourly; a run ends after 2 min at most. |
| `ansekai-backup.timer` / `.service` | `ansekai-backup` at 04:00 plus up to 30 min that are the same every night (`FixedRandomDelay=true`), `Persistent=true`. |
| `ansekai-copies.timer` / `.service` | `ansekai-copies` 10 min after boot, then hourly plus up to 5 min. Root without capabilities, it writes only `/var/backups` (not the backups of this server) and `/var/lib/ansekai-release`. |
| `ansekai-firewall.timer` / `.service` | `ansekai-firewall` 1 min after boot, then every minute; a run ends after 1 min at most. |
| `ansekai-os-check.timer` / `.service` | `ansekai-os-check` 10 min after boot, then every 6 hours; a run ends after 10 min at most. |

The units of the server, of the pages and of releases don't start while `/etc/ansekai/restoring` or `/etc/ansekai/moved` is there, see 3.8.

The Caddy unit comes from the Caddy package, not from this folder.

## 2. How the parts talk

```
 owner's computer
   release-keys.sh  --(root.pub by scp, key list + .sig)-->  main /etc/ansekai
   push.sh --rsync + ssh--> server: install.sh (source mode)

 main
   install.sh --release
      release.sh build  --podman--> container (debian:13): install.sh --build-only
      release.sh sign_manifest  -> /opt/ansekai/releases/{ansekai-<t>.tar.gz, release-N.json(.sig), built.json}
      release.sh drain / apply / confirm (-> latest.json, or back)
   ship.sh --scp+ssh--> node: release.sh verify (main's copy) -> systemd-run release.sh install

 node (self service)
   ansekai-release-take, by its path unit (the main asks) or by ansekai-release-check (after a start)
      release.sh update -> find_release -> ask main, then up to 8 members
                              GET <url>/api/network/release?want=approved|latest   (header X-Ansekai-Network-Key)
                              GET <url>/api/network/release/package?name=...
      -> verify -> drain -> install_release -> install.sh --package -> confirm

 AWS CloudShell, an admin of the AWS account
   ses.sh --aws--> SES (domain, configuration set), SNS topic, SQS queue, IAM user with a key
          --six lines, by hand--> main /etc/ansekai/ansekai.env

 server (C++) of the main  --HTTPS, signed-->  SES (the mails), SQS (what became of them)

 server (C++)  <--files in /var/lib/ansekai/update-->  release.sh
   request.json (root writes: drain deadline)   status.json (server writes: rooms, at, deadline)
   take.json (server writes: take a release)    take-state.json (root writes: progress)
```

The docs read their pages through a door of Caddy on `127.0.0.1:3002`: it lets only `GET /api/docs` and `/api/docs/page` through and adds the frontend secret, so the docs name their visitors without holding it.

The server and the scripts talk only through files and through the two HTTP routes. The server is `ansekai` user, the scripts are root, so every file the server can touch is treated as untrusted by root code (see section 6).

## 3. Main data flows

### 3.1 First install (source mode)

```
push.sh -> rsync (with excludes) -> /opt/ansekai/src
install.sh: options -> checks (root, ports, OS, kernel 6.0+, OpenSSL 3.5+)
  -> apt, Caddy, clang -> build_library x3 (nghttp3, ngtcp2, cassandra) -> Node.js in a folder of its version
  -> users, folders, PostgreSQL role + db -> ansekai.env (setup code), panel.env, docs.env
  -> build_code (server, panel, docs) -> units, guard, timers
  -> Caddyfile -> ufw -> sync-certs (36 x 5 s) -> restart services -> prints the setup code until the setup is done
```

### 3.2 Release on the main

```
install.sh --release
  apt (what a cut left first), Node.js beside the one that runs
  release.sh build   (container builds; pack; sign_manifest: sequence = last_sequence + 1; built.json)
  lock, verify, ansekai-release and its units (from here on a cut meets a start that knows what to do); a package brings them before apt
  release.sh drain   (request.json -> wait for status.json rooms=0)
  lock of the install, database role
  release.sh apply <manifest> no   (verify -> unpack -> migrate.sh -> from, trying, previous -> switch node and current symlinks)
  release.sh system changes -> settings, release tool, units, scripts, Caddy, firewall -> release.sh system done
  restart -> release.sh confirm
     healthy: answered in its folder, trying goes, latest.json leads to the release: the rollout starts
     not:     failed in its folder, go_back (previous, else an older one that answered, each on trial; went-back), the nodes never see it
              knows_its_number: a main that came back out of a copy, or that another machine took the place of, goes to no release from before 220_office.sql
              not_elsewhere: the server ended with 78, it runs on another machine now: nothing goes back
              hand_back: a release from before 216_usage_told.sql gets the use of the main under no name, with the server stopped
  stopped in between: abandon (trap), or the next start confirms and installs once more what isn't whole
```

### 3.3 Roll-out by `ship.sh` (push)

```
canary server -> ok? -> waves of N (default 5, parallel) -> next wave only if all ok
per server: mktemp -d there -> scp 7 files -> remote script: verify with the MAIN's release.sh
            -> unpack deploy/ only -> systemd-run ansekai-ship: release.sh install ...
            -> watch ship.exit every 15 s
```

### 3.4 Pull by a node

`find_release` reads the network id, secret and role from the `site_settings` table (through `network`, using the server's own database role); a secret the server locked (`enc1:`) is opened by `unlock` with `$ETC/secret.key` and `python3-cryptography`, which install.sh puts on every server. Only role `node` goes on. It asks the main first, then up to 8 members ordered by `last_seen`. A name that is no address (`url_of`) is left out, and so is an answer whose signatures don't hold (`holds`); of the others the highest sequence counts. A start asks for the `approved` release: the main gives the one whose canary ran it long enough, or answers 404, and then nobody else is asked; members give theirs only when most of the network runs it. An install that the main or an admin asked for gets the `latest`. An `ansekai-release` up to 1.18 doesn't say what it wants and takes only the files of a release when it starts: the main gives it one only in the five minutes after it asked a node of its rollout, and members give it none. It takes a newer key list first, downloads the package if missing, asks the next member when one gives something else than the package the manifest names, then `verify`.

### 3.5 Watching

Cloudflare cron every minute -> `watch()` -> `check` each server (3 tries, 20 s apart) -> compare with KV `state` -> `send` to Telegram, Discord, email -> write KV only if changed.

### 3.6 Addresses for games (`ses.sh`)

```
bash ses.sh <domain> [region] [--new-key]
  domain in SES, mail.<domain> as its sender domain -> the DNS records, printed until both say SUCCESS
  configuration set (sending on, the suppression list of Amazon off)
  topic -> queue; the set tells the topic of BOUNCE, COMPLAINT and REJECT
  user with a policy for this domain and region -> a key, when it has none or with --new-key
  -> what Amazon allows in a day and in a second -> the six ANSEKAI_SES_ lines for the main
```

Every step looks first and makes only what is missing, so the script can run again at any time. The names of all it makes beside the domain begin with `ansekai-games`. The suppression list of Amazon is off for this set because the server keeps its own list of mailboxes that came back: the other one would swallow the code of a player, and nobody would hear of it. What the server does with the addresses is in the [architecture of game_mail](../backend/src/game_mail/ARCHITECTURE.md).

### 3.7 A locked copy leaves a server

```
owner's computer: restore.sh keys --ssh--> every server of the list and the new ones: ansekai-copies who, then ansekai-copies set
                                            backup.pub (what locks), copy-takes (whose copies, their sign keys, addresses that ring)
every night, ansekai-backup (root)
  pg_dump -> /var/backups/ansekai/ansekai-<date>.dump      without the rows of office.log_*, the log of changes stays on its server
  with backup.pub: ansekai-copies pack: GET 127.0.0.1/objects, /objects/bytes (a token of root, only for this run)
     -> what is new goes into /var/backups/ansekai-out/packs/<sha256>, which file lies where into /var/backups/ansekai/files.index.gz
  tar of copy.json, the dump, etc/ (the settings), certificates.tar, files.index.gz -> age, for every key in backup.pub
     -> /var/backups/ansekai-out/<number>.age, <number>.files (its packs), <number>.json (server, number, size, sha256, the hash of .files), <number>.json.sig (Ed25519, backup-sign.key)
every hour, ansekai-copies (root) on a server that keeps copies, for each line of copy-takes
  GET <server>/api/network/copies          the labels with their signatures      (header X-Ansekai-Network-Key)
  signature -> name, number, size, keys -> room -> GET .../copies/files?number=... , .../copies/file?number=... -> size and sha256 -> its name
  the packs that aren't here yet           GET .../copies/pack?name=<sha256>
  old ones leave by their age -> copies.json for the alerts -> the address that rings
owner's computer: restore.sh list, restore.sh try --ssh--> ansekai-copies list, give, give-files, give-packs -> age -d -> PostgreSQL without a network
```

**Files of players** never change, so each is locked once and stays where it is. A pack is up to 32 MB of them behind each other, every part of a file under an AES key of its own; a file may begin in one pack and end in the next one. The index says where each part lies and has its key, and the index is only in root's folder and in the locked copy. So a pack alone is noise: who keeps it learns neither names nor sizes nor how many files there are, and the last pack of a night is filled up to a whole megabyte. A deleted file isn't in the next index. Its bytes may stay in a pack for a while, but the key is gone with the last copy that had it, after 4 weeks at most. A pack that is more than half empty is dissolved with the next new files, its parts get other keys on the way: nobody can see in two packs that they hold the same file. So each night the last pack travels again, 16 MB at most, and what is new. The list of `GET /objects` says whose each file is. In the four weeks its copies are kept an account gets in what it has and a tenth of the room (`may_write`, kept in `files.accounts.json`), and a server that keeps packs takes those that fit: who writes everything anew each day fills the room for nobody else.

The store has room for one program, the server. That is why root asks the server for the bytes (`backend/src/storage/objects.cpp`) and doesn't open the store. `ansekai --objects` gives them without a server, for the last copy of one that was stopped to be moved. A lock on the folder keeps a second program out.

The number of a copy is the second it was made in. It only goes up, and one that is ahead of the clock of the taker isn't taken. That is what the age of a copy is counted with, so nobody who sends copies can move an older one out of its day or its week.

A server on a release from before this has no `ansekai-copies`: `restore.sh keys` says so and changes nothing. A server that went back to such a release answers 404 and rings, its copies stay where they are. One that went back to a release that gives no files of players (no `224_life.sql`) makes its copies without a word of them: a list nobody can fetch would keep the whole copy from being taken.

### 3.8 A server comes back, or moves

```
restore.sh main|node                                        restore.sh move
  the copies, their signatures                                a copy of the living server
  is the machine empty and good, is the old one off           the same looks at the machine
  open the copy in memory: settings anew from known names     the same, without the database
  the newest release of a living server, checked with root.pub, its package over this computer. Move: the one the old machine runs, and the
  newest list of release keys of all servers
  main: paper.sh signs the number with the root key
      --ssh--> restore-here.sh begin, package, packs          (the server runs on)
               work install                                   work install
                                                            old machine: work leave = drain, /etc/ansekai/moved, stop,
                                                               ansekai --objects + ansekai-backup, one last copy
                                                            the last copy --> begin, packs
               work finish: settings, database beside the empty one and then in its place, files (ansekai-copies unpack | ansekai --put-objects),
                            ansekai --after-restore, life, /etc/ansekai/restoring goes, start, health
  DNS, the certificate, node --sign-out: a code of the main (join), do the others hear it, whose copies it keeps, its first copy
```

- **`/etc/ansekai/restoring`** (`root`, open to the group `ansekai` only for `restore.json` and the paper) is there from the first byte until everything is in place. `restore.json` in it names the run (`id`), so a step of another run, or on the wrong machine, changes nothing. While it is there `install.sh` installs and starts nothing, no unit starts, `ansekai-backup` makes no copy, and the program itself ends with 78.
- **`/etc/ansekai/moved`** does the same on the machine a server left. It comes before the server is stopped and goes only with `restore-here.sh stay`, so there is no moment in which a restart brings the old one up beside the new one. What `leave` can't finish it undoes (`came_to_nothing`): the server runs again and nothing was moved. It doesn't pass that point while nobody looks on (`watched`, `PATIENCE`): only the computer of the owner can bring the last copy over, and while it sleeps the server would stand still for nobody. `halt` ends a `leave` that waits for rooms, so nothing of a move that was taken back happens later.
- **A step may be cut anywhere.** `begin` replaces the folder whole, the package and each pack count once their hash fits, the database gets its name last, `--put-objects` skips what is there, and `restored.json` says that only the start is left. The work runs as the unit `ansekai-moving`, a lost SSH doesn't stop it.
- **A later life.** Each time a server comes to a machine, `site_settings.life` gets the second of it. A server asks its own name for its life once a minute and at its start (`backend/src/network/life.cpp`): a later one, signed with the key both machines have, makes it stop. That is for the old machine nobody could reach when the server was brought back.

## 4. State and where it lives

| State | Where | Owner / mode | Written by |
| --- | --- | --- | --- |
| Install options | `/etc/ansekai/install.conf` | root | `install.sh` (not remembered: `take_ports`, `now`, `update_caddy`, `mode`, `manifest`) |
| Server settings, secrets | `/etc/ansekai/ansekai.env` | `root:ansekai` 640 | `install.sh` from template; `set_env` only edits its own keys. `ANSEKAI_SETUP_TOKEN` is made once for a server that waits for its setup |
| Secret key | `/etc/ansekai/secret.key` | `root:ansekai` 640 | `install.sh` (`openssl rand -hex 32`, an existing one stays); read by `site::secrets::configure`; never keep it beside a plain backup of the database, a backup that leaks with its key gives both; in a locked copy they lie together |
| Panel/docs settings | `/etc/ansekai/panel.env`, `docs.env` | `root:root` 600 | `install.sh`, every run |
| Certificate | `/etc/ansekai/tls/{cert,key}.pem`, `tls.env` | `root:ansekai` 640 | `sync-certs.sh` |
| Root public key, key list | `/etc/ansekai/root.pub`, `release-keys-<n>.json(.sig)`, `release-keys.json(.sig)` lead to it | root | by hand, `release.sh keys` |
| Release key pair, sequence | `/etc/ansekai/release.key`, `release.pub`, `release.sequence` | root (main only) | `release_key`, `sign_manifest` |
| Highest seen sequences | `/var/lib/ansekai-release/{release,keys,previous,moved}` + copied manifests | root | `confirm` (`release`), `apply`, `own_state` |
| A release on trial, what was in place before it, the one a way back began with, the one this server went back from, a take that went on after a start, a release a start finished | `/var/lib/ansekai-release/{trying,from,accused,went-back,resumed,finished}` | root | `apply`, `go_back`, `start_update`, `unfinished` |
| Whether a release passed its check on this server | `answered` or `failed` in the folder of the release | root | `mark`, `unmark`; `previous` names one that answered, or on a server from before the marks one that ran and that somebody stopped |
| A package that isn't for the nodes | `ansekai-<version>.unproven` beside it, with the reason | root | `build`, `unmark`; `mark` takes it away, `prune` when the package goes |
| Installs that may use apt | `/var/lib/ansekai-release/packages/<process id>` | root | `install.sh`; after a cut `finish_packages` takes it away and finishes the packages, once |
| Whose units, scripts and settings are here | `/var/lib/ansekai-release/system`: sequence and version, `none` while they change | root 644 | `install.sh` through `release.sh system`; the server tells the main (`files`, `unfinished` or `whole`) |
| Logs of installs | `/var/lib/ansekai-release/{install,update,rollback,...}.log` by hand, `take.log`, `start.log`, `ship.log` | root | `on_its_own`, `take`, `ship.sh` |
| How the last backup ended | `/var/lib/ansekai-release/backup.json` | root 644 | `backup.sh`; the server reads it for its alerts. `copy` says why there is no locked copy |
| Backup keys | public halves in `/etc/ansekai/backup.pub` of every server; the halves that open copies on the owner's computer and in a second place, each locked with a password | root 644 | `restore.sh keys` through `ansekai-copies set` |
| The key a server signs its copies with | `/etc/ansekai/backup-sign.key` 600, `backup-sign.pub` | root | `install.sh`, an existing one stays |
| Whose copies this server keeps | `/etc/ansekai/copy-takes`: a line for each server with its sign key and the address that rings, and `limit <MB>` | root 600 | `restore.sh keys` through `ansekai-copies set`; the limit by hand |
| Locked copies of this server | `/var/backups/ansekai-out`, the last three, and `packs` with the files of players they name | `root:ansekai` 750 | `backup.sh`, `copies.py`; the server gives them away |
| Which file of players lies in which pack, with the keys | `/var/backups/ansekai/files.index.gz` | root 600 | `copies.py`; lost or broken, every file is locked anew |
| The token for the files of the store | `/run/ansekai-copy.token` | `root:ansekai` 640 | `copies.py`, for the minutes of one run |
| A machine that is filled, or that a server left | `/etc/ansekai/restoring`, `/etc/ansekai/moved` | root | `restore-here.sh`; `/var/lib/ansekai-release/{restore.log,restore.exit,restored.json,leaving.json,stopped}` say how far it is |
| Locked copies of other servers | `/var/backups/ansekai-copies/<server>`, with `state` (which one was told outside). `<number>.extra` marks one above the limit, `packs` has the files of players of all of them | root 700 | `copies.py` |
| How those copies stand | `/var/lib/ansekai-release/copies.json` | root 644 | `copies.py`; the server reads it for its alerts |
| age | `/opt/ansekai/age/age` | root | `get_age` of `install.sh`, the version and the sums are in `age.sha256` |
| On the owner's computer | `~/.ansekai/backup`: `backup.key.age`, `backup.pub`, `servers` (address, name, sign key, role, and the keys of before with the second each was left; a server that isn't asked anymore has `gone` as its role), `alarms`, `copies/`, `opened` (what `try` counted), `releases/` (packages for a new machine), `moves/` (a server on its way) | the owner, 700 | `restore.sh` |
| Release folders | `/opt/ansekai/releases/<version>`, `current` symlink, `src` and `deps` symlinks | root | `apply`, `switch`; each has its `version` and its `manifest.json`, the server reads from them what it runs. The one that runs, the one before, the one of `latest.json` and one more that answered stay |
| Node.js | `/opt/ansekai/nodes/v<version>`, `node` symlink | root | `get_node` of `install.sh`, `turn_node` at every switch. A release names its version in its own `install.sh`; one that no kept release names goes |
| Build cache | `/opt/ansekai/build` | root | `release.sh build` |
| Drain files | `/var/lib/ansekai/update/*.json` | server user | see section 2 |
| Database | PostgreSQL `ansekai` | role `ansekai` | server; dumps in `/var/backups/ansekai`, `root:root` 700 (the secrets in them are locked; `secret.key` is not in a dump) |
| Caches of the pages | `.next` of the panel and of the docs in a release | `ansekai-web`, `ansekai-docs` | the pages; `own_pages` at every switch. Everything else in a release is root's |
| Update counter | `/var/lib/ansekai/os-updates.json` | 0644 | `os-check.sh` |
| Members | `/var/lib/ansekai/members` | server writes | read by `firewall.sh` |
| Hold flag | `/etc/ansekai/hold-release` | root | by hand; `ship.sh` and `install.sh` fail while it is there, before anything changes |
| Addresses for games | in the AWS account: the domain in SES, and the configuration set, topic, queue and user `ansekai-games`. The key of the user is in `ansekai.env` of the main | the AWS account | `ses.sh`; its lines come into `ansekai.env` by hand |
| Watcher state | Cloudflare KV key `state` | | `worker.js` |

Nothing lives in the memory of the scripts; every run reads its state from files again. The one in-memory structure is the global `failed` array in `ship.sh`.

## 5. Threads, locks, concurrency

- No threads in the scripts. Concurrency is: `ship.sh` starts one background job per server in a wave and waits for each; `run_wave` waits for all.
- The locks are files in `/var/lib/ansekai-release/locks`, a folder of root alone (700): whoever can open a lock file can hold its lock, and so can a program that got it open from root. Everything that runs as another user is started without them (`8>&-`, `9>&-`).
- `install`: one install from the switch to its health check. Another install waits for it, a start of the server doesn't and leaves the release to it. Waiting for the rooms is before the lock, so `--now` gets past an update that waits.
- `database`: the migrations of a release and the nightly backup with its locked copy, one after the other. `build`: one build. `copies`: one run of `ansekai-copies`, a second one leaves.
- The unit name `ansekai-ship` (the remote script refuses if it is already active) and the drain request (an earlier `request.json` is kept, so its deadline holds; one that vanishes under a drain is written again).
- `take` copies `release.sh` to a temp file and runs the copy, because the install replaces the installed script while it runs.
- systemd refuses a start after a few in ten seconds. Our services and the units of releases have no such limit (`StartLimitIntervalSec=0`), and every restart clears what was counted, also of older units.
- Atomic switches: `switch` renames `current.next` over `current` with `mv -T`; files of root are written as a new file, synced and renamed (`record`, `place`, `put` of `install.sh`); a release is synced before it gets its name. A text and its signature are two files: the name leads to one with its number and the signature beside that one counts (`lead`). The Caddyfile is a new file too, which replaces the old one once `caddy validate` takes it.
- Trap on exit: `install_release` and `update` set `trap undrain EXIT`, so the server takes rooms again on any failure; `finish` of `install.sh` also takes back a release that nobody checked.
- A lost terminal ends nothing: `install.sh` and the commands of `release.sh` that change a server run with their output in a log, only a `tee` that shows it knows of the terminal. Ctrl+C reaches the work and its traps.
- The Worker runs one scheduled invocation per minute; the checks of all servers run in parallel inside it.

## 6. Security boundaries

What is trusted:
- `/etc/ansekai/root.pub`, put there once by the owner. Everything else is checked against it.
- The code of the main's own `release.sh` (used by `ship.sh` to verify before anything from the package runs).

What is checked:
- **Chain**: root key -> key list (signature, sequence not lower than seen) -> release key in the list (not revoked) -> manifest signature -> package sha256, `arch` equals `uname -m`, `glibc` not newer than the machine.
- **Names and numbers**: `release_name` regex, no `..`; `count` accepts only whole numbers from 0 to 2^53 (a value goes into `(( ))`); `seen` accepts 1 to 18 digits; `ask` checks the JSON shape of an answer from a member before anything is written.
- **The database** is the server's, so what root reads from it is input: `network` asks as the role of the server, for 30 s and 64 KB at most, `url_of` turns a member name into `https://host[:port]` or refuses it, and `curl` gets addresses after `--` only. Plain HTTP needs `ANSEKAI_INSECURE_NETWORK=true` in `ansekai.env`.
- **The server's folders** (`/var/lib/ansekai/*`) can be swapped for links or FIFOs by user `ansekai`. Root code writes with `put`, Python with `O_NOFOLLOW` and `O_EXCL`, `.part` files and rename, and reads with `server_file`: `O_NOFOLLOW`, `O_NONBLOCK` and only a plain file. `firewall.sh` and `os-check.sh` read the same way. The server can bring the deadline of a drain closer but not put it off, and no link, FIFO or file it leaves there stops what root does: what can't be written is gone on without, and what is no folder in the place of one is moved aside. Folders in there are made with the rights of the server, and what root deletes there may change meanwhile (`clear_away`). `test/run.sh` attacks this with a background swapper, links and FIFOs.
- **Caddy's folder** is read with the rights of the user `caddy` (`sync-certs.sh`), and what comes out must be a certificate and its own key.
- **The folders of the pages** are copied and read with the rights of the user who owns them (`keep_docs`), a link that appears there under a copy leads to nothing that user couldn't read. `sysctl.conf` keeps hard links to files of others off.
- **What root runs is root's**: a package is packed with owner 0 and unpacked with `--no-same-owner`, a clone is copied as root's, Node.js too. Builds on the server start without the `.next` the pages wrote into. `ship.sh` copies into a new folder of `mktemp -d` that only its user reaches.
- **Backups** are in a folder only root reaches. One goes back as the role of the server, see [README.md](README.md).
- **Locked copies**: only the owner's keys open one (`age`, X25519 with ML-KEM-768 and nothing weaker, so one that is taken today isn't opened by a quantum computer later). A server that keeps copies trusts the sign keys the owner gave it and nothing a server says of itself: `checked` in `copies.py` takes the signature first, then the name, the number, the keys it is locked for and the size, and `fetch` reads exactly that many bytes. No redirect is followed, so the key of the network goes nowhere else. A label is numbers and words, one that holds more is none. Every server has its time (`within`), so one that is slow or lies keeps no other one waiting.
- **Copies leave by their age alone** (`too_old`). Above the limit the old ones stay and new ones share two places, so whoever has the key of a server can send rubbish and push nothing out. A clock that jumps makes no copy old. There is no way to delete or read a copy from another server: the two routes give what a server made of itself.
- **The server program** reads `ansekai-out` and can't write it, and reaches neither `ansekai-copies` nor `copy-takes` with the addresses that ring. So it can't say outside that all is well. What stands in its database is a role and a name, checked before they go into a label.
- **The computer of the owner** believes a server nothing either: `restore.sh` checks every label with the keys it knows, unpacks only files it knows (`UNPACK`), and puts the database back as a user without rights, in a container without a network where there is one. SSH goes without an agent. A server that signs with a new key is believed only once its name was typed, and the key of before proves only copies from before that. Every call has a time and a size (`BOUNDED`), and what a server writes into its errors is cut and cleaned, so one server that was broken into keeps the owner from no copy of another. The addresses it asks come from its own list and never from a label.
- **Bringing a server back** believes the copy as little: somebody may have been root where it was made. `install.conf` and `ansekai.env` are read as text on the owner's computer, never run, and only known names with a value they can have go into files that are written anew (`settings_of`). The password of the database and the secret of the frontend are always new. Of `certificates.tar` only the plain files of the names of this server are taken. `root.pub` and the backup keys come from the owner's computer, never from the copy. The dump goes in as the role of the server, and the index and the bytes of files are only ever data: a line that isn't one ends the reading, a file with another hash is left out. A release counts when the root key proves it, and not when it is older than what the server ran.
- **Python** runs with `-I` in every script, so no file of the folder root stands in is loaded.
- **The setup page** asks for `ANSEKAI_SETUP_TOKEN`: an account on the machine isn't enough to set the server up. `ship.log`, where it shows for a new server, is `root` 600, and so are the logs of every install. What goes to the journal doesn't have it.
- **Members**: `firewall.sh` accepts only IPs and writes each one way, so two spellings of one address are one; IPv4 prefixes /16..32, IPv6 /48..128; more than 256 lines means the file is ignored; a line ufw doesn't take is skipped.
- **Secrets** never go in command-line arguments (they would show in `ps`); they go through env vars, stdin or bash.
- **The key for Amazon** that `ses.sh` makes sends mails from one domain through one configuration set, makes the tenants of developers, reads how the domain and the account stand, and takes messages out of one queue. It can do nothing else in the account, and only the main has it. The topic takes messages from this configuration set alone, the queue from this topic alone. The script shows the secret once and writes it into no file.
- **Network key** for member calls is sent as a header file through process substitution.
- **Downloads**: nghttp3, ngtcp2, the Cassandra driver and Node.js have their sha256 in `install.sh`, age has it in `age.sha256`, Debian of the build container its digest in `release.sh`, the keys of the apt repositories of LLVM and Caddy their fingerprints (`apt_key`). In `.github` the actions are named by commit, the images by digest, Godot by sha512 and the Python packages by the hashes of `e2e-requirements.txt`.
- **Panel and docs** run as `ansekai-web` and `ansekai-docs` and cannot read settings, data or each other. The frontend secret (`ANSEKAI_FRONTEND_SECRET`) proves to the server that a request came through Caddy / the panel; `docs.env` doesn't have it.
- **Guard** (`guard.nft.template`): per-address limits in table `inet ansekai_guard` for 80, 443, TLS port, TCP port (new connections 50/s with burst 100, at most 1024 open) and UDP on 443, TLS port, UDP port (5000 packets/s, burst 10000). Of IPv6 a /64 counts as one address, and the /48 around it has ten times each limit. Cloudflare ranges are accepted first on 80 and 443, on the game ports they are addresses like any other. `sysctl.conf` sets SYN cookies, backlog, `rp_filter`, and `nf_conntrack_max`.
- **Firewall**: ufw rules; SSH ports from `sshd -T` are allowed first; with Cloudflare, 443 is allowed only from Cloudflare ranges.
- **Caddy admin API** is on a unix socket, not port 2019 (tested).

## 7. How it fails and recovers

| Failure | What happens |
| --- | --- |
| A port is taken | `check_own_ports` / `check_ports` stop before any build, name the holder and the option to move it. |
| Any command fails in `install.sh` | `set -e` stops. Every step is repeatable, so run again. |
| New release does not answer, or answers and dies again | `release.sh confirm` goes back (`previous`, its manifest, restart, health) and fails. When that one doesn't answer any more, an older release that did comes back (`others`); when none does, it isn't the releases: the best of them stays, on trial for the next start. A start doesn't take that release again, the admin's "Try again" does. |
| The server of a release ends because its name leads to another machine now | It exits with 78 and systemd leaves it at that. `not_elsewhere` ends the way back before it begins: the release stays in place and no older one starts beside the server of now. |
| The power goes on the way back | `trying` names each release before the switch to it and `system` says `none`: the next start checks the one that is in place, with its own units when the ones here don't start it, and goes on to the next one. |
| The unit of the new release can't start its server | The release before gets the units it came with (`take_units`), and the next start installs its whole system once more. |
| The install stops after the switch, its health check included | `finish` runs `release.sh abandon`: the release before is in place again, a restart only if something ran on the new one. |
| Power lost in the middle of an install | Before the switch nothing changed. After it `trying` is there: the next start runs `confirm`. When the units and scripts weren't done (`system`), the release is installed once more after that. A take the main asked for goes on after the start, once. |
| Two installs cut off one after the other, or a cut and then a release that doesn't answer | The release of the first never became `previous`: the server goes back to the one that answered before both. |
| Power lost while apt works | The next start finishes the packages (`packages`, `mend_packages`), tried once, and then the update; a cut in the middle of that leaves them to the start after it. After an `apt` of somebody else the next install does it before its first package. |
| Power lost or disk full while Node.js is unpacked | The pages run on the one they have. The new one gets its name once it is whole and runs, and one rename turns `node` to it. |
| Power lost on the way from 1.18 | The new `ansekai-release` and its units come before anything of the server changes, on the main once the release is built; the start does the same as above. Only a node that still waited for its rooms has the tools of 1.18: the rollout waits for it for `kLongestTake`, `ship.sh` brings the release before. |
| The server leaves links, FIFOs or files that come and go in its folder, a link of `storage` that leads nowhere too | The install goes on. What is no folder under `storage`, `cache` or `update` is kept as `<name>.aside-<time>` and a new one is made; the end of the install says so. A link that leads to a folder is never touched. |
| The disk of the storage is away | `storage_there` ends the install before the rooms end, the server goes on. Only what root wrote says that there has to be a disk: `/etc/fstab`, a mount unit or `ANSEKAI_STORAGE_PATH`, at the path or where its links lead. `RequiresMountsFor` keeps the server from starting on the empty folder; once the disk is back it needs `systemctl start ansekai-backend`. |
| PostgreSQL doesn't take the login of the server, or that disk goes away, while a release is checked or on the way back | `machine_there` is asked after each check that failed: no release is marked, the one the trial began with stays in place and on trial, and `confirm` ends with 75. `ansekai-release-confirm` tries again every minute. |
| No release here answers, like on a full disk | Each has one turn. Then the one it began with is back on trial (`alone` in `trying`) and is checked every minute without the others, until an install or `ansekai-release confirm` by hand. |
| The rollout and `ship.sh` bring the same release to one server | Who waited for the lock, or was asked by the main, finds it whole and ends well without another restart. |
| A release is refused, like an older one | `verify` comes before the options are written, and once more under the lock before the tools of the release are put in place. |
| The terminal of an install goes, like with a lost SSH | The install goes on, its log is `/var/lib/ansekai-release/install.log`. |
| A migration fails or its table stays busy | Before the switch: the install ends, the server never stopped. A server built in place is still that. |
| Power lost, disk full while root writes a file | The old file is there, whole. |
| Database down | `health` still counts 503 as alive, so a good release is not rolled back. A node still tells the main of it. |
| Server hangs | systemd kills it after 60 s without watchdog and restarts it (`Restart=always`). |
| systemd doesn't answer for a moment, or refuses a server that keeps dying | A drain asks again. A restart clears the count first, so the release before starts. |
| Drain never ends | deadline + 2 min whatever the server does, or no status after 30 s, or status older than 60 s, or a server that stopped or started three times: install goes on. |
| `ship.sh` loses SSH | The install runs under `systemd-run`; the watch gives up after 20 lost reads (5 min) but the install continues. |
| A `ship.sh` server fails | The `failed` array stops all later waves. Run it again: a server already on the release works again. |
| Node is off during a release | It starts on the release it has. Once the main approved the new one `ansekai-release-take` installs it after the start like a rollout: rooms end first, then `install.sh` and the health check. Failure to reach the network keeps the current release. |
| A node has the files of a release without its scripts (an `ansekai-release` up to 1.18 at its start) | It says so, the rollout stops at it with the way out: `ship.sh`. An install that was only cut off finishes itself. |
| Cloudflare IP list fails | The last copy is kept; with none, `install.sh` fails. |
| Caddy reload hangs | 120 s timeout, then a real restart; still not active: last 15 journal lines and fail. |
| Certificate not ready | Install tries 36 x 5 s, then prints a hint; the hourly timer tries again. |
| A lying member | Its answer is left out when the signatures don't hold, its package when the hash doesn't, and the next member is asked. |
| A Caddyfile that Caddy doesn't take | The old one stays, `install.sh` fails with what Caddy says. The docs keep the settings of before, `docs.env` changes only after Caddy. |
| Backup fails | The `.part` file is removed, the newest three dumps stay whatever their age, and the admins get an alert; so they do when no good one came for two nights or the result can't be read. |
| The locked copy fails: no `age`, a full disk, no key that signs | The dump of the night is good all the same. `copy` in `backup.json` says why, the admins get an alert, and the unit ends with an error. The copies of before still wait for the others. |
| A backup is killed while it locks | The settings it had open were in `/run`. The next run takes them and the half file away. |
| `age` can't be fetched in an install | The install goes on, the server keeps the one it has. |
| A server that keeps copies was off, or the line broke | The next hour asks again, the last three copies wait. After 26 hours without a new one the admins get an alert, and the address outside rings by its silence. |
| A copy is cut, changed, old, from the future, too large or signed by somebody else | It isn't taken, the good ones stay. The admins and the address outside hear why at once. |
| The copies of a server reach their limit, or the disk gets short | See the section before: nothing good leaves, and it is told. |
| The server doesn't give its files of players, or there is no room for all of them | The copy is made with the files of the last time and with those that fit. `copy` in `backup.json` says what is missing, the admins hear it. |
| A pack doesn't come, or isn't the one that was signed | The copy of the database counts here, the next hour asks for the pack again. The address outside isn't called until all are there, and after a day the admins hear it. |
| The disk of the server changed or lost a pack | Each is read once in 16 days. The files in it are locked anew. |
| `restore.sh` is cut: SSH, this computer, the new machine | The same command goes on. The new machine starts no server before everything is there. Right before that the old one is looked for once more, a provider may have brought it back meanwhile. |
| A server lies to `restore.sh` in the worst night | What it says counts inside of bounds and its name is told: a number of a main only with a paper of the root key, a release only some above the one that is proven, a moment not after now. |
| No server is left, or the computer of the owner is gone too | `try` and `list` take the copies on this computer, without the files of players. The second key opens everything on a new computer with the list that lies beside it. |
| The owner takes back a move while the last rooms end | `halt` stops what waits on the old machine, then it takes rooms again. |
| A move fails before the server left | It runs again on its old machine by itself, and says why. After that `move <name> --back`. |
| The old machine of a server that came back starts again | It hears of the later life at its own name and stops within a minute. |
| Both backup keys are lost | No copy opens any more. Make new ones after moving `~/.ansekai/backup` away. |
| `ses.sh` stops in the middle, or somebody changed in AWS what it made | Run it again: it makes what is missing and sets the rest as it was. |
| The secret of the key for Amazon is lost, or somebody else has it | `ses.sh <domain> <region> --new-key`, then the new lines into `ansekai.env`, a restart, and **Check now** on the page Mail of the admin side: a new key needs a new check. Delete the old key in the console, a user has two at most. |
| Alert noise | The Worker tells once, reminds every 30 min, tells once on recovery. |

Rollback to other servers: sequences never go down, so `release.sh announce` signs a new manifest (higher sequence) for the old package.

## 8. Performance limits

- First build is long (three libraries, server, panel); builds need about 4 cores and 8 GB (see [README.md](README.md)).
- A release package is about 60 MB (see [README.md](README.md)).
- Drain can wait up to 24 hours by default; `--now` skips it.
- `health`: 50 tries, 2 s apart, until six in a row are good. Server unit: 1,048,576 open files, `TasksMax=infinity`.
- Guard limits and sysctl numbers: section 6. `nf_conntrack_max` 2,097,152.
- Worker: free KV allows about 1000 writes a day, so it writes only on change.
- `ship.sh --wave` default 5 servers in parallel.

## 9. How it is tested

| Test | What it covers |
| --- | --- |
| `test/run.sh` | 53 steps in two Debian 13 containers (`main`, `node`) with systemd, or Ubuntu 26.04 with `BASE=ubuntu:26.04`: first install with its setup code and the owners of its files, waiting for rooms, `--now`, releases that never answer or keep dying, a failing migration, half an install, power cuts, rollback by hand, restart cleanup, repeat run, forged package, firewall members, `push.sh` on a release server, IPv6 blocks, roll-out by `take.json`, starts with approved, held back and broken releases, a take over a reboot, two updates at once, drains of a server that keeps dying, one systemd gave up on, a held server, units the admin masked, upstream Caddy, lying members, member names that aren't addresses, lying `status.json`, old-state tricks, symlink swapper, FIFOs, backup and restore, installs over an SSH that is lost or stopped, one cut off before its scripts were done, a broken key list, docs that stay, ways back only to what answered, cuts on the way back, a broken unit, PostgreSQL or the disk of the storage away in the middle of a check, releases of two versions of Node.js, a full disk, an older release by hand, apt cut off in the middle, links and moving files in the folder of the server, a disk of the storage that is away, updates of a real 1.18.0 and the way back to it, cuts at every point of that update, the first package of a server that built its own code, Caddy admin socket, panel and docs isolation, and `install.sh --release` on the main: a good release goes to the nodes, a broken one stays there; and a library built over an older one that is in use. Then the locked copies: nothing leaves without a key, `restore.sh keys` sets two servers up and a copy goes to the other one, one that is cut, changed, old, from the future, too large, signed by somebody else or locked for somebody else is refused, a month of nights and a flood of rubbish, a disk without room, a copy that fails beside a good backup, `restore.sh try` with both keys and with copies that try to start a program or to write elsewhere, and `uninstall.sh`, which leaves the copies of others. |
| `test/way-back.sh` | Read by `run.sh`, at its end or alone with `only=way-back`: a main, a node, the computer of the owner and empty machines. A node comes back out of a copy somebody wrote commands into, with a cut of the owner's computer and a power cut in the middle; the old machine is switched on again in between and the run stops; the copies open without any server, and on a new computer with the second key alone; a living node moves, its last copy fails once, the computer of the owner falls asleep, the move is taken back while rooms end, the new machine has no room in the last step, it goes back twice and is moved to the end, its old machine starts again in every way and nothing runs there; the only server left lies about its release, its package and the packs, and a main comes back with its paper. Every file and row is compared, and each part says how long it took. The rest is in `backend/tests/e2e/way_back.py`, against the real server: the files in packs, a taker that gets changed ones, and two machines that are one server. |
| `test/stub/answers.py` | Types passwords into a program like somebody at the keyboard, for `restore.sh`. |
| `test/stub/main.py` | Fake main on port 8080 (`PORT`) serving `/api/network/release` and the package; `/tmp/lie.json` (`LIE`) makes it lie. |
| `test/stub/server.mjs`, `docs.mjs` | Fake panel, fake docs that ask the server for their pages. |
| `watch/worker.test.mjs` | Alert once / remind after 30 min / resolved; 3 asks; 503 with `failing`. Run: `node --test`. |

Rule: after any deploy change run `test/run.sh`. It asserts on log lines, not time, because `install.sh` can wait 3 minutes for a certificate.

`ses.sh` isn't in any of these tests, it needs an AWS account. What proves its work is **Check now** on the page Mail of the admin side: two mails go to Amazon and have to find their way back through the queue.

## 10. How to add or change

1. **New `install.sh` option**: add the variable near `panel_port`, the `case` branch, validation, the `put "$CONF"` block (to remember it), and use it (`set_env`, templates, `ufw`, `check_own_ports`). A template needs an `@FOO@` placeholder and a `sed -e`.
2. **New unit or timer**: add the file to `systemd/`; add its name to a `turn_on` line; add it to the unit list in `uninstall.sh`; if it runs a script, add a `put /usr/local/sbin/... 755 root:root` line in the Services section and remove it in `uninstall.sh`.
3. **New manifest field**: add it in `sign_manifest`; read it with `field` (use `count` for numbers); old servers ignore unknown fields; add a step to `test/run.sh`.
4. **New root script touching the server's folders**: copy the pattern of `os-check.sh` (read with `O_NOFOLLOW`, `O_NONBLOCK` and `S_ISREG`, write a `.part` and rename), or use `server_file` and `put` in `release.sh`; add the folder to the swapper test in `test/run.sh` and try a FIFO.
5. **New alert channel**: add a branch in `send` of `watch/worker.js`, a test with `pretend`, and document the variable in `watch/README.md` and `wrangler.toml`.
6. **New port**: also touch `check_own_ports`, the `ufw` section, `guard.nft.template` placeholders and `uninstall.sh`.
7. **Newer Node.js**: take `SHASUMS256.txt.asc` of the version from nodejs.org, check it with the keys of [nodejs/release-keys](https://github.com/nodejs/release-keys) (`gpg --verify`), and put the version and the sums of `linux-x64.tar.xz` and `linux-arm64.tar.xz` in `install.sh`. CI reads them from there and `node_of` in `release.sh` the version, so `NODE_VERSION=` stays at the start of its line.
8. **Newer images**: the digest is the one the registry gives for the tag (`docker buildx imagetools inspect debian:13`). Debian is in `release.sh` and in `.github/workflows/backend.yml`, the other two only there.
9. **Another right of the server in AWS**: add it to `rights.json` in `ses.sh`, for the one resource it needs, and run the script again, it replaces the policy of this domain and region. A new setting also goes into the last lines of the script, into `ansekai.env.template` and into `load_config` in `backend/src/core/config.cpp`. A server that exists gets the line by hand, the template is only read by the first install.
10. **Newer age**: fetch the archives of the version for linux and darwin, amd64 and arm64, with their `.proof` files, check each with `sigsum-verify` and the keys that [SIGSUM.md](https://github.com/FiloSottile/age/blob/main/SIGSUM.md) of age names, and put the sums into `age.sha256`. `install.sh` and `restore.sh` read the version from the names there. A copy that was locked with the version before has to open with the new one, `restore.sh try` shows it.
11. **Something more in a locked copy**: add its name to `lock_copy` in `backup.sh` and to `UNPACK` in `restore.sh` with the size it may have, and to `settings_of` or `restore-here.sh` when a new machine needs it, a file `UNPACK` doesn't know makes the copy a false one. Never `release.key`. What a label says goes into `label` of `copies.py`; servers of an older release read labels they don't know the fields of, so a field is only added, and each is a number or a word.

12. **A new setting in `ansekai.env`**: one that stands in `ansekai.env.template` comes along when a server is brought back or moved. One that doesn't has to be named in `settings_of` of `restore.sh`, otherwise it is left out and the owner reads its name.

Do not: write the server's folders with plain `>`; read them or the database without the checks above; put secrets in arguments; make `ship.sh` use the package's own `release.sh`; let `firewall.sh` follow links; make `health` stricter than "any HTTP answer"; put a release in place without its `install.sh`; put a lock where another user can open it; end an install without `confirm`, `go_back` or `abandon`; write `previous` anywhere but in `apply` and `go_back`; replace a program or a folder of one under `/opt/ansekai` in place instead of by a rename; call `apt-get` past the function of `install.sh`; run a function of these scripts in a condition when it relies on `set -e` (use `attempt`); switch to a release without writing `trying` first (`leave`); delete a copy of another server for any other reason than its age; believe something about a copy before its signature held; write a migration that takes something away the release before still uses; start a server on a machine before the one it left stands still for good; delete in `restore-here.sh` by a path out of a variable.
