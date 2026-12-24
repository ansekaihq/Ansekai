# deploy — architecture

This file explains how `Ansekai/deploy` is built: the parts, how they talk, where state lives, how it fails and how to change it. Per-function detail is in [part-1](../guide/en/deploy/part-1.md). The module index is [README](../guide/en/deploy/README.md). How a human runs it is in [README.md](README.md).

Words: **Ansekai** is the game backend (C++ server plus Next.js site and panel). **Tsunagi** is the io_uring network engine under it, **Kura** the object store, **Docs** the docs site. **main** is the first server of a network (builds and signs releases), a **node** is any other server. A **room** is a running game session. A **manifest** is a signed JSON that names a release package.

## 1. The parts

| Part | Files | Runs where | Job |
| --- | --- | --- | --- |
| Installer | `push.sh`, `install.sh`, `uninstall.sh` | owner's computer (push), server (rest) | Put the system on a server, remove it |
| Release tool | `release.sh` | main and nodes | Build, sign, verify, apply, drain, rollback, fetch |
| Key tool | `release-keys.sh` | owner's computer only | Root key, signed list of release keys |
| Roll-out | `ship.sh` | main | Push a release to other servers |
| Timers | `scripts/backup.sh`, `firewall.sh`, `os-check.sh`, `sync-certs.sh` | every server | Backup, member ports, update counter, certificate copy |
| Migrations | `scripts/migrate.sh` | every server | The database for a release before anything switches to it |
| Units | `systemd/*` | every server | Services, timers, path |
| Templates | `Caddyfile.template`, `Caddyfile.docs.template`, `ansekai.env.template`, `errors/502.html`, `guard/guard.nft.template`, `guard/sysctl.conf` | filled in by `install.sh` | Config files |
| Test | `test/run.sh`, `test/stub/*` | a developer machine with docker | End-to-end test |
| Watcher | `watch/worker.js`, `worker.test.mjs`, `wrangler.toml` | Cloudflare | Alerts when a server is down |

Units (all copied by `install.sh` into `/etc/systemd/system`):

| Unit | What it does |
| --- | --- |
| `ansekai-backend.service` | The server, user `ansekai`, `Restart=always`, `WatchdogSec=60`, `LimitNOFILE=1048576`, `ProtectSystem=strict`, writes only `/var/lib/ansekai`. Loads `ansekai.env` and (optional) `tls.env`. |
| `ansekai-panel.service`, `ansekai-docs.service` | Next.js sites as the users `ansekai-web` and `ansekai-docs`; `InaccessiblePaths` hides `/etc/ansekai`, `/var/lib/ansekai`, `/var/lib/ansekai-release`. |
| `ansekai-guard.service` | Loads `/etc/ansekai/guard.nft` (table `inet ansekai_guard`) before the network and the server; deletes the table on stop. |
| `ansekai-release-check.service` | Runs `ansekai-release update --boot` before backend/panel/docs; `PartOf` the backend; failure is ignored (`-`), 10 min timeout. |
| `ansekai-release-confirm.service` | `ansekai-release confirm` after backend/panel/docs: the health check of a release a start put in place or found unchecked. `ansekai-release-check` starts it, nothing else does. |
| `ansekai-release-take.path` / `.service` | The path unit waits for `/var/lib/ansekai/update/take.json`; the service runs `ansekai-release take` with no timeout. |
| `ansekai-certs.timer` / `.service` | `ansekai-sync-certs` 5 min after boot, then hourly; a run ends after 2 min at most. |
| `ansekai-backup.timer` / `.service` | `ansekai-backup` at 04:00 plus up to 30 min random delay, `Persistent=true`. |
| `ansekai-firewall.timer` / `.service` | `ansekai-firewall` 1 min after boot, then every minute; a run ends after 1 min at most. |
| `ansekai-os-check.timer` / `.service` | `ansekai-os-check` 10 min after boot, then every 6 hours; a run ends after 10 min at most. |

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
   ansekai-release-check (boot) / ansekai-release-take.path
      release.sh update -> find_release -> ask main, then up to 8 members
                              GET <url>/api/network/release?want=approved|latest   (header X-Ansekai-Network-Key)
                              GET <url>/api/network/release/package?name=...
      -> verify -> drain -> install_release -> install.sh --package -> confirm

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
  -> apt, Caddy, clang -> build_library x3 (nghttp3, ngtcp2, cassandra) -> Node.js
  -> users, folders, PostgreSQL role + db -> ansekai.env (setup code), panel.env, docs.env
  -> build_code (server, panel, docs) -> units, guard, timers
  -> Caddyfile -> ufw -> sync-certs (36 x 5 s) -> restart services -> prints the setup code until the setup is done
