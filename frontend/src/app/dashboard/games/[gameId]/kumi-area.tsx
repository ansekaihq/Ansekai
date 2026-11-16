"use client";

import "@xyflow/react/dist/style.css";

import {
  applyEdgeChanges,
  applyNodeChanges,
  Background,
  BackgroundVariant,
  Controls,
  Handle,
  Position,
  ReactFlow,
  ReactFlowProvider,
  useReactFlow,
  type Connection,
  type Edge,
  type EdgeChange,
  type Node,
  type NodeChange,
  type NodeProps,
} from "@xyflow/react";
import { createContext, memo, useCallback, useContext, useEffect, useMemo, useRef, useState, type CSSProperties, type DragEvent, type KeyboardEvent } from "react";

import { Check } from "@/components/ui/check";
import { Select } from "@/components/ui/select";
import { compile, fits, nodeOfError, pinsOf, type Compiled } from "@/lib/kumi/compile";
import type { Graph, KumiKind, PinType, Value, Variable } from "@/lib/kumi/graph";
import { defaultValues, hooks, nodeDef, nodeDefs, type Category, type Field, type NodeDef, type Pin } from "@/lib/kumi/nodes";

import styles from "./kumi.module.css";

type KumiAreaProps = {
  start: Graph; // Only the first graph, the editor owns it after that
  kind: KumiKind;
  error?: string | null; // An error of Luau from the server, its line points at a node
  onChange: (graph: Graph, compiled: Compiled) => void;
  onSave: () => void;
};

type NodeData = { type: string; values: Record<string, Value> };
type KumiNode = Node<NodeData, "kumi">;

// What every node needs from the editor, given through context so moving a node doesn't rebuild the others
type Shared = {
  variables: Variable[];
  connected: Set<string>; // node:pin of inputs a wire reaches
  linked: Set<string>; // node:pin of every pin with a wire, it shows filled
  problems: Map<string, string[]>;
  broken: string | null; // The node of the last error of the server
  setValue: (node: string, key: string, value: Value) => void;
};

const SharedContext = createContext<Shared | null>(null);

// Soft colors on the light card of the site, a category shows as a dot and a pale head
export const categoryColors: Record<Category, string> = {
  Events: "#ff6b81",
  Flow: "#5b4bff",
  Variables: "#f2994a",
  Values: "#3fb67a",
  Math: "#3b8fd8",
  Logic: "#d9a400",
  Text: "#d65b97",
  Tables: "#8a63e8",
  "Player Data": "#1fb5a8",
  Realtime: "#1fb5a8",
  Files: "#1fb5a8",
  Cache: "#1fb5a8",
  Rooms: "#1fb5a8",
  "This room": "#3b7cff",
  Server: "#8f8a99",
};

const pinColors: Record<PinType, string> = {
  exec: "#3a3644",
  any: "#a8a3b3",
  number: "#3b8fd8",
  string: "#d65b97",
  boolean: "#ff6b81",
  table: "#8a63e8",
  vector: "#d9a400",
};

const categories = [...new Set(nodeDefs.map((def) => def.category))];
const variableTypes = ["number", "string", "boolean", "table", "vector", "any"] as const;
const starters: Record<KumiKind, string> = { plugin: "rpc", loop: "tick", room: "room.join" };

let counter = 0;

const newId = (prefix: string) => `${prefix}${Date.now().toString(36)}${(counter++).toString(36)}`;

function toFlow(graph: Graph): { nodes: KumiNode[]; edges: Edge[] } {
  const nodes: KumiNode[] = graph.nodes.map((node) => ({ id: node.id, type: "kumi", position: { x: node.x, y: node.y }, data: { type: node.type, values: node.values ?? {} } }));
  const edges = graph.edges.map((edge) => styled({ id: edge.id, source: edge.from, sourceHandle: edge.out, target: edge.to, targetHandle: edge.in }, nodes));

  return { nodes, edges };
}

function fromFlow(nodes: KumiNode[], edges: Edge[], variables: Variable[]): Graph {
  return {
    version: 1,
    nodes: nodes.map((node) => ({ id: node.id, type: node.data.type, x: Math.round(node.position.x), y: Math.round(node.position.y), values: node.data.values })),
    edges: edges.map((edge) => ({ id: edge.id, from: edge.source, out: edge.sourceHandle ?? "", to: edge.target, in: edge.targetHandle ?? "" })),
    variables,
  };
}

