# Driftwood Isles

A small online open world in 3D: everyone near you shares the same isles, walks around, picks up shells and crystals and talks. It needs no build tool, Three.js comes from a CDN.

| File | What it shows |
| --- | --- |
| `app.js` | Connecting, playing as a guest or with an email, the closest region with `rooms.nearestRegion`, finding an isle with room in it with `rooms.list` or opening one with `rooms.create`, `rooms.join`, and every message of the room |
| `isles.luau` | The room template: positions, picks checked on the server, the bag of a player in Player Data, chat, items that grow back and the spot a player left |
| `world.js` | The isles in Three.js: the land from one height function, trees, sea, avatars with name tags and chat bubbles, walking and the camera |

## Run it

1. Start Anteiku and create a game in the panel.
2. In **Auth**, add the **Guest** method, and **Email and password** if players should keep an account.
3. In **Player Data**, add `shell`, `crystal` and `spot` as **Server** rules on the Keys tab, so only the isle can change them.
4. In **Rooms**, create a template called `isles`, paste `isles.luau` and publish it. Then:
   - Set the tick rate to 16.
   - Set players at most to 50.
   - Turn on **Close when it stays empty**.
   - Turn on **Players can open rooms**, so the first player of a region opens its isle.
5. In **Settings**, pick the regions the isles may open in. Players land in the closest one.
6. Copy the game key from the SDK page and run this in `SDKs/web`:

```sh
npm install
npm run isles
```

7. Open the address it prints, the port is 5174, `PORT=8080 npm run isles` changes it.

## Things to try

- Open the game in two browsers. Both land on the same isle and see each other walk.
- Walk over a shell on the beach or a crystal up on the hill. The counter goes up, and the panel shows the same number in **Player Data**.
- Try to cheat from the browser console. `shell` is a Server key, so `data.set` fails with `read_only_key`. A pick from far away gets a `far` answer, a move that jumps across the map is ignored.
- Leave and come back, you land where you stood.
- Open the Rooms page of the panel, the isle is there with its region, its server and its players. Close it from there and every player hears it.
- Change the template to WebSocket, TCP or UDP. The browser stays on WebSocket, a Node client takes what the template asks for.
- Pick a second region in **Settings** on a network with servers in it. Players far from the game land on an isle that runs there, and its picks still reach the game.
