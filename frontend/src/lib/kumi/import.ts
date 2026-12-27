import type { Graph, GraphEdge, GraphNode, KumiKind, PinType, Value, Variable } from "./graph.ts";
import { LuauError, parse, type Expr, type Stmt } from "./luau.ts";
import { fits } from "./compile.ts";
import { tidy } from "./layout.ts";
import { defaultValues, hooks, mailParams, nodeDef, nodeDefs, type NodeDef, type Pin } from "./nodes.ts";

// Code back into a graph: every node of the catalog says what code it writes, a piece of code becomes the node whose code it matches
// Code that no node writes, like a while or a function of its own, can't be drawn and the answer says on which line

export type Imported = { graph: Graph } | { error: string; line: number | null };

type Template = { def: NodeDef; expr: Expr; size: number; optional: Set<string>; flags: Set<string> };

type Val = { node: string; pin: string; type: PinType } | { literal: Value; type: PinType };

type Cursor = { node: string; pin: string } | null;

// A branch runs only sometimes: the side of an if, the body of a loop
// A name that changed in a branch is "changed" outside of it, the value it has there depends on whether the branch ran
type Scope = { names: Map<string, Val | "declared" | "changed">; parent: Scope | null; branch?: boolean };

type EventContext = { event: GraphNode; def: NodeDef; renames: Map<string, string> };

const gapX = 340;
const gapY = 260;

let templates: { pure: Template[]; statement: Template[] } | null = null;

function size(expr: Expr): number {
  return JSON.stringify(expr).length;
}

// The code a node writes with a marker in each of its inputs and settings, read back into a tree
function templatesOf() {
  if (templates) {
    return templates;
  }

  const pure: Template[] = [];
  const statement: Template[] = [];
  const skip = new Set(["getVariable", "setVariable", "number", "text", "boolean", "nil", "makeTable", "mail.send"]);

  for (const def of nodeDefs) {
    if (skip.has(def.type) || (def.shape !== "pure" && def.shape !== "statement")) {
      continue;
    }

    const values: Record<string, Value> = defaultValues(def);
    const flags = new Set<string>();

    for (const field of def.fields ?? []) {
      if (field.type === "text" || field.type === "select") {
        values[field.id] = `__field_${field.id}`;
      } else if (field.type === "boolean") {
        values[field.id] = true;
        flags.add(field.id);
      }
    }

    const inputs = def.inputs(values).filter((input) => input.type !== "exec");
    const args = Object.fromEntries(inputs.map((input) => [input.id, `__in_${input.id}`]));
    const text = def.shape === "pure" ? def.expression?.({ in: args, values }) : def.call?.({ in: args, values });

    if (!text) {
      continue;
    }

    try {
      const tree = parse(def.shape === "pure" ? `return ${text}` : text)[0];
      const expr = tree?.k === "return" ? tree.values[0] : tree?.k === "call" ? tree.e : undefined;

      if (expr) {
        const template = { def, expr, size: size(expr), optional: new Set(inputs.filter((input) => input.optional).map((input) => input.id)), flags };

        (def.shape === "pure" ? pure : statement).push(template);
      }
    } catch {
      // A node whose code is no expression, like Set field, is matched by hand below
    }
  }

  // The template with more in it is the better match: Join before To text
  pure.sort((a, b) => b.size - a.size);
  statement.sort((a, b) => b.size - a.size);
  templates = { pure, statement };

  return templates;
}

