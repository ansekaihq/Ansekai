// Turns a graph into Luau with the compiler of the panel, so the tests save what the panel would save
// node kumi.mjs < {"graph": ..., "kind": "plugin"} prints {"source", "lines", "problems"}
import { compile } from "../../../frontend/src/lib/kumi/compile.ts";

const input = JSON.parse(await new Response(process.stdin).text());

process.stdout.write(JSON.stringify(compile(input.graph, input.kind)));
