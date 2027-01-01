# docs-folder — part 1: CI workflows, CI script and Dependabot

## What this part is

This part is the "robot that checks the code". It lives in `.github/`. GitHub reads these files and runs jobs for you: build the server, run tests, fuzz it, run sanitizers, check the panel, run the CLI tests, and open pull requests for outdated packages.

A few project words first. **Ansekai** is the game backend (the main repo). **Tsunagi** is the io_uring network engine it is built on. **Kura** is the object store. **Panel** is the web admin site in `frontend/`. **SDK** is the client library games use (native, web, Godot, Unity, CLI). **e2e** means end-to-end tests: they start the real server and talk to it like a game would. **Fuzzer** is a program that throws random input at a parser to find crashes. **Sanitizer** is a compiler feature that watches memory and threads while the program runs (ThreadSanitizer = TSan finds data races; AddressSanitizer = ASan finds bad memory access and leaks; UndefinedBehaviorSanitizer = UBSan finds undefined behavior).

Note on scope: the plan names the `docs/` folder as part of this module, but this chunk contains only four files: `.github/dependabot.yml`, `.github/scripts/backend-ci.sh`, `.github/workflows/backend.yml` and `.github/workflows/sdks.yml`. The markdown files in `docs/` (`cluster.md`, `physics.md`, `rooms.md`, `worlds.md`, `LICENSE`) are not in this chunk and are not described here.

## How it works from start to finish

```
push / PR / schedule / manual
        |
        v
 backend.yml  --- job panel  (node 24: npm ci, next typegen, tsc, eslint)
        |
        +------- job e2e     (in three parts: checkout 6 repos, start Postgres + Scylla, docker debian:13 -> backend-ci.sh e2e)
        +------- job fuzz    (nightly: docker debian:13 -> backend-ci.sh fuzz)
        +------- job sanitizers (Sundays, matrix tsan + asan, each in three parts: backend-ci.sh tsan|asan)

 sdks.yml     --- job cli    (node 22: npm test in SDKs/cli)

 dependabot.yml: weekly npm PRs for frontend and SDKs/cli, monthly PRs for GitHub Actions and the Python of the tests
```

Inside the container, `backend-ci.sh <mode>` does: install packages, build three C/C++ libraries (nghttp3, ngtcp2, cassandra driver) into `.ci/deps`, then either build and run fuzzers (mode `fuzz`) or install Node.js, build web SDK + panel deps, build the server (`ansekai` target), optionally build the Godot plugin and fetch a headless Godot (mode `e2e` only), start a Python venv, wait for databases, run `tests/e2e`, and fail if anything was written into `findings/`.

Why Debian 13 in a container: the server needs OpenSSL 3.5, and the GitHub runners (Ubuntu 24.04) only have 3.0. The runner does the checkout and the databases; the container does the building.

## Files

### `.github/dependabot.yml` — tells Dependabot which package lists to watch

A top comment explains the limit: the C/C++ libraries of the server and Node.js are named in `deploy/install.sh` and `backend/CMakeLists.txt`, Godot in `backend-ci.sh`, the images in `deploy/release.sh` and `backend.yml`, which Dependabot cannot read, so GitHub alerts and releases of OpenSSL, ngtcp2, Luau and Node.js are watched by hand.

#### `version: 2`
The Dependabot config format version.

#### `updates` entry: npm in `/frontend`
Weekly. At most 5 open PRs (`open-pull-requests-limit: 5`). A group named `minor` bundles all minor and patch updates into one PR (`update-types: [minor, patch]`), so major updates come as separate PRs.

#### `updates` entry: npm in `/SDKs/cli`
Weekly, at most 5 open PRs, no grouping.

#### `updates` entry: pip in `/.github/scripts`
Monthly. Keeps `e2e-requirements.txt` fresh, the versions and the hashes.

#### `updates` entry: github-actions in `/`
Monthly. Keeps `actions/checkout`, `setup-node`, `cache`, `upload-artifact` fresh. The workflows name each action by the commit of its release with the version in a comment (`actions/checkout@3d3c42e... # v7.0.1`), Dependabot moves both.

### `.github/workflows/docs.yml` and `.github/scripts/check-links.py` — links of the markdown

