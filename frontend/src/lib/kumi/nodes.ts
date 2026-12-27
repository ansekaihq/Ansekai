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
  hidden?: boolean; // Set by another field, nobody types it
};

export type Category =
  | "Events"
  | "Flow"
  | "Variables"
  | "Values"
  | "Math"
  | "Logic"
  | "Text"
  | "Tables"
  | "Physics"
  | "Physics 2D"
  | "Player Data"
  | "Realtime"
  | "Files"
  | "Cache"
  | "Rooms"
  | "Mail"
  | "This room"
  | "Server";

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
  symbol?: string; // An operator of two inputs draws as a small node with this between A above and B below
  expression?: (args: Args) => string; // A pure node
  call?: (args: Args) => string; // A statement, its first value output takes what it gives
  event?: EventCode;
};

const all: KumiKind[] = ["plugin", "loop", "room"];

export const hooks = ["player.registered", "player.signed_in", "player.verified"];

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
      // Always three digits, a shorter one would take a digit that follows it along
      out += `\\${String(code).padStart(3, "0")}`;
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

function binary(type: string, title: string, category: Category, operator: string, symbol: string, info: string, input: PinType, output: PinType): NodeDef {
  return {
    ...pure(type, title, category, info, [pin("a", "A", input), pin("b", "B", input)], pin("result", "", output), ({ in: args }) => `(${args.a ?? "nil"} ${operator} ${args.b ?? "nil"})`),
    symbol,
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
  binary("add", "Add", "Math", "+", "+", "A plus B.", "number", "number"),
  binary("subtract", "Subtract", "Math", "-", "−", "B taken away from A.", "number", "number"),
  binary("multiply", "Multiply", "Math", "*", "×", "A times B.", "number", "number"),
  binary("divide", "Divide", "Math", "/", "÷", "A divided by B.", "number", "number"),
  binary("modulo", "Remainder", "Math", "%", "mod", "What is left after A is divided by B.", "number", "number"),
  binary("power", "Power", "Math", "^", "^", "A to the power of B, 2 ^ 3 is 8.", "number", "number"),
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
  binary("equal", "Equal", "Logic", "==", "=", "True when A and B are the same.", "any", "boolean"),
  binary("notEqual", "Not equal", "Logic", "~=", "≠", "True when A and B are different.", "any", "boolean"),
  binary("less", "Less", "Logic", "<", "<", "True when A is smaller than B.", "number", "boolean"),
  binary("lessEqual", "Less or equal", "Logic", "<=", "≤", "True when A is smaller than B or the same.", "number", "boolean"),
  binary("greater", "Greater", "Logic", ">", ">", "True when A is bigger than B.", "number", "boolean"),
  binary("greaterEqual", "Greater or equal", "Logic", ">=", "≥", "True when A is bigger than B or the same.", "number", "boolean"),
  binary("and", "And", "Logic", "and", "and", "True when both are true. With other values it gives B when A is there, A when it is nil or false.", "any", "any"),
  binary("or", "Or", "Logic", "or", "or", "True when either is true. With other values it gives A, or B when A is nil or false, like a default.", "any", "any"),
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

// Physics: a world is made, bodies go in it, it steps at every tick and its bodies are read and pushed
// A world lives in a variable so the ticks of a loop or a room share it, the call of a plugin makes its own

// A world or a body that no wire reaches: the node already reports it, the code still has to be Luau
const missing = "table.freeze({})";

// A method of a world or a body, its inputs in order are its arguments
function method(type: string, title: string, category: Category, info: string, self: Pin, name: string, inputs: Pin[], outputs: Pin[]): NodeDef {
  return statement(type, title, category, all, info, [self, ...inputs], outputs, ({ in: args }) => `${args[self.id] ?? missing}:${name}(${argumentList(inputs.map((input) => args[input.id]))})`);
}

// A reading of a body: it reads the body when the node that needs it runs, so it is always the value of now
function reading(type: string, title: string, category: Category, info: string, self: Pin, name: string, output: Pin): NodeDef {
  return pure(type, title, category, info, [self], output, ({ in: args }) => `${args[self.id] ?? missing}:${name}()`);
}

const motion: Field = { id: "motion", label: "Motion", type: "select", options: ["dynamic", "static", "kinematic"], default: "dynamic" };
const sensor: Field = { id: "sensor", label: "Sensor, only reports touches", type: "boolean", default: false };

// The options table of a new body: what is wired or written, and the settings of the node
function bodyOptions(args: Args, keys: string[]): string {
  const parts = keys.filter((key) => args.in[key] !== undefined).map((key) => `${key} = ${args.in[key]}`);

  parts.push(`motion = ${luauString(text(args.values, "motion") || "dynamic")}`);

  if (args.values.sensor) {
    parts.push("sensor = true");
  }

  return `{ ${parts.join(", ")} }`;
}

function adder(type: string, title: string, category: Category, info: string, self: Pin, body: Pin, name: string, inputs: Pin[]): NodeDef {
  return statement(type, title, category, all, info, [self, ...inputs], [body], (args) => `${args.in[self.id] ?? missing}:${name}(${bodyOptions(args, inputs.map((input) => input.id))})`, [motion, sensor]);
}

function physicsNodes(dimensions: 2 | 3): NodeDef[] {
  const flat = dimensions === 2;
  const category: Category = flat ? "Physics 2D" : "Physics";
  const prefix = flat ? "physics2d" : "physics";
  const world = pin("world", "World", flat ? "world2d" : "world");
  const body = pin("body", "Body", flat ? "body2d" : "body");
  const position = pin("position", "Position", "vector", true);
  const mass = pin("mass", "Mass", "number", true);
  const turn: NodeDef[] = flat
    ? [
        reading(`${prefix}.angle`, "Angle", category, "How far the body turned, in radians.", body, "angle", pin("value", "", "number")),
        reading(`${prefix}.spin`, "Spin", category, "How fast the body turns, in radians a second.", body, "spin", pin("value", "", "number")),
        method(`${prefix}.setAngle`, "Set angle", category, "Turns the body to an angle in radians.", body, "setAngle", [pin("angle", "Angle", "number")], []),
        method(`${prefix}.setSpin`, "Set spin", category, "Makes the body turn this fast, in radians a second.", body, "setSpin", [pin("spin", "Spin", "number")], []),
      ]
    : [
        reading(`${prefix}.rotation`, "Rotation", category, "How the body is turned, as angles in radians around x, y and z.", body, "rotation", pin("value", "", "vector")),
        reading(`${prefix}.spin`, "Spin", category, "How fast the body turns around each axis.", body, "spin", pin("value", "", "vector")),
        method(`${prefix}.setRotation`, "Set rotation", category, "Turns the body to angles in radians around x, y and z.", body, "setRotation", [pin("rotation", "Rotation", "vector")], []),
        method(`${prefix}.setSpin`, "Set spin", category, "Makes the body turn this fast around each axis.", body, "setSpin", [pin("spin", "Spin", "vector")], []),
      ];

  return [
    statement(
      `${prefix}.world`,
      flat ? "Make 2D world" : "Make world",
      category,
      all,
      flat ? "A flat world of Box2D, for platformers and top down games. Keep it in a variable and step it in On tick." : "A world of Jolt Physics. Keep it in a variable and step it in On tick.",
      [pin("gravity", "Gravity", "vector", true), pin("maxBodies", "Max bodies", "number", true)],
      [world],
      ({ in: args }) => `ansekai.${prefix}.world({ ${[args.gravity && `gravity = ${args.gravity}`, args.maxBodies && `maxBodies = ${args.maxBodies}`].filter(Boolean).join(", ")} })`,
    ),
    adder(`${prefix}.addBox`, "Add box", category, flat ? "A box of this width and height, z is left out." : "A box of this width, height and depth.", world, body, "addBox", [pin("size", "Size", "vector"), position, mass]),
    flat
      ? adder(`${prefix}.addCircle`, "Add circle", category, "A circle of this radius.", world, body, "addCircle", [pin("radius", "Radius", "number"), position, mass])
      : adder(`${prefix}.addSphere`, "Add sphere", category, "A sphere of this radius.", world, body, "addSphere", [pin("radius", "Radius", "number"), position, mass]),
    adder(`${prefix}.addCapsule`, "Add capsule", category, "A capsule, a good shape for a character.", world, body, "addCapsule", [pin("radius", "Radius", "number"), pin(flat ? "length" : "height", flat ? "Length" : "Height", "number"), position, mass]),
    method(`${prefix}.step`, "Step", category, "Moves the world forward, give it the seconds of the tick.", world, "step", [pin("seconds", "Seconds", "number")], []),
    method(`${prefix}.raycast`, "Raycast", category, "The first body on a line, nil when nothing is there. The hit has body, point, normal and fraction.", world, "raycast", [pin("from", "From", "vector"), pin("to", "To", "vector")], [pin("hit", "Hit", "table")]),
    method(`${prefix}.contacts`, "Contacts", category, "What touched in the last step, a list of pairs with a and b. Go through it with For each.", world, "contacts", [], [pin("pairs", "Pairs", "table")]),
    method(`${prefix}.body`, "Find body", category, "A body of this world by its id, nil when it is gone.", world, "body", [pin("id", "Id", "number")], [body]),
    method(`${prefix}.bodyCount`, "Body count", category, "How many bodies are in the world.", world, "bodyCount", [], [pin("count", "Count", "number")]),
    reading(`${prefix}.position`, "Position", category, "Where the body is now.", body, "position", pin("value", "", "vector")),
    reading(`${prefix}.velocity`, "Velocity", category, "How fast the body moves and where to.", body, "velocity", pin("value", "", "vector")),
    reading(`${prefix}.id`, "Body id", category, "The id of a body, a client can keep it and find it again.", body, "id", pin("value", "", "number")),
    reading(`${prefix}.valid`, "Is there", category, "False once the body was removed.", body, "valid", pin("value", "", "boolean")),
    reading(`${prefix}.active`, "Is moving", category, "False when the body rests and the world stopped moving it.", body, "active", pin("value", "", "boolean")),
    ...turn,
    method(`${prefix}.setPosition`, "Set position", category, "Puts the body somewhere at once.", body, "setPosition", [pin("position", "Position", "vector")], []),
    method(`${prefix}.setVelocity`, "Set velocity", category, "Makes the body move this fast.", body, "setVelocity", [pin("velocity", "Velocity", "vector")], []),
    method(`${prefix}.addForce`, "Push", category, "A force on the body for the next step, like wind or a jetpack.", body, "addForce", [pin("force", "Force", "vector")], []),
    method(`${prefix}.addImpulse`, "Kick", category, "A sudden push, like a jump or a hit.", body, "addImpulse", [pin("impulse", "Impulse", "vector")], []),
    method(`${prefix}.moveTo`, "Move to", category, "Moves a kinematic body to a place within the seconds, like a moving platform.", body, "moveTo", [pin("position", "Position", "vector"), pin("seconds", "Seconds", "number")], []),
    method(`${prefix}.remove`, "Remove", category, "Takes the body out of the world.", body, "remove", [], []),
  ];
}

const physics: NodeDef[] = [
  ...physicsNodes(3),
  ...physicsNodes(2),
  pure("hit.body", "Hit body", "Physics", "The body a ray hit, nil when it hit nothing.", [pin("hit", "Hit", "table")], pin("value", "", "any"), ({ in: args }) => `(${args.hit ?? "nil"} and ${args.hit ?? "nil"}.body)`),
  pure("hit.point", "Hit point", "Physics", "Where a ray hit.", [pin("hit", "Hit", "table")], pin("value", "", "vector"), ({ in: args }) => `(${args.hit ?? "nil"} and ${args.hit ?? "nil"}.point)`),
  pure("hit.normal", "Hit normal", "Physics", "Which way the surface a ray hit faces.", [pin("hit", "Hit", "table")], pin("value", "", "vector"), ({ in: args }) => `(${args.hit ?? "nil"} and ${args.hit ?? "nil"}.normal)`),
];

const player = pin("player", "Player", "string");
const key = pin("key", "Key", "string");
const path = pin("path", "Path", "string");
const file = pin("id", "File", "string");
const result = (type: PinType = "any", label = "Result") => [pin("result", label, type)];

// The parameters of the picked template, each one is an input of the node
export const mailParams = (values: Record<string, Value>) =>
  text(values, "params")
    .split(",")
    .filter((name) => /^[a-z][a-z0-9_]{0,39}$/.test(name));

const reserved = new Set(["and", "break", "do", "else", "elseif", "end", "false", "for", "function", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"]);

// A mail has no text of its own here: it names a template, and its parameters come from the wires
const mail: NodeDef = {
  type: "mail.send",
  title: "Send mail",
  category: "Mail",
  info: "Sends a template of the Mail page to a player with a proven email. false when it can't go out, the logs say why. The language is one of the template, its first one when none is picked. With the same Only once text a player gets it once.",
  kinds: all,
  shape: "statement",
  inputs: (values) => [exec("run"), player, ...mailParams(values).map((name) => pin(`param_${name}`, name, "any")), pin("language", "Language", "string", true), pin("key", "Only once", "string", true)],
  outputs: fixed([exec(), ...result("boolean", "Sent")]),
  fields: [
    { id: "template", label: "Template", type: "select", default: "" },
    { id: "from", label: "From", type: "select", default: "" },
    { id: "params", label: "", type: "text", default: "", hidden: true },
  ],
  call: ({ in: args, values }) => {
    const params = mailParams(values).map((name) => `${reserved.has(name) ? `["${name}"]` : name} = ${args[`param_${name}`] ?? '""'}`);
    const options = [
      ...(text(values, "from") ? [`from = ${luauString(text(values, "from"))}`] : []),
      `template = ${luauString(text(values, "template"))}`,
      ...(args.language && args.language !== '""' ? [`language = ${args.language}`] : []),
      ...(params.length > 0 ? [`params = { ${params.join(", ")} }`] : []),
      ...(args.key ? [`key = ${args.key}`] : []),
    ];

    return `ansekai.mail.send(${args.player ?? '""'}, { ${options.join(", ")} })`;
  },
};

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
  mail,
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
  api(
    "room.sync.position",
    "Synced position",
    "This room",
    ["room"],
    "Where the first synced object of a player is, as the room last accepted it. Nil while it has none.",
    "ansekai.room.sync.position",
    [player],
    result("vector", "Position"),
  ),
  api("room.sync.objects", "Synced objects", "This room", ["room"], "The synced objects of a player, or of everyone without one, with where each is.", "ansekai.room.sync.objects", [pin("player", "Player", "string", true)], result("table", "Objects")),
  api("room.state.get", "Get state", "This room", ["room"], "A key of the state every player sees.", "ansekai.room.state.get", [key], result("any", "Value")),
  api("room.state.set", "Set state", "This room", ["room"], "Changes a key of the state, players get only what changed.", "ansekai.room.state.set", [key, pin("value", "Value", "any")], []),
  api("room.state.delete", "Delete state", "This room", ["room"], "Removes a key of the state.", "ansekai.room.state.delete", [key], []),
  api("history.record", "Record shapes", "This room", ["room"], "Keeps the hit shapes of a body for this tick, a table of parts like { head = { sphere = at, radius = 0.25 } }.", "ansekai.history.record", [pin("id", "Id", "string"), pin("parts", "Parts", "table")], []),
  api("history.forget", "Forget shapes", "This room", ["room"], "Takes a body out of the hit shapes, like a player who died or left.", "ansekai.history.forget", [pin("id", "Id", "string")], []),
  api(
    "history.raycast",
    "Raycast back",
    "This room",
    ["room"],
    "The nearest hit shape on a ray at the moment a player saw, nil when none. The hit has id, part, point, normal and distance.",
    "ansekai.history.raycast",
    [pin("at", "At", "number"), pin("origin", "Origin", "vector"), pin("direction", "Direction", "vector"), pin("distance", "Distance", "number"), pin("options", "Options", "table", true)],
    result("table", "Hit"),
  ),
  api(
    "history.raycast2d",
    "Raycast back 2D",
    "This room",
    ["room"],
    "The same on the plane of x and y for 2D games, z is left out. Record circles and rects like { body = { circle = at, radius = 0.5 } }.",
    "ansekai.history.raycast2d",
    [pin("at", "At", "number"), pin("origin", "Origin", "vector"), pin("direction", "Direction", "vector"), pin("distance", "Distance", "number"), pin("options", "Options", "table", true)],
    result("table", "Hit"),
  ),
];

export const nodeDefs: NodeDef[] = [...events, ...flow, ...variables, ...values, ...math, ...logic, ...texts, ...tables, ...physics, ...services, ...room].map((def) =>
  // Room nodes are only for rooms even when their helper said all
  def.category === "This room" ? { ...def, kinds: ["room"] } : def,
);

export const nodeDef = new Map(nodeDefs.map((def) => [def.type, def]));

// The value a field starts with, so a new node works without being touched
export function defaultValues(def: NodeDef): Record<string, Value> {
  return Object.fromEntries((def.fields ?? []).map((field) => [field.id, field.default]));
}
