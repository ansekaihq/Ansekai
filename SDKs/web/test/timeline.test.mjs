import assert from "node:assert/strict";
import { test } from "node:test";

import { Room, Timeline, lerp } from "../dist/index.js";

const info = { id: "r1", template: "range", region: "eu", tickRate: 128, players: 1, maxPlayers: 8, closesIn: 60, url: "", connection: { mode: "websocket" } };

// A room with a pipe of the test, what the room says is kept and the test pushes what the server sends
async function open() {
  const said = [];
  let push = () => {};
  const room = new Room(info);

  await room.attach(async (events) => {
    push = events.push;

    return {
      protocol: "websocket",
      async say(type, data) {
        said.push({ type, data });
        return type === "hello" ? { players: ["1"] } : {};
      },
      close() {},
    };
  });

  return { room, said, push: (message) => push(JSON.stringify(message)) };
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