Runs on a push to `main` or a pull request that touches any `.md`, the workflow or the script. One job, `links`, runs `python3 .github/scripts/check-links.py`. The script takes the markdown git knows (`git ls-files --cached --others --exclude-standard "*.md"`, so build folders and downloads are left out) except `SDKs/`, which are repos of their own. It drops code blocks and inline code, then checks every relative link `](target)` (the part before `#`, URL-decoded so `%5Badmin%5D` works): the file must exist next to the markdown. Web links and `mailto:` are skipped. A link out of this repo (`../../Tsunagi/...`) or into a nested SDK repo (`SDKs/native`, `web`, `godot`, `unity`, list `NESTED`) counts as broken even when the folder is there on your machine, because CI clones only Ansekai: link those with their GitHub address. It prints every broken link and exits 1, or prints "every link leads somewhere". Run it locally from the repo root before a pull request that moves or renames files.

### `.github/workflows/sdks.yml` — tests the CLI

Header comment: only the CLI is built here. The native SDK, the Web SDK and the Godot plugin are built in their own repos (Ansekai-Native, Ansekai-Web, Ansekai-Godot).

#### `name: SDKs`
Workflow name shown in GitHub.

#### `on:` triggers
Runs on `push` and `pull_request` only when files under `SDKs/cli/**` or this workflow file change, and on manual `workflow_dispatch`.

#### `permissions: contents: read`
Read-only token by default. A job that needs to write must ask for it itself.

#### job `cli` ("CLI")
Runs on `ubuntu-24.04`, `timeout-minutes: 10`. Steps: `actions/checkout@v7` with `persist-credentials: false` (the token is not left in the git config); `actions/setup-node@v7` with Node 22; then in `SDKs/cli` run `npm test`.

### `.github/workflows/backend.yml` — server, panel, fuzzers, sanitizers

Header comment: the server builds in Debian 13 and runs e2e against PostgreSQL and ScyllaDB; Tsunagi and Kura sit next to Ansekai as on a developer machine. While repos are private, the secret `SIBLINGS_TOKEN` (a fine-grained token with Contents read) reads Tsunagi, Kura, Ansekai-Godot and Ansekai-Web. Each such checkout uses `token: ${{ secrets.SIBLINGS_TOKEN || github.token }}`, so a public repo works without the secret.

#### `name: Backend`

#### `on:` triggers
- `push` to `main` when `backend/**`, `frontend/**`, `deploy/install.sh`, the files of `deploy` that the tests read (`release.sh`, `paper.sh`, `scripts/backup.sh`, `scripts/copies.py`), the workflow itself, `.github/scripts/backend-ci.sh` or `.github/scripts/e2e-requirements.txt` change.
- `pull_request` only for `frontend/**` or the workflow file (so PRs run just the panel job; see the `if` on e2e below).
- `schedule`: `23 2 * * *` (every night: tests and fuzzers) and `41 3 * * 0` (every Sunday: sanitizers).
- `workflow_dispatch` for manual runs. Its input `tests` takes names of end to end tests (`test_setup test_worlds`): only these run, without the fuzzers and the sanitizers, and beside a run of a push instead of ending it. A test that needs what an earlier one made needs that one in the list too.

#### `concurrency`
Group `backend-${{ github.ref }}` with `cancel-in-progress: true`: a new run on the same branch cancels the old one.

#### `permissions: contents: read`
Same read-only default.

#### job `panel` ("Panel")
Ubuntu 24.04, 15 minute limit. Checkout, Node 24 with npm cache keyed on `frontend/package-lock.json`. One step in `frontend`: `npm ci --no-audit --no-fund`, `npx next typegen` (route types such as `PageProps` come from Next and live in `.next`, which a fresh checkout does not have), `npx tsc --noEmit -p .`, `npx eslint .`. Runs on every trigger, including pull requests.

