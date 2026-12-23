# ARCHITECTURE of the `ansekai` CLI

Turkish version: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md). Module index: [guide/en/cli/README.md](../../guide/en/cli/README.md). Every function is described in [guide/en/cli/part-1.md](../../guide/en/cli/part-1.md).

## What it is

A small Node program (Node 20+, ES modules, no dependencies) that keeps the Luau code of a git repository and the code stored in an Ansekai game the same. Ansekai is the game backend platform; the **panel** is its admin site; a **deploy key** is a secret with scopes `read`, `write`, `publish`, made on the Settings page of a game. Code comes as three **kinds**: plugins, room templates (`rooms`), loops. **Kumi** is the visual scripting; an item drawn in Kumi has a `graph`.

## The parts and how they talk

```
bin/ansekai.mjs   main(argv, {env, cwd, out, err}) -> process.exitCode
      |
      v
src/cli.mjs       parse, safety helpers, commands (init status push pull whoami), explain, main
   |        |             |
   |        |             +--> src/kinds.mjs   kinds{plugins,rooms,loops}, kindNames   (pure data)
   |        +----------------> src/config.mjs readConfig, entriesOf, writeConfig, insideRepository
   |        +----------------> src/files.mjs  readInside, writeInside                 (also used by config.mjs)
   |        +----------------> src/sites.mjs  knowsSite, rememberSite                 (a file of the person)
   +-------------------------> src/api.mjs    Api.call/get/post, ApiError             (fetch)
```

- `bin/ansekai.mjs` only wires the process (env, cwd, stdout, stderr, a yes or no question at a terminal) to `main`.
- `src/cli.mjs` holds all logic. It never touches `process` directly: everything comes through the `io` object, which is why tests can call `main` with fake output.
- `src/kinds.mjs` is data only. It hides how the panel names the same thing differently per kind, so `cli.mjs` has no per-kind branches.
- `src/config.mjs` knows the file format of `ansekai.json` and the "stay inside the repository" text check.
- `src/files.mjs` is the only place that reads and writes files of the repository, it looks at every link on the way first.
- `src/sites.mjs` keeps the sites a person named, outside of the repository.
- `src/api.mjs` knows HTTP, the key header and JSON; it turns every failure into `ApiError`.

## Main data flows

### push

```
ansekai push [names] [--publish] [--dry-run] [--replace-graph]
  readConfig -> entriesOf -> pick(names)
  connect: key from env, siteFor, GET /api/deploy/whoami, game id check
  needs(read, write [, publish])
  PLAN (nothing changed yet), for each entry, kinds in order:
      readLocal(file)            missing file -> Stop for the whole push
      remoteOf(kind)  (map name -> listed item)
      detailOf(kind,id)          source, graph, savedIsLive
      action = create | save | none ;  publish flag
  any item with a graph and no --replace-graph -> Stop (list of items)
  WORK, for each step:
      create: POST kind.create {gameId,name,source,...settings}
      save:   POST kind.save   {gameId,idField,source,...settings minus createOnly, graph:null if it had one}
      publish:POST kind.publish
      ApiError -> printed via explain, next step; return 1 at the end
```

### pull

```
readConfig -> connect -> needs(read)
--all: every game item not in config gets server/<kind>/<name>.luau, writeConfig
for each picked entry: not on game -> note; same text -> skip;
   differs and no --force -> skip (exit 1); else writeInside (source only, never the graph)
```

### init and status and whoami

`init` connects without a config (the site must come from `--url` or `ANSEKAI_URL`), builds the config from the game's lists, writes it, then runs `pull`. `status` compares each entry and prints one line per entry plus a line per item only on the game. `whoami` prints game, game id, key name and scopes; it works even with no config.

## State and where it lives

- One small file is kept between runs, the sites the person named: `sites.json` in `$XDG_CONFIG_HOME/ansekai`, `%APPDATA%\ansekai` or `~/.config/ansekai`. No key in it. No database, no cache, no lock file.
- The repository holds `ansekai.json` and the `.luau` files: the CLI's other persistent input and output (`writeConfig` by `init` and `pull --all`, `writeInside` by `pull`).
- The key lives only in the environment variable `ANSEKAI_DEPLOY_KEY` and in memory inside `Api`. It is never written to a file or printed.
- The real state (code, versions, live version) lives on the game, behind the panel API.
- In memory during a run: the parsed config, the entries, a `Map` per kind of listed items, and the plan of `push`.

## Threads and locks

