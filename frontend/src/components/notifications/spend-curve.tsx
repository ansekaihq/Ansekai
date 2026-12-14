"use client";

import { useId, useRef, useState, type PointerEvent } from "react";

import styles from "./notifications.module.css";

export type Spend = { monthStart: string; days: number; samples: { at: string; cents: number }[]; usedCents: number; lastMonthCents: number; curve: number[]; drawn: boolean };

type Point = { x: number; y: number };

const width = 400;
const height = 180;
const pad = { left: 38, right: 12, top: 22, bottom: 26 };
const ticks = [0, 0.25, 0.5, 0.75, 1];

function dollars(cents: number) {
  return cents >= 10000 ? `$${Math.round(cents / 100)}` : `$${(cents / 100).toFixed(cents % 100 === 0 ? 0 : 2)}`;
}

// A round step for the axis, so it reads $10, $20, $30 and not $8, $15, $23: four of them reach above the highest value
function stepOf(highest: number) {
  const raw = (highest * 1.08) / 4;
  const power = 10 ** Math.floor(Math.log10(raw));

  return ([1, 2, 2.5, 5, 10].map((factor) => factor * power).find((step) => step >= raw) ?? raw);
}

// A smooth line through the points that never overshoots them: monotone cubic, so a curve that only goes up is drawn only going up
export function smoothPath(points: Point[]) {
  if (points.length < 3) {
    return points.map((point, index) => `${index === 0 ? "M" : "L"}${point.x},${point.y}`).join(" ");
  }

  const slopes = points.slice(0, -1).map((point, index) => (points[index + 1].y - point.y) / (points[index + 1].x - point.x || 1));
  const tangents = points.map((_, index) => {
    if (index === 0) {
      return slopes[0];
    }

    if (index === points.length - 1) {
      return slopes[slopes.length - 1];
    }

    const [before, after] = [slopes[index - 1], slopes[index]];

    return before * after <= 0 ? 0 : (2 * before * after) / (before + after);
  });

  return points
    .map((point, index) => {
      if (index === 0) {
        return `M${point.x},${point.y}`;
      }

      const previous = points[index - 1];
      const third = (point.x - previous.x) / 3;

      return `C${previous.x + third},${previous.y + tangents[index - 1] * third} ${point.x - third},${point.y - tangents[index] * third} ${point.x},${point.y}`;
    })
    .join(" ");
}