#### job `e2e` ("Server and end to end tests")
Condition: `github.event_name != 'pull_request' && github.event.schedule != '41 3 * * 0'`, so it runs on push, nightly and manual, never on PRs and never on the Sunday schedule. 90 minute limit. All tests in one job took longer than an hour and a half, so three jobs run side by side (`matrix.part`: `1/3`, `2/3`, `3/3`), each builds the server and plays the groups of its part. `backend/tests/e2e/groups.py` says which tests a group has and which groups a part. A run by hand with names of tests is one job. `fail-fast: false`: a part that fails lets the others go on. Steps:
1. Check out six repos (six checkout steps) in the workspace: Ansekai (path `Ansekai`), `ansekaihq/Tsunagi` (`Tsunagi`), `ansekaihq/Kura` (`Kura`), `ansekaihq/Ansekai-Native` (into `Ansekai/SDKs/native`, public, no token), `ansekaihq/Ansekai-Godot` (`Ansekai/SDKs/godot`) and `ansekaihq/Ansekai-Web` (`Ansekai/SDKs/web`).
2. `actions/cache@v6` on path `.ci` with key `backend-e2e-<hash of deploy/install.sh and backend/CMakeLists.txt>-<run_id>` and a restore-key without the run id. So libraries, Node.js and ccache are reused until those two files change. The three parts build the same and share the key, the first one that is done saves it.
3. Start `$POSTGRES_IMAGE`, `postgres:17` (host network, trust auth, `max_connections=300`, container `ansekai-postgres`) and `$SCYLLA_IMAGE`, `scylladb/scylla:2025.1` (container `ansekai-scylla-dev`, host port 9142 mapped to 9042 on 127.0.0.1, `--smp 1 --memory 1G --overprovisioned 1 --developer-mode 1`). The images are named once, in `env` at the top of the workflow, with their digest: a tag that moves changes nothing here.
4. "Build and test": `docker run --rm --network host --security-opt seccomp=unconfined` with the workspace mounted at `/work` and the docker socket mounted, image `$DEBIAN_IMAGE` (`debian:13` with the digest `deploy/release.sh` names), running `backend-ci.sh e2e` with `E2E_PART` or `E2E_TESTS`. `seccomp=unconfined` is needed because io_uring is blocked by Docker's default profile. The docker socket lets the tests call `docker exec` on the Scylla container.
5. On failure, print the last 100 lines of the Scylla log.

#### job `fuzz` ("Fuzzers")
Condition: nightly schedule `23 2 * * *` or manual dispatch. 90 minute limit. Checks out Ansekai, Tsunagi, Kura only. Cache key `backend-fuzz-<run_id>` restoring `backend-fuzz-`, so the corpus (the saved interesting inputs) grows night after night. Runs the container with `--security-opt seccomp=unconfined`, `-e FUZZ_SECONDS=300` and mode `fuzz` (no databases, no host network, no docker socket). On failure, uploads `findings/` as artifact `fuzz-findings`.

#### job `sanitizers` ("End to end tests under ...")
Condition: Sunday schedule `41 3 * * 0` or manual dispatch. 180 minute limit. `strategy.fail-fast: false` so one sanitizer failing does not cancel the other. Matrix: `sanitizer` is `{mode: tsan, name: ThreadSanitizer}` or `{mode: asan, name: AddressSanitizer and UndefinedBehaviorSanitizer}`, and `part` as in the job before. Checks out Ansekai, Tsunagi, Kura and Ansekai-Web (the tests play rooms and files through the Web SDK; the Godot plugin is not checked out because sanitizer builds skip it). Cache key `backend-<mode>-<hash>-<run_id>`. A step runs `sudo sysctl -w vm.mmap_rnd_bits=28` because ThreadSanitizer cannot map its shadow memory with the 32 random address bits newer kernels use. Then the same databases, the same container run with `${{ matrix.sanitizer.mode }}`, and on failure uploads `findings/` as `<mode>-findings-<number of the job>`.

### `.github/scripts/backend-ci.sh` — the script that runs inside the Debian 13 container

Bash with `set -euo pipefail` (stop on any error, unset variable or failed pipe stage). First argument is the mode (required, error text "e2e, tsan, asan or fuzz"). Only the caller is `backend.yml` (grep confirms: jobs e2e, fuzz and sanitizers).

#### Variables at the top
`WORK=/work` (the mounted folder holding Ansekai, Tsunagi, Kura side by side), `KEEP=$WORK/.ci` (what the cache keeps), `DEPS=$KEEP/deps` (installed libraries), `ANSEKAI`, `BACKEND`, `mode`, `GODOT_RELEASE=4.5-stable` (the Godot API the plugin is built on; the comment points to `SDKs/godot/CMakeLists.txt`), `GODOT_X86_64_SHA` and `GODOT_ARM64_SHA` (the sha512 of its two archives).

