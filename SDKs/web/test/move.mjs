import assert from "node:assert/strict";

import { createClient } from "../dist/index.js";

// Run by hand against a real server: node move.mjs url panel-cookie game-id key
// The client starts on HTTP and has to follow the panel to UDP, TCP and back
const [, , url, plain, cookie, gameId, gameKey] = process.argv;
const password = "a good password";
const email = `move${Date.now()}@example.com`;

async function setMode(mode) {
  const response = await fetch(`${plain}/api/game/module`, {
    method: "POST",
    headers: { "Content-Type": "application/json", cookie },
    body: JSON.stringify({ gameId, module: "auth", mode, delivery: "reliable", encryption: "chacha20_poly1305", keyExchange: "tls" }),
  });

  assert.equal(response.status, 200);
}

const anteiku = createClient({ url, gameKey });

await anteiku.auth.register(email, password);
assert.equal(anteiku.protocol, "http");
console.log("start", anteiku.protocol);

for (const mode of ["udp", "tcp", "udp", "http"]) {
  await setMode(mode);
  await anteiku.auth.me();
  await anteiku.auth.token();
  assert.equal(anteiku.preferredProtocol, mode);
  assert.equal((await anteiku.auth.me()).email, email);
  assert.equal(anteiku.protocol, mode);
  console.log("moved to", anteiku.protocol);
}

await setMode("udp");
await anteiku.auth.me();
await anteiku.auth.me();
assert.equal(anteiku.protocol, "udp");
await assert.rejects(anteiku.auth.login(email, "wrong password"), { code: "invalid_credentials" });
assert.equal((await anteiku.auth.login(email, password)).email, email);
await anteiku.auth.logout();
assert.equal(await anteiku.auth.me(), null);
console.log("errors and logout work on udp");

anteiku.close();
assert.equal(anteiku.protocol, "http");
console.log("ok");
