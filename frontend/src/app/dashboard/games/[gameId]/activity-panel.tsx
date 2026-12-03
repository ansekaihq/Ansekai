"use client";

import { useEffect, useState } from "react";

import { MetricChart, type MetricLine } from "@/components/metric-chart";
import { bytes, count, type MetricRange, type MetricSeries } from "@/lib/metrics";

import styles from "./game.module.css";

const kRanges: MetricRange[] = ["24h", "7d", "30d"];
const rangeName: Partial<Record<MetricRange, string>> = { "24h": "The last day", "7d": "The last week", "30d": "The last month" };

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
  const points = series?.points ?? [];
  const sum = (key: string) => points.reduce((total, point) => total + (point[key] ?? 0), 0);
  const peak = (key: string) => points.reduce((most, point) => Math.max(most, point[key] ?? 0), 0);
  const last = points.length > 0 ? points[points.length - 1] : undefined;
  const calls = sum("calls");
  const errors = sum("errors");

  // The range in a few numbers above the graphs, now for what is live and totals for what was counted
  const tiles = [
    { label: "Live players", value: amount(last?.connections ?? 0), note: `peak ${amount(peak("connections"))}` },
    { label: "Calls", value: amount(calls), note: calls > 0 ? `${((errors / calls) * 100).toFixed(errors > 0 && errors / calls < 0.001 ? 2 : 1)} % errors` : "no errors" },
    { label: "Rooms", value: amount(last?.rooms ?? 0), note: `${amount(last?.roomPlayers ?? 0)} players in them` },
    { label: "Data traffic", value: bytes(sum("read") + sum("written")), note: `${bytes(sum("roomSent") + sum("roomReceived"))} in rooms` },
    { label: "Plugin runs", value: amount(sum("runs")), note: `${amount(sum("lateTicks"))} late ticks` },
  ];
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
    <section className={styles.statsPage} aria-label="Activity">
      <div className={styles.activityHead}>
        <h2>{rangeName[range]}</h2>
        <div className={styles.segmented} role="group" aria-label="Range">
          {kRanges.map((value) => (
            <button key={value} type="button" aria-pressed={range === value} onClick={() => setRange(value)}>
              {value}
            </button>
          ))}
        </div>
      </div>

      {failed && <p className={styles.hint}>The graphs couldn&apos;t load, they try again in a minute.</p>}

      <dl className={styles.statTiles}>
        {tiles.map((tile) => (
          <div key={tile.label}>
            <dt>{tile.label}</dt>
            <dd>{series ? tile.value : "–"}</dd>
            <small>{series ? tile.note : " "}</small>
          </div>
        ))}
      </dl>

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
