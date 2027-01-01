# deploy — module index

## What this module is

`Ansekai/deploy` is the folder that puts Ansekai on a real Linux server and keeps it up to date. Ansekai is the game backend: a C++ server, plus a Next.js site that holds the admin panel. Tsunagi is the io_uring network engine the server is built on. Kura is the object store. Docs is the docs site. The four live side by side as folders (`Ansekai`, `Tsunagi`, `Kura`, `Docs`).

The module is mostly bash scripts, plus systemd units, templates for Caddy, the environment file and the firewall, and one small Cloudflare Worker. It has no C++ in it. It does six jobs:

1. **Install** one server from source (`push.sh` + `install.sh`) or from a signed package (`install.sh --package`).
2. **Release**: the main builds once in a Debian 13 container, packs the result and signs it (`release.sh`, `release-keys.sh`).
3. **Roll out**: send the package to other servers (`ship.sh`), or let a node fetch it itself (`release.sh update` and `take`).
4. **Timers on every server**: nightly database backup with a locked copy for other servers, taking the copies of others, firewall for the other members, security-update counter, certificate copy.
5. **Test and watch**: `test/run.sh` runs the whole thing in two Debian containers; `watch/worker.js` pings every server from outside.
6. **Addresses for games**: `ses.sh` makes in an AWS account what the main needs to send the mails of games over Amazon SES.

Words you need:
- **main**: the first server of a network. It owns the admin side, builds and signs releases.
- **node**: any other server of the same network. It only installs packages, never builds.
- **room**: a running game session on a server. "Drain" means: take no new rooms and wait until the old ones end.
- **manifest**: a small signed JSON that names a release package, its sha256, version, sequence and signer.
- **sequence**: a number that only goes up. A server refuses anything lower than what it saw.
- **root key / release key**: Ed25519 keys. The root key lives on the owner's computer and signs the list of release keys. The release key lives on the main and signs every manifest.
- **Caddy**: the web server in front. It gets Let's Encrypt certificates and proxies to the panel and the server.

## Where it sits in the system

```
owner's computer                main                          nodes
push.sh, release-keys.sh   ->   install.sh, release.sh   ->   release.sh, install.sh
                                ship.sh  --- ssh/scp --->
                                /api/network/release  <--- node asks (main first, then members)
Cloudflare Worker  ---- GET /api/health ---> every server
AWS CloudShell: ses.sh  --- six lines, by hand ---> ansekai.env of the main
```

- **Who calls it**: a human (SSH, or the owner's computer), systemd timers and paths, and the Ansekai server itself (it writes `take.json` and `status.json`, and a node's server answers `/api/network/release` to other nodes).
- **What it calls**: apt, PostgreSQL (`psql`, `pg_dump`), Caddy, ufw and nftables, podman, systemd, ssh/scp/rsync, and the HTTP routes `/api/health` and `/api/network/release` of the server. `ses.sh` calls only the `aws` command of Amazon.
- **What it shares with the server**: the folder `/var/lib/ansekai/update` (`request.json`, `status.json`, `take.json`, `take-state.json`), `ansekai.env`, `install.conf`, and the files `os-updates.json` and `members`.

## Files

