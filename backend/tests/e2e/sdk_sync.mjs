// Synced objects of the Web SDK against the e2e server: node sdk_sync.mjs <url> <game key> <email a> <email b> <room with a wall> <room with a ball>
// The wall has its near face at x 4.5, the ball of key "ball" lies at x 0. It prints "ok" or throws with the step that failed
import { createClient, Vector3 } from "../../../SDKs/web/dist/index.js";

const [url, gameKey, emailA, emailB, wallRoom, ballRoom] = process.argv.slice(2);
const alice = createClient({ url, gameKey });
const bob = createClient({ url, gameKey });
const pause = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

async function until(check, what, ms = 8000) {
  const started = Date.now();

  while (!check()) {
    if (Date.now() - started > ms) {
      throw new Error(`no ${what}`);
    }

    await pause(10);
  }
}

const me = await alice.auth.login(emailA, "a good password");
await bob.auth.login(emailB, "a good password");

// A hero walks to the wall, the other player draws it there; through the wall the room puts it back
const mine = await alice.rooms.join(wallRoom);
const theirs = await bob.rooms.join(wallRoom);
const heard = [];
const corrections = [];
const gone = [];

theirs.on("syncSpawned", (object) => heard.push(object));
theirs.on("syncDespawned", (object) => gone.push(object));
mine.on("syncCorrected", (correction) => corrections.push(correction));

const hero = await mine.syncSpawn({ prefab: "Hero", data: { name: "Alice" }, shape: { center: new Vector3(0, 0.9, 0) }, maxSpeed: 6 });

await until(() => heard.some((object) => object.object === hero && object.prefab === "Hero" && object.data.name === "Alice"), "spawn of the hero for bob");

let at = 0;

async function walk(to, speed, ms) {
  const started = Date.now();
  const before = corrections.length;

  while (Date.now() - started < ms && corrections.length === before) {
    const step = speed / 30;

    at = Math.abs(to - at) <= step ? to : at + Math.sign(to - at) * step;
    mine.syncMove(hero, new Vector3(at, 0, 0));
    await pause(33);
  }

  if (corrections.length > before) {
    at = corrections.at(-1).position.x;
  }
}

await walk(4, 4.5, 1500);
await walk(4, 0, 600);

const drawn = theirs.syncSample(hero, theirs.renderTime(0));

if (!drawn || Math.abs(drawn.position.x - 4) > 0.05 || corrections.length) {
  throw new Error(`a fair walk reaches bob: ${JSON.stringify(drawn)}, ${corrections.length} corrections`);
}

await walk(7, 6, 2000);
await walk(at, 0, 5000);

if (!corrections.length || corrections.at(-1).position.x >= 4.5) {
  throw new Error(`the wall puts the hero back: ${JSON.stringify(corrections)}`);
}

await mine.syncDespawn(hero);
await until(() => gone.includes(hero), "despawn for bob");

if (mine.syncMove(hero, new Vector3(0, 0, 0))) {
  throw new Error("a hero that went still moves");
}

await mine.leave();
await theirs.leave();

// The ball of the world: a touch gives it to alice, a second after the last one the server has it back
const room = await alice.rooms.join(ballRoom);
const spawned = [];
const authority = [];
const dropped = [];

room.on("syncSpawned", (object) => spawned.push(object));
room.on("syncDespawned", (object) => dropped.push(object));
room.on("syncAuthority", (event) => authority.push(event));
await until(() => spawned.some((object) => object.key === "ball" && object.authority === "server"), "the ball of the world");

const ball = spawned.find((object) => object.key === "ball").object;
const runner = await room.syncSpawn({ prefab: "Hero", shape: { center: new Vector3(0, 0.9, 0) }, maxSpeed: 8, position: new Vector3(-3, 0, 0) });

at = -3;

for (const started = Date.now(); !authority.length && Date.now() - started < 8000; ) {
  at = Math.min(at + 0.13, 0);
  room.syncMove(runner, new Vector3(at, 0, 0));
  await pause(33);
}

if (!authority.length || authority[0].object !== ball || authority[0].owner !== me.id || !room.syncMove(ball, new Vector3(0.2, 0.5, 0))) {
  throw new Error(`a touch gives alice the ball: ${JSON.stringify(authority)}`);
}

// Holding it is no reason to take it from her screen
await pause(400);

if (dropped.includes(ball)) {
  throw new Error("the ball she holds was despawned for her");
}

for (const started = Date.now(); authority.length < 2 && Date.now() - started < 8000; ) {
  at = Math.max(at - 0.2, -4);
  room.syncMove(runner, new Vector3(at, 0, 0));
  await pause(33);
}

if (authority.at(-1).owner !== null || room.syncMove(ball, new Vector3(0, 0.5, 0))) {
  throw new Error(`the server takes the ball back: ${JSON.stringify(authority)}`);
}

await room.leave();
console.log("ok");
process.exit(0);
