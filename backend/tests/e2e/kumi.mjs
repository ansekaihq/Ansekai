// Turns a graph into Luau with the compiler of the panel, so the tests save what the panel would save
// node kumi.mjs < {"graph": ..., "kind": "plugin"} prints {"source", "lines", "problems"}
// node kumi.mjs < {"code": ..., "kind": "plugin"} draws the code first, like Code to Kumi in the panel, and prints the graph too
import { compile } from "../../../frontend/src/lib/kumi/compile.ts";
import { importCode } from "../../../frontend/src/lib/kumi/import.ts";

const input = JSON.parse(await new Response(process.stdin).text());

if (input.code !== undefined) {
  const imported = importCode(input.code, input.kind);

  process.stdout.write(JSON.stringify("graph" in imported ? { graph: imported.graph, ...compile(imported.graph, input.kind) } : imported));
} else {
  process.stdout.write(JSON.stringify(compile(input.graph, input.kind)));
}