// The inputs of Send mail come from the parameters its code names, so its code to match is made for each call
function mailTemplateOf(expr: Expr): { template: Template; values: Record<string, Value> } | null {
  const isSend = expr.k === "call" && expr.fn.k === "index" && expr.fn.key.k === "str" && expr.fn.key.v === "send" && expr.fn.obj.k === "index" && expr.fn.obj.key.k === "str" && expr.fn.obj.key.v === "mail";
  const options = isSend ? expr.args[1] : undefined;

  if (options?.k !== "table") {
    return null;
  }

  const part = (name: string) => options.fields.find((field) => field.key === name)?.value;
  const [from, template, params] = [part("from"), part("template"), part("params")];

  if ((from && from.k !== "str") || template?.k !== "str" || (params && (params.k !== "table" || params.fields.some((field) => field.key === null)))) {
    return null;
  }

  const def = nodeDef.get("mail.send")!;
  const names = params?.k === "table" ? params.fields.map((field) => field.key!) : [];
  const values: Record<string, Value> = { from: from?.k === "str" ? from.v : "", template: template.v, params: names.join(",") };

  if (mailParams(values).length !== names.length) {
    return null;
  }

  const inputs = def.inputs(values).filter((input) => input.type !== "exec" && ((input.id !== "key" && input.id !== "language") || part(input.id)));
  const tree = parse(def.call!({ in: Object.fromEntries(inputs.map((input) => [input.id, `__in_${input.id}`])), values }))[0];

  return tree?.k === "call" ? { template: { def, expr: tree.e, size: 0, optional: new Set(), flags: new Set() }, values } : null;
}

type Binding = { inputs: Map<string, Expr>; fields: Map<string, Value> };

function same(a: Expr, b: Expr) {
  return JSON.stringify(a) === JSON.stringify(b);
}

// Something the code can leave out: an optional input, or a table of only those and of settings that are off
function canMiss(template: Template, expr: Expr, binding: Binding): boolean {
  if (expr.k === "name" && expr.name.startsWith("__in_")) {
    return template.optional.has(expr.name.slice(5));
  }

  if (expr.k === "table") {
    return expr.fields.every((field) => (field.key && template.flags.has(field.key) ? (binding.fields.set(field.key, false), true) : canMiss(template, field.value, binding)));
  }

  return expr.k === "str" && expr.v.startsWith("__field_");
}

function unify(template: Template, t: Expr, c: Expr, binding: Binding): boolean {
  if (t.k === "name" && t.name.startsWith("__in_")) {
    const id = t.name.slice(5);
    const bound = binding.inputs.get(id);

    if (bound) {
      return same(bound, c);
    }

    binding.inputs.set(id, c);
    return true;
  }

  if (t.k === "str" && t.v.startsWith("__field_")) {
    if (c.k !== "str") {
      return false;
    }

    binding.fields.set(t.v.slice(8), c.v);
    return true;
  }

  if (t.k !== c.k) {
    return false;
  }

  switch (t.k) {
    case "nil":
      return true;
    case "bool":
    case "num":
    case "str":
      return t.v === (c as typeof t).v;
    case "name":
      return t.name === (c as typeof t).name;
    case "index": {
      const code = c as typeof t;

      return unify(template, t.obj, code.obj, binding) && unify(template, t.key, code.key, binding);
    }
    case "call": {
      const code = c as typeof t;

      return unify(template, t.fn, code.fn, binding) && unifyArgs(template, t.args, code.args, binding);
    }
    case "method": {
      const code = c as typeof t;

      return t.name === code.name && unify(template, t.obj, code.obj, binding) && unifyArgs(template, t.args, code.args, binding);
    }
    case "table": {
      const code = c as typeof t;

      for (const field of code.fields) {
        const match = t.fields.find((item) => item.key !== null && item.key === field.key);

        if (!match) {
          return false;
        }

        // A setting that is on writes true, the code may say true or false
        if (match.key && template.flags.has(match.key)) {
          if (field.value.k !== "bool") {
            return false;
          }

          binding.fields.set(match.key, field.value.v);
          continue;
        }

        if (!unify(template, match.value, field.value, binding)) {
          return false;
        }
      }

      return t.fields.every((field) => code.fields.some((item) => item.key === field.key) || (field.key && template.flags.has(field.key) ? (binding.fields.set(field.key, false), true) : canMiss(template, field.value, binding)));
    }
    case "bin": {
      const code = c as typeof t;

      return t.op === code.op && unify(template, t.a, code.a, binding) && unify(template, t.b, code.b, binding);
    }
    case "un": {
      const code = c as typeof t;

      return t.op === code.op && unify(template, t.a, code.a, binding);
    }
    case "ifexp": {
      const code = c as typeof t;

      return unify(template, t.cond, code.cond, binding) && unify(template, t.yes, code.yes, binding) && unify(template, t.no, code.no, binding);
    }
    default:
      return false;
  }
}

