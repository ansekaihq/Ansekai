"use client";

import { useEffect, useRef, useState, type PointerEvent } from "react";

import styles from "./metric-chart.module.css";

export type MetricPoint = { at: number } & Record<string, number>;

export type MetricLine = { key: string; label: string; slot: 1 | 2 | 3 | "one" };

const kHeight = 150;
const kPad = { top: 10, right: 8, bottom: 22, left: 44 };

// Round steps for the y axis: 1, 2 or 5 of a power of ten
function niceMax(value: number) {
  if (value <= 0) {
    return 1;
  }

  const power = 10 ** Math.floor(Math.log10(value));

  return [1, 2, 5, 10].map((step) => step * power).find((step) => step >= value) ?? 10 * power;
}

// A line of the points that are there, broken where points are missing
function paths(points: MetricPoint[], key: string, x: (at: number) => number, y: (value: number) => number, gap: number) {
  const parts: string[] = [];
  const singles: [number, number][] = [];
  let run: MetricPoint[] = [];

  const close = () => {
    if (run.length === 1) {
      singles.push([x(run[0].at), y(run[0][key] ?? 0)]);
    } else if (run.length > 1) {
      parts.push(run.map((point, index) => `${index === 0 ? "M" : "L"}${x(point.at).toFixed(1)} ${y(point[key] ?? 0).toFixed(1)}`).join(""));
    }

    run = [];
  };

  for (const point of points) {
    if (run.length > 0 && point.at - run[run.length - 1].at > gap) {
      close();
    }

    run.push(point);
  }

  close();

  return { d: parts.join(""), singles };
}

// A graph of one or a few numbers over time, the time axis always spans the whole range so a quiet server shows as quiet
export function MetricChart({
  title,
  points,
  lines,
  format,
  span,
  resolution,
  language,
  empty,
}: {
  title: string;
  points: MetricPoint[];
  lines: MetricLine[];
  format: (value: number) => string;
  span: number; // Milliseconds the graph shows back from now
  resolution: number; // Milliseconds between two points
  language: string;
  empty: string;
}) {
  const box = useRef<HTMLDivElement>(null);
  const [width, setWidth] = useState(0);
  const [hover, setHover] = useState<number | null>(null);
  const [now] = useState(() => Date.now());

  useEffect(() => {
    const element = box.current;

    if (!element) {
      return;
    }

    const observer = new ResizeObserver(([entry]) => setWidth(Math.round(entry.contentRect.width)));
    observer.observe(element);

    return () => observer.disconnect();
  }, []);

  const end = Math.max(now, points.length > 0 ? points[points.length - 1].at + resolution : now);
  const start = end - span;
  const shown = points.filter((point) => point.at >= start);
  const highest = Math.max(0, ...shown.flatMap((point) => lines.map((line) => point[line.key] ?? 0)));
  const top = niceMax(highest * 1.05);
  const plotWidth = Math.max(1, width - kPad.left - kPad.right);
  const plotHeight = kHeight - kPad.top - kPad.bottom;
  const x = (at: number) => kPad.left + ((at - start) / span) * plotWidth;
  const y = (value: number) => kPad.top + plotHeight - (value / top) * plotHeight;
  const hourly = resolution >= 3_600_000 || span > 2 * 86_400_000;
  const time = new Intl.DateTimeFormat(language, hourly ? { day: "numeric", month: "short" } : { hour: "2-digit", minute: "2-digit" });
  const full = new Intl.DateTimeFormat(language, { day: "numeric", month: "short", hour: "2-digit", minute: "2-digit" });
  const latest = shown[shown.length - 1];
  const picked = hover !== null ? shown[hover] : undefined;

  function move(event: PointerEvent<SVGSVGElement>) {
    if (shown.length === 0) {
      return;
    }

    const left = event.currentTarget.getBoundingClientRect().left;
    const at = start + ((event.clientX - left - kPad.left) / plotWidth) * span;
    let nearest = 0;

    shown.forEach((point, index) => {
      if (Math.abs(point.at - at) < Math.abs(shown[nearest].at - at)) {
        nearest = index;
      }
    });

    setHover(nearest);
  }

  const ticks = [0, 0.5, 1].map((share) => top * share);
  const times = [0, 1 / 3, 2 / 3, 1].map((share) => start + share * span);

  return (
    <figure className={styles.chart}>
      <figcaption className={styles.head}>
        <span className={styles.title}>{title}</span>
        {lines.length === 1 && latest && <span className={styles.latest}>{format(latest[lines[0].key] ?? 0)}</span>}
      </figcaption>

      {lines.length > 1 && (
        <ul className={styles.legend}>
          {lines.map((line) => (
            <li key={line.key}>
              <i className={styles.swatch} data-slot={line.slot} />
              {line.label}
              {latest && <b>{format(latest[line.key] ?? 0)}</b>}
            </li>
          ))}
        </ul>
      )}

      <div ref={box} className={styles.plot}>
        {width > 0 && (
          <svg
            width={width}
            height={kHeight}
            role="img"
            aria-label={`${title}: ${lines.map((line) => `${line.label} ${latest ? format(latest[line.key] ?? 0) : "-"}`).join(", ")}`}
            onPointerMove={move}
            onPointerLeave={() => setHover(null)}
          >
            {ticks.map((tick) => (
              <g key={tick}>
                <line className={styles.grid} x1={kPad.left} x2={width - kPad.right} y1={y(tick)} y2={y(tick)} />
                <text className={styles.axis} x={kPad.left - 6} y={y(tick) + 4} textAnchor="end">
                  {format(tick)}
                </text>
              </g>
            ))}

            {times.map((at, index) => (
              <text key={at} className={styles.axis} x={x(at)} y={kHeight - 6} textAnchor={index === 0 ? "start" : index === times.length - 1 ? "end" : "middle"}>
                {time.format(at)}
              </text>
            ))}

            {lines.map((line) => {
              const drawn = paths(shown, line.key, x, y, resolution * 1.5);

              return (
                <g key={line.key} className={styles.series} data-slot={line.slot}>
                  <path d={drawn.d} />
                  {drawn.singles.map(([cx, cy]) => (
                    <circle key={cx} cx={cx} cy={cy} r={2.5} />
                  ))}
                </g>
              );
            })}

            {picked && (
              <g>
                <line className={styles.cross} x1={x(picked.at)} x2={x(picked.at)} y1={kPad.top} y2={kPad.top + plotHeight} />
                {lines.map((line) => (
                  <circle key={line.key} className={styles.dot} data-slot={line.slot} cx={x(picked.at)} cy={y(picked[line.key] ?? 0)} r={4} />
                ))}
              </g>
            )}

            {shown.length === 0 && (
              <text className={styles.empty} x={kPad.left + plotWidth / 2} y={kPad.top + plotHeight / 2} textAnchor="middle">
                {empty}
              </text>
            )}
          </svg>
        )}

        {picked && hover !== null && (
          <div className={styles.tip} style={{ left: Math.min(Math.max(x(picked.at), 70), width - 70) }}>
            <span>{full.format(picked.at)}</span>
            {lines.map((line) => (
              <span key={line.key}>
                <i className={styles.swatch} data-slot={line.slot} />
                {line.label} <b>{format(picked[line.key] ?? 0)}</b>
              </span>
            ))}
          </div>
        )}
      </div>
    </figure>
  );
}
