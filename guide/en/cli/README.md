# cli module: the `ansekai` command line tool

## What it is, in plain words

Ansekai is the game backend platform of this project. A game on Ansekai runs server code written in **Luau** (a small, fast scripting language). That code comes in three kinds:

- **plugin**: code that runs when something happens, for example a player call.
- **room template** (called `rooms` in this tool): the code and settings of a **room**, a live match space.
- **loop**: code that runs again and again at a tick rate, like a timer.

Normally people edit this code on the web **panel** (the admin site). The panel can also draw the same logic as a graph in **Kumi**, the visual scripting of Ansekai.

The `ansekai` CLI (folder `Ansekai/SDKs/cli`, npm package `ansekai`, version 1.0.0, MIT, Node 20 or newer, no dependencies) keeps the `.luau` files of a git repository and the code stored in a game the same:

- `ansekai push` sends your files to the game (and with `--publish` makes them live).
- `ansekai pull` writes the game's code into your files.
- `ansekai status` shows the differences.
- `ansekai init` makes `ansekai.json` from what the game already has.
- `ansekai whoami` shows which game and scopes your key has.

The login is a **deploy key**, a secret made on the Settings page of the game on the panel. It has **scopes** (permissions): `read`, `write`, `publish`. It is given only through the environment variable `ANSEKAI_DEPLOY_KEY`.

## Where it sits in the system

```
 developer / CI job
        |  runs `ansekai push` (key in ANSEKAI_DEPLOY_KEY)
        v
  bin/ansekai.mjs -> src/cli.mjs --(src/api.mjs, HTTPS + Bearer key)--> Ansekai site (main server)
        ^                                                                 /api/deploy/whoami
        |                                                                 /api/game/plugins, rooms, loops ...
  files in the git repository (ansekai.json + *.luau)
```

- Who calls it: a person in a terminal, or a CI job. Nothing else in the repository imports it.
- What it calls: only the HTTP API of the Ansekai site (the panel API). It does not talk to nodes or the database directly.
- It is a standalone Node program inside `SDKs/`, next to the game SDKs, and has no code shared with the server.

## Files and where to read about them

| File | What it holds | Details |
| --- | --- | --- |
| `bin/ansekai.mjs` | The executable entry, calls `main` and sets the exit code | [part-1](part-1.md#binansekaimjs--the-executable-entry) |
| `src/api.mjs` | `ApiError` and `Api`: HTTP client with the key, JSON in and out | [part-1](part-1.md#srcapimjs--http-client-with-the-deploy-key) |
| `src/kinds.mjs` | `kinds` and `kindNames`: the table of routes and settings for plugins, rooms, loops | [part-1](part-1.md#srckindsmjs--the-three-kinds-of-server-code-and-their-routes) |
| `src/config.mjs` | `readConfig`, `entriesOf`, `writeConfig`, `insideRepository`: reading and checking `ansekai.json` | [part-1](part-1.md#srcconfigmjs--reading-and-checking-ansekaijson) |
| `src/files.mjs` | `readInside`, `writeInside`: files of the repository, links looked at first | [part-1](part-1.md#srcfilesmjs--reading-and-writing-inside-the-repository) |
| `src/sites.mjs` | `knowsSite`, `rememberSite`: the sites a person named | [part-1](part-1.md#srcsitesmjs--the-sites-a-person-named) |
| `src/cli.mjs` | `parse`, the check of the site (`siteFor`), the commands and `main` | [part-1](part-1.md#srcclimjs--parsing-safety-checks-and-the-five-commands) |
| `test/cli.test.mjs` | End-to-end tests against a fake panel server | [part-1](part-1.md#testclitestmjs--end-to-end-tests-with-a-fake-panel) |
| `package.json` | Name, version, `bin`, `files` (only `bin` and `src` are published), `npm test` | [part-1](part-1.md#settings-constants-and-limits) |

The whole module is in one part file: [part-1.md](part-1.md). Its sections "Settings, constants and limits", "Things that bite" and "How to change it" are the quickest summary. The architecture is in [ARCHITECTURE.md](../../../SDKs/cli/ARCHITECTURE.md).

## Key concepts

- **`ansekai.json`**: the config in the repository. It lists entries: a name and a file (plus settings for rooms and loops). It may also hold `url` and `game`.
- **kind**: plugins, rooms or loops. `src/kinds.mjs` hides the small differences of the panel API per kind.
- **entry**: one name in `ansekai.json`, turned into `{kind, name, file, settings}` by `entriesOf`.
- **plan then work**: `push` first reads and checks everything, and only then sends changes.
- **Kumi graph guard**: if an item is drawn in Kumi, `push` refuses unless `--replace-graph` is given, because pushing code deletes the graph.
- **key and site safety**: the key goes only to a site you named, now or once before; the repository file cannot redirect it. In CI, where `CI` is set, it must be named every time.
- **inside the repository**: file paths in `ansekai.json` must stay inside the repository, also through symlinks; a link that leads nowhere is refused too.
- **exit codes**: 0 ok, 1 problem, 2 no command.

## Reading order for a newcomer

1. This README, then the first two sections of [part-1.md](part-1.md) ("What this part is", "How it works from start to finish").
2. `src/kinds.mjs` and `src/config.mjs` (small, show what the config means).
3. `src/api.mjs`, then the helpers in `src/cli.mjs` (`parse`, `siteFor`, `connect`, `needs`).
4. The commands `status`, `push`, `pull`, `init`.
5. `test/cli.test.mjs`: shows real examples of every behavior.
6. [ARCHITECTURE.md](../../../SDKs/cli/ARCHITECTURE.md) for flows, failures, security and recipes.