function unifyArgs(template: Template, t: Expr[], c: Expr[], binding: Binding) {
  if (c.length > t.length) {
    return false;
  }

  return t.every((arg, index) => (index < c.length ? unify(template, arg, c[index]!, binding) : canMiss(template, arg, binding)));
}

// A name, or a chain like ctx.player, written the way Kumi writes it
function pathOf(expr: Expr, renames: Map<string, string>): string | null {
  if (expr.k === "name") {
    return renames.get(expr.name) ?? expr.name;
  }

  if (expr.k === "index" && expr.key.k === "str") {
    const base = pathOf(expr.obj, renames);

    return base === null ? null : `${base}.${expr.key.v}`;
  }

  return null;
}

function literalType(value: Value): PinType {
  return typeof value === "number" ? "number" : typeof value === "string" ? "string" : typeof value === "boolean" ? "boolean" : "any";
}

// What an event looks like in code and the names its function gives its values
const eventShapes: Record<string, { params: string[] }> = {
  rpc: { params: ["ctx", "params"] },
  hook: { params: ["ctx", "event"] },
  job: { params: [] },
  start: { params: ["ctx"] },
  tick: { params: ["ctx", "seconds"] },
  stop: { params: ["ctx"] },
  "room.join": { params: ["ctx", "player"] },
  "room.leave": { params: ["ctx", "player"] },
  "room.message": { params: ["ctx", "player", "message"] },
};

class Builder {
  readonly nodes: GraphNode[] = [];
  readonly edges: GraphEdge[] = [];
  readonly variables: Variable[] = [];
  private count = 0;

  add(type: string, x: number, y: number, values: Record<string, Value> = {}): GraphNode {
    const def = nodeDef.get(type)!;
    const node: GraphNode = { id: `i${++this.count}`, type, x, y, values: { ...defaultValues(def), ...values } };

    this.nodes.push(node);

    return node;
  }

  node(id: string) {
    return this.nodes.find((item) => item.id === id)!;
  }

  wire(from: string, out: string, to: string, input: string) {
    this.edges.push({ id: `w${++this.count}`, from, out, to, in: input });
  }
}

export function importCode(source: string, kind: KumiKind): Imported {
  try {
    // The importer only knows the order of things, the layout of the editor lines them up
    return { graph: tidy(new Importer(kind).run(parse(source))) };
  } catch (error) {
    if (error instanceof LuauError) {
      return { error: error.message, line: error.line };
    }

    throw error;
  }
}

class Importer {
  private readonly build = new Builder();
  private readonly variables = new Map<string, Variable>();
  private readonly tables = new Map<string, boolean>(); // A table a local was made from, by its node, and whether something read it yet
  private event: EventContext | null = null;
  private row = 0;

  private readonly kind: KumiKind;

  constructor(kind: KumiKind) {
    this.kind = kind;
  }

  run(top: Stmt[]): Graph {
    const starts: Stmt[] = []; // Code at the top that makes a value, a loop or a room runs it once at its start
    const events: { type: string; values: Record<string, Value>; fn: Extract<Expr, { k: "func" }>; line: number }[] = [];

    for (const statement of top) {
      if (statement.k === "local") {
        statement.names.forEach((name, index) => {
          const value = statement.values[index];
          const literal = value && literalOf(value);

          if (!value || literal !== undefined) {
            const initial = literal ?? null;

            this.variables.set(name, { id: `v${this.variables.size + 1}`, name, type: initial === null ? "any" : (literalType(initial) as Variable["type"]), initial });
            return;
          }

          if (this.kind === "plugin") {
            throw new LuauError(statement.line, "a plugin runs its top on every call, put this inside an event");
          }

          this.variables.set(name, { id: `v${this.variables.size + 1}`, name, type: "any", initial: null });
          starts.push({ k: "assign", targets: [{ k: "name", name }], values: [value], line: statement.line });
        });

        continue;
      }

      if (statement.k === "call") {
        events.push(this.eventOf(statement.e, statement.line));
        continue;
      }

      throw new LuauError(statement.line, "Kumi draws the top of the code as variables and events only");
    }

    this.build.variables.push(...this.variables.values());

    // The values made at the top come first in On start, before what the code itself does there
    if (starts.length > 0) {
      const start = events.find((event) => event.type === "start");

      if (start) {
        start.fn = { ...start.fn, body: [...starts, ...start.fn.body] };
      } else {
        events.unshift({ type: "start", values: {}, fn: { k: "func", params: ["ctx"], body: starts, line: starts[0]!.line }, line: starts[0]!.line });
      }
    }

    // On start goes first, the values it makes give the variables their types before the other events read them
    events.sort((a, b) => Number(b.type === "start") - Number(a.type === "start"));

    for (const event of events) {
      this.drawEvent(event);
    }

    return { version: 1, nodes: this.build.nodes, edges: this.build.edges, variables: this.build.variables };
  }

