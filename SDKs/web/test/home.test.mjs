import assert from "node:assert/strict";
import { test } from "node:test";

import { createClient, memoryStorage } from "../dist/index.js";

const player = { id: "1", email: "hero@example.com" };

// Servers of a network in memory, each one by its address
function network(servers) {
  const calls = [];

  const fetch = async (url) => {
    const address = new URL(url);

    calls.push(`${address.origin}${address.pathname}`);

    const server = servers[address.origin];

    if (!server) {
      throw new TypeError("fetch failed");
    }

    const answer = server[address.pathname] ?? { status: 404, body: { error: "not_found" } };

    return new Response(JSON.stringify(answer.body ?? {}), { status: answer.status ?? 200 });
  };

  return { fetch, calls };
}

const login = { body: { player, token: "t" } };

test("the client asks where its game lives and goes there", async () => {
  const { fetch, calls } = network({
    "http://main.test": { "/api/network/home": { body: { home: "https://eu.main.test/", region: "Europe" } } },
    "https://eu.main.test": { "/api/players/login": login },
  });
  const storage = memoryStorage();
  const anteiku = createClient({ url: "http://main.test", gameKey: "key", storage, fetch });

  assert.deepEqual(await anteiku.auth.login("hero@example.com", "secret pass"), player);
  assert.deepEqual(calls, ["http://main.test/api/network/home", "https://eu.main.test/api/players/login"]);
  assert.equal(await storage.get("anteiku.home.key"), "https://eu.main.test");
});

test("a remembered home is used without asking", async () => {
  const { fetch, calls } = network({ "https://eu.main.test": { "/api/players/login": login } });
  const storage = memoryStorage();

  await storage.set("anteiku.home.key", "https://eu.main.test");

  const anteiku = createClient({ url: "http://main.test", gameKey: "key", storage, fetch });

  await anteiku.auth.login("hero@example.com", "secret pass");
  assert.deepEqual(calls, ["https://eu.main.test/api/players/login"]);
});

test("a server that says the game is elsewhere sends the call there once", async () => {
  const { fetch, calls } = network({
    "http://main.test": {
      "/api/network/home": { status: 404 },
      "/api/players/login": { status: 421, body: { error: "wrong_home", home: "https://eu.main.test" } },
    },
    "https://eu.main.test": { "/api/players/login": login },
  });
  const anteiku = createClient({ url: "http://main.test", gameKey: "key", storage: memoryStorage(), fetch });

  await anteiku.auth.login("hero@example.com", "secret pass");
  assert.deepEqual(calls, ["http://main.test/api/network/home", "http://main.test/api/players/login", "https://eu.main.test/api/players/login"]);
});

test("a remembered home that doesn't answer is asked about again", async () => {
  const { fetch, calls } = network({
    "http://main.test": { "/api/network/home": { body: { home: "https://tr.main.test" } } },
    "https://tr.main.test": { "/api/players/login": login },
  });
  const storage = memoryStorage();

  await storage.set("anteiku.home.key", "https://gone.main.test");

  const anteiku = createClient({ url: "http://main.test", gameKey: "key", storage, fetch });

  await anteiku.auth.login("hero@example.com", "secret pass");
  assert.deepEqual(calls, ["https://gone.main.test/api/players/login", "http://main.test/api/network/home", "https://tr.main.test/api/players/login"]);
  assert.equal(await storage.get("anteiku.home.key"), "https://tr.main.test");
});

test("a game of the main stays on the address it was given", async () => {
  const { fetch, calls } = network({
    "http://main.test": { "/api/network/home": { body: { home: "", region: "Default" } }, "/api/players/login": login },
  });
  const anteiku = createClient({ url: "http://main.test", gameKey: "key", storage: memoryStorage(), fetch });

  await anteiku.auth.login("hero@example.com", "secret pass");
  assert.deepEqual(calls, ["http://main.test/api/network/home", "http://main.test/api/players/login"]);
});
