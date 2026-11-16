// Kumi draws server code as nodes, the panel turns the graph into Luau and the server runs only that Luau
// White wires say what runs after what, colored wires carry values

export type KumiKind = "plugin" | "loop" | "room";

export type PinType = "exec" | "any" | "number" | "string" | "boolean" | "table" | "vector" | "world" | "body" | "world2d" | "body2d"; // A world and a body of physics, 3D and 2D apart

export type Value = string | number | boolean | null;

export type GraphNode = {
  id: string;
  type: string;
  x: number;
  y: number;
  values?: Record<string, Value>; // The settings of the node and what an input holds when no wire reaches it
};

export type GraphEdge = {
  id: string;
  from: string; // Node
  out: string; // Pin of that node
  to: string;
  in: string;
};

export type Variable = {
  id: string;
  name: string;
  type: Exclude<PinType, "exec">;
  initial: Value;
};

export type Graph = {
  version: 1;
  nodes: GraphNode[];
  edges: GraphEdge[];
  variables: Variable[];
};

export function emptyGraph(): Graph {
  return { version: 1, nodes: [], edges: [], variables: [] };
}

// A graph from the server, anything it doesn't understand is dropped instead of breaking the editor
export function readGraph(value: unknown): Graph | null {
  if (!value || typeof value !== "object") {
    return null;
  }

  const raw = value as Partial<Graph>;
  const nodes = Array.isArray(raw.nodes) ? raw.nodes.filter((node) => node && typeof node.id === "string" && typeof node.type === "string") : [];
  const edges = Array.isArray(raw.edges) ? raw.edges.filter((edge) => edge && typeof edge.from === "string" && typeof edge.to === "string") : [];
  const variables = Array.isArray(raw.variables) ? raw.variables.filter((variable) => variable && typeof variable.id === "string" && typeof variable.name === "string") : [];

  return {
    version: 1,
    nodes: nodes.map((node) => ({ ...node, x: Number(node.x) || 0, y: Number(node.y) || 0 })),
    edges,
    variables,
  };
}
