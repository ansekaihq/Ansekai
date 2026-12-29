# frontend-kumi — part 1: graph model, compiler, importer, layout, Luau reader and their tests

## What this part is

Ansekai is a game backend. Game developers write server code for it in Luau (a small, fast Lua dialect). That code runs on the server as a **plugin** (an RPC the client calls, a hook, a timed job), as a **loop** (code that runs every tick of a game), or as a **room** (code of one match: join, leave, message, tick). **Kumi** is the visual way to write that code: you draw boxes (nodes) and wires in the panel, and the panel turns the drawing into Luau. The server never sees the drawing. It runs only the Luau text. **main** is the central server, a **node** is one of the regional servers, and the panel is the web frontend in `Ansekai/frontend`.

This part is the "engine" of Kumi inside the frontend, folder `Ansekai/frontend/src/lib/kumi`. It has five jobs:

1. `graph.ts` defines what a graph is (nodes, edges, variables) and reads one safely from the server.
2. `compile.ts` turns a graph into Luau text, and remembers which node wrote which line, so an error from the server can be shown on the right node.
3. `luau.ts` reads Luau text into a small syntax tree (tokenizer plus parser). It reads only the part of Luau that Kumi can draw.
4. `import.ts` goes the other way: it turns hand written Luau into a graph, using the same node catalog that the compiler uses.
5. `layout.ts` puts the nodes in neat rows and columns ("tidy").

The node catalog itself (`nodes.ts`: `nodeDef`, `nodeDefs`, `defaultValues`, `luauString`, `hooks`, the types `NodeDef` and `Pin`) is not in this part. It is described in the other part of this module. Everything here only uses it.

The test files `compile.test.ts`, `import.test.ts` and `layout.test.ts` are run with `node --test src/lib/kumi/*.test.ts` (a part of the `test` script in `Ansekai/frontend/package.json`).

Two words used a lot below. A **white wire** is an "exec" wire: it says what runs after what. A **colored wire** carries a value (number, string, table...). A node has **pins**: inputs on the left, outputs on the right. A node that has white pins "runs" in order. A node with only value pins is "pure": it is just an expression and is written inside the line that uses it.

## How it works from start to finish

Saving a graph (compile direction):

```
panel (kumi-area.tsx)
   |  compile(graph, kind)
   v
 compile.ts
   1. check every wire (fits? one white wire per exec output?)
   2. check every node (known type? allowed in this kind?)
   3. name the variables and the locals
   4. for each event (sorted top to bottom): write head, locals, chain(...), tail
   5. look for nodes no event reaches, "needs On tick", "no event"
   v
 { source, lines, problems }
   source   = the Luau text
   lines[i] = id of the node that wrote line i+1
   problems = list of { node, message } shown on the nodes
```

When the server runs the code and fails, the error text has `:LINE:` in it. `nodeOfError(compiled, error)` reads that number and answers the node id, so the panel can light up that node.

Opening Luau code as a graph (import direction):

```
script-area.tsx  -> importCode(source, kind)
   v
 luau.ts parse(source)   -> Stmt[]  (or LuauError with a line)
   v
 Importer.run(top)
   top level: local = variable, call = event
   drawEvent -> block -> statement -> value -> fromTemplate -> feed
   v
 tidy(graph)  (layout.ts)
   v
 { graph }  or  { error, line }
```

Importing works because every statement/pure node in the catalog says what Luau it writes. The importer writes that Luau once with markers like `__in_value`, parses it into a tree (a "template"), and later matches real code against the templates ("unify").

Opening a saved graph: the three editors (`plugin-editor.tsx`, `loop-editor.tsx`, `template-editor.tsx`) call `readGraph(value)` on what the server gave them.

## Files

### `Ansekai/frontend/src/lib/kumi/graph.ts` — the data shapes of a graph

Only types, one constructor and one reader. No other file here has any state. A graph is plain JSON, so it can be stored as it is.

#### `KumiKind`
`"plugin" | "loop" | "room"`. The three places Kumi code can live. Every node type says in which kinds it is allowed. Used by `compile`, `importCode` and the editors.

#### `PinType`
The types of a pin: `exec` (white wire), `any`, `number`, `string`, `boolean`, `table`, `vector`, `world`, `body`, `world2d`, `body2d`. `world`/`body` are the 3D physics world and body, `world2d`/`body2d` the 2D ones, kept apart on purpose so a 2D body can never go into a 3D node. See `fits` in compile.ts for the rules.

#### `Value`
`string | number | boolean | null`. What a node setting or an unwired input can hold.

#### `GraphNode`
`{ id, type, x, y, values? }`. `type` is a key of the catalog, `x`/`y` the place in the editor, `values` the settings of the node and the constants of inputs nobody wired.

#### `GraphEdge`
`{ id, from, out, to, in }`. A wire from pin `out` of node `from` to pin `in` of node `to`. Node ids and pin ids, not objects.

#### `Variable`
`{ id, name, type, initial }`. A graph level variable. The `type` is any `PinType` except `exec`. In the generated Luau it becomes a `local` at the top of the file, so loops and rooms keep its value between ticks.

#### `Graph`
`{ version: 1, nodes, edges, variables }`. `version` is always 1.

