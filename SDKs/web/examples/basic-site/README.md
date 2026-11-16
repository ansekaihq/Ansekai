# Ember Mine

A small game that uses every module of the web SDK. It needs no build tool.

| File | What it shows |
| --- | --- |
| `app.js` | Connecting, sign in, sign up, playing as a guest and keeping its progress with an email, sign out, a saved session and the connection of each module |
| `save.js` | Player Data: `list`, `set` with a version, `delete`, the public keys of another player, and `plugins.call` for digging and the shop |
| `world.js` | Realtime Database: `subscribe` before anyone signs in, `get` and `list` with pages |
| `lobby.js` | A shared path that players write to themselves, `set`, `delete` and live messages |
| `mine.luau` | The Plugins module: rules that run on the server, a hook, a job and two writes in one transaction |
| `runner.js` | Runs any function of a live plugin as the signed in player, the changes stay |
| `storage.js` | Storage: a public portrait whose id lives in Player Data and stays on `replace`, files in folders, signed links and `delete` |
| `ui.js` | Errors of the SDK and the activity list |

## Run it

1. Start Ansekai, then create a game in the panel.
2. In **Auth**, add the email and password method, and the guest method for **Play as a guest**.
3. In **Realtime Database**, open the settings and add the rule `lobby` as **Shared** on the Paths tab.
4. Add these values in the same module:

| Path | Value |
| --- | --- |
| `config/version` | `"1.0.0"` |
| `config/motd` | `"Welcome to the mine"` |
| `config/maintenance` | `false` |
| `events/double-gold` | `true` |

5. In **Plugins**, create a plugin called `mine`, paste `mine.luau` into it and press Publish.
6. In **Player Data**, add `gold` as a **Server** rule on the Keys tab, so only the plugin can change it.
7. In **Storage**, nothing has to change, players can upload by default.
8. Copy the game key from the SDK page.
9. Run this in `SDKs/web`:

```sh
npm install
npm run example
```

10. Open the address it prints and paste the game key.

The port is 5173, `PORT=8080 npm run example` changes it.

## Things to try

- Play as a guest, dig some gold, then add an email under **Your account**. Sign out and sign in with that email: the player id and the gold are the same.

- Open **Run a plugin** and call `buy` with `{"item": "torch"}`. Try it in the panel undoes its changes, this one keeps them, so the gold changes in **Player Data** too.
- Change `config/version` to `"1.1.0"` in the panel, the update banner shows up at once.
- Set `config/maintenance` to `true`, add or delete an event, nobody has to refresh.
- Open the site in two browsers with two players and talk in the lobby.
- Open the same player in two tabs and save the hero in both, the second one is refused with `version_conflict`.
- Try to cheat from the browser console: `gold` is a Server key, so `data.set` fails with `read_only_key`.
- Change the prices in the plugin and publish, the shop follows without a new client. Go back to the old version with one click.
- Make the plugin crash on purpose, the error shows up in the logs of the panel and the player's gold stays right.
- Add a rule on the Keys tab that makes `hero` **Public**, then visit that player with the other one.
- Move a module to **WebSocket** in the panel and watch the Connections card.
- Choose a portrait, then choose another one: the id in Player Data stays the same and the picture changes everywhere.
- Save a note as a file, open it with its signed link, then find it in **Storage** in the panel and move it to a folder.
- Turn player uploads off in the Storage settings and try again, the upload is refused with `uploads_disabled`.
- Look at the Home page of the game in the panel, your traffic and saved bytes are counted there.
