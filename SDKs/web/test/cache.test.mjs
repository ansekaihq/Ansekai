import assert from "node:assert/strict";
import { test } from "node:test";

import { createClient, memoryStorage } from "../dist/index.js";

// A server from before networks has no home to tell, the client stays where it was pointed
const alone = (fetch) => (url, init) => (String(url).endsWith("/api/network/home") ? Promise.resolve(new Response("{}", { status: 404 })) : fetch(url, init));

const session = { token: "abc", player: { id: "1", email: "hero@example.com" }, expiresAt: null };
const entry = { key: "room", value: 5, tier: "memory", expiresAt: null };

function client(answers) {
  const calls = [];

  const fetch = async (url, init) => {
    const path = new URL(url).pathname;

    calls.push({ path, body: init.body ? JSON.parse(init.body) : undefined });

    const answer = path === "/api/players/login" ? { body: session } : answers[path];

    return new Response(JSON.stringify(answer?.body ?? {}), { status: answer?.status ?? 200 });
  };

  return { ansekai: createClient({ url: "http://game.test", gameKey: "key", storage: memoryStorage(), fetch: alone(fetch) }), calls };
}

test("the cache needs a player", async () => {
  const { ansekai, calls } = client({});

  await assert.rejects(ansekai.cache.get("room"), { code: "not_signed_in" });
  assert.equal(calls.length, 0);
});

test("the tier and the end go to the server", async () => {
  const { ansekai, calls } = client({ "/api/cache/set": { body: { entry } }, "/api/cache/increment": { body: { entry } } });

  await ansekai.auth.login("hero@example.com", "a good password");

  assert.deepEqual(await ansekai.cache.set("room", 5, { tier: "disk", ttl: 60 }), entry);
  assert.deepEqual(calls.at(-1), { path: "/api/cache/set", body: { key: "room", value: 5, tier: "disk", ttl: 60 } });

  await ansekai.cache.increment("hits", 2, { tier: "memory" });
  assert.deepEqual(calls.at(-1).body, { key: "hits", by: 2, tier: "memory" });
});

test("missing keys and taken keys are answers, not errors", async () => {
  const { ansekai, calls } = client({
    "/api/cache/get": { status: 404, body: { error: "key_not_found" } },
    "/api/cache/delete": { status: 404, body: { error: "key_not_found" } },
    "/api/cache/set": { status: 409, body: { error: "key_exists" } },
  });

  await ansekai.auth.login("hero@example.com", "a good password");

  assert.equal(await ansekai.cache.get("room", { shared: true }), null);
  assert.deepEqual(calls.at(-1).body, { key: "room", shared: true });
  assert.equal(await ansekai.cache.delete("room"), false);
  assert.equal(await ansekai.cache.setIfAbsent("lock", 1), false);
  assert.deepEqual(calls.at(-1).body, { key: "lock", value: 1, onlyIfAbsent: true });
});
