// Two players of Cube Party, the room of the Godot demo, run by rooms.py against a real server
// node sdk_cubes.mjs <url> <game key>
// One walks its synced cube onto a gem: the room reads where the cube is, gives it the point, the gem shows up somewhere else and both hear who got it
import assert from "node:assert/strict";

import { createClient, memoryStorage, Vector3 } from "../../../SDKs/web/dist/index.js";

const [url, gameKey] = process.argv.slice(2);
const sleep = (ms) => new Promise((wait) => setTimeout(wait, ms));

async function until(test, what, ms = 8000) {
  for (let waited = 0; waited < ms; waited += 20) {
    if (test()) {
      return;
    }

    await sleep(20);
  }

  assert.fail(`waited for ${what}`);
}

async function player(name) {
  const ansekai = createClient({ url, gameKey, storage: memoryStorage() });
  const me = await ansekai.auth.guest();

  return { ansekai, id: me.id, name, heard: [] };
}

const red = await player("Red");
const blue = await player("Blue");
const info = await red.ansekai.rooms.create("cubes");

for (const bot of [red, blue]) {
  bot.room = await bot.ansekai.rooms.join(info.id);
  bot.room.on("message", (message) => bot.heard.push(message));
  await bot.room.send({ kind: "hello", name: bot.name });
}

const me = () => red.room.state.get(`players/${red.id}`);

await until(() => me() && blue.room.state.get(`players/${red.id}`)?.name === "Red", "both see Red");
await until(() => red.room.state.get("gems/1"), "the gems");

// A cube like the one of the demos, then a walk to the first gem at 6 m a second
const cube = await red.room.syncSpawn({ prefab: "res://cube.tscn", shape: { kind: "box", size: new Vector3(1, 1, 1), center: new Vector3(0, 0.5, 0) }, maxSpeed: 11 });
const gem = red.room.state.get("gems/1");
const steps = Math.ceil(Math.hypot(gem.x, gem.z) / 0.15);

for (let step = 1; step <= steps; step++) {
  red.room.syncMove(cube, new Vector3((gem.x * step) / steps, 0, (gem.z * step) / steps));
  await sleep(25);
}

// Every frame, even standing on the gem
for (let frame = 0; frame < 20 && !blue.heard.some((message) => message.kind === "pick"); frame++) {
  red.room.syncMove(cube, new Vector3(gem.x, 0, gem.z));
  await sleep(25);
}

await until(() => blue.heard.some((message) => message.kind === "pick" && message.by === red.id), "Blue hears that Red got a gem");
await until(() => me().score >= 1, "the point of Red");

const moved = red.room.state.get(`gems/${blue.heard.find((message) => message.kind === "pick").gem}`);

assert.ok(moved.x !== gem.x || moved.z !== gem.z || blue.heard.length > 1, "the gem shows up somewhere else");
// Blue stands still, a gem that comes back right where it stands is a point for it, every point is a pick the room told
assert.equal(blue.room.state.get(`players/${blue.id}`).score, blue.heard.filter((message) => message.kind === "pick" && message.by === blue.id).length);

for (const bot of [red, blue]) {
  await bot.room.leave();
  bot.ansekai.close();
}

console.log("ok");
