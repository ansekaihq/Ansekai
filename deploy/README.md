# Running Ansekai on a server

One server runs everything: the server, the site with the panel, Ansekai Docs if you want it, PostgreSQL, and Caddy in front with a certificate from Let's Encrypt.

## What it needs

- **Debian 13** or **Ubuntu 26.04**, x86-64 or arm64, Linux 6.0 or newer. Older ones have no OpenSSL 3.5, which QUIC needs.
- 4 cores and 8 GB of memory for the build, 2 GB of it stays in use after.
- SSH as root.
- A domain whose A record (and AAAA if the server has IPv6) points to the server, before the first run. Another one for the docs if you want them, like `docs.example.com`.
- A mail server. Signing in and signing up take a code by mail, without one only the log of the server shows the codes.

## First run

From the folder that has Ansekai, Tsunagi, Kura and Docs side by side:

```sh
Ansekai/deploy/push.sh root@203.0.113.10 --domain play.example.com --email you@example.com --docs docs.example.com --region Europe
```

`push.sh` copies the code over SSH, without builds, secrets and files of players, and runs `install.sh` on the server. The first run takes a while, it builds three libraries, the server and the panel. Leave out `--docs` for no docs, add `--no-firewall` to keep the firewall as it is.

Caddy needs ports 80 and 443. When nginx, Apache or another program holds them, `install.sh` stops before it builds anything and says what holds them and how to free them. `--take-ports` stops nginx, Apache or lighttpd there for you, only do that when they serve nothing else.

Then put the mail server in `/etc/ansekai/ansekai.env` on the server and restart:

```sh
systemctl restart ansekai-backend
```

## The setup

Until the setup is done the site only answers the server itself. Open a tunnel from your computer:

```sh
ssh -L 3000:127.0.0.1:3000 root@203.0.113.10
```

Open `http://localhost:3000`, pick **Main**, and keep the address of the admin side it shows at the end. For a closed demo turn on **Pre-registration** in **Site** afterwards, then every new account waits for you.

## Ports

| Option | Default | |
| --- | --- | --- |
| `--panel-port` | 3000 | The site and the panel, only Caddy reaches it |
| `--docs-port` | 3001 | Ansekai Docs, only Caddy reaches it |
| `--server-port` | 4000 | The server, Caddy sends `/api` to it |
| `--tls-port` | 4443 | Game clients: HTTPS on TCP and WebTransport on UDP, open to everyone |
| `--tcp-port` | 4001 | Game clients on TCP |
| `--udp-port` | 4002 | Game clients on UDP |

A port another program holds stops the run before it builds anything, with the option that moves it. The firewall follows the game ports and closes the old ones when they move.

## Updates

`install.sh` remembers its options in `/etc/ansekai/install.conf`, a run without options takes them. From your computer the same `push.sh` command again, on the server `install.sh` alone. It copies what changed, builds again and restarts. An option given again replaces the remembered one, `--no-docs` takes the docs away. `/etc/ansekai/ansekai.env` keeps what you wrote in it, only the address of the site and the ports follow the options.

## Taking it off

```sh
/opt/ansekai/src/Ansekai/deploy/uninstall.sh
```

It stops and removes the services, stops Caddy when its file is the one `install.sh` wrote, closes the game ports of the firewall and deletes `/opt/ansekai`. The database, `/var/lib/ansekai` and `/etc/ansekai` stay, `install.sh` sets everything up again on them. `--purge` deletes those too, after you type the domain. Packages of the distribution stay, and so do 80 and 443 in the firewall for another web server.

## What is where

| | |
| --- | --- |
| `/opt/ansekai/src` | The code, built in place |
| `/opt/ansekai/deps` | ngtcp2, nghttp3 and the ScyllaDB driver, built from source |
| `/opt/ansekai/node` | Node.js for the panel and the docs |
| `/etc/ansekai/ansekai.env` | Settings of the server, written once |
| `/etc/ansekai/panel.env`, `docs.env` | Addresses of the panel and the docs, written on every run |
| `/var/lib/ansekai/storage` | Files of the Storage module |
| `/var/lib/ansekai/backups` | The database every night at 4, the last 14 |

## Services

| Service | |
| --- | --- |
| `ansekai-backend` | The server on `127.0.0.1:4000`, game clients on 4443 (HTTPS and WebTransport), 4001/tcp and 4002/udp |
| `ansekai-panel` | The site and the panel on `127.0.0.1:3000` |
| `ansekai-docs` | Ansekai Docs on `127.0.0.1:3001` |
| `caddy` | 80 and 443. `/api` goes to the server, the rest to the panel |
| `ansekai-certs.timer` | Gives the certificate of Caddy to the game ports, every hour. The server restarts only when it changed |
| `ansekai-backup.timer` | The nightly copy of the database |

Logs: `journalctl -u ansekai-backend -f`.

The backups stay on the same machine. Copy `/var/lib/ansekai/backups` and `/var/lib/ansekai/storage` to another one, a disk that dies takes both with it.

## Ports

The firewall lets in SSH, 80/tcp, 443/tcp and udp, 4443/tcp and udp, 4001/tcp and 4002/udp. A firewall of the provider in front of the server needs the same.
