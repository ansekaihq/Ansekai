# docs-folder — module index

## What it is, in plain words

This module is two small things that sit around the code instead of inside it:

1. The **robot that checks the code**: GitHub Actions workflows, one shell script and a Dependabot config, all under `.github/`. GitHub runs them on every push, every night and every Sunday.
2. The **`docs/` folder**: four markdown pages (`cluster.md`, `physics.md`, `rooms.md`, `worlds.md`) that explain design and features, plus a `LICENSE` file (Creative Commons Attribution 4.0).

Project words used here. **Ansekai** is the game backend (this repo). **Tsunagi** is the io_uring network engine under it. **Kura** is the object store. **main** is the server that also hosts the website and panel; a **node** is another server that joins the network; a **home** is the one server where a game lives. A **room** is a running match or lobby. A **loop** is a Luau script that ticks on the server. **Panel** is the admin web site in `frontend/`. **e2e** means end-to-end tests that start the real server. **Fuzzer** throws random input at a parser. **Sanitizers** (TSan, ASan, UBSan) watch threads and memory while the program runs.

## Where it sits in the system

Nothing in the running server calls this module. GitHub calls it.

```
GitHub event (push, PR, cron, manual)
   -> .github/workflows/backend.yml  -> .github/scripts/backend-ci.sh (inside debian:13)
   -> .github/workflows/sdks.yml      -> npm test in SDKs/cli
   -> .github/dependabot.yml          -> weekly/monthly update PRs
```

What it calls: `deploy/install.sh` (library versions are read from it), `backend/CMakeLists.txt` (targets, `ANSEKAI_FUZZ`), `backend/tests/e2e`, `backend/tests/fuzz`, the `*.supp` suppression files, and the sibling repos Tsunagi, Kura, Ansekai-Native, Ansekai-Godot and Ansekai-Web.

The `docs/` pages are only read by people. Some code comments point to them (for example the worlds and sync headers in `backend/include/ansekai/`, and some migrations).

## Files

| File | What it holds | Detail |
|---|---|---|
| `.github/dependabot.yml` | Update schedule for npm (`/frontend`, `/SDKs/cli`), GitHub Actions and the Python of the tests | [part-1](part-1.md#githubdependabotyml--tells-dependabot-which-package-lists-to-watch) |
| `.github/workflows/sdks.yml` | Job `cli`: runs CLI tests on Node 22 | [part-1](part-1.md#githubworkflowssdksyml--tests-the-cli) |
| `.github/workflows/backend.yml` | Jobs `panel`, `e2e`, `fuzz`, `sanitizers` | [part-1](part-1.md#githubworkflowsbackendyml--server-panel-fuzzers-sanitizers) |
| `.github/scripts/backend-ci.sh` | Container script: builds libraries and server, fuzz or e2e, sanitizer reports | [part-1](part-1.md#githubscriptsbackend-cish--the-script-that-runs-inside-the-debian-13-container) |
| `docs/cluster.md` | Plan for running Ansekai on many servers (roles, gossip, regions, failure, data, security) | (unclear: not covered by a part file; headings only, see [ARCHITECTURE](../../../docs/ARCHITECTURE.md)) |
| `docs/rooms.md` | Room templates, code, opening, regions, matching, billing | same |
| `docs/physics.md` | The `ansekai.physics` Luau API (Jolt): world, body, 2D, limits | same |
| `docs/worlds.md` | Worlds (still collision) and AnsekaiSync, in three parts | same |
| `docs/LICENSE` | Creative Commons Attribution 4.0 text | n/a |

Settings table and the "things that bite" list are in [part-1](part-1.md#settings-constants-and-limits).

## Key concepts

- **PR vs push**: pull requests run only the `panel` job. Backend tests run after a push to `main`, nightly, or by hand.
- **Debian 13 container**: the server needs OpenSSL 3.5; the Ubuntu 24.04 runner has 3.0.
- **One place for versions**: nghttp3, ngtcp2, cassandra and the Node line are read from `deploy/install.sh`.
- **Findings**: sanitizer reports do not stop the tests; the run fails if `findings/` is not empty at the end.
- **Cache**: `.ci` keeps libraries, Node, ccache and the fuzz corpus between runs.
- **Two crons** (`23 2 * * *` nightly, `41 3 * * 0` Sunday) are written twice in `backend.yml`.

## Reading order for a newcomer

1. This page.
2. [part-1](part-1.md), the "How it works from start to finish" section, then the Files section.
3. [ARCHITECTURE](../../../docs/ARCHITECTURE.md) for flows, failure and "how to change" recipes.
4. The `docs/*.md` pages, starting with `docs/rooms.md`, then `docs/worlds.md`, `docs/physics.md`, `docs/cluster.md`.

Turkish: [README](../../tr/docs-folder/README.md).
