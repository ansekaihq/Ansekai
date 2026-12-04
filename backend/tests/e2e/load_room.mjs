// Players of the Web SDK in one room, for load.py: node load_room.mjs <url> <game key> <room> <players> <seconds> <inputs a second>
// Each one starts as a guest, joins, moves a few times a second and counts the ticks that reach it; it prints what it measured as JSON
import { createClient } from "../../../SDKs/web/dist/index.js";

const [url, gameKey, roomId, count, seconds, inputHz] = process.argv.slice(2);
const players = Number(count);
const joinAtOnce = 40;
const closes = {};
const lostAt = []; // When a player was lost and how many were in by then

// Every WebSocket of the SDK tells why it closed, a lost player says who ended it
// LOAD_WS names a folder with the ws package, its errors say what was wrong with a frame
const Native = process.env.LOAD_WS ? (await import(`${process.env.LOAD_WS}/node_modules/ws/wrapper.mjs`)).WebSocket : globalThis.WebSocket;

globalThis.WebSocket = class extends Native {
  constructor(...args) {
    super(...args);
    this.addEventListener("error", (event) => {
      const why = `error ${event.message ?? event.error?.message ?? "-"}`;

      closes[why] = (closes[why] ?? 0) + 1;
    });
    this.addEventListener("close", (event) => {
      const why = `${event.code} ${event.reason || "-"} ${event.wasClean ? "clean" : "unclean"}`;

      closes[why] = (closes[why] ?? 0) + 1;
    });
  }
};
const errors = {};
const bots = [];

function note(error) {
  const code = error?.code ?? error?.message ?? String(error);

  errors[code] = (errors[code] ?? 0) + 1;
}

// A bot keeps the times of the ticks it saw, the measure starts once everyone is in
async function bot() {
  const client = createClient({ url, gameKey });
  const seen = { ticks: [], lost: false, ping: null };

  await client.auth.guest();

  const room = await client.rooms.join(roomId, { format: process.env.LOAD_FORMAT ?? "binary" });

  room.on("state", () => {
    const tick = room.state.get("tick");

    if (tick !== seen.last) {
      seen.last = tick;
      seen.ticks.push(performance.now());
    }
  });
  room.on("lost", () => {
    seen.lost = true;
    lostAt.push([Math.round(performance.now() - started), bots.length]);
  });
  seen.room = room;

  return seen;
}

const started = performance.now();

for (let index = 0; index < players; index += joinAtOnce) {
  const batch = Array.from({ length: Math.min(joinAtOnce, players - index) }, () => bot().catch((error) => (note(error), null)));

  bots.push(...(await Promise.all(batch)).filter(Boolean));
}

const joinSeconds = (performance.now() - started) / 1000;

// Everyone moves on its own beat
const timers = (Number(inputHz) > 0 ? bots : []).map((seen) =>
  setInterval(() => {
    try {
      seen.room.input({ kind: "move", x: Math.random() * 100, y: Math.random() * 100 });
    } catch (error) {
      note(error);
    }
  }, 1000 / Number(inputHz)),
);

await new Promise((resolve) => setTimeout(resolve, 2000));

const from = performance.now();

bots.forEach((seen) => (seen.ticks = []));
await new Promise((resolve) => setTimeout(resolve, Number(seconds) * 1000));

const to = performance.now();
const rates = [];
const gaps = [];
const pings = [];

for (const seen of bots) {
  const ticks = seen.ticks.filter((time) => time >= from && time <= to);

  rates.push(ticks.length / ((to - from) / 1000));

  for (let index = 1; index < ticks.length; index++) {
    gaps.push(ticks[index] - ticks[index - 1]);
  }

  if (seen.room.ping !== null) {
    pings.push(seen.room.ping * 1000);
  }
}

const sorted = (list) => [...list].sort((first, second) => first - second);
const at = (list, part) => (list.length ? sorted(list)[Math.min(list.length - 1, Math.floor(list.length * part))] : null);
const round = (value) => (value === null ? null : Math.round(value * 10) / 10);

console.log(
  JSON.stringify({
    joined: bots.length,
    joinSeconds: round(joinSeconds),
    lost: bots.filter((seen) => seen.lost).length,
    ticksPerSecond: { p50: round(at(rates, 0.5)), p5: round(at(rates, 0.05)), min: round(at(rates, 0)) },
    gapMs: { p50: round(at(gaps, 0.5)), p95: round(at(gaps, 0.95)), p99: round(at(gaps, 0.99)), max: round(at(gaps, 1)) },
    pingMs: { p50: round(at(pings, 0.5)), p95: round(at(pings, 0.95)) },
    errors,
    closes,
    lostAt: lostAt.slice(0, 5).concat(lostAt.slice(-3)),
    lostCount: lostAt.length,
    protocols: bots.reduce((all, seen) => ({ ...all, [seen.room.protocol]: (all[seen.room.protocol] ?? 0) + 1 }), {}),
  }),
);

timers.forEach(clearInterval);
await Promise.all(bots.map((seen) => seen.room.leave().catch(() => {})));
process.exit(0);
