import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { after, test } from "node:test";

import { compile } from "./compile.ts";
import type { KumiKind } from "./graph.ts";
import { importCode } from "./import.ts";

// Code turned into a graph turns back into code that does the same, and code Kumi can't draw says where

const luau = process.env.LUAU_COMPILE;
const folder = luau ? mkdtempSync(join(tmpdir(), "kumi-import-")) : "";
let count = 0;

after(() => folder && rmSync(folder, { recursive: true, force: true }));

// The numbers in the names of locals come from the order of the nodes, they differ between two graphs of the same code
const shape = (source: string) => source.replace(/\b([A-Za-z_]+?)\d+\b/g, "$1#");

function drawn(source: string, kind: KumiKind) {
  const imported = importCode(source, kind);

  assert.ok("graph" in imported, `the code draws: ${"error" in imported ? imported.error : ""}`);

  const compiled = compile(imported.graph, kind);

  assert.deepEqual(compiled.problems, [], `the drawn graph has nothing to fix:\n${compiled.source}`);

  if (luau) {
    const file = join(folder, `case${++count}.luau`);

    writeFileSync(file, compiled.source);

    const run = spawnSync(luau, ["--null", file], { encoding: "utf8" });

    assert.equal(run.status, 0, `Luau refused the code of the drawn graph:\n${run.stdout}${run.stderr}\n${compiled.source}`);
  }

  // Drawing the code of a drawn graph again changes nothing
  const again = importCode(compiled.source, kind);

  assert.ok("graph" in again);
  assert.equal(shape(compile(again.graph, kind).source), shape(compiled.source), "drawing it twice gives the same code");

  return { graph: imported.graph, source: compiled.source };
}

test("a call written by hand with locals, an if and a loop", () => {
  const { graph, source } = drawn(
    `
ansekai.rpc("addCoins", function(ctx, params)
  local coins = ansekai.data.get(ctx.player, "coins") or 0

  if params.amount > 100 then
    ansekai.fail("too_many")
  elseif params.amount < 0 then
    return "negative"
  else
    ansekai.log("adding")
  end

  for i = 1, 3 do
    coins += i
  end

  ansekai.data.set(ctx.player, "coins", coins + params.amount)
  return { coins = coins, who = ctx.player }
end, { public = false })
`,
    "plugin",
  );

  assert.ok(graph.nodes.some((node) => node.type === "rpc" && node.values?.name === "addCoins"));
  assert.ok(graph.nodes.some((node) => node.type === "sequence"), "lines after an if go on through a Sequence");
  assert.match(source, /ansekai\.fail\("too_many"\)/);
  assert.match(source, /for index = 1, 3 do/);
  assert.match(source, /ansekai\.data\.set\(ctx\.player, "coins"/);
});

test("names of the function are its own, the event knows them", () => {
  const { source } = drawn(`ansekai.rpc("hello", function(c, p) return p.name end)`, "plugin");

  assert.match(source, /function\(ctx, params\)/);
  assert.match(source, /params\)\["name"\]|params\.name|\(params\)\["name"\]/);
});

test("a loop with a world at the top keeps it in a variable and makes it in On start", () => {
  const { graph, source } = drawn(
    `
local world = ansekai.physics.world({ maxBodies = 32 })
local score = 0

ansekai.tick(function(ctx, seconds)
  world:step(seconds)
  score = score + 1
  ansekai.realtime.set("score", score)
end)
`,
    "loop",
  );

  assert.deepEqual(
    graph.variables.map((variable) => variable.name),
    ["world", "score"],
  );
  assert.ok(graph.nodes.some((node) => node.type === "start"), "the world is made in On start");
  assert.match(source, /ansekai\.start\(function\(ctx\)/);
  assert.match(source, /:step\(seconds\)/);
});

test("a room with every player and physics bodies", () => {
  drawn(
    `
ansekai.on("join", function(ctx, player)
  local world = ansekai.physics2d.world()
  local ball = world:addCircle({ radius = 0.5, position = vector.create(0, 5, 0) })
  ansekai.room.send(player, { hello = true })

  for _, other in ansekai.room.players() do
    ansekai.room.send(other, { joined = player })
  end

  ansekai.room.state.set("players/" .. player, { at = ball:position() })
end)

ansekai.tick(function(ctx, seconds) end)
`,
    "room",
  );
});

test("code Kumi wrote comes back as the same code", () => {
  const first = drawn(
    `
ansekai.rpc("sum", function(ctx, params)
  local total = 0
  for index = 1, params.n do
    total = total + index
  end
  return total
end, { public = true })
`,
    "plugin",
  );

  const second = importCode(first.source, "plugin");

  assert.ok("graph" in second);
  assert.equal(shape(compile(second.graph, "plugin").source), shape(first.source));
});

test("what Kumi can't draw names its line", () => {
  const cases: [string, number, RegExp][] = [
    ['ansekai.rpc("a", function()\n  while true do end\nend)', 2, /while/],
    ["local function helper()\nend", 1, /functions of your own/],
    ['ansekai.rpc("a", function()\n  total = 1\nend)', 2, /no variable of the graph/],
    ['ansekai.rpc("a", function()\n  do return end\n  ansekai.log(1)\nend)', 3, /never runs/],
    ['local x = 1\nprint("hi")', 2, /events like/],
    ['ansekai.rpc("a", function()\n  local list = { 1, 2 }\nend)', 2, /names as keys/],
    ['local world = ansekai.physics.world()\nansekai.rpc("a", function() end)', 1, /every call/],
  ];

  for (const [source, line, message] of cases) {
    const imported = importCode(source, source.includes("tick") ? "loop" : "plugin");

    assert.ok("error" in imported, `refused: ${source}`);
    assert.equal(imported.line, line, `${imported.error} for ${source}`);
    assert.match(imported.error, message);
  }
});
