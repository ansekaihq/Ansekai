import assert from "node:assert/strict";
import { afterEach, beforeEach, test } from "node:test";

import { createClient, memoryStorage } from "../dist/index.js";

// A server from before networks has no home to tell, the client stays where it was pointed
const alone = (fetch) => (url, init) => (String(url).endsWith("/api/network/home") ? Promise.resolve(new Response("{}", { status: 404 })) : fetch(url, init));

const node = (path, value, version) => ({ path, value, version, updatedAt: "2026-03-21T10:00:00Z", access: "public" });

// Stands for the server end of a socket, every test says what the calls answer
class FakeSocket extends EventTarget {
  static all = [];
  static answers = {};
  OPEN = 1;
  readyState = 1;
  sent = [];

  constructor(url) {
    super();
    this.url = url;
    FakeSocket.all.push(this);
    queueMicrotask(() => this.dispatchEvent(new Event("open")));
  }

  send(text) {
    const call = JSON.parse(text);

    this.sent.push(call);

    const reply = FakeSocket.answers[call.method]?.(call) ?? { status: 200, body: {} };

    if (reply !== "silent") {
      queueMicrotask(() => this.dispatchEvent(new MessageEvent("message", { data: JSON.stringify({ id: call.id, reply }) })));
    }
  }

  push(change) {
    this.dispatchEvent(new MessageEvent("message", { data: JSON.stringify({ event: "realtime", deleted: false, ...change }) }));
  }

  close() {
    this.readyState = 3;
    queueMicrotask(() => this.dispatchEvent(new Event("close")));
  }
}

const realSocket = globalThis.WebSocket;
const wait = (ms = 5) => new Promise((resolve) => setTimeout(resolve, ms));

function client(fetch = async () => new Response("{}")) {
  return createClient({ url: "http://game.test", gameKey: "the key", storage: memoryStorage(), fetch: alone(fetch) });
}

beforeEach(() => {
  FakeSocket.all = [];
  FakeSocket.answers = { "realtime.subscribe": () => ({ status: 200, body: { entries: [], next: null, revision: 1 } }) };
  globalThis.WebSocket = FakeSocket;
});

afterEach(() => {
  globalThis.WebSocket = realSocket;
});

test("get works without a player and a missing path is null", async () => {
  const calls = [];
  const anteiku = client(async (url, init) => {
    calls.push({ path: new URL(url).pathname, headers: init.headers });

    return new Response(JSON.stringify(calls.length === 1 ? { node: node("config/version", "1.0.0", 3) } : { error: "path_not_found" }), { status: calls.length === 1 ? 200 : 404 });
  });

  assert.equal((await anteiku.realtime.get("config/version")).value, "1.0.0");
  assert.equal(calls[0].path, "/api/realtime/get");
  assert.equal(calls[0].headers.Authorization, undefined);
  assert.equal(await anteiku.realtime.get("nothing"), null);
});

test("set needs a player", async () => {
  await assert.rejects(client().realtime.set("rooms/1", 1), { code: "not_signed_in" });
});

test("subscribe opens a socket with the key in the address and shows what is there", async () => {
  FakeSocket.answers["realtime.subscribe"] = () => ({ status: 200, body: { entries: [node("config/version", "1.0.0", 3)], next: null, revision: 3 } });

  const anteiku = client();
  const heard = [];

  anteiku.realtime.subscribe("config", (change) => heard.push(change));
  await wait();

  assert.equal(FakeSocket.all.length, 1);
  assert.equal(FakeSocket.all[0].url, "ws://game.test/api/socket?key=the+key&module=realtime");
  assert.equal(anteiku.protocolOf("realtime"), "websocket");
  assert.equal(anteiku.protocolOf("auth"), "http");
  assert.deepEqual(heard, [{ path: "config/version", value: "1.0.0", deleted: false, revision: 3 }]);
  anteiku.close();
});

test("changes reach the right listeners once and old ones are dropped", async () => {
  const anteiku = client();
  const config = [];
  const version = [];

  anteiku.realtime.subscribe("config", (change) => config.push(change.value));
  anteiku.realtime.subscribe("config/version", (change) => version.push(change.value));
  await wait();

  const socket = FakeSocket.all[0];

  socket.push({ path: "config/version", value: "a", revision: 5 });
  socket.push({ path: "config/version", value: "a", revision: 5 });
  socket.push({ path: "config/version", value: "old", revision: 4 });
  socket.push({ path: "config/other", value: "b", revision: 6 });
  socket.push({ path: "configs", value: "c", revision: 7 });

  assert.deepEqual(config, ["a", "b"]);
  assert.deepEqual(version, ["a"]);
  assert.equal(FakeSocket.all.length, 1);
  anteiku.close();
});

test("the last stop closes the socket, a listener that left hears nothing", async () => {
  const anteiku = client();
  const heard = [];
  const stop = anteiku.realtime.subscribe("config", (change) => heard.push(change.value));

  await wait();
  stop();

  assert.equal(FakeSocket.all[0].readyState, 3);
  assert.equal(anteiku.protocolOf("realtime"), "http");
});

