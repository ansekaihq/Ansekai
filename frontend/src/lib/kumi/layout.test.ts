import assert from "node:assert/strict";
import { test } from "node:test";

import type { Graph, KumiKind } from "./graph.ts";
import { importCode } from "./import.ts";
import { guessSize, tidy } from "./layout.ts";

// A tidy graph has no node on top of another and every wire runs from left to right

function drawn(source: string, kind: KumiKind): Graph {
  const imported = importCode(source, kind);

  assert.ok("graph" in imported, "error" in imported ? imported.error : "");

  return imported.graph;
}

function checkTidy(graph: Graph) {
  const box = (id: string) => {
    const node = graph.nodes.find((item) => item.id === id)!;
    const size = guessSize(graph, id);

    return { left: node.x, top: node.y, right: node.x + size.width, bottom: node.y + size.height };
  };

  for (const [index, a] of graph.nodes.entries()) {
    for (const b of graph.nodes.slice(index + 1)) {
      const one = box(a.id);
      const two = box(b.id);
      const apart = one.right <= two.left || two.right <= one.left || one.bottom <= two.top || two.bottom <= one.top;

      assert.ok(apart, `${a.type} and ${b.type} lie on each other`);
    }
  }

  for (const edge of graph.edges) {
    assert.ok(box(edge.from).right <= box(edge.to).left, `the wire from ${edge.from} to ${edge.to} runs backwards`);
  }
}

test("a call with a branch, a loop and values of values lines up", () => {
  checkTidy(
    drawn(
      `
local coins = 0

ansekai.rpc("addCoins", function(ctx, params)
  coins = ansekai.data.get(ctx.player, "coins") or 0
  if params.amount > 100 then
    ansekai.fail("too_many")
  else
    ansekai.log("adding " .. tostring(params.amount))
  end
  for i = 1, 3 do
    coins += i
  end
  ansekai.data.set(ctx.player, "coins", coins + params.amount)
  return { coins = coins }
end)
`,
      "plugin",
    ),
  );
});

test("a room of physics with two events lines up", () => {
  checkTidy(
    drawn(
      `
local world = ansekai.physics2d.world()
local ball = nil

ansekai.start(function(ctx)
  world:addBox({ size = vector.create(20, 1, 0), position = vector.create(0, -0.5, 0), motion = "static" })
  ball = world:addCircle({ radius = 0.5, position = vector.create(0, 6, 0) })
end)

ansekai.tick(function(ctx, seconds)
  world:step(seconds)
  ansekai.room.state.set("ball", ball:position())
end)
`,
      "room",
    ),
  );
});

test("tidying a tidy graph moves nothing", () => {
  const graph = drawn(`ansekai.rpc("hi", function(ctx, params) return params.name end)`, "plugin");

  assert.deepEqual(tidy(graph).nodes, graph.nodes);
});
