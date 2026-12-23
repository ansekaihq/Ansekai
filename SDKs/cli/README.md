# ansekai

The Luau of plugins, room templates and loops lives in your repository, `ansekai push` puts it on the game. It has no dependencies and needs Node.js 20 or newer.

## A key

The Settings page of the game on the panel makes deploy keys. A key reaches the code of that one game and nothing else of it or of your account, with the scopes you pick and can change later:

| Scope | What it may do |
| --- | --- |
| read | List and read plugins, room templates and loops |
| write | Make and save them, the live version stays |
| publish | Put a version live or back |
| delete | Delete them |

The key shows once. Keep it in the secrets of your CI or in your shell, never in the repository:

```sh
export ANSEKAI_DEPLOY_KEY=ansekai_dk_...
```

## Start

```sh
npx ansekai init --url https://ansekai.dev
```

It writes `ansekai.json` with what the game has and pulls its code into `server/`. Or write it yourself:

```json
{
  "url": "https://ansekai.dev",
  "game": "the id of the game",
  "plugins": { "profile": "server/profile.luau" },
  "rooms": { "arena": { "file": "server/arena.luau", "tickRate": 32, "maxPlayers": 12 } },
  "loops": { "spawner": { "file": "server/spawner.luau", "tickRate": 10 } }
}
```

An entry is the path of its file, or an object with `file` and settings. A room template takes `tickRate`, `maxPlayers`, `emptyClose`, `lifetime`, `matchSize`, `matchWait` and `playersOpen`, a loop takes `tickRate` when it is made. `game` is optional, with it the CLI refuses a key of another game.

## Commands

```sh
ansekai status            # what differs between the files and the game
ansekai push              # save what changed, make what is new, the live code stays
ansekai push --publish    # and put it live, only what isn't live yet gets a new version
ansekai push arena        # only these names
ansekai push --dry-run    # say what would happen
ansekai pull              # write the code of the game into the files, keeps files changed here
ansekai pull --all        # also add what the game has and ansekai.json doesn't
ansekai whoami            # the game and the scopes of the key
```

A push looks at everything before it changes anything: a missing file stops it whole. Code that doesn't compile is told with its line when it is published, and the live version stays.

A plugin, room or loop drawn in Kumi on the panel isn't pushed over: the panel writes its code from the graph and would write over yours. `--replace-graph` makes it code, the graph goes.

## In CI

```yaml
- run: npx ansekai push --publish
  env:
    ANSEKAI_DEPLOY_KEY: ${{ secrets.ANSEKAI_DEPLOY_KEY }}
    ANSEKAI_URL: https://ansekai.dev
```

In CI the site comes from `ANSEKAI_URL`, the url of `ansekai.json` alone isn't enough there: a pull request could change it and take the key. When both are set they must name the same site. The key goes only over HTTPS, plain HTTP only to `localhost`.

## Where the key goes

On your computer you name a site once, with `--url` or `ANSEKAI_URL` as `init` does. The CLI keeps it in `~/.config/ansekai/sites.json`, and from then on `url` in `ansekai.json` is enough for it. When `ansekai.json` names a site you never named, like in a repository you just cloned or on the branch of somebody else, it asks you before the key goes there; a script without a terminal stops and needs `ANSEKAI_URL`.

What it reads and writes stays inside the repository: a path or a link in it that leads out, or nowhere, is refused.

A key with read and write for branches, and one that can also publish for the main branch, keeps a branch from changing what players run.
