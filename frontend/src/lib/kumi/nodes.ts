import type { KumiKind, PinType, Value } from "./graph.ts";

// Every node Kumi offers, only what really exists in the sandbox is here, like the completions of the code editor

export type Pin = {
  id: string;
  label: string;
  type: PinType;
  optional?: boolean; // Left empty, the call gets nil or leaves it out
};

export type Field = {
  id: string;
  label: string;
  type: "text" | "number" | "boolean" | "select";
  options?: string[];
  default: Value;
};

export type Category = "Events" | "Flow" | "Variables" | "Values" | "Math" | "Logic" | "Text" | "Tables" | "Player Data" | "Realtime" | "Files" | "Cache" | "Rooms" | "This room" | "Server";

// What a node turns into, the compiler gives the inputs as Luau expressions, nil when nothing reaches them
export type Args = {
  in: Record<string, string | undefined>;
  values: Record<string, Value>;
};

export type EventCode = {
  head: (values: Record<string, Value>) => string; // Opens the function
  tail: (values: Record<string, Value>) => string; // Closes it
  outputs: Record<string, string>; // What an output of the event is inside the function
  key: (values: Record<string, Value>) => string; // Two events with the same key can't both be there
};

export type NodeDef = {
  type: string;
  title: string;
  category: Category;
  info: string;
  kinds: KumiKind[];
  shape: "event" | "statement" | "pure" | "flow";
  inputs: (values: Record<string, Value>) => Pin[];
  outputs: (values: Record<string, Value>) => Pin[];
  fields?: Field[];
  formula?: string; // What a node of two inputs does, like A > B, shown on the node so the order is never a guess
  expression?: (args: Args) => string; // A pure node
  call?: (args: Args) => string; // A statement, its first value output takes what it gives
  event?: EventCode;
};

const all: KumiKind[] = ["plugin", "loop", "room"];

export const hooks = ["player.registered", "player.signed_in"];

const exec = (id = "next", label = ""): Pin => ({ id, label, type: "exec" });
const pin = (id: string, label: string, type: PinType, optional = false): Pin => ({ id, label, type, optional });
const fixed = (pins: Pin[]) => () => pins;

// The arguments of a call, nil in the middle and nothing at the end
export function argumentList(values: (string | undefined)[]): string {
  let end = values.length;

  while (end > 0 && values[end - 1] === undefined) {
    end--;
  }

  return values
    .slice(0, end)
    .map((value) => value ?? "nil")
    .join(", ");
}

export function luauString(text: string): string {
  let out = '"';

  for (const char of text) {
    const code = char.codePointAt(0) ?? 0;

    if (char === '"' || char === "\\") {
      out += `\\${char}`;
    } else if (char === "\n") {
      out += "\\n";
    } else if (char === "\r") {
      out += "\\r";
    } else if (char === "\t") {
      out += "\\t";
    } else if (code < 32 || code === 127) {
      out += `\\${code}`;
    } else {
      out += char;
    }
  }

  return `${out}"`;
}

const text = (values: Record<string, Value>, id: string) => String(values[id] ?? "");

function event(type: string, title: string, kinds: KumiKind[], info: string, outputs: Pin[], code: EventCode, fields: Field[] = []): NodeDef {
  return { type, title, category: "Events", info, kinds, shape: "event", inputs: fixed([]), outputs: fixed([exec(), ...outputs]), fields, event: code };
}

function statement(type: string, title: string, category: Category, kinds: KumiKind[], info: string, inputs: Pin[], outputs: Pin[], call: (args: Args) => string, fields: Field[] = []): NodeDef {
  return { type, title, category, info, kinds, shape: "statement", inputs: fixed([exec("run"), ...inputs]), outputs: fixed([exec(), ...outputs]), fields, call };
}

// A call of the API: its inputs in order are its arguments
function api(type: string, title: string, category: Category, kinds: KumiKind[], info: string, path: string, inputs: Pin[], outputs: Pin[]): NodeDef {
  return statement(type, title, category, kinds, info, inputs, outputs, ({ in: args }) => `${path}(${argumentList(inputs.map((input) => args[input.id]))})`);
}

