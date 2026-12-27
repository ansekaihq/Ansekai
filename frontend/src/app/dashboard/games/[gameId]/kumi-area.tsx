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
  type FinalConnectionState,
  type Node,
  type NodeChange,
  type NodeProps,
} from "@xyflow/react";
import { useParams } from "next/navigation";
import { createContext, memo, useCallback, useContext, useEffect, useMemo, useRef, useState, type CSSProperties, type DragEvent, type KeyboardEvent } from "react";

import { Check } from "@/components/ui/check";
import { Select } from "@/components/ui/select";
import { compile, fits, nodeOfError, pinsOf, type Compiled } from "@/lib/kumi/compile";
import type { Graph, KumiKind, PinType, Value, Variable } from "@/lib/kumi/graph";
import { tidy } from "@/lib/kumi/layout";
import { defaultValues, hooks, nodeDef, nodeDefs, type Category, type Field, type NodeDef, type Pin } from "@/lib/kumi/nodes";

import styles from "./kumi.module.css";
import { languageName, type Listed } from "./mail/templates";
import type { Account } from "./settings/mail-accounts";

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
  mail: Mail | null; // What the Mail page has, for the nodes that send
};

type Mail = { addresses: string[]; templates: { name: string; params: string; languages: string[] }[] };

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
  Physics: "#ef7d3c",
  "Physics 2D": "#ef7d3c",
  "Player Data": "#1fb5a8",
  Realtime: "#1fb5a8",
  Files: "#1fb5a8",
  Cache: "#1fb5a8",
  Rooms: "#1fb5a8",
  Mail: "#1fb5a8",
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
  world: "#ef7d3c",
  body: "#f2a65a",
  world2d: "#c45f9e",
  body2d: "#e08cc0",
};

const categories = [...new Set(nodeDefs.map((def) => def.category))];
const variableTypes = ["number", "string", "boolean", "table", "vector", "world", "body", "world2d", "body2d", "any"] as const;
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
function styled(edge: Edge, nodes: KumiNode[], known?: PinType): Edge {
  const type = known ?? outputType(nodes, edge.source, edge.sourceHandle) ?? "any";

  return { ...edge, type: "default", style: { stroke: pinColors[type], strokeWidth: type === "exec" ? 2.6 : 2, strokeLinecap: "round", opacity: type === "exec" ? 0.7 : 0.85 } };
}

// A pin is a ring that fills once a wire reaches it, white pins are a short capsule instead of a ring
function pinLook(type: PinType, linked: boolean): { className: string; style: CSSProperties } {
  return {
    className: `${type === "exec" ? styles.execHandle : styles.dataHandle} ${linked ? styles.linked : ""}`,
    style: { "--pin": pinColors[type] } as CSSProperties,
  };
}

// The languages of the picked template, for a mail that has none on a wire
function LanguageInput({ node, template, value }: { node: string; template: string; value: Value }) {
  const shared = useContext(SharedContext)!;
  const chosen = String(value ?? "");
  const known = shared.mail?.templates.find((one) => one.name === template)?.languages ?? [];
  const options = [{ value: "", label: "The first one" }, ...[...known, ...(chosen && !known.includes(chosen) ? [chosen] : [])].map((language) => ({ value: language, label: languageName(language) }))];

  return <Select label="Language" value={chosen} options={options} small onChange={(language) => shared.setValue(node, "language", language || null)} />;
}

