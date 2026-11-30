// node --test: the watcher against servers and channels that are only pretended, nothing reaches the network
import assert from "node:assert/strict";
import { test } from "node:test";

import { watch } from "./worker.js";

const env = (state) => ({
  SERVERS: "https://main.test, https://node.test/",
  TELEGRAM_TOKEN: "1:token",
  TELEGRAM_CHAT: "-100",
  DISCORD_WEBHOOK: "https://discord.test/api/webhooks/1/x",
  STATE: {
    writes: 0,
    async get() {
      return state.value ? JSON.parse(state.value) : null;
    },
    async put(_key, value) {
      this.writes++;
      state.value = value;
    },
  },
});

// Servers answer as the map says: a status, or nothing for one that is down
function pretend(answers, sent) {
  globalThis.fetch = async (url, options) => {
    if (url.includes("telegram") || url.includes("discord")) {
      sent.push({ to: url.includes("telegram") ? "telegram" : "discord", text: JSON.parse(options.body).text ?? JSON.parse(options.body).content });
      return new Response("{}", { status: 200 });
    }

    const status = answers[new URL(url).host];

    if (!status) {
      throw new TypeError("fetch failed");
    }

    return new Response(JSON.stringify(status === 503 ? { status: "failing", failing: ["database"] } : { status: "ok" }), { status });
  };
}

test("a server that is down is told once, again after half an hour and once when it is back", async () => {
  const state = {};
  const sent = [];
  const now = Date.now;
  let clock = 1_000_000;
  Date.now = () => clock;

  try {
    const watched = env(state);
    pretend({ "main.test": 200, "node.test": 200 }, sent);
    await watch(watched, async () => {});
    assert.equal(sent.length, 0, "healthy servers say nothing");
    assert.equal(watched.STATE.writes, 0, "and write nothing");

    pretend({ "main.test": 200 }, sent);
    await watch(watched, async () => {});
    assert.deepEqual(sent.map((message) => message.to).sort(), ["discord", "telegram"]);
    assert.match(sent[0].text, /^Problem: https:\/\/node\.test is down\nIt can't be reached/);

    sent.length = 0;
    clock += 10 * 60_000;
    await watch(watched, async () => {});
    assert.equal(sent.length, 0, "no reminder before half an hour");
    const writes = watched.STATE.writes;

    clock += 21 * 60_000;
    await watch(watched, async () => {});
    assert.match(sent[0].text, /^Still a problem: https:\/\/node\.test is down/);
    assert.equal(watched.STATE.writes, writes + 1);

    sent.length = 0;
    pretend({ "main.test": 200, "node.test": 503 }, sent);
    await watch(watched, async () => {});
    assert.equal(sent.length, 0, "503 is still down");

    clock += 5 * 60_000;
    pretend({ "main.test": 200, "node.test": 200 }, sent);
    await watch(watched, async () => {});
    assert.match(sent[0].text, /^Resolved: https:\/\/node\.test answers again\nIt was down for 36 min/);
    assert.equal(state.value, "{}");
  } finally {
    Date.now = now;
  }
});

test("a server that answers one of its three asks isn't down, a 503 says what fails", async () => {
  const state = {};
  const sent = [];
  let asks = 0;

  pretend({}, sent);
  const failing = globalThis.fetch;
  globalThis.fetch = async (url, options) => {
    if (url.includes("main.test") && ++asks === 3) {
      return new Response("{}", { status: 200 });
    }

    return url.includes("node.test") ? new Response(JSON.stringify({ failing: ["database", "disk"] }), { status: 503 }) : failing(url, options);
  };

  await watch(env(state), async () => {});
  assert.equal(asks, 3);
  assert.equal(sent.length, 2, "only node.test is told, on both channels");
  assert.match(sent[0].text, /It answers 503, failing: database, disk\./);
});
