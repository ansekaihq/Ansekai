# Anteiku

Game backend with a web panel.

- `backend`: C++ server on [Kagune](https://github.com/wyrexdev/Kagune)
- `frontend`: Next.js panel

Kagune and Kakuhou must be next to this repository, or `KAGUNE_DIR` and `KAKUHOU_DIR` must point to them. Kakuhou keeps the files of the Storage module, in `backend/storage` unless `ANTEIKU_STORAGE_PATH` names another folder, and the disk part of the Cache in `backend/cache` unless `ANTEIKU_CACHE_PATH` does.

Loops and plugins have Jolt Physics as `anteiku.physics` and Box2D as `anteiku.physics2d`, CMake fetches both with Luau. See [docs/physics.md](docs/physics.md).

## Setup

PostgreSQL must be running. The backend applies `backend/migrations` when it starts.

```bash
createdb -h localhost -U postgres anteiku
cp backend/.env.example backend/.env
```

ScyllaDB keeps usage and logs for a network of servers. One server can go without it, the tests need it. On a machine of a developer:

```bash
docker run -d --name anteiku-scylla-dev -p 127.0.0.1:9142:9042 scylladb/scylla:2025.1 --smp 1 --memory 1G --overprovisioned 1 --developer-mode 1
```

Then set `ANTEIKU_SCYLLA_HOSTS=127.0.0.1` and `ANTEIKU_SCYLLA_PORT=9142` in `backend/.env`. The backend makes its keyspace and applies `backend/cql` when it starts. It needs the C/C++ driver of DataStax, `cassandra-cpp-driver` on Arch.

### Google login

Google login stays off while `GOOGLE_CLIENT_ID` is empty. Create an OAuth client of type "Web application" in the Google Cloud console, add `http://localhost:3000/api/auth/google/callback` as an authorized redirect URI, then fill `GOOGLE_CLIENT_ID` and `GOOGLE_CLIENT_SECRET` in `backend/.env`.

## Run

```bash
# Backend, listens on 127.0.0.1:4000
cmake -S backend -B backend/build -G Ninja -DCMAKE_CXX_COMPILER=clang++
cmake --build backend/build
./backend/build/anteiku

# Frontend, opens on http://localhost:3000
cd frontend
npm install
npm run dev
```

The browser only talks to Next.js, `/api/*` is forwarded to the backend. `ANTEIKU_BACKEND_URL` changes the address of the backend.

## First start

Until the setup is done the site and the API only answer this machine, everyone else gets a 404. Open `http://localhost:3000` on the server itself and the setup asks for the language and what this server is:

- **Main** starts a new network. The setup asks for the admin account and who may open the site, at the end it shows the address of the admin side. Keep it: anyone who isn't the signed in admin gets a 404 there too. The key of the network is on its Network page.
- **Game node** joins a network with that key, the address of any member and a name of its own (`n1.example.com`). A node runs games only, every page of it answers 404.

Both ask for the **region** of the server. Creating a game in the panel offers every region, the game opens on a server of that region and stays there for good. The panel stays on the main and reaches the game through its server, the SDK finds that server by itself.

Members ping each other over UDP (`ANTEIKU_GOSSIP_PORT`, 4004 by default, open it between the machines) and the Network page shows which ones are healthy. A node can also join at start without the setup page, see `ANTEIKU_NETWORK_KEY` in `backend/.env.example`. [docs/cluster.md](docs/cluster.md) is the plan of the whole network.

The frontend starts through `server.mjs` (`npm run dev` and `npm start` already do), it tells the backend the real address of every visitor. Running `next dev` or `next start` directly skips it and every visitor looks local. Behind nginx or another proxy on the same machine set `ANTEIKU_TRUST_PROXY=true`, then the address that the proxy appends to `X-Forwarded-For` counts.

## Test

```bash
ctest --test-dir backend/build --output-on-failure
```

The `e2e` test creates and drops the `anteiku_test` database, it needs a local PostgreSQL that trusts the `postgres` user.
