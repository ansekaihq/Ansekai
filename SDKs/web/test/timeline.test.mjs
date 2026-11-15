import assert from "node:assert/strict";
import { test } from "node:test";

import { Room, Timeline, Vector3, lerp } from "../dist/index.js";
import { WireReader, WireWriter, packets } from "../dist/wire.js";

const info = { id: "r1", template: "range", region: "eu", tickRate: 128, players: 1, maxPlayers: 8, closesIn: 60, url: "", connection: { mode: "websocket" } };

// A room with a pipe of the test, what the room says is kept and the test pushes what the server sends
async function open(format = "json") {
  const said = [];
  let events = null;
  const room = new Room(info);

  await room.attach(async (given) => {
    events = given;

    return {
      protocol: "websocket",
      format,
      async say(type, data) {
        said.push({ type, data });
        return type === "hello" ? { players: ["1"] } : {};
      },
      input: (data) => said.push({ type: "input", data }),
      pong: (time) => said.push({ type: "pong", data: { time } }),
      ...(format === "datagrams" ? { ack: (seq) => said.push({ type: "ack", data: seq }) } : {}),
      close() {},
    };
  });

  return { room, said, push: (message) => events.push(JSON.stringify(message)), packet: (bytes) => events.packet(bytes) };
}

test("a timeline gives the two snapshots around a time", () => {
  const line = new Timeline();

  assert.equal(line.at(5), null);
  line.push(10, { x: 0 });
  line.push(10.2, { x: 4 });
  line.push(10.1, { x: 2 });

  const moment = line.at(10.15);

  assert.deepEqual([moment.before, moment.after], [{ x: 2 }, { x: 4 }]);
  assert.ok(Math.abs(lerp(moment.before.x, moment.after.x, moment.amount) - 3) < 1e-9);
  assert.deepEqual(line.at(9).before, { x: 0 });
  assert.deepEqual(line.at(11).after, { x: 4 });
  assert.deepEqual(line.latest(), { x: 4 });
});

test("a timeline keeps a second", () => {
  const line = new Timeline();

  for (let time = 0; time <= 3; time += 0.5) {
    line.push(time, time);
  }

  assert.equal(line.at(0).before, 2);
});

test("a room learns its clock and its ping from the pings and answers them", async () => {
  const { room, said, push } = await open();
  const ahead = Date.now() / 1000 + 100;

  assert.equal(room.ping, null);
  push({ event: "room.ping", time: ahead, rtt: null });
  assert.ok(Math.abs(room.serverTime() - ahead) < 0.5, "the clock of the room is a hundred seconds ahead");
  assert.deepEqual(said.at(-1), { type: "pong", data: { time: ahead } });

  push({ event: "room.ping", time: ahead + 1, rtt: 0.08 });
  assert.equal(room.ping, 0.08);
  assert.ok(Math.abs(room.serverTime() - room.renderTime() - 0.1) < 1e-3, "others are drawn a tenth behind");
  assert.ok(Math.abs(room.serverTime() - room.renderTime(0.05) - 0.05) < 1e-3);
});

test("the binary format carries every value and a vector", () => {
  const value = { name: "Ömer", hp: -12, speed: 2.5, big: 2 ** 40, items: [true, false, null], at: new Vector3(1, 2.5, -3) };
  const back = new WireReader(new WireWriter().value(value).bytes()).value();

  assert.deepEqual(back, { ...value, at: new Vector3(1, 2.5, -3) });
  assert.ok(back.at instanceof Vector3);
});

test("a room keeps its state from binary changes, a key comes once and then as a number", async () => {
  const { room, packet } = await open("binary");
  const changes = [];

  room.on("state", (change) => changes.push(change));

  packet(new WireWriter().byte(packets.state).varint(1).byte(1).f64(100).varint(2).varint(1).text("players/a").varint(2).text("round")
    .varint(2).varint(1).value({ hp: 100, at: new Vector3(1, 2, 3) }).varint(2).value(1).varint(0).bytes());
  assert.deepEqual(Object.fromEntries(room.state), { "players/a": { hp: 100, at: new Vector3(1, 2, 3) }, round: 1 });

  packet(new WireWriter().byte(packets.state).varint(2).byte(0).f64(101).varint(0).varint(1).varint(1).value({ hp: 90 }).varint(1).varint(2).bytes());
  assert.deepEqual(Object.fromEntries(room.state), { "players/a": { hp: 90 } });
  assert.deepEqual(changes[1], { set: { "players/a": { hp: 90 } }, removed: ["round"], full: false, time: 101 });

  // A JSON room gets the same with names
  const json = await open("json");

  json.push({ event: "room.state", seq: 1, full: true, time: 5, set: { a: 1, b: 2 }, removed: [] });
  json.push({ event: "room.state", seq: 2, full: false, time: 6, set: { a: 3 }, removed: ["b"] });
  assert.deepEqual(Object.fromEntries(json.room.state), { a: 3 });
});

test("binary events and pings reach the room", async () => {
  const { room, said, packet } = await open("binary");
  const heard = [];
  const ahead = Date.now() / 1000 + 50;

  room.on("message", (message) => heard.push(message));
  packet(new WireWriter().byte(packets.event).text("room.message").value({ score: 3 }).bytes());
  packet(new WireWriter().byte(packets.ping).f64(ahead).f64(NaN).bytes());
  assert.deepEqual(heard, [{ score: 3 }]);
  assert.equal(room.ping, null);
  assert.ok(Math.abs(room.serverTime() - ahead) < 0.5);
  assert.deepEqual(said.at(-1), { type: "pong", data: { time: ahead } });

  room.input({ fire: true });
  assert.deepEqual(said.at(-1), { type: "input", data: { fire: true } });
  assert.equal(room.format, "binary");

  let closed = null;

  room.on("closed", (end) => (closed = end));
  packet(new WireWriter().byte(packets.event).text("room.closed").value({ reason: "code", result: { winner: "a" } }).bytes());
  assert.deepEqual(closed, { reason: "code", result: { winner: "a" } });
});

test("over datagrams a late change is dropped and every change is acked", async () => {
  const { room, said, packet } = await open("datagrams");
  const state = (seq, hp) => new WireWriter().byte(packets.state).varint(seq).byte(seq === 1 ? 1 : 0).f64(seq).varint(1).varint(1).text("hp").varint(1).varint(1).value(hp).varint(0).bytes();

  packet(state(1, 100));
  packet(state(3, 80));
  packet(state(2, 90));
  assert.equal(room.state.get("hp"), 80);
  assert.deepEqual(said.filter((item) => item.type === "ack").map((item) => item.data), [1, 3]);
});
