import { compile } from "@/lib/kumi/compile";
import type { Graph } from "@/lib/kumi/graph";

import styles from "./kumi-preview.module.css";

// A real graph drawn the way the editor draws it, and the Luau the compiler of Kumi writes from that same graph
// Beside the points of Kumi a step of the page lights a part of it: the nodes of the server, the wires, the code, a mistake on a node

type PinLook = { id: string; label: string; color: string };
type Card = { id: string; title: string; dot: string; x: number; y: number; width: number; inputs: PinLook[]; outputs: PinLook[]; symbol?: string };

const ink = "#3a3644";
const blue = "#3b8fd8";
const pink = "#d65b97";
const grey = "#a8a3b3";
const world = "#c45f9e";
const body = "#e08cc0";
const gold = "#d9a400";
const physics = "#ef7d3c";

// The tick of a room of Box2D, laid out like Tidy in the editor: what runs in a row, the values it reads in lanes on its left
const cards: Card[] = [
  {
    id: "tick",
    title: "On tick",
    dot: "#ff6b81",
    x: 16,
    y: 20,
    width: 128,
    inputs: [],
    outputs: [
      { id: "next", label: "", color: ink },
      { id: "seconds", label: "Seconds", color: blue },
    ],
  },
  { id: "getWorld", title: "Get world", dot: "#f2994a", x: 170, y: 130, width: 118, inputs: [], outputs: [{ id: "value", label: "", color: world }] },
  {
    id: "step",
    title: "Step",
    dot: physics,
    x: 314,
    y: 20,
    width: 140,
    inputs: [
      { id: "run", label: "", color: ink },
      { id: "world", label: "World", color: world },
      { id: "seconds", label: "Seconds", color: blue },
    ],
    outputs: [{ id: "next", label: "", color: ink }],
  },
  { id: "getBall", title: "Get ball", dot: "#f2994a", x: 480, y: 130, width: 108, inputs: [], outputs: [{ id: "value", label: "", color: body }] },
  {
    id: "at",
    title: "Position",
    dot: physics,
    x: 614,
    y: 130,
    width: 120,
    inputs: [{ id: "body", label: "Body", color: body }],
    outputs: [{ id: "value", label: "", color: gold }],
  },
  {
    id: "state",
    title: "Set state",
    dot: "#3b7cff",
    x: 760,
    y: 20,
    width: 140,
    inputs: [
      { id: "run", label: "", color: ink },
      { id: "key", label: "Key  ball", color: pink },
      { id: "value", label: "Value", color: grey },
    ],
    outputs: [{ id: "next", label: "", color: ink }],
  },
];

const wires: [string, string, string, string][] = [
  ["tick", "next", "step", "run"],
  ["step", "next", "state", "run"],
  ["tick", "seconds", "step", "seconds"],
  ["getWorld", "value", "step", "world"],
  ["getBall", "value", "at", "body"],
  ["at", "value", "state", "value"],
];