function FieldInput({ node, field, value }: { node: string; field: Field; value: Value }) {
  const shared = useContext(SharedContext)!;
  const set = (next: Value) => shared.setValue(node, field.id, next);

  if (field.type === "boolean") {
    return <Check label={field.label} checked={value === true} onChange={set} />;
  }

  if (field.id === "template" || field.id === "from") {
    const known = field.id === "from" ? ["", ...(shared.mail?.addresses ?? [])] : (shared.mail?.templates.map((template) => template.name) ?? []);
    const chosen = String(value ?? "");
    // What the code names may be gone by now: it stays readable, and the node says so
    const options = [...known, ...(chosen && !known.includes(chosen) ? [chosen] : [])].map((item) => ({ value: item, label: item || "The one for codes" }));

    return (
      <div className={styles.field}>
        <span>{field.label}</span>
        <Select
          label={field.label}
          value={chosen}
          options={options}
          placeholder={shared.mail && shared.mail.templates.length === 0 ? "Design one on the Mail page" : "Choose…"}
          small
          onChange={(next) => {
            set(next);

            if (field.id === "template") {
              shared.setValue(node, "params", shared.mail?.templates.find((template) => template.name === next)?.params ?? "");
            }
          }}
        />
      </div>
    );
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

          <b className={styles.symbol} style={{ "--tint": categoryColors[def.category] } as CSSProperties}>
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
  const fields = (def.fields ?? []).filter((field) => !(def.type === "getVariable" || def.type === "setVariable") || field.id === "variable").filter((field) => !field.hidden);
  const template = def.type === "mail.send" ? shared.mail?.templates.find((item) => item.name === values.template) : undefined;
  const mailProblem =
    def.type !== "mail.send" || !shared.mail || !values.template
      ? null
      : !template
        ? "The Mail page has no template with this name"
        : values.from && !shared.mail.addresses.includes(String(values.from))
          ? "This address isn't connected any more"
          : null;

  return (
    <div className={`${look} ${def.shape === "pure" ? styles.pure : ""}`} title={def.info}>
      <header>
        <i className={styles.dot} style={{ background: categoryColors[def.category] }} aria-hidden="true" />
        <b>{def.type === "getVariable" || def.type === "setVariable" ? `${def.title} ${shared.variables.find((variable) => variable.id === values.variable)?.name ?? ""}` : def.title}</b>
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
              {pin.type !== "exec" &&
                !shared.connected.has(`${id}:${pin.id}`) &&
                (def.type === "mail.send" && pin.id === "language" ? (
                  <LanguageInput node={id} template={String(values.template ?? "")} value={values.language ?? null} />
                ) : (
                  <InlineValue node={id} pin={pin} value={values[pin.id] ?? null} />
                ))}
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

      {template && template.params !== values.params && (
        <button className={`${styles.refresh} nodrag`} type="button" onClick={() => shared.setValue(id, "params", template.params)}>
          The template has other parameters now, take them
        </button>
      )}

      {(problems.length > 0 || mailProblem) && <footer>{problems[0] ?? mailProblem}</footer>}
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

// Where a wire was let go on the empty canvas, with the pin it came from
type Dropped = { left: number; top: number; at: { x: number; y: number }; node: string; pin: string; side: "source" | "target"; type: PinType };

// The pin of a node that a wire from this side and type can reach, one of the same type first
function matchingPin(def: NodeDef, side: Dropped["side"], type: PinType): Pin | null {
  const values = defaultValues(def);
  const pins = side === "source" ? def.inputs(values) : def.outputs(values);
  const fitting = pins.filter((pin) => (side === "source" ? fits(type, pin.type) : fits(pin.type, type)));

  return fitting.find((pin) => pin.type === type) ?? fitting[0] ?? null;
}

// The nodes that fit a wire let go on the empty canvas, picked like in the palette and wired at once
function DropMenu({ dropped, kind, onChoose, onClose }: { dropped: Dropped; kind: KumiKind; onChoose: (def: NodeDef, pin: Pin) => void; onClose: () => void }) {
  const [search, setSearch] = useState("");
  const [active, setActive] = useState(0);
  const list = useRef<HTMLDivElement>(null);
  const query = search.trim().toLowerCase();
  const offered = useMemo(
    () =>
      nodeDefs
        .filter((def) => def.kinds.includes(kind) && def.shape !== "event" && (!query || `${def.title} ${def.category} ${def.info}`.toLowerCase().includes(query)))
        .map((def) => ({ def, pin: matchingPin(def, dropped.side, dropped.type) }))
        .filter((item): item is { def: NodeDef; pin: Pin } => item.pin !== null),
    [kind, query, dropped],
  );

  useEffect(() => {
    list.current?.querySelector(`[data-index="${active}"]`)?.scrollIntoView({ block: "nearest" });
  }, [active]);

  useEffect(() => {
    const outside = (event: PointerEvent) => {
      if (!list.current?.parentElement?.contains(event.target as globalThis.Node)) {
        onClose();
      }
    };

    document.addEventListener("pointerdown", outside, true);

    return () => document.removeEventListener("pointerdown", outside, true);
  }, [onClose]);

  function keys(event: KeyboardEvent) {
    if (event.key === "ArrowDown" || event.key === "ArrowUp") {
      event.preventDefault();
      setActive((current) => Math.min(Math.max(current + (event.key === "ArrowDown" ? 1 : -1), 0), offered.length - 1));
    } else if (event.key === "Enter" && offered[active]) {
      event.preventDefault();
      onChoose(offered[active].def, offered[active].pin);
    } else if (event.key === "Escape") {
      event.preventDefault();
      onClose();
    }
  }

  let index = -1;

  return (
    <div className={`${styles.dropMenu} nodrag nowheel`} style={{ left: dropped.left, top: dropped.top }} onKeyDown={keys} data-lenis-prevent>
      <input
        className={styles.search}
        type="search"
        autoFocus
        placeholder={`Nodes for this ${dropped.type === "exec" ? "white wire" : dropped.type === "any" ? "value" : dropped.type}`}
        value={search}
        onChange={(event) => {
          setSearch(event.target.value);
          setActive(0);
        }}
      />

      <div ref={list} className={styles.dropList}>
        {offered.length === 0 && <p className={styles.none}>No node fits here</p>}

        {categories.map((category) => {
          const items = offered.filter((item) => item.def.category === category);

          return (
            items.length > 0 && (
              <section key={category}>
                <h3>
                  <i className={styles.dot} style={{ background: categoryColors[category] }} aria-hidden="true" />
                  {category}
                </h3>

                {items.map((item) => {
                  index++;
                  const mine = index;

                  return (
                    <button
                      key={item.def.type}
                      type="button"
                      data-index={mine}
                      className={mine === active ? styles.activeItem : ""}
                      title={item.def.info}
                      onPointerEnter={() => setActive(mine)}
                      onClick={() => onChoose(item.def, item.pin)}
                    >
                      <span>{item.def.symbol ? `${item.def.title} (${item.def.symbol})` : item.def.title}</span>
                      {item.pin.label && <small>{item.pin.label}</small>}
                    </button>
                  );
                })}
              </section>
            )
          );
        })}
      </div>
    </div>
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
              disabled={!["number", "string", "any"].includes(variable.type)}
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
  const [dropped, setDropped] = useState<Dropped | null>(null);
  const droppedAt = useRef(0); // The click that ends a dragged wire must not close the menu it opened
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

  // Asked for once somebody uses it, most graphs send no mail
  const mails = nodes.some((node) => node.data.type === "mail.send");
  const [mail, setMail] = useState<Mail | null>(null);
  const { gameId } = useParams<{ gameId: string }>();

  useEffect(() => {
    if (!mails) {
      return;
    }

    let here = true;

    Promise.all([fetch(`/api/game/mail?id=${gameId}`), fetch(`/api/game/mail/templates?id=${gameId}`)])
      .then(async ([accounts, templates]) => {
        if (!accounts.ok || !templates.ok) {
          return;
        }

        const next: Mail = {
          addresses: ((await accounts.json()).accounts as Account[]).map((account) => account.address),
          templates: ((await templates.json()).templates as Listed[]).map((template) => ({ name: template.name, params: String(template.parameters), languages: template.languages ?? [] })),
        };

        if (here) {
          setMail(next);
        }
      })
      .catch(() => undefined); // The node keeps what it has

    return () => {
      here = false;
    };
  }, [mails, gameId]);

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

    return { variables, connected, linked, problems, broken, setValue, mail };
  }, [variables, edges, compiled, broken, setValue, mail]);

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
    (connection: Connection, known?: PinType) => {
      const type = known ?? outputType(nodes, connection.source, connection.sourceHandle);

      setEdges((current) => {
        // An input takes one value and a white output goes to one node, a new wire replaces the old one
        const kept = current.filter((edge) =>
          type === "exec" ? !(edge.source === connection.source && edge.sourceHandle === connection.sourceHandle) : !(edge.target === connection.target && edge.targetHandle === connection.targetHandle),
        );

        return [...kept, styled({ id: newId("e"), source: connection.source, sourceHandle: connection.sourceHandle, target: connection.target, targetHandle: connection.targetHandle }, nodes, type ?? undefined)];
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

  // A wire let go on the empty canvas opens the nodes that fit it, right where it was let go
  const connectEnd = useCallback(
    (event: MouseEvent | TouchEvent, state: FinalConnectionState) => {
      const point = "changedTouches" in event ? event.changedTouches[0] : event;
      const box = host.current?.getBoundingClientRect();

      if (state.isValid || state.toNode || !state.fromNode || !state.fromHandle || !point || !box) {
        return;
      }

      const side = state.fromHandle.type;
      const pin = state.fromHandle.id ?? "";
      const type = side === "source" ? outputType(nodes, state.fromNode.id, pin) : inputType(nodes, state.fromNode.id, pin);

      if (!type) {
        return;
      }

      // The menu stays inside the canvas, near the end of the wire
      const left = Math.min(Math.max(point.clientX - box.left, 8), box.width - 268);
      const top = Math.min(Math.max(point.clientY - box.top, 8), box.height - 340);

      droppedAt.current = event.timeStamp;
      setDropped({ left, top, at: flow.screenToFlowPosition({ x: point.clientX, y: point.clientY }), node: state.fromNode.id, pin, side, type });
    },
    [nodes, flow],
  );

  function chooseDropped(def: NodeDef, pin: Pin) {
    if (!dropped) {
      return;
    }

    const id = newId("n");
    const values = defaultValues(def);

    if ((def.type === "getVariable" || def.type === "setVariable") && variables[0]) {
      values.variable = variables[0].id;
    }

    // A node fed by the wire goes to its right, one that feeds it to its left
    const position = dropped.side === "source" ? { x: dropped.at.x + 24, y: dropped.at.y - 40 } : { x: dropped.at.x - 250, y: dropped.at.y - 40 };
    const added: KumiNode = { id, type: "kumi", position, data: { type: def.type, values }, selected: true };

    setNodes((current) => [...current.map((node) => ({ ...node, selected: false })), added]);
    connect(
      dropped.side === "source"
        ? { source: dropped.node, sourceHandle: dropped.pin, target: id, targetHandle: pin.id }
        : { source: id, sourceHandle: pin.id, target: dropped.node, targetHandle: dropped.pin },
      dropped.side === "source" ? dropped.type : pin.type,
    );
    setDropped(null);
  }

  // Lines the graph up with the sizes the nodes really have on the canvas, then shows all of it
  function arrange() {
    const sized = new Map(nodes.map((node) => [node.id, { width: node.measured?.width ?? 230, height: node.measured?.height ?? 120 }]));
    const placed = new Map(tidy(graph, (id) => sized.get(id) ?? { width: 230, height: 120 }).nodes.map((node) => [node.id, { x: node.x, y: node.y }]));

    setNodes((current) => current.map((node) => ({ ...node, position: placed.get(node.id) ?? node.position })));
    window.requestAnimationFrame(() => void flow.fitView({ duration: 400, maxZoom: 1 }));
  }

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
            onConnect={(connection) => connect(connection)}
            onConnectEnd={connectEnd}
            onPaneClick={(event) => event.timeStamp - droppedAt.current > 300 && setDropped(null)}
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

          <button className={styles.arrange} type="button" title="Line the nodes up in rows" disabled={nodes.length < 2} onClick={arrange}>
            Tidy
          </button>

          {dropped && <DropMenu dropped={dropped} kind={kind} onChoose={chooseDropped} onClose={() => setDropped(null)} />}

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