#### `say()`
Prints a bold heading line `== text ==` using ANSI escape codes. Only for readable logs.

#### Packages step
Sets `DEBIAN_FRONTEND=noninteractive`, `apt-get update`, installs the toolchain and dev libraries (build-essential, cmake, ninja, pkg-config, git, curl, clang, llvm, ccache, libssl-dev, libpq-dev, libcurl, liburing, libuv, zlib, postgresql-client, unzip, python3 and venv, xz-utils). Then installs `docker-cli`, falling back to `docker.io` if it does not exist. LTO of a release build needs `llvm-ar`, which the `llvm` package has.

#### Version pinning via `eval`
`eval "$(grep -E '^(NGHTTP3|NGTCP2|CASSANDRA|NODE_VERSION|NODE_X64|NODE_ARM64)(_SHA)?=' deploy/install.sh | sed 's/ *#.*//')"` reads the version and checksum variables out of `deploy/install.sh` (it strips trailing comments) and defines them in this shell: `NGHTTP3`, `NGHTTP3_SHA`, `NGTCP2`, `NGTCP2_SHA`, `CASSANDRA`, `CASSANDRA_SHA`, `NODE_VERSION`, `NODE_X64_SHA`, `NODE_ARM64_SHA`. So install.sh is the single place naming these versions; CI follows it. Then `PKG_CONFIG_PATH` is set to `$DEPS/lib/pkgconfig` and the folders are created.

#### `build_library()`
Parameters: name, version, url, sha256, pkg-config module, then extra cmake flags. If `pkg-config --modversion <module>` already equals the version, it prints "is there" and returns (cache hit). Otherwise it downloads the archive to `$KEEP/downloads`, checks sha256 (`sha256sum -c`, a mismatch fails the run), extracts into a temp dir, configures with Ninja Release, install prefix `$DEPS`, libdir `lib`, RPATH `$DEPS/lib`, builds, installs, deletes the temp dir. Side effects: network, files under `.ci`. Edge: if the version changes in install.sh, the pkg-config version differs and it rebuilds.

#### Libraries step
Three calls: nghttp3 (library only, no static, no tests), ngtcp2 (module `libngtcp2_crypto_ossl`, OpenSSL on), cassandra (the DataStax C++ driver for ScyllaDB; `-DCMAKE_POLICY_VERSION_MINIMUM=3.5`, `-Wno-error`, no static).

#### ccache setup and sanitizer runtime
`CCACHE_DIR=$KEEP/ccache`, `CCACHE_MAXSIZE=2G`. For every mode except `e2e` it installs `libclang-rt-dev` (libFuzzer and the sanitizers ship there).

#### Mode `fuzz` block
Configures `$KEEP/build-fuzz` with clang, RelWithDebInfo, ccache and `-DANSEKAI_FUZZ=ON` (which in `backend/CMakeLists.txt` also forces `TSUNAGI_SANITIZE=ON`). Builds seven targets: `http_request_fuzz`, `websocket_fuzz`, `wire_fuzz`, `physics_fuzz`, `luau_fuzz`, `world_fuzz`, `picture_fuzz`. Creates `$WORK/findings`. Sets `LSAN_OPTIONS` and `UBSAN_OPTIONS` to the suppression files `tests/lsan.supp` and `tests/ubsan.supp` (known findings of libraries). Loops over the fuzzers: corpus folder `$KEEP/corpus/<name without _fuzz>`; for `luau_fuzz` and `world_fuzz` extra args are a dictionary (`luau.dict`, `world.dict`) and a seed folder (`tests/fuzz/seeds/luau`, `.../world`). Each runs `-max_total_time=${FUZZ_SECONDS:-300}` (default 300 seconds), `-timeout=10`, `-rss_limit_mb=4096`, `-max_len=2048`, `-artifact_prefix=$WORK/findings/<fuzzer>-`, `-print_final_stats=1`. Output is filtered with grep to hide the noisy NEW/REDUCE/pulse lines; if the fuzzer exits non-zero the `|| failed=1` records it (the grep also returns non-zero when it prints nothing, which is not expected in practice since libFuzzer always prints something). Afterward, files matching `*slow-unit-*` are deleted (a slow unit means a busy runner, not a bug). If `failed` is set or `findings/` is not empty, it prints a message and `exit 1`; otherwise `exit 0`. The script ends here for fuzz mode.

