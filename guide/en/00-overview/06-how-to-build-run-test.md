# 6. How to build, run and test

Every command here was copied from a README, a `CMakeLists.txt`, a `package.json` or a CI script of the project. Nothing is invented. When a step needs something not in those files, the text says so.

**What "build" means.** C++ code is text. A **compiler** (here `clang++`) turns it into a program the computer can run. **CMake** is a tool that reads `CMakeLists.txt` (the recipe) and writes the instructions; **Ninja** then runs them fast. So you always do two steps: configure (`cmake -S source -B build`), then build (`cmake --build build`).

## Before you start: what to install

| For | You need | Source |
| --- | --- | --- |
| Everything C++ | Linux, CMake 3.25 or newer (Tsunagi, Kura), a C++23 compiler, Ninja | `Tsunagi/CMakeLists.txt`, `Tsunagi/README.md` |
| Tsunagi | `liburing`. Linux 6.12 or newer was tested | `Tsunagi/README.md` |
| The server | OpenSSL 3.2 or newer (the code asks for it; the deploy README says QUIC needs 3.5), libpq, libcurl, zlib, libngtcp2 + libngtcp2_crypto_ossl + libnghttp3, and the DataStax `cassandra` driver | `backend/CMakeLists.txt`, `deploy/README.md` |
| The server (downloaded by CMake itself) | nlohmann_json 3.12.0, Luau 0.746, Jolt v5.3.0, Box2D v3.1.1, each verified by SHA256 | `backend/ARCHITECTURE.md` |
| The database | PostgreSQL running locally. For tests, one that trusts the `postgres` user | README |
| Usage and logs of a network | ScyllaDB (a server and a network can go without it, some tests need it, `E2E_NO_SCYLLA=1` leaves them out) | README |
| The panel, Docs, the web SDK, the CLI | Node.js. Web SDK needs 22 or newer, CLI needs 20 or newer | `SDKs/web/package.json`, `SDKs/cli/package.json` |

Folder layout: **Tsunagi and Kura must be next to Ansekai** (folders side by side), or set `TSUNAGI_DIR` and `KURA_DIR`.

## 1. Tsunagi (the engine)

From `Tsunagi/README.md`:

```sh
cd Tsunagi
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

- Examples (`hello_http`, `multithread_http`, `udp_echo`, `udp_sockperf`) and tests are built only when Tsunagi is the top project.
- Each test is one program and they run one at a time, because the rings take from the same `ulimit -l` (limit of locked memory).
- `-DTSUNAGI_SANITIZE=ON` builds with the address and undefined behavior sanitizers.

## 2. Kura (the object store)

From `Kura/README.md`:

```sh
cd Kura
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

`-DKURA_SANITIZE=ON` for the sanitizers. `benchmarks/store_bench` measures a real disk and nothing runs it by itself: `./build/store_bench <an empty folder on the disk to measure> [threads]`.

## 3. The Ansekai server

### Set up the database and settings

From the README of Ansekai:

```sh
createdb -h localhost -U postgres ansekai
cp backend/.env.example backend/.env
```

The backend applies `backend/migrations` itself when it starts.

For ScyllaDB (needed by some tests, optional for a server and a network) on a developer machine:

```sh
docker run -d --name ansekai-scylla-dev -p 127.0.0.1:9142:9042 scylladb/scylla:2025.1 --smp 1 --memory 1G --overprovisioned 1 --developer-mode 1
```

Then set `ANSEKAI_SCYLLA_HOSTS=127.0.0.1` and `ANSEKAI_SCYLLA_PORT=9142` in `backend/.env`.

### Build and run

```sh
cmake -S backend -B backend/build -G Ninja -DCMAKE_CXX_COMPILER=clang++
cmake --build backend/build
./backend/build/ansekai          # listens on 127.0.0.1:4000
```

The first configure downloads Luau, Jolt and Box2D, so it takes a while. The code of `backend/.env.example` explains every setting in comments (the database address, ports, `ANSEKAI_FRONTEND_SECRET`, mail, Google login, payments).

### Run the panel

```sh
cd frontend
npm install
ANSEKAI_FRONTEND_SECRET=... npm run dev     # opens on http://localhost:3000
```

`ANSEKAI_FRONTEND_SECRET` must be the **same long random text** in `backend/.env` and for the frontend (like `openssl rand -hex 32`). Without it nobody counts as "this machine", so the setup will not open. Do not run `next dev` directly: `npm run dev` goes through `server.mjs`, which adds the visitor's address and the secret.