function outputType(nodes: KumiNode[], id: string, pin: string | null | undefined): PinType | null {
  const node = nodes.find((item) => item.id === id);
  const pins = node && pinsOf({ id, type: node.data.type, x: 0, y: 0, values: node.data.values });

  return pins?.outputs.find((output) => output.id === pin)?.type ?? null;
}

function inputType(nodes: KumiNode[], id: string, pin: string | null | undefined): PinType | null {
  const node = nodes.find((item) => item.id === id);
  const pins = node && pinsOf({ id, type: node.data.type, x: 0, y: 0, values: node.data.values });

  return pins?.inputs.find((input) => input.id === pin)?.type ?? null;
}

// White wires are thick and move, value wires take the color of what they carry
function styled(edge: Edge, nodes: KumiNode[]): Edge {
  const type = outputType(nodes, edge.source, edge.sourceHandle) ?? "any";

  return { ...edge, type: "default", style: { stroke: pinColors[type], strokeWidth: type === "exec" ? 2.6 : 2, strokeLinecap: "round", opacity: type === "exec" ? 0.7 : 0.85 } };
}

// A pin is a ring that fills once a wire reaches it, white pins are a short capsule instead of a ring
function pinLook(type: PinType, linked: boolean): { className: string; style: CSSProperties } {
  return {
    className: `${type === "exec" ? styles.execHandle : styles.dataHandle} ${linked ? styles.linked : ""}`,
    style: { "--pin": pinColors[type] } as CSSProperties,
  };
}

function FieldInput({ node, field, value }: { node: string; field: Field; value: Value }) {
  const shared = useContext(SharedContext)!;
  const set = (next: Value) => shared.setValue(node, field.id, next);

  if (field.type === "boolean") {
    return <Check label={field.label} checked={value === true} onChange={set} />;
  }

  if (field.type === "select") {
    const options =
      field.id === "variable"
        ? shared.variables.map((variable) => ({ value: variable.id, label: variable.name, color: pinColors[variable.type] }))
        : (field.id === "hook" ? hooks : (field.options ?? [])).map((item) => ({ value: item, label: item }));

    return (
      <div className={styles.field}>
        <span>{field.label}</span>
        <Select label={field.label} value={String(value ?? "")} options={options} placeholder={field.id === "variable" ? "Choose a variable" : "Choose…"} small onChange={set} />
      </div>
    );
  }

  return (
    <label className={`${styles.field} nodrag`}>
      <span>{field.label}</span>
      <input
        type={field.type === "number" ? "number" : "text"}
        spellCheck={false}
        value={value === null || value === undefined ? "" : String(value)}
        onChange={(event) => set(field.type === "number" ? (event.target.value === "" ? null : Number(event.target.value)) : event.target.value)}
      />
    </label>
  );
}

// An input no wire reaches can hold a value of its own
function InlineValue({ node, pin, value }: { node: string; pin: Pin; value: Value }) {
  const shared = useContext(SharedContext)!;

  if (pin.type === "boolean") {
    return <Check label={pin.label} hideLabel checked={value === true} onChange={(checked) => shared.setValue(node, pin.id, checked)} />;
  }

  if (pin.type !== "number" && pin.type !== "string" && pin.type !== "any") {
    return null;
  }

  return (
    <input
      className={`${styles.inline} nodrag`}
      aria-label={pin.label}
      type={pin.type === "number" ? "number" : "text"}
      spellCheck={false}
      placeholder={pin.optional ? "—" : ""}
      value={value === null || value === undefined ? "" : String(value)}
      onChange={(event) => shared.setValue(node, pin.id, pin.type === "number" ? (event.target.value === "" ? null : Number(event.target.value)) : event.target.value)}
    />
  );
}

