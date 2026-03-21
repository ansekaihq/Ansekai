import assert from "node:assert/strict";
import { test } from "node:test";

import { createClient } from "../dist/index.js";

// Runs against a real server when ANTEIKU_URL and ANTEIKU_KEY are set
const url = process.env.ANTEIKU_URL;
const gameKey = process.env.ANTEIKU_KEY;

test("the whole auth flow on a real server", { skip: !url || !gameKey }, async () => {
  const email = `player${Date.now()}@example.com`;
  const password = "a good password";
  const anteiku = createClient({ url, gameKey });

  const player = await anteiku.auth.register(email, password);

  assert.equal(player.email, email);
  assert.deepEqual(await anteiku.auth.me(), player);

  await assert.rejects(anteiku.auth.register(email, password), { code: "email_taken", status: 409 });

  await anteiku.auth.logout();
  assert.equal(await anteiku.auth.me(), null);

  await assert.rejects(anteiku.auth.login(email, "wrong password"), { code: "invalid_credentials" });
  assert.deepEqual(await anteiku.auth.login(email, password), player);

  await anteiku.auth.logout();

  const stranger = createClient({ url, gameKey: "wrong" });

  await assert.rejects(stranger.auth.login(email, password), { code: "invalid_key", status: 401 });
});

test("the whole data flow on a real server", { skip: !url || !gameKey }, async () => {
  const anteiku = createClient({ url, gameKey });

  await anteiku.auth.register(`data${Date.now()}@example.com`, "a good password");

  assert.equal(await anteiku.data.get("coins"), null);

  const first = await anteiku.data.set("hero", { level: 3 }, { version: 0 });

  assert.equal(first.version, 1);
  assert.deepEqual((await anteiku.data.get("hero")).value, { level: 3 });

  await assert.rejects(anteiku.data.set("hero", {}, { version: 0 }), { code: "version_conflict" });
  assert.equal((await anteiku.data.increment("coins", 5)).value, 5);
  assert.equal((await anteiku.data.increment("coins", 2)).value, 7);
  assert.deepEqual((await anteiku.data.list()).map((entry) => entry.key), ["coins", "hero"]);

  await anteiku.data.delete("coins");
  assert.equal(await anteiku.data.get("coins"), null);
  anteiku.close();
});