#### `emptyGraph()`
Returns a new empty graph. Called by `script-area.tsx` and `kumi-area.tsx` when there is nothing yet.

#### `readGraph(value: unknown): Graph | null`
Takes whatever the server sent. Returns `null` if it is not an object. Otherwise it keeps only nodes with string `id` and `type`, edges with string `from` and `to`, variables with string `id` and `name`, and drops the rest instead of failing. It forces `x` and `y` to numbers (bad value becomes 0) and always answers `version: 1`. Edge pins (`out`, `in`) are not checked here, `compile` reports a wire that points to a missing pin. Called by `plugin-editor.tsx`, `loop-editor.tsx`, `template-editor.tsx`.

### `Ansekai/frontend/src/lib/kumi/compile.ts` — graph to Luau

The compiler. It writes code "that reads like code a person wrote". Values of nodes that run (statements) are stored in locals declared at the top of their event, so any later node of that event can read them. Pure nodes are written inline as expressions.

#### `Problem`
`{ node: string | null, message }`. A mistake found while compiling. `node` is the node id to mark, or `null` for a mistake of the whole graph.

#### `Compiled`
`{ source, lines, problems }`. `lines[i]` is the node of line `i + 1` (or `null` for header, variables, blank lines).

#### `Scope` (private type)
`{ event, def, ran }`. The event being written, its catalog entry, and the set of node ids this event runs.

#### `header` (private constant)
The first line of every output: a comment saying "Made by Kumi from a graph, change the graph instead: this code is written again on every save".

#### `pinsOf(node)`
Looks up the node type in the catalog. Returns `null` if the type is unknown. Otherwise merges the default values of the type with the node's own `values`, and asks the type for its current inputs and outputs (they can depend on values, for example the Sequence node has a `count` setting, Make table has `keys`). Answers `{ def, inputs, outputs, values }`. Exported and used by compile, layout, import and `kumi-area.tsx`.

#### `fits(from, to)`
Can a wire go from an output of type `from` to an input of type `to`? If either is `exec`, both must be `exec`. Otherwise the types must be equal, or one of them must be `any`. Used by `compile` and by the editor when you drag a wire, and by the importer to choose a node.

#### `identifier(text, fallback)` (private)
Makes a safe Luau name: every character that is not letter, digit or underscore becomes `_`, and a leading digit gets a `_` in front. If the result is still not a valid name, or is a reserved word (the set `keywords`), the fallback is returned.

#### `keywords` (private constant)
Luau reserved words plus the names Kumi code uses itself: `ansekai`, `ctx`, `params`, `event`, `player`, `message`, `seconds`. A user variable named like these is renamed so it cannot hide them. Note: the constant is declared after `identifier` but it is only read when `identifier` runs, so it works.

#### `literal(value, type)` (private)
Writes a constant as Luau. Returns `undefined` when there is nothing (null, undefined, or an empty string for a non-string type). An empty string on a `string` pin gives `""`. `number` becomes `String(Number(value))` if finite, else `undefined`. `boolean` becomes `true` when the value is `true` or the text `"true"`, else `false`. `string` and `any` become a quoted, escaped Luau string through `luauString` (numbers and booleans on those pins are written bare). Other types (`table`, `vector`...) can't be constants: `undefined`.

#### `compile(graph, kind): Compiled`
The main function. Steps, in order:

1. **Wire check.** For each edge it looks up both pins. If a node or pin is missing, or the types do not `fit`, it reports "A wire here doesn't fit its pins" on the target node and skips the wire. For a white wire, an output can have only one wire: a second one reports "A white output can go to one node only, use Sequence for more". Accepted white wires go into `wireIn` under `fromNode:outPin` and `execIn` counts the white wires coming into each node. A value wire goes into `wireIn` under `toNode:inPin` (an input has one wire, the later edge replaces the earlier one).
2. **Node check.** Unknown type: "Kumi doesn't know the node X". Type not allowed in this kind: "X isn't there in a plugin" (or loop, room).
3. **Names.** `localName(node, pin)` is the pin id cleaned by `identifier` plus the 1-based position of the node in `graph.nodes`, like `result3`. Variables get names from `identifier`, a `_` is added while the name clashes with a local name or another variable.
4. **Events.** Nodes whose shape is `event` and that are allowed in this kind are sorted by `y` then `x` (top to bottom in the editor decides the order in the file). For each event: its `key` (from the catalog) must be unique, otherwise "X is there twice" and the second is skipped. For `rpc` and `job` the `name` must match `^[A-Za-z_][\w.-]*$`, otherwise "Use letters, digits, _ - and . in the name". Then it writes a blank line, the event head (`code.head`), the locals of every non-event node this event runs (declared with `local a, b, c`, 20 names per line because Luau allows about 200 locals per function), the body from `chain`, and the event tail (`code.tail`).
5. **Leftover checks.** A non-event, non-pure node that no event reaches gets "No event reaches this node" (if a white wire goes into it) or "Connect a white wire into this node so it runs" (if none does). For `loop`, there must be an event with key `tick`: "A loop needs On tick". With no event at all: "Add an event like On call to start" (plugin) or "Add an event like On tick to start".