#### Node.js step (e2e, tsan, asan)
Picks `x64` or `arm64` from `uname -m`. If `$KEEP/node/bin/node` is missing or its version isn't `$NODE_VERSION`, downloads the tarball from nodejs.org, verifies it with the sha256 of `install.sh`, replaces `$KEEP/node` and extracts. Reason: tests run the panel's TypeScript directly, which Debian's old Node cannot. Then `PATH` gets the new node, `npm ci` and `npm run build` run in `SDKs/web`, and `npm ci` in `frontend`.

#### Server build step
Default build dir `$BACKEND/build` with `-DCMAKE_BUILD_TYPE=Release`. In `tsan`: dir `$KEEP/build-tsan`, RelWithDebInfo and `-fsanitize=thread -fno-omit-frame-pointer` in C, C++, exe and shared linker flags. In `asan`: dir `$KEEP/build-asan`, RelWithDebInfo and `-DTSUNAGI_SANITIZE=ON`. Then one cmake configure with clang, `CMAKE_LINKER_TYPE=SYSTEM`, `CMAKE_BUILD_RPATH=$DEPS/lib`, ccache launchers, and `cmake --build ... --target ansekai`.

#### Godot step (only mode `e2e`)
Sanitizer modes skip it because they would need a Godot built with sanitizers. Chooses `x86_64` or `arm64`, downloads the headless-capable Godot zip from the godotengine release for `$GODOT_RELEASE` if the binary is not already cached, verifies it with the sha512 of the script, unzips, `chmod +x`. Builds the plugin from `SDKs/godot` into `$KEEP/build-godot` (Release, `-DGODOTCPP_TARGET=template_debug`, clang, ccache). Exports `ANSEKAI_E2E_GODOT` (the Godot path) and `ANSEKAI_E2E_REQUIRE_GODOT=1` (the tests must not skip the Godot part). In these tests a guest, data, files and a room are played in Godot.

#### Tests step
Creates a venv at `$KEEP/venv` and installs `aioquic` and `cryptography` (the test client speaks QUIC/WebTransport) with what they need from `.github/scripts/e2e-requirements.txt`: every version is named there and `--require-hashes` takes only files with its hashes. The file comes from `e2e-requirements.in`, its first lines say with which command. Waits up to 60 times 2 seconds for `pg_isready -h localhost -U postgres`. Waits up to 90 times 2 seconds for `docker exec ansekai-scylla-dev cqlsh -e "SELECT now() FROM system.local"` to succeed (ScyllaDB is slow the first time). Neither wait fails if it times out; the tests would then fail instead (unclear: no explicit error when the wait runs out).
Then it empties `$WORK/findings` and exports sanitizer options: `TSAN_OPTIONS` (suppressions `tests/tsan.supp`, `log_path=$WORK/findings/tsan`, `halt_on_error=0`, `second_deadlock_stack=1`), `ASAN_OPTIONS="detect_leaks=1 halt_on_error=0"`, `LSAN_OPTIONS` and `UBSAN_OPTIONS` (suppressions, stack traces, no halt). A comment explains: ASan/UBSan write to the output, not to a log file, because a log file needs a new descriptor and a server with every descriptor in use could not open it and would die silently.
It runs `python tests/e2e <build>/ansekai` from `$BACKEND`, tee-ing to `$WORK/e2e.log`. Because of `pipefail`, a failing test run stops the script here.
After that, if the log contains `runtime error:`, `UndefinedBehaviorSanitizer`, `AddressSanitizer` or `LeakSanitizer`, it saves each match with 2 lines before and 30 after into `findings/sanitizers`. If `findings/` has anything (TSan logs or that file), it prints the first 20000 bytes and `exit 1`. This is why tests may pass but the run still fails: sanitizer reports with `halt_on_error=0` do not stop the server.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `GODOT_RELEASE` | `4.5-stable` | Godot version used for the e2e Godot tests |
| `FUZZ_SECONDS` | default 300 (workflow sets 300) | Seconds each fuzzer runs |
| libFuzzer `-timeout` | 10 | Seconds before a single input counts as a hang |
| `-rss_limit_mb` | 4096 | Memory limit per fuzzer |
| `-max_len` | 2048 | Longest generated input in bytes |
| `CCACHE_MAXSIZE` | 2G | ccache size |
| `NODE_VERSION` | in install.sh | Node used by the container tests |
| `DEBIAN_IMAGE`, `POSTGRES_IMAGE`, `SCYLLA_IMAGE` | `env` of backend.yml | The images by digest |
| nghttp3 / ngtcp2 / cassandra | 1.18.0 / 1.25.0 / 2.17.1 (in install.sh at time of reading) | Library versions CI builds |
| Postgres image / Scylla image | `postgres:17` / `scylladb/scylla:2025.1` | Databases for tests |
| Postgres `max_connections` | 300 | Allows many test connections |
| Scylla port | 127.0.0.1:9142 -> 9042 | Host port used by tests |
| Panel job Node / CLI job Node | 24 / 22 | Node versions of those jobs |
| Timeouts | panel 15, cli 10, fuzz 90, e2e 90, sanitizers 180 minutes | Job limits |
| Cron nightly | `23 2 * * *` | Tests + fuzzers |
| Cron Sunday | `41 3 * * 0` | TSan and ASan/UBSan |
| `vm.mmap_rnd_bits` | 28 | Needed for TSan |
| Dependabot | frontend weekly (limit 5, minor group), SDKs/cli weekly (limit 5), actions monthly | Update schedule |

