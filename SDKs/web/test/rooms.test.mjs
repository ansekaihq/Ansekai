import assert from "node:assert/strict";
import { test } from "node:test";

import { createClient, memoryStorage } from "../dist/index.js";

// A server from before networks has no home to tell, the client stays where it was pointed
const alone = (fetch) => (url, init) => (String(url).endsWith("/api/network/home") ? Promise.resolve(new Response("{}", { status: 404 })) : fetch(url, init));

const session = { token: "abc", player: { id: "1", email: "hero@example.com" }, expiresAt: null };
const room = { id: "r1", template: "arena", region: "eu", tickRate: 32, players: 1, maxPlayers: 8, closesIn: 60 };

function client(answers) {
  const calls = [];

  const fetch = async (url, init) => {
    const path = new URL(url).pathname;

    calls.push({ path, body: init.body ? JSON.parse(init.body) : undefined, token: init.headers.Authorization });

    const answer = path === "/api/players/login" ? { body: session } : typeof answers[path] === "function" ? answers[path]() : answers[path];

    return new Response(JSON.stringify(answer?.body ?? {}), { status: answer?.status ?? 200 });
  };

  return { anteiku: createClient({ url: "http://game.test", gameKey: "key", storage: memoryStorage(), fetch: alone(fetch) }), calls };
}

test("rooms need a player", async () => {
  const { anteiku, calls } = client({});

  await assert.rejects(anteiku.rooms.current(), { code: "not_signed_in" });
  await assert.rejects(anteiku.rooms.join("r1"), { code: "not_signed_in" });
  assert.equal(calls.length, 0);
});

test("the current room comes from the server", async () => {
  const { anteiku, calls } = client({ "/api/rooms/current": { body: { room } } });

  await anteiku.auth.login("hero@example.com", "a good password");

  assert.deepEqual(await anteiku.rooms.current(), room);
  assert.equal(calls.at(-1).token, "Bearer abc");
});

test("a join that is refused gives its code", async () => {
  const { anteiku } = client({ "/api/rooms/join": { status: 409, body: { error: "room_full" } } });

  await anteiku.auth.login("hero@example.com", "a good password");
  await assert.rejects(anteiku.rooms.join("r1"), { code: "room_full" });
});

test("onAssigned tells about a room once", async () => {
  let answer = { body: { room: null } };
  const { anteiku } = client({ "/api/rooms/current": () => answer });

  await anteiku.auth.login("hero@example.com", "a good password");

  const heard = [];
  const stop = anteiku.rooms.onAssigned((found) => heard.push(found.id));

  await new Promise((resolve) => setTimeout(resolve, 50));
  answer = { body: { room } };
  await new Promise((resolve) => setTimeout(resolve, 2100));
  stop();

  assert.deepEqual(heard, ["r1"]);
});
