# deploy — part 1: install, release, ship, scripts, tests and the watcher

## What this part is

`Ansekai/deploy` is the folder that puts Ansekai on a real Linux server and keeps it updated. Ansekai is the game backend (a C++ server plus a Next.js site with the admin panel). Tsunagi is the io_uring network engine the server is built on, Kura is the object store, Docs is the docs site. All four live side by side as folders: `Ansekai`, `Tsunagi`, `Kura`, `Docs`.

The files in this chunk are mostly bash scripts. They do four jobs:

1. **Install** a server from source (`push.sh` + `install.sh`) or from a signed package (`install.sh --package`).
2. **Release**: the "main" server (the first server of a network, the one that owns the admin side) builds the code once inside a Debian 13 container, packs it, and signs it (`release.sh`, `release-keys.sh`). Other servers ("nodes") only install the package, they never build. `ship.sh` sends the package to nodes. A node can also pull it itself (`release.sh update` / `take`).
3. **Small timers** that run on every server: nightly database backup (`backup.sh`), firewall for other members (`firewall.sh`), security-update counter (`os-check.sh`), certificate copy (`sync-certs.sh`).
4. **Test and watch**: `test/run.sh` runs the whole deploy in two Debian containers; `watch/worker.js` is a Cloudflare Worker that pings every server from outside and sends alerts.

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
                                          Node.js -> /opt/ansekai/node
                                          users, folders, PostgreSQL role + database
                                          writes /etc/ansekai/ansekai.env, panel.env, docs.env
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
              -> sign_manifest -> release-N.json (+ .sig), latest.json links
         -> release.sh drain   (main takes no new rooms, waits)
         -> release.sh apply manifest --no-restart
         -> services, Caddy, ... restart
         -> release.sh health ; on failure release.sh rollback

main:  ship.sh root@node1 root@node2 ...     (canary first, then waves)
         scp package + manifest + keys + release.sh
         ssh: verify with the main's release.sh, unpack only deploy/ folder,
              systemd-run  release.sh install  -> drain -> install.sh --package -> health

node (auto): release-take.path sees take.json -> release.sh take -> update
             -> find_release asks main/members -> verify -> drain -> install_release