## Things that bite

- The two cron strings appear twice in `backend.yml`: in `on.schedule` and in the `if:` of the jobs. If you change one, change both, or the job silently never runs.
- `e2e` skips pull requests (and Sunday). Pull requests only run the `panel` job, and only when `frontend/**` or the workflow changes. Backend changes are tested after the push to `main`.
- `backend-ci.sh` reads versions from `deploy/install.sh` with `grep` and `eval`. If you rename those variables or put code on the same line besides a trailing `#` comment, CI breaks (or runs unexpected shell code).
- The cache key hashes only `deploy/install.sh` and `backend/CMakeLists.txt`. Changing the Godot version in the script does not bust the cache by key, but the script itself re-checks the Node version and the Godot binary path.
- Sanitizer reports do not stop the tests (`halt_on_error=0`); failure comes from `findings/` not being empty at the end. Do not remove the `find ... -delete` before the tests or old findings would fail new runs.
- The fuzz job does not start databases and does not use `--network host`; the sanitizers and e2e jobs do. The sanitizer job does not check out Native or Godot.
- `persist-credentials: false` on every checkout: do not add steps that push with that token.
- Private sibling repos need `SIBLINGS_TOKEN`; a missing secret falls back to `github.token`, which cannot read other private repos, so the checkout fails.
- Docker `--security-opt seccomp=unconfined` is required for io_uring.
- Dependabot cannot update the C/C++ libraries; a human must watch them.

## How to change it

1. **Add a new fuzzer**: write it in `backend/tests/fuzz/` and add the target in `backend/tests/fuzz/CMakeLists.txt`. In `backend-ci.sh` add its name to both the `cmake --build ... --target` list and the `for fuzzer in ...` loop. For a dictionary or seeds, add a `[[ "$fuzzer" != x_fuzz ]] || extra=(...)` line like the luau and world ones.
2. **Bump a library (nghttp3, ngtcp2, cassandra) or the Node line**: edit the version and `_SHA` lines in `deploy/install.sh` only. CI picks them up by itself and the cache key changes because the file hash changes.
3. **Add a new SDK repo to e2e**: add an `actions/checkout` step, by the commit the other steps name, in the `e2e` job in `backend.yml` with `repository: ansekaihq/<name>`, `path: Ansekai/SDKs/<dir>`, `persist-credentials: false` and the `SIBLINGS_TOKEN` fallback token; then add its build in `backend-ci.sh` inside the e2e Godot-like block.
4. **Change the schedule or the fuzz time**: edit the cron in `on.schedule` and the matching `if:` string of the jobs; for fuzz time change `FUZZ_SECONDS=300` in the `fuzz` job's docker command.
5. **Watch a new npm folder with Dependabot**: add an `updates` entry in `.github/dependabot.yml` with `package-ecosystem: npm`, the `directory` and a `schedule`. For CLI tests of another folder add a job to `sdks.yml` and its path to both `paths` lists.
