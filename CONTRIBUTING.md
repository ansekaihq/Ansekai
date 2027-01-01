# Contributing to Ansekai

Turkish: [CONTRIBUTING.tr.md](CONTRIBUTING.tr.md). Thank you for helping.

This repo is the game backend server (C++ with Tsunagi and Kura), the Next.js panel, the command line tool, the deploy scripts and the docs folder. The SDK repos sit inside it under `SDKs/` as their own nested repos.

Sign the [Contributor License Agreement](CLA.md) once, in your first pull request. Write in it: `I have read the CLA in CLA.md and I agree to it for this and my future contributions.` A contribution for a company is signed by someone who may sign for it, with the name of the company. Report security problems privately, see [SECURITY.md](SECURITY.md).

## Setup

Tsunagi and Kura sit next to Ansekai (`../Tsunagi`, `../Kura`) as in CI. You need a C++ compiler with C++23 (clang++), CMake, Ninja, OpenSSL 3.5, liburing, libpq, libcurl, zlib, Node 24 and a local PostgreSQL that trusts the `postgres` user. `deploy/install.sh` names the exact versions of every library and CI builds in Debian 13; the README has the quick start.

## Build

```sh
cmake -S backend -B backend/build -G Ninja -DCMAKE_CXX_COMPILER=clang++
cmake --build backend/build
cd frontend && npm ci && ANSEKAI_FRONTEND_SECRET=... npm run dev   # the panel
```

## Test

```sh
python3 backend/tests/e2e backend/build/ansekai            # every end to end test (creates and drops ansekai_test)
python3 backend/tests/e2e backend/build/ansekai rooms      # one suite or one test by name
python3 backend/tests/e2e backend/build/ansekai group:rooms # one of the groups CI plays beside each other
E2E_SLOT=1 python3 backend/tests/e2e backend/build/ansekai # beside another run, with ports and databases of its own
cd frontend && npx next typegen && npx tsc --noEmit -p . && npx eslint . && npm test
```
Sanitizer builds (`ANSEKAI_FUZZ`, ThreadSanitizer, AddressSanitizer) and the fuzzers run in CI through `.github/scripts/backend-ci.sh e2e|tsan|asan|fuzz`. Some tests need a ScyllaDB, the e2e header in `backend/tests/e2e/__main__.py` says how to start the container. `E2E_NO_SCYLLA=1` runs the others without one.

## Code style

C++ follows the Google C++ Style Guide with the names of the project: `PascalCase` types, `snake_case` functions and variables, members with a trailing `_`, `k` + `PascalCase` constants, `PascalCase` values of an `enum class`, lowercase namespaces. The full table is in `me/STYLE.MD` of [Tsunagi](https://github.com/ansekaihq/Tsunagi) (Ansekai has no `me/` folder of its own). Headers include only what they need, the rest goes in the `.cpp`. Comments are plain English sentences that say why. The panel is TypeScript, `eslint` and `tsc` must pass; it runs on a Next.js with breaking changes, read `frontend/AGENTS.md` and `node_modules/next/dist/docs/` before writing code.

## How to add a feature

Put server code in the module under `backend/src/<module>` (header in `backend/include/ansekai/<module>`), a schema change is a new file in `backend/migrations` (never edit one that exists, use the next number), a new table also needs a line in `backend/src/office/tables.cpp` that says whose it is and what of it goes into the log of changes, a panel page goes under `frontend/src/app`. Add an end to end test in `backend/tests/e2e` for anything a player or a developer sees, with its name in a group of `groups.py`, a unit test next to it for pure logic. A POST route of the admin side also needs a line in the table of `backend/src/site/critical.cpp`, with words when it is critical, and the panel calls it with `useAdmin()`: the server doesn't start without the one, `npm test` fails without the other. Update the docs page in the Docs repo and the SDKs if the wire changes.

## Commit messages

past tense, lower case, `type: what was done`, with types like `feat`, `fix`, `docs`, `build`, `refactor`, `test`, `perf`, `ci`, `chore`. Example: `fix: closed sockets with queued operations through the ring`. Many commits tell the reason after a comma. Write the message in English. Commit your change in small steps, one idea in each commit.

## Pull request checklist

- [ ] It builds and the tests above pass (add a test for new behavior or a fix).
- [ ] The style rules above are followed, headers and files include only what they need.
- [ ] A line is added under `Unreleased` in the changelog.
- [ ] The guide page of the module you changed is updated (see below).
- [ ] No version number changed, no tag made.
- [ ] Security impact was thought through, see the [THREAT_MODEL.md](THREAT_MODEL.md).
- [ ] The commit messages follow the style above.

## Changelog

Every change adds one line under `## Unreleased` at the top of `CHANGELOG.md` (create that heading above the newest version if it is missing). Write it for a user: what changed and what they do about it, like `- Sync: a ball glued to the feet on the floor goes back to the server.` Start with the area (`Security:`, `Sync:`, `Docs:`...).

**Never bump a version or make a tag yourself.** Versions are raised by the maintainer, who merges the Unreleased lines into a new version section. Do not edit version numbers in `package.json`, `CMakeLists.txt` or similar files.

## The guide and how to update it

The reading guide of this repo is in `guide/`: an entry page ([guide/README.md](guide/README.md)), one folder per module under `guide/en/<module>/` with a Turkish twin under `guide/tr/<module>/`, and an `ARCHITECTURE.md` / `ARCHITECTURE.tr.md` next to the source of each module. When you change a module, change its guide page and its architecture file in the same pull request, in both languages if you can (say so in the pull request if you write only one). Keep the plain style: what it is, who uses it, where to look, what bites. Check that every relative link still points at a file: `python3 .github/scripts/check-links.py` from the repo root does it, and the Docs workflow runs it on every pull request. Link other repos (the SDKs, Tsunagi, Kura, Docs) by their GitHub address, a relative path to them breaks in CI.

## Security

The threat model is in [THREAT_MODEL.md](THREAT_MODEL.md). Report a security problem privately to the email in `SECURITY.md` of the Ansekai repo, not in a public issue.
