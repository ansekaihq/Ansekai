# deploy — part 1: install, release, ship, scripts, tests and the watcher

## What this part is

`Ansekai/deploy` is the folder that puts Ansekai on a real Linux server and keeps it updated. Ansekai is the game backend (a C++ server plus a Next.js site with the admin panel). Tsunagi is the io_uring network engine the server is built on, Kura is the object store, Docs is the docs site. All four live side by side as folders: `Ansekai`, `Tsunagi`, `Kura`, `Docs`.

The files in this chunk are mostly bash scripts. They do five jobs:

1. **Install** a server from source (`push.sh` + `install.sh`) or from a signed package (`install.sh --package`).
2. **Release**: the "main" server (the first server of a network, the one that owns the admin side) builds the code once inside a Debian 13 container, packs it, and signs it (`release.sh`, `release-keys.sh`). Other servers ("nodes") only install the package, they never build. `ship.sh` sends the package to nodes. A node can also pull it itself (`release.sh update` / `take`).
3. **Small timers** that run on every server: nightly database backup with its locked copy (`backup.sh`), the copies of other servers (`copies.py`), firewall for other members (`firewall.sh`), security-update counter (`os-check.sh`), certificate copy (`sync-certs.sh`).
4. **Test and watch**: `test/run.sh` runs the whole deploy in two Debian containers; `watch/worker.js` is a Cloudflare Worker that pings every server from outside and sends alerts.
5. **Addresses for games**: `ses.sh` makes in an AWS account what the main needs to send the mails of games over Amazon SES.

The files that are not in this chunk but are used by it: `Caddyfile.template`, `Caddyfile.docs.template`, `ansekai.env.template`, `errors/502.html`, `guard/guard.nft.template`, `guard/sysctl.conf`, `systemd/*` (units), `README.md`. Where a script reads them, I say so.

Words used below:
- **main / node**: main is the network's first server, it builds and signs releases. A node is another server of the same network.
- **room**: a running game session on a server (see the rooms module). A server "drains" by taking no new rooms and waiting until old ones end.
- **manifest**: a small JSON file that names a release package, its sha256, version, sequence and signer. It is signed.
- **sequence**: a number that only goes up. A server remembers the highest it saw and refuses older ones (this blocks "old release" attacks).
- **root key**: an Ed25519 key kept on the owner's own computer. It only signs the list of release keys.
- **release key**: an Ed25519 key kept on the main. It signs every manifest.
- **Caddy**: the web server in front; it gets Let's Encrypt certificates and proxies to the panel and server.

## How it works from start to finish

First install (source mode):

```
your computer                         server (root over SSH)
-------------                         ----------------------
push.sh root@ip --domain .. --email ..
  rsync Ansekai Tsunagi Kura (Docs) ->  /opt/ansekai/src/...
  ssh -t ... install.sh <options>   ->  install.sh
                                          checks ports, OS, kernel
                                          apt packages, Caddy, clang
                                          builds nghttp3, ngtcp2, cassandra driver -> /opt/ansekai/deps
                                          Node.js -> /opt/ansekai/nodes/v<version>, node leads to it
                                          users, folders, PostgreSQL role + database
                                          writes /etc/ansekai/ansekai.env (with the setup code), panel.env, docs.env
                                          builds server + panel (+docs)
                                          installs scripts + systemd units + guard (nftables)
                                          writes /etc/caddy/Caddyfile, reloads Caddy
                                          ufw rules, certificate copy, restarts services
```

Release flow (many servers):

```
main:  install.sh --release
         -> release.sh build   (podman, Debian 13, install.sh --build-only inside)
              -> package ansekai-<time>.tar.gz + .glibc
              -> sign_manifest -> release-N.json (+ .sig), built.json leads to it
         -> release.sh drain   (main takes no new rooms, waits)
         -> release.sh apply manifest --no-restart
              -> unpack -> scripts/migrate.sh of the release (the old server still serves) -> "trying" -> switch
         -> services, Caddy, ... restart
         -> release.sh confirm ; good: latest.json leads to it, the nodes get it. Bad: the release before comes back
            stopped anywhere in between: release.sh abandon, or the next start of the server confirms

main:  ship.sh root@node1 root@node2 ...     (canary first, then waves)
         scp package + manifest + keys + release.sh
         ssh: verify with the main's release.sh, unpack only deploy/ folder,
              systemd-run  release.sh install  -> drain -> install.sh --package -> confirm

node (auto): release-take.path sees take.json -> release.sh take -> update
             -> find_release asks main/members -> verify -> drain -> install_release
node boot:   ansekai-release-check.service -> release.sh update --boot  (puts nothing in place)
             after the start: ansekai-release-take.service -> release.sh take -> update --approved -> like a rollout
             a release never checked: ansekai-release-confirm.service -> release.sh confirm --started first
```

Trust chain on a server: `/etc/ansekai/root.pub` (given once by hand) verifies `release-keys.json`; a key in that list verifies the manifest; the manifest's sha256 verifies the package.

## Files

### `Ansekai/deploy/install.sh` — sets up or updates one server

One long script, run as root. Every step can be repeated. It remembers its options in `/etc/ansekai/install.conf` and loads that file at start, so a run with no options is an update. Modes (the variable `mode`): `source` (default, builds here), `release` (`--release`, main builds a package and installs it), `package` (`--package <manifest>`, install a signed release), `build` (`--build-only`, used inside the container: only builds). The script is a straight line of steps, with a few helper functions defined along the way.

#### Header variables and constants
Set at the top: `SRC=/opt/ansekai/src`, `DEPS=/opt/ansekai/deps`, `NODE=/opt/ansekai/node`, `NODES=/opt/ansekai/nodes`, `DATA=/var/lib/ansekai`, `ETC=/etc/ansekai`, `CONF=$ETC/install.conf`, `DEPLOY=$SRC/Ansekai/deploy`. Versions with sha256 checks: `CLANG=21`, `NGHTTP3=1.18.0`, `NGTCP2=1.25.0`, `CASSANDRA=2.17.1` (each with `_SHA`), `NODE_VERSION=24.24.0` (`NODE_X64_SHA`, `NODE_ARM64_SHA`). `LLVM_KEY` and `CADDY_KEY` are the fingerprints of the keys of two apt repositories. Option variables with defaults: `domain`, `email`, `docs`, `region=Europe`, `firewall=true`, `cloudflare=false`, `game_domain`, `panel_port=3000`, `docs_port=3001`, `docs_api_port=3002`, `server_port=4000`, `tls_port=4443`, `tcp_port=4001`, `udp_port=4002`, `members`, `local_certs=false`. After `. "$CONF"` they take last run's values. Never remembered (reset every run): `take_ports`, `now`, `update_caddy`, `mode`, `manifest`. `old_tls_port/old_tcp_port/old_udp_port` keep last run's game ports so the firewall can close them if they moved. `set -euo pipefail` and `shopt -u patsub_replacement` (so a `&` in a replacement text stays a `&` on bash 5.2).

#### `say`
Prints a bold `== title` line. Used between steps.

#### `fail`
Prints a red `error:` message to stderr, keeps it in `reason` and exits 1. Used everywhere for checks.

#### `finish`
The trap of the script's exit, whatever ended it. A lost terminal doesn't: before the options are read the script starts itself again with its output in `/var/lib/ansekai-release/install.log` (`root` 600, the run before in `.log.1`) and a `tee` that alone shows it, and ignores the hang-up of the terminal. Ctrl+C ends the work and gets here. What a unit or `ship.sh` started has a log already and skips that. When a release is in place and wasn't checked yet (`unchecked`), it runs `release.sh abandon` and ends the log with `reason`, because the last line is what the admin of the main reads about a node that failed. Then `release.sh undrain` when the server was drained (`drained`). At the end its file in `packages` goes when `dpkg --audit` finds nothing and Caddy is there. After a `confirm` that failed there is nothing to take back, and its own last line stays the last; nor after one that ended with 75, the release stays on trial.

#### `port_owner`
`port_owner <port> [udp]` prints `"name pid"` of the program that listens on the port, empty if none. Uses `ss`. A free port must not stop the script, so it ends with `|| true`. Called by `check_ports` and `check_own_ports`.

