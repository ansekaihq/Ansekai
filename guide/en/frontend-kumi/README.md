# frontend-kumi: module index

## What this module is

Ansekai is a game backend. Game developers write server code for it in Luau (a small, fast Lua dialect). That code runs on the server as a **plugin** (an RPC a client calls, a hook, a timed job), as a **loop** (code that runs on every tick of a game) or as a **room** (the code of one match: join, leave, message, tick). **Kumi** is the visual way to write that code. In the panel (the web frontend in `Ansekai/frontend`) you draw boxes (nodes) and wires, and the panel turns the drawing into Luau text. The server never sees the drawing. It runs only the Luau.

This module is the engine of Kumi inside the frontend: the folder `Ansekai/frontend/src/lib/kumi`. It is plain TypeScript. It has no screen, no network and no database. It only turns data into data:

- a **graph** (nodes, wires, variables) into **Luau text** (`compile.ts`),
- **Luau text** back into a **graph** (`import.ts`, with the reader in `luau.ts`),
- a messy graph into a **tidy** one (`layout.ts`),
- and it holds the **catalog** of every node type (`nodes.ts`).

## Where it sits in the system

```
server (main / node)  --stores graph JSON-->  panel editors
                                                 |
   plugin-editor.tsx, loop-editor.tsx,           | readGraph(value)
   template-editor.tsx  ------------------------>|  (graph.ts)
                                                 v
   kumi-area.tsx  (the canvas)  --compile / tidy / nodeDef / nodeDefs-->  lib/kumi
   script-area.tsx (the Luau tab) --importCode / compile / defaultValues-> lib/kumi
                                                 |
                                       Luau text + graph go back to the server
```

Callers (all in `Ansekai/frontend/src/app/dashboard/games/[gameId]`): `kumi-area.tsx`, `script-area.tsx`, `plugins/[pluginId]/plugin-editor.tsx`, `loops/[loopId]/loop-editor.tsx`, `rooms/[templateId]/template-editor.tsx`. The module calls nothing outside itself. The server only gets the Luau text; when the server's Luau fails, the panel gives the error text to `nodeOfError` to find the node to light up.

## Files

| File | What it holds | Where to read |
|---|---|---|
| `graph.ts` | The graph types (`Graph`, `GraphNode`, `GraphEdge`, `Variable`, `PinType`, `KumiKind`, `Value`), `emptyGraph`, `readGraph` | [part 1: graph.ts](part-1.md#ansekaifrontendsrclibkumigraphts--the-data-shapes-of-a-graph) |
| `compile.ts` | `compile` (graph to Luau plus line map plus problems), `nodeOfError`, `fits`, `pinsOf` | [part 1: compile.ts](part-1.md#ansekaifrontendsrclibkumicompilets--graph-to-luau) |
| `layout.ts` | `tidy` (neat rows and columns), `guessSize` | [part 1: layout.ts](part-1.md#ansekaifrontendsrclibkumilayoutts--the-tidy-button) |
| `luau.ts` | `tokens` and `parse`: a reader for the part of Luau Kumi can draw, `LuauError` | [part 1: luau.ts](part-1.md#ansekaifrontendsrclibkumiluauts--a-reader-of-luau) |
| `import.ts` | `importCode` (Luau to graph), `Importer`, templates built from the catalog | [part 1: import.ts](part-1.md#ansekaifrontendsrclibkumiimportts--luau-to-graph) |
| `compile.test.ts` | Tests of the compiler | [part 1](part-1.md#ansekaifrontendsrclibkumicompiletestts--tests-of-the-compiler) |
| `import.test.ts` | Tests of the importer (including round trips) | [part 1](part-1.md#ansekaifrontendsrclibkumiimporttestts--tests-of-the-importer) |
| `layout.test.ts` | Tests of `tidy` | [part 1](part-1.md#ansekaifrontendsrclibkumilayouttestts--tests-of-tidy) |
| `nodes.ts` | The node catalog: `nodeDefs`, `nodeDef`, `defaultValues`, `hooks`, `luauString`, `argumentList`, `mailParams`, types `NodeDef`, `Pin`, `Field`, `Category` | [part 2: nodes.ts](part-2.md#ansekaifrontendsrclibkuminodests--the-catalog-of-all-kumi-nodes) |

Limits and constants: [part 1](part-1.md#settings-constants-and-limits), [part 2](part-2.md#settings-constants-and-limits). Pitfalls: [part 1](part-1.md#things-that-bite), [part 2](part-2.md#things-that-bite). Recipes: [part 1](part-1.md#how-to-change-it), [part 2](part-2.md#how-to-change-it). The architecture view is in [ARCHITECTURE.md](../../../frontend/src/lib/kumi/ARCHITECTURE.md).

## Key concepts

- **Node**: one box. It has a catalog `type`, a place (`x`, `y`) and `values` (its settings).
- **Pin**: a connection point. Inputs are on the left, outputs on the right.
- **White wire (exec)**: says what runs after what. **Colored wire**: carries a value.
- **Shapes**: `event` (entry point, opens a Luau function), `statement` (does something, has a `call`), `pure` (a value, written inline, has an `expression`), `flow` (Branch, For each... the compiler writes these by hand).
- **Kind**: `plugin`, `loop` or `room`. Each node type says which kinds may use it.
- **Problem**: a message `{ node, message }` shown on a node when the graph cannot be compiled right.
- **Line map**: `compiled.lines[i]` is the node that wrote line `i+1`. This is how an error from the server finds its node.
- **Template**: the importer runs every catalog node once with marker inputs, parses the Luau it writes, and later matches real code against these templates. This is why the importer and compiler stay a round trip. The template of Send mail is made for each call, because its inputs are the parameters of the mail.
- **Variable**: a graph level value. It becomes a `local` at the top of the generated file, so loops and rooms keep it between ticks.

## Reading order for a newcomer

1. This file, then [part 1](part-1.md) from the top down to "Files" (the two flow diagrams).
2. [part 2](part-2.md) "What this part is" and "How it works": the four shapes.
3. `graph.ts` entries, then `compile.ts` (`compile` and its inner helpers).
4. `nodes.ts` helpers (`event`, `statement`, `pure`, `api`) and one list, for example `services`.
5. `luau.ts`, then `import.ts`, then `layout.ts`.
6. The tests, starting with `compile.test.ts`, then [ARCHITECTURE.md](../../../frontend/src/lib/kumi/ARCHITECTURE.md) for the whole picture.
