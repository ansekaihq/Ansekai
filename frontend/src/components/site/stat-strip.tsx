"use client";

import { useEffect, useState } from "react";

import styles from "./stat-strip.module.css";

type Labels = { online: string; matches: string; games: string; uptime: string };

// What the server counted: online and matches are null until the main asked every member once
type Numbers = { online: number | null; matches: number | null; games: number; uptime: number | null };

// Short like a scoreboard: 2.4M, 38K, 412
function compact(value: number | null | undefined, language: string) {
  return value == null ? "—" : new Intl.NumberFormat(language, { notation: "compact", maximumFractionDigits: 1 }).format(value);
}

export function StatStrip({ labels, language }: { labels: Labels; language: string }) {
  const [numbers, setNumbers] = useState<Numbers | null>(null);

  useEffect(() => {
    let alive = true;

    fetch("/api/site/numbers", { cache: "no-store" })
      .then((response) => (response.ok ? (response.json() as Promise<Numbers>) : null))
      .then((answer) => alive && setNumbers(answer))
      .catch(() => {});

    return () => {
      alive = false;
    };
  }, []);

  const uptime = numbers?.uptime == null ? "—" : new Intl.NumberFormat(language, { style: "percent", minimumFractionDigits: 2, maximumFractionDigits: 2 }).format(Math.floor(numbers.uptime * 10000) / 10000);

  return (
    <dl className={styles.strip}>
      {(
        [
          [compact(numbers?.online, language), labels.online],
          [compact(numbers?.matches, language), labels.matches],
          [compact(numbers?.games, language), labels.games],
          [uptime, labels.uptime],
        ] as const
      ).map(([value, label]) => (
        <div key={label}>
          <dd>{value}</dd>
          <dt>{label}</dt>
        </div>
      ))}
    </dl>
  );
}

// The same strip with numbers that are written, not counted
export function FactStrip({ items }: { items: { value: string; label: string }[] }) {
  return (
    <dl className={styles.strip}>
      {items.map((item) => (
        <div key={item.label}>
          <dd>{item.value}</dd>
          <dt>{item.label}</dt>
        </div>
      ))}
    </dl>
  );
}