Two more settings of `backend/.env` matter on your own machine. `ANSEKAI_ADMIN_SECOND_STEP` is true by default: an admin must set up an authenticator app (TOTP) before the admin side opens, and then opens it with the password, a code of the app and a code by mail. Without a mail server that code stands in the log of the server. For a throwaway local server put `ANSEKAI_ADMIN_SECOND_STEP=false` in `backend/.env` (the e2e tests do the same). `ANSEKAI_SECRET_KEY_FILE` is the file with the key that locks the secrets in the database (`site_settings`, the node secrets the main keeps, the admin authenticator secrets); the default is `/etc/ansekai/secret.key`, which `deploy/install.sh` makes on a server. On your machine the server makes the file at the first start if the folder lets it. If it cannot, it logs `no secret key in ...` and keeps the secrets as plain text, so point the variable to a file of yours outside the repo. Back the key file up apart from the database backups (a backup that leaks with its key gives both); a database copied to another server needs the same key.

### First start

Open `http://localhost:3000` on the machine itself. The setup asks for the language and what this server is, **Main** (starts a new network, asks for the admin account) or **Game node** (joins a network with its key). Keep the admin address the setup shows you: for anyone who is not the signed-in admin it answers 404.

### Run the tests of the server

```sh
ctest --test-dir backend/build --output-on-failure
```

That runs twenty-three unit programs (`http_test`, `auth_test`, `critical_test`, `limits_test`, `tokens_test`, `realtime_test`, `rooms_test`, `billing_test`, `office_test`, `prices_test`, `plans_test`, `plan_store_test` and `office_log_test`, which do nothing without a database, `thread_pool_test`, `link_test`, `shares_test`, `cache_test`, `members_test`, `code_test`, `game_mail_test`, `mail_pictures_test`, `docs_search_test`, and `crashes_test` without a sanitizer) and `e2e` (`backend/tests/CMakeLists.txt`).

The **e2e** test creates and drops a database named `ansekai_test`, starts the real `ansekai`, a fake Google, a fake mail server and other services that are only pretended, and plays real clients. You can run only part of it (`backend/tests/e2e/__main__.py`):

```sh
python3 backend/tests/e2e backend/build/ansekai            # everything
python3 backend/tests/e2e backend/build/ansekai rooms      # one suite by name
python3 backend/tests/e2e backend/build/ansekai group:rooms       # one of the groups that work on their own, backend/tests/e2e/groups.py names them
E2E_ONLY=test_x python3 backend/tests/e2e backend/build/ansekai   # one test
E2E_SLOT=1 python3 backend/tests/e2e backend/build/ansekai        # a second run beside another one, with ports and databases of its own
```

`fuzz` and `soak` run only when you name them. WebTransport tests need the Python library `aioquic` and are skipped without it. The native SDK is played when `SDKs/native/build/ansekai_smoke` is built.

### The robot version: sanitizers and fuzzers

`.github/scripts/backend-ci.sh` runs inside a Debian 13 container (its OpenSSL 3.5 is what the server needs) and has four modes: `e2e`, `tsan` (ThreadSanitizer: a data race fails the run), `asan` (Address and Undefined Behavior sanitizers: a bad memory access, a leak, undefined behavior fails the run) and `fuzz` (builds and runs the fuzzers for `FUZZ_SECONDS`). The tests of the first three run in three jobs beside each other, each with some of the groups. The fuzzers are built with `-DANSEKAI_FUZZ=ON` and are named `http_request_fuzz`, `websocket_fuzz`, `wire_fuzz`, `physics_fuzz`, `luau_fuzz`, `world_fuzz` and `picture_fuzz`.

### The deploy test

`deploy/test/run.sh` makes two Debian 13 containers with systemd (a main and a node), and plays a fresh install, an update that waits for its rooms, a broken release that goes back, a restart and a rollout. It needs docker and the internet. The server and the panel are stand-ins; everything else is the real `release.sh`, `ship.sh` and `install.sh`.

## 4. The SDKs

### Native