const KumiNodeView = memo(function KumiNodeView({ id, data, selected }: NodeProps<KumiNode>) {
  const shared = useContext(SharedContext)!;
  const pins = pinsOf({ id, type: data.type, x: 0, y: 0, values: data.values });

  if (!pins) {
    return <div className={styles.node}>Unknown node {data.type}</div>;
  }

  const { def, inputs, outputs, values } = pins;
  const problems = shared.problems.get(id) ?? [];
  const look = `${styles.node} ${selected ? styles.selected : ""} ${problems.length || shared.broken === id ? styles.wrong : ""}`;

  // An operator is small: A above, B below, its symbol between them and the result on the right, its name shows under the pointer
  if (def.symbol) {
    const result = outputs[0]!;

    return (
      <div className={`${look} ${styles.compact}`} title={`${def.title}: ${def.info}`}>
        <div className={styles.compactBody}>
          <div className={styles.compactInputs}>
            {inputs.map((pin) => (
              <div key={pin.id} className={styles.pin}>
                <Handle type="target" position={Position.Left} id={pin.id} {...pinLook(pin.type, shared.linked.has(`${id}:${pin.id}`))} />
                <span>{pin.label}</span>
                {!shared.connected.has(`${id}:${pin.id}`) && <InlineValue node={id} pin={pin} value={values[pin.id] ?? null} />}
              </div>
            ))}
          </div>

          <b className={`${styles.symbol} ${def.symbol.length > 1 ? styles.word : ""}`} style={{ color: categoryColors[def.category] }}>
            {def.symbol}
          </b>

          <div className={styles.compactOutput}>
            <Handle type="source" position={Position.Right} id={result.id} {...pinLook(result.type, shared.linked.has(`${id}:${result.id}`))} />
          </div>
        </div>

        {problems.length > 0 && <footer>{problems[0]}</footer>}
      </div>
    );
  }
  const fields = (def.fields ?? []).filter((field) => !(def.type === "getVariable" || def.type === "setVariable") || field.id === "variable");

  return (
    <div className={`${look} ${def.shape === "pure" ? styles.pure : ""}`} title={def.info}>
      <header style={def.shape === "event" ? { background: `${categoryColors[def.category]}1a` } : undefined}>
        <i className={styles.dot} style={{ background: categoryColors[def.category] }} aria-hidden="true" />
        <b>{def.type === "getVariable" || def.type === "setVariable" ? `${def.title} ${shared.variables.find((variable) => variable.id === values.variable)?.name ?? ""}` : def.title}</b>
        {def.shape === "event" && <small>event</small>}
      </header>

      {fields.length > 0 && (
        <div className={styles.fields}>
          {fields.map((field) => (
            <FieldInput key={field.id} node={id} field={field} value={values[field.id] ?? null} />
          ))}
        </div>
      )}

      <div className={styles.pins}>
        <div>
          {inputs.map((pin) => (
            <div key={pin.id} className={styles.pin}>
              <Handle type="target" position={Position.Left} id={pin.id} {...pinLook(pin.type, shared.linked.has(`${id}:${pin.id}`))} />
              <span>{pin.label}</span>
              {pin.type !== "exec" && !shared.connected.has(`${id}:${pin.id}`) && <InlineValue node={id} pin={pin} value={values[pin.id] ?? null} />}
            </div>
          ))}
        </div>

        <div className={styles.outputs}>
          {outputs.map((pin) => (
            <div key={pin.id} className={styles.pin}>
              <span>{pin.label}</span>
              <Handle type="source" position={Position.Right} id={pin.id} {...pinLook(pin.type, shared.linked.has(`${id}:${pin.id}`))} />
            </div>
          ))}
        </div>
      </div>

      {problems.length > 0 && <footer>{problems[0]}</footer>}
    </div>
  );
});

const nodeTypes = { kumi: KumiNodeView };

function Palette({ kind, onAdd }: { kind: KumiKind; onAdd: (def: NodeDef) => void }) {
  const [search, setSearch] = useState("");
  const query = search.trim().toLowerCase();
  const offered = nodeDefs.filter((def) => def.kinds.includes(kind) && (!query || `${def.title} ${def.category} ${def.info}`.toLowerCase().includes(query)));

  return (
    <aside className={styles.palette} aria-label="Nodes" data-lenis-prevent>
      <input className={styles.search} type="search" placeholder="Find a node" value={search} onChange={(event) => setSearch(event.target.value)} />

      {categories.map((category) => {
        const defs = offered.filter((def) => def.category === category);

        return (
          defs.length > 0 && (
            <section key={category}>
              <h3>
                <i className={styles.dot} style={{ background: categoryColors[category] }} aria-hidden="true" />
                {category}
              </h3>

              {defs.map((def) => (
                <button
                  key={def.type}
                  type="button"
                  draggable
                  title={def.info}
                  onDragStart={(event) => event.dataTransfer.setData("application/kumi", def.type)}
                  onClick={() => onAdd(def)}
                >
                  {def.title}
                </button>
              ))}
            </section>
          )
        );
      })}
    </aside>
  );
}

