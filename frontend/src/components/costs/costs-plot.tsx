"use client";

import { useEffect, useRef, useState, type PointerEvent } from "react";
import { createPortal } from "react-dom";

import { dated, monthOnly, sumOf, usd } from "@/lib/costs";

import styles from "./costs.module.css";

type Frame = { rows: number[][]; sum: number; step: number; max: number };

const height = 300;
const left = 44;
const bottom = 26;
const growMs = 520;
const waitMs = 9; // Each column starts this much after the one before it
const steps = [0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.25, 0.5, 1, 2, 5, 10, 25, 50, 100, 250, 500, 1000];

function stepFor(top: number, lines: number) {
  return steps.find((step) => top / step <= lines) ?? Math.ceil(top / lines / 1000) * 1000;
}

function mix(from: number, to: number, share: number) {
  return from + (to - from) * share;
}

type PlotProps = {
  month: string;
  days: number;
  today: number | null;
  rows: number[][]; // For every day so far the dollars of each service
  sum: number;
  estimate: number | null;
};

// The sum of the month and a column for each day. Both move to their new values together, a column after the other from the left
export function CostsPlot({ month, days, today, rows, sum, estimate }: PlotProps) {
  const [frame, setFrame] = useState<Frame>(() => ({ rows: rows.map((row) => row.map(() => 0)), sum: 0, step: 1, max: 1 }));
  const [width, setWidth] = useState(760);
  const [tip, setTip] = useState<{ day: number; x: number; y: number } | null>(null);
  const shown = useRef<Frame | null>(null);
  const plot = useRef<HTMLDivElement>(null);

  useEffect(() => {
    const watch = new ResizeObserver(([entry]) => setWidth(Math.max(entry.contentRect.width, 200)));

    watch.observe(plot.current!);

    return () => watch.disconnect();
  }, []);

  // A finger leaves the screen after each tap, what it showed stays until it touches something else or the page moves
  useEffect(() => {
    if (!tip) {
      return;
    }

    const close = () => setTip(null);
    const outside = (event: Event) => !plot.current?.contains(event.target as Node) && close();

    document.addEventListener("pointerdown", outside, true);
    window.addEventListener("scroll", close, { passive: true });

    return () => {
      document.removeEventListener("pointerdown", outside, true);
      window.removeEventListener("scroll", close);
    };
  }, [tip]);

  useEffect(() => {
    const high = Math.max(...rows.map(sumOf), 0);
    const top = high > 0 ? Math.max(high, 0.004) : 1; // An empty month still has an axis people can read
    const step = stepFor(top, 4);
    const goal: Frame = { rows, sum, step, max: Math.ceil(top / step) * step };
    const from = shown.current ?? { rows: [], sum: 0, step, max: goal.max };
    const still = matchMedia("(prefers-reduced-motion: reduce)").matches;
    const whole = growMs + rows.length * waitMs;
    let start = 0;
    let request = 0;

    const draw = (at: number) => {
      start ||= at;

      if (still || at - start >= whole) {
        shown.current = goal;
        setFrame(goal);
        return;
      }

      const share = (wait: number) => 1 - (1 - Math.min(Math.max((at - start - wait) / growMs, 0), 1)) ** 4;
      const between = rows.map((row, day) => row.map((value, service) => mix(from.rows[day]?.[service] ?? 0, value, share(day * waitMs))));

      // The axis never ends below the highest column on the way
      const max = Math.max(mix(from.max, goal.max, share(0)), ...between.map(sumOf));

      shown.current = { rows: between, sum: mix(from.sum, sum, share(0)), max, step: Math.max(step, stepFor(max, 6)) };
      setFrame(shown.current);
      request = requestAnimationFrame(draw);
    };

    request = requestAnimationFrame(draw);

    return () => cancelAnimationFrame(request);
  }, [rows, sum]);

  const narrow = width < 500;
  const slot = (width - left) / days;
  const bar = Math.min(18, slot - Math.min(4, slot * 0.25));
  const corner = Math.min(4, bar / 2);
  const y = (value: number) => (height - bottom) * (1 - value / frame.max) + 6;
  const lines = Array.from({ length: Math.floor(frame.max / frame.step + 0.01) + 1 }, (_, index) => index * frame.step);
  const digits = frame.step >= 1 ? 0 : frame.step < 0.01 ? 3 : 2;
  const marks = (narrow ? [1, 10, 20, 30] : [1, 7, 14, 21, 28]).filter((day) => day <= days);
  const touched = tip && rows[tip.day];

  function point(event: PointerEvent, day: number) {
    setTip({ day, x: event.clientX, y: event.clientY });
  }

  function column(row: number[], day: number) {
    const x = left + day * slot + (slot - bar) / 2;
    const tall = row.map((value) => y(0) - y(value));
    const last = tall.findLastIndex((size) => size > 0.4);

    return row.map((value, service) => {
      const end = y(sumOf(row.slice(0, service + 1)));
      const size = tall[service];
      const { id, color } = dated[service];

      if (size <= 0.4) {
        return null;
      }

      // Round at the top only, a gap of two points between the services
      return service === last ? (
        <path
          key={id}
          d={`M${x} ${end + size}v${-Math.max(size - corner, 0)}q0 ${-corner} ${corner} ${-corner}h${bar - corner * 2}q${corner} 0 ${corner} ${corner}v${Math.max(size - corner, 0)}z`}
          fill={color}
        />
      ) : (
        <rect key={id} x={x} y={end + 1} width={bar} height={Math.max(size - 2, 0.6)} fill={color} />
      );
    });
  }

  return (
    <section className={styles.card}>
      <div className={styles.sums}>
        <div>
          <p className={styles.soft}>{today === null ? `In ${monthOnly(month)}` : "So far this month"}</p>
          <p className={styles.hero}>{usd(frame.sum)}</p>
        </div>
        {estimate !== null && (
          <p className={styles.estimate}>
            About <b>{usd(estimate)}</b> <br />
            by {days} {monthOnly(month)}
          </p>
        )}
      </div>

      <div ref={plot} className={styles.plot} onPointerLeave={(event) => event.pointerType === "mouse" && setTip(null)}>
        <svg viewBox={`0 0 ${width} ${height}`} role="img" aria-label={`Cost of each day, ${usd(sum)} together`}>
          {lines.map((value) => (
            <g key={value}>
              <line x1={left} x2={width} y1={y(value)} y2={y(value)} stroke="var(--line)" />
              <text x={left - 8} y={y(value) + 4} textAnchor="end">
                ${value.toFixed(digits)}
              </text>
            </g>
          ))}
          {frame.rows.map((row, day) => (
            <g key={day}>
              {column(row, day)}
              <rect x={left + day * slot} y={0} width={slot} height={height - bottom + 6} fill="transparent" onPointerMove={(event) => point(event, day)} onPointerDown={(event) => point(event, day)} />
            </g>
          ))}
          {marks.map((day) => (
            <text key={day} x={left + (day === 1 ? 0 : day - 0.5) * slot} y={height - 2} textAnchor={day === 1 ? "start" : "middle"}>
              {narrow && day > 1 ? day : `${day} ${monthOnly(month, "short")}`}
            </text>
          ))}
        </svg>
      </div>

      {tip &&
        touched &&
        createPortal(
          <div className={styles.tip} style={{ left: Math.max(8, Math.min(tip.x + 14, window.innerWidth - 290)), top: Math.max(tip.y - 12, 210) }}>
            <b>
              {tip.day + 1} {monthOnly(month)}, {usd(sumOf(touched))}
            </b>
            {dated.map(
              (service, index) =>
                touched[index] > 0 && (
                  <div key={service.id}>
                    <i style={{ background: service.color }} />
                    {service.name}
                    <span>{usd(touched[index])}</span>
                  </div>
                ),
            )}
          </div>,
          document.body,
        )}
    </section>
  );
}
