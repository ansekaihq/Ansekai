import assert from "node:assert/strict";
import { test } from "node:test";

import { AnteikuError, createClient, memoryStorage } from "../dist/index.js";

// A server from before networks has no home to tell, the client stays where it was pointed
const alone = (fetch) => (url, init) => (String(url).endsWith("/api/network/home") ? Promise.resolve(new Response("{}", { status: 404 })) : fetch(url, init));

const player = { id: "1", email: "hero@example.com" };

// A server in memory, every test says what it answers
function fakeServer(answers, headers = {}) {
  const calls = [];

  const fetch = async (url, init) => {
    calls.push({ path: new URL(url).pathname, ...init, headers: init.headers });

    const answer = answers[new URL(url).pathname];

    if (answer instanceof Error) {
      throw answer;
    }

    return new Response(JSON.stringify(answer?.body ?? {}), { status: answer?.status ?? 200, headers });
  };

  return { fetch, calls };
}

function client(answers, storage = memoryStorage()) {
  const server = fakeServer(answers);

  return { anteiku: createClient({ url: "http://game.test/", gameKey: "key", storage, fetch: alone(server.fetch) }), server, storage };
}

test("login keeps the session and sends the key", async () => {
  const { anteiku, server } = client({ "/api/players/login": { body: { player, token: "t" } } });

  assert.deepEqual(await anteiku.auth.login("hero@example.com", "secret pass"), player);
  assert.deepEqual(anteiku.auth.currentPlayer, player);
  assert.equal(await anteiku.auth.token(), "t");
  assert.equal(server.calls[0].headers["X-Anteiku-Key"], "key");
  assert.equal(server.calls[0].path, "/api/players/login");
  assert.deepEqual(JSON.parse(server.calls[0].body), { email: "hero@example.com", password: "secret pass" });
});

test("a saved session comes back and goes with the token", async () => {
  const storage = memoryStorage();
  const first = client({ "/api/players/register": { status: 201, body: { player, token: "t" } } }, storage);

  await first.anteiku.auth.register("hero@example.com", "secret pass");

  const second = client({ "/api/players/me": { body: { player } } }, storage);

  assert.equal(second.anteiku.auth.currentPlayer, null);
  assert.deepEqual(await second.anteiku.auth.me(), player);
  assert.equal(second.server.calls[0].headers.Authorization, "Bearer t");
  assert.deepEqual(second.anteiku.auth.currentPlayer, player);
});

test("an unknown session ends without an error", async () => {
  const storage = memoryStorage();

  await storage.set("anteiku.key.session", JSON.stringify({ token: "old", player }));

  const { anteiku } = client({ "/api/players/me": { status: 401, body: { error: "not_signed_in" } } }, storage);

  assert.equal(await anteiku.auth.me(), null);
  assert.equal(anteiku.auth.currentPlayer, null);
  assert.equal(await storage.get("anteiku.key.session"), null);
});

test("an expired session says so once and signs out", async () => {
  const storage = memoryStorage();

  await storage.set("anteiku.key.session", JSON.stringify({ token: "old", player, expiresAt: "2020-01-01T00:00:00Z" }));

  const { anteiku } = client({ "/api/players/me": { status: 401, body: { error: "token_expired" } } }, storage);
  const heard = [];

  anteiku.auth.onChange((value) => heard.push(value?.email ?? null));

  await assert.rejects(anteiku.auth.me(), { code: "token_expired", status: 401 });

  assert.equal(anteiku.auth.currentPlayer, null);
  assert.equal(anteiku.auth.expiresAt, null);
  assert.equal(await storage.get("anteiku.key.session"), null);
  assert.equal(await anteiku.auth.me(), null);
  assert.equal(heard.at(-1), null);
});

test("login tells when the session ends", async () => {
  const { anteiku } = client({ "/api/players/login": { body: { player, token: "t", expiresAt: "2030-05-01T10:00:00Z" } } });

  await anteiku.auth.login("a@b.co", "x");

  assert.equal(anteiku.auth.expiresAt.toISOString(), "2030-05-01T10:00:00.000Z");
});

test("a session without an end has no date", async () => {
  const { anteiku } = client({ "/api/players/login": { body: { player, token: "t", expiresAt: null } } });

  await anteiku.auth.login("a@b.co", "x");

  assert.equal(anteiku.auth.expiresAt, null);
  assert.deepEqual(anteiku.auth.currentPlayer, player);
});

test("a server problem doesn't sign the player out", async () => {
  const storage = memoryStorage();

  await storage.set("anteiku.key.session", JSON.stringify({ token: "t", player }));

  const { anteiku } = client({ "/api/players/me": { status: 500, body: { error: "server_error" } } }, storage);

  await assert.rejects(anteiku.auth.me(), { code: "server_error", status: 500 });
  assert.equal(await anteiku.auth.token(), "t");
});

test("a broken saved session is dropped", async () => {
  const storage = memoryStorage();

  await storage.set("anteiku.key.session", "not json");

  const { anteiku } = client({}, storage);

  assert.equal(await anteiku.auth.me(), null);
  assert.equal(await storage.get("anteiku.key.session"), null);
});

test("logout clears the device even if the server is gone", async () => {
  const storage = memoryStorage();

  await storage.set("anteiku.key.session", JSON.stringify({ token: "t", player }));

  const { anteiku } = client({ "/api/players/logout": new TypeError("no network") }, storage);

  await assert.rejects(anteiku.auth.logout(), { code: "network_error" });
  assert.equal(anteiku.auth.currentPlayer, null);
  assert.equal(await storage.get("anteiku.key.session"), null);
});

