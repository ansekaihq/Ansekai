# Ansekai

A backend for games, with a web panel to run it. A game signs its players in, keeps their data, plays rooms with server code in Luau and Jolt or Box2D physics, matches players, keeps files, a cache and a realtime database, and gets texts and remote config, through one SDK on HTTP, WebSocket, WebTransport, TCP or UDP. One server runs it, or a network of servers in many regions where each game lives on a server of its own region.

The server is C++ on [Tsunagi](https://github.com/ansekaihq/Tsunagi) and keeps its files in [Kura](https://github.com/ansekaihq/Kura). The panel and the site are Next.js. It runs at [ansekai.dev](https://ansekai.dev), and anyone may run it on their own servers.

| Folder | Holds |
| --- | --- |
| `backend` | The server, its migrations and the end to end tests |
| `frontend` | The panel, the site and the setup |
| `deploy` | The scripts that set up and update servers, and their test |
| `SDKs/cli` | The CLI that pushes Luau from a repository |
| `docs` | Plans of the cluster, physics and rooms |

The SDKs have repositories of their own: [Ansekai-Native](https://github.com/ansekaihq/Ansekai-Native), [Ansekai-Web](https://github.com/ansekaihq/Ansekai-Web), [Ansekai-Godot](https://github.com/ansekaihq/Ansekai-Godot) and [Ansekai-Unity](https://github.com/ansekaihq/Ansekai-Unity). The end to end tests play them from `SDKs/native`, `SDKs/web` and `SDKs/godot` when they are cloned there.

Tsunagi and Kura must be next to this repository, or `TSUNAGI_DIR` and `KURA_DIR` must point to them. Kura keeps the files of the Storage module, in `backend/storage` unless `ANSEKAI_STORAGE_PATH` names another folder, and the disk part of the Cache in `backend/cache` unless `ANSEKAI_CACHE_PATH` does.

Loops and plugins have Jolt Physics as `ansekai.physics` and Box2D as `ansekai.physics2d`, CMake fetches both with Luau. See [docs/physics.md](docs/physics.md).

## Setup

PostgreSQL must be running. The backend applies `backend/migrations` when it starts.

```bash
createdb -h localhost -U postgres ansekai
cp backend/.env.example backend/.env
```

ScyllaDB can keep usage and logs for a network of servers. Without it the servers share what accounts use over the main, and the tests run with `E2E_NO_SCYLLA=1`. On a machine of a developer:

```bash
docker run -d --name ansekai-scylla-dev -p 127.0.0.1:9142:9042 scylladb/scylla:2025.1 --smp 1 --memory 1G --overprovisioned 1 --developer-mode 1
```

Then set `ANSEKAI_SCYLLA_HOSTS=127.0.0.1` and `ANSEKAI_SCYLLA_PORT=9142` in `backend/.env`. The backend makes its keyspace and applies `backend/cql` when it starts. It needs the C/C++ driver of DataStax, `cassandra-cpp-driver` on Arch.

### Google login

Google login stays off while `GOOGLE_CLIENT_ID` is empty. Create an OAuth client of type "Web application" in the Google Cloud console, add `http://localhost:3000/api/auth/google/callback` as an authorized redirect URI, then fill `GOOGLE_CLIENT_ID` and `GOOGLE_CLIENT_SECRET` in `backend/.env`.

## Run

```bash
# Backend, listens on 127.0.0.1:4000
cmake -S backend -B backend/build -G Ninja -DCMAKE_CXX_COMPILER=clang++
cmake --build backend/build
./backend/build/ansekai

# Frontend, opens on http://localhost:3000
cd frontend
npm install
ANSEKAI_FRONTEND_SECRET=... npm run dev
```

`ANSEKAI_FRONTEND_SECRET` is the same long random text in `backend/.env` and for the frontend (its environment or `frontend/.env.local`), like `openssl rand -hex 32`. The frontend sends it with the address of each visitor, and the backend believes the address only with it. Without it nobody counts as this machine, so the setup doesn't open.

The browser only talks to Next.js, `/api/*` is forwarded to the backend. `ANSEKAI_BACKEND_URL` changes the address of the backend.

## First start

Until the setup is done the site and the API only answer this machine, everyone else gets a 404. Open `http://localhost:3000` on the server itself and the setup asks for the language and what this server is:

- **Main** starts a new network. The setup asks for the admin account and who may open the site, at the end it shows the address of the admin side. Keep it: anyone who isn't the signed in admin gets a 404 there too. Its Network page makes the codes new servers join with.
- **Game node** joins a network with such a code and a name of its own (`n1.example.com`). A code works once and for an hour. A node runs games only, every page of it answers 404.

Both ask for the **region** of the server. Creating a game in the panel offers every region, the game opens on a server of that region and stays there for good. The panel stays on the main and reaches the game through its server, the SDK finds that server by itself.

Members ping each other over UDP (`ANSEKAI_GOSSIP_PORT`, 4004 by default, open it between the machines) and the Network page shows which ones are healthy. A node can also join at start without the setup page, see `ANSEKAI_NETWORK_KEY` in `backend/.env.example`. [docs/cluster.md](docs/cluster.md) is the plan of the whole network.

The frontend starts through `server.mjs` (`npm run dev` and `npm start` already do), it tells the backend the real address of every visitor along with `ANSEKAI_FRONTEND_SECRET`. Running `next dev` or `next start` directly skips it: the backend then sees every visitor as a stranger, so the setup and a site that isn't public stay closed. A request of this machine is only one with the secret, an address alone never is, so a proxy that passes the headers of its visitors on can't make the internet look local. Behind nginx or another proxy on the same machine set `ANSEKAI_TRUST_PROXY=true`, then the address that the proxy appends to `X-Forwarded-For` counts. A proxy that sends `/api` straight to the backend must set `X-Ansekai-Client` to the address of the visitor and `X-Ansekai-Frontend` to the secret, like `deploy/Caddyfile.template` does.

## On a server

[deploy/README.md](deploy/README.md) sets up one server with Caddy, PostgreSQL and systemd from a single command.

## Test

```bash
ctest --test-dir backend/build --output-on-failure
```

The `e2e` test creates and drops the `ansekai_test` database, it needs a local PostgreSQL that trusts the `postgres` user.

## Documentation

- [Guide](guide/README.md), Turkish [guide/README.tr.md](guide/README.tr.md): every module, file and function in plain words, next to the `ARCHITECTURE.md` files
- [CONTRIBUTING.md](CONTRIBUTING.md), Turkish [CONTRIBUTING.tr.md](CONTRIBUTING.tr.md): how to change the code and send it
- [THREAT_MODEL.md](THREAT_MODEL.md), Turkish [THREAT_MODEL.tr.md](THREAT_MODEL.tr.md): what is trusted, what is attacked and what stops it
- [SECURITY.md](SECURITY.md): how to report a security problem

## License

| Part | License |
| --- | --- |
| The server, the panel and the site | [AGPL-3.0](LICENSE) |
| The SDKs and the CLI in `SDKs/` | [MIT](SDKs/LICENSE), games that ship them keep their own code closed |
| The text of the documentation, in `docs/` and the docs migrations of `backend/migrations/` | [CC BY 4.0](docs/LICENSE) |
| Tsunagi and Kura, next to this repository | Apache-2.0 |

Anyone may run, change and host Ansekai. Whoever offers a changed Ansekai to others over a network shares the source of those changes with them, section 13 of the AGPL. Contributions come under the [CLA](CLA.md), see [CONTRIBUTING.md](CONTRIBUTING.md).
