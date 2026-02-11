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
