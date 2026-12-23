import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { after, test } from "node:test";

import { compile as compileGraph, nodeOfError, type Compiled } from "./compile.ts";
import type { Graph, GraphNode, Value } from "./graph.ts";
import { luauString, nodeDefs } from "./nodes.ts";

let next = 0;

// With LUAU_COMPILE pointing at luau-compile, every piece of code Kumi writes goes through the real compiler of Luau
const luau = process.env.LUAU_COMPILE;
const folder = luau ? mkdtempSync(join(tmpdir(), "kumi-")) : "";

after(() => folder && rmSync(folder, { recursive: true, force: true }));

function compile(...args: Parameters<typeof compileGraph>): Compiled {
  const compiled = compileGraph(...args);

  if (luau) {
    const file = join(folder, `case${++next}.luau`);

    writeFileSync(file, compiled.source);

    const run = spawnSync(luau, ["--null", file], { encoding: "utf8" });

    assert.equal(run.status, 0, `Luau refused what Kumi wrote:\n${run.stdout}${run.stderr}\n${compiled.source}`);
  }

  return compiled;
}

function node(type: string, values: Record<string, Value> = {}, y = 0): GraphNode {
  return { id: `n${++next}`, type, x: 0, y, values };
}

function wire(from: GraphNode, out: string, to: GraphNode, input: string) {
  return { id: `e${++next}`, from: from.id, out, to: to.id, in: input };
}

function graph(nodes: GraphNode[], edges: ReturnType<typeof wire>[], variables: Graph["variables"] = []): Graph {
  return { version: 1, nodes, edges, variables };
}

test("a call that reads data, adds to it and answers", () => {
  const call = node("rpc", { name: "addCoins" });
  const get = node("data.get", { key: "coins" });
  const add = node("add", { b: 5 });
  const set = node("data.set", { key: "coins" });
  const answer = node("return");
  const compiled = compile(
    graph(
      [call, get, add, set, answer],
      [
        wire(call, "next", get, "run"),
        wire(call, "player", get, "player"),
        wire(get, "next", set, "run"),
        wire(call, "player", set, "player"),
        wire(get, "result", add, "a"),
        wire(add, "result", set, "value"),
        wire(set, "next", answer, "run"),
        wire(add, "result", answer, "value"),
      ],
    ),
    "plugin",
  );

  assert.deepEqual(compiled.problems, []);
  assert.match(compiled.source, /ansekai\.rpc\("addCoins", function\(ctx, params\)/);
  assert.match(compiled.source, /result\d+ = ansekai\.data\.get\(ctx\.player, "coins"\)/);
  assert.match(compiled.source, /ansekai\.data\.set\(ctx\.player, "coins", \(result\d+ \+ 5\)\)/);
  assert.match(compiled.source, /do return \(result\d+ \+ 5\) end/);
  assert.match(compiled.source, /\nend\)\n$/);
});

test("every line knows its node, an error of Luau finds it", () => {
  const call = node("rpc", { name: "hello" });
  const log = node("log", { value: "hi" });
  const compiled = compile(graph([call, log], [wire(call, "next", log, "run")]), "plugin");
  const line = compiled.source.split("\n").findIndex((text) => text.includes("ansekai.log")) + 1;

  assert.equal(nodeOfError(compiled, `[string "hello"]:${line}: attempt to call a nil value`), log.id);
  assert.equal(nodeOfError(compiled, "no line here"), null);
});

test("a branch writes if and else, an empty false side writes no else", () => {
  const tick = node("tick");
  const branch = node("branch");
  const greater = node("greater", { b: 1 });
  const yes = node("log", { value: "big" });
  const compiled = compile(
    graph([tick, branch, greater, yes], [wire(tick, "next", branch, "run"), wire(tick, "seconds", greater, "a"), wire(greater, "result", branch, "condition"), wire(branch, "true", yes, "run")]),
    "loop",
  );

  assert.deepEqual(compiled.problems, []);
  assert.match(compiled.source, /if \(seconds > 1\) then\n    ansekai\.log\("big"\)\n  end/);
  assert.doesNotMatch(compiled.source, /else/);
});

test("for each and for range keep their values for later nodes", () => {
  const join = node("room.join");
  const loop = node("forEach");
  const players = node("room.players");
  const send = node("room.send", { message: "hello" });
  const range = node("forRange", { first: 1, last: 3 });
  const log = node("log");
  const compiled = compile(
    graph(
      [join, players, loop, send, range, log],
      [
        wire(join, "next", players, "run"),
        wire(players, "next", loop, "run"),
        wire(players, "result", loop, "table"),
        wire(loop, "body", send, "run"),
        wire(loop, "value", send, "player"),
        wire(loop, "done", range, "run"),
        wire(range, "body", log, "run"),
        wire(range, "index", log, "value"),
      ],
    ),
    "room",
  );

  assert.deepEqual(compiled.problems, []);
  assert.match(compiled.source, /for key, value in pairs\(result\d+\) do/);
  assert.match(compiled.source, /ansekai\.room\.send\(value\d+, "hello"\)/);
  assert.match(compiled.source, /for index = 1, 3 do/);
});