Returns the source with a trailing newline. Side effects: none, it is pure. Called by `kumi-area.tsx` (live, on every change) and `script-area.tsx`, and by the tests.

Inner helpers of `compile`:

- `problem(node, message)`: adds a problem unless the same node and message are already there.
- `emit(depth, text, node)`: adds a line, indented 2 spaces per depth, and records the owning node. This is what makes `lines` line up with `source`.
- `localName(node, pin)`: see above.
- `ranBy(event)`: walks the white wires from the event and collects every node it runs (a set). A node reached twice is visited once.
- `ranOf(event)`: caches `ranBy` per event id.
- `inputOf(scope, node, input, values, visiting)`: the Luau expression for a data input. No wire: the constant from `literal`, or `undefined`. A wire: `outputOf` of the source.
- `outputOf(scope, id, out, visiting)`: the expression of an output pin. Rules: event node outputs are only valid inside that same event ("A value of an event can only be used in that event", result `nil`); the catalog gives the Luau text of the event output (`def.event.outputs`). `getVariable` gives the variable name, or "Choose a variable". A **pure** node is written inline by `def.expression`; `visiting` protects against a circle of pure nodes ("These values go round in a circle"); a required input with no value reports "<label> needs a value" (inputs of type `any` and optional ones are allowed to be empty). A node that runs: its value is its local, but only if this event runs that node, else "This value is read in an event that never runs this node".
- `argsOf(scope, node, inputs, values)`: the expression of every non-exec input of a node, with the "needs a value" check.
- `chain(scope, from, out, depth, path)`: writes everything that follows a white output. It stops silently if nothing is wired. A node with several white wires coming in is written once on each path that reaches it (the code is repeated, not shared). It refuses a circle of white wires (`path` is the list of nodes on this road): "The white wires go round in a circle, use For each or For range to repeat", and nesting deeper than 60: "The graph is nested too deep". Special nodes it writes by hand:
  - `branch`: `if COND then`, the `true` road, then `else` and the `false` road only if the false output has a wire, then `end`. The condition defaults to `false` when empty.
  - `sequence`: just writes each of its outputs one after the other at the same depth.
  - `forEach`: `for key, value in pairs(TABLE) do`, then copies them into the locals `key<N>`, `value<N>` of the node, the `body` road, `end`, then the `done` road after it.
  - `forRange`: `for index = FIRST, LAST[, STEP] do` (first and last default to `1`), copies into the local `index<N>`, body, `end`, then `done`.
  - `return`: writes `do return VALUE end` or `do return end`. The `do ... end` is there because Luau demands `return` be the last statement of a block. Nothing follows.
  - `setVariable`: writes `name = VALUE` and also copies the value to the node's own `value<N>` local; "Choose a variable" if none chosen. Then continues on `next`.
  - Every other node must have shape `statement` and a `call`, else "X can't be on a white wire". Its line is `call` or `local = call` when it has a value output. A line that begins with `(` is wrapped as `do ... end` so Luau cannot read it as a call of the line before. Then it continues on `next`.

#### `nodeOfError(compiled, error): string | null`
Finds the first `:NUMBER:` in a Luau error text (like `[string "x"]:12: attempt to ...`) and returns the node of that line in `compiled.lines`, or `null` if there is no number or the line has no node. Used by `kumi-area.tsx`.

### `Ansekai/frontend/src/lib/kumi/layout.ts` — the "tidy" button

Moves nodes so that no node lies on another and every wire goes left to right. Each event starts a row. What runs next goes one column right. A second white output (False, Done, the later outputs of a Sequence) starts a new row below. The nodes whose values a node reads stand in lanes to its left, under the row's white wires.

#### `Size`
`{ width, height }`.

#### `columnGap`, `rowGap`, `stackGap` (private constants)
80, 60 and 24: space between columns, between rows, and between stacked value nodes.

#### `guessSize(graph, id): Size`
How big a node is when the editor has not drawn it yet. Unknown node: 200x80. A node with a `symbol` in its catalog entry (a small round-ish node): 170x76. Otherwise width 230 and height `44 + rows*36 + fields*50`, where rows is the bigger of the count of inputs and outputs, and fields the count of settings. Used as the default `sizeOf` of `tidy`, and by the layout tests. The editor can pass real measured sizes to `tidy` instead.

#### `tidy(graph, sizeOf = guessSize): Graph`
Returns a new graph with moved nodes (edges and variables unchanged). It does not change the input. Steps:

1. `isExec(id)`: a node is "exec" when it is known and not pure. `execOut(id)`: the white edges leaving a node, sorted by the order of the node's exec output pins.
2. **Place the nodes that run.** `walk(id, column, row)` puts a node at a column and row, then walks its white edges: the first goes on the same row one column right, the others take a new row (`rows++`). Events (sorted by y then x) start at column 0 each on a new row. Then any exec node no event reached gets its own row at the bottom.
3. **Stacks of values.** `claim(owner, id, depth)` goes backwards over the edges into a node. Every pure node feeding it (not yet owned by anyone) is put in the owner's stack at that depth, and the search goes on from there with depth + 1. The first owner (in row/column order) wins a shared value node. Pure nodes nobody owns ("lonely") are placed later.
4. **Measure.** For each column: the widest exec node, and the widest node per lane. For each row: its height is the tallest of the exec node, or `96 + stack height` (96 is `under`, so values start below the pin where the white wire comes in).
5. **Position.** Column starts add up the lane widths plus half a column gap each, the exec width, and a column gap. Lanes go from the deepest on the left to the closest next to the exec node (`laneX`). Rows add up heights and `rowGap` (`rowY`).
6. **Lonely values** go in a line under everything, left to right.

