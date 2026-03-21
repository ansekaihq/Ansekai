# Ember Mine

A small game that uses every module of the web SDK. It needs no build tool.

| File | What it shows |
| --- | --- |
| `app.js` | Connecting, sign in, sign up, sign out, a saved session and the connection of each module |
| `save.js` | Player Data: `list`, `set` with a version, `increment`, `delete` and the public keys of another player |
| `world.js` | Realtime Database: `subscribe` before anyone signs in, `get` and `list` with pages |
| `lobby.js` | A shared path that players write to themselves, `set`, `delete` and live messages |
| `ui.js` | Errors of the SDK and the activity list |

## Run it

1. Start Anteiku, then create a game in the panel.
2. In **Auth**, add the email and password method.
3. In **Realtime Database**, open the settings and add the rule `lobby` as **Shared** on the Paths tab.
4. Add these values in the same module:

| Path | Value |
| --- | --- |
| `config/version` | `"1.0.0"` |
| `config/motd` | `"Welcome to the mine"` |
| `config/maintenance` | `false` |
| `events/double-gold` | `true` |

5. Copy the game key from the SDK page.
6. Run this in `SDKs/web`:

```sh
npm install
npm run example
```

7. Open the address it prints and paste the game key.

The port is 5173, `PORT=8080 npm run example` changes it.

## Things to try

- Change `config/version` to `"1.1.0"` in the panel, the update banner shows up at once.
- Set `config/maintenance` to `true`, add or delete an event, nobody has to refresh.
- Open the site in two browsers with two players and talk in the lobby.
- Open the same player in two tabs and save the hero in both, the second one is refused with `version_conflict`.
- Add `gold` as a **Server** rule on the Keys tab of Player Data, digging now fails with `read_only_key`.
- Add a rule on the Keys tab that makes `hero` **Public**, then visit that player with the other one.
- Move a module to **WebSocket** in the panel and watch the Connections card.
- Look at the Home page of the game in the panel, your traffic and saved bytes are counted there.
