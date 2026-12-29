# Kumi frontend engine: architecture

Kumi is the visual way to write Ansekai server code. The panel (the web frontend) lets a developer draw nodes and wires. This folder turns the drawing into Luau (the language the server runs as a plugin, loop or room) and back. Detailed entries for every function are in the guide: `Ansekai/guide/en/frontend-kumi/` (`README.md`, `part-1.md`, `part-2.md`).

## The parts and how they talk

```
            graph.ts   (types, emptyGraph, readGraph)
               ^
               | types only
 nodes.ts  <---+-------------------------------+
 (catalog)     |                               |
   ^   ^       |                               |
   |   |   compile.ts  --- fits, pinsOf        |
   |   |   (graph -> Luau)                     |
   |   +-- import.ts  --- uses luau.ts (parse) |
   |       (Luau -> graph)       |             |
   |            |                v             |
   +------ layout.ts (tidy) <----+ (importCode ends with tidy)
```

- `nodes.ts` is the catalog. It is the only place that knows what each node type writes in Luau. Everyone else reads it through `nodeDef`, `nodeDefs`, `defaultValues`.
- `graph.ts` has only shapes and a safe reader.
- `compile.ts` reads a graph plus the catalog and writes Luau.
- `luau.ts` is a tokenizer and parser for the Luau subset Kumi can draw.
- `import.ts` uses `luau.ts` and the catalog to build a graph, then calls `tidy` from `layout.ts`.
- `layout.ts` only moves nodes.

Callers outside the folder (in `Ansekai/frontend/src/app/dashboard/games/[gameId]`): `kumi-area.tsx` (canvas: `compile`, `nodeOfError`, `fits`, `pinsOf`, `tidy`, catalog), `script-area.tsx` (Luau tab: `importCode`, `compile`, `defaultValues`, `nodeDef`, `emptyGraph`), and `plugin-editor.tsx`, `loop-editor.tsx`, `template-editor.tsx` (`readGraph`). The folder calls nothing outside itself.

## Main data flows

Save (graph to Luau):

```
editor change -> compile(graph, kind)
   1 check wires (fits, one white wire per exec output)
   2 check nodes (known type, allowed in this kind)
   3 name variables and locals (result3 = pin + node position)
   4 per event, top to bottom: head, locals, chain(...), tail
   5 leftovers: unreached nodes, "needs On tick", "no event"
   -> { source, lines, problems }
server runs source -> error text ":12:" -> nodeOfError(compiled, error) -> node id
```

Open Luau as a graph:

```
script-area -> importCode(source, kind)
   parse(source) -> Stmt[]            (LuauError with line on failure)
   Importer.run: local = variable, call = event
     drawEvent -> block -> statement -> value -> fromTemplate -> feed
   tidy(graph)
   -> { graph } or { error, line }
```

Open a saved graph: the three editors call `readGraph(value)` on what the server gave them. Bad parts are dropped, not fatal.

## State and where it lives

- Graph: plain JSON, owned by the editors and stored by the server together with the plugin, loop or room template. This folder stores nothing itself (database and files: none here).
- Memory: one module variable, `templates` in `import.ts`, built lazily by `templatesOf()` from the catalog and reused. Send mail isn't in it: its inputs are the parameters of its mail, so `mailTemplateOf` makes one for each call. Nothing in this folder resets it.
- `compile`, `tidy` and `readGraph` are pure: same input, same output, no input is changed.

## Threads and locks

Plain TypeScript in the browser (and in `node --test` for tests). No threads, no locks, no async. Every function is synchronous.

## How it fails and recovers

- `readGraph` returns `null` for a non-object and drops broken nodes, edges and variables.
- `compile` never throws for a bad graph. It records `problems` on nodes and still returns source. Circles of white wires and of pure nodes are refused with a problem. Nesting deeper than 60 is refused.
- `importCode` turns a `LuauError` into `{ error, line }`; other errors are rethrown.
- Unsupported Luau (`while`, `repeat`, `goto`, `break`, `continue`, own functions, types, backticks, `...`, `[k] = v` keys) is an error with a line number, not silently dropped.
- The editor recovers by showing the message on the node or line.

## Security boundaries

- The server never trusts the drawing: it runs only the Luau text, inside its Luau sandbox (the restricted place where plugins run).
- `readGraph` checks the types of ids, names, `x` and `y` of data from the server.
- Text constants go through `luauString` (escapes). Names go through `identifier` and a `keywords` list, so a variable cannot take a Luau word or a name the generated code uses. Event names for `rpc` and `job` must match `^[A-Za-z_][\w.-]*$`.
- A Send mail node holds the name of a template, never a text of a mail. The names of its parameters must match `^[a-z][a-z0-9_]{0,39}$` (`mailParams`) before they get into the code, and everything a person picked is written through `luauString`.
- The catalog only offers what exists in the sandbox. A node for a missing function compiles but fails on the server.
- Kind checks (plugin, loop, room) happen here for the user's comfort; the real enforcement is on the server (unclear: not read in this module).

## Performance limits

- Nesting depth in `chain`: 60. A node with several white wires coming in is written once per path, so code can grow with the number of paths.
- Locals are declared 20 per `local` line because Luau allows about 200 locals per function.
- `tidy` sizes come from `guessSize` unless the editor passes measured sizes. No other limits are set in this folder.

## How it is tested

Run `node --test src/lib/kumi/*.test.ts` (`npm test` runs it together with the other tests of the panel).

- `compile.test.ts`: generated text, line map, problems, and one test that compiles every catalog node in every kind it supports.
- `import.test.ts`: hand written Luau to graph, error lines, round trips (compile, import, compile gives the same shape), and a mail that keeps its template, its language and its parameters.
- `layout.test.ts`: no overlap, wires go left to right, tidy is idempotent.
- Set the environment variable `LUAU_COMPILE` to the `luau-compile` program and compiler and importer outputs are also checked by the real Luau compiler.

## How to add or change

- **New API call node**: add one `api(...)` line to the right list in `nodes.ts`. Compiler and importer pick it up on their own. Run the tests and add a CHANGELOG line.
- **Node whose pins come from outside, like Send mail**: keep what decides the pins in a `hidden` field, let `inputs(values)` read it, and give the importer its own way to the template like `mailTemplateOf`.
- **New kind of problem**: call `problem(nodeId, "text")` in `compile`; add a test with the `node`, `wire`, `graph` helpers.
- **New event**: catalog entry with shape `event` and a unique `key`; add its parameters to `eventShapes` and its call form to `eventOf` in `import.ts`.
- **Node with its own control flow**: a new `case` in `chain` (`compile.ts`) and in `Importer.statement` (`import.ts`).
- **New Luau syntax**: `symbols`, `statement`, `simple` or `levels` in `luau.ts`, then handle it in `Importer`.
- **New hook**: add the name to `hooks` in `nodes.ts`; the server and `completions.ts` have lists of their own.
- **Layout spacing**: constants at the top of `layout.ts`, then run `layout.test.ts`.
- Never rename a node `type`: saved graphs and the importer use it. Never push to `lines` directly: use `emit`.