// The whole room for the compiler: On start makes the world, the floor and the ball, On tick is the part in the picture
const graph: Graph = {
  version: 1,
  nodes: [
    { id: "start", type: "start", x: 0, y: 0 },
    { id: "make", type: "physics2d.world", x: 1, y: 0 },
    { id: "keepWorld", type: "setVariable", x: 2, y: 0, values: { variable: "world" } },
    { id: "floorSize", type: "vector", x: 2, y: 1, values: { x: 20, y: 1, z: 0 } },
    { id: "floorAt", type: "vector", x: 2, y: 2, values: { x: 0, y: -0.5, z: 0 } },
    { id: "floor", type: "physics2d.addBox", x: 3, y: 0, values: { motion: "static" } },
    { id: "ballAt", type: "vector", x: 3, y: 1, values: { x: 0, y: 6, z: 0 } },
    { id: "add", type: "physics2d.addCircle", x: 4, y: 0, values: { radius: 0.5 } },
    { id: "keepBall", type: "setVariable", x: 5, y: 0, values: { variable: "ball" } },
    { id: "tick", type: "tick", x: 0, y: 10 },
    { id: "getWorld", type: "getVariable", x: 0, y: 11, values: { variable: "world" } },
    { id: "step", type: "physics2d.step", x: 1, y: 10 },
    { id: "getBall", type: "getVariable", x: 1, y: 11, values: { variable: "ball" } },
    { id: "at", type: "physics2d.position", x: 2, y: 11 },
    { id: "state", type: "room.state.set", x: 2, y: 10, values: { key: "ball" } },
  ],
  edges: [
    ["start", "next", "make", "run"],
    ["make", "next", "keepWorld", "run"],
    ["keepWorld", "next", "floor", "run"],
    ["floor", "next", "add", "run"],
    ["add", "next", "keepBall", "run"],
    ["make", "world", "keepWorld", "value"],
    ["make", "world", "floor", "world"],
    ["make", "world", "add", "world"],
    ["floorSize", "value", "floor", "size"],
    ["floorAt", "value", "floor", "position"],
    ["ballAt", "value", "add", "position"],
    ["add", "body", "keepBall", "value"],
    ...wires,
  ].map(([from, out, to, input], index) => ({ id: `w${index}`, from: from!, out: out!, to: to!, in: input! })),
  variables: [
    { id: "world", name: "world", type: "world2d", initial: null },
    { id: "ball", name: "ball", type: "body2d", initial: null },
  ],
};

const headHeight = 34;
const rowHeight = 24;

function pinAt(card: Card, id: string, side: "in" | "out") {
  const pins = side === "in" ? card.inputs : card.outputs;
  const index = pins.findIndex((pin) => pin.id === id);
  const top = card.symbol ? card.y + 18 : card.y + headHeight + 14;

  return { x: side === "in" ? card.x : card.x + card.width, y: card.symbol && side === "out" ? card.y + 30 : top + index * rowHeight };
}

function heightOf(card: Card) {
  return card.symbol ? 60 : headHeight + 14 + Math.max(card.inputs.length, card.outputs.length) * rowHeight;
}

// Keywords, text and numbers in the colors of the code editor of the panel
function highlight(source: string) {
  return source.split("\n").map((line, index) => {
    const parts = line.split(/("(?:[^"\\]|\\.)*"|--.*$|\b(?:local|function|end|return|if|then|else|for|do|in|nil|true|false)\b|\b\d+(?:\.\d+)?\b)/g);

    return (
      <span key={index} className={styles.line}>
        {parts.map((part, at) => {
          const kind = part.startsWith("--") ? styles.comment : part.startsWith('"') ? styles.string : /^\d/.test(part) ? styles.number : /^[a-z]+$/.test(part) && at % 2 === 1 ? styles.keyword : "";

          return kind ? (
            <span key={at} className={kind}>
              {part}
            </span>
          ) : (
            part
          );
        })}
        {"\n"}
      </span>
    );
  });
}

// The nodes of physics, the first point shows that the nodes are the API of the server
const physicsCards = new Set(["step", "at"]);