function pure(type: string, title: string, category: Category, info: string, inputs: Pin[], output: Pin, expression: (args: Args) => string, fields: Field[] = []): NodeDef {
  return { type, title, category, info, kinds: all, shape: "pure", inputs: fixed(inputs), outputs: fixed([output]), fields, expression };
}

function binary(type: string, title: string, category: Category, operator: string, formula: string, info: string, input: PinType, output: PinType): NodeDef {
  return {
    ...pure(type, title, category, info, [pin("a", "A", input), pin("b", "B", input)], pin("result", "", output), ({ in: args }) => `(${args.a ?? "nil"} ${operator} ${args.b ?? "nil"})`),
    formula,
  };
}

function library(type: string, title: string, category: Category, info: string, fn: string, inputs: Pin[], output: Pin): NodeDef {
  return pure(type, title, category, info, inputs, output, ({ in: args }) => `${fn}(${argumentList(inputs.map((input) => args[input.id]))})`);
}

const phases = (kinds: KumiKind[]) => [
  event("start", "On start", kinds, "Runs once when it starts.", [], { head: () => "ansekai.start(function(ctx)", tail: () => "end)", outputs: {}, key: () => "start" }),
  event(
    "tick",
    "On tick",
    kinds,
    "Runs at the tick rate. Variables keep their values between ticks.",
    [pin("seconds", "Seconds", "number"), pin("count", "Tick", "number")],
    { head: () => "ansekai.tick(function(ctx, seconds)", tail: () => "end)", outputs: { seconds: "seconds", count: "ctx.tick" }, key: () => "tick" },
  ),
  event("stop", "On stop", kinds, "Runs once when it stops, a crash skips it.", [], { head: () => "ansekai.stop(function(ctx)", tail: () => "end)", outputs: {}, key: () => "stop" }),
];

const roomEvent = (name: string, title: string, info: string, outputs: Pin[], parameters: string) =>
  event(`room.${name}`, title, ["room"], info, outputs, {
    head: () => `ansekai.on("${name}", function(${parameters})`,
    tail: () => "end)",
    outputs: Object.fromEntries(outputs.map((output) => [output.id, output.id])),
    key: () => name,
  });

const events: NodeDef[] = [
  event(
    "rpc",
    "On call",
    ["plugin"],
    "A function that game clients call. Its answer is what Return gives.",
    [pin("player", "Player", "string"), pin("params", "Params", "table")],
    {
      head: (values) => `ansekai.rpc(${luauString(text(values, "name"))}, function(ctx, params)`,
      tail: (values) => (values.public ? "end, { public = true })" : "end)"),
      outputs: { player: "ctx.player", params: "params" },
      key: (values) => `rpc:${text(values, "name")}`,
    },
    [
      { id: "name", label: "Name", type: "text", default: "myCall" },
      { id: "public", label: "Without a player", type: "boolean", default: false },
    ],
  ),
  event(
    "hook",
    "On hook",
    ["plugin"],
    "Runs by itself when something happens to a player.",
    [pin("player", "Player", "string")],
    { head: (values) => `ansekai.on(${luauString(text(values, "hook"))}, function(ctx, event)`, tail: () => "end)", outputs: { player: "event.player" }, key: (values) => `hook:${text(values, "hook")}` },
    [{ id: "hook", label: "Hook", type: "select", options: hooks, default: hooks[0] ?? "" }],
  ),
  event(
    "job",
    "Every few seconds",
    ["plugin"],
    "Runs by itself on a timer, every 60 seconds at most.",
    [],
    {
      head: (values) => `ansekai.every(${luauString(text(values, "name"))}, ${Math.max(1, Number(values.seconds) || 60)}, function()`,
      tail: () => "end)",
      outputs: {},
      key: (values) => `job:${text(values, "name")}`,
    },
    [
      { id: "name", label: "Name", type: "text", default: "myTimer" },
      { id: "seconds", label: "Seconds", type: "number", default: 60 },
    ],
  ),
  ...phases(["loop", "room"]),
  roomEvent("join", "On join", "Runs when a player joins the room.", [pin("player", "Player", "string")], "ctx, player"),
  roomEvent("leave", "On leave", "Runs when a player leaves or its connection drops.", [pin("player", "Player", "string")], "ctx, player"),
  roomEvent("message", "On message", "Runs for every message a player sends.", [pin("player", "Player", "string"), pin("message", "Message", "any")], "ctx, player, message"),
];

