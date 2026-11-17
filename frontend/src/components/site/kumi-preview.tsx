import { compile } from "@/lib/kumi/compile";
import type { Graph } from "@/lib/kumi/graph";

import styles from "./kumi-preview.module.css";

// A real graph drawn the way the editor draws it, and beside it the Luau the compiler of Kumi writes from that same graph

type PinLook = { id: string; label: string; color: string };
type Card = { id: string; title: string; dot: string; x: number; y: number; width: number; inputs: PinLook[]; outputs: PinLook[]; symbol?: string; event?: boolean };

const ink = "#3a3644";
const pink = "#d65b97";
const violet = "#8a63e8";
const grey = "#a8a3b3";
const blue = "#3b8fd8";

const cards: Card[] = [
  {
    id: "call",
    title: "On call",
    dot: "#ff6b81",
    x: 16,
    y: 24,
    width: 150,
    event: true,
    inputs: [],
    outputs: [
      { id: "next", label: "", color: ink },
      { id: "player", label: "Player", color: pink },
      { id: "params", label: "Params", color: violet },
    ],
  },
  {
    id: "get",
    title: "Get data",
    dot: "#1fb5a8",
    x: 214,
    y: 24,
    width: 156,
    inputs: [
      { id: "run", label: "", color: ink },
      { id: "player", label: "Player", color: pink },
      { id: "key", label: "Key  coins", color: pink },
    ],
    outputs: [
      { id: "next", label: "", color: ink },
      { id: "result", label: "Value", color: grey },
    ],
  },
  { id: "add", title: "Add", dot: blue, x: 250, y: 196, width: 120, symbol: "+", inputs: [{ id: "a", label: "A", color: blue }, { id: "b", label: "B  5", color: blue }], outputs: [{ id: "result", label: "", color: blue }] },
  {
    id: "set",
    title: "Set data",
    dot: "#1fb5a8",
    x: 418,
    y: 24,
    width: 156,
    inputs: [
      { id: "run", label: "", color: ink },
      { id: "player", label: "Player", color: pink },
      { id: "key", label: "Key  coins", color: pink },
      { id: "value", label: "Value", color: grey },
    ],
    outputs: [{ id: "next", label: "", color: ink }],
  },
];

const wires: [string, string, string, string][] = [
  ["call", "next", "get", "run"],
  ["get", "next", "set", "run"],
  ["call", "player", "get", "player"],
  ["call", "player", "set", "player"],
  ["get", "result", "add", "a"],
  ["add", "result", "set", "value"],
];

// The same graph for the compiler, so the code beside the picture is exactly what Kumi writes
const graph: Graph = {
  version: 1,
  nodes: [
    { id: "call", type: "rpc", x: 0, y: 0, values: { name: "addCoins" } },
    { id: "get", type: "data.get", x: 1, y: 0, values: { key: "coins" } },
    { id: "add", type: "add", x: 1, y: 1, values: { b: 5 } },
    { id: "set", type: "data.set", x: 2, y: 0, values: { key: "coins" } },
  ],
  edges: wires.map(([from, out, to, input], index) => ({ id: `w${index}`, from, out, to, in: input })),
  variables: [],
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

export function KumiPreview({ graphLabel, codeLabel }: { graphLabel: string; codeLabel: string }) {
  const source = compile(graph, "plugin").source.replace(/^--.*\n/, "").trim();
  const byId = new Map(cards.map((card) => [card.id, card]));

  return (
    <div className={styles.preview}>
      <figure className={styles.canvas}>
        <figcaption>{graphLabel}</figcaption>

        <svg viewBox="0 0 590 280" role="img" aria-label={graphLabel}>
          <defs>
            <pattern id="kumi-dots" width="18" height="18" patternUnits="userSpaceOnUse">
              <circle cx="2" cy="2" r="1.1" fill="#d9d3c7" />
            </pattern>
          </defs>
          <rect width="590" height="280" fill="url(#kumi-dots)" />

          {wires.map(([from, out, to, input], index) => {
            const start = pinAt(byId.get(from)!, out, "out");
            const end = pinAt(byId.get(to)!, input, "in");
            const pull = Math.max(40, (end.x - start.x) / 2);
            const color = byId.get(from)!.outputs.find((pin) => pin.id === out)!.color;
            const flow = color === ink;

            return (
              <path
                key={index}
                className={flow ? styles.flow : ""}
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
            <g key={card.id} className={styles.card}>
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
                  {card.event && <rect x={card.x} y={card.y} width={card.width} height={headHeight} rx="15" fill={`${card.dot}1a`} />}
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
        </svg>
      </figure>

      <figure className={styles.code}>
        <figcaption>{codeLabel}</figcaption>
        <pre>
          <code>{highlight(source)}</code>
        </pre>
      </figure>
    </div>
  );
}