test("one of two stops only asks the server to forget that path", async () => {
  const anteiku = client();
  const stop = anteiku.realtime.subscribe("a", () => {});

  anteiku.realtime.subscribe("b", () => {});
  await wait();
  stop();
  await wait();

  assert.ok(FakeSocket.all[0].sent.some((call) => call.method === "realtime.unsubscribe" && call.params.path === "a"));
  assert.equal(FakeSocket.all[0].readyState, 1);
  anteiku.close();
});

test("a lost connection comes back, listens again and reports what was deleted", async (t) => {
  t.mock.timers.enable({ apis: ["setTimeout"] });

  let round = 0;

  FakeSocket.answers["realtime.subscribe"] = () => {
    round++;

    return { status: 200, body: { entries: round === 1 ? [node("a/1", 1, 2), node("a/2", 2, 3)] : [node("a/1", 9, 8)], next: null, revision: round === 1 ? 3 : 8 } };
  };

  const anteiku = client();
  const heard = [];

  anteiku.realtime.subscribe("a", (change) => heard.push([change.path, change.value, change.deleted]));

  for (let turn = 0; turn < 20; turn++) {
    await Promise.resolve();
  }

  FakeSocket.all[0].close();

  for (let turn = 0; turn < 20; turn++) {
    await Promise.resolve();
  }

  assert.equal(anteiku.protocolOf("realtime"), "http");
  t.mock.timers.tick(1000);

  for (let turn = 0; turn < 40; turn++) {
    await Promise.resolve();
  }

  assert.equal(FakeSocket.all.length, 2);
  assert.deepEqual(heard, [
    ["a/1", 1, false],
    ["a/2", 2, false],
    ["a/1", 9, false],
    ["a/2", null, true],
  ]);
  anteiku.close();
});

test("a ping shows a change that went missing", async (t) => {
  t.mock.timers.enable({ apis: ["setInterval"] });

  FakeSocket.answers["realtime.ping"] = () => ({ status: 200, body: { revision: 9 } });
  FakeSocket.answers["realtime.sync"] = (call) => {
    assert.equal(call.params.since, 1);

    return { status: 200, body: { revision: 9, reset: false, changes: [{ path: "a/1", value: 7, deleted: false, revision: 9 }] } };
  };

  const anteiku = client();
  const heard = [];

  anteiku.realtime.subscribe("a", (change) => heard.push(change.value));
  await wait();
  t.mock.timers.tick(20000);
  await wait();

  assert.deepEqual(heard, [7]);
  anteiku.close();
});

test("a ping that gets no answer starts over, a refusal doesn't", async (t) => {
  t.mock.timers.enable({ apis: ["setInterval"] });

  FakeSocket.answers["realtime.ping"] = () => ({ status: 403, body: { error: "sdk_disabled" } });

  const anteiku = client();

  anteiku.realtime.subscribe("a", () => {});
  await wait();
  t.mock.timers.tick(20000);
  await wait();

  assert.equal(FakeSocket.all[0].readyState, 1);
  anteiku.close();
});

test("a server that wants http doesn't end a live connection", async () => {
  FakeSocket.answers["realtime.get"] = () => ({ status: 200, body: { node: node("a", 1, 2) }, protocol: "http" });

  const anteiku = client();

  anteiku.realtime.subscribe("a", () => {});
  await wait();
  await anteiku.realtime.get("a");
  await wait();

  assert.equal(anteiku.preferredProtocolOf("realtime"), "http");
  assert.equal(anteiku.protocolOf("realtime"), "websocket");
  assert.equal(FakeSocket.all[0].readyState, 1);
  anteiku.close();
});

test("a module that refuses http moves the call to its connection and sends it again", async () => {
  FakeSocket.answers["realtime.get"] = () => ({ status: 200, body: { node: node("a", 1, 2) } });

  const calls = [];
  const anteiku = client(async (url) => {
    calls.push(new URL(url).pathname);

    return new Response(JSON.stringify({ error: "wrong_connection", protocol: "websocket" }), { status: 403, headers: { "X-Anteiku-Protocol": "websocket" } });
  });

  assert.equal((await anteiku.realtime.get("a")).value, 1);
  assert.deepEqual(calls, ["/api/realtime/get"]);
  assert.equal(anteiku.protocolOf("realtime"), "websocket");
  anteiku.close();
});

test("a connection that can't be reached gives the error once", async () => {
  const calls = [];
  const anteiku = client(async (url) => {
    calls.push(new URL(url).pathname);

    return new Response(JSON.stringify({ error: "wrong_connection", protocol: "udp" }), { status: 403, headers: { "X-Anteiku-Protocol": "udp" } });
  });

  globalThis.WebSocket = FakeSocket;

  await assert.rejects(anteiku.realtime.get("a"), { code: "wrong_connection" });

  // Node tries to open the udp session, the call itself never goes twice
  assert.equal(calls.filter((path) => path === "/api/realtime/get").length, 1);
  anteiku.close();
});
