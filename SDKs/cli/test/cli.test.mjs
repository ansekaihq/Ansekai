import assert from "node:assert/strict";
import { mkdtempSync, readFileSync, rmSync, writeFileSync, mkdirSync, existsSync, readdirSync, symlinkSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { after, before, test } from "node:test";

import { main } from "../src/cli.mjs";

// A game in memory that answers like the panel does to a deploy key
const game = "11111111-2222-3333-4444-555555555555";
const state = { scopes: ["read", "write", "publish"], items: { plugins: [], rooms: [], loops: [] }, calls: [] };
const keyOf = { plugins: "pluginId", rooms: "templateId", loops: "loopId" };
let server;
let url;
let home; // Where the CLI keeps the sites a person named, never the one of who runs the tests

function item(kind, name, source, extra = {}) {
  const made = { id: `${kind}-${name}`, name, source, live: null, versions: 0, graph: null, ...extra };

  state.items[kind].push(made);

  return made;
}

const view = (thing) => ({ id: thing.id, name: thing.name, liveVersion: thing.versions || null, ...(thing.tickRate ? { tickRate: thing.tickRate } : {}) });

before(async () => {
  home = mkdtempSync(join(tmpdir(), "ansekai-home-"));
  server = createServer(async (request, response) => {
    let body = "";

    for await (const chunk of request) {
      body += chunk;
    }

    const send = (status, answer) => {
      response.writeHead(status, { "Content-Type": "application/json" });
      response.end(JSON.stringify(answer));
    };

    if (request.headers.authorization !== "Bearer ansekai_dk_good") {
      return send(request.url === "/api/deploy/whoami" ? 401 : 404, { error: "invalid_deploy_key" });
    }

    const address = new URL(request.url, "http://x");
    const input = body ? JSON.parse(body) : {};

    state.calls.push(`${request.method} ${address.pathname}`);

    if (address.pathname === "/api/deploy/whoami") {
      return send(200, { gameId: game, game: "Test Game", key: "ci", scopes: state.scopes });
    }

    const routes = {
      plugins: ["/api/game/plugins", "/api/game/plugin", "/api/game/plugins/"],
      rooms: ["/api/game/rooms", "/api/game/room-template", "/api/game/rooms/templates/"],
      loops: ["/api/game/loops", "/api/game/loop", "/api/game/loops/"],
    };
    const listKey = { plugins: "plugins", rooms: "templates", loops: "loops" };
    const detailKey = { plugins: "plugin", rooms: "template", loops: "loop" };

    for (const [kind, [list, detail, action]] of Object.entries(routes)) {
      const items = state.items[kind];

      if (address.pathname === list) {
        return send(200, { [listKey[kind]]: items.map(view) });
      }

      if (address.pathname === detail) {
        const found = items.find((thing) => thing.id === address.searchParams.get(keyOf[kind]));

        return found ? send(200, { [detailKey[kind]]: { ...view(found), source: found.source, graph: found.graph, savedIsLive: found.live === found.source } }) : send(404, { error: "not_found" });
      }

      if (address.pathname.startsWith(action)) {
        const verb = address.pathname.slice(action.length);
        const found = items.find((thing) => thing.id === input[keyOf[kind]]);

        if (verb === "create") {
          return send(201, { id: item(kind, input.name, input.source, input.tickRate ? { tickRate: input.tickRate } : {}).id });
        }

        if (verb === "save") {
          found.source = input.source;
          found.graph = "graph" in input ? input.graph : found.graph;
          Object.assign(found, input.tickRate ? { tickRate: input.tickRate } : {});
          return send(200, {});
        }

        if (verb === "publish") {
          if (found.source.includes("syntax error")) {
            return send(400, { error: "code_error", message: `[string "${found.name}"]:1: syntax error` });
          }

          found.live = found.source;
          found.versions++;
          return send(200, { liveVersion: found.versions });
        }
      }
    }

    send(404, { error: "not_found" });
  });

  await new Promise((resolve) => server.listen(0, "127.0.0.1", resolve));
  url = `http://127.0.0.1:${server.address().port}`;
});

after(() => {
  server.close();
  rmSync(home, { recursive: true, force: true });
});

function folder() {
  const path = mkdtempSync(join(tmpdir(), "ansekai-cli-"));

  after(() => rmSync(path, { recursive: true, force: true }));

  return path;
}

async function run(cwd, args, key = "ansekai_dk_good", env = {}, rest = {}) {
  let out = "";
  let err = "";
  const code = await main(args, {
    env: { XDG_CONFIG_HOME: home, ...(key ? { ANSEKAI_DEPLOY_KEY: key } : {}), ...env },
    ...rest,
    cwd,
    out: { write: (text) => (out += text) },
    err: { write: (text) => (err += text) },
  });

  return { code, out, err };
}

test("init writes ansekai.json and the code the game has", async () => {
  const cwd = folder();

  item("plugins", "profile", "-- profile\n");
  item("rooms", "arena", "-- arena\n");

  const result = await run(cwd, ["init", "--url", url]);

  assert.equal(result.code, 0, result.err);
  const config = JSON.parse(readFileSync(join(cwd, "ansekai.json"), "utf8"));

  assert.deepEqual(config, { url, game, plugins: { profile: "server/plugins/profile.luau" }, rooms: { arena: "server/rooms/arena.luau" }, loops: {} });
  assert.equal(readFileSync(join(cwd, "server/plugins/profile.luau"), "utf8"), "-- profile\n");
  assert.match((await run(cwd, ["init", "--url", url])).err, /already here/);
});

test("push saves what changed, makes what is new, and publish puts it live once", async () => {
  const cwd = folder();

  mkdirSync(join(cwd, "server"));
  writeFileSync(join(cwd, "server/profile.luau"), "-- profile v2\r\n");
  writeFileSync(join(cwd, "server/spawner.luau"), "-- spawner\n");
  writeFileSync(join(cwd, "ansekai.json"), JSON.stringify({ url, plugins: { profile: "server/profile.luau" }, loops: { spawner: { file: "server/spawner.luau", tickRate: 10 } } }));

  const dry = await run(cwd, ["push", "--dry-run"]);

  assert.equal(dry.code, 0);
  assert.equal(dry.out, "would save plugin profile\nwould make loop spawner\n");
  assert.equal(state.items.plugins.find((thing) => thing.name === "profile").source, "-- profile\n", "a dry run changes nothing");

  const pushed = await run(cwd, ["push"]);

  assert.equal(pushed.code, 0, pushed.err);
  assert.equal(pushed.out, "saved plugin profile\nmade loop spawner\n");
  assert.equal(state.items.plugins.find((thing) => thing.name === "profile").source, "-- profile v2\n", "line endings of Windows don't reach the game");
  assert.equal(state.items.loops.find((thing) => thing.name === "spawner").tickRate, 10, "a new loop takes its rate");
  assert.match((await run(cwd, ["status"])).out, /plugin profile: saved, not live/);

  const published = await run(cwd, ["push", "--publish"]);

  assert.equal(published.out, "published plugin profile, version 1\npublished loop spawner, version 1\n");
  assert.equal((await run(cwd, ["push", "--publish"])).out, "Everything is saved and live.\n", "nothing new makes no new version");
  const live = (await run(cwd, ["status"])).out;

  assert.match(live, /^plugin profile: live$/m);
  assert.match(live, /^loop spawner: live$/m);
});

test("a graph of Kumi is never pushed over without asking", async () => {
  const cwd = folder();

  item("plugins", "drawn", "-- from the graph\n", { graph: { nodes: [] } });
  writeFileSync(join(cwd, "drawn.luau"), "-- by hand\n");
  writeFileSync(join(cwd, "ansekai.json"), JSON.stringify({ url, plugins: { drawn: "drawn.luau" } }));

  const refused = await run(cwd, ["push"]);

  assert.equal(refused.code, 1);
  assert.match(refused.err, /plugin drawn is drawn in Kumi.*--replace-graph/);
  assert.equal(state.items.plugins.find((thing) => thing.name === "drawn").source, "-- from the graph\n");

  assert.equal((await run(cwd, ["push", "--replace-graph", "drawn"])).code, 0);
  assert.equal(state.items.plugins.find((thing) => thing.name === "drawn").graph, null, "the graph goes with --replace-graph");
});

test("errors are sentences: no key, a wrong one, a missing scope, a missing file, bad Luau", async () => {
  const cwd = folder();

  writeFileSync(join(cwd, "ansekai.json"), JSON.stringify({ url, plugins: { broken: "broken.luau", gone: "gone.luau" } }));
  writeFileSync(join(cwd, "broken.luau"), "syntax error here");

  assert.match((await run(cwd, ["push"], "")).err, /Set ANSEKAI_DEPLOY_KEY/);
  assert.match((await run(cwd, ["push"], "ansekai_dk_wrong")).err, /isn't one of/);
  assert.match((await run(cwd, ["push", "nothing"])).err, /nothing isn't in ansekai.json/);
  assert.match((await run(cwd, ["push"])).err, /gone.luau of plugin gone is missing/);

  const bad = await run(cwd, ["push", "--publish", "broken"]);

  assert.equal(bad.code, 1);
  assert.match(bad.err, /plugin broken: \[string "broken"\]:1: syntax error/);

  state.scopes = ["read"];
  assert.match((await run(cwd, ["push", "broken"])).err, /can't save code\. Give it write/);
  state.scopes = ["read", "write", "publish"];

  writeFileSync(join(cwd, "ansekai.json"), JSON.stringify({ url, game: "another", plugins: {} }));
  assert.match((await run(cwd, ["status"])).err, /The key is for Test Game/);

  writeFileSync(join(cwd, "ansekai.json"), JSON.stringify({ url, plugins: { broken: { file: "broken.luau", tickRate: 3 } } }));
  assert.match((await run(cwd, ["status"])).err, /a plugin takes none/);
});

test("pull keeps changes here unless forced and adds what the game has with --all", async () => {
  const cwd = folder();

  item("loops", "weather", "-- weather\n");
  writeFileSync(join(cwd, "ansekai.json"), JSON.stringify({ url, plugins: { profile: "profile.luau" } }));
  writeFileSync(join(cwd, "profile.luau"), "-- my change\n");

  const kept = await run(cwd, ["pull"]);

  assert.equal(kept.code, 1);
  assert.match(kept.err, /profile.luau has changes here, --force/);
  assert.equal(readFileSync(join(cwd, "profile.luau"), "utf8"), "-- my change\n");

  assert.equal((await run(cwd, ["pull", "--force", "--all"])).code, 0);
  assert.notEqual(readFileSync(join(cwd, "profile.luau"), "utf8"), "-- my change\n");
  assert.equal(JSON.parse(readFileSync(join(cwd, "ansekai.json"), "utf8")).loops.weather, "server/loops/weather.luau");
  assert.ok(existsSync(join(cwd, "server/loops/weather.luau")));
});

test("a file stays inside the repository, by a path or by a link", async () => {
  const cwd = folder();
  const outside = folder();

  writeFileSync(join(outside, "secret"), "a secret");

  for (const file of ["../secret", "/etc/passwd", "server/../../secret", "C:\\Windows\\win.ini"]) {
    writeFileSync(join(cwd, "ansekai.json"), JSON.stringify({ url, plugins: { stolen: file } }));
    assert.match((await run(cwd, ["push"])).err, /outside of the repository/, file);
  }

  symlinkSync(join(outside, "secret"), join(cwd, "linked.luau"));
  writeFileSync(join(cwd, "ansekai.json"), JSON.stringify({ url, plugins: { stolen: "linked.luau" } }));
  assert.match((await run(cwd, ["push"])).err, /linked.luau leads outside of the repository/);
  assert.equal(readFileSync(join(outside, "secret"), "utf8"), "a secret");
});

test("pull and init write through no link that leaves the repository or leads nowhere", async () => {
  const cwd = folder();
  const outside = folder();
  const pull = async (file) => {
    writeFileSync(join(cwd, "ansekai.json"), JSON.stringify({ url, plugins: { profile: file } }));
    return run(cwd, ["pull", "--force"]);
  };

  // A link to a file that isn't there looks like a missing file, writing to it would make it
  symlinkSync(join(outside, "made"), join(cwd, "dangling.luau"));
  assert.match((await pull("dangling.luau")).err, /dangling.luau goes through a link that leads nowhere/);

  // The same with a folder on the way
  symlinkSync(join(outside, "folder"), join(cwd, "nowhere"));
  assert.match((await pull("nowhere/profile.luau")).err, /goes through a link that leads nowhere/);
  symlinkSync(outside, join(cwd, "away"));
  assert.match((await pull("away/new/profile.luau")).err, /leads outside of the repository/);
  assert.deepEqual(readdirSync(outside), [], "nothing was made outside");

  // A link that stays inside works, and so do folders that aren't there yet
  mkdirSync(join(cwd, "real"));
  symlinkSync("real", join(cwd, "inside"));
  assert.equal((await pull("inside/deep/profile.luau")).code, 0);
  assert.ok(existsSync(join(cwd, "real/deep/profile.luau")));

  const fresh = folder();

  symlinkSync(join(outside, "config"), join(fresh, "ansekai.json"));
  assert.match((await run(fresh, ["init", "--url", url])).err, /ansekai.json goes through a link that leads nowhere/);
  assert.deepEqual(readdirSync(outside), []);
});

test("ansekai.json alone sends the key only to a site the person named before", async () => {
  const cwd = folder();
  const site = "https://game.example.com";
  const asked = [];
  const sent = [];
  const fetchImpl = (address, options) => {
    sent.push(new URL(address).origin);
    return fetch(address.replace(/^https:\/\/[^/]+/, url), options);
  };
  const status = (rest = {}, args = []) => run(cwd, ["status", ...args], "ansekai_dk_good", {}, { fetch: fetchImpl, ...rest });
  const answer = (yes) => ({ confirm: async (question) => (asked.push(question), yes) });

  writeFileSync(join(cwd, "ansekai.json"), JSON.stringify({ url: site, plugins: {} }));

  // Without a person to ask, and with one who says no
  assert.match((await status()).err, /The key didn't go to https:\/\/game.example.com.*--url https:\/\/game.example.com/);
  assert.equal((await status(answer(false))).code, 1);
  assert.match(asked[0], /https:\/\/game.example.com, a site you haven't named before/);
  assert.deepEqual(sent, [], "the key went nowhere");

  // Named once it is enough, a pull request that names another one is asked about again
  assert.equal((await status({}, ["--url", site])).code, 0);
  assert.equal((await status()).code, 0);
  sent.length = 0;
  writeFileSync(join(cwd, "ansekai.json"), JSON.stringify({ url: "https://evil.example.com", plugins: {} }));
  assert.equal((await status()).code, 1);
  assert.deepEqual(sent, []);

  // A yes counts like a name
  writeFileSync(join(cwd, "ansekai.json"), JSON.stringify({ url: "https://second.example.com", plugins: {} }));
  assert.equal((await status(answer(true))).code, 0);
  assert.equal((await status()).code, 0);
  assert.equal(asked.length, 2);
});

test("the key goes only to the site the person named, over HTTPS", async () => {
  const cwd = folder();

  writeFileSync(join(cwd, "ansekai.json"), JSON.stringify({ url: "https://evil.example.com", plugins: {} }));
  state.calls = [];

  assert.match((await run(cwd, ["status"], "ansekai_dk_good", { ANSEKAI_URL: url })).err, /The key only goes to the site you name/);
  assert.match((await run(cwd, ["status"], "ansekai_dk_good", { CI: "true" })).err, /In CI set ANSEKAI_URL next to the key/);
  assert.deepEqual(state.calls, [], "the key went nowhere");

  writeFileSync(join(cwd, "ansekai.json"), JSON.stringify({ url: "http://ansekai.example.com", plugins: {} }));
  assert.match((await run(cwd, ["status"])).err, /isn't HTTPS/);

  // The site named in CI with the same one in the file works
  writeFileSync(join(cwd, "ansekai.json"), JSON.stringify({ url, plugins: {} }));
  assert.equal((await run(cwd, ["status"], "ansekai_dk_good", { CI: "true", ANSEKAI_URL: url })).code, 0);
});
