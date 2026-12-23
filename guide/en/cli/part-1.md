# cli — part 1: the `ansekai` command line tool (bin, src, test)

## What this part is

Ansekai is the game backend platform of this project. A game on Ansekai has server code written in Luau (a small, fast scripting language). That code comes in three kinds: **plugins** (code that runs when something happens, for example a player call), **room templates** (the code and settings of a room, a live match space; "rooms" in this tool), and **loops** (code that runs again and again at a tick rate, like a timer). People normally edit this code on the web panel (the admin site of Ansekai). The panel also lets people draw the same logic in **Kumi**, the visual (graph) scripting of Ansekai.

The `ansekai` CLI (folder `Ansekai/SDKs/cli`, npm package `ansekai`, version 1.0.0, MIT, Node 20 or newer, no dependencies) keeps the Luau files of a git repository and the code stored in a game the same. You write `.luau` files in your repository, run `ansekai push`, and the game gets the code. `ansekai pull` does the opposite. `status` shows the differences. A **deploy key** (a secret made on the Settings page of the game on the panel, with scopes `read`, `write`, `publish`) is the login of the tool. A **scope** is one permission of a key.

Six small source files plus a test: `bin/ansekai.mjs` starts it, `src/cli.mjs` holds all commands, `src/api.mjs` is the HTTP client, `src/config.mjs` reads and checks `ansekai.json`, `src/files.mjs` reads and writes inside the repository, `src/sites.mjs` remembers the sites a person named, `src/kinds.mjs` describes the three kinds and their URLs. `test/cli.test.mjs` runs the whole CLI against a fake panel server in memory.

## How it works from start to finish

```
bin/ansekai.mjs
   main(argv, {env, cwd, out, err, confirm}) (src/cli.mjs)
      parse(argv) -> {command, flags, names}
      command -> init | status | push | pull | whoami
          readConfig(cwd) + entriesOf(config)     (src/config.mjs)  what the repo says
          connect(): key from env, siteFor(), GET /api/deploy/whoami, game check
          needs(): scope check
          remoteOf()/detailOf() via Api             (src/api.mjs, kinds.mjs)  what the game has
          compare local file vs remote source
          push: POST create / save / publish    pull: write files
      return exit code (0 ok, 1 problem, 2 no command)
```

Example of a push: `ansekai.json` says `{"plugins": {"profile": "server/profile.luau"}}`. `push` reads the file, asks the game for the list of plugins, finds `profile`, loads its detail, sees the source differs, plans "save", then POSTs `/api/game/plugins/save`. With `--publish` it then POSTs `/api/game/plugins/publish` so the saved code becomes live. Everything is checked (all files exist, no Kumi graph would be lost) before the first change is sent.

The key comes only from the environment variable `ANSEKAI_DEPLOY_KEY`, never from a repository file. The site address comes from `--url`, `ANSEKAI_URL` or the `url` field of `ansekai.json`, with safety rules (see "Things that bite").

## Files

### `bin/ansekai.mjs` — the executable entry

A short script with a `node` shebang (this is the `bin` of `package.json`). It imports `main` from `../src/cli.mjs` and sets `process.exitCode` to what `main` returns, passing `process.argv.slice(2)` and an `io` object: `env` (process.env), `cwd`, `out` (stdout), `err` (stderr), `confirm`. Using `exitCode` instead of `process.exit` lets pending output flush. It uses top-level `await`. Note `io.fetch` is not passed here, so `Api` falls back to `globalThis.fetch`.

#### `confirm(question)`
Asks a yes or no on stderr and reads the answer from stdin, true for `y` or `yes`. Without a terminal on both it is false at once: a script gets no question and no yes.

### `src/api.mjs` — HTTP client with the deploy key

Every call carries `Authorization: Bearer <key>` and every answer is JSON.

