"use client";

import { useEffect, useState } from "react";

import { MetricChart, type MetricLine } from "@/components/metric-chart";
import { bytes, count, type MetricRange, type MetricSeries } from "@/lib/metrics";

import styles from "./game.module.css";

const kRanges: MetricRange[] = ["24h", "7d", "30d"];

// What the players of a game did, a point a minute for two days and a point an hour for three months
export function ActivityPanel({ gameId }: { gameId: string }) {
  const [range, setRange] = useState<MetricRange>("24h");
  const [series, setSeries] = useState<MetricSeries | null>(null);
  const [failed, setFailed] = useState(false);

  useEffect(() => {
    let active = true;

    const load = () =>
      fetch(`/api/game/metrics?${new URLSearchParams({ id: gameId, range })}`, { cache: "no-store" })
        .then((response) => (response.ok ? (response.json() as Promise<MetricSeries>) : Promise.reject(new Error())))
        .then((body) => {
          if (active) {
            setSeries(body);
            setFailed(false);
          }
        })
        .catch(() => active && setFailed(true));

    void load();
    const timer = setInterval(load, 60_000);

    return () => {
      active = false;
      clearInterval(timer);
    };
  }, [gameId, range]);

  const amount = count("en");
  const per = series && series.resolution >= 3600 ? "an hour" : "a minute";
  const chart = (title: string, lines: MetricLine[], format: (value: number) => string) => (
    <MetricChart
      key={title}
      title={title}
      lines={lines}
      format={format}
      points={series?.points ?? []}
      span={(series?.span ?? 86_400) * 1000}
      resolution={(series?.resolution ?? 60) * 1000}
      language="en"
      empty="Nothing yet in this range"
    />
  );

  return (
    <section className={styles.card} aria-label="Activity">
      <div className={styles.activityHead}>
        <h2>Activity</h2>
        <div className={styles.segmented} role="group" aria-label="Range">
          {kRanges.map((value) => (
            <button key={value} type="button" aria-pressed={range === value} onClick={() => setRange(value)}>
              {value}
            </button>
          ))}
        </div>
      </div>

      {failed && <p className={styles.hint}>The graphs couldn&apos;t load, they try again in a minute.</p>}

      <div className={styles.activityGrid}>
        {chart(`Calls ${per}`, [
          { key: "calls", label: "Calls", slot: 1 },
          { key: "errors", label: "Errors", slot: 2 },
          { key: "refused", label: "Refused by limits", slot: 3 },
        ], amount)}
        {chart("Live players", [{ key: "connections", label: "Live players", slot: "one" }], amount)}
        {chart("Rooms", [
          { key: "rooms", label: "Rooms", slot: 1 },
          { key: "roomPlayers", label: "Players in rooms", slot: 2 },
        ], amount)}
        {chart(`Data traffic ${per}`, [
          { key: "read", label: "Read", slot: 1 },
          { key: "written", label: "Written", slot: 2 },
        ], bytes)}
        {chart(`Room traffic ${per}`, [
          { key: "roomSent", label: "To players", slot: 1 },
          { key: "roomReceived", label: "From players", slot: 2 },
        ], bytes)}
        {chart(`Late ticks ${per}`, [{ key: "lateTicks", label: "Late ticks", slot: "one" }], amount)}
        {chart(`Plugin runs ${per}`, [{ key: "runs", label: "Plugin runs", slot: "one" }], amount)}
      </div>
    </section>
  );
}