#### `check_own_ports`
Checks the ports of Ansekai: eight checks in all (panel, docs and the docs API only if `--docs`, server, game HTTPS on TCP, WebTransport on UDP of the TLS port, game TCP, game UDP). If another program holds one, it lists it with the option that moves it (for example `--panel-port`) and exits 1. A port held by a unit whose name starts with `ansekai-` is skipped (the old run's service will restart on the new build), and so is Caddy on the port of the docs API. Why: a taken port would only show after the long builds.

#### `check_ports`
Caddy needs 80 and 443. Finds who holds them. If it is `caddy`, fine. If it is nginx, apache2/httpd or lighttpd, the script knows the service name. With `--take-ports` (variable `take_ports`) and only known web servers, it runs `systemctl disable --now` on them. Otherwise it prints what holds the ports, how to stop it, and exits 1. An unknown program is never touched. It is called twice: before the builds, and again right before Caddy is started (after the Caddyfile is validated).

#### Option parsing loop
A `while/case` over arguments: `--domain --email --docs --no-docs --region --panel-port --docs-port --docs-api-port --server-port --tls-port --tcp-port --udp-port --no-firewall --cloudflare --no-cloudflare --game-domain --take-ports --now --update-caddy --members --local-certs --release --package --build-only`. Unknown option: `fail`. `--package` runs `readlink -f` on the manifest path. `--no-cloudflare` also clears `game_domain`.

#### Validation block
- Must be root.
- `--domain` and `--email` are needed unless `mode=build` (they may come from `install.conf`).
- `--cloudflare` needs a `--game-domain` different from the domain (Cloudflare only carries HTTPS on 443, game ports need a name that is not proxied).
- Each port is a number 1..65535 and not 80/443.
- Each `--members` entry must be an IP (v4 or v6, optional `/prefix`); names are refused because the firewall would need DNS.
- The panel, docs, server, TLS and TCP ports, and with `--docs` the docs API port, must be different numbers; `udp_port` must differ from `tls_port` (WebTransport uses UDP of the TLS port).
- `RELEASE` is set to the `release.sh` next to this script.
- With `/etc/ansekai/hold-release` there, `--release` and `--package` fail before anything is written.
- Every file of root is written with `put <path> <mode> <owner>`, from stdin: a new file with its mode and owner, synced and renamed over the name. A link to a plain file is followed; one to `/dev/null` is something the admin switched off, like a masked unit, and stays. A run that is cut off leaves the file of before or the new one; `ansekai.env` has settings that are nowhere else. `fetch` is `curl` for downloads, a line that carries nothing for a minute ends it, and one that broke is tried four times more. `apt-get` is a function that waits for the locks of apt, the system looks for its own updates after a start, and tells needrestart of Ubuntu to restart nothing (`NEEDRESTART_MODE=l`). `turn_on [--now] <units>` and `start_anew <unit>` leave a masked unit alone and clear what systemd counted of failed starts. `as_postgres` runs a command as `postgres` without the lock of the install.
- In `source` mode, refuse if `/opt/ansekai/src` is a symlink (the server installs releases; building in place would write into a release).

#### Writing `install.conf`
Unless `mode=build`, writes all remembered options to `$CONF`. The region is written with `printf %q` so "North America" survives.

#### Copying code into `SRC`
`here` is the repo folder two levels above this script. In `source` mode, if the script runs from somewhere other than `SRC`, it installs rsync if missing and rsyncs `Ansekai`, `Tsunagi`, `Kura`, `Docs` (also `Ansekai-Docs` renamed to `Docs`) into `SRC`, excluding `.git`, `build`, `node_modules`, `.next`, `.env*`, `automation`, `build.sh`, `/SDKs/`, `/backend/storage/`, `/backend/cache/`, `tsconfig.tsbuildinfo`. `--delete` is used, so the target mirrors the source, and `--chown=root:root` makes the copies root's. After it, also when `push.sh` brought the code, `chown -R root:root` runs over `SRC`: root builds and runs what is there, so the user who owns the clone doesn't own it on the server. In `source`/`build` mode `Ansekai`, `Tsunagi`, `Kura` must exist under `SRC`; `--docs` needs `Docs`.

#### OS and kernel checks
`/etc/os-release` must say Debian or Ubuntu. Kernel must be 6.0 or newer (io_uring multishot receive). Ports are checked before this (not in build mode).

#### The release tool first
`bring_tools`: takes the lock of the install, runs `release.sh verify` on the manifest, puts the units `ansekai-release-*` and then `/usr/local/sbin/ansekai-release` in place from the folder of the running script (`put`), `daemon-reload`, and gives the lock back. In `package` mode before the first package, in `release` mode once the release is built and signed; a new server has no older tools and skips it. Why: whatever stops the install after this, the next start is one of the new tool, which knows a release on trial, finishes apt and goes on with a take. The one of 1.18 knows none of that. And why the check first: the tools of a release this server refuses would stay. For the same reason `verify` runs once at the very beginning in `package` mode, before the options are written, and `release.sh storage` right after it.

#### `apt-get`
A function over the program: waits for the lock of apt, keeps `needrestart` from restarting anything, tries `update` again and gives apt no lock of the install (`8>&-`). Its first call in a run makes the file `/var/lib/ansekai-release/packages/<process id of the script>` and runs `release.sh mend-packages`.

#### Packages
`apt-get install` with a list per mode: build (compilers, cmake, ninja, dev libs), package/release (runtime packages incl. `postgresql`, `caddy`), source (both). Then OpenSSL must be 3.5+ (QUIC, Argon2 need it), else `fail`.

#### `apt_key`
`apt_key <url> <fingerprint> <file>`: downloads the key of an apt repository, checks that the file holds exactly one key and that it has the fingerprint named in this script (`LLVM_KEY`, `CADDY_KEY`), and writes it to `<file>` as a keyring. Else `fail` with the key it got. The key comes from the same place as the packages, so the script has to know it already.

#### Caddy from its own repository
If `mode=package` and the verified manifest has `"caddy": "upstream"`, `update_caddy` becomes true. With `--update-caddy` and no source list yet: adds the Caddy apt key (`apt_key`) and writes the list, downloads the package first, removes the distro Caddy, installs the new one (`--force-confold` keeps config). With the list already there: just installs. Then if the list exists, Caddy must be 2.10 or newer (X25519MLKEM768 post-quantum key exchange), else `fail`.

#### clang
In `source`/`build` mode, if `clang++-21` is missing: use apt.llvm.org if it has a branch for the distro codename, otherwise the distro `clang` which must be 19+ (C++23).

#### `build_library`
The libraries step (these three calls and the `ngtcp2` check) runs only in `source` and `build` mode; `package` and `release` servers get the libraries from the package (`deps/lib`).

`build_library <name> <version> <url> <sha> <pkg-config module> [cmake args]`. If `pkg-config` already reports that exact version, prints "is there" and returns. Otherwise downloads the tar to `/opt/ansekai/downloads`, checks sha256, extracts to a temp dir, builds with CMake+Ninja for `DEPS` with RPATH `$DEPS/lib`, installs into a folder beside it, writes each file as `<name>.new` beside its place, syncs, and gives all of them their names with one rename each, the `pkgconfig` files that say the version last; so a server that runs keeps its libraries, none is ever missing and a cut in between builds the library again. Removes the temp dir. Called for nghttp3, ngtcp2 (with OpenSSL backend) and the Cassandra driver (`-Wno-error`, policy minimum 3.5). After, `libngtcp2_crypto_ossl` must exist. The libraries stay out of system paths (`/etc/ld.so.conf.d/ansekai.conf` is removed) so the distro curl does not load them.

#### Node.js block
Picks `x64` or `arm64` from `uname -m`. The version (`NODE_VERSION`) and the sha256 of both archives (`NODE_X64_SHA`, `NODE_ARM64_SHA`) are in the script, how they get there is in [ARCHITECTURE.md](../../../deploy/ARCHITECTURE.md) section 10. `get_node` returns when `$NODES/v<version>/bin/node` is root's and says that version. Otherwise it downloads, checks sha256, removes what cut runs left (`.part.<process id>.*` of a process that is gone), extracts into such a folder with `--no-same-owner` (the archive names an owner of its own; without `include` on a server that builds nothing), runs `node --version` there, syncs, and only then renames it to `v<version>`. Of what tar says the first three lines are shown. When any of that fails the install ends and the pages keep the Node.js they have. `node` itself is turned by `release.sh` (`turn_node`) together with the release, in source mode after the build. In the container of a build `NODES` is `$NODE`, a mount of the main, and older versions in it go. The folder of the version is first in `PATH`.

#### `get_age`
Brings [age](https://age-encryption.org), the program that locks the copies for other servers, to `/opt/ansekai/age/age`. The version and the sha256 of each archive are in `age.sha256` beside the script; the sums were checked with the public log of age (Sigsum) before they came there. Only the program itself is taken out of the archive, tried, synced and renamed. An install goes on when it can't be brought: a server without a backup key doesn't need it, and on one that has a key the note at the end says so. The age of Debian 13 and Ubuntu 26.04 is too old, it has no keys that hold against a quantum computer.

#### `build_code`
Builds the server with CMake/Ninja (target `ansekai`, clang 21, release, `CMAKE_BUILD_RPATH=$DEPS/lib`), then the panel (`frontend`) with `build_site`, then Docs if `--docs` or (build mode and `Docs` exists).

#### `build_site`
`build_site <folder> <settings file>`: in a subshell, loads the env file (if present) with `set -a`, then `npm ci` and `npm run build`. Next.js reads settings at build time. Except in build mode `.next` is moved away and removed first: the pages wrote into it as their own user and may still do, and root builds on nothing they left. In build mode (`--build-only`), `build_code` runs and the script exits 0.

#### Account and folders
Creates system user `ansekai` (home `$DATA`), and `ansekai-web` and `ansekai-docs` (no home; they run the panel and the docs, so a hole in a page reaches neither settings nor data, and one in the docs not the panel). Makes `$DATA` as root and `storage`, `cache` and `update` in it with the rights of `ansekai` (`runuser`), so a link in there gives root nothing to follow. A folder stays, and a link that leads to one is never touched, there may be files in it; a disk of the storage that is away ended the run at its beginning; anything else under those names is renamed to `<name>.aside-<time>`, a new folder is made and the end of the install says it once more (`notes`). `chown -R` of `$DATA` has half an hour, and files that go meanwhile are no error. Makes `$ETC/tls`. `$DATA` is `ansekai:ansekai` 750; `$ETC` and `$ETC/tls` are `root:ansekai` 750.

#### Secret key
Right after the folders: if `$ETC/secret.key` is missing or empty, `openssl rand -hex 32` writes a new key into it (`put`, `root:ansekai` 640) and the script prints `wrote $ETC/secret.key, back it up apart from the backups of the database`. An existing key is never replaced, because what it locked cannot be opened without it. Then the file is `root:ansekai` 640. The server reads it at the start (`ANSEKAI_SECRET_KEY_FILE`, default `/etc/ansekai/secret.key`) and uses it to lock the secrets in the database (`site_settings`, the node secrets in `network_members`, the admin authenticator secrets in `users`). The nightly dump does not hold the key: back the file up apart from the database backups, because a backup that leaks with its key gives both, and give a server that gets a copy of the database the same file. The packages of every mode except `build` include `python3-cryptography`, so `release.sh` can open the locked network secret.

#### The key that signs the copies
`$ETC/backup-sign.key` (Ed25519, `root:root` 600) is made once, its public half `backup-sign.pub` is written on every run. An existing key stays: the servers that keep the copies know its public half from the owner, a new one is a stranger to them until `restore.sh keys` ran again.

#### Release mode steps
If `mode=release`: `release.sh build "$here"`, manifest is what `/opt/ansekai/releases/built.json` leads to. Unless `--now`, runs `release.sh drain` so the main's rooms end first (`finish` lets it take rooms again). Then (every mode except build) runs a full `apt-get upgrade` (with `--force-confold`, `NEEDRESTART_MODE=l`) and the `ansekai-os-check` script if installed. For `release`/`package` it then takes the lock `/var/lib/ansekai-release/locks/install` until it ends, a second install waits for it up to two hours and says so, and sets `ANSEKAI_INSTALL_LOCK` for the scripts it runs. After the database section, `release.sh apply "$manifest" --no-restart` runs the migrations and puts the files in place; the restart happens later. Before that `get_node` looks once more, another install may have tidied its folder away while the rooms ended. Right after `apply`, `release.sh system changes` says that the settings, scripts and units around the server are of no release for now.

#### PostgreSQL and `ansekai.env`
`systemctl enable --now postgresql`. If `$ETC/ansekai.env` does not exist, it is made from `ansekai.env.template`, replacing `@DOMAIN@`, `@REGION@` and `@PASSWORD@` (24 random bytes in hex). Done with `umask 027`; file is `root:ansekai` 640. Secrets are put in by bash, never as an argument (ps shows arguments). Then the database password is read back from `DATABASE_URL` (must look like `postgresql://ansekai:<pw>@...`, else `fail`), and the role `ansekai` is created or altered (`ALTER ROLE ... PASSWORD`) via psql stdin, so a restored database or old role still matches the file. The database `ansekai` is created if missing (owner `ansekai`).

#### `set_env`
`set_env NAME VALUE`: if `NAME=` is in `ansekai.env`, replaces the line (through awk's environment so secrets are not arguments); otherwise appends. Used to set `ANSEKAI_PUBLIC_URL`, `ANSEKAI_NODE_NAME` (`game_domain` or `domain`), `ANSEKAI_PORT`, `ANSEKAI_TLS_PORT`, `ANSEKAI_TCP_PORT`, `ANSEKAI_UDP_PORT`, and once `ANSEKAI_FRONTEND_SECRET` (random 32 bytes hex). Everything else the owner wrote stays.

#### `answer_of`
`answer_of "<SQL>"`: asks the database a yes or no as the role `ansekai` of `DATABASE_URL`, never as postgres, for 30 seconds at most. Prints the first letter of the answer, `t` or `f`, nothing when the database doesn't answer. The password goes in the environment.

#### `waits_for_setup`
True while the setup page of this server wasn't done: the database has no `site_settings` yet (a new server), or its `setup_done` is false. A database that doesn't answer counts as set up, so an update never shows a code by mistake.

#### Setup code
`ANSEKAI_SETUP_TOKEN` in `ansekai.env` is what the setup page asks for, so an account on the machine isn't enough to set the server up. If it is empty and `waits_for_setup`, 24 random bytes in hex are written with `set_env`. It is made once and kept; a server that was set up before gets none.

#### `panel.env` and `docs.env`
Rewritten every run, `root:root` 600, `docs.env` only after Caddy runs with the door it names: until then the docs go on with the settings of before, which lead to the server itself or to the same door. They hold `PORT`, `HOSTNAME=127.0.0.1`, `ANSEKAI_BACKEND_URL` and `ANSEKAI_TRUST_PROXY=true`; the panel also `ANSEKAI_FRONTEND_SECRET`, the docs `ANSEKAI_SITE_URL`. systemd reads them as root before starting the pages. The secret proves to the server that a request really came from Caddy / the panel. The docs don't get it: their `ANSEKAI_BACKEND_URL` is `http://127.0.0.1:$docs_api_port`, where Caddy lets only `GET /api/docs` and `/api/docs/page` through and adds the secret itself.

#### Source mode build
After the env files, if `mode=source`: `build_code`, then `scripts/migrate.sh /opt/ansekai` while the server before still runs, then chown `.next` of the panel to `ansekai-web` and of the docs to `ansekai-docs` since Next.js writes its cache while running.

#### Services section
Installs `release.sh` -> `/usr/local/sbin/ansekai-release` and the units first, now the ones of the release that was put in place. Then `sync-certs.sh` -> `ansekai-sync-certs`, `backup.sh` -> `ansekai-backup`, `copies.py` -> `ansekai-copies`, `os-check.sh` -> `ansekai-os-check`, `firewall.sh` -> `ansekai-firewall`. Writes `$ETC/domain`, and `$ETC/game-domain` (or deletes it). With `--cloudflare`, downloads Cloudflare IP lists (`ips-v4`, `ips-v6`) with 20 s timeout; a failed download, or one with a line that isn't an address range, keeps the last list; no list at all is `fail`. Defines `cloudflare_ranges` (prints both lists on one line).
Installs `guard/sysctl.conf` as `/etc/sysctl.d/90-ansekai.conf` and builds `$ETC/guard.nft` from `guard/guard.nft.template` (replacing `@TLS_PORT@`, `@TCP_PORT@`, `@UDP_PORT@`, plus Cloudflare sets `cloudflare4/cloudflare6` in table `inet ansekai_guard` when enabled). Installs every file in `systemd/` into `/etc/systemd/system`, `daemon-reload`, enables `ansekai-backend ansekai-panel ansekai-certs.timer ansekai-backup.timer ansekai-guard ansekai-release-check`, and `enable --now ansekai-release-take.path`. Makes the first `backup.json` when there is none, so nights without a backup are counted from the install on. Disables `apt-daily-upgrade.timer` (system updates now go in with a release after rooms end), installs `os-check.sh` and `firewall.sh` as `ansekai-os-check` and `ansekai-firewall`, enables their timers, installs `nftables` if needed, restarts `ansekai-guard`. Docs service: enabled if `--docs`, else disabled and stopped.

#### Caddy section
Writes `/opt/ansekai/errors/502.html` from the template (`@DOCS_URL@`). Builds `/etc/caddy/Caddyfile` from `Caddyfile.template` with `@DOMAIN@ @EMAIL@ @SERVER_PORT@ @PANEL_PORT@ @TRUSTED@ @LOCAL_CERTS@ @FRONTEND_SECRET@`. With Cloudflare, `@TRUSTED@` becomes `trusted_proxies static <ranges>` and `client_ip_headers CF-Connecting-IP`. The panel and the docs always get the real host in `X-Forwarded-Host {hostport}`, the sitemap, `robots.txt` and share links are written with it. With `game_domain`, adds a site block redirecting that name to the main domain (only to get its certificate). With `--docs`, appends `Caddyfile.docs.template` (`@DOCS@ @DOCS_PORT@ @DOCS_API_PORT@ @SERVER_PORT@ @FRONTEND_SECRET@`): the site of the docs and the door their pages come through. All of it goes into a new file of `mktemp` beside the old one, `root:caddy` 640 from the start because it holds the frontend secret; `caddy validate` checks it there, and only a good one is renamed over `/etc/caddy/Caddyfile`. Then `check_ports`, `systemctl enable caddy`, then `timeout 120 systemctl reload-or-restart caddy`; if that fails or Caddy is not active, a real restart (a reload once hung forever on a refused ACME certificate). If still not active it prints the last 15 journal lines and `fail`s.

#### Firewall section (only if `firewall=true`)
Installs `ufw`. Allows every SSH port found by `sshd -T` first (default 22) so you are not locked out. Deletes rules of game ports that moved. Allows 80/tcp. Deletes old `ansekai-cloudflare` rules (by number, highest first). With Cloudflare: removes the open 443 rules and allows 443/tcp only from each Cloudflare range (comment `ansekai-cloudflare`); otherwise allows 443 tcp and udp. Allows the TLS port (tcp+udp), TCP port, UDP port. `ufw --force enable`, then runs `ansekai-firewall` once to open member ports.

#### Certificate, restarts, health, "Done"
Tries `ansekai-sync-certs` up to 36 times with 5 s sleep (3 minutes). If `tls.env` still does not exist, prints a hint (the hourly timer tries again). In `release`/`package` mode `release.sh system done` writes down whose units and scripts are here now. Restarts `ansekai-backend`, `ansekai-panel`, `ansekai-docs` (if used), starts the cert and backup timers. In `release`/`package` mode runs `release.sh confirm`, which goes back to the release before when the new one doesn't answer; the install then ends with 1. Finally prints the site URLs, while `waits_for_setup` an SSH tunnel hint with the address of the setup page and the setup code (only its place when the output goes to the journal) (until setup is done the site only answers the local machine), the game ports, how to update, and a note that login mails need a mail server in `ansekai.env`.

Callers: run by hand on a server, by `push.sh` over SSH, by `release.sh build` inside the container (`--build-only`), by `release.sh install` (`--package`), by `test/run.sh` (through `ship.sh --new`).

### `Ansekai/deploy/push.sh` — copy code from your computer to a server and run install.sh

Used for the first install and for updates in source mode. Needs only SSH as root on the server. No functions; one flow.

#### Flow
- No arguments: prints lines 2-7 of itself (usage) and exits 2.
- `server=$1`, the rest are options for `install.sh`.
- `root` = two levels above the script. `Ansekai`, `Tsunagi`, `Kura` must exist there. `Docs` goes along if present, else `Ansekai-Docs` is sent as `Docs` (the `Ansekai-Docs:Docs` pair syntax: `from:to`). If neither exists and `--docs` is among the options, it stops.
- `excludes` array: `.git/ build/ node_modules/ .next/ .env .env.local automation/ build.sh /SDKs/ /backend/storage/ /backend/cache/ tsconfig.tsbuildinfo`. So builds, secrets, player files and the SDKs never leave the computer.
- Asks the server first: when `/opt/ansekai/src` or `/opt/ansekai/current` is a symlink it installs releases, and `push.sh` ends with 42 and a message before it copies anything, the files would go into the release that runs. Otherwise makes `/opt/ansekai/src`, then `rsync -az --no-owner --no-group --delete` each repository into `/opt/ansekai/src/<to>/`: the files belong to root there, not to whoever has the number of your user.
- Finally `ssh -t` runs `bash /opt/ansekai/src/Ansekai/deploy/install.sh` with the options passed through `printf '%q '` so a value like "North America" stays one word.

Side effects: writes to the server's `/opt/ansekai/src` (with `--delete`, extra files there are removed). Edge: a server that installs releases is refused before the first file.

### `Ansekai/deploy/release-keys.sh` — the root key tool (runs on the owner's computer, never on a server)

Manages the root key and the signed list of release keys. Files live in `~/.ansekai/release-keys` or the folder `ANSEKAI_KEYS` names: `root.key` (encrypted), `root.pub`, `release-keys.json`, `release-keys.json.sig`.

#### `fail`
Red error, exit 1.

#### `pick_openssl`
Ed25519 whole-file signing needs OpenSSL 3 or newer; macOS ships LibreSSL. It tries `$OPENSSL`, `openssl`, and the two Homebrew `openssl@3` paths, and picks the first whose `version` says `OpenSSL 3` or a higher number. Else `fail` with the brew hint. Result stored in `OPENSSL`.

#### `key_id`
`key_id <pub.pem>`: DER of the public key, sha256, first 16 hex characters. This is the "id" used everywhere (manifest `key` field). Uses `shasum` (macOS) or falls back to `sha256sum`.

#### `init`
Makes the folder (mode 700). Refuses if `root.key` exists (a second root key would leave servers with the old one). Generates an Ed25519 key encrypted with AES-256-CBC (asks a password twice), writes `root.pub`, prints the id and tells you to copy `root.key` and its password away and `scp root.pub` to `/etc/ansekai/root.pub` of the main first.

#### `sign`
`sign <release.pub> [--revoke <id>]...`. Checks the root key exists and the release public key is a valid public key. Runs an embedded Python script that loads or creates the list `{"sequence": 0, "keys": [], "revoked": []}`, refuses to add and revoke the same key in one list, refuses to re-add a revoked key ("a stopped key never comes back"), appends the key if new, adds revoked ids (they must be in the list), increments `sequence`, writes `release-keys.json.new`. Signs the whole file with `pkeyutl -sign -rawin` (asks the root password) and only then moves both into place, so with a wrong password the last list stays with its signature. Copies both files into the current folder, runs `show`, and prints the `scp` + `release.sh keys` commands for the main. The sequence rule: servers accept no list older than one they saw.

#### `show`
Prints `list <sequence>` and each key id marked `signs` or `stopped`.

#### Dispatcher
No args: prints usage lines 2-10, exit 2. `init`, `sign`, `show`, else `fail`.

### `Ansekai/deploy/restore.sh` — the locked copies, from the owner's computer

Bash that also runs on macOS, with `python3`, OpenSSL 3 and SSH. Everything is in `~/.ansekai/backup` (or `ANSEKAI_BACKUP`), and no server ever gets what opens a copy. How a human uses it is in the module's [README](../../../deploy/README.md#copies-on-other-servers).

#### `get_age`
The archive for this computer out of `age.sha256`, checked by its sum, into `~/.ansekai/backup/age`. Always this version, whatever age the computer has.

#### `on`, `BOUNDED`
SSH to a server for so many seconds and with so many bytes of an answer, with `sudo` when the user isn't root. Without an agent and a display (`-a -x`): a server that was broken into could use them. `BOUNDED` is a small Python program that ends the call when its time is over or its answer is too long, and shows the last lines of its errors, cleaned, only when it failed. An answer that goes straight to the terminal is cleaned too, also behind a pipe like `tee` (9 is where the answers for the owner go): a server that was broken into could draw over what the owner has to read, or write into his clipboard. macOS has no `timeout`.

#### `make_key`, `make_keys`
A key pair of `age-keygen` (X25519 with ML-KEM-768). The half that opens copies goes through pipes into `age -p` and is never on a disk as it is. The password is asked once more and has to open the key, else no key was made. Both keys get their names only when both are good. New keys never replace old ones, those open every copy of before.

#### `beside_second`, `know_servers`
`servers` and `backup.pub` are copied beside the second key each time the list changes (`second` remembers the folder), or the owner is told to do it. On a computer without a list `know_servers` takes them from the folder of the key that was named with `--key`. Without that the second key would open copies nobody finds.

#### `keys`, `meet`, `known`
Asks every server first (`ansekai-copies who`), the ones that were named and the others of the last time, and changes nothing when one of them doesn't answer. `meet` checks a name, a key and a role before they go anywhere. A server that signs with another key than last time is believed only when its name is typed; the older key stays in `servers` with the second it was left, the copies from before that are still good. A server that is `--gone`, or whose address answers with another name now, keeps its line with `gone` as its role: nothing asks it anymore, and its copies can still be proved and opened. The order of the list stays until all of them are named in another one. `plan` picks the takers, the first two servers of the list that aren't the one itself, keeps the addresses in `alarms`, and writes what each server gets, which goes to `ansekai-copies set`. Then every server makes its first copy, unless `--later` is given. When one is missing in the end it fails and doesn't say Done.

#### `ask_all`, `check_all`, `list`
Every label of every server, and which of them hold: the signature with the keys this computer knows, a key of before only for numbers below the second it was left, then the shape. Only the fields that are known go on, each a number or a word. Two copies with one number and different labels are told, and one from the future is told and not used: it would stand in front of every good one. `list` prints what is good with the number of each copy, and ends with 1 when a copy is late, missing or not signed as it should be. A server that is gone is never late. The copies in `copies/` on this computer are checked like the ones of a server and stand in the list as `this computer`.

#### `try`, `pick`, `fetch`, `open_copy`
Without a name the main and the node that wasn't opened for the longest time. `fetch` asks the servers that have the copy one after the other until the hash fits, others before the one it is of, and leaves one that gives it too slowly. `open_copy` works in a folder in memory: `age -d`, then `UNPACK`, a Python program that takes only the files it knows, only plain ones and only up to a size. `start_postgres` takes a container without a network, without rights and with its data in memory (Docker or Podman), else the programs of this computer on a socket. The dump goes back and is counted as the user `ansekai`, who has no rights there: a dump of a server that was broken into could start programs as a superuser. At last the secret of the network has to open with the `secret.key` of the copy. `--keep` leaves the opened files and says where. With no server left `fetch` takes the copy that lies here. `thin_out` keeps the last eight of each server, and none older than four weeks but the newest three.

#### `unlock`, `try_files`
`unlock` takes the lock off a copy for `try` and for the way back alike: room in the folder, `age -d` into `UNPACK`, and what the inside says of itself. `try_files` fetches one of the packs with files of players, another one each time, and looks whether the files in it open with the index of the copy. Without `python3-cryptography` on this computer only the pack itself is checked. The index is read line by line with a size for each, whoever wrote it. Nobody gives the list or the pack: an error, and with `--keep` or without any server only a warning.

#### `away`
What `main`, `node` and `move` have in common: the options, whether the name is one of the list and the address one for SSH, and the times at the end (`stage`).

#### `bring`, `here`, `watch`
`bring` puts `scripts/restore-here.sh` on a machine, `here` calls it there. What takes long runs there by itself, `watch` asks for its progress every three seconds and shows its steps. An answer is JSON that is read by name (`word`: only a value of the kind that is asked for) and shown as plain letters. `bring` also asks for a key of SSH that works without a question, a password would be asked for every few seconds. Ctrl+C ends the script and is never the answer of a server; `unfinished` holds what the owner has to know then, like that both machines stand still.

#### `KEEPER`, `remember`, `finish`
The work is done by a second Bash (`ANSEKAI_RUN` is its folder). `KEEPER`, a few lines of Python, starts it, ends it at once on Ctrl+C, a lost terminal or SIGTERM, and then has `finish` look after what is left: the opened copy, the PostgreSQL that was started for it, the folder of the run, and the words of `unfinished`. Bash can't do that for itself: between the two programs of a pipe its trap waits for one that never starts. What `finish` has to know is written into the folder with `remember`.

#### `machine`, `doors`, `is_off`
The looks before anything changes. `machine`: the system and its PostgreSQL, the room, the clock, the ports, whether something is on it, and which run it is in already. `doors` knocks at the ports from this computer and, for the ports between servers, from another server, while `restore-here.sh doors` answers there. `is_off`: the old machine doesn't answer over SSH, no other server hears it (`others`, `from_others`; a single one that does is asked again and can be left out by its name), and the owner types that it is off. The same look comes once more right before the server starts on the new machine, and with the question when the run had been cut: days may lie in between. `from_others` believes numbers only inside of bounds and names the server that said another one.

#### `settings_of`
Reads `install.conf` and `ansekai.env` of the copy as text and writes both anew: options for `install.sh` that fit their pattern, and the values of known names into `ansekai.env.template`. What isn't known is named and left out, and so is a name that leads to another server of the owner: the tool would tell him to point it at the new machine. A move compares the settings of the last copy with the ones the owner saw (`settings_sum`). Then `secret.key`, the key that signs copies unless `--sign-out`, and out of `certificates.tar` the plain files for the names of this server.

#### `pick_release`, `get_package`
Asks the servers for their release (`ansekai-copies release`), checks the list of release keys with `root.pub` of this computer, the newest list counts for all of them, then each manifest. The highest number wins, not one for another processor nor one that is older than what the server ran: that is looked at before any question, with the two ways on in the message. In a move only the old machine gives the manifest, and every server its list of keys. The package comes over this computer and stays in `releases/`.

#### `bring_back`, `hand_over`, `send_files`, `settle`
The way of `main` and `node`: the looks, the copy, the questions, for a main the paper (`paper.sh`), one tar to the machine (`hand_over`), the package, the packs from whoever has them (`send_files`), then `install` and `finish` there. `settle` is the end for all of them: the line in `servers` gets the new address, then DNS (`wait_for_names`), the certificate, which the game ports get at once, whether the others hear it, whose copies it keeps, and its first copy. A node that gave up its keys with `--sign-out` gets its code here (`join_again`). `last_words` says what to do with the old machine. When the machine holds half a run, the same command goes on with that copy. `names_of` tells the names that lead to the machine itself from the ones Cloudflare stands in front of: nobody can see where those lead, so they are only named, and the certificate is looked at on the game port.

#### `move`, `back`, `done_moving`
`move` prepares the new machine with a copy of the living server, asks once more, lets the old one leave (`work leave`), and goes on only when that one says that it stands still for this run. `moves/<name>` on this computer knows the run and both machines. A second run with less time for the rooms brings their end closer, with the same or more it only looks on (`ends_sooner`). `back` lets the old machine `halt` first, then stops the new one, or empties it when nothing ever started there, and lets the old one `stay`. `done_moving` looks whether the server runs there, its name leads there and another server hears it, before it empties the old machine.

### `Ansekai/deploy/release.sh` — build, sign, verify, install, roll back and roll out releases

The biggest script. One file with many commands (see `case "$command"` at the bottom). It runs on the main and on every node. As root it first calls `own_state`.

#### Constants
`ROOT=/opt/ansekai`, `RELEASES=$ROOT/releases`, `WORK=$ROOT/build` (the container's build tree and caches), `ETC=/etc/ansekai`, `STATE=/var/lib/ansekai-release` (root's own state folder: the server user cannot write here), `OLD_STATE=/var/lib/ansekai/release` (where older versions kept state, which belongs to the server user so it is distrusted), `UPDATE=/var/lib/ansekai/update` (the server user's folder where `request.json`, `status.json`, `take.json`, `take-state.json` live), `CONF=$ETC/install.conf`, `IMAGE=docker.io/library/debian:13@sha256:...` (the digest, so a moved tag changes nothing), `MAX_PACKAGE` = 1 GiB (the most `curl` takes for a package), `KEEP=/run/ansekai-keep-release` (the next start looks for no release). Every `python3` runs with `-I`: no module is loaded from the folder root stands in.

#### `say` / `fail`
Same as in install.sh.

#### `attempt`
`attempt <function> [args]` runs something whose failure isn't the end of the script and leaves the exit code in `outcome`. It runs in a subshell with `set -e`, called as a line of its own: in `if f`, `f ||` or `f &&` bash goes on after every error inside of `f`.

#### `clear_away`
`clear_away <path>`: `rm -rf` for `AWAY` seconds (60, before a start of the server 10) and without an error, for things another user owns and may still write to.

#### `field`
`field <json> <key>` prints a field of a JSON file (empty if missing). Via python3.

#### `count`
`count <json> <key>` prints a whole number from 0 to 2^53, else exits 1. Why: the value goes into `(( ))`, where text like `a[$(cmd)]` would run as root and a huge number would wrap around. Only real ints pass. `/dev/stdin` works as the file.

#### `server_file`
`server_file <path> [maxbytes=4096]` prints the start of a file in a folder the server writes. Python opens the folder and the file with `O_NOFOLLOW`, the file also with `O_NONBLOCK`, and reads only when what it opened is a plain file. So a link gives nothing and a FIFO holds nobody, whatever the server swaps in and whenever. Prints nothing when it can't read. Used for `take.json`, `request.json`, `status.json` and the old state folder.

#### `key_id`
Same idea as in release-keys.sh with `sha256sum`.

#### `seen`
`seen <name>` reads `$STATE/<name>` (`release` or `keys`) = the highest sequence this server saw; default 0. An empty file, which a power cut could leave of an older version, counts as what this server has (`running`, or its key list). Must match `^[0-9]{1,18}$` or `fail`.

#### `release_name`
Regex check for a release name: `^[0-9A-Za-z][0-9A-Za-z._+-]{0,63}$` and no `..`. The name goes into paths, so it must be safe.

#### `is_release`, `answered`, `doubt`, `mark`, `unmark`, `answers_now`, `proves_itself`
`is_release <version>`: a valid name with a folder in `releases`. `mark` writes the file `answered` into the folder of a release that passed its check here and removes `failed`, `unmark` does the opposite, `answered` asks. `doubt <version> <reason>` writes `ansekai-<version>.unproven` beside the package: the folder of a release goes before its package does, and `announce` has to know. `build` writes it for a release nobody checked yet, `unmark` for one that failed, `mark` removes it. `answers_now` asks whether the server runs from the folder of a release right now and `health` holds (`TRIES` changes its 50 tries), and marks it then. `proves_itself` is true for a marked release, and for one an older `release.sh` left without a mark when it answers now.

#### `left`, `leave_alone`
`went-back` holds the sequences of the releases this server went back from. `left <sequence>` asks whether one is among them, then a start doesn't take it by itself. `leave_alone <sequence>` adds one. A release that passes its check takes away the ones up to its own.

#### `others`
`others <version>`: the releases to go back to from one, the best first: `previous` when it answered, then the others that answered (the newest mark first), then the ones without a mark: `from`, `previous`, the newest folders. None that failed here.

#### `own_state`
Makes `$STATE` root-owned (755). Once (marker file `moved`), if the old folder exists and is a real directory, copies over only checked values (read with `server_file`): `release` and `keys` (digits) and `previous` (a valid name), and only if not already present. Then touches `moved` and deletes the old folder with `clear_away`. Called at the start of every root run and in `apply`, `take`.

#### `put`
`put <path> [owner]` writes stdin to a file safely: Python opens the folder with `O_NOFOLLOW`, creates a `.part.<random>` file with `O_EXCL|O_NOFOLLOW`, sets owner and mode 644 on the open descriptor, then renames. A folder under that name is removed first (`clear_away`), a file can't be renamed over one. No call follows a name the server user could have swapped for a link. Used for `request.json` and `take-state.json`.

#### `valid_keys`
`valid_keys [list]`: checks a list, `$ETC/release-keys.json` when none is named, against `$ETC/root.pub` (signature in `.sig`), requires its sequence to be at least `seen keys`, prints the ids that are not revoked, one per line. Fails if `root.pub` or the list is missing.

#### `key_file`
`key_file <list> <id> <outfile>` writes the PEM of a key of the list for `openssl`.

#### `glibc`
Prints the glibc version of this machine (`ldd --version`).

#### `signed`
`signed <manifest> [list]`: the manifest and `.sig` exist; its `key` must be in `valid_keys` of the list; the signature must verify with that key's public part. Nothing of the manifest is used before this holds.

#### `is_package`
`is_package <file> <manifest>`: whether the sha256 of the file is the one the manifest names.

#### `verify`
`verify <manifest>`: `signed`, then sequence not lower than `seen release`, the package file exists and its sha256 equals the manifest's, `arch` equals `uname -m`, the manifest's `glibc` is not newer than this machine's glibc (a binary built on older glibc runs on newer, not the reverse). Prints "release X, sequence N, signed by K: good".

#### `port`
`port <name>` reads `name=` from `install.conf` (last match).

#### `health`
`health [server_port] [panel_port]`: up to 50 tries, 2 s apart, until the server and the panel answered six times in a row from the same process of `ansekai-backend`: a server that comes up, answers and dies again isn't healthy. If no argument is given, the ports come from `install.conf` (through `port`), and if that has none, 4000 and 3000. Calls `http://127.0.0.1:<server>/api/health` (2 s timeout) and `http://127.0.0.1:<panel>/` (5 s). Any HTTP status 100-599 counts as "alive" (a 503 means the database is away but the server runs; a node answers 404 for pages it does not show). Only "no connection" is down. Returns 0 or 1. The command line `release.sh health` passes no arguments.

#### `machine_there`, `later`, `blame`
`machine_there` holds when `storage_there` does and PostgreSQL takes the login of the server (`network "SELECT 1"`). An address `network` can't read counts as nothing missing. While it doesn't hold no release answers and none is to blame. `later` says so, starts `ansekai-release-confirm.service` and ends with 75; the unit has `RestartForceExitStatus=75` and checks again every minute. `blame <version>`, called when a release answered: the one in `accused` is unmarked and goes into `went-back`, unless it is the one that answered. The file is there from before the way back, so a cut on it forgets nothing; an install and a rollback begin without one.

#### `restart`
`daemon-reload`, then `ansekai-backend`, `ansekai-panel` and, if enabled, `ansekai-docs` start anew, each after `systemctl reset-failed`: systemd refuses a start after a few in ten seconds, like of a server that keeps dying, and the release before has to start all the same. One that doesn't start is told and ends nothing, `health` decides.

#### `of_server`
`of_server <property>`: a property of `ansekai-backend` from `systemctl show`, three tries. Prints nothing when systemd doesn't answer: that is "don't know", `drain` asks again and doesn't take it for a server that stopped.

#### `node_of`, `exchange`, `turn_node`
`node_of <version>` prints the Node.js a release was built for, from `NODE_VERSION=` in its own `install.sh`. The line is found by its start, so it stays there. `turn_node v<version>` points `/opt/ansekai/node` at that folder with one rename when it is there. On a server from before `node` is a real folder: it changes places with the link in one step (`exchange`, `renameat2`), or with two renames on a file system that can't, and is removed. The command `node` does the same for a server that builds its own code, and `tidy_nodes`.

#### `adopt`
For a server that was built in place: makes `releases/built-<utc time>/` with a `version` file, links `current` to it and moves `src` and `deps` there, each followed at once by its link at the old place (`links`): wherever the install ends, the server starts from there. So the first package has a "release before" to roll back to. `apply` calls it only after the migrations ran, a package that fails before that changes nothing. A move that was cut off goes on where it was. A new server (no `src`) does nothing.

#### `links`
`src` and `deps` of `/opt/ansekai` lead to `current/src` and `current/deps` when they aren't there. Called by `adopt`, `switch` and at every start of the server. When `node` is missing it leads to the Node.js of the release again, or to the newest one that is there.

#### `own_pages`
`own_pages <release folder> [folder of units]`: gives `.next` of the panel and of the docs to the user their unit names (`User=`), by the units of this server or of the folder given: `ansekai-web` and `ansekai-docs`, up to 1.18 `ansekai-web` for both. Makes those users if they are missing (`page_user`). Everything else in a release stays root's. Called by `switch`: `apply` gives the units of the release, a way back the ones that are here. `install_release` calls it for a release up to 1.18 whose folder is there already, its own `release.sh` wouldn't.

#### `keep_docs`
`keep_docs <folder with src> <release folder>`: the docs this server runs in a release that brings none. Root copies what is root's. `.next` belongs to the pages, which may change it meanwhile, a folder into a link too: it is read as the user who owns it and written as `ansekai-docs`, without its cache and for ten minutes at most. When it fails the release goes in without docs, they keep no release away.

#### `switch`
`switch <version>`: runs `own_pages` and `turn_node`, then points `current` at `releases/<version>` through `current.next` and an atomic `mv -T` (one rename, never half of two releases); makes `src` and `deps` symlinks to `current/src` and `current/deps` if they are not.

#### `installed`
The name of the release `current` points at, nothing without one.

#### `record`, `place`, `lead`
`record <file> <text>` writes a file of root whole: a `.part` that is synced and renamed, mode 644. `place <manifest> <to>` does the same with a manifest and its `.sig`. After a power cut or on a full disk the old content is there or the new one, never half of one. `lead <name> <file>` turns the two links `<name>.sig` and `<name>` to a file and the signature beside it, with one rename each. Who reads them follows the name first and takes the signature beside what it finds (`readlink -f`, `signed_manifest` in the server), so a cut between the two renames never pairs a text with the signature of another.

#### `lock`, `let_go`
`lock <options of flock>` takes `$LOCKS/install` on descriptor 8 and exports `ANSEKAI_INSTALL_LOCK`, which tells the scripts it starts that the lock is held. One install at a time; a start of the server (`-n`) leaves the release to the install that holds it, the unit after it waits. The folder `$LOCKS` is root's alone (700), because whoever can open a lock file can hold its lock, and programs that run as another user are started with the descriptors closed (`8>&-`, `9>&-`). `let_go` gives it back in a script that goes on.

#### `running`
Prints the sequence and the version of the release that runs here, `0` and nothing without one. The version is the file `version` of `current`, the sequence the one of `current/manifest.json`; a folder an older `release.sh` unpacked has none, then `$STATE/manifest.json` counts when it names the same version.

#### `system_whole`
Whether the units, scripts and settings around the server came with the release that runs, or with a newer one that went back since: the file `$STATE/system` holds the sequence and version of the release whose `install.sh` was last done with them, `none` while one changes them. The command `system changes` / `system done` writes it, `install.sh` calls it. A server built in place and a release without `migrate.sh` have nothing to compare.

#### `migrate`
`migrate <version>` runs `scripts/migrate.sh` of the release itself on its folder. A release from before has no such script, its server runs the migrations when it starts.

#### `apply`
`apply <manifest> [yes|no]`. Fails when `$ETC/hold-release` exists (`not_held`: the owner froze this server). Verifies. Takes the lock. A release that never answered here is unpacked again (`put_away`), unless it is the one in place or the one that runs: the files of one that failed, or that a cut left, may be what is wrong. If the target folder is missing: unpacks the package into `<version>.part` with `--no-same-owner` (its files are root's here, whoever packed them), chmod 755, writes `version`, syncs, renames into place. Then `own_state`; the release before gets its manifest into its own folder if it has none there; if the new release has no `Docs` but the previous did, `keep_docs`.
Then `migrate`, while the server before still serves: when it fails nothing has changed, and the message says how to go on when a table stays busy. After that `adopt`, then `from` (what was in place) and `trying` (`<sequence> <version>`) are written, the manifest goes into the folder of the release. `previous` becomes the release in place when it answered here (`proves_itself`), else the one the server still runs under it when that answers. One without a mark on a server that was stopped (`inactive`), or whose server answers while its pages don't, ran here and becomes it too. One that `trying` names counts only when it answers now, whatever its mark says. Else it stays what it was. Then `switch`, the manifest and `keys` go into `$STATE`, and `prune`. A release that is in place and answered isn't put on trial again. With `yes`: `restart` and `confirm`. Prints "release X is in place" or "is installed". Callers: `install.sh` (with `no`: the restart and `confirm` come later), CLI, where only the files come and the next start brings the rest.

#### `put_away`
`put_away <folder>`: a folder of a release goes out of its name with one rename inside of `releases`, which needs no room on a full disk, then `clear_away`: its pages may still run and write there.

#### `prune`
Keeps the folder and the package of the release that runs, the one before, the one `latest.json` names and one more that answered. The ones in use stay by their name, so a clock that was wrong for a day takes none of them. Also removes folders and downloads a cut left, `.unproven` files without their package, and each Node.js no kept release names (`tidy_nodes`). It runs through `attempt`: when something can't be removed it stops there and the install goes on.

#### `program`
The path of the program of `ansekai-backend` that runs now, it names its release. Nothing when it doesn't run.

#### `confirm`
Ends the trial of the release that is in place. Without `trying` it only runs `health` and marks the release when that holds. With it, whatever name is in it, what `current` leads to has to answer: a cut may have come before the switch, or in the middle of a way back. It restarts the services when the server still runs another release (`program`, the path of its process) or doesn't run, then asks `stands`. The disk of the storage comes before that (`storage_there`), and after a check that failed `machine_there`: `later` ends it when something is away. It holds: `mark`, the two copies of the manifest are written once more (a cut may have come between a manifest and its signature), `release` gets the sequence, the sequences up to it leave `went-back`, `previous` becomes `from` when its folder is gone, `trying` and `from` go, `offer`. It doesn't: its sequence and its name go into `$STATE/accused`, then `go_back`, and `fail` with "release X failed its health check, Y runs again". Callers: `install.sh`, `apply ... yes`, `update`, `ansekai-release-confirm.service`. After a start the command looks for the release of the network when the check held, when none answers, and when the system isn't whole after a way back.

#### `stands`, `take_units`, `of_nobody`, `of_somebody`
`stands <version>`: whether the release in place answers. `health`; when that fails, `take_units` puts the units of the three services back that this release came with, if they differ (one that is a link stays), `system` says `none` so the next start installs its whole system again, and it tries once more. A release that answered before and whose server is there gets the time of `health` a second time: on a slow machine an older one isn't better than that. `of_nobody` writes `none` before what `system` says while a release that was left has its turn, `of_somebody` takes it away again when that one answers with the units that are here. After `take_units`, or an install that was cut off, only `none` is there and stays.

#### `go_back`, `put_back`, `leave`, `hand_back`, `knows_its_number`, `not_elsewhere`
`go_back [versions]`: the releases it gets first, then the ones of `others`, none of them twice. `system` begins with `none` from here on (`of_nobody`). Each gets its turn: `leave`, `hand_back`, `restart`, `stands`. `knows_its_number <version>` leaves one out when the release is from before the migration `220_office.sql` and this main came back out of a copy, had an older backup put under it, or was replaced by another machine (`office.papers` has a paper, or `office.here` a number above 1 or charges that rest): that one would charge and give orders without asking whether this machine still is the main. A node goes back to any. `rollback` and `announce` ask it too, and a database that doesn't answer counts as a yes. `hand_back <version>` is for a release from before the migration `216_usage_told.sql`: it knows what accounts used on the main only in a row under no name, so with the server stopped one statement moves all of it there, as the role of the server. Such a release would take the row under the name for another server and give the use once more on top of the plan. The first that answers is marked and becomes `previous`, the accused one fails (`blame`), the ones that didn't are unmarked, `of_somebody`, and `trying` goes last. When none does, or `machine_there` doesn't hold after one that failed, it isn't the releases: `put_back` puts the one it began with in place again with its own units, on trial, no mark changes, and it ends with `later`. After a round in which none answered `trying` has a third word, `alone`: from then on a start only looks at that one, until an install or `ansekai-release confirm` by hand. `leave <version>` is the switch without the restart: `trying` first, `switch`, the manifest of that release goes back into `$STATE` (or goes away for one that was built in place). A full disk doesn't stop it. `not_elsewhere` ends `go_back` and `rollback` before anything changes when the server ended with 78: its name leads to another machine that is the server now. No release is to blame for that, and one from before `life` would answer and run beside the server of now.

#### `abandon`
`abandon <manifest>`: for an install that stopped between the switch and `confirm`; a trial of another release isn't its own to end. The release of `from` comes back, or the first of `others` when nobody ever checked that one. While the server still runs it nothing restarts: `take_units`, `leave`, and `trying` goes when it answered before. When something ran on the new one already, `go_back`. The release did nothing wrong, so `went-back` stays as it is. A new server has none before it, the next start checks the release.

#### `rollback`
By hand: takes the lock, fails before it changes anything while `machine_there` doesn't hold, asks whether the release that runs answers (`proves_itself`, ten tries: one without a mark gets it now), `leave_alone`, `go_back` with the one before first and the one that runs second, prints "back on X". When the release before doesn't answer, the one that ran runs again and the command fails. A second one in a row is refused, there is no step further back. The next start doesn't take the release it left by itself, an ask of the main or `update` does.

#### `offer`, `renumber`
`offer <sequence>`: on a server with a release key, points `latest.json` at `release-<sequence>.json` when that is newer than what it leads to. `renumber <manifest>`: the version that runs here has a new sequence, like after an `announce`: only the numbers in `system` and `release` and the manifests change, nothing restarts. Units and scripts that were whole stay whole under the new number, also the ones of a newer release this server went back from: `system` gets the number and keeps their name. The manifest in the folder of the release comes last, a cut before it does all of it again.

#### `release_key`
On the main: if `$ETC/release.key` is missing or empty, makes an Ed25519 key (a `.part` of 600, synced and renamed) and `release.pub`, prints its id and the steps to sign it with the root key (`release-keys.sh sign`, scp, `release.sh keys`).

#### `drain`
`drain [hours=24]`: asks the server to take no new rooms and waits until its rooms end. Returns at once if `ansekai-backend` is not active. Replaces `$UPDATE` when it isn't a real folder, creates it owned by `ansekai`, and writes `request.json` `{"deadline": <ms>}` (through `put`) unless one exists (an earlier request keeps its deadline: the admin may have brought it closer). A deadline the server tells counts only when it is earlier than the one of this drain, the server can't put it off. A folder of the server that can't be written (`ask_to_end`) isn't waited for. Then loops every 10 s:
- Two minutes past the deadline, or as many seconds counted since the start: install now, before anything the server wrote is looked at (the server closes the rooms left itself at the deadline).
- The server doesn't run any more: its rooms ended. No answer of systemd isn't that, it is asked again (`of_server`).
- The server started three times, none of them ten minutes apart: its rooms end with it each time, "installs now".
- `request.json` is gone: the server restarted, or another update ended and let it take rooms again. The log says so, it is written again and the wait goes on.
- No `status.json` after 30 s: "a build from before updates", installs now.
- `status.json` is read once through `server_file`, its `rooms`, `at` and `deadline` through `count`; unreadable values: "installs now" (this is what the test checks).
- `at` older than 60 s: the server stopped reporting, install now.
- no rooms and waited at least 30 s (homes need a few seconds to learn the server takes no rooms): "no room is left".
- Prints a progress line every 5 minutes.
Side effects: files in the server's folder, `chown -h`.

#### `undrain`
Deletes `request.json`: the server takes rooms again.

#### `storage_there`
Fails when the files of the players are on a disk that is away, and says that the server needs `systemctl start ansekai-backend` once it is back. Only what root wrote says that there has to be a disk: a line of `/etc/fstab` or a mount unit that isn't mounted, at the path as it is written, where its links lead, or above either, and an `ANSEKAI_STORAGE_PATH` outside of `/var/lib/ansekai` that isn't there. A server that starts without the disk would take uploads into an empty folder. Callers: `update` and `install_release` before the rooms end, `confirm` and `machine_there`, and the command `storage` that `install.sh` calls before it writes anything. The unit of the server has `RequiresMountsFor` for the default path.

#### `install_release`
`install_release <manifest> <now yes|no> [install.sh options]`. Verifies, extracts only `./src/Ansekai/deploy` of the package to a temp dir (`--no-same-owner`), sets a trap for the exit (the server takes rooms again whatever happens, and the temp dir goes), unless `now=yes` runs `drain`, then runs the packaged `install.sh --package <manifest> <options>`. It runs the install.sh of the release itself because a release may change the system too. Callers: CLI `install` (what `ship.sh` runs), and `update`.

#### `last_sequence`
The highest sequence the main ever gave: `$ETC/release.sequence`, or the highest `release-<n>.json` when that one is higher or the file was lost.

#### `sign_manifest`
`sign_manifest <version> <package>`: sequence = `last_sequence` + 1; writes `$RELEASES/release-<seq>.json` with `version, sequence, package, sha256, arch, glibc (from <package>.glibc), key (id of release.pub), made (UTC time)` and `"caddy": "upstream"` when `/etc/apt/sources.list.d/caddy-stable.list` exists (then every server that installs it also switches to Caddy's repository). Signs with `release.key`, saves the new sequence and leaves the path in the variable `manifest`. No node sees the manifest yet, `offer` and `announce` do that.

#### `build`
`build <folder with Ansekai Tsunagi Kura [Docs]>`: checks the folders, runs `release_key`, requires a signed key list that allows this server's release key, installs `podman` if missing. Rsyncs the repositories into `$WORK/src` as root's (same excludes as install.sh). Docs are built only if `docs=` is in `install.conf` (their pages name the site address), else `Docs` is removed from the tree. Runs `podman run --rm --network host` with `$IMAGE` and mounts of src/deps/node/cache at the same paths as on servers (the RPATH and read paths are written into the binary); passes `ANSEKAI_SITE_URL` (from `docs.env`) and `ANSEKAI_BACKEND_URL`; inside it runs `install.sh --build-only` and stores the glibc version in `src/.glibc`. Then packs: copies the `ansekai` binary, `migrations`, `cql`, `mail` folders (if present), the whole `deploy` folder, and `deps/lib`. Inner function `site <from> <to>` copies a Next.js standalone build, its `.next/static`, `public` and `server.mjs` (and `fail`s with a hint if the site was not built with `output: "standalone"`). Tars to `ansekai-<UTC date-time>.tar.gz` (version = that timestamp) with the owner 0, moves `.glibc` next to it, calls `sign_manifest` and points `built.json` at the manifest, where `install.sh --release` takes it. The package and its manifest are on the disk before a name leads there. A lock on `$LOCKS/build` keeps a second build out of the tree.

#### `keys`
`keys <list> <signature>`: needs `root.pub`; copies both files into a folder of its own, so what is checked is what is installed; verifies the list's signature; the list's sequence must be greater than the one of the list here (`keys_here`: 0 when there is none or its signature doesn't hold, so half a list is replaced by any good one) and not lower than `seen keys`. The same list again is fine. It becomes `release-keys-<sequence>.json` with its `.sig`, `lead` turns `release-keys.json` to it and older ones go. Prints the allowed ids.

#### `announce`
`announce [version]`: signs a new manifest (higher sequence) for a package already on the main. Default version = `$STATE/previous`. This is how a rollback reaches other servers: sequences never go down, so a rollback is a new manifest. It refuses a version this main went back from and one that was built and never installed here: the nodes only get what answered on the main. When the main runs that version itself, `renumber` gives it the new number. Then `latest.json` leads to it. Until then the rollout of the release the main left goes on to the nodes that wait, so the admin pauses it before a `rollback` on the main.

#### `network`
`network "<SQL>"`: runs a query with `psql` using the `DATABASE_URL` from `ansekai.env` as the server's own role (never postgres, because a view or function planted in the tables would run as superuser). Parses the URL with a strict regex, passes the password in `PGPASSWORD` of the process environment, 10 s connect timeout, separator `|`. Returns 1 if the URL does not parse. The answer comes from tables the server writes, so it is input like its files: it ends after 30 s, has 64 KB at most, and every value is checked before a program gets it.

#### `url_of`
`url_of <member name>` prints `https://<host>[:port]`, or returns 1. Only a domain, an IPv4 address or an IPv6 address in brackets with a port passes, nothing with a path, a space or a `-` at the start. `http://` passes only with `ANSEKAI_INSECURE_NETWORK=true` in `ansekai.env`, the switch that lets the server itself talk to members over plain HTTP on a developer's machine.

#### `ask`
`ask <url> <key> <dir> <want>`: GET `<url>/api/network/release?want=<want>` (`approved` for a start, `latest` for an install the main or an admin asked for) with header `X-Ansekai-Network-Key` (given as a file of headers through process substitution, not an argument; the URL comes after `--`; 1 MB at most). The answer JSON holds `manifest`, `signature`, `keys`, `keysSignature`. A Python check (its comment says the signature is only checked later) requires: manifest and keys are objects, sequences are whole numbers, version matches the safe regex with no `..`, package equals `ansekai-<version>.tar.gz`. It then writes `manifest.json`, `manifest.json.sig`, `release-keys.json`, `release-keys.json.sig` into the folder. A lying member can therefore give no code, no path. Returns 2 when the member answers 404: it has no release for this server now.

#### `holds`
`holds <dir>`: whether the answer `ask` wrote is a release its signatures hold for, checked with `signed` against the newer of two lists: the one of the answer and the one of this server. An answer that isn't doesn't count, so a member can't hide the release of the others behind a high sequence.

#### `unlock`
`unlock <value>`: a value that does not start with `enc1:` is printed as it is (a secret from before the lock). Otherwise Python with `cryptography` opens it with AES-256-GCM under the key in `$ETC/secret.key` (hex: 12-byte nonce, then the text and the 16-byte tag, the layout of `auth::encrypt_text`). A wrong key or a changed value fails.

#### `find_release`
A subshell function (so its temp dir always goes away). Reads `network_id, network_secret, role, node_name` from `site_settings`; only a node of a network goes on (`role == node`). The secret goes through `unlock`; when it can't be opened the take stops with an error. Key is `ansekai-net:<id>:<secret>`, letters, digits, `-` and `_` only. This is the network key, with it a member asks for releases; a new server joins with a one-time code instead. Sources: the main's name first, then up to 8 other nodes ordered by `last_seen` (not itself). A name `url_of` refuses is left out. `find_release <approved|latest>` asks each with `ask`, leaves out answers that fail `holds`, keeps the highest sequence; stops after a good answer of the main (the main names the release, members stand in). When the main answers that it has none for this server, nobody else is asked: what it holds back isn't taken from a member. If none is left: keeps the current release. A sequence that isn't higher than the one of `running`, or lower than `seen release`, is nothing new. A start (`approved`) also leaves the release this server went back from alone. The version that runs here with a higher sequence needs no package, only its manifest is taken. A newer key list is taken first via `keys`. `signed` must pass before the package name or sequence is used. Copies the manifest into `$RELEASES/release-<seq>.json`; if the package file is missing or isn't the one of the manifest, downloads from each source (`/api/network/release/package?name=...`, 600 s and `MAX_PACKAGE` at most, `.part`, then `is_package`, then rename) until one gives the right one. `verify`, then prints the manifest path (nothing when there is nothing newer).

#### `report`
`report <state> [message] [sequence]`: when `TAKE_ID` is set, writes `take-state.json` `{id, state, message, sequence, at}` (through `put`; the message has 500 characters at most and bytes that are no letter become a mark) so the main's rollout can show progress. States used: `checking`, `held`, `nothing` (through `nothing_newer`, with the sequence this server runs), `draining`, `installing`, `done`, `failed`.

#### `update`
`update <latest|approved> <now yes|no>`: `latest` for an ask of the main or by hand, `approved` after a start. First `finish_packages`. A release still on trial is checked next (`confirm`, through `attempt`): when it failed and another one runs again the update ends, when none answers it goes on, the release it looks for may mend that. `storage_there` comes before the rooms end. `hold-release` stops it. Calls `find_release`, then `unfinished`; nothing found reports `nothing`. Without `--now` reports `draining`, `drain`s, then looks again in case a newer release came out in the meantime, or another install brought this one. A version that runs here whole only gets its new number (`only_a_number`, `renumber`; a server of a release without `migrate.sh` reads it only when it starts, that one is installed again); otherwise reports `installing` and runs `install_release`. Then reports `done`. Before `drain` it sets `trap undrain EXIT`, so the server takes rooms again if anything fails.

#### `unfinished`
The manifest of the release that runs here when `system_whole` says no: its install was cut off before the units and scripts were done. `update` installs it once more. After a start only once for each release (`$STATE/finished`, an install that gets to its end takes the file away), so one that can't be finished doesn't empty the server at every start. Nothing when its package is gone, `ship.sh` brings it again, or when `verify` refuses the release because a newer one was here: that is known before any room ends.

#### `mend_packages`, `packages_left`, `finish_packages`
`mend_packages`: `dpkg --configure -a`, again for up to ten minutes while its error says that a process holds its lock and for no other error, then `apt-get -f install`; both keep the settings that are there and remove nothing. `packages_left`: a file in `packages` whose install isn't running any more. `finish_packages`: renames those files to `cut.<number>`, runs `mend_packages`, installs PostgreSQL and Caddy if they are missing, and removes the files; a cut in the middle leaves them for the next start. Once for each cut: a package that can't be set up isn't tried at every start, the next install does it before its first package. Callers: `update` and the command `confirm`; `install.sh` calls `mend-packages`.

#### `start_update`
What `ansekai-release-check` does before the services start. An install that holds the lock decides about the release, then it does nothing. A release on trial comes first: `ansekai-release-confirm.service` is started before anything that takes time here, and `clear_away` has ten seconds instead of a minute, systemd ends this after two minutes. `undrain` (a start has no rooms; an old request is over). `resume_take`: a take that the machine went down in (`take-state.json` says `checking`, `draining` or `installing` and its unit doesn't run) goes on after the start: `take.json` is written again with its id, once (`$STATE/resumed`), a second time reports `failed`. Then: for a release still on trial it starts `ansekai-release-confirm.service` without waiting; packages a cut left (`packages_left`) and a system that isn't whole go to `look_after_start`; the file `$KEEP` or `hold-release` ends it; else `look_after_start`. It puts nothing in place: a release is more than its files, and only its `install.sh` brings the rest.

#### `look_after_start`
Starts `ansekai-release-take.service` without waiting, it runs once the server does. Without a `take.json` that take installs the approved release like a rollout does: the rooms end first, then `install.sh`, a restart and the health check.

#### `take`
`take`: run as root by `ansekai-release-take.service`. With a `take.json` the main asked: reads the id from it (`server_file` and `count`, 0 when it isn't a number), deletes it whatever it is, and runs `update` with its output in `$STATE/take.log`. Without one the server started: `update --approved`, output in `$STATE/start.log`, and the main is told nothing. Both logs are root's alone (600), and what the journal gets names the place of the setup code, not the code (`ANSEKAI_HIDE_CODE`). A take the main asked for lasts five seconds at least, the unit has no limit of starts. Copies this script to a temp file and runs the copy (`update`), because the install replaces `/usr/local/sbin/ansekai-release` and bash must not read a changed script. On failure reports `failed` with the last non-blank log line (colors stripped).

#### Dispatcher
Without arguments prints usage and exits 2. Most commands need root. `confirm` waits while an install holds the lock, one that was cut off leaves its release to it; with `--started` (the unit after a start) it ends with `look_after_start`. `abandon` and `system` are for `install.sh`. `apply` takes `--no-restart`. `update` takes `--boot`, `--now` or `--approved`. `update`, `install`, `apply`, `rollback` and `confirm` by hand go through `on_its_own`: the work writes to `$STATE/<command>.log` and only a `tee` knows of the terminal, so a lost SSH stops nothing. `install <manifest> [--now] [-- install.sh options]`. `drain [hours]` prints that no new rooms come until `undrain` or the next start.

### `Ansekai/deploy/scripts/backup.sh` — nightly PostgreSQL dump, keeps 14 days

Run by `ansekai-backup.service` (timer `ansekai-backup.timer`, every day at 04:00) as root. Writes `/var/backups/ansekai/ansekai-<date>.dump` in custom format. The folder is `root:root` 700, made on every run: a backup is put back with the rights of whoever does it, so nobody but root may change one. In order:

1. Takes `/var/lib/ansekai-release/locks/database`, the migrations of a release hold it while they run: neither waits for the tables of the other.
2. Deletes parts of a run that was killed, and dumps older than 14 days, but never the newest `KEEP=3`: a clock that jumped ahead or weeks of failures leave those. The same in `/var/lib/ansekai/backups`, where the backups were before; that folder goes with its last file.
3. Checks the room: the size of the last dump and a quarter more (half of the database when there is none) plus `SPARE` (1 GB) must be free, or nothing is written.
4. `runuser -u postgres -- pg_dump --format=custom --lock-wait-timeout=10min --exclude-table-data='office.log_*' ansekai` writes into a `.part.<random>` file (0600), which is synced and renamed over the final name. The rows of the [log of changes](../backend-office/README.md) stay out: what somebody deleted or changed doesn't leave with a copy.

The trap `finish` writes how it ended into `/var/lib/ansekai-release/backup.json`, whole: `at`, `ok`, `good` (when the last good one was) and `message` (the reason with the last line of the error, 200 characters at most, bytes that are no letter become a mark). The server reads it and alerts the admins of a failure, of a result it can't read, or when no good backup came for two nights. The files of players are not in this dump, only in the locked copy. How a backup goes back is in the module's [README](../../../deploy/README.md#backups).

With `/etc/ansekai/backup.pub` it goes on with `lock_copy`, under the same lock. Nothing that fails there makes the dump a bad one: the reason goes into `copy` of `backup.json`, which has an alert of its own, and the script ends with 1.

1. Looks whether the keys are backup keys (`ansekai-copies keys`), and `age`, `backup-sign.key`, `secret.key` and `ansekai.env` are there. Takes away what a killed run left in `/var/backups/ansekai-out` and in `/run`.
2. Picks the number: the second of now, or one more than the last copy. A copy from the future, made while the clock was wrong, goes.
3. Checks the room: the size of the dump, 64 MB and `SPARE`.
4. Puts the settings into a folder in `/run`, so they lie open in memory only: `secret.key`, `ansekai.env`, `install.conf`, the keys of the copies, `copy-takes`, `root.pub`, the list of release keys and `release.sequence`. **Never `release.key`.** The certificates come out of the folder of Caddy with the rights of its user, 16 MB and 30 seconds at most, else the copy goes without them.
5. `ansekai-copies pack <number>` locks the files of players that are new and writes the list of all packs of this copy. What is wrong with them doesn't stop the copy, it ends as `copy` in `backup.json`: "the database is in it, but ...".
6. `tar` with `copy.json`, those, `files.index.gz` and the dump as `ansekai.dump`, straight into `age -R backup.pub`.
7. Writes the label (`ansekai-copies label`) with the size and the hash of the locked file and the hash of the list of packs, signs it, gives the files their names with the label last, and keeps the newest `OUT_KEEP=3`.

While `/etc/ansekai/restoring` or `/etc/ansekai/moved` is there it makes nothing: a copy of half a server would be the newest one there is. Only the last copy of a server that moves is asked for with `ANSEKAI_LAST_COPY`.

Without `backup.pub` it says so, and what still waited in `/var/backups/ansekai-out` goes.

### `Ansekai/deploy/scripts/copies.py` — keeps the locked copies of other servers

Installed as `/usr/local/sbin/ansekai-copies`, Python with `-I`. The timer runs it without an argument every hour. Everything another server sends is input: it may have been broken into, and then it has its sign key too.

- `takes(text)` reads `copy-takes`: `limit <MB>`, and for each server its name, its sign key and the address that rings. A line it can't read ends the run with an error, a server that is left out by mistake would be missed on the day it is needed.
- `network_key()` reads the key of the network from the database, as the role of the server, and opens it with `secret.key`, the way `release.sh` does.
- `take(server, ...)`: cleans up (`sweep`), lets old ones go (`tidy`), asks for the list (`offered`, on 443, and on 4443 when that is closed or something else answers there), checks each label (`checked`: signature first, then shape, only numbers and words, name, not from the future, locked for the same backup keys), and takes the newest when it is newer than what is here. Not a copy over a quarter of the limit, nor one that would leave less than 3 GB or a tenth of the disk free. `fetch` reads as many bytes as the label says and compares the hash before the file gets a name.
- `too_old(numbers, now)`: which ones go. The newest 3 stay, the first of each of the last 14 days and of each of the last 4 weeks, as the privacy text of the site says. The age is counted with the numbers of the copies, and the clock is believed only up to two days past the newest copy.
- Above the limit (2 GB or a tenth of the disk, or `limit`) a copy gets a mark, `<number>.extra`. Of those the last 2 stay, and none of the others goes for them.
- `within(seconds)` ends whatever takes longer, a list after 60 seconds and a copy after 60 seconds and one more for each 256 KB.
- `ring(address, bad)` calls the address outside: when a new copy came, and again until the call went through; with `/fail` behind it while something is wrong. Nothing about the servers goes with it.
- The end writes `copies.json` for the alerts of the server. A copy that is 26 hours old is late.
- The packs come after the copy (`fetch_packs`): those its list names and that aren't here, each checked with its name, which is its hash. They have a limit of their own (`files_limit`), what fits into it comes. `checked` refuses a label whose list could name more packs than that. Until all are there the address outside isn't called, and after a day it is a problem. A pack goes with the last copy that names it (`drop_packs`).

The files of players of this server:

- `files_of_server()` writes the token, asks the server for the list of its store with the account of each file and gives a way to read one. A release that doesn't know the question (`Older`) makes a copy without files, told once (`no-files`).
- `pack(number)`: which files are new, which are gone, is there room. `lock_files` moves what is left in packs that are mostly empty and adds the new files, `Packs` writes 32 MB behind each other and names each pack after its hash. Then the index and the list of the copy are written. A file whose bytes ended in the middle doesn't count, and where a pack couldn't be written the file stays where it was. `may_write` says how many bytes of new files each account may bring: what it has and a tenth of the room, less what it brought in the last four weeks (`read_wrote`). What is above that waits, and the account is named.
- `read_index`, `write_index`: which file lies where, with a key for each part (`crypt`, AES-256 in counter mode: a key is used once, and the hashes say whether the bytes are right).
- `unpack(index, packs)`: the way back, as `ansekai --put-objects` reads it. It gives no more bytes than the packs have, whatever the index says.

For the owner's computer: `who` (name, role, public sign key), `set` (writes `backup.pub` and `copy-takes` from stdin after all of it was checked, and keeps a `limit` line), `list` (every label with its signature, and how many packs of the copy are missing here), `give <server> <number>` (the locked file), `give-files` and `give-packs` (the list of its packs, and packs one behind the other), `network` (what this server would say about the main and the others, with `ansekai --office`), `release` and `package` (the release it runs, with what proves it). `status` is for people.

### `Ansekai/deploy/scripts/restore-here.sh` — the half of the way back that runs on a server

Root runs it, `restore.sh` brings it to `/root/ansekai-restore` and calls it. Each run has a number of 16 letters, and a step only works in a folder that names it. What it deletes is named in full, never by a variable.

- `look`: the machine as JSON, with what is on it, and the runs it knows. Whether a node waits for a code it asks the database as the role of the server, like everything that reads its tables: a view in the place of one would run with the rights of a superuser.
- `doors`: answers on ports until stdin ends.
- `begin`, `package`, `lacks`, `packs`: what comes from the owner's computer. The folder `/etc/ansekai/restoring` is replaced whole, the package and each pack count once their hash fits.
- `work`, `by_itself`, `progress`: starts `install`, `finish`, `leave` or `stop` as the unit `ansekai-moving` with its log in `/var/lib/ansekai-release/restore.log`, and says how far that is.
- `install_it`: the packages, `root.pub` and the numbers of now first, so no older release is taken, then the settings, the certificates and `release.sh install`. `install.sh` starts nothing while the folder is there.
- `settings`: writes `ansekai.env`, and keeps what belongs to this machine when there is one already.
- `database`: into `ansekai_restored` as the role of the server, looks whether it is the server it should be, gives it its name, runs the migrations.
- `files`: `ansekai-copies unpack | ansekai --put-objects`. The packs stay for the next copy.
- `halt`, `stay`, `runs_here`: end what was begun on the old machine, and let the server run there again. From the moment it left the other one may have run, so `stay_here` writes `came_back` for the main, like after a copy.
- `join`: gives the code of the owner to the setup page of the server, from this machine and with the secret of its pages.
- `finish_it`, `start_it`: `ansekai --after-restore`, the later life, for a main the number its next release goes on from, `restored.json`, the folder goes, `ansekai-release confirm`.
- `leave`: holds the lock of installs, lets the rooms end, waits up to `PATIENCE` for somebody who looks on (`progress` touches `watched`), `set_aside`, then `ansekai --objects` and `ansekai-backup` for the last copy. `came_to_nothing` is its trap: what can't be finished is undone and the server runs again.
- `set_aside`: `/etc/ansekai/moved` first, then every timer and service stops.
- `stay_here`: a later life, the folder goes, everything starts again.
- `wipe`: `uninstall.sh --purge --yes` and what that leaves, only on a machine that belongs to the run and where no server runs.

### `Ansekai/deploy/scripts/migrate.sh` — the migrations of a release, before anything switches to it

`migrate.sh <folder with src and deps>`. `release.sh` runs the one of the release it is about to install, `install.sh` in source mode the one of the code it built. It takes `DATABASE_URL` from `ansekai.env` (none yet: nothing to do), waits for a running backup through the lock `database`, and runs, without a lock of root open, `<folder>/src/Ansekai/backend/build/ansekai --migrate <folder>/src/Ansekai/backend/migrations` as the user `ansekai`, with `LD_LIBRARY_PATH` on the libraries of the folder: the paths in the program lead to the release that runs. The password stays in the environment. `ANSEKAI_MIGRATE_SECONDS` is how long it waits for a table somebody else holds (1800). A failure ends the install before anything changed.

### `Ansekai/deploy/scripts/firewall.sh` — open gossip and member-call ports to the other servers

Run by `ansekai-firewall.timer` (1 minute after boot, then every minute) and once by `install.sh`. It exits quietly when `ufw` is absent or inactive. Ports: `ANSEKAI_GOSSIP_PORT` (default 4004, UDP) and `ANSEKAI_PEER_PORT` (default 4006, TCP and UDP) read from `ansekai.env`.
Flow: the wanted addresses are `members=` of `install.conf` plus lines of `/var/lib/ansekai/members` (written by the server; opened once with `O_NOFOLLOW` and `O_NONBLOCK` and read only if it is a plain file, 64 KB at most; comments skipped; more than `limit=256` lines means the file is ignored). `clean` writes every address one way, as ufw shows it (`10.0.0.5/32` is `10.0.0.5`, `2001:DB8:0::7` is `2001:db8::7`), so the same address in two spellings isn't closed and opened again every minute. What isn't an IP is left out, and so is a wide range: with a prefix, IPv4 needs /16..32 and IPv6 /48..128 (0.0.0.0/0 or two halves of it would open everything). When the list can't be made the script ends and closes nothing. The have-list is read from `ufw status` rules commented `ansekai-member`. New addresses get three rules (gossip udp, peer tcp, peer udp), with the log line "opened the ports of members to X"; a line ufw doesn't take is told and skipped. Addresses no longer wanted are deleted ("closed the ports ... it left the network"). A second run with no change prints nothing.

### `Ansekai/deploy/scripts/os-check.sh` — counts waiting security updates

Run by `ansekai-os-check.timer` (10 minutes after boot, then every 6 hours) and by `install.sh` once. Nothing is installed: `apt-get -s upgrade` (simulate) lists `Inst` lines containing `-security`. An embedded Python writes `/var/lib/ansekai/os-updates.json` as `{security: <count>, since: <oldest first-seen unix time or 0>, packages: {name: first-seen time}}`. The first-seen time is kept from the previous file (read through the folder descriptor, `O_NOFOLLOW` and `O_NONBLOCK`, only a plain file, max 1 MiB; a bad file means start fresh, a time that isn't one counts as now). The write uses the same `.part` + `fchmod 0644` + `rename` pattern. The server reads the file and alerts admins when an update has waited a week.

### `Ansekai/deploy/scripts/sync-certs.sh` — copy Caddy's certificate to the game ports

Run by `ansekai-certs.timer` (5 minutes after boot, then every hour) and by `install.sh` (up to 36 tries). Domain is `/etc/ansekai/game-domain` if it exists else `/etc/ansekai/domain`. It finds the newest `<domain>.crt` under `/var/lib/caddy/.local/share/caddy/certificates` (Let's Encrypt or ZeroSSL). None: message, exit 1. The function `as_caddy` runs `find` and the reads as the user `caddy` with a `timeout` of 10 s: the folder is that user's, so a link in it leads to nothing Caddy couldn't read itself. The copies must be a certificate and its own key for `openssl`, else exit 1: Caddy writes the two one after the other, and a server doesn't start with a pair that doesn't fit. If the cert, the key and `tls.env` are the ones in `/etc/ansekai` already: exit 0, nothing to do. Otherwise writes all three to the disk and then gives them their names (640, `root:ansekai`; a cut in between is mended by the next run): `cert.pem`, `key.pem` and `tls.env` with `ANSEKAI_TLS_CERT` and `ANSEKAI_TLS_KEY`, and `systemctl try-restart ansekai-backend` (rooms running now end; a renewal comes about every two months). While it restarts, `/run/ansekai-keep-release` tells `ansekai-release-check` that this start is about the certificate and takes no release. `/run/ansekai-new-certificate` is there until that restart was done: a run that was stopped before it, or got no answer of systemd, restarts the server the next time.

### `Ansekai/deploy/ses.sh` — what the addresses for games need in Amazon SES

A game can write to its players from an address of ours, like `moonfall@your-games.domain`. Those mails go over Amazon SES, the mail service of AWS. This script makes everything they need there, and a key for the main that can do nothing else. An admin of the AWS account runs it in **AWS CloudShell**, a terminal in the browser that is signed in already. It never runs on a server and no other script calls it. The steps for a human are in [README.md](../../../deploy/README.md#addresses-for-games).

Words of Amazon: a **configuration set** is a group of settings that every mail names. A **topic** (SNS) hands a message on, a **queue** (SQS) keeps it until somebody takes it. A **tenant** is the part of the account that stands for one developer: Amazon can stop one without the others. The server makes the tenants itself, not this script.

Every step asks first what is there. A second run makes what is missing and sets the rest again, so nothing breaks by it.

#### Arguments and names
`bash ses.sh <domain> [region] [--new-key]`, the region is `eu-central-1` when it is missing. A domain or a region in another form, or a third word that isn't `--new-key`, prints the usage and exits 1. `NAME` is `ansekai-games`: the configuration set, the topic, the queue and the user have this name. The full names (ARN) are put together from the region, the number of the account (`aws sts get-caller-identity`) and the name. What the script writes lies in a folder of `mktemp -d` that goes when it ends.

#### `say`
An empty line and `== <text>`, the headline of a step.

#### The domain
Makes the domain in SES when `get-email-identity` doesn't find it, any other error ends the script. Then it sets `mail.<domain>` as the sender domain, the one bounces go to, when there is none yet. It prints how DKIM (the signature of the domain) and the sender domain stand. While one of them isn't `SUCCESS` it prints the DNS records too: a `CNAME` for each key of DKIM, `MX` and `TXT` for the sender domain, and a `TXT` for DMARC with `p=none`. Amazon looks for them by itself.

#### The configuration set
Makes the set when it isn't there, turns sending on and empties its suppression list. That list of Amazon takes a mail to a mailbox that came back once and sends it nowhere, without an error. The server has a list of its own and says so to whoever waits for the code.

#### The topic and the queue
The topic takes messages from SES only, and only from this account and this set. The queue takes them only from the topic, keeps one for 14 days, and hides one that somebody took for 60 seconds. The policy of the queue is JSON inside of JSON, so a small Python part writes the file for it. The queue gets the plain event, without the envelope of the topic (`RawMessageDelivery`). Last, the set reports three kinds of events to the topic: `BOUNCE`, `COMPLAINT` and `REJECT`.

#### The user and its rights
The user has a policy for each domain and region the script ran with, and a run replaces only its own:

| Right | On what |
| --- | --- |
| send a mail | this domain, this set and the tenants |
| make a tenant, look at one, give it the domain and the set | the tenants, this domain and this set |
| read how the domain stands | this domain |
| read how the account stands | the account, AWS has no smaller choice here |
| take messages and delete them | this queue |

A key is made when the user has none, or with `--new-key`. The old one stays then, delete it in the console once the new one works.

#### The end
Prints what Amazon lets the account send (production access, mails a day and a second, its standing), and the six lines for `/etc/ansekai/ansekai.env` of the main: `ANSEKAI_SES_REGION`, `ANSEKAI_SES_KEY_ID`, `ANSEKAI_SES_SECRET`, `ANSEKAI_SES_DOMAIN`, `ANSEKAI_SES_SET` and `ANSEKAI_SES_QUEUE`. The secret is shown this one time. Without a new key the two lines of the key only say that you keep the one you have. After that: restart `ansekai-backend`, open **Mail** on the admin side ([its page](../frontend-app-admin/part-2.md#ansekaifrontendsrcappadminadmin-mailtsx--addresses-of-ours-for-the-mails-of-games)) and press **Check now**.

### `Ansekai/deploy/ship.sh` — send the main's latest release to other servers

Run on the main as root. Options: `--wave N` (default 5), `--now`, `--new <server> -- <install.sh options>` (set up a new server from the release), server arguments such as `root@ip` or `admin@ip` (a user other than root uses `sudo`). Not for ordinary updates once nodes take releases themselves (rollout of 1.2.0+).

#### Constants and argument parsing
`RELEASES`, `ETC`, `UPDATE`, `SHIP=/var/lib/ansekai-release`, `CHECKER` = the `release.sh` next to this script. Parses options; unknown `-*` fails. Checks: servers not empty (else usage lines 2-15), wave is a positive number, `--new` needs exactly one server and options, options without `--new` are refused. `latest.json` must exist (the last release that answered on this main), its package and `.sig`, `release-keys.json`, `root.pub` and `CHECKER` must exist.

#### `ship`
`ship <server>` does one server. Uses `sudo` when the user is not root. SSH options: `BatchMode=yes`, `StrictHostKeyChecking=accept-new`, `ConnectTimeout=15`, `ServerAliveInterval=15` (a dead line ends after two minutes). Steps: `mktemp -d` on the server makes a new folder that only its user reaches; `scp` the package, manifest, signature, key list and signature, `root.pub`, `release.sh` there (the folder is removed when that fails); then a remote script (a heredoc fed to `sudo bash -s`) that: refuses if a unit `ansekai-ship` is already active or the server is held (`hold-release`); makes `$RELEASES`, `$ETC`, `$SHIP`; copies the files into `$RELEASES` as root's; installs `root.pub` only if there is no key in it (after that only the root key can change trust); gives the key list to the main's own `release.sh keys`; runs the main's own `release.sh verify` before anything from the package runs; extracts only `./src/Ansekai/deploy` of the package to `$RELEASES/.ship`; writes `$SHIP/ship.run` containing the command `release.sh install <manifest> [--now] -- <options>`; starts it with `systemd-run --unit=ansekai-ship` writing `ship.log` (`root` 600, a new server's ends with its setup code) and `ship.exit`. Why systemd-run: the install may wait hours for rooms, a dropped SSH must not kill it. Then it watches: every 15 s reads `ship.exit` (or whether the unit still runs: gone twice without an end is a failure, like after a machine that went down) and, as the user `ansekai` and for 5 s at most, `status.json`; 20 failed SSH reads in a row (5 minutes) ends the watch with a message (install keeps going); every 5 minutes prints rooms left; when the exit code appears, appends the remote `ship.log` to the local log and returns success only for code 0. The log goes to a temp folder `logs`.

#### `run_wave`
Starts `ship` for each server in background, waits for each, prints done/failed (with the last 8 log lines; after `--new` with the "Done" part of `install.sh`, which has the setup code, and a word about `restore.sh keys` when this main has a backup key; what a server wrote reaches the terminal as plain letters, `plain`), returns failure if any server failed in total.

#### Main flow
First server is the canary: if it fails nothing else is touched. The rest go in waves of `--wave` servers; a failing wave stops the next ones. On success prints the list and removes the logs. Note: `failed` is a global array that is never cleared, so a failed server stops everything after it.

### `Ansekai/deploy/test/run.sh` — the deploy end to end in two Debian containers

Needs docker and the internet. Builds image `ansekai-deploy-test` (the Debian 13 `release.sh` names in `IMAGE`, or another one: `BASE=ubuntu:26.04 deploy/test/run.sh`; with needrestart, systemd, sshd, sudo, python3, curl, openssl, rsync, etc., user `admin` with passwordless sudo). Starts containers `main` and `node` on a docker network, privileged, with systemd. The real `release.sh`, `ship.sh`, `install.sh` run; the server binary, the panel and the docs are stand-ins (`test/stub/`). Containers are kept at the end (`keep=no` removes them). `prefix=mine-` puts something before the names of the containers, the image and the network, for a run beside another one. Steps are numbered with `say`.

Helpers: `say` (also counts the steps; the printed numbers start with Image and Machines, and a point of the list below may be a few of them), `fail`, `on <box> <command>` (docker exec bash -c), `release <version> <rooms> [broken]` (builds a fake package in the main; `docs=no` without docs, `tools=<folder>` with another deploy folder, and `os-check.sh` ends with the name of the release: stub binary with a Python of its own, so its process shows the release it runs from, `rooms` file, `broken` = `yes`, `crashes`, `elsewhere` (its server ends with 78) or `migration`, stub `server.mjs` and `docs.mjs`, copy of deploy without `test`, all of it owned by the user 1234 like a clone in a home folder, tar, `.glibc`, then `release.sh announce`), `current` (node's `current` link), `says` (the sequences of the two manifests), `state <file>` (a file of root's release state), `boots` (the power goes and comes back), `settles` (waits for the check after a start and for what it installs), `whole <what>` (the units and scripts are of the release that runs), `ended <id>` and `drains` (a take), `rules` (the `ansekai-member` lines of `ufw status` on the node, point 9), `lie <manifest> <keys>` (writes `/tmp/lie.json` on the main for the stub, then runs `ansekai-release update` on the node, step 12), `members <values>` (fills `network_members` of the node, step 12), `main_pid <unit>` and `inside <unit> <command>` (a command as the user of a unit inside its namespaces, step 18). The release helper copies `test/stub/ansekai` (a Python stand-in for the server binary: it answers health, tells at `/api/docs` which client and secret it got, feeds the systemd watchdog, counts `rooms` down when `request.json` exists and writes `status.json`; it reads `rooms`, `broken` and, for step 13, `lie-status` next to itself).

Test steps in order:
1. Keys: makes a root key, a release key, a signed list (sequence 1).
2. A new server from nothing as `admin` (sudo): `ship.sh --new ... --docs ... --no-firewall --local-certs`, while another user of the server holds `/tmp/ansekai-ship`; checks `current`, services active, no `request.json` left, the setup code at the end of the output and in `ansekai.env` only, no file of root that is somebody else's, one frontend secret in all files but `docs.env`, the docs reaching the server through their door and nothing else going through it, file owners and modes (`root:caddy 640`, `root:root 600`).
3. An update waits for the rooms (the stub reports 2 rooms): takes at least 30 s, log has "no room is left". The Caddyfile is a new file, the setup code is the same.
4. `--now` does not wait.
5. A broken release is refused and the old one runs again and says so: a release that never answers, one that answers and dies again and again, a second try of it with fresh files. Then a migration that fails (nothing changed), an install that stops at Caddy (the release before is in place, the server never restarted, and codes for a terminal in its output come to the main as letters), one that is cut off by a power cut with a good and with a broken release (the next start checks it and finishes the rest), and a rollback by hand. Along the way: the migrations hold no lock of root and the user `ansekai` can't take one, and an install the server started itself shows the setup code nowhere.
6. A restart removes an old `request.json`.
7. A second run of the same release works.
8. `push.sh` refuses a server with releases and changes no file of it; one /64 of IPv6 counts as one address for the guard, 400 homes don't. A package that is not the signed one runs nothing (a `touch /root/pwned` in its release.sh must not run).
9. The firewall follows members: v4/v6 added, junk and wide ranges ignored (`0.0.0.0/0`, `/1` halves, `::/0`, `10.0.0.0/8`), no duplicate opening, member that left is closed, a symlinked file is not read, a FIFO holds nobody, a line that only looks like an address keeps no member out.
10. A rollout: `take.json` triggers `ansekai-release-take`; a newer release that appears while draining is the one installed; state ends `done` with its sequence. Before it, a member over plain HTTP is refused without `ANSEKAI_INSECURE_NETWORK`; after it, a FIFO as `take.json` is over in seconds. Then starts: a release nobody approved isn't taken, nor on a restart for a certificate or during an install; an approved one is taken after the start, whole and checked, a broken one goes back and the next start leaves it alone. A take survives a machine that goes down in the middle; the release that runs gets a new number without an install; a take beside `ship.sh --now`; a drain whose request vanished goes on. A drain of a server that keeps dying, or that takes every request away, ends; one while systemd doesn't answer goes on. A server systemd gave up on comes back with `rollback`, a release that can't be installed again ends no rooms, and a node that went back takes the new number of an `announce` and stays whole. A held server refuses `ship.sh` and `install.sh` and is as before. A masked unit and a file that leads to `/dev/null` stay off, a failed path unit runs again, and what apt starts restarts nothing.
11. A main on the Caddy of its repository carries the node there (needs 2.10+).
12. A lying member (via `/tmp/lie.json`): code injection in sequence and keys sequence, path traversal in package and version, a real key id with a bad signature; nothing runs, nothing is written, signature error is logged. Member names that are options of `curl` are left out. With the main away, a member that lies with a high sequence and a wrong package doesn't keep the release of an honest one away. A release signed by a new release key brings the list that lets it sign.
13. A lying `status.json` (rooms as code): drain says "can't read". One that puts the deadline off for good: the drain ends at its own.
14. Old state folder tricks: bad counts, bad `previous`, symlink, a FIFO (timeout 124 would fail the test).
15. A background swapper as user `ansekai` replaces `.part*`/`.tmp*` files in the server's folders with links to `/root/canary` while drain and os-check run; the canary must stay untouched. A FIFO as `os-updates.json` holds nobody, and a link in Caddy's folder doesn't bring a file of root into `tls`.
16. Backups: the newest three old ones stay, the result is in `backup.json`, too little room writes nothing, a migration isn't disturbed; root's folder and files only, the old folder goes with its last dump, and a dump goes back as the user of the server. An error in letters of more than one byte still makes a result the server reads. Then installs by hand over SSH: one that loses its terminal in the health check ends well, one stopped with Ctrl+C there goes back, one cut off by a power cut before its scripts were done is finished by the next start. A key list with the signature of another is replaced. Docs that stay while their user turns a folder into a link bring no file of root along. And a server on the real 1.18.0 (from the tag in git) comes here by a rollout, and by `ship.sh` after a start that took only the files; an install that stops at Caddy leaves its docs working, and the whole network can go back to it. Last a server that built its own code: a package whose migrations fail changes nothing, a broken one goes back to the built tree, a cut between a folder and its link is mended by the start, and a good one goes in. Between those, four steps about ways back and cuts. A release that was put in place by an install that was killed or cut off is never the way back, an older one comes back when the one before doesn't answer any more, a `rollback` to one that doesn't answer stays, a server without marks that was stopped goes back to what was there, and a unit that can't start its server goes with its release. A package that is cut off in its setup is finished by the next start, and without a note of it by the next install. Links that lead nowhere or to a folder of root, a folder as `request.json` and files that come and go in `/var/lib/ansekai` stop no install and no backup; without the disk of the storage nothing is installed and the server goes on. The power goes on the way back too, and in the check. While PostgreSQL is away in the middle of a check, or the disk of the storage after a power cut, no release gets a mark, no older one starts on the empty folder, and the check goes on by itself once they are back. A release made for another version of Node.js brings it, and the way back has the one of before. On a full disk the old releases go and nothing lands anywhere else, `ship.sh` leaves no half file, and an older release by hand leaves neither its tools nor its options. And the way from 1.18.0 is cut at the packages, in Node.js, on a full disk and right after the switch, with a good and a broken release, and in the middle of a take.
17. Caddy admin API is on a unix socket, not port 2019. A certificate beside the key of another one isn't taken.
18. The panel, the docs and the server run as three users; from inside the panel and the docs neither `ansekai.env`, `/var/lib/ansekai` nor the server's environment can be read, and from the docs not the panel's. Each reads its own environment first, so a command that can't run doesn't pass as one that was refused.
19. The main itself: the real `install.sh --release` with a stand-in for `podman` that leaves what a build leaves. The release goes to `latest.json` once it answered there; a broken one goes back, `latest.json` stays, and `announce` refuses it, also after a good one came and its folder is gone, and one that was built and never installed.
20. The real `build_library` of `install.sh` with one small library: a first build, one that is there already, and one over an older version whose file somebody has open.

21. A way back to a release that knows the use of the main only under no name: its row is handed over with the server stopped, and stays as it is on the way to one that knows the names. Then a main with a paper of its own, with the paper of another machine, with a number and no paper, and with charges that rest: each time it refuses to go back to a release without `220_office.sql` and stays on its own. It goes to one that has the migration, and as a node to any. Last a release whose server ends with 78 is shipped to a machine with older releases that answer: none of them is started, not by the install, by `rollback` or after a power cut, and the server comes back with its release once it runs here again.
22. The locked copies, in seven steps at the end, with both servers installed and a user of the main as the computer of the owner. Without a key nothing leaves. `restore.sh keys` with passwords from `answers.py`: a wrong one makes no key, a server without `ansekai-copies` stops it before anything changes, one whose first copy isn't made is no end with Done, then a copy of each server is on the other one, nobody else reaches it and the address outside hears of it. Refused, each with its reason, its alert and a `/fail`, and with the good copy still there: a file that isn't the signed one, a changed one, a longer one, one signed by another key, from the future, of another server, locked for other keys, with a label that isn't numbers or holds more than that, as big as the disk, a list without an end, an older release; a line that breaks, a redirect, a server that sends a byte a second, two runs at once, one that was killed, an old copy again, a call that got lost, a jump in size. A month of nights and then ten copies of rubbish above the limit: every good night stays. A clock five years ahead, a disk without room. A copy that fails (no `age`, a full disk, a weak key, no sign key, a kill in the middle, traps in the folder of Caddy and in the database) beside a backup that is good. `restore.sh try` with a wrong password, both keys, `--keep`, a taker that gives another file, a dump that starts a program (shown to work as a superuser first), tars that leave their folder, labels that lead somewhere else or lie thousands deep, a server that never answers or never stops while the copy of another one is opened, a server with another sign key, a new copy with the key of before, and one whose name is a command. A new server that is named alone, all of them in another order, and one that is gone for good: its copies are listed and open, and it comes back. Last `uninstall.sh --purge --yes`, which leaves the copies of the other server.

23. `way-back.sh` on machines of its own, see below.

### `Ansekai/deploy/test/way-back.sh` — bringing servers back and moving them

Read by `run.sh`, at its end or alone with `only=way-back`, which takes half an hour. A main, a node, the computer of the owner that is none of them, and new machines made by `machine`. `fills` and `saves` give a server tables and files of players, `has` is everything a player could lose as one line, `leads_to` turns a name to another container, `turns` does that once `restore.sh` waits for it, `took` writes down how long a part took.

1. The copies have the files of players, and who keeps them can read nothing and learns no size. They open with the second key on a computer that knows nothing but what lies beside it, and on the owner's own without any server. Old ones go there after four weeks. An index that is one line without an end takes no memory.
2. A node comes back. Its last copy has commands in `install.conf`, `LD_PRELOAD` in `ansekai.env` and links in the folder of Caddy. The main still hears it, then not anymore, a wrong word ends it, the owner's computer goes away in the middle of the install and then the power of the new machine, and the same command goes on. Ctrl+C while files travel ends it and asks nothing, and at some sixty other moments it ends within seconds and leaves nothing, a machine that wants a password is refused, and while the old machine is back nothing starts. Everything is there, nothing of the commands ran, and nobody can read the secrets.
3. A living node moves. It can't be brought back beside itself, its last copy fails and it runs on, the owner's computer falls asleep while rooms end and the server stays, a move is taken back while they end and another window still looks on, it goes back before it ever ran elsewhere, a second run ends the rooms sooner, the new machine has no room in the last step, somebody changes the settings before the last copy, a stopped release key and a server that draws on the terminal are refused, it moves with rooms that end, its old machine is started, updated and installed and stays still, it goes back once more with the loss that was agreed to, and it moves to the end: nothing of it is left on the machine before.
4. The only server left lies: a release nobody signed, a changed package and changed packs are refused, and nothing gets to the new machine that would run.
5. A main comes back with its paper, a number for its next release that the nodes take, and a server that was taken out meanwhile stays out.

### `Ansekai/deploy/test/stub/main.py` — fake main for the rollout test

A Python `ThreadingHTTPServer` on port 8080, or the one in `PORT`, inside the `main` container. Requires header `X-Ansekai-Network-Key` equal to `ansekai-net:test:secret` (else 403). `GET /api/network/release` returns the newest manifest (for `want=approved` the one whose sequence the file `/tmp/approved` holds, or 404 when it is empty), its signature in hex, the key list, and its signature (the same shape the real server gives); if `/tmp/lie.json`, or the file `LIE` names, exists, it returns that instead and a package that isn't one (this is how the test makes a member lie). `GET /api/network/release/package?name=...` returns the package file (uses `os.path.basename` of the name). Else 404. Logging is silenced.

### `Ansekai/deploy/test/stub/server.mjs` — fake panel

Four lines: an HTTP server on `127.0.0.1:$PORT` (default 3000) that answers "panel" to everything. Any answer counts as running for `health`.

### `Ansekai/deploy/test/stub/docs.mjs` — fake docs

An HTTP server on `127.0.0.1:$PORT` (default 3001) that asks `$ANSEKAI_BACKEND_URL/api/docs` with the headers the docs send and answers with what came back, so the test sees whom the server takes the docs for.

### `Ansekai/deploy/test/stub/answers.py` — somebody at the keyboard

`answers.py '[["what it asks", "the answer"], ...]' <program>` runs a program with a terminal of its own and types each answer once its question showed up, in this order. The answer `^C` presses Ctrl+C. `age` takes a password from a terminal and nowhere else.

### `Ansekai/deploy/uninstall.sh` — take Ansekai off a server

Options `--purge` and `--yes`. Needs root. Reads `domain`, `tls_port`, `tcp_port`, `udp_port` from `install.conf`. With `--purge` and no `--yes` the user must type the domain (or "delete" if unknown). Steps: disable and remove all units (`ansekai-backend/panel/docs/guard`, cert, backup, release-check, release-take path and service, os-check, firewall, copies timers/services), remove the scripts in `/usr/local/sbin` (`ansekai-sync-certs`, `ansekai-backup`, `ansekai-copies`, `ansekai-firewall`, `ansekai-os-check`, `ansekai-release`) and sysctl file. Caddy: only if the Caddyfile contains "Written by install.sh" it is replaced with a comment and Caddy is stopped; otherwise left. Firewall: closes game port rules, `ansekai-member` rules, and if Cloudflare rules existed re-opens 443 to everyone; 80, 443 and SSH stay. Removes `/opt/ansekai` and the LLVM apt list/key. Without `--purge` it says what stays, the last locked copies of this server too. With `--purge`: drops database and role `ansekai`, deletes `$DATA`, `/var/backups/ansekai`, `/var/backups/ansekai-out`, `$ETC` and `/var/lib/ansekai-release`, asks apart for the locked copies of other servers (the word `copies` deletes them, `--yes` leaves them), removes the users `ansekai`, `ansekai-web` and `ansekai-docs`. Without it, database, player files, backups and settings stay and `install.sh` can set it up again. The marker "Written by install.sh" is the first line of `Caddyfile.template`, so a Caddyfile made by `install.sh` matches.

### `Ansekai/deploy/watch/worker.js` — Cloudflare Worker that watches every server from outside

A server cannot tell you its whole machine is down; this does. Cron every minute (see `wrangler.toml`).

#### Constants
`kTries = 3`, `kTryEvery = 20_000` ms (between tries; fits a systemd restart), `kAskTimeout = 10_000` ms, `kRemindEvery = 30 * 60_000` ms.

#### default export `{ scheduled, fetch }`
`scheduled(event, env, context)` runs `watch(env)` in `context.waitUntil`. `fetch()` always answers 404 "Not found" (nothing public).

#### `watch(env, sleep)`
Exported (the test uses it). Reads `env.SERVERS` (comma list, trims spaces and trailing slashes), the previous state from KV `env.STATE` key `state` (JSON), checks all servers in parallel with `check`. For each server: ok and known as down: sends "Resolved ... It was down for N" and drops it from state. Not ok and not known: records `{since, toldAt}` and sends "Problem". Not ok and known and `now - toldAt >= 30 min`: "Still a problem" and updates `toldAt`. Otherwise keeps the old entry. KV is written only when the JSON differs (free KV allows 1000 writes a day).

#### `check`
Up to 3 tries; between tries `sleep(20 s)`. Each try `fetch(<server>/api/health)` with 10 s timeout and user agent `ansekai-watch`. OK means `response.ok`. A bad status builds the reason `It answers <status>` plus `, failing: a, b` when the body has a `failing` array. A timeout gives "No answer in 10 s."; other errors give "It can't be reached: ...". A server that answers any one try is alive.

#### `minutes`
Formats a duration: under 60 minutes `N min` (at least 1), else `H h M min`.

#### `send`
Text `"<state>: <title>\n<detail>\n(ansekai-watch)"`. Sends to every configured channel with `Promise.allSettled`, so one failure does not stop the others: Telegram (`TELEGRAM_TOKEN` + `TELEGRAM_CHAT`), Discord (`DISCORD_WEBHOOK`), email (`EMAIL`, `EMAIL_FROM`, `EMAIL_TO`). Failures are only logged with `console.error`.

#### `post`
POST JSON to a URL; throws if not ok (`<host> answered <status>`).

#### `mail`
Imports `cloudflare:email` lazily, builds a plain-text RFC 822 message (From, To, Subject, Message-ID, Date, MIME, UTF-8) and `env.EMAIL.send`.

### `Ansekai/deploy/watch/worker.test.mjs` — tests of the watcher (`node --test`)

Fake `env` (KV with a `writes` counter) and `pretend(answers, sent)`, which replaces `globalThis.fetch`: Telegram/Discord calls are recorded, a server host maps to a status (missing = throws, 503 = body `failing: ["database"]`).

#### test "a server that is down is told once, again after half an hour and once when it is back"
Healthy: no message, no KV write. One server unreachable: one message on each of Telegram and Discord starting `Problem: https://node.test is down\nIt can't be reached`. After 10 minutes: nothing. After 31 minutes in total: "Still a problem" and one more write. 503 still counts as down. Back up: "Resolved ... It was down for 36 min" and state becomes `{}`. It fakes `Date.now`.

#### test "a server that answers one of its three asks isn't down, a 503 says what fails"
main.test fails twice then answers on the third (3 asks, no alert); node.test answers 503 with `failing: ["database","disk"]`: two messages (both channels) containing "It answers 503, failing: database, disk."

## Settings, constants and limits

| Name | Value | Meaning |
| --- | --- | --- |
| `SRC` / `DEPS` / `NODE` | `/opt/ansekai/src` / `deps` / `node` | Code, built libraries, Node.js |
| `NODES` | `/opt/ansekai/nodes` | Each Node.js in a folder `v<version>` |
| `DATA` / `ETC` | `/var/lib/ansekai` / `/etc/ansekai` | Data and settings |
| `STATE` (release.sh) | `/var/lib/ansekai-release` | Root's own release state |
| `LOCKS` | `/var/lib/ansekai-release/locks` | `install`, `database`, `build`; 700, only root opens them |
| `UPDATE` | `/var/lib/ansekai/update` | request/status/take files shared with the server |
| `CLANG` | 21 (fallback 19+) | Compiler, C++23 |
| `NGHTTP3` / `NGTCP2` / `CASSANDRA` | 1.18.0 / 1.25.0 / 2.17.1 | Libraries built with sha256 check |
| `NODE_VERSION` | 24.24.0 | Node.js of the LTS line (panel needs 20.9+), with the sha256 of both archives |
| `LLVM_KEY` / `CADDY_KEY` | fingerprints | The keys of the apt repositories, checked by `apt_key` |
| default ports | panel 3000, docs 3001, docs API 3002, server 4000, TLS 4443, TCP 4001, UDP 4002 | 80 and 443 are refused (Caddy) |
| gossip / peer port | 4004 udp / 4006 tcp+udp | Between servers of a network, from `ansekai.env` |
| min kernel / OpenSSL / Caddy | 6.0 / 3.5 / 2.10 (when its repo is used) | Hard checks |
| members file limit | 256 lines | More: file ignored |
| allowed member ranges | IPv4 /16..32, IPv6 /48..128 | Wider ones skipped |
| drain default | 24 hours | Deadline written in `request.json` (milliseconds) |
| drain timings | poll 10 s, no status after 30 s, status stale 60 s, deadline grace 120 s, three starts within ten minutes of each other, progress every 300 s | See `drain` |
| `health` | 50 tries, 2 s apart, six good ones in a row from one process | Any HTTP status 1xx-5xx is alive |
| kept releases | the one that runs, the one before, the one of `latest.json` and one more that answered, folders and packages | `prune` cleans the rest |
| migrations of a release | 30 min of waiting for a busy table | `migrate.sh`, `ANSEKAI_MIGRATE_SECONDS` |
| install lock | an install waits 2 h for another one, a start doesn't wait, the check after it 2.5 h | `$LOCKS/install` |
| backup keep | 14 days, the newest 3 always | `backup.sh`, in `/var/backups/ansekai` |
| room for a backup | the last one and a quarter more, plus 1 GB | `backup.sh` writes nothing with less |
| locked copies of this server | the last 3 | `OUT_KEEP`, in `/var/backups/ansekai-out` |
| copies of another server | the newest 3, 14 days, 4 weeks | `NEWEST`, `DAYS`, `WEEKS` in `copies.py` |
| room for them | 2 GB or a tenth of the disk for each server, a copy a quarter of that at most; 3 GB or a tenth of the disk stays free | `LIMIT` or `limit <MB>` in `copy-takes`, `SPARE`; above it the last 2 (`EXTRA`) |
| a copy is late | after 26 hours | `SILENT` |
| `PACK`, `STEP`, `FILES` in `copies.py` | 32 MB, 1 MB, 5 GB | a pack of files of players at most, the last one is filled up to a whole number of these, and the packs of one server (or a tenth of the disk, `ANSEKAI_COPY_FILES_MB`) |
| the routes of the copies | 240 lists and 30 files an hour, 600 packs a day for one address, 2000 packs a day for all, 2 files at once, 16 for everybody | `backend/src/network/copies.cpp` |
| copies on the owner's computer | the last 8 of each server | `KEEP` in `restore.sh` |
| time of a timer's run | firewall 1 min, certs 2 min, os-check 10 min | `TimeoutStartSec` of the units |
| answer / package of a member | 1 MB / 1 GiB at most | `ask`, `MAX_PACKAGE` |
| answer of the database | 30 s, 64 KB at most | `network` |
| sync-certs tries in install | 36 x 5 s | 3 minutes |
| Caddy reload/restart timeout | 120 s | `install.sh` |
| `ship.sh` `--wave` | 5 | Servers in parallel after the canary |
| ship watch | poll 15 s, 20 lost reads, note every 300 s | |
| `NAME` (ses.sh) | `ansekai-games` | Configuration set, topic, queue and user in AWS |
| queue of `ses.sh` | 14 days, 60 s | How long it keeps a message, how long one that was taken stays hidden |
| `ANSEKAI_SES_REGION`, `_KEY_ID`, `_SECRET`, `_DOMAIN`, `_SET`, `_QUEUE` | empty | Addresses for games, in `ansekai.env` of the main. All six, or there are none |
| watch worker | 3 tries, 20 s apart, 10 s timeout, remind every 30 min | cron every minute |
| `put`/`backup`/`os-check` files | 0600 while writing | Then renamed |
| `IMAGE` | `docker.io/library/debian:13` with its digest | Build container |
| frontend secret | 32 random bytes hex | `ANSEKAI_FRONTEND_SECRET` |
| setup code | 24 random bytes hex | `ANSEKAI_SETUP_TOKEN` |
| DB password | 24 random bytes hex | In `DATABASE_URL` |

## Things that bite

- **The server's folders are not trusted.** `/var/lib/ansekai/*` belongs to user `ansekai`, which could swap a name for a symlink or FIFO while root works. That is why root code uses `put` and `server_file`, the Python `O_NOFOLLOW` + `O_NONBLOCK` pattern, and `count`/`seen` for numbers. Never write to those folders with plain `>`, read them with `cat` or `[[ -f ]]` and a read after it, or put a value from them into `(( ))`.
- **The database isn't trusted either.** The server writes it, so a name, a role or a key from it is input: check its shape (`url_of`, `count`, a regex) before a program gets it, and put `--` before it.
- **What root runs must be root's.** Unpack with `--no-same-owner`, copy with `--chown=root:root`: an archive and a clone carry the numbers of other people's users.
- **`python3` always with `-I`** in these scripts, else it loads modules from the folder root stands in.
- **Nothing about a locked copy counts before its signature**, and only its age makes one leave. A server that was broken into has its key: a check that trusts what it says, or a rule that makes room for new copies, would let it push out the good ones.
- **Never pass a secret as an argument** (ps shows it). The scripts use environment variables, stdin, or bash substitution. Keep that.
- **Sequences only go up.** A rollback is a new manifest with a higher sequence (`announce`), not an older one. A server refuses older lists and releases.
- **`--now` skips the wait for rooms.** Rooms still run their stop. Without it an install can wait up to 24 hours.
- **Order in `install.sh`:** ports before builds; `ansekai.env` before `panel.env` (the frontend secret); the database before `apply --no-restart` (the release brings it to its build), that before the services; `check_ports` again before Caddy; `docs.env` only once Caddy runs with the door it names; `confirm` last. `set -e` stops at the first failing command.
- **The options are remembered, a few are not:** `--take-ports`, `--now`, `--update-caddy`, `--release`, `--package` and `--build-only` are never saved.
- **Source mode refuses on a release server** (`/opt/ansekai/src` is a symlink). Update such a server with `ship.sh` or `install.sh --package`.
- **Every way to a release ends in its `install.sh`**, a start too. The files alone run the new server with the units, the firewall and the backup of the one before, and nobody sees it: `system` says whose they are, the server tells the main, and a rollout counts a node only with both.
- **`take` runs a copy of release.sh** because the install replaces the installed script mid-run.
- **`ship.sh`'s `failed` array is global**, so after one failure no later wave runs. Rerun `ship.sh` for the rest: a server already on that release works again.
- **`ship.sh` verifies with the main's `release.sh`** before it runs anything from the package. Do not change it to use the package's own copy: a bad package would run as root.
- **Docs in releases** only if `docs=` is in `install.conf` of the main when building.
- **`hold-release`** file in `/etc/ansekai` freezes a server's release: `ship.sh`, `install.sh` and `apply` fail and change nothing, `update` and a start leave it alone.
- **The `ANSEKAI_SES_` lines are for the main only.** The mails of games on nodes go over the main. A copy of the key on a node does nothing but lie around.
- **Other `ANSEKAI_SES_` settings need a new check.** Also a new key: until **Check now** went well again no game sends from our addresses.
- **Cloudflare mode** closes 443 to everyone except Cloudflare ranges; if the list cannot be read and no old copy exists, install fails.
- **Firewall script ignores a symlinked members file** (tested). Do not "fix" it to follow links.
- **A release is on trial until `confirm`.** From before the switch until its check the file `trying` names it, also when this server goes back to it. Every way out of an install has to end in `confirm`, `go_back` or `abandon`, or leave `trying` for the next start.
- **`set -e` ends at a condition.** A function in an `if`, before `||` or `&&`, or in `$( )` goes on after every error inside of it. One that relies on `set -e` is called as a line of its own or with `attempt`; the others check each step.
- **`previous` names only a release that answered here**, or on a server from before the marks one that ran. `apply`, `confirm` and `go_back` write it. The marks `answered` and `failed` lie in the folder of the release and go with it.
- **What a server runs is what its folder says.** `current/version` and `current/manifest.json`, not the files in `$STATE`: use `running` and `installed`.
- **Files of root are written with `record` and `place`**, so a power cut or a full disk never leaves half of one.
- **Migrations only add.** The server before still serves on them during an install, and runs on them again when the release goes back.
- **`health` counts a 503 as alive.** That is on purpose so a database outage does not roll back a good release.
- **Test needs time:** install.sh waits up to 3 minutes for a certificate on every run, so the tests assert on log lines, not time.
- **The watch worker writes KV only on change.** Writing every minute would pass the free quota.

## How to change it

1. **Add a new option to install.sh** (for example `--foo-port`): add the variable with its default near `panel_port`; add it to the `case` loop; validate it in the port loop if it is a port; write it into the `put "$CONF"` block so it is remembered; use it where needed (`set_env`, templates, `ufw`, `check_own_ports`). If it goes into a template, add the `@FOO@` placeholder in the template and a `sed -e` for it.
2. **Add a new systemd unit or timer:** put the file in `Ansekai/deploy/systemd/`; `install.sh` copies the whole folder. Add its name to a `turn_on` line, and to the unit list of `uninstall.sh`. If it runs a script, add a `put /usr/local/sbin/ansekai-<name> 755 root:root <...` line next to the other scripts in the "Services" section and remove it in `uninstall.sh`.
3. **Add a new field to the release manifest:** add it to the Python in `sign_manifest`; read it with `field` where it matters (`verify` for a check; `install.sh` for an action, as `caddy` is read). If it is a number, read it with `count`. Add a step in `test/run.sh`. Remember: old servers ignore unknown fields.
4. **Add a script that root runs on the server's folders:** copy the pattern of `os-check.sh` (read with `O_NOFOLLOW`, `O_NONBLOCK` and `S_ISREG`, write a `.part` and `rename`), or call `server_file` and `put` in `release.sh`. Add a case to the swapper test in `test/run.sh` (add the folder to `folders`), and try a FIFO.
5. **Watch another channel (for example Slack):** in `watch/worker.js`, add an `if (env.SLACK_WEBHOOK)` branch in `send` that pushes a `post(...)`, add a test in `worker.test.mjs` with `pretend` recording it, and document the variable in `watch/README.md` and `wrangler.toml`.