test("errors carry the code and the wait", async () => {
  const { anteiku } = client({ "/api/players/login": { status: 429, body: { error: "rate_limited", retryAfter: 30 } } });

  await assert.rejects(anteiku.auth.login("a@b.co", "x"), (error) => {
    assert.ok(error instanceof AnteikuError);
    assert.equal(error.code, "rate_limited");
    assert.equal(error.status, 429);
    assert.equal(error.retryAfter, 30);
    assert.match(error.message, /Too many/);

    return true;
  });
});

test("a body that isn't JSON is still an error", async () => {
  const fetch = async () => new Response("<html>", { status: 502 });
  const anteiku = createClient({ url: "http://game.test", gameKey: "key", fetch: alone(fetch) });

  await assert.rejects(anteiku.auth.login("a@b.co", "x"), { code: "server_error", status: 502 });
});

test("a slow server times out", async () => {
  const fetch = (_, init) => new Promise((_, reject) => init.signal.addEventListener("abort", () => reject(init.signal.reason)));
  const anteiku = createClient({ url: "http://game.test", gameKey: "key", fetch: alone(fetch), timeoutMs: 20 });

  // No socket is open here, without this Node would leave before the timeout fires
  const alive = setInterval(() => {}, 1000);

  await assert.rejects(anteiku.auth.login("a@b.co", "x"), { code: "timeout" });

  clearInterval(alive);
});

test("listeners hear every change and can leave", async () => {
  const { anteiku } = client({ "/api/players/login": { body: { player, token: "t" } }, "/api/players/logout": { body: {} } });
  const heard = [];

  const stop = anteiku.auth.onChange((value) => heard.push(value?.email ?? null));

  await anteiku.auth.token();
  await new Promise((done) => setTimeout(done));
  await anteiku.auth.login("hero@example.com", "secret pass");
  await anteiku.auth.logout();
  stop();
  await anteiku.auth.login("hero@example.com", "secret pass");

  assert.deepEqual(heard, [null, "hero@example.com", null]);
});

test("the url can end with a slash", async () => {
  const { anteiku, server } = client({ "/api/players/login": { body: { player, token: "t" } } });

  await anteiku.auth.login("a@b.co", "x");

  assert.equal(server.calls[0].path, "/api/players/login");
});

test("a client needs a url and a key", () => {
  assert.throws(() => createClient({ url: "", gameKey: "key" }), AnteikuError);
});

test("a client that can't move stays on http and remembers the wish", async () => {
  const server = fakeServer({ "/api/players/login": { body: { player, token: "t" } } }, { "X-Anteiku-Protocol": "udp" });
  const anteiku = createClient({ url: "http://game.test", gameKey: "key", fetch: alone(server.fetch) });

  await anteiku.auth.login("a@b.co", "x");

  // The session call fails here, a failed move must not break the login
  await anteiku.auth.token();
  await new Promise((done) => setTimeout(done, 20));

  assert.equal(anteiku.preferredProtocol, "udp");
  assert.equal(anteiku.protocol, "http");
  assert.deepEqual(anteiku.auth.currentPlayer, player);
});

test("no header means http is the right road", async () => {
  const { anteiku } = client({ "/api/players/login": { body: { player, token: "t" } } });

  await anteiku.auth.login("a@b.co", "x");

  assert.equal(anteiku.preferredProtocol, "http");
  assert.equal(anteiku.protocol, "http");
});

test("a refused call still says where the module wants the client", async () => {
  const server = fakeServer({ "/api/players/login": { status: 401, body: { error: "invalid_credentials" } } }, { "X-Anteiku-Protocol": "udp" });
  const anteiku = createClient({ url: "http://game.test", gameKey: "key", storage: memoryStorage(), fetch: alone(server.fetch) });

  await assert.rejects(anteiku.auth.login("hero@example.com", "wrong"), { code: "invalid_credentials" });

  assert.equal(anteiku.preferredProtocol, "udp");
  anteiku.close();
});

test("a guest becomes an account and stays signed in", async () => {
  const guest = { id: "7", email: null, guest: true };
  const account = { id: "7", email: "hero@example.com", guest: false };
  const { anteiku, server } = client({ "/api/players/guest": { status: 201, body: { player: guest, token: "g" } }, "/api/players/upgrade": { body: { player: account } } });
  const seen = [];

  anteiku.auth.onChange((current) => seen.push(current));

  assert.deepEqual(await anteiku.auth.guest(), guest);
  assert.equal(await anteiku.auth.token(), "g");

  assert.deepEqual(await anteiku.auth.upgrade("hero@example.com", "secret pass"), account);
  assert.equal(server.calls.at(-1).path, "/api/players/upgrade");
  assert.equal(server.calls.at(-1).headers.Authorization, "Bearer g");
  assert.deepEqual(JSON.parse(server.calls.at(-1).body), { email: "hero@example.com", password: "secret pass" });
  assert.deepEqual(anteiku.auth.currentPlayer, account);
  assert.equal(await anteiku.auth.token(), "g");
  assert.deepEqual(seen.at(-1), account);
});

test("an upgrade needs a player", async () => {
  const { anteiku, server } = client({});

  await assert.rejects(anteiku.auth.upgrade("hero@example.com", "secret pass"), { code: "not_signed_in" });
  assert.equal(server.calls.length, 0);
});
