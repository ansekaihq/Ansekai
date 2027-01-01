# Architecture: docs folder and CI

Scope: `.github/` (workflows, `scripts/backend-ci.sh`, `dependabot.yml`) and the `docs/` folder. Function-by-function detail is in [guide/en/docs-folder/part-1.md](../guide/en/docs-folder/part-1.md). Index: [README](../guide/en/docs-folder/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Words: **Ansekai** = the game backend. **Tsunagi** = io_uring network engine. **Kura** = object store. **e2e** = end-to-end tests with the real server. **Panel** = admin site in `frontend/`.

## The parts and how they talk

```
 GitHub events
   |
   +-- backend.yml --+-- panel       (runner, node 24)
   |                 +-- e2e         (runner starts Postgres+Scylla, then docker debian:13)
   |                 +-- fuzz        (docker, no DB)
   |                 +-- sanitizers  (matrix tsan | asan, three parts each, docker)
   +-- sdks.yml -----+-- cli         (runner, node 22)
   +-- docs.yml -----+-- links       (runner, python3 .github/scripts/check-links.py)
   +-- dependabot.yml (GitHub service, opens PRs)

 docker jobs:  backend-ci.sh <mode>  reads  deploy/install.sh (versions)
                                     builds backend/ (CMake), runs backend/tests/*
```

The runner does checkout, caching and the databases. The container does the building. They share the workspace mounted at `/work`.

## Main data flows

Server test run (`e2e`, `tsan`, `asan`):

```
packages -> eval versions from install.sh -> build nghttp3, ngtcp2, cassandra into .ci/deps
 -> Node.js into .ci/node -> npm ci/build SDKs/web, npm ci frontend
 -> cmake build target ansekai -> (e2e only) Godot + plugin
 -> venv (aioquic, cryptography) -> wait Postgres, Scylla
 -> python tests/e2e <build>/ansekai | tee e2e.log
 -> grep sanitizer text in log -> findings/ ; non-empty findings => exit 1
```

Fuzz run: build seven fuzz targets, run each for `FUZZ_SECONDS` with a persistent corpus, delete `*slow-unit-*`, fail if `findings/` is not empty.

## State and where it lives

- Memory: none long lived; each job is a fresh VM.
- Files: `.ci` (cache: `deps`, `node`, `ccache`, `corpus`, `downloads`, builds, venv), `findings/`, `e2e.log` under `/work`.
- Database: Postgres 17 and ScyllaDB 2025.1 containers, thrown away with the VM.
- GitHub cache: `.ci` with keys `backend-e2e-<hash>-<run_id>`, `backend-fuzz-<run_id>`, `backend-<mode>-<hash>-<run_id>`; hash is of `deploy/install.sh` and `backend/CMakeLists.txt`.
- `docs/`: plain markdown in git.

## Threads and locks

No threads here. Concurrency is at workflow level: group `backend-${{ github.ref }}` with `cancel-in-progress: true`, and matrix jobs (`fail-fast: false`) run in parallel.

## How it fails and recovers

- Script: `set -euo pipefail`; any failed command stops the run. A sha256 mismatch on a download fails the run.
- Library cache: `build_library()` skips if `pkg-config --modversion` equals the wanted version, else rebuilds.
- Database waits (60 x 2 s Postgres, 90 x 2 s Scylla) do not fail on timeout; the tests fail instead (unclear: no explicit error message).
- Sanitizer reports use `halt_on_error=0`, so the final `findings/` check is what fails the run.
- On failure: e2e prints the last 100 lines of the Scylla log; fuzz and sanitizers upload `findings/` as artifacts (`fuzz-findings`, `<mode>-findings-<number of the job>`).
- Recovery is by rerun; there is no state to repair.

## Security boundaries

- `permissions: contents: read` on both workflows; `persist-credentials: false` on every checkout.
- `SIBLINGS_TOKEN` (fine-grained, Contents read) reads private sibling repos; fallback `github.token`.
- Downloads are verified against sums kept in the repository: sha256 for libraries and Node (`deploy/install.sh`), sha512 for Godot (`backend-ci.sh`), hashes for the Python packages (`e2e-requirements.txt`). Actions are named by commit, images by digest.
- `backend-ci.sh` uses `eval` on lines grepped from `deploy/install.sh`; that file is trusted input.
- The e2e container runs with `seccomp=unconfined` (io_uring) and the docker socket mounted (to `docker exec` into Scylla). It runs only on push, schedule and manual runs, not on pull requests, so PR code does not get that access.
- Dependabot cannot see the C/C++ libraries; they are watched by hand.

## Performance limits

Timeouts: cli 10, panel 15, fuzz 90, e2e 90, sanitizers 180 minutes (each in three parts, `backend/tests/e2e/groups.py`). ccache max 2G. Fuzzers: `-timeout=10`, `-rss_limit_mb=4096`, `-max_len=2048`, 300 s each. Scylla runs with `--smp 1 --memory 1G`. Postgres `max_connections=300`. TSan needs `vm.mmap_rnd_bits=28`.

## How it is tested

This module is itself the test runner. It runs: `backend/tests/*_test.cpp` (auth, billing, http, limits, realtime, rooms, thread_pool, tokens) through the e2e/ctest path (unclear: how unit tests are invoked, `backend-ci.sh` calls `python tests/e2e` only), `backend/tests/e2e`, the fuzzers `http_request_fuzz`, `websocket_fuzz`, `wire_fuzz`, `physics_fuzz`, `luau_fuzz`, `world_fuzz`, `picture_fuzz`, and `npm test` in `SDKs/cli`. Suppressions: `backend/tests/lsan.supp`, `tsan.supp`, `ubsan.supp`. Nothing tests the workflows except running them.

## The docs/ folder

| File | Content (from headings) |
|---|---|
| `cluster.md` | Many-server network: rules, roles, joining, gossip, regions, finding a game's home, which machine is the main, node or main down, where data lives, cache, usage and money, deleting a game, security, versions, order of work |
| `rooms.md` | Room templates, room code, opening, regions, matching, ending, clients, billing |
| `physics.md` | `ansekai.physics` (Jolt): world, body, 2D, limits, how it runs |
| `worlds.md` | Worlds and AnsekaiSync in three parts (worlds and checks; server-moved objects; panel editor, cheat reports, interest, Web SDK) |
| `LICENSE` | Creative Commons Attribution 4.0 International |

These pages are design and feature text; they were skimmed by heading only (unclear: whether every statement matches the current code).

## How to add or change

1. New fuzzer: write it in `backend/tests/fuzz/`, add the target in `backend/tests/fuzz/CMakeLists.txt`, then add the name to the `--target` list and the `for fuzzer` loop in `backend-ci.sh`; add a dict/seed line if needed.
2. Bump a library or Node line: edit versions and `_SHA` lines in `deploy/install.sh` only.
3. New sibling repo in e2e: add an `actions/checkout` step, by the commit the others name, with `path`, `persist-credentials: false` and the token fallback, then its build in `backend-ci.sh`.
4. Change a schedule: edit `on.schedule` and the matching `if:` strings (both places). Fuzz time: `FUZZ_SECONDS` in the `fuzz` job.
5. New Dependabot folder: add an `updates` entry. New CLI-like test: add a job to `sdks.yml` and extend both `paths` lists.
6. New docs page: add `docs/<name>.md`; keep links relative.