#### `class ApiError extends Error`
An error for a failed call. Constructor `(status, code, body)`; the message is `code`. Fields: `status` (HTTP status, `0` if the network failed), `code` (a short word such as `unreachable`, `not_json`, the server's `error` field, or `status_<n>`), `body` (the parsed JSON answer, or a small object). Thrown by `Api.call`; caught in `main`, in `connect` (for 401) and in the `push` loop. Who uses `.body`: `explain` reads `body.message`.

#### `class Api`
Constructor `(url, key, fetchImpl = globalThis.fetch)`. It strips trailing slashes from `url`. `fetchImpl` can be replaced (the CLI passes `io.fetch`, which is undefined in normal runs, so the default applies; the tests rely on the real fetch and a real local HTTP server).

#### `Api.call(method, path, body)`
Sends the request to `url + path`. Adds `Content-Type: application/json` and a JSON body only when `body` is given (so a falsy body means no body). Steps and errors:
- network failure (`fetch` throws) becomes `ApiError(0, "unreachable", {message})`, where message is `error.cause?.message ?? error.message`;
- the answer text is read; empty text means `{}`; text that is not JSON becomes `ApiError(status, "not_json", {text: first 200 chars})`;
- a non-2xx status becomes `ApiError(status, answer.error ?? "status_<n>", answer)`;
- otherwise the parsed answer is returned.
Side effect: network only. No retries, no timeout (unclear: no timeout is set; a hanging server would hang the CLI).

#### `Api.get(path)` and `Api.post(path, body)`
Shortcuts for `call("GET", path)` and `call("POST", path, body)`.

### `src/kinds.mjs` — the three kinds of server code and their routes

The panel names the same things a little differently per kind (for example the room template list answers with `templates`, not `rooms`). This file is the one table that hides that, so `cli.mjs` has no per-kind branches.

#### `kinds` (exported constant)
An object with keys `plugins`, `rooms`, `loops`. Each kind has:
- `label`: the word used in messages (`plugin`, `room template`, `loop`).
- `list(game)`: URL path of the list call.
- `listed(answer)`: picks the array out of the list answer.
- `detail(game, id)`: URL path of one item.
- `detailed(answer)`: picks the item out of the detail answer.
- `idField`: name of the id in POST bodies (`pluginId`, `templateId`, `loopId`).
- `create`, `save`, `publish`: POST paths.
- `settings`: the extra keys an `ansekai.json` entry may have for this kind.
- `createOnly`: settings only used when making a new item, a save keeps the live value.

Concrete values are in the table below. Plugins have no settings ("a plugin has its settings on its module, the panel changes them"; a module is a unit of a game that groups features). Loops allow `tickRate`, but it is `createOnly` because the rate of a running loop is changed on the panel.

#### `kindNames` (exported constant)
`Object.keys(kinds)`, which is `["plugins", "rooms", "loops"]` in that order. The order decides the order of output in `status`, `push`, `pull`.

### `src/config.mjs` — reading and checking `ansekai.json`

`ansekai.json` (in the working directory) looks like:
```
{ "url": "https://...", "game": "<game id>",
  "plugins": { "profile": "server/plugins/profile.luau" },
  "rooms":   { "arena": { "file": "server/rooms/arena.luau", "maxPlayers": 8 } },
  "loops":   { "spawner": { "file": "server/loops/spawner.luau", "tickRate": 10 } } }
```
An entry is a path string, or an object with `file` plus the settings of its kind.

#### `configName` (constant)
`"ansekai.json"`.

#### `class ConfigError extends Error`
A problem with the config file, told as a sentence. `main` prints its message and returns 1.

#### `insideRepository(file)`
Returns true only if `file` is a relative path that stays inside the repository. False if: absolute on POSIX or Windows (`win32.isAbsolute`, so `C:\...` is caught on Linux too), contains a NUL character, or after `normalize` equals `..` or starts with `../` or `..\`. Why: anyone can open a pull request that edits `ansekai.json`; a path like `../../.ssh/id_ed25519` would make a push send a secret to the game and a pull overwrite it. Called by `entriesOf`. Limit: it is a text check only; links (symlinks) are handled later by `src/files.mjs`.

#### `readConfig(cwd)`
Reads and parses `cwd/ansekai.json`. Throws `ConfigError` if the file cannot be read ("No ansekai.json here. Run "ansekai init"..."), if it is not JSON, or if it is not a plain object (arrays and null rejected). Returns the object. Called by `status`, `push`, `pull`, `init`, `whoami` (where a failure is turned into `null` with `.catch`).

#### `entriesOf(config)`
Turns the config into one flat list of `{kind, name, file, settings}` in the order of `kindNames`. For each kind: the group (missing means `{}`) must be an object, not an array. Each value is a string (becomes `{file}`) or an object; it needs a non-empty string `file`; the file must pass `insideRepository`; every other key must be in `kinds[kind].settings`, else `ConfigError` like `a plugin takes none`. Setting values are copied unchecked (no type or range check; the server decides). Does not touch files or network.

Edge cases: a group that is a string or number throws `ConfigError`. A group that is `null` is read as empty, because `config[kind] ?? {}` replaces `null` too. An entry value that is `null` or has no file throws "needs a file".

#### `writeConfig(cwd, config)`
Writes the object as JSON with 2 spaces and a trailing newline to `cwd/ansekai.json`, through `writeInside`. Called by `init` and by `pull --all`. Overwrites without asking.

### `src/files.mjs` — reading and writing inside the repository

A pull request can bring any path and any link, so what the CLI reads and writes is looked at first.

#### `class FileError extends Error`
A path that leads where it must not, told as a sentence. `main` prints its message and returns 1.

#### `placeOf(cwd, file)`
Private. Returns where a path of the repository really is, or `null` when nothing is there yet. It walks the path part by part with `lstat`: a link is followed with `realpath`, one that leads nowhere throws `FileError("<file> goes through a link that leads nowhere")`, and every place on the way must be inside `cwd`, else `FileError("<file> leads outside of the repository")`. Why a link that leads nowhere is refused: it looks like a missing file, but a write through it would make a file at its end.

#### `readInside(cwd, file)`
The text of the file, or `null` when it isn't there. Used by `readLocal`.

#### `writeInside(cwd, file, text)`
Writes to the place `placeOf` found. When nothing is there it makes the missing folders and then a new file with the flag `wx`, which follows no link. Used by `pull` and `writeConfig`.

### `src/sites.mjs` — the sites a person named

`ansekai.json` comes with the repository, so its `url` alone doesn't decide where the key goes. The sites somebody named with `--url` or `ANSEKAI_URL`, or said yes to, are kept in a file of that person: `$XDG_CONFIG_HOME/ansekai/sites.json`, on Windows in `%APPDATA%`, else `~/.config/ansekai/sites.json`. It holds `{"sites": ["https://ansekai.dev"]}`, no key.

#### `knowsSite(env, origin)`
Whether the origin is in the file. A file that is missing or broken holds no sites.

#### `rememberSite(env, origin)`
Adds the origin to the file. A home that can't be written to is no error, the site then has to be named again.

### `src/cli.mjs` — parsing, safety checks and the five commands

#### `usage` (constant)
The help text: commands `init`, `status`, `push [names]` (`--publish`, `--dry-run`, `--replace-graph`), `pull [names]` (`--all`, `--force`), `whoami`, option `--url <site>`, and the note that the key comes from `ANSEKAI_DEPLOY_KEY`.

#### `class Stop extends Error`
Private. "A problem told in a sentence, no stack". Thrown for any expected failure; `main` prints it and returns 1.

#### `parse(argv)`
Takes the argument list. The first item is always the command (even if it looks like a flag); the rest are scanned. Flags: `--publish`, `--dry-run`, `--replace-graph`, `--force`, `--all`, `--url <value>` (takes the next argument; if missing, `url` is `undefined`), `--help`/`-h`. Any other word starting with `--` throws `Stop("Unknown option ...")` plus usage. Everything else is a `name` (an entry name to limit the command to). Note a single-dash word other than `-h` is treated as a name. Returns `{command, flags, names}`. Flags are accepted for every command even where meaningless.

#### `same(first, second)`
Compares two texts after turning `\r\n` into `\n`. Why: Windows line endings must not make a file look changed.

#### `readLocal(cwd, file)`
Returns the file text with `\r\n` turned to `\n`, or `null` if the file does not exist (`readInside`). Used by `status`, `push`, `pull`.

#### `isLocal(url)`
Whether the host of a url is this machine: `localhost`, `127.0.0.1` or `[::1]`.

#### `siteFor(io, flags, config)`
Decides which site the key goes to. Rules, in order:
1. `named` = `--url` or env `ANSEKAI_URL`; `written` = `config.url`.
2. Both present and their origins differ: stop ("The key only goes to the site you name").
3. Not named, a url written in the file, and env `CI` set: stop ("In CI set ANSEKAI_URL next to the key"). Why: a pull request could change the file's url and steal the key in CI.
4. No url anywhere: stop.
5. The url must be HTTPS, or HTTP only for `localhost`, `127.0.0.1`, `[::1]`.
6. Only the file names it, it isn't this machine and the person never named it before (`knowsSite`): ask with `io.confirm`, and stop without a yes ("The key didn't go to ..."). Why: a pull request could change the file's url, and whoever runs the CLI on that branch would send the key there.
Returns the url string as given. Async, because of rule 6. Inner helper `origin(address)` returns `new URL(address).origin` or stops with "isn't the address of a site". Called by `connect`.

#### `connect(io, flags, config)`
Builds the context every command uses. Needs `ANSEKAI_DEPLOY_KEY` (else Stop). Calls `siteFor`, creates `Api(url, key, io.fetch)`, then GETs `/api/deploy/whoami`. A 401 becomes "The key isn't one of <url>, or it was deleted"; other errors pass up. A site that knows the key is kept with `rememberSite`, except this machine and in CI: it was named or confirmed to get here, from now on the file may name it alone. If `config.game` is set and differs from the `gameId` the key belongs to, it stops (protects against a key of another game). Returns `{api, who, game, url}`. `who` has `game` (name), `gameId`, `key` (the key's name) and `scopes`. This is the first network call of every command, so a bad key stops before anything else.

#### `needs(context, scope, what)`
Stops with "The key "<name>" can't <what>. Give it <scope> on the Settings page of the game." if the scope is not in `who.scopes`.

#### `remoteOf(context, kind)`
GETs the list of the kind and returns a `Map` from item name to the listed item (`id`, `name`, `liveVersion`, and settings like `tickRate` if the server lists them).

#### `detailOf(context, kind, id)`
GETs one item and returns the detail object (expected fields: `source`, `graph`, `savedIsLive`).

#### `changedSettings(entry, item)`
Returns the settings written in `ansekai.json` that differ from the game's value (`item?.[key] !== value`), skipping `createOnly` keys. Note it compares with strict `!==` on the list item, so a setting the list does not show would always count as changed (unclear: whether the real panel lists every setting; the test server lists only `tickRate`).

#### `pick(entries, names)`
If `names` is empty, returns all entries. Else stops if any name is not in the entries ("X isn't in ansekai.json"), and returns the entries whose name is in `names` (a name matches across kinds: a plugin and a loop with the same name are both picked).

#### `title(entry)`
`"<label> <name>"`, such as `plugin profile`, used in all messages.

#### `whoami(io, flags)`
Reads the config if it exists (errors ignored), connects, and prints `<game> (<gameId>) on <url>` and `key "<name>": <scopes>`. Returns 0. Needs no scope.

#### `status(io, flags)`
Needs the config and scope `read`. For each kind it gets the remote list, and for each entry in the config prints one line:
- `<file> is missing` when the local file does not exist;
- `new, push makes it` when the game has no item of that name;
- `changed here` when the text differs or a non-createOnly setting differs;
- `saved, not live` when text is equal but `detail.savedIsLive` is false;
- `live`.
Adds ` (drawn in Kumi)` if the detail has a graph. Then prints one line per game item not in the config: `only on the game, pull --all brings it`. Returns 0 always (differences are not an error). It loads the detail of each existing item one by one (many calls for large games).

#### `push(io, flags, names)`
Needs the config, scopes `read` and `write` (`publish` too with `--publish`). Phase 1, planning (no changes): for every picked entry, read the local file (missing means Stop for the whole push), find the remote item, load its detail, remember if it is drawn in Kumi, compute `changedSettings`. Action: `create` if the game has no such item; `save` if the text differs, a setting changed or the item has a graph; else `none`. `publish` is true when `--publish` is given and (action is not none, or the saved code is not live yet).
If any item has a graph and `--replace-graph` is not set, Stop with the list ("Pushing code makes it code and the graph goes"). Phase 2, work: if nothing to do, prints "Everything is saved and live." (with `--publish`) or "Everything is saved. --publish puts it live." and returns 0. With `--dry-run`, prints `would make/save [and publish] <title>` per step and nothing is sent. Otherwise per step:
- create: POST `create` with `{gameId, name, source, ...settings}` (the id of the answer is used for publish), prints `made ...`;
- save: POST `save` with `{gameId, <idField>: id, source, ...settings (createOnly removed), graph: null if it had one}`, prints `saved ...`;
- publish: POST `publish`, prints `published ...` plus `, version N` when the answer has `liveVersion`.
An `ApiError` on one step is printed to stderr via `explain` and the loop goes on with the next step; any other error propagates. Returns 1 if any step failed, else 0. A failed create means its publish is not tried (same try block). Not atomic: some items may be saved and others not.
Note: the `--dry-run` does look at the game (reads), only skips writes. Dry-run with a graph still stops, unless `--replace-graph`.

#### `pull(io, flags, names)`
Needs the config and `read`. With `--all`, every game item not in the config is added with the file `server/<kind>/<name>.luau` (the config is rewritten and "added what the game has to ansekai.json" printed). Then for each kind and picked entry: if the game has no item, prints "not on the game yet, push makes it"; if the local file equals the game's source, skips; if it exists with different text and no `--force`, counts it as skipped and prints to stderr "has changes here, --force writes over them"; otherwise writes the file (and says ", it is drawn in Kumi on the panel" if there is a graph; the Kumi graph itself is not pulled, only the source Luau). Returns 1 if any file was skipped, else 0. `pick` is applied to the entries after `--all` added new ones, so `pull --all newname` works. Note: `pull` mutates the `config` object (`??=` makes empty groups), which is only written when something was added.

#### `init(io, flags)`
Stops if `ansekai.json` exists and `--force` is not given ("already here, pull --all adds what the game has"). Connects without a config (so `--url` or `ANSEKAI_URL` is needed), needs `read`, builds `{url, game, plugins, rooms, loops}` with every game item mapped to `server/<kind>/<name>.luau`, writes it, prints "made ansekai.json for <game>", then runs `pull` with `all: false` (but other flags such as `--force` kept) to write all the files. The `url` written is the one used now. Returns the exit code of `pull`.

#### `explain(error, url)`
Turns an `ApiError` into one sentence: `unreachable` becomes "can't reach <url>: <message>"; `code_error` (the game refused the Luau, for example a syntax error on publish) shows the server's `message`; status 404 becomes "the game said <code>, the key may lack the scope for it" (the panel hides routes the key has no scope for by answering 404); anything else is "the game answered <status> <code>". Called by `push` and `main`.

#### `main(argv, io)` (exported)
The only export. Parses, prints usage and returns 2 when there is no command, returns 0 when `--help` or `-h` comes after the command (`ansekai push --help`) or when the command is the word `help`. Note: the first argument is always taken as the command, so `ansekai --help` and `ansekai -h` alone are "Unknown command" (return 1). Dispatches to `init`, `status`, `push`, `pull`, `whoami`; unknown command is a Stop with usage. Catches `Stop`, `ConfigError` and `FileError` (prints the message, returns 1) and `ApiError` (prints `explain`, returns 1; the url shown is `--url` or the words "the site"). Other errors (bugs, file system errors such as EACCES) are rethrown. Called by `bin/ansekai.mjs` and by every test. The `io` object may carry a `fetch` to replace the real one (only a test sets it) and a `confirm` that asks the person; without one the answer is no.

### `test/cli.test.mjs` — end-to-end tests with a fake panel

Uses `node:test` (run with `npm test`, which is `node --test "test/*.test.mjs"`). No mocks of `cli.mjs`: a real HTTP server on `127.0.0.1` with a random port plays the panel.

#### Test helpers
- `game`, `state`, `keyOf`: a fixed game id, the memory (`scopes`, `items` per kind, `calls` log) and the id field name per kind.
- `item(kind, name, source, extra)`: adds an item (`id` = `<kind>-<name>`, `live: null`, `versions: 0`, `graph: null`).
- `view(thing)`: the list shape: `id`, `name`, `liveVersion` (or null), `tickRate` if any.
- `before`: starts the fake server. It accepts only the key `ansekai_dk_good` (else 401 for whoami and 404 elsewhere, like the real panel hiding routes), records `METHOD path` in `state.calls`, answers `/api/deploy/whoami`, list, detail (with `savedIsLive` = live equals source), and create / save / publish. A source containing `syntax error` makes publish answer 400 `code_error`.
- `home`: a temp folder given as `XDG_CONFIG_HOME`, so the tests never touch the sites of who runs them.
- `after`: closes the server and removes `home`.
- `folder()`: makes a temp directory and removes it after the tests.
- `run(cwd, args, key, env, rest)`: calls `main` with captured output, `rest` goes into `io` (`fetch`, `confirm`); returns `{code, out, err}`. An empty key means no key set.

#### Tests
- "init writes ansekai.json and the code the game has": init makes the exact config and the files; a second init says "already here".
- "push saves what changed, makes what is new, and publish puts it live once": dry run prints `would ...` and changes nothing; push saves and makes (Windows line endings are turned to `\n`; a new loop takes its `tickRate`); status shows "saved, not live"; `push --publish` publishes (version 1); a second one says "Everything is saved and live." (no new version); status shows `live`.
- "a graph of Kumi is never pushed over without asking": push is refused (code 1, source unchanged); `--replace-graph` pushes and clears the graph.
- "errors are sentences": no key, wrong key ("isn't one of"), unknown name, missing file, bad Luau on publish (`plugin broken: [string "broken"]:1: syntax error`), missing `write` scope, wrong game id in the config, a setting a plugin does not take.
- "pull keeps changes here unless forced and adds what the game has with --all": exit 1 and file untouched without `--force`; with `--force --all` the file is overwritten, the config gets the loop `weather`, and its file is written.
- "a file stays inside the repository, by a path or by a link": `../secret`, `/etc/passwd`, `server/../../secret`, `C:\Windows\win.ini` are refused; a symlink to a file outside is refused and the outside file is not changed.
- "pull and init write through no link that leaves the repository or leads nowhere": a link without a target, a folder on the way that is one, a folder outside and `ansekai.json` itself as a link are refused and nothing is made outside; a link that stays inside and missing folders work.
- "ansekai.json alone sends the key only to a site the person named before": without a yes no request is made; after `--url` once, or a yes, the file is enough; another url in the file is asked about again.
- "the key goes only to the site the person named, over HTTPS": conflicting urls and CI without `ANSEKAI_URL` stop before any request (`state.calls` stays empty); plain `http://` to a non-local host is refused; naming the same url in CI works.

Note: tests share one `state` and run in order; later tests rely on items made by earlier ones (for example `profile` plugin made in the init test, and the `weather` loop) so reordering or running one alone can fail (unclear: they are written in order and not isolated).

## Settings, constants and limits

| Name | Value | Meaning |
| --- | --- | --- |
| `ANSEKAI_DEPLOY_KEY` | env var | The deploy key, required by every command. |
| `ANSEKAI_URL` | env var | The site; needed in CI, and once elsewhere (or `--url`). |
| `sites.json` | in `$XDG_CONFIG_HOME/ansekai`, `%APPDATA%\ansekai` or `~/.config/ansekai` | The sites the person named. |
| `CI` | env var | If set, the url of `ansekai.json` alone is refused. |
| `--url` | flag | The site; must match `ansekai.json` url origin if both exist. |
| `configName` | `ansekai.json` | Config file in the working directory. |
| plugins settings | none | Entry may only have `file`. |
| rooms settings | `tickRate`, `maxPlayers`, `emptyClose`, `lifetime`, `matchSize`, `matchWait`, `playersOpen` | Allowed keys on a room template entry (values are passed through; meaning is on the panel, not checked here). |
| loops settings | `tickRate` (createOnly) | Used when a loop is made, ignored on save. |
| Pulled file path | `server/<kind>/<name>.luau` | Where `init` and `pull --all` put files. |
| Routes | `/api/deploy/whoami`; `/api/game/plugins`, `/plugin`, `/plugins/create|save|publish`; `/api/game/rooms`, `/room-template`, `/rooms/templates/create|save|publish`; `/api/game/loops`, `/loop`, `/loops/create|save|publish` | The panel API used. |
| Exit codes | 0 ok; 1 problem or some step failed; 2 no command | Return of `main`. |
| `not_json` text | first 200 characters | Kept in the error body. |
| Scopes | `read`, `write`, `publish` | `status`/`pull`/`init` need read; `push` needs read+write; `--publish` also publish. |

## Things that bite

- Never let the repository decide where the key goes: with `CI` set you must set `ANSEKAI_URL`, elsewhere the site must have been named once. A script that runs outside CI without a terminal needs `ANSEKAI_URL` or `--url` the first time. If `ANSEKAI_URL` and the file's url have different origins, the tool refuses.
- Plain HTTP works only for `localhost`, `127.0.0.1`, `[::1]`.
- The key is checked first (`/api/deploy/whoami`), then the game id of the key against `game` in the config.
- A Kumi-drawn item blocks the whole push unless `--replace-graph`; then the graph is deleted (`graph: null` in the save) and cannot be restored by this tool. `pull` writes only the generated Luau source, never the graph.
- Planning is complete before the first write, but the writes are not a transaction: if item 2 fails, item 1 stays saved. Exit code is then 1.
- `push` with `--publish` publishes only items that changed or that are saved-but-not-live, so repeated runs do not make new versions.
- A publish can fail with `code_error` (bad Luau); the save before it stays. The message is the game's own.
- A 404 from the game often means a missing scope (routes are hidden), as `explain` says.
- Setting names are matched per kind: a name in `names` picks entries of all kinds with that name.
- Line endings: files are compared and sent with `\n`; a pushed Windows file arrives with `\n`.
- Read and write files of the repository only through `src/files.mjs`: a missing file and a link that leads nowhere look the same to `readFile`.
- `createOnly` settings (loop `tickRate`) are never changed by a push once the loop exists; changing the rate is done on the panel.
- `package.json` publishes only `bin` and `src`; tests are not shipped.
- Tests share state and depend on order.

## How to change it

1. **Add a new command** (for example `diff`): write an `async function diff(io, flags, names)` in `src/cli.mjs` using `readConfig`, `entriesOf`, `connect`, `needs`, `remoteOf`, `detailOf`; add a `case "diff":` to the `switch` in `main`; add a line to `usage`; add a test in `test/cli.test.mjs` with `run(cwd, ["diff"])`. Return 0 or 1. Throw `Stop` for expected problems.
2. **Add a new flag**: add a field to `flags` and a `case` in `parse` (`src/cli.mjs`), add it to `usage`, then use `flags.<name>` in the command.
3. **Add a new setting to a room template or loop**: append the key to `settings` of that kind in `src/kinds.mjs` (and to `createOnly` if a save must not change it). Check that the panel's create/save routes accept it and, for correct `status`/`push` comparison, that the list answer includes the field (see `changedSettings`). Add a test case.
4. **Add a new kind of code** (a fourth one): add an entry to `kinds` in `src/kinds.mjs` with all fields (`label`, `list`, `listed`, `detail`, `detailed`, `idField`, `create`, `save`, `publish`, `settings`, `createOnly`); `kindNames` picks it up and `entriesOf`, `status`, `push`, `pull`, `init` work without change, except that `init` builds `{ plugins: {}, rooms: {}, loops: {} }` by hand in `init` (add the new group there) and the test server in `test/cli.test.mjs` needs routes for it.
5. **Change what the site must be**: edit `siteFor` in `src/cli.mjs` only, and keep the tests of "the key goes only to the site the person named" and "ansekai.json alone sends the key only to a site the person named before" green.
