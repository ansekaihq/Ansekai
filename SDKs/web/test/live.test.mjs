import assert from "node:assert/strict";
import { test } from "node:test";

import { createClient } from "../dist/index.js";

// Runs against a real server when ANSEKAI_URL and ANSEKAI_KEY are set
const url = process.env.ANSEKAI_URL;
const gameKey = process.env.ANSEKAI_KEY;

test("the whole auth flow on a real server", { skip: !url || !gameKey }, async () => {
  const email = `player${Date.now()}@example.com`;
  const password = "a good password";
  const ansekai = createClient({ url, gameKey });

  const player = await ansekai.auth.register(email, password);

  assert.equal(player.email, email);
  assert.deepEqual(await ansekai.auth.me(), player);

  await assert.rejects(ansekai.auth.register(email, password), { code: "email_taken", status: 409 });

  await ansekai.auth.logout();
  assert.equal(await ansekai.auth.me(), null);

  await assert.rejects(ansekai.auth.login(email, "wrong password"), { code: "invalid_credentials" });
  assert.deepEqual(await ansekai.auth.login(email, password), player);

  await ansekai.auth.logout();

  const stranger = createClient({ url, gameKey: "wrong" });

  await assert.rejects(stranger.auth.login(email, password), { code: "invalid_key", status: 401 });
});

test("the whole data flow on a real server", { skip: !url || !gameKey }, async () => {
  const ansekai = createClient({ url, gameKey });

  await ansekai.auth.register(`data${Date.now()}@example.com`, "a good password");

  assert.equal(await ansekai.data.get("coins"), null);

  const first = await ansekai.data.set("hero", { level: 3 }, { version: 0 });

  assert.equal(first.version, 1);
  assert.deepEqual((await ansekai.data.get("hero")).value, { level: 3 });

  await assert.rejects(ansekai.data.set("hero", {}, { version: 0 }), { code: "version_conflict" });
  assert.equal((await ansekai.data.increment("coins", 5)).value, 5);
  assert.equal((await ansekai.data.increment("coins", 2)).value, 7);
  assert.deepEqual((await ansekai.data.list()).map((entry) => entry.key), ["coins", "hero"]);

  await ansekai.data.delete("coins");
  assert.equal(await ansekai.data.get("coins"), null);
  ansekai.close();
});

const later = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

test("a change reaches a listener on a real server", { skip: !url || !gameKey || !process.env.ANSEKAI_PANEL }, async (t) => {
  const [panel, gameId, cookie] = process.env.ANSEKAI_PANEL.split(" ");
  const write = (path, value) =>
    fetch(`${panel}/api/game/realtime/set`, { method: "POST", headers: { "Content-Type": "application/json", cookie }, body: JSON.stringify({ gameId, path, value }) });

  const root = `live${Date.now()}`;

  await write(`${root}/one`, 1);

  const ansekai = createClient({ url, gameKey });
  const heard = [];

  t.after(() => ansekai.close());

  ansekai.realtime.subscribe(root, (change) => heard.push(change.value));

  await later(200);
  assert.deepEqual(heard, [1]);
  assert.equal(ansekai.protocolOf("realtime"), "websocket");

  await write(`${root}/two`, 2);
  await later(200);
  assert.deepEqual(heard, [1, 2]);
  assert.equal((await ansekai.realtime.get(`${root}/two`)).value, 2);
});