const flow: NodeDef[] = [
  {
    type: "branch",
    title: "Branch",
    category: "Flow",
    info: "Goes one way when the condition is true, the other way when it isn't.",
    kinds: all,
    shape: "flow",
    inputs: fixed([exec("run"), pin("condition", "Condition", "boolean")]),
    outputs: fixed([exec("true", "True"), exec("false", "False")]),
  },
  {
    type: "sequence",
    title: "Sequence",
    category: "Flow",
    info: "Runs its outputs one after the other.",
    kinds: all,
    shape: "flow",
    inputs: fixed([exec("run")]),
    outputs: (values) => Array.from({ length: Math.min(8, Math.max(2, Number(values.count) || 2)) }, (_, index) => exec(`then${index}`, `Then ${index + 1}`)),
    fields: [{ id: "count", label: "Outputs", type: "number", default: 2 }],
  },
  {
    type: "forEach",
    title: "For each",
    category: "Flow",
    info: "Runs the body for every key and value of a table, then goes on with Done.",
    kinds: all,
    shape: "flow",
    inputs: fixed([exec("run"), pin("table", "Table", "table")]),
    outputs: fixed([exec("body", "Body"), pin("key", "Key", "any"), pin("value", "Value", "any"), exec("done", "Done")]),
  },
  {
    type: "forRange",
    title: "For range",
    category: "Flow",
    info: "Counts from First to Last, the body runs for every number.",
    kinds: all,
    shape: "flow",
    inputs: fixed([exec("run"), pin("first", "First", "number"), pin("last", "Last", "number"), pin("step", "Step", "number", true)]),
    outputs: fixed([exec("body", "Body"), pin("index", "Index", "number"), exec("done", "Done")]),
  },
  {
    type: "return",
    title: "Return",
    category: "Flow",
    info: "Ends the event here. In a call the value is the answer the client gets.",
    kinds: all,
    shape: "flow",
    inputs: fixed([exec("run"), pin("value", "Value", "any", true)]),
    outputs: fixed([]),
  },
  statement("fail", "Fail", "Flow", all, "Stops this run, undoes its writes and reports the code. Small letters, digits and _.", [pin("code", "Code", "string")], [], ({ in: args }) => `ansekai.fail(${args.code ?? '"failed"'})`),
  statement("log", "Log", "Server", all, "Writes a line to the logs in the panel.", [pin("value", "Value", "any")], [], ({ in: args }) => `ansekai.log(${args.value ?? "nil"})`),
];

const variables: NodeDef[] = [
  {
    type: "getVariable",
    title: "Get",
    category: "Variables",
    info: "The value of a variable.",
    kinds: all,
    shape: "pure",
    inputs: fixed([]),
    outputs: fixed([pin("value", "", "any")]),
    fields: [{ id: "variable", label: "Variable", type: "select", default: "" }],
  },
  {
    type: "setVariable",
    title: "Set",
    category: "Variables",
    info: "Gives a variable a new value. In a loop or a room it stays between ticks.",
    kinds: all,
    shape: "flow",
    inputs: fixed([exec("run"), pin("value", "Value", "any")]),
    outputs: fixed([exec(), pin("value", "", "any")]),
    fields: [{ id: "variable", label: "Variable", type: "select", default: "" }],
  },
];

