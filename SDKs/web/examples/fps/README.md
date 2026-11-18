# Ridgeline Arena

A small online first person shooter in the browser. Players walk an arena with cover, every shot is checked by the room against the moment the shooter saw, a wall stops it and a head shot ends it. It needs no build tool, Three.js comes from a CDN.

The server side is drawn in **Kumi**: the room and the plugin are graphs, the `.luau` files are the code Kumi writes from them.

| File | What it shows |
| --- | --- |
| `app.js` | Connecting as a guest, the record of the player from a plugin, finding an arena with room or opening one, `rooms.join`, the state of the room on a `Timeline`, moves and shots with `room.input` and `room.renderTime()` |
| `game.js` | The arena in Three.js: walls and cover, walking with the same boxes the room has, the gun, other players drawn a tenth of a second behind, tracers |
| `arena.js` | The layout both sides share: the boxes, the eye height and the speed |
| `arena.kumi.json`, `arena.luau` | The room template: positions checked against the speed of a player, hit shapes kept for a second with `history.record`, shots checked with `history.raycast` at the moment the shooter saw and against the walls of a physics world, health, kills, respawns, rounds of 15 kills, and kills, deaths and wins in Player Data |
| `profile.kumi.json`, `profile.luau` | A plugin with one call, `profile`, that reads the record of the player |

## Run it

1. Start Ansekai and create a game in the panel.
2. In **Auth**, turn on **Guest**.
3. In **Player Data**, add `kills`, `deaths` and `wins` as **Server** keys, so only the arena can change them.
4. In **Rooms**, create a template called `arena`, paste `arena.luau` in its code and switch the editor to **Kumi**: the code turns back into the graph of `arena.kumi.json`. Publish it, then:
   - Set the tick rate to 32.
   - Set players at most to 12.
   - Turn on **Close when it stays empty**.
   - Turn on **Players can open rooms**, so the first player opens an arena.
5. In **Plugins**, create a plugin called `profile` the same way with `profile.luau` and publish it.
6. Copy the game key from the SDK page and run this in `SDKs/web`:

```sh
npm install
npm run fps
```

7. Open the address it prints, the port is 5175, `PORT=8080 npm run fps` changes it. Fill in the server and the game key, they stay in the browser.

## Things to try

- Open the game in two browsers. Hide behind the orange tower and shoot from the other side: the tracer stops at the wall and nobody is hurt.
- A head shot kills at once, three in the body do it too. The red marker means a head.
- Hold **Tab** for the scores. The first to 15 kills wins the round, everybody comes back with new scores and the win counts in Player Data.
- Try to cheat from the browser console: `data.set("kills", 99)` fails with `read_only_key`, a move across the map in one step is ignored, shots faster than the gun are refused.
- Open the template in the panel. Every node of the graph is a line of `arena.luau`, change the damage of a body shot in the graph and publish, new arenas take it.
- The template is on WebSocket. On a server with HTTPS, switch it to WebTransport: the inputs and the state go over QUIC, the WebSocket stays behind it where UDP is blocked.
