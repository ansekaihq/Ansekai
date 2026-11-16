import assert from "node:assert/strict";
import { test } from "node:test";

import { AnsekaiError } from "../dist/errors.js";
import { Connection } from "../dist/transport.js";

// A module on TCP or UDP names what a browser takes instead, the connection follows that list in order

const settle = () => new Promise((resolve) => setTimeout(resolve, 10));

function road(protocol, answer = { body: "ok" }) {
  return { protocol, send: async () => answer, close: () => {} };
}

// An opener that remembers what it was asked for, the protocols in failing never open
function opener(failing = []) {
  const asked = [];
  const open = async (protocol) => {
    asked.push(protocol);

    if (failing.includes(protocol)) {
      throw new AnsekaiError("network_error");
    }

    return road(protocol);
  };

  return { asked, open };
}

test("a browser takes webtransport for a udp module and falls back to the websocket", async () => {
  const { asked, open } = opener(["webtransport"]);
  const connection = new Connection(road("http", { body: "ok", protocol: "udp", browser: ["webtransport", "websocket"] }), open, ["websocket", "webtransport"]);

  await connection.send({ method: "data.get" });
  await settle();

  assert.deepEqual(asked, ["webtransport", "websocket"]);
  assert.equal(connection.protocolOf("data"), "websocket");
  assert.equal(connection.preferredProtocolOf("data"), "udp");
});

test("only the websocket when the module names only that", async () => {
  const { asked, open } = opener();
  const connection = new Connection(road("http", { body: "ok", protocol: "tcp", browser: ["websocket"] }), open, ["websocket", "webtransport"]);

  await connection.send({ method: "data.get" });
  await settle();

  assert.deepEqual(asked, ["websocket"]);
  assert.equal(connection.protocolOf("data"), "websocket");
});

test("a browser without webtransport skips it", async () => {
  const { asked, open } = opener();
  const connection = new Connection(road("http", { body: "ok", protocol: "udp", browser: ["webtransport", "websocket"] }), open, ["websocket"]);

  await connection.send({ method: "data.get" });
  await settle();

  assert.deepEqual(asked, ["websocket"]);
});

test("a server that names nothing for browsers leaves them on http", async () => {
  const { asked, open } = opener();
  const connection = new Connection(road("http", { body: "ok", protocol: "udp" }), open, ["websocket", "webtransport"]);

  await connection.send({ method: "data.get" });
  await settle();

  assert.deepEqual(asked, []);
  assert.equal(connection.protocolOf("data"), "http");
});

test("node reaches udp itself and ignores the browser list", async () => {
  const { asked, open } = opener();
  const connection = new Connection(road("http", { body: "ok", protocol: "udp", browser: ["websocket"] }), open, ["websocket", "tcp", "udp"]);

  await connection.send({ method: "data.get" });
  await settle();

  assert.deepEqual(asked, ["udp"]);
});

test("a module that only takes udp lets the browser in on its fallback and the call goes again there", async () => {
  const refused = new AnsekaiError("wrong_connection", 403);

  refused.protocol = "udp";
  refused.browser = ["websocket"];

  const http = { protocol: "http", send: async () => { throw refused; }, close: () => {} };
  const connection = new Connection(http, async (protocol) => road(protocol, { body: "on the websocket" }), ["websocket"]);

  assert.equal(await connection.send({ method: "data.get" }), "on the websocket");
  assert.equal(connection.protocolOf("data"), "websocket");
});
