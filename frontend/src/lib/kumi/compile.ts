import type { Graph, GraphEdge, GraphNode, KumiKind, PinType, Value } from "./graph.ts";
import { defaultValues, luauString, nodeDef, type NodeDef, type Pin } from "./nodes.ts";

// The graph turned into Luau that reads like code a person wrote, every line knows the node it came from
// Values of nodes that run are kept in locals at the top of their event, so any later node can read them

export type Problem = { node: string | null; message: string };

export type Compiled = {
  source: string;
  lines: (string | null)[]; // The node of every line, line 1 is lines[0]
  problems: Problem[];
};

type Scope = {
  event: GraphNode;
  def: NodeDef;
  ran: Set<string>; // Nodes this event runs
};

const header = "-- Made by Kumi from a graph, change the graph instead: this code is written again on every save";

export function pinsOf(node: GraphNode): { def: NodeDef; inputs: Pin[]; outputs: Pin[]; values: Record<string, Value> } | null {
  const def = nodeDef.get(node.type);

  if (!def) {
    return null;
  }

  const values = { ...defaultValues(def), ...(node.values ?? {}) };

  return { def, inputs: def.inputs(values), outputs: def.outputs(values), values };
}

// Can a wire go from an output of this type to an input of that one
export function fits(from: PinType, to: PinType): boolean {
  if (from === "exec" || to === "exec") {
    return from === to;
  }

  return from === to || from === "any" || to === "any";
}

function identifier(text: string, fallback: string): string {
  const cleaned = text.replace(/[^A-Za-z0-9_]/g, "_").replace(/^(\d)/, "_$1");

  return /^[A-Za-z_]\w*$/.test(cleaned) && !keywords.has(cleaned) ? cleaned : fallback;
}