// The month on a chart: what it cost so far, the month before, and the curve the developer drags; a notification goes when the cost passes the curve
// The points sit on the start, the quarters and the end of the month, a point never goes under the one before it
export function SpendCurve({ spend, curve, onChange }: { spend: Spend; curve: number[]; onChange: (curve: number[]) => void }) {
  const svg = useRef<SVGSVGElement>(null);
  const id = useId().replaceAll(":", "");
  const [dragging, setDragging] = useState<number | null>(null);
  const [now] = useState(() => Date.now());
  const step = stepOf(Math.max(...curve, spend.usedCents, spend.lastMonthCents, 1000));
  const top = step * 4;
  const start = Date.parse(`${spend.monthStart}T00:00:00Z`);
  const span = spend.days * 86400000;
  const today = Math.min(Math.max((now - start) / span, 0), 1);

  const x = (share: number) => pad.left + share * (width - pad.left - pad.right);
  const y = (cents: number) => height - pad.bottom - (cents / top) * (height - pad.top - pad.bottom);

  const curvePoints = curve.map((cents, index) => ({ x: x(ticks[index]), y: y(cents) }));
  const actualPoints = [
    { x: x(0), y: y(0) },
    ...spend.samples.map((sample) => ({ x: x((Date.parse(sample.at) - start) / span), y: y(sample.cents) })),
    { x: x(today), y: y(spend.usedCents) },
  ].filter((point, index, all) => index === 0 || point.x > all[index - 1].x);
  const line = smoothPath(curvePoints);
  const actual = smoothPath(actualPoints);
  const steps = [1, 2, 3, 4].map((count) => step * count);

  // A point moved to a value, the others follow so the curve never goes down
  function place(index: number, cents: number) {
    onChange(curve.map((value, at) => (at === index ? cents : at < index ? Math.min(value, cents) : Math.max(value, cents))));
  }

  function move(event: PointerEvent<SVGSVGElement>) {
    if (dragging === null || !svg.current) {
      return;
    }

    const box = svg.current.getBoundingClientRect();
    const at = ((event.clientY - box.top) / box.height) * height;

    place(dragging, Math.max(0, Math.round((((height - pad.bottom - at) / (height - pad.top - pad.bottom)) * top) / 50) * 50));
  }

  return (
    <div className={styles.curve}>
      <svg ref={svg} viewBox={`0 0 ${width} ${height}`} role="img" aria-label="Spending curve of the month" onPointerMove={move} onPointerUp={() => setDragging(null)} onPointerCancel={() => setDragging(null)}>
        <defs>
          <linearGradient id={`${id}area`} x1="0" x2="0" y1="0" y2="1">
            <stop offset="0%" stopColor="var(--brand)" stopOpacity="0.22" />
            <stop offset="100%" stopColor="var(--brand)" stopOpacity="0" />
          </linearGradient>
          <linearGradient id={`${id}spent`} x1="0" x2="0" y1="0" y2="1">
            <stop offset="0%" stopColor="#2fbf7f" stopOpacity="0.25" />
            <stop offset="100%" stopColor="#2fbf7f" stopOpacity="0" />
          </linearGradient>
          <filter id={`${id}glow`} x="-20%" y="-20%" width="140%" height="140%">
            <feDropShadow dx="0" dy="3" stdDeviation="3" floodColor="var(--brand)" floodOpacity="0.25" />
          </filter>
        </defs>

        {steps.map((cents) => (
          <g key={cents}>
            <line x1={pad.left} x2={width - pad.right} y1={y(cents)} y2={y(cents)} className={styles.grid} />
            <text x={pad.left - 8} y={y(cents) + 3} textAnchor="end" className={styles.axis}>
              {dollars(cents)}
            </text>
          </g>
        ))}
        <line x1={pad.left} x2={width - pad.right} y1={y(0)} y2={y(0)} className={styles.base} />
        {ticks.map((share) => (
          <text key={share} x={x(share)} y={height - 8} textAnchor={share === 0 ? "start" : share === 1 ? "end" : "middle"} className={styles.axis}>
            {share === 0 ? "Day 1" : Math.round(share * spend.days)}
          </text>
        ))}

        {spend.lastMonthCents > 0 && <line x1={pad.left} x2={width - pad.right} y1={y(spend.lastMonthCents)} y2={y(spend.lastMonthCents)} className={styles.lastMonth} />}

        <path d={`${line} L${x(1)},${y(0)} L${x(0)},${y(0)} Z`} fill={`url(#${id}area)`} />
        <path d={line} className={styles.line} filter={`url(#${id}glow)`} />

        <path d={`${actual} L${x(today)},${y(0)} L${x(0)},${y(0)} Z`} fill={`url(#${id}spent)`} />
        <path d={actual} className={styles.actual} />

        <line x1={x(today)} x2={x(today)} y1={pad.top - 6} y2={y(0)} className={styles.today} />
        <circle cx={x(today)} cy={y(spend.usedCents)} r="4.5" className={styles.now} />

        {curvePoints.map((point, index) =>
          index === 0 ? null : (
            <g key={index}>
              <circle
                cx={point.x}
                cy={point.y}
                r={dragging === index ? 8 : 6.5}
                className={styles.handle}
                tabIndex={0}
                role="slider"
                aria-label={`Day ${Math.round(ticks[index] * spend.days)}`}
                aria-valuenow={curve[index]}
                onPointerDown={(event) => {
                  event.currentTarget.ownerSVGElement?.setPointerCapture(event.pointerId);
                  setDragging(index);
                }}
                onKeyDown={(event) => {
                  const step = event.key === "ArrowUp" ? 50 : event.key === "ArrowDown" ? -50 : 0;

                  if (step !== 0) {
                    event.preventDefault();
                    place(index, Math.max(0, curve[index] + step));
                  }
                }}
              />
              {dragging === index && (
                <g transform={`translate(${Math.min(Math.max(point.x, pad.left + 22), width - pad.right - 22)},${Math.max(point.y - 16, 12)})`} className={styles.tip}>
                  <rect x="-22" y="-11" width="44" height="18" rx="9" />
                  <text y="2" textAnchor="middle">
                    {dollars(curve[index])}
                  </text>
                </g>
              )}
            </g>
          ),
        )}
      </svg>

      <p className={styles.legend}>
        <span data-line="curve">Your curve, {dollars(curve[4])} by the end</span>
        <span data-line="actual">This month {dollars(spend.usedCents)}</span>
        {spend.lastMonthCents > 0 && <span data-line="last">Last month {dollars(spend.lastMonthCents)}</span>}
      </p>
    </div>
  );
}
