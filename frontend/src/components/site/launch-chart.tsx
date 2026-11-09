"use client";

import { useState, type PointerEvent } from "react";

import { launchNight } from "@/lib/site-data";

import styles from "./launch-chart.module.css";

const ceiling = 500;
const gridLines = [100, 200, 300, 400];
const axisHours = ["18:00", "21:00", "00:00", "03:00", "06:00"];

const peak = Math.max(...launchNight);
const peakIndex = launchNight.indexOf(peak);
const last = launchNight.length - 1;

const x = (index: number) => (index / last) * 100;
const y = (value: number) => 100 - (value / ceiling) * 100;

const line = launchNight.map((value, index) => `${index ? "L" : "M"}${x(index)} ${y(value)}`).join(" ");

function hour(index: number) {
  const minutes = 18 * 60 + index * 30;
  const clock = (Math.floor(minutes / 60) % 24).toString().padStart(2, "0");

  return `${clock}:${minutes % 60 === 0 ? "00" : "30"}`;
}

// Players online across one launch night, the pointer reads any half hour
export function LaunchChart({ peakText, caption, online }: { peakText: string; caption: string; online: string }) {
  const [hovered, setHovered] = useState<number | null>(null);

  function move(event: PointerEvent<HTMLDivElement>) {
    const box = event.currentTarget.getBoundingClientRect();
    const along = (event.clientX - box.left) / box.width;

    setHovered(Math.min(Math.max(Math.round(along * last), 0), last));
  }

  const point = hovered ?? peakIndex;

  return (
    <figure className={styles.figure}>
      <figcaption>
        <b>{peak}K</b>
        <span>{peakText}</span>
      </figcaption>

      <div className={styles.plot} onPointerMove={move} onPointerLeave={() => setHovered(null)}>
        {gridLines.map((value) => (
          <span key={value} className={styles.grid} style={{ top: `${y(value)}%` }}>
            {value}K
          </span>
        ))}

        <svg viewBox="0 0 100 100" preserveAspectRatio="none" aria-hidden="true">
          <defs>
            <linearGradient id="launch-fill" x1="0" y1="0" x2="0" y2="1">
              <stop offset="0" stopColor="#5b4bff" stopOpacity="0.28" />
              <stop offset="1" stopColor="#5b4bff" stopOpacity="0" />
            </linearGradient>
          </defs>
          <path d={`${line} L100 100 L0 100 Z`} fill="url(#launch-fill)" />
          <path d={line} fill="none" stroke="#5b4bff" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round" vectorEffect="non-scaling-stroke" />
        </svg>

        <i className={styles.cross} style={{ left: `${x(point)}%` }} />
        <i className={styles.dot} style={{ left: `${x(point)}%`, top: `${y(launchNight[point])}%` }} />

        <div className={`${styles.tip} ${x(point) > 72 ? styles.tipLeft : ""}`} style={{ left: `${x(point)}%`, top: `${y(launchNight[point])}%` }}>
          <b>
            {launchNight[point]}K {online}
          </b>
          <small>{hour(point)}</small>
        </div>
      </div>

      <div className={styles.axis} aria-hidden="true">
        {axisHours.map((label) => (
          <span key={label}>{label}</span>
        ))}
      </div>

      <div className={styles.hidden}>
        <table>
          <caption>{caption}</caption>
          <tbody>
            {launchNight.map((value, index) => (
              <tr key={index}>
                <th scope="row">{hour(index)}</th>
                <td>{value}</td>
              </tr>
            ))}
          </tbody>
        </table>
      </div>
    </figure>
  );
}