  private eventOf(expr: Expr, line: number): { type: string; values: Record<string, Value>; fn: Extract<Expr, { k: "func" }>; line: number } {
    const call = expr.k === "call" ? expr : null;
    const path = call && pathOf(call.fn, new Map());
    const args = call?.args ?? [];
    const fn = args.find((arg): arg is Extract<Expr, { k: "func" }> => arg.k === "func");
    const text = (arg: Expr | undefined) => (arg?.k === "str" ? arg.v : null);

    if (!call || !fn) {
      throw new LuauError(line, "Kumi draws events like ansekai.rpc(\"name\", function(ctx, params) ... end)");
    }

    if (path === "ansekai.rpc" && text(args[0]) !== null) {
      const options = args[2];
      const open = options?.k === "table" && options.fields.some((field) => field.key === "public" && field.value.k === "bool" && field.value.v);

      return { type: "rpc", values: { name: text(args[0]), public: open }, fn, line };
    }

    if (path === "ansekai.every" && text(args[0]) !== null && args[1]?.k === "num") {
      return { type: "job", values: { name: text(args[0]), seconds: args[1].v }, fn, line };
    }

    if (path === "ansekai.on" && text(args[0]) !== null) {
      const name = text(args[0])!;

      if (hooks.includes(name)) {
        return { type: "hook", values: { hook: name }, fn, line };
      }

      if (["join", "leave", "message"].includes(name)) {
        return { type: `room.${name}`, values: {}, fn, line };
      }
    }

    if (path === "ansekai.start" || path === "ansekai.tick" || path === "ansekai.stop") {
      return { type: path.slice(8), values: {}, fn, line };
    }

    throw new LuauError(line, "Kumi has no event for this call");
  }

  private drawEvent({ type, values, fn }: { type: string; values: Record<string, Value>; fn: Extract<Expr, { k: "func" }> }) {
    const shape = eventShapes[type]!;
    const event = this.build.add(type, 0, this.row * gapY * 2.4, values);
    const renames = new Map<string, string>();

    shape.params.forEach((canonical, index) => {
      const name = fn.params[index];

      if (name) {
        renames.set(name, canonical);
      }
    });

    this.event = { event, def: nodeDef.get(type)!, renames };
    this.block(fn.body, { node: event.id, pin: "next" }, { names: new Map(), parent: null }, 0);
    this.row += 1 + this.lanes;
    this.lanes = 0;
  }

  private lanes = 0;

  // Where the next node of a white wire goes: to the right, and down for every side road
  private placeAfter(cursor: NonNullable<Cursor>, lane: number) {
    const from = this.build.node(cursor.node);

    return { x: from.x + gapX, y: from.y + lane * gapY };
  }

  private append(type: string, cursor: Cursor, line: number, values: Record<string, Value> = {}, lane = 0): GraphNode {
    if (!cursor) {
      throw new LuauError(line, "this line comes after a return and never runs");
    }

    const at = this.placeAfter(cursor, lane);
    const node = this.build.add(type, at.x, at.y, values);

    this.build.wire(cursor.node, cursor.pin, node.id, "run");

    return node;
  }

  private lookup(scope: Scope, name: string): Val | "declared" | "changed" | undefined {
    for (let item: Scope | null = scope; item; item = item.parent) {
      if (item.names.has(name)) {
        return item.names.get(name);
      }
    }

    return undefined;
  }