const values: NodeDef[] = [
  pure("number", "Number", "Values", "A number.", [], pin("value", "", "number"), ({ values: v }) => String(Number(v.value) || 0), [{ id: "value", label: "Value", type: "number", default: 0 }]),
  pure("text", "Text", "Values", "A piece of text.", [], pin("value", "", "string"), ({ values: v }) => luauString(text(v, "value")), [{ id: "value", label: "Value", type: "text", default: "" }]),
  pure("boolean", "Boolean", "Values", "True or false.", [], pin("value", "", "boolean"), ({ values: v }) => (v.value ? "true" : "false"), [{ id: "value", label: "Value", type: "boolean", default: false }]),
  pure("nil", "Nothing", "Values", "nil, the value that isn't there.", [], pin("value", "", "any"), () => "nil"),
  library("vector", "Make vector", "Values", "A vector of three numbers, rooms send it in their state.", "vector.create", [pin("x", "X", "number"), pin("y", "Y", "number"), pin("z", "Z", "number")], pin("value", "", "vector")),
  pure("vectorX", "Vector X", "Values", "The x of a vector.", [pin("vector", "Vector", "vector")], pin("value", "", "number"), ({ in: args }) => `${args.vector ?? "vector.zero"}.x`),
  pure("vectorY", "Vector Y", "Values", "The y of a vector.", [pin("vector", "Vector", "vector")], pin("value", "", "number"), ({ in: args }) => `${args.vector ?? "vector.zero"}.y`),
  pure("vectorZ", "Vector Z", "Values", "The z of a vector.", [pin("vector", "Vector", "vector")], pin("value", "", "number"), ({ in: args }) => `${args.vector ?? "vector.zero"}.z`),
];

const math: NodeDef[] = [
  binary("add", "Add", "Math", "+", "A + B", "A plus B.", "number", "number"),
  binary("subtract", "Subtract", "Math", "-", "A − B", "B taken away from A.", "number", "number"),
  binary("multiply", "Multiply", "Math", "*", "A × B", "A times B.", "number", "number"),
  binary("divide", "Divide", "Math", "/", "A ÷ B", "A divided by B.", "number", "number"),
  binary("modulo", "Remainder", "Math", "%", "A mod B", "What is left after A is divided by B.", "number", "number"),
  binary("power", "Power", "Math", "^", "A ^ B", "A to the power of B, 2 ^ 3 is 8.", "number", "number"),
  library("min", "Min", "Math", "The smaller one.", "math.min", [pin("a", "A", "number"), pin("b", "B", "number")], pin("result", "", "number")),
  library("max", "Max", "Math", "The bigger one.", "math.max", [pin("a", "A", "number"), pin("b", "B", "number")], pin("result", "", "number")),
  library("clamp", "Clamp", "Math", "Keeps a number between Min and Max.", "math.clamp", [pin("value", "Value", "number"), pin("min", "Min", "number"), pin("max", "Max", "number")], pin("result", "", "number")),
  library("floor", "Floor", "Math", "Rounds down.", "math.floor", [pin("value", "Value", "number")], pin("result", "", "number")),
  library("ceil", "Ceil", "Math", "Rounds up.", "math.ceil", [pin("value", "Value", "number")], pin("result", "", "number")),
  library("round", "Round", "Math", "Rounds to the closest whole number.", "math.round", [pin("value", "Value", "number")], pin("result", "", "number")),
  library("abs", "Absolute", "Math", "Without its sign.", "math.abs", [pin("value", "Value", "number")], pin("result", "", "number")),
  library("sqrt", "Square root", "Math", "The square root.", "math.sqrt", [pin("value", "Value", "number")], pin("result", "", "number")),
  statement("random", "Random", "Math", all, "A whole number from Min to Max, every run gets a new one.", [pin("min", "Min", "number"), pin("max", "Max", "number")], [pin("value", "Value", "number")], ({ in: args }) => `math.random(${args.min ?? "1"}, ${args.max ?? "100"})`),
  statement("time", "Now", "Math", all, "Seconds since 1970.", [], [pin("value", "Seconds", "number")], () => "os.time()"),
];