| File | What it holds | Where to read |
| --- | --- | --- |
| `install.sh` | Sets up or updates one server in four modes (source, release, package, build) | [part-1](part-1.md#ansekaideployinstallsh--sets-up-or-updates-one-server) |
| `push.sh` | Copies code from your computer, runs `install.sh` over SSH | [part-1](part-1.md#ansekaideploypushsh--copy-code-from-your-computer-to-a-server-and-run-installsh) |
| `release-keys.sh` | Root key tool: `init`, `sign`, `show` | [part-1](part-1.md#ansekaideployrelease-keyssh--the-root-key-tool-runs-on-the-owners-computer-never-on-a-server) |
| `paper.sh` | Signs which machine is the main after a restore: `make` | [backend-office](../backend-office/part-1.md#deploypapersh) |
| `release.sh` | Build, sign, verify, apply, drain, rollback, find and take releases | [part-1](part-1.md#ansekaideployreleasesh--build-sign-verify-install-roll-back-and-roll-out-releases) |
| `scripts/backup.sh` | Nightly PostgreSQL dump, 14 days kept | [part-1](part-1.md#ansekaideployscriptsbackupsh--nightly-postgresql-dump-keeps-14-days) |
| `scripts/copies.py` | `ansekai-copies`: takes the locked copies of other servers and keeps them | [part-1](part-1.md#ansekaideployscriptscopiespy--keeps-the-locked-copies-of-other-servers) |
| `scripts/restore-here.sh` | The half of the way back that runs on a new machine, and on the old one of a server that moves | [part-1](part-1.md#ansekaideployscriptsrestore-heresh--the-half-of-the-way-back-that-runs-on-a-server) |
| `restore.sh`, `age.sha256` | The backup keys, who keeps whose copies, opening one (`keys`, `list`, `try`), bringing a server back (`main`, `node`) and moving one (`move`); the sums of age | [part-1](part-1.md#ansekaideployrestoresh--the-locked-copies-from-the-owners-computer) |
| `scripts/migrate.sh` | Runs the migrations of a release before anything switches to it | [part-1](part-1.md#ansekaideployscriptsmigratesh--the-migrations-of-a-release-before-anything-switches-to-it) |
| `scripts/firewall.sh` | Opens gossip and peer ports to members | [part-1](part-1.md#ansekaideployscriptsfirewallsh--open-gossip-and-member-call-ports-to-the-other-servers) |
| `scripts/os-check.sh` | Counts waiting security updates | [part-1](part-1.md#ansekaideployscriptsos-checksh--counts-waiting-security-updates) |
| `scripts/sync-certs.sh` | Copies Caddy's certificate to the game ports | [part-1](part-1.md#ansekaideployscriptssync-certssh--copy-caddys-certificate-to-the-game-ports) |
| `ses.sh` | Makes the domain, the queue and the key for the addresses of games in Amazon SES | [part-1](part-1.md#ansekaideploysessh--what-the-addresses-for-games-need-in-amazon-ses) |
| `ship.sh` | Sends the main's latest release to other servers (canary, then waves) | [part-1](part-1.md#ansekaideployshipsh--send-the-mains-latest-release-to-other-servers) |
| `uninstall.sh` | Takes Ansekai off a server (`--purge` removes data too) | [part-1](part-1.md#ansekaideployuninstallsh--take-ansekai-off-a-server) |
| `test/way-back.sh` | Bringing servers back and moving them, the last part of `test/run.sh` | [part-1](part-1.md#ansekaideploytestway-backsh--bringing-servers-back-and-moving-them) |
| `test/run.sh` | End-to-end test in two Debian containers (53 steps) | [part-1](part-1.md#ansekaideploytestrunsh--the-deploy-end-to-end-in-two-debian-containers) |
| `test/stub/main.py` | Fake main that serves `/api/network/release` | [part-1](part-1.md#ansekaideployteststubmainpy--fake-main-for-the-rollout-test) |
| `test/stub/server.mjs` | Fake panel (answers "panel") | [part-1](part-1.md#ansekaideployteststubservermjs--fake-panel) |
| `test/stub/docs.mjs` | Fake docs (ask the server for their pages) | [part-1](part-1.md#ansekaideployteststubdocsmjs--fake-docs) |
| `test/stub/answers.py` | Types what a program asks for, like a password | [part-1](part-1.md#ansekaideployteststubanswerspy--somebody-at-the-keyboard) |
| `watch/worker.js` | Cloudflare Worker that watches servers from outside | [part-1](part-1.md#ansekaideploywatchworkerjs--cloudflare-worker-that-watches-every-server-from-outside) |
| `watch/worker.test.mjs` | Tests of the Worker (`node --test`) | [part-1](part-1.md#ansekaideploywatchworkertestmjs--tests-of-the-watcher-node---test) |
| Constants, ports, limits | One table of every number | [part-1](part-1.md#settings-constants-and-limits) |
| Traps | Rules that must not be broken | [part-1](part-1.md#things-that-bite) |
| Recipes | Add an option, a unit, a manifest field... | [part-1](part-1.md#how-to-change-it) |

Not in `part-1.md` as separate entries, only mentioned where a script reads them: `Caddyfile.template`, `Caddyfile.docs.template`, `ansekai.env.template`, `errors/502.html`, `guard/guard.nft.template`, `guard/sysctl.conf`, and the units in `systemd/`. The architecture file describes the units: [ARCHITECTURE.md](../../../deploy/ARCHITECTURE.md).

## Key concepts

- **Modes of `install.sh`**: `source` builds on the server, `release` (main builds a package then installs it), `package` (install a signed release), `build` (inside the container, only compile).
- **Remembered options**: `install.sh` saves options in `/etc/ansekai/install.conf`. A run with no options is an update.
- **Trust chain**: `root.pub` verifies the key list, a key in the list verifies the manifest, the manifest's sha256 verifies the package.
- **Sequences only go up**: a rollback is a new manifest with a higher sequence (`release.sh announce`).
- **Drain**: before an install the server takes no new rooms and waits (default up to 24 hours, `--now` skips it).
- **Root does not trust what the server writes**: `/var/lib/ansekai/*` belongs to the `ansekai` user and so does the database, so root code opens files with `O_NOFOLLOW` and `O_NONBLOCK`, writes `.part` files and renames, and checks a value of the database before a program gets it.
- **Setup code**: a new server makes `ANSEKAI_SETUP_TOKEN`, `install.sh` shows it at the end and the setup page asks for it.
- **On trial**: a release that is in place counts only once the server and the panel answered on it for ten seconds (`confirm`). Until then the file `trying` is there, and whatever stops the install, the release before comes back or the next start finishes the check.
- **Approved**: a node that starts takes only a release whose canary ran it long enough; the main gives a release out once it answered there itself.
- **Health**: any HTTP answer counts as alive, only "no connection" is down.
- **Addresses for games**: the mails go over an Amazon account of the owner, with a key that can only send from one domain and read one queue. Only the main has it. Nothing goes out before a check on the page Mail of the admin side went well.
- **Locked copies**: every night a server locks its database and settings for a key only the owner has, signs that, and two other servers fetch it. They can keep it, not open it. Old ones leave by their age and by nothing else, and an address outside rings when no new one comes.

## Reading order for a newcomer

1. "What this part is" and "How it works from start to finish" in [part-1](part-1.md#what-this-part-is).
2. The module's own [README](../../../deploy/README.md) (how a human uses it).
3. `push.sh`, then `install.sh`.
4. `release-keys.sh`, then `release.sh` (start with `verify`, `apply`, `drain`, `build`).
5. `ship.sh` and the three small timers.
6. [Things that bite](part-1.md#things-that-bite).
7. [ARCHITECTURE.md](../../../deploy/ARCHITECTURE.md) for flows, state, failure and security.
8. `test/run.sh` last: it shows what is promised.
9. `ses.sh` stands alone. Read it when you set up addresses for games.