node boot:   ansekai-release-check.service -> release.sh update --boot
```

Trust chain on a server: `/etc/ansekai/root.pub` (given once by hand) verifies `release-keys.json`; a key in that list verifies the manifest; the manifest's sha256 verifies the package.

## Files

### `Ansekai/deploy/install.sh` — sets up or updates one server

One long script, run as root. Every step can be repeated. It remembers its options in `/etc/ansekai/install.conf` and loads that file at start, so a run with no options is an update. Modes (the variable `mode`): `source` (default, builds here), `release` (`--release`, main builds a package and installs it), `package` (`--package <manifest>`, install a signed release), `build` (`--build-only`, used inside the container: only builds). The script is a straight line of steps, with a few helper functions defined along the way.

#### Header variables and constants
Set at the top: `SRC=/opt/ansekai/src`, `DEPS=/opt/ansekai/deps`, `NODE=/opt/ansekai/node`, `DATA=/var/lib/ansekai`, `ETC=/etc/ansekai`, `CONF=$ETC/install.conf`, `DEPLOY=$SRC/Ansekai/deploy`. Versions with sha256 checks: `CLANG=21`, `NGHTTP3=1.18.0`, `NGTCP2=1.25.0`, `CASSANDRA=2.17.1` (each with `_SHA`), `NODE_LINE=latest-v24.x`. Option variables with defaults: `domain`, `email`, `docs`, `region=Europe`, `firewall=true`, `cloudflare=false`, `game_domain`, `panel_port=3000`, `docs_port=3001`, `server_port=4000`, `tls_port=4443`, `tcp_port=4001`, `udp_port=4002`, `members`, `local_certs=false`. After `. "$CONF"` they take last run's values. Never remembered (reset every run): `take_ports`, `now`, `update_caddy`, `mode`, `manifest`. `old_tls_port/old_tcp_port/old_udp_port` keep last run's game ports so the firewall can close them if they moved. `set -euo pipefail` and `shopt -u patsub_replacement` (so a `&` in a replacement text stays a `&` on bash 5.2).

#### `say`
Prints a bold `== title` line. Used between steps.

#### `fail`
Prints a red `error:` message to stderr and exits 1. Used everywhere for checks.

#### `port_owner`
`port_owner <port> [udp]` prints `"name pid"` of the program that listens on the port, empty if none. Uses `ss`. A free port must not stop the script, so it ends with `|| true`. Called by `check_ports` and `check_own_ports`.

#### `check_own_ports`
Checks the ports of Ansekai: seven checks in all (panel, docs only if `--docs`, server, game HTTPS on TCP, WebTransport on UDP of the TLS port, game TCP, game UDP). If another program holds one, it lists it with the option that moves it (for example `--panel-port`) and exits 1. A port held by a unit whose name starts with `ansekai-` is skipped (the old run's service will restart on the new build). Why: a taken port would only show after the long builds.

#### `check_ports`
Caddy needs 80 and 443. Finds who holds them. If it is `caddy`, fine. If it is nginx, apache2/httpd or lighttpd, the script knows the service name. With `--take-ports` (variable `take_ports`) and only known web servers, it runs `systemctl disable --now` on them. Otherwise it prints what holds the ports, how to stop it, and exits 1. An unknown program is never touched. It is called twice: before the builds, and again right before Caddy is started (after the Caddyfile is validated).

#### Option parsing loop
A `while/case` over arguments: `--domain --email --docs --no-docs --region --panel-port --docs-port --server-port --tls-port --tcp-port --udp-port --no-firewall --cloudflare --no-cloudflare --game-domain --take-ports --now --update-caddy --members --local-certs --release --package --build-only`. Unknown option: `fail`. `--package` runs `readlink -f` on the manifest path. `--no-cloudflare` also clears `game_domain`.

#### Validation block
- Must be root.
- `--domain` and `--email` are needed unless `mode=build` (they may come from `install.conf`).
- `--cloudflare` needs a `--game-domain` different from the domain (Cloudflare only carries HTTPS on 443, game ports need a name that is not proxied).
- Each port is a number 1..65535 and not 80/443.
- Each `--members` entry must be an IP (v4 or v6, optional `/prefix`); names are refused because the firewall would need DNS.
- The panel, docs, server, TLS and TCP ports must be five different numbers; `udp_port` must differ from `tls_port` (WebTransport uses UDP of the TLS port).
- `RELEASE` is set to the `release.sh` next to this script.
- In `source` mode, refuse if `/opt/ansekai/src` is a symlink (the server installs releases; building in place would write into a release).

#### Writing `install.conf`
Unless `mode=build`, writes all remembered options to `$CONF`. The region is written with `printf %q` so "North America" survives.

#### Copying code into `SRC`
`here` is the repo folder two levels above this script. In `source` mode, if the script runs from somewhere other than `SRC`, it installs rsync if missing and rsyncs `Ansekai`, `Tsunagi`, `Kura`, `Docs` (also `Ansekai-Docs` renamed to `Docs`) into `SRC`, excluding `.git`, `build`, `node_modules`, `.next`, `.env*`, `automation`, `build.sh`, `/SDKs/`, `/backend/storage/`, `/backend/cache/`, `tsconfig.tsbuildinfo`. `--delete` is used, so the target mirrors the source. In `source`/`build` mode `Ansekai`, `Tsunagi`, `Kura` must exist under `SRC`; `--docs` needs `Docs`.

#### OS and kernel checks
`/etc/os-release` must say Debian or Ubuntu. Kernel must be 6.0 or newer (io_uring multishot receive). Ports are checked before this (not in build mode).

#### Packages
`apt-get install` with a list per mode: build (compilers, cmake, ninja, dev libs), package/release (runtime packages incl. `postgresql`, `caddy`), source (both). Then OpenSSL must be 3.5+ (QUIC, Argon2 need it), else `fail`.

#### Caddy from its own repository
If `mode=package` and the verified manifest has `"caddy": "upstream"`, `update_caddy` becomes true. With `--update-caddy` and no source list yet: adds the Caddy apt key and list, downloads the package first, removes the distro Caddy, installs the new one (`--force-confold` keeps config). With the list already there: just installs. Then if the list exists, Caddy must be 2.10 or newer (X25519MLKEM768 post-quantum key exchange), else `fail`.

#### clang
In `source`/`build` mode, if `clang++-21` is missing: use apt.llvm.org if it has a branch for the distro codename, otherwise the distro `clang` which must be 19+ (C++23).

#### `build_library`
The libraries step (these three calls and the `ngtcp2` check) runs only in `source` and `build` mode; `package` and `release` servers get the libraries from the package (`deps/lib`).

`build_library <name> <version> <url> <sha> <pkg-config module> [cmake args]`. If `pkg-config` already reports that exact version, prints "is there" and returns. Otherwise downloads the tar to `/opt/ansekai/downloads`, checks sha256, extracts to a temp dir, builds with CMake+Ninja into `DEPS` with RPATH `$DEPS/lib`, installs, removes the temp dir. Called for nghttp3, ngtcp2 (with OpenSSL backend) and the Cassandra driver (`-Wno-error`, policy minimum 3.5). After, `libngtcp2_crypto_ossl` must exist. The libraries stay out of system paths (`/etc/ld.so.conf.d/ansekai.conf` is removed) so the distro curl does not load them.

#### Node.js block
Picks `x64` or `arm64` from `uname -m`, reads `SHASUMS256.txt` of the `latest-v24.x` line, finds the tarball name and version. If `$NODE/bin/node --version` differs, downloads, checks sha256, empties (not removes) `$NODE`, extracts. Puts `$NODE/bin` first in `PATH`.

#### `build_code`
Builds the server with CMake/Ninja (target `ansekai`, clang 21, release, `CMAKE_BUILD_RPATH=$DEPS/lib`), then the panel (`frontend`) with `build_site`, then Docs if `--docs` or (build mode and `Docs` exists).

#### `build_site`
`build_site <folder> <settings file>`: in a subshell, loads the env file (if present) with `set -a`, then `npm ci` and `npm run build`. Next.js reads settings at build time. In build mode (`--build-only`), `build_code` runs and the script exits 0.

#### Account and folders
Creates system user `ansekai` (home `$DATA`) and `ansekai-web` (no home; runs panel and docs so a hole in a page reaches neither settings nor data). Creates `$DATA/{storage,cache,backups,update}` and `$ETC/tls`. `$DATA` is `ansekai:ansekai` 750; `$ETC` and `$ETC/tls` are `root:ansekai` 750.

#### Secret key
Right after the folders: if `$ETC/secret.key` is missing or empty, `openssl rand -hex 32` writes a new key into it (`umask 077`, then back to 022) and the script prints `wrote $ETC/secret.key, back it up apart from the backups of the database`. An existing key is never replaced, because what it locked cannot be opened without it. Then the file is `root:ansekai` 640. The server reads it at the start (`ANSEKAI_SECRET_KEY_FILE`, default `/etc/ansekai/secret.key`) and uses it to lock the secrets in the database (`site_settings`, the node secrets in `network_members`, the admin authenticator secrets in `users`). The nightly dump does not hold the key: back the file up apart from the database backups, because a backup that leaks with its key gives both, and give a server that gets a copy of the database the same file. The packages of every mode except `build` include `python3-cryptography`, so `release.sh` can open the locked network secret.

#### Release mode steps
If `mode=release`: `release.sh build "$here"`, manifest is `/opt/ansekai/releases/latest.json`. Unless `--now`, sets `trap '"$RELEASE" undrain' EXIT` and runs `release.sh drain` so the main's rooms end first. Then (every mode except build) runs a full `apt-get upgrade` (with `--force-confold`, `NEEDRESTART_MODE=l`) and the `ansekai-os-check` script if installed. For `release`/`package`, `release.sh apply "$manifest" --no-restart` puts the files in place; the restart happens later.

#### PostgreSQL and `ansekai.env`
`systemctl enable --now postgresql`. If `$ETC/ansekai.env` does not exist, it is made from `ansekai.env.template`, replacing `@DOMAIN@`, `@REGION@` and `@PASSWORD@` (24 random bytes in hex). Done with `umask 027`; file is `root:ansekai` 640. Secrets are put in by bash, never as an argument (ps shows arguments). Then the database password is read back from `DATABASE_URL` (must look like `postgresql://ansekai:<pw>@...`, else `fail`), and the role `ansekai` is created or altered (`ALTER ROLE ... PASSWORD`) via psql stdin, so a restored database or old role still matches the file. The database `ansekai` is created if missing (owner `ansekai`).

