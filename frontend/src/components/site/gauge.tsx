"use client";

import { useEffect, useRef, useState } from "react";

import styles from "./gauge.module.css";

type GaugeProps = {
  value: string;
  label: string;
  fill: number;
};

const circumference = 2 * Math.PI * 88;
const sweep = 0.75; // The dial covers three quarters of the circle, like a rev counter

// A racing dial, the needle climbs when it reaches the screen
export function Gauge({ value, label, fill }: GaugeProps) {
  const element = useRef<HTMLDivElement>(null);
  const [running, setRunning] = useState(false);

  useEffect(() => {
    const observer = new IntersectionObserver(([entry]) => {
      if (entry.isIntersecting) {
        setRunning(true);
        observer.disconnect();
      }
    });

    if (element.current) {
      observer.observe(element.current);
    }

    return () => observer.disconnect();
  }, []);

  const track = circumference * sweep;
  const offset = track * (1 - (running ? fill : 0));

  return (
    <div ref={element} className={styles.gauge}>
      <svg viewBox="0 0 200 200" aria-hidden="true">
        <circle className={styles.track} cx="100" cy="100" r="88" strokeDasharray={`${track} ${circumference}`} transform="rotate(135 100 100)" />
        <circle
          className={styles.fill}
          cx="100"
          cy="100"
          r="88"
          strokeDasharray={`${track} ${circumference}`}
          strokeDashoffset={offset}
          transform="rotate(135 100 100)"
        />
        <g className={styles.needle} style={{ transform: `rotate(${135 + (running ? fill : 0) * 270}deg)` }}>
          <rect x="100" y="97" width="66" height="6" rx="3" />
          <circle cx="100" cy="100" r="9" />
        </g>
      </svg>

      <p className={styles.value}>{value}</p>
      <p className={styles.label}>{label}</p>
    </div>
  );
}