  // A wire carries one value: a local that changes inside an if or a loop keeps the new value only in there, reading it after them is refused
  private rebind(scope: Scope, name: string, value: Val): boolean {
    let crossed = false;

    for (let item: Scope | null = scope; item; item = item.parent) {
      if (item.names.has(name)) {
        if (crossed) {
          scope.names.set(name, value);
          item.names.set(name, "changed");
        } else {
          item.names.set(name, value);
        }

        return true;
      }

      crossed = crossed || item.branch === true;
    }

    return false;
  }

  // Put a value into an input: a constant stays in the node when the input can hold one, everything else comes on a wire
  private feed(value: Val, node: GraphNode, pin: Pin, depth: number, index: number) {
    if ("literal" in value) {
      if (value.literal === null && pin.optional) {
        return;
      }

      const inline = (pin.type === "number" && typeof value.literal === "number") || (pin.type === "string" && typeof value.literal === "string") || (pin.type === "boolean" && typeof value.literal === "boolean") || (pin.type === "any" && value.literal !== null && typeof value.literal !== "boolean");

      if (inline) {
        node.values = { ...node.values, [pin.id]: value.literal };
        return;
      }

      const type = value.literal === null ? "nil" : typeof value.literal === "number" ? "number" : typeof value.literal === "boolean" ? "boolean" : "text";
      const constant = this.build.add(type, node.x - 220 - depth * 30, node.y + 150 + index * 80, value.literal === null ? {} : { value: value.literal });

      this.build.wire(constant.id, "value", node.id, pin.id);
      return;
    }

    this.build.wire(value.node, value.pin, node.id, pin.id);
  }

  // A node made from a template: its inputs come from the code the markers stood for
  // The inputs come first: a call inside them runs before this node on the white wire, a node that runs goes on the wire itself
  private fromTemplate(found: { template: Template; binding: Binding }, at: { x: number; y: number }, runs: boolean, cursor: { at: Cursor } | null, scope: Scope, depth: number, line: number): GraphNode {
    const { template, binding } = found;
    const values: Record<string, Value> = Object.fromEntries(binding.fields);
    const inputs = template.def.inputs({ ...defaultValues(template.def), ...values }).filter((input) => input.type !== "exec");
    const place = runs && cursor?.at ? this.placeAfter(cursor.at, 0) : at;
    const fed = inputs.map((input, index) => {
      const code = binding.inputs.get(input.id);

      return code ? this.value(code, scope, cursor, depth + 1, line, { x: place.x - 260 - depth * 20, y: place.y + 170 + index * 90 }) : null;
    });
    const node = runs ? this.append(template.def.type, cursor?.at ?? null, line, values) : this.build.add(template.def.type, at.x, at.y, values);

    if (runs && cursor) {
      cursor.at = { node: node.id, pin: "next" };
    }

    fed.forEach((value, index) => value && this.feed(value, node, inputs[index]!, depth, index));

    return node;
  }

  // The type a name has without making anything, null when it takes a node to know
  private typeOf(expr: Expr, scope: Scope): PinType | null {
    if (expr.k !== "name") {
      return null;
    }

    const known = this.lookup(scope, expr.name);

    if (known && known !== "declared" && known !== "changed") {
      return known.type;
    }

    return this.variables.get(expr.name)?.type ?? null;
  }

  // The first template whose inputs fit the types the code already knows, a body of 2D never goes to a node of 3D
  private choose(list: Template[], expr: Expr, scope: Scope) {
    const mail = mailTemplateOf(expr);
    const mailBinding: Binding = { inputs: new Map(), fields: new Map(Object.entries(mail?.values ?? {})) };

    if (mail && list === templatesOf().statement && unify(mail.template, mail.template.expr, expr, mailBinding)) {
      return { template: mail.template, binding: mailBinding };
    }

    for (const template of list) {
      const binding: Binding = { inputs: new Map(), fields: new Map() };

      if (!unify(template, template.expr, expr, binding)) {
        continue;
      }

      const pins = template.def.inputs({ ...defaultValues(template.def), ...Object.fromEntries(binding.fields) });
      const fitting = [...binding.inputs].every(([id, code]) => {
        const type = this.typeOf(code, scope);
        const pin = pins.find((item) => item.id === id);

        return !type || !pin || fits(type, pin.type);
      });

      if (fitting) {
        return { template, binding };
      }
    }

    return null;
  }