#### `set_env`
`set_env NAME VALUE`: if `NAME=` is in `ansekai.env`, replaces the line (through awk's environment so secrets are not arguments); otherwise appends. Used to set `ANSEKAI_PUBLIC_URL`, `ANSEKAI_NODE_NAME` (`game_domain` or `domain`), `ANSEKAI_PORT`, `ANSEKAI_TLS_PORT`, `ANSEKAI_TCP_PORT`, `ANSEKAI_UDP_PORT`, and once `ANSEKAI_FRONTEND_SECRET` (random 32 bytes hex). Everything else the owner wrote stays.

#### `panel.env` and `docs.env`
Rewritten every run, `umask 077`, `root:root` 600. They hold `PORT`, `HOSTNAME=127.0.0.1`, `ANSEKAI_BACKEND_URL`, `ANSEKAI_TRUST_PROXY=true`, `ANSEKAI_FRONTEND_SECRET` (and `ANSEKAI_SITE_URL` for docs). systemd reads them as root before starting the pages. The secret proves to the server that a request really came from Caddy / the panel.

#### Source mode build
After the env files, if `mode=source`: `build_code`, then chown `.next` of the panel (and docs) to `ansekai-web` since Next.js writes its cache while running.

#### Services section
Installs `sync-certs.sh` -> `/usr/local/sbin/ansekai-sync-certs`, `backup.sh` -> `ansekai-backup`, `release.sh` -> `ansekai-release`. Writes `$ETC/domain`, and `$ETC/game-domain` (or deletes it). With `--cloudflare`, downloads Cloudflare IP lists (`ips-v4`, `ips-v6`) with 20 s timeout; a failed download keeps the last list; no list at all is `fail`. Defines `cloudflare_ranges` (prints both lists on one line).
Installs `guard/sysctl.conf` as `/etc/sysctl.d/90-ansekai.conf` and builds `$ETC/guard.nft` from `guard/guard.nft.template` (replacing `@TLS_PORT@`, `@TCP_PORT@`, `@UDP_PORT@`, plus Cloudflare sets `cloudflare4/cloudflare6` in table `inet ansekai_guard` when enabled). Installs every file in `systemd/` into `/etc/systemd/system`, `daemon-reload`, enables `ansekai-backend ansekai-panel ansekai-certs.timer ansekai-backup.timer ansekai-guard ansekai-release-check`, and `enable --now ansekai-release-take.path`. Disables `apt-daily-upgrade.timer` (system updates now go in with a release after rooms end), installs `os-check.sh` and `firewall.sh` as `ansekai-os-check` and `ansekai-firewall`, enables their timers, installs `nftables` if needed, restarts `ansekai-guard`. Docs service: enabled if `--docs`, else disabled and stopped.

#### Caddy section
Writes `/opt/ansekai/errors/502.html` from the template (`@DOCS_URL@`). Builds `/etc/caddy/Caddyfile` from `Caddyfile.template` with `@DOMAIN@ @EMAIL@ @SERVER_PORT@ @PANEL_PORT@ @TRUSTED@ @LOCAL_CERTS@ @FRONTEND_SECRET@`. With Cloudflare, `@TRUSTED@` becomes `trusted_proxies static <ranges>` and `client_ip_headers CF-Connecting-IP`. With `game_domain`, adds a site block redirecting that name to the main domain (only to get its certificate). With `--docs`, appends `Caddyfile.docs.template`. File is `root:caddy` 640 because it holds the frontend secret. `caddy validate`, `check_ports`, `systemctl enable caddy`, then `timeout 120 systemctl reload-or-restart caddy`; if that fails or Caddy is not active, a real restart (a reload once hung forever on a refused ACME certificate). If still not active it prints the last 15 journal lines and `fail`s.

#### Firewall section (only if `firewall=true`)
Installs `ufw`. Allows every SSH port found by `sshd -T` first (default 22) so you are not locked out. Deletes rules of game ports that moved. Allows 80/tcp. Deletes old `ansekai-cloudflare` rules (by number, highest first). With Cloudflare: removes the open 443 rules and allows 443/tcp only from each Cloudflare range (comment `ansekai-cloudflare`); otherwise allows 443 tcp and udp. Allows the TLS port (tcp+udp), TCP port, UDP port. `ufw --force enable`, then runs `ansekai-firewall` once to open member ports.

#### Certificate, restarts, health, "Done"
Tries `ansekai-sync-certs` up to 36 times with 5 s sleep (3 minutes). If `tls.env` still does not exist, prints a hint (the hourly timer tries again). Restarts `ansekai-backend`, `ansekai-panel`, `ansekai-docs` (if used), starts the cert and backup timers. In `release`/`package` mode runs `release.sh health`; if it fails, runs `release.sh rollback` and `fail`s ("the new release didn't answer"). Finally prints the site URLs, an SSH tunnel hint for the first setup (until setup is done the site only answers the local machine), the game ports, how to update, and a note that login mails need a mail server in `ansekai.env`.

Callers: run by hand on a server, by `push.sh` over SSH, by `release.sh build` inside the container (`--build-only`), by `release.sh install` (`--package`), by `test/run.sh` (through `ship.sh --new`).

### `Ansekai/deploy/push.sh` — copy code from your computer to a server and run install.sh

Used for the first install and for updates in source mode. Needs only SSH as root on the server. No functions; one flow.

#### Flow
- No arguments: prints lines 2-7 of itself (usage) and exits 2.
- `server=$1`, the rest are options for `install.sh`.
- `root` = two levels above the script. `Ansekai`, `Tsunagi`, `Kura` must exist there. `Docs` goes along if present, else `Ansekai-Docs` is sent as `Docs` (the `Ansekai-Docs:Docs` pair syntax: `from:to`). If neither exists and `--docs` is among the options, it stops.
- `excludes` array: `.git/ build/ node_modules/ .next/ .env .env.local automation/ build.sh /SDKs/ /backend/storage/ /backend/cache/ tsconfig.tsbuildinfo`. So builds, secrets, player files and the SDKs never leave the computer.
- `ssh $server mkdir -p /opt/ansekai/src`, then `rsync -az --delete` each repository into `/opt/ansekai/src/<to>/`.
- Finally `ssh -t` runs `bash /opt/ansekai/src/Ansekai/deploy/install.sh` with the options passed through `printf '%q '` so a value like "North America" stays one word.

Side effects: writes to the server's `/opt/ansekai/src` (with `--delete`, extra files there are removed). Edge: if the server installs releases (`/opt/ansekai/src` is a symlink), `install.sh` refuses.

### `Ansekai/deploy/release-keys.sh` — the root key tool (runs on the owner's computer, never on a server)

Manages the root key and the signed list of release keys. Files live in `~/.ansekai/release-keys` or the folder `ANSEKAI_KEYS` names: `root.key` (encrypted), `root.pub`, `release-keys.json`, `release-keys.json.sig`.

#### `fail`
Red error, exit 1.

#### `pick_openssl`
Ed25519 whole-file signing needs OpenSSL 3; macOS ships LibreSSL. It tries `$OPENSSL`, `openssl`, and the two Homebrew `openssl@3` paths, and picks the first whose `version` begins with `OpenSSL 3`. Else `fail` with the brew hint. Result stored in `OPENSSL`.

#### `key_id`
`key_id <pub.pem>`: DER of the public key, sha256, first 16 hex characters. This is the "id" used everywhere (manifest `key` field). Uses `shasum` (macOS) or falls back to `sha256sum`.

#### `init`
Makes the folder (mode 700). Refuses if `root.key` exists (a second root key would leave servers with the old one). Generates an Ed25519 key encrypted with AES-256-CBC (asks a password twice), writes `root.pub`, prints the id and tells you to copy `root.key` and its password away and `scp root.pub` to `/etc/ansekai/root.pub` of the main first.

#### `sign`
`sign <release.pub> [--revoke <id>]...`. Checks the root key exists and the release public key is a valid public key. Runs an embedded Python script that loads or creates the list `{"sequence": 0, "keys": [], "revoked": []}`, refuses to add and revoke the same key in one list, refuses to re-add a revoked key ("a stopped key never comes back"), appends the key if new, adds revoked ids (they must be in the list), increments `sequence`, writes `release-keys.json.new`. Moved into place, then signs the whole file with `pkeyutl -sign -rawin` (asks the root password), copies both files into the current folder, runs `show`, and prints the `scp` + `release.sh keys` commands for the main. The sequence rule: servers accept no list older than one they saw.

#### `show`
Prints `list <sequence>` and each key id marked `signs` or `stopped`.

#### Dispatcher
No args: prints usage lines 2-10, exit 2. `init`, `sign`, `show`, else `fail`.

### `Ansekai/deploy/release.sh` — build, sign, verify, install, roll back and roll out releases

The biggest script. One file with many commands (see `case "$command"` at the bottom). It runs on the main and on every node. As root it first calls `own_state`.

#### Constants
`ROOT=/opt/ansekai`, `RELEASES=$ROOT/releases`, `WORK=$ROOT/build` (the container's build tree and caches), `ETC=/etc/ansekai`, `STATE=/var/lib/ansekai-release` (root's own state folder: the server user cannot write here), `OLD_STATE=/var/lib/ansekai/release` (where older versions kept state, which belongs to the server user so it is distrusted), `UPDATE=/var/lib/ansekai/update` (the server user's folder where `request.json`, `status.json`, `take.json`, `take-state.json` live), `CONF=$ETC/install.conf`, `IMAGE=docker.io/library/debian:13`.

#### `say` / `fail`
Same as in install.sh.

#### `field`
`field <json> <key>` prints a field of a JSON file (empty if missing). Via python3.

#### `count`
`count <json> <key>` prints a whole non-negative integer, else exits 1. Why: the value goes into `(( ))`, where text like `a[$(cmd)]` would run as root. Only real ints pass.

#### `key_id`
Same idea as in release-keys.sh with `sha256sum`.

#### `seen`
`seen <name>` reads `$STATE/<name>` (`release` or `keys`) = the highest sequence this server saw; default 0. Must match `^[0-9]{1,18}$` or `fail`.

#### `old_value`
`old_value <name> <maxbytes>` reads a value from the old folder only if it is a plain file and not a symlink, with `timeout 5 head -c`. A FIFO swapped in would otherwise hold root forever.

#### `release_name`
Regex check for a release name: `^[0-9A-Za-z][0-9A-Za-z._+-]{0,63}$` and no `..`. The name goes into paths, so it must be safe.

#### `own_state`
Makes `$STATE` root-owned (755). Once (marker file `moved`), if the old folder exists and is a real directory, copies over only checked values: `release` and `keys` (digits) and `previous` (a valid name), and only if not already present. Then touches `moved` and deletes the old folder. Called at the start of every root run and in `apply`, `take`.

#### `put`
`put <path> [owner]` writes stdin to a file safely: Python opens the folder with `O_NOFOLLOW`, creates a `.part.<random>` file with `O_EXCL|O_NOFOLLOW`, sets owner and mode 644 on the open descriptor, then renames. No call follows a name the server user could have swapped for a link. Used for `request.json` and `take-state.json`.

#### `valid_keys`
Checks `$ETC/release-keys.json` against `$ETC/root.pub` (signature in `.sig`), requires its sequence to be at least `seen keys`, prints the ids that are not revoked, one per line. Fails if `root.pub` or the list is missing.

#### `key_file`
`key_file <id> <outfile>` writes the PEM of a key of the list for `openssl`.

#### `glibc`
Prints the glibc version of this machine (`ldd --version`).

#### `signed`
`signed <manifest>`: the manifest and `.sig` exist; its `key` must be in `valid_keys`; the signature must verify with that key's public part. Nothing of the manifest is used before this holds.

#### `verify`
`verify <manifest>`: `signed`, then sequence not lower than `seen release`, the package file exists and its sha256 equals the manifest's, `arch` equals `uname -m`, the manifest's `glibc` is not newer than this machine's glibc (a binary built on older glibc runs on newer, not the reverse). Prints "release X, sequence N, signed by K: good".

#### `port`
`port <name>` reads `name=` from `install.conf` (last match).

#### `health`
`health [server_port] [panel_port]`: up to 45 tries, 2 s apart. If no argument is given, the ports come from `install.conf` (through `port`), and if that has none, 4000 and 3000. Calls `http://127.0.0.1:<server>/api/health` (2 s timeout) and `http://127.0.0.1:<panel>/` (5 s). Any HTTP status 100-599 counts as "alive" (a 503 means the database is away but the server runs; a node answers 404 for pages it does not show). Only "no connection" is down. Returns 0 or 1. The command line `release.sh health` passes no arguments.

#### `restart`
`daemon-reload`, restart `ansekai-backend ansekai-panel`, and `ansekai-docs` if enabled.

#### `adopt`
For a server that was built in place: if `current` is not a symlink and `/opt/ansekai/src` is a real directory, moves `src` and `deps` into `releases/built-<utc time>/`, links `current` to it, writes a `version` file. So the first package has a "release before" to roll back to. A new server (no `src`) does nothing.

#### `switch`
`switch <version>`: points `current` at `releases/<version>` through `current.next` and an atomic `mv -T` (one rename, never half of two releases); makes `src` and `deps` symlinks to `current/src` and `current/deps` if they are not.

#### `apply`
`apply <manifest> [yes|no]`. Verifies; if `$ETC/hold-release` exists, prints and returns (the owner froze this server). If the target folder is missing: unpacks the package into `<version>.part`, chmod 755, writes `version`, makes user `ansekai-web` if missing, chowns the `.next` caches, renames into place. Then `own_state`, `adopt`, reads the previous release name; if the new release has no `Docs` but the previous did, copies the previous docs in. Writes `previous`, runs `switch`, writes `release` and `keys` sequences, copies the manifest and its signature into `$STATE`. With `yes`: `restart` + `health`; on failure goes back to the previous release (`switch`, `restart`) and `fail`s. Finally keeps only three release folders (new, previous, one more) and three packages. Prints "release X is installed". Callers: `install.sh` (with `no`: the restart happens later), `update --boot` (no), CLI.

#### `rollback`
Reads `$STATE/previous`, checks it is a valid name and exists, `switch`, `restart`, `health`. Fails with a hint if the previous one does not answer either.

#### `release_key`
On the main: if `$ETC/release.key` is missing, makes an Ed25519 key (umask 077) and `release.pub`, prints its id and the steps to sign it with the root key (`release-keys.sh sign`, scp, `release.sh keys`).

#### `drain`
`drain [hours=24]`: asks the server to take no new rooms and waits until its rooms end. Returns at once if `ansekai-backend` is not active. Replaces a symlinked `$UPDATE`, creates it owned by `ansekai`, and writes `request.json` `{"deadline": <ms>}` (through `put`) unless one exists (an earlier request keeps its deadline: the admin may have brought it closer). Then loops every 10 s:
- No `status.json` after 30 s: "a build from before updates", installs now.
- `rooms`, `at`, `deadline` of `status.json` are read through `count`; unreadable values: "installs now" (this is what the test checks).
- `at` older than 60 s: the server stopped reporting, install now.
- no rooms and waited at least 30 s (homes need a few seconds to learn the server takes no rooms): "no room is left".
- now past deadline plus 2 minutes: install now (the server closes remaining rooms itself at the deadline).
- Prints a progress line every 5 minutes.
Side effects: files in the server's folder, `chown -h`.

#### `undrain`
Deletes `request.json`: the server takes rooms again.

#### `install_release`
`install_release <manifest> <now yes|no> [install.sh options]`. Verifies, extracts only `./src/Ansekai/deploy` of the package to a temp dir, sets `trap undrain EXIT` (the server takes rooms again whatever happens), unless `now=yes` runs `drain`, then runs the packaged `install.sh --package <manifest> <options>`. It runs the install.sh of the release itself because a release may change the system too. Callers: CLI `install` (what `ship.sh` runs), and `update`.

#### `sign_manifest`
`sign_manifest <version> <package>`: sequence = `$ETC/release.sequence` + 1; writes `$RELEASES/release-<seq>.json` with `version, sequence, package, sha256, arch, glibc (from <package>.glibc), key (id of release.pub), made (UTC time)` and `"caddy": "upstream"` when `/etc/apt/sources.list.d/caddy-stable.list` exists (then every server that installs it also switches to Caddy's repository). Signs with `release.key`, saves the new sequence, relinks `latest.json` and `latest.json.sig`, prints the manifest path.

#### `build`
`build <folder with Ansekai Tsunagi Kura [Docs]>`: checks the folders, runs `release_key`, requires a signed key list that allows this server's release key, installs `podman` if missing. Rsyncs the repositories into `$WORK/src` (same excludes as install.sh). Docs are built only if `docs=` is in `install.conf` (their pages name the site address), else `Docs` is removed from the tree. Runs `podman run --rm --network host` with `debian:13` and mounts of src/deps/node/cache at the same paths as on servers (the RPATH and read paths are written into the binary); passes `ANSEKAI_SITE_URL` (from `docs.env`) and `ANSEKAI_BACKEND_URL`; inside it runs `install.sh --build-only` and stores the glibc version in `src/.glibc`. Then packs: copies the `ansekai` binary, `migrations`, `cql`, `mail` folders (if present), the whole `deploy` folder, and `deps/lib`. Inner function `site <from> <to>` copies a Next.js standalone build, its `.next/static`, `public` and `server.mjs` (and `fail`s with a hint if the site was not built with `output: "standalone"`). Tars to `ansekai-<UTC date-time>.tar.gz` (version = that timestamp), moves `.glibc` next to it, calls `sign_manifest`.

#### `keys`
`keys <list> <signature>`: needs `root.pub`; verifies the list's signature; the list's sequence must be greater than the current file's; installs both files (644) and prints the allowed ids.

#### `announce`
`announce [version]`: signs a new manifest (higher sequence) for a package already on the main. Default version = `$STATE/previous`. This is how a rollback reaches other servers: sequences never go down, so a rollback is a new manifest.

#### `network`
`network "<SQL>"`: runs a query with `psql` using the `DATABASE_URL` from `ansekai.env` as the server's own role (never postgres, because a view or function planted in the tables would run as superuser). Parses the URL with a strict regex, passes the password in `PGPASSWORD` of the process environment, 10 s connect timeout, separator `|`. Returns 1 if the URL does not parse.

#### `url_of`
Adds `https://` if the value has no scheme.

#### `ask`
`ask <url> <key> <dir>`: GET `<url>/api/network/release` with header `X-Ansekai-Network-Key` (given as a file of headers through process substitution, not an argument). The answer JSON holds `manifest`, `signature`, `keys`, `keysSignature`. A Python check (its comment says the signature is only checked later) requires: manifest and keys are objects, sequences are whole numbers, version matches the safe regex with no `..`, package equals `ansekai-<version>.tar.gz`. It then writes `manifest.json`, `manifest.json.sig`, `release-keys.json`, `release-keys.json.sig` into the folder. A lying member can therefore give no code, no path.

#### `unlock`
`unlock <value>`: a value that does not start with `enc1:` is printed as it is (a secret from before the lock). Otherwise Python with `cryptography` opens it with AES-256-GCM under the key in `$ETC/secret.key` (hex: 12-byte nonce, then the text and the 16-byte tag, the layout of `auth::encrypt_text`). A wrong key or a changed value fails.

#### `find_release`
A subshell function (so its temp dir always goes away). Reads `network_id, network_secret, role, node_name` from `site_settings`; only a node of a network goes on (`role == node`). The secret goes through `unlock`; when it can't be opened the take stops with an error. Key is `ansekai-net:<id>:<secret>`. Sources: the main's name first, then up to 8 other nodes ordered by `last_seen` (not itself). Asks each with `ask`; keeps the highest sequence; stops after the main answers (the main names the release, members stand in). If none answers: keeps the current release. If the best version equals the installed one, or its sequence is not higher than `seen release`, there is nothing new. A newer key list is taken first via `keys`. `signed` must pass before the package name or sequence is used. Copies the manifest into `$RELEASES/release-<seq>.json`; if the package file is missing, downloads from each source (`/api/network/release/package?name=...`, 600 s limit, `.part` then rename). `verify`, then prints the manifest path (nothing when there is nothing newer).

#### `report`
`report <state> [message] [sequence]`: when `TAKE_ID` is set, writes `take-state.json` `{id, state, message, sequence, at}` (through `put`) so the main's rollout can show progress. States used: `checking`, `held`, `nothing`, `draining`, `installing`, `done`, `failed`.

#### `update`
`update <boot yes|no> <now yes|no>`: at boot, first `undrain` (a start has no rooms; an old request is over). `hold-release` stops it. Calls `find_release`; nothing found reports `nothing`. In boot mode only `apply <manifest> no` (files, services start on them). Otherwise (not `--now`) reports `draining`, `drain`s, then looks again in case a newer release came out in the meantime; reports `installing`, runs `install_release`, reports `done`. Before `drain` it sets `trap undrain EXIT`, so the server takes rooms again if anything fails.

#### `take`
`take`: run as root by `ansekai-release-take.service`. Reads the id from `take.json`, deletes it, copies this script to a temp file and runs the copy (`update`), because the install replaces `/usr/local/sbin/ansekai-release` and bash must not read a changed script. Output goes to `$STATE/take.log`. On failure reports `failed` with the last non-blank log line (colors stripped).

#### Dispatcher
Without arguments prints usage and exits 2. Most commands need root. `apply` takes `--no-restart`. `update` takes `--boot` or `--now`. `install <manifest> [--now] [-- install.sh options]`. `drain [hours]` prints that no new rooms come until `undrain` or the next start.

### `Ansekai/deploy/scripts/backup.sh` — nightly PostgreSQL dump, keeps 14 days

Run by `ansekai-backup.service` (timer `ansekai-backup.timer`, every day at 04:00) as root. Writes `/var/lib/ansekai/backups/ansekai-<date>.dump` in custom format. The backup folder belongs to the server user, so the script uses an embedded Python that opens the folder with `O_NOFOLLOW`, creates a `.part.<random>` file (0600, `O_EXCL`), runs `runuser -u postgres -- pg_dump --format=custom ansekai` with stdout set to that descriptor, `fsync`s, renames over the final name. If the dump fails the part file is unlinked. After it, `find` deletes regular files `ansekai-*.dump` older than 14 days in that folder only (`-maxdepth 1 -type f`). The files of the Storage module are not in this dump (`/var/lib/ansekai/storage` must be copied by hand).

### `Ansekai/deploy/scripts/firewall.sh` — open gossip and member-call ports to the other servers

Run by `ansekai-firewall.timer` (1 minute after boot, then every minute) and once by `install.sh`. It exits quietly when `ufw` is absent or inactive. Ports: `ANSEKAI_GOSSIP_PORT` (default 4004, UDP) and `ANSEKAI_PEER_PORT` (default 4006, TCP and UDP) read from `ansekai.env`.
Flow: the wanted addresses are `members=` of `install.conf` plus lines of `/var/lib/ansekai/members` (written by the server; read only if a real file, not a link; comments skipped; more than `limit=256` lines means the file is ignored). Each address must match an IP regex; with a prefix, IPv4 needs /16..32 and IPv6 /48..128 (0.0.0.0/0 or two halves of it would open everything). The have-list is read from `ufw status` rules commented `ansekai-member`. New addresses get three rules (gossip udp, peer tcp, peer udp), with the log line "opened the ports of members to X". Addresses no longer wanted are deleted ("closed the ports ... it left the network"). A second run with no change prints nothing.

### `Ansekai/deploy/scripts/os-check.sh` — counts waiting security updates

Run by `ansekai-os-check.timer` (10 minutes after boot, then every 6 hours) and by `install.sh` once. Nothing is installed: `apt-get -s upgrade` (simulate) lists `Inst` lines containing `-security`. An embedded Python writes `/var/lib/ansekai/os-updates.json` as `{security: <count>, since: <oldest first-seen unix time or 0>, packages: {name: first-seen time}}`. The first-seen time is kept from the previous file (read through the folder descriptor, `O_NOFOLLOW`, max 1 MiB; a bad file means start fresh). The write uses the same `.part` + `fchmod 0644` + `rename` pattern. The server reads the file and alerts admins when an update has waited a week.

### `Ansekai/deploy/scripts/sync-certs.sh` — copy Caddy's certificate to the game ports

Run by `ansekai-certs.timer` (5 minutes after boot, then every hour) and by `install.sh` (up to 36 tries). Domain is `/etc/ansekai/game-domain` if it exists else `/etc/ansekai/domain`. It finds the newest `<domain>.crt` under `/var/lib/caddy/.local/share/caddy/certificates` (Let's Encrypt or ZeroSSL). None: message, exit 1. If the cert and key equal the copies in `/etc/ansekai/tls` and `tls.env` exists: exit 0, nothing to do. Otherwise installs them as `cert.pem`/`key.pem` (640, `root:ansekai`), writes `tls.env` with `ANSEKAI_TLS_CERT` and `ANSEKAI_TLS_KEY`, and `systemctl try-restart ansekai-backend` (rooms running now end; a renewal comes about every two months).

### `Ansekai/deploy/ship.sh` — send the main's latest release to other servers

Run on the main as root. Options: `--wave N` (default 5), `--now`, `--new <server> -- <install.sh options>` (set up a new server from the release), server arguments such as `root@ip` or `admin@ip` (a user other than root uses `sudo`). Not for ordinary updates once nodes take releases themselves (rollout of 1.2.0+).

#### Constants and argument parsing
`RELEASES`, `ETC`, `UPDATE`, `SHIP=/var/lib/ansekai-release`, `CHECKER` = the `release.sh` next to this script. Parses options; unknown `-*` fails. Checks: servers not empty (else usage lines 2-15), wave is a positive number, `--new` needs exactly one server and options, options without `--new` are refused. `latest.json` must exist, its package and `.sig`, `release-keys.json`, `root.pub` and `CHECKER` must exist.

#### `ship`
`ship <server>` does one server. Uses `sudo` when the user is not root. SSH options: `BatchMode=yes`, `StrictHostKeyChecking=accept-new`, `ConnectTimeout=15`. Steps (chained with `&&`): remove/create `/tmp/ansekai-ship` on the server; `scp` the package, manifest, signature, key list and signature, `root.pub`, `release.sh` there; then a remote script (a heredoc fed to `sudo bash -s`) that: refuses if a unit `ansekai-ship` is already active; makes `$RELEASES`, `$ETC`, `$SHIP`; moves the files into `$RELEASES`; installs the key list; installs `root.pub` only if absent (after that only the root key can change trust); runs the main's own `release.sh verify` before anything from the package runs; extracts only `./src/Ansekai/deploy` of the package to `$RELEASES/.ship`; writes `$SHIP/ship.run` containing the command `release.sh install <manifest> [--now] -- <options>`; starts it with `systemd-run --unit=ansekai-ship` writing `ship.log` and `ship.exit`. Why systemd-run: the install may wait hours for rooms, a dropped SSH must not kill it. Then it watches: every 15 s reads `ship.exit` (or "running") and `status.json`; 20 failed SSH reads in a row (5 minutes) ends the watch with a message (install keeps going); every 5 minutes prints rooms left; when the exit code appears, appends the remote `ship.log` to the local log and returns success only for code 0. The log goes to a temp folder `logs`.

#### `run_wave`
Starts `ship` for each server in background, waits for each, prints done/failed (with the last 8 log lines), returns failure if any server failed in total.

#### Main flow
First server is the canary: if it fails nothing else is touched. The rest go in waves of `--wave` servers; a failing wave stops the next ones. On success prints the list and removes the logs. Note: `failed` is a global array that is never cleared, so a failed server stops everything after it.

### `Ansekai/deploy/test/run.sh` — the deploy end to end in two Debian containers

Needs docker and the internet. Builds image `ansekai-deploy-test` (Debian 13 with systemd, sshd, sudo, python3, curl, openssl, rsync, etc., user `admin` with passwordless sudo). Starts containers `main` and `node` on a docker network, privileged, with systemd. The real `release.sh`, `ship.sh`, `install.sh` run; the server binary and panel are stand-ins (`test/stub/`). Containers are kept at the end (`keep=no` removes them). Steps are numbered with `say`.

Helpers: `say` (also counts the steps, so the printed numbers start with Image, Machines and Keys and are three higher than the list below), `fail`, `on <box> <command>` (docker exec bash -c), `release <version> <rooms> [broken]` (builds a fake package in the main: stub binary, `rooms` file, optional `broken` marker, stub `server.mjs`, copy of deploy without `test`, tar, `.glibc`, then `release.sh announce`), `current` (node's `current` link), `rules` (the `ansekai-member` lines of `ufw status` on the node, step 9) and `lie <manifest> <keys>` (writes `/tmp/lie.json` on the main for the stub, then runs `ansekai-release update` on the node, step 12). The release helper copies `test/stub/ansekai` (a Python stand-in for the server binary: it answers health, feeds the systemd watchdog, counts `rooms` down when `request.json` exists and writes `status.json`; it reads `rooms`, `broken` and, for step 13, `lie-status` next to itself).

Test steps in order:
1. Keys: makes a root key, a release key, a signed list (sequence 1).
2. A new server from nothing as `admin` (sudo): `ship.sh --new ... --no-firewall --local-certs`; checks `current`, services active, no `request.json` left, one frontend secret in all files, file owners and modes (`root:caddy 640`, `root:root 600`).
3. An update waits for the rooms (the stub reports 2 rooms): takes at least 30 s, log has "no room is left".
4. `--now` does not wait.
5. A broken release is refused and the old one runs again.
6. A restart removes an old `request.json`.
7. A second run of the same release works.
8. A package that is not the signed one runs nothing (a `touch /root/pwned` in its release.sh must not run).
9. The firewall follows members: v4/v6 added, junk and wide ranges ignored (`0.0.0.0/0`, `/1` halves, `::/0`, `10.0.0.0/8`), no duplicate opening, member that left is closed, a symlinked file is not read.
10. A rollout: `take.json` triggers `ansekai-release-take`; a newer release that appears while draining is the one installed; state ends `done`, sequence 8.
11. A main on the Caddy of its repository carries the node there (needs 2.10+).
12. A lying member (via `/tmp/lie.json`): code injection in sequence and keys sequence, path traversal in package and version, a real key id with a bad signature; nothing runs, nothing is written, signature error is logged.
13. A lying `status.json` (rooms as code): drain says "can't read".
14. Old state folder tricks: bad counts, bad `previous`, symlink, a FIFO (timeout 124 would fail the test).
15. A background swapper as user `ansekai` replaces `.part*`/`.tmp*` files in the server's folders with links to `/root/canary` while drain, os-check and backup run; the canary must stay untouched.
16. Caddy admin API is on a unix socket, not port 2019.
17. The panel runs as `ansekai-web` and cannot read `ansekai.env`, `/var/lib/ansekai`, or the server's environment.

### `Ansekai/deploy/test/stub/main.py` — fake main for the rollout test

A Python `ThreadingHTTPServer` on port 8080 inside the `main` container. Requires header `X-Ansekai-Network-Key` equal to `ansekai-net:test:secret` (else 403). `GET /api/network/release` returns the newest manifest, its signature in hex, the key list, and its signature (the same shape the real server gives); if `/tmp/lie.json` exists, it returns that instead (this is how the test makes a member lie). `GET /api/network/release/package?name=...` returns the package file (uses `os.path.basename` of the name). Else 404. Logging is silenced.

### `Ansekai/deploy/test/stub/server.mjs` — fake panel

Four lines: an HTTP server on `127.0.0.1:$PORT` (default 3000) that answers "panel" to everything. Any answer counts as running for `health`.

### `Ansekai/deploy/uninstall.sh` — take Ansekai off a server

Options `--purge` and `--yes`. Needs root. Reads `domain`, `tls_port`, `tcp_port`, `udp_port` from `install.conf`. With `--purge` and no `--yes` the user must type the domain (or "delete" if unknown). Steps: disable and remove all units (`ansekai-backend/panel/docs/guard`, cert, backup, release-check, release-take path and service, os-check, firewall timers/services), remove the scripts in `/usr/local/sbin` (`ansekai-sync-certs`, `ansekai-backup`, `ansekai-firewall`) and sysctl file. Caddy: only if the Caddyfile contains "Written by install.sh" it is replaced with a comment and Caddy is stopped; otherwise left. Firewall: closes game port rules, `ansekai-member` rules, and if Cloudflare rules existed re-opens 443 to everyone; 80, 443 and SSH stay. Removes `/opt/ansekai` and the LLVM apt list/key. With `--purge`: drops database and role `ansekai`, deletes `$DATA` and `$ETC`, removes user `ansekai`. Without it, database, player files, backups and settings stay and `install.sh` can set it up again. Notes: `ansekai-web` user and `/usr/local/sbin/ansekai-release` and `ansekai-os-check` are not removed (unclear: whether that is intended). The marker "Written by install.sh" is the first line of `Caddyfile.template`, so a Caddyfile made by `install.sh` matches.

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
| `DATA` / `ETC` | `/var/lib/ansekai` / `/etc/ansekai` | Data and settings |
| `STATE` (release.sh) | `/var/lib/ansekai-release` | Root's own release state |
| `UPDATE` | `/var/lib/ansekai/update` | request/status/take files shared with the server |
| `CLANG` | 21 (fallback 19+) | Compiler, C++23 |
| `NGHTTP3` / `NGTCP2` / `CASSANDRA` | 1.18.0 / 1.25.0 / 2.17.1 | Libraries built with sha256 check |
| `NODE_LINE` | `latest-v24.x` | Node.js LTS line (panel needs 20.9+) |
| default ports | panel 3000, docs 3001, server 4000, TLS 4443, TCP 4001, UDP 4002 | 80 and 443 are refused (Caddy) |
| gossip / peer port | 4004 udp / 4006 tcp+udp | Between servers of a network, from `ansekai.env` |
| min kernel / OpenSSL / Caddy | 6.0 / 3.5 / 2.10 (when its repo is used) | Hard checks |
| members file limit | 256 lines | More: file ignored |
| allowed member ranges | IPv4 /16..32, IPv6 /48..128 | Wider ones skipped |
| drain default | 24 hours | Deadline written in `request.json` (milliseconds) |
| drain timings | poll 10 s, no status after 30 s, status stale 60 s, deadline grace 120 s, progress every 300 s | See `drain` |
| `health` | 45 tries, 2 s apart | Any HTTP status 1xx-5xx is alive |
| kept releases | 3 folders, 3 packages | `apply` cleans the rest |
| backup keep | 14 days | `backup.sh` |
| sync-certs tries in install | 36 x 5 s | 3 minutes |
| Caddy reload/restart timeout | 120 s | `install.sh` |
| `ship.sh` `--wave` | 5 | Servers in parallel after the canary |
| ship watch | poll 15 s, 20 lost reads, note every 300 s | |
| watch worker | 3 tries, 20 s apart, 10 s timeout, remind every 30 min | cron every minute |
| `put`/`backup`/`os-check` files | 0600 while writing | Then renamed |
| `IMAGE` | `docker.io/library/debian:13` | Build container |
| frontend secret | 32 random bytes hex | `ANSEKAI_FRONTEND_SECRET` |
| DB password | 24 random bytes hex | In `DATABASE_URL` |

## Things that bite

- **The server's folders are not trusted.** `/var/lib/ansekai/*` belongs to user `ansekai`, which could swap a name for a symlink or FIFO while root works. That is why root code uses `put`, the Python `O_NOFOLLOW` pattern, `count`/`seen` for numbers, `old_value` with a timeout. Never write to those folders with plain `>` or read a value from them into `(( ))`.
- **Never pass a secret as an argument** (ps shows it). The scripts use environment variables, stdin, or bash substitution. Keep that.
- **Sequences only go up.** A rollback is a new manifest with a higher sequence (`announce`), not an older one. A server refuses older lists and releases.
- **`--now` skips the wait for rooms.** Rooms still run their stop. Without it an install can wait up to 24 hours.
- **Order in `install.sh`:** ports before builds; `ansekai.env` before `panel.env` (the frontend secret); `apply --no-restart` before services; `check_ports` again before Caddy; health check last. `set -e` stops at the first failing command.
- **The options are remembered, a few are not:** `--take-ports`, `--now`, `--update-caddy`, `--release`, `--package` and `--build-only` are never saved.
- **Source mode refuses on a release server** (`/opt/ansekai/src` is a symlink). Update such a server with `ship.sh` or `install.sh --package`.
- **`take` runs a copy of release.sh** because the install replaces the installed script mid-run.
- **`ship.sh`'s `failed` array is global**, so after one failure no later wave runs. Rerun `ship.sh` for the rest: a server already on that release works again.
- **`ship.sh` verifies with the main's `release.sh`** before it runs anything from the package. Do not change it to use the package's own copy: a bad package would run as root.
- **Docs in releases** only if `docs=` is in `install.conf` of the main when building.
- **`hold-release`** file in `/etc/ansekai` freezes a server's release; `apply` and `update` return without doing anything.
- **Cloudflare mode** closes 443 to everyone except Cloudflare ranges; if the list cannot be read and no old copy exists, install fails.
- **Firewall script ignores a symlinked members file** (tested). Do not "fix" it to follow links.
- **`health` counts a 503 as alive.** That is on purpose so a database outage does not roll back a good release.
- **Test needs time:** install.sh waits up to 3 minutes for a certificate on every run, so the tests assert on log lines, not time.
- **The watch worker writes KV only on change.** Writing every minute would pass the free quota.
- (unclear: `uninstall.sh` does not remove the `ansekai-web` user, `ansekai-ship` unit leftovers, `/var/lib/ansekai-release`, or `ansekai-release`/`ansekai-os-check` in `/usr/local/sbin`.)

## How to change it

1. **Add a new option to install.sh** (for example `--foo-port`): add the variable with its default near `panel_port`; add it to the `case` loop; validate it in the port loop if it is a port; write it into the `cat >"$CONF"` block so it is remembered; use it where needed (`set_env`, templates, `ufw`, `check_own_ports`). If it goes into a template, add the `@FOO@` placeholder in the template and a `sed -e` for it.
2. **Add a new systemd unit or timer:** put the file in `Ansekai/deploy/systemd/`; `install.sh` copies the whole folder. Add its name to the `systemctl enable` line (or `enable --now`), and to the unit list of `uninstall.sh`. If it runs a script, add an `install -m 755 ... /usr/local/sbin/ansekai-<name>` line next to the other scripts in the "Services" section and remove it in `uninstall.sh`.
3. **Add a new field to the release manifest:** add it to the Python in `sign_manifest`; read it with `field` where it matters (`verify` for a check; `install.sh` for an action, as `caddy` is read). If it is a number, read it with `count`. Add a step in `test/run.sh`. Remember: old servers ignore unknown fields.
4. **Add a script that root runs on the server's folders:** copy the `.part` + `O_NOFOLLOW` + `rename` pattern from `backup.sh` or `os-check.sh`, or call `put`. Add a case to the swapper test in `test/run.sh` (add the folder to `folders`).
5. **Watch another channel (for example Slack):** in `watch/worker.js`, add an `if (env.SLACK_WEBHOOK)` branch in `send` that pushes a `post(...)`, add a test in `worker.test.mjs` with `pretend` recording it, and document the variable in `watch/README.md` and `wrangler.toml`.