const logic: NodeDef[] = [
  binary("equal", "Equal", "Logic", "==", "A = B", "True when A and B are the same.", "any", "boolean"),
  binary("notEqual", "Not equal", "Logic", "~=", "A ≠ B", "True when A and B are different.", "any", "boolean"),
  binary("less", "Less", "Logic", "<", "A < B", "True when A is smaller than B.", "number", "boolean"),
  binary("lessEqual", "Less or equal", "Logic", "<=", "A ≤ B", "True when A is smaller than B or the same.", "number", "boolean"),
  binary("greater", "Greater", "Logic", ">", "A > B", "True when A is bigger than B.", "number", "boolean"),
  binary("greaterEqual", "Greater or equal", "Logic", ">=", "A ≥ B", "True when A is bigger than B or the same.", "number", "boolean"),
  binary("and", "And", "Logic", "and", "A and B", "True when both are true.", "boolean", "boolean"),
  binary("or", "Or", "Logic", "or", "A or B", "True when either is true.", "boolean", "boolean"),
  pure("not", "Not", "Logic", "True when the value isn't.", [pin("value", "Value", "boolean")], pin("result", "", "boolean"), ({ in: args }) => `(not ${args.value ?? "nil"})`),
  pure("isNil", "Is nothing", "Logic", "True when the value is nil.", [pin("value", "Value", "any")], pin("result", "", "boolean"), ({ in: args }) => `(${args.value ?? "nil"} == nil)`),
  pure("orDefault", "Or default", "Logic", "The value, or Default when it is nil.", [pin("value", "Value", "any"), pin("default", "Default", "any")], pin("result", "", "any"), ({ in: args }) => `(if ${args.value ?? "nil"} == nil then ${args.default ?? "nil"} else ${args.value ?? "nil"})`),
];

const texts: NodeDef[] = [
  pure("join", "Join", "Text", "A and then B as one text, Join of \"Hi \" and \"Sam\" is \"Hi Sam\".", [pin("a", "A", "any"), pin("b", "B", "any")], pin("result", "", "string"), ({ in: args }) => `(tostring(${args.a ?? '""'}) .. tostring(${args.b ?? '""'}))`),
  library("toText", "To text", "Text", "Any value as text.", "tostring", [pin("value", "Value", "any")], pin("result", "", "string")),
  library("toNumber", "To number", "Text", "Text as a number, nil when it isn't one.", "tonumber", [pin("value", "Value", "any")], pin("result", "", "number")),
  library("length", "Length", "Text", "The number of bytes of a text.", "string.len", [pin("value", "Text", "string")], pin("result", "", "number")),
  library("upper", "Upper", "Text", "In capital letters.", "string.upper", [pin("value", "Text", "string")], pin("result", "", "string")),
  library("lower", "Lower", "Text", "In small letters.", "string.lower", [pin("value", "Text", "string")], pin("result", "", "string")),
];

// The keys of a table node, written in its field and turned into inputs
const keysOf = (values: Record<string, Value>) =>
  text(values, "keys")
    .split(",")
    .map((key) => key.trim())
    .filter((key, index, list) => /^[A-Za-z_]\w*$/.test(key) && list.indexOf(key) === index);

const tables: NodeDef[] = [
  {
    type: "makeTable",
    title: "Make table",
    category: "Tables",
    info: "A table with the keys written in its settings, each one is an input.",
    kinds: all,
    shape: "pure",
    inputs: (values) => keysOf(values).map((key) => pin(key, key, "any", true)),
    outputs: fixed([pin("value", "", "table")]),
    fields: [{ id: "keys", label: "Keys, with commas", type: "text", default: "name, score" }],
    expression: ({ in: args, values: v }) => `{ ${keysOf(v).map((key) => `${key} = ${args[key] ?? "nil"}`).join(", ")} }`,
  },
  pure("emptyTable", "Empty table", "Tables", "A new table with nothing in it.", [], pin("value", "", "table"), () => "{}"),
  pure("getField", "Get field", "Tables", "The value of a key of a table.", [pin("table", "Table", "table"), pin("key", "Key", "any")], pin("value", "", "any"), ({ in: args }) => `(${args.table ?? "{}"})[${args.key ?? "nil"}]`),
  statement("setField", "Set field", "Tables", all, "Gives a key of a table a value.", [pin("table", "Table", "table"), pin("key", "Key", "any"), pin("value", "Value", "any")], [], ({ in: args }) => `rawset(${args.table ?? "{}"}, ${args.key ?? "nil"}, ${args.value ?? "nil"})`),
  library("count", "Count", "Tables", "The number of items of a list.", "rawlen", [pin("table", "List", "table")], pin("result", "", "number")),
  statement("insert", "Add to list", "Tables", all, "Puts a value at the end of a list.", [pin("table", "List", "table"), pin("value", "Value", "any")], [], ({ in: args }) => `table.insert(${args.table ?? "{}"}, ${args.value ?? "nil"})`),
];