Single-threaded Node. Calls are `await`ed one after another (`for` loops, no `Promise.all`), so there are no locks and no concurrent writes to the game. The price is speed: `status` and `push` load the detail of each existing item one by one. Nothing guards against two CLI runs (or the panel) changing the same item at the same time (the later write wins; the server decides).

## How it fails and recovers

- Expected problems throw `Stop` (cli.mjs, private), `ConfigError` (config.mjs) or `FileError` (files.mjs); `main` prints the sentence and returns 1. No stack trace.
- `ApiError` (status 0 `unreachable`, `not_json`, server `error` code, or `status_<n>`) is turned into one sentence by `explain`. A 404 is explained as a likely missing scope, because the panel hides routes the key may not use. `code_error` shows the game's own message (for example a Luau syntax error on publish).
- Unexpected errors (bugs, `EACCES`) are rethrown and crash with a stack.
- `push` plans everything before the first write, but writes are not a transaction. If step 2 fails, step 1 stays saved; the failure is printed, later steps still run, the exit code is 1. A failed create skips its publish. Recovery: fix the cause and run `push` again; it only sends what still differs, and `--publish` only publishes changed or saved-but-not-live items, so reruns do not make new versions.
- No retry and no timeout in `Api.call` (unclear: a hanging server hangs the CLI).
- A failed save by a Kumi graph is avoided by the guard; a graph removed with `--replace-graph` cannot be restored by this tool.
- `pull` never overwrites a local file that differs unless `--force`; skipped files make exit code 1.

## Security boundaries

What it trusts: the person running it, the environment variable with the key, and the site they name.

What it checks:
- **Where the key goes** (`siteFor`): `--url` or `ANSEKAI_URL` is the named site; if `ansekai.json` has a `url` with a different origin, stop. In CI (env `CI` set) a url only from the file is refused, because a pull request could edit the file and steal the key. Elsewhere such a url is enough only for a site the person named before; for another one a person at a terminal is asked, a script stops. HTTPS is required, except plain HTTP for `localhost`, `127.0.0.1`, `[::1]`.
- **Whose key it is** (`connect`): `/api/deploy/whoami` first; if `config.game` differs from the key's game id, stop.
- **Scopes** (`needs`): checked before any call that needs them.
- **Paths** (`insideRepository`, `src/files.mjs`): the config is untrusted (pull requests). Absolute paths (also Windows style), NUL, and `..` escapes are refused as text; every link on the way of a path is followed before anything is opened, one that leads outside or nowhere is refused on read and write, `ansekai.json` itself included.
- **Setting names** (`entriesOf`): only keys allowed per kind; values are passed through and the server validates them.
- **Kumi graphs**: not overwritten without `--replace-graph`.

What it does not check: values of settings, size of files, the Luau itself (the game does that on publish), certificate pinning.

## Performance limits

One HTTP call per list per kind, one detail call per existing entry (and per game item for `status` output), one or two POST calls per changed entry, all sequential. Fine for tens of items, slow for hundreds. No concurrency, no caching, no pagination handling (unclear: whether the panel lists are paginated).

## How it is tested

`test/cli.test.mjs`, run with `npm test` (`node --test "test/*.test.mjs"`). A real HTTP server on `127.0.0.1` with a random port plays the panel (accepts only key `ansekai_dk_good`, records calls in `state.calls`, makes `syntax error` fail on publish). Tests: init, push/publish flow, Kumi graph guard, error sentences, pull with `--force` and `--all`, paths and symlinks, key-to-site rules, sites named before. Tests share one `state` and depend on order (unclear: not isolated).

## How to add or change

1. **New command**: write `async function name(io, flags, names)` in `src/cli.mjs`, using `readConfig`, `entriesOf`, `connect`, `needs`, `remoteOf`, `detailOf`; add a `case` in `main`; add a line to `usage`; add a test with `run(cwd, ["name"])`. Return 0 or 1, throw `Stop` for expected problems.
2. **New flag**: add a `case` in `parse` and a field in `flags`, document it in `usage`, use `flags.<name>`.
3. **New setting of a room template or loop**: append the key to `settings` in `src/kinds.mjs` (and to `createOnly` if a save must keep the live value). Check that the panel routes accept it and that the list answer shows it, otherwise `changedSettings` always sees a change.
4. **New kind**: add an entry with all fields to `kinds`; add its group to the hand-built object in `init`; add routes to the fake server in the test.
5. **Change site rules**: edit only `siteFor`, keep both key-to-site tests green.
6. **Release**: bump `version` in `package.json` and add a CHANGELOG line where the repository keeps one; only `bin` and `src` are published.
