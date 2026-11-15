// The Web SDK in a room of the e2e server: node sdk_room.mjs <url> <game key> <email> <room> <format>
// It prints what it saw as JSON, rooms.py of the e2e tests checks it
import { createClient, Vector3 } from "../../../SDKs/web/dist/index.js";

const [url, gameKey, email, roomId, format] = process.argv.slice(2);
const anteiku = createClient({ url, gameKey });

function until(check, what) {
  return new Promise((resolve, reject) => {
    const started = Date.now();
    const look = () => {
      const value = check();

      if (value) {
        resolve(value);
      } else if (Date.now() - started > 5000) {
        reject(new Error(`no ${what}`));
      } else {
        setTimeout(look, 10);
      }
    };

    look();
  });
}

const player = await anteiku.auth.login(email, "a good password");
const room = await anteiku.rooms.join(roomId, { format });
const key = `players/${player.id}`;
const messages = [];

room.on("message", (message) => messages.push(message));

const first = await until(() => room.state.get(key), "state of the player");

room.input({ kind: "hit", damage: 10 });

const hit = await until(() => (room.state.get(key)?.hp === 90 ? room.state.get(key) : null), "the change after the input");

await room.send({ kind: "echo", value: format === "binary" ? new Vector3(7, 8, 9) : { x: 7, y: 8, z: 9 } });

const echo = await until(() => messages.find((message) => message.got), "the echo");
const ping = await until(() => room.ping !== null && room.ping, "a ping");

console.log(JSON.stringify({ format: room.format, protocol: room.protocol, first, hit, echo, round: room.state.get("round"), ping, clock: room.serverTime() - Date.now() / 1000 }));
await room.leave();
process.exit(0);