const player = pin("player", "Player", "string");
const key = pin("key", "Key", "string");
const path = pin("path", "Path", "string");
const file = pin("id", "File", "string");
const result = (type: PinType = "any", label = "Result") => [pin("result", label, type)];

const services: NodeDef[] = [
  api("data.get", "Get data", "Player Data", all, "Reads a value of a player, nil if there is none.", "ansekai.data.get", [player, key], result("any", "Value")),
  api("data.list", "List data", "Player Data", all, "Every key of a player as a table.", "ansekai.data.list", [player], result("table", "Keys")),
  api("data.set", "Set data", "Player Data", all, "Saves a value. With a version it fails if the key changed, version 0 only creates.", "ansekai.data.set", [player, key, pin("value", "Value", "any"), pin("version", "Version", "number", true)], []),
  api("data.delete", "Delete data", "Player Data", all, "Deletes a key, the result says if it was there.", "ansekai.data.delete", [player, key], result("boolean", "Was there")),
  api("data.increment", "Increment data", "Player Data", all, "Adds to a number in one step and gives the new value.", "ansekai.data.increment", [player, key, pin("amount", "Amount", "number", true)], result("number", "New value")),
  api("realtime.get", "Get shared", "Realtime", all, "Reads a value the whole game shares, nil if there is none.", "ansekai.realtime.get", [path], result("any", "Value")),
  api("realtime.list", "List shared", "Realtime", all, "The values at and under a path as a table.", "ansekai.realtime.list", [pin("path", "Path", "string", true)], result("table", "Values")),
  api("realtime.set", "Set shared", "Realtime", all, "Saves a value, listening clients hear it when the run ends well.", "ansekai.realtime.set", [path, pin("value", "Value", "any"), pin("version", "Version", "number", true)], []),
  api("realtime.delete", "Delete shared", "Realtime", all, "Deletes a value, the result says if it was there.", "ansekai.realtime.delete", [path], result("boolean", "Was there")),
  api("storage.info", "File info", "Files", all, "Name, size, type, access and owner of a file, nil if there is none.", "ansekai.storage.info", [file], result("table", "Info")),
  api("storage.list", "List files", "Files", all, "A page of files from the newest, of one player or of the whole game.", "ansekai.storage.list", [pin("player", "Player", "string", true)], result("table", "Page")),
  api("storage.read", "Read file", "Files", all, "The bytes of a file of 1 MB at most as text, nil if there is none.", "ansekai.storage.read", [file], result("string", "Bytes")),
  api("storage.url", "File link", "Files", all, "A link that reads the file without a key, for an hour or the given seconds.", "ansekai.storage.url", [file, pin("seconds", "Seconds", "number", true)], result("string", "Link")),
  api("storage.delete", "Delete file", "Files", all, "Deletes a file, the result says if it was there.", "ansekai.storage.delete", [file], result("boolean", "Was there")),
  api("cache.get", "Get cached", "Cache", all, "Reads a key of the game. nil when it isn't there or ran out.", "ansekai.cache.get", [key, pin("player", "Player", "string", true)], result("any", "Value")),
  statement(
    "cache.set",
    "Set cached",
    "Cache",
    all,
    "Keeps a value for some seconds, gone after a restart.",
    [key, pin("value", "Value", "any"), pin("ttl", "Seconds", "number", true)],
    [],
    ({ in: args }) => `ansekai.cache.set(${args.key ?? '""'}, ${args.value ?? "nil"}${args.ttl ? `, { ttl = ${args.ttl} }` : ""})`,
  ),
  api("cache.delete", "Delete cached", "Cache", all, "Deletes a key, the result says if it was there.", "ansekai.cache.delete", [key, pin("player", "Player", "string", true)], result("boolean", "Was there")),
  api("cache.increment", "Increment cached", "Cache", all, "Adds to a number in one step and gives the new number.", "ansekai.cache.increment", [key, pin("by", "By", "number", true)], result("number", "New value")),
  api("rooms.create", "Open room", "Rooms", all, "Opens a room from a published template and gives its id.", "ansekai.rooms.create", [pin("template", "Template", "string"), pin("options", "Options", "table", true)], result("string", "Room")),
  api("rooms.add", "Send to room", "Rooms", all, "Sends a player to an open room. false when the room isn't open.", "ansekai.rooms.add", [pin("room", "Room", "string"), player], result("boolean", "Sent")),
  api("rooms.close", "Close room", "Rooms", all, "Ends an open room, the result is kept with its record.", "ansekai.rooms.close", [pin("room", "Room", "string"), pin("result", "Result", "any", true)], []),
  api("rooms.list", "List rooms", "Rooms", all, "The open rooms of the game.", "ansekai.rooms.list", [], result("table", "Rooms")),
];