test("variables live at the top and keep their names", () => {
  const tick = node("tick");
  const set = node("setVariable", { variable: "v1" });
  const get = node("getVariable", { variable: "v1" });
  const add = node("add", { b: 1 });
  const compiled = compile(
    graph([tick, set, get, add], [wire(tick, "next", set, "run"), wire(get, "value", add, "a"), wire(add, "result", set, "value")], [{ id: "v1", name: "score", type: "number", initial: 0 }]),
    "loop",
  );

  assert.deepEqual(compiled.problems, []);
  assert.match(compiled.source, /^-- Made by Kumi.*\nlocal score = 0\n/);
  assert.match(compiled.source, /score = \(score \+ 1\)/);
});

test("a table made inline can be changed after a call", () => {
  const call = node("rpc", { name: "make" });
  const list = node("data.list");
  const made = node("makeTable", { keys: "a, b" });
  const set = node("setField", { key: "c", value: 3 });
  const compiled = compile(
    graph([call, list, made, set], [wire(call, "next", list, "run"), wire(call, "player", list, "player"), wire(list, "next", set, "run"), wire(made, "value", set, "table")]),
    "plugin",
  );

  assert.deepEqual(compiled.problems, []);
  assert.match(compiled.source, /rawset\(\{ a = nil, b = nil \}, "c", 3\)/);
});

test("text is escaped for Luau", () => {
  const call = node("rpc", { name: "say" });
  const log = node("log", { value: 'a "quoted"\nline \\ é' });
  const compiled = compile(graph([call, log], [wire(call, "next", log, "run")]), "plugin");

  assert.match(compiled.source, /ansekai\.log\("a \\"quoted\\"\\nline \\\\ é"\)/);
});

test("mistakes are reported on their nodes", () => {
  const call = node("rpc", { name: "same" });
  const twin = node("rpc", { name: "same" }, 10);
  const lonely = node("data.set");
  const tick = node("tick");
  const number = node("number");
  const log = node("log");
  const compiled = compile(graph([call, twin, lonely, tick, number, log], [wire(number, "value", call, "next")]), "plugin");
  const of = (target: GraphNode) => compiled.problems.filter((problem) => problem.node === target.id).map((problem) => problem.message);

  assert.ok(of(twin).includes("On call is there twice"));
  assert.ok(of(lonely).includes("Connect a white wire into this node so it runs"));
  assert.ok(of(tick).includes("On tick isn't there in a plugin"));
  assert.ok(of(call).includes("A wire here doesn't fit its pins"));
});

test("a value of one event can't be read in another", () => {
  const first = node("rpc", { name: "first" });
  const second = node("rpc", { name: "second" }, 10);
  const log = node("log");
  const compiled = compile(graph([first, second, log], [wire(second, "next", log, "run"), wire(first, "params", log, "value")]), "plugin");

  assert.ok(compiled.problems.some((problem) => problem.node === first.id && problem.message === "A value of an event can only be used in that event"));
});

test("a circle of white wires is refused instead of looping forever", () => {
  const tick = node("tick");
  const a = node("log");
  const b = node("log");
  const compiled = compile(graph([tick, a, b], [wire(tick, "next", a, "run"), wire(a, "next", b, "run"), wire(b, "next", a, "run")]), "loop");

  assert.ok(compiled.problems.some((problem) => problem.message.includes("go round in a circle")));
});

test("a loop without On tick is told what it needs", () => {
  const start = node("start");

  assert.ok(compile(graph([start], []), "loop").problems.some((problem) => problem.message === "A loop needs On tick"));
});

test("a control character before a digit stays one character", () => {
  assert.equal(luauString("\u00012"), '"\\0012"');
  assert.equal(luauString("\u007f9\n1\"\\"), '"\\1279\\n1\\"\\\\"');
});

test("Luau is checked when luau-compile is there", { skip: !luau && "set LUAU_COMPILE to the path of luau-compile" }, () => {});

test("every node of the catalog makes code without throwing", () => {
  for (const def of nodeDefs) {
    for (const kind of def.kinds) {
      const host = def.shape === "event" ? null : node(kind === "plugin" ? "rpc" : "tick", { name: "host" });
      const item = node(def.type, { variable: "v1" });
      const nodes = host ? [host, item] : [item];
      const edges = host && def.shape !== "pure" ? [wire(host, "next", item, "run")] : [];

      assert.doesNotThrow(() => compile(graph(nodes, edges, [{ id: "v1", name: "v", type: "any", initial: null }]), kind), def.type);
    }
  }
});