Called by `importCode` at the end, and by `kumi-area.tsx` for the tidy action. Edge case: an empty graph works (`Math.max(0, ...)` keeps columns at least 1).

### `Ansekai/frontend/src/lib/kumi/luau.ts` — a reader of Luau

A small hand written tokenizer and recursive descent parser for the part of Luau that Kumi can draw. It does not run anything. When it meets Luau Kumi cannot draw, it throws a `LuauError` with the line number, and that message is what the user sees. Only `import.ts` uses it (it imports `LuauError`, `parse`, `Expr`, `Stmt`).

#### `LuauError`
Extends `Error`. Has a read only `line`. The message is `Line N: text`. `importCode` catches it and returns `{ error: message, line }`.

#### `Expr` (type)
The tree of an expression. Kinds (`k`): `nil`, `bool`, `num`, `str`, `name`, `index` (`obj[key]`, and `a.b` is an index with a string key), `call`, `method` (`obj:name(args)`), `table` (fields with an optional key), `bin` (binary operator), `un` (unary: `not`, `#`, `-`), `ifexp` (the `if a then b else c` expression), `func` (params, body, line).

#### `Stmt` (type)
The tree of a statement. Kinds: `local`, `assign`, `call`, `if` (the `no` side is `null`, or a list; an `elseif` is an `if` inside the `no`), `fornum` (numeric for), `forin`, `return`, `do`. Each carries its `line`.

#### `Token` (private type)
`{ t: name|num|str|op|eof, v, line, num? }`.

#### `keywords` and `symbols` (private constants)
`keywords` is the set of Luau reserved words. `symbols` is the list of operators and punctuation the tokenizer knows, longest first (`...`, `..`, `==`, `~=`, `<=`, `>=`, `//`, `+=`, `-=`, `*=`, `/=`, `::`, `->`, then single characters). The list is searched in order, so longer ones must stay before shorter ones. `|` and `&` are tokenized (type syntax) but have no use in the parser, so they end as "can't read" errors.

#### `tokens(source): Token[]`
Splits the text into tokens and counts lines. Details:
- New line: line + 1. Other white space skipped.
- `--` comment: if a long bracket follows (`--[[ ... ]]`, `--[==[ ... ]==]`) it is skipped and its newlines are counted; else it runs to the end of line. A long comment that never ends throws "a long string or comment never ends".
- Names: `[A-Za-z_]\w*`.
- Numbers: hex `0x..`, binary `0b..`, decimals with exponent, with `_` allowed as separator (removed before converting). A number can start with `.`.
- Strings in `"` or `'`: escapes `\n \t \r \\ \" \' \a \b \f \v \0`, and `\ddd` (up to 3 digits) as a character code; any other escaped character stands for itself. A newline inside throws "a string never ends". (An unterminated string at the end of the file is not detected, the loop just ends: unclear if that is intended.)
- Long strings `[[ ... ]]` (and `[=[`): the first newline is dropped.
- A backtick throws "Kumi can't draw text with ` yet, use \" and Join" (Join is the string join node).
- Anything not in `symbols` throws "Kumi can't read X".
- Ends with an `eof` token.
- Inner helper `longBracket(start)`: matches `[=*[`, finds the closing `]=*]`, returns the inside text and the next index, or `null` if it is not a long bracket.

#### `levels` (private constant)
Binary operators from loosest to tightest: `or`; `and`; comparisons; `..` (right grouping); `+ -`; `* / // %`. `^` is handled in `unary`. Note `//` (floor division) is parsed here.

#### `parse(source): Stmt[]`
Tokenizes then parses the whole text into a list of top level statements. Throws `LuauError` on any problem, including a leftover token the parser cannot place ("Kumi can't read X here"). Inner functions:

- `peek`, `next`, `is`, `accept`, `expect`: the usual token helpers. `expect` throws "expected X here, found Y".
- `name(typed)`: reads a name that is not a keyword. With `typed` true, a type annotation after it (`x: number`) is skipped.
- `block(until)`: statements until one of the given words or the end. A `;` after a statement is allowed.
- `functionBody(line)`: parameters and body up to `end`. `...` throws "Kumi can't draw a function of any number of values".
- `table()`: `{ a = 1, 2 }`. Keys must be plain names; `[expr] = ...` throws "Kumi draws tables with plain names as keys, like { score = 1 }". Separators `,` or `;`. Fields without a key are kept with `key: null` (the importer refuses them later when it needs to).
- `args()`: the arguments of a call: a bare string (`f "x"`), a bare table (`f { }`), or a parenthesized list.
- `primary()`: a name or a parenthesized expression, followed by any chain of `.name`, `[key]`, `:method(args)`, or calls. (The check `is("[") && !(peek(1) is "[")` keeps a long string from being read as an index.)
- `simple()`: number, string, `nil`, `true`, `false`, table, `function` (anonymous), `if ... then ... else ...` expression (only one `else`: "Kumi draws if expressions with one else"), `...` (throws), or `primary()`.
- `unary()`: `not`, `#`, `-` (a minus in front of a number literal is folded into a negative number). `^` binds tighter than unary, so `-2 ^ 2` is `-(2 ^ 2)`, and is right grouping.
- `level(index)`: precedence climbing over `levels`.
- `expression()`: `level(0)`, then a `:: Type` cast is skipped and the type token is dropped.
- `list()`: comma separated expressions.
- `ifRest(line)`: condition, `then`, block; an `elseif` becomes an `if` inside `no`; the one `end` closes them all.
- `statement()`: refuses `while`, `repeat`, `goto`, `break`, `continue` with "Kumi can't draw X yet, use For range or For each"; refuses `type X = ...` ("Kumi can't draw types"); `local function` and `function` ("Kumi can't draw functions of your own yet"); `local a, b = ...`; `if`; both kinds of `for`; `return` (no values if followed by `end`, `;`, end of file, `else`, `elseif`); `do ... end`; assignment `a, b = ...` where targets are `primary` expressions; compound assignment `+= -= *= /=` rewritten as `a = a OP b`; and a bare call. Any other expression statement throws "this line does nothing Kumi can draw".

Not supported on purpose (each gives an error): `while`, `repeat`, `goto`, `break`, `continue`, own functions, types, `...`, backtick strings, `[key] =` table keys, `elseif` in an if expression.

### `Ansekai/frontend/src/lib/kumi/import.ts` — Luau to graph

Turns code into a graph. Result: `{ graph }` or `{ error, line }`. The error is a plain sentence and says on which line something could not be drawn. The idea: the code a catalog node writes is the pattern for reading code back.

#### `Imported` (type)
`{ graph } | { error, line: number | null }`.

#### `Template` (private type)
`{ def, expr, size, optional, flags }`: a node type, the tree of the code it writes (with markers), the JSON length of that tree (to rank), the ids of optional inputs, and the ids of boolean settings.

#### `Val` (private type)
A value in the importer: either a pin of an existing node (`node`, `pin`, `type`) or a constant (`literal`, `type`).

#### `Cursor` (private type)
Where the white wire is now: a node and its exec output pin, or `null` after a `return` (nothing can follow).

#### `Scope` (private type)
`names` maps a Lua local to its `Val`, or to `"declared"` (a local with no value yet), or to `"changed"` (it was changed inside a branch). `parent`, and a `branch` flag for the body of an if or a loop.

#### `EventContext` (private type)
The event node, its catalog entry, and `renames`: how the user's parameter names map to the standard ones (for example `function(c, p)` means `c` is `ctx`, `p` is `params`).

#### `gapX`, `gapY` (private constants)
340 and 260: spacing the importer uses for first placement. The final look comes from `tidy`.

#### `templates` (private module variable) and `size(expr)`
`templates` is the cache of `templatesOf`. `size` is the length of the JSON of a tree, used to rank templates.

#### `templatesOf()`
Builds the cache on the first call. For every catalog node of shape `pure` or `statement` it fills the text settings with `__field_<id>` markers, sets boolean settings to `true` (remembered in `flags`), and gives every non-exec input the marker `__in_<id>`. Then it asks the node for its code (`expression` or `call`) and parses it (pure: `return CODE`). The resulting tree is the template. Skipped types: `getVariable`, `setVariable`, `number`, `text`, `boolean`, `nil`, `makeTable`, `mail.send` (handled by hand), and nodes whose code is not a single expression (like Set field), which fail to parse and are ignored via try/catch. Templates are sorted biggest first, so "Join" is tried before "To text". Side effect: fills the module cache.

#### `mailTemplateOf(expr)`
The template of the Send mail node, made for one call. The inputs of that node come from the parameters its code names, so no template made in advance can match it. It takes a call of a `mail.send` whose second argument is a table, with a constant `template`, a constant or missing `from`, and `params` as a table with names as keys or none. From these it makes the settings of the node (`from`, `template`, and the names joined with commas in `params`), asks the node for its code with input markers and parses that. The inputs `language` and `key` are only there when the code has them. A constant language becomes the value of its input, any other one a wire. Returns `{ template, values }`, or `null` for any other call and for names that `mailParams` doesn't take.

#### `Binding` (private type) and `same(a, b)`
`Binding` holds what a match found: `inputs` (input id to code tree) and `fields` (setting id to value). `same` compares two trees by JSON.

#### `canMiss(template, expr, binding)`
Can this part of a template be absent in the code? Yes if it is an optional input, a table whose members all can be missing (boolean settings found missing are set to `false` in the binding), or a text setting marker.

#### `unify(template, t, c, binding)`
Matches template tree `t` against code tree `c`. A `__in_X` marker binds to any code (if bound twice, both must be equal). A `__field_X` marker needs a string in the code and binds the text. Otherwise kinds must be equal and children are compared by kind (constants equal, names equal, index/call/method/bin/un/ifexp recursive). For tables, each code field must exist in the template by key; boolean settings must be written as `true`/`false` in code; every template field not in code must be missable (boolean ones become `false`). Returns true or false. Does not match `func` or `index` mismatches.