const room: NodeDef[] = [
  pure("room.id", "Room id", "This room", "The id of this room.", [], pin("value", "", "string"), () => "ansekai.room.id"),
  pure("room.data", "Room data", "This room", "What the room was opened with.", [], pin("value", "", "any"), () => "ansekai.room.data"),
  api("room.players", "Players", "This room", ["room"], "The players in the room now.", "ansekai.room.players", [], result("table", "Players")),
  api("room.send", "Send", "This room", ["room"], "Sends a table to one player, false when it isn't in the room.", "ansekai.room.send", [player, pin("message", "Message", "any")], result("boolean", "Sent")),
  api("room.broadcast", "Broadcast", "This room", ["room"], "Sends a table to every player in the room.", "ansekai.room.broadcast", [pin("message", "Message", "any")], []),
  api("room.kick", "Kick", "This room", ["room"], "Sends a player out, it can join again.", "ansekai.room.kick", [player], []),
  api("room.close", "Close", "This room", ["room"], "Ends the room after this step, the result is kept with its record.", "ansekai.room.close", [pin("result", "Result", "any", true)], []),
  api("room.time", "Room time", "This room", ["room"], "The clock of the room in seconds since 1970, the one clients draw with.", "ansekai.room.time", [], result("number", "Seconds")),
  api("room.ping", "Ping", "This room", ["room"], "Seconds a message takes to a player and back.", "ansekai.room.ping", [player], result("number", "Seconds")),
  api("room.state.get", "Get state", "This room", ["room"], "A key of the state every player sees.", "ansekai.room.state.get", [key], result("any", "Value")),
  api("room.state.set", "Set state", "This room", ["room"], "Changes a key of the state, players get only what changed.", "ansekai.room.state.set", [key, pin("value", "Value", "any")], []),
  api("room.state.delete", "Delete state", "This room", ["room"], "Removes a key of the state.", "ansekai.room.state.delete", [key], []),
];

export const nodeDefs: NodeDef[] = [...events, ...flow, ...variables, ...values, ...math, ...logic, ...texts, ...tables, ...services, ...room].map((def) =>
  // Room nodes are only for rooms even when their helper said all
  def.category === "This room" ? { ...def, kinds: ["room"] } : def,
);

export const nodeDef = new Map(nodeDefs.map((def) => [def.type, def]));

// The value a field starts with, so a new node works without being touched
export function defaultValues(def: NodeDef): Record<string, Value> {
  return Object.fromEntries((def.fields ?? []).map((field) => [field.id, field.default]));
}
