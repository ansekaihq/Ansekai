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

const ansekai = createClient({ url, gameKey });

await ansekai.auth.register(email, password);
assert.equal(ansekai.protocol, "http");
console.log("start", ansekai.protocol);

for (const mode of ["udp", "tcp", "udp", "http"]) {
  await setMode(mode);
  await ansekai.auth.me();
  await ansekai.auth.token();
  assert.equal(ansekai.preferredProtocol, mode);
  assert.equal((await ansekai.auth.me()).email, email);
  assert.equal(ansekai.protocol, mode);
  console.log("moved to", ansekai.protocol);
}

await setMode("udp");
await ansekai.auth.me();
await ansekai.auth.me();
assert.equal(ansekai.protocol, "udp");
await assert.rejects(ansekai.auth.login(email, "wrong password"), { code: "invalid_credentials" });
assert.equal((await ansekai.auth.login(email, password)).email, email);
await ansekai.auth.logout();
assert.equal(await ansekai.auth.me(), null);
console.log("errors and logout work on udp");

ansekai.close();
assert.equal(ansekai.protocol, "http");
console.log("ok");