export function KumiPreview({ mistake }: { mistake: string }) {
  const source = compile(graph, "room").source.replace(/^--.*\n/, "").trim();
  const byId = new Map(cards.map((card) => [card.id, card]));

  return (
    <div className={styles.preview}>
      <figure className={styles.canvas}>
        <svg viewBox="0 0 916 220" role="img" aria-label="On tick → Step → Set state">
          <defs>
            <pattern id="kumi-dots" width="18" height="18" patternUnits="userSpaceOnUse">
              <circle cx="2" cy="2" r="1.1" fill="#d9d3c7" />
            </pattern>
          </defs>
          <rect width="916" height="220" fill="url(#kumi-dots)" />

          {wires.map(([from, out, to, input], index) => {
            const start = pinAt(byId.get(from)!, out, "out");
            const end = pinAt(byId.get(to)!, input, "in");
            const pull = Math.max(40, (end.x - start.x) / 2);
            const color = byId.get(from)!.outputs.find((pin) => pin.id === out)!.color;
            const flow = color === ink;

            return (
              <path
                key={index}
                className={`${styles.wire} ${flow ? styles.flow : ""}`}
                data-gone={from === "at" && to === "state" ? "" : undefined}
                d={`M ${start.x} ${start.y} C ${start.x + pull} ${start.y}, ${end.x - pull} ${end.y}, ${end.x} ${end.y}`}
                fill="none"
                stroke={color}
                strokeOpacity={flow ? 0.75 : 0.85}
                strokeWidth={flow ? 2.4 : 1.8}
                strokeLinecap="round"
              />
            );
          })}

          {cards.map((card) => (
            <g key={card.id} className={styles.card} data-physics={physicsCards.has(card.id) ? "" : undefined}>
              <rect x={card.x} y={card.y} width={card.width} height={heightOf(card)} rx={card.symbol ? 20 : 15} fill="#fff" stroke="#e4dfd6" />

              {card.symbol ? (
                <>
                  <circle cx={card.x + card.width - 34} cy={card.y + 30} r="13" fill={`${card.dot}24`} />
                  <text x={card.x + card.width - 34} y={card.y + 34.5} textAnchor="middle" className={styles.symbol} fill={card.dot}>
                    {card.symbol}
                  </text>
                </>
              ) : (
                <>
                  <circle cx={card.x + 16} cy={card.y + 17} r="4.5" fill={card.dot} />
                  <text x={card.x + 28} y={card.y + 22} className={styles.title}>
                    {card.title}
                  </text>
                  <line x1={card.x} x2={card.x + card.width} y1={card.y + headHeight} y2={card.y + headHeight} stroke="#e4dfd6" />
                </>
              )}

              {card.inputs.map((pin) => {
                const at = pinAt(card, pin.id, "in");

                return (
                  <g key={pin.id}>
                    {pin.label && (
                      <text x={at.x + 14} y={at.y + 4} className={styles.label}>
                        {pin.label}
                      </text>
                    )}
                    <rect x={at.x - (pin.color === ink ? 8 : 6)} y={at.y - (pin.color === ink ? 5 : 6)} width={pin.color === ink ? 16 : 12} height={pin.color === ink ? 10 : 12} rx="6" fill={pin.color} stroke="#fff" strokeWidth="2" />
                  </g>
                );
              })}

              {card.outputs.map((pin) => {
                const at = pinAt(card, pin.id, "out");

                return (
                  <g key={pin.id}>
                    {pin.label && (
                      <text x={at.x - 14} y={at.y + 4} textAnchor="end" className={styles.label}>
                        {pin.label}
                      </text>
                    )}
                    <rect x={at.x - (pin.color === ink ? 8 : 6)} y={at.y - (pin.color === ink ? 5 : 6)} width={pin.color === ink ? 16 : 12} height={pin.color === ink ? 10 : 12} rx="6" fill={pin.color} stroke="#fff" strokeWidth="2" />
                  </g>
                );
              })}
            </g>
          ))}

          {/* The last point: the value of Set state lost its wire, the node says so */}
          <g className={styles.mistake}>
            <rect x="760" y="20" width="140" height="120" rx="15" fill="none" stroke="#e5484d" strokeWidth="2" />
            <circle cx="760" cy="116" r="10" fill="#fff" stroke="#e5484d" strokeWidth="2" />
            <rect x="676" y="154" width="224" height="34" rx="17" fill="#fde8e8" />
            <text x="788" y="175.5" textAnchor="middle" className={styles.mistakeText}>
              {mistake}
            </text>
          </g>
        </svg>
      </figure>

      <figure className={styles.code}>
        <pre>
          <code>{highlight(source)}</code>
        </pre>
      </figure>
    </div>
  );
}