```

### 3.2 Release on the main

```
install.sh --release
  release.sh build   (container builds; pack; sign_manifest: sequence = last_sequence + 1; built.json)
  release.sh drain   (request.json -> wait for status.json rooms=0)
  install.lock, database role
  release.sh apply <manifest> no   (verify -> unpack -> migrate.sh -> trying -> switch current symlink)
  services + Caddy restart -> release.sh confirm
     healthy: trying goes, latest.json leads to the release: the rollout starts
     not:     go_back (previous, went-back), the nodes never see it
  stopped in between: abandon (trap), or the next start confirms
```

### 3.3 Roll-out by `ship.sh` (push)

```
canary server -> ok? -> waves of N (default 5, parallel) -> next wave only if all ok
per server: mktemp -d there -> scp 7 files -> remote script: verify with the MAIN's release.sh
            -> unpack deploy/ only -> systemd-run ansekai-ship: release.sh install ...
            -> watch ship.exit every 15 s
```

### 3.4 Pull by a node

`find_release` reads the network id, secret and role from the `site_settings` table (through `network`, using the server's own database role); a secret the server locked (`enc1:`) is opened by `unlock` with `$ETC/secret.key` and `python3-cryptography`, which install.sh puts on every server. Only role `node` goes on. It asks the main first, then up to 8 members ordered by `last_seen`. A name that is no address (`url_of`) is left out, and so is an answer whose signatures don't hold (`holds`); of the others the highest sequence counts. A start asks for the `approved` release: the main gives the one whose canary ran it long enough, or answers 404, and then nobody else is asked; members give theirs only when most of the network runs it. An install that the main or an admin asked for gets the `latest`. It takes a newer key list first, downloads the package if missing, asks the next member when one gives something else than the package the manifest names, then `verify`.

### 3.5 Watching

Cloudflare cron every minute -> `watch()` -> `check` each server (3 tries, 20 s apart) -> compare with KV `state` -> `send` to Telegram, Discord, email -> write KV only if changed.

## 4. State and where it lives

| State | Where | Owner / mode | Written by |
| --- | --- | --- | --- |
| Install options | `/etc/ansekai/install.conf` | root | `install.sh` (not remembered: `take_ports`, `now`, `update_caddy`, `mode`, `manifest`) |
| Server settings, secrets | `/etc/ansekai/ansekai.env` | `root:ansekai` 640 | `install.sh` from template; `set_env` only edits its own keys. `ANSEKAI_SETUP_TOKEN` is made once for a server that waits for its setup |
| Secret key | `/etc/ansekai/secret.key` | `root:ansekai` 640 | `install.sh` (`openssl rand -hex 32`, an existing one stays); read by `site::secrets::configure`; back it up apart from the database backups, a backup that leaks with its key gives both |
| Panel/docs settings | `/etc/ansekai/panel.env`, `docs.env` | `root:root` 600 | `install.sh`, every run |
| Certificate | `/etc/ansekai/tls/{cert,key}.pem`, `tls.env` | `root:ansekai` 640 | `sync-certs.sh` |
| Root public key, key list | `/etc/ansekai/root.pub`, `release-keys.json(.sig)` | root | by hand, `release.sh keys` |
| Release key pair, sequence | `/etc/ansekai/release.key`, `release.pub`, `release.sequence` | root (main only) | `release_key`, `sign_manifest` |
| Highest seen sequences | `/var/lib/ansekai-release/{release,keys,previous,moved}` + copied manifests | root | `confirm` (`release`), `apply`, `own_state` |
| A release on trial, the one this server went back from, a take that went on after a start | `/var/lib/ansekai-release/{trying,went-back,resumed}` | root | `apply`, `go_back`, `start_update` |
| How the last backup ended | `/var/lib/ansekai-release/backup.json` | root 644 | `backup.sh`; the server reads it for its alerts |
| Release folders | `/opt/ansekai/releases/<version>`, `current` symlink, `src` and `deps` symlinks | root | `apply`, `switch`; each has its `version` and its `manifest.json`, the server reads from them what it runs. The one that runs, the one before, the one of `latest.json` and one more stay |
| Build cache | `/opt/ansekai/build` | root | `release.sh build` |
| Drain files | `/var/lib/ansekai/update/*.json` | server user | see section 2 |
| Database | PostgreSQL `ansekai` | role `ansekai` | server; dumps in `/var/backups/ansekai`, `root:root` 700 (the secrets in them are locked; `secret.key` is not in a dump) |
| Caches of the pages | `.next` of the panel and of the docs in a release | `ansekai-web`, `ansekai-docs` | the pages; `own_pages` at every switch. Everything else in a release is root's |
| Update counter | `/var/lib/ansekai/os-updates.json` | 0644 | `os-check.sh` |
| Members | `/var/lib/ansekai/members` | server writes | read by `firewall.sh` |
| Hold flag | `/etc/ansekai/hold-release` | root | by hand |
| Watcher state | Cloudflare KV key `state` | | `worker.js` |

Nothing lives in the memory of the scripts; every run reads its state from files again. The one in-memory structure is the global `failed` array in `ship.sh`.

## 5. Threads, locks, concurrency

- No threads in the scripts. Concurrency is: `ship.sh` starts one background job per server in a wave and waits for each; `run_wave` waits for all.
- `install.lock` in `/var/lib/ansekai-release`: one install from the switch to its health check. Another install waits for it, a start of the server doesn't and leaves the release to it. Waiting for the rooms is before the lock, so `--now` gets past an update that waits.
- `database.lock` there: the migrations of a release and the nightly backup, one after the other. `build.lock` in `/opt/ansekai/build`: one build.
- The unit name `ansekai-ship` (the remote script refuses if it is already active) and the drain request (an earlier `request.json` is kept, so its deadline holds; one that vanishes under a drain is written again).
- `take` copies `release.sh` to a temp file and runs the copy, because the install replaces the installed script while it runs.
- Atomic switches: `switch` renames `current.next` over `current` with `mv -T`; files of root are written as `.part`, synced and renamed (`record`, `place`); a release is synced before it gets its name. The Caddyfile is a new file too, which replaces the old one once `caddy validate` takes it.
- Trap on exit: `install_release` and `update` set `trap undrain EXIT`, so the server takes rooms again on any failure; `finish` of `install.sh` also takes back a release that nobody checked.
- The Worker runs one scheduled invocation per minute; the checks of all servers run in parallel inside it.

## 6. Security boundaries

What is trusted:
- `/etc/ansekai/root.pub`, put there once by the owner. Everything else is checked against it.
- The code of the main's own `release.sh` (used by `ship.sh` to verify before anything from the package runs).

What is checked:
- **Chain**: root key -> key list (signature, sequence not lower than seen) -> release key in the list (not revoked) -> manifest signature -> package sha256, `arch` equals `uname -m`, `glibc` not newer than the machine.
- **Names and numbers**: `release_name` regex, no `..`; `count` accepts only whole numbers from 0 to 2^53 (a value goes into `(( ))`); `seen` accepts 1 to 18 digits; `ask` checks the JSON shape of an answer from a member before anything is written.
- **The database** is the server's, so what root reads from it is input: `network` asks as the role of the server, for 30 s and 64 KB at most, `url_of` turns a member name into `https://host[:port]` or refuses it, and `curl` gets addresses after `--` only. Plain HTTP needs `ANSEKAI_INSECURE_NETWORK=true` in `ansekai.env`.
- **The server's folders** (`/var/lib/ansekai/*`) can be swapped for links or FIFOs by user `ansekai`. Root code writes with `put`, Python with `O_NOFOLLOW` and `O_EXCL`, `.part` files and rename, and reads with `server_file`: `O_NOFOLLOW`, `O_NONBLOCK` and only a plain file. `firewall.sh` and `os-check.sh` read the same way. The server can bring the deadline of a drain closer but not put it off. `test/run.sh` attacks this with a background swapper, links and FIFOs.
- **Caddy's folder** is read with the rights of the user `caddy` (`sync-certs.sh`), and what comes out must be a certificate and a key.
- **What root runs is root's**: a package is packed with owner 0 and unpacked with `--no-same-owner`, a clone is copied as root's, Node.js too. Builds on the server start without the `.next` the pages wrote into. `ship.sh` copies into a new folder of `mktemp -d` that only its user reaches.
- **Backups** are in a folder only root reaches. One goes back as the role of the server, see [README.md](README.md).
- **Python** runs with `-I` in every script, so no file of the folder root stands in is loaded.
- **The setup page** asks for `ANSEKAI_SETUP_TOKEN`: an account on the machine isn't enough to set the server up. `ship.log`, where it shows for a new server, is `root` 600.
- **Members**: `firewall.sh` accepts only IPs and writes each one way, so two spellings of one address are one; IPv4 prefixes /16..32, IPv6 /48..128; more than 256 lines means the file is ignored; a line ufw doesn't take is skipped.
- **Secrets** never go in command-line arguments (they would show in `ps`); they go through env vars, stdin or bash.
- **Network key** for member calls is sent as a header file through process substitution.
- **Downloads**: nghttp3, ngtcp2, the Cassandra driver and Node.js have their sha256 in `install.sh`, Debian of the build container its digest in `release.sh`, the keys of the apt repositories of LLVM and Caddy their fingerprints (`apt_key`). In `.github` the actions are named by commit, the images by digest, Godot by sha512 and the Python packages by the hashes of `e2e-requirements.txt`.
- **Panel and docs** run as `ansekai-web` and `ansekai-docs` and cannot read settings, data or each other. The frontend secret (`ANSEKAI_FRONTEND_SECRET`) proves to the server that a request came through Caddy / the panel; `docs.env` doesn't have it.
- **Guard** (`guard.nft.template`): per-address limits in table `inet ansekai_guard` for 80, 443, TLS port, TCP port (new connections 50/s with burst 100, at most 1024 open) and UDP on 443, TLS port, UDP port (5000 packets/s, burst 10000). Of IPv6 a /64 counts as one address, and the /48 around it has ten times each limit. Cloudflare ranges are accepted first on 80 and 443, on the game ports they are addresses like any other. `sysctl.conf` sets SYN cookies, backlog, `rp_filter`, and `nf_conntrack_max`.
- **Firewall**: ufw rules; SSH ports from `sshd -T` are allowed first; with Cloudflare, 443 is allowed only from Cloudflare ranges.
- **Caddy admin API** is on a unix socket, not port 2019 (tested).

## 7. How it fails and recovers

| Failure | What happens |
| --- | --- |
| A port is taken | `check_own_ports` / `check_ports` stop before any build, name the holder and the option to move it. |
| Any command fails in `install.sh` | `set -e` stops. Every step is repeatable, so run again. |
| New release does not answer, or answers and dies again | `release.sh confirm` goes back (`previous`, its manifest, restart, health) and fails. A start doesn't take that release again, the admin's "Try again" does. |
| The install stops after the switch | `finish` runs `release.sh abandon`: the release before is in place again, a restart only if something ran on the new one. |
| Power lost in the middle of an install | Before the switch nothing changed. After it `trying` is there: the next start runs `confirm`. A take the main asked for goes on after the start, once. |
| A migration fails or its table stays busy | Before the switch: the install ends, the server never stopped. |
| Power lost, disk full while root writes a file | The old file is there, whole. |
| Database down | `health` still counts 503 as alive, so a good release is not rolled back. A node still tells the main of it. |
| Server hangs | systemd kills it after 60 s without watchdog and restarts it (`Restart=always`). |
| Drain never ends | deadline + 2 min, or no status after 30 s, or status older than 60 s: install goes on. |
| `ship.sh` loses SSH | The install runs under `systemd-run`; the watch gives up after 20 lost reads (5 min) but the install continues. |
| A `ship.sh` server fails | The `failed` array stops all later waves. Run it again: a server already on the release works again. |
| Node is off during a release | `ansekai-release-check` takes it at boot once the main approved it, and `ansekai-release-confirm` checks it; failure to reach the network keeps the current release and the server still starts. |
| Cloudflare IP list fails | The last copy is kept; with none, `install.sh` fails. |
| Caddy reload hangs | 120 s timeout, then a real restart; still not active: last 15 journal lines and fail. |
| Certificate not ready | Install tries 36 x 5 s, then prints a hint; the hourly timer tries again. |
| A lying member | Its answer is left out when the signatures don't hold, its package when the hash doesn't, and the next member is asked. |
| A Caddyfile that Caddy doesn't take | The old one stays, `install.sh` fails with what Caddy says. |
| Backup fails | The `.part` file is removed, the newest three dumps stay whatever their age, and the admins get an alert; so they do when no good one came for two nights. |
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
| `test/run.sh` | 26 steps in two Debian 13 containers (`main`, `node`) with systemd: first install with its setup code and the owners of its files, waiting for rooms, `--now`, releases that never answer or keep dying, a failing migration, half an install, power cuts, rollback by hand, restart cleanup, repeat run, forged package, firewall members, `push.sh` on a release server, IPv6 blocks, roll-out by `take.json`, starts with approved, held back and broken releases, a take over a reboot, two updates at once, upstream Caddy, lying members, member names that aren't addresses, lying `status.json`, old-state tricks, symlink swapper, FIFOs, backup and restore, Caddy admin socket, panel and docs isolation, and `install.sh --release` on the main: a good release goes to the nodes, a broken one stays there. |
| `test/stub/main.py` | Fake main on port 8080 (`PORT`) serving `/api/network/release` and the package; `/tmp/lie.json` (`LIE`) makes it lie. |
| `test/stub/server.mjs`, `docs.mjs` | Fake panel, fake docs that ask the server for their pages. |
| `watch/worker.test.mjs` | Alert once / remind after 30 min / resolved; 3 asks; 503 with `failing`. Run: `node --test`. |

Rule: after any deploy change run `test/run.sh`. It asserts on log lines, not time, because `install.sh` can wait 3 minutes for a certificate.

## 10. How to add or change

1. **New `install.sh` option**: add the variable near `panel_port`, the `case` branch, validation, the `cat >"$CONF"` block (to remember it), and use it (`set_env`, templates, `ufw`, `check_own_ports`). A template needs an `@FOO@` placeholder and a `sed -e`.
2. **New unit or timer**: add the file to `systemd/`; add its name to the `systemctl enable` line; add it to the unit list in `uninstall.sh`; if it runs a script, add an `install -m 755` line in the Services section and remove it in `uninstall.sh`.
3. **New manifest field**: add it in `sign_manifest`; read it with `field` (use `count` for numbers); old servers ignore unknown fields; add a step to `test/run.sh`.
4. **New root script touching the server's folders**: copy the pattern of `os-check.sh` (read with `O_NOFOLLOW`, `O_NONBLOCK` and `S_ISREG`, write a `.part` and rename), or use `server_file` and `put` in `release.sh`; add the folder to the swapper test in `test/run.sh` and try a FIFO.
5. **New alert channel**: add a branch in `send` of `watch/worker.js`, a test with `pretend`, and document the variable in `watch/README.md` and `wrangler.toml`.
6. **New port**: also touch `check_own_ports`, the `ufw` section, `guard.nft.template` placeholders and `uninstall.sh`.
7. **Newer Node.js**: take `SHASUMS256.txt.asc` of the version from nodejs.org, check it with the keys of [nodejs/release-keys](https://github.com/nodejs/release-keys) (`gpg --verify`), and put the version and the sums of `linux-x64.tar.xz` and `linux-arm64.tar.xz` in `install.sh`. CI reads them from there.
8. **Newer images**: the digest is the one the registry gives for the tag (`docker buildx imagetools inspect debian:13`). Debian is in `release.sh` and in `.github/workflows/backend.yml`, the other two only there.

Do not: write the server's folders with plain `>`; read them or the database without the checks above; put secrets in arguments; make `ship.sh` use the package's own `release.sh`; let `firewall.sh` follow links; make `health` stricter than "any HTTP answer"; end an install without `confirm`, `go_back` or `abandon`; write a migration that takes something away the release before still uses.
