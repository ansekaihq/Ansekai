// Two players of the FPS example in Node, run by rooms.py against a real server
// node sdk_fps.mjs <url> <game key>
// Both walk to their spots, a shot through cover stops at the wall, a head shot in the open kills, the killed one comes back
import assert from "node:assert/strict";

import { createClient, memoryStorage } from "../../../SDKs/web/dist/index.js";

const [url, gameKey] = process.argv.slice(2);
const sleep = (ms) => new Promise((wait) => setTimeout(wait, ms));
const eye = 1.6;

async function player(name) {
  const ansekai = createClient({ url, gameKey, storage: memoryStorage() });
  const me = await ansekai.auth.guest();

  return { ansekai, id: me.id, name, heard: [] };
}

function stateOf(room, id) {
  return room.state.get(`players/${id}`);
}

async function until(test, what, ms = 5000) {
  for (let waited = 0; waited < ms; waited += 20) {
    if (test()) {
      return;
    }

    await sleep(20);
  }

  assert.fail(`waited for ${what}`);
}

// Steps the room takes as walking: 0.2 m every 30 ms is under the 8 m a second it allows
async function walk(bot, x, z) {
  const start = stateOf(bot.room, bot.id).at;
  const steps = Math.ceil(Math.hypot(x - start.x, z - start.z) / 0.2);

  for (let step = 1; step <= steps; step++) {
    const at = { x: start.x + ((x - start.x) * step) / steps, y: 0, z: start.z + ((z - start.z) * step) / steps };

    bot.room.input({ kind: "move", at, yaw: 0, pitch: 0 });
    await sleep(30);
  }

  await until(() => Math.hypot(stateOf(bot.room, bot.id).at.x - x, stateOf(bot.room, bot.id).at.z - z) < 0.01, `${bot.name} at ${x}, ${z}`);
}

function shoot(bot, target) {
  const from = stateOf(bot.room, bot.id).at;
  const to = stateOf(bot.room, target.id).at;

  bot.room.input({ kind: "shoot", at: bot.room.renderTime(), direction: { x: to.x - from.x, y: to.y + eye - (from.y + eye), z: to.z - from.z } });
}

const shooter = await player("Ash");
const target = await player("Rook");

// The first one opens the arena, players may open rooms of it
const info = await shooter.ansekai.rooms.create("arena");

for (const bot of [shooter, target]) {
  bot.room = await bot.ansekai.rooms.join(info.id);
  bot.room.on("message", (message) => bot.heard.push(message));
  await bot.room.send({ kind: "hello", name: bot.name });
}

// A player is in the state from the join, its name comes later with its hello, a slow server like one under TSan shows the gap
await until(() => stateOf(shooter.room, shooter.id) && stateOf(shooter.room, target.id)?.name === "Rook", "both players in the state with their names");
assert.equal(stateOf(shooter.room, shooter.id).hp, 100);

// A jump across the map in one message is ignored
const before = stateOf(shooter.room, shooter.id).at;

shooter.room.input({ kind: "move", at: { x: before.x > 0 ? -20 : 20, y: 0, z: 0 }, yaw: 0, pitch: 0 });
await sleep(200);
assert.equal(stateOf(shooter.room, shooter.id).at.x, before.x, "a jump across the map is ignored");

// The cover at -14, 14 stands between them, the shot ends at its side
await Promise.all([walk(shooter, -14, 8), walk(target, -14, 20)]);
await sleep(300);
shoot(shooter, target);
await until(() => shooter.heard.some((message) => message.kind === "shot"), "the shot through cover");

const blocked = shooter.heard.find((message) => message.kind === "shot");

assert.ok(blocked.to.z > 11.5 && blocked.to.z < 12.5, `the shot stops at the cover, got ${JSON.stringify(blocked.to)}`);
assert.equal(stateOf(shooter.room, target.id).hp, 100, "nobody is hurt behind cover");

// In the open along the west side a head shot kills at once
await Promise.all([walk(shooter, -26, 8), walk(target, -26, 20)]);
await sleep(300);
shooter.heard.length = 0;
shoot(shooter, target);
await until(() => shooter.heard.some((message) => message.kind === "kill"), "the kill");

const kill = shooter.heard.find((message) => message.kind === "kill");

assert.deepEqual([kill.by, kill.victim, kill.head], [shooter.id, target.id, true], `the kill, got ${JSON.stringify(kill)}`);
assert.ok(shooter.heard.some((message) => message.kind === "hit" && message.target === target.id && message.head === true), "the shooter hears its hit");
await until(() => stateOf(shooter.room, target.id).alive === false && stateOf(shooter.room, shooter.id).kills === 1, "the score");
assert.equal(stateOf(shooter.room, target.id).deaths, 1);

// The dead one can't shoot and comes back a few seconds later with full health
await until(() => stateOf(shooter.room, target.id).alive === true, "the respawn", 6000);
assert.equal(stateOf(shooter.room, target.id).hp, 100);

// Player Data counts it all, the plugin of Kumi reads it back
assert.deepEqual(await shooter.ansekai.plugins.call("profile"), { kills: 1, deaths: 0, wins: 0 });
assert.deepEqual(await target.ansekai.plugins.call("profile"), { kills: 0, deaths: 1, wins: 0 });
await assert.rejects(target.ansekai.data.set("kills", 99), { code: "read_only_key" });

for (const bot of [shooter, target]) {
  await bot.room.leave();
  bot.ansekai.close();
}

console.log("ok");