  // The value of an expression: a constant, a value the code already has, or a node that makes it
  // A call that does something runs on the white wire at the cursor, right before the line that needs it
  private value(expr: Expr, scope: Scope, cursor: { at: Cursor } | null, depth: number, line: number, at: { x: number; y: number }): Val {
    const literal = literalOf(expr);

    if (literal !== undefined) {
      return { literal, type: literalType(literal) };
    }

    const context = this.event!;
    const path = pathOf(expr, context.renames);

    if (expr.k === "name") {
      const known = this.lookup(scope, expr.name);

      if (known === "declared") {
        throw new LuauError(line, `${expr.name} is read before it gets a value`);
      }

      if (known === "changed") {
        throw new LuauError(line, `${expr.name} got a new value inside an if or a loop, Kumi can't carry it out of there: make ${expr.name} a variable with local at the top`);
      }

      // A table on a wire is made again at every place it goes, a list that grows in one place would be empty in the next
      if (known && "node" in known && this.tables.has(known.node)) {
        if (this.tables.get(known.node)) {
          throw new LuauError(line, `${expr.name} is a table that goes to more than one place, Kumi would make a new one for each: make ${expr.name} a variable with local at the top`);
        }

        this.tables.set(known.node, true);
      }

      if (known) {
        return known;
      }

      const variable = this.variables.get(expr.name);

      if (variable) {
        const node = this.build.add("getVariable", at.x, at.y, { variable: variable.id });

        return { node: node.id, pin: "value", type: variable.type };
      }
    }

    // A value of the event, like params or ctx.player
    if (path !== null) {
      const output = Object.entries(context.def.event!.outputs).find(([, code]) => code === path);

      if (output) {
        const pin = context.def.outputs({}).find((item) => item.id === output[0])!;

        return { node: context.event.id, pin: pin.id, type: pin.type };
      }

      if (expr.k === "name") {
        throw new LuauError(line, `Kumi doesn't know ${expr.name} here`);
      }
    }

    // A table with names as keys is Make table, an empty one is Empty table
    if (expr.k === "table" && expr.fields.length > 0) {
      if (expr.fields.some((field) => field.key === null)) {
        throw new LuauError(line, "Kumi draws tables with names as keys, a list starts empty and grows with Add to list");
      }

      const keys = expr.fields.map((field) => field.key!);
      const node = this.build.add("makeTable", at.x, at.y, { keys: keys.join(", ") });
      const inputs = nodeDef.get("makeTable")!.inputs(node.values ?? {});

      expr.fields.forEach((field, index) => {
        const pin = inputs.find((input) => input.id === field.key);

        if (pin) {
          this.feed(this.value(field.value, scope, cursor, depth + 1, line, { x: node.x - 260, y: node.y + 170 + index * 90 }), node, pin, depth, index);
        }
      });

      return { node: node.id, pin: "value", type: "table" };
    }

    const pure = this.choose(templatesOf().pure, expr, scope);

    if (pure) {
      const node = this.fromTemplate(pure, at, false, cursor, scope, depth, line);
      const output = pure.template.def.outputs(node.values ?? {})[0]!;

      return { node: node.id, pin: output.id, type: output.type };
    }

    // Text put together with .. is Join
    if (expr.k === "bin" && expr.op === "..") {
      const node = this.build.add("join", at.x, at.y);
      const inputs = nodeDef.get("join")!.inputs({});

      [expr.a, expr.b].forEach((part, index) => this.feed(this.value(part, scope, cursor, depth + 1, line, { x: node.x - 260, y: node.y + 170 + index * 90 }), node, inputs[index]!, depth, index));

      return { node: node.id, pin: "result", type: "string" };
    }

    const statement = this.choose(templatesOf().statement, expr, scope);

    if (statement && cursor) {
      const node = this.fromTemplate(statement, at, true, cursor, scope, depth, line);
      const output = statement.template.def.outputs(node.values ?? {}).find((item) => item.type !== "exec");

      if (!output) {
        throw new LuauError(line, `${statement.template.def.title} gives no value`);
      }

      return { node: node.id, pin: output.id, type: output.type };
    }

    throw new LuauError(line, "Kumi has no node for this part of the line");
  }