const keywords = new Set(["and", "break", "continue", "do", "else", "elseif", "end", "false", "for", "function", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while", "ansekai", "ctx", "params", "event", "player", "message", "seconds"]);

function literal(value: Value | undefined, type: PinType): string | undefined {
  if (value === undefined || value === null || value === "") {
    return type === "string" && value === "" ? '""' : undefined;
  }

  if (type === "number") {
    const number = Number(value);

    return Number.isFinite(number) ? String(number) : undefined;
  }

  if (type === "boolean") {
    return value === true || value === "true" ? "true" : "false";
  }

  if (type === "string" || type === "any") {
    return typeof value === "number" || typeof value === "boolean" ? String(value) : luauString(String(value));
  }

  return undefined;
}

export function compile(graph: Graph, kind: KumiKind): Compiled {
  const lines: string[] = [];
  const owners: (string | null)[] = [];
  const problems: Problem[] = [];
  const nodes = new Map(graph.nodes.map((node) => [node.id, node]));
  const order = new Map(graph.nodes.map((node, index) => [node.id, index + 1]));
  const wireIn = new Map<string, GraphEdge>(); // node:pin of a data input or an exec output, each has one wire
  const execIn = new Map<string, number>();

  const problem = (node: string | null, message: string) => {
    if (!problems.some((item) => item.node === node && item.message === message)) {
      problems.push({ node, message });
    }
  };

  const emit = (depth: number, text: string, node: string | null) => {
    lines.push(`${"  ".repeat(depth)}${text}`);
    owners.push(node);
  };

  // Wires that don't fit their pins never reach the code
  for (const edge of graph.edges) {
    const from = nodes.get(edge.from);
    const to = nodes.get(edge.to);
    const out = from && pinsOf(from)?.outputs.find((item) => item.id === edge.out);
    const input = to && pinsOf(to)?.inputs.find((item) => item.id === edge.in);

    if (!out || !input || !fits(out.type, input.type)) {
      problem(edge.to, "A wire here doesn't fit its pins");
      continue;
    }

    if (out.type === "exec") {
      if (wireIn.has(`${edge.from}:${edge.out}`)) {
        problem(edge.from, "A white output can go to one node only, use Sequence for more");
        continue;
      }

      wireIn.set(`${edge.from}:${edge.out}`, edge);
      execIn.set(edge.to, (execIn.get(edge.to) ?? 0) + 1);
    } else {
      wireIn.set(`${edge.to}:${edge.in}`, edge);
    }
  }

  for (const node of graph.nodes) {
    const pins = pinsOf(node);

    if (!pins) {
      problem(node.id, `Kumi doesn't know the node ${node.type}`);
    } else if (!pins.def.kinds.includes(kind)) {
      problem(node.id, `${pins.def.title} isn't there in a ${kind}`);
    }
  }

  const localName = (node: string, pin: string) => `${identifier(pin, "value")}${order.get(node) ?? 0}`;

  // Variables live at the top, in a loop or a room they keep their value between ticks, and never take the name of a local
  const variableNames = new Map<string, string>();
  const taken = new Set<string>(graph.nodes.flatMap((node) => (pinsOf(node)?.outputs ?? []).map((output) => localName(node.id, output.id))));

  for (const variable of graph.variables) {
    let name = identifier(variable.name, `variable${variableNames.size + 1}`);

    while (taken.has(name)) {
      name = `${name}_`;
    }

    taken.add(name);
    variableNames.set(variable.id, name);
  }

  // The nodes an event runs, following its white wires
  const ranBy = (event: GraphNode) => {
    const ran = new Set<string>();
    const walk = (id: string) => {
      const node = nodes.get(id);
      const pins = node && pinsOf(node);

      if (!node || !pins || ran.has(id)) {
        return;
      }

      ran.add(id);

      for (const out of pins.outputs) {
        const edge = out.type === "exec" ? wireIn.get(`${id}:${out.id}`) : undefined;

        if (edge) {
          walk(edge.to);
        }
      }
    };

    walk(event.id);

    return ran;
  };

  // The Luau expression of a data input, undefined when nothing reaches it and it has no value
  const inputOf = (scope: Scope, node: GraphNode, input: Pin, values: Record<string, Value>, visiting: Set<string>): string | undefined => {
    const edge = wireIn.get(`${node.id}:${input.id}`);

    if (!edge) {
      return literal(values[input.id], input.type);
    }

    return outputOf(scope, edge.from, edge.out, visiting);
  };

  const outputOf = (scope: Scope, id: string, out: string, visiting: Set<string>): string => {
    const node = nodes.get(id);
    const pins = node && pinsOf(node);

    if (!node || !pins) {
      return "nil";
    }

    const { def, values } = pins;

    if (def.shape === "event") {
      if (node.id !== scope.event.id) {
        problem(node.id, "A value of an event can only be used in that event");
        return "nil";
      }

      return def.event?.outputs[out] ?? "nil";
    }

    if (node.type === "getVariable") {
      const name = variableNames.get(String(values.variable ?? ""));

      if (!name) {
        problem(node.id, "Choose a variable");
        return "nil";
      }

      return name;
    }

    if (def.shape === "pure") {
      if (visiting.has(node.id)) {
        problem(node.id, "These values go round in a circle");
        return "nil";
      }

      visiting.add(node.id);

      const args = Object.fromEntries(pins.inputs.map((input) => [input.id, inputOf(scope, node, input, values, visiting)]));

      for (const input of pins.inputs) {
        if (args[input.id] === undefined && !input.optional && input.type !== "any") {
          problem(node.id, `${input.label || input.id} needs a value`);
        }
      }

      visiting.delete(node.id);

      return def.expression?.({ in: args, values }) ?? "nil";
    }

    // A node that runs gave its value to a local of the event it ran in
    if (!scope.ran.has(node.id)) {
      problem(node.id, "This value is read in an event that never runs this node");
      return "nil";
    }

    return localName(node.id, out);
  };

  const argsOf = (scope: Scope, node: GraphNode, inputs: Pin[], values: Record<string, Value>) => {
    const args: Record<string, string | undefined> = {};

    for (const input of inputs) {
      if (input.type === "exec") {
        continue;
      }

      args[input.id] = inputOf(scope, node, input, values, new Set());

      if (args[input.id] === undefined && !input.optional && input.type !== "any") {
        problem(node.id, `${input.label || input.id} needs a value`);
      }
    }

    return args;
  };

  // Write what runs after an exec output, a node with several wires coming in is written on each path
  const chain = (scope: Scope, from: string, out: string, depth: number, path: string[]) => {
    const edge = wireIn.get(`${from}:${out}`);

    if (!edge) {
      return;
    }

    const node = nodes.get(edge.to);
    const pins = node && pinsOf(node);

    if (!node || !pins) {
      return;
    }

    if (path.includes(node.id)) {
      problem(node.id, "The white wires go round in a circle, use For each or For range to repeat");
      return;
    }

    if (depth > 60) {
      problem(node.id, "The graph is nested too deep");
      return;
    }

    const next = [...path, node.id];
    const { def, inputs, outputs, values } = pins;
    const args = argsOf(scope, node, inputs, values);

    switch (node.type) {
      case "branch":
        emit(depth, `if ${args.condition ?? "false"} then`, node.id);
        chain(scope, node.id, "true", depth + 1, next);

        if (wireIn.has(`${node.id}:false`)) {
          emit(depth, "else", node.id);
          chain(scope, node.id, "false", depth + 1, next);
        }

        emit(depth, "end", node.id);
        return;
      case "sequence":
        for (const output of outputs) {
          chain(scope, node.id, output.id, depth, next);
        }

        return;
      case "forEach": {
        const [key, value] = [localName(node.id, "key"), localName(node.id, "value")];

        emit(depth, `for key, value in pairs(${args.table ?? "{}"}) do`, node.id);
        emit(depth + 1, `${key}, ${value} = key, value`, node.id);
        chain(scope, node.id, "body", depth + 1, next);
        emit(depth, "end", node.id);
        chain(scope, node.id, "done", depth, next);
        return;
      }
      case "forRange": {
        const step = args.step ? `, ${args.step}` : "";

        emit(depth, `for index = ${args.first ?? "1"}, ${args.last ?? "1"}${step} do`, node.id);
        emit(depth + 1, `${localName(node.id, "index")} = index`, node.id);
        chain(scope, node.id, "body", depth + 1, next);
        emit(depth, "end", node.id);
        chain(scope, node.id, "done", depth, next);
        return;
      }
      case "return":
        // Luau wants a return at the end of its block, do ... end makes one anywhere
        emit(depth, args.value ? `do return ${args.value} end` : "do return end", node.id);
        return;
      case "setVariable": {
        const name = variableNames.get(String(values.variable ?? ""));

        if (!name) {
          problem(node.id, "Choose a variable");
        } else {
          emit(depth, `${name} = ${args.value ?? "nil"}`, node.id);
          emit(depth, `${localName(node.id, "value")} = ${name}`, node.id);
        }

        chain(scope, node.id, "next", depth, next);
        return;
      }
    }

    if (def.shape !== "statement" || !def.call) {
      problem(node.id, `${def.title} can't be on a white wire`);
      return;
    }

    const result = outputs.find((output) => output.type !== "exec");
    const call = def.call({ in: args, values });

    // A line that starts with a parenthesis could be read as a call of the line before it, a block of its own can't
    const line = result ? `${localName(node.id, result.id)} = ${call}` : call;

    emit(depth, line.startsWith("(") ? `do ${line} end` : line, node.id);
    chain(scope, node.id, "next", depth, next);
  };

  emit(0, header, null);

  for (const variable of graph.variables) {
    emit(0, `local ${variableNames.get(variable.id)} = ${literal(variable.initial, variable.type) ?? "nil"}`, null);
  }

  const ranCache = new Map<string, Set<string>>();
  const ranOf = (event: GraphNode) => ranCache.get(event.id) ?? ranCache.set(event.id, ranBy(event)).get(event.id)!;
  const events = graph.nodes.filter((node) => nodeDef.get(node.type)?.shape === "event" && nodeDef.get(node.type)?.kinds.includes(kind));
  const keys = new Map<string, string>();

  events.sort((a, b) => a.y - b.y || a.x - b.x);

  for (const event of events) {
    const pins = pinsOf(event);

    if (!pins?.def.event) {
      continue;
    }

    const { def, values } = pins;
    const code = def.event!;
    const key = code.key(values);

    if (keys.has(key)) {
      problem(event.id, `${def.title} is there twice`);
      continue;
    }

    keys.set(key, event.id);

    if ((event.type === "rpc" || event.type === "job") && !/^[A-Za-z_][\w.-]*$/.test(String(values.name ?? ""))) {
      problem(event.id, "Use letters, digits, _ - and . in the name");
    }

    const scope: Scope = { event, def, ran: ranOf(event) };
    const locals: string[] = [];

    for (const id of scope.ran) {
      const node = nodes.get(id);
      const ran = node && pinsOf(node);

      if (!node || !ran || ran.def.shape === "event") {
        continue;
      }

      for (const output of ran.outputs) {
        if (output.type !== "exec") {
          locals.push(localName(id, output.id));
        }
      }
    }

    emit(0, "", null);
    emit(0, code.head(values), event.id);

    // Luau takes 200 locals in a function, a graph that big is split over several lines anyway
    for (let index = 0; index < locals.length; index += 20) {
      emit(1, `local ${locals.slice(index, index + 20).join(", ")}`, event.id);
    }

    chain(scope, event.id, "next", 1, [event.id]);
    emit(0, code.tail(values), event.id);
  }

  // A node that waits on a white wire but nothing reaches it never runs
  for (const node of graph.nodes) {
    const def = nodeDef.get(node.type);
    const reached = events.some((event) => ranOf(event).has(node.id));

    if (def && def.shape !== "event" && def.shape !== "pure" && !reached) {
      problem(node.id, execIn.has(node.id) ? "No event reaches this node" : "Connect a white wire into this node so it runs");
    }
  }

  if (kind === "loop" && !keys.has("tick")) {
    problem(null, "A loop needs On tick");
  }

  if (events.length === 0) {
    problem(null, kind === "plugin" ? "Add an event like On call to start" : "Add an event like On tick to start");
  }

  return { source: `${lines.join("\n")}\n`, lines: owners, problems };
}

// The node of an error of Luau, the error names a line of the code Kumi wrote
export function nodeOfError(compiled: Compiled, error: string): string | null {
  const match = /:(\d+):/.exec(error);

  return match ? (compiled.lines[Number(match[1]) - 1] ?? null) : null;
}