#### `unifyArgs(template, t, c, binding)`
Like `unify` for argument lists: the code may have fewer arguments than the template (the rest must be missable), never more.

#### `pathOf(expr, renames)`
Turns `ctx.player` or a name into the dotted text `ctx.player`, applying the parameter renames. Returns `null` for anything else.

#### `literalType(value)`
`number`, `string`, `boolean` or `any` (null).

#### `eventShapes` (private constant)
For each event type the canonical parameter names: `rpc` (ctx, params), `hook` (ctx, event), `job` (none), `start` (ctx), `tick` (ctx, seconds), `stop` (ctx), `room.join` (ctx, player), `room.leave` (ctx, player), `room.message` (ctx, player, message).

#### `Builder`
Small helper that owns the lists being made.
- `add(type, x, y, values)`: makes a node with id `i<N>`, merges catalog defaults with the values, pushes it.
- `node(id)`: finds a node (assumes it exists).
- `wire(from, out, to, input)`: pushes an edge with id `w<N>`. The counter is shared with nodes.

#### `importCode(source, kind): Imported`
The public function. Parses, runs an `Importer`, and calls `tidy` on the result. A `LuauError` becomes `{ error, line }`; any other error is rethrown. Called by `script-area.tsx` (and the tests).

#### `Importer`
One instance per import. Fields: the `Builder`, `variables` (name to `Variable`), `tables` (node id of a table to "was it read already"), the current `event`, `row`, `lanes`, and `kind`.