  private block(body: Stmt[], start: Cursor, scope: Scope, lane: number): Cursor {
    let cursor = start;

    body.forEach((statement, index) => {
      const rest = body.length - index - 1;

      cursor = this.statement(statement, cursor, scope, rest, lane);
    });

    return cursor;
  }

  private statement(statement: Stmt, start: Cursor, scope: Scope, rest: number, lane: number): Cursor {
    const line = statement.line;
    const holder = { at: start };
    const near = () => {
      const node = holder.at ? this.build.node(holder.at.node) : this.event!.event;

      return { x: node.x + gapX / 2, y: node.y + gapY * 0.65 };
    };

    if (!start) {
      throw new LuauError(line, "this line comes after a return and never runs");
    }

    switch (statement.k) {
      case "local": {
        statement.names.forEach((name, index) => {
          const value = statement.values[index];

          const made = value ? this.value(value, scope, holder, 0, line, near()) : "declared";

          if (value?.k === "table" && made !== "declared" && "node" in made) {
            this.tables.set(made.node, false);
          }

          scope.names.set(name, made);
        });

        return holder.at;
      }
      case "assign": {
        const values = statement.values.map((value) => this.value(value, scope, holder, 0, line, near()));

        statement.targets.forEach((target, index) => {
          const value = values[index] ?? { literal: null, type: "any" };

          if (target.k === "name") {
            if (this.rebind(scope, target.name, value)) {
              return;
            }

            const variable = this.variables.get(target.name);

            if (!variable) {
              throw new LuauError(line, `${target.name} is no variable of the graph, make it with local at the top`);
            }

            // A variable made from a value at the top takes the type of that value, so a world of 2D stays one
            if (variable.type === "any" && !("literal" in value)) {
              variable.type = value.type === "exec" ? "any" : value.type;
            }

            const node = this.append("setVariable", holder.at, line, { variable: variable.id });

            this.feed(value, node, { id: "value", label: "Value", type: "any" }, 0, 0);
            holder.at = { node: node.id, pin: "next" };
            return;
          }

          if (target.k === "index") {
            const place = this.placeAfter(holder.at!, 0);
            const table = this.value(target.obj, scope, holder, 1, line, { x: place.x - 260, y: place.y + 170 });
            const key = this.value(target.key, scope, holder, 1, line, { x: place.x - 260, y: place.y + 260 });
            const node = this.append("setField", holder.at, line);

            this.feed(table, node, { id: "table", label: "Table", type: "table" }, 0, 0);
            this.feed(key, node, { id: "key", label: "Key", type: "any" }, 0, 1);
            this.feed(value, node, { id: "value", label: "Value", type: "any" }, 0, 2);
            holder.at = { node: node.id, pin: "next" };
            return;
          }

          throw new LuauError(line, "Kumi can't give this a value");
        });

        return holder.at;
      }
      case "call": {
        const found = this.choose(templatesOf().statement, statement.e, scope);

        if (!found) {
          throw new LuauError(line, "Kumi has no node for this call");
        }

        this.fromTemplate(found, near(), true, holder, scope, 0, line);

        return holder.at;
      }
      case "return": {
        const place = this.placeAfter(holder.at!, 0);
        const value = statement.values[0] ? this.value(statement.values[0], scope, holder, 1, line, { x: place.x - 260, y: place.y + 170 }) : null;
        const node = this.append("return", holder.at, line);

        if (value) {
          this.feed(value, node, { id: "value", label: "Value", type: "any", optional: true }, 0, 0);
        }

        return null;
      }
      case "do":
        return this.block(statement.body, holder.at, { names: new Map(), parent: scope }, lane);
      case "if": {
        // Lines after an if go on after both of its sides, a Sequence runs the if first and then them
        let branchFrom = holder.at;
        let after: Cursor = null;

        if (rest > 0) {
          const sequence = this.append("sequence", holder.at, line, { count: 2 });

          branchFrom = { node: sequence.id, pin: "then0" };
          after = { node: sequence.id, pin: "then1" };
        }

        const before = { at: branchFrom };
        const place = this.placeAfter(branchFrom!, 0);
        const condition = this.value(statement.cond, scope, before, 1, line, { x: place.x - 260, y: place.y + 170 });
        const branch = this.append("branch", before.at, line);

        this.feed(condition, branch, { id: "condition", label: "Condition", type: "boolean" }, 0, 0);
        this.block(statement.yes, { node: branch.id, pin: "true" }, { names: new Map(), parent: scope, branch: true }, lane);

        if (statement.no) {
          this.lanes++;

          const lowered = { node: branch.id, pin: "false" };

          this.block(statement.no, lowered, { names: new Map(), parent: scope, branch: true }, lane + 1);
          this.shiftDown(branch.id, "false");
        }

        if (after) {
          this.lanes++;
          this.shiftDown(after.node, "then1", 2);
        }

        return after;
      }
      case "fornum": {
        const inputs = nodeDef.get("forRange")!.inputs({});
        const place = this.placeAfter(holder.at!, 0);
        const parts = [statement.first, statement.last, statement.step].map((part, index) => (part ? this.value(part, scope, holder, 1, line, { x: place.x - 260, y: place.y + 170 + index * 90 }) : null));
        const node = this.append("forRange", holder.at, line);

        parts.forEach((value, index) => value && this.feed(value, node, inputs[index + 1]!, 0, index));

        const inner: Scope = { names: new Map([[statement.name, { node: node.id, pin: "index", type: "number" }]]), parent: scope, branch: true };

        this.block(statement.body, { node: node.id, pin: "body" }, inner, lane);
        this.lanes++;
        this.shiftDown(node.id, "done");

        return { node: node.id, pin: "done" };
      }
      case "forin": {
        const source = statement.exprs[0]!;
        const table = source.k === "call" && source.args.length === 1 && source.fn.k === "name" && (source.fn.name === "pairs" || source.fn.name === "ipairs") ? source.args[0]! : source;

        if (statement.exprs.length > 1) {
          throw new LuauError(line, "Kumi draws for each over one table");
        }

        const place = this.placeAfter(holder.at!, 0);
        const items = this.value(table, scope, holder, 1, line, { x: place.x - 260, y: place.y + 170 });
        const node = this.append("forEach", holder.at, line);

        this.feed(items, node, { id: "table", label: "Table", type: "table" }, 0, 0);

        const inner: Scope = { names: new Map(), parent: scope, branch: true };
        const [key, value] = statement.names;

        if (key) {
          inner.names.set(key, { node: node.id, pin: "key", type: "any" });
        }

        if (value) {
          inner.names.set(value, { node: node.id, pin: "value", type: "any" });
        }

        this.block(statement.body, { node: node.id, pin: "body" }, inner, lane);
        this.lanes++;
        this.shiftDown(node.id, "done");

        return { node: node.id, pin: "done" };
      }
    }
  }

  // A side road starts under the main one, everything on it moves down together
  private shiftDown(from: string, pin: string, rows = 1) {
    const moved = new Set<string>();
    const walk = (id: string) => {
      for (const edge of this.build.edges.filter((item) => item.from === id && nodeDef.get(this.build.node(item.to).type)?.inputs({}).find((input) => input.id === item.in)?.type === "exec")) {
        if (!moved.has(edge.to)) {
          moved.add(edge.to);
          walk(edge.to);
        }
      }
    };

    for (const edge of this.build.edges.filter((item) => item.from === from && item.out === pin)) {
      moved.add(edge.to);
      walk(edge.to);
    }

    for (const id of moved) {
      this.build.node(id).y += gapY * 1.3 * rows;
    }
  }
}

function literalOf(expr: Expr): Value | undefined {
  switch (expr.k) {
    case "nil":
      return null;
    case "bool":
    case "num":
    case "str":
      return expr.v;
    default:
      return undefined;
  }
}
