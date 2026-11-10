import assert from "node:assert/strict";
import { test } from "node:test";

import { AnteikuError, createClient, memoryStorage } from "../dist/index.js";

// A server from before networks has no home to tell, the client stays where it was pointed
const alone = (fetch) => (url, init) => (String(url).endsWith("/api/network/home") ? Promise.resolve(new Response("{}", { status: 404 })) : fetch(url, init));

const session = { token: "abc", player: { id: "1", email: "hero@example.com" }, expiresAt: null };
const entry = { key: "gold", value: 5, version: 2, updatedAt: "2026-03-21T10:00:00Z", access: "private" };

function client(answers) {
  const calls = [];

  const fetch = async (url, init) => {
    const path = new URL(url).pathname;

    calls.push({ path, body: init.body ? JSON.parse(init.body) : undefined, headers: init.headers });

    const answer = path === "/api/players/login" ? { body: session } : answers[path];

    return new Response(JSON.stringify(answer?.body ?? {}), { status: answer?.status ?? 200, headers: answer?.headers ?? {} });
  };

  return { anteiku: createClient({ url: "http://game.test", gameKey: "key", storage: memoryStorage(), fetch: alone(fetch) }), calls };
}

test("data needs a player", async () => {
  const { anteiku, calls } = client({});

  await assert.rejects(anteiku.data.get("gold"), { code: "not_signed_in" });
  assert.equal(calls.length, 0);
});

test("a read sends the token and gives the entry", async () => {
  const { anteiku, calls } = client({ "/api/data/get": { body: { entry } } });

  await anteiku.auth.login("hero@example.com", "a good password");

  assert.deepEqual(await anteiku.data.get("gold"), entry);
  assert.equal(calls.at(-1).headers.Authorization, "Bearer abc");
  assert.deepEqual(calls.at(-1).body, { key: "gold" });
});

test("a missing key is null, other errors stay errors", async () => {
  const { anteiku } = client({ "/api/data/get": { status: 404, body: { error: "key_not_found" } }, "/api/data/set": { status: 409, body: { error: "version_conflict" } } });

  await anteiku.auth.login("hero@example.com", "a good password");

  assert.equal(await anteiku.data.get("gold"), null);
  await assert.rejects(anteiku.data.set("gold", 1, { version: 1 }), { code: "version_conflict", status: 409 });
});

test("the version and the other player go to the server", async () => {
  const { anteiku, calls } = client({ "/api/data/set": { body: { entry } }, "/api/data/list": { body: { entries: [entry] } }, "/api/data/increment": { body: { entry } } });

  await anteiku.auth.login("hero@example.com", "a good password");

  await anteiku.data.set("gold", 5, { version: 0 });
  assert.deepEqual(calls.at(-1).body, { key: "gold", value: 5, version: 0 });

  assert.deepEqual(await anteiku.data.list({ playerId: "2" }), [entry]);
  assert.deepEqual(calls.at(-1).body, { playerId: "2" });

  await anteiku.data.increment("gold");
  assert.deepEqual(calls.at(-1).body, { key: "gold", by: 1 });
});

test("a session that the server ended signs the player out", async () => {
  const { anteiku } = client({ "/api/data/list": { status: 401, body: { error: "token_expired" } } });

  await anteiku.auth.login("hero@example.com", "a good password");

  await assert.rejects(anteiku.data.list(), AnteikuError);
  assert.equal(anteiku.auth.currentPlayer, null);
});

test("every module keeps its own wish", async () => {
  const { anteiku } = client({ "/api/data/get": { body: { entry }, headers: { "X-Anteiku-Protocol": "udp" } }, "/api/players/me": { body: { player: session.player } } });

  await anteiku.auth.login("hero@example.com", "a good password");
  await anteiku.data.get("gold");
  await anteiku.auth.me();

  assert.equal(anteiku.preferredProtocolOf("data"), "udp");
  assert.equal(anteiku.preferredProtocolOf("auth"), "http");
  anteiku.close();
});

test("a plugin call sends the token and gives the result", async () => {
  const { anteiku, calls } = client({ "/api/plugins/call": { body: { result: { gold: 5 } } } });

  await anteiku.auth.login("hero@example.com", "a good password");

  assert.deepEqual(await anteiku.plugins.call("buy", { item: "sword" }), { gold: 5 });
  assert.deepEqual(calls.at(-1).body, { name: "buy", params: { item: "sword" } });
  assert.equal(calls.at(-1).headers.Authorization, "Bearer abc");
});

test("a fail of a plugin arrives as an error with its code", async () => {
  const { anteiku } = client({ "/api/plugins/call": { status: 422, body: { error: "not_enough_gold" } } });

  await assert.rejects(anteiku.plugins.call("buy"), { code: "not_enough_gold", status: 422 });
});

test("a public plugin works without a player", async () => {
  const { anteiku, calls } = client({ "/api/plugins/call": { body: { result: 1 } } });

  assert.equal(await anteiku.plugins.call("open"), 1);
  assert.equal(calls.at(-1).headers.Authorization, undefined);
});

test("a plugin with its own settings gets its own road", async () => {
  const lanes = [];
  const fetch = async (url, init) => {
    const path = new URL(url).pathname;
    const name = init.body ? JSON.parse(init.body).name : "";

    lanes.push(name);

    const headers = name === "own" ? { "X-Anteiku-Lane": "plugin:1", "X-Anteiku-Protocol": "websocket" } : {};

    return new Response(JSON.stringify(path === "/api/plugins/call" ? { result: name } : {}), { headers });
  };

  const anteiku = createClient({ url: "http://game.test", gameKey: "key", storage: memoryStorage(), fetch: alone(fetch) });

  assert.equal(await anteiku.plugins.call("own"), "own");
  assert.equal(await anteiku.plugins.call("shared"), "shared");

  // The wish of the plugin moves only its own road, the module stays where it was
  assert.equal(anteiku.preferredProtocolOf("plugins"), "http");
  assert.equal(anteiku.preferredProtocolOf("plugin:1"), "websocket");
  anteiku.close();
});