```sh
cd SDKs/native
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

CMake 3.24 or newer and a C++20 compiler. Mbed TLS, mlkem-native, ngtcp2, nghttp3, picotls and nlohmann/json "come by themselves" (downloaded). Result: `libansekai.so` (or `.dylib`, `ansekai.dll`). `-DANSEKAI_SHARED=OFF` makes a static library. Per platform commands for Windows, macOS, Android and iOS are in `SDKs/native/README.md`. The examples (`ANSEKAI_EXAMPLES`, on by default) are small programs; `tests/timeline.c` becomes `ansekai_timeline` and `tests/storage.cpp` becomes `ansekai_storage`. The big test is the e2e of the server (`backend/tests/e2e/native.py`) that starts a real server and runs the built programs.

### Web

```sh
cd SDKs/web
npm install
npm run build        # compiles TypeScript with tsc into dist/
npm test             # tsc, then node --test "test/*.test.mjs"; needs no server
```

`ANSEKAI_URL` and `ANSEKAI_KEY` add a run against a real server. Examples: `npm run example`, `npm run isles`, `npm run fps`.

### Godot

```sh
cd SDKs/godot
cmake -S . -B build/template_debug -G Ninja -DCMAKE_BUILD_TYPE=Release -DGODOTCPP_TARGET=template_debug
cmake --build build/template_debug
```

(The README loops over `$target` for `template_debug` and `template_release`; on a Mac use `./build-macos.sh`.) godot-cpp and the native SDK come by themselves: next to it when the repo sits in `SDKs/godot`, from `ANSEKAI_NATIVE_DIR`, or from GitHub. Needs Godot 4.5 or newer.

### Unity

The core is tested with .NET 8 against a real server and a native library built from Ansekai-Native:

```sh
cmake -S ../native -B ../native/build -DCMAKE_BUILD_TYPE=Release && cmake --build ../native/build
ANSEKAI_LIB=$PWD/../native/build/libansekai.so dotnet test Tests~/Core.Tests
```

Run it from `SDKs/unity`. Every file of the package needs a `.meta` file: run `python3 tools~/make-meta.py` after adding one.

### CLI

```sh
cd SDKs/cli
npm test             # node --test "test/*.test.mjs"
```

## 5. The other projects

| Project | Commands | Source |
| --- | --- | --- |
| Docs | `cd Docs; cp .env.example .env; npm install; npm run dev` (port 3001, `PORT=8080 npm run dev` changes it) | `Docs/README.md` |
| Inkpop | Open the folder in Godot 4.7 and run. `addons/ansekai` must hold the plugin library of your platform (copy it from the Ansekai-Godot release). Server code: `export ANSEKAI_DEPLOY_KEY=ansekai_dk_...; npx ansekai push --publish` | `Inkpop/README.md` |
| Sasayaki | `python -m venv .venv && . .venv/bin/activate`, `pip install torch ...`, `pip install -r requirements.txt`, then `collect.py`, `tokenizer.py`, `prepare.py`, `train.py --tokens 1e9 --compile`, `evaluate.py`, `sample.py`, `export.py`. A short `--tokens 5e7` run tells the speed of your machine | `Sasayaki/README.md` |
| Frontend tests | `cd frontend; npm test` (Kumi, the texts of the plans, the admin side), `npm run lint` | `frontend/package.json` |

## 6. Put it on a real server

From `deploy/README.md`, from a folder that has Ansekai, Tsunagi, Kura and Docs side by side:

```sh
Ansekai/deploy/push.sh root@203.0.113.10 --domain play.example.com --email you@example.com --docs docs.example.com --region Europe
```

It copies the code over SSH and runs `install.sh`. It needs Debian 13 or Ubuntu 26.04, 4 cores and 8 GB of memory for the build, and a domain pointing at the server. To update, run the same command again. The first run is long because it builds three libraries, the server and the panel.

## Common problems

| Symptom | Likely reason (from the docs) |
| --- | --- |
| The setup page does not open | `ANSEKAI_FRONTEND_SECRET` is empty or different in the two places, or you started `next dev` directly |
| The setup refuses with "That setup code isn't the one of this server" | `ANSEKAI_SETUP_TOKEN` is set: `install.sh` printed the code, it is in `/etc/ansekai/ansekai.env` |
| The admin side only says "Set up your second step first" | The admin has no authenticator app yet: set it up on that page, or for a local server set `ANSEKAI_ADMIN_SECOND_STEP=false` in `backend/.env` |
| The admin side asks for a code by mail and none comes | Look for it in the log of the server, or run `./backend/build/ansekai --admin-code` after asking for one |
| The server ends at the start with "isn't in the table of src/site/critical.cpp" | A new POST route below `/api/admin/` has no line in `kTable`: decide whether it is critical and add it |
| `no secret key in ...` in the server log | The key file is missing and the folder does not allow making it: set `ANSEKAI_SECRET_KEY_FILE` to a file you own. Locked secrets of a database copied from another server stay empty until you use the key file of that server |
| Everything answers 404 on a node | By design: a node has no pages, only the game API |
| The e2e test fails at the start | PostgreSQL must trust the `postgres` user, and ScyllaDB must run on 9142 |
| CMake cannot find Tsunagi or Kura | Put them next to Ansekai or set `TSUNAGI_DIR` and `KURA_DIR` |
| Ports 80/443 are taken during install | `install.sh` stops before building and says which program holds them (`--take-ports` stops nginx, Apache or lighttpd) |

## Next

[07-how-to-read-the-code-without-AI.md](07-how-to-read-the-code-without-AI.md)