function Variables({ variables, onChange }: { variables: Variable[]; onChange: (variables: Variable[]) => void }) {
  const update = (id: string, change: Partial<Variable>) => onChange(variables.map((variable) => (variable.id === id ? { ...variable, ...change } : variable)));

  return (
    <section className={styles.panelPart}>
      <h3>Variables</h3>

      {variables.map((variable) => (
        <div key={variable.id} className={styles.variable}>
          <input aria-label="Name" spellCheck={false} value={variable.name} onChange={(event) => update(variable.id, { name: event.target.value })} />
          <Select
            label="Type"
            value={variable.type}
            options={variableTypes.map((type) => ({ value: type, label: type, color: pinColors[type] }))}
            small
            onChange={(type) => update(variable.id, { type: type as Variable["type"], initial: type === "boolean" ? false : null })}
          />
          {variable.type === "boolean" ? (
            <Check label="Starts as true" hideLabel checked={variable.initial === true} onChange={(checked) => update(variable.id, { initial: checked })} />
          ) : (
            <input
              aria-label="Starts as"
              placeholder="nil"
              spellCheck={false}
              disabled={variable.type === "table" || variable.type === "vector"}
              value={variable.initial === null ? "" : String(variable.initial)}
              onChange={(event) => update(variable.id, { initial: variable.type === "number" ? (event.target.value === "" ? null : Number(event.target.value)) : event.target.value })}
            />
          )}
          <button type="button" aria-label="Remove" onClick={() => onChange(variables.filter((item) => item.id !== variable.id))}>
            ×
          </button>
        </div>
      ))}

      <button className={styles.add} type="button" onClick={() => onChange([...variables, { id: newId("v"), name: `value${variables.length + 1}`, type: "number", initial: 0 }])}>
        Add a variable
      </button>
    </section>
  );
}

