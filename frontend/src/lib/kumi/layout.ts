import { pinsOf } from "./compile.ts";
import type { Graph } from "./graph.ts";
import { nodeDef } from "./nodes.ts";

// A tidy graph: every event starts a row, what runs next goes to the right, a side road like False or Done starts a row under it
// The values a node reads stand in a column under it, so no wire crosses a node and every row reads from left to right

export type Size = { width: number; height: number };

const columnGap = 80;
const rowGap = 60;
const stackGap = 24;

// What a node measures when the editor hasn't drawn it yet, counted from its pins and settings
export function guessSize(graph: Graph, id: string): Size {
  const node = graph.nodes.find((item) => item.id === id);
  const pins = node && pinsOf(node);

  if (!pins) {
    return { width: 200, height: 80 };
  }

  if (pins.def.symbol) {
    return { width: 170, height: 76 };
  }

  const rows = Math.max(pins.inputs.length, pins.outputs.length);
  const fields = (pins.def.fields ?? []).length;

  return { width: 230, height: 44 + rows * 36 + fields * 50 };
}

export function tidy(graph: Graph, sizeOf: (id: string) => Size = (id) => guessSize(graph, id)): Graph {
  const nodes = new Map(graph.nodes.map((node) => [node.id, node]));
  const isExec = (id: string) => {
    const def = nodeDef.get(nodes.get(id)?.type ?? "");

    return !!def && def.shape !== "pure";
  };
  const execOut = (id: string) => {
    const pins = pinsOf(nodes.get(id)!);
    const order = (pins?.outputs ?? []).filter((pin) => pin.type === "exec").map((pin) => pin.id);

    return graph.edges.filter((edge) => edge.from === id && order.includes(edge.out)).sort((a, b) => order.indexOf(a.out) - order.indexOf(b.out));
  };

  // Columns and rows of the nodes that run, one event after another
  const place = new Map<string, { column: number; row: number }>();
  let rows = 0;

  const walk = (id: string, column: number, row: number) => {
    if (place.has(id)) {
      return;
    }

    place.set(id, { column, row });

    execOut(id).forEach((edge, index) => {
      if (!place.has(edge.to)) {
        walk(edge.to, column + 1, index === 0 ? row : rows++);
      }
    });
  };

  const events = graph.nodes.filter((node) => nodeDef.get(node.type)?.shape === "event").sort((a, b) => a.y - b.y || a.x - b.x);

  for (const event of events) {
    walk(event.id, 0, rows++);
  }

  // Nodes that run but no event reaches go on rows of their own at the bottom
  for (const node of graph.nodes) {
    if (isExec(node.id) && !place.has(node.id)) {
      walk(node.id, 0, rows++);
    }
  }

  // The values a node reads stand in lanes to its left: what it reads next to it, what those read one lane further, so every wire runs left to right
  // They start under the white wires of the row, a white wire never crosses a value
  const stacks = new Map<string, { id: string; depth: number }[]>();
  const owned = new Set<string>();
  const ordered = [...place.entries()].sort(([, a], [, b]) => a.row - b.row || a.column - b.column);

  const claim = (owner: string, id: string, depth: number) => {
    for (const edge of graph.edges.filter((item) => item.to === id)) {
      if (!isExec(edge.from) && !owned.has(edge.from) && nodes.has(edge.from)) {
        owned.add(edge.from);
        stacks.get(owner)!.push({ id: edge.from, depth });
        claim(owner, edge.from, depth + 1);
      }
    }
  };

  for (const [id] of ordered) {
    stacks.set(id, []);
    claim(id, id, 1);
  }

  const lonely = graph.nodes.filter((node) => !isExec(node.id) && !owned.has(node.id));

  // Every column has its lanes of values and then its node that runs, every row is as tall as its tallest part
  const columns = Math.max(0, ...[...place.values()].map((at) => at.column)) + 1;
  const execWidth = new Array<number>(columns).fill(0);
  const laneWidths: number[][] = Array.from({ length: columns }, () => []);
  const rowHeight = new Map<number, number>();
  const under = 96; // Values start below the pin a white wire comes in on

  for (const [id, at] of place) {
    const stack = stacks.get(id) ?? [];
    const lanes = laneWidths[at.column]!;
    const heights = new Map<number, number>();

    execWidth[at.column] = Math.max(execWidth[at.column]!, sizeOf(id).width);

    for (const item of stack) {
      lanes[item.depth - 1] = Math.max(lanes[item.depth - 1] ?? 0, sizeOf(item.id).width);
      heights.set(item.depth, (heights.get(item.depth) ?? 0) + sizeOf(item.id).height + stackGap);
    }

    const tallest = Math.max(sizeOf(id).height, ...[...heights.values()].map((height) => under + height));

    rowHeight.set(at.row, Math.max(rowHeight.get(at.row) ?? 0, tallest));
  }

  // Lanes go from the deepest on the left to the closest, then the node that runs
  const columnStart: number[] = [];
  let cursor = 0;

  for (let column = 0; column < columns; column++) {
    columnStart[column] = cursor;
    cursor += laneWidths[column]!.reduce((sum, width) => sum + width + columnGap / 2, 0) + execWidth[column]! + columnGap;
  }

  const laneX = (column: number, depth: number) => {
    const lanes = laneWidths[column]!;
    let x = columnStart[column]!;

    for (let index = lanes.length - 1; index >= depth; index--) {
      x += lanes[index]! + columnGap / 2;
    }

    return x;
  };

  const execX = (column: number) => laneX(column, 0);

  const rowY = (row: number) => {
    let y = 0;

    for (let index = 0; index < row; index++) {
      y += (rowHeight.get(index) ?? 0) + rowGap;
    }

    return y;
  };

  const moved = new Map<string, { x: number; y: number }>();

  for (const [id, at] of place) {
    const top = rowY(at.row);
    const filled = new Map<number, number>();

    moved.set(id, { x: execX(at.column), y: top });

    for (const item of stacks.get(id) ?? []) {
      const y = top + under + (filled.get(item.depth) ?? 0);

      moved.set(item.id, { x: laneX(at.column, item.depth), y });
      filled.set(item.depth, (filled.get(item.depth) ?? 0) + sizeOf(item.id).height + stackGap);
    }
  }

  // Values that nothing reads wait in a row under everything
  let x = 0;
  const bottom = rowY(rows);

  for (const node of lonely) {
    moved.set(node.id, { x, y: bottom });
    x += sizeOf(node.id).width + columnGap;
  }

  return { ...graph, nodes: graph.nodes.map((node) => ({ ...node, ...(moved.get(node.id) ?? {}) })) };
}