- `run(top)`: the top level of the file. A `local` with no value or a constant becomes a graph variable (type from the constant, `any` if null). A `local` with a computed value (for example `ansekai.physics.world()`) is allowed in loops and rooms only: it becomes a variable made in On start (assignment statements are put first in the start event, an On start is added if missing). In a plugin it throws "a plugin runs its top on every call, put this inside an event" (a plugin's top code runs on every call). A top level call is an event (`eventOf`). Anything else: "Kumi draws the top of the code as variables and events only". Then On start events are drawn first (their values give types to the variables), then the others, and the graph is returned.
- `eventOf(expr, line)`: recognizes `ansekai.rpc("name", fn, { public = true })`, `ansekai.every("name", seconds, fn)` (job), `ansekai.on("<hook>", fn)` for names in the catalog list `hooks`, `ansekai.on("join"|"leave"|"message", fn)` (room events), and `ansekai.start/tick/stop(fn)`. A call that has no function argument throws "Kumi draws events like ansekai.rpc(...)", an unknown one "Kumi has no event for this call".
- `drawEvent(...)`: adds the event node, maps parameter names with `renames`, draws the body through `block`, then moves `row` down by the lanes used so the next event goes below.
- `placeAfter(cursor, lane)`: the first position for the next node (right of the cursor node, lowered by lane).
- `append(type, cursor, line, values, lane)`: adds a node on the white wire at the cursor and connects it. With a `null` cursor it throws "this line comes after a return and never runs".
- `lookup(scope, name)`: finds a local going up the scopes.
- `rebind(scope, name, value)`: a new value for an existing local. If the assignment is inside a branch (if or loop body) of the scope where the local lives, the outer one is marked `"changed"` and reading it after the branch is refused later. Returns false when there is no such local.
- `feed(value, node, pin, depth, index)`: puts a value in an input. A constant that fits the pin type is stored in the node's `values`; a null on an optional pin is skipped; other constants become a helper node (`number`, `text`, `boolean`, `nil`) wired in; a node value is wired in.
- `fromTemplate(found, at, runs, cursor, scope, depth, line)`: builds the node of a matched template. The inputs are made first (calls inside them run before this node on the white wire). `runs` true means a node on the white wire (`append`), false a pure node. Then it feeds the inputs.
- `typeOf(expr, scope)`: the known type of a plain name, or `null`.
- `choose(list, expr, scope)`: a call of `mail.send` is tried first with the template `mailTemplateOf` makes for it. Then the first template (biggest first) that unifies and whose inputs fit the known types (a 2D body never goes to a 3D node). Returns `{ template, binding }` or `null`.
- `value(expr, scope, cursor, depth, line, at)`: the value of an expression. Order of tries: constant; a name (local, or graph variable which makes a `getVariable` node; "declared" gives "X is read before it gets a value"; "changed" gives "X got a new value inside an if or a loop... make X a variable with local at the top"; a table local read in more than one place gives "X is a table that goes to more than one place..."); a value of the event (like `params` or `ctx.player`, matched against the event outputs; an unknown plain name gives "Kumi doesn't know X here"); a table with names as keys (Make table; a list without keys: "Kumi draws tables with names as keys, a list starts empty and grows with Add to list"); a pure template; `..` as a Join node; a statement template (only if there is a cursor, because it runs on the wire; "X gives no value" if it has no value output). Else "Kumi has no node for this part of the line".
- `block(body, start, scope, lane)`: runs `statement` for each line, threading the cursor.
- `statement(statement, start, scope, rest, lane)`: the cases:
  - `local`: values become Vals in scope (a local table is remembered in `tables`); no value means `"declared"`.
  - `assign`: to a local: `rebind`; to a graph variable: a `setVariable` node (a variable of type `any` takes the type of the first value); to `a.b`/`a[k]`: a `setField` node; to anything else "Kumi can't give this a value". A name that is neither: "X is no variable of the graph, make it with local at the top".
  - `call`: must match a statement template ("Kumi has no node for this call").
  - `return`: a `return` node, cursor becomes `null`. Lines after it throw "never runs".
  - `do`: a nested scope.
  - `if`: if lines follow the if, a `sequence` node (count 2) is added so the code after runs after both sides; the condition is made, a `branch` node is added, the yes side goes on `true`, the else side (including elseif) on `false`.
  - `fornum`: a `forRange` node, loop variable is its `index` output; the cursor continues from `done`.
  - `forin`: a `forEach` node; `pairs(t)`/`ipairs(t)` is unwrapped to `t`; more than one expression throws "Kumi draws for each over one table"; key and value are its outputs. (A `pairs`/`ipairs` difference is lost: both become For each, which is `pairs` in the compiler.)
- `shiftDown(from, pin, rows)`: moves a side road (everything on the white wires after that pin) down, so roads do not overlap. Only a first rough layout, `tidy` fixes the final one.

#### `literalOf(expr)`
`nil` gives null, bool/num/str give their value, anything else `undefined` (not a constant).

### `Ansekai/frontend/src/lib/kumi/compile.test.ts` — tests of the compiler

Run with `node --test`. If the environment variable `LUAU_COMPILE` points to the `luau-compile` program, every compiled source is also written to a temp folder and given to the real Luau compiler with `--null`; a non zero exit fails the test. The folder is removed in `after`. Without it, only text checks run.

Helpers: `compile(...)` (wraps the real `compile` plus the optional Luau check), `node(type, values, y)` (makes a node with a counter id), `wire(from, out, to, input)`, `graph(nodes, edges, variables)`.

Tests:
- "a call that reads data, adds to it and answers": rpc, data.get, add, data.set, return; checks the exact generated calls and that the file ends with `end)`.
- "every line knows its node, an error of Luau finds it": `nodeOfError` finds the log node, and gives `null` for text without a line.
- "a branch writes if and else, an empty false side writes no else".
- "for each and for range keep their values for later nodes" (room kind).
- "variables live at the top and keep their names": the header then `local score = 0`.
- "a table made inline can be changed after a call": `makeTable` with `setField` writes `rawset({ a = nil, b = nil }, "c", 3)`.
- "text is escaped for Luau".
- "mistakes are reported on their nodes": duplicate event, lonely node, wrong kind, bad wire.
- "a value of one event can't be read in another".
- "a circle of white wires is refused instead of looping forever".
- "a loop without On tick is told what it needs".
- "Luau is checked when luau-compile is there": an empty test that is skipped without `LUAU_COMPILE` (it only shows the skip message).
- "every node of the catalog makes code without throwing": for every catalog node and every kind it supports, compile a tiny graph and assert nothing throws. This is the test that catches a new catalog node that breaks the compiler.

### `Ansekai/frontend/src/lib/kumi/import.test.ts` — tests of the importer

Same optional `LUAU_COMPILE` check. Helper `shape(source)` replaces the numbers in local names (like `result3` to `result#`) because they depend on node order. Helper `drawn(source, kind)`: imports, asserts it drew, compiles the graph, asserts no problems, optionally runs the Luau compiler, then imports the compiled code again and asserts it compiles to the same shape (the round trip). Tests:
- "a call written by hand with locals, an if and a loop": a Sequence appears for lines after an if, and the loop adds `index` to the variable.
- "names of the function are its own, the event knows them": `function(c, p)` is rewritten with `ctx, params`.
- "a loop with a world at the top keeps it in a variable and makes it in On start".
- "a room with every player and physics bodies".
- "code Kumi wrote comes back as the same code".
- "what Kumi can't draw names its line": a table of cases (while, own function, assign to an unknown variable, code after return, top level code that is not an event, list tables, a top level computed value in a plugin, changed in an if, changed in a loop, a table sent to two places), each with the expected line and message pattern.
- "a value that changes in an if goes through a variable of the graph and keeps working".
- "a room checks a shot against the shapes of the moment the player saw": the lag compensation nodes `history.record`, `history.raycast`, `history.forget` are drawn. (History is the server feature that keeps past shapes of players so a shot can be checked against what the shooter saw.)
- "a mail keeps its template and gets an input for each parameter": four calls of `ansekai.mail.send` in a `player.verified` hook come back with their template, sender, language and parameter names, and compile to the same call. One of them names its language as a constant, another one reads it from the player data. Options the node doesn't know, like `subject`, are an error.

### `Ansekai/frontend/src/lib/kumi/layout.test.ts` — tests of tidy

Helper `drawn` imports code and requires success. `checkTidy(graph)` asserts no two node boxes (sizes from `guessSize`) overlap, and that every edge runs left to right (the source's right edge is not past the target's left edge). Tests: a plugin with a branch, a loop and values of values; a room with physics and two events; and "tidying a tidy graph moves nothing" (idempotent: `tidy(graph).nodes` deep equals the nodes).

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `Graph.version` | 1 | Only version of the format; `readGraph` always answers 1 |
| compile `header` | a comment line | First line of all generated code |
| nesting depth limit in `chain` | 60 | Deeper than this: "The graph is nested too deep" |
| locals per `local` line | 20 | Many locals are split over lines, Luau allows about 200 per function |
| `keywords` (compile.ts) | Luau words + ansekai, ctx, params, event, player, message, seconds | Names a variable can't take |
| `columnGap` / `rowGap` / `stackGap` | 80 / 60 / 24 | Spacing of `tidy` |
| `under` in `tidy` | 96 | Where value stacks start below the top of a row |
| default node size | 200x80 unknown, 170x76 symbol, 230 x (44 + rows*36 + fields*50) | `guessSize` |
| `gapX` / `gapY` (import.ts) | 340 / 260 | First placement spacing in the importer |
| `LUAU_COMPILE` env var | path of `luau-compile` | Makes the tests check output with the real compiler |
| `npm test` | `node --test src/lib/*.test.ts src/lib/kumi/*.test.ts` | Runs the tests (in `package.json`) |

## Things that bite

- The generated code is rewritten on every save. The header says so. Never edit it by hand; edit the graph (or use the import path, which makes a new graph).
- `lines` must stay in step with `source`: always add lines with `emit`, never by pushing to `lines` directly, or `nodeOfError` points at the wrong node.
- One white output may have only one wire. A second wire is dropped with a problem. Use the Sequence node.
- A value of a node that runs can only be read in an event that runs that node. Event outputs (`ctx`, `params`...) can only be read inside their own event.
- Local names have the node's position in `graph.nodes` in them (`result3`). Reordering nodes renames locals. The importer tests compare "shape" for this reason.
- `keywords` in compile.ts holds names the generated code uses (`ctx`, `params`, `seconds`...). If the catalog starts to use a new reserved name in its code, add it there.
- A wire carries one value. The importer refuses a local that changed inside an if or a loop and is read after it, and a table local read in two places. The fix it asks for: make it a variable with `local` at the top of the file.
- Plugin top level code runs on every call, so computed top level locals are refused in plugins. In loops and rooms they move into On start.
- The templates in `import.ts` are built from the catalog's own `expression`/`call` functions. If a catalog node writes code that is not one expression, or whose input markers are used twice in a different way, the importer will not find it. Importing and compiling must be kept as a round trip (the tests check it).
- A Send mail call is only drawn when its `template` and `from` are constants and its `params` are written as a table with names. A table that comes from a variable can't be drawn.
- Template order matters (biggest first). A new node with a code that is a part of another node's code may steal the match or be stolen.
- Parser limits are on purpose. `while`, `repeat`, `break`, `continue`, own functions, types, backticks, `...` and `[k] = v` table keys are errors with a line number.
- `luau.ts` `tokens`: `symbols` is searched in order. Put a longer operator before its shorter parts.
- `tidy` does not move variables or edges, only nodes. `tidy` with real measured `sizeOf` can differ from the guess; the tests use the guess.
- `pairs` and `ipairs` both import as For each, and For each compiles to `pairs`.
- Unclear: an unterminated normal string at the very end of the file (no newline) is not reported by `tokens`.

## How to change it

**Add a new kind of problem message.** In `compile.ts`, inside `compile`, call `problem(nodeId, "text")` where you detect it. Problems are deduplicated by node and text. Add a test in `compile.test.ts` using the `node`/`wire`/`graph` helpers and check `compiled.problems`.

**Add a new node that writes a normal call.** Add its definition in `nodes.ts` (other part of this module) with shape `statement` (or `pure`) and a `call` (or `expression`). The compiler needs nothing else, and `templatesOf` in `import.ts` picks it up so hand written code with that call draws as that node. Run the tests: "every node of the catalog makes code without throwing" and the round trip tests will tell you if it breaks. Only a node with its own control flow (like `branch`) needs a new `case` in `chain` in `compile.ts` and a case in `Importer.statement`.

**Add a new Luau syntax Kumi can read.** Edit `luau.ts`: add the token in `symbols` if it is an operator, and the parsing in `statement`, `simple` or `levels`. Add a tree kind to `Expr` or `Stmt` if needed, then handle it in `Importer` (`value` or `statement`) in `import.ts`, or the importer will fall to "Kumi has no node for this part of the line".

**Add a new event type.** Add the catalog entry in `nodes.ts` (shape `event` with `event.key/head/tail/outputs`). Then in `import.ts` add its parameter names to `eventShapes` and its call form to `eventOf`. In `compile.ts` nothing changes except, if it is required like On tick, a check next to "A loop needs On tick".

**Change spacing or layout.** Edit the constants at the top of `layout.ts` (`columnGap`, `rowGap`, `stackGap`, `under`) or the sizes in `guessSize`; run `layout.test.ts` (no overlap, left to right, idempotent). For the first placement of imported nodes use `gapX`/`gapY` in `import.ts`, but remember `tidy` runs at the end of `importCode` anyway.