function Canvas({ start, kind, error, onChange, onSave }: KumiAreaProps) {
  const flow = useReactFlow();
  const host = useRef<HTMLDivElement>(null);
  const first = useMemo(() => toFlow(start), [start]);
  const [nodes, setNodes] = useState<KumiNode[]>(first.nodes);
  const [edges, setEdges] = useState<Edge[]>(first.edges);
  const [variables, setVariables] = useState<Variable[]>(start.variables);
  const [showCode, setShowCode] = useState(false);
  const handlers = useRef({ onChange, onSave });
  const last = useRef(JSON.stringify(start));

  useEffect(() => {
    handlers.current = { onChange, onSave };
  }, [onChange, onSave]);

  const graph = useMemo(() => fromFlow(nodes, edges, variables), [nodes, edges, variables]);
  const compiled = useMemo(() => compile(graph, kind), [graph, kind]);
  const broken = error ? nodeOfError(compiled, error) : null;

  // Only a real change reaches the owner, opening the editor isn't one
  useEffect(() => {
    const text = JSON.stringify(graph);

    if (text !== last.current) {
      last.current = text;
      handlers.current.onChange(graph, compiled);
    }
  }, [graph, compiled]);

  const setValue = useCallback((id: string, key: string, value: Value) => {
    setNodes((current) => current.map((node) => (node.id === id ? { ...node, data: { ...node.data, values: { ...node.data.values, [key]: value } } } : node)));
  }, []);

  const shared = useMemo<Shared>(() => {
    const problems = new Map<string, string[]>();

    for (const problem of compiled.problems) {
      if (problem.node) {
        problems.set(problem.node, [...(problems.get(problem.node) ?? []), problem.message]);
      }
    }

    const connected = new Set(edges.map((edge) => `${edge.target}:${edge.targetHandle}`));
    const linked = new Set([...connected, ...edges.map((edge) => `${edge.source}:${edge.sourceHandle}`)]);

    return { variables, connected, linked, problems, broken, setValue };
  }, [variables, edges, compiled, broken, setValue]);

  const add = useCallback(
    (def: NodeDef, at?: { x: number; y: number }) => {
      const box = host.current?.getBoundingClientRect();
      const position = at ?? flow.screenToFlowPosition({ x: (box?.left ?? 0) + (box?.width ?? 0) / 2, y: (box?.top ?? 0) + (box?.height ?? 0) / 2 });
      const values = defaultValues(def);

      if ((def.type === "getVariable" || def.type === "setVariable") && variables[0]) {
        values.variable = variables[0].id;
      }

      setNodes((current) => [...current.map((node) => ({ ...node, selected: false })), { id: newId("n"), type: "kumi", position, data: { type: def.type, values }, selected: true }]);
    },
    [flow, variables],
  );

  const connect = useCallback(
    (connection: Connection) => {
      const type = outputType(nodes, connection.source, connection.sourceHandle);

      setEdges((current) => {
        // An input takes one value and a white output goes to one node, a new wire replaces the old one
        const kept = current.filter((edge) =>
          type === "exec" ? !(edge.source === connection.source && edge.sourceHandle === connection.sourceHandle) : !(edge.target === connection.target && edge.targetHandle === connection.targetHandle),
        );

        return [...kept, styled({ id: newId("e"), source: connection.source, sourceHandle: connection.sourceHandle, target: connection.target, targetHandle: connection.targetHandle }, nodes)];
      });
    },
    [nodes],
  );

  const valid = useCallback(
    (connection: Connection | Edge) => {
      const from = outputType(nodes, connection.source, connection.sourceHandle);
      const to = inputType(nodes, connection.target, connection.targetHandle);

      return connection.source !== connection.target && from !== null && to !== null && fits(from, to);
    },
    [nodes],
  );

  function drop(event: DragEvent) {
    const def = nodeDef.get(event.dataTransfer.getData("application/kumi"));

    if (def) {
      event.preventDefault();
      add(def, flow.screenToFlowPosition({ x: event.clientX, y: event.clientY }));
    }
  }

  function keys(event: KeyboardEvent) {
    if ((event.metaKey || event.ctrlKey) && event.key === "s") {
      event.preventDefault();
      handlers.current.onSave();
    }
  }

  function focus(node: string | null) {
    const target = nodes.find((item) => item.id === node);

    if (target) {
      void flow.setCenter(target.position.x + 120, target.position.y + 60, { zoom: 1.1, duration: 400 });
      setNodes((current) => current.map((item) => ({ ...item, selected: item.id === node })));
    }
  }

  const problems = error && !compiled.problems.some((problem) => problem.message === error) ? [...compiled.problems, { node: broken, message: error }] : compiled.problems;

  return (
    <SharedContext.Provider value={shared}>
      <div className={styles.kumi} onKeyDown={keys} data-lenis-prevent>
        <Palette kind={kind} onAdd={(def) => add(def)} />

        <div ref={host} className={styles.canvas} onDrop={drop} onDragOver={(event) => event.preventDefault()}>
          <ReactFlow
            nodes={nodes}
            edges={edges}
            nodeTypes={nodeTypes}
            colorMode="light"
            onNodesChange={(changes: NodeChange<KumiNode>[]) => setNodes((current) => applyNodeChanges(changes, current))}
            onEdgesChange={(changes: EdgeChange[]) => setEdges((current) => applyEdgeChanges(changes, current))}
            onConnect={connect}
            connectionLineStyle={{ stroke: "#5b4bff", strokeWidth: 2, strokeLinecap: "round", strokeDasharray: "6 6" }}
            isValidConnection={valid}
            deleteKeyCode={["Backspace", "Delete"]}
            fitView
            fitViewOptions={{ maxZoom: 1 }}
            minZoom={0.2}
            proOptions={{ hideAttribution: true }}
          >
            <Background variant={BackgroundVariant.Dots} gap={24} size={1.6} color="#d9d3c7" />
            <Controls showInteractive={false} />
          </ReactFlow>

          {nodes.length === 0 && (
            <div className={styles.empty}>
              <p>Pick a node on the left, or start with an event.</p>
              <button type="button" onClick={() => add(nodeDef.get(starters[kind])!)}>
                Add {nodeDef.get(starters[kind])!.title}
              </button>
            </div>
          )}
        </div>

        <aside className={styles.panel} aria-label="Graph" data-lenis-prevent>
          <Variables variables={variables} onChange={setVariables} />

          <section className={styles.panelPart}>
            <h3>
              Problems <small>{problems.length || ""}</small>
            </h3>

            {problems.length === 0 ? (
              <p className={styles.fine}>Nothing to fix.</p>
            ) : (
              <ul className={styles.problems}>
                {problems.map((problem, index) => (
                  <li key={index}>
                    <button type="button" disabled={!problem.node} onClick={() => focus(problem.node)}>
                      {problem.message}
                    </button>
                  </li>
                ))}
              </ul>
            )}
          </section>

          <section className={styles.panelPart}>
            <h3>
              Luau
              <button className={styles.toggle} type="button" onClick={() => setShowCode(!showCode)}>
                {showCode ? "Hide" : "Show"}
              </button>
            </h3>

            {showCode && <pre className={styles.code}>{compiled.source}</pre>}
          </section>
        </aside>
      </div>
    </SharedContext.Provider>
  );
}

export function KumiArea(props: KumiAreaProps) {
  return (
    <ReactFlowProvider>
      <Canvas {...props} />
    </ReactFlowProvider>
  );
}
